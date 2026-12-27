/*
 * PocketOS shell: status bar, launcher and in-process app host (ADR-002).
 *
 * Options:
 *   --open <app-id>          open an app at start (a cold start: a restart
 *                            to apply a rotation opens the app it was for,
 *                            if any, and not this one again)
 *   --screenshot <file.png>  save the screen after the first tick
 *   --exit-after-ms <n>      quit after n milliseconds (headless testing)
 *   --rotation <mode>        automatic|portrait|landscape for this run only,
 *                            instead of the stored mode (nothing is stored)
 *   --no-lock                start open, without the lock screen
 *   --controls               start on DOORS Controls (implies --no-lock)
 *
 * The shell starts behind the lock screen (shell_lock.h) unless one of the
 * above says otherwise, --open names an app, the settings say lock_screen=0,
 * or this start is the shell restarting itself to apply a rotation.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "app.h"
#include "art.h"
#include "brightness.h"
#include "volume.h"
#include "chrome.h"
#include "controls.h"
#include "home.h"
#include "home_layout.h"
#include "shell_lock.h"
#include "clock_face.h"
#include "clock_runtime.h"
#include "clock_time.h"
#include "platform.h"
#include "pocketipc/server.h"
#include "pocketlog/pocketlog.h"
#include "pocketui.h"
#include "pocketui_audit.h"
#include "pos_keyboard.h"
#include "settings.h"
#include "shell_alarm.h"
#include "shell_display.h"
#include "shell_ipc.h"
#include "shell_kb_state.h"
#include "shell_kbd.h"
#include "shell_live.h"
#include "shell_notice.h"
#include "shell_overlay.h"
#include "shell_evkey.h"
#include "shell_power.h"
#include "shell_power_menu.h"
#include "tz_zones.h"
#include "hw_actions.h"
#include "app_ipc.h"
#include "app_probe.h"
#include "hw_activity.h"
#include "kbd_leds.h"
#include "kbd_light.h"
#include "pocketpaths.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef POCKETOS_DISPLAY_NAME
#define POCKETOS_DISPLAY_NAME "unknown"
#endif

/* How long the once-a-second status poll waits for radiod: the UI deadline
 * shared with every app tick (shell_ipc.h). Deliberately less than the tick
 * that drives it, so a wedged service costs at most one frame and never
 * accumulates. Only radio.send still waits (docs/api/pocketipc.md, Request
 * deadlines). */
#ifndef STATUS_POLL_TIMEOUT_MS
#define STATUS_POLL_TIMEOUT_MS SHELL_IPC_UI_TIMEOUT_MS
#endif

#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
#include "src/libs/lodepng/lodepng.h"
#endif

extern const struct pocketos_app app_radio;
extern const struct pocketos_app app_system;
extern const struct pocketos_app app_fleet;
extern const struct pocketos_app app_radar;
extern const struct pocketos_app app_notes;
extern const struct pocketos_app app_timber;
extern const struct pocketos_app app_clock;
extern const struct pocketos_app app_calendar;
extern const struct pocketos_app app_calculator;
extern const struct pocketos_app app_settings;
extern const struct pocketos_app app_wave;
extern const struct pocketos_app app_rift;
extern const struct pocketos_app app_files;
extern const struct pocketos_app app_camera;
extern const struct pocketos_app app_photo;
extern const struct pocketos_app app_browser;
extern const struct pocketos_app app_recorder;
extern const struct pocketos_app app_vision;
extern const struct pocketos_app app_video;
extern const struct pocketos_app app_solitaire;
extern const struct pocketos_app app_blackjack;
extern const struct pocketos_app app_poker;
extern const struct pocketos_app app_neon_outpost;
extern const struct pocketos_app app_rotorterror;
extern const struct pocketos_app app_2048;
extern const struct pocketos_app app_deskbuddy;
extern const struct pocketos_app app_mp3;
extern const struct pocketos_app app_terminal;
/* Apps a shell can be configured without: Zabbix, in by default and left out
 * with -DPOCKETOS_WITH_ZABBIX=OFF (ui/shell/CMakeLists.txt, docs/apps/ZABBIX.md).
 * A macro rather than an #ifdef inside the list below, so the list reads the
 * same as the apps every build has (tests/app_icons_test.sh parses it). */
#ifdef POCKETOS_WITH_ZABBIX
extern const struct pocketos_app app_zabbix;
#define OPTIONAL_ZABBIX , &app_zabbix
#else
#define OPTIONAL_ZABBIX
#endif
/* Library, the offline-collection prototype (docs/apps/LIBRARY.md): out by
 * default, in with -DPOCKETOS_WITH_LIBRARY=ON. Not on the launcher's table,
 * so it shows under MORE. */
#ifdef POCKETOS_WITH_LIBRARY
extern const struct pocketos_app app_library;
#define OPTIONAL_LIBRARY , &app_library
#else
#define OPTIONAL_LIBRARY
#endif
/* PacketShark, the packet analyzer (docs/apps/PACKETSHARK.md, ADR-016
 * accepted): in by default, left out with -DPOCKETOS_WITH_PACKETSHARK=OFF. */
#ifdef POCKETOS_WITH_PACKETSHARK
extern const struct pocketos_app app_packetshark;
#define OPTIONAL_PACKETSHARK , &app_packetshark
#else
#define OPTIONAL_PACKETSHARK
#endif
#define OPTIONAL_APPS OPTIONAL_ZABBIX OPTIONAL_LIBRARY OPTIONAL_PACKETSHARK

/* The registry. Where each app is shown on the launcher - its group, its
 * place in the group, its colour - is the launcher's table (home_layout.c),
 * not this order; an app added here and nowhere else is shown under MORE. */
static const struct pocketos_app *const apps[] = { &app_radio, &app_system, &app_fleet,
                                            &app_radar, &app_timber, &app_notes,
                                            &app_clock, &app_calendar, &app_calculator,
                                            &app_settings, &app_wave, &app_rift, &app_files,
                                            &app_camera, &app_browser, &app_recorder, &app_vision,
                                            &app_video, &app_solitaire, &app_blackjack, &app_poker, &app_neon_outpost, &app_2048, &app_mp3,
                                            &app_deskbuddy, &app_terminal, &app_photo, &app_rotorterror OPTIONAL_APPS };
#define APP_COUNT (sizeof(apps) / sizeof(apps[0]))

/* Apps that are in no launcher and no list: the probe of the simulator's
 * tests (app_probe.c), and only when a test asked for it. Always empty in
 * the build that goes on a card. */
#define EXTRA_APP_MAX 2
static const struct pocketos_app *extra_apps[EXTRA_APP_MAX];
static size_t extra_app_count;
/* Every app that may serve a method on shell.sock (app.h ipc_*): the
 * registry, then the extras. Filled once, in main, before the socket opens. */
static const struct pocketos_app *ipc_apps[APP_COUNT + EXTRA_APP_MAX];
static size_t ipc_app_count;
static struct app_ipc_stats ipc_stats;

/* Apps that are a page of another app (DS §47): System is Settings' System
 * page. The page stays an app of the registry - shell.open, Controls'
 * "About DOORS" and Power, a favorite that holds it all open it as before -
 * but it has no place on the launcher (home_layout.c, HOME_GROUP_NONE), and
 * its way out is its parent: the header's back slab and Back go to Settings,
 * and Back there goes home. One level, from this table; no stack. Settings
 * opens it with pocketos_shell_open_app(). */
static const struct app_page {
    const char *id;
    const char *parent;
} app_pages[] = {
    { "system", "settings" },
};

struct shell {
    lv_obj_t *cluster;      /* the status cluster (DS §36): chip and clock, top right */
    lv_obj_t *status_clock;
    lv_obj_t *status_radio;
    /* The marks beside the chip for work apps keep running behind other
     * screens (app.h pocketos_shell_set_background, DS §51), one per app,
     * hidden while there is none; and what the apps told the shell, in the
     * order told. */
    lv_obj_t *status_bg[POCKETOS_BACKGROUND_MAX];
    struct {
        char id[32];
        char label[16];
        char help[96];
    } background[POCKETOS_BACKGROUND_MAX];
    int background_count;
    char status_hint[96];   /* what the app last wrote with pocketos_shell_set_status_hint() */
    lv_obj_t *header_hint;  /* where the app header shows it, or NULL with no app open */
    lv_obj_t *header_title; /* the header's title (pocketos_shell_set_title), or NULL */
    lv_obj_t *content;      /* the content area: the whole display but the keyboard */
    enum pocketos_chrome chrome; /* the status chrome in force (chrome.h), resolved by the shell */
    bool cluster_shown;     /* the cluster as drawn now: the chrome's, but for the lock over NONE */
    /* The widest box the cluster can take (chrome_cluster_box of its widest
     * chip and clock): in an app, and on the shell's own screens, which show
     * no clock in it. What rows under it keep clear of, so they do not move
     * when the chip changes state (DS §36.1). */
    struct chrome_rect cluster_reserve_app;
    struct chrome_rect cluster_reserve_env;
    lv_obj_t *home;         /* launcher */
    lv_obj_t *controls;     /* DOORS Controls, over the launcher (controls.h) */
    lv_obj_t *backdrop;     /* the home photograph, behind the cluster and the launcher */
    lv_image_dsc_t *home_bg;
    bool landscape;
    lv_obj_t *app_root;     /* current app container or NULL */
    lv_obj_t *app_header;   /* its header row, or NULL: none open, or the app draws its own (app.h `header`) */
    lv_obj_t *app_body;     /* the body the app was created in, or NULL */
    bool app_fullscreen;
    /* How the open app is navigated (chrome.h, DS §68): resolved from its
     * declaration when it opens. STANDARD with no app open. */
    enum pocketos_nav nav;
    lv_obj_t *app_corner; /* IMMERSIVE: the back slab floating over the body, or NULL */
    lv_obj_t *header_slot; /* INTEGRATED: the app's row inside the header, or NULL */
    const struct pocketos_app *app;
    void *app_priv;
    lv_timer_t *tick;
    const char *screenshot_path;
    int screenshot_pending;
    struct pocketipc_server *server;
    const char *backend_name;
    lv_obj_t *keyboard;     /* the one touch keyboard (DS 17.4), hidden by default */
    void (*kb_done_cb)(void *user);
    void *kb_done_user;
    struct brightness brightness; /* the panel's backlight device, probed once */
    struct volume_state volume;   /* the system volume and mute (volume.h) */
    struct shell_display display; /* this run's orientation and geometry, decided once */
    struct kbd_light kbd_light;   /* the keyboard base's light (kbd_light.h) */
    struct hw_activity activity;  /* microphone and camera in use (hw_activity.h) */
    lv_timer_t *activity_timer;
    unsigned indicators;          /* KBD_LED_MIC | KBD_LED_CAMERA at the last look */
    bool camera_seen;             /* the camera's answer at its last look */
    pid_t shot_pid;               /* the F7 capture being written, or 0 */
    uint32_t shot_started;
    char shot_path[POCKETOS_PATH_MAX];
    unsigned shots;
    lv_obj_t *osd;                /* the confirmation flash (osd_show) */
    lv_obj_t *osd_label;
    lv_timer_t *osd_timer;
    /* A text-size change waiting for the shell's next pass (text_size_relayout):
     * the styles change at once, the shell's own screens are laid out again
     * outside the event that asked. recreate: the open app did not ask, so it
     * is opened again in the new size. */
    bool text_size_pending;
    bool text_size_recreate;
    /* True for the length of create() when the shell itself is creating the
     * app that was in front again (app.h pocketos_shell_app_reopening). */
    bool app_reopening;
    /* True while an opening method has the shell open its app (app.h
     * pocketos_shell_app_remote_open). */
    bool app_remote_open;
};

static struct shell sh;

/* Set from SIGTERM or SIGINT; the main loop leaves through its normal exit
 * path so the app is destroyed and the socket is unlinked. */
static volatile sig_atomic_t stop_requested;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

/* Whether the last status poll reached radiod, so the transition is logged
 * rather than the state repeated every second. */
static int radio_reachable = 1;

static int screenshot_save(const char *path);
static void app_open(const struct pocketos_app *app);

/* ---- status bar ------------------------------------------------------- */

/* Radio chip states (DS §9): RX, TX, OFF, NA share the chip geometry style
 * and differ only in the state style. */
static void radio_chip_set(enum pos_style_role state, const char *label)
{
    static const enum pos_style_role states[] = {
        POS_STYLE_CHIP_RX, POS_STYLE_CHIP_TX, POS_STYLE_CHIP_OFF, POS_STYLE_CHIP_NA
    };
    size_t i;

    for (i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        lv_obj_remove_style(sh.status_radio, pos_style(states[i]), 0);
    }
    pos_style_add(sh.status_radio, state, 0);
    lv_label_set_text_fmt(sh.status_radio, LV_SYMBOL_WIFI " %s", label);
}

/* What the poll below last saw, so an app can show the radio without asking
 * radiod a second time (app.h, pocketos_shell_radio_state). The shell is
 * already asking once a second; a second timer on the same service would
 * double the IPC on the LVGL thread for no new information. */
static char radio_state_seen[16];

const char *pocketos_shell_radio_state(void)
{
    return radio_state_seen[0] ? radio_state_seen : NULL;
}

/* ---- work behind another screen (app.h, DS §51) ----------------------- */

/* The marks show what the apps said and nothing else: one per app, its
 * label, in the order told. Alone, a mark is the app's word with
 * POCKETOS_CHROME_MARK_PAD each side. With more than one they share the room
 * one takes - in portrait the launcher's and the lock's centred clock leaves
 * the cluster none to spare at Large - so a word longer than two characters
 * shows its first, and each side has MARK_PAD_SHARED (RIFT and the
 * Terminal: "R" and ">_"). The cluster is as wide as what it holds, so it
 * grows to the left by the marks and shrinks back without them; the rows
 * under it make room from the next screen laid out (cluster_reserve_compute
 * at every chrome_apply), which is the next thing that happens after any
 * app's create, destroy or CLOSE. */
