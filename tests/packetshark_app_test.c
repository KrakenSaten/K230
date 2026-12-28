/*
 * PacketShark in the running app, driven by a real LVGL pointer device, with
 * the real helper (tools/capture/pos-capture) behind it on the synthetic
 * source, and sysd's interface list scripted.
 *
 * Hosted the way the shell hosts it (ui/shell/shell.c app_open): the
 * reference panel with its 30 px corners, portrait and landscape, the body
 * under the 72 px header. Time is real: the helper runs on the wall clock.
 *
 * What is checked (PRODUCT_SPEC F1, S3, I2-I4 on the host; M3 acceptance):
 *   - setup with a link: READY, eth0 chosen, START enabled; without one: NO
 *     LINK, START disabled;
 *   - Wi-Fi (M10): off, not connected and connected (its network's name
 *     from netd, asked only while connected); Ethernet stays the default; a
 *     tap chooses Wi-Fi, a drop falls back and a rejoin chooses it again;
 *     Wi-Fi alone is READY and START asks the helper for wlan0;
 *   - START on a live interface this build cannot open: the reason on the
 *     setup banner, no capture, the helper gone;
 *   - START on the synthetic source: CAPTURING within the hello deadline,
 *     the header says so, counters rise; HOLD and RESUME; STOP (BY YOU);
 *     PACKETS says how many packets the helper holds; DISCARD asks first,
 *     then the setup returns and no helper is left;
 *   - FULL and NO LIMIT each ask first;
 *   - a crashing helper and a helper killed with SIGKILL: the error panel
 *     within a second, the reason with its signal, the shell usable, NEW
 *     CAPTURE back to setup; a missing helper is said on setup;
 *   - Back: closes a sheet, returns from PACKETS, asks before leaving a
 *     capture, and LEAVE goes home;
 *   - the capture bar's buttons are full targets inside the safe area in
 *     both orientations; the tabs are 72 px navigation rows;
 *   - twenty opens and closes with a capture running leave no helper, no
 *     timer and no object behind (I4);
 *   - MARK and a mark's evidence (N1.0): n1(), alone with PACKETSHARK_ONLY=n1;
 *   - the wide back slab's reach (H6): back_reach(), alone with
 *     PACKETSHARK_ONLY=back;
 *   - a turn of the display while packets are in memory: held off, the
 *     TURN sheet, KEEP CAPTURE, TURN NOW, DISCARD and leaving letting it go
 *     (turn_journey(), alone with PACKETSHARK_ONLY=turn); a helper of
 *     another protocol refused and said with both numbers (faults());
 *   - FLOWS (protocol 12): five tabs and their keys, the map, the
 *     segments, the sorts and filters, paging, a flow's sheet and its
 *     evidence, ITS FLOW, a device's and a router's flows, the summary's
 *     line, both shapes, three text sizes, every theme (flows_part(), alone
 *     with PACKETSHARK_ONLY=flows; its cost with flows_cost());
 *   - EVIDENCE OUT (protocol 13): CAPTURES with captures and exports, a
 *     file's sheet, every way to the EXPORT sheet and its scope, its words
 *     for HEADERS and FULL, the helper's own count and export (a file
 *     written, its refusals), the filter's
 *     EXPRESSION on the helper's vexpr, SAVE's format (evidence_part(),
 *     alone with PACKETSHARK_ONLY=evidence);
 *   - RECORDER (protocol 14): setup's choice, a recording that runs and how
 *     it ended, the timeline, a stretch opened, recordings in CAPTURES
 *     (recorder_part(), alone with PACKETSHARK_ONLY=recorder); it needs the
 *     helper's test build in PACKETSHARK_HOOKS.
 * PACKETSHARK_SHOTS=<dir> keeps a picture of each state (mockups 04, 05, 07).
 *
 * Needs: PACKETSHARK_HELPER, the path of tools/capture/pos-capture.
 * Built by ui/shell/CMakeLists.txt, run by tests/packetshark_shell_test.sh.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "app.h"
#include "chrome.h"
#include "pocketlog/pocketlog.h"
#include "pocketui.h"
#include "platform.h"
#include "pocketui_audit.h"
#include "pos_theme.h"
#include "psk_app.h"
#include "psk_promisc.h"
#include "ui/psk_graph.h"
#include "psk_model.h"
#include "shell_ipc.h"

#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
#include "src/libs/lodepng/lodepng.h"
#endif
/* lv_obj_get_ext_draw_size, how far an OVERFLOW_VISIBLE box lets its
 * children draw (as tests/pocketui_layout_test.c reaches lv_obj_private.h). */
#include "src/core/lv_obj_draw_private.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PANEL_W 568
#define PANEL_H 1232
/* The session record SAVE writes beside a capture: schema 6 (AIR W2: what
 * access points say and the facts about them; schema 5 brought EVIDENCE OUT:
 * the capture's format; schema 4 brought FLOW's flows object,
 * docs/apps/packetshark/FLOW.md §4), read back by R5. */
#define RECORD_SCHEMA 6
#define RECORD_SCHEMA_TEXT "6"
#define PANEL_CORNER 30
#define STATUS_H                                                                                  \
    chrome_height(chrome_resolve(app_packetshark.chrome,                                          \
                                 pocketui_display_geometry()->width >                             \
                                     pocketui_display_geometry()->height,                         \
                                 false))

extern const struct pocketos_app app_packetshark;
/* apps/packetshark/psk_app.h test seams */
extern lv_obj_t *psk_app_part(void *priv, const char *name);
extern void psk_app_cost(void *priv, int64_t *worst_poll_us, int64_t *worst_frame_us, int reset);

static int failed;
static int checks;
static char root[128];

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

/* ---- the shell's side --------------------------------------------------------------- */

static char g_hint[64];
static int g_home;

void pocketos_shell_set_status_hint(const char *text)
{
    snprintf(g_hint, sizeof(g_hint), "%s", text ? text : "");
}

void pocketos_shell_go_home(void)
{
    g_home++;
}

/* The last notice an app posted, and how many. */
static struct {
    char title[64];
    char body[160];
    int n;
    bool opens; /* a tap would open the app anew: it has no on_open of its own */
} g_notice;

void pocketos_shell_notify(const struct pocketos_notice *n)
{
    snprintf(g_notice.title, sizeof(g_notice.title), "%s", n->title ? n->title : "");
    snprintf(g_notice.body, sizeof(g_notice.body), "%s", n->body ? n->body : "");
    g_notice.opens = !n->on_open;
    g_notice.n++;
}

/* The header's hint, the mark that a companion is reading aside (it is
 * there for five seconds after any capture.* request: remote_request()
 * holds when). */
static bool hint_is(const char *want)
{
    size_t n = strlen(want);

    return strncmp(g_hint, want, n) == 0 && (g_hint[n] == '\0' || strcmp(g_hint + n, " · COMPANION") == 0);
}

/* The events the app raises (capture.state, capture.stats), kept in order as
 * the shell would pass them on; g_ev_front false stands for a unit that is
 * locked, where the shell passes nothing on and says so. */
#define EV_MAX 512
static struct {
    bool stats;
    char state[16];
    char reason[20];
    double seen;
    int keys;
    int64_t ms;
} g_ev[EV_MAX];
static int g_evn;
static int g_ev_refused;
static int g_ev_other;
static bool g_ev_front = true;

static int64_t ev_clock(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

bool pocketos_shell_app_in_front(void)
{
    return g_ev_front;
}

bool pocketos_shell_app_event(const char *event, struct cJSON *data)
{
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(data, "state");
    const cJSON *why = cJSON_GetObjectItemCaseSensitive(data, "reason");
    const cJSON *seen = cJSON_GetObjectItemCaseSensitive(data, "seen");

    if (!g_ev_front) {
        g_ev_refused++;
        cJSON_Delete(data);
        return false;
    }
    if (strcmp(event, "capture.state") != 0 && strcmp(event, "capture.stats") != 0) {
        g_ev_other++;
    } else if (g_evn < EV_MAX) {
        g_ev[g_evn].stats = strcmp(event, "capture.stats") == 0;
        snprintf(g_ev[g_evn].state, sizeof(g_ev[g_evn].state), "%s", cJSON_IsString(st) ? st->valuestring : "?");
        snprintf(g_ev[g_evn].reason, sizeof(g_ev[g_evn].reason), "%s", cJSON_IsString(why) ? why->valuestring : "?");
        g_ev[g_evn].seen = cJSON_IsNumber(seen) ? seen->valuedouble : -1;
        g_ev[g_evn].keys = cJSON_GetArraySize(data);
        g_ev[g_evn].ms = ev_clock();
        g_evn++;
    }
    cJSON_Delete(data);
    return true;
}

void pocketos_shell_keyboard_show(enum pocketos_kb_return ret, void (*on_done)(void *user), void *user)
{
    (void)ret;
    (void)on_done;
    (void)user;
}

void pocketos_shell_keyboard_hide(void)
{
}

int pocketos_shell_keyboard_visible(void)
{
    return 0;
}

/* The shell's hold on a turn of the display (app.h pocketos_shell_hold_turn),
 * as shell.c keeps it: a turn the mode or the keyboard asks for
 * (turn_request) is applied at once unless the app holds, and then waits
 * until the app lets go; one put back meanwhile (turn_put_back) is dropped.
 * g_turned counts turns applied - each the shell's restart, which would
 * close the app. tests/turn_hold_shell_test.sh holds the shell's own side. */
static bool g_turn_hold;
static bool g_turn_wanted;
static int g_turn_holds;
static int g_turned;

void pocketos_shell_hold_turn(bool hold)
{
    if (hold == g_turn_hold) {
        return;
    }
    g_turn_hold = hold;
    if (hold) {
        g_turn_holds++;
    } else if (g_turn_wanted) {
        g_turn_wanted = false;
        g_turned++;
    }
}

bool pocketos_shell_turn_waiting(void)
{
    return g_turn_hold && g_turn_wanted;
}

static void turn_request(void)
{
    if (g_turn_hold) {
        g_turn_wanted = true;
    } else {
        g_turned++;
    }
}

static void turn_put_back(void)
{
    g_turn_wanted = false;
}

void pocketos_shell_orientation(struct pocketos_orientation *out)
{
    memset(out, 0, sizeof(*out));
    out->landscape = pocketui_display_geometry()->width > pocketui_display_geometry()->height;
    out->next_landscape = pocketos_shell_turn_waiting() ? !out->landscape : out->landscape;
    out->applying = out->next_landscape != out->landscape;
}

/* The shell's mark for work behind another screen (app.h
 * pocketos_shell_set_live), as shell_live.c keeps it: the words copied, the
 * calls kept. tests/capture_background_shell_test.sh holds the real one. */
static struct pocketos_live g_live;
static bool g_live_on;
static bool g_live_refuse; /* the mark cannot be shown */
static char g_live_label[24];
static char g_live_title[64];
static int g_live_told;
static char g_live_said[256];
static bool g_dark_let;

bool pocketos_shell_set_live(const struct pocketos_live *live)
{
    if (live && g_live_refuse) {
        return false;
    }
    g_live_on = live != NULL;
    if (live) {
        g_live = *live;
        snprintf(g_live_label, sizeof(g_live_label), "%s", live->label);
        snprintf(g_live_title, sizeof(g_live_title), "%s", live->title);
    }
    return true;
}

void pocketos_shell_live_ended(const char *app_id, const char *title, const char *body)
{
    (void)app_id;
    g_live_told++;
    snprintf(g_live_said, sizeof(g_live_said), "%s | %s", title, body);
}

void pocketos_shell_let_dark(bool let)
{
    g_dark_let = let;
}

void pocketlog_write(enum pocketlog_level level, const char *fmt, ...)
{
    (void)level;
    (void)fmt;
}

/* sysd's interface list and netd's Wi-Fi, as the test says they are. */
static int g_link = 1;
static int g_wifi; /* 0 off, 1 up and not associated, 2 connected */
static int g_sysd_calls;
static int g_netd_calls;

cJSON *shell_ipc_call_timeout(const char *service, const char *method, cJSON *params, int timeout_ms,
                              char *err, size_t errlen)
{
    cJSON *st;
    cJSON *net;
    cJSON *e;

    (void)timeout_ms;
    (void)err;
    (void)errlen;
    cJSON_Delete(params);
    if (strcmp(service, "netd") == 0 && strcmp(method, "wifi.status") == 0) {
        g_netd_calls++;
        st = cJSON_CreateObject();
        cJSON_AddStringToObject(st, "interface", "wlan0");
        cJSON_AddStringToObject(st, "state", g_wifi == 2 ? "connected" : g_wifi ? "disconnected" : "off");
        if (g_wifi == 2) {
            cJSON_AddStringToObject(st, "ssid", "Example Net");
        } else {
            cJSON_AddNullToObject(st, "ssid");
        }
        return st;
    }
    g_sysd_calls++;
    if (strcmp(service, "sysd") != 0 || strcmp(method, "system.status") != 0) {
        return NULL;
    }
    st = cJSON_CreateObject();
    net = cJSON_AddArrayToObject(st, "network");
    e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "name", "eth0");
    cJSON_AddStringToObject(e, "operstate", g_link ? "up" : "down");
    if (g_link) {
        cJSON_AddTrueToObject(e, "carrier");
        cJSON_AddStringToObject(e, "ipv4", "192.0.2.44");
    } else {
        cJSON_AddFalseToObject(e, "carrier");
        cJSON_AddNullToObject(e, "ipv4");
    }
    cJSON_AddItemToArray(net, e);
    e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "name", "wlan0");
    if (g_wifi == 2) {
        cJSON_AddStringToObject(e, "operstate", "up");
        cJSON_AddTrueToObject(e, "carrier");
        cJSON_AddStringToObject(e, "ipv4", "192.0.2.45");
    } else if (g_wifi == 1) {
        cJSON_AddStringToObject(e, "operstate", "dormant");
        cJSON_AddFalseToObject(e, "carrier");
        cJSON_AddNullToObject(e, "ipv4");
    } else {
        cJSON_AddStringToObject(e, "operstate", "down");
        cJSON_AddNullToObject(e, "carrier");
        cJSON_AddNullToObject(e, "ipv4");
    }
    cJSON_AddItemToArray(net, e);
    /* The driver's second, concurrent-mode interface: always down. */
    e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "name", "wlan1");
    cJSON_AddStringToObject(e, "operstate", "down");
    cJSON_AddNullToObject(e, "carrier");
    cJSON_AddNullToObject(e, "ipv4");
    cJSON_AddItemToArray(net, e);
    e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "name", "sit0");
    cJSON_AddStringToObject(e, "operstate", "down");
    cJSON_AddItemToArray(net, e);
    return st;
}

/* ---- display and finger ------------------------------------------------------------- */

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

/* Visible means: not hidden itself or through any parent inside the body. */
static lv_obj_t *find_label_in(lv_obj_t *obj, const char *text, bool prefix)
{
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *t = lv_label_get_text(obj);

        if (prefix ? strncmp(t, text, strlen(text)) == 0 : strcmp(t, text) == 0) {
            return obj;
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *f = find_label_in(lv_obj_get_child(obj, i), text, prefix);

        if (f) {
            return f;
        }
    }
    return NULL;
}

/* The last match: a sheet's button over a bar's of the same word. */
static lv_obj_t *find_last_in(lv_obj_t *obj, const char *text)
{
    lv_obj_t *found = NULL;
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_label_class) && strcmp(lv_label_get_text(obj), text) == 0) {
        found = obj;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *f = find_last_in(lv_obj_get_child(obj, i), text);

        if (f) {
            found = f;
        }
    }
    return found;
}

static lv_obj_t *shown(const char *prefix)
{
    return app_body ? find_label_in(app_body, prefix, true) : NULL;
}

static lv_obj_t *clickable_of(lv_obj_t *label)
{
    lv_obj_t *o = label;

    while (o && o != app_body) {
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) && !lv_obj_check_type(o, &lv_label_class)) {
            return o;
        }
        o = lv_obj_get_parent(o);
    }
    return NULL;
}

static bool enabled(const char *label)
{
    lv_obj_t *l = shown(label);
    lv_obj_t *o = l ? lv_obj_get_parent(l) : NULL;

    return o && lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) && !lv_obj_has_state(o, LV_STATE_DISABLED);
}

static lv_obj_t *containing_in(lv_obj_t *obj, const char *needle)
{
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_label_class) && strstr(lv_label_get_text(obj), needle)) {
        return obj;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *f = containing_in(lv_obj_get_child(obj, i), needle);

        if (f) {
            return f;
        }
    }
    return NULL;
}

/* For a failure: every visible label. */
static void dump_in(lv_obj_t *obj)
{
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }
    if (lv_obj_check_type(obj, &lv_label_class) && lv_label_get_text(obj)[0]) {
        printf("     | %s\n", lv_label_get_text(obj));
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        dump_in(lv_obj_get_child(obj, i));
    }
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
    finger_point.x = a.x1 + lv_area_get_width(&a) / 2;
    finger_point.y = a.y1 + lv_area_get_height(&a) / 2;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(40);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(60);
}

static void tap(const char *label)
{
    lv_obj_t *l = shown(label);

    tap_obj(l ? clickable_of(l) : NULL);
}

static void tap_last(const char *label)
{
    lv_obj_t *l = app_body ? find_last_in(app_body, label) : NULL;

    tap_obj(l ? clickable_of(l) : NULL);
}

static bool wait_for(const char *prefix, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        if (shown(prefix)) {
            return true;
        }
        pump(20);
    }
    return shown(prefix) != NULL;
}

static const char *shot_orientation = "portrait";

static void shot_now(const char *name)
{
#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
    const char *dir = getenv("PACKETSHARK_SHOTS");
    char path[300];
    lv_draw_buf_t *snap;
    unsigned char *rgb;
    uint32_t y;

    if (!dir || !*dir) {
        return;
    }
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
    snprintf(path, sizeof(path), "%s/packetshark-%s-%s.png", dir, shot_orientation, name);
    if (rgb) {
        lodepng_encode24_file(path, rgb, snap->header.w, snap->header.h);
    }
    free(rgb);
    lv_draw_buf_destroy(snap);
#else
    (void)name;
#endif
}

static void shot(const char *name)
{
    if (getenv("PACKETSHARK_SHOTS") && *getenv("PACKETSHARK_SHOTS")) {
        pump(60);
    }
    shot_now(name);
}

static bool no_child(void)
{
    return waitpid(-1, NULL, WNOHANG) < 0 && errno == ECHILD;
}

static pid_t child_pid(void)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    pid_t found = -1;

    while (d && (e = readdir(d)) != NULL) {
        char path[300];
        char buf[256];
        FILE *f;
        int pid;
        int ppid;

        if (e->d_name[0] < '0' || e->d_name[0] > '9') {
            continue;
        }
        snprintf(path, sizeof(path), "/proc/%s/stat", e->d_name);
        f = fopen(path, "r");
        if (!f) {
            continue;
        }
        if (fgets(buf, sizeof(buf), f)) {
            char *rp = strrchr(buf, ')');

            if (rp && sscanf(rp + 2, "%*c %d", &ppid) == 1 && sscanf(buf, "%d", &pid) == 1 &&
                ppid == getpid()) {
                found = pid;
            }
        }
        fclose(f);
    }
    if (d) {
        closedir(d);
    }
    return found;
}

/* ---- the app, hosted ------------------------------------------------------------------ */

static void use_panel(enum pos_rotation rotation, struct pos_corners corners)
{
    struct pos_panel panel = {
        .width = PANEL_W,
        .height = PANEL_H,
        .corners = corners,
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

/* The reference panel: 30 px at every corner. */
static void use_display(enum pos_rotation rotation)
{
    use_panel(rotation, (struct pos_corners){ PANEL_CORNER, PANEL_CORNER, PANEL_CORNER, PANEL_CORNER });
}

/* Unit A's panel in landscape as the shell resolves it (shell_display.c):
 * the two native left corners, which a quarter turn puts at the top, take
 * POCKETOS_PANEL_CORNER_LANDSCAPE_TOP (platform.h). */
static void use_unit_landscape(enum pos_rotation rotation)
{
    use_panel(rotation, (struct pos_corners){ POCKETOS_PANEL_CORNER_LANDSCAPE_TOP, POCKETOS_PANEL_CORNER,
                                              POCKETOS_PANEL_CORNER, POCKETOS_PANEL_CORNER_LANDSCAPE_TOP });
}

static struct psk_app *app(void);

/* Landscape: the display is wider than it is tall. */
static bool landscape(void)
{
    return pocketui_display_geometry()->width > pocketui_display_geometry()->height;
}

/* The height a capture button must have: 64 px at the foot (DS §59.6), 72 in
 * the wide shape's top row (DS §59.18). */
static int32_t button_h(void)
{
    return landscape() ? PSK_TOP_H_WIDE : 64;
}

/* The navigation row's height: 72 px, 92 in the wide shape (DS §59.18). */
static int32_t top_h(void)
{
    return landscape() ? PSK_TOP_H_WIDE : PSK_TOP_H;
}

static void app_start(void)
{
    lv_obj_t *header;

    app_root = lv_obj_create(g_content);
    lv_obj_remove_style_all(app_root);
    lv_obj_set_size(app_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(app_root, LV_FLEX_FLOW_COLUMN);
    /* As the shell does (shell.c): an app that draws its own top row in
     * landscape gets no header there, and its body starts at the top edge. */
    if (!(app_packetshark.header == POCKETOS_HEADER_NONE_LANDSCAPE && landscape())) {
        header = lv_obj_create(app_root);
        lv_obj_remove_style_all(header);
        lv_obj_set_size(header, LV_PCT(100), POCKETUI_HEADER_H);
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
    app_priv = app_packetshark.create(app_body);
    pump(60);
}

static int64_t app_stop(void)
{
    int64_t t0 = mono_ms();

    app_packetshark.destroy(app_priv);
    t0 = mono_ms() - t0;
    /* As shell.c app_close: a hold on turns ends with the app, and a turn
     * that waited for it is applied. */
    if (pocketos_shell_turn_waiting()) {
        g_turned++;
    }
    g_turn_hold = false;
    g_turn_wanted = false;
    app_priv = NULL;
    lv_obj_delete(app_root);
    app_root = NULL;
    app_body = NULL;
    pump(20);
    return t0;
}

/* The interface START would capture on, or "" when none is chosen. */
static const char *chosen_iface(void)
{
    const struct psk_app *a = app_priv;

    return a && a->sel >= 0 && a->sel < a->nifs ? a->ifs[a->sel].name : "";
}

static void body_area(lv_area_t *a)
{
    lv_obj_update_layout(app_body);
    lv_obj_get_content_coords(app_body, a);
}

static bool target_ok(lv_obj_t *obj, int32_t min_h, const char *what)
{
    lv_area_t a;
    lv_area_t b;

    if (!obj) {
        printf("     %s: missing\n", what);
        return false;
    }
    body_area(&b);
    lv_obj_get_coords(obj, &a);
    if (lv_area_get_height(&a) < min_h || lv_area_get_width(&a) < POCKETUI_TOUCH_MIN || a.x1 < b.x1 ||
        a.x2 > b.x2 || a.y2 > b.y2) {
        printf("     %s: %d,%d-%d,%d in body %d,%d-%d,%d\n", what, (int)a.x1, (int)a.y1, (int)a.x2, (int)a.y2,
               (int)b.x1, (int)b.y1, (int)b.x2, (int)b.y2);
        return false;
    }
    if (!pos_display_rect_is_safe(pocketui_display_geometry(), a.x1, a.y1, a.x2, a.y2)) {
        printf("     %s: in a corner at %d,%d-%d,%d\n", what, (int)a.x1, (int)a.y1, (int)a.x2, (int)a.y2);
        return false;
    }
    return true;
}

/* ---- the captures folder (M8) ----------------------------------------------------------- */

static char captures_dir[300];

static int saved_files(void)
{
    DIR *d = opendir(captures_dir);
    struct dirent *e;
    int n = 0;

    while (d && (e = readdir(d)) != NULL) {
        n += e->d_name[0] != '.' || strstr(e->d_name, ".part") != NULL;
    }
    if (d) {
        closedir(d);
    }
    return n;
}

/* The session records in the folder (R1.0): capture-*.json. */
static int record_files(void)
{
    DIR *d = opendir(captures_dir);
    struct dirent *e;
    int n = 0;

    while (d && (e = readdir(d)) != NULL) {
        size_t len = strlen(e->d_name);

        n += e->d_name[0] != '.' && len > 5 && strcmp(e->d_name + len - 5, ".json") == 0;
    }
    if (d) {
        closedir(d);
    }
    return n;
}

/* The session summary is on LIVE (R1.1), and the text of one of its lines. */
static bool summary_on(void)
{
    lv_obj_t *o = psk_app_part(app_priv, "summary");

    for (; o && o != app_body; o = lv_obj_get_parent(o)) {
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
            return false;
        }
    }
    return o != NULL;
}

static bool summary_says(unsigned line, const char *needle)
{
    char name[8];
    lv_obj_t *o;

    snprintf(name, sizeof(name), "sum%u", line);
    o = psk_app_part(app_priv, name);
    return o && strstr(lv_label_get_text(o), needle) != NULL;
}

static bool saved_modes_ok(void)
{
    DIR *d = opendir(captures_dir);
    struct dirent *e;
    struct stat sb;
    bool ok = stat(captures_dir, &sb) == 0 && (sb.st_mode & 0777) == 0700;

    while (d && (e = readdir(d)) != NULL) {
        char path[600];

        if (e->d_name[0] == '.') {
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", captures_dir, e->d_name);
        ok = ok && stat(path, &sb) == 0 && (sb.st_mode & 0777) == 0600 && sb.st_size > 24;
    }
    if (d) {
        closedir(d);
    }
    return ok;
}

/* ---- journeys -------------------------------------------------------------------------- */

#define CHECK(what, cond)                                                                          \
    do {                                                                                           \
        char name_[200];                                                                           \
        snprintf(name_, sizeof(name_), "%s: %s", shot_orientation, what);                          \
        check(name_, cond);                                                                        \
    } while (0)

static void setup_screens(void)
{
    setenv("POCKETOS_CAPTURE_SOURCE", "", 1);
    g_link = 1;
    app_start();
    CHECK("setup: READY with a link, nothing captured yet",
          shown("READY") && shown("NOTHING IS CAPTURED UNTIL YOU START") && hint_is("NOT CAPTURING"));
    CHECK("eth0 is listed with its link and address", shown("eth0") && shown("LINK UP") &&
                                                          shown("ETHERNET · 192.0.2.44"));
    CHECK("Wi-Fi off: wlan0 listed, not connected, eth0 chosen",
          shown("wlan0") && shown("WI-FI · NOT CONNECTED") && strcmp(chosen_iface(), "eth0") == 0);
    CHECK("sit0 is not listed", shown("sit0") == NULL);
    CHECK("the safe defaults: HEADERS, 15 MIN, EVERYTHING, OFF",
          shown("HEADERS") && shown("15 MIN") && shown("EVERYTHING") && shown("OFF"));
    CHECK("the privacy note before START", shown("Packets stay in memory on this device") != NULL);
    CHECK("START CAPTURE is enabled", enabled("START CAPTURE"));
    {
        lv_obj_t *s = shown("START CAPTURE");
        lv_obj_t *l = shown("LIVE");

        CHECK("START is a full target inside the safe area",
              target_ok(s ? lv_obj_get_parent(s) : NULL, button_h(), "START"));
        CHECK("a tab is a 72 px navigation row", target_ok(l ? clickable_of(l) : NULL, 72, "LIVE tab"));
    }
    shot("setup");

    /* FULL and NO LIMIT ask first. */
    tap("Stored bytes");
    CHECK("FULL asks first", shown("Keep full packets?") != NULL);
    shot("sheet-full");
    tap("FULL");
    CHECK("and is FULL after yes", shown("FULL") && !shown("Keep full packets?"));
    tap("Stored bytes");
    CHECK("back to HEADERS without asking", shown("HEADERS") && !shown("Keep full packets?"));
    tap("Stop after");
    CHECK("15 MIN to 60 MIN", shown("60 MIN") != NULL);
    tap("Stop after");
    CHECK("NO LIMIT asks first", shown("Capture without a time limit?") != NULL);
    tap("CANCEL");
    CHECK("and CANCEL keeps 60 MIN", shown("60 MIN") && !shown("Capture without a time limit?"));
    tap("Capture filter");
    CHECK("the filter presets cycle", shown("IP AND ARP") != NULL);
    {
        /* Not tapped: a tap on a row that takes none falls through to the
         * page under it. Its row simply takes no tap. */
        lv_obj_t *k = shown("Promiscuous mode");

        CHECK("promiscuous mode is not offered: OFF, its row takes no tap",
              k && shown("OFF") && !lv_obj_has_flag(lv_obj_get_parent(k), LV_OBJ_FLAG_CLICKABLE));
    }

    /* A live interface this host build cannot open. */
    tap("START CAPTURE");
    wait_for("! ", 5000);
    CHECK("START on an interface that cannot be opened: the reason on setup",
          shown("! ") && shown("READY") && !shown("CAPTURING"));
    if (!shown("! ")) {
        dump_in(app_body);
    }
    pump(300);
    CHECK("and the helper is gone", no_child());
    app_stop();

    g_link = 0;
    app_start();
    CHECK("no link: NO LINK, START disabled", shown("NO LINK") && shown("CONNECT ETH0 OR JOIN WI-FI") &&
                                                  shown("ETHERNET · UP") == NULL && !enabled("START CAPTURE"));
    shot("no-link");
    g_link = 1;
    pump(2200); /* the app asks sysd every 2 s while setup shows */
    CHECK("a cable arrives: READY without reopening", shown("READY") && enabled("START CAPTURE"));
    app_stop();
}

/* M10: Wi-Fi in managed mode, chosen like Ethernet when it has a carrier. */
static void wifi_screens(void)
{
    int netd_before;

    setenv("POCKETOS_CAPTURE_SOURCE", "", 1);
    g_link = 1;
    g_wifi = 2;
    app_start();
    CHECK("Wi-Fi connected: listed with its network and address",
          shown("WI-FI · Example Net · 192.0.2.45") && shown("CONNECTED"));
    CHECK("Ethernet stays the default when both have a link", strcmp(chosen_iface(), "eth0") == 0);
    CHECK("the concurrent-mode twin is listed, down", shown("wlan1") != NULL && shown("DOWN") != NULL);
    tap("wlan1");
    CHECK("a tap on an interface that is down chooses nothing", strcmp(chosen_iface(), "eth0") == 0);
    tap("wlan0");
    CHECK("a tap chooses Wi-Fi: READY, START enabled",
          strcmp(chosen_iface(), "wlan0") == 0 && shown("READY") && enabled("START CAPTURE"));
    shot("wifi");

    g_wifi = 1;
    pump(2200);
    CHECK("Wi-Fi drops: NOT CONNECTED, the choice falls back to eth0",
          shown("WI-FI · NOT CONNECTED") && !shown("CONNECTED") && strcmp(chosen_iface(), "eth0") == 0 &&
              shown("READY"));
    netd_before = g_netd_calls;
    pump(2200);
    CHECK("netd is not asked while Wi-Fi has no carrier", g_netd_calls == netd_before);
    g_wifi = 2;
    pump(2200);
    CHECK("Wi-Fi rejoins: chosen again", strcmp(chosen_iface(), "wlan0") == 0);
    app_stop();

    g_link = 0;
    g_wifi = 1;
    app_start();
    CHECK("no cable, Wi-Fi not joined: NO LINK, START disabled",
          shown("NO LINK") && shown("CONNECT ETH0 OR JOIN WI-FI") && !enabled("START CAPTURE"));
    g_wifi = 2;
    pump(2200);
    CHECK("Wi-Fi alone: chosen, READY", strcmp(chosen_iface(), "wlan0") == 0 && shown("READY") &&
                                            enabled("START CAPTURE"));
    /* The host helper has no live backend: START reaches it with wlan0 and
     * comes back refused, as for eth0 above. */
    tap("START CAPTURE");
    wait_for("! ", 5000);
    CHECK("START on Wi-Fi asks the helper and shows its answer on setup", shown("! ") && !shown("CAPTURING"));
    pump(300);
    CHECK("and the helper is gone", no_child());
    app_stop();
    g_link = 1;
    g_wifi = 0;
}

/* ---- capture.status, as the shell would ask it (app.h ipc_request; H2) ----------------- */

static cJSON *remote_status(void)
{
    cJSON *res = NULL;
    const char *msg = NULL;

    if (!app_packetshark.ipc_request ||
        app_packetshark.ipc_request(app_priv, "capture.status", NULL, &res, &msg) != 0) {
        cJSON_Delete(res);
        return NULL;
    }
    return res;
}

static bool remote_is(const char *state, const char *reason)
{
    cJSON *o = remote_status();
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(o, "state");
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(o, "reason");
    bool ok = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "available")) && cJSON_IsString(s) &&
              cJSON_IsString(w) && strcmp(s->valuestring, state) == 0 && strcmp(w->valuestring, reason) == 0;

    if (!ok) {
        printf("     capture.status says %s / %s\n", cJSON_IsString(s) ? s->valuestring : "(none)",
               cJSON_IsString(w) ? w->valuestring : "(none)");
    }
    cJSON_Delete(o);
    return ok;
}

/* The answer's packets and bytes are the ones on the screen: SESSION's cells
 * on LIVE, or LAST SESSION's on the error panel, printed as the screen
 * prints them. Asked and compared in one pass, so no poll comes between. */
static bool remote_matches_screen(bool error_panel)
{
    struct psk_app *a = app_priv;
    cJSON *o = remote_status();
    const cJSON *seen = cJSON_GetObjectItemCaseSensitive(o, "seen");
    const cJSON *bytes = cJSON_GetObjectItemCaseSensitive(o, "bytes");
    const cJSON *kd = cJSON_GetObjectItemCaseSensitive(o, "kernel_drops");
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(o, "iface_drops");
    char b1[48];
    char b2[48];
    char b3[48];
    lv_obj_t *const *cell = error_panel ? a->last : a->cell;
    bool ok;

    if (!cJSON_IsNumber(seen) || !cJSON_IsNumber(bytes) || !cJSON_IsNumber(kd) || !cJSON_IsNumber(id)) {
        cJSON_Delete(o);
        return false;
    }
    psk_fmt_count((uint64_t)seen->valuedouble, b1, sizeof(b1));
    psk_fmt_bytes((uint64_t)bytes->valuedouble, b2, sizeof(b2));
    psk_fmt_count((uint64_t)(kd->valuedouble + id->valuedouble), b3, sizeof(b3));
    ok = seen->valuedouble > 0 && strcmp(lv_label_get_text(cell[0]), b1) == 0 &&
         strcmp(lv_label_get_text(cell[1]), b2) == 0 && strcmp(lv_label_get_text(cell[2]), b3) == 0;
    if (!ok) {
        printf("     the screen: %s, %s, %s; the answer: %s, %s, %s\n", lv_label_get_text(cell[0]),
               lv_label_get_text(cell[1]), lv_label_get_text(cell[2]), b1, b2, b3);
    }
    cJSON_Delete(o);
    return ok;
}

/* A label holding `needle` anywhere in it, within `ms`. */
static bool wait_has(const char *needle, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        if (containing_in(app_body, needle)) {
            return true;
        }
        pump(20);
    }
    return containing_in(app_body, needle) != NULL;
}

/* ---- AIR (protocol 8; ADR-016 amendment 4) -------------------------------------------- */

/* The simulator's AIR stand-in on the synthetic neighbourhood: never chosen
 * by default, the channel plan in the third row, the LISTEN sheet on every
 * START, AIR's legend, NEARBY with access points by name and stations by
 * pseudonym only, a station's packets, MARK's evidence, STOP. */
static bool wait_rows(int ms);

static void air_journey(void)
{
    struct psk_app *a;
    lv_obj_t *l;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:400:1", 1);
    app_start();
    a = app_priv;
    CHECK("AIR: the simulator offers its AIR stand-in", shown("air0") && shown("SIMULATED NEIGHBOURHOOD · AIR"));
    CHECK("AIR: never chosen by default (rule 22)", strcmp(chosen_iface(), "synth0") == 0 && shown("Capture filter"));
    CHECK("AIR: Ethernet's PRIVACY words before AIR is chosen",
          containing_in(app_body, "payload only for DNS") != NULL && containing_in(app_body, "pseudonym") == NULL);
    tap("air0");
    CHECK("AIR: chosen by a tap, the third row is the channel plan",
          strcmp(chosen_iface(), "air0") == 0 && shown("Channels") && shown("SURVEY 2.4 + 5 GHZ"));
    CHECK("AIR: PRIVACY speaks of pseudonyms and probe names, not Ethernet's payload (rules 24 to 26)",
          containing_in(app_body, "only by pseudonym") != NULL &&
              containing_in(app_body, "names devices search for") != NULL &&
              containing_in(app_body, "payload only for DNS") == NULL);
    tap("synth0");
    CHECK("AIR: PRIVACY back to Ethernet's words when Ethernet is chosen again",
          containing_in(app_body, "payload only for DNS") != NULL && containing_in(app_body, "pseudonym") == NULL);
    tap("air0");
    tap("SURVEY 2.4 + 5 GHZ");
    CHECK("AIR: the plan cycles", shown("2.4 GHZ 1 6 11") && a->air_plan == 1);
    shot("air-setup");
    tap("START CAPTURE");
    CHECK("AIR: START asks first what monitor mode sees", shown("Listen to the air around?") &&
                                                             containing_in(app_body, "not only yours") != NULL &&
                                                             no_child());
    shot("air-sheet");
    tap("CANCEL");
    pump(300);
    CHECK("AIR: CANCEL starts nothing", !shown("Listen to the air around?") && no_child());
    tap("START CAPTURE");
    tap("LISTEN");
    CHECK("AIR: LISTEN starts the capture", wait_for("CAPTURING", 3500));
    pump(1500);
    CHECK("AIR: the model is AIR on the chosen plan", a->model->air && a->model->plan.n == 3);
    CHECK("AIR: LIVE says AIR (the tall shape's line), and its line to the tab says NEARBY, not NETWORK",
          (a->wide || containing_in(app_body, "AIR0 · AIR") != NULL) && shown("NEARBY") &&
              strcmp(lv_label_get_text(a->diag_word[PSK_DIAG_KINDS]), "NEARBY") == 0);
    CHECK("AIR: its legend's words, in PROTOCOLS too (none of Ethernet's left)",
          lv_label_get_text(a->proto_word[0])[0] && strcmp(lv_label_get_text(a->proto_word[0]), "BEACON") == 0 &&
              strcmp(lv_label_get_text(a->proto_word[5]), "ENCRYPTED") == 0 && !shown("DHCP") && !shown("TCP"));
    CHECK("AIR: NEARBY's line counts the access points", wait_has("ACCESS POINTS", 2500));
    shot("air-live");
    l = shown("NEARBY");
    tap_obj(l ? clickable_of(l) : NULL);
    CHECK("AIR: the page is Nearby, on the NETWORK tab (R4)", wait_for("Nearby", 1500) && a->cur == PSK_TAB_NETWORK);
    CHECK("AIR W2: with no fact heard the findings say so, and list none",
          !lv_obj_has_flag(a->nv_finds_panel, LV_OBJ_FLAG_HIDDEN) && lv_obj_has_flag(a->nv_find[0], LV_OBJ_FLAG_HIDDEN) &&
              a->nv_total == 0 && wait_has("No access point was heard to change", 2500));
    CHECK("AIR: access points by name, channel and security", wait_has("DOORS-LAB", 3000) &&
                                                                    containing_in(app_body, "WPA2/3") != NULL);
    CHECK("AIR: stations by pseudonym", wait_has("STA-", 2000));
    CHECK("AIR: no real station address on the page (rule 24)",
          containing_in(app_body, "00:1b:5e") == NULL && containing_in(app_body, "9a:1b:5e") == NULL &&
              containing_in(app_body, "HOME-NETWORK") == NULL);
    CHECK("AIR: the channels' lines", containing_in(app_body, "CH 1 · 2412 MHZ") != NULL &&
                                          containing_in(app_body, "LISTENED") == NULL /* no tuner here */);
    shot("air-nearby");
    {
        /* Two facts (ADR-016 amendment 17), put where the helper's answer
         * goes: the stand-in's neighbourhood is an ordinary one. */
        struct psk_model *m = (struct psk_model *)a->model;
        uint32_t seq = m->c.last_seq;

        m->airl.facts = m->airl.nfact = 2;
        memset(m->airl.fact, 0, sizeof(m->airl.fact));
        m->airl.fact[0].kind = 1;
        m->airl.fact[0].from = 1;
        m->airl.fact[0].to = 4;
        m->airl.fact[0].seq = seq;
        m->airl.fact[0].count = 1;
        snprintf(m->airl.fact[0].bssid, sizeof(m->airl.fact[0].bssid), "%s", m->airl.bss[0].bssid);
        m->airl.fact[1] = m->airl.fact[0];
        m->airl.fact[1].kind = 2;
        m->airl.fact[1].from = 1;
        m->airl.fact[1].to = 6;
        psk_net_paint(a);
        CHECK("AIR W2: facts are listed, as notes, with what else they can be",
              a->nv_total == 2 && containing_in(app_body, "SAME NAME, OTHER SECURITY") != NULL &&
                  containing_in(app_body, "CH 1 TO CH 6") != NULL && containing_in(app_body, "GUEST NETWORK") != NULL &&
                  containing_in(a->nv_finds_panel, "! CHECK") == NULL);
        shot("air-facts");
        tap_obj(a->nv_find[0]);
        pump(600);
        CHECK("AIR W2: a fact opens the frame that showed it", psk_inspect_visible(a));
        CHECK("AIR W2: Back returns to Nearby", app_packetshark.back(app_priv) == 1 && psk_net_shown(a));
    }
    l = containing_in(app_body, "STA-");
    tap_obj(l ? clickable_of(l) : NULL);
    pump(600);
    CHECK("AIR: a station's row lists its packets", a->cur == PSK_TAB_PACKETS && wait_rows(2000));
    shot("air-packets");
    CHECK("AIR R4: Back returns to Nearby, where it was, and the list's filter as it was",
          app_packetshark.back(app_priv) == 1 && psk_net_shown(a) && a->host[0] == '\0');
    CHECK("AIR: Back again to LIVE", app_packetshark.back(app_priv) == 1 && a->cur == PSK_TAB_LIVE);
    tap("MARK");
    pump(2500);
    CHECK("AIR: MARK is offered and taken", a->model->nmarks >= 1);
    if (!shown("STOP")) {
        printf("note: AIR before STOP: hint '%s', network %d, ev_view %d, tab %d\n", g_hint, (int)psk_net_shown(a),
               (int)a->ev_view, (int)a->cur);
    }
    tap("STOP");
    {
        int64_t end = mono_ms() + 2500;

        while (mono_ms() < end && !hint_is("STOPPED · AIR0")) {
            pump(20);
        }
    }
    CHECK("AIR: STOP: stopped by you", hint_is("STOPPED · AIR0") && a->model->reason == PPC_REASON_USER);
    /* The summary is on LIVE's own face; the capture stopped on another. */
    tap_obj(psk_app_part(app_priv, "tab0"));
    pump(300);
    CHECK("AIR R1.1: the summary: networks and devices by pseudonym, no finding drawn, a mark",
          summary_on() && summary_says(PSK_SUM_SEEN, "NETWORKS") && summary_says(PSK_SUM_SEEN, "BY PSEUDONYM") &&
              summary_says(PSK_SUM_FINDINGS, "ABOUT ACCESS POINTS") && summary_says(PSK_SUM_MARKS, "MARK") &&
              summary_says(PSK_SUM_LIMITS, "DEVICES BY PSEUDONYM"));
    shot("air-r1-summary");
    tap("SAVE");
    CHECK("AIR: SAVE says network names are replaced, devices by pseudonym (rule 26, HEADERS export)",
          shown("Save this capture?") && containing_in(app_body, "Network names are replaced") != NULL &&
              containing_in(app_body, "only by pseudonym") != NULL);
    tap("CANCEL");
    pump(200);
    tap("DISCARD");
    tap_last("DISCARD");
    pump(400);
    CHECK("AIR: DISCARD leaves no helper", no_child());
    app_stop();
}

static void capture_journey(void)
{
    lv_obj_t *l;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    app_start();
    CHECK("the simulator's stand-in is ready", shown("synth0") && shown("SIMULATED TRAFFIC · NO NETWORK") &&
                                                   hint_is("SIMULATED"));
    CHECK("capture.status on setup: idle", remote_is("idle", "none") && no_child());
    tap("START CAPTURE");
    CHECK("START: capturing within the hello deadline", wait_for("CAPTURING", 3500));
    CHECK("the header says so", hint_is("CAPTURING · SYNTH0"));
    pump(1500);
    l = containing_in(app_body, " PKT · ");
    CHECK("counters rise: the readout names the newest second's packets", l && !shown("WAITING FOR PACKETS"));
    CHECK("HOLD and STOP are full targets", target_ok(clickable_of(shown("HOLD")), button_h(), "HOLD") &&
                                                target_ok(clickable_of(shown("STOP")), button_h(), "STOP"));
    shot("capturing");
    CHECK("capture.status while capturing: its state, and the screen's own packets, bytes and drops",
          remote_is("capturing", "none") && remote_matches_screen(false));
    pump(120);
    CHECK("and the screen says a companion is reading: in the header, or in the wide shape's own top row",
          strstr(g_hint, " · COMPANION") != NULL &&
              (!((struct psk_app *)app_priv)->wide ||
               strncmp(lv_label_get_text(((struct psk_app *)app_priv)->status_text), "COMPANION · ", 13) == 0));
    tap("HOLD");
    CHECK("HOLD", wait_for("HOLD: ", 2000) && hint_is("HOLD · SYNTH0") && shown("RESUME"));
    pump(600);
    CHECK("capture.status on HOLD: its state, and the screen's figures", remote_is("hold", "none") &&
                                                                              remote_matches_screen(false));
    shot("hold");
    tap("RESUME");
    CHECK("RESUME", wait_for("CAPTURING", 2000) && shown("HOLD") && !shown("RESUME"));
    tap("PACKETS");
    pump(200);
    pump(400);
    CHECK("PACKETS lists the packets the helper holds", containing_in(app_body, " PACKETS") != NULL &&
                                                            containing_in(app_body, "FOLLOWING THE NEWEST") != NULL);
    shot("packets");
    CHECK("Back from PACKETS returns to LIVE", app_packetshark.back(app_priv) == 1 && app()->cur == PSK_TAB_LIVE);
    CHECK("R1.1: no session summary while capturing", !summary_on());
    tap("STOP");
    /* (The wide shape's line begins with the mark that a companion is
     * reading while the checks above are fresh, so it is looked for whole.
     * PORT's tab took 72 px of the wide top row: beside that mark the line
     * keeps why the capture ended, and where only when there is room, as
     * its rule has it - psk_live.c's paint_status.) */
    if (landscape()) {
        const struct psk_app *ap = app_priv;
        int64_t end = mono_ms() + 2000;
        const char *st = "";

        while (mono_ms() < end) {
            st = lv_label_get_text(ap->status_text);
            if (ap->model->state == PPC_STATE_STOPPED && strstr(st, "BY YOU")) {
                break;
            }
            pump(20);
        }
        CHECK("STOP: stopped by you (wide: why it ended on the state's line)",
              /* with a companion's mark there may be room for no more: the
               * summary under it then says why (checked below) */
              (strstr(st, "BY YOU") || strstr(st, "COMPANION")) && !strstr(st, "...") &&
                  hint_is("STOPPED · SYNTH0"));
    } else {
        CHECK("STOP: stopped by you", wait_has("SYNTH0 · BY YOU", 2000) && hint_is("STOPPED · SYNTH0"));
    }
    CHECK("SAVE is offered on a stopped capture", shown("SAVE") && enabled("SAVE") && enabled("DISCARD"));
    /* R1.1: STOP is answered with what the capture amounts to, first on
     * LIVE, SAVE still in the capture bar. */
    pump(300);
    CHECK("R1.1: STOP shows the session summary: how long, and why it stopped",
          summary_on() && shown("SESSION SUMMARY") && summary_says(PSK_SUM_DURATION, "STOPPED BY YOU"));
    CHECK("R1.1: its coverage, what was seen, the findings, the marks and the limits",
          summary_says(PSK_SUM_COVERAGE, " PACKETS") && summary_says(PSK_SUM_SEEN, " DEVICE") &&
              summary_says(PSK_SUM_FINDINGS, "IN PACKETS") && summary_says(PSK_SUM_MARKS, "NONE") &&
              summary_says(PSK_SUM_LIMITS, "REPLAYED OR SIMULATED") && summary_says(PSK_SUM_LIMITS, "HEADERS ONLY"));
    {
        /* the captions are one column: every line's text starts at the same x
         * (at Large two captions outgrew a fixed column on Unit B) */
        int32_t x0 = -1;
        bool same = true;
        unsigned i;

        lv_obj_update_layout(app_body);
        for (i = 0; i < PSK_SUM_LINES; i++) {
            char name[8];
            lv_area_t ar;

            snprintf(name, sizeof(name), "sum%u", i);
            lv_obj_get_coords(psk_app_part(app_priv, name), &ar);
            if (x0 < 0) {
                x0 = ar.x1;
            }
            same &= ar.x1 == x0;
        }
        CHECK("R1.1: the summary's lines start in one column", same && x0 > 0);
    }
    CHECK("R1.1: and what SAVE writes: the capture and its record",
          summary_says(PSK_SUM_RECORD, "ON SAVE: THE CAPTURE (PCAPNG) AND THIS SUMMARY (JSON)"));
    shot("r1-summary");
    pump(300);
    CHECK("capture.status when stopped: by the user, and the screen's figures",
          remote_is("stopped", "user") && remote_matches_screen(false));
    {
        struct psk_app *a = app_priv;
        uint32_t req = a->model->want_req;
        uint32_t view = a->view_id;
        enum psk_tab tab = a->cur;
        int i;

        for (i = 0; i < 50; i++) {
            cJSON_Delete(remote_status());
        }
        CHECK("asking fifty times asks for no rows and moves nothing on the screen (the lint holds the rest)",
              a->model->want_req == req && a->view_id == view && a->cur == tab && shown("STOPPED"));
    }
    shot("stopped");
    tap("DISCARD");
    CHECK("DISCARD asks first, and says nothing was saved",
          shown("Discard this capture?") && containing_in(app_body, "Nothing has been saved.") != NULL);
    tap("STAY");
    CHECK("STAY keeps it", shown("STOPPED") && !shown("Discard this capture?"));

    /* SAVE (M8): asks first, says where the file goes and who can read it,
     * writes one file, and the capture is then a saved one. */
    CHECK("nothing is in the captures folder before SAVE", saved_files() == 0);
    tap("SAVE");
    CHECK("SAVE asks first: the folder, and that /root is readable over SSH (ADR-016 rule 16)",
          shown("Save this capture?") && containing_in(app_body, "Captures on this device") != NULL &&
              containing_in(app_body, "read over SSH") != NULL);
    CHECK("R1.0: the sheet says a summary goes beside it as .json, and what it never holds",
          containing_in(app_body, "beside it as .json") != NULL && containing_in(app_body, "no names and no payload") != NULL);
    shot("m8-sheet-save");
    tap("CANCEL");
    pump(300);
    CHECK("CANCEL writes nothing", !shown("Save this capture?") && saved_files() == 0 && enabled("SAVE"));
    tap("SAVE");
    tap_last("SAVE");
    CHECK("SAVE: saved, with the packets, the size and the file's name",
          wait_for("SAVED · ", 5000) && containing_in(app_body, "capture-") != NULL);
    CHECK("the capture and its record in the captures folder, 0600 in a 0700 folder",
          saved_files() == 2 && record_files() == 1 && saved_modes_ok());
    CHECK("the capture is still there, SAVE is done, and nothing else changed",
          shown("SAVED") && !enabled("SAVED") && enabled("DISCARD") && shown("STOPPED") &&
              containing_in(app_body, "This capture is saved.") != NULL);
    pump(200);
    CHECK("R1.1: the summary names the record SAVE wrote", summary_on() && summary_says(PSK_SUM_RECORD, "capture-") &&
                                                              summary_says(PSK_SUM_RECORD, ".json"));
    shot("m8-saved");
    tap("DISCARD");
    CHECK("DISCARD now says the file stays", containing_in(app_body, "The file you saved stays in Captures.") != NULL);
    tap_last("DISCARD");
    CHECK("DISCARD: setup again", wait_for("START CAPTURE", 1000) && shown("READY"));
    pump(400);
    CHECK("and the helper has gone", no_child());
    CHECK("capture.status after DISCARD: idle again", remote_is("idle", "none"));

    /* The saved captures (ADR-016 rule 10), CAPTURES since EVIDENCE OUT:
     * listed with when and what, deleted only after a confirmation. */
    CHECK("setup counts the saved capture", shown("CAPTURES") && containing_in(psk_app_part(app_priv, "saves"), "1 · "));
    tap_obj(psk_app_part(app_priv, "saves"));
    CHECK("CAPTURES lists the file: when, and what it is with its size and its record",
          psk_cap_shown(app_priv) && containing_in(psk_app_part(app_priv, "save0"), "TODAY") != NULL &&
              containing_in(psk_app_part(app_priv, "save0"), "CAPTURE \xc2\xb7 PCAPNG \xc2\xb7 ") != NULL &&
              containing_in(psk_app_part(app_priv, "save0"), "WITH ITS RECORD") != NULL);
    shot("m8-saved-list");
    tap_obj(psk_app_part(app_priv, "save0"));
    CHECK("a row opens its sheet: the file's name, OPEN, EXPORT… and DELETE",
          psk_ssheet_shown(app_priv) && containing_in(psk_app_part(app_priv, "ssname"), "capture-") != NULL &&
              containing_in(psk_app_part(app_priv, "ssopen"), "OPEN") && containing_in(psk_app_part(app_priv, "ssdelete"), "DELETE"));
    tap_obj(psk_app_part(app_priv, "ssdelete"));
    CHECK("a tap asks before deleting", shown("Delete this capture?") && containing_in(app_body, "cannot be undone"));
    CHECK("R1.0: and that its session record goes with it", containing_in(app_body, "with its session record") != NULL);
    tap("KEEP");
    CHECK("KEEP deletes nothing", saved_files() == 2 && !shown("Delete this capture?"));
    tap_obj(psk_app_part(app_priv, "ssdelete"));
    tap_last("DELETE");
    pump(200);
    CHECK("DELETE removes the file, its record and the row",
          saved_files() == 0 && record_files() == 0 && containing_in(app_body, "No capture has been saved") &&
              !psk_ssheet_shown(app_priv));
    CHECK("Back closes CAPTURES", app_packetshark.back(app_priv) == 1 && !psk_cap_shown(app_priv));
    CHECK("and setup says NONE", containing_in(psk_app_part(app_priv, "saves"), "NONE") != NULL);

    /* Back while capturing asks; LEAVE goes home. */
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    CHECK("Back during a capture asks first", app_packetshark.back(app_priv) == 1 && shown("Leave PacketShark?"));
    shot("sheet-leave");
    CHECK("Back again closes the sheet", app_packetshark.back(app_priv) == 1 && !shown("Leave PacketShark?"));
    app_packetshark.back(app_priv);
    g_home = 0;
    tap("LEAVE");
    CHECK("LEAVE goes home", g_home == 1);
    {
        int64_t took = app_stop();

        CHECK("closing a capturing app takes at most 500 ms", took <= 500);
    }
    CHECK("and leaves no helper", no_child());
}

/* ---- a turn of the display while packets are in memory ------------------------------------ *
 *
 * The shell's restart would close the app, so a capture whose packets are in
 * memory holds a turn off (app.h pocketos_shell_hold_turn): setup does not,
 * a capture does from its start to DISCARD, NEW CAPTURE or TURN NOW. A turn
 * that waits is said once a hold, on the TURN sheet; KEEP CAPTURE and Back
 * keep the capture as it was; TURN NOW discards it as DISCARD does, which
 * lets the turn go. Run alone with PACKETSHARK_ONLY=turn (and in journey). */
static void clear_saved(void);
static void r_clear(void);

/* KEEP RUNNING WHEN I LEAVE (ADR-016 amendment 11), app side: off for every
 * START; a capture it is chosen for changes hands when the app is left, goes
 * on, is marked and stopped from the mark, and comes back whole; every other
 * capture ends as before. Alone with PACKETSHARK_ONLY=stay. */
static lv_obj_t *in_view(lv_obj_t *obj);

static void live_says(char *b, size_t n)
{
    b[0] = '\0';
    if (g_live_on && g_live.describe) {
        g_live.describe(b, n);
    }
}

static bool stay_start(const char *source)
{
    struct psk_app *a;

    setenv("POCKETOS_CAPTURE_SOURCE", source, 1);
    app_start();
    a = app_priv;
    pump(200);
    if (!a->stay) {
        tap_obj(in_view(a->opt_row[PSK_OPT_STAY]));
    }
    tap("START CAPTURE");
    return wait_for("CAPTURING", 3500) && a->stay;
}

/* MIRROR (ADR-016 amendment 12): offered by a test kit's build alone; its
 * sheet at every START; named on every page and on the mark; what it leaves
 * of the interface; the words that a mirror's traffic changes. */
static char mir_dir[96];

static void mir_flags(const char *iface, unsigned flags)
{
    char path[200];
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s", mir_dir, iface);
    mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/%s/flags", mir_dir, iface);
    f = fopen(path, "w");
    if (f) {
        fprintf(f, "0x%x\n", flags);
        fclose(f);
    }
}

/* setup with MIRROR chosen; its sheet is up */
static struct psk_app *mir_ask(void)
{
    struct psk_app *a;

    app_start();
    a = app_priv;
    pump(200);
    tap_obj(in_view(a->opt_row[PSK_OPT_PORT]));
    pump(60);
    tap(shown("START RECORDING") ? "START RECORDING" : "START CAPTURE");
    pump(60);
    return a;
}

/* LIVE TO WIRESHARK (ADR-016 amendment 13), app side: the request's sheet in
 * both shapes and what it refuses. The command, the pipe and the tap end to
 * end are tests/capture_live_shell_test.sh's. */
static int live_ask(const char *json, char *said, size_t n)
{
    cJSON *p = cJSON_Parse(json);
    cJSON *r = NULL;
    const char *msg = "";
    int rc = app_packetshark.ipc_request(app_priv, "capture.request_live", p, &r, &msg);

    snprintf(said, n, "%s", rc ? msg : "");
    cJSON_Delete(r);
    cJSON_Delete(p);
    return rc;
}

/* SERVER NAMES (ADR-016 amendment 16), app side: off for every START, said
 * before it, sent with it, and gone after it. Alone with
 * PACKETSHARK_ONLY=names. */
static void names_journey(void)
{
    struct psk_app *a;
    struct psk_flow_sheet s;
    static struct psk_flow_one one;
    char limits[2048];

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    app_start();
    a = app_priv;
    pump(200);
    CHECK("names: off when PacketShark opens, and PRIVACY does not speak of them",
          !a->names && strcmp(lv_label_get_text(a->opt_val[PSK_OPT_NAMES]), "OFF") == 0 &&
              containing_in(app_body, "which servers devices ask for") == NULL);
    CHECK("names: its row is a finger's", target_ok(in_view(a->opt_row[PSK_OPT_NAMES]), POCKETUI_TOUCH_MIN, "Server names"));
    tap_obj(in_view(a->opt_row[PSK_OPT_NAMES]));
    pump(60);
    CHECK("names: on, and before START it says what they can show and that no file gets them (rules 105, 108)",
          a->names && strcmp(lv_label_get_text(a->opt_val[PSK_OPT_NAMES]), "ON") == 0 &&
              containing_in(app_body, "That can show what a person does") != NULL &&
              containing_in(app_body, "PacketShark writes them to no file") != NULL);
    shot("names-setup");
    a->keep = PPC_KEEP_FULL;
    psk_paint_options(a);
    CHECK("names: under FULL it says that a saved file holds the packets they were in",
          containing_in(app_body, "holds the packets they were in") != NULL &&
              containing_in(app_body, "PacketShark writes them to no file") == NULL);
    a->keep = PPC_KEEP_HEADERS;
    a->rec.on = true;
    psk_paint_options(a);
    psk_option(a, PSK_OPT_NAMES);
    CHECK("names: not with a recording, and it says so",
          strcmp(lv_label_get_text(a->opt_val[PSK_OPT_NAMES]), "OFF") == 0 && strstr(a->notice, "NO SERVER NAMES IN A RECORDING") != NULL);
    a->rec.on = false;
    a->notice[0] = '\0';
    psk_paint_options(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
    pump(60);
    tap("START CAPTURE");
    CHECK("names: START, capturing, with them", wait_for("CAPTURING", 3500) && a->run_names);
    pump(400);
    memset(&one, 0, sizeof(one));
    one.d.row.id = 1;
    one.d.row.l4 = 6;
    one.d.row.service = PPC_SVC_OTHER_TCP;
    snprintf(one.d.row.a, sizeof(one.d.row.a), "192.0.2.7");
    snprintf(one.d.row.b, sizeof(one.d.row.b), "192.0.2.44");
    memset(one.d.asked, 'w', 253);
    one.d.asked[63] = one.d.asked[127] = one.d.asked[191] = '.';
    psk_flow_sheet(a->model, a->cfilter, &one, &s);
    CHECK("names: the longest is whole on its flow's sheet", strlen(s.name) == 253 && s.name_tag == PSK_TAG_SEEN);
    a->model->have_flow = true;
    a->model->ft.asked = 12;
    a->model->ft.not_asked = 3;
    CHECK("names: FLOWS says how many were read and how many were not",
          strstr(psk_flow_limits(a->model, a->cfilter, limits, sizeof(limits)), "SERVER NAMES: 12 read from TLS connections, 3 without one") != NULL);
    tap("STOP");
    pump(400);
    psk_do(a, PSK_ACT_DISCARD);
    pump(200);
    if (a->sheet_kind == PSK_SHEET_DISCARD) {
        psk_sheet_answer(a, true);
    }
    pump(600);
    CHECK("names: off again after it", !a->names && !a->run_names && strcmp(lv_label_get_text(a->opt_val[PSK_OPT_NAMES]), "OFF") == 0);
    app_stop();
}

static void live_journey(void)
{
    static const char tok[] = "\"request\":\"0123456789abcdef0123456789abcdef\",\"iface\":\"synth0\"";
    static const char conn[] = "\"client_addr\":\"2001:db8:1234:5678:9abc:def0:1234:5678\",\"client_port\":51000,"
                               "\"server_addr\":\"2001:db8::44\",\"server_port\":22";
    struct psk_app *a;
    char j[600];
    char said[160];

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    app_start();
    a = app_priv;
    pump(200);
    snprintf(j, sizeof(j), "{%s,\"limit_s\":3600,\"full\":true,%s}", tok, conn);
    CHECK("live: asked: a sheet, and nothing else", live_ask(j, said, sizeof(said)) == 0 && a->sheet_kind == PSK_SHEET_LIVE &&
                                                        no_child() && a->keep == PPC_KEEP_HEADERS);
    pump(100);
    CHECK("live: it says who, what, how long, FULL's passwords and that every packet goes there",
          containing_in(app_body, "2001:db8:1234:5678:9abc:def0:1234:5678") && containing_in(app_body, "synth0, for 60 minutes") &&
              containing_in(app_body, "passwords among it") && containing_in(app_body, "Every packet is sent to that computer"));
    CHECK("live: the sheet is whole on the screen",
          lv_obj_get_height(lv_obj_get_child(a->sheet, 0)) + PSK_TAB_H + 14 <= lv_obj_get_height(a->sheet));
    shot("live-ask");
    CHECK("live: a second request meanwhile is refused", live_ask(j, said, sizeof(said)) != 0);
    tap_obj(a->sheet_go);
    CHECK("live: not in the sheet's first moment", a->sheet_kind == PSK_SHEET_LIVE && no_child());
    CHECK("live: Back refuses", app_packetshark.back(app_priv) == 1 && a->sheet_kind == PSK_SHEET_NONE &&
                                    a->lv.state == PSK_LV_REFUSED && no_child());
    snprintf(j, sizeof(j), "{%s,\"limit_s\":900}", tok);
    CHECK("live: without a connection it says that somebody is signed in",
          live_ask(j, said, sizeof(said)) == 0 && containing_in(app_body, "Somebody signed in on this device") != NULL);
    pump(1700);
    tap_obj(a->sheet_go);
    pump(1500);
    CHECK("live: START with nobody at the pipe: no capture, and why on setup",
          no_child() && containing_in(app_body, "THE COMPUTER THAT ASKED IS GONE") && a->lv.state == PSK_LV_FAILED &&
              a->limit_idx == 1 && a->keep == PPC_KEEP_HEADERS);
    snprintf(j, sizeof(j), "{%s,\"limit_s\":0}", tok);
    CHECK("live: no limit cannot be asked for", live_ask(j, said, sizeof(said)) != 0 && strstr(said, "time limit"));
    snprintf(j, sizeof(j), "{%s,\"limit_s\":900,\"client_addr\":\"1.2.3.4\\n5\",\"client_port\":1,\"server_addr\":\"::1\","
                           "\"server_port\":22}", tok);
    CHECK("live: an address with anything else in it is not shown", live_ask(j, said, sizeof(said)) == 0 && !a->lv.client[0]);
    psk_sheet_answer(a, false);
    CHECK("live: no name, no request", live_ask("{\"iface\":\"synth0\",\"limit_s\":900}", said, sizeof(said)) != 0 &&
                                           live_ask("{}", said, sizeof(said)) != 0);
    app_stop();
}

static bool wait_mirror(void)
{
    int64_t end = psk_now() + 3500;

    while (psk_now() < end) {
        struct psk_app *a = app_priv;

        if (a->model->state == PPC_STATE_CAPTURING && a->model->mirror) {
            pump(60);
            return shown("MIRROR") != NULL;
        }
        pump(50);
    }
    return false;
}

static void mirror_journey(void)
{
    struct psk_app *a;
    struct psk_model *m;
    char iface[PPC_IFACE_MAX];
    char t[200];
    char cmd[160];
    const char *word;
    int told;

    if (!getenv("PACKETSHARK_HOOKS")) {
        CHECK("MIRROR needs the helper's test build: make tests/pos-capture-testhooks, and PACKETSHARK_HOOKS", false);
        return;
    }
    snprintf(mir_dir, sizeof(mir_dir), "/tmp/psk-mirror-XXXXXX");
    if (!mkdtemp(mir_dir)) {
        CHECK("a folder for the interfaces", false);
        return;
    }
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1:mirror", 1);
    app_start();
    a = app_priv;
    pump(200);
    snprintf(iface, sizeof(iface), "%s", chosen_iface());
    CHECK("mirror: a shipped build does not offer it",
          !psk_mirror_offered && shown("Promiscuous mode") && !shown("Port mode") &&
              !lv_obj_has_flag(a->opt_row[PSK_OPT_PORT], LV_OBJ_FLAG_CLICKABLE));
    app_stop();

    psk_mirror_offered = true;
    psk_promisc_root(mir_dir);
    mir_flags(iface, 0x1003);
    setenv("POCKETOS_CAPTURE_HELPER", getenv("PACKETSHARK_HOOKS"), 1);
    app_start();
    a = app_priv;
    pump(200);
    CHECK("mirror: a test kit's build says that it is one, and opens with PORT VIEW",
          hint_is("MIRROR TEST BUILD") && shown("Port mode") && shown("PORT VIEW") && !a->mirror);
    CHECK("mirror: its row is a finger's", target_ok(in_view(a->opt_row[PSK_OPT_PORT]), POCKETUI_TOUCH_MIN, "Port mode"));
    tap_obj(in_view(a->opt_row[PSK_OPT_PORT]));
    pump(60);
    CHECK("mirror: chosen", a->mirror && strcmp(lv_label_get_text(a->opt_val[PSK_OPT_PORT]), "MIRROR") == 0);
    shot("mirror-setup");
    tap("START CAPTURE");
    pump(60);
    CHECK("mirror: START asks: switch, cable, whose traffic, what is kept and for how long",
          a->sheet_kind == PSK_SHEET_MIRROR && no_child() && containing_in(app_body, "One source port") &&
              containing_in(app_body, "destination port") && containing_in(app_body, "other people's traffic") &&
              containing_in(app_body, "Kept: headers, for 15 minutes"));
    CHECK("mirror: the sheet is whole on the screen",
          lv_obj_get_height(lv_obj_get_child(a->sheet, 0)) + PSK_TAB_H + 14 <= lv_obj_get_height(a->sheet));
    shot("mirror-sheet");
    tap("CANCEL");
    CHECK("mirror: CANCEL starts nothing", no_child() && !a->starting && shown("START CAPTURE"));
    a->keep = PPC_KEEP_FULL;
    tap("START CAPTURE");
    pump(60);
    CHECK("mirror: FULL is said on the same sheet", containing_in(app_body, "FULL packets, passwords in clear text") != NULL);
    tap("CANCEL");
    a->keep = PPC_KEEP_HEADERS;
    tap("START CAPTURE");
    pump(60);
    tap("START MIRROR");
    CHECK("mirror: capturing", wait_mirror());
    m = a->model;
    pump(1200);
    mir_flags(iface, 0x1103);
    CHECK("mirror: the helper was asked for one, and says it is", m->mirror && a->run_mirror);
    CHECK("mirror: the top row names it, on every page", strstr(g_hint, "MIRROR ") != NULL && strcmp(lv_label_get_text(a->chip), "MIRROR") == 0);
    CHECK("mirror: traffic between others is in the flows", m->have_flow && m->ft.others > 0);
    shot("mirror-live");

    /* the words, on figures set here */
    {
        struct psk_model *k = malloc(sizeof(*k));
        struct psk_diag_line l[PSK_DIAG_LINES];
        struct psk_port_hero h;
        unsigned n;
        unsigned i;
        bool seen = false;
        bool twice = false;
        bool late = false;

        if (k) {
            memcpy(k, m, sizeof(*k));
            k->ft.others = 0;
            k->c.elapsed_ms = 5000;
            CHECK("mirror: nothing between others yet: said, not judged",
                  strcmp(psk_flow_live(k, t, sizeof(t)), "NO TRAFFIC BETWEEN OTHERS YET") == 0);
            k->c.elapsed_ms = 20000;
            CHECK("mirror: after 15 s it asks about the port", strstr(psk_flow_live(k, t, sizeof(t)), "IS THIS THE MIRROR'S PORT?") != NULL);
            CHECK("mirror: FLOWS says that it is as the switch copied it",
                  strstr(psk_flow_visibility(k, t, sizeof(t)), "AS THE SWITCH COPIED IT") != NULL);
            k->d.copies = 480;
            k->d.tcp_ack_unseen = 3;
            k->c.sig[4] = 2;
            n = psk_diag_lines(k, PSK_DIAG_TCP, l, PSK_DIAG_LINES);
            for (i = 0; i < n; i++) {
                seen |= strcmp(l[i].text, "ACKNOWLEDGED BUT NOT SEEN: 3") == 0;
                twice |= strcmp(l[i].text, "480 COPIES NOT JUDGED") == 0;
                late |= strstr(l[i].text, "ANSWER NOT SEEN ON THE MIRROR") != NULL && l[i].sev == PSK_SEV_NOTE;
            }
            CHECK("mirror: the TCP sheet counts copies and what was acknowledged but not seen", seen && twice);
            CHECK("mirror: a SYN without its answer is not called unanswered (rule 49)", late);
            k->have_port = true;
            k->pid.nbrs = 1;
            k->pid.src = 1;
            snprintf(k->pid.name, sizeof(k->pid.name), "sw1");
            snprintf(k->pid.port, sizeof(k->pid.port), "Gi1/0/1");
            if (psk_port_state(k, PPC_CFILTER_ALL) == PSK_PS_HEARD) {
                psk_port_hero(k, PPC_CFILTER_ALL, &h);
                psk_port_live(k, PPC_CFILTER_ALL, t, sizeof(t), &word);
                CHECK("mirror: PORT's identity is not certain (rule 50)",
                      strstr(h.note, "SEEN ON THE MIRROR") && strstr(t, "IDENTITY NOT CERTAIN"));
            } else {
                printf("note: mirror: PORT had not heard a switch in this state\n");
                CHECK("mirror: PORT's identity could be looked at", false);
            }
            free(k);
        }
    }
    told = g_notice.n;
    tap("STOP");
    CHECK("mirror: stopped", wait_has("BY YOU", 2500));
    mir_flags(iface, 0x1003);
    pump(2000);
    CHECK("mirror: promiscuous mode lifted: nothing to say", g_notice.n == told && !psk_promisc_said()[0]);
    app_stop();

    /* behind another screen */
    a = mir_ask();
    tap("CANCEL");
    psk_stay_toggle(a);
    tap("START CAPTURE");
    pump(60);
    tap("START MIRROR");
    CHECK("mirror: again, to go on when left", wait_mirror());
    pump(500);
    app_stop();
    live_says(t, sizeof(t));
    CHECK("mirror: the mark reads MIRROR, and its sheet says whose traffic it is",
          g_live_on && strcmp(g_live_label, "MIRROR") == 0 && strstr(t, "Other people's traffic"));
    mir_flags(iface, 0x1103); /* as if the kernel had not lifted it */
    g_live.stop();
    pump(2600);
    CHECK("mirror: still promiscuous after the end: said, with what clears it",
          g_notice.n == told + 1 && strstr(g_notice.body, "Restart the device") && strstr(psk_promisc_said(), "STILL IN PROMISCUOUS MODE"));
    g_live.discard();
    pump(100);
    app_start();
    a = app_priv;
    pump(300);
    CHECK("mirror: setup says it too, and MIRROR was not remembered",
          containing_in(app_body, "STILL IN PROMISCUOUS MODE") != NULL && !a->mirror && !a->run_mirror);
    shot("mirror-still");
    app_stop();

    /* it was so before: not blamed on the capture */
    told = g_notice.n;
    a = mir_ask();
    tap("START MIRROR");
    CHECK("mirror: a third", wait_mirror());
    pump(300);
    tap("STOP");
    pump(2600);
    CHECK("mirror: promiscuous before START already: said as that, no notice",
          g_notice.n == told && strstr(psk_promisc_said(), "AS IT WAS BEFORE") != NULL);
    app_stop();
    mir_flags(iface, 0x1003);

    /* RECORDER */
    r_clear();
    app_start();
    a = app_priv;
    pump(200);
    a->rec.on = true;
    psk_paint_options(a);
    tap_obj(in_view(a->opt_row[PSK_OPT_PORT]));
    pump(60);
    tap(shown("START RECORDING") ? "START RECORDING" : "START CAPTURE");
    pump(60);
    tap("START MIRROR");
    CHECK("mirror: a recording of it runs", wait_for("MIRROR REC", 4000) && a->model->mirror && a->run_rec);
    app_stop();
    r_clear();

    /* a cable's alone */
    app_start();
    a = app_priv;
    pump(200);
    a->mirror = true;
    a->ifs[a->sel].wifi = true;
    psk_paint_options(a);
    CHECK("mirror: not offered of Wi-Fi", !psk_mirror_can(a) && shown("Promiscuous mode") && !shown("MIRROR"));
    app_stop();

    /* the shipped helper refuses, whatever the app asks */
    setenv("POCKETOS_CAPTURE_HELPER", getenv("PACKETSHARK_HELPER"), 1);
    a = mir_ask();
    tap("START MIRROR");
    pump(1500);
    CHECK("mirror: the shipped helper refuses, and setup says why", shown("START CAPTURE") && containing_in(app_body, "OFFERS NO MIRROR CAPTURE") && no_child());
    app_stop();
    CHECK("mirror: nothing of it is left in Captures", saved_files() == 0);
    psk_mirror_offered = false;
    psk_promisc_root(NULL);
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", mir_dir);
    if (system(cmd) != 0) {
        printf("note: could not remove %s\n", mir_dir);
    }
}

static void stay_journey(void)
{
    struct psk_app *a;
    char b[256];
    uint64_t seen;
    pid_t helper;
    int told;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    g_live_on = g_live_refuse = false;
    g_live_told = 0;
    app_start();
    a = app_priv;
    pump(200);
    CHECK("stay: off when PacketShark opens, and PRIVACY says that leaving discards",
          !a->stay && strcmp(lv_label_get_text(a->opt_val[PSK_OPT_STAY]), "OFF") == 0 &&
              containing_in(app_body, "discarded when you leave") != NULL);
    CHECK("stay: its row is a finger's", target_ok(in_view(a->opt_row[PSK_OPT_STAY]), POCKETUI_TOUCH_MIN, "Keep running"));
    tap_obj(in_view(a->opt_row[PSK_OPT_STAY]));
    pump(60);
    CHECK("stay: on, and before START it says that other apps' traffic is in it (rule 74)",
          a->stay && strcmp(lv_label_get_text(a->opt_val[PSK_OPT_STAY]), "ON") == 0 &&
              containing_in(app_body, "what you do in them is in it") != NULL &&
              containing_in(app_body, "discarded when you leave") == NULL);
    a->keep = PPC_KEEP_FULL;
    psk_paint_options(a);
    CHECK("stay: under FULL it names passwords", containing_in(app_body, "passwords among it") != NULL);
    a->keep = PPC_KEEP_HEADERS;
    psk_paint_options(a);
    shot("stay-setup");
    tap("START CAPTURE");
    CHECK("stay: START, capturing", wait_for("CAPTURING", 3500));
    pump(600);
    CHECK("stay: LIVE says what leaving does, has the choice, and the timer may put the screen out",
          !lv_obj_has_flag(a->stay_row, LV_OBJ_FLAG_HIDDEN) && strcmp(lv_label_get_text(a->stay_val), "ON") == 0 && g_dark_let);
    shot("stay-live");
    helper = child_pid();
    seen = a->model->c.seen;
    psk_select_tab(a, PSK_TAB_PACKETS);
    pump(200);
    app_stop();
    CHECK("stay: left: the same helper runs on, and the shell has its mark",
          child_pid() == helper && helper > 0 && g_live_on && !g_live.ended && strcmp(g_live_label, "CAPTURE") == 0);
    pump(1500);
    live_says(b, sizeof(b));
    CHECK("stay: the sheet's words: so far, how many, and what ends it",
          strstr(b, "so far") && strstr(b, "packets") && strstr(b, "by itself after"));
    {
        cJSON *o = cJSON_CreateObject();

        app_packetshark.ipc_away("capture.status", o);
        CHECK("stay: capture.status says that it runs behind another screen",
              cJSON_IsTrue(cJSON_GetObjectItem(o, "background")) &&
                  strcmp(cJSON_GetObjectItem(o, "state")->valuestring, "capturing") == 0);
        cJSON_Delete(o);
    }
    app_start();
    a = app_priv;
    pump(300);
    CHECK("stay: opened again: the same helper and capture, its packets risen, on the tab that was left, the mark gone",
          child_pid() == helper && a->model->c.seen > seen && a->cur == PSK_TAB_PACKETS && !g_live_on && a->stay &&
              g_turn_hold);
    CHECK("stay: and its list is there", wait_rows(1500));
    psk_select_tab(a, PSK_TAB_LIVE);
    pump(100);
    CHECK("stay: Back leaves without a question: nothing is lost by it",
          app_packetshark.back(app_priv) == 0 && a->sheet_kind == PSK_SHEET_NONE);

    /* STOP from the mark */
    app_stop();
    told = g_live_told;
    g_live.stop();
    pump(900);
    live_says(b, sizeof(b));
    CHECK("stay: STOP from the mark: stopped, its packets waiting, marked as that, and not told what one just did",
          g_live_on && g_live.ended && strcmp(g_live_label, "CAPTURE STOPPED") == 0 && strstr(b, "you stopped it") &&
              strstr(b, "until you save or discard") && g_live_told == told && child_pid() == helper);
    app_start();
    a = app_priv;
    CHECK("stay: opened: STOPPED BY YOU, SAVE there", wait_has("BY YOU", 2000) && shown("SAVE") && child_pid() == helper);
    app_stop();
    CHECK("stay: a stopped, unsaved capture waits when it is left again", g_live_on && g_live.ended);
    g_live.discard();
    pump(100);
    CHECK("stay: DISCARD from the sheet: no helper, no mark", no_child() && !g_live_on);
    app_start();
    a = app_priv;
    pump(200);
    CHECK("stay: setup again, the choice off (rule 72)", shown("START CAPTURE") && !a->stay);
    app_stop();

    /* the helper dies behind another screen */
    CHECK("stay: a second capture", stay_start("synth:300:1"));
    pump(300);
    app_stop();
    told = g_live_told;
    kill(child_pid(), SIGKILL);
    pump(700);
    CHECK("stay: its helper killed: said at once, and marked as ended", g_live_told == told + 1 && g_live_on && g_live.ended &&
                                                                              strstr(g_live_said, "helper stopped"));
    app_start();
    a = app_priv;
    pump(300);
    CHECK("stay: opened: the error panel, as when it happens in front", a->failed_view && no_child() && !g_live_on);
    app_stop();

    /* rule 76, and the shell going */
    CHECK("stay: a third capture", stay_start("synth:300:1"));
    g_live_refuse = true;
    app_stop();
    CHECK("stay: no mark, no capture (rule 76)", no_child() && !g_live_on);
    g_live_refuse = false;
    CHECK("stay: a fourth", stay_start("synth:300:1"));
    app_stop();
    CHECK("stay: (it runs on)", g_live_on && child_pid() > 0);
    app_packetshark.shutdown();
    CHECK("stay: the shell exits or turns: ended, no helper left (rule 80)", no_child() && !g_live_on);

    /* turned off while it runs; TURN NOW */
    CHECK("stay: a fifth", stay_start("synth:300:1"));
    a = app_priv;
    pump(200);
    psk_stay_toggle(a);
    pump(100);
    CHECK("stay: off again while it runs, the screen kept on again", !a->stay && !g_dark_let);
    CHECK("stay: Back asks as before, and says how to keep it",
          app_packetshark.back(app_priv) == 1 && a->sheet_kind == PSK_SHEET_LEAVE &&
              containing_in(app_body, "Keep running when I leave, on LIVE") != NULL);
    app_stop();
    CHECK("stay: and leaving ends it", no_child() && !g_live_on);

    /* a recording: it ends by itself, is said, and its helper goes */
    clear_saved();
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    app_start();
    a = app_priv;
    pump(200);
    a->rec.on = true;
    psk_stay_toggle(a);
    CHECK("stay: with a recording too it is said before START that other apps are in it (rule 74)",
          containing_in(app_body, "what you do in them is in it") != NULL);
    tap(shown("START RECORDING") ? "START RECORDING" : "START CAPTURE");
    CHECK("stay: a recording runs", wait_for("RECORDING", 4000) || psk_model_recording(a->model));
    pump(1200);
    app_stop();
    CHECK("stay: left: marked RECORDING, without DISCARD", g_live_on && strcmp(g_live_label, "RECORDING") == 0 && !g_live.discard);
    told = g_live_told;
    g_live.stop();
    pump(2500);
    CHECK("stay: stopped from the mark: said to be in Captures, its helper and writer gone, the mark too",
          g_live_told == told + 1 && strstr(g_live_said, "in Captures") && no_child() && !g_live_on);
    clear_saved();
    r_clear(); /* a recording is a folder: clear_saved() takes files alone */
    CHECK("stay: nothing of it is left in Captures", saved_files() == 0);
}

static void turn_journey(void)
{
    struct psk_app *a;
    uint64_t seen;
    pid_t helper;
    int turned;
    const char *other = landscape() ? "to portrait" : "to landscape";

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    g_turn_hold = false;
    g_turn_wanted = false;
    g_turn_holds = 0;
    g_turned = 0;
    app_start();
    a = app_priv;
    pump(200);
    CHECK("turn: setup holds no turn, and one asked for is applied as before",
          !g_turn_hold && (turn_request(), g_turned == 1) && a->sheet_kind == PSK_SHEET_NONE);
    tap("START CAPTURE");
    CHECK("turn: START, capturing", wait_for("CAPTURING", 3500));
    pump(200);
    CHECK("turn: a capture with packets in memory holds turns off, once", g_turn_hold && g_turn_holds == 1);
    pump(800);
    seen = a->model->c.seen;
    helper = child_pid();
    turn_request();
    pump(150);
    CHECK("turn: a turn asked for now waits, and the sheet says so at once",
          g_turned == 1 && pocketos_shell_turn_waiting() && a->sheet_kind == PSK_SHEET_TURN &&
              shown("Turn the screen after this capture?"));
    CHECK("turn: which way, that the packets go, that nothing was saved, and what ends the wait",
          containing_in(app_body, other) != NULL && containing_in(app_body, "removes its ") != NULL &&
              containing_in(app_body, "Nothing has been saved.") != NULL &&
              containing_in(app_body, "DISCARD, NEW CAPTURE or leaving PacketShark") != NULL);
    CHECK("turn: KEEP CAPTURE and TURN NOW are full targets",
          target_ok(clickable_of(shown("KEEP CAPTURE")), POCKETUI_TOUCH_MIN, "KEEP CAPTURE") &&
              target_ok(clickable_of(shown("TURN NOW")), POCKETUI_TOUCH_MIN, "TURN NOW"));
    shot("turn-sheet");
    tap("KEEP CAPTURE");
    pump(1200);
    CHECK("turn: KEEP CAPTURE keeps the capture as it was: capturing, its helper, its packets rising",
          a->sheet_kind == PSK_SHEET_NONE && shown("CAPTURING") && child_pid() == helper && helper > 0 &&
              a->model->c.seen > seen && g_turned == 1);
    CHECK("turn: the turn still waits, and the sheet is not shown again",
          pocketos_shell_turn_waiting() && a->sheet_kind == PSK_SHEET_NONE);
    turn_put_back();
    pump(150);
    turn_request();
    pump(300);
    CHECK("turn: a turn put back and asked again still waits, and asks nothing more this capture",
          g_turned == 1 && pocketos_shell_turn_waiting() && a->sheet_kind == PSK_SHEET_NONE);
    tap("STOP");
    CHECK("turn: STOP: stopped, its packets still in memory, the turn still held",
          wait_has("BY YOU", 2000) && g_turn_hold && g_turned == 1);
    tap("DISCARD");
    tap_last("DISCARD");
    CHECK("turn: DISCARD lets the turn go, and the shell applies it", wait_for("START CAPTURE", 1000) &&
                                                                          (pump(150), !g_turn_hold) && g_turned == 2);
    pump(400);
    CHECK("turn: and the helper has gone", no_child());

    /* TURN NOW: the turn is let go with the capture in hand, and the shell's
     * restart closes the app the ordinary way, as LEAVE does. */
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(400);
    turn_request();
    pump(150);
    CHECK("turn: a new capture holds again, and is told again", g_turn_hold && g_turn_holds == 2 &&
                                                                  a->sheet_kind == PSK_SHEET_TURN);
    CHECK("turn: Back closes the sheet and keeps the capture",
          app_packetshark.back(app_priv) == 1 && a->sheet_kind == PSK_SHEET_NONE && shown("CAPTURING"));
    a->turn_told = false; /* as if this were a new hold: the sheet again */
    pump(150);
    CHECK("turn: (the sheet again)", a->sheet_kind == PSK_SHEET_TURN);
    turn_put_back();
    pump(150);
    CHECK("turn: a turn put back while the sheet shows takes the sheet down", a->sheet_kind == PSK_SHEET_NONE &&
                                                                               shown("CAPTURING") && g_turned == 2);
    a->turn_told = false;
    turn_request();
    pump(150);
    tap("TURN NOW");
    pump(100);
    CHECK("turn: TURN NOW lets the turn go at once, which the shell applies (its restart closes the app)",
          !g_turn_hold && g_turned == 3 && a->sheet_kind == PSK_SHEET_NONE);
    pump(PSK_TURN_NOW_MS + 300);
    CHECK("turn: should that restart not come, the capture is still there and held again",
          g_turn_hold && g_turn_holds == 3 && shown("CAPTURING") && child_pid() > 0);
    app_stop();
    CHECK("turn: the restart closes the app the ordinary way: no helper is left", no_child());
    app_start();
    a = app_priv;
    CHECK("turn: and PacketShark comes back on setup", shown("START CAPTURE") && !g_turn_hold);

    /* A saved capture: the sheet says the file stays, and it does. */
    clear_saved();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(600);
    tap("STOP");
    wait_has("BY YOU", 2000);
    tap("SAVE");
    tap_last("SAVE");
    wait_for("SAVED · ", 5000);
    turned = g_turned;
    turn_request();
    pump(150);
    CHECK("turn: on a saved capture the sheet says the file stays",
          a->sheet_kind == PSK_SHEET_TURN && containing_in(app_body, "The file you saved stays in Captures.") != NULL);
    tap("TURN NOW");
    pump(100);
    CHECK("turn: TURN NOW: the turn is applied", g_turned == turned + 1 && !g_turn_hold);
    app_stop();
    CHECK("turn: and when the restart has closed the app, the saved file stays", saved_files() == 2 && no_child());
    app_start();
    a = app_priv;
    clear_saved();

    /* Leaving: the shell ends a hold as the app closes (shell.c app_close). */
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(300);
    turned = g_turned;
    CHECK("turn: a turn asked for before leaving waits for the app", (turn_request(), g_turned == turned) &&
                                                                     g_turn_hold);
    app_stop();
    CHECK("turn: closing the app ends the hold, the turn is applied, and no helper is left",
          !g_turn_hold && g_turned == turned + 1 && no_child());
}

/* ---- capture.hold, capture.stop and the events (H3) ------------------------------------ */

/* One request to the app, as the shell would pass it. Returns the error
 * code (0: none) and leaves the result's state and "changing" in the two
 * outputs. */
static int remote_call(const char *method, const char *params_json, char *state, size_t statelen, int *changing)
{
    cJSON *params = params_json ? cJSON_Parse(params_json) : NULL;
    cJSON *res = NULL;
    const char *msg = NULL;
    int rc = app_packetshark.ipc_request(app_priv, method, params, &res, &msg);
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(res, "state");
    const cJSON *ch = cJSON_GetObjectItemCaseSensitive(res, "changing");

    if (state && statelen) {
        snprintf(state, statelen, "%s", cJSON_IsString(st) ? st->valuestring : rc ? (msg ? msg : "") : "");
    }
    if (changing) {
        *changing = cJSON_IsBool(ch) ? cJSON_IsTrue(ch) : -1;
    }
    cJSON_Delete(params);
    cJSON_Delete(res);
    return rc;
}

/* The capture.state events since `from`, as "idle,capturing,hold". */
static const char *states_since(int from, char *buf, size_t n)
{
    int i;
    size_t at = 0;

    buf[0] = '\0';
    for (i = from; i < g_evn; i++) {
        if (!g_ev[i].stats) {
            at += (size_t)snprintf(buf + at, at < n ? n - at : 0, "%s%s", at ? "," : "", g_ev[i].state);
            if (strcmp(g_ev[i].reason, "none") != 0) {
                at += (size_t)snprintf(buf + at, at < n ? n - at : 0, "/%s", g_ev[i].reason);
            }
        }
    }
    return buf;
}

/* Every capture.stats carries the state of the capture.state before it, and
 * no second holds more events than the emitter's bound. */
static bool events_sound(void)
{
    const char *last = NULL;
    int i;
    int j;

    for (i = 0; i < g_evn; i++) {
        int in_second = 0;

        if (!g_ev[i].stats) {
            last = g_ev[i].state;
            if (g_ev[i].keys != 5 || g_ev[i].seen != -1) {
                printf("     a capture.state event with %d keys\n", g_ev[i].keys);
                return false;
            }
        } else if (!last || strcmp(last, g_ev[i].state) != 0) {
            printf("     capture.stats in state %s after capture.state %s\n", g_ev[i].state, last ? last : "(none)");
            return false;
        }
        /* Of its own kind, in the second that starts with it: four by the
         * emitter's gap, and one more for a clock read a moment apart. */
        for (j = i; j < g_evn && g_ev[j].ms - g_ev[i].ms < 1000; j++) {
            in_second += g_ev[j].stats == g_ev[i].stats;
        }
        if (in_second > 1000 / PSK_REMOTE_STATE_GAP_MS + 1) {
            printf("     %d %s events within a second\n", in_second, g_ev[i].stats ? "stats" : "state");
            return false;
        }
    }
    return true;
}

static int stats_between(int from, int to)
{
    int i;
    int n = 0;

    for (i = from; i < to && i < g_evn; i++) {
        n += g_ev[i].stats;
    }
    return n;
}

static void remote_control(void)
{
    struct psk_app *a;
    char st[64];
    char seq[256];
    int ch;
    int at;
    int n0;
    int64_t t0;
    cJSON *o;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    g_evn = 0;
    g_ev_other = 0;
    g_ev_refused = 0;
    g_ev_front = true;
    app_start();
    a = app_priv;
    pump(200);
    CHECK("opening the app says once that it is on setup",
          g_evn == 1 && !g_ev[0].stats && strcmp(g_ev[0].state, "idle") == 0);
    CHECK("capture.hold on setup: nothing is capturing",
          remote_call("capture.hold", "{\"on\": true}", st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "nothing is capturing") == 0);
    CHECK("capture.stop on setup: nothing is capturing, and no helper is started",
          remote_call("capture.stop", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY && no_child());

    /* The setup rows after START (the capture is what START asked for). */
    psk_option(a, 1);
    CHECK("before START a tap on Stop after moves it (15 to 60 minutes)", psk_limit_min[a->limit_idx] == 60);
    psk_option(a, 0);
    CHECK("before START a tap on Keep asks before FULL", shown("Keep full packets?") && a->keep == PPC_KEEP_HEADERS);
    psk_sheet_answer(a, true);
    CHECK("and FULL is chosen when the sheet is answered", a->keep == PPC_KEEP_FULL && a->sheet_kind == PSK_SHEET_NONE);
    psk_do(a, PSK_ACT_START);
    CHECK("START is on its way", a->starting);
    CHECK("capture.hold while starting: nothing is capturing",
          remote_call("capture.hold", "{\"on\": true}", st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY);
    {
        int limit = a->limit_idx;
        enum ppc_cfilter cf = a->cfilter;
        char shown_keep[32];
        char shown_limit[32];
        char shown_filter[48];

        snprintf(shown_keep, sizeof(shown_keep), "%s", lv_label_get_text(a->opt_val[0]));
        snprintf(shown_limit, sizeof(shown_limit), "%s", lv_label_get_text(a->opt_val[1]));
        snprintf(shown_filter, sizeof(shown_filter), "%s", lv_label_get_text(a->opt_val[2]));
        /* FULL back to HEADERS is one tap with no sheet: the tap that used
         * to show HEADERS over a capture that stores everything. */
        psk_option(a, 0);
        CHECK("after START a tap on Keep changes neither the choice nor the row",
              a->keep == PPC_KEEP_FULL && strcmp(lv_label_get_text(a->opt_val[0]), shown_keep) == 0);
        psk_option(a, 1);
        CHECK("nor one on Stop after", a->limit_idx == limit && strcmp(lv_label_get_text(a->opt_val[1]), shown_limit) == 0 &&
                                           a->sheet_kind == PSK_SHEET_NONE);
        psk_option(a, 2);
        CHECK("nor one on Filter", a->cfilter == cf && strcmp(lv_label_get_text(a->opt_val[2]), shown_filter) == 0);
        a->keep = PPC_KEEP_HEADERS;
        a->sheet_kind = PSK_SHEET_FULL; /* a sheet that was up when START was tapped, answered late */
        psk_sheet_answer(a, true);
        CHECK("nor a FULL sheet answered late", a->keep == PPC_KEEP_HEADERS);
        a->keep = PPC_KEEP_FULL;
    }
    CHECK("capturing", wait_for("CAPTURING", 3500));
    {
        /* Figures are raised while somebody reads (capture.status), and only then. */
        int k;

        for (k = 0; k < 3; k++) {
            cJSON_Delete(remote_status());
            pump(780);
        }
    }
    o = remote_status();
    CHECK("the capture is the one START asked for, and is said so: FULL, 60 minutes",
          cJSON_GetObjectItem(o, "limit_s")->valuedouble == 3600 &&
              strcmp(cJSON_GetObjectItem(o, "keep")->valuestring, "full") == 0);
    cJSON_Delete(o);

    /* A sheet over the capture bar: no finger reaches HOLD or STOP there,
     * and no request does. */
    if (landscape()) {
        psk_key(app(), 'f'); /* wide: FILTER is PACKETS' own (DS §59.18), its key is not */
    } else {
        tap("FILTER");
    }
    pump(200);
    CHECK("the filter sheet is up over the bar", psk_fsheet_shown(a));
    CHECK("capture.hold and capture.stop under a sheet are refused, and the capture runs on",
          remote_call("capture.hold", "{\"on\": true}", st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "a sheet is open on the unit") == 0 &&
              remote_call("capture.stop", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "a sheet is open on the unit") == 0 && remote_is("capturing", "none"));
    CHECK("Back closes the sheet", app_packetshark.back(app_priv) == 1 && !psk_fsheet_shown(a));
    app_packetshark.back(app_priv);
    CHECK("Back over a capture asks before leaving", shown("Leave PacketShark?") != NULL);
    CHECK("capture.stop under the LEAVE sheet is refused too",
          remote_call("capture.stop", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "a sheet is open on the unit") == 0);
    CHECK("Back again closes it, and the capture is as it was",
          app_packetshark.back(app_priv) == 1 && !shown("Leave PacketShark?") && remote_is("capturing", "none"));
    pump(300);
    CHECK("while capturing the figures are raised about once a second", stats_between(0, g_evn) >= 2 &&
                                                                         stats_between(0, g_evn) <= 5);

    /* HOLD, RESUME and STOP by request are the buttons'. */
    CHECK("capture.hold without on, or with one that is not true or false, is refused and holds nothing",
          remote_call("capture.hold", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_INVALID_PARAMS &&
              remote_call("capture.hold", "{\"on\": \"yes\"}", st, sizeof(st), &ch) == POCKETIPC_ERR_INVALID_PARAMS &&
              remote_call("capture.hold", "{\"on\": 1}", st, sizeof(st), &ch) == POCKETIPC_ERR_INVALID_PARAMS &&
              remote_call("capture.hold", "[true]", st, sizeof(st), &ch) == POCKETIPC_ERR_INVALID_PARAMS &&
              shown("HOLD") && !shown("RESUME"));
    CHECK("capture.hold on: taken, and the answer is the state it was asked in",
          remote_call("capture.hold", "{\"on\": true}", st, sizeof(st), &ch) == 0 && strcmp(st, "capturing") == 0 &&
              ch == 1);
    CHECK("the screen is the one a tap on HOLD gives",
          wait_for("HOLD: ", 2000) && hint_is("HOLD · SYNTH0") && shown("RESUME") && remote_is("hold", "none"));
    CHECK("capture.hold on again: already held, nothing to do",
          remote_call("capture.hold", "{\"on\": true}", st, sizeof(st), &ch) == 0 && strcmp(st, "hold") == 0 && ch == 0);
    pump(600);
    CHECK("capture.hold off: taken", remote_call("capture.hold", "{\"on\": false}", st, sizeof(st), &ch) == 0 &&
                                         strcmp(st, "hold") == 0 && ch == 1);
    CHECK("the screen is the one a tap on RESUME gives", wait_for("CAPTURING", 2000) && shown("HOLD") && !shown("RESUME"));
    CHECK("capture.hold off again: already capturing, nothing to do",
          remote_call("capture.hold", "{\"on\": false}", st, sizeof(st), &ch) == 0 && strcmp(st, "capturing") == 0 &&
              ch == 0);
    pump(400);
    CHECK("a method that is not served is unknown and does nothing",
          remote_call("capture.discard", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_UNKNOWN_METHOD &&
              remote_call("capture.save", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_UNKNOWN_METHOD &&
              /* a person's capture is never replaced from a phone (amendment 15) */
              remote_call("capture.start", "{\"iface\": \"synth0\", \"limit_s\": 300}", st, sizeof(st), &ch) ==
                  POCKETIPC_ERR_POLICY &&
              remote_is("capturing", "none") && !shown("Discard this capture?"));
    CHECK("capture.stop: taken", remote_call("capture.stop", NULL, st, sizeof(st), &ch) == 0 &&
                                     strcmp(st, "capturing") == 0 && ch == 1);
    CHECK("the screen is the one a tap on STOP gives",
          wait_for("SYNTH0 · BY YOU", 2000) && hint_is("STOPPED · SYNTH0") && shown("SAVE") &&
              enabled("SAVE") && enabled("DISCARD") && remote_is("stopped", "user"));
    CHECK("the stopped capture keeps its packets and its helper", !no_child() && psk_capture_present(a));
    CHECK("capture.stop and capture.hold on a stopped capture: nothing is capturing",
          remote_call("capture.stop", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              remote_call("capture.hold", "{\"on\": true}", st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              remote_call("capture.hold", "{\"on\": false}", st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              shown("STOPPED"));
    pump(700);
    at = g_evn;
    CHECK("the states were raised in the order they happened, each once",
          strcmp(states_since(0, seq, sizeof(seq)), "idle,capturing,hold,capturing,stopped/user") == 0);
    if (strcmp(seq, "idle,capturing,hold,capturing,stopped/user") != 0) {
        printf("     %s\n", seq);
    }
    CHECK("the last event is the stopped capture's figures, with its totals",
          g_evn > 0 && g_ev[g_evn - 1].stats && strcmp(g_ev[g_evn - 1].state, "stopped") == 0 &&
              g_ev[g_evn - 1].seen > 0);
    CHECK("figures never came before their state, a state event holds no figure, and no second was crowded",
          events_sound());
    pump(2500);
    CHECK("a stopped capture raises nothing more", g_evn == at);
    CHECK("the app raised no other event", g_ev_other == 0);

    /* A unit that is locked: the shell passes nothing on. The change is not
     * lost and not repeated. */
    g_ev_front = false;
    tap("DISCARD");
    tap_last("DISCARD");
    CHECK("DISCARD, tapped while nobody can be told", wait_for("START CAPTURE", 1500));
    pump(1300);
    CHECK("nothing was passed on, and nothing was even made to be dropped", g_evn == at && g_ev_refused == 0);
    g_ev_front = true;
    pump(600);
    CHECK("in front again: setup is said once", g_evn == at + 1 && !g_ev[at].stats && strcmp(g_ev[at].state, "idle") == 0);
    pump(1200);
    CHECK("and not again", g_evn == at + 1);

    /* Leaving with a capture: said once, then nothing of the app remains. */
    n0 = g_evn;
    tap("START CAPTURE");
    CHECK("a second capture", wait_for("CAPTURING", 3500));
    pump(500);
    t0 = app_stop();
    CHECK("leaving ends it within 500 ms and leaves no helper", t0 <= 500 && no_child());
    CHECK("leaving a capture is said: ended, left, and it is the last word",
          g_evn > n0 && !g_ev[g_evn - 1].stats && strcmp(g_ev[g_evn - 1].state, "ended") == 0 &&
              strcmp(g_ev[g_evn - 1].reason, "left") == 0);
    at = g_evn;
    pump(1500);
    CHECK("a closed app raises nothing", g_evn == at);

    /* Leaving from setup says nothing: there was no capture to end. */
    app_start();
    pump(200);
    at = g_evn;
    app_stop();
    CHECK("leaving setup says nothing", g_evn == at);
    CHECK("the event log did not overflow", g_evn < EV_MAX);
}

/* ---- capture.request_start: a sheet that asks, and the reader's mark (H4) ----------------- */

static int ask(const char *params, char *msg, size_t n)
{
    return remote_call("capture.request_start", params, msg, n, NULL);
}

static bool sheet_is_request(void)
{
    const struct psk_app *a = app_priv;

    return a->sheet_kind == PSK_SHEET_REQUEST && !lv_obj_has_flag(a->sheet, LV_OBJ_FLAG_HIDDEN);
}

/* The last event is the request's outcome, raised once, and setup is plain
 * setup again afterwards. */
static bool outcome_was(int before, const char *reason)
{
    cJSON *o;
    bool plain;

    if (g_evn != before + 1 || g_ev[g_evn - 1].stats || strcmp(g_ev[g_evn - 1].state, "idle") != 0 ||
        strcmp(g_ev[g_evn - 1].reason, reason) != 0) {
        printf("     %d events since, the last %s/%s\n", g_evn - before, g_evn ? g_ev[g_evn - 1].state : "",
               g_evn ? g_ev[g_evn - 1].reason : "");
        return false;
    }
    o = remote_status();
    plain = strcmp(cJSON_GetObjectItem(o, "reason")->valuestring, "none") == 0;
    cJSON_Delete(o);
    return plain;
}

static void remote_request(void)
{
    struct psk_app *a;
    char st[96];
    int ch;
    int at;
    cJSON *o;
    const char *good = "{\"iface\": \"synth0\", \"limit_s\": 300, \"client\": \"Flip8\"}";

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    g_evn = 0;
    g_ev_other = 0;
    g_ev_front = true;
    app_start();
    a = app_priv;
    pump(200);
    CHECK("nobody has asked anything: the header carries no mark", strcmp(g_hint, "SIMULATED") == 0 && !a->reading);

    /* What cannot be asked. */
    CHECK("a request without its interface or its limit, or with a client that is not text, is refused as malformed",
          ask(NULL, st, sizeof(st)) == POCKETIPC_ERR_INVALID_PARAMS &&
              ask("{\"iface\": \"synth0\"}", st, sizeof(st)) == POCKETIPC_ERR_INVALID_PARAMS &&
              ask("{\"limit_s\": 300}", st, sizeof(st)) == POCKETIPC_ERR_INVALID_PARAMS &&
              ask("{\"iface\": \"synth0\", \"limit_s\": \"300\"}", st, sizeof(st)) == POCKETIPC_ERR_INVALID_PARAMS &&
              ask("{\"iface\": 0, \"limit_s\": 300}", st, sizeof(st)) == POCKETIPC_ERR_INVALID_PARAMS &&
              ask("{\"iface\": \"synth0\", \"limit_s\": 300, \"client\": 7}", st, sizeof(st)) == POCKETIPC_ERR_INVALID_PARAMS &&
              !sheet_is_request());
    CHECK("an interface the setup screen does not offer cannot be asked for",
          ask("{\"iface\": \"eth9\", \"limit_s\": 300}", st, sizeof(st)) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "that interface is not offered") == 0 &&
              ask("{\"iface\": \"\", \"limit_s\": 300}", st, sizeof(st)) == POCKETIPC_ERR_POLICY && !sheet_is_request());
    CHECK("no limit, or a limit that is not one of the list, cannot be asked for",
          ask("{\"iface\": \"synth0\", \"limit_s\": 0}", st, sizeof(st)) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "that time limit is not offered") == 0 &&
              ask("{\"iface\": \"synth0\", \"limit_s\": 120}", st, sizeof(st)) == POCKETIPC_ERR_POLICY &&
              ask("{\"iface\": \"synth0\", \"limit_s\": 86400}", st, sizeof(st)) == POCKETIPC_ERR_POLICY &&
              ask("{\"iface\": \"synth0\", \"limit_s\": 300.5}", st, sizeof(st)) == POCKETIPC_ERR_POLICY &&
              ask("{\"iface\": \"synth0\", \"limit_s\": -300}", st, sizeof(st)) == POCKETIPC_ERR_POLICY && !sheet_is_request());
    CHECK("capture.request_cancel with no request shown is an error",
          remote_call("capture.request_cancel", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "no request is shown") == 0);
    CHECK("none of that started a helper or raised an event", no_child() && g_evn == 1);

    /* Asked: a sheet, and nothing else. A name from outside is shown only
     * as letters, digits and a few marks. */
    psk_option(a, 1); /* the person's own choice on setup: 60 minutes */
    at = g_evn;
    CHECK("a request raises its sheet",
          ask("{\"iface\": \"synth0\", \"limit_s\": 300, \"client\": \"Flip8 <b>#ff0000 x#\\n%s\", \"keep\": \"full\", "
              "\"promisc\": true}",
              st, sizeof(st)) == 0 &&
              sheet_is_request() && shown("Start a capture?"));
    CHECK("the sheet names who asks, the interface and the minutes, in plain characters only",
          containing_in(app_body, "Flip8 bff0000 xs asks to capture on synth0 for 5 minutes, headers only (filter: ") != NULL &&
              containing_in(app_body, "Nothing is captured unless you tap START.") != NULL &&
              containing_in(app_body, "never packets, addresses or names") != NULL);
    CHECK("its two buttons are full targets, REFUSE first",
          target_ok(a->sheet_safe, 64, "REFUSE") && target_ok(a->sheet_go, 64, "START") &&
              strcmp(lv_label_get_text(lv_obj_get_child(a->sheet_safe, 0)), "REFUSE") == 0 &&
              strcmp(lv_label_get_text(lv_obj_get_child(a->sheet_go, 0)), "START") == 0);
    shot("h4-request");
    tap_obj(a->sheet_go);
    pump(150);
    CHECK("START tapped in the sheet's first moment is not an answer: the sheet stays, nothing starts",
          sheet_is_request() && no_child() && !a->starting);
    pump(1500);
    CHECK("asking started nothing: no helper, no capture, setup's own choices untouched, no event",
          no_child() && !a->starting && !psk_capture_present(a) && remote_is("idle", "none") &&
              psk_limit_min[a->limit_idx] == 60 && a->keep == PPC_KEEP_HEADERS && g_evn == at);
    {
        cJSON *q = remote_status();

        CHECK("capture.status says a request is shown, to an asker that reads and does not listen",
              strcmp(cJSON_GetObjectItem(q, "request")->valuestring, "shown") == 0);
        cJSON_Delete(q);
    }
    CHECK("a second request while one is shown is refused",
          ask(good, st, sizeof(st)) == POCKETIPC_ERR_POLICY && strcmp(st, "a request is already shown") == 0);
    CHECK("capture.hold and capture.stop have nothing to act on",
          remote_call("capture.hold", "{\"on\": true}", st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              remote_call("capture.stop", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY);
    CHECK("no key answers the sheet", !psk_key(a, LV_KEY_ENTER) && !psk_key(a, 's') && !psk_key(a, ' ') &&
                                          sheet_is_request() && no_child());

    /* REFUSE, Back, cancel, the lock, time. */
    tap_obj(a->sheet_safe);
    pump(400);
    CHECK("REFUSE, tapped: the sheet goes, nothing starts", !sheet_is_request() && no_child() && shown("START CAPTURE"));
    CHECK("and it is said once: refused", outcome_was(at, "refused"));
    pump(1200);
    CHECK("and not again", g_evn == at + 1);
    {
        cJSON *q = remote_status();

        CHECK("capture.status keeps how the request ended, after the event has gone",
              strcmp(cJSON_GetObjectItem(q, "request")->valuestring, "refused") == 0 &&
                  strcmp(cJSON_GetObjectItem(q, "reason")->valuestring, "none") == 0);
        cJSON_Delete(q);
    }
    CHECK("nothing of the request is kept, not even under the hidden sheet",
          a->req_client[0] == '\0' && a->req_iface[0] == '\0' && a->req_limit_s == 0 &&
              lv_label_get_text(a->sheet_text)[0] == '\0');

    at = g_evn;
    CHECK("asked again", ask(good, st, sizeof(st)) == 0 && sheet_is_request());
    CHECK("Back is REFUSE", app_packetshark.back(app_priv) == 1 && !sheet_is_request());
    pump(400);
    CHECK("said: refused", outcome_was(at, "refused") && no_child());

    at = g_evn;
    CHECK("asked again", ask(good, st, sizeof(st)) == 0 && sheet_is_request());
    CHECK("capture.request_cancel takes the sheet down",
          remote_call("capture.request_cancel", NULL, st, sizeof(st), &ch) == 0 && !sheet_is_request());
    pump(400);
    CHECK("said: refused", outcome_was(at, "refused") && no_child());

    /* A request with a name: only a cancel that names it takes it down. */
    at = g_evn;
    CHECK("a request with a name that is not a short hex name is malformed",
          ask("{\"iface\": \"synth0\", \"limit_s\": 300, \"request\": \"XYZ\"}", st, sizeof(st)) ==
                  POCKETIPC_ERR_INVALID_PARAMS &&
              ask("{\"iface\": \"synth0\", \"limit_s\": 300, \"request\": \"\"}", st, sizeof(st)) ==
                  POCKETIPC_ERR_INVALID_PARAMS &&
              ask("{\"iface\": \"synth0\", \"limit_s\": 300, \"request\": 7}", st, sizeof(st)) ==
                  POCKETIPC_ERR_INVALID_PARAMS &&
              !sheet_is_request());
    CHECK("asked, as request 0b",
          ask("{\"iface\": \"synth0\", \"limit_s\": 300, \"request\": \"0b\"}", st, sizeof(st)) == 0 && sheet_is_request());
    CHECK("a cancel that names an earlier request leaves this one up",
          remote_call("capture.request_cancel", "{\"request\": \"0a\"}", st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "that is not the request shown") == 0 && sheet_is_request());
    CHECK("so does a cancel that names none",
          remote_call("capture.request_cancel", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY && sheet_is_request());
    CHECK("the cancel that names it takes it down",
          remote_call("capture.request_cancel", "{\"request\": \"0b\"}", st, sizeof(st), &ch) == 0 && !sheet_is_request());
    CHECK("and the same cancel again finds nothing to take down",
          remote_call("capture.request_cancel", "{\"request\": \"0b\"}", st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "no request is shown") == 0);
    pump(400);
    CHECK("said: refused", outcome_was(at, "refused") && no_child() && a->req_token[0] == '\0');

    at = g_evn;
    CHECK("asked again", ask(good, st, sizeof(st)) == 0 && sheet_is_request());
    g_ev_front = false; /* the unit is locked, or an alarm shows */
    pump(200);
    CHECK("the lock takes the sheet down at once, so nobody finds a START they did not see asked for",
          !sheet_is_request() && no_child() && g_evn == at);
    g_ev_front = true;
    pump(500);
    CHECK("said when the unit is open again: refused", outcome_was(at, "refused"));

    at = g_evn;
    CHECK("asked again", ask(good, st, sizeof(st)) == 0 && sheet_is_request());
    CHECK("the sheet has 60 seconds", a->req_deadline_ms - psk_now() > 59000 && a->req_deadline_ms - psk_now() <= 60000);
    pump(1200);
    CHECK("and is still there after one of them", sheet_is_request());
    a->req_deadline_ms = psk_now() + 150; /* the other 59, not waited for here */
    pump(500);
    CHECK("time: the sheet goes by itself, nothing starts", !sheet_is_request() && no_child());
    CHECK("said: timeout", outcome_was(at, "timeout"));

    /* Another sheet is up: no request over it. */
    psk_option(a, 0);
    CHECK("a request while another sheet is up is refused",
          shown("Keep full packets?") && ask(good, st, sizeof(st)) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "a sheet is open on the unit") == 0 && shown("Keep full packets?"));
    psk_sheet_answer(a, true); /* the person chooses FULL for their next capture */
    CHECK("the person's own choice on setup is FULL now", a->keep == PPC_KEEP_FULL);

    /* START, tapped on the sheet. */
    at = g_evn;
    CHECK("asked again", ask(good, st, sizeof(st)) == 0 && sheet_is_request());
    pump(PSK_REQUEST_SETTLE_MS + 200);
    tap_obj(a->sheet_go);
    CHECK("START, tapped on the sheet: capturing", wait_for("CAPTURING", 3500) && !sheet_is_request());
    CHECK("nothing of the request is kept once it is answered",
          a->req_client[0] == '\0' && a->req_iface[0] == '\0' && a->req_limit_s == 0 &&
              lv_label_get_text(a->sheet_text)[0] == '\0');
    pump(1300);
    o = remote_status();
    CHECK("it is the capture the sheet said: synth0, 5 minutes, HEADERS whatever setup had, and marked as asked for",
          strcmp(cJSON_GetObjectItem(o, "iface")->valuestring, "synth0") == 0 &&
              cJSON_GetObjectItem(o, "limit_s")->valuedouble == 300 &&
              strcmp(cJSON_GetObjectItem(o, "keep")->valuestring, "headers") == 0 &&
              cJSON_IsTrue(cJSON_GetObjectItem(o, "requested_by_companion")) && !a->run_full);
    cJSON_Delete(o);
    CHECK("the listeners hear capturing, with no refusal before it",
          g_evn > at && !g_ev[at].stats && strcmp(g_ev[at].state, "capturing") == 0 && strcmp(g_ev[at].reason, "none") == 0);
    CHECK("a request while a capture runs is refused", ask(good, st, sizeof(st)) == POCKETIPC_ERR_POLICY &&
                                                        strcmp(st, "a capture is running") == 0 && !sheet_is_request());
    CHECK("a cancel cannot reach the capture a tap on START began: it finds no request, and the capture runs on",
          remote_call("capture.request_cancel", NULL, st, sizeof(st), &ch) == POCKETIPC_ERR_POLICY &&
              strcmp(st, "no request is shown") == 0 && remote_is("capturing", "none") && !no_child());

    /* The reader's mark (ADR-016 rule 20). */
    pump(200);
    CHECK("while requests come, the header says a companion is reading, beside the state",
          strcmp(g_hint, "CAPTURING · SYNTH0 · COMPANION") == 0 && a->reading);
    pump(PSK_READER_MS + 400);
    CHECK("five seconds after the last one it no longer says so", strcmp(g_hint, "CAPTURING · SYNTH0") == 0 && !a->reading);
    /* Reading is capture.status and nothing else: a hold and its release
     * are no reader, and the header does not say there is one. */
    CHECK("capture.hold is taken while nobody reads", remote_call("capture.hold", "{\"on\": true}", st, sizeof(st), &ch) == 0 &&
                                                         wait_for("HOLD: ", 2000));
    pump(300);
    CHECK("and lights no reader's mark", !a->reading && strcmp(g_hint, "HOLD · SYNTH0") == 0);
    CHECK("nor does its release", remote_call("capture.hold", "{\"on\": false}", st, sizeof(st), &ch) == 0 &&
                                      wait_for("CAPTURING", 2000) && (pump(300), !a->reading) &&
                                      strcmp(g_hint, "CAPTURING · SYNTH0") == 0);
    at = g_evn;
    pump(2400);
    CHECK("and while it does not, no figures are raised to anybody", stats_between(at, g_evn) == 0);
    cJSON_Delete(remote_status());
    pump(150);
    CHECK("one status request and it says so again", strcmp(g_hint, "CAPTURING · SYNTH0 · COMPANION") == 0);
    pump(1400);
    CHECK("and the figures come again", stats_between(at, g_evn) >= 1);
    tap("PACKETS");
    pump(300);
    CHECK("on PACKETS too", strcmp(g_hint, "CAPTURING · SYNTH0 · COMPANION") == 0);
    tap("LIVE");
    pump(200);

    /* The capture a request began is an ordinary one from there on. */
    CHECK("capture.stop stops it", remote_call("capture.stop", NULL, st, sizeof(st), &ch) == 0 &&
                                       wait_for("SYNTH0 · BY YOU", 2000) && remote_is("stopped", "user"));
    CHECK("a request over a stopped capture is refused", ask(good, st, sizeof(st)) == POCKETIPC_ERR_POLICY &&
                                                          strcmp(st, "a capture is running") == 0);
    tap("DISCARD");
    tap_last("DISCARD");
    CHECK("DISCARD: setup again, HEADERS again, and the person's own 60 minutes back",
          wait_for("START CAPTURE", 1500) && a->keep == PPC_KEEP_HEADERS && psk_limit_min[a->limit_idx] == 60);
    pump(600);
    tap("START CAPTURE");
    CHECK("a capture started on the setup screen", wait_for("CAPTURING", 3500));
    pump(600);
    o = remote_status();
    CHECK("is nobody's request", cJSON_IsFalse(cJSON_GetObjectItem(o, "requested_by_companion")));
    cJSON_Delete(o);
    app_stop();

    /* Leaving with the question unanswered refuses it. */
    app_start();
    a = app_priv;
    pump(200);
    CHECK("asked", ask(good, st, sizeof(st)) == 0 && sheet_is_request());
    at = g_evn;
    app_stop();
    CHECK("leaving refuses it: said once as the app goes, and no helper was ever started",
          g_evn == at + 1 && !g_ev[at].stats && strcmp(g_ev[at].state, "idle") == 0 &&
              strcmp(g_ev[at].reason, "refused") == 0 && no_child());

    /* START on the sheet with no helper to start: the request is refused
     * after all, and setup says why. */
    setenv("POCKETOS_CAPTURE_HELPER", "/nonexistent/pos-capture", 1);
    app_start();
    a = app_priv;
    pump(200);
    CHECK("asked", ask(good, st, sizeof(st)) == 0 && sheet_is_request());
    at = g_evn;
    pump(PSK_REQUEST_SETTLE_MS + 200);
    tap_obj(a->sheet_go);
    CHECK("START with no helper: said on setup", wait_for("! THE CAPTURE HELPER IS NOT INSTALLED", 2500));
    pump(500);
    CHECK("and to the listeners: refused, and nothing is marked as asked for", outcome_was(at, "refused") && !a->by_companion);
    app_stop();
    setenv("POCKETOS_CAPTURE_HELPER", getenv("PACKETSHARK_HELPER"), 1);
    CHECK("the app raised no event but its two", g_ev_other == 0 && g_evn < EV_MAX);
}

/* The request's sheet in the shape in force (run for the wide one): it fits,
 * its buttons can be reached, and REFUSE refuses. */
static void request_shape(void)
{
    struct psk_app *a;
    char st[96];

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    app_start();
    a = app_priv;
    pump(200);
    CHECK("a request's sheet in this shape", ask("{\"iface\": \"synth0\", \"limit_s\": 900}", st, sizeof(st)) == 0 &&
                                                 sheet_is_request() && shown("Start a capture?"));
    CHECK("names a companion when no name was given",
          containing_in(app_body, "A companion asks to capture on synth0 for 15 minutes") != NULL);
    CHECK("its buttons are full targets inside the screen",
          target_ok(a->sheet_safe, 64, "REFUSE") && target_ok(a->sheet_go, 64, "START"));
    shot("h4-request");
    tap_obj(a->sheet_safe);
    pump(300);
    CHECK("REFUSE refuses", !sheet_is_request() && no_child());
    app_stop();
}

/* ---- M4: the graph, the protocols, the layout ----------------------------------------- */

/* A box of mockups/layout.json (01-live-capture.png), within 2 px. */
static bool box_ok(const char *part, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *o = psk_app_part(app_priv, part);
    lv_area_t a;

    if (!o) {
        printf("     %s: missing\n", part);
        return false;
    }
    lv_obj_update_layout(o);
    lv_obj_get_coords(o, &a);
    if (abs((int)(a.x1 - x)) > 2 || abs((int)(a.y1 - y)) > 2 || abs((int)(lv_area_get_width(&a) - w)) > 2 ||
        abs((int)(lv_area_get_height(&a) - h)) > 2) {
        printf("     %s: %d,%d %dx%d, the mockup %d,%d %dx%d\n", part, (int)a.x1, (int)a.y1,
               (int)lv_area_get_width(&a), (int)lv_area_get_height(&a), (int)x, (int)y, (int)w, (int)h);
        return false;
    }
    return true;
}

/* The tall tab row (DS §59.1, §59.15): the tabs as the screen has them from
 * x 20 to 548, 8 px apart, 72 px high, at y; four or fewer in equal shares
 * (AIR's three, as ever), five sharing the row by their words' lengths, so
 * NETWORK and PACKETS stay whole at Large; each at least a finger wide. */
static bool tabs_row_ok(int32_t y)
{
    struct psk_app *a = app_priv;
    enum psk_tab order[PSK_TAB_COUNT];
    unsigned n = psk_screen_tabs(a, order);
    unsigned sum = 0;
    unsigned i;
    int32_t x = 20;
    bool ok = true;

    for (i = 0; i < n; i++) {
        sum += n >= 5 ? (unsigned)strlen(lv_label_get_text(a->tab_label[order[i]])) : 1u;
    }
    for (i = 0; i < n; i++) {
        unsigned g = n >= 5 ? (unsigned)strlen(lv_label_get_text(a->tab_label[order[i]])) : 1u;
        int32_t want = (int32_t)((528 - (int32_t)(n - 1u) * 8) * (int32_t)g / (int32_t)sum);
        lv_area_t t;

        lv_obj_update_layout(a->tab[order[i]]);
        lv_obj_get_coords(a->tab[order[i]], &t);
        if (abs((int)(t.x1 - x)) > 3 || abs((int)(lv_area_get_width(&t) - want)) > 3 || t.y1 != y ||
            lv_area_get_height(&t) != PSK_TOP_H || lv_area_get_width(&t) < POCKETUI_TOUCH_MIN) {
            printf("     tab %s: %d,%d %dx%d, expected x %d width %d\n", lv_label_get_text(a->tab_label[order[i]]),
                   (int)t.x1, (int)t.y1, (int)lv_area_get_width(&t), (int)lv_area_get_height(&t), (int)x, (int)want);
            ok = false;
        }
        x = t.x2 + 1 + 8;
    }
    return ok && abs((int)(x - 8 - 548)) <= 3;
}

#if LV_USE_SNAPSHOT
/* How many pixels of the graph are exactly this colour, in rows y0..y1 of it
 * (y1 < 0: to the bottom). */
static unsigned pixels_of(lv_color_t c, int y0, int y1)
{
    lv_obj_t *g = psk_app_part(app_priv, "graph");
    lv_draw_buf_t *snap;
    unsigned n = 0;
    uint32_t x;
    uint32_t y;

    if (!g) {
        return 0;
    }
    pump(40);
    snap = lv_snapshot_take(g, LV_COLOR_FORMAT_RGB888);
    if (!snap) {
        return 0;
    }
    if (y1 < 0 || (uint32_t)y1 >= snap->header.h) {
        y1 = (int)snap->header.h - 1;
    }
    for (y = (uint32_t)y0; (int)y <= y1; y++) {
        const unsigned char *row = (const unsigned char *)snap->data + (size_t)y * snap->header.stride;

        for (x = 0; x < snap->header.w; x++) {
            if (row[x * 3 + 2] == c.red && row[x * 3 + 1] == c.green && row[x * 3] == c.blue) {
                n++;
            }
        }
    }
    lv_draw_buf_destroy(snap);
    return n;
}
#endif

static void audit_issue(const struct pocketui_audit_issue *is, void *user)
{
    int *bad = user;

    if (is->kind == POCKETUI_AUDIT_TRUNCATED) {
        return;
    }
    if (*bad < 3) {
        printf("     audit: %s %s '%s' %d,%d-%d,%d / '%s'\n", pocketui_audit_kind_name(is->kind), is->path, is->text,
               (int)is->area.x1, (int)is->area.y1, (int)is->area.x2, (int)is->area.y2, is->other_text);
    }
    (*bad)++;
}

static void audit_app(int *bad)
{
    lv_obj_t *box = landscape() ? app()->edge.box : NULL;
    bool was = box && !lv_obj_has_flag(box, LV_OBJ_FLAG_HIDDEN);

    /* The audit is of what is drawn. The wide top row's targets draw
     * nothing and lie over the pages' panel titles, which take no tap;
     * edge_targets() checks them against the controls. */
    if (was) {
        lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    }
    pocketui_audit(app_body, audit_issue, bad, NULL);
    if (was) {
        lv_obj_remove_flag(box, LV_OBJ_FLAG_HIDDEN);
    }
}

static int audit_live(void)
{
    int bad = 0;

    lv_obj_scroll_to_y(lv_obj_get_parent(lv_obj_get_parent(psk_app_part(app_priv, "traffic"))), 0, LV_ANIM_OFF);
    pump(60);
    lv_obj_update_layout(app_body);
    audit_app(&bad);
    return bad;
}

/* A figure on one line of its own font: not "492" over "000" (DS §46.5). */
static int figures_broken(const char *prefix, int count)
{
    int bad = 0;
    int i;

    lv_obj_update_layout(app_body);
    for (i = 0; i < count; i++) {
        char name[16];
        lv_obj_t *lb;
        const lv_font_t *f;

        snprintf(name, sizeof(name), "%s%d", prefix, i);
        lb = psk_app_part(app_priv, name);
        f = lb ? lv_obj_get_style_text_font(lb, LV_PART_MAIN) : NULL;
        if (!lb || !f || lv_obj_get_content_height(lb) > lv_font_get_line_height(f)) {
            if (bad < 3) {
                printf("     %s '%s' is %d px high (one line %d)\n", name, lb ? lv_label_get_text(lb) : "?",
                       lb ? (int)lv_obj_get_content_height(lb) : -1, f ? (int)lv_font_get_line_height(f) : -1);
            }
            bad++;
        }
    }
    return bad;
}

static int readout_second(void)
{
    lv_obj_t *r = psk_app_part(app_priv, "readout");
    int mm;
    int ss;

    if (!r || sscanf(lv_label_get_text(r), "%d:%d", &mm, &ss) != 2) {
        return -1;
    }
    return mm * 60 + ss;
}

static void tap_graph_column(int col)
{
    lv_obj_t *g = psk_app_part(app_priv, "graph");
    lv_area_t ga;

    lv_obj_scroll_to_view_recursive(g, LV_ANIM_OFF);
    pump(40);
    lv_obj_get_coords(g, &ga);
    finger_point.x = ga.x1 + col * (app()->wide && app()->lw.big ? PSK_GRAPH_WIDE_COL_W + PSK_GRAPH_WIDE_COL_GAP : 7) + 2;
    finger_point.y = ga.y2 - 20;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(40);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(80);
}

static void m4_live(bool portrait)
{
    int64_t poll_us = 0;
    int64_t frame_us = 0;
    int before;
    int after;
    int i;
    int t;
    int m;
    int bad;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    app_start();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(3200);
    if (portrait) {
        /* PORT (protocol 11) made the tab row four equal tabs in mockup 01's
         * row; FLOW (DS §59.15) five, sharing it by their words (LIVE, PORT,
         * NETWORK, FLOWS, PACKETS, 8 px apart, from x 20 to 548);
         * 72 px high since 2026-12-16, out of the room above them;
         * everything else keeps the mockup's boxes. */
        bool ok = box_ok("status", 20, 166, 528, 36) & box_ok("traffic", 20, 228, 528, 374) &
                  box_ok("graph", 40, 320, 418, 209) & box_ok("protocols", 20, 624, 528, 240) &
                  box_ok("proto0", 40, 642, 236, 52) & box_ok("proto1", 292, 642, 236, 52) &
                  box_ok("proto6", 40, 798, 236, 52) & box_ok("proto7", 292, 798, 236, 52) &
                  box_ok("session", 20, 886, 528, 84) & tabs_row_ok(80) & box_ok("bar0", 20, 1138, 170, 64) &
                  box_ok("bar2", 377, 1138, 171, 64);

        CHECK("LIVE matches the boxes of mockup 01 within 2 px (signals excepted; five tabs in its tab row, FLOW)", ok);
    }
#if LV_USE_SNAPSHOT
    {
        unsigned c;
        int missing = 0;

        for (c = 0; c < PPC_CLASS_COUNT; c++) {
            int hue = psk_class_hue(c);
            lv_color_t col = hue < 0 ? pos_theme_color(POS_COLOR_TEXT_SECONDARY) : pos_identity_hue((unsigned)hue);

            if (pixels_of(col, 0, -1) == 0) {
                printf("     class %s not drawn\n", psk_class_word(c));
                missing++;
            }
        }
        CHECK("every class of the synthetic traffic is drawn in its own hue", missing == 0);
    }
#endif
    shot("m4-capturing");
    /* A column and its readout (F8 up to the readout). */
    before = readout_second();
    tap_graph_column(57);
    after = readout_second();
    if (!(before >= 2 && after >= 0 && after < before)) {
        printf("     readout %d -> %d '%s'\n", before, after, lv_label_get_text(psk_app_part(app_priv, "readout")));
    }
    CHECK("a tap selects a column: the readout names that earlier second",
          before >= 2 && after >= 0 && after < before && after >= before - 3);
    shot("m4-selected");
    pump(1100);
    CHECK("and the selection stays on its second as time goes on", after >= 0 && readout_second() == after);
    tap("HOLD");
    pump(2600);
#if LV_USE_SNAPSHOT
    CHECK("held seconds are marked above the baseline (T4)",
          pixels_of(pos_theme_color(POS_COLOR_TEXT_MUTED), PSK_GRAPH_BAND - 4, PSK_GRAPH_BAND - 1) > 0);
#endif
    /* A held column, tapped: the newest second, counted and not stored. */
    tap_graph_column(PSK_GRAPH_SECONDS - 1);
    CHECK("the readout of a held second says so", containing_in(app_body, " · HELD · ") != NULL);
    shot("m4-hold");
    tap("RESUME");
    pump(300);
    tap_graph_column(PSK_GRAPH_SECONDS - 9);
    tap("\xe2\x80\xba PACKETS");
    pump(600);
    {
        const struct psk_app *pa = app_priv;
        const struct psk_model *pm = pa->model;
        int sel = readout_second();
        int64_t k = (int64_t)pa->top_rank - (int64_t)pm->rows_first_rank;

        /* The readout names the selected second: the list opens there, held,
         * its first row in that second. */
        bool stored = false;
        bool at;
        unsigned c;

        /* A held second stored nothing: the list then opens at the first
         * packet after it. */
        for (c = 0; sel >= 0 && c < PPC_CLASS_COUNT; c++) {
            stored = stored || pm->bins[sel % PSK_BINS][c] > 0;
        }
        at = pa->cur == PSK_TAB_PACKETS && !pa->follow && pm->row_count > 0 && sel >= 0 && k >= 0 &&
             k < (int64_t)pm->row_count && pm->rows[k].rel_us >= (uint64_t)sel * 1000000u &&
             (!stored || pm->rows[k].rel_us < (uint64_t)(sel + 1) * 1000000u);

        if (!at) {
            printf("     tab %d follow %d sel %d top %u first %u rows %u anchor %u top us %llu\n", (int)pa->cur,
                   (int)pa->follow, sel, (unsigned)pa->top_rank, (unsigned)pm->rows_first_rank,
                   (unsigned)pm->row_count, (unsigned)pm->rows_anchor,
                   k >= 0 && k < (int64_t)pm->row_count ? (unsigned long long)pm->rows[k].rel_us : 0ull);
        }
        CHECK("the readout's PACKETS opens the list at the selected second", at);
    }
    app_packetshark.back(app_priv);
    pump(100);
    tap_obj(psk_app_part(app_priv, "proto0")); /* TCP's cell (the diagnosis has a TCP line too, M11.1) */
    pump(600);
    CHECK("a protocol opens the list filtered on its class",
          ((const struct psk_app *)app_priv)->cur == PSK_TAB_PACKETS && shown("TCP") &&
              containing_in(app_body, " OF ") != NULL);
    psk_set_view(app_priv, PPC_CLASSES_ALL, "", 0, false);
    app_packetshark.back(app_priv);
    pump(100);

    /* Every theme and display mode, then every text size: nothing clipped or
     * overlapping on LIVE (I1 for LIVE). */
    bad = 0;
    for (t = 0; t < pos_theme_count(); t++) {
        for (m = 0; m < POS_MODE_COUNT; m++) {
            char why[96];

            pos_theme_select(pos_theme_at(t)->id, pos_mode_name((enum pos_mode)m), why, sizeof(why));
            pump(60);
            i = audit_live();
            if (i) {
                printf("     theme %s %s: %d issue(s)\n", pos_theme_at(t)->id, pos_mode_name((enum pos_mode)m), i);
            }
            bad += i;
        }
    }
    {
        char why[96];

        pos_theme_select("doors", "normal", why, sizeof(why));
    }
    CHECK("every theme and display mode: LIVE has nothing clipped or overlapping", bad == 0);
    bad = 0;
    for (i = 0; i < POS_TEXT_SIZE_COUNT; i++) {
        int n;

        pos_theme_select_text_size((enum pos_text_size)i);
        pump(80);
        n = audit_live();
        if (n) {
            printf("     text size %s: %d issue(s)\n", pos_text_size_name((enum pos_text_size)i), n);
        }
        bad += n;
        if (i == POS_TEXT_SIZE_LARGE) {
            shot("m4-large");
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(80);
    CHECK("every text size: LIVE has nothing clipped or overlapping", bad == 0);
    app_stop();

    /* Cost at 8,000 synthetic packets a second (a host regression guard,
     * not a device figure). */
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:8000:1", 1);
    app_start();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(1500);
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(3000);
    psk_app_cost(app_priv, &poll_us, &frame_us, 0);
    printf("     8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us, (long long)frame_us);
    CHECK("at 8,000 pps the poll's work stays under 4 ms", poll_us > 0 && poll_us < 4000);
    app_stop();
    CHECK("and no helper is left", no_child());

    /* Rates in the thousands at every text size: each figure on one line,
     * SESSION four in a line where they fit and two by two where they do
     * not, a rate under its word where it does not fit beside it. */
    for (i = 0; i < POS_TEXT_SIZE_COUNT; i++) {
        lv_area_t c0;
        lv_area_t c2;
        bool beside;
        int broken;

        pos_theme_select_text_size((enum pos_text_size)i);
        app_start();
        tap("START CAPTURE");
        wait_for("CAPTURING", 3500);
        pump(2600);
        if (app()->wide) {
            /* Wide (DS §59.18): the totals, the strip's shares and the
             * buffer's line, each on one line. */
            const struct psk_app *ap = app();
            const lv_obj_t *lb[7] = { ap->lw.totals,      ap->lw.buf_text,    ap->lw.buf_drop,   ap->lw.cls_text[0],
                                      ap->lw.cls_text[1], ap->lw.cls_text[2], ap->lw.more_text };
            unsigned j;

            broken = 0;
            lv_obj_update_layout(app_body);
            for (j = 0; j < 7; j++) {
                broken += lv_label_get_text(lb[j])[0] == '\0' ||
                          lv_obj_get_content_height(lb[j]) >
                              lv_font_get_line_height(lv_obj_get_style_text_font(lb[j], LV_PART_MAIN));
            }
            if (i == POS_TEXT_SIZE_LARGE) {
                shot("m4-large-8000");
            }
            bad = audit_live();
            if (broken || bad) {
                printf("     text size %s: %d broken, %d issue(s)\n", pos_text_size_name((enum pos_text_size)i), broken, bad);
            }
            CHECK("wide, 8,000 pps: the totals, the shares and the buffer's line whole on one line, nothing clipped",
                  broken == 0 && bad == 0);
            app_stop();
            continue;
        }
        broken = figures_broken("cell", 4) + figures_broken("rate", PPC_CLASS_COUNT) +
                 figures_broken("share", PPC_CLASS_COUNT);
        lv_obj_get_coords(psk_app_part(app_priv, "cell0"), &c0);
        lv_obj_get_coords(psk_app_part(app_priv, "cell2"), &c2);
        /* Beside its word: in the row that holds the word and the share. */
        beside = lv_obj_get_parent(psk_app_part(app_priv, "rate0")) ==
                 lv_obj_get_parent(psk_app_part(app_priv, "share0"));
        printf("     text size %s: rate0 '%s', SESSION %s, rates %s\n", pos_text_size_name((enum pos_text_size)i),
               lv_label_get_text(psk_app_part(app_priv, "rate0")), c2.y1 > c0.y2 ? "two by two" : "in a line",
               beside ? "beside the word" : "under the word");
        if (i == POS_TEXT_SIZE_SMALL) {
            CHECK("Small, 8,000 pps: four SESSION figures in a line, rates beside their words",
                  c2.y1 == c0.y1 && beside);
        } else if (i == POS_TEXT_SIZE_LARGE) {
            /* Portrait's 528 px panels have no room at Large for four
             * figures in a line or a rate beside its word; the wider
             * landscape panels do, and keep the Small shape. */
            if (portrait) {
                CHECK("Large, portrait: SESSION two by two, each rate under its word", c2.y1 > c0.y2 && !beside);
            }
            shot("m4-large-8000");
        }
        bad = audit_live();
        CHECK(i == POS_TEXT_SIZE_SMALL    ? "Small, 8,000 pps: no figure broken across lines, nothing clipped or overlapping"
              : i == POS_TEXT_SIZE_MEDIUM ? "Medium, 8,000 pps: no figure broken across lines, nothing clipped or overlapping"
                                          : "Large, 8,000 pps: no figure broken across lines, nothing clipped or overlapping",
              broken == 0 && bad == 0);
        if (i == POS_TEXT_SIZE_LARGE) {
            pid_t pid = child_pid();

            /* LAST SESSION on the error panel takes the same shape. */
            if (pid > 0) {
                kill(pid, SIGKILL);
            }
            wait_for("KILLED (SIG 9)", 1500);
            pump(200);
            CHECK("Large: LAST SESSION's figures each on one line", figures_broken("last", 4) == 0);
        }
        app_stop();
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(80);
}

/* ---- M5, M6: the packet list and the inspector ---------------------------------------- */

static struct psk_app *app(void)
{
    return app_priv;
}

/* R4: INSPECT has no tab of its own in the tall shape; it is PACKETS' second
 * page, and the packet it last showed is the list's outlined row. Back to it
 * as the person gets there: a tap on that row (or Enter), here its page. */
static void reopen_inspect(void)
{
    psk_select_tab(app(), PSK_TAB_INSPECT);
    pump(50);
}

/* Rows the list shows, and their seqs top to bottom. */
static int rows_shown(uint32_t *seqs, int max)
{
    int n = 0;
    int i;

    for (i = 0; i < PSK_LIST_ROWS; i++) {
        lv_obj_t *r = app()->lrow[i].row;

        if (!lv_obj_has_flag(r, LV_OBJ_FLAG_HIDDEN) && app()->lrow[i].seq) {
            if (seqs && n < max) {
                seqs[n] = app()->lrow[i].seq;
            }
            n++;
        }
    }
    return n;
}

static const char *row_text(int i, int which)
{
    const struct psk_listrow *r = &app()->lrow[i];
    lv_obj_t *lb = which == 0 ? r->word : which == 1 ? r->len : which == 2 ? r->info : r->addr;

    return lv_label_get_text(lb);
}

/* A drag on an object by dy pixels, in steps (a finger, not a jump). */
static void drag(lv_obj_t *obj, int32_t dy)
{
    lv_area_t a;
    int k;

    lv_obj_get_coords(obj, &a);
    finger_point.x = a.x1 + lv_area_get_width(&a) / 2;
    finger_point.y = a.y1 + lv_area_get_height(&a) / 2;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(40);
    for (k = 1; k <= 8; k++) {
        finger_point.y = a.y1 + lv_area_get_height(&a) / 2 + dy * k / 8;
        pump(30);
    }
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(80);
}

static void tap_at(lv_obj_t *obj, int32_t fy)
{
    lv_area_t a;

    lv_obj_get_coords(obj, &a);
    finger_point.x = a.x1 + lv_area_get_width(&a) / 2;
    finger_point.y = a.y1 + fy;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(40);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(80);
}

static bool udp_word(const char *w)
{
    return strcmp(w, "UDP") == 0 || strcmp(w, "NTP") == 0 || strcmp(w, "SSDP") == 0 || strcmp(w, "NBNS") == 0;
}

#if LV_USE_SNAPSHOT
/* Pixels of exactly this colour inside an object. */
static unsigned obj_pixels(lv_obj_t *o, lv_color_t c)
{
    lv_draw_buf_t *snap;
    unsigned n = 0;
    uint32_t x;
    uint32_t y;

    pump(40);
    snap = o ? lv_snapshot_take(o, LV_COLOR_FORMAT_RGB888) : NULL;
    if (!snap) {
        return 0;
    }
    for (y = 0; y < snap->header.h; y++) {
        const unsigned char *row = (const unsigned char *)snap->data + (size_t)y * snap->header.stride;

        for (x = 0; x < snap->header.w; x++) {
            if (row[x * 3 + 2] == c.red && row[x * 3 + 1] == c.green && row[x * 3] == c.blue) {
                n++;
            }
        }
    }
    lv_draw_buf_destroy(snap);
    return n;
}
#endif

/* Visible dots-mode labels taller than one line of their font: such a label
 * wrapped instead of shortening (DS §46.5), as "02:00:5e:" over "10:00:02". */
static int dots_wrapped(lv_obj_t *obj)
{
    int n = 0;
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    if (lv_obj_check_type(obj, &lv_label_class) && lv_label_get_long_mode(obj) == LV_LABEL_LONG_DOT) {
        const lv_font_t *f = lv_obj_get_style_text_font(obj, LV_PART_MAIN);

        if (f && lv_obj_get_content_height(obj) > lv_font_get_line_height(f)) {
            if (n < 3) {
                printf("     '%s' is %d px high (one line %d)\n", lv_label_get_text(obj),
                       (int)lv_obj_get_content_height(obj), (int)lv_font_get_line_height(f));
            }
            n++;
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n += dots_wrapped(lv_obj_get_child(obj, (int32_t)i));
    }
    return n;
}

static int audit_page(void)
{
    int bad = 0;

    pump(60);
    lv_obj_update_layout(app_body);
    audit_app(&bad);
    return bad;
}

static bool wait_rows(int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        if (rows_shown(NULL, 0) > 0) {
            return true;
        }
        pump(20);
    }
    return rows_shown(NULL, 0) > 0;
}

static bool wait_packet(uint32_t not_seq, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        const struct psk_model *m = app()->model;

        if (m->have_pkt && m->pkt.head.seq != not_seq && app()->insp_shown == m->pkt.head.seq) {
            return true;
        }
        pump(20);
    }
    return false;
}

static void m5_m6(bool portrait)
{
    uint32_t s[PSK_LIST_ROWS];
    uint32_t s2[PSK_LIST_ROWS];
    int n;
    int i;
    int ok;
    uint32_t seq;
    int64_t poll_us = 0;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    app_start();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(2500);
    tap("PACKETS");
    CHECK("PACKETS: rows from the helper's window", wait_rows(1500));
    pump(300);
    n = rows_shown(s, PSK_LIST_ROWS);
    printf("     %d rows shown, vis %d\n", n, app()->vis);
    CHECK(portrait ? "portrait: fifteen 56 px rows (DS §59.4, mockup 02)" : "landscape: the rows that fit the column",
          portrait ? n == 15 : n >= 3);
    for (i = 1, ok = 1; i < n; i++) {
        ok = ok && s[i] > s[i - 1];
    }
    CHECK("TIME, oldest first: seqs grow down the list", ok && n > 1);
    CHECK("each row: a protocol word, a length, its sentence",
          row_text(0, 0)[0] && atoi(row_text(0, 1)) > 0 && row_text(0, 2)[0]);
    CHECK("following: the line under the list says so", shown("FOLLOWING THE NEWEST") != NULL);
    if (portrait) {
        bool b = box_ok("filter", 20, 164, 118, 56) & box_ok("list", 20, 256, 508, 840) &
                 box_ok("row0", 20, 256, 508, 56) & box_ok("rail", 528, 256, 20, 840) &
                 box_ok("bar0", 20, 1138, 170, 64);

        CHECK("PACKETS matches the boxes of mockup 02 within 2 px", b);
    }
    CHECK("the filter bar's buttons are 56 px targets",
          target_ok(psk_app_part(app_priv, "filter"), 56, "FILTER") &&
              target_ok(psk_app_part(app_priv, "sort"), 56, "SORT") &&
              target_ok(psk_app_part(app_priv, "follow"), 56, "FOLLOW"));
    CHECK("a row is a 56 px target (DS §59.6), 40 px on one line in the wide shape (mockup 08)",
          target_ok(psk_app_part(app_priv, "row0"), portrait ? 56 : PSK_ROW_H_WIDE, "row") &&
              app()->row_h == (portrait ? 56 : PSK_ROW_H_WIDE));
    shot("m5-packets");
    pump(900);
    rows_shown(s2, PSK_LIST_ROWS);
    CHECK("following: newer packets come in at the bottom", n > 0 && s2[n - 1] > s[n - 1]);

    /* A drag holds the view; LIVE brings it back to the newest. */
    drag(psk_app_part(app_priv, "list"), PSK_ROW_H * 3);
    pump(400);
    rows_shown(s, PSK_LIST_ROWS);
    CHECK("a drag down shows earlier packets and holds the view",
          !app()->follow && s[0] < s2[0] && containing_in(app_body, "VIEW HELD AT #") != NULL);
    pump(1200);
    rows_shown(s2, PSK_LIST_ROWS);
    CHECK("a held view stays on its packets as more arrive", s2[0] == s[0]);
    CHECK("LIVE with the count of newer packets is the bar's primary", shown("LIVE \xe2\x86\x93 ") &&
                                                                          !shown("LIVE \xe2\x86\x93 0"));
    shot("m5-held");
    tap("LIVE \xe2\x86\x93 ");
    pump(600);
    CHECK("LIVE: following the newest again", app()->follow && shown("FOLLOWING THE NEWEST"));

    /* The rail: its top is the oldest packet held. */
    tap_at(psk_app_part(app_priv, "rail"), 2);
    pump(600);
    rows_shown(s, PSK_LIST_ROWS);
    if (!(!app()->follow && app()->top_rank == 0 && s[0] == app()->model->rows_first_seq)) {
        printf("     follow %d top %u s0 %u first seq %u anchor %u match %u\n", (int)app()->follow,
               (unsigned)app()->top_rank, (unsigned)s[0], (unsigned)app()->model->rows_first_seq,
               (unsigned)app()->model->rows_anchor, (unsigned)app()->model->rows_match);
    }
    CHECK("a tap at the rail's top shows the first packets in memory",
          !app()->follow && app()->top_rank == 0 && s[0] == app()->model->rows_first_seq);
    tap_at(psk_app_part(app_priv, "rail"), lv_obj_get_height(psk_app_part(app_priv, "rail")) - 2);
    pump(600);
    CHECK("and at its foot the list follows the newest again", app()->follow);

    /* Sort: newest first, largest first, back to oldest first. */
    tap_obj(psk_app_part(app_priv, "sort"));
    wait_rows(800);
    pump(500);
    n = rows_shown(s, PSK_LIST_ROWS);
    for (i = 1, ok = 1; i < n; i++) {
        ok = ok && s[i] < s[i - 1];
    }
    CHECK("TIME \xe2\x86\x91: the newest first", ok && n > 1 && shown("TIME \xe2\x86\x91"));
    tap_obj(psk_app_part(app_priv, "sort"));
    pump(700);
    n = rows_shown(NULL, 0);
    for (i = 1, ok = 1; i < n; i++) {
        ok = ok && atoi(row_text(i, 1)) <= atoi(row_text(i - 1, 1));
    }
    CHECK("LEN \xe2\x86\x91: the largest first, FOLLOW not offered",
          ok && n > 1 && shown("LEN \xe2\x86\x91") && !enabled("FOLLOW") && !app()->follow);
    shot("m5-len");
    tap_obj(psk_app_part(app_priv, "sort"));
    pump(600);
    CHECK("TIME \xe2\x86\x93 again, following", shown("TIME \xe2\x86\x93") && app()->follow);

    /* The filter sheet. */
    tap_obj(psk_app_part(app_priv, "filter"));
    CHECK("FILTER opens the filter sheet", shown("Filter packets") != NULL);
    shot("m5-filter-sheet");
    tap_last("UDP");
    tap_last("SHOW");
    pump(700);
    n = rows_shown(NULL, 0);
    for (i = 0, ok = 1; i < n; i++) {
        ok = ok && udp_word(row_text(i, 0));
    }
    CHECK("UDP: every row is UDP, the bar says what is shown",
          ok && n > 0 && shown("UDP") && containing_in(app_body, " OF ") != NULL);
    shot("m5-filtered");
    tap_obj(psk_app_part(app_priv, "filter"));
    tap_last("CLEAR ALL");
    tap_last("SHOW");
    pump(600);
    CHECK("CLEAR ALL: every protocol again", shown("ALL PROTOCOLS") && containing_in(app_body, " OF ") == NULL);

    /* The inspector. */
    drag(psk_app_part(app_priv, "list"), app()->row_h * 2);
    pump(400);
    rows_shown(s, PSK_LIST_ROWS);
    tap_obj(psk_app_part(app_priv, "row1"));
    CHECK("a tap on a row opens INSPECT on that packet", wait_packet(0, 1500) && psk_inspect_visible(app()) &&
                                                             app()->model->pkt.head.seq == s[1]);
    {
        char num[24];

        snprintf(num, sizeof(num), "#%u", (unsigned)s[1]);
        CHECK("its number, the Frame and Ethernet layers, its bytes in hex",
              shown(num) && shown("Frame") && shown("Ethernet") && shown("Bytes") &&
                  lv_label_get_text(psk_app_part(app_priv, "hex"))[0] == '0');
    }
    CHECK("PIN, previous and next are 56 px targets", target_ok(psk_app_part(app_priv, "pin"), 56, "PIN") &&
                                                         target_ok(psk_app_part(app_priv, "prev"), 56, "prev") &&
                                                         target_ok(psk_app_part(app_priv, "next"), 56, "next"));
    shot("m6-inspect");
    seq = app()->model->pkt.head.seq;
    tap_obj(psk_app_part(app_priv, "next"));
    CHECK("next: the packet after it in the list", wait_packet(seq, 1500) && app()->model->pkt.head.seq == s[2]);
    tap_obj(psk_app_part(app_priv, "prev"));
    CHECK("previous: back to it", wait_packet(s[2], 1500) && app()->model->pkt.head.seq == seq);
    tap("Frame");
    CHECK("a layer opens on a tap", shown("ON THE WIRE") != NULL);
    tap("Frame");
    CHECK("and closes on another", shown("ON THE WIRE") == NULL);
    /* A field that filters: a port, else an address (its layer opened
     * first). Every filter offered matches its own packet (the dissector
     * offers none on a MAC the record does not keep, such as a broadcast
     * ARP request's Ethernet destination), so the list is never empty.
     * Tapped by its part: words like SOURCE are on the ends' slabs too. */
    {
        const struct psk_packet *pk = &app()->model->pkt;
        int want = -1;
        char part[16];

        for (i = 0; i < (int)pk->nfields && want < 0; i++) {
            if (strncmp(pk->field[i].filter, "port:", 5) == 0) {
                want = i;
            }
        }
        for (i = 0; i < (int)pk->nfields && want < 0; i++) {
            if (strncmp(pk->field[i].filter, "host:", 5) == 0) {
                want = i;
            }
        }
        i = want;
        if (want >= 0 && !app()->layer_open[pk->field[want].layer]) {
            snprintf(part, sizeof(part), "layer%u", (unsigned)pk->field[want].layer);
            tap_obj(psk_app_part(app_priv, part));
        }
        snprintf(part, sizeof(part), "field%d", want);
        tap_obj(want >= 0 ? psk_app_part(app_priv, part) : NULL);
    }
    CHECK("a field row selects its field", app()->insp_field == i && enabled("FILTER BY"));
#if LV_USE_SNAPSHOT
    CHECK("its bytes are marked in the hex", obj_pixels(psk_app_part(app_priv, "hex"),
                                                        pos_theme_color(POS_COLOR_ACCENT_PRIMARY)) > 0);
#endif
    shot("m6-field");
    tap("FILTER BY");
    pump(700);
    CHECK("FILTER BY: the list on that field's port or host, the packet among them",
          app()->cur == PSK_TAB_PACKETS && (app()->host[0] || app()->port) &&
              (containing_in(app_body, "HOST ") != NULL || containing_in(app_body, "PORT ") != NULL) &&
              rows_shown(NULL, 0) > 0);
    if (!app()->wide) {
        reopen_inspect(); /* wide: it is beside the list already */
    }
    pump(200);
    tap_obj(psk_app_part(app_priv, "end1"));
    pump(700);
    CHECK("an end's slab filters on its host", app()->cur == PSK_TAB_PACKETS && containing_in(app_body, "HOST ") != NULL);
    psk_set_view(app(), PPC_CLASSES_ALL, "", 0, false);
    pump(500);

    /* Pins. */
    if (!app()->wide) {
        reopen_inspect(); /* wide: it is beside the list already */
    }
    pump(200);
    seq = app()->model->pkt.head.seq;
    tap_obj(psk_app_part(app_priv, "pin"));
    pump(300);
    CHECK("PIN: the packet is pinned and says so", containing_in(app_body, " · PINNED") != NULL &&
                                                      app()->model->pins == 1);
    shot("m6-pinned");
    tap("PACKETS");
    pump(300);
    tap_obj(psk_app_part(app_priv, "filter"));
    tap_last("Pinned only");
    tap_last("SHOW");
    pump(700);
    n = rows_shown(s, PSK_LIST_ROWS);
    CHECK("PINNED ONLY: the pinned packet alone, marked PIN",
          n == 1 && s[0] == seq && !lv_obj_has_flag(app()->lrow[0].pin, LV_OBJ_FLAG_HIDDEN));
    tap_obj(psk_app_part(app_priv, "row0"));
    wait_packet(0, 1000);
    tap_obj(psk_app_part(app_priv, "pin"));
    pump(300);
    CHECK("PIN again unpins it", app()->model->pins == 0 && containing_in(app_body, " · PINNED") == NULL);
    psk_set_view(app(), PPC_CLASSES_ALL, "", 0, false);
    pump(300);

    /* Every text size: nothing clipped or overlapping on PACKETS and INSPECT. */
    ok = 0;
    for (i = 0; i < POS_TEXT_SIZE_COUNT; i++) {
        int bad;

        pos_theme_select_text_size((enum pos_text_size)i);
        tap("PACKETS");
        pump(500);
        bad = audit_page() + dots_wrapped(app_body);
        /* The filter in words is never shortened: beside the buttons or
         * under them. */
        if (pocketui_text_width(app()->pk_sum1, lv_label_get_text(app()->pk_sum1)) >
                lv_obj_get_content_width(app()->pk_sum1) ||
            pocketui_text_width(app()->pk_sum2, lv_label_get_text(app()->pk_sum2)) >
                lv_obj_get_content_width(app()->pk_sum2)) {
            printf("     the filter in words is shortened: '%s' / '%s'\n", lv_label_get_text(app()->pk_sum1),
                   lv_label_get_text(app()->pk_sum2));
            bad++;
        }
        if (bad) {
            printf("     PACKETS at %s: %d issue(s)\n", pos_text_size_name((enum pos_text_size)i), bad);
        }
        ok += bad;
        if (i == POS_TEXT_SIZE_LARGE) {
            shot("m5-large");
        }
        if (!app()->wide) {
            reopen_inspect(); /* wide: it is beside the list already */
        }
        pump(300);
        bad = audit_page() + dots_wrapped(app_body);
        if (bad) {
            printf("     INSPECT at %s: %d issue(s)\n", pos_text_size_name((enum pos_text_size)i), bad);
        }
        ok += bad;
        if (i == POS_TEXT_SIZE_LARGE) {
            shot("m6-large");
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(100);
    CHECK("every text size: PACKETS and INSPECT have nothing clipped, overlapping or wrapped that should shorten",
          ok == 0);

    /* Back walks INSPECT -> PACKETS -> LIVE. */
    if (!app()->wide) {
        reopen_inspect();
        pump(100);
        CHECK("Back from INSPECT returns to PACKETS",
              app_packetshark.back(app_priv) == 1 && app()->cur == PSK_TAB_PACKETS);
    } else {
        tap("PACKETS");
        pump(100);
    }
    CHECK("and from PACKETS to LIVE", app_packetshark.back(app_priv) == 1 && app()->cur == PSK_TAB_LIVE);

    /* Stopped: the packets stay browsable. */
    tap("STOP");
    wait_for("STOPPED", 2000);
    tap("PACKETS");
    pump(500);
    CHECK("stopped: the list stays, with NEW CAPTURE and DISCARD",
          rows_shown(NULL, 0) > 0 && shown("NEW CAPTURE") && shown("DISCARD") && shown("CAPTURE STOPPED"));
    tap_obj(psk_app_part(app_priv, "row0"));
    CHECK("and a packet still opens", wait_packet(0, 1500) && psk_inspect_visible(app()));
    shot("m6-stopped");
    app_stop();
    CHECK("closing leaves no helper", no_child());

    /* PACKETS following at 8,000 pps: the poll stays cheap. */
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:8000:1", 1);
    app_start();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    tap("PACKETS");
    pump(1500);
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(3000);
    psk_app_cost(app_priv, &poll_us, NULL, 0);
    /* Audit M18: the single worst poll on the wall clock measured the host
     * as much as the app (the helper and the generator share its
     * processors; one preemption failed it). The limit is held to the
     * poll's own processor time; the wall time is reported beside it. */
    printf("     PACKETS at 8,000 pps: worst poll %lld us of processor time, %lld us on the wall clock\n",
           (long long)psk_app_cost_cpu(app_priv), (long long)poll_us);
    CHECK("PACKETS following 8,000 pps: the poll's work stays under 4 ms of processor time",
          psk_app_cost_cpu(app_priv) > 0 && psk_app_cost_cpu(app_priv) < 4000);
    app_stop();
}

static void faults(void)
{
    pid_t pid;
    int64_t t0;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1:crash=300", 1);
    app_start();
    tap("START CAPTURE");
    CHECK("a crashing helper: the error panel", wait_for("Capture ended unexpectedly", 5000) &&
                                                    shown("CRASHED (SIG 11)") && shown("RELEASED"));
    CHECK("the header says the capture ended", hint_is("CAPTURE ENDED"));
    CHECK("capture.status on the error panel: ended, the helper crashed, LAST SESSION's figures",
          remote_is("ended", "helper_crashed") && remote_matches_screen(true));
    CHECK("NEW CAPTURE is the one way on", shown("NEW CAPTURE") && enabled("NEW CAPTURE"));
    CHECK("the error panel holds no turn of the display: nothing of the capture is left to lose", !g_turn_hold);
    shot("helper-stopped");
    tap("NEW CAPTURE");
    CHECK("NEW CAPTURE: setup again", wait_for("START CAPTURE", 1000) && shown("READY"));
    CHECK("capture.status after NEW CAPTURE: idle", remote_is("idle", "none"));
    app_stop();

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:300:1", 1);
    app_start();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pid = child_pid();
    t0 = mono_ms();
    if (pid > 0) {
        kill(pid, SIGKILL);
    }
    CHECK("kill -9 of the helper: the error panel within 1 s (S3)",
          pid > 0 && wait_for("KILLED (SIG 9)", 1000) && mono_ms() - t0 <= 1000);
    tap("PACKETS");
    CHECK("and the shell stays usable", shown("NO PACKETS YET") != NULL);
    app_packetshark.back(app_priv);
    app_stop();

    setenv("POCKETOS_CAPTURE_HELPER", "/nonexistent/pos-capture", 1);
    app_start();
    tap("START CAPTURE");
    CHECK("a missing helper is said on setup", wait_for("! THE CAPTURE HELPER IS NOT INSTALLED", 2000));
    CHECK("capture.status with no helper: idle", remote_is("idle", "none"));
    app_stop();

    /* A helper of another install (ppc_proto.h: lockstep): its hello names
     * another protocol. Refused, and said with both numbers. */
    {
        char script[200];
        char want[PSK_EXIT_TEXT_MAX + 4];
        FILE *f;

        snprintf(script, sizeof(script), "%s/other-protocol.sh", root);
        f = fopen(script, "w");
        if (f) {
            fprintf(f, "#!/bin/sh\nprintf 'hello\\t%d\\t0.0.0\\tsynth\\n'\nexec sleep 30\n", PPC_PROTO_VERSION - 1);
            fclose(f);
            chmod(script, 0700);
        }
        snprintf(want, sizeof(want), "! HELPER PROTOCOL %d \xC2\xB7 THIS SHELL NEEDS %d \xC2\xB7 INSTALL THEM TOGETHER",
                 PPC_PROTO_VERSION - 1, PPC_PROTO_VERSION);
        setenv("POCKETOS_CAPTURE_HELPER", script, 1);
        app_start();
        tap("START CAPTURE");
        CHECK("a helper of another protocol is refused, and setup says which each side speaks",
              wait_for(want, 3000) && !wait_for("CAPTURING", 200));
        pump(300);
        CHECK("and it is not left running", no_child());
        app_stop();
        unlink(script);
    }
}

static int timers(void)
{
    int n = 0;
    lv_timer_t *t = lv_timer_get_next(NULL);

    while (t) {
        n++;
        t = lv_timer_get_next(t);
    }
    return n;
}

static void cycles(void)
{
    int t_before;
    uint32_t c_before;
    size_t heap_before;
    int i;
    int ok = 1;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:500:1", 1);
    app_start();
    app_stop();
    t_before = timers();
    c_before = lv_obj_get_child_count(g_content);
    heap_before = mallinfo2().uordblks;
    for (i = 0; i < 20; i++) {
        app_start();
        tap("START CAPTURE");
        ok = ok && wait_for("CAPTURING", 3500);
        pump(100);
        app_stop();
    }
    CHECK("twenty opens, captures and closes", ok);
    CHECK("leave no helper, no timer and no object (I4)",
          no_child() && timers() == t_before && lv_obj_get_child_count(g_content) == c_before);
    printf("     heap %+ld bytes over 20 cycles\n", (long)mallinfo2().uordblks - (long)heap_before);
    CHECK("and no heap growth beyond one screen", (long)mallinfo2().uordblks - (long)heap_before < 1024 * 1024);
}

/* The model has a packet other than not_seq (the inspector need not be shown). */
static bool wait_model_packet(uint32_t not_seq, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        const struct psk_model *m = app()->model;

        if (m->have_pkt && m->pkt.head.seq != not_seq) {
            return true;
        }
        pump(20);
    }
    return false;
}

/* Findings (M7), and the keys and the two shapes (M9). */
static void m7_m9(bool portrait)
{
    struct psk_app *a;
    lv_area_t la;
    lv_area_t lb;
    uint32_t seq;
    unsigned i;
    int n;
    int ok;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:2000:1", 1);
    app_start();
    a = app();
    CHECK("no key starts a capture (ADR-016 rule 1)",
          !psk_key(a, LV_KEY_ENTER) && !psk_key(a, ' ') && !psk_key(a, 's') && (pump(300), no_child()));
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(5600); /* a SYN is unanswered after 3 s, a DNS query after 5 s */

    /* The shape. */
    if (portrait) {
        CHECK("tall: the shell's header above, no back slab, four tabs (LIVE, PORT, NETWORK, PACKETS), the bar at the foot",
              !a->wide && lv_obj_has_flag(psk_app_part(app_priv, "back"), LV_OBJ_FLAG_HIDDEN) && shown("NETWORK") &&
                  shown("PORT") && !shown("INSPECT") && lv_obj_get_parent(a->bar) == a->frame);
    } else {
        lv_obj_get_coords(psk_app_part(app_priv, "traffic"), &la);
        lv_obj_get_coords(psk_app_part(app_priv, "protocols"), &lb);
        CHECK("wide: a top row of its own with a back slab, LIVE, PORT, NETWORK and PACKETS, the state and the buttons",
              a->wide && target_ok(psk_app_part(app_priv, "back"), PSK_TOP_H_WIDE, "back") && !shown("INSPECT") && shown("NETWORK") &&
                  shown("PORT") &&
                  lv_obj_get_parent(a->bar) == a->top && lv_obj_get_parent(a->chip) != NULL &&
                  lv_obj_get_parent(lv_obj_get_parent(a->chip)) == a->top && shown("CAPTURING"));
        CHECK("wide: LIVE in two columns, the graph beside the protocols", la.x2 < lb.x1 && la.y1 == lb.y1);
        lv_obj_get_coords(a->top, &la);
        CHECK("wide: the top row is at the display's top edge, clear of its corners",
              la.y1 < 16 && pos_display_rect_is_safe(pocketui_display_geometry(), la.x1 + a->top_inset_l, la.y1,
                                                     la.x2 - a->top_inset_r, la.y2));
        printf("     top row %d,%d-%d,%d insets %d %d\n", (int)la.x1, (int)la.y1, (int)la.x2, (int)la.y2,
               (int)a->top_inset_l, (int)a->top_inset_r);
    }

    /* SIGNALS on LIVE. */
    ok = shown(portrait ? "SIGNALS · TAP TO LIST" : "NEEDS A LOOK") != NULL;
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        char want[24];
        char part[8];
        lv_obj_t *cell;

        snprintf(part, sizeof(part), "sig%u", i);
        cell = psk_app_part(app_priv, part);

        if (!portrait && a->model->c.sig[i] == 0) {
            /* wide: a finding not counted has no row (DS §59.18) */
            ok = ok && cell && lv_obj_has_flag(cell, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        if (!portrait) {
            lv_obj_scroll_to_view_recursive(cell, LV_ANIM_OFF);
            pump(20);
        }
        psk_fmt_count(a->model->c.sig[i], want, sizeof(want));
        ok = ok && a->model->c.sig[i] > 0 && cell && containing_in(cell, psk_signal_word(i)) &&
             target_ok(cell, 56, psk_signal_word(i)) && strcmp(lv_label_get_text(a->sig_val[i]), want) == 0;
        if (!(a->model->c.sig[i] > 0)) {
            printf("     %s: none counted\n", psk_signal_word(i));
        }
    }
    CHECK("SIGNALS: six findings, each counted and a full target", ok);
    CHECK("nothing in SIGNALS is clipped, overlapping or broken across lines", audit_page() + dots_wrapped(app_body) == 0);
    shot("m7-signals");
    if (portrait) {
        /* Unit B, 2026-11-18: at Large the tall shape cut NO DNS REPLY to
         * "NO DNS ...". Every word whole, wrapped if need be, the cells even. */
        int32_t h0 = 0;

        pos_theme_select_text_size(POS_TEXT_SIZE_LARGE);
        pump(500);
        lv_obj_update_layout(app_body);
        ok = a->sig_words_wrap;
        for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
            lv_obj_t *w = a->sig_word[i];
            int32_t h = lv_obj_get_height(a->sig_cell[i]);

            h0 = i == 0 ? h : h0;
            if (strcmp(lv_label_get_text(w), psk_signal_word(i)) != 0 || h != h0) {
                printf("     Large: '%s' (want '%s'), cell %d px high (first %d)\n", lv_label_get_text(w),
                       psk_signal_word(i), (int)h, (int)h0);
                ok = 0;
            }
        }
        lv_obj_scroll_to_view_recursive(a->sig_cell[0], LV_ANIM_OFF);
        pump(60);
        CHECK("tall, Large: every finding's word whole, wrapped where it must be, the six cells one height",
              ok && audit_page() == 0);
        shot("m11-signals-large");
        pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
        pump(500);
        ok = !a->sig_words_wrap;
        for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
            lv_obj_t *w = a->sig_word[i];

            ok = ok && strcmp(lv_label_get_text(w), psk_signal_word(i)) == 0 &&
                 lv_label_get_long_mode(w) == LV_LABEL_LONG_DOT;
        }
        CHECK("and back at Small, one line each", ok && dots_wrapped(app_body) == 0);

        /* Not left to the next packet, which a quiet capture may never
         * send. The helper is stopped, so nothing new arrives to paint and
         * only what is checked here can make a fit. The text size itself
         * asks for the fit, ... */
        uint64_t seen_quiet;

        /* Never kill(-1, ...): a helper already reaped has no pid. */
        CHECK("the capture helper is running, to be paused", a->session->pid > 0);
        if (a->session->pid > 0) {
            kill(a->session->pid, SIGSTOP);
        }
        pump(400);
        seen_quiet = a->model->c.seen;
        ok = !a->fit_due;
        pos_theme_select_text_size(POS_TEXT_SIZE_LARGE);
        CHECK("Large chosen with LIVE shown: the text size itself asks for LIVE's fit", ok && a->fit_due);
        pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
        pump(500);
        /* ... and one asked for while another tab is shown waits until LIVE
         * is seen, and is made in the first poll after. */
        psk_select_tab(a, PSK_TAB_PACKETS);
        pump(200);
        pos_theme_select_text_size(POS_TEXT_SIZE_LARGE);
        pump(300);
        ok = a->fit_due && !a->sig_words_wrap; /* LIVE hidden: not measured there */
        CHECK("Large chosen on another tab: LIVE's fit waits until it is seen", ok);
        psk_select_tab(a, PSK_TAB_LIVE);
        pump(60);
        ok = !a->fit_due && a->sig_words_wrap;
        for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
            lv_obj_t *w = a->sig_word[i];

            ok = ok && strcmp(lv_label_get_text(w), psk_signal_word(i)) == 0;
        }
        CHECK("and made as LIVE comes back: every word whole, without waiting for traffic", ok);
        pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
        pump(500);
        CHECK("Small again: one line each", !a->sig_words_wrap && dots_wrapped(app_body) == 0);
        /* A fit a change asked for while another tab is shown (a capture
         * that ends there says so once): kept for when LIVE is seen. */
        psk_select_tab(a, PSK_TAB_PACKETS);
        pump(200);
        a->fit_due = false;
        psk_live_fit(a);
        ok = a->fit_due;
        psk_select_tab(a, PSK_TAB_LIVE);
        pump(60);
        CHECK("a fit asked for on another tab is kept, and made once LIVE is seen", ok && !a->fit_due);
        CHECK("all of it on a quiet capture: nothing new arrived meanwhile", a->model->c.seen == seen_quiet);
        if (a->session->pid > 0) {
            kill(a->session->pid, SIGCONT);
        }
        pump(300);
    }

    /* A finding is the way to its packets. */
    tap_obj(psk_app_part(app_priv, "sig1"));
    pump(700);
    n = rows_shown(NULL, 0);
    ok = n > 0;
    for (i = 0; (int)i < n; i++) {
        ok = ok && strncmp(lv_label_get_text(a->lrow[i].info), "! ", 2) == 0 &&
             strstr(lv_label_get_text(a->lrow[i].info), "RST") != NULL;
    }
    CHECK("a tap on TCP RST lists the resets, each marked with its `!`",
          ok && a->cur == PSK_TAB_PACKETS && a->sigmask == PPC_SIG_RST && shown("RESETS") &&
              containing_in(app_body, " OF ") != NULL);
    shot("m7-resets");
    tap_obj(psk_app_part(app_priv, "filter"));
    pump(100);
    CHECK("the filter sheet names the finding", shown("Filter packets") && shown("RESETS") && shown("Findings"));
    tap("Findings");
    CHECK("and a tap changes it", shown("DNS FAILURES") != NULL);
    tap("CLEAR ALL");
    tap("SHOW");
    pump(1800);
    CHECK("every packet again, and the rail is marked where the findings are",
          a->sigmask == 0 && shown("ALL PROTOCOLS") && a->model->marks_view == a->view_id &&
              a->model->marks_buckets > 0 && a->model->marks_mask != 0);
    shot("m7-rail");

    /* The inspector says what the finding is, under its layer. */
    psk_show_signal(a, 0);
    pump(700);
    tap_obj(psk_app_part(app_priv, "row0"));
    CHECK("a retransmission opens with its finding beside its class",
          wait_packet(0, 1500) && (a->model->pkt.head.signal & PPC_SIG_RETRANS) &&
              containing_in(psk_app_part(app_priv, "inspect"), "! RETRANSMISSION") != NULL);
    ok = 0;
    for (i = 0; i < PSK_LAYERS; i++) {
        lv_obj_t *f = a->layer[i].finding;

        if (f && !lv_obj_has_flag(f, LV_OBJ_FLAG_HIDDEN) && strstr(lv_label_get_text(f), "! RETRANSMISSION") &&
            strcmp(a->model->pkt.layer[i].name, "TCP") == 0 && a->layer_open[i]) {
            ok = 1;
        }
    }
    CHECK("and the sentence under its TCP layer, which is open", ok);
    shot("m7-inspect");
    if (!portrait) {
        lv_obj_get_coords(psk_app_part(app_priv, "list"), &la);
        lv_obj_get_coords(psk_app_part(app_priv, "inspect"), &lb);
        CHECK("wide: the list and the inspector side by side, on PACKETS",
              a->cur == PSK_TAB_PACKETS && la.x2 < lb.x1 && !lv_obj_has_flag(a->page[PSK_TAB_INSPECT], LV_OBJ_FLAG_HIDDEN) &&
                  !lv_obj_has_flag(a->page[PSK_TAB_PACKETS], LV_OBJ_FLAG_HIDDEN));
        lv_obj_get_coords(a->lrow[0].info, &la);
        lv_obj_get_coords(a->lrow[0].len, &lb);
        CHECK("wide: a row is one line, the sentence after the length", la.x1 > lb.x2 && la.y1 == lb.y1);
    }
    psk_set_view(a, PPC_CLASSES_ALL, "", 0, false);
    pump(600);

    /* The DNS and TCP diagnosis (M11.1). */
    psk_select_tab(a, PSK_TAB_LIVE);
    pump(1200);
    ok = a->model->have_diag && a->model->d.dns_answered > 0 && a->model->d.tcp_connected > 0;
    for (i = 0; i < PSK_DIAG_KINDS; i++) {
        lv_obj_t *r = psk_app_part(app_priv, i == 0 ? "diag0" : "diag1");

        if (r) {
            lv_obj_scroll_to_view_recursive(r, LV_ANIM_OFF); /* tall: LIVE scrolls to it */
            pump(60);
        }
        char sum[96];
        unsigned sev = psk_diag_summary(a->model, i, sum, sizeof(sum));
        const char *word = psk_sev_word(sev); /* audit M10: NO FINDINGS or NOT SEEN, never OK */
        int good;

        /* A dots-mode label cuts its own text: the line is read from the
         * model, its start from the label. */
        good = r && target_ok(r, 56, i == 0 ? "DNS diagnosis" : "TCP diagnosis") &&
               strstr(sum, i == 0 ? " ANSWERED" : " CONNECTED") && strstr(sum, " MS") &&
               strncmp(lv_label_get_text(a->diag_text[i]), sum, 8) == 0 &&
               containing_in(r, i == 0 ? "DNS" : "TCP") && strcmp(lv_label_get_text(a->diag_sev[i]), word) == 0;
        if (!good) {
            printf("     %s: '%s' / '%s' / '%s'\n", i == 0 ? "DNS" : "TCP", sum, lv_label_get_text(a->diag_text[i]),
                   lv_label_get_text(a->diag_sev[i]));
        }
        ok = ok && good;
    }
    CHECK("SIGNALS: a DNS and a TCP line, each answered or connected, timed, with its severity", ok);
    CHECK("the DNS line says CHECK: queries went unanswered", containing_in(psk_app_part(app_priv, "diag0"), "! CHECK") &&
                                                                  a->model->c.sig[5] > 0);
    CHECK("nothing in SIGNALS is clipped with the diagnosis either", audit_page() + dots_wrapped(app_body) == 0);
    shot("m11-signals");

    tap_obj(psk_app_part(app_priv, "diag0"));
    pump(100);
    ok = psk_dsheet_shown(a) && shown("DNS diagnosis") && containing_in(a->dsheet, "QUERIES ANSWERED") &&
         containing_in(a->dsheet, "NAME NOT FOUND (NXDOMAIN)") && containing_in(a->dsheet, "! ") &&
         containing_in(a->dsheet, "NOT ANSWERED WITHIN 5 S") && containing_in(a->dsheet, "Not proof of a DNS failure") &&
         containing_in(a->dsheet, "heuristics, not proof") && containing_in(a->dsheet, "OPEN") &&
         containing_in(a->dsheet, "LIST");
    CHECK("a tap on DNS opens its diagnosis: answered and timed, NXDOMAIN, unanswered not called a failure", ok);
    CHECK("nothing in the DNS diagnosis is clipped or broken", dots_wrapped(a->dsheet) == 0);
    shot("m11-dns-sheet");
    tap_obj(containing_in(a->dsheet, "NOT ANSWERED WITHIN 5 S"));
    pump(300);
    wait_rows(1500);
    ok = !psk_dsheet_shown(a) && a->cur == PSK_TAB_PACKETS && a->sigmask == PPC_SIG_DNS_NOREPLY &&
         containing_in(app_body, "UNANSWERED DNS") && rows_shown(NULL, 0) > 0;
    if (!ok) {
        printf("     sheet %d tab %d mask %x words %d rows %d\n", psk_dsheet_shown(a), (int)a->cur, a->sigmask,
               containing_in(app_body, "UNANSWERED DNS QUERIES") != NULL, rows_shown(NULL, 0));
    }
    CHECK("its unanswered line lists the unanswered queries", ok);
    shot("m11-noreply-list");
    seq = a->insp_shown; /* the retransmission inspected above */
    tap_obj(psk_app_part(app_priv, "row0"));
    CHECK("an unanswered query says so, and that it is not proof of a failure",
          wait_packet(seq, 1500) && (a->model->pkt.head.signal & PPC_SIG_DNS_NOREPLY) &&
              containing_in(psk_app_part(app_priv, "inspect"), "! DNS QUERY NOT ANSWERED WITHIN 5 S") &&
              containing_in(psk_app_part(app_priv, "inspect"), "NOT PROOF OF A DNS FAILURE"));
    shot("m11-inspect-noreply");

    psk_set_view_diag(a, PPC_CLASSES_ALL, "", 0, false, 0, PPC_DIAG_DNS_ANSWER);
    psk_select_tab(a, PSK_TAB_PACKETS);
    pump(300);
    wait_rows(1500);
    seq = a->insp_shown;
    tap_obj(psk_app_part(app_priv, "row0"));
    CHECK("a DNS answer names its query and how long it took",
          a->diagf == PPC_DIAG_DNS_ANSWER && wait_packet(seq, 1500) &&
              containing_in(psk_app_part(app_priv, "inspect"), "ANSWER TO #") &&
              containing_in(psk_app_part(app_priv, "inspect"), " MS AFTER IT"));
    shot("m11-inspect-answer");

    psk_select_tab(a, PSK_TAB_LIVE);
    pump(100);
    tap_obj(psk_app_part(app_priv, "diag1"));
    pump(100);
    ok = psk_dsheet_shown(a) && shown("TCP diagnosis") && containing_in(a->dsheet, "CONNECTIONS OPENED") &&
         containing_in(a->dsheet, "REFUSED") && containing_in(a->dsheet, "Not a network fault") &&
         containing_in(a->dsheet, "RETRANSMISSIONS") && containing_in(a->dsheet, "SYN NOT ANSWERED");
    CHECK("a tap on TCP opens its diagnosis: connections and their time, refusals not called faults", ok);
    CHECK("nothing in the TCP diagnosis is clipped or broken", dots_wrapped(a->dsheet) == 0);
    shot("m11-tcp-sheet");
    CHECK("Back closes the diagnosis", app_packetshark.back(app_priv) == 1 && !psk_dsheet_shown(a));
    tap_obj(psk_app_part(app_priv, "diag1"));
    pump(100);
    tap_obj(containing_in(a->dsheet, " REFUSED"));
    pump(300);
    wait_rows(1500);
    n = rows_shown(NULL, 0);
    ok = n > 0;
    for (i = 0; (int)i < n; i++) {
        ok = ok && strstr(lv_label_get_text(a->lrow[i].info), "RST") != NULL;
    }
    CHECK("its refusals line lists the refused connections, each a reset",
          ok && a->cur == PSK_TAB_PACKETS && a->diagf == PPC_DIAG_TCP_REFUSED && a->sigmask == 0 &&
              shown("REFUSED CONNECTIONS"));
    shot("m11-refused");
    seq = a->insp_shown;
    tap_obj(psk_app_part(app_priv, "row0"));
    CHECK("a refusal says what it answered and that it is not a network fault",
          wait_packet(seq, 1500) && containing_in(psk_app_part(app_priv, "inspect"), "CONNECTION REFUSED") &&
              containing_in(psk_app_part(app_priv, "inspect"), "NOT A NETWORK FAULT"));
    shot("m11-inspect-refused");
    psk_select_tab(a, PSK_TAB_PACKETS);
    pump(100);
    tap_obj(psk_app_part(app_priv, "filter"));
    pump(100);
    CHECK("the filter sheet names the diagnosis, and the Findings row lets it go",
          shown("REFUSED CONNECTIONS") != NULL && (tap("Findings"), a->fs_diagv == 0 && shown("ANY PACKET") != NULL));
    tap("CANCEL");
    psk_select_tab(a, PSK_TAB_LIVE);
    pump(100);
    tap_obj(psk_app_part(app_priv, "diag1"));
    pump(100);
    seq = a->insp_shown;
    {
        /* The capture runs on: a slower handshake can come between the tap
         * and the answer, so the one that was the slowest at the tap counts. */
        uint32_t slowest = a->model->d.tcp_hs_max_seq;
        bool came;

        tap_obj(containing_in(a->dsheet, "CONNECTIONS OPENED"));
        came = wait_packet(seq, 1500);
        ok = came && (a->model->pkt.head.seq == slowest || a->model->pkt.head.seq == a->model->d.tcp_hs_max_seq);
        if (!ok || slowest != a->model->d.tcp_hs_max_seq) {
            printf("     slowest handshake: #%u at the tap, #%u now, #%u opened, #%u before, came %d\n", (unsigned)slowest,
                   (unsigned)a->model->d.tcp_hs_max_seq, (unsigned)a->model->pkt.head.seq, (unsigned)seq, came);
        }
        CHECK("the summary opens the slowest handshake, which says how long it took",
              ok && containing_in(psk_app_part(app_priv, "inspect"), "HANDSHAKE COMPLETE") &&
                  containing_in(psk_app_part(app_priv, "inspect"), " AFTER SYN #"));
    }
    shot("m11-inspect-handshake");
    psk_set_view(a, PPC_CLASSES_ALL, "", 0, false);
    pump(600);

    /* Keys (M9), in the tabs' order on the screen (R4, PORT, FLOW: LIVE,
     * PORT, NETWORK, FLOWS, PACKETS). */
    psk_key(a, '1');
    CHECK("key 1: LIVE", a->cur == PSK_TAB_LIVE);
    psk_key(a, '2');
    pump(200);
    CHECK("key 2: PORT, the tabs' order on the screen (PORT)", a->cur == PSK_TAB_PORT && psk_port_shown(a));
    psk_key(a, LV_KEY_NEXT);
    CHECK("Tab from PORT: NETWORK (PORT)", a->cur == PSK_TAB_NETWORK && psk_net_shown(a));
    psk_key(a, LV_KEY_NEXT);
    CHECK("Tab from NETWORK: FLOWS (FLOW)", a->cur == PSK_TAB_FLOWS && psk_flows_shown(a));
    psk_key(a, LV_KEY_NEXT);
    CHECK("Tab from FLOWS: PACKETS (R4, FLOW)", a->cur == PSK_TAB_PACKETS);
    psk_key(a, '3');
    pump(200);
    CHECK("key 3: NETWORK (PORT)", a->cur == PSK_TAB_NETWORK && psk_net_shown(a));
    psk_key(a, '4');
    pump(200);
    CHECK("key 4: FLOWS (FLOW)", a->cur == PSK_TAB_FLOWS && psk_flows_shown(a));
    psk_key(a, '1');
    psk_key(a, '5');
    pump(600);
    CHECK("key 5: PACKETS (FLOW)", a->cur == PSK_TAB_PACKETS);
    a->insp_seq = 0;
    a->model->have_pkt = false;
    psk_key(a, LV_KEY_DOWN);
    CHECK("Down: the first packet shown is selected, the tab stays",
          wait_model_packet(0, 1500) && a->cur == PSK_TAB_PACKETS && a->sel_seq == a->model->pkt.head.seq);
    seq = a->model->pkt.head.seq;
    psk_key(a, LV_KEY_DOWN);
    CHECK("Down again: the next packet of the list", wait_model_packet(seq, 1500) && a->model->pkt.head.seq > seq);
    psk_key(a, LV_KEY_UP);
    CHECK("Up: back to the one before",
          wait_model_packet(a->model->pkt.head.seq, 1500) && a->model->pkt.head.seq == seq);
    psk_key(a, LV_KEY_ENTER);
    CHECK("Enter: the packet in INSPECT", psk_inspect_visible(a) && (a->wide || a->cur == PSK_TAB_INSPECT));
    psk_key(a, LV_KEY_RIGHT);
    CHECK("Right: the next packet", wait_packet(seq, 1500) && a->model->pkt.head.seq > seq);
    if (!a->wide) {
        psk_key(a, LV_KEY_DOWN);
        CHECK("Down in INSPECT: a field is selected", a->insp_field >= 0);
    }
    psk_key(a, 'p');
    pump(300);
    CHECK("P: pinned", (a->model->pkt.head.flags & PPC_ROWF_PINNED) != 0);
    psk_key(a, 'f');
    CHECK("F: the filter sheet, and no key answers a sheet but Esc",
          shown("Filter packets") && !psk_key(a, ' ') && !psk_key(a, LV_KEY_ENTER) && shown("Filter packets"));
    psk_key(a, LV_KEY_ESC);
    pump(100);
    CHECK("Esc closes it", !shown("Filter packets"));
    psk_key(a, ' ');
    CHECK("Space: HOLD", wait_for("RESUME", 2000) && a->model->state == PPC_STATE_HOLD);
    psk_key(a, ' ');
    pump(400);
    CHECK("Space again: capturing", a->model->state == PPC_STATE_CAPTURING);
    psk_key(a, 'S');
    pump(500);
    CHECK("S: stopped", a->model->state == PPC_STATE_STOPPED);
    psk_key(a, '1');
    g_home = 0;
    if (a->wide) {
        tap_obj(psk_app_part(app_priv, "back"));
        pump(100);
        CHECK("wide: the back slab is Back: it asks before leaving a capture",
              shown("Leave PacketShark?") && g_home == 0);
        psk_key(a, LV_KEY_ESC);
        pump(100);
    }
    psk_key(a, LV_KEY_ESC);
    pump(100);
    CHECK("Esc at the top level asks before leaving a capture", shown("Leave PacketShark?") && g_home == 0);
    tap("STAY");
    app_stop();
    CHECK("closing leaves no helper", no_child());
}

/* ---- H6: the wide back slab's reach --------------------------------------------------------- *
 *
 * The finger test on Unit A (2026-11-26) found the wide shape's back slab,
 * drawn 72 x 56 then, 72 x 72 now, against the display's top edge beside its rounded corner,
 * hard to hit. An invisible target over it answers PSK_TOP_REACH around it:
 * into the gap before LIVE, toward the side and down over the page's top
 * padding. Pinned with real taps, on the reference panel and on Unit A's
 * landscape (rotation 270, 50 px top corners), at every text size; with
 * every label whole (5920f5a4 took the reach from the pages' padding and
 * the page's edge cut LIVE's panel titles on Unit A); the tall shape as it
 * was. Run alone with PACKETSHARK_ONLY=back. */

static void tap_point(int32_t x, int32_t y)
{
    finger_point.x = x;
    finger_point.y = y;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(40);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(80);
}

/* Whether a tap at x, y is Back: on setup, with nothing captured, Back
 * leaves the app and the shell goes home. The poll answers the slab, after
 * the event. */
static bool back_at(int32_t x, int32_t y)
{
    int before = g_home;

    tap_point(x, y);
    pump(60);
    return g_home != before;
}

/* Where a label's text is inked: its content box, from the top of its
 * tallest letter on the first line down. A line's box has room above the
 * capitals: the panel titles' boxes reach 1 to 4 px past the page's top on
 * master, where Unit A shows them whole. */
static void ink_area(lv_obj_t *lb, lv_area_t *ink)
{
    const lv_font_t *f = lv_obj_get_style_text_font(lb, LV_PART_MAIN);
    const char *s = lv_label_get_text(lb);
    int32_t top = INT32_MAX;

    lv_obj_get_content_coords(lb, ink);
    /* As lv_draw_label places a letter: its top is the line's top plus
     * (line_height - base_line) - box_h - ofs_y. The first line's letters;
     * a byte beyond ASCII (the middle dot, an arrow) never stands taller. */
    for (; f && *s && *s != '\n'; s++) {
        lv_font_glyph_dsc_t g;

        if ((unsigned char)*s > ' ' && (unsigned char)*s < 0x80 &&
            lv_font_get_glyph_dsc(f, &g, (uint32_t)(unsigned char)*s, 0) && g.box_h > 0) {
            top = LV_MIN(top, f->line_height - f->base_line - (int32_t)g.box_h - g.ofs_y);
        }
    }
    if (top != INT32_MAX && top > 0) {
        ink->y1 += top;
    }
}

/* Labels cut by a box around them. LVGL draws a child inside its parent's
 * area, or inside the parent's extended draw area where the parent lets its
 * children out (OVERFLOW_VISIBLE), at every level up. The audit sees a label
 * cut by its own box; this sees its ink cut by an ancestor, as LIVE's panel
 * titles were at 5920f5a4: the page's top edge took their upper half on
 * Unit A. A scrollable ancestor's foot is where its content scrolls on, so
 * a label past it is not cut, and neither is it at the boxes around that
 * ancestor; the pages are at their top when this is asked. Counts the
 * labels under obj, up to stop, printing the first few. */
static int cut_labels(lv_obj_t *obj, lv_obj_t *stop, const char *where)
{
    static int printed;
    int n = 0;
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    if (lv_obj_check_type(obj, &lv_label_class) && lv_label_get_text(obj)[0]) {
        lv_area_t l;
        lv_obj_t *p;
        bool scrolled_on = false;

        ink_area(obj, &l);
        for (p = lv_obj_get_parent(obj); p; p = lv_obj_get_parent(p)) {
            lv_area_t c;
            bool scrolls = lv_obj_has_flag(p, LV_OBJ_FLAG_SCROLLABLE);

            lv_obj_get_coords(p, &c);
            if (lv_obj_has_flag(p, LV_OBJ_FLAG_OVERFLOW_VISIBLE)) {
                int32_t e = lv_obj_get_ext_draw_size(p);

                c.x1 -= e;
                c.y1 -= e;
                c.x2 += e;
                c.y2 += e;
            }
            if (l.y1 < c.y1 || l.x1 < c.x1 || l.x2 > c.x2 || (!scrolled_on && !scrolls && l.y2 > c.y2)) {
                if (printed++ < 8) {
                    printf("     %s: '%.40s' inked at %d,%d-%d,%d, cut by an ancestor at %d,%d-%d,%d\n", where,
                           lv_label_get_text(obj), (int)l.x1, (int)l.y1, (int)l.x2, (int)l.y2, (int)c.x1, (int)c.y1,
                           (int)c.x2, (int)c.y2);
                }
                n++;
                break;
            }
            if (scrolls && l.y2 > c.y2) {
                scrolled_on = true;
            }
            if (p == stop) {
                break;
            }
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n += cut_labels(lv_obj_get_child(obj, i), stop, where);
    }
    return n;
}

/* The labels of what the frame shows now, its pages at their top. */
static int cut_on_screen(struct psk_app *a, const char *where)
{
    int i;

    for (i = 0; i < PSK_TAB_COUNT; i++) {
        lv_obj_scroll_to_y(a->page[i], 0, LV_ANIM_OFF);
    }
    lv_obj_scroll_to_y(a->nv_page, 0, LV_ANIM_OFF);
    lv_obj_scroll_to_y(a->ev_page, 0, LV_ANIM_OFF);
    lv_obj_update_layout(a->frame);
    return cut_labels(a->frame, a->frame, where);
}

/* Where the content of a page starts. */
static int32_t content_top(lv_obj_t *page)
{
    lv_area_t c;

    lv_obj_get_content_coords(page, &c);
    return c.y1;
}

static void back_reach_wide(const char *panel)
{
    const struct pos_display_geometry *g = pocketui_display_geometry();
    struct psk_app *a;
    char what[160];
    int bad_drawn = 0;
    int bad_reach = 0;
    int bad_taps = 0;
    int bad_past = 0;
    int bad_press = 0;
    int bad_cut = 0;
    int i;

    setenv("POCKETOS_CAPTURE_SOURCE", "", 1);
    g_link = 1;
    app_start();
    a = app();
    for (i = 0; i < POS_TEXT_SIZE_COUNT; i++) {
        lv_area_t s;
        lv_area_t t;
        lv_area_t live;
        lv_area_t r;
        int32_t page_top;
        int32_t mx;
        int32_t my;

        pos_theme_select_text_size((enum pos_text_size)i);
        pump(80);
        lv_obj_update_layout(a->frame);
        lv_obj_get_coords(a->back, &s);
        lv_obj_get_coords(a->top, &t);
        lv_obj_get_coords(a->tab[PSK_TAB_LIVE], &live);
        page_top = content_top(a->page[PSK_TAB_LIVE]);
        /* Where a finger finds Back: its target over the row (psk_edge.c). */
        lv_obj_get_coords(a->edge.hit[0], &r);
        r.x1 = LV_MAX(r.x1, 0);
        r.y1 = LV_MAX(r.y1, 0);
        r.x2 = LV_MIN(r.x2, g->width - 1);
        r.y2 = LV_MIN(r.y2, g->height - 1);
        mx = s.x1 + lv_area_get_width(&s) / 2;
        my = s.y1 + lv_area_get_height(&s) / 2;
        printf("     %s, %s: slab %d,%d-%d,%d, reach %d,%d-%d,%d (%dx%d), LIVE from x %d, LIVE's content from y %d\n",
               panel, pos_text_size_name((enum pos_text_size)i), (int)s.x1, (int)s.y1, (int)s.x2, (int)s.y2,
               (int)r.x1, (int)r.y1, (int)r.x2, (int)r.y2, (int)lv_area_get_width(&r), (int)lv_area_get_height(&r),
               (int)live.x1, (int)page_top);

        /* 72 wide and the row's height, at the display's top edge, clear of the corner. */
        if (!(a->wide && lv_area_get_width(&s) == 72 && lv_area_get_height(&s) == PSK_TOP_H_WIDE && s.y1 == t.y1 &&
              t.y1 <= 0 && target_ok(a->back, PSK_TOP_H_WIDE, "back"))) {
            bad_drawn++;
        }
        /* From the glass itself, the display's corner in it, to the middle of
         * the gap before LIVE and PSK_TOP_REACH under the row; short of
         * LIVE, and above where the page under it shows anything. */
        if (!(r.x1 == 0 && r.y1 == 0 && r.x2 > s.x2 && r.y2 == s.y2 + PSK_TOP_REACH && r.x2 < live.x1 &&
              r.y2 < page_top)) {
            bad_reach++;
        }
        /* Real taps: the middle, and the reach's edges away from the corner. */
        if (!(back_at(mx, my) && back_at(mx, r.y2) && back_at(r.x2, my) && back_at(r.x2, r.y2) &&
              back_at(r.x1, r.y2))) {
            bad_taps++;
        }
        /* And no further: under it, past it toward LIVE, past its side, and
         * LIVE itself. */
        if (back_at(mx, r.y2 + 1) || back_at(r.x2 + 1, r.y2) || back_at(live.x1 + 4, my)) {
            bad_past++;
        }
        /* A finger on the reach's far corner presses the slab, as on the
         * slab itself, and lets it go. */
        finger_point.x = r.x2;
        finger_point.y = r.y2;
        finger_state = LV_INDEV_STATE_PRESSED;
        pump(40);
        if (!lv_obj_has_state(a->back, LV_STATE_PRESSED)) {
            bad_press++;
        }
        finger_state = LV_INDEV_STATE_RELEASED;
        pump(140);
        if (lv_obj_has_state(a->back, LV_STATE_PRESSED)) {
            bad_press++;
        }
        /* Setup's panel titles (INTERFACE, PRIVACY, ...) whole: no box around
         * them cuts them. */
        snprintf(what, sizeof(what), "%s, setup, %s", panel, pos_text_size_name((enum pos_text_size)i));
        bad_cut += cut_on_screen(a, what);
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(80);
    snprintf(what, sizeof(what), "wide, %s, every text size: the back slab drawn 72 x 92 at the top edge, "
             "clear of the corner", panel);
    CHECK(what, bad_drawn == 0);
    snprintf(what, sizeof(what), "wide, %s, every text size: its reach from the glass's corner to the middle "
             "of the gap before LIVE, under no other control", panel);
    CHECK(what, bad_reach == 0);
    snprintf(what, sizeof(what), "wide, %s, every text size: a tap anywhere in the reach is Back", panel);
    CHECK(what, bad_taps == 0);
    snprintf(what, sizeof(what), "wide, %s, every text size: and a tap past it is not", panel);
    CHECK(what, bad_past == 0);
    snprintf(what, sizeof(what), "wide, %s, every text size: a finger on the reach shows the slab pressed", panel);
    CHECK(what, bad_press == 0);
    snprintf(what, sizeof(what), "wide, %s, every text size: setup's labels whole, its panel titles too (no box "
             "around them cuts them)", panel);
    CHECK(what, bad_cut == 0);
    app_stop();
}

/* With a capture on the screen: what the pages show starts where it did
 * under the row's controls (LIVE, the network overview, a mark's evidence
 * and PACKETS 12, INSPECT 14), and the reach's far
 * corner, right of the slab and under it, is Back from PACKETS, from a
 * mark's evidence and on LIVE. */
static void back_reach_capture(const char *panel)
{
    struct psk_app *a;
    lv_area_t s;
    lv_area_t t;
    int32_t under;
    int32_t at[5];
    int32_t fx;
    int32_t fy;
    char what[160];
    int home;
    int w;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:200:1", 1);
    app_start();
    a = app();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    lv_obj_update_layout(a->frame);
    lv_obj_get_coords(a->back, &s);
    lv_obj_get_coords(a->top, &t);
    under = t.y1 + PSK_TOP_H_WIDE;
    fx = s.x2 + 1;
    fy = s.y2 + PSK_TOP_REACH;

    at[0] = content_top(a->page[PSK_TAB_LIVE]);
    psk_key(a, '5'); /* PACKETS (R4, PORT, FLOW: the tabs' order) */
    pump(100);
    lv_obj_update_layout(a->frame);
    at[1] = a->cur == PSK_TAB_PACKETS ? content_top(a->page[PSK_TAB_PACKETS]) : -1;
    at[2] = a->cur == PSK_TAB_PACKETS ? content_top(a->page[PSK_TAB_INSPECT]) : -1;
    tap_point(fx, fy);
    snprintf(what, sizeof(what), "wide, %s, capturing: from PACKETS the reach is Back to LIVE", panel);
    CHECK(what, at[1] >= 0 && a->cur == PSK_TAB_LIVE);

    psk_net_show(a, true);
    pump(100);
    lv_obj_update_layout(a->frame);
    at[3] = psk_net_shown(a) ? content_top(a->nv_page) : -1;
    psk_net_show(a, false);
    pump(100);
    psk_key(a, 'm');
    for (w = 0; w < 60 && !psk_evp_shown(a); w++) {
        pump(50);
    }
    lv_obj_update_layout(a->frame);
    at[4] = psk_evp_shown(a) ? content_top(a->ev_page) : -1;
    tap_point(fx, fy);
    pump(60);
    snprintf(what, sizeof(what), "wide, %s, capturing: from a mark's evidence the reach is Back to LIVE", panel);
    CHECK(what, at[4] >= 0 && !psk_evp_shown(a) && a->cur == PSK_TAB_LIVE);
    home = g_home;
    tap_point(fx, fy);
    pump(60);
    snprintf(what, sizeof(what), "wide, %s, capturing: on LIVE the reach is Back: it asks before leaving", panel);
    CHECK(what, shown("Leave PacketShark?") && g_home == home);
    tap("STAY");

    if (!(at[0] == under + 12 && at[1] == under + 12 && at[2] == under + 14 && at[3] == under + 12 &&
          at[4] == under + 12)) {
        printf("     under the controls from y %d: LIVE %d, PACKETS %d, INSPECT %d, network %d, evidence %d\n",
               (int)under, (int)at[0], (int)at[1], (int)at[2], (int)at[3], (int)at[4]);
    }
    snprintf(what, sizeof(what), "wide, %s: every page starts clear of the row's reach, 12, 12, 14, 12 and 12 px "
             "under the row's controls", panel);
    CHECK(what, at[0] == under + 12 && at[1] == under + 12 && at[2] == under + 14 && at[3] == under + 12 &&
                    at[4] == under + 12);

    /* Every face at every text size: no label cut by a box around it (LIVE's
     * TRAFFIC and PROTOCOLS titles lost their upper half at 5920f5a4). */
    {
        int cut[4] = { 0, 0, 0, 0 };
        int k;

        for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
            const char *size = pos_text_size_name((enum pos_text_size)k);

            pos_theme_select_text_size((enum pos_text_size)k);
            pump(80);
            psk_key(a, '1');
            pump(100);
            snprintf(what, sizeof(what), "%s, LIVE capturing, %s", panel, size);
            cut[0] += a->cur == PSK_TAB_LIVE && !psk_evp_shown(a) && !psk_net_shown(a) ? cut_on_screen(a, what) : 1;
            psk_key(a, '5'); /* PACKETS (R4, PORT, FLOW) */
            pump(100);
            snprintf(what, sizeof(what), "%s, PACKETS and INSPECT, %s", panel, size);
            cut[1] += a->cur == PSK_TAB_PACKETS ? cut_on_screen(a, what) : 1;
            psk_net_show(a, true);
            pump(150);
            snprintf(what, sizeof(what), "%s, network overview, %s", panel, size);
            cut[2] += psk_net_shown(a) ? cut_on_screen(a, what) : 1;
            psk_net_show(a, false);
            psk_evp_show(a, true);
            pump(150);
            snprintf(what, sizeof(what), "%s, a mark's evidence, %s", panel, size);
            cut[3] += psk_evp_shown(a) ? cut_on_screen(a, what) : 1;
            psk_evp_show(a, false);
            pump(60);
        }
        pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
        pump(80);
        snprintf(what, sizeof(what), "wide, %s, every text size: LIVE's labels whole while capturing, TRAFFIC's and "
                 "PROTOCOLS' titles too", panel);
        CHECK(what, cut[0] == 0);
        snprintf(what, sizeof(what), "wide, %s, every text size: and PACKETS', INSPECT's, the network overview's "
                 "and a mark's evidence's", panel);
        CHECK(what, cut[1] == 0 && cut[2] == 0 && cut[3] == 0);
    }
    app_stop();
    CHECK("closing leaves no helper", no_child());
}

/* A tappable control, not the row's own, under the box r: its first. */
static lv_obj_t *control_under(lv_obj_t *obj, const lv_area_t *r, const struct psk_app *a)
{
    lv_area_t c;
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) || obj == a->top || obj == a->edge.box) {
        return NULL;
    }
    lv_obj_get_coords(obj, &c);
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) && lv_obj_get_event_count(obj) > 0 && c.x1 <= r->x2 &&
        c.x2 >= r->x1 && c.y1 <= r->y2 && c.y2 >= r->y1) {
        return obj;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *f = control_under(lv_obj_get_child(obj, (int32_t)i), r, a);

        if (f) {
            return f;
        }
    }
    return NULL;
}

/* The wide top row's targets on what shows now (DS §59.18): one for every
 * control of the row, side by side from the glass to the glass, each holding
 * its control and at least POCKETUI_TOUCH_MIN wide, none over the state's
 * chip, nothing of the page under their reach. */
static int edge_wrong(struct psk_app *a, const char *where)
{
    const struct pos_display_geometry *g = pocketui_display_geometry();
    lv_area_t reach = { 0, PSK_TOP_H_WIDE, g->width - 1, PSK_TOP_H_WIDE + PSK_TOP_REACH - 1 };
    lv_area_t chip;
    lv_obj_t *under;
    int32_t end = -1;
    int last = -1;
    int bad = 0;
    int i;

    pump(120); /* the poll places them */
    lv_obj_update_layout(app_body);
    lv_obj_get_coords(a->chip, &chip);
    for (i = 0; i < PSK_EDGES; i++) {
        lv_area_t h;
        lv_area_t c;

        if (!a->edge.ctl[i]) {
            bad += !lv_obj_has_flag(a->edge.hit[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_get_coords(a->edge.hit[i], &h);
        lv_obj_get_coords(a->edge.ctl[i], &c);
        if (lv_obj_has_flag(a->edge.hit[i], LV_OBJ_FLAG_HIDDEN) || h.x1 <= end || h.x1 > c.x1 || h.x2 < c.x2 ||
            h.y1 != 0 || h.y2 != reach.y2 || lv_area_get_width(&h) < POCKETUI_TOUCH_MIN ||
            (!lv_obj_has_flag(a->chip, LV_OBJ_FLAG_HIDDEN) && h.x1 <= chip.x2 && h.x2 >= chip.x1)) {
            printf("     %s: target %d at %d,%d-%d,%d for a control at %d-%d (the one before ends at %d, chip %d-%d)\n",
                   where, i, (int)h.x1, (int)h.y1, (int)h.x2, (int)h.y2, (int)c.x1, (int)c.x2, (int)end, (int)chip.x1,
                   (int)chip.x2);
            bad++;
        }
        if (last < 0 && h.x1 != 0) {
            bad++;
        }
        end = h.x2;
        last = i;
    }
    if (last < 7 || end != g->width - 1) {
        printf("     %s: the last target is %d, to x %d\n", where, last, (int)end);
        bad++;
    }
    under = control_under(a->frame, &reach, a);
    if (under) {
        lv_area_t c;

        lv_obj_get_coords(under, &c);
        printf("     %s: a control at %d,%d-%d,%d lies under the row's reach\n", where, (int)c.x1, (int)c.y1, (int)c.x2,
               (int)c.y2);
        bad++;
    }
    return bad;
}

/* The row's words that cannot be read on what is under them: Neon's button
 * ink is dark, and on Unit A (2026-12-25) the tabs' words, on no fill, were
 * not there to see. Every theme and mode; 3:1 as large text needs. */
static double luminance(lv_color_t c)
{
    double v[3] = { c.red / 255.0, c.green / 255.0, c.blue / 255.0 };
    int i;

    for (i = 0; i < 3; i++) {
        v[i] = v[i] * v[i]; /* near enough to sRGB's curve */
    }
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
}

static int unreadable(lv_obj_t *obj, const char *where)
{
    int n = 0;
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    /* A word: the chevrons are their themes' own, as on every screen. A
     * chip is a label with a fill of its own. */
    if (lv_obj_check_type(obj, &lv_label_class) && lv_label_get_text(obj)[0] > ' ') {
        lv_obj_t *p = obj;
        double a = luminance(lv_obj_get_style_text_color(obj, LV_PART_MAIN));
        double b;

        while (p && lv_obj_get_style_bg_opa(p, LV_PART_MAIN) < LV_OPA_50) {
            p = lv_obj_get_parent(p);
        }
        b = p ? luminance(lv_obj_get_style_bg_color(p, LV_PART_MAIN)) : luminance(pos_theme_color(POS_COLOR_BG));
        if ((LV_MAX(a, b) + 0.05) / (LV_MIN(a, b) + 0.05) < 3.0) {
            printf("     %s: '%s' cannot be read on what is under it\n", where, lv_label_get_text(obj));
            n++;
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n += unreadable(lv_obj_get_child(obj, (int32_t)i), where);
    }
    return n;
}

static int row_unreadable(void)
{
    char why[96];
    int bad = 0;
    int t;
    int m;

    for (t = 0; t < pos_theme_count(); t++) {
        for (m = 0; m < POS_MODE_COUNT; m++) {
            pos_theme_select(pos_theme_at(t)->id, pos_mode_name((enum pos_mode)m), why, sizeof(why));
            pump(40);
            snprintf(why, sizeof(why), "%s %s", pos_theme_at(t)->id, pos_mode_name((enum pos_mode)m));
            bad += unreadable(app()->top, why);
        }
    }
    pos_theme_select("doors", "normal", why, sizeof(why));
    pump(40);
    return bad;
}

static void edge_targets(const char *panel)
{
    const struct pos_display_geometry *g = pocketui_display_geometry();
    struct psk_app *a;
    char what[160];
    int bad = 0;
    int k;
    int t;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:200:1", 1);
    app_start();
    a = app();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
        pos_theme_select_text_size((enum pos_text_size)k);
        for (t = '1'; t <= '5'; t++) {
            psk_key(a, (uint32_t)t);
            pump(150);
            snprintf(what, sizeof(what), "%s, %s, tab %c", panel, pos_text_size_name((enum pos_text_size)k), t);
            bad += edge_wrong(a, what);
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    psk_key(a, '1');
    pump(200);
    snprintf(what, sizeof(what), "wide, %s, every tab and text size: the row's targets share it from glass to glass, "
             "none over the state or a control of the page", panel);
    CHECK(what, bad == 0);

    snprintf(what, sizeof(what), "wide, %s, every theme and display mode: every word of the row can be read", panel);
    CHECK(what, row_unreadable() == 0);
    pos_theme_select_text_size(POS_TEXT_SIZE_LARGE);
    pump(150);
    cJSON_Delete(remote_status());
    pump(300);
    snprintf(what, sizeof(what), "wide, %s, Large: that a companion is reading is said whole", panel);
    CHECK(what, containing_in(a->top, "COMPANION") && !containing_in(a->top, "..."));
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(150);

    /* The other corner, at the glass and under the row: STOP. A press shows
     * on the button and under the row; one let go elsewhere does nothing. */
    finger_point.x = g->width - 1;
    finger_point.y = PSK_TOP_H_WIDE + PSK_TOP_REACH - 1;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(40);
    bad = !lv_obj_has_state(a->btn[2], LV_STATE_PRESSED) || lv_obj_has_flag(a->edge.bar[PSK_EDGES - 1], LV_OBJ_FLAG_HIDDEN);
    finger_point.y = 400;
    pump(40);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(100);
    bad += lv_obj_has_state(a->btn[2], LV_STATE_PRESSED) || !lv_obj_has_flag(a->edge.bar[PSK_EDGES - 1], LV_OBJ_FLAG_HIDDEN);
    snprintf(what, sizeof(what), "wide, %s: a finger on the corner past STOP presses it and lights the bar under it; "
             "slid off, nothing is stopped", panel);
    CHECK(what, bad == 0 && a->model->state == PPC_STATE_CAPTURING);

    /* From HOLD onto STOP: neither. */
    {
        lv_area_t h;

        lv_obj_get_coords(a->btn[1], &h);
        finger_point.x = h.x2 - 10;
        finger_point.y = 40;
        finger_state = LV_INDEV_STATE_PRESSED;
        pump(40);
        finger_point.x = g->width - 20;
        pump(40);
        finger_state = LV_INDEV_STATE_RELEASED;
        pump(200);
    }
    snprintf(what, sizeof(what), "wide, %s: a finger that slides from HOLD to STOP does neither", panel);
    CHECK(what, a->model->state == PPC_STATE_CAPTURING && !lv_obj_has_state(a->btn[2], LV_STATE_PRESSED));

    /* A tap right after the row changed, before the poll has placed its
     * targets: what is there now is what is tapped (MARK, where FILTER was). */
    psk_key(a, '5');
    pump(200);
    {
        uint32_t marks = a->model->nmarks;
        lv_area_t h;

        psk_key(a, '1');
        lv_obj_update_layout(a->frame);
        lv_obj_get_coords(a->mark_btn, &h);
        tap_point((h.x1 + h.x2) / 2, 40);
        pump(400);
        snprintf(what, sizeof(what), "wide, %s: a tap at once after another tab is the button there now", panel);
        CHECK(what, a->model->nmarks == marks + 1);
        psk_key(a, '1');
        pump(150);
    }

    /* A sheet covers the row: no target of it is there. */
    psk_key(a, 'f');
    pump(200);
    bad = !psk_fsheet_shown(a) || !lv_obj_has_flag(a->edge.box, LV_OBJ_FLAG_HIDDEN);
    tap_point(g->width - 1, 40);
    pump(200);
    snprintf(what, sizeof(what), "wide, %s: under a sheet the row's targets are gone, and STOP is not reached", panel);
    CHECK(what, bad == 0 && a->model->state == PPC_STATE_CAPTURING);
    if (psk_fsheet_shown(a)) {
        psk_fsheet_hide(a);
    }
    pump(200);
    tap_point(g->width - 1, 0);
    snprintf(what, sizeof(what), "wide, %s: the display's corner itself is STOP", panel);
    CHECK(what, wait_for("STOPPED", 2000));

    /* The row at its fullest: marks, SAVE, NEW CAPTURE and DISCARD. On Unit A
     * (2026-12-25) it said COMP... */
    {
        int32_t need;

        pos_theme_select("neon", "normal", what, sizeof(what));
        pos_theme_select_text_size(POS_TEXT_SIZE_LARGE);
        pump(150);
        cJSON_Delete(remote_status());
        pump(400);
        need = pocketui_text_width(a->status_text, "COMPANION");
        snprintf(what, sizeof(what), "wide, %s, Neon at Large, stopped with a mark: chip and COMPANION whole", panel);
        CHECK(what, a->model->nmarks > 0 && containing_in(a->top, "COMPANION") && !containing_in(a->top, "...") &&
                        lv_obj_get_width(a->status_text) >= need &&
                        lv_obj_get_width(a->status_row) >= lv_obj_get_width(a->chip));
        shot("edge-fullest");
        pos_theme_select("doors", "normal", what, sizeof(what));
        pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
        pump(150);
    }
    app_stop();
    CHECK("closing leaves no helper", no_child());
}

static void back_reach(bool portrait)
{
    struct psk_app *a;

    if (portrait) {
        lv_area_t s;
        lv_area_t c;

        setenv("POCKETOS_CAPTURE_SOURCE", "", 1);
        g_link = 1;
        app_start();
        a = app();
        lv_obj_get_coords(a->back, &s);
        lv_obj_get_click_area(a->back, &c);
        CHECK("tall: a 72 px top row, no back slab and no target, the pages' 14, 12 and 14",
              !a->wide && lv_obj_get_height(a->top) == PSK_TOP_H &&
                  lv_obj_get_style_pad_bottom(a->top, LV_PART_MAIN) == 0 &&
                  lv_obj_has_flag(a->back, LV_OBJ_FLAG_HIDDEN) && lv_area_get_width(&c) == lv_area_get_width(&s) &&
                  (!psk_app_part(app_priv, "back_reach") ||
                   lv_obj_has_flag(psk_app_part(app_priv, "back_reach"), LV_OBJ_FLAG_HIDDEN)) &&
                  lv_obj_get_style_pad_top(a->page[PSK_TAB_LIVE], LV_PART_MAIN) == 14 &&
                  lv_obj_get_style_pad_top(a->page[PSK_TAB_PACKETS], LV_PART_MAIN) == 12 &&
                  lv_obj_get_style_pad_top(a->page[PSK_TAB_INSPECT], LV_PART_MAIN) == 14 &&
                  lv_obj_get_style_pad_top(a->nv_page, LV_PART_MAIN) == 14 &&
                  lv_obj_get_style_pad_top(a->ev_page, LV_PART_MAIN) == 14);
        {
            int cut = 0;
            int k;

            for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
                char where[64];

                pos_theme_select_text_size((enum pos_text_size)k);
                pump(80);
                snprintf(where, sizeof(where), "tall setup, %s", pos_text_size_name((enum pos_text_size)k));
                cut += cut_on_screen(a, where);
            }
            pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
            pump(80);
            CHECK("tall, every text size: setup's labels whole, its panel titles too", cut == 0);
        }
        app_stop();
        return;
    }
    back_reach_wide("reference panel");
    back_reach_capture("reference panel");
    edge_targets("reference panel");
    use_unit_landscape(POS_ROTATION_270);
    back_reach_wide("Unit A's landscape");
    back_reach_capture("Unit A's landscape");
    edge_targets("Unit A's landscape");
    use_display(POS_ROTATION_90);
}

/* ---- M12.1: the network intelligence ------------------------------------------------------ */

static lv_obj_t *net_page(void)
{
    return psk_app_part(app_priv, "netpage");
}

/* A tab is lit: its label in the accent and its rule drawn (R4). */
static bool tab_lit(enum psk_tab t)
{
    return lv_obj_get_style_opa(app()->tab_rule[t], LV_PART_MAIN) == LV_OPA_COVER;
}

/* The overview's lists have come: a device and a finding are on the page. */
static bool wait_net(int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        if (app()->model->have_net_lists && app()->model->net.nhosts > 0 && app()->nv_nfinds > 0) {
            return true;
        }
        pump(20);
    }
    return false;
}

static void open_overview(void)
{
    struct psk_app *a = app();

    psk_select_tab(a, PSK_TAB_LIVE);
    if (!psk_net_shown(a)) {
        tap_obj(psk_app_part(app_priv, "diag2"));
    }
    pump(100);
    wait_net(2500);
}

/* The page's finding with this title, or NULL. */
static lv_obj_t *finding_row(const char *title)
{
    lv_obj_t *l = containing_in(net_page(), title);

    return l ? clickable_of(l) : NULL;
}

/* A finding by its title, as a finger opens it: its row, or - once the
 * capture has found more warnings than the page has rows (R4: eight, then
 * AND n MORE) and this one is past them - its sheet, as the row opens it. */
static void open_finding(const char *title, const struct ppc_evt_net_event *seen)
{
    lv_obj_t *r = finding_row(title);
    const struct psk_model *m = app()->model;
    uint32_t i;

    if (r) {
        tap_obj(r);
        if (psk_dsheet_shown(app()) && !containing_in(app()->dsheet, title)) {
            /* A new warning moved the rows after the row was found and
             * before the finger went down (what is pressed is what opens):
             * as a person would, back and press it where it is now. */
            printf("     the rows moved before the finger went down on '%s': pressed again\n", title);
            app_packetshark.back(app_priv);
            pump(60);
            r = finding_row(title);
            if (r) {
                tap_obj(r);
                return;
            }
        } else {
            return;
        }
    }
    if (seen && seen->kind) {
        /* the very finding opened before, as its row would open it */
        app()->ds_event = *seen;
        psk_dsheet_show(app(), PSK_DIAG_FINDING);
        return;
    }
    for (i = 0; i < m->net.nevents; i++) {
        if (strcmp(psk_net_event_title(m->net.evt[i].kind), title) == 0) {
            app()->ds_event = m->net.evt[i];
            psk_dsheet_show(app(), PSK_DIAG_FINDING);
            return;
        }
    }
}

static void m12(bool portrait)
{
    struct psk_app *a;
    const struct psk_model *m;
    char sum[96];
    char b[64];
    uint32_t seq;
    struct ppc_evt_net_event two_macs;
    int64_t poll = 0;
    int64_t frame = 0;
    unsigned sev;
    unsigned i;
    int n;
    int ok;
    int bad;

    memset(&two_macs, 0, sizeof(two_macs));
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:2000:1", 1);
    app_start();
    a = app();
    m = a->model;
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    /* A DHCP DISCOVER is called unanswered after 10 s; the synthetic source
     * sends its first one nobody answers at 1.3 s. */
    pump(12200);

    /* LIVE: the network's line under DNS and TCP. */
    {
        lv_obj_t *r = psk_app_part(app_priv, "diag2");

        if (r) {
            lv_obj_scroll_to_view_recursive(r, LV_ANIM_OFF);
            pump(60);
        }
        sev = psk_diag_summary(m, PSK_DIAG_NET, sum, sizeof(sum));
        ok = m->have_net && r && target_ok(r, 56, "the network's line") && containing_in(r, "NETWORK") &&
             strstr(sum, " DEVICES") && strstr(sum, " DHCP SERVERS") && sev == PSK_SEV_WARN &&
             strncmp(lv_label_get_text(a->diag_text[2]), sum, 8) == 0 && containing_in(r, "! CHECK");
        if (!ok) {
            printf("     NETWORK: '%s' sev %u\n", sum, sev);
        }
        CHECK("LIVE has a NETWORK line: devices, DHCP servers, what to check, with its severity", ok);
        CHECK("nothing on LIVE is clipped with it", audit_page() + dots_wrapped(app_body) == 0);
        CHECK("LIVE alone asks the helper for no list", !m->have_net_lists && m->want_net == 0);
        shot("m12-live");
        tap_obj(r);
    }
    pump(100);
    ok = psk_net_shown(a) && net_page() && !lv_obj_has_flag(net_page(), LV_OBJ_FLAG_HIDDEN) &&
         lv_obj_has_flag(a->page[PSK_TAB_LIVE], LV_OBJ_FLAG_HIDDEN) && a->cur == PSK_TAB_NETWORK &&
         net_page() == a->page[PSK_TAB_NETWORK];
    CHECK("a tap on it opens NETWORK, a tab of its own (R4), its tab lit", ok && shown("Network overview") &&
                                                                              tab_lit(PSK_TAB_NETWORK));
    CHECK("the tabs, the state and the capture's buttons stay (ADR-016 rule 13)",
          hint_is("CAPTURING · SYNTH0") && shown("STOP") && shown("PACKETS") && enabled("STOP"));
    CHECK("its lists arrive within a second", wait_net(2500));
    pump(300);
    ok = strcmp(lv_label_get_text(psk_app_part(app_priv, "netcell0")), psk_fmt_count(m->nt.hosts, b, sizeof(b))) == 0 &&
         m->nt.hosts >= 10 && strcmp(lv_label_get_text(psk_app_part(app_priv, "netcell1")), "2") == 0 &&
         m->nt.arp_binds > 0 && m->nt.events_warn >= 3;
    CHECK("the figures: devices, two DHCP servers, ARP addresses, what to check", ok);
    ok = containing_in(net_page(), "SECOND DHCP SERVER ANSWERING") && containing_in(net_page(), "TWO MACS CLAIM ONE ADDRESS") &&
         containing_in(net_page(), "DHCP DISCOVER NOT ANSWERED") && containing_in(net_page(), "192.0.2.77") &&
         a->nv_nfinds >= 4;
    if (!ok) {
        dump_in(net_page());
    }
    CHECK("the findings: a second server, two MACs for one address, an unanswered DISCOVER, each with its address", ok);
    ok = true;
    for (i = 0; i < a->nv_nfinds; i++) {
        /* Warnings first, and every warning with `!` (DS §59.2). */
        const char *t = lv_label_get_text(a->nv_find_text[i]);

        ok = ok && (a->nv_finds[i].sev == PSK_SEV_WARN) == (strncmp(t, "! ", 2) == 0) &&
             (i == 0 || a->nv_finds[i - 1].sev >= a->nv_finds[i].sev);
    }
    CHECK("warnings come first, each with its mark", ok);
    ok = true;
    for (i = 0; i < PSK_NV_DIAGS; i++) {
        static const char *const word[PSK_NV_DIAGS] = { "DHCP", "ARP", "DNS", "TCP" };
        char name[12];
        lv_obj_t *r;

        snprintf(name, sizeof(name), "netdiag%u", i);
        r = psk_app_part(app_priv, name);
        ok = ok && r && containing_in(r, word[i]) && lv_label_get_text(a->nv_diag_text[i])[0] != '\0';
    }
    CHECK("the diagnosis: DHCP, ARP, DNS and TCP, each with a line", ok);
    CHECK("DHCP and ARP say CHECK: two servers, a duplicate address",
          containing_in(psk_app_part(app_priv, "netdiag0"), "! CHECK") &&
              containing_in(psk_app_part(app_priv, "netdiag1"), "! CHECK"));
    ok = m->net.nhosts >= 2 && containing_in(net_page(), "ROUTER") && containing_in(net_page(), "DHCP SERVER") &&
         containing_in(net_page(), "THIS DEVICE") && containing_in(net_page(), " PKT ");
    CHECK("the devices: the router and DHCP server, this device, each with its frames and bytes", ok);
    CHECK("the device that sent the most is first", m->net.nhosts >= 2 && m->net.host[0].bytes >= m->net.host[1].bytes);
    ok = true;
    for (i = 0; i < a->nv_nfinds; i++) {
        lv_obj_scroll_to_view_recursive(a->nv_find[i], LV_ANIM_OFF);
        ok = ok && target_ok(a->nv_find[i], 56, "a finding");
    }
    for (i = 0; i < m->net.nhosts && i < PSK_NV_HOSTS; i++) {
        lv_obj_scroll_to_view_recursive(a->nv_host[i], LV_ANIM_OFF);
        ok = ok && target_ok(a->nv_host[i], 56, "a device");
    }
    lv_obj_scroll_to_y(net_page(), 0, LV_ANIM_OFF);
    CHECK("every row of the overview is a 56 px target inside the body", ok);
    CHECK("nothing in the overview is clipped or overlapping", audit_page() + dots_wrapped(net_page()) == 0);
    shot("m12-network");
    lv_obj_scroll_to_view_recursive(psk_app_part(app_priv, "netdiag0"), LV_ANIM_OFF);
    pump(60);
    shot("m12-network-diagnosis");
    lv_obj_scroll_to_y(net_page(), LV_COORD_MAX, LV_ANIM_OFF);
    pump(60);
    shot("m12-network-devices");
    lv_obj_scroll_to_y(net_page(), 0, LV_ANIM_OFF);

    /* A finding and its evidence. */
    tap_obj(finding_row("TWO MACS CLAIM ONE ADDRESS"));
    pump(150);
    ok = psk_dsheet_shown(a) && shown("Finding") && containing_in(a->dsheet, "! TWO MACS CLAIM ONE ADDRESS") &&
         containing_in(a->dsheet, "192.0.2.77 was claimed by 02:00:5e:30:00:a") &&
         containing_in(a->dsheet, "WHAT IT MAY MEAN") && containing_in(a->dsheet, "potential duplicate address") &&
         containing_in(a->dsheet, "EVIDENCE") && containing_in(a->dsheet, "OPEN") && containing_in(a->dsheet, "LIST") &&
         containing_in(a->dsheet, "Passive: nothing was sent to check");
    CHECK("a finding opens its sheet: what was seen, what it may mean, its evidence, and how far to trust it", ok);
    two_macs = a->ds_event; /* the same finding, should its row later be past the page's eight */
    CHECK("nothing in the finding's sheet is clipped or broken", dots_wrapped(a->dsheet) == 0);
    shot("m12-finding");
    seq = a->insp_shown;
    tap_obj(clickable_of(containing_in(a->dsheet, "EVIDENCE")));
    ok = wait_packet(seq, 1500) && m->pkt.head.cls == PPC_CLASS_ARP && m->pkt.head.seq == a->ds_event.seq &&
         !psk_dsheet_shown(a) && psk_inspect_visible(a);
    CHECK("its evidence opens the ARP packet that showed it, in INSPECT", ok);
    shot("m12-finding-packet");
    ok = app_packetshark.back(app_priv) == 1 && psk_net_shown(a) && psk_dsheet_shown(a) && shown("Finding") &&
         containing_in(a->dsheet, "! TWO MACS CLAIM ONE ADDRESS") && a->classes == PPC_CLASSES_ALL && !a->host[0];
    CHECK("R4: Back from the finding's packet returns to its sheet on NETWORK, the list as it was", ok);
    CHECK("R4: Back again closes the sheet: NETWORK as it was left",
          app_packetshark.back(app_priv) == 1 && !psk_dsheet_shown(a) && psk_net_shown(a) &&
              !lv_obj_has_flag(net_page(), LV_OBJ_FLAG_HIDDEN));
    open_finding("TWO MACS CLAIM ONE ADDRESS", &two_macs);
    pump(150);
    tap_obj(clickable_of(containing_in(a->dsheet, "ARP PACKETS OF 192.0.2.77")));
    pump(300);
    wait_rows(1500);
    n = rows_shown(NULL, 0);
    ok = n > 0;
    for (i = 0; (int)i < n; i++) {
        ok = ok && strcmp(lv_label_get_text(a->lrow[i].word), "ARP") == 0;
    }
    CHECK("and its packets are the ARP messages that name the address",
          ok && a->cur == PSK_TAB_PACKETS && a->classes == (1u << PPC_CLASS_ARP) && strcmp(a->host, "192.0.2.77") == 0);
    shot("m12-finding-list");
    /* R4: from the list, Back to the sheet; the list's own filter back. */
    tap_obj(psk_app_part(app_priv, "row0"));
    wait_packet(0, 1000);
    if (!a->wide) {
        CHECK("R4: a packet opened from that list: Back to the list first",
              app_packetshark.back(app_priv) == 1 && a->cur == PSK_TAB_PACKETS && a->classes == (1u << PPC_CLASS_ARP));
    }
    CHECK("R4: then Back to the finding's sheet, and the list's filter is the person's again",
          app_packetshark.back(app_priv) == 1 && psk_dsheet_shown(a) && psk_net_shown(a) && a->classes == PPC_CLASSES_ALL &&
              !a->host[0]);
    app_packetshark.back(app_priv);
    psk_set_view(a, PPC_CLASSES_ALL, "", 0, false);

    /* The DHCP sheet. */
    open_overview();
    tap_obj(psk_app_part(app_priv, "netdiag0"));
    pump(300);
    ok = psk_dsheet_shown(a) && shown("DHCP diagnosis") && containing_in(a->dsheet, "EXCHANGES ACKNOWLEDGED") &&
         containing_in(a->dsheet, "! SERVER 192.0.2.1 ") && containing_in(a->dsheet, "! SERVER 192.0.2.254") &&
         containing_in(a->dsheet, "It gives router 192.0.2.1, DNS 192.0.2.53, mask 255.255.255.0, leases of 24 h.") &&
         containing_in(a->dsheet, " LEASED TO 02:00:5e:20:00:1") && containing_in(a->dsheet, "The client calls itself desk-") &&
         containing_in(a->dsheet, "REFUSED BY A SERVER (NAK)") && containing_in(a->dsheet, "DISCOVER NOT ANSWERED IN 10 S") &&
         containing_in(a->dsheet, "Not proof of a fault");
    if (!ok) {
        dump_in(a->dsheet);
    }
    CHECK("DHCP: the exchanges, each server and what it gives, the leases, what was refused or unanswered", ok);
    CHECK("nothing in the DHCP sheet is clipped or broken", dots_wrapped(a->dsheet) == 0);
    shot("m12-dhcp-sheet");
    /* The sheet is painted again as the capture's figures come (once a
     * second, from the synthetic source), and its lines may change places
     * between finding the lease's row and the tap: the tap then lands on
     * another line (CI on 2026-12-18, landscape). The tap is made again, at
     * most three times, each from a sheet opened afresh; one of them must
     * open the lease's ACK. */
    for (i = 0, ok = 0; i < 3 && !ok; i++) {
        if (i > 0) {
            /* wherever the other line led: the sheet away, the list whole */
            if (psk_dsheet_shown(a)) {
                psk_dsheet_hide(a);
            }
            psk_set_view(a, PPC_CLASSES_ALL, "", 0, false);
            open_overview();
            tap_obj(psk_app_part(app_priv, "netdiag0"));
            pump(300);
        }
        seq = a->insp_shown;
        tap_obj(clickable_of(containing_in(a->dsheet, " LEASED TO ")));
        ok = wait_packet(seq, 1500) && m->pkt.head.cls == PPC_CLASS_DHCP && m->pkt.head.seq == m->net.lease[0].seq;
    }
    CHECK("a lease opens its ACK", ok);
    shot("m12-lease-packet");

    /* The ARP sheet. */
    open_overview();
    tap_obj(psk_app_part(app_priv, "netdiag1"));
    pump(300);
    ok = psk_dsheet_shown(a) && shown("ARP diagnosis") && containing_in(a->dsheet, " REQUESTS") &&
         containing_in(a->dsheet, "PROBED ADDRESS") && containing_in(a->dsheet, "TWO MACS CLAIMED ONE ADDRESS") &&
         containing_in(a->dsheet, "A potential duplicate address") && containing_in(a->dsheet, "GRATUITOUS") &&
         containing_in(a->dsheet, "PROBE") && containing_in(a->dsheet, "OF THIS DEVICE'S REQUESTS UNANSWERED");
    if (!ok) {
        dump_in(a->dsheet);
    }
    CHECK("ARP: the pairs and counts, duplicate claims as potential, a probed address in use as a note, gratuitous ARP as normal", ok);
    CHECK("nothing in the ARP sheet is clipped or broken", dots_wrapped(a->dsheet) == 0);
    shot("m12-arp-sheet");
    CHECK("Back closes the sheet, and the overview is under it",
          app_packetshark.back(app_priv) == 1 && !psk_dsheet_shown(a) && psk_net_shown(a));

    /* A DNS finding goes to the DNS diagnosis. */
    {
        lv_obj_t *r = finding_row("DNS \xc2\xb7 ");

        if (r) {
            tap_obj(r);
            pump(150);
            CHECK("a finding of the DNS diagnosis opens that diagnosis", psk_dsheet_shown(a) && shown("DNS diagnosis"));
            app_packetshark.back(app_priv);
        }
    }

    /* A device: what names it, and its packets (R4). */
    {
        unsigned d;
        int named = -1;

        /* the device a finding names, else the busiest */
        for (d = 0; d < m->net.nhosts && d < PSK_NV_HOSTS && named < 0; d++) {
            if (strcmp(m->net.host[d].ip, "192.0.2.77") == 0) {
                named = (int)d;
            }
        }
        d = named >= 0 ? (unsigned)named : 0;
        snprintf(b, sizeof(b), "%s", psk_net_host_filter(m, d));
        {
            char nm[16];

            snprintf(nm, sizeof(nm), "nethost%u", d);
            lv_obj_scroll_to_view_recursive(psk_app_part(app_priv, nm), LV_ANIM_OFF);
            tap_obj(psk_app_part(app_priv, nm));
        }
        pump(300);
        ok = psk_dsheet_shown(a) && shown("Device") && (named < 0 || containing_in(a->dsheet, "TWO MACS CLAIM ONE ADDRESS")) &&
             (named >= 0 || containing_in(a->dsheet, "NO FINDING NAMES IT") || containing_in(a->dsheet, "! ")) &&
             (!b[0] || containing_in(a->dsheet, "ITS PACKETS"));
        if (!ok) {
            dump_in(a->dsheet);
        }
        CHECK("R4: a device opens what names it (each finding with its packet) and its packets", ok);
        CHECK("R4: nothing in the device's sheet is clipped or broken", dots_wrapped(a->dsheet) == 0);
        shot("r4-device");
        tap_obj(clickable_of(containing_in(a->dsheet, "ITS PACKETS")));
        pump(300);
        wait_rows(1500);
        CHECK("a device lists its packets", a->cur == PSK_TAB_PACKETS && b[0] && strcmp(a->host, b) == 0 && rows_shown(NULL, 0) > 0);
        CHECK("R4: Back returns to the device's sheet, the list's filter as it was",
              app_packetshark.back(app_priv) == 1 && psk_dsheet_shown(a) && shown("Device") && !a->host[0]);
        app_packetshark.back(app_priv);
    }
    psk_set_view(a, PPC_CLASSES_ALL, "", 0, false);

    /* Cost with the overview showing: its lists once a second. */
    open_overview();
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(4000);
    psk_app_cost(app_priv, &poll, &frame, 0);
    printf("     overview at 2,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll, (long long)frame);
    CHECK("the overview's poll stays under 4 ms at 2,000 pps", poll > 0 && poll < 4000);

    /* Every text size: nothing clipped (Unit B runs at Large). */
    bad = 0;
    for (i = 0; i < POS_TEXT_SIZE_COUNT; i++) {
        pos_theme_select_text_size((enum pos_text_size)i);
        pump(200);
        lv_obj_scroll_to_y(net_page(), 0, LV_ANIM_OFF);
        n = audit_page() + dots_wrapped(net_page());
        {
            /* A one-line label is as high as its line at this text size:
             * one built for a smaller size would cut its text. */
            const lv_font_t *f = lv_obj_get_style_text_font(a->nv_cell[0], LV_PART_MAIN);
            const lv_font_t *g = lv_obj_get_style_text_font(a->nv_host_l2[0], LV_PART_MAIN);

            if (lv_obj_get_height(a->nv_cell[0]) < lv_font_get_line_height(f) ||
                lv_obj_get_height(a->nv_host_l2[0]) < lv_font_get_line_height(g) ||
                lv_obj_get_height(a->nv_diag_text[0]) < lv_font_get_line_height(g)) {
                printf("     a one-line label is lower than its line at %s\n", pos_text_size_name((enum pos_text_size)i));
                n++;
            }
        }
        if (n) {
            printf("     overview at text size %s: %d issue(s)\n", pos_text_size_name((enum pos_text_size)i), n);
        }
        bad += n;
        if (i == POS_TEXT_SIZE_LARGE) {
            shot("m12-network-large");
            tap_obj(psk_app_part(app_priv, "netdiag0"));
            pump(200);
            n = dots_wrapped(a->dsheet);
            bad += n;
            shot("m12-dhcp-sheet-large");
            app_packetshark.back(app_priv);
            pump(60);
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(200);
    CHECK("every text size: the overview and its sheet have nothing clipped or overlapping", bad == 0);

    /* HOLD: what waited is let go, and the page says so. */
    psk_do(a, PSK_ACT_HOLD);
    pump(700);
    psk_do(a, PSK_ACT_RESUME);
    pump(1600);
    CHECK("after a HOLD the overview says packets passed unjudged",
          m->nt.blinded >= 1 && strstr(lv_label_get_text(psk_app_part(app_priv, "netnote")), "passed unjudged"));

    /* Back, one level at a time. */
    CHECK("Back leaves the overview for LIVE",
          app_packetshark.back(app_priv) == 1 && !psk_net_shown(a) && a->cur == PSK_TAB_LIVE &&
              !lv_obj_has_flag(a->page[PSK_TAB_LIVE], LV_OBJ_FLAG_HIDDEN) && lv_obj_has_flag(net_page(), LV_OBJ_FLAG_HIDDEN));
    open_overview();
    psk_key(a, '1');
    pump(60);
    CHECK("key 1 on the overview is LIVE's first face", !psk_net_shown(a) && a->cur == PSK_TAB_LIVE);

    /* A stopped capture is still read. */
    open_overview();
    psk_do(a, PSK_ACT_STOP);
    pump(900);
    seq = a->insp_shown;
    ok = m->state == PPC_STATE_STOPPED && psk_net_shown(a) && a->nv_nfinds > 0;
    open_finding("SECOND DHCP SERVER ANSWERING", NULL);
    pump(150);
    ok = ok && psk_dsheet_shown(a) && containing_in(a->dsheet, "DHCP answers came from 192.0.2.254") &&
         containing_in(a->dsheet, "Not proof of a fault");
    tap_obj(clickable_of(containing_in(a->dsheet, "EVIDENCE")));
    CHECK("stopped: the overview stays, and a finding's evidence still opens",
          ok && wait_packet(seq, 1500) && m->pkt.head.cls == PPC_CLASS_DHCP);
    shot("m12-stopped-evidence");

    /* A new capture starts from nothing. */
    psk_select_tab(a, PSK_TAB_LIVE);
    tap("NEW CAPTURE");
    pump(100);
    tap_last("NEW CAPTURE");
    pump(600);
    CHECK("NEW CAPTURE leaves the overview: setup shows, and nothing of the last network",
          !psk_net_shown(a) && lv_obj_has_flag(net_page(), LV_OBJ_FLAG_HIDDEN) && shown("START CAPTURE") &&
              !a->model->have_net_lists);
    (void)portrait;
    app_stop();
    CHECK("closing leaves no helper", no_child());
}

/* ---- N1.0: MARK and a mark's evidence (docs/apps/PACKETSHARK.md §4d) --------------------- *
 *
 * Two parts. The fixtures of tests/ppc_evid_fixtures.h replayed through the
 * real helper and marked: what the page says of them is what the words
 * module says of the helper's answer, and the accuracy rules hold on the
 * glass (a request whose reply cannot be seen is never called unanswered;
 * no score, no percentage, no verdict). Then the synthetic source, live:
 * MARK near START, on HOLD, near STOP and on a stopped capture; the page's
 * rows to INSPECT and PACKETS and back; a packet that has left the buffer;
 * the three text sizes; and what it all costs the poll.
 *
 * PACKETSHARK_FIXTURES=<dir> is where tests/ppc_evid_mkfixtures wrote the
 * replays; without it the first part is skipped and says so. */

static lv_obj_t *part(const char *name)
{
    return psk_app_part(app_priv, name);
}

static const char *label_of(const char *name)
{
    lv_obj_t *o = part(name);

    return o && lv_obj_check_type(o, &lv_label_class) ? lv_label_get_text(o) : "";
}

/* On the screen: neither it nor anything holding it is hidden. */
static bool part_shown(const char *name)
{
    lv_obj_t *o = part(name);

    if (!o) {
        return false;
    }
    for (; o && o != app_body; o = lv_obj_get_parent(o)) {
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
            return false;
        }
    }
    return true;
}

/* The page shows the evidence of mark `id` (0: of any). */
static bool wait_evidence(uint32_t id, int ms)
{
    int64_t end = mono_ms() + ms;

    for (;;) {
        const struct psk_app *a = app();

        if (psk_evp_shown(a) && a->model->have_ev && a->ev_fresh && (id == 0 || a->model->ev.head.id == id) &&
            !lv_obj_has_flag(a->ev_cols, LV_OBJ_FLAG_HIDDEN)) {
            return true;
        }
        if (mono_ms() >= end) {
            return false;
        }
        pump(10);
    }
}

/* A part of the evidence page, scrolled to where it can be seen. */
static lv_obj_t *in_view(lv_obj_t *obj)
{
    if (obj) {
        lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);
        pump(80);
    }
    return obj;
}

static bool wait_state(enum ppc_state want, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end && app()->model->state != want) {
        pump(20);
    }
    return app()->model->state == want;
}

/* The inspector has this packet (an earlier one may be there already). */
static bool wait_seq(uint32_t seq, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end && !(app()->model->have_pkt && app()->model->pkt.head.seq == seq)) {
        pump(20);
    }
    return app()->model->have_pkt && app()->model->pkt.head.seq == seq;
}

/* The first row of a side (0 before the mark, 1 after) that is shown, and
 * opens a packet (can) or says its packet is gone (!can); -1 when none. */
static int ev_row_of(unsigned side, bool can)
{
    const struct psk_app *a = app();
    unsigned i;

    for (i = 0; i < PPC_EV_KEEP; i++) {
        unsigned k = side * PPC_EV_KEEP + i;

        if (!lv_obj_has_flag(a->ev_row[k], LV_OBJ_FLAG_HIDDEN) && (a->ev_row_seq[k] != 0) == can) {
            return (int)k;
        }
    }
    return -1;
}

static int ev_rows_on(unsigned side)
{
    const struct psk_app *a = app();
    unsigned i;
    int n = 0;

    for (i = 0; i < PPC_EV_KEEP; i++) {
        n += !lv_obj_has_flag(a->ev_row[side * PPC_EV_KEEP + i], LV_OBJ_FLAG_HIDDEN);
    }
    return n;
}

/* Every word of the page is the words module's for the evidence the model
 * holds: the page adds nothing of its own to what was observed. */
static bool page_is_models(void)
{
    const struct psk_app *a = app();
    const struct psk_evidence *ev = &a->model->ev;
    struct psk_ev_row rows[PSK_EV_ROWS];
    unsigned used[2] = { 0, 0 };
    char b[2048];
    char c[64];
    char d[256];
    unsigned n;
    unsigned i;
    unsigned s;
    bool ok = true;

    ok = ok && strcmp(label_of("evtitle"), psk_ev_title(ev, b, sizeof(b))) == 0;
    ok = ok && strcmp(label_of("evfilter"), psk_ev_filter(ev, b, sizeof(b))) == 0 &&
         !lv_obj_has_flag(part("evfilter"), LV_OBJ_FLAG_HIDDEN);
    ok = ok && strcmp(label_of("evwhen"), psk_ev_when(ev, b, sizeof(b))) == 0;
    ok = ok && strcmp(label_of("evlimits"), psk_ev_limits(ev, b, sizeof(b))) == 0;
    for (s = 0; s < 2 && ok; s++) {
        psk_ev_window(ev, s, b, 64, c, sizeof(c), d, sizeof(d));
        ok = ok && containing_in(part(s ? "evwin1" : "evwin0"), b) && (!c[0] || containing_in(part(s ? "evwin1" : "evwin0"), c)) &&
             (!d[0] || containing_in(part(s ? "evwin1" : "evwin0"), d));
        ok = ok && strcmp(label_of(s ? "evside1" : "evside0"), psk_ev_side(ev, s, b, sizeof(b))) == 0;
    }
    n = psk_ev_rows(ev, rows, PSK_EV_ROWS);
    for (i = 0; i < n && ok; i++) {
        unsigned k;

        s = rows[i].side ? 1 : 0;
        k = s * PPC_EV_KEEP + used[s]++;
        ok = ok && !lv_obj_has_flag(a->ev_row[k], LV_OBJ_FLAG_HIDDEN) && containing_in(a->ev_row[k], rows[i].what) &&
             (!rows[i].sub[0] || containing_in(a->ev_row[k], rows[i].sub)) && containing_in(a->ev_row[k], rows[i].when);
    }
    ok = ok && ev_rows_on(0) == (int)used[0] && ev_rows_on(1) == (int)used[1];
    if (!ok) {
        printf("     the page: '%s' / '%s'; rows %d+%d of %u\n", label_of("evtitle"), label_of("evwhen"), ev_rows_on(0),
               ev_rows_on(1), n);
    }
    return ok;
}

/* A word the evidence page must never use: it tells what was seen, and a
 * reply that was not seen is not called missing; nothing is scored. */
static int verdict_words(lv_obj_t *obj)
{
    static const char *const never[] = { "MISSING",    "UNANSWERED", "NOT ANSWERED", "NO REPLY",  "NO ANSWER", "FAULT",
                                         "BROKEN",     "FAILED TO",  "SCORE",        "CONFIDENCE", "HEALTH",   "%",
                                         "LIKELY",     "PROBABLY",   "DIAGNOS" };
    int n = 0;
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        char up[1024];
        const char *t = lv_label_get_text(obj);
        size_t k;

        for (k = 0; t[k] && k + 1 < sizeof(up); k++) {
            up[k] = (char)(t[k] >= 'a' && t[k] <= 'z' ? t[k] - 'a' + 'A' : t[k]);
        }
        up[k] = '\0';
        for (i = 0; i < sizeof(never) / sizeof(never[0]); i++) {
            if (strstr(up, never[i])) {
                printf("     '%s' on the evidence page: '%s'\n", never[i], t);
                n++;
            }
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n += verdict_words(lv_obj_get_child(obj, (int32_t)i));
    }
    return n;
}

/* A fixture replayed to its end through the helper, then marked. */
static bool replay_marked(const char *name)
{
    const char *dir = getenv("PACKETSHARK_FIXTURES");
    char spec[420];

    snprintf(spec, sizeof(spec), "file:%s/evid-%s.pcap", dir, name);
    setenv("POCKETOS_CAPTURE_SOURCE", spec, 1);
    /* The replay's own station, so its frames have a direction. */
    setenv("POCKETOS_CAPTURE_SELF_MAC", "02:00:5e:00:00:10", 1);
    app_start();
    tap("START CAPTURE");
    if (!wait_for("STOPPED", 3500)) {
        return false;
    }
    pump(200);
    if (!landscape()) {
        tap_obj(part("mark"));
    } else {
        /* Wide: a replay has stopped by now, and MARK is not offered on a
         * stopped capture there (owner, 2026-11-25). The mark is set
         * through the same client, as the tall shape sets it before the
         * unit is turned, and opened by the count of marks, which stays. */
        int64_t end = mono_ms() + 1500;

        if (part_shown("mark") || psk_session_mark(app()->session) != 0) {
            return false;
        }
        while (mono_ms() < end && !part_shown("marks")) {
            pump(20);
        }
        tap_obj(part("marks"));
    }
    return wait_evidence(1, 1500);
}

/* An answer to `evid` as the helper would send it, put into the model: the
 * page of a state the synthetic source does not make (frames lost, a quiet
 * minute). The capture is stopped, so nothing else is asked for or comes. */
static bool show_answer(const struct ppc_evt_ev_head *head, const struct ppc_evt_ev_win win[2],
                        const struct ppc_evt_ev_obs *obs, unsigned nobs)
{
    struct psk_app *a = app();
    struct ppc_evt e;
    unsigned changed = 0;
    unsigned i;

    /* Whatever was asked of the helper has been answered by now, and a
     * stopped capture is asked nothing more. */
    pump(700);
    a->ev_due = false;
    a->ev_asked = false;
    a->model->want_ev = head->req;
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_EV_BEGIN;
    e.u.ev_head = *head;
    changed |= psk_model_apply(a->model, &e, mono_ms());
    for (i = 0; i < 2; i++) {
        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_EV_WIN;
        e.u.ev_win = win[i];
        e.u.ev_win.side = (uint8_t)i;
        changed |= psk_model_apply(a->model, &e, mono_ms());
    }
    for (i = 0; i < nobs; i++) {
        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_EV_OBS;
        e.u.ev_obs = obs[i];
        changed |= psk_model_apply(a->model, &e, mono_ms());
    }
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_EV_END;
    e.u.ev_req = head->req;
    changed |= psk_model_apply(a->model, &e, mono_ms());
    if (!(changed & PSK_CHANGED_EVID)) {
        return false;
    }
    a->ev_fresh = true;
    a->ev_id = a->model->ev.head.id;
    psk_evp_paint(a);
    pump(120);
    return true;
}

/* A protocol 7 answer (N1.2) as the helper sent it, line by line, put into
 * the model for its pair, and the mark's page painted. The capture is
 * stopped, so nothing newer is asked for: the request number is taken as
 * the newest. */
static bool show_insight(const char *const *lines, unsigned n)
{
    struct psk_app *a = app();
    struct ppc_evt e;
    unsigned changed = 0;
    unsigned i;

    for (i = 0; i < n; i++) {
        enum ppc_evt_kind k = ppc_evt_parse(lines[i], &e);

        if (k == PPC_EVT_NONE || k == PPC_EVT_BAD) {
            printf("     unparsed: %s\n", lines[i]);
            return false;
        }
        if (e.kind == PPC_EVT_IN_BEGIN && e.u.in_head.pair <= 1u) {
            a->model->want_in[e.u.in_head.pair] = e.u.in_head.req;
        }
        changed |= psk_model_apply(a->model, &e, mono_ms());
    }
    if (!(changed & PSK_CHANGED_INTEL)) {
        return false;
    }
    psk_evp_paint(a);
    pump(120);
    return true;
}

/* No verdict word of the comparisons is on the page while automatic
 * verdicts are off (N1.2, DS §59.12). */
static int insight_verdicts(lv_obj_t *obj)
{
    static const char *const never[] = { "SLOWER", "FASTER", "FEWER", "MORE ANSWERED", "MORE FAILURES", "MORE DISCOVERS",
                                         "MORE ARP", "NO CHANGE", "SMALL CHANGE", "CAN'T TELL", "WORSE", "BETTER" };
    int n = 0;
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *t = lv_label_get_text(obj);

        for (i = 0; i < sizeof(never) / sizeof(never[0]); i++) {
            if (strstr(t, never[i])) {
                printf("     '%s' on the WHEN panel: '%s'\n", never[i], t);
                n++;
            }
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n += insight_verdicts(lv_obj_get_child(obj, (int32_t)i));
    }
    return n;
}

/* WHEN (N1.2, DS §59.12): a mark's comparisons as the helper answered them
 * on the N1.2 bench (research/packetshark-neural/bench), put on the page of
 * the same mark. The figures, the evidence line and SEEING come from the
 * words module; no verdict word is shown; an expired reference and a fall in
 * the DNS answers seen are said, in the warning colour. */
/* Bench session s54 (ARP storm at the mark, frames lost) and s23 (DNS answers
 * returning by another path), both pairs of s54 and pair 1 of s23, the mark
 * renumbered 4; s23's first answer-time reference is marked expired. */
static const char *const when_storm[] = {
    "in.begin\t9001\t4\t1\t60071\t127067\t1",
    "in.vis\t0\t71\t60071\t60\t0\t0\t0\t1862\t0\t0\t1\t1546\t167",
    "in.vis\t1\t60071\t120071\t60\t0\t0\t0\t10596\t21747\t21747\t1\t9969\t153",
    "in.cmp\t0\t1\t1\t0\t2\t66\t47\t0\t0\t19093\t21673\t0\t0\t261779\t3523:2\t11910:2\t2113:2\t2135:2",
    "in.cmp\t1\t1\t1\t0\t2\t66\t47\t66\t47\t1000\t1000\t0\t0\t1000000\t-\t-\t-\t-",
    "in.cmp\t2\t1\t1\t0\t2\t66\t47\t0\t0\t0\t0\t0\t0\t1000000\t-\t-\t-\t-",
    "in.cmp\t3\t4\t2\t10\t2\t60\t60\t10\t6\t1000\t600\t0\t0\t21873\t3009:2\t3511:2\t3528:2\t9248:2",
    "in.cmp\t4\t2\t1\t0\t2\t60\t60\t110\t468\t11000\t46800\t0\t0\t0\t3005:2\t3006:2\t3007:2\t3008:2",
    "in.end\t9001",
    "in.begin\t9002\t4\t0\t60071\t127067\t1",
    "in.vis\t0\t0\t71\t1\t0\t0\t0\t7\t0\t0\t1\t2\t2",
    "in.vis\t1\t71\t60071\t60\t0\t0\t0\t1862\t0\t0\t1\t1546\t167",
    "in.cmp\t0\t4\t2\t3\t0\t0\t66\t0\t0\t0\t0\t0\t0\t1000000\t437:2\t1679:2\t418:2\t877:2",
    "in.cmp\t1\t4\t2\t3\t0\t0\t66\t0\t66\t0\t1000\t0\t0\t1000000\t-\t-\t-\t-",
    "in.cmp\t2\t4\t2\t3\t0\t0\t66\t0\t0\t0\t0\t0\t0\t1000000\t-\t-\t-\t-",
    "in.cmp\t3\t4\t2\t3\t0\t1\t60\t0\t10\t0\t1000\t0\t0\t1000000\t23:2\t96:2\t111:2\t454:2",
    "in.cmp\t4\t4\t2\t3\t0\t1\t60\t3\t110\t18000\t11000\t0\t0\t1000000\t10:2\t12:2\t14:2\t21:2",
    "in.end\t9002",
};

static const char *const when_asym[] = {
    "in.begin\t9001\t4\t1\t59977\t126981\t1",
    "in.vis\t0\t0\t59977\t60\t0\t0\t0\t407\t0\t0\t1\t131\t134",
    "in.vis\t1\t59977\t119977\t60\t0\t0\t0\t317\t0\t0\t1\t95\t115",
    "in.cmp\t0\t4\t2\t10\t32\t66\t31\t0\t0\t17607\t21491\t0\t0\t59460\t457:0\t480:2\t478:2\t617:2",
    "in.cmp\t1\t2\t0\t0\t0\t66\t50\t66\t31\t1000\t620\t0\t0\t0\t513:2\t514:2\t515:2\t534:2",
    "in.cmp\t2\t4\t2\t10\t0\t66\t31\t0\t0\t0\t0\t0\t0\t902200\t-\t-\t-\t-",
    "in.cmp\t3\t1\t0\t0\t0\t60\t60\t10\t7\t1000\t700\t0\t0\t985899\t488:2\t561:2\t612:2\t620:2",
    "in.cmp\t4\t1\t0\t0\t0\t60\t60\t99\t93\t9900\t9300\t0\t0\t955433\t415:2\t416:2\t417:2\t428:2",
    "in.end\t9001",
};

static void n12_when(void)
{
    struct ppc_evt_ev_head head = { .req = 4246, .id = 4, .first = 1, .last = 4, .at_ms = 60011,
                                    .state = PPC_STATE_STOPPED, .seq = 900, .now_ms = 127004 };
    struct ppc_evt_ev_win win[2];
    unsigned bad = 0;
    unsigned t;

    memset(win, 0, sizeof(win));
    win[0].span_ms = 60000;
    win[0].watched_s = 60;
    win[1].span_ms = 60000;
    win[1].watched_s = 60;
    win[1].lost = 21747; /* as s54's window after the mark, below */
    CHECK("WHEN: a mark's page is shown for the comparisons", show_answer(&head, win, NULL, 0));
    CHECK("WHEN: before its comparisons arrive the panel says it is comparing, and nothing more",
          part_shown("inpanel") && strstr(label_of("inhead"), "Comparing the minute before the mark") &&
              !part_shown("inseeing") && !part_shown("infig0"));
    CHECK("WHEN: an ARP storm with frames lost (bench s54), both pairs, is kept whole",
          show_insight(when_storm, sizeof(when_storm) / sizeof(when_storm[0])));
    CHECK("WHEN: the head says five observed and that these are observations only, no verdicts",
          strstr(label_of("inhead"), "5 OBSERVED") && strstr(label_of("inhead"), "OBSERVATIONS ONLY, NO VERDICTS YET"));
    CHECK("WHEN: SEEING says the frames lost, in the warning colour",
          part_shown("inseeing") && strstr(label_of("inseeing"), "FRAMES LOST") &&
              lv_obj_has_state(part("inseeing"), LV_STATE_USER_1));
    CHECK("WHEN: the ARP figures before and after, a minute's worth and what was seen",
          strstr(label_of("infig4"), "A MINUTE") && strstr(label_of("infig4"), "SEEN"));
    CHECK("WHEN: the DNS answers are figures of questions, never 'answered'",
          strstr(label_of("infig1"), "QUESTIONS") && !strstr(label_of("infig1"), "ANSWERED"));
    CHECK("WHEN: the packets the ARP comparison rests on are listed with their state",
          part_shown("inrefs4") && strstr(label_of("inrefs4"), "PACKETS #") && strstr(label_of("inrefs4"), "WHOLE"));
    CHECK("WHEN: pair A, before the mark against the two minutes before it, on one line",
          part_shown("inpaira") && strstr(label_of("inpaira"), "BEFORE THE MARK, AGAINST THE TWO MINUTES BEFORE IT"));
    CHECK("WHEN: no verdict word on the panel, and none of N1.0's banned words on the page",
          insight_verdicts(part("inpanel")) == 0 && verdict_words(part("evpage")) == 0);
    for (t = 0; t < POS_TEXT_SIZE_COUNT; t++) {
        unsigned n;

        pos_theme_select_text_size((enum pos_text_size)t);
        pump(250);
        lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
        n = (unsigned)(audit_page() + dots_wrapped(part("evpage")));
        if (n) {
            printf("     WHEN at %s: %u issue(s)\n", pos_text_size_name((enum pos_text_size)t), n);
        }
        bad += n;
        if (t == POS_TEXT_SIZE_LARGE) {
            shot("n12-when-large");
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(250);
    lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
    shot("n12-when");
    CHECK("WHEN: nothing of it clipped or overlapping at Small, Medium and Large", bad == 0);

    CHECK("WHEN: answers returning by another path (bench s23) are kept whole",
          show_insight(when_asym, sizeof(when_asym) / sizeof(when_asym[0])));
    CHECK("WHEN: fewer DNS answers seen says an answer by another path is not seen here, in the warning colour",
          strstr(label_of("inevd1"), "AN ANSWER BY ANOTHER PATH IS NOT SEEN HERE") &&
              lv_obj_has_state(part("inevd1"), LV_STATE_USER_1));
    CHECK("WHEN: an expired reference says GONE (EXPIRED), in the warning colour",
          strstr(label_of("inrefs0"), "GONE (EXPIRED)") && lv_obj_has_state(part("inrefs0"), LV_STATE_USER_1));
    CHECK("WHEN: still no verdict word", insight_verdicts(part("inpanel")) == 0);
    lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
    shot("n12-when-asym");
    CHECK("WHEN: nothing of it clipped or overlapping", audit_page() + dots_wrapped(part("evpage")) == 0);
}

static void n1_replays(bool portrait)
{
    const char *dir = getenv("PACKETSHARK_FIXTURES");
    struct psk_app *a;
    char b[1024];
    int bad;

    if (!dir || !*dir) {
        printf("note: PACKETSHARK_FIXTURES is not set: the replayed fixtures are skipped\n");
        return;
    }

    /* Repeated DHCP discovery: three DISCOVERs of another device, none of
     * whose replies could pass this port. */
    CHECK("a replay of the repeated DISCOVER, marked: its evidence opens", replay_marked("dhcp-repeat"));
    a = app();
    CHECK("the page says what the words module says of the helper's answer, and no more", page_is_models());
    {
        lv_obj_t *row = a->ev_count[0];

        CHECK("the counts list DISCOVER 3 before the mark, and OFFER, REQUEST and ACK at none",
              containing_in(row, "DHCP") && containing_in(row, "DISCOVER") &&
                  strcmp(lv_label_get_text(a->ev_count_b[0]), "3") == 0 &&
                  strcmp(lv_label_get_text(a->ev_count_a[0]), "0") == 0 && containing_in(a->ev_count[1], "OFFER") &&
                  strcmp(lv_label_get_text(a->ev_count_b[1]), "0") == 0 && containing_in(a->ev_count[2], "REQUEST") &&
                  containing_in(a->ev_count[3], "ACK") && strcmp(lv_label_get_text(a->ev_count_b[3]), "0") == 0);
    }
    CHECK("each DISCOVER is a row with its packet's number, and says its reply would not be seen here",
          ev_rows_on(0) == 4 && containing_in(a->ev_row[0], "DISCOVER") && containing_in(a->ev_row[0], "PACKET 4") &&
              containing_in(a->ev_row[0], "not seeing one here says nothing") &&
              containing_in(a->ev_row[2], "PACKET 6"));
    CHECK("what it cannot tell is said in plain words: another device's OFFER and ACK are not seen here",
          strstr(label_of("evlimits"), "This is what one interface saw") &&
              strstr(label_of("evlimits"), "A DHCP server answers the device that asked") &&
              strstr(label_of("evlimits"), "nothing follows it"));
    CHECK("the window after a mark on a stopped capture is NOTHING AFTER, and says why",
          containing_in(part("evwin1"), "NOTHING AFTER") && containing_in(part("evwin1"), "THE CAPTURE HAD STOPPED") &&
              containing_in(part("evwin0"), "60 S BEFORE") && containing_in(part("evwin0"), "NO LOSS COUNTED"));
    CHECK("no verdict, score or percentage is on the page, and no reply is called missing",
          verdict_words(part("evpage")) == 0);
    bad = audit_page() + dots_wrapped(part("evpage"));
    CHECK("nothing on it is clipped or overlapping", bad == 0);
    shot("n1-dhcp-repeat");
    {
        /* The observation to its packet, and the way back to the page. */
        uint32_t seq = a->ev_row_seq[0];

        tap_obj(a->ev_row[0]);
        CHECK("a row opens its packet in INSPECT: the DISCOVER, packet 4",
              wait_model_packet(0, 1500) && a->model->pkt.head.seq == seq && seq == 4 &&
                  (portrait ? a->cur == PSK_TAB_INSPECT : a->cur == PSK_TAB_PACKETS) &&
                  strcmp(a->model->pkt.head.word, "DHCP") == 0);
        shot("n1-dhcp-repeat-inspect");
        psk_select_tab(a, PSK_TAB_PACKETS);
        wait_rows(1500);
        pump(300);
        {
            uint32_t seqs[PSK_LIST_ROWS];
            int n = rows_shown(seqs, PSK_LIST_ROWS);
            int i;
            bool there = false;

            for (i = 0; i < n && i < PSK_LIST_ROWS; i++) {
                there |= seqs[i] == seq;
            }
            CHECK("PACKETS shows every packet and has that one among its rows, outlined", there && a->sel_seq == seq &&
                                                                                           a->classes == PPC_CLASSES_ALL);
        }
        psk_select_tab(a, PSK_TAB_LIVE);
        pump(120);
        CHECK("back on LIVE the evidence is still what it shows", psk_evp_shown(a) && part_shown("evpage"));
    }
    app_stop();

    /* A complete local DNS transaction: this device's own question and its
     * answer, with the time between them. */
    CHECK("a replay of this device's DNS question and answer, marked", replay_marked("dns-local"));
    a = app();
    CHECK("its page is the words module's", page_is_models());
    CHECK("the question is this device's own and its answer has its response time",
          containing_in(part("evobs"), "THIS DEVICE ASKS 192.0.2.53") && containing_in(part("evobs"), "31 MS") &&
              containing_in(part("evobs"), "Answered 31 ms after the question."));
    CHECK("no verdict on it either", verdict_words(part("evpage")) == 0);
    CHECK("nothing clipped", audit_page() + dots_wrapped(part("evpage")) == 0);
    shot("n1-dns-local");
    app_stop();

    /* An invisible third-party reply: a REQUEST whose ACK went to the
     * device alone; only what passed this port is on the page. */
    CHECK("a replay of another device's REQUEST whose ACK this port never saw, marked", replay_marked("unseen-reply"));
    a = app();
    CHECK("its page is the words module's", page_is_models());
    CHECK("REQUEST 1 and ACK 0 are counted, and the row says the reply would not be seen here",
          containing_in(a->ev_count[2], "REQUEST") && strcmp(lv_label_get_text(a->ev_count_b[2]), "1") == 0 &&
              containing_in(a->ev_count[3], "ACK") && strcmp(lv_label_get_text(a->ev_count_b[3]), "0") == 0 &&
              containing_in(part("evobs"), "not seeing one here says nothing"));
    CHECK("the limits say another device's OFFER and ACK are not seen here, and no row or count gives a verdict",
          strstr(label_of("evlimits"), "Another device's OFFER and ACK are not seen here") &&
              verdict_words(part("evobs")) + verdict_words(part("evcounts")) == 0);
    shot("n1-unseen-reply");

    /* States the replays cannot make, shown from an answer as the helper
     * words it. An observed event while frames were being lost: what was
     * seen stays on the page, and the loss is said beside it. */
    {
        struct ppc_evt_ev_head head = { .req = 4242, .id = 1, .first = 1, .last = 1, .at_ms = 45000,
                                        .state = PPC_STATE_CAPTURING, .seq = 9, .now_ms = 48000 };
        struct ppc_evt_ev_win win[2];
        struct ppc_evt_ev_obs obs[2];

        memset(win, 0, sizeof(win));
        memset(obs, 0, sizeof(obs));
        win[0].flags = PPC_EVW_CUT_START;
        win[0].span_ms = 45000;
        win[0].watched_s = 42;
        win[0].lost = 312;
        win[0].kept = 2;
        win[0].more = 4;
        win[0].count[PPC_EV_DHCP_NAK] = 1;
        win[0].count[PPC_EV_ARP_ANNOUNCE] = 3;
        win[0].count[PPC_EV_ARP_CHANGED] = 1;
        win[0].count[PPC_EV_ARP_TWO_MACS] = 1;
        win[1].flags = PPC_EVW_OPEN;
        win[1].span_ms = 3000;
        win[1].watched_s = 3;
        obs[0].kind = PPC_EV_ARP_CHANGED;
        obs[0].alive = PPC_EV_WHOLE;
        obs[0].t_ms = 43700;
        obs[0].seq = 5;
        snprintf(obs[0].mac, sizeof(obs[0].mac), "02:00:5e:00:00:42");
        snprintf(obs[0].ip, sizeof(obs[0].ip), "192.0.2.77");
        obs[1].kind = PPC_EV_DHCP_NAK;
        obs[1].flags = PPC_EVF_BCAST;
        obs[1].alive = PPC_EV_WHOLE;
        obs[1].t_ms = 44500;
        obs[1].seq = 6;
        snprintf(obs[1].mac, sizeof(obs[1].mac), "02:00:5e:00:00:44");
        snprintf(obs[1].ip2, sizeof(obs[1].ip2), "192.0.2.1");

        CHECK("an answer with frames lost in the window before the mark is shown", show_answer(&head, win, obs, 2));
        CHECK("the page is the words module's", page_is_models());
        CHECK("the window says ! 312 FRAMES LOST, and the observations made in it are still listed",
              containing_in(part("evwin0"), "! 312 FRAMES LOST") && containing_in(part("evobs"), "ADDRESS CHANGED MAC") &&
                  containing_in(part("evobs"), "NAK") && ev_rows_on(0) == 2);
        CHECK("and the limits say a request or a reply may be among what was lost",
              strstr(label_of("evlimits"), "What is listed was seen; a request or a reply may be among what was lost") != NULL);
        CHECK("the window after it is still filling and says so",
              containing_in(part("evwin1"), "3 S AFTER") && containing_in(part("evwin1"), "STILL OPEN") &&
                  strstr(label_of("evside1"), "NONE SEEN YET"));
        CHECK("nothing clipped", audit_page() + dots_wrapped(part("evpage")) == 0);
        shot("n1-loss");
    }
    {
        /* A mark followed by silence: both windows watched whole, nothing
         * of these protocols in either. */
        struct ppc_evt_ev_head head = { .req = 4243, .id = 2, .first = 1, .last = 2, .at_ms = 200000,
                                        .state = PPC_STATE_CAPTURING, .seq = 40, .now_ms = 270000 };
        struct ppc_evt_ev_win win[2];

        memset(win, 0, sizeof(win));
        win[0].span_ms = 60000;
        win[0].watched_s = 60;
        win[1].span_ms = 60000;
        win[1].watched_s = 60;

        CHECK("an answer for a mark with a quiet minute either side is shown", show_answer(&head, win, NULL, 0));
        psk_ev_nothing(&a->model->ev, b, sizeof(b));
        CHECK("it says no DHCP, ARP or DNS message was seen, that the capture watched throughout, and what that does "
              "not cover",
              part_shown("evnothing") && strcmp(label_of("evnothing"), b) == 0 &&
                  strstr(b, "No DHCP, ARP or DNS message was seen in either window.") &&
                  strstr(b, "The capture was watching throughout") &&
                  strstr(b, "It says nothing of what other devices sent to each other."));
        CHECK("both windows say NO LOSS COUNTED, there is no row and nothing to list",
              containing_in(part("evwin0"), "NO LOSS COUNTED") && containing_in(part("evwin1"), "NO LOSS COUNTED") &&
                  ev_rows_on(0) + ev_rows_on(1) == 0 && !part_shown("evlist") &&
                  strstr(label_of("evside0"), "NONE SEEN") && strstr(label_of("evside1"), "NONE SEEN"));
        CHECK("nothing clipped", audit_page() + dots_wrapped(part("evpage")) == 0);
        shot("n1-silence");
    }
    {
        /* What the capture could not see (the review of PR #188): a filter
         * that kept ARP out (DNS AND DHCP), a DNS analysis that could not
         * start, and frames lost while the counters could not be read over
         * the mark (its follow-up). */
        struct ppc_evt_ev_head head = { .req = 4244, .id = 3, .first = 1, .last = 3, .at_ms = 300000,
                                        .state = PPC_STATE_CAPTURING, .seq = 90, .now_ms = 330000,
                                        .cfilter = PPC_CFILTER_NAMES, .unanalyzed = 1u << PPC_CLASS_DNS,
                                        .edge = PPC_EV_EDGE_COUNTED, .edge_lost = 40, .edge_from_ms = 299250,
                                        .edge_to_ms = 301500 };
        struct ppc_evt_ev_win win[2];
        struct ppc_evt_ev_obs obs[1];
        unsigned bad = 0;
        unsigned t;

        memset(win, 0, sizeof(win));
        memset(obs, 0, sizeof(obs));
        win[0].span_ms = 60000;
        win[0].watched_s = 60;
        win[0].kept = 1;
        win[0].count[PPC_EV_DHCP_DISCOVER] = 1;
        win[1].flags = PPC_EVW_OPEN;
        win[1].span_ms = 30000;
        win[1].watched_s = 30;
        obs[0].kind = PPC_EV_DHCP_DISCOVER;
        obs[0].flags = PPC_EVF_BCAST;
        obs[0].alive = PPC_EV_WHOLE;
        obs[0].t_ms = 299000;
        obs[0].seq = 88;
        snprintf(obs[0].mac, sizeof(obs[0].mac), "02:00:5e:00:00:21");

        CHECK("an answer from a capture that could not see ARP or analyse DNS is shown", show_answer(&head, win, obs, 1));
        CHECK("its page is the words module's", page_is_models());
        CHECK("the counts say ARP NOT CAPTURED and DNS NOT ANALYZED, and NONE SEEN of neither",
              containing_in(part("evcounts"), "NOT CAPTURED") && containing_in(part("evcounts"), "NOT ANALYZED") &&
                  !containing_in(part("evcounts"), "NONE SEEN"));
        CHECK("neither window says every frame was seen; both name what could not be seen",
              !containing_in(part("evwin0"), "EVERY") && !containing_in(part("evwin1"), "EVERY") &&
                  containing_in(part("evwin0"), "FRAMES LOST AT THE MARK") &&
                  containing_in(part("evwin0"), "ARP NOT CAPTURED") && containing_in(part("evwin1"), "DNS NOT ANALYZED"));
        CHECK("the limits name the filter, the analysis that could not start and the 40 frames, once",
              strstr(label_of("evlimits"), "The capture filter (DNS AND DHCP) kept ARP out") &&
                  strstr(label_of("evlimits"), "The DNS analysis could not be set up") &&
                  strstr(label_of("evlimits"), "40 frames were lost between 04:59 and 05:01, while the counters could "
                                               "not be read"));
        CHECK("the page names its capture filter, shown",
              strcmp(label_of("evfilter"), "CAPTURE FILTER · DNS AND DHCP") == 0 && part_shown("evfilter"));
        CHECK("no verdict on it", verdict_words(part("evpage")) == 0);
        for (t = 0; t < POS_TEXT_SIZE_COUNT; t++) {
            unsigned n;

            pos_theme_select_text_size((enum pos_text_size)t);
            pump(250);
            lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
            n = (unsigned)(audit_page() + dots_wrapped(part("evpage")));
            if (n) {
                printf("     what could not be seen, at %s: %u issue(s)\n", pos_text_size_name((enum pos_text_size)t), n);
            }
            bad += n;
            if (t == POS_TEXT_SIZE_LARGE) {
                shot("n1-coverage-large");
            }
        }
        pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
        pump(250);
        lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
        shot("n1-coverage");
        CHECK("nothing of it clipped or overlapping at Small, Medium and Large", bad == 0);
    }
    {
        /* The counters of lost frames could not be read since 04:57, over
         * the mark at 05:00 and since (the follow-up review of PR #188), on
         * a capture filtered NOT MY SSH that saw nothing of the three. */
        struct ppc_evt_ev_head head = { .req = 4245, .id = 3, .first = 1, .last = 3, .at_ms = 300000,
                                        .state = PPC_STATE_CAPTURING, .seq = 90, .now_ms = 330000,
                                        .cfilter = PPC_CFILTER_NOSELF, .edge = PPC_EV_EDGE_UNKNOWN,
                                        .edge_from_ms = 297750 };
        struct ppc_evt_ev_win win[2];
        unsigned bad = 0;
        unsigned t;

        memset(win, 0, sizeof(win));
        win[0].span_ms = 60000;
        win[0].watched_s = 60;
        win[0].unknown = 1;
        win[0].unknown_from_ms = 297750;
        win[1].flags = PPC_EVW_OPEN;
        win[1].span_ms = 30000;
        win[1].watched_s = 30;
        win[1].unknown = 1;
        win[1].unknown_from_ms = 297750;

        CHECK("an answer whose losses are not known since before the mark is shown", show_answer(&head, win, NULL, 0));
        CHECK("its page is the words module's", page_is_models());
        CHECK("neither window says every frame was seen: both say their losses are not known, a warning",
              !containing_in(part("evwin0"), "EVERY") && !containing_in(part("evwin1"), "EVERY") &&
                  containing_in(part("evwin0"), "! LOSSES UNKNOWN") && containing_in(part("evwin1"), "! LOSSES UNKNOWN"));
        CHECK("a quiet minute is not concluded: what was lost is not known, so it is no proof",
              part_shown("evnothing") &&
                  strstr(label_of("evnothing"), "Whether frames were lost for part of the time is not known, so this "
                                                "is not proof that none was sent.") &&
                  !strstr(label_of("evnothing"), "quiet"));
        CHECK("the limits say since when, and that it is counted in neither window",
              strstr(label_of("evlimits"), "Since 04:57 the counters of lost frames could not be read: what was lost "
                                           "from then on is not known, and is counted in neither window.") != NULL);
        CHECK("the page names its capture filter, shown",
              strcmp(label_of("evfilter"), "CAPTURE FILTER · NOT MY SSH") == 0 && part_shown("evfilter"));
        CHECK("no verdict on it", verdict_words(part("evpage")) == 0);
        for (t = 0; t < POS_TEXT_SIZE_COUNT; t++) {
            unsigned n;

            pos_theme_select_text_size((enum pos_text_size)t);
            pump(250);
            lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
            n = (unsigned)(audit_page() + dots_wrapped(part("evpage")));
            if (n) {
                printf("     losses not known, at %s: %u issue(s)\n", pos_text_size_name((enum pos_text_size)t), n);
            }
            bad += n;
        }
        pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
        pump(250);
        lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
        shot("n1-unknown");
        CHECK("nothing of it clipped or overlapping at Small, Medium and Large", bad == 0);
    }
    n12_when();
    app_stop();
    unsetenv("POCKETOS_CAPTURE_SELF_MAC");
    CHECK("and no helper is left", no_child());
}

static void n1(bool portrait)
{
    struct psk_app *a;
    const struct psk_model *m;
    int64_t poll = 0;
    int64_t frame = 0;
    int64_t t0;
    uint64_t seen;
    uint32_t seq;
    unsigned i;
    int k;
    int bad;
    int n;

    n1_replays(portrait);

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:2000:1", 1);
    app_start();
    a = app();
    m = a->model;
    CHECK("the setup screen has no MARK", !part_shown("mark"));
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(700);

    /* MARK on LIVE: a strip of its own, and nothing else moved. */
    CHECK("LIVE has MARK, a full target inside the safe area", part_shown("mark") && target_ok(part("mark"), 56, "MARK") &&
                                                                    containing_in(part("mark"), portrait ? "MARK THIS MOMENT" : "MARK"));
    if (portrait) {
        CHECK("MARK is a strip above the capture bar, as wide as the bar", box_ok("mark", 20, 1070, 528, 56));
        CHECK("LIVE's panels and the capture bar are where the mockup has them", box_ok("status", 20, 166, 528, 36) &&
                                                                                    box_ok("traffic", 20, 228, 528, 374) &&
                                                                                    box_ok("bar0", 20, 1138, 170, 64) &&
                                                                                    box_ok("bar2", 377, 1138, 171, 64));
    } else {
        lv_area_t mk;
        lv_area_t b0;

        lv_obj_get_coords(part("mark"), &mk);
        lv_obj_get_coords(part("bar1"), &b0);
        CHECK("wide: MARK is in the top row, before the capture's buttons", mk.y1 == b0.y1 && mk.x2 < b0.x1 &&
                                                                                lv_area_get_height(&mk) == PSK_TOP_H_WIDE);
    }
    CHECK("FILTER (tall), HOLD and STOP are there as before", (shown("FILTER") != NULL) == portrait && shown("HOLD") && shown("STOP") &&
                                                           target_ok(part("bar1"), button_h(), "HOLD") &&
                                                           target_ok(part("bar2"), button_h(), "STOP"));
    CHECK("a capture without a mark offers no way to the marks, and has asked for no evidence", !part_shown("marks") &&
                                                                                                    m->nmarks == 0 && m->want_ev == 0);
    CHECK("nothing on LIVE is clipped with MARK", audit_live() + dots_wrapped(app_body) == 0);
    shot("n1-live");

    /* A mark near START: one tap, answered with the evidence. */
    seen = m->c.seen;
    t0 = mono_ms();
    tap_obj(part("mark"));
    CHECK("one tap on MARK opens the mark's evidence", wait_evidence(1, 1000));
    t0 = mono_ms() - t0;
    printf("     MARK to its evidence on the screen: %lld ms (the tap itself is 100)\n", (long long)t0);
    CHECK("within a quarter of a second of the tap", t0 < 250 + 100);
    CHECK("the page is headed Mark, with when it was set", strcmp(label_of("evtitle"), "Mark") == 0 &&
                                                               strstr(label_of("evwhen"), "INTO THE CAPTURE"));
    CHECK("the window before it is cut by the capture's own start, and says so",
          containing_in(part("evwin0"), "S BEFORE") && containing_in(part("evwin0"), "THE CAPTURE STARTED THEN") &&
              strstr(label_of("evlimits"), "there is no earlier evidence"));
    CHECK("the window after it has begun and is still filling", containing_in(part("evwin1"), "S AFTER") &&
                                                                    containing_in(part("evwin1"), "STILL OPEN") &&
                                                                    strstr(label_of("evlimits"), "still filling"));
    CHECK("the capture went on: still CAPTURING, HOLD and STOP offered, MARK still there",
          m->state == PPC_STATE_CAPTURING && psk_action_offered(a, PSK_ACT_HOLD) &&
              psk_action_offered(a, PSK_ACT_STOP) && shown("HOLD") && shown("STOP") && part_shown("mark"));
    pump(2600);
    CHECK("and counted on while the page shows", m->c.seen > seen + 2000 && m->state == PPC_STATE_CAPTURING);
    CHECK("the window after the mark fills as the capture watches", wait_evidence(1, 500) && m->ev.win[1].span_ms >= 2000 &&
                                                                        (m->ev.win[1].flags & PPC_EVW_OPEN) &&
                                                                        ev_rows_on(1) > 0);
    CHECK("the page is the words module's, row for row", page_is_models());
    CHECK("no verdict, score or percentage on it", verdict_words(part("evpage")) == 0);
    CHECK("the way to the marks is beside MARK now", part_shown("marks") &&
                                                         target_ok(part("marks"), 56, "the marks' button") &&
                                                         containing_in(part("marks"), portrait ? "1 MARK" : "1"));
    if (portrait) {
        CHECK("MARK and the marks' button line up with the capture bar under them", box_ok("mark", 20, 1070, 349, 56) &&
                                                                                       box_ok("marks", 377, 1070, 171, 56));
    }
    lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
    CHECK("nothing on the page is clipped or overlapping", audit_page() + dots_wrapped(part("evpage")) == 0);
    shot("n1-evidence");

    /* Cost with the page showing: its evidence once a second. */
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(4000);
    psk_app_cost(app_priv, &poll, &frame, 0);
    printf("     evidence page at 2,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll, (long long)frame);
    CHECK("the evidence page's poll stays under 4 ms at 2,000 pps", poll > 0 && poll < 4000);
    CHECK("and nothing was dropped or shed for it", m->c.kdrop + m->c.ifdrop == 0 && !m->shed);

    /* Every text size: nothing clipped (Unit B runs at Large). */
    bad = 0;
    for (i = 0; i < POS_TEXT_SIZE_COUNT; i++) {
        pos_theme_select_text_size((enum pos_text_size)i);
        pump(250);
        lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
        n = audit_page() + dots_wrapped(part("evpage"));
        if (n) {
            printf("     the evidence at %s: %d issue(s)\n", pos_text_size_name((enum pos_text_size)i), n);
        }
        bad += n;
        n = !target_ok(part("mark"), 56, "MARK") + !target_ok(part("marks"), 56, "the marks' button") +
            !target_ok(part("evclose"), 56, "BACK");
        bad += n;
        if (i == POS_TEXT_SIZE_LARGE) {
            shot("n1-evidence-large");
            in_view(part("evlimits"));
            shot("n1-evidence-large-end");
        }
    }
    CHECK("Small, Medium and Large: nothing on the evidence clipped, its buttons full targets", bad == 0);
    bad = 0;
    psk_evp_show(a, false);
    for (i = 0; i < POS_TEXT_SIZE_COUNT; i++) {
        pos_theme_select_text_size((enum pos_text_size)i);
        pump(250);
        n = audit_live() + dots_wrapped(app_body);
        if (n) {
            printf("     LIVE with MARK at %s: %d issue(s)\n", pos_text_size_name((enum pos_text_size)i), n);
        }
        bad += n;
        if (i == POS_TEXT_SIZE_LARGE) {
            shot("n1-live-large");
        }
    }
    CHECK("and LIVE with MARK and the marks' button at every text size", bad == 0);
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(250);
    CHECK("BACK left the evidence: LIVE is LIVE, and asks for no evidence while it shows",
          !psk_evp_shown(a) && part_shown("traffic") && !part_shown("evpage"));
    {
        uint32_t want = m->want_ev;

        pump(2300);
        CHECK("two seconds of LIVE: no evidence was asked for", m->want_ev == want);
    }
    shot("n1-live-marked");

    /* The marks' button: back to the newest mark's evidence. */
    tap_obj(part("marks"));
    CHECK("the marks' button reopens the evidence", wait_evidence(1, 1000) && part_shown("evpage"));

    /* An observation to its packet in INSPECT, to its neighbours in PACKETS,
     * and back to the page. */
    k = ev_row_of(1, true);
    if (k < 0) {
        k = ev_row_of(0, true);
    }
    seq = k >= 0 ? a->ev_row_seq[k] : 0;
    CHECK("a row of the page is a full target with a packet to open", k >= 0 && seq &&
                                                                          target_ok(in_view(a->ev_row[k]), 56, "a row"));
    if (k >= 0) {
        char word[16];

        snprintf(word, sizeof(word), "%s", lv_label_get_text(a->ev_row_cls[k]));
        tap_obj(a->ev_row[k]);
        CHECK("it opens that packet in INSPECT", wait_model_packet(0, 1500) && m->pkt.head.seq == seq &&
                                                     (portrait ? a->cur == PSK_TAB_INSPECT : a->cur == PSK_TAB_PACKETS));
        CHECK("and the packet is of the row's protocol", strcmp(m->pkt.head.word, word) == 0);
        if (!m->have_pkt || strcmp(m->pkt.head.word, word) != 0) {
            printf("     the row said %s, the packet is %s\n", word, m->have_pkt ? m->pkt.head.word : "(none)");
        }
        shot("n1-inspect");
        if (portrait) {
            CHECK("Back from INSPECT is PACKETS", app_packetshark.back(app_priv) == 1 && a->cur == PSK_TAB_PACKETS);
        }
        wait_rows(1500);
        pump(700);
        {
            uint32_t seqs[PSK_LIST_ROWS];
            int rows = rows_shown(seqs, PSK_LIST_ROWS);
            bool there = false;

            for (n = 0; n < rows && n < PSK_LIST_ROWS; n++) {
                there |= seqs[n] == seq;
            }
            CHECK("PACKETS stands at the packet among its neighbours, not following", there && !a->follow &&
                                                                                        a->classes == PPC_CLASSES_ALL);
        }
        CHECK("Back from PACKETS is LIVE, and LIVE still shows the evidence",
              app_packetshark.back(app_priv) == 1 && a->cur == PSK_TAB_LIVE && psk_evp_shown(a) && part_shown("evpage"));
    }

    /* Every DHCP, ARP and DNS packet, from where the evidence begins. */
    wait_evidence(1, 1500);
    CHECK("the page offers the packets of its three protocols", part_shown("evlist") &&
                                                                   target_ok(in_view(part("evlist")), 56, "the list button"));
    tap_obj(part("evlist"));
    wait_rows(1500);
    pump(700);
    {
        int rows = rows_shown(NULL, 0);
        bool only = rows > 0;

        for (n = 0; n < PSK_LIST_ROWS; n++) {
            if (!lv_obj_has_flag(a->lrow[n].row, LV_OBJ_FLAG_HIDDEN) && a->lrow[n].seq) {
                const char *w = row_text(n, 0);

                only = only && (strcmp(w, "DHCP") == 0 || strcmp(w, "ARP") == 0 || strcmp(w, "DNS") == 0);
            }
        }
        CHECK("PACKETS lists DHCP, ARP and DNS alone, and says so", a->cur == PSK_TAB_PACKETS && only &&
                                                                       a->classes == psk_ev_classes() &&
                                                                       containing_in(app_body, "DHCP"));
        shot("n1-packets");
    }
    psk_set_view(a, PPC_CLASSES_ALL, "", 0, false);
    psk_select_tab(a, PSK_TAB_LIVE);
    pump(150);

    /* A mark on HOLD: the capture's own buttons work from the page, and the
     * seconds on HOLD are told as not watched. */
    tap("HOLD");
    CHECK("HOLD from the evidence page holds the capture", wait_state(PPC_STATE_HOLD, 1500) && wait_for("RESUME", 500) &&
                                                               psk_evp_shown(a));
    pump(300);
    tap_obj(part("mark"));
    CHECK("a mark on HOLD: its evidence opens as Mark 2 of 2, and says ON HOLD",
          wait_evidence(2, 1000) && strcmp(label_of("evtitle"), "Mark 2 of 2") == 0 &&
              strstr(label_of("evwhen"), "ON HOLD"));
    pump(2600);
    wait_evidence(2, 500);
    CHECK("the seconds on HOLD after it are told, and nothing is listed from them",
          m->ev.win[1].held_s >= 2 && containing_in(part("evwin1"), "ON HOLD") && ev_rows_on(1) == 0 &&
              strstr(label_of("evlimits"), "on HOLD for part of this time"));
    CHECK("the page is the words module's", page_is_models());
    shot("n1-hold");
    lv_obj_scroll_to_y(part("evpage"), 0, LV_ANIM_OFF);
    pump(80);
    CHECK("the arrows are full targets, and the later one has nowhere to go", target_ok(part("evprev"), 56, "the earlier mark") &&
                                                                                  target_ok(part("evnext"), 56, "the later mark") &&
                                                                                  !lv_obj_has_flag(part("evnext"), LV_OBJ_FLAG_CLICKABLE));
    tap_obj(part("evprev"));
    CHECK("the earlier arrow shows Mark 1 of 2", wait_evidence(1, 1000) && strcmp(label_of("evtitle"), "Mark 1 of 2") == 0);
    tap_obj(part("evnext"));
    CHECK("the later arrow shows Mark 2 of 2 again", wait_evidence(2, 1000) && strcmp(label_of("evtitle"), "Mark 2 of 2") == 0);
    CHECK("the marks' button counts two", containing_in(part("marks"), portrait ? "2 MARKS" : "2") != NULL);
    tap("RESUME");
    CHECK("RESUME from the page resumes", wait_state(PPC_STATE_CAPTURING, 1500) && psk_evp_shown(a));

    /* A key marks too: M, on LIVE. */
    psk_evp_show(a, false);
    pump(100);
    CHECK("M on LIVE is MARK", psk_key(a, 'm') && wait_evidence(3, 1000) && strcmp(label_of("evtitle"), "Mark 3 of 3") == 0);

    /* A mark near STOP: the window after it ends where the capture stopped. */
    pump(1200);
    tap("STOP");
    CHECK("STOP from the page stops the capture", wait_state(PPC_STATE_STOPPED, 2500) && psk_evp_shown(a));
    pump(400);
    CHECK("the window after the mark ends where the capture stopped, and says so",
          wait_evidence(3, 1500) && !(m->ev.win[1].flags & PPC_EVW_OPEN) && (m->ev.win[1].flags & PPC_EVW_CUT_STOP) &&
              containing_in(part("evwin1"), "THE CAPTURE STOPPED THEN") &&
              strstr(label_of("evlimits"), "nothing later was seen"));
    if (portrait) {
        CHECK("tall: a stopped capture still has MARK, and SAVE, NEW CAPTURE and DISCARD as before",
              part_shown("mark") && shown("SAVE") && shown("NEW CAPTURE") && shown("DISCARD"));
        tap_obj(part("mark"));
        CHECK("a mark on a stopped capture stands where it stopped: nothing after, and it says why",
              wait_evidence(4, 1000) && strstr(label_of("evwhen"), "CAPTURE STOPPED") &&
                  containing_in(part("evwin1"), "NOTHING AFTER") && containing_in(part("evwin1"), "THE CAPTURE HAD STOPPED"));
        CHECK("the page is the words module's", page_is_models());
        shot("n1-stopped");
    } else {
        uint32_t held = m->nmarks;
        bool fits;

        /* Wide (owner, 2026-11-25): MARK leaves the top row once the
         * capture has stopped, and the state's line has its room back; the
         * count of marks stays, and the evidence with it. */
        CHECK("wide: after STOP the top row has no MARK, the count of marks, and SAVE, NEW CAPTURE and DISCARD",
              !part_shown("mark") && part_shown("marks") && containing_in(part("marks"), "3") &&
                  target_ok(part("marks"), 56, "the count of marks") && shown("SAVE") && shown("NEW CAPTURE") &&
                  shown("DISCARD"));
        /* Why, whole; where and how long too where the row has room (the
         * wide row's larger words, DS §59.18, took what where had)
         * (FLOW's fifth tab took 76 px of the row: §59.14's rule shortens
         * the line from its end, DS §59.15). */
        fits = containing_in(part("top"), "BY YOU") != NULL && !containing_in(part("top"), "...");
        if (!fits) {
            dump_in(part("top"));
        }
        printf("     the state's line after STOP: '%s'\n", lv_label_get_text(a->status_text));
        CHECK("and the state's line has its room back: why it stopped (where, and how long, where the row has room), not cut",
              fits);
        CHECK("M marks nothing there", !psk_key(a, 'm') && (pump(300), m->nmarks == held) && !a->mark_wait);
        shot("n1-stopped");
        psk_evp_show(a, false);
        pump(100);
        tap_obj(part("marks"));
        CHECK("the count opens the newest mark's evidence after STOP", wait_evidence(3, 1500) &&
                                                                     strcmp(label_of("evtitle"), "Mark 3 of 3") == 0);
        tap_obj(part("evprev"));
        CHECK("and the arrows step to the earlier marks", wait_evidence(2, 1500) &&
                                                          strcmp(label_of("evtitle"), "Mark 2 of 3") == 0);
        k = ev_row_of(0, true);
        seq = k >= 0 ? a->ev_row_seq[k] : 0;
        CHECK("a row of a stopped capture's evidence still has a packet to open", k >= 0 && seq != 0);
        if (k >= 0) {
            tap_obj(a->ev_row[k]);
            CHECK("it opens in the inspector beside the list", wait_seq(seq, 1500) &&
                                                                  a->cur == PSK_TAB_PACKETS && psk_inspect_visible(a));
            psk_select_tab(a, PSK_TAB_LIVE);
            pump(150);
            CHECK("and LIVE shows the evidence again, MARK still not in the row", psk_evp_shown(a) && !part_shown("mark") &&
                                                                                   part_shown("marks"));
        }
        /* While the capture is written, the same: the state as the helper
         * reports it during SAVE, which on a capture this small is over
         * before a poll could see it. */
        a->model->state = PPC_STATE_SAVING;
        psk_live_paint(a, PSK_CHANGED_STATE);
        pump(60);
        CHECK("wide, while SAVING: no MARK, the count of marks stays", !part_shown("mark") && part_shown("marks") &&
                                                                          !psk_key(a, 'm'));
        a->model->state = PPC_STATE_STOPPED;
        psk_live_paint(a, PSK_CHANGED_STATE);
        pump(60);
        /* The unit turned with the capture stopped: the tall shape offers
         * MARK again at once, the wide one takes it away again. */
        use_display(POS_ROTATION_0);
        pump(250);
        CHECK("turned tall after STOP: MARK THIS MOMENT is back, beside the count", part_shown("mark") &&
                                                                                    containing_in(part("mark"), "MARK THIS MOMENT") &&
                                                                                    part_shown("marks") && psk_evp_shown(a));
        use_display(POS_ROTATION_90);
        pump(250);
        CHECK("turned wide again: no MARK, the count stays", !part_shown("mark") && part_shown("marks") &&
                                                             containing_in(part("top"), "BY YOU") &&
                                                             !containing_in(part("top"), "..."));
    }
    {
        /* The Back action: the page, then the capture's own question. */
        CHECK("Back closes the evidence", app_packetshark.back(app_priv) == 1 && !psk_evp_shown(a) && part_shown("traffic"));
    }
    app_stop();
    CHECK("and no helper is left", no_child());

    /* Evidence whose packet has left the buffer: at 8,000 pps the buffer
     * turns in seconds. The row stays, says so, and takes no tap. */
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:8000:1", 1);
    app_start();
    a = app();
    m = a->model;
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(2500);
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(3000);
    psk_app_cost(app_priv, &poll, &frame, 0);
    printf("     LIVE at 8,000 pps, before any mark: worst poll %lld us, worst frame %lld us\n", (long long)poll,
           (long long)frame);
    tap_obj(part("mark"));
    CHECK("a mark at 8,000 pps: its evidence opens", wait_evidence(1, 1000) && ev_rows_on(0) > 0);
    k = ev_row_of(0, true);
    seq = k >= 0 ? a->ev_row_seq[k] : 0;
    {
        int64_t end = mono_ms() + 40000;

        while (mono_ms() < end && !(m->c.first_seq > seq + 1u && ev_row_of(0, false) >= 0)) {
            pump(200);
        }
    }
    k = ev_row_of(0, false);
    CHECK("when the buffer has turned, the row of a packet that left it says so in words", seq && m->c.first_seq > seq && k >= 0 &&
                                                                                              containing_in(a->ev_row[k], "! ITS PACKET HAS LEFT THE BUFFER"));
    if (k >= 0) {
        in_view(a->ev_row[k]);
        shot("n1-expired");
        CHECK("it has no chevron and takes no tap", !lv_obj_has_flag(a->ev_row[k], LV_OBJ_FLAG_CLICKABLE) &&
                                                        lv_obj_get_style_opa(a->ev_row_chev[k], LV_PART_MAIN) == LV_OPA_TRANSP);
        tap_obj(a->ev_row[k]);
        pump(200);
        CHECK("a tap on it opens nothing: the page stays", psk_evp_shown(a) && a->cur == PSK_TAB_LIVE && a->insp_seq == 0);
        CHECK("its counts and its words are still on the page", page_is_models());
    }
    /* Eight marks are kept; the ninth replaces the oldest, and the page says so. */
    for (i = 0; i < 8; i++) {
        tap_obj(part("mark"));
        wait_evidence(2 + i, 1000);
    }
    CHECK("nine marks set: eight are held, and the page is Mark 8 of 8", m->nmarks == 9 && m->first_mark == 2 &&
                                                                         wait_evidence(9, 1000) &&
                                                                         strcmp(label_of("evtitle"), "Mark 8 of 8") == 0 &&
                                                                         containing_in(part("marks"), portrait ? "8 MARKS" : "8"));
    CHECK("it says earlier ones were replaced", strstr(label_of("evlimits"), "Earlier ones were replaced") != NULL);
    /* What it costs. A new mark's page is two dozen rows of new text, laid
     * out once: one poll, measured apart. After it the page is asked for
     * once a second and only what changed is written. */
    psk_app_cost(app_priv, NULL, NULL, 1);
    tap_obj(part("mark"));
    wait_evidence(10, 1000);
    pump(1500);
    psk_app_cost(app_priv, &poll, &frame, 0);
    printf("     a new mark's page at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll,
           (long long)frame);
    CHECK("a new mark's page is laid out within one poll of 30 ms", poll > 0 && poll < 30000);
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(3000);
    psk_app_cost(app_priv, &poll, &frame, 0);
    printf("     evidence page at 8,000 pps, eight marks held: worst poll %lld us, worst frame %lld us\n", (long long)poll,
           (long long)frame);
    CHECK("at 8,000 pps with eight marks held the page's poll stays under 4 ms and nothing is dropped",
          poll > 0 && poll < 4000 && m->c.kdrop + m->c.ifdrop == 0);
    tap("STOP");
    wait_state(PPC_STATE_STOPPED, 2500);
    pump(200);
    tap("DISCARD");
    pump(200);
    tap_last("DISCARD");
    {
        bool setup = wait_for("START CAPTURE", 2500);
        int64_t end = mono_ms() + 2500;

        /* The setup returns at once; the helper's leaving, which takes the
         * capture and its marks from the model, is seen a poll or two
         * later. Nothing of the capture shows meanwhile (it is discarding). */
        while (mono_ms() < end && (a->discarding || m->nmarks)) {
            pump(20);
        }
        if (!setup || part_shown("mark") || part_shown("evpage") || m->nmarks) {
            printf("     setup %d, MARK shown %d, evidence shown %d, marks %u, state %d, sheet %d\n", setup,
                   part_shown("mark"), part_shown("evpage"), (unsigned)m->nmarks, (int)m->state, (int)a->sheet_kind);
        }
        CHECK("DISCARD ends it: setup again, no MARK, no mark", setup && !part_shown("mark") && !part_shown("evpage") &&
                                                                    m->nmarks == 0);
    }
    app_stop();
    CHECK("and no helper is left", no_child());
}

/* FLOWS' answers for a helper without the flow engine (below). */
static void fpump(int ms);
static void flows_serve_start(bool helper_answers, bool paints);

/* The poll's cost at 8,000 pps on LIVE and on PACKETS, as figures: no
 * check, so a branch can be measured beside master on the same host
 * (PACKETSHARK_ONLY=cost). */
static void cost_once(void)
{
    int64_t poll_us = 0;
    int64_t frame_us = 0;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:8000:1", 1);
    app_start();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(1500);
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(3000);
    psk_app_cost(app_priv, &poll_us, &frame_us, 0);
    printf("cost: LIVE at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us, (long long)frame_us);
    tap("PACKETS");
    pump(1500);
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(3000);
    psk_app_cost(app_priv, &poll_us, &frame_us, 0);
    printf("cost: PACKETS at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us, (long long)frame_us);
    /* PORT (protocol 11): the tab as the synthetic source leaves it - no
     * switch - asking for its lists once a second. */
    psk_select_tab(app_priv, PSK_TAB_PORT);
    pump(1500);
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(3000);
    psk_app_cost(app_priv, &poll_us, &frame_us, 0);
    printf("cost: PORT at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us, (long long)frame_us);
    /* FLOWS (protocol 12): the tab with the engine's flows (or, from a
     * helper without the engine, a page of 24 put into the model and painted
     * by the poll), asking for its lists once a second. */
    flows_serve_start(((struct psk_app *)app_priv)->model->have_flow, false);
    psk_select_tab(app_priv, PSK_TAB_FLOWS);
    fpump(1500);
    psk_app_cost(app_priv, NULL, NULL, 1);
    fpump(3000);
    psk_app_cost(app_priv, &poll_us, &frame_us, 0);
    printf("cost: FLOWS at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us, (long long)frame_us);
    flows_serve_start(true, true);
    app_stop();
}

/* ---- R4: one NETWORK tab, one list of findings, and the way back ------------------------- *
 *
 * NETWORK before a capture; every finding with its observation and
 * severity, its evidence, its limits and what else it could be; a
 * per-packet finding to its packets, a packet, and Back - to the list, then
 * to NETWORK where it was scrolled, the person's own list filter back; a
 * tab tapped forgets the way back; the summary's lines to their details,
 * RECORD only once written; a new capture forgets the way back too. */

/* What a test saved is gone again: the next test starts from an empty
 * captures folder. */
static void clear_saved(void)
{
    DIR *d = opendir(captures_dir);
    struct dirent *e;
    char path[600];

    while (d && (e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "capture-", 8) == 0) {
            snprintf(path, sizeof(path), "%s/%s", captures_dir, e->d_name);
            unlink(path);
        }
    }
    if (d) {
        closedir(d);
    }
}

/* A summary line's row seam by its line (enum psk_sum_line). */
static const char *sum_row_name(unsigned line)
{
    static char name[4][16];
    static unsigned next;
    char *n = name[next++ % 4];

    snprintf(n, sizeof(name[0]), "sumrow%u", line);
    return n;
}

static bool clickable_part(const char *name)
{
    lv_obj_t *o = part(name);

    return o && lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE);
}

static bool in_page_view(lv_obj_t *obj, lv_obj_t *pg)
{
    lv_area_t o;
    lv_area_t g;

    lv_obj_update_layout(pg);
    lv_obj_get_coords(obj, &o);
    lv_obj_get_coords(pg, &g);
    return o.y1 >= g.y1 && o.y1 < g.y2;
}

static void r4(bool portrait)
{
    struct psk_app *a;
    const struct psk_model *m;
    int32_t y;
    int k = -1;
    unsigned i;
    unsigned sig = 0;
    int ok;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:2000:1", 1);
    app_start();
    a = app();
    m = a->model;
    tap_obj(part("tab3"));
    pump(150);
    CHECK("R4: NETWORK before a capture: its tab lit, and it says where its contents come from",
          psk_net_shown(a) && tab_lit(PSK_TAB_NETWORK) && part_shown("netempty") && !part_shown("netfind0"));
    CHECK("R4: and Back from it is LIVE", app_packetshark.back(app_priv) == 1 && a->cur == PSK_TAB_LIVE);

    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(6500); /* resets, failed lookups and the rest are counted by now */
    psk_set_view(a, (uint8_t)(1u << PPC_CLASS_TCP), "", 0, false); /* the person's own list: TCP */
    pump(200);
    tap_obj(part("tab3"));
    pump(150);
    wait_net(2500);
    pump(300);
    ok = a->nv_nfinds > 0 && !part_shown("netempty");
    for (i = 0; i < a->nv_nfinds; i++) {
        const char *t = lv_label_get_text(a->nv_find_text[i]);

        ok = ok && strstr(t, " \xc2\xb7 ") && (strncmp(t, "! CHECK", 7) == 0 || strncmp(t, "NOTE", 4) == 0) &&
             lv_label_get_text(a->nv_find_sub[i])[0] && lv_label_get_text(a->nv_find_lim[i])[0];
        if (k < 0 && a->nv_finds[i].src == PSK_FS_SIGNAL) {
            k = (int)i;
        }
    }
    if (!ok) {
        dump_in(a->nv_finds_panel);
    }
    CHECK("R4: every finding says what was seen and how much it matters, its evidence, its limits and its doubt", ok);
    CHECK("R4: the per-packet findings are in the same list", k >= 0);
    shot("r4-network");
    if (k >= 0) {
        lv_obj_scroll_to_view_recursive(a->nv_find[k], LV_ANIM_OFF);
        pump(60);
        y = lv_obj_get_scroll_y(a->page[PSK_TAB_NETWORK]);
        sig = a->nv_finds[k].kind;
        tap_obj(a->nv_find[k]);
        pump(300);
        CHECK("R4: a per-packet finding lists its packets alone",
              a->cur == PSK_TAB_PACKETS && a->sigmask == (1u << sig) && wait_rows(1500) && a->origin.set);
        tap_obj(part("row0"));
        wait_packet(0, 1000);
        if (!a->wide) {
            CHECK("R4: a packet opened from it: Back to that list first",
                  app_packetshark.back(app_priv) == 1 && a->cur == PSK_TAB_PACKETS && a->sigmask == (1u << sig));
        }
        ok = app_packetshark.back(app_priv) == 1 && psk_net_shown(a) &&
             abs((int)(lv_obj_get_scroll_y(a->page[PSK_TAB_NETWORK]) - y)) <= 2 &&
             a->classes == (uint8_t)(1u << PPC_CLASS_TCP) && a->sigmask == 0 && !a->origin.set;
        if (!ok) {
            printf("     back: tab %d scroll %d (was %d) classes %u sigmask %u\n", (int)a->cur,
                   (int)lv_obj_get_scroll_y(a->page[PSK_TAB_NETWORK]), (int)y, a->classes, a->sigmask);
        }
        CHECK("R4: then Back to NETWORK where it was scrolled, and the person's own list (TCP) back", ok);
        tap_obj(a->nv_find[k]);
        pump(300);
        tap_obj(part("tab0"));
        pump(100);
        CHECK("R4: a tab tapped forgets the way back", !a->origin.set && a->cur == PSK_TAB_LIVE);
        psk_select_tab(a, PSK_TAB_PACKETS);
        pump(100);
        CHECK("R4: so Back from PACKETS is LIVE again", app_packetshark.back(app_priv) == 1 && a->cur == PSK_TAB_LIVE);
    }

    /* The summary's lines to their details. */
    psk_set_view(a, PPC_CLASSES_ALL, "", 0, false);
    psk_select_tab(a, PSK_TAB_LIVE);
    psk_mark(a);
    pump(1500);
    psk_evp_show(a, false);
    psk_do(a, PSK_ACT_STOP);
    {
        int64_t end = mono_ms() + 2500;

        while (mono_ms() < end && m->state != PPC_STATE_STOPPED) {
            pump(20);
        }
    }
    psk_select_tab(a, PSK_TAB_LIVE);
    pump(400);
    /* The summary's rows by their line (PORT put its line after SEEN, and
     * FLOW its own after PORT's, so FINDINGS, MARKS, LIMITS and RECORD each
     * moved down). */
    ok = summary_on() && clickable_part(sum_row_name(PSK_SUM_SEEN)) && clickable_part(sum_row_name(PSK_SUM_PORT)) &&
         /* FLOWS leads once the helper has counted flows (a helper without the engine sends none) */
         clickable_part(sum_row_name(PSK_SUM_FLOWS)) == (m->have_flow && m->ft.flows > 0) &&
         clickable_part(sum_row_name(PSK_SUM_FINDINGS)) && clickable_part(sum_row_name(PSK_SUM_MARKS)) &&
         !clickable_part(sum_row_name(PSK_SUM_RECORD)) && !clickable_part(sum_row_name(PSK_SUM_DURATION)) &&
         !clickable_part(sum_row_name(PSK_SUM_COVERAGE)) &&
         !lv_obj_has_flag(a->sum_chev[PSK_SUM_FINDINGS], LV_OBJ_FLAG_HIDDEN) &&
         lv_obj_has_flag(a->sum_chev[PSK_SUM_RECORD], LV_OBJ_FLAG_HIDDEN);
    CHECK("R4: after STOP, SEEN, PORT, FLOWS, FINDINGS and MARKS lead on, with a chevron; RECORD only once written", ok);
    CHECK("R4: a line that leads on is at least 40 px high, inside the body",
          target_ok(part(sum_row_name(PSK_SUM_FINDINGS)), 40, "a summary line"));
    shot("r4-summary");
    tap_obj(part(sum_row_name(PSK_SUM_FINDINGS)));
    pump(300);
    CHECK("R4: FINDINGS opens NETWORK at its findings",
          psk_net_shown(a) && in_page_view(a->nv_finds_panel, a->page[PSK_TAB_NETWORK]));
    app_packetshark.back(app_priv);
    pump(100);
    tap_obj(part(sum_row_name(PSK_SUM_MARKS)));
    pump(600);
    CHECK("R4: MARKS opens the newest mark's evidence", psk_evp_shown(a));
    app_packetshark.back(app_priv);
    pump(100);
    tap("SAVE");
    tap_last("SAVE");
    wait_for("SAVED · ", 10000); /* pcapng since EVIDENCE OUT: a host loaded by the full run may take longer */
    pump(300);
    CHECK("R4: once written, RECORD leads to the saved captures", clickable_part(sum_row_name(PSK_SUM_RECORD)));
    tap_obj(part(sum_row_name(PSK_SUM_RECORD)));
    pump(200);
    CHECK("R4: and opens CAPTURES, where they are (EVIDENCE OUT)", psk_cap_shown(a));
    psk_cap_show(a, false);

    /* A new capture forgets the way back. */
    psk_select_tab(a, PSK_TAB_NETWORK);
    pump(100);
    if (k >= 0 && a->nv_nfinds > (unsigned)k) {
        tap_obj(a->nv_find[k]);
        pump(200);
    }
    psk_select_tab(a, PSK_TAB_LIVE);
    tap("NEW CAPTURE");
    pump(100);
    tap_last("NEW CAPTURE");
    pump(600);
    CHECK("R4: NEW CAPTURE forgets the way back, and NETWORK is empty again",
          !a->origin.set && shown("START CAPTURE") && (psk_select_tab(a, PSK_TAB_NETWORK), pump(100), part_shown("netempty")));
    (void)portrait;
    app_stop();
    CHECK("R4: closing leaves no helper", no_child());
    clear_saved();
    CHECK("R4: the captures folder is empty again", saved_files() == 0);
}

/* ---- R5: a saved capture reopened (ADR-016 amendment 6, accepted 2026-12-02) ------------------------ *
 *
 * A capture saved through the app; the saved captures' OPEN and DELETE;
 * OPEN reopens it as a stopped capture of the file's packets with its
 * record read; the header, the banner and the summary say it is a file and
 * what it holds; no SAVE, no MARK, nothing to a companion; NETWORK,
 * PACKETS and INSPECT work on it; CLOSE asks nothing and leaves both files
 * as they were; without its record it says what is not known; FULL is said
 * in the warning tone; a damaged file is refused on setup with why. */

static bool wait_reopened(int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        if (app()->model->reopened && app()->model->state == PPC_STATE_STOPPED) {
            return true;
        }
        pump(20);
    }
    return false;
}

static int saved_index(const char *name)
{
    int i;

    for (i = 0; i < app()->nfiles; i++) {
        if (strcmp(app()->files[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

/* CAPTURES (EVIDENCE OUT) and a file's sheet: its row tapped. Whether the
 * sheet shows that file. */
static bool saved_sheet(const char *name)
{
    int k;

    psk_cap_show(app(), true);
    pump(100);
    k = saved_index(name);
    if (k < 0) {
        return false;
    }
    tap_obj(app()->cap.row[k]);
    return psk_ssheet_shown(app()) && strcmp(app()->cap.file.name, name) == 0;
}

static bool file_as(const char *name, const struct stat *was)
{
    char path[600];
    struct stat sb;

    snprintf(path, sizeof(path), "%s/%s", captures_dir, name);
    return stat(path, &sb) == 0 && sb.st_size == was->st_size && sb.st_mtime == was->st_mtime &&
           (sb.st_mode & 0777) == (was->st_mode & 0777);
}

static void r5(bool portrait)
{
    struct psk_app *a;
    struct psk_model *m;
    char pcap[PPC_SAVE_NAME];
    char json[PPC_SAVE_NAME];
    char path[600];
    struct stat sp;
    struct stat sj;
    uint32_t packets;
    int ok;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:2000:1", 1);
    app_start();
    a = app();
    m = a->model;
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(2500);
    psk_do(a, PSK_ACT_STOP);
    wait_for("STOPPED", 2000);
    tap("SAVE");
    tap_last("SAVE");
    wait_for("SAVED · ", 5000);
    pump(300);
    snprintf(pcap, sizeof(pcap), "%s", m->save_name);
    ppc_record_name_of(pcap, json, sizeof(json));
    packets = m->save_packets;
    snprintf(path, sizeof(path), "%s/%s", captures_dir, pcap);
    ok = stat(path, &sp) == 0;
    snprintf(path, sizeof(path), "%s/%s", captures_dir, json);
    ok = ok && stat(path, &sj) == 0;
    CHECK("R5: a capture and its record saved to reopen", ok && packets > 0);
    psk_do(a, PSK_ACT_NEW);
    pump(100);
    psk_sheet_answer(a, true);
    pump(800);
    ok = saved_sheet(pcap);
    CHECK("R5: each saved capture offers OPEN and DELETE (its sheet in CAPTURES)",
          ok && containing_in(part("ssopen"), "OPEN") && containing_in(part("ssdelete"), "DELETE") &&
              target_ok(part("ssopen"), 56, "OPEN") && target_ok(part("ssdelete"), 56, "DELETE"));
    shot("r5-saved");
    tap_obj(part("ssopen"));
    ok = wait_reopened(6000);
    CHECK("R5: OPEN reopens it: a stopped capture of the file's packets, its record read and its own",
          ok && m->ro.rec == 1 && m->ro.version == RECORD_SCHEMA && strcmp(m->ro.name, pcap) == 0 && m->c.seen == packets &&
              !psk_ssheet_shown(a) && !psk_cap_shown(a));
    pump(400);
    CHECK("R5: the header says a saved capture is reopened", hint_is("REOPENED · SAVED CAPTURE"));
    CHECK("R5: the banner names the file and says HEADERS ONLY",
          containing_in(app_body, "REOPENED · HEADERS ONLY · ") != NULL);
    ok = summary_on() && summary_says(PSK_SUM_RECORD, "RECORD READ (SCHEMA " RECORD_SCHEMA_TEXT ")") &&
         summary_says(PSK_SUM_LIMITS, "REOPENED FROM A FILE") && summary_says(PSK_SUM_COVERAGE, "PACKETS IN THE FILE") &&
         summary_says(PSK_SUM_DURATION, "STOPPED BY YOU");
    CHECK("R5: the summary takes how it was made and seen from the record", ok);
    CHECK("R5: no SAVE and no MARK; CLOSE in DISCARD's place",
          !shown("SAVE") && !part_shown("mark") && shown("CLOSE") && !psk_key(a, 'm') && !psk_mark_offered(a));
    CHECK("R5: a companion is told of no capture", remote_is("idle", "none"));
    CHECK("R5: a reopened capture holds no turn of the display: its file is on disk", !g_turn_hold);
    shot("r5-reopened");

    /* NETWORK, PACKETS and INSPECT on the file */
    tap_obj(part("tab3"));
    pump(200);
    wait_net(2500);
    CHECK("R5: NETWORK reads the file's network", psk_net_shown(a) && m->have_net_lists && m->net.nhosts > 0);
    tap_obj(part("tab1"));
    pump(300);
    ok = wait_rows(2000);
    tap_obj(part("row0"));
    CHECK("R5: PACKETS lists it, and a packet opens in INSPECT", ok && wait_packet(0, 1500) && psk_inspect_visible(a));
    if (!a->wide) {
        app_packetshark.back(app_priv);
    }
    app_packetshark.back(app_priv);
    pump(100);

    /* FULL said in the warning tone (the record's keep, as the helper read it) */
    m->ro.keep = PPC_KEEP_FULL;
    psk_live_paint(a, PSK_CHANGED_STATE);
    pump(60);
    CHECK("R5: a FULL capture is said to be one, in the warning tone",
          containing_in(app_body, "! REOPENED FULL CAPTURE: PAYLOAD, AS SAVED") != NULL);
    m->ro.keep = PPC_KEEP_HEADERS;

    /* CLOSE: nothing asked, nothing lost */
    psk_select_tab(a, PSK_TAB_LIVE);
    tap("CLOSE");
    pump(800);
    CHECK("R5: CLOSE asks nothing and returns to setup", a->sheet_kind == PSK_SHEET_NONE && shown("START CAPTURE") &&
                                                           !psk_reopened(a));
    CHECK("R5: both files are as they were", file_as(pcap, &sp) && file_as(json, &sj));

    /* Without its record */
    snprintf(path, sizeof(path), "%s/%s", captures_dir, json);
    unlink(path);
    saved_sheet(pcap);
    tap_obj(part("ssopen"));
    ok = wait_reopened(6000);
    pump(300);
    CHECK("R5: without its record it opens, and says what is not known",
          ok && m->ro.rec == 0 && summary_says(PSK_SUM_RECORD, "! NO RECORD BESIDE IT") &&
              summary_says(PSK_SUM_COVERAGE, "NOT KNOWN WITHOUT ITS RECORD") &&
              containing_in(app_body, "! REOPENED WITHOUT ITS RECORD: IT MAY HOLD PAYLOAD") != NULL);
    shot("r5-norecord");
    psk_do(a, PSK_ACT_DISCARD);
    pump(800);

    /* A damaged file */
    snprintf(path, sizeof(path), "%s/capture-20200101-000001.pcap", captures_dir);
    {
        FILE *f = fopen(path, "wb");

        if (f) {
            fputs("not a capture, not at all, and long enough to be read as one", f);
            fclose(f);
        }
        chmod(path, 0600);
    }
    saved_sheet("capture-20200101-000001.pcap");
    tap_obj(part("ssopen"));
    {
        int64_t end = mono_ms() + 4000;

        while (mono_ms() < end && !a->notice[0]) {
            pump(20);
        }
    }
    pump(300);
    CHECK("R5: a damaged file is refused on setup, saying why, and nothing of it shown",
          strstr(a->notice, "NOT REOPENED: THE FILE IS DAMAGED") != NULL && shown("START CAPTURE") && !m->reopened);
    shot("r5-refused");
    (void)portrait;
    app_stop();
    CHECK("R5: closing leaves no helper", no_child());
    clear_saved();
}

/* ---- PORT (protocol 11; docs/apps/packetshark/PORT.md §7, DS §59.14) ------------------------------------ *
 *
 * The tab and the keys in the screen's order (LIVE, PORT, NETWORK, PACKETS),
 * AIR without PORT; LIVE's PORT line, asking for no list; the tab asking
 * once a second while it shows and never otherwise; listening; a full
 * identity and answer put into the model as the helper words them (the
 * synthetic source has no switch): the headline, the chips, the tiles and
 * their kinds, TO CHECK, NEIGHBOURS, IPv6, the limits; a tile's sheet, a
 * packet from it and Back, LIST and Back, the headline's packet and Back,
 * an event's sheet; Wi-Fi's words; the summary's line; both shapes, three
 * text sizes, every theme, nothing clipped, every target a finger's. Alone
 * with PACKETSHARK_ONLY=port (PACKETSHARK_SHAPE=portrait or landscape). */

#define PORT_REQ 0x7f000000u

/* A verdict word on PORT (amendment 7, rule 45; tests/psk_port_test.c's
 * list): matched at the start of a word, as RFC 4861's DEFAULT router is no
 * fault; EAP-Failure is a protocol message's name. */
static int port_verdicts(lv_obj_t *obj)
{
    static const char *const never[] = { "MISSING", "UNANSWERED", "NOT ANSWERED", "NO REPLY", "NO ANSWER", "FAULT",
                                         "BROKEN",  "FAILED",     "SCORE",        "CONFIDENCE", "HEALTH",  "LIKELY",
                                         "PROBABLY", "DIAGNOS",   "MISCONFIG",    "%" };
    int n = 0;
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        char up[1400];
        const char *t = lv_label_get_text(obj);
        const char *f;
        size_t k;

        for (k = 0; t[k] && k + 1 < sizeof(up); k++) {
            up[k] = (char)(t[k] >= 'a' && t[k] <= 'z' ? t[k] - 'a' + 'A' : t[k]);
        }
        up[k] = '\0';
        for (i = 0; i < sizeof(never) / sizeof(never[0]); i++) {
            for (f = strstr(up, never[i]); f; f = strstr(f + 1, never[i])) {
                if (f == up || !((f[-1] >= 'A' && f[-1] <= 'Z') || (f[-1] >= '0' && f[-1] <= '9'))) {
                    printf("     '%s' on PORT: '%s'\n", never[i], t);
                    n++;
                    break;
                }
            }
        }
        for (f = strstr(up, "FAILURE"); f; f = strstr(f + 1, "FAILURE")) {
            if (f - up < 4 || strncmp(f - 4, "EAP-", 4) != 0) {
                printf("     'FAILURE' on PORT: '%s'\n", t);
                n++;
            }
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n += port_verdicts(lv_obj_get_child(obj, (int32_t)i));
    }
    return n;
}

/* An identity, totals and one whole answer to `port`, as the helper words
 * them, put into the model and painted. Its packets are the capture's own
 * (the buffer holds them). conflict: two routers disagree, a warning. */
static void port_show(bool conflict)
{
    static uint32_t req = PORT_REQ;
    struct psk_app *a = app();
    struct psk_model *m = a->model;
    uint32_t s = m->c.first_seq ? m->c.first_seq : 1;
    struct ppc_evt e;
    unsigned k;

    /* Nothing older is waited for: the answer below is the newest. */
    a->port_due = false;
    a->port_asked = false;
    m->want_port = ++req;

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT;
    e.u.port.joined = PPC_PJ_TRIED | PPC_PJ_ALL;
    e.u.port.lldp = 4;
    e.u.port.stp = 6;
    e.u.port.stp_tc = 1;
    e.u.port.eapol = 4;
    e.u.port.eap_req = 3;
    e.u.port.nbrs = 2;
    e.u.port.bridges = 1;
    e.u.port.tagged = 12;
    e.u.port.untagged = 4000;
    e.u.port.vlans = 1;
    e.u.port.ra = 5;
    e.u.port.routers = 2;
    e.u.port.prefixes = 1;
    e.u.port.events_warn = conflict ? 1 : 0;
    e.u.port.events_note = 2;
    psk_model_apply(m, &e, mono_ms());

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_ID;
    e.u.port_id.src = PPC_PS_LLDP;
    e.u.port_id.seq = s + 10;
    e.u.port_id.last_us = m->c.elapsed_ms * 1000u > 12000000u ? m->c.elapsed_ms * 1000u - 12000000u : 0;
    e.u.port_id.ttl_s = 120;
    snprintf(e.u.port_id.name, sizeof(e.u.port_id.name), "SW-ACCESS-12");
    snprintf(e.u.port_id.chassis, sizeof(e.u.port_id.chassis), "00:00:5e:00:53:cc");
    snprintf(e.u.port_id.port, sizeof(e.u.port_id.port), "Gi1/0/14");
    snprintf(e.u.port_id.port_desc, sizeof(e.u.port_id.port_desc), "Floor 2 desk 14");
    e.u.port_id.vlan = 20;
    e.u.port_id.voice_vlan = 30;
    e.u.port_id.poe = PPC_POE_ADVERTISED | PPC_POE_PSE | PPC_POE_SUPPORTED | PPC_POE_ENABLED | PPC_POE_CLASS | PPC_POE_ALLOC;
    e.u.port_id.poe_class = 4;
    e.u.port_id.poe_alloc_dw = 154;
    e.u.port_id.nbrs = 2;
    psk_model_apply(m, &e, mono_ms());

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_BEGIN;
    e.u.port_head.req = req;
    e.u.port_head.now_us = m->c.elapsed_ms * 1000u;
    e.u.port_head.listen_ms = m->c.elapsed_ms;
    e.u.port_head.joined = PPC_PJ_TRIED | PPC_PJ_ALL;
    e.u.port_head.wired = 1;
    psk_model_apply(m, &e, mono_ms());
    for (k = 0; k < 2; k++) {
        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_PORT_NBR;
        e.u.port_nbr.proto = PPC_L2C_LLDP;
        e.u.port_nbr.nflags = k ? 0 : PPC_PN_PRIMARY;
        snprintf(e.u.port_nbr.mac, sizeof(e.u.port_nbr.mac), "%s", k ? "00:00:5e:00:53:33" : "00:00:5e:00:53:12");
        e.u.port_nbr.seq = s + 10 + k;
        e.u.port_nbr.count = 4;
        e.u.port_nbr.ttl_s = 120;
        snprintf(e.u.port_nbr.chassis, sizeof(e.u.port_nbr.chassis), "00:00:5e:00:53:cc");
        snprintf(e.u.port_nbr.port, sizeof(e.u.port_nbr.port), "Gi1/0/14");
        snprintf(e.u.port_nbr.port_desc, sizeof(e.u.port_nbr.port_desc), "Floor 2 desk 14");
        snprintf(e.u.port_nbr.name, sizeof(e.u.port_nbr.name), "%s", k ? "SEP00005E005333" : "SW-ACCESS-12");
        e.u.port_nbr.caps = k ? PPC_CAP_PHONE : PPC_CAP_BRIDGE | PPC_CAP_ROUTER;
        e.u.port_nbr.pvid = 20;
        e.u.port_nbr.voice_vlan = 30;
        e.u.port_nbr.voice_prio = 5;
        e.u.port_nbr.voice_dscp = 46;
        e.u.port_nbr.poe = PPC_POE_ADVERTISED | PPC_POE_CLASS | PPC_POE_ALLOC;
        e.u.port_nbr.poe_class = 4;
        e.u.port_nbr.poe_alloc_dw = 154;
        e.u.port_nbr.mau_type = k ? 0 : 30;
        e.u.port_nbr.macphy = 0x07;
        psk_model_apply(m, &e, mono_ms());
    }
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_STP;
    snprintf(e.u.port_stp.bridge, sizeof(e.u.port_stp.bridge), "8000.00:00:5e:00:53:cc");
    snprintf(e.u.port_stp.root, sizeof(e.u.port_stp.root), "1000.00:00:5e:00:53:01");
    snprintf(e.u.port_stp.mac, sizeof(e.u.port_stp.mac), "00:00:5e:00:53:12");
    e.u.port_stp.root_cost = 4;
    e.u.port_stp.port_id = 0x800e;
    e.u.port_stp.version = 2;
    e.u.port_stp.bflags = 0x0c | PPC_STP_FLAG_FORWARDING;
    e.u.port_stp.hello_ms = 2000;
    e.u.port_stp.count = 6;
    e.u.port_stp.tc = 1;
    e.u.port_stp.seq = s + 12;
    psk_model_apply(m, &e, mono_ms());
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_DOT1X;
    e.u.port_dot1x.frames = 4;
    e.u.port_dot1x.requests = 3;
    e.u.port_dot1x.id_requests = 3;
    e.u.port_dot1x.methods_n = 1;
    e.u.port_dot1x.method[0] = 25;
    snprintf(e.u.port_dot1x.auth_mac, sizeof(e.u.port_dot1x.auth_mac), "00:00:5e:00:53:12");
    e.u.port_dot1x.seq = s + 13;
    psk_model_apply(m, &e, mono_ms());
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_VLAN;
    e.u.port_vlan.vid = 30;
    e.u.port_vlan.prios = 1u << 5;
    e.u.port_vlan.frames = 12;
    e.u.port_vlan.seq = s + 14;
    psk_model_apply(m, &e, mono_ms());
    for (k = 0; k < 2; k++) {
        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_PORT_RTR;
        snprintf(e.u.port_rtr.ip, sizeof(e.u.port_rtr.ip), "%s", k ? "fe80::2" : "fe80::1");
        snprintf(e.u.port_rtr.mac, sizeof(e.u.port_rtr.mac), "%s", k ? "02:00:00:00:00:02" : "00:00:5e:00:53:01");
        e.u.port_rtr.raflags = k && conflict ? PPC_RA_M | PPC_RA_O : PPC_RA_O;
        e.u.port_rtr.rflags = k && conflict ? PPC_PR_CONFLICT : 0;
        e.u.port_rtr.lifetime_s = 1800;
        e.u.port_rtr.mtu = 1500;
        e.u.port_rtr.prefixes_n = 1;
        e.u.port_rtr.count = 3;
        e.u.port_rtr.seq = s + 15 + k;
        psk_model_apply(m, &e, mono_ms());
    }
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_PFX;
    snprintf(e.u.port_pfx.prefix, sizeof(e.u.port_pfx.prefix), "2001:db8:1::");
    e.u.port_pfx.len = 64;
    e.u.port_pfx.pflags = PPC_PFX_L | PPC_PFX_A;
    e.u.port_pfx.valid_s = 2592000;
    e.u.port_pfx.preferred_s = 604800;
    snprintf(e.u.port_pfx.router, sizeof(e.u.port_pfx.router), "fe80::1");
    e.u.port_pfx.routers = 1;
    e.u.port_pfx.seq = s + 15;
    psk_model_apply(m, &e, mono_ms());
    {
        static const struct {
            uint8_t kind;
            uint8_t sev;
            const char *a;
            const char *b;
        } ev[] = {
            { PPC_PK_RA_CONFLICT, PPC_NS_WARN, "fe80::2", "fe80::1" },
            { PPC_PK_DOT1X_ASKED, PPC_NS_NOTE, "", "" },
            { PPC_PK_VLAN_TAGGED, PPC_NS_NOTE, "", "" },
        };

        for (k = conflict ? 0 : 1; k < sizeof(ev) / sizeof(ev[0]); k++) {
            memset(&e, 0, sizeof(e));
            e.kind = PPC_EVT_PORT_EVT;
            e.u.port_evt.kind = ev[k].kind;
            e.u.port_evt.sev = ev[k].sev;
            e.u.port_evt.count = 1;
            e.u.port_evt.seq = s + 16 + k;
            e.u.port_evt.seq2 = k == 0 ? s + 15 : 0;
            e.u.port_evt.first_us = 2000000u + k;
            e.u.port_evt.last_us = 3000000u;
            snprintf(e.u.port_evt.a, sizeof(e.u.port_evt.a), "%s", ev[k].a);
            snprintf(e.u.port_evt.b, sizeof(e.u.port_evt.b), "%s", ev[k].b);
            snprintf(e.u.port_evt.mac, sizeof(e.u.port_evt.mac), "%s", k == 0 ? "02:00:00:00:00:02" : "00:00:5e:00:53:12");
            e.u.port_evt.v1 = k == 0 ? 1 : 30;
            psk_model_apply(m, &e, mono_ms());
        }
    }
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_END;
    e.u.port_head.req = req;
    if (!(psk_model_apply(m, &e, mono_ms()) & PSK_CHANGED_PORTLIST)) {
        printf("     the answer was not taken\n");
    }
    psk_port_paint(a);
    if (psk_dsheet_shown(a) && a->ds_kind == PSK_DIAG_PORT) {
        psk_dsheet_paint(a);
    }
    psk_live_paint(a, PSK_CHANGED_PORT);
    pump(120);
}

/* The page says what the words module says of the model now. */
static bool port_page_is_models(void)
{
    struct psk_app *a = app();
    const struct psk_model *m = a->model;
    struct psk_port_hero h;
    struct psk_port_tile t;
    char chips[PSK_PORT_CHIPS][24];
    char b[1400];
    unsigned i;
    bool ok;

    psk_port_hero(m, (unsigned)a->cfilter, &h);
    ok = strcmp(label_of("portname"), h.name) == 0 && strcmp(label_of("portdesc"), h.desc) == 0 &&
         strcmp(lv_label_get_text(a->pt_from_text), h.from) == 0 && (!h.port[0] || strcmp(label_of("portid"), h.port) == 0) &&
         part_shown("portid") == (h.port[0] != '\0');
    psk_port_chips(m, chips);
    for (i = 0; i < PSK_PORT_CHIPS; i++) {
        char n[16];

        snprintf(n, sizeof(n), "portchip%u", i);
        ok = ok && part_shown(n) == (chips[i][0] != '\0') && strcmp(lv_label_get_text(a->pt_chip_word[i]), chips[i]) == 0;
    }
    for (i = 0; i < PSK_PORT_TILES; i++) {
        psk_port_tile(m, (unsigned)a->cfilter, i, &t);
        ok = ok && strcmp(lv_label_get_text(a->pt_tile_title[i]), t.title) == 0 &&
             strcmp(lv_label_get_text(a->pt_tile_tag[i]), psk_port_tag_word(t.tag)) == 0 &&
             strstr(lv_label_get_text(a->pt_tile_value[i]), t.value) != NULL &&
             strcmp(lv_label_get_text(a->pt_tile_sub[i]), t.sub) == 0;
    }
    ok = ok && strcmp(label_of("portlimits"), psk_port_limits(m, (unsigned)a->cfilter, b, sizeof(b))) == 0;
    if (!ok) {
        printf("     the page: '%s' / '%s' / '%s'\n", label_of("portid"), label_of("portname"),
               lv_label_get_text(a->pt_from_text));
    }
    return ok;
}

/* Every PORT target a finger's (POCKETUI_TOUCH_MIN each way; the tiles
 * PSK_PT_TILE_H high), inside the body and clear of the corners. */
static int port_targets(void)
{
    struct psk_app *a = app();
    int bad = 0;
    unsigned i;

    if (!lv_obj_has_flag(a->pt_from, LV_OBJ_FLAG_HIDDEN)) {
        bad += !target_ok(in_view(a->pt_from), POCKETUI_TOUCH_MIN, "where it came from");
    }
    for (i = 0; i < PSK_PORT_CHIPS; i++) {
        if (!lv_obj_has_flag(a->pt_chip[i], LV_OBJ_FLAG_HIDDEN)) {
            bad += !target_ok(in_view(a->pt_chip[i]), POCKETUI_TOUCH_MIN, lv_label_get_text(a->pt_chip_word[i]));
        }
    }
    for (i = 0; i < PSK_PORT_TILES; i++) {
        bad += !target_ok(in_view(a->pt_tile[i]), PSK_PT_TILE_H, lv_label_get_text(a->pt_tile_title[i]));
    }
    for (i = 0; i < a->pt_nfinds; i++) {
        bad += !target_ok(in_view(a->pt_find[i]), POCKETUI_TOUCH_MIN, "an event");
    }
    for (i = 0; i < PSK_PT_NBRS; i++) {
        if (part_shown("portnbrs") && !lv_obj_has_flag(a->pt_nbr[i], LV_OBJ_FLAG_HIDDEN)) {
            bad += !target_ok(in_view(a->pt_nbr[i]), POCKETUI_TOUCH_MIN, "a neighbour");
        }
    }
    for (i = 0; i < PSK_PT_RTRS; i++) {
        if (!lv_obj_has_flag(a->pt_rtr[i], LV_OBJ_FLAG_HIDDEN)) {
            bad += !target_ok(in_view(a->pt_rtr[i]), POCKETUI_TOUCH_MIN, "a router");
        }
    }
    lv_obj_scroll_to_y(a->page[PSK_TAB_PORT], 0, LV_ANIM_OFF);
    pump(40);
    return bad;
}

/* Nothing on PORT clipped, overlapping or cut by a box around it, at every
 * text size; the port id as large as fits. Ends at Small. */
static int port_sizes(const char *what)
{
    struct psk_app *a = app();
    int bad = 0;
    int k;

    for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
        char where[96];
        int n;
        int32_t room;

        pos_theme_select_text_size((enum pos_text_size)k);
        pump(150);
        psk_port_paint(a);
        pump(60);
        snprintf(where, sizeof(where), "PORT %s, %s", what, pos_text_size_name((enum pos_text_size)k));
        lv_obj_scroll_to_y(a->page[PSK_TAB_PORT], 0, LV_ANIM_OFF);
        n = audit_page() + dots_wrapped(app_body) + cut_on_screen(a, where);
        room = lv_obj_get_content_width(a->pt_hero);
        if (part_shown("portid") && a->pt_port_role != POS_STYLE_TITLE &&
            pocketui_text_width(a->pt_port, lv_label_get_text(a->pt_port)) > room) {
            printf("     %s: the port id is wider than the headline\n", where);
            n++;
        }
        if (n) {
            printf("     %s: %d issue(s)\n", where, n);
        }
        bad += n;
        if (k == POS_TEXT_SIZE_LARGE) {
            char s[64];

            snprintf(s, sizeof(s), "port-%s-large", what);
            shot(s);
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(150);
    psk_port_paint(a);
    pump(60);
    return bad;
}

/* The sheet's first line that goes where `go` says, or -1. */
static int sheet_line(unsigned go)
{
    const struct psk_app *a = app();
    unsigned i;

    for (i = 0; i < a->ds_n; i++) {
        if (a->ds_lines[i].go == go) {
            return (int)i;
        }
    }
    return -1;
}

static void port_part(bool portrait)
{
    struct psk_app *a;
    struct psk_model *m;
    enum psk_tab order[PSK_TAB_COUNT];
    lv_area_t t0;
    lv_area_t t1;
    lv_area_t t2;
    lv_area_t t3;
    char b[256];
    const char *word = "";
    uint32_t w;
    int32_t y;
    int k;
    int ok;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:400:1", 1);
    app_start();
    a = app();
    m = a->model;

    /* the tabs and the keys */
    lv_obj_update_layout(a->frame);
    lv_obj_get_coords(part("tab0"), &t0);
    lv_obj_get_coords(part("tab4"), &t1);
    lv_obj_get_coords(part("tab3"), &t2);
    lv_obj_get_coords(part("tab1"), &t3);
    CHECK("PORT: the tabs as the screen has them: LIVE, PORT, NETWORK, (FLOWS,) PACKETS",
          part_shown("tab4") && t0.x2 < t1.x1 && t1.x2 < t2.x1 && t2.x2 < t3.x1 && t0.y1 == t1.y1 &&
              psk_screen_tabs(a, order) == 5 && order[1] == PSK_TAB_PORT && order[3] == PSK_TAB_FLOWS &&
              containing_in(part("tab4"), "PORT"));
    CHECK("PORT: its tab is a navigation row, 72 px or 92 wide, inside the body",
          target_ok(part("tab4"), top_h(), "the PORT tab") && lv_area_get_height(&t1) == top_h());
    ok = psk_key(a, '2') && a->cur == PSK_TAB_PORT && tab_lit(PSK_TAB_PORT);
    ok = ok && psk_key(a, '3') && a->cur == PSK_TAB_NETWORK && psk_key(a, '5') && a->cur == PSK_TAB_PACKETS;
    ok = ok && psk_key(a, '1') && a->cur == PSK_TAB_LIVE && psk_key(a, LV_KEY_NEXT) && a->cur == PSK_TAB_PORT;
    ok = ok && psk_key(a, LV_KEY_NEXT) && a->cur == PSK_TAB_NETWORK && psk_key(a, LV_KEY_NEXT) &&
         a->cur == PSK_TAB_FLOWS && psk_key(a, LV_KEY_NEXT) && a->cur == PSK_TAB_PACKETS && psk_key(a, LV_KEY_NEXT) &&
         a->cur == PSK_TAB_LIVE;
    CHECK("PORT: keys 1 to 5 and Tab follow the screen's order", ok);
    psk_key(a, '2');
    pump(100);
    CHECK("PORT before a capture: it says where its contents come from, and asks the helper nothing",
          psk_port_shown(a) && part_shown("portempty") && !part_shown("porthero") && m->want_port == 0);
    shot("port-empty");
    CHECK("PORT: Back from it is LIVE", app_packetshark.back(app_priv) == 1 && a->cur == PSK_TAB_LIVE);
    tap("air0");
    pump(100);
    ok = !part_shown("tab4") && psk_screen_tabs(a, order) == 3 && psk_key(a, '2') && a->cur == PSK_TAB_NETWORK &&
         psk_key(a, '3') && a->cur == PSK_TAB_PACKETS && !psk_key(a, '4');
    psk_select_tab(a, PSK_TAB_PORT);
    CHECK("AIR chosen: no PORT tab, the keys as before (LIVE, NETWORK, PACKETS), PORT not selectable",
          ok && a->cur != PSK_TAB_PORT);
    psk_key(a, '1');
    tap("synth0");
    pump(100);
    CHECK("Ethernet chosen again: PORT is back", part_shown("tab4"));

    /* a capture: LIVE's line, then the tab asking */
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(1500);
    {
        unsigned sev = psk_port_live(m, (unsigned)a->cfilter, b, sizeof(b), &word);

        ok = part_shown("portline") && strncmp(lv_label_get_text(a->port_text), b, 12) == 0 &&
             containing_in(part("portline"), "PORT") && strcmp(lv_label_get_text(a->port_sev), word) == 0;
        CHECK("LIVE: a PORT line first among the diagnosis lines, from the model's words",
              ok && lv_obj_get_index(a->port_row) == 0 && lv_obj_get_parent(a->port_row) == a->diag_box);
        (void)sev;
    }
    if (!m->have_port_id) {
        CHECK("LIVE: listening, with the time listened", strncmp(lv_label_get_text(a->port_text), "LISTENING FOR THE SWITCH", 24) == 0);
    }
    CHECK("LIVE: the PORT line is a finger's target", target_ok(in_view(part("portline")), POCKETUI_TOUCH_MIN, "LIVE's PORT line"));
    CHECK("LIVE alone asks the helper for no PORT list", m->want_port == 0);
    shot("port-live");
    tap_obj(part("portline"));
    pump(300);
    w = m->want_port;
    CHECK("its tap opens PORT, which asks the helper for its lists", psk_port_shown(a) && tab_lit(PSK_TAB_PORT) && w != 0);
    pump(1300);
    CHECK("and asks again each second while it shows", m->want_port != w);
    /* listening: nothing heard yet, said as the model has it then (the
     * synthetic source has a switch, so its lists and totals are put back
     * to nothing as well, and the page is read before the next answer) */
    m->have_port_id = false;
    memset(&m->pid, 0, sizeof(m->pid));
    m->have_port_lists = false;
    memset(&m->port, 0, sizeof(m->port));
    memset(&m->pt, 0, sizeof(m->pt));
    psk_port_paint(a);
    CHECK("listening: LISTENING FOR THE SWITCH, the time listened, what to expect",
          strcmp(label_of("portname"), "LISTENING FOR THE SWITCH") == 0 && strstr(label_of("portdesc"), "LISTENED ") &&
              strstr(label_of("portdesc"), "SWITCHES USUALLY ANNOUNCE EVERY 30 S") && !part_shown("portid") &&
              !part_shown("portfrom") && port_page_is_models());
    CHECK("listening: no BPDU and no 802.1X said as what was not seen, never as a fault",
          containing_in(part("porttile4"), "NO BPDU SEEN") && containing_in(part("porttile4"), "ORDINARY FOR AN ACCESS PORT") &&
              containing_in(part("porttile3"), "NO 802.1X SEEN") && port_verdicts(part("portpage")) == 0);
    shot("port-listening");
    psk_tab_tapped(a, PSK_TAB_LIVE);
    pump(200);
    w = m->want_port;
    pump(1400);
    CHECK("PORT not showing: nothing more is asked", m->want_port == w);

    /* stopped, and a full identity and answer */
    psk_do(a, PSK_ACT_STOP);
    wait_state(PPC_STATE_STOPPED, 2500);
    psk_select_tab(a, PSK_TAB_PORT);
    pump(700);
    port_show(false);
    CHECK("heard: the port id large, the switch's name, its description, where it came from and its packet",
          strcmp(label_of("portid"), "Gi1/0/14") == 0 && strcmp(label_of("portname"), "SW-ACCESS-12") == 0 &&
              strcmp(label_of("portdesc"), "Floor 2 desk 14") == 0 &&
              strstr(lv_label_get_text(a->pt_from_text), "ADVERTISED BY LLDP") &&
              strstr(lv_label_get_text(a->pt_from_text), "PACKET ") && a->pt_seq == m->pid.seq &&
              lv_obj_has_flag(a->pt_from, LV_OBJ_FLAG_CLICKABLE) && port_page_is_models());
    CHECK("heard: the port id in HERO_48 where it fits (Small)", a->pt_port_role == POS_STYLE_HERO_48);
    CHECK("heard: the chips VLAN 20, VOICE 30, POE 15.4 W, 802.1X ASKED",
          strcmp(lv_label_get_text(a->pt_chip_word[0]), "VLAN 20") == 0 &&
              strcmp(lv_label_get_text(a->pt_chip_word[1]), "VOICE 30") == 0 &&
              strcmp(lv_label_get_text(a->pt_chip_word[2]), "POE 15.4 W") == 0 &&
              strcmp(lv_label_get_text(a->pt_chip_word[3]), "802.1X ASKED") == 0);
    ok = 1;
    for (k = 0; k < PSK_PORT_TILES; k++) {
        const char *tag = lv_label_get_text(a->pt_tile_tag[k]);

        ok = ok && (strcmp(tag, "ADVERTISED") == 0 || strcmp(tag, "SEEN") == 0 || strcmp(tag, "INFERRED") == 0) &&
             lv_obj_get_height(a->pt_tile[k]) >= PSK_PT_TILE_H;
    }
    CHECK("the six tiles, each saying its kind, at least 88 px high", ok &&
                                                                            strcmp(label_of("portvalue1"), "VLAN 20") == 0 &&
                                                                            strcmp(label_of("porttag1"), "ADVERTISED") == 0 &&
                                                                            strcmp(label_of("porttag0"), "SEEN") == 0 &&
                                                                            strcmp(label_of("portvalue2"), "15.4 W") == 0);
    CHECK("TO CHECK: the events in three lines; NEIGHBOURS with a station; IPv6's routers",
          part_shown("portfind0") && containing_in(part("portfind0"), "NOTE \xc2\xb7 ") && part_shown("portnbrs") &&
              part_shown("portnbr1") && containing_in(part("portnbr1"), "A STATION") && part_shown("portrtr0") &&
              part_shown("portrtr1") && containing_in(part("portv6"), "2001:db8:1::/64"));
    CHECK("no verdict word on the page", port_verdicts(part("portpage")) == 0);
    CHECK("every PORT target a finger's, inside the body", port_targets() == 0);
    shot("port-full");
    CHECK("every text size: nothing on PORT clipped, overlapping or cut, the port id as large as fits",
          port_sizes("full") == 0);
    {
        int bad = 0;
        int t;
        int md;

        for (t = 0; t < pos_theme_count(); t++) {
            for (md = 0; md < POS_MODE_COUNT; md++) {
                char why[96];
                int n;

                pos_theme_select(pos_theme_at(t)->id, pos_mode_name((enum pos_mode)md), why, sizeof(why));
                pump(60);
                n = audit_page();
                if (n) {
                    printf("     theme %s %s: %d issue(s)\n", pos_theme_at(t)->id, pos_mode_name((enum pos_mode)md), n);
                }
                bad += n;
            }
        }
        {
            char why[96];

            pos_theme_select("doors", "normal", why, sizeof(why));
            pump(60);
        }
        CHECK("every theme and display mode: nothing on PORT clipped or overlapping", bad == 0);
    }

    /* a tile's sheet, its packet and Back, its list and Back */
    lv_obj_scroll_to_view_recursive(a->pt_tile[PSK_TILE_VLAN], LV_ANIM_OFF);
    pump(60);
    y = lv_obj_get_scroll_y(a->page[PSK_TAB_PORT]);
    tap_obj(part("porttile1"));
    pump(200);
    port_show(false);
    CHECK("a tile opens its sheet: each line says its kind, the advertised VLAN first",
          psk_dsheet_shown(a) && a->ds_kind == PSK_DIAG_PORT && a->ds_port.tile == PSK_TILE_VLAN &&
              strcmp(label_of("dtag0"), "ADVERTISED") == 0 && containing_in(part("dline0"), "PORT VLAN 20") &&
              port_verdicts(a->dsheet) == 0);
    shot("port-sheet");
    k = sheet_line(PSK_GO_OPEN);
    if (k >= 0) {
        char n[16];

        snprintf(n, sizeof(n), "dline%d", k);
        tap_obj(part(n));
    }
    CHECK("its evidence opens the packet in INSPECT", k >= 0 && wait_packet(0, 1500) && psk_inspect_visible(a) &&
                                                          a->origin.set && a->origin.tab == PSK_TAB_PORT);
    shot("port-inspect");
    ok = app_packetshark.back(app_priv) == 1;
    pump(150);
    CHECK("Back returns to PORT with its sheet as it was", ok && psk_port_shown(a) && psk_dsheet_shown(a) &&
                                                                a->ds_kind == PSK_DIAG_PORT && a->ds_port.tile == PSK_TILE_VLAN);
    port_show(false);
    k = sheet_line(PSK_GO_HOST);
    if (k >= 0) {
        char n[16];

        snprintf(n, sizeof(n), "dline%d", k);
        tap_obj(part(n));
        pump(400);
    }
    CHECK("LIST: the switch's packets in PACKETS, FILTER BY its MAC",
          k >= 0 && a->cur == PSK_TAB_PACKETS && strcmp(a->host, "00:00:5e:00:53:12") == 0 && a->origin.set);
    shot("port-list");
    ok = app_packetshark.back(app_priv) == 1;
    pump(150);
    CHECK("Back returns to PORT's sheet, the person's list as it was", ok && psk_port_shown(a) && psk_dsheet_shown(a) &&
                                                                         a->host[0] == '\0');
    ok = app_packetshark.back(app_priv) == 1;
    pump(100);
    CHECK("Back closes the sheet: PORT where it was scrolled",
          ok && !psk_dsheet_shown(a) && psk_port_shown(a) && abs((int)(lv_obj_get_scroll_y(a->page[PSK_TAB_PORT]) - y)) <= 2);

    /* the headline's packet */
    lv_obj_scroll_to_y(a->page[PSK_TAB_PORT], 0, LV_ANIM_OFF);
    port_show(false);
    tap_obj(part("portfrom"));
    CHECK("the headline's packet opens in INSPECT", wait_packet(0, 1500) && m->pkt.head.seq == m->pid.seq &&
                                                        psk_inspect_visible(a));
    ok = app_packetshark.back(app_priv) == 1;
    pump(150);
    CHECK("and Back is PORT again", ok && psk_port_shown(a));

    /* an event: two routers disagree */
    port_show(true);
    CHECK("a warning event first, in the warning tone with ! CHECK; its tile marked with !",
          containing_in(part("portfind0"), "! CHECK \xc2\xb7 IPV6 ROUTERS DISAGREE") &&
              strncmp(label_of("portvalue5"), "! ", 2) == 0);
    shot("port-conflict");
    tap_obj(part("portfind0"));
    pump(200);
    port_show(true);
    CHECK("its sheet: what was seen (SEEN), what it may mean (INFERRED), its packet and the one it differs from",
          psk_dsheet_shown(a) && a->ds_port.what == PSK_PSH_EVENT &&
              containing_in(part("dline0"), "! IPV6 ROUTERS DISAGREE") && strcmp(label_of("dtag0"), "SEEN") == 0 &&
              strcmp(label_of("dtag1"), "INFERRED") == 0 && containing_in(part("dline1"), "WHAT IT MAY MEAN") &&
              a->ds_lines[2].go == PSK_GO_OPEN && a->ds_lines[3].go == PSK_GO_OPEN && port_verdicts(a->dsheet) == 0);
    shot("port-conflict-sheet");
    k = sheet_line(PSK_GO_HOST);
    CHECK("its sender listed by the router's IPv6 address", k >= 0 && strcmp(a->ds_lines[k].host, "fe80::2") == 0);
    app_packetshark.back(app_priv);
    pump(100);

    /* Wi-Fi's words */
    {
        char was[PPC_IFACE_MAX];

        snprintf(was, sizeof(was), "%s", m->iface);
        snprintf(m->iface, sizeof(m->iface), "wlan0");
        m->have_port_id = false;
        memset(&m->pid, 0, sizeof(m->pid));
        psk_port_paint(a);
        psk_live_paint(a, PSK_CHANGED_PORT);
        pump(60);
        CHECK("Wi-Fi: switch protocols do not cross it; routers only, on LIVE too",
              strcmp(label_of("portname"), "WI-FI") == 0 && strcmp(label_of("portdesc"), "SWITCH PROTOCOLS DO NOT CROSS WI-FI") == 0 &&
                  strcmp(lv_label_get_text(a->port_text), "WI-FI \xc2\xb7 ROUTERS ONLY") == 0 &&
                  containing_in(part("portlimits"), "Switch protocols do not cross Wi-Fi"));
        shot("port-wifi");
        snprintf(m->iface, sizeof(m->iface), "%s", was);
    }

    /* the summary's PORT line, a tap to PORT */
    port_show(false);
    psk_tab_tapped(a, PSK_TAB_LIVE);
    pump(300);
    {
        char n[16];

        snprintf(n, sizeof(n), "sumrow%u", (unsigned)PSK_SUM_PORT);
        ok = summary_on() && summary_says(PSK_SUM_PORT, "SW-ACCESS-12 \xc2\xb7 Gi1/0/14 \xc2\xb7 VLAN 20") &&
             clickable_part(n);
        CHECK("the summary after STOP: a PORT line, a tap to PORT", ok && target_ok(in_view(part(n)), 40, "the PORT line"));
        shot("port-summary");
        tap_obj(part(n));
        pump(200);
        CHECK("and it opens PORT", psk_port_shown(a));
    }
    (void)portrait;
    app_stop();
    CHECK("PORT: closing leaves no helper", no_child());

    /* AIR: no PORT at all, LIVE and the summary as before */
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:400:1", 1);
    app_start();
    a = app();
    tap("air0");
    tap("START CAPTURE");
    tap("LISTEN");
    wait_for("CAPTURING", 3500);
    pump(1500);
    CHECK("AIR: no PORT tab and no PORT line on LIVE", a->model->air && !part_shown("tab4") && !part_shown("portline") &&
                                                          !part_shown("tab5") && !psk_key(a, '4'));
    psk_do(a, PSK_ACT_STOP);
    wait_state(PPC_STATE_STOPPED, 2500);
    psk_select_tab(a, PSK_TAB_LIVE);
    pump(300);
    {
        char n[16];

        snprintf(n, sizeof(n), "sumrow%u", (unsigned)PSK_SUM_PORT);
        CHECK("AIR: no PORT line in the summary", summary_on() && !part_shown(n));
    }
    psk_do(a, PSK_ACT_DISCARD);
    pump(100);
    psk_sheet_answer(a, true);
    pump(400);
    app_stop();
    CHECK("AIR: closing leaves no helper", no_child());
}

/* The poll's cost with PORT showing at 8,000 pps, a full identity and
 * answer on it (protocol 11): under the bound LIVE's own check holds. */
static void port_cost(void)
{
    int64_t poll_us = 0;
    int64_t frame_us = 0;
    struct psk_app *a;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:8000:1", 1);
    app_start();
    a = app();
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(1000);
    psk_select_tab(a, PSK_TAB_PORT);
    pump(500);
    port_show(true);
    pump(1000);
    psk_app_cost(app_priv, NULL, NULL, 1);
    pump(3000);
    psk_app_cost(app_priv, &poll_us, &frame_us, 0);
    printf("     PORT at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us, (long long)frame_us);
    CHECK("PORT showing at 8,000 pps: the poll's work stays under 4 ms", poll_us > 0 && poll_us < 4000);
    app_stop();
    CHECK("and no helper is left", no_child());
}

/* ---- FLOWS (protocol 12; docs/apps/packetshark/FLOW.md §5, DS §59.15) ----------------------------- *
 *
 * Five tabs and their keys (AIR's three as before); LIVE's FLOWS line,
 * asking for no list; the tab asking once a second while it shows, never
 * otherwise; the map and a node's tap; the segments; the sorts and filters
 * against the engine's own answers; paging; a flow's sheet; its evidence to
 * INSPECT and to PACKETS (the view's flow criterion) and Back; INSPECT's
 * ITS FLOW; a device's flows from NETWORK and a router's from PORT, and
 * Back; the summary's line; both shapes, three text sizes, every theme,
 * nothing clipped, every target a finger's. The helper runs the real flow
 * engine on the synthetic source. Alone with PACKETSHARK_ONLY=flows
 * (PACKETSHARK_SHAPE=portrait or landscape). */

/* A helper whose capture has no flow engine yet (protocol 12's lines without
 * the helper's FLOW) answers no FLOW question: its answers are put into the
 * model as the helper words them, from a table of conversations between the
 * synthetic source's documentation addresses, honouring the question the app
 * asked (sort, protocol, scope, state, address, page). Whether the helper
 * answers by itself is decided once a capture runs (helper_flow). */
static bool helper_flow;
static bool serve_paints = true; /* the cost's measure leaves the painting to the poll */
static uint32_t served_flows;
static uint32_t served_fmap;
static uint32_t served_talk;
static uint32_t served_svc;
static uint32_t served_flow;
static uint32_t served_flowof;
static char fake_of_a[PPC_ADDR_TEXT];
static char fake_of_b[PPC_ADDR_TEXT];
static uint8_t fake_of_l4;

#define FAKE_FLOWS 40
#define FAKE_OF_ID 900u

static void fake_row(unsigned i, struct ppc_evt_flow_row *r)
{
    static const uint8_t svc[] = { PPC_SVC_HTTPS, PPC_SVC_DNS, PPC_SVC_QUIC, PPC_SVC_SSH, PPC_SVC_NTP, PPC_SVC_HTTP };
    const struct psk_model *m = app()->model;
    uint64_t now = m->c.elapsed_ms * 1000u + 1000000u;

    memset(r, 0, sizeof(*r));
    r->id = i + 1u;
    r->service = svc[i % 6u];
    r->l4 = r->service == PPC_SVC_DNS || r->service == PPC_SVC_QUIC || r->service == PPC_SVC_NTP ? 17 : 6;
    snprintf(r->a, sizeof(r->a), "192.0.2.10");
    snprintf(r->b, sizeof(r->b), "%s.%u", i % 3u ? "198.51.100" : "203.0.113", i % 9u + 1u);
    r->a_port = (uint16_t)(50000u + i);
    r->b_port = r->service == PPC_SVC_HTTPS || r->service == PPC_SVC_QUIC ? 443
                : r->service == PPC_SVC_DNS                              ? 53
                : r->service == PPC_SVC_SSH                              ? 22
                : r->service == PPC_SVC_NTP                              ? 123
                                                                         : 80;
    r->flags = PPC_FF_OWN | (r->l4 == 6 ? PPC_FF_INIT_SEEN : 0);
    r->tcp = r->l4 == 6 ? PPC_FT_OPEN : PPC_FT_NONE;
    if (i >= 34) {
        /* others' broadcast and multicast */
        snprintf(r->a, sizeof(r->a), "192.0.2.%u", 30u + i % 3u);
        snprintf(r->b, sizeof(r->b), "%s", i % 2u ? "224.0.0.251" : "255.255.255.255");
        r->service = i % 2u ? PPC_SVC_MDNS : PPC_SVC_DHCP;
        r->l4 = 17;
        r->tcp = PPC_FT_NONE;
        r->a_port = i % 2u ? 5353 : 68;
        r->b_port = i % 2u ? 5353 : 67;
        r->flags = PPC_FF_GROUP;
    }
    if (i % 5u == 4u) {
        r->flags |= PPC_FF_ENDED;
        r->tcp = r->l4 == 6 ? PPC_FT_CLOSED : PPC_FT_NONE;
    }
    if (i < 4) {
        r->flags |= PPC_FF_TRACKED;
    }
    if (i == 2) {
        r->flags |= PPC_FF_PARTIAL;
    }
    if (i % 7u == 1u) {
        r->flags |= PPC_FF_NAMED;
        snprintf(r->name, sizeof(r->name), "host-%u.example.net", i);
    }
    r->bytes_ab = 40000000u / (i + 1u) / 4u;
    r->bytes_ba = 40000000u / (i + 1u) - r->bytes_ab;
    r->pkts_ab = 3000u / (i + 1u) + 1u;
    r->pkts_ba = i >= 34 ? 0 : 5000u / (i + 1u) + 1u;
    r->first_us = (uint64_t)(i % 11u) * 1000000u;
    r->last_us = now > (uint64_t)i * 400000u ? now - (uint64_t)i * 400000u : now;
    r->rate_bps = (r->flags & PPC_FF_ENDED) ? 0 : (uint32_t)(900000u / (1u + (i * 7u) % 13u));
    r->retrans = i == 0 ? 2 : 0;
}

static bool fake_keeps(const struct ppc_evt_flow_row *r, const struct ppc_flow_query *q)
{
    char host[PPC_ADDR_TEXT] = "";

    if (q->l4 && !(q->l4 == 255 ? (r->l4 != 6 && r->l4 != 17 && r->l4 != 1 && r->l4 != 58) : r->l4 == q->l4)) {
        return false;
    }
    if ((q->scope == PPC_FSC_OWN && !(r->flags & PPC_FF_OWN)) || (q->scope == PPC_FSC_GROUP && !(r->flags & PPC_FF_GROUP))) {
        return false;
    }
    if ((q->state == PPC_FST_ENDED && !(r->flags & PPC_FF_ENDED)) || (q->state == PPC_FST_ACTIVE && (r->flags & PPC_FF_ENDED))) {
        return false;
    }
    if (q->host_len) {
        inet_ntop(q->host_len == 4 ? AF_INET : AF_INET6, q->host, host, sizeof(host));
        return strcmp(r->a, host) == 0 || strcmp(r->b, host) == 0;
    }
    return true;
}

static bool fake_before(const struct ppc_evt_flow_row *x, const struct ppc_evt_flow_row *y, unsigned sort)
{
    switch (sort) {
    case PPC_FS_RATE:
        return x->rate_bps > y->rate_bps;
    case PPC_FS_RECENT:
        return x->last_us > y->last_us;
    case PPC_FS_DURATION:
        return x->last_us - x->first_us > y->last_us - y->first_us;
    default:
        return x->bytes_ab + x->bytes_ba > y->bytes_ab + y->bytes_ba;
    }
}

static void fake_head(enum ppc_evt_kind kind, uint32_t req, uint32_t total, uint32_t offset)
{
    struct ppc_evt e;

    memset(&e, 0, sizeof(e));
    e.kind = kind;
    e.u.flows_head.req = req;
    e.u.flows_head.total = total;
    e.u.flows_head.offset = offset;
    psk_model_apply(app()->model, &e, mono_ms());
}

static void fake_page(uint32_t req, const struct ppc_flow_query *q)
{
    struct ppc_evt_flow_row all[FAKE_FLOWS];
    unsigned n = 0;
    unsigned i;
    unsigned k;

    for (i = 0; i < FAKE_FLOWS; i++) {
        struct ppc_evt_flow_row r;

        fake_row(i, &r);
        if (!fake_keeps(&r, q)) {
            continue;
        }
        for (k = n; k > 0 && fake_before(&r, &all[k - 1], q->sort); k--) {
            all[k] = all[k - 1];
        }
        all[k] = r;
        n++;
    }
    fake_head(PPC_EVT_FLOWS_BEGIN, req, n, q->offset);
    for (i = q->offset; i < n && i < q->offset + q->count; i++) {
        struct ppc_evt e;

        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_FLOWS_ROW;
        e.u.flow_row = all[i];
        psk_model_apply(app()->model, &e, mono_ms());
    }
    fake_head(PPC_EVT_FLOWS_END, req, 0, 0);
}

static void fake_talkers(uint32_t req)
{
    struct ppc_evt_flow_talker t[24];
    unsigned n = 0;
    unsigned i;
    unsigned k;

    memset(t, 0, sizeof(t));
    for (i = 0; i < FAKE_FLOWS; i++) {
        struct ppc_evt_flow_row r;
        const char *end[2];

        fake_row(i, &r);
        end[0] = r.a;
        end[1] = r.b;
        for (k = 0; k < 2; k++) {
            unsigned j;

            for (j = 0; j < n && strcmp(t[j].ip, end[k]) != 0; j++) {
            }
            if (j == n) {
                if (n >= 24) {
                    continue;
                }
                snprintf(t[n].ip, sizeof(t[n].ip), "%s", end[k]);
                t[n].flags = strcmp(end[k], "192.0.2.10") == 0 ? PPC_FTK_OWN
                             : r.flags & PPC_FF_GROUP && k == 1 ? PPC_FTK_GROUP
                                                                 : 0;
                n++;
            }
            t[j].bytes_out += k ? r.bytes_ba : r.bytes_ab;
            t[j].bytes_in += k ? r.bytes_ab : r.bytes_ba;
            t[j].pkts_out += k ? r.pkts_ba : r.pkts_ab;
            t[j].pkts_in += k ? r.pkts_ab : r.pkts_ba;
            t[j].flows++;
            t[j].peers++;
            t[j].rate_bps += r.rate_bps;
        }
    }
    for (i = 1; i < n; i++) {
        for (k = i; k > 0 && t[k].bytes_out + t[k].bytes_in > t[k - 1].bytes_out + t[k - 1].bytes_in; k--) {
            struct ppc_evt_flow_talker x = t[k];

            t[k] = t[k - 1];
            t[k - 1] = x;
        }
    }
    fake_head(PPC_EVT_TALK_BEGIN, req, n, 0);
    for (i = 0; i < n && i < PPC_FLOW_WIRE_TALKERS; i++) {
        struct ppc_evt e;

        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_TALK_ROW;
        e.u.flow_talker = t[i];
        psk_model_apply(app()->model, &e, mono_ms());
    }
    fake_head(PPC_EVT_TALK_END, req, 0, 0);
}

static void fake_services(uint32_t req)
{
    uint64_t bytes[PPC_SVC_COUNT];
    uint32_t flows[PPC_SVC_COUNT];
    uint64_t total = 0;
    unsigned i;

    memset(bytes, 0, sizeof(bytes));
    memset(flows, 0, sizeof(flows));
    for (i = 0; i < FAKE_FLOWS; i++) {
        struct ppc_evt_flow_row r;

        fake_row(i, &r);
        bytes[r.service] += r.bytes_ab + r.bytes_ba;
        flows[r.service]++;
        total += r.bytes_ab + r.bytes_ba;
    }
    fake_head(PPC_EVT_SVC_BEGIN, req, 0, 0);
    for (;;) {
        unsigned best = 0;
        struct ppc_evt e;

        for (i = 1; i < PPC_SVC_COUNT; i++) {
            best = bytes[i] > bytes[best] ? i : best;
        }
        if (!bytes[best]) {
            break;
        }
        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_SVC_ROW;
        e.u.flow_svc.service = (uint8_t)best;
        e.u.flow_svc.bytes = bytes[best];
        e.u.flow_svc.flows = flows[best];
        e.u.flow_svc.packets = flows[best] * 40u;
        e.u.flow_svc.permille = (uint16_t)(bytes[best] * 1000u / total);
        psk_model_apply(app()->model, &e, mono_ms());
        bytes[best] = 0;
    }
    fake_head(PPC_EVT_SVC_END, req, 0, 0);
}

static void fake_flow(uint32_t req, uint32_t id)
{
    const struct psk_model *m = app()->model;
    struct ppc_evt e;
    unsigned d;

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_FLOW_DETAIL;
    if (id == FAKE_OF_ID) {
        fake_row(0, &e.u.flow_detail.row);
        e.u.flow_detail.row.id = FAKE_OF_ID;
        e.u.flow_detail.row.l4 = fake_of_l4;
        snprintf(e.u.flow_detail.row.a, sizeof(e.u.flow_detail.row.a), "%s", fake_of_a);
        snprintf(e.u.flow_detail.row.b, sizeof(e.u.flow_detail.row.b), "%s", fake_of_b);
    } else if (id >= 1 && id <= FAKE_FLOWS) {
        fake_row(id - 1u, &e.u.flow_detail.row);
    } else {
        return;
    }
    e.u.flow_detail.first_seq = m->c.first_seq + id % 50u;
    e.u.flow_detail.last_seq = m->c.last_seq > id ? m->c.last_seq - id : m->c.last_seq;
    if (e.u.flow_detail.row.l4 == 6) {
        e.u.flow_detail.syn_seq = e.u.flow_detail.first_seq;
        e.u.flow_detail.synack_seq = e.u.flow_detail.first_seq + 1u;
        e.u.flow_detail.handshake_us = 23000;
        e.u.flow_detail.init_reason = 1;
    } else {
        e.u.flow_detail.init_reason = 2;
    }
    e.u.flow_detail.name_seq = (e.u.flow_detail.row.flags & PPC_FF_NAMED) ? m->c.first_seq + 1u : 0;
    e.u.flow_detail.peak_bps = 1200000;
    psk_model_apply(app()->model, &e, mono_ms());
    for (d = 0; (e.u.flow_detail.row.flags & PPC_FF_TRACKED) && d < 2; d++) {
        struct ppc_evt s;
        unsigned k;

        memset(&s, 0, sizeof(s));
        s.kind = PPC_EVT_FLOW_SERIES;
        s.u.flow_series.id = id;
        s.u.flow_series.dir = (uint8_t)d;
        s.u.flow_series.n = PPC_FLOW_SERIES_N;
        for (k = 0; k < PPC_FLOW_SERIES_N; k++) {
            s.u.flow_series.bytes[k] = (uint32_t)((k * 37u + d * 11u) % 23u) * (d ? 4000u : 1500u);
        }
        psk_model_apply(app()->model, &s, mono_ms());
    }
    fake_head(PPC_EVT_FLOW_END, req, 0, 0);
}

/* Answer what the app asked that the helper does not. */
static void serve(void)
{
    struct psk_app *a = app();
    struct psk_model *m;
    struct ppc_flow_query q;
    unsigned changed = 0;

    if (helper_flow || !a || !psk_capture_present(a) || a->model->air) {
        return;
    }
    m = a->model;
    if (!m->have_flow) {
        struct ppc_evt e;

        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_FLOW_TOTALS;
        e.u.flow_totals.flows = FAKE_FLOWS;
        e.u.flow_totals.active = FAKE_FLOWS - FAKE_FLOWS / 5u;
        e.u.flow_totals.hosts = 19;
        e.u.flow_totals.bytes = 120000000;
        e.u.flow_totals.rate_bps = 3400000;
        e.u.flow_totals.peak_bps = 9600000;
        e.u.flow_totals.non_ip = 120;
        changed |= psk_model_apply(m, &e, mono_ms());
    }
    if (m->want_flows && m->want_flows != served_flows) {
        served_flows = m->want_flows;
        psk_flow_query(a->fl_sort, a->fl_filt, a->fl_host, a->fl_offset, &q);
        fake_page(m->want_flows, &q);
        changed |= PSK_CHANGED_FLOWS;
    }
    if (m->want_fmap && m->want_fmap != served_fmap) {
        served_fmap = m->want_fmap;
        psk_flow_query(PSK_FSORT_BYTES, PSK_FFILT_ALL, "", 0, &q);
        fake_page(m->want_fmap, &q);
        changed |= PSK_CHANGED_FLOWS;
    }
    if (m->want_talk && m->want_talk != served_talk) {
        served_talk = m->want_talk;
        fake_talkers(m->want_talk);
        changed |= PSK_CHANGED_TALKERS;
    }
    if (m->want_svc && m->want_svc != served_svc) {
        served_svc = m->want_svc;
        fake_services(m->want_svc);
        changed |= PSK_CHANGED_SERVICES;
    }
    if (m->want_flowof && m->want_flowof != served_flowof && a->fo_seq) {
        struct ppc_evt e;

        served_flowof = m->want_flowof;
        /* the packet INSPECT shows, as a flow of its two ends */
        sscanf(m->pkt.src.addr, "%47[^: ]", fake_of_a);
        sscanf(m->pkt.dst.addr, "%47[^: ]", fake_of_b);
        fake_of_l4 = m->pkt.head.cls == PPC_CLASS_TCP ? 6 : 17;
        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_FLOW_OF;
        e.u.flow_of.req = m->want_flowof;
        e.u.flow_of.seq = a->fo_seq;
        e.u.flow_of.id = FAKE_OF_ID;
        changed |= psk_model_apply(m, &e, mono_ms());
    }
    if (m->want_flow && m->want_flow != served_flow && a->fw_id) {
        served_flow = m->want_flow;
        fake_flow(m->want_flow, a->fw_id);
        changed |= PSK_CHANGED_FLOWONE;
    }
    if (changed & PSK_CHANGED_FLOWOF) {
        /* as the poll's react() takes it: the sheet opens */
        if (m->flowof.seq == a->fo_seq) {
            a->fo_seq = 0;
            psk_flow_open(a, m->flowof.id, NULL);
        }
    }
    if (changed & PSK_CHANGED_FLOWONE && a->fw_id && m->flow1.d.row.id == a->fw_id) {
        a->fw_row = m->flow1.d.row;
        a->fw_asked = false;
    }
    if (changed & PSK_CHANGED_FLOWS) {
        a->flow_asked = false;
    }
    if (changed && serve_paints) {
        psk_flows_paint(a);
        psk_fw_paint(a);
        psk_live_paint(a, changed);
    } else if (changed) {
        a->fl.paint_s = -1; /* the poll paints them, at the capture's next second, where its cost is measured */
    }
}

/* A new capture: whether the helper answers by itself, and whether what is
 * answered for it is painted at once or by the poll. */
static void flows_serve_start(bool helper_answers, bool paints)
{
    helper_flow = helper_answers;
    serve_paints = paints;
    served_flows = served_fmap = served_talk = served_svc = served_flow = served_flowof = 0;
}

/* pump(), answering for a helper without FLOW. */
static void fpump(int ms)
{
    int64_t end = mono_ms() + ms;

    do {
        pump(ms < 20 ? ms : 20);
        serve();
    } while (mono_ms() < end);
}

/* The newest answer to `flows` is here: the list's page for a request
 * other than `before`. */
static bool wait_page(uint32_t before, int ms)
{
    int64_t end = mono_ms() + ms;

    for (;;) {
        const struct psk_model *m = app()->model;

        if (m->want_flows != before && m->have_flows && m->flows.head.req == m->want_flows && !m->flows_open) {
            fpump(60);
            return true;
        }
        if (mono_ms() >= end) {
            return false;
        }
        fpump(20);
    }
}

/* The page answered for the list held to an address: every row has it at
 * one end, quietly, within ms (a question asked before the hold, by the
 * once-a-second cadence, may be answered first). */
static bool wait_page_held(const char *host, int ms)
{
    int64_t end = mono_ms() + ms;

    for (;;) {
        const struct psk_model *m = app()->model;
        const struct psk_flow_page *p = &m->flows;
        bool all = m->have_flows && p->head.req == m->want_flows && !m->flows_open;
        uint32_t i;

        for (i = 0; all && i < p->nrows; i++) {
            all = strcmp(p->row[i].a, host) == 0 || strcmp(p->row[i].b, host) == 0;
        }
        if (all) {
            fpump(60);
            return true;
        }
        if (mono_ms() >= end) {
            return false;
        }
        fpump(20);
    }
}

/* Every row of the page has the address at one end. */
static bool page_has(const char *host)
{
    const struct psk_flow_page *p = &app()->model->flows;
    uint32_t i;

    for (i = 0; i < p->nrows; i++) {
        if (strcmp(p->row[i].a, host) != 0 && strcmp(p->row[i].b, host) != 0) {
            printf("     row %u: %s - %s\n", (unsigned)i, p->row[i].a, p->row[i].b);
            return false;
        }
    }
    return true;
}

/* The page is in the order a sort chip asks for. */
static bool page_sorted(unsigned sort)
{
    const struct psk_flow_page *p = &app()->model->flows;
    uint32_t i;

    for (i = 1; i < p->nrows; i++) {
        const struct ppc_evt_flow_row *x = &p->row[i - 1];
        const struct ppc_evt_flow_row *y = &p->row[i];
        bool ok;

        switch (sort) {
        case PSK_FSORT_RATE:
            ok = x->rate_bps >= y->rate_bps;
            break;
        case PSK_FSORT_RECENT:
            ok = x->last_us >= y->last_us;
            break;
        case PSK_FSORT_LONGEST:
            ok = x->last_us - x->first_us >= y->last_us - y->first_us;
            break;
        default:
            ok = x->bytes_ab + x->bytes_ba >= y->bytes_ab + y->bytes_ba;
            break;
        }
        if (!ok) {
            printf("     %s: row %u before row %u out of order\n", psk_flow_sort_word(sort), (unsigned)i - 1, (unsigned)i);
            return false;
        }
    }
    return true;
}

/* A label fitted from parts (psk_flow.h) says those parts: a line break in
 * a separator's place, and nowhere inside a part. */
static bool says_parts(lv_obj_t *lb, const struct psk_flow_parts *ps)
{
    char want[700];
    char got[700];
    const char *t = lv_label_get_text(lb);
    size_t o = 0;

    psk_flow_join(ps, want, sizeof(want));
    for (; *t && o + 8 < sizeof(got); t++) {
        if (*t == '\n') {
            o += (size_t)snprintf(got + o, sizeof(got) - o, "%s", ps->sep);
        } else {
            got[o++] = *t;
        }
    }
    got[o] = '\0';
    if (strcmp(got, want) != 0) {
        printf("     '%s' is not '%s'\n", lv_label_get_text(lb), want);
    }
    return strcmp(got, want) == 0;
}

/* The page shows what the words module says of the model now. */
static bool flows_page_is_models(void)
{
    struct psk_app *a = app();
    const struct psk_model *m = a->model;
    struct psk_flow_parts ps;
    struct psk_flow_parts pf;
    char active[32];
    char rate[32];
    char line[200];
    uint32_t i;
    bool ok;

    psk_flow_headline(m, active, sizeof(active), rate, sizeof(rate), line, sizeof(line));
    psk_flow_headline_parts(m, &ps);
    ok = strcmp(label_of("flowactive"), active) == 0 && strcmp(label_of("flowrate"), rate) == 0 &&
         says_parts(part("flowheadline"), &ps);
    for (i = 0; ok && a->fl_seg == PSK_FSEG_CONV && i < PSK_FL_ROWS; i++) {
        bool on = m->have_flows && i < m->flows.nrows;

        if (on) {
            psk_flow_title_parts(&m->flows.row[i], &ps);
            psk_flow_figure_parts(&m->flows.row[i], &pf);
        }
        ok = (lv_obj_has_flag(a->fl.row[i], LV_OBJ_FLAG_HIDDEN) == !on) &&
             (!on || (says_parts(a->fl.row_title[i], &ps) && says_parts(a->fl.row_fig[i], &pf)));
    }
    if (!ok) {
        printf("     the page: '%s' '%s' / row 0 '%s'\n", label_of("flowactive"), label_of("flowheadline"),
               lv_label_get_text(a->fl.row_title[0]));
    }
    return ok;
}

/* The map's addresses: each label ends as its address does (a longer one is
 * cut at its front, never at its end), on the full screen whole; inside the
 * map, none over another or over another's circle. */
static int map_labels(const char *what)
{
    struct psk_app *a = app();
    bool full = psk_fm_shown(a);
    lv_area_t map;
    int bad = 0;
    unsigned i;
    unsigned k;

    lv_obj_update_layout(a->frame);
    lv_obj_get_coords(a->fl.map, &map);
    for (i = 0; i < PSK_MAP_NODES; i++) {
        const char *t = lv_label_get_text(a->fl.node_label[i]);
        const char *addr = a->fl.node_addr[i];
        char flat[PPC_ADDR_TEXT + 8];
        size_t n = 0;
        lv_area_t x;
        bool ok;

        if (lv_obj_has_flag(a->fl.node[i], LV_OBJ_FLAG_HIDDEN)) {
            continue;
        }
        for (; *t && n + 1 < sizeof(flat); t++) {
            if (*t != '\n') {
                flat[n++] = *t;
            }
        }
        flat[n] = '\0';
        ok = strcmp(flat, addr) == 0;
        if (!ok && !full && strncmp(flat, "...", 3) == 0 && strlen(flat) > 5 && strlen(addr) > n - 3) {
            ok = strcmp(flat + 3, addr + strlen(addr) - (n - 3)) == 0;
        }
        lv_obj_get_coords(a->fl.node_label[i], &x);
        if (!ok || x.x1 < map.x1 || x.x2 > map.x2 || x.y1 < map.y1 || x.y2 > map.y2) {
            printf("     %s: node %u, '%s' shown as '%s' at %d,%d-%d,%d\n", what, i, addr, flat, (int)x.x1, (int)x.y1,
                   (int)x.x2, (int)x.y2);
            bad++;
        }
        for (k = 0; k < PSK_MAP_NODES; k++) {
            lv_area_t y;
            int32_t cx;
            int32_t cy;
            int32_t r;

            if (k == i || lv_obj_has_flag(a->fl.node[k], LV_OBJ_FLAG_HIDDEN)) {
                continue;
            }
            lv_obj_get_coords(a->fl.node_label[k], &y);
            psk_flowmap_node_at(a->fl.map, k, &cx, &cy, &r);
            cx += map.x1;
            cy += map.y1;
            if ((x.x1 <= y.x2 && y.x1 <= x.x2 && x.y1 <= y.y2 && y.y1 <= x.y2) ||
                (x.x1 <= cx + r && cx - r <= x.x2 && x.y1 <= cy + r && cy - r <= x.y2)) {
                printf("     %s: node %u's address lies over node %u\n", what, i, k);
                bad++;
            }
        }
    }
    return bad;
}

/* The map of the page with its ring's addresses as long as they come (15
 * characters of IPv4, 39 of IPv6), in the panel and on the full screen. */
static int map_long(bool v6)
{
    struct psk_app *a = app();
    struct psk_flow_page *p = &a->model->flows;
    struct psk_flow_page was = *p;
    char from[PSK_MAP_NODES][PPC_ADDR_TEXT];
    int bad = 0;
    unsigned i;
    unsigned k;

    memcpy(from, a->fl.node_addr, sizeof(from));
    for (i = 0; i < p->nrows; i++) {
        for (k = 1; k < PSK_MAP_NODES; k++) {
            char to[PPC_ADDR_TEXT];

            if (v6) {
                snprintf(to, sizeof(to), "2001:db8:1234:5678:9abc:def0:1234:567%u", k);
            } else {
                snprintf(to, sizeof(to), "192.168.100.17%u", k);
            }
            if (from[k][0] && strcmp(p->row[i].a, from[k]) == 0) {
                snprintf(p->row[i].a, sizeof(p->row[i].a), "%s", to);
            } else if (from[k][0] && strcmp(p->row[i].b, from[k]) == 0) {
                snprintf(p->row[i].b, sizeof(p->row[i].b), "%s", to);
            }
        }
    }
    for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
        char what[64];

        pos_theme_select_text_size((enum pos_text_size)k);
        psk_flows_paint(a);
        snprintf(what, sizeof(what), "%s, %s, %s", v6 ? "IPv6" : "IPv4", psk_fm_shown(a) ? "full screen" : "panel",
                 pos_text_size_name((enum pos_text_size)k));
        bad += map_labels(what);
        if (k == POS_TEXT_SIZE_LARGE) {
            char s[64];

            snprintf(s, sizeof(s), "flows-long-%s-%s", v6 ? "v6" : "v4", psk_fm_shown(a) ? "full" : "panel");
            lv_refr_now(NULL);
            shot_now(s);
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    *p = was;
    psk_flows_paint(a);
    return bad;
}

/* Every FLOWS target a finger's (POCKETUI_TOUCH_MIN each way; the segments
 * PSK_FL_SEG_H high), inside the body and clear of the corners; the map's
 * node targets never overlap. */
static int flows_targets(void)
{
    struct psk_app *a = app();
    int bad = 0;
    unsigned i;
    unsigned k;

    for (i = 0; i < PSK_MAP_NODES; i++) {
        lv_area_t x;

        if (lv_obj_has_flag(a->fl.node[i], LV_OBJ_FLAG_HIDDEN)) {
            continue;
        }
        bad += !target_ok(in_view(a->fl.node[i]), POCKETUI_TOUCH_MIN, "a map node");
        lv_obj_get_coords(a->fl.node[i], &x);
        for (k = i + 1; k < PSK_MAP_NODES; k++) {
            lv_area_t y;

            if (lv_obj_has_flag(a->fl.node[k], LV_OBJ_FLAG_HIDDEN)) {
                continue;
            }
            lv_obj_get_coords(a->fl.node[k], &y);
            if (x.x1 <= y.x2 && y.x1 <= x.x2 && x.y1 <= y.y2 && y.y1 <= x.y2) {
                printf("     nodes %u and %u overlap\n", i, k);
                bad++;
            }
        }
    }
    for (i = 0; i < PSK_FSEGS; i++) {
        bad += !target_ok(in_view(a->fl.seg[i]), PSK_FL_SEG_H, "a segment");
    }
    if (a->fl_seg == PSK_FSEG_CONV) {
        for (i = 0; i < PSK_FSORTS; i++) {
            bad += !target_ok(in_view(a->fl.sort[i]), POCKETUI_TOUCH_MIN, psk_flow_sort_word(i));
        }
        for (i = 0; i < PSK_FFILTS; i++) {
            bad += !target_ok(in_view(a->fl.filt[i]), POCKETUI_TOUCH_MIN, psk_flow_filt_word(i));
        }
        for (i = 0; i < PSK_FL_ROWS; i++) {
            if (!lv_obj_has_flag(a->fl.row[i], LV_OBJ_FLAG_HIDDEN)) {
                bad += !target_ok(in_view(a->fl.row[i]), PSK_FL_ROW_H, "a flow's row");
            }
        }
        if (part_shown("flowonly")) {
            bad += !target_ok(in_view(a->fl.only), POCKETUI_TOUCH_MIN, "the address the list is held to");
        }
        if (part_shown("flowpager")) {
            bad += !target_ok(in_view(a->fl.prev), POCKETUI_TOUCH_MIN, "the page before");
            bad += !target_ok(in_view(a->fl.next), POCKETUI_TOUCH_MIN, "the next page");
        }
    }
    for (i = 0; a->fl_seg == PSK_FSEG_TALK && i < PSK_FL_TALK; i++) {
        if (!lv_obj_has_flag(a->fl.trow[i], LV_OBJ_FLAG_HIDDEN)) {
            bad += !target_ok(in_view(a->fl.trow[i]), POCKETUI_TOUCH_MIN, "a talker");
        }
    }
    lv_obj_scroll_to_y(a->page[PSK_TAB_FLOWS], 0, LV_ANIM_OFF);
    fpump(40);
    return bad;
}

/* On the screen: neither it nor anything holding it is hidden. */
static bool shown_in_frame(lv_obj_t *o)
{
    for (; o && o != app_body; o = lv_obj_get_parent(o)) {
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
            return false;
        }
    }
    return o != NULL;
}

/* A flow's sheet: every target a finger's. */
static int sheet_targets(void)
{
    struct psk_app *a = app();
    lv_obj_t *slabs[] = { a->fl.s_first, a->fl.s_last, a->fl.s_all, a->fl.s_name, a->fl.s_close };
    int bad = 0;
    unsigned i;

    for (i = 0; i < sizeof(slabs) / sizeof(slabs[0]); i++) {
        if (shown_in_frame(slabs[i]) && lv_obj_has_flag(slabs[i], LV_OBJ_FLAG_CLICKABLE)) {
            bad += !target_ok(in_view(slabs[i]), POCKETUI_TOUCH_MIN, "a sheet's way on");
        }
    }
    for (i = 0; i < PSK_FLOW_TL; i++) {
        if (shown_in_frame(a->fl.s_tl[i]) && lv_obj_has_flag(a->fl.s_tl[i], LV_OBJ_FLAG_CLICKABLE)) {
            bad += !target_ok(in_view(a->fl.s_tl[i]), POCKETUI_TOUCH_MIN, "a timeline's packet");
        }
    }
    lv_obj_scroll_to_y(a->fl.sheet, 0, LV_ANIM_OFF);
    fpump(40);
    return bad;
}

/* Nothing on FLOWS (or the sheet) clipped, overlapping or cut by a box
 * around it, at every text size. Ends at Small. */
static int flows_sizes(const char *what)
{
    struct psk_app *a = app();
    int bad = 0;
    int k;

    for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
        char where[96];
        int n;
        int n2;

        pos_theme_select_text_size((enum pos_text_size)k);
        fpump(150);
        psk_flows_paint(a);
        psk_fw_paint(a);
        fpump(80);
        snprintf(where, sizeof(where), "FLOWS %s, %s", what, pos_text_size_name((enum pos_text_size)k));
        lv_obj_scroll_to_y(a->page[PSK_TAB_FLOWS], 0, LV_ANIM_OFF);
        lv_obj_scroll_to_y(a->fl.sheet, 0, LV_ANIM_OFF);
        if (psk_fw_shown(a)) {
            /* The sheet lies over the page: it alone is read, as a sheet. */
            n = 0;
            fpump(60);
            lv_obj_update_layout(app_body);
            pocketui_audit(a->fl.sheet, audit_issue, &n, NULL);
            n += dots_wrapped(a->fl.sheet) + cut_labels(a->fl.sheet, a->frame, where);
            for (n2 = 0; n2 < 2; n2++) {
                /* an end's address and port on one line, never broken at a dot */
                lv_obj_t *l = a->fl.s_end_addr[n2];

                if (!lv_obj_has_flag(a->fl.s_body, LV_OBJ_FLAG_HIDDEN) && lv_label_get_text(l)[0] &&
                    lv_obj_get_content_height(l) > pocketui_role_line_height(POS_STYLE_VALUE) * 3 / 2) {
                    printf("     %s: the address '%s' is broken over lines\n", where, lv_label_get_text(l));
                    n++;
                }
            }
        } else {
            n = audit_page() + dots_wrapped(app_body) + cut_on_screen(a, where);
        }
        if (n) {
            printf("     %s: %d issue(s)\n", where, n);
        }
        bad += n;
        if (k == POS_TEXT_SIZE_LARGE) {
            char s[64];

            snprintf(s, sizeof(s), "flows-%s-large", what);
            shot(s);
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    fpump(150);
    psk_flows_paint(a);
    psk_fw_paint(a);
    fpump(60);
    return bad;
}

/* Shown labels cut to dots ("...") under obj: a line with no room left. */
static int dotted(lv_obj_t *obj)
{
    int n = 0;
    uint32_t i;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *t = lv_label_get_text(obj);
        size_t len = strlen(t);

        if (len >= 3 && strcmp(t + len - 3, "...") == 0) {
            printf("     '%s' is cut to dots\n", t);
            n++;
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n += dotted(lv_obj_get_child(obj, (int32_t)i));
    }
    return n;
}

/* The wide top row holds its five tabs, the back slab, the state and the
 * capture's buttons at every text size: nothing past the row's end, no two
 * of them overlapping, every word whole, nothing cut to dots. */
static int top_row_fits(const char *what)
{
    struct psk_app *a = app();
    int bad = 0;
    int k;

    for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
        lv_area_t row;
        lv_area_t prev;
        bool have_prev = false;
        uint32_t i;
        char where[96];

        pos_theme_select_text_size((enum pos_text_size)k);
        fpump(150);
        psk_live_paint(a, PSK_CHANGED_STATE);
        fpump(80);
        lv_obj_update_layout(a->frame);
        lv_obj_get_content_coords(a->top, &row);
        for (i = 0; i < lv_obj_get_child_count(a->top); i++) {
            lv_obj_t *c = lv_obj_get_child(a->top, (int32_t)i);
            lv_area_t ca;

            if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) {
                continue;
            }
            lv_obj_get_coords(c, &ca);
            if (ca.x2 > row.x2 || ca.x1 < row.x1 || (have_prev && ca.x1 <= prev.x2)) {
                printf("     %s, %s: the top row's part %u at %d-%d (row %d-%d, the one before ends at %d)\n", what,
                       pos_text_size_name((enum pos_text_size)k), (unsigned)i, (int)ca.x1, (int)ca.x2, (int)row.x1,
                       (int)row.x2, have_prev ? (int)prev.x2 : -1);
                bad++;
            }
            prev = ca;
            have_prev = true;
        }
        snprintf(where, sizeof(where), "the wide top row %s, %s", what, pos_text_size_name((enum pos_text_size)k));
        bad += cut_labels(a->top, a->frame, where) + dots_wrapped(a->top) + dotted(a->top);
        for (i = 0; i < PSK_TAB_COUNT; i++) {
            if (!lv_obj_has_flag(a->tab[i], LV_OBJ_FLAG_HIDDEN) && !target_ok(a->tab[i], top_h(), "a tab")) {
                bad++;
            }
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    fpump(150);
    psk_live_paint(a, PSK_CHANGED_STATE);
    return bad;
}

static void flows_part(bool portrait)
{
    struct psk_app *a;
    struct psk_model *m;
    enum psk_tab order[PSK_TAB_COUNT];
    lv_area_t t[5];
    char b[256];
    uint32_t w;
    uint32_t id;
    int32_t y;
    int k;
    int ok;
    unsigned i;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:400:1", 1);
    app_start();
    a = app();
    m = a->model;
    helper_flow = true; /* nothing is answered for the helper until it is known to answer nothing */
    served_flows = served_fmap = served_talk = served_svc = served_flow = served_flowof = 0;

    /* five tabs, the keys, AIR's three */
    lv_obj_update_layout(a->frame);
    lv_obj_get_coords(part("tab0"), &t[0]);
    lv_obj_get_coords(part("tab4"), &t[1]);
    lv_obj_get_coords(part("tab3"), &t[2]);
    lv_obj_get_coords(part("tab5"), &t[3]);
    lv_obj_get_coords(part("tab1"), &t[4]);
    CHECK("FLOWS: five tabs as the screen has them: LIVE, PORT, NETWORK, FLOWS, PACKETS",
          part_shown("tab5") && t[0].x2 < t[1].x1 && t[1].x2 < t[2].x1 && t[2].x2 < t[3].x1 && t[3].x2 < t[4].x1 &&
              t[0].y1 == t[3].y1 && psk_screen_tabs(a, order) == 5 && order[3] == PSK_TAB_FLOWS &&
              containing_in(part("tab5"), "FLOWS"));
    ok = 1;
    for (i = 0; i < 5; i++) {
        ok = ok && lv_area_get_height(&t[i]) == top_h() && lv_area_get_width(&t[i]) >= POCKETUI_TOUCH_MIN;
    }
    CHECK("FLOWS: every tab a navigation row, 72 px or 92 wide, a finger wide, inside the body",
          ok && target_ok(part("tab5"), top_h(), "the FLOWS tab") && (!portrait || tabs_row_ok(t[0].y1)));
    ok = 1;
    for (i = 0; i + 1 < 5; i++) {
        lv_area_t l;
        lv_area_t r;

        lv_obj_get_click_area(a->tab[order[i]], &l);
        lv_obj_get_click_area(a->tab[order[i + 1]], &r);
        ok = ok && l.x2 + 1 >= r.x1 && l.x2 < t[i + 1].x1 && r.x1 > t[i].x2;
    }
    CHECK("FLOWS: no dead strip between two tabs, and neither answers on the other", ok);
    ok = psk_key(a, '4') && a->cur == PSK_TAB_FLOWS && tab_lit(PSK_TAB_FLOWS);
    ok = ok && psk_key(a, '5') && a->cur == PSK_TAB_PACKETS && psk_key(a, '3') && a->cur == PSK_TAB_NETWORK;
    ok = ok && psk_key(a, LV_KEY_NEXT) && a->cur == PSK_TAB_FLOWS && psk_key(a, LV_KEY_NEXT) && a->cur == PSK_TAB_PACKETS;
    ok = ok && psk_key(a, '1') && a->cur == PSK_TAB_LIVE;
    CHECK("FLOWS: keys 1 to 5 and Tab in the screen's order, FLOWS fourth", ok);
    psk_key(a, '4');
    fpump(100);
    CHECK("FLOWS before a capture: it says where its contents come from, and asks the helper nothing",
          psk_flows_shown(a) && part_shown("flowempty") && !part_shown("flowhero") && m->want_flows == 0 &&
              m->want_talk == 0);
    shot("flows-empty");
    CHECK("FLOWS: Back from it is LIVE", app_packetshark.back(app_priv) == 1 && a->cur == PSK_TAB_LIVE);
    tap("air0");
    fpump(100);
    ok = !part_shown("tab5") && !part_shown("tab4") && psk_screen_tabs(a, order) == 3 && psk_key(a, '2') &&
         a->cur == PSK_TAB_NETWORK && psk_key(a, '3') && a->cur == PSK_TAB_PACKETS && !psk_key(a, '4');
    psk_select_tab(a, PSK_TAB_FLOWS);
    CHECK("AIR chosen: neither PORT nor FLOWS, its three tabs and keys as before, FLOWS not selectable",
          ok && a->cur != PSK_TAB_FLOWS && (!portrait || tabs_row_ok(t[0].y1)));
    psk_key(a, '1');
    tap("synth0");
    fpump(100);
    CHECK("Ethernet chosen again: FLOWS is back", part_shown("tab5"));
    if (!portrait) {
        CHECK("wide, setup: the top row fits its five tabs at every text size", top_row_fits("on setup") == 0);
    }

    /* a capture: LIVE's line, from the totals alone */
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(2600);
    helper_flow = m->have_flow; /* the helper sends FLOW's totals each second when it has the engine */
    if (!helper_flow) {
        printf("     the helper answers no FLOW question: its answers are put into the model as it words them\n");
    }
    fpump(200);
    if (!portrait) {
        CHECK("wide, capturing: the top row fits five tabs, the back slab, the state, MARK and the buttons at every "
              "text size",
              top_row_fits("capturing") == 0);
        psk_mark(a);
        fpump(1500);
        if (psk_evp_shown(a)) {
            psk_evp_show(a, false);
        }
        fpump(100);
        CHECK("wide, a mark set: and with the marks' count beside MARK (the state's line left out where it has no room)",
              psk_mark_offered(a) && !lv_obj_has_flag(a->marks_btn, LV_OBJ_FLAG_HIDDEN) && top_row_fits("with a mark") == 0);
    }
    psk_flow_live(m, b, sizeof(b));
    CHECK("LIVE: a FLOWS line after PORT's, from the model's words",
          part_shown("flowline") && strcmp(label_of("flowlinetext"), b) == 0 && containing_in(part("flowline"), "FLOWS") &&
              lv_obj_get_index(a->flow_row) == 1 && lv_obj_get_parent(a->flow_row) == a->diag_box && m->have_flow &&
              strstr(b, " ACTIVE \xc2\xb7 ") != NULL);
    CHECK("LIVE: the FLOWS line is a finger's target", target_ok(in_view(part("flowline")), POCKETUI_TOUCH_MIN, "LIVE's FLOWS line"));
    CHECK("LIVE alone asks the helper for no FLOW list", m->want_flows == 0 && m->want_talk == 0 && m->want_fmap == 0);
    shot("flows-live");
    w = m->want_flows;
    tap_obj(part("flowline"));
    CHECK("its tap opens FLOWS, which asks the helper for its page and its talkers",
          psk_flows_shown(a) && tab_lit(PSK_TAB_FLOWS) && wait_page(w, 1500) && m->want_talk != 0);
    w = m->want_flows;
    fpump(1300);
    CHECK("and asks again each second while it shows", m->want_flows != w);
    wait_page(w, 1500);
    fpump(400);
    psk_flows_paint(a);
    fpump(60);
    CHECK("the page says what the words module says: the headline, each row's title and figures",
          flows_page_is_models() && m->flows.nrows > 0);
    CHECK("the rows are the busiest flows first (BYTES), each with its protocol's hue bar",
          page_sorted(PSK_FSORT_BYTES) && part_shown("flowrow0") && !lv_obj_has_flag(a->fl.row_bar[0], LV_OBJ_FLAG_HIDDEN));
    {
        struct psk_flow_map mp;

        psk_flow_map(&m->flows, m->have_talk ? &m->talk : NULL, a->wide ? PSK_MAP_RING_WIDE : PSK_MAP_RING, &mp);
        ok = mp.nn >= 2 && part_shown("flowmap") && part_shown("flownode0") && part_shown("flownode1") &&
             strcmp(a->fl.node_addr[0], mp.node[0].addr) == 0 && dotted(a->fl.map) == 0;
        for (i = 0; i < PSK_MAP_NODES; i++) {
            ok = ok && lv_obj_has_flag(a->fl.node[i], LV_OBJ_FLAG_HIDDEN) == (i >= mp.nn); /* one target a node */
        }
        CHECK("TRAFFIC MAP: the busiest addresses around the centre, each a labelled node and a target",
              ok && containing_in(part("flowmapcap"), "FLOWS DRAWN") && containing_in(part("flowmapcap"), "LINES BY BYTES"));
    }
    CHECK("no verdict word on FLOWS", port_verdicts(part("flowpage")) == 0);
    CHECK("every FLOWS target a finger's, inside the body; the map's nodes apart", flows_targets() == 0);
    shot("flows-map");
    CHECK("the map's addresses end as they are, the longest too; none over another",
          map_labels("the page") + map_long(false) + map_long(true) == 0);

    /* the full screen: the same map, larger, every address whole */
    fpump(60);
    CHECK("EXPAND is a finger's, on the screen without scrolling",
          target_ok(part("flowfullbtn"), POCKETUI_TOUCH_MIN, "EXPAND"));
    tap_obj(part("flowfullbtn"));
    fpump(120);
    {
        int32_t page_h = a->wide ? PSK_FL_MAP_H_WIDE : PSK_FL_MAP_H;
        int bad = 0;

        CHECK("EXPAND opens the map over the whole body, larger, the capture's state on it",
              psk_fm_shown(a) && part_shown("flowfull") && lv_obj_get_height(a->fl.map) > page_h &&
                  lv_obj_get_width(a->fl.map) >= 500 && containing_in(part("flowfullline"), "CAPTURING") &&
                  part_shown("flowfullclose"));
        for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
            int n = 0;

            pos_theme_select_text_size((enum pos_text_size)k);
            fpump(150);
            psk_flows_paint(a);
            fpump(60);
            lv_obj_update_layout(app_body);
            pocketui_audit(a->fl.full, audit_issue, &n, NULL);
            n += map_labels("the full screen") + cut_labels(a->fl.full, a->frame, "the full screen");
            n += !target_ok(a->fl.full_close, POCKETUI_TOUCH_MIN, "CLOSE");
            for (i = 0; i < PSK_MAP_NODES; i++) {
                if (!lv_obj_has_flag(a->fl.node[i], LV_OBJ_FLAG_HIDDEN)) {
                    n += !target_ok(a->fl.node[i], POCKETUI_TOUCH_MIN, "a node");
                }
            }
            bad += n;
            shot(k == POS_TEXT_SIZE_LARGE ? "flows-full-large" : "flows-full");
        }
        pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
        fpump(150);
        CHECK("the full screen at every text size: every address whole, nothing cut or overlapping, every target a "
              "finger's", bad == 0);
        CHECK("and with the longest IPv4 and IPv6 addresses", map_long(false) + map_long(true) == 0);
        CHECK("no key acts under it but Back", !psk_key(a, '1') && psk_fm_shown(a));
        CHECK("Back closes it: FLOWS as it was", app_packetshark.back(app_priv) == 1 && !psk_fm_shown(a) &&
              psk_flows_shown(a));
        fpump(60);
        CHECK("the map is in its panel again", lv_obj_get_height(a->fl.map) == page_h &&
              !part_shown("flowfullclose") && map_labels("the panel again") == 0);
        tap_obj(in_view(part("flowfullbtn")));
        fpump(60);
        ok = psk_fm_shown(a);
        tap_obj(part("flowfullclose"));
        fpump(60);
        CHECK("CLOSE closes it", ok && !psk_fm_shown(a));
        tap_obj(in_view(part("flowfullbtn")));
        fpump(60);
        w = m->want_flows;
        ok = psk_fm_shown(a);
        tap_obj(part("flownode1"));
        CHECK("a node tapped there closes it and holds the list to that address",
              ok && !psk_fm_shown(a) && a->fl_host[0] && wait_page(w, 1500) && part_shown("flowonly"));
        w = m->want_flows;
        tap_obj(in_view(part("flowonly")));
        wait_page(w, 1500);
        lv_obj_scroll_to_y(a->page[PSK_TAB_FLOWS], 0, LV_ANIM_OFF);
        fpump(60);
    }
    in_view(a->fl.row[0]);
    shot("flows-conversations");
    lv_obj_scroll_to_y(a->page[PSK_TAB_FLOWS], 0, LV_ANIM_OFF);

    /* a node: the list held to the address the finger pressed, and let go.
     * The map is ordered again each second: a new order before the finger
     * lifts (made here by hand) does not change what the tap opens. */
    {
        char host[PPC_ADDR_TEXT];
        char other[PPC_ADDR_TEXT];
        lv_obj_t *n1 = part("flownode1");
        lv_area_t ar;

        w = m->want_flows;
        lv_obj_scroll_to_view_recursive(n1, LV_ANIM_OFF);
        lv_obj_update_layout(n1);
        lv_obj_get_coords(n1, &ar);
        finger_point.x = ar.x1 + lv_area_get_width(&ar) / 2;
        finger_point.y = ar.y1 + lv_area_get_height(&ar) / 2;
        finger_state = LV_INDEV_STATE_PRESSED;
        pump(40);
        snprintf(host, sizeof(host), "%s", a->fl.press_obj == n1 ? a->fl.press_addr : "");
        snprintf(other, sizeof(other), "%s", a->fl.node_addr[0]);
        snprintf(a->fl.node_addr[1], sizeof(a->fl.node_addr[1]), "%s", other);
        finger_state = LV_INDEV_STATE_RELEASED;
        pump(60);
        ok = host[0] && strcmp(host, other) != 0 && strcmp(a->fl_host, host) == 0 && wait_page(w, 1500) &&
             wait_page_held(host, 2500) && part_shown("flowonly") &&
             strcmp(lv_label_get_text(a->fl.only_text), host) == 0;
        if (!ok) {
            printf("     pressed '%s' (node 0 '%s'), held to '%s', the slab says '%s'\n", host, other, a->fl_host,
                   lv_label_get_text(a->fl.only_text));
        }
        psk_flows_paint(a);
        CHECK("a map node's tap holds the list to the address it pressed, though the map is ordered again before "
              "the finger lifts: every row has it at one end",
              ok && page_has(host));
        lv_obj_scroll_to_y(a->page[PSK_TAB_FLOWS], 0, LV_ANIM_OFF);
        fpump(60);
        shot("flows-node");
        w = m->want_flows;
        tap_obj(part("flowonly"));
        CHECK("and the slab under the chips lets it go", !a->fl_host[0] && wait_page(w, 1500) && !part_shown("flowonly"));
    }

    /* the sorts and the filters, against the engine's answers */
    for (k = PSK_FSORT_RATE; k < PSK_FSORTS; k++) {
        char n[16];
        char what[96];

        snprintf(n, sizeof(n), "flowsort%d", k);
        w = m->want_flows;
        tap_obj(part(n));
        snprintf(what, sizeof(what), "SORT %s: the chip lit, the page in its order", psk_flow_sort_word((unsigned)k));
        CHECK(what, a->fl_sort == (uint8_t)k && wait_page(w, 1500) && page_sorted((unsigned)k));
    }
    w = m->want_flows;
    tap_obj(part("flowsort0"));
    wait_page(w, 1500);
    {
        static const struct {
            unsigned filt;
            const char *what;
        } f[] = { { PSK_FFILT_TCP, "TCP: every row TCP" },
                  { PSK_FFILT_UDP, "UDP: every row UDP" },
                  { PSK_FFILT_MINE, "MINE: every row this device's" },
                  { PSK_FFILT_ENDED, "ENDED: every row ended, or the list says none matches" } };

        for (i = 0; i < sizeof(f) / sizeof(f[0]); i++) {
            char n[16];
            uint32_t r;

            snprintf(n, sizeof(n), "flowfilt%u", f[i].filt);
            w = m->want_flows;
            tap_obj(part(n));
            ok = a->fl_filt == f[i].filt && wait_page(w, 1500);
            for (r = 0; ok && r < m->flows.nrows; r++) {
                const struct ppc_evt_flow_row *row = &m->flows.row[r];

                ok = f[i].filt == PSK_FFILT_TCP     ? row->l4 == 6
                     : f[i].filt == PSK_FFILT_UDP   ? row->l4 == 17
                     : f[i].filt == PSK_FFILT_MINE  ? (row->flags & PPC_FF_OWN) != 0
                                                    : (row->flags & PPC_FF_ENDED) != 0;
            }
            psk_flows_paint(a);
            if (m->flows.nrows == 0) {
                ok = ok && part_shown("flownone") && strncmp(label_of("flownone"), "NO FLOW MATCHES", 15) == 0;
            }
            CHECK(f[i].what, ok);
        }
        w = m->want_flows;
        tap_obj(part("flowfilt0"));
        CHECK("ALL: back to every flow", a->fl_filt == PSK_FFILT_ALL && wait_page(w, 1500));
    }

    /* paging: the helper's pages of 24 */
    if (m->flows.head.total > PSK_FL_ROWS) {
        w = m->want_flows;
        tap_obj(part("flownext"));
        ok = a->fl_offset == PSK_FL_ROWS && wait_page(w, 1500) && m->flows.head.offset == PSK_FL_ROWS;
        psk_flows_paint(a);
        snprintf(b, sizeof(b), "25-");
        CHECK("paging: the next 24, said where they are", ok && strncmp(label_of("flowpagetext"), b, 3) == 0);
        w = m->want_flows;
        tap_obj(part("flowprev"));
        CHECK("and back to the first", a->fl_offset == 0 && wait_page(w, 1500) && m->flows.head.offset == 0);
    } else {
        printf("     only %u flows: paging checked on a page put into the model\n", (unsigned)m->flows.head.total);
        m->flows.head.total = 130;
        psk_flows_paint(a);
        tap_obj(part("flownext"));
        CHECK("paging: the next 24 asked for", a->fl_offset == PSK_FL_ROWS && part_shown("flowpager"));
        a->fl_offset = 0;
    }

    /* the segments */
    w = m->want_talk;
    tap_obj(part("flowseg1"));
    fpump(1300);
    psk_flows_paint(a);
    {
        struct psk_flow_parts p1;
        struct psk_flow_parts p2;

        ok = a->fl_seg == PSK_FSEG_TALK && part_shown("flowtalk") && !part_shown("flowconv") && m->want_talk != w &&
             m->have_talk && m->talk.n > 0 && part_shown("flowtalk0");
        if (ok) {
            psk_flow_talker_parts(&m->talk.t[0], &p1, &p2);
            ok = says_parts(a->fl.trow_l1[0], &p1) && says_parts(a->fl.trow_l2[0], &p2);
        }
        CHECK("TALKERS: addresses ranked, out and in, from the model's words", ok);
    }
    CHECK("TALKERS: every target a finger's", flows_targets() == 0);
    in_view(a->fl.talk);
    shot("flows-talkers");
    CHECK("every text size: TALKERS whole", flows_sizes("talkers") == 0);
    {
        char host[PPC_ADDR_TEXT];

        snprintf(host, sizeof(host), "%s", m->talk.t[0].ip);
        w = m->want_flows;
        tap_obj(part("flowtalk0"));
        CHECK("a talker's tap: its conversations", a->fl_seg == PSK_FSEG_CONV && strcmp(a->fl_host, host) == 0 &&
                                                       wait_page(w, 1500) && wait_page_held(host, 2500));
        tap_obj(part("flowonly"));
        fpump(200);
    }
    w = m->want_svc;
    tap_obj(part("flowseg2"));
    fpump(1300);
    psk_flows_paint(a);
    {
        char l1[64];
        char l2[128];
        struct psk_flow_parts p2;

        int seen = 0;

        ok = a->fl_seg == PSK_FSEG_SVC && part_shown("flowsvc") && m->want_svc != w && m->have_svc && m->svc.n > 0 &&
             part_shown("flowsvc0");
        if (ok) {
            psk_flow_svc_lines(&m->svc.s[0], l1, sizeof(l1), l2, sizeof(l2));
            psk_flow_svc_parts(&m->svc.s[0], &p2);
            ok = strcmp(lv_label_get_text(a->fl.srow_l1[0]), l1) == 0 && says_parts(a->fl.srow_l2[0], &p2);
        }
        for (i = 0; ok && i < m->svc.n && i < PSK_FL_SVC; i++) {
            unsigned kind = psk_flow_svc_kind(m->svc.s[i].service);

            ok = strcmp(lv_label_get_text(a->fl.srow_tag[i]), psk_flow_kind_word(kind)) == 0;
            seen += kind == PSK_TAG_SEEN;
        }
        CHECK("SERVICES: asked for only on SERVICES; a share bar each, each with its kind: INFERRED from a port, "
              "ICMP SEEN",
              ok && seen > 0);
    }
    in_view(a->fl.svc);
    shot("flows-services");
    CHECK("every text size: SERVICES whole", flows_sizes("services") == 0);
    tap_obj(part("flowseg0"));
    fpump(1300);
    psk_flows_paint(a);
    CHECK("every text size: the map and CONVERSATIONS whole, nothing clipped or cut", flows_sizes("conversations") == 0);
    {
        int bad = 0;
        int th;
        int md;

        for (th = 0; th < pos_theme_count(); th++) {
            for (md = 0; md < POS_MODE_COUNT; md++) {
                char why[96];
                int n;

                pos_theme_select(pos_theme_at(th)->id, pos_mode_name((enum pos_mode)md), why, sizeof(why));
                fpump(60);
                n = audit_page();
                if (n) {
                    printf("     theme %s %s: %d issue(s)\n", pos_theme_at(th)->id, pos_mode_name((enum pos_mode)md), n);
                }
                bad += n;
            }
        }
        {
            char why[96];

            pos_theme_select("doors", "normal", why, sizeof(why));
            fpump(60);
        }
        CHECK("every theme and display mode: nothing on FLOWS clipped or overlapping", bad == 0);
    }
    psk_tab_tapped(a, PSK_TAB_LIVE);
    fpump(200);
    w = m->want_flows;
    fpump(1400);
    CHECK("FLOWS not showing: nothing more is asked", m->want_flows == w);

    /* a flow's sheet */
    psk_key(a, '4');
    wait_page(w, 1500);
    psk_flows_paint(a);
    {
        uint32_t r;
        int tcp = -1;

        for (r = 0; r < m->flows.nrows && tcp < 0; r++) {
            if (m->flows.row[r].l4 == 6 && m->flows.row[r].first_us) {
                tcp = (int)r;
            }
        }
        if (tcp < 0) {
            tcp = 0;
        }
        snprintf(b, sizeof(b), "flowrow%d", tcp);
        id = a->fl.row_id[tcp];
        y = lv_obj_get_scroll_y(a->page[PSK_TAB_FLOWS]);
        tap_obj(part(b));
    }
    {
        int64_t end = mono_ms() + 2000;

        while (mono_ms() < end && !(m->have_flow_one && m->flow1.d.row.id == id)) {
            fpump(20);
        }
    }
    fpump(100);
    psk_fw_paint(a);
    fpump(60);
    {
        struct psk_flow_sheet s;

        psk_flow_sheet(m, (unsigned)a->cfilter, &m->flow1, &s);
        ok = psk_fw_shown(a) && a->fw_id == id && m->flow1.d.row.id == id &&
             strcmp(label_of("flowsheettitle"), s.title) == 0 && containing_in(part("flowsheet"), "BEGAN IT") &&
             containing_in(part("flowsheet"), "EACH WAY") && containing_in(part("flowsheet"), "FIRST PACKET") &&
             containing_in(part("flowsheet"), "ALL ITS PACKETS") && !part_shown("flowsheetwait");
        CHECK("a row's tap opens its flow's sheet: the ends with their roles and kinds, each way, the evidence", ok);
        CHECK("its service with its kind; TCP's timeline when TCP",
              containing_in(part("flowsheetsvc"), m->flow1.d.row.l4 == 6 || m->flow1.d.row.l4 == 17 ? "SERVICE \xc2\xb7 INFERRED"
                                                                                                  : "SERVICE \xc2\xb7 SEEN") &&
                  (m->flow1.d.row.l4 != 6 || s.ntl == 0 || part_shown("flowtimeline")));
    }
    w = m->want_flow;
    fpump(1300);
    CHECK("the sheet asks for its flow once a second while it shows", m->want_flow != w);
    CHECK("no verdict word on the sheet", port_verdicts(part("flowsheet")) == 0);
    CHECK("every target on the sheet a finger's", sheet_targets() == 0);
    if (!portrait) {
        lv_area_t sa;
        lv_area_t ma;

        lv_obj_get_coords(a->fl.sheet, &sa);
        lv_obj_get_coords(a->fl.map, &ma);
        CHECK("wide: the sheet lies over the right column, the map beside it", sa.x1 > ma.x2 && part_shown("flowmap"));
        shot("flows-wide-sheet");
    } else {
        shot("flows-sheet");
    }
    CHECK("every text size: the sheet whole, nothing clipped or cut", flows_sizes("sheet") == 0);

    /* its evidence: the first packet in INSPECT, and Back */
    if (lv_obj_has_flag(a->fl.s_first, LV_OBJ_FLAG_CLICKABLE)) {
        uint32_t first = a->fl.words.first_seq;

        tap_obj(part("flowfirst"));
        CHECK("FIRST PACKET opens it in INSPECT, and remembers the sheet",
              wait_packet(0, 1500) && m->pkt.head.seq == first && psk_inspect_visible(a) && a->origin.set &&
                  a->origin.fw_id == id && !psk_fw_shown(a));
        shot("flows-first-packet");
        ok = app_packetshark.back(app_priv) == 1;
        fpump(200);
        CHECK("Back returns to FLOWS with the flow's sheet open", ok && psk_flows_shown(a) && psk_fw_shown(a) && a->fw_id == id);
    } else {
        printf("     the flow's first packet has left the buffer: FIRST PACKET not tapped\n");
    }
    /* ALL ITS PACKETS: the list holds exactly the flow's packets */
    tap_obj(part("flowall"));
    fpump(200);
    ok = a->cur == PSK_TAB_PACKETS && a->flowf == id && wait_rows(1500) && m->rows_filter_id == a->view_id;
    if (!helper_flow) {
        /* a helper without the engine knows no flow criterion: the view
         * was asked for with it, and the list names the flow */
        printf("     the helper has no flow criterion: the list's packets are not checked against the flow\n");
        m->row_count = 0;
    }
    for (i = 0; ok && i < m->row_count; i++) {
        const struct ppc_evt_row *r = &m->rows[i];

        ok = (strstr(r->src, a->fw_row.a) && strstr(r->dst, a->fw_row.b)) ||
             (strstr(r->src, a->fw_row.b) && strstr(r->dst, a->fw_row.a));
        if (!ok) {
            printf("     row %u: %s -> %s, not the flow's %s - %s\n", i, r->src, r->dst, a->fw_row.a, a->fw_row.b);
        }
    }
    /* (the list's head is one line: a long flow is cut with dots there, and
     * the filter sheet says it whole) */
    snprintf(b, sizeof(b), "FLOW %u \xc2\xb7 ", (unsigned)id);
    if (!(ok && strncmp(lv_label_get_text(a->pk_sum1), b, strlen(b)) == 0)) {
        printf("     cur %d flowf %u (id %u) rows %u filter %u view %u, head '%s' words '%s'\n", (int)a->cur,
               (unsigned)a->flowf, (unsigned)id, (unsigned)m->row_count, (unsigned)m->rows_filter_id, (unsigned)a->view_id,
               lv_label_get_text(a->pk_sum1), a->flowf_words);
    }
    CHECK("ALL ITS PACKETS: PACKETS holds the flow's packets alone, both ways, the flow named over the list",
          ok && strncmp(lv_label_get_text(a->pk_sum1), b, strlen(b)) == 0 && strncmp(a->flowf_words, b, strlen(b)) == 0);
    psk_do(a, PSK_ACT_FILTER);
    fpump(100);
    CHECK("the filter sheet names the flow whole, a row that lets it go",
          psk_fsheet_shown(a) && part_shown("fsflow") && strcmp(lv_label_get_text(a->fs_flow), a->flowf_words) == 0 &&
              target_ok(in_view(part("fsflow")), POCKETUI_ROW_H, "the filter sheet's flow"));
    shot("flows-filter-sheet");
    psk_fsheet_hide(a);
    fpump(60);
    shot("flows-its-packets");
    ok = app_packetshark.back(app_priv) == 1;
    fpump(200);
    CHECK("Back returns to the sheet, the person's own list as it was (no flow)",
          ok && psk_flows_shown(a) && psk_fw_shown(a) && a->fw_id == id && a->flowf == 0);
    ok = app_packetshark.back(app_priv) == 1;
    fpump(100);
    CHECK("Back closes the sheet: FLOWS where it was", ok && !psk_fw_shown(a) && psk_flows_shown(a) &&
                                                          abs((int)(lv_obj_get_scroll_y(a->page[PSK_TAB_FLOWS]) - y)) <= 2);

    /* INSPECT: ITS FLOW */
    psk_set_view(a, (uint8_t)(1u << PPC_CLASS_TCP), "", 0, false);
    psk_select_tab(a, PSK_TAB_PACKETS);
    ok = wait_rows(1500);
    if (ok) {
        uint32_t seq = 0;

        for (i = 0; i < m->row_count && !seq; i++) {
            seq = m->rows[i].cls == PPC_CLASS_TCP ? m->rows[i].seq : 0;
        }
        psk_open_packet(a, seq, 0);
        ok = seq && wait_seq(seq, 1500);
        fpump(150);
        ok = ok && part_shown("itsflow");
        if (!ok) {
            printf("     seq %u, packet %u (class %u), cur %d, itsflow shown %d\n", (unsigned)seq,
                   (unsigned)m->pkt.head.seq, (unsigned)m->pkt.head.cls, (int)a->cur, (int)part_shown("itsflow"));
        }
        CHECK("INSPECT: ITS FLOW, a finger's target", ok && target_ok(in_view(part("itsflow")), POCKETUI_TOUCH_MIN, "ITS FLOW"));
        tap_obj(part("itsflow"));
        {
            int64_t end = mono_ms() + 2000;

            while (mono_ms() < end && !psk_fw_shown(a)) {
                fpump(20);
            }
        }
        fpump(300);
        CHECK("its tap asks for the packet's flow and opens its sheet over INSPECT",
              psk_fw_shown(a) && m->have_flowof && m->flowof.seq == seq && m->flowof.id != 0 && a->fw_id == m->flowof.id &&
                  psk_inspect_visible(a));
        shot("flows-its-flow");
        ok = app_packetshark.back(app_priv) == 1;
        fpump(100);
        CHECK("Back closes it: INSPECT as it was", ok && !psk_fw_shown(a) && psk_inspect_visible(a) &&
                                                     m->pkt.head.seq == seq);
    } else {
        CHECK("INSPECT: a TCP packet to open", false);
    }
    psk_set_view(a, PPC_CLASSES_ALL, "", 0, false);
    psk_tab_tapped(a, PSK_TAB_LIVE);

    /* NETWORK: a device's flows, and Back */
    psk_select_tab(a, PSK_TAB_NETWORK);
    wait_net(2500);
    {
        int host = -1;
        int line = -1;

        for (i = 0; i < m->net.nhosts && host < 0; i++) {
            if (m->net.host[i].ip[0] && strcmp(m->net.host[i].ip, "192.0.2.1") == 0) {
                host = (int)i;
            }
        }
        for (i = 0; i < m->net.nhosts && host < 0; i++) {
            host = m->net.host[i].ip[0] ? (int)i : -1;
        }
        if (host >= 0) {
            char ip[PPC_IP_TEXT];
            char mac[PPC_MAC_TEXT];

            snprintf(ip, sizeof(ip), "%s", m->net.host[host].ip);
            snprintf(mac, sizeof(mac), "%s", m->net.host[host].mac);
            psk_device_open(a, mac);
            fpump(200);
            for (i = 0; i < a->ds_n; i++) {
                line = a->ds_lines[i].go == PSK_GO_FLOWS ? (int)i : line;
            }
            {
                char tag[16];

                snprintf(tag, sizeof(tag), "dtag%d", line >= 0 ? line : 0);
                CHECK("NETWORK: a device's sheet leads to ITS FLOWS, a SEEN line",
                      line >= 0 && strcmp(a->ds_lines[line].text, "ITS FLOWS") == 0 &&
                          strcmp(a->ds_lines[line].host, ip) == 0 && strcmp(label_of(tag), "SEEN") == 0);
            }
            if (line >= 0) {
                char n[16];

                snprintf(n, sizeof(n), "dline%d", line);
                w = m->want_flows;
                tap_obj(part(n));
                CHECK("its tap: FLOWS held to the device's address, every row its own",
                      psk_flows_shown(a) && strcmp(a->fl_host, ip) == 0 && a->origin.set && a->origin.to_flows &&
                          wait_page(w, 1500) && wait_page_held(ip, 2500));
                shot("flows-device");
                ok = app_packetshark.back(app_priv) == 1;
                fpump(200);
                CHECK("Back returns to NETWORK with the device's sheet, FLOWS' list as it was",
                      ok && psk_net_shown(a) && psk_dsheet_shown(a) && a->ds_kind == PSK_DIAG_DEVICE &&
                          strcmp(a->ds_mac, mac) == 0 && !a->fl_host[0]);
                psk_dsheet_hide(a);
            }
        } else {
            CHECK("NETWORK: a device with an address", false);
        }
    }

    /* PORT: the router's flows */
    psk_select_tab(a, PSK_TAB_PORT);
    fpump(1500);
    {
        struct psk_port_ref r;
        const char *router;
        int line = -1;

        if (!psk_flow_router(m)) {
            /* the synthetic source names none yet: an IPv6 router PORT heard */
            m->have_port_lists = true;
            m->port.nrtr = 1;
            snprintf(m->port.rtr[0].ip, sizeof(m->port.rtr[0].ip), "fe80::1");
        }
        router = psk_flow_router(m);
        memset(&r, 0, sizeof(r));
        r.what = PSK_PSH_TILE;
        r.tile = PSK_TILE_ROUTERS;
        psk_port_open(a, &r);
        fpump(100);
        for (i = 0; i < a->ds_n; i++) {
            line = a->ds_lines[i].go == PSK_GO_FLOWS ? (int)i : line;
        }
        CHECK("PORT: the ROUTERS tile's sheet leads to FLOWS OF THE ROUTER",
              router && line >= 0 && strcmp(a->ds_lines[line].text, "FLOWS OF THE ROUTER") == 0 &&
                  strcmp(a->ds_lines[line].host, router) == 0);
        if (line >= 0) {
            char n[16];
            char rt[PPC_ADDR_TEXT];

            snprintf(rt, sizeof(rt), "%s", router);
            snprintf(n, sizeof(n), "dline%d", line);
            tap_obj(part(n));
            fpump(300);
            CHECK("its tap: FLOWS held to the router's address", psk_flows_shown(a) && strcmp(a->fl_host, rt) == 0);
            ok = app_packetshark.back(app_priv) == 1;
            fpump(200);
            CHECK("Back returns to PORT's sheet", ok && psk_port_shown(a) && psk_dsheet_shown(a) && a->ds_kind == PSK_DIAG_PORT);
            psk_dsheet_hide(a);
        }
    }

    /* the summary's FLOWS line, after STOP */
    psk_do(a, PSK_ACT_STOP);
    wait_state(PPC_STATE_STOPPED, 2500);
    psk_tab_tapped(a, PSK_TAB_LIVE);
    fpump(400);
    {
        char n[16];

        snprintf(n, sizeof(n), "sumrow%u", (unsigned)PSK_SUM_FLOWS);
        psk_flow_summary(m, b, sizeof(b));
        ok = summary_on() && b[0] && summary_says(PSK_SUM_FLOWS, b) && clickable_part(n) && strstr(b, " FLOWS") != NULL;
        CHECK("the summary after STOP: a FLOWS line, a tap to FLOWS", ok && target_ok(in_view(part(n)), 40, "the FLOWS line"));
        shot("flows-summary");
        tap_obj(part(n));
        fpump(200);
        CHECK("and it opens FLOWS, a stopped capture's flows still there", psk_flows_shown(a) && m->have_flow);
    }
    if (!portrait) {
        lv_obj_scroll_to_y(a->page[PSK_TAB_FLOWS], 0, LV_ANIM_OFF);
        fpump(1200);
        psk_flows_paint(a);
        shot("flows-wide");
        CHECK("wide, stopped: the top row fits at every text size", top_row_fits("stopped") == 0);
    }
    app_stop();
    CHECK("FLOWS: closing leaves no helper", no_child());

    /* AIR: no FLOWS at all, LIVE and the summary as before */
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:400:1", 1);
    app_start();
    a = app();
    tap("air0");
    tap("START CAPTURE");
    tap("LISTEN");
    wait_for("CAPTURING", 3500);
    fpump(1500);
    CHECK("AIR: no FLOWS tab and no FLOWS line on LIVE, keys as before",
          a->model->air && !part_shown("tab5") && !part_shown("flowline") && psk_screen_tabs(a, order) == 3 &&
              !psk_key(a, '4') && a->model->want_flows == 0);
    psk_do(a, PSK_ACT_STOP);
    wait_state(PPC_STATE_STOPPED, 2500);
    psk_select_tab(a, PSK_TAB_LIVE);
    fpump(300);
    {
        char n[16];

        snprintf(n, sizeof(n), "sumrow%u", (unsigned)PSK_SUM_FLOWS);
        CHECK("AIR: no FLOWS line in the summary", summary_on() && !part_shown(n));
    }
    psk_do(a, PSK_ACT_DISCARD);
    fpump(100);
    psk_sheet_answer(a, true);
    fpump(400);
    app_stop();
    CHECK("AIR: closing leaves no helper", no_child());
}

/* The poll's cost with FLOWS showing at 8,000 pps, the engine's own flows
 * on it, its lists asked for each second: under the bound LIVE's holds. */
static void flows_cost(void)
{
    int64_t poll_us = 0;
    int64_t frame_us = 0;
    struct psk_app *a;

    setenv("POCKETOS_CAPTURE_SOURCE", "synth:8000:1", 1);
    app_start();
    a = app();
    helper_flow = true;
    served_flows = served_fmap = served_talk = served_svc = served_flow = served_flowof = 0;
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(2000);
    helper_flow = a->model->have_flow;
    serve_paints = false;
    psk_select_tab(a, PSK_TAB_FLOWS);
    fpump(1500);
    psk_app_cost(app_priv, NULL, NULL, 1);
    fpump(3000);
    psk_app_cost(app_priv, &poll_us, &frame_us, 0);
    printf("     FLOWS at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us, (long long)frame_us);
    CHECK("FLOWS showing at 8,000 pps: the poll's work stays under 4 ms", poll_us > 0 && poll_us < 4000);
    if (a->model->have_flows && a->model->flows.nrows) {
        psk_flow_open(a, a->model->flows.row[0].id, &a->model->flows.row[0]);
        fpump(1500);
        psk_app_cost(app_priv, NULL, NULL, 1);
        fpump(3000);
        psk_app_cost(app_priv, &poll_us, &frame_us, 0);
        printf("     a flow's sheet at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us,
               (long long)frame_us);
        CHECK("a flow's sheet showing at 8,000 pps: the poll's work stays under 4 ms", poll_us > 0 && poll_us < 4000);
    }
    serve_paints = true;
    app_stop();
    CHECK("and no helper is left", no_child());
}

/* ---- EVIDENCE OUT (protocol 13; docs/apps/packetshark/EVIDENCE.md §4, DS §59.16) ------------------- *
 *
 * CAPTURES with captures and exports the test puts in the folder: its rows,
 * its switch, a file's sheet (a capture's OPEN, EXPORT… and DELETE, an
 * export's DELETE alone with where it opens), DELETE's question; nothing to
 * export while capturing; every way to the EXPORT sheet opening its scope
 * (the summary's ALL, PACKETS' SHOWN and PINNED, a flow's FLOW, a device's
 * DEVICE, a finding's FINDING and a TO CHECK item's, PORT's REPORT, a
 * mark's TIME, a capture's from CAPTURES); the sheet's words for HEADERS
 * and FULL, CSV's tables, the count, the export's progress, file and
 * refusals; the filter's EXPRESSION (good, bad, cleared, a quick term) on
 * the real helper's vexpr; SAVE's format; both shapes, Small and Large.
 * Alone with PACKETSHARK_ONLY=evidence (PACKETSHARK_SHAPE as for n1). */

/* The helper's own answers (pos_capture.c cmd_xcount, cmd_export): the
 * count the sheet asked for, and an export to its end, waited for through
 * the app's poll and painted as it paints them. Nothing is put into the
 * model by the test. */
static bool x_says(const char *name, const char *needle);
static bool x_is(const char *name, const char *text);

static bool x_wait_count(int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end && !app()->model->have_xcount) {
        pump(20);
    }
    return app()->model->have_xcount;
}

/* The count came, not refused, and the poll painted it. */
static bool x_counted(void)
{
    const struct psk_model *m = app()->model;
    bool ok = x_wait_count(3000) && m->xc_fail[0] == '\0';

    pump(60);
    if (!ok) {
        printf("     the count: %s\n", m->have_xcount ? m->xc_fail : "not answered");
    }
    return ok;
}

/* A line of the sheet names a figure of the helper's, as the app writes
 * figures ("48 417"), with what follows it. */
static bool x_says_figure(const char *name, uint64_t n, const char *tail)
{
    char a[32];
    char want[160];

    snprintf(want, sizeof(want), "%s%s", psk_fmt_count(n, a, sizeof(a)), tail);
    return x_says(name, want);
}

/* An export asked for, to its end (written or refused). Whether the poll
 * saw it run, and whether its progress was said then as the sheet says it. */
static bool x_wait_export(int ms, bool *run_seen, bool *run_words)
{
    struct psk_model *m = app()->model;
    int64_t end = mono_ms() + ms;

    *run_seen = false;
    *run_words = true;
    while (mono_ms() < end && m->xp_phase != PSK_XP_DONE && m->xp_phase != PSK_XP_FAIL) {
        if (m->xp_phase == PSK_XP_RUN && !*run_seen) {
            char want[96];
            char d[32];
            char t[32];

            *run_seen = true;
            snprintf(want, sizeof(want), "WRITING \xc2\xb7 %s OF %s", psk_fmt_count(m->xp.done, d, sizeof(d)),
                     psk_fmt_count(m->xp.total, t, sizeof(t)));
            *run_words = x_is("xsout0", want) && lv_obj_has_state(part("xsgo"), LV_STATE_DISABLED);
        }
        pump(5);
    }
    pump(40);
    return m->xp_phase == PSK_XP_DONE || m->xp_phase == PSK_XP_FAIL;
}

/* A fitted label's words (psk_fit_words): its line breaks stand for a
 * space or a " · ", so both sides are read without dots, breaks or double
 * spaces. */
static void x_norm(const char *s, char *out, size_t n)
{
    size_t o = 0;

    for (; s && *s && o + 1 < n; s++) {
        char c = *s;

        if ((unsigned char)s[0] == 0xc2 && (unsigned char)s[1] == 0xb7) {
            s++;
            continue;
        }
        if (c == '\n') {
            c = ' ';
        }
        if (c == ' ' && (o == 0 || out[o - 1] == ' ')) {
            continue;
        }
        out[o++] = c;
    }
    while (o > 0 && out[o - 1] == ' ') {
        o--;
    }
    out[o] = '\0';
}

static bool x_says(const char *name, const char *needle)
{
    char got[1200];
    char want[600];

    x_norm(label_of(name), got, sizeof(got));
    x_norm(needle, want, sizeof(want));
    if (!strstr(got, want)) {
        printf("     %s says '%s', not '%s'\n", name, got, want);
        return false;
    }
    return true;
}

static bool x_starts(const char *name, const char *needle)
{
    char got[1200];
    char want[600];

    x_norm(label_of(name), got, sizeof(got));
    x_norm(needle, want, sizeof(want));
    return strncmp(got, want, strlen(want)) == 0;
}

static bool x_is(const char *name, const char *text)
{
    char got[1200];
    char want[600];

    x_norm(label_of(name), got, sizeof(got));
    x_norm(text, want, sizeof(want));
    if (strcmp(got, want) != 0) {
        printf("     %s says '%s', not '%s'\n", name, got, want);
        return false;
    }
    return true;
}

/* A file in the captures folder, written at a moment (seconds ago). */
static void x_file(const char *name, const char *text, int64_t ago)
{
    char path[700];
    FILE *f;
    struct timespec ts[2];

    snprintf(path, sizeof(path), "%s/%s", captures_dir, name);
    f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
    chmod(path, 0600);
    clock_gettime(CLOCK_REALTIME, &ts[0]);
    ts[0].tv_sec -= ago;
    ts[1] = ts[0];
    utimensat(AT_FDCWD, path, ts, 0);
}

/* A small classic capture the helper can reopen: three ARP requests from
 * documentation addresses, microsecond stamps, Ethernet. */
static void x_pcap(const char *name, int64_t ago)
{
    static const uint8_t arp[42] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x02, 0x00, 0x5e, 0x10, 0x00, 0x0a, 0x08, 0x06,
                                     0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x01, 0x02, 0x00, 0x5e, 0x10, 0x00, 0x0a,
                                     192,  0,    2,    10,   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 192,  0,    2,    1 };
    char path[700];
    uint32_t gh[6] = { 0xa1b2c3d4u, 0x00040002u, 0, 0, 65535, 1 };
    FILE *f;
    unsigned i;
    struct timespec ts[2];

    snprintf(path, sizeof(path), "%s/%s", captures_dir, name);
    f = fopen(path, "wb");
    if (!f) {
        return;
    }
    fwrite(gh, sizeof(gh), 1, f);
    for (i = 0; i < 3; i++) {
        uint32_t rh[4] = { 1765790000u + i, 1000u * i, sizeof(arp), sizeof(arp) };

        fwrite(rh, sizeof(rh), 1, f);
        fwrite(arp, sizeof(arp), 1, f);
    }
    fclose(f);
    chmod(path, 0600);
    clock_gettime(CLOCK_REALTIME, &ts[0]);
    ts[0].tv_sec -= ago;
    ts[1] = ts[0];
    utimensat(AT_FDCWD, path, ts, 0);
}

/* The folder as the helper makes it (0700), with neither captures nor
 * exports in it. */
static void x_clear(void)
{
    DIR *d;
    struct dirent *e;
    char path[700];

    mkdir(captures_dir, 0700);
    clear_saved();
    d = opendir(captures_dir);
    while (d && (e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "export-", 7) == 0) {
            snprintf(path, sizeof(path), "%s/%s", captures_dir, e->d_name);
            unlink(path);
        }
    }
    if (d) {
        closedir(d);
    }
}

static bool x_exists(const char *name)
{
    char path[700];

    snprintf(path, sizeof(path), "%s/%s", captures_dir, name);
    return access(path, F_OK) == 0;
}

/* The EXPORT sheet shows, from this entry, with this scope chosen. */
static bool x_scope_is(unsigned from, unsigned scope)
{
    const struct psk_app *a = app();

    return psk_xsheet_shown(a) && a->xs.x.from == from && psk_xo_scope_now(&a->xs.x)->spec.scope == scope;
}

/* Nothing cut, overlapping or wrapping where it must not on obj, at every
 * text size; shots at Large. Ends at Small. */
static int x_sizes(const char *what, lv_obj_t *obj, bool sheet)
{
    struct psk_app *a = app();
    int bad = 0;
    int k;

    for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
        char where[96];
        int n = 0;

        pos_theme_select_text_size((enum pos_text_size)k);
        pump(150);
        psk_xsheet_paint(a);
        psk_cap_paint(a);
        psk_ssheet_paint(a);
        psk_fsheet_expr_paint(a);
        if (a->sheet_kind == PSK_SHEET_SAVE) {
            psk_sheet_show(a, PSK_SHEET_SAVE); /* its words fitted for the size */
        }
        pump(80);
        lv_obj_scroll_to_y(obj, 0, LV_ANIM_OFF);
        pump(40);
        snprintf(where, sizeof(where), "EVIDENCE OUT %s, %s", what, pos_text_size_name((enum pos_text_size)k));
        lv_obj_update_layout(app_body);
        if (sheet) {
            pocketui_audit(obj, audit_issue, &n, NULL);
        } else {
            n = audit_page();
        }
        n += dots_wrapped(obj) + dotted(obj) + cut_labels(obj, a->frame, where);
        if (n) {
            printf("     %s: %d issue(s)\n", where, n);
        }
        bad += n;
        if (k == POS_TEXT_SIZE_LARGE) {
            char s[64];

            snprintf(s, sizeof(s), "evidence-%s-large", what);
            if (strcmp(what, "done") == 0 || strcmp(what, "exporting") == 0) {
                in_view(shown_in_frame(a->xs.to_caps) ? a->xs.to_caps : a->xs.go); /* the outcome, over the buttons */
            }
            shot(s);
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(150);
    psk_xsheet_paint(a);
    psk_cap_paint(a);
    psk_ssheet_paint(a);
    psk_fsheet_expr_paint(a);
    pump(60);
    return bad;
}

/* Every shown, tappable target of the EXPORT sheet a finger's. */
static int x_targets(void)
{
    struct psk_app *a = app();
    lv_obj_t *t[PSK_XO_SCOPES + PPC_XF_COUNT + PPC_XT_COUNT + 3];
    unsigned n = 0;
    unsigned i;
    int bad = 0;

    for (i = 0; i < PSK_XO_SCOPES; i++) {
        t[n++] = a->xs.scope[i];
    }
    for (i = 0; i < PPC_XF_COUNT; i++) {
        t[n++] = a->xs.fmt[i];
    }
    for (i = 0; i < PPC_XT_COUNT; i++) {
        t[n++] = a->xs.table[i];
    }
    t[n++] = a->xs.to_caps;
    t[n++] = a->xs.close;
    t[n++] = a->xs.go;
    for (i = 0; i < n; i++) {
        if (shown_in_frame(t[i])) {
            bad += !target_ok(in_view(t[i]), POCKETUI_TOUCH_MIN, "an EXPORT sheet's target");
        }
    }
    lv_obj_scroll_to_y(a->xs.sheet, 0, LV_ANIM_OFF);
    pump(40);
    return bad;
}

static void evidence_part(bool portrait)
{
    struct psk_app *a;
    struct psk_model *m;
    char b[400];
    char cap1[64];
    const char *when0;
    int ok;
    int k;
    unsigned i;
    bool pcapng = ppc_save_name_ok("capture-20261215-090000.pcapng");

    x_clear();
    snprintf(cap1, sizeof(cap1), "%s", pcapng ? "capture-20261215-090000.pcapng" : "capture-20261215-090000.pcap");
    x_file(cap1, "a capture: its bytes are the helper's, never read here", 7200);
    x_file("capture-20261215-090000.json", "{}", 7200);
    x_pcap("capture-20261214-080000.pcap", 90000); /* a real one: EXPORT… reopens it */
    x_file("export-20261215-100000-flow.csv", "flow,a,b\n", 3600);
    x_file("export-20261215-110000-all.html", "<html></html>", 1800);
    x_file("export-20261215-120000-shown.pcapng", "export", 600);
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:400:1", 1);
    app_start();
    a = app();
    m = a->model;

    /* CAPTURES from setup */
    CHECK("EVIDENCE OUT: setup's CAPTURES counts captures and exports", containing_in(part("saves"), "5 \xc2\xb7 ") != NULL);
    tap_obj(part("saves"));
    pump(100);
    ok = psk_cap_shown(a) && a->nfiles == 5 && a->files[0].kind == PSK_FILE_EXPORT && a->files[3].kind == PSK_FILE_CAPTURE &&
         strcmp(a->files[3].name, cap1) == 0 && a->files[3].record && !a->files[4].record;
    CHECK("CAPTURES: captures and exports, newest first, a capture's record said", ok);
    CHECK("CAPTURES: the head, the free space, the switch where both kinds are there",
          x_says("caphead", "2 CAPTURES \xc2\xb7 3 EXPORTS") && x_says("capfree", "FREE ON THIS DEVICE") &&
              part_shown("capshows") && tab_lit(PSK_TAB_LIVE) && !part_shown("summary"));
    {
        /* the newest file was dated 600 s ago: YESTERDAY in the first ten
         * minutes after local midnight, else TODAY */
        time_t now = time(NULL);
        time_t then = now - 600;
        struct tm tn;
        struct tm tt;

        localtime_r(&now, &tn);
        localtime_r(&then, &tt);
        when0 = tn.tm_year == tt.tm_year && tn.tm_yday == tt.tm_yday ? "TODAY" : "YESTERDAY";
    }
    CHECK("CAPTURES: a row says when and what",
          containing_in(part("capwhen0"), when0) && x_says("capwhat0", "EXPORT \xc2\xb7 SHOWN \xc2\xb7 PCAPNG") &&
              x_says("capwhat3", "WITH ITS RECORD") && x_says("capwhat4", "NO RECORD BESIDE IT"));
    ok = 1;
    for (i = 0; i < 5; i++) {
        ok = ok && target_ok(in_view(a->cap.row[i]), POCKETUI_TOUCH_MIN, "a CAPTURES row");
    }
    for (i = 0; i < PSK_FILES_SHOWS; i++) {
        ok = ok && target_ok(in_view(a->cap.show[i]), POCKETUI_TOUCH_MIN, "the switch");
    }
    CHECK("CAPTURES: every row and the switch a finger's", ok && target_ok(part("capclose"), 56, "BACK"));
    lv_obj_scroll_to_y(a->cap.page, 0, LV_ANIM_OFF);
    shot("evidence-captures");
    CHECK("CAPTURES: nothing cut or wrapped, Small to Large", x_sizes("captures", a->cap.page, false) == 0);
    tap_obj(part("capshow2"));
    CHECK("the switch: EXPORTS alone", a->nfiles == 3 && a->files[2].kind == PSK_FILE_EXPORT && a->cap_show == PSK_FILES_EXPORTS);
    tap_obj(part("capshow1"));
    CHECK("the switch: CAPTURES alone", a->nfiles == 2 && a->files[0].kind == PSK_FILE_CAPTURE);
    tap_obj(part("capshow0"));

    /* an export's sheet: DELETE alone, and where it opens */
    k = saved_index("export-20261215-100000-flow.csv");
    tap_obj(k >= 0 ? a->cap.row[k] : NULL);
    CHECK("an export's sheet: its name, where it opens, how it leaves; DELETE alone",
          psk_ssheet_shown(a) && x_is("ssname", "export-20261215-100000-flow.csv") &&
              x_says("ssopens", "SPREADSHEET") && x_says("ssleaves", "ONLY BY SSH OR THE CARD") &&
              !part_shown("ssopen") && !part_shown("ssexport") && part_shown("ssdelete") &&
              target_ok(part("ssdelete"), POCKETUI_TOUCH_MIN, "DELETE"));
    shot("evidence-export-file-sheet");
    tap_obj(part("ssdelete"));
    CHECK("DELETE asks: an export alone", shown("Delete this export?") && containing_in(app_body, "the capture it was made from stays"));
    tap_last("DELETE");
    pump(200);
    CHECK("and deletes it alone", !x_exists("export-20261215-100000-flow.csv") && x_exists(cap1) &&
                                      x_exists("capture-20261215-090000.json") && !psk_ssheet_shown(a) && a->nfiles == 4);

    /* a capture's sheet */
    k = saved_index("capture-20261214-080000.pcap");
    tap_obj(k >= 0 ? a->cap.row[k] : NULL);
    CHECK("a capture's sheet: OPEN, EXPORT… and DELETE, each a finger's",
          psk_ssheet_shown(a) && part_shown("ssopen") && part_shown("ssexport") && part_shown("ssdelete") &&
              containing_in(part("ssexport"), "EXPORT\xe2\x80\xa6") && target_ok(part("ssopen"), 64, "OPEN") &&
              target_ok(part("ssexport"), 64, "EXPORT") && target_ok(part("ssclose"), 64, "CLOSE") &&
              x_says("sswhat", "CAPTURE \xc2\xb7 PCAP \xc2\xb7 ") && x_says("ssopens", "WIRESHARK"));
    shot("evidence-capture-sheet");
    CHECK("its sheet: nothing cut or wrapped, Small to Large", x_sizes("capture-sheet", a->cap.sheet, true) == 0);
    /* EXPORT… on a capture: reopened, then the sheet, the whole capture */
    tap_obj(part("ssexport"));
    ok = wait_reopened(6000);
    pump(300);
    CHECK("EXPORT… on a capture: it is reopened, then the EXPORT sheet, the whole capture",
          ok && !psk_cap_shown(a) && x_scope_is(PSK_XO_CAPTURES, PPC_XS_ALL) &&
              x_says("xsdetail", "capture-20261214-080000.pcap"));
    CHECK("the count is asked, and the helper counts the reopened capture: its three packets, whole",
          m->want_xcount != 0 && x_counted() && m->xc.packets == 3 && m->xc.whole == 3 && m->xc.summary_only == 0 &&
              x_says("xshold0", "3 PACKETS IN SCOPE") && x_says("xshold1", "3 KEEP THEIR BYTES"));
    CHECK("a reopened capture without its record: its export leaves payload out, and says so (H1)",
          x_says("xspriv0", "PAYLOAD LEFT OUT"));
    app_packetshark.back(app_priv);
    pump(60);
    CHECK("Back closes the sheet", !psk_xsheet_shown(a));
    psk_cap_show(a, true);
    pump(100);
    k = saved_index("capture-20261214-080000.pcap");
    tap_obj(k >= 0 ? a->cap.row[k] : NULL);
    CHECK("the capture on the screen: OPEN NOW, no DELETE", psk_file_open_state(a, &a->cap.file) == PSK_XO_OPEN_IS_OPEN &&
                                                              x_says("ssnote", "OPEN NOW") &&
                                                              lv_obj_has_state(part("ssdelete"), LV_STATE_DISABLED));
    psk_ssheet_hide(a);
    psk_cap_show(a, false);
    psk_do(a, PSK_ACT_DISCARD); /* CLOSE: the file stays */
    pump(800);

    /* a capture: while it runs, nothing is exported */
    tap("START CAPTURE");
    wait_for("CAPTURING", 3500);
    pump(2000);
    psk_mark(a);
    pump(1500);
    if (psk_evp_shown(a)) {
        psk_evp_show(a, false);
    }
    psk_select_tab(a, PSK_TAB_PACKETS);
    pump(300);
    CHECK("while capturing: no EXPORT… anywhere, and no CAPTURES",
          !psk_export_offered(a) && !containing_in(part("bar0"), "EXPORT") &&
              (psk_cap_show(a, true), !psk_cap_shown(a)));
    psk_select_tab(a, PSK_TAB_LIVE);
    psk_do(a, PSK_ACT_STOP);
    wait_state(PPC_STATE_STOPPED, 2000);
    pump(400);

    /* the summary: EXPORT… and CAPTURES */
    CHECK("stopped: the summary's EXPORT… and CAPTURES, each a finger's",
          summary_on() && part_shown("sumexport") && part_shown("sumfiles") &&
              target_ok(in_view(part("sumexport")), POCKETUI_TOUCH_MIN, "EXPORT…") &&
              target_ok(in_view(part("sumfiles")), POCKETUI_TOUCH_MIN, "CAPTURES"));
    in_view(part("sumways"));
    shot("evidence-summary");
    tap_obj(part("sumexport"));
    CHECK("the summary's EXPORT…: the whole capture, PCAPNG", x_scope_is(PSK_XO_SUMMARY, PPC_XS_ALL) &&
                                                               a->xs.x.format == PPC_XF_PCAPNG &&
                                                               x_is("xshead", "THE WHOLE CAPTURE"));
    CHECK("HEADERS: headers and plumbing only, no payload",
          x_says("xspriv0", "HEADERS \xc2\xb7 HEADERS AND NETWORK PLUMBING ONLY, NO PAYLOAD") ||
              x_says("xspriv0", "HEADERS AND NETWORK PLUMBING ONLY"));
    CHECK("where: on this device, nothing sent", x_says("xswhere0", "NOTHING IS SENT"));
    ok = x_counted();
    CHECK("what it holds, as the helper counted it: every packet held in scope, kept whole or summary only, its size",
          ok && m->xc.packets > 0 && m->xc.packets == m->c.last_seq - m->c.first_seq + 1u &&
              m->xc.whole + m->xc.summary_only == m->xc.packets && m->xc.expired == 0 && m->xc.bytes > 0 &&
              x_says_figure("xshold0", m->xc.packets, " PACKETS IN SCOPE") &&
              x_says_figure("xshold1", m->xc.whole, " KEEP THEIR BYTES") &&
              x_says_figure("xshold2", m->xc.summary_only, " SUMMARY ONLY") && x_says_figure("xshold3", 0, " EXPIRED") &&
              x_starts("xshold4", "ABOUT "));
    printf("     the helper's count: %u packets, %u whole, %u summary only, at most %llu bytes\n",
           (unsigned)m->xc.packets, (unsigned)m->xc.whole, (unsigned)m->xc.summary_only, (unsigned long long)m->xc.bytes);
    CHECK("EXPORT is the one primary, and every target a finger's",
          !lv_obj_has_state(part("xsgo"), LV_STATE_DISABLED) && x_targets() == 0);
    shot("evidence-export-all");
    CHECK("the sheet: nothing cut or wrapped, Small to Large", x_sizes("export-all", a->xs.sheet, true) == 0);
    /* FULL */
    a->run_full = true;
    psk_export_open(a, PSK_XO_SUMMARY, NULL);
    pump(60);
    CHECK("FULL: whole packets and what they may hold, in the warning tone",
          x_says("xspriv0", "! FULL") && x_says("xspriv0", "PASSWORDS OR PERSONAL DATA"));
    shot("evidence-export-full");
    a->run_full = false;
    psk_export_open(a, PSK_XO_SUMMARY, NULL); /* HEADERS again */
    pump(60);
    /* CSV and its tables */
    tap_obj(part("xsfmt2"));
    ok = a->xs.x.format == PPC_XF_CSV && part_shown("xstables") && part_shown("xstable0") && part_shown("xstable4") &&
         x_says("xsdetail", "ONE TABLE OF ITS FLOWS") && x_says("xspriv0", "NO DNS NAMES") &&
         x_says("xspriv1", "ONLY FOR INFRASTRUCTURE");
    CHECK("CSV: a table of the whole capture, its privacy said", ok);
    tap_obj(part("xstable3"));
    CHECK("a table chosen, a new count of it asked", a->xs.x.table == PPC_XT_FINDINGS && a->xs.spec.table == PPC_XT_FINDINGS &&
                                                      a->xs.spec.format == PPC_XF_CSV);
    ok = x_counted();
    CHECK("the table's count, the helper's: a summary of the whole capture, its packets",
          ok && x_says("xshold0", "A SESSION SUMMARY OF THE WHOLE CAPTURE") &&
              x_says_figure("xshold1", m->xc.packets, " PACKETS") && x_starts("xshold3", "ABOUT "));
    shot("evidence-export-csv");
    CHECK("CSV: nothing cut or wrapped, Small to Large", x_sizes("export-csv", a->xs.sheet, true) == 0);
    tap_obj(part("xsfmt0"));
    CHECK("PCAPNG again: counted anew by the helper", x_counted() && x_says_figure("xshold0", m->xc.packets, " PACKETS IN SCOPE"));
    /* EXPORT: the helper writes the file */
    {
        uint32_t whole = m->xc.whole;
        uint32_t left = m->xc.summary_only + m->xc.expired;
        bool run_seen = false;
        bool run_words = true;
        char name[PPC_EXPORT_NAME];

        tap_obj(part("xsgo"));
        CHECK("EXPORT asks the helper", m->want_export != 0 && m->xp_phase != PSK_XP_NONE);
        ok = x_wait_export(10000, &run_seen, &run_words);
        snprintf(name, sizeof(name), "%s", m->xp.name);
        CHECK("the helper writes it: export.done, a name of its own, the file in the folder, the packets the count kept whole",
              ok && m->xp_phase == PSK_XP_DONE && ppc_export_name_ok(name) && x_exists(name) && m->xp.done == whole &&
                  m->xp.total == whole && m->xp.omitted == left && m->xp.bytes > 0);
        printf("     %s: %u packets, %llu bytes, %s\n", name, (unsigned)m->xp.done, (unsigned long long)m->xp.bytes,
               run_seen ? "its progress seen by the poll" : "written before the poll saw it run");
        CHECK("while it ran, its progress in words and EXPORT waiting (when the poll saw it run)", !run_seen || run_words);
        snprintf(b, sizeof(b), "WRITTEN \xc2\xb7 %s", name);
        CHECK("written: its name, its size, what was left out, and the way to CAPTURES",
              x_says("xsout0", b) && x_says_figure("xsout1", m->xp.done, " WRITTEN") &&
              (left ? x_starts("xsout2", "! ") : x_says("xsout2", "NOTHING OF THE SCOPE LEFT OUT")) && part_shown("xstocaps") &&
              target_ok(in_view(part("xstocaps")), POCKETUI_TOUCH_MIN, "OPEN CAPTURES"));
        shot("evidence-done");
        CHECK("done: nothing cut or wrapped, Small to Large", x_sizes("done", a->xs.sheet, true) == 0);
    }
    {
        /* the helper's own refusals, asked through the session as the sheet
         * asks: a flow it does not hold, a time with nothing in it */
        static const struct {
            unsigned scope;
            uint32_t id;
            uint64_t from_ms;
            uint64_t to_ms;
            const char *code;
        } bad[] = { { PPC_XS_FLOW, 999999u, 0, 0, "badscope" }, { PPC_XS_TIME, 0, 999000000ull, 999001000ull, "empty" } };
        struct ppc_export_spec s;
        bool run_seen;
        bool run_words;

        ok = 1;
        for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            memset(&s, 0, sizeof(s));
            s.scope = (uint8_t)bad[i].scope;
            s.format = PPC_XF_PCAPNG;
            s.id = bad[i].id;
            s.from_ms = bad[i].from_ms;
            s.to_ms = bad[i].to_ms;
            ok = ok && psk_session_export(a->session, m, &s) == 0 && x_wait_export(3000, &run_seen, &run_words) &&
                 m->xp_phase == PSK_XP_FAIL && strcmp(m->xp.name, bad[i].code) == 0 && x_starts("xsout0", "! NOT WRITTEN") &&
                 !part_shown("xstocaps");
            if (!ok) {
                printf("     %s: phase %u, '%s'\n", bad[i].code, (unsigned)m->xp_phase, m->xp.name);
            }
        }
        CHECK("the helper's refusals (badscope, empty) in their words, none with a way to CAPTURES", ok);
    }
    {
        bool run_seen;
        bool run_words;
        char name[PPC_EXPORT_NAME];

        tap_obj(part("xsgo"));
        ok = x_wait_export(10000, &run_seen, &run_words) && m->xp_phase == PSK_XP_DONE;
        snprintf(name, sizeof(name), "%s", m->xp.name);
        tap_obj(part("xstocaps"));
        CHECK("EXPORT again, then OPEN CAPTURES: the file the helper wrote is listed",
              ok && psk_cap_shown(a) && !psk_xsheet_shown(a) && saved_index(name) >= 0);
    }
    app_packetshark.back(app_priv);
    pump(60);

    /* the filter's EXPRESSION, on the helper's own vexpr */
    psk_select_tab(a, PSK_TAB_PACKETS);
    wait_rows(2000);
    {
        uint32_t seqs[4];

        if (rows_shown(seqs, 4) > 0) {
            psk_open_packet(a, seqs[0], 0);
            wait_packet(0, 1500);
            if (!a->wide) {
                app_packetshark.back(app_priv);
            }
        }
    }
    psk_do(a, PSK_ACT_FILTER);
    pump(100);
    CHECK("the filter sheet: EXPRESSION, APPLY and CLEAR, quick terms from the packet, the words, the three filters",
          psk_fsheet_shown(a) && part_shown("fsexpr") && target_ok(in_view(part("fsapply")), 64, "APPLY") &&
              target_ok(in_view(part("fseclear")), 64, "CLEAR") && part_shown("fsterm0") &&
              target_ok(in_view(part("fsterm0")), 64, "a quick term") && x_says("fshelp", "portrange") &&
              x_is("fsfkey0", "CAPTURE FILTER") && x_says("fsfval0", "EVERYTHING") &&
              x_says("fsfval2", "USES THE DISPLAY FILTER"));
    lv_textarea_set_text(part("fsexpr"), "");
    tap_obj(part("fsterm0"));
    snprintf(b, sizeof(b), "%s", lv_textarea_get_text(part("fsexpr")));
    CHECK("a quick term goes into the field", strcmp(b, a->fs_term_text[0]) == 0 && b[0]);
    lv_textarea_set_text(part("fsexpr"), "TCP and  port 443");
    tap_obj(part("fsapply"));
    {
        int64_t end = mono_ms() + 2000;

        while (mono_ms() < end && a->vx_wait) {
            pump(20);
        }
    }
    CHECK("APPLY: the helper's canonical text, in the field and in PACKETS' words",
          strcmp(a->vexpr, "tcp and port 443") == 0 && x_says("fsenote", "SHOWN IN PACKETS AS tcp and port 443") &&
              strcmp(lv_textarea_get_text(part("fsexpr")), "tcp and port 443") == 0 &&
              strstr(lv_label_get_text(a->pk_sum1), "tcp and port 443") && m->vx.view_id == a->view_id);
    shot("evidence-filter-good");
    in_view(part("fsfilters"));
    shot("evidence-filter-filters");
    lv_obj_scroll_to_y(a->fsheet, 0, LV_ANIM_OFF);
    CHECK("the filter sheet: nothing cut or wrapped, Small to Large", x_sizes("filter-good", a->fsheet, true) == 0);
    lv_textarea_set_text(part("fsexpr"), "tcp and hots 192.0.2.7");
    tap_obj(part("fsapply"));
    {
        int64_t end = mono_ms() + 2000;

        while (mono_ms() < end && a->vx_wait) {
            pump(20);
        }
    }
    pump(60);
    {
        lv_obj_t *err = lv_obj_get_child(lv_obj_get_parent(part("fsexpr")), 1);

        CHECK("a bad expression: why, at which character, the caret there; the view as it was",
              a->vx_bad && err && !lv_obj_has_flag(err, LV_OBJ_FLAG_HIDDEN) &&
                  strstr(lv_label_get_text(err), "AT CHARACTER 9") && strstr(lv_label_get_text(err), "hots") &&
                  lv_textarea_get_cursor_pos(part("fsexpr")) == 8 && strcmp(a->vexpr, "tcp and port 443") == 0 &&
                  psk_fsheet_shown(a));
    }
    shot("evidence-filter-bad");
    /* SHOW at the sheet's foot, the reason at its head (Unit A, 2026-12-16) */
    (void)in_view(find_last_in(app_body, "SHOW"));
    pump(60);
    {
        int32_t foot = lv_obj_get_scroll_y(a->fsheet);

        tap_last("SHOW");
        {
            int64_t end = mono_ms() + 2000;

            while (mono_ms() < end && a->vx_wait) {
                pump(20);
            }
        }
        pump(60);
        CHECK("SHOW with a bad expression: the sheet stays, and the field and why are on screen",
              (foot > 0 || !a->wide) && psk_fsheet_shown(a) && a->vx_bad && lv_obj_get_scroll_y(a->fsheet) == 0);
    }
    {
        /* Esc as a keyboard gives it: to the field, which has the keys */
        uint32_t esc = LV_KEY_ESC;

        tap_obj(part("fsexpr"));
        lv_textarea_set_text(part("fsexpr"), "udp");
        lv_obj_send_event(part("fsexpr"), LV_EVENT_KEY, &esc);
        CHECK("Esc in the field: no character of it", strcmp(lv_textarea_get_text(part("fsexpr")), "udp") == 0);
        pump(100);
        CHECK("and the sheet closes, the view as it was",
              !psk_fsheet_shown(a) && strcmp(a->vexpr, "tcp and port 443") == 0);
        psk_do(a, PSK_ACT_FILTER);
        pump(100);
    }
    CHECK("the bad one: nothing cut or wrapped, Small to Large", x_sizes("filter-bad", a->fsheet, true) == 0);
    tap_obj(part("fseclear"));
    {
        int64_t end = mono_ms() + 2000;

        while (mono_ms() < end && a->vx_wait) {
            pump(20);
        }
    }
    CHECK("CLEAR: no expression, PACKETS' words as they were",
          a->vexpr[0] == '\0' && !a->vx_bad && strcmp(lv_label_get_text(a->pk_sum1), "ALL PROTOCOLS") == 0);
    lv_textarea_set_text(part("fsexpr"), "udp");
    tap_last("SHOW");
    {
        int64_t end = mono_ms() + 2000;

        while (mono_ms() < end && psk_fsheet_shown(a)) {
            pump(20);
        }
    }
    CHECK("SHOW with a new expression: the sheet goes once the helper takes it", !psk_fsheet_shown(a) &&
                                                                                    strcmp(a->vexpr, "udp") == 0);

    /* PACKETS: the packets shown, PINNED when pins exist */
    if (m->have_pkt) {
        psk_toggle_pin(a);
        pump(300);
    }
    psk_select_tab(a, PSK_TAB_PACKETS);
    pump(100);
    CHECK("PACKETS of a stopped capture: EXPORT… is the bar's first button", containing_in(part("bar0"), "EXPORT\xe2\x80\xa6") &&
                                                                               target_ok(part("bar0"), button_h(), "EXPORT…"));
    tap_obj(part("bar0"));
    CHECK("PACKETS' EXPORT…: the packets shown, the list's own view; PINNED beside it; the whole capture",
          x_scope_is(PSK_XO_PACKETS, PPC_XS_SHOWN) && x_is("xsdetail", "udp") && a->xs.spec.id == a->view_id &&
              a->xs.spec.expr[0] == '\0' && a->xs.x.nscopes == (m->pins ? 3u : 2u) &&
              (!m->pins || strcmp(a->xs.x.scopes[1].chip, "PINNED") == 0));
    ok = x_counted();
    CHECK("SHOWN: the helper counts the packets the list shows", ok && m->xc.packets > 0 &&
                                                                        m->rows_filter_id == a->view_id && m->xc.packets == m->rows_match &&
                                                                        m->xc.packets < m->c.last_seq - m->c.first_seq + 1u &&
                                                                        x_says_figure("xshold0", m->xc.packets, " PACKETS IN SCOPE"));
    shot("evidence-export-shown");
    CHECK("SHOWN: nothing cut or wrapped, Small to Large", x_sizes("export-shown", a->xs.sheet, true) == 0);
    tap_obj(part("xsscope1"));
    CHECK("the switch: another scope, counted anew", a->xs.x.pick == 1 && a->xs.spec.scope == a->xs.x.scopes[1].spec.scope);
    psk_xsheet_show(a, false);
    {
        /* Chips no expression says (a protocol, a MAC), and a diagnosis:
         * the export is the list all the same (the owner's decision on DS
         * §59.16, question 5). */
        static const struct {
            uint8_t classes;
            const char *host;
            unsigned diag;
        } chip[3] = { { 1u << PPC_CLASS_TCP, "", 0 },
                      { PPC_CLASSES_ALL, "02:00:5e:10:00:02", 0 },
                      { PPC_CLASSES_ALL, "", PPC_DIAG_DNS_ANSWER } };
        uint64_t held = (uint64_t)m->c.last_seq - m->c.first_seq + 1u;
        int same = 0;
        int nc;

        for (nc = 0; nc < 3; nc++) {
            int64_t end = mono_ms() + 2000;

            psk_set_view_diag(a, chip[nc].classes, chip[nc].host, 0, false, 0, chip[nc].diag);
            while (mono_ms() < end && m->rows_filter_id != a->view_id) {
                pump(20);
            }
            tap_obj(part("bar0"));
            ok = x_counted() && x_scope_is(PSK_XO_PACKETS, PPC_XS_SHOWN) && m->rows_filter_id == a->view_id &&
                 m->xc.packets == m->rows_match && m->xc.packets > 0 && m->xc.packets < held &&
                 lv_obj_has_flag(part("xswarn"), LV_OBJ_FLAG_HIDDEN);
            printf("     chips %d: listed %llu, in the export %u of %llu\n", nc, (unsigned long long)m->rows_match,
                   (unsigned)m->xc.packets, (unsigned long long)held);
            same += ok;
            if (nc == 1) {
                shot("evidence-export-chips");
                /* the list changes behind the sheet: refused, said, never another list */
                a->view_id++;
                psk_session_view_diag(a->session, a->view_id, a->sort, PPC_CLASSES_ALL, "", 0, false, 0, 0);
                a->xs.counted = false;
                psk_export_format(a, PPC_XF_PCAP);
                end = mono_ms() + 2000;
                while (mono_ms() < end && !(m->have_xcount && m->xc_fail[0])) {
                    pump(20);
                }
                CHECK("the list changed behind the sheet: not counted, said in words, EXPORT not offered",
                      strcmp(m->xc_fail, "view") == 0 && x_says("xshold0", "HAS CHANGED SINCE") &&
                          lv_obj_has_state(part("xsgo"), LV_STATE_DISABLED));
                shot("evidence-export-view-changed");
            }
            psk_xsheet_show(a, false);
        }
        CHECK("SHOWN with a protocol, a MAC, a diagnosis: exactly the packets listed", same == 3);
        psk_set_view_diag(a, PPC_CLASSES_ALL, "", 0, false, 0, 0);
        pump(200);
    }

    /* a flow's sheet */
    {
        struct ppc_evt_flow_row r;

        if (m->have_flows && m->flows.nrows) {
            r = m->flows.row[0];
        } else {
            fake_row(0, &r);
        }
        psk_flow_open(a, r.id, &r);
        pump(200);
        CHECK("a flow's sheet: EXPORT… among its evidence", part_shown("flowexport") &&
                                                            target_ok(in_view(part("flowexport")), 64, "EXPORT… a flow"));
        tap_obj(part("flowexport"));
        snprintf(b, sizeof(b), "FLOW %u", (unsigned)r.id);
        CHECK("a flow's EXPORT…: FLOW, its id and its ends", x_scope_is(PSK_XO_FLOW, PPC_XS_FLOW) &&
                                                               a->xs.spec.id == r.id && x_is("xshead", b) &&
                                                               x_says("xsdetail", "\xe2\x87\x84"));
        ok = x_counted();
        CHECK("FLOW: the helper counts its packets, or says it does not hold the flow",
              ok ? m->xc.packets > 0 && x_says_figure("xshold0", m->xc.packets, m->xc.packets == 1 ? " PACKET IN SCOPE" : " PACKETS IN SCOPE")
                 : strcmp(m->xc_fail, "badscope") == 0 && x_starts("xshold0", "! NOT COUNTED"));
        shot("evidence-export-flow");
        CHECK("FLOW: nothing cut or wrapped, Small to Large", x_sizes("export-flow", a->xs.sheet, true) == 0);
        tap_obj(part("xsfmt2"));
        CHECK("a flow's CSV: said to be the whole capture's", x_says("xsnote", "NOT ONLY FLOW") &&
                                                                psk_xo_tables(&a->xs.x) == 3u);
        psk_xsheet_show(a, false);
        psk_flow_close(a);
    }

    /* a device's sheet, a finding's, PORT's TO CHECK */
    snprintf(a->ds_mac, sizeof(a->ds_mac), "%s", m->have_net_lists && m->net.nhosts ? m->net.host[0].mac : "02:00:5e:10:00:07");
    psk_dsheet_show(a, PSK_DIAG_DEVICE);
    pump(200);
    for (k = PSK_DIAG_LINES - 1; k >= 0 && (unsigned)k >= a->ds_n; k--) {
    }
    CHECK("a device's sheet: EXPORT… its last line", k >= 0 && a->ds_lines[k].go == PSK_GO_EXPORT &&
                                                     target_ok(in_view(a->ds_row[k]), 64, "a device's EXPORT…"));
    tap_obj(k >= 0 ? a->ds_row[k] : NULL);
    CHECK("a device's EXPORT…: DEVICE, by its address or MAC", x_scope_is(PSK_XO_DEVICE, PPC_XS_DEVICE) &&
                                                                 a->xs.spec.arg[0] && x_starts("xshead", "DEVICE "));
    ok = x_counted();
    CHECK("DEVICE: the helper counts its packets, sent or received",
          ok && (m->xc.packets > 0 ? x_says_figure("xshold0", m->xc.packets,
                                                   m->xc.packets == 1 ? " PACKET IN SCOPE" : " PACKETS IN SCOPE")
                                   : x_starts("xshold0", "! NO PACKET OF THIS SCOPE IS HELD")));
    shot("evidence-export-device");
    CHECK("DEVICE: nothing cut or wrapped, Small to Large", x_sizes("export-device", a->xs.sheet, true) == 0);
    psk_xsheet_show(a, false);
    psk_dsheet_hide(a);
    memset(&a->ds_event, 0, sizeof(a->ds_event));
    a->ds_event.kind = PPC_NK_DHCP_NAK;
    a->ds_event.sev = 1;
    a->ds_event.count = 1;
    a->ds_event.seq = m->c.first_seq + 3u;
    snprintf(a->ds_event.ip, sizeof(a->ds_event.ip), "192.0.2.1");
    psk_dsheet_show(a, PSK_DIAG_FINDING);
    pump(100);
    tap_obj(a->ds_n ? a->ds_row[a->ds_n - 1] : NULL);
    snprintf(b, sizeof(b), "net:%u:%u", (unsigned)PPC_NK_DHCP_NAK, (unsigned)a->ds_event.seq);
    CHECK("a finding's EXPORT…: FINDING, by its spec", x_scope_is(PSK_XO_FINDING, PPC_XS_FINDING) &&
                                                         strcmp(a->xs.spec.arg, b) == 0);
    psk_xsheet_show(a, false);
    psk_dsheet_hide(a);
    memset(&a->ds_port, 0, sizeof(a->ds_port));
    a->ds_port.what = PSK_PSH_EVENT;
    a->ds_port.ev.kind = 1;
    a->ds_port.ev.seq = m->c.first_seq + 5u;
    psk_dsheet_show(a, PSK_DIAG_PORT);
    pump(100);
    tap_obj(a->ds_n ? a->ds_row[a->ds_n - 1] : NULL);
    snprintf(b, sizeof(b), "port:1:%u", (unsigned)a->ds_port.ev.seq);
    CHECK("a TO CHECK item's EXPORT…: FINDING, by its spec", x_scope_is(PSK_XO_FINDING, PPC_XS_FINDING) &&
                                                               strcmp(a->xs.spec.arg, b) == 0 &&
                                                               (psk_xo_tables(&a->xs.x) & (1u << PPC_XT_PORT)) != 0);
    psk_xsheet_show(a, false);
    psk_dsheet_hide(a);

    /* PORT: a report, or PORT's table */
    psk_select_tab(a, PSK_TAB_PORT);
    pump(300);
    CHECK("PORT: EXPORT… last on the page", part_shown("portexport") && target_ok(in_view(part("portexport")), 64, "PORT's EXPORT…"));
    tap_obj(part("portexport"));
    CHECK("PORT's EXPORT…: a REPORT of the whole capture, PORT's table for a CSV",
          x_scope_is(PSK_XO_PORT, PPC_XS_ALL) && a->xs.x.format == PPC_XF_REPORT && a->xs.x.table == PPC_XT_PORT &&
              a->xs.spec.format == PPC_XF_REPORT);
    psk_xsheet_show(a, false);

    /* a mark's page: the two minutes around it */
    psk_select_tab(a, PSK_TAB_LIVE);
    psk_ev_go(a, 0);
    ok = wait_evidence(0, 2500);
    CHECK("a mark's page: EXPORT THESE 2 MINUTES…", ok && part_shown("evexport") &&
                                                     target_ok(in_view(part("evexport")), 64, "a mark's EXPORT…"));
    tap_obj(part("evexport"));
    CHECK("a mark's EXPORT…: TIME, a minute either side", x_scope_is(PSK_XO_MARK, PPC_XS_TIME) &&
                                                            a->xs.spec.to_ms == m->ev.head.at_ms + 60000u &&
                                                            x_starts("xshead", "2 MINUTES AROUND MARK"));
    psk_xsheet_show(a, false);
    psk_evp_show(a, false);

    /* SAVE in a format */
    psk_select_tab(a, PSK_TAB_LIVE);
    pump(100);
    tap("SAVE");
    CHECK("SAVE: PCAPNG first, PCAP beside it, and what each keeps",
          a->sheet_kind == PSK_SHEET_SAVE && part_shown("savefmts") && a->save_format == PPC_XF_PCAPNG &&
              containing_in(app_body, "written as one PCAPNG file") && x_says("savefmtsub", "PACKET COMMENTS") &&
              target_ok(part("savefmt0"), 64, "PCAPNG") && target_ok(part("savefmt1"), 64, "PCAP"));
    shot("evidence-save");
    tap_obj(part("savefmt1"));
    CHECK("PCAP chosen: the sheet says so", a->save_format == PPC_XF_PCAP && containing_in(app_body, "written as one PCAP file") &&
                                                x_says("savefmtsub", "CLASSIC"));
    shot("evidence-save-pcap");
    CHECK("the SAVE sheet: nothing cut or wrapped, Small to Large", x_sizes("save", a->sheet, true) == 0);
    tap_last("SAVE");
    wait_for("SAVED \xc2\xb7 ", 5000);
    pump(300);
    CHECK("SAVE pcap: a classic capture written", m->save == PSK_SAVE_DONE &&
                                                     strcmp(m->save_name + strlen(m->save_name) - 5, ".pcap") == 0);
    tap_obj(part("sumfiles"));
    CHECK("the summary's CAPTURES lists it", psk_cap_shown(a) && saved_index(m->save_name) >= 0);
    app_packetshark.back(app_priv);
    (void)portrait;
    app_stop();
    CHECK("EVIDENCE OUT: closing leaves no helper", no_child());
    x_clear();
}

/* ---- RECORDER (protocol 14; docs/apps/packetshark/RECORDER.md §6, DS §59.17) --------------------- *
 *
 * All of it through the helper that records (tools/capture/pos_capture.c):
 * the shipped one on the wall's clock, and its test build on the synthetic
 * source's own, so a night of eight hours is one of seconds.
 *
 * Setup: OFF until chosen; its sheet, every choice a finger's, nothing cut at
 * any text size, no budget the card has no room for; on, the row, Stop after,
 * PRIVACY and START say so (rule 58); FULL and AIR against it; a START that
 * is refused; a companion's request never records. One that runs: RECORDING
 * in the chip and the header on every tab, the panel, NOW on its timeline, a
 * finger, steps, an event's packet in memory, MARK, HOLD, Back's question.
 * A night: hours passing on the timeline, its oldest files gone and a mark's
 * kept, a hold, minutes the card took nothing of; a stretch opened, a packet
 * inspected, the stretch and the recording's two tables exported; Back to
 * the same place; the same night again from CAPTURES, an event's own packet.
 * What else becomes of one: files removed by somebody, a journal that is
 * none, DELETE, both processes killed, its storage full, a card that fails,
 * the helper gone, left by Back and by Home. More packets than memory holds.
 * Alone with PACKETSHARK_ONLY=recorder (PACKETSHARK_SHAPE as for n1). */

static void r_paint(void)
{
    struct psk_app *a = app();

    psk_recsheet_paint(a);
    psk_recpanel_paint(a);
    psk_tlp_paint(a);
    psk_cap_paint(a);
    psk_ssheet_paint(a);
    psk_xsheet_paint(a);
    if (a->sheet_kind != PSK_SHEET_NONE) {
        psk_sheet_show(a, a->sheet_kind);
    }
}

/* Nothing cut, overlapping, dotted or wrapping where it must not on obj -
 * what RECORDER adds to page, LIVE's other lines being their own parts' -
 * at every text size; a shot at Large. Ends at Small. */
static int r_sizes(const char *what, lv_obj_t *obj, lv_obj_t *page, bool sheet)
{
    struct psk_app *a = app();
    int bad = 0;
    int k;

    for (k = 0; k < POS_TEXT_SIZE_COUNT; k++) {
        char where[96];
        int n = 0;

        pos_theme_select_text_size((enum pos_text_size)k);
        pump(150);
        r_paint();
        pump(80);
        r_paint();
        lv_obj_scroll_to_y(page, 0, LV_ANIM_OFF);
        pump(40);
        snprintf(where, sizeof(where), "RECORDER %s, %s", what, pos_text_size_name((enum pos_text_size)k));
        lv_obj_update_layout(app_body);
        if (sheet) {
            pocketui_audit(obj, audit_issue, &n, NULL);
        } else {
            n = audit_page();
        }
        n += dots_wrapped(obj) + dotted(obj) + cut_labels(obj, a->frame, where);
        if (obj == a->ru.panel && summary_on()) {
            n += dots_wrapped(a->summary) + dotted(a->summary) + dots_wrapped(a->banner) + dots_wrapped(a->status_row);
        }
        if (n) {
            printf("     %s: %d issue(s)\n", where, n);
        }
        bad += n;
        if (k == POS_TEXT_SIZE_LARGE) {
            char s[64];

            snprintf(s, sizeof(s), "recorder-%s-large", what);
            shot(s);
        }
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(150);
    r_paint();
    pump(60);
    lv_obj_scroll_to_y(page, 0, LV_ANIM_OFF);
    pump(40);
    return bad;
}

static int r_objects(lv_obj_t *obj)
{
    int n = 1;
    uint32_t i;

    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n += r_objects(lv_obj_get_child(obj, (int32_t)i));
    }
    return n;
}

static bool x_says_label(lv_obj_t *lb, const char *needle)
{
    char got[1200];
    char want[300];

    x_norm(lv_label_get_text(lb), got, sizeof(got));
    x_norm(needle, want, sizeof(want));
    return strstr(got, want) != NULL;
}

/* What the confirmation says, its line breaks aside. */
static bool r_asks(const char *needle)
{
    char got[1200];
    char want[300];

    x_norm(lv_label_get_text(app()->sheet_text), got, sizeof(got));
    x_norm(needle, want, sizeof(want));
    if (!strstr(got, want)) {
        printf("     the question says '%s', not '%s'\n", got, want);
        return false;
    }
    return true;
}

static bool r_wait_hist(int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end && !(app()->model->have_hist && app()->model->have_hevts && app()->model->have_hflows && !app()->tl.hist_due &&
                                !app()->tl.detail_due && !app()->tl.hist_asked && !app()->tl.detail_asked)) {
        pump(20);
    }
    pump(60);
    return app()->model->have_hist && app()->model->have_hevts && app()->model->have_hflows;
}

static bool r_wait_rec(unsigned phase, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end && !(app()->model->have_rec && app()->model->rc.phase == phase)) {
        pump(20);
    }
    pump(60);
    return app()->model->have_rec && app()->model->rc.phase == phase;
}

static bool r_wait_window(int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end && !(app()->model->have_rwin && app()->cur != PSK_TAB_LIVE)) {
        pump(20);
    }
    pump(200);
    return app()->model->have_rwin && app()->cur != PSK_TAB_LIVE;
}

/* A finger down on the chart at a moment, moved to another, lifted. */
static void r_drag(uint32_t from_ms, uint32_t to_ms, bool lift)
{
    struct psk_app *a = app();
    const struct ppc_evt_hist_head *h = &a->model->hist.head;
    lv_area_t c;
    int i;

    in_view(a->tl.chart);
    lv_obj_get_coords(a->tl.chart, &c);
    for (i = 0; i <= 4; i++) {
        uint32_t at = (uint32_t)((int64_t)from_ms + ((int64_t)to_ms - (int64_t)from_ms) * i / 4);

        finger_point.x = c.x1 + (int32_t)((uint64_t)(at - h->from_ms) * (uint64_t)lv_area_get_width(&c) / (h->to_ms - h->from_ms)) + 1;
        finger_point.y = c.y1 + lv_area_get_height(&c) / 2;
        finger_state = LV_INDEV_STATE_PRESSED;
        pump(40);
    }
    if (lift) {
        finger_state = LV_INDEV_STATE_RELEASED;
        pump(60);
    }
}

static bool r_chose(uint32_t ms)
{
    const struct psk_tlui *t = &app()->tl;

    if (!(t->from_ms <= ms && t->to_ms > ms)) {
        printf("     chose %u to %u, not %u\n", (unsigned)t->from_ms, (unsigned)t->to_ms, (unsigned)ms);
        return false;
    }
    return true;
}

/* Every shown, tappable part of the timeline a finger's. */
static int r_tl_targets(void)
{
    struct psk_app *a = app();
    struct psk_tlui *t = &a->tl;
    lv_obj_t *o[PSK_RZOOMS + PSK_TL_EVTS + 8];
    unsigned n = 0;
    unsigned i;
    int bad = 0;

    for (i = 0; i < PSK_RZOOMS; i++) {
        o[n++] = t->zoom[i];
    }
    for (i = 0; i < PSK_TL_EVTS; i++) {
        o[n++] = t->evt[i];
    }
    o[n++] = t->chart;
    o[n++] = t->prev;
    o[n++] = t->next;
    o[n++] = t->open;
    o[n++] = t->near;
    o[n++] = t->evt_prev;
    o[n++] = t->evt_next;
    for (i = 0; i < n; i++) {
        if (shown_in_frame(o[i])) {
            bad += !target_ok(in_view(o[i]), POCKETUI_TOUCH_MIN, "a target of the timeline");
        }
    }
    bad += !target_ok(in_view(t->close), PSK_TAB_H, "BACK");
    lv_obj_scroll_to_y(t->page, 0, LV_ANIM_OFF);
    pump(40);
    return bad;
}

/* Waits until the recording is at ms of its own time, or has ended. */
static bool r_until_(uint32_t ms, int wait)
{
    const struct psk_model *m = app()->model;
    int64_t end = mono_ms() + wait;

    while (mono_ms() < end && m->rc.elapsed_ms < ms && (!m->have_rec || m->rc.phase == PPC_RECP_ON)) {
        pump(10);
    }
    return m->have_rec && m->rc.elapsed_ms >= ms;
}

/* Every wait for the recording's clock is checked where it is made (audit
 * 2026-12-17, M18): a slow host that does not reach the moment fails here,
 * by name, and not later as an unrelated check. */
#define r_until(ms, wait)                                                                                              \
    do {                                                                                                               \
        uint32_t want_ = (uint32_t)(ms);                                                                               \
        bool got_ = r_until_(want_, (wait));                                                                           \
        if (!got_) {                                                                                                   \
            printf("     the recording's clock stood at %u ms, waited for %u\n", (unsigned)app()->model->rc.elapsed_ms, \
                   (unsigned)want_);                                                                                   \
        }                                                                                                              \
        CHECK("RECORDER: the recording's clock reached " #ms " within " #wait " ms (line " R_STR(__LINE__) ")", got_);  \
    } while (0)
#define R_STR_(x) #x
#define R_STR(x) R_STR_(x)

/* The helper the next captures are given, and its source: the shipped one on
 * the wall's clock, or, for a source with a clock of its own (":own"), the
 * test build of it, whose hours pass in seconds (tools/capture/pos_capture.c,
 * POS_CAPTURE_TEST_CLOCK). Nothing else of the two differs but the switches
 * a test sets below. */
static void r_source(const char *source, bool hooks)
{
    setenv("POCKETOS_CAPTURE_HELPER", getenv(hooks ? "PACKETSHARK_HOOKS" : "PACKETSHARK_HELPER"), 1);
    if (strstr(source, ":own")) {
        setenv("POS_CAPTURE_TEST_CLOCK", "source", 1);
    } else {
        unsetenv("POS_CAPTURE_TEST_CLOCK");
    }
    unsetenv("POS_CAPTURE_TEST_REC_BEHIND");
    unsetenv("POS_CAPTURE_TEST_REC_FAULT");
    unsetenv("POS_CAPTURE_TEST_REC_SEG");
    setenv("POCKETOS_CAPTURE_SOURCE", source, 1);
}

/* Setup's choice and START RECORDING, by the taps a person makes. dur and
 * budget: a chip's index, -1 as the sheet has it; stop: WHEN FULL: STOP. */
static bool r_record(int dur, int budget, bool stop)
{
    char name[16];

    tap_obj(part("recrow"));
    if (dur >= 0) {
        snprintf(name, sizeof(name), "recdur%d", dur);
        tap_obj(part(name));
    }
    if (budget >= 0) {
        snprintf(name, sizeof(name), "recbud%d", budget);
        tap_obj(part(name));
    }
    if (stop) {
        tap_obj(part("recfull0"));
    }
    tap_obj(part("recon"));
    lv_obj_scroll_to_y(app()->page[PSK_TAB_LIVE], 120, LV_ANIM_OFF); /* as a person left it, at the options */
    tap("START RECORDING");
    return r_wait_rec(PPC_RECP_ON, 4000) || app()->model->have_rec;
}

/* The writer of the recording that runs: the helper's only child. */
static pid_t r_writer(pid_t helper)
{
    char path[64];
    char buf[64] = "";
    FILE *f;

    snprintf(path, sizeof(path), "/proc/%d/task/%d/children", (int)helper, (int)helper);
    f = fopen(path, "r");
    if (f) {
        if (!fgets(buf, sizeof(buf), f)) {
            buf[0] = '\0';
        }
        fclose(f);
    }
    return (pid_t)atoi(buf);
}

/* A recording whose writer goes on without the app has closed its files. */
static bool r_closed(const char *name)
{
    int i;

    for (i = 0; i < 100; i++) {
        char path[800];
        DIR *d;
        struct dirent *e;
        int open = 0;
        int segs = 0;

        snprintf(path, sizeof(path), "%s/%s", captures_dir, name);
        d = opendir(path);
        while (d && (e = readdir(d)) != NULL) {
            open += strstr(e->d_name, ".part") != NULL;
            segs += strncmp(e->d_name, "seg-", 4) == 0;
        }
        if (d) {
            closedir(d);
        }
        if (segs > 0 && open == 0) {
            usleep(300 * 1000); /* and its journal's end after them */
            return true;
        }
        usleep(50 * 1000);
    }
    return false;
}

/* What of a recording is in its folder: files of packets. */
static int r_files(const char *name, int want, char *found, size_t n)
{
    char path[800];
    DIR *d;
    struct dirent **e = NULL;
    int count;
    int segs = 0;
    int i;

    snprintf(path, sizeof(path), "%s/%s", captures_dir, name);
    d = opendir(path);
    if (!d) {
        return -1;
    }
    closedir(d);
    count = scandir(path, &e, NULL, alphasort);
    for (i = 0; i < count; i++) {
        if (strncmp(e[i]->d_name, "seg-", 4) == 0) {
            if (segs++ == want && found) {
                snprintf(found, n, "%s", e[i]->d_name);
            }
        }
        free(e[i]);
    }
    free(e);
    return segs;
}

/* The dates its files would have, had its hours passed on the wall: the
 * source's own clock made them in seconds, and CAPTURES tells a recording's
 * length from them. A file is closed every ten minutes, the last at its end. */
static void r_dates(const char *name, int64_t length_s)
{
    int64_t start = psk_rec_name_start(name);
    char seg[300];
    char path[900];
    int files = r_files(name, 0, NULL, 0);
    int i;

    for (i = 0; i < files; i++) {
        struct timespec ts[2];

        r_files(name, i, seg, sizeof(seg));
        ts[0].tv_sec = start + length_s - 600 * (int64_t)(files - 1 - i);
        ts[0].tv_nsec = 0;
        ts[1] = ts[0];
        snprintf(path, sizeof(path), "%s/%s/%s", captures_dir, name, seg);
        utimensat(AT_FDCWD, path, ts, 0);
    }
}

static bool r_copy(const char *from, const char *to)
{
    char cmd[900];

    snprintf(cmd, sizeof(cmd), "cp -a '%s/%s' '%s/%s'", captures_dir, from, captures_dir, to);
    return system(cmd) == 0;
}

/* COMPARE (ADR-016 amendment 14, protocol 17): a stopped capture kept as a
 * place's reference, held against it, found in CAPTURES and deleted there.
 * The helper's test build, told to keep a short one. Alone with
 * PACKETSHARK_ONLY=ref. */
static bool ref_until(int state, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end && app()->model->ref.state != state) {
        pump(20);
    }
    pump(100);
    return app()->model->ref.state == state;
}

static void ref_journey(void)
{
    struct psk_app *a;
    char cmd[800];
    int i;
    int rows = 0;

    if (!getenv("PACKETSHARK_HOOKS")) {
        CHECK("COMPARE needs the helper's test build: make tests/pos-capture-testhooks, and PACKETSHARK_HOOKS", false);
        return;
    }
    setenv("POCKETOS_CAPTURE_HELPER", getenv("PACKETSHARK_HOOKS"), 1);
    setenv("POCKETOS_CAPTURE_SOURCE", "synth:1500:7", 1);
    app_start();
    a = app_priv;
    pump(200);
    tap("START CAPTURE");
    pump(3500);
    CHECK("compare: not offered while it captures", !psk_ref_offered_now(a) && !part_shown("sumcompare"));
    tap("STOP");
    pump(700);
    CHECK("compare: offered on a stopped capture, a finger's", part_shown("sumcompare") &&
                                                                   target_ok(in_view(part("sumcompare")), POCKETUI_TOUCH_MIN, "COMPARE"));
    tap_obj(in_view(part("sumcompare")));
    pump(150);
    CHECK("compare: no place yet: said, with what one keeps", psk_refsheet_shown(a) && a->rf.n == 0 && x_says("refnote", "No place has a reference yet") &&
                                                                  containing_in(app_body, "UP TO 128 DEVICES"));
    shot("ref-none");
    tap_obj(in_view(part("refkeep")));
    pump(60);
    CHECK("compare: no name, nothing kept", part_shown("refkept") && x_says("refkept", "A name is letters") && a->rf.nfile == 0);
    lv_textarea_set_text(part("reffield"), "front office");
    pump(60);
    CHECK("compare: typing takes the words away", !part_shown("refkept"));
    tap_obj(in_view(part("refkeep")));
    pump(500);
    CHECK("compare: under five minutes is not kept, and says so", x_says("refkept", "five minutes") && a->rf.nfile == 0);
    tap_obj(in_view(part("refclose")));
    pump(60);
    CHECK("compare: CLOSE leads back to the summary", !psk_refsheet_shown(a) && summary_on());
    app_stop();

    setenv("POS_CAPTURE_TEST_REF_SHORT", "1", 1);
    app_start();
    a = app_priv;
    pump(200);
    tap("START CAPTURE");
    pump(4500);
    tap("STOP");
    pump(700);
    tap_obj(in_view(part("sumcompare")));
    pump(100);
    lv_textarea_set_text(part("reffield"), "front office");
    tap_obj(in_view(part("refkeep")));
    pump(600);
    CHECK("compare: kept, and on the list", x_says("refkept", "ON THE LIST ABOVE") && a->rf.n == 1 && a->rf.line[0].go &&
                                                strcmp(label_of("reftext0"), "FRONT OFFICE") == 0 && !lv_textarea_get_text(part("reffield"))[0] &&
                                                target_ok(in_view(part("refrow0")), POCKETUI_TOUCH_MIN, "a place"));
    shot("ref-places");
    CHECK("compare: the places: nothing cut or wrapped, Small to Large", r_sizes("ref-places", a->rf.sheet, a->rf.sheet, true) == 0);
    lv_textarea_set_text(part("reffield"), "Front Office");
    tap_obj(in_view(part("refkeep")));
    pump(100);
    CHECK("compare: a place that has one is asked about", !a->rf.keeping && x_says("refkept", "has a reference already") &&
                                                              containing_in(a->rf.sheet, "REPLACE") != NULL);
    tap_obj(in_view(part("refkeep")));
    pump(500);
    CHECK("compare: and replaced by a second tap", x_says("refkept", "ON THE LIST ABOVE") && a->rf.n == 1);
    tap_obj(in_view(part("refrow0")));
    CHECK("compare: compared", ref_until(PSK_REF_DONE, 3000));
    for (i = 0; i < 6; i++) {
        char name[16];

        snprintf(name, sizeof(name), "reftag%d", i);
        rows += strcmp(label_of(name), "SAME") == 0 || strcmp(label_of(name), "CAN'T TELL") == 0;
    }
    CHECK("compare: six rows, and none differs from itself", a->rf.n == 6 && rows == 6 && strcmp(label_of("reftitle"), "FRONT OFFICE") == 0);
    shot("ref-same");
    /* every row at its longest, as the helper could send it */
    for (i = 0; i < PPC_RFR_COUNT; i++) {
        a->model->ref.row[i].verdict = i == 2 || i == 4 ? PPC_RFV_CANT_TELL : PPC_RFV_DIFFERS;
        a->model->ref.row[i].reason = i == 2 ? PPC_RFW_LOSS : i == 4 ? PPC_RFW_NO_MAC : i == 5 ? PPC_RFW_SHORT : PPC_RFW_NONE;
        a->model->ref.row[i].v[0] = a->model->ref.row[i].v[1] = 123;
        a->model->ref.row[i].n[0] = a->model->ref.row[i].n[1] = 123456;
    }
    a->model->ref.row[0].v[0] = 12000, a->model->ref.row[0].v[1] = 94000;
    a->model->ref.row[5].partly = 1;
    a->model->ref.nnamed = 0;
    for (i = 0; i < 12; i++) {
        struct ppc_ref_named *n = &a->model->ref.name[a->model->ref.nnamed++];

        memset(n, 0, sizeof(*n));
        n->row = i < 2 ? PPC_RFR_DHCP : PPC_RFR_DEVICES;
        n->now = i % 2 == 0;
        snprintf(n->ip, sizeof(n->ip), "192.168.100.%d", 100 + i);
        snprintf(n->mac, sizeof(n->mac), "00:00:5e:00:53:%02x", i);
    }
    psk_refsheet_paint(a);
    pump(60);
    lv_obj_scroll_to_y(a->rf.sheet, 0, LV_ANIM_OFF);
    shot("ref-differs");
    CHECK("compare: the longest result: nothing cut or wrapped, Small to Large", a->rf.n == PSK_REF_LINES &&
                                                                                    r_sizes("ref-differs", a->rf.sheet, a->rf.sheet, true) == 0);
    CHECK("compare: Back leads to the places, then to the summary",
          app_packetshark.back(app_priv) == 1 && psk_refsheet_shown(a) && !a->rf.place[0] && app_packetshark.back(app_priv) == 1 &&
              !psk_refsheet_shown(a) && summary_on());
    /* CAPTURES has it, and deletes it */
    psk_cap_show(a, true);
    pump(150);
    CHECK("compare: CAPTURES lists it", a->ftot.references == 1 && containing_in(app_body, "REFERENCE \xc2\xb7 FRONT OFFICE") != NULL);
    for (i = 0; i < a->nfiles && a->files[i].kind != PSK_FILE_REFERENCE; i++) {
    }
    psk_ssheet_show(a, &a->files[i < a->nfiles ? i : 0]);
    pump(100);
    CHECK("compare: with no OPEN, what it is for, and DELETE", x_is("sstitle", "Reference") && lv_obj_has_flag(lv_obj_get_parent(a->cap.s_open), LV_OBJ_FLAG_HIDDEN) &&
                                                                  containing_in(a->cap.sheet, "NO PACKETS") != NULL);
    shot("ref-file");
    tap_obj(in_view(a->cap.s_delete));
    pump(100);
    CHECK("compare: DELETE asks", a->sheet_kind == PSK_SHEET_DELETE && containing_in(app_body, "Delete this reference?") != NULL);
    pump(1700);
    psk_sheet_answer(a, true);
    pump(150);
    CHECK("compare: and it is gone", a->ftot.references == 0);
    unsetenv("POS_CAPTURE_TEST_REF_SHORT");
    app_stop();
    snprintf(cmd, sizeof(cmd), "rm -f '%s'/reference-*", captures_dir);
    if (system(cmd) != 0) {
        printf("note: could not clear the references\n");
    }
    setenv("POCKETOS_CAPTURE_HELPER", getenv("PACKETSHARK_HELPER"), 1);
}

static void r_clear(void)
{
    char cmd[800];

    x_clear();
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'/recording-*", captures_dir);
    if (system(cmd) != 0) {
        printf("note: could not clear the recordings\n");
    }
}

/* CAPTURES, and the sheet of one recording in it. */
static bool r_sheet_of(const char *name)
{
    int k;

    if (!psk_cap_shown(app())) {
        tap_obj(part("saves"));
        pump(100);
    }
    psk_saves_refresh(app());
    pump(50);
    k = saved_index(name);
    tap_obj(k >= 0 ? app()->cap.row[k] : NULL);
    return k >= 0 && psk_ssheet_shown(app());
}

static bool r_open(const char *name)
{
    if (!r_sheet_of(name)) {
        return false;
    }
    tap_obj(part("ssopen"));
    return r_wait_hist(8000);
}

/* An event's line of the timeline's page whose own packet can be opened. */
static int r_event(unsigned way)
{
    const struct psk_model *m = app()->model;
    unsigned i;

    for (i = 0; i < m->hevts.n && i < PSK_TL_EVTS; i++) {
        if (m->hevts.e[i].what == PPC_HW_EVENT && m->hevts.e[i].seq &&
            psk_rec_evt_way(m, &m->hevts.e[i], app()->tl.src == PSK_TL_SESSION, NULL) == way) {
            return (int)i;
        }
    }
    return -1;
}

/* The state of the chart's column at a moment. */
static unsigned r_state_at(uint32_t ms)
{
    const struct psk_hist *h = &app()->model->hist;
    uint32_t w = h->head.cols ? (h->head.to_ms - h->head.from_ms) / h->head.cols : 0;

    return w && ms >= h->head.from_ms && ms < h->head.to_ms ? h->col[(ms - h->head.from_ms) / w].state : PPC_HS_COUNT;
}

/* Packets of that moment that never reached the card. */
static uint32_t r_unwritten_at(uint32_t ms)
{
    const struct psk_hist *h = &app()->model->hist;
    uint32_t w = h->head.cols ? (h->head.to_ms - h->head.from_ms) / h->head.cols : 0;

    return w && ms >= h->head.from_ms && ms < h->head.to_ms ? h->col[(ms - h->head.from_ms) / w].unwritten : 0;
}

static void recorder_setup(void)
{
    struct psk_app *a = app();
    unsigned i;
    int bad;
    int ok;

    CHECK("RECORDER: OFF until it is chosen; START is START CAPTURE",
          part_shown("recrow") && x_is("recrowval", "OFF") && !a->rec.on && shown("START CAPTURE") &&
              target_ok(in_view(part("recrow")), POCKETUI_TOUCH_MIN, "Record to the card"));
    tap_obj(part("recrow"));
    CHECK("its sheet: 8 H, 1 GB, KEEP THE NEWEST, and nothing on yet",
          psk_recsheet_shown(a) && !a->rec.on && a->rec.dur == PSK_REC_DUR_FIRST && a->rec.budget == PSK_REC_BUDGET_FIRST &&
              a->rec.roll == PPC_REC_ROLL && shown("KEEP OFF") && shown("TURN ON"));
    CHECK("rule 58, before START: how long, how much, when full, what, where, and what ends it",
          x_says("recuntil", "ENDS AT") && x_says("recroom", "ALWAYS LEFT FREE") && x_says("recfullsub", "OLDEST PACKETS ARE REMOVED") &&
              x_says("recfullsub", "FOR UP TO HALF THE STORAGE") && x_says("recholds0", "NO PAYLOAD") &&
              x_says("recwhere0", "A FOLDER OF ITS OWN IN CAPTURES") && x_says("recruns", "UNLESS KEEP RUNNING WHEN I LEAVE IS ON") && x_is("reclasts0", "ALL 8 H FIT") &&
              x_is("reclasts1", "THE NEWEST 2 H 6 MIN") && x_says("reclastsnote", "AN ESTIMATE"));
    CHECK("what recordings already take: none yet", x_says("rectaken", "NO RECORDING ON THE CARD YET"));
    shot("recorder-setup-sheet");
    bad = 0;
    for (i = 0; i < PSK_REC_DURS; i++) {
        bad += !target_ok(in_view(a->ru.dur[i]), POCKETUI_TOUCH_MIN, "a duration");
    }
    for (i = 0; i < PSK_REC_BUDGETS; i++) {
        bad += shown_in_frame(a->ru.bud[i]) && !target_ok(in_view(a->ru.bud[i]), POCKETUI_TOUCH_MIN, "a budget");
    }
    bad += !target_ok(in_view(part("recfull0")), POCKETUI_TOUCH_MIN, "STOP") + !target_ok(in_view(part("recfull1")), POCKETUI_TOUCH_MIN, "KEEP");
    bad += !target_ok(in_view(part("recoff")), POCKETUI_TOUCH_MIN, "KEEP OFF") + !target_ok(in_view(part("recon")), POCKETUI_TOUCH_MIN, "TURN ON");
    CHECK("every choice a finger's", bad == 0);
    CHECK("the sheet: nothing cut or wrapped, Small to Large", r_sizes("setup-sheet", a->ru.sheet, a->ru.sheet, true) == 0);
    tap_obj(part("recdur1"));
    tap_obj(part("recbud2"));
    tap_obj(part("recfull0"));
    CHECK("4 H, 500 MB, STOP: what they mean follows",
          a->rec.dur == 1 && a->rec.budget == 2 && a->rec.roll == PPC_REC_STOP && x_is("reclasts1", "FULL AFTER 1 H 1 MIN") &&
              x_says("recfullsub", "NOTHING IS REMOVED"));
    shot("recorder-setup-stop");
    {
        /* a card with less than the smallest budget beside what is left
         * free: the helper's own floor is 88 MiB; nothing it would refuse
         * is offered */
        uint64_t was = a->ru.free_bytes;

        a->ru.free_bytes = 150000000u;
        psk_recsheet_paint(a);
        pump(40);
        bad = 0;
        for (i = 0; i < PSK_REC_BUDGETS; i++) {
            bad += shown_in_frame(a->ru.bud[i]) && part_shown("recbud0");
        }
        ok = x_says("recroom", "! NO ROOM FOR A RECORDING") && x_says("recroom", "150 MB FREE") && !shown_in_frame(part("reclasts0"));
        shot("recorder-setup-no-room");
        tap_obj(part("recon"));
        CHECK("no room for any: no budget is offered, why, and TURN ON leaves it off", ok && bad == 0 && !a->rec.on);
        a->ru.free_bytes = was;
        if (!psk_recsheet_shown(a)) {
            tap_obj(part("recrow"));
        }
        psk_recsheet_paint(a);
        pump(40);
    }
    app_packetshark.back(app_priv);
    pump(60);
    CHECK("Back leaves it off", !psk_recsheet_shown(a) && !a->rec.on && x_is("recrowval", "OFF"));
    tap_obj(part("recrow"));
    tap_obj(part("recdur2"));
    tap_obj(part("recbud3"));
    tap_obj(part("recfull1"));
    tap_obj(part("recon"));
    CHECK("TURN ON: the row, Stop after, PRIVACY and START say so",
          !psk_recsheet_shown(a) && a->rec.on && x_is("recrowval", "8 H \xc2\xb7 1 GB") && strcmp(lv_label_get_text(a->opt_val[1]), "8 H") == 0 &&
              strstr(lv_label_get_text(a->priv_text), "is recorded to the card") && shown("START RECORDING"));
    lv_obj_scroll_to_y(a->page[PSK_TAB_LIVE], 0, LV_ANIM_OFF);
    shot("recorder-setup-on");
    CHECK("setup with it on: nothing cut or wrapped, Small to Large", r_sizes("setup-on", a->setup, a->page[PSK_TAB_LIVE], false) == 0);
    tap_obj(a->opt_row[1]);
    CHECK("Stop after leads to its sheet: a recording has its own duration", psk_recsheet_shown(a) && shown("TURN OFF") && shown("DONE"));
    tap_obj(part("recon"));
    /* FULL and a recording: one sets the other, and says so */
    tap_obj(a->opt_row[0]);
    ok = a->sheet_kind == PSK_SHEET_FULL && r_asks("a recording keeps headers only");
    tap_last("HEADERS");
    CHECK("FULL says it turns the recording off; HEADERS leaves it on", ok && a->rec.on && a->keep == PPC_KEEP_HEADERS);
    tap_obj(a->opt_row[0]);
    tap_last("FULL");
    CHECK("FULL chosen: no recording", a->keep == PPC_KEEP_FULL && !a->rec.on && shown("START CAPTURE"));
    tap_obj(part("recrow"));
    CHECK("and the sheet says what turning it on does to FULL", x_says("recholds2", "! STORED BYTES IS FULL NOW"));
    tap_obj(part("recon"));
    CHECK("on: HEADERS again", a->rec.on && a->keep == PPC_KEEP_HEADERS);
    /* AIR */
    tap_obj(a->ifrow[1].row);
    pump(60);
    CHECK("AIR is not recorded: off, the row says NOT FOR AIR and takes no tap, the banner why",
          !a->rec.on && x_is("recrowval", "NOT FOR AIR") && !lv_obj_has_flag(part("recrow"), LV_OBJ_FLAG_CLICKABLE) &&
              shown("! RECORDING IS TURNED OFF"));
    tap_obj(a->ifrow[0].row);
    a->notice[0] = '\0';
    pump(60);
    /* a START the helper refuses: no captures folder it may use */
    {
        char was[sizeof(captures_dir)];

        snprintf(was, sizeof(was), "%s", getenv("POCKETOS_CAPTURES_DIR"));
        tap_obj(part("recrow"));
        tap_obj(part("recon"));
        setenv("POCKETOS_CAPTURES_DIR", "/tmp/packetshark-no-such", 1);
        tap("START RECORDING");
        wait_for("! NOT STARTED", 3000);
        setenv("POCKETOS_CAPTURES_DIR", was, 1);
        CHECK("a recording the helper will not start: why, and the choice still there to try again",
              shown("! NOT STARTED: THE CAPTURES FOLDER CANNOT BE USED") && a->rec.on && !psk_capture_present(a));
        pump(600);
    }
    /* a companion's request never records (rule 71) */
    ok = a->rec.on;
    {
        char msg[96];

        ok = ok && ask("{\"iface\":\"synth0\",\"limit_s\":300,\"client\":\"Pixel 9\",\"request\":\"ab12\"}", msg, sizeof(msg)) == 0;
        pump(PSK_REQUEST_SETTLE_MS + 200);
        tap_last("START");
        wait_for("CAPTURING", 3500);
        pump(1200);
        CHECK("a companion's request starts a capture and never a recording, whatever setup had chosen",
              ok && a->by_companion && !a->run_rec && !a->model->have_rec && strcmp(lv_label_get_text(a->chip), "CAPTURING") == 0);
    }
    psk_do(a, PSK_ACT_STOP);
    wait_state(PPC_STATE_STOPPED, 2000);
    psk_do(a, PSK_ACT_DISCARD);
    pump(60);
    tap_last("DISCARD");
    pump(800);
    CHECK("and the choice was for one START alone: OFF again", !a->rec.on && x_is("recrowval", "OFF"));
}

/* A night, eight hours of the source's own clock at 100 packets a second:
 * 250 MB keep its newest five or six hours. A mark in what goes, a hold, five
 * minutes the card took nothing of, and a mark near its end. Its name into
 * night; the timeline of it stands on the screen when this returns. */
static void recorder_night(char *night, size_t n)
{
    struct psk_app *a;
    struct psk_model *m;
    uint32_t mark1 = 0;
    uint32_t hold = 0;
    uint32_t held_to = 0;
    uint32_t from;
    int ok;
    int k;
    unsigned i;

    r_source("synth:100:4:own", true);
    setenv("POS_CAPTURE_TEST_REC_BEHIND", "20400000,20700000", 1); /* 5:40 to 5:45 */
    app_start();
    a = app();
    m = a->model;
    ok = r_record(-1, 1, false); /* 250 MB, KEEP THE NEWEST */
    CHECK("a recording begun from a scrolled setup: LIVE from its top, the RECORDING panel first",
          lv_obj_get_scroll_y(a->page[PSK_TAB_LIVE]) == 0);
    tap_obj(part("recgo"));
    r_wait_hist(2000);
    r_until(2400000, 4000);
    tap_obj(part("mark"));
    CHECK("NIGHT: 8 H, 250 MB, KEEP THE NEWEST, started, its timeline open and a mark set on it",
          ok && m->rc.limit_s == 28800 && m->rc.budget == 238ull * 1024 * 1024 && m->rc.roll == PPC_REC_ROLL && psk_tlp_shown(a));
    r_until(5400000, 6000);
    mark1 = m->nmarks ? m->last_mark.at_ms : 0;
    /* The test's clock runs hours in a second: not ten of the wall's for the
     * next answer. On a slow runner one answer did not draw NOW and the mark
     * within 1.5 s (CI, 2026-12-21, landscape): the timeline is asked again
     * and looked at until it shows them, at most 4 s. */
    {
        int64_t until = mono_ms() + 4000;
        int64_t ask_at = 0;

        do {
            if (mono_ms() >= ask_at) {
                a->tl.hist_due = true;
                ask_at = mono_ms() + 1500;
            }
            r_wait_hist(500);
            ok = psk_tlp_shown(a) && psk_model_recording(m) && x_says("tlhead", "STILL RECORDING") && part_shown("tlleg4") &&
                 part_shown("tlleg6") && x_says("tlopennote", "THE RECORDING RUNS") &&
                 lv_obj_has_state(part("tlopen"), LV_STATE_DISABLED);
        } while (!ok && mono_ms() < until);
    }
    shot("recorder-timeline-running");
    if (!ok) {
        printf("     timeline %d, recording %d, STILL RECORDING %d, NOW %d, mark %d, RUNS %d, open disabled %d; at %u ms\n",
               (int)psk_tlp_shown(a), (int)psk_model_recording(m), (int)x_says("tlhead", "STILL RECORDING"),
               (int)part_shown("tlleg4"), (int)part_shown("tlleg6"), (int)x_says("tlopennote", "THE RECORDING RUNS"),
               (int)lv_obj_has_state(part("tlopen"), LV_STATE_DISABLED), (unsigned)m->rc.elapsed_ms);
    }
    CHECK("hours of it while it runs: NOW, the mark, and that its packets open once it has ended", ok);
    r_until(10800000, 8000);
    psk_do(a, PSK_ACT_HOLD);
    wait_state(PPC_STATE_HOLD, 2000);
    hold = m->rc.elapsed_ms;
    r_until(hold + 1200000, 4000);
    psk_do(a, PSK_ACT_RESUME);
    wait_state(PPC_STATE_CAPTURING, 2000);
    held_to = m->rc.elapsed_ms;
    r_until(25200000, 12000);
    tap_obj(part("mark"));
    ok = r_wait_rec(PPC_RECP_DONE, 20000);
    snprintf(night, n, "%s", m->rc.name);
    printf("     the night %s: ended %s after %u ms; %llu packets kept, %llu not written; files kept %u, removed %u, for marks %u; "
           "marks at %u and %u, held from %u to %u\n",
           night, ppc_rec_end_name(m->rc.why), (unsigned)m->rc.elapsed_ms, (unsigned long long)m->rc.packets_kept,
           (unsigned long long)m->rc.packets_unwritten, (unsigned)m->rc.segs, (unsigned)m->rc.segs_gone, (unsigned)m->rc.segs_protected,
           (unsigned)mark1, m->nmarks > 1 ? (unsigned)m->last_mark.at_ms : 0u, (unsigned)hold, (unsigned)held_to);
    CHECK("its eight hours ended it, not a person: the oldest files went, a mark's stayed",
          ok && m->rc.why == PPC_REC_END_LIMIT && m->rc.elapsed_ms >= 28800000u && m->rc.segs_gone > 0 && m->rc.segs_protected > 0 &&
              m->rc.packets_unwritten > 20000 && m->reason == PPC_REASON_LIMIT);
    pump(300);
    app_packetshark.back(app_priv);
    pump(200);
    CHECK("LIVE: ended after its 8 h; kept since when, and for marks; what was not written; where it is",
          !psk_tlp_shown(a) && x_is("recline0", "ENDED AFTER ITS 8 H") && x_says("recline1", "PACKETS KEPT SINCE") &&
              x_says("recline1", "SUMMARY ONLY BEFORE THAT, BUT FOR MARKS") && x_says("recline2", "NOT WRITTEN: THE CARD WAS BEHIND") &&
              x_says("recline3", night) && x_is("rechero", "8:00:00") && x_is("recherocap", "RECORDED") &&
              containing_in(part("bar0"), "TIMELINE") && containing_in(part("bar2"), "CLOSE") && !containing_in(app_body, "DISCARD") &&
              summary_on() && summary_says(PSK_SUM_RECORD, "RECORDED TO THE CARD"));
    lv_obj_scroll_to_y(a->page[PSK_TAB_LIVE], 0, LV_ANIM_OFF);
    shot("recorder-ended");
    CHECK("LIVE after it: nothing cut or wrapped, Small to Large", r_sizes("ended", a->ru.panel, a->page[PSK_TAB_LIVE], false) == 0);

    /* its timeline */
    tap_obj(part("bar0"));
    ok = r_wait_hist(3000);
    CHECK("TIMELINE from the bar: the whole night", ok && psk_tlp_shown(a) && m->hist.head.to_ms >= 28800000u && m->hist.head.cols <= PPC_HIST_COLS);
    r_drag(26000000, 26000000, true);
    r_wait_hist(2000);
    lv_obj_scroll_to_y(a->tl.page, 0, LV_ANIM_OFF);
    shot("recorder-timeline");
    CHECK("kept, summary only, not recorded, a mark and a loss are in view, each by word",
          part_shown("tlleg0") && part_shown("tlleg2") && part_shown("tlleg3") && part_shown("tlleg6") && part_shown("tlleg9") && !part_shown("tlleg4"));
    CHECK("what came early is summary only, but around the mark; the hold is not recorded; the end is kept",
          mark1 > 0 && mark1 < m->rc.kept_from_ms && r_state_at(mark1) >= PPC_HS_PARTLY && r_state_at(mark1 + 2400000) == PPC_HS_SUMMARY &&
              r_state_at(hold + (held_to - hold) / 2u) == PPC_HS_NOT_RECORDED && r_state_at(28000000) == PPC_HS_KEPT &&
              r_state_at(20550000) < PPC_HS_KEPT);
    CHECK("every part of it a finger's", r_tl_targets() == 0);
    CHECK("the timeline: nothing cut or wrapped, Small to Large", r_sizes("timeline", a->tl.page, a->tl.page, false) == 0);
    in_view(part("tlopen"));
    shot("recorder-timeline-then");
    in_view(a->tl.flow_panel);
    shot("recorder-timeline-flows");
    CHECK("the events of it: a page of them, their packets kept said by word, paged",
          m->hevts.total > PSK_TL_EVTS && x_says("tlevthead", "1 TO 8 OF") && part_shown("tlpager") && containing_in(a->tl.evt[0], "\xc2\xb7 KEPT"));
    tap_obj(part("tlevtnext"));
    r_wait_hist(2000);
    CHECK("the next page", x_says("tlevthead", "9 TO") && a->tl.evt_first == PSK_TL_EVTS);
    CHECK("the busiest flows, said to be the eight busiest of each minute",
          m->hflows.n >= 6 && part_shown("tlflow5") && x_says("tlflownote", "THE EIGHT BUSIEST OF EACH MINUTE") && a->tl.flow[0]);
    /* what was not kept, what was not recorded, what was not written */
    r_drag(mark1 + 2400000, mark1 + 2400000, true);
    r_wait_hist(2000);
    CHECK("summary only: by word, its figures there, and nothing to open",
          x_is("tlstate", "SUMMARY ONLY") && x_says("tlthen0", "PACKETS") && x_says("tlopennote", "SUMMARY ONLY") &&
              lv_obj_has_state(part("tlopen"), LV_STATE_DISABLED));
    lv_obj_scroll_to_y(a->tl.page, 0, LV_ANIM_OFF);
    shot("recorder-timeline-summary-only");
    r_drag(hold + (held_to - hold) / 2u, hold + (held_to - hold) / 2u, true);
    r_wait_hist(2000);
    CHECK("the hold: not recorded, by word", x_is("tlstate", "NOT RECORDED") && x_says("tlopennote", "NO PACKET OF THIS STRETCH"));
    r_drag(20550000, 20550000, true);
    r_wait_hist(2000);
    CHECK("what the card took nothing of: packets not written, said where it was",
          x_says("tlthen1", "NOT WRITTEN: THE CARD WAS BEHIND"));
    /* in to a moment, and back out */
    r_drag(26000000, 26000000, true);
    r_wait_hist(2000);
    from = a->tl.from_ms;
    tap_obj(part("tlzoom1"));
    r_wait_hist(2500);
    ok = a->tl.v.zoom == PSK_RZ_HOURS && a->tl.at_ms >= from && a->tl.at_ms < from + 240000u && r_chose(a->tl.at_ms) &&
         m->hist.head.to_ms - m->hist.head.from_ms == 7200000;
    tap_obj(part("tlzoom2"));
    r_wait_hist(2500);
    CHECK("2 H, then 20 MIN, to what happened in the stretch chosen",
          ok && a->tl.v.zoom == PSK_RZ_MINUTES && m->hist.head.cols == 120 && a->tl.to_ms - a->tl.from_ms == 60000 && a->tl.at_ms >= from &&
              a->tl.at_ms < from + 240000u && r_chose(a->tl.at_ms));
    lv_obj_scroll_to_y(a->tl.page, 0, LV_ANIM_OFF);
    shot("recorder-timeline-minutes");
    /* the stretch, in place of the capture that is in memory */
    CHECK("kept: OPEN THESE PACKETS can be tapped", x_is("tlstate", "KEPT") && !lv_obj_has_state(part("tlopen"), LV_STATE_DISABLED));
    tap_obj(part("tlopen"));
    CHECK("over a capture in memory it asks first", a->sheet_kind == PSK_SHEET_STRETCH && shown("Open this stretch?") &&
                                                         r_asks("in place of the capture that is there"));
    tap_last("STAY");
    CHECK("STAY: nothing is let go", a->tl.src == PSK_TL_SESSION && psk_capture_present(a) && psk_tlp_shown(a));
    from = a->tl.from_ms;
    tap_obj(part("tlopen"));
    tap_last("OPEN");
    CHECK("OPEN: said to be opening, the timeline still there", psk_tlp_shown(a) && containing_in(part("tlopen"), "OPENING"));
    ok = r_wait_window(10000);
    printf("     the stretch from %u to %u ms: %u packets of %u files\n", (unsigned)m->rw.from_ms, (unsigned)m->rw.to_ms, (unsigned)m->rw.packets,
           (unsigned)m->rw.files);
    CHECK("the stretch as a capture: PACKETS, every packet of its minute", ok && a->cur == PSK_TAB_PACKETS && wait_rows(2000) && psk_reopened(a) &&
                                                                                m->rw.from_ms == from && m->rw.packets == 6000 &&
                                                                                m->rows_match == 6000);
    CHECK("the header and the state say which minutes of a recording",
          strncmp(g_hint, "RECORDED \xc2\xb7 ", 12) == 0 && strstr(g_hint, " TO ") && strcmp(lv_label_get_text(a->chip), "RECORDED") == 0 &&
              strstr(lv_label_get_text(a->status_text), " TO "));
    shot("recorder-window-packets");
    tap_obj(psk_app_part(app_priv, "row0"));
    ok = wait_packet(0, 2000);
    CHECK("one of them in the inspector", ok && psk_inspect_visible(a) && a->insp_seq > 0 && a->insp_seq <= 6000);
    if (!a->wide) {
        app_packetshark.back(app_priv);
        pump(100);
    }
    ok = 1;
    for (i = 0; i < 4; i++) {
        static const enum psk_tab tabs[] = { PSK_TAB_PORT, PSK_TAB_NETWORK, PSK_TAB_FLOWS, PSK_TAB_PACKETS };

        psk_tab_tapped(a, tabs[i]);
        pump(700);
        ok = ok && strncmp(g_hint, "RECORDED \xc2\xb7 ", 12) == 0;
    }
    CHECK("every tab of it: the stretch's own flows, devices and port", ok && m->flows.head.total > 0 && m->have_net);

    /* an export of the stretch, and the recording's own two tables */
    tap_obj(part("bar0"));
    ok = x_wait_count(3000);
    CHECK("EXPORT: the stretch's packets, by its recording's name",
          ok && x_scope_is(PSK_XO_PACKETS, PPC_XS_ALL) && m->xc.packets == 6000 && strcmp(m->ro.name, night) == 0);
    for (i = 0; i < 3; i++) {
        static const char *const what[] = { "the stretch as PCAPNG", "HISTORY, the whole night's", "EVENTS, the whole night's" };
        bool run_seen;
        bool run_words;
        char path[800];
        char first[160] = "";
        char label[120];
        FILE *f;

        if (i > 0) {
            psk_export_format(a, PPC_XF_CSV);
            pump(60);
            psk_export_table(a, i == 1 ? PPC_XT_HISTORY : PPC_XT_EVENTS);
            x_wait_count(3000);
        }
        if (i == 1) {
            CHECK("as a CSV table it offers the recording's own: HISTORY and EVENTS, the whole recording's, said, and how large",
                  shown("HISTORY") && shown("EVENTS") && containing_in(a->xs.sheet, "THE WHOLE RECORDING") && !m->xc_fail[0] && m->xc.bytes > 100000 &&
                      target_ok(in_view(a->xs.table[PPC_XT_HISTORY]), POCKETUI_TOUCH_MIN, "HISTORY") &&
                      target_ok(in_view(a->xs.table[PPC_XT_EVENTS]), POCKETUI_TOUCH_MIN, "EVENTS"));
            lv_obj_scroll_to_y(a->xs.sheet, 0, LV_ANIM_OFF);
            shot("recorder-export-history");
            CHECK("its sheet with them: nothing cut or wrapped, Small to Large",
                  r_sizes("export-history", a->xs.sheet, a->xs.sheet, true) == 0);
        }
        tap_obj(part("xsgo"));
        ok = x_wait_export(15000, &run_seen, &run_words) && m->xp_phase == PSK_XP_DONE && x_exists(m->xp.name);
        snprintf(path, sizeof(path), "%s/%s", captures_dir, m->xp.name);
        f = ok ? fopen(path, "r") : NULL;
        if (f && i > 0 && !fgets(first, sizeof(first), f)) {
            first[0] = '\0';
        }
        if (f) {
            fclose(f);
        }
        printf("     %s: %s, %llu bytes, %u written\n", what[i], m->xp.name, (unsigned long long)m->xp.bytes, (unsigned)m->xp.done);
        snprintf(label, sizeof(label), "written: %s", what[i]);
        CHECK(label, ok && (i == 0 ? m->xp.done == 6000u
                                   : strstr(first, i == 1 ? "# PacketShark HISTORY table" : "# PacketShark EVENTS table") && strstr(first, night) &&
                                         (i != 1 || m->xp.done >= 2880u)));
    }
    psk_xsheet_show(a, false);
    app_packetshark.back(app_priv);
    pump(200);
    r_wait_hist(2500);
    CHECK("Back: the same place on the timeline", psk_tlp_shown(a) && a->tl.from_ms == from && a->tl.src == PSK_TL_WINDOW && a->tl.v.zoom == PSK_RZ_MINUTES);
    tap_obj(a->tab[PSK_TAB_LIVE]);
    pump(150);
    CHECK("LIVE tapped again: the stretch's own LIVE, its summary and its banner",
          !psk_tlp_shown(a) && summary_on() && x_says("sum0", "OF THE RECORDING") && x_says("sum7", "OF THIS STRETCH, NOT OF THE RECORDING") &&
              (shown("FROM THE RECORDING OF TODAY") || shown("FROM THE RECORDING OF YESTERDAY")) /* midnight passed since */ && part_shown("recgo") && !part_shown("rechero"));
    lv_obj_scroll_to_y(a->page[PSK_TAB_LIVE], 0, LV_ANIM_OFF);
    shot("recorder-window-live");
    CHECK("its LIVE: nothing cut or wrapped, Small to Large", r_sizes("window-live", a->ru.panel, a->page[PSK_TAB_LIVE], false) == 0);
    if (a->wide) {
        CHECK("the wide top row of a stretch: nothing past its end, no word cut", top_row_fits("recorded") == 0);
    }
    app_packetshark.back(app_priv);
    pump(150);
    CHECK("Back from there: the timeline", psk_tlp_shown(a));
    app_packetshark.back(app_priv);
    pump(300);
    CHECK("Back from the timeline: the recording closed, CAPTURES", !psk_tlp_shown(a) && psk_cap_shown(a) && a->tl.src == PSK_TL_NONE &&
                                                                        !psk_reopened(a) && !a->rec.on);

    /* ---- the same from CAPTURES, another day ---- */
    r_dates(night, 28800);
    x_pcap("capture-20261212-080000.pcap", 200000);
    psk_saves_refresh(a);
    psk_cap_paint(a);
    pump(60);
    CHECK("CAPTURES: the recording beside the captures and its exports, and a chip for each kind",
          a->ftot.recordings == 1 && a->ftot.captures == 1 && a->ftot.exports == 3 && x_says("caphead", "1 RECORDING") && part_shown("capshow3") &&
              part_shown("capshow2") && part_shown("capshow1"));
    k = saved_index(night);
    CHECK("its row: when it began, about how long, how large",
          k >= 0 && containing_in(a->cap.row[k], "RECORDING") && containing_in(a->cap.row[k], "ABOUT 8 H"));
    lv_obj_scroll_to_y(a->cap.page, 0, LV_ANIM_OFF);
    shot("recorder-captures");
    CHECK("CAPTURES with a recording: nothing cut or wrapped, Small to Large", r_sizes("captures", a->cap.page, a->cap.page, false) == 0);
    tap_obj(part("capshow3"));
    CHECK("the switch: RECORDINGS alone", a->nfiles == 1 && a->files[0].kind == PSK_FILE_RECORDING &&
                                              target_ok(in_view(part("capshow3")), POCKETUI_TOUCH_MIN, "RECORDINGS"));
    r_sheet_of(night);
    CHECK("its sheet: OPEN TIMELINE, DELETE and CLOSE, each a finger's; no EXPORT…, no OPEN",
          psk_ssheet_shown(a) && x_is("ssname", night) && containing_in(part("ssopen"), "OPEN TIMELINE") && !part_shown("ssexport") &&
              target_ok(part("ssopen"), 64, "OPEN TIMELINE") && target_ok(part("ssdelete"), 64, "DELETE") && target_ok(part("ssclose"), 64, "CLOSE"));
    shot("recorder-file-sheet");
    CHECK("its sheet: nothing cut or wrapped, Small to Large", r_sizes("file-sheet", a->cap.sheet, a->cap.sheet, true) == 0);
    tap_obj(part("ssopen"));
    ok = r_wait_hist(8000);
    CHECK("OPEN TIMELINE: the whole night again, over setup, no capture in memory, why it ended",
          ok && psk_tlp_shown(a) && a->tl.src == PSK_TL_STORED && !psk_capture_present(a) && psk_tl_dur(a) >= 28800000u &&
              x_says("tlhead", "8:00:00 LONG") && x_says("tlhead", "ENDED AFTER ITS 8 H") && m->state == PPC_STATE_STOPPED);
    CHECK("nothing of it is called a capture that ended: READY, no summary, NEW CAPTURE and CLOSE",
          containing_in(part("bar0"), "NEW CAPTURE") && containing_in(part("bar1"), "CLOSE") && !summary_on() && !a->failed_view);
    CHECK("the cursor stands at the newest mark", m->ri.marks == 2 && (a->tl.to_ms > 25200000u) && x_says("tlnote0", "NOT WRITTEN"));
    /* an event's own packet, without a question, and back to it */
    tap_obj(part("tlzoom2"));
    r_wait_hist(2500);
    k = r_event(PSK_RW_CARD);
    {
        uint32_t seq = k >= 0 ? m->hevts.e[k].seq : 0;
        uint32_t at = k >= 0 ? m->hevts.e[k].t_ms : 0;
        int32_t scroll;

        from = a->tl.from_ms;
        tap_obj(k >= 0 ? a->tl.evt[k] : NULL);
        scroll = lv_obj_get_scroll_y(a->tl.page);
        ok = r_wait_window(8000) && wait_packet(0, 2000);
        printf("     the event of packet %u at %u ms: %u packets read, it is the %uth\n", (unsigned)seq, (unsigned)at, (unsigned)m->rw.packets,
               (unsigned)m->rw.seq);
        CHECK("an event's line: its stretch read, its own packet in INSPECT, without a question",
              ok && seq && m->rw.seq > 0 && a->insp_seq == m->rw.seq && psk_inspect_visible(a) && m->rw.from_ms <= at && m->rw.to_ms > at);
        shot("recorder-event-packet");
        app_packetshark.back(app_priv);
        pump(200);
        r_wait_hist(2500);
        if (lv_obj_get_scroll_y(a->tl.page) != scroll) {
            printf("     the timeline was scrolled to %d, now %d\n", (int)scroll, (int)lv_obj_get_scroll_y(a->tl.page));
        }
        CHECK("Back: the timeline as it was, its zoom, its moment and its scroll",
              psk_tlp_shown(a) && a->tl.v.zoom == PSK_RZ_MINUTES && a->tl.from_ms == from && scroll > 0 &&
                  lv_obj_get_scroll_y(a->tl.page) == scroll);
    }
    tap_obj(part("tlzoom0"));
    r_wait_hist(2500);
    CHECK("the whole length is one tap away", a->tl.v.zoom == PSK_RZ_WHOLE && m->hist.head.from_ms == 0 && m->hist.head.to_ms >= 28800000u);
    tap_obj(part("bar1"));
    pump(300);
    CHECK("CLOSE: CAPTURES", psk_cap_shown(a) && a->tl.src == PSK_TL_NONE);
}

/* The other things that become of a recording: files somebody removed, a
 * journal that is none, a power cut, its storage full, a card that fails,
 * the helper gone, PacketShark left. night: one that is there, deleted at
 * the end. The app is open, CAPTURES shown. */
static void recorder_ends(const char *night)
{
    static const char gone[] = "recording-20261213-221500";
    static const char bad[] = "recording-20261212-221500";
    struct psk_app *a = app();
    struct psk_model *m = a->model;
    char cut[PPC_REC_NAME];
    char name[PPC_REC_NAME];
    char seg[64] = "";
    char path[900];
    int ok;
    int n;

    /* ---- files somebody removed ---- */
    ok = r_copy(night, gone) && r_copy(night, bad);
    n = r_files(gone, 0, NULL, 0);
    r_files(gone, n - 6, seg, sizeof(seg));
    snprintf(path, sizeof(path), "%s/%s/%s", captures_dir, gone, seg);
    ok = ok && unlink(path) == 0 && r_open(gone);
    {
        /* the hole it left: not the one of the minutes the card took
         * nothing of, whose packets were never written */
        uint32_t at;

        for (at = 14400000u; ok && at < 28800000u && (r_state_at(at) != PPC_HS_SUMMARY || r_unwritten_at(at)); at += 10000u) {
        }
        at += 120000u; /* its middle, for a finger */
        CHECK("a file somebody removed: said how many, and its ten minutes are summary only",
              ok && m->ri.missing == 1 && x_says("tlnote0", "! 1 FILE IT NAMES IS NOT IN ITS FOLDER") && x_says("tlnote0", "ITS TIME IS SUMMARY ONLY") &&
                  r_state_at(at) == PPC_HS_SUMMARY && r_unwritten_at(at) == 0 && r_state_at(at + 900000u) == PPC_HS_KEPT &&
                  r_state_at(at - 900000u) == PPC_HS_KEPT);
        CHECK("and how many events are not on it, so a gap among them is no quiet",
              m->ri.events_lost == 0 || x_says("tlnote2", "NOT LISTED FOR WANT OF ROOM"));
        r_drag(at, at, true);
        r_wait_hist(2000);
        lv_obj_scroll_to_y(a->tl.page, 0, LV_ANIM_OFF);
        shot("recorder-timeline-missing");
        CHECK("and there is nothing of them to open", x_is("tlstate", "SUMMARY ONLY") && lv_obj_has_state(part("tlopen"), LV_STATE_DISABLED));
    }
    app_packetshark.back(app_priv);
    pump(300);
    /* ---- a journal that is not one ---- */
    snprintf(path, sizeof(path), "%s/%s/%s", captures_dir, bad, PPC_REC_JOURNAL_FILE);
    {
        FILE *f = fopen(path, "w");

        if (f) {
            fputs("not a journal\n", f);
            fclose(f);
        }
    }
    r_sheet_of(bad);
    tap_obj(part("ssopen"));
    wait_for("! NOT OPENED", 4000);
    CHECK("a recording that cannot be opened: setup, and why", shown("! NOT OPENED: ITS JOURNAL IS DAMAGED OR NOT ONE") && !psk_tlp_shown(a) &&
                                                                   a->tl.src == PSK_TL_NONE);
    pump(600);
    /* ---- DELETE: whole, or what is not ours left and said ---- */
    snprintf(path, sizeof(path), "%s/notes.txt", bad);
    x_file(path, "not the recorder's", 100);
    r_sheet_of(bad);
    tap_obj(part("ssdelete"));
    CHECK("DELETE asks: how large it is, whole", shown("Delete this recording?") && r_asks("packet files"));
    shot("recorder-delete");
    tap_last("DELETE");
    pump(300);
    CHECK("a folder with anything else in it keeps that, and CAPTURES says so",
          x_exists(path) && r_files(bad, 0, NULL, 0) == 0 && part_shown("capsaid") && x_says("capsaid", "notes.txt") && x_says("capsaid", bad));
    shot("recorder-delete-left");
    r_sheet_of(gone);
    tap_obj(part("ssdelete"));
    tap_last("DELETE");
    pump(300);
    ok = !x_exists(gone) && x_exists(night);
    r_sheet_of(night);
    tap_obj(part("ssdelete"));
    tap_last("DELETE");
    pump(300);
    CHECK("a recording goes whole, and alone", ok && !x_exists(night) && !psk_ssheet_shown(a) && a->ftot.recordings == 0);
    app_stop();

    /* ---- a power cut, as near as a test comes: helper and writer killed ---- */
    r_source("synth:100:4:own", true);
    app_start();
    a = app();
    m = a->model;
    r_record(-1, 1, false);
    /* well inside a file: at a whole ten minutes one has just been closed, and
     * nothing is left open to be closed later */
    r_until(9300000, 8000);
    snprintf(cut, sizeof(cut), "%s", m->rc.name);
    {
        pid_t h = child_pid();
        pid_t w = r_writer(h);

        if (w > 0) {
            kill(w, SIGKILL);
        }
        kill(h, SIGKILL);
        ok = h > 0 && w > 0;
    }
    wait_for("Capture ended unexpectedly", 3000);
    CHECK("the helper went while it recorded: the panel says where the recording is",
          ok && x_says_label(a->err_text, "it is in Captures on this device") && strcmp(lv_label_get_text(a->last[3]), "CARD") == 0);
    shot("recorder-helper-went");
    tap("NEW CAPTURE");
    pump(300);
    ok = r_open(cut);
    printf("     interrupted: %u ms long, %u packets in its open file, %u bytes cut\n", (unsigned)m->ri.dur_ms, (unsigned)m->ri.salvaged_packets,
           (unsigned)m->ri.cut_bytes);
    CHECK("opened from CAPTURES: INTERRUPTED, said first, and its hours are there",
          ok && m->rc.why == PPC_REC_END_INTERRUPTED && m->ri.recovered && m->ri.dur_ms >= 7200000u && x_says("tlnote0", "! INTERRUPTED") &&
              x_says("tlnote0", "ITS LAST SECONDS MAY NOT BE HERE") && x_says("tlnote1", "ITS OPEN FILE WAS CLOSED WITH"));
    r_drag(m->ri.dur_ms - 1u, m->ri.dur_ms - 1u, true);
    r_wait_hist(2000);
    lv_obj_scroll_to_y(a->tl.page, 0, LV_ANIM_OFF);
    shot("recorder-timeline-interrupted");
    CHECK("the timeline of it: nothing cut or wrapped, Small to Large", r_sizes("timeline-interrupted", a->tl.page, a->tl.page, false) == 0);
    tap_obj(part("tlopen"));
    ok = r_wait_window(8000);
    CHECK("its last minutes open: what reached the card", ok && m->rw.packets > 0 && psk_reopened(a));
    app_packetshark.back(app_priv);
    pump(200);
    app_packetshark.back(app_priv);
    pump(300);
    ok = r_open(cut) && m->ri.recovered && x_says("tlnote0", "! INTERRUPTED");
    CHECK("opened again: the same is said", ok);
    app_stop();
    r_clear();

    /* ---- its storage full, WHEN FULL: STOP ---- */
    r_source("synth:100:4:own", true);
    app_start();
    a = app();
    m = a->model;
    r_record(-1, 1, true);
    ok = r_wait_rec(PPC_RECP_DONE, 20000);
    pump(300);
    CHECK("its storage ended it: the panel, the header and the summary; nothing was lost or removed",
          ok && m->reason == PPC_REASON_STORAGE && m->rc.why == PPC_REC_END_BUDGET && m->rc.segs_gone == 0 && m->rc.packets_unwritten == 0 &&
              x_is("recline0", "ENDED: ITS 250 MB ARE FULL") && x_says("recline1", "ALL ") && summary_says(PSK_SUM_DURATION, "THE RECORDING'S STORAGE"));
    psk_do(a, PSK_ACT_DISCARD);
    pump(60);
    CHECK("CLOSE asks: what goes and what stays", shown("Close this capture?") && r_asks("The recording stays in Captures"));
    tap_last("CLOSE");
    pump(700);
    CHECK("closed: setup, and no recording chosen", a->view == PSK_VIEW_SETUP && !a->rec.on && shown("START CAPTURE"));
    app_stop();
    r_clear();

    /* ---- the clock set while it runs ---- */
    r_source("synth:200:1:step=12000,3600:own", true);
    app_start();
    a = app();
    m = a->model;
    r_record(0, 1, false);
    ok = r_wait_rec(PPC_RECP_DONE, 20000);
    pump(200);
    tap_obj(part("recgo"));
    ok = ok && r_wait_hist(3000);
    r_drag(45000, 45000, true);
    ok = ok && r_wait_hist(2000);
    {
        unsigned i;
        int at = -1;

        for (i = 0; i < m->hevts.n && i < PSK_TL_EVTS; i++) {
            at = m->hevts.e[i].what == PPC_HW_NOTE ? (int)i : at;
        }
        CHECK("a clock that was set an hour on: a note at its moment, by how much, and which clock the timeline goes by",
              ok && at >= 0 && strcmp(lv_label_get_text(a->tl.evt_title[at]), "THE CLOCK WAS STEPPED") == 0 &&
                  x_says_label(a->tl.evt_sub[at], "BY +3600.") && x_says_label(a->tl.evt_sub[at], "BY THE CLOCK AS IT WAS AT START") &&
                  x_says("tlhead", "1:00:00 LONG"));
        in_view(at >= 0 ? a->tl.evt[at] : NULL);
        shot("recorder-timeline-clock");
    }
    app_stop();
    r_clear();

    /* ---- a card that takes no more in the middle of a file ---- */
    r_source("synth:200:2:own", true);
    setenv("POS_CAPTURE_TEST_REC_SEG", "2000,262144,600000", 1);
    setenv("POS_CAPTURE_TEST_REC_FAULT", "write,400,28", 1);
    app_start();
    a = app();
    m = a->model;
    r_record(-1, 1, false);
    tap_obj(part("recgo"));
    ok = r_wait_rec(PPC_RECP_FAILED, 20000);
    {
        char size[32];

        pump(400);
        /* back from the timeline to LIVE. When the timeline is not in front
         * (on a slow host it may not have opened yet), BACK on LIVE would ask
         * to leave PacketShark and its sheet would cover what follows (CI
         * on a9ff794d): BACK only from the timeline */
        if (psk_tlp_shown(a)) {
            app_packetshark.back(app_priv);
            pump(200);
        }
        CHECK("the card failed: LIVE in front, no sheet open over it", !psk_tlp_shown(a) && !shown("Leave PacketShark?"));
        printf("     the card failed: %s %s, %llu packets kept, %llu not written, %llu bytes\n", ppc_rec_end_name(m->rc.why),
               m->rc.phase == PPC_RECP_FAILED ? "failed" : "?", (unsigned long long)m->rc.packets_kept, (unsigned long long)m->rc.packets_unwritten,
               (unsigned long long)m->rc.bytes_kept);
        psk_fmt_bytes(m->rc.bytes_kept, size, sizeof(size));
        CHECK("the card had no room: a warning, what stands, and that it is not all",
              ok && x_is("recline0", "! ENDED: THE CARD HAD NO ROOM LEFT FOR IT") && x_says("recline1", "WHAT IS ON THE CARD STANDS") &&
                  x_says("recline3", "NOT WRITTEN: THE CARD TOOK NO MORE"));
        CHECK("every figure is of what the card has, the summary's too: none of the second before is left",
              x_is("recsize", size) && summary_says(PSK_SUM_RECORD, size) && m->rc.packets_unwritten > 0);
    }
    lv_obj_scroll_to_y(a->page[PSK_TAB_LIVE], 0, LV_ANIM_OFF);
    shot("recorder-card-failed");
    CHECK("LIVE then: nothing cut or wrapped, Small to Large", r_sizes("card-failed", a->ru.panel, a->page[PSK_TAB_LIVE], false) == 0);
    tap_obj(part("recgo"));
    ok = r_wait_hist(3000);
    {
        /* asked again after it failed: its end is not on the card, what came
         * before it is */
        unsigned last = r_state_at(m->rc.elapsed_ms - 1u);

        CHECK("and its timeline, asked again: the card has not all of its end",
              ok && psk_tlp_shown(a) && r_state_at(0) == PPC_HS_KEPT && (last == PPC_HS_SUMMARY || last == PPC_HS_PARTLY));
    }
    app_stop();
    r_clear();

    /* ---- the helper gone, the writer not: it closes what it has ---- */
    r_source("synth:400:4", false);
    app_start();
    a = app();
    m = a->model;
    r_record(-1, -1, false);
    pump(4000);
    snprintf(name, sizeof(name), "%s", m->rc.name);
    kill(child_pid(), SIGKILL);
    wait_for("Capture ended unexpectedly", 3000);
    ok = r_closed(name);
    tap("NEW CAPTURE");
    pump(300);
    CHECK("the helper gone: its recording is whole, and says what ended it",
          ok && r_open(name) && m->rc.why == PPC_REC_END_HELPER && !m->ri.recovered && x_says("tlhead", "ENDED: THE CAPTURE HELPER STOPPED"));
    app_stop();

    /* ---- left by Back, and by Home ---- */
    for (n = 0; n < 2; n++) {
        int64_t took;

        app_start();
        a = app();
        m = a->model;
        r_record(-1, -1, false);
        pump(3000);
        snprintf(name, sizeof(name), "%s", m->rc.name);
        if (n == 0) {
            app_packetshark.back(app_priv);
            pump(60);
            g_home = 0;
            tap_last("LEAVE");
            CHECK("Back while it records, LEAVE: the shell goes home", g_home == 1);
        }
        took = app_stop(); /* Home: the shell closes the app without a question */
        ok = no_child() && took <= 500 && r_closed(name);
        app_start();
        a = app();
        m = a->model;
        ok = ok && r_open(name) && m->rc.why == PPC_REC_END_LEFT && !m->ri.recovered && x_says("tlhead", "ENDED: PACKETSHARK WAS LEFT");
        CHECK(n == 0 ? "left by Back: gone at once, no helper left, the recording whole, and why it ended"
                     : "left by Home: the same",
              ok);
        app_stop();
    }
    r_clear();
}

static void recorder_part(bool portrait)
{
    struct psk_app *a;
    struct psk_model *m;
    char night[PPC_REC_NAME];
    uint32_t at;
    uint32_t from;
    int ok;
    int k;
    unsigned i;

    if (!getenv("PACKETSHARK_HOOKS")) {
        CHECK("RECORDER needs the helper's test build: make tests/pos-capture-testhooks, and PACKETSHARK_HOOKS", false);
        return;
    }
    r_clear();
    r_source("synth:400:4", false);
    app_start();
    a = app();
    m = a->model;
    recorder_setup();

    /* ---- it runs, on the wall's clock ---- */
    r_record(-1, -1, false);
    CHECK("START RECORDING: the helper is asked for HEADERS, 8 H, 1 GB, KEEP THE NEWEST",
          psk_model_recording(m) && a->run_rec && m->rc.limit_s == 28800 && m->rc.budget == 954ull * 1024 * 1024 && m->rc.roll == PPC_REC_ROLL &&
              !a->run_full && a->run_limit_s == 28800);
    CHECK("the chip and the header say RECORDING", strcmp(lv_label_get_text(a->chip), "RECORDING") == 0 && hint_is("RECORDING \xc2\xb7 SYNTH0"));
    ok = 1;
    for (i = 0; i < 5; i++) {
        static const enum psk_tab tabs[] = { PSK_TAB_PORT, PSK_TAB_NETWORK, PSK_TAB_FLOWS, PSK_TAB_PACKETS, PSK_TAB_LIVE };

        psk_tab_tapped(a, tabs[i]);
        pump(120);
        ok = ok && hint_is("RECORDING \xc2\xb7 SYNTH0") && (!a->wide || (shown_in_frame(a->chip) && strcmp(lv_label_get_text(a->chip), "RECORDING") == 0));
    }
    CHECK("on every tab (rule 13)", ok);
    r_until(3000, 5000);
    pump(1100);
    CHECK("LIVE's panel: how long of 8 H, how much of 1 GB, all kept, the card keeping up",
          part_shown("recpanel") && strncmp(label_of("rechero"), "00:0", 4) == 0 && x_is("recherocap", "OF 8 H") && x_is("recsizecap", "OF 1 GB") &&
              x_says("recline0", "PACKETS KEPT") && x_is("recline1", "THE CARD KEEPS UP") && x_is("recline2", "WHEN FULL: KEEPS THE NEWEST") &&
              target_ok(in_view(part("recgo")), POCKETUI_TOUCH_MIN, "TIMELINE"));
    lv_obj_scroll_to_y(a->page[PSK_TAB_LIVE], 0, LV_ANIM_OFF);
    shot("recorder-live");
    CHECK("LIVE while it records: nothing cut or wrapped, Small to Large", r_sizes("live", a->ru.panel, a->page[PSK_TAB_LIVE], false) == 0);
    if (!portrait) {
        CHECK("the wide top row with RECORDING: nothing past its end, no word cut", top_row_fits("recording") == 0);
    }
    {
        char said[96];
        int changing;

        CHECK("no companion holds or stops a recording, and reading it is as before (rule 71)",
              remote_call("capture.stop", NULL, said, sizeof(said), &changing) == POCKETIPC_ERR_POLICY &&
                  strcmp(said, "a recording runs on the unit") == 0 &&
                  remote_call("capture.hold", "{\"on\":true}", said, sizeof(said), &changing) == POCKETIPC_ERR_POLICY &&
                  remote_call("capture.status", NULL, said, sizeof(said), &changing) == 0 && strcmp(said, "capturing") == 0 &&
                  psk_model_recording(m));
        pump(PSK_READER_MS + 300); /* the header's mark of it goes */
    }
    /* the owner puts the screen out over it: the one capture that goes on */
    {
        uint64_t seen;
        int said = g_notice.n;

        CHECK("the power key: a recording lets the screen go dark", app_packetshark.screen_off(app_priv) == NULL);
        seen = m->c.seen;
        pump(1500);
        CHECK("and goes on under it", psk_model_recording(m) && m->c.seen > seen);
        app_packetshark.screen_on(app_priv);
        CHECK("back on: that it runs, for how long, and that leaving ends it; a tap opens nothing",
              g_notice.n == said + 1 && strncmp(g_notice.title, "Recording \xc2\xb7 00:", 16) == 0 && strstr(g_notice.title, " OF 8 H") &&
                  strstr(g_notice.body, "Leaving PacketShark ends it") && !g_notice.opens && hint_is("RECORDING \xc2\xb7 SYNTH0"));
        app_packetshark.screen_on(app_priv);
        CHECK("said once", g_notice.n == said + 1);
    }
    /* a turn of the display is held off, and asks with a recording's words */
    turn_request();
    pump(200);
    CHECK("a turn of the display waits, and says what turning would end",
          a->sheet_kind == PSK_SHEET_TURN && r_asks("Turning the screen now ends it") && shown("KEEP RECORDING"));
    tap_last("KEEP RECORDING");
    turn_put_back();
    pump(100);

    /* the timeline while it runs */
    r_until(75000, 80000);
    tap_obj(part("recgo"));
    ok = r_wait_hist(4000);
    CHECK("TIMELINE: the whole length so far, LIVE's tab lit, the state still said",
          ok && psk_tlp_shown(a) && tab_lit(PSK_TAB_LIVE) && m->hist.head.from_ms == 0 && a->tl.v.zoom == PSK_RZ_WHOLE &&
              x_says("tlhead", "STILL RECORDING") && strcmp(lv_label_get_text(a->chip), "RECORDING") == 0);
    {
        uint32_t now = psk_rec_now(m) / 10000u;

        CHECK("the ten seconds being counted: kept, no figure yet, NOW on the chart, and the words say so; no silence",
              now > 5 && m->hist.col[now].frames == 0 && m->hist.col[now].state == PPC_HS_KEPT && m->hist.col[now - 1u].frames > 3000 &&
                  part_shown("tlleg4") && x_says("tlthen2", "BEING COUNTED") && x_says("tlflownote", "BEING COUNTED"));
    }
    shot("recorder-timeline-now");
    at = m->hist.head.dur_ms;
    {
        uint32_t asked = m->want_hist;

        pump(3000);
        CHECK("nothing more is asked while nothing changes", m->want_hist == asked);
        pump(8500);
        r_wait_hist(1500);
        CHECK("and at most every ten seconds while it runs", m->want_hist > asked && m->want_hist <= asked + 3u && m->hist.head.dur_ms > at);
    }
    /* a finger on the chart */
    in_view(a->tl.chart);
    r_drag(70000, 45000, false);
    from = m->want_hevts;
    CHECK("a finger down and moving: the cursor follows, its figures at once, nothing asked yet",
          r_chose(45000) && a->tl.dragging && x_says("tlthen0", "PACKETS") && m->want_hevts == from);
    shot("recorder-timeline-finger");
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(60);
    r_wait_hist(2000);
    CHECK("lifted: what happened then is asked for", r_chose(45000) && !a->tl.dragging && m->want_hevts > from);
    from = a->tl.from_ms;
    tap_obj(part("tlnext"));
    r_wait_hist(2000);
    ok = a->tl.from_ms > from;
    tap_obj(part("tlprev"));
    tap_obj(part("tlprev"));
    r_wait_hist(2000);
    CHECK("a step either side of it", ok && a->tl.from_ms < from);
    /* an event whose packet memory still holds */
    r_drag(45000, 45000, true);
    r_wait_hist(2000);
    k = r_event(PSK_RW_MEMORY);
    {
        uint32_t seq = k >= 0 ? m->hevts.e[k].seq : 0;

        tap_obj(k >= 0 ? a->tl.evt[k] : NULL);
        ok = wait_packet(0, 2000);
        CHECK("an event of it: its line opens its packet from memory", ok && seq && a->insp_seq == seq && psk_inspect_visible(a));
    }
    app_packetshark.back(app_priv);
    pump(200);
    CHECK("Back: the timeline, at the same moment", psk_tlp_shown(a) && r_chose(45000));
    if (part_shown("mark")) {
        tap_obj(part("mark"));
        pump(700);
        r_wait_hist(3000);
        CHECK("MARK from the timeline: it stays, and shows the mark", psk_tlp_shown(a) && !a->mark_wait && m->nmarks == 1 &&
                                                                         (psk_rec_legend(&m->hist, psk_rec_now(m)) & (1u << PSK_RL_MARK)));
    }
    app_packetshark.back(app_priv);
    pump(100);
    CHECK("Back again: LIVE", !psk_tlp_shown(a) && a->cur == PSK_TAB_LIVE && part_shown("recpanel"));
    psk_do(a, PSK_ACT_HOLD);
    wait_state(PPC_STATE_HOLD, 2000);
    pump(100);
    CHECK("HOLD: the panel and the header say nothing is recorded now",
          x_is("recline0", "HOLD \xc2\xb7 NOTHING IS RECORDED NOW") && hint_is("RECORDING \xc2\xb7 SYNTH0 \xc2\xb7 HOLD"));
    psk_do(a, PSK_ACT_RESUME);
    wait_state(PPC_STATE_CAPTURING, 2000);
    app_packetshark.back(app_priv);
    pump(60);
    CHECK("Back asks, and says it ends the recording", a->sheet_kind == PSK_SHEET_LEAVE && shown("Leave and end the recording?") &&
                                                            r_asks("stays in Captures on this device"));
    shot("recorder-leave");
    CHECK("the question: nothing cut, Small to Large", r_sizes("leave", a->sheet, a->sheet, true) == 0);
    tap_last("STAY");
    CHECK("STAY: it goes on", a->sheet_kind == PSK_SHEET_NONE && psk_model_recording(m));
    psk_do(a, PSK_ACT_STOP);
    wait_state(PPC_STATE_STOPPED, 2000);
    ok = r_wait_rec(PPC_RECP_DONE, 4000);
    pump(100);
    CHECK("STOP: ended by you, everything kept, and where",
          ok && m->rc.why == PPC_REC_END_USER && x_is("recline0", "ENDED BY YOU") && x_says("recline1", "ALL ") && x_says("recline2", m->rc.name) &&
              m->rc.packets_unwritten == 0 && m->rc.segs_protected > 0); /* its one file is the mark's too */
    CHECK("with nothing running the screen may go dark, and nothing is said of it after",
          app_packetshark.screen_off(app_priv) == NULL && (k = g_notice.n, app_packetshark.screen_on(app_priv), g_notice.n == k));
    app_stop();
    CHECK("RECORDER: closing leaves no helper", no_child());
    r_clear();

    recorder_night(night, sizeof(night));
    recorder_ends(night);

    /* ---- what the pages are, what a running one costs the poll, and a
     * stretch of more packets than memory holds ---- */
    /* ---- an ordinary capture never goes on behind a dark panel (rule 14) ---- */
    r_source("synth:400:1", false);
    app_start();
    a = app();
    m = a->model;
    {
        int said = g_notice.n;
        const char *held;
        const char *runs;

        CHECK("setup: the power key puts the screen out", app_packetshark.screen_off(app_priv) == NULL);
        psk_do(a, PSK_ACT_START);
        runs = app_packetshark.screen_off(app_priv);
        CHECK("a capture that is starting: the screen stays on", a->starting && runs != NULL);
        ok = wait_state(PPC_STATE_CAPTURING, 3000);
        runs = app_packetshark.screen_off(app_priv);
        CHECK("one that runs: the screen stays on, and what to do about it",
              ok && !psk_model_recording(m) && runs && strcmp(runs, "A capture is running. Stop it to turn the screen off.") == 0);
        psk_do(a, PSK_ACT_HOLD);
        ok = wait_state(PPC_STATE_HOLD, 2000);
        held = app_packetshark.screen_off(app_priv);
        CHECK("on hold it is still a capture", ok && held && strcmp(held, "A capture is on hold. Stop it to turn the screen off.") == 0);
        psk_do(a, PSK_ACT_STOP);
        ok = wait_state(PPC_STATE_STOPPED, 2000);
        CHECK("stopped, its packets still in memory: the screen may go dark", ok && app_packetshark.screen_off(app_priv) == NULL);
        app_packetshark.screen_on(app_priv);
        CHECK("and nothing is said of a recording there was not", g_notice.n == said);
    }
    app_stop();
    r_clear();

    r_source("synth:8000:1", false);
    app_start();
    a = app();
    m = a->model;
    printf("     objects: the timeline %d, its sheet %d, LIVE's panel %d\n", r_objects(a->tl.page), r_objects(a->ru.sheet),
           r_objects(a->ru.panel));
    r_record(-1, -1, false);
    {
        int64_t poll_us = 0;
        int64_t frame_us = 0;

        pump(1500);
        psk_app_cost(app_priv, NULL, NULL, 1);
        pump(3000);
        psk_app_cost(app_priv, &poll_us, &frame_us, 0);
        printf("     LIVE while it records at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us, (long long)frame_us);
        CHECK("LIVE while it records at 8,000 pps: the poll's work stays under 4 ms", poll_us > 0 && poll_us < 4000);
        tap_obj(part("recgo"));
        r_wait_hist(4000);
        psk_app_cost(app_priv, NULL, NULL, 1);
        pump(12000); /* a refresh of the timeline in it */
        psk_app_cost(app_priv, &poll_us, &frame_us, 0);
        printf("     the timeline of a running recording at 8,000 pps: worst poll %lld us, worst frame %lld us\n", (long long)poll_us,
               (long long)frame_us);
        CHECK("the timeline showing at 8,000 pps, its refresh included: under 8 ms", poll_us > 0 && poll_us < 8000);
    }
    psk_do(a, PSK_ACT_STOP);
    wait_state(PPC_STATE_STOPPED, 2000);
    r_wait_rec(PPC_RECP_DONE, 5000);
    r_wait_hist(3000);
    r_drag(1000, 1000, true);
    r_wait_hist(2000);
    CHECK("more packets than memory holds: said before it is opened", x_says("tlopennote", "MEMORY HOLDS 65 536") && x_says("tlopennote", "ZOOM IN"));
    tap_obj(part("tlopen"));
    tap_last("OPEN");
    ok = r_wait_window(10000);
    psk_tab_tapped(a, PSK_TAB_LIVE);
    psk_tab_tapped(a, PSK_TAB_LIVE);
    pump(200);
    CHECK("and where memory was full after it, in the warning tone", ok && m->rw.cut && m->rw.packets == 65536 && shown("! MEMORY WAS FULL AT"));
    app_stop();
    r_clear();
    r_source("synth:400:1", false);
}

int main(void)
{
    lv_indev_t *finger;
    const char *helper = getenv("PACKETSHARK_HELPER");
    char cmd[700];

    setvbuf(stdout, NULL, _IOLBF, 0);
    if (!helper || access(helper, X_OK) != 0) {
        printf("FAIL set PACKETSHARK_HELPER to tools/capture/pos-capture\n");
        return 2;
    }
    snprintf(root, sizeof(root), "/tmp/packetshark-app-%ld", (long)getpid());
    mkdir(root, 0700);
    setenv("POCKETOS_RUNTIME_DIR", root, 1);
    setenv("POCKETOS_STATE_DIR", root, 1);
    setenv("POCKETOS_LOG_DIR", root, 1);
    setenv("POCKETOS_LOG_STDERR", "0", 1);
    /* SAVE writes nothing under /tmp (ADR-016 rule 9): the test's captures
     * folder is beside where it runs, and removed at the end. */
    {
        char cwd[200];

        snprintf(captures_dir, sizeof(captures_dir), "%s/packetshark-app-captures-%ld",
                 getcwd(cwd, sizeof(cwd)) ? cwd : ".", (long)getpid());
        setenv("POCKETOS_CAPTURES_DIR", captures_dir, 1);
    }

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

    use_display(POS_ROTATION_0);
    setenv("POCKETOS_CAPTURE_HELPER", helper, 1);
    {
        /* PACKETSHARK_ONLY=n1: MARK and its evidence alone, both shapes
         * (make packetshark-n1-test). PACKETSHARK_ONLY=journey: the
         * capture's journey alone. PACKETSHARK_ONLY=cost: the poll's cost
         * at 8,000 pps on LIVE, PACKETS and PORT, five times, as figures.
         * PACKETSHARK_ONLY=port: PORT alone (PACKETSHARK_SHAPE as for n1). */
        const char *only = getenv("PACKETSHARK_ONLY");

        if (only && strcmp(only, "port") == 0) {
            const char *shape = getenv("PACKETSHARK_SHAPE");

            if (!shape || strcmp(shape, "portrait") == 0) {
                port_part(true);
                port_cost();
            }
            if (!shape || strcmp(shape, "landscape") == 0) {
                shot_orientation = "landscape";
                use_display(POS_ROTATION_90);
                port_part(false);
                port_cost();
            }
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (port): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "flows") == 0) {
            /* FLOWS alone (protocol 12), PACKETSHARK_SHAPE as for n1. */
            const char *shape = getenv("PACKETSHARK_SHAPE");

            if (!shape || strcmp(shape, "portrait") == 0) {
                flows_part(true);
                flows_cost();
            }
            if (!shape || strcmp(shape, "landscape") == 0) {
                shot_orientation = "landscape";
                use_display(POS_ROTATION_90);
                flows_part(false);
                flows_cost();
            }
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (flows): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }

        if (only && strcmp(only, "evidence") == 0) {
            /* EVIDENCE OUT alone (protocol 13), PACKETSHARK_SHAPE as for n1. */
            const char *shape = getenv("PACKETSHARK_SHAPE");

            if (!shape || strcmp(shape, "portrait") == 0) {
                evidence_part(true);
            }
            if (!shape || strcmp(shape, "landscape") == 0) {
                shot_orientation = "landscape";
                use_display(POS_ROTATION_90);
                evidence_part(false);
            }
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (evidence): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "recorder") == 0) {
            /* RECORDER alone (protocol 14), PACKETSHARK_SHAPE as for n1. */
            const char *shape = getenv("PACKETSHARK_SHAPE");

            if (!shape || strcmp(shape, "portrait") == 0) {
                recorder_part(true);
            }
            if (!shape || strcmp(shape, "landscape") == 0) {
                shot_orientation = "landscape";
                use_display(POS_ROTATION_90);
                recorder_part(false);
            }
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (recorder): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "cost") == 0) {
            int r;

            for (r = 0; r < 5; r++) {
                cost_once();
            }
            return 0;
        }
        if (only && strcmp(only, "stay") == 0) {
            stay_journey();
            shot_orientation = "landscape";
            use_display(POS_ROTATION_90);
            stay_journey();
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (stay): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "live") == 0) {
            live_journey();
            shot_orientation = "landscape";
            use_display(POS_ROTATION_90);
            live_journey();
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (live): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "names") == 0) {
            names_journey();
            shot_orientation = "landscape";
            use_display(POS_ROTATION_90);
            names_journey();
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (names): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "ref") == 0) {
            ref_journey();
            shot_orientation = "landscape";
            use_display(POS_ROTATION_90);
            ref_journey();
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (ref): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "mirror") == 0) {
            mirror_journey();
            shot_orientation = "landscape";
            use_display(POS_ROTATION_90);
            mirror_journey();
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (mirror): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "turn") == 0) {
            /* A turn of the display while packets are in memory, both shapes. */
            turn_journey();
            shot_orientation = "landscape";
            use_display(POS_ROTATION_90);
            turn_journey();
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (turn): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "journey") == 0) {
            /* The capture's journey alone (START to DISCARD), both shapes,
             * and a turn of the display during one. */
            capture_journey();
            turn_journey();
            shot_orientation = "landscape";
            use_display(POS_ROTATION_90);
            capture_journey();
            turn_journey();
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (journey): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "air") == 0) {
            air_journey();
            shot_orientation = "landscape";
            use_display(POS_ROTATION_90);
            air_journey();
            printf("packetshark_app_test (air): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && (strcmp(only, "m12") == 0 || strcmp(only, "r4") == 0 || strcmp(only, "keys") == 0)) {
            /* The network overview (m12), R4's navigation (r4), or the
             * keys and shapes (keys: m7_m9) alone, as PORT touched them;
             * PACKETSHARK_SHAPE as for n1. */
            const char *shape = getenv("PACKETSHARK_SHAPE");
            void (*part_fn)(bool) = strcmp(only, "m12") == 0 ? m12 : strcmp(only, "r4") == 0 ? r4 : m7_m9;

            if (!shape || strcmp(shape, "portrait") == 0) {
                part_fn(true);
            }
            if (!shape || strcmp(shape, "landscape") == 0) {
                shot_orientation = "landscape";
                use_display(POS_ROTATION_90);
                part_fn(false);
            }
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (%s): %d checks, %d failed\n", only, checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "back") == 0) {
            /* H6: the wide back slab's reach, and the tall shape as it was. */
            back_reach(true);
            shot_orientation = "landscape";
            use_display(POS_ROTATION_90);
            back_reach(false);
            printf("packetshark_app_test (back): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
        if (only && strcmp(only, "n1") == 0) {
            /* PACKETSHARK_SHAPE=portrait or landscape: that shape alone. */
            const char *shape = getenv("PACKETSHARK_SHAPE");

            if (!shape || strcmp(shape, "portrait") == 0) {
                n1(true);
            }
            if (!shape || strcmp(shape, "landscape") == 0) {
                shot_orientation = "landscape";
                use_display(POS_ROTATION_90);
                n1(false);
            }
            snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
            if (system(cmd) != 0) {
                printf("note: could not remove %s\n", root);
            }
            printf("packetshark_app_test (n1): %d checks, %d failed\n", checks, failed);
            return failed ? 1 : 0;
        }
    }
    setup_screens();
    wifi_screens();
    capture_journey();
    turn_journey();
    stay_journey();
    mirror_journey();
    live_journey();
    names_journey();
    air_journey();
    remote_control();
    remote_request();
    m4_live(true);
    m5_m6(true);
    m7_m9(true);
    back_reach(true);
    m12(true);
    r4(true);
    r5(true);
    port_part(true);
    port_cost();
    flows_part(true);
    flows_cost();
    evidence_part(true);
    recorder_part(true);
    n1(true);
    faults();
    setenv("POCKETOS_CAPTURE_HELPER", helper, 1);
    shot_orientation = "landscape";
    use_display(POS_ROTATION_90);
    setup_screens();
    wifi_screens();
    capture_journey();
    turn_journey();
    stay_journey();
    mirror_journey();
    live_journey();
    names_journey();
    request_shape();
    m4_live(false);
    m5_m6(false);
    m7_m9(false);
    back_reach(false);
    m12(false);
    r4(false);
    r5(false);
    port_part(false);
    port_cost();
    flows_part(false);
    flows_cost();
    evidence_part(false);
    recorder_part(false);
    n1(false);
    shot_orientation = "portrait";
    use_display(POS_ROTATION_0);
    cycles();

    snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, captures_dir);
    if (system(cmd) != 0) {
        printf("note: could not remove %s\n", root);
    }
    printf("packetshark_app_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
