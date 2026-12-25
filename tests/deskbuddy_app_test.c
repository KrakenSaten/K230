/*
 * DeskBuddy in the running app: vision events handed to the real screen,
 * taps on the real buttons through a real LVGL pointer, keys through the
 * real stream, and the preferences and the guard log against a real store
 * in a temporary directory.
 *
 * The state machine's own suite (tests/db_brain_test.c) proves the rules.
 * This one proves what it cannot: that the screen follows the brain, that
 * the buttons do what they say, that what should be saved is saved and what
 * should not is not, that a closed app leaves no timer, no object and no
 * focus behind however often it is opened, that a sleeping face does not
 * repaint, and that the screen fits in portrait and landscape.
 *
 * The shell is not linked: this file hosts the app the way ui/shell/shell.c
 * does (a header and a padded body) and defines the app.h entry points.
 * Built by ui/shell/CMakeLists.txt beside the shell (host builds only) and
 * run by tests/deskbuddy_shell_test.sh.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "app.h"
#include "chrome.h"
#include "db_brain.h"
#include "db_guard.h"
#include "db_sound.h"
#include "db_store.h"
#include "deskbuddy_app.h"
#include "pocketui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

#define PANEL_W 568
#define PANEL_H 1232
#define STATUS_H                                                                                                  \
    chrome_height(chrome_resolve(app_deskbuddy.chrome,                                                            \
                                 pocketui_display_geometry()->width > pocketui_display_geometry()->height, false))

extern const struct pocketos_app app_deskbuddy;

static int failed;
static int checks;
static char state_dir[] = "/tmp/deskbuddy_app_testXXXXXX";

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    }
}

/* ---- the shell's side of app.h ------------------------------------------ */

static int reduced_motion;
static int keyboard_requests;
static int system_volume = 60; /* 0 while muted, as volume_effective() */

void pocketos_shell_set_status_hint(const char *text) { (void)text; }
void pocketos_shell_go_home(void) {}
int pocketos_shell_reduced_motion(void) { return reduced_motion; }
int pocketos_shell_volume_effective(void) { return system_volume; }
/* The board's clock is not set, until a test sets it. */
static int64_t system_day = -1;
int64_t pocketos_shell_system_day(void) { return system_day; }
/* The day, as Clock and RIFT would have the shell tell it. */
static struct pocketos_next_alarm fake_alarm;
static int fake_alarm_rc;
static int fake_unread = -1;
static char opened[24];
int pocketos_shell_next_alarm(struct pocketos_next_alarm *out)
{
    *out = fake_alarm;
    return fake_alarm_rc;
}
int pocketos_shell_unread(const char *app_id) { return strcmp(app_id, "rift") == 0 ? fake_unread : -1; }
int pocketos_shell_open_app(const char *id)
{
    snprintf(opened, sizeof(opened), "%s", id);
    return 0;
}
const char *pocketos_shell_radio_state(void) { return NULL; }
void pocketos_shell_keyboard_show(enum pocketos_kb_return ret, void (*on_done)(void *user), void *user)
{
    (void)ret;
    (void)on_done;
    (void)user;
    keyboard_requests++;
}
void pocketos_shell_keyboard_hide(void) { keyboard_requests++; }
int pocketos_shell_keyboard_visible(void) { return 0; }

/* The hold: the panel's rotation, as on the device; or, set >= 0, an
 * external display's (the unit held one way while the monitor stays put). */
static int external_hold = -1;

void pocketos_shell_orientation(struct pocketos_orientation *out)
{
    memset(out, 0, sizeof(*out));
    out->landscape = pocketui_display_geometry()->width > pocketui_display_geometry()->height;
    out->next_landscape = out->landscape;
    out->external = external_hold >= 0;
    out->hold_rotation = external_hold >= 0 ? external_hold : pos_rotation_degrees(pocketui_display_geometry()->rotation);
    out->hold_landscape = external_hold >= 0 ? external_hold % 180 != 0 : out->landscape;
}

/* ---- display and finger ------------------------------------------------ */

static uint8_t draw_buf[PANEL_W * 40 * 4];
static lv_indev_state_t finger_state = LV_INDEV_STATE_RELEASED;
static lv_point_t finger_point;
static lv_display_t *g_disp;

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)a;
    (void)px;
    lv_display_flush_ready(d);
}

static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->state = finger_state;
    data->point = finger_point;
}

static void demo_frame(void);

/* The test's own time, which the app's file of the session is in too. */
static int64_t test_ms(void)
{
    return (int64_t)lv_tick_get() + 1000000;
}

static void pump(int ms)
{
    int t;

    for (t = 0; t < ms; t += 5) {
        lv_tick_inc(5);
        lv_timer_handler();
        demo_frame();
    }
}

static void push_key(pos_key_t key)
{
    int t;

    pos_input_push_key(key);
    for (t = 0; t < 1000 && pos_input_queued() > 0; t += 5) {
        lv_tick_inc(5);
        lv_timer_handler();
    }
    pump(40);
}

static lv_point_t centre_of(lv_obj_t *obj)
{
    lv_area_t a;
    lv_point_t p;

    lv_obj_update_layout(obj);
    lv_obj_get_coords(obj, &a);
    p.x = a.x1 + lv_area_get_width(&a) / 2;
    p.y = a.y1 + lv_area_get_height(&a) / 2;
    return p;
}

static void tap_obj(lv_obj_t *obj)
{
    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        check("tap on a missing or hidden object", 0);
        return;
    }
    finger_point = centre_of(obj);
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(60);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(60);
}

static int timer_count(void)
{
    lv_timer_t *t;
    int n = 0;

    for (t = lv_timer_get_next(NULL); t; t = lv_timer_get_next(t)) {
        n++;
    }
    return n;
}

/* ---- the app, hosted the way the shell hosts it ------------------------ */

static lv_obj_t *g_content;
static lv_obj_t *app_root;
static lv_obj_t *app_body;
static void *app;

