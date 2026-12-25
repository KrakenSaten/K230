/*
 * The card beside Pip, and what he holds. See db_card.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "db_card.h"

#include "pocketui.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define GAP 8
#define RING_STEP_PM 5 /* the ring moves this much at a time: the owl is redrawn under it */

static void text_of(lv_obj_t *l, const char *text)
{
    if (strcmp(lv_label_get_text(l), text) != 0) {
        lv_label_set_text(l, text);
    }
}

static void hide(lv_obj_t *o, bool hidden)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) != hidden) {
        if (hidden) {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static lv_obj_t *box(lv_obj_t *parent, lv_flex_flow_t flow)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(o, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, flow);
    lv_obj_set_style_pad_row(o, GAP, 0);
    lv_obj_set_style_pad_column(o, GAP, 0);
    return o;
}

static lv_obj_t *words(lv_obj_t *parent, enum pos_style_role role)
{
    lv_obj_t *l = pocketui_label(parent, "", role);

    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

/* ---- the picture ------------------------------------------------------------- */

static void line(lv_layer_t *layer, int x1, int y1, int x2, int y2, int width, lv_color_t color)
{
    lv_draw_line_dsc_t dsc;

    lv_draw_line_dsc_init(&dsc);
    dsc.p1.x = x1;
    dsc.p1.y = y1;
    dsc.p2.x = x2;
    dsc.p2.y = y2;
    dsc.width = width;
    dsc.color = color;
    dsc.round_start = 1;
    dsc.round_end = 1;
    lv_draw_line(layer, &dsc);
}

static void block(lv_layer_t *layer, int x, int y, int w, int h, int radius, lv_color_t color)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };

    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = color;
    dsc.radius = radius;
    lv_draw_rect(layer, &dsc, &a);
}

static void ring(lv_layer_t *layer, int cx, int cy, int r, int width, int permille, lv_color_t color)
{
    lv_draw_arc_dsc_t dsc;
    int sweep = 360 * permille / 1000;

    if (sweep <= 0) {
        return;
    }
    lv_draw_arc_dsc_init(&dsc);
    dsc.center.x = cx;
    dsc.center.y = cy;
    dsc.radius = r;
    dsc.width = width;
    dsc.color = color;
    /* From twelve o'clock, clockwise. */
    dsc.start_angle = sweep >= 360 ? 0 : 270;
    dsc.end_angle = sweep >= 360 ? 360 : (270 + sweep) % 360;
    dsc.rounded = sweep < 360;
    lv_draw_arc(layer, &dsc);
}

/* Confetti round the scene, in the drawing's 256ths: always the same pieces,
 * so nothing moves and reduced motion has nothing to stop. */
static const struct {
    unsigned char x, y, tall, ink;
} confetti[] = { { 38, 60, 0, 0 },   { 70, 30, 1, 1 },  { 104, 18, 0, 2 }, { 150, 22, 1, 0 }, { 192, 30, 0, 1 },
                 { 222, 62, 1, 2 },  { 22, 118, 1, 1 }, { 232, 126, 0, 0 }, { 28, 160, 0, 2 }, { 226, 162, 1, 1 } };

static void on_draw(lv_event_t *e)
{
    const struct db_card *c = lv_event_get_user_data(e);
    lv_obj_t *obj = lv_event_get_current_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_color_t accent = pos_theme_color(POS_COLOR_ACCENT_PRIMARY);
    lv_color_t light = pos_theme_color(POS_COLOR_TEXT_PRIMARY);
    lv_color_t dark = pos_theme_color(POS_COLOR_BG);
    lv_area_t a;
    int side;

    lv_obj_get_coords(obj, &a);
    side = lv_area_get_width(&a);
#define U(v) ((v) * side / 256)
    if (c->shown == DB_CARD_FOCUS || c->shown == DB_CARD_BREAK) {
        int cx = a.x1 + side / 2;
        int cy = a.y1 + U(130);
        int r = U(121);

        ring(layer, cx, cy, r, LV_MAX(4, U(4)), 1000, pos_theme_color(POS_COLOR_SURFACE_RAISED));
        ring(layer, cx, cy, r, LV_MAX(4, U(4)), c->ring, accent);
    } else if (c->shown == DB_CARD_MAIL) {
        int x = a.x1 + U(97);
        int y = a.y1 + U(155);
        int w = U(62);
        int h = U(42);
        int t = LV_MAX(2, U(2));

        block(layer, x, y, w, h, U(3), light);
        line(layer, x + t, y + h - t, x + w * 36 / 100, y + h * 48 / 100, t, dark);
        line(layer, x + w - t, y + h - t, x + w * 64 / 100, y + h * 48 / 100, t, dark);
        line(layer, x + t, y + t, x + w / 2, y + h * 60 / 100, t, dark);
        line(layer, x + w - t, y + t, x + w / 2, y + h * 60 / 100, t, dark);
        /* The beak's tip, over the letter's edge: it holds it. */
        line(layer, a.x1 + U(124), a.y1 + U(149), a.x1 + U(128), a.y1 + U(159), LV_MAX(3, U(4)), accent);
        line(layer, a.x1 + U(132), a.y1 + U(149), a.x1 + U(128), a.y1 + U(159), LV_MAX(3, U(4)), accent);
    } else if (c->shown == DB_CARD_FOCUS_DONE) {
        lv_color_t ink[3] = { accent, light, pos_theme_color(POS_COLOR_ACCENT_SECONDARY) };
        unsigned k;

        for (k = 0; k < sizeof(confetti) / sizeof(confetti[0]); k++) {
            block(layer, a.x1 + U(confetti[k].x), a.y1 + U(confetti[k].y), confetti[k].tall ? U(4) : U(8),
                  confetti[k].tall ? U(8) : U(4), 1, ink[confetti[k].ink]);
        }
    }
#undef U
}

