/*
 * Settings in the running app, under a real LVGL pointer device and the one
 * key stream: what a finger and a keyboard actually reach, and what the app
 * then sends.
 *
 * The shell and netd are not here, so this file plays both. shell_ipc's
 * shell_ipc_call_timeout() is implemented below over a scripted netd that
 * records every call and its parameters (and a sysd that, when asked to,
 * answers system.status with a battery reading); the shell's entry points (app.h:
 * brightness, rotation, appearance, text size, volume, the keyboard light,
 * Power & Sleep, the time zone, the overlay, the header's title) are
 * implemented over variables that keep what was set, as the shell's store
 * does. That is what lets the test assert the part that matters most: which
 * request carried a passphrase, and that no other one did.
 *
 * The app is hosted the way the shell hosts it (a header, then a padded
 * body), on the reference panel with its 30 px rounded corners, and the
 * keyboard's sheet takes its height off the content area when the app asks
 * for it, as the shell's does. Section 1 walks the list of categories and
 * every page's way back (DS §52); 18 lays every page out at every text size
 * both ways up, and 19 on lay the Wi-Fi pages out in portrait and in
 * landscape (DS 21, 22) and turn the display under the open app.
 *
 * Needs LVGL, so it is built by ui/shell/CMakeLists.txt beside the shell
 * (host builds only) and run by tests/settings_shell_test.sh.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "app.h"
#include "brightness.h"
#include "power_policy.h"
#include "tz_zones.h"
#include "volume.h"
#include "pocketui.h"
#include "pocketui_audit.h"
#include "pos_keyboard.h"
#include "shell_ipc.h"
#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
#include "src/libs/lodepng/lodepng.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PANEL_W 568
#define PANEL_H 1232
#define PANEL_CORNER 30 /* the corner squares of the unit's panel (DS 21.1) */
/* Where the shell's content area starts for this app in the display's
 * orientation (ui/shell/chrome.h, DS sections 30 and 36), so the frame built
 * here is the one shell.c builds: the top edge, since no chrome reserves a
 * row there any more. */
#define STATUS_H chrome_height(chrome_resolve(app_settings.chrome, pocketui_display_geometry()->width > pocketui_display_geometry()->height, false))
/* Rows measured under the retired bars - 56 px in portrait (v0.0.10), 32 in
 * landscape (DS section 30) - moved up with the frame's top, which is the
 * top edge since the bar went (DS section 36): nothing else about those
 * places changed. */
#define V010_ROW(y) ((y) - 56 + STATUS_H)
#define V010_LROW(y) ((y) - 32 + STATUS_H)
#define PASS "correct horse 9"

extern const struct pocketos_app app_settings;
struct settings_app;
void settings_poll_companion(struct settings_app *a);

static int failed;
static int checks;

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

/* ---- the scripted netd ---------------------------------------------------- */

#define CALLS_MAX 128
static struct {
    char method[32];
    char params[512];
} calls[CALLS_MAX];
static int call_count;
static int netd_down;
static const char *g_status;
static const char *g_networks;
static const char *g_connect_error;
/* sysd's system.status, for Power & Sleep's battery; NULL: sysd does not answer. */
static const char *g_sysd_status;
/* ---- the scripted gatewayd and sysd (Companion, ADR-019 amendment 2) ------------ *
 *
 * gatewayd: g_gw_up 0 is a gatewayd that is not running (it is off by
 * default). It holds up to four phones - two paired, two that may come to
 * pair - each with its scopes, and one pairing window whose state the test
 * moves as a phone would (open, a phone at the door, a phone waiting for the
 * decision). Every changing request is recorded with its parameters, and
 * g_gw_error makes the next one be refused with those words.
 *
 * sysd: companion.status, set_enabled and set_password, as services/sysd
 * answers them. A change is "running" for the first status read after it
 * and done (or failed with g_sys_fail) at the second, so the page is seen in
 * both states. Turning the gateway on brings the scripted gatewayd up. */
#define GW_KEY_A "0a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f60718293a4b5c6d7e8f9"
#define GW_KEY_B "ffeeddccbbaa99887766554433221100ffeeddccbbaa99887766554433221100"
#define GW_KEY_C "c0c1c2c3c4c5c6c7c8c9cacbcccdcecfd0d1d2d3d4d5d6d7d8d9dadbdcdddedf"
#define GW_KEY_D "d00dfeed11223344556677889900aabbccddeeff00112233445566778899aabb"
#define GW_DEVICE "3f2a91c40b7ed115a2b3c4d5e6f708192a3b4c5d6e7f8091a2b3c4d5e6f70819"
/* What gatewayd's pair_begin gives: about 150 characters, as on a unit. */
#define GW_TOKEN "Q2hlY2tUaGVUb2tlbjEyMw"
#define GW_URI "doors-pair:1?h=192.168.10.171&p=47231&fp=PyqRxAt-0RWqu8zd7v8AESIzRFVmd4iZqrvM3e7_ABE&t=" GW_TOKEN \
               "&n=Doors-aa90"
#define GW_PHONES 4
static const char *const gw_scope_names[6] = { "status", "mesh_read", "mesh_send", "capture_view", "capture_control",
                                               "vision" };
static struct {
    const char *key;
    const char *name;
    unsigned scopes; /* bits in gw_scope_names' order */
    int connected;
    int paired;
    double wall;
} g_gw_phone[GW_PHONES];
static int g_gw_up;
static int g_gw_miss;               /* this many gatewayd calls from now are not answered */
static const char *g_gw_closed;     /* why it does not listen; NULL: it listens */
static const char *g_gw_error;      /* the next changing request is refused with this */
static const char *g_gw_pair_state; /* NULL: no window; "open", "candidate", "waiting" */
static int g_gw_cand = 2;           /* who is at the door: a phone's index */
static const char *g_gw_pair_closed;
static int g_gw_left_ms = 120000;

static struct {
    int up;
    int installed;
    int enabled;
    int password;
    const char *ssh;
    const char *action; /* the running or last job */
    const char *state;  /* idle, running, done, failed */
    const char *error;
    int running_reads;  /* status reads still to answer "running" */
} g_sys;
static const char *g_sys_refuse; /* set_enabled and set_password are refused with this message */
static const char *g_sys_fail;   /* the next job fails with this word */

static void gw_reset(void)
{
    static const char *const names[GW_PHONES] = { "Flip8", "A phone with a rather long name!", "Pixel 8", "Stranger" };
    static const char *const keys[GW_PHONES] = { GW_KEY_A, GW_KEY_B, GW_KEY_C, GW_KEY_D };
    int i;

    for (i = 0; i < GW_PHONES; i++) {
        g_gw_phone[i].key = keys[i];
        g_gw_phone[i].name = names[i];
        g_gw_phone[i].scopes = i == 1 ? (1u | 32u) : 1u; /* the second shown Vision */
        g_gw_phone[i].connected = i == 0;
        g_gw_phone[i].paired = i < 2;
        /* 2026-11-24 12:00 UTC for the first; the second paired with no clock */
        g_gw_phone[i].wall = i == 0 ? 1795521600.0 : 0;
    }
    g_gw_up = 1;
    g_gw_miss = 0;
    g_gw_closed = NULL;
    g_gw_error = NULL;
    g_gw_pair_state = NULL;
    g_gw_pair_closed = NULL;
    g_gw_left_ms = 120000;
    g_gw_cand = 2;
    g_sys.up = 1;
    g_sys.installed = 1;
    g_sys.enabled = 1;
    g_sys.password = 1;
    g_sys.ssh = "hardened";
    g_sys.action = NULL;
    g_sys.state = "idle";
    g_sys.error = NULL;
    g_sys.running_reads = 0;
    g_sys_refuse = NULL;
    g_sys_fail = NULL;
}

static cJSON *gw_scopes_json(unsigned s)
{
    cJSON *a = cJSON_CreateArray();
    int i;

    for (i = 0; i < 6; i++) {
        if (s & (1u << i)) {
            cJSON_AddItemToArray(a, cJSON_CreateString(gw_scope_names[i]));
        }
    }
    return a;
}

static unsigned gw_scopes_from(const cJSON *list)
{
    const cJSON *el;
    unsigned s = 0;
    int i;

    cJSON_ArrayForEach(el, list) {
        for (i = 0; i < 6; i++) {
            if (cJSON_IsString(el) && strcmp(el->valuestring, gw_scope_names[i]) == 0) {
                s |= 1u << i;
            }
        }
    }
    return s;
}

static int gw_paired_count(void)
{
    int i, n = 0;

    for (i = 0; i < GW_PHONES; i++) {
        n += g_gw_phone[i].paired;
    }
    return n;
}

static cJSON *gw_status(void)
{
    cJSON *r = cJSON_CreateObject();
    const char *why = g_gw_closed;

    if (!why && gw_paired_count() == 0 && !g_gw_pair_state) {
        why = "no_clients";
    }
    cJSON_AddBoolToObject(r, "listening", why == NULL);
    if (!why) {
        cJSON_AddStringToObject(r, "address", "192.168.10.171");
        cJSON_AddNumberToObject(r, "port", 47231);
    } else {
        cJSON_AddStringToObject(r, "closed", why);
    }
    cJSON_AddStringToObject(r, "device_id", GW_DEVICE);
    cJSON_AddBoolToObject(r, "pairing", g_gw_pair_state != NULL);
    if (g_gw_pair_state) {
        cJSON *p = cJSON_AddObjectToObject(r, "pair");

        cJSON_AddStringToObject(p, "state", g_gw_pair_state);
        cJSON_AddNumberToObject(p, "left_ms", g_gw_left_ms);
        if (strcmp(g_gw_pair_state, "waiting") == 0) {
            cJSON *c = cJSON_AddObjectToObject(p, "candidate");

            cJSON_AddStringToObject(c, "name", g_gw_phone[g_gw_cand].name);
            cJSON_AddStringToObject(c, "fingerprint", g_gw_phone[g_gw_cand].key);
        }
    } else if (g_gw_pair_closed) {
        cJSON_AddStringToObject(r, "pair_closed", g_gw_pair_closed);
    }
    return r;
}

static cJSON *gw_clients(void)
{
    cJSON *r = cJSON_CreateObject();
    cJSON *a = cJSON_AddArrayToObject(r, "clients");
    int i;

    for (i = 0; i < GW_PHONES; i++) {
        cJSON *o;

        if (!g_gw_phone[i].paired) {
            continue;
        }
        o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "fingerprint", g_gw_phone[i].key);
        cJSON_AddStringToObject(o, "name", g_gw_phone[i].name);
        cJSON_AddItemToObject(o, "scopes", gw_scopes_json(g_gw_phone[i].scopes));
        cJSON_AddNumberToObject(o, "paired_wall_s", g_gw_phone[i].wall);
        cJSON_AddBoolToObject(o, "connected", g_gw_phone[i].connected);
        cJSON_AddItemToArray(a, o);
    }
    cJSON_AddNumberToObject(r, "max", 8);
    return r;
}

static int gw_phone_by(const cJSON *params)
{
    const cJSON *who = cJSON_GetObjectItemCaseSensitive(params, "client");
    int i;

    for (i = 0; cJSON_IsString(who) && i < GW_PHONES; i++) {
        if (g_gw_phone[i].paired && strcmp(g_gw_phone[i].key, who->valuestring) == 0) {
            return i;
        }
    }
    return -1;
}

static void record_call(const char *method, const cJSON *params)
{
    char *text;

    if (call_count >= CALLS_MAX) {
        return;
    }
    text = params ? cJSON_PrintUnformatted(params) : NULL;
    snprintf(calls[call_count].method, sizeof(calls[0].method), "%s", method);
    snprintf(calls[call_count].params, sizeof(calls[0].params), "%s", text ? text : "null");
    free(text);
    call_count++;
}

static cJSON *fake_gatewayd(const char *method, cJSON *params, char *err, size_t errlen)
{
    int i;

    if (strcmp(method, "gateway.status") != 0 && strcmp(method, "gateway.clients") != 0) {
        record_call(method, params);
    }
    if (!g_gw_up) {
        snprintf(err, errlen, "gatewayd is not answering (No such file or directory)");
        return NULL;
    }
    if (g_gw_miss > 0) {
        g_gw_miss--;
        snprintf(err, errlen, "timed out");
        return NULL;
    }
    if (strcmp(method, "gateway.status") == 0) {
        return gw_status();
    }
    if (strcmp(method, "gateway.clients") == 0) {
        return gw_clients();
    }
    if (g_gw_error) {
        snprintf(err, errlen, "%s", g_gw_error);
        g_gw_error = NULL;
        return NULL;
    }
    if (strcmp(method, "gateway.pair_begin") == 0) {
        cJSON *r = cJSON_CreateObject();

        g_gw_pair_state = "open";
        g_gw_pair_closed = NULL;
        g_gw_left_ms = 120000;
        cJSON_AddStringToObject(r, "uri", GW_URI);
        cJSON_AddNumberToObject(r, "expires_in_ms", 120000);
        return r;
    }
    if (strcmp(method, "gateway.pair_cancel") == 0) {
        if (g_gw_pair_state) {
            g_gw_pair_closed = "cancelled";
        }
        g_gw_pair_state = NULL;
        return cJSON_CreateObject();
    }
    if (strcmp(method, "gateway.pair_decide") == 0) {
        cJSON *r;
        int allow = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(params, "allow"));

        if (!g_gw_pair_state || strcmp(g_gw_pair_state, "waiting") != 0) {
            snprintf(err, errlen, "no candidate is waiting");
            return NULL;
        }
        {
            const cJSON *fp = cJSON_GetObjectItemCaseSensitive(params, "fingerprint");

            if (fp && (!cJSON_IsString(fp) || strcmp(fp->valuestring, g_gw_phone[g_gw_cand].key) != 0)) {
                snprintf(err, errlen, "not the phone that was confirmed");
                return NULL;
            }
        }
        if (allow) {
            g_gw_phone[g_gw_cand].paired = 1;
            g_gw_phone[g_gw_cand].scopes = gw_scopes_from(cJSON_GetObjectItemCaseSensitive(params, "scopes"));
        }
        g_gw_pair_state = NULL;
        g_gw_pair_closed = allow ? "paired" : "refused";
        r = cJSON_CreateObject();
        cJSON_AddBoolToObject(r, "paired", allow);
        return r;
    }
    if (strcmp(method, "gateway.set_scopes") == 0 && (i = gw_phone_by(params)) >= 0) {
        cJSON *r = cJSON_CreateObject();

        g_gw_phone[i].scopes = gw_scopes_from(cJSON_GetObjectItemCaseSensitive(params, "scopes"));
        cJSON_AddItemToObject(r, "scopes", gw_scopes_json(g_gw_phone[i].scopes));
        return r;
    }
    if (strcmp(method, "gateway.revoke") == 0 && (i = gw_phone_by(params)) >= 0) {
        g_gw_phone[i].paired = 0;
        return cJSON_CreateObject();
    }
    snprintf(err, errlen, "invalid params");
    return NULL;
}

static void sys_finish(void)
{
    if (g_sys_fail) {
        g_sys.state = "failed";
        g_sys.error = g_sys_fail;
        g_sys_fail = NULL;
        return;
    }
    if (strcmp(g_sys.action, "enable") == 0) {
        g_sys.enabled = 1;
        g_gw_up = 1;
    } else if (strcmp(g_sys.action, "disable") == 0) {
        g_sys.enabled = 0;
        g_gw_up = 0;
    } else {
        g_sys.password = 1;
    }
    if (g_sys.ssh && strcmp(g_sys.ssh, "open") == 0 && strcmp(g_sys.action, "disable") != 0) {
        g_sys.ssh = "hardened"; /* sysd hardens SSH before either */
    }
    g_sys.state = "done";
    g_sys.error = NULL;
}

