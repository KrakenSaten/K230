/*
 * PacketShark's EXPORT sheet (EVIDENCE OUT, docs/apps/packetshark/
 * EVIDENCE.md §3 and §4; ADR-016 amendment 9, proposed; DS §59.16,
 * proposed): what an export of a stopped or reopened capture would hold,
 * before it is made, and the export itself.
 *
 * Top to bottom: WHAT (the scope in words, and a switch to the whole
 * capture), AS (PCAPNG, PCAP, CSV, REPORT; for a CSV, which table), WHAT IT
 * HOLDS (the helper's count, asked when the sheet opens and when a choice
 * changes the question), PRIVACY, WHERE; then the export's progress, its
 * file and a way to CAPTURES, or why it was refused; CLOSE and EXPORT, the
 * one primary. Every word comes from psk_xout.c, where it is tested; the
 * helper counts and writes, the shell sends a spec.
 *
 * A sheet over the app as the diagnosis sheet is. Its objects wait on a
 * screen of their own while it does not show, as a mark's evidence does:
 * a layout pass walks every object of the active screen, hidden or not.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"

#include <stdio.h>
#include <string.h>

#define TARGET POCKETUI_TOUCH_MIN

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

/* ---- events ------------------------------------------------------------------------------------- */

static void on_pick(lv_event_t *e)
{
    psk_export_pick(lv_event_get_user_data(e), (unsigned)index_of(e));
}

static void on_fmt(lv_event_t *e)
{
    psk_export_format(lv_event_get_user_data(e), (unsigned)index_of(e));
}

static void on_table(lv_event_t *e)
{
    psk_export_table(lv_event_get_user_data(e), (unsigned)index_of(e));
}

static void on_go(lv_event_t *e)
{
    psk_export_go(lv_event_get_user_data(e));
}

static void on_close(lv_event_t *e)
{
    psk_xsheet_show(lv_event_get_user_data(e), false);
}

static void on_to_caps(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    psk_xsheet_show(a, false);
    psk_cap_show(a, true);
}

/* ---- building ----------------------------------------------------------------------------------- */

/* A chip (DS §9, 36 px) in a holder that is its target, as FLOWS' and
 * PORT's; its word never wraps. */
