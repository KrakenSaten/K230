/*
 * PocketFleet application state shared by the screen modules.
 *
 * The app owns one struct fleet_game and one container per screen; only one
 * container is visible at a time. The engine below apps/fleet/engine knows
 * nothing about LVGL, and the screens never reach into the engine's rules:
 * they call the referee and read the state.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETFLEET_APP_H
#define POCKETFLEET_APP_H

#include "engine/fleet_rules.h"
#include "engine/fleet_store.h"
#include "ui/fleet_sound.h"

#include "lvgl.h"
#include "pocketui.h"
#include "pos_display.h"

enum fleet_screen {
    FLEET_SCREEN_COMMAND = 0,
    FLEET_SCREEN_DEPLOY,
    FLEET_SCREEN_BATTLE,
    FLEET_SCREEN_RESULT,
    /* Multiplayer: choosing an opponent, invitations, the match in hand
     * (docs/apps/FLEET_MULTIPLAYER.md). Last, so the four screens above keep
     * their places. */
    FLEET_SCREEN_LOBBY,
    /* Multiplayer: the chat with the opponent, from Battle or Result. */
    FLEET_SCREEN_CHAT,
    /* Fleet 2.0: the start screen - QUICK PLAY, MULTIPLAYER, RESUME, CUSTOM
     * GAME and the settings (DS §63.1). Last again, so every screen before it
     * keeps its place; it is the one the app opens on. Command is what
     * CUSTOM GAME leads to. */
    FLEET_SCREEN_HOME,
    FLEET_SCREEN_COUNT
};

/* Whom Deploy, Battle and Result are about: the AI (fleet_game), or another
 * device (the multiplayer session). */
enum fleet_mode {
    FLEET_MODE_SOLO = 0,
    FLEET_MODE_MULTI
};

struct fleet_command_ui;
struct fleet_deploy_ui;
struct fleet_battle_ui;
struct fleet_result_ui;
struct fleet_lobby_ui;
struct fleet_chat_ui;
struct fleet_home_ui;
struct fleet_session;
struct fleet_link;

/* The shape every screen lays out in, chosen from the body alone (DS §28.1).
 * TALL is the portrait stack; WIDE puts the board beside what is said about
 * it. Nothing here names an orientation: the app is given a box and reads it. */
enum fleet_shape {
    FLEET_SHAPE_TALL = 0,
    FLEET_SHAPE_WIDE
};

/* The target and deployment boards in the tall shape: ten 48 px cells, the
 * approved deviation D1 (docs/apps/POCKETFLEET.md). */
#define FLEET_CELL_TALL 48
/* The finest board the wide shape will draw. Below this the wide shape is
 * refused and the tall stack is kept whole and scrolled, rather than a board
 * nobody can aim at. */
#define FLEET_CELL_MIN 32
/* The narrowest useful column beside the board: a 64 px button, a value and a
 * wrapped line of text. Two of them and the board are what the wide shape
 * needs across. */
#define FLEET_COL_MIN 280
/* The widest a cell across the wide board is drawn: 51 px, the §28 cell of 34
 * down made half as wide again, which is what the two columns beside the board
 * were measured against (DS §28.6). A taller body - the fullscreen one, with
 * no status bar - grows the cells down the board, not across it, so the
 * readout column, its four nudges and the log line keep the width they were
 * validated at. */
#define FLEET_CELL_ACROSS_MAX 51

/* What a multiplayer match travels over. One session exists at a time, on
 * one of them (docs/decisions/ADR-018). */
enum fleet_mp_transport {
    FLEET_MP_MESH = 0,                        /* LoRa, through meshcored */
    FLEET_MP_LAN,                             /* the local network, through peerd */
    FLEET_MP_TRANSPORTS
};