#define MARK_PAD_SHARED 2
static void background_paint(void)
{
    bool shared = sh.background_count > 1;
    int i;

    for (i = 0; i < POCKETOS_BACKGROUND_MAX && sh.status_bg[i]; i++) {
        lv_obj_t *m = sh.status_bg[i];
        const char *label = sh.background[i].label;

        if (i >= sh.background_count) {
            lv_obj_add_flag(m, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(m, "");
            continue;
        }
        if (shared && strlen(label) > 2) {
            lv_label_set_text_fmt(m, "%.1s", label);
        } else {
            lv_label_set_text(m, label);
        }
        lv_obj_set_style_pad_hor(m, shared ? MARK_PAD_SHARED : POCKETOS_CHROME_MARK_PAD, 0);
        lv_obj_remove_flag(m, LV_OBJ_FLAG_HIDDEN);
    }
}

/* What waits unread, per app (app.h). A handful of slots: RIFT is the only
 * app that says it. */
static struct {
    char id[24];
    int count;
} unread_told[4];

void pocketos_shell_set_unread(const char *app_id, int count)
{
    size_t i;
    size_t slot = sizeof(unread_told) / sizeof(unread_told[0]);

    if (!app_id || !app_id[0]) {
        return;
    }
    for (i = 0; i < sizeof(unread_told) / sizeof(unread_told[0]); i++) {
        if (strcmp(unread_told[i].id, app_id) == 0) {
            slot = i;
            break;
        }
        if (!unread_told[i].id[0] && slot == sizeof(unread_told) / sizeof(unread_told[0])) {
            slot = i;
        }
    }
    if (slot == sizeof(unread_told) / sizeof(unread_told[0])) {
        return;
    }
    if (count < 0) {
        unread_told[slot].id[0] = '\0';
        return;
    }
    snprintf(unread_told[slot].id, sizeof(unread_told[slot].id), "%s", app_id);
    unread_told[slot].count = count;
}

int pocketos_shell_unread(const char *app_id)
{
    size_t i;

#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
    /* The simulator has no mesh: a count for DeskBuddy's captures and test. */
    if (getenv("POCKETOS_TEST_UNREAD") && app_id && strcmp(app_id, "rift") == 0) {
        return atoi(getenv("POCKETOS_TEST_UNREAD"));
    }
#endif

    for (i = 0; app_id && app_id[0] && i < sizeof(unread_told) / sizeof(unread_told[0]); i++) {
        if (strcmp(unread_told[i].id, app_id) == 0) {
            return unread_told[i].count;
        }
    }
    return -1;
}

int pocketos_shell_next_alarm(struct pocketos_next_alarm *out)
{
    const struct clock_engine *e = clock_runtime_engine();
    const struct clock_now *now = clock_runtime_now();
    const struct clock_alarm *al;
    struct clock_next_alarm n;

    if (!now->wall.valid) {
        return -1;
    }
    if (!clock_face_next_alarm(e, now, &n)) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    out->minutes = n.minutes;
    out->wday = n.wday;
    out->hour = n.hour;
    out->minute = n.minute;
    out->snoozed = n.snoozed;
    al = clock_alarm_at(e, n.index);
    snprintf(out->label, sizeof(out->label), "%s", al ? al->label : "");
    return 1;
}

void pocketos_shell_set_background(const char *app_id, const char *label, const char *help)
{
    int i;

    if (!app_id || !app_id[0]) {
        return;
    }
    for (i = 0; i < sh.background_count; i++) {
        if (strcmp(sh.background[i].id, app_id) == 0) {
            break;
        }
    }
    if (!label || !label[0]) {
        if (i == sh.background_count) {
            return; /* nothing of it was running */
        }
        LOG_INFO("background: %s ended", app_id);
        memmove(&sh.background[i], &sh.background[i + 1],
                (size_t)(sh.background_count - i - 1) * sizeof(sh.background[0]));
        sh.background_count--;
        background_paint();
        return;
    }
    if (i == sh.background_count) {
        if (sh.background_count == POCKETOS_BACKGROUND_MAX) {
            LOG_WARN("background: %s not shown, %d already are", app_id, POCKETOS_BACKGROUND_MAX);
            return;
        }
        sh.background_count++;
        LOG_INFO("background: %s running (%s)", app_id, label);
    }
    snprintf(sh.background[i].id, sizeof(sh.background[i].id), "%s", app_id);
    snprintf(sh.background[i].label, sizeof(sh.background[i].label), "%s", label);
    snprintf(sh.background[i].help, sizeof(sh.background[i].help), "%s", help ? help : "");
    background_paint();
}

static void status_update(void)
{
    char buf[16];
    char err[96];
    cJSON *st;

    /* The same rule PocketClock uses, for the same reason: this board has no
     * battery-backed clock, so after a power-off the time is not a time. A
     * status bar reading 01:00 in the corner while the Clock app says the
     * time is not set would make one of the two a liar - and the one nobody
     * is looking at would win, because it looks like a clock. */
    clock_format_wall(&clock_runtime_now()->wall, buf, sizeof(buf));
    lv_label_set_text(sh.status_clock, buf);
    {
        /* The launcher's and the lock's large clock read the same reading,
         * through the same rule: an unset clock is "--:--", not 01:00. */
        char date[48];

        clock_format_date(&clock_runtime_now()->wall, date, sizeof(date));
        home_set_time(buf, date);
        shell_lock_set_time(buf, date);
    }

#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
    {
        /* Simulator only: hold the chip in one state, so every state can be
         * drawn under every chrome (tests/chrome_shell_test.sh). The mock
         * radio leaves TX as soon as it enters it. Compiled out of the
         * panel's build, like the chrome hook below. */
        const char *forced = getenv("POCKETOS_TEST_RADIO_STATE");

        if (forced && forced[0]) {
            if (strcmp(forced, "rx") == 0) {
                radio_chip_set(POS_STYLE_CHIP_RX, "RX");
            } else if (strcmp(forced, "tx") == 0) {
                radio_chip_set(POS_STYLE_CHIP_TX, "TX");
            } else if (strcmp(forced, "off") == 0) {
                radio_chip_set(POS_STYLE_CHIP_OFF, "OFF");
            } else {
                radio_chip_set(POS_STYLE_CHIP_NA, "--");
            }
            return;
        }
    }
#endif
    /* This runs on the LVGL thread once a second. Before the deadline, a
     * radiod that was alive but not answering held the whole UI: nothing
     * repainted, touch did nothing, and the supervisor saw a healthy process
     * because the shell had not crashed. One frame's worth of patience is
     * enough for a local service, and the next tick asks again. */
    st = shell_ipc_call_timeout("radiod", "radio.status", NULL,
                                STATUS_POLL_TIMEOUT_MS, err, sizeof(err));
    /* Once per transition, not once per second: the chip alone cannot say
     * whether radiod is gone or merely not answering, and that is the first
     * thing anyone debugging this asks. */
    if (st && !radio_reachable) {
        LOG_INFO("radiod is answering again");
        radio_reachable = 1;
    } else if (!st && radio_reachable) {
        LOG_WARN("radio.status poll failed: %s", err[0] ? err : "radiod unavailable");
        radio_reachable = 0;
    }
    if (st) {
        const cJSON *state = cJSON_GetObjectItemCaseSensitive(st, "state");
        const char *s = cJSON_IsString(state) ? state->valuestring : "?";

        snprintf(radio_state_seen, sizeof(radio_state_seen), "%s", s);
        if (strcmp(s, "tx") == 0) {
            radio_chip_set(POS_STYLE_CHIP_TX, "TX");
        } else if (strcmp(s, "rx") == 0) {
            radio_chip_set(POS_STYLE_CHIP_RX, "RX");
        } else {
            radio_chip_set(POS_STYLE_CHIP_OFF, "OFF");
        }
        cJSON_Delete(st);
    } else {
        /* "--" not U+2014: the Montserrat symbol font used by this chip has
         * no em dash (PocketFleet finding 9); revisit with the DS icon set. */
        radio_state_seen[0] = '\0';
        radio_chip_set(POS_STYLE_CHIP_NA, "--");
    }
}

/* The status cluster (DS §36.1): one capsule anchored to the top-right
 * corner, as wide as what it holds - the radio chip, then the clock - and
 * never the screen. It replaces the full-width bar of §7 and §30 and keeps
 * its cells but the wordmark and the hint: the chip and the clock with the
 * same styles, the same poll and the same rules; the hint went to the app
 * header, where the fullscreen apps already had it (§30.8).
 *
 * It lies over the right end of whatever row is at the top - an app's
 * header, the launcher's header band, Controls' header row - and each of
 * those keeps clear of its widest box (sh.cluster_reserve_*). It takes no
 * touch: it has no action, and a finger landing on it reaches whatever is
 * under it, as it would have with nothing drawn there. */
static void status_cluster_create(lv_obj_t *screen)
{
    const struct pos_insets top = pos_display_bar_insets(pocketui_display_geometry(), POS_EDGE_TOP);
    lv_obj_t *c = lv_obj_create(screen);

    lv_obj_remove_style_all(c);
    pos_style_add(c, POS_STYLE_STATUS_CLUSTER, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(c, LV_SIZE_CONTENT, POCKETOS_CHROME_CLUSTER_H);
    lv_obj_set_style_pad_ver(c, 0, 0);
    lv_obj_set_style_pad_left(c, POCKETOS_CHROME_CLUSTER_PAD_L, 0);
    lv_obj_set_style_pad_right(c, POCKETOS_CHROME_CLUSTER_PAD_R, 0);
    lv_obj_set_style_pad_column(c, POCKETOS_CHROME_CLUSTER_GAP, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    /* Anchored by its right edge: a wider chip or a hidden clock changes
     * where it starts, never where it ends (chrome_cluster_box). */
    lv_obj_align(c, LV_ALIGN_TOP_RIGHT, -LV_MAX(POCKETOS_CHROME_EDGE_MIN, top.right),
                 POCKETOS_CHROME_CLUSTER_Y);

    sh.status_radio = lv_label_create(c);
    pos_style_add(sh.status_radio, POS_STYLE_CHIP, 0);
    /* glyphs come from the symbol font role until the DS icon set exists */
    pos_style_add(sh.status_radio, POS_STYLE_SYMBOL, 0);
    radio_chip_set(POS_STYLE_CHIP_NA, "?");

    /* Beside the chip, in the chip's shape and the receiving state's look:
     * an app still listening while another screen is up (DS §51.4). Its
     * type is the chip's at Small whatever the text size, as the radio
     * chip's glyph font is, and its padding tight: in portrait the
     * launcher's and the lock's large clock is centred and does not move, and
     * the cluster with the mark has to stay 16 px clear of it at every size. */
    for (int i = 0; i < POCKETOS_BACKGROUND_MAX; i++) {
        lv_obj_t *m = lv_label_create(c);

        pos_style_add(m, POS_STYLE_CHIP, 0);
        pos_style_add(m, POS_STYLE_CHIP_RX, 0);
        lv_obj_add_style(m, pos_style_fixed_size(POS_STYLE_CHIP), 0);
        lv_obj_set_style_pad_hor(m, POCKETOS_CHROME_MARK_PAD, 0);
        lv_obj_set_style_text_letter_space(m, 0, 0);
        sh.status_bg[i] = m;
    }
    background_paint();

    sh.status_clock = pocketui_label(c, "--:--", POS_STYLE_CAPTION);
    sh.cluster = c;
}

/* The width text takes in label's font and tracking. */
static int32_t text_width(lv_obj_t *label, const char *text)
{
    lv_point_t p;

    lv_text_get_size(&p, text, lv_obj_get_style_text_font(label, LV_PART_MAIN),
                     lv_obj_get_style_text_letter_space(label, LV_PART_MAIN), 0, LV_COORD_MAX,
                     LV_TEXT_FLAG_NONE);
    return p.x;
}

/* The widest the cluster can be, worked out from its fonts rather than from
 * whatever it happens to show now: every chip state radio_chip_set() writes,
 * and the clock at its widest digits (or "--:--"). Rows under the cluster
 * keep clear of this box, so nothing moves when the radio goes from RX to
 * TX or the minute turns. */
static void cluster_reserve_compute(void)
{
    static const char *const states[] = { LV_SYMBOL_WIFI " RX", LV_SYMBOL_WIFI " TX",
                                          LV_SYMBOL_WIFI " OFF", LV_SYMBOL_WIFI " --",
                                          LV_SYMBOL_WIFI " ?" };
    const struct pos_display_geometry *g = pocketui_display_geometry();
    const struct pos_insets top = pos_display_bar_insets(g, POS_EDGE_TOP);
    int32_t chip = 0;
    int32_t clock;
    /* The theme's hairline, which the app capsule is drawn with and which
     * is never thinner than the environment's 1 px glass edge. */
    int32_t border = 2 * LV_MAX(pos_theme_current()->hairline_px, 1);
    char digits[8];
    char widest = '0';
    size_t k;

    for (k = 0; k < sizeof(states) / sizeof(states[0]); k++) {
        chip = LV_MAX(chip, text_width(sh.status_radio, states[k]));
    }
    chip += lv_obj_get_style_pad_left(sh.status_radio, LV_PART_MAIN) +
            lv_obj_get_style_pad_right(sh.status_radio, LV_PART_MAIN);
    /* The background mark, while there is one (DS §51): it is in the
     * cluster beside the chip, so the box the rows keep clear of has it too.
     * Only while it is shown - it comes and goes only when an app opens or
     * closes, and every screen laid out after that measures again here -
     * so no row gives up its room for a mark that is not there. */
    for (k = 0; k < POCKETOS_BACKGROUND_MAX; k++) {
        lv_obj_t *m = sh.status_bg[k];

        if (m && !lv_obj_has_flag(m, LV_OBJ_FLAG_HIDDEN)) {
            chip += POCKETOS_CHROME_CLUSTER_GAP + text_width(m, lv_label_get_text(m)) +
                    lv_obj_get_style_pad_left(m, LV_PART_MAIN) + lv_obj_get_style_pad_right(m, LV_PART_MAIN);
        }
    }
    for (k = 0; k < 10; k++) {
        char a[2] = { (char)('0' + k), '\0' };
        char b[2] = { widest, '\0' };

        if (text_width(sh.status_clock, a) > text_width(sh.status_clock, b)) {
            widest = (char)('0' + k);
        }
    }
    snprintf(digits, sizeof(digits), "%c%c:%c%c", widest, widest, widest, widest);
    clock = LV_MAX(text_width(sh.status_clock, digits), text_width(sh.status_clock, "--:--"));
    sh.cluster_reserve_app =
        chrome_cluster_box(g->width, top.right, chrome_cluster_width(chip, clock) + border);
    sh.cluster_reserve_env = chrome_cluster_box(g->width, top.right, chrome_cluster_width(chip, 0) + border);
}

/* ---- the DOORS environment (DS §31) ------------------------------------ *
 *
 * On the shell's own screens - the launcher, Controls, the lock - the home
 * photograph lies behind everything and the status cluster is glass on it,
 * as the launcher's panels are, with no clock, because each of those
 * screens shows the time large already. In an app the cluster is the
 * theme's. One function decides which, from what is in front.
 */
static void cluster_fit(void);

static void environment_apply(void)
{
    bool env = !sh.app || shell_lock_is_locked();

    /* The lock over a fullscreen app brings the cluster back (cluster_fit). */
    cluster_fit();

    lv_obj_remove_style(sh.cluster, pos_style(POS_STYLE_ENV_CLUSTER), 0);
    if (env) {
        pos_style_add(sh.cluster, POS_STYLE_ENV_CLUSTER, 0);
        lv_obj_add_flag(sh.status_clock, LV_OBJ_FLAG_HIDDEN);
        /* The chip alone, with the same air on both sides of it
         * (chrome_cluster_width). */
        lv_obj_set_style_pad_right(sh.cluster, POCKETOS_CHROME_CLUSTER_PAD_L, 0);
    } else {
        lv_obj_remove_flag(sh.status_clock, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_pad_right(sh.cluster, POCKETOS_CHROME_CLUSTER_PAD_R, 0);
    }
    if (sh.backdrop) {
        if (!sh.app && sh.home_bg) {
            lv_obj_remove_flag(sh.backdrop, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(sh.backdrop, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void obj_set_hidden(lv_obj_t *obj, bool hidden)
{
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

/* The hint lives in the app header (DS §36.1, as §30.8 had it under NONE):
 * kept here as text so a header built later - the next app's, or this one's
 * after a rotation - starts from what was last written. */
void pocketos_shell_set_status_hint(const char *text)
{
    snprintf(sh.status_hint, sizeof(sh.status_hint), "%s", text ? text : "");
    if (sh.header_hint) {
        lv_label_set_text(sh.header_hint, sh.status_hint);
        /* Beside an app's own toolbar (INTEGRATED) an empty hint takes no
         * room at all, not even the row's gap before it. */
        if (sh.nav == POCKETOS_NAV_INTEGRATED) {
            obj_set_hidden(sh.header_hint, sh.status_hint[0] == '\0');
        }
    }
}

/* The header's title: the page an app is on, or its name (app.h). */
void pocketos_shell_set_title(const char *title)
{
    if (!sh.header_title || !sh.app) {
        return;
    }
    lv_label_set_text(sh.header_title, title && title[0] ? title : sh.app->name);
}

/* ---- Power & Sleep, the time zone, the overlay (DS §52) ----------------- */

int pocketos_shell_screen_off_after(void)
{
    return shell_power_timeout(POWER_TIMER_SCREEN);
}

int pocketos_shell_set_screen_off_after(int seconds)
{
    return shell_power_set_timeout(POWER_TIMER_SCREEN, seconds);
}

int pocketos_shell_lock_after(void)
{
    return shell_power_timeout(POWER_TIMER_LOCK);
}

int pocketos_shell_set_lock_after(int seconds)
{
    return shell_power_set_timeout(POWER_TIMER_LOCK, seconds);
}

/* settings.conf: lock_screen=0 starts the shell open (a bench unit, a kiosk). */
#define LOCK_SETTING "lock_screen"

int pocketos_shell_lock_at_start(void)
{
    return strcmp(settings_get(LOCK_SETTING, "1"), "0") != 0;
}

int pocketos_shell_set_lock_at_start(int on)
{
    if (on != 0 && on != 1) {
        return -1;
    }
    if (settings_set(LOCK_SETTING, on ? "1" : "0") < 0) {
        LOG_WARN("lock at start %s not persisted to %s: %s", on ? "on" : "off", settings_path(), strerror(errno));
        return -1;
    }
    LOG_INFO("lock at start: %s", on ? "on" : "off");
    return 0;
}

/* The zone in force: the stored one when it is one of the table's, else UTC
 * - which is what an image with no zone database has always shown. */
const char *pocketos_shell_timezone(void)
{
    const struct tz_zone *z = tz_zone_find(settings_get(TZ_SETTING, NULL));

    return z ? z->id : TZ_DEFAULT_ID;
}

/* Called once at start, before the first clock reading. A name that is not
 * one of ours leaves the environment as it was (UTC), and says so. */
static void timezone_restore(void)
{
    const char *stored = settings_get(TZ_SETTING, NULL);
    const struct tz_zone *z = tz_zone_find(stored);

    if (!stored) {
        LOG_INFO("time zone: none stored, local time is UTC");
        return;
    }
    if (!z) {
        LOG_WARN("time zone: stored %s=%s is not a zone this build knows, local time is UTC", TZ_SETTING, stored);
        return;
    }
    if (tz_zone_apply(z) < 0) {
        LOG_WARN("time zone: %s could not be applied: %s", z->id, strerror(errno));
        return;
    }
    LOG_INFO("time zone: %s", z->id);
}

int pocketos_shell_set_timezone(const char *id)
{
    const struct tz_zone *z = tz_zone_find(id);

    if (!z) {
        return -1;
    }
    /* Stored first: a zone that could not be kept is not applied either, so
     * the running clock never disagrees with what the next start will do. */
    if (settings_set(TZ_SETTING, z->id) < 0) {
        LOG_WARN("time zone %s not persisted to %s: %s", z->id, settings_path(), strerror(errno));
        return -1;
    }
    if (tz_zone_apply(z) < 0) {
        LOG_WARN("time zone %s stored but not applied: %s", z->id, strerror(errno));
        return -1;
    }
    LOG_INFO("time zone: %s", z->id);
    /* The clocks on screen take it at the next tick, within a second: the
     * tick is the clock runtime's one stepper (on_tick), and a second
     * stepper here could fire an alarm twice. */
    if (sh.server) {
        cJSON *data = cJSON_CreateObject();

        cJSON_AddStringToObject(data, "zone", z->id);
        pocketipc_server_broadcast(sh.server, pocketipc_event("shell.timezone", data));
    }
    return 0;
}

void pocketos_shell_notify(const struct pocketos_notice *notice)
{
    shell_notice_post(notice);
}

int pocketos_shell_debug_overlay(void)
{
    return shell_overlay_enabled() ? 1 : 0;
}

int pocketos_shell_set_debug_overlay(int on)
{
    if (on != 0 && on != 1) {
        return -1;
    }
    return shell_overlay_set_enabled(on == 1);
}

/* An alarm ringing, or an app that plays or watches: the screen stays on and
 * the lock stays up while one of them is in front (DS §52.4). By id, from
 * this table, so the apps themselves do not change. PacketShark and Wave for
 * privacy: screen-off is not sleep here, so a capture, or Wave's microphone
 * (it listens for as long as it is open), would go on behind a dark panel
 * with nothing on screen saying so (ADR-016 rule 14). The power key is the
 * other way to a dark panel: it asks the open app (app.h screen_off). */
static const char *const awake_apps[] = { "video", "camera", "vision", "deskbuddy", "packetshark", "wave" };

/* The open app lets the timer put the screen out though it is one of them. */
static bool let_dark;

void pocketos_shell_let_dark(bool let)
{
    let_dark = let && sh.app;
}

static bool power_hold(void)
{
    size_t k;

    if (shell_alarm_visible()) {
        return true;
    }
    if (let_dark) {
        return false; /* the open app said so (app.h pocketos_shell_let_dark) */
    }
    for (k = 0; sh.app && k < sizeof(awake_apps) / sizeof(awake_apps[0]); k++) {
        if (strcmp(sh.app->id, awake_apps[k]) == 0) {
            return true;
        }
    }
    return false;
}

static bool power_locked(void)
{
    return shell_lock_is_locked();
}

static void power_lock(const char *why)
{
    shell_lock_engage(why);
}

static bool power_urgent(void)
{
    return shell_alarm_visible() != 0;
}

/* The open app hears that the screen is back (app.h screen_on): on the next
 * timer pass, as the touch that woke it may still be in its event. Only the
 * app that was open then; one opened since was not under the cover. */
static void screen_on_requested(void *user)
{
    if (sh.app && sh.app == (const struct pocketos_app *)user && sh.app->screen_on && !shell_power_screen_off()) {
        sh.app->screen_on(sh.app_priv);
    }
}

static void live_woke(void *user)
{
    (void)user;
    if (!shell_power_screen_off()) {
        shell_live_woke();
    }
}

static void power_woke(void)
{
    /* Work behind another screen says first that it runs, or that it ended
     * (ADR-016 amendment 11, rule 78). */
    lv_async_call_cancel(live_woke, NULL);
    lv_async_call(live_woke, NULL);
    if (sh.app && sh.app->screen_on) {
        lv_async_call_cancel(screen_on_requested, (void *)sh.app);
        lv_async_call(screen_on_requested, (void *)sh.app);
    }
}

/* A notice that is only to be read: a tap puts it away and opens nothing. */
static void notice_read(void *user)
{
    (void)user;
}

/* The board's two keys (shell_evkey.h): the power key here, the BOOT key
 * with the hardware actions further down. */
static struct shell_evkey power_key_dev = SHELL_EVKEY_INIT;
static struct shell_evkey back_key_dev = SHELL_EVKEY_INIT;

/* ---- the power key (shell_evkey.h, shell_power_menu.h) ------------------ *
 *
 * A short press: the open power menu closes; a dark screen wakes; a lit one
 * goes dark - the same cover as Screen off after, and the lock left to Lock
 * after, which keeps counting under it, so a lock that is up stays up and
 * one that is not comes down when its setting says. While an alarm rings the
 * screen stays on: the alarm is stopped on its own panel. It also stays on
 * when the open app says why it must (app.h screen_off).
 *
 * A hold of about a second: the screen wakes if it was dark, and the power
 * menu opens over whatever is there, the lock included, which it leaves as
 * it is. The release that ends the hold does nothing.
 */
#define SCREEN_STAYS "The screen stays on"

static void on_power_short(void)
{
    const char *stays;

    if (shell_power_menu_visible()) {
        shell_power_menu_close("power key");
        return;
    }
    if (shell_power_screen_off()) {
        shell_power_wake("power key");
        return;
    }
    if (shell_alarm_visible()) {
        LOG_INFO("power key: an alarm is ringing; the screen stays on");
        return;
    }
    stays = sh.app && sh.app->screen_off ? sh.app->screen_off(sh.app_priv) : NULL;
    if (stays) {
        LOG_INFO("power key: %s keeps the screen on: %s", sh.app->id, stays);
        /* A second press while it is said does not queue it again. */
        if (!shell_notice_visible() || strcmp(shell_notice_title(), SCREEN_STAYS) != 0) {
            struct pocketos_notice n = { .app_id = sh.app->id, .source = sh.app->name, .title = SCREEN_STAYS,
                                         .body = stays, .accent = -1, .on_open = notice_read };

            shell_notice_post(&n);
        }
        return;
    }
    shell_power_off_now("power key");
}

static void on_power_long(void)
{
    shell_power_wake("power key");
    shell_power_activity();
    shell_power_menu_open();
}

int pocketos_shell_reduced_motion(void)
{
    const char *v = settings_get("reduced_motion", "0");

    return strcmp(v, "1") == 0 || strcmp(v, "true") == 0;
}

/* The date, from the reading the tick above already took, so an app does not
 * read a clock of its own (app.h). The validity rule is PocketClock's and is
 * not repeated here: below CLOCK_WALL_VALID_FROM the wall clock is not a
 * time, and -1 says so rather than letting the epoch be drawn as a date. */
int64_t pocketos_shell_system_day(void)
{
    const struct clock_wall *w = &clock_runtime_now()->wall;

    return w->valid ? w->day : -1;
}

/* ---- display brightness (docs/hardware/DISPLAY_BRIGHTNESS.md) ----------- *
 *
 * The shell owns the panel, so it owns the panel's brightness too: one probe
 * at start, one writer, and Settings asks here rather than touching sysfs
 * itself. The simulator build can point the probe at a fake sysfs tree for
 * the tests; the K230 build is compiled without that and always reads /sys.
 */

static const char *sysfs_root(void)
{
#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
    const char *root = getenv("POCKETOS_TEST_SYSFS_ROOT");

    if (root && root[0]) {
        return root;
    }
#endif
    return "/sys";
}

int pocketos_shell_brightness_get(void)
{
    return brightness_get_percent(&sh.brightness);
}

int pocketos_shell_brightness_set(int percent)
{
    char value[12];
    int applied = brightness_set_percent(&sh.brightness, percent);

    if (applied < 0) {
        if (sh.brightness.supported) {
            LOG_WARN("brightness %d%% not applied to %s: %s", percent, sh.brightness.name,
                     strerror(errno));
        }
        return -1;
    }
    /* Only a level the panel accepted is remembered, so a failed write cannot
     * leave a value in the store that the next boot would try again. */
    snprintf(value, sizeof(value), "%d", applied);
    if (settings_set(BRIGHTNESS_SETTING, value) < 0) {
        LOG_WARN("brightness %d%% applied but not persisted to %s: %s", applied,
                 settings_path(), strerror(errno));
    }
    LOG_INFO("brightness %d%%", applied);
    return applied;
}

/* ---- system volume (volume.h) ------------------------------------------- */

int pocketos_shell_volume_get(void)
{
    return sh.volume.percent;
}

int pocketos_shell_volume_muted(void)
{
    return sh.volume.muted;
}

int pocketos_shell_volume_effective(void)
{
    return volume_effective(&sh.volume);
}

int pocketos_shell_volume_available(void)
{
    return volume_output_present("/proc");
}

/* Stored first, applied second, like settings_set() itself: a level the store
 * refused is not the level the shell plays at either. -1 tells every caller
 * that nothing changed, and that has to be true of the runtime value too -
 * otherwise sound would play at a level the next start does not restore, and
 * Controls would redraw a slider at a level the store never took. */
int pocketos_shell_volume_set(int percent)
{
    char value[12];

    if (percent < VOLUME_MIN_PCT || percent > VOLUME_MAX_PCT || percent % VOLUME_STEP_PCT != 0) {
        return -1;
    }
    snprintf(value, sizeof(value), "%d", percent);
    if (settings_set(VOLUME_SETTING, value) < 0) {
        LOG_WARN("volume %d%% not stored to %s (%s); staying at %d%%", percent, settings_path(),
                 strerror(errno), sh.volume.percent);
        return -1;
    }
    sh.volume.percent = percent;
    LOG_INFO("volume %d%%", percent);
    return 0;
}

int pocketos_shell_volume_set_muted(int muted)
{
    if (muted != 0 && muted != 1) {
        return -1;
    }
    if (settings_set(VOLUME_MUTED_SETTING, muted ? "1" : "0") < 0) {
        LOG_WARN("volume not %s: not stored to %s (%s)", muted ? "muted" : "unmuted",
                 settings_path(), strerror(errno));
        return -1;
    }
    sh.volume.muted = muted;
    LOG_INFO("volume %s", muted ? "muted" : "unmuted");
    return 0;
}

static void volume_restore(void)
{
    int bad = volume_load(&sh.volume, settings_get(VOLUME_SETTING, NULL),
                          settings_get(VOLUME_MUTED_SETTING, NULL));

    if (bad & 1) {
        LOG_WARN("volume: stored %s=%s is not %d..%d in steps of %d, using %d%%", VOLUME_SETTING,
                 settings_get(VOLUME_SETTING, ""), VOLUME_MIN_PCT, VOLUME_MAX_PCT, VOLUME_STEP_PCT,
                 VOLUME_DEFAULT_PCT);
    }
    if (bad & 2) {
        LOG_WARN("volume: stored %s=%s is not 0 or 1, not muted", VOLUME_MUTED_SETTING,
                 settings_get(VOLUME_MUTED_SETTING, ""));
    }
    LOG_INFO("volume: %d%%%s%s", sh.volume.percent, sh.volume.muted ? ", muted" : "",
             volume_output_present("/proc") ? "" : " (no sound card)");
}

/* Called once, after the settings are loaded and before the first frame. A
 * stored value is applied only when it is one this code could have written;
 * anything else is logged and left alone, like a rejected theme (DS §8), and
 * the panel keeps the level it booted with. */
static void brightness_restore(void)
{
    const char *stored;
    int pct;

    if (brightness_probe(&sh.brightness, sysfs_root()) != 0) {
        LOG_INFO("brightness: no backlight device, control unavailable");
        return;
    }
    stored = settings_get(BRIGHTNESS_SETTING, NULL);
    if (!stored) {
        LOG_INFO("brightness: %s, %d%% (nothing stored, left as booted)", sh.brightness.name,
                 brightness_get_percent(&sh.brightness));
        return;
    }
    if (brightness_parse_setting(stored, &pct) < 0) {
        LOG_WARN("brightness: stored %s=%s is not %d..%d, left as booted", BRIGHTNESS_SETTING,
                 stored, BRIGHTNESS_MIN_PCT, BRIGHTNESS_MAX_PCT);
        return;
    }
    if (brightness_set_percent(&sh.brightness, pct) < 0) {
        LOG_WARN("brightness: stored %d%% not applied to %s: %s", pct, sh.brightness.name,
                 strerror(errno));
        return;
    }
    LOG_INFO("brightness: %s restored to %d%%", sh.brightness.name, pct);
}

/* ---- display orientation (shell_display.h) ------------------------------ *
 *
 * One orientation per shell run, decided before the display existed. What
 * changes it while the shell runs is the stored mode (Settings,
 * shell.rotation) or the keyboard being attached or removed, and since the
 * display is rotated when it is opened (shell_display.h), applying either
 * means opening it again: the shell re-executes itself in place, keeping its
 * pid, so the supervisor sees no exit and the OS is never restarted.
 *
 * Two things keep that from becoming a loop or a flicker. The keyboard is
 * probed before the display is opened, so a boot with the base attached opens
 * landscape once instead of correcting itself afterwards; and a change waits
 * out a settle window here, on top of the debounce in kbd_presence, so a
 * connector making and breaking contact costs nothing.
 *
 * The restart closes the open app, so an app holding work only in memory (a
 * capture's packets) may hold a turn off (app.h pocketos_shell_hold_turn).
 * The turn is settled exactly as above and then waits (turn_waiting) rather
 * than restarting; it is applied, once, when the hold ends, and dropped if
 * the mode or the keyboard puts the orientation back first. Nothing about
 * the settle window changes, so a held turn cannot loop or flicker either:
 * at most one wait per settled change, and one restart when it ends.
 */

/* Long enough that a mode tapped twice in Settings, or a base board finding
 * its contacts, resolves before anything is applied; short enough that the
 * screen turns while the hand is still on the device. */
#define ROTATE_SETTLE_MS 800

/* The mark restart_in_place leaves for the shell it becomes (main). Its value
 * is the lock as the restart found it, so the next run puts it back exactly:
 * RESUME_LOCKED or RESUME_OPEN. Anything else - an empty mark, or "1" from a
 * build before the value meant anything - is not a continuation the shell can
 * vouch for, and starts as a cold start does. */
#define RESUME_ENV "DOORS_SHELL_RESUMED"
/* And the launcher folder that was open, if one was (home.h): the restart
 * is the same session turning round, so it comes back to the same page. */
#define RESUME_FOLDER_ENV "DOORS_LAUNCHER_FOLDER"
#define RESUME_LOCKED "locked"
#define RESUME_OPEN "open"
/* And the app to open again, when the restart was an app's turn: one that
 * runs in portrait only opened in landscape (it opens once the display has
 * turned), or the app open as such an app closed. Any other restart comes
 * back to the launcher, as it always did. */
#define RESUME_APP_ENV "DOORS_SHELL_APP"
/* LOCK_SETTING (lock_screen=0 starts the shell open) is with Power & Sleep. */

/* An app's own turn (app.h `orientation`) has nothing to settle: the tap
 * that opened or left the app is the whole of the change, so it is applied
 * on the next timer pass. Still a timer, so that leaving such an app and
 * opening it again inside one pass (a text size change re-creating it)
 * cancels the turn instead of making it. */
#define ROTATE_APP_MS 0

static bool restart_pending;
static lv_timer_t *rotate_timer;
static char **shell_argv;
/* The app the restart being applied is for (RESUME_APP_ENV): turn_app, one
 * that runs in portrait only and waits for the display to turn before it is
 * created; or, with app_turn, the app open when the restart goes. */
static const struct pocketos_app *turn_app;
static bool app_turn;
/* The app this run was started for by such a restart. It never turns the
 * display again in this run: if the display did not come back in portrait
 * (a backend that could not open it there), the app opens as it is rather
 * than asking for the same restart over and over. */
static const struct pocketos_app *turned_for;
/* The open app holds turns off (app.h pocketos_shell_hold_turn), and a
 * settled turn waits for it to let go. Both end as the app closes;
 * turn_closing makes a call from its destroy() a no-op. */
static bool turn_hold;
static bool turn_waiting;
static bool turn_closing;
/* A turn that waited was let go: its restart comes back in the app open
 * when it goes (none after Home), as an app's own turn does. */
static bool turn_resume;

_Static_assert((int)POCKETOS_ROTATION_AUTOMATIC == (int)ORIENTATION_AUTOMATIC &&
                   (int)POCKETOS_ROTATION_PORTRAIT == (int)ORIENTATION_PORTRAIT &&
                   (int)POCKETOS_ROTATION_LANDSCAPE == (int)ORIENTATION_LANDSCAPE,
               "app.h rotation modes are orientation.h's");
_Static_assert((int)POCKETOS_KEYBOARD_UNKNOWN == (int)KBD_PRESENCE_UNKNOWN &&
                   (int)POCKETOS_KEYBOARD_ABSENT == (int)KBD_PRESENCE_ABSENT &&
                   (int)POCKETOS_KEYBOARD_PRESENT == (int)KBD_PRESENCE_PRESENT,
               "app.h keyboard states are kbd_presence.h's");

static bool is_landscape(enum pos_rotation r)
{
    return pos_rotation_is_landscape_of(r, sh.display.panel.width, sh.display.panel.height);
}

void pocketos_shell_orientation(struct pocketos_orientation *out)
{
    enum pos_rotation next = shell_display_next_rotation(&sh.display);
    bool valid;

    out->mode = (enum pocketos_rotation_mode)orientation_mode_from_setting(
        settings_get(ORIENTATION_SETTING, NULL), &valid);
    out->mode_valid = valid;
    out->landscape = is_landscape(sh.display.geometry.rotation);
    out->next_landscape = is_landscape(next);
    out->applying = next != sh.display.geometry.rotation;
    out->keyboard = (enum pocketos_keyboard)kbd_presence_get();
    out->external = sh.display.external;
    out->hold_rotation = pos_rotation_degrees(shell_display_hold_rotation(&sh.display));
    out->hold_landscape = shell_display_hold_landscape(&sh.display);
}

static void rotation_to_json(cJSON *o)
{
    struct pocketos_orientation now;
    enum pos_rotation next = shell_display_next_rotation(&sh.display);

    pocketos_shell_orientation(&now);
    cJSON_AddStringToObject(o, "rotation_mode", orientation_mode_name((enum orientation_mode)now.mode));
    cJSON_AddBoolToObject(o, "rotation_mode_valid", now.mode_valid);
    cJSON_AddNumberToObject(o, "rotation", pos_rotation_degrees(sh.display.geometry.rotation));
    cJSON_AddStringToObject(o, "orientation", now.landscape ? "landscape" : "portrait");
    cJSON_AddNumberToObject(o, "next_rotation", pos_rotation_degrees(next));
    cJSON_AddStringToObject(o, "next_orientation", now.next_landscape ? "landscape" : "portrait");
    cJSON_AddBoolToObject(o, "applying", now.applying);
    cJSON_AddStringToObject(o, "keyboard", kbd_presence_name(kbd_presence_get()));
    cJSON_AddBoolToObject(o, "bench_override", sh.display.bench_override);
    cJSON_AddBoolToObject(o, "external", now.external);
    cJSON_AddNumberToObject(o, "hold_rotation", now.hold_rotation);
    if (sh.display.portrait_app) {
        cJSON_AddStringToObject(o, "portrait_app", sh.display.portrait_app);
    } else {
        cJSON_AddNullToObject(o, "portrait_app");
    }
    /* The open app holds turns off, and one waits for it (app.h). */
    cJSON_AddBoolToObject(o, "turn_hold", turn_hold);
    cJSON_AddBoolToObject(o, "turn_waiting", turn_waiting);
}

static void announce_rotation(void);

/* A turn that waited for the open app is not wanted any more (the
 * orientation was put back): it is dropped, and said. */
static void turn_drop(const char *why)
{
    turn_resume = false;
    if (!turn_waiting) {
        return;
    }
    turn_waiting = false;
    LOG_INFO("display: %s puts the orientation back to rotation %d; the turn that waited is dropped", why,
             pos_rotation_degrees(sh.display.geometry.rotation));
    announce_rotation();
}

static void rotate_settled(lv_timer_t *timer)
{
    enum pos_rotation next = shell_display_next_rotation(&sh.display);

    (void)timer;
    lv_timer_delete(rotate_timer);
    rotate_timer = NULL;
    if (next == sh.display.geometry.rotation) {
        LOG_INFO("display: rotation %d again before it was applied; the shell stays up",
                 pos_rotation_degrees(next));
        app_turn = false;
        turn_drop("the settle window");
        return;
    }
    /* Settled, and held off by the open app (pocketos_shell_hold_turn): it
     * waits for the app to let go. An app's own turn is never held. */
    if ((turn_hold && !turn_app && !app_turn) || (shell_live_active() && !turn_app)) {
        if (!turn_waiting) {
            turn_waiting = true;
            LOG_INFO("display: rotation %d waits: %s holds the display while its work is in memory",
                     pos_rotation_degrees(next),
                     shell_live_active() ? shell_live_label() : sh.app ? sh.app->id : "the open app");
            announce_rotation();
            if (shell_live_active()) {
                /* Work with no screen of its own to say it on (ADR-016
                 * amendment 11, rule 79). */
                struct pocketos_notice n = { .app_id = "", .source = "DOORS", .title = "The screen turns later",
                                             .body = "It turns when what runs in the background has ended.",
                                             .accent = -1, .on_open = notice_read };

                shell_notice_post(&n);
            }
        }
        app_turn = false; /* let go, it comes back in the app open then (turn_let_go) */
        return;
    }
    if (turn_resume) {
        /* A turn that waited comes back in the app open now (app.h). */
        turn_resume = false;
        app_turn = true;
    }
    restart_pending = true;
}

/* Apply what the policy now says, unless it is already what this run is
 * showing. Every caller goes through here, so there is one settle window and
 * one restart however many times the mode, the keyboard or the open app
 * changes inside it. settle_ms: ROTATE_SETTLE_MS, or ROTATE_APP_MS for an
 * app's own turn; a window already running is kept as it is. */
static void rotation_apply_soon(const char *why, uint32_t settle_ms)
{
    enum pos_rotation next = shell_display_next_rotation(&sh.display);

    if (restart_pending) {
        return;
    }
    if (next == sh.display.geometry.rotation) {
        if (rotate_timer) {
            lv_timer_delete(rotate_timer);
            rotate_timer = NULL;
            LOG_INFO("display: %s puts the orientation back to rotation %d; nothing to apply", why,
                     pos_rotation_degrees(next));
        }
        app_turn = false;
        turn_drop(why);
        return;
    }
    if (rotate_timer) {
        return;
    }
    rotate_timer = lv_timer_create(rotate_settled, settle_ms, NULL);
    if (!rotate_timer) {
        LOG_WARN("display: no timer to apply rotation %d; it applies at the next start",
                 pos_rotation_degrees(next));
        return;
    }
    LOG_INFO("display: %s asks for rotation %d; applying it in %d ms", why, pos_rotation_degrees(next),
             (int)settle_ms);
}

/* The open app's say in the orientation (app.h `orientation`): one that runs
 * in portrait only holds the display there while it is open; anything else,
 * or no app, gives the mode and the keyboard their say back. The stored mode
 * is never written. Called as an app opens (with it) and as one closes (with
 * NULL); a change of hold is applied at once, through the one path. */
static void orientation_follow(const struct pocketos_app *app)
{
    const char *hold = app && app->orientation == POCKETOS_APP_ORIENTATION_PORTRAIT ? app->id : NULL;
    const char *was = sh.display.portrait_app;
    char why[64];

    if (hold == was) {
        return;
    }
    sh.display.portrait_app = hold;
    if (stop_requested) {
        return; /* the shell is stopping, not turning */
    }
    if (hold) {
        snprintf(why, sizeof(why), "%s, which runs in portrait only,", hold);
    } else {
        snprintf(why, sizeof(why), "%s closing", was);
    }
    if (shell_display_next_rotation(&sh.display) != sh.display.geometry.rotation) {
        app_turn = true;
    }
    rotation_apply_soon(why, ROTATE_APP_MS);
}

static void announce_rotation(void)
{
    cJSON *data;

    if (!sh.server) {
        return;
    }
    data = cJSON_CreateObject();
    rotation_to_json(data);
    pocketipc_server_broadcast(sh.server, pocketipc_event("shell.rotation", data));
}

int pocketos_shell_set_rotation_mode(enum pocketos_rotation_mode mode)
{
    enum pos_rotation next;

    if (mode != POCKETOS_ROTATION_AUTOMATIC && mode != POCKETOS_ROTATION_PORTRAIT &&
        mode != POCKETOS_ROTATION_LANDSCAPE) {
        return -1;
    }
    if (settings_set(ORIENTATION_SETTING, orientation_mode_name((enum orientation_mode)mode)) < 0) {
        LOG_WARN("rotation mode %s not persisted to %s: %s", orientation_mode_name((enum orientation_mode)mode),
                 settings_path(), strerror(errno));
        return -1;
    }
    next = shell_display_next_rotation(&sh.display);
    LOG_INFO("rotation mode %s stored: rotation %d", orientation_mode_name((enum orientation_mode)mode),
             pos_rotation_degrees(next));
    announce_rotation();
    rotation_apply_soon("Settings", ROTATE_SETTLE_MS);
    return 0;
}

/* The keyboard was attached or removed (shell_kbd.c), or detection stopped
 * being able to tell. In Automatic that changes the orientation; in a forced
 * mode orientation_resolve ignores it, so rotation_apply_soon finds nothing
 * to do and the display is left alone. */
static void on_keyboard_presence(enum kbd_presence now, void *user)
{
    char why[48];

    (void)user;
    LOG_INFO("keyboard %s: rotation %d", kbd_presence_name(now),
             pos_rotation_degrees(shell_display_next_rotation(&sh.display)));
    announce_rotation();
    snprintf(why, sizeof(why), "the keyboard being %s", kbd_presence_name(now));
    rotation_apply_soon(why, ROTATE_SETTLE_MS);
}

/* The hold on turns ended (the app let go, or closed): a turn that waited
 * is applied on the next timer pass - it was settled before it waited - and
 * comes back in the app open then (turn_resume). */
static void turn_let_go(const char *who)
{
    char why[64];

    if (!turn_waiting || turn_hold || shell_live_active()) {
        return; /* nothing waits, or something else still holds it */
    }
    turn_waiting = false;
    announce_rotation();
    if (stop_requested) {
        return; /* the shell is stopping, not turning */
    }
    turn_resume = true;
    snprintf(why, sizeof(why), "%s letting go of the display", who);
    rotation_apply_soon(why, ROTATE_APP_MS);
}

void pocketos_shell_hold_turn(bool hold)
{
    if (!sh.app || turn_closing || hold == turn_hold) {
        return; /* only the open app holds, and not on its way out (app_close) */
    }
    turn_hold = hold;
    LOG_INFO("display: %s %s", sh.app->id,
             hold ? "holds turns of the display off while its work is in memory" : "lets turns of the display go");
    if (!hold) {
        turn_let_go(sh.app->id);
    }
}

bool pocketos_shell_set_live(const struct pocketos_live *live)
{
    return shell_live_set(live);
}

void pocketos_shell_live_ended(const char *app_id, const char *title, const char *body)
{
    shell_live_ended(app_id, title, body);
}

bool pocketos_shell_live_line(char *buf, size_t n)
{
    return shell_live_line(buf, n);
}

static void live_let_go(void)
{
    turn_let_go(sh.app ? sh.app->id : "the background");
}

/* The mark's OPEN: outside the tap that asked, as every other opening. */
static void live_open(const char *id)
{
    (void)pocketos_shell_open_app(id);
}

bool pocketos_shell_turn_waiting(void)
{
    return turn_waiting;
}

/* ---- the one touch keyboard (DS §17.3, §17.4) -------------------------- *
 *
 * The shell owns it so that there is exactly one, and so that an app cannot
 * reach past the stream to a keyboard of its own. Showing it takes the
 * sheet's height off the content area, which is where every app's body
 * lives, so an editor above it keeps a usable height without any app having
 * to know the keyboard's geometry.
 */

/* The content area: below whatever chrome is in force, above whatever is
 * reserved at the foot - the keyboard sheet while it is shown, nothing
 * otherwise. One function for both edges (chrome_content_box), so the box
 * reaches the keyboard exactly while it is up and reaches the foot again
 * when it hides, under FULL, COMPACT and NONE alike: a constant bar
 * subtracted here would leave a dead strip under every chrome but FULL. */
static void content_box(int32_t reserve_bottom)
{
    struct chrome_box b = chrome_content_box(sh.chrome, pocketui_display_geometry()->height,
                                             reserve_bottom);

    lv_obj_set_y(sh.content, b.y);
    lv_obj_set_height(sh.content, b.height);
    /* The debug overlay sits at the content's foot: above the keyboard while
     * it is up. */
    if (shell_overlay_enabled()) {
        lv_obj_update_layout(sh.content);
        shell_overlay_place();
    }
}

static void on_keyboard_done(void *user)
{
    (void)user;
    if (sh.kb_done_cb) {
        sh.kb_done_cb(sh.kb_done_user);
    }
}

void pocketos_shell_keyboard_show(enum pocketos_kb_return ret,
                                  void (*on_done)(void *user), void *user)
{
    /* An alert owns the panel exclusively while it is up (DS §18.5, §18.8).
     * An app asking for the keyboard here is not misbehaving - it cannot see
     * that an alert exists, and must not be able to - so the request is
     * refused rather than reported. Hiding is never refused. */
    if (!sh.keyboard || !pocketos_shell_keyboard_may_show()) {
        return;
    }
    /* Nor while the lock covers the app: the sheet raises itself to the
     * foreground and would lie over the lock, taking the touches it is
     * there to keep off the app (DS §31.4). */
    if (shell_lock_is_locked()) {
        return;
    }
    sh.kb_done_cb = on_done;
    sh.kb_done_user = user;
    pos_keyboard_set_return(sh.keyboard, ret == POCKETOS_KB_NEWLINE ? POS_KB_RETURN_NEWLINE
                                                                    : POS_KB_RETURN_DONE);
    content_box(POS_KB_H);
    /* Shown again, for whichever field: an offer was for the field it was
     * made for (pocketos_shell_keyboard_offer_shift). */
    (void)pos_keyboard_offer_shift(sh.keyboard, false);
    pos_keyboard_show(sh.keyboard);
}

void pocketos_shell_keyboard_hide(void)
{
    if (!sh.keyboard) {
        return;
    }
    (void)pos_keyboard_offer_shift(sh.keyboard, false);
    pos_keyboard_hide(sh.keyboard);
    content_box(0);
    sh.kb_done_cb = NULL;
    sh.kb_done_user = NULL;
}

int pocketos_shell_keyboard_visible(void)
{
    return sh.keyboard && pos_keyboard_is_shown(sh.keyboard);
}

int pocketos_shell_keyboard_offer_shift(int on)
{
    /* Only to a keyboard that is up: an offer on a hidden sheet would wait
     * there for whichever field shows it next. */
    if (!pocketos_shell_keyboard_visible()) {
        return 0;
    }
    return pos_keyboard_offer_shift(sh.keyboard, on != 0) ? 1 : 0;
}

int pocketos_shell_hw_keyboard_offer_capital(int on)
{
    return shell_kbd_offer_capital(on);
}

int pocketos_shell_hw_keyboard_capital_pending(void)
{
    return shell_kbd_capital_pending();
}

/* ---- status chrome (DS §30, §36, chrome.h) ------------------------------ *
 *
 * The shell owns the cluster and everything that follows from it: the
 * content area, the box the rows under it keep clear of, the keyboard
 * reserve. An app declares a policy and is created under the result; it
 * never learns a number and never touches the cluster. Resolved before
 * create() runs, so the body an app is created in is its final one and its
 * first layout pass is its only one.
 */

_Static_assert(POCKETUI_HEADER_H == POCKETOS_NAV_HEADER_H && POCKETUI_PAD == POCKETOS_NAV_PAD &&
                   POCKETUI_BODY_PAD_TOP == POCKETOS_NAV_BODY_PAD_TOP &&
                   POCKETUI_TOUCH_MIN == POCKETOS_NAV_TOUCH_MIN,
               "chrome.h's navigation numbers are pocketui.h's (DS 7)");
_Static_assert(POCKETUI_PAD == POCKETOS_CHROME_EDGE_MIN,
               "the cluster keeps the side margin the app header keeps");

/* The radio chip's height and padding, from the line height of the font it
 * draws in (chrome_chip_box, DS §36.1): its text centred in 32 px, never
 * clipped. The same under every chrome, so set once. */
static void status_chip_fit(void)
{
    const lv_font_t *font = lv_obj_get_style_text_font(sh.status_radio, LV_PART_MAIN);
    struct chrome_chip c = chrome_chip_box(lv_font_get_line_height(font));

    lv_obj_set_style_height(sh.status_radio, c.height, 0);
    lv_obj_set_style_pad_top(sh.status_radio, c.pad_top, 0);
    lv_obj_set_style_pad_bottom(sh.status_radio, c.pad_bottom, 0);
    for (int i = 0; i < POCKETOS_BACKGROUND_MAX && sh.status_bg[i]; i++) {
        /* The radio chip's height, the mark's own type centred in it. */
        lv_obj_t *m = sh.status_bg[i];
        int32_t spare = c.height - lv_font_get_line_height(lv_obj_get_style_text_font(m, LV_PART_MAIN));

        lv_obj_set_style_height(m, c.height, 0);
        lv_obj_set_style_pad_top(m, spare > 0 ? spare / 2 : 0, 0);
        lv_obj_set_style_pad_bottom(m, spare > 0 ? spare - spare / 2 : 0, 0);
    }
}

/* Show the cluster as the chrome in force says. The one exception is the
 * lock over a fullscreen (NONE) app: the lock lies under the cluster and
 * shows its chip, so while it is engaged the cluster comes back - the lock
 * looks exactly as it does over any other app (DS §31.4). Only the cluster:
 * the content area underneath is the same under every chrome, so the app
 * does not move while locked. It goes again as soon as the opening lock
 * starts to show the app through it (shell_lock_is_revealing), not when the
 * fade has ended: a fullscreen app is never seen with the cluster over it. */
static void cluster_fit(void)
{
    bool shown = sh.chrome != POCKETOS_CHROME_NONE ||
                 (shell_lock_is_locked() && !shell_lock_is_revealing());

    if (shown) {
        lv_obj_remove_flag(sh.cluster, LV_OBJ_FLAG_HIDDEN);
    } else {
        /* Hidden, not deleted: the clock and the chip keep being written
         * (status_update) and keep their state for the next screen that
         * shows them. */
        lv_obj_add_flag(sh.cluster, LV_OBJ_FLAG_HIDDEN);
    }
    sh.cluster_shown = shown;
}

static void chrome_apply(enum pocketos_chrome effective, const char *what)
{
    struct chrome_box b;

    sh.chrome = effective;
    /* Measured again here rather than once: a display mode can change the
     * hairline, and every screen is laid out after its chrome is applied. */
    cluster_reserve_compute();
    cluster_fit();
    content_box(pocketos_shell_keyboard_visible() ? POS_KB_H : 0);
    b = chrome_content_box(effective, pocketui_display_geometry()->height, 0);
    LOG_INFO("chrome: %s, content from y %d, cluster %s, for %s", chrome_name(effective), (int)b.y,
             sh.cluster_shown ? "shown" : "hidden", what);
}

/* What the app declared - or, in the simulator only, what a test asked for.
 * The hook is how NONE and an explicit CLUSTER are exercised in the running
 * shell on apps that declare otherwise (tests/chrome_shell_test.sh); the
 * panel's build has no such environment and compiles it out. */
static enum pocketos_chrome declared_chrome(const struct pocketos_app *app)
{
#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
    const char *forced = getenv("POCKETOS_TEST_CHROME");

    if (forced && forced[0]) {
        if (strcmp(forced, "cluster") == 0) {
            return POCKETOS_CHROME_CLUSTER;
        }
        if (strcmp(forced, "none") == 0) {
            return POCKETOS_CHROME_NONE;
        }
        LOG_WARN("test hook: chrome '%s' is not cluster or none; ignored", forced);
    }
#endif
    return app->chrome;
}

/* The body's padding under a navigation mode (chrome_nav_body_pad). */
static void body_pad_apply(lv_obj_t *body, enum pocketos_nav nav)
{
    struct chrome_pad p = chrome_nav_body_pad(nav);

    lv_obj_set_style_pad_left(body, p.left, 0);
    lv_obj_set_style_pad_top(body, p.top, 0);
    lv_obj_set_style_pad_right(body, p.right, 0);
    lv_obj_set_style_pad_bottom(body, p.bottom, 0);
}

/* Reuse the same chrome and body as app_open; keep header objects alive so
 * returning to a menu restores its back slab without moving keyboard focus. */
void pocketos_shell_set_fullscreen(bool fullscreen)
{
    if (!sh.app || !sh.app_body || sh.app_fullscreen == fullscreen) {
        return;
    }
    sh.app_fullscreen = fullscreen;
    /* The shell's way back goes with the request, wherever the mode put it:
     * the header's, or the corner floating over an immersive body. The app
     * keeps a control of its own on screen (app.h). */
    if (sh.app_header) {
        obj_set_hidden(sh.app_header, fullscreen);
    }
    if (sh.app_corner) {
        obj_set_hidden(sh.app_corner, fullscreen);
    }
    body_pad_apply(sh.app_body, fullscreen ? POCKETOS_NAV_IMMERSIVE : sh.nav);
    lv_obj_scroll_to(sh.app_body, 0, 0, LV_ANIM_OFF);
    chrome_apply(chrome_resolve(fullscreen ? POCKETOS_CHROME_NONE : declared_chrome(sh.app),
                               is_landscape(sh.display.geometry.rotation), false), sh.app->id);
    lv_obj_update_layout(sh.app_root);
}

/* ---- app hosting ------------------------------------------------------ */

static void announce_current(void)
{
    cJSON *data;

    if (!sh.server) {
        return;
    }
    data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "current", sh.app ? sh.app->id : "home");
    pocketipc_server_broadcast(sh.server, pocketipc_event("shell.app", data));
}

static void app_close(void)
{
    const char *id;

    if (!sh.app) {
        return;
    }
    id = sh.app->id;
    LOG_INFO("close app %s", id);
    /* Before destroy(), so an app that autosaves on the way out is not
     * looking at a body that is about to change height. */
    pocketos_shell_keyboard_hide();
    /* And the keyboard base's offered capital: it was for a field of this
     * app, whose memory the next app's may take. */
    (void)shell_kbd_offer_capital(0);
    /* A hold on turns ends with the app (app.h), whatever destroy() says;
     * a turn that waited for it is applied below, once the app is gone. */
    turn_hold = false;
    let_dark = false;
    turn_closing = true;
    if (sh.app->destroy) {
        sh.app->destroy(sh.app_priv);
    }
    turn_closing = false;
    sh.app_fullscreen = false;
    sh.app = NULL;
    sh.app_priv = NULL;
    sh.header_hint = NULL; /* it goes with the header */
    sh.header_title = NULL;
    sh.app_header = NULL;
    sh.app_corner = NULL;
    sh.header_slot = NULL;
    sh.nav = POCKETOS_NAV_STANDARD;
    pocketui_set_nav(NULL); /* the slot goes with the header */
    sh.app_body = NULL;
    lv_obj_delete(sh.app_root);
    sh.app_root = NULL;
    pocketos_shell_set_status_hint("");
    announce_current();
    orientation_follow(NULL);
    turn_let_go(id);
}

static void open_requested(void *user);

void pocketos_shell_go_home(void)
{
    /* Home is where this ends, whatever an app asked to open next - and
     * whatever app was waiting for the display to turn (app_turns_first). */
    lv_async_call_cancel(open_requested, NULL);
    turn_app = NULL;
    app_close();
    orientation_follow(NULL);
    /* The launcher's own chrome, whatever the app that just closed had. */
    chrome_apply(chrome_resolve(POCKETOS_CHROME_DEFAULT, is_landscape(sh.display.geometry.rotation), true),
                 "home");
    controls_hide();
    lv_obj_clear_flag(sh.home, LV_OBJ_FLAG_HIDDEN);
    home_keys_attach();
    environment_apply();
}

/* ---- the shell's own actions: Lock, Controls ---------------------------- */

static void shell_lock_now(void)
{
    shell_lock_engage("Lock");
}

static void controls_open(void)
{
    if (sh.app) {
        pocketos_shell_go_home();
    }
    lv_obj_add_flag(sh.home, LV_OBJ_FLAG_HIDDEN);
    home_keys_detach();
    controls_show();
}

static void controls_close(void)
{
    controls_hide();
    lv_obj_clear_flag(sh.home, LV_OBJ_FLAG_HIDDEN);
    home_keys_attach();
}

static void open_by_id(const char *id);

static void on_lock_engaged(void)
{
    /* The touch keyboard belongs to a field the lock now covers. */
    pocketos_shell_keyboard_hide();
    shell_live_locked();
    environment_apply();
}

static void on_lock_opened(void)
{
    environment_apply();
}

static void on_lock_revealing(void)
{
    environment_apply();
}

static const struct pocketos_app *find_app(const char *id);

/* The app this one is a page of (app_pages), or NULL: it goes home. */
static const struct pocketos_app *page_parent(const struct pocketos_app *app)
{
    size_t k;

    for (k = 0; app && k < sizeof(app_pages) / sizeof(app_pages[0]); k++) {
        if (strcmp(app_pages[k].id, app->id) == 0) {
            return find_app(app_pages[k].parent);
        }
    }
    return NULL;
}

/* An app asked to be replaced (pocketos_shell_open_app), or a page's back
 * slab was tapped: opened on the next timer pass, outside the event, since
 * opening deletes the screen the event came from and builds and measures a
 * new one. One request at a time; the last one wins, and going home or
 * opening anything else drops it. */
static char open_request[32];

static void open_requested(void *user)
{
    const struct pocketos_app *app = find_app(open_request);

    (void)user;
    open_request[0] = '\0';
    if (app) {
        app_open(app);
    }
}

int pocketos_shell_open_app(const char *id)
{
    const struct pocketos_app *app = find_app(id);

    if (!app) {
        LOG_WARN("open: no app %s in this build", id ? id : "(null)");
        return -1;
    }
    lv_snprintf(open_request, sizeof(open_request), "%s", app->id);
    lv_async_call_cancel(open_requested, NULL);
    lv_async_call(open_requested, NULL);
    return 0;
}

/* Out of the open app the way its back slab goes: to the app it is a page
 * of, or home. Not from inside an LVGL event (on_back defers the first). */
static void app_leave(void)
{
    const struct pocketos_app *parent = page_parent(sh.app);

    if (parent) {
        app_open(parent);
        return;
    }
    pocketos_shell_go_home();
}

/* The back slab of an app that takes it one level back first (app.h
 * `back_slab_in_app`): run on the next timer pass, outside the tap's event,
 * as `back` must be. Only for the app that was open when the slab was
 * tapped; anything opened since has its own slab. */
static void back_slab_requested(void *user)
{
    if (!sh.app || sh.app != (const struct pocketos_app *)user) {
        return;
    }
    if (sh.app->back && sh.app->back(sh.app_priv)) {
        return;
    }
    app_leave();
}

static void on_back(lv_event_t *e)
{
    const struct pocketos_app *parent = page_parent(sh.app);

    (void)e;
    if (sh.app && sh.app->back_slab_in_app && sh.app->back) {
        lv_async_call_cancel(back_slab_requested, (void *)sh.app);
        lv_async_call(back_slab_requested, (void *)sh.app);
        return;
    }
    if (parent) {
        pocketos_shell_open_app(parent->id);
        return;
    }
    pocketos_shell_go_home();
}

/* The app header's horizontal padding: the side margin, raised to the top
 * edge's corner insets, and at the right end to the widest box the cluster
 * can take (chrome_row_reserve). From the cluster's fonts, so it is worked
 * out again when the text size changes them (text_size_relayout). */
static void header_fit(lv_obj_t *header)
{
    int32_t reserve;

    lv_obj_set_style_pad_hor(header, POCKETUI_PAD, 0);
    pocketui_apply_bar_insets(header, POS_EDGE_TOP);
    reserve = chrome_row_reserve(sh.chrome, pocketui_display_geometry()->width, &sh.cluster_reserve_app);
    if (reserve > lv_obj_get_style_pad_right(header, LV_PART_MAIN)) {
        lv_obj_set_style_pad_right(header, reserve, 0);
    }
}

/* An app that runs in portrait only (app.h `orientation`), opened while the
 * display is not in portrait: the display turns first, by the shell's one
 * restart in place, and the app is created in the run that comes back
 * (RESUME_APP_ENV), so it is never laid out sideways. Until the restart goes,
 * whatever was on screen stays. Returns true when that is what happens. */
static bool app_turns_first(const struct pocketos_app *app)
{
    const char *was = sh.display.portrait_app;

    if (app->orientation != POCKETOS_APP_ORIENTATION_PORTRAIT) {
        return false;
    }
    sh.display.portrait_app = app->id;
    if (shell_display_next_rotation(&sh.display) == sh.display.geometry.rotation) {
        sh.display.portrait_app = was; /* already portrait: it opens here, as any app does */
        return false;
    }
    if (app == turned_for) {
        LOG_WARN("open app %s: the display turned for it once and is still at rotation %d; opening it as it is",
                 app->id, pos_rotation_degrees(sh.display.geometry.rotation));
        return false;
    }
    if (shell_live_active()) {
        /* The turn is a restart of the shell, which ends what runs behind
         * another screen: asked first. */
        sh.display.portrait_app = was;
        LOG_INFO("open app %s: it would turn the display and end what runs; asking", app->id);
        return shell_live_asks_turn(app->id, app->name);
    }
    LOG_INFO("open app %s: it runs in portrait only; turning the display first", app->id);
    turn_app = app;
    app_turn = true;
    rotation_apply_soon(app->id, ROTATE_APP_MS);
    return true;
}

/* The shell's way back: the 72 x 56 slab (DS §7), drawn and touched as the
 * screen's top-left corner (DS §48) - from the edges to the slab's right
 * edge and the header row's foot. `left` and `top` are the slab's distance
 * from those edges where the caller puts it: in the header row, or floating
 * over an immersive body (DS §68.4). One slab for every mode, so the way
 * back is in one place and goes one way (on_back). Its look is the surface
 * slab with a hairline edge (the secondary button's style), pressed as the
 * slab was. */
static lv_obj_t *back_slab_create(lv_obj_t *parent, int32_t left, int32_t top, bool quiet)
{
    lv_obj_t *back = lv_button_create(parent);
    lv_obj_t *chevron;
    lv_obj_t *face;

    lv_obj_remove_style_all(back);
    lv_obj_set_size(back, POCKETOS_NAV_BACK_W, 56); /* back slab, DS §7: its place in the row */
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(back, on_back, LV_EVENT_CLICKED, NULL);
    chevron = lv_label_create(back);
    lv_label_set_text(chevron, LV_SYMBOL_LEFT);
    pos_style_add(chevron, POS_STYLE_SYMBOL, 0);
    pos_style_add(chevron, POS_STYLE_BUTTON_GLYPH, 0);
    lv_obj_center(chevron);
    face = pocketui_back_corner(back, left, top, POS_STYLE_BUTTON_SECONDARY, POS_STYLE_SLAB_PRESSED);
    if (quiet && face) {
        /* Over an app that is the screen (DS §68.4) the corner is its
         * chevron and nothing else: no slab and no hairline at rest, so the
         * app's own picture runs into the glass's corner and unlit pixels
         * stay unlit. The box, its place and what a tap does are the
         * header's; the slab is still there to light under a finger, which
         * is when it is needed. Opacity only: every colour is the role's, so
         * it follows the theme and the display mode as the header's does. */
        lv_obj_set_style_bg_opa(face, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_opa(face, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(face, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_border_opa(face, LV_OPA_COVER, LV_STATE_PRESSED);
    }
    return back;
}

static void app_open(const struct pocketos_app *app)
{
    lv_obj_t *header = NULL;
    lv_obj_t *body;
    struct pocketui_nav nav = { 0 };
    bool landscape = is_landscape(sh.display.geometry.rotation);
    /* The app in front, created again: nobody chose to open it. */
    bool again = sh.app == app;

    /* Whatever opens now is what was asked for last. */
    lv_async_call_cancel(open_requested, NULL);
    open_request[0] = '\0';
    turn_app = NULL;
    if (app_turns_first(app)) {
        return;
    }
    app_close();
    /* The app opens in this run's orientation (app_turns_first saw to a
     * portrait-only one), so this only holds the display where it is, or
     * gives a hold the closed app had back to the mode. */
    orientation_follow(app);
    lv_obj_add_flag(sh.home, LV_OBJ_FLAG_HIDDEN);
    /* The launcher is under the app now; its keys are the app's. */
    home_keys_detach();
    controls_hide();
    /* Before anything of the app exists, so the body it is created in is
     * its final one and its first layout pass is its only one (DS §30.2). */
    chrome_apply(chrome_resolve(declared_chrome(app), landscape, false), app->id);

    sh.app_root = lv_obj_create(sh.content);
    lv_obj_remove_style_all(sh.app_root);
    lv_obj_set_size(sh.app_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(sh.app_root, LV_FLEX_FLOW_COLUMN);
    /* A portrait-only app on an external display (shell_display.h): the
     * monitor is not turned for it, so it gets a column the panel's width,
     * centred, the body's height - the shape it was laid out for. */
    if (sh.display.external && app->orientation == POCKETOS_APP_ORIENTATION_PORTRAIT &&
        sh.display.geometry.width > POCKETOS_PANEL_W) {
        lv_obj_set_width(sh.app_root, POCKETOS_PANEL_W);
        lv_obj_align(sh.app_root, LV_ALIGN_TOP_MID, 0, 0);
    }

    /* How the app is navigated here (app.h `header`, DS §68). Resolved once,
     * before anything of the app exists, as its chrome is. */
    sh.nav = chrome_nav_resolve(app->header, landscape);
    sh.header_hint = NULL;
    sh.header_title = NULL;
    /* STANDARD and INTEGRATED have the header row; an app that draws its own
     * top row (DS §37.2) and an immersive one have none, and their body
     * starts at the top edge. */
    if (chrome_nav_header_height(sh.nav) > 0) {
        header = lv_obj_create(sh.app_root);
        lv_obj_remove_style_all(header);
        lv_obj_set_size(header, LV_PCT(100), POCKETUI_HEADER_H);
        lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(header, 16, 0);
        /* The header is the top row of every app (DS §36): it runs corner to
         * corner along the top edge, where the panel's rounded corners are, so
         * the back slab and the title keep clear of them through the safe area
         * (DS §21.1). Under the cluster its right end is the cluster's: the
         * header stops short of the widest box the cluster can take, so the
         * title and the hint never run under it and never move when the chip
         * changes state. */
        header_fit(header);
        {
            int32_t pt = lv_obj_get_style_pad_top(header, LV_PART_MAIN);
            int32_t pb = lv_obj_get_style_pad_bottom(header, LV_PART_MAIN);

            (void)back_slab_create(header, lv_obj_get_style_pad_left(header, LV_PART_MAIN),
                                   pt + (POCKETUI_HEADER_H - pt - pb - 56) / 2, false);
        }
    }
    if (sh.nav == POCKETOS_NAV_STANDARD) {
        sh.header_title = pocketui_label(header, app->name, POS_STYLE_TITLE);
        /* The hint: what an app writes with pocketos_shell_set_status_hint() is
         * state the player or the user needs - Fleet's turn, Radar's and
         * Timber's run state, Wave's MIC ON, a Clock or Notes storage error (DS
         * §30.2). It had a cell in the full-width bar; with the bar gone the
         * header carries it for every app, at its right end in the bar's caption
         * type, as it did for the fullscreen apps (§30.8, §36.1). A hint longer
         * than the room left wraps onto a second line inside the header. */
        sh.header_hint = pocketui_label(header, sh.status_hint, POS_STYLE_CAPTION);
        lv_obj_set_flex_grow(sh.header_hint, 1);
        lv_obj_set_style_text_align(sh.header_hint, LV_TEXT_ALIGN_RIGHT, 0);
    } else if (sh.nav == POCKETOS_NAV_INTEGRATED) {
        /* The app's own toolbar in place of the title and the hint (DS
         * §68.3): one row for the way back and the app's controls, instead
         * of a row for each. It ends where the header's padding does, clear
         * of the cluster as the title was. */
        lv_obj_t *slot = lv_obj_create(header);

        lv_obj_remove_style_all(slot);
        lv_obj_set_height(slot, LV_PCT(100));
        lv_obj_set_flex_grow(slot, 1);
        lv_obj_set_flex_flow(slot, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(slot, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(slot, 8, 0);
        lv_obj_remove_flag(slot, LV_OBJ_FLAG_SCROLLABLE);
        sh.header_slot = slot;
        nav.slot = slot;
        /* The hint keeps its place at the row's right end, as wide as what
         * an app writes there and no wider: nothing while it says nothing. */
        sh.header_hint = pocketui_label(header, sh.status_hint, POS_STYLE_CAPTION);
        lv_obj_set_style_text_align(sh.header_hint, LV_TEXT_ALIGN_RIGHT, 0);
        obj_set_hidden(sh.header_hint, sh.status_hint[0] == '\0');
    }

    sh.app_header = header;
    body = lv_obj_create(sh.app_root);
    sh.app_body = body;
    lv_obj_remove_style_all(body);
    lv_obj_set_width(body, LV_PCT(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    body_pad_apply(body, sh.nav); /* DS §7, §68.2 */
    lv_obj_set_style_pad_row(body, POCKETUI_PAD, 0);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);

    if (sh.nav == POCKETOS_NAV_IMMERSIVE) {
        /* No row at all: the way back is the same corner, in the same place,
         * floating over the body's top-left (DS §68.4). After the body, so
         * it is drawn and touched above it; outside the column's layout, so
         * the body is the whole content area. */
        struct pos_insets top = pos_display_bar_insets(pocketui_display_geometry(), POS_EDGE_TOP);
        struct chrome_rect box;
        lv_obj_t *back;

        chrome_back_corner_box(top.left, &box);
        back = back_slab_create(sh.app_root, box.w - POCKETOS_NAV_BACK_W, (box.h - 56) / 2, true);
        lv_obj_add_flag(back, LV_OBJ_FLAG_FLOATING);
        /* An overlay on purpose, and said so to the layout audit. */
        lv_obj_add_flag(back, POCKETUI_FLAG_NAV_OVERLAY);
        lv_obj_set_pos(back, box.w - POCKETOS_NAV_BACK_W, (box.h - 56) / 2);
        sh.app_corner = back;
        nav.corner_w = box.w;
        nav.corner_h = box.h;
    }
    pocketui_set_nav(&nav);

    sh.app = app;
    environment_apply();
    sh.app_reopening = again;
    sh.app_priv = app->create(body);
    sh.app_reopening = false;
    LOG_INFO("open app %s%s", app->id, again ? " (again, by the shell)" : "");
    if (app->tick) {
        app->tick(sh.app_priv);
    }
    announce_current();
}

static void open_app_from_home(const struct pocketos_app *app)
{
    app_open(app);
}

static void open_by_id(const char *id)
{
    size_t k;

    for (k = 0; k < APP_COUNT; k++) {
        if (strcmp(apps[k]->id, id) == 0) {
            app_open(apps[k]);
            return;
        }
    }
    LOG_WARN("no app %s to open", id);
}

/* The launcher's favorites (home.h) live in settings.conf, one key per slot
 * holding the app's id (home_favorite_key: launcher_favorite_1..3), like
 * the brightness and the rotation: they survive a shell restart and a
 * reboot, and a rotation restart builds the launcher with the same ones. */
static const char *favorite_get(int slot)
{
    const char *key = home_favorite_key(slot);

    return key ? settings_get(key, NULL) : NULL;
}

static int favorite_set(int slot, const char *id)
{
    const char *key = home_favorite_key(slot);

    if (!key) {
        return -1;
    }
    if (settings_set(key, id) < 0) {
        LOG_WARN("favorite %d set but not persisted to %s: %s", slot + 1, settings_path(), strerror(errno));
        return -1;
    }
    return 0;
}

/* shell.info's and shell.favorite's view of the slots, counted from 1: the
 * installed app each holds (id, null when empty or not installed), what is
 * stored, and where its cell is while the launcher's page shows. */
static cJSON *favorites_json(void)
{
    cJSON *arr = cJSON_CreateArray();
    int k;

    for (k = 0; k < HOME_FAVORITES; k++) {
        cJSON *o = cJSON_CreateObject();
        const char *fid = home_favorite_id(k);
        const char *stored = home_favorite_stored(k);
        lv_area_t a;

        cJSON_AddNumberToObject(o, "slot", k + 1);
        if (fid) {
            cJSON_AddStringToObject(o, "id", fid);
        } else {
            cJSON_AddNullToObject(o, "id");
        }
        if (stored) {
            cJSON_AddStringToObject(o, "stored", stored);
        } else {
            cJSON_AddNullToObject(o, "stored");
        }
        if (home_favorite_area(k, &a)) {
            cJSON_AddNumberToObject(o, "x", a.x1);
            cJSON_AddNumberToObject(o, "y", a.y1);
            cJSON_AddNumberToObject(o, "w", lv_area_get_width(&a));
            cJSON_AddNumberToObject(o, "h", lv_area_get_height(&a));
        }
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}

/* The launcher and Controls, built once for this run's orientation, in the
 * content area at the launcher's chrome (DS §36.2: the cluster, in both),
 * each keeping clear of the widest box the cluster takes on them. The
 * content area starts at the top edge, so its coordinates are the screen's. */
static void home_build(void)
{
    static const struct home_actions ha = { open_app_from_home, shell_lock_now, controls_open, favorite_get,
                                            favorite_set };
    static const struct controls_actions ca = { open_by_id, shell_lock_now, controls_close, shell_live_line,
                                                  shell_live_sheet };
    const struct chrome_rect *r = &sh.cluster_reserve_env;
    lv_area_t home_keepout = { r->x, r->y, r->x + r->w - 1, r->y + r->h - 1 };
    struct controls_rect controls_keepout = { r->x, r->y, r->w, r->h };

    sh.home = home_create(sh.content, apps, APP_COUNT, sh.landscape, &home_keepout, &ha);
    if (!sh.home) {
        sh.home = lv_obj_create(sh.content); /* never NULL for the rest of the shell */
        lv_obj_remove_style_all(sh.home);
    }
    sh.controls = controls_create(sh.content, sh.landscape, &controls_keepout, &ca);
}

/* ---- layout audit (pocketui_audit.h, DS §46.6) ------------------------- */

static void audit_add(const struct pocketui_audit_issue *is, void *user)
{
    cJSON *arr = user;
    cJSON *o;

    if (cJSON_GetArraySize(arr) >= 200) {
        return; /* the stats still count them */
    }
    o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "kind", pocketui_audit_kind_name(is->kind));
    cJSON_AddStringToObject(o, "path", is->path);
    cJSON_AddStringToObject(o, "text", is->text);
    cJSON_AddNumberToObject(o, "x", is->area.x1);
    cJSON_AddNumberToObject(o, "y", is->area.y1);
    cJSON_AddNumberToObject(o, "w", lv_area_get_width(&is->area));
    cJSON_AddNumberToObject(o, "h", lv_area_get_height(&is->area));
    if (is->kind == POCKETUI_AUDIT_OVERLAP) {
        cJSON_AddStringToObject(o, "other_path", is->other_path);
        cJSON_AddStringToObject(o, "other_text", is->other_text);
    }
    if (is->kind != POCKETUI_AUDIT_ZERO) {
        cJSON *r = cJSON_CreateObject();

        cJSON_AddNumberToObject(r, "x", is->other.x1);
        cJSON_AddNumberToObject(r, "y", is->other.y1);
        cJSON_AddNumberToObject(r, "w", lv_area_get_width(&is->other));
        cJSON_AddNumberToObject(r, "h", lv_area_get_height(&is->other));
        cJSON_AddItemToObject(o, "other", r);
    }
    cJSON_AddItemToArray(arr, o);
}

/* What is on the screen now, measured: shell.audit and --audit. */
static cJSON *audit_json(void)
{
    struct pocketui_audit_stats st;
    cJSON *result = cJSON_CreateObject();
    cJSON *issues = cJSON_CreateArray();
    cJSON *count = cJSON_CreateObject();
    int k;

    lv_obj_update_layout(lv_screen_active());
    pocketui_audit(lv_screen_active(), audit_add, issues, &st);
    cJSON_AddStringToObject(result, "current", sh.app ? sh.app->id : controls_visible() ? "controls" : "home");
    cJSON_AddStringToObject(result, "text_size", pos_text_size_name(pos_theme_current_text_size()));
    cJSON_AddBoolToObject(result, "landscape", sh.landscape);
    cJSON_AddNumberToObject(result, "objects", st.objects);
    cJSON_AddNumberToObject(result, "labels", st.labels);
    for (k = 0; k < POCKETUI_AUDIT_KIND_COUNT; k++) {
        cJSON_AddNumberToObject(count, pocketui_audit_kind_name((enum pocketui_audit_kind)k), st.issues[k]);
    }
    cJSON_AddItemToObject(result, "count", count);
    cJSON_AddItemToObject(result, "issues", issues);
    return result;
}

static void audit_write(const char *path)
{
    cJSON *j = audit_json();
    char *text = cJSON_Print(j);
    FILE *f = fopen(path, "w");

    if (f && text) {
        fputs(text, f);
        fputc('\n', f);
        LOG_INFO("layout audit written to %s", path);
    } else {
        LOG_ERROR("layout audit: cannot write %s", path);
    }
    if (f) {
        fclose(f);
    }
    cJSON_free(text);
    cJSON_Delete(j);
}

/* ---- screenshot ------------------------------------------------------- */

static int screenshot_save(const char *path)
{
#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
    lv_draw_buf_t *snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    unsigned char *rgb;
    uint32_t y;
    unsigned rc;

    if (!snap) {
        LOG_ERROR("snapshot failed");
        return -1;
    }
    rgb = malloc((size_t)snap->header.w * snap->header.h * 3);
    if (!rgb) {
        lv_draw_buf_destroy(snap);
        return -1;
    }
    /* LVGL RGB888 is stored B,G,R in memory; PNG wants R,G,B. */
    for (y = 0; y < snap->header.h; y++) {
        const unsigned char *src = (const unsigned char *)snap->data +
                                   (size_t)y * snap->header.stride;
        unsigned char *dst = rgb + (size_t)y * snap->header.w * 3;
        uint32_t x;

        for (x = 0; x < snap->header.w; x++) {
            dst[x * 3] = src[x * 3 + 2];
            dst[x * 3 + 1] = src[x * 3 + 1];
            dst[x * 3 + 2] = src[x * 3];
        }
    }
    if (lv_obj_get_child_count(lv_layer_top()) > 0) {
        /* What lies over the screen is on the screen: a notice, the power
         * menu, the mark of work behind another screen. */
        lv_draw_buf_t *top = lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_ARGB8888);

        for (y = 0; top && top->header.w == snap->header.w && y < snap->header.h && y < top->header.h; y++) {
            const unsigned char *src = (const unsigned char *)top->data + (size_t)y * top->header.stride;
            unsigned char *dst = rgb + (size_t)y * snap->header.w * 3;
            uint32_t x;

            for (x = 0; x < snap->header.w; x++, src += 4, dst += 3) {
                unsigned a = src[3];

                dst[0] = (unsigned char)((src[2] * a + dst[0] * (255u - a)) / 255u);
                dst[1] = (unsigned char)((src[1] * a + dst[1] * (255u - a)) / 255u);
                dst[2] = (unsigned char)((src[0] * a + dst[2] * (255u - a)) / 255u);
            }
        }
        if (top) {
            lv_draw_buf_destroy(top);
        }
    }
    rc = lodepng_encode24_file(path, rgb, snap->header.w, snap->header.h);
    free(rgb);
    lv_draw_buf_destroy(snap);
    if (rc) {
        LOG_ERROR("PNG encode failed for %s: %u", path, rc);
        return -1;
    }
    LOG_INFO("screenshot written to %s", path);
    return 0;
#else
    (void)path;
    LOG_ERROR("built without LODEPNG/SNAPSHOT, no screenshot");
    return -1;
#endif
}

/* ---- theme ------------------------------------------------------------ */

/* Apply a theme/mode selection live; the shared styles follow through the
 * engine listener. Returns pos_theme_apply's result (-1 = fallback used). */
static int shell_set_theme(const char *theme, const char *mode, char *why, size_t why_len)
{
    int rc = pos_theme_apply(theme, mode, why, why_len);
    cJSON *data;

    if (rc < 0) {
        /* DS §8: fall back, warn, leave the stored value untouched */
        LOG_WARN("theme selection fell back: %s", why);
    } else {
        if (settings_set("theme", pos_theme_current_def()->id) < 0 ||
            settings_set("display_mode", pos_mode_name(pos_theme_current_mode())) < 0) {
            LOG_WARN("cannot persist theme to %s: %s", settings_path(), strerror(errno));
        }
    }
    LOG_INFO("theme %s mode %s", pos_theme_current_def()->id,
             pos_mode_name(pos_theme_current_mode()));
    if (sh.server) {
        data = cJSON_CreateObject();
        cJSON_AddStringToObject(data, "theme", pos_theme_current_def()->id);
        cJSON_AddStringToObject(data, "mode", pos_mode_name(pos_theme_current_mode()));
        pocketipc_server_broadcast(sh.server, pocketipc_event("shell.theme", data));
    }
    return rc;
}

/* The Settings app's way in: the same function shell.theme calls, so a
 * selection made on the glass is stored and announced exactly as one made
 * over IPC. */
int pocketos_shell_set_appearance(const char *theme_id, const char *mode_name)
{
    char why[128];

    return shell_set_theme(theme_id, mode_name, why, sizeof(why)) < 0 ? -1 : 0;
}

/* ---- text size (DS §46) -------------------------------------------------- *
 *
 * The styles take the new fonts the moment the size is selected (the theme
 * engine's listener, pos_styles.c), so every label redraws in it at once.
 * What the shell placed from font metrics is then placed again, on the
 * shell's next pass rather than inside the event that asked - the cluster's
 * reserve and the app header's room, the launcher and Controls, which are
 * built from fixed geometry and measured labels. The launcher keeps the page
 * it showed (a folder, the favorites' picker is closed), and Controls stays
 * up if it was.
 */
static void text_size_relayout(void *user)
{
    bool home_hidden;
    bool controls_shown;
    bool recreate = sh.text_size_recreate;
    char folder[32];

    (void)user;
    if (!sh.text_size_pending) {
        return;
    }
    sh.text_size_pending = false;
    sh.text_size_recreate = false;

    status_chip_fit();
    chrome_apply(sh.chrome, "text size");
    if (sh.app_header) {
        header_fit(sh.app_header);
    }

    home_hidden = lv_obj_has_flag(sh.home, LV_OBJ_FLAG_HIDDEN);
    controls_shown = controls_visible();
    snprintf(folder, sizeof(folder), "%s", home_folder_current() ? home_folder_current() : "");
    home_keys_detach();
    home_destroy();
    controls_destroy();
    sh.home = NULL;
    sh.controls = NULL;
    home_build();
    {
        /* The new launcher's clock from the reading the tick last took, not
         * "--:--" until the next one. */
        char hm[16];
        char date[48];

        clock_format_wall(&clock_runtime_now()->wall, hm, sizeof(hm));
        clock_format_date(&clock_runtime_now()->wall, date, sizeof(date));
        home_set_time(hm, date);
    }
    /* Behind whatever covers it, as the old one was: the app's root and the
     * lock were created before this, so the new launcher would otherwise be
     * the newest child and drawn over them. */
    lv_obj_move_to_index(sh.home, 0);
    lv_obj_move_to_index(sh.controls, 1);
    if (folder[0]) {
        home_folder_open(folder);
    }
    if (home_hidden) {
        lv_obj_add_flag(sh.home, LV_OBJ_FLAG_HIDDEN);
    }
    if (controls_shown) {
        controls_show();
    }
    if (!sh.app && !controls_shown && !home_hidden) {
        home_keys_attach();
    }
    if (sh.app && recreate) {
        app_open(sh.app);
    }
    LOG_INFO("text size: %s, shell laid out again%s", pos_text_size_name(pos_theme_current_text_size()),
             sh.app && recreate ? ", app opened again" : "");
}

/* Select, store and announce; recreate says whether the open app is opened
 * again once the shell has laid itself out (an app that asked lays itself
 * out). Returns 0, -1 for a size out of range (nothing changes) or one that
 * could not be stored (the running size changes all the same). */
static int shell_set_text_size(enum pos_text_size size, bool recreate)
{
    int rc = 0;
    cJSON *data;

    if (size < 0 || size >= POS_TEXT_SIZE_COUNT) {
        return -1;
    }
    if (size != pos_theme_current_text_size()) {
        pos_theme_select_text_size(size);
        if (!sh.text_size_pending) {
            lv_async_call(text_size_relayout, NULL);
        }
        sh.text_size_pending = true;
        sh.text_size_recreate = sh.text_size_recreate || recreate;
    }
    if (settings_set("text_size", pos_text_size_name(size)) < 0) {
        LOG_WARN("cannot persist text size to %s: %s", settings_path(), strerror(errno));
        rc = -1;
    }
    LOG_INFO("text size %s", pos_text_size_name(size));
    if (sh.server) {
        data = cJSON_CreateObject();
        cJSON_AddStringToObject(data, "size", pos_text_size_name(size));
        pocketipc_server_broadcast(sh.server, pocketipc_event("shell.text_size", data));
    }
    return rc;
}

enum pos_text_size pocketos_shell_text_size(void)
{
    return pos_theme_current_text_size();
}

int pocketos_shell_set_text_size(enum pos_text_size size)
{
    return shell_set_text_size(size, false);
}

bool pocketos_shell_app_remote_open(void)
{
    return sh.app_remote_open;
}

bool pocketos_shell_app_reopening(void)
{
    return sh.app_reopening;
}

/* What settings.conf holds, read once at start: anything but the three names
 * - a hand edit, a future value - is Small, said once in the log, and left in
 * the file until somebody chooses a size (the theme's DS §8 rule). */
static enum pos_text_size stored_text_size(const char *value)
{
    enum pos_text_size size = POS_TEXT_SIZE_DEFAULT;

    if (value && pos_text_size_parse(value, &size) < 0) {
        LOG_WARN("stored text size '%s' is not small, medium or large; using small", value);
        size = POS_TEXT_SIZE_DEFAULT;
    }
    return size;
}

/* ---- shell.* service (docs/api/shell.md) ------------------------------ */

static const struct pocketos_app *find_app(const char *id)
{
    size_t k;

    for (k = 0; id && k < APP_COUNT; k++) {
        if (strcmp(apps[k]->id, id) == 0) {
            return apps[k];
        }
    }
    for (k = 0; id && k < extra_app_count; k++) {
        if (strcmp(extra_apps[k]->id, id) == 0) {
            return extra_apps[k];
        }
    }
    return NULL;
}

/* ---- the keyboard base's own keys (hw_actions.h) ------------------------ *
 *
 * The function row, the microphone key, the LILYGO key and the bench's
 * shell.action all come here as one semantic action, and every one of them
 * is carried out by a path the shell already has: app_open() through the
 * registry, the back slab's pocketos_shell_go_home(), the setters Settings
 * and Controls use for brightness and volume. hw_actions.c holds the rules -
 * bounds, one instance per app, nothing while locked - and is tested on its
 * own; this is only the host it runs against.
 */

static const char *host_current_app(void *ctx)
{
    (void)ctx;
    return sh.app ? sh.app->id : NULL;
}

static int host_open_app(void *ctx, const char *id)
{
    const struct pocketos_app *app = find_app(id);

    (void)ctx;
    if (!app) {
        LOG_WARN("action: no app %s in this build", id);
        return -1;
    }
    app_open(app);
    return 0;
}

/* The launcher's own page, whatever was over it: an app, Controls, a folder
 * or the favorites' picker. */
static void host_home(void *ctx)
{
    (void)ctx;
    if (sh.app || controls_visible()) {
        pocketos_shell_go_home();
    }
    home_folder_close();
}

/* Back, as the screen already offers it. An app that has its own way out of
 * a sub-page takes it (app.h `back`); otherwise it is the header's back slab,
 * which goes home - or, from a page of another app (System), to that app
 * (app_pages). At home it closes Controls, a folder or the picker - the
 * launcher's own Esc (home.c) - and at the launcher's page it does nothing.
 * There is no navigation stack here to get out of step with the screen. */
static enum hw_result host_back(void *ctx)
{
    (void)ctx;
    if (sh.app) {
        if (sh.app->back && sh.app->back(sh.app_priv)) {
            return HW_RESULT_DONE;
        }
        app_leave();
        return HW_RESULT_DONE;
    }
    if (controls_visible()) {
        controls_close();
        return HW_RESULT_DONE;
    }
    if (home_folder_current() || home_favorite_picking() >= 0) {
        home_folder_close();
        return HW_RESULT_DONE;
    }
    return HW_RESULT_NOOP;
}

/* An alert takes every key while it is up (DS §18.8), and the lock keeps a
 * pocket from opening apps: neither is walked past by a shortcut. */
static bool host_locked(void *ctx)
{
    (void)ctx;
    return shell_lock_is_locked() || shell_alarm_visible();
}

static int host_volume_get(void *ctx)
{
    (void)ctx;
    return sh.volume.percent;
}

static int host_volume_set(void *ctx, int pct)
{
    (void)ctx;
    return pocketos_shell_volume_set(pct) == 0 ? pct : -1;
}

static int host_brightness_get(void *ctx)
{
    (void)ctx;
    return sh.brightness.supported ? pocketos_shell_brightness_get() : -1;
}

static int host_brightness_set(void *ctx, int pct)
{
    (void)ctx;
    return pocketos_shell_brightness_set(pct);
}

/* ---- the keyboard light (kbd_light.h) ---------------------------------- */

static int kbd_light_level(void)
{
    if (!sh.kbd_light.supported) {
        return -1;
    }
    /* Nothing applied yet: U-Boot boots GPIO52 low, which is dark. */
    return sh.kbd_light.percent < 0 ? 0 : sh.kbd_light.percent;
}

static int kbd_light_apply(int pct, bool persist)
{
    char value[12];
    int applied;

    if (!sh.kbd_light.supported) {
        return -1;
    }
    if (shell_kbd_light_mux() < 0) {
#if !(defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS)
        /* Without the pin mux the PWM drives nothing; saying it worked would
         * put a level in the store that no LED ever showed. */
        LOG_WARN("keyboard light: no pin mux (keyboard bus unavailable)");
        return -1;
#endif
    }
    applied = kbd_light_set(&sh.kbd_light, pct);
    if (applied < 0) {
        LOG_WARN("keyboard light %d%% not applied: %s", pct, strerror(errno));
        return -1;
    }
    if (persist) {
        snprintf(value, sizeof(value), "%d", applied);
        if (settings_set(HW_KBD_LIGHT_SETTING, value) < 0) {
            LOG_WARN("keyboard light %d%% applied but not persisted to %s: %s", applied, settings_path(),
                     strerror(errno));
        }
    }
    LOG_INFO("keyboard light %d%%", applied);
    return applied;
}

static int host_kbd_light_get(void *ctx)
{
    (void)ctx;
    return kbd_light_level();
}

static int host_kbd_light_set(void *ctx, int pct)
{
    (void)ctx;
    return kbd_light_apply(pct, true);
}

int pocketos_shell_keyboard_light(void)
{
    return kbd_light_level();
}

int pocketos_shell_set_keyboard_light(int percent)
{
    if (percent < 0 || percent > 100 || percent % 10 != 0) {
        return -1;
    }
    return kbd_light_apply(percent, true);
}

/* After the keyboard's bus exists (shell_kbd_probe), which owns the pin
 * mux. A stored level is applied; with nothing stored the light is left as
 * the board booted it. */
static void kbd_light_restore(void)
{
    const char *stored;
    int pct;

    if (kbd_light_probe(&sh.kbd_light, sysfs_root()) != 0) {
        LOG_INFO("keyboard light: no PWM, control unavailable");
        return;
    }
    stored = settings_get(HW_KBD_LIGHT_SETTING, NULL);
    if (!stored) {
        LOG_INFO("keyboard light: %s, nothing stored, left as booted", sh.kbd_light.dir);
        return;
    }
    if (kbd_light_parse(stored, &pct) < 0) {
        LOG_WARN("keyboard light: stored %s=%s is not 0..100 in steps of %d, left as booted",
                 HW_KBD_LIGHT_SETTING, stored, HW_KBD_LIGHT_STEP_PCT);
        return;
    }
    if (kbd_light_apply(pct, false) >= 0) {
        LOG_INFO("keyboard light: restored to %d%%", pct);
    }
}

/* ---- F7: a screenshot ---------------------------------------------------- *
 *
 * The existing capture (screenshot_save) needs LV_USE_SNAPSHOT, which the
 * vendor's LVGL on the card does not have (KNOWN_ISSUES). There, the frame
 * is taken off the DRM plane by the image's own ffmpeg, already rotated to
 * what the screen shows - the same capture every hardware gate has used
 * (kmsgrab, rgb565le). It runs as a child and is reaped from the tick, so
 * the UI never waits for it; one at a time.
 */
#define SHOT_TIMEOUT_MS 10000

static const char *shots_dir(char *buf, size_t len)
{
    snprintf(buf, len, "%s/screenshots", pocketos_state_dir());
    return buf;
}

static int shot_path(char *out, size_t len)
{
    char dir[POCKETOS_PATH_MAX];
    char stamp[32];
    time_t now = time(NULL);
    struct tm tm;
    int n;

    shots_dir(dir, sizeof(dir));
    if (pocketos_mkdir_p(dir, 0755) != 0) {
        LOG_WARN("screenshot: cannot create %s: %s", dir, strerror(errno));
        return -1;
    }
    if (!localtime_r(&now, &tm) || strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm) == 0) {
        snprintf(stamp, sizeof(stamp), "%ld", (long)now);
    }
    for (n = 0; n < 100; n++) {
        int w = n == 0 ? snprintf(out, len, "%s/screenshot-%s.png", dir, stamp)
                       : snprintf(out, len, "%s/screenshot-%s-%d.png", dir, stamp, n);

        if (w < 0 || (size_t)w >= len) {
            return -1; /* a state directory too long to name a file in */
        }
        if (access(out, F_OK) != 0) {
            return 0;
        }
    }
    return -1;
}

static void osd_show(const char *text);

#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
/* Whether F7 captures through the ffmpeg child even though LVGL can snapshot
 * the screen itself. Only the simulator's tests ask, so that the child the
 * card's build depends on - reaped from the tick, settled on the way out - is
 * exercised on the host too, with a stand-in ffmpeg first on PATH. */
static bool shot_use_child(void)
{
#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
    const char *v = getenv("POCKETOS_TEST_SHOT_CHILD");

    return v && strcmp(v, "1") == 0;
#else
    return false;
#endif
}
#endif

static int host_screenshot(void *ctx)
{
    (void)ctx;
    if (sh.shot_pid > 0) {
        LOG_INFO("screenshot: one is still being written");
        return -1;
    }
    if (shot_path(sh.shot_path, sizeof(sh.shot_path)) < 0) {
        return -1;
    }
#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
    if (!shot_use_child()) {
        lv_refr_now(NULL);
        if (screenshot_save(sh.shot_path) < 0) {
            return -1;
        }
        sh.shots++;
        osd_show("SCREENSHOT SAVED");
        return 0;
    }
#endif
    {
        pid_t pid = fork();

        if (pid < 0) {
            LOG_WARN("screenshot: fork: %s", strerror(errno));
            return -1;
        }
        if (pid == 0) {
            int fd;

            /* Nothing of the shell's goes with it: the DRM master above all,
             * which kmsgrab opens for itself. */
            for (fd = 3; fd < 1024; fd++) {
                close(fd);
            }
            fd = open("/dev/null", O_RDWR);
            if (fd >= 0) {
                dup2(fd, 0);
                dup2(fd, 1);
                dup2(fd, 2);
            }
            execlp("ffmpeg", "ffmpeg", "-y", "-loglevel", "error", "-f", "kmsgrab", "-i", "-", "-frames:v", "1",
                   "-vf", "hwdownload,format=rgb565le", sh.shot_path, (char *)NULL);
            _exit(127);
        }
        sh.shot_pid = pid;
        sh.shot_started = lv_tick_get();
        LOG_INFO("screenshot: capturing to %s", sh.shot_path);
        return 0;
    }
}

/* From the tick: whether the capture child is done. */
static void shot_reap(void)
{
    int status;
    pid_t r;

    if (sh.shot_pid <= 0) {
        return;
    }
    r = waitpid(sh.shot_pid, &status, WNOHANG);
    if (r == 0) {
        if (lv_tick_elaps(sh.shot_started) > SHOT_TIMEOUT_MS) {
            LOG_WARN("screenshot: capture took over %d ms, stopped", SHOT_TIMEOUT_MS);
            kill(sh.shot_pid, SIGKILL);
            (void)waitpid(sh.shot_pid, &status, 0);
            unlink(sh.shot_path);
            sh.shot_pid = 0;
        }
        return;
    }
    sh.shot_pid = 0;
    if (r > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0 && access(sh.shot_path, F_OK) == 0) {
        LOG_INFO("screenshot written to %s", sh.shot_path);
        osd_show("SCREENSHOT SAVED");
        sh.shots++;
    } else {
        LOG_WARN("screenshot: capture failed (%s %d)", r > 0 && WIFEXITED(status) ? "exit" : "status",
                 r > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : status);
        unlink(sh.shot_path);
        osd_show("SCREENSHOT FAILED");
    }
}

/* On the way out - an exit, or a rotation re-executing the shell in place.
 * shot_reap() runs from the tick, and there is no tick after this: an exec
 * keeps the pid, so the capture stays this process's child, but the image
 * that follows starts with shot_pid 0 and would never reap it, time it out
 * or remove what it left half-written. So the capture is settled here. It
 * gets a moment to finish, since a one-frame grab normally does, and is
 * stopped after that, the way the tick's own timeout stops it. */
#define SHOT_FINISH_MS 1000

static void shot_finish(void)
{
    int status = 0;
    pid_t r = 0;
    int waited;

    if (sh.shot_pid <= 0) {
        return;
    }
    for (waited = 0; waited < SHOT_FINISH_MS; waited += 20) {
        r = waitpid(sh.shot_pid, &status, WNOHANG);
        if (r > 0 || (r < 0 && errno != EINTR)) {
            break;
        }
        pocketos_platform_sleep_ms(20);
    }
    if (r == 0 || (r < 0 && errno == EINTR)) {
        LOG_WARN("screenshot: still being written as the shell leaves, stopped");
        kill(sh.shot_pid, SIGKILL);
        while (waitpid(sh.shot_pid, &status, 0) < 0 && errno == EINTR) {
        }
        unlink(sh.shot_path);
    } else if (r > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0 && access(sh.shot_path, F_OK) == 0) {
        LOG_INFO("screenshot written to %s", sh.shot_path);
        sh.shots++;
    } else {
        LOG_WARN("screenshot: capture failed as the shell left");
        unlink(sh.shot_path);
    }
    sh.shot_pid = 0;
}

/* ---- the confirmation flash ------------------------------------------------ *
 *
 * A level changed by a key the owner cannot see the effect of - the volume,
 * the keyboard light at full daylight - needs a word on the screen. One
 * label on the top layer, above apps and the lock, gone after a moment;
 * taps go through it.
 */
#define OSD_MS 1200

static void osd_hide(lv_timer_t *t)
{
    (void)t;
    if (sh.osd) {
        lv_obj_add_flag(sh.osd, LV_OBJ_FLAG_HIDDEN);
    }
    if (sh.osd_timer) {
        lv_timer_pause(sh.osd_timer);
    }
}

static void osd_show(const char *text)
{
    if (!sh.osd) {
        lv_obj_t *label;

        sh.osd = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(sh.osd);
        pos_style_add(sh.osd, POS_STYLE_SLAB, 0);
        lv_obj_set_size(sh.osd, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(sh.osd, 24, 0);
        lv_obj_set_style_pad_ver(sh.osd, 14, 0);
        lv_obj_remove_flag(sh.osd, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(sh.osd, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(sh.osd, LV_ALIGN_TOP_MID, 0, POCKETUI_HEADER_H + 8);
        label = lv_label_create(sh.osd);
        pos_style_add(label, POS_STYLE_BUTTON_LABEL, 0);
        pos_style_add(label, POS_STYLE_TEXT_PRIMARY, 0);
        sh.osd_label = label;
        sh.osd_timer = lv_timer_create(osd_hide, OSD_MS, NULL);
    }
    lv_label_set_text(sh.osd_label, text);
    lv_obj_remove_flag(sh.osd, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(sh.osd);
    lv_timer_reset(sh.osd_timer);
    lv_timer_resume(sh.osd_timer);
}

static const struct hw_action_host hw_host = {
    .ctx = NULL,
    .current_app = host_current_app,
    .open_app = host_open_app,
    .home = host_home,
    .back = host_back,
    .locked = host_locked,
    .volume_get = host_volume_get,
    .volume_set = host_volume_set,
    .brightness_get = host_brightness_get,
    .brightness_set = host_brightness_set,
    .kbd_light_get = host_kbd_light_get,
    .kbd_light_set = host_kbd_light_set,
    .screenshot = host_screenshot,
};

/* One action, from wherever it came. The levels confirm on screen, at the
 * bound too, so a key that did nothing still says why. */
static enum hw_result hw_dispatch(enum hw_action a, const char *source, int *value)
{
    char text[48];
    int v = -1;
    enum hw_result r;
    const char *what = NULL;

    if ((a == HW_ACTION_BACK || a == HW_ACTION_HOME) && shell_live_sheet_visible()) {
        /* The sheet of a capture behind this screen is on top of everything,
         * the lock too: Back closes it, and never reaches what is under it. */
        shell_live_sheet_close();
        if (a == HW_ACTION_BACK) {
            LOG_INFO("action back from %s: closed the sheet", source);
            if (value) {
                *value = -1;
            }
            return HW_RESULT_DONE;
        }
    }
    r = hw_action_run(&hw_host, a, &v);

    LOG_INFO("action %s from %s: %s", hw_action_name(a), source, hw_result_name(r));
    switch (a) {
    case HW_ACTION_VOLUME_DOWN:
    case HW_ACTION_VOLUME_UP:
        what = "VOLUME";
        break;
    case HW_ACTION_BRIGHTNESS_DOWN:
    case HW_ACTION_BRIGHTNESS_UP:
        what = "BRIGHTNESS";
        break;
    case HW_ACTION_KBD_LIGHT_DOWN:
    case HW_ACTION_KBD_LIGHT_UP:
        what = "KEYBOARD LIGHT";
        break;
    default:
        break;
    }
    if (what && (r == HW_RESULT_DONE || r == HW_RESULT_NOOP) && v >= 0) {
        if (a == HW_ACTION_KBD_LIGHT_DOWN && v == 0) {
            snprintf(text, sizeof(text), "%s OFF", what);
        } else {
            snprintf(text, sizeof(text), "%s %d%%", what, v);
        }
        osd_show(text);
    }
    if (value) {
        *value = v;
    }
    return r;
}

static void on_hw_action(enum hw_action a, void *user)
{
    (void)user;
    /* A key that only woke the screen does nothing else (shell_power.h). */
    if (!shell_power_gate()) {
        LOG_INFO("action %s from keyboard: woke the screen only", hw_action_name(a));
        return;
    }
    (void)hw_dispatch(a, "keyboard", NULL);
}

/* ---- the BOOT key (shell_evkey.h, docs/hardware/K230_BUTTONS.md) -------- *
 *
 * SW3 "boot", gpio-keys KEY_BACK. A short press is Back and a hold of about
 * a second is Home, once, while still held; the release after the hold does
 * nothing. Both are the hardware actions the keyboard base and shell.action
 * already run, so they keep those rules: nothing navigates under the lock or
 * a ringing alarm (hw_actions.h), and Back is the screen's own Back.
 *
 * A press while the screen is dark wakes it and is swallowed there, at the
 * press: neither its release nor its hold navigates. With the power menu
 * open either press only closes the menu.
 */
static bool on_back_press(void)
{
    /* Activity when lit; when dark it wakes, and this press is spent. */
    return shell_power_gate();
}

static void back_key_action(enum hw_action a)
{
    if (shell_power_menu_visible()) {
        shell_power_menu_close("boot key");
        return;
    }
    if (!shell_power_gate()) {
        LOG_INFO("action %s from boot key: woke the screen only", hw_action_name(a));
        return;
    }
    (void)hw_dispatch(a, "boot key", NULL);
}

static void on_back_short(void)
{
    back_key_action(HW_ACTION_BACK);
}

static void on_back_long(void)
{
    back_key_action(HW_ACTION_HOME);
}

/* ---- the privacy LEDs (kbd_leds.h, hw_activity.h) ---------------------- *
 *
 * Twice a second: is a capture stream open; once a second: is a camera node
 * held. Recomputed from the kernel every time, so an app that closed, a
 * helper that died and a crash that took both with it all put their LED out
 * on the next look. The camera costs a walk of every process's descriptors
 * while nothing holds it - about 1 % of a core at 500 ms on unit B,
 * 2026-09-30 - so it is looked at half as often; the microphone is a few
 * small files.
 */
#define ACTIVITY_MS 500
#define CAMERA_EVERY 2 /* activity ticks per camera look */

static const char *proc_root(void)
{
#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
    const char *root = getenv("POCKETOS_TEST_PROC_ROOT");

    if (root && root[0]) {
        return root;
    }
#endif
    return "/proc";
}

static void on_activity(lv_timer_t *t)
{
    static unsigned ticks;
    unsigned now;

    if (ticks++ % CAMERA_EVERY == 0) {
        sh.camera_seen = hw_activity_camera(&sh.activity) != 0;
    }
    now = (hw_activity_mic(&sh.activity) ? KBD_LED_MIC : 0u) | (sh.camera_seen ? KBD_LED_CAMERA : 0u);
    (void)t;
    if (now != sh.indicators) {
        if ((now ^ sh.indicators) & KBD_LED_MIC) {
            LOG_INFO("microphone %s", now & KBD_LED_MIC ? "in use" : "released");
        }
        if ((now ^ sh.indicators) & KBD_LED_CAMERA) {
            LOG_INFO("camera %s", now & KBD_LED_CAMERA ? "in use" : "released");
        }
        sh.indicators = now;
    }
    shell_kbd_set_indicators(now);
}

static cJSON *hardware_json(void)
{
    struct shell_kbd_status ks;
    cJSON *o = cJSON_CreateObject();
    cJSON *kb = cJSON_CreateObject();
    cJSON *leds = cJSON_CreateObject();
    cJSON *shot = cJSON_CreateObject();

    shell_kbd_status(&ks);
    cJSON_AddBoolToObject(kb, "present", ks.present);
    cJSON_AddBoolToObject(kb, "caps", ks.caps);
    cJSON_AddNumberToObject(kb, "delivered", ks.delivered);
    cJSON_AddNumberToObject(kb, "reserved", ks.reserved);
    cJSON_AddNumberToObject(kb, "actions", ks.actions);
    cJSON_AddItemToObject(o, "keyboard", kb);
    cJSON_AddBoolToObject(leds, "available", ks.leds);
    cJSON_AddBoolToObject(leds, "caps", (ks.leds_shown & KBD_LED_CAPS) != 0);
    cJSON_AddBoolToObject(leds, "mic", (ks.leds_shown & KBD_LED_MIC) != 0);
    cJSON_AddBoolToObject(leds, "camera", (ks.leds_shown & KBD_LED_CAMERA) != 0);
    cJSON_AddNumberToObject(leds, "failures", ks.led_failures);
    if (ks.port_read == 0) {
        /* The expander's own registers, read back now: what the pins do,
         * not what the shell believes it wrote. */
        cJSON_AddNumberToObject(leds, "output0", ks.output0);
        cJSON_AddNumberToObject(leds, "config0", ks.config0);
    }
    cJSON_AddItemToObject(o, "leds", leds);
    cJSON_AddBoolToObject(o, "microphone", (sh.indicators & KBD_LED_MIC) != 0);
    cJSON_AddBoolToObject(o, "camera", (sh.indicators & KBD_LED_CAMERA) != 0);
    cJSON_AddNumberToObject(o, "keyboard_light", kbd_light_level());
    cJSON_AddBoolToObject(shot, "busy", sh.shot_pid > 0);
    cJSON_AddNumberToObject(shot, "saved", sh.shots);
    cJSON_AddStringToObject(shot, "last", sh.shot_path);
    cJSON_AddItemToObject(o, "screenshot", shot);
    return o;
}

#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
/* shell.tap (simulator only): a finger on the screen, through a pointer of
 * its own that LVGL reads like any touch panel - pressed at (x, y) for
 * hold_ms, then lifted - so a suite can tap what a person taps (a back slab,
 * a Settings row, a launcher cell) and press it long. The panel's build has
 * no such pointer. */
static struct {
    lv_indev_t *indev;
    int32_t x;
    int32_t y;
    uint32_t start;
    uint32_t hold_ms;
    bool armed;
} test_tap;

static void test_tap_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point.x = test_tap.x;
    data->point.y = test_tap.y;
    if (test_tap.armed && lv_tick_elaps(test_tap.start) < test_tap.hold_ms) {
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
        test_tap.armed = false;
    }
}

/* The first label shown under obj whose text is exactly text, in tree order,
 * hidden subtrees left out. */
static lv_obj_t *test_tap_find(lv_obj_t *obj, const char *text)
{
    uint32_t i;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_label_class) && strcmp(lv_label_get_text(obj), text) == 0) {
        return obj;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *hit = test_tap_find(lv_obj_get_child(obj, i), text);

        if (hit) {
            return hit;
        }
    }
    return NULL;
}

/* Where a finger would tap the label reading text: the middle of the
 * clickable object holding it, scrolled into view first as a person would
 * scroll to it. -1 when no such label is shown, or nothing holding it takes
 * a tap. */
static int test_tap_point(const char *text, int32_t *x, int32_t *y)
{
    lv_obj_t *o = test_tap_find(lv_layer_top(), text);
    lv_area_t a;

    if (!o) {
        o = test_tap_find(lv_screen_active(), text);
    }
    while (o && !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) {
        o = lv_obj_get_parent(o);
    }
    if (!o) {
        return -1;
    }
    lv_obj_scroll_to_view_recursive(o, LV_ANIM_OFF);
    lv_obj_update_layout(lv_screen_active());
    lv_obj_get_coords(o, &a);
    *x = a.x1 + lv_area_get_width(&a) / 2;
    *y = a.y1 + lv_area_get_height(&a) / 2;
    return 0;
}

static int test_tap_start(int32_t x, int32_t y, uint32_t hold_ms)
{
    if (test_tap.armed) {
        return -1;
    }
    if (!test_tap.indev) {
        test_tap.indev = lv_indev_create();
        lv_indev_set_type(test_tap.indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(test_tap.indev, test_tap_read);
    }
    test_tap.x = x;
    test_tap.y = y;
    test_tap.hold_ms = hold_ms;
    test_tap.start = lv_tick_get();
    test_tap.armed = true;
    return 0;
}
#endif

/* A board key as shell.info shows it (shell_evkey.h). */
static cJSON *evkey_json(const struct shell_evkey *dev)
{
    struct shell_evkey_status ks;
    cJSON *k = cJSON_CreateObject();

    shell_evkey_status(dev, &ks);
    cJSON_AddBoolToObject(k, "enabled", ks.enabled);
    cJSON_AddBoolToObject(k, "connected", ks.connected);
    cJSON_AddStringToObject(k, "device", ks.device);
    cJSON_AddStringToObject(k, "state", power_key_state_name(ks.key.state));
    cJSON_AddNumberToObject(k, "long_ms", POWER_KEY_LONG_MS);
    cJSON_AddNumberToObject(k, "shorts", ks.key.shorts);
    cJSON_AddNumberToObject(k, "longs", ks.key.longs);
    cJSON_AddNumberToObject(k, "ignored", ks.key.ignored);
    cJSON_AddNumberToObject(k, "lost", ks.key.lost);
    cJSON_AddNumberToObject(k, "swallowed", ks.key.swallowed);
    cJSON_AddNumberToObject(k, "opens", ks.opens);
    cJSON_AddNumberToObject(k, "losses", ks.losses);
    return k;
}

/* shell.info's and shell.power's view of Power & Sleep. */
static cJSON *power_json(void)
{
    cJSON *o = cJSON_CreateObject();

    cJSON_AddStringToObject(o, "screen", shell_power_screen_off() ? "off" : "on");
    cJSON_AddNumberToObject(o, "screen_off_s", shell_power_timeout(POWER_TIMER_SCREEN));
    cJSON_AddNumberToObject(o, "auto_lock_s", shell_power_timeout(POWER_TIMER_LOCK));
    cJSON_AddBoolToObject(o, "lock_at_start", pocketos_shell_lock_at_start());
    cJSON_AddBoolToObject(o, "held", power_hold());
    cJSON_AddNumberToObject(o, "idle_ms", shell_power_idle_ms());
    cJSON_AddNumberToObject(o, "screen_offs", shell_power_off_count());
    {
        cJSON *k = evkey_json(&power_key_dev);

        cJSON_AddBoolToObject(k, "menu", shell_power_menu_visible());
        cJSON_AddNumberToObject(k, "menu_opens", shell_power_menu_open_count());
        cJSON_AddStringToObject(k, "menu_note", shell_power_menu_note());
        cJSON_AddItemToObject(o, "key", k);
    }
    /* Not offered, and said so rather than left out (power_policy.h). */
    cJSON_AddStringToObject(o, "sleep", "unavailable");
    return o;
}

static cJSON *timezone_json(void)
{
    const struct tz_zone *z = tz_zone_find(pocketos_shell_timezone());
    cJSON *o = cJSON_CreateObject();

    cJSON_AddStringToObject(o, "zone", z->id);
    cJSON_AddStringToObject(o, "place", z->place);
    cJSON_AddStringToObject(o, "offset", z->offset);
    cJSON_AddBoolToObject(o, "stored", settings_get(TZ_SETTING, NULL) != NULL);
    return o;
}

static cJSON *notice_json(void)
{
    cJSON *o = cJSON_CreateObject();

    cJSON_AddBoolToObject(o, "visible", shell_notice_visible());
    cJSON_AddNumberToObject(o, "posted", shell_notice_posted());
    cJSON_AddNumberToObject(o, "dropped", shell_notice_dropped());
    cJSON_AddStringToObject(o, "title", shell_notice_title());
    cJSON_AddStringToObject(o, "body", shell_notice_body());
    return o;
}

static cJSON *overlay_json(void)
{
    cJSON *o = cJSON_CreateObject();

    cJSON_AddBoolToObject(o, "enabled", shell_overlay_enabled());
    cJSON_AddBoolToObject(o, "alive", shell_overlay_alive());
    cJSON_AddStringToObject(o, "text", shell_overlay_text());
    cJSON_AddNumberToObject(o, "refreshes", shell_overlay_refreshes());
    cJSON_AddNumberToObject(o, "period_ms", OVERLAY_REFRESH_MS);
    return o;
}

/* ---- methods served by an app (app.h ipc_*, app_ipc.h) ------------------ */

/* In front: the open app, with neither the lock nor an alarm over it. A
 * screen that is merely dark, or Controls' sheet or the power menu over the
 * app, does not take it from the front: the app is still what a touch or a
 * key would reach next. */
static bool app_in_front(const struct pocketos_app *app)
{
    return app && sh.app == app && !shell_lock_is_locked() && !shell_alarm_visible();
}

/* Whether opening `app` now would turn the display first (a portrait-only
 * app in landscape, app_turns_first): the shell then restarts in place and
 * opens it in the next run. Asked without changing anything. */
static bool app_would_turn(const struct pocketos_app *app)
{
    const char *was = sh.display.portrait_app;
    bool turn;

    if (app->orientation != POCKETOS_APP_ORIENTATION_PORTRAIT) {
        return false;
    }
    sh.display.portrait_app = app->id;
    turn = shell_display_next_rotation(&sh.display) != sh.display.geometry.rotation;
    sh.display.portrait_app = was;
    return turn;
}

bool pocketos_shell_app_event(const char *event, cJSON *data)
{
    if (!sh.server || !app_in_front(sh.app) || !app_ipc_event_allowed(sh.app, event)) {
        ipc_stats.events_dropped++;
        cJSON_Delete(data);
        return false;
    }
    ipc_stats.events++;
    pocketipc_server_broadcast(sh.server, pocketipc_event(event, data ? data : cJSON_CreateObject()));
    return true;
}

bool pocketos_shell_app_in_front(void)
{
    return app_in_front(sh.app);
}

static cJSON *app_ipc_json(void)
{
    cJSON *o = cJSON_CreateObject();

    cJSON_AddNumberToObject(o, "budget_us", APP_IPC_BUDGET_US);
    cJSON_AddNumberToObject(o, "result_max", APP_IPC_RESULT_MAX);
    cJSON_AddNumberToObject(o, "vision_pull_max", APP_IPC_VISION_PULL_MAX);
    cJSON_AddNumberToObject(o, "calls", ipc_stats.calls);
    cJSON_AddNumberToObject(o, "slow", ipc_stats.slow);
    cJSON_AddNumberToObject(o, "worst_us", ipc_stats.worst_us);
    cJSON_AddStringToObject(o, "worst_method", ipc_stats.worst_method);
    cJSON_AddNumberToObject(o, "too_large", ipc_stats.too_large);
    cJSON_AddNumberToObject(o, "closed_status", ipc_stats.closed_status);
    cJSON_AddNumberToObject(o, "closed_refused", ipc_stats.closed_refused);
    cJSON_AddNumberToObject(o, "opened", ipc_stats.opened);
    cJSON_AddNumberToObject(o, "open_refused", ipc_stats.open_refused);
    cJSON_AddNumberToObject(o, "events", ipc_stats.events);
    cJSON_AddNumberToObject(o, "events_dropped", ipc_stats.events_dropped);
    return o;
}

/* One request for a method of `owner` (app_in_front says what "in front" is). */
static void serve_app_method(struct pocketipc_server *s, struct pocketipc_client *c, const cJSON *id,
                             const struct pocketos_app *owner, const char *method, const cJSON *params)
{
    cJSON *result = NULL;
    const char *message = NULL;
    struct timespec t0;
    struct timespec t1;
    char text[96];
    char *out;
    int64_t us;
    int rc;

    if (!app_in_front(owner)) {
        switch (app_ipc_closed_rule(owner, method)) {
        case APP_IPC_CLOSED_STATUS:
            ipc_stats.closed_status++;
            result = cJSON_CreateObject();
            cJSON_AddBoolToObject(result, "available", false);
            if (owner->ipc_away) {
                owner->ipc_away(method, result);
            }
            pocketipc_server_reply(s, c, pocketipc_response(id, result));
            return;
        case APP_IPC_CLOSED_OPEN:
            /* Opening is what a person does, and a locked unit has nobody at
             * it: unlike shell.open, this opens the lock only for a method
             * its app names in ipc_unlocks. An alarm is never covered. */
            if ((shell_lock_is_locked() && !app_ipc_unlocks(owner, method)) || shell_alarm_visible()) {
                ipc_stats.open_refused++;
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_POLICY, "the unit is locked or showing an alarm"));
                return;
            }
            /* An app that needs the display turned first would be opened by a
             * restart of the shell, after this request and its caller are
             * gone. Nothing is started that cannot be answered: refused
             * before anything is touched. */
            if (app_would_turn(owner)) {
                ipc_stats.open_refused++;
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_BUSY, "the app cannot be opened in this orientation"));
                return;
            }
            /* What a person here began in another app is not ended from
             * outside. */
            if (sh.app && sh.app != owner && sh.app->busy && sh.app->busy(sh.app_priv)) {
                ipc_stats.open_refused++;
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_BUSY, "another app is busy on the unit"));
                return;
            }
            shell_power_wake(method);
            shell_power_activity();
            if (shell_lock_is_locked()) {
                shell_lock_open(false, method);
            }
            if (sh.app != owner) {
                sh.app_remote_open = true;
                app_open(owner);
                sh.app_remote_open = false;
            }
            if (sh.app != owner || shell_lock_is_locked()) {
                ipc_stats.open_refused++;
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_BUSY, "the app could not be opened now"));
                return;
            }
            ipc_stats.opened++;
            break;
        case APP_IPC_CLOSED_REFUSE:
        default:
            ipc_stats.closed_refused++;
            snprintf(text, sizeof(text), "%s is not open", owner->name);
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_POLICY, text));
            return;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    rc = owner->ipc_request(sh.app_priv, method, params, &result, &message);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    us = (int64_t)(t1.tv_sec - t0.tv_sec) * 1000000 + (t1.tv_nsec - t0.tv_nsec) / 1000;
    app_ipc_note_time(&ipc_stats, method, us < 0 ? 0 : us > UINT32_MAX ? UINT32_MAX : (uint32_t)us);
    if (us > (int64_t)APP_IPC_BUDGET_US) {
        LOG_WARN("app method %s took %lld us (budget %u)", method, (long long)us, APP_IPC_BUDGET_US);
    }
    if (rc != 0) {
        cJSON_Delete(result);
        /* A code that is not pocketipc's is the app's mistake, not the caller's. */
        if (rc < POCKETIPC_ERR_UNKNOWN_METHOD || rc > POCKETIPC_ERR_UNSUPPORTED) {
            rc = POCKETIPC_ERR_BACKEND;
            message = "the app answered with an unknown error";
        }
        pocketipc_server_reply(s, c, pocketipc_error_response(id, rc, message ? message : "refused"));
        return;
    }
    if (!result) {
        result = cJSON_CreateObject();
    }
    out = cJSON_PrintUnformatted(result);
    if (!out) {
        cJSON_Delete(result);
        pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_BACKEND,
                                                              "the app's answer could not be written"));
        return;
    }
    if (strlen(out) > app_ipc_result_max(method)) {
        ipc_stats.too_large++;
        LOG_WARN("app method %s: result of %zu bytes over the limit of %zu", method, strlen(out),
                 app_ipc_result_max(method));
        cJSON_free(out);
        cJSON_Delete(result);
        pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_BACKEND,
                                                              "the app's answer is too large"));
        return;
    }
    cJSON_free(out);
    pocketipc_server_reply(s, c, pocketipc_response(id, result));
}

static void on_shell_request(struct pocketipc_server *s, struct pocketipc_client *c,
                             cJSON *req, void *user)
{
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(req, "id");
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(req, "method");
    const cJSON *params = cJSON_GetObjectItemCaseSensitive(req, "params");
    const char *method = cJSON_IsString(m) ? m->valuestring : "";
    cJSON *result = NULL;

    (void)user;
    /* A method of an app (app.h ipc_*): never one of the shell's own names,
     * and it neither wakes the screen nor counts as activity, except where
     * it opens its app (serve_app_method). A name no app owns goes on below
     * and ends as "unknown method", as it always did. */
    if (strncmp(method, "shell.", 6) != 0) {
        const struct pocketos_app *owner = app_ipc_owner(ipc_apps, ipc_app_count, method);

        if (owner) {
            serve_app_method(s, c, id, owner, method, params);
            return;
        }
    }
    /* A request that acts the way a person would - opening, going home,
     * pressing an action - is activity, and wakes a dark screen first, as a
     * touch would. Reading the state does neither, and a key goes through
     * the key's own gate (shell_kbd), so it only wakes, as a pressed one; a
     * test tap lands on the cover like a finger. */
    if (strcmp(method, "shell.info") != 0 && strcmp(method, "shell.audit") != 0 &&
        strcmp(method, "shell.screenshot") != 0 && strcmp(method, "shell.subscribe") != 0 &&
        strcmp(method, "shell.notify") != 0 &&
        strcmp(method, "shell.unsubscribe") != 0 && strcmp(method, "shell.key") != 0 &&
        strcmp(method, "shell.tap") != 0 && strcmp(method, "shell.lock") != 0) {
        shell_power_wake(method);
        shell_power_activity();
    }
    if (strcmp(method, "shell.info") == 0) {
        cJSON *list = cJSON_CreateArray();
        cJSON *display = cJSON_CreateObject();
        size_t k;

        result = cJSON_CreateObject();
        cJSON_AddNumberToObject(result, "api_version", 0);
        cJSON_AddStringToObject(result, "version", pocketlog_version());
        cJSON_AddStringToObject(result, "build", pocketlog_build_id());
        for (k = 0; k < APP_COUNT; k++) {
            cJSON *a = cJSON_CreateObject();

            cJSON_AddStringToObject(a, "id", apps[k]->id);
            cJSON_AddStringToObject(a, "name", apps[k]->name);
            /* A page of another app (DS §47): no launcher cell, and its way
             * back is to that app. */
            if (page_parent(apps[k])) {
                cJSON_AddStringToObject(a, "page_of", page_parent(apps[k])->id);
            }
            cJSON_AddItemToArray(list, a);
        }
        cJSON_AddItemToObject(result, "apps", list);
        cJSON_AddStringToObject(result, "current", sh.app ? sh.app->id : "home");
        {
            /* What runs behind other screens, as the apps said (DS §51), and
             * whether the cluster's mark for it is up: the mark takes no
             * touch, so its words are here. */
            cJSON *bg = cJSON_CreateArray();
            int i;

            for (i = 0; i < sh.background_count; i++) {
                cJSON *o = cJSON_CreateObject();

                cJSON_AddStringToObject(o, "app", sh.background[i].id);
                cJSON_AddStringToObject(o, "label", sh.background[i].label);
                cJSON_AddStringToObject(o, "help", sh.background[i].help);
                cJSON_AddStringToObject(o, "shown", sh.status_bg[i] ? lv_label_get_text(sh.status_bg[i]) : "");
                cJSON_AddItemToArray(bg, o);
            }
            cJSON_AddItemToObject(result, "background", bg);
            {
                /* The stronger mark (app.h pocketos_shell_set_live) */
                cJSON *l = cJSON_AddObjectToObject(result, "live");

                cJSON_AddStringToObject(l, "label", shell_live_label());
                cJSON_AddBoolToObject(l, "running", shell_live_running());
                cJSON_AddBoolToObject(l, "mark", shell_live_mark_visible());
                cJSON_AddBoolToObject(l, "sheet", shell_live_sheet_visible());
            }
            cJSON_AddBoolToObject(result, "background_mark",
                                  sh.status_bg[0] && !lv_obj_has_flag(sh.status_bg[0], LV_OBJ_FLAG_HIDDEN));
        }
        cJSON_AddStringToObject(result, "theme", pos_theme_current_def()->id);
        cJSON_AddItemToObject(result, "hardware", hardware_json());
        cJSON_AddStringToObject(result, "mode", pos_mode_name(pos_theme_current_mode()));
        cJSON_AddStringToObject(result, "text_size", pos_text_size_name(pos_theme_current_text_size()));
        cJSON_AddItemToObject(result, "power", power_json());
        cJSON_AddItemToObject(result, "back_key", evkey_json(&back_key_dev));
        cJSON_AddItemToObject(result, "timezone", timezone_json());
        cJSON_AddItemToObject(result, "debug_overlay", overlay_json());
        cJSON_AddItemToObject(result, "notice", notice_json());
        if (sh.header_title) {
            cJSON_AddStringToObject(result, "title", lv_label_get_text(sh.header_title));
        }
        cJSON_AddNumberToObject(display, "width", sh.display.geometry.width);
        cJSON_AddNumberToObject(display, "height", sh.display.geometry.height);
        cJSON_AddStringToObject(display, "backend", sh.backend_name);
        rotation_to_json(display);
        cJSON_AddItemToObject(result, "display", display);
        {
            /* The status chrome in force for the current screen (DS §30,
             * §36): the policy, where the content area starts (the top
             * edge: no policy reserves a row), and the cluster as drawn. */
            cJSON *chrome = cJSON_CreateObject();
            cJSON *cluster = cJSON_CreateObject();
            const struct chrome_rect *reserve =
                sh.app && !shell_lock_is_locked() ? &sh.cluster_reserve_app : &sh.cluster_reserve_env;
            lv_area_t a;

            lv_obj_update_layout(sh.cluster);
            lv_obj_get_coords(sh.cluster, &a);
            cJSON_AddStringToObject(chrome, "policy", chrome_name(sh.chrome));
            cJSON_AddBoolToObject(chrome, "fullscreen", sh.app_fullscreen);
            cJSON_AddNumberToObject(chrome, "content_y", lv_obj_get_y(sh.content));
            cJSON_AddNumberToObject(chrome, "content_h", lv_obj_get_height(sh.content));
            /* shown: the chrome's, but for the lock over a fullscreen app,
             * which shows the cluster (cluster_fit). The box is where it is
             * drawn now; reserve is the widest box it can take on this
             * screen, which the rows under it keep clear of. */
            cJSON_AddBoolToObject(cluster, "shown", sh.cluster_shown);
            cJSON_AddNumberToObject(cluster, "x", a.x1);
            cJSON_AddNumberToObject(cluster, "y", a.y1);
            cJSON_AddNumberToObject(cluster, "w", lv_area_get_width(&a));
            cJSON_AddNumberToObject(cluster, "h", lv_area_get_height(&a));
            cJSON_AddBoolToObject(cluster, "clock", !lv_obj_has_flag(sh.status_clock, LV_OBJ_FLAG_HIDDEN));
            cJSON_AddNumberToObject(cluster, "reserve_x", reserve->x);
            cJSON_AddNumberToObject(cluster, "reserve_w", reserve->w);
            cJSON_AddItemToObject(chrome, "cluster", cluster);
            {
                /* The radio chip as drawn: its box, the box its text gets,
                 * and the line that text needs (tests/chrome_shell_test.sh
                 * holds content_h >= line_h in every state). */
                cJSON *chip = cJSON_CreateObject();
                const lv_font_t *font = lv_obj_get_style_text_font(sh.status_radio, LV_PART_MAIN);

                cJSON_AddNumberToObject(chip, "h", lv_obj_get_height(sh.status_radio));
                cJSON_AddNumberToObject(chip, "content_h", lv_obj_get_content_height(sh.status_radio));
                cJSON_AddNumberToObject(chip, "line_h", lv_font_get_line_height(font));
                cJSON_AddNumberToObject(chip, "y", lv_obj_get_y(sh.status_radio));
                cJSON_AddStringToObject(chip, "text", lv_label_get_text(sh.status_radio));
                cJSON_AddItemToObject(chrome, "chip", chip);
            }
            if (sh.app_root && sh.app_body) {
                /* The app's header and the first pixel of its body, so a
                 * test can hold both clear of the cluster without knowing a
                 * number of the layout. The header is the one this open
                 * built, never "the root's first child": an app that draws
                 * its own top row in landscape (app.h `header`) has none,
                 * and asking LVGL about a child that is not there halted the
                 * shell for good (2026-09-28). */
                lv_obj_t *header = sh.app_header;
                lv_obj_t *body = sh.app_body;
                cJSON *h = cJSON_CreateObject();

                lv_obj_update_layout(sh.app_root);
                cJSON_AddBoolToObject(h, "present", header != NULL && !sh.app_fullscreen);
                /* The navigation mode in force (DS §68) and, where the
                 * shell's back corner is on screen, its box. */
                cJSON_AddStringToObject(h, "nav", chrome_nav_name(sh.nav));
                if (!sh.app_fullscreen && (header || sh.app_corner)) {
                    struct pos_insets top = pos_display_bar_insets(pocketui_display_geometry(), POS_EDGE_TOP);
                    struct chrome_rect box;
                    cJSON *c = cJSON_CreateObject();

                    chrome_back_corner_box(top.left, &box);
                    cJSON_AddNumberToObject(c, "w", box.w);
                    cJSON_AddNumberToObject(c, "h", box.h);
                    cJSON_AddBoolToObject(c, "floating", sh.app_corner != NULL);
                    cJSON_AddItemToObject(h, "corner", c);
                }
                if (sh.header_slot) {
                    lv_obj_get_coords(sh.header_slot, &a);
                    cJSON_AddNumberToObject(h, "slot_x", a.x1);
                    cJSON_AddNumberToObject(h, "slot_w", lv_area_get_width(&a));
                }
                if (header) {
                    lv_obj_get_coords(header, &a);
                    cJSON_AddNumberToObject(h, "y", a.y1);
                    cJSON_AddNumberToObject(h, "h", lv_area_get_height(&a));
                    cJSON_AddNumberToObject(h, "content_x2",
                                            a.x2 - lv_obj_get_style_pad_right(header, LV_PART_MAIN));
                    cJSON_AddNumberToObject(h, "pad_left", lv_obj_get_style_pad_left(header, LV_PART_MAIN));
                    cJSON_AddNumberToObject(h, "pad_right", lv_obj_get_style_pad_right(header, LV_PART_MAIN));
                } else {
                    lv_obj_get_coords(body, &a);
                    cJSON_AddNumberToObject(h, "y", a.y1);
                    cJSON_AddNumberToObject(h, "h", 0);
                }
                if (sh.header_hint) {
                    lv_obj_get_coords(sh.header_hint, &a);
                    cJSON_AddNumberToObject(h, "hint_x2", a.x2);
                    cJSON_AddStringToObject(h, "hint", lv_label_get_text(sh.header_hint));
                }
                lv_obj_get_coords(body, &a);
                cJSON_AddNumberToObject(h, "body_y", a.y1);
                cJSON_AddNumberToObject(h, "body_content_x", a.x1 + lv_obj_get_style_pad_left(body, LV_PART_MAIN));
                cJSON_AddNumberToObject(h, "body_content_y", a.y1 + lv_obj_get_style_pad_top(body, LV_PART_MAIN));
                cJSON_AddNumberToObject(h, "body_content_w", lv_obj_get_content_width(body));
                cJSON_AddNumberToObject(h, "body_content_h", lv_obj_get_content_height(body));
                cJSON_AddItemToObject(chrome, "header", h);
            }
            cJSON_AddItemToObject(result, "chrome", chrome);
        }
        {
            /* The DOORS environment (DS §31): lock, launcher, Controls, art. */
            cJSON *lock = cJSON_CreateObject();
            cJSON *launcher = cJSON_CreateObject();
            cJSON *art = cJSON_CreateObject();
            struct home_info hi;

            cJSON_AddBoolToObject(lock, "locked", shell_lock_is_locked());
            cJSON_AddBoolToObject(lock, "opening", shell_lock_is_opening());
            cJSON_AddNumberToObject(lock, "engaged", shell_lock_engage_count());
            cJSON_AddNumberToObject(lock, "opened", shell_lock_open_count());
            cJSON_AddItemToObject(result, "lock", lock);
            cJSON_AddItemToObject(result, "app_ipc", app_ipc_json());
            home_info(&hi);
            cJSON_AddNumberToObject(launcher, "groups", hi.groups);
            cJSON_AddNumberToObject(launcher, "apps", hi.apps);
            cJSON_AddNumberToObject(launcher, "icons_art", hi.icons_art);
            cJSON_AddNumberToObject(launcher, "icons_fallback", hi.icons_fallback);
            cJSON_AddNumberToObject(launcher, "cell_width", hi.cell_w);
            cJSON_AddBoolToObject(launcher, "scrolls", hi.scrolls);
            cJSON_AddBoolToObject(launcher, "controls", controls_visible());
            {
                /* Where each app's cell is on the screen, for the bench and
                 * the tests: a tap there opens it. */
                cJSON *cells = cJSON_CreateArray();
                size_t k;

                for (k = 0; k < APP_COUNT; k++) {
                    lv_area_t a;

                    if (home_cell_area(apps[k]->id, &a)) {
                        cJSON *c = cJSON_CreateObject();

                        cJSON_AddStringToObject(c, "id", apps[k]->id);
                        cJSON_AddNumberToObject(c, "x", a.x1);
                        cJSON_AddNumberToObject(c, "y", a.y1);
                        cJSON_AddNumberToObject(c, "w", lv_area_get_width(&a));
                        cJSON_AddNumberToObject(c, "h", lv_area_get_height(&a));
                        cJSON_AddItemToArray(cells, c);
                    }
                }
                cJSON_AddItemToObject(launcher, "cells", cells);
            }
            {
                /* The folders (app groups): each one's cell on the
                 * launcher's page while it shows, and its size; which one
                 * is open; and where the keys are. */
                cJSON *folders = cJSON_CreateArray();
                bool shown = false;
                const char *focus = home_focus_id(&shown);
                int f;

                for (f = HOME_FOLDER_NONE + 1; f < HOME_FOLDER_COUNT; f++) {
                    const struct home_folder_def *def = home_folder_get((enum home_folder)f);
                    cJSON *o = cJSON_CreateObject();
                    lv_area_t a;

                    cJSON_AddStringToObject(o, "id", def->id);
                    cJSON_AddStringToObject(o, "name", def->name);
                    cJSON_AddNumberToObject(o, "apps", home_folder_size(def->id));
                    if (home_folder_area(def->id, &a)) {
                        cJSON_AddNumberToObject(o, "x", a.x1);
                        cJSON_AddNumberToObject(o, "y", a.y1);
                        cJSON_AddNumberToObject(o, "w", lv_area_get_width(&a));
                        cJSON_AddNumberToObject(o, "h", lv_area_get_height(&a));
                    }
                    cJSON_AddItemToArray(folders, o);
                }
                cJSON_AddItemToObject(launcher, "folders", folders);
                if (home_folder_current()) {
                    cJSON_AddStringToObject(launcher, "folder", home_folder_current());
                } else {
                    cJSON_AddNullToObject(launcher, "folder");
                }
                {
                    /* The Games Hub (DS §60): whether the open folder's
                     * page is the poster wall, and where its lobby is. */
                    lv_area_t la;

                    cJSON_AddBoolToObject(launcher, "hub", home_hub_showing());
                    if (home_hub_lobby_area(&la)) {
                        cJSON *lb = cJSON_CreateObject();

                        cJSON_AddNumberToObject(lb, "x", la.x1);
                        cJSON_AddNumberToObject(lb, "y", la.y1);
                        cJSON_AddNumberToObject(lb, "w", lv_area_get_width(&la));
                        cJSON_AddNumberToObject(lb, "h", lv_area_get_height(&la));
                        cJSON_AddItemToObject(launcher, "hub_lobby", lb);
                    }
                }
                cJSON_AddNumberToObject(launcher, "home_cells", hi.cells);
                cJSON_AddNumberToObject(launcher, "folder_cells", hi.folders);
                cJSON_AddNumberToObject(launcher, "favorite_cells", hi.favorites);
                cJSON_AddNumberToObject(launcher, "favorites_set", hi.favorites_set);
                cJSON_AddItemToObject(launcher, "favorites", favorites_json());
                if (home_favorite_picking() >= 0) {
                    cJSON_AddNumberToObject(launcher, "picker", home_favorite_picking() + 1);
                } else {
                    cJSON_AddNullToObject(launcher, "picker");
                }
                if (focus) {
                    cJSON_AddStringToObject(launcher, "focus", focus);
                } else {
                    cJSON_AddNullToObject(launcher, "focus");
                }
                cJSON_AddBoolToObject(launcher, "focus_shown", shown);
                cJSON_AddBoolToObject(launcher, "keys",
                                      lv_obj_get_group(sh.home) != NULL && pos_input_focused() == sh.home);
            }
            {
                /* The time and the date, which keep clear of the cluster. */
                lv_area_t t;
                lv_area_t d;

                if (home_header_area(&t, &d)) {
                    const lv_area_t *both[] = { &t, &d };
                    const char *const names[] = { "time", "date" };
                    size_t k;

                    for (k = 0; k < 2; k++) {
                        cJSON *hd = cJSON_CreateObject();

                        cJSON_AddNumberToObject(hd, "x", both[k]->x1);
                        cJSON_AddNumberToObject(hd, "y", both[k]->y1);
                        cJSON_AddNumberToObject(hd, "w", lv_area_get_width(both[k]));
                        cJSON_AddNumberToObject(hd, "h", lv_area_get_height(both[k]));
                        cJSON_AddItemToObject(launcher, names[k], hd);
                    }
                }
            }
            cJSON_AddItemToObject(result, "launcher", launcher);
            cJSON_AddStringToObject(art, "dir", art_dir());
            cJSON_AddBoolToObject(art, "background", sh.home_bg != NULL);
            cJSON_AddNumberToObject(art, "files_read", art_loads());
            cJSON_AddNumberToObject(art, "bytes_held", (double)art_bytes_held());
            cJSON_AddItemToObject(result, "art", art);
        }
    } else if (strcmp(method, "shell.open") == 0) {
        const cJSON *aid = params ? cJSON_GetObjectItemCaseSensitive(params, "id") : NULL;
        const struct pocketos_app *app = find_app(cJSON_IsString(aid) ? aid->valuestring : NULL);

        if (!app) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "unknown app id"));
            return;
        }
        /* Opening an app from outside is somebody at the bench or a script
         * acting for the owner: it opens the device too, without the door
         * sequence (shell_lock.h - the lock is not security). */
        shell_lock_open(false, "shell.open");
        app_open(app);
        result = cJSON_CreateObject();
        cJSON_AddStringToObject(result, "current", app->id);
    } else if (strcmp(method, "shell.action") == 0) {
        /* A hardware action by name (hw_actions.h): exactly what the key
         * that carries it does, lock and all. For the bench and the tests. */
        const cJSON *an = params ? cJSON_GetObjectItemCaseSensitive(params, "action") : NULL;
        enum hw_action a;
        enum hw_result r;
        int v;

        if (!cJSON_IsString(an) || hw_action_parse(an->valuestring, &a) != 0) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "action must be one of home, back, settings, "
                                                                  "terminal, wave, vision, rift, screenshot, "
                                                                  "volume_up|down, brightness_up|down, "
                                                                  "keyboard_light_up|down"));
            return;
        }
        r = hw_dispatch(a, "shell.action", &v);
        result = cJSON_CreateObject();
        cJSON_AddStringToObject(result, "action", hw_action_name(a));
        cJSON_AddStringToObject(result, "result", hw_result_name(r));
        if (v >= 0) {
            cJSON_AddNumberToObject(result, "value", v);
        }
        cJSON_AddStringToObject(result, "current", sh.app ? sh.app->id : "home");
    } else if (strcmp(method, "shell.key") == 0) {
        /* Raw keyboard-base events, {"raw": [0xB2, 0x32]}: bit 7 press, the
         * matrix code below. They take the physical key's own path
         * (shell_kbd_inject) - the key map, the modifiers, the stream, the
         * actions - which is how a key nobody can press remotely is tested
         * on the device. {"code": 50} is a press and its release. */
        const cJSON *raw = params ? cJSON_GetObjectItemCaseSensitive(params, "raw") : NULL;
        const cJSON *code = params ? cJSON_GetObjectItemCaseSensitive(params, "code") : NULL;
        uint8_t bytes[32];
        size_t n = 0;
        const cJSON *b;

        if (cJSON_IsArray(raw) && cJSON_GetArraySize(raw) > 0 &&
            (size_t)cJSON_GetArraySize(raw) <= sizeof(bytes)) {
            cJSON_ArrayForEach(b, raw)
            {
                if (!cJSON_IsNumber(b) || b->valuedouble < 1 || b->valuedouble > 255 ||
                    b->valuedouble != (double)b->valueint) {
                    n = 0;
                    break;
                }
                bytes[n++] = (uint8_t)b->valueint;
            }
        } else if (cJSON_IsNumber(code) && code->valuedouble >= 1 && code->valuedouble <= 127 &&
                   code->valuedouble == (double)code->valueint) {
            bytes[n++] = (uint8_t)(0x80 | code->valueint);
            bytes[n++] = (uint8_t)code->valueint;
        }
        if (n == 0) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "raw must be 1..32 bytes 1..255, or code 1..127"));
            return;
        }
        result = cJSON_CreateObject();
        cJSON_AddNumberToObject(result, "taken", (double)shell_kbd_inject(bytes, n));
        cJSON_AddStringToObject(result, "current", sh.app ? sh.app->id : "home");
    } else if (strcmp(method, "shell.home") == 0) {
        shell_lock_open(false, "shell.home");
        pocketos_shell_go_home();
        result = cJSON_CreateObject();
        cJSON_AddStringToObject(result, "current", "home");
    } else if (strcmp(method, "shell.folder") == 0) {
        /* A launcher folder (home.h): {"id": "games"} opens it at home,
         * {"id": ""} goes back to the launcher's own page. For the bench and
         * the tests; a person taps the folder's cell. */
        const cJSON *fid = params ? cJSON_GetObjectItemCaseSensitive(params, "id") : NULL;

        if (!cJSON_IsString(fid)) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "id must be a folder id or \"\""));
            return;
        }
        if (fid->valuestring[0]) {
            if (home_folder_size(fid->valuestring) <= 0) {
                pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                      "no such folder, or nothing in it"));
                return;
            }
            shell_lock_open(false, "shell.folder");
            if (sh.app || controls_visible()) {
                pocketos_shell_go_home();
            }
            home_folder_open(fid->valuestring);
        } else {
            home_folder_close();
        }
        result = cJSON_CreateObject();
        if (home_folder_current()) {
            cJSON_AddStringToObject(result, "folder", home_folder_current());
        } else {
            cJSON_AddNullToObject(result, "folder");
        }
    } else if (strcmp(method, "shell.favorite") == 0) {
        /* A launcher favorite (home.h), slots counted from 1:
         * {"slot": 2, "id": "rift"} gives slot 2 RIFT, {"slot": 2, "id": ""}
         * clears it, {"slot": 2, "pick": true} opens its picker at home. For
         * the bench and the tests; a person long-presses the slot. */
        const cJSON *sl = params ? cJSON_GetObjectItemCaseSensitive(params, "slot") : NULL;
        const cJSON *fid = params ? cJSON_GetObjectItemCaseSensitive(params, "id") : NULL;
        const cJSON *pick = params ? cJSON_GetObjectItemCaseSensitive(params, "pick") : NULL;
        int slot = cJSON_IsNumber(sl) ? sl->valueint - 1 : -1;

        if (!cJSON_IsNumber(sl) || slot < 0 || slot >= HOME_FAVORITES || (double)(slot + 1) != sl->valuedouble) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "slot must be 1, 2 or 3"));
            return;
        }
        if (cJSON_IsTrue(pick)) {
            shell_lock_open(false, "shell.favorite");
            if (sh.app || controls_visible()) {
                pocketos_shell_go_home();
            }
            if (!home_favorite_pick(slot)) {
                pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                      "nothing to offer for this slot"));
                return;
            }
        } else if (cJSON_IsString(fid)) {
            int r = home_favorite_set(slot, fid->valuestring);

            if (r < 0) {
                pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                      r == -2 ? "another favorite holds that app"
                                                                              : "no such app installed"));
                return;
            }
        } else {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "id must be an app id or \"\", or pick true"));
            return;
        }
        result = cJSON_CreateObject();
        cJSON_AddItemToObject(result, "favorites", favorites_json());
        if (home_favorite_picking() >= 0) {
            cJSON_AddNumberToObject(result, "picker", home_favorite_picking() + 1);
        } else {
            cJSON_AddNullToObject(result, "picker");
        }
    } else if (strcmp(method, "shell.lock") == 0) {
        shell_lock_engage("shell.lock");
        result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "locked", shell_lock_is_locked());
    } else if (strcmp(method, "shell.unlock") == 0) {
        const cJSON *an = params ? cJSON_GetObjectItemCaseSensitive(params, "animate") : NULL;

        shell_lock_open(cJSON_IsTrue(an), "shell.unlock");
        result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "locked", shell_lock_is_locked());
    } else if (strcmp(method, "shell.controls") == 0) {
        const cJSON *show = params ? cJSON_GetObjectItemCaseSensitive(params, "show") : NULL;

        if (show && !cJSON_IsBool(show)) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "show must be true or false"));
            return;
        }
        if (cJSON_IsFalse(show)) {
            if (controls_visible()) {
                controls_close();
            }
        } else {
            shell_lock_open(false, "shell.controls");
            controls_open();
        }
        result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "controls", controls_visible());
    } else if (strcmp(method, "shell.screenshot") == 0) {
        const cJSON *p = params ? cJSON_GetObjectItemCaseSensitive(params, "path") : NULL;

        if (!cJSON_IsString(p)) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "path required"));
            return;
        }
        lv_refr_now(NULL);
        if (screenshot_save(p->valuestring) < 0) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_BACKEND,
                                                                  "screenshot failed"));
            return;
        }
        result = cJSON_CreateObject();
        cJSON_AddStringToObject(result, "path", p->valuestring);
    } else if (strcmp(method, "shell.theme") == 0) {
        const cJSON *th = params ? cJSON_GetObjectItemCaseSensitive(params, "theme") : NULL;
        const cJSON *md = params ? cJSON_GetObjectItemCaseSensitive(params, "mode") : NULL;
        char why[128];
        int fallback;

        if (!cJSON_IsString(th) && !cJSON_IsString(md)) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "theme or mode required"));
            return;
        }
        fallback = shell_set_theme(cJSON_IsString(th) ? th->valuestring : NULL,
                                   cJSON_IsString(md) ? md->valuestring : NULL, why, sizeof(why)) < 0;
        result = cJSON_CreateObject();
        cJSON_AddStringToObject(result, "theme", pos_theme_current_def()->id);
        cJSON_AddStringToObject(result, "mode", pos_mode_name(pos_theme_current_mode()));
        cJSON_AddBoolToObject(result, "fallback", fallback);
        cJSON_AddStringToObject(result, "reason", why);
    } else if (strcmp(method, "shell.audit") == 0) {
        result = audit_json();
    } else if (strcmp(method, "shell.text_size") == 0) {
        const cJSON *sz = params ? cJSON_GetObjectItemCaseSensitive(params, "size") : NULL;
        enum pos_text_size size;

        if (sz) {
            if (!cJSON_IsString(sz) || pos_text_size_parse(sz->valuestring, &size) < 0) {
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_INVALID_PARAMS, "size must be small, medium or large"));
                return;
            }
            if (shell_set_text_size(size, true) < 0) {
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_BACKEND, "text size applied but could not be stored"));
                return;
            }
        }
        result = cJSON_CreateObject();
        cJSON_AddStringToObject(result, "size", pos_text_size_name(pos_theme_current_text_size()));
        cJSON_AddBoolToObject(result, "pending", sh.text_size_pending);
    } else if (strcmp(method, "shell.rotation") == 0) {
        const cJSON *md = params ? cJSON_GetObjectItemCaseSensitive(params, "mode") : NULL;
        enum orientation_mode mode;

        if (md) {
            if (!cJSON_IsString(md) || orientation_mode_parse(md->valuestring, &mode) < 0) {
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_INVALID_PARAMS, "mode must be automatic, portrait or landscape"));
                return;
            }
            if (pocketos_shell_set_rotation_mode((enum pocketos_rotation_mode)mode) < 0) {
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_BACKEND, "rotation mode could not be stored"));
                return;
            }
        }
        result = cJSON_CreateObject();
        rotation_to_json(result);
    } else if (strcmp(method, "shell.brightness") == 0) {
        const cJSON *p = params ? cJSON_GetObjectItemCaseSensitive(params, "percent") : NULL;
        int pct;

        if (p) {
            /* Exactly an integer in range: a method that changes the panel
             * does not round or clamp a request it was not given. */
            if (!cJSON_IsNumber(p) || !(p->valuedouble >= BRIGHTNESS_MIN_PCT) ||
                !(p->valuedouble <= BRIGHTNESS_MAX_PCT) ||
                p->valuedouble != (double)(int)p->valuedouble) {
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_INVALID_PARAMS, "percent must be an integer 10..100"));
                return;
            }
            if (!sh.brightness.supported) {
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_UNSUPPORTED, "no brightness control on this display"));
                return;
            }
            if (pocketos_shell_brightness_set((int)p->valuedouble) < 0) {
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_BACKEND, "brightness could not be applied"));
                return;
            }
        }
        pct = pocketos_shell_brightness_get();
        result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "supported", sh.brightness.supported);
        if (pct >= 0) {
            cJSON_AddNumberToObject(result, "percent", pct);
        } else {
            cJSON_AddNullToObject(result, "percent");
        }
        cJSON_AddNumberToObject(result, "min", BRIGHTNESS_MIN_PCT);
        cJSON_AddNumberToObject(result, "max", BRIGHTNESS_MAX_PCT);
        cJSON_AddNumberToObject(result, "step", BRIGHTNESS_STEP_PCT);
        if (sh.brightness.supported) {
            cJSON_AddStringToObject(result, "device", sh.brightness.name);
        } else {
            cJSON_AddNullToObject(result, "device");
        }
    } else if (strcmp(method, "shell.volume") == 0) {
        const cJSON *p = params ? cJSON_GetObjectItemCaseSensitive(params, "percent") : NULL;
        const cJSON *m = params ? cJSON_GetObjectItemCaseSensitive(params, "muted") : NULL;

        /* Both checked before either is applied: a request is taken whole or
         * not at all. */
        if (p && (!cJSON_IsNumber(p) || !(p->valuedouble >= VOLUME_MIN_PCT) ||
                  !(p->valuedouble <= VOLUME_MAX_PCT) ||
                  p->valuedouble != (double)(int)p->valuedouble ||
                  (int)p->valuedouble % VOLUME_STEP_PCT != 0)) {
            pocketipc_server_reply(s, c, pocketipc_error_response(
                id, POCKETIPC_ERR_INVALID_PARAMS, "percent must be 10..100 in steps of 10"));
            return;
        }
        if (m && !cJSON_IsBool(m)) {
            pocketipc_server_reply(s, c, pocketipc_error_response(
                id, POCKETIPC_ERR_INVALID_PARAMS, "muted must be true or false"));
            return;
        }
        if ((p && pocketos_shell_volume_set((int)p->valuedouble) < 0) ||
            (m && pocketos_shell_volume_set_muted(cJSON_IsTrue(m) ? 1 : 0) < 0)) {
            pocketipc_server_reply(s, c, pocketipc_error_response(
                id, POCKETIPC_ERR_BACKEND, "the volume could not be stored"));
            return;
        }
        result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "available", pocketos_shell_volume_available());
        cJSON_AddNumberToObject(result, "percent", sh.volume.percent);
        cJSON_AddBoolToObject(result, "muted", sh.volume.muted);
        cJSON_AddNumberToObject(result, "effective", volume_effective(&sh.volume));
        cJSON_AddNumberToObject(result, "min", VOLUME_MIN_PCT);
        cJSON_AddNumberToObject(result, "max", VOLUME_MAX_PCT);
        cJSON_AddNumberToObject(result, "step", VOLUME_STEP_PCT);
