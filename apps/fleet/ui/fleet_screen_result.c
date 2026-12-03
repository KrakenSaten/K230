/*
 * PocketFleet Result screen: how the engagement ended.
 *
 * The outcome is a picture before it is a table (DS §63.5): the heading in
 * brass or ember, over it - where the body has the height - the scope with
 * the ship that decided it, and under it both fleets as they finished, five
 * hulls a side, struck through where they were sunk. The figures stand below
 * as they always did.
 *
 * Nothing in the picture is news: your own fleet is your own, and of the
 * opponent's it shows which ships were sunk - which every report of a sinking
 * already said - and nothing about where any of them lay.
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

#include <stdio.h>
#include <stdlib.h>

/* The two fleets under the heading: px a square, the hulls' height, the gap
 * between hulls, and the room the strip takes below the heading's words. */
#define REVIEW_UNIT 11
#define REVIEW_H 14
#define REVIEW_GAP 6
#define REVIEW_ROOM 58
/* The scope over the heading, down the page only. */
#define EMBLEM_ROOM 196
#define EMBLEM_R 84

struct fleet_result_ui {
    struct fleet_app *app;
    lv_obj_t *heading;
    lv_obj_t *opponent;
    lv_obj_t *rounds;
    lv_obj_t *shots;
    lv_obj_t *accuracy;
    lv_obj_t *enemy_accuracy;
    lv_obj_t *survivors;
    /* The outcome stays at the top in both shapes. Across the page the two
     * accounts of it stand side by side and the two ways on stand under
     * them, so nothing has to be scrolled to read how it ended. */
    lv_obj_t *panels;
    lv_obj_t *engagement;
    lv_obj_t *gunnery;
    lv_obj_t *foot;
    lv_obj_t *again;
    lv_obj_t *command;
    /* Multiplayer only, last in the foot: the chat outlasts the match until
     * it is put away, for the word after the last shot. */
    lv_obj_t *chat;
    /* Multiplayer only, at the end of ENGAGEMENT so the rows above keep their
     * places: whether the opponent's fleet checked out. In multiplayer the
     * Rounds row says how the match ended instead - Shots fired already
     * counts the rounds. */
    lv_obj_t *verify_row;
    lv_obj_t *verify;
    lv_obj_t *rounds_key;
    int emblem;             /* the scope is drawn: the body is the tall one */
    /* What the picture shows, worked out at refresh so the draw callback
     * reads no match: +1 won, -1 lost, 0 neither; and which ships each side
     * lost, one bit a ship. */
    int8_t outcome;
    uint8_t own_lost;
    uint8_t enemy_lost;
};

static int multi(struct fleet_app *app)
{
    return app->mode == FLEET_MODE_MULTI && app->mp && app->mp->ready;
}

static void on_again(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    fleet_app_cue(app, FLEET_CUE_KEY);
    if (multi(app)) {
        /* REMATCH: the same opponent, invited again - theirs to accept. While
         * the fleets are still being compared there is nobody to invite yet,
         * and the key leads to the lobby as it always did. */
        if (app->mp->m.phase == FLEET_MP_DONE) {
            (void)fleet_app_mp_rematch(app);
            return;
        }
        fleet_app_multiplayer(app);
        return;
    }
    fleet_app_play_again(app);
}

static void on_command(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    if (multi(app) && app->mp->m.phase == FLEET_MP_DONE) {
        fleet_session_dismiss(app->mp, fleet_app_now(app));
    }
    fleet_app_show(app, FLEET_SCREEN_HOME);
}

static void on_chat(lv_event_t *e)
{
    fleet_app_chat(lv_event_get_user_data(e));
}

/* One fleet as five hulls in a row from x, and its name over them. */
static void review(lv_layer_t *layer, struct fleet_result_ui *ui, int32_t x, int32_t y,
                   const char *name, uint8_t lost, int known)
{
    lv_draw_label_dsc_t dsc;
    lv_area_t a;
    int ship;

    lv_draw_label_dsc_init(&dsc);
    dsc.font = lv_obj_get_style_text_font(ui->rounds_key, LV_PART_MAIN);
    dsc.color = pos_fleet_ink(POS_FLEET_TEXT_DIM);
    dsc.text = name;
    if (dsc.font) {
        a.x1 = x;
        a.x2 = x + 260;
        a.y1 = y - lv_font_get_line_height(dsc.font) - 4;
        a.y2 = y - 4;
        lv_draw_label(layer, &dsc, &a);
    }
    for (ship = 0; ship < FLEET_SHIP_COUNT; ship++) {
        int len = fleet_ship_length((enum fleet_ship)ship) * REVIEW_UNIT;
        int gone = (lost >> ship) & 1;

        a.x1 = x;
        a.x2 = x + len - 1;
        a.y1 = y;
        a.y2 = y + REVIEW_H - 1;
        fleet_art_ship(layer, &a, (enum fleet_ship)ship, 0,
                       gone ? FLEET_ART_PLATE_OFF : FLEET_ART_PLATE,
                       gone || known ? LV_OPA_COVER : LV_OPA_50);
        if (gone) {
            fleet_art_line(layer, a.x1 + 1, a.y2 - 2, a.x2 - 1, a.y1 + 2, 2,
                           pos_fleet_ink(POS_FLEET_FLAME), LV_OPA_COVER);
        }
        x += len + REVIEW_GAP;
    }
}

