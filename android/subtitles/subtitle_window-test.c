#include <stdio.h>
#include <string.h>

#include "subtitle_window.h"

#define W 6
#define H 4
#define STRIDE 8

// Posts buffers in turn as a BufferQueue does: the next one lacks what the last post changed.
struct ANativeWindow {
    int refs, posts, fail_lock;
    uint32_t buffers[2][H * STRIDE];
    ARect missing[2];
    int back;
};

void ANativeWindow_acquire(ANativeWindow *w) { w->refs++; }
void ANativeWindow_release(ANativeWindow *w) { w->refs--; }
int32_t ANativeWindow_setBuffersGeometry(ANativeWindow *w, int32_t width, int32_t height, int32_t format)
{
    (void)w;
    return width == W && height == H && format == WINDOW_FORMAT_RGBA_8888 ? 0 : -1;
}
static ARect Union(ARect a, ARect b)
{
    if (a.left >= a.right) return b;
    if (b.left >= b.right) return a;
    return (ARect){a.left < b.left ? a.left : b.left, a.top < b.top ? a.top : b.top,
                   a.right > b.right ? a.right : b.right, a.bottom > b.bottom ? a.bottom : b.bottom};
}
int32_t ANativeWindow_lock(ANativeWindow *w, ANativeWindow_Buffer *buffer, ARect *dirty)
{
    if (w->fail_lock) return -1;
    w->missing[!w->back] = Union(w->missing[!w->back], *dirty);
    *dirty = Union(*dirty, w->missing[w->back]);
    w->missing[w->back] = (ARect){0};
    *buffer = (ANativeWindow_Buffer){.width = W, .height = H, .stride = STRIDE, .bits = w->buffers[w->back]};
    return 0;
}
int32_t ANativeWindow_unlockAndPost(ANativeWindow *w)
{
    w->posts++;
    w->back = !w->back;
    return 0;
}

static int failures;
#define CHECK(what) do { if (!(what)) { printf("line %d: %s\n", __LINE__, #what); failures++; } } while (0)

static void Fresh(ANativeWindow *w)
{
    memset(w, 0, sizeof(*w));
    memset(w->buffers, 0xAA, sizeof(w->buffers));
}

// BGRA in memory, as mpv draws it.
static void Put(uint8_t *pixels, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    memcpy(pixels + (y * W + x) * 4, (uint8_t[]){b, g, r, a}, 4);
}

static int Shows(const ANativeWindow *w, const uint8_t *pixels)
{
    const uint8_t *shown = (const uint8_t *)w->buffers[!w->back];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            const uint8_t *s = shown + (y * STRIDE + x) * 4, *p = pixels + (y * W + x) * 4;
            if (s[0] != p[2] || s[1] != p[1] || s[2] != p[0] || s[3] != p[3]) return 0;
        }
    }
    return 1;
}

static void Paint(struct subtitle_window *sub, const uint8_t *pixels, ARect changed)
{
    int w = 0, h = 0;
    if (!subtitle_window_Acquire(sub, &w, &h)) return;
    CHECK(w == W && h == H);
    subtitle_window_Paint(sub, pixels, W * 4, changed);
    subtitle_window_Release(sub);
}

int main(void)
{
    const ARect none = {0};
    const uint8_t blank[W * H * 4] = {0};
    uint8_t pixels[W * H * 4] = {0};
    ANativeWindow first, second;
    Fresh(&first);
    Fresh(&second);

    struct subtitle_window *sub = subtitle_window_New(), *other = subtitle_window_New();
    subtitle_window_SetVideo(sub, 42);
    subtitle_window_SetVideo(other, 43);
    CHECK(subtitle_window_Find(42) == sub && subtitle_window_Find(43) == other && !subtitle_window_Find(44));

    Paint(sub, pixels, none);
    subtitle_window_Set(sub, &first, W, H);
    CHECK(first.refs == 1 && first.posts == 0);

    Put(pixels, 1, 1, 10, 20, 30, 40);
    Paint(sub, pixels, none);
    CHECK(first.posts == 1 && Shows(&first, pixels));

    Paint(sub, pixels, none);
    CHECK(first.posts == 1);

    // Each change reaches both buffers, a smaller one after a larger one included.
    Put(pixels, 5, 3, 50, 60, 70, 80);
    Paint(sub, pixels, (ARect){5, 3, 6, 4});
    CHECK(first.posts == 2 && Shows(&first, pixels));
    Put(pixels, 0, 0, 1, 2, 3, 4);
    Paint(sub, pixels, (ARect){0, 0, 1, 1});
    CHECK(Shows(&first, pixels));
    Put(pixels, 1, 1, 0, 0, 0, 0);
    Paint(sub, pixels, (ARect){1, 1, 2, 2});
    CHECK(Shows(&first, pixels));

    // A window that could not be locked is painted whole the next time.
    second.fail_lock = 1;
    subtitle_window_Set(sub, &second, W, H);
    CHECK(first.refs == 0 && second.refs == 1);
    Paint(sub, pixels, none);
    second.fail_lock = 0;
    Paint(sub, pixels, none);
    CHECK(second.posts == 1 && Shows(&second, pixels));

    second.fail_lock = 1;
    Put(pixels, 2, 2, 5, 6, 7, 8);
    Paint(sub, pixels, (ARect){2, 2, 3, 3});
    second.fail_lock = 0;
    Paint(sub, pixels, none);
    CHECK(Shows(&second, pixels));

    Paint(sub, NULL, none);
    CHECK(Shows(&second, blank));

    int posts = second.posts;
    subtitle_window_Set(sub, NULL, 0, 0);
    Paint(sub, pixels, (ARect){0, 0, W, H});
    CHECK(second.posts == posts && second.refs == 0);

    subtitle_window_Set(sub, &first, W, H);
    subtitle_window_Free(sub);
    CHECK(first.refs == 0 && !subtitle_window_Find(42) && subtitle_window_Find(43) == other);
    subtitle_window_Free(other);

    if (!failures) printf("subtitle window: ok\n");
    return failures != 0;
}
