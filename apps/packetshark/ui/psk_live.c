/*
 * PacketShark's LIVE tab (setup, live status, the findings, the error
 * panel), the tab row and the capture bar, and the two shapes they take
 * (docs/apps/PACKETSHARK.md; the design is DS §59, accepted, with its
 * deviations in §59.11). PACKETS is ui/psk_list.c and INSPECT
 * ui/psk_inspect.c.
 *
 * Only existing roles: panels, chips, key/value rows, buttons, captions and
 * values (tests/style_lint.sh). A label is written only when its text
 * changes, so a poll that brings nothing new costs nothing on the panel.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"
#include "psk_promisc.h"
#include "psk_graph.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- small helpers -------------------------------------------------------------------- */

void psk_set_hidden(lv_obj_t *obj, bool hidden)
{
    if (obj && hidden != lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        if (hidden) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void psk_text(lv_obj_t *lb, const char *text)
{
    if (lb && strcmp(lv_label_get_text(lb), text) != 0) {
        lv_label_set_text(lb, text);
    }
}

/* Where a line may break (psk_app.h psk_fit_words): at a space, never one
 * inside a count ("48 417") and never inside an address or a figure, which
 * hold no space; " · " is a break whose dot the line break replaces. */
#define FIT_DOT " \xc2\xb7 "
#define FIT_MAX 1024

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

void psk_fit_words(lv_obj_t *lb, const char *text)
{
    char out[FIT_MAX];
    char line[FIT_MAX];
    char unit[FIT_MAX];
    int32_t room;
    size_t o = 0;
    size_t lo = 0;
    const char *p = text ? text : "";
    bool first = true;
    bool after_dot = false;

    if (!lb) {
        return;
    }
    room = lv_obj_get_content_width(lb);
    if (room <= 0 && !lv_obj_has_flag(lb, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_update_layout(lb); /* just shown: its width first */
        room = lv_obj_get_content_width(lb);
    }
    if (room <= 0 || strlen(p) >= FIT_MAX) {
        psk_text(lb, p); /* not laid out yet: the next paint fits it */
        return;
    }
    out[0] = '\0';
    line[0] = '\0';
    while (*p) {
        size_t k = 0;
        bool sep_dot = after_dot;

        /* one unit: up to a break */
        while (p[k] && p[k] != '\n') {
            if (strncmp(p + k, FIT_DOT, 4) == 0) {
                break;
            }
            if (p[k] == ' ' && !(k > 0 && digit(p[k - 1]) && digit(p[k + 1]))) {
                break;
            }
            k++;
        }
        memcpy(unit, p, k);
        unit[k] = '\0';
        if (first) {
            o += (size_t)snprintf(out + o, sizeof(out) - o, "%s", unit);
            lo = (size_t)snprintf(line, sizeof(line), "%s", unit);
            first = false;
        } else {
            /* the line as it would be, measured whole (tracking included) */
            size_t try_len = (size_t)snprintf(line + lo, sizeof(line) - lo, "%s%s", sep_dot ? FIT_DOT : " ", unit);

            if (pocketui_text_width(lb, line) > room) {
                /* a new line: the separator's dot is left out, the break says it */
                o += (size_t)snprintf(out + o, sizeof(out) - o, "\n%s", unit);
                lo = (size_t)snprintf(line, sizeof(line), "%s", unit);
            } else {
                o += (size_t)snprintf(out + o, sizeof(out) - o, "%s%s", sep_dot ? FIT_DOT : " ", unit);
                lo += try_len;
            }
            if (lo >= sizeof(line)) {
                lo = sizeof(line) - 1;
            }
        }
        if (o >= sizeof(out)) {
            o = sizeof(out) - 1;
        }
        p += k;
        after_dot = false;
        if (strncmp(p, FIT_DOT, 4) == 0) {
            after_dot = true;
            p += 4;
        } else if (*p == ' ') {
            p++;
        } else if (*p == '\n') {
            /* a line break the words ask for */
            p++;
            o += (size_t)snprintf(out + o, sizeof(out) - o, "\n");
            if (o >= sizeof(out)) {
                o = sizeof(out) - 1;
            }
            first = true;
            lo = 0;
            line[0] = '\0';
        }
    }
    psk_text(lb, out);
}

lv_obj_t *psk_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *column(lv_obj_t *parent, int32_t gap)
{
    lv_obj_t *o = psk_box(parent);

    lv_obj_set_width(o, LV_PCT(100));
    lv_obj_set_height(o, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(o, gap, 0);
    return o;
}

static lv_obj_t *row(lv_obj_t *parent, int32_t gap)
{
    lv_obj_t *o = psk_box(parent);

    lv_obj_set_width(o, LV_PCT(100));
    lv_obj_set_height(o, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

static lv_obj_t *one_line(lv_obj_t *parent, const char *text, enum pos_style_role role)
{
    lv_obj_t *lb = pocketui_label(parent, text, role);

    lv_label_set_long_mode(lb, LV_LABEL_LONG_DOT);
    return lb;
}

static lv_obj_t *wrapping(lv_obj_t *parent, const char *text, enum pos_style_role role)
{
    lv_obj_t *lb = pocketui_label(parent, text, role);

    lv_label_set_long_mode(lb, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lb, LV_PCT(100));
    return lb;
}

static lv_obj_t *grow(lv_obj_t *obj)
{
    lv_obj_set_width(obj, 1);
    lv_obj_set_flex_grow(obj, 1);
    return obj;
}

/* A colour-only role over a label's own role; only a change is applied. The
 * role in force is kept in the user data, offset by one so 0 is "none". */
static void tone(lv_obj_t *lb, int role)
{
    static const enum pos_style_role tones[] = { POS_STYLE_STATUS_OK_TEXT, POS_STYLE_STATUS_WARN_TEXT,
                                                 POS_STYLE_STATUS_ERROR_TEXT, POS_STYLE_ACCENT_TEXT };
    intptr_t want = (intptr_t)role + 1;
    unsigned i;

    if (!lb || (intptr_t)lv_obj_get_user_data(lb) == want) {
        return;
    }
    lv_obj_set_user_data(lb, (void *)want);
    for (i = 0; i < sizeof(tones) / sizeof(tones[0]); i++) {
        lv_obj_remove_style(lb, pos_style(tones[i]), 0);
    }
    if (role >= 0) {
        pos_style_add(lb, (enum pos_style_role)role, 0);
    }
    lv_obj_invalidate(lb);
}

#define TONE_NONE (-1)

/* A chip (DS §9): 36 px, a word, in one of the chip looks. */
enum chip_look { CHIP_ACTIVE, CHIP_OFF, CHIP_WARN, CHIP_ERROR, CHIP_NA };

static lv_obj_t *chip(lv_obj_t *parent)
{
    lv_obj_t *c = pocketui_label(parent, "", POS_STYLE_CHIP);

    lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_CENTER, 0);
    return c;
}

static void chip_set(lv_obj_t *c, enum chip_look look, const char *word)
{
    intptr_t want = (intptr_t)look + 1;

    psk_text(c, word);
    if ((intptr_t)lv_obj_get_user_data(c) == want) {
        return;
    }
    lv_obj_set_user_data(c, (void *)want);
    lv_obj_remove_style(c, pos_style(POS_STYLE_CHIP_ACTIVE), 0);
    lv_obj_remove_style(c, pos_style(POS_STYLE_CHIP_OFF), 0);
    lv_obj_remove_style(c, pos_style(POS_STYLE_CHIP_NA), 0);
    lv_obj_remove_style(c, pos_style(POS_STYLE_STATUS_WARN_TEXT), 0);
    lv_obj_remove_style(c, pos_style(POS_STYLE_STATUS_ERROR_TEXT), 0);
    switch (look) {
    case CHIP_ACTIVE:
        pos_style_add(c, POS_STYLE_CHIP_ACTIVE, 0);
        break;
    case CHIP_WARN:
        pos_style_add(c, POS_STYLE_CHIP_OFF, 0);
        pos_style_add(c, POS_STYLE_STATUS_WARN_TEXT, 0);
        break;
    case CHIP_ERROR:
        pos_style_add(c, POS_STYLE_CHIP_OFF, 0);
        pos_style_add(c, POS_STYLE_STATUS_ERROR_TEXT, 0);
        break;
    case CHIP_NA:
        pos_style_add(c, POS_STYLE_CHIP_NA, 0);
        break;
    case CHIP_OFF:
    default:
        pos_style_add(c, POS_STYLE_CHIP_OFF, 0);
        break;
    }
    lv_obj_invalidate(c);
}

lv_obj_t *psk_button(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = pocketui_button(parent, text, cb, user);

    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_label_set_long_mode(lv_obj_get_child(b, 0), LV_LABEL_LONG_CLIP);
    lv_obj_set_user_data(b, (void *)(intptr_t)(primary ? 2 : 1));
    if (!primary) {
        lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
        lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY_PRESSED), LV_STATE_PRESSED);
        pos_style_add(b, POS_STYLE_BUTTON_SECONDARY, 0);
        pos_style_add(b, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    }
    return b;
}

/* Primary, secondary or disabled (DS §9: at most one primary on a screen,
 * the action that moves the session forward). The look in force is kept in
 * the button's user data: 1 secondary, 2 primary, 3 disabled. */
void psk_button_look(lv_obj_t *b, bool primary, bool enabled)
{
    intptr_t want = !enabled ? 3 : primary ? 2 : 1;

    if ((intptr_t)lv_obj_get_user_data(b) == want) {
        return;
    }
    lv_obj_set_user_data(b, (void *)want);
    lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
    lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY_PRESSED), LV_STATE_PRESSED);
    lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_SECONDARY), 0);
    lv_obj_remove_style(b, pos_style(POS_STYLE_SLAB_PRESSED), LV_STATE_PRESSED);
    lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_DISABLED), 0);
    if (want == 2) {
        pos_style_add(b, POS_STYLE_BUTTON_PRIMARY, 0);
        pos_style_add(b, POS_STYLE_BUTTON_PRIMARY_PRESSED, LV_STATE_PRESSED);
    } else if (want == 1) {
        pos_style_add(b, POS_STYLE_BUTTON_SECONDARY, 0);
        pos_style_add(b, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    } else {
        pos_style_add(b, POS_STYLE_BUTTON_DISABLED, 0);
    }
    if (enabled) {
        lv_obj_clear_state(b, LV_STATE_DISABLED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_add_state(b, LV_STATE_DISABLED);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_invalidate(b);
}

/* A panel with its title (UI_UX §5: a caption at the top of a hairline panel). */
#define PANEL_PAD_TOP 16
#define TITLE_PAD 6
#define TITLE_INSET 16 /* from the panel's left edge to the title's own box */

/* How far a panel's title reaches above it, at the current text size. In
 * this LVGL, OVERFLOW_VISIBLE lets children draw only as far as the
 * object's extended draw size (lv_refr.c and lv_obj_pos.c at 59dc7e4), so
 * the panel and whatever holds it report this reach. */
static void title_reach(lv_event_t *e)
{
    lv_event_set_ext_draw_size(e, pocketui_role_line_height(POS_STYLE_CAPTION) / 2 + 2);
}

static void let_titles_out(lv_obj_t *obj)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_OVERFLOW_VISIBLE)) {
        return;
    }
    lv_obj_add_flag(obj, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_add_event_cb(obj, title_reach, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(obj);
}

/* The title on the panel's top line: positions are from the content box, so
 * the panel's padding (which callers may change) is backed out each time. */
static void place_title(lv_obj_t *p)
{
    lv_obj_t *t = lv_obj_get_child(p, 0);

    if (t) {
        lv_obj_set_pos(t, TITLE_INSET - lv_obj_get_style_pad_left(p, LV_PART_MAIN),
                       -lv_obj_get_style_pad_top(p, LV_PART_MAIN) - lv_obj_get_style_border_width(p, LV_PART_MAIN));
    }
}

static void on_panel_style(lv_event_t *e)
{
    place_title(lv_event_get_current_target_obj(e));
}

/* A panel with its title set into the top hairline (UI_UX §5, the mockups):
 * a caption on the screen's own fill, so the line stops either side of it,
 * centred on the line at every text size (moved up by half its own height).
 * The title floats: it takes no room in the panel. */
static lv_obj_t *panel(lv_obj_t *parent, const char *title, lv_obj_t **title_out)
{
    lv_obj_t *p = pocketui_card(parent);
    lv_obj_t *t;

    lv_obj_set_width(p, LV_PCT(100));
    lv_obj_set_height(p, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(p, 8, 0);
    lv_obj_set_style_pad_top(p, PANEL_PAD_TOP, 0);
    lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    /* The title reaches above the panel: neither the panel nor whatever
     * holds it may clip it. */
    let_titles_out(p);
    let_titles_out(parent);
    t = pocketui_label(p, title, POS_STYLE_SCREEN);
    pos_style_add(t, POS_STYLE_CAPTION, 0);
    lv_obj_add_flag(t, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(t, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_style_pad_hor(t, TITLE_PAD, 0);
    lv_obj_set_style_translate_y(t, LV_PCT(-50), 0);
    place_title(p);
    lv_obj_add_event_cb(p, on_panel_style, LV_EVENT_STYLE_CHANGED, NULL);
    if (title_out) {
        *title_out = t;
    }
    return p;
}

lv_obj_t *psk_panel(lv_obj_t *parent, const char *title)
{
    return panel(parent, title, NULL);
}

void psk_titles_out(lv_obj_t *holder)
{
    let_titles_out(holder);
}

/* A figure under its caption, one of a row of equal cells. */
static lv_obj_t *cell(lv_obj_t *parent, const char *caption)
{
    lv_obj_t *c = column(parent, 2);
    lv_obj_t *v;

    grow(c);
    one_line(c, caption, POS_STYLE_CAPTION);
    v = one_line(c, "0", POS_STYLE_VALUE);
    lv_obj_set_width(v, LV_PCT(100));
    return v;
}

/* ---- room for the figures (DS §46.5) -------------------------------------------------- */

/* A figure is never broken across lines: a label in the dots mode with an
 * automatic height wraps instead of shortening (DS §46.5), and "492 000"
 * read as "492" over "000". The widest each figure is expected to reach
 * decides the shape, so it does not change in the middle of a capture: four
 * SESSION figures in a line and each class's rate beside its word where
 * they fit (Small, mockup 01), two by two and the rate on a line of its own
 * under its word where they do not (Medium and Large). A figure that grows
 * past its sample (a capture of ten million) gets the same room once seen. */
#define FIT_COUNT "8 888 888"
#define FIT_BYTES "88.8 GB"
#define FIT_RATE "88 888/s"
#define FIT_SHARE "100.0%"

static bool fits(lv_obj_t *lb, const char *sample, int32_t room)
{
    return pocketui_text_width(lb, sample) <= room && pocketui_text_width(lb, lv_label_get_text(lb)) <= room;
}

/* Four cells of figures (value labels from cell()), in a line or two by two. */
static void fit_cells(lv_obj_t *const v[4], const char *const sample[4], bool *two)
{
    lv_obj_t *r = lv_obj_get_parent(lv_obj_get_parent(v[0]));
    int32_t gap = lv_obj_get_style_pad_column(r, LV_PART_MAIN);
    int32_t width = lv_obj_get_content_width(r);
    int32_t room = (width - 3 * gap) / 4;
    bool want = false;
    int i;

    if (room <= 0) {
        return; /* not laid out yet */
    }
    for (i = 0; i < 4; i++) {
        lv_obj_t *caption = lv_obj_get_child(lv_obj_get_parent(v[i]), 0);

        if (!fits(v[i], sample[i], room) || pocketui_text_width(caption, lv_label_get_text(caption)) > room) {
            want = true;
        }
    }
    if (want == *two) {
        return;
    }
    *two = want;
    lv_obj_set_flex_flow(r, want ? LV_FLEX_FLOW_ROW_WRAP : LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_row(r, want ? gap : 0, 0);
    for (i = 0; i < 4; i++) {
        lv_obj_t *c = lv_obj_get_parent(v[i]);

        if (want) {
            lv_obj_set_flex_grow(c, 0);
            lv_obj_set_width(c, (width - gap) / 2);
        } else {
            grow(c);
        }
    }
}

/* The findings' words in the tall shape: one line each, or, where one does
 * not fit its cell at the text size in force (NO DNS REPLY at Large), every
 * word wrapping and every cell one caption line taller, so the cells stay a
 * grid (§46.5: wrap or grow, never cut a word). The wide shape sizes each cell
 * by its word and keeps one line. */
static void fit_signals(struct psk_app *a)
{
    int32_t line = pocketui_role_line_height(POS_STYLE_CAPTION);
    int32_t tallest = line;
    bool want = false;
    unsigned i;

    if (!a->wide) {
        for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
            lv_obj_t *w = a->sig_word[i];
            int32_t room = lv_obj_get_content_width(w);
            lv_point_t sz;

            if (room <= 0) {
                return; /* not laid out yet */
            }
            if (pocketui_text_width(w, psk_signal_word(i)) > room) {
                want = true;
            }
            /* The word's height wrapped in its cell's room. */
            lv_text_get_size(&sz, psk_signal_word(i), lv_obj_get_style_text_font(w, LV_PART_MAIN),
                             lv_obj_get_style_text_letter_space(w, LV_PART_MAIN),
                             lv_obj_get_style_text_line_space(w, LV_PART_MAIN), room, LV_TEXT_FLAG_NONE);
            tallest = sz.y > tallest ? sz.y : tallest;
        }
    }
    a->sig_words_wrap = want;
    /* Applied where it differs only: a text size change lays the labels out
     * again, and setting a mode or a height that is already there costs a
     * relayout for nothing. Every word as tall as the tallest wrapped one,
     * so the six cells are one height. */
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        lv_obj_t *w = a->sig_word[i];
        lv_label_long_mode_t mode = want ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT;
        int32_t h = want ? tallest : line;

        if (lv_label_get_long_mode(w) != mode) {
            lv_label_set_long_mode(w, mode);
            lv_label_set_text(w, psk_signal_word(i)); /* dots mode may have cut it */
        }
        if (lv_obj_get_style_height(w, LV_PART_MAIN) != h) {
            lv_obj_set_height(w, h);
        }
    }
}

/* Each class's rate beside its word, or on a line of its own under it. All
 * eight cells take the same shape, so the panel stays a grid. */
static void fit_protocols(struct psk_app *a)
{
    lv_obj_t *top = lv_obj_get_parent(a->proto_word[0]);
    int32_t gap = lv_obj_get_style_pad_column(top, LV_PART_MAIN);
    int32_t room = lv_obj_get_content_width(a->proto_cell[0]) - lv_obj_get_width(a->proto_swatch[0]) - 3 * gap;
    int32_t word = 0;
    bool want = false;
    unsigned c;

    if (lv_obj_get_content_width(a->proto_cell[0]) <= 0) {
        return; /* not laid out yet */
    }
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        int32_t w = pocketui_text_width(a->proto_word[c], psk_class_word(c));
        int32_t s = pocketui_text_width(a->proto_share[c], lv_label_get_text(a->proto_share[c]));
        int32_t widest = pocketui_text_width(a->proto_share[c], FIT_SHARE);

        word = w > word ? w : word;
        if (room - w - (s > widest ? s : widest) <
            pocketui_text_width(a->proto_rate[c], lv_label_get_text(a->proto_rate[c]))) {
            want = true;
        }
    }
    if (room - word - pocketui_text_width(a->proto_share[0], FIT_SHARE) < pocketui_text_width(a->proto_rate[0], FIT_RATE)) {
        want = true;
    }
    if (want == a->proto_rate_below) {
        return;
    }
    a->proto_rate_below = want;
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        lv_obj_t *rate = a->proto_rate[c];

        if (want) {
            /* Under the word: the swatch's width and the gap in from the left. */
            lv_obj_set_parent(rate, a->proto_cell[c]);
            lv_obj_move_to_index(rate, 1);
            lv_obj_set_flex_grow(rate, 0);
            lv_obj_set_width(rate, LV_PCT(100));
            lv_obj_set_style_pad_left(rate, lv_obj_get_width(a->proto_swatch[c]) + gap, 0);
            grow(a->proto_word[c]); /* keeps the share at the right */
        } else {
            lv_obj_set_flex_grow(a->proto_word[c], 0);
            lv_obj_set_width(a->proto_word[c], LV_SIZE_CONTENT);
            lv_obj_set_parent(rate, lv_obj_get_parent(a->proto_share[c]));
            lv_obj_move_to_index(rate, 2);
            lv_obj_set_style_pad_left(rate, 0, 0);
            grow(rate);
        }
    }
}

/* Shown: neither it nor anything holding it hidden (another tab's page). */
static bool shown_obj(lv_obj_t *o)
{
    for (; o; o = lv_obj_get_parent(o)) {
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
            return false;
        }
    }
    return true;
}

