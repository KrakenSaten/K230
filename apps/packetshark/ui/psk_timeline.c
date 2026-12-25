/*
 * PacketShark's timeline of a recording (RECORDER, docs/apps/packetshark/
 * RECORDER.md §5 and §6; ADR-016 amendment 10; DS §59.17): its
 * whole length as traffic, what of it is kept, its events and marks on it; a
 * moment a finger chooses, what happened then, and its packets.
 *
 * A face of LIVE, as a mark's evidence and CAPTURES are (five tabs stay
 * five). It opens from LIVE's RECORDING panel, from the bar once the
 * recording has ended, and from CAPTURES for a stored one. Top to bottom:
 * which recording this is and what a person should know before reading it;
 * the chart with its zooms, its axis and its legend; the cursor between its
 * two steps; WHAT HAPPENED THEN - the state by word, the figures, the
 * losses, OPEN THESE PACKETS or why not; the events and marks, each a way to
 * its packet while it is kept; the busiest flows, said to be the eight
 * busiest of each minute. Wide, the chart runs the width of the display, the
 * moment lies in one row under it - the steps, what happened then, OPEN THESE
 * PACKETS - so a finger and what it chose are seen at once, and the events
 * and the flows side by side under that.
 *
 * A finger anywhere on the chart moves the cursor, and what was counted
 * there follows it at once; the events and the flows are asked for when it
 * lifts (psk_tl.c). What is drawn is ui/psk_tlgraph.c's, every word
 * psk_rec.c's.
 *
 * The page waits on a screen of its own while it does not show: a capture
 * that never opens it pays nothing for it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define TARGET POCKETUI_TOUCH_MIN
#define BAND 132      /* the traffic's own height */
#define BAND_WIDE 96
#define STEP_W 432    /* wide: the cursor's row, beside what happened then */
#define ACT_W 300     /* wide: OPEN THESE PACKETS, beside the figures */
#define SCALE_W 36    /* the ladder's words beside the chart, at the fixed Small size (DS §59.3) */
#define TICKS 5
#define TICKS_WIDE PSK_REC_TICKS

static const struct {
    uint64_t bps;
    const char *word;
} scales[3] = { { 10000u, "10k" }, { 1000000u, "1M" }, { 100000000u, "100M" } };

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

/* A slab that leads somewhere: pressed as one, at least a finger's height. */
static lv_obj_t *slab(lv_obj_t *parent)
{
    lv_obj_t *r = row(parent, 10);

    pos_style_add(r, POS_STYLE_SLAB, 0);
    pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, POCKETUI_RADIUS, 0);
    lv_obj_set_style_min_height(r, TARGET, 0);
    lv_obj_set_style_pad_hor(r, 12, 0);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    return r;
}

/* The column a row gives its words: the rest of the width, taps its own. */
static lv_obj_t *words(lv_obj_t *r, int32_t gap)
{
    lv_obj_t *c = column(r, gap);

    lv_obj_set_width(c, 1);
    lv_obj_set_flex_grow(c, 1);
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    return c;
}

