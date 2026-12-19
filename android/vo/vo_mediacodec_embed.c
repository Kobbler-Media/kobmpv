/*
 * Based on mpv's video/out/vo_mediacodec_embed.c.
 *
 * mpv is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * mpv is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with mpv.  If not, see <http://www.gnu.org/licenses/>.
 */

// Takes the place of mpv's own output of this name, which shows each picture the moment its
// thread wakes. This one hands pictures to MediaCodec ahead of time with the vsync each is due on.

#include <time.h>

#include <libavcodec/mediacodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_mediacodec.h>

#include "common/common.h"
#include "osdep/timer.h"
#include "video/hwdec.h"
#include "video/mp_image.h"
#include "video/out/vo.h"

#include "pacing.h"
#include "vsync.h"

// mpv hands over the next picture once the last one's turn, less this, has passed. Without it a
// 60fps picture would come one frame ahead at most, too late for the panel's next refresh.
#define QUEUE_AHEAD_NS MP_TIME_MS_TO_NS(40)

struct priv {
    struct mp_hwdec_ctx hwctx;
    struct android_pacing pacing;
    bool vsync;
};

static AVBufferRef *create_mediacodec_device_ref(struct vo *vo)
{
    AVBufferRef *device_ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_MEDIACODEC);
    if (!device_ref)
        return NULL;

    AVHWDeviceContext *ctx = (void *)device_ref->data;
    AVMediaCodecDeviceContext *hwctx = ctx->hwctx;
    mp_assert(vo->opts->WinID != 0 && vo->opts->WinID != -1);
    hwctx->surface = (void *)(intptr_t)(vo->opts->WinID);

    if (av_hwdevice_ctx_init(device_ref) < 0)
        av_buffer_unref(&device_ref);

    return device_ref;
}

static int preinit(struct vo *vo)
{
    struct priv *p = vo->priv;
    vo->hwdec_devs = hwdec_devices_create();
    p->hwctx = (struct mp_hwdec_ctx){
        .driver_name = "mediacodec_embed",
        .av_device_ref = create_mediacodec_device_ref(vo),
        .hw_imgfmt = IMGFMT_MEDIACODEC,
    };

    if (!p->hwctx.av_device_ref) {
        MP_VERBOSE(vo, "Failed to create hwdevice_ctx\n");
        return -1;
    }

    hwdec_devices_add(vo->hwdec_devs, &p->hwctx);

    android_pacing_Init(&p->pacing);
    p->vsync = android_vsync_Hold();
    vo_set_queue_params(vo, QUEUE_AHEAD_NS, 1, 1);
    return 0;
}

// mpv's clock is CLOCK_MONOTONIC_RAW from its start, Android's vsyncs and releases are on CLOCK_MONOTONIC.
static int64_t monotonic_from_mp_time(int64_t time)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return MP_TIME_S_TO_NS(ts.tv_sec) + ts.tv_nsec + (time - mp_time_ns());
}

static bool draw_frame(struct vo *vo, struct vo_frame *frame)
{
    struct priv *p = vo->priv;
    if (frame->redraw || frame->repeat || !frame->current)
        return VO_TRUE;

    AVMediaCodecBuffer *buffer = (AVMediaCodecBuffer *)frame->current->planes[3];
    if (frame->pts <= 0 || frame->current->pts == MP_NOPTS_VALUE) {
        av_mediacodec_release_buffer(buffer, 1);
        return VO_TRUE;
    }

    int64_t vsync_time = 0, vsync_period = 0;
    if (!p->vsync || !android_vsync_Get(&vsync_time, &vsync_period))
        vsync_period = 0;
    av_mediacodec_render_buffer_at_time(buffer,
        android_pacing_Adjust(&p->pacing, MP_TIME_S_TO_NS(frame->current->pts),
                              monotonic_from_mp_time(frame->pts),
                              vsync_time, vsync_period));
    return VO_TRUE;
}

static void flip_page(struct vo *vo)
{
}

static int query_format(struct vo *vo, int format)
{
    return format == IMGFMT_MEDIACODEC;
}

static int control(struct vo *vo, uint32_t request, void *data)
{
    return VO_NOTIMPL;
}

static int reconfig(struct vo *vo, struct mp_image_params *params)
{
    return 0;
}

static void uninit(struct vo *vo)
{
    struct priv *p = vo->priv;
    if (p->vsync)
        android_vsync_Release();

    hwdec_devices_remove(vo->hwdec_devs, &p->hwctx);
    av_buffer_unref(&p->hwctx.av_device_ref);
}

const struct vo_driver video_out_mediacodec_embed = {
    .description = "Android (Embedded MediaCodec Surface)",
    .name = "mediacodec_embed",
    .caps = VO_CAP_NORETAIN,
    .preinit = preinit,
    .query_format = query_format,
    .control = control,
    .draw_frame = draw_frame,
    .flip_page = flip_page,
    .reconfig = reconfig,
    .uninit = uninit,
    .priv_size = sizeof(struct priv),
};
