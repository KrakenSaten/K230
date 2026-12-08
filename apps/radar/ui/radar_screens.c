/*
 * PocketRadar screens: the scan screen, which is both standby and the run,
 * and the result screen.
 *
 * Radar 2.0 (DS section 64). The screens are the same objects in the same
 * order they always were - the numbers that persist, the scope, the contact
 * being worked, the action - and the layout rule is untouched. What changed
 * is what they look like and what they say: every colour is one of Radar's
 * inks, through the POS_STYLE_RADAR_ roles laid over the system roles that
 * give each object its type and its size, so nothing here names a colour or a
 * font and tests/style_lint.sh stays green. The scope is drawn by hand
 * (radar_scope.c); so is the result's emblem, below.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "../radar_app.h"

#include "audio_effects/effects.h"
#include "pocketui.h"
#include "radar_scope.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One segment per leaker the sector can absorb, so the bar counts the lives
 * the player has left rather than an abstract percentage. */
#define INTEGRITY_SEGMENTS (RADAR_INTEGRITY_MAX / RADAR_INTEGRITY_MISS)
#define METER_HEIGHT 16
/* ENGAGE is hit often and in a hurry: taller than a Design System button. */
#define ACTION_H 92
/* Down the page there is room under the contact plate, and it goes to the
 * key that is hit most. */
#define ACTION_H_TALL 148
#define SOUND_H 52
/* The two plates abreast: the height of the taller of them. */
#define PLATE_H_WIDE 160

struct radar_scan_ui {
    lv_obj_t *scope;
    /* Everything but the scope, and the boxes that hold it. Down the page the
     * boxes are transparent and stack their children at the panel gap, so the
     * screen reads as a single column; across the page side carries the two
     * plates abreast with ENGAGE under them, and the scope moves out of cards
     * to stand first in the row. */
    lv_obj_t *side;
    lv_obj_t *cards;
    lv_obj_t *hud;
    lv_obj_t *target_card;
    /* HUD strip */
    lv_obj_t *score_caption;
    lv_obj_t *score_value;
    lv_obj_t *streak_value;
    lv_obj_t *level_value;
    lv_obj_t *integrity_caption;
    lv_obj_t *segment[INTEGRITY_SEGMENTS];
    /* target plate */
    lv_obj_t *target_value;
    lv_obj_t *target_chip;
    lv_obj_t *bearing_value;
    lv_obj_t *range_value;
    lv_obj_t *third_caption;
    lv_obj_t *third_value;
    lv_obj_t *action;
    /* After the action, so everything before it keeps its place: the sound
     * switch, offered whenever no run is under way. */
    lv_obj_t *sound;
    /* Last values written, so a 20 Hz clock does not rewrite the strip when
     * nothing behind it has changed. */
    int32_t seen_score;
    uint32_t seen_target;
    int seen_lock;
    int seen_state;
    int seen_armed;
    int seen_integrity;
    int seen_streak;
    int seen_level;
    int seen_sound;
    /* The one alarm a run sounds: the sector reaching its last block. */
    uint8_t critical_said;
};

struct radar_result_ui {
    /* The outcome stays at the top in both shapes; across the page the two
     * plates stand side by side and the one way on sits under them. */
    lv_obj_t *title;
    lv_obj_t *cards;
    lv_obj_t *score_card;
    lv_obj_t *stats_card;
    /* The figures, in two boxes so the plate can hold them in one column down
     * the page and two across it. */
    lv_obj_t *stats_a;
    lv_obj_t *stats_b;
    lv_obj_t *foot;
    lv_obj_t *again;
    lv_obj_t *score;
    lv_obj_t *best;
    lv_obj_t *engaged;
    lv_obj_t *mistakes;
    lv_obj_t *missed;
    lv_obj_t *streak;
    lv_obj_t *level;
    lv_obj_t *watch;
    struct radar_app *app;
};

/* ---- small compositions ------------------------------------------------ */

/* One of Radar's tones on a label, whatever it had. Removing first and adding
 * again keeps the tone on top of the type role under it. */
static void tone(lv_obj_t *obj, enum pos_style_role role)
{
    static const enum pos_style_role tones[] = {
        POS_STYLE_RADAR_TEXT, POS_STYLE_RADAR_TEXT_DIM, POS_STYLE_RADAR_TEXT_HOT,
        POS_STYLE_RADAR_TEXT_AMBER, POS_STYLE_RADAR_TEXT_MAGENTA, POS_STYLE_RADAR_TEXT_RED,
    };
    size_t i;

    if (!obj) {
        return;
    }
    for (i = 0; i < sizeof(tones) / sizeof(tones[0]); i++) {
        lv_obj_remove_style(obj, pos_style(tones[i]), 0);
    }
    pos_style_add(obj, role, 0);
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, enum pos_style_role type,
                       enum pos_style_role tone_role)
{
    lv_obj_t *lb = pocketui_label(parent, text, type);

    pos_style_add(lb, tone_role, 0);
    return lb;
}

/* A key in one of its states. The state roles are colour only and go over
 * the system button role, which keeps the key's geometry and its type. */
