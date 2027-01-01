#pragma once
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <cstdint>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <thread>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using std::wstring;

// OBS 31.1.2 x64, media-io/audio-io.h. OBS mixes in planar float.
struct AudioData { uint8_t *data[8]; uint32_t frames; uint64_t timestamp; };
using Callback = void(*)(void *, size_t, AudioData *);
extern "C" {
void *obs_get_audio();
size_t audio_output_get_channels(const void *);
size_t audio_output_get_planes(const void *);
uint32_t audio_output_get_sample_rate(const void *);
bool audio_output_connect(void *, size_t, const void *, Callback, void *);
void audio_output_disconnect(void *, size_t, Callback, void *);
void blog(int, const char *, ...);
}

enum class Codec { MP3, WAV, FLAC, AAC };
enum class Storage { Separate, Multi, Mix };
struct Encoding {
    Codec codec=Codec::WAV;
    unsigned quality=24;
    bool mka=false;
    bool container() const {return mka || codec==Codec::AAC;}
    bool lossy() const {return codec==Codec::AAC || codec==Codec::MP3;}
    const wchar_t *extension()const{
        return mka?L"mka":codec==Codec::AAC?L"mp4":codec==Codec::MP3?L"mp3":codec==Codec::FLAC?L"flac":L"wav";
    }
};
#include "ffmpeg_encoder.hpp"

#pragma pack(push,1)
struct Wave {
    char riff[4]={'R','I','F','F'};
    uint32_t size;
    char wave[8]={'W','A','V','E','J','U','N','K'};
    uint32_t reserved=28;
    uint64_t largeSize=0,largeData=0,samples=0;
    uint32_t table=0;
    char fmt[4]={'f','m','t',' '};
    uint32_t fmtSize=16;
    uint16_t pcm=1,channels;
    uint32_t rate,bytesPerSec;
    uint16_t align,bits;
    // WAVEFORMATEXTENSIBLE with no speaker assignment for independent pairs.
    uint16_t extra=22,valid;
    uint32_t mask=0;
    uint8_t subtype[16]={1,0,0,0,0,0,16,0,128,0,0,170,0,56,155,113};
    char data[4]={'d','a','t','a'};
    uint32_t dataSize;
    Wave(uint32_t hz,uint64_t bytes,unsigned depth,unsigned count) :
        channels(uint16_t(count)), rate(hz), bytesPerSec(hz*depth*count/8),
        align(uint16_t(depth*count/8)),bits(uint16_t(depth)),valid(bits) {
        if(count>2){pcm=0xfffe;fmtSize=40;}
        auto payload=bytes+(count>2?96:72);
        if(payload>UINT32_MAX) {
            memcpy(riff,"RF64",4); memcpy(wave+4,"ds64",4);
            size=dataSize=UINT32_MAX;
            largeSize=payload; largeData=bytes; samples=bytes/align;
        } else { dataSize=uint32_t(bytes); size=uint32_t(payload); }
    }
};
#pragma pack(pop)
static_assert(sizeof(Wave)==104);

struct Take {
    static constexpr unsigned framesPerBlock=1024, capacity=512;
    struct Block { float ch[2][framesPerBlock]; unsigned count; };
    Block queue[capacity];
    std::atomic<unsigned> head{0},tail{0};
    std::atomic<bool> failed{false},heard{false};
    std::atomic<uint64_t> frames{0};
    std::atomic<float> peak{0};
    void *audio=nullptr;
    uint32_t rate=0;
    size_t track=0;
    bool connected=false;
    bool stage(AudioData *data) {
        unsigned pos=head.load(std::memory_order_relaxed);
        if(pos-tail.load()>=capacity || !data->data[0] || !data->data[1] ||
           data->frames>framesPerBlock || !data->frames) return false;
        auto &b=queue[pos%capacity];
        b.count=data->frames;
        for(int c=0;c<2;++c) memcpy(b.ch[c],data->data[c],b.count*sizeof(float));
        return true;
    }
    void measure(Block &b){
        float level=0;
        for(auto &ch:b.ch) for(unsigned i=0;i<b.count;++i){
            if(!std::isfinite(ch[i])) ch[i]=0;
            level=std::max(level,std::abs(ch[i]));
        }
        if(level>0.00001f) heard=true;
        if(level>peak.load()) peak=level;
    }
};

