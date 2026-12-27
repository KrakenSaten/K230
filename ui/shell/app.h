/*
 * PocketOS application API (in-process variant, ADR-002).
 * An app gets a content root below the shell's app header, is created when opened,
 * ticked every second while visible, and destroyed when the user leaves.
 * Apps never touch hardware; they talk to services over pocketipc.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETOS_APP_H
#define POCKETOS_APP_H

#include "chrome.h"
#include "lvgl.h"
#include "pos_theme.h"

#include <stdbool.h>
#include <stdint.h>

#define POCKETOS_APP_API_VERSION 0

/* The JSON of pocketipc (cJSON.h), named here so that an app which serves no
 * method needs no header of it. */
struct cJSON;

/* The orientations an app runs in (DS §21, `orientation` below). */
enum pocketos_app_orientation {
    POCKETOS_APP_ORIENTATION_ANY = 0,  /* whatever the mode and the keyboard give */
    POCKETOS_APP_ORIENTATION_PORTRAIT, /* portrait only */
};

struct pocketos_app {
    const char *id;       /* stable identifier, e.g. "radio" */
    const char *name;     /* launcher label */
    const char *icon;     /* LV_SYMBOL_* or short text; see icon_mask */
    /* Build the UI under root. Return a private pointer or NULL. */
    void *(*create)(lv_obj_t *root);
    /* Called once per second while the app is visible. May be NULL. */
    void (*tick)(void *priv);
    /* Release resources; LVGL objects under root are deleted by the shell. */
    void (*destroy)(void *priv);
    /* The app's launcher icon: an LVGL A8 alpha mask with no colour of its
     * own, e.g. one of ui/pocketui/pos_app_icons.c, which the launcher draws
     * in accent_primary (DS §20). May be NULL: the launcher then draws `icon`
     * as text, as it always did. Appended, so an app that does not set it is
     * unchanged and the API version stays. */
    const lv_image_dsc_t *icon_mask;
    /* The status chrome the app's screen carries (DS §30, §36, chrome.h):
     * DEFAULT (the status cluster in the top-right corner) or NONE (a
     * fullscreen app: no status drawn). A declaration, not a command: the
     * shell resolves it before create() runs, and the app is created in the
     * body that results. It never learns where the cluster is and never
     * touches it; the shell's app header keeps clear of it. Appended and
     * zero, so an app that says nothing is DEFAULT and the API version
     * stays. */
    enum pocketos_chrome chrome;
    /* How the app is navigated, by orientation (chrome.h, DS §68). The way
     * back is the shell's in every mode but one, and always the screen's
     * top-left corner.
     *   DEFAULT: the shell's 72 px header row above the body - the back
     *   corner, the app's name (pocketos_shell_set_title), the hint - in
     *   both orientations. For an app whose header says something: a page
     *   title, a state.
     *   INTEGRATED_LANDSCAPE: in landscape the header row carries the back
     *   corner and the app's own toolbar or tabs, which the app builds in
     *   pocketui_nav()->slot instead of in a row of its body; no title, no
     *   hint. For an app that has such a row.
     *   IMMERSIVE_LANDSCAPE, IMMERSIVE: no header row and no body padding:
     *   the body is the display, and the back corner floats over its
     *   top-left (pocketui_nav()->corner_w, corner_h: the app keeps what
     *   must be seen or touched out of that box, and pads its own frame
     *   with pocketui_immersive_insets). For content that is the screen: a
     *   game, a scope, a face, a player. No hint: the app shows its own
     *   state.
     *   NONE_LANDSCAPE: in landscape the shell builds no header and the app
     *   draws its own top row, with its own way back (DS §37.2 - RIFT's
     *   section strip, which carries a back slab there). Kept for the apps
     *   that have one; a new app uses INTEGRATED_LANDSCAPE.
     * Portrait keeps the shell's header in every mode but IMMERSIVE. A
     * declaration, like `chrome`: resolved before create() runs. Appended
     * and zero, so an app that says nothing is DEFAULT and the API version
     * stays. */
    enum pocketos_header header;
    /* One level back inside the app, for the Back action (hw_actions.h,
     * shell.action back; no physical key carries it yet): close the sub-page, panel or editor the app itself
     * offers a way out of on screen, exactly as that on-screen control
     * does. Returns 1 when it went back, 0 when the app is at its own top
     * level - the shell then does what the header's back slab does and goes
     * home (or, for an app that is a page of another - System of Settings,
     * DS §47 - back to that app). May be NULL: Back is then the back slab. Never called from
     * inside an LVGL event. Appended and zero, so the API version stays. */
    int (*back)(void *priv);
    /* The shell is about to exit or re-execute itself (a rotation, a stop):
     * end whatever the app keeps running while it is not open. Called once,
     * after the open app was closed, on the LVGL thread. For the one app
     * whose work outlives its screen - the Terminal's session (TERMINAL.md)
     * - so that it ends cleanly instead of being cut off by the exec. May be
     * NULL. Appended and zero, so the API version stays. */
    void (*shutdown)(void);
    /* The header's back slab goes one level back inside the app first, as
     * the Back action does (`back` above): for an app whose own pages are
     * reached from a list of its own - Settings' categories, System's
     * Diagnostics (DS §52) - so the slab a person sees above a page leads
     * to the list it came from, not out of the app. The shell calls `back`
     * after the tap, outside the event; when it returns 0 the slab goes
     * where it always went. false (the default) keeps the slab leaving the
     * app, as it does for every app written before this. Appended and zero,
     * so the API version stays. */
    bool back_slab_in_app;
    /* The orientations the app runs in (DS §21). ANY is every one: the app
     * lays out in whatever body the shell's mode and the keyboard give it.
     * PORTRAIT is portrait only, for an app that has nothing to gain from
     * landscape (Timber's tower): while it is open the shell holds the
     * display in portrait, whatever the mode and the keyboard say, and when
     * it closes the mode has its say again. Opened in landscape, the shell
     * turns to portrait first - its ordinary restart in place - and creates
     * the app there, so it is never laid out sideways. A declaration, like
     * `chrome`: the app never rotates anything and the stored mode is never
     * touched. Appended and zero, so the API version stays. */
    enum pocketos_app_orientation orientation;
    /* ---- methods served on shell.sock (docs/api/shell.md, app_ipc.h) ---- *
     *
     * An app may answer requests on the shell's socket while it is in front.
     * Every name it serves begins with this prefix: lower-case words ending
     * in a dot ("capture."), never the shell's own "shell.", and no other
     * app's. NULL: the app serves nothing, as every app written before this.
     * The shell checks the declarations of all apps when it starts and does
     * not start with an unsound one. Appended and zero, so the API version
     * stays. */
    const char *ipc_prefix;
    /* Answer one request. Return 0 and set *result (the shell frees it; left
     * NULL it is an empty object), or return a pocketipc error code and set
     * *message to a string that outlives the call.
     *
     * Called on the LVGL thread, between frames, never from inside an LVGL
     * event, and only while the app is in front: the open app, with neither
     * the lock nor an alarm over it. `priv` is what create() returned, also
     * when that was NULL.
     * It must answer from what the app already holds: no call to a service,
     * no file, no wait. The shell measures it against APP_IPC_BUDGET_US and
     * counts every call that takes longer (shell.info `app_ipc`); it cannot
     * and does not interrupt one. A result larger than APP_IPC_RESULT_MAX
     * serialised is replaced by an error. */
    int (*ipc_request)(void *priv, const char *method, const struct cJSON *params, struct cJSON **result,
                       const char **message);
    /* The methods (full names, NULL-terminated, at most APP_IPC_LIST_MAX)
     * that say whether the app is there. While the app is not in front the
     * shell answers these, and only these, with {"available": false}, so an
     * app that is not running needs no code for it. Every other method of a
     * closed app is an error: nothing that was asked to act is ever answered
     * as if it had. NULL: none. */
    const char *const *ipc_status;
    /* The methods (same form) that may be called while the app is not in
     * front: the shell opens the app, as a person opening it would, and then
     * calls ipc_request. Refused while the unit is locked or an alarm shows
     * (an opening method never unlocks), and for an app the display would
     * have to be turned for first. NULL: none - and no app of the product
     * lists any: which method may open an app from outside the unit is a
     * decision of its own (ADR-016 amendment 1). Only the simulator's probe
     * (app_probe.c) uses it. */
    const char *const *ipc_opens;
    /* ---- the screen put out by hand ---- *
     *
     * A short press of the power key is about to put the screen out while
     * this app is the open one (also under the lock). Screen off is not
     * sleep here: what the app does goes on under the cover. Return NULL and
     * the screen goes dark; return a sentence that outlives the call and the
     * screen stays on, and the shell shows the sentence. For an app whose
     * work must not go on unseen (ADR-016 rule 14: a capture). It decides
     * nothing about Screen off after, which is shell.c's awake_apps. Called
     * on the LVGL thread, outside any LVGL event; nothing is to be built or
     * closed in it. NULL: the screen always goes dark. Appended and zero, so
     * the API version stays. */
    const char *(*screen_off)(void *priv);
    /* The screen is back on, whatever woke it, with this app still the open
     * one: the place to say what went on meanwhile. Called from a timer pass
     * after the cover went, never inside the touch that woke it. NULL:
     * nothing is said. */
    void (*screen_on)(void *priv);
    /* What an ipc_status method answers while the app is not in front but has
     * work behind another screen (pocketos_shell_set_live): fields added to
     * {"available": false}. From memory, as ipc_request. NULL: nothing is
     * added. Appended and zero, so the API version stays. */
    void (*ipc_away)(const char *method, struct cJSON *result);
    /* Of ipc_opens, the methods that open the app through the lock as well:
     * a phone the unit's owner gave Remote start asks (ADR-019 amendment 4).
     * The lock is no security (shell_lock.h). An alarm still refuses. NULL:
     * none. Appended and zero, so the API version stays. */
    const char *const *ipc_unlocks;
    /* Whether leaving this app now would end work a person here began (a
     * capture that is not kept, a recording). Asked before an opening method
     * puts another app in its place, which is then refused. NULL: never.
     * Appended and zero, so the API version stays. */
    bool (*busy)(void *priv);
};

