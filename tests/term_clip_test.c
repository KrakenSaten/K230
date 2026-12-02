/*
 * Terminal: selecting text on the screen and pasting text safely
 * (apps/terminal/term_clip.c), against a real term_screen.
 *
 * What must hold whatever the app does with it: a selection gives back the
 * text a person saw (no trailing blanks, a line break between lines, none
 * inside a wrapped line), it stays on its text when the view scrolls, and
 * nothing that comes out of term_clip_sanitize() can press Enter or drive
 * the program in front - no control character survives it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "term_clip.h"

#include <stdio.h>
#include <string.h>

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failed++;
    }
}

static void feed(struct term_screen *s, const char *text)
{
    term_screen_feed(s, (const uint8_t *)text, strlen(text));
}

static bool safe(const char *out, size_t n, bool join)
{
    size_t i;

    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)out[i];

        if (c == 0x7F || (c < 0x20 && !(c == '\n' && !join))) {
            return false;
        }
    }
    return true;
}

static void selection(void)
{
    struct term_screen s;
    struct term_clip_pos a;
    struct term_clip_pos b;
    struct term_clip_pos f;
    struct term_clip_pos l;
    char out[256];
    size_t n;
    int i;

    if (term_screen_init(&s, 20, 5) != 0) {
        check("a screen", 0);
        return;
    }
    feed(&s, "ls /var/lib/doors\r\nalpha  beta\r\n");
    /* Rows: 0 "ls /var/lib/doors", 1 "alpha  beta", 2 the cursor. */
    check("the screen's last row is up 0, its first up rows-1",
          term_clip_line(&s, 0) == term_screen_view_row(&s, 0, 4) &&
              term_clip_line(&s, 4) == term_screen_view_row(&s, 0, 0));
    check("a line past the top is none", term_clip_line(&s, term_clip_max_up(&s) + 1) == NULL &&
                                             term_clip_line(&s, -1) == NULL);

    a.up = 4;
    a.col = 6;
    check("the word under a cell is the run of non-blanks around it",
          term_clip_word(&s, a, &f, &l) && f.up == 4 && f.col == 3 && l.col == 16);
    n = term_clip_text(&s, f, l, out, sizeof(out));
    check("a path is one word", n == 14 && strcmp(out, "/var/lib/doors") == 0);
    a.up = 3;
    a.col = 5;
    check("on a blank cell the word is that cell", term_clip_word(&s, a, &f, &l) && f.col == 5 && l.col == 5);
    a.col = 99;
    check("off the screen there is no word", !term_clip_word(&s, a, &f, &l));

    /* Two lines, given in either order. */
    a.up = 4;
    a.col = 0;
    b.up = 3;
    b.col = 19;
    n = term_clip_text(&s, a, b, out, sizeof(out));
    check("two lines: a line break between, trailing blanks dropped",
          strcmp(out, "ls /var/lib/doors\nalpha  beta") == 0 && n == strlen(out));
    n = term_clip_text(&s, b, a, out, sizeof(out));
    check("the same from the other end", strcmp(out, "ls /var/lib/doors\nalpha  beta") == 0);
    check("contains: inside, and not outside", term_clip_contains(a, b, 4, 19) && term_clip_contains(b, a, 3, 0) &&
                                                   !term_clip_contains(a, b, 2, 0) &&
                                                   !term_clip_contains(a, b, 5, 0));
    a.col = 3;
    b.up = 4;
    b.col = 5;
    term_clip_text(&s, a, b, out, sizeof(out));
    check("part of a line", strcmp(out, "/va") == 0);

    /* A wrapped line reads as one. */
    feed(&s, "\x1b[2J\x1b[H0123456789012345678901234\r\n");
    a.up = 4;
    a.col = 0;
    b.up = 3;
    b.col = 19;
    term_clip_text(&s, a, b, out, sizeof(out));
    check("a line that ran to the last column joins the next without a break",
          strcmp(out, "0123456789012345678901234") == 0);

    /* The coordinate stays on its text when lines scroll into the scrollback. */
    feed(&s, "\x1b[2J\x1b[Hkeep-me\r\n");
    a.up = 4;
    a.col = 0;
    term_clip_word(&s, a, &f, &l);
    for (i = 0; i < 10; i++) {
        feed(&s, "more\r\n");
    }
    f.up += (int)s.scrolled;
    l.up += (int)s.scrolled;
    term_clip_text(&s, f, l, out, sizeof(out));
    check("a selection moved by the lines scrolled is still its text", strcmp(out, "keep-me") == 0);

    /* UTF-8 out, and a bound that never cuts a character. */
    feed(&s, "\x1b[2J\x1b[H\xC3\xA6\xC3\xB8\xC3\xA5 ok\r\n");
    a.up = term_clip_max_up(&s) < 4 ? term_clip_max_up(&s) : 4;
    a.col = 0;
    b = a;
    b.col = 19;
    for (i = 0; i <= term_clip_max_up(&s); i++) {
        a.up = b.up = i;
        term_clip_text(&s, a, b, out, sizeof(out));
        if (strstr(out, "ok")) {
            break;
        }
    }
    check("characters above ASCII come out as UTF-8", strcmp(out, "\xC3\xA6\xC3\xB8\xC3\xA5 ok") == 0);
    n = term_clip_text(&s, a, b, out, 4);
    check("a small buffer ends on a whole character", n == 2 && strcmp(out, "\xC3\xA6") == 0);
    term_screen_free(&s);
}

