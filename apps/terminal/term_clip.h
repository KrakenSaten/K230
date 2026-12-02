/*
 * Terminal: selecting text on the screen, and pasting text safely.
 *
 * Pure C: no LVGL, no I/O, no allocation. Two things the app's view needs
 * and a test can check without a display.
 *
 * A selection is two cells of the stored lines, in a coordinate that does
 * not move when the view scrolls: `up` is how many lines a cell is above
 * the foot of the live screen (0 is the live screen's last row), `col` its
 * column. term_clip_text() gives the text between them as a person would
 * expect to get it back: trailing blanks of each line dropped, a line break
 * between lines - but none where a line ran to the last column, which is
 * what a wrapped line looks like on a screen that does not remember wraps.
 *
 * Pasting is where a terminal can hurt: text that carries a line break runs
 * as a command the moment it arrives, and text that carries an escape can
 * drive the program in front. term_clip_sanitize() makes text safe to send:
 * every control character goes (a tab becomes a space), line breaks at the
 * ends go, and those inside are either counted - so the app can ask first -
 * or joined into one line. What it returns never contains a byte that could
 * press Enter.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TERM_CLIP_H
#define TERM_CLIP_H

#include "term_screen.h"

#include <stdbool.h>
#include <stddef.h>

/* The most text kept or pasted: well inside the PTY's 4 KB key queue. */
#define TERM_CLIP_MAX 2048

struct term_clip_pos {
    int up;  /* lines above the live screen's last row */
    int col; /* 0-based column */
};

/* The highest `up` the screen holds: its first scrollback line. */
int term_clip_max_up(const struct term_screen *s);

/* The cells of line `up`, or NULL when out of range. */
const struct term_cell *term_clip_line(const struct term_screen *s, int up);

/* a and b in reading order: *first is the earlier (higher up, or the same
 * line and further left). */
void term_clip_order(struct term_clip_pos a, struct term_clip_pos b, struct term_clip_pos *first,
                     struct term_clip_pos *last);

/* Whether the cell at (up, col) lies in the selection a..b, inclusive. */
bool term_clip_contains(struct term_clip_pos a, struct term_clip_pos b, int up, int col);

/* The word at p: the run of non-blank cells around it, as the shell would
 * take one argument - a path, an address, a hash. On a blank cell the
 * "word" is that cell alone. Returns false when p is not on the screen. */
bool term_clip_word(const struct term_screen *s, struct term_clip_pos p, struct term_clip_pos *first,
                    struct term_clip_pos *last);

/* The text of a..b (either order, inclusive) as UTF-8 into out, always
 * NUL-terminated, at most cap - 1 bytes and never a cut character. Returns
 * the length. */
size_t term_clip_text(const struct term_screen *s, struct term_clip_pos a, struct term_clip_pos b, char *out,
                      size_t cap);

/* Make `in` (n bytes) safe to send into `out` (see above). With join, the
 * line breaks inside become one space each, so the result is one line; without, they
 * are kept as '\n' for a preview that shows what was asked - never send that
 * form. Returns the length written (NUL-terminated, at most cap - 1);
 * *lines, when not NULL, is how many lines the text had (0 when nothing is
 * left of it). */
size_t term_clip_sanitize(const char *in, size_t n, bool join, char *out, size_t cap, int *lines);

#endif