/* Shell services available to apps. */
/* Raise an event to the listeners of shell.sock (shell.subscribe). `event`
 * must be a name under the app's own ipc_prefix and the app must be in front
 * (not under the lock or an alarm); anything else is dropped and counted. `data` is consumed either
 * way and may be NULL. Returns whether it was raised, so an app that must
 * not lose a change (a state) can raise it again once it is in front. */
bool pocketos_shell_app_event(const char *event, struct cJSON *data);
/* Whether the open app is in front: neither the lock nor an alarm over it.
 * An app asks before it makes an event it would only have dropped. */
bool pocketos_shell_app_in_front(void);
/* True inside create() when an opening method made the shell open the app
 * (ipc_opens): nobody at the unit chose to. */
bool pocketos_shell_app_remote_open(void);
void pocketos_shell_set_status_hint(const char *text); /* short text at the app header's right end */
void pocketos_shell_go_home(void);
/* Temporarily use the whole app body: the existing NONE chrome, no shell
 * header or back corner and no body padding. For a state of an app (a run
 * in play, a FOCUS view), not for the app as a whole: an app that is always
 * the screen declares an immersive `header` instead and keeps the shell's
 * way back. Restoring uses the app's declarations again.
 * Does not recreate the app or change input focus. The request ends when
 * the app closes. Apps must retain a visible pause/navigation control. */
