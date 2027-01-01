#pragma once
// Each build uses matching FFmpeg headers and links only to the host's libraries.
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
}

#include "mux.hpp"

class Encoder {
    Mux *mux=nullptr;
    AVStream *stream=nullptr;
    AVCodecContext *ctx=nullptr;
    AVFrame *frame=nullptr;
    AVPacket *packet=nullptr;
    HANDLE output=INVALID_HANDLE_VALUE;
    int filled=0;
    int64_t pts=0;
    bool mp3=false;
    float inputScale=1.f;
    bool write(const void *p,int n){
        DWORD written=0;
        return n==0 || (n>0 && WriteFile(output,p,n,&written,nullptr) && written==DWORD(n));
    }
    bool drain(AVFrame *input){
        if(avcodec_send_frame(ctx,input)<0) return false;
        for(;;){
            int rc=avcodec_receive_packet(ctx,packet);
            if(rc==AVERROR(EAGAIN)) return input!=nullptr;
            if(rc==AVERROR_EOF) return input==nullptr;
            if(rc<0) return false;
            if(mux ? !mux->send(packet,stream,ctx->time_base) : !write(packet->data,packet->size)) return false;
            av_packet_unref(packet);
        }
    }
    bool send(){
        frame->nb_samples=filled;
        frame->pts=pts;
        pts+=filled;
        filled=0;
        return drain(frame);
    }
public:
    Encoder()=default;
    Encoder(const Encoder&)=delete;
    ~Encoder(){
        av_packet_free(&packet);
        av_frame_free(&frame);
        avcodec_free_context(&ctx);
    }
    bool open(Encoding enc,int rate,int channels,Mux *container,const std::string &label){
        mux=container;
        const unsigned quality=enc.quality;
        mp3=enc.codec==Codec::MP3;
        bool aac=enc.codec==Codec::AAC;
        const auto *codec=avcodec_find_encoder_by_name(mp3?"libmp3lame":aac?"aac":"flac");
        if(!codec || !(ctx=avcodec_alloc_context3(codec))) return false;
        ctx->sample_rate=rate;
        ctx->time_base={1,rate};
        av_channel_layout_default(&ctx->ch_layout,channels);
        if(mux) ctx->flags|=AV_CODEC_FLAG_GLOBAL_HEADER;
        if(mp3 || aac){
            if(rate!=44100 && rate!=48000) return false;
            ctx->sample_fmt=AV_SAMPLE_FMT_FLTP;
            ctx->bit_rate=quality*1000;
            // Compensate the measured fixed-rate LAME gain in the OBS 31 build.
            if(mp3) inputScale=quality<=160?1.f/.95f:quality==192?1.f/.97f:1.f;
        }else{
            ctx->sample_fmt=quality==16?AV_SAMPLE_FMT_S16:AV_SAMPLE_FMT_S32;
            ctx->bits_per_raw_sample=quality;
            ctx->compression_level=5;
        }
        if(avcodec_open2(ctx,codec,nullptr)<0 || ctx->frame_size<=0 ||
           !(frame=av_frame_alloc()) || !(packet=av_packet_alloc())) return false;
        if(mux && !(stream=mux->add(ctx,label))) return false;
        frame->format=ctx->sample_fmt;
        av_channel_layout_default(&frame->ch_layout,channels);
        frame->sample_rate=rate;
        frame->nb_samples=ctx->frame_size;
        return av_frame_get_buffer(frame,0)>=0;
    }
    bool begin(HANDLE file){
        output=file;
        if(mp3 || mux) return true;
        // One mandatory STREAMINFO block, with the last-metadata flag set.
        const uint8_t header[]={'f','L','a','C',0x80,0,0,34};
        return ctx->extradata_size==34 && write(header,sizeof(header)) && write(ctx->extradata,34);
    }
    bool append(float *const *channels,unsigned count){
        for(unsigned i=0;i<count;++i){
            if(!filled && av_frame_make_writable(frame)<0) return false;
            for(int ch=0;ch<ctx->ch_layout.nb_channels;++ch){
                float v=channels[ch][i];
                if(ctx->sample_fmt==AV_SAMPLE_FMT_FLTP) reinterpret_cast<float*>(frame->data[ch])[filled]=v*inputScale;
                else if(ctx->sample_fmt==AV_SAMPLE_FMT_S16){
                    reinterpret_cast<int16_t*>(frame->data[0])[ctx->ch_layout.nb_channels*filled+ch]=
                        int16_t(std::clamp(std::lround(std::clamp(v,-1.f,1.f)*32768.f),-32768L,32767L));
                }else{
                    auto sample=std::clamp(std::lround(std::clamp(v,-1.f,1.f)*8388608.f),-8388608L,8388607L);
                    reinterpret_cast<int32_t*>(frame->data[0])[ctx->ch_layout.nb_channels*filled+ch]=sample*256;
                }
            }
            if(++filled==ctx->frame_size && !send()) return false;
        }
        return true;
    }
    bool finish(){
        if((filled && !send()) || !drain(nullptr)) return false;
        if(mp3 || mux) return true;
        // FFmpeg refreshes STREAMINFO (sample count, MD5) on flush.
        LARGE_INTEGER pos{};pos.QuadPart=8;
        return SetFilePointerEx(output,pos,nullptr,FILE_BEGIN) && write(ctx->extradata,34);
    }
};