static void app_start(void)
{
    lv_obj_t *header;

    app_root = lv_obj_create(g_content);
    lv_obj_remove_style_all(app_root);
    lv_obj_set_size(app_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(app_root, LV_FLEX_FLOW_COLUMN);
    header = lv_obj_create(app_root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), POCKETUI_HEADER_H);
    app_body = lv_obj_create(app_root);
    lv_obj_remove_style_all(app_body);
    lv_obj_set_width(app_body, LV_PCT(100));
    lv_obj_set_flex_grow(app_body, 1);
    lv_obj_set_flex_flow(app_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(app_body, POCKETUI_PAD, 0);
    lv_obj_set_style_pad_top(app_body, POCKETUI_BODY_PAD_TOP, 0);
    lv_obj_add_flag(app_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(app_body, LV_DIR_VER);
    app = app_deskbuddy.create(app_body);
    pump(60);
}

static void app_stop(void)
{
    app_deskbuddy.destroy(app);
    app = NULL;
    lv_obj_delete(app_root);
    app_root = NULL;
    app_body = NULL;
    pump(60);
}

static const struct db_brain *brain(void)
{
    return deskbuddy_app_brain(app);
}

static const char *caption(void)
{
    lv_obj_t *c = deskbuddy_app_caption(app);

    return c ? lv_label_get_text(c) : "(missing)";
}

static int shows(lv_obj_t *obj, const char *text)
{
    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    return !text || strcmp(lv_label_get_text(lv_obj_get_child(obj, 0)), text) == 0;
}

/* The first eye's height as drawn: laid out first, since a size set by the
 * app is only a request until LVGL's next layout pass. */
static int32_t eye_h(void)
{
    lv_obj_t *eye = deskbuddy_app_eye(app, 0);

    lv_obj_update_layout(eye);
    return lv_obj_get_height(eye);
}

static int hidden(lv_obj_t *obj)
{
    return obj && lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static int stored(const char *file)
{
    char path[512];

    snprintf(path, sizeof(path), "%s/deskbuddy/%s", state_dir, file);
    return access(path, F_OK) == 0;
}

static int file_has(const char *file, const char *needle)
{
    char path[512];
    char text[8192];
    size_t n = 0;
    FILE *f;

    snprintf(path, sizeof(path), "%s/deskbuddy/%s", state_dir, file);
    f = fopen(path, "r");
    if (!f) {
        return 0;
    }
    n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = '\0';
    return strstr(text, needle) != NULL;
}

static void forget(void)
{
    char cmd[600];

    snprintf(cmd, sizeof(cmd), "rm -rf '%s/deskbuddy' '%s/run/deskbuddy'", state_dir, state_dir);
    if (system(cmd) != 0) {
        printf("note: could not clear the store\n");
    }
}

static void write_prefs(const char *text);

/* A fresh store with the camera on, as an owner who wants a guard has it. */
static void forget_seeing(void)
{
    forget();
    write_prefs("camera=1\n");
}

#include "games_frame.h"

static int32_t status_h(void)
{
    return STATUS_H;
}

/* ---- opening ---------------------------------------------------------------- */

static void test_open(void)
{
    int timers = timer_count();

    forget();
    app_start();
    check("the app returns its state", app != NULL);
    check("it opens in Companion, idle", brain() && brain()->state == DB_ST_IDLE);
    check("with no vision it says so, once, and runs blind", brain()->seen == DB_SEEN_UNAVAILABLE);
    check("it made exactly one timer", timer_count() == timers + 1 && deskbuddy_app_timer(app) != NULL);
    check("the three modes and Settings are offered",
          shows(deskbuddy_app_mode_button(app, DB_MODE_COMPANION), "BUDDY") &&
              shows(deskbuddy_app_mode_button(app, DB_MODE_GUARD), "GUARD") &&
              shows(deskbuddy_app_mode_button(app, DB_MODE_NIGHT), "NIGHT") &&
              shows(deskbuddy_app_settings_button(app), "Settings"));
    check("Companion has no guard button", hidden(deskbuddy_app_action_button(app)));
    check("but FEED and REST", shows(deskbuddy_app_feed_button(app), "FEED") &&
                                   shows(deskbuddy_app_rest_button(app), "REST"));
    check("no snack until FEED, no mouth on a calm face",
          hidden(deskbuddy_app_snack(app)) && hidden(deskbuddy_app_mouth(app)));
    check("both eyes are drawn", !hidden(deskbuddy_app_eye(app, 0)) && !hidden(deskbuddy_app_eye(app, 1)) &&
                                     eye_h() > 40);
    check("the night clock is not shown by day", hidden(deskbuddy_app_clock(app)));
    check("the settings are closed", hidden(deskbuddy_app_settings_panel(app)));
    check("the screen fits the body, every button whole", games_screen_fits(app_body, app_body, "portrait") == 0);
    app_deskbuddy.tick(app);
    app_stop();
    check("opening and closing wrote nothing", !stored(DB_STORE_PREFS) && !stored(DB_STORE_GUARD));
    check("closing left no timer behind", timer_count() == timers);
}

/* ---- companion ------------------------------------------------------------------ */

static void test_companion(void)
{
    int32_t open_h;

    forget();
    app_start();
    open_h = eye_h();
    deskbuddy_app_inject(app, DB_VISION_PERSON_DETECTED);
    check("somebody arrives: it wakes", brain()->state == DB_ST_WAKE);
    pump(250); /* the eyes grow into the new look over a few frames */
    check("the eyes open wide", eye_h() > open_h);
    pump(DB_WAKE_MS + 100);
    check("then it tries to recognise them", brain()->state == DB_ST_RECOGNIZING);
    deskbuddy_app_inject(app, DB_VISION_OWNER_RECOGNIZED);
    check("the owner: HELLO", brain()->state == DB_ST_OWNER_GREETING && strcmp(caption(), "HELLO") == 0);
    pump(250);
    check("with happy eyes, shorter than open ones", eye_h() < open_h);
    pump(DB_GREETING_MS + 100);
    check("the greeting ends by itself", brain()->state == DB_ST_IDLE && strcmp(caption(), "") == 0);
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    check("a stranger: a wary look and a question", brain()->state == DB_ST_UNKNOWN_REACTION &&
                                                        strcmp(caption(), "HM. WHO'S THIS?") == 0);
    pump(DB_UNKNOWN_REACTION_MS + 100);
    deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
    pump(DB_IDLE_SLEEP_MS + 1000);
    check("alone for DB_IDLE_SLEEP_MS: asleep, eyes shut", brain()->state == DB_ST_SLEEP &&
                                                            eye_h() < open_h / 4);
    tap_obj(deskbuddy_app_face(app));
    check("a tap on the face wakes it, gently", brain()->state == DB_ST_IDLE && brain()->react == DB_REACT_STIR);
    app_deskbuddy.tick(app);
    app_stop();
    check("Companion keeps no log", !stored(DB_STORE_GUARD));
}

/* ---- guard, through the buttons --------------------------------------------------- */

static void test_guard(void)
{
    lv_obj_t *action;

    forget_seeing();
    app_start();
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    action = deskbuddy_app_action_button(app);
    check("GUARD: disarmed, with an ARM button", brain()->state == DB_ST_GUARD_DISARMED && shows(action, "ARM") &&
                                                     strcmp(caption(), "GUARD OFF") == 0);
    check("and no FEED or REST: the guard is not a pet", hidden(deskbuddy_app_feed_button(app)) &&
                                                             hidden(deskbuddy_app_rest_button(app)));
    {
        lv_area_t face;
        lv_area_t btn;

        lv_obj_update_layout(app_body);
        lv_obj_get_coords(deskbuddy_app_face(app), &face);
        lv_obj_get_coords(action, &btn);
        /* The face grew over a button that appeared after it was sized,
         * once: a column packed from its foot measured nothing. */
        check("a button that appears pushes the face up, it is not covered by it", face.y2 < btn.y1);
    }
    tap_obj(action);
    check("ARM arms it (blind: nobody to wait for)", brain()->state == DB_ST_GUARD_ARMED && shows(action, "DISARM") &&
                                                         strcmp(caption(), "GUARD ARMED") == 0);
    app_deskbuddy.tick(app);
    check("the armed state is saved at once", file_has(DB_STORE_PREFS, "guard_armed=1") &&
                                                  file_has(DB_STORE_PREFS, "mode=guard"));
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    check("a stranger is noted", brain()->state == DB_ST_GUARD_UNKNOWN && strcmp(caption(), "VISITOR NOTED") == 0);
    deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
    app_deskbuddy.tick(app);
    check("the visit is saved", file_has(DB_STORE_GUARD, " unknown ") && !file_has(DB_STORE_GUARD, " owner "));
    deskbuddy_app_inject(app, DB_VISION_OWNER_RECOGNIZED);
    check("the owner back: the news, and a button to take it",
          brain()->state == DB_ST_GUARD_ALERT_PENDING && strcmp(caption(), "1 VISIT WHILE YOU WERE AWAY") == 0 &&
              shows(action, "SEEN IT"));
    tap_obj(action);
    check("SEEN IT: disarmed, nothing left to report", brain()->state == DB_ST_GUARD_DISARMED &&
                                                           db_guard_unacknowledged(brain()->log) == 0 &&
                                                           shows(action, "ARM"));
    app_deskbuddy.tick(app);
    check("the log is saved acknowledged, with the owner's return",
          file_has(DB_STORE_GUARD, " owner ") && file_has(DB_STORE_GUARD, " unknown -1 1 0") &&
              file_has(DB_STORE_PREFS, "guard_armed=0"));
    tap_obj(action);
    check("armed again", db_state_armed(brain()->state));
    tap_obj(action);
    check("DISARM by hand", brain()->state == DB_ST_GUARD_DISARMED);
    app_stop();
}

/* ---- close and reopen -------------------------------------------------------------- */

static void test_reopen(void)
{
    int timers;
    int ok = 1;
    int i;

    forget_seeing();
    app_start();
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    tap_obj(deskbuddy_app_action_button(app));
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    app_stop(); /* no tick: destroy() must save on its own */
    timers = timer_count();
    app_start();
    check("reopened: still in GUARD, still armed", brain()->state == DB_ST_GUARD_ARMED && brain()->prefs.guard_armed);
    check("with the visitor still in the log", db_guard_count(brain()->log) == 1 &&
                                                   db_guard_unacknowledged(brain()->log) == 1);
    app_stop();
    for (i = 0; i < 25; i++) {
        app_start();
        deskbuddy_app_inject(app, (enum db_vision_kind)(i % DB_VISION_KIND_COUNT));
        pump(i * 37 % 400);
        app_stop();
        ok &= timer_count() == timers && lv_obj_get_child_count(g_content) == 0u && pos_input_focused() == NULL;
    }
    check("25 open/close rounds mid-animation: no timer, object or focus left behind", ok);
    pump(5000);
    check("and nothing calls back into a closed app", timer_count() == timers);
}

/* ---- the visit sound ------------------------------------------------------------------ */

/* A backend that counts instead of sounding; busy refuses as pos-record does
 * while the last sound still plays. */
static int fake_ok = 1;
static int fake_busy;
static int fake_plays;
static int fake_volume;
static enum db_cue fake_cue;
static int fake_stops;

static int fake_available(void) { return fake_ok; }
static int fake_play(enum db_cue cue, int volume_percent)
{
    if (fake_busy) {
        return -1;
    }
    fake_cue = cue;
    fake_plays++;
    fake_volume = volume_percent;
    return 0;
}
static void fake_stop(void) { fake_stops++; }

static const struct db_sound_backend fake_sound = {
    .name = "fake", .available = fake_available, .play = fake_play, .stop = fake_stop, .why = "counts",
};

static const char *note_text(void);

/* Some label under obj holds this text. */
static int tree_has(lv_obj_t *obj, const char *text)
{
    uint32_t i;

    if (lv_obj_check_type(obj, &lv_label_class) && strstr(lv_label_get_text(obj), text)) {
        return 1;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        if (tree_has(lv_obj_get_child(obj, (int32_t)i), text)) {
            return 1;
        }
    }
    return 0;
}

static void set_guard_sound(bool on)
{
    tap_obj(deskbuddy_app_settings_button(app));
    if (brain()->prefs.on[DB_PREF_GUARD_SOUND] != on) {
        tap_obj(deskbuddy_app_toggle(app, DB_PREF_GUARD_SOUND));
    }
    tap_obj(deskbuddy_app_settings_done(app));
}

/* A visit that is over: gone for longer than the merge window. */
static void visit_over(void)
{
    deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
    pump(DB_VISIT_MERGE_MS + 50);
}

static void test_guard_sound(void)
{
    int i;
    int ok = 1;

    db_sound_set_backend(&fake_sound);
    setenv("DESKBUDDY_VISION", "none", 1);
    fake_plays = fake_stops = fake_busy = 0;
    fake_ok = 1;
    system_volume = 60;
    forget_seeing();
    app_start();
    tap_obj(deskbuddy_app_settings_button(app));
    check("Visit sound is a switch of its own, labelled for Guard, and starts OFF",
          shows(deskbuddy_app_toggle(app, DB_PREF_GUARD_SOUND), "OFF") &&
              !brain()->prefs.on[DB_PREF_GUARD_SOUND] &&
              tree_has(deskbuddy_app_settings_panel(app), "Visit sound \xC2\xB7 Guard"));
    check("the settings say a guard sees people, not who they are",
          tree_has(deskbuddy_app_settings_panel(app), "not who they are") &&
              tree_has(deskbuddy_app_settings_panel(app), "every visit is SOMEONE"));
    tap_obj(deskbuddy_app_settings_done(app));
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    tap_obj(deskbuddy_app_action_button(app));
    deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    check("off: a visit is logged and shown, and nothing sounds",
          db_guard_count(brain()->log) == 1 && strcmp(caption(), "VISITOR NOTED") == 0 && fake_plays == 0);
    visit_over();

    set_guard_sound(true);
    app_deskbuddy.tick(app);
    check("turned on, it is saved", file_has(DB_STORE_PREFS, "guard_sound=1"));
    check("turning it on plays nothing for the visit already logged", fake_plays == 0);
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    check("on: a new visit sounds once, at the system volume",
          fake_plays == 1 && fake_volume == 60 && db_guard_count(brain()->log) == 2 &&
              strcmp(caption(), "VISITOR NOTED") == 0);
    for (i = 0; i < 200; i++) {
        deskbuddy_app_inject(app, i & 1 ? DB_VISION_PERSON_DETECTED : DB_VISION_UNKNOWN_PERSON);
        pump(5);
    }
    check("a visitor who stays: no second sound", fake_plays == 1 && db_guard_count(brain()->log) == 2);
    deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
    pump(DB_VISIT_MERGE_MS / 2);
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    check("back within the merge window: the same visit, no sound", fake_plays == 1 &&
                                                                       db_guard_count(brain()->log) == 2);
    visit_over();

    /* The detector alone: somebody, waited on for an identity, then logged
     * as a person - and that is the visit that sounds. */
    deskbuddy_app_inject(app, DB_VISION_PERSON_DETECTED);
    check("a person seen: SOMEONE'S HERE, nothing logged or heard yet",
          strcmp(caption(), "SOMEONE'S HERE") == 0 && db_guard_count(brain()->log) == 2 && fake_plays == 1);
    pump(DB_GUARD_IDENTIFY_MS + 200);
    check("logged as a person after the wait, and that sounds once",
          fake_plays == 2 && db_guard_at(brain()->log, 0)->subject == DB_SUBJECT_PERSON &&
              strcmp(caption(), "VISITOR NOTED") == 0);
    visit_over();

    fake_busy = 1;
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    check("a sound that will not start costs nothing: the visit is logged and the guard watches on",
          fake_plays == 2 && db_guard_count(brain()->log) == 4 && strcmp(caption(), "VISITOR NOTED") == 0);
    fake_busy = 0;
    pump(2000);
    check("and it is not queued for later", fake_plays == 2);
    visit_over();

    system_volume = 0;
    pump(1100);
    check("muted: the armed guard says the sound will not be heard",
          strcmp(note_text(), "VISIT SOUND MUTED") == 0);
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    check("and a visit while muted plays nothing", fake_plays == 2 && db_guard_count(brain()->log) == 5);
    visit_over();
    system_volume = 60;
    pump(1100);
    check("unmuted: the note goes", strcmp(note_text(), "") == 0);
    fake_ok = 0;
    pump(1100);
    check("no sound on the unit: said too", strcmp(note_text(), "NO SOUND ON THIS UNIT") == 0);
    fake_ok = 1;
    pump(1100);

    deskbuddy_app_inject(app, DB_VISION_PERSON_DETECTED);
    tap_obj(deskbuddy_app_action_button(app)); /* DISARM, the person still unidentified */
    check("a visit logged by disarming is not announced", fake_plays == 2 && !db_state_armed(brain()->state));
    tap_obj(deskbuddy_app_action_button(app)); /* SEEN IT */
    deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    check("disarmed: nothing sounds", fake_plays == 2);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_COMPANION));
    for (i = 0; i < 3; i++) {
        deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
        pump(DB_VISIT_MERGE_MS + 50);
        deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
        pump(5000);
    }
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_NIGHT));
    for (i = 0; i < 3; i++) {
        deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
        pump(DB_VISIT_MERGE_MS + 50);
        deskbuddy_app_inject(app, DB_VISION_PERSON_DETECTED);
        pump(5000);
    }
    check("BUDDY and NIGHT never sound, with the switch on", fake_plays == 2);

    /* Armed, closed and opened again with somebody at the desk. */
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    tap_obj(deskbuddy_app_action_button(app));
    deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
    pump(100);
    i = fake_stops;
    app_stop();
    check("closing stops any sound still playing", fake_stops == i + 1);
    app_start();
    pump(1100);
    check("reopened armed: the visits already in the log are not played again",
          db_state_armed(brain()->state) && deskbuddy_app_sound_starts(app) == 0 && fake_plays == 2);
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    check("somebody already at the desk is still a visit, and it sounds",
          deskbuddy_app_sound_starts(app) == 1 && fake_plays == 3);
    app_stop();

    /* A burst of separate visits faster than any sound: the log takes each,
     * the speaker no more than one per step. */
    app_start();
    for (i = 0; i < 6; i++) {
        deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
        pump(DB_VISIT_MERGE_MS + 50);
        fake_busy = i > 0; /* the first chime still sounding */
        deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
        ok &= deskbuddy_app_sound_starts(app) == 1;
    }
    fake_busy = 0;
    pump(3000);
    check("visits while a chime still sounds are logged, never stacked or replayed", ok && fake_plays == 4);
    app_stop();
    unsetenv("DESKBUDDY_VISION");
    system_volume = 60;
    db_sound_set_backend(&db_sound_pos_record);
}