/* The text size changed (the theme restyles the panel): the fits again at
 * the next poll, whether or not the capture has anything new to paint. */
static void on_fit_style(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    a->fit_due = true;
    a->state_due = true;
}

/* The summary's captions one column wide at the text size in force: as wide
 * as the widest of them (at Large, COVERAGE and FINDINGS outgrow a fixed
 * column, and their lines then started further right; seen on Unit B). */
static void fit_summary(struct psk_app *a)
{
    static const char *const words[] = { "DURATION", "COVERAGE", "SEEN",   "PORT",  "FLOWS",
                                         "FINDINGS", "MARKS",    "LIMITS", "RECORD" };
    int32_t w = 0;
    unsigned i;

    if (!a->summary || !a->sum_cap[0]) {
        return;
    }
    for (i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        int32_t t = pocketui_text_width(a->sum_cap[0], words[i]);

        w = t > w ? t : w;
    }
    w += 2;
    for (i = 0; i < PSK_SUM_LINES; i++) {
        if (lv_obj_get_style_min_width(a->sum_cap[i], LV_PART_MAIN) != w) {
            lv_obj_set_style_min_width(a->sum_cap[i], w, 0);
        }
    }
}

/* Wide: the findings' counts in one column, as wide as the widest of them
 * at the text size in force, and never narrower than five digits. */
static void sig_column(struct psk_app *a)
{
    int32_t w = pocketui_text_width(a->sig_val[0], "88 888");
    int i;

    if (!a->wide) {
        return;
    }
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        w = LV_MAX(w, pocketui_text_width(a->sig_val[i], lv_label_get_text(a->sig_val[i])));
    }
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        if (lv_obj_get_style_width(a->sig_val[i], LV_PART_MAIN) != w + 1) {
            lv_obj_set_width(a->sig_val[i], w + 1);
        }
    }
}

void psk_live_fit(struct psk_app *a)
{
    static const char *const session[4] = { FIT_COUNT, FIT_BYTES, FIT_COUNT, "100%" };
    static const char *const last[4] = { FIT_COUNT, FIT_BYTES, FIT_COUNT, "NO" };
    bool live = shown_obj(a->live);
    bool error = shown_obj(a->error);

    if (!live && !error) {
        /* Measured where it is seen. LIVE or ERROR is the view, but on a
         * tab not shown: whatever asked for this fit (a change the capture
         * will not repeat once it has ended) is kept due for when it is. */
        if (!lv_obj_has_flag(a->live, LV_OBJ_FLAG_HIDDEN) || !lv_obj_has_flag(a->error, LV_OBJ_FLAG_HIDDEN)) {
            a->fit_due = true;
        }
        return;
    }
    /* A part shown for the first time has not been laid out yet, and one
     * whose shape, text size or tab has just changed has not been laid out
     * again: lay out now (the poll timer calls this, outside a layout pass),
     * so the fits measure what will be drawn. */
    if (a->fit_due || (live && !a->wide && lv_obj_get_content_width(a->proto_cell[0]) <= 0) ||
        (error && lv_obj_get_content_width(lv_obj_get_parent(a->last[0])) <= 0)) {
        lv_obj_update_layout(a->frame);
    }
    a->fit_due = false;
    if (live) {
        int32_t lh = pocketui_role_line_height(POS_STYLE_CAPTION);

        sig_column(a);
        if (!a->wide) { /* wide: the strip and the buffer's line instead */
            fit_cells(a->cell, session, &a->cells_two_by_two);
            fit_protocols(a);
        }
        fit_signals(a);
        fit_summary(a);
        /* PORT's line is one line of the caption role at the text size in
         * force, whether or not the capture brings anything new to paint. */
        if (lv_obj_get_style_height(a->port_text, LV_PART_MAIN) != lh) {
            lv_obj_set_height(a->port_text, lh);
        }
        if (lv_obj_get_style_height(a->flow_text, LV_PART_MAIN) != lh) {
            lv_obj_set_height(a->flow_text, lh); /* and FLOWS' (protocol 12) */
        }
    }
    if (error) {
        fit_cells(a->last, last, &a->last_two_by_two);
    }
}

/* ---- events --------------------------------------------------------------------------- */