static cJSON *fake_sysd_companion(const char *method, cJSON *params, char *err, size_t errlen)
{
    cJSON *r;

    if (strcmp(method, "companion.status") != 0) {
        record_call(method, params);
    }
    if (!g_sys.up) {
        snprintf(err, errlen, "sysd is not answering");
        return NULL;
    }
    if (strcmp(method, "companion.status") == 0) {
        if (strcmp(g_sys.state, "running") == 0) {
            if (g_sys.running_reads > 0) {
                g_sys.running_reads--;
            } else {
                sys_finish();
            }
        }
        r = cJSON_CreateObject();
        cJSON_AddBoolToObject(r, "installed", g_sys.installed);
        cJSON_AddBoolToObject(r, "enabled", g_sys.enabled);
        cJSON_AddBoolToObject(r, "running", g_gw_up);
        cJSON_AddBoolToObject(r, "password_set", g_sys.password);
        cJSON_AddStringToObject(r, "ssh", g_sys.ssh);
        cJSON_AddStringToObject(r, "state", g_sys.state);
        if (g_sys.action) {
            cJSON_AddStringToObject(r, "action", g_sys.action);
        }
        if (g_sys.error) {
            cJSON_AddStringToObject(r, "error", g_sys.error);
            cJSON_AddStringToObject(r, "message", "see the log");
        }
        return r;
    }
    if (g_sys_refuse) {
        snprintf(err, errlen, "%s", g_sys_refuse);
        return NULL;
    }
    if (strcmp(method, "companion.set_enabled") == 0) {
        g_sys.action = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(params, "enabled")) ? "enable" : "disable";
    } else if (strcmp(method, "companion.set_password") == 0) {
        g_sys.action = "password";
    } else {
        snprintf(err, errlen, "unknown method %s", method);
        return NULL;
    }
    g_sys.state = "running";
    g_sys.error = NULL;
    g_sys.running_reads = 1;
    r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "state", "running");
    return r;
}

static void calls_reset(void)
{
    call_count = 0;
}

static int called(const char *method, const char *params)
{
    int i;

    for (i = 0; i < call_count; i++) {
        if (strcmp(calls[i].method, method) == 0 && (!params || strcmp(calls[i].params, params) == 0)) {
            return 1;
        }
    }
    return 0;
}

static int count_called(const char *method)
{
    int i, n = 0;

    for (i = 0; i < call_count; i++) {
        n += strcmp(calls[i].method, method) == 0;
    }
    return n;
}

cJSON *shell_ipc_call_timeout(const char *service, const char *method, cJSON *params, int timeout_ms,
                              char *err, size_t errlen)
{
    const char *reply = NULL;

    (void)timeout_ms;
    if (err && errlen) {
        err[0] = '\0';
    }
    if (strcmp(service, "sysd") == 0 && strcmp(method, "system.status") == 0 && g_sysd_status) {
        cJSON_Delete(params);
        return cJSON_Parse(g_sysd_status);
    }
    if (strcmp(service, "gatewayd") == 0 || (strcmp(service, "sysd") == 0 && strncmp(method, "companion.", 10) == 0)) {
        cJSON *r = strcmp(service, "gatewayd") == 0 ? fake_gatewayd(method, params, err, errlen)
                                                    : fake_sysd_companion(method, params, err, errlen);

        cJSON_Delete(params);
        return r;
    }
    if (strcmp(service, "netd") != 0) {
        cJSON_Delete(params);
        return NULL;
    }
    if (call_count < CALLS_MAX) {
        char *text = params ? cJSON_PrintUnformatted(params) : NULL;

        snprintf(calls[call_count].method, sizeof(calls[0].method), "%s", method);
        snprintf(calls[call_count].params, sizeof(calls[0].params), "%s", text ? text : "null");
        free(text);
        call_count++;
    }
    cJSON_Delete(params);
    if (netd_down) {
        return NULL;
    }
    if (strcmp(method, "wifi.status") == 0 || strcmp(method, "wifi.set_enabled") == 0 ||
        strcmp(method, "wifi.disconnect") == 0) {
        reply = g_status;
    } else if (strcmp(method, "wifi.networks") == 0) {
        reply = g_networks;
    } else if (strcmp(method, "wifi.scan") == 0) {
        reply = "{\"scanning\":true}";
    } else if (strcmp(method, "wifi.connect") == 0) {
        if (g_connect_error) {
            snprintf(err, errlen, "%s", g_connect_error);
            return NULL;
        }
        reply = "{\"accepted\":true}";
    } else if (strcmp(method, "wifi.forget") == 0) {
        reply = "{\"forgotten\":true,\"persisted\":true,\"saved_count\":0}";
    }
    return reply ? cJSON_Parse(reply) : NULL;
}

cJSON *shell_ipc_call(const char *service, const char *method, cJSON *params, char *err, size_t errlen)
{
    return shell_ipc_call_timeout(service, method, params, 0, err, errlen);
}

void shell_ipc_shutdown(void) { }

/* ---- the shell's side of app.h ------------------------------------------------ */

static int g_bright = 60;
static int g_bright_sets;
static int kb_shown;
static void (*kb_done)(void *user);
static void *kb_user;

int pocketos_shell_brightness_get(void)
{
    return g_bright;
}

int pocketos_shell_brightness_set(int percent)
{
    if (g_bright < 0) {
        return -1;
    }
    g_bright_sets++;
    g_bright = brightness_clamp_percent(percent);
    return g_bright;
}

static char g_theme_set[32];
static char g_mode_set[16];

/* The shell's appearance entry point, over the real theme engine so the
 * styles on screen really change. */
int pocketos_shell_set_appearance(const char *theme_id, const char *mode_name)
{
    char why[128];

    snprintf(g_theme_set, sizeof(g_theme_set), "%s", theme_id ? theme_id : "");
    snprintf(g_mode_set, sizeof(g_mode_set), "%s", mode_name ? mode_name : "");
    return pos_theme_apply(theme_id, mode_name, why, sizeof(why)) < 0 ? -1 : 0;
}

/* The shell's text size, as the shell applies it: the theme engine's
 * selection, which refills the shared styles (DS §46). */
static int g_text_size_sets;

enum pos_text_size pocketos_shell_text_size(void)
{
    return pos_theme_current_text_size();
}

int pocketos_shell_set_text_size(enum pos_text_size size)
{
    g_text_size_sets++;
    return pos_theme_select_text_size(size);
}

/* The shell's orientation, over a variable: stored mode, this run, the next. */
static struct pocketos_orientation g_orient = {
    .mode = POCKETOS_ROTATION_AUTOMATIC,
    .mode_valid = true,
    .keyboard = POCKETOS_KEYBOARD_UNKNOWN,
};
static int g_rot_sets;
static int g_rot_last = -1;

void pocketos_shell_orientation(struct pocketos_orientation *out)
{
    *out = g_orient;
}

int pocketos_shell_set_rotation_mode(enum pocketos_rotation_mode mode)
{
    g_rot_sets++;
    g_rot_last = (int)mode;
    g_orient.mode = mode;
    g_orient.mode_valid = true;
    g_orient.next_landscape = mode == POCKETOS_ROTATION_LANDSCAPE ||
                              (mode == POCKETOS_ROTATION_AUTOMATIC && g_orient.keyboard == POCKETOS_KEYBOARD_PRESENT);
    g_orient.applying = g_orient.next_landscape != g_orient.landscape;
    return 0;
}

/* Whether a button is drawn as the accented (primary) one: its fill is the
 * primary role's accent_primary rather than the secondary role's surface. */
static int role_on(lv_obj_t *obj, enum pos_style_role role)
{
    lv_color_t accent = lv_color_hex(pos_theme_rgb(POS_COLOR_ACCENT_PRIMARY));
    lv_color_t fill;

    if (!obj || role != POS_STYLE_BUTTON_PRIMARY) {
        return 0;
    }
    fill = lv_obj_get_style_bg_color(obj, LV_PART_MAIN);
    return lv_color_eq(fill, accent);
}

/* The shell's clock reading (app.h): -1 is a clock that is not set. */
static int64_t g_day = -1;

int64_t pocketos_shell_system_day(void) { return g_day; }

/* The header's title, as the shell would show it ("" for the app's name). */
static char g_title[64];

void pocketos_shell_set_title(const char *title)
{
    snprintf(g_title, sizeof(g_title), "%s", title ? title : "");
}

/* Volume and mute, the shell's (volume.h): the same range and step. */
static int g_volume = 60;
static int g_muted;
static int g_vol_available = 1;

int pocketos_shell_volume_get(void) { return g_volume; }
int pocketos_shell_volume_muted(void) { return g_muted; }
int pocketos_shell_volume_effective(void) { return g_muted ? 0 : g_volume; }
int pocketos_shell_volume_available(void) { return g_vol_available; }

int pocketos_shell_volume_set(int percent)
{
    if (percent < VOLUME_MIN_PCT || percent > VOLUME_MAX_PCT || percent % VOLUME_STEP_PCT) {
        return -1;
    }
    g_volume = percent;
    return 0;
}

int pocketos_shell_volume_set_muted(int muted)
{
    if (muted != 0 && muted != 1) {
        return -1;
    }
    g_muted = muted;
    return 0;
}

/* The keyboard base's light: -1 is a board without one. */
static int g_light;

int pocketos_shell_keyboard_light(void) { return g_light; }

int pocketos_shell_set_keyboard_light(int percent)
{
    if (g_light < 0 || percent < 0 || percent > 100 || percent % 10) {
        return -1;
    }
    g_light = percent;
    return percent;
}

/* Power & Sleep, refusing what the shell refuses (power_policy.h). */
static int g_screen_off;
static int g_lock_after;
static int g_lock_start = 1;

int pocketos_shell_screen_off_after(void) { return g_screen_off; }
int pocketos_shell_lock_after(void) { return g_lock_after; }
int pocketos_shell_lock_at_start(void) { return g_lock_start; }

int pocketos_shell_set_screen_off_after(int seconds)
{
    if (power_option_index(POWER_TIMER_SCREEN, seconds) < 0) {
        return -1;
    }
    g_screen_off = seconds;
    return 0;
}

int pocketos_shell_set_lock_after(int seconds)
{
    if (power_option_index(POWER_TIMER_LOCK, seconds) < 0) {
        return -1;
    }
    g_lock_after = seconds;
    return 0;
}

int pocketos_shell_set_lock_at_start(int on)
{
    if (on != 0 && on != 1) {
        return -1;
    }
    g_lock_start = on;
    return 0;
}

/* The time zone, by name, refusing a name tz_zones.h does not have. */
static char g_tz[64] = "UTC";
static int g_tz_sets;

const char *pocketos_shell_timezone(void) { return g_tz; }

int pocketos_shell_set_timezone(const char *id)
{
    if (!tz_zone_find(id)) {
        return -1;
    }
    g_tz_sets++;
    snprintf(g_tz, sizeof(g_tz), "%s", id);
    return 0;
}

/* The developer overlay. */
static int g_overlay;
static int g_overlay_sets;

int pocketos_shell_debug_overlay(void) { return g_overlay; }

int pocketos_shell_set_debug_overlay(int on)
{
    if (on != 0 && on != 1) {
        return -1;
    }
    g_overlay_sets++;
    g_overlay = on;
    return 0;
}
void pocketos_shell_set_status_hint(const char *text) { (void)text; }
void pocketos_shell_go_home(void) { }
int pocketos_shell_reduced_motion(void) { return 0; }

/* What Settings asked the shell to open in its place (DS §47: System). */
static char g_opened[32];
static int g_open_count;

int pocketos_shell_open_app(const char *id)
{
    g_open_count++;
    snprintf(g_opened, sizeof(g_opened), "%s", id ? id : "");
    return id && strcmp(id, "system") == 0 ? 0 : -1;
}
const char *pocketos_shell_radio_state(void) { return NULL; }

/* The keyboard as the shell has it: one sheet at the foot of the screen, and
 * the content area, where the app's body lives, losing the sheet's height
 * while it is up (shell.c). Done is called by the test (kb_done). */
static lv_obj_t *g_content;
static lv_obj_t *g_keyboard;

static void content_size(void)
{
    const struct pos_display_geometry *g = pocketui_display_geometry();

    lv_obj_set_size(g_content, g->width, g->height - STATUS_H - (kb_shown ? POS_KB_H : 0));
    lv_obj_set_pos(g_content, 0, STATUS_H);
}

void pocketos_shell_keyboard_show(enum pocketos_kb_return ret, void (*on_done)(void *user), void *user)
{
    (void)ret;
    kb_shown = 1;
    kb_done = on_done;
    kb_user = user;
    content_size();
    pos_keyboard_show(g_keyboard);
}

void pocketos_shell_keyboard_hide(void)
{
    kb_shown = 0;
    kb_done = NULL;
    pos_keyboard_hide(g_keyboard);
    content_size();
}

int pocketos_shell_keyboard_visible(void) { return kb_shown; }

/* brightness.c is not linked; the clamp is the one piece the stub needs. */
int brightness_clamp_percent(int pct)
{
    return pct < BRIGHTNESS_MIN_PCT ? BRIGHTNESS_MIN_PCT : pct > BRIGHTNESS_MAX_PCT ? BRIGHTNESS_MAX_PCT : pct;
}

/* ---- display, finger, keys ------------------------------------------------------ */

static uint8_t draw_buf[PANEL_H * 40 * 4]; /* the long side, either way up */
static lv_display_t *disp;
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

static lv_obj_t *app_body;
static void *app_priv;

static lv_obj_t *find_visible(lv_obj_t *obj, const char *text)
{
    uint32_t i;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *t = lv_label_get_text(obj);

        if (t && strcmp(t, text) == 0) {
            return obj;
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *hit = find_visible(lv_obj_get_child(obj, i), text);

        if (hit) {
            return hit;
        }
    }
    return NULL;
}

static lv_obj_t *find_containing(lv_obj_t *obj, const char *text)
{
    uint32_t i;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *t = lv_label_get_text(obj);

        if (t && strstr(t, text)) {
            return obj;
        }
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *hit = find_containing(lv_obj_get_child(obj, i), text);

        if (hit) {
            return hit;
        }
    }
    return NULL;
}

static int shows(const char *text)
{
    return find_visible(app_body, text) != NULL;
}

/* The clickable ancestor a finger on this label would hit. */
static lv_obj_t *target_of(const char *text)
{
    lv_obj_t *o = find_visible(app_body, text);

    while (o && !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) {
        o = lv_obj_get_parent(o);
    }
    return o;
}

static void tap(const char *text)
{
    lv_obj_t *obj = target_of(text);
    lv_area_t a;

    if (!obj) {
        printf("FAIL tap on \"%s\": not on screen\n", text);
        failed++;
        checks++;
        return;
    }
    lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);
    lv_obj_update_layout(obj);
    lv_obj_get_coords(obj, &a);
    finger_point.x = a.x1 + lv_area_get_width(&a) / 2;
    finger_point.y = a.y1 + lv_area_get_height(&a) / 2;
    if (getenv("SETTINGS_TEST_DEBUG")) {
        lv_obj_t *hit = lv_indev_search_obj(lv_screen_active(), &finger_point);

        printf("     tap \"%s\" at %d,%d (%d..%d x %d..%d) hits %s\n", text, (int)finger_point.x,
               (int)finger_point.y, (int)a.x1, (int)a.x2, (int)a.y1, (int)a.y2,
               hit == obj ? "it" : "something else");
    }
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(60);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(60);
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

static const char *focused_text(void)
{
    lv_obj_t *f = pos_input_focused();

    return f && lv_obj_check_type(f, &lv_textarea_class) ? lv_textarea_get_text(f) : NULL;
}

static void tick(void)
{
    app_settings.tick(app_priv);
    pump(60);
}

/* ---- Companion helpers: screenshots, a row's switch, the QR code ------------------------ *
 *
 * $SETTINGS_SHOTS_DIR: one PNG per Companion screen this test reaches, from
 * the same fixtures every run, so the images are reproducible. The shell's
 * header is not in them: the shell is not here. */
static const char *shots_dir;

static void shot(const char *name)
{
#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
    char path[512];
    lv_draw_buf_t *snap;
    unsigned char *rgb;
    uint32_t y;

    if (!shots_dir) {
        return;
    }
    pump(120);
    snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!snap) {
        check("a screenshot could be taken", 0);
        return;
    }
    rgb = malloc((size_t)snap->header.w * snap->header.h * 3);
    if (rgb) {
        for (y = 0; y < snap->header.h; y++) {
            const unsigned char *src = (const unsigned char *)snap->data + (size_t)y * snap->header.stride;
            unsigned char *dst = rgb + (size_t)y * snap->header.w * 3;
            uint32_t x;

            /* LVGL keeps RGB888 as B,G,R; PNG wants R,G,B. */
            for (x = 0; x < snap->header.w; x++) {
                dst[x * 3 + 0] = src[x * 3 + 2];
                dst[x * 3 + 1] = src[x * 3 + 1];
                dst[x * 3 + 2] = src[x * 3 + 0];
            }
        }
        snprintf(path, sizeof(path), "%s/%s.png", shots_dir, name);
        if (lodepng_encode24_file(path, rgb, snap->header.w, snap->header.h) != 0) {
            check("a screenshot could be written", 0);
        }
        free(rgb);
    }
    lv_draw_buf_destroy(snap);