/* ---- settings ------------------------------------------------------------------------- */

static void test_settings(void)
{
    forget();
    app_start();
    tap_obj(deskbuddy_app_settings_button(app));
    check("SET opens the settings", !hidden(deskbuddy_app_settings_panel(app)));
    check("the day's and the modes' switches start ON", shows(deskbuddy_app_toggle(app, DB_PREF_NIGHT), "ON") &&
                                        shows(deskbuddy_app_toggle(app, DB_PREF_IDLE_ANIMATION), "ON"));
    tap_obj(deskbuddy_app_toggle(app, DB_PREF_NIGHT));
    check("a tap turns Night mode off", shows(deskbuddy_app_toggle(app, DB_PREF_NIGHT), "OFF") &&
                                            !brain()->prefs.on[DB_PREF_NIGHT]);
    tap_obj(deskbuddy_app_settings_done(app));
    check("DONE closes them", hidden(deskbuddy_app_settings_panel(app)));
    check("and NIGHT is no longer offered", hidden(deskbuddy_app_mode_button(app, DB_MODE_NIGHT)));
    tap_obj(deskbuddy_app_settings_button(app));
    push_key(LV_KEY_ESC);
    check("Esc closes them too", hidden(deskbuddy_app_settings_panel(app)));
    app_deskbuddy.tick(app);
    check("the choice is saved", file_has(DB_STORE_PREFS, "night=0"));
    app_stop();
    app_start();
    check("and still there after reopening", !brain()->prefs.on[DB_PREF_NIGHT] &&
                                                 hidden(deskbuddy_app_mode_button(app, DB_MODE_NIGHT)));
    app_stop();
}

/* ---- night -------------------------------------------------------------------------------- */

static void test_night(void)
{
    lv_obj_t *eye;

    forget();
    app_start();
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_NIGHT));
    eye = deskbuddy_app_eye(app, 0);
    check("NIGHT: the clock is shown", brain()->state == DB_ST_NIGHT_IDLE && !hidden(deskbuddy_app_clock(app)));
    check("an unset clock is dashes, never 1970", strcmp(lv_label_get_text(deskbuddy_app_clock(app)), "--:--") == 0);
    check("the eyes are dimmed", lv_obj_get_style_bg_opa(eye, 0) < LV_OPA_COVER);
    check("no guard button at night", hidden(deskbuddy_app_action_button(app)));
    deskbuddy_app_inject(app, DB_VISION_PERSON_DETECTED);
    check("somebody: the eyes open, still dim", brain()->state == DB_ST_NIGHT_PRESENCE &&
                                                   lv_obj_get_style_bg_opa(eye, 0) < LV_OPA_COVER);
    pump(DB_NIGHT_PRESENCE_MS + 100);
    check("and settle again", brain()->state == DB_ST_NIGHT_IDLE);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_COMPANION));
    check("back to Companion: full brightness, no clock", lv_obj_get_style_bg_opa(eye, 0) == LV_OPA_COVER &&
                                                            hidden(deskbuddy_app_clock(app)));
    app_stop();
}

/* ---- quiet: no repaint, few wake-ups ------------------------------------------------------ */

static void test_quiet(void)
{
    unsigned paints;
    unsigned steps;

    forget();
    app_start();
    reduced_motion = 1;
    app_deskbuddy.tick(app);
    deskbuddy_app_pump(app);
    steps = deskbuddy_app_steps(app);
    paints = deskbuddy_app_face_paints(app);
    pump(30000);
    check("reduced motion, nobody there: 30 s without one repaint", deskbuddy_app_face_paints(app) == paints);
    check("and its timer wakes about once a second, not every frame", deskbuddy_app_steps(app) - steps <= 40);
    reduced_motion = 0;
    app_deskbuddy.tick(app);
    paints = deskbuddy_app_face_paints(app);
    steps = deskbuddy_app_steps(app);
    pump(20000);
    check("with motion it blinks now and then", deskbuddy_app_face_paints(app) > paints);
    /* A new look grows over a few frames (TWEEN_MS at FRAME_MS), a breath
     * is one step every 2 s: well under a quarter of the 600 frames that
     * 20 s at 30 fps would be. */
    printf("note: 20 s idle with motion: %u repaints, %u timer runs\n", deskbuddy_app_face_paints(app) - paints,
           deskbuddy_app_steps(app) - steps);
    check("but not every frame", deskbuddy_app_face_paints(app) - paints < 150);
    check("and the timer rests between them", deskbuddy_app_steps(app) - steps < 200);
    app_stop();
}

/* ---- rapid events, and the simulation path ------------------------------------------------ */

static void test_rapid(void)
{
    int i;

    forget_seeing();
    app_start();
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    tap_obj(deskbuddy_app_action_button(app));
    for (i = 0; i < 3000; i++) {
        deskbuddy_app_inject(app, i & 1 ? DB_VISION_NO_PERSON : DB_VISION_UNKNOWN_PERSON);
    }
    check("three thousand events in a burst: one visit logged", db_guard_count(brain()->log) == 1);
    for (i = 0; i < DB_GUARD_CAP + 8; i++) {
        deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
        pump(5);
        deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
        pump(DB_VISIT_MERGE_MS + 10);
    }
    check("forty separate visits: the log stays bounded", db_guard_count(brain()->log) == DB_GUARD_CAP);
    app_stop();
}

