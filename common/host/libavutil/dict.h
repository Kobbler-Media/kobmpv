// The parts of FFmpeg's header kobmpv_bd.c uses, for its test.
#pragma once

#include <stdint.h>

typedef struct AVDictionary AVDictionary;
int av_dict_set(AVDictionary **pm, const char *key, const char *value, int flags);
int av_dict_set_int(AVDictionary **pm, const char *key, int64_t value, int flags);
void av_dict_free(AVDictionary **m);
