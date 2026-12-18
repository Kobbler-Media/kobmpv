// Lets mpv's bd:// open a Blu-ray image over HTTP. libbluray takes a device it can list as a
// directory for an unpacked disc, and reads it through its file and directory hooks; these
// present an http(s):// image as that directory, reading the image's UDF file system with
// libudfread over FFmpeg's HTTP client. Only libbluray's public hooks are used, so mpv and
// libbluray stay unpatched. (libbluray's own image-through-hook path seeks with its arguments
// swapped, so the image can't simply be handed to it as a file.)
#include "kobmpv_bd.h"

#include <libavformat/avio.h>
#include <libavutil/dict.h>
#include <libbluray/filesystem.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <udfread/blockinput.h>
#include <udfread/udfread.h>

#define BLOCK 2048
// libbluray reads its metadata as scattered small reads (every playlist on the disc, then the
// clip info): whole chunks turn hundreds of them into a few range requests.
#define CHUNK_SIZE (1 << 20)
#define CHUNKS 8

typedef struct {
    int64_t start;
    int len;
    unsigned used;
    uint8_t *data;
} chunk;

typedef struct image {
    struct udfread_block_input input;
    char *url;
    AVIOContext *io;
    int64_t size;
    unsigned clock;
    chunk chunks[CHUNKS];
    pthread_mutex_t io_lock;
    udfread *udf;
    int users;
    // From a "#playlist=N" suffix on the device: the only playlist BDMV/PLAYLIST lists.
    char playlist[16];
} image;

static BD_FILE_OPEN previous_file_open;
static BD_DIR_OPEN previous_dir_open;
static char *ca_file;
static pthread_mutex_t images_lock = PTHREAD_MUTEX_INITIALIZER;
// The last image opened stays open between libbluray's opens of its files.
static image *current;

static chunk *chunk_at(image *img, int64_t pos) {
    int64_t start = pos - pos % CHUNK_SIZE;
    chunk *victim = &img->chunks[0];
    for (int i = 0; i < CHUNKS; i++) {
        chunk *c = &img->chunks[i];
        if (c->len > 0 && c->start == start) {
            c->used = ++img->clock;
            return c;
        }
        if (c->used < victim->used) victim = c;
    }
    if (!victim->data && !(victim->data = malloc(CHUNK_SIZE))) return NULL;
    victim->len = 0;
    if (avio_seek(img->io, start, SEEK_SET) != start) return NULL;
    int got = 0;
    while (got < CHUNK_SIZE) {
        int n = avio_read(img->io, victim->data + got, CHUNK_SIZE - got);
        if (n <= 0) break;
        got += n;
    }
    if (got <= 0) return NULL;
    victim->start = start;
    victim->len = got;
    victim->used = ++img->clock;
    return victim;
}

static int input_read(struct udfread_block_input *input, uint32_t lba, void *buf, uint32_t nblocks, int flags) {
    (void)flags;
    image *img = (image *)input;
    int64_t pos = (int64_t)lba * BLOCK, end = pos + (int64_t)nblocks * BLOCK, at = pos;
    if (end > img->size) end = img->size;
    pthread_mutex_lock(&img->io_lock);
    while (at < end) {
        chunk *c = chunk_at(img, at);
        if (!c || at - c->start >= c->len) break;
        int64_t n = c->len - (at - c->start);
        if (n > end - at) n = end - at;
        memcpy((uint8_t *)buf + (at - pos), c->data + (at - c->start), (size_t)n);
        at += n;
    }
    pthread_mutex_unlock(&img->io_lock);
    return (int)((at - pos) / BLOCK);
}

static uint32_t input_size(struct udfread_block_input *input) { return (uint32_t)(((image *)input)->size / BLOCK); }

static int input_close(struct udfread_block_input *input) {
    (void)input;
    return 0;
}

static void image_free(image *img) {
    if (img->udf) udfread_close(img->udf);
    avio_closep(&img->io);
    for (int i = 0; i < CHUNKS; i++) free(img->chunks[i].data);
    pthread_mutex_destroy(&img->io_lock);
    free(img->url);
    free(img);
}

static image *image_open(const char *device) {
    char url[4096];
    snprintf(url, sizeof(url), "%s", device);
    char *suffix = strstr(url, "#playlist=");
    int playlist = suffix ? atoi(suffix + 10) : -1;
    if (suffix) *suffix = 0;
    AVDictionary *opts = NULL;
    if (ca_file) av_dict_set(&opts, "ca_file", ca_file, 0);
    // Bounded requests finish, so a seek reuses the connection rather than paying a new TLS
    // handshake, which costs a slow TV's CPU most of a second.
    av_dict_set(&opts, "multiple_requests", "1", 0);
    av_dict_set_int(&opts, "request_size", CHUNK_SIZE, 0);
    av_dict_set(&opts, "reconnect", "1", 0);
    av_dict_set(&opts, "rw_timeout", "15000000", 0);
    av_dict_set(&opts, "user_agent", "kobmpv", 0);
    image *img = calloc(1, sizeof(*img));
    if (!img) return NULL;
    pthread_mutex_init(&img->io_lock, NULL);
    img->url = strdup(device);
    if (playlist >= 0) snprintf(img->playlist, sizeof(img->playlist), "%05d.mpls", playlist);
    int err = avio_open2(&img->io, url, AVIO_FLAG_READ, NULL, &opts);
    av_dict_free(&opts);
    if (err >= 0) img->size = avio_size(img->io);
    img->input.read = input_read;
    img->input.size = input_size;
    img->input.close = input_close;
    if (!img->url || img->size <= 0 || !(img->udf = udfread_init()) || udfread_open_input(img->udf, &img->input) < 0) {
        image_free(img);
        return NULL;
    }
    return img;
}