#else
    (void)name;
#endif
}

/* The switch on the right of the row whose title is `title`: the row is the
 * title's column's parent, and the switch its last child. */
static lv_obj_t *switch_of(const char *title)
{
    lv_obj_t *lb = find_visible(app_body, title);
    lv_obj_t *row = lb ? lv_obj_get_parent(lv_obj_get_parent(lb)) : NULL;

    return row && lv_obj_get_child_count(row) > 0 ? lv_obj_get_child(row, -1) : NULL;
}

static const char *switch_text(const char *title)
{
    lv_obj_t *b = switch_of(title);

    return b && lv_obj_get_child_count(b) > 0 ? lv_label_get_text(lv_obj_get_child(b, 0)) : "";
}

static void tap_obj(const char *what, lv_obj_t *obj)
{
    lv_area_t a;

    if (!obj) {
        printf("FAIL tap on %s: not on screen\n", what);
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

static void tap_switch(const char *title)
{
    tap_obj(title, switch_of(title));
}

/* A QR code is on screen, drawn: a visible lv_qrcode whose canvas has a
 * size. */
static lv_obj_t *find_qr(lv_obj_t *obj)
{
    uint32_t i;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_qrcode_class)) {
        return obj;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *hit = find_qr(lv_obj_get_child(obj, i));

        if (hit) {
            return hit;
        }
    }
    return NULL;
}

static int qr_shown(void)
{
    lv_obj_t *qr = find_qr(app_body);
    lv_draw_buf_t *buf = qr ? lv_canvas_get_draw_buf(qr) : NULL;

    return qr && buf && buf->header.w >= 45 * 2 && buf->header.w == buf->header.h;
}

/* Every recorded request that carries the device password is the one
 * companion.set_password, and there is exactly one. */
static int password_only_in_set_password(const char *pw)
{
    int i, n = 0;

    for (i = 0; i < call_count; i++) {
        if (strstr(calls[i].params, pw)) {
            if (strcmp(calls[i].method, "companion.set_password") != 0) {
                return 0;
            }
            n++;
        }
    }
    return n == 1;
}

/* Every visible clickable object is a finger's size (DS §7, 64 px). */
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

/* No request other than wifi.connect carries the passphrase. */
static int passphrase_only_in_connect(void)
{
    int i;

    for (i = 0; i < call_count; i++) {
        if (strstr(calls[i].params, PASS) && strcmp(calls[i].method, "wifi.connect") != 0) {
            return 0;
        }
    }
    return 1;
}

/* ---- fixtures ---------------------------------------------------------------------- */

#define STATUS_OFF "{\"available\":true,\"enabled\":false,\"state\":\"off\",\"reason\":null,\"scanning\":false,\"store\":\"ok\"}"
#define STATUS_DISC "{\"available\":true,\"enabled\":true,\"state\":\"disconnected\",\"reason\":null,\"scanning\":false,\"store\":\"ok\"}"
#define STATUS_CONN "{\"available\":true,\"enabled\":true,\"state\":\"connected\",\"reason\":null,\"ssid\":\"Home\"," \
                    "\"ipv4\":\"192.168.1.20\",\"signal_bars\":4,\"scanning\":false,\"store\":\"ok\"}"
#define NETS "{\"scanning\":false,\"age_s\":2,\"hidden_count\":1,\"networks\":[" \
    "{\"ssid\":\"Home\",\"ssid_hex\":\"486f6d65\",\"signal_bars\":4,\"security\":\"wpa2\",\"supported\":true,\"needs_passphrase\":true,\"saved\":true,\"connected\":false}," \
    "{\"ssid\":\"Guest\",\"ssid_hex\":\"4775657374\",\"signal_bars\":3,\"security\":\"open\",\"supported\":true,\"needs_passphrase\":false,\"saved\":false,\"connected\":false}," \
    "{\"ssid\":\"W3\",\"ssid_hex\":\"5733\",\"signal_bars\":2,\"security\":\"wpa3\",\"supported\":false,\"needs_passphrase\":true,\"saved\":false,\"connected\":false}," \
    "{\"ssid\":\"New\",\"ssid_hex\":\"4e6577\",\"signal_bars\":1,\"security\":\"wpa2\",\"supported\":true,\"needs_passphrase\":true,\"saved\":false,\"connected\":false}]}"
#define NETS_CONN "{\"scanning\":false,\"age_s\":2,\"hidden_count\":0,\"networks\":[" \
    "{\"ssid\":\"Home\",\"ssid_hex\":\"486f6d65\",\"signal_bars\":4,\"security\":\"wpa2\",\"supported\":true,\"needs_passphrase\":true,\"saved\":true,\"connected\":true}]}"
/* A full list: twelve networks, one with the longest SSID there is (32 bytes
 * of wide capitals) and one nearly as long, so the list is longer than any
 * screen and its names are longer than any row. */
#define LONG_SSID "ABCDEFGHIJKLMNOPQRSTUVWXYZ-12345"
#define LONG_SSID2 "Kjellerstua-5G-extender-2nd-flr"
#define NET_WPA2(name, hex, bars) \
    "{\"ssid\":\"" name "\",\"ssid_hex\":\"" hex "\",\"signal_bars\":" #bars ",\"security\":\"wpa2\",\"supported\":true," \
    "\"needs_passphrase\":true,\"saved\":false,\"connected\":false}"
#define NETS_MANY "{\"scanning\":false,\"age_s\":2,\"hidden_count\":1,\"networks\":[" \
    "{\"ssid\":\"Home\",\"ssid_hex\":\"486f6d65\",\"signal_bars\":4,\"security\":\"wpa2\",\"supported\":true,\"needs_passphrase\":true,\"saved\":true,\"connected\":true}," \
    NET_WPA2(LONG_SSID, "4142434445464748494a4b4c4d4e4f505152535455565758595a2d3132333435", 4) "," \
    NET_WPA2(LONG_SSID2, "4b6a656c6c6572737475612d35472d657874656e6465722d326e642d666c72", 3) "," \
    "{\"ssid\":\"Guest\",\"ssid_hex\":\"4775657374\",\"signal_bars\":3,\"security\":\"open\",\"supported\":true,\"needs_passphrase\":false,\"saved\":false,\"connected\":false}," \
    "{\"ssid\":\"W3\",\"ssid_hex\":\"5733\",\"signal_bars\":2,\"security\":\"wpa3\",\"supported\":false,\"needs_passphrase\":true,\"saved\":false,\"connected\":false}," \
    NET_WPA2("New", "4e6577", 2) "," NET_WPA2("Net 7", "4e65742037", 2) "," NET_WPA2("Net 8", "4e65742038", 2) "," \
    NET_WPA2("Net 9", "4e65742039", 1) "," NET_WPA2("Net 10", "4e6574203130", 1) "," \
    NET_WPA2("Net 11", "4e6574203131", 1) "," NET_WPA2("Net 12", "4e6574203132", 1) "]}"
/* The longest refusal netd gives a join (services/netd), which wraps in
 * Outdoor type across a landscape field. */
#define LONG_REFUSAL "network not in the last scan; scan again, or pass hidden=true"

/* The shell's own frame (ui/shell/shell.c, app_open): a header row, then a
 * body that grows into what is left, padded the same way. */
static lv_obj_t *app_root;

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
    lv_obj_set_style_pad_row(app_body, POCKETUI_PAD, 0);
    lv_obj_add_flag(app_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(app_body, LV_DIR_VER);
    app_priv = app_settings.create(app_body);
    pump(80);
}

/* The shell's app_close(): hide the keyboard, destroy, delete the root. */
static void app_stop(void)
{
    pocketos_shell_keyboard_hide();
    app_settings.destroy(app_priv);
    app_priv = NULL;
    lv_obj_delete(app_root);
    app_root = NULL;
    app_body = NULL;
    pump(20);
}

/* The display the shell would open: the reference panel with corner squares
 * of `corner` px, turned to `rotation`, the geometry handed to PocketUI and
 * the content area below the status bar sized to it, less the keyboard's
 * sheet when that is up. Called with the app open, it is the body changing
 * shape under a running app. */
static void use_display(enum pos_rotation rotation, int32_t corner)
{
    struct pos_panel panel = {
        .width = PANEL_W,
        .height = PANEL_H,
        .corners = { corner, corner, corner, corner },
    };
    struct pos_display_geometry g;

    pos_display_geometry_init(&g, &panel, rotation);
    pocketui_set_display_geometry(&g);
    /* The lifted finger's last point could be off the turned display, which
     * LVGL warns about on every read. */
    finger_point.x = 0;
    finger_point.y = 0;
    lv_display_set_resolution(disp, g.width, g.height);
    content_size();
    pump(60);
}

/* ---- layout: where things are, in either orientation ---------------------------------- */

/* NULL-safe, so that a layout that lost an object fails its checks and the
 * run goes on, rather than stopping in an LVGL assert that never returns. */
static void area_of(lv_obj_t *obj, lv_area_t *a)
{
    if (!obj) {
        lv_area_set(a, 0, 0, -1, -1);
        return;
    }
    lv_obj_update_layout(obj);
    lv_obj_get_coords(obj, a);
}

static int within(const lv_area_t *in, const lv_area_t *out)
{
    return in->x1 >= out->x1 && in->x2 <= out->x2 && in->y1 >= out->y1 && in->y2 <= out->y2;
}

static int overlaps(const lv_area_t *a, const lv_area_t *b)
{
    return a->x1 <= b->x2 && b->x1 <= a->x2 && a->y1 <= b->y2 && b->y1 <= a->y2;
}

/* On the display and outside every rounded corner's square (pos_display.h). */
static int is_safe(const lv_area_t *a)
{
    return pos_display_rect_is_safe(pocketui_display_geometry(), a->x1, a->y1, a->x2, a->y2);
}

/* Where the app may put anything: the body's content box. */
static void body_box(lv_area_t *b)
{
    lv_obj_update_layout(app_body);
    lv_obj_get_content_coords(app_body, b);
}

/* How far the foot corner squares reach above the body's foot. */
static int32_t foot_inset(void)
{
    const struct pos_display_geometry *g = pocketui_display_geometry();
    lv_area_t b;

    body_box(&b);
    return LV_MAX(0, b.y2 - (g->height - LV_MAX(g->corners.bottom_left, g->corners.bottom_right)) + 1);
}

static void check_rect(const char *what, lv_obj_t *obj, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    lv_area_t a;

    checks++;
    area_of(obj, &a);
    if (!obj || a.x1 != x1 || a.y1 != y1 || a.x2 != x2 || a.y2 != y2) {
        failed++;
        printf("FAIL %s: is %d..%d x %d..%d, want %d..%d x %d..%d\n", what, (int)a.x1, (int)a.x2, (int)a.y1,
               (int)a.y2, (int)x1, (int)x2, (int)y1, (int)y2);
    } else {
        printf("ok   %s\n", what);
    }
}

/* The app's frame and the box that scrolls the screen on show inside it. */
static lv_obj_t *frame_obj(void)
{
    return app_body && lv_obj_get_child_count(app_body) ? lv_obj_get_child(app_body, 0) : NULL;
}

static lv_obj_t *screen_obj(void)
{
    lv_obj_t *f = frame_obj();

    return f && lv_obj_get_child_count(f) ? lv_obj_get_child(f, 0) : NULL;
}

/* The nearest ancestor that scrolls: what a finger drags to bring obj into
 * view, and what clips it. */
static lv_obj_t *scroller_of(lv_obj_t *obj)
{
    lv_obj_t *p = obj ? lv_obj_get_parent(obj) : NULL;

    while (p && !lv_obj_has_flag(p, LV_OBJ_FLAG_SCROLLABLE)) {
        p = lv_obj_get_parent(p);
    }
    return p;
}

/* Every visible thing a finger can press: clickable, with a handler. */
static int collect_targets(lv_obj_t *obj, lv_obj_t **out, int n, int max)
{
    uint32_t i;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return n;
    }
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) && lv_obj_get_event_count(obj) > 0 && n < max) {
        out[n++] = obj;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n = collect_targets(lv_obj_get_child(obj, i), out, n, max);
    }
    return n;
}

static int count_objects(lv_obj_t *obj)
{
    uint32_t i;
    int n = 1;

    for (i = 0; obj && i < lv_obj_get_child_count(obj); i++) {
        n += count_objects(lv_obj_get_child(obj, i));
    }
    return n;
}

/* Every visible label drawn whole across: inside its parent's width, so no
 * text runs past the box that holds it. Across only: the height is the
 * audit's (audit_issue below). */
static int labels_fit(lv_obj_t *obj)
{
    uint32_t i;
    int bad = 0;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        lv_area_t l;
        lv_area_t p;

        /* A one-line field scrolls its own text sideways; that is its job. */
        if (lv_obj_check_type(lv_obj_get_parent(obj), &lv_textarea_class)) {
            return 0;
        }
        area_of(obj, &l);
        area_of(lv_obj_get_parent(obj), &p);
        if (l.x1 < p.x1 || l.x2 > p.x2) {
            printf("     label \"%.40s\" %d..%d outside its box %d..%d\n", lv_label_get_text(obj), (int)l.x1,
                   (int)l.x2, (int)p.x1, (int)p.x2);
            bad++;
        }
        return bad;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        bad += labels_fit(lv_obj_get_child(obj, i));
    }
    return bad;
}

/* The layout audit the device runs (shell.audit, DS §46.6), here over the
 * same layout: a two-line title in a row too short for it is cut at its top
 * and foot, which labels_fit never measured - unit B found "Screen off
 * after" so at Large in portrait while this test passed. Truncation with
 * "..." is an app's own rule for a one-line label and is only listed. */
static void audit_issue(const struct pocketui_audit_issue *is, void *user)
{
    int *bad = user;

    printf("     audit: %s %s \"%s\" (%d,%d-%d,%d) other %s \"%s\" (%d,%d-%d,%d)\n",
           pocketui_audit_kind_name(is->kind), is->path, is->text, (int)is->area.x1, (int)is->area.y1,
           (int)is->area.x2, (int)is->area.y2, is->other_path, is->other_text, (int)is->other.x1,
           (int)is->other.y1, (int)is->other.x2, (int)is->other.y2);
    if (is->kind != POCKETUI_AUDIT_TRUNCATED) {
        (*bad)++;
    }
}

/* The screen on show, checked whole: every box that scrolls lies in the body
 * and the safe area, so nothing scrolled is ever drawn into a rounded corner
 * or under the keyboard; every target is a finger's size, on no other target,
 * and can be brought wholly into view inside its scroller; every label fits
 * its box; and the body itself never scrolls (the app scrolls inside it). */