#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
    } else if (strcmp(method, "shell.tap") == 0) {
        /* x and y, or the text of a label shown (the clickable object
         * holding it is tapped, scrolled into view first). */
        const cJSON *x = params ? cJSON_GetObjectItemCaseSensitive(params, "x") : NULL;
        const cJSON *y = params ? cJSON_GetObjectItemCaseSensitive(params, "y") : NULL;
        const cJSON *text = params ? cJSON_GetObjectItemCaseSensitive(params, "text") : NULL;
        const cJSON *hold = params ? cJSON_GetObjectItemCaseSensitive(params, "hold_ms") : NULL;
        int hold_ms = cJSON_IsNumber(hold) ? hold->valueint : 80;
        int32_t tx = cJSON_IsNumber(x) ? x->valueint : -1;
        int32_t ty = cJSON_IsNumber(y) ? y->valueint : -1;

        if (cJSON_IsString(text) && test_tap_point(text->valuestring, &tx, &ty) < 0) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "no such text on the screen to tap"));
            return;
        }
        if (tx < 0 || ty < 0 || hold_ms < 1 || hold_ms > 5000 || test_tap_start(tx, ty, (uint32_t)hold_ms) < 0) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                  "x and y or text, hold_ms 1..5000, one tap at a time"));
            return;
        }
        result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "tapped", true);
        cJSON_AddNumberToObject(result, "x", tx);
        cJSON_AddNumberToObject(result, "y", ty);
