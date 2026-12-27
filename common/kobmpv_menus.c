// What mpv's bd:// leaves out of a disc's menus, made good between it and bodyjar so that neither
// needs a patch: these stand in for the functions mpv calls (kobmpv_menus.wrap).
//
// mpv skips a page the disc shows for so many seconds, opens no disc that draws before it plays
// anything, and is slow to show the end of a clip the disc waits for. It does know pages held until
// a key, so all become one of those: the timed page until its time is up, the drawing on a black
// picture, the end of a clip until the disc goes on.
//
// Between a disc's jumps it can find both picture and sound at an end, and takes that for the disc's.
// While nothing is on screen yet, it is told that a page is held.
//
// It also tells the disc the time only as it reads, and counts it in pictures. A quiet background is
// read by the second and may show one picture for as long, and its menu would wait or come at once,
// so the time is passed on as mpv's player says it and runs on in between.
//
// And it takes no notice of a disc that pauses its film or goes on with it, nor hears one while paused, as it
// reads nothing then. The disc is listened to all the time, and what it asks for is told.
#include <libbluray/bluray.h>
#include <libbluray/overlay.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "kobmpv_bd.h"
#include "kobmpv_menus.h"
#include "stream/stream.h"

int __real_stream_control(stream_t *s, int cmd, void *arg);
uint32_t __real_bd_get_titles(BLURAY *bd, uint8_t flags, uint32_t min_length);
int __real_bd_play(BLURAY *bd);
void __real_bd_close(BLURAY *bd);
int __real_bd_read_ext(BLURAY *bd, unsigned char *buf, int len, BD_EVENT *event);
uint64_t __real_bd_tell(BLURAY *bd);
void __real_bd_register_argb_overlay_proc(BLURAY *bd, void *handle, bd_argb_overlay_proc_f func, BD_ARGB_BUFFER *buf);

// ffmpeg -f lavfi -i color=black:s=1920x1080:r=24000/1001 -frames:v 1 -c:v libx264 -tune zerolatency -x264-params aud=1
//   -bsf:v filter_units=remove_types=6 -pix_fmt yuv420p -mpegts_m2ts_mode 1 -mpegts_start_pid 0x1011 black.m2ts
static const unsigned char black_picture[] = {
#embed "black.m2ts"
};

enum { ASKS_NOTHING, ASKS_PAUSE, ASKS_PLAY };

typedef struct menus {
    struct menus *next;
    BLURAY *bd;
    void *handle;
    bd_argb_overlay_proc_f draw;
    atomic_bool drawn;
    atomic_bool top_menu; // can be called
    bool top_menu_told;
    atomic_int asks;

    pthread_mutex_t reading; // held while mpv reads, so that events stay in their place between the data
    BD_EVENT heard[64];
    size_t heard_first, heard_count;

    // bd_set_scr waits while the disc reads from the network, which must not hold up the player.
    pthread_t clock;
    pthread_mutex_t lock;
    pthread_cond_t moved;
    BLURAY_TITLE_INFO *playlist;
    bool jumping; // mpv's time is still the last playlist's
    double rate;
    int64_t said;  // the last time from mpv, or -1; all in 90 kHz of the playlist
    int64_t shown; // on screen at shown_ms
    int64_t shown_ms;
    int64_t read_to;
    bool failed;
    bool closing;

    // The rest is the reading thread's.
    bool played;
    size_t black_read;
    int64_t still_left_ms, still_read_ms;
    bool left_still;
    bool ended;
} menus;

static menus *discs;
static pthread_mutex_t discs_lock = PTHREAD_MUTEX_INITIALIZER;

