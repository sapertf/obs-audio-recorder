#pragma once
#include "capture.hpp"
#include <mutex>
#include <chrono>

using TapCallback=void(*)(void*,void*,const AudioData*,bool);
extern "C" {
void obs_enum_sources(bool(*)(void*,void*),void*);
void *obs_get_source_by_uuid(const char*);
const char *obs_source_get_uuid(const void*);
const char *obs_source_get_name(const void*);
uint32_t obs_source_get_output_flags(const void*);
bool obs_source_active(const void*);
bool obs_source_audio_active(const void*);
bool obs_source_muted(const void*);
bool obs_source_removed(const void*);
uint32_t obs_source_get_audio_mixers(const void*);
float obs_source_get_volume(const void*);
int64_t obs_source_get_sync_offset(const void*);
void obs_source_add_audio_capture_callback(void*,TapCallback,void*);
void obs_source_remove_audio_capture_callback(void*,TapCallback,void*);
void obs_source_release(void*);
uint64_t os_gettime_ns();
}

struct SourceRoute {
    std::string uuid,name;
    unsigned tracks=0;
    double db=0;
    int offset=0,pan=0;
    bool mono=false,muted=false;
};
inline unsigned sourceTracks(void *source){
    // OBS 33 separates monitoring from output. In 31/32 "monitor only"
    // suppresses output even if the mixer mask still contains checked tracks.
    using MonitorType=int(*)(const void*);
    static const auto legacy=[]()->MonitorType{
        auto obs=GetModuleHandleW(L"obs.dll");
        if(!obs || GetProcAddress(obs,"obs_source_get_monitoring_enabled")) return nullptr;
        return reinterpret_cast<MonitorType>(GetProcAddress(obs,"obs_source_get_monitoring_type"));
    }();
    return legacy && legacy(source)==1 ? 0u : obs_source_get_audio_mixers(source)&63u;
}
inline std::vector<SourceRoute> currentInputs(){
    std::vector<SourceRoute> list;
    obs_enum_sources([](void *p,void *s){
        if(!(obs_source_get_output_flags(s)&2) || !obs_source_active(s) ||
           !obs_source_audio_active(s) || obs_source_removed(s)) return true;
        SourceRoute r;
        r.uuid=obs_source_get_uuid(s);
        r.name=obs_source_get_name(s);
        r.muted=obs_source_muted(s);
        r.tracks=sourceTracks(s);
        float volume=obs_source_get_volume(s);
        r.db=volume>0?std::clamp(20.*std::log10(double(volume)),-96.,26.):-96.;
        r.offset=std::clamp(int(obs_source_get_sync_offset(s)/1000000),-1000,2000);
        static_cast<std::vector<SourceRoute>*>(p)->push_back(std::move(r));
        return true;
    },&list);
    std::sort(list.begin(),list.end(),[](auto &a,auto &b){return a.name<b.name;});
    return list;
}

// Filtered source callbacks precede OBS fader and track assignment. Each source
// has its own timestamped ring. Never write to OBS audio buffers or source state.
struct Tap {
    struct Sample { int64_t frame=INT64_MIN; float l=0,r=0; };
    SourceRoute route;
    void *source=nullptr;
    std::mutex mutex;
    std::vector<Sample> ring;
    uint32_t rate;
    int64_t origin,adjust=0,next=INT64_MIN;
    float left,right;
    bool attached=false,relative=false;