static void test_sim(void)
{
    int timers = timer_count();

    forget();
    setenv("DESKBUDDY_SIM", "100:person 400:owner@900 5000:none", 1);
    setenv("DESKBUDDY_MODE", "companion", 1);
    app_start();
    pump(600);
    check("a script plays through the provider", brain()->state == DB_ST_OWNER_GREETING);
    push_key('3');
    check("the developer keys work in a simulation", brain()->seen == DB_SEEN_UNKNOWN);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    tap_obj(deskbuddy_app_action_button(app));
    push_key('3');
    app_deskbuddy.tick(app);
    app_stop();
    check("a simulation writes nothing, whatever happened in it", !stored(DB_STORE_PREFS) && !stored(DB_STORE_GUARD));
    setenv("DESKBUDDY_SIM", "100:ghost", 1);
    app_start();
    pump(300);
    check("a malformed script: blind, not broken", brain()->seen == DB_SEEN_UNAVAILABLE &&
                                                        brain()->state == DB_ST_IDLE);
    app_stop();
    unsetenv("DESKBUDDY_SIM");
    unsetenv("DESKBUDDY_MODE");
    app_start();
    push_key('3');
    check("without the variable the developer keys do nothing", brain()->seen == DB_SEEN_UNAVAILABLE);
    app_stop();
    check("no timer left by any of it", timer_count() == timers);
}

/* ---- landscape (DS §21) --------------------------------------------------------------- */

static void test_landscape(void)
{
    lv_area_t body;
    lv_area_t face;
    lv_area_t action;

    forget_seeing();
    games_use_display(g_disp, g_content, POS_ROTATION_270, status_h);
    pump(60);
    app_start();
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    lv_obj_update_layout(app_body);
    lv_obj_get_coords(app_body, &body);
    check("landscape: the body is wider than tall", lv_area_get_width(&body) > lv_area_get_height(&body));
    check("landscape: the screen fits the body, every button whole",
          games_screen_fits(app_body, app_body, "landscape") == 0);
    lv_obj_get_coords(deskbuddy_app_face(app), &face);
    lv_obj_get_coords(deskbuddy_app_action_button(app), &action);
    check("landscape: the face is beside the controls, not over them", face.x2 < action.x1);
    tap_obj(deskbuddy_app_settings_button(app));
    check("landscape: DONE is inside the body",
          games_inside((lv_obj_get_coords(deskbuddy_app_settings_done(app), &action), &action), &body));
    tap_obj(deskbuddy_app_settings_done(app));
    games_use_display(g_disp, g_content, POS_ROTATION_0, status_h);
    pump(100);
    check("turned back to portrait with the app open, the screen fits again",
          games_screen_fits(app_body, app_body, "portrait again") == 0);
    lv_obj_get_coords(deskbuddy_app_face(app), &face);
    lv_obj_get_coords(deskbuddy_app_action_button(app), &action);
    check("portrait: the face is above the controls", face.y2 < action.y1);
    app_stop();
}

/* ---- personality, through the real pointer ------------------------------------------- */

#define GLIDE_WAIT 600 /* a snack's float to the mouth, and a frame or two */

static void finger_at(lv_point_t p, lv_indev_state_t state, int ms)
{
    finger_point = p;
    finger_state = state;
    pump(ms);
}

static lv_area_t area_of(lv_obj_t *obj)
{
    lv_area_t a;

    lv_obj_update_layout(obj);
    lv_obj_get_coords(obj, &a);
    return a;
}

/* The middle of the eye line and the eye box, in screen coordinates. */
static lv_point_t eye_line(int32_t *box)
{
    lv_area_t c = area_of(deskbuddy_app_character(app));
    lv_area_t e = area_of(lv_obj_get_parent(deskbuddy_app_eye(app, 0)));
    lv_point_t p;

    *box = lv_area_get_width(&e);
    p.x = c.x1 + lv_area_get_width(&c) / 2;
    p.y = e.y1 + *box / 2;
    return p;
}

static lv_point_t mouth_point(void)
{
    int32_t box;
    lv_point_t p = eye_line(&box);

    p.y += box * DB_MOUTH_Y_PM / 1000;
    return p;
}

/* A gentle stroke across the character below the eyes: 20 px every 40 ms. */
static void stroke(int steps)
{
    int32_t box;
    lv_point_t p = eye_line(&box);
    int i;

    p.x -= box / 2;
    p.y += box / 3;
    finger_at(p, LV_INDEV_STATE_PRESSED, 40);
    for (i = 0; i < steps; i++) {
        p.x += (i / 10) % 2 ? -20 : 20;
        finger_at(p, LV_INDEV_STATE_PRESSED, 40);
    }
    finger_at(p, LV_INDEV_STATE_RELEASED, 60);
}

/* Drag the snack by its middle to `to`, in `steps` moves of 40 ms; let go
 * or not. */
static void drag_snack(lv_point_t to, int steps, bool release)
{
    lv_area_t s = area_of(deskbuddy_app_snack(app));
    lv_point_t p = { s.x1 + lv_area_get_width(&s) / 2, s.y1 + lv_area_get_height(&s) / 2 };
    lv_point_t from = p;
    int i;

    finger_at(p, LV_INDEV_STATE_PRESSED, 40);
    for (i = 1; i <= steps; i++) {
        p.x = from.x + (to.x - from.x) * i / steps;
        p.y = from.y + (to.y - from.y) * i / steps;
        finger_at(p, LV_INDEV_STATE_PRESSED, 40);
    }
    if (release) {
        finger_at(p, LV_INDEV_STATE_RELEASED, 60);
    }
}

static void test_touch(void)
{
    lv_area_t eye;
    lv_point_t p;
    int i;

    forget();
    app_start();
    check("it plays with no camera and no model: the provider is blind", brain()->seen == DB_SEEN_UNAVAILABLE);
    eye = area_of(deskbuddy_app_eye(app, 1));
    p.x = eye.x2 - 4;
    p.y = eye.y1 + lv_area_get_height(&eye) / 2;
    finger_at(p, LV_INDEV_STATE_PRESSED, 60);
    finger_at(p, LV_INDEV_STATE_RELEASED, 60);
    check("a tap on an eye pokes it", brain()->poked == 1 && brain()->react != DB_REACT_NONE);
    check("and it looks the way it was touched (right)", brain()->look_x > 0);
    pump(3000);
    check("then settles, by itself", brain()->react == DB_REACT_NONE && brain()->state == DB_ST_IDLE);

    tap_obj(deskbuddy_app_settings_button(app));
    tap_obj(deskbuddy_app_rest_button(app));
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_COMPANION));
    tap_obj(deskbuddy_app_settings_button(app));
    tap_obj(deskbuddy_app_settings_done(app));
    check("taps on the controls never poke it", brain()->poked == 1);
    pump(3000);
    check("REST: asleep", brain()->state == DB_ST_SLEEP && shows(deskbuddy_app_rest_button(app), "WAKE"));
    tap_obj(deskbuddy_app_settings_button(app));
    tap_obj(deskbuddy_app_rest_button(app));
    check("WAKE: it stirs", brain()->react == DB_REACT_STIR && shows(deskbuddy_app_rest_button(app), "REST"));
    pump(2000);

    stroke(24);
    check("a stroke pets it, once", brain()->petted == 1 && brain()->poked == 1 && brain()->react == DB_REACT_PET);
    stroke(60);
    check("one long stroke is one more, however long", brain()->petted == 2 && brain()->poked == 1);
    pump(4000);

    for (i = 0; i < DB_POKES_TO_ANNOY; i++) {
        tap_obj(deskbuddy_app_face(app));
        pump(200);
    }
    check("poked again and again: briefly annoyed", brain()->react == DB_REACT_ANNOYED);
    pump(3500);
    check("and calm again", brain()->react == DB_REACT_NONE);
    check("nothing of it started the camera", deskbuddy_app_provider_starts(app) == 0);
    app_stop();
    check("play wrote nothing", !stored(DB_STORE_PREFS) && !stored(DB_STORE_GUARD));
}

static lv_obj_t *find_label(lv_obj_t *obj, const char *text)
{
    if (lv_obj_check_type(obj, &lv_label_class) && strcmp(lv_label_get_text(obj), text) == 0) return obj;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *match = find_label(lv_obj_get_child(obj, i), text);
        if (match) return match;
    }
    return NULL;
}

static void tap_setting(const char *label)
{
    lv_obj_t *text = find_label(deskbuddy_app_settings_panel(app), label);
    tap_obj(text ? lv_obj_get_parent(text) : NULL);
}

static void test_character_voice(void)
{
    forget();
    fake_plays = fake_busy = 0;
    fake_ok = 1;
    db_sound_set_backend(&fake_sound);
    app_start();
    tap_obj(deskbuddy_app_face(app));
    check("character sounds start off", brain()->prefs.voice == DB_VOICE_OFF && fake_plays == 0);
    tap_obj(deskbuddy_app_settings_button(app));
    tap_setting("Touch only");
    tap_setting("Preview · Greeting");
    check("preview uses the chosen voice at system volume", fake_plays == 1 && fake_cue == DB_CUE_HELLO && fake_volume == system_volume);
    tap_setting("Preview · Curious");
    check("fast previews are dropped", fake_plays == 1);
    tap_obj(deskbuddy_app_settings_done(app));
    app_deskbuddy.tick(app);
    check("Touch only persists", file_has(DB_STORE_PREFS, "sound=touch"));
    deskbuddy_app_inject(app, DB_VISION_OWNER_RECOGNIZED);
    pump(DB_GREETING_MS + 500);
    check("touch only skips spontaneous greetings", fake_plays == 1);
    stroke(24);
    check("a stroke sounds once", fake_plays == 2 && fake_cue == DB_CUE_PET);
    pump(3000);
    lv_point_t at = centre_of(deskbuddy_app_face(app));
    finger_at(at, LV_INDEV_STATE_PRESSED, 1000);
    finger_at(at, LV_INDEV_STATE_RELEASED, 60);
    check("holding the face rests once with a yawn", brain()->react == DB_REACT_REST && fake_plays == 3 && fake_cue == DB_CUE_YAWN);
    pump(3000);
    tap_obj(deskbuddy_app_face(app));
    check("a tap wakes the sleeper with its waking call", brain()->react == DB_REACT_STIR && fake_plays == 4 && fake_cue == DB_CUE_WAKE);
    pump(3000);
    tap_obj(deskbuddy_app_feed_button(app));
    check("offering the biscuit clucks", fake_plays == 5 && fake_cue == DB_CUE_CONFIRM);
    tap_obj(deskbuddy_app_snack(app));
    pump(GLIDE_WAIT);
    check("the crunch lands with the food", fake_plays == 6 && fake_cue == DB_CUE_EAT && brain()->fed == 1);
    system_volume = 0;
    pump(2000);
    tap_obj(deskbuddy_app_face(app));
    check("system mute silences a touch", fake_plays == 6);
    system_volume = 60;
    tap_obj(deskbuddy_app_settings_button(app));
    tap_setting("All");
    tap_obj(deskbuddy_app_settings_done(app));
    app_stop();
    app_start();
    check("all survives reopen", brain()->prefs.voice == DB_VOICE_ALL);
    deskbuddy_app_inject(app, DB_VISION_OWNER_RECOGNIZED);
    check("All voices an actual owner greeting", fake_plays == 7 && fake_cue == DB_CUE_HELLO);
    deskbuddy_app_inject(app, DB_VISION_OWNER_RECOGNIZED);
    check("a continuing greeting stays quiet", fake_plays == 7);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_NIGHT));
    pump(2000);
    tap_obj(deskbuddy_app_face(app));
    check("night responds in silence with All selected", brain()->state == DB_ST_NIGHT_PRESENCE && fake_plays == 7);
    app_stop();
    db_sound_set_backend(&db_sound_pos_record);
}

