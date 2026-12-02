/*
 * RetroAmp (the MP3 app) in the running app, driven by a real LVGL pointer device, with the
 * real helper (tests/pos-mp3-testhooks, which decodes WAV) over the
 * file-backed sound card behind it.
 *
 * Hosted the way the shell hosts it (ui/shell/shell.c app_open): the
 * reference panel with its 30 px rounded corners, portrait and landscape,
 * the body under the 72 px header the NONE chrome leaves. Time is real: the
 * helper runs on the wall clock, so every pump sleeps as long as it advances
 * LVGL's tick.
 *
 * What is checked: every control is a usable, safe, non-overlapping touch
 * target in both orientations, idle, playing and fullscreen, and the screen
 * fits its body; the places, a folder and UP; a track tapped plays, with
 * its name, its time, what it is and the header hint; the visualiser moves
 * with the music and rests when it is paused; the clock's two readings;
 * NEXT, PREV, STOP; the volume slider; repeat and shuffle; a folder plays
 * to its end; a tap and a drag on the seek bar; a track left part way is
 * carried on with; VIS, the fullscreen picture and its bar, Back; SKIN, and
 * what is remembered; rotating (a new app on the new body) while playing;
 * closing mid-track leaves no helper; opens and closes leave no LVGL
 * objects and no heap behind.
 *
 * RetroAmp draws itself, so nothing is read off labels: targets and words
 * are asked of the app (apps/mp3/mp3_app.h).
 *
 * MP3_SHOTS=<dir> saves pictures instead (every visualisation, fullscreen
 * and skin, both orientations) of a synthesised song played by the real
 * helper.
 *
 * Needs: MP3_HELPER, the path of tests/pos-mp3-testhooks. Built by
 * ui/shell/CMakeLists.txt, run by tests/mp3_shell_test.sh.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "app.h"
#include "chrome.h"
#include "mp3_app.h"
#include "pocketui.h"
#include "pocketwav/pocketwav.h"
#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
#include "src/libs/lodepng/lodepng.h"
#endif

#include <errno.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PANEL_W 568
#define PANEL_H 1232
#define PANEL_CORNER 30
#define STATUS_H                                                                                  \
    chrome_height(chrome_resolve(app_mp3.chrome,                                                  \
                                 pocketui_display_geometry()->width >                             \
                                     pocketui_display_geometry()->height,                         \
                                 false))

extern const struct pocketos_app app_mp3;

static int failed;
static int checks;
static char root[128];
static const char *shots;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    } else {
        printf("ok   %s\n", what);
    }
}

/* ---- the shell's side of app.h ------------------------------------------------ */

static char g_hint[64];
static int g_volume = 70;
static int g_muted;
static int g_keyboard_asked;

void pocketos_shell_set_status_hint(const char *text)
{
    snprintf(g_hint, sizeof(g_hint), "%s", text ? text : "");
}

int pocketos_shell_volume_get(void)
{
    return g_volume;
}

int pocketos_shell_volume_muted(void)
{
    return g_muted;
}

int pocketos_shell_volume_available(void)
{
    return 1;
}

int pocketos_shell_volume_set(int percent)
{
    g_volume = percent;
    return 0;
}

int pocketos_shell_volume_set_muted(int muted)
{
    g_muted = muted;
    return 0;
}

void pocketos_shell_keyboard_show(enum pocketos_kb_return ret, void (*on_done)(void *user), void *user)
{
    (void)ret;
    (void)on_done;
    (void)user;
    g_keyboard_asked++;
}

/* ---- display and finger -------------------------------------------------------- */

static uint8_t draw_buf[PANEL_H * 40 * 4];
static lv_display_t *disp;
static lv_indev_state_t finger_state = LV_INDEV_STATE_RELEASED;
static lv_point_t finger_point;
static lv_obj_t *g_content;
static lv_obj_t *app_root;
static lv_obj_t *app_body;
static void *app_priv;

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

static int64_t mono_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void pump(int ms)
{
    int64_t end = mono_ms() + ms;
    int64_t last = mono_ms();

    while (mono_ms() < end) {
        struct timespec d = { 0, 5 * 1000000L };
        int64_t now;

        nanosleep(&d, NULL);
        now = mono_ms();
        lv_tick_inc((uint32_t)(now - last));
        last = now;
        lv_timer_handler();
    }
}

/* ---- finding things -------------------------------------------------------------- */

