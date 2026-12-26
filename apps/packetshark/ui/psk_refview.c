/*
 * PacketShark's COMPARE sheet (ADR-016 amendment 14; docs/apps/packetshark/
 * REFERENCE.md §4, DS §59.22): a stopped or reopened capture held against
 * one kept from the same place.
 *
 * First the places that have a reference, those with this capture's gateway
 * on top, and under them a field and a button that keep this capture as a
 * place's. A tap on a place shows the comparison in the same lines. The
 * words are psk_ref.c's; the shell opens no reference, only the helper does.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static lv_obj_t *wrapping(lv_obj_t *parent, enum pos_style_role role)
{
    lv_obj_t *lb = pocketui_label(parent, "", role);

    lv_label_set_long_mode(lb, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lb, LV_PCT(100));
    return lb;
}

/* ---- asking the helper -------------------------------------------------------------------- */

static void ask_places(struct psk_app *a)
{
    struct psk_refui *u = &a->rf;
    int i;

    u->nfile = psk_files_list(u->file, PSK_REF_LINES, PSK_FILES_REFERENCES, NULL);
    a->model->ref.nitem = 0;
    for (i = 0; i < u->nfile; i++) {
        char place[PPC_REF_PLACE];

        if (ppc_ref_place_of(u->file[i].name, place, sizeof(place)) == 0) {
            psk_session_ref(a->session, "look", place);
        }
    }
}

static void compare(struct psk_app *a, const char *place)
{
    struct psk_ref *r = &a->model->ref;

    snprintf(a->rf.place, sizeof(a->rf.place), "%s", place);
    r->state = PSK_REF_ASKED;
    if (psk_session_ref(a->session, "compare", place) != 0) {
        r->state = PSK_REF_REFUSED;
        snprintf(r->at.code, sizeof(r->at.code), "gone");
    }
    psk_refsheet_paint(a);
    lv_obj_scroll_to_y(a->rf.sheet, 0, LV_ANIM_OFF);
}

static bool place_there(const struct psk_app *a, const char *place)
{
    char p[PPC_REF_PLACE];
    int i;

    for (i = 0; i < a->rf.nfile; i++) {
        if (ppc_ref_place_of(a->rf.file[i].name, p, sizeof(p)) == 0 && strcmp(p, place) == 0) {
            return true;
        }
    }
    return false;
}

/* Kept as the place typed. A place that has one is asked about first: the
 * button turns to REPLACE, and a second tap does it. */
static void keep(struct psk_app *a)
{
    struct psk_refui *u = &a->rf;
    char place[PPC_REF_PLACE];

    if (pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_hide();
    }
    if (u->keeping) {
        return;
    }
    u->said = "";
    if (psk_ref_place_from(lv_textarea_get_text(u->field), place, sizeof(place)) != 0) {
        u->said = "name";
    } else if (place_there(a, place) && strcmp(u->replace, place) != 0) {
        snprintf(u->replace, sizeof(u->replace), "%s", place);
    } else if (!place_there(a, place) && u->nfile >= (int)PPC_REF_FILES) {
        u->said = "full";
    } else if (psk_session_ref(a->session, "save", place) != 0) {
        u->said = "gone";
    } else {
        u->keeping = true;
        u->replace[0] = '\0';
    }
    psk_refsheet_paint(a);
}

void psk_ref_saved(struct psk_app *a)
{
    struct psk_refui *u = &a->rf;

    if (!u->keeping) {
        return;
    }
    snprintf(u->code, sizeof(u->code), "%s", a->model->ref.saved_code);
    if (strcmp(u->code, "ok") == 0) {
        u->kept = true;
        lv_textarea_set_text(u->field, ""); /* while keeping still says that nobody typed it */
        ask_places(a);
    }
    u->said = u->code;
    u->keeping = false;
}

/* ---- events ---------------------------------------------------------------------------------- */

static void on_row(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    unsigned i = (unsigned)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    char place[PPC_REF_PLACE];

    if (!a->rf.place[0] && i < a->rf.n && a->rf.line[i].go &&
        ppc_ref_place_of(a->rf.file[a->rf.order[i]].name, place, sizeof(place)) == 0) {
        compare(a, place);
    }
}

static void on_keep(lv_event_t *e)
{
    keep(lv_event_get_user_data(e));
}

static void on_back(lv_event_t *e)
{
    psk_refsheet_back(lv_event_get_user_data(e));
}

static void on_field(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    if (!a->wide && !pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_show(POCKETOS_KB_DONE, NULL, NULL);
    }
    lv_obj_scroll_to_view_recursive(a->rf.field, LV_ANIM_OFF);
}

static void on_typed(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    /* another name: what was said, and what REPLACE meant, was of the old one */
    if (!a->rf.keeping && (a->rf.replace[0] || a->rf.said[0])) {
        a->rf.replace[0] = '\0';
        a->rf.said = "";
        psk_refsheet_paint(a);
    }
}