#endif
    } else if (strcmp(method, "shell.power") == 0) {
        /* Power & Sleep (DS §52.4): reads, or sets either timeout, or the
         * lock at start. A request is taken whole or not at all. */
        const cJSON *so = params ? cJSON_GetObjectItemCaseSensitive(params, "screen_off_s") : NULL;
        const cJSON *al = params ? cJSON_GetObjectItemCaseSensitive(params, "auto_lock_s") : NULL;
        const cJSON *ls = params ? cJSON_GetObjectItemCaseSensitive(params, "lock_at_start") : NULL;

        if ((so && (!cJSON_IsNumber(so) || power_option_index(POWER_TIMER_SCREEN, so->valueint) < 0 ||
                    so->valuedouble != (double)so->valueint)) ||
            (al && (!cJSON_IsNumber(al) || power_option_index(POWER_TIMER_LOCK, al->valueint) < 0 ||
                    al->valuedouble != (double)al->valueint)) ||
            (ls && !cJSON_IsBool(ls))) {
            pocketipc_server_reply(s, c, pocketipc_error_response(
                id, POCKETIPC_ERR_INVALID_PARAMS,
                "screen_off_s one of 0 30 60 120 300 600, auto_lock_s one of 0 60 120 300 600 1800, "
                "lock_at_start true or false"));
            return;
        }
        if ((so && shell_power_set_timeout(POWER_TIMER_SCREEN, so->valueint) < 0) ||
            (al && shell_power_set_timeout(POWER_TIMER_LOCK, al->valueint) < 0) ||
            (ls && pocketos_shell_set_lock_at_start(cJSON_IsTrue(ls) ? 1 : 0) < 0)) {
            pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_BACKEND,
                                                                  "the setting could not be stored"));
            return;
        }
        result = power_json();
    } else if (strcmp(method, "shell.timezone") == 0) {
        const cJSON *zn = params ? cJSON_GetObjectItemCaseSensitive(params, "zone") : NULL;

        if (zn) {
            if (!cJSON_IsString(zn) || !tz_zone_find(zn->valuestring)) {
                pocketipc_server_reply(s, c, pocketipc_error_response(
                    id, POCKETIPC_ERR_INVALID_PARAMS, "zone must be one of the names Settings offers"));
                return;
            }
            if (pocketos_shell_set_timezone(zn->valuestring) < 0) {
                pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_BACKEND,
                                                                      "the zone could not be stored"));
                return;
            }
        }
        result = timezone_json();
    } else if (strcmp(method, "shell.debug_overlay") == 0) {
        const cJSON *en = params ? cJSON_GetObjectItemCaseSensitive(params, "enabled") : NULL;

        if (en) {
            if (!cJSON_IsBool(en)) {
                pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_INVALID_PARAMS,
                                                                      "enabled must be true or false"));
                return;
            }
            if (shell_overlay_set_enabled(cJSON_IsTrue(en)) < 0) {
                pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_BACKEND,
                                                                      "the setting could not be stored"));
                return;
            }
        }
        result = overlay_json();
    } else if (strcmp(method, "shell.notify") == 0) {
        /* A notice from outside the shell's own apps (docs/api/shell.md): a
         * service or a script with something to say. A tap opens `app` when
         * it names one of this build's. */
        const cJSON *title = params ? cJSON_GetObjectItemCaseSensitive(params, "title") : NULL;
        const cJSON *body = params ? cJSON_GetObjectItemCaseSensitive(params, "body") : NULL;
        const cJSON *source = params ? cJSON_GetObjectItemCaseSensitive(params, "source") : NULL;
        const cJSON *app = params ? cJSON_GetObjectItemCaseSensitive(params, "app") : NULL;
        struct pocketos_notice n;

        if (!cJSON_IsString(title) || !title->valuestring[0] || (body && !cJSON_IsString(body)) ||
            (source && !cJSON_IsString(source)) || (app && !cJSON_IsString(app))) {
            pocketipc_server_reply(s, c, pocketipc_error_response(
                id, POCKETIPC_ERR_INVALID_PARAMS, "title is required; title, body, source and app are strings"));
            return;
        }
        memset(&n, 0, sizeof(n));
        n.title = title->valuestring;
        n.body = body ? body->valuestring : NULL;
        n.source = source ? source->valuestring : "DOORS";
        n.app_id = app ? app->valuestring : NULL;
        n.accent = -1;
        pocketos_shell_notify(&n);
        result = notice_json();
    } else if (strcmp(method, "shell.subscribe") == 0) {
        pocketipc_client_set_subscribed(c, true);
        result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "subscribed", true);
    } else if (strcmp(method, "shell.unsubscribe") == 0) {
        pocketipc_client_set_subscribed(c, false);
        result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "subscribed", false);
    } else {
        pocketipc_server_reply(s, c, pocketipc_error_response(id, POCKETIPC_ERR_UNKNOWN_METHOD,
                                                              "unknown method"));
        return;
    }
    pocketipc_server_reply(s, c, pocketipc_response(id, result));
}