/* RetroAmp draws itself: its targets and its words are asked of the app
 * (apps/mp3/mp3_app.h), not read off labels. */
static const struct mp3_view *view(void)
{
    return mp3_app_view(app_priv);
}

static lv_obj_t *part(const char *name)
{
    return app_priv ? mp3_app_part(app_priv, name) : NULL;
}

static bool enabled(const char *name)
{
    lv_obj_t *b = part(name);

    return b && !lv_obj_has_state(b, LV_STATE_DISABLED);
}

static void press_at(int32_t x, int32_t y)
{
    finger_point.x = x;
    finger_point.y = y;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(40);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(40);
}

static void tap_obj(lv_obj_t *obj)
{
    lv_area_t a;

    if (!obj) {
        printf("FAIL tap on a missing object\n");
        failed++;
        checks++;
        return;
    }
    lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);
    lv_obj_update_layout(obj);
    lv_obj_get_coords(obj, &a);
    press_at(a.x1 + lv_area_get_width(&a) / 2, a.y1 + lv_area_get_height(&a) / 2);
}

static void tap(const char *name)
{
    tap_obj(part(name));
}

enum what { STATE, CAPTION, MARQUEE, TRACK, TITLE, CLOCK };

static const char *text_of(enum what w)
{
    const struct mp3_view *v = view();

    switch (w) {
    case STATE: return v->state;
    case CAPTION: return v->caption;
    case MARQUEE: return v->marquee;
    case TRACK: return v->track;
    case TITLE: return v->title;
    default: return v->clock;
    }
}

static bool says(enum what w, const char *text)
{
    return app_priv && strcmp(text_of(w), text) == 0;
}

static bool wait_for(enum what w, const char *text, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        if (says(w, text)) {
            return true;
        }
        pump(20);
    }
    return says(w, text);
}

static bool wait_row(const char *name, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        if (mp3_app_row(app_priv, name)) {
            return true;
        }
        pump(20);
    }
    return mp3_app_row(app_priv, name) != NULL;
}

static bool no_child(void)
{
    return waitpid(-1, NULL, WNOHANG) < 0 && errno == ECHILD;
}

/* ---- hosting --------------------------------------------------------------------- */

static lv_obj_t *app_header;

static void use_display(enum pos_rotation rotation)
{
    struct pos_panel panel = {
        .width = PANEL_W,
        .height = PANEL_H,
        .corners = { PANEL_CORNER, PANEL_CORNER, PANEL_CORNER, PANEL_CORNER },
    };
    struct pos_display_geometry g;

    pos_display_geometry_init(&g, &panel, rotation);
    pocketui_set_display_geometry(&g);
    finger_point.x = 0;
    finger_point.y = 0;
    lv_display_set_resolution(disp, g.width, g.height);
    lv_obj_set_size(g_content, g.width, g.height - STATUS_H);
    lv_obj_set_pos(g_content, 0, STATUS_H);
    pump(20);
}

/* As the shell does it (ui/shell/shell.c): the header hidden and the body's
 * padding gone. */
