#include <libavcodec/avcodec.h>
#include <stdio.h>
#include <stdlib.h>

int __wrap_avcodec_send_packet(AVCodecContext *avctx, const AVPacket *avpkt);
int __wrap_avcodec_receive_frame(AVCodecContext *avctx, AVFrame *frame);

static const int *answers;
static int asked;

int __real_avcodec_send_packet(AVCodecContext *avctx, const AVPacket *avpkt) {
    (void)avctx, (void)avpkt;
    return 0;
}

int __real_avcodec_receive_frame(AVCodecContext *avctx, AVFrame *frame) {
    (void)avctx, (void)frame;
    return answers[asked++];
}

static void check(const char *what, int got, int want) {
    if (got == want) return;
    fprintf(stderr, "%s: %d, not %d\n", what, got, want);
    exit(1);
}

#define AGAIN AVERROR(EAGAIN)

int main(void) {
    static const AVCodec hardware = {"mediacodec"}, software = {NULL};
    AVCodecContext hw = {&hardware}, sw = {&software};
    const AVPacket *packet = (const AVPacket *)&hw;

    __wrap_avcodec_send_packet(&hw, packet);
    answers = (int[]){AGAIN, 0}, asked = 0;
    check("a decoder that wants more is asked once", __wrap_avcodec_receive_frame(&hw, NULL), AGAIN);

    __wrap_avcodec_send_packet(&hw, NULL);
    answers = (int[]){AGAIN, 0, AVERROR_EOF}, asked = 0;
    check("the last picture behind news of the format", __wrap_avcodec_receive_frame(&hw, NULL), 0);
    check("then the end", __wrap_avcodec_receive_frame(&hw, NULL), AVERROR_EOF);

    answers = (int[]){AGAIN, 0}, asked = 0;
    check("after the end it starts over", __wrap_avcodec_receive_frame(&hw, NULL), AGAIN);

    __wrap_avcodec_send_packet(&hw, NULL);
    __wrap_avcodec_send_packet(&hw, packet);
    answers = (int[]){AGAIN, 0}, asked = 0;
    check("more after all", __wrap_avcodec_receive_frame(&hw, NULL), AGAIN);

    __wrap_avcodec_send_packet(&hw, NULL);
    answers = (int[]){AGAIN, AGAIN, AGAIN, AGAIN, AGAIN, AGAIN}, asked = 0;
    check("a decoder that never answers", __wrap_avcodec_receive_frame(&hw, NULL), AGAIN);
    check("is given up on", asked, 4);

    __wrap_avcodec_send_packet(&sw, NULL);
    answers = (int[]){AGAIN, 0}, asked = 0;
    check("other decoders are left alone", __wrap_avcodec_receive_frame(&sw, NULL), AGAIN);

    puts("last pictures: ok");
}
