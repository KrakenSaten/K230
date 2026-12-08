/*
 * The shell's one piece of copied text. See pos_clipboard.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pos_clipboard.h"

#include <string.h>

static char clip[POS_CLIPBOARD_MAX + 1];

void pos_clipboard_set(const char *text)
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
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];

        if ((c < 0x20 && c != '\n') || c == 0x7f) {
            continue;
        }
        clip[o++] = (char)c;
    }
    clip[o] = '\0';
}

const char *pos_clipboard_get(void)
{
    return clip;
}

bool pos_clipboard_has(void)
{
    return clip[0] != '\0';
}