void pocketos_shell_set_fullscreen(bool fullscreen)
{
    if (!app_root) {
        return;
    }
    if (fullscreen) {
        lv_obj_add_flag(app_header, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(app_header, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_pad_all(app_body, fullscreen ? 0 : POCKETUI_PAD, 0);
    lv_obj_set_style_pad_top(app_body, fullscreen ? 0 : POCKETUI_BODY_PAD_TOP, 0);
    lv_obj_update_layout(app_root);
}

int pocketos_shell_reduced_motion(void)
{
    return 0;
}

static void app_start(void)
{
    app_root = lv_obj_create(g_content);
    lv_obj_remove_style_all(app_root);
    lv_obj_set_size(app_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(app_root, LV_FLEX_FLOW_COLUMN);
    app_header = lv_obj_create(app_root);
    lv_obj_remove_style_all(app_header);
    lv_obj_set_size(app_header, LV_PCT(100), POCKETUI_HEADER_H);
    if (shots) {
        /* A stand-in for the shell's header, so a picture reads as the app. */
        lv_obj_t *t = pocketui_label(app_header, "<  RetroAmp", POS_STYLE_TITLE);

        lv_obj_align(t, LV_ALIGN_LEFT_MID, 28, 8);
    }
    app_body = lv_obj_create(app_root);
    lv_obj_remove_style_all(app_body);
    lv_obj_set_width(app_body, LV_PCT(100));
    lv_obj_set_flex_grow(app_body, 1);
    lv_obj_set_flex_flow(app_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(app_body, POCKETUI_PAD, 0);
    lv_obj_set_style_pad_top(app_body, POCKETUI_BODY_PAD_TOP, 0);
    lv_obj_add_flag(app_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(app_body, LV_DIR_VER);
    lv_obj_update_layout(app_root);
    app_priv = app_mp3.create(app_body);
    pump(20);
}

static int64_t app_stop(void)
{
    int64_t t0 = mono_ms();

    app_mp3.destroy(app_priv);
    t0 = mono_ms() - t0;
    app_priv = NULL;
    lv_obj_delete(app_root);
    app_root = NULL;
    app_body = NULL;
    pump(20);
    return t0;
}

static void shot(const char *name)
{
#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
    char path[512];
    lv_draw_buf_t *snap;
    unsigned char *rgb;
    uint32_t y;

    if (!shots) {
        return;
    }
    snprintf(path, sizeof(path), "%s/%s", shots, name);
    snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!snap) {
        return;
    }
    rgb = malloc((size_t)snap->header.w * snap->header.h * 3);
    for (y = 0; rgb && y < snap->header.h; y++) {
        const unsigned char *src = (const unsigned char *)snap->data + (size_t)y * snap->header.stride;
        unsigned char *dst = rgb + (size_t)y * snap->header.w * 3;
        uint32_t x;

        for (x = 0; x < snap->header.w; x++) {
            dst[x * 3] = src[x * 3 + 2];
            dst[x * 3 + 1] = src[x * 3 + 1];
            dst[x * 3 + 2] = src[x * 3];
        }
    }
    if (rgb) {
        lodepng_encode24_file(path, rgb, snap->header.w, snap->header.h);
    }
    free(rgb);
    lv_draw_buf_destroy(snap);
    printf("note saved %s\n", path);
#else
    (void)name;
#endif
}

/* ---- layout -------------------------------------------------------------------- */

static int n_targets;
static lv_area_t targets[96];

static void target(lv_obj_t *obj, const lv_area_t *body, const char *what, int *bad)
{
    lv_area_t a;
    int k;

    lv_obj_get_coords(obj, &a);
    /* The fullscreen picture runs under the panel's corners on purpose: it
     * is a picture first, and a target the size of the screen. */
    if (lv_area_get_height(&a) < POCKETUI_TOUCH_MIN || lv_area_get_width(&a) < POCKETUI_TOUCH_MIN ||
        (obj != part("fs_vis") &&
         (a.x1 < body->x1 || a.x2 > body->x2 ||
          !pos_display_rect_is_safe(pocketui_display_geometry(), a.x1, a.y1, a.x2, a.y2)))) {
        printf("FAIL %s: a target at %d,%d-%d,%d is not usable\n", what, (int)a.x1, (int)a.y1, (int)a.x2,
               (int)a.y2);
        (*bad)++;
    }
    for (k = 0; k < n_targets; k++) {
        if (a.x1 <= targets[k].x2 && targets[k].x1 <= a.x2 && a.y1 <= targets[k].y2 && targets[k].y1 <= a.y2) {
            printf("FAIL %s: two targets overlap at %d,%d\n", what, (int)a.x1, (int)a.y1);
            (*bad)++;
        }
    }
    if (n_targets < 96) {
        targets[n_targets++] = a;
    }
}

static void walk(lv_obj_t *obj, const lv_area_t *clip, const lv_area_t *body, const char *what, int *bad)
{
    uint32_t i;
    lv_area_t a;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }
    lv_obj_get_coords(obj, &a);
    /* Rows scrolled out of the list's view are not targets now; one cut by
     * its edge is judged by what shows. */
    if (a.y2 < clip->y1 || a.y1 > clip->y2) {
        return;
    }
    if (obj != app_body && lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) &&
        !lv_obj_check_type(obj, &lv_label_class) && a.y1 >= clip->y1 && a.y2 <= clip->y2) {
        target(obj, body, what, bad);
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *c = lv_obj_get_child(obj, i);
        lv_area_t sub = *clip;

        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE) && obj != app_body) {
            lv_area_t mine;

            lv_obj_get_coords(obj, &mine);
            _lv_area_intersect(&sub, clip, &mine);
        }
        walk(c, &sub, body, what, bad);
    }
}

static void check_layout(const char *what, int at_least)
{
    lv_area_t body;
    int bad = 0;
    char line[200];
    lv_obj_t *frame = lv_obj_get_child(app_body, 0);
    lv_area_t fa;

    lv_obj_update_layout(app_body);
    lv_obj_get_coords(app_body, &body);
    n_targets = 0;
    walk(app_body, &body, &body, what, &bad);
    snprintf(line, sizeof(line), "%s: %d targets, each at least 64 px, inside the safe area, none overlapping",
             what, n_targets);
    check(line, bad == 0 && n_targets >= at_least);
    lv_obj_get_coords(frame, &fa);
    snprintf(line, sizeof(line), "%s: the screen fits its body: nothing scrolls but the list", what);
    check(line, lv_obj_get_scroll_bottom(app_body) <= 0 && fa.y2 <= body.y2);
}

/* ---- journeys ------------------------------------------------------------------- */

static void open_row(const char *name)
{
    tap_obj(mp3_app_row(app_priv, name));
}

/* The folder is read on a thread: wait until a listing is on screen. */
static bool settled(int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        if (mp3_app_ctl(app_priv)->list && !mp3_app_ctl(app_priv)->loading) {
            return true;
        }
        pump(20);
    }
    return mp3_app_ctl(app_priv)->list != NULL;
}

