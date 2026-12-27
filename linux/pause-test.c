// Plays bodyjar's test discs that pause: what a disc's own menu pauses, mpv pauses, and the other way round,
// and the menu goes on under a paused film.
//
//   pause-test <folder with the discs>
#include "discs.h"

#include <math.h>

static const double home_s = 3.003, film_s = 30.03;

static double number(const char *property) {
    double value;
    return mpv_get_property(mpv, property, MPV_FORMAT_DOUBLE, &value) < 0 ? -1 : value;
}

static bool becomes(const char *property, int wanted) {
    for (int64_t end = now_ms() + 3000; now_ms() < end; mpv_wait_event(mpv, 0.02))
        if (flag(property) == wanted) return true;
    return false;
}

static bool lasts(double seconds) {
    for (int64_t end = now_ms() + PATIENCE_MS; now_ms() < end; mpv_wait_event(mpv, 0.02))
        if (fabs(number("duration") - seconds) < 0.05) return true;
    return false;
}

static void pass_ms(int ms) {
    for (int64_t end = now_ms() + ms; now_ms() < end;) mpv_wait_event(mpv, 0.02);
}

static bool moves(void) {
    pass_ms(300);
    double before = number("time-pos");
    pass_ms(700);
    return number("time-pos") > before;
}

static void press(const char *action) {
    send(action);
    pass_ms(300);
}

static void set_pause(int paused) { check(mpv_set_property(mpv, "pause", MPV_FORMAT_FLAG, &paused) >= 0); }

static void film(const char *name) {
    play("menu", name);
    pass_ms(4000);
    check(moves());
}

static void popup(void) {
    send("popup");
    check(becomes("disc-menu-active", 1));
    pass_ms(300);
}

static void the_menu_pauses_and_resumes(void) {
    film("bdj-transport");
    popup();
    for (int time = 0; time < 2; time++) {
        press("select");
        check(becomes("pause", 1));
        check(!moves());
        press("select");
        check(becomes("pause", 0));
        check(moves());
    }
    end();
}

static void the_player_resumes_what_the_menu_paused(void) {
    film("bdj-transport");
    popup();
    press("select");
    check(becomes("pause", 1));
    set_pause(0);
    check(moves());
    press("select");
    check(becomes("pause", 1));
    end();
}

static void the_menu_resumes_what_the_player_paused(void) {
    film("bdj-transport");
    set_pause(1);
    popup();
    check(!moves());
    press("select");
    check(becomes("pause", 0));
    check(moves());
    end();
}

static void a_menu_opens_and_closes_over_a_paused_film(void) {
    film("hdmv-popup");
    set_pause(1);
    popup();
    send("popup");
    check(becomes("disc-menu-active", 0));
    check(flag("pause") == 1);
    check(!moves());
    end();
}

static void leaving_a_paused_film_plays(void) {
    film("bdj-transport");
    popup();
    press("select");
    check(becomes("pause", 1));
    for (int i = 0; i < 3; i++) press("right");
    press("select");
    check(lasts(home_s));
    check(becomes("pause", 0));
    press("select");
    check(lasts(film_s));
    check(moves());
    end();
}

static void a_disc_opened_paused_stays_so(void) {
    play("menu", "bdj-transport");
    set_pause(1);
    check(lasts(film_s));
    pass_ms(1500);
    check(flag("pause") == 1);
    set_pause(0);
    check(moves());
    end();
}

int main(int argc, char **argv) {
    open_discs(argc, argv);
    the_menu_pauses_and_resumes();
    the_player_resumes_what_the_menu_paused();
    the_menu_resumes_what_the_player_paused();
    a_menu_opens_and_closes_over_a_paused_film();
    leaving_a_paused_film_plays();
    a_disc_opened_paused_stays_so();
}
