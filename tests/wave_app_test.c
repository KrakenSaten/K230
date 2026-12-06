/*
 * Wave in the running app, under a real LVGL pointer device and the real
 * key stream, driving tests/fake_pos_wave.sh in place of its audio helper.
 *
 * The model, the controller, the layout policy, the analyser and the helper
 * client have their own tests. This one proves the screen, in portrait and in
 * landscape: three tabs and no send or receive mode; Wave listens by itself
 * from the moment it opens, with the live listen; typing reaches the field
 * and SEND and Enter follow it; a send shows in the conversation at once,
 * pauses the listen and gives it back; MIC ON / MIC OFF turn the microphone
 * off and on, with the header hint; received and sent messages are bubbles
 * that survive a restart and clear with two taps; a quick message sends with
 * one tap; a tap on a bubble copies it into the field; SPECTRUM reads the
 * analyser's frames, names the peak and freezes; SETUP picks the speed;
 * a message that arrives on another tab is counted on WAVE; errors are shown
 * in words and never loop; leaving the app ends the helper within its bound;
 * every control is a 64 px target; nothing makes the body scroll. And the
 * keyboard: in portrait a tap on the field brings it up; in landscape it
 * never comes up by itself, KEYS brings it, and with it up the screen is the
 * composer row alone.
 *
 * With $WAVE_SHOTS_DIR set it also writes a PNG of each screen it reaches.
 *
 * No audio device is opened at any point: the helper is a shell script.
 * Needs LVGL; built by ui/shell/CMakeLists.txt (host only) and run by
 * tests/wave_shell_test.sh with WAVE_FAKE_HELPER set.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "app.h"
#include "pocketui.h"
#include "wave_protocol.h"
#if LV_USE_LODEPNG
#include "src/libs/lodepng/lodepng.h"
#endif

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* A square display that holds both orientations' bodies. */
#define PANEL_W 1232
#define PANEL_H 1232
/* Where the shell's content area starts for Wave (ui/shell/chrome.h): the
 * top edge, as for every app since the full-width bar went (DS §36). */
#define STATUS_H chrome_height(chrome_resolve(app_wave.chrome, false, false))
#define PORTRAIT_W 568
#define PORTRAIT_H 1232
/* The landscape body is the 1232 x 568 display under the app header, and
 * the touch keyboard (296) takes its height from the body while it is up;
 * the test body pads 20 around and 24 on top. */
#define LANDSCAPE_W 1232
#define LANDSCAPE_H (568 - STATUS_H - POCKETUI_HEADER_H)
#define LANDSCAPE_KB_H (LANDSCAPE_H - 296)

extern const struct pocketos_app app_wave;

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    if (ok) {
        printf("ok   %s\n", what);
    } else {
        failed++;
        printf("FAIL %s\n", what);
    }
}

/* ---- the shell's side of app.h ----------------------------------------- */

static char hint[32];
static int hint_writes;
static int landscape;
static lv_obj_t *g_content;
static void body_follows_keyboard(void);
static int kb_shown;
static int kb_show_calls;