static void to_folder(const char *folder)
{
    char want[64];
    int k;

    snprintf(want, sizeof(want), "Music/%s", folder);
    settled(3000);
    if (says(CAPTION, want)) {
        return;
    }
    for (k = 0; k < 6 && !says(CAPTION, "LIBRARY"); k++) {
        tap("up");
        pump(150);
        settled(2000);
    }
    wait_row("Music", 2000);
    open_row("Music");
    wait_row(folder, 2000);
    open_row(folder);
    wait_for(CAPTION, want, 2000);
}

static void to_album(void)
{
    to_folder("album");
}

static void journey(const char *o)
{
    char line[160];
    char was[16];

    app_start();
    check("the app opens on the places, or the folder last shown", settled(3000));
    check_layout(o, 12);
    check("no keyboard is ever asked for", g_keyboard_asked == 0);

    to_album();
    check("a place, then a folder: the caption says where, and counts", says(CAPTION, "Music/album") &&
                                                                         enabled("up") &&
                                                                         strcmp(view()->count, "3 TRACKS") == 0);
    tap("stop");
    pump(100);
    open_row("a1.wav");
    check("a track tapped plays: PLAYING, its name, PAUSE shown, the header hint",
          wait_for(STATE, "PLAYING", 3000) && says(TITLE, "a1") && view()->pause_shown &&
              strcmp(g_hint, "PLAYING") == 0);
    check("  its place in the folder, its length and what it is",
          says(TRACK, "TRACK 1/3") && strcmp(view()->total, "0:04") == 0 && view()->format_lit &&
              strcmp(view()->codec, "PCM_S16LE") == 0 && strcmp(view()->rate, "44.1 KHZ") == 0);
    check("  the display's line is the family's: number, title, length", says(MARQUEE, "1. a1 (0:04)"));
    check_layout(strcmp(o, "portrait") == 0 ? "portrait playing" : "landscape playing", 14);
    pump(500);
    check("the visualiser moves with the music (the helper's frames of the decoded audio)",
          mp3_app_vis_level(app_priv) > 0.2f);

    tap("play");
    check("PAUSE pauses: PLAY offered, the hint gone", wait_for(STATE, "PAUSED", 1500) && !view()->pause_shown &&
                                                           strcmp(g_hint, "") == 0);
    pump(1500);
    check("  and the picture comes to rest: nothing is drawn from a signal that is not there",
          mp3_app_vis_level(app_priv) < 0.01f);
    tap("play");
    check("PLAY resumes", wait_for(STATE, "PLAYING", 1500) && view()->pause_shown);
    snprintf(was, sizeof(was), "%s", view()->clock);
    tap("clock");
    check("a tap on the clock shows what is left", view()->clock[0] == '-' && strcmp(was, view()->clock) != 0);
    tap("clock");
    check("  and another what has played", view()->clock[0] != '-');
    tap("next");
    check("NEXT plays the next track", wait_for(TITLE, "a2", 2000) && wait_for(TRACK, "TRACK 2/3", 2000) &&
                                           wait_for(STATE, "PLAYING", 3000));
    tap("prev");
    check("PREV plays the one before", wait_for(TRACK, "TRACK 1/3", 2000) && wait_for(STATE, "PLAYING", 3000));
    tap("stop");
    check("STOP stops", wait_for(STATE, "STOPPED", 1500) && !enabled("stop") && strcmp(g_hint, "") == 0);

    /* The volume: a touch at the right end, then in the middle. */
    {
        lv_area_t a;

        lv_obj_get_coords(part("volume"), &a);
        press_at(a.x2 - 12, a.y1 + lv_area_get_height(&a) / 2);
        check("the volume slider sets the system volume: its right end is 100 %", g_volume == 100 &&
                                                                                  strcmp(view()->volume, "VOL 100%") == 0);
        press_at(a.x1 + 60, a.y1 + lv_area_get_height(&a) / 2);
        check("  and its left end the quietest step", g_volume == 10);
        g_volume = 70;
        pump(100);
    }

    /* Repeat and shuffle. */
    tap("repeat");
    check("REP: the queue again", view()->repeat == MP3_REPEAT_ALL);
    open_row("a3.wav");
    wait_for(STATE, "PLAYING", 3000);
    check("  NEXT from the last track goes round to the first", enabled("next"));
    tap("next");
    check("  and it does", wait_for(TRACK, "TRACK 1/3", 2000));
    tap("repeat");
    check("REP 1: the track again", view()->repeat == MP3_REPEAT_ONE);
    tap("repeat");
    check("REP off", view()->repeat == MP3_REPEAT_OFF);
    tap("shuffle");
    check("SHUF on: the current track stays, the order is drawn", view()->shuffle && says(TRACK, "TRACK 1/3"));
    tap("next");
    pump(300);
    tap("next");
    check("  three tracks, each once: after two NEXTs there is no next", wait_for(STATE, "PLAYING", 3000) &&
                                                                          !enabled("next"));
    tap("shuffle");
    check("SHUF off", !view()->shuffle);
    tap("stop");
    wait_for(STATE, "STOPPED", 1500);

    open_row("a3.wav");
    check("the last track plays to its end, and the folder's end is said",
          wait_for(STATE, "PLAYING", 3000) && wait_for(MARQUEE, "End of album.", 8000) &&
              wait_for(STATE, "STOPPED", 500));

    snprintf(line, sizeof(line), "%s: closing mid-track leaves no helper", o);
    open_row("a1.wav");
    wait_for(STATE, "PLAYING", 3000);
    check(line, app_stop() < 1000 && no_child());
}