void pocketos_shell_set_fullscreen(bool fullscreen);
/* Open another app of the shell's registry in place of this one, as the
 * launcher would: on the next timer pass, never inside the event that asked
 * (the asking app is destroyed by it). For a sub-page that is an app of its
 * own - Settings' System (DS §47) - whose way back the shell knows. Returns
 * 0 when id is an app of this build, -1 otherwise (nothing happens). */
int pocketos_shell_open_app(const char *id);
/* Platform-wide reduced-motion preference (DS §12): settings key
 * "reduced_motion" = 0|1 in /etc/pocketos/settings.conf, default 0.
 * When 1, every animation must apply its end state immediately. */
int pocketos_shell_reduced_motion(void);
/* The system date as one number, YYYYMMDD local, or -1 when the wall clock
 * is not set. It comes from the reading the shell's own once-a-second tick
 * already took, through PocketClock's one clock reader and its validity rule
 * (clock_wall): an app that wants the date reads it here rather than calling
 * a clock itself, so there is one answer to what day it is and one place
 * that decides whether the board knows.
 *
 * -1 is not 1970. This board has no clock that survives a power cut, so an
 * unset clock is the ordinary state after boot, and a caller must show that
 * it does not know rather than draw the epoch as a date. */
int64_t pocketos_shell_system_day(void);

