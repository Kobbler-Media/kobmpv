// What the tests of bodyjar's discs share: one disc at a time, played with libmpv.
#pragma once
#include <mpv/client.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PATIENCE_MS 20000

static const char *discs, *disc;
static mpv_handle *mpv;

#define check(what) do { if (!(what)) fail(#what, __LINE__); } while (0)

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* -1 while unavailable. */
static int flag(const char *property) {
    int value;
    return mpv_get_property(mpv, property, MPV_FORMAT_FLAG, &value) < 0 ? -1 : value;
}

static void fail(const char *what, int line) {
    printf("%s, line %d: not %s; pause %d, disc-menu-active %d, disc-top-menu %d\n", disc, line, what, flag("pause"),
           flag("disc-menu-active"), flag("disc-top-menu"));
    exit(1);
}

static void play(const char *start, const char *name) {
    char url[4096];
    disc = name;
    snprintf(url, sizeof(url), "bd://%s/%s/%s.iso", start, discs, name);
    mpv = mpv_create();
    const char *options[][2] = {{"config", "no"}, {"vo", "null"}, {"ao", "null"}, {"cache-pause", "no"}, {"audio-buffer", "1"},
                                {"demuxer-lavf-analyzeduration", "0.1"}, {"demuxer-lavf-o", "max_probe_packets=1"}};
    for (size_t i = 0; i < sizeof(options) / sizeof(*options); i++)
        check(mpv_set_option_string(mpv, options[i][0], options[i][1]) >= 0);
    check(mpv_initialize(mpv) >= 0);
    check(mpv_command(mpv, (const char *[]){"loadfile", url, NULL}) >= 0);
}

static void send(const char *action) { check(mpv_command(mpv, (const char *[]){"discnav", action, NULL}) >= 0); }

static void end(void) {
    mpv_terminate_destroy(mpv);
    printf("%s: ok\n", disc);
}

static void open_discs(int argc, char **argv) {
    if (argc != 2) exit(2);
    discs = argv[1];
    setvbuf(stdout, NULL, _IOLBF, 0);
}