static void test_feed(void)
{
    lv_obj_t *snack;
    lv_area_t face;
    lv_area_t s;
    lv_area_t home;
    lv_point_t half;
    int timers;

    forget();
    app_start();
    snack = deskbuddy_app_snack(app);
    tap_obj(deskbuddy_app_feed_button(app));
    check("FEED: a snack appears, and the button says GIVE", !hidden(snack) && brain()->snack &&
                                                                   shows(deskbuddy_app_feed_button(app), "GIVE"));
    check("FEED is not a poke", brain()->poked == 0);
    face = area_of(deskbuddy_app_face(app));
    home = area_of(snack);
    check("the snack sits inside the face, clear of the character", games_inside(&home, &face));
    check("it is watched", brain()->state == DB_ST_IDLE && brain()->snack && !brain()->snack_near);

    drag_snack(mouth_point(), 12, false);
    check("dragged to the mouth: it opens wide", brain()->snack_near);
    finger_at(finger_point, LV_INDEV_STATE_RELEASED, 60);
    check("let go there: eaten", brain()->fed == 1 && hidden(snack) && brain()->react == DB_REACT_EAT &&
                                     shows(deskbuddy_app_feed_button(app), "FEED"));
    pump(200);
    check("with its mouth", !hidden(deskbuddy_app_mouth(app)));
    pump(4000);

    tap_obj(deskbuddy_app_feed_button(app));
    home = area_of(snack);
    half.x = (home.x1 + mouth_point().x) / 2 + lv_area_get_width(&home);
    half.y = home.y1 - 120;
    drag_snack(half, 6, true);
    check("let go away from the mouth: not eaten", brain()->fed == 1 && !hidden(snack));
    pump(600);
    s = area_of(snack);
    check("and back to its place", s.x1 == home.x1 && s.y1 == home.y1 && brain()->snack);

    drag_snack(half, 6, false);
    app_stop();
    check("closed mid-drag: nothing left behind", lv_obj_get_child_count(g_content) == 0u);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(60);
    timers = timer_count();
    app_start();
    snack = deskbuddy_app_snack(app);
    check("reopened: no snack out, nothing eaten", hidden(snack) && !brain()->snack && brain()->fed == 0);

    tap_obj(deskbuddy_app_feed_button(app));
    tap_obj(snack);
    pump(GLIDE_WAIT);
    check("a tap on the snack: it floats to the mouth and is eaten", brain()->fed == 1 && hidden(snack));
    pump(4000);
    tap_obj(deskbuddy_app_feed_button(app));
    tap_obj(deskbuddy_app_feed_button(app));
    pump(GLIDE_WAIT);
    check("FEED then GIVE does the same", brain()->fed == 2);
    pump(4000);

    push_key('f');
    check("F offers a snack", !hidden(snack));
    push_key(LV_KEY_ENTER);
    pump(GLIDE_WAIT);
    check("Enter gives it", brain()->fed == 3 && hidden(snack));
    pump(4000);
    push_key('F');
    push_key(LV_KEY_ESC);
    check("Esc puts it away", hidden(snack) && !brain()->snack && brain()->fed == 3);
    push_key('f');
    check("Back puts it away too", app_deskbuddy.back(app) == 1 && hidden(snack) && app_deskbuddy.back(app) == 0);
    push_key('f');
    pump(DB_SNACK_IDLE_MS + 1000);
    check("left alone, it is put away by itself", hidden(snack) && !brain()->snack);
    push_key('f');
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_NIGHT));
    check("another mode puts it away", hidden(snack) && hidden(deskbuddy_app_feed_button(app)));
    push_key('f');
    check("and Night offers no snack", hidden(snack));
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_COMPANION));
    push_key('r');
    pump(3000);
    check("R rests", brain()->state == DB_ST_SLEEP);
    push_key('r');
    check("R wakes", brain()->react == DB_REACT_STIR);
    check("neither NIGHT and back nor feeding started the camera",
          deskbuddy_app_provider_starts(app) == 0 && !deskbuddy_app_provider_running(app));
    app_stop();
    check("feeding kept no log (only the mode it was left in is saved)", !stored(DB_STORE_GUARD) &&
                                                                              file_has(DB_STORE_PREFS, "mode=companion"));
    check("no timer left by any of it", timer_count() == timers);
}

static void test_sleepy(void)
{
    int32_t open_h;

    forget();
    app_start();
    open_h = eye_h();
    pump(DB_DROWSY_MS + 2000);
    check("a minute alone: drowsy, heavy lids", brain()->state == DB_ST_DROWSY && eye_h() < open_h);
    pump(DB_IDLE_SLEEP_MS - DB_DROWSY_MS);
    check("two: asleep, and REST says WAKE", brain()->state == DB_ST_SLEEP && eye_h() < open_h / 4 &&
                                                shows(deskbuddy_app_rest_button(app), "WAKE"));
    stroke(24);
    check("a stroke wakes it gently", brain()->state == DB_ST_IDLE && brain()->react == DB_REACT_STIR);
    pump(2000);
    check("eyes open again", eye_h() >= open_h * 9 / 10);
    app_stop();
}

/* No camera and no model: the provider says so, and everything plays. */
static void test_no_vision(void)
{
    forget();
    setenv("DESKBUDDY_VISION", "none", 1);
    app_start();
    check("$DESKBUDDY_VISION=none: the blind provider", strcmp(deskbuddy_app_provider(app), "none") == 0 &&
                                                           brain()->seen == DB_SEEN_UNAVAILABLE);
    tap_obj(deskbuddy_app_face(app));
    pump(2000);
    stroke(24);
    pump(3000);
    tap_obj(deskbuddy_app_feed_button(app));
    tap_obj(deskbuddy_app_snack(app));
    pump(GLIDE_WAIT);
    check("poke, pet and feed all work blind", brain()->poked >= 1 && brain()->petted == 1 && brain()->fed == 1);
    check("none opens no camera: its one start at opening, as before", deskbuddy_app_provider_starts(app) == 1);
    app_stop();
    unsetenv("DESKBUDDY_VISION");
}

/* A snack out when the display turns: it goes back to its place in the
 * new layout, inside the face, and can still be fed. */
static void test_rotate_snack(void)
{
    lv_area_t face;
    lv_area_t s;
    lv_area_t body;

    forget();
    app_start();
    tap_obj(deskbuddy_app_feed_button(app));
    games_use_display(g_disp, g_content, POS_ROTATION_270, status_h);
    pump(100);
    face = area_of(deskbuddy_app_face(app));
    s = area_of(deskbuddy_app_snack(app));
    lv_obj_get_coords(app_body, &body);
    check("landscape with a snack out: the snack is inside the face", !hidden(deskbuddy_app_snack(app)) &&
                                                                         games_inside(&s, &face));
    check("landscape: FEED and REST fit, every button whole",
          games_screen_fits(app_body, app_body, "landscape, snack out") == 0);
    drag_snack(mouth_point(), 10, true);
    check("landscape: dragged to the mouth, eaten", brain()->fed == 1);
    games_use_display(g_disp, g_content, POS_ROTATION_0, status_h);
    pump(100);
    check("portrait again: the screen fits", games_screen_fits(app_body, app_body, "portrait, after feeding") == 0);
    app_stop();
}

/* ---- the camera follows the mode ------------------------------------------------------ *
 *
 * Companion plays by touch and never starts the Vision helper; Guard and
 * Night start it, and the way back to Companion stops it. First with the
 * default provider and no helper installed (the counts and the flag), then -
 * when $DESKBUDDY_TEST_HELPER names a built pos-vision - against the real
 * helper on the fake camera, counting helper processes. */

static const char *live_helper;

/* Helpers still running: processes whose argv is "<helper> session ...". */
static int helpers_alive(void)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    int n = 0;

    if (!d || !live_helper) {
        if (d) {
            closedir(d);
        }
        return -1;
    }
    while ((e = readdir(d)) != NULL) {
        char path[300];
        char buf[4096];
        size_t got;
        FILE *f;

        if (e->d_name[0] < '1' || e->d_name[0] > '9') {
            continue;
        }
        snprintf(path, sizeof(path), "/proc/%s/cmdline", e->d_name);
        f = fopen(path, "r");
        if (!f) {
            continue;
        }
        got = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[got] = '\0';
        if (strcmp(buf, live_helper) == 0 && strlen(buf) + 8 < got && strcmp(buf + strlen(buf) + 1, "session") == 0) {
            n++;
        }
    }
    closedir(d);
    return n;
}

/* The helper runs in real time, the app on the test's clock: pump both. */
static int wait_real(int (*done)(void), int max_ms)
{
    int t;

    for (t = 0; t < max_ms; t += 50) {
        if (done()) {
            return 1;
        }
        pump(50);
        usleep(50000);
    }
    return done();
}

static int helper_up(void)
{
    return helpers_alive() == 1;
}

