/*
 * PocketFleet Command screen: choose an opponent and start an engagement.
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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* A roster row's picture of its ship: px a square, and how tall. */
#define PLATE_UNIT 14
#define PLATE_H 16

struct fleet_command_ui {
    struct fleet_app *app;
    lv_obj_t *segments;
    lv_obj_t *brief;
    lv_obj_t *saved_state;
    lv_obj_t *resume;
    /* Four panels and one action. Across the page they stand in three
     * columns - the choice, the fleet, the terms - which is the split that
     * lets all four be read at once without scrolling anything, and DEPLOY
     * FLEET sits on a foot row below them, one column wide. */
    lv_obj_t *cols;
    lv_obj_t *left;
    lv_obj_t *mid;
    lv_obj_t *right;
    lv_obj_t *saved;
    lv_obj_t *foot;
    lv_obj_t *deploy;
    /* Multiplayer: under OPPONENT, because it is the other kind of opponent,
     * and because across the page that column is short enough to show it
     * without scrolling. After OPPONENT, so every panel keeps its place. */
    lv_obj_t *multi;
    lv_obj_t *multi_state;
    /* One row, so a second way in costs the panel no height: MULTIPLAYER
     * alone, as it always was, or - on a device that can do both - LoRa's
     * button beside the local network's. */
    lv_obj_t *multi_row;
    lv_obj_t *multi_open;
    lv_obj_t *multi_lan;
};

static void on_difficulty(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);
    lv_obj_t *seg = lv_event_get_target_obj(e);
    lv_obj_t *bar = lv_obj_get_parent(seg);
    uint32_t count = lv_obj_get_child_count(bar);
    uint32_t i;

    for (i = 0; i < count; i++) {
        if (lv_obj_get_child(bar, (int32_t)i) == seg) {
            app->difficulty = (uint8_t)i;
            break;
        }
    }
    fleet_screen_command_refresh(app);
}

static void on_deploy(lv_event_t *e)
{
    /* On to deployment - or, over a match that is not finished, armed: the
     * key then says what a second press replaces (fleet_app_custom_match). */
    fleet_app_custom_match(lv_event_get_user_data(e));
}

static void on_resume(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    app->replace_armed = 0;
    fleet_app_resume(app);
}

/* One of the two ways in, shown and not to be pressed, or back as it was.
 * Not fleet_button_set_enabled: that one is for a primary button and would
 * make these one. Only ever called on a device with both transports. */
static void way_enabled(lv_obj_t *button, int enabled)
{
    if (enabled) {
        lv_obj_remove_style(button, pos_style(POS_STYLE_FLEET_BUTTON_DISABLED), 0);
        lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    } else if (lv_obj_has_flag(button, LV_OBJ_FLAG_CLICKABLE)) {
        pos_style_add(button, POS_STYLE_FLEET_BUTTON_DISABLED, 0);
        lv_obj_remove_flag(button, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_invalidate(button);
}

static void on_multiplayer(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    /* The lobby opens either way. With a match in hand it says the match is
     * under way and offers RESUME and FORFEIT - the only place FORFEIT is -
     * so this must not jump past it to the board. This press is the player
     * choosing multiplayer, and only now does anything talk to the mesh
     * service. On a device with both transports this button is LoRa's:
     * LORA, or RESUME MATCH for a match that is on LoRa. */
    if (app->mp_lan_offered) {
        fleet_app_multiplayer_on(app, FLEET_MP_MESH);
    } else {
        fleet_app_multiplayer(app);
    }
}

static void on_local_network(lv_event_t *e)
{
    /* The player choosing the local network, or resuming a match on it:
     * only now is peerd asked anything. */
    fleet_app_multiplayer_on(lv_event_get_user_data(e), FLEET_MP_LAN);
}

/* The ship herself, as long as she is, at the end of her row. */
static void plate_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;

    if (layer) {
        lv_obj_get_coords(obj, &a);
        fleet_art_ship(layer, &a, (enum fleet_ship)(intptr_t)lv_event_get_user_data(e), 0,
                       FLEET_ART_PLATE, LV_OPA_COVER);
    }
}

static void ship_pips(lv_obj_t *parent, enum fleet_ship ship)
{
    lv_obj_t *box = lv_obj_create(parent);

    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, fleet_ship_length(ship) * PLATE_UNIT, PLATE_H);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, plate_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)ship);
}