/* The radio state the status cluster's own once-a-second poll last saw: "rx",
 * "tx", "idle" and so on, or NULL while radiod is not answering. An app that
 * wants to show the radio reads this instead of polling radiod again - the
 * shell is already asking, and a second timer on the same service would
 * double the IPC on the LVGL thread for no new information. The pointer is
 * valid until the next status tick; copy it if you keep it. */
const char *pocketos_shell_radio_state(void);

/* ---- work that goes on behind another screen (DS §51) ------------------ *
 *
 * An app whose work outlives its screen says so here, while that work runs
 * with no screen of the app's over it, and the status cluster shows `label`
 * beside the radio chip on every screen that shows the cluster. `help` is
 * the one line that says what the mark means; the cluster takes no touch
 * (DS §36.1), so shell.info carries it. A NULL or empty label says the work
 * no longer runs and the mark goes. Keyed by the app's id; at most
 * POCKETOS_BACKGROUND_MAX at once (a further one is logged and not shown).
 *
 * The shell decides nothing here: it shows what the app told it, so the
 * mark is exactly the app's own state - RIFT's session, not whether the
 * service RIFT talks to is running. Called on the LVGL thread, from the
 * app's own create/destroy or a press; the cluster's room is worked out
 * again when the next screen is laid out. */
#define POCKETOS_BACKGROUND_MAX 4
void pocketos_shell_set_background(const char *app_id, const char *label, const char *help);

/* ---- work that must be seen while it goes on (shell_live.h) ------------- *
 *
 * The stronger mark, for work a person has to be able to see and stop from
 * anywhere (ADR-016 amendment 11): on the shell's top layer, over every app
 * whatever its chrome, the launcher, Controls, the lock and an alarm. A tap
 * opens a sheet of the shell's with the words `describe` gives and STOP. One
 * at a time.
 *
 * _set_live marks it, or changes what the mark says; NULL when there is
 * nothing to mark any more. It returns false when the mark cannot be shown:
 * the caller then ends its work, as the shell does through `end` should the
 * mark go while it runs. While something is marked the display is not
 * turned (pocketos_shell_hold_turn, for work with no screen of its own).
 *
 * The strings are copied, the functions must outlive the app: they are
 * called on the LVGL thread with no app open. `stop` ends the work and keeps
 * what it made (the caller then marks it `ended`); `discard` lets that go,
 * and is offered only then; `end` does both at once. */
struct pocketos_live {
    const char *app_id; /* OPEN opens it */
    const char *label;  /* the mark's word: "CAPTURE" */
    const char *title;  /* the sheet's: "Capturing on eth0" */
    bool warn;          /* in the warning tone */
    bool held;          /* on hold: a ring, not a disc */
    bool ended;         /* it runs no more, and what it made waits */
    void (*describe)(char *buf, size_t n); /* a sentence or two; asked once a second while shown */
    void (*stop)(void);
    void (*discard)(void);
    void (*end)(void);
};
bool pocketos_shell_set_live(const struct pocketos_live *live);
/* Work of this app's that was marked is over: said as a notice at once, or
 * when the screen is back on. */