struct AudioFile {
    HANDLE file=INVALID_HANDLE_VALUE;
    fs::path path;
    Encoding enc;
    uint32_t rate=0;
    unsigned channels=0;
    uint64_t bytes=0,nextHeader=0;
    Mux mux;
    Encoder encoders[6];
    unsigned streams=0;
    unsigned char buffer[Take::framesPerBlock*12*3];
    bool writeBytes(const void *p,unsigned n){
        DWORD written=0;
        return WriteFile(file,p,n,&written,nullptr) && written==n;
    }
    bool header(){
        Wave h(rate,bytes,enc.quality,channels);
        LARGE_INTEGER offset{};
        if(!SetFilePointerEx(file,offset,nullptr,FILE_BEGIN)) return false;
        if(channels>2){if(!writeBytes(&h,sizeof(h))) return false;}
        else if(!writeBytes(&h,offsetof(Wave,extra)) || !writeBytes(h.data,8)) return false;
        return SetFilePointerEx(file,offset,nullptr,FILE_END);
    }
    bool open(const fs::path &dest,Encoding format,unsigned hz,const std::vector<unsigned> &ids,bool mix){
        enc=format;rate=hz;
        channels=mix?2:unsigned(ids.size())*2;
        path=dest;
        file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE) return false;
        if(enc.codec==Codec::WAV){nextHeader=rate*5ull;return header();}
        if(enc.container() && !mux.open(file,enc.codec==Codec::AAC)) return false;
        streams=enc.container()?channels/2:1;
        for(unsigned i=0;i<streams;++i){
            auto label=mix?std::string("Mix"):"OBS T"+std::to_string(ids[i]);
            if(!encoders[i].open(enc,int(rate),enc.container()?2:int(channels),enc.container()?&mux:nullptr,label) ||
               !encoders[i].begin(file)) return false;
        }
        return !enc.container() || mux.start();
    }
    bool append(float *const *planes,unsigned count){
        if(enc.codec!=Codec::WAV){
            for(unsigned i=0;i<streams;++i)
                if(!encoders[i].append(planes+2*i,count)) return false;
            return true;
        }
        const long scale=enc.quality==16?32768L:8388608L;
        const unsigned width=enc.quality/8;
        unsigned n=0;
        for(unsigned i=0;i<count;++i) for(unsigned c=0;c<channels;++c){
            auto sample=std::clamp(std::lround(std::clamp(planes[c][i],-1.f,1.f)*float(scale)),-scale,scale-1);
            memcpy(buffer+n,&sample,width); n+=width;
        }
        if(!writeBytes(buffer,n)) return false;
        bytes+=n;
        if(bytes/(channels*width)<nextHeader) return true;
        nextHeader+=rate*5ull;
        return header();
    }
    bool finish(){
        bool ok=true;
        if(enc.codec==Codec::WAV) ok=header();
        else {
            for(unsigned i=0;i<streams;++i) if(!encoders[i].finish()) ok=false;
            if(enc.container() && !mux.finish()) ok=false;
        }
        return FlushFileBuffers(file) && ok;
    }
    void close(bool discard=false){
        if(file==INVALID_HANDLE_VALUE) return;
        CloseHandle(file);file=INVALID_HANDLE_VALUE;
        if(discard) DeleteFileW(path.c_str());
    }
    ~AudioFile(){close();}
};

