/*
 * The shell's copied text (ui/pocketui/pos_clipboard.h): what it keeps, its
 * bound, what it drops from what it is given, that a new copy leaves nothing
 * of the old one, and that text copied in a private tab goes when it is told
 * to - and only that text.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pos_clipboard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
static int failed;

static void check(const char *name, int ok)
{
    checks++;
    if (ok) {
        printf("ok   %s\n", name);
    } else {
        printf("FAIL %s\n", name);
        failed++;
    }
}

int main(void)
{
    char *big = malloc(POS_CLIPBOARD_MAX * 2 + 8);
    const char *got;
    size_t i;

    check("it starts empty", !pos_clipboard_has() && pos_clipboard_get()[0] == '\0' && !pos_clipboard_is_private());
    pos_clipboard_set("https://example.com/a?b=1");
    check("text is kept as it was copied", pos_clipboard_has() &&
                                               strcmp(pos_clipboard_get(), "https://example.com/a?b=1") == 0);
    pos_clipboard_set("two\nlines\twith\x01 controls\x7f and caf\xc3\xa9");
    check("control characters are dropped, a line break and UTF-8 kept",
          strcmp(pos_clipboard_get(), "two\nlineswith controls and caf\xc3\xa9") == 0);

    /* a new copy leaves nothing of a longer old one */
    memset(big, 'S', 3000);
    big[3000] = '\0';
    pos_clipboard_set(big);
    pos_clipboard_set("x");
    got = pos_clipboard_get();
    for (i = 1; i <= POS_CLIPBOARD_MAX && got[i] == '\0'; i++) {
    }
    check("a new copy leaves no byte of the old one behind it", strcmp(got, "x") == 0 && i == POS_CLIPBOARD_MAX + 1);

    /* the bound, at a character boundary */
    for (i = 0; i < POS_CLIPBOARD_MAX * 2; i += 2) {
        memcpy(big + i, "\xc3\xa6", 2);
    }
    big[i] = '\0';
    pos_clipboard_set("ab");
    pos_clipboard_set(big);
    got = pos_clipboard_get();
    check("a long text is cut at the bound", strlen(got) <= POS_CLIPBOARD_MAX && strlen(got) >= POS_CLIPBOARD_MAX - 1);
    check("never inside a character", strlen(got) % 2 == 0 && (unsigned char)got[strlen(got) - 1] == 0xa6);

    pos_clipboard_set("");
    check("an empty copy empties it", !pos_clipboard_has());
    pos_clipboard_set("y");
    pos_clipboard_set(NULL);
    check("so does none at all", !pos_clipboard_has());

    /* private text */
    pos_clipboard_set_private("https://secret.example/token");
    check("text copied in a private tab is kept, and marked", pos_clipboard_has() && pos_clipboard_is_private() &&
                                                                  strcmp(pos_clipboard_get(),
                                                                         "https://secret.example/token") == 0);
    pos_clipboard_drop_private();
    got = pos_clipboard_get();
    for (i = 0; i <= POS_CLIPBOARD_MAX && got[i] == '\0'; i++) {
    }
    check("and goes, every byte, when the private session ends", !pos_clipboard_has() && !pos_clipboard_is_private() &&
                                                                     i == POS_CLIPBOARD_MAX + 1);
    pos_clipboard_set("https://ordinary.example/");
    pos_clipboard_drop_private();
    check("ordinary text is not touched by that", strcmp(pos_clipboard_get(), "https://ordinary.example/") == 0);
    pos_clipboard_set_private("private");
    pos_clipboard_set("copied over it");
    pos_clipboard_drop_private();
    check("nor is what was copied over private text", strcmp(pos_clipboard_get(), "copied over it") == 0 &&
                                                          !pos_clipboard_is_private());
    pos_clipboard_set("ordinary");
    pos_clipboard_set_private("private again");
    pos_clipboard_drop_private();
    check("private text copied over ordinary text goes all the same", !pos_clipboard_has());
    pos_clipboard_set_private("");
    check("nothing copied privately is nothing to drop", !pos_clipboard_is_private());

    free(big);
    printf("pos_clipboard_test: %d check(s), %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
