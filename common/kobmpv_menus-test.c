// kobmpv_menus.c between a mpv that reads as mpv does and a disc that does as it is told.
#include "kobmpv_menus.c"

#include <assert.h>
#include <stdio.h>

static int menus_running;
void kobmpv_bd_menus(bool run) { menus_running += run ? 1 : -1; }

static BD_EVENT next;
static int data;
static uint64_t place;
static int skipped, can_skip = 1;
static _Atomic int64_t scr;
static void *draw_handle;
static bd_argb_overlay_proc_f draw_proc;
static BLURAY *const disc = (BLURAY *)&place;

static BLURAY_CLIP_INFO clips[] = {
    {.start_time = 0, .in_time = 900000, .out_time = 1800000},
    {.start_time = 900000, .in_time = 4500000, .out_time = 5400000},
};
static BLURAY_TITLE_INFO title = {.clip_count = 2, .clips = clips, .duration = 1800000};

int __real_stream_control(stream_t *s, int cmd, void *arg) { (void)s; (void)cmd; (void)arg; return 7; }
BLURAY_TITLE_INFO *bd_get_playlist_info(BLURAY *bd, uint32_t playlist, unsigned angle) {
    (void)bd; (void)angle;
    return playlist == 1 ? &title : NULL;
}
void bd_free_title_info(BLURAY_TITLE_INFO *info) { assert(!info || info == &title); }
void bd_set_scr(BLURAY *bd, int64_t pts) { (void)bd; scr = pts; }
static uint64_t read_to; // playlist time
uint64_t bd_tell_time(BLURAY *bd) { (void)bd; return read_to; }
static uint32_t titles;
uint32_t __real_bd_get_titles(BLURAY *bd, uint8_t flags, uint32_t min_length) { (void)bd; (void)flags; (void)min_length; return titles; }
static BLURAY_DISC_INFO disc_info;
const BLURAY_DISC_INFO *bd_get_disc_info(BLURAY *bd) { (void)bd; return &disc_info; }
int __real_bd_play(BLURAY *bd) { (void)bd; return 1; }
void __real_bd_close(BLURAY *bd) { (void)bd; }
uint64_t __real_bd_tell(BLURAY *bd) { (void)bd; return place; }
static BD_EVENT queued[3];
static _Atomic int waiting;
int bd_get_event(BLURAY *bd, BD_EVENT *e) {
    (void)bd;
    if (!waiting) return 0;
    *e = queued[(int)(sizeof(queued) / sizeof(*queued)) - waiting];
    waiting--;
    return 1;
}
int bd_read_skip_still(BLURAY *bd) { (void)bd; skipped++; return can_skip; }

int __real_bd_read_ext(BLURAY *bd, unsigned char *buf, int len, BD_EVENT *event) {
    (void)bd; (void)buf;
    *event = next;
    if (next.event == BD_EVENT_STILL) next = (BD_EVENT){0};
    int n = data < len ? data : len;
    place += n;
    return n;
}

void __real_bd_register_argb_overlay_proc(BLURAY *bd, void *handle, bd_argb_overlay_proc_f func, BD_ARGB_BUFFER *buf) {
    (void)bd; (void)buf;
    draw_handle = handle;
    draw_proc = func;
}

static int drawn;
static void mpv_draws(void *handle, const BD_ARGB_OVERLAY *ov) { assert(handle == &drawn && ov); drawn++; }

static unsigned char buf[2 * sizeof(black_picture)];
static BD_EVENT event;
static int read_disc(int len) { return __wrap_bd_read_ext(disc, buf, len, &event); }
static bool holds(void) { return read_disc(sizeof(buf)) == 0 && event.event == BD_EVENT_STILL_TIME && event.param == 0; }
static void wait_ms(int ms) { nanosleep(&(struct timespec){.tv_sec = ms / 1000, .tv_nsec = ms % 1000 * 1000000L}, NULL); }

