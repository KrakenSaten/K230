/*
 * The mark and the sheet of work behind another screen. See shell_live.h.
 *
 * Copyright (c) 2026 Doors authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "shell_live.h"

#include "lvgl.h"
#include "pocketlog/pocketlog.h"
#include "pocketui.h"
#include "pos_styles.h"
#include "shell_lock.h"
#include "shell_notice.h"
#include "shell_power.h"

#include <stdio.h>
#include <string.h>

#define MARK_TOP 4
#define MARK_H 32
#define MARK_REACH 4 /* up to the panel's edge, past which nothing lies, and no further down:
                      * in landscape an app's tabs begin there, and a reach of 12
                      * took their upper half (H-BG-2, 2026-12-26) */
#define MARK_DOT 12
#define SHEET_BTN_H 56
#define SHEET_GAP 8
#define SHEET_MAX_W 480

enum sheet { SHEET_NONE = 0, SHEET_WORK, SHEET_TURN };

static struct {
    struct shell_live_hooks hooks;
    bool on;
    struct pocketos_live now; /* its strings point into the three below */
    char app_id[32];
    char label[24];
    char title[64];
    lv_obj_t *mark;
    lv_obj_t *dot;
    lv_obj_t *word;
    /* the sheet */
    enum sheet kind;
    lv_obj_t *scrim;
    lv_obj_t *body;
    lv_obj_t *discard;
    bool discard_asked;
    char turn_app[32];
    char turn_name[32];
    /* what ended while the screen was off */
    bool told_late;
    char late_app[32];
    char late_title[64];
    char late_body[160];
} lw;

static void say(const char *app_id, const char *title, const char *body, void (*on_open)(void *user))
{
    struct pocketos_notice n = { .app_id = app_id, .source = "DOORS", .title = title, .body = body, .accent = -1,
                                 .on_open = on_open, .hold_ms = 6000 };

    shell_notice_post(&n);
}

static void words(char *buf, size_t n)
{
    buf[0] = '\0';
    if (lw.now.describe) {
        lw.now.describe(buf, n);
    }
}

/* ---- the sheet ------------------------------------------------------------------------------ */

static void sheet_close(void)
{
    if (!lw.scrim) {
        return;
    }
    lv_obj_add_flag(lw.scrim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_delete_async(lw.scrim); /* a tap on one of its own buttons may be what closes it */
    lw.scrim = NULL;
    lw.body = NULL;
    lw.discard = NULL;
    lw.kind = SHEET_NONE;
    lw.discard_asked = false;
}

static void on_close(lv_event_t *e)
{
    (void)e;
    sheet_close();
}

static void on_scrim(lv_event_t *e)
{
    if (lv_event_get_target(e) == lw.scrim) {
        sheet_close();
    }
}

static void on_open(lv_event_t *e)
{
    (void)e;
    if (shell_lock_is_locked() || !lw.on) {
        return;
    }
    sheet_close();
    lw.hooks.open_app(lw.app_id);
}

static void on_stop(lv_event_t *e)
{
    void (*stop)(void) = lw.now.stop;

    (void)e;
    sheet_close();
    if (lw.on && !lw.now.ended && stop) {
        LOG_INFO("live: %s stopped from the mark", lw.app_id);
        stop();
    }
}

static void on_discard(lv_event_t *e)
{
    void (*discard)(void) = lw.now.discard;

    (void)e;
    if (shell_lock_is_locked() || !lw.on || !lw.now.ended) {
        return;
    }
    if (!lw.discard_asked) {
        lw.discard_asked = true; /* it cannot be had back: a second tap */
        lv_label_set_text(lv_obj_get_child(lw.discard, 0), "Tap again to discard");
        return;
    }
    sheet_close();
    if (discard) {
        LOG_INFO("live: %s discarded from the mark", lw.app_id);
        discard();
    }
}

/* OPEN AND END IT: the work ends as STOP and DISCARD would end it, and the
 * app opens, which turns the display. */
static void on_turn(lv_event_t *e)
{
    char id[32];
    void (*end)(void) = lw.now.end;

    (void)e;
    snprintf(id, sizeof(id), "%s", lw.turn_app);
    sheet_close();
    if (end) {
        LOG_INFO("live: %s ended for %s, which turns the display", lw.app_id, id);
        end();
    }
    if (!lw.on) {
        lw.hooks.open_app(id);
    }
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, bool accent)
{
    lv_obj_t *b = pocketui_button(parent, text, cb, NULL);

    lv_obj_set_height(b, SHEET_BTN_H);
    /* Touch only, like the power menu's: the focus of what is under it stays. */
    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_group_remove_obj(b);
    if (!accent) {
        lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
        lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY_PRESSED), LV_STATE_PRESSED);
        pos_style_add(b, POS_STYLE_BUTTON_SECONDARY, 0);
    }
    return b;
}