    Tap(const SourceRoute &r,uint32_t hz,int64_t start)
        :route(r),ring(size_t(hz)*5),rate(hz),origin(start){
        float gain=r.db<=-96?0.f:float(std::pow(10.,r.db/20.));
        left=gain*(1-std::max(r.pan,0)/100.f);
        right=gain*(1+std::min(r.pan,0)/100.f);
        source=obs_get_source_by_uuid(r.uuid.c_str());
    }
    void detach(){
        if(attached) obs_source_remove_audio_capture_callback(source,receive,this);
        attached=false;
    }
    ~Tap(){detach(); if(source) obs_source_release(source);}
    static void receive(void *arg,void *src,const AudioData *data,bool muted){
        auto &t=*static_cast<Tap*>(arg);
        if(!data || !data->frames || !data->data[0] || !data->data[1]) return;
        const bool silent=muted || !obs_source_active(src) || obs_source_removed(src);
        int64_t now=int64_t(os_gettime_ns()),stamp=int64_t(data->timestamp);
        // Some media sources start at PTS zero, WASAPI uses the OBS clock.
        if(stamp<=0) stamp=now;
        bool rel=std::abs(now-stamp)>2000000000LL;
        if(rel && (!t.relative || std::abs((now-stamp)-t.adjust)>1500000000LL))
            t.adjust=now-stamp;
        t.relative=rel;
        auto delta=(stamp-t.origin)+(rel?t.adjust:0);
        int64_t frame=std::llround(double(delta)*t.rate/1e9)+int64_t(t.route.offset)*t.rate/1000;
        if(t.next!=INT64_MIN && std::abs(frame-t.next)<int64_t(t.rate)*7/100) frame=t.next;
        t.next=frame+data->frames;
        auto l=reinterpret_cast<const float*>(data->data[0]);
        auto r=reinterpret_cast<const float*>(data->data[1]);
        std::lock_guard<std::mutex> lock(t.mutex);
        for(uint32_t i=0;i<data->frames;++i,++frame){
            if(frame<0) continue;
            float a=silent?0:l[i],b=silent?0:r[i];
            if(t.route.mono) a=b=(a+b)*.5f;
            t.ring[size_t(frame)%t.ring.size()]={frame,a*t.left,b*t.right};
        }
    }
    void render(int64_t start,unsigned count,Take::Block &block){
        std::lock_guard<std::mutex> lock(mutex);
        for(unsigned i=0;i<count;++i){
            auto &s=ring[size_t(start+i)%ring.size()];
            block.ch[0][i]=(s.frame==start+i?s.l:0);
            block.ch[1][i]=(s.frame==start+i?s.r:0);
        }
    }
};

struct PrivateMix {
    Session &sink;
    std::vector<std::unique_ptr<Tap>> taps;
    std::thread worker;
    std::atomic<int64_t> end{-1};
    uint32_t rate;
    int64_t start=0,latency=0;
    explicit PrivateMix(Session &s):sink(s),rate(s.tracks.front()->rate){}
    int64_t elapsed()const{
        return std::llround(double(int64_t(os_gettime_ns())-start)*rate/1e9);
    }
    bool begin(const std::vector<SourceRoute> &sources){
        for(auto &r:sources) if(r.tracks & sink.mask){
            auto input=std::make_unique<Tap>(r,rate,0);
            if(!input->source) continue;
            latency=std::max<int64_t>(latency,-int64_t(r.offset)*rate/1000);
            taps.push_back(std::move(input));
        }
        if(taps.empty()) return false;
        latency+=rate/5;
        start=int64_t(os_gettime_ns());
        for(auto &t:taps){
            t->origin=start;
            obs_source_add_audio_capture_callback(t->source,Tap::receive,t.get());
            t->attached=true;
        }
        worker=std::thread(&PrivateMix::run,this);
        return true;
    }
    void run(){
        int64_t cursor=0;
        Take::Block temp;
        while(!sink.failed){
            int64_t stop=end.load();
            int64_t target=stop<0?elapsed()-latency:stop;
            if(stop>=0 && cursor>=target) return;
            if(stop<0 && target-cursor<Take::framesPerBlock){
                std::this_thread::sleep_for(std::chrono::milliseconds(5)); continue;
            }
            unsigned n=unsigned(std::min<int64_t>(target-cursor,Take::framesPerBlock));
            for(auto &t:sink.tracks){
                auto pos=t->head.load();
                if(t->failed || pos-t->tail.load()>=Take::capacity){sink.failed=true;return;}
                auto &b=t->queue[pos%Take::capacity];
                b.count=n;
                for(auto &ch:b.ch) std::fill_n(ch,n,0.f);
            }
            for(auto &input:taps){
                input->render(cursor,n,temp);
                for(auto &t:sink.tracks) if(input->route.tracks&(1u<<t->track)){
                    auto &b=t->queue[t->head.load()%Take::capacity];
                    for(unsigned c=0;c<2;++c)
                        for(unsigned i=0;i<n;++i) b.ch[c][i]+=temp.ch[c][i];
                }
            }
            for(auto &t:sink.tracks){++t->head;SetEvent(t->wake);}
            cursor+=n;
        }
    }
    ~PrivateMix(){
        auto last=elapsed();
        for(auto &t:taps) t->detach();
        end=last;
        if(worker.joinable()) worker.join();
    }
};