static void start(void) {
    next = (BD_EVENT){0};
    data = skipped = 0;
    place = read_to = 0;
    can_skip = 1;
    __wrap_bd_register_argb_overlay_proc(disc, &drawn, mpv_draws, NULL);
    __wrap_bd_play(disc);
}

static void overlay(uint32_t pixel) {
    draw_proc(draw_handle, &(BD_ARGB_OVERLAY){.cmd = BD_ARGB_OVERLAY_DRAW, .w = 1, .h = 1, .stride = 1, .argb = &pixel});
}

static void a_timed_page_stands_for_its_time_once_it_is_all_shown(void) {
    start();
    data = 192;
    assert(read_disc(192) == 192);
    data = 0;
    next = (BD_EVENT){BD_EVENT_STILL_TIME, 1};
    assert(holds());
    wait_ms(1200); // mpv plays out what it has read
    int reads = 0;
    for (; holds(); reads++) {
        assert(skipped == 0);
        wait_ms(50);
    }
    assert(reads > 12 && reads < 25);
    assert(event.event == BD_EVENT_STILL && event.param == 0 && skipped == 1);
    assert(__wrap_bd_tell(disc) != place);
    assert(__wrap_bd_tell(disc) == place);
    __wrap_bd_close(disc);
}

static void the_last_page_ends_where_it_is(void) {
    start();
    data = 192;
    read_disc(192);
    data = 0;
    can_skip = 0;
    next = (BD_EVENT){BD_EVENT_STILL_TIME, 1};
    while (holds()) wait_ms(50);
    assert(__wrap_bd_tell(disc) == place);
    __wrap_bd_close(disc);
}

static void a_page_held_until_a_key_is_left_alone(void) {
    start();
    next = (BD_EVENT){BD_EVENT_STILL_TIME, 0};
    assert(holds() && skipped == 0);
    __wrap_bd_close(disc);
}

static void a_disc_that_draws_before_it_plays_gets_a_black_picture(void) {
    start();
    next = (BD_EVENT){BD_EVENT_IDLE, 0};
    assert(read_disc(sizeof(buf)) == 0 && event.event == BD_EVENT_IDLE);
    overlay(0x00ffffff);
    assert(read_disc(sizeof(buf)) == 0 && event.event == BD_EVENT_IDLE);
    drawn = 0;
    overlay(0x80ffffff);
    assert(drawn == 1);
    assert(read_disc(1000) == 1000 && event.event == BD_EVENT_NONE);
    assert(__wrap_bd_tell(disc) == 1000);
    assert(read_disc(sizeof(buf)) == (int)sizeof(black_picture) - 1000);
    assert(!memcmp(buf, black_picture + 1000, sizeof(black_picture) - 1000));
    assert(holds());

    next = (BD_EVENT){BD_EVENT_PLAYLIST, 1};
    assert(read_disc(0) == 0 && event.event == BD_EVENT_PLAYLIST);
    next = (BD_EVENT){0};
    data = 192;
    assert(read_disc(192) == 192 && __wrap_bd_tell(disc) == 192);
    data = 0;
    next = (BD_EVENT){BD_EVENT_IDLE, 0};
    assert(read_disc(192) == 0 && event.event == BD_EVENT_IDLE);
    __wrap_bd_close(disc);
}

static void the_end_of_a_clip_is_held_until_the_disc_goes_on(void) {
    start();
    next = (BD_EVENT){BD_EVENT_END_OF_TITLE, 0};
    assert(read_disc(192) == 0 && event.event == BD_EVENT_END_OF_TITLE);
    assert(holds() && holds());
    next = (BD_EVENT){BD_EVENT_PLAYLIST, 1};
    read_disc(192);
    next = (BD_EVENT){BD_EVENT_END_OF_TITLE, 0};
    assert(read_disc(192) == 0 && event.event == BD_EVENT_END_OF_TITLE);
    __wrap_bd_close(disc);
}

static void a_disc_of_nothing_but_menus_opens(void) {
    titles = 0;
    assert(__wrap_bd_get_titles(disc, 0, 0) == 1);
    titles = 3;
    assert(__wrap_bd_get_titles(disc, 0, 0) == 3);
}

