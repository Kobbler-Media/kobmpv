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
// thread wakes. This one hands pictures to MediaCodec ahead of time with the vsync each is due on,
// and draws the subtitles and disc menus mpv's own leaves out, into a window the app lays over the video.

#include <time.h>

#include <libavcodec/mediacodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_mediacodec.h>

#include "common/common.h"
#include "osdep/threads.h"
#include "osdep/timer.h"
#include "sub/draw_bmp.h"
#include "sub/osd.h"
#include "video/hwdec.h"
#include "video/mp_image.h"
#include "video/out/vo.h"

#include "pacing.h"
#include "subtitle_window.h"
#include "vsync.h"

// mpv hands over the next picture once the last one's turn, less this, has passed. Without it a
// 60fps picture would come one frame ahead at most, too late for the panel's next refresh.
#define QUEUE_AHEAD_NS MP_TIME_MS_TO_NS(40)

struct priv {
    struct mp_hwdec_ctx hwctx;
    struct android_pacing pacing;
    bool vsync;
    struct subtitle_window *subtitles;
    struct mp_draw_sub_cache *subtitle_cache;
    // Scaling one line of a PGS track takes a TV stick up to 90 ms: drawn here, every line made
    // the next picture late.
    mp_thread subtitle_thread;
    mp_mutex lock;
    mp_cond wakeup;
    double pts;
    bool due, quit;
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

static MP_THREAD_VOID subtitle_thread(void *arg);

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

    p->subtitles = subtitle_window_Find(vo->opts->WinID);
    p->pts = MP_NOPTS_VALUE;
    if (p->subtitles) {
        p->subtitle_cache = mp_draw_sub_alloc(p, vo->global);
        mp_mutex_init(&p->lock);
        mp_cond_init(&p->wakeup);
        if (mp_thread_create(&p->subtitle_thread, subtitle_thread, vo)) {
            MP_ERR(vo, "No thread to draw subtitles on\n");
            mp_cond_destroy(&p->wakeup);
            mp_mutex_destroy(&p->lock);
            p->subtitles = NULL;
        }
    }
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

static void draw_subtitles(struct vo *vo, double pts)
{
    struct priv *p = vo->priv;
    struct mp_osd_res res = {.display_par = 1};
    if (!subtitle_window_Acquire(p->subtitles, &res.w, &res.h))
        return;

    struct sub_bitmap_list *list = osd_render(vo->osd, res, pts, 0, mp_draw_sub_formats);
    struct mp_rect drawn[1], changed[1];
    int num_drawn, num_changed;
    struct mp_image *picture = mp_draw_sub_overlay(p->subtitle_cache, list, drawn, 1, &num_drawn,
                                                   changed, 1, &num_changed);
    if (picture) {
        ARect dirty = {0};
        if (num_changed)
            dirty = (ARect){changed[0].x0, changed[0].y0, changed[0].x1, changed[0].y1};
        subtitle_window_Paint(p->subtitles, picture->planes[0], picture->stride[0], dirty);
    }
    talloc_free(list);
    subtitle_window_Release(p->subtitles);
}

static MP_THREAD_VOID subtitle_thread(void *arg)
{
    struct vo *vo = arg;
    struct priv *p = vo->priv;
    mp_thread_set_name("vo/subtitles");
    mp_mutex_lock(&p->lock);
    while (!p->quit) {
        if (!p->due) {
            mp_cond_wait(&p->wakeup, &p->lock);
            continue;
        }
        p->due = false;
        double pts = p->pts;
        mp_mutex_unlock(&p->lock);
        draw_subtitles(vo, pts);
        mp_mutex_lock(&p->lock);
    }
    mp_mutex_unlock(&p->lock);
    MP_THREAD_RETURN();
}

// For the picture at pts, or with MP_NOPTS_VALUE for the one last shown, if any: a disc's menu may come before its
// first picture. Behind, the thread skips to the latest.
static void request_subtitles(struct priv *p, double pts)
{
    if (!p->subtitles)
        return;
    mp_mutex_lock(&p->lock);
    if (pts != MP_NOPTS_VALUE)
        p->pts = pts;
    p->due = true;
    mp_cond_signal(&p->wakeup);
    mp_mutex_unlock(&p->lock);
}

static void show_picture(struct vo *vo, struct vo_frame *frame)
{
    struct priv *p = vo->priv;
    AVMediaCodecBuffer *buffer = (AVMediaCodecBuffer *)frame->current->planes[3];
    if (frame->pts <= 0 || frame->current->pts == MP_NOPTS_VALUE) {
        av_mediacodec_release_buffer(buffer, 1);
        return;
    }

    int64_t vsync_time = 0, vsync_period = 0;
    if (!p->vsync || !android_vsync_Get(&vsync_time, &vsync_period))
        vsync_period = 0;
    av_mediacodec_render_buffer_at_time(buffer,
        android_pacing_Adjust(&p->pacing, MP_TIME_S_TO_NS(frame->current->pts),
                              monotonic_from_mp_time(frame->pts),
                              vsync_time, vsync_period));
}

static bool draw_frame(struct vo *vo, struct vo_frame *frame)
{
    struct priv *p = vo->priv;
    if (frame->redraw || frame->repeat || !frame->current)
        return VO_TRUE;

    show_picture(vo, frame);
    request_subtitles(p, frame->current->pts);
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
    // The picture itself cannot be drawn twice (VO_CAP_NORETAIN), but its subtitles can: paused,
    // this is how another track or a window that came back shows.
    if (request == VOCTRL_REDRAW) {
        request_subtitles(vo->priv, MP_NOPTS_VALUE);
        return VO_TRUE;
    }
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

    if (p->subtitles) {
        mp_mutex_lock(&p->lock);
        p->quit = true;
        mp_cond_signal(&p->wakeup);
        mp_mutex_unlock(&p->lock);
        mp_thread_join(p->subtitle_thread);
        mp_cond_destroy(&p->wakeup);
        mp_mutex_destroy(&p->lock);

        int width, height;
        if (subtitle_window_Acquire(p->subtitles, &width, &height)) {
            subtitle_window_Paint(p->subtitles, NULL, 0, (ARect){0});
            subtitle_window_Release(p->subtitles);
        }
    }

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
