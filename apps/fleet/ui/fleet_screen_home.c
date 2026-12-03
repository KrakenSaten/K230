/*
 * Fleet's start screen (DS §63.1): a picture, and the ways in.
 *
 *   QUICK PLAY     one press to a battle: Classic, Officer, the fleet set out
 *   MULTIPLAYER    the lobby - or straight back to a match in hand
 *   RESUME         only when an unfinished single-player match is waiting
 *   CUSTOM GAME    the opponent's level and manual deployment (Command)
 *   SETTINGS       sound, and who sets out a multiplayer fleet
 *
 * Nothing here starts a match over another without being asked twice: with a
 * match waiting, RESUME stands first and QUICK PLAY's first press only arms it
 * and says what the second would replace.
 *
 * The picture is a sonar disc with the flagship lying across it, drawn by
 * fleet_art.c. It moves while this screen is the one on show and motion is
 * not reduced, and not otherwise: the timer that turns the sweep exists only
 * then.
 *
 * Built once; a change of shape moves the picture beside the keys and
 * creates nothing.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "../fleet_app.h"

#include "fleet_art.h"
#include "fleet_view.h"
#include "fleet_view_mp.h"
#include "fleet_widgets.h"

#include "../link/fleet_session.h"
#include "app.h"

#include <stdio.h>
#include <stdlib.h>

#define HOME_GAP 12
#define KEY_H 72
#define KEY_PAD 18
#define HERO_PERIOD_MS 66
#define TOGGLE_H 56

struct fleet_home_ui {
    struct fleet_app *app;
    lv_obj_t *screen;
    lv_obj_t *hero;             /* the picture */
    lv_obj_t *title;
    lv_obj_t *tagline;
    lv_obj_t *menu;             /* the keys, in a column */
    lv_obj_t *resume;
    lv_obj_t *resume_note;
    lv_obj_t *quick;
    lv_obj_t *quick_note;
    lv_obj_t *multi;
    lv_obj_t *multi_note;
    lv_obj_t *custom;
    lv_obj_t *custom_note;
    lv_obj_t *settings;         /* the panel */
    lv_obj_t *sound;
    lv_obj_t *deploy;
    lv_timer_t *motion;
    uint16_t sweep;
};

/* ---- the picture ----------------------------------------------------------- */

static void hero_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    struct fleet_home_ui *ui = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_area_t box;
    int32_t w;
    int32_t h;
    int32_t r;
    int32_t cx;
    int32_t cy;
    int32_t len;
    int32_t beam;
    int32_t head;

    if (!ui || !layer) {
        return;
    }
    lv_obj_get_coords(obj, &a);
    w = lv_area_get_width(&a);
    h = lv_area_get_height(&a);
    /* The title stands over the disc's top; the disc takes what is left. */
    head = lv_obj_get_y2(ui->tagline) + 10;
    if (head < 0 || head > h / 2) {
        head = h / 4;
    }
    r = LV_MIN(w / 2 - 8, (h - head) / 2 - 6);
    if (r < 40) {
        return;
    }
    cx = a.x1 + w / 2;
    cy = a.y1 + head + (h - head) / 2;
    fleet_art_sonar(layer, cx, cy, r, ui->motion ? (int)ui->sweep : 300, LV_OPA_COVER);

    /* The flagship across the disc, her wake behind her, and two of her
     * escorts keeping station: the roster, seen before it is ever placed. */
    len = r * 15 / 10;
    beam = len / 7;
    box.x1 = cx - len / 2;
    box.x2 = box.x1 + len - 1;
    box.y1 = cy + r / 4 - beam / 2;
    box.y2 = box.y1 + beam - 1;
    /* Her wake: two short lines opening astern. */
    fleet_art_line(layer, box.x1 - 3, box.y1 + beam / 2 - 2, box.x1 - 3 - len / 7, box.y1 + 2, 2,
                   pos_fleet_ink(POS_FLEET_FOAM), LV_OPA_40);
    fleet_art_line(layer, box.x1 - 3, box.y1 + beam / 2 + 2, box.x1 - 3 - len / 7, box.y2 - 2, 2,
                   pos_fleet_ink(POS_FLEET_FOAM), LV_OPA_40);
    fleet_art_ship(layer, &box, FLEET_SHIP_BATTLESHIP, 0, FLEET_ART_AFLOAT, LV_OPA_COVER);
    {
        lv_area_t escort;
        int32_t el = len * 2 / 5;
        int32_t eb = beam * 7 / 10;

        escort.x1 = cx - r * 6 / 10;
        escort.x2 = escort.x1 + el - 1;
        escort.y1 = cy - r * 4 / 10;
        escort.y2 = escort.y1 + eb - 1;
        fleet_art_ship(layer, &escort, FLEET_SHIP_DESTROYER, 0, FLEET_ART_AFLOAT, LV_OPA_70);
        escort.x1 = cx - r / 10;
        escort.x2 = escort.x1 + el * 5 / 4 - 1;
        escort.y1 = cy + r * 6 / 10;
        escort.y2 = escort.y1 + eb - 1;
        fleet_art_ship(layer, &escort, FLEET_SHIP_SUBMARINE, 0, FLEET_ART_AFLOAT, LV_OPA_60);
    }
}