static int index_of(lv_event_t *e)
{
    return (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
}

static void on_tab(lv_event_t *e)
{
    psk_tab_tapped(lv_event_get_user_data(e), (enum psk_tab)index_of(e));
}

static void on_iface(lv_event_t *e)
{
    psk_select_iface(lv_event_get_user_data(e), index_of(e));
}

static void on_option(lv_event_t *e)
{
    psk_option(lv_event_get_user_data(e), index_of(e));
}

static void on_graph(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t pt;

    if (!in) {
        return;
    }
    lv_indev_get_point(in, &pt);
    psk_graph_tap(a->graph, pt.x);
    psk_live_paint(a, PSK_CHANGED_BIN);
}

/* The readout's way to the packets: the list opens at the selected second
 * (or follows the newest when none is selected). */
static void on_to_packets(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    psk_show_second(a, psk_graph_selected(a->graph));
}

/* A protocol's way to its packets: the list filtered on that class. */
static void on_proto(lv_event_t *e)
{
    psk_show_class(lv_event_get_user_data(e), (unsigned)index_of(e));
}

/* A finding's way to its packets (M7). */
static void on_signal(lv_event_t *e)
{
    psk_show_signal(lv_event_get_user_data(e), (unsigned)index_of(e));
}

/* The DNS or TCP diagnosis, in its sheet (M11.1); the network's line opens
 * NETWORK (M12.1; a tab of its own since R4). */
static void on_diag(lv_event_t *e)
{
    unsigned k = (unsigned)index_of(e);

    if (k < PSK_DIAG_KINDS) {
        psk_dsheet_show(lv_event_get_user_data(e), k);
    } else {
        psk_net_show(lv_event_get_user_data(e), true);
    }
}

/* MARK (N1.0): this moment; and the marks there are, the newest first. */
static void on_mark(lv_event_t *e)
{
    psk_mark(lv_event_get_user_data(e));
}

static void on_marks(lv_event_t *e)
{
    psk_ev_go(lv_event_get_user_data(e), 0);
}

static void on_saves(lv_event_t *e)
{
    psk_cap_show(lv_event_get_user_data(e), true);
}

/* EVIDENCE OUT: the summary's two ways on. */
static void on_sum_export(lv_event_t *e)
{
    psk_export_open(lv_event_get_user_data(e), PSK_XO_SUMMARY, NULL);
}

static void on_sum_compare(lv_event_t *e)
{
    psk_refsheet_show(lv_event_get_user_data(e), true);
}

static void on_sum_files(lv_event_t *e)
{
    psk_cap_show(lv_event_get_user_data(e), true);
}

/* The app's own back slab (wide): answered by the poll, outside the event. */
static void on_back(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    a->back_pending = true;
}

static void on_bar(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    int i;

    for (i = 0; i < 3; i++) {
        if (a->btn[i] == t) {
            psk_do(a, a->act[i]);
            return;
        }
    }
}

/* ---- building ------------------------------------------------------------------------- */

/* The least width of a tab in the wide shape: a finger's target. */
#define PSK_TOUCH_W POCKETUI_TOUCH_MIN

static const char *const tab_word[PSK_TAB_COUNT] = { "LIVE", "PACKETS", "INSPECT", "NETWORK", "PORT", "FLOWS" };
/* The tabs as the screen has them (R4, PORT, FLOW): LIVE, PORT, NETWORK,
 * FLOWS, PACKETS; PORT and FLOWS are not offered for AIR (psk_port_offered,
 * psk_flows_offered). INSPECT has a tab object for the seams, never shown:
 * it is PACKETS' second page. */
static const enum psk_tab tab_order[PSK_TAB_COUNT] = { PSK_TAB_LIVE,  PSK_TAB_PORT,    PSK_TAB_NETWORK,
                                                       PSK_TAB_FLOWS, PSK_TAB_PACKETS, PSK_TAB_INSPECT };

static void build_tabs(struct psk_app *a)
{
    lv_obj_t *strip;
    lv_obj_t *chev;
    int i;

    /* The top row: the tabs, and in the wide shape a back slab before them
     * and the state and the capture's buttons after (psk_shape). What a
     * finger hits there is ui/psk_edge.c's. */
    a->top = row(a->frame, PSK_GAP);
    lv_obj_set_height(a->top, PSK_TOP_H);
    a->back = psk_box(a->top);
    lv_obj_set_size(a->back, PSK_BACK_W, PSK_TOP_H_WIDE);
    pos_style_add(a->back, POS_STYLE_BUTTON_SECONDARY, 0);
    pos_style_add(a->back, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_pad_all(a->back, 0, 0);
    lv_obj_add_flag(a->back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->back, on_back, LV_EVENT_CLICKED, a);
    chev = pocketui_label(a->back, LV_SYMBOL_LEFT, POS_STYLE_SYMBOL);
    pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
    lv_obj_center(chev);
    lv_obj_add_flag(a->back, LV_OBJ_FLAG_HIDDEN);
    /* Full width, not a grow item: this LVGL takes a gap from the space for
     * every grow item, the only one in a row included. */
    strip = row(a->top, PSK_GAP);
    a->tabs = strip;
    lv_obj_set_height(strip, PSK_TOP_H);
    for (int k = 0; k < PSK_TAB_COUNT; k++) {
        lv_obj_t *t = psk_box(strip);

        i = (int)tab_order[k];
        grow(t);
        lv_obj_set_height(t, PSK_TOP_H);
        lv_obj_set_ext_click_area(t, PSK_TOP_SIDE);
        pos_style_add(t, POS_STYLE_BUTTON_SECONDARY, 0);
        pos_style_add(t, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(t, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(t, 0, 0);
        lv_obj_set_style_pad_bottom(t, 14, 0); /* the word in the row's middle */
        lv_obj_set_style_pad_row(t, 6, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(t, (void *)(intptr_t)i);
        lv_obj_add_event_cb(t, on_tab, LV_EVENT_CLICKED, a);
        a->tab[i] = t;
        a->tab_label[i] = pocketui_label(t, tab_word[i], POS_STYLE_BUTTON_LABEL);
        a->tab_rule[i] = psk_box(t);
        /* The 2 px underline in the accent: a fill role, not a colour. */
        pos_style_add(a->tab_rule[i], POS_STYLE_BUTTON_PRIMARY, 0);
        lv_obj_set_style_radius(a->tab_rule[i], 0, 0);
        lv_obj_set_size(a->tab_rule[i], 46, 2);
        lv_obj_set_style_opa(a->tab_rule[i], LV_OPA_TRANSP, 0);
    }
    lv_obj_add_flag(a->tab[PSK_TAB_INSPECT], LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *page(lv_obj_t *parent)
{
    lv_obj_t *p = psk_box(parent);

    lv_obj_set_size(p, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(p, PSK_PANEL_GAP, 0);
    lv_obj_set_style_pad_top(p, 14, 0);
    lv_obj_set_style_pad_bottom(p, PSK_PANEL_GAP, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(p, LV_DIR_VER);
    /* Clickable with nothing to click, so a drag that starts on text
     * scrolls the page (the Zabbix finding on unit A). */
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(p, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    return p;
}

static void build_status(struct psk_app *a, lv_obj_t *p)
{
    lv_obj_t *r = row(p, 12);

    a->status_row = r;
    lv_obj_set_style_min_height(r, 36, 0);
    /* 26 px to the first panel (the mockups): the page's 22 and these 4. */
    lv_obj_set_style_margin_bottom(r, 4, 0);
    a->chip = chip(r);
    a->status_text = one_line(r, "", POS_STYLE_CAPTION);
    grow(a->status_text);
    a->elapsed = one_line(r, "", POS_STYLE_VALUE);
    a->banner = psk_box(p);
    pos_style_add(a->banner, POS_STYLE_SLAB, 0);
    lv_obj_set_width(a->banner, LV_PCT(100));
    lv_obj_set_height(a->banner, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(a->banner, 14, 0);
    a->banner_label = wrapping(a->banner, "", POS_STYLE_CAPTION);
    lv_obj_add_flag(a->banner, LV_OBJ_FLAG_HIDDEN);
}

static const char *const opt_key[PSK_OPTS] = { "Stored bytes", "Stop after", "Capture filter", "Promiscuous mode",
                                               "Keep running when I leave", "Server names (TLS)" };

/* The PRIVACY panel's words: Ethernet's (ADR-016 rule 7) and AIR's
 * (amendment 4, rules 24 to 26), set by psk_paint_options for the chosen
 * interface. */
static const char priv_ether[] =
    "Packets stay in memory on this device and are discarded when you leave, unless you save "
    "them. Nothing is sent anywhere. HEADERS keeps addresses, ports and protocol fields; "
    "payload only for DNS, DHCP, ARP, ICMP and NTP.";
/* With KEEP RUNNING WHEN I LEAVE (ADR-016 amendment 11, rule 74): what a
 * capture behind other apps takes in is said before START. */
static const char priv_stay[] =
    "Packets stay in memory on this device until you save or discard them. Nothing is sent "
    "anywhere. The capture goes on behind other apps and with the screen off, so what you do in "
    "them is in it: which hosts, when, and names in DNS queries. A mark on every screen shows it "
    "and stops it. HEADERS keeps payload only for DNS, DHCP, ARP, ICMP and NTP.";
static const char priv_stay_full[] =
    "Packets stay in memory on this device until you save or discard them. Nothing is sent "
    "anywhere. The capture goes on behind other apps and with the screen off, so what you do in "
    "them is in it. FULL keeps the content of what is not encrypted too, passwords among it. "
    "A mark on every screen shows it and stops it.";
/* With SERVER NAMES (ADR-016 amendment 16, rules 105 and 108), after the words above. */
static const char priv_names[] =
    " SERVER NAMES reads which servers devices ask for. That can show what a person does. The names are shown in FLOWS "
    "while the capture is open; PacketShark writes them to no file.";
static const char priv_names_full[] =
    " SERVER NAMES reads which servers devices ask for. That can show what a person does. The names are shown in FLOWS "
    "while the capture is open. A saved FULL capture holds the packets they were in.";
static const char priv_air[] =
    "Frames stay in memory on this device and are discarded when you leave, unless you save "
    "them. Nothing is sent anywhere. Nearby devices appear only by pseudonym; networks by the "
    "name and address they broadcast. HEADERS keeps radiotap, 802.11 headers and what management "
    "frames say about networks: not the names devices search for, no data payload. A saved file "
    "replaces network names with pseudonyms.";

static void on_stay(lv_event_t *e)
{
    psk_stay_toggle(lv_event_get_user_data(e));
}

static void build_setup(struct psk_app *a, lv_obj_t *p)
{
    lv_obj_t *opts;
    lv_obj_t *priv;
    lv_obj_t *saved;
    lv_obj_t *empty;
    int i;

    a->setup = column(p, PSK_PANEL_GAP);
    let_titles_out(a->setup);
    a->setup_l = column(a->setup, PSK_PANEL_GAP);
    a->setup_r = column(a->setup, PSK_PANEL_GAP);
    a->if_panel = panel(a->setup_l, "INTERFACE", NULL);
    for (i = 0; i < PSK_IFACES; i++) {
        struct psk_ifrow *r = &a->ifrow[i];
        lv_obj_t *left;

        r->row = row(a->if_panel, 12);
        lv_obj_set_style_min_height(r->row, 72, 0);
        lv_obj_set_style_pad_hor(r->row, 12, 0);
        lv_obj_set_style_radius(r->row, POCKETUI_RADIUS, 0);
        pos_style_add(r->row, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_add_flag(r->row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r->row, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(r->row, (void *)(intptr_t)i);
        lv_obj_add_event_cb(r->row, on_iface, LV_EVENT_CLICKED, a);
        left = column(r->row, 2);
        grow(left);
        r->name = one_line(left, "", POS_STYLE_ROW_TITLE);
        r->sub = one_line(left, "", POS_STYLE_CAPTION);
        lv_obj_set_width(r->sub, LV_PCT(100));
        r->chip = chip(r->row);
        lv_obj_add_flag(r->row, LV_OBJ_FLAG_HIDDEN);
    }
    a->if_none = wrapping(a->if_panel, "No network interface is reported by the system service.",
                          POS_STYLE_TEXT_SECONDARY);

    opts = panel(a->setup_l, "CAPTURE OPTIONS", NULL);
    lv_obj_set_style_pad_row(opts, 0, 0);
    for (i = 0; i < PSK_OPTS; i++) {
        lv_obj_t *r = row(opts, 8);
        lv_obj_t *k;
        lv_obj_t *chev;

        lv_obj_set_height(r, POCKETUI_ROW_H);
        if (i < PSK_OPTS - 1) {
            pos_style_add(r, POS_STYLE_DIVIDER, 0);
        }
        pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(r, (void *)(intptr_t)i);
        lv_obj_add_event_cb(r, on_option, LV_EVENT_CLICKED, a);
        k = one_line(r, opt_key[i], POS_STYLE_TEXT_SECONDARY);
        a->opt_key[i] = k;
        grow(k);
        a->opt_val[i] = one_line(r, "", POS_STYLE_VALUE);
        chev = pocketui_label(r, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
        pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
        a->opt_row[i] = r;
    }
    psk_recrow_build(a, opts); /* RECORDER: Record to the card, after Stop after */

    priv = panel(a->setup_r, "PRIVACY", NULL);
    a->priv_text = wrapping(priv, priv_ether, POS_STYLE_TEXT_SECONDARY);

    /* CAPTURES (M8's saved captures, ADR-016 rule 10; EVIDENCE OUT): how
     * many files the folder holds, captures and exports, and the way to the
     * page that lists them. */
    saved = panel(a->setup_r, "CAPTURES", &a->saves_title);
    lv_obj_set_style_pad_row(saved, 0, 0);
    a->saves_row = row(saved, 8);
    lv_obj_set_height(a->saves_row, POCKETUI_ROW_H);
    pos_style_add(a->saves_row, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_add_flag(a->saves_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(a->saves_row, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(a->saves_row, on_saves, LV_EVENT_CLICKED, a);
    grow(one_line(a->saves_row, "On this device", POS_STYLE_TEXT_SECONDARY));
    a->saves_val = one_line(a->saves_row, "NONE", POS_STYLE_VALUE);
    pos_style_add(pocketui_label(a->saves_row, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL), POS_STYLE_ACCENT_TEXT, 0);

    empty = panel(a->setup_r, "TRAFFIC", NULL);
    lv_obj_set_style_min_height(empty, 120, 0);
    lv_obj_set_flex_align(empty, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    one_line(empty, "NO CAPTURE YET", POS_STYLE_CAPTION);
}

struct proto_paint {
    lv_obj_t *swatch[PPC_CLASS_COUNT];
    lv_obj_t *bar[PPC_CLASS_COUNT];
    uint16_t share[PPC_CLASS_COUNT]; /* permille */
};

static lv_color_t class_color(unsigned cls)
{
    int hue = psk_class_hue(cls);

    return hue < 0 ? pos_theme_color(POS_COLOR_TEXT_SECONDARY) : pos_identity_hue((unsigned)hue);
}

static void paint_rect(lv_layer_t *layer, const lv_area_t *a, lv_color_t color)
{
    lv_draw_rect_dsc_t dsc;

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = 0;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.bg_color = color;
    lv_draw_rect(layer, &dsc, a);
}

static void protos_draw(lv_event_t *e)
{
    const struct proto_paint *pp = lv_obj_get_user_data(lv_event_get_target_obj(e));
    lv_layer_t *layer = lv_event_get_layer(e);
    unsigned c;

    if (!pp || !layer) {
        return;
    }
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        lv_area_t sw;
        lv_area_t bar;
        lv_area_t fill;
        int32_t w;

        if (lv_obj_has_flag(pp->swatch[c], LV_OBJ_FLAG_HIDDEN)) {
            continue;
        }
        lv_obj_get_coords(pp->swatch[c], &sw);
        paint_rect(layer, &sw, class_color(c));
        lv_obj_get_coords(pp->bar[c], &bar);
        paint_rect(layer, &bar, pos_theme_color(POS_COLOR_SURFACE_RAISED));
        w = (int32_t)((int64_t)lv_area_get_width(&bar) * pp->share[c] / 1000);
        if (w < 1 && pp->share[c] > 0) {
            w = 1; /* present, however small */
        }
        if (w > 0) {
            fill = bar;
            fill.x2 = fill.x1 + w - 1;
            paint_rect(layer, &fill, class_color(c));
        }
    }
}

static void protos_delete(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);

    free(lv_obj_get_user_data(obj));
    lv_obj_set_user_data(obj, NULL);
}

#define SCALE_W 70 /* graph and scale: 488 px, the content width of a portrait panel */

static void build_traffic(struct psk_app *a, lv_obj_t *parent)
{
    static const char *const scale[] = { "10", "100", "1k", "10k" };
    static const uint64_t decade[] = { 10, 100, 1000, 10000 };
    lv_obj_t *t = panel(parent, "TRAFFIC · LAST 60 S", NULL);
    int32_t lh = pocketui_role_line_height(POS_STYLE_CAPTION);
    lv_obj_t *head;
    lv_obj_t *left;
    lv_obj_t *right;
    lv_obj_t *band;
    lv_obj_t *axis;
    lv_obj_t *rule;
    lv_obj_t *rd;
    lv_obj_t *lb;
    int32_t y;
    int k;

    a->traffic = t;
    lv_obj_set_style_pad_row(t, 0, 0);
    lv_obj_set_style_pad_bottom(t, 14, 0);
    /* The rate and the throughput: 76 px at Small, so the graph starts where
     * the mockup has it; taller at a larger text size. */
    head = row(t, 12);
    a->lw.head = head;
    lv_obj_set_style_min_height(head, 76, 0);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    left = row(head, 10);
    lv_obj_set_width(left, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    a->rate = one_line(left, "0", POS_STYLE_HERO_48);
    lb = one_line(left, "PKT/S", POS_STYLE_CAPTION);
    lv_obj_set_style_pad_bottom(lb, 10, 0);
    right = column(head, 2);
    lv_obj_set_width(right, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(right, 6, 0);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    a->throughput = one_line(right, "0 BIT/S", POS_STYLE_VALUE);
    a->lw.thr = one_line(right, "THROUGHPUT", POS_STYLE_CAPTION);
    a->lw.totals = one_line(right, "", POS_STYLE_CAPTION); /* wide: what SESSION says, tall */
    lv_obj_add_flag(a->lw.totals, LV_OBJ_FLAG_HIDDEN);

    /* The graph and its scale: fixed size at every text size (DS §59.3). */
    /* The scale stays beside the graph at every width (landscape too). */
    band = psk_box(t);
    a->lw.band = band;
    lv_obj_set_size(band, PSK_GRAPH_W + SCALE_W, PSK_GRAPH_H);
    a->graph = psk_graph_create(band);
    lv_obj_add_flag(a->graph, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(a->graph, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(a->graph, on_graph, LV_EVENT_CLICKED, a);
    for (k = 0; k < 4; k++) {
        lb = pocketui_label(band, scale[k], POS_STYLE_CAPTION);
        a->lw.scale[k] = lb;
        lv_obj_add_style(lb, pos_style_fixed_size(POS_STYLE_CAPTION), 0);
        y = PSK_GRAPH_BAND - psk_graph_height_of(decade[k]) - lh / 2;
        /* 10k sits 4 px below the band's top: its label stays inside. */
        lv_obj_align(lb, LV_ALIGN_TOP_RIGHT, 0, y < 0 ? 0 : y);
    }
    axis = psk_box(t);
    a->lw.axis = axis;
    lv_obj_set_size(axis, PSK_GRAPH_W, lh);
    lv_obj_set_style_margin_top(axis, 7, 0);
    lb = pocketui_label(axis, "-60 S", POS_STYLE_CAPTION);
    lv_obj_add_style(lb, pos_style_fixed_size(POS_STYLE_CAPTION), 0);
    lv_obj_align(lb, LV_ALIGN_TOP_LEFT, 0, 0);
    lb = pocketui_label(axis, "NOW", POS_STYLE_CAPTION);
    lv_obj_add_style(lb, pos_style_fixed_size(POS_STYLE_CAPTION), 0);
    lv_obj_align(lb, LV_ALIGN_TOP_RIGHT, 0, 0);
    rule = psk_box(t);
    lv_obj_set_size(rule, LV_PCT(100), 1);
    lv_obj_set_style_margin_top(rule, 2, 0);
    pos_style_add(rule, POS_STYLE_DIVIDER, 0);

    /* The readout: the selected second (or the newest), and the way to its
     * packets. The row is 24 px; its click area reaches 20 px past it. */
    rd = row(t, 8);
    lv_obj_set_style_min_height(rd, 24, 0);
    lv_obj_set_style_margin_top(rd, 5, 0);
    lv_obj_set_flex_align(rd, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(rd, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(rd, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_ext_click_area(rd, 20);
    lv_obj_add_event_cb(rd, on_to_packets, LV_EVENT_CLICKED, a);
    a->readout = one_line(rd, "", POS_STYLE_CAPTION);
    grow(a->readout);
    lb = pocketui_label(rd, "\xe2\x80\xba PACKETS", POS_STYLE_CAPTION);
    pos_style_add(lb, POS_STYLE_ACCENT_TEXT, 0);
}

static void build_protocols(struct psk_app *a, lv_obj_t *parent)
{
    lv_obj_t *p = panel(parent, "PROTOCOLS · SESSION", NULL);
    struct proto_paint *pp = calloc(1, sizeof(*pp));
    unsigned r;

    a->protos = p;
    /* Cells 236 x 52 at x 40 and 292 (mockup 01): 19 px each side. */
    lv_obj_set_style_pad_hor(p, 19, 0);
    lv_obj_set_style_pad_top(p, 17, 0);
    lv_obj_set_style_pad_bottom(p, 13, 0);
    lv_obj_set_style_pad_row(p, 0, 0);
    for (r = 0; r < PPC_CLASS_COUNT / 2; r++) {
        lv_obj_t *line = row(p, 16);
        unsigned k;

        lv_obj_set_style_min_height(line, 52, 0);
        lv_obj_set_flex_align(line, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        for (k = 0; k < 2; k++) {
            unsigned c = r * 2u + k;
            int hue = psk_class_hue(c);
            lv_obj_t *cell = column(line, 0);
            lv_obj_t *top;

            grow(cell);
            lv_obj_set_style_min_height(cell, 52, 0);
            lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(cell, LV_OBJ_FLAG_CLICK_FOCUSABLE);
            lv_obj_set_user_data(cell, (void *)(intptr_t)c);
            lv_obj_add_event_cb(cell, on_proto, LV_EVENT_CLICKED, a);
            a->proto_cell[c] = cell;
            top = row(cell, 8);
            lv_obj_set_style_min_height(top, 30, 0);
            a->proto_swatch[c] = psk_box(top);
            lv_obj_set_size(a->proto_swatch[c], 10, 10);
            a->proto_word[c] = one_line(top, psk_class_word(c), POS_STYLE_CAPTION);
            if (hue >= 0) {
                lv_obj_add_style(a->proto_word[c], pos_style_identity((unsigned)hue), 0);
            }
            a->proto_rate[c] = one_line(top, "0/s", POS_STYLE_CAPTION);
            grow(a->proto_rate[c]);
            a->proto_share[c] = one_line(top, "0.0%", POS_STYLE_VALUE);
            a->proto_bar[c] = psk_box(cell);
            lv_obj_set_size(a->proto_bar[c], LV_PCT(100), 3);
            lv_obj_set_style_margin_top(a->proto_bar[c], 6, 0);
            if (pp) {
                pp->swatch[c] = a->proto_swatch[c];
                pp->bar[c] = a->proto_bar[c];
            }
        }
    }
    /* Swatches and share bars in their class colours: drawn by one object
     * over the panel (DS §59.2 places), last child so it paints on top, and
     * watched for theme and display-mode changes. */
    a->proto_paint = psk_box(p);
    lv_obj_add_flag(a->proto_paint, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(a->proto_paint, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(a->proto_paint, LV_PCT(100), LV_PCT(100));
    lv_obj_set_user_data(a->proto_paint, pp);
    lv_obj_add_event_cb(a->proto_paint, protos_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(a->proto_paint, protos_delete, LV_EVENT_DELETE, NULL);
    pos_theme_watch(a->proto_paint);
}

/* LIVE's wide face (DS §59.18): the classes in one strip with the largest
 * named under it, and the buffer in one line. The tall shape has PROTOCOLS
 * and SESSION instead. */
#define STRIP_H 14
#define STRIP_CELL_H 64 /* a finger's height: the strip and its words */

static void strip_draw(lv_event_t *e)
{
    const struct psk_app *a = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box;
    uint32_t sum = 0;
    int32_t room;
    int32_t used = 0;
    int32_t px[PPC_CLASS_COUNT];
    unsigned present = 0;
    unsigned largest = 0;
    unsigned c;

    lv_obj_get_coords(lv_event_get_target_obj(e), &box);
    box.y2 = box.y1 + STRIP_H - 1;
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        sum += a->lw.share[c];
        present += a->lw.share[c] > 0;
        largest = a->lw.share[c] > a->lw.share[largest] ? c : largest;
    }
    if (sum == 0) {
        paint_rect(layer, &box, pos_theme_color(POS_COLOR_SURFACE_RAISED));
        return;
    }
    /* 2 px between two; a class that is there has 3 px, however small, and
     * the largest gives what that takes. */
    room = lv_area_get_width(&box) - 2 * (int32_t)(present - 1);
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        px[c] = a->lw.share[c] ? LV_MAX((int32_t)((int64_t)room * a->lw.share[c] / sum), 3) : 0;
        used += px[c];
    }
    px[largest] += room - used;
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        lv_area_t r = box;

        if (px[c] <= 0) {
            continue;
        }
        r.x2 = r.x1 + px[c] - 1;
        paint_rect(layer, &r, class_color(c));
        box.x1 = r.x2 + 3;
    }
}

static void on_strip_class(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int c = a->lw.cls_of[index_of(e)];

    if (c >= 0) {
        psk_show_class(a, (unsigned)c);
    }
}

/* The rest of the classes: NETWORK has every share. */
static void on_strip_more(lv_event_t *e)
{
    psk_select_tab(lv_event_get_user_data(e), PSK_TAB_NETWORK);
}

static lv_obj_t *strip_cell(struct psk_app *a, int i, lv_event_cb_t cb, lv_obj_t **text)
{
    lv_obj_t *c = psk_box(a->lw.strip);

    lv_obj_set_size(c, LV_SIZE_CONTENT, STRIP_CELL_H);
    lv_obj_set_style_min_width(c, POCKETUI_TOUCH_MIN, 0);
    lv_obj_set_style_pad_top(c, STRIP_H + 14, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(c, (void *)(intptr_t)i);
    lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, a);
    *text = pocketui_label(c, "", POS_STYLE_CAPTION);
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    return c;
}

static void build_strip(struct psk_app *a, lv_obj_t *parent)
{
    int i;

    a->lw.strip = row(parent, PSK_GAP);
    lv_obj_set_height(a->lw.strip, STRIP_CELL_H);
    lv_obj_set_flex_align(a->lw.strip, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_event_cb(a->lw.strip, strip_draw, LV_EVENT_DRAW_MAIN, a);
    pos_theme_watch(a->lw.strip);
    for (i = 0; i < PSK_LW_CLASSES; i++) {
        a->lw.cls[i] = strip_cell(a, i, on_strip_class, &a->lw.cls_text[i]);
        a->lw.cls_of[i] = -1;
    }
    a->lw.more = strip_cell(a, i, on_strip_more, &a->lw.more_text);
    lv_obj_set_style_text_align(a->lw.more_text, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_width(a->lw.more_text, LV_PCT(100));
    lv_obj_add_flag(a->lw.strip, LV_OBJ_FLAG_HIDDEN);
}

static void buffer_draw(lv_event_t *e)
{
    const struct psk_app *a = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box;

    lv_obj_get_coords(lv_event_get_target_obj(e), &box);
    paint_rect(layer, &box, pos_theme_color(POS_COLOR_SURFACE_RAISED));
    if (a->lw.fill > 0) {
        box.x2 = box.x1 + LV_MAX((int32_t)((int64_t)lv_area_get_width(&box) * LV_MIN(a->lw.fill, 1000) / 1000), 1) - 1;
        paint_rect(layer, &box, pos_theme_color(POS_COLOR_TEXT_PRIMARY));
    }
}

static void build_buffer(struct psk_app *a, lv_obj_t *parent)
{
    a->lw.buf = row(parent, 12);
    a->lw.buf_text = pocketui_label(a->lw.buf, "", POS_STYLE_CAPTION);
    a->lw.buf_bar = psk_box(a->lw.buf);
    lv_obj_set_height(a->lw.buf_bar, 4);
    grow(a->lw.buf_bar);
    lv_obj_add_event_cb(a->lw.buf_bar, buffer_draw, LV_EVENT_DRAW_MAIN, a);
    pos_theme_watch(a->lw.buf_bar);
    a->lw.buf_drop = pocketui_label(a->lw.buf, "", POS_STYLE_CAPTION);
    lv_obj_add_flag(a->lw.buf, LV_OBJ_FLAG_HIDDEN);
}

/* PORT's line (protocol 11): the diagnosis lines' slab, first among them, a
 * finger's target high (POCKETUI_TOUCH_MIN), full width in both shapes; a
 * tap opens the PORT tab. Painted from the identity and the totals alone:
 * LIVE asks the helper for no list. */
static void on_port_line(lv_event_t *e)
{
    psk_select_tab(lv_event_get_user_data(e), PSK_TAB_PORT);
}

/* FLOWS' line (protocol 12): after PORT's, the same slab; a tap opens the
 * FLOWS tab. From the totals alone: LIVE asks the helper for no list. */
static void on_flow_line(lv_event_t *e)
{
    psk_select_tab(lv_event_get_user_data(e), PSK_TAB_FLOWS);
}

static void build_flow_line(struct psk_app *a, lv_obj_t *parent)
{
    lv_obj_t *r = psk_box(parent);
    lv_obj_t *left;
    lv_obj_t *chev;

    pos_style_add(r, POS_STYLE_SLAB, 0);
    pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, POCKETUI_RADIUS, 0);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(r, POCKETUI_TOUCH_MIN, 0);
    lv_obj_set_style_pad_hor(r, 12, 0);
    lv_obj_set_style_pad_ver(r, 6, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 10, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(r, on_flow_line, LV_EVENT_CLICKED, a);
    left = column(r, 2);
    grow(left);
    lv_obj_set_style_min_height(left, POCKETUI_TOUCH_MIN - 12, 0);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
    one_line(left, "FLOWS", POS_STYLE_CAPTION);
    /* One line: a dots-mode label with an automatic height wraps. */
    a->flow_text = one_line(left, "", POS_STYLE_CAPTION);
    lv_obj_set_width(a->flow_text, LV_PCT(100));
    lv_obj_set_height(a->flow_text, pocketui_role_line_height(POS_STYLE_CAPTION));
    chev = pocketui_label(r, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
    pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
    a->flow_row = r;
    lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
}

static void build_port_line(struct psk_app *a, lv_obj_t *parent)
{
    lv_obj_t *r = psk_box(parent);
    lv_obj_t *left;
    lv_obj_t *top;
    lv_obj_t *chev;

    pos_style_add(r, POS_STYLE_SLAB, 0);
    pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, POCKETUI_RADIUS, 0);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(r, POCKETUI_TOUCH_MIN, 0);
    lv_obj_set_style_pad_hor(r, 12, 0);
    lv_obj_set_style_pad_ver(r, 6, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 10, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(r, on_port_line, LV_EVENT_CLICKED, a);
    left = column(r, 2);
    grow(left);
    /* Its lines in the middle of the target: a row places its items by its
     * content's height, so the column holds the target's height itself. */
    lv_obj_set_style_min_height(left, POCKETUI_TOUCH_MIN - 12, 0);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
    top = row(left, 10);
    lv_obj_add_flag(top, LV_OBJ_FLAG_EVENT_BUBBLE);
    one_line(top, "PORT", POS_STYLE_CAPTION);
    a->port_sev = one_line(top, "", POS_STYLE_CAPTION);
    /* One line: a dots-mode label with an automatic height wraps. */
    a->port_text = one_line(left, "", POS_STYLE_CAPTION);
    lv_obj_set_width(a->port_text, LV_PCT(100));
    lv_obj_set_height(a->port_text, pocketui_role_line_height(POS_STYLE_CAPTION));
    chev = pocketui_label(r, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
    pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
    a->port_row = r;
    lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
}

/* SIGNALS (M7, mockup 01): the findings of the capture, each the way to its
 * packets. Six cells of 68 px, three to a row (the mockup drew four in a
 * line; M7 has five, M11.1 six: DS §59.11), DNS's on the first row, TCP's
 * on the second. A count above zero is drawn in status_warn, the colour
 * kept for findings (DS §59.2). Under them PORT's line (protocol 11) and the
 * DNS and TCP diagnosis (M11.1): a line each with its severity, the way to
 * its tab or its sheet. */
static void build_signals(struct psk_app *a, lv_obj_t *parent)
{
    lv_obj_t *p = panel(parent, "SIGNALS \xc2\xb7 TAP TO LIST", NULL);
    lv_obj_t *look = row(p, 12);
    lv_obj_t *grid = psk_box(p);
    unsigned i;

    /* Wide: what stands over the rows of the findings counted. */
    a->lw.look = look;
    a->lw.look_text = one_line(look, "", POS_STYLE_CAPTION);
    grow(a->lw.look_text);
    a->lw.look_quiet = one_line(look, "", POS_STYLE_CAPTION);
    lv_obj_add_flag(look, LV_OBJ_FLAG_HIDDEN);
    a->signals = p;
    lv_obj_add_event_cb(p, on_fit_style, LV_EVENT_STYLE_CHANGED, a);
    lv_obj_set_style_pad_hor(p, 14, 0);
    lv_obj_set_style_pad_top(p, 22, 0);
    lv_obj_set_style_pad_bottom(p, 14, 0);
    lv_obj_set_width(grid, LV_PCT(100));
    lv_obj_set_height(grid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, PSK_GAP, 0);
    lv_obj_set_style_pad_row(grid, PSK_GAP, 0);
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        /* DNS FAIL, NO DNS REPLY, UNREACH; TCP RST, RETRANS, NO ANSWER.
         * The user data is the finding's bit. */
        static const uint8_t order[PPC_SIGNAL_COUNT] = { 2, 5, 3, 1, 0, 4 };
        unsigned bit = order[i];
        lv_obj_t *c = psk_box(grid);
        lv_obj_t *left;
        lv_obj_t *chev;

        pos_style_add(c, POS_STYLE_SLAB, 0);
        pos_style_add(c, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        pos_style_add(c, POS_STYLE_SLAB_PRESSED, LV_STATE_USER_1); /* wide: counted again (psk_live_tick) */
        lv_obj_set_style_radius(c, POCKETUI_RADIUS, 0);
        lv_obj_set_width(c, LV_PCT(32));
        lv_obj_set_height(c, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(c, 68, 0);
        lv_obj_set_style_pad_hor(c, 12, 0);
        lv_obj_set_style_pad_ver(c, 8, 0);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(c, (void *)(intptr_t)bit);
        lv_obj_add_event_cb(c, on_signal, LV_EVENT_CLICKED, a);
        left = column(c, 2);
        grow(left);
        lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
        {
            /* One line: a dots-mode label with an automatic height wraps. */
            lv_obj_t *w = one_line(left, psk_signal_word(bit), POS_STYLE_CAPTION);

            a->sig_word[bit] = w;
            lv_obj_set_width(w, LV_PCT(100));
            lv_obj_set_height(w, pocketui_role_line_height(POS_STYLE_CAPTION));
        }
        a->sig_val[bit] = one_line(left, "0", POS_STYLE_VALUE);
        lv_obj_set_width(a->sig_val[bit], LV_PCT(100));
        chev = pocketui_label(c, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
        pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
        a->sig_cell[bit] = c;
    }
    {
        lv_obj_t *dg = psk_box(p);
        unsigned k;

        a->diag_box = dg;
        lv_obj_set_width(dg, LV_PCT(100));
        lv_obj_set_height(dg, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(dg, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(dg, PSK_GAP, 0);
        lv_obj_set_style_pad_row(dg, PSK_GAP, 0);
        build_port_line(a, dg);
        build_flow_line(a, dg);
        for (k = 0; k < PSK_LIVE_DIAGS; k++) {
            unsigned cls = k == PSK_DIAG_DNS ? PPC_CLASS_DNS : PPC_CLASS_TCP;
            int hue = k < PSK_DIAG_KINDS ? psk_class_hue(cls) : -1;
            /* The network's line stays in SIGNALS in both shapes: wide, DNS
             * and TCP move under TRAFFIC and it keeps the right column,
             * which has the room. */
            lv_obj_t *r = psk_box(k < PSK_DIAG_KINDS ? dg : p);
            lv_obj_t *left;
            lv_obj_t *top;
            lv_obj_t *w;
            lv_obj_t *chev;

            pos_style_add(r, POS_STYLE_SLAB, 0);
            pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
            lv_obj_set_style_radius(r, POCKETUI_RADIUS, 0);
            lv_obj_set_width(r, LV_PCT(100));
            lv_obj_set_height(r, LV_SIZE_CONTENT);
            lv_obj_set_style_min_height(r, PSK_ROW_H, 0);
            lv_obj_set_style_pad_hor(r, 12, 0);
            lv_obj_set_style_pad_ver(r, 6, 0);
            lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(r, 10, 0);
            lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
            lv_obj_set_user_data(r, (void *)(intptr_t)k);
            lv_obj_add_event_cb(r, on_diag, LV_EVENT_CLICKED, a);
            /* Two lines: the protocol in its hue and the severity's word,
             * then the summary, problems first. */
            left = column(r, 2);
            grow(left);
            lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
            top = row(left, 10);
            lv_obj_add_flag(top, LV_OBJ_FLAG_EVENT_BUBBLE);
            w = one_line(top, k < PSK_DIAG_KINDS ? psk_class_word(cls) : "NETWORK", POS_STYLE_CAPTION);
            a->diag_word[k] = w;
            if (hue >= 0) {
                lv_obj_add_style(w, pos_style_identity((unsigned)hue), 0);
            }
            a->diag_sev[k] = one_line(top, psk_sev_word(PSK_SEV_NONE), POS_STYLE_CAPTION);
            /* One line: a dots-mode label with an automatic height wraps. */
            a->diag_text[k] = one_line(left, "", POS_STYLE_CAPTION);
            lv_obj_set_width(a->diag_text[k], LV_PCT(100));
            lv_obj_set_height(a->diag_text[k], pocketui_role_line_height(POS_STYLE_CAPTION));
            chev = pocketui_label(r, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
            pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
            a->diag_row[k] = r;
        }
    }
}

/* The session summary (R1.1): a line each for how long, how much was seen,
 * what, the findings, the marks, the limits and the record SAVE writes.
 * First on LIVE once the capture has stopped, so STOP is answered with what
 * the capture amounts to; SAVE stays where it is, in the capture bar. */
static void on_sum(lv_event_t *e);

static void build_summary(struct psk_app *a, lv_obj_t *parent)
{
    lv_obj_t *p = panel(parent, "SESSION SUMMARY", NULL);
    unsigned i;

    a->summary = p;
    lv_obj_set_style_pad_hor(p, 14, 0);
    lv_obj_set_style_pad_bottom(p, 14, 0);
    lv_obj_set_style_pad_row(p, 6, 0);
    for (i = 0; i < PSK_SUM_LINES; i++) {
        lv_obj_t *r = row(p, 12);

        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        /* R4: a line with somewhere to go takes a tap, pressed as a slab is,
         * and shows a chevron (sum_leads) */
        pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        /* A finger's line: 10 px above and below its text (at least 40 px
         * for one line), and 3 px more each way to tap - the rows are 6 px
         * apart, so no two targets overlap. The caption stays level with
         * the text's first line (R1.1). */
        lv_obj_set_style_pad_ver(r, 10, 0);
        lv_obj_set_ext_click_area(r, 3);
        lv_obj_set_user_data(r, (void *)(intptr_t)i);
        lv_obj_add_event_cb(r, on_sum, LV_EVENT_CLICKED, a);
        a->sum_row[i] = r;
        a->sum_cap[i] = one_line(r, "", POS_STYLE_CAPTION);
        pos_style_add(a->sum_cap[i], POS_STYLE_TEXT_SECONDARY, 0);
        lv_obj_set_style_min_width(a->sum_cap[i], 104, 0);
        lv_obj_add_flag(a->sum_cap[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        a->sum_text[i] = wrapping(r, "", POS_STYLE_CAPTION);
        lv_obj_add_flag(a->sum_text[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        grow(a->sum_text[i]);
        a->sum_chev[i] = pocketui_label(r, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
        pos_style_add(a->sum_chev[i], POS_STYLE_ACCENT_TEXT, 0);
        lv_obj_add_flag(a->sum_chev[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_flag(a->sum_chev[i], LV_OBJ_FLAG_HIDDEN);
    }
    /* EVIDENCE OUT: EXPORT… (the whole capture or a part) and CAPTURES (the
     * folder), two slabs side by side under the lines: the summary's way
     * on, as SAVE is the bar's */
    a->sum_ways = row(p, PSK_GAP);
    lv_obj_set_style_margin_top(a->sum_ways, 6, 0);
    /* and COMPARE… under them (ADR-016 amendment 14) */
    for (i = 0; i < 3; i++) {
        lv_obj_t *s = row(i == 2 ? row(p, 0) : a->sum_ways, 8);
        lv_obj_t *t;
        lv_obj_t *chev;

        grow(s);
        /* a fixed height: this LVGL places a row's items by its content,
         * not by a min_height, and the words sit in the middle of it */
        lv_obj_set_height(s, POCKETUI_TOUCH_MIN);
        pos_style_add(s, POS_STYLE_BUTTON_SECONDARY, 0);
        pos_style_add(s, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_style_pad_hor(s, 12, 0);
        lv_obj_set_style_pad_ver(s, 6, 0);
        lv_obj_set_flex_align(s, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(s, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_add_event_cb(s, i == 2 ? on_sum_compare : i ? on_sum_files : on_sum_export, LV_EVENT_CLICKED, a);
        t = pocketui_label(s, i == 2 ? "COMPARE\xe2\x80\xa6" : i ? psk_xo_word(PSK_XO_W_CAPTURES) : psk_xo_entry_title(),
                           POS_STYLE_BUTTON_LABEL);
        lv_obj_add_flag(t, LV_OBJ_FLAG_EVENT_BUBBLE);
        chev = pocketui_label(s, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
        pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
        lv_obj_add_flag(chev, LV_OBJ_FLAG_EVENT_BUBBLE);
        if (i == 2) {
            a->sum_compare = s;
        } else if (i) {
            a->sum_files = s;
            a->sum_files_text = t;
        } else {
            a->sum_export = s;
            a->sum_export_text = t;
        }
    }
    psk_set_hidden(p, true);
}

bool psk_summary_shown(const struct psk_app *a)
{
    return a->summary && !lv_obj_has_flag(a->summary, LV_OBJ_FLAG_HIDDEN) && a->view == PSK_VIEW_LIVE &&
           a->cur == PSK_TAB_LIVE && !a->ev_view && !a->cap_view && !a->tl.view;
}

/* Where a summary line leads (R4): SEEN and FINDINGS to NETWORK, PORT to
 * the PORT tab, MARKS to the newest mark's evidence, RECORD to the saved
 * captures once written; the rest nowhere. */
static bool sum_leads(const struct psk_app *a, unsigned line)
{
    const struct psk_model *m = a->model;

    switch (line) {
    case PSK_SUM_PORT:
        return !m->air && psk_port_offered(a);
    case PSK_SUM_FLOWS:
        return !m->air && psk_flows_offered(a) && m->have_flow && m->ft.flows > 0;
    case PSK_SUM_SEEN:
    case PSK_SUM_FINDINGS:
        return !a->simulated || m->have_net || m->air;
    case PSK_SUM_MARKS:
        return psk_ev_held(m) > 0;
    case PSK_SUM_RECORD:
        return m->save == PSK_SAVE_DONE || psk_rec_session(a); /* a recording lies in CAPTURES too */
    default:
        return false;
    }
}

static void on_sum(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    unsigned i = (unsigned)index_of(e);

    if (i >= PSK_SUM_LINES || !sum_leads(a, i) || !psk_capture_present(a)) {
        return;
    }
    if (i == PSK_SUM_MARKS) {
        psk_ev_go(a, 0);
    } else if (i == PSK_SUM_PORT) {
        psk_select_tab(a, PSK_TAB_PORT);
    } else if (i == PSK_SUM_FLOWS) {
        psk_select_tab(a, PSK_TAB_FLOWS);
    } else if (i == PSK_SUM_RECORD) {
        psk_cap_show(a, true); /* CAPTURES, where the record lies beside its capture */
    } else {
        psk_select_tab(a, PSK_TAB_NETWORK);
        if (i == PSK_SUM_FINDINGS) {
            /* To the findings themselves: their panel's top just under the
             * page's, wherever the page was scrolled before. */
            lv_obj_t *pg = a->page[PSK_TAB_NETWORK];
            lv_area_t pa;
            lv_area_t fa;

            lv_obj_update_layout(pg);
            lv_obj_get_coords(pg, &pa);
            lv_obj_get_coords(a->nv_finds_panel, &fa);
            lv_obj_scroll_to_y(pg, lv_obj_get_scroll_y(pg) + (fa.y1 - pa.y1) - 14, LV_ANIM_OFF);
        }
    }
}

static void paint_summary(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    bool on = psk_capture_present(a) && (m->state == PPC_STATE_STOPPED || m->state == PPC_STATE_SAVING);
    struct psk_sum_setup set;
    struct psk_sum s;
    unsigned i;

    psk_set_hidden(a->summary, !on);
    if (!on) {
        return;
    }
    set.full = a->run_full;
    set.cfilter = (unsigned)a->cfilter;
    set.simulated = a->simulated;
    set.reopened = psk_reopened(a);
    set.ro = m->reopened ? &m->ro : NULL;
    if (a->tl.src == PSK_TL_WINDOW) {
        psk_rec_window_summary(m, &s); /* RECORDER: a stretch of a recording */
    } else {
        psk_summary(m, &set, &s);
        if (psk_rec_session(a)) {
            psk_rec_sum_record(m, s.text[PSK_SUM_RECORD], sizeof(s.text[0]));
        }
    }
    for (i = 0; i < PSK_SUM_LINES; i++) {
        bool leads = sum_leads(a, i);

        /* A line with nothing to say is not shown: PORT's, for AIR. */
        psk_set_hidden(a->sum_row[i], !s.text[i][0]);
        psk_text(a->sum_cap[i], s.caption[i]);
        psk_set_hidden(a->sum_chev[i], !leads);
        if (a->tl.src == PSK_TL_WINDOW || (i == PSK_SUM_RECORD && psk_rec_session(a))) {
            /* RECORDER: a time is never broken at a colon, nor a name at a dash.
             * The caption and the chevron beside it take their room first. */
            lv_obj_update_layout(a->sum_row[i]);
            psk_fit_words(a->sum_text[i], s.text[i]);
        } else {
            psk_text(a->sum_text[i], s.text[i]);
        }
        tone(a->sum_text[i], s.sev[i] == PSK_SEV_WARN ? POS_STYLE_STATUS_WARN_TEXT : TONE_NONE);
        if (leads != lv_obj_has_flag(a->sum_row[i], LV_OBJ_FLAG_CLICKABLE)) {
            if (leads) {
                lv_obj_add_flag(a->sum_row[i], LV_OBJ_FLAG_CLICKABLE);
            } else {
                lv_obj_clear_flag(a->sum_row[i], LV_OBJ_FLAG_CLICKABLE);
            }
        }
    }
    /* EXPORT… once it can be asked for (not while SAVE writes, nor a file
     * still being read); CAPTURES always */
    psk_set_hidden(a->sum_export, !psk_export_offered(a));
    psk_set_hidden(lv_obj_get_parent(a->sum_compare), !psk_ref_offered_now(a));
}

static void build_live(struct psk_app *a, lv_obj_t *p)
{
    lv_obj_t *r;
    lv_obj_t *session;

    a->live = column(p, PSK_PANEL_GAP);
    let_titles_out(a->live);
    a->live_l = column(a->live, PSK_PANEL_GAP);
    a->live_r = column(a->live, PSK_PANEL_GAP);
    psk_recpanel_build(a, a->live_l); /* RECORDER: first, while and after a capture records */
    build_summary(a, a->live_l);
    build_traffic(a, a->live_l);
    build_strip(a, a->live_r);
    build_buffer(a, a->live_r);
    build_protocols(a, a->live_r);

    session = panel(a->live_r, "SESSION", NULL);
    a->lw.session = session;
    lv_obj_set_style_pad_top(session, 18, 0);
    lv_obj_set_style_pad_bottom(session, 18, 0);
    r = row(session, 12);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    a->cell[0] = cell(r, "PACKETS");
    a->cell[1] = cell(r, "BYTES");
    a->cell[2] = cell(r, "DROPPED");
    a->cell[3] = cell(r, "BUFFER");
    build_signals(a, a->live_r);
    a->later = wrapping(a->live_r, "", POS_STYLE_TEXT_SECONDARY);
    a->send_row = row(a->live_r, 8);
    lv_obj_set_height(a->send_row, POCKETUI_ROW_H);
    grow(one_line(a->send_row, "Sent to a computer", POS_STYLE_TEXT_SECONDARY));
    a->send_val = one_line(a->send_row, "", POS_STYLE_VALUE);
    psk_set_hidden(a->send_row, true);
    a->stay_row = row(a->live_r, 8);
    lv_obj_set_height(a->stay_row, POCKETUI_ROW_H);
    pos_style_add(a->stay_row, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_add_flag(a->stay_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(a->stay_row, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(a->stay_row, on_stay, LV_EVENT_CLICKED, a);
    grow(one_line(a->stay_row, opt_key[PSK_OPT_STAY], POS_STYLE_TEXT_SECONDARY));
    a->stay_val = one_line(a->stay_row, "OFF", POS_STYLE_VALUE);
}

static const char err_memory[] = "The capture helper stopped while it was running. The packets it held in memory went "
                                 "with it. Nothing was written to storage.";

static void build_error(struct psk_app *a, lv_obj_t *p)
{
    lv_obj_t *e;
    lv_obj_t *t;
    lv_obj_t *last;
    lv_obj_t *r;

    a->error = column(p, PSK_PANEL_GAP);
    e = panel(a->error, "CAPTURE HELPER · STOPPED", &t);
    /* The error state's border (DS §2: status_error appears only here). */
    pos_style_add(e, POS_STYLE_FIELD_ERROR, 0);
    pos_style_add(t, POS_STYLE_STATUS_ERROR_TEXT, 0);
    wrapping(e, "Capture ended unexpectedly", POS_STYLE_TITLE);
    a->err_text = wrapping(e, err_memory, POS_STYLE_TEXT_SECONDARY);
    a->err_reason = pocketui_kv_row(e, "Reason", "");
    a->err_iface = pocketui_kv_row(e, "Interface", "RELEASED");
    a->err_report = pocketui_kv_row(e, "Report", "LOGGED");
    tone(a->err_reason, POS_STYLE_STATUS_ERROR_TEXT);
    tone(a->err_iface, POS_STYLE_STATUS_OK_TEXT);

    last = panel(a->error, "LAST SESSION", NULL);
    r = row(last, 12);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    a->last[0] = cell(r, "PACKETS");
    a->last[1] = cell(r, "BYTES");
    a->last[2] = cell(r, "DROPPED");
    a->last[3] = cell(r, "SAVED");
    psk_text(a->last[3], "NO");
    tone(a->last[3], POS_STYLE_STATUS_WARN_TEXT);
}

/* MARK (N1.0, DS §59.11): a strip of its own above the capture bar, so the
 * bar's buttons stay where the mockups have them and MARK is under the same
 * thumb. Beside it, once the capture has a mark, the way to the marks: a
 * slab with a chevron, as every way to another page is. */
static void build_mark(struct psk_app *a)
{
    lv_obj_t *chev;

    a->mark_strip = row(a->frame, PSK_GAP);
    lv_obj_set_height(a->mark_strip, PSK_MARK_H);
    lv_obj_set_style_margin_top(a->mark_strip, 12, 0);
    a->mark_btn = psk_button(a->mark_strip, "MARK THIS MOMENT", false, on_mark, a);
    lv_obj_set_height(a->mark_btn, PSK_MARK_H);
    a->marks_btn = psk_box(a->mark_strip);
    lv_obj_set_size(a->marks_btn, LV_SIZE_CONTENT, PSK_MARK_H);
    pos_style_add(a->marks_btn, POS_STYLE_BUTTON_SECONDARY, 0);
    pos_style_add(a->marks_btn, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_pad_ver(a->marks_btn, 0, 0);
    lv_obj_set_style_pad_hor(a->marks_btn, 12, 0);
    lv_obj_set_flex_flow(a->marks_btn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(a->marks_btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(a->marks_btn, 8, 0);
    lv_obj_add_flag(a->marks_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(a->marks_btn, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(a->marks_btn, on_marks, LV_EVENT_CLICKED, a);
    a->marks_text = pocketui_label(a->marks_btn, "", POS_STYLE_BUTTON_LABEL);
    chev = pocketui_label(a->marks_btn, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
    pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
    lv_obj_add_flag(a->marks_btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(a->mark_strip, LV_OBJ_FLAG_HIDDEN);
}

static void build_bar(struct psk_app *a)
{
    int i;

    a->bar = row(a->frame, PSK_GAP);
    lv_obj_set_height(a->bar, PSK_BAR_H);
    for (i = 0; i < 3; i++) {
        a->btn[i] = psk_button(a->bar, "", false, on_bar, a);
        grow(a->btn[i]);
        lv_obj_set_height(a->btn[i], PSK_BAR_H);
    }
}

void psk_live_build(struct psk_app *a)
{
    lv_obj_t *content;
    int i;

    build_tabs(a);
    psk_settle(a);
    /* The pages share one row: one of them in the tall shape, the list and
     * the inspector side by side in the wide one (psk_shape). */
    content = psk_box(a->frame);
    a->content = content;
    lv_obj_set_width(content, LV_PCT(100));
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_ROW);
    for (i = 0; i < PSK_TAB_COUNT; i++) {
        a->page[i] = page(content);
        psk_set_hidden(a->page[i], i != PSK_TAB_LIVE);
    }
    build_status(a, a->page[PSK_TAB_LIVE]);
    psk_settle(a);
    build_setup(a, a->page[PSK_TAB_LIVE]);
    psk_settle(a);
    build_live(a, a->page[PSK_TAB_LIVE]);
    psk_settle(a);
    build_error(a, a->page[PSK_TAB_LIVE]);
    psk_settle(a);
    psk_list_build(a, a->page[PSK_TAB_PACKETS]);
    psk_settle(a);
    psk_inspect_build(a, a->page[PSK_TAB_INSPECT]);
    psk_settle(a);
    psk_net_build(a, a->page[PSK_TAB_NETWORK]);
    psk_settle(a);
    psk_port_build(a, a->page[PSK_TAB_PORT]);   /* off the active screen until it shows */
    psk_settle(a);
    psk_flows_build(a, a->page[PSK_TAB_FLOWS]); /* and FLOWS (protocol 12) */
    psk_settle(a);
    psk_evp_build(a, page(content));
    psk_settle(a);
    psk_cap_build(a, page(content)); /* CAPTURES (EVIDENCE OUT), off the active screen until it shows */
    psk_settle(a);
    psk_tlp_build(a, page(content)); /* the timeline (RECORDER), likewise */
    psk_settle(a);
    build_mark(a);
    build_bar(a);
    lv_obj_set_style_margin_top(a->bar, 12, 0);
}

/* ---- the shape (M9) -------------------------------------------------------------------- *
 *
 * Tall (DS §59.7): the shell's header above, the tabs, one page, the capture
 * bar at the foot. Wide (mockup 08): no shell header (app.h NONE_LANDSCAPE),
 * so the top row is the app's own - a back slab, LIVE and PACKETS, the state
 * chip and one line of the session, and the capture's buttons; under it LIVE
 * in two columns, or the list with the inspector beside it. The same objects
 * in both: they are moved, never built twice. */

/* The wide top row's buttons: their padding and least width (14 and 104
 * before PORT's tab came into the row; DS §59.14). */
#define WIDE_PAD 10
#define WIDE_BTN_MIN 88

static void two_columns(lv_obj_t *holder, lv_obj_t *left, lv_obj_t *right, bool wide, int32_t left_w)
{
    lv_obj_set_flex_flow(holder, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(holder, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(holder, PSK_PANEL_GAP, 0);
    if (wide) {
        lv_obj_set_flex_grow(left, 0);
        lv_obj_set_width(left, left_w);
        grow(right);
    } else {
        lv_obj_set_flex_grow(left, 0);
        lv_obj_set_flex_grow(right, 0);
        lv_obj_set_width(left, LV_PCT(100));
        lv_obj_set_width(right, LV_PCT(100));
    }
}

/* The wide top row closed up: its gaps, the tabs' and MARK's, and the tabs'
 * own padding 4 px less each, so the state's chip stays whole (ADR-016 rule
 * 13) where five tabs, MARK and its count and the capture's buttons leave
 * it too little room (Large, on a panel with a wide inset: Unit A's). */
/* How: 0 as drawn, 1 narrower tabs with their words still apart, 2 and the
 * state's line under its chip, 3 and the words as close as the row may have
 * them. */
static void top_close_up(struct psk_app *a, int how)
{
    int32_t gap = how ? PSK_GAP - 4 : PSK_GAP;
    int i;

    a->top_closed = (uint8_t)how;
    lv_obj_set_style_pad_column(a->top, gap, 0);
    lv_obj_set_style_pad_column(a->tabs, how == 3 ? gap : PSK_GAP, 0);
    lv_obj_set_flex_flow(a->status_row, how >= 2 ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(a->status_row, how >= 2 ? LV_FLEX_ALIGN_CENTER : LV_FLEX_ALIGN_START,
                          how >= 2 ? LV_FLEX_ALIGN_START : LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(a->status_row, 4, 0);
    lv_obj_set_flex_grow(a->status_text, how >= 2 ? 0 : 1);
    if (how >= 2) {
        lv_obj_set_width(a->status_text, LV_PCT(100));
    }
    lv_obj_set_style_pad_column(a->mark_strip, gap, 0);
    lv_obj_set_style_pad_column(a->bar, gap, 0);
    for (i = 0; i < PSK_TAB_COUNT; i++) {
        if (a->wide) {
            lv_obj_set_style_pad_hor(a->tab[i], how == 3 ? 0 : how ? 4 : 8, 0);
            lv_obj_set_style_min_width(a->tab[i], how ? PSK_TOUCH_W : PSK_TAB_W_WIDE, 0);
        }
    }
}

static bool state_fits(const struct psk_app *a, int32_t need)
{
    int32_t chip = lv_obj_get_width(a->chip);

    return lv_obj_get_content_width(a->status_row) >= (a->top_closed >= 2 ? LV_MAX(chip, need) : chip + need);
}

/* Whether the state's chip has its whole width in the wide top row: the
 * row closed up where it has not. Fresh (a new size or text size, MARK or
 * the buttons changed) it is opened and measured anew, laid out at once;
 * else measured as last laid out, so the poll lays nothing out for it and
 * a close-up shows at the next frame. */
static void top_fit_chip(struct psk_app *a, bool fresh)
{
    int32_t need;

    if (!a->wide) {
        return;
    }
    /* And the word that a companion is reading (rule 20), whole. */
    need = a->reading ? pocketui_text_width(a->status_text, "COMPANION") + 12 : 0;
    if (a->tl.src == PSK_TL_WINDOW) { /* which minutes of a recording these are, likewise */
        char b[64];

        psk_rec_window_minutes(a->model, b, sizeof(b));
        need = LV_MAX(need, pocketui_text_width(a->status_text, b) + 12);
    }
    if (fresh) {
        if (a->top_closed) {
            top_close_up(a, 0);
        }
        lv_obj_update_layout(a->top);
    }
    while (a->top_closed < 3 && !state_fits(a, need)) {
        top_close_up(a, a->top_closed + 1);
        if (!fresh) {
            break; /* measured again at the next poll */
        }
        lv_obj_update_layout(a->top);
    }
}

/* The wide top row's words, larger than Small's own at Small (DS §59.18). */
static void top_words(struct psk_app *a, bool wide)
{
    lv_style_t *st = pos_style_least_medium(POS_STYLE_BUTTON_LABEL);
    lv_obj_t *word[PSK_TAB_COUNT + 5];
    int n = 0;
    int i;

    for (i = 0; i < PSK_TAB_COUNT; i++) {
        word[n++] = a->tab_label[i];
    }
    word[n++] = lv_obj_get_child(a->mark_btn, 0);
    word[n++] = a->marks_text;
    for (i = 0; i < 3; i++) {
        word[n++] = lv_obj_get_child(a->btn[i], 0);
    }
    for (i = 0; i < n; i++) {
        lv_obj_remove_style(word[i], st, 0);
        if (wide) {
            lv_obj_add_style(word[i], st, 0);
        }
    }
}

/* A panel without its frame and title, or with them again. */
static void bare_panel(lv_obj_t *p, bool bare)
{
    psk_set_hidden(lv_obj_get_child(p, 0), bare);
    if (bare) {
        lv_obj_set_style_border_width(p, 0, 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_TRANSP, 0); /* Neon fills its panels */
    } else {
        lv_obj_remove_local_style_prop(p, LV_STYLE_BORDER_WIDTH, 0);
        lv_obj_remove_local_style_prop(p, LV_STYLE_BG_OPA, 0);
    }
}

/* LIVE's own parts in the shape in force (DS §59.18). Wide: the traffic
 * without a frame, its graph as large as the column, and beside it the
 * strip, the buffer's line and what needs a look. Tall: as mockup 01. */
static void live_face(struct psk_app *a, bool w)
{
    static const uint64_t decade[4] = { 10, 100, 1000, 10000 };
    int32_t lh = pocketui_role_line_height(POS_STYLE_CAPTION);
    bool big = w && a->lw.big;
    int k;

    bare_panel(a->traffic, w);
    bare_panel(a->signals, w);
    if (w) {
        lv_obj_set_style_pad_hor(a->traffic, 0, 0);
        lv_obj_set_style_pad_top(a->traffic, 0, 0);
        lv_obj_set_style_pad_bottom(a->traffic, 0, 0);
        lv_obj_set_style_pad_hor(a->signals, 2, 0); /* a pressed row's frame is drawn outside it */
        lv_obj_set_style_pad_top(a->signals, 0, 0);
        lv_obj_set_style_pad_bottom(a->signals, 0, 0);
    } else {
        lv_obj_remove_local_style_prop(a->traffic, LV_STYLE_PAD_LEFT, 0);
        lv_obj_remove_local_style_prop(a->traffic, LV_STYLE_PAD_RIGHT, 0);
        lv_obj_set_style_pad_top(a->traffic, PANEL_PAD_TOP, 0);
        lv_obj_set_style_pad_bottom(a->traffic, 14, 0);
        lv_obj_set_style_pad_hor(a->signals, 14, 0);
        lv_obj_set_style_pad_top(a->signals, 22, 0);
        lv_obj_set_style_pad_bottom(a->signals, 14, 0);
    }
    lv_obj_set_style_min_height(a->lw.head, w ? 66 : 76, 0);
    psk_set_hidden(a->lw.thr, w);
    psk_set_hidden(a->lw.totals, !w);
    psk_set_hidden(a->lw.axis, w);
    psk_graph_wide(a->graph, big);
    lv_obj_set_size(a->lw.band, big ? PSK_LIVE_BIG_LEFT_W : PSK_GRAPH_W + SCALE_W, lv_obj_get_style_height(a->graph, 0));
    for (k = 0; k < 4; k++) {
        int32_t y = lv_obj_get_style_height(a->graph, 0) - 1 - psk_graph_y_of(big, decade[k]) - lh / 2;

        lv_obj_align(a->lw.scale[k], LV_ALIGN_TOP_RIGHT, 0, y < 0 ? 0 : y);
    }
    psk_set_hidden(a->protos, w);
    psk_set_hidden(a->lw.session, w);
    psk_set_hidden(a->lw.strip, !w);
    psk_set_hidden(a->lw.buf, !w);
    psk_set_hidden(a->lw.look, !w);
}

void psk_shape(struct psk_app *a)
{
    bool w = a->wide;
    int i;

    /* The top row. */
    lv_obj_set_style_pad_left(a->top, w ? a->top_inset_l : 0, 0);
    lv_obj_set_style_pad_right(a->top, w ? a->top_inset_r : 0, 0);
    psk_set_hidden(a->back, !w);
    lv_obj_set_height(a->top, w ? PSK_TOP_H_WIDE : PSK_TOP_H);
    lv_obj_set_height(a->tabs, w ? PSK_TOP_H_WIDE : PSK_TOP_H);
    for (i = 0; i < PSK_TAB_COUNT; i++) {
        /* Wide: a word and a rule along the row's foot, no box of its own
         * until it is pressed; tall: as mockup 01 has it. */
        lv_obj_set_height(a->tab[i], w ? PSK_TOP_H_WIDE : PSK_TOP_H);
        lv_obj_set_style_pad_bottom(a->tab[i], w ? 0 : 14, 0);
        lv_obj_set_style_pad_row(a->tab[i], w ? 30 : 6, 0);
        lv_obj_set_size(a->tab_rule[i], w ? LV_PCT(100) : 46, w ? 4 : 2);
        /* The button's role goes with its box: its ink is for its own fill
         * (Neon's is dark), and the word is then the screen's. */
        lv_obj_remove_style(a->tab[i], pos_style(POS_STYLE_BUTTON_SECONDARY), 0);
        if (!w) {
            pos_style_add(a->tab[i], POS_STYLE_BUTTON_SECONDARY, 0);
        }
    }
    top_words(a, w);
    {
        /* The sheets over the app: their cards stay where they were. Tall,
         * the frame starts higher by what the top row grew (layout()). */
        lv_obj_t *sheet[] = { a->sheet, a->fsheet, a->dsheet, a->cap.sheet, a->rf.sheet, a->xs.sheet };

        for (i = 0; i < (int)(sizeof(sheet) / sizeof(sheet[0])); i++) {
            lv_obj_set_style_pad_top(sheet[i], (w ? PSK_TAB_H : PSK_TOP_H) + 14, 0);
        }
    }
    psk_set_hidden(a->tab[PSK_TAB_INSPECT], true); /* PACKETS' second page (R4) */
    /* Wide: each tab as wide as its word (four now, PORT), so the state's
     * line keeps its room in the top row; tall: equal shares. PORT's tab
     * took 72 px of the row: the tabs' padding, the state's own left
     * padding and the buttons' (WIDE_PAD) give most of it back, every
     * target still at least POCKETUI_TOUCH_MIN wide (DS §59.14). */
    lv_obj_set_width(a->tabs, w ? LV_SIZE_CONTENT : LV_PCT(100));
    for (i = 0; i < PSK_TAB_COUNT; i++) {
        if (w) {
            lv_obj_set_flex_grow(a->tab[i], 0);
            lv_obj_set_width(a->tab[i], LV_SIZE_CONTENT);
            lv_obj_set_style_min_width(a->tab[i], PSK_TAB_W_WIDE, 0);
            lv_obj_set_style_pad_hor(a->tab[i], 8, 0);
        } else {
            lv_obj_set_style_min_width(a->tab[i], 0, 0);
            lv_obj_set_style_pad_hor(a->tab[i], 0, 0);
            grow(a->tab[i]);
        }
    }
    top_close_up(a, 0); /* a new shape: the state's line fits it again (top_fit_chip) */
    /* The state: beside the tabs on every tab (ADR-016 rule 13), or the
     * first line of LIVE under the shell's header, which states it there. */
    lv_obj_set_parent(a->status_row, w ? a->top : a->page[PSK_TAB_LIVE]);
    if (w) {
        lv_obj_move_to_index(a->status_row, 2);
        grow(a->status_row);
        lv_obj_set_style_margin_bottom(a->status_row, 0, 0);
        lv_obj_set_style_pad_left(a->status_row, 0, 0);
    } else {
        lv_obj_move_to_index(a->status_row, 0);
        lv_obj_set_flex_grow(a->status_row, 0);
        lv_obj_set_width(a->status_row, LV_PCT(100));
        lv_obj_set_style_margin_bottom(a->status_row, 4, 0);
        lv_obj_set_style_pad_left(a->status_row, 0, 0);
    }
    psk_set_hidden(a->elapsed, w);
    /* MARK (N1.0): a strip above the capture bar, or in the top row before
     * the capture's buttons, where it is a word and the marks a figure. */
    lv_obj_set_parent(a->mark_strip, w ? a->top : a->frame);
    lv_obj_move_to_index(a->mark_strip, -1);
    lv_obj_set_style_margin_top(a->mark_strip, w ? 0 : 12, 0);
    lv_obj_set_height(a->mark_strip, w ? PSK_TOP_H_WIDE : PSK_MARK_H);
    lv_obj_set_width(a->mark_strip, w ? LV_SIZE_CONTENT : LV_PCT(100));
    lv_obj_set_height(a->mark_btn, w ? PSK_TOP_H_WIDE : PSK_MARK_H);
    lv_obj_set_height(a->marks_btn, w ? PSK_TOP_H_WIDE : PSK_MARK_H);
    lv_obj_set_ext_click_area(a->mark_btn, PSK_TOP_SIDE);
    lv_obj_set_ext_click_area(a->marks_btn, PSK_TOP_SIDE);
    if (w) {
        lv_obj_set_width(a->mark_btn, LV_SIZE_CONTENT);
        lv_obj_set_style_min_width(a->mark_btn, 88, 0);
        lv_obj_set_style_pad_hor(a->mark_btn, WIDE_PAD, 0);
        lv_obj_set_width(a->marks_btn, LV_SIZE_CONTENT);
        lv_obj_set_style_min_width(a->marks_btn, 64, 0);
    } else {
        lv_obj_set_style_min_width(a->mark_btn, 0, 0);
        lv_obj_remove_local_style_prop(a->mark_btn, LV_STYLE_PAD_LEFT, 0);
        lv_obj_remove_local_style_prop(a->mark_btn, LV_STYLE_PAD_RIGHT, 0);
        lv_obj_set_width(a->mark_btn, LV_PCT(100));
        lv_obj_set_style_min_width(a->marks_btn, 0, 0);
    }
    /* The capture bar: at the foot, or the top row's right end. */
    lv_obj_set_parent(a->bar, w ? a->top : a->frame);
    lv_obj_move_to_index(a->bar, -1);
    lv_obj_set_style_margin_top(a->bar, w ? 0 : 12, 0);
    lv_obj_set_height(a->bar, w ? PSK_TOP_H_WIDE : PSK_BAR_H);
    lv_obj_set_width(a->bar, w ? LV_SIZE_CONTENT : LV_PCT(100));
    for (i = 0; i < 3; i++) {
        lv_obj_set_height(a->btn[i], w ? PSK_TOP_H_WIDE : PSK_BAR_H);
        lv_obj_set_ext_click_area(a->btn[i], PSK_TOP_SIDE);
        if (w) {
            lv_obj_set_flex_grow(a->btn[i], 0);
            lv_obj_set_width(a->btn[i], LV_SIZE_CONTENT);
            lv_obj_set_style_min_width(a->btn[i], WIDE_BTN_MIN, 0);
            lv_obj_set_style_pad_hor(a->btn[i], WIDE_PAD, 0);
        } else {
            lv_obj_set_style_min_width(a->btn[i], 0, 0);
            lv_obj_remove_local_style_prop(a->btn[i], LV_STYLE_PAD_LEFT, 0);
            lv_obj_remove_local_style_prop(a->btn[i], LV_STYLE_PAD_RIGHT, 0);
            grow(a->btn[i]);
        }
    }
    /* The pages: LIVE alone; the list with the inspector beside it. */
    lv_obj_set_style_pad_column(a->content, w ? 14 : 0, 0);
    if (w) {
        lv_obj_set_width(a->page[PSK_TAB_PACKETS], 1);
        lv_obj_set_flex_grow(a->page[PSK_TAB_PACKETS], 1);
        lv_obj_set_width(a->page[PSK_TAB_INSPECT], PSK_INSPECT_W);
        if (a->cur == PSK_TAB_INSPECT) {
            a->cur = PSK_TAB_PACKETS;
        }
    } else {
        lv_obj_set_flex_grow(a->page[PSK_TAB_PACKETS], 0);
        lv_obj_set_width(a->page[PSK_TAB_PACKETS], LV_PCT(100));
        lv_obj_set_width(a->page[PSK_TAB_INSPECT], LV_PCT(100));
    }
    two_columns(a->live, a->live_l, a->live_r, w, a->lw.big ? PSK_LIVE_BIG_LEFT_W : PSK_LIVE_LEFT_W);
    two_columns(a->setup, a->setup_l, a->setup_r, w, PSK_LIVE_LEFT_W);
    live_face(a, w);
    /* The findings: three to a row; wide, a row each, the count before the
     * word, and only those counted (paint_counters). The DNS and TCP
     * diagnosis one above the other, or side by side. */
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        lv_obj_t *c = a->sig_cell[i];
        lv_obj_t *left = lv_obj_get_child(c, 0);

        lv_obj_set_width(c, w ? LV_PCT(100) : LV_PCT(32));
        lv_obj_set_flex_flow(left, w ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, w ? LV_FLEX_ALIGN_CENTER : LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_column(left, w ? 16 : 0, 0);
        lv_obj_set_width(a->sig_val[i], LV_PCT(100)); /* wide: sig_column() */
        if (w) {
            grow(a->sig_word[i]);
        } else {
            lv_obj_set_flex_grow(a->sig_word[i], 0);
            lv_obj_set_width(a->sig_word[i], LV_PCT(100));
        }
        /* The count first, wide; the word first, tall. */
        lv_obj_move_to_index(a->sig_val[i], w ? 0 : 1);
        lv_obj_set_style_min_height(c, w ? POCKETUI_TOUCH_MIN : 68, 0);
        lv_obj_set_height(c, w ? POCKETUI_TOUCH_MIN : LV_SIZE_CONTENT);
        lv_obj_set_style_pad_ver(c, 8, 0);
        lv_obj_set_style_pad_hor(c, 12, 0);
    }
    for (i = 0; i < PSK_LIVE_DIAGS; i++) {
        lv_obj_set_width(a->diag_row[i], w && i < PSK_DIAG_KINDS ? LV_PCT(49) : LV_PCT(100));
    }
    psk_net_shape(a);
    psk_port_shape(a);
    psk_flows_shape(a);
    psk_evp_shape(a);
    psk_cap_shape(a);
    psk_tlp_shape(a);
    psk_recsheet_shape(a);
    /* Wide: LIVE's three panels and the top row fit the body's height. */
    lv_obj_set_style_pad_row(a->live_r, w ? 12 : PSK_PANEL_GAP, 0);
    lv_obj_set_style_pad_top(a->page[PSK_TAB_LIVE], w ? PSK_PAGE_TOP_WIDE : 14, 0);
    psk_list_shape(a);
    psk_paint_tabs(a);
    a->window_due = true;
    a->marks_due = true;
}

/* ---- painting ------------------------------------------------------------------------- */

/* The tall tab row's shares (DS §59.15): equal shares up to four tabs, as
 * §59.1's row; five (FLOW) share the row in proportion to their words, so
 * NETWORK and PACKETS keep their whole word at Large, where an equal fifth
 * of 528 px (99) is narrower than the word (104); every tab stays wider
 * than POCKETUI_TOUCH_MIN. AIR's three tabs are as they were. Wide: each
 * tab as wide as its word (psk_shape). Set only on a change. */
static void tabs_share(struct psk_app *a)
{
    unsigned n = 0;
    int i;

    if (a->wide) {
        return;
    }
    for (i = 0; i < PSK_TAB_COUNT; i++) {
        n += !lv_obj_has_flag(a->tab[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (i = 0; i < PSK_TAB_COUNT; i++) {
        uint8_t want = n >= 5 ? (uint8_t)strlen(tab_word[i]) : 1;

        if (lv_obj_get_style_flex_grow(a->tab[i], LV_PART_MAIN) != want) {
            lv_obj_set_flex_grow(a->tab[i], want);
        }
    }
}

void psk_paint_tabs(struct psk_app *a)
{
    int i;
    bool inspect = a->insp_seq != 0 && psk_capture_present(a); /* a packet has been opened */
    bool port = psk_port_offered(a);
    int lit;

    /* PORT is not offered for AIR (protocol 11): its tab goes, and a PORT
     * that showed gives way to LIVE. FLOWS likewise (protocol 12). */
    if (!port && (a->cur == PSK_TAB_PORT || a->cur == PSK_TAB_FLOWS)) {
        a->cur = PSK_TAB_LIVE;
    }
    psk_set_hidden(a->tab[PSK_TAB_PORT], !port);
    psk_set_hidden(a->tab[PSK_TAB_FLOWS], !psk_flows_offered(a));
    tabs_share(a);
    /* INSPECT is PACKETS' second page: PACKETS' tab is lit for both (R4). */
    lit = a->cur == PSK_TAB_INSPECT ? (int)PSK_TAB_PACKETS : (int)a->cur;

    for (i = 0; i < PSK_TAB_COUNT; i++) {
        bool active = i == lit;
        bool enabled = i != PSK_TAB_INSPECT || inspect;
        /* Wide: the inspector is beside the list, on PACKETS. */
        bool shown = a->wide && (i == PSK_TAB_PACKETS || i == PSK_TAB_INSPECT) ? lit == PSK_TAB_PACKETS
                                                                                : i == (int)a->cur;

        /* LIVE's other face, a mark's evidence, in LIVE's place. */
        if (i == PSK_TAB_LIVE && (a->ev_view || a->cap_view || a->tl.view)) {
            shown = false;
        }

        tone(a->tab_label[i], active ? POS_STYLE_ACCENT_TEXT : TONE_NONE);
        lv_obj_set_style_opa(a->tab_rule[i], active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        /* A disabled tab is dimmed, not recoloured: the label keeps its role
         * (a muted role would also change its font). */
        if (enabled) {
            lv_obj_add_flag(a->tab[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_opa(a->tab_label[i], LV_OPA_COVER, 0);
        } else {
            lv_obj_clear_flag(a->tab[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_opa(a->tab_label[i], LV_OPA_40, 0);
        }
        psk_set_hidden(a->page[i], !shown);
    }
    psk_port_place(a);
    psk_flows_place(a);
    psk_evp_place(a);
    psk_cap_place(a);
    psk_tlp_place(a);
}

void psk_mark_fit(struct psk_app *a)
{
    int32_t w;
    int32_t third;
    int32_t rest;

    if (a->wide || lv_obj_has_flag(a->mark_strip, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }
    if (lv_obj_has_flag(a->marks_btn, LV_OBJ_FLAG_HIDDEN)) {
        if (lv_obj_get_style_width(a->mark_btn, LV_PART_MAIN) != LV_PCT(100)) {
            lv_obj_set_width(a->mark_btn, LV_PCT(100));
        }
        return;
    }
    w = lv_obj_get_content_width(a->mark_strip);
    if (w <= 3 * PSK_GAP) {
        return; /* not laid out yet: at the next poll */
    }
    third = (w - 2 * PSK_GAP + 2) / 3;
    rest = w - PSK_GAP - third;
    if (lv_obj_get_style_width(a->mark_btn, LV_PART_MAIN) != rest) {
        lv_obj_set_width(a->mark_btn, rest);
    }
    if (lv_obj_get_style_width(a->marks_btn, LV_PART_MAIN) != third) {
        lv_obj_set_width(a->marks_btn, third);
    }
}

bool psk_mark_offered(const struct psk_app *a)
{
    enum ppc_state s = a->model->state;

    /* R5: a reopened capture is not running; its record's marks are listed */
    return psk_capture_present(a) && !psk_reopened(a) && !(a->wide && (s == PPC_STATE_STOPPED || s == PPC_STATE_SAVING));
}

/* MARK and the way to the marks (N1.0): on LIVE while a capture is on the
 * screen, whichever face LIVE shows. A capture that is being written takes
 * no mark. Wide, MARK leaves the top row once the capture has stopped or is
 * being saved (psk_mark_offered); the count stays while there are marks. */
static void paint_mark(struct psk_app *a, enum psk_view v)
{
    const struct psk_model *m = a->model;
    bool live = v == PSK_VIEW_LIVE && a->cur == PSK_TAB_LIVE && psk_capture_present(a);
    uint32_t held = psk_ev_held(m);
    bool mark = live && psk_mark_offered(a);
    bool on = mark || (live && held > 0);
    char b[24];

    if (on == lv_obj_has_flag(a->mark_strip, LV_OBJ_FLAG_HIDDEN)) {
        psk_set_hidden(a->mark_strip, !on);
        a->top_moved = true;
    }
    if (on && mark == lv_obj_has_flag(a->mark_btn, LV_OBJ_FLAG_HIDDEN)) {
        psk_set_hidden(a->mark_btn, !mark);
        a->top_moved = true;
    }
    if (on) {
        psk_text(lv_obj_get_child(a->mark_btn, 0), a->mark_wait ? "MARKING" : a->wide ? "MARK" : "MARK THIS MOMENT");
        psk_button_look(a->mark_btn, false, !a->mark_wait && m->state != PPC_STATE_SAVING);
        if ((held == 0) != lv_obj_has_flag(a->marks_btn, LV_OBJ_FLAG_HIDDEN)) {
            psk_set_hidden(a->marks_btn, held == 0);
            a->top_moved = true;
        }
        if (a->wide) {
            snprintf(b, sizeof(b), "%u", (unsigned)held);
        } else {
            snprintf(b, sizeof(b), "%u MARK%s", (unsigned)held, held == 1 ? "" : "S");
        }
        psk_text(a->marks_text, b);
        psk_mark_fit(a);
    }
}

void psk_paint_ifaces(struct psk_app *a)
{
    int i;

    for (i = 0; i < PSK_IFACES; i++) {
        struct psk_ifrow *r = &a->ifrow[i];
        const struct psk_iface *f = &a->ifs[i];
        char sub[96];
        bool usable = i < a->nifs && psk_iface_usable(f);

        psk_set_hidden(r->row, i >= a->nifs);
        if (i >= a->nifs) {
            continue;
        }
        psk_text(r->name, f->name);
        if (f->synthetic && f->air) {
            snprintf(sub, sizeof(sub), "SIMULATED NEIGHBOURHOOD · AIR");
            chip_set(r->chip, CHIP_ACTIVE, "AIR");
        } else if (f->synthetic) {
            snprintf(sub, sizeof(sub), "SIMULATED TRAFFIC · NO NETWORK");
            chip_set(r->chip, CHIP_ACTIVE, "READY");
        } else if (f->air && f->stale) {
            /* left listening by a tuner that was killed: START recovers it
             * (ADR-016 amendment 4, rule 27) */
            snprintf(sub, sizeof(sub), "USB WI-FI ADAPTER · LEFT LISTENING · START RESTORES IT");
            chip_set(r->chip, CHIP_WARN, "AIR");
        } else if (f->air) {
            /* A USB adapter verified for monitor mode (protocol 8): it listens
             * to every network around, not only this device's */
            snprintf(sub, sizeof(sub), "USB WI-FI ADAPTER · PASSIVE MONITOR");
            chip_set(r->chip, f->up ? CHIP_WARN : CHIP_ACTIVE, f->up ? "IN USE" : "AIR");
        } else if (f->wifi && f->carrier) {
            /* Managed mode: this device's own traffic and the network's
             * broadcast and multicast, as on a switch port (§2). */
            snprintf(sub, sizeof(sub), "WI-FI%s%s%s%s", f->ssid[0] ? " · " : "", f->ssid,
                     f->ipv4[0] ? " · " : "", f->ipv4);
            chip_set(r->chip, CHIP_ACTIVE, "CONNECTED");
        } else if (f->wifi) {
            /* rtl8189fs reports operstate down, not dormant, while it is
             * not associated, so "down" cannot be told from "off" here. */
            snprintf(sub, sizeof(sub), "WI-FI · NOT CONNECTED");
            chip_set(r->chip, f->up ? CHIP_WARN : CHIP_NA, f->up ? "NO LINK" : "DOWN");
        } else if (f->carrier) {
            snprintf(sub, sizeof(sub), "ETHERNET%s%s", f->ipv4[0] ? " · " : "", f->ipv4);
            chip_set(r->chip, CHIP_ACTIVE, "LINK UP");
        } else {
            snprintf(sub, sizeof(sub), "ETHERNET · %s", f->up ? "UP, NO CARRIER" : "DOWN");
            chip_set(r->chip, CHIP_WARN, "NO LINK");
        }
        psk_text(r->sub, sub);
        if (usable && i == a->sel) {
            pos_style_add(r->row, POS_STYLE_SELECTED, 0);
        } else {
            lv_obj_remove_style(r->row, pos_style(POS_STYLE_SELECTED), 0);
        }
        /* Every row takes a tap; only a usable one becomes the choice. */
        lv_obj_add_flag(r->row, LV_OBJ_FLAG_CLICKABLE);
    }
    psk_set_hidden(a->if_none, a->nifs > 0);
}

void psk_paint_options(struct psk_app *a)
{
    char lim[24];

    psk_text(a->opt_val[0], a->keep == PPC_KEEP_FULL ? "FULL" : "HEADERS");
    tone(a->opt_val[0], a->keep == PPC_KEEP_FULL ? POS_STYLE_STATUS_WARN_TEXT : TONE_NONE);
    if (a->rec.on && !psk_rec_air(a)) {
        snprintf(lim, sizeof(lim), "%s", psk_rec_dur_word(a->rec.dur)); /* RECORDER: the recording's duration */
    } else if (psk_limit_min[a->limit_idx]) {
        snprintf(lim, sizeof(lim), "%u MIN", (unsigned)psk_limit_min[a->limit_idx]);
    } else {
        snprintf(lim, sizeof(lim), "NO LIMIT");
    }
    psk_text(a->opt_val[1], lim);
    if (a->sel >= 0 && a->sel < a->nifs && a->ifs[a->sel].air) {
        /* AIR (protocol 8): no capture filter; the row is where the radio
         * listens (ADR-016 amendment 4, rule 28) */
        psk_text(a->opt_key[2], "Channels");
        psk_text(a->opt_val[2], psk_air_plan_label(a->air_plan));
        psk_text(a->priv_text, priv_air);
    } else {
        psk_text(a->opt_key[2], "Capture filter");
        psk_text(a->opt_val[2], psk_cfilter_label(a->cfilter));
        if (a->rec.on) {
            char priv[PSK_REC_TEXT];
            char both[PSK_REC_TEXT + 160];

            snprintf(both, sizeof(both), "%s%s", psk_rec_privacy(&a->rec, priv, sizeof(priv)),
                     a->stay ? " It goes on behind other apps and with the screen off, so what you do in them is in it. A "
                               "mark on every screen shows it and stops it."
                             : "");
            psk_text(a->priv_text, both);
        } else {
            char both[sizeof(priv_stay_full) + sizeof(priv_names) + sizeof(priv_stay)];

            snprintf(both, sizeof(both), "%s%s", !a->stay ? priv_ether : a->keep == PPC_KEEP_FULL ? priv_stay_full : priv_stay,
                     !a->names || !psk_names_can(a) ? "" : a->keep == PPC_KEEP_FULL ? priv_names_full : priv_names);
            psk_text(a->priv_text, both);
        }
    }
    psk_recrow_paint(a);
    {
        /* MIRROR where it is offered (a test kit's build, a wired interface;
         * ADR-016 amendment 12, rule 85). Elsewhere promiscuous mode is not
         * offered: its removal has not been verified on the hardware
         * (docs/apps/PACKETSHARK.md), and the row takes no tap. */
        bool can = psk_mirror_can(a);

        psk_text(a->opt_key[PSK_OPT_PORT], can ? "Port mode" : "Promiscuous mode");
        psk_text(a->opt_val[PSK_OPT_PORT], !can ? "OFF" : a->mirror ? "MIRROR" : "PORT VIEW");
        tone(a->opt_val[PSK_OPT_PORT], can && a->mirror ? POS_STYLE_STATUS_WARN_TEXT : TONE_NONE);
        psk_set_hidden(lv_obj_get_child(a->opt_row[PSK_OPT_PORT], 2), !can);
        if (can) {
            lv_obj_add_flag(a->opt_row[PSK_OPT_PORT], LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_clear_flag(a->opt_row[PSK_OPT_PORT], LV_OBJ_FLAG_CLICKABLE);
        }
    }
    psk_text(a->opt_val[PSK_OPT_STAY], a->stay && psk_stay_offered(a) ? "ON" : "OFF");
    tone(a->opt_val[PSK_OPT_STAY], a->stay && psk_stay_offered(a) ? POS_STYLE_ACCENT_TEXT : TONE_NONE);
    psk_text(a->opt_val[PSK_OPT_NAMES], a->names && psk_names_can(a) ? "ON" : "OFF");
    tone(a->opt_val[PSK_OPT_NAMES], a->names && psk_names_can(a) ? POS_STYLE_STATUS_WARN_TEXT : TONE_NONE);
}

static enum psk_view view_of(const struct psk_app *a)
{
    if (a->failed_view) {
        return PSK_VIEW_ERROR;
    }
    if (a->discarding || a->tl.src == PSK_TL_STORED) {
        return PSK_VIEW_SETUP; /* a recording's timeline alone is over setup, as CAPTURES is (RECORDER) */
    }
    if (a->model->running && a->model->had_capture && a->model->state != PPC_STATE_IDLE) {
        return PSK_VIEW_LIVE;
    }
    return PSK_VIEW_SETUP;
}

static const char *reason_word(enum ppc_reason r)
{
    switch (r) {
    case PPC_REASON_USER:
        return "BY YOU";
    case PPC_REASON_LIMIT:
        return "TIME LIMIT";
    case PPC_REASON_LINK:
        return "LINK LOST";
    case PPC_REASON_END:
        return "REPLAY ENDED";
    case PPC_REASON_ERROR:
        return "SOURCE FAILED";
    case PPC_REASON_RECEIVER:
        return "RECEIVER GONE";
    case PPC_REASON_STORAGE:
        return "STORAGE"; /* a recording's: its panel says which (RECORDER) */
    default:
        return "";
    }
}

static void upper(char *s)
{
    for (; *s; s++) {
        if (*s >= 'a' && *s <= 'z') {
            *s = (char)(*s - 'a' + 'A');
        }
    }
}

static void set_bar(struct psk_app *a, int n, const enum psk_action *acts, const char *const *words,
                    const bool *enabled, int primary)
{
    int i;

    for (i = 0; i < 3; i++) {
        enum psk_action act = i < n && words[i] ? acts[i] : PSK_ACT_NONE;
        lv_obj_t *word;

        /* Other buttons are other widths: in the wide shape the state's
         * line beside them is fitted again (psk_live_paint). */
        a->top_moved |= act != a->act[i];
        psk_set_hidden(a->btn[i], i >= n || !words[i]);
        if (i >= n || !words[i]) {
            a->act[i] = PSK_ACT_NONE;
            continue;
        }
        a->act[i] = acts[i];
        word = lv_obj_get_child(a->btn[i], 0);
        psk_text(word, words[i]);
        /* Wide: NEW CAPTURE on two lines, which the row's height has room
         * for; the state's line keeps why the capture ended. */
        if (a->wide && acts[i] == PSK_ACT_NEW) {
            lv_label_set_long_mode(word, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(word, pocketui_text_width(word, "CAPTURE") + 2);
            lv_obj_set_style_text_align(word, LV_TEXT_ALIGN_CENTER, 0);
        } else {
            lv_label_set_long_mode(word, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(word, LV_SIZE_CONTENT);
        }
        psk_button_look(a->btn[i], i == primary, enabled[i]);
    }
}

static void paint_bar(struct psk_app *a, enum psk_view v)
{
    const struct psk_model *m = a->model;

    if (v == PSK_VIEW_ERROR) {
        static const enum psk_action acts[] = { PSK_ACT_NEW };
        static const char *const words[] = { "NEW CAPTURE" };
        static const bool en[] = { true };

        set_bar(a, 1, acts, words, en, 0);
    } else if (psk_tlp_shown(a) && psk_reopened(a)) {
        /* RECORDER: a stored recording's timeline: OPEN THESE PACKETS is the
         * page's own primary; CLOSE leads back to CAPTURES */
        static const enum psk_action acts[] = { PSK_ACT_NEW, PSK_ACT_DISCARD };
        static const char *const words[] = { "NEW CAPTURE", "CLOSE" };
        static const bool en[] = { true, true };

        set_bar(a, 2, acts, words, en, -1);
    } else if (v == PSK_VIEW_SETUP) {
        static const enum psk_action acts[] = { PSK_ACT_START };
        const char *words[] = { a->starting ? "STARTING..." : psk_rec_start_word(&a->rec, psk_rec_air(a)) };
        bool en[] = { !a->starting && a->sel >= 0 };

        set_bar(a, 1, acts, words, en, 0);
    } else if (psk_reopened(a) && !(m->state == PPC_STATE_STOPPED)) {
        /* R5: the file is being read: only CLOSE */
        static const enum psk_action acts[] = { PSK_ACT_DISCARD };
        static const char *const words[] = { "CLOSE" };
        static const bool en[] = { true };

        set_bar(a, 1, acts, words, en, -1);
    } else {
        /* The first button is the tab's own: FILTER on LIVE and on a list
         * that follows, LIVE and the count of newer packets on a held list,
         * FILTER BY on INSPECT. The state's buttons follow it on every tab
         * (ADR-016 rule 13). At most one primary (DS §9): RESUME in HOLD. */
        bool saving = m->state == PPC_STATE_SAVING;
        bool stopped = m->state == PPC_STATE_STOPPED || saving;
        bool hold = m->state == PPC_STATE_HOLD;
        enum psk_action acts[3];
        const char *words[3];
        bool en[3] = { true, true, true };
        char live[32];
        int primary = hold ? 1 : -1;
        bool by = m->have_pkt && a->insp_field >= 0 && (uint32_t)a->insp_field < m->pkt.nfields &&
                  m->pkt.field[a->insp_field].filter[0];

        /* Wide: the inspector is beside the list, so a selected field
         * offers FILTER BY there too. */
        if (a->cur == PSK_TAB_INSPECT || (a->wide && a->cur == PSK_TAB_PACKETS && by)) {
            acts[0] = PSK_ACT_FILTER_BY;
            words[0] = "FILTER BY";
            en[0] = by;
            if (!hold && !stopped) {
                primary = 0;
            }
        } else if (a->cur == PSK_TAB_PACKETS && !stopped && !a->follow && a->sort != 2) {
            char n[24];
            uint32_t newer;
            uint32_t shown = 0;
            int i;

            for (i = 0; i < a->vis && i < PSK_LIST_ROWS; i++) {
                shown += a->lrow[i].seq != 0;
            }
            if (a->sort == 1) {
                newer = a->top_rank;
            } else {
                newer = m->c.match > a->top_rank + shown ? m->c.match - a->top_rank - shown : 0;
            }
            snprintf(live, sizeof(live), "LIVE %s %s", a->sort == 1 ? "\xe2\x86\x91" : "\xe2\x86\x93",
                     psk_fmt_count(newer, n, sizeof(n)));
            acts[0] = PSK_ACT_LIVE;
            words[0] = live;
            if (!hold) {
                primary = 0;
            }
        } else if (a->cur == PSK_TAB_PACKETS && psk_export_offered(a)) {
            /* EVIDENCE OUT: a stopped or reopened list's own step, EXPORT…
             * the packets shown (FILTER stays in the list's own row) */
            acts[0] = PSK_ACT_EXPORT;
            words[0] = psk_xo_entry_button(PSK_XO_PACKETS);
        } else if (a->cur == PSK_TAB_LIVE && stopped && psk_reopened(a)) {
            /* R5: saved already, and never written: FILTER, as on a list */
            acts[0] = PSK_ACT_FILTER;
            words[0] = "FILTER";
        } else if (a->cur == PSK_TAB_LIVE && stopped && psk_rec_session(a) && !a->tl.view) {
            /* RECORDER: it is on the card already; the step forward is its
             * timeline (SAVE would write only what memory still holds) */
            acts[0] = PSK_ACT_TIMELINE;
            words[0] = psk_rec_word(PSK_REC_W_TIMELINE);
        } else if (a->cur == PSK_TAB_LIVE && stopped && !psk_rec_session(a)) {
            /* SAVE is the step forward of a stopped capture (M8): primary
             * until it has been saved. */
            acts[0] = PSK_ACT_SAVE;
            words[0] = saving ? "SAVING" : m->save == PSK_SAVE_DONE ? "SAVED" : "SAVE";
            en[0] = !saving && m->save != PSK_SAVE_DONE;
        } else {
            acts[0] = PSK_ACT_FILTER;
            words[0] = "FILTER";
        }
        if (stopped) {
            acts[1] = PSK_ACT_NEW;
            words[1] = "NEW CAPTURE";
            acts[2] = PSK_ACT_DISCARD;
            words[2] = psk_reopened(a) || psk_rec_session(a) ? "CLOSE" : "DISCARD"; /* R5: the file stays; a recording too */
            /* The file is being written: nothing ends the helper from here. */
            en[1] = !saving;
            en[2] = !saving;
            primary = (acts[0] == PSK_ACT_FILTER_BY || acts[0] == PSK_ACT_SAVE || acts[0] == PSK_ACT_TIMELINE) && en[0] ? 0 : -1;
        } else {
            acts[1] = hold ? PSK_ACT_RESUME : PSK_ACT_HOLD;
            words[1] = hold ? "RESUME" : "HOLD";
            acts[2] = PSK_ACT_STOP;
            words[2] = "STOP";
        }
        if (a->wide && acts[0] == PSK_ACT_FILTER && a->cur != PSK_TAB_PACKETS) {
            /* Wide: FILTER is PACKETS' own; elsewhere it would take the
             * room of the tabs and of MARK (DS §59.18). */
            words[0] = NULL;
        }
        set_bar(a, 3, acts, words, en, primary);
    }
}

static void paint_hint(struct psk_app *a, enum psk_view v)
{
    char h[48];
    char iface[PPC_IFACE_MAX + 8];

    /* MIRROR: named in the top row of every page (amendment 12) */
    snprintf(iface, sizeof(iface), "%s%s", a->model->mirror ? "MIRROR " : "", a->model->iface);
    upper(iface);
    if (v == PSK_VIEW_ERROR) {
        snprintf(h, sizeof(h), "CAPTURE ENDED");
    } else if (v == PSK_VIEW_SETUP) {
        snprintf(h, sizeof(h), "%s", psk_mirror_offered ? "MIRROR TEST BUILD" : a->simulated ? "SIMULATED" : "NOT CAPTURING");
    } else if (a->tl.src == PSK_TL_WINDOW) {
        psk_rec_window_hint(a->model, h, sizeof(h)); /* RECORDER: which minutes of a recording */
    } else if (psk_rec_session(a) && psk_rec_hint(a->model, iface, h, sizeof(h))[0]) {
        /* RECORDER: it says so on every tab (rule 13) */
    } else if (psk_reopened(a)) {
        /* R5: what is on the screen is a file, not a capture running */
        snprintf(h, sizeof(h), "%s", a->model->reopened ? (a->model->mirror ? "REOPENED · MIRROR CAPTURE" : "REOPENED · SAVED CAPTURE") : "REOPENING · SAVED CAPTURE");
    } else {
        switch (a->model->state) {
        case PPC_STATE_HOLD:
            snprintf(h, sizeof(h), "%s · %s", a->model->live == PPC_LIVE_ON ? "SENDING HELD" : "HOLD", iface);
            break;
        case PPC_STATE_STOPPED:
            snprintf(h, sizeof(h), "STOPPED · %s", iface);
            break;
        case PPC_STATE_SAVING:
            snprintf(h, sizeof(h), "SAVING · %s", iface);
            break;
        default:
            snprintf(h, sizeof(h), "%s · %s", a->model->live == PPC_LIVE_ON ? "SENDING" : "CAPTURING", iface);
            break;
        }
    }
    if (a->reading) {
        /* ADR-016 rule 20: beside the capture state, on every screen. */
        size_t at = strlen(h);

        snprintf(h + at, sizeof(h) - at, " · COMPANION");
    }
    if (strcmp(h, a->hint) != 0) {
        snprintf(a->hint, sizeof(a->hint), "%s", h);
        pocketos_shell_set_status_hint(a->hint);
    }
}

static void paint_status(struct psk_app *a, enum psk_view v, bool fresh)
{
    const struct psk_model *m = a->model;
    char text[160];
    char iface[PPC_IFACE_MAX + 8];
    char el[24];
    bool warn = false;

    snprintf(iface, sizeof(iface), "%s%s", m->mirror ? "MIRROR " : "", m->iface);
    upper(iface);
    if (psk_reopened(a)) {
        /* R5: a file, not an interface (the helper calls its source "saved") */
        snprintf(iface, sizeof(iface), a->tl.src == PSK_TL_WINDOW ? "RECORDED" : "REOPENED");
    }
    psk_fmt_elapsed(m->have_rwin ? m->rw.to_ms - m->rw.from_ms : m->c.elapsed_ms, el, sizeof(el));
    if (v == PSK_VIEW_ERROR) {
        chip_set(a->chip, CHIP_ERROR, "STOPPED");
        snprintf(text, sizeof(text), "%s", iface);
        psk_text(a->elapsed, el);
    } else if (v == PSK_VIEW_SETUP) {
        bool any = a->sel >= 0;

        chip_set(a->chip, any ? CHIP_OFF : CHIP_WARN, any ? "READY" : "NO LINK");
        if (any) {
            snprintf(text, sizeof(text), "NOTHING IS CAPTURED UNTIL YOU START");
        } else if (a->nifs > 0) {
            const char *eth = NULL;
            bool wifi = false;
            int i;

            for (i = 0; i < a->nifs; i++) {
                wifi |= a->ifs[i].wifi;
                if (!a->ifs[i].wifi && !eth) {
                    eth = a->ifs[i].name;
                }
            }
            if (eth && wifi) {
                snprintf(text, sizeof(text), "CONNECT %s OR JOIN WI-FI", eth);
            } else if (eth) {
                snprintf(text, sizeof(text), "CONNECT A CABLE TO %s", eth);
            } else {
                snprintf(text, sizeof(text), "JOIN A WI-FI NETWORK");
            }
            upper(text);
        } else {
            snprintf(text, sizeof(text), "NO INTERFACE TO CAPTURE ON");
        }
        psk_text(a->elapsed, "");
    } else {
        char sz[64];
        char miss[24];

        /* what this capture was started with; of a live one, what a slow
         * receiver has missed (amendment 13, rule 95) */
        snprintf(sz, sizeof(sz), "%s", a->run_full ? "FULL" : "HEADERS");
        if (m->live != PPC_LIVE_NONE) {
            snprintf(sz, sizeof(sz), "%s · %s NOT SENT", a->run_full ? "FULL" : "HEADERS",
                     psk_fmt_count(m->live_unsent, miss, sizeof(miss)));
        }

        switch (m->state) {
        case PPC_STATE_HOLD:
            chip_set(a->chip, CHIP_OFF, "HOLD");
            break;
        case PPC_STATE_STOPPED:
            chip_set(a->chip, CHIP_OFF, a->tl.src == PSK_TL_WINDOW ? psk_rec_word(PSK_REC_W_RECORDED) : "STOPPED");
            break;
        case PPC_STATE_SAVING:
            chip_set(a->chip, CHIP_OFF, "SAVING");
            break;
        default:
            /* RECORDER: a capture that records says so on every tab (rule 13) */
            /* MIRROR: the chip says it, where a narrow line may not (amendment 12) */
            chip_set(a->chip, CHIP_ACTIVE, m->mirror && a->tl.src != PSK_TL_WINDOW
                                               ? (psk_model_recording(m) ? "MIRROR REC" : "MIRROR")
                                           : psk_model_recording(m)       ? psk_rec_word(PSK_REC_W_CHIP)
                                           : a->tl.src == PSK_TL_WINDOW ? psk_rec_word(PSK_REC_W_READING)
                                           : m->live == PPC_LIVE_ON     ? "SENDING"
                                                                        : "CAPTURING");
            break;
        }
        top_fit_chip(a, fresh);
        if (a->wide) {
            /* One line of the session beside the chip (mockup 08): the
             * elapsed time and the counts the tall shape shows on LIVE.
             * Where the line has no room for all of it, the drops stay
             * when there are any and the packet count when there are none. */
            char n[32];
            char d[32];
            int32_t room = lv_obj_get_width(a->status_text);
            uint64_t drops = m->c.kdrop + m->c.ifdrop;

            if (room <= 0) {
                /* Not laid out yet, or no room at all (five tabs, FLOW,
                 * beside MARK and its count at Large): measured once laid
                 * out, and an empty line rather than dots below. */
                lv_obj_update_layout(a->top);
                room = lv_obj_get_width(a->status_text);
                room = room > 0 ? room : 1;
            }

            bool ended = m->state == PPC_STATE_STOPPED || m->state == PPC_STATE_SAVING;
            char head[64];

            if (room > 0 && a->reading) {
                /* The companion's mark is written before the line (below,
                 * rule 20): the line is fitted to what is left beside it,
                 * so neither is cut. */
                room -= pocketui_text_width(a->status_text, "COMPANION \xc2\xb7 ");
                if (room < 1) {
                    room = 1;
                }
            }

            /* A stopped capture says why first, as the tall shape does; a
             * stretch of a recording which minutes it is (RECORDER). */
            if (a->tl.src == PSK_TL_WINDOW) {
                ended = false;
                psk_rec_window_minutes(m, head, sizeof(head));
            } else if (ended) {
                snprintf(head, sizeof(head), "%s · %s · %s", iface, reason_word(m->reason), el);
            } else {
                snprintf(head, sizeof(head), "%s · %s", iface, el);
            }
            psk_fmt_count(m->c.seen, n, sizeof(n));
            psk_fmt_count(drops, d, sizeof(d));
            snprintf(text, sizeof(text), "%s · %s PKT · %s DROPPED", head, n, d);
            if (room > 0 && pocketui_text_width(a->status_text, text) > room) {
                if (drops) {
                    snprintf(text, sizeof(text), "%s · %s DROPPED", head, d);
                } else {
                    snprintf(text, sizeof(text), "%s · %s PKT", head, n);
                }
            }
            if (room > 0 && pocketui_text_width(a->status_text, text) > room) {
                snprintf(text, sizeof(text), "%s", head);
            }
            /* With MARK in the row (N1.0) there is less of it. A line cut by
             * dots loses its end, which is what matters most, so the line
             * is shortened from what matters least instead: a stopped
             * capture keeps where and why, then why alone; a running one
             * keeps how long it has run. */
            if (room > 0 && pocketui_text_width(a->status_text, text) > room) {
                if (a->tl.src == PSK_TL_WINDOW) {
                    text[0] = '\0'; /* the chip says RECORDED; LIVE's banner the minutes */
                } else if (ended) {
                    snprintf(text, sizeof(text), "%s \xc2\xb7 %s", iface, reason_word(m->reason));
                } else {
                    snprintf(text, sizeof(text), "%s", el);
                }
            }
            if (ended && room > 0 && pocketui_text_width(a->status_text, text) > room) {
                snprintf(text, sizeof(text), "%s", reason_word(m->reason));
            }
            /* Nothing of it fits (the row at Large, beside MARK and its
             * count, since PORT's tab): the line is left out rather than
             * cut to dots; the chip still states the capture (rule 13). */
            if (room > 0 && pocketui_text_width(a->status_text, text) > room) {
                text[0] = '\0';
            }
        } else if (a->tl.src == PSK_TL_WINDOW) {
            psk_rec_window_minutes(m, text, sizeof(text));
        } else if (m->state == PPC_STATE_STOPPED || m->state == PPC_STATE_SAVING) {
            snprintf(text, sizeof(text), "%s · %s", iface, reason_word(m->reason));
        } else if (m->speed) {
            snprintf(text, sizeof(text), "%s · %u MBIT/S · %s", iface, (unsigned)m->speed, sz);
        } else if (m->air) {
            /* AIR: the adapter as a monitor radio, on its plan (protocol 8) */
            snprintf(text, sizeof(text), "%s · AIR · %s", iface, sz);
        } else if (strncmp(m->iface, "wlan", 4) == 0) {
            /* A Wi-Fi interface reports no speed (sysfs answers EINVAL). */
            snprintf(text, sizeof(text), "%s · WI-FI · %s", iface, sz);
        } else {
            snprintf(text, sizeof(text), "%s · %s", iface, sz);
        }
        psk_text(a->elapsed, el);
    }
    if (a->wide && v != PSK_VIEW_LIVE) {
        top_fit_chip(a, fresh);
    }
    if (a->wide && v != PSK_VIEW_LIVE && text[0]) {
        /* Setup's and the error panel's line in the wide top row: whole, or
         * left out where five tabs (FLOW) leave it no room at a larger text
         * size; never cut to dots (the chip says READY or STOPPED). */
        int32_t room = lv_obj_get_width(a->status_text);

        if (room <= 0) {
            lv_obj_update_layout(a->top);
            room = lv_obj_get_width(a->status_text);
        }
        if (pocketui_text_width(a->status_text, text) > (room > 0 ? room : 1)) {
            text[0] = '\0';
        }
    }
    if (a->wide && a->reading) {
        /* The wide shape has no shell header: its own top row says it
         * (rule 20), first, where a line too long for the row is not cut. */
        static const char mark[] = "COMPANION · ";
        size_t n = strlen(text);

        if (n == 0) {
            snprintf(text, sizeof(text), "COMPANION"); /* the mark alone, where the line had no room */
        } else if (n + sizeof(mark) <= sizeof(text)) {
            memmove(text + sizeof(mark) - 1, text, n + 1);
            memcpy(text, mark, sizeof(mark) - 1);
        }
    }
    psk_text(a->status_text, text);
    {
        /* Wide: the line beside the chip is one line (a dots-mode label
         * with an automatic height wraps, DS §46.5). */
        int32_t want = a->wide ? pocketui_role_line_height(POS_STYLE_CAPTION) : LV_SIZE_CONTENT;

        if (lv_obj_get_style_height(a->status_text, LV_PART_MAIN) != want) {
            lv_obj_set_height(a->status_text, want);
        }
    }

    /* The banner: one sentence, what most needs saying. */
    text[0] = '\0';
    if (v == PSK_VIEW_SETUP && a->notice[0]) {
        snprintf(text, sizeof(text), "! %s", a->notice);
    } else if (v == PSK_VIEW_SETUP && psk_promisc_said()[0]) {
        snprintf(text, sizeof(text), "! %s", psk_promisc_said()); /* rule 87 */
        warn = true;
    } else if (v == PSK_VIEW_LIVE && a->tl.src == PSK_TL_WINDOW) {
        /* RECORDER: which recording, which minutes, and what of them is not here */
        psk_rec_window_banner(m, (int64_t)time(NULL), a->tl.open_seq != 0, &warn, text, sizeof(text));
    } else if (v == PSK_VIEW_LIVE && psk_reopened(a)) {
        /* R5: which file, and - in the warning tone - when it holds more
         * than headers: FULL, or not known without its record */
        if (!m->reopened) {
            snprintf(text, sizeof(text), "READING %s", a->reopen_name);
        } else if (m->ro.keep == PPC_KEEP_FULL) {
            snprintf(text, sizeof(text), "! REOPENED FULL CAPTURE: PAYLOAD%s, AS SAVED · %s",
                     m->air ? " AND NETWORK NAMES" : "", m->ro.name);
            warn = true;
        } else if (m->ro.keep == PPC_REOPEN_KEEP_UNKNOWN) {
            snprintf(text, sizeof(text), "! REOPENED WITHOUT ITS RECORD: IT MAY HOLD PAYLOAD · %s", m->ro.name);
            warn = true;
        } else {
            snprintf(text, sizeof(text), "REOPENED · HEADERS ONLY · %s", m->ro.name);
        }
    } else if (v == PSK_VIEW_LIVE && m->c.kdrop + m->c.ifdrop > 0) {
        char n[32];

        snprintf(text, sizeof(text), "! %s PACKETS DROPPED BY THE KERNEL · CAPTURE INCOMPLETE",
                 psk_fmt_count(m->c.kdrop + m->c.ifdrop, n, sizeof(n)));
        warn = true;
    } else if (v == PSK_VIEW_LIVE && m->shed) {
        snprintf(text, sizeof(text), "! TOO FAST TO STORE · COUNTING ONLY");
        warn = true;
    } else if (v == PSK_VIEW_LIVE && m->state == PPC_STATE_HOLD) {
        char n[32];

        snprintf(text, sizeof(text), "HOLD: %s PACKETS PASSED AND WERE COUNTED, NOT KEPT",
                 psk_fmt_count(m->c.held, n, sizeof(n)));
    } else if (v == PSK_VIEW_LIVE && (m->state == PPC_STATE_SAVING || m->save == PSK_SAVE_RUNNING)) {
        char n[32];
        char t[32];

        snprintf(text, sizeof(text), "SAVING · %s OF %s PACKETS", psk_fmt_count(m->save_packets, n, sizeof(n)),
                 psk_fmt_count(m->save_total, t, sizeof(t)));
    } else if (v == PSK_VIEW_LIVE && m->save == PSK_SAVE_DONE) {
        char n[32];
        char t[32];

        /* The file's name as it is in the folder: lower case, as written. */
        snprintf(text, sizeof(text), "SAVED · %s PACKETS · %s · %s", psk_fmt_count(m->save_packets, n, sizeof(n)),
                 psk_fmt_bytes(m->save_bytes, t, sizeof(t)), m->save_name);
    } else if (v == PSK_VIEW_LIVE && m->save == PSK_SAVE_FAILED) {
        snprintf(text, sizeof(text), "! NOT SAVED · %s", psk_save_fail_text(m->save_fail));
        warn = true;
    }
    if (v == PSK_VIEW_LIVE && a->tl.src == PSK_TL_WINDOW) {
        psk_set_hidden(a->banner, false);
        psk_fit_words(a->banner_label, text); /* RECORDER: its times are never broken at a colon */
    } else {
        psk_text(a->banner_label, text);
    }
    tone(a->banner_label, warn ? POS_STYLE_STATUS_WARN_TEXT : TONE_NONE);
    psk_set_hidden(a->banner, text[0] == '\0');
}

/* The wide face's own figures (DS §59.18). */
static void paint_wide(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    const struct ppc_counters *c = &m->c;
    uint64_t drops = c->kdrop + c->ifdrop;
    int64_t now = psk_now();
    char b[64];
    char n[24];
    char t[24];
    unsigned quiet = 0;
    unsigned i;

    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        /* Counted again after a quiet spell: its row flashes once. A count
         * that climbs every second does not blink every second. */
        if (c->sig[i] > a->lw.sig_was[i]) {
            if (a->wide && now - a->lw.sig_rise_ms[i] >= PSK_LW_QUIET_MS && m->state == PPC_STATE_CAPTURING) {
                lv_obj_add_state(a->sig_cell[i], LV_STATE_USER_1);
                a->lw.sig_off_ms[i] = now + PSK_LW_FLASH_MS;
            }
            a->lw.sig_rise_ms[i] = now;
        }
        a->lw.sig_was[i] = c->sig[i];
        quiet += c->sig[i] == 0;
    }
    if (!a->wide) {
        return;
    }
    snprintf(b, sizeof(b), "%s PKT \xc2\xb7 %s", psk_fmt_count(c->seen, n, sizeof(n)), psk_fmt_bytes(c->bytes, t, sizeof(t)));
    psk_text(a->lw.totals, b);
    snprintf(b, sizeof(b), "BUFFER %u%%", (unsigned)((c->fill_permille + 5u) / 10u));
    psk_text(a->lw.buf_text, b);
    if (a->lw.fill != c->fill_permille) {
        a->lw.fill = (uint16_t)c->fill_permille;
        lv_obj_invalidate(a->lw.buf_bar);
    }
    snprintf(b, sizeof(b), "%s DROPPED", psk_fmt_count(drops, n, sizeof(n)));
    psk_text(a->lw.buf_drop, b);
    tone(a->lw.buf_drop, drops ? POS_STYLE_STATUS_WARN_TEXT : POS_STYLE_STATUS_OK_TEXT);
    /* The findings counted have a row each; the others are one figure. */
    psk_set_hidden(a->lw.look, m->air);
    psk_text(a->lw.look_text, quiet < PPC_SIGNAL_COUNT ? "NEEDS A LOOK" : "SIGNALS");
    snprintf(b, sizeof(b), "%u SIGNAL%s AT 0", quiet, quiet == 1 ? "" : "S");
    psk_text(a->lw.look_quiet, quiet ? b : "");
}

/* The strip's classes: the largest named, as many as have room, the rest
 * behind `+N`. Under a finger nothing changes place. */
static void paint_strip(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    unsigned order[PPC_CLASS_COUNT];
    bool moved = false;
    int32_t room = lv_obj_get_content_width(a->lw.strip);
    int32_t need = POCKETUI_TOUCH_MIN; /* +N */
    unsigned present = 0;
    unsigned named = 0;
    unsigned i;
    unsigned k;
    char b[32];

    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        uint16_t s = (uint16_t)psk_model_class_share_permille(m, i);

        moved |= s != a->lw.share[i];
        a->lw.share[i] = s;
        if (s == 0) {
            continue;
        }
        for (k = present++; k > 0 && a->lw.share[order[k - 1]] < s; k--) {
            order[k] = order[k - 1];
        }
        order[k] = i;
    }
    if (moved) {
        lv_obj_invalidate(a->lw.strip);
    }
    for (i = 0; i < PSK_LW_CLASSES; i++) {
        if (lv_obj_has_state(a->lw.cls[i], LV_STATE_PRESSED)) {
            return;
        }
    }
    for (i = 0; i < PSK_LW_CLASSES; i++) {
        int want = -1;

        if (i == named && i < present) {
            int32_t w;

            snprintf(b, sizeof(b), "%s %u%%", psk_class_word(order[i]), (unsigned)((a->lw.share[order[i]] + 5u) / 10u));
            w = LV_MAX(pocketui_text_width(a->lw.cls_text[i], b), POCKETUI_TOUCH_MIN) + PSK_GAP;
            if (room <= 0 || need + w <= room) {
                need += w;
                want = (int)order[i];
                named++;
            }
        }
        if (want != a->lw.cls_of[i]) {
            unsigned h;

            for (h = 0; h < POS_IDENTITY_COUNT; h++) {
                lv_obj_remove_style(a->lw.cls_text[i], pos_style_identity(h), 0);
            }
            if (want >= 0 && psk_class_hue((unsigned)want) >= 0) {
                lv_obj_add_style(a->lw.cls_text[i], pos_style_identity((unsigned)psk_class_hue((unsigned)want)), 0);
            }
            a->lw.cls_of[i] = (int8_t)want;
        }
        psk_set_hidden(a->lw.cls[i], want < 0);
        if (want >= 0) {
            psk_text(a->lw.cls_text[i], b);
        }
    }
    psk_set_hidden(a->lw.more, present <= named);
    if (present > named) {
        snprintf(b, sizeof(b), "+%u \xe2\x80\xba", present - named);
        psk_text(a->lw.more_text, b);
    }
}

void psk_live_tick(struct psk_app *a)
{
    int i;

    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        if (a->lw.sig_off_ms[i] && psk_now() >= a->lw.sig_off_ms[i]) {
            a->lw.sig_off_ms[i] = 0;
            lv_obj_remove_state(a->sig_cell[i], LV_STATE_USER_1);
        }
    }
}

static void paint_counters(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    const struct ppc_counters *c = &m->c;
    char b[48];
    unsigned i;

    psk_text(a->rate, psk_fmt_count(c->pps, b, sizeof(b)));
    psk_text(a->throughput, psk_fmt_bits(c->bps, b, sizeof(b)));
    psk_text(a->cell[0], psk_fmt_count(c->seen, b, sizeof(b)));
    psk_text(a->cell[1], psk_fmt_bytes(c->bytes, b, sizeof(b)));
    psk_text(a->cell[2], psk_fmt_count(c->kdrop + c->ifdrop, b, sizeof(b)));
    tone(a->cell[2], c->kdrop + c->ifdrop ? POS_STYLE_STATUS_WARN_TEXT : POS_STYLE_STATUS_OK_TEXT);
    snprintf(b, sizeof(b), "%u%%", (unsigned)((c->fill_permille + 5u) / 10u));
    psk_text(a->cell[3], b);
    /* The findings (M7): a count above zero in status_warn (DS §59.2). */
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        psk_text(a->sig_val[i], psk_fmt_count(c->sig[i], b, sizeof(b)));
        tone(a->sig_val[i], c->sig[i] ? POS_STYLE_STATUS_WARN_TEXT : TONE_NONE);
    }
    /* The DNS and TCP diagnosis (M11.1): its line, and a word for how it
     * reads - OK in status_ok, NOTE plain, ! CHECK in status_warn. */
    /* AIR (protocol 8): the Ethernet findings and the DNS and TCP lines
     * have nothing to read; the network's line becomes NEARBY's */
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        psk_set_hidden(a->sig_cell[i], m->air || (a->wide && c->sig[i] == 0));
    }
    /* PORT's line (protocol 11): from the identity and the totals, no list.
     * AIR has no PORT. */
    {
        bool port = !m->air && psk_port_offered(a);
        int32_t lh = pocketui_role_line_height(POS_STYLE_CAPTION);

        psk_set_hidden(a->port_row, !port);
        if (port) {
            char t[96];
            const char *word = "";
            unsigned sev = psk_port_live(m, (unsigned)a->cfilter, t, sizeof(t), &word);

            psk_text(a->port_text, t);
            psk_text(a->port_sev, word);
            psk_set_hidden(a->port_sev, !word[0]);
            tone(a->port_sev, sev == PSK_SEV_WARN ? POS_STYLE_STATUS_WARN_TEXT
                              : sev == PSK_SEV_OK ? POS_STYLE_STATUS_OK_TEXT
                                                  : TONE_NONE);
            if (lv_obj_get_style_height(a->port_text, LV_PART_MAIN) != lh) {
                lv_obj_set_height(a->port_text, lh); /* a new text size: one line of it */
            }
        }
    }
    /* FLOWS' line (protocol 12): from the totals, no list. AIR has none. */
    {
        bool flows = !m->air && psk_flows_offered(a);
        int32_t lh = pocketui_role_line_height(POS_STYLE_CAPTION);

        psk_set_hidden(a->flow_row, !flows);
        if (flows) {
            char t[96];

            psk_text(a->flow_text, psk_flow_live(m, t, sizeof(t)));
            if (lv_obj_get_style_height(a->flow_text, LV_PART_MAIN) != lh) {
                lv_obj_set_height(a->flow_text, lh);
            }
        }
    }
    for (i = 0; i < PSK_LIVE_DIAGS; i++) {
        char t[96];
        unsigned sev;

        if (i < PSK_DIAG_KINDS) {
            psk_set_hidden(a->diag_row[i], m->air);
        } else {
            psk_text(a->diag_word[i], m->air ? "NEARBY" : "NETWORK");
        }
        sev = m->air && i >= PSK_DIAG_KINDS
                  ? psk_air_summary(m, t, sizeof(t))
                  : psk_diag_summary(m, i < PSK_DIAG_KINDS ? i : (unsigned)PSK_DIAG_NET, t, sizeof(t));

        psk_text(a->diag_text[i], t);
        psk_text(a->diag_sev[i], psk_sev_word(sev)); /* NOT SEEN is neutral, never OK (M10) */
        tone(a->diag_sev[i], sev == PSK_SEV_WARN ? POS_STYLE_STATUS_WARN_TEXT
                             : sev == PSK_SEV_OK ? POS_STYLE_STATUS_OK_TEXT
                                                 : TONE_NONE);
    }
    paint_wide(a);
    sig_column(a);
    /* Wide: LEAVE's sheet says it where it matters; a recording's own words
     * and a stopped capture's stay. */
    psk_set_hidden(a->later, a->wide && !psk_rec_session(a) &&
                                 (m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD));
    psk_set_hidden(a->stay_row, !psk_stay_offered(a) || (m->state != PPC_STATE_CAPTURING && m->state != PPC_STATE_HOLD));
    psk_text(a->stay_val, a->stay ? "ON" : "OFF");
    /* LIVE TO WIRESHARK (rule 95): what went, and what a slow receiver missed */
    psk_set_hidden(a->send_row, m->live == PPC_LIVE_NONE);
    if (m->live != PPC_LIVE_NONE) {
        char s[32];
        char u[32];
        char t[96];

        snprintf(t, sizeof(t), "%s SENT · %s NOT SENT", psk_fmt_count(m->live_sent, s, sizeof(s)),
                 psk_fmt_count(m->live_unsent, u, sizeof(u)));
        psk_text(a->send_val, t);
        tone(a->send_val, m->live_unsent ? POS_STYLE_STATUS_WARN_TEXT : TONE_NONE);
    }
    tone(a->stay_val, a->stay ? POS_STYLE_ACCENT_TEXT : TONE_NONE);
    psk_text(a->later, psk_stays(a)          ? "Leaving PacketShark keeps this in hand. A mark on every screen shows it, with STOP."
                       : psk_rec_session(a) ? psk_rec_later(m)
                       : m->save == PSK_SAVE_DONE
                           ? "This capture is saved. Leaving PacketShark removes it from memory; the file stays."
                           : "Leaving PacketShark discards the capture unless it is saved first: STOP, then SAVE.");
}

/* The graph, the readout and the protocol distribution (M4). */
static void paint_traffic(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    struct psk_graph_window w;
    struct proto_paint *pp = lv_obj_get_user_data(a->proto_paint);
    char b[64];
    unsigned c;

    /* The class words follow the capture's legend: Ethernet's, or AIR's
     * from the medium line on (protocol 8). Set where they differ only. */
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        psk_text(a->proto_word[c], psk_class_word(c));
    }
    psk_model_graph(m, &w);
    psk_graph_set(a->graph, &w);
    psk_graph_live(a->graph, m->state == PPC_STATE_CAPTURING);
    if (a->wide) {
        paint_strip(a);
    }
    psk_text(a->readout, psk_model_readout(m, psk_graph_selected(a->graph), b, sizeof(b)));
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        uint32_t share = psk_model_class_share_permille(m, c);
        char n[24];

        snprintf(b, sizeof(b), "%s/s", psk_fmt_count(psk_model_class_rate(m, c), n, sizeof(n)));
        psk_text(a->proto_rate[c], b);
        snprintf(b, sizeof(b), "%u.%u%%", (unsigned)(share / 10u), (unsigned)(share % 10u));
        psk_text(a->proto_share[c], b);
        if (pp && pp->share[c] != share) {
            pp->share[c] = (uint16_t)share;
            lv_obj_invalidate(a->proto_paint);
        }
    }
}

static void paint_error(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    char b[PSK_EXIT_TEXT_MAX];

    /* RECORDER: what was recorded is on the card, whatever went */
    psk_text(a->err_text, m->have_rec ? psk_rec_error_text() : err_memory);
    psk_text(a->err_reason, psk_exit_text(m->exit, m->exit_value, b, sizeof(b)));
    psk_text(a->last[0], psk_fmt_count(m->c.seen, b, sizeof(b)));
    psk_text(a->last[1], psk_fmt_bytes(m->c.bytes, b, sizeof(b)));
    psk_text(a->last[2], psk_fmt_count(m->c.kdrop + m->c.ifdrop, b, sizeof(b)));
    psk_text(a->last[3], m->save == PSK_SAVE_DONE ? "YES" : m->have_rec ? "CARD" : "NO");
    tone(a->last[3], m->save == PSK_SAVE_DONE || m->have_rec ? POS_STYLE_STATUS_OK_TEXT : POS_STYLE_STATUS_WARN_TEXT);
}

void psk_live_paint(struct psk_app *a, uint64_t changed)
{
    enum psk_view v = view_of(a);
    bool fresh;

    a->view = v;
    if (a->tl.view && (v == PSK_VIEW_ERROR || a->tl.src == PSK_TL_NONE ||
                       (a->tl.src == PSK_TL_SESSION && !psk_capture_present(a)))) {
        /* RECORDER: a timeline is of a recording that is here to be asked */
        psk_tl_reset(a);
        psk_paint_tabs(a);
    }
    if (a->ev_view && (v != PSK_VIEW_LIVE || !psk_capture_present(a))) {
        /* A mark's evidence is of a capture: with none, LIVE is LIVE. */
        a->ev_view = false;
        psk_paint_tabs(a);
    }
    if (a->cap_view && (v == PSK_VIEW_ERROR ||
                        (v == PSK_VIEW_LIVE && psk_capture_present(a) && a->model->state != PPC_STATE_STOPPED &&
                         a->model->state != PPC_STATE_SAVING && !psk_reopened(a)))) {
        /* CAPTURES is a face of setup and of a stopped capture: a capture
         * that runs (a START from under it), or a helper that ended, is
         * LIVE's again. */
        a->cap_view = false;
        psk_ssheet_hide(a);
        psk_refsheet_show(a, false);
        psk_paint_tabs(a);
    }
    psk_set_hidden(a->setup, v != PSK_VIEW_SETUP);
    psk_set_hidden(a->live, v != PSK_VIEW_LIVE);
    psk_set_hidden(a->error, v != PSK_VIEW_ERROR);
    /* The buttons first: in the wide shape they share the top row with the
     * state's line, which is fitted to the room they leave. When MARK, the
     * marks' count or the capture's buttons changed, that room is measured
     * anew before the line is written (never inside a layout pass: this is
     * called from the poll and from taps). */
    paint_mark(a, v);
    paint_bar(a, v);
    fresh = a->top_moved || a->state_due; /* or a new size or text size */
    if (a->top_moved && a->wide) {
        lv_obj_update_layout(a->top);
    }
    a->top_moved = false;
    a->state_due = false;
    paint_status(a, v, fresh);
    paint_hint(a, v);
    if (v == PSK_VIEW_LIVE) {
        psk_recpanel_paint(a);
        paint_summary(a);
        paint_counters(a);
        paint_traffic(a);
    } else if (v == PSK_VIEW_ERROR) {
        paint_error(a);
    } else {
        char b[64];

        psk_paint_ifaces(a);
        psk_paint_options(a);
        /* CAPTURES: the folder's captures and exports together */
        psk_text(a->saves_val, psk_xo_files_count(&a->ftot, b, sizeof(b)));
    }
    if (changed & (PSK_CHANGED_EXITED | PSK_CHANGED_STATE | PSK_CHANGED_HELLO)) {
        psk_paint_tabs(a);
    }
    if (a->cur == PSK_TAB_PACKETS) {
        psk_list_paint(a);
    }
    if (psk_inspect_visible(a)) {
        psk_inspect_paint(a);
    }
}
