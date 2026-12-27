// Plays bodyjar's test discs with their menus and checks what the property disc-top-menu says of
// calling the top menu, to an observer as well as when asked.
//
//   top-menu-test <folder with the discs>
#include <mpv/client.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PATIENCE_MS 20000

static const char *discs, *disc;
static mpv_handle *mpv;
static int observed; // -1 while unavailable

#define check(what) do { if (!(what)) fail(#what, __LINE__); } while (0)

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int asked(void) {
    int value;
    return mpv_get_property(mpv, "disc-top-menu", MPV_FORMAT_FLAG, &value) < 0 ? -1 : value;
}

static void fail(const char *what, int line) {
    printf("%s, line %d: not %s; observed %d, asked %d\n", disc, line, what, observed, asked());
    exit(1);
}

static void follow(void) {
    mpv_event *event = mpv_wait_event(mpv, 0.02);
    if (event->event_id != MPV_EVENT_PROPERTY_CHANGE) return;
    mpv_event_property *property = event->data;
    observed = property->format == MPV_FORMAT_FLAG ? *(int *)property->data : -1;
}

static bool becomes(int wanted) {
    for (int64_t end = now_ms() + PATIENCE_MS; now_ms() < end;) {
        follow();
        if (observed == wanted) return asked() == wanted;
    }
    return false;
}

static bool stays(int wanted, int ms) {
    for (int64_t end = now_ms() + ms; now_ms() < end;) {
        follow();
        if (observed != wanted) return false;
    }
    return asked() == wanted;
}

static bool ever_callable(int ms) {
    for (int64_t end = now_ms() + ms; now_ms() < end;) {
        follow();
        if (observed == 1) return true;
    }
    return asked() == 1;
}

static void play(const char *start, const char *name) {
    char url[4096];
    disc = name;
    snprintf(url, sizeof(url), "bd://%s/%s/%s.iso", start, discs, name);
    observed = -1;
    mpv = mpv_create();
    const char *options[][2] = {{"config", "no"}, {"vo", "null"}, {"ao", "null"}, {"cache-pause", "no"}, {"audio-buffer", "1"},
                                {"demuxer-lavf-analyzeduration", "0.1"}, {"demuxer-lavf-o", "max_probe_packets=1"}};
    for (size_t i = 0; i < sizeof(options) / sizeof(*options); i++)
        check(mpv_set_option_string(mpv, options[i][0], options[i][1]) >= 0);
    check(mpv_initialize(mpv) >= 0);
    check(mpv_observe_property(mpv, 0, "disc-top-menu", MPV_FORMAT_FLAG) >= 0);
    check(mpv_command(mpv, (const char *[]){"loadfile", url, NULL}) >= 0);
}

static void stop(void) {
    check(mpv_command(mpv, (const char *[]){"stop", NULL}) >= 0);
    check(becomes(-1));
    mpv_terminate_destroy(mpv);
    printf("%s: ok\n", disc);
}

static void send(const char *action) { check(mpv_command(mpv, (const char *[]){"discnav", action, NULL}) >= 0); }

static void hdmv_opening_and_menu(void) {
    play("menu", "hdmv-pages");
    check(becomes(0));
    send("menu");
    check(stays(0, 500));
    check(becomes(1));
    stop();
}

static void hdmv_without_a_top_menu(void) {
    play("menu", "hdmv-logic");
    check(!ever_callable(8000));
    check(observed == 0);
    stop();
}

static void bdj_titles_with_and_without_the_mask(void) {
    play("menu", "bdj-titles");
    check(becomes(1));
    check(stays(1, 2000));
    send("right");
    check(becomes(0));
    send("menu");
    check(stays(0, 1500));
    send("right");
    check(becomes(1));
    check(stays(1, 1500));
    send("menu");
    check(stays(1, 1500));
    stop();
}

static void a_playlist_without_menus(void) {
    play("mpls/0", "hdmv-popup");
    check(becomes(0));
    check(stays(0, 2000));
    stop();
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    discs = argv[1];
    setvbuf(stdout, NULL, _IOLBF, 0);
    hdmv_opening_and_menu();
    hdmv_without_a_top_menu();
    bdj_titles_with_and_without_the_mask();
    a_playlist_without_menus();
}
