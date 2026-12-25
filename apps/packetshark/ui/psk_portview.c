/*
 * PacketShark's PORT tab (protocol 11; docs/apps/packetshark/PORT.md §7,
 * DS §59.14): what the switch says of the port this capture
 * listens on, what the capture saw of it, and what that may mean - for a
 * technician at a wired jack, passively.
 *
 *   CONNECTED TO   the port id large (HERO_48, HERO_40 where it does not
 *                  fit), the switch's name, its description, and where it
 *                  came from - a target to its packet in INSPECT
 *   chips          VLAN, VOICE, POWER, 802.1X: each a target to its tile's sheet
 *   tiles          LINK, VLAN, POWER, ACCESS, SPANNING TREE, ROUTERS, two
 *                  columns; each says its kind (ADVERTISED, SEEN, INFERRED)
 *   TO CHECK       PORT's events in the findings' three lines
 *   NEIGHBOURS     when there is more than one, or a station
 *   IPV6           routers, prefixes, DHCPv6 servers
 *   WHAT THIS CAN AND CANNOT TELL
 * Wide: the headline, the chips and the tiles in the left column (528 px),
 * the rest beside them. Every word comes from psk_port.c, where it is
 * tested; a label is written only when its text changes.
 *
 * It is a page, not a sheet: the tabs, the state and the capture's buttons
 * stay (ADR-016 rule 13). Its lists are asked for once a second while it or
 * one of its sheets shows, never otherwise (psk_app.c). A layout pass walks
 * every object of the active screen, hidden or not, so the page waits on a
 * screen of its own, which is never loaded, while it does not show
 * (psk_port_place): a capture that never opens PORT pays nothing for it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"
#include "psk_port.h"

#include <stdio.h>
#include <string.h>

#define DOT " \xc2\xb7 "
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

static lv_obj_t *wrapping(lv_obj_t *parent, enum pos_style_role role)
{
    lv_obj_t *lb = pocketui_label(parent, "", role);

    lv_label_set_long_mode(lb, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lb, LV_PCT(100));
    return lb;
}

/* A label that takes what its row has left, and wraps there. */
static lv_obj_t *rest(lv_obj_t *parent, enum pos_style_role role)
{
    lv_obj_t *lb = pocketui_label(parent, "", role);

    lv_label_set_long_mode(lb, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lb, 1);
    lv_obj_set_flex_grow(lb, 1);
    return lb;
}