static void seeking(void)
{
    lv_obj_t *bar;
    lv_area_t a;

    use_display(POS_ROTATION_0);
    app_start();
    to_folder("long");
    open_row("l1.wav");
    wait_for(STATE, "PLAYING", 3000);
    pump(300);
    bar = part("seek");
    lv_obj_update_layout(bar);
    lv_obj_get_coords(bar, &a);
    press_at(a.x1 + lv_area_get_width(&a) * 8 / 10, a.y1 + lv_area_get_height(&a) / 2);
    pump(300);
    check("a tap at 80 % of the bar seeks there (0:07 or 0:08 of 0:10)",
          (strcmp(view()->elapsed, "0:07") == 0 || strcmp(view()->elapsed, "0:08") == 0) &&
              strcmp(view()->total, "0:10") == 0);
    /* Pressed at 10 %, dragged to 50 %, lifted: one seek, to about 0:05. */
    finger_point.x = a.x1 + lv_area_get_width(&a) / 10;
    finger_point.y = a.y1 + lv_area_get_height(&a) / 2;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(60);
    finger_point.x = a.x1 + lv_area_get_width(&a) * 5 / 10;
    pump(60);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(200);
    check("  a drag seeks where the finger is lifted",
          strcmp(view()->elapsed, "0:04") == 0 || strcmp(view()->elapsed, "0:05") == 0);

    /* Leave part way through and come back: the place is kept. */
    tap("play");
    wait_for(STATE, "PAUSED", 1500);
    app_stop();
    check("closed: no helper", no_child());
    app_start();
    settled(3000);
    check("opened again: the folder, the track chosen, and where it was left",
          wait_for(CAPTION, "Music/long", 3000) && says(TITLE, "l1") && says(STATE, "STOPPED") &&
              strstr(view()->marquee, "PLAY carries on from") != NULL);
    tap("play");
    check("  PLAY carries on from there", wait_for(STATE, "PLAYING", 3000) &&
                                              (pump(300), mp3_app_ctl(app_priv)->player.pos_ms >= 4000));
    tap("stop");
    wait_for(STATE, "STOPPED", 1500);
    app_stop();
}

