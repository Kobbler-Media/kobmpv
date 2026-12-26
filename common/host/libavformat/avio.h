// The parts of FFmpeg's header kobmpv_bd.c uses, for its test.
#pragma once

#include <stdint.h>
#include <stdio.h>

#include "libavutil/dict.h"

#define AVIO_FLAG_READ 1

typedef struct AVIOContext AVIOContext;
typedef struct AVIOInterruptCB {
    int (*callback)(void *);
    void *opaque;
} AVIOInterruptCB;

int avio_open2(AVIOContext **s, const char *url, int flags, const AVIOInterruptCB *cb, AVDictionary **options);
int avio_closep(AVIOContext **s);
int64_t avio_size(AVIOContext *s);
int64_t avio_seek(AVIOContext *s, int64_t offset, int whence);
int avio_read(AVIOContext *s, unsigned char *buf, int size);