static void check_screen(const char *what)
{
    static lv_obj_t *t[96];
    char msg[200];
    lv_area_t box;
    lv_area_t sheet;
    int n;
    int i;
    int j;
    int small = 0;
    int overlap = 0;
    int unreachable = 0;
    int unsafe = 0;

    body_box(&box);
    area_of(g_keyboard, &sheet);
    n = collect_targets(screen_obj(), t, 0, 96);
    snprintf(msg, sizeof(msg), "%s: has targets", what);
    check(msg, n > 0);
    for (i = 0; i < n; i++) {
        lv_obj_t *s = scroller_of(t[i]);
        lv_area_t a;
        lv_area_t sa;

        area_of(t[i], &a);
        if (lv_area_get_height(&a) < POCKETUI_TOUCH_MIN || lv_area_get_width(&a) < POCKETUI_TOUCH_MIN) {
            printf("     small target %dx%d\n", (int)lv_area_get_width(&a), (int)lv_area_get_height(&a));
            small++;
        }
        for (j = i + 1; j < n; j++) {
            lv_area_t b;

            area_of(t[j], &b);
            /* a row holds no other target; a field's wrapper is not one */
            if (overlaps(&a, &b)) {
                printf("     targets overlap: %d..%d x %d..%d and %d..%d x %d..%d\n", (int)a.x1, (int)a.x2,
                       (int)a.y1, (int)a.y2, (int)b.x1, (int)b.x2, (int)b.y1, (int)b.y2);
                overlap++;
            }
        }
        area_of(s, &sa);
        if (!s || !within(&sa, &box) || !is_safe(&sa) || (kb_shown && overlaps(&sa, &sheet))) {
            printf("     scroller %d..%d x %d..%d not inside the body %d..%d x %d..%d and the safe area\n",
                   (int)sa.x1, (int)sa.x2, (int)sa.y1, (int)sa.y2, (int)box.x1, (int)box.x2, (int)box.y1,
                   (int)box.y2);
            unsafe++;
        }
    }
    for (i = 0; i < n; i++) {
        lv_obj_t *s = scroller_of(t[i]);
        lv_area_t a;
        lv_area_t sa;
        int32_t sy = lv_obj_get_scroll_y(s);

        lv_obj_scroll_to_view_recursive(t[i], LV_ANIM_OFF);
        area_of(t[i], &a);
        area_of(s, &sa);
        if (!within(&a, &sa)) {
            printf("     target %d..%d x %d..%d cannot be scrolled wholly into %d..%d x %d..%d\n", (int)a.x1,
                   (int)a.x2, (int)a.y1, (int)a.y2, (int)sa.x1, (int)sa.x2, (int)sa.y1, (int)sa.y2);
            unreachable++;
        }
        lv_obj_scroll_to_y(s, sy, LV_ANIM_OFF);
    }
    pump(20);
    snprintf(msg, sizeof(msg), "%s: every target is at least 64 x 64 px", what);
    check(msg, small == 0);
    snprintf(msg, sizeof(msg), "%s: no target lies on another", what);
    check(msg, overlap == 0);
    snprintf(msg, sizeof(msg), "%s: everything scrolls inside the body, the safe area and clear of the keyboard",
             what);
    check(msg, unsafe == 0);
    snprintf(msg, sizeof(msg), "%s: every target can be scrolled wholly into view", what);
    check(msg, unreachable == 0);
    snprintf(msg, sizeof(msg), "%s: every label fits its box", what);
    check(msg, labels_fit(screen_obj()) == 0);
    {
        int bad = 0;

        lv_obj_update_layout(app_body);
        pocketui_audit(app_body, audit_issue, &bad, NULL);
        snprintf(msg, sizeof(msg), "%s: the audit finds nothing clipped, overlapping or without a size", what);
        check(msg, bad == 0);
    }
    snprintf(msg, sizeof(msg), "%s: the body itself does not scroll", what);
    check(msg, lv_obj_get_scroll_top(app_body) <= 0 && lv_obj_get_scroll_bottom(app_body) <= 0);
}

/* Whether obj is wholly on show: inside its scroller's box as it is scrolled
 * now, and inside the body. */
static int in_view(lv_obj_t *obj)
{
    lv_area_t a;
    lv_area_t s;
    lv_area_t b;

    if (!obj) {
        return 0;
    }
    area_of(obj, &a);
    area_of(scroller_of(obj), &s);
    body_box(&b);
    return lv_area_get_height(&a) > 0 && within(&a, &s) && within(&a, &b);
}

/* A finger drawn dy pixels across obj in small moves, the way a scroll
 * reaches LVGL from the panel, then time for the scroll to come to rest. */
static void drag(lv_obj_t *obj, int32_t dy)
{
    lv_area_t a;
    int32_t y0;
    int step;

    if (!obj) {
        return;
    }
    area_of(obj, &a);
    finger_point.x = a.x1 + lv_area_get_width(&a) / 2;
    y0 = a.y1 + lv_area_get_height(&a) / 2;
    finger_point.y = y0;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(60);
    for (step = 1; step <= 20; step++) {
        finger_point.y = y0 + dy * step / 20;
        pump(20);
    }
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(1500);
}

/* ---- every screen, laid out ------------------------------------------------------------- */

/* The panel holding the label with this text. */
static lv_obj_t *panel_of(const char *text)
{
    lv_obj_t *o = find_visible(app_body, text);

    while (o && lv_obj_get_parent(o) && !lv_obj_has_flag(lv_obj_get_parent(o), LV_OBJ_FLAG_SCROLLABLE)) {
        if (lv_obj_get_style_border_width(o, LV_PART_MAIN) > 0) {
            return o;
        }
        o = lv_obj_get_parent(o);
    }
    return o;
}

/* Fingers drag the scroller holding obj until obj is wholly in view. */
static int scroll_to(lv_obj_t *obj, int32_t dy)
{
    int i;

    for (i = 0; i < 12 && obj && !in_view(obj); i++) {
        lv_area_t a;
        lv_area_t s;
        lv_area_t b;
        int32_t need;

        /* Toward the target and no further than it needs, at most |dy|: a
         * full-length fling at a target just past the edge throws the page
         * to its end and past it, and back again on the next try. "In view"
         * is inside the scroller and the body's content box (in_view), so
         * the distance is to the edge of both; the 24 px margin clears
         * LVGL's scroll threshold. dy is the drag for a target below. */
        area_of(obj, &a);
        area_of(scroller_of(obj), &s);
        body_box(&b);
        s.y1 = LV_MAX(s.y1, b.y1);
        s.y2 = LV_MIN(s.y2, b.y2);
        need = (a.y1 < s.y1 ? s.y1 - a.y1 : a.y2 - s.y2) + 24;
        if (need > LV_ABS(dy)) {
            need = LV_ABS(dy);
        }
        if (getenv("SETTINGS_TEST_DEBUG")) {
            printf("     scroll_to: target %d..%d, scroller %d..%d, scroll_y %d, drag %d\n", (int)a.y1,
                   (int)a.y2, (int)s.y1, (int)s.y2, (int)lv_obj_get_scroll_y(scroller_of(obj)), (int)need);
        }
        drag(scroller_of(obj), (a.y1 < s.y1) == (dy < 0) ? need : -need);
    }
    return in_view(obj);
}

/* How much of obj is on show in its scroller, in pixels of height. */
static int32_t shown_h(lv_obj_t *obj)
{
    lv_area_t a;
    lv_area_t s;
    int32_t y1;
    int32_t y2;

    area_of(obj, &a);
    area_of(scroller_of(obj), &s);
    y1 = LV_MAX(a.y1, s.y1);
    y2 = LV_MIN(a.y2, s.y2);
    return obj && y2 >= y1 ? y2 - y1 + 1 : 0;
}

static void open_sheet(const char *row)
{
    tap(row);
}

/* A sheet without a field: its actions reachable, beside the text when wide
 * and under it when tall. */
static void check_plain_sheet(const char *what, const char *row, const char *first_action, int wide)
{
    char msg[200];
    lv_area_t t;
    lv_area_t b;

    open_sheet(row);
    snprintf(msg, sizeof(msg), "%s: opens without the keyboard", what);
    check(msg, shows(first_action) && !kb_shown && focused_text() == NULL);
    check_screen(what);
    area_of(find_visible(app_body, "NETWORK"), &t);
    area_of(target_of(first_action), &b);
    snprintf(msg, sizeof(msg), "%s: %s is %s the network's name", what, first_action, wide ? "beside" : "below");
    check(msg, wide ? b.x1 > t.x2 && b.y1 < t.y2 + 64 : b.y1 > t.y2 && b.x1 == t.x1);
    snprintf(msg, sizeof(msg), "%s: the whole sheet is in view without scrolling", what);
    check(msg, in_view(target_of(first_action)) && in_view(find_visible(app_body, "NETWORK")));
}

/* ---- the hierarchy (DS §52) ------------------------------------------------------------ */

#define CATEGORY_COUNT 10
static const char *const categories[CATEGORY_COUNT] = { "Display", "Appearance", "Sound", "Keyboard",
                                                        "Power & Sleep", "Time & Region", "Network", "Companion",
                                                        "System", "Developer" };

/* Objects inside the page that scroll on their own: anything but the page
 * itself whose content does not fit it. A text field scrolls its own text
 * sideways; that is a field's job, not a nested scroll region. */
static int nested_scrollers(lv_obj_t *obj, lv_obj_t *page)
{
    uint32_t i;
    int n = 0;

    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) || lv_obj_check_type(obj, &lv_textarea_class)) {
        return 0;
    }
    if (obj != page && lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE) &&
        (lv_obj_get_scroll_top(obj) > 0 || lv_obj_get_scroll_bottom(obj) > 0 || lv_obj_get_scroll_left(obj) > 0 ||
         lv_obj_get_scroll_right(obj) > 0)) {
        lv_area_t a;

        area_of(obj, &a);
        printf("     nested scroller %d..%d x %d..%d (bottom %d)\n", (int)a.x1, (int)a.x2, (int)a.y1, (int)a.y2,
               (int)lv_obj_get_scroll_bottom(obj));
        n++;
    }
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        n += nested_scrollers(lv_obj_get_child(obj, i), page);
    }
    return n;
}

/* How far the page reaches past its box: 0 when it fits without scrolling. */
static int32_t page_overflow(void)
{
    lv_obj_t *s = screen_obj();

    if (!s) {
        return -1;
    }
    lv_obj_update_layout(s);
    return LV_MAX(0, lv_obj_get_scroll_top(s)) + LV_MAX(0, lv_obj_get_scroll_bottom(s));
}

/* The page on show, checked whole (check_screen), and the rule of DS §52.2:
 * nothing in it scrolls but the page. */
static void check_page(const char *what)
{
    char msg[200];

    check_screen(what);
    snprintf(msg, sizeof(msg), "%s: nothing inside the page scrolls on its own", what);
    check(msg, nested_scrollers(screen_obj(), screen_obj()) == 0);
}

/* Back (app.h `back`) until the list of categories, as many times as it
 * takes, never more than three. Returns how many steps it took. */
static int back_to_root(void)
{
    int n = 0;

    while (n < 4 && app_settings.back(app_priv)) {
        pump(40);
        n++;
    }
    return n;
}

static void open_category(const char *name)
{
    back_to_root();
    tap(name);
    pump(40);
}

/* ---- every page, both ways up, every text size ---------------------------------------- */

static const struct {
    const char *category;  /* tapped on the list; NULL for the list itself */
    const char *then;      /* tapped on that page, for a page one level further */
    const char *mark;      /* a label the page shows */
    int list;              /* a list that is allowed to be longer than the screen */
} pages[] = {
    { NULL, NULL, "Developer", 0 },
    { "Display", NULL, "BRIGHTNESS", 0 },
    { "Appearance", NULL, "DISPLAY MODE", 1 }, /* seventh theme: scroll in landscape */
    { "Sound", NULL, "VOLUME", 0 },
    { "Keyboard", NULL, "KEYBOARD BASE", 0 },
    { "Power & Sleep", NULL, "WHAT EACH ONE DOES", 0 },
    { "Time & Region", NULL, "CHANGE TIME ZONE", 0 },
    { "Time & Region", "CHANGE TIME ZONE", "CHOOSE A TIME ZONE", 1 },
    { "Network", NULL, "WI-FI", 1 },
    /* Companion holds the paired list, as long as it is; its three pages
     * one level further scroll as lists do at the larger sizes. */
    { "Companion", NULL, "PAIRED PHONES", 1 },
    { "Companion", "Flip8", "WHAT IT MAY DO", 1 },
    { "Companion", "PAIR A PHONE", "PAIRING CODE", 1 },
    { "Companion", "CHANGE PASSWORD", "DEVICE PASSWORD", 1 },
    { "Developer", NULL, "DEBUG OVERLAY", 0 },
};
#define PAGE_CASES (sizeof(pages) / sizeof(pages[0]))

static const char *size_name(enum pos_text_size s)
{
    return s == POS_TEXT_SIZE_LARGE ? "Large" : s == POS_TEXT_SIZE_MEDIUM ? "Medium" : "Small";
}

/* Every page at one text size in one orientation: laid out whole (targets,
 * labels, the safe area), nothing scrolling inside it, and - except the two
 * lists, which are as long as what they list - short enough not to scroll at
 * all, at every text size, either way up. */
static void check_pages(enum pos_rotation rotation, enum pos_text_size size)
{
    const char *orient = rotation == POS_ROTATION_270 ? "landscape" : "portrait";
    char what[160];
    size_t k;

    pos_theme_select_text_size(size);
    use_display(rotation, PANEL_CORNER);
    /* Companion on, with a password and two phones (section 17b). */
    gw_reset();
    /* A current reading, so Power & Sleep is measured with every battery
     * value filled in: the longest status word, volts, signed amps. */
    g_sysd_status = "{\"power\":{\"source\":\"battery\",\"battery\":{\"present\":true,"
                    "\"capacity_percent\":null,\"status\":\"not_charging\",\"voltage_v\":3.787,"
                    "\"current_a\":-0.57,\"reading\":\"ok\",\"age_s\":12}}}";
    app_start();
    tick();
    for (k = 0; k < PAGE_CASES; k++) {
        int32_t over;

        if (pages[k].category) {
            open_category(pages[k].category);
        } else {
            back_to_root();
        }
        if (pages[k].then) {
            tap(pages[k].then);
        }
        tick();
        snprintf(what, sizeof(what), "[%s %s] %s%s%s", orient, size_name(size),
                 pages[k].category ? pages[k].category : "the list", pages[k].then ? " > " : "",
                 pages[k].then ? pages[k].then : "");
        check(what, shows(pages[k].mark));
        check_page(what);
        over = page_overflow();
        printf("     %s scrolls %d px\n", what, (int)over);
        if (!pages[k].list) {
            char msg[200];

            snprintf(msg, sizeof(msg), "%s: fits without scrolling", what);
            check(msg, over == 0);
        }
        if (pages[k].category && strcmp(pages[k].category, "Power & Sleep") == 0) {
            char msg[200];
            int wide = rotation == POS_ROTATION_270;
            int five = shows("Status: Not charging") && shows("Voltage: 3.79 V") &&
                       shows("Current: -0.57 A (out of the battery)") && shows("Level: Unknown") &&
                       shows("Updated: 12 s ago");
            int two = shows("Not charging \xc2\xb7 3.79 V \xc2\xb7 -0.57 A") &&
                      shows("Level unknown \xc2\xb7 updated 12 s ago");

            snprintf(msg, sizeof(msg), "%s: the battery in %s", what,
                     wide ? "two lines, not five" : "five lines, not two");
            check(msg, wide ? two && !five : five && !two);
        }
    }
    app_stop();
    g_sysd_status = NULL;
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
}

/* ---- Wi-Fi in one display and one mode ----------------------------------------------- */

/* The Network page with a long list, scrolled by a finger; the passphrase
 * sheet above the keyboard with a short passphrase refused and a long refusal
 * from netd; and the sheets without a field. What was the v0.0.10 main
 * screen's Wi-Fi panel, on its own page now. */
