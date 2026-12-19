#pragma once

// The window an app lays over the video for mpv's subtitles. The app's thread gives it and takes
// it back at any time; vo_mediacodec_embed finds it by the video window's wid and paints it from
// its subtitle thread.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <android/native_window.h>

struct subtitle_window;

struct subtitle_window *subtitle_window_New(void);
// Only once nothing can find it any more: mpv is gone.
void subtitle_window_Free(struct subtitle_window *sub);

// Before mpv is told the same wid. 0 for none.
void subtitle_window_SetVideo(struct subtitle_window *sub, int64_t wid);
struct subtitle_window *subtitle_window_Find(int64_t wid);

// Takes its own reference. With NULL, nothing paints the old window once this returns.
void subtitle_window_Set(struct subtitle_window *sub, ANativeWindow *window, int width, int height);

// Holds the window until subtitle_window_Release. False, and nothing held, without one.
bool subtitle_window_Acquire(struct subtitle_window *sub, int *width, int *height);

// Copies what changed of a premultiplied BGRA picture of the window's size, or all of it onto a
// window that has not been painted since it was set. NULL pixels clear the window.
void subtitle_window_Paint(struct subtitle_window *sub, const uint8_t *pixels, ptrdiff_t stride,
                           ARect changed);
void subtitle_window_Release(struct subtitle_window *sub);