lv_obj_t *fleet_screen_command_create(struct fleet_app *app, lv_obj_t *parent)
{
    static const char *const levels[FLEET_DIFFICULTY_COUNT] = {
        "RECRUIT", "OFFICER", "COMMANDER", "ADMIRAL"
    };
    struct fleet_command_ui *ui = calloc(1, sizeof(*ui));
    lv_obj_t *screen;
    lv_obj_t *panel;
    lv_obj_t *bar;
    int i;

    if (!ui) {
        return NULL;
    }
    ui->app = app;
    app->command = ui;
    screen = fleet_app_screen_container(parent);
    ui->cols = fleet_app_box(screen);
    ui->left = fleet_app_box(ui->cols);
    ui->mid = fleet_app_box(ui->cols);
    ui->right = fleet_app_box(ui->cols);
    ui->foot = fleet_app_box(screen);

    panel = fleet_panel(ui->left, "OPPONENT");
    bar = fleet_segments(panel, levels, FLEET_DIFFICULTY_COUNT);
    for (i = 0; i < FLEET_DIFFICULTY_COUNT; i++) {
        lv_obj_add_event_cb(lv_obj_get_child(bar, i), on_difficulty, LV_EVENT_CLICKED, app);
    }
    ui->segments = bar;
    ui->brief = fleet_label(panel, "", POS_STYLE_TEXT_SECONDARY, POS_STYLE_FLEET_TEXT_DIM);
    lv_label_set_long_mode(ui->brief, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(ui->brief, LV_PCT(100));

    panel = fleet_list_panel(ui->mid, "YOUR FLEET");
    for (i = 0; i < FLEET_SHIP_COUNT; i++) {
        lv_obj_t *row = fleet_row(panel, POCKETUI_ROW_H, i < FLEET_SHIP_COUNT - 1);

        fleet_label(row, fleet_ship_name((enum fleet_ship)i), POS_STYLE_ROW_TITLE,
                    POS_STYLE_FLEET_TEXT);
        ship_pips(row, (enum fleet_ship)i);
    }

    panel = fleet_list_panel(ui->right, "ENGAGEMENT");
    fleet_kv_row(panel, "Waters", "10 \xc3\x97 10");
    fleet_kv_row(panel, "Shots per turn", "1");
    fleet_kv_row(panel, "Hulls to sink", "17");

    panel = fleet_panel(ui->right, "SAVED ENGAGEMENT");
    ui->saved = panel;
    ui->saved_state = fleet_label(panel, "", POS_STYLE_TEXT_SECONDARY, POS_STYLE_FLEET_TEXT_DIM);
    lv_label_set_long_mode(ui->saved_state, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(ui->saved_state, LV_PCT(100));
    ui->resume = fleet_button_secondary(panel, "RESUME", on_resume, app);

    panel = fleet_panel(ui->left, "MULTIPLAYER");
    ui->multi = panel;
    ui->multi_state = fleet_label(panel, "", POS_STYLE_TEXT_SECONDARY, POS_STYLE_FLEET_TEXT_DIM);
    lv_label_set_long_mode(ui->multi_state, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(ui->multi_state, LV_PCT(100));
    ui->multi_row = fleet_hbox(panel, LV_SIZE_CONTENT, 12);
    /* The row is exactly its buttons' size and paints nothing: a button's
     * outer band (the Neon theme's) must be drawn as it was when the button
     * stood in the panel itself. */
    fleet_app_allow_overflow(ui->multi_row);
    ui->multi_open = fleet_button_secondary(ui->multi_row, "MULTIPLAYER", on_multiplayer, app);
    lv_obj_set_flex_grow(ui->multi_open, 1);
    ui->multi_lan = fleet_button_secondary(ui->multi_row, "LOCAL NETWORK", on_local_network, app);
    lv_obj_set_flex_grow(ui->multi_lan, 1);
    lv_obj_add_flag(ui->multi_lan, LV_OBJ_FLAG_HIDDEN);

    ui->deploy = fleet_button_primary(ui->foot, "DEPLOY FLEET", on_deploy, app);
    return screen;
}

/* Three columns of panels with the ways on under them. The roster is taller
 * than a 386 px body whatever the split, so a column scrolls - which is what a
 * landscape column does elsewhere (DS §24.1, §25.1, §26.1). Three columns
 * rather than two is what leaves only the roster needing it. DEPLOY FLEET is
 * kept off the columns entirely, on a foot row at one column's width: the
 * primary action must never be the thing that has been scrolled out of
 * sight, and it has no business stretching across the whole body either. */
void fleet_screen_command_relayout(struct fleet_app *app, int wide)
{
    struct fleet_command_ui *ui = app ? app->command : NULL;
    lv_obj_t *col[3];
    int i;

    if (!ui) {
        return;
    }
    /* The screen keeps its column in both shapes: the panels turn across the
     * page, the action stays under them. */
    fleet_app_screen_flow(app->screen[FLEET_SCREEN_COMMAND], wide, 0);
    fleet_app_box_split(ui->cols, wide);
    fleet_app_box_column(ui->left, wide);
    fleet_app_box_column(ui->mid, wide);
    fleet_app_box_column(ui->right, wide);
    /* The foot is a row in the wide shape so its one button can take a third
     * of it and sit at the end, rather than stretch across the whole body. */
    fleet_app_box_split(ui->foot, wide);
    lv_obj_set_flex_grow(ui->foot, 0);
    lv_obj_set_height(ui->foot, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(ui->foot, wide ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_width(ui->deploy, wide ? LV_PCT(33) : LV_PCT(100));

    /* RESUME is the other way to start an engagement, and across the page it
     * belongs beside DEPLOY FLEET rather than at the end of a column that
     * scrolls - a saved match is exactly when it is the button you want, and
     * it must not be the thing below the fold. Down the page it goes back
     * inside the panel that describes the saved match, where v0.0.10 has it.
     * The button is moved, never rebuilt, so its handler and its hidden state
     * come with it. */
    if (lv_obj_get_parent(ui->resume) != (wide ? ui->foot : ui->saved)) {
        lv_obj_set_parent(ui->resume, wide ? ui->foot : ui->saved);
        if (wide) {
            lv_obj_move_to_index(ui->resume, 0);
        }
    }
    lv_obj_set_width(ui->resume, wide ? LV_PCT(33) : LV_PCT(100));
    /* cols takes the height the foot leaves; a column shows what it can of
     * its panels and scrolls the rest. */
    lv_obj_set_flex_grow(ui->cols, wide ? 1 : 0);
    lv_obj_set_height(ui->cols, wide ? LV_PCT(100) : LV_SIZE_CONTENT);

    /* This is the one screen whose first object is a captioned panel, and a
     * caption straddles the panel's top border. Whatever clips above that
     * panel is what has to leave room for it: down the page that is the
     * frame, so the room goes above the columns; across the page each column
     * is its own scroller, so the room goes inside each of them. */
    lv_obj_set_style_pad_top(ui->cols, wide ? 0 : FLEET_CAPTION_RISE, 0);
    col[0] = ui->left;
    col[1] = ui->mid;
    col[2] = ui->right;
    {
        /* The room the difficulty bar has: a column, less the panel's
         * padding and hairline. Worked out from the box and the styles, not
         * measured - this runs inside LVGL's layout pass (on_frame_size),
         * before anything below the frame has a size. At a larger text size
         * "COMMANDER" may not fit a quarter of a landscape column; the bar
         * then goes two by two (fleet_segments_fit, DS §46). */
        lv_obj_t *panel = lv_obj_get_parent(ui->segments);
        int32_t w = lv_area_get_width(&app->layout_guard.area) - lv_obj_get_style_pad_left(app->frame, 0) -
                    lv_obj_get_style_pad_right(app->frame, 0);
        int32_t c = wide ? (w - 2 * lv_obj_get_style_pad_column(ui->cols, 0)) / 3 : w;

        fleet_segments_fit(ui->segments, c - lv_obj_get_style_pad_left(panel, 0) -
                                             lv_obj_get_style_pad_right(panel, 0) -
                                             2 * lv_obj_get_style_border_width(panel, 0));
    }
    for (i = 0; i < 3; i++) {
        lv_obj_set_style_pad_top(col[i], wide ? FLEET_CAPTION_RISE : 0, 0);
        if (wide) {
            lv_obj_add_flag(col[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_scroll_dir(col[i], LV_DIR_VER);
            /* A scroller clips: that is what makes a scroll look like one. */
            lv_obj_remove_flag(col[i], LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        } else {
            /* Down the page there is one scroller, the frame. A column that
             * kept a scroll position would hold its panels off the top of a
             * stack that is already where it should be. */
            lv_obj_scroll_to_y(col[i], 0, LV_ANIM_OFF);
            lv_obj_remove_flag(col[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_flag(col[i], LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        }
    }
}

static void command_refresh(struct fleet_app *app)
{
    struct fleet_command_ui *ui;

    if (!app || !app->command) {
        return;
    }
    ui = app->command;
    fleet_segments_select(ui->segments, app->difficulty);
    lv_label_set_text(ui->brief,
                      fleet_view_difficulty_brief((enum fleet_difficulty)app->difficulty));

    fleet_tone(ui->saved_state, POS_STYLE_FLEET_TEXT_DIM);
    /* DEPLOY FLEET over a match that is not finished says so, and asks twice. */
    lv_label_set_text(lv_obj_get_child(ui->deploy, 0),
                      app->replace_armed ? "REPLACE SAVED BATTLE?" : "DEPLOY FLEET");
    fleet_button_set_fire(ui->deploy, app->replace_armed);
    if (app->resumable) {
        char status[48];

        fleet_view_status(&app->game, status, sizeof(status));
        if (app->replace_armed) {
            lv_label_set_text_fmt(ui->saved_state, "Press again to replace the engagement that "
                                                   "is waiting (%s). RESUME continues it.", status);
            fleet_tone(ui->saved_state, POS_STYLE_FLEET_TEXT_EMBER);
        } else {
            lv_label_set_text_fmt(ui->saved_state, "An engagement is waiting: %s.", status);
        }
        lv_obj_remove_flag(ui->resume, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (app->storage_ok) {
            lv_label_set_text(ui->saved_state, "Nothing stored. A new engagement is "
                                               "saved after every turn.");
        } else {
            /* A warning, not an error: the game plays perfectly well without
             * it, only Resume is gone. */
            fleet_tone(ui->saved_state, POS_STYLE_FLEET_TEXT_EMBER);
            lv_label_set_text(ui->saved_state, "Storage is unavailable. This engagement "
                                               "lasts for the session only.");
        }
        lv_obj_add_flag(ui->resume, LV_OBJ_FLAG_HIDDEN);
    }

    {
        char peer[40];
        const struct fleet_match *m = app->mp && app->mp->ready ? &app->mp->m : NULL;
        lv_obj_t *label = lv_obj_get_child(ui->multi_open, 0);
        lv_obj_t *lan_label = lv_obj_get_child(ui->multi_lan, 0);
        char text[120];
        int lan = app->mp_transport == FLEET_MP_LAN;
        int waiting = fleet_app_mp_waiting(app) || (m && fleet_match_active(m));

        if (!app->mp) {
            lv_label_set_text(ui->multi_state, "Not available on this device.");
            lv_obj_add_flag(ui->multi_open, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(ui->multi_lan, LV_OBJ_FLAG_HIDDEN);
        } else if (!app->mp_lan_offered) {
            /* LoRa alone: one button and the words it always had. */
            fleet_view_mp_command(waiting ? 0 : -1, fleet_app_peer(app, peer, sizeof(peer)), 0, 0,
                                  0, text, sizeof(text));
            lv_label_set_text(ui->multi_state, text);
            lv_label_set_text(label, waiting ? "RESUME MATCH" : "MULTIPLAYER");
            lv_obj_remove_flag(ui->multi_open, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(ui->multi_lan, LV_OBJ_FLAG_HIDDEN);
        } else {
            /* Both transports, each on its own button, always: LoRa's first.
             * With a match in hand, or an invitation open, on one of them the
             * other stands disabled and the panel says why (M2-PLAN 1.1). */
            int choice = fleet_app_mp_choice(app);
            int held = -1;              /* the transport a match is in hand on */
            int open_on = -1;           /* the one that can be entered, when not both */

            if (fleet_app_mp_elsewhere(app)) {
                held = !lan;
                snprintf(peer, sizeof(peer), "%s", app->mp_other_peer);
            } else if (waiting) {
                held = lan;
                fleet_app_peer(app, peer, sizeof(peer));
            }
            if (held >= 0) {
                open_on = held;
            } else if (!choice) {
                open_on = lan;
            }
            fleet_view_mp_command(held, peer, 1, choice, open_on > 0, text, sizeof(text));
            lv_label_set_text(ui->multi_state, text);
            lv_label_set_text(label, held == 0 ? "RESUME MATCH" : "LORA");
            lv_label_set_text(lan_label, held == 1 ? "RESUME MATCH" : "LOCAL NETWORK");
            lv_obj_remove_flag(ui->multi_open, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(ui->multi_lan, LV_OBJ_FLAG_HIDDEN);
            way_enabled(ui->multi_open, open_on != 1);
            way_enabled(ui->multi_lan, open_on != 0);
        }
    }
}

/* Every refresh ends with the type held at Small (fleet_app_hold_type): a
 * refresh may put back a role that carries a font. */
void fleet_screen_command_refresh(struct fleet_app *app)
{
    command_refresh(app);
    fleet_app_hold_type(app);
}
