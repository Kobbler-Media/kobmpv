// Plays bodyjar's test discs with their menus and checks what the property disc-top-menu says of
// calling the top menu, to an observer as well as when asked.
//
//   top-menu-test <folder with the discs>
#include "discs.h"

static int observed; // -1 while unavailable

static int asked(void) { return flag("disc-top-menu"); }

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

static void start(const char *from, const char *name) {
    observed = -1;
    play(from, name);
    check(mpv_observe_property(mpv, 0, "disc-top-menu", MPV_FORMAT_FLAG) >= 0);
}

static void stop(void) {
    check(mpv_command(mpv, (const char *[]){"stop", NULL}) >= 0);
    check(becomes(-1));
    end();
}

static void hdmv_opening_and_menu(void) {
    start("menu", "hdmv-pages");
    check(becomes(0));
    send("menu");
    check(stays(0, 500));
    check(becomes(1));
    stop();
}

static void hdmv_without_a_top_menu(void) {
    start("menu", "hdmv-logic");
    check(!ever_callable(8000));
    check(observed == 0);
    stop();
}

static void bdj_titles_with_and_without_the_mask(void) {
    start("menu", "bdj-titles");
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
    start("mpls/0", "hdmv-popup");
    check(becomes(0));
    check(stays(0, 2000));
    stop();
}

int main(int argc, char **argv) {
    open_discs(argc, argv);
    hdmv_opening_and_menu();
    hdmv_without_a_top_menu();
    bdj_titles_with_and_without_the_mask();
    a_playlist_without_menus();
}