static void paste(void)
{
    char out[TERM_CLIP_MAX];
    char big[TERM_CLIP_MAX * 2];
    int lines = -1;
    size_t n;
    size_t i;

    n = term_clip_sanitize("ls -la", 6, true, out, sizeof(out), &lines);
    check("plain text is itself, one line", n == 6 && strcmp(out, "ls -la") == 0 && lines == 1);

    n = term_clip_sanitize("reboot\n", 7, true, out, sizeof(out), &lines);
    check("a line break at the end is dropped: the command does not run", strcmp(out, "reboot") == 0 &&
                                                                            lines == 1 && safe(out, n, true));
    n = term_clip_sanitize("\r\n\r\nreboot\r\n\r\n", 14, true, out, sizeof(out), &lines);
    check("and at the start, and CR LF", strcmp(out, "reboot") == 0 && lines == 1);

    n = term_clip_sanitize("echo a\necho b\r\necho c\n", 22, false, out, sizeof(out), &lines);
    check("several lines are counted, for the app to ask first",
          lines == 3 && strcmp(out, "echo a\necho b\necho c") == 0);
    n = term_clip_sanitize("echo a\necho b\r\necho c\n", 22, true, out, sizeof(out), &lines);
    check("and joined into one that holds no line break",
          strcmp(out, "echo a echo b echo c") == 0 && safe(out, n, true) && lines == 3);
    n = term_clip_sanitize("a\n\n\nb", 5, true, out, sizeof(out), &lines);
    check("blank lines between do not become a run of blanks", strcmp(out, "a b") == 0 && lines == 2);

    n = term_clip_sanitize("a\x1b[2Jb\x03" "c\x7f" "d\x00" "e", 12, true, out, sizeof(out), &lines);
    check("ESC, Ctrl+C, DEL and NUL are taken out", strcmp(out, "a[2Jbcde") == 0 && safe(out, n, true));
    n = term_clip_sanitize("a\tb", 3, true, out, sizeof(out), &lines);
    check("a tab becomes a space (it would ask the shell to complete)", strcmp(out, "a b") == 0);
    n = term_clip_sanitize("x\xC2\x9B" "31my", 7, true, out, sizeof(out), &lines);
    check("a C1 control (U+009B, CSI) is taken out", strcmp(out, "x31my") == 0);
    n = term_clip_sanitize("bl\xC3\xA5 \xE2\x82\xAC", 8, true, out, sizeof(out), &lines);
    check("UTF-8 text passes whole", strcmp(out, "bl\xC3\xA5 \xE2\x82\xAC") == 0);
    n = term_clip_sanitize("a\xC3", 2, true, out, sizeof(out), &lines);
    check("a cut character at the end is dropped", strcmp(out, "a") == 0);
    n = term_clip_sanitize("a\xFF\x80z", 4, true, out, sizeof(out), &lines);
    check("bytes that are no character are dropped", strcmp(out, "az") == 0);

    n = term_clip_sanitize("   ", 3, true, out, sizeof(out), &lines);
    check("nothing but blanks is nothing", n == 0 && lines == 0);
    n = term_clip_sanitize("\n\n", 2, true, out, sizeof(out), &lines);
    check("nothing but line breaks is nothing", n == 0 && lines == 0);
    n = term_clip_sanitize("", 0, true, out, sizeof(out), &lines);
    check("nothing is nothing", n == 0 && out[0] == '\0' && lines == 0);

    /* Every byte value, twice over the bound: bounded, terminated, safe. */
    for (i = 0; i < sizeof(big); i++) {
        big[i] = (char)(i * 7 + i / 256);
    }
    n = term_clip_sanitize(big, sizeof(big), true, out, sizeof(out), &lines);
    check("any bytes: bounded, terminated, and no control character left",
          n < sizeof(out) && out[n] == '\0' && safe(out, n, true));
    n = term_clip_sanitize(big, sizeof(big), false, out, 8, &lines);
    check("a small buffer is respected", n < 8 && out[n] == '\0');
}

int main(void)
{
    selection();
    paste();
    printf("term_clip_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