void pocketos_shell_live_ended(const char *app_id, const char *title, const char *body);
/* What is marked now, as one line, for a question that would end it (power
 * off). False when nothing is. */
bool pocketos_shell_live_line(char *buf, size_t n);
/* The open app is one that keeps the screen on (shell.c awake_apps); true
 * lets the ordinary timer put it out all the same, until the app closes or
 * says false. */
void pocketos_shell_let_dark(bool let);

/* ---- what an app may tell about the day --------------------------------- *
 *
 * Two facts one app holds and another may show (DeskBuddy's Pip), told
 * through the shell so that neither knows the other. Both are read from
 * memory: no service is asked and nothing waits. LVGL thread. */

/* The alarm that rings next, by PocketClock's own rules (clock_face.h). */
#define POCKETOS_ALARM_LABEL_MAX 24
struct pocketos_next_alarm {
    int minutes; /* from now until it rings; 0 when it is due this minute */
    int wday;    /* 0 = Sunday */
    int hour;
    int minute;
    bool snoozed;
    char label[POCKETOS_ALARM_LABEL_MAX]; /* what the owner called it, or "" */
};
/* 1 and *out filled, 0 when no alarm will ring, -1 when the wall clock is
 * not set and so none can. */
int pocketos_shell_next_alarm(struct pocketos_next_alarm *out);

/* How many things wait unread in an app, as the app itself last said: a
 * number and nothing else - never who, where or what. The app says it while
 * it runs, also behind another screen, and says -1 when it ends. Only RIFT
 * does so far; unread() is -1 for an app that has said nothing. */
void pocketos_shell_set_unread(const char *app_id, int count);
int pocketos_shell_unread(const char *app_id);

/* ---- notices (shell_notice.h) ------------------------------------------- *
 *
 * A short banner at the top of whatever screen is showing, for something
 * that has just happened in an app that may not be the one on screen: a
 * message that arrived. It names who says it (`source`, a caption: "RIFT",
 * "RIFT \xC2\xB7 #public"), who or what it is about (`title`, required) and
 * a preview (`body`, may be NULL; two lines of it are shown). It goes by
 * itself after a few seconds. A tap calls on_open(user) - outside the tap's
 * own event - or, when on_open is NULL, opens the app named by app_id; while
 * the lock is engaged a tap does nothing.
 *
 * `arg`, when not NULL, is a short string (NOTICE_ARG_MAX - 1 bytes kept)
 * that the shell copies with the notice and hands to on_open in place of
 * `user`: what the tap is about - a conversation's key - travels with the
 * notice itself, so a burst of later notices cannot change what an earlier
 * one opens. `user` is then not used.
 *
 * `accent` is an identity accent (pos_identity_hue, a hash may be passed) for
 * the rule down its edge, so a sender is the colour here that they are in
 * the app; -1 is the theme's accent. title_style and body_style, when not
 * NULL, are added over the two lines' own roles - an app's colour-emoji
 * font - and must outlive the notice (a static style).
 *
 * `hold_ms` is how long it stays when nothing waits behind it, and
 * `hold_queued_ms` how long when something does; 0 (a zeroed notice) is the
 * shell's own for both (shell_notice.h, NOTICE_HOLD_MS and
 * NOTICE_HOLD_QUEUED_MS), so an app that says nothing keeps the default. A
 * value is kept within NOTICE_HOLD_MIN_MS..NOTICE_HOLD_MAX_MS, and a queued
 * hold never outlasts the plain one: a notice only gives way sooner.
 *
 * The strings are copied. Notices are not stored and not replayed: what
 * arrives while one is showing waits its turn, a few at most. Called on the
 * LVGL thread. */
struct pocketos_notice {
    const char *app_id;
    const char *source;
    const char *title;
    const char *body;
    int accent;
    lv_style_t *title_style;
    lv_style_t *body_style;
    void (*on_open)(void *user);
    void *user;
    int hold_ms;
    int hold_queued_ms;
    const char *arg;
};
void pocketos_shell_notify(const struct pocketos_notice *notice);

