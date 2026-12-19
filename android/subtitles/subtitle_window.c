#include "subtitle_window.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

struct subtitle_window {
    struct subtitle_window *next;
    int64_t wid;
    pthread_mutex_t lock;
    ANativeWindow *window;
    int width, height;
    bool painted;
};

static pthread_mutex_t list_lock = PTHREAD_MUTEX_INITIALIZER;
static struct subtitle_window *list;

struct subtitle_window *subtitle_window_New(void)
{
    struct subtitle_window *sub = calloc(1, sizeof(*sub));
    pthread_mutex_init(&sub->lock, NULL);
    pthread_mutex_lock(&list_lock);
    sub->next = list;
    list = sub;
    pthread_mutex_unlock(&list_lock);
    return sub;
}

void subtitle_window_Free(struct subtitle_window *sub)
{
    pthread_mutex_lock(&list_lock);
    for (struct subtitle_window **at = &list; *at; at = &(*at)->next) {
        if (*at == sub) {
            *at = sub->next;
            break;
        }
    }
    pthread_mutex_unlock(&list_lock);
    if (sub->window)
        ANativeWindow_release(sub->window);
    pthread_mutex_destroy(&sub->lock);
    free(sub);
}

void subtitle_window_SetVideo(struct subtitle_window *sub, int64_t wid)
{
    pthread_mutex_lock(&list_lock);
    sub->wid = wid;
    pthread_mutex_unlock(&list_lock);
}

struct subtitle_window *subtitle_window_Find(int64_t wid)
{
    pthread_mutex_lock(&list_lock);
    struct subtitle_window *sub = list;
    while (sub && sub->wid != wid)
        sub = sub->next;
    pthread_mutex_unlock(&list_lock);
    return sub;
}

void subtitle_window_Set(struct subtitle_window *sub, ANativeWindow *window, int width, int height)
{
    if (window) {
        ANativeWindow_acquire(window);
        ANativeWindow_setBuffersGeometry(window, width, height, WINDOW_FORMAT_RGBA_8888);
    }
    pthread_mutex_lock(&sub->lock);
    ANativeWindow *old = sub->window;
    sub->window = window;
    sub->width = width;
    sub->height = height;
    sub->painted = false;
    pthread_mutex_unlock(&sub->lock);
    if (old)
        ANativeWindow_release(old);
}

bool subtitle_window_Acquire(struct subtitle_window *sub, int *width, int *height)
{
    pthread_mutex_lock(&sub->lock);
    if (!sub->window || sub->width <= 0 || sub->height <= 0) {
        pthread_mutex_unlock(&sub->lock);
        return false;
    }
    *width = sub->width;
    *height = sub->height;
    return true;
}

static void copy_row(uint8_t *restrict dst, const uint8_t *restrict bgra, int count)
{
    for (int x = 0; x < count; x++) {
        dst[4 * x + 0] = bgra[4 * x + 2];
        dst[4 * x + 1] = bgra[4 * x + 1];
        dst[4 * x + 2] = bgra[4 * x + 0];
        dst[4 * x + 3] = bgra[4 * x + 3];
    }
}

static int clamp(int v, int max) { return v < 0 ? 0 : v > max ? max : v; }

void subtitle_window_Paint(struct subtitle_window *sub, const uint8_t *pixels, ptrdiff_t stride,
                           ARect changed)
{
    const ARect all = {0, 0, sub->width, sub->height};
    ARect dirty = sub->painted && pixels ? changed : all;
    if (dirty.left >= dirty.right || dirty.top >= dirty.bottom)
        return;

    // Locking grows the rectangle to whatever the buffer it hands out is missing.
    ANativeWindow_Buffer buffer;
    sub->painted = false;
    if (ANativeWindow_lock(sub->window, &buffer, &dirty) != 0)
        return;
    int right = clamp(dirty.right, buffer.width), bottom = clamp(dirty.bottom, buffer.height);
    int left = clamp(dirty.left, right);
    int copied = pixels ? clamp(right, sub->width) - left : 0;
    if (copied < 0)
        copied = 0;
    for (int y = clamp(dirty.top, bottom); y < bottom; y++) {
        uint8_t *row = (uint8_t *)buffer.bits + ((ptrdiff_t)y * buffer.stride + left) * 4;
        int count = y < sub->height ? copied : 0;
        if (count)
            copy_row(row, pixels + y * stride + left * 4, count);
        memset(row + count * 4, 0, (size_t)(right - left - count) * 4);
    }
    sub->painted = ANativeWindow_unlockAndPost(sub->window) == 0;
}

void subtitle_window_Release(struct subtitle_window *sub)
{
    pthread_mutex_unlock(&sub->lock);
}