static int helper_seen_somebody(void)
{
    return brain()->seen == DB_SEEN_PERSON;
}

static int helper_seen_nobody(void)
{
    return brain()->seen == DB_SEEN_NOBODY;
}

static const char *note_text(void)
{
    return lv_label_get_text(deskbuddy_app_note(app));
}

static const char *corner(void)
{
    return lv_label_get_text(deskbuddy_app_corner(app));
}

/* The camera by the SET panel, as the owner turns it. */
static void set_presence(bool on)
{
    tap_obj(deskbuddy_app_settings_button(app));
    if (brain()->prefs.on[DB_PREF_CAMERA] != on) {
        tap_obj(deskbuddy_app_toggle(app, DB_PREF_CAMERA));
    }
    tap_obj(deskbuddy_app_settings_done(app));
}

static void write_prefs(const char *text)
{
    char path[512];
    FILE *f;

    snprintf(path, sizeof(path), "%s/deskbuddy", state_dir);
    mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/deskbuddy/%s", state_dir, DB_STORE_PREFS);
    f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static void test_camera_modes(void)
{
    const char *helper = getenv("DESKBUDDY_TEST_HELPER");
    static char abs_helper[PATH_MAX];
    static char r0[PATH_MAX];

    forget();
    app_start();
    check("opened: the camera is off, nothing was started, and the corner says so",
          strcmp(deskbuddy_app_provider(app), "vision") == 0 && !brain()->prefs.on[DB_PREF_CAMERA] &&
              !deskbuddy_app_provider_running(app) && deskbuddy_app_provider_starts(app) == 0 &&
              strcmp(corner(), "CAMERA OFF") == 0);
    tap_obj(deskbuddy_app_face(app));
    check("and touch plays", brain()->poked == 1);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_NIGHT));
    pump(1100);
    check("NIGHT does not start it", deskbuddy_app_provider_starts(app) == 0 && strcmp(corner(), "CAMERA OFF") == 0);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    pump(1100);
    check("nor does GUARD", deskbuddy_app_provider_starts(app) == 0);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_COMPANION));
    set_presence(true);
    pump(300);
    check("turned on: the pipeline starts, once, and the corner says ON",
          deskbuddy_app_provider_running(app) && deskbuddy_app_provider_starts(app) == 1 &&
              strcmp(corner(), "CAMERA ON") == 0);
    check("no helper on this host: Companion says the camera is unavailable, never that nobody is there",
          brain()->seen == DB_SEEN_UNAVAILABLE && strcmp(note_text(), "CAMERA UNAVAILABLE") == 0);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_NIGHT));
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_COMPANION));
    check("a change of mode keeps the one helper", deskbuddy_app_provider_running(app) &&
                                                       deskbuddy_app_provider_starts(app) == 1);
    app_deskbuddy.tick(app);
    check("the switch is saved", file_has(DB_STORE_PREFS, "camera=1"));
    app_stop();
    app_start();
    check("reopened with it on: started at once", deskbuddy_app_provider_running(app) &&
                                                      deskbuddy_app_provider_starts(app) == 1);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    tap_obj(deskbuddy_app_action_button(app));
    check("armed", db_state_armed(brain()->state));
    set_presence(false);
    pump(300);
    check("turned off in an armed GUARD: the helper stops, the guard stands down, the sign is offered",
          !deskbuddy_app_provider_running(app) && !db_state_armed(brain()->state) &&
              strcmp(corner(), "CAMERA OFF") == 0 && shows(deskbuddy_app_action_button(app), "AWAY"));
    app_stop();
    forget_seeing();
    app_start();
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    tap_obj(deskbuddy_app_action_button(app));
    deskbuddy_app_inject(app, DB_VISION_UNKNOWN_PERSON);
    deskbuddy_app_inject(app, DB_VISION_NO_PERSON);
    set_presence(false);
    pump(300);
    check("turned off with a visit nobody has seen: the visit is told first",
          strcmp(caption(), "1 VISIT WHILE YOU WERE AWAY") == 0 && strcmp(note_text(), "") == 0 &&
              shows(deskbuddy_app_action_button(app), "SEEN IT"));
    app_stop();
    /* A file from before: camera_presence=1 was written for everybody, so it
     * is nobody's choice. */
    forget();
    write_prefs("companion=1\ncamera_presence=1\nguard=1\nnight=1\nguard_armed=1\nmode=guard\n");
    app_start();
    check("a file from before the switch: the camera is off, and no blind guard goes on",
          !brain()->prefs.on[DB_PREF_CAMERA] && !deskbuddy_app_provider_running(app) &&
              brain()->state == DB_ST_GUARD_DISARMED);
    app_stop();

    /* The hold: on the panel the display's rotation; on an external display
     * the hold the shell reports, followed while DeskBuddy is open. */
    forget();
    app_start();
    check("the camera is given the panel's rotation as the hold",
          deskbuddy_app_camera_hold(app) == pos_rotation_degrees(pocketui_display_geometry()->rotation));
    external_hold = 90;
    pump(1100);
    check("an external display, the unit turned: the camera follows the hold", deskbuddy_app_camera_hold(app) == 90);
    external_hold = 0;
    pump(1100);
    check("and back", deskbuddy_app_camera_hold(app) == 0);
    external_hold = -1;
    app_stop();

    if (!helper || !*helper || !realpath(helper, abs_helper) || access(abs_helper, X_OK) != 0) {
        printf("note: no DESKBUDDY_TEST_HELPER: the live helper checks did not run\n");
        return;
    }
    live_helper = abs_helper;
    setenv("POCKETOS_VISION_HELPER", abs_helper, 1);
    setenv("POCKETOS_CAMERA_BACKEND", "fake", 1);
    setenv("POCKETOS_CAMERA_FAKE", "period=20", 1);
    setenv("POCKETOS_VISION_FACE_DET", "/nonexistent/face_det.kmodel", 1);
    /* The image's detectors: R0 there, the helper's old default not. */
    snprintf(r0, sizeof(r0), "%s/det-r0-traffic6-yolox-tiny-416.kmodel", state_dir);
    {
        FILE *f = fopen(r0, "w");

        if (f) {
            fputs("fake", f);
            fclose(f);
        }
    }
    setenv("POCKETOS_VISION_MODEL_R0", r0, 1);
    setenv("POCKETOS_VISION_MODEL", "/nonexistent/vision/yolov8n.kmodel", 1);

    /* BUDDY with Camera presence: somebody arrives (the fake detector's
     * person for its first 120 frames, about 2.4 s), then leaves. */
    setenv("POCKETOS_VISION_KPU_SCRIPT", "box=0:900:200:60:120:260,until=120", 1);
    forget_seeing();
    app_start();
    check("live: BUDDY opened with the camera on: one helper", wait_real(helper_up, 5000));
    check("live: it sees the person arrive", wait_real(helper_seen_somebody, 10000));
    check("live: and wakes for them - a person, no owner and no stranger claimed",
          (brain()->state == DB_ST_WAKE || brain()->state == DB_ST_RECOGNIZING) &&
              brain()->seen == DB_SEEN_PERSON);
    tap_obj(deskbuddy_app_face(app));
    check("live: a touch still pokes it while somebody is there", brain()->poked == 1);
    check("live: they leave: nobody, not unavailable", wait_real(helper_seen_nobody, 10000) &&
                                                           strcmp(note_text(), "") == 0);
    {
        unsigned events = brain()->events;

        for (int ms = 0; ms < DB_RECOGNIZE_MS + 1000; ms += 50) {
            usleep(50000);
            pump(50);
        }
        check("live: and it settles, with no repeat greeting or flicker",
              brain()->state == DB_ST_IDLE && brain()->events == events && brain()->seen == DB_SEEN_NOBODY);
    }
    check("live: never a greeting or a stranger's look from a detection",
          brain()->owner_seen_ms < 0 && brain()->unknown_seen_ms < 0);
    set_presence(false);
    check("live: the camera off stops the helper", helpers_alive() == 0);
    app_stop();
    check("live: and closing leaves none", helpers_alive() == 0);

    /* The guard, from the sign: the camera on by hand, and armed once the
     * person at the desk has gone. */
    setenv("POCKETOS_VISION_KPU_SCRIPT", "box=0:900:200:60:120:260", 1); /* somebody, always */
    forget();
    app_start();
    pump(500);
    usleep(500000);
    pump(500);
    check("live: opened with the camera off, no helper running", helpers_alive() == 0);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    tap_obj(deskbuddy_app_watch_button(app));
    check("live: GUARD WITH CAMERA waits for nobody before the helper has said anything",
          brain()->state == DB_ST_GUARD_ARMING);
    check("live: and started the helper", wait_real(helper_up, 5000));
    check("live: it sees the person at the desk", wait_real(helper_seen_somebody, 10000));
    check("live: still waiting for them to leave, nobody logged",
          brain()->state == DB_ST_GUARD_ARMING && db_guard_count(brain()->log) == 0);
    set_presence(false);
    check("live: turned off, no helper", helpers_alive() == 0);
    check("live: disarmed, blind, nothing logged", !brain()->prefs.guard_armed &&
                                                      brain()->seen == DB_SEEN_UNAVAILABLE &&
                                                      db_guard_count(brain()->log) == 0);
    set_presence(true);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_NIGHT));
    check("live: on again, in NIGHT", wait_real(helper_up, 5000));
    app_stop();
    check("live: closing in Night leaves no helper", helpers_alive() == 0);
    unsetenv("POCKETOS_VISION_HELPER");
    unsetenv("POCKETOS_CAMERA_BACKEND");
    unsetenv("POCKETOS_CAMERA_FAKE");
    unsetenv("POCKETOS_VISION_FACE_DET");
    unsetenv("POCKETOS_VISION_KPU_SCRIPT");
    unsetenv("POCKETOS_VISION_MODEL_R0");
    unsetenv("POCKETOS_VISION_MODEL");
    unlink(r0);
    live_helper = NULL;
}

/* ---- the day ---------------------------------------------------------------------------- */

static lv_obj_t *card_btn(int k)
{
    return deskbuddy_app_card_ui(app)->btn[k];
}

