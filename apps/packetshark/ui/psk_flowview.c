/*
 * PacketShark's FLOWS tab and a flow's sheet (protocol 12;
 * docs/apps/packetshark/FLOW.md §5, DS §59.15): who talks to
 * whom, how much, how fast, over what, since when, and which packets prove
 * it - for a technician at a wired jack, passively.
 *
 *   TRAFFIC MAP    the active flows large and the rate now, a line of
 *                  totals, the map (ui/psk_flowmap.c): up to eight of the
 *                  busiest addresses around this device, each a finger's
 *                  target that filters the list to it; what the map shows
 *                  in words, and the protocols its lines are drawn in;
 *                  EXPAND, the same map over the whole body, every
 *                  address whole
 *   segments       CONVERSATIONS | TALKERS | SERVICES, 56 px each
 *   CONVERSATIONS  sort and filter chips, the address the list is held
 *                  to, a row per flow (64 px, its protocol's bar, its two
 *                  ends and service, its figures), pages of 24
 *   TALKERS        addresses ranked, bytes out and in as two bars; a tap
 *                  is that address's conversations
 *   SERVICES       a share bar per service, each INFERRED
 *   WHAT THIS CAN AND CANNOT TELL
 * Wide: the map and the segments in the left column (528 px), the list or
 * a flow's sheet beside them. Every word comes from psk_flow.c, where it is
 * tested; the page adds headings. A label is written only when its text
 * changes.
 *
 * It is a page, not a sheet: the tabs, the state and the capture's buttons
 * stay (ADR-016 rule 13). Its lists are asked for once a second while it or
 * a flow's sheet shows, never otherwise (psk_app.c). It waits on a screen of
 * its own, never loaded, while it does not show (psk_flows_place), as PORT
 * does: a capture that never opens FLOWS pays nothing for its objects.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"
#include "psk_flow.h"

#include <stdio.h>
#include <string.h>

#define DOT " \xc2\xb7 "
#define TARGET POCKETUI_TOUCH_MIN
/* A map label's widest in the panel, beside a circle and on the map's axis,
 * where nothing is beside it. A longer address is cut at its front: its end
 * is what tells two hosts of one network apart. */
#define LABEL_MAX_W 200
#define LABEL_MAX_AXIS_W 240
#define FULL_LINE 20 /* the full screen: characters of an address on one line, whole groups */
#define FULL_LINES 3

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

static lv_obj_t *bubbling(lv_obj_t *o)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_EVENT_BUBBLE);
    return o;
}

static lv_obj_t *chevron(lv_obj_t *parent)
{
    lv_obj_t *c = pocketui_label(parent, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);

    pos_style_add(c, POS_STYLE_ACCENT_TEXT, 0);
    return bubbling(c);
}

static void tappable(lv_obj_t *o, lv_event_cb_t cb, struct psk_app *a, int index)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    pos_style_add(o, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_user_data(o, (void *)(intptr_t)index);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, a);
}

static void clickable(lv_obj_t *o, bool on)
{
    if (on != lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) {
        if (on) {
            lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
        }
    }
}

/* A row of a list: 64 px at least, a line under it, its text in a column
 * that takes the rest and holds the target's height (this LVGL places a
 * row's items by its content's height, not by a min_height above it). */
static lv_obj_t *list_row(lv_obj_t *parent, lv_obj_t **row_out, lv_event_cb_t cb, struct psk_app *a, int index)
{
    lv_obj_t *r = row(parent, 10);
    lv_obj_t *left;

    lv_obj_set_style_min_height(r, PSK_FL_ROW_H, 0);
    lv_obj_set_style_pad_hor(r, 8, 0);
    lv_obj_set_style_pad_ver(r, 6, 0);
    lv_obj_set_style_radius(r, POCKETUI_RADIUS, 0);
    pos_style_add(r, POS_STYLE_DIVIDER, 0);
    if (cb) {
        tappable(r, cb, a, index);
    }
    left = column(r, 2);
    lv_obj_set_width(left, 1);
    lv_obj_set_flex_grow(left, 1);
    lv_obj_set_style_min_height(left, PSK_FL_ROW_H - 12, 0);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    bubbling(left);
    *row_out = r;
    return left;
}

/* A slab to tap: its words and a chevron, a finger's target high. */
static lv_obj_t *slab(lv_obj_t *parent, lv_obj_t **slab_out, lv_event_cb_t cb, struct psk_app *a, int index)
{
    lv_obj_t *r = row(parent, 10);
    lv_obj_t *left;

    pos_style_add(r, POS_STYLE_SLAB, 0);
    lv_obj_set_style_radius(r, POCKETUI_RADIUS, 0);
    lv_obj_set_style_min_height(r, TARGET, 0);
    lv_obj_set_style_pad_hor(r, 12, 0);
    lv_obj_set_style_pad_ver(r, 6, 0);
    tappable(r, cb, a, index);
    left = column(r, 2);
    lv_obj_set_width(left, 1);
    lv_obj_set_flex_grow(left, 1);
    lv_obj_set_style_min_height(left, TARGET - 12, 0);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    bubbling(left);
    chevron(r);
    *slab_out = r;
    return left;
}

static lv_obj_t *panel(lv_obj_t *parent, const char *title)
{
    lv_obj_t *p = psk_panel(parent, title);

    lv_obj_set_style_pad_hor(p, 14, 0);
    lv_obj_set_style_pad_top(p, 22, 0);
    lv_obj_set_style_pad_bottom(p, 14, 0);
    return p;
}

/* A 3 px bar whose width is a share, drawn in a hue (psk_class_bar). */
static lv_obj_t *share_bar(lv_obj_t *parent, int cls, int32_t h)
{
    lv_obj_t *b = psk_class_bar(parent);

    lv_obj_set_size(b, 2, h);
    psk_class_bar_set(b, cls);
    return bubbling(b);
}

static void share_set(lv_obj_t *bar, uint64_t v, uint64_t max)
{
    int32_t pct = max ? (int32_t)((v * 100u + max - 1u) / max) : 0;

    if (v && pct < 1) {
        pct = 1;
    }
    psk_set_hidden(bar, v == 0);
    if (v && lv_obj_get_style_width(bar, LV_PART_MAIN) != LV_PCT(pct)) {
        lv_obj_set_width(bar, LV_PCT(pct));
    }
}

