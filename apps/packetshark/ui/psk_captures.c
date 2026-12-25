/*
 * PacketShark's CAPTURES (EVIDENCE OUT, docs/apps/packetshark/EVIDENCE.md
 * §4; DS §59.16): the captures folder, its captures and exports
 * together, the newest first. M8's saved captures grew into it: the setup
 * face's panel, the summary after STOP and an export's outcome lead here.
 *
 * A face of LIVE, as a mark's evidence is (not a tab: five tabs stay five).
 * Its head says what the folder holds and how much room is left; a switch
 * ALL / CAPTURES / EXPORTS where both kinds are there; a row per file with
 * when it was written (a date and a time) and what it is (CAPTURE or EXPORT
 * and its scope, the format, the size, and a capture's record); a tap opens
 * the file's sheet: a capture's OPEN (R5's reopen), EXPORT… (reopen, then
 * the EXPORT sheet) and DELETE (with its record); an export's DELETE alone,
 * with where it opens and how it leaves the device. The shell reads names,
 * sizes and dates and deletes by name (psk_saves.c); it never opens a file.
 *
 * The page and the sheet wait on screens of their own while they do not
 * show: a capture that never opens CAPTURES pays nothing for them. Every
 * word comes from psk_xout.c.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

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

static void on_back(lv_event_t *e)
{
    psk_cap_show(lv_event_get_user_data(e), false);
}

static void on_show(lv_event_t *e)
{
    psk_cap_switch(lv_event_get_user_data(e), (unsigned)index_of(e));
}

static void on_row(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = index_of(e);

    if (i >= 0 && i < a->nfiles) {
        psk_ssheet_show(a, &a->files[i]);
    }
}

/* ---- the page ----------------------------------------------------------------------------------- */