static void release(image *img) {
    pthread_mutex_lock(&images_lock);
    if (--img->users == 0 && img != current) image_free(img);
    pthread_mutex_unlock(&images_lock);
}

// The image a path names (the image itself, or a file or directory inside it), with the path
// within it; held until release().
static image *acquire(const char *path, const char **inner) {
    pthread_mutex_lock(&images_lock);
    image *img = current;
    size_t len = img ? strlen(img->url) : 0;
    if (img && !strncmp(path, img->url, len) && (path[len] == 0 || path[len] == '/')) {
        *inner = path + len;
    } else {
        img = image_open(path);
        if (img) {
            if (current && current->users == 0) image_free(current);
            current = img;
            *inner = "";
        }
    }
    if (img) img->users++;
    pthread_mutex_unlock(&images_lock);
    return img;
}

static int is_http(const char *path) { return !strncmp(path, "http://", 7) || !strncmp(path, "https://", 8); }

typedef struct {
    image *img;
    UDFFILE *file;
} open_file;

static int64_t file_seek(BD_FILE_H *f, int64_t offset, int32_t origin) {
    return udfread_file_seek(((open_file *)f->internal)->file, offset, origin);
}

static int64_t file_tell(BD_FILE_H *f) { return udfread_file_tell(((open_file *)f->internal)->file); }

static int file_eof(BD_FILE_H *f) {
    UDFFILE *file = ((open_file *)f->internal)->file;
    return udfread_file_tell(file) >= udfread_file_size(file);
}

static int64_t file_read(BD_FILE_H *f, uint8_t *buf, int64_t size) {
    return udfread_file_read(((open_file *)f->internal)->file, buf, (size_t)size);
}

static int64_t file_write(BD_FILE_H *f, const uint8_t *buf, int64_t size) {
    (void)f; (void)buf; (void)size;
    return -1;
}

static void file_close(BD_FILE_H *f) {
    open_file *of = f->internal;
    udfread_file_close(of->file);
    release(of->img);
    free(of);
    free(f);
}

static BD_FILE_H *hooked_file_open(const char *path, const char *mode) {
    if (!is_http(path)) return previous_file_open(path, mode);
    if (mode[0] != 'r') return NULL;
    const char *inner;
    image *img = acquire(path, &inner);
    if (!img) return NULL;
    BD_FILE_H *f = calloc(1, sizeof(*f));
    open_file *of = calloc(1, sizeof(*of));
    UDFFILE *file = *inner ? udfread_file_open(img->udf, inner) : NULL;
    if (!f || !of || !file) {
        if (file) udfread_file_close(file);
        free(f);
        free(of);
        release(img);
        return NULL;
    }
    of->img = img;
    of->file = file;
    f->internal = of;
    f->close = file_close;
    f->seek = file_seek;
    f->tell = file_tell;
    f->eof = file_eof;
    f->read = file_read;
    f->write = file_write;
    return f;
}

typedef struct {
    image *img;
    UDFDIR *dir;
    int playlists;
} open_dir;

static int dir_read(BD_DIR_H *d, BD_DIRENT *entry) {
    struct udfread_dirent e;
    open_dir *od = d->internal;
    while (udfread_readdir(od->dir, &e)) {
        if (!strcmp(e.d_name, ".") || !strcmp(e.d_name, "..")) continue;
        if (od->playlists && od->img->playlist[0] && strcasecmp(e.d_name, od->img->playlist)) continue;
        snprintf(entry->d_name, sizeof(entry->d_name), "%s", e.d_name);
        return 0;
    }
    return 1;
}

static void dir_close(BD_DIR_H *d) {
    open_dir *od = d->internal;
    udfread_closedir(od->dir);
    release(od->img);
    free(od);
    free(d);
}

static BD_DIR_H *hooked_dir_open(const char *path) {
    if (!is_http(path)) return previous_dir_open(path);
    const char *inner;
    image *img = acquire(path, &inner);
    if (!img) return NULL;
    BD_DIR_H *d = calloc(1, sizeof(*d));
    open_dir *od = calloc(1, sizeof(*od));
    UDFDIR *dir = udfread_opendir(img->udf, *inner ? inner : "/");
    if (!d || !od || !dir) {
        if (dir) udfread_closedir(dir);
        free(d);
        free(od);
        release(img);
        return NULL;
    }
    od->img = img;
    od->dir = dir;
    // libbluray parses every playlist it is shown to list the disc's titles, one HTTP round
    // trip after another, before it opens the one asked for.
    od->playlists = !strcasecmp(inner, "/BDMV/PLAYLIST") || !strcasecmp(inner, "BDMV/PLAYLIST");
    d->internal = od;
    d->read = dir_read;
    d->close = dir_close;
    return d;
}

void kobmpv_bd_install(const char *tls_ca_file) {
    pthread_mutex_lock(&images_lock);
    free(ca_file);
    ca_file = tls_ca_file && tls_ca_file[0] ? strdup(tls_ca_file) : NULL;
    if (!previous_file_open) {
        previous_file_open = bd_register_file(hooked_file_open);
        previous_dir_open = bd_register_dir(hooked_dir_open);
    }
    pthread_mutex_unlock(&images_lock);
}
