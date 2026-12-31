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

enum class Codec { MP3, WAV, FLAC };
struct Encoding {
    Codec codec=Codec::WAV;
    unsigned quality=24; // kbps for MP3, bits per sample otherwise
    const wchar_t *extension()const{
        return codec==Codec::MP3?L"mp3":codec==Codec::FLAC?L"flac":L"wav";
    }
};
struct CodecLibrary {
    HMODULE dll{};
    template<typename T> bool lookup(T &p, const char *name) {
        auto f=GetProcAddress(dll,name);
        static_assert(sizeof(f)==sizeof(p));
        memcpy(&p,&f,sizeof(f));
        return p!=nullptr;
    }
    bool load(const wchar_t *name){
        // Load by absolute path only. Do not copy or redistribute Audacity's codec.
        wchar_t pf[MAX_PATH]{};
        if (FAILED(SHGetFolderPathW(nullptr,CSIDL_PROGRAM_FILES,nullptr,0,pf))) return false;
        dll=LoadLibraryExW((wstring(pf)+L"\\Audacity\\"+name).c_str(),nullptr,
                           LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        return dll!=nullptr;
    }
    ~CodecLibrary(){if(dll) FreeLibrary(dll);}
};
struct Lame : CodecLibrary {
    void *ctx{};
    int (*close)(void *){};
    int (*encode)(void *, const float *, const float *, int, unsigned char *, int){};
    int (*flush)(void *, unsigned char *, int){};
    bool open(int rate,int kbps) {
        if(!load(L"libmp3lame.dll")) return false;
        void *(*init)();
        int (*params)(void *);
        int (*set)(void *, int);
        float (*getScale)(const void*);
        int (*setScale)(void*,float);
        auto option=[&](const char *s,int v){return lookup(set,s) && set(ctx,v)==0;};
        if(!(dll && lookup(init,"lame_init") && lookup(close,"lame_close")
            && lookup(encode,"lame_encode_buffer_ieee_float") && lookup(flush,"lame_encode_flush")
            && lookup(params,"lame_init_params") && lookup(getScale,"lame_get_scale")
            && lookup(setScale,"lame_set_scale"))) return false;
        auto configure=[&](float scale){
            return (ctx=init())!=nullptr && option("lame_set_num_channels",2)
                && option("lame_set_in_samplerate",rate) && option("lame_set_out_samplerate",rate)
                && option("lame_set_brate",kbps) && option("lame_set_bWriteVbrTag",0)
                && setScale(ctx,scale)==0 && params(ctx)==0;
        };
        if(!configure(1.f)) return false;
        // LAME multiplies the input scale by a preset-dependent factor at init.
        // Compensate only that factor, leaving the user's mix gain unchanged.
        float scale=getScale(ctx);
        if(scale>=0.90f && scale<0.9999f){
            close(ctx);ctx=nullptr;
            if(!configure(1.f/scale)) return false;
        }
        return true;
    }
    ~Lame(){ if(ctx) close(ctx); }
};

// Use the same exclusive CREATE_NEW handle as WAV/MP3, including Unicode paths.
struct Flac : CodecLibrary {
    void *ctx{};
    void (*destroy)(void*){};
    int (*finish)(void*){};
    int (*encode)(void*,const int32_t*,unsigned){};
    static int write(const void*,const unsigned char *p,size_t n,unsigned,unsigned,void *handle){
        DWORD written=0;
        return n<=MAXDWORD && WriteFile(handle,p,DWORD(n),&written,nullptr) && written==n ? 0:1;
    }
    static int seek(const void*,uint64_t at,void *handle){
        LARGE_INTEGER pos{}; pos.QuadPart=at;
        return SetFilePointerEx(handle,pos,nullptr,FILE_BEGIN)?0:1;
    }
    static int tell(const void*,uint64_t *at,void *handle){
        LARGE_INTEGER pos{},zero{};
        if(!SetFilePointerEx(handle,zero,&pos,FILE_CURRENT)) return 1;
        *at=pos.QuadPart; return 0;
    }
    using Init=int(*)(void*,decltype(&write),decltype(&seek),decltype(&tell),void(*)(const void*,const void*,void*),void*);
    Init init{};
    bool open(unsigned rate,unsigned bits){
        void *(*create)();
        int (*set)(void*,unsigned);
        auto option=[&](const char *s,unsigned v){return lookup(set,s) && set(ctx,v);};
        return load(L"FLAC.dll") && lookup(create,"FLAC__stream_encoder_new")
            && lookup(destroy,"FLAC__stream_encoder_delete") && lookup(finish,"FLAC__stream_encoder_finish")
            && lookup(encode,"FLAC__stream_encoder_process_interleaved") && lookup(init,"FLAC__stream_encoder_init_stream")
            && (ctx=create())!=nullptr && option("FLAC__stream_encoder_set_channels",2)
            && option("FLAC__stream_encoder_set_sample_rate",rate) && option("FLAC__stream_encoder_set_bits_per_sample",bits)
            && option("FLAC__stream_encoder_set_compression_level",5);
    }
    ~Flac(){if(ctx) destroy(ctx);}
};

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
    uint16_t pcm=1,channels=2;
    uint32_t rate,bytesPerSec;
    uint16_t align=6,bits=24;
    char data[4]={'d','a','t','a'};
    uint32_t dataSize;
    Wave(uint32_t hz,uint64_t bytes,unsigned depth) : rate(hz), bytesPerSec(hz*depth/4),
        align(uint16_t(depth/4)),bits(uint16_t(depth)) {
        if(bytes+72>UINT32_MAX) {
            memcpy(riff,"RF64",4); memcpy(wave+4,"ds64",4);
            size=dataSize=UINT32_MAX;
            largeSize=bytes+72; largeData=bytes; samples=bytes/align;
        } else { dataSize=uint32_t(bytes); size=dataSize+72; }
    }
};
#pragma pack(pop)
static_assert(sizeof(Wave)==80);