void psk_cap_build(struct psk_app *a, lv_obj_t *page)
{
    struct psk_capui *c = &a->cap;
    lv_obj_t *head;
    lv_obj_t *b;
    unsigned i;

    c->page = page;
    /* its head: the folder's name and the way back to LIVE, as a mark's page */
    head = row(page, PSK_GAP);
    c->title = pocketui_label(head, psk_xo_word(PSK_XO_W_PAGE), POS_STYLE_TITLE);
    lv_label_set_long_mode(c->title, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(c->title, 1);
    lv_obj_set_flex_grow(c->title, 1);
    b = psk_button(head, psk_xo_word(PSK_XO_W_BACK), false, on_back, a);
    lv_obj_set_height(b, PSK_TAB_H);
    lv_obj_set_width(b, LV_SIZE_CONTENT);
    lv_obj_set_style_min_width(b, 120, 0);
    lv_obj_set_style_pad_hor(b, 14, 0);
    c->close = b;

    c->cols = column(page, PSK_PANEL_GAP);
    c->l = column(c->cols, 8);
    c->r = column(c->cols, 8);
    c->head = wrapping(c->l, POS_STYLE_VALUE);
    c->free = wrapping(c->l, POS_STYLE_CAPTION);
    c->said = wrapping(c->l, POS_STYLE_CAPTION);
    pos_style_add(c->said, POS_STYLE_STATUS_WARN_TEXT, 0);
    /* ALL, CAPTURES, RECORDINGS, EXPORTS: chips in holders that are their targets */
    c->shows = row(c->l, PSK_GAP);
    lv_obj_set_flex_flow(c->shows, LV_FLEX_FLOW_ROW_WRAP);
    for (i = 0; i < PSK_FILES_SHOWS; i++) {
        lv_obj_t *h = psk_box(c->shows);
        lv_obj_t *w;

        lv_obj_set_size(h, LV_SIZE_CONTENT, TARGET);
        lv_obj_set_style_min_width(h, TARGET, 0);
        lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_radius(h, POCKETUI_RADIUS, 0);
        lv_obj_add_flag(h, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(h, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        pos_style_add(h, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_user_data(h, (void *)(intptr_t)i);
        lv_obj_add_event_cb(h, on_show, LV_EVENT_CLICKED, a);
        w = pocketui_label(h, psk_xo_show_word(i), POS_STYLE_CHIP);
        pos_style_add(w, POS_STYLE_CHIP_OFF, 0);
        lv_label_set_long_mode(w, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(w, LV_SIZE_CONTENT);
        lv_obj_add_flag(w, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_set_user_data(w, (void *)(intptr_t)0);
        c->show[i] = h;
        c->show_word[i] = w;
    }
    /* RECORDER: RECORDINGS before EXPORTS, as the head names them */
    lv_obj_move_to_index(c->show[PSK_FILES_RECORDINGS], PSK_FILES_EXPORTS);
    c->note = wrapping(c->l, POS_STYLE_TEXT_SECONDARY);
    psk_text(c->note, psk_xo_files_note());

    /* the files, a slab each: when, what, a chevron */
    c->none = wrapping(c->r, POS_STYLE_TEXT_SECONDARY);
    for (i = 0; i < PSK_CAP_ROWS; i++) {
        lv_obj_t *r = row(c->r, 10);
        lv_obj_t *left;
        lv_obj_t *chev;

        pos_style_add(r, POS_STYLE_SLAB, 0);
        pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_style_radius(r, POCKETUI_RADIUS, 0);
        lv_obj_set_style_min_height(r, TARGET, 0);
        lv_obj_set_style_pad_hor(r, 12, 0);
        lv_obj_set_style_pad_ver(r, 8, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(r, (void *)(intptr_t)i);
        lv_obj_add_event_cb(r, on_row, LV_EVENT_CLICKED, a);
        left = column(r, 2);
        lv_obj_set_width(left, 1);
        lv_obj_set_flex_grow(left, 1);
        lv_obj_set_style_min_height(left, TARGET - 16, 0);
        lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
        c->row_when[i] = wrapping(left, POS_STYLE_ROW_TITLE);
        lv_obj_add_flag(c->row_when[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        c->row_what[i] = wrapping(left, POS_STYLE_CAPTION);
        lv_obj_add_flag(c->row_what[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        chev = pocketui_label(r, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
        pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
        lv_obj_add_flag(chev, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
        c->row[i] = r;
    }
    c->more = wrapping(c->r, POS_STYLE_CAPTION);
    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    /* Off the active screen until it shows. */
    c->park = lv_obj_create(NULL);
    lv_obj_remove_style_all(c->park);
    lv_obj_set_parent(page, c->park);
}

void psk_cap_place(struct psk_app *a)
{
    bool shown = psk_cap_shown(a);
    lv_obj_t *home = shown ? a->content : a->cap.park;

    if (!a->cap.page || !home) {
        return;
    }
    if (lv_obj_get_parent(a->cap.page) != home) {
        lv_obj_set_parent(a->cap.page, home);
    }
    psk_set_hidden(a->cap.page, !shown);
}

void psk_cap_destroy(struct psk_app *a)
{
    if (a->cap.park) {
        lv_obj_delete(a->cap.park);
        a->cap.park = NULL;
    }
    if (a->cap.s_park) {
        lv_obj_delete(a->cap.s_park);
        a->cap.s_park = NULL;
    }
}

/* Tall: one column. Wide: what the folder holds beside its files. */
void psk_cap_shape(struct psk_app *a)
{
    struct psk_capui *c = &a->cap;
    bool w = a->wide;

    lv_obj_set_flex_flow(c->cols, w ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c->cols, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(c->cols, PSK_PANEL_GAP, 0);
    lv_obj_set_style_pad_row(c->cols, w ? 0 : 14, 0);
    if (w) {
        lv_obj_set_flex_grow(c->l, 0);
        lv_obj_set_width(c->l, PSK_LIVE_LEFT_W);
        lv_obj_set_width(c->r, 1);
        lv_obj_set_flex_grow(c->r, 1);
    } else {
        lv_obj_set_flex_grow(c->l, 0);
        lv_obj_set_flex_grow(c->r, 0);
        lv_obj_set_width(c->l, LV_PCT(100));
        lv_obj_set_width(c->r, LV_PCT(100));
    }
    lv_obj_set_style_pad_top(c->page, w ? PSK_PAGE_TOP_WIDE : 14, 0);
}

bool psk_cap_shown(const struct psk_app *a)
{
    return a->cap_view && a->cur == PSK_TAB_LIVE;
}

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

void psk_cap_paint(struct psk_app *a)
{
    struct psk_capui *c = &a->cap;
    int64_t now = (int64_t)time(NULL);
    char b[400];
    int i;

    if (!psk_cap_shown(a)) {
        return;
    }
    c->line_h = pocketui_role_line_height(POS_STYLE_VALUE);
    psk_fit_words(c->head, psk_xo_files_head(&a->ftot, b, sizeof(b)));
    psk_xo_files_free(&a->ftot, b, sizeof(b));
    psk_fit_words(c->free, b);
    psk_set_hidden(c->free, b[0] == '\0');
    psk_set_hidden(c->said, a->cap_said[0] == '\0');
    if (a->cap_said[0]) {
        psk_fit_words(c->said, a->cap_said);
    }
    psk_set_hidden(c->shows, !psk_xo_show_offered(&a->ftot));
    for (i = 0; i < PSK_FILES_SHOWS; i++) {
        psk_set_hidden(c->show[i], !psk_xo_show_has((unsigned)i, &a->ftot));
        chip_look(c->show_word[i], (unsigned)i == a->cap_show);
    }
    psk_text(c->none, a->nfiles ? "" : psk_xo_files_empty(a->cap_show, &a->ftot, b, sizeof(b)));
    psk_set_hidden(c->none, a->nfiles > 0);
    for (i = 0; i < PSK_CAP_ROWS; i++) {
        bool on = i < a->nfiles;

        psk_set_hidden(c->row[i], !on);
        if (on) {
            psk_fit_words(c->row_when[i], psk_xo_file_when(a->files[i].mtime, now, b, sizeof(b)));
            psk_fit_words(c->row_what[i], a->files[i].kind == PSK_FILE_RECORDING
                                              ? psk_rec_file_what(&a->files[i], b, sizeof(b))
                                              : psk_xo_file_what(&a->files[i], b, sizeof(b)));
        }
    }
    psk_xo_files_more(a->cap_show, &a->ftot, a->nfiles, b, sizeof(b));
    psk_text(c->more, b);
    psk_set_hidden(c->more, b[0] == '\0');
}

/* ---- a file's sheet ----------------------------------------------------------------------------- */

static void on_s_open(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    struct psk_file f = a->cap.file;

    if (f.kind == PSK_FILE_RECORDING) {
        psk_tl_open_file(a, &f); /* RECORDER: its timeline */
        return;
    }
    if (psk_file_open_state(a, &f) == PSK_XO_OPEN_IS_OPEN) {
        /* it is the capture on the screen: LIVE shows it */
        psk_ssheet_hide(a);
        psk_cap_show(a, false);
        return;
    }
    psk_reopen_file(a, f.name, false);
}

static void on_s_export(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    struct psk_file f = a->cap.file;

    if (psk_file_open_state(a, &f) == PSK_XO_OPEN_IS_OPEN) {
        psk_ssheet_hide(a);
        psk_export_open(a, PSK_XO_CAPTURES, NULL);
        return;
    }
    psk_reopen_file(a, f.name, true);
}

static void on_s_delete(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    psk_file_delete_ask(a, &a->cap.file);
}

static void on_s_close(lv_event_t *e)
{
    psk_ssheet_hide(lv_event_get_user_data(e));
}

void psk_ssheet_build(struct psk_app *a)
{
    struct psk_capui *c = &a->cap;
    lv_obj_t *card;
    lv_obj_t *r;

    c->sheet = psk_box(a->frame);
    lv_obj_add_flag(c->sheet, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(c->sheet, LV_OBJ_FLAG_CLICKABLE);
    pos_style_add(c->sheet, POS_STYLE_SCREEN, 0);
    lv_obj_set_size(c->sheet, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(c->sheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(c->sheet, PSK_TAB_H + 14, 0);
    lv_obj_set_style_pad_bottom(c->sheet, 8, 0);
    lv_obj_add_flag(c->sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(c->sheet, LV_DIR_VER);

    card = pocketui_card(c->sheet);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(card, 8, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    c->s_title = pocketui_label(card, "", POS_STYLE_TITLE);
    c->s_name = wrapping(card, POS_STYLE_ROW_TITLE); /* proportional: a long name stays whole at Large */
    c->s_when = wrapping(card, POS_STYLE_CAPTION);
    c->s_what = wrapping(card, POS_STYLE_CAPTION);
    c->s_opens = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    c->s_leaves = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    c->s_note = wrapping(card, POS_STYLE_CAPTION);

    /* a capture's OPEN and EXPORT…; DELETE and CLOSE */
    r = row(card, PSK_GAP);
    lv_obj_set_height(r, TARGET);
    lv_obj_set_style_margin_top(r, 8, 0);
    c->s_open = psk_button(r, psk_xo_word(PSK_XO_W_OPEN), true, on_s_open, a);
    lv_obj_set_flex_grow(c->s_open, 1);
    lv_obj_set_height(c->s_open, TARGET);
    c->s_export = psk_button(r, psk_xo_entry_title(), false, on_s_export, a);
    lv_obj_set_flex_grow(c->s_export, 1);
    lv_obj_set_height(c->s_export, TARGET);
    r = row(card, PSK_GAP);
    lv_obj_set_height(r, TARGET);
    c->s_delete = psk_button(r, psk_xo_word(PSK_XO_W_DELETE), false, on_s_delete, a);
    lv_obj_set_flex_grow(c->s_delete, 1);
    lv_obj_set_height(c->s_delete, TARGET);
    c->s_close = psk_button(r, psk_xo_word(PSK_XO_W_CLOSE), false, on_s_close, a);
    lv_obj_set_flex_grow(c->s_close, 1);
    lv_obj_set_height(c->s_close, TARGET);
    lv_obj_add_flag(c->sheet, LV_OBJ_FLAG_HIDDEN);
    c->s_park = lv_obj_create(NULL);
    lv_obj_remove_style_all(c->s_park);
    lv_obj_set_parent(c->sheet, c->s_park);
}

/* RECORDER: a recording's sheet. OPEN TIMELINE is its one way in: packets
 * are opened from the timeline, a stretch at a time. */
static void recording_sheet(struct psk_app *a, const struct psk_file *f, unsigned st)
{
    struct psk_capui *c = &a->cap;
    bool now = psk_model_rec_alive(a->model) && strcmp(a->model->rc.name, f->name) == 0;
    const char *note = a->cap_said[0] ? a->cap_said : psk_rec_file_note(st, now);
    char b[400];

    psk_text(c->s_title, psk_rec_file_title());
    psk_text(c->s_name, f->name);
    psk_fit_words(c->s_when, psk_xo_file_when(f->mtime, (int64_t)time(NULL), b, sizeof(b)));
    psk_fit_words(c->s_what, psk_rec_file_what(f, b, sizeof(b)));
    psk_fit_words(c->s_opens, psk_rec_file_opens());
    psk_fit_words(c->s_leaves, psk_xo_file_leaves());
    psk_set_hidden(c->s_note, note[0] == '\0');
    psk_fit_words(c->s_note, note);
    psk_text(lv_obj_get_child(c->s_open, 0), psk_rec_word(PSK_REC_W_OPEN_TL));
    psk_set_hidden(lv_obj_get_parent(c->s_open), false);
    psk_set_hidden(c->s_export, true);
    psk_button_look(c->s_open, true, st != PSK_XO_OPEN_BUSY);
    psk_button_look(c->s_delete, false, !now && st != PSK_XO_OPEN_IS_OPEN);
    psk_button_look(c->s_close, false, true);
}

void psk_ssheet_paint(struct psk_app *a)
{
    struct psk_capui *c = &a->cap;
    const struct psk_file *f = &c->file;
    bool capture = f->kind == PSK_FILE_CAPTURE;
    unsigned st = psk_file_open_state(a, f);
    char b[400];

    if (!psk_ssheet_shown(a)) {
        return;
    }
    if (f->kind == PSK_FILE_RECORDING) {
        recording_sheet(a, f, st);
        return;
    }
    psk_text(lv_obj_get_child(c->s_open, 0), psk_xo_word(PSK_XO_W_OPEN));
    psk_set_hidden(c->s_export, false);
    psk_text(c->s_title, psk_xo_file_title(f));
    psk_text(c->s_name, f->name);
    psk_fit_words(c->s_when, psk_xo_file_when(f->mtime, (int64_t)time(NULL), b, sizeof(b)));
    psk_fit_words(c->s_what, psk_xo_file_what(f, b, sizeof(b)));
    psk_fit_words(c->s_opens, psk_xo_file_opens(f));
    psk_fit_words(c->s_leaves, psk_xo_file_leaves());
    psk_fit_words(c->s_note, capture ? psk_xo_file_open_note(st) : "");
    psk_set_hidden(c->s_note, !capture || st == PSK_XO_OPEN_CAN);
    /* an export has no OPEN here and no EXPORT…: DELETE alone, CLOSE the safe one */
    psk_set_hidden(lv_obj_get_parent(c->s_open), !capture);
    psk_button_look(c->s_open, true, capture && st != PSK_XO_OPEN_BUSY);
    psk_button_look(c->s_export, false, capture && st != PSK_XO_OPEN_BUSY);
    psk_button_look(c->s_delete, false, !(capture && st == PSK_XO_OPEN_IS_OPEN));
    psk_button_look(c->s_close, !capture, true);
}

void psk_ssheet_show(struct psk_app *a, const struct psk_file *f)
{
    struct psk_capui *c = &a->cap;

    if (!f || !c->sheet) {
        return;
    }
    c->file = *f;
    a->cap_said[0] = '\0';
    if (lv_obj_get_parent(c->sheet) != a->frame) {
        lv_obj_set_parent(c->sheet, a->frame);
    }
    psk_set_hidden(c->sheet, false);
    psk_ssheet_paint(a);
    lv_obj_scroll_to_y(c->sheet, 0, LV_ANIM_OFF);
    lv_obj_move_foreground(c->sheet);
}

void psk_ssheet_hide(struct psk_app *a)
{
    struct psk_capui *c = &a->cap;

    if (!c->sheet) {
        return;
    }
    psk_set_hidden(c->sheet, true);
    if (c->s_park && lv_obj_get_parent(c->sheet) != c->s_park) {
        lv_obj_set_parent(c->sheet, c->s_park);
    }
}

bool psk_ssheet_shown(const struct psk_app *a)
{
    return a->cap.sheet && lv_obj_get_parent(a->cap.sheet) == a->frame &&
           !lv_obj_has_flag(a->cap.sheet, LV_OBJ_FLAG_HIDDEN);
}