void pocketos_shell_set_status_hint(const char *text)
{
    snprintf(hint, sizeof(hint), "%s", text ? text : "");
    hint_writes++;
}
void pocketos_shell_go_home(void) { }
/* In front: no lock and no alarm over the app (ui/shell/shell.c). */
static int g_in_front = 1;
bool pocketos_shell_app_in_front(void) { return g_in_front != 0; }
int pocketos_shell_reduced_motion(void) { return 0; }
int64_t pocketos_shell_system_day(void) { return -1; }
const char *pocketos_shell_radio_state(void) { return NULL; }
/* The system volume the app reads before a send (ui/shell/volume.h). */
static int g_volume_effective = 100;
int pocketos_shell_volume_effective(void) { return g_volume_effective; }
void pocketos_shell_keyboard_show(enum pocketos_kb_return ret, void (*on_done)(void *user), void *user)
{
    (void)ret;
    (void)on_done;
    (void)user;
    kb_shown = 1;
    kb_show_calls++;
    body_follows_keyboard();
}
void pocketos_shell_keyboard_hide(void)
{
    kb_shown = 0;
    body_follows_keyboard();
}
int pocketos_shell_keyboard_visible(void) { return kb_shown; }
void pocketos_shell_orientation(struct pocketos_orientation *out)
{
    memset(out, 0, sizeof(*out));
    out->landscape = landscape;
    out->next_landscape = landscape;
    out->keyboard = landscape ? POCKETOS_KEYBOARD_PRESENT : POCKETOS_KEYBOARD_ABSENT;
}
/* As the shell does: the touch keyboard takes its height from the body. */
static void body_follows_keyboard(void)
{
    if (!g_content) {
        return;
    }
    if (landscape) {
        lv_obj_set_size(g_content, LANDSCAPE_W, kb_shown ? LANDSCAPE_KB_H : LANDSCAPE_H);
    } else {
        lv_obj_set_size(g_content, PORTRAIT_W,
                        PORTRAIT_H - STATUS_H - POCKETUI_HEADER_H - (kb_shown ? 296 : 0));
    }
}

/* ---- display, finger, keys, time --------------------------------------- */

static uint8_t draw_buf[PANEL_W * 40 * 4];
static lv_indev_state_t finger_state = LV_INDEV_STATE_RELEASED;
static lv_point_t finger_point;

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

static void pump(int ms)
{
    int t;

    for (t = 0; t < ms; t += 5) {
        lv_tick_inc(5);
        lv_timer_handler();
    }
}

static int64_t real_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static lv_obj_t *app_body;
static void *app_priv;

static lv_obj_t *find_label(lv_obj_t *obj, const char *text, int partial)
{
    uint32_t i;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *t = lv_label_get_text(obj);

        if (t && (partial ? strstr(t, text) != NULL : strcmp(t, text) == 0)) {
            return obj;
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *hit = find_label(lv_obj_get_child(obj, i), text, partial);

        if (hit) {
            return hit;
        }
    }
    return NULL;
}

static int shows(const char *text) { return find_label(app_body, text, 0) != NULL; }
static int shows_part(const char *text) { return find_label(app_body, text, 1) != NULL; }

static lv_obj_t *target_of(const char *text)
{
    lv_obj_t *o = find_label(app_body, text, 0);

    while (o && !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) {
        o = lv_obj_get_parent(o);
    }
    return o;
}

static void tap_obj(lv_obj_t *obj, const char *what)
{
    lv_area_t a;

    if (!obj) {
        printf("FAIL tap on \"%s\": not on screen\n", what);
        failed++;
        checks++;
        return;
    }
    lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);
    lv_obj_update_layout(obj);
    lv_obj_get_coords(obj, &a);
    finger_point.x = a.x1 + lv_area_get_width(&a) / 2;
    finger_point.y = a.y1 + lv_area_get_height(&a) / 2;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(60);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(60);
}

static void tap(const char *text)
{
    tap_obj(target_of(text), text);
}

static int disabled(const char *text)
{
    lv_obj_t *o = target_of(text);

    return o && lv_obj_has_state(o, LV_STATE_DISABLED);
}

static void type(const char *s)
{
    int guard;

    for (; *s; s++) {
        pos_input_push_key((pos_key_t)(unsigned char)*s);
        for (guard = 0; guard < 40 && pos_input_queued() > 0; guard++) {
            pump(10);
        }
    }
    pump(40);
}

static lv_obj_t *find_field(lv_obj_t *obj)
{
    uint32_t i;

    if (!obj) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_textarea_class)) {
        return obj;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *hit = find_field(lv_obj_get_child(obj, i));

        if (hit) {
            return hit;
        }
    }
    return NULL;
}

/* Let the helper run in real time while LVGL keeps polling it, until the
 * screen shows text (or, with partial, contains it). */
static int wait_for(const char *text, int partial, int bound_ms)
{
    int64_t end = real_ms() + bound_ms;

    while (real_ms() < end) {
        struct timespec d = { 0, 5 * 1000000L };

        pump(10);
        if (partial ? shows_part(text) : shows(text)) {
            return 1;
        }
        nanosleep(&d, NULL);
    }
    return 0;
}