/* ---- building ------------------------------------------------------------------ */

void db_card_init(struct db_card *c, lv_obj_t *parent, lv_obj_t *face, db_card_button_fn button,
                  db_card_primary_fn primary, lv_event_cb_t cb, void *user)
{
    int k;

    c->primary = primary;
    c->root = box(parent, LV_FLEX_FLOW_COLUMN);
    c->tag = words(c->root, POS_STYLE_CAPTION);
    pos_style_add(c->tag, POS_STYLE_ACCENT_TEXT, 0);
    c->head = words(c->root, POS_STYLE_HERO_48);
    c->clock = words(c->root, POS_STYLE_LAUNCH_CLOCK);
    c->text = words(c->root, POS_STYLE_ROW_TITLE);
    lv_obj_set_style_pad_bottom(c->text, GAP, 0);
    for (k = 0; k < DB_CARD_BUTTONS; k++) {
        if (k % 2 == 0) {
            c->row[k / 2] = box(c->root, LV_FLEX_FLOW_ROW);
        }
        c->btn[k] = button(c->row[k / 2], "", cb, user);
        lv_obj_set_width(c->btn[k], 1);
        lv_obj_set_flex_grow(c->btn[k], 1);
    }
    lv_obj_add_flag(c->root, LV_OBJ_FLAG_HIDDEN);
    c->fx = lv_obj_create(face);
    lv_obj_remove_style_all(c->fx);
    lv_obj_remove_flag(c->fx, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(c->fx, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(c->fx, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(c->fx, on_draw, LV_EVENT_DRAW_MAIN, c);
}

void db_card_place(struct db_card *c, int left, int top, int side)
{
    lv_obj_set_size(c->fx, side, side);
    lv_obj_set_pos(c->fx, left, top);
}

/* ---- the words ------------------------------------------------------------------- */

struct said {
    char tag[32];
    char head[40];
    bool clock;
    char text[200];
    struct {
        char label[24];
        enum db_card_act act;
    } btn[DB_CARD_BUTTONS]; /* the first is the primary one */
};

static void press(struct said *s, int k, enum db_card_act act, const char *label)
{
    s->btn[k].act = act;
    snprintf(s->btn[k].label, sizeof(s->btn[k].label), "%s", label);
}

static void countdown(struct said *s, const struct db_card_facts *f)
{
    int64_t sec = (f->left_ms + 999) / 1000;

    s->clock = true;
    snprintf(s->head, sizeof(s->head), "%02" PRId64 ":%02" PRId64, sec / 60, sec % 60);
}

static void say(struct said *s, enum db_day_card card, const struct db_card_facts *f)
{
    char label[24];

    memset(s, 0, sizeof(*s));
    snprintf(label, sizeof(label), "FOCUS %d", f->focus_min);
    switch (card) {
    case DB_CARD_SOON:
        snprintf(s->tag, sizeof(s->tag), "IN %d MINUTE%s", f->alarm_minutes, f->alarm_minutes == 1 ? "" : "S");
        snprintf(s->head, sizeof(s->head), "%s", f->alarm[0] ? f->alarm : "Alarm");
        snprintf(s->text, sizeof(s->text), "Rings at %02d:%02d. Pip says this once.", f->alarm_hour, f->alarm_minute);
        press(s, 0, DB_ACT_GOT_IT, "GOT IT");
        press(s, 1, DB_ACT_OPEN_CLOCK, "OPEN CLOCK");
        break;
    case DB_CARD_MAIL:
        snprintf(s->tag, sizeof(s->tag), "RIFT");
        snprintf(s->head, sizeof(s->head), "You have mail");
        snprintf(s->text, sizeof(s->text),
                 "%d unread message%s. Names and text stay in RIFT, so nobody passing your desk can read them.",
                 f->unread, f->unread == 1 ? "" : "s");
        press(s, 0, DB_ACT_OPEN_RIFT, "OPEN RIFT");
        press(s, 1, DB_ACT_LATER, "LATER");
        break;
    case DB_CARD_FOCUS:
        snprintf(s->tag, sizeof(s->tag), "FOCUS");
        countdown(s, f);
        snprintf(s->text, sizeof(s->text), "%s%s%sPip keeps quiet, and holds mail until you are done. Alarms still ring.",
                 f->until[0] ? "Until " : "", f->until, f->until[0] ? ". " : "");
        press(s, 0, DB_ACT_EXTEND, "+ 5 MIN");
        press(s, 1, DB_ACT_STOP, "END");
        break;
    case DB_CARD_FOCUS_DONE:
        snprintf(s->tag, sizeof(s->tag), "%d MINUTES", f->run_min);
        snprintf(s->head, sizeof(s->head), "Well done!");
        if (f->mail_since > 0) {
            snprintf(s->text, sizeof(s->text),
                     "%d message%s came while you worked. %s can wait, if you want a break first.", f->mail_since,
                     f->mail_since == 1 ? "" : "s", f->mail_since == 1 ? "It" : "They");
        } else {
            snprintf(s->text, sizeof(s->text), "How about a short break?");
        }
        press(s, 0, DB_ACT_BREAK, "BREAK 5 MIN");
        press(s, 1, DB_ACT_DISMISS, "DONE");
        press(s, 2, DB_ACT_FOCUS, label);
        if (f->mail_since > 0) {
            press(s, 3, DB_ACT_OPEN_RIFT, "OPEN RIFT");
        }
        break;
    case DB_CARD_BREAK:
        snprintf(s->tag, sizeof(s->tag), "BREAK");
        countdown(s, f);
        snprintf(s->text, sizeof(s->text), "Look at something far away. Pip keeps the time.");
        press(s, 0, DB_ACT_EXTEND, "+ 5 MIN");
        press(s, 1, DB_ACT_STOP, "END");
        break;
    case DB_CARD_BREAK_DONE:
        snprintf(s->tag, sizeof(s->tag), "BREAK OVER");
        snprintf(s->head, sizeof(s->head), "Ready?");
        snprintf(s->text, sizeof(s->text), "Pip is, too.");
        press(s, 0, DB_ACT_FOCUS, label);
        press(s, 1, DB_ACT_DISMISS, "DONE");
        break;
    case DB_CARD_REST:
        snprintf(s->tag, sizeof(s->tag), "90 MINUTES");
        snprintf(s->head, sizeof(s->head), "A little break?");
        snprintf(s->text, sizeof(s->text), "It has been a while since the last one. Pip asks once.");
        press(s, 0, DB_ACT_BREAK, "BREAK 5 MIN");
        press(s, 1, DB_ACT_DISMISS, "NOT NOW");
        break;
    default:
        break;
    }
}

void db_card_show(struct db_card *c, enum db_day_card card, const struct db_card_facts *f)
{
    bool running = card == DB_CARD_FOCUS || card == DB_CARD_BREAK;
    struct said s;
    int k;

    if (card != c->shown) {
        c->shown = card;
        c->ring = -1;
        hide(c->fx, !running && card != DB_CARD_MAIL && card != DB_CARD_FOCUS_DONE);
        lv_obj_invalidate(c->fx);
    }
    hide(c->root, card == DB_CARD_NONE);
    if (card == DB_CARD_NONE) {
        memset(c->act, 0, sizeof(c->act));
        return;
    }
    if (running) {
        int pm = (f->left_pm + RING_STEP_PM - 1) / RING_STEP_PM * RING_STEP_PM;

        if (pm != c->ring) {
            c->ring = pm;
            lv_obj_invalidate(c->fx);
        }
    }
    say(&s, card, f);
    text_of(c->tag, s.tag);
    text_of(s.clock ? c->clock : c->head, s.head);
    hide(c->clock, !s.clock);
    hide(c->head, s.clock);
    text_of(c->text, s.text);
    for (k = 0; k < DB_CARD_BUTTONS; k++) {
        c->act[k] = s.btn[k].act;
        hide(c->btn[k], s.btn[k].act == DB_ACT_CARD_NONE);
        text_of(lv_obj_get_child(c->btn[k], 0), s.btn[k].label);
        /* A running session has nothing to urge. */
        c->primary(c->btn[k], k == 0 && !running);
    }
    hide(c->row[1], s.btn[2].act == DB_ACT_CARD_NONE);
}

enum db_card_act db_card_pressed(const struct db_card *c, const lv_obj_t *btn)
{
    int k;

    for (k = 0; k < DB_CARD_BUTTONS; k++) {
        if (c->btn[k] == btn) {
            return c->act[k];
        }
    }
    return DB_ACT_CARD_NONE;
}

enum db_card_act db_card_enter(const struct db_card *c)
{
    return c->act[0];
}

enum db_card_act db_card_leave(const struct db_card *c)
{
    switch (c->shown) {
    case DB_CARD_SOON:
        return DB_ACT_GOT_IT;
    case DB_CARD_MAIL:
        return DB_ACT_LATER;
    case DB_CARD_FOCUS_DONE:
    case DB_CARD_BREAK_DONE:
    case DB_CARD_REST:
        return DB_ACT_DISMISS;
    default:
        return DB_ACT_CARD_NONE;
    }
}