static lv_obj_t *chevron(lv_obj_t *r, const char *symbol)
{
    lv_obj_t *c = pocketui_label(r, symbol, POS_STYLE_SYMBOL);

    pos_style_add(c, POS_STYLE_ACCENT_TEXT, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    return c;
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

static void on_back(lv_event_t *e)
{
    psk_tl_leave(lv_event_get_user_data(e));
}

static void on_zoom(lv_event_t *e)
{
    psk_tl_zoom(lv_event_get_user_data(e), (unsigned)index_of(e));
}

/* Which way an arrow leads: kept with its chevron, as psk_button keeps its
 * look in the button's own data. */
static int dir_of(lv_event_t *e)
{
    return (int)(intptr_t)lv_obj_get_user_data(lv_obj_get_child(lv_event_get_current_target(e), 0));
}

static void on_step(lv_event_t *e)
{
    psk_tl_step(lv_event_get_user_data(e), dir_of(e));
}

/* A finger on the chart: the cursor is where it went down, follows it, and
 * is chosen where it lifts. A finger that turns out to scroll the page puts
 * the cursor back. */
static void on_chart(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    struct psk_tlui *t = &a->tl;
    lv_indev_t *in = lv_indev_active();
    lv_point_t pt;

    if (!in || !a->model->have_hist || a->model->hist.n == 0) {
        return;
    }
    lv_indev_get_point(in, &pt);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        t->drag_was = t->at_ms;
        t->dragging = true;
        psk_tl_cursor(a, psk_tlgraph_at(t->chart, pt.x), false);
        break;
    case LV_EVENT_PRESSING:
        if (t->dragging) {
            psk_tl_cursor(a, psk_tlgraph_at(t->chart, pt.x), false);
        }
        break;
    case LV_EVENT_RELEASED:
        if (t->dragging) {
            psk_tl_cursor(a, psk_tlgraph_at(t->chart, pt.x), true);
            t->dragging = false;
        }
        break;
    case LV_EVENT_PRESS_LOST:
        if (t->dragging) {
            psk_tl_cursor(a, t->drag_was, true);
            t->dragging = false;
        }
        break;
    default:
        break;
    }
}

/* The line under the finger when it went down: the list follows a recording
 * that runs, and a tap opens what was pressed. */
static void on_evt_press(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = index_of(e);

    if (i >= 0 && (uint32_t)i < a->model->hevts.n) {
        a->tl.press = a->model->hevts.e[i];
    }
}

static void on_evt(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    struct ppc_evt_hist_evt v = a->tl.press;

    psk_tl_event(a, &v);
}

static void on_near(lv_event_t *e)
{
    psk_tl_near(lv_event_get_user_data(e));
}

static void on_page(lv_event_t *e)
{
    psk_tl_page(lv_event_get_user_data(e), dir_of(e));
}

static void on_open(lv_event_t *e)
{
    psk_tl_packets(lv_event_get_user_data(e));
}

/* ---- building ----------------------------------------------------------------------------------- */

static lv_obj_t *arrow(lv_obj_t *parent, const char *symbol, struct psk_app *a, int dir, lv_event_cb_t cb)
{
    lv_obj_t *b = psk_button(parent, symbol, false, cb, a);
    lv_obj_t *chev = lv_obj_get_child(b, 0);

    lv_obj_set_size(b, TARGET + 8, TARGET);
    lv_obj_set_style_pad_all(b, 0, 0);
    pos_style_add(chev, POS_STYLE_SYMBOL, 0);
    pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
    lv_obj_set_user_data(chev, (void *)(intptr_t)dir);
    return b;
}

static lv_obj_t *fixed_small(lv_obj_t *parent, const char *text)
{
    lv_obj_t *lb = pocketui_label(parent, text, POS_STYLE_CAPTION);

    lv_obj_add_style(lb, pos_style_fixed_size(POS_STYLE_CAPTION), 0);
    lv_obj_set_style_text_letter_space(lb, 0, 0);
    lv_label_set_long_mode(lb, LV_LABEL_LONG_CLIP);
    return lb;
}

static lv_obj_t *legend_row(lv_obj_t *parent)
{
    lv_obj_t *r = row(parent, 16);

    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(r, 4, 0);
    return r;
}

static void build_chart(struct psk_app *a, lv_obj_t *parent)
{
    struct psk_tlui *t = &a->tl;
    lv_obj_t *p = psk_panel(parent, psk_rec_word(PSK_REC_W_TRAFFIC));
    unsigned i;

    t->chart_panel = p;
    lv_obj_set_style_pad_left(p, 8, 0);
    lv_obj_set_style_pad_right(p, 2, 0);
    lv_obj_set_style_pad_bottom(p, 12, 0);
    lv_obj_set_style_pad_row(p, 4, 0);
    /* WHOLE, 2 H, 20 MIN: chips in holders that are their targets */
    t->zooms = row(p, PSK_GAP);
    for (i = 0; i < PSK_RZOOMS; i++) {
        lv_obj_t *h = psk_box(t->zooms);
        lv_obj_t *w;

        lv_obj_set_size(h, LV_SIZE_CONTENT, TARGET);
        lv_obj_set_style_min_width(h, TARGET + 8, 0);
        lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_radius(h, POCKETUI_RADIUS, 0);
        lv_obj_add_flag(h, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(h, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        pos_style_add(h, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_user_data(h, (void *)(intptr_t)i);
        lv_obj_add_event_cb(h, on_zoom, LV_EVENT_CLICKED, a);
        w = pocketui_label(h, psk_rec_zoom_word(i), POS_STYLE_CHIP);
        pos_style_add(w, POS_STYLE_CHIP_OFF, 0);
        lv_label_set_long_mode(w, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(w, LV_SIZE_CONTENT);
        lv_obj_set_style_min_width(w, TARGET + 8, 0); /* flush with what is under them */
        lv_obj_set_style_text_align(w, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_add_flag(w, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_set_user_data(w, (void *)(intptr_t)0);
        t->zoom[i] = h;
        t->zoom_word[i] = w;
    }
    /* the chart, and the ladder's words beside it */
    t->chart_row = psk_box(p);
    lv_obj_set_width(t->chart_row, LV_PCT(100));
    t->chart = psk_tlgraph_create(t->chart_row);
    lv_obj_add_flag(t->chart, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(t->chart, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(t->chart, on_chart, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(t->chart, on_chart, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(t->chart, on_chart, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(t->chart, on_chart, LV_EVENT_PRESS_LOST, a);
    for (i = 0; i < 3; i++) {
        t->scale[i] = fixed_small(t->chart_row, scales[i].word);
    }
    /* the axis: times at the clock's round steps */
    t->axis = psk_box(p);
    lv_obj_set_width(t->axis, LV_PCT(100));
    for (i = 0; i < PSK_REC_TICKS; i++) {
        t->tick[i] = fixed_small(t->axis, "");
    }
    /* the protocols in their hues, and what each mark of it is, by word */
    t->classes = legend_row(p);
    lv_obj_set_style_margin_top(t->classes, 4, 0);
    t->legend = legend_row(p);
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        int hue = psk_class_hue(i);

        t->cls_word[i] = pocketui_label(t->classes, psk_class_word(i), POS_STYLE_CAPTION);
        if (hue >= 0) {
            lv_obj_add_style(t->cls_word[i], pos_style_identity((unsigned)hue), 0);
        }
    }
    for (i = 0; i < PSK_RLEGENDS; i++) {
        lv_obj_t *h = row(t->legend, 6);

        lv_obj_set_width(h, LV_SIZE_CONTENT);
        psk_tlgraph_mark(h, i);
        t->leg_word[i] = pocketui_label(h, psk_rec_legend_word(i), POS_STYLE_CAPTION);
        t->leg[i] = h;
    }
}

static void build_then(struct psk_app *a, lv_obj_t *parent)
{
    struct psk_tlui *t = &a->tl;
    lv_obj_t *mid;
    lv_obj_t *p;
    unsigned i;

    t->cursor_row = row(parent, PSK_GAP);
    t->prev = arrow(t->cursor_row, LV_SYMBOL_LEFT, a, -1, on_step);
    mid = words(t->cursor_row, 2);
    lv_obj_set_style_min_height(mid, TARGET, 0);
    lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    t->when = wrapping(mid, POS_STYLE_VALUE);
    lv_obj_set_style_text_align(t->when, LV_TEXT_ALIGN_CENTER, 0);
    t->into = wrapping(mid, POS_STYLE_CAPTION);
    lv_obj_set_style_text_align(t->into, LV_TEXT_ALIGN_CENTER, 0);
    t->next = arrow(t->cursor_row, LV_SYMBOL_RIGHT, a, 1, on_step);

    p = psk_panel(parent, psk_rec_word(PSK_REC_W_THEN));
    t->then_panel = p;
    lv_obj_set_style_pad_hor(p, 14, 0);
    lv_obj_set_style_pad_top(p, 18, 0);
    lv_obj_set_style_pad_bottom(p, 14, 0);
    lv_obj_set_style_pad_row(p, 12, 0);
    lv_obj_set_style_pad_column(p, PSK_PANEL_GAP, 0);
    t->facts = column(p, 4);
    t->state = wrapping(t->facts, POS_STYLE_VALUE);
    t->state_text = wrapping(t->facts, POS_STYLE_CAPTION);
    for (i = 0; i < PSK_TL_THEN; i++) {
        t->then[i] = wrapping(t->facts, POS_STYLE_TEXT_SECONDARY);
    }
    t->act = column(p, 4);
    t->open = psk_button(t->act, psk_rec_word(PSK_REC_W_OPEN), true, on_open, a);
    lv_obj_set_width(t->open, LV_PCT(100));
    lv_obj_set_height(t->open, TARGET);
    t->open_note = wrapping(t->act, POS_STYLE_CAPTION);
}

/* An event's line: a slab of three lines, as NETWORK's findings are. */
static void evt_row(struct psk_app *a, lv_obj_t *parent, unsigned i)
{
    struct psk_tlui *t = &a->tl;
    lv_obj_t *r = slab(parent);
    lv_obj_t *left;

    lv_obj_set_style_pad_ver(r, 8, 0);
    lv_obj_set_user_data(r, (void *)(intptr_t)i);
    lv_obj_add_event_cb(r, on_evt_press, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(r, on_evt, LV_EVENT_CLICKED, a);
    left = words(r, 2);
    t->evt_when[i] = wrapping(left, POS_STYLE_CAPTION);
    t->evt_title[i] = wrapping(left, POS_STYLE_ROW_TITLE);
    t->evt_sub[i] = wrapping(left, POS_STYLE_CAPTION);
    lv_obj_add_flag(t->evt_when[i], LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_flag(t->evt_title[i], LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_flag(t->evt_sub[i], LV_OBJ_FLAG_EVENT_BUBBLE);
    t->evt_chev[i] = chevron(r, LV_SYMBOL_RIGHT);
    lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
    t->evt[i] = r;
}

static void build_lists(struct psk_app *a, lv_obj_t *parent)
{
    struct psk_tlui *t = &a->tl;
    lv_obj_t *p = psk_panel(parent, psk_rec_word(PSK_REC_W_EVENTS));
    lv_obj_t *left;
    unsigned i;

    t->evt_panel = p;
    lv_obj_set_style_pad_hor(p, 14, 0);
    lv_obj_set_style_pad_top(p, 18, 0);
    lv_obj_set_style_pad_bottom(p, 14, 0);
    t->evt_head = wrapping(p, POS_STYLE_CAPTION);
    for (i = 0; i < PSK_TL_EVTS; i++) {
        evt_row(a, p, i);
    }
    /* none in the stretch: where the nearest is */
    t->near = slab(p);
    lv_obj_add_flag(t->near, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t->near, on_near, LV_EVENT_CLICKED, a);
    left = words(t->near, 0);
    lv_obj_set_style_min_height(left, TARGET, 0);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    t->near_text = wrapping(left, POS_STYLE_CAPTION);
    lv_obj_add_flag(t->near_text, LV_OBJ_FLAG_EVENT_BUBBLE);
    chevron(t->near, LV_SYMBOL_RIGHT);
    /* a page of them at a time */
    t->pager = row(p, PSK_GAP);
    lv_obj_set_flex_align(t->pager, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    t->evt_prev = arrow(t->pager, LV_SYMBOL_LEFT, a, -1, on_page);
    t->evt_next = arrow(t->pager, LV_SYMBOL_RIGHT, a, 1, on_page);

    /* the flows and the limits: the other column when wide */
    parent = column(t->r, PSK_PANEL_GAP);
    psk_titles_out(t->r);
    t->r2 = parent;
    p = psk_panel(parent, psk_rec_word(PSK_REC_W_FLOWS));
    t->flow_panel = p;
    lv_obj_set_style_pad_hor(p, 14, 0);
    lv_obj_set_style_pad_top(p, 18, 0);
    lv_obj_set_style_pad_bottom(p, 14, 0);
    lv_obj_set_style_pad_row(p, 10, 0);
    t->flow_note = wrapping(p, POS_STYLE_CAPTION);
    for (i = 0; i < PSK_TL_FLOWS; i++) {
        lv_obj_t *r = row(p, 10);

        t->flow_bar[i] = psk_class_bar(r);
        left = words(r, 2);
        t->flow_l1[i] = wrapping(left, POS_STYLE_ROW_TITLE);
        t->flow_l2[i] = wrapping(left, POS_STYLE_CAPTION);
        t->flow[i] = r;
    }
    p = psk_panel(parent, psk_rec_word(PSK_REC_W_LIMITS));
    lv_obj_set_style_pad_hor(p, 14, 0);
    lv_obj_set_style_pad_top(p, 18, 0);
    t->limits = wrapping(p, POS_STYLE_TEXT_SECONDARY);
}

void psk_tlp_build(struct psk_app *a, lv_obj_t *page)
{
    struct psk_tlui *t = &a->tl;
    lv_obj_t *b;
    unsigned i;

    t->page = page;
    lv_obj_set_style_pad_row(page, 8, 0);
    t->headrow = row(page, PSK_GAP);
    t->title = pocketui_label(t->headrow, psk_rec_word(PSK_REC_W_PAGE), POS_STYLE_TITLE);
    lv_label_set_long_mode(t->title, LV_LABEL_LONG_WRAP);
    b = psk_button(t->headrow, psk_rec_word(PSK_REC_W_BACK), false, on_back, a);
    lv_obj_set_height(b, PSK_TAB_H);
    lv_obj_set_width(b, LV_SIZE_CONTENT);
    lv_obj_set_style_min_width(b, 120, 0);
    lv_obj_set_style_pad_hor(b, 14, 0);
    t->close = b;
    t->head = wrapping(page, POS_STYLE_CAPTION);
    for (i = 0; i < PSK_TL_NOTES; i++) {
        t->note[i] = wrapping(page, POS_STYLE_CAPTION);
    }
    /* in a holder: a panel lets its title out of what holds it, and the page
     * itself clips what has scrolled past it */
    t->chart_box = column(page, 0);
    lv_obj_set_style_margin_top(t->chart_box, 12, 0);
    build_chart(a, t->chart_box);
    t->cols = column(page, PSK_PANEL_GAP);
    psk_titles_out(t->cols);
    lv_obj_set_style_margin_top(t->cols, 4, 0);
    t->l = column(t->cols, 18);
    t->r = column(t->cols, PSK_PANEL_GAP);
    build_then(a, t->l);
    build_lists(a, t->r);
    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    /* Off the active screen until it shows. */
    t->park = lv_obj_create(NULL);
    lv_obj_remove_style_all(t->park);
    lv_obj_set_parent(page, t->park);
}

bool psk_tlp_shown(const struct psk_app *a)
{
    return a->tl.view && a->tl.src != PSK_TL_NONE && a->cur == PSK_TAB_LIVE;
}

void psk_tlp_place(struct psk_app *a)
{
    bool shown = psk_tlp_shown(a);
    lv_obj_t *home = shown ? a->content : a->tl.park;

    if (!a->tl.page || !home) {
        return;
    }
    if (lv_obj_get_parent(a->tl.page) != home) {
        lv_obj_set_parent(a->tl.page, home);
    }
    psk_set_hidden(a->tl.page, !shown);
}

void psk_tlp_destroy(struct psk_app *a)
{
    if (a->tl.park) {
        lv_obj_delete(a->tl.park);
        a->tl.park = NULL;
    }
}

void psk_tlp_show(struct psk_app *a, bool on)
{
    if (on) {
        psk_fsheet_hide(a);
        psk_dsheet_hide(a);
        psk_fw_show(a, false);
        a->ev_view = false;
        a->cap_view = false;
        a->cur = PSK_TAB_LIVE;
        if (!a->tl.view) {
            lv_obj_scroll_to_y(a->tl.page, 0, LV_ANIM_OFF);
        }
    }
    a->tl.view = on;
    psk_paint_tabs(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
    psk_tlp_paint(a);
}

/* A row of two, or one over the other. */
static void beside(lv_obj_t *holder, bool wide)
{
    lv_obj_set_flex_flow(holder, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(holder, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(holder, PSK_PANEL_GAP, 0);
}

/* A part as wide as its holder, w px wide beside another, or (w 1) what the
 * others leave. */
static void as_wide(lv_obj_t *o, bool wide, int32_t w)
{
    lv_obj_set_flex_grow(o, wide && w == 1 ? 1 : 0);
    lv_obj_set_width(o, wide ? w : LV_PCT(100));
}

/* Tall: one column. Wide: the head and the zooms in the title's row, the
 * chart over the width of the display, the moment in one row under it, and
 * its two lists side by side. The same objects, moved (M9). */
void psk_tlp_shape(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    bool w = a->wide;

    if (lv_obj_get_parent(t->zooms) != (w ? t->headrow : t->chart_panel)) {
        lv_obj_set_parent(t->zooms, w ? t->headrow : t->chart_panel);
    }
    if (lv_obj_get_parent(t->head) != (w ? t->headrow : t->page)) {
        lv_obj_set_parent(t->head, w ? t->headrow : t->page);
    }
    lv_obj_move_to_index(t->head, 1);
    lv_obj_move_to_index(t->zooms, w ? 2 : 1); /* tall: after the panel's title */
    if (w) {
        lv_obj_set_flex_grow(t->title, 0);
        lv_obj_set_width(t->title, LV_SIZE_CONTENT);
        lv_obj_set_width(t->head, 1);
        lv_obj_set_flex_grow(t->head, 1);
        lv_obj_set_width(t->zooms, LV_SIZE_CONTENT);
    } else {
        lv_obj_set_width(t->title, 1);
        lv_obj_set_flex_grow(t->title, 1);
        lv_obj_set_flex_grow(t->head, 0);
        lv_obj_set_width(t->head, LV_PCT(100));
        lv_obj_set_width(t->zooms, LV_PCT(100));
    }
    lv_obj_set_style_pad_column(t->headrow, w ? 16 : PSK_GAP, 0);
    beside(t->l, w);
    as_wide(t->cursor_row, w, STEP_W);
    as_wide(t->then_panel, w, 1);
    beside(t->then_panel, w);
    as_wide(t->facts, w, 1);
    as_wide(t->act, w, ACT_W);
    /* the steps beside the panel, level with its first line */
    lv_obj_set_style_margin_top(t->cursor_row, w ? 10 : 0, 0);
    beside(t->r, w);
    as_wide(t->evt_panel, w, 1);
    as_wide(t->r2, w, 1);
    lv_obj_set_style_pad_top(t->page, w ? PSK_PAGE_TOP_WIDE : 14, 0);
}

/* ---- painting ----------------------------------------------------------------------------------- */

static void chip_look(lv_obj_t *w, bool on)
{
    intptr_t want = on ? 2 : 1;

    if ((intptr_t)lv_obj_get_user_data(w) == want) {
        return;
    }
    lv_obj_set_user_data(w, (void *)want);
    lv_obj_remove_style(w, pos_style(on ? POS_STYLE_CHIP_OFF : POS_STYLE_CHIP_ACTIVE), 0);
    pos_style_add(w, on ? POS_STYLE_CHIP_ACTIVE : POS_STYLE_CHIP_OFF, 0);
}

/* A line with something to say, or not shown; `!` is the warning tone's. */
static void say(lv_obj_t *lb, const char *text)
{
    psk_set_hidden(lb, text[0] == '\0');
    if (text[0]) {
        psk_fit_words(lb, text);
        warn_tone(lb, text[0] == '!');
    }
}

static void lines(lv_obj_t *const *labels, unsigned max, char text[][PSK_REC_LINE], unsigned n)
{
    unsigned i;

    for (i = 0; i < max; i++) {
        say(labels[i], i < n ? text[i] : "");
    }
}

/* The chart at the size its columns and the panel give it, its ladder and
 * its axis. */
static void paint_chart(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    const struct psk_model *m = a->model;
    const struct psk_hist *h = m->have_hist ? &m->hist : NULL;
    struct psk_rec_view v = t->v;
    struct psk_rec_tick tick[PSK_REC_TICKS];
    int32_t band = a->wide ? BAND_WIDE : BAND;
    int32_t lh = lv_font_get_line_height(lv_obj_get_style_text_font(t->tick[0], LV_PART_MAIN));
    int32_t room = lv_obj_get_content_width(t->chart_panel) - SCALE_W;
    int32_t col_w;
    int32_t width;
    unsigned shown = 0;
    unsigned n;
    unsigned i;

    if (room <= 0) {
        lv_obj_update_layout(t->page);
        room = lv_obj_get_content_width(t->chart_panel) - SCALE_W;
    }
    if (h && h->head.cols) {
        /* what is drawn is what the helper answered, a moment after a zoom
         * the view before it: its axis goes with it */
        v.from_ms = h->head.from_ms;
        v.to_ms = h->head.to_ms;
        v.cols = h->head.cols;
        v.col_ms = (h->head.to_ms - h->head.from_ms) / h->head.cols;
    }
    col_w = v.cols ? room / (int32_t)v.cols : 0;
    col_w = col_w < 1 ? 1 : col_w;
    width = v.cols ? col_w * (int32_t)v.cols : room;
    lv_obj_set_size(t->chart, width, psk_tlgraph_height(band));
    lv_obj_set_height(t->chart_row, psk_tlgraph_height(band));
    psk_tlgraph_size(t->chart, col_w, band);
    psk_tlgraph_set(t->chart, h, psk_rec_now(m));
    for (i = 0; i < 3; i++) {
        /* beside the last column, inside the panel */
        int32_t w = pocketui_text_width(t->scale[i], scales[i].word);
        int32_t x = width + 6;

        x = x > room + SCALE_W - w ? room + SCALE_W - w : x;
        lv_obj_set_pos(t->scale[i], x, psk_tlgraph_rule_y(band, scales[i].bps) - lh / 2);
    }
    lv_obj_set_height(t->axis, lh);
    n = h && v.to_ms > v.from_ms
            ? psk_rec_ticks(&v, psk_rec_start_wall(m, t->name), a->wide ? TICKS_WIDE : TICKS, tick)
            : 0;
    for (i = 0; i < PSK_REC_TICKS; i++) {
        psk_set_hidden(t->tick[i], i >= n);
        if (i < n) {
            int32_t x = (int32_t)((uint64_t)(tick[i].at_ms - v.from_ms) * (uint64_t)width / (v.to_ms - v.from_ms));
            int32_t w;

            psk_text(t->tick[i], tick[i].text);
            w = pocketui_text_width(t->tick[i], tick[i].text);
            x -= w / 2;
            x = x < 0 ? 0 : x > width - w ? width - w : x;
            lv_obj_set_pos(t->tick[i], x, 0);
        }
    }
    /* the legend: what is in view, by word */
    n = h ? psk_rec_legend(h, psk_rec_now(m)) : 0;
    for (i = 0; i < PSK_RLEGENDS; i++) {
        psk_set_hidden(t->leg[i], !(n & (1u << i)));
    }
    for (i = 0; h && i < h->head.cols && i < PPC_HIST_COLS; i++) {
        unsigned c;

        for (c = 0; c < PPC_CLASS_COUNT; c++) {
            shown |= h->col[i].cls_bytes[c] ? 1u << c : 0u;
        }
    }
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        psk_set_hidden(t->cls_word[i], !(shown & (1u << i)));
    }
}

void psk_tlp_paint_moment(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    const struct psk_model *m = a->model;
    int64_t start = psk_rec_start_wall(m, t->name);
    struct psk_rec_sum s;
    char text[PSK_TL_THEN][PSK_REC_LINE];
    bool warn[PSK_TL_THEN];
    char b[PSK_REC_LINE];
    unsigned open;
    unsigned n;

    if (!psk_tlp_shown(a)) {
        return;
    }
    psk_set_hidden(t->cols, !m->have_hist);
    if (!m->have_hist) {
        return;
    }
    psk_tlgraph_select(t->chart, t->placed ? t->from_ms : 0, t->placed ? t->to_ms : 0);
    psk_rec_add_up(&m->hist, psk_rec_now(m), t->from_ms, t->to_ms, &s);
    psk_fit_words(t->when, psk_rec_stretch(start, t->from_ms, t->to_ms, b, sizeof(b)));
    psk_fit_words(t->into, psk_rec_into(start, t->from_ms, (int64_t)time(NULL), b, sizeof(b)));
    psk_text(t->state, psk_rec_state_word(s.state));
    psk_fit_words(t->state_text, psk_rec_state_text(s.state));
    n = psk_rec_then(&s, text, warn, PSK_TL_THEN);
    lines(t->then, PSK_TL_THEN, text, n);
    open = psk_rec_open_state(m, &s, t->opening || t->pending);
    psk_text(lv_obj_get_child(t->open, 0), psk_rec_word(t->opening ? PSK_REC_W_OPENING : PSK_REC_W_OPEN));
    psk_button_look(t->open, true, open == PSK_RO_CAN);
    if (t->opening) {
        psk_rec_reading(m->c.seen, b, sizeof(b));
    } else if (t->note_text[0]) {
        snprintf(b, sizeof(b), "%s", t->note_text);
    } else {
        psk_rec_open_note(open, &s, b, sizeof(b));
    }
    say(t->open_note, b);
}

/* An arrow that leads somewhere, or not now: dimmed, as a tab's word is. */
static void arrow_look(lv_obj_t *b, bool on)
{
    psk_button_look(b, false, on);
    lv_obj_set_style_opa(lv_obj_get_child(b, 0), on ? LV_OPA_COVER : LV_OPA_40, 0);
}

static void paint_events(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    const struct psk_model *m = a->model;
    int64_t start = psk_rec_start_wall(m, t->name);
    uint32_t total = m->have_hevts ? m->hevts.total : 0;
    uint32_t at = m->have_hist ? psk_rec_near(&m->hist, t->from_ms, t->to_ms) : UINT32_MAX;
    bool near = m->have_hevts && total == 0 && at != UINT32_MAX;
    struct psk_rec_sum s;
    char b[PSK_REC_LINE];
    unsigned i;

    memset(&s, 0, sizeof(s));
    if (m->have_hist) {
        psk_rec_add_up(&m->hist, psk_rec_now(m), t->from_ms, t->to_ms, &s);
    }
    psk_fit_words(t->evt_head, psk_rec_evts_head(m, t->evt_first, PSK_TL_EVTS, s.events, b, sizeof(b)));
    for (i = 0; i < PSK_TL_EVTS; i++) {
        bool on = m->have_hevts && i < m->hevts.n;
        struct psk_rec_evt v;
        const char *why = "";
        bool can;

        psk_set_hidden(t->evt[i], !on);
        if (!on) {
            continue;
        }
        psk_rec_evt_line(&m->hevts.e[i], start, &v);
        can = psk_rec_evt_way(m, &m->hevts.e[i], t->src == PSK_TL_SESSION, &why) != PSK_RW_NONE && !t->opening;
        snprintf(b, sizeof(b), "%s%s%s", v.sub, v.sub[0] && why[0] ? " \xc2\xb7 " : "", why);
        psk_fit_words(t->evt_when[i], v.head);
        warn_tone(t->evt_when[i], v.sev == PSK_SEV_WARN);
        psk_fit_words(t->evt_title[i], v.title);
        say(t->evt_sub[i], b);
        psk_set_hidden(t->evt_chev[i], !can);
        if (can != lv_obj_has_flag(t->evt[i], LV_OBJ_FLAG_CLICKABLE)) {
            if (can) {
                lv_obj_add_flag(t->evt[i], LV_OBJ_FLAG_CLICKABLE);
            } else {
                lv_obj_clear_flag(t->evt[i], LV_OBJ_FLAG_CLICKABLE);
            }
        }
    }
    psk_set_hidden(t->near, !near);
    if (near) {
        psk_fit_words(t->near_text, psk_rec_near_text(start, at, b, sizeof(b)));
    }
    psk_set_hidden(t->pager, total <= PSK_TL_EVTS);
    arrow_look(t->evt_prev, t->evt_first > 0);
    arrow_look(t->evt_next, t->evt_first + PSK_TL_EVTS < total);
}

static void paint_flows(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    const struct psk_model *m = a->model;
    char b[PSK_REC_LINE];
    unsigned i;

    psk_fit_words(t->flow_note, psk_rec_flows_note(m, t->to_ms, b, sizeof(b)));
    for (i = 0; i < PSK_TL_FLOWS; i++) {
        bool on = m->have_hflows && i < m->hflows.n;
        char l1[PSK_REC_LINE];
        char l2[PSK_REC_LINE];

        psk_set_hidden(t->flow[i], !on);
        if (!on) {
            continue;
        }
        psk_rec_flow_lines(&m->hflows.f[i], m->hflows.minutes, l1, sizeof(l1), l2, sizeof(l2));
        psk_class_bar_set(t->flow_bar[i], (int)psk_rec_flow_class(&m->hflows.f[i]));
        lv_obj_set_height(t->flow_bar[i], pocketui_role_line_height(POS_STYLE_ROW_TITLE) +
                                              pocketui_role_line_height(POS_STYLE_CAPTION));
        psk_fit_words(t->flow_l1[i], l1);
        psk_fit_words(t->flow_l2[i], l2);
    }
}

void psk_tlp_paint_head(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    const struct psk_model *m = a->model;
    char text[PSK_TL_NOTES][PSK_REC_LINE];
    bool warn[PSK_TL_NOTES];
    char b[PSK_REC_LINE];
    unsigned n;

    if (!psk_tlp_shown(a)) {
        return;
    }
    psk_fit_words(t->head, psk_rec_tl_head(m, t->name, (int64_t)time(NULL), b, sizeof(b)));
    n = psk_rec_tl_notes(m, text, warn, PSK_TL_NOTES);
    lines(t->note, PSK_TL_NOTES, text, n);
    /* wide, the chart moves up where there is nothing to say over it */
    if (lv_obj_get_style_margin_top(t->chart_box, LV_PART_MAIN) != (a->wide && n == 0 ? 4 : 12)) {
        lv_obj_set_style_margin_top(t->chart_box, a->wide && n == 0 ? 4 : 12, 0);
    }
}

void psk_tlp_paint(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    unsigned zooms = psk_rec_zooms(psk_tl_dur(a));
    char b[PSK_REC_TEXT];
    unsigned i;

    if (!psk_tlp_shown(a)) {
        return;
    }
    t->line_h = pocketui_role_line_height(POS_STYLE_VALUE);
    psk_tlp_paint_head(a);
    for (i = 0; i < PSK_RZOOMS; i++) {
        psk_set_hidden(t->zoom[i], !(zooms & (1u << i)));
        chip_look(t->zoom_word[i], i == t->v.zoom);
    }
    psk_set_hidden(t->zooms, zooms == 1u); /* a short one has its whole length alone */
    paint_chart(a);
    psk_tlp_paint_moment(a);
    paint_events(a);
    paint_flows(a);
    psk_fit_words(t->limits, psk_rec_limits(b, sizeof(b)));
}