struct fleet_app {
    struct fleet_game game;
    uint8_t difficulty;                       /* the Command screen selection */
    lv_obj_t *body;                           /* the root the shell handed us */
    lv_obj_t *status_line;                    /* immersive: the status the header carried, else NULL */
    /* Exactly the body's content box, and the only thing measured: every
     * screen's shape is chosen from this one rectangle, never from the size
     * of what a layout itself put in it. */
    lv_obj_t *frame;
    /* What the shape in force was chosen from: the box, and how far the
     * panel's unsafe area reaches into it. Both, because a panel with
     * different corners gives the same box a different amount of room.
     * PocketUI owns the comparison, and every responsive app makes it the
     * same way (pocketui_layout_begin). */
    struct pocketui_layout_guard layout_guard;
    /* How many times the layout has actually been worked out. A pass that
     * finds nothing changed does not count, which is what makes "only on a
     * change" something a test can hold the app to. */
    uint32_t layouts;
    uint8_t shape;                            /* enum fleet_shape */
    int cell;                                 /* board cell height in force */
    int cell_across;                          /* and its width, which may be more */
    lv_obj_t *screen[FLEET_SCREEN_COUNT];     /* NULL until that screen exists */
    uint8_t current;
    /* Persistence is best effort. It is switched off for the session after
     * the first failure, and the game carries on without it. */
    uint8_t storage_ok;
    uint8_t resumable;                        /* a stored match is waiting */
    /* DS §12: with reduced motion every animated row becomes an instant
     * state change. Read once at start from the settings store. */
    uint8_t reduced_motion;
    struct fleet_command_ui *command;
    struct fleet_deploy_ui *deploy;
    struct fleet_battle_ui *battle;
    struct fleet_result_ui *result;
    struct fleet_lobby_ui *lobby;
    struct fleet_chat_ui *chat;
    struct fleet_home_ui *home;

    /* ---- Fleet 2.0 --------------------------------------------------------- */
    /* What the player keeps: sound, and whether a multiplayer fleet is set
     * out for them (fleet_store.h). QUICK PLAY reads neither of a match's
     * terms from here: those are fixed. */
    struct fleet_prefs prefs;
    struct fleet_sound sound;
    lv_timer_t *tick;                         /* sound's poll, and nothing else */
    /* The match in play was begun by QUICK PLAY (or resumed as one cannot be
     * told): PLAY AGAIN then starts another the same way. */
    uint8_t quick;
    /* A new single-player match was asked for over one that is not finished:
     * the next press of the same key replaces it. Any other key disarms. */
    uint8_t replace_armed;
    uint32_t mp_invite_sid;                   /* the invitation already announced */
    uint8_t mp_my_turn;                       /* as last announced */
    uint8_t mp_over_cued;                     /* the match's end has been sounded */
    lv_timer_t *mp_finish;                    /* the Result, after the last shot lands */

    /* ---- multiplayer (fleet_mp.c) ---------------------------------------- */
    uint8_t mode;                             /* enum fleet_mode */
    struct fleet_link *link;                  /* NULL when there is none */
    struct fleet_session *mp;                 /* NULL when there is no link */
    uint8_t mp_transport;                     /* enum fleet_mp_transport: link and mp's */
    uint8_t mp_lan_offered;                   /* this device can play over the network */
    uint8_t mp_other_in_hand;                 /* the other transport's save holds a match */
    char mp_other_peer[32];                   /* and whom it is with */
    /* A transport whose save turned out, once its link said who this device
     * is, to be another identity's: it can never be resumed, so on a device
     * with two transports it does not count as a match in hand. Remembered
     * beside the save (fleet_store_match_stale); the save is left as it is. */
    uint8_t mp_stale[FLEET_MP_TRANSPORTS];
    lv_timer_t *mp_timer;
    unsigned mp_revision;                     /* what the screens last showed */
    uint8_t mp_phase;                         /* the phase they were steered by */
    uint8_t mp_saved;                         /* a saved match is waiting to resume */
    char mp_saved_peer[32];
    uint8_t mp_forfeit_armed;                 /* FORFEIT pressed once */
    int64_t mp_clock_offset;                  /* development aid: time skipped ahead */
    struct fleet_board mp_fleet;              /* the fleet being placed for a match */
};

/* Show a screen and refresh it. A screen that has not been built yet is
 * ignored, so the phases can land one screen at a time. */
void fleet_app_show(struct fleet_app *app, enum fleet_screen screen);
/* Start a fresh match at the selected difficulty and go to deployment. Any
 * stored match is superseded and removed. */
void fleet_app_new_match(struct fleet_app *app);
/* Continue the match that was loaded at start, on the screen it left off. */
void fleet_app_resume(struct fleet_app *app);
/* Store the match after a resolved turn. Never fails loudly: the first
 * failure switches persistence off for the session and is logged. */