static void fullscreen(void)
{
    char first[24];

    use_display(POS_ROTATION_90);
    app_start();
    to_folder("long");
    open_row("l1.wav");
    wait_for(STATE, "PLAYING", 3000);
    snprintf(first, sizeof(first), "%s", mp3_app_vis(app_priv));
    tap("vismode");
    check("VIS changes the visualisation", strcmp(first, mp3_app_vis(app_priv)) != 0);
    tap("vis");
    check("a tap on the visualiser gives it the screen", mp3_app_fullscreen(app_priv) == 1);
    check_layout("fullscreen", 6);
    snprintf(first, sizeof(first), "%s", mp3_app_vis(app_priv));
    tap("fs_next");
    check("  its bar changes the picture", strcmp(first, mp3_app_vis(app_priv)) != 0);
    tap("fs_prev");
    check("  and back", strcmp(first, mp3_app_vis(app_priv)) == 0);
    tap("fs_play");
    check("  pauses", wait_for(STATE, "PAUSED", 1500));
    check("Back leaves the fullscreen picture first", app_mp3.back(app_priv) == 1 && mp3_app_fullscreen(app_priv) == 0);
    check("  and then has nothing more of the app's to leave", app_mp3.back(app_priv) == 0);
    tap("skin");
    check("SKIN changes the skin", strcmp(mp3_app_skin(app_priv), "amber") == 0);
    app_stop();
    app_start();
    settled(3000);
    check("the skin and the visualisation are remembered",
          strcmp(mp3_app_skin(app_priv), "amber") == 0 && strcmp(first, mp3_app_vis(app_priv)) == 0);
    tap("skin");
    tap("skin");
    tap("skin");
    while (strcmp(mp3_app_vis(app_priv), "spectrum") != 0) {
        tap("vismode");
    }
    app_stop();
    check("closed: no helper", no_child());
    use_display(POS_ROTATION_0);
}

static void rotate_while_playing(void)
{
    use_display(POS_ROTATION_0);
    app_start();
    to_album();
    open_row("a1.wav");
    wait_for(STATE, "PLAYING", 3000);
    /* The shell rotates by recreating the app on the new body. */
    check("rotating mid-track: the old app closes at once and leaves no helper", app_stop() < 1000 && no_child());
    use_display(POS_ROTATION_90);
    app_start();
    check("and the new one comes back on the same folder", wait_for(CAPTION, "Music/album", 3000));
    check_layout("landscape after rotating", 12);
    app_stop();
    use_display(POS_ROTATION_0);
}

static void churn(void)
{
    int k;
    uint32_t before;
    int ok = 1;
    struct mallinfo2 m0;
    struct mallinfo2 m2;

    app_start();
    wait_for(CAPTION, "Music/album", 3000);
    app_stop();
    before = lv_obj_get_child_count(g_content);
    for (k = 0; k < 20; k++) {
        app_start();
        wait_for(CAPTION, "Music/album", 3000);
        if (k % 2) {
            open_row("a2.wav");
            wait_for(STATE, "PLAYING", 3000);
            if (k % 4 == 1) {
                /* A field visualisation holds memory of its own. */
                tap("vismode");
                tap("vismode");
                tap("vismode");
                tap("vismode");
                pump(200);
            }
        }
        app_stop();
        ok &= no_child();
    }
    check("twenty opens and closes, half of them playing: no helper", ok);
    check("and no LVGL objects left behind", lv_obj_get_child_count(g_content) == before);
    app_start();
    settled(3000);
    while (strcmp(mp3_app_vis(app_priv), "spectrum") != 0) {
        tap("vismode");
    }
    app_stop();

    /* The heap: sixty more opens and closes give back what they took (the
     * bound and its reasons are docs/apps/RETROAMP.md, Tests). */
    for (k = 0; k < 20; k++) {
        app_start();
        wait_for(CAPTION, "Music/album", 3000);
        app_stop();
    }
    pump(200);
    m0 = mallinfo2();
    for (k = 0; k < 60; k++) {
        app_start();
        wait_for(CAPTION, "Music/album", 3000);
        app_stop();
    }
    pump(200);
    m2 = mallinfo2();
    printf("note heap after sixty more opens and closes: %+ld bytes\n", (long)m2.uordblks - (long)m0.uordblks);
    check("and they leak nothing (under 256 bytes per open on average)",
          (long)m2.uordblks - (long)m0.uordblks < 61 * 256);
}