static stream_t stream = {.info = &(stream_info_t){"bd"}, .priv = &(struct { BLURAY *bd; }){(BLURAY *)&place}};

static int64_t told(double seconds) {
    scr = -1;
    assert(__wrap_stream_control(&stream, STREAM_CTRL_SET_PLAYBACK_TIME, &seconds) == 7);
    wait_ms(20);
    return scr;
}

static void the_disc_hears_the_time_without_being_read(void) {
    start();
    assert(told(1) == -1);
    next = (BD_EVENT){BD_EVENT_PLAYLIST, 1};
    read_disc(192);
    assert(told(1) == -1); // still the last playlist's
    __wrap_stream_control(&stream, STREAM_CTRL_NAV_DRAIN_ACK, NULL);
    assert(told(1) == 990000);
    assert(told(12) == 4680000);
    assert(told(25) == -1);
    __wrap_bd_close(disc);
    assert(told(1) == -1);
}

static void allows(uint32_t forbidden) {
    next = (BD_EVENT){BD_EVENT_UO_MASK_CHANGED, forbidden};
    read_disc(192);
}

static void the_top_menu_can_be_called_while_the_disc_has_one_and_allows_it(void) {
    disc_info.top_menu_supported = 1;
    start();
    assert(kobmpv_top_menu(&stream));
    assert(kobmpv_top_menu_changed(&stream) && !kobmpv_top_menu_changed(&stream));
    allows(BLURAY_UO_MENU_CALL | BLURAY_UO_TITLE_SEARCH);
    assert(event.event == BD_EVENT_UO_MASK_CHANGED);
    assert(!kobmpv_top_menu(&stream));
    assert(kobmpv_top_menu_changed(&stream) && !kobmpv_top_menu_changed(&stream));
    allows(BLURAY_UO_TITLE_SEARCH);
    assert(kobmpv_top_menu(&stream));
    __wrap_bd_close(disc);
    assert(!kobmpv_top_menu(&stream));

    disc_info.top_menu_supported = 0;
    start();
    assert(!kobmpv_top_menu(&stream));
    allows(0);
    assert(!kobmpv_top_menu(&stream) && !kobmpv_top_menu_changed(&stream));
    __wrap_bd_close(disc);
}

static bool never_ends(void) {
    struct stream_nav_state nav = {0};
    __wrap_stream_control(&stream, STREAM_CTRL_GET_NAV_STATE, &nav);
    return nav.still_active;
}

static void a_jump_before_the_first_picture_is_no_end(void) {
    start();
    assert(never_ends());
    next = (BD_EVENT){BD_EVENT_PLAYLIST, 1};
    read_disc(192);
    __wrap_stream_control(&stream, STREAM_CTRL_NAV_DRAIN_ACK, NULL);
    assert(never_ends());
    told(1);
    assert(!never_ends());
    __wrap_stream_control(&stream, STREAM_CTRL_NAV_DRAIN_ACK, NULL);
    assert(never_ends());
    data = -1;
    read_disc(192);
    assert(!never_ends());
    __wrap_bd_close(disc);
    assert(!never_ends());
}

static void rate(double r) { __wrap_stream_control(&stream, STREAM_CTRL_SET_PLAYBACK_RATE, &r); }
static bool about(int64_t pts) { return scr >= pts - 4500 && scr <= pts + 4500; }

static void time_runs_on_under_a_picture_shown_for_long(void) {
    start();
    next = (BD_EVENT){BD_EVENT_PLAYLIST, 1};
    read_disc(192);
    next = (BD_EVENT){0};
    data = 192;
    read_to = 900000 + 18000; // the second clip has a picture 0.2 s in
    read_disc(192);
    __wrap_stream_control(&stream, STREAM_CTRL_NAV_DRAIN_ACK, NULL);
    told(10);
    wait_ms(80);
    assert(about(4500000 + 9000));
    told(10); // mpv says the same as long as the picture stands
    wait_ms(300);
    assert(scr == 4500000 + 18000); // and nothing is shown that was not read
    data = 0;
    next = (BD_EVENT){BD_EVENT_END_OF_TITLE, 0};
    read_disc(192);
    told(19.9);
    wait_ms(200);
    assert(scr == 5400000);
    told(12);
    rate(0);
    int64_t paused = scr;
    wait_ms(150);
    assert(scr - paused < 4500);
    rate(2);
    wait_ms(100);
    assert(scr - paused > 9000);
    __wrap_bd_close(disc);
}