/* Esc in the field: one level back, as in the filter sheet (psk_sheets.c). */
static void on_key(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    if (lv_event_get_key(e) == LV_KEY_ESC) {
        lv_textarea_delete_char(a->rf.field);
        a->back_pending = true;
    }
}

/* ---- the sheet ------------------------------------------------------------------------------- */

void psk_refsheet_build(struct psk_app *a)
{
    struct psk_refui *u = &a->rf;
    lv_obj_t *card;
    lv_obj_t *b;
    int i;

    u->said = "";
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
    lv_obj_set_style_pad_row(card, 8, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    u->title = wrapping(card, POS_STYLE_TITLE);
    u->note = wrapping(card, POS_STYLE_TEXT_SECONDARY);
    for (i = 0; i < PSK_REF_LINES; i++) {
        lv_obj_t *r = psk_box(card);
        lv_obj_t *left = psk_box(r);

        lv_obj_set_width(r, LV_PCT(100));
        lv_obj_set_height(r, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(r, POCKETUI_TOUCH_MIN, 0);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(r, 8, 0);
        lv_obj_set_style_pad_ver(r, 8, 0);
        pos_style_add(r, POS_STYLE_DIVIDER, 0);
        pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(r, (void *)(intptr_t)i);
        lv_obj_add_event_cb(r, on_row, LV_EVENT_CLICKED, a);
        lv_obj_set_width(left, 1);
        lv_obj_set_flex_grow(left, 1);
        lv_obj_set_height(left, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(left, 2, 0);
        lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
        u->tag[i] = pocketui_label(left, "", POS_STYLE_CAPTION);
        u->text[i] = wrapping(left, POS_STYLE_VALUE);
        u->why[i] = wrapping(left, POS_STYLE_CAPTION);
        u->chev[i] = pocketui_label(r, LV_SYMBOL_RIGHT, POS_STYLE_SYMBOL);
        pos_style_add(u->chev[i], POS_STYLE_ACCENT_TEXT, 0);
        u->row[i] = r;
        u->toned[i] = false;
    }
    /* keep this capture as a place's */
    u->keep_box = psk_box(card);
    lv_obj_set_width(u->keep_box, LV_PCT(100));
    lv_obj_set_height(u->keep_box, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(u->keep_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(u->keep_box, 8, 0);
    lv_obj_set_style_margin_top(u->keep_box, 8, 0);
    lv_obj_add_flag(u->keep_box, LV_OBJ_FLAG_OVERFLOW_VISIBLE); /* the field's focus ring lies outside it */
    pocketui_label(u->keep_box, "KEEP THIS CAPTURE AS A REFERENCE", POS_STYLE_CAPTION);
    u->field = pocketui_text_field(u->keep_box, "Name of the place", true);
    lv_textarea_set_max_length(u->field, PPC_REF_PLACE - 1u);
    lv_group_remove_obj(u->field); /* in the focus group only while the sheet shows (M9) */
    lv_obj_add_event_cb(u->field, on_field, LV_EVENT_CLICKED, a);
    lv_obj_add_event_cb(u->field, on_keep, LV_EVENT_READY, a);
    lv_obj_add_event_cb(u->field, on_key, LV_EVENT_KEY, a);
    lv_obj_add_event_cb(u->field, on_typed, LV_EVENT_VALUE_CHANGED, a);
    u->keep = psk_button(u->keep_box, "KEEP AS REFERENCE", true, on_keep, a);
    lv_obj_set_width(u->keep, LV_PCT(100));
    lv_obj_set_height(u->keep, POCKETUI_TOUCH_MIN);
    u->kept_note = wrapping(u->keep_box, POS_STYLE_CAPTION);
    u->keeps = wrapping(u->keep_box, POS_STYLE_CAPTION);
    psk_text(u->keeps, psk_ref_keeps());

    b = psk_button(card, "CLOSE", false, on_back, a);
    lv_obj_set_width(b, LV_PCT(100));
    lv_obj_set_height(b, POCKETUI_TOUCH_MIN);
    lv_obj_set_style_margin_top(b, 8, 0);
    u->close = b;
    lv_obj_add_flag(u->sheet, LV_OBJ_FLAG_HIDDEN);
    /* Off the active screen until it shows, as CAPTURES' sheet. */
    u->park = lv_obj_create(NULL);
    lv_obj_remove_style_all(u->park);
    lv_obj_set_parent(u->sheet, u->park);
}

void psk_refsheet_destroy(struct psk_app *a)
{
    if (a->rf.park) {
        lv_obj_delete(a->rf.park);
        a->rf.park = NULL;
    }
}

bool psk_refsheet_shown(const struct psk_app *a)
{
    return a->rf.sheet && lv_obj_get_parent(a->rf.sheet) == a->frame && !lv_obj_has_flag(a->rf.sheet, LV_OBJ_FLAG_HIDDEN);
}

void psk_refsheet_paint(struct psk_app *a)
{
    struct psk_refui *u = &a->rf;
    int64_t now = (int64_t)time(NULL);
    char b[400];
    char p[PPC_REF_PLACE];
    unsigned i;

    if (!psk_refsheet_shown(a)) {
        return;
    }
    if (u->place[0]) {
        psk_text(u->title, psk_ref_place_text(u->place, p, sizeof(p)));
        psk_text(u->note, psk_ref_rows_note(a->model, now, b, sizeof(b)));
        u->n = psk_ref_rows(a->model, u->line, PSK_REF_LINES);
    } else {
        psk_text(u->title, "Compare");
        psk_text(u->note, psk_ref_places_note(u->nfile));
        u->n = psk_ref_places(a->model, u->file, u->nfile, now, u->line, u->order, PSK_REF_LINES);
    }
    for (i = 0; i < PSK_REF_LINES; i++) {
        const struct psk_ref_line *l = &u->line[i];

        psk_set_hidden(u->row[i], i >= u->n);
        if (i >= u->n) {
            continue;
        }
        psk_text(u->tag[i], l->tag);
        psk_set_hidden(u->tag[i], !l->tag[0]);
        if (l->differs != u->toned[i]) {
            u->toned[i] = l->differs;
            if (l->differs) {
                pos_style_add(u->tag[i], POS_STYLE_ACCENT_TEXT, 0);
            } else {
                lv_obj_remove_style(u->tag[i], pos_style(POS_STYLE_ACCENT_TEXT), 0);
            }
        }
        psk_fit_words(u->text[i], l->text);
        psk_text(u->why[i], l->why);
        psk_set_hidden(u->why[i], !l->why[0]);
        psk_set_hidden(u->chev[i], !l->go);
        if (l->go) {
            lv_obj_add_flag(u->row[i], LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_clear_flag(u->row[i], LV_OBJ_FLAG_CLICKABLE);
        }
    }
    psk_set_hidden(u->keep_box, u->place[0] != '\0');
    psk_text(lv_obj_get_child(u->keep, 0), u->keeping ? "KEEPING\xe2\x80\xa6" : u->replace[0] ? "REPLACE" : "KEEP AS REFERENCE");
    if (u->replace[0]) {
        snprintf(b, sizeof(b), "%s has a reference already. REPLACE puts this capture in its place.",
                 psk_ref_place_text(u->replace, p, sizeof(p)));
        psk_text(u->kept_note, b);
    } else {
        psk_text(u->kept_note, u->said[0] == '\0' ? "" : strcmp(u->said, "ok") == 0 ? "DONE \xc2\xb7 IT IS ON THE LIST ABOVE" : psk_ref_code_text(u->said));
    }
    psk_set_hidden(u->kept_note, lv_label_get_text(u->kept_note)[0] == '\0');
    psk_text(lv_obj_get_child(u->close, 0), u->place[0] ? "BACK" : "CLOSE");
}

void psk_refsheet_show(struct psk_app *a, bool on)
{
    struct psk_refui *u = &a->rf;

    if (!u->sheet) {
        return;
    }
    if (on) {
        if (!psk_ref_offered_now(a)) {
            return;
        }
        u->place[0] = u->replace[0] = '\0';
        u->said = "";
        u->keeping = u->kept = false;
        if (lv_obj_get_parent(u->sheet) != a->frame) {
            lv_obj_set_parent(u->sheet, a->frame);
        }
        if (!lv_obj_get_group(u->field)) {
            pos_input_add_obj(u->field);
        }
        ask_places(a);
        psk_set_hidden(u->sheet, false);
        psk_refsheet_paint(a);
        lv_obj_scroll_to_y(u->sheet, 0, LV_ANIM_OFF);
        lv_obj_move_foreground(u->sheet);
        return;
    }
    if (!psk_refsheet_shown(a)) {
        return;
    }
    psk_set_hidden(u->sheet, true);
    if (pos_input_focused() == u->field) {
        if (pocketos_shell_keyboard_visible()) {
            pocketos_shell_keyboard_hide();
        }
        pos_input_focus(a->frame);
    }
    if (lv_obj_get_group(u->field)) {
        lv_group_remove_obj(u->field);
    }
    lv_obj_set_parent(u->sheet, u->park);
    if (u->kept) {
        psk_saves_refresh(a);
    }
}

/* One level: the comparison to the places, the places to the summary. */
void psk_refsheet_back(struct psk_app *a)
{
    if (a->rf.place[0]) {
        a->rf.place[0] = '\0';
        psk_refsheet_paint(a);
        lv_obj_scroll_to_y(a->rf.sheet, 0, LV_ANIM_OFF);
    } else {
        psk_refsheet_show(a, false);
    }
}