static menus *find(BLURAY *bd, bool create) {
    pthread_mutex_lock(&discs_lock);
    menus *m = discs;
    while (m && m->bd != bd) m = m->next;
    if (!m && create && (m = calloc(1, sizeof(*m)))) {
        pthread_mutex_init(&m->lock, NULL);
        pthread_mutex_init(&m->reading, NULL);
        pthread_cond_init(&m->moved, NULL);
        m->bd = bd;
        m->said = -1;
        m->rate = 1;
        m->next = discs;
        discs = m;
    }
    pthread_mutex_unlock(&discs_lock);
    return m;
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// mpv leaves off reading once it has all of a page, and only reads again, many times a second, when
// the picture stands. Only that time counts.
#define STANDING_READ_MS 250

static bool still_is_over(menus *m, uint32_t seconds) {
    int64_t now = now_ms(), since = now - m->still_read_ms;
    if (m->still_left_ms <= 0) m->still_left_ms = seconds * INT64_C(1000);
    else if (since < STANDING_READ_MS) m->still_left_ms -= since;
    m->still_read_ms = now;
    return m->still_left_ms <= 0;
}

static bool shows_something(const BD_ARGB_OVERLAY *ov) {
    for (int y = 0; y < ov->h; y++) {
        const uint32_t *row = ov->argb + (size_t)y * ov->stride;
        for (int x = 0; x < ov->w; x++)
            if (row[x] >> 24) return true;
    }
    return false;
}

static void draw(void *handle, const BD_ARGB_OVERLAY *ov) {
    menus *m = handle;
    if (ov && ov->cmd == BD_ARGB_OVERLAY_DRAW && !atomic_load(&m->drawn) && shows_something(ov))
        atomic_store(&m->drawn, true);
    m->draw(m->handle, ov);
}

void __wrap_bd_register_argb_overlay_proc(BLURAY *bd, void *handle, bd_argb_overlay_proc_f func, BD_ARGB_BUFFER *buf) {
    menus *m = func ? find(bd, true) : NULL;
    if (m) {
        m->handle = handle;
        m->draw = func;
        handle = m;
        func = draw;
    }
    __real_bd_register_argb_overlay_proc(bd, handle, func, buf);
}

#define TICK_MS 40

static int64_t showing(const menus *m) {
    int64_t now = m->shown + (int64_t)((now_ms() - m->shown_ms) * 90 * m->rate);
    int64_t end = m->read_to > m->shown ? m->read_to : m->shown;
    return now < end ? now : end;
}

// The disc counts in its clips' own timestamps, mpv in the playlist's time.
static int64_t clip_time(const menus *m, int64_t time) {
    for (uint32_t i = 0; m->playlist && i < m->playlist->clip_count; i++) {
        const BLURAY_CLIP_INFO *clip = &m->playlist->clips[i];
        int64_t into = time - (int64_t)clip->start_time;
        if (into >= 0 && into <= (int64_t)(clip->out_time - clip->in_time)) return (int64_t)clip->in_time + into;
    }
    return -1;
}

static void allow_top_menu(menus *m, bool allowed) {
    atomic_store(&m->top_menu, allowed && bd_get_disc_info(m->bd)->top_menu_supported);
}

// Whether mpv is to have the event too: to it a pause is a page held.
static bool hears(menus *m, const BD_EVENT *event) {
    if (event->event == BD_EVENT_UO_MASK_CHANGED) allow_top_menu(m, !(event->param & BLURAY_UO_MENU_CALL));
    if (event->event != BD_EVENT_STILL) return true;
    atomic_store(&m->asks, event->param ? ASKS_PAUSE : ASKS_PLAY);
    return !event->param;
}

#define COUNT(array) (sizeof(array) / sizeof(*(array)))

static void listen(menus *m) {
    if (pthread_mutex_trylock(&m->reading)) return;
    for (BD_EVENT event; m->heard_count < COUNT(m->heard) && bd_get_event(m->bd, &event);)
        if (hears(m, &event)) m->heard[(m->heard_first + m->heard_count++) % COUNT(m->heard)] = event;
    pthread_mutex_unlock(&m->reading);
}

static int read_or_heard(menus *m, unsigned char *buf, int len, BD_EVENT *event) {
    int n = 0;
    pthread_mutex_lock(&m->reading);
    if (m->heard_count) {
        *event = m->heard[m->heard_first];
        m->heard_first = (m->heard_first + 1) % COUNT(m->heard);
        m->heard_count--;
    } else {
        do n = __real_bd_read_ext(m->bd, buf, len, event);
        while (!hears(m, event) && n == 0);
    }
    pthread_mutex_unlock(&m->reading);
    return n;
}

static void *clock_thread(void *arg) {
    menus *m = arg;
    int64_t told = -1;
    pthread_mutex_lock(&m->lock);
    while (!m->closing) {
        pthread_mutex_unlock(&m->lock);
        listen(m);
        pthread_mutex_lock(&m->lock);
        if (m->closing) break;
        int64_t time = m->said < 0 ? -1 : clip_time(m, showing(m));
        if (time < 0 || time == told) {
            if (time < 0) told = -1;
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_nsec += TICK_MS * 1000000;
            until.tv_sec += until.tv_nsec / 1000000000;
            until.tv_nsec %= 1000000000;
            pthread_cond_timedwait(&m->moved, &m->lock, &until);
            continue;
        }
        told = time;
        pthread_mutex_unlock(&m->lock);
        bd_set_scr(m->bd, time);
        nanosleep(&(struct timespec){.tv_nsec = TICK_MS / 4 * 1000000}, NULL);
        pthread_mutex_lock(&m->lock);
    }
    pthread_mutex_unlock(&m->lock);
    return NULL;
}

// mpv opens no disc without a title, and passes over one it cannot read.
uint32_t __wrap_bd_get_titles(BLURAY *bd, uint8_t flags, uint32_t min_length) {
    uint32_t n = __real_bd_get_titles(bd, flags, min_length);
    return n ? n : 1;
}

// mpv calls it to start a disc with its menus, and never for a title.
int __wrap_bd_play(BLURAY *bd) {
    menus *m = find(bd, true);
    if (!m) return 0;
    if (!m->clock) {
        if (pthread_create(&m->clock, NULL, clock_thread, m)) return 0;
        kobmpv_bd_menus(true);
    }
    allow_top_menu(m, true);
    return __real_bd_play(bd);
}

static void forget(BLURAY *bd) {
    pthread_mutex_lock(&discs_lock);
    menus **at = &discs;
    while (*at && (*at)->bd != bd) at = &(*at)->next;
    menus *m = *at;
    if (m) *at = m->next;
    pthread_mutex_unlock(&discs_lock);
    if (!m) return;
    if (m->clock) {
        pthread_mutex_lock(&m->lock);
        m->closing = true;
        pthread_cond_signal(&m->moved);
        pthread_mutex_unlock(&m->lock);
        pthread_join(m->clock, NULL);
        kobmpv_bd_menus(false);
    }
    pthread_mutex_destroy(&m->lock);
    pthread_mutex_destroy(&m->reading);
    pthread_cond_destroy(&m->moved);
    bd_free_title_info(m->playlist);
    free(m);
}

void __wrap_bd_close(BLURAY *bd) {
    // Nothing draws any more: mpv has taken its overlay back.
    forget(bd);
    __real_bd_close(bd);
}

static void plays(menus *m, uint32_t playlist) {
    BLURAY_TITLE_INFO *info = bd_get_playlist_info(m->bd, playlist, 0);
    pthread_mutex_lock(&m->lock);
    BLURAY_TITLE_INFO *last = m->playlist;
    m->playlist = info;
    m->jumping = true;
    m->said = -1;
    m->read_to = 0;
    pthread_mutex_unlock(&m->lock);
    bd_free_title_info(last);
}

static void starts_from(menus *m, int64_t time) {
    m->shown = time;
    m->shown_ms = now_ms();
    pthread_cond_signal(&m->moved);
}

static void shows(menus *m, double seconds) {
    int64_t time = (int64_t)(seconds * 90000);
    pthread_mutex_lock(&m->lock);
    if (!m->jumping && time != m->said && clip_time(m, time) >= 0) {
        m->said = time;
        starts_from(m, time);
    }
    pthread_mutex_unlock(&m->lock);
}

static void runs_at(menus *m, double rate) {
    pthread_mutex_lock(&m->lock);
    if (m->said >= 0) starts_from(m, showing(m));
    m->rate = rate;
    pthread_mutex_unlock(&m->lock);
}

static void has_read(menus *m, bool all) {
    int64_t to = all ? INT64_MAX : (int64_t)bd_tell_time(m->bd);
    pthread_mutex_lock(&m->lock);
    if (to > m->read_to) m->read_to = m->playlist && to > (int64_t)m->playlist->duration ? (int64_t)m->playlist->duration : to;
    pthread_mutex_unlock(&m->lock);
}

static void arrived(menus *m) {
    pthread_mutex_lock(&m->lock);
    m->jumping = false;
    m->said = -1;
    pthread_mutex_unlock(&m->lock);
}

static bool shows_nothing_yet(menus *m) {
    pthread_mutex_lock(&m->lock);
    bool yes = m->said < 0 && !m->failed;
    pthread_mutex_unlock(&m->lock);
    return yes;
}

static void fails(menus *m) {
    pthread_mutex_lock(&m->lock);
    m->failed = true;
    pthread_mutex_unlock(&m->lock);
}

static menus *in_stream(stream_t *s) {
    if (!s->priv || !s->info || strcmp(s->info->name, "bd")) return NULL;
    return find(*(BLURAY **)s->priv, false); // the first field of stream_bluray.c's own
}

bool kobmpv_top_menu(stream_t *s) {
    menus *m = in_stream(s);
    return m && atomic_load(&m->top_menu);
}

bool kobmpv_top_menu_changed(stream_t *s) {
    menus *m = in_stream(s);
    if (!m) return false;
    bool now = atomic_load(&m->top_menu), changed = now != m->top_menu_told;
    m->top_menu_told = now;
    return changed;
}

static bool stands(menus *m) {
    pthread_mutex_lock(&m->lock);
    bool yes = m->rate == 0;
    pthread_mutex_unlock(&m->lock);
    return yes;
}

bool kobmpv_disc_waits(stream_t *s) {
    menus *m = in_stream(s);
    return m && stands(m);
}

bool kobmpv_disc_asks_pause(stream_t *s, bool *pause) {
    menus *m = in_stream(s);
    int asks = m ? atomic_exchange(&m->asks, ASKS_NOTHING) : ASKS_NOTHING;
    *pause = asks == ASKS_PAUSE;
    // Every playlist starts with going on, and mpv may have been told to open the disc paused.
    return *pause || (asks == ASKS_PLAY && stands(m));
}

int __wrap_stream_control(stream_t *s, int cmd, void *arg) {
    int result = __real_stream_control(s, cmd, arg);
    if (cmd != STREAM_CTRL_SET_PLAYBACK_TIME && cmd != STREAM_CTRL_SET_PLAYBACK_RATE && cmd != STREAM_CTRL_NAV_DRAIN_ACK &&
        cmd != STREAM_CTRL_GET_NAV_STATE)
        return result;
    menus *m = in_stream(s);
    if (!m) return result;
    if (cmd == STREAM_CTRL_SET_PLAYBACK_TIME) shows(m, *(double *)arg);
    else if (cmd == STREAM_CTRL_SET_PLAYBACK_RATE) runs_at(m, *(double *)arg);
    else if (cmd == STREAM_CTRL_NAV_DRAIN_ACK) arrived(m);
    else if (shows_nothing_yet(m)) ((struct stream_nav_state *)arg)->still_active = true;
    return result;
}

static void hold(BD_EVENT *event) { *event = (BD_EVENT){BD_EVENT_STILL_TIME, 0}; }

static int read_black(menus *m, unsigned char *buf, int len, BD_EVENT *event) {
    size_t n = sizeof(black_picture) - m->black_read;
    if (n > (size_t)len) n = (size_t)len;
    if (n == 0) {
        hold(event);
        return 0;
    }
    memcpy(buf, black_picture + m->black_read, n);
    m->black_read += n;
    *event = (BD_EVENT){BD_EVENT_NONE, 0};
    return (int)n;
}

int __wrap_bd_read_ext(BLURAY *bd, unsigned char *buf, int len, BD_EVENT *event) {
    menus *m = find(bd, false);
    if (!m) return __real_bd_read_ext(bd, buf, len, event);
    int n = read_or_heard(m, buf, len, event);
    m->left_still = false;
    if (n < 0) fails(m);
    if (n > 0) {
        m->played = true;
        m->ended = false;
        m->still_left_ms = 0;
        has_read(m, false);
        return n;
    }
    switch (event->event) {
    case BD_EVENT_IDLE:
        if (n == 0 && !m->played && atomic_load(&m->drawn)) return read_black(m, buf, len, event);
        // Without room for data mpv is waiting for a jump to settle, and asks again at once.
        if (len == 0) nanosleep(&(struct timespec){.tv_nsec = 5000000}, NULL);
        break;
    case BD_EVENT_PLAYLIST:
        plays(m, event->param);
        [[fallthrough]];
    case BD_EVENT_PLAYITEM:
        m->still_left_ms = 0;
        m->ended = false;
        break;
    // Said again until the disc has seen the end shown and goes on. mpv would keep the last pictures
    // back meanwhile, for a second at a time, as more might follow.
    case BD_EVENT_END_OF_TITLE:
        if (m->ended) hold(event);
        else has_read(m, true);
        m->ended = true;
        break;
    case BD_EVENT_STILL_TIME:
        has_read(m, true);
        if (event->param == 0) break;
        if (!still_is_over(m, event->param)) {
            hold(event);
            break;
        }
        // The page's end is no jump to mpv, whose demuxer has met the end of the stream by now and
        // starts again only for one: a place it does not expect makes it one.
        m->left_still = bd_read_skip_still(bd);
        *event = (BD_EVENT){BD_EVENT_STILL, 0};
        break;
    }
    return n;
}

uint64_t __wrap_bd_tell(BLURAY *bd) {
    menus *m = find(bd, false);
    if (m && m->left_still) {
        m->left_still = false;
        return UINT64_MAX;
    }
    return m && !m->played ? m->black_read : __real_bd_tell(bd);
}