void fleet_app_autosave(struct fleet_app *app);
/* Container for a screen: full width, vertical flow, Design System gap. */
lv_obj_t *fleet_app_screen_container(lv_obj_t *parent);
/* A transparent box that holds part of a screen, so the same objects can be
 * stacked in the tall shape and set side by side in the wide one. It draws
 * nothing and does not clip, so a panel caption straddling its top border is
 * still drawn; only a scroller and the frame ever clip. */
lv_obj_t *fleet_app_box(lv_obj_t *parent);
/* A splitter: its children stack down the page in the tall shape and stand
 * side by side in the wide one. */
void fleet_app_box_split(lv_obj_t *box, int wide);
/* One column of a splitter: always down the page, full width and as high as
 * its content in the tall shape, an equal share of the row and the full
 * height in the wide one. A caller wanting a column sized to what it holds
 * rather than to its share says so afterwards, as Battle does. */
void fleet_app_box_column(lv_obj_t *box, int wide);
/* The same for a screen container. across says whether the wide shape turns
 * the screen itself across the page - which the two screens built round a
 * board do, while the two built round panels keep their column and turn a box
 * inside it instead. In the tall shape both are the stack they always were,
 * children centred across it; in the wide shape the screen fills the body. */
void fleet_app_screen_flow(lv_obj_t *screen, int wide, int across);

/* The cell height the wide shape would draw a labelled board at in a body this
 * high; the width it would draw it at, given that height, in a body this wide;
 * and whether the wide shape fits at all. Pure arithmetic, so the rule is
 * three functions and the tests can ask them directly. */
int fleet_cell_for_height(int32_t h);
int fleet_cell_across(int32_t w, int cell_down);
int fleet_shape_is_wide(int32_t w, int32_t h, int *cell_w_out, int *cell_h_out);

/* Screen modules. Each builds its objects once and then only moves and
 * resizes them: _relayout is called when the body's box changes and never
 * creates or deletes anything. */
lv_obj_t *fleet_screen_command_create(struct fleet_app *app, lv_obj_t *parent);
void fleet_screen_command_refresh(struct fleet_app *app);
void fleet_screen_command_relayout(struct fleet_app *app, int wide);
lv_obj_t *fleet_screen_deploy_create(struct fleet_app *app, lv_obj_t *parent);
void fleet_screen_deploy_refresh(struct fleet_app *app);
void fleet_screen_deploy_relayout(struct fleet_app *app, int wide, int cell_w, int cell_h);
/* Reset the deployment screen for a freshly created match. */
void fleet_screen_deploy_enter(struct fleet_app *app);
lv_obj_t *fleet_screen_battle_create(struct fleet_app *app, lv_obj_t *parent);
void fleet_screen_battle_refresh(struct fleet_app *app);
/* Rebind the grids and clear the crosshair for a freshly started match. */
void fleet_screen_battle_enter(struct fleet_app *app);
/* Move the crosshair. It never fires: only the FIRE button does. */
void fleet_screen_battle_aim(struct fleet_app *app, int row, int col);
/* Move the crosshair one square, clamped at the edges of the board. With no
 * crosshair set it starts at the middle. This is the path that does not ask
 * the player to hit anything small: the buttons that call it are a finger's
 * size, whatever the board's cells are. */
void fleet_screen_battle_nudge(struct fleet_app *app, int drow, int dcol);
/* Stop the grids animating and settle any turn still being paced out, so the
 * match is never left half played. */
void fleet_screen_battle_leave(struct fleet_app *app);
/* Back from the chat to the match in progress: the grids animate again, and
 * the crosshair and the log line are as they were left. */
void fleet_screen_battle_resume(struct fleet_app *app);
/* Commit the aimed shot, exactly as the FIRE button does. */
void fleet_screen_battle_fire(struct fleet_app *app);
void fleet_screen_battle_relayout(struct fleet_app *app, int wide, int cell_w, int cell_h);
lv_obj_t *fleet_screen_result_create(struct fleet_app *app, lv_obj_t *parent);
void fleet_screen_result_refresh(struct fleet_app *app);
void fleet_screen_result_relayout(struct fleet_app *app, int wide);
lv_obj_t *fleet_screen_lobby_create(struct fleet_app *app, lv_obj_t *parent);
void fleet_screen_lobby_refresh(struct fleet_app *app);
void fleet_screen_lobby_relayout(struct fleet_app *app, int wide);
/* The lobby is being opened for another transport: nobody is chosen and
 * nothing has been asked. And left: its address field gives up the keys. */
