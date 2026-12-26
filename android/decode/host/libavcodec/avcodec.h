// The parts of FFmpeg's header android/decode uses, for its test.
#pragma once

#include <errno.h>

#define AVERROR(e) (-(e))
#define AVERROR_EOF (-0x20464f45)

typedef struct AVPacket AVPacket;
typedef struct AVFrame AVFrame;
typedef struct AVCodec {
    const char *wrapper_name;
} AVCodec;
typedef struct AVCodecContext {
    const AVCodec *codec;
} AVCodecContext;

int avcodec_send_packet(AVCodecContext *avctx, const AVPacket *avpkt);
int avcodec_receive_frame(AVCodecContext *avctx, AVFrame *frame);