/* ---- display brightness ------------------------------------------------ *
 *
 * The panel belongs to the shell, and so does its brightness: an app asks
 * here and never opens the backlight device itself. Percentages, with the
 * floor, ceiling and step in brightness.h (BRIGHTNESS_MIN_PCT and friends).
 *
 * _get: the current level, or -1 when this display has no brightness
 * control (the simulator, the HDMI variant) or the level cannot be read.
 * _set: clamps into the allowed range, applies it, and remembers it for the
 * next start only once the panel took it. Returns the level applied, or -1
 * when unsupported or the write failed - in which case nothing is stored. */
int pocketos_shell_brightness_get(void);
int pocketos_shell_brightness_set(int percent);

/* ---- system volume ----------------------------------------------------- *
 *
 * How loud the device plays (volume.h): a percentage from VOLUME_MIN_PCT to
 * VOLUME_MAX_PCT in VOLUME_STEP_PCT steps, and mute, both kept in
 * settings.conf. The shell holds the setting; the one program that plays
 * sound (pos-wave, started by Wave) is given it. An app that plays passes
 * pocketos_shell_volume_effective() on and starts nothing while it is 0.
 *
 * _get: the stored level (unchanged by mute). _muted: 1 while muted.
 * _effective: 0 while muted, else the level. _available: 0 when the kernel
 * lists no sound card, so there is nothing a volume could change.
 * _set / _set_muted: store and apply. Return 0, or -1 when the value was not
 * one the control can take or could not be stored; either way nothing
 * changes, so the running value is always the one the next start restores. */
int pocketos_shell_volume_get(void);
int pocketos_shell_volume_muted(void);
int pocketos_shell_volume_effective(void);
int pocketos_shell_volume_available(void);
int pocketos_shell_volume_set(int percent);
int pocketos_shell_volume_set_muted(int muted);

/* Select the Design System theme and/or display mode (either may be NULL to
 * keep the current one), live, and remember it - the same path as
 * shell.theme over IPC, so the stored selection and the shell.theme event
 * follow. The current selection is pos_theme_current_def() and
 * pos_theme_current_mode(). Returns 0, or -1 when the request was not a
 * valid theme or mode and the DS §8 fallback was applied instead. */
int pocketos_shell_set_appearance(const char *theme_id, const char *mode_name);

/* ---- text size (DS §46) ------------------------------------------------- *
 *
 * The system-wide text size: Small (the default and the Design System's own
 * scale), Medium or Large, kept in settings.conf as text_size. _set applies
 * it live and stores it - the same path as shell.text_size over IPC, so the
 * stored value and the shell.text_size event follow. Every shared style
 * takes its new font at once; the shell then lays its own screens out again
 * (the launcher, Controls, the app header) on its next pass, outside the
 * caller's event. The calling app is not re-created: it lays itself out
 * again if it needs to (Settings does). An app open when the size changes
 * over IPC is re-created, as if it had been opened again. Returns 0, or -1
 * when the size is not one of the three (nothing changes) or could not be
 * stored (the running size changes, the next start will not have it). */
enum pos_text_size pocketos_shell_text_size(void);
int pocketos_shell_set_text_size(enum pos_text_size size);
/* For an app's create(): true when the shell is creating the app that was in
 * front again by itself (a text size changed over IPC, an open request naming
 * the app already in front), false when the app was opened from anywhere
 * else. What a person decided on the app's screen and the app keeps only in
 * memory is theirs to take back, not the shell's: an app holds such a
 * decision across this (Vision's STOP of a shared picture). False outside
 * create(). */
bool pocketos_shell_app_reopening(void);

/* ---- display orientation (DS §21) --------------------------------------- *
 *
 * The shell owns the orientation; an app never rotates anything and lays out
 * in whatever size its body is given. Settings chooses the mode here.
 *
 * The mode takes effect when the shell next starts, not at once: the display
 * is rotated when it is opened. _orientation says what this run is, what the
 * stored mode gives now (with the keyboard as it is now), and whether those
 * differ. _set stores the mode; returns 0, or -1 when the mode is not one of
 * the three or could not be stored. */