/* ---- main ------------------------------------------------------------- */

static void on_tick(lv_timer_t *timer)
{
    (void)timer;
    /* The only place the clock runtime is stepped. Once a second is plenty
     * for an alarm, whose resolution is a minute, and for a countdown, whose
     * last second is the only one anybody watches - and one stepper means an
     * alarm cannot fire twice because two callers both advanced it
     * (clock_runtime.h). */
    clock_runtime_step();
    status_update();
    shell_power_tick();
    shell_live_tick();
    /* A menu nobody can see is a menu nobody chose: the screen went dark
     * under it, so it goes, as Cancel. */
    if (shell_power_menu_visible() && shell_power_screen_off()) {
        shell_power_menu_close("screen off");
    }
    controls_tick();
    shot_reap();
    if (sh.app && sh.app->tick) {
        sh.app->tick(sh.app_priv);
    }
    if (sh.screenshot_pending) {
        /* first tick after start: let the layout settle, then capture */
        sh.screenshot_pending = 0;
        lv_refr_now(NULL);
        screenshot_save(sh.screenshot_path);
        lv_timer_set_period(sh.tick, 1000);
    }
}

/* The whole of applying an orientation: hand the same binary the same
 * arguments, in the same process. execv keeps the pid, so pos-supervise sees
 * no exit and counts no restart, and the settings the next start reads are
 * already written. Everything this image opened is closed first - the DRM
 * device above all, which the next one has to open as master - because only
 * a close-on-exec flag would do it otherwise, and LVGL's fd is not ours to
 * flag. If the exec fails the shell exits instead, and the supervisor starts
 * it again: one counted restart, same orientation, still no reboot.
 *
 * The lock goes across with it. A rotation can come from the keyboard base
 * being attached or removed while the device lies locked in a pocket, and
 * the lock is there to keep the pocket from opening apps; a restart that came
 * back open would defeat it. `locked` is the lock as the loop left it - a
 * door that was still opening counts as locked, so the owner swipes again
 * rather than finding it open. */
