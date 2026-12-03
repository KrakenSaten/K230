/*
 * PocketFleet Lobby: multiplayer's front door (docs/apps/FLEET_MULTIPLAYER.md,
 * UX states). The players the mesh has heard, the invitation in hand either
 * way, and the match in progress - with the one or two actions each of those
 * allows.
 *
 * Built like Command and out of the same parts: panels in columns, a foot row
 * with the way back, every object made once and only relabelled or hidden
 * afterwards. Nothing on it transmits by itself; each packet it causes is a
 * button a player pressed (INVITE, CANCEL, ACCEPT, DECLINE, MAKE VISIBLE,
 * RESUME, FORFEIT) or the protocol answering for a match the player is in.
 *
 * The same screen serves both transports. On the local network the list is
 * peerd's, the link line carries this device's address, and where LoRa has
 * MAKE VISIBLE there is ADD BY ADDRESS: a field for the other device's
 * address, for a network that does not carry announcements, and ASK - which
 * is the one more button that sends something (a question to that address).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "../fleet_app.h"

#include "../link/fleet_link_peer.h"
#include "../link/fleet_session.h"
#include "app.h"
#include "fleet_art.h"
#include "fleet_view_mp.h"
#include "fleet_widgets.h"
#include "pos_input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PEER_ROWS 5
#define PEER_ROW_H 56
#define ASK_W 132
#define ASK_GAP 12
/* A dotted IPv4 address at its longest. */
#define ADDRESS_MAX 15
/* The picture of the link in the match panel, and the room a row leaves for
 * its contact mark. */
#define LINKBAR_H 76
#define ROW_MARK_W 30

/* What the link picture shows (lobby_body decides; the draw reads no match). */
enum link_show {
    LINK_SHOW_DOWN = 0,     /* no service, no radio, no network */
    LINK_SHOW_OPEN,         /* listening: nobody chosen */
    LINK_SHOW_OUT,          /* our invitation on its way */
    LINK_SHOW_IN,           /* theirs, waiting for an answer */
    LINK_SHOW_JOINED,       /* a match in hand */
};

enum lobby_action {
    ACT_NONE = 0,
    ACT_INVITE,
    ACT_CANCEL,
    ACT_ACCEPT,
    ACT_DECLINE,
    ACT_RESUME,
    ACT_FORFEIT,
    ACT_RESULT,
    ACT_DISMISS,
    ACT_RETRY,
};

struct fleet_lobby_ui {
    struct fleet_app *app;
    lv_obj_t *screen;
    lv_obj_t *cols;
    lv_obj_t *left;
    lv_obj_t *right;
    lv_obj_t *foot;
    lv_obj_t *players;
    lv_obj_t *row[PEER_ROWS];
    lv_obj_t *row_label[PEER_ROWS];
    lv_obj_t *empty;
    lv_obj_t *visible;
    lv_obj_t *link_line;
    lv_obj_t *session_line;
    lv_obj_t *act;
    lv_obj_t *alt;
    lv_obj_t *back;
    /* Fleet 2.0, after everything that was here so each keeps its place:
     * the match panel itself, the picture of the link in it, and under the
     * two actions the two choices that used to be made elsewhere - who sets
     * out the fleet, and which way the match travels. */
    lv_obj_t *engage;
    lv_obj_t *linkbar;
    lv_obj_t *options;
    lv_obj_t *deploy_mode;
    lv_obj_t *transport;
    uint8_t link_show;
    struct fleet_link_peer peers[PEER_ROWS];
    int count;
    /* The player chosen, by key: the list re-sorts as nodes are heard, so a
     * row is only where that player happens to be this refresh. */
    uint8_t chosen[FLEET_KEY_BYTES];
    int has_chosen;
    int selected;           /* the chosen player's row now, or -1 */
    uint8_t act_kind;
    uint8_t alt_kind;
    char visible_note[64];
    /* The session would not begin a match: the other transport holds one. */
    int refused;
    /* The local network: asking a device at an address who it is. */
    lv_obj_t *ask_row;
    lv_obj_t *field;
    lv_obj_t *ask;
    int field_enabled;
    int built;                  /* every object exists: it may be laid out */
    int ask_open;               /* the address row is on show */
    int focus_pending;          /* the caret goes to the field at the next tick */
    char asked[ADDRESS_MAX + 1];    /* the address last asked, as typed */
    char pending[ADDRESS_MAX + 1];  /* one to ask as soon as the link is up */
    int answer_taken;           /* the answer to that question has been acted on */
    int64_t quiet_since;        /* since when nobody has been listed, or 0 */
};

static int on_lan(const struct fleet_lobby_ui *ui)
{
    return ui->app->mp_transport == FLEET_MP_LAN;
}

/* The network link's own detail, when the link has any to give: the virtual
 * opponent's does not, and then the lobby offers no address to ask. */
static int lan_info(const struct fleet_lobby_ui *ui, struct fleet_link_peer_info *info)
{
    return on_lan(ui) && ui->app->link && fleet_link_peer_info(ui->app->link, info) == 0;
}

/* The address row goes: the touch keyboard, called up for its field, goes
 * with it. */
static void close_ask(struct fleet_lobby_ui *ui)
{
    if (ui->ask_open) {
        ui->ask_open = 0;
        ui->focus_pending = 0;
        if (pocketos_shell_keyboard_visible()) {
            pocketos_shell_keyboard_hide();
        }
    }
}

static void set_field_enabled(struct fleet_lobby_ui *ui, int on)
{
    /* Only on a change: re-enabling a field re-adds it to the focus group. */
    if (ui->field && on != ui->field_enabled) {
        ui->field_enabled = on;
        pocketui_text_field_set_enabled(ui->field, on != 0);
    }
}