static void check_orientation(const char *name, enum pos_rotation rotation, int32_t corner, const char *mode)
{
    char what[160];
    char why[128];
    int wide = rotation == POS_ROTATION_270;
    lv_area_t box;
    lv_area_t w;
    lv_area_t a;
    lv_area_t b;
    lv_area_t d;
    lv_obj_t *field;
    lv_obj_t *caption;

    use_display(rotation, corner);
    pos_theme_apply(NULL, mode, why, sizeof(why));
    netd_down = 0;
    g_connect_error = NULL;
    g_status = STATUS_CONN;
    g_networks = NETS_MANY;
    g_bright = 60;
    app_start();
    tick();

    /* ---- the list of categories */
    body_box(&box);
    /* The panels the two rows are in (a row carries a divider, so panel_of
     * would stop at the row). */
    area_of(target_of("Display") ? lv_obj_get_parent(target_of("Display")) : NULL, &a);
    area_of(target_of("Network") ? lv_obj_get_parent(target_of("Network")) : NULL, &b);
    snprintf(what, sizeof(what), "[%s] list: the second panel is %s the first", name, wide ? "beside" : "below");
    check(what, wide ? b.x1 > a.x2 && b.y1 == a.y1 && b.x1 - a.x2 - 1 == 22 : b.y1 > a.y2 && b.x1 == a.x1 && b.x2 == a.x2);
    if (wide && !(b.x1 > a.x2 && b.y1 == a.y1 && b.x1 - a.x2 - 1 == 22)) {
        printf("     first %d..%d x %d..%d, second %d..%d x %d..%d\n", (int)a.x1, (int)a.x2, (int)a.y1, (int)a.y2,
               (int)b.x1, (int)b.x2, (int)b.y1, (int)b.y2);
    }
    snprintf(what, sizeof(what), "[%s] list: every category is on show without scrolling", name);
    {
        int all = 1;
        int i;

        for (i = 0; i < CATEGORY_COUNT; i++) {
            all &= in_view(target_of(categories[i]));
        }
        check(what, all);
    }
    snprintf(what, sizeof(what), "[%s] list", name);
    check_page(what);

    /* ---- Network */
    tap("Network");
    body_box(&box);
    area_of(panel_of("WI-FI"), &w);
    snprintf(what, sizeof(what), "[%s] network: Wi-Fi's panel across the body", name);
    check(what, w.x1 == box.x1 && w.x2 == box.x2);
    area_of(screen_obj(), &a);
    snprintf(what, sizeof(what), "[%s] network: the page scrolls, to the foot less the corners", name);
    check(what, scroller_of(panel_of("WI-FI")) == screen_obj() && a.y1 == box.y1 && a.y2 == box.y2 - foot_inset() &&
                    a.x1 == box.x1 && a.x2 == box.x2);
    snprintf(what, sizeof(what), "[%s] network", name);
    check_page(what);

    /* long names: cut short inside their rows, never onto a badge */
    area_of(target_of("Home"), &a);
    area_of(find_visible(app_body, "CONNECTED"), &b);
    area_of(find_visible(app_body, "Home"), &d);
    snprintf(what, sizeof(what), "[%s] network: the connected row's name and badge are apart, both in the row", name);
    check(what, within(&b, &a) && within(&d, &a) && d.x2 < b.x1);
    area_of(target_of(LONG_SSID), &a);
    area_of(find_visible(app_body, LONG_SSID), &b);
    snprintf(what, sizeof(what), "[%s] network: the longest SSID stays inside its row", name);
    check(what, within(&b, &a) && lv_area_get_height(&a) == POCKETUI_ROW_H + 8);
    snprintf(what, sizeof(what), "[%s] network: a finger scrolls the page to the last network", name);
    check(what, scroll_to(target_of("Net 12"), wide ? -250 : -500));
    snprintf(what, sizeof(what), "[%s] network: the body itself did not scroll", name);
    check(what, lv_obj_get_scroll_top(app_body) <= 0);
    snprintf(what, sizeof(what), "[%s] network, scrolled", name);
    check_page(what);
    tick();

    /* ---- the passphrase sheet above the keyboard */
    open_sheet("New");
    field = pos_input_focused();
    snprintf(what, sizeof(what), "[%s] sheet: opens with the keyboard up and the field focused", name);
    check(what, kb_shown && focused_text() != NULL && shows("JOIN"));
    pump(60);
    snprintf(what, sizeof(what), "[%s] sheet: the field is in view above the keyboard", name);
    check(what, in_view(field));
    area_of(field, &a);
    area_of(find_visible(app_body, "New"), &b);
    if (wide) {
        snprintf(what, sizeof(what), "[%s] sheet: beside the network's name, which is in view too", name);
        check(what, a.x1 > b.x2 && in_view(find_visible(app_body, "New")) && in_view(find_visible(app_body, "NETWORK")));
    } else {
        snprintf(what, sizeof(what), "[%s] sheet: below the network's name", name);
        check(what, a.y1 > b.y2);
    }
    snprintf(what, sizeof(what), "[%s] sheet: the field is no narrower than in portrait", name);
    check(what, lv_area_get_width(&a) >= 484);
    snprintf(what, sizeof(what), "[%s] sheet above the keyboard", name);
    check_page(what);

    type("short");
    if (kb_done) {
        kb_done(kb_user);
        pump(60);
    }
    caption = find_visible(app_body, "At least 8 characters");
    area_of(caption, &b);
    area_of(field, &a);
    snprintf(what, sizeof(what), "[%s] sheet: a refused passphrase's caption is read whole above the keyboard", name);
    check(what, caption && in_view(caption) && b.y1 > a.y2);
    snprintf(what, sizeof(what), "[%s] sheet: with the field in view, still focused", name);
    check(what, in_view(field) && pos_input_focused() == field && kb_shown);

    g_connect_error = LONG_REFUSAL;
    type("\b\b\b\b\b" PASS);
    if (kb_done) {
        kb_done(kb_user);
        pump(60);
    }
    g_connect_error = NULL;
    caption = find_visible(app_body, LONG_REFUSAL);
    snprintf(what, sizeof(what), "[%s] sheet: netd's longest refusal is read whole above the keyboard", name);
    check(what, caption && in_view(caption));
    snprintf(what, sizeof(what), "[%s] sheet: and the field stays in view with it, still holding the passphrase",
             name);
    check(what, in_view(field) && shown_h(field) == POCKETUI_ROW_H && focused_text() &&
                    strcmp(focused_text(), PASS) == 0);
    snprintf(what, sizeof(what), "[%s] sheet with an error above the keyboard", name);
    check_page(what);
    tap("CANCEL");
    snprintf(what, sizeof(what), "[%s] sheet: CANCEL is reachable and goes back to Network", name);
    check(what, !shows("JOIN") && !kb_shown && shows("WI-FI"));

    /* ---- the sheets without a field */
    snprintf(what, sizeof(what), "[%s] connected sheet", name);
    check_plain_sheet(what, "Home", "CANCEL", wide);
    netd_down = 1;
    tap("FORGET");
    netd_down = 0;
    snprintf(what, sizeof(what), "[%s] connected sheet: a failure is shown in view", name);
    check(what, in_view(find_visible(app_body, "Wi-Fi did not answer")) && shows("DISCONNECT"));
    snprintf(what, sizeof(what), "[%s] connected sheet with a failure", name);
    check_page(what);
    tap("CANCEL");
    snprintf(what, sizeof(what), "[%s] open sheet", name);
    check_plain_sheet(what, "Guest", "CANCEL", wide);
    tap("CANCEL");
    snprintf(what, sizeof(what), "[%s] unsupported sheet", name);
    check_plain_sheet(what, "W3", "BACK", wide);
    tap("BACK");
    snprintf(what, sizeof(what), "[%s] back on Network", name);
    check(what, shows("WI-FI") && !kb_shown);

    /* ---- Appearance: the last control on the page, in reach */
    open_category("Appearance");
    snprintf(what, sizeof(what), "[%s] appearance: the last control is reached", name);
    check(what, scroll_to(target_of("NIGHT"), wide ? -250 : -500));
    tap("NIGHT");
    snprintf(what, sizeof(what), "[%s] appearance: and it works there", name);
    check(what, pos_theme_current_mode() == POS_MODE_NIGHT);
    pos_theme_apply(NULL, mode, why, sizeof(why));
    if (wide) {
        lv_area_t t0;
        lv_area_t t1;

        area_of(target_of(pos_theme_at(0)->name), &t0);
        area_of(target_of(pos_theme_at(1)->name), &t1);
        snprintf(what, sizeof(what), "[%s] appearance: themes two to a line", name);
        check(what, t1.y1 == t0.y1 && t1.x1 > t0.x2);
    }
    snprintf(what, sizeof(what), "[%s] appearance", name);
    check_page(what);
    app_stop();
    pos_theme_apply(NULL, "normal", why, sizeof(why));
}