static void heading_draw(lv_event_t *e)
{
    struct fleet_result_ui *ui = lv_event_get_user_data(e);
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const int32_t fleet_w = FLEET_HULL_CELLS * REVIEW_UNIT + (FLEET_SHIP_COUNT - 1) * REVIEW_GAP;
    lv_area_t a;
    int32_t x;
    int32_t y;

    if (!ui || !layer) {
        return;
    }
    lv_obj_get_coords(obj, &a);
    /* Down the page: centred under the words. Across it: at the far end of
     * the words' own line, where the heading leaves the room, so the figures
     * below keep their height. */
    y = a.y2 - REVIEW_H - 4;
    x = ui->emblem ? a.x1 + (lv_area_get_width(&a) - 2 * fleet_w - 36) / 2
                   : a.x2 - 2 * fleet_w - 36;
    review(layer, ui, x, y, "YOUR FLEET", ui->own_lost, 1);
    review(layer, ui, x + fleet_w + 36, y, "ENEMY FLEET", ui->enemy_lost, 0);
    if (ui->emblem) {
        int32_t cx = (a.x1 + a.x2) / 2;
        int32_t cy = a.y1 + EMBLEM_ROOM / 2 - 4;
        int32_t len = EMBLEM_R * 17 / 10;
        lv_area_t box;

        fleet_art_sonar(layer, cx, cy, EMBLEM_R, ui->outcome > 0 ? 315 : -1,
                        ui->outcome < 0 ? LV_OPA_60 : LV_OPA_COVER);
        box.x1 = cx - len / 2;
        box.x2 = box.x1 + len - 1;
        box.y1 = cy - len / 14;
        box.y2 = box.y1 + len / 7 - 1;
        if (ui->outcome > 0) {
            /* Theirs, burning from end to end. */
            fleet_art_ship(layer, &box, FLEET_SHIP_BATTLESHIP, 0, FLEET_ART_WRECK, LV_OPA_COVER);
            fleet_art_fire(layer, box.x1 + len / 4, cy, len / 12, -1);
            fleet_art_fire(layer, box.x1 + len * 6 / 10, cy, len / 10, -1);
        } else if (ui->outcome < 0) {
            /* Yours, dark in the water, and the ring that found her. */
            fleet_art_ship(layer, &box, FLEET_SHIP_BATTLESHIP, 0, FLEET_ART_LOST, LV_OPA_COVER);
            fleet_art_ring(layer, cx, cy, EMBLEM_R, 2, pos_fleet_ink(POS_FLEET_EMBER), LV_OPA_COVER);
            fleet_art_fire(layer, cx + len / 8, cy, len / 11, -1);
        } else {
            fleet_art_ship(layer, &box, FLEET_SHIP_BATTLESHIP, 0, FLEET_ART_AFLOAT, LV_OPA_60);
        }
    }
}