static void hero_tick(lv_timer_t *t)
{
    struct fleet_home_ui *ui = lv_timer_get_user_data(t);

    ui->sweep = (uint16_t)((ui->sweep + 4) % 360);
    /* The picture alone, never the screen. */
    lv_obj_invalidate(ui->hero);
}

void fleet_screen_home_enter(struct fleet_app *app)
{
    struct fleet_home_ui *ui = app ? app->home : NULL;

    if (ui && !ui->motion && !app->reduced_motion) {
        ui->motion = lv_timer_create(hero_tick, HERO_PERIOD_MS, ui);
    }
}

void fleet_screen_home_leave(struct fleet_app *app)
{
    struct fleet_home_ui *ui = app ? app->home : NULL;

    if (ui && ui->motion) {
        lv_timer_delete(ui->motion);
        ui->motion = NULL;
    }
}

/* ---- the keys -------------------------------------------------------------- */

static void on_resume(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    app->replace_armed = 0;
    fleet_app_cue(app, FLEET_CUE_KEY);
    fleet_app_resume(app);
}

static void on_quick(lv_event_t *e)
{
    /* Starts the battle - or, over an unfinished one, arms and says so. */
    fleet_app_quick_play(lv_event_get_user_data(e));
}

static void on_multi(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    app->replace_armed = 0;
    fleet_app_cue(app, FLEET_CUE_KEY);
    /* This press is the player choosing multiplayer: only now does anything
     * talk to a service. A match in hand is gone straight back to, on
     * whichever transport holds it; otherwise the lobby opens on the
     * transport the session is on, and the lobby offers the other. */
    if (fleet_app_mp_elsewhere(app)) {
        fleet_app_multiplayer_on(app, app->mp_transport == FLEET_MP_LAN ? FLEET_MP_MESH
                                                                        : FLEET_MP_LAN);
        return;
    }
    if (fleet_app_mp_waiting(app) ||
        (app->mp && app->mp->ready && fleet_match_active(&app->mp->m) &&
         app->mp->m.phase >= FLEET_MP_DEPLOY)) {
        fleet_app_mp_resume(app);
        return;
    }
    fleet_app_multiplayer(app);
}

static void on_custom(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    app->replace_armed = 0;
    fleet_app_cue(app, FLEET_CUE_KEY);
    fleet_app_show(app, FLEET_SCREEN_COMMAND);
}

static void on_sound(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    fleet_app_set_sound(app, !app->prefs.sound);
    fleet_screen_home_refresh(app);
}

static void on_deploy(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    fleet_app_set_auto_deploy(app, !app->prefs.auto_deploy);
    fleet_app_cue(app, FLEET_CUE_KEY);
    fleet_screen_home_refresh(app);
}