/* ---- pictures --------------------------------------------------------------------- */

static void pictures(const char *o)
{
    static const char *const modes[] = { "spectrum", "scope", "iris", "meters", "nebula", "tunnel", "kaleido" };
    char line[96];
    size_t k;
    int s;

    app_start();
    settled(3000);
    snprintf(line, sizeof(line), "%s-library.png", o);
    to_folder("Retro Studio");
    tap("up");
    wait_row("Retro Studio", 2000);
    pump(200);
    shot(line);
    to_folder("Retro Studio");
    open_row("03 Neon Groove.wav");
    wait_for(STATE, "PLAYING", 3000);
    for (k = 0; k < sizeof(modes) / sizeof(modes[0]); k++) {
        while (strcmp(mp3_app_vis(app_priv), modes[k]) != 0) {
            tap("vismode");
        }
        pump(k >= 4 ? 2600 : 1300);
        snprintf(line, sizeof(line), "%s-%s.png", o, modes[k]);
        shot(line);
    }
    for (k = 0; k < sizeof(modes) / sizeof(modes[0]); k++) {
        if (k == 1 || k == 3) {
            continue;
        }
        while (strcmp(mp3_app_vis(app_priv), modes[k]) != 0) {
            tap("vismode");
        }
        tap("vis");
        pump(k >= 4 ? 3000 : 1200);
        snprintf(line, sizeof(line), "%s-full-%s.png", o, modes[k]);
        shot(line);
        tap("fs_close");
        pump(100);
    }
    while (strcmp(mp3_app_vis(app_priv), "iris") != 0) {
        tap("vismode");
    }
    for (s = 1; s < 4; s++) {
        tap("skin");
        pump(900);
        snprintf(line, sizeof(line), "%s-skin-%s.png", o, mp3_app_skin(app_priv));
        shot(line);
    }
    tap("skin");
    while (strcmp(mp3_app_vis(app_priv), "spectrum") != 0) {
        tap("vismode");
    }
    tap("shuffle");
    tap("repeat");
    tap("play");
    wait_for(STATE, "PAUSED", 1500);
    pump(700);
    snprintf(line, sizeof(line), "%s-paused.png", o);
    shot(line);
    tap("shuffle");
    tap("repeat");
    tap("repeat");
    tap("stop");
    wait_for(STATE, "STOPPED", 1500);
    app_stop();
}

/* Something to look at and to listen to: a kick, a bass line, a chord and a
 * hi-hat at 120 beats a minute. Real audio, decoded by the real helper. */