static int index_of(lv_event_t *e)
{
    return (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
}

/* A line in parts (psk_flow.h) on a wrapping label: joined with their
 * separator, a new line where the next part does not fit the label's width,
 * so no figure is broken across lines (DS §46.5). Before the label has been
 * laid out, one line, which the next paint fits. */
static void fit_parts(lv_obj_t *lb, const struct psk_flow_parts *ps)
{
    char b[PSK_FLOW_PARTS * (PSK_FLOW_PART + 8)];
    int32_t room = lv_obj_get_content_width(lb);
    int32_t used = 0;
    int32_t sep = room > 0 ? pocketui_text_width(lb, ps->sep) : 0;
    size_t o = 0;
    unsigned i;

    b[0] = '\0';
    for (i = 0; i < ps->n && o + 1 < sizeof(b); i++) {
        int32_t w = room > 0 ? pocketui_text_width(lb, ps->p[i]) : 0;
        int k;

        if (i && room > 0 && used + sep + w > room) {
            /* a new line: the separator's dot is left out, the line break says it */
            k = snprintf(b + o, sizeof(b) - o, "\n%s", ps->p[i]);
            used = w;
        } else {
            k = snprintf(b + o, sizeof(b) - o, "%s%s", i ? ps->sep : "", ps->p[i]);
            used += (i ? sep : 0) + w;
        }
        o = k > 0 && (size_t)k < sizeof(b) - o ? o + (size_t)k : sizeof(b) - 1;
    }
    psk_text(lb, b);
}

/* ---- events -------------------------------------------------------------------------------- */

/* A node, a conversation or a talker pressed: what it shows now is what its
 * tap opens, though a new answer orders them again before the finger lifts. */
static void on_press(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    struct psk_flowui *f = &a->fl;
    lv_obj_t *t = lv_event_get_current_target(e);
    const struct psk_model *m = a->model;
    int i = index_of(e);

    f->press_obj = NULL;
    if (lv_event_get_code(e) != LV_EVENT_PRESSED || i < 0) {
        return;
    }
    if (i < PSK_MAP_NODES && t == f->node[i] && f->node_addr[i][0]) {
        snprintf(f->press_addr, sizeof(f->press_addr), "%s", f->node_addr[i]);
        f->press_obj = t;
    } else if ((unsigned)i < PSK_FL_ROWS && t == f->row[i] && (uint32_t)i < m->flows.nrows &&
               m->flows.row[i].id == f->row_id[i]) {
        f->press_row = m->flows.row[i];
        f->press_obj = t;
    } else if ((unsigned)i < PSK_FL_TALK && t == f->trow[i] && (uint32_t)i < m->talk.n) {
        snprintf(f->press_addr, sizeof(f->press_addr), "%s", m->talk.t[i].ip);
        f->press_obj = t;
    }
}

static void pressing(lv_obj_t *o, struct psk_app *a)
{
    lv_obj_add_event_cb(o, on_press, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(o, on_press, LV_EVENT_PRESS_LOST, a);
}

/* Whether this tap is on what was pressed (and the press is used once). */
static bool pressed_here(struct psk_app *a, lv_event_t *e)
{
    bool here = a->fl.press_obj && a->fl.press_obj == lv_event_get_current_target(e);

    a->fl.press_obj = NULL;
    return here;
}

static void on_node(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = index_of(e);
    const char *t;

    if (i < 0 || i >= PSK_MAP_NODES) {
        return;
    }
    /* the address whole (a dotted label's text is cut), as it was pressed */
    t = pressed_here(a, e) ? a->fl.press_addr : a->fl.node_addr[i];
    if (t[0]) {
        char host[PPC_ADDR_TEXT];
        bool full = psk_fm_shown(a);

        snprintf(host, sizeof(host), "%s", t);
        psk_fm_show(a, false); /* from the full screen: to the list it is held to */
        psk_flows_host(a, host);
        if (full && a->fl_host[0]) {
            lv_obj_update_layout(a->page[PSK_TAB_FLOWS]);
            lv_obj_scroll_to_view_recursive(a->fl.only, LV_ANIM_OFF);
        }
    }
}

static void on_full(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    psk_fm_show(a, !psk_fm_shown(a));
}

static void on_seg(lv_event_t *e)
{
    psk_flows_seg(lv_event_get_user_data(e), (unsigned)index_of(e));
}

static void on_sort(lv_event_t *e)
{
    psk_flows_sort(lv_event_get_user_data(e), (unsigned)index_of(e));
}

static void on_filt(lv_event_t *e)
{
    psk_flows_filt(lv_event_get_user_data(e), (unsigned)index_of(e));
}

static void on_only(lv_event_t *e)
{
    psk_flows_host(lv_event_get_user_data(e), "");
}

static void on_row(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = index_of(e);
    const struct psk_flow_page *p = &a->model->flows;

    if (pressed_here(a, e)) {
        struct ppc_evt_flow_row r = a->fl.press_row;

        psk_flow_open(a, r.id, &r);
        return;
    }
    if (i < 0 || (uint32_t)i >= p->nrows || p->row[i].id != a->fl.row_id[i]) {
        return;
    }
    psk_flow_open(a, p->row[i].id, &p->row[i]);
}

/* (A button's user data is its look, psk_button_look: a callback each.) */
static void on_prev(lv_event_t *e)
{
    psk_flows_page(lv_event_get_user_data(e), -1);
}

static void on_next(lv_event_t *e)
{
    psk_flows_page(lv_event_get_user_data(e), 1);
}

static void on_talker(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = index_of(e);
    char host[PPC_ADDR_TEXT];

    if (pressed_here(a, e)) {
        snprintf(host, sizeof(host), "%s", a->fl.press_addr);
        psk_flows_host(a, host);
    } else if (i >= 0 && (uint32_t)i < a->model->talk.n) {
        snprintf(host, sizeof(host), "%s", a->model->talk.t[i].ip);
        psk_flows_host(a, host);
    }
}

/* ---- building the page --------------------------------------------------------------------- */

static void build_hero(struct psk_app *a, lv_obj_t *parent)
{
    struct psk_flowui *f = &a->fl;
    lv_obj_t *p = panel(parent, "TRAFFIC MAP");
    lv_obj_t *head;
    lv_obj_t *cell;
    lv_obj_t *foot;
    unsigned i;

    f->hero = p;
    lv_obj_set_style_pad_row(p, 8, 0);
    /* The one large thing: how many conversations are going on now. */
    head = row(p, 16);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    cell = column(head, 0);
    lv_obj_set_width(cell, LV_SIZE_CONTENT);
    f->active = pocketui_label(cell, "0", POS_STYLE_HERO_40);
    f->active_cap = pocketui_label(cell, "", POS_STYLE_CAPTION);
    cell = column(head, 0);
    lv_obj_set_width(cell, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    f->rate = pocketui_label(cell, "", POS_STYLE_TITLE);
    f->rate_cap = pocketui_label(cell, "", POS_STYLE_CAPTION);
    foot = row(p, 12);
    f->line = wrapping(foot, POS_STYLE_CAPTION);
    lv_obj_set_width(f->line, 1);
    lv_obj_set_flex_grow(f->line, 1);
    f->full_btn = psk_button(foot, "EXPAND", false, on_full, a);
    lv_obj_set_size(f->full_btn, LV_SIZE_CONTENT, TARGET);
    lv_obj_set_style_min_width(f->full_btn, 96, 0);
    lv_obj_set_style_pad_hor(f->full_btn, 14, 0);
    /* The map, and its nodes' targets and labels laid over it. */
    f->mapbox = column(p, 8);
    f->map = psk_flowmap_create(f->mapbox);
    lv_obj_set_size(f->map, LV_PCT(100), PSK_FL_MAP_H);
    for (i = 0; i < PSK_MAP_NODES; i++) {
        lv_obj_t *n = psk_box(f->map);
        lv_obj_t *lb = pocketui_label(f->map, "", POS_STYLE_SCREEN);

        lv_obj_set_size(n, TARGET, TARGET);
        lv_obj_set_style_radius(n, LV_RADIUS_CIRCLE, 0);
        lv_obj_add_flag(n, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(n, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        /* Pressed, the target shows the focus outline round its circle. */
        pos_style_add(n, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(n, LV_OPA_TRANSP, LV_STATE_PRESSED);
        lv_obj_set_user_data(n, (void *)(intptr_t)i);
        lv_obj_add_event_cb(n, on_node, LV_EVENT_CLICKED, a);
        pressing(n, a);
        /* An address on the screen's own fill, so a line stops at it (as a
         * panel's title on its hairline). */
        pos_style_add(lb, POS_STYLE_CAPTION, 0);
        lv_obj_set_style_pad_hor(lb, 4, 0);
        lv_label_set_long_mode(lb, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        f->node[i] = n;
        f->node_label[i] = lb;
        lv_obj_add_flag(n, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lb, LV_OBJ_FLAG_HIDDEN);
    }
    foot = row(f->mapbox, 12);
    cell = column(foot, 8);
    lv_obj_set_width(cell, 1);
    lv_obj_set_flex_grow(cell, 1);
    f->map_cap = wrapping(cell, POS_STYLE_CAPTION);
    f->full_close = psk_button(foot, "CLOSE", false, on_full, a);
    lv_obj_set_size(f->full_close, 120, TARGET);
    lv_obj_add_flag(f->full_close, LV_OBJ_FLAG_HIDDEN);
    f->legend = row(cell, 14);
    lv_obj_set_flex_flow(f->legend, LV_FLEX_FLOW_ROW_WRAP);
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        int hue = psk_class_hue(i);

        f->legend_word[i] = pocketui_label(f->legend, psk_class_word(i), POS_STYLE_CAPTION);
        if (hue >= 0) {
            lv_obj_add_style(f->legend_word[i], pos_style_identity((unsigned)hue), 0);
        }
        lv_obj_add_flag(f->legend_word[i], LV_OBJ_FLAG_HIDDEN);
    }
}

/* CONVERSATIONS, TALKERS, SERVICES: three faces sharing the row by their
 * words (CONVERSATIONS keeps its word at Large), 56 px high. */
static void build_segs(struct psk_app *a, lv_obj_t *parent)
{
    static const char *const word[PSK_FSEGS] = { "CONVERSATIONS", "TALKERS", "SERVICES" };
    struct psk_flowui *f = &a->fl;
    unsigned i;

    f->segs = row(parent, PSK_GAP);
    lv_obj_set_height(f->segs, PSK_FL_SEG_H + 6);
    /* Room for the chosen face's outline, drawn outside it. */
    lv_obj_set_style_pad_all(f->segs, 3, 0);
    for (i = 0; i < PSK_FSEGS; i++) {
        lv_obj_t *s = psk_box(f->segs);

        lv_obj_set_height(s, PSK_FL_SEG_H);
        lv_obj_set_width(s, 1);
        lv_obj_set_flex_grow(s, (uint8_t)strlen(word[i]));
        pos_style_add(s, POS_STYLE_BUTTON_SECONDARY, 0);
        lv_obj_set_style_pad_all(s, 0, 0);
        tappable(s, on_seg, a, (int)i);
        f->seg_label[i] = pocketui_label(s, word[i], POS_STYLE_BUTTON_LABEL);
        lv_obj_center(f->seg_label[i]);
        f->seg[i] = s;
    }
}

/* A chip (DS §9, 36 px) in a holder that is its target, as PORT's. */
static lv_obj_t *chip_holder(lv_obj_t *parent, const char *word, lv_obj_t **chip_out, lv_event_cb_t cb,
                             struct psk_app *a, int index)
{
    lv_obj_t *h = psk_box(parent);
    lv_obj_t *c;

    lv_obj_set_size(h, LV_SIZE_CONTENT, TARGET);
    lv_obj_set_style_min_width(h, TARGET, 0);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_radius(h, POCKETUI_RADIUS, 0);
    tappable(h, cb, a, index);
    c = pocketui_label(h, word, POS_STYLE_CHIP);
    pos_style_add(c, POS_STYLE_CHIP_OFF, 0);
    lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_CENTER, 0);
    bubbling(c);
    *chip_out = c;
    return h;
}

static lv_obj_t *chip_row(lv_obj_t *parent, const char *caption)
{
    lv_obj_t *r = row(parent, PSK_GAP);

    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(r, 0, 0);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_min_width(pocketui_label(r, caption, POS_STYLE_CAPTION), 52, 0);
    return r;
}

static void build_conv(struct psk_app *a, lv_obj_t *parent)
{
    struct psk_flowui *f = &a->fl;
    lv_obj_t *left;
    unsigned i;

    f->conv = column(parent, 6);
    f->sorts = chip_row(f->conv, "SORT");
    for (i = 0; i < PSK_FSORTS; i++) {
        f->sort[i] = chip_holder(f->sorts, psk_flow_sort_word(i), &f->sort_word[i], on_sort, a, (int)i);
    }
    f->filts = chip_row(f->conv, "SHOW");
    for (i = 0; i < PSK_FFILTS; i++) {
        f->filt[i] = chip_holder(f->filts, psk_flow_filt_word(i), &f->filt_word[i], on_filt, a, (int)i);
    }
    f->sort_lit = -1;
    f->filt_lit = -1;
    /* The address the list is held to (a node, a talker, a way in): a slab
     * that lets it go. */
    left = slab(f->conv, &f->only, on_only, a, 0);
    lv_obj_set_style_margin_top(f->only, 4, 0);
    f->only_text = bubbling(wrapping(left, POS_STYLE_VALUE));
    psk_text(lv_obj_get_child(f->only, 1), LV_SYMBOL_CLOSE);
    lv_obj_add_flag(f->only, LV_OBJ_FLAG_HIDDEN);
    f->list_none = wrapping(f->conv, POS_STYLE_TEXT_SECONDARY);
    lv_obj_set_style_pad_ver(f->list_none, 12, 0);
    {
        lv_obj_t *list = column(f->conv, 0);

        lv_obj_set_style_margin_top(list, 4, 0);
        for (i = 0; i < PSK_FL_ROWS; i++) {
            lv_obj_t *r;
            lv_obj_t *col;

            col = list_row(list, &r, on_row, a, (int)i);
            f->row_bar[i] = bubbling(psk_class_bar(r));
            lv_obj_set_height(f->row_bar[i], PSK_FL_ROW_H - 20);
            lv_obj_move_to_index(f->row_bar[i], 0);
            f->row_title[i] = bubbling(wrapping(col, POS_STYLE_ROW_TITLE));
            f->row_fig[i] = bubbling(wrapping(col, POS_STYLE_CAPTION));
            chevron(r);
            f->row[i] = r;
            pressing(r, a);
            lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
        }
    }
    /* Pages of 24, as the helper answers them. */
    f->pager = row(f->conv, PSK_GAP);
    lv_obj_set_style_margin_top(f->pager, 6, 0);
    f->prev = psk_button(f->pager, LV_SYMBOL_LEFT, false, on_prev, a);
    lv_obj_set_size(f->prev, 88, TARGET);
    f->page_text = pocketui_label(f->pager, "", POS_STYLE_CAPTION);
    lv_obj_set_width(f->page_text, 1);
    lv_obj_set_flex_grow(f->page_text, 1);
    lv_obj_set_style_text_align(f->page_text, LV_TEXT_ALIGN_CENTER, 0);
    f->next = psk_button(f->pager, LV_SYMBOL_RIGHT, false, on_next, a);
    lv_obj_set_size(f->next, 88, TARGET);
    lv_obj_add_flag(f->pager, LV_OBJ_FLAG_HIDDEN);
}

static void build_talk(struct psk_app *a, lv_obj_t *parent)
{
    struct psk_flowui *f = &a->fl;
    unsigned i;

    f->talk = panel(parent, "TALKERS" DOT "BYTES OUT AND IN");
    lv_obj_set_style_pad_row(f->talk, 0, 0);
    f->talk_none = wrapping(f->talk, POS_STYLE_TEXT_SECONDARY);
    for (i = 0; i < PSK_FL_TALK; i++) {
        lv_obj_t *r;
        lv_obj_t *col = list_row(f->talk, &r, on_talker, a, (int)i);

        f->trow_l1[i] = bubbling(wrapping(col, POS_STYLE_ROW_TITLE));
        /* OUT in the accent, IN in the secondary text, one over the other. */
        f->trow_out[i] = bubbling(psk_box(col));
        pos_style_add(f->trow_out[i], POS_STYLE_BUTTON_PRIMARY, 0);
        lv_obj_set_style_radius(f->trow_out[i], 0, 0);
        lv_obj_set_size(f->trow_out[i], 2, 3);
        f->trow_in[i] = share_bar(col, PPC_CLASS_OTHER, 3);
        f->trow_l2[i] = bubbling(wrapping(col, POS_STYLE_CAPTION));
        chevron(r);
        f->trow[i] = r;
        pressing(r, a);
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(f->talk, LV_OBJ_FLAG_HIDDEN);
}

static void build_svc(struct psk_app *a, lv_obj_t *parent)
{
    struct psk_flowui *f = &a->fl;
    unsigned i;

    f->svc = panel(parent, "SERVICES" DOT "INFERRED FROM PORTS");
    lv_obj_set_style_pad_row(f->svc, 0, 0);
    f->svc_none = wrapping(f->svc, POS_STYLE_TEXT_SECONDARY);
    for (i = 0; i < PSK_FL_SVC; i++) {
        lv_obj_t *r;
        lv_obj_t *col = list_row(f->svc, &r, NULL, a, (int)i);
        lv_obj_t *top = row(col, 10);

        lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        f->srow_l1[i] = pocketui_label(top, "", POS_STYLE_ROW_TITLE);
        f->srow_tag[i] = pocketui_label(top, psk_flow_kind_word(PSK_TAG_INFERRED), POS_STYLE_CAPTION);
        f->srow_bar[i] = psk_box(col);
        pos_style_add(f->srow_bar[i], POS_STYLE_BUTTON_PRIMARY, 0);
        lv_obj_set_style_radius(f->srow_bar[i], 0, 0);
        lv_obj_set_size(f->srow_bar[i], 2, 3);
        f->srow_l2[i] = wrapping(col, POS_STYLE_CAPTION);
        f->srow[i] = r;
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(f->svc, LV_OBJ_FLAG_HIDDEN);
}

void psk_flows_build(struct psk_app *a, lv_obj_t *page)
{
    struct psk_flowui *f = &a->fl;
    lv_obj_t *p;

    f->empty = wrapping(page, POS_STYLE_TEXT_SECONDARY);
    psk_text(f->empty, "No capture. Start one on LIVE: who talks to whom, how much and over what appear here.");
    lv_obj_add_flag(f->empty, LV_OBJ_FLAG_HIDDEN);
    f->cols = column(page, PSK_PANEL_GAP);
    psk_titles_out(f->cols);
    /* The map and its segments closer together than panels are: the
     * segments choose what the right column (or the rest) lists. */
    f->l = column(f->cols, 12);
    f->r = column(f->cols, PSK_PANEL_GAP);
    psk_titles_out(f->l);
    psk_titles_out(f->r);
    build_hero(a, f->l);
    build_segs(a, f->l);
    build_conv(a, f->r);
    build_talk(a, f->r);
    build_svc(a, f->r);
    p = panel(f->r, "WHAT THIS CAN AND CANNOT TELL");
    lv_obj_set_style_pad_top(p, 18, 0);
    f->limits = wrapping(p, POS_STYLE_TEXT_SECONDARY);
    f->line_h = -1;
    f->paint_s = -1;

    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    /* Off the active screen until it shows. */
    f->park = lv_obj_create(NULL);
    lv_obj_remove_style_all(f->park);
    lv_obj_set_parent(page, f->park);
}

/* Where the map is: in its panel, or filling the full screen over its foot. */
static void fm_place(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    bool on = psk_fm_shown(a);
    bool w = a->wide;

    if (f->full) {
        /* Wide, at the display's top edge: clear of its corners, as the top row. */
        lv_obj_set_style_pad_left(f->full_head, w ? a->top_inset_l : 0, 0);
        lv_obj_set_style_pad_right(f->full_head, w ? a->top_inset_r : 0, 0);
        lv_obj_set_flex_flow(f->full_head, w ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(f->full_head, LV_FLEX_ALIGN_START, w ? LV_FLEX_ALIGN_CENTER : LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_START);
        lv_obj_set_width(f->full_line, w ? 1 : LV_PCT(100));
        lv_obj_set_flex_grow(f->full_line, w ? 1 : 0);
    }
    lv_obj_set_flex_grow(f->mapbox, on ? 1 : 0);
    lv_obj_set_height(f->mapbox, on ? 1 : LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(f->map, on ? 1 : 0);
    lv_obj_set_height(f->map, on ? 1 : w ? PSK_FL_MAP_H_WIDE : PSK_FL_MAP_H);
    f->line_h = -1; /* the labels are placed again */
}

bool psk_fm_shown(const struct psk_app *a)
{
    return a->fl.full && !lv_obj_has_flag(a->fl.full, LV_OBJ_FLAG_HIDDEN);
}

void psk_fm_show(struct psk_app *a, bool on)
{
    struct psk_flowui *f = &a->fl;

    if (!f->full || on == psk_fm_shown(a) || (on && (!psk_flows_shown(a) || !psk_capture_present(a)))) {
        return;
    }
    f->press_obj = NULL;
    lv_obj_set_parent(f->mapbox, on ? f->full : f->hero);
    psk_set_hidden(f->full, !on);
    psk_set_hidden(f->full_close, !on);
    fm_place(a);
    if (on) {
        lv_obj_move_foreground(f->full);
    }
    psk_flows_paint(a);
}

static void build_full(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;

    f->full = psk_box(a->frame);
    lv_obj_add_flag(f->full, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(f->full, LV_OBJ_FLAG_CLICKABLE); /* takes taps meant for what is under it */
    pos_style_add(f->full, POS_STYLE_SCREEN, 0);
    lv_obj_set_size(f->full, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(f->full, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(f->full, 8, 0);
    lv_obj_set_style_pad_row(f->full, 8, 0);
    f->full_head = row(f->full, 16);
    pocketui_label(f->full_head, "Traffic map", POS_STYLE_TITLE);
    f->full_line = wrapping(f->full_head, POS_STYLE_CAPTION);
    lv_obj_add_flag(f->full, LV_OBJ_FLAG_HIDDEN);
}

/* Tall: one column. Wide: the map and the segments beside the list. The
 * same objects, moved (M9). */
void psk_flows_shape(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    bool w = a->wide;
    lv_obj_t *page = a->page[PSK_TAB_FLOWS];

    lv_obj_set_flex_flow(f->cols, w ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(f->cols, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(f->cols, PSK_PANEL_GAP, 0);
    if (w) {
        lv_obj_set_flex_grow(f->l, 0);
        lv_obj_set_width(f->l, PSK_LIVE_LEFT_W);
        lv_obj_set_width(f->r, 1);
        lv_obj_set_flex_grow(f->r, 1);
    } else {
        lv_obj_set_flex_grow(f->l, 0);
        lv_obj_set_flex_grow(f->r, 0);
        lv_obj_set_width(f->l, LV_PCT(100));
        lv_obj_set_width(f->r, LV_PCT(100));
    }
    fm_place(a);
    lv_obj_set_style_pad_top(page, w ? PSK_PAGE_TOP_WIDE : 14, 0);
    f->line_h = -1; /* the map's labels are placed again */
    psk_fw_place(a);
}

void psk_flows_place(struct psk_app *a)
{
    lv_obj_t *fpage = a->page[PSK_TAB_FLOWS];
    bool shown = psk_flows_shown(a);
    lv_obj_t *home = shown ? a->content : a->fl.park;

    if (!fpage || !home) {
        return;
    }
    if (lv_obj_get_parent(fpage) != home) {
        lv_obj_set_parent(fpage, home);
    }
    psk_set_hidden(fpage, !shown);
}

void psk_flows_destroy(struct psk_app *a)
{
    if (a->fl.park) {
        lv_obj_delete(a->fl.park);
        a->fl.park = NULL;
    }
}

bool psk_flows_shown(const struct psk_app *a)
{
    return a->cur == PSK_TAB_FLOWS;
}

/* ---- painting the page ----------------------------------------------------------------------- */

static void chip_look(lv_obj_t *c, bool on)
{
    lv_obj_remove_style(c, pos_style(on ? POS_STYLE_CHIP_OFF : POS_STYLE_CHIP_ACTIVE), 0);
    pos_style_add(c, on ? POS_STYLE_CHIP_ACTIVE : POS_STYLE_CHIP_OFF, 0);
}

static void paint_hero(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    struct psk_flow_parts ps;
    const char *cap_active;
    const char *cap_rate;
    char active[32];
    char rate[32];
    char line[200];

    psk_flow_headline(a->model, active, sizeof(active), rate, sizeof(rate), line, sizeof(line));
    psk_flow_headline_captions(a->model, &cap_active, &cap_rate);
    psk_text(f->active, active);
    psk_text(f->active_cap, cap_active);
    psk_text(f->rate, rate);
    psk_text(f->rate_cap, cap_rate);
    psk_flow_headline_parts(a->model, &ps);
    fit_parts(f->line, &ps);
    if (psk_fm_shown(a)) {
        /* The capture's state stays on the screen (ADR-016 rule 13). */
        memset(&ps, 0, sizeof(ps));
        snprintf(ps.sep, sizeof(ps.sep), "%s", DOT);
        ps.n = 3;
        snprintf(ps.p[0], sizeof(ps.p[0]), "%s", lv_label_get_text(a->chip));
        snprintf(ps.p[1], sizeof(ps.p[1]), "%s %s", active, cap_active);
        snprintf(ps.p[2], sizeof(ps.p[2]), "%s %s", rate, cap_rate);
        fit_parts(f->full_line, &ps);
    }
}

/* The address as the panel's map has room for it: whole, or its end after
 * dots, from a whole group on ("...100.10": half a group would read as
 * another number). */
static void addr_tail(lv_obj_t *lb, const char *addr, int32_t room, char *b, size_t n)
{
    const char *p = addr;

    snprintf(b, n, "%s", addr);
    while (pocketui_text_width(lb, b) > room && (p = strpbrk(p, ".:")) != NULL) {
        p += strspn(p, ".:");
        snprintf(b, n, "...%s", p);
    }
}

/* The address whole on lines of at most FULL_LINE characters, broken only
 * after a colon: an IPv4 address on one, an IPv6 address on up to three. */
static unsigned addr_lines(const char *addr, char *b, size_t n)
{
    unsigned lines = 1;
    size_t o = 0;

    b[0] = '\0';
    while (*addr && o + 2 < n) {
        size_t take = strlen(addr);
        int k;

        if (take > FULL_LINE && lines < FULL_LINES) {
            for (take = FULL_LINE; take > 1 && addr[take - 1] != ':'; take--) {
            }
            take = take > 1 ? take : FULL_LINE;
        }
        k = snprintf(b + o, n - o, "%s%.*s", o ? "\n" : "", (int)take, addr);
        if (k < 0 || (size_t)k >= n - o) {
            break;
        }
        lines += o ? 1u : 0u;
        o += (size_t)k;
        addr += take;
    }
    return lines;
}

/* The widest of a text's lines. */
static int32_t lines_width(lv_obj_t *lb, const char *t)
{
    char one[PPC_ADDR_TEXT + 8];
    int32_t w = 0;

    while (*t) {
        size_t n = strcspn(t, "\n");
        int32_t x;

        snprintf(one, sizeof(one), "%.*s", (int)n, t);
        x = pocketui_text_width(lb, one);
        w = x > w ? x : w;
        t += n + (t[n] == '\n');
    }
    return w;
}

/* The page the map is drawn from: its own when the list asks another
 * question, else the list's. */
static const struct psk_flow_page *map_page(const struct psk_app *a)
{
    const struct psk_model *m = a->model;

    if (a->fl_map_apart) {
        return m->have_fmap ? &m->fmap : NULL;
    }
    return m->have_flows ? &m->flows : NULL;
}

static void paint_map(struct psk_app *a, bool relabel)
{
    struct psk_flowui *f = &a->fl;
    const struct psk_model *m = a->model;
    struct psk_flow_map mp;
    char cap[256];
    bool lit[PPC_CLASS_COUNT];
    int sel = -1;
    bool full = psk_fm_shown(a);
    unsigned tall = 1;
    unsigned i;

    psk_flow_map(map_page(a), m->have_talk ? &m->talk : NULL, a->wide && !full ? PSK_MAP_RING_WIDE : PSK_MAP_RING, &mp);
    for (i = 0; i < mp.nn; i++) {
        if (a->fl_host[0] && strcmp(mp.node[i].addr, a->fl_host) == 0) {
            sel = (int)i;
        }
    }
    for (i = 0; full && i < mp.nn; i++) {
        char t[PPC_ADDR_TEXT + 8];
        unsigned n = addr_lines(mp.node[i].addr, t, sizeof(t));

        tall = n > tall ? n : tall;
    }
    relabel = psk_flowmap_full(f->map, full, (int32_t)tall * pocketui_role_line_height(POS_STYLE_CAPTION)) || relabel;
    psk_set_hidden(f->map, mp.nn == 0);
    if (psk_flowmap_set(f->map, &mp, sel) || relabel) {
        int32_t w;
        int32_t x0;
        int32_t y0;
        int32_t r0;

        lv_obj_update_layout(f->map);
        w = lv_obj_get_width(f->map);
        psk_flowmap_node_at(f->map, 0, &x0, &y0, &r0);
        (void)r0;
        for (i = 0; i < PSK_MAP_NODES; i++) {
            bool on = i < mp.nn;
            int32_t x;
            int32_t y;
            int32_t r;
            int32_t lw;
            int32_t lh = pocketui_role_line_height(POS_STYLE_CAPTION);
            int32_t lo = 0;  /* the label keeps within these */
            int32_t hi = w;
            char t[PPC_ADDR_TEXT + 8];

            psk_set_hidden(f->node[i], !on);
            psk_set_hidden(f->node_label[i], !on);
            if (!on) {
                f->node_addr[i][0] = '\0';
                continue;
            }
            snprintf(f->node_addr[i], sizeof(f->node_addr[i]), "%s", mp.node[i].addr);
            psk_flowmap_node_at(f->map, i, &x, &y, &r);
            {
                int32_t d = 2 * r > TARGET ? 2 * r : TARGET; /* the whole circle, a finger's at least */

                lv_obj_set_size(f->node[i], d, d);
                lv_obj_set_pos(f->node[i], x - d / 2, y - d / 2);
            }
            /* As wide as its text, with 2 px for the face's last advance. */
            if (full) {
                lh *= (int32_t)addr_lines(mp.node[i].addr, t, sizeof(t));
                if (i && !a->wide) { /* two columns: half the width each */
                    lo = x < x0 ? 0 : w / 2 + 2;
                    hi = x < x0 ? w / 2 - 2 : w;
                }
            } else {
                if (x != x0) { /* clear of the target over or under the centre */
                    lo = x < x0 ? 0 : x0 + TARGET / 2 + 1;
                    hi = x < x0 ? x0 - TARGET / 2 - 1 : w;
                }
                addr_tail(f->node_label[i], mp.node[i].addr, (x == x0 ? LABEL_MAX_AXIS_W : LABEL_MAX_W) - 10, t,
                          sizeof(t));
            }
            psk_text(f->node_label[i], t);
            lw = lines_width(f->node_label[i], t) + 10;
            lv_obj_set_size(f->node_label[i], lw, lh);
            x -= lw / 2;
            if (x + lw > hi) {
                x = hi - lw;
            }
            if (x < lo) {
                x = lo;
            }
            /* On the node's outer side, clear of its lines and its target:
             * over a circle in the upper half and at the sides, so the
             * centre's own has its row alone; under the others. */
            r = r > TARGET / 2 - 4 ? r : TARGET / 2 - 4;
            lv_obj_set_pos(f->node_label[i], x, i && y <= y0 ? y - r - (y == y0 ? 2 : 4) - lh : y + r + 4);
        }
    }
    psk_text(f->map_cap, psk_flow_map_caption(m, &mp, cap, sizeof(cap)));
    /* The protocols the lines are drawn in, in their hues. */
    memset(lit, 0, sizeof(lit));
    for (i = 0; i < mp.ne; i++) {
        if (mp.edge[i].cls < PPC_CLASS_COUNT) {
            lit[mp.edge[i].cls] = true;
        }
    }
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        psk_set_hidden(f->legend_word[i], !lit[i]);
    }
}

static void paint_segs(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    unsigned i;

    for (i = 0; i < PSK_FSEGS; i++) {
        bool on = i == a->fl_seg;

        psk_style_on(f->seg[i], POS_STYLE_SELECTED, on, &f->seg_on[i]);
        psk_tone(f->seg_label[i], on ? (int)POS_STYLE_ACCENT_TEXT : -1, false);
    }
    psk_set_hidden(f->conv, a->fl_seg != PSK_FSEG_CONV);
    psk_set_hidden(f->talk, a->fl_seg != PSK_FSEG_TALK);
    psk_set_hidden(f->svc, a->fl_seg != PSK_FSEG_SVC);
}

static void paint_conv(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    const struct psk_model *m = a->model;
    const struct psk_flow_page *p = &m->flows;
    struct psk_flow_parts ps;
    char b[256];
    unsigned i;

    if (f->sort_lit != (int8_t)a->fl_sort) {
        for (i = 0; i < PSK_FSORTS; i++) {
            chip_look(f->sort_word[i], i == a->fl_sort);
        }
        f->sort_lit = (int8_t)a->fl_sort;
    }
    if (f->filt_lit != (int8_t)a->fl_filt) {
        for (i = 0; i < PSK_FFILTS; i++) {
            chip_look(f->filt_word[i], i == a->fl_filt);
        }
        f->filt_lit = (int8_t)a->fl_filt;
    }
    psk_set_hidden(f->only, !a->fl_host[0]);
    psk_text(f->only_text, a->fl_host);
    psk_flow_list_empty(m, a->fl_filt, a->fl_host, b, sizeof(b));
    psk_set_hidden(f->list_none, !b[0]);
    psk_text(f->list_none, b);
    for (i = 0; i < PSK_FL_ROWS; i++) {
        bool on = m->have_flows && i < p->nrows;

        psk_set_hidden(f->row[i], !on);
        if (!on) {
            f->row_id[i] = 0;
            continue;
        }
        f->row_id[i] = p->row[i].id;
        psk_class_bar_set(f->row_bar[i], (int)psk_flow_class(p->row[i].l4, p->row[i].service));
        psk_flow_title_parts(&p->row[i], &ps);
        fit_parts(f->row_title[i], &ps);
        psk_flow_figure_parts(&p->row[i], &ps);
        fit_parts(f->row_fig[i], &ps);
    }
    psk_set_hidden(f->pager, !m->have_flows || (p->head.offset == 0 && p->head.total <= p->nrows));
    psk_text(f->page_text, psk_flow_page_words(p, b, sizeof(b)));
    psk_button_look(f->prev, false, p->head.offset > 0);
    psk_button_look(f->next, false, (uint64_t)p->head.offset + p->nrows < p->head.total);
}

static void paint_talk(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    const struct psk_model *m = a->model;
    uint64_t max = psk_flow_talk_max(m);
    struct psk_flow_parts p1;
    struct psk_flow_parts p2;
    char l1[128];
    unsigned i;

    psk_flow_talk_empty(m, l1, sizeof(l1));
    psk_set_hidden(f->talk_none, !l1[0]);
    psk_text(f->talk_none, l1);
    for (i = 0; i < PSK_FL_TALK; i++) {
        const struct ppc_evt_flow_talker *t = &m->talk.t[i];
        bool on = m->have_talk && i < m->talk.n;

        psk_set_hidden(f->trow[i], !on);
        if (!on) {
            continue;
        }
        psk_flow_talker_parts(t, &p1, &p2);
        fit_parts(f->trow_l1[i], &p1);
        fit_parts(f->trow_l2[i], &p2);
        share_set(f->trow_out[i], t->bytes_out, max);
        share_set(f->trow_in[i], t->bytes_in, max);
    }
}

static void paint_svc(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    const struct psk_model *m = a->model;
    uint64_t max = 0;
    struct psk_flow_parts p2;
    char l1[64];
    char l2[128];
    unsigned i;

    psk_flow_svc_empty(m, l1, sizeof(l1));
    psk_set_hidden(f->svc_none, !l1[0]);
    psk_text(f->svc_none, l1);
    for (i = 0; m->have_svc && i < m->svc.n; i++) {
        max = m->svc.s[i].bytes > max ? m->svc.s[i].bytes : max;
    }
    for (i = 0; i < PSK_FL_SVC; i++) {
        bool on = m->have_svc && i < m->svc.n;

        psk_set_hidden(f->srow[i], !on);
        if (!on) {
            continue;
        }
        psk_flow_svc_lines(&m->svc.s[i], l1, sizeof(l1), l2, sizeof(l2));
        psk_text(f->srow_l1[i], l1);
        psk_text(f->srow_tag[i], psk_flow_kind_word(psk_flow_svc_kind(m->svc.s[i].service)));
        psk_flow_svc_parts(&m->svc.s[i], &p2);
        fit_parts(f->srow_l2[i], &p2);
        share_set(f->srow_bar[i], m->svc.s[i].bytes, max);
    }
}

void psk_flows_paint(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    char b[1400];
    bool present;
    bool relabel;

    if (!psk_flows_shown(a)) {
        return;
    }
    relabel = f->line_h != pocketui_role_line_height(POS_STYLE_VALUE);
    f->line_h = pocketui_role_line_height(POS_STYLE_VALUE);
    f->paint_s = (int64_t)(a->model->c.elapsed_ms / 1000u);
    /* No capture: the page says where its contents come from (R4). */
    present = psk_capture_present(a);
    psk_set_hidden(f->empty, present);
    psk_set_hidden(f->cols, !present);
    if (!present) {
        psk_fm_show(a, false);
        return;
    }
    paint_hero(a);
    paint_map(a, relabel);
    paint_segs(a);
    if (a->fl_seg == PSK_FSEG_CONV) {
        paint_conv(a);
    } else if (a->fl_seg == PSK_FSEG_TALK) {
        paint_talk(a);
    } else {
        paint_svc(a);
    }
    psk_text(f->limits, psk_flow_limits(a->model, (unsigned)a->cfilter, b, sizeof(b)));
}

/* ---- a flow's sheet ---------------------------------------------------------------------------- */

static void on_fw_close(lv_event_t *e)
{
    psk_flow_close(lv_event_get_user_data(e));
}

static void on_fw_go(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    const struct psk_flow_sheet *s = &a->fl.words;
    int i = index_of(e);

    switch (i) {
    case 0:
        psk_flow_packet(a, s->first_seq);
        break;
    case 1:
        psk_flow_packet(a, s->last_seq);
        break;
    case 2:
        psk_flow_packets(a);
        break;
    case 3:
        psk_flow_packet(a, s->name_seq);
        break;
    case 4:
        psk_export_flow(a);
        break;
    default:
        if (i >= 10 && i < 10 + PSK_FLOW_TL && s->tl[i - 10].seq) {
            psk_flow_packet(a, s->tl[i - 10].seq);
        }
        break;
    }
}

/* A line of the sheet with its kind over it (PORT's sheet, DS §59.14): the
 * kind and the heading in captions, the statement, why. */
static lv_obj_t *kind_block(lv_obj_t *parent, lv_obj_t **text, lv_obj_t **why)
{
    lv_obj_t *b = column(parent, 2);

    lv_obj_set_style_pad_ver(b, 8, 0);
    pos_style_add(b, POS_STYLE_DIVIDER, 0);
    pocketui_label(b, "", POS_STYLE_CAPTION); /* the kind and the heading */
    *text = wrapping(b, POS_STYLE_VALUE);
    *why = wrapping(b, POS_STYLE_CAPTION);
    return b;
}

void psk_fw_build(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    lv_obj_t *card;
    lv_obj_t *r;
    lv_obj_t *p;
    lv_obj_t *left;
    unsigned i;

    build_full(a);
    f->sheet = psk_box(a->frame);
    lv_obj_add_flag(f->sheet, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(f->sheet, LV_OBJ_FLAG_CLICKABLE);
    pos_style_add(f->sheet, POS_STYLE_SCREEN, 0);
    lv_obj_set_size(f->sheet, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(f->sheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(f->sheet, PSK_TAB_H + 14, 0);
    lv_obj_set_style_pad_bottom(f->sheet, 8, 0);
    lv_obj_add_flag(f->sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(f->sheet, LV_DIR_VER);

    card = pocketui_card(f->sheet);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(card, 8, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    f->s_title = wrapping(card, POS_STYLE_TITLE);
    f->s_sub = wrapping(card, POS_STYLE_CAPTION);
    f->s_wait = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    f->s_body = column(card, 8);

    /* The two ends: who began it, and how that is known. */
    r = row(f->s_body, PSK_GAP);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(r, PSK_GAP, 0); /* when ends_fit stacks them */
    for (i = 0; i < 2; i++) {
        lv_obj_t *s = column(r, 2);

        lv_obj_set_width(s, 1);
        lv_obj_set_flex_grow(s, 1);
        pos_style_add(s, POS_STYLE_SLAB, 0);
        lv_obj_set_style_radius(s, POCKETUI_RADIUS, 0);
        lv_obj_set_style_pad_all(s, 12, 0);
        lv_obj_set_style_pad_top(s, 8, 0);
        f->s_end_role[i] = wrapping(s, POS_STYLE_CAPTION);
        f->s_end_addr[i] = wrapping(s, POS_STYLE_VALUE);
        f->s_end_why[i] = wrapping(s, POS_STYLE_CAPTION);
        f->s_end[i] = s;
    }
    /* The service and the name, each with its kind. */
    f->s_svc = kind_block(f->s_body, &f->s_svc_text, &f->s_svc_why);
    left = slab(f->s_body, &f->s_name, on_fw_go, a, 3);
    lv_obj_set_style_pad_ver(f->s_name, 8, 0);
    bubbling(pocketui_label(left, "", POS_STYLE_CAPTION));
    f->s_name_text = bubbling(wrapping(left, POS_STYLE_VALUE));
    f->s_name_why = bubbling(wrapping(left, POS_STYLE_CAPTION));
    f->s_name_chev = lv_obj_get_child(f->s_name, 1);

    /* Each way: bytes and packets as two bars. */
    p = panel(f->s_body, "EACH WAY");
    lv_obj_set_style_margin_top(p, 14, 0);
    for (i = 0; i < 2; i++) {
        lv_obj_t *c = column(p, 4);

        f->s_dir_cap[i] = wrapping(c, POS_STYLE_CAPTION);
        f->s_dir_fig[i] = wrapping(c, POS_STYLE_VALUE);
        f->s_dir_bar[i] = share_bar(c, PPC_CLASS_OTHER, 6);
        f->s_pkt_bar[i] = share_bar(c, PPC_CLASS_OTHER, 3);
    }
    /* The last minute each way, while the helper follows it. */
    p = panel(f->s_body, "THE LAST MINUTE");
    lv_obj_set_style_margin_top(p, 14, 0);
    f->s_spark_panel = p;
    f->s_spark_cap = wrapping(p, POS_STYLE_CAPTION);
    for (i = 0; i < 2; i++) {
        f->s_spark_dir[i] = wrapping(p, POS_STYLE_CAPTION);
        lv_obj_set_style_margin_top(f->s_spark_dir[i], 6, 0);
        f->s_spark[i] = psk_spark_create(p);
    }
    /* TCP: the handshake and the end as their flags were seen. */
    p = panel(f->s_body, "TCP TIMELINE");
    lv_obj_set_style_margin_top(p, 14, 0);
    f->s_tl_panel = p;
    for (i = 0; i < PSK_FLOW_TL; i++) {
        left = slab(p, &f->s_tl[i], on_fw_go, a, 10 + (int)i);
        f->s_tl_text[i] = bubbling(wrapping(left, POS_STYLE_CAPTION));
        f->s_tl_chev[i] = lv_obj_get_child(f->s_tl[i], 1);
        lv_obj_add_flag(f->s_tl[i], LV_OBJ_FLAG_HIDDEN);
    }
    /* Ended, and how that is known; what kept its counts low; its marks. */
    f->s_state = kind_block(f->s_body, &f->s_state_why, &f->s_partial);
    lv_obj_set_style_margin_top(f->s_state, 6, 0);
    {
        lv_obj_t *why;

        kind_block(f->s_body, &f->s_marks, &why);
        lv_obj_delete(why);
    }
    /* The evidence: its first and last packet, and all of them. */
    p = panel(f->s_body, "EVIDENCE");
    lv_obj_set_style_margin_top(p, 14, 0);
    lv_obj_set_style_pad_row(p, PSK_GAP, 0);
    left = slab(p, &f->s_first, on_fw_go, a, 0);
    bubbling(pocketui_label(left, "FIRST PACKET", POS_STYLE_ROW_TITLE));
    f->s_first_text = bubbling(wrapping(left, POS_STYLE_CAPTION));
    left = slab(p, &f->s_last, on_fw_go, a, 1);
    bubbling(pocketui_label(left, "LAST PACKET", POS_STYLE_ROW_TITLE));
    f->s_last_text = bubbling(wrapping(left, POS_STYLE_CAPTION));
    left = slab(p, &f->s_all, on_fw_go, a, 2);
    bubbling(pocketui_label(left, "ALL ITS PACKETS", POS_STYLE_ROW_TITLE));
    f->s_all_text = bubbling(wrapping(left, POS_STYLE_CAPTION));
    /* EVIDENCE OUT: EXPORT… this flow, once the capture has stopped */
    left = slab(p, &f->s_export, on_fw_go, a, 4);
    f->s_export_title = bubbling(pocketui_label(left, psk_xo_entry_title(), POS_STYLE_ROW_TITLE));
    f->s_export_text = bubbling(wrapping(left, POS_STYLE_CAPTION));
    psk_text(f->s_export_text, psk_xo_entry_sub(PSK_XO_FLOW));
    lv_obj_add_flag(f->s_export, LV_OBJ_FLAG_HIDDEN);
    p = panel(f->s_body, "WHAT THIS CAN AND CANNOT TELL");
    lv_obj_set_style_margin_top(p, 14, 0);
    f->s_limits = wrapping(p, POS_STYLE_TEXT_SECONDARY);

    r = row(card, 0);
    lv_obj_set_height(r, TARGET);
    lv_obj_set_style_margin_top(r, 8, 0);
    f->s_close = psk_button(r, "CLOSE", true, on_fw_close, a);
    lv_obj_set_flex_grow(f->s_close, 1);
    lv_obj_set_height(f->s_close, TARGET);
    lv_obj_add_flag(f->sheet, LV_OBJ_FLAG_HIDDEN);
}

/* The kind and the heading over a block's statement: "SEEN · SERVICE". */
static void kind_head(lv_obj_t *block, unsigned tag, const char *heading)
{
    char b[64];
    const char *k = psk_flow_kind_word(tag);

    snprintf(b, sizeof(b), "%s%s%s", heading, k[0] ? DOT : "", k);
    psk_text(lv_obj_get_child(block, 0), b);
}

static void go_slab(lv_obj_t *s, lv_obj_t *chev, bool can)
{
    psk_set_hidden(chev, !can);
    clickable(s, can);
}

/* The two ends side by side when each address with its port fits its half
 * on one line; else one above the other, so an address is never broken at
 * a dot or its port's colon (LVGL breaks lines there). */
static void ends_fit(struct psk_flowui *f, const struct psk_flow_sheet *s)
{
    lv_obj_t *r = lv_obj_get_parent(f->s_end[0]);
    int32_t w = lv_obj_get_content_width(r);
    int32_t half;
    bool stack = false;
    unsigned i;

    if (w <= 0) {
        return; /* not laid out yet: the next paint fits them (once a second) */
    }
    /* each slab pads 12 a side; a margin for the face's last advance */
    half = (w - PSK_GAP) / 2 - 24 - 8;
    for (i = 0; i < 2; i++) {
        stack = stack || pocketui_text_width(f->s_end_addr[i], s->end[i].addr) > half;
    }
    if ((lv_obj_get_style_flex_flow(r, 0) == LV_FLEX_FLOW_COLUMN) == stack) {
        return;
    }
    lv_obj_set_flex_flow(r, stack ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
    for (i = 0; i < 2; i++) {
        lv_obj_set_width(f->s_end[i], stack ? LV_PCT(100) : 1);
        lv_obj_set_flex_grow(f->s_end[i], stack ? 0 : 1);
    }
}

void psk_fw_paint(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    const struct psk_model *m = a->model;
    struct psk_flow_sheet *s = &f->words;
    struct psk_flow_one one;
    bool have;
    bool tcp;
    uint64_t maxb;
    uint32_t maxp;
    uint32_t smax = 0;
    unsigned cls;
    unsigned i;
    char b[160];

    if (!psk_fw_shown(a)) {
        return;
    }
    /* The detail when it is this flow's; else what its row said. */
    have = m->have_flow_one && m->flow1.d.row.id == a->fw_id;
    if (have) {
        one = m->flow1;
    } else {
        memset(&one, 0, sizeof(one));
        one.d.row = a->fw_row;
    }
    psk_flow_sheet(m, (unsigned)a->cfilter, &one, s);
    psk_text(f->s_title, s->title);
    psk_text(f->s_sub, s->sub);
    psk_text(f->s_wait, psk_flow_sheet_state(have, a->fw_gone));
    psk_set_hidden(f->s_wait, lv_label_get_text(f->s_wait)[0] == '\0');
    psk_set_hidden(f->s_body, !have && !a->fw_row.a[0]);
    cls = psk_flow_class(one.d.row.l4, one.d.row.service);
    for (i = 0; i < 2; i++) {
        const char *k = psk_flow_kind_word(s->end[i].tag);

        snprintf(b, sizeof(b), "%s%s%s", s->end[i].role, k[0] ? DOT : "", k);
        psk_text(f->s_end_role[i], b);
        psk_text(f->s_end_addr[i], s->end[i].addr);
        psk_text(f->s_end_why[i], s->end[i].why);
    }
    ends_fit(f, s);
    kind_head(f->s_svc, s->service_tag, "SERVICE");
    psk_text(f->s_svc_text, s->service);
    psk_text(f->s_svc_why, s->service_why);
    psk_set_hidden(f->s_name, !s->name[0]);
    kind_head(lv_obj_get_child(f->s_name, 0), s->name_tag, s->name_tag == PSK_TAG_SEEN ? "ASKED FOR" : "NAME");
    psk_text(f->s_name_text, s->name);
    psk_text(f->s_name_why, s->name_why);
    go_slab(f->s_name, f->s_name_chev, s->name_seq != 0);

    maxb = s->dir_bytes[0] > s->dir_bytes[1] ? s->dir_bytes[0] : s->dir_bytes[1];
    maxp = s->dir_pkts[0] > s->dir_pkts[1] ? s->dir_pkts[0] : s->dir_pkts[1];
    for (i = 0; i < 2; i++) {
        psk_text(f->s_dir_cap[i], s->dir[i]);
        psk_text(f->s_dir_fig[i], s->dir_fig[i]);
        psk_class_bar_set(f->s_dir_bar[i], (int)cls);
        share_set(f->s_dir_bar[i], s->dir_bytes[i], maxb);
        share_set(f->s_pkt_bar[i], s->dir_pkts[i], maxp);
    }
    psk_text(f->s_spark_cap, s->series);
    for (i = 0; i < 2; i++) {
        unsigned k;

        for (k = 0; (one.have_series & (1u << i)) && k < one.series[i].n && k < PPC_FLOW_SERIES_N; k++) {
            smax = one.series[i].bytes[k] > smax ? one.series[i].bytes[k] : smax;
        }
    }
    for (i = 0; i < 2; i++) {
        bool on = have && (one.have_series & (1u << i)) && (one.d.row.flags & PPC_FF_TRACKED);

        psk_set_hidden(f->s_spark[i], !on);
        psk_set_hidden(f->s_spark_dir[i], !on);
        psk_text(f->s_spark_dir[i], s->dir[i]);
        psk_spark_set(f->s_spark[i], on ? &one.series[i] : NULL, smax, cls);
    }
    tcp = one.d.row.l4 == 6;
    psk_set_hidden(f->s_tl_panel, !tcp || s->ntl == 0);
    for (i = 0; i < PSK_FLOW_TL; i++) {
        bool on = tcp && i < s->ntl;

        psk_set_hidden(f->s_tl[i], !on);
        if (!on) {
            continue;
        }
        snprintf(b, sizeof(b), "%s" DOT "%s", s->tl[i].what, s->tl[i].when);
        psk_text(f->s_tl_text[i], b);
        go_slab(f->s_tl[i], f->s_tl_chev[i], s->tl[i].seq != 0);
    }
    kind_head(f->s_state, s->state_tag, s->state);
    psk_text(f->s_state_why, s->state_why);
    psk_text(f->s_partial, s->partial);
    psk_set_hidden(f->s_partial, !s->partial[0]);
    kind_head(lv_obj_get_parent(f->s_marks), PSK_TAG_SEEN, "RETRANSMISSIONS AND RESETS");
    psk_text(f->s_marks, s->marks);
    psk_text(f->s_first_text, s->first);
    go_slab(f->s_first, lv_obj_get_child(f->s_first, 1), s->first_seq != 0);
    psk_text(f->s_last_text, s->last);
    go_slab(f->s_last, lv_obj_get_child(f->s_last, 1), s->last_seq != 0);
    psk_text(f->s_all_text, s->all);
    go_slab(f->s_all, lv_obj_get_child(f->s_all, 1), psk_capture_present(a));
    psk_set_hidden(f->s_export, !psk_export_offered(a));
    psk_text(f->s_limits, s->limits);
}

void psk_fw_place(struct psk_app *a)
{
    struct psk_flowui *f = &a->fl;
    lv_obj_t *page = a->page[PSK_TAB_FLOWS];

    if (!f->sheet) {
        return;
    }
    if (a->wide && psk_flows_shown(a) && lv_obj_get_parent(page) == a->content) {
        /* Over FLOWS' right column: the map stays beside it. */
        lv_area_t fr;
        lv_area_t pg;
        int32_t x;

        lv_obj_update_layout(a->frame);
        lv_obj_get_content_coords(a->frame, &fr);
        lv_obj_get_coords(page, &pg);
        x = pg.x1 - fr.x1 + PSK_LIVE_LEFT_W + PSK_PANEL_GAP;
        lv_obj_set_pos(f->sheet, x, pg.y1 - fr.y1);
        lv_obj_set_size(f->sheet, pg.x2 - fr.x1 + 1 - x, lv_area_get_height(&pg));
        lv_obj_set_style_pad_top(f->sheet, 8, 0);
    } else {
        lv_obj_set_pos(f->sheet, 0, 0);
        lv_obj_set_size(f->sheet, LV_PCT(100), LV_PCT(100));
        lv_obj_set_style_pad_top(f->sheet, PSK_TOP_H + 14, 0);
    }
}

void psk_fw_show(struct psk_app *a, bool on)
{
    struct psk_flowui *f = &a->fl;

    if (!f->sheet) {
        return;
    }
    if (!on) {
        psk_set_hidden(f->sheet, true);
        return;
    }
    psk_fw_place(a);
    psk_set_hidden(f->sheet, false);
    psk_fw_paint(a);
    lv_obj_scroll_to_y(f->sheet, 0, LV_ANIM_OFF);
    lv_obj_move_foreground(f->sheet);
}

bool psk_fw_shown(const struct psk_app *a)
{
    return a->fl.sheet && !lv_obj_has_flag(a->fl.sheet, LV_OBJ_FLAG_HIDDEN);
}