void fleet_screen_lobby_enter(struct fleet_app *app);
void fleet_screen_lobby_leave(struct fleet_app *app);
/* Once per tick of the multiplayer timer while the lobby is shown: what
 * must not be done from inside an LVGL event (focus). */
void fleet_screen_lobby_tick(struct fleet_app *app);
/* Ask the device at an address who it is, as ASK does (the local network
 * only). Kept until the link is up when it is still connecting. */
void fleet_screen_lobby_ask(struct fleet_app *app, const char *address);
lv_obj_t *fleet_screen_chat_create(struct fleet_app *app, lv_obj_t *parent);
/* The chat's history list: the one part of Fleet whose text follows the text
 * size (fleet_app_hold_type). */
lv_obj_t *fleet_screen_chat_lines(struct fleet_app *app);
void fleet_screen_chat_refresh(struct fleet_app *app);
void fleet_screen_chat_relayout(struct fleet_app *app, int wide);
/* The chat is being opened: the caret goes to the field and the list to its
 * newest line, once the event that opened it is over. */
void fleet_screen_chat_enter(struct fleet_app *app);
/* The chat is being left: the touch keyboard goes with it. */
void fleet_screen_chat_leave(struct fleet_app *app);
/* Once per tick of the multiplayer timer while chat is shown: what must not
 * be done from inside an LVGL event (focus, scrolling to the newest line). */
void fleet_screen_chat_tick(struct fleet_app *app);

/* ---- multiplayer (fleet_mp.c) ------------------------------------------------ */

/* Make multiplayer available: pick the link and read any saved match. Opens
 * no connection and sends nothing. */
void fleet_mp_create(struct fleet_app *app);
void fleet_mp_destroy(struct fleet_app *app);
/* Open the lobby. This is the player choosing multiplayer: from here the
 * session is engaged and packets move. */
void fleet_app_multiplayer(struct fleet_app *app);
/* The same, on a transport the player chose. The session moves to it only
 * when a choice is on offer (fleet_app_mp_choice); otherwise the lobby opens
 * on the transport the session already has. */
void fleet_app_multiplayer_on(struct fleet_app *app, enum fleet_mp_transport transport);
/* Whether LoRa and the local network are both on offer now: the device can
 * do both, no match is in hand on either, and no invitation is open. */
int fleet_app_mp_choice(const struct fleet_app *app);
/* Whether a saved match is waiting to be resumed, as Command says it. */
int fleet_app_mp_waiting(const struct fleet_app *app);
/* Whether that match is on the transport the session is not on: this one's
 * save proved to be another identity's, and the other holds a match. RESUME
 * MATCH then takes the session there. */
int fleet_app_mp_elsewhere(const struct fleet_app *app);
/* Let a transparent box's children draw a little outside it (a caption, a
 * button's outer band): it paints nothing itself and has nothing to clip. */
void fleet_app_allow_overflow(lv_obj_t *box);
/* Look for the session's service again, now: its link is opened anew and
 * its save read again. For a match in hand whose service does not answer. */
void fleet_app_mp_retry(struct fleet_app *app);
/* Continue the match in hand on the screen its phase belongs to. */
void fleet_app_mp_resume(struct fleet_app *app);
/* Open the chat with the opponent, and leave it for the screen the match's
 * phase belongs to now (which is not always the one it was opened from: the
 * match may have ended meanwhile). */
void fleet_app_chat(struct fleet_app *app);
void fleet_app_chat_back(struct fleet_app *app);
/* The status the header shows, in words (fleet_view_mp_status). */
int fleet_app_mp_status(struct fleet_app *app, char *buf, size_t n);
/* After anything that may have changed the match: steer and refresh. */
void fleet_app_mp_changed(struct fleet_app *app);
/* The status hint, and the frame's own line where there is no header. */
void fleet_app_set_status(struct fleet_app *app, const char *text);
/* CLOCK_MONOTONIC in ms, as the session sees it. */
int64_t fleet_app_now(struct fleet_app *app);
/* Fresh bytes from the OS, for what an opponent must not be able to predict.
 * Returns 0, or -1 when there were none to be had. */