/* A key with its name and, under it, one quiet line saying what it does now. */
static lv_obj_t *menu_key(lv_obj_t *parent, const char *text, int primary, lv_event_cb_t cb,
                          void *user, lv_obj_t **note)
{
    lv_obj_t *btn = primary ? fleet_button_primary(parent, text, cb, user)
                            : fleet_button_secondary(parent, text, cb, user);
    lv_obj_t *title = lv_obj_get_child(btn, 0);

    lv_obj_set_height(btn, KEY_H);
    lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_hor(btn, KEY_PAD, 0);
    lv_obj_set_style_pad_row(btn, 3, 0);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title, LV_PCT(100));
    *note = pocketui_label(btn, "", POS_STYLE_CAPTION);
    lv_label_set_long_mode(*note, LV_LABEL_LONG_DOT);
    lv_obj_set_width(*note, LV_PCT(100));
    /* On brass the note is the key's own ink; on a plain key, a step back. */
    pos_style_add(*note, primary ? POS_STYLE_FLEET_TEXT_INK : POS_STYLE_FLEET_TEXT_DIM, 0);
    return btn;
}

lv_obj_t *fleet_screen_home_create(struct fleet_app *app, lv_obj_t *parent)
{
    struct fleet_home_ui *ui = calloc(1, sizeof(*ui));
    lv_obj_t *screen;
    lv_obj_t *row;

    if (!ui) {
        return NULL;
    }
    ui->app = app;
    app->home = ui;
    screen = fleet_app_screen_container(parent);
    ui->screen = screen;

    ui->hero = lv_obj_create(screen);
    lv_obj_remove_style_all(ui->hero);
    lv_obj_remove_flag(ui->hero, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(ui->hero, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui->hero, hero_draw, LV_EVENT_DRAW_MAIN, ui);
    /* The name over the picture: a column of two lines, centred, so neither
     * is placed by arithmetic on the other's width. */
    lv_obj_set_flex_flow(ui->hero, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ui->hero, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(ui->hero, 2, 0);
    ui->title = fleet_label(ui->hero, "FLEET", POS_STYLE_HERO_48, POS_STYLE_FLEET_TEXT_BRASS);
    lv_obj_set_style_text_letter_space(ui->title, 14, 0);
    /* Tracking leaves its last gap after the last letter: take it back, or
     * the word stands that much left of centre. */
    lv_obj_set_style_pad_left(ui->title, 14, 0);
    ui->tagline = fleet_label(ui->hero, "NAVAL COMMAND", POS_STYLE_CAPTION,
                              POS_STYLE_FLEET_TEXT_SONAR);
    lv_obj_set_style_text_letter_space(ui->tagline, 6, 0);
    lv_obj_set_style_pad_left(ui->tagline, 6, 0);

    ui->menu = fleet_app_box(screen);
    lv_obj_set_style_pad_row(ui->menu, HOME_GAP, 0);
    ui->resume = menu_key(ui->menu, "RESUME BATTLE", 1, on_resume, app, &ui->resume_note);
    ui->quick = menu_key(ui->menu, "QUICK PLAY", 1, on_quick, app, &ui->quick_note);
    ui->multi = menu_key(ui->menu, "MULTIPLAYER", 0, on_multi, app, &ui->multi_note);
    ui->custom = menu_key(ui->menu, "CUSTOM GAME", 0, on_custom, app, &ui->custom_note);
    lv_label_set_text(ui->custom_note, "CHOOSE THE OPPONENT \xc2\xb7 PLACE YOUR OWN FLEET");

    ui->settings = fleet_panel(ui->menu, "SETTINGS");
    fleet_panel_set_pad_ver(ui->settings, 14);
    row = fleet_hbox(ui->settings, TOGGLE_H, HOME_GAP);
    fleet_app_allow_overflow(row);
    ui->sound = fleet_button_paired(row, "SOUND", on_sound, app);
    ui->deploy = fleet_button_paired(row, "FLEET", on_deploy, app);
    /* The frame has usually been laid out already, while an earlier screen
     * was being built (a text field joining the focus group does that), and
     * will not be again until its box changes: do now what that pass could
     * not, as the lobby and the chat do. */
    if (app->layouts > 0) {
        fleet_screen_home_relayout(app, app->shape == FLEET_SHAPE_WIDE);
    }
    return screen;
}

/* Down the page the picture stands over the keys and takes what they leave;
 * across it the picture stands beside them. Either way the whole screen is
 * on the display: there is nothing to scroll to. */
void fleet_screen_home_relayout(struct fleet_app *app, int wide)
{
    struct fleet_home_ui *ui = app ? app->home : NULL;
    int32_t h;

    if (!ui || !ui->settings) {
        return;
    }
    h = lv_area_get_height(&app->layout_guard.area) - lv_obj_get_style_pad_top(app->frame, 0) -
        lv_obj_get_style_pad_bottom(app->frame, 0);
    fleet_app_screen_flow(ui->screen, wide, 1);
    /* As tall as the body in both shapes: the picture is what gives. */
    lv_obj_set_height(ui->screen, h > 0 ? h : LV_PCT(100));
    lv_obj_set_style_pad_row(ui->screen, HOME_GAP, 0);
    fleet_app_box_column(ui->menu, wide);
    /* Across the page, with RESUME shown, five keys and the settings have
     * 432 px between them: the gaps give, the keys stay a finger's size. */
    lv_obj_set_style_pad_row(ui->menu, wide ? 8 : HOME_GAP, 0);
    /* The settings plate's caption rises over its border: room for it. */
    lv_obj_set_style_margin_top(ui->settings, 10, 0);
    lv_obj_set_style_pad_top(ui->menu, 0, 0);
    if (wide) {
        lv_obj_set_size(ui->hero, LV_PCT(44), LV_PCT(100));
        lv_obj_set_flex_grow(ui->hero, 0);
        lv_obj_set_flex_grow(ui->menu, 1);
        lv_obj_set_width(ui->menu, LV_SIZE_CONTENT);
        lv_obj_set_flex_align(ui->menu, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
    } else {
        lv_obj_set_width(ui->hero, LV_PCT(100));
        lv_obj_set_height(ui->hero, 10);
        lv_obj_set_flex_grow(ui->hero, 1);
        lv_obj_set_flex_grow(ui->menu, 0);
        lv_obj_set_height(ui->menu, LV_SIZE_CONTENT);
        lv_obj_set_flex_align(ui->menu, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
    }
    /* Across the page the body is 442 px: the keys are a finger's size and
     * no more, so five of them and the settings fit with the match waiting. */
    {
        int32_t key = wide ? POCKETUI_TOUCH_MIN : KEY_H;

        lv_obj_set_height(ui->resume, key);
        lv_obj_set_height(ui->quick, wide ? POCKETUI_TOUCH_MIN : KEY_H + 12);
        lv_obj_set_height(ui->multi, key);
        lv_obj_set_height(ui->custom, key);
        fleet_panel_set_pad_ver(ui->settings, wide ? 10 : 14);
        lv_obj_set_height(lv_obj_get_parent(ui->sound), wide ? 48 : TOGGLE_H);
        lv_obj_set_height(ui->sound, wide ? 48 : TOGGLE_H);
        lv_obj_set_height(ui->deploy, wide ? 48 : TOGGLE_H);
    }
}

static void set_title(lv_obj_t *key, const char *text)
{
    lv_label_set_text(lv_obj_get_child(key, 0), text);
}

static void toggle(lv_obj_t *key, const char *text, int on)
{
    lv_label_set_text(lv_obj_get_child(key, 0), text);
    lv_obj_remove_style(key, pos_style(POS_STYLE_FLEET_SELECTED), 0);
    if (on) {
        pos_style_add(key, POS_STYLE_FLEET_SELECTED, 0);
    }
}

static void home_refresh(struct fleet_app *app)
{
    struct fleet_home_ui *ui = app ? app->home : NULL;
    char text[96];
    char peer[40];

    if (!ui) {
        return;
    }
    /* RESUME: only for a match that can still be played. */
    if (fleet_app_solo_in_hand(app)) {
        char status[48];

        fleet_view_status(&app->game, status, sizeof(status));
        lv_label_set_text(ui->resume_note, status);
        lv_obj_remove_flag(ui->resume, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ui->resume, LV_OBJ_FLAG_HIDDEN);
        app->replace_armed = 0;
    }
    /* QUICK PLAY: brass and first when nothing is waiting; a plain key under
     * RESUME when something is, and - armed - a warning of what it replaces. */
    lv_obj_remove_style(ui->quick, pos_style(POS_STYLE_FLEET_BUTTON_FIRE), 0);
    lv_obj_remove_style(ui->quick, pos_style(POS_STYLE_FLEET_BUTTON), 0);
    if (app->replace_armed) {
        pos_style_add(ui->quick, POS_STYLE_FLEET_BUTTON_FIRE, 0);
        set_title(ui->quick, "REPLACE SAVED BATTLE?");
        lv_label_set_text(ui->quick_note, "TAP AGAIN TO START NEW \xc2\xb7 THE SAVED BATTLE IS LOST");
    } else {
        if (fleet_app_solo_in_hand(app)) {
            pos_style_add(ui->quick, POS_STYLE_FLEET_BUTTON, 0);
        }
        set_title(ui->quick, "QUICK PLAY");
        lv_label_set_text(ui->quick_note, "CLASSIC \xc2\xb7 OFFICER \xc2\xb7 FLEET DEPLOYED FOR YOU");
    }
    fleet_tone(ui->quick_note, fleet_app_solo_in_hand(app) && !app->replace_armed
                                   ? POS_STYLE_FLEET_TEXT_DIM : POS_STYLE_FLEET_TEXT_INK);

    /* MULTIPLAYER: what pressing it will do, in a player's words. */
    fleet_tone(ui->multi_note, POS_STYLE_FLEET_TEXT_DIM);
    if (!app->mp) {
        lv_label_set_text(ui->multi_note, "NOT AVAILABLE ON THIS DEVICE");
        fleet_button_set_enabled(ui->multi, 0);
    } else {
        const struct fleet_match *m = app->mp->ready ? &app->mp->m : NULL;

        fleet_button_set_enabled(ui->multi, 1);
        if (fleet_app_mp_elsewhere(app)) {
            snprintf(text, sizeof(text), "RESUME YOUR MATCH WITH %s", app->mp_other_peer);
            fleet_tone(ui->multi_note, POS_STYLE_FLEET_TEXT_SONAR);
        } else if (m && m->phase == FLEET_MP_INVITED) {
            snprintf(text, sizeof(text), "%s INVITES YOU", fleet_app_peer(app, peer, sizeof(peer)));
            fleet_tone(ui->multi_note, POS_STYLE_FLEET_TEXT_BRASS);
        } else if (fleet_app_mp_waiting(app) ||
                   (m && fleet_match_active(m) && m->phase >= FLEET_MP_DEPLOY)) {
            snprintf(text, sizeof(text), "RESUME YOUR MATCH WITH %s",
                     fleet_app_peer(app, peer, sizeof(peer)));
            fleet_tone(ui->multi_note, POS_STYLE_FLEET_TEXT_SONAR);
        } else {
            snprintf(text, sizeof(text), "PLAY ANOTHER DOORS DEVICE NEARBY");
        }
        lv_label_set_text(ui->multi_note, text);
    }

    {
        int volume = pocketos_shell_volume_effective();

        toggle(ui->sound, !app->prefs.sound ? "SOUND OFF"
                              : (volume <= 0 ? "SOUND \xc2\xb7 MUTED" : "SOUND ON"),
               app->prefs.sound && volume > 0);
        toggle(ui->deploy, app->prefs.auto_deploy ? "MP FLEET \xc2\xb7 AUTO" : "MP FLEET \xc2\xb7 MANUAL",
               app->prefs.auto_deploy);
    }
}

/* Every refresh ends with the type held at Small (fleet_app_hold_type). */
void fleet_screen_home_refresh(struct fleet_app *app)
{
    home_refresh(app);
    fleet_app_hold_type(app);
}
