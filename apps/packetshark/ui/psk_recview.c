/*
 * PacketShark RECORDER on LIVE (docs/apps/packetshark/RECORDER.md §6; ADR-016
 * amendment 10, proposed; DS §59.17): setup's row Record to the card and its
 * sheet, and the RECORDING panel of a capture that records or has.
 *
 * The sheet holds everything that is decided before START and everything a
 * person should know first (rule 58): how long, how much of the card, what
 * happens when that is full, how long it lasts at a few packet rates, what it
 * holds and where it goes. It turns the recording on for the next START
 * alone; START itself stays the bar's button, and then says START RECORDING.
 *
 * The panel is LIVE's first while a recording runs and after it has ended:
 * how long of how long, how much of how much, since when packets are kept,
 * whether the card keeps up, and the way to the timeline.
 *
 * The sheet waits on a screen of its own while it does not show, as the
 * EXPORT sheet. Every word comes from psk_rec.c, where it is tested.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define TARGET POCKETUI_TOUCH_MIN
#define TRACK_H 6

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

static lv_obj_t *wrapping(lv_obj_t *parent, enum pos_style_role role)
{
    lv_obj_t *lb = pocketui_label(parent, "", role);

    lv_label_set_long_mode(lb, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lb, LV_PCT(100));
    return lb;
}

static int index_of(lv_event_t *e)
{
    return (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
}

static void warn_tone(lv_obj_t *lb, bool on)
{
    psk_tone(lb, on ? (int)POS_STYLE_STATUS_WARN_TEXT : -1, false);
}

/* ---- events ------------------------------------------------------------------------------------- */

static void on_row(lv_event_t *e)
{
    psk_rec_open(lv_event_get_user_data(e));
}

static void on_dur(lv_event_t *e)
{
    psk_rec_choose(lv_event_get_user_data(e), PSK_RC_DUR, (unsigned)index_of(e));
}

static void on_budget(lv_event_t *e)
{
    psk_rec_choose(lv_event_get_user_data(e), PSK_RC_BUDGET, (unsigned)index_of(e));
}

static void on_full(lv_event_t *e)
{
    psk_rec_choose(lv_event_get_user_data(e), PSK_RC_FULL, (unsigned)index_of(e));
}

static void on_off(lv_event_t *e)
{
    psk_rec_turn(lv_event_get_user_data(e), false);
}

static void on_on(lv_event_t *e)
{
    psk_rec_turn(lv_event_get_user_data(e), true);
}

static void on_timeline(lv_event_t *e)
{
    psk_tl_open(lv_event_get_user_data(e));
}

/* ---- setup's row --------------------------------------------------------------------------------- */

/* One of CAPTURE OPTIONS' rows, after Stop after: a recording has its own
 * duration, and that row then says it. */