enum pocketos_rotation_mode {
    POCKETOS_ROTATION_AUTOMATIC = 0, /* keyboard present -> landscape, else portrait */
    POCKETOS_ROTATION_PORTRAIT,
    POCKETOS_ROTATION_LANDSCAPE,
};

enum pocketos_keyboard {
    POCKETOS_KEYBOARD_UNKNOWN = 0,
    POCKETOS_KEYBOARD_ABSENT,
    POCKETOS_KEYBOARD_PRESENT,
};

struct pocketos_orientation {
    enum pocketos_rotation_mode mode; /* stored (automatic when nothing or nonsense is stored) */
    bool mode_valid;                  /* false: the stored value was not a mode */
    bool landscape;                   /* this run */
    bool next_landscape;              /* what the mode and the keyboard now ask for */
    bool applying;                    /* the two differ: the shell is restarting itself to apply it,
                                         or the turn waits for the open app (pocketos_shell_hold_turn) */
    enum pocketos_keyboard keyboard;
    /* The display is an external monitor (HDMI) rather than the panel: it
     * runs at rotation 0 and landscape is the monitor's shape, while the
     * unit itself may be held either way (below). */
    bool external;
    /* How the unit is held, in the panel's terms (0, 90, 180, 270 degrees,
     * and whether that is landscape): which way up the camera sees the
     * world. On the panel it is the display's own rotation and `landscape`;
     * on an external display, what the mode and the keyboard ask for. A
     * camera app turns its picture by this, not by the display. */
    int hold_rotation;
    bool hold_landscape;
};

void pocketos_shell_orientation(struct pocketos_orientation *out);
int pocketos_shell_set_rotation_mode(enum pocketos_rotation_mode mode);

/* ---- holding a turn of the display off (DS §21) ------------------------- *
 *
 * Applying a turn re-executes the shell, which closes the open app the
 * ordinary way first: whatever the app holds only in memory goes. An app
 * that holds such work - a capture's packets - holds the turn off while it
 * does: _hold_turn(true) when the work begins, _hold_turn(false) when it
 * ends. A turn the stored mode or the keyboard asks for meanwhile is settled
 * as always (the keyboard's debounce, the settle window), and then waits
 * instead of being applied; _turn_waiting() says that one does, so that the
 * app can say so on its own screen and offer to end its work now. A turn
 * put back before it was applied (the keyboard attached and removed again)
 * is dropped and never applied.
 *
 * When the hold ends - the app lets go, or closes (the shell ends a hold as
 * the app closes, whatever it does) - a turn still wanted is applied on the
 * next timer pass, and the shell comes back in the app that is open then:
 * the one that let go, or none after Home (the launcher). Only the open
 * app holds; a call from no app, or from destroy(), is ignored. An app's
 * own turn (`orientation` above, another app opened) is never held. Called
 * on the LVGL thread. An app that never calls it is unchanged. */
void pocketos_shell_hold_turn(bool hold);
bool pocketos_shell_turn_waiting(void);

/* ---- the touch keyboard (DS §17.3, §17.4) ------------------------------ *
 *
 * There is exactly one keyboard and the shell owns it. An app asks for it
 * here; it never creates one, never holds a pointer to one, and never learns
 * whether a character was tapped on it, typed on the host keyboard or, later,
 * on a physical one. Characters arrive in the focused text field either way.
 *
 * Showing it shrinks the app's body by the sheet's height so the field above
 * stays usable, and hiding it gives that space back. Neither moves focus.
 */
enum pocketos_kb_return {
    POCKETOS_KB_DONE,   /* single-line field: commits, and on_done is called */
    POCKETOS_KB_NEWLINE /* multi-line field: inserts a line break */
};

/* Show the keyboard. on_done may be NULL and is only ever called for
 * POCKETOS_KB_DONE: the app decides what committing means, and whether to
 * hide the keyboard afterwards. */
void pocketos_shell_keyboard_show(enum pocketos_kb_return ret,
                                  void (*on_done)(void *user), void *user);