int main(void)
{
    lv_indev_t *finger;

    /* Line by line, so a run that stops says where. */
    setvbuf(stdout, NULL, _IOLBF, 0);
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
    g_keyboard = pos_keyboard_create(lv_screen_active());
    /* The unit's panel, as the shell opens it in portrait. */
    use_display(POS_ROTATION_0, PANEL_CORNER);
    shots_dir = getenv("SETTINGS_SHOTS_DIR");
    /* Companion as a unit comes: gateway installed and off, no device
     * password, SSH as an older image left it (section 17b changes it). */
    gw_reset();
    g_gw_up = 0;
    g_sys.enabled = 0;
    g_sys.password = 0;
    g_sys.ssh = "open";

    /* ---- 1. the list of categories, and where each one leads ------------------------------ */
    g_status = STATUS_CONN;
    g_networks = NETS_CONN;
    app_start();
    tick();
    {
        int all = 1;
        int i;

        for (i = 0; i < CATEGORY_COUNT; i++) {
            all &= shows(categories[i]) && target_of(categories[i]) != NULL;
        }
        check("list: the nine categories, each a target", all);
    }
    check("list: the header says Settings", strcmp(g_title, "") == 0);
    check("list: Back at the list leaves Settings (the shell goes home)", app_settings.back(app_priv) == 0);
    check("the header's back slab takes Back first (app.h back_slab_in_app)", app_settings.back_slab_in_app);
    check("list: each line says what is set: Wi-Fi", shows("Connected to Home"));
    check("list: the time zone", shows("UTC"));
    check("list: Power & Sleep", shows("Screen stays on, no automatic lock"));
    check("list: the overlay", shows("Debug overlay off"));
    check("list: sound", shows("Volume 60 %"));
    check("list: the keyboard", shows("Keyboard base unknown"));
    {
        static const char *const titles[CATEGORY_COUNT] = { "Display", "Appearance", "Sound", "Keyboard",
                                                            "Power & Sleep", "Time & Region", "Network", "Companion",
                                                            NULL, "Developer" };
        int i;

        for (i = 0; i < CATEGORY_COUNT; i++) {
            char msg[120];

            if (!titles[i]) {
                continue;
            }
            tap(categories[i]);
            snprintf(msg, sizeof(msg), "%s: opens its page, named in the header", categories[i]);
            check(msg, strcmp(g_title, titles[i]) == 0 && !shows("Time & Region"));
            snprintf(msg, sizeof(msg), "%s: Back goes to the list, one step", categories[i]);
            check(msg, app_settings.back(app_priv) == 1 && shows("Display") && shows("Developer") &&
                           strcmp(g_title, "") == 0);
            pump(20);
        }
    }
    g_open_count = 0;
    g_opened[0] = '\0';
    tap("System");
    check("System: asks the shell for the System page, once", g_open_count == 1 && strcmp(g_opened, "system") == 0);
    check("System: and Settings changed nothing else on the way", !kb_shown && shows("Display"));
    app_stop();

    /* ---- 2. netd not running ------------------------------------------------------- */
    netd_down = 1;
    app_start();
    check("netd down: the list says the service is not running", shows("Wi-Fi service is not running"));
    tap("Network");
    check("netd down: Network says so too", shows("Wi-Fi service is not running"));
    check("netd down: the switch cannot be used", disabled("OFF"));
    open_category("Display");
    check("netd down: brightness still works", shows("60 %"));
    app_stop();
    netd_down = 0;

    /* ---- 3. off, turned on -------------------------------------------------------------- */
    g_status = STATUS_OFF;
    g_networks = NETS;
    calls_reset();
    app_start();
    check("off: the list says so", shows("Wi-Fi is off"));
    check("off: the list asked netd for no networks", !called("wifi.networks", NULL));
    tap("Network");
    check("off: Network says so", shows("Wi-Fi is off"));
    check("off: switch reads OFF and is usable", shows("OFF") && !disabled("OFF"));
    check("off: no network list", !shows("Home") && !shows("SCAN"));
    check("off: netd was not asked for networks", !called("wifi.networks", NULL));
    g_status = STATUS_DISC;
    tap("OFF");
    check("tap OFF asks netd to turn Wi-Fi on", called("wifi.set_enabled", "{\"enabled\":true}"));
    tick();
    check("on: switch reads ON", shows("ON"));
    check("on: not connected", shows("Not connected"));

    /* ---- 4. the list ------------------------------------------------------------------------ */
    check("list: networks are listed", shows("Home") && shows("Guest") && shows("New") && shows("W3"));
    check("list: saved badge", shows("SAVED"));
    check("list: unsupported is marked", find_containing(app_body, "not supported") != NULL);
    check("list: hidden networks are mentioned", find_containing(app_body, "hidden") != NULL);
    check("list: every target is at least 64 px", small_targets(app_body) == 0);
    calls_reset();
    tap("SCAN");
    check("SCAN asks netd to scan", called("wifi.scan", NULL));

    /* ---- 5. a new network: passphrase, validation, join -------------------------------------- */
    calls_reset();
    tap("New");
    check("new network: a sheet with its name", shows("New") && shows("JOIN") && shows("CANCEL"));
    check("new network: the header names the sheet, one level in", strcmp(g_title, "Wi-Fi network") == 0);
    check("new network: the keyboard is asked for", kb_shown);
    check("new network: the passphrase field has focus", focused_text() != NULL);
    check("new network: every target is at least 64 px", small_targets(app_body) == 0);
    type("short");
    tap("JOIN");
    check("a short passphrase is refused before any request", !called("wifi.connect", NULL));
    check("and the field says why", find_visible(app_body, "At least 8 characters") != NULL);
    check("the field is masked", lv_textarea_get_password_mode(pos_input_focused()));
    tap("SHOW");
    check("SHOW unmasks it", !lv_textarea_get_password_mode(pos_input_focused()) && shows("HIDE"));
    tap("HIDE");
    check("HIDE masks it again", lv_textarea_get_password_mode(pos_input_focused()));
    check("focus stayed on the field through the taps", focused_text() != NULL);
    tap("CANCEL");
    check("CANCEL closes the sheet, back to Network", shows("Not connected") && !shows("JOIN") &&
                                                          strcmp(g_title, "Network") == 0);
    check("and hides the keyboard", !kb_shown);

    calls_reset();
    tap("New");
    type("typed then Back");
    check("Back on the sheet closes it as CANCEL does, back to Network",
          app_settings.back(app_priv) == 1 && shows("WI-FI") && !shows("JOIN") && !kb_shown);
    check("and nothing was sent", !called("wifi.connect", NULL));

    calls_reset();
    tap("New");
    type(PASS);
    check("the typed passphrase is in the field", focused_text() && strcmp(focused_text(), PASS) == 0);
    tap("JOIN");
    check("JOIN sends ssid_hex and the passphrase",
          called("wifi.connect", "{\"ssid_hex\":\"4e6577\",\"passphrase\":\"" PASS "\"}"));
    check("and closes the sheet", !shows("JOIN") && !kb_shown);
    check("no other request carried the passphrase", passphrase_only_in_connect());

    /* Done on the keyboard joins too */
    calls_reset();
    tap("New");
    type(PASS);
    check("keyboard Done is wired", kb_done != NULL);
    if (kb_done) {
        kb_done(kb_user);
        pump(60);
    }
    check("keyboard Done joins", called("wifi.connect", "{\"ssid_hex\":\"4e6577\",\"passphrase\":\"" PASS "\"}"));

    /* netd refusing is shown, and the sheet stays */
    calls_reset();
    g_connect_error = "passphrase must be 8..63 printable ASCII characters";
    tap("New");
    type(PASS);
    tap("JOIN");
    check("a refusal from netd is shown on the sheet",
          find_visible(app_body, "passphrase must be 8..63 printable ASCII characters") != NULL);
    check("and the sheet stays open", shows("JOIN"));
    g_connect_error = NULL;
    tap("CANCEL");

    /* ---- 6. an open network ---------------------------------------------------------------- */
    calls_reset();
    tap("Guest");
    check("open network: warns about encryption", find_containing(app_body, "not encrypted") != NULL);
    check("open network: no passphrase field", focused_text() == NULL && !kb_shown);
    tap("JOIN ANYWAY");
    check("JOIN ANYWAY sends allow_open and no passphrase",
          called("wifi.connect", "{\"ssid_hex\":\"4775657374\",\"allow_open\":true}"));

    /* ---- 7. a saved network ----------------------------------------------------------------- */
    calls_reset();
    tap("Home");
    check("saved network: join or forget", shows("JOIN") && shows("FORGET"));
    check("saved network: no keyboard", !kb_shown);
    tap("JOIN");
    check("saved network joins without a passphrase", called("wifi.connect", "{\"ssid_hex\":\"486f6d65\"}"));
    calls_reset();
    tap("Home");
    tap("FORGET");
    check("FORGET sends the exact SSID bytes", called("wifi.forget", "{\"ssid_hex\":\"486f6d65\"}"));

    /* ---- 8. unsupported ----------------------------------------------------------------------- */
    calls_reset();
    tap("W3");
    check("WPA3-only: explained", find_containing(app_body, "WPA3-only") != NULL);
    check("WPA3-only: nothing to join", !shows("JOIN") && shows("BACK"));
    tap("BACK");
    check("BACK returns", shows("Not connected"));
    check("nothing was sent for it", !called("wifi.connect", NULL));

    /* ---- 9. connected, and a failure ----------------------------------------------------------- */
    g_status = STATUS_CONN;
    g_networks = NETS_CONN;
    tick();
    tick();
    tick();
    check("connected: headline", shows("Connected to Home"));
    check("connected: address and signal", shows("192.168.1.20 \xc2\xb7 Signal 4/4"));
    check("connected: badge", shows("CONNECTED"));
    check("connected: disconnect is usable", !disabled("DISCONNECT"));
    calls_reset();
    tap("DISCONNECT");
    check("DISCONNECT asks netd", called("wifi.disconnect", NULL));
    g_status = "{\"available\":true,\"enabled\":true,\"state\":\"failed\",\"reason\":\"auth_failed\","
               "\"ssid\":\"New\",\"scanning\":false,\"store\":\"ok\"}";
    tick();
    check("a wrong passphrase is shown as such", shows("Wrong passphrase for New"));
    back_to_root();
    tick();
    check("and the list's Network line says it too", shows("Wrong passphrase for New"));

    /* ---- 10. Display: brightness ------------------------------------------------------------- */
    g_bright = 60;
    open_category("Display");
    tick();
    check("brightness shows 60 %", shows("60 %"));
    tap("+");
    check("+ raises to 70 through the shell", g_bright == 70 && shows("70 %"));
    tap("-");
    tap("-");
    check("- lowers by a step each time", g_bright == 50 && shows("50 %"));
    g_bright = 100;
    tick();
    check("at 100 the + is disabled", disabled("+") && !disabled("-"));
    g_bright = 10;
    tick();
    check("at the floor the - is disabled", disabled("-") && !disabled("+"));
    {
        int before = g_bright_sets;

        tap("-");
        check("a disabled - does nothing", g_bright_sets == before && g_bright == 10);
    }
    g_bright = -1;
    tick();
    check("no brightness control: both disabled", disabled("-") && disabled("+"));
    check("no brightness control: says so", find_containing(app_body, "no brightness control") != NULL);
    g_bright = 60;
    tick();

    /* ---- 11. Display: rotation ------------------------------------------------------------- */
    check("rotation: three modes on Display", shows("ROTATION") && shows("AUTOMATIC") && shows("PORTRAIT") &&
                                                  shows("LANDSCAPE"));
    check("rotation: Automatic with no keyboard says portrait, and why",
          find_containing(app_body, "Portrait: no keyboard detected") != NULL);
    check("rotation: Automatic is the accented mode", role_on(target_of("AUTOMATIC"), POS_STYLE_BUTTON_PRIMARY) &&
                                                         !role_on(target_of("LANDSCAPE"), POS_STYLE_BUTTON_PRIMARY));
    tap("LANDSCAPE");
    check("tapping LANDSCAPE stores the mode through the shell",
          g_rot_sets == 1 && g_rot_last == POCKETOS_ROTATION_LANDSCAPE);
    check("and says it is being applied, and that Doors opens on the launcher",
          find_containing(app_body, "Turning to landscape now. The screen goes dark for a moment and Doors opens "
                                    "on the launcher.") != NULL);
    check("and Landscape is now the accented mode", role_on(target_of("LANDSCAPE"), POS_STYLE_BUTTON_PRIMARY) &&
                                                        !role_on(target_of("AUTOMATIC"), POS_STYLE_BUTTON_PRIMARY));
    tap("AUTOMATIC");
    check("back to Automatic: nothing pending", g_rot_last == POCKETOS_ROTATION_AUTOMATIC &&
                                                    find_containing(app_body, "Turning to") == NULL);
    g_orient.keyboard = POCKETOS_KEYBOARD_PRESENT;
    g_orient.landscape = g_orient.next_landscape = true;
    tick();
    check("a shell started landscape with a keyboard says so",
          find_containing(app_body, "Landscape, because a keyboard is attached.") != NULL);
    g_orient.mode_valid = false;
    tick();
    check("a stored value that is not a mode is explained",
          find_containing(app_body, "The stored rotation was not recognised, so Automatic is used.") != NULL);
    g_orient.mode = POCKETOS_ROTATION_AUTOMATIC;
    g_orient.mode_valid = true;
    g_orient.keyboard = POCKETOS_KEYBOARD_UNKNOWN;
    g_orient.landscape = g_orient.next_landscape = g_orient.applying = false;

    /* Display: text size */
    tap("LARGE");
    check("LARGE asks the shell for the large text size", g_text_size_sets == 1 &&
                                                              pos_theme_current_text_size() == POS_TEXT_SIZE_LARGE);
    check("and it is the accented size", role_on(target_of("LARGE"), POS_STYLE_BUTTON_PRIMARY));
    tap("SMALL");
    check("SMALL back", pos_theme_current_text_size() == POS_TEXT_SIZE_SMALL);

    /* ---- 12. Appearance ------------------------------------------------------------------------ */
    open_category("Appearance");
    {
        const struct pos_theme_def *second = pos_theme_at(1);
        lv_obj_t *mark;

        check("appearance: every theme is listed", pos_theme_count() >= 2 && shows(pos_theme_at(0)->name) &&
                                                       shows(second->name));
        mark = find_visible(app_body, "SELECTED");
        check("appearance: the current theme is marked",
              mark && lv_obj_get_parent(mark) == target_of(pos_theme_current_def()->name));
        tap(second->name);
        check("tapping a theme asks the shell for it", strcmp(g_theme_set, second->id) == 0 && g_mode_set[0] == '\0');
        check("and it is live", pos_theme_current_def() == second);
        mark = find_visible(app_body, "SELECTED");
        check("and the mark moved", mark && lv_obj_get_parent(mark) == target_of(second->name));
        tap("Neon");
        check("Neon is selected through Settings", strcmp(g_theme_set, "neon") == 0 &&
              strcmp(pos_theme_current_def()->id, "neon") == 0);
        mark = find_visible(app_body, "SELECTED");
        {
            lv_obj_t *row = lv_obj_create(lv_screen_active());
            lv_obj_remove_style_all(row);
            pos_style_add(row, POS_STYLE_READING_CONTROL, 0);
            lv_obj_t *label = pocketui_label(row, "OSLO-01 / last heard", POS_STYLE_TEXT_PRIMARY);
            uint32_t fg = lv_color_to_u32(lv_obj_get_style_text_color(label, LV_PART_MAIN)) & 0xffffff;
            uint32_t bg = lv_color_to_u32(lv_obj_get_style_bg_color(row, LV_PART_MAIN)) & 0xffffff;
            check("compound reading control keeps explicit text readable", pos_contrast(fg, bg) >= 4.5);
            lv_obj_delete(row);
            const char *modes[] = { "normal", "outdoor", "night" };
            for (int mode = 0; mode < 3; mode++) {
                pos_theme_select("neon", modes[mode], NULL, 0);
                lv_obj_t *button = pocketui_button(lv_screen_active(), "PRESSED", NULL, NULL);
                lv_obj_remove_style(button, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
                lv_obj_remove_style(button, pos_style(POS_STYLE_BUTTON_PRIMARY_PRESSED), LV_STATE_PRESSED);
                pos_style_add(button, POS_STYLE_BUTTON_SECONDARY, 0);
                pos_style_add(button, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
                lv_obj_add_state(button, LV_STATE_PRESSED);
                lv_obj_update_layout(button);
                fg = lv_color_to_u32(lv_obj_get_style_text_color(button, LV_PART_MAIN)) & 0xffffff;
                bg = lv_color_to_u32(lv_obj_get_style_bg_color(button, LV_PART_MAIN)) & 0xffffff;
                check("pressed secondary action keeps readable dark labels", pos_contrast(fg, bg) >= 4.5);
                pos_style_add(button, POS_STYLE_NAV_SELECTED, 0);
                lv_obj_t *tab_label = pocketui_label(button, "ACTIVITY", POS_STYLE_NAV_LABEL_SELECTED);
                fg = lv_color_to_u32(lv_obj_get_style_text_color(tab_label, LV_PART_MAIN)) & 0xffffff;
                bg = lv_color_to_u32(lv_obj_get_style_bg_color(button, LV_PART_MAIN)) & 0xffffff;
                check("pressed selected tab keeps explicit dark labels readable", pos_contrast(fg, bg) >= 4.5);
                lv_obj_delete(button);
            }
            pos_theme_select("neon", "normal", NULL, 0);
        }
        check("Neon selection has a word label", mark && lv_obj_get_parent(mark) == target_of("Neon"));
        app_stop();
        app_start();
        open_category("Appearance");
        mark = find_visible(app_body, "SELECTED");
        check("reopened Appearance retains Neon", mark && lv_obj_get_parent(mark) == target_of("Neon"));
        tap("NIGHT");
        check("NIGHT asks the shell for the mode only", strcmp(g_mode_set, "night") == 0 && g_theme_set[0] == '\0');
        check("and it is live", pos_theme_current_mode() == POS_MODE_NIGHT);
        tap("OUTDOOR");
        check("OUTDOOR", pos_theme_current_mode() == POS_MODE_OUTDOOR);
        check("appearance: every target is at least 64 px in Outdoor", small_targets(app_body) == 0);
        tap("NORMAL");
        tap(pos_theme_at(0)->name);
        check("back to the first theme in Normal", pos_theme_current_def() == pos_theme_at(0) &&
                                                       pos_theme_current_mode() == POS_MODE_NORMAL);
    }

    /* ---- 13. Sound ----------------------------------------------------------------------------- */
    open_category("Sound");
    check("sound: the volume through the shell", shows("60 %") && shows("Mute"));
    tap("+");
    check("+ raises the volume a step", g_volume == 70 && shows("70 %"));
    tap("-");
    tap("-");
    check("- lowers it a step each time", g_volume == 50 && shows("50 %"));
    tap("OFF");
    check("Mute ON mutes through the shell, and says why nothing is heard",
          g_muted == 1 && shows("ON") && find_containing(app_body, "Muted:") != NULL);
    back_to_root();
    check("the list says muted, with the level", shows("Muted (volume 50 %)"));
    open_category("Sound");
    tap("ON");
    check("Mute OFF unmutes", g_muted == 0 && shows("OFF"));
    g_volume = 100;
    tick();
    check("at 100 the + is disabled", disabled("+") && !disabled("-"));
    g_vol_available = 0;
    tick();
    check("no sound card: said so", find_containing(app_body, "No sound card") != NULL);
    g_vol_available = 1;
    g_volume = 60;

    /* ---- 14. Keyboard -------------------------------------------------------------------------- */
    g_orient.keyboard = POCKETOS_KEYBOARD_PRESENT;
    g_light = 30;
    open_category("Keyboard");
    check("keyboard: the base attached, its light at 30 %", shows("ATTACHED") && shows("30 %"));
    tap("+");
    check("+ raises the light a step through the shell", g_light == 40 && shows("40 %"));
    g_light = 10;
    tick();
    tap("-");
    check("- to 0 is off", g_light == 0 && shows("Off") && disabled("-"));
    g_light = -1;
    tick();
    check("no light to drive: both disabled and said so",
          disabled("-") && disabled("+") && find_containing(app_body, "no keyboard light") != NULL);
    g_orient.keyboard = POCKETOS_KEYBOARD_ABSENT;
    tick();
    check("base removed: NOT ATTACHED", shows("NOT ATTACHED"));
    g_orient.keyboard = POCKETOS_KEYBOARD_UNKNOWN;
    g_light = 0;

    /* ---- 15. Power & Sleep ----------------------------------------------------------------------- */
    open_category("Power & Sleep");
    check("power: both never, the + of each disabled", shows("Never") && g_screen_off == 0 && g_lock_after == 0);
    check("power: says what sleep is not", find_containing(app_body, "Sleep: not available") != NULL);
    check("power: and tells screen off from lock", find_containing(app_body, "Screen off: the screen goes dark") &&
                                                       find_containing(app_body, "Lock: the lock screen covers"));
    {
        lv_obj_t *down0 = target_of("-");

        tap("-");
        check("screen off: - from never is 10 min, through the shell", g_screen_off == 600 && shows("10 min"));
        tap("-");
        tap("-");
        tap("-");
        tap("-");
        check("down to 30 s", g_screen_off == 30 && shows("30 s"));
        check("and at 30 s its - is disabled", down0 && lv_obj_has_state(down0, LV_STATE_DISABLED));
        tap("+");
        check("+ is 1 min", g_screen_off == 60 && shows("1 min"));
    }
    {
        /* The lock's own stepper: the second - on the page. */
        static lv_obj_t *t[96];
        int n = collect_targets(screen_obj(), t, 0, 96);
        int i;
        int seen = 0;
        lv_obj_t *lock_down = NULL;

        for (i = 0; i < n; i++) {
            lv_obj_t *lb = lv_obj_get_child_count(t[i]) ? lv_obj_get_child(t[i], 0) : NULL;

            if (lb && lv_obj_check_type(lb, &lv_label_class) && strcmp(lv_label_get_text(lb), "-") == 0 && ++seen == 2) {
                lock_down = t[i];
            }
        }
        check("the lock has its own stepper", lock_down != NULL);
        if (lock_down) {
            lv_area_t a;

            lv_obj_get_coords(lock_down, &a);
            finger_point.x = a.x1 + 10;
            finger_point.y = a.y1 + 10;
            finger_state = LV_INDEV_STATE_PRESSED;
            pump(60);
            finger_state = LV_INDEV_STATE_RELEASED;
            pump(60);
        }
        check("lock: - from never is 30 min", g_lock_after == 1800 && shows("30 min"));
    }
    tap("ON");
    check("lock at start OFF, through the shell", g_lock_start == 0 && shows("OFF"));
    tap("OFF");
    check("and ON again", g_lock_start == 1);
    back_to_root();
    check("the list says what is set", shows("Screen off after 1 min \xc2\xb7 lock after 30 min"));

    /* ---- 16. Time & Region ----------------------------------------------------------------------- */
    open_category("Time & Region");
    check("time: the zone in force", shows("UTC") && shows("UTC \xc2\xb7 UTC+00:00"));
    check("time: no clock set, said so", find_containing(app_body, "Not set yet") != NULL &&
                                             shows("Local time --:--"));
    tap("CHANGE TIME ZONE");
    check("the zone list is one level further, named in the header", strcmp(g_title, "Time zone") == 0 &&
                                                                          shows("CHOOSE A TIME ZONE"));
    check("the zone in force is marked", find_visible(app_body, "SELECTED") &&
                                             lv_obj_get_parent(find_visible(app_body, "SELECTED")) == target_of("UTC"));
    check("Back from the list goes to Time & Region, nothing changed",
          app_settings.back(app_priv) == 1 && shows("CHANGE TIME ZONE") && g_tz_sets == 0);
    tap("CHANGE TIME ZONE");
    check("a finger scrolls the list to Oslo", scroll_to(target_of("Oslo, Stockholm, Berlin, Paris"), -500));
    tap("Oslo, Stockholm, Berlin, Paris");
    check("tapping a zone sets it through the shell, by its name", g_tz_sets == 1 && strcmp(g_tz, "Europe/Oslo") == 0);
    check("and goes back to Time & Region, showing it", shows("Oslo, Stockholm, Berlin, Paris") &&
                                                            shows("Europe/Oslo \xc2\xb7 UTC+01:00, summer time") &&
                                                            strcmp(g_title, "Time & Region") == 0);
    g_day = 20261002;
    tick();
    check("a set clock shows the local time", find_containing(app_body, "Local time ") != NULL &&
                                                  !shows("Local time --:--") &&
                                                  find_containing(app_body, "Set from the network") != NULL);
    back_to_root();
    check("the list shows the zone", shows("Oslo, Stockholm, Berlin, Paris"));
    g_day = -1;

    /* ---- 17. Developer --------------------------------------------------------------------------- */
    open_category("Developer");
    check("developer: the overlay is off by default", shows("OFF") && g_overlay == 0);
    check("developer: says what it shows and what it does not",
          find_containing(app_body, "shows no addresses or names") != NULL);
    tap("OFF");
    check("ON turns the overlay on through the shell", g_overlay == 1 && shows("ON") && g_overlay_sets == 1);
    tap("ON");
    tap("OFF");
    tap("ON");
    check("on and off again, each through the shell", g_overlay == 0 && g_overlay_sets == 4);
    tap("OFF");
    back_to_root();
    check("the list says it is on", shows("Debug overlay on"));
    app_stop();

    /* Exercise the same layout suite under a selected theme without
     * changing its normal default-theme coverage. */
    if (getenv("SETTINGS_THEME")) {
        char why[128];
        check("requested Settings validation theme selected",
              pos_theme_apply(getenv("SETTINGS_THEME"), "normal", why, sizeof(why)) == 0);
    }

    /* ---- 17b. Companion: the gateway, the device password, the phones, pairing (ADR-019 amendment 2) ---- */
#define DEVPW "tangerine harbor 42"
    use_display(POS_ROTATION_0, PANEL_CORNER);
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    gw_reset();
    /* A unit as it comes: the gateway installed and off, no device password,
     * SSH as an older image left it. */
    g_gw_up = 0;
    g_sys.enabled = 0;
    g_sys.password = 0;
    g_sys.ssh = "open";
    app_start();
    tick();
    check("companion: a unit as it comes says so on the list", shows("Off \xc2\xb7 no device password"));
    open_category("Companion");
    tick();
    check("companion: the gateway is off, in words", shows("Off"));
    check("companion: its switch reads OFF and cannot be tapped without a password", shows("OFF") && disabled("OFF"));
    check("companion: and the page says what to do", shows("Set a device password below to turn the gateway on."));
    check("companion: no password, said", shows("Not set"));
    check("companion: SSH as it is, and what setting a password changes",
          find_containing(app_body, "SSH: root can still sign in with a password.") != NULL);
    check("companion: pairing waits for the gateway, and says so",
          disabled("PAIR A PHONE") && shows("Turn the gateway on to pair a phone."));
    check("companion: no list while it is off, and why", shows("The paired phones are listed while the gateway is on."));
    check("companion: every target is a finger's size", small_targets(app_body) == 0);
    check_page("Companion, a unit as it comes");
    shot("01-companion-off");
    calls_reset();
    tap("OFF");
    check("companion: a tap on the switch without a password sends nothing", call_count == 0);

    /* ---- the device password ---- */
    tap("SET PASSWORD");
    check("password: a page of its own, the keyboard up, the first field focused",
          strcmp(g_title, "Device password") == 0 && kb_shown && focused_text() && !focused_text()[0]);
    check_page("Device password");
    type("short");
    if (kb_done) {
        kb_done(kb_user);
    }
    pump(40);
    check("password: the keyboard's Done goes to the second field", focused_text() && !focused_text()[0]);
    type("short");
    calls_reset();
    tap("SET PASSWORD");
    check("password: too short is said, and nothing is sent",
          shows("The password needs at least 8 characters.") && call_count == 0);
    tap("CANCEL");
    check("password: CANCEL goes back to Companion, keyboard down",
          strcmp(g_title, "Companion") == 0 && !kb_shown && shows("Not set"));
    tap("SET PASSWORD");
    check("password: the fields start empty again", focused_text() && !focused_text()[0]);
    type(DEVPW);
    kb_done(kb_user);
    pump(40);
    type("another sentence");
    tap("SET PASSWORD");
    check("password: two different passwords are said, and nothing is sent",
          shows("The two passwords are not the same.") && call_count == 0);
    shot("02-password-mismatch");
    back_to_root();
    open_category("Companion");
    /* A refusal from sysd, in words, on the sheet. */
    tap("SET PASSWORD");
    type(DEVPW);
    kb_done(kb_user);
    pump(40);
    type(DEVPW);
    g_sys_refuse = "busy: a Companion change is already running";
    calls_reset();
    kb_done(kb_user);
    pump(40);
    check("password: sysd's refusal is said in words, on the sheet",
          shows("Another change is still running. Wait a moment, then try again.") &&
              strcmp(g_title, "Device password") == 0);
    check("password: and the fields were cleared before the request went",
          focused_text() && !focused_text()[0] && count_called("companion.set_password") == 1);
    g_sys_refuse = NULL;
    /* The right way. */
    type(DEVPW);
    kb_done(kb_user);
    pump(40);
    type(DEVPW);
    calls_reset();
    tap("SET PASSWORD");
    check("password: sent once, to sysd, as typed",
          count_called("companion.set_password") == 1 && called("companion.set_password", "{\"password\":\"" DEVPW "\"}"));
    check("password: in that request and in no other", password_only_in_set_password(DEVPW));
    check("password: back on Companion, keyboard down, the change running",
          strcmp(g_title, "Companion") == 0 && !kb_shown && shows("Setting the password..."));
    tick();
    check("password: set, said once to the person who set it",
          shows("Set") && shows("Password set. The serial console asks for it from now on."));
    check("password: SSH lets root in with a key only now", shows("SSH: root signs in with a key only."));
    check("password: the button offers to change it", shows("CHANGE PASSWORD"));
    check("companion: and the gateway's switch can now be tapped", shows("OFF") && !disabled("OFF"));
    shot("03-companion-password-set");
    /* A password job that fails says why. */
    g_sys_fail = "ssh_failed";
    tap("CHANGE PASSWORD");
    type(DEVPW);
    kb_done(kb_user);
    pump(40);
    type(DEVPW);
    kb_done(kb_user);
    pump(40);
    tick();
    check("password: a job that failed says what happened and what to do",
          shows("SSH could not be set to accept root with a key only, so nothing was changed. Restart the unit, "
                "then try again."));

    /* ---- the gateway on ---- */
    gw_reset();
    g_gw_up = 0;
    g_sys.enabled = 0;
    tick();
    calls_reset();
    tap("OFF");
    check("gateway: a tap asks sysd to switch it on, and nothing else",
          call_count == 1 && called("companion.set_enabled", "{\"enabled\":true}"));
    check("gateway: STARTING while sysd works, the switch not tappable",
          shows("STARTING") && disabled("STARTING") && shows("Turning on..."));
    tick();
    check("gateway: on and listening, where, and this unit's key",
          shows("On \xc2\xb7 192.168.10.171:47231") && shows("This unit's key 3F2A 91C4 0B7E D115") && shows("ON"));
    check("gateway: both phones by name, key and what they may do",
          shows("Flip8") && shows("Key 0A1B 2C3D 4E5F 6071 \xc2\xb7 connected") && shows("Status") &&
              shows("A phone with a rather long name!") && shows("Key FFEE DDCC BBAA 9988") && shows("Status, Vision"));
    check("gateway: pairing can start", !disabled("PAIR A PHONE"));
    check("companion: every target is a finger's size, gateway on", small_targets(app_body) == 0);
    check_page("Companion, on, two phones");
    shot("04-companion-on");
    use_display(POS_ROTATION_270, PANEL_CORNER);
    check_page("Companion, on, two phones, landscape");
    shot("05-companion-on-landscape");
    use_display(POS_ROTATION_0, PANEL_CORNER);
    /* Why it does not listen, in words a person can act on. */
    g_gw_phone[0].paired = g_gw_phone[1].paired = 0;
    tick();
    check("gateway: nobody paired: waiting, and what to do",
          shows("On: waiting for a phone to be paired") && shows("Nothing listens until a phone is paired. Pair one below."));
    g_gw_phone[0].paired = g_gw_phone[1].paired = 1;
    g_gw_closed = "no_address";
    tick();
    check("gateway: no address: said, with where to fix it",
          shows("On, but closed: no Wi-Fi address") && shows("Connect to Wi-Fi in Settings > Network; the gateway opens by itself."));
    g_gw_closed = "public_address";
    tick();
    check("gateway: a public network: said", shows("On, but closed: not a private network"));
    g_gw_closed = "identity_fault";
    tick();
    check("gateway: a damaged key: a fault, nothing replaced, and no pairing",
          shows("Fault: its stored state cannot be used") &&
              find_containing(app_body, "stored key is missing or damaged, so it stays closed and nothing was replaced") &&
              disabled("PAIR A PHONE") && shows("Not while the gateway's stored state cannot be used."));
    g_gw_closed = NULL;
    /* Off, and a start that fails. */
    calls_reset();
    tap("ON");
    check("gateway: a tap on ON asks sysd to switch it off",
          call_count == 1 && called("companion.set_enabled", "{\"enabled\":false}") && shows("STOPPING"));
    tick();
    check("gateway: off again; the phones are not listed while it is off",
          shows("Off") && shows("OFF") && !shows("Flip8") && shows("The paired phones are listed while the gateway is on."));
    g_sys_fail = "no_answer";
    tap("OFF");
    tick();
    check("gateway: a start that failed says what happened and what to do",
          shows("OFF") && shows("The gateway started but did not answer in time, so it is off again. Try again; "
                                "restart the unit if it keeps happening."));
    g_sys_refuse = "password_required: this unit has no device password; set one first";
    tap("OFF");
    check("gateway: sysd's refusal is turned into what to do",
          shows("Set a device password first (below). The gateway never runs on a unit without one."));
    g_sys_refuse = NULL;
    tap("OFF");
    tick();
    check("gateway: on again", shows("On \xc2\xb7 192.168.10.171:47231"));
    /* A gatewayd that misses a poll or two is busy, not gone: the rows stay. */
    g_gw_miss = 2;
    tick();
    tick();
    check("gateway: two polls it does not answer leave the list as it was",
          shows("Flip8") && shows("On \xc2\xb7 192.168.10.171:47231"));
    tick();
    check("gateway: and it is read again when it answers", shows("Flip8"));
    /* sysd silent: nothing to switch with, and said. */
    g_sys.up = 0;
    tick();
    check("gateway: without sysd there is no switch, and the page says why",
          disabled("ON") && shows("The system service does not answer, so the gateway cannot be switched here."));
    g_sys.up = 1;
    tick();

    /* ---- pairing ---- */
    calls_reset();
    tap("PAIR A PHONE");
    check("pair: a tap opens one window, on gatewayd", count_called("gateway.pair_begin") == 1 && strcmp(g_title, "Pair a phone") == 0);
    check("pair: the code is drawn", qr_shown() && !shows("The code cannot be drawn. Cancel, then try again."));
    check("pair: with what to do, this unit's key and the time left",
          shows("Scan with DOORS Companion") && shows("This unit's key 3F2A 91C4 0B7E D115") && shows("Closes in 2:00"));
    check("pair: the token is drawn only as the code, never as text", !find_containing(app_body, GW_TOKEN));
    check("pair: every target is a finger's size", small_targets(app_body) == 0);
    check_page("Pair a phone, the code");
    shot("06-pair-code");
    use_display(POS_ROTATION_270, PANEL_CORNER);
    check("pair: landscape, the code beside the words, still drawn", qr_shown());
    check_page("Pair a phone, the code, landscape");
    shot("07-pair-code-landscape");
    use_display(POS_ROTATION_0, PANEL_CORNER);
    check("pair: drawn again for portrait", qr_shown());
    g_gw_pair_state = "candidate";
    g_gw_left_ms = 61000;
    tick();
    check("pair: a phone at the door is said, with the time left",
          shows("A phone is connecting...") && shows("Closes in 1:01") && qr_shown());
    g_gw_pair_state = "waiting";
    tick();
    check("pair: the phone that presented the code, by its name and key",
          shows("A PHONE WANTS TO PAIR") && shows("Pixel 8") && shows("C0C1 C2C3 C4C5 C6C7") && !qr_shown());
    check("pair: what it will get, in words, beside the decision", shows("It will get: Status, RIFT, sending"));
    check("pair: ALLOW waits for the keys to be compared", disabled("ALLOW") && shows("THE KEYS ARE THE SAME") &&
              shows("ALLOW can be tapped once you have said that the keys are the same."));
    check("pair: what it will get unless changed: status and RIFT, reading and sending",
          strcmp(switch_text("Device status"), "ON") == 0 && strcmp(switch_text("Read RIFT"), "ON") == 0 &&
              strcmp(switch_text("Send RIFT messages"), "ON") == 0 && strcmp(switch_text("PacketShark figures"), "OFF") == 0 &&
              strcmp(switch_text("PacketShark control"), "OFF") == 0 && strcmp(switch_text("Vision picture"), "OFF") == 0);
    calls_reset();
    tap("ALLOW");
    check("pair: ALLOW before the keys were compared sends nothing", call_count == 0);
    check("pair: every target is a finger's size, deciding", small_targets(app_body) == 0);
    check_page("Pair a phone, deciding");
    shot("08-pair-decide");
    use_display(POS_ROTATION_270, PANEL_CORNER);
    check_page("Pair a phone, deciding, landscape");
    shot("09-pair-decide-landscape");
    use_display(POS_ROTATION_0, PANEL_CORNER);
    tap("THE KEYS ARE THE SAME");
    check("pair: confirmed once the person says the keys are the same, and ALLOW can be tapped", shows("SAME KEY: CONFIRMED") && !disabled("ALLOW"));
    /* Another phone takes the door: the confirmation was not for it. */
    g_gw_cand = 3;
    tick();
    check("pair: another phone's key resets the comparison",
          shows("Stranger") && shows("D00D FEED 1122 3344") && shows("THE KEYS ARE THE SAME") && disabled("ALLOW"));
    g_gw_cand = 2;
    tick();
    tap("THE KEYS ARE THE SAME");
    /* Its permissions, with what each needs. */
    tap_switch("Read RIFT");
    check("pair: reading off takes sending with it",
          strcmp(switch_text("Read RIFT"), "OFF") == 0 && strcmp(switch_text("Send RIFT messages"), "OFF") == 0);
    tap_switch("PacketShark control");
    check("pair: PacketShark control brings its figures",
          strcmp(switch_text("PacketShark control"), "ON") == 0 && strcmp(switch_text("PacketShark figures"), "ON") == 0);
    tap_switch("PacketShark figures");
    tap_switch("Vision picture");
    check("pair: the person sees what it will get, beside ALLOW", shows("It will get: Status, Vision"));
    calls_reset();
    tap("ALLOW");
    check("pair: ALLOW sends the decision once, with exactly the chosen permissions",
          count_called("gateway.pair_decide") == 1 &&
              called("gateway.pair_decide",
                     "{\"allow\":true,\"fingerprint\":\"" GW_KEY_C "\",\"scopes\":[\"status\",\"vision\"]}"));
    check("pair: paired, said with what is next",
          shows("Paired") && shows("Pixel 8 can now connect. Its permissions and Remove are on its page under Companion."));
    check("pair: no window is left to cancel", count_called("gateway.pair_cancel") == 0);
    shot("10-pair-done");
    tap("DONE");
    check("pair: back on Companion, the new phone listed", strcmp(g_title, "Companion") == 0 && shows("Pixel 8"));
    /* Another phone at the door between the page's last poll and ALLOW: the
     * decision names the key the person confirmed, so nothing is decided,
     * and the window is closed rather than left to whoever is there. */
    tap("PAIR A PHONE");
    g_gw_cand = 3;
    g_gw_pair_state = "waiting";
    tick();
    tap("THE KEYS ARE THE SAME");
    g_gw_cand = 1;
    calls_reset();
    tap("ALLOW");
    check("pair: a decision for a phone that is no longer the one shown decides nothing, and closes the window",
          count_called("gateway.pair_decide") == 1 && count_called("gateway.pair_cancel") == 1 &&
              !g_gw_phone[3].paired && shows("Not paired") &&
              find_containing(app_body, "Another phone took its place before the decision reached the gateway"));
    tap("BACK");
    /* REFUSE. */
    tap("PAIR A PHONE");
    g_gw_cand = 3;
    g_gw_pair_state = "waiting";
    tick();
    calls_reset();
    tap("REFUSE");
    check("pair: REFUSE sends allow false and nothing else",
          called("gateway.pair_decide", "{\"allow\":false,\"fingerprint\":\"" GW_KEY_D "\"}") && shows("Refused") && !g_gw_phone[3].paired);
    tap("BACK");
    /* Cancel, Back and closing the app each close an open window. */
    tap("PAIR A PHONE");
    calls_reset();
    tap("CANCEL");
    check("pair: CANCEL closes the window", count_called("gateway.pair_cancel") == 1 && strcmp(g_title, "Companion") == 0);
    tap("PAIR A PHONE");
    calls_reset();
    app_settings.back(app_priv);
    pump(40);
    check("pair: Back closes the window too", count_called("gateway.pair_cancel") == 1 && strcmp(g_title, "Companion") == 0);
    tap("PAIR A PHONE");
    calls_reset();
    app_stop();
    check("pair: closing the app closes the window", count_called("gateway.pair_cancel") == 1);
    app_start();
    open_category("Companion");
    tick();
    /* The window ends by itself. */
    tap("PAIR A PHONE");
    g_gw_pair_state = NULL;
    g_gw_pair_closed = "expired";
    tick();
    check("pair: an expired code is said, and the code is gone",
          shows("The code expired") && !qr_shown() && shows("SHOW A NEW CODE"));
    calls_reset();
    tap("SHOW A NEW CODE");
    check("pair: a new code on one tap", count_called("gateway.pair_begin") == 1 && qr_shown());
    g_gw_pair_state = NULL;
    g_gw_pair_closed = "failed";
    tick();
    check("pair: wrong codes close it, said with what that may mean", shows("Closed after wrong codes"));
    calls_reset();
    app_settings.back(app_priv);
    pump(40);
    check("pair: leaving a closed window sends no cancel", count_called("gateway.pair_cancel") == 0);
    g_gw_error = "client list full";
    tap("PAIR A PHONE");
    check("pair: gatewayd's refusal to open a window, in words",
          shows("No pairing code") && shows("8 phones are paired, the most there can be. Remove one first."));
    tap("BACK");

    /* ---- a phone's page ---- */
    calls_reset();
    tap("Flip8");
    check("phone: its own page, by name and key, connected, and when it was paired",
          strcmp(g_title, "Phone") == 0 && shows("Flip8") && shows("Key 0A1B 2C3D 4E5F 6071") &&
              shows("Connected now") && shows("Paired 24 Nov 2026"));
    check("phone: its permissions as gatewayd holds them",
          strcmp(switch_text("Device status"), "ON") == 0 && strcmp(switch_text("Read RIFT"), "OFF") == 0 &&
              strcmp(switch_text("Vision picture"), "OFF") == 0);
    check("phone: opening it changed nothing", call_count == 0);
    check("phone: every target is a finger's size", small_targets(app_body) == 0);
    check_page("Phone");
    shot("11-phone");
    use_display(POS_ROTATION_270, PANEL_CORNER);
    check_page("Phone, landscape");
    shot("12-phone-landscape");
    use_display(POS_ROTATION_0, PANEL_CORNER);
    calls_reset();
    tap_switch("Send RIFT messages");
    check("phone: sending on asks for reading with it, for exactly this phone",
          call_count == 1 &&
              called("gateway.set_scopes", "{\"client\":\"" GW_KEY_A "\",\"scopes\":[\"status\",\"mesh_read\",\"mesh_send\"]}"));
    check("phone: and shows what gatewayd then holds",
          strcmp(switch_text("Read RIFT"), "ON") == 0 && strcmp(switch_text("Send RIFT messages"), "ON") == 0);
    calls_reset();
    tap_switch("Read RIFT");
    check("phone: reading off takes sending off too",
          called("gateway.set_scopes", "{\"client\":\"" GW_KEY_A "\",\"scopes\":[\"status\"]}") &&
              strcmp(switch_text("Send RIFT messages"), "OFF") == 0);
    tap_switch("Vision picture");
    check("phone: Vision on its own", strcmp(switch_text("Vision picture"), "ON") == 0 && (g_gw_phone[0].scopes & 32u));
    g_gw_error = "changed, but not durable";
    tap_switch("PacketShark figures");
    check("phone: gatewayd's words when it could not store the change",
          shows("The gateway answered: changed, but not durable"));
    /* Remove, asked twice. */
    calls_reset();
    tap("REMOVE PHONE");
    check("phone: Remove asks first, and sends nothing yet",
          call_count == 0 &&
              shows("Remove Flip8? It is disconnected now, and can connect again only if it is paired again."));
    shot("13-phone-remove");
    tap("CANCEL");
    check("phone: CANCEL keeps it", shows("REMOVE PHONE") && call_count == 0);
    tap("REMOVE PHONE");
    tap("REMOVE");
    check("phone: REMOVE revokes exactly this phone", call_count == 1 && called("gateway.revoke", "{\"client\":\"" GW_KEY_A "\"}"));
    check("phone: and the page goes back to a list without it", strcmp(g_title, "Companion") == 0 && !shows("Flip8"));
    /* Removed elsewhere while its page shows. */
    tap("A phone with a rather long name!");
    g_gw_phone[1].paired = 0;
    tick();
    check("phone: a phone removed elsewhere leaves its page within a second", strcmp(g_title, "Companion") == 0);
    back_to_root();
    check("companion: the list's line counts the phones", shows("On \xc2\xb7 1 phone paired"));
    /* SSH that cannot be judged: no password from here. */
    g_sys.ssh = "unknown";
    open_category("Companion");
    tick();
    check("password: an SSH configuration sysd cannot judge stops the password here, and says why",
          disabled("CHANGE PASSWORD") && find_containing(app_body, "/etc/ssh/sshd_config includes other files"));
    /* Large text, both ways up, for the record (section 18 measures them). */
    app_stop();
    gw_reset();
    pos_theme_select_text_size(POS_TEXT_SIZE_LARGE);
    app_start();
    open_category("Companion");
    tick();
    shot("14-companion-large");
    tap("PAIR A PHONE");
    g_gw_pair_state = "waiting";
    tick();
    shot("15-pair-decide-large");
    use_display(POS_ROTATION_270, PANEL_CORNER);
    shot("16-pair-decide-large-landscape");
    app_settings.back(app_priv);
    pump(40);
    tap("Flip8");
    shot("17-phone-large-landscape");
    use_display(POS_ROTATION_0, PANEL_CORNER);
    app_stop();
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    gw_reset();

    /* ---- 18. every page, both ways up, every text size (DS §46, §52) ---------------------------- */
    g_status = STATUS_CONN;
    g_networks = NETS_MANY;
    {
        static const enum pos_text_size sizes[] = { POS_TEXT_SIZE_SMALL, POS_TEXT_SIZE_MEDIUM, POS_TEXT_SIZE_LARGE };
        size_t s;

        for (s = 0; s < 3; s++) {
            check_pages(POS_ROTATION_0, sizes[s]);
            check_pages(POS_ROTATION_270, sizes[s]);
        }
    }

    /* ---- 19. Wi-Fi in both orientations and both modes (DS 21, 22) ------------------------------ */
    check_orientation("portrait", POS_ROTATION_0, PANEL_CORNER, "normal");
    check_orientation("landscape", POS_ROTATION_270, PANEL_CORNER, "normal");
    check_orientation("portrait, Outdoor", POS_ROTATION_0, PANEL_CORNER, "outdoor");
    check_orientation("landscape, Outdoor", POS_ROTATION_270, PANEL_CORNER, "outdoor");
    check_orientation("portrait, square corners", POS_ROTATION_0, 0, "normal");
    check_orientation("landscape, square corners", POS_ROTATION_270, 0, "normal");

    /* ---- 20. where things are, to the pixel ----------------------------------------------------- */
    /* Network in portrait is the v0.0.10 Wi-Fi panel where it was: the body's
     * 528 px column from 152 to the foot, which the corner squares of the
     * unit's panel (DS 21.1) bring up by 10 px and square corners do not. In
     * landscape the panel is the page's one column across the body, and the
     * sheet's field at the top of its right half above the keyboard. */
    g_status = STATUS_CONN;
    g_networks = NETS_MANY;
    {
        static const int32_t corners[] = { PANEL_CORNER, 0 };
        size_t k;

        for (k = 0; k < 2; k++) {
            int32_t c = corners[k];
            int32_t lift = c > 20 ? c - 20 : 0;
            char what[120];

            use_display(POS_ROTATION_0, c);
            app_start();
            tap("Network");
            tick();
            snprintf(what, sizeof(what), "portrait %d px corners: the page scrolls in the body's column", (int)c);
            check_rect(what, screen_obj(), 20, V010_ROW(152), 547, 1211 - lift);
            snprintf(what, sizeof(what), "portrait %d px corners: Wi-Fi's panel is the column's width at its top",
                     (int)c);
            {
                lv_area_t a;

                area_of(panel_of("WI-FI"), &a);
                check(what, a.x1 == 20 && a.x2 == 547 && a.y1 == V010_ROW(152));
            }
            snprintf(what, sizeof(what), "portrait %d px corners: the switch", (int)c);
            check_rect(what, target_of("ON"), 407, V010_ROW(199), 526, V010_ROW(262));
            tap("New");
            snprintf(what, sizeof(what), "portrait %d px corners: the field above the keyboard", (int)c);
            check_rect(what, pos_input_focused(), 41, V010_ROW(277), 526, V010_ROW(340));
            snprintf(what, sizeof(what), "portrait %d px corners: the sheet scrolls in the body above the keyboard",
                     (int)c);
            check_rect(what, screen_obj(), 20, V010_ROW(152), 547, 1231 - POS_KB_H - 20);
            app_stop();

            use_display(POS_ROTATION_270, c);
            app_start();
            tap("Network");
            tick();
            snprintf(what, sizeof(what), "landscape %d px corners: the page", (int)c);
            check_rect(what, screen_obj(), 20, V010_LROW(128), 1211, 547 - lift);
            snprintf(what, sizeof(what), "landscape %d px corners: the switch at the end of the panel", (int)c);
            check_rect(what, target_of("ON"), 1071, V010_LROW(175), 1190, V010_LROW(238));
            tap("New");
            pump(60);
            snprintf(what, sizeof(what), "landscape %d px corners: the sheet scrolls in the body above the keyboard",
                     (int)c);
            check_rect(what, screen_obj(), 20, V010_LROW(128), 1211, 567 - POS_KB_H - 20);
            snprintf(what, sizeof(what), "landscape %d px corners: the field at the top of the sheet's right half",
                     (int)c);
            check_rect(what, pos_input_focused(), 626, V010_LROW(149), 1190, V010_LROW(212));
            app_stop();
        }
    }

    /* ---- 21. the display turning under the open app ------------------------------------------ */
    use_display(POS_ROTATION_0, PANEL_CORNER);
    g_bright = 60;
    app_start();
    tap("Display");
    tick();
    {
        static lv_obj_t *t[96];
        int objects = count_objects(app_body);
        int targets = collect_targets(screen_obj(), t, 0, 96);
        int i;
        int same = 1;

        for (i = 0; i < 6; i++) {
            lv_area_t br;
            lv_area_t ro;

            use_display(i % 2 == 0 ? POS_ROTATION_270 : POS_ROTATION_0, PANEL_CORNER);
            area_of(panel_of("BRIGHTNESS"), &br);
            area_of(panel_of("ROTATION"), &ro);
            if (count_objects(app_body) != objects || collect_targets(screen_obj(), t, 0, 96) != targets ||
                !shows("60 %") || !role_on(target_of("AUTOMATIC"), POS_STYLE_BUTTON_PRIMARY) ||
                (i % 2 == 0 ? !(ro.x1 > br.x2) : !(ro.y1 > br.y2))) {
                printf("     turn %d: objects %d/%d targets %d\n", i, count_objects(app_body), objects,
                       collect_targets(screen_obj(), t, 0, 96));
                same = 0;
            }
        }
        check("turning six times keeps every object once, every value, and reshapes each time", same);
    }
    open_category("Network");
    tap("New");
    type("correct");
    use_display(POS_ROTATION_270, PANEL_CORNER);
    pump(60);
    check("a sheet open while the display turns stays open, keyboard up",
          shows("JOIN") && kb_shown && lv_obj_get_child_count(screen_obj()) == 1u);
    check("with what was typed, and the focus, where they were",
          focused_text() && strcmp(focused_text(), "correct") == 0);
    check("and the field in view above the keyboard", in_view(pos_input_focused()));
    type(" horse 9");
    use_display(POS_ROTATION_0, PANEL_CORNER);
    pump(60);
    check("turned back: still the field, in view", in_view(pos_input_focused()) && focused_text() &&
                                                       strcmp(focused_text(), PASS) == 0);
    calls_reset();
    tap("JOIN");
    check("what was typed across both turns is what JOIN sends",
          called("wifi.connect", "{\"ssid_hex\":\"4e6577\",\"passphrase\":\"" PASS "\"}"));
    check("and nothing else carried it", passphrase_only_in_connect() && !shows("JOIN") && !kb_shown);

    tap("New");
    type("short");
    if (kb_done) {
        kb_done(kb_user);
        pump(60);
    }
    use_display(POS_ROTATION_270, PANEL_CORNER);
    pump(60);
    check("an error shown while the display turns is still read whole",
          in_view(find_visible(app_body, "At least 8 characters")) && in_view(pos_input_focused()));
    use_display(POS_ROTATION_0, PANEL_CORNER);
    pump(60);
    check("and turned back", in_view(find_visible(app_body, "At least 8 characters")));

    /* The shell takes the keyboard away while an alert is up (shell_alarm.c):
     * the body grows under the sheet, and nothing on it moves or is lost. */
    use_display(POS_ROTATION_270, PANEL_CORNER);
    pocketos_shell_keyboard_hide();
    pump(60);
    check("the keyboard taken away: the field and its caption stay in view",
          in_view(pos_input_focused()) && in_view(find_visible(app_body, "At least 8 characters")));
    type("er!");
    check("and typing still reaches the field", focused_text() && strcmp(focused_text(), "shorter!") == 0);
    check("the whole sheet fits the landscape body without the keyboard",
          in_view(target_of("JOIN")) && in_view(find_visible(app_body, "NETWORK")) &&
              lv_obj_get_scroll_y(screen_obj()) == 0);
    calls_reset();
    tap("CANCEL");
    check("CANCEL in landscape: back to Network, nothing sent", shows("WI-FI") && call_count >= 0 &&
                                                                    !called("wifi.connect", NULL));

    /* Closed from the sheet with a passphrase typed: the app closes, the
     * keyboard goes, and nothing is sent. */
    tap("New");
    type("abandoned");
    calls_reset();
    app_stop();
    check("closed from the sheet: nothing was sent", !called("wifi.connect", NULL) && !kb_shown);

    /* ---- 22. closed and opened again, both ways up ------------------------------------------ */
    /* Settings keeps nothing: what it shows on opening is what the shell and
     * netd hold, whichever way up it opens - and it opens on the list. */
    {
        char why[128];
        int i;

        use_display(POS_ROTATION_270, PANEL_CORNER);
        app_start();
        tick();
        open_category("Display");
        tap("+");
        tap("LANDSCAPE");
        open_category("Appearance");
        tap(pos_theme_at(2)->name);
        app_stop();
        for (i = 0; i < 4; i++) {
            lv_obj_t *mark;

            use_display(i % 2 ? POS_ROTATION_270 : POS_ROTATION_0, PANEL_CORNER);
            app_start();
            tick();
            check(i % 2 ? "reopened in landscape: on the list, its lines as they were set"
                        : "reopened in portrait: on the list, its lines as they were set",
                  shows("Developer") && shows("70 % \xc2\xb7 Landscape \xc2\xb7 Small text") &&
                      shows("Screen off after 1 min \xc2\xb7 lock after 30 min") &&
                      shows("Oslo, Stockholm, Berlin, Paris") && shows("Debug overlay on") &&
                      shows("Connected to Home"));
            open_category("Appearance");
            mark = find_visible(app_body, "SELECTED");
            check("and the theme where it was set", mark && lv_obj_get_parent(mark) == target_of(pos_theme_at(2)->name));
            app_stop();
        }
        pos_theme_apply(pos_theme_at(0)->id, "normal", why, sizeof(why));
    }
    use_display(POS_ROTATION_0, PANEL_CORNER);
    check("every round leaves nothing behind", lv_obj_get_child_count(g_content) == 0u && !kb_shown);

    printf("settings_app_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