static void write_song(const char *path, unsigned ms, unsigned seed)
{
    static const double bass[8] = { 55.0, 55.0, 65.41, 55.0, 73.42, 73.42, 49.0, 55.0 };
    uint8_t h[POCKETWAV_HEADER_BYTES];
    unsigned rate = 44100;
    unsigned frames = (unsigned)((uint64_t)rate * ms / 1000u);
    FILE *f = fopen(path, "wb");
    unsigned i;
    unsigned lcg = seed * 2654435761u + 1u;

    pocketwav_header(h, rate, 1, frames * 2u);
    fwrite(h, 1, sizeof(h), f);
    for (i = 0; i < frames; i++) {
        double t = (double)i / rate;
        double beat = fmod(t, 0.5);
        double half = fmod(t + 0.25, 0.5);
        double note = bass[((unsigned)(t / 0.5) + seed) % 8];
        double v;
        int16_t s;

        lcg = lcg * 1664525u + 1013904223u;
        v = 0.55 * exp(-beat * 9.0) * sin(2.0 * M_PI * (48.0 + 70.0 * exp(-beat * 30.0)) * beat);
        v += 0.22 * (fmod(t * note, 1.0) * 2.0 - 1.0) * (0.4 + 0.6 * exp(-beat * 3.0));
        v += 0.07 * (sin(2.0 * M_PI * note * 4.0 * t) + sin(2.0 * M_PI * note * 5.04 * t) +
                     sin(2.0 * M_PI * note * 6.0 * t) + 0.6 * sin(2.0 * M_PI * note * 12.0 * t));
        v += 0.10 * exp(-half * 40.0) * ((double)(lcg >> 16) / 32768.0 - 1.0);
        v += 0.05 * sin(2.0 * M_PI * (880.0 + 440.0 * sin(t * 1.3 + seed)) * t) * (0.5 + 0.5 * sin(t * 5.0));
        v = v > 0.95 ? 0.95 : v < -0.95 ? -0.95 : v;
        s = (int16_t)lrint(v * 30000.0);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
}

int main(void)
{
    static const char *const songs[] = { "01 Midnight Drive.wav", "02 Solnedgang over fjorden.wav",
                                         "03 Neon Groove.wav",    "04 Stjerneport.wav",
                                         "05 Kvikksolv.wav",      "06 Nordlys.wav",
                                         "07 Last Tape Standing.wav" };
    lv_indev_t *finger;
    const char *helper = getenv("MP3_HELPER");
    char cmd[300];
    char path[300];
    FILE *f;
    size_t k;

    setvbuf(stdout, NULL, _IOLBF, 0);
    if (!helper || access(helper, X_OK) != 0) {
        printf("FAIL set MP3_HELPER to tests/pos-mp3-testhooks\n");
        return 2;
    }
    shots = getenv("MP3_SHOTS");
    snprintf(root, sizeof(root), "/tmp/mp3-app-%ld", (long)getpid());
    mkdir(root, 0700);
    snprintf(path, sizeof(path), "%s/audio", root);
    mkdir(path, 0700);
    setenv("POS_MP3_FAKE_AUDIO", path, 1);
    snprintf(path, sizeof(path), "%s/audio/route", root);
    f = fopen(path, "w");
    fputs("0\n", f);
    fclose(f);
    snprintf(path, sizeof(path), "%s/home", root);
    mkdir(path, 0700);
    setenv("HOME", path, 1);
    snprintf(path, sizeof(path), "%s/home/Music", root);
    mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/home/Music/album", root);
    mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/home/Music/long", root);
    mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/home/Music/album/a1.wav", root);
    write_song(path, 4000, 1);
    snprintf(path, sizeof(path), "%s/home/Music/album/a2.wav", root);
    write_song(path, 4000, 2);
    snprintf(path, sizeof(path), "%s/home/Music/album/a3.wav", root);
    write_song(path, 4000, 3);
    snprintf(path, sizeof(path), "%s/home/Music/long/l1.wav", root);
    write_song(path, 10000, 4);
    if (shots) {
        snprintf(path, sizeof(path), "%s/home/Music/Retro Studio", root);
        mkdir(path, 0755);
        snprintf(path, sizeof(path), "%s/home/Music/Mixtapes", root);
        mkdir(path, 0755);
        for (k = 0; k < sizeof(songs) / sizeof(songs[0]); k++) {
            snprintf(path, sizeof(path), "%s/home/Music/Retro Studio/%s", root, songs[k]);
            write_song(path, k == 2 ? 240000 : 3000, (unsigned)k + 7);
        }
    }
    snprintf(path, sizeof(path), "%s/run", root);
    mkdir(path, 0700);
    setenv("POCKETOS_RUNTIME_DIR", path, 1);
    snprintf(path, sizeof(path), "%s/state", root);
    setenv("POCKETOS_STATE_DIR", path, 1);
    setenv("POCKETOS_MP3_MEDIA_ROOTS", "", 1);
    unsetenv("POCKETOS_MUSIC_DIR");
    unsetenv("POCKETOS_RECORDINGS_DIR");
    setenv("POCKETOS_MP3_HELPER", helper, 1);
    setenv("POCKETOS_AUDIO_ALLOW_UNVERIFIED", "playback", 1);

    lv_init();
    disp = lv_display_create(PANEL_W, PANEL_H);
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

    if (shots) {
        /* Pictures only: MP3_SHOTS=<dir> (docs/apps/RETROAMP.md). */
        use_display(POS_ROTATION_0);
        pictures("portrait");
        use_display(POS_ROTATION_90);
        pictures("landscape");
    } else {
        use_display(POS_ROTATION_0);
        journey("portrait");
        use_display(POS_ROTATION_90);
        journey("landscape");
        seeking();
        fullscreen();
        rotate_while_playing();
        churn();
    }

    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", root);
    if (system(cmd) != 0) {
        printf("note: could not remove %s\n", root);
    }
    printf("mp3_app_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