struct Session {
    std::vector<std::unique_ptr<Take>> tracks;
    std::vector<std::unique_ptr<AudioFile>> files;
    Take *byIndex[6]{};
    unsigned mask=0,pending=0,frameCount=0;
    uint64_t timestamp=0;
    std::atomic<bool> failed{false},done{false};
    bool primed=false,started=false;
    Storage mode=Storage::Separate;
    HANDLE wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    std::thread worker;
    // All selected tracks are published as a set. No encoding on OBS callbacks.
    void commit(){
        for(auto &t:tracks) ++t->head;
        SetEvent(wake);
    }
    bool writeBlock(unsigned pos){
        float *planes[12]{};
        const unsigned n=tracks.front()->queue[pos].count;
        unsigned channels=0;
        for(auto &t:tracks){
            auto &b=t->queue[pos];
            if(b.count!=n) return false;
            t->measure(b);
            for(auto &ch:b.ch) planes[channels++]=ch;
        }
        if(mode==Storage::Mix){
            // Equal weights keep a duplicated full-scale source at unity.
            for(unsigned c=0;c<2;++c) for(unsigned i=0;i<n;++i){
                double sum=0;
                for(unsigned j=c;j<channels;j+=2) sum+=planes[j][i];
                planes[c][i]=float(sum/tracks.size());
            }
        }
        for(size_t i=0;i<files.size();++i)
            if(!files[i]->append(planes+2*i,n)) return false;
        for(auto &t:tracks){t->frames+=n;++t->tail;}
        return true;
    }
    void run(){
        auto &last=*tracks.back();
        for(;;){
            unsigned pos=last.tail.load();
            if(pos==last.head.load()){
                if(done.load() && pos==last.head.load()) break;
                WaitForSingleObject(wake,200);continue;
            }
            if(!writeBlock(pos%Take::capacity)){failed=true;break;}
        }
        for(auto &f:files) if(!f->finish()) failed=true;
    }
    static void receive(void *arg,size_t idx,AudioData *data){
        auto &s=*static_cast<Session*>(arg);
        if(s.failed.load()) return;
        if(!s.pending || s.timestamp!=data->timestamp) {
            s.pending=0; s.timestamp=data->timestamp; s.frameCount=data->frames;
        }
        if(s.frameCount!=data->frames || !s.byIndex[idx]->stage(data)){
            s.failed=true; return;
        }
        s.pending|=1u<<idx;
        if(s.pending!=s.mask) return;
        s.pending=0;
        if(!s.primed){s.primed=true; return;}
        s.commit();
    }
    const wchar_t *start(const wstring &folder,unsigned selected,Encoding output,bool custom,Storage storage){
        mask=selected;mode=storage;
        auto audio=obs_get_audio();
        if(!audio || audio_output_get_channels(audio)!=2 || audio_output_get_planes(audio)!=2)
            return L"請將 OBS 音訊設為立體聲。";
        auto hz=audio_output_get_sample_rate(audio);
        if(!wake || !hz || !mask || mask>63) return L"音訊初始化失敗。";
        std::vector<unsigned> ids;
        for(unsigned i=0;i<6;++i) if(mask&(1u<<i)){
            tracks.push_back(std::make_unique<Take>());
            auto &t=*tracks.back();
            t.track=i;t.rate=hz;t.audio=audio;
            byIndex[i]=&t;
            ids.push_back(i+1);
        }
        if(mode==Storage::Multi && !output.container()){
            if(output.codec==Codec::MP3) return L"多軌 MP3 請改選 MKA。";
            if(output.codec==Codec::FLAC && ids.size()>4) return L"超過四軌請改用 MKA 內含 FLAC。";
        }
        std::error_code ec;
        fs::create_directories(folder,ec);
        if(ec) return L"無法建立錄音資料夾。";
        SYSTEMTIME now;GetLocalTime(&now);
        wchar_t stamp[64];
        swprintf_s(stamp,L"%04u-%02u-%02u_%02u-%02u-%02u-%03u",now.wYear,now.wMonth,now.wDay,
            now.wHour,now.wMinute,now.wSecond,now.wMilliseconds);
        for(size_t i=0;i<(mode==Storage::Separate?ids.size():1);++i){
            auto group=mode==Storage::Separate?std::vector<unsigned>{ids[i]}:ids;
            wstring name=stamp;
            if(mode==Storage::Mix) name+=L"_Mix";
            else for(auto id:group) name+=L"_T"+std::to_wstring(id);
            files.push_back(std::make_unique<AudioFile>());
            if(!files.back()->open(fs::path(folder)/(name+L"."+output.extension()),output,hz,group,mode==Storage::Mix))
                return L"無法建立音檔，請檢查寫入權限、可用空間及編碼格式。";
        }
        if(!custom) for(auto &t:tracks){
            t->connected=audio_output_connect(audio,t->track,nullptr,receive,this);
            if(!t->connected) return L"無法連接所選的 OBS 音軌。";
        }
        worker=std::thread(&Session::run,this);
        started=true;
        return nullptr;
    }
    void stop(){
        for(auto &t:tracks) if(t->connected){
            if(obs_get_audio()==t->audio) audio_output_disconnect(t->audio,t->track,receive,this);
            t->connected=false;
        }
        if(worker.joinable()){done=true;SetEvent(wake);worker.join();}
        for(auto &f:files) f->close(!started);
    }
    ~Session(){stop();if(wake) CloseHandle(wake);}
};