lv_obj_t *fleet_screen_result_create(struct fleet_app *app, lv_obj_t *parent)
{
    struct fleet_result_ui *ui = calloc(1, sizeof(*ui));
    lv_obj_t *screen;
    lv_obj_t *panel;

    if (!ui) {
        return NULL;
    }
    ui->app = app;
    app->result = ui;
    screen = fleet_app_screen_container(parent);

    /* DS §3 hero-40, the size the outcome of an engagement calls for. */
    ui->heading = fleet_label(screen, "", POS_STYLE_HERO_40, POS_STYLE_FLEET_TEXT_BRASS);
    lv_label_set_long_mode(ui->heading, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(ui->heading, LV_PCT(100));
    lv_obj_set_style_pad_bottom(ui->heading, REVIEW_ROOM, 0);
    lv_obj_add_event_cb(ui->heading, heading_draw, LV_EVENT_DRAW_MAIN, ui);

    ui->panels = fleet_app_box(screen);
    panel = fleet_list_panel(ui->panels, "ENGAGEMENT");
    ui->engagement = panel;
    ui->opponent = fleet_kv_row(panel, "Opponent", "-");
    ui->rounds = fleet_kv_row(panel, "Rounds", "-");
    ui->survivors = fleet_kv_row(panel, "Your fleet", "-");
    ui->verify = fleet_kv_row(panel, "Their fleet", "-");
    ui->verify_row = lv_obj_get_parent(ui->verify);
    ui->rounds_key = lv_obj_get_child(lv_obj_get_parent(ui->rounds), 0);

    panel = fleet_list_panel(ui->panels, "GUNNERY");
    ui->gunnery = panel;
    ui->shots = fleet_kv_row(panel, "Shots fired", "-");
    ui->accuracy = fleet_kv_row(panel, "Your accuracy", "-");
    ui->enemy_accuracy = fleet_kv_row(panel, "Enemy accuracy", "-");

    ui->foot = fleet_app_box(screen);
    ui->again = fleet_button_primary(ui->foot, "PLAY AGAIN", on_again, app);
    ui->command = fleet_button_secondary(ui->foot, "MENU", on_command, app);
    ui->chat = fleet_button_secondary(ui->foot, "CHAT", on_chat, app);
    lv_obj_add_flag(ui->chat, LV_OBJ_FLAG_HIDDEN);
    return screen;
}

void fleet_screen_result_relayout(struct fleet_app *app, int wide)
{
    struct fleet_result_ui *ui = app ? app->result : NULL;

    if (!ui) {
        return;
    }
    /* The screen keeps its column: the heading stays over everything. */
    fleet_app_screen_flow(app->screen[FLEET_SCREEN_RESULT], wide, 0);
    /* The scope stands over the heading where there is height for it: down
     * the page. Across it the body is all figures and keys already. */
    ui->emblem = !wide;
    lv_obj_set_style_pad_top(ui->heading, wide ? 0 : EMBLEM_ROOM, 0);
    lv_obj_set_style_pad_bottom(ui->heading, wide ? 0 : REVIEW_ROOM, 0);
    lv_obj_set_style_text_align(ui->heading, wide ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER, 0);
    fleet_app_box_split(ui->panels, wide);
    /* Side by side, the two panels start on one line whatever their heights
     * (multiplayer's ENGAGEMENT has a row more than GUNNERY). */
    lv_obj_set_flex_align(ui->panels, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    fleet_app_box_split(ui->foot, wide);
    lv_obj_set_flex_grow(ui->panels, wide ? 1 : 0);
    lv_obj_set_height(ui->panels, wide ? LV_PCT(100) : LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(ui->foot, 0);
    lv_obj_set_height(ui->foot, LV_SIZE_CONTENT);
    /* Side by side across the page, each half of what the row holds. */
    lv_obj_set_flex_grow(ui->engagement, wide ? 1 : 0);
    lv_obj_set_flex_grow(ui->gunnery, wide ? 1 : 0);
    lv_obj_set_width(ui->engagement, wide ? LV_PCT(50) : LV_PCT(100));
    lv_obj_set_width(ui->gunnery, wide ? LV_PCT(50) : LV_PCT(100));
    lv_obj_set_flex_grow(ui->again, wide ? 1 : 0);
    lv_obj_set_flex_grow(ui->command, wide ? 1 : 0);
    lv_obj_set_width(ui->again, wide ? LV_PCT(50) : LV_PCT(100));
    lv_obj_set_width(ui->command, wide ? LV_PCT(50) : LV_PCT(100));
    /* Across the page the row's buttons share it equally, two or three. */
    lv_obj_set_flex_grow(ui->chat, wide ? 1 : 0);
    lv_obj_set_width(ui->chat, wide ? LV_PCT(33) : LV_PCT(100));
}

/* Which ships of a board are sunk, one bit a ship. For the opponent's this is
 * read from the target board, which holds only what reports have said. */
static uint8_t lost_of(const struct fleet_board *board)
{
    uint8_t bits = 0;
    int ship;

    for (ship = 0; ship < FLEET_SHIP_COUNT; ship++) {
        if (fleet_board_ship_sunk(board, (enum fleet_ship)ship)) {
            bits |= (uint8_t)(1u << ship);
        }
    }
    return bits;
}

static void show_outcome(struct fleet_result_ui *ui, int outcome)
{
    ui->outcome = (int8_t)outcome;
    fleet_tone(ui->heading, outcome > 0 ? POS_STYLE_FLEET_TEXT_BRASS
                                        : (outcome < 0 ? POS_STYLE_FLEET_TEXT_EMBER
                                                       : POS_STYLE_FLEET_TEXT_DIM));
    lv_obj_invalidate(ui->heading);
}

static void result_refresh(struct fleet_app *app)
{
    struct fleet_result_ui *ui;
    const struct fleet_game *game;
    char text[48];

    if (!app || !app->result) {
        return;
    }
    ui = app->result;
    game = &app->game;
    if (multi(app)) {
        const struct fleet_match *m = &app->mp->m;
        char peer[40];

        fleet_app_peer(app, peer, sizeof(peer));
        lv_label_set_text(ui->heading, fleet_view_mp_outcome(m));
        ui->own_lost = lost_of(&m->own);
        ui->enemy_lost = lost_of(&m->target);
        show_outcome(ui, m->outcome == FLEET_OUTCOME_WIN ? 1
                             : (m->outcome == FLEET_OUTCOME_LOSS ? -1 : 0));
        lv_label_set_text(ui->opponent, peer);
        lv_label_set_text(ui->rounds_key, "Ended");
        lv_label_set_text(ui->rounds, fleet_view_mp_ended(m));
        fleet_view_afloat(&m->own, text, sizeof(text));
        lv_label_set_text(ui->survivors, text);
        lv_label_set_text(ui->verify, fleet_view_mp_verify(m));
        fleet_tone(ui->verify, m->verify == FLEET_VERIFY_OK ? POS_STYLE_FLEET_TEXT_SONAR
                                   : (m->verify == FLEET_VERIFY_MISMATCH ? POS_STYLE_FLEET_TEXT_EMBER
                                                                         : POS_STYLE_FLEET_TEXT));
        lv_obj_remove_flag(ui->verify_row, LV_OBJ_FLAG_HIDDEN);
        snprintf(text, sizeof(text), "%d", fleet_match_shots_by(m, (enum fleet_mp_role)m->role));
        lv_label_set_text(ui->shots, text);
        fleet_view_mp_accuracy(m, 1, text, sizeof(text));
        lv_label_set_text(ui->accuracy, text);
        fleet_view_mp_accuracy(m, 0, text, sizeof(text));
        lv_label_set_text(ui->enemy_accuracy, text);
        /* REMATCH once the match is done with; until then the fleets are
         * still being compared and the key is the way to the lobby. */
        lv_label_set_text(lv_obj_get_child(ui->again, 0),
                          m->phase == FLEET_MP_DONE ? "REMATCH" : "MULTIPLAYER");
        if (fleet_match_chat_open(m) || m->chat.count) {
            char title[32];
            char preview[FLEET_CHAT_TEXT_MAX + 64];

            fleet_view_mp_chat_tile(m, peer, title, sizeof(title), preview, sizeof(preview));
            lv_label_set_text(lv_obj_get_child(ui->chat, 0), title);
            lv_obj_remove_flag(ui->chat, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(ui->chat, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    lv_obj_add_flag(ui->chat, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui->verify_row, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(ui->rounds_key, "Rounds");
    lv_label_set_text(lv_obj_get_child(ui->again, 0), "PLAY AGAIN");

    lv_label_set_text(ui->heading, fleet_view_outcome(game));
    ui->own_lost = lost_of(&game->board[FLEET_SIDE_PLAYER]);
    /* The match is over and was against the device: its board is no secret
     * now, and all this reads from it is which ships went down. */
    ui->enemy_lost = lost_of(&game->board[FLEET_SIDE_OPPONENT]);
    show_outcome(ui, !fleet_game_is_over(game) ? 0
                         : (game->winner == FLEET_SIDE_PLAYER ? 1 : -1));
    lv_label_set_text(ui->opponent,
                      fleet_difficulty_name((enum fleet_difficulty)game->difficulty));
    snprintf(text, sizeof(text), "%u", (unsigned)game->turn);
    lv_label_set_text(ui->rounds, text);
    fleet_view_afloat(&game->board[FLEET_SIDE_PLAYER], text, sizeof(text));
    lv_label_set_text(ui->survivors, text);
    snprintf(text, sizeof(text), "%u", (unsigned)game->stats[FLEET_SIDE_PLAYER].shots);
    lv_label_set_text(ui->shots, text);
    fleet_view_accuracy(&game->stats[FLEET_SIDE_PLAYER], text, sizeof(text));
    lv_label_set_text(ui->accuracy, text);
    fleet_view_accuracy(&game->stats[FLEET_SIDE_OPPONENT], text, sizeof(text));
    lv_label_set_text(ui->enemy_accuracy, text);
}

/* Every refresh ends with the type held at Small (fleet_app_hold_type): a
 * refresh may put back a role that carries a font. */
void fleet_screen_result_refresh(struct fleet_app *app)
{
    result_refresh(app);
    fleet_app_hold_type(app);
}