static void sheet_open(enum sheet kind)
{
    char text[256];
    lv_obj_t *box;
    lv_obj_t *col;

    sheet_close();
    lw.kind = kind;
    lw.scrim = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(lw.scrim);
    pos_style_add(lw.scrim, POS_STYLE_SCREEN, 0);
    lv_obj_set_style_bg_opa(lw.scrim, LV_OPA_70, 0);
    lv_obj_set_size(lw.scrim, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(lw.scrim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(lw.scrim, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(lw.scrim, on_scrim, LV_EVENT_CLICKED, NULL);
    box = pocketui_card(lw.scrim);
    pos_style_add(box, POS_STYLE_SCREEN, 0);
    pos_style_add(box, POS_STYLE_PANEL, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_width(box, LV_PCT(84));
    lv_obj_set_style_max_width(box, SHEET_MAX_W, 0);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_center(box);
    if (kind == SHEET_TURN) {
        snprintf(text, sizeof(text), "%s turns the screen", lw.turn_name);
        pocketui_label(box, text, POS_STYLE_TITLE);
        snprintf(text, sizeof(text), "%s runs in portrait only. Turning the screen restarts it, and that ends this: %s.",
                 lw.turn_name, lw.title);
    } else {
        pocketui_label(box, lw.title, POS_STYLE_TITLE);
        words(text, sizeof(text));
    }
    lw.body = pocketui_label(box, text, POS_STYLE_TEXT_SECONDARY);
    lv_label_set_long_mode(lw.body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lw.body, LV_PCT(100));
    lv_obj_set_style_pad_top(lw.body, 12, 0);
    lv_obj_set_style_pad_bottom(lw.body, 20, 0);
    col = lv_obj_create(box);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, SHEET_GAP, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    if (kind == SHEET_TURN) {
        button(col, "Keep it running", on_close, true);
        button(col, "Open and end it", on_turn, false);
        return;
    }
    if (!shell_lock_is_locked()) {
        button(col, "Open", on_open, lw.now.ended);
    }
    if (!lw.now.ended) {
        button(col, "Stop", on_stop, true);
    } else if (!shell_lock_is_locked() && lw.now.discard) {
        lw.discard = button(col, "Discard", on_discard, false);
    }
    button(col, "Close", on_close, false);
}

void shell_live_sheet(void)
{
    if (lw.on && lw.kind == SHEET_NONE) {
        sheet_open(SHEET_WORK);
    }
}

bool shell_live_asks_turn(const char *app_id, const char *app_name)
{
    if (!lw.on) {
        return false;
    }
    snprintf(lw.turn_app, sizeof(lw.turn_app), "%s", app_id);
    snprintf(lw.turn_name, sizeof(lw.turn_name), "%s", app_name);
    sheet_open(SHEET_TURN);
    return true;
}

/* ---- the mark --------------------------------------------------------------------------------- */

static void on_mark(lv_event_t *e)
{
    (void)e;
    shell_live_sheet();
}

static bool mark_build(void)
{
    lw.mark = lv_obj_create(lv_layer_top());
    if (!lw.mark) {
        return false;
    }
    lv_obj_remove_style_all(lw.mark);
    pos_style_add(lw.mark, POS_STYLE_SCREEN, 0);
    pos_style_add(lw.mark, POS_STYLE_BUTTON_SECONDARY, 0);
    pos_style_add(lw.mark, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(lw.mark, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(lw.mark, MARK_H / 2, 0);
    lv_obj_set_size(lw.mark, LV_SIZE_CONTENT, MARK_H);
    lv_obj_set_style_pad_hor(lw.mark, 12, 0);
    lv_obj_set_style_pad_ver(lw.mark, 0, 0);
    lv_obj_set_style_pad_column(lw.mark, 8, 0);
    lv_obj_set_flex_flow(lw.mark, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(lw.mark, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(lw.mark, LV_ALIGN_TOP_MID, 0, MARK_TOP);
    lv_obj_set_ext_click_area(lw.mark, MARK_REACH);
    lv_obj_add_flag(lw.mark, LV_OBJ_FLAG_CLICKABLE);
    /* An overlay on purpose, and said so to the layout audit. */
    lv_obj_add_flag(lw.mark, POCKETUI_FLAG_NAV_OVERLAY);
    lv_obj_clear_flag(lw.mark, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(lw.mark, on_mark, LV_EVENT_CLICKED, NULL);
    lw.dot = lv_obj_create(lw.mark);
    lw.word = lv_label_create(lw.mark);
    if (!lw.dot || !lw.word) {
        lv_obj_delete(lw.mark);
        lw.mark = NULL;
        return false;
    }
    lv_obj_remove_style_all(lw.dot);
    lv_obj_set_size(lw.dot, MARK_DOT, MARK_DOT);
    lv_obj_clear_flag(lw.dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style_all(lw.word);
    pos_style_add(lw.word, POS_STYLE_CAPTION, 0);
    return true;
}

/* The state by a shape beside the word: running a disc, held a ring, ended a
 * square; the colour says it a second time. */
static void mark_paint(void)
{
    lv_color_t c = lw.now.ended  ? pos_theme_color(POS_COLOR_TEXT_SECONDARY)
                   : lw.now.warn ? pos_theme_color(POS_COLOR_STATUS_WARN)
                                 : pos_theme_color(POS_COLOR_STATUS_ERROR);

    lv_label_set_text(lw.word, lw.label);
    lv_obj_set_style_radius(lw.dot, lw.now.ended ? 0 : LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(lw.dot, c, 0);
    lv_obj_set_style_bg_opa(lw.dot, lw.now.held ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(lw.dot, c, 0);
    lv_obj_set_style_border_width(lw.dot, 3, 0);
}

bool shell_live_mark_visible(void)
{
    return lw.on && lw.mark && lv_obj_is_valid(lw.mark) && lv_obj_get_parent(lw.mark) == lv_layer_top() &&
           !lv_obj_has_flag(lw.mark, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_style_opa(lw.mark, LV_PART_MAIN) == LV_OPA_COVER;
}

static void mark_front(void)
{
    if (lw.scrim) {
        lv_obj_move_foreground(lw.scrim);
    } else {
        lv_obj_move_foreground(lw.mark);
    }
}

void shell_live_init(const struct shell_live_hooks *hooks)
{
    lw.hooks = *hooks;
}

bool shell_live_set(const struct pocketos_live *live)
{
    bool was = lw.on;

    if (!live) {
        if (!was) {
            return true;
        }
        LOG_INFO("live: %s is marked no more", lw.app_id);
        sheet_close();
        lw.on = false;
        memset(&lw.now, 0, sizeof(lw.now));
        if (lw.mark) {
            lv_obj_delete(lw.mark);
            lw.mark = NULL;
        }
        shell_notice_set_top(0);
        lw.hooks.let_go();
        return true;
    }
    if (!lw.mark && !mark_build()) {
        LOG_ERROR("live: the mark of %s cannot be shown", live->app_id);
        return false;
    }
    /* The sheet shows other buttons for work that has ended. */
    if (lw.kind == SHEET_WORK && was && lw.now.ended != live->ended) {
        sheet_close();
    }
    lw.now = *live;
    snprintf(lw.app_id, sizeof(lw.app_id), "%s", live->app_id);
    snprintf(lw.label, sizeof(lw.label), "%s", live->label);
    snprintf(lw.title, sizeof(lw.title), "%s", live->title);
    lw.on = true;
    mark_paint();
    mark_front();
    shell_notice_set_top(MARK_TOP + MARK_H);
    if (!was) {
        LOG_INFO("live: %s marked (%s)", lw.app_id, lw.label);
    }
    return true;
}

bool shell_live_active(void)
{
    return lw.on;
}

bool shell_live_running(void)
{
    return lw.on && !lw.now.ended;
}

void shell_live_tick(void)
{
    if (!lw.on) {
        return;
    }
    if (!shell_live_mark_visible()) {
        void (*end)(void) = lw.now.end;

        LOG_ERROR("live: the mark of %s is gone; its work is ended", lw.app_id);
        if (!lw.mark || !lv_obj_is_valid(lw.mark)) {
            lw.mark = NULL;
        }
        if (end) {
            end();
        }
        return;
    }
    mark_front();
    if (lw.kind == SHEET_WORK && lw.body) {
        char text[256];

        words(text, sizeof(text));
        if (strcmp(lv_label_get_text(lw.body), text) != 0) {
            lv_label_set_text(lw.body, text);
        }
    }
}

/* ---- what is said --------------------------------------------------------------------------- */

static void read_only(void *user)
{
    (void)user;
}

void shell_live_ended(const char *app_id, const char *title, const char *body)
{
    if (shell_power_screen_off()) {
        /* A notice would come and go under the cover. */
        lw.told_late = true;
        snprintf(lw.late_app, sizeof(lw.late_app), "%s", app_id);
        snprintf(lw.late_title, sizeof(lw.late_title), "%s", title);
        snprintf(lw.late_body, sizeof(lw.late_body), "%s", body);
        return;
    }
    say(app_id, title, body, read_only);
}

void shell_live_woke(void)
{
    char text[256];

    if (lw.told_late) {
        lw.told_late = false;
        say(lw.late_app, lw.late_title, lw.late_body, read_only);
        return;
    }
    if (shell_live_running()) {
        words(text, sizeof(text));
        say(lw.app_id, lw.title, text, read_only);
    }
}

void shell_live_locked(void)
{
    sheet_close();
}

bool shell_live_line(char *buf, size_t n)
{
    if (!lw.on) {
        return false;
    }
    snprintf(buf, n, "%s", lw.title);
    return true;
}

const char *shell_live_label(void)
{
    return lw.on ? lw.label : "";
}

void shell_live_sheet_close(void)
{
    sheet_close();
}

bool shell_live_sheet_visible(void)
{
    return lw.kind != SHEET_NONE;
}