static void restart_in_place(bool locked, const struct pocketos_app *resume_app)
{
    char exe[PATH_MAX];
    ssize_t n;
    int fd;

    n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = '\0';
    } else {
        snprintf(exe, sizeof(exe), "%s", shell_argv[0]);
    }
    LOG_INFO("display: restarting in place (%s) to open the display at rotation %d%s%s", exe,
             pos_rotation_degrees(shell_display_next_rotation(&sh.display)), resume_app ? ", with " : "",
             resume_app ? resume_app->id : "");
    pocketlog_close();
    for (fd = 3; fd < 64; fd++) {
        close(fd);
    }
    setenv(RESUME_ENV, locked ? RESUME_LOCKED : RESUME_OPEN, 1);
    if (home_folder_current()) {
        setenv(RESUME_FOLDER_ENV, home_folder_current(), 1);
    } else {
        unsetenv(RESUME_FOLDER_ENV);
    }
    if (resume_app) {
        setenv(RESUME_APP_ENV, resume_app->id, 1);
    } else {
        unsetenv(RESUME_APP_ENV);
    }
    execv(exe, shell_argv);
    pocketlog_init("shell");
    LOG_ERROR("display: cannot re-execute %s (%s); exiting so the supervisor starts the shell again", exe,
              strerror(errno));
    pocketlog_close();
}