struct Take {
    static constexpr unsigned framesPerBlock=1024, capacity=512;
    struct Block { float ch[2][framesPerBlock]; unsigned count; };
    Block queue[capacity];
    std::atomic<unsigned> head{0},tail{0};
    std::atomic<bool> done{false},failed{false},heard{false};
    std::atomic<uint64_t> frames{0};
    std::atomic<float> peak{0};
    std::thread worker;
    void *audio=nullptr;
    HANDLE file=INVALID_HANDLE_VALUE;
    HANDLE wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    uint32_t rate=0;
    size_t track=0;
    Encoding format;
    bool connected=false;
    uint64_t bytes=0;
    wstring name;
    Lame lame;
    Flac flac;
    unsigned char buffer[16384];

    bool stage(AudioData *data) {
        unsigned pos=head.load(std::memory_order_relaxed);
        if(pos-tail.load()>=capacity || !data->data[0] || !data->data[1] ||
           data->frames>framesPerBlock || !data->frames) return false;
        auto &b=queue[pos%capacity];
        b.count=data->frames;
        for(int c=0;c<2;++c) memcpy(b.ch[c],data->data[c],b.count*sizeof(float));
        return true;
    }
    bool writeBytes(const void *p,int n) {
        DWORD written=0;
        return n>=0 && (!n || (WriteFile(file,p,DWORD(n),&written,nullptr) && written==DWORD(n)));
    }
    bool header() {
        Wave h(rate,bytes,format.quality);
        LARGE_INTEGER offset{};
        return SetFilePointerEx(file,offset,nullptr,FILE_BEGIN) && writeBytes(&h,sizeof(h))
            && SetFilePointerEx(file,offset,nullptr,FILE_END);
    }
    void run(){
        uint64_t nextHeader=rate*5;
        const bool mp3=format.codec==Codec::MP3,wav=format.codec==Codec::WAV;
        const long scale=format.quality==16?32768L:8388608L;
        const int width=format.quality==16?2:3;
        int32_t pcm[framesPerBlock*2];
        bool ok=true;
        for(;;) {
            unsigned pos=tail.load(std::memory_order_relaxed);
            if(pos==head.load()) {
                if(done.load() && pos==head.load()) break;
                WaitForSingleObject(wake,200); continue;
            }
            auto &b=queue[pos%capacity];
            float level=0;
            int n=0;
            for(unsigned i=0;i<b.count;++i) for(int c=0;c<2;++c) {
                float v=b.ch[c][i];
                if(!std::isfinite(v)) b.ch[c][i]=v=0;
                level=std::max(level,std::abs(v));
                if(!mp3) {
                    auto sample=std::clamp(std::lround(std::clamp(v,-1.f,1.f)*float(scale)),-scale,scale-1);
                    if(wav){memcpy(buffer+n,&sample,width); n+=width;}
                    else pcm[2*i+c]=sample;
                }
            }
            if(mp3) n=lame.encode(lame.ctx,b.ch[0],b.ch[1],int(b.count),buffer,sizeof(buffer));
            ok=mp3 || wav ? writeBytes(buffer,n) : flac.encode(flac.ctx,pcm,b.count)!=0;
            if(!ok) break;
            bytes+=n;
            frames+=b.count;
            if(level>0.00001f) heard=true;
            if(level>peak.load()) peak=level;
            tail.store(pos+1);
            if(wav && frames.load()>=nextHeader){
                if(!(ok=header())) break;
                nextHeader+=rate*5;
            }
        }
        if(mp3 && ok) ok=writeBytes(buffer,lame.flush(lame.ctx,buffer,sizeof(buffer)));
        if(wav && !header()) ok=false;
        if(format.codec==Codec::FLAC && !flac.finish(flac.ctx)) ok=false;
        if(!FlushFileBuffers(file) || !ok) failed=true;
    }
    const wchar_t *prepare(const wstring &folder,size_t index,Encoding output,const SYSTEMTIME &t) {
        audio=obs_get_audio(); track=index; format=output;
        if(!audio || audio_output_get_channels(audio)!=2 || audio_output_get_planes(audio)!=2)
            return L"請將 OBS 音訊設為立體聲。";
        rate=audio_output_get_sample_rate(audio);
        if(!wake || !rate) return L"音訊初始化失敗。";
        if(format.codec==Codec::MP3 && !lame.open(int(rate),int(format.quality))) return L"MP3 需要 Audacity 的 LAME 編碼器與 44.1 或 48 kHz。可改選 WAV。";
        if(format.codec==Codec::FLAC && !flac.open(rate,format.quality)) return L"無法載入 Audacity 的 FLAC 編碼器。可改選 WAV。";
        std::error_code ec;
        fs::create_directories(folder,ec);
        if(ec) return L"無法建立錄音資料夾，請另選位置。";
        wchar_t f[128];
        swprintf_s(f,L"%04u-%02u-%02u_%02u-%02u-%02u-%03u_T%u.%s",t.wYear,t.wMonth,t.wDay,
            t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,unsigned(track+1),format.extension());
        name=f;
        auto path=fs::path(folder)/f;
        file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE) return L"無法建立音檔，請檢查資料夾權限與可用空間。";
        if(format.codec==Codec::WAV && !header()) return L"無法寫入 WAV 檔頭。";
        if(format.codec==Codec::FLAC && flac.init(flac.ctx,Flac::write,Flac::seek,Flac::tell,nullptr,file)!=0)
            return L"無法初始化 FLAC 音檔。";
        worker=std::thread(&Take::run,this);
        return nullptr;
    }
    void stop() {
        if(worker.joinable()){ done=true; SetEvent(wake); worker.join(); }
        if(file!=INVALID_HANDLE_VALUE){ CloseHandle(file); file=INVALID_HANDLE_VALUE; }
    }
    ~Take(){stop(); if(wake) CloseHandle(wake);}
};