static const char *card_head(void)
{
    struct db_card *c = deskbuddy_app_card_ui(app);

    return lv_label_get_text(lv_obj_has_flag(c->clock, LV_OBJ_FLAG_HIDDEN) ? c->head : c->clock);
}

static const char *row_says(int k, int part)
{
    return lv_label_get_text(lv_obj_get_child(deskbuddy_app_day_row(app, k), part));
}

static int main_hidden(void)
{
    return hidden(lv_obj_get_parent(deskbuddy_app_caption(app)));
}

static void day_reset(void)
{
    forget();
    fake_alarm_rc = 0;
    fake_unread = -1;
    opened[0] = '\0';
    memset(&fake_alarm, 0, sizeof(fake_alarm));
}

static void test_day_rows(void)
{
    day_reset();
    app_start();
    check("no clock: his name, and no alarm promised", strcmp(lv_label_get_text(deskbuddy_app_title(app)), "Pip") == 0 &&
                                                           strcmp(row_says(0, 1), "No alarm set") == 0);
    check("RIFT not running is said, not taken for no mail", strcmp(row_says(1, 1), "RIFT is not running") == 0);
    fake_alarm_rc = -1;
    fake_unread = 0;
    pump(1100);
    check("a clock that is not set is said", strcmp(row_says(0, 1), "Clock not set") == 0);
    check("nothing unread", strcmp(row_says(1, 1), "No new mail") == 0 && deskbuddy_app_card(app) == DB_CARD_NONE);
    fake_alarm_rc = 1;
    fake_alarm = (struct pocketos_next_alarm){ .minutes = 90, .wday = 5, .hour = 10, .minute = 5, .label = "Design review" };
    pump(1100);
    check("an alarm by its name and time", strcmp(row_says(0, 1), "Design review") == 0 && strcmp(row_says(0, 2), "10:05") == 0);
    fake_alarm.minutes = 3000;
    pump(1100);
    check("days away, its day too", strcmp(row_says(0, 2), "Fri 10:05") == 0);
    tap_obj(deskbuddy_app_day_row(app, 0));
    check("the row opens Clock", strcmp(opened, "clock") == 0);
    tap_obj(deskbuddy_app_day_row(app, 1));
    check("and the other RIFT", strcmp(opened, "rift") == 0);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_NIGHT));
    pump(300);
    check("NIGHT keeps the alarm, not the mail", !hidden(deskbuddy_app_day_row(app, 0)) && hidden(deskbuddy_app_day_row(app, 1)));
    check("and fits", games_screen_fits(app_body, app_body, "night with an alarm") == 0);
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_COMPANION));
    tap_obj(deskbuddy_app_settings_button(app));
    tap_obj(deskbuddy_app_toggle(app, DB_PREF_DAY_ALARM));
    tap_obj(deskbuddy_app_toggle(app, DB_PREF_DAY_MAIL));
    tap_obj(deskbuddy_app_settings_done(app));
    pump(300);
    check("switched off, the rows go", hidden(deskbuddy_app_day_row(app, 0)) && hidden(deskbuddy_app_day_row(app, 1)));
    fake_alarm.minutes = 5;
    fake_unread = 5;
    pump(1100);
    check("and nothing is said", deskbuddy_app_card(app) == DB_CARD_NONE);
    app_stop();
}

static void test_day_cards(void)
{
    day_reset();
    app_start();
    fake_unread = 2;
    pump(1100);
    check("two unread: the mail card in place of the rest", deskbuddy_app_card(app) == DB_CARD_MAIL && main_hidden() &&
                                                                strcmp(card_head(), "You have mail") == 0);
    check("it says how many, and that is all it knows", tree_has(app_body, "2 unread messages. Names and text stay in RIFT, "
                                                                         "so nobody passing your desk can read them."));
    check("it fits", games_screen_fits(app_body, app_body, "mail") == 0);
    tap_obj(card_btn(1));
    pump(300);
    check("LATER: gone, and the day is back", deskbuddy_app_card(app) == DB_CARD_NONE && !main_hidden());
    pump(3000);
    check("and not said again", deskbuddy_app_card(app) == DB_CARD_NONE);
    fake_unread = 3;
    pump(1100);
    check("until another comes", deskbuddy_app_card(app) == DB_CARD_MAIL);
    app_deskbuddy.tick(app);
    app_stop();
    app_start();
    pump(300);
    check("reopened, an unanswered one is still said", deskbuddy_app_card(app) == DB_CARD_MAIL);
    check("Back lets it go", app_deskbuddy.back(app) == 1);
    pump(300);
    check("as LATER does", deskbuddy_app_card(app) == DB_CARD_NONE && app_deskbuddy.back(app) == 0);
    app_stop();
    app_start();
    pump(300);
    check("reopened, an answered one is not", deskbuddy_app_card(app) == DB_CARD_NONE);
    fake_alarm_rc = 1;
    fake_alarm = (struct pocketos_next_alarm){ .minutes = 10, .wday = 5, .hour = 10, .minute = 30, .label = "Design review" };
    pump(1100);
    check("ten minutes before an alarm: its name", deskbuddy_app_card(app) == DB_CARD_SOON &&
                                                       strcmp(card_head(), "Design review") == 0 &&
                                                       tree_has(app_body, "IN 10 MINUTES"));
    push_key(LV_KEY_ENTER);
    pump(300);
    check("Enter is GOT IT", deskbuddy_app_card(app) == DB_CARD_NONE && !opened[0]);
    fake_alarm.snoozed = true;
    fake_alarm.minute = 31;
    pump(1100);
    check("a snooze is no news", deskbuddy_app_card(app) == DB_CARD_NONE && strcmp(row_says(0, 1), "Snoozed") == 0);
    tap_obj(deskbuddy_app_feed_button(app));
    fake_unread = 9;
    pump(1100);
    check("a card puts the snack away", deskbuddy_app_card(app) == DB_CARD_MAIL && !brain()->snack &&
                                            hidden(deskbuddy_app_snack(app)));
    tap_obj(card_btn(0));
    check("OPEN RIFT opens it", strcmp(opened, "rift") == 0);
    app_stop();
}

static void test_focus(void)
{
    unsigned poked;
    unsigned paints;
    int timers = timer_count();

    day_reset();
    fake_unread = 0;
    app_start();
    tap_obj(deskbuddy_app_focus_button(app));
    pump(300);
    check("FOCUS: 25 minutes, counting", deskbuddy_app_card(app) == DB_CARD_FOCUS && strncmp(card_head(), "2", 1) == 0 &&
                                             (strcmp(card_head(), "25:00") == 0 || strcmp(card_head(), "24:59") == 0));
    check("it fits", games_screen_fits(app_body, app_body, "focus") == 0);
    pump(10000);
    check("ten seconds on", strncmp(card_head(), "24:4", 4) == 0 || strcmp(card_head(), "24:50") == 0);
    poked = brain()->poked;
    tap_obj(deskbuddy_app_face(app));
    check("a tap on Pip is only a blink", brain()->poked == poked && brain()->react == DB_REACT_NONE);
    fake_unread = 1;
    fake_alarm_rc = 1;
    fake_alarm = (struct pocketos_next_alarm){ .minutes = 4, .hour = 9 };
    pump(1100);
    check("mail and an alarm to come are held back", deskbuddy_app_card(app) == DB_CARD_FOCUS);
    check("Back does not end it", app_deskbuddy.back(app) == 0);
    tap_obj(card_btn(0));
    pump(300);
    check("+ 5 MIN", strncmp(card_head(), "29:", 3) == 0);
    paints = deskbuddy_app_face_paints(app);
    pump(20000);
    check("Pip is still", deskbuddy_app_face_paints(app) - paints < 120);
    app_stop();
    check("closed in a session: no timer left", timer_count() == timers);
    app_start();
    pump(300);
    check("reopened: it went on", deskbuddy_app_card(app) == DB_CARD_FOCUS && strncmp(card_head(), "29:", 3) == 0);
    check("kept for this boot only, not in the store", !stored(DB_STORE_DAY));
    fake_alarm_rc = 0;
    deskbuddy_app_day(app)->end_ms -= 30 * 60000;
    pump(1300);
    check("its end: well done", deskbuddy_app_card(app) == DB_CARD_FOCUS_DONE && strcmp(card_head(), "Well done!") == 0);
    check("and the one that came", tree_has(app_body, "1 message came while you worked. It can wait, if you want a break first."));
    check("four buttons fit", games_screen_fits(app_body, app_body, "focus done") == 0);
    tap_obj(card_btn(0));
    pump(300);
    check("a break of five", deskbuddy_app_card(app) == DB_CARD_BREAK && (strncmp(card_head(), "04:5", 4) == 0 || strcmp(card_head(), "05:00") == 0));
    deskbuddy_app_day(app)->end_ms -= 5 * 60000;
    pump(1300);
    check("and its end", deskbuddy_app_card(app) == DB_CARD_BREAK_DONE);
    tap_obj(card_btn(1));
    pump(300);
    check("DONE: the ordinary day, and the mail told once", deskbuddy_app_card(app) == DB_CARD_NONE);
    push_key('o');
    pump(300);
    check("the O key starts one too", deskbuddy_app_card(app) == DB_CARD_FOCUS);
    tap_obj(card_btn(1));
    pump(300);
    check("END ends it", deskbuddy_app_card(app) == DB_CARD_NONE);
    tap_obj(deskbuddy_app_settings_button(app));
    tap_obj(deskbuddy_app_length_button(app));
    tap_obj(deskbuddy_app_settings_done(app));
    app_deskbuddy.tick(app);
    check("the length is a choice, and kept", brain()->prefs.focus_min == 45 && file_has(DB_STORE_PREFS, "focus_min=45"));
    app_stop();
}