int main(int argc, char **argv)
{
    const char *open_id = NULL;
    const char *theme_arg = NULL;
    const char *mode_arg = NULL;
    const char *text_size_arg = NULL;
    const char *rotation_arg = NULL;
    bool no_lock = false;
    bool start_controls = false;
    bool resumed = false;
    bool resumed_locked = false;
    bool restart_locked = false;
    const char *resume;
    char resume_folder[32] = "";
    long exit_after_ms = -1;
    const char *audit_path = NULL;
    const struct pocketos_app *start_app = NULL;
    const struct pocketos_app *resume_app = NULL;
    int loaded;
    lv_display_t *disp;
    lv_obj_t *screen;
    uint32_t started;
    int i;

    {
        /* Which apps serve methods, and whether what they declare is sound
         * (app_ipc.h). An unsound declaration is a mistake in the build, and
         * the shell says so and does not start rather than serve it. First
         * of all, before the display, the clock's handoff or anything else
         * of a run exists: it needs nothing but the apps' own tables. */
        char why[200];
        size_t k;

        extra_app_count = app_probe_apps(extra_apps, EXTRA_APP_MAX);
        ipc_app_count = 0;
        for (k = 0; k < APP_COUNT; k++) {
            ipc_apps[ipc_app_count++] = apps[k];
        }
        for (k = 0; k < extra_app_count; k++) {
            ipc_apps[ipc_app_count++] = extra_apps[k];
        }
        if (app_ipc_check(ipc_apps, ipc_app_count, why, sizeof(why)) != 0) {
            fprintf(stderr, "doors-shell: app methods: %s: not starting\n", why);
            return 2;
        }
    }
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--open") == 0 && i + 1 < argc) {
            open_id = argv[++i];
        } else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            sh.screenshot_path = argv[++i];
        } else if (strcmp(argv[i], "--exit-after-ms") == 0 && i + 1 < argc) {
            exit_after_ms = atol(argv[++i]);
        } else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc) {
            theme_arg = argv[++i];
        } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            mode_arg = argv[++i];
        } else if (strcmp(argv[i], "--text-size") == 0 && i + 1 < argc) {
            text_size_arg = argv[++i];
        } else if (strcmp(argv[i], "--audit") == 0 && i + 1 < argc) {
            audit_path = argv[++i];
        } else if (strcmp(argv[i], "--rotation") == 0 && i + 1 < argc) {
            rotation_arg = argv[++i];
        } else if (strcmp(argv[i], "--no-lock") == 0) {
            no_lock = true;
        } else if (strcmp(argv[i], "--controls") == 0) {
            start_controls = true;
            no_lock = true;
        } else {
            fprintf(stderr, "usage: pocketos-shell [--open APP] [--screenshot F.png] [--exit-after-ms N]"
                            " [--theme ID] [--mode normal|outdoor|night] [--text-size small|medium|large] [--audit F.json]"
                            " [--rotation automatic|portrait|landscape] [--no-lock] [--controls]\n");
            return 2;
        }
    }

    shell_argv = argv;
    /* A start that is this shell re-executing itself for a rotation carries
     * a mark in its environment (restart_in_place). It is the same session
     * turning round, so the lock comes back as the mark says it was - no
     * lock where it was open, the lock where it was locked. The mark is read
     * before it is spent (unsetenv may free the string), and it is spent here,
     * so whatever starts after this one - a supervisor restart after a
     * crash - locks as a cold start does. */
    resume = getenv(RESUME_ENV);
    if (resume) {
        resumed_locked = strcmp(resume, RESUME_LOCKED) == 0;
        resumed = resumed_locked || strcmp(resume, RESUME_OPEN) == 0;
    }
    pocketlog_init("shell");
    pocketlog_install_crash_handler();
    if (resume && !resumed) {
        LOG_WARN("lock: resume mark '%.16s' not understood; starting as a cold start", resume);
    }
    unsetenv(RESUME_ENV);
    /* The folder the launcher had open, taken the same way and only from a
     * continuation: a cold start opens on the launcher's own page. */
    {
        const char *rf = getenv(RESUME_FOLDER_ENV);

        if (rf && resumed) {
            snprintf(resume_folder, sizeof(resume_folder), "%s", rf);
        }
        unsetenv(RESUME_FOLDER_ENV);
    }
    /* And the app this run opens with. A continuation decides that too: the
     * app its restart was for (RESUME_APP_ENV), or none - never --open
     * again, which the restart's argv still carries, so that leaving an app
     * that turned the display cannot open it again from the command line.
     * An app that runs in portrait only is part of the orientation decision
     * below, so it is created once, in portrait. */
    {
        const char *ra = getenv(RESUME_APP_ENV);

        if (resumed) {
            start_app = ra ? find_app(ra) : NULL;
            turned_for = start_app;
            if (ra && !start_app) {
                LOG_WARN("resume: no app %.32s in this build; back on the launcher", ra);
            }
        } else if (open_id) {
            start_app = find_app(open_id);
            if (!start_app) {
                LOG_WARN("unknown app %s", open_id);
            }
        }
        unsetenv(RESUME_APP_ENV);
    }
    /* The settings come first: the orientation is decided from them before
     * the display exists, because the display is rotated when it is opened.
     * The keyboard is probed in the same breath and for the same reason -
     * Automatic asks whether one is attached, and the answer has to be there
     * before the display is opened, not a second later. The probe needs no
     * LVGL: it takes the bus, asks the controller and gives an answer. */
    loaded = settings_init();
    /* Before anything reads a clock: every local time this run shows is in
     * the stored zone (tz_zones.h). */
    timezone_restore();
    shell_kbd_probe();
    shell_display_resolve(rotation_arg,
                          start_app && start_app->orientation == POCKETOS_APP_ORIENTATION_PORTRAIT ? start_app->id
                                                                                                   : NULL,
                          &sh.display);
    kbd_presence_set_listener(on_keyboard_presence, NULL);
    lv_init();
    disp = pocketos_platform_init(&sh.display.panel, &sh.display.geometry);
    if (!disp) {
        LOG_ERROR("display init failed");
        return 1;
    }
    /* From here on the display, the touch transform and every layout use this
     * one geometry, as the backend confirmed it - an external display's
     * shape included. */
    shell_display_opened(&sh.display);
    pocketui_set_display_geometry(&sh.display.geometry);
    {
        const struct pos_display_geometry *g = &sh.display.geometry;
        struct pos_insets bar = pos_display_bar_insets(g, POS_EDGE_TOP);

        LOG_INFO("display: %dx%d at rotation %d, corners %d,%d,%d,%d, status bar insets %d/%d",
                 (int)g->width, (int)g->height, pos_rotation_degrees(g->rotation), (int)g->corners.top_left,
                 (int)g->corners.top_right, (int)g->corners.bottom_right, (int)g->corners.bottom_left,
                 (int)bar.left, (int)bar.right);
    }
    sh.backend_name = POCKETOS_DISPLAY_NAME;
    /* After the display, so the stream's own device is created with one to
     * belong to; LVGL warns otherwise. The shell owns the stream and the
     * focus group, and adopts whatever key source the backend offers - an
     * app only ever sees a focused field (DS §17.4). */
    pos_input_init();
    if (pocketos_platform_keyboard()) {
        if (pos_input_add_source(pocketos_platform_keyboard())) {
            LOG_INFO("host keyboard adopted as an input source");
        } else {
            LOG_WARN("host keyboard not adopted; typing will not reach fields");
        }
    }
    /* The physical keyboard is a source of the same stream, pushing rather
     * than being adopted (DS §17.4, and KNOWN_ISSUES on LV_KEY_NEXT). No
     * keyboard attached is a normal outcome and says so once. This starts the
     * polling for a keyboard the probe found, and the watch that notices one
     * attached or removed later. */
    shell_kbd_create();
    pocketui_init();
    {
        /* Appearance never blocks boot: any failure here logs and falls back. */
        const char *theme = theme_arg ? theme_arg : settings_get("theme", NULL);
        const char *mode = mode_arg ? mode_arg : settings_get("display_mode", NULL);
        char why[128];

        if (loaded < 0) {
            LOG_WARN("settings file %s unreadable, using defaults; it is not written until it can be read",
                     settings_path());
        }
        if ((theme || mode) && pos_theme_apply(theme, mode, why, sizeof(why)) < 0) {
            LOG_WARN("stored theme rejected, using fallback: %s", why);
        }
        /* The text size after the theme, so its listener refills the styles
         * once more before anything is built; --text-size is for a run only
         * and is not stored. */
        pos_theme_select_text_size(stored_text_size(text_size_arg ? text_size_arg
                                                                  : settings_get("text_size", NULL)));
        LOG_INFO("appearance: theme %s mode %s text size %s (settings %s)", pos_theme_current_def()->id,
                 pos_mode_name(pos_theme_current_mode()), pos_text_size_name(pos_theme_current_text_size()),
                 loaded == 0 ? "loaded" : loaded == 1 ? "absent" : "unreadable");
    }
    /* After the settings are loaded and before anything is built: a caret
     * created now must already know whether it may blink (DS §12, §17.1). */
    pocketui_set_reduced_motion(pocketos_shell_reduced_motion() != 0);
    /* Also before the first frame, so a dimmed panel does not flash at the
     * boot level while the launcher draws. */
    brightness_restore();
    volume_restore();
    kbd_light_restore();
    screen = lv_screen_active();
    pocketui_style_screen(screen);
    sh.landscape = is_landscape(sh.display.geometry.rotation);
    /* The home photograph first, so everything else is drawn over it. Kept
     * for the whole run: the launcher is where every app returns to. */
    sh.home_bg = art_load_background("home", sh.landscape);
    sh.backdrop = lv_image_create(screen);
    pos_style_add(sh.backdrop, POS_STYLE_ENV_BG, 0);
    /* Centred: the panel's own size there (0,0), in the middle of an
     * external display, over the screen's plain ground (art.h). */
    lv_obj_align(sh.backdrop, LV_ALIGN_CENTER, 0, 0);
    lv_obj_remove_flag(sh.backdrop, LV_OBJ_FLAG_CLICKABLE);
    if (sh.home_bg) {
        lv_image_set_src(sh.backdrop, sh.home_bg);
    } else {
        lv_obj_add_flag(sh.backdrop, LV_OBJ_FLAG_HIDDEN);
    }
    status_cluster_create(screen);
    status_chip_fit();

    sh.content = lv_obj_create(screen);
    lv_obj_remove_style_all(sh.content);
    lv_obj_set_width(sh.content, LV_PCT(100));
    lv_obj_align(sh.content, LV_ALIGN_TOP_MID, 0, 0);
    /* The launcher's chrome, applied before the launcher is built (DS §30,
     * §36); an app opened below resolves its own. This sets the content's
     * top and height, and the box the launcher keeps clear of, so nothing
     * above sized it. */
    chrome_apply(chrome_resolve(POCKETOS_CHROME_DEFAULT, is_landscape(sh.display.geometry.rotation), true),
                 "home");
    {
        uint32_t t0 = lv_tick_get();

        home_build();
        LOG_INFO("launcher: built with Controls in %u ms", (unsigned)lv_tick_elaps(t0));
    }
    /* Home is what shows until something covers it: the keys are its. */
    home_keys_attach();

    /* One keyboard for the whole shell, built hidden and never rebuilt. It
     * sits on the screen rather than inside an app, so leaving an app cannot
     * take it with it and no app can hold a pointer to it (DS §17.4). */
    sh.keyboard = pos_keyboard_create(screen);
    if (sh.keyboard) {
        pos_keyboard_set_done_cb(sh.keyboard, on_keyboard_done, NULL);
    } else {
        LOG_WARN("touch keyboard unavailable; text entry will not work");
    }

    /* The lock: over the apps, the launcher and the keyboard, under the
     * status cluster and the alarm alert (shell_lock.h). The cluster is
     * brought over all of them here: it lies over the content area's top
     * row rather than above it. */
    {
        static const struct shell_lock_hooks hooks = { on_lock_engaged, on_lock_opened,
                                                        on_lock_revealing };

        uint32_t t0 = lv_tick_get();

        shell_lock_create(screen, sh.landscape, &hooks);
        lv_obj_move_foreground(sh.cluster);
        LOG_INFO("lock: built in %u ms", (unsigned)lv_tick_elaps(t0));
#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
        {
            const char *hold = getenv("POCKETOS_TEST_LOCK_HOLD");

            shell_lock_test_hold_at_door(hold && strcmp(hold, "door") == 0);
        }
#endif
    }

    /* The alarms, and the one alert that shows them. Both belong to the
     * shell and not to PocketClock: an alarm has to ring with the app shut,
     * and there is no background app to ring it (ADR-002, clock_runtime.h).
     * Built after the keyboard so it sits above it. */
    shell_alarm_create(screen);
    switch (clock_runtime_init(shell_alarm_sync)) {
    case 0:
        LOG_INFO("clock: %d alarm(s) loaded",
                 clock_alarm_count(clock_runtime_engine()));
        break;
    case 1:
        break; /* nothing stored yet */
    default:
        LOG_WARN("clock: stored alarms could not be read; starting with none");
        break;
    }
    /* Whether this start is a continuation. Worth a line either way: the
     * handoff is the only evidence that a rotation kept a running stopwatch
     * or countdown, which is otherwise invisible in a log. */
    switch (clock_runtime_handoff_result()) {
    case 0:
        LOG_INFO("clock: runtime state taken from the shell before this one");
        break;
    case 1:
        break; /* the first shell of this boot, or the last one crashed */
    default:
        LOG_WARN("clock: the handoff from the shell before this one could not "
                 "be used; the stored alarms stand on their own");
        break;
    }

    /* Back in the folder that was open when the shell turned round - under
     * the app the restart was for, when it was for one, so that leaving the
     * app comes back to the page it was opened from. */
    if (resume_folder[0] && !start_controls) {
        if (home_folder_open(resume_folder)) {
            LOG_INFO("launcher: folder %s open again after the restart", resume_folder);
        }
    }
    if (start_app) {
        app_open(start_app);
        if (resumed) {
            LOG_INFO("open app %s again after the restart", start_app->id);
        }
    }
    if (start_controls && !sh.app) {
        controls_open();
    }
    /* A continuation decides before the arguments do: the restart keeps the
     * argv, so a shell started with --no-lock or --open and locked since is
     * locked again after it turns, not opened by its own command line. */
    if (resumed_locked) {
        shell_lock_engage("rotation restart, locked before it");
    } else if (no_lock || open_id || resumed || strcmp(settings_get(LOCK_SETTING, "1"), "0") == 0) {
        LOG_INFO("lock: not engaged at start (%s)", resumed   ? "rotation restart"
                                                    : no_lock ? "--no-lock"
                                                    : open_id ? "--open"
                                                              : LOCK_SETTING "=0");
    } else {
        shell_lock_engage("start");
    }
    /* Power & Sleep, and the developer overlay (DS §52): last of the things
     * on screen, so the cover is over all of them and the overlay over all
     * but the cover. */
    {
        static const struct shell_power_hooks power_hooks = { power_hold, power_locked, power_lock,
                                                              power_urgent, power_woke };
        static const struct shell_evkey_config power_cfg = { "power key", SHELL_POWER_KEY_ENV, KEY_POWER,
                                                             "KEY_POWER", "for the menu" };
        static const struct shell_evkey_hooks power_key_hooks = { NULL, on_power_short, on_power_long };
        static const struct shell_evkey_config back_cfg = { "boot key", SHELL_BACK_KEY_ENV, KEY_BACK, "KEY_BACK",
                                                            "for Home" };
        static const struct shell_evkey_hooks back_key_hooks = { on_back_press, on_back_short, on_back_long };

        {
            static const struct shell_live_hooks live_hooks = { live_open, live_let_go };

            shell_live_init(&live_hooks);
        }
        shell_power_init(&power_hooks);
        shell_overlay_init(sh.content);
        shell_evkey_init(&power_key_dev, &power_cfg, &power_key_hooks);
        shell_evkey_init(&back_key_dev, &back_cfg, &back_key_hooks);
    }
    environment_apply();
    sh.server = pocketipc_server_new("shell", on_shell_request, NULL);
    if (sh.server) {
        LOG_INFO("shell.* listening on %s", pocketipc_server_path(sh.server));
    } else {
        LOG_WARN("shell.* service unavailable: %s", strerror(errno));
    }
    status_update();
    sh.screenshot_pending = sh.screenshot_path != NULL;
    sh.tick = lv_timer_create(on_tick, 1000, NULL);
    /* The keyboard base's own keys, and the LEDs that say what the
     * microphone and the camera are doing. */
    shell_kbd_on_action(on_hw_action, NULL);
    shell_kbd_set_wake_gate(shell_power_gate);
    if (hw_activity_init(&sh.activity, proc_root(), sysfs_root()) == 0) {
        LOG_INFO("camera: no capture node found; the camera LED stays off");
    }
    on_activity(NULL);
    sh.activity_timer = lv_timer_create(on_activity, ACTIVITY_MS, NULL);
    lv_timer_set_period(sh.tick, sh.screenshot_pending ? 300 : 1000);

    /* After the display backend, so this wins over the handlers SDL installs
     * for itself in the simulator. */
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    started = lv_tick_get();
    for (;;) {
        uint32_t wait = lv_timer_handler();

        if (stop_requested) {
            LOG_INFO("stopping on signal");
            break;
        }
        if (restart_pending) {
            restart_locked = shell_lock_is_locked();
            /* An app's turn comes back in its app: the one waiting to be
             * created in portrait, or the one open as a portrait-only app
             * closed. Taken before the open app is closed below. */
            resume_app = turn_app ? turn_app : app_turn ? sh.app : NULL;
            break;
        }
        if (exit_after_ms >= 0 && (long)(lv_tick_get() - started) >= exit_after_ms) {
            /* --audit: what the run settled on, measured just before it ends. */
            if (audit_path) {
                audit_write(audit_path);
            }
            break;
        }
        if (sh.server) {
            pocketipc_server_poll(sh.server, 0);
        }
        pocketos_platform_sleep_ms(wait > 20 ? 20 : wait);
    }
    /* The open app is closed the ordinary way, so it persists what it holds
     * exactly as it would on any other exit. */
    app_close();
    /* No overlay refresh may run into a shell on its way out, and no press
     * of a board key: their descriptors are closed here, not left to the
     * exec. */
    shell_overlay_shutdown();
    shell_notice_shutdown();
    shell_evkey_shutdown(&power_key_dev);
    shell_evkey_shutdown(&back_key_dev);
    shell_power_menu_close("exit");
    /* Then what an app keeps running without its screen (the Terminal's
     * session): ended here, the ordinary way, because an exec would only
     * close its descriptors and leave its processes to nobody. */
    for (size_t i = 0; i < APP_COUNT; i++) {
        if (apps[i]->shutdown) {
            apps[i]->shutdown();
        }
    }
    /* The shell's own child, an F7 capture, for the same reason. */
    shot_finish();
    /* And then the one thing the app cannot persist, because it is not the
     * app's: a running stopwatch, a running countdown, a snooze. They are
     * elapsed time on the monotonic clock, which an exec does not disturb -
     * so when this exit is a rotation restarting the shell in place, the
     * clock the owner was watching carries on across it instead of starting
     * again from an empty engine (clock_runtime.h). The handoff is
     * boot-scoped, so a power cycle still ends all three, as it must. */
    switch (clock_runtime_handoff_save()) {
    case 0:
        LOG_INFO("clock: runtime state handed to the next shell");
        break;
    case 1:
        break; /* an idle clock: nothing to hand on, and no file left behind */
    default:
        LOG_WARN("clock: runtime state could not be handed on (%s); a running "
                 "stopwatch, countdown or snooze ends here", strerror(errno));
        break;
    }
    /* Before anything else on the way out: this is what puts the keyboard's
     * pin mux back the way it was found. */
    shell_kbd_destroy();
    pocketipc_server_free(sh.server);
    shell_ipc_shutdown();
    if (restart_pending) {
        /* What the next run opens at, for the log line: closing the app
         * above gave up any hold it had. */
        sh.display.portrait_app =
            resume_app && resume_app->orientation == POCKETOS_APP_ORIENTATION_PORTRAIT ? resume_app->id : NULL;
        restart_in_place(restart_locked, resume_app); /* returns only when the exec failed */
        return 1;
    }
    pocketlog_close();
    return 0;
}
