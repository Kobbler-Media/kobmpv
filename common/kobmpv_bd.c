// Lets mpv's bd:// open a Blu-ray image over HTTP. bodyjar opens a device that is no directory as
// an image file through libbluray's file hook, so an http(s):// one is answered with a file read
// by FFmpeg's HTTP client. Only public functions are used, so mpv stays unpatched.
#include "kobmpv_bd.h"

#include <libavformat/avio.h>
#include <libavutil/dict.h>
#include <libbluray/filesystem.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// A disc's metadata is read in scattered small pieces: whole chunks turn hundreds of them into a
// few range requests. One starts where it is asked for, as what is wanted next mostly lies a little
// further on.
#define CHUNK_SIZE (1 << 20)
#define CHUNK_ALIGN (1 << 16)
#define CHUNKS 12
// How many are had in advance while the reads follow each other. For a title mpv does that itself, and more
// would only take a slow TV's CPU from the decoder as it starts. With menus the network's hiccups would show.
#define AHEAD 1
#define AHEAD_WITH_MENUS 6

typedef struct {
    int64_t start; // -1 while it holds nothing
    int len;
    unsigned used;
    uint8_t *data;
} chunk;

typedef struct {
    BD_FILE_H file;
    AVIOContext *io; // the loading thread's, once there is one
    int64_t size, at;

    pthread_t loader;
    pthread_mutex_t lock;
    pthread_cond_t wanted, loaded;
    chunk chunks[CHUNKS];
    unsigned clock;
    int64_t want; // where the chunk a read waits for starts, or -1
    int64_t read_to; // from the server
    const chunk *last; // read from
    bool in_a_row;
    bool failed;
    atomic_bool closing;
} image;

static BD_FILE_OPEN previous_file_open;
static char *ca_file;
static pthread_mutex_t install_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int menus_running;

void kobmpv_bd_menus(bool run) { atomic_fetch_add(&menus_running, run ? 1 : -1); }

static chunk *held(image *img, int64_t pos) {
    for (int i = 0; i < CHUNKS; i++) {
        chunk *c = &img->chunks[i];
        if (c->start >= 0 && pos >= c->start && pos < c->start + c->len) return c;
    }
    return NULL;
}

static int64_t next_to_load(image *img) {
    if (img->want >= 0 && !img->failed && !held(img, img->want)) {
        // FFmpeg reads through a small gap rather than seek over it.
        int64_t gap = img->want - img->read_to;
        return gap > 0 && gap <= CHUNK_SIZE - CHUNK_ALIGN ? img->read_to : img->want;
    }
    int ahead = !img->in_a_row ? 0 : atomic_load(&menus_running) ? AHEAD_WITH_MENUS : AHEAD;
    const chunk *c = img->last;
    for (int i = 0; i < ahead && c; i++) {
        int64_t start = c->start + c->len;
        if (start >= img->size) break;
        if (!(c = held(img, start))) return start;
    }
    return -1;
}

static int load(image *img, int64_t start, uint8_t *data) {
    int got = 0;
    if (avio_seek(img->io, start, SEEK_SET) != start) return 0;
    while (got < CHUNK_SIZE) {
        int n = avio_read(img->io, data + got, CHUNK_SIZE - got);
        if (n <= 0) break;
        got += n;
    }
    return got;
}

static void read_on(image *img, const chunk *c, bool in_a_row) {
    img->last = c;
    img->in_a_row = in_a_row;
    pthread_cond_signal(&img->wanted);
}

static void *loader(void *arg) {
    image *img = arg;
    pthread_mutex_lock(&img->lock);
    while (!atomic_load(&img->closing)) {
        int64_t start = next_to_load(img);
        if (start < 0) {
            pthread_cond_wait(&img->wanted, &img->lock);
            continue;
        }
        chunk *c = &img->chunks[0];
        for (int i = 1; i < CHUNKS; i++)
            if (img->chunks[i].used < c->used) c = &img->chunks[i];
        c->start = -1;
        if (img->last == c) img->last = NULL;
        if (!c->data) c->data = malloc(CHUNK_SIZE);
        pthread_mutex_unlock(&img->lock);
        int got = c->data ? load(img, start, c->data) : 0;
        pthread_mutex_lock(&img->lock);
        img->read_to = start + got;
        bool wanted = img->want >= start && img->want < start + CHUNK_SIZE;
        if (got > 0) {
            *c = (chunk){start, got, ++img->clock, c->data};
            if (wanted) img->want = -1;
        } else if (wanted) {
            img->failed = true;
        } else {
            // What nobody waits for yet is asked for again when it is read.
            img->in_a_row = false;
        }
        pthread_cond_broadcast(&img->loaded);
    }
    pthread_mutex_unlock(&img->lock);
    return NULL;
}