static void test_away(void)
{
    lv_obj_t *action;
    unsigned poked;

    day_reset();
    app_start();
    tap_obj(deskbuddy_app_mode_button(app, DB_MODE_GUARD));
    action = deskbuddy_app_action_button(app);
    check("GUARD with the camera off offers a sign, and the camera", shows(action, "AWAY") &&
                                                                         shows(deskbuddy_app_watch_button(app), "GUARD WITH CAMERA"));
    tap_obj(action);
    pump(300);
    check("the sign claims no watching", strcmp(lv_label_get_text(deskbuddy_app_title(app)), "Back soon") == 0 &&
                                             strcmp(caption(), "AWAY") == 0 && shows(action, "I AM BACK") &&
                                             !db_state_armed(brain()->state) && strstr(note_text(), "not watching"));
    check("Pip's eyes are shut", eye_h() < 20);
    check("it fits", games_screen_fits(app_body, app_body, "away") == 0);
    poked = brain()->poked;
    tap_obj(deskbuddy_app_face(app));
    check("a passer-by's tap changes nothing", brain()->poked == poked && deskbuddy_app_day(app)->away);
    app_deskbuddy.tick(app);
    app_stop();
    app_start();
    check("reopened: still away", deskbuddy_app_day(app)->away && strcmp(caption(), "AWAY") == 0);
    deskbuddy_app_day(app)->away_ms -= 80 * 60000;
    tap_obj(deskbuddy_app_action_button(app));
    pump(300);
    check("back: how long it was", strcmp(caption(), "YOU WERE AWAY 1 H 20 MIN") == 0 && !deskbuddy_app_day(app)->away);
    pump(9000);
    check("for a moment", strcmp(caption(), "") == 0);
    check("nothing was logged", !stored(DB_STORE_GUARD) && db_guard_count(brain()->log) == 0);
    tap_obj(deskbuddy_app_watch_button(app));
    check("GUARD WITH CAMERA turns the camera on and arms", brain()->prefs.on[DB_PREF_CAMERA] &&
                                                                deskbuddy_app_provider_starts(app) == 1 &&
                                                                db_state_armed(brain()->state));
    app_stop();
}

/* Every card, in landscape too: the buttons whole and beside Pip. */
static void test_day_landscape(void)
{
    enum db_day_card seen[4];
    int n = 0;

    day_reset();
    games_use_display(g_disp, g_content, POS_ROTATION_270, status_h);
    pump(60);
    fake_unread = 0;
    app_start();
    check("landscape: the day fits", games_screen_fits(app_body, app_body, "landscape day") == 0);
    fake_unread = 12;
    pump(1100);
    seen[n++] = deskbuddy_app_card(app);
    check("landscape: mail fits", games_screen_fits(app_body, app_body, "landscape mail") == 0);
    tap_obj(card_btn(1));
    pump(300);
    tap_obj(deskbuddy_app_focus_button(app));
    pump(300);
    seen[n++] = deskbuddy_app_card(app);
    check("landscape: focus fits", games_screen_fits(app_body, app_body, "landscape focus") == 0);
    fake_unread = 14;
    deskbuddy_app_day(app)->end_ms -= 25 * 60000;
    pump(1300);
    seen[n++] = deskbuddy_app_card(app);
    check("landscape: its end fits", games_screen_fits(app_body, app_body, "landscape focus done") == 0);
    check("each was the card it should be", seen[0] == DB_CARD_MAIL && seen[1] == DB_CARD_FOCUS && seen[2] == DB_CARD_FOCUS_DONE);
    app_stop();
    games_use_display(g_disp, g_content, POS_ROTATION_0, status_h);
    pump(60);
    day_reset();
}

/* ---- the demonstration capture ------------------------------------------------------ *
 *
 * With $DESKBUDDY_DEMO_DIR set this binary runs no checks: it plays one
 * scripted session - poke, a huff, petting, feeding, rest, drowsy, asleep,
 * awake, then a snack in landscape - through the same real app and real
 * pointer, and writes the app's body every DEMO_FRAME_MS as a PPM, with
 * frames.txt saying where the finger was. tools/design/deskbuddy_demo.py
 * turns them into an animation. Long quiet spells are skipped, not
 * filmed. */

#define DEMO_FRAME_MS 70
static const char *demo_dir;
static bool demo_paused;
static unsigned demo_ms;
static unsigned demo_count;

static void demo_frame(void)
{
#if LV_USE_SNAPSHOT
    lv_draw_buf_t *snap;
    lv_area_t body;
    char path[600];
    FILE *f;
    int32_t x;
    int32_t y;

    if (!demo_dir || demo_paused || !app_body || (demo_ms += 5) % DEMO_FRAME_MS != 0) {
        return;
    }
    snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!snap) {
        return;
    }
    lv_obj_get_coords(app_body, &body);
    snprintf(path, sizeof(path), "%s/f%05u.ppm", demo_dir, demo_count);
    f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", (int)lv_area_get_width(&body), (int)lv_area_get_height(&body));
        for (y = body.y1; y <= body.y2; y++) {
            const uint8_t *row = (const uint8_t *)snap->data + (size_t)y * snap->header.stride;

            for (x = body.x1; x <= body.x2; x++) {
                uint8_t rgb[3] = { row[x * 3 + 2], row[x * 3 + 1], row[x * 3] }; /* stored B, G, R */

                fwrite(rgb, 1, 3, f);
            }
        }
        fclose(f);
    }
    snprintf(path, sizeof(path), "%s/frames.txt", demo_dir);
    f = fopen(path, "a");
    if (f) {
        fprintf(f, "f%05u.ppm %d %d %d\n", demo_count, finger_state == LV_INDEV_STATE_PRESSED,
                (int)(finger_point.x - body.x1), (int)(finger_point.y - body.y1));
        fclose(f);
    }
    demo_count++;
    lv_draw_buf_destroy(snap);
#endif
}

/* Time passing off camera. */
static void demo_skip(int ms)
{
    demo_paused = true;
    pump(ms);
    demo_paused = false;
}

static void run_tests(void);

static void run_demo(void)
{
    lv_area_t c;
    lv_point_t p;
    int i;

    forget();
    setenv("DESKBUDDY_VISION", "none", 1);
    app_start();
    pump(1500);
    /* A poke beside the right eye: a look that way. */
    c = area_of(deskbuddy_app_eye(app, 1));
    p.x = c.x2 + 30;
    p.y = c.y1 + lv_area_get_height(&c) / 2;
    finger_at(p, LV_INDEV_STATE_PRESSED, 90);
    finger_at(p, LV_INDEV_STATE_RELEASED, 1800);
    /* Poked again and again: a huff, then calm. */
    for (i = 0; i < DB_POKES_TO_ANNOY; i++) {
        tap_obj(deskbuddy_app_face(app));
        pump(250);
    }
    pump(3200);
    /* A stroke: pleased. */
    stroke(30);
    pump(2200);
    /* FEED, drag the snack to the mouth, let go: eaten. */
    tap_obj(deskbuddy_app_feed_button(app));
    pump(900);
    drag_snack(mouth_point(), 18, false);
    pump(500);
    finger_at(finger_point, LV_INDEV_STATE_RELEASED, 3200);
    /* REST: a yawn, then asleep, breathing. */
    tap_obj(deskbuddy_app_settings_button(app));
    tap_obj(deskbuddy_app_rest_button(app));
    pump(4500);
    /* WAKE with a touch. */
    tap_obj(deskbuddy_app_face(app));
    pump(2200);
    /* A minute alone: drowsy; two: asleep. */
    demo_skip(DB_DROWSY_MS - 600);
    pump(4500);
    demo_skip(DB_IDLE_SLEEP_MS - DB_DROWSY_MS - 3000);
    pump(3500);
    stroke(20);
    pump(2500);
    /* Landscape: FEED, a tap on the snack, and it floats to the mouth. */
    games_use_display(g_disp, g_content, POS_ROTATION_270, status_h);
    demo_skip(100);
    pump(800);
    tap_obj(deskbuddy_app_feed_button(app));
    pump(1000);
    tap_obj(deskbuddy_app_snack(app));
    pump(3600);
    games_use_display(g_disp, g_content, POS_ROTATION_0, status_h);
    demo_skip(100);
    app_stop();
    unsetenv("DESKBUDDY_VISION");
    printf("deskbuddy demo: %u frames in %s\n", demo_count, demo_dir);
}

int main(void)
{
    lv_display_t *disp;
    lv_indev_t *finger;

    if (!mkdtemp(state_dir)) {
        printf("FAIL cannot make a temporary directory\n");
        return 1;
    }
    setenv("POCKETOS_STATE_DIR", state_dir, 1);
    {
        static char run_dir[64];

        snprintf(run_dir, sizeof(run_dir), "%s/run", state_dir);
        mkdir(run_dir, 0700);
        setenv("POCKETOS_RUNTIME_DIR", run_dir, 1);
    }
    unsetenv("DESKBUDDY_SIM");
    unsetenv("DESKBUDDY_MODE");

    lv_init();
    db_store_set_boot_clock(test_ms);
    g_disp = disp = lv_display_create(PANEL_W, PANEL_H);
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    finger = lv_indev_create();
    lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(finger, read_cb);

    pos_input_init();
    pocketui_init();
    pocketui_style_screen(lv_screen_active());
    g_content = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(g_content);
    lv_obj_set_size(g_content, PANEL_W, PANEL_H - STATUS_H);
    lv_obj_set_pos(g_content, 0, STATUS_H);
    pump(60);

    demo_dir = getenv("DESKBUDDY_DEMO_DIR");
    if (demo_dir && *demo_dir) {
        run_demo();
    } else {
        demo_dir = NULL;
        run_tests();
    }
    {
        char cmd[128];

        snprintf(cmd, sizeof(cmd), "rm -rf '%s'", state_dir);
        if (system(cmd) != 0) {
            printf("note: could not remove %s\n", state_dir);
        }
    }
    if (demo_count > 0) {
        return 0;
    }
    printf("deskbuddy_app_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}

static void run_tests(void)
{
    test_open();
    test_companion();
    test_guard();
    test_reopen();
    test_guard_sound();
    test_character_voice();
    test_settings();
    test_night();
    test_quiet();
    test_rapid();
    test_sim();
    test_touch();
    test_feed();
    test_sleepy();
    test_no_vision();
    test_camera_modes();
    test_rotate_snack();
    test_landscape();
    test_day_rows();
    test_day_cards();
    test_focus();
    test_away();
    test_day_landscape();

    check("no keyboard was asked for", keyboard_requests == 0);
}
