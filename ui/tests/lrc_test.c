/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* A .lrc file's encoding is found and its text comes out as UTF-8. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void legacy(const char *s, int n, char *out, int cap){ (void)s; snprintf(out, (size_t)cap, "legacy %d", n); }
#define LRC_LEGACY_TEXT legacy
#include "lrc.h"

static char out[256];
#define IS(raw, want) do { lrc_file_text((const unsigned char *)(raw), (int)sizeof(raw) - 1, out, sizeof out); \
    if(strcmp(out, want)){ printf("line %d: \"%s\"\n", __LINE__, out); return 1; } } while(0)

int main(void)
{
    IS("[00:01.00]plain", "[00:01.00]plain");
    IS("", "");
    IS("[00:01.00]Мосты తెలుగు", "[00:01.00]Мосты తెలుగు");
    IS("\xFF\xFE[\0\x1C\x04>\x04", "[Мо");
    IS("\xFE\xFF\0[\x04\x1C\x04>", "[Мо");
    IS("[\0\x1C\x04>\x04", "[Мо");                     /* UTF-16 without its mark */
    IS("\0[\x04\x1C\x04>", "[Мо");
    IS("[1]\xCC\xEE\xF1\xF2\xFB", "legacy 8");         /* CP1251 */
    IS("[1]Мосты \xFF end", "[1]Мосты ? end");         /* one bad byte does not spoil a UTF-8 file */
    puts("lrc_test: all passed");
    return 0;
}