static bool asks_to(bool pause) {
    bool asked;
    return kobmpv_disc_asks_pause(&stream, &asked) && asked == pause;
}

static bool asks_nothing(void) { return !kobmpv_disc_asks_pause(&stream, &(bool){0}); }

static void a_disc_s_pause_is_the_player_s(void) {
    start();
    next = (BD_EVENT){BD_EVENT_STILL, 0};
    read_disc(192);
    assert(asks_nothing()); // each playlist starts with it, also one mpv was told to open paused
    next = (BD_EVENT){BD_EVENT_STILL, 1};
    assert(read_disc(192) == 0 && event.event == BD_EVENT_NONE);
    assert(asks_to(true) && asks_nothing() && !kobmpv_disc_waits(&stream));
    rate(0);
    assert(kobmpv_disc_waits(&stream));
    next = (BD_EVENT){BD_EVENT_STILL, 0};
    read_disc(192);
    assert(asks_to(false) && asks_nothing());
    rate(1);
    assert(!kobmpv_disc_waits(&stream));
    __wrap_bd_close(disc);
    assert(asks_nothing() && !kobmpv_disc_waits(&stream));
}

static void a_disc_is_heard_while_nothing_is_read(void) {
    disc_info.top_menu_supported = 1;
    start();
    rate(0);
    queued[0] = (BD_EVENT){BD_EVENT_UO_MASK_CHANGED, BLURAY_UO_MENU_CALL};
    queued[1] = (BD_EVENT){BD_EVENT_STILL, 0};
    queued[2] = (BD_EVENT){BD_EVENT_PLAYLIST, 1};
    waiting = 3;
    wait_ms(200);
    assert(waiting == 0 && asks_to(false) && !kobmpv_top_menu(&stream));
    data = 192;
    for (int i = 0; i < 3; i++) assert(read_disc(192) == 0 && event.event == queued[i].event && event.param == queued[i].param);
    assert(read_disc(192) == 192 && event.event == BD_EVENT_NONE);
    __wrap_bd_close(disc);
    disc_info.top_menu_supported = 0;
}

static void an_image_is_read_ahead_while_its_menus_run(void) {
    start();
    __wrap_bd_play(disc);
    assert(menus_running == 1);
    __wrap_bd_close(disc);
    assert(menus_running == 0);
}

static void a_title_is_none_of_our_business(void) {
    data = 0;
    next = (BD_EVENT){BD_EVENT_STILL_TIME, 5};
    assert(read_disc(192) == 0 && event.param == 5);
    __wrap_bd_close(disc);
    assert(menus_running == 0);
}

int main(void) {
    a_timed_page_stands_for_its_time_once_it_is_all_shown();
    the_last_page_ends_where_it_is();
    a_page_held_until_a_key_is_left_alone();
    a_disc_that_draws_before_it_plays_gets_a_black_picture();
    the_end_of_a_clip_is_held_until_the_disc_goes_on();
    a_disc_of_nothing_but_menus_opens();
    the_top_menu_can_be_called_while_the_disc_has_one_and_allows_it();
    the_disc_hears_the_time_without_being_read();
    time_runs_on_under_a_picture_shown_for_long();
    a_jump_before_the_first_picture_is_no_end();
    a_disc_s_pause_is_the_player_s();
    a_disc_is_heard_while_nothing_is_read();
    an_image_is_read_ahead_while_its_menus_run();
    a_title_is_none_of_our_business();
    puts("menus: ok");
}
