// kobmpv_bd.c between a disc that reads here and there and a server that counts what it is asked for.
#include "kobmpv_bd.c"

#include <assert.h>
#include <time.h>

#define MIB (INT64_C(1) << 20)
#define SIZE (64 * MIB + 5000)

struct AVIOContext { int64_t at; };
static AVIOContext server;
static atomic_int requests;
static int64_t broken_from = INT64_MAX;
static BD_FILE_OPEN opener;

static uint8_t byte_at(int64_t pos) { return (uint8_t)(pos * 31 + (pos >> 13)); }

int av_dict_set(AVDictionary **pm, const char *key, const char *value, int flags) { (void)pm; (void)key; (void)value; (void)flags; return 0; }
int av_dict_set_int(AVDictionary **pm, const char *key, int64_t value, int flags) { (void)pm; (void)key; (void)value; (void)flags; return 0; }
void av_dict_free(AVDictionary **m) { (void)m; }
int avio_open2(AVIOContext **s, const char *url, int flags, const AVIOInterruptCB *cb, AVDictionary **options) {
    (void)url; (void)flags; (void)cb; (void)options;
    *s = &server;
    return 0;
}
int avio_closep(AVIOContext **s) { *s = NULL; return 0; }
int64_t avio_size(AVIOContext *s) { (void)s; return SIZE; }
int64_t avio_seek(AVIOContext *s, int64_t offset, int whence) { (void)whence; requests++; return s->at = offset; }
int avio_read(AVIOContext *s, unsigned char *buf, int size) {
    int64_t end = broken_from < SIZE ? broken_from : SIZE;
    if (s->at >= end) return -1;
    if (size > 70000) size = 70000;
    if (size > end - s->at) size = (int)(end - s->at);
    for (int i = 0; i < size; i++) buf[i] = byte_at(s->at + i);
    s->at += size;
    return size;
}

BD_FILE_OPEN bd_register_file(BD_FILE_OPEN p) { opener = p; return p; }

static BD_FILE_H *open_image(void) {
    requests = 0;
    BD_FILE_H *f = opener("https://server/disc.iso", "rb");
    assert(f);
    return f;
}

static bool reads(BD_FILE_H *f, int64_t pos, int64_t size) {
    uint8_t *buf = malloc((size_t)size);
    f->seek(f, pos, SEEK_SET);
    bool right = f->read(f, buf, size) == size && f->tell(f) == pos + size;
    for (int64_t i = 0; right && i < size; i++) right = buf[i] == byte_at(pos + i);
    free(buf);
    return right;
}

// What is had in advance arrives by itself.
static int settled_requests(void) {
    nanosleep(&(struct timespec){.tv_nsec = 100000000}, NULL);
    return requests;
}

static void every_byte_is_the_images(void) {
    BD_FILE_H *f = open_image();
    unsigned seed = 1;
    for (int i = 0; i < 300; i++) {
        int64_t size = 1 + rand_r(&seed) % (3 * MIB);
        assert(reads(f, rand_r(&seed) % (SIZE - size), size));
    }
    assert(reads(f, SIZE - 5000, 5000) && f->eof(f));
    uint8_t past[10];
    assert(f->read(f, past, 10) == 0);
    f->close(f);
}

static void pieces_a_little_further_on_need_no_request(void) {
    BD_FILE_H *f = open_image();
    assert(reads(f, 9 * MIB - 100000, 1000));
    int before = settled_requests();
    assert(reads(f, 9 * MIB + 500000, 1000));
    assert(reads(f, 1000, 1000) && reads(f, MIB + 1000, 1000));
    assert(settled_requests() == before && before == 3);
    f->close(f);
}

static void a_small_gap_is_read_through(void) {
    BD_FILE_H *f = open_image();
    settled_requests();
    assert(reads(f, 2 * MIB + 300000, 1000) && reads(f, 2 * MIB, 1000));
    assert(settled_requests() == 3);
    f->close(f);
}

static int had_in_advance(void) {
    BD_FILE_H *f = open_image();
    assert(reads(f, 20 * MIB, 1000) && reads(f, 21 * MIB, 1000));
    int count = settled_requests() - 4; // the image's first two, and these
    f->close(f);
    return count;
}

static void reading_on_fetches_ahead_and_more_so_with_menus(void) {
    assert(had_in_advance() == AHEAD);
    kobmpv_bd_menus(true);
    assert(had_in_advance() == AHEAD_WITH_MENUS);
    kobmpv_bd_menus(false);
}

static void a_server_that_fails_is_asked_again(void) {
    BD_FILE_H *f = open_image();
    broken_from = 30 * MIB;
    assert(!reads(f, 30 * MIB + 1000, 1000) && !reads(f, 30 * MIB - 1000, 2000));
    broken_from = INT64_MAX;
    assert(reads(f, 30 * MIB + 1000, 1000) && reads(f, 30 * MIB - 1000, 2000));
    f->close(f);
}

int main(void) {
    kobmpv_bd_install(NULL);
    every_byte_is_the_images();
    pieces_a_little_further_on_need_no_request();
    a_small_gap_is_read_through();
    reading_on_fetches_ahead_and_more_so_with_menus();
    a_server_that_fails_is_asked_again();
    kobmpv_bd_install(NULL);
    puts("images over HTTP: ok");
}
