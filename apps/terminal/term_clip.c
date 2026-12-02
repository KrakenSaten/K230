/*
 * Terminal: selecting text on the screen, and pasting text safely
 * (term_clip.h).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "term_clip.h"

#include <string.h>

int term_clip_max_up(const struct term_screen *s)
{
    return s->rows - 1 + term_screen_scrollback(s);
}

const struct term_cell *term_clip_line(const struct term_screen *s, int up)
{
    if (up < 0 || up > term_clip_max_up(s)) {
        return NULL;
    }
    if (up < s->rows) {
        return term_screen_view_row(s, 0, s->rows - 1 - up);
    }
    return term_screen_view_row(s, up - (s->rows - 1), 0);
}

static bool before(struct term_clip_pos a, struct term_clip_pos b)
{
    return a.up > b.up || (a.up == b.up && a.col < b.col);
}

void term_clip_order(struct term_clip_pos a, struct term_clip_pos b, struct term_clip_pos *first,
                     struct term_clip_pos *last)
{
    if (before(b, a)) {
        *first = b;
        *last = a;
    } else {
        *first = a;
        *last = b;
    }
}

bool term_clip_contains(struct term_clip_pos a, struct term_clip_pos b, int up, int col)
{
    struct term_clip_pos f;
    struct term_clip_pos l;
    struct term_clip_pos p = { up, col };

    term_clip_order(a, b, &f, &l);
    return !before(p, f) && !before(l, p);
}

static bool blank(const struct term_cell *c)
{
    return c->ch == ' ' || c->ch == 0;
}

bool term_clip_word(const struct term_screen *s, struct term_clip_pos p, struct term_clip_pos *first,
                    struct term_clip_pos *last)
{
    const struct term_cell *line = term_clip_line(s, p.up);
    int a;
    int b;

    if (!line || p.col < 0 || p.col >= s->cols) {
        return false;
    }
    a = b = p.col;
    if (!blank(&line[p.col])) {
        while (a > 0 && !blank(&line[a - 1])) {
            a--;
        }
        while (b < s->cols - 1 && !blank(&line[b + 1])) {
            b++;
        }
    }
    first->up = last->up = p.up;
    first->col = a;
    last->col = b;
    return true;
}

static size_t put_utf8(char *out, size_t room, uint32_t c)
{
    if (c < 0x80) {
        if (room < 1) {
            return 0;
        }
        out[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        if (room < 2) {
            return 0;
        }
        out[0] = (char)(0xC0 | (c >> 6));
        out[1] = (char)(0x80 | (c & 0x3F));
        return 2;
    }
    if (room < 3) {
        return 0;
    }
    out[0] = (char)(0xE0 | (c >> 12));
    out[1] = (char)(0x80 | ((c >> 6) & 0x3F));
    out[2] = (char)(0x80 | (c & 0x3F));
    return 3;
}

size_t term_clip_text(const struct term_screen *s, struct term_clip_pos a, struct term_clip_pos b, char *out,
                      size_t cap)
{
    struct term_clip_pos f;
    struct term_clip_pos l;
    size_t len = 0;
    int up;

    if (!cap) {
        return 0;
    }
    term_clip_order(a, b, &f, &l);
    for (up = f.up; up >= l.up; up--) {
        const struct term_cell *line = term_clip_line(s, up);
        int from = up == f.up ? f.col : 0;
        int to = up == l.up ? l.col : s->cols - 1;
        int end;
        int c;

        if (!line) {
            continue;
        }
        from = from < 0 ? 0 : from;
        to = to >= s->cols ? s->cols - 1 : to;
        /* Trailing blanks are the screen's, not the text's. */
        end = to;
        while (end >= from && blank(&line[end])) {
            end--;
        }
        for (c = from; c <= end; c++) {
            size_t n = put_utf8(out + len, cap - 1 - len, line[c].ch ? line[c].ch : ' ');

            if (!n) {
                out[len] = '\0';
                return len;
            }
            len += n;
        }
        /* A line break between lines, unless this one ran to the last
         * column: that is a wrapped line. */
        if (up > l.up && blank(&line[s->cols - 1])) {
            if (len + 1 >= cap) {
                break;
            }
            out[len++] = '\n';
        }
    }
    out[len] = '\0';
    return len;
}

size_t term_clip_sanitize(const char *in, size_t n, bool join, char *out, size_t cap, int *lines)
{
    size_t len = 0;
    size_t i = 0;
    int count = 0;
    bool pending_break = false;

    if (lines) {
        *lines = 0;
    }
    if (!cap) {
        return 0;
    }
    while (i < n) {
        unsigned char c = (unsigned char)in[i];
        size_t seq = 1;

        if (c == '\r' || c == '\n') {
            if (c == '\r' && i + 1 < n && in[i + 1] == '\n') {
                i++;
            }
            i++;
            /* Not at the start, and only once text follows: breaks at the
             * ends are dropped. */
            pending_break = len > 0;
            continue;
        }
        if (c == '\t') {
            c = ' ';
        } else if (c < 0x20 || c == 0x7F) {
            i++;
            continue;
        } else if (c >= 0x80) {
            /* A whole UTF-8 character or nothing; C1 controls (U+0080 -
             * U+009F) are controls too. */
            seq = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 0;
            if (!seq || i + seq > n) {
                i++;
                continue;
            }
            {
                size_t k;
                bool ok = true;

                for (k = 1; k < seq; k++) {
                    ok = ok && ((unsigned char)in[i + k] & 0xC0) == 0x80;
                }
                if (!ok || (c == 0xC2 && (unsigned char)in[i + 1] < 0xA0)) {
                    i++;
                    continue;
                }
            }
        }
        if (pending_break) {
            if (len + 1 >= cap) {
                break;
            }
            out[len++] = join ? ' ' : '\n';
            count++;
            pending_break = false;
        }
        if (len + seq >= cap) {
            break;
        }
        if (seq == 1) {
            out[len++] = (char)c;
        } else {
            memcpy(out + len, in + i, seq);
            len += seq;
        }
        i += seq;
    }
    /* Blanks at the end are not worth a keystroke. */
    while (len > 0 && out[len - 1] == ' ') {
        len--;
    }
    out[len] = '\0';
    if (lines) {
        *lines = len ? count + 1 : 0;
    }
    return len;
}
