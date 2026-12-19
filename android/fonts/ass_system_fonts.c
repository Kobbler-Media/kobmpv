// Android's system fonts for libass, in the slot its fontconfig provider would take: libass is
// unpatched but built with CONFIG_FONTCONFIG set, so it calls this. Builds against libass's
// private headers: compare it with ass_fontconfig.c whenever LIBASS_VERSION moves.
//
// Nothing is opened until a subtitle needs it, and then from disk: the CJK face alone is 32 MB.

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#define CONFIG_FONTCONFIG 1
#include "ass_fontconfig.h"
#include "ass_fontselect.h"
#include "ass_utils.h"

#define FONTS_DIR "/system/fonts"
// Characters no font has come back with every line that holds them.
#define MISSING_CHARS 64

struct font_file {
    char *name;
    int rank;
    bool added;
    FT_Face face;
};

struct system_fonts {
    FT_Library freetype;
    struct font_file *files;
    int count;
    uint32_t missing[MISSING_CHARS];
    int missing_count;
};

static const char *const not_plain[] = {
    "Bold", "Italic", "Light", "Thin", "Medium", "Black", "Condensed", "Emoji", "Mono", NULL
};

static int rank(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || (strcasecmp(dot, ".ttf") && strcasecmp(dot, ".otf") && strcasecmp(dot, ".ttc")))
        return -1;
    for (int i = 0; not_plain[i]; i++) {
        if (strstr(name, not_plain[i]))
            return -1;
    }
    if (strstr(name, "Serif") || strstr(name, "UI-"))
        return 2;
    return strncmp(name, "NotoSans", 8) ? 1 : 0;
}

static int by_rank(const void *a, const void *b)
{
    const struct font_file *x = a, *y = b;
    return x->rank != y->rank ? x->rank - y->rank : strcmp(x->name, y->name);
}

static void list_files(struct system_fonts *fonts)
{
    DIR *dir = opendir(FONTS_DIR);
    if (!dir)
        return;
    int capacity = 0;
    for (struct dirent *entry; (entry = readdir(dir));) {
        int r = rank(entry->d_name);
        if (r < 0)
            continue;
        if (fonts->count == capacity) {
            int more = capacity ? capacity * 2 : 128;
            struct font_file *files = realloc(fonts->files, more * sizeof(*files));
            if (!files)
                break;
            fonts->files = files;
            capacity = more;
        }
        char *name = strdup(entry->d_name);
        if (name)
            fonts->files[fonts->count++] = (struct font_file){.name = name, .rank = r};
    }
    closedir(dir);
    if (fonts->count)
        qsort(fonts->files, fonts->count, sizeof(*fonts->files), by_rank);
}

static void path_of(const struct font_file *file, char *path, size_t size)
{
    snprintf(path, size, FONTS_DIR "/%s", file->name);
}

static FT_Face open_face(const struct system_fonts *fonts, const struct font_file *file)
{
    char path[512];
    path_of(file, path, sizeof(path));
    FT_Face face = NULL;
    return FT_New_Face(fonts->freetype, path, 0, &face) ? NULL : face;
}

static bool check_glyph(void *font, uint32_t code)
{
    const struct font_file *file = font;
    return code == 0 || (file->face && FT_Get_Char_Index(file->face, code));
}

static void destroy_font(void *font)
{
    struct font_file *file = font;
    if (file->face)
        FT_Done_Face(file->face);
    file->face = NULL;
}

static void destroy(void *priv)
{
    struct system_fonts *fonts = priv;
    for (int i = 0; i < fonts->count; i++)
        free(fonts->files[i].name);
    free(fonts->files);
    free(fonts);
}

// "Noto Sans Hebrew" names NotoSansHebrew-Regular.ttf.
static bool is_family(const char *family, const char *file)
{
    for (; *family; family++) {
        if (*family == ' ')
            continue;
        if (strncasecmp(family, file++, 1))
            return false;
    }
    return *file == '-' || *file == '.';
}

static void match_fonts(void *priv, ASS_Library *lib, ASS_FontProvider *provider, char *name)
{
    struct system_fonts *fonts = priv;
    for (int i = 0; i < fonts->count; i++) {
        struct font_file *file = &fonts->files[i];
        if (file->added || (strcmp(name, file->name) && !is_family(name, file->name)))
            continue;
        file->added = true;
        file->face = open_face(fonts, file);
        if (!file->face)
            continue;
        char path[512];
        path_of(file, path, sizeof(path));
        // The families come from the file itself; get_fallback's answer is matched by this one.
        ASS_FontProviderMetaData meta = {.extended_family = file->name};
        ass_font_provider_add_font(provider, &meta, path, 0, file);
        return;
    }
}

static bool known_missing(const struct system_fonts *fonts, uint32_t code)
{
    for (int i = 0; i < fonts->missing_count && i < MISSING_CHARS; i++) {
        if (fonts->missing[i] == code)
            return true;
    }
    return false;
}

static char *get_fallback(void *priv, ASS_Library *lib, const char *family, uint32_t code)
{
    struct system_fonts *fonts = priv;
    if (known_missing(fonts, code))
        return NULL;
    for (int i = 0; i < fonts->count; i++) {
        if (fonts->files[i].face && check_glyph(&fonts->files[i], code))
            return strdup(fonts->files[i].name);
    }
    for (int i = 0; i < fonts->count; i++) {
        const struct font_file *file = &fonts->files[i];
        FT_Face face = file->added ? NULL : open_face(fonts, file);
        if (!face)
            continue;
        bool has = code == 0 || FT_Get_Char_Index(face, code);
        FT_Done_Face(face);
        if (has)
            return strdup(file->name);
    }
    fonts->missing[fonts->missing_count++ % MISSING_CHARS] = code;
    return NULL;
}

static ASS_FontProviderFuncs callbacks = {
    .check_glyph = check_glyph,
    .destroy_font = destroy_font,
    .destroy_provider = destroy,
    .match_fonts = match_fonts,
    .get_fallback = get_fallback,
};

ASS_FontProvider *ass_fontconfig_add_provider(ASS_Library *lib, ASS_FontSelector *selector,
                                              const char *config, FT_Library ftlib)
{
    struct system_fonts *fonts = calloc(1, sizeof(*fonts));
    if (!fonts)
        return NULL;
    fonts->freetype = ftlib;
    list_files(fonts);
    ASS_FontProvider *provider = ass_font_provider_new(selector, &callbacks, fonts);
    if (!provider)
        destroy(fonts);
    return provider;
}