struct Session {
    std::vector<std::unique_ptr<Take>> tracks;
    Take *byIndex[6]{};
    unsigned mask=0, pending=0, frameCount=0;
    uint64_t timestamp=0;
    std::atomic<bool> failed{false};
    bool primed=false;
    // OBS serializes mixer callbacks. Commit only full sets with the same timestamp.
    // Partial blocks at connect/disconnect never enter any track's encoder.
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
        // The first callback can belong to a mix computed before connection.
        if(!s.primed){s.primed=true; return;}
        for(auto &t:s.tracks){ ++t->head; SetEvent(t->wake); }
    }
    const wchar_t *start(const wstring &folder,unsigned selected,Encoding output,bool custom=false){
        mask=selected;
        SYSTEMTIME now; GetLocalTime(&now);
        for(unsigned i=0;i<6;++i) if(mask&(1u<<i)){
            tracks.push_back(std::make_unique<Take>());
            byIndex[i]=tracks.back().get();
            if(auto err=byIndex[i]->prepare(folder,i,output,now)) return err;
        }
        if(custom) return nullptr;
        for(auto &t:tracks) {
            t->connected=audio_output_connect(t->audio,t->track,nullptr,receive,this);
            if(!t->connected) return L"無法連接所選的 OBS 音軌。";
        }
        return nullptr;
    }
    void stop(){
        for(auto &t:tracks) if(t->connected){
            if(obs_get_audio()==t->audio) audio_output_disconnect(t->audio,t->track,receive,this);
            t->connected=false;
        }
        for(auto &t:tracks) t->stop();
    }
    ~Session(){stop();}
};
