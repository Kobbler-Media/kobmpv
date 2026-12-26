// FFmpeg's MediaCodec decoder answers EAGAIN when the last thing it is asked for comes with news of the
// output's format, though all it was given has been sent. mpv then waits for a packet that never comes, and
// a clip too short for the format to be known before its end, such as a menu's one still picture, never shows.
#include <libavcodec/avcodec.h>
#include <stddef.h>
#include <string.h>

// Each of the decoder's own waits is a second long.
#define TRIES 4

int __real_avcodec_send_packet(AVCodecContext *avctx, const AVPacket *avpkt);
int __real_avcodec_receive_frame(AVCodecContext *avctx, AVFrame *frame);

static _Thread_local const AVCodecContext *draining;

int __wrap_avcodec_send_packet(AVCodecContext *avctx, const AVPacket *avpkt) {
    if (!avpkt && avctx->codec && avctx->codec->wrapper_name && !strcmp(avctx->codec->wrapper_name, "mediacodec"))
        draining = avctx;
    else if (draining == avctx)
        draining = NULL;
    return __real_avcodec_send_packet(avctx, avpkt);
}

int __wrap_avcodec_receive_frame(AVCodecContext *avctx, AVFrame *frame) {
    int result = __real_avcodec_receive_frame(avctx, frame);
    if (draining != avctx) return result;
    for (int i = 1; i < TRIES && result == AVERROR(EAGAIN); i++) result = __real_avcodec_receive_frame(avctx, frame);
    if (result < 0) draining = NULL;
    return result;
}