int fleet_app_entropy(void *buf, size_t n);
/* The opponent's name as the screens write it. */
const char *fleet_app_peer(struct fleet_app *app, char *buf, size_t n);
/* Development aid: with POCKETFLEET_MP_FAKE set, drive a match against the
 * virtual opponent into the named state on a skipped clock, for screenshots
 * (POCKETFLEET_SCREEN=lobby|mp_invited|mp_deploy|mp_battle|mp_waiting|mp_lost|
 * mp_result|mp_chat). lan_lobby opens the lobby on the local network,
 * lan_ask does and asks the address in POCKETFLEET_LAN_ASK, and lan_silent
 * shows it after six seconds with nobody heard. Returns 1 when it
 * recognised the name. */
int fleet_mp_debug(struct fleet_app *app, const char *want);
/* The board Deploy works on: the AI match's, or the one for a multiplayer
 * match. */
struct fleet_board *fleet_app_deploy_board(struct fleet_app *app);

/* Fleet keeps the type Small draws at every text size (DS §46.4): its
 * screens are laid out to fit one screen - the board, its panels and the
 * controls that play it - and larger text pushed MULTIPLAYER below the fold.
 * Everything in the app is held at Small but the chat's history, a list
 * that scrolls by nature, which follows the size. The shell's header, with
 * the turn and the opponent's state in it, is the shell's and follows the
 * size too. Called when the app is built, on every screen change and after
 * every refresh; at Small it changes nothing. */
void fleet_app_hold_type(struct fleet_app *app);

/* ---- Fleet 2.0 (docs/apps/POCKETFLEET.md, "Fleet 2.0") ----------------------- */

lv_obj_t *fleet_screen_home_create(struct fleet_app *app, lv_obj_t *parent);
void fleet_screen_home_refresh(struct fleet_app *app);
void fleet_screen_home_relayout(struct fleet_app *app, int wide);
/* The start screen's picture moves only while it is the screen on show. */
void fleet_screen_home_enter(struct fleet_app *app);
void fleet_screen_home_leave(struct fleet_app *app);

/* The start screen. */
void fleet_app_home(struct fleet_app *app);
/* One action to a playable battle: Classic rules, Officer, the fleet set out
 * at random, straight to the board. Depends on no earlier setting. With an
 * unfinished single-player match in hand it does not start: it arms, and
 * returns 0; the second call replaces that match. Returns 1 when the battle
 * was started. */
int fleet_app_quick_play(struct fleet_app *app);
/* Whether an unfinished single-player match would be lost by starting
 * another: one stored and offered, or one in play now. */
int fleet_app_solo_in_hand(const struct fleet_app *app);
/* The same guard for CUSTOM GAME's DEPLOY FLEET: 1 when it went on to
 * deployment, 0 when it armed instead. */
int fleet_app_custom_match(struct fleet_app *app);
/* After a finished single-player match: another, begun the way that one was. */
void fleet_app_play_again(struct fleet_app *app);
/* One level back, as the header's slab and the Back action ask it: 1 when
 * the app went back, 0 on the start screen. */
int fleet_app_back(struct fleet_app *app);

/* Sound (ui/fleet_sound.h). A cue is asked for and forgotten: whether it was
 * heard is not the game's business. */
void fleet_app_cue(struct fleet_app *app, enum fleet_cue cue);
void fleet_app_cue_after(struct fleet_app *app, enum fleet_cue cue, unsigned delay_ms);
/* The cue for a shot's result, timed to the picture's impact. */
void fleet_app_cue_shot(struct fleet_app *app, enum fleet_shot_result result);
/* The two preferences, set and stored. */
void fleet_app_set_sound(struct fleet_app *app, int on);
void fleet_app_set_auto_deploy(struct fleet_app *app, int on);

/* Deploy's RANDOM, as a call: every ship set out afresh from the screen's own
 * stream (the match seed's in single player, the OS's in multiplayer). */
void fleet_screen_deploy_auto(struct fleet_app *app);
/* Multiplayer, the match has reached deployment. With automatic deployment
 * chosen the fleet is set out from fresh OS entropy and committed through the
 * session exactly as CONFIRM does, and the board is shown; otherwise, or if
 * the commit is refused, the Deploy screen is. */
void fleet_app_mp_deploy(struct fleet_app *app);
/* Invite the opponent of the finished match again: the ordinary invitation,
 * to the same identity. Returns 0 when it went out. */
int fleet_app_mp_rematch(struct fleet_app *app);

#endif
