/*
 * The shell's one piece of copied text. See pos_clipboard.h.
 *
 * Nothing here opens a file, a socket or a log: the text is in this array
 * and nowhere else (tests/browser_lint.sh holds that).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pos_clipboard.h"

#include <string.h>

static char clip[POS_CLIPBOARD_MAX + 1];
static bool clip_private;

static void keep(const char *text, bool is_private)
{
    size_t n = text ? strlen(text) : 0;
    size_t i;
    size_t o = 0;

    if (n > POS_CLIPBOARD_MAX) {
        n = POS_CLIPBOARD_MAX;
        while (n > 0 && ((unsigned char)text[n] & 0xc0) == 0x80) {
            n--;
        }
    }
    /* What was there goes entirely, whatever the length of what comes. */
    memset(clip, 0, sizeof(clip));
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];

        if ((c < 0x20 && c != '\n') || c == 0x7f) {
            continue;
        }
        clip[o++] = (char)c;
    }
    clip[o] = '\0';
    clip_private = is_private && o > 0;
}

void pos_clipboard_set(const char *text)
{
    keep(text, false);
}

void pos_clipboard_set_private(const char *text)
{
    keep(text, true);
}

void pos_clipboard_drop_private(void)
{
    if (clip_private) {
        keep(NULL, false);
    }
}

const char *pos_clipboard_get(void)
{
    return clip;
}

bool pos_clipboard_has(void)
{
    return clip[0] != '\0';
}

bool pos_clipboard_is_private(void)
{
    return clip_private;
}