static lv_obj_t *chevron(lv_obj_t *parent)
{
    lv_obj_t *c = pocketui_label(parent, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);

    pos_style_add(c, POS_STYLE_ACCENT_TEXT, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    return c;
}

/* A slab to tap, at least a finger's target high (POCKETUI_TOUCH_MIN): its
 * text in a column and a chevron. Returns the column. */
static lv_obj_t *slab_row(lv_obj_t *parent, lv_obj_t **row_out, lv_event_cb_t cb, struct psk_app *a, int index)
{
    lv_obj_t *r = psk_box(parent);
    lv_obj_t *left;

    pos_style_add(r, POS_STYLE_SLAB, 0);
    pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, POCKETUI_RADIUS, 0);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(r, TARGET, 0);
    lv_obj_set_style_pad_hor(r, 12, 0);
    lv_obj_set_style_pad_ver(r, 8, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 10, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(r, (void *)(intptr_t)index);
    lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, a);
    left = column(r, 2);
    lv_obj_set_width(left, 1);
    lv_obj_set_flex_grow(left, 1);
    /* The text in the middle of the target: this LVGL places a row's items
     * by its content's height, not by a min_height above it, so the column
     * holds the target's height itself and centres its lines. */
    lv_obj_set_style_min_height(left, TARGET - 16, 0);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
    chevron(r);
    *row_out = r;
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

/* ---- events ----------------------------------------------------------------------------- */

static int index_of(lv_event_t *e)
{
    return (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
}

static void open_tile(struct psk_app *a, unsigned tile)
{
    struct psk_port_ref r;

    memset(&r, 0, sizeof(r));
    r.what = PSK_PSH_TILE;
    r.tile = (uint8_t)tile;
    psk_port_open(a, &r);
}

static void on_tile(lv_event_t *e)
{
    int i = index_of(e);

    if (i >= 0 && i < PSK_PORT_TILES) {
        open_tile(lv_event_get_user_data(e), (unsigned)i);
    }
}

static void on_chip(lv_event_t *e)
{
    int i = index_of(e);

    if (i >= 0 && i < PSK_PORT_CHIPS) {
        open_tile(lv_event_get_user_data(e), psk_port_chip_tile((unsigned)i));
    }
}

/* The headline's packet, in INSPECT; Back returns here. */
static void on_from(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    if (a->pt_seq) {
        psk_port_packet(a, a->pt_seq);
    }
}

/* EVIDENCE OUT: the EXPORT sheet, a report of the whole capture first. */
static void on_export(lv_event_t *e)
{
    psk_export_open(lv_event_get_user_data(e), PSK_XO_PORT, NULL);
}

static void on_find(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = index_of(e);
    struct psk_port_ref r;

    if (i < 0 || (unsigned)i >= a->pt_nfinds) {
        return;
    }
    memset(&r, 0, sizeof(r));
    r.what = PSK_PSH_EVENT;
    r.ev = a->pt_finds[i].ev;
    psk_port_open(a, &r);
}

static void on_nbr(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = index_of(e);
    struct psk_port_ref r;

    if (i < 0 || (uint32_t)i >= a->model->port.nnbr) {
        return;
    }
    memset(&r, 0, sizeof(r));
    r.what = PSK_PSH_NBR;
    snprintf(r.key, sizeof(r.key), "%s", a->model->port.nbr[i].mac);
    psk_port_open(a, &r);
}

static void on_rtr(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = index_of(e);
    struct psk_port_ref r;

    if (i < 0 || (uint32_t)i >= a->model->port.nrtr) {
        return;
    }
    memset(&r, 0, sizeof(r));
    r.what = PSK_PSH_RTR;
    snprintf(r.key, sizeof(r.key), "%s", a->model->port.rtr[i].ip);
    psk_port_open(a, &r);
}

/* ---- building --------------------------------------------------------------------------- */

static void build_hero(struct psk_app *a, lv_obj_t *parent)
{
    lv_obj_t *p = panel(parent, "CONNECTED TO");
    lv_obj_t *left;

    a->pt_hero = p;
    lv_obj_set_style_pad_row(p, 6, 0);
    a->pt_port = wrapping(p, POS_STYLE_HERO_48);
    a->pt_port_role = POS_STYLE_HERO_48;
    a->pt_name = wrapping(p, POS_STYLE_TITLE);
    a->pt_desc = wrapping(p, POS_STYLE_TEXT_SECONDARY);
    /* Where it came from: a finger's target to the packet it rests on. */
    left = slab_row(p, &a->pt_from, on_from, a, 0);
    lv_obj_set_style_margin_top(a->pt_from, 6, 0);
    a->pt_from_text = wrapping(left, POS_STYLE_CAPTION);
    a->pt_from_chev = lv_obj_get_child(a->pt_from, 1);
    a->pt_note = wrapping(p, POS_STYLE_CAPTION);
}

/* A chip (DS §9, 36 px) in a holder that is its target: POCKETUI_TOUCH_MIN
 * each way at least, pressed as a slab is. */
static void build_chips(struct psk_app *a, lv_obj_t *parent)
{
    unsigned i;

    a->pt_chips = psk_box(parent);
    lv_obj_set_width(a->pt_chips, LV_PCT(100));
    lv_obj_set_height(a->pt_chips, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->pt_chips, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(a->pt_chips, PSK_GAP, 0);
    lv_obj_set_style_pad_row(a->pt_chips, 0, 0);
    for (i = 0; i < PSK_PORT_CHIPS; i++) {
        lv_obj_t *h = psk_box(a->pt_chips);
        lv_obj_t *c;

        lv_obj_set_size(h, LV_SIZE_CONTENT, TARGET);
        lv_obj_set_style_min_width(h, TARGET, 0);
        lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_radius(h, POCKETUI_RADIUS, 0);
        pos_style_add(h, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_add_flag(h, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(h, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(h, (void *)(intptr_t)i);
        lv_obj_add_event_cb(h, on_chip, LV_EVENT_CLICKED, a);
        c = pocketui_label(h, "", POS_STYLE_CHIP);
        pos_style_add(c, POS_STYLE_CHIP_OFF, 0);
        lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
        a->pt_chip[i] = h;
        a->pt_chip_word[i] = c;
        lv_obj_add_flag(h, LV_OBJ_FLAG_HIDDEN);
    }
}

/* Six tiles two by two, each a slab to its sheet: its title and its kind on
 * the first line (the kind wraps under the title where both do not fit),
 * the value large, one supporting line. */
static void build_tiles(struct psk_app *a, lv_obj_t *parent)
{
    unsigned i;

    a->pt_tiles = psk_box(parent);
    lv_obj_set_width(a->pt_tiles, LV_PCT(100));
    lv_obj_set_height(a->pt_tiles, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->pt_tiles, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(a->pt_tiles, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(a->pt_tiles, PSK_GAP, 0);
    lv_obj_set_style_pad_row(a->pt_tiles, PSK_GAP, 0);
    for (i = 0; i < PSK_PORT_TILES; i++) {
        lv_obj_t *t = psk_box(a->pt_tiles);
        lv_obj_t *top;
        lv_obj_t *mid;

        pos_style_add(t, POS_STYLE_SLAB, 0);
        pos_style_add(t, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_style_radius(t, POCKETUI_RADIUS, 0);
        lv_obj_set_width(t, LV_PCT(49));
        lv_obj_set_height(t, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(t, PSK_PT_TILE_H, 0);
        lv_obj_set_style_pad_hor(t, 12, 0);
        lv_obj_set_style_pad_ver(t, 10, 0);
        lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(t, 4, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(t, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(t, (void *)(intptr_t)i);
        lv_obj_add_event_cb(t, on_tile, LV_EVENT_CLICKED, a);
        top = psk_box(t);
        lv_obj_set_width(top, LV_PCT(100));
        lv_obj_set_height(top, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_column(top, 8, 0);
        lv_obj_add_flag(top, LV_OBJ_FLAG_EVENT_BUBBLE);
        a->pt_tile_title[i] = pocketui_label(top, "", POS_STYLE_CAPTION);
        a->pt_tile_tag[i] = pocketui_label(top, "", POS_STYLE_CAPTION);
        lv_obj_add_flag(a->pt_tile_title[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_flag(a->pt_tile_tag[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        mid = psk_box(t);
        lv_obj_set_width(mid, LV_PCT(100));
        lv_obj_set_height(mid, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(mid, 6, 0);
        lv_obj_add_flag(mid, LV_OBJ_FLAG_EVENT_BUBBLE);
        a->pt_tile_value[i] = rest(mid, POS_STYLE_ROW_TITLE);
        lv_obj_add_flag(a->pt_tile_value[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        chevron(mid);
        a->pt_tile_sub[i] = wrapping(t, POS_STYLE_CAPTION);
        lv_obj_add_flag(a->pt_tile_sub[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        a->pt_tile[i] = t;
        a->pt_tile_tone[i] = -1;
    }
}

void psk_port_build(struct psk_app *a, lv_obj_t *page)
{
    lv_obj_t *p;
    unsigned i;

    a->pt_empty = wrapping(page, POS_STYLE_TEXT_SECONDARY);
    psk_text(a->pt_empty, "No capture. Start one on LIVE: what the switch says of this port, and what the link shows, "
                          "appear here.");
    lv_obj_add_flag(a->pt_empty, LV_OBJ_FLAG_HIDDEN);
    a->pt_cols = column(page, PSK_PANEL_GAP);
    psk_titles_out(a->pt_cols);
    /* The headline, its chips and the tiles closer together than panels
     * are: the chips and the tiles belong to the headline above them. */
    a->pt_l = column(a->pt_cols, 12);
    a->pt_r = column(a->pt_cols, PSK_PANEL_GAP);
    psk_titles_out(a->pt_l);
    psk_titles_out(a->pt_r);

    build_hero(a, a->pt_l);
    build_chips(a, a->pt_l);
    build_tiles(a, a->pt_l);

    /* TO CHECK: PORT's events, each in three lines - the observation with
     * its severity in words, what it rests on, what the capture could not
     * see with what else it could be - a tap to its sheet. */
    p = panel(a->pt_r, "TO CHECK" DOT "TAP FOR EVIDENCE");
    a->pt_finds_panel = p;
    a->pt_find_none = wrapping(p, POS_STYLE_CAPTION);
    for (i = 0; i < PSK_PT_FINDS; i++) {
        lv_obj_t *left = slab_row(p, &a->pt_find[i], on_find, a, (int)i);

        a->pt_find_text[i] = wrapping(left, POS_STYLE_VALUE);
        a->pt_find_sub[i] = wrapping(left, POS_STYLE_CAPTION);
        a->pt_find_lim[i] = wrapping(left, POS_STYLE_CAPTION);
        pos_style_add(a->pt_find_lim[i], POS_STYLE_TEXT_SECONDARY, 0);
        a->pt_find_tone[i] = -1;
        lv_obj_add_flag(a->pt_find[i], LV_OBJ_FLAG_HIDDEN);
    }
    a->pt_find_more = wrapping(p, POS_STYLE_CAPTION);

    p = panel(a->pt_r, "NEIGHBOURS" DOT "AS THEY ADVERTISE");
    a->pt_nbr_panel = p;
    for (i = 0; i < PSK_PT_NBRS; i++) {
        lv_obj_t *left = slab_row(p, &a->pt_nbr[i], on_nbr, a, (int)i);

        a->pt_nbr_l1[i] = wrapping(left, POS_STYLE_VALUE);
        a->pt_nbr_l2[i] = wrapping(left, POS_STYLE_CAPTION);
        lv_obj_add_flag(a->pt_nbr[i], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);

    p = panel(a->pt_r, "IPV6" DOT "ROUTERS AND PREFIXES");
    a->pt_v6_panel = p;
    for (i = 0; i < PSK_PT_RTRS; i++) {
        lv_obj_t *left = slab_row(p, &a->pt_rtr[i], on_rtr, a, (int)i);

        a->pt_rtr_l1[i] = wrapping(left, POS_STYLE_VALUE);
        a->pt_rtr_l2[i] = wrapping(left, POS_STYLE_CAPTION);
        lv_obj_add_flag(a->pt_rtr[i], LV_OBJ_FLAG_HIDDEN);
    }
    a->pt_v6_text = wrapping(p, POS_STYLE_CAPTION);

    p = panel(a->pt_r, "WHAT THIS CAN AND CANNOT TELL");
    lv_obj_set_style_pad_top(p, 18, 0);
    a->pt_limits = wrapping(p, POS_STYLE_TEXT_SECONDARY);
    {
        /* EVIDENCE OUT: EXPORT… PORT as a report or its table, once the
         * capture has stopped; last on the page, as the page's one action */
        lv_obj_t *left = slab_row(a->pt_r, &a->pt_export, on_export, a, 0);

        a->pt_export_title = wrapping(left, POS_STYLE_ROW_TITLE);
        psk_text(a->pt_export_title, psk_xo_entry_title());
        a->pt_export_text = wrapping(left, POS_STYLE_CAPTION);
        psk_text(a->pt_export_text, psk_xo_entry_sub(PSK_XO_PORT));
        lv_obj_add_flag(a->pt_export, LV_OBJ_FLAG_HIDDEN);
    }

    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    /* Off the active screen until it shows. */
    a->pt_park = lv_obj_create(NULL);
    lv_obj_remove_style_all(a->pt_park);
    lv_obj_set_parent(page, a->pt_park);
}

/* Tall: one column. Wide: the headline, the chips and the tiles beside the
 * rest. The same objects, moved (M9). */
void psk_port_shape(struct psk_app *a)
{
    bool w = a->wide;
    lv_obj_t *page = a->page[PSK_TAB_PORT];

    lv_obj_set_flex_flow(a->pt_cols, w ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(a->pt_cols, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(a->pt_cols, PSK_PANEL_GAP, 0);
    if (w) {
        lv_obj_set_flex_grow(a->pt_l, 0);
        lv_obj_set_width(a->pt_l, PSK_LIVE_LEFT_W);
        lv_obj_set_width(a->pt_r, 1);
        lv_obj_set_flex_grow(a->pt_r, 1);
    } else {
        lv_obj_set_flex_grow(a->pt_l, 0);
        lv_obj_set_flex_grow(a->pt_r, 0);
        lv_obj_set_width(a->pt_l, LV_PCT(100));
        lv_obj_set_width(a->pt_r, LV_PCT(100));
    }
    lv_obj_set_style_pad_top(page, w ? PSK_PAGE_TOP_WIDE : 14, 0);
}

void psk_port_place(struct psk_app *a)
{
    lv_obj_t *page = a->page[PSK_TAB_PORT];
    bool shown = psk_port_shown(a);
    lv_obj_t *home = shown ? a->content : a->pt_park;

    if (!page || !home) {
        return;
    }
    if (lv_obj_get_parent(page) != home) {
        lv_obj_set_parent(page, home);
    }
    psk_set_hidden(page, !shown);
}

void psk_port_destroy(struct psk_app *a)
{
    if (a->pt_park) {
        lv_obj_delete(a->pt_park);
        a->pt_park = NULL;
    }
}

bool psk_port_shown(const struct psk_app *a)
{
    return a->cur == PSK_TAB_PORT;
}

/* ---- painting --------------------------------------------------------------------------- */

/* The port id as large as it fits on one line: HERO_48, else HERO_40, else
 * TITLE wrapping (a long interface name such as GigabitEthernet1/0/14 at
 * Large). Measured against the headline's own width at the text size in
 * force, so it follows a change of text size. */
static void fit_port(struct psk_app *a, const char *text)
{
    static const enum pos_style_role ladder[] = { POS_STYLE_HERO_48, POS_STYLE_HERO_40, POS_STYLE_TITLE };
    int32_t room = lv_obj_get_content_width(a->pt_hero);
    enum pos_style_role want = POS_STYLE_TITLE;
    unsigned i;

    if (room <= 0) {
        lv_obj_update_layout(a->pt_hero);
        room = lv_obj_get_content_width(a->pt_hero);
    }
    for (i = 0; i < sizeof(ladder) / sizeof(ladder[0]); i++) {
        if (pocketui_role_text_width(ladder[i], text) <= room) {
            want = ladder[i];
            break;
        }
    }
    if ((int)want != a->pt_port_role) {
        lv_obj_remove_style(a->pt_port, pos_style((enum pos_style_role)a->pt_port_role), 0);
        pos_style_add(a->pt_port, want, 0);
        a->pt_port_role = (int)want;
    }
}

static void tone_of(lv_obj_t *lb, int *had, unsigned sev)
{
    if (*had != (int)sev) {
        *had = (int)sev;
        psk_tone(lb, sev == PSK_SEV_WARN ? (int)POS_STYLE_STATUS_WARN_TEXT : -1, false);
    }
}

static void paint_hero(struct psk_app *a, unsigned cfilter)
{
    struct psk_port_hero h;
    char chips[PSK_PORT_CHIPS][24];
    bool any = false;
    bool can;
    unsigned i;

    psk_port_hero(a->model, cfilter, &h);
    psk_set_hidden(a->pt_port, !h.port[0]);
    if (h.port[0]) {
        fit_port(a, h.port);
        psk_text(a->pt_port, h.port);
    }
    psk_text(a->pt_name, h.name);
    psk_text(a->pt_desc, h.desc);
    psk_set_hidden(a->pt_desc, !h.desc[0]);
    psk_set_hidden(a->pt_from, !h.from[0]);
    psk_text(a->pt_from_text, h.from);
    a->pt_seq = h.seq;
    can = h.seq != 0 && psk_capture_present(a);
    /* A packet that has left the buffer opens nothing: no chevron, no tap. */
    psk_set_hidden(a->pt_from_chev, !can);
    if (can != lv_obj_has_flag(a->pt_from, LV_OBJ_FLAG_CLICKABLE)) {
        if (can) {
            lv_obj_add_flag(a->pt_from, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_clear_flag(a->pt_from, LV_OBJ_FLAG_CLICKABLE);
        }
    }
    psk_text(a->pt_note, h.note);
    psk_set_hidden(a->pt_note, !h.note[0]);

    psk_port_chips(a->model, chips);
    for (i = 0; i < PSK_PORT_CHIPS; i++) {
        psk_set_hidden(a->pt_chip[i], !chips[i][0]);
        psk_text(a->pt_chip_word[i], chips[i]);
        any |= chips[i][0] != '\0';
    }
    psk_set_hidden(a->pt_chips, !any);
}

static void paint_tiles(struct psk_app *a, unsigned cfilter)
{
    unsigned i;

    for (i = 0; i < PSK_PORT_TILES; i++) {
        struct psk_port_tile t;

        psk_port_tile(a->model, cfilter, i, &t);
        psk_text(a->pt_tile_title[i], t.title);
        psk_text(a->pt_tile_tag[i], psk_port_tag_word(t.tag));
        psk_set_hidden(a->pt_tile_tag[i], t.tag == PSK_TAG_NONE);
        /* status_warn only with "!" and a word (DS §59.2) */
        if (t.sev == PSK_SEV_WARN) {
            char v[sizeof(t.value) + 4];

            snprintf(v, sizeof(v), "! %s", t.value);
            psk_text(a->pt_tile_value[i], v);
        } else {
            psk_text(a->pt_tile_value[i], t.value);
        }
        tone_of(a->pt_tile_value[i], &a->pt_tile_tone[i], t.sev);
        psk_text(a->pt_tile_sub[i], t.sub);
    }
}

static void paint_finds(struct psk_app *a, unsigned cfilter)
{
    char b[512];
    unsigned total = psk_port_finds(a->model, a->pt_finds, PSK_PT_FINDS);
    unsigned i;

    a->pt_nfinds = total < PSK_PT_FINDS ? total : PSK_PT_FINDS;
    for (i = 0; i < PSK_PT_FINDS; i++) {
        const struct psk_port_find *f = &a->pt_finds[i];
        bool on = i < a->pt_nfinds;

        psk_set_hidden(a->pt_find[i], !on);
        if (!on) {
            continue;
        }
        snprintf(b, sizeof(b), "%s" DOT "%s", psk_finding_sev_word(f->sev), f->observed);
        psk_text(a->pt_find_text[i], b);
        psk_text(a->pt_find_sub[i], f->evidence);
        snprintf(b, sizeof(b), "%s" DOT "%s", f->limits, f->doubt);
        psk_text(a->pt_find_lim[i], b);
        tone_of(a->pt_find_text[i], &a->pt_find_tone[i], f->sev);
    }
    psk_port_finds_state(a->model, cfilter, total, b, sizeof(b));
    psk_set_hidden(a->pt_find_none, !b[0]);
    psk_text(a->pt_find_none, b);
    psk_set_hidden(a->pt_find_more, total <= PSK_PT_FINDS);
    if (total > PSK_PT_FINDS) {
        snprintf(b, sizeof(b), "AND %u MORE" DOT "THE TILES' SHEETS NAME THEM", total - PSK_PT_FINDS);
        psk_text(a->pt_find_more, b);
    }
}

static void paint_lists(struct psk_app *a, unsigned cfilter)
{
    const struct psk_model *m = a->model;
    char l1[160];
    char l2[160];
    char b[1400];
    bool nbrs = psk_port_nbrs_shown(m);
    unsigned i;

    psk_set_hidden(a->pt_nbr_panel, !nbrs);
    for (i = 0; i < PSK_PT_NBRS; i++) {
        bool on = nbrs && i < m->port.nnbr;

        psk_set_hidden(a->pt_nbr[i], !on);
        if (on) {
            psk_port_nbr_lines(m, i, l1, sizeof(l1), l2, sizeof(l2));
            psk_text(a->pt_nbr_l1[i], l1);
            psk_text(a->pt_nbr_l2[i], l2);
        }
    }
    for (i = 0; i < PSK_PT_RTRS; i++) {
        bool on = m->have_port_lists && i < m->port.nrtr;

        psk_set_hidden(a->pt_rtr[i], !on);
        if (on) {
            psk_port_rtr_lines(m, i, l1, sizeof(l1), l2, sizeof(l2));
            psk_text(a->pt_rtr_l1[i], l1);
            psk_text(a->pt_rtr_l2[i], l2);
        }
    }
    psk_text(a->pt_v6_text, psk_port_ipv6_text(m, cfilter, b, sizeof(b)));
    psk_text(a->pt_limits, psk_port_limits(m, cfilter, b, sizeof(b)));
}

void psk_port_paint(struct psk_app *a)
{
    bool present;
    unsigned cfilter = (unsigned)a->cfilter;

    if (!psk_port_shown(a)) {
        return;
    }
    a->pt_line_h = pocketui_role_line_height(POS_STYLE_VALUE);
    a->pt_paint_s = (int64_t)(a->model->c.elapsed_ms / 1000u);
    /* No capture: the page says where its contents come from (R4). */
    present = psk_capture_present(a);
    psk_set_hidden(a->pt_empty, present);
    psk_set_hidden(a->pt_cols, !present);
    if (!present) {
        return;
    }
    paint_hero(a, cfilter);
    paint_tiles(a, cfilter);
    paint_finds(a, cfilter);
    paint_lists(a, cfilter);
    psk_set_hidden(a->pt_export, !psk_export_offered(a));
}