static void key_look(lv_obj_t *button, enum pos_style_role role, int clickable)
{
    static const enum pos_style_role looks[] = {
        POS_STYLE_RADAR_KEY, POS_STYLE_RADAR_KEY_GO, POS_STYLE_RADAR_KEY_ENGAGE,
        POS_STYLE_RADAR_KEY_HOLD, POS_STYLE_RADAR_KEY_DISABLED,
    };
    size_t i;

    if (!button) {
        return;
    }
    for (i = 0; i < sizeof(looks) / sizeof(looks[0]); i++) {
        lv_obj_remove_style(button, pos_style(looks[i]), 0);
    }
    pos_style_add(button, role, 0);
    if (clickable) {
        lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_remove_flag(button, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_invalidate(button);
}

static lv_obj_t *key(lv_obj_t *parent, const char *text, enum pos_style_role role,
                     lv_event_cb_t cb, void *user)
{
    lv_obj_t *button = pocketui_button(parent, text, cb, user);

    pos_style_add(button, POS_STYLE_RADAR_KEY_PRESSED, LV_STATE_PRESSED);
    key_look(button, role, 1);
    return button;
}

static void button_set_text(lv_obj_t *button, const char *text)
{
    lv_obj_t *lb = button ? lv_obj_get_child(button, 0) : NULL;

    if (lb && strcmp(lv_label_get_text(lb), text) != 0) {
        lv_label_set_text(lb, text);
    }
}

static lv_obj_t *plate(lv_obj_t *parent)
{
    lv_obj_t *card = pocketui_card(parent);

    pos_style_add(card, POS_STYLE_RADAR_PANEL, 0);
    return card;
}

/* Horizontal band inside a plate. */
static lv_obj_t *band(lv_obj_t *parent, int height, lv_flex_align_t main)
{
    lv_obj_t *row = lv_obj_create(parent);

    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, height);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, main, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

/* A caption above a value, which is how every number on the scan screen is
 * presented. Returns the value label. */
static lv_obj_t *stat(lv_obj_t *parent, const char *caption, enum pos_style_role role)
{
    lv_obj_t *box = lv_obj_create(parent);

    lv_obj_remove_style_all(box);
    lv_obj_set_width(box, LV_SIZE_CONTENT);
    lv_obj_set_height(box, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, 4, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    label(box, caption, POS_STYLE_CAPTION, POS_STYLE_RADAR_TEXT_DIM);
    return label(box, "--", role, POS_STYLE_RADAR_TEXT_HOT);
}

/* A row of the result: pocketui's key and value, in Radar's inks. */
static lv_obj_t *figure(lv_obj_t *parent, const char *name)
{
    lv_obj_t *value = pocketui_kv_row(parent, name, "0");
    lv_obj_t *row = lv_obj_get_parent(value);

    pos_style_add(row, POS_STYLE_RADAR_DIVIDER, 0);
    pos_style_add(lv_obj_get_child(row, 0), POS_STYLE_RADAR_TEXT_DIM, 0);
    pos_style_add(value, POS_STYLE_RADAR_TEXT_HOT, 0);
    return value;
}

/* 12,480 rather than 12480. Five figures is where a good run ends up, and
 * the grouping is the difference between reading a score and counting it. */
static void grouped(char *buf, size_t n, int32_t value)
{
    char plain[16];
    int len;
    int i;
    int j = 0;

    snprintf(plain, sizeof(plain), "%d", (int)(value < 0 ? -value : value));
    len = (int)strlen(plain);
    if (value < 0 && j + 1 < (int)n) {
        buf[j++] = '-';
    }
    for (i = 0; i < len && j + 1 < (int)n; i++) {
        if (i > 0 && (len - i) % 3 == 0 && j + 1 < (int)n) {
            buf[j++] = ',';
        }
        if (j + 1 < (int)n) {
            buf[j++] = plain[i];
        }
    }
    buf[j] = '\0';
}

/* ---- scan screen ------------------------------------------------------- */

/* What the run reported since it was last asked, shown and sounded: a lock
 * closing, a shot landing or wasted, a track through, the sector stepping up.
 * Each event is drawn once and heard at most once - the queue hands it over
 * once - and none of it feeds back: the run was already past all of this
 * before the first pixel or sample of it. */
static void drain_events(struct radar_app *app)
{
    struct radar_scan_ui *ui = app->scan;
    struct radar_event ev;

    while (radar_run_take_event(&app->run, &ev)) {
        switch ((enum radar_event_type)ev.type) {
        case RADAR_EVENT_ACQUIRED:
            radar_scope_burst(ui->scope, RADAR_FLASH_LOCK, ev.bearing, ev.range, 0, 0);
            radar_app_cue(app, AUDIO_EFFECT_RADAR_LOCK);
            break;
        case RADAR_EVENT_HIT:
            radar_scope_burst(ui->scope, RADAR_FLASH_HIT, ev.bearing, ev.range, ev.value,
                              app->run.score.streak);
            radar_app_cue(app, AUDIO_EFFECT_RADAR_HIT);
            break;
        case RADAR_EVENT_FOUL:
            radar_scope_burst(ui->scope, RADAR_FLASH_FOUL, ev.bearing, ev.range, ev.value, 0);
            radar_app_cue(app, AUDIO_EFFECT_RADAR_FOUL);
            break;
        case RADAR_EVENT_FADED:
            /* Only a target through is a loss; a decoy left to fade was the
             * right play and passes without a mark or a sound. */
            if (ev.value < 0) {
                radar_scope_burst(ui->scope, RADAR_FLASH_FADED, ev.bearing, ev.range, ev.value,
                                  0);
                radar_app_cue(app, AUDIO_EFFECT_RADAR_LOST);
            }
            break;
        case RADAR_EVENT_LEVEL: {
            char text[20];

            snprintf(text, sizeof(text), "LEVEL %d", radar_run_level(&app->run));
            radar_scope_announce(ui->scope, text, "ACTIVITY RISING");
            radar_app_cue(app, AUDIO_EFFECT_RADAR_LEVEL);
            break;
        }
        default:
            break;
        }
    }
    /* The last block of integrity: said once a run, when it is reached. */
    if (app->run.state == RADAR_RUN_ACTIVE && !ui->critical_said &&
        app->run.score.integrity <= RADAR_INTEGRITY_MISS) {
        ui->critical_said = 1;
        radar_scope_set_alarm(ui->scope, 1);
        radar_scope_announce(ui->scope, "CRITICAL", "LAST BLOCK OF THE SECTOR");
        radar_app_cue(app, AUDIO_EFFECT_RADAR_CRITICAL);
    }
}

static void scan_tap_cb(void *user, int bearing, int range)
{
    struct radar_app *app = user;

    /* One action to a game: with nothing running, the scope itself is the
     * start key, wherever on it the finger lands. */
    if (app && app->run.state != RADAR_RUN_ACTIVE) {
        radar_app_begin(app);
        return;
    }
    radar_screen_scan_tap(app, bearing, range);
}

static void scan_action_cb(lv_event_t *e)
{
    struct radar_app *app = lv_event_get_user_data(e);

    if (!app) {
        return;
    }
    if (app->run.state == RADAR_RUN_ACTIVE) {
        radar_screen_scan_engage(app);
    } else {
        radar_app_begin(app);
    }
}

static void sound_cb(lv_event_t *e)
{
    struct radar_app *app = lv_event_get_user_data(e);

    if (app) {
        radar_app_set_sound(app, !app->sound_on);
        radar_screen_scan_refresh(app);
    }
}

void radar_screen_scan_tap(struct radar_app *app, int bearing, int range)
{
    uint32_t id;
    uint32_t was;

    if (!app || app->run.state != RADAR_RUN_ACTIVE) {
        return;
    }
    was = app->run.selected;
    id = radar_run_pick(&app->run, bearing, range);
    if (id == RADAR_NO_CONTACT) {
        /* Open water clears the selection. Tapping away from everything is
         * the only way to abandon a lock deliberately. */
        radar_run_deselect(&app->run);
    } else {
        radar_run_select(&app->run, id);
        if (id != was) {
            radar_app_cue(app, AUDIO_EFFECT_RADAR_SELECT);
        }
    }
    radar_screen_scan_refresh(app);
    if (app->scan && app->scan->scope) {
        lv_obj_invalidate(app->scan->scope);
    }
}

void radar_screen_scan_engage(struct radar_app *app)
{
    struct radar_scan_ui *ui;

    if (!app || !app->scan) {
        return;
    }
    ui = app->scan;
    if (!radar_run_selected(&app->run) ||
        radar_run_engage(&app->run) == RADAR_ENGAGE_INVALID) {
        return;
    }
    /* The shot's own event - where it landed and what it was worth - is in
     * the queue: shown now, not on the next tick. */
    drain_events(app);
    radar_screen_scan_refresh(app);
    lv_obj_invalidate(ui->scope);
    if (radar_run_is_over(&app->run)) {
        radar_app_finish(app);
    }
}

void radar_screen_scan_tick(struct radar_app *app)
{
    if (!app || !app->scan) {
        return;
    }
    radar_run_tick(&app->run);
    drain_events(app);
    radar_screen_scan_refresh(app);
    lv_obj_invalidate(app->scan->scope);
}

void radar_screen_scan_reset(struct radar_app *app)
{
    struct radar_scan_ui *ui = app ? app->scan : NULL;

    if (!ui) {
        return;
    }
    ui->critical_said = 0;
    radar_scope_clear_effects(ui->scope);
    radar_scope_set_alarm(ui->scope, 0);
}

lv_obj_t *radar_screen_scan_scope(struct radar_app *app)
{
    return app && app->scan ? app->scan->scope : NULL;
}

/* The three columns of the target plate, and the word that says what to do
 * about the contact. */
static void refresh_target(struct radar_app *app, const struct radar_contact *target)
{
    struct radar_scan_ui *ui = app->scan;
    char bearing[RADAR_BEARING_NAME_MAX];
    char text[16];

    tone(ui->target_value, POS_STYLE_RADAR_TEXT_HOT);
    tone(ui->target_chip, POS_STYLE_RADAR_TEXT_DIM);
    tone(ui->third_value, POS_STYLE_RADAR_TEXT_HOT);
    if (!target) {
        lv_label_set_text(ui->target_value,
                          app->run.state == RADAR_RUN_ACTIVE ? "NO CONTACT" : "STANDBY");
        lv_label_set_text(ui->target_chip,
                          app->run.state == RADAR_RUN_ACTIVE ? "TAP A CONTACT" : "READY");
        lv_label_set_text(ui->bearing_value, "---");
        lv_label_set_text(ui->range_value, "---");
        lv_label_set_text(ui->third_caption, "LOCK");
        lv_label_set_text(ui->third_value, "--");
        return;
    }
    radar_bearing_name(target->bearing, bearing, sizeof(bearing));
    lv_label_set_text(ui->bearing_value, bearing);
    lv_label_set_text_fmt(ui->range_value, "%03d", target->range);

    if (target->state != RADAR_CONTACT_ACQUIRED) {
        /* The class stays hidden until the lock completes: that is the whole
         * of what makes a decoy cost anything. What a lock revealed before
         * stays revealed, as it always has. */
        int known = target->classified;
        int decoy = known && !radar_class_is_target((enum radar_class)target->cls);

        lv_label_set_text(ui->target_value,
                          known ? radar_class_name((enum radar_class)target->cls) : "UNKNOWN");
        if (known) {
            tone(ui->target_value, decoy ? POS_STYLE_RADAR_TEXT_MAGENTA
                                         : POS_STYLE_RADAR_TEXT_AMBER);
        }
        lv_label_set_text(ui->target_chip, "ACQUIRING");
        tone(ui->target_chip, POS_STYLE_RADAR_TEXT_HOT);
        lv_label_set_text(ui->third_caption, "LOCK");
        lv_label_set_text_fmt(ui->third_value, "%d%%",
                              radar_contact_lock_permille(target) / 10);
        return;
    }
    lv_label_set_text(ui->target_value, radar_class_name((enum radar_class)target->cls));
    if (radar_class_is_target((enum radar_class)target->cls)) {
        tone(ui->target_value, POS_STYLE_RADAR_TEXT_AMBER);
        lv_label_set_text(ui->target_chip, "LOCKED \xc2\xb7 ENGAGE");
        tone(ui->target_chip, POS_STYLE_RADAR_TEXT_AMBER);
        lv_label_set_text(ui->third_caption, "WORTH");
        grouped(text, sizeof(text), radar_run_engage_value(&app->run));
        lv_label_set_text(ui->third_value, text);
        tone(ui->third_value, POS_STYLE_RADAR_TEXT_AMBER);
    } else {
        tone(ui->target_value, POS_STYLE_RADAR_TEXT_MAGENTA);
        lv_label_set_text(ui->target_chip, "DECOY \xc2\xb7 LEAVE IT");
        tone(ui->target_chip, POS_STYLE_RADAR_TEXT_MAGENTA);
        lv_label_set_text(ui->third_caption, "ACTION");
        lv_label_set_text(ui->third_value, "HOLD");
        tone(ui->third_value, POS_STYLE_RADAR_TEXT_MAGENTA);
    }
}

/* One block per leaker left. A spent block is an outline; the last one left
 * is red, and so is the word over them - the bar gets shorter, and then it
 * says so. */
static void refresh_integrity(struct radar_scan_ui *ui, int integrity)
{
    int critical = integrity > 0 && integrity <= RADAR_INTEGRITY_MISS;
    int i;

    for (i = 0; i < INTEGRITY_SEGMENTS; i++) {
        lv_obj_t *seg = ui->segment[i];
        int held = integrity > i * RADAR_INTEGRITY_MISS;

        lv_obj_remove_style(seg, pos_style(POS_STYLE_RADAR_CELL_ON), 0);
        lv_obj_remove_style(seg, pos_style(POS_STYLE_RADAR_CELL_OFF), 0);
        lv_obj_remove_style(seg, pos_style(POS_STYLE_RADAR_CELL_CRIT), 0);
        pos_style_add(seg, !held ? POS_STYLE_RADAR_CELL_OFF
                               : (critical ? POS_STYLE_RADAR_CELL_CRIT
                                           : POS_STYLE_RADAR_CELL_ON), 0);
    }
    lv_label_set_text(ui->integrity_caption, critical ? "SECTOR CRITICAL" : "SECTOR INTEGRITY");
    tone(ui->integrity_caption, critical ? POS_STYLE_RADAR_TEXT_RED : POS_STYLE_RADAR_TEXT_DIM);
}

void radar_screen_scan_refresh(struct radar_app *app)
{
    struct radar_scan_ui *ui;
    const struct radar_contact *target;
    char text[24];
    int armed;
    int lock;
    int state;
    int streak;
    int level;
    uint32_t id;

    if (!app || !app->scan) {
        return;
    }
    ui = app->scan;
    target = radar_run_selected(&app->run);
    id = target ? target->id : RADAR_NO_CONTACT;
    lock = target ? radar_contact_lock_permille(target) : -1;
    state = app->run.state;
    streak = app->run.score.streak;
    level = radar_run_level(&app->run);

    if (id != ui->seen_target || lock != ui->seen_lock || state != ui->seen_state) {
        ui->seen_target = id;
        ui->seen_lock = lock;
        refresh_target(app, target);
    }

    if (app->run.score.points != ui->seen_score || state != ui->seen_state) {
        ui->seen_score = app->run.score.points;
        if (state == RADAR_RUN_ACTIVE) {
            lv_label_set_text(ui->score_caption, "SCORE");
            grouped(text, sizeof(text), app->run.score.points);
            tone(ui->score_value, POS_STYLE_RADAR_TEXT_HOT);
        } else {
            /* Standby shows what there is to beat, in the same place the
             * live score will appear, so the number never moves. */
            lv_label_set_text(ui->score_caption, "BEST");
            grouped(text, sizeof(text), (int32_t)app->record.best_score);
            tone(ui->score_value, POS_STYLE_RADAR_TEXT_AMBER);
        }
        lv_label_set_text(ui->score_value, text);
    }

    if (streak != ui->seen_streak || state != ui->seen_state) {
        int steps = streak > RADAR_SCORE_STREAK_CAP ? RADAR_SCORE_STREAK_CAP : streak;
        int tenths = 10 + RADAR_SCORE_STREAK_STEP * steps;

        ui->seen_streak = streak;
        lv_label_set_text_fmt(ui->streak_value, "x%d.%d", tenths / 10, tenths % 10);
        /* A multiplier that is doing something is amber; at its cap it says
         * so by going no further. */
        tone(ui->streak_value, steps > 0 ? POS_STYLE_RADAR_TEXT_AMBER : POS_STYLE_RADAR_TEXT_HOT);
    }
    if (level != ui->seen_level || state != ui->seen_state) {
        ui->seen_level = level;
        lv_label_set_text_fmt(ui->level_value, "%d", level);
    }
    if (app->run.score.integrity != ui->seen_integrity || state != ui->seen_state) {
        ui->seen_integrity = app->run.score.integrity;
        refresh_integrity(ui, app->run.score.integrity);
    }

    /* The action, in one of four looks that cannot be mistaken for each
     * other: start (phosphor), nothing to engage (dark), a target locked
     * (amber), a decoy locked (magenta, and the word DECOY on the key). */
    armed = 0;
    if (state != RADAR_RUN_ACTIVE) {
        armed = 3;
    } else if (target && target->state == RADAR_CONTACT_ACQUIRED) {
        armed = radar_class_is_target((enum radar_class)target->cls) ? 1 : 2;
    }
    if (armed != ui->seen_armed) {
        ui->seen_armed = armed;
        switch (armed) {
        case 1:
            key_look(ui->action, POS_STYLE_RADAR_KEY_ENGAGE, 1);
            button_set_text(ui->action, "ENGAGE");
            break;
        case 2:
            key_look(ui->action, POS_STYLE_RADAR_KEY_HOLD, 1);
            button_set_text(ui->action, "ENGAGE DECOY?");
            break;
        case 3:
            key_look(ui->action, POS_STYLE_RADAR_KEY_GO, 1);
            button_set_text(ui->action, "START SCAN");
            break;
        default:
            key_look(ui->action, POS_STYLE_RADAR_KEY_DISABLED, 0);
            button_set_text(ui->action, "ENGAGE");
            break;
        }
    }
    if (state != ui->seen_state || app->sound_on != ui->seen_sound) {
        ui->seen_sound = app->sound_on;
        button_set_text(ui->sound, app->sound_on ? "SOUND ON" : "SOUND OFF");
        /* Offered while nothing is running; out of the way of a thumb while
         * something is. */
        if (state == RADAR_RUN_ACTIVE) {
            lv_obj_add_flag(ui->sound, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(ui->sound, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (state != ui->seen_state) {
        radar_scope_set_standby(ui->scope, state != RADAR_RUN_ACTIVE,
                                app->record.best_score);
    }
    ui->seen_state = state;
}

static lv_obj_t *build_hud(struct radar_scan_ui *ui, lv_obj_t *parent)
{
    lv_obj_t *card = plate(parent);
    lv_obj_t *row = band(card, LV_SIZE_CONTENT, LV_FLEX_ALIGN_SPACE_BETWEEN);
    lv_obj_t *meter;
    lv_obj_t *box;
    int i;

    lv_obj_set_style_pad_row(card, 14, 0);
    /* The score is the number the game is about: the display type, where the
     * rest are figures. */
    ui->score_value = stat(row, "SCORE", POS_STYLE_HERO_40);
    ui->score_caption = lv_obj_get_child(lv_obj_get_parent(ui->score_value), 0);
    ui->streak_value = stat(row, "STREAK", POS_STYLE_VALUE);
    ui->level_value = stat(row, "LEVEL", POS_STYLE_VALUE);

    /* Sector integrity as a bar rather than a percentage: it is the number
     * that ends the run, and five blocks are read at a glance where "80%"
     * has to be thought about. */
    box = band(card, LV_SIZE_CONTENT, LV_FLEX_ALIGN_START);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(box, 6, 0);
    ui->integrity_caption = label(box, "SECTOR INTEGRITY", POS_STYLE_CAPTION,
                                  POS_STYLE_RADAR_TEXT_DIM);
    meter = band(box, METER_HEIGHT, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(meter, 6, 0);
    for (i = 0; i < INTEGRITY_SEGMENTS; i++) {
        /* A plain object, not a label: an empty label is content-sized to
         * nothing. Its look is one of the three cell roles. */
        lv_obj_t *seg = lv_obj_create(meter);

        lv_obj_remove_style_all(seg);
        lv_obj_remove_flag(seg, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_grow(seg, 1);
        lv_obj_set_height(seg, METER_HEIGHT);
        ui->segment[i] = seg;
    }
    return card;
}

static lv_obj_t *build_target_card(struct radar_scan_ui *ui, lv_obj_t *parent)
{
    lv_obj_t *card = plate(parent);
    lv_obj_t *head = band(card, LV_SIZE_CONTENT, LV_FLEX_ALIGN_SPACE_BETWEEN);
    lv_obj_t *cols;

    lv_obj_set_style_pad_row(card, 14, 0);
    ui->target_value = label(head, "STANDBY", POS_STYLE_VALUE, POS_STYLE_RADAR_TEXT_HOT);
    ui->target_chip = label(head, "READY", POS_STYLE_CAPTION, POS_STYLE_RADAR_TEXT_DIM);

    cols = band(card, LV_SIZE_CONTENT, LV_FLEX_ALIGN_SPACE_BETWEEN);
    ui->bearing_value = stat(cols, "BEARING", POS_STYLE_VALUE);
    ui->range_value = stat(cols, "RANGE", POS_STYLE_VALUE);
    ui->third_value = stat(cols, "LOCK", POS_STYLE_VALUE);
    ui->third_caption = lv_obj_get_child(lv_obj_get_parent(ui->third_value), 0);
    return card;
}

lv_obj_t *radar_screen_scan_create(struct radar_app *app, lv_obj_t *parent)
{
    lv_obj_t *screen = radar_app_screen_container(parent);
    struct radar_scan_ui *ui = calloc(1, sizeof(*ui));

    if (!ui) {
        return screen;
    }
    app->scan = ui;
    ui->seen_target = RADAR_NO_CONTACT;
    ui->seen_lock = -1;
    ui->seen_state = -1;
    ui->seen_score = -1;
    ui->seen_armed = -1;
    ui->seen_integrity = -1;
    ui->seen_streak = -1;
    ui->seen_level = -1;
    ui->seen_sound = -1;

    /* Reading order down the page, as it always was: the numbers that
     * persist, the scope, the contact being worked, the action. The boxes
     * around them are transparent and add nothing to that order. */
    ui->side = radar_app_box(screen);
    ui->cards = radar_app_box(ui->side);
    ui->hud = build_hud(ui, ui->cards);

    ui->scope = radar_scope_create(ui->cards, RADAR_SCOPE_TALL);
    /* A square round a circle: its corner may lie under the shell's back
     * corner in the immersive shape, the circle never (radar_app_layout). */
    lv_obj_add_flag(ui->scope, POCKETUI_FLAG_UNDER_NAV);
    radar_scope_bind(ui->scope, &app->run);
    radar_scope_set_motion(ui->scope, !app->reduced_motion);
    radar_scope_set_tap(ui->scope, scan_tap_cb, app);

    ui->target_card = build_target_card(ui, ui->cards);
    ui->action = key(ui->side, "START SCAN", POS_STYLE_RADAR_KEY_GO, scan_action_cb, app);
    lv_obj_set_height(ui->action, ACTION_H);
    ui->sound = key(ui->side, "SOUND ON", POS_STYLE_RADAR_KEY, sound_cb, app);
    lv_obj_set_height(ui->sound, SOUND_H);
    return screen;
}

/* The scope is what the player watches, so across the page it takes the
 * height and stands first; the two plates read off it go abreast beside it,
 * and ENGAGE takes the whole foot of that region - it is hit often and in a
 * hurry, and a wide target is the point of having the room.
 *
 * The scope is moved between the plate column and the screen, never rebuilt:
 * down the page it belongs between the numbers and the contact plate, and
 * across the page it belongs before both. */
void radar_screen_scan_relayout(struct radar_app *app, int wide, int scope)
{
    struct radar_scan_ui *ui = app ? app->scan : NULL;

    if (!ui) {
        return;
    }
    radar_app_screen_flow(app->screen[RADAR_SCREEN_SCAN], wide, 1);
    radar_scope_set_size(ui->scope, scope);
    if (lv_obj_get_parent(ui->scope) != (wide ? app->screen[RADAR_SCREEN_SCAN]
                                              : ui->cards)) {
        lv_obj_set_parent(ui->scope, wide ? app->screen[RADAR_SCREEN_SCAN] : ui->cards);
        lv_obj_move_to_index(ui->scope, wide ? 0 : 1);
    }
    radar_app_box_column(ui->side, wide);
    radar_app_box_split(ui->cards, wide);
    lv_obj_set_flex_grow(ui->side, wide ? 1 : 0);
    /* Across the page the two plates share the width and are as tall as what
     * they say - closing on one line - and what is left of the height is
     * ENGAGE's: the key a thumb has to find without looking is the biggest
     * thing beside the scope. Down the page it is a fixed, tall key. */
    lv_obj_set_flex_grow(ui->cards, 0);
    lv_obj_set_height(ui->cards, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(ui->cards, LV_FLEX_ALIGN_START,
                          wide ? LV_FLEX_ALIGN_START : LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_flex_grow(ui->hud, wide ? 1 : 0);
    lv_obj_set_flex_grow(ui->target_card, wide ? 1 : 0);
    lv_obj_set_height(ui->hud, LV_SIZE_CONTENT);
    lv_obj_set_height(ui->target_card, LV_SIZE_CONTENT);
    /* Abreast, the shorter plate is given the taller one's height, so the
     * two close on one line. */
    lv_obj_set_style_min_height(ui->hud, wide ? PLATE_H_WIDE : 0, 0);
    lv_obj_set_style_min_height(ui->target_card, wide ? PLATE_H_WIDE : 0, 0);
    lv_obj_set_height(ui->action, wide ? ACTION_H : ACTION_H_TALL);
    lv_obj_set_flex_grow(ui->action, wide ? 1 : 0);
    /* Down the page the gaps between the parts are a little closer than the
     * Design System's panel gap, which is what lets the taller ENGAGE and
     * the sound switch stand on the first screen without the scope giving
     * up a pixel. */
    lv_obj_set_style_pad_row(ui->side, wide ? 12 : 14, 0);
    lv_obj_set_style_pad_row(ui->cards, 14, 0);
}

/* ---- result screen ----------------------------------------------------- */

static void result_again_cb(lv_event_t *e)
{
    radar_app_begin(lv_event_get_user_data(e));
}

/* The emblem on the score plate: the tube, small, as the run left it - and
 * round it, for a record, rays. Picture only; it reads two flags. */
static void emblem_draw(lv_event_t *e)
{
    struct radar_result_ui *ui = lv_event_get_user_data(e);
    lv_obj_t *card = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_rect_dsc_t dsc;
    lv_draw_line_dsc_t ln;
    lv_area_t a;
    lv_area_t c;
    lv_color_t ink;
    int32_t w;
    int32_t h;
    int32_t r;
    int32_t cx;
    int32_t cy;
    int record;
    int i;

    if (!ui || !ui->app || !layer) {
        return;
    }
    record = ui->app->new_best;
    lv_obj_get_coords(card, &a);
    w = lv_area_get_width(&a);
    h = lv_area_get_height(&a);
    /* At the plate's right end where the plate is a strip; at its foot where
     * it is a column with room under the figures. */
    if (h > 260) {
        r = LV_MIN(w / 4, (h - 190) / 2);
        cx = a.x1 + w / 2;
        cy = a.y2 - r - 26;
    } else {
        r = LV_MIN(h / 2 - 30, 78);
        cx = a.x2 - r - 40;
        cy = a.y1 + h / 2;
    }
    if (r < 22) {
        return;
    }
    ink = pos_radar_ink(record ? POS_RADAR_AMBER : POS_RADAR_PHOS);
    lv_draw_line_dsc_init(&ln);
    ln.color = ink;
    if (record) {
        /* Sixteen rays, long and short by turns. */
        for (i = 0; i < 16; i++) {
            int16_t ang = (int16_t)(i * 360 / 16);
            int32_t d0 = r + 6;
            int32_t d1 = r + (i & 1 ? 12 : 20);

            ln.width = 2;
            ln.opa = LV_OPA_COVER;
            ln.p1.x = cx + ((lv_trigo_cos(ang) * d0) >> LV_TRIGO_SHIFT);
            ln.p1.y = cy + ((lv_trigo_sin(ang) * d0) >> LV_TRIGO_SHIFT);
            ln.p2.x = cx + ((lv_trigo_cos(ang) * d1) >> LV_TRIGO_SHIFT);
            ln.p2.y = cy + ((lv_trigo_sin(ang) * d1) >> LV_TRIGO_SHIFT);
            lv_draw_line(layer, &ln);
        }
    }
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_opa = LV_OPA_TRANSP;
    dsc.border_color = ink;
    dsc.border_opa = LV_OPA_COVER;
    for (i = 1; i <= 3; i++) {
        int32_t rr = r * i / 3;

        dsc.border_width = i == 3 ? 2 : 1;
        dsc.border_opa = i == 3 ? LV_OPA_COVER : LV_OPA_50;
        c.x1 = cx - rr;
        c.y1 = cy - rr;
        c.x2 = cx + rr;
        c.y2 = cy + rr;
        lv_draw_rect(layer, &dsc, &c);
    }
    /* The beam at rest, and a blip or two it left. */
    ln.width = 2;
    ln.opa = LV_OPA_COVER;
    ln.p1.x = cx;
    ln.p1.y = cy;
    ln.p2.x = cx + ((lv_trigo_cos(305) * (r - 3)) >> LV_TRIGO_SHIFT);
    ln.p2.y = cy + ((lv_trigo_sin(305) * (r - 3)) >> LV_TRIGO_SHIFT);
    lv_draw_line(layer, &ln);
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = ink;
    dsc.bg_opa = LV_OPA_COVER;
    for (i = 0; i < 3; i++) {
        static const int16_t at[3][2] = { { 200, 60 }, { 40, 45 }, { 110, 78 } };
        int32_t d = r * at[i][1] / 100;
        int32_t x = cx + ((lv_trigo_cos(at[i][0]) * d) >> LV_TRIGO_SHIFT);
        int32_t y = cy + ((lv_trigo_sin(at[i][0]) * d) >> LV_TRIGO_SHIFT);

        c.x1 = x - 3;
        c.y1 = y - 3;
        c.x2 = x + 3;
        c.y2 = y + 3;
        lv_draw_rect(layer, &dsc, &c);
    }
}

void radar_screen_result_refresh(struct radar_app *app)
{
    struct radar_result_ui *ui;
    const struct radar_score *s;
    char text[40];
    unsigned seconds;

    if (!app || !app->result) {
        return;
    }
    ui = app->result;
    s = &app->run.score;
    grouped(text, sizeof(text), s->points);
    lv_label_set_text(ui->score, text);
    tone(ui->score, app->new_best ? POS_STYLE_RADAR_TEXT_AMBER : POS_STYLE_RADAR_TEXT_HOT);
    if (app->new_best) {
        lv_label_set_text(ui->best, "NEW BEST SCORE");
        tone(ui->best, POS_STYLE_RADAR_TEXT_AMBER);
    } else {
        grouped(text, sizeof(text), (int32_t)app->record.best_score);
        if (!app->storage_ok) {
            lv_label_set_text_fmt(ui->best, "BEST %s THIS SESSION", text);
        } else {
            lv_label_set_text_fmt(ui->best, "BEST %s", text);
        }
        tone(ui->best, POS_STYLE_RADAR_TEXT_DIM);
    }
    lv_label_set_text_fmt(ui->engaged, "%u", (unsigned)s->engaged);
    lv_label_set_text_fmt(ui->mistakes, "%u", (unsigned)s->mistakes);
    tone(ui->mistakes, s->mistakes ? POS_STYLE_RADAR_TEXT_MAGENTA : POS_STYLE_RADAR_TEXT_HOT);
    lv_label_set_text_fmt(ui->missed, "%u", (unsigned)s->missed);
    /* A personal record in either says so beside the figure. */
    lv_label_set_text_fmt(ui->streak, app->new_streak ? "%u \xc2\xb7 RECORD" : "%u",
                          (unsigned)s->best_streak);
    tone(ui->streak, app->new_streak ? POS_STYLE_RADAR_TEXT_AMBER : POS_STYLE_RADAR_TEXT_HOT);
    lv_label_set_text_fmt(ui->level, app->new_level ? "%d \xc2\xb7 RECORD" : "%d",
                          radar_run_level(&app->run));
    tone(ui->level, app->new_level ? POS_STYLE_RADAR_TEXT_AMBER : POS_STYLE_RADAR_TEXT_HOT);
    seconds = (unsigned)(app->run.ticks * RADAR_TICK_MS / 1000u);
    lv_label_set_text_fmt(ui->watch, "%u:%02u", seconds / 60u, seconds % 60u);
    lv_obj_invalidate(ui->score_card);
}

lv_obj_t *radar_screen_result_create(struct radar_app *app, lv_obj_t *parent)
{
    lv_obj_t *screen = radar_app_screen_container(parent);
    struct radar_result_ui *ui = calloc(1, sizeof(*ui));
    lv_obj_t *card;

    if (!ui) {
        return screen;
    }
    app->result = ui;
    ui->app = app;

    ui->title = label(screen, "RUN COMPLETE", POS_STYLE_TITLE, POS_STYLE_RADAR_TEXT_HOT);

    ui->cards = radar_app_box(screen);
    card = plate(ui->cards);
    ui->score_card = card;
    lv_obj_set_style_pad_row(card, 6, 0);
    lv_obj_add_event_cb(card, emblem_draw, LV_EVENT_DRAW_MAIN, ui);
    label(card, "FINAL SCORE", POS_STYLE_CAPTION, POS_STYLE_RADAR_TEXT_DIM);
    ui->score = label(card, "0", POS_STYLE_HERO_48, POS_STYLE_RADAR_TEXT_HOT);
    ui->best = label(card, " ", POS_STYLE_CAPTION, POS_STYLE_RADAR_TEXT_DIM);

    card = plate(ui->cards);
    ui->stats_card = card;
    ui->stats_a = radar_app_box(card);
    ui->stats_b = radar_app_box(card);
    /* Rows inside a plate sit against each other, dividers and all. */
    lv_obj_set_style_pad_row(ui->stats_a, 0, 0);
    lv_obj_set_style_pad_row(ui->stats_b, 0, 0);
    ui->engaged = figure(ui->stats_a, "Targets engaged");
    ui->mistakes = figure(ui->stats_a, "Decoys engaged");
    ui->missed = figure(ui->stats_a, "Tracks lost");
    ui->streak = figure(ui->stats_b, "Best streak");
    ui->level = figure(ui->stats_b, "Level reached");
    ui->watch = figure(ui->stats_b, "Time on watch");
    /* The last row sits on the plate's own bottom padding, so its divider
     * would draw a line to nowhere. */
    lv_obj_remove_style(lv_obj_get_parent(ui->watch), pos_style(POS_STYLE_DIVIDER), 0);
    lv_obj_remove_style(lv_obj_get_parent(ui->watch), pos_style(POS_STYLE_RADAR_DIVIDER), 0);

    ui->foot = radar_app_box(screen);
    ui->again = key(ui->foot, "PLAY AGAIN", POS_STYLE_RADAR_KEY_GO, result_again_cb, app);
    lv_obj_set_height(ui->again, ACTION_H);
    return screen;
}

/* The outcome over everything, the two accounts of it side by side, and the
 * one way on under them - the same shape the other landscape screens take. */
void radar_screen_result_relayout(struct radar_app *app, int wide)
{
    struct radar_result_ui *ui = app ? app->result : NULL;

    if (!ui) {
        return;
    }
    /* The screen keeps its column: the heading stays over everything. */
    radar_app_screen_flow(app->screen[RADAR_SCREEN_RESULT], wide, 0);
    lv_obj_set_style_pad_row(app->screen[RADAR_SCREEN_RESULT], wide ? 10 : 18, 0);
    lv_obj_set_style_pad_top(app->screen[RADAR_SCREEN_RESULT], wide ? 6 : 10, 0);
    /* Down the page the score plate has the height for the emblem at size. */
    lv_obj_set_style_min_height(ui->score_card, wide ? 0 : 216, 0);
    radar_app_box_split(ui->cards, wide);
    radar_app_box_split(ui->foot, wide);
    lv_obj_set_flex_grow(ui->cards, wide ? 1 : 0);
    lv_obj_set_height(ui->cards, wide ? LV_PCT(100) : LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(ui->foot, 0);
    lv_obj_set_height(ui->foot, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(ui->score_card, wide ? 1 : 0);
    lv_obj_set_flex_grow(ui->stats_card, wide ? 1 : 0);
    lv_obj_set_width(ui->score_card, wide ? LV_PCT(36) : LV_PCT(100));
    lv_obj_set_width(ui->stats_card, wide ? LV_PCT(64) : LV_PCT(100));
    lv_obj_set_height(ui->score_card, wide ? LV_PCT(100) : LV_SIZE_CONTENT);
    lv_obj_set_height(ui->stats_card, wide ? LV_PCT(100) : LV_SIZE_CONTENT);
    lv_obj_set_height(ui->again, wide ? POCKETUI_TOUCH_MIN : ACTION_H);

    /* The figures go into two columns inside their plate across the page. In
     * one column the last row of the first three would carry a divider into
     * the gutter beside it, a line to nowhere, so it loses it there and has
     * it back down the page. */
    lv_obj_set_flex_flow(ui->stats_card, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_column(ui->stats_card, RADAR_COL_GAP, 0);
    radar_app_box_column(ui->stats_a, wide);
    radar_app_box_column(ui->stats_b, wide);
    lv_obj_set_height(ui->stats_a, LV_SIZE_CONTENT);
    lv_obj_set_height(ui->stats_b, LV_SIZE_CONTENT);
    if (wide) {
        lv_obj_remove_style(lv_obj_get_parent(ui->missed), pos_style(POS_STYLE_DIVIDER), 0);
        lv_obj_remove_style(lv_obj_get_parent(ui->missed), pos_style(POS_STYLE_RADAR_DIVIDER), 0);
    } else {
        pos_style_add(lv_obj_get_parent(ui->missed), POS_STYLE_DIVIDER, 0);
        pos_style_add(lv_obj_get_parent(ui->missed), POS_STYLE_RADAR_DIVIDER, 0);
    }
}