static int small_targets(lv_obj_t *obj)
{
    uint32_t i;
    int bad = 0;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) && obj != app_body) {
        lv_area_t a;

        lv_obj_get_coords(obj, &a);
        if (lv_area_get_height(&a) < POCKETUI_TOUCH_MIN || lv_area_get_width(&a) < POCKETUI_TOUCH_MIN) {
            printf("     small target %dx%d\n", (int)lv_area_get_width(&a), (int)lv_area_get_height(&a));
            bad++;
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        bad += small_targets(lv_obj_get_child(obj, i));
    }
    return bad;
}

/* The panel as the platform describes it (ui/pocketui/pos_display.h): the
 * app takes its corner clearance, and so its shape, from this. */
static void use_geometry(void)
{
    struct pos_panel panel = {
        .width = PORTRAIT_W,
        .height = PORTRAIT_H,
        .corners = { 30, 30, 30, 30 },
    };
    struct pos_display_geometry g;

    pos_display_geometry_init(&g, &panel, landscape ? POS_ROTATION_90 : POS_ROTATION_0);
    pocketui_set_display_geometry(&g);
}

static void app_start(void)
{
    use_geometry();
    body_follows_keyboard();
    app_body = lv_obj_create(g_content);
    lv_obj_remove_style_all(app_body);
    lv_obj_set_size(app_body, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(app_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(app_body, POCKETUI_PAD, 0);
    lv_obj_set_style_pad_top(app_body, POCKETUI_BODY_PAD_TOP, 0);
    lv_obj_set_style_pad_row(app_body, POCKETUI_PAD, 0);
    lv_obj_add_flag(app_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(app_body, LV_DIR_VER);
    app_priv = app_wave.create(app_body);
    pump(80);
}

static void app_stop(void)
{
    pocketos_shell_keyboard_hide();
    app_wave.destroy(app_priv);
    app_priv = NULL;
    lv_obj_delete(app_body);
    app_body = NULL;
    pocketos_shell_set_status_hint(""); /* as shell.c app_close() does */
    pump(20);
}

static char pidfile[PATH_MAX];

static pid_t helper_pid(void)
{
    FILE *f = fopen(pidfile, "r");
    long pid = -1;

    if (f) {
        if (fscanf(f, "%ld", &pid) != 1) {
            pid = -1;
        }
        fclose(f);
    }
    return (pid_t)pid;
}

/* The helper's pid, once it has started and written it. */
static pid_t wait_helper_pid(int bound_ms)
{
    int64_t end = real_ms() + bound_ms;
    pid_t pid;

    while ((pid = helper_pid()) <= 0 && real_ms() < end) {
        struct timespec d = { 0, 5 * 1000000L };

        pump(10);
        nanosleep(&d, NULL);
    }
    return pid;
}

static int gone(pid_t pid)
{
    return pid > 0 && kill(pid, 0) != 0 && errno == ESRCH;
}

static int dir_empty(const char *path)
{
    DIR *d = opendir(path);
    struct dirent *e;
    int n = 0;

    if (!d) {
        return 1;
    }
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0) {
            n++;
        }
    }
    closedir(d);
    return n == 0;
}

/* ---- the tests --------------------------------------------------------- */

/* The body never scrolls: whatever is laid out fits the content box. */
static int body_fits(void)
{
    lv_obj_update_layout(app_body);
    return lv_obj_get_scroll_y(app_body) == 0 && !lv_obj_has_flag(app_body, LV_OBJ_FLAG_HIDDEN) &&
           ({
               lv_area_t body;
               lv_area_t frame;
               lv_obj_t *f = lv_obj_get_child(app_body, 0);

               lv_obj_get_coords(app_body, &body);
               lv_obj_get_coords(f, &frame);
               frame.y2 <= body.y2 && frame.x2 <= body.x2;
           });
}

static void set_env_file(const char *name, const char *dir, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", dir, name);
}

static int log_has(const char *path, const char *text)
{
    char buf[8192];
    FILE *f = fopen(path, "r");
    size_t n = 0;

    if (!f) {
        return 0;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    return strstr(buf, text) != NULL;
}

/* Let real time pass with LVGL polling: the helper and the analyser run. */
static void run_ms(int ms)
{
    int64_t end = real_ms() + ms;

    while (real_ms() < end) {
        struct timespec d = { 0, 5 * 1000000L };

        pump(10);
        nanosleep(&d, NULL);
    }
}

/* Until the screen no longer shows text. */
static int wait_gone(const char *text, int bound_ms)
{
    int64_t end = real_ms() + bound_ms;

    while (real_ms() < end) {
        run_ms(20);
        if (!shows(text)) {
            return 1;
        }
    }
    return 0;
}

static int wait_hint(const char *want, int bound_ms)
{
    int64_t end = real_ms() + bound_ms;

    while (real_ms() < end) {
        run_ms(20);
        if (strcmp(hint, want) == 0) {
            return 1;
        }
    }
    return 0;
}

/* The text of the first visible label that ends with tail, or "". */
static const char *label_ending(lv_obj_t *obj, const char *tail)
{
    uint32_t i;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return "";
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *t = lv_label_get_text(obj);
        size_t n = t ? strlen(t) : 0;
        size_t k = strlen(tail);

        if (n >= k && strcmp(t + n - k, tail) == 0) {
            return t;
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        const char *hit = label_ending(lv_obj_get_child(obj, i), tail);

        if (hit[0]) {
            return hit;
        }
    }
    return "";
}

/* How many times text occurs in a file. */
static int count_in(const char *path, const char *text)
{
    static char buf[65536];
    FILE *f = fopen(path, "r");
    size_t n;
    int count = 0;
    const char *p;

    if (!f) {
        return 0;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    for (p = buf; (p = strstr(p, text)) != NULL; p += strlen(text)) {
        count++;
    }
    return count;
}

/* ---- screenshots ----------------------------------------------------------- *
 *
 * $WAVE_SHOTS_DIR: one PNG per screen this test reaches, cropped to the app's
 * body. There is no header in them: that is the shell's, and the shell is not
 * here. $WAVE_THEME and $WAVE_MODE pick the theme.
 */
static const char *shots_dir;
static int shots_taken;

static void shot(const char *name)
{
#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
    char path[512];
    lv_draw_buf_t *snap;
    unsigned char *rgb;
    lv_area_t c;
    int32_t w;
    int32_t h;
    int32_t y;

    if (!shots_dir) {
        return;
    }
    pump(120);
    snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!snap) {
        printf("FAIL snapshot %s\n", name);
        failed++;
        return;
    }
    lv_obj_get_coords(g_content, &c);
    w = lv_area_get_width(&c);
    h = lv_area_get_height(&c);
    rgb = malloc((size_t)w * (size_t)h * 3);
    if (!rgb) {
        lv_draw_buf_destroy(snap);
        return;
    }
    /* LVGL RGB888 is stored B,G,R in memory; PNG wants R,G,B. */
    for (y = 0; y < h; y++) {
        const unsigned char *src = (const unsigned char *)snap->data +
                                   (size_t)(y + c.y1) * snap->header.stride + (size_t)c.x1 * 3;
        unsigned char *dst = rgb + (size_t)y * (size_t)w * 3;
        int32_t x;

        for (x = 0; x < w; x++) {
            dst[x * 3 + 0] = src[x * 3 + 2];
            dst[x * 3 + 1] = src[x * 3 + 1];
            dst[x * 3 + 2] = src[x * 3 + 0];
        }
    }
    snprintf(path, sizeof(path), "%s/%s.png", shots_dir, name);
    if (lodepng_encode24_file(path, rgb, (unsigned)w, (unsigned)h)) {
        printf("FAIL writing %s\n", path);
        failed++;
    } else {
        shots_taken++;
    }
    free(rgb);
    lv_draw_buf_destroy(snap);
#else
    (void)name;
#endif
}

int main(void)
{
    lv_display_t *disp;
    lv_indev_t *finger;
    char state_dir[] = "/tmp/wave-app-state-XXXXXX";
    char run_dir[] = "/tmp/wave-app-run-XXXXXX";
    char tmp[] = "/tmp/wave-app-XXXXXX";
    char helper[PATH_MAX];
    char logpath[PATH_MAX];
    const char *fake = getenv("WAVE_FAKE_HELPER");
    char script[PATH_MAX];
    FILE *f;
    lv_obj_t *field;

    if (!fake || !realpath(fake, script) || !mkdtemp(state_dir) || !mkdtemp(run_dir) || !mkdtemp(tmp)) {
        fprintf(stderr, "set WAVE_FAKE_HELPER to tests/fake_pos_wave.sh\n");
        return 2;
    }
    snprintf(helper, sizeof(helper), "%s/pos-wave", tmp);
    f = fopen(helper, "w");
    if (!f) {
        return 2;
    }
    fprintf(f, "#!/bin/sh\nexec bash '%s' \"$@\"\n", script);
    fclose(f);
    chmod(helper, 0755);
    snprintf(pidfile, sizeof(pidfile), "%s/helper.pid", tmp);
    set_env_file("helper.log", tmp, logpath, sizeof(logpath));
    setenv("POCKETOS_WAVE_HELPER", helper, 1);
    setenv("WAVE_FAKE_PIDFILE", pidfile, 1);
    setenv("WAVE_FAKE_LOG", logpath, 1);
    setenv("WAVE_FAKE", "auto", 1);
    setenv("POCKETOS_STATE_DIR", state_dir, 1);
    setenv("POCKETOS_RUNTIME_DIR", run_dir, 1);

    lv_init();
    disp = lv_display_create(PANEL_W, PANEL_H);
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    finger = lv_indev_create();
    lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(finger, read_cb);
    pos_input_init();
    shots_dir = getenv("WAVE_SHOTS_DIR");
    if (getenv("WAVE_THEME") || getenv("WAVE_MODE")) {
        char why[128];

        pos_theme_select(getenv("WAVE_THEME"), getenv("WAVE_MODE"), why, sizeof(why));
    }
    pocketui_init();
    pocketui_style_screen(lv_screen_active());
    g_content = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(g_content);
    lv_obj_set_pos(g_content, 0, STATUS_H + POCKETUI_HEADER_H);

    /* ==== portrait ========================================================== */
    setenv("WAVE_FAKE_SPECTRUM", "room", 1);
    app_start();
    check("three tabs, and no SEND/RECEIVE modes",
          shows("WAVE") && shows("SPECTRUM") && shows("SETUP") && !shows("RECEIVE") && !shows("LISTEN"));
    check("Wave listens by itself as soon as it opens", wait_for("LISTENING", 0, 3000));
    check("the microphone is said to be on: the toggle and the header hint",
          shows("MIC ON") && strcmp(hint, "MIC ON") == 0);
    check("the listen is the live one (analyser frames with the decoder)",
          log_has(logpath, "listen --events --seconds 120 --spectrum"));
    check("an empty conversation says how to start", shows_part("No messages yet."));
    check("SEND is disabled with nothing typed", disabled("SEND"));
    check("quick messages are offered", shows("OK") && shows("HELLO") && shows("ON MY WAY"));
    check("opening does not throw up the keyboard", kb_show_calls == 0);
    check("portrait has no KEYS button", !shows("KEYS"));
    check("every control is at least 64 px (DS 7)", small_targets(app_body) == 0);
    check("the body does not scroll", body_fits());
    run_ms(500);
    shot("portrait-wave-empty");
    field = find_field(app_body);
    check("the message field is the focused object", field && pos_input_focused() == field);

    tap_obj(field, "message field");
    check("portrait: tapping the field asks the shell for the keyboard", kb_shown && kb_show_calls == 1);
    check("with the keyboard up everything still fits", body_fits() && small_targets(app_body) == 0);
    type("DOORS");
    check("typed characters reach the field", field && strcmp(lv_textarea_get_text(field), "DOORS") == 0);
    check("the counter appears and follows", shows("5 / 64 bytes"));
    check("SEND is enabled", !disabled("SEND"));

    /* ---- sending: the listen steps aside and comes back --------------------- */
    setenv("WAVE_FAKE_SEND_MS", "700", 1);
    tap("SEND");
    check("sending puts the keyboard away", !kb_shown);
    check("and empties the field for the next message", strcmp(lv_textarea_get_text(field), "") == 0);
    check("the message is in the conversation at once, as being sent",
          shows("DOORS") && shows("SENDING"));
    check("SEND becomes STOP once the speaker has it", wait_for("STOP", 0, 3000));
    check("the header hint says SENDING", strcmp(hint, "SENDING") == 0);
    shot("portrait-wave-sending");
    check("then the link says SENT", wait_for("SENT", 0, 4000));
    check("and listening resumes with nothing asked of the person", wait_for("LISTENING", 0, 5000));
    check("one helper at a time: listen, send, listen",
          log_has(logpath, "send --events") && count_in(logpath, "listen --events") == 2);
    unsetenv("WAVE_FAKE_SEND_MS");

    /* ---- the microphone toggle, and a message coming in --------------------- */
    unlink(pidfile);
    {
        pid_t pid = wait_helper_pid(2000);

        tap("MIC ON");
        check("MIC ON turns the microphone off: the link says so in words",
              wait_for("NOT LISTENING", 0, 3000) && shows("MIC OFF"));
        check("the helper is gone and the hint cleared", wait_hint("", 3000) && (pid <= 0 || gone(pid)));
    }
    setenv("WAVE_FAKE_RX", "48454c4c4f", 1); /* HELLO */
    tap("MIC OFF");
    check("MIC OFF turns it on again, and a message that arrives is shown",
          wait_for("HELLO", 0, 4000) && strcmp(hint, "MIC ON") == 0);
    check("the link says RECEIVED", wait_for("RECEIVED", 0, 2000));
    setenv("WAVE_FAKE_RX", "53454520594f55204154205448452050494552", 1); /* SEE YOU AT THE PIER */
    tap("ON MY WAY");
    check("a quick message sends with one tap", wait_for("ON MY WAY", 0, 2000));
    check("and the answer is heard by the resumed listen",
          wait_for("SEE YOU AT THE PIER", 0, 6000) && log_has(logpath, "text 4f4e204d5920574159"));
    unsetenv("WAVE_FAKE_RX");
    check("with a conversation on screen everything still fits",
          body_fits() && small_targets(app_body) == 0);
    run_ms(2700);
    shot("portrait-wave-conversation");
    tap("HELLO");
    check("a tap on a bubble copies its text into the field",
          strcmp(lv_textarea_get_text(field), "HELLO") == 0);
    lv_textarea_set_text(field, "");
    pocketos_shell_keyboard_hide();
    pump(40);

    /* ---- a transmission being decoded ---------------------------------------- */
    setenv("WAVE_FAKE_SPECTRUM", "tones", 1);
    setenv("WAVE_FAKE_RECEIVING", "1", 1);
    tap("MIC ON");
    wait_for("NOT LISTENING", 0, 3000);
    tap("MIC OFF");
    check("while the decoder is inside a transmission the link says RECEIVING",
          wait_for("RECEIVING", 0, 4000) && shows("Signal found, decoding"));
    run_ms(500);
    shot("portrait-wave-receiving");
    unsetenv("WAVE_FAKE_RECEIVING");

    /* ---- SPECTRUM ------------------------------------------------------------- */
    tap("SPECTRUM");
    check("SPECTRUM shows the readouts and FREEZE", shows("LEVEL") && shows("FREEZE"));
    check("the analyser reads the microphone: a peak in Hz", wait_gone("-- Hz", 4000));
    check("and says when the strongest tone is in the Wave band", wait_for("PEAK  IN WAVE BAND", 0, 3000));
    check("SPECTRUM fits, 64 px targets", body_fits() && small_targets(app_body) == 0);
    run_ms(shots_dir ? 12000 : 400);
    shot("portrait-spectrum");
    tap("FREEZE");
    {
        char before[32];

        snprintf(before, sizeof(before), "%s", label_ending(app_body, " Hz"));
        run_ms(600);
        check("FREEZE holds the picture and says FROZEN",
              shows("FROZEN") && shows("RESUME") && strcmp(before, label_ending(app_body, " Hz")) == 0);
    }
    check("reception goes on behind a frozen picture: still one live listen",
          strcmp(hint, "MIC ON") == 0);
    tap("RESUME");
    check("RESUME lets it run again", !shows("FROZEN") && shows("FREEZE"));

    /* ---- SETUP ----------------------------------------------------------------- */
    tap("SETUP");
    check("SETUP: speed, microphone, history",
          shows("SPEED") && shows("MICROPHONE") && shows("HISTORY") && shows("Fast speed, sent once"));
    tap("ROBUST");
    check("a speed is one tap", shows("Slowest speed, sent twice"));
    {
        char p[PATH_MAX];

        snprintf(p, sizeof(p), "%s/wave/wave.conf", state_dir);
        check("and is remembered", log_has(p, "preset=robust"));
    }
    check("the history says what is kept", shows("4 messages kept on this device"));
    check("SETUP fits, 64 px targets", body_fits() && small_targets(app_body) == 0);
    shot("portrait-setup");
    setenv("WAVE_FAKE_RX", "50494e47", 1); /* PING */
    tap("MIC ON");
    wait_hint("", 3000);
    tap("MIC OFF");
    check("a message that arrives while another tab is open is counted on WAVE",
          wait_for("WAVE +1", 0, 4000));
    unsetenv("WAVE_FAKE_RX");
    tap("STANDARD");
    tap("WAVE +1");
    check("opening WAVE shows it and clears the count", shows("PING") && shows("WAVE") && !shows("WAVE +1"));

    /* ---- leaving and coming back ------------------------------------------------ */
    {
        pid_t pid = wait_helper_pid(2000);

        app_stop();
        check("leaving the app ends the listen", pid > 0 && gone(pid));
        check("and the header hint is cleared", strcmp(hint, "") == 0);
    }
    app_start();
    check("the conversation survives a restart",
          shows("DOORS") && shows("HELLO") && shows("SEE YOU AT THE PIER") && shows("PING"));
    check("and Wave is listening again", wait_for("LISTENING", 0, 3000));

    /* ---- not in front: the lock or an alarm over Wave ---------------------------- */
    {
        pid_t pid = wait_helper_pid(2000);
        int before;

        g_in_front = 0;
        run_ms(400);
        check("behind the lock or an alarm the microphone is let go", pid > 0 && gone(pid));
        before = count_in(logpath, "listen --events");
        run_ms(600);
        check("and no listen starts while Wave is not in front", count_in(logpath, "listen --events") == before);
        g_in_front = 1;
        check("in front again, Wave listens again by itself", wait_for("LISTENING", 0, 3000));
    }
    tap("SETUP");
    tap("CLEAR");
    check("CLEAR asks once more", shows("CONFIRM"));
    tap("CONFIRM");
    check("and then clears", shows("No messages kept") && disabled("CLEAR"));
    tap("WAVE");
    check("the conversation is empty again", shows_part("No messages yet."));
    app_stop();

    /* ---- failures are said in words and never loop ------------------------------ */
    setenv("WAVE_FAKE_LISTEN_FAIL", "audio_busy", 1);
    app_start();
    check("a microphone that cannot be opened is a PROBLEM, in words",
          wait_for("PROBLEM", 0, 3000) && shows("Audio is in use by another program"));
    check("the toggle went off", wait_for("MIC OFF", 0, 2000) && wait_hint("", 2000));
    {
        int before = count_in(logpath, "listen --events");

        run_ms(600);
        check("and it is not reopened in a loop", count_in(logpath, "listen --events") == before);
    }
    unsetenv("WAVE_FAKE_LISTEN_FAIL");
    tap("MIC OFF");
    check("MIC OFF tries again, and now it listens", wait_for("LISTENING", 0, 3000));
    g_volume_effective = 0;
    tap("OK");
    check("muted sound sends nothing and says why", wait_for("Sound is muted", 1, 3000));
    g_volume_effective = 100;
    app_stop();

    /* ==== landscape ========================================================= */
    landscape = 1;
    kb_show_calls = 0;
    setenv("WAVE_FAKE_RX", "48454c4c4f2046524f4d20554e49542042", 1); /* HELLO FROM UNIT B */
    app_start();
    field = find_field(app_body);
    check("landscape: opening does not bring the keyboard up", kb_show_calls == 0 && !kb_shown);
    check("landscape: tabs, KEYS and SEND are there",
          shows("WAVE") && shows("SPECTRUM") && shows("SETUP") && shows("KEYS") && shows("SEND"));
    check("landscape: it listens and hears", wait_for("HELLO FROM UNIT B", 0, 4000));
    unsetenv("WAVE_FAKE_RX");
    check("landscape: every control is at least 64 px", small_targets(app_body) == 0);
    check("landscape: the body does not scroll", body_fits());
    tap_obj(field, "message field");
    check("landscape: a tap on the field does NOT bring the touch keyboard up",
          kb_show_calls == 0 && !kb_shown && pos_input_focused() == field);
    type("typed on a keyboard");
    check("landscape: a physical keyboard types into the field",
          strcmp(lv_textarea_get_text(field), "typed on a keyboard") == 0);
    tap("KEYS");
    pump(40);
    check("landscape: KEYS brings the touch keyboard up", kb_shown && kb_show_calls == 1);
    check("landscape with the keyboard up: only the composer row is left",
          !shows("SPECTRUM") && !shows("LISTENING") && shows("SEND") && shows("HIDE"));
    check("and it fits the room above the keyboard", body_fits() && small_targets(app_body) == 0);
    tap("HIDE");
    pump(40);
    check("landscape: HIDE puts it away and gives the screen back",
          !kb_shown && shows("SPECTRUM") && shows("KEYS"));
    tap("KEYS");
    pump(40);
    tap("SEND");
    check("landscape: sending with the touch keyboard up puts it away",
          wait_for("SENT", 0, 4000) && !kb_shown && shows("SPECTRUM"));
    check("landscape: the message is in the conversation", shows("typed on a keyboard"));
    wait_for("LISTENING", 0, 5000);
    run_ms(2700);
    shot("landscape-wave");
    tap("SPECTRUM");
    check("landscape: the analyser runs", wait_gone("-- Hz", 4000));
    check("landscape: SPECTRUM fits, 64 px targets", body_fits() && small_targets(app_body) == 0);
    run_ms(shots_dir ? 8000 : 400);
    shot("landscape-spectrum");
    tap("SETUP");
    check("landscape: SETUP fits, 64 px targets",
          shows("SPEED") && body_fits() && small_targets(app_body) == 0);
    shot("landscape-setup");
    {
        pid_t pid = wait_helper_pid(2000);
        int64_t t0 = real_ms();

        app_stop();
        check("landscape: leaving ends the listen within the grace",
              pid > 0 && gone(pid) && real_ms() - t0 < 300 + 200 + 300);
    }

    check("nothing was left in the runtime directory (no stray recording)", ({
              char p[PATH_MAX];
              snprintf(p, sizeof(p), "%s/wave", run_dir);
              dir_empty(p);
          }));
    {
        char p[PATH_MAX];

        snprintf(p, sizeof(p), "%s/wave/history", state_dir);
        unlink(p);
        snprintf(p, sizeof(p), "%s/wave/wave.conf", state_dir);
        unlink(p);
        snprintf(p, sizeof(p), "%s/wave", state_dir);
        rmdir(p);
        snprintf(p, sizeof(p), "%s/wave", run_dir);
        rmdir(p);
    }
    unlink(helper);
    unlink(pidfile);
    unlink(logpath);
    rmdir(tmp);
    rmdir(state_dir);
    rmdir(run_dir);
    if (shots_dir) {
        printf("wave_app_test: %d screenshot(s) in %s\n", shots_taken, shots_dir);
    }
    printf("wave_app_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
