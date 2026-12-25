/*
 * The card beside Pip, and what he holds: the words and buttons for one
 * db_day_card, and the picture over the perch that goes with it - a letter
 * in his beak, the ring of a session, confetti at its end.
 *
 * db_day.h decides which card; this file only says and draws it, and tells
 * the app which button was pressed. The pictures are drawn, not objects, so
 * a theme or a mode change repaints them by itself.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DB_CARD_H
#define DB_CARD_H

#include "db_day.h"
#include "lvgl.h"

enum db_card_act {
    DB_ACT_CARD_NONE = 0,
    DB_ACT_GOT_IT,
    DB_ACT_OPEN_CLOCK,
    DB_ACT_OPEN_RIFT,
    DB_ACT_LATER,
    DB_ACT_EXTEND,
    DB_ACT_STOP,
    DB_ACT_BREAK,
    DB_ACT_FOCUS,
    DB_ACT_DISMISS
};

#define DB_CARD_BUTTONS 4

/* What a card is told: the facts its words need. */
struct db_card_facts {
    const char *alarm;   /* what the owner called it, or "" */
    int alarm_minutes;
    int alarm_hour;
    int alarm_minute;
    int unread;
    int mail_since;      /* came during the session */
    int64_t left_ms;
    int left_pm;
    const char *until;   /* "13:25", or "" while the clock is not set */
    int run_min;
    int focus_min;       /* the length FOCUS starts with */
};

typedef lv_obj_t *(*db_card_button_fn)(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user);
typedef void (*db_card_primary_fn)(lv_obj_t *btn, bool primary);

struct db_card {
    lv_obj_t *root;
    lv_obj_t *tag;
    lv_obj_t *head;
    lv_obj_t *clock;     /* the countdown, in digits of its own */
    lv_obj_t *text;
    lv_obj_t *row[2];
    lv_obj_t *btn[DB_CARD_BUTTONS];
    enum db_card_act act[DB_CARD_BUTTONS];
    db_card_primary_fn primary;
    /* The picture over the perch. */
    lv_obj_t *fx;
    enum db_day_card shown;
    int ring;            /* per-mille drawn */
};

/* The buttons are made by the app's own maker, so they are the app's; cb
 * gets user, and db_card_pressed() says which it was. */
void db_card_init(struct db_card *c, lv_obj_t *parent, lv_obj_t *face, db_card_button_fn button,
                  db_card_primary_fn primary, lv_event_cb_t cb, void *user);
/* Say this card (NONE hides it). Cheap to call again: what has not changed
 * is not touched. */
void db_card_show(struct db_card *c, enum db_day_card card, const struct db_card_facts *f);
/* The perch moved or changed size. */
void db_card_place(struct db_card *c, int left, int top, int side);
enum db_card_act db_card_pressed(const struct db_card *c, const lv_obj_t *btn);
/* The first button's act (Enter), and the one that lets the card go
 * (Back, Esc): NONE while a session runs, which only END ends. */
enum db_card_act db_card_enter(const struct db_card *c);
enum db_card_act db_card_leave(const struct db_card *c);

#endif