void psk_recrow_build(struct psk_app *a, lv_obj_t *opts)
{
    struct psk_recui *u = &a->ru;
    lv_obj_t *r = row(opts, 8);

    lv_obj_set_height(r, POCKETUI_ROW_H);
    pos_style_add(r, POS_STYLE_DIVIDER, 0);
    pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(r, on_row, LV_EVENT_CLICKED, a);
    u->row_key = pocketui_label(r, psk_rec_word(PSK_REC_W_ROW), POS_STYLE_TEXT_SECONDARY);
    lv_label_set_long_mode(u->row_key, LV_LABEL_LONG_DOT);
    lv_obj_set_width(u->row_key, 1);
    lv_obj_set_flex_grow(u->row_key, 1);
    u->row_val = pocketui_label(r, "", POS_STYLE_VALUE);
    u->row_chev = pocketui_label(r, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
    pos_style_add(u->row_chev, POS_STYLE_ACCENT_TEXT, 0);
    u->row = r;
    lv_obj_move_to_index(r, lv_obj_get_index(a->opt_row[1]) + 1);
}

void psk_recrow_paint(struct psk_app *a)
{
    struct psk_recui *u = &a->ru;
    bool air = psk_rec_air(a);
    char b[40];

    psk_text(u->row_val, psk_rec_row(&a->rec, air, b, sizeof(b)));
    psk_tone(u->row_val, a->rec.on && !air ? (int)POS_STYLE_ACCENT_TEXT : -1, false);
    psk_set_hidden(u->row_chev, air);
    if (air == lv_obj_has_flag(u->row, LV_OBJ_FLAG_CLICKABLE)) {
        if (air) {
            lv_obj_clear_flag(u->row, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_add_flag(u->row, LV_OBJ_FLAG_CLICKABLE);
        }
    }
}

/* ---- the sheet ------------------------------------------------------------------------------------ */

/* A chip (DS §9, 36 px) in a holder that is its target, as the EXPORT
 * sheet's; its word never wraps. */
static lv_obj_t *chip(lv_obj_t *parent, const char *word, lv_obj_t **out, lv_event_cb_t cb, struct psk_app *a, int index)
{
    lv_obj_t *h = psk_box(parent);
    lv_obj_t *c;

    lv_obj_set_size(h, LV_SIZE_CONTENT, TARGET);
    lv_obj_set_style_min_width(h, TARGET, 0);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_radius(h, POCKETUI_RADIUS, 0);
    lv_obj_add_flag(h, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(h, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    pos_style_add(h, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_user_data(h, (void *)(intptr_t)index);
    lv_obj_add_event_cb(h, cb, LV_EVENT_CLICKED, a);
    c = pocketui_label(h, word, POS_STYLE_CHIP);
    pos_style_add(c, POS_STYLE_CHIP_OFF, 0);
    lv_label_set_long_mode(c, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(c, LV_SIZE_CONTENT);
    lv_obj_set_style_min_width(c, TARGET, 0); /* as wide as its target: flush with its heading */
    lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_user_data(c, (void *)(intptr_t)0);
    *out = c;
    return h;
}

static void chip_look(lv_obj_t *c, bool on)
{
    intptr_t want = on ? 2 : 1;

    if ((intptr_t)lv_obj_get_user_data(c) == want) {
        return;
    }
    lv_obj_set_user_data(c, (void *)want);
    lv_obj_remove_style(c, pos_style(on ? POS_STYLE_CHIP_OFF : POS_STYLE_CHIP_ACTIVE), 0);
    pos_style_add(c, on ? POS_STYLE_CHIP_ACTIVE : POS_STYLE_CHIP_OFF, 0);
}

static lv_obj_t *chip_row(lv_obj_t *parent)
{
    lv_obj_t *r = row(parent, PSK_GAP);

    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(r, 0, 0);
    return r;
}

static lv_obj_t *heading(lv_obj_t *parent, unsigned word)
{
    lv_obj_t *h = pocketui_label(parent, psk_rec_word(word), POS_STYLE_CAPTION);

    lv_obj_set_style_margin_top(h, 10, 0);
    return h;
}

void psk_recsheet_build(struct psk_app *a)
{
    struct psk_recui *u = &a->ru;
    lv_obj_t *card;
    lv_obj_t *r;
    unsigned i;

    u->sheet = psk_box(a->frame);
    lv_obj_add_flag(u->sheet, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(u->sheet, LV_OBJ_FLAG_CLICKABLE);
    pos_style_add(u->sheet, POS_STYLE_SCREEN, 0);
    lv_obj_set_size(u->sheet, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(u->sheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(u->sheet, PSK_TAB_H + 14, 0);
    lv_obj_set_style_pad_bottom(u->sheet, 8, 0);
    lv_obj_add_flag(u->sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(u->sheet, LV_DIR_VER);

    card = pocketui_card(u->sheet);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(card, 4, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    u->card = card;
    u->headrow = row(card, PSK_GAP);
    r = pocketui_label(u->headrow, psk_rec_word(PSK_REC_W_ROW), POS_STYLE_TITLE);
    lv_label_set_long_mode(r, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(r, 1);
    lv_obj_set_flex_grow(r, 1);
    /* what is chosen, and what that means: one over the other, or side by
     * side when wide (psk_recsheet_shape) */
    u->cols = column(card, 4);
    u->l = column(u->cols, 4);
    u->r = column(u->cols, 4);

    card = u->l;
    heading(card, PSK_REC_W_DURATION);
    r = chip_row(card);
    for (i = 0; i < PSK_REC_DURS; i++) {
        u->dur[i] = chip(r, psk_rec_dur_word(i), &u->dur_word[i], on_dur, a, (int)i);
    }
    u->until = wrapping(card, POS_STYLE_CAPTION);

    heading(card, PSK_REC_W_STORAGE);
    r = chip_row(card);
    for (i = 0; i < PSK_REC_BUDGETS; i++) {
        u->bud[i] = chip(r, psk_rec_budget_word(i), &u->bud_word[i], on_budget, a, (int)i);
    }
    u->room = wrapping(card, POS_STYLE_CAPTION);
    u->taken = wrapping(card, POS_STYLE_CAPTION);

    heading(card, PSK_REC_W_FULL);
    r = chip_row(card);
    /* KEEP THE NEWEST first: a fault that has not come yet is in the future */
    u->full[PPC_REC_ROLL] = chip(r, psk_rec_full_word(PPC_REC_ROLL), &u->full_word[PPC_REC_ROLL], on_full, a, PPC_REC_ROLL);
    u->full[PPC_REC_STOP] = chip(r, psk_rec_full_word(PPC_REC_STOP), &u->full_word[PPC_REC_STOP], on_full, a, PPC_REC_STOP);
    u->full_sub = wrapping(card, POS_STYLE_CAPTION);

    card = u->r;
    u->lasts_head = heading(card, PSK_REC_W_LASTS);
    for (i = 0; i < PSK_REC_RATES; i++) {
        lv_obj_t *l = row(card, 12);

        lv_obj_set_flex_align(l, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        u->rate[i] = pocketui_label(l, "", POS_STYLE_TEXT_SECONDARY);
        u->lasts[i] = pocketui_label(l, "", POS_STYLE_ROW_TITLE);
    }
    u->lasts_note = wrapping(card, POS_STYLE_CAPTION);

    heading(card, PSK_REC_W_HOLDS);
    for (i = 0; i < PSK_RS_LINES; i++) {
        u->holds[i] = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    }
    heading(card, PSK_REC_W_WHERE);
    for (i = 0; i < PSK_RS_LINES; i++) {
        u->where[i] = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    }
    heading(card, PSK_REC_W_RUNS);
    u->runs = wrapping(card, POS_STYLE_TEXT_SECONDARY);

    r = row(u->card, PSK_GAP);
    lv_obj_set_height(r, TARGET);
    u->btns = r;
    u->off = psk_button(r, psk_rec_word(PSK_REC_W_KEEP_OFF), false, on_off, a);
    lv_obj_set_flex_grow(u->off, 1);
    lv_obj_set_height(u->off, TARGET);
    u->on = psk_button(r, psk_rec_word(PSK_REC_W_TURN_ON), true, on_on, a);
    lv_obj_set_flex_grow(u->on, 1);
    lv_obj_set_height(u->on, TARGET);
    lv_obj_add_flag(u->sheet, LV_OBJ_FLAG_HIDDEN);
    /* Off the active screen until it shows. */
    u->park = lv_obj_create(NULL);
    lv_obj_remove_style_all(u->park);
    lv_obj_set_parent(u->sheet, u->park);
}

void psk_recsheet_shape(struct psk_app *a)
{
    struct psk_recui *u = &a->ru;
    bool w = a->wide;

    /* wide: KEEP OFF and TURN ON beside the title, as the top row has START,
     * so all of it is on the screen at once */
    if (lv_obj_get_parent(u->btns) != (w ? u->headrow : u->card)) {
        lv_obj_set_parent(u->btns, w ? u->headrow : u->card);
    }
    lv_obj_set_width(u->btns, w ? 420 : LV_PCT(100));
    lv_obj_set_style_margin_top(u->btns, w ? 0 : 10, 0);
    lv_obj_set_style_pad_top(u->sheet, w ? 14 : PSK_TAB_H + 14, 0);
    lv_obj_set_flex_flow(u->cols, w ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(u->cols, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(u->cols, 2 * PSK_PANEL_GAP, 0);
    lv_obj_set_flex_grow(u->l, w ? 1 : 0);
    lv_obj_set_flex_grow(u->r, w ? 1 : 0);
    lv_obj_set_width(u->l, w ? 1 : LV_PCT(100));
    lv_obj_set_width(u->r, w ? 1 : LV_PCT(100));
}

void psk_recsheet_destroy(struct psk_app *a)
{
    if (a->ru.park) {
        lv_obj_delete(a->ru.park);
        a->ru.park = NULL;
    }
}

void psk_recsheet_show(struct psk_app *a, bool on)
{
    struct psk_recui *u = &a->ru;
    lv_obj_t *home = on ? a->frame : u->park;

    if (!u->sheet) {
        return;
    }
    if (lv_obj_get_parent(u->sheet) != home) {
        lv_obj_set_parent(u->sheet, home);
    }
    psk_set_hidden(u->sheet, !on);
    if (on) {
        psk_recsheet_paint(a);
        lv_obj_scroll_to_y(u->sheet, 0, LV_ANIM_OFF);
        lv_obj_move_foreground(u->sheet);
    }
}

bool psk_recsheet_shown(const struct psk_app *a)
{
    return a->ru.sheet && lv_obj_get_parent(a->ru.sheet) == a->frame && !lv_obj_has_flag(a->ru.sheet, LV_OBJ_FLAG_HIDDEN);
}

static void lines(lv_obj_t *const *labels, unsigned max, char text[][PSK_REC_LINE], const bool *warn, unsigned n)
{
    unsigned i;

    for (i = 0; i < max; i++) {
        psk_set_hidden(labels[i], i >= n);
        if (i < n) {
            psk_fit_words(labels[i], text[i]);
            warn_tone(labels[i], warn ? warn[i] : false);
        }
    }
}

void psk_recsheet_paint(struct psk_app *a)
{
    struct psk_recui *u = &a->ru;
    const struct psk_rec_setup *r = &a->rec;
    unsigned offered = psk_rec_budgets(u->free_bytes, u->free_known);
    char text[4][PSK_REC_LINE];
    bool warn[4];
    char b[PSK_REC_LINE];
    unsigned n;
    unsigned i;

    if (!psk_recsheet_shown(a)) {
        return;
    }
    u->line_h = pocketui_role_line_height(POS_STYLE_VALUE);
    for (i = 0; i < PSK_REC_DURS; i++) {
        chip_look(u->dur_word[i], i == r->dur);
    }
    psk_fit_words(u->until, psk_rec_until(r, (int64_t)time(NULL), b, sizeof(b)));
    for (i = 0; i < PSK_REC_BUDGETS; i++) {
        psk_set_hidden(u->bud[i], !(offered & (1u << i)));
        chip_look(u->bud_word[i], i == r->budget);
    }
    psk_rec_room(u->free_bytes, u->free_known, &warn[0], b, sizeof(b));
    psk_fit_words(u->room, b);
    warn_tone(u->room, warn[0]);
    psk_fit_words(u->taken, psk_rec_taken(&a->ftot, b, sizeof(b)));
    for (i = 0; i < PPC_REC_FULLS; i++) {
        chip_look(u->full_word[i], i == r->roll);
    }
    psk_fit_words(u->full_sub, psk_rec_full_sub(r->roll));
    for (i = 0; i < PSK_REC_RATES; i++) {
        char rate[40];

        psk_rec_lasts_line(r, i, rate, sizeof(rate), b, sizeof(b));
        psk_text(u->rate[i], rate);
        psk_text(u->lasts[i], b);
        psk_set_hidden(lv_obj_get_parent(u->rate[i]), !offered);
    }
    /* no budget, nothing to last */
    psk_set_hidden(u->lasts_head, !offered);
    psk_set_hidden(u->lasts_note, !offered);
    psk_fit_words(u->lasts_note, psk_rec_lasts_note(b, sizeof(b)));
    n = psk_rec_holds(a->keep == PPC_KEEP_FULL, text, warn, 4);
    lines(u->holds, PSK_RS_LINES, text, warn, n);
    n = psk_rec_where(text, 4);
    lines(u->where, PSK_RS_LINES, text, NULL, n);
    psk_rec_runs(text, 4);
    psk_fit_words(u->runs, text[0]);
    psk_text(lv_obj_get_child(u->off, 0), psk_rec_word(r->on ? PSK_REC_W_TURN_OFF : PSK_REC_W_KEEP_OFF));
    psk_text(lv_obj_get_child(u->on, 0), psk_rec_word(r->on ? PSK_REC_W_DONE : PSK_REC_W_TURN_ON));
    psk_button_look(u->on, true, offered != 0);
}

/* ---- LIVE's panel --------------------------------------------------------------------------------- */

void psk_recpanel_build(struct psk_app *a, lv_obj_t *parent)
{
    struct psk_recui *u = &a->ru;
    lv_obj_t *p = psk_panel(parent, psk_rec_word(PSK_REC_W_PANEL));
    lv_obj_t *left;
    lv_obj_t *right;
    lv_obj_t *lb;
    lv_obj_t *chev;
    unsigned i;

    u->panel = p;
    lv_obj_set_style_pad_row(p, 6, 0);
    lv_obj_set_style_pad_bottom(p, 14, 0);
    /* As TRAFFIC's head: the one large figure at the left, the second at the
     * right, each with its caption; read from across a room. */
    u->figures = row(p, 12);
    lv_obj_set_flex_align(u->figures, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    left = row(u->figures, 10);
    lv_obj_set_width(left, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    u->hero = pocketui_label(left, "", POS_STYLE_HERO_48);
    u->hero_cap = pocketui_label(left, "", POS_STYLE_CAPTION);
    lv_obj_set_style_pad_bottom(u->hero_cap, 10, 0);
    right = column(u->figures, 2);
    lv_obj_set_width(right, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(right, 6, 0);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    u->size = pocketui_label(right, "", POS_STYLE_VALUE);
    u->size_cap = pocketui_label(right, "", POS_STYLE_CAPTION);
    /* how far into its duration, as a bar */
    u->track = psk_box(p);
    pos_style_add(u->track, POS_STYLE_SLAB, 0);
    lv_obj_set_size(u->track, LV_PCT(100), TRACK_H);
    lv_obj_set_style_radius(u->track, TRACK_H / 2, 0);
    lv_obj_set_style_margin_bottom(u->track, 6, 0);
    u->fill = psk_box(u->track);
    pos_style_add(u->fill, POS_STYLE_BUTTON_PRIMARY, 0); /* the accent's fill, as the tabs' rule */
    lv_obj_set_style_radius(u->fill, TRACK_H / 2, 0);
    lv_obj_set_style_pad_all(u->fill, 0, 0);
    lv_obj_set_size(u->fill, 0, TRACK_H);
    for (i = 0; i < PSK_REC_PANEL_LINES; i++) {
        u->line[i] = wrapping(p, POS_STYLE_CAPTION);
    }
    /* the timeline: a slab with a chevron, as every way to another page */
    u->go = row(p, 10);
    lv_obj_set_style_margin_top(u->go, 6, 0);
    pos_style_add(u->go, POS_STYLE_SLAB, 0);
    pos_style_add(u->go, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_radius(u->go, POCKETUI_RADIUS, 0);
    lv_obj_set_style_min_height(u->go, TARGET, 0);
    lv_obj_set_style_pad_hor(u->go, 12, 0);
    lv_obj_set_style_pad_ver(u->go, 6, 0);
    lv_obj_add_flag(u->go, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(u->go, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(u->go, on_timeline, LV_EVENT_CLICKED, a);
    left = column(u->go, 2);
    lv_obj_set_width(left, 1);
    lv_obj_set_flex_grow(left, 1);
    lv_obj_set_style_min_height(left, TARGET - 12, 0);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
    lb = pocketui_label(left, psk_rec_word(PSK_REC_W_TIMELINE), POS_STYLE_ROW_TITLE);
    lv_obj_add_flag(lb, LV_OBJ_FLAG_EVENT_BUBBLE);
    u->go_sub = wrapping(left, POS_STYLE_CAPTION);
    lv_obj_add_flag(u->go_sub, LV_OBJ_FLAG_EVENT_BUBBLE);
    chev = pocketui_label(u->go, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
    pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
    lv_obj_add_flag(chev, LV_OBJ_FLAG_EVENT_BUBBLE);
    psk_set_hidden(p, true);
}

void psk_recpanel_paint(struct psk_app *a)
{
    struct psk_recui *u = &a->ru;
    bool window = a->tl.src == PSK_TL_WINDOW && psk_capture_present(a);
    bool on = window || psk_rec_session(a);
    struct psk_rec_panel p;

    u->panel_line_h = pocketui_role_line_height(POS_STYLE_VALUE);
    psk_set_hidden(u->panel, !on);
    if (!on) {
        return;
    }
    /* A stretch that was opened: the banner says which; the panel is the way
     * back to its timeline alone. */
    psk_set_hidden(u->figures, window);
    psk_set_hidden(u->track, window);
    psk_rec_panel(a->model, &p);
    if (window) {
        p.n = 0;
    } else {
        int32_t w = lv_obj_get_content_width(u->track) * p.permille / 1000;

        psk_text(u->hero, p.hero);
        psk_text(u->hero_cap, p.hero_cap);
        psk_text(u->size, p.size);
        psk_text(u->size_cap, p.size_cap);
        if (lv_obj_get_style_width(u->fill, LV_PART_MAIN) != w) {
            lv_obj_set_width(u->fill, w);
        }
    }
    lines(u->line, PSK_REC_PANEL_LINES, p.line, p.warn, p.n);
    psk_fit_words(u->go_sub, p.go);
}
