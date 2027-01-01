#pragma once
extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/mem.h>
}

// FFmpeg never reopens a filename. Keep the exclusive CREATE_NEW handle,
// including for Unicode paths and the final seek to update the container.
class Mux {
    AVFormatContext *ctx=nullptr;
    AVIOContext *io=nullptr;
    static int write(void *file,const uint8_t *data,int n){
        DWORD written=0;
        if(n<0 || !WriteFile(file,data,DWORD(n),&written,nullptr) || written!=DWORD(n))
            return AVERROR(EIO);
        return n;
    }
    static int64_t seek(void *file,int64_t pos,int whence){
        LARGE_INTEGER offset{},result{};
        offset.QuadPart=pos;
        whence&=~AVSEEK_FORCE;
        if(whence==AVSEEK_SIZE) return GetFileSizeEx(file,&result)?result.QuadPart:AVERROR(EIO);
        if(whence<SEEK_SET || whence>SEEK_END) return AVERROR(EINVAL);
        return SetFilePointerEx(file,offset,&result,DWORD(whence))?result.QuadPart:AVERROR(EIO);
    }
public:
    Mux()=default;
    Mux(const Mux&)=delete;
    ~Mux(){
        avformat_free_context(ctx);
        if(io){ av_freep(&io->buffer); avio_context_free(&io); }
    }
    bool open(HANDLE file,bool mp4){
        if(avformat_alloc_output_context2(&ctx,nullptr,mp4?"mp4":"matroska",nullptr)<0 || !ctx) return false;
        constexpr int size=65536;
        auto buffer=static_cast<uint8_t*>(av_malloc(size));
        if(!buffer) return false;
        io=avio_alloc_context(buffer,size,1,file,nullptr,write,seek);
        if(!io){ av_free(buffer); return false; }
        ctx->pb=io;
        ctx->flags|=AVFMT_FLAG_CUSTOM_IO;
        return true;
    }
    AVStream *add(AVCodecContext *codec,const std::string &label){
        auto stream=avformat_new_stream(ctx,nullptr);
        if(!stream || avcodec_parameters_from_context(stream->codecpar,codec)<0) return nullptr;
        stream->time_base=codec->time_base;
        stream->disposition=stream->index==0?AV_DISPOSITION_DEFAULT:0;
        if(av_dict_set(&stream->metadata,"title",label.c_str(),0)<0 ||
           av_dict_set(&stream->metadata,"handler_name",label.c_str(),0)<0) return nullptr;
        return stream;
    }
    bool start(){
        return avformat_write_header(ctx,nullptr)>=0 && !io->error;
    }
    bool send(AVPacket *p,AVStream *stream,AVRational base){
        p->stream_index=stream->index;
        av_packet_rescale_ts(p,base,stream->time_base);
        return av_interleaved_write_frame(ctx,p)>=0 && !io->error;
    }
    bool finish(){
        int rc=av_write_trailer(ctx);
        avio_flush(io);
        return rc>=0 && !io->error;
    }
};