static const chunk *chunk_at(image *img, int64_t pos) {
    chunk *c = held(img, pos);
    bool next = img->last && pos == img->last->start + img->last->len;
    if (c) {
        if (c != img->last) read_on(img, c, next && img->in_a_row);
    } else {
        img->want = pos - pos % CHUNK_ALIGN;
        img->failed = false;
        pthread_cond_signal(&img->wanted);
        while (!(c = held(img, pos)) && img->want >= 0 && !img->failed) pthread_cond_wait(&img->loaded, &img->lock);
        img->want = -1;
        if (c) read_on(img, c, next);
    }
    if (c) c->used = ++img->clock;
    return c;
}

static int64_t image_read(BD_FILE_H *file, uint8_t *buf, int64_t size) {
    image *img = file->internal;
    int64_t done = 0;
    pthread_mutex_lock(&img->lock);
    while (done < size && img->at < img->size) {
        const chunk *c = chunk_at(img, img->at);
        if (!c) break;
        int64_t n = c->len - (img->at - c->start);
        if (n > size - done) n = size - done;
        memcpy(buf + done, c->data + (img->at - c->start), (size_t)n);
        img->at += n;
        done += n;
    }
    pthread_mutex_unlock(&img->lock);
    return done;
}

static int64_t image_seek(BD_FILE_H *file, int64_t offset, int32_t origin) {
    image *img = file->internal;
    int64_t to = offset + (origin == SEEK_CUR ? img->at : origin == SEEK_END ? img->size : 0);
    return to < 0 ? -1 : (img->at = to);
}

static int64_t image_tell(BD_FILE_H *file) { return ((image *)file->internal)->at; }

static int image_eof(BD_FILE_H *file) {
    image *img = file->internal;
    return img->at >= img->size;
}

static int64_t image_write(BD_FILE_H *file, const uint8_t *buf, int64_t size) {
    (void)file; (void)buf; (void)size;
    return -1;
}

static void image_free(image *img) {
    avio_closep(&img->io);
    for (int i = 0; i < CHUNKS; i++) free(img->chunks[i].data);
    pthread_mutex_destroy(&img->lock);
    pthread_cond_destroy(&img->wanted);
    pthread_cond_destroy(&img->loaded);
    free(img);
}

static void image_close(BD_FILE_H *file) {
    image *img = file->internal;
    pthread_mutex_lock(&img->lock);
    atomic_store(&img->closing, true);
    pthread_cond_signal(&img->wanted);
    pthread_mutex_unlock(&img->lock);
    pthread_join(img->loader, NULL);
    image_free(img);
}

static int is_closing(void *img) { return atomic_load(&((image *)img)->closing); }

static int is_http(const char *path) { return !strncmp(path, "http://", 7) || !strncmp(path, "https://", 8); }

static BD_FILE_H *file_open(const char *path, const char *mode) {
    if (!is_http(path)) return previous_file_open(path, mode);
    if (mode[0] != 'r') return NULL;
    image *img = calloc(1, sizeof(*img));
    if (!img) return NULL;
    pthread_mutex_init(&img->lock, NULL);
    pthread_cond_init(&img->wanted, NULL);
    pthread_cond_init(&img->loaded, NULL);
    for (int i = 0; i < CHUNKS; i++) img->chunks[i].start = -1;
    img->want = -1;
    AVDictionary *opts = NULL;
    pthread_mutex_lock(&install_lock);
    if (ca_file) av_dict_set(&opts, "ca_file", ca_file, 0);
    pthread_mutex_unlock(&install_lock);
    // Bounded requests finish, so a seek reuses the connection rather than paying a new TLS
    // handshake, which costs a slow TV's CPU most of a second.
    av_dict_set(&opts, "multiple_requests", "1", 0);
    av_dict_set_int(&opts, "request_size", CHUNK_SIZE, 0);
    av_dict_set(&opts, "reconnect", "1", 0);
    av_dict_set(&opts, "rw_timeout", "15000000", 0);
    av_dict_set(&opts, "user_agent", "kobmpv", 0);
    int err = avio_open2(&img->io, path, AVIO_FLAG_READ, &(AVIOInterruptCB){is_closing, img}, &opts);
    av_dict_free(&opts);
    if (err >= 0) img->size = avio_size(img->io);
    img->file = (BD_FILE_H){
        .internal = img,
        .close = image_close,
        .seek = image_seek,
        .tell = image_tell,
        .eof = image_eof,
        .read = image_read,
        .write = image_write,
    };
    // The beginning, which lists the disc's files, comes with opening it.
    chunk *first = &img->chunks[0];
    if (img->size > 0 && (first->data = malloc(CHUNK_SIZE))) first->len = load(img, 0, first->data);
    first->start = 0;
    img->read_to = first->len;
    first->used = img->clock = 1;
    img->last = first;
    img->in_a_row = true;
    if (first->len > 0 && !pthread_create(&img->loader, NULL, loader, img)) return &img->file;
    image_free(img);
    return NULL;
}

__attribute__((visibility("default")))
void kobmpv_bd_install(const char *tls_ca_file) {
    pthread_mutex_lock(&install_lock);
    free(ca_file);
    ca_file = tls_ca_file && tls_ca_file[0] ? strdup(tls_ca_file) : NULL;
    if (!previous_file_open) previous_file_open = bd_register_file(file_open);
    pthread_mutex_unlock(&install_lock);
}