static struct fleet_session *session(struct fleet_lobby_ui *ui)
{
    return ui->app->mp;
}

static void set_button(lv_obj_t *btn, const char *text, int shown)
{
    lv_obj_t *label = lv_obj_get_child(btn, 0);

    if (label && text) {
        lv_label_set_text(label, text);
    }
    if (shown) {
        lv_obj_remove_flag(btn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(btn, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_row(lv_event_t *e)
{
    struct fleet_lobby_ui *ui = lv_event_get_user_data(e);
    lv_obj_t *row = lv_event_get_target_obj(e);
    int i;

    for (i = 0; i < ui->count; i++) {
        if (ui->row[i] == row) {
            memcpy(ui->chosen, ui->peers[i].key, FLEET_KEY_BYTES);
            ui->has_chosen = 1;
            fleet_app_cue(ui->app, FLEET_CUE_AIM);
            /* The player has chosen for themselves: an answer to an address
             * asked earlier does not take the choice from them. */
            ui->answer_taken = 1;
        }
    }
    fleet_screen_lobby_refresh(ui->app);
}

static void run(struct fleet_lobby_ui *ui, uint8_t kind)
{
    struct fleet_app *app = ui->app;
    struct fleet_session *s = session(ui);
    int64_t now = fleet_app_now(app);

    if (!s) {
        return;
    }
    if (kind != ACT_FORFEIT) {
        app->mp_forfeit_armed = 0;
    }
    switch (kind) {
    case ACT_INVITE:
        /* To the player chosen, by identity: the key kept when the row was
         * pressed, looked up again in the list as it stands now. A row's
         * place is never what an invitation follows - the list re-sorts as
         * devices are heard - and a player no longer listed is not invited. */
        if (ui->has_chosen) {
            int i;

            for (i = 0; i < ui->count; i++) {
                if (memcmp(ui->peers[i].key, ui->chosen, FLEET_KEY_BYTES) == 0) {
                    ui->refused = fleet_session_invite(s, ui->chosen, ui->peers[i].name, now) ==
                                  FLEET_SESSION_OTHER_MATCH;
                    break;
                }
            }
        }
        break;
    case ACT_CANCEL:
        fleet_session_cancel(s, now);
        break;
    case ACT_ACCEPT:
        ui->refused = fleet_session_accept(s, now) == FLEET_SESSION_OTHER_MATCH;
        break;
    case ACT_DECLINE:
        fleet_session_decline(s, now);
        break;
    case ACT_RESUME:
        fleet_app_mp_resume(app);
        return;
    case ACT_RETRY:
        /* The session is made anew: nothing of the old one is used after. */
        fleet_app_mp_retry(app);
        fleet_screen_lobby_refresh(app);
        return;
    case ACT_RESULT:
        fleet_app_show(app, FLEET_SCREEN_RESULT);
        return;
    case ACT_DISMISS:
        fleet_session_dismiss(s, now);
        break;
    case ACT_FORFEIT:
        /* Two presses, like the power actions: the first arms it. */
        if (!app->mp_forfeit_armed) {
            app->mp_forfeit_armed = 1;
        } else {
            app->mp_forfeit_armed = 0;
            fleet_session_forfeit(s, now);
        }
        break;
    default:
        break;
    }
    fleet_app_mp_changed(app);
    fleet_screen_lobby_refresh(app);
}

static void on_act(lv_event_t *e)
{
    struct fleet_lobby_ui *ui = lv_event_get_user_data(e);

    fleet_app_cue(ui->app, FLEET_CUE_KEY);
    run(ui, ui->act_kind);
}

static void on_deploy_mode(lv_event_t *e)
{
    struct fleet_lobby_ui *ui = lv_event_get_user_data(e);

    /* The player's own choice, made where the invitation is: with AUTO the
     * fleet is set out and committed as soon as both are in. */
    fleet_app_set_auto_deploy(ui->app, !ui->app->prefs.auto_deploy);
    fleet_app_cue(ui->app, FLEET_CUE_KEY);
    fleet_screen_lobby_refresh(ui->app);
}

static void on_transport(lv_event_t *e)
{
    struct fleet_lobby_ui *ui = lv_event_get_user_data(e);
    struct fleet_app *app = ui->app;

    /* The other way to play, while both are on offer: the session moves, and
     * the lobby opens again on it (fleet_app_multiplayer_on refuses when a
     * match or an invitation holds it where it is). */
    fleet_app_cue(app, FLEET_CUE_KEY);
    fleet_app_multiplayer_on(app, app->mp_transport == FLEET_MP_LAN ? FLEET_MP_MESH : FLEET_MP_LAN);
}

/* A row's contact mark: a blip, ringed when this is the player chosen. */
static void row_draw(lv_event_t *e)
{
    struct fleet_lobby_ui *ui = lv_event_get_user_data(e);
    lv_obj_t *row = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    int32_t cx;
    int32_t cy;
    int lit = 0;
    int i;

    if (!layer) {
        return;
    }
    for (i = 0; i < PEER_ROWS; i++) {
        if (ui->row[i] == row) {
            lit = i == ui->selected;
        }
    }
    lv_obj_get_coords(row, &a);
    cx = a.x1 + ROW_MARK_W / 2 - 2;
    cy = (a.y1 + a.y2) / 2;
    fleet_art_disc(layer, cx, cy, 4, pos_fleet_ink(lit ? POS_FLEET_SONAR : POS_FLEET_STEEL), LV_OPA_COVER);
    fleet_art_ring(layer, cx, cy, 9, lit ? 2 : 1,
                   pos_fleet_ink(lit ? POS_FLEET_SONAR : POS_FLEET_SEA_LINE), LV_OPA_COVER);
    if (lit) {
        fleet_art_ring(layer, cx, cy, 13, 1, pos_fleet_ink(POS_FLEET_SONAR), LV_OPA_50);
    }
}

/* The link, drawn: this device on the left, the other on the right, and
 * between them what is passing - nothing, an invitation going out or coming
 * in, or a match. The words above it say the same. */
static void linkbar_draw(lv_event_t *e)
{
    struct fleet_lobby_ui *ui = lv_event_get_user_data(e);
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_area_t ship;
    int32_t cy;
    int32_t x1;
    int32_t x2;
    int32_t len = 92;
    int32_t beam = 24;
    int32_t x;
    uint32_t t = ui->app->reduced_motion ? 0 : lv_tick_get() / 6;
    int show = ui->link_show;
    lv_color_t wire;

    if (!layer) {
        return;
    }
    lv_obj_get_coords(obj, &a);
    cy = (a.y1 + a.y2) / 2;
    ship.x1 = a.x1 + 2;
    ship.x2 = ship.x1 + len - 1;
    ship.y1 = cy - beam / 2;
    ship.y2 = ship.y1 + beam - 1;
    fleet_art_ship(layer, &ship, FLEET_SHIP_DESTROYER, 0,
                   show == LINK_SHOW_DOWN ? FLEET_ART_PLATE : FLEET_ART_GHOST, LV_OPA_COVER);
    x1 = ship.x2 + 12;
    ship.x2 = a.x2 - 2;
    ship.x1 = ship.x2 - len + 1;
    x2 = ship.x1 - 12;
    if (show >= LINK_SHOW_OUT) {
        fleet_art_ship(layer, &ship, FLEET_SHIP_DESTROYER, 0,
                       show == LINK_SHOW_JOINED ? FLEET_ART_GHOST : FLEET_ART_PLATE, LV_OPA_COVER);
    } else {
        fleet_art_ship(layer, &ship, FLEET_SHIP_DESTROYER, 0, FLEET_ART_PLATE, LV_OPA_30);
    }
    if (x2 - x1 < 24) {
        return;
    }
    switch (show) {
    case LINK_SHOW_JOINED:
        wire = pos_fleet_ink(POS_FLEET_SONAR);
        fleet_art_line(layer, x1, cy, x2, cy, 2, wire, LV_OPA_COVER);
        fleet_art_disc(layer, (x1 + x2) / 2, cy, 5, wire, LV_OPA_COVER);
        break;
    case LINK_SHOW_OUT:
    case LINK_SHOW_IN: {
        /* Pulses along the way, in the direction the invitation travels. */
        int32_t span = x2 - x1;
        int n;

        wire = pos_fleet_ink(POS_FLEET_BRASS);
        for (x = x1; x < x2; x += 10) {
            fleet_art_disc(layer, x, cy, 1, pos_fleet_ink(POS_FLEET_SEA_LINE), LV_OPA_COVER);
        }
        for (n = 0; n < 3; n++) {
            int32_t at = (int32_t)((t + (uint32_t)n * (uint32_t)span / 3u) % (uint32_t)span);

            x = show == LINK_SHOW_OUT ? x1 + at : x2 - at;
            fleet_art_disc(layer, x, cy, 4, wire, LV_OPA_COVER);
        }
        if (show == LINK_SHOW_IN) {
            fleet_art_ring(layer, (ship.x1 + ship.x2) / 2, cy, beam + 4 + (int32_t)(t % 12), 2, wire,
                           (lv_opa_t)(255 - (t % 12) * 18));
        }
        break;
    }
    case LINK_SHOW_OPEN:
        /* Listening: rings going out from this device. */
        wire = pos_fleet_ink(POS_FLEET_SONAR);
        for (x = x1; x < x2; x += 10) {
            fleet_art_disc(layer, x, cy, 1, pos_fleet_ink(POS_FLEET_SEA_LINE), LV_OPA_COVER);
        }
        fleet_art_ring(layer, a.x1 + 2 + len / 2, cy, beam + (int32_t)(t % 24), 1, wire,
                       (lv_opa_t)(220 - (t % 24) * 9));
        break;
    default: {
        /* Nothing to travel over: the way is broken, and marked as broken. */
        int32_t mx = (x1 + x2) / 2;

        wire = pos_fleet_ink(POS_FLEET_FIRE);
        fleet_art_line(layer, x1, cy, mx - 14, cy, 2, pos_fleet_ink(POS_FLEET_STEEL_LO), LV_OPA_COVER);
        fleet_art_line(layer, mx + 14, cy, x2, cy, 2, pos_fleet_ink(POS_FLEET_STEEL_LO), LV_OPA_COVER);
        fleet_art_line(layer, mx - 6, cy - 6, mx + 6, cy + 6, 2, wire, LV_OPA_COVER);
        fleet_art_line(layer, mx + 6, cy - 6, mx - 6, cy + 6, 2, wire, LV_OPA_COVER);
        break;
    }
    }
}

static void on_alt(lv_event_t *e)
{
    struct fleet_lobby_ui *ui = lv_event_get_user_data(e);

    run(ui, ui->alt_kind);
}

/* Hand the question to peerd, or keep it for when the link is up. */
static void ask_now(struct fleet_lobby_ui *ui, const char *address)
{
    struct fleet_link *link = ui->app->link;

    if (!on_lan(ui) || !link || !address) {
        return;
    }
    snprintf(ui->asked, sizeof(ui->asked), "%s", address);
    ui->pending[0] = '\0';
    ui->answer_taken = 0;
    if (link->ops->state(link->ctx) == FLEET_LINK_CONNECTING) {
        snprintf(ui->pending, sizeof(ui->pending), "%s", ui->asked);
        return;
    }
    (void)fleet_link_peer_probe(link, ui->asked);
}

static void ask_field(struct fleet_lobby_ui *ui)
{
    const char *text = ui->field ? lv_textarea_get_text(ui->field) : "";

    if (text[0]) {
        ask_now(ui, text);
    }
    if (pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_hide();
    }
    fleet_screen_lobby_refresh(ui->app);
}

static void on_ask(lv_event_t *e)
{
    ask_field(lv_event_get_user_data(e));
}

/* Enter from any source (DS 17.4). */
static void on_field_ready(lv_event_t *e)
{
    ask_field(lv_event_get_user_data(e));
}

static void on_field_clicked(lv_event_t *e)
{
    lv_indev_t *src = lv_indev_active();

    (void)e;
    /* A finger only: Enter reaches the focused field as a click too, after
     * it has asked and put the keyboard away, and must not bring it back. */
    if (src && lv_indev_get_type(src) == LV_INDEV_TYPE_POINTER) {
        pocketos_shell_keyboard_show(POCKETOS_KB_DONE, NULL, NULL);
    }
}

static void on_visible(lv_event_t *e)
{
    struct fleet_lobby_ui *ui = lv_event_get_user_data(e);
    struct fleet_link *link = ui->app->link;

    if (on_lan(ui)) {
        /* ADD BY ADDRESS: the row with the field comes and goes. */
        if (ui->ask_open) {
            close_ask(ui);
        } else {
            ui->ask_open = 1;
            ui->focus_pending = 1;
        }
        fleet_screen_lobby_refresh(ui->app);
        return;
    }
    if (link && link->ops->advertise(link->ctx) == 0) {
        snprintf(ui->visible_note, sizeof(ui->visible_note),
                 "Announced to devices in direct range.");
    } else {
        snprintf(ui->visible_note, sizeof(ui->visible_note),
                 "Could not announce: the mesh service is not available.");
    }
    fleet_screen_lobby_refresh(ui->app);
}

static void on_back(lv_event_t *e)
{
    struct fleet_app *app = lv_event_get_user_data(e);

    app->mp_forfeit_armed = 0;
    fleet_app_show(app, FLEET_SCREEN_HOME);
}

lv_obj_t *fleet_screen_lobby_create(struct fleet_app *app, lv_obj_t *parent)
{
    struct fleet_lobby_ui *ui = calloc(1, sizeof(*ui));
    lv_obj_t *screen;
    lv_obj_t *panel;
    int i;

    if (!ui) {
        return NULL;
    }
    ui->app = app;
    ui->selected = -1;
    app->lobby = ui;
    screen = fleet_app_screen_container(parent);
    ui->screen = screen;
    ui->cols = fleet_app_box(screen);
    ui->left = fleet_app_box(ui->cols);
    ui->right = fleet_app_box(ui->cols);
    ui->foot = fleet_app_box(screen);

    ui->players = fleet_list_panel(ui->left, "PLAYERS IN RANGE");
    for (i = 0; i < PEER_ROWS; i++) {
        ui->row[i] = fleet_row(ui->players, PEER_ROW_H, i < PEER_ROWS - 1);
        lv_obj_add_flag(ui->row[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(ui->row[i], on_row, LV_EVENT_CLICKED, ui);
        lv_obj_add_event_cb(ui->row[i], row_draw, LV_EVENT_DRAW_MAIN, ui);
        lv_obj_set_style_pad_left(ui->row[i], ROW_MARK_W, 0);
        ui->row_label[i] = fleet_label(ui->row[i], "", POS_STYLE_ROW_TITLE, POS_STYLE_FLEET_TEXT);
        lv_label_set_long_mode(ui->row_label[i], LV_LABEL_LONG_DOT);
        lv_obj_set_width(ui->row_label[i], LV_PCT(100));
    }
    ui->empty = fleet_label(ui->players, "", POS_STYLE_TEXT_SECONDARY, POS_STYLE_FLEET_TEXT_DIM);
    lv_label_set_long_mode(ui->empty, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(ui->empty, LV_PCT(100));
    /* A list panel has no padding of its own down the page - its rows run
     * edge to edge - so a line of text standing in for the rows brings its
     * own, or it sits on the caption. */
    lv_obj_set_style_pad_ver(ui->empty, 16, 0);
    ui->visible = fleet_button_secondary(ui->left, "MAKE VISIBLE", on_visible, ui);

    panel = fleet_panel(ui->right, "MATCH");
    ui->engage = panel;
    ui->link_line = fleet_label(panel, "", POS_STYLE_CAPTION, POS_STYLE_FLEET_TEXT_DIM);
    lv_label_set_long_mode(ui->link_line, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(ui->link_line, LV_PCT(100));
    ui->session_line = fleet_label(panel, "", POS_STYLE_TEXT_SECONDARY, POS_STYLE_FLEET_TEXT);
    lv_label_set_long_mode(ui->session_line, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(ui->session_line, LV_PCT(100));
    ui->linkbar = lv_obj_create(panel);
    lv_obj_remove_style_all(ui->linkbar);
    lv_obj_set_size(ui->linkbar, LV_PCT(100), LINKBAR_H);
    lv_obj_remove_flag(ui->linkbar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(ui->linkbar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui->linkbar, linkbar_draw, LV_EVENT_DRAW_MAIN, ui);
    ui->act = fleet_button_primary(ui->right, "INVITE", on_act, ui);
    ui->alt = fleet_button_secondary(ui->right, "DECLINE", on_alt, ui);
    ui->options = fleet_hbox(ui->right, 56, 12);
    fleet_app_allow_overflow(ui->options);
    ui->deploy_mode = fleet_button_paired(ui->options, "FLEET", on_deploy_mode, ui);
    ui->transport = fleet_button_paired(ui->options, "VIA", on_transport, ui);

    ui->back = fleet_button_secondary(ui->foot, "MENU", on_back, app);

    /* Last, though it stands in the left column: a field joining the focus
     * group is scrolled into view, which lays the frame out while this
     * screen is still being built. _relayout waits for the row to exist, so
     * what that pass could not do is done below (as the chat does). */
    {
        lv_obj_t *wrap;

        ui->ask_row = fleet_hbox(ui->left, LV_SIZE_CONTENT, ASK_GAP);
        fleet_app_allow_overflow(ui->ask_row);
        lv_obj_set_flex_align(ui->ask_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_START);
        ui->field = pocketui_text_field(ui->ask_row, "192.168.1.42", true);
        wrap = lv_obj_get_parent(ui->field);
        lv_obj_set_width(wrap, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(wrap, 1);
        lv_textarea_set_max_length(ui->field, ADDRESS_MAX);
        lv_textarea_set_accepted_chars(ui->field, "0123456789.");
        lv_obj_add_event_cb(ui->field, on_field_clicked, LV_EVENT_CLICKED, ui);
        lv_obj_add_event_cb(ui->field, on_field_ready, LV_EVENT_READY, ui);
        /* Out of the focus group until the row is on show (lobby_refresh). */
        ui->field_enabled = 1;
        set_field_enabled(ui, 0);
        ui->ask = pocketui_button(ui->ask_row, "ASK", on_ask, ui);
        lv_obj_set_size(ui->ask, ASK_W, POCKETUI_TOUCH_MIN);
        lv_obj_add_flag(ui->ask_row, LV_OBJ_FLAG_HIDDEN);
        ui->built = 1;
    }
    if (app->layouts > 0) {
        fleet_screen_lobby_relayout(app, app->shape == FLEET_SHAPE_WIDE);
    }
    return screen;
}

void fleet_screen_lobby_enter(struct fleet_app *app)
{
    struct fleet_lobby_ui *ui = app ? app->lobby : NULL;

    if (!ui) {
        return;
    }
    ui->has_chosen = 0;
    ui->selected = -1;
    ui->count = 0;
    ui->visible_note[0] = '\0';
    close_ask(ui);
    ui->refused = 0;
    ui->asked[0] = '\0';
    ui->pending[0] = '\0';
    ui->answer_taken = 0;
    ui->quiet_since = 0;
    if (ui->field) {
        lv_textarea_set_text(ui->field, "");
    }
}

void fleet_screen_lobby_tick(struct fleet_app *app)
{
    struct fleet_lobby_ui *ui = app ? app->lobby : NULL;

    /* Outside any LVGL event, so the focus sticks (as the chat does): keys
     * typed on the keyboard base go to the address once its row is open. */
    if (ui && ui->focus_pending) {
        ui->focus_pending = 0;
        if (ui->field_enabled) {
            pos_input_focus(ui->field);
        }
    }
    /* The link picture's pulses, ten times a second and only while the lobby
     * is the screen on show; still under reduced motion. */
    if (ui && ui->linkbar && !app->reduced_motion) {
        lv_obj_invalidate(ui->linkbar);
    }
}

void fleet_screen_lobby_leave(struct fleet_app *app)
{
    struct fleet_lobby_ui *ui = app ? app->lobby : NULL;

    if (!ui) {
        return;
    }
    /* A hidden field would take the physical keyboard's keys on the next
     * screen, and the touch keyboard is the shell's: neither outlives the
     * lobby being on show. */
    set_field_enabled(ui, 0);
    close_ask(ui);
    /* What was asked and what came of it belong to this visit: the next one
     * starts by listening again. A question still out is left to end. */
    ui->pending[0] = '\0';
    if (!ui->app->link ||
        fleet_link_peer_probe_state(ui->app->link) != FLEET_PEER_PROBE_PENDING) {
        ui->asked[0] = '\0';
    }
}

void fleet_screen_lobby_ask(struct fleet_app *app, const char *address)
{
    struct fleet_lobby_ui *ui = app ? app->lobby : NULL;

    if (!ui || !address) {
        return;
    }
    ask_now(ui, address);
    fleet_screen_lobby_refresh(app);
}

void fleet_screen_lobby_relayout(struct fleet_app *app, int wide)
{
    struct fleet_lobby_ui *ui = app ? app->lobby : NULL;
    lv_obj_t *col[2];
    int i;

    if (!ui || !ui->built) {
        return;         /* still being built */
    }
    /* Command's arrangement: panels across the page in columns that scroll
     * if they must, and the way back on a foot row that never does. */
    fleet_app_screen_flow(ui->screen, wide, 0);
    fleet_app_box_split(ui->cols, wide);
    fleet_app_box_column(ui->left, wide);
    fleet_app_box_column(ui->right, wide);
    fleet_app_box_split(ui->foot, wide);
    lv_obj_set_flex_grow(ui->foot, 0);
    lv_obj_set_height(ui->foot, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(ui->foot, wide ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_width(ui->back, wide ? LV_PCT(33) : LV_PCT(100));
    lv_obj_set_flex_grow(ui->cols, wide ? 1 : 0);
    lv_obj_set_height(ui->cols, wide ? LV_PCT(100) : LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(ui->cols, wide ? 0 : FLEET_CAPTION_RISE, 0);
    col[0] = ui->left;
    col[1] = ui->right;
    for (i = 0; i < 2; i++) {
        lv_obj_set_style_pad_top(col[i], wide ? FLEET_CAPTION_RISE : 0, 0);
        if (wide) {
            lv_obj_add_flag(col[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_scroll_dir(col[i], LV_DIR_VER);
            lv_obj_remove_flag(col[i], LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        } else {
            lv_obj_scroll_to_y(col[i], 0, LV_ANIM_OFF);
            lv_obj_remove_flag(col[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_flag(col[i], LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        }
    }
}

/* An address asked on the local network: the question waiting for the link
 * goes out once it is up, and the answer is acted on once. Before the rows
 * are matched to the choice, so whoever answered is lit in the same pass. */
static void lan_follow_ask(struct fleet_lobby_ui *ui)
{
    struct fleet_link *link = ui->app->link;
    uint8_t key[FLEET_KEY_BYTES];

    if (!link) {
        return;
    }
    if (ui->pending[0] && link->ops->state(link->ctx) != FLEET_LINK_CONNECTING) {
        ask_now(ui, ui->pending);
    }
    if (ui->asked[0] && !ui->pending[0] && !ui->answer_taken &&
        fleet_link_peer_probe_state(link) == FLEET_PEER_PROBE_ANSWERED &&
        fleet_link_peer_probe_key(link, key) == 0) {
        int i;

        /* Whoever answered is who the player was looking for: chosen, so
         * INVITE is the next press, and the field is done with. Only once
         * they are in the list - peerd lists them a moment after it says
         * they answered - or the choice would be dropped as nobody's. */
        for (i = 0; i < ui->count; i++) {
            if (memcmp(ui->peers[i].key, key, FLEET_KEY_BYTES) == 0) {
                ui->answer_taken = 1;
                memcpy(ui->chosen, key, FLEET_KEY_BYTES);
                ui->has_chosen = 1;
                close_ask(ui);
                lv_textarea_set_text(ui->field, "");
                break;
            }
        }
    }
}

/* The local network's half of the players panel: what stands under the
 * rows. */
static void refresh_lan(struct fleet_lobby_ui *ui, int64_t now)
{
    struct fleet_link *link = ui->app->link;
    enum fleet_link_state state = link ? link->ops->state(link->ctx) : FLEET_LINK_NO_SERVICE;
    enum fleet_link_peer_probe_state probe = FLEET_PEER_PROBE_NONE;
    struct fleet_link_peer_info info;
    uint8_t key[FLEET_KEY_BYTES];
    const char *answered = NULL;
    char text[200];
    int have_info = lan_info(ui, &info);
    int engaged = ui->app->mp && ui->app->mp->engaged;

    if (ui->asked[0] && link) {
        probe = ui->pending[0] ? FLEET_PEER_PROBE_PENDING : fleet_link_peer_probe_state(link);
    }
    if (probe == FLEET_PEER_PROBE_ANSWERED && fleet_link_peer_probe_key(link, key) == 0) {
        answered = link->ops->peer_name(link->ctx, key);
    }
    if (engaged && state == FLEET_LINK_UP && ui->count == 0) {
        if (!ui->quiet_since) {
            ui->quiet_since = now ? now : 1;
        }
    } else {
        ui->quiet_since = 0;
    }
    fleet_view_mp_lan_notice(engaged ? state : FLEET_LINK_CONNECTING, have_info ? &info : NULL,
                             ui->count, ui->quiet_since ? now - ui->quiet_since : 0, probe,
                             ui->asked, answered, text, sizeof(text));
    if (text[0]) {
        lv_label_set_text(ui->empty, text);
        lv_obj_remove_flag(ui->empty, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ui->empty, LV_OBJ_FLAG_HIDDEN);
    }
}

static void refresh_players(struct fleet_lobby_ui *ui, int can_choose)
{
    struct fleet_link *link = ui->app->link;
    int64_t now = fleet_app_now(ui->app);
    char text[96];
    int i;

    ui->count = 0;
    if (link && ui->app->mp && ui->app->mp->engaged) {
        ui->count = link->ops->peers(link->ctx, ui->peers, PEER_ROWS);
    }
    if (on_lan(ui)) {
        lan_follow_ask(ui);
    }
    /* Find the chosen player's row again; one no longer listed is unchosen,
     * so INVITE can only ever go to the player whose row is lit. */
    ui->selected = -1;
    for (i = 0; ui->has_chosen && i < ui->count; i++) {
        if (memcmp(ui->peers[i].key, ui->chosen, FLEET_KEY_BYTES) == 0) {
            ui->selected = i;
        }
    }
    if (ui->selected < 0) {
        ui->has_chosen = 0;
    }
    for (i = 0; i < PEER_ROWS; i++) {
        if (i >= ui->count) {
            lv_obj_add_flag(ui->row[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(ui->row[i], LV_OBJ_FLAG_HIDDEN);
        if (on_lan(ui)) {
            /* -1, a link that does not say: listed as any other. */
            fleet_view_mp_lan_row(&ui->peers[i], fleet_link_peer_proved(link, ui->peers[i].key),
                                  now, text, sizeof(text));
        } else {
            fleet_view_mp_peer_row(&ui->peers[i], now, text, sizeof(text));
        }
        lv_label_set_text(ui->row_label[i], text);
        fleet_tone(ui->row_label[i], i == ui->selected && can_choose ? POS_STYLE_FLEET_TEXT_SONAR
                                                                     : POS_STYLE_FLEET_TEXT);
        lv_obj_invalidate(ui->row[i]);
    }
    if (on_lan(ui)) {
        refresh_lan(ui, now);
        return;
    }
    if (ui->count == 0) {
        lv_label_set_text(ui->empty, ui->visible_note[0]
                                         ? ui->visible_note
                                         : "No players heard yet. Both devices need Fleet "
                                           "open; MAKE VISIBLE announces this one.");
        lv_obj_remove_flag(ui->empty, LV_OBJ_FLAG_HIDDEN);
    } else if (ui->visible_note[0]) {
        lv_label_set_text(ui->empty, ui->visible_note);
        lv_obj_remove_flag(ui->empty, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ui->empty, LV_OBJ_FLAG_HIDDEN);
    }
}

/* What differs between the transports outside the players panel: the link
 * line's words, and the button under the list with what it opens. */
static void refresh_transport(struct fleet_lobby_ui *ui)
{
    struct fleet_app *app = ui->app;
    struct fleet_link_peer_info info;
    char text[200];
    int have_info = lan_info(ui, &info);
    enum fleet_link_state state =
        app->link ? app->link->ops->state(app->link->ctx) : FLEET_LINK_NO_SERVICE;
    /* An address can be asked through a link that takes one, once the player
     * has engaged, while the service is there to ask. */
    int usable = have_info && app->mp && app->mp->engaged &&
                 (state == FLEET_LINK_UP || state == FLEET_LINK_CONNECTING);

    if (!on_lan(ui)) {
        set_button(ui->visible, "MAKE VISIBLE", 1);
        close_ask(ui);
    } else {
        if (!usable) {
            close_ask(ui);
        }
        set_button(ui->visible, ui->ask_open ? "CLOSE ADDRESS" : "ADD BY ADDRESS", usable);
        if (app->mp) {
            fleet_view_mp_lan_link(state, have_info ? &info : NULL, text, sizeof(text));
            lv_label_set_text(ui->link_line, text);
        }
    }
    if (ui->ask_row) {
        if (ui->ask_open) {
            lv_obj_remove_flag(ui->ask_row, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(ui->ask_row, LV_OBJ_FLAG_HIDDEN);
        }
        /* In the focus group only while it is on show (see _leave). */
        set_field_enabled(ui, ui->ask_open && app->current == FLEET_SCREEN_LOBBY);
    }
}

static void lobby_body(struct fleet_app *app, struct fleet_lobby_ui *ui);

/* The LoRa link's state in a player's words: the two that are the ordinary
 * case are said short, and the two that need the player to do something keep
 * the link layer's full sentence. */
static const char *radio_words(enum fleet_link_state state)
{
    switch (state) {
    case FLEET_LINK_UP:
        return "RADIO READY \xc2\xb7 LISTENING FOR PLAYERS";
    case FLEET_LINK_CONNECTING:
        return "CONNECTING TO THE RADIO\xe2\x80\xa6";
    default:
        return fleet_link_state_text(state);
    }
}

static void set_toggle(lv_obj_t *key, const char *text, int on, int shown)
{
    set_button(key, text, shown);
    lv_obj_remove_style(key, pos_style(POS_STYLE_FLEET_SELECTED), 0);
    if (on) {
        pos_style_add(key, POS_STYLE_FLEET_SELECTED, 0);
    }
}

/* The match panel's caption and picture, and the two choices under the
 * actions: read off the session and the link, like everything else here. */
static void lobby_options(struct fleet_app *app, struct fleet_lobby_ui *ui)
{
    struct fleet_session *s = app->mp;
    const struct fleet_match *m = s && s->ready ? &s->m : NULL;
    enum fleet_link_state state =
        app->link ? app->link->ops->state(app->link->ctx) : FLEET_LINK_NO_SERVICE;
    lv_obj_t *caption = lv_obj_get_child(ui->engage, 0);
    const char *title = "MATCH";
    int before = !m || m->phase <= FLEET_MP_ACCEPTING || m->phase == FLEET_MP_DONE;
    int choice = fleet_app_mp_choice(app);

    ui->link_show = LINK_SHOW_OPEN;
    fleet_tone(ui->session_line, POS_STYLE_FLEET_TEXT);
    if (!s || state == FLEET_LINK_NO_SERVICE || state == FLEET_LINK_RADIO_OFF) {
        ui->link_show = LINK_SHOW_DOWN;
    }
    if (m) {
        switch (m->phase) {
        case FLEET_MP_INVITING:
        case FLEET_MP_ACCEPTING:
            title = m->phase == FLEET_MP_INVITING ? "INVITATION SENT" : "JOINING";
            ui->link_show = m->phase == FLEET_MP_INVITING ? LINK_SHOW_OUT : LINK_SHOW_IN;
            break;
        case FLEET_MP_INVITED:
            title = "INCOMING INVITATION";
            ui->link_show = LINK_SHOW_IN;
            fleet_tone(ui->session_line, POS_STYLE_FLEET_TEXT_BRASS);
            break;
        case FLEET_MP_DONE:
            title = "MATCH OVER";
            break;
        case FLEET_MP_IDLE:
            break;
        default:
            title = "MATCH IN PROGRESS";
            if (ui->link_show != LINK_SHOW_DOWN) {
                ui->link_show = LINK_SHOW_JOINED;
            }
            break;
        }
    }
    if (caption && strcmp(lv_label_get_text(caption), title) != 0) {
        lv_label_set_text(caption, title);
    }
    lv_obj_invalidate(ui->linkbar);

    /* Who sets out the fleet: offered until the match has begun, and said in
     * full so the key reads as the state it is in. */
    set_toggle(ui->deploy_mode, app->prefs.auto_deploy ? "FLEET \xc2\xb7 AUTO" : "FLEET \xc2\xb7 MANUAL",
               app->prefs.auto_deploy, s && before);
    /* Which way it travels: only where there is a choice to make now. */
    set_toggle(ui->transport, on_lan(ui) ? "USE LORA" : "USE LOCAL NETWORK", 0, choice);
    if ((s && before) || choice) {
        lv_obj_remove_flag(ui->options, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ui->options, LV_OBJ_FLAG_HIDDEN);
    }
}

static void lobby_refresh(struct fleet_app *app)
{
    struct fleet_lobby_ui *ui = app ? app->lobby : NULL;

    if (!ui) {
        return;
    }
    lobby_body(app, ui);
    refresh_transport(ui);
    lobby_options(app, ui);
}

static void lobby_body(struct fleet_app *app, struct fleet_lobby_ui *ui)
{
    struct fleet_session *s;
    const struct fleet_match *m;
    char peer[40];
    char text[260];
    int idle;

    s = app->mp;
    if (!s) {
        lv_label_set_text(ui->link_line, "Multiplayer is not available on this device.");
        lv_label_set_text(ui->session_line, "");
        set_button(ui->act, NULL, 0);
        set_button(ui->alt, NULL, 0);
        refresh_players(ui, 0);
        return;
    }
    lv_label_set_text(ui->link_line, radio_words(app->link->ops->state(app->link->ctx)));
    if (!s->ready) {
        enum fleet_link_state state = app->link->ops->state(app->link->ctx);

        lv_label_set_text(ui->session_line, "");
        ui->act_kind = ACT_NONE;
        ui->alt_kind = ACT_NONE;
        set_button(ui->act, NULL, 0);
        set_button(ui->alt, NULL, 0);
        /* A match in hand whose service does not answer (a device with both
         * transports; LoRa alone is as it was): the match is kept, nothing
         * else can be begun, and the player is told so and given a way to
         * look again now. */
        if (app->mp_lan_offered && app->mp_saved && !app->mp_stale[app->mp_transport] &&
            s->engaged && (state == FLEET_LINK_NO_SERVICE || state == FLEET_LINK_RADIO_OFF)) {
            fleet_view_mp_recovery(app->mp_saved_peer, on_lan(ui), text, sizeof(text));
            lv_label_set_text(ui->session_line, text);
            ui->act_kind = ACT_RETRY;
            set_button(ui->act, "TRY AGAIN", 1);
            fleet_button_set_enabled(ui->act, 1);
        }
        refresh_players(ui, 0);
        return;
    }
    m = &s->m;
    fleet_app_peer(app, peer, sizeof(peer));
    idle = m->phase == FLEET_MP_IDLE;
    refresh_players(ui, idle || m->phase == FLEET_MP_DONE);
    fleet_view_mp_lobby(m, idle && m->notice == FLEET_NOTICE_NONE ? NULL : peer, text, sizeof(text));
    if (m->phase == FLEET_MP_DONE) {
        snprintf(text, sizeof(text), "The engagement with %s is over: %s.", peer,
                 fleet_view_mp_outcome(m));
    }
    if (ui->refused && m->phase <= FLEET_MP_INVITED) {
        size_t len = strlen(text);

        snprintf(text + len, sizeof(text) - len, "%sAn engagement is already under way on %s. "
                                                 "Finish it or forfeit it first.",
                 len ? " " : "", on_lan(ui) ? "LoRa" : "the local network");
    } else {
        ui->refused = 0;
    }
    if (s->save_failed) {
        size_t len = strlen(text);

        snprintf(text + len, sizeof(text) - len, " Storage is unavailable: this match "
                                                 "cannot be resumed if Fleet closes.");
    }
    lv_label_set_text(ui->session_line, text);

    ui->act_kind = ACT_NONE;
    ui->alt_kind = ACT_NONE;
    switch (m->phase) {
    case FLEET_MP_IDLE:
        ui->act_kind = ACT_INVITE;
        break;
    case FLEET_MP_INVITING:
        ui->act_kind = ACT_CANCEL;
        break;
    case FLEET_MP_INVITED:
        ui->act_kind = ACT_ACCEPT;
        ui->alt_kind = ACT_DECLINE;
        break;
    case FLEET_MP_ACCEPTING:
        break;
    case FLEET_MP_DONE:
        ui->act_kind = ACT_RESULT;
        ui->alt_kind = ACT_DISMISS;
        break;
    default:
        ui->act_kind = ACT_RESUME;
        ui->alt_kind = m->phase <= FLEET_MP_BATTLE ? ACT_FORFEIT : ACT_NONE;
        break;
    }
    {
        static const char *const names[] = {
            "", "INVITE", "CANCEL", "ACCEPT", "DECLINE", "RESUME", "FORFEIT", "RESULT", "CLOSE",
            "TRY AGAIN",
        };

        set_button(ui->act, names[ui->act_kind], ui->act_kind != ACT_NONE);
        set_button(ui->alt, ui->alt_kind == ACT_FORFEIT && app->mp_forfeit_armed
                                ? "CONFIRM FORFEIT" : names[ui->alt_kind],
                   ui->alt_kind != ACT_NONE);
        fleet_button_set_enabled(ui->act, ui->act_kind != ACT_INVITE ||
                                              (ui->selected >= 0 && ui->selected < ui->count));
    }
}

/* Every refresh ends with the type held at Small (fleet_app_hold_type): a
 * refresh may put back a role that carries a font. */
void fleet_screen_lobby_refresh(struct fleet_app *app)
{
    lobby_refresh(app);
    fleet_app_hold_type(app);
}
