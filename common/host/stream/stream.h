// The little of mpv's stream/stream.h that kobmpv_menus.c needs, for its test.
#pragma once

enum { STREAM_CTRL_SET_PLAYBACK_TIME, STREAM_CTRL_SET_PLAYBACK_RATE, STREAM_CTRL_NAV_DRAIN_ACK, STREAM_CTRL_GET_NAV_STATE };

struct stream_nav_state {
    bool still_active;
};

typedef struct {
    const char *name;
} stream_info_t;

typedef struct stream {
    const stream_info_t *info;
    void *priv;
} stream_t;
