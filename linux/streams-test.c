// Plays bodyjar's test discs whose menus pick a sound track and subtitles, and checks that these are the
// ones that play.
//
//   streams-test <folder with the discs>
#include "discs.h"

#include <inttypes.h>

/* -1 for none. */
static int64_t playing(const char *type) {
    char property[64];
    int64_t pid;
    snprintf(property, sizeof(property), "current-tracks/%s/src-id", type);
    return mpv_get_property(mpv, property, MPV_FORMAT_INT64, &pid) < 0 ? -1 : pid;
}

static bool plays(const char *type, int64_t pid) {
    for (int64_t end = now_ms() + 8000; now_ms() < end; mpv_wait_event(mpv, 0.02))
        if (playing(type) == pid) return true;
    printf("%s %" PRId64 "\n", type, playing(type));
    return false;
}

static void press(const char *action) {
    send(action);
    for (int64_t end = now_ms() + 300; now_ms() < end;) mpv_wait_event(mpv, 0.02);
}

static void pick(int item) {
    press("popup");
    for (int i = 0; i < 3; i++) press("left");
    for (int i = 0; i < item; i++) press("right");
    press("select");
}

static void the_menu_picks_the_streams(const char *name) {
    play("menu", name);
    check(plays("audio", 4352));
    for (int64_t end = now_ms() + 3000; now_ms() < end;) mpv_wait_event(mpv, 0.02);
    check(plays("sub", -1));
    pick(1);
    check(plays("sub", 4609));
    pick(2);
    check(plays("audio", 4353));
    check(plays("sub", 4609));
    end();
}

int main(int argc, char **argv) {
    open_discs(argc, argv);
    the_menu_picks_the_streams("bdj-transport");
    the_menu_picks_the_streams("hdmv-popup");
}