void pocketos_shell_keyboard_hide(void);
int pocketos_shell_keyboard_visible(void);

/* A one-shot Shift offered as a default, for a field whose next letter
 * starts a sentence: on engages Shift for the next character when it is
 * off, off withdraws it while it is still the one offered. The user's Shift
 * always wins - a tap turns an offered Shift off, and one they engaged or
 * locked is never withdrawn - and an offer goes when the keyboard is hidden
 * or shown again. This is the touch keyboard's; the physical keyboard's is
 * the next call. Returns 1 while an offered Shift is engaged, 0 otherwise
 * (also with no keyboard). */
int pocketos_shell_keyboard_offer_shift(int on);

/* The same default on the physical keyboard (the keyboard base), for the
 * focused field: the next letter a-z typed on it with no Shift, Ctrl or Alt
 * held goes in upper case. A tap of Shift on its own takes it back, so a
 * lower-case first letter stays one key away; the user's own Shift and Caps
 * are never overridden. It ends with the next printed character, and is
 * dropped if the focus moves before that. on = 0 withdraws it. Returns 1
 * while it is pending, 0 otherwise (also with no keyboard attached). */
int pocketos_shell_hw_keyboard_offer_capital(int on);
/* Whether that capital is still pending for the focused field - not taken
 * back by a tap of Shift, not used by a character. Changes nothing. */
int pocketos_shell_hw_keyboard_capital_pending(void);

/* ---- the app header's title --------------------------------------------- *
 *
 * The words in the header beside the back slab: the app's name, or, while
 * an app shows one of its own pages, the page's ("Power & Sleep" in
 * Settings). NULL or "" puts the app's name back. Lasts until the app is
 * closed; ignored while no header is shown. */
void pocketos_shell_set_title(const char *title);

/* ---- Power & Sleep (power_policy.h, DS §52.4) --------------------------- *
 *
 * Screen off and lock, after this many seconds without a touch or a key: 0
 * is never (the default), anything else one of power_policy.h's options. The
 * shell applies a change at once and keeps it in settings.conf. _set returns
 * 0, or -1 when the value is not an option or could not be stored (nothing
 * changes). System sleep is not offered: see power_policy.h.
 *
 * _lock_at_start: whether the lock engages when Doors starts (settings.conf
 * lock_screen, 1 by default); takes effect at the next start. */
int pocketos_shell_screen_off_after(void);
int pocketos_shell_set_screen_off_after(int seconds);
int pocketos_shell_lock_after(void);
int pocketos_shell_set_lock_after(int seconds);
int pocketos_shell_lock_at_start(void);
int pocketos_shell_set_lock_at_start(int on);

/* ---- time zone (tz_zones.h) --------------------------------------------- *
 *
 * The zone local time is shown in, by its IANA name ("Europe/Oslo"); "UTC"
 * when none was chosen. _set applies it at once, everywhere the shell shows
 * a time, and stores it; returns 0, or -1 for a name that is not one of
 * tz_zones.h's or could not be stored (nothing changes). */
const char *pocketos_shell_timezone(void);
int pocketos_shell_set_timezone(const char *id);

/* ---- the keyboard base's light (kbd_light.h) ---------------------------- *
 *
 * 0..100 in steps of 10, 0 off; -1 when this board has no such light. _set
 * applies and stores, returns the level applied or -1. */
int pocketos_shell_keyboard_light(void);
int pocketos_shell_set_keyboard_light(int percent);

/* ---- the developer debug overlay (shell_overlay.h, DS §52.6) ------------ */
int pocketos_shell_debug_overlay(void);
int pocketos_shell_set_debug_overlay(int on);

/* v0.1 lifecycle limitation: an app is created when opened and destroyed
 * when left; there is no pause/resume/suspend. Apps that need continuity
 * persist their own state on each change (ADR-002 lists the fuller lifecycle
 * as a later step). Two apps keep work of their own past destroy - the
 * Terminal's session and RIFT's (DS §51) - and end it at `shutdown`; RIFT
 * marks it in the status cluster (pocketos_shell_set_background). */

#endif