static lv_obj_t *chip_holder(lv_obj_t *parent, lv_obj_t **chip_out, lv_event_cb_t cb, struct psk_app *a, int index)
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
    c = pocketui_label(h, "", POS_STYLE_CHIP);
    pos_style_add(c, POS_STYLE_CHIP_OFF, 0);
    lv_label_set_long_mode(c, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(c, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_user_data(c, (void *)(intptr_t)0);
    *chip_out = c;
    return h;
}

static lv_obj_t *chip_row(lv_obj_t *parent)
{
    lv_obj_t *r = row(parent, PSK_GAP);

    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(r, 0, 0);
    return r;
}

/* A heading of the sheet, a caption with room above it. */
static lv_obj_t *heading(lv_obj_t *parent, const char *text)
{
    lv_obj_t *h = pocketui_label(parent, text, POS_STYLE_CAPTION);

    lv_obj_set_style_margin_top(h, 10, 0);
    return h;
}

void psk_xsheet_build(struct psk_app *a)
{
    struct psk_xsui *x = &a->xs;
    lv_obj_t *card;
    lv_obj_t *r;
    lv_obj_t *left;
    unsigned i;

    x->sheet = psk_box(a->frame);
    lv_obj_add_flag(x->sheet, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(x->sheet, LV_OBJ_FLAG_CLICKABLE);
    pos_style_add(x->sheet, POS_STYLE_SCREEN, 0);
    lv_obj_set_size(x->sheet, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(x->sheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(x->sheet, PSK_TAB_H + 14, 0);
    lv_obj_set_style_pad_bottom(x->sheet, 8, 0);
    lv_obj_add_flag(x->sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(x->sheet, LV_DIR_VER);

    card = pocketui_card(x->sheet);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(card, 6, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    x->title = pocketui_label(card, psk_xo_word(PSK_XO_W_TITLE), POS_STYLE_TITLE);

    /* WHAT: the scope in words, and the switch */
    heading(card, psk_xo_word(PSK_XO_W_WHAT));
    x->head = wrapping(card, POS_STYLE_VALUE);
    x->detail = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    x->warn = wrapping(card, POS_STYLE_CAPTION);
    pos_style_add(x->warn, POS_STYLE_STATUS_WARN_TEXT, 0);
    x->note = wrapping(card, POS_STYLE_CAPTION);
    x->scopes = chip_row(card);
    for (i = 0; i < PSK_XO_SCOPES; i++) {
        x->scope[i] = chip_holder(x->scopes, &x->scope_word[i], on_pick, a, (int)i);
    }

    /* AS, and a CSV's table */
    heading(card, psk_xo_word(PSK_XO_W_AS));
    r = chip_row(card);
    for (i = 0; i < PPC_XF_COUNT; i++) {
        x->fmt[i] = chip_holder(r, &x->fmt_word[i], on_fmt, a, (int)i);
        psk_text(x->fmt_word[i], psk_xo_format_word(i));
    }
    x->fmt_sub = wrapping(card, POS_STYLE_CAPTION);
    x->tables_cap = heading(card, psk_xo_word(PSK_XO_W_TABLE));
    x->tables = chip_row(card);
    for (i = 0; i < PPC_XT_COUNT; i++) {
        x->table[i] = chip_holder(x->tables, &x->table_word[i], on_table, a, (int)i);
        psk_text(x->table_word[i], psk_xo_table_word(i));
    }
    x->table_sub = wrapping(card, POS_STYLE_CAPTION);

    /* WHAT IT HOLDS, PRIVACY, WHERE */
    heading(card, psk_xo_word(PSK_XO_W_HOLDS));
    for (i = 0; i < PSK_XS_HOLDS; i++) {
        x->holds[i] = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    }
    heading(card, psk_xo_word(PSK_XO_W_PRIVACY));
    for (i = 0; i < PSK_XS_PRIV; i++) {
        x->priv[i] = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    }
    heading(card, psk_xo_word(PSK_XO_W_WHERE));
    for (i = 0; i < PSK_XS_WHERE; i++) {
        x->where[i] = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    }

    /* the export being made, made or refused */
    x->outcome = column(card, 4);
    lv_obj_set_style_margin_top(x->outcome, 8, 0);
    for (i = 0; i < PSK_XS_OUT; i++) {
        /* the first line names the file: the proportional face, so a long
         * name stays on its line at Large */
        x->out[i] = wrapping(x->outcome, i == 0 ? POS_STYLE_ROW_TITLE : POS_STYLE_CAPTION);
    }
    x->to_caps = row(x->outcome, 10);
    pos_style_add(x->to_caps, POS_STYLE_SLAB, 0);
    lv_obj_set_style_radius(x->to_caps, POCKETUI_RADIUS, 0);
    lv_obj_set_style_min_height(x->to_caps, TARGET, 0);
    lv_obj_set_style_pad_hor(x->to_caps, 12, 0);
    lv_obj_add_flag(x->to_caps, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(x->to_caps, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    pos_style_add(x->to_caps, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_add_event_cb(x->to_caps, on_to_caps, LV_EVENT_CLICKED, a);
    left = column(x->to_caps, 0);
    lv_obj_set_width(left, 1);
    lv_obj_set_flex_grow(left, 1);
    /* the words in the middle of the target: this LVGL places a row's items
     * by its content's height, so the column holds the target's height */
    lv_obj_set_style_min_height(left, TARGET, 0);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
    x->to_caps_text = pocketui_label(left, psk_xo_word(PSK_XO_W_TO_CAPTURES), POS_STYLE_ROW_TITLE);
    lv_obj_add_flag(x->to_caps_text, LV_OBJ_FLAG_EVENT_BUBBLE);
    {
        lv_obj_t *chev = pocketui_label(x->to_caps, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);

        pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
        lv_obj_add_flag(chev, LV_OBJ_FLAG_EVENT_BUBBLE);
    }

    r = row(card, PSK_GAP);
    lv_obj_set_height(r, TARGET);
    lv_obj_set_style_margin_top(r, 8, 0);
    x->close = psk_button(r, psk_xo_word(PSK_XO_W_CLOSE), false, on_close, a);
    lv_obj_set_flex_grow(x->close, 1);
    lv_obj_set_height(x->close, TARGET);
    x->go = psk_button(r, psk_xo_word(PSK_XO_W_EXPORT), true, on_go, a);
    lv_obj_set_flex_grow(x->go, 1);
    lv_obj_set_height(x->go, TARGET);
    lv_obj_add_flag(x->sheet, LV_OBJ_FLAG_HIDDEN);
    /* Off the active screen until it shows. */
    x->park = lv_obj_create(NULL);
    lv_obj_remove_style_all(x->park);
    lv_obj_set_parent(x->sheet, x->park);
}

void psk_xsheet_destroy(struct psk_app *a)
{
    if (a->xs.park) {
        lv_obj_delete(a->xs.park);
        a->xs.park = NULL;
    }
}

void psk_xsheet_show(struct psk_app *a, bool on)
{
    struct psk_xsui *x = &a->xs;
    lv_obj_t *home = on ? a->frame : x->park;

    if (!x->sheet) {
        return;
    }
    if (lv_obj_get_parent(x->sheet) != home) {
        lv_obj_set_parent(x->sheet, home);
    }
    psk_set_hidden(x->sheet, !on);
    if (on) {
        psk_xsheet_paint(a);
        lv_obj_scroll_to_y(x->sheet, 0, LV_ANIM_OFF);
        lv_obj_move_foreground(x->sheet);
    }
}

bool psk_xsheet_shown(const struct psk_app *a)
{
    return a->xs.sheet && lv_obj_get_parent(a->xs.sheet) == a->frame &&
           !lv_obj_has_flag(a->xs.sheet, LV_OBJ_FLAG_HIDDEN);
}

/* ---- painting ----------------------------------------------------------------------------------- */

/* A chip's look, CHIP_ACTIVE for the chosen one; only a change is applied
 * (the look in force is kept in the chip's user data). */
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

/* A line in the warning tone (status_warn) or not; only a change is applied. */
static void warn_tone(lv_obj_t *lb, bool on)
{
    psk_tone(lb, on ? (int)POS_STYLE_STATUS_WARN_TEXT : -1, false);
}

static void lines(lv_obj_t *const *labels, unsigned max, char text[][PSK_XO_LINE], const bool *warn, unsigned n)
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

void psk_xsheet_paint(struct psk_app *a)
{
    struct psk_xsui *x = &a->xs;
    const struct psk_model *m = a->model;
    char head[PSK_XO_HEAD + 8];
    char detail[PSK_XO_TEXT];
    char note[PSK_XO_TEXT];
    char text[6][PSK_XO_LINE];
    bool warn[6];
    unsigned formats = psk_xo_formats(&x->x);
    unsigned tables = psk_xo_tables(&x->x);
    bool csv = x->x.format == PPC_XF_CSV;
    bool running = m->xp_phase == PSK_XP_ASKED || m->xp_phase == PSK_XP_RUN;
    bool to;
    unsigned n;
    unsigned i;

    if (!psk_xsheet_shown(a)) {
        return;
    }
    x->line_h = pocketui_role_line_height(POS_STYLE_VALUE);
    psk_xo_what(&x->x, head, sizeof(head), detail, sizeof(detail), note, sizeof(note));
    psk_fit_words(x->head, head);
    psk_set_hidden(x->detail, detail[0] == '\0');
    psk_fit_words(x->detail, detail);
    psk_set_hidden(x->warn, psk_xo_warn(&x->x)[0] == '\0');
    if (psk_xo_warn(&x->x)[0]) {
        char w[PSK_XO_TEXT + 4];

        /* status_warn always with `!` and a word (DS §59.2) */
        snprintf(w, sizeof(w), "! %s", psk_xo_warn(&x->x));
        psk_fit_words(x->warn, w);
    }
    psk_set_hidden(x->note, note[0] == '\0');
    psk_fit_words(x->note, note);
    psk_set_hidden(x->scopes, x->x.nscopes < 2);
    for (i = 0; i < PSK_XO_SCOPES; i++) {
        psk_set_hidden(x->scope[i], i >= x->x.nscopes);
        if (i < x->x.nscopes) {
            psk_text(x->scope_word[i], x->x.scopes[i].chip);
            chip_look(x->scope_word[i], i == x->x.pick);
        }
    }
    for (i = 0; i < PPC_XF_COUNT; i++) {
        psk_set_hidden(x->fmt[i], !(formats & (1u << i)));
        chip_look(x->fmt_word[i], i == x->x.format);
    }
    psk_fit_words(x->fmt_sub, psk_xo_format_sub(x->x.format));
    psk_set_hidden(x->tables_cap, !csv);
    psk_set_hidden(x->tables, !csv);
    psk_set_hidden(x->table_sub, !csv);
    if (csv) {
        lv_obj_update_layout(x->sheet); /* the table's line has its width once shown */
    }
    for (i = 0; i < PPC_XT_COUNT; i++) {
        psk_set_hidden(x->table[i], !(tables & (1u << i)));
        chip_look(x->table_word[i], i == x->x.table);
    }
    psk_fit_words(x->table_sub, psk_xo_table_sub(x->x.table));

    n = psk_xo_holds(&x->x, m, text, warn, 6);
    lines(x->holds, PSK_XS_HOLDS, text, warn, n);
    n = psk_xo_privacy(&x->x, text, warn, 6);
    lines(x->priv, PSK_XS_PRIV, text, warn, n);
    n = psk_xo_where(text, 6);
    lines(x->where, PSK_XS_WHERE, text, NULL, n);

    n = psk_xo_outcome(m, text, warn, 6, &to);
    psk_set_hidden(x->outcome, n == 0);
    lines(x->out, PSK_XS_OUT, text, warn, n);
    psk_set_hidden(x->to_caps, !to);
    if (m->xp_phase != x->phase_seen) {
        /* the export's progress, file or refusal: where the eye is, over
         * the buttons */
        x->phase_seen = m->xp_phase;
        if (n) {
            lv_obj_update_layout(x->sheet);
            lv_obj_scroll_to_view_recursive(to ? x->to_caps : x->out[n - 1], LV_ANIM_OFF);
        }
    }

    psk_text(lv_obj_get_child(x->go, 0), psk_xo_word(running ? PSK_XO_W_EXPORTING : PSK_XO_W_EXPORT));
    psk_button_look(x->go, true, psk_xo_can_export(&x->x, m));
}
