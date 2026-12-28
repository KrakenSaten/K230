/*
 * PacketShark: a packet analyzer for Doors (docs/apps/PACKETSHARK.md;
 * ADR-016 and DS §59 accepted). Milestones M3 to M9: Ethernet capture from
 * the launcher - setup, START, live counters, HOLD, STOP, the error state;
 * the traffic graph (M4); the packet list with its filter and sort (M5); the
 * inspector and pins (M6); findings (M7); SAVE and the saved captures (M8);
 * the wide shape and the keys (M9); Wi-Fi in managed mode (M10).
 *
 * The shell is a viewport (DESIGN_DECISIONS D1, accepted): the capture
 * socket, the decoder and every packet are in pos-capture, one helper per
 * START, started here through psk_session and polled from an LVGL timer
 * without ever blocking. The app keeps counters and at most a screen of
 * text. Leaving the app ends the helper, and with it the capture: nothing
 * is written to storage unless SAVE was confirmed on a stopped capture
 * (D10, accepted; ADR-016 rule 9). The screen stays on while the app
 * is in front (shell.c awake_apps, D23), so a capture never runs behind a
 * dark panel.
 *
 * The interfaces come from sysd (system.status.network, docs/api/system.md),
 * asked when the app opens and every PSK_IFACE_POLL_MS while the setup view
 * shows. An interface with a carrier can be chosen: Ethernet with a cable,
 * Wi-Fi while it is associated (M10; managed mode, the frames the driver
 * hands up as Ethernet). The joined network's name comes from netd
 * (wifi.status, docs/api/network.md), asked only while a Wi-Fi interface
 * has a carrier. Nothing here changes an interface.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"
#include "psk_bg.h"
#include "psk_promisc.h"

#include "pocketlog/pocketlog.h"
#include "pos_input.h"
#include "shell_ipc.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

const uint32_t psk_limit_min[PSK_LIMITS] = { 5, 15, 60, 0 };
#define LIMIT_DEFAULT 1 /* 15 minutes (ADR-016 rule 6) */

#define COST_LOG_MS 60000

int64_t psk_now(void)
{
    return (int64_t)lv_tick_get();
}

static int64_t cpu_us(void)
{
    struct timespec t;

    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static int64_t now_us(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* ---- interfaces ------------------------------------------------------------------------ */

bool psk_iface_usable(const struct psk_iface *f)
{
    /* an AIR adapter is down until a capture makes it a monitor radio */
    return f->carrier || f->air;
}

static bool capture_name(const char *n)
{
    return strncmp(n, "eth", 3) == 0 || strncmp(n, "en", 2) == 0 || strncmp(n, "usb", 3) == 0 ||
           strncmp(n, "wlan", 4) == 0;
}

/* The network netd's Wi-Fi interface has joined, onto that interface's
 * entry. Display text only (netd sanitises it); nothing when netd does not
 * answer or is not connected. */
static void read_ssid(struct psk_app *a)
{
    char err[96];
    cJSON *st = shell_ipc_call_timeout("netd", "wifi.status", NULL, SHELL_IPC_UI_TIMEOUT_MS, err, sizeof(err));
    const cJSON *ifn = st ? cJSON_GetObjectItemCaseSensitive(st, "interface") : NULL;
    const cJSON *state = st ? cJSON_GetObjectItemCaseSensitive(st, "state") : NULL;
    const cJSON *ssid = st ? cJSON_GetObjectItemCaseSensitive(st, "ssid") : NULL;
    int i;

    if (cJSON_IsString(ifn) && cJSON_IsString(ssid) && ssid->valuestring[0] && cJSON_IsString(state) &&
        (strcmp(state->valuestring, "connected") == 0 || strcmp(state->valuestring, "obtaining_ip") == 0)) {
        for (i = 0; i < a->nifs; i++) {
            if (a->ifs[i].wifi && a->ifs[i].carrier && strcmp(a->ifs[i].name, ifn->valuestring) == 0) {
                snprintf(a->ifs[i].ssid, sizeof(a->ifs[i].ssid), "%s", ssid->valuestring);
            }
        }
    }
    cJSON_Delete(st);
}

static void read_ifaces(struct psk_app *a)
{
    char keep[PPC_IFACE_MAX] = "";
    char err[96];
    cJSON *st;
    const cJSON *net;
    const cJSON *it;
    bool wifi_up = false;
    int i;

    if (a->sel >= 0 && a->sel < a->nifs) {
        snprintf(keep, sizeof(keep), "%s", a->ifs[a->sel].name);
    }
    a->nifs = 0;
    if (a->simulated) {
        /* The simulator, or a replay: one stand-in, always ready. */
        snprintf(a->ifs[0].name, sizeof(a->ifs[0].name), "synth0");
        a->ifs[0].synthetic = true;
        a->ifs[0].up = true;
        a->ifs[0].carrier = true;
        a->ifs[0].wifi = false;
        a->ifs[0].ipv4[0] = '\0';
        a->ifs[0].ssid[0] = '\0';
        a->ifs[0].air = false;
        a->nifs = 1;
        /* and an AIR stand-in: the helper's synthetic source in its AIR form */
        snprintf(a->ifs[1].name, sizeof(a->ifs[1].name), "air0");
        a->ifs[1].synthetic = true;
        a->ifs[1].up = false;
        a->ifs[1].carrier = false;
        a->ifs[1].wifi = true;
        a->ifs[1].air = true;
        a->ifs[1].ipv4[0] = '\0';
        a->ifs[1].ssid[0] = '\0';
        a->nifs = 2;
    } else {
        st = shell_ipc_call_timeout("sysd", "system.status", NULL, SHELL_IPC_UI_TIMEOUT_MS, err, sizeof(err));
        net = st ? cJSON_GetObjectItemCaseSensitive(st, "network") : NULL;
        cJSON_ArrayForEach(it, net)
        {
            const cJSON *name = cJSON_GetObjectItemCaseSensitive(it, "name");
            const cJSON *op = cJSON_GetObjectItemCaseSensitive(it, "operstate");
            const cJSON *carrier = cJSON_GetObjectItemCaseSensitive(it, "carrier");
            const cJSON *ip = cJSON_GetObjectItemCaseSensitive(it, "ipv4");
            const cJSON *drv = cJSON_GetObjectItemCaseSensitive(it, "wifi_driver");
            struct psk_iface *f;
            bool stale;

            if (a->nifs >= PSK_IFACES || !cJSON_IsString(name) || !ppc_iface_ok(name->valuestring)) {
                continue;
            }
            stale = cJSON_IsString(drv) && psk_air_stale_monitor(name->valuestring, drv->valuestring);
            if (!capture_name(name->valuestring) && !stale) {
                continue;
            }
            f = &a->ifs[a->nifs++];
            memset(f, 0, sizeof(*f));
            snprintf(f->name, sizeof(f->name), "%s", name->valuestring);
            f->wifi = strncmp(f->name, "wlan", 4) == 0 || stale;
            f->stale = stale;
            f->up = cJSON_IsString(op) && strcmp(op->valuestring, "down") != 0;
            f->carrier = cJSON_IsTrue(carrier);
            f->air = f->wifi && cJSON_IsString(drv) && psk_air_driver_ok(drv->valuestring);
            if (cJSON_IsString(ip)) {
                snprintf(f->ipv4, sizeof(f->ipv4), "%s", ip->valuestring);
            }
            wifi_up |= f->wifi && f->carrier;
        }
        cJSON_Delete(st);
        if (wifi_up) {
            read_ssid(a);
        }
    }
    /* The interface last tapped while it is usable (a Wi-Fi that drops and
     * rejoins is chosen again); else keep the choice while it stays usable;
     * otherwise the first usable interface, so "plug in, open, START" is
     * two taps (PRODUCT_SPEC F1). sysd lists names sorted: eth before wlan. */
    a->sel = -1;
    for (i = 0; i < a->nifs; i++) {
        if (psk_iface_usable(&a->ifs[i]) && strcmp(a->ifs[i].name, a->chosen) == 0) {
            a->sel = i;
        }
    }
    for (i = 0; i < a->nifs && a->sel < 0; i++) {
        if (psk_iface_usable(&a->ifs[i]) && strcmp(a->ifs[i].name, keep) == 0) {
            a->sel = i;
        }
    }
    for (i = 0; i < a->nifs && a->sel < 0; i++) {
        /* never AIR by default: it listens to other people's networks and
         * is chosen by a tap (ADR-016 amendment 4, rule 22) */
        if (psk_iface_usable(&a->ifs[i]) && !a->ifs[i].air) {
            a->sel = i;
        }
    }
    a->next_ifs_ms = psk_now() + PSK_IFACE_POLL_MS;
}

/* ---- the helper ------------------------------------------------------------------------- */

/* A new helper in place of the one there; false when none could be started,
 * said on setup's banner. */
bool psk_new_helper(struct psk_app *a)
{
    struct psk_session_config cfg = { NULL, NULL };
    char err[128];

    if (psk_session_active(a->session)) {
        /* A spent helper (a stopped capture) is never reused: a helper
         * captures once (ADR-016 rule 17). */
        psk_session_abandon(a->session, PSK_DESTROY_GRACE_MS);
    }
    if (psk_session_start(a->session, &cfg, psk_now(), err, sizeof(err)) != 0) {
        LOG_WARN("packetshark: could not start the helper: %s", err);
        snprintf(a->notice, sizeof(a->notice), "THE CAPTURE HELPER COULD NOT START");
        return false;
    }
    psk_model_helper_started(a->model, psk_now());
    a->discarding = false;
    return true;
}

static void start_capture(struct psk_app *a)
{
    if (a->sel < 0 || a->starting) {
        return;
    }
    a->notice[0] = '\0';
    a->reopen_name[0] = '\0';
    if (!psk_new_helper(a)) {
        return;
    }
    /* RECORDER: recorded only when the person turned it on for this START
     * (ADR-016 amendment 10, rule 58), never AIR (rule 59); the timeline
     * that was is another recording's */
    a->run_rec = a->rec.on && !psk_rec_air(a);
    a->run_mirror = false; /* psk_sheet_answer, after its sheet alone (rule 47) */
    a->run_live = false;   /* live_answer, after its own (amendment 13, rule 92) */
    psk_tl_reset(a);
    psk_model_clear_hist(a->model);
    a->starting = true;
    a->pending_start = true;
}

static const char *refusal(const char *code)
{
    static const struct {
        const char *code;
        const char *text;
    } map[] = {
        { "busy", "ANOTHER CAPTURE IS RUNNING" },
        { "nodev", "THE INTERFACE IS GONE" },
        { "down", "THE INTERFACE IS DOWN" },
        { "perm", "NOT PERMITTED TO CAPTURE" },
        { "notether", "THIS INTERFACE CANNOT BE CAPTURED" },
        { "notradio", "THE ADAPTER DID NOT BECOME A MONITOR RADIO" },
        { "tuner", "THE WI-FI ADAPTER COULD NOT BE TUNED" },
        { "nobackend", "THIS BUILD CANNOT CAPTURE LIVE TRAFFIC" },
        { "filter", "THE CAPTURE FILTER WAS REFUSED" },
        { "nomem", "NOT ENOUGH MEMORY FOR THE CAPTURE" },
        /* R5: a saved capture that is not reopened, and why */
        { "nofile", "THE SAVED CAPTURE IS NOT THERE" },
        { "unsafe", "NOT REOPENED: NOT A PLAIN FILE ONLY PACKETSHARK MAY WRITE" },
        { "notours", "NOT REOPENED: NOT A FILE PACKETSHARK SAVED" },
        { "toolarge", "NOT REOPENED: LARGER THAN A SAVED CAPTURE CAN BE" },
        { "badfile", "NOT REOPENED: THE FILE IS DAMAGED, CUT SHORT OR NOT A CAPTURE" },
        { "nodir", "THE CAPTURES FOLDER CANNOT BE USED" },
        { "nopipe", "THE COMPUTER THAT ASKED IS GONE" },
        { "nomirror", "THIS BUILD OFFERS NO MIRROR CAPTURE" },
        { "badarg", "NOT REOPENED: NOT A SAVED CAPTURE'S NAME" },
    };
    unsigned i;

    for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (strcmp(code, map[i].code) == 0) {
            return map[i].text;
        }
    }
    return "THE CAPTURE COULD NOT START";
}

/* ---- the list and the inspector (M5, M6) ---------------------------------------------- */

bool psk_capture_present(const struct psk_app *a)
{
    /* a recording opened for its timeline alone has no packet in memory */
    return psk_model_has_packets(a->model) && !a->discarding && !a->failed_view && a->tl.src != PSK_TL_STORED;
}

/* The list's place, back to the newest packets and no packet open: a new
 * capture, or none. The filter stays as it was chosen. */
static void reset_list(struct psk_app *a)
{
    a->follow = a->sort != 2;
    a->top_rank = 0;
    a->top_seq = 0;
    a->jump = PSK_JUMP_NONE;
    a->sel_seq = 0;
    a->insp_seq = 0;
    a->insp_shown = 0;
    a->insp_note[0] = '\0';
    a->window_due = true;
    a->window_inflight = false;
    a->window_last_seq = 0;
    if (a->cur == PSK_TAB_INSPECT) {
        a->cur = PSK_TAB_PACKETS;
    }
    a->origin.set = false; /* a way back into the capture that was (R4) */
    /* And no flow of it (protocol 12): no sheet, no address, the first page. */
    a->flowf = 0;
    a->flowf_words[0] = '\0';
    a->fw_id = 0;
    a->fw_gone = false;
    a->fo_seq = 0;
    a->fo_note[0] = '\0';
    a->fl_host[0] = '\0';
    a->fl_offset = 0;
    psk_fw_show(a, false);
    /* And no mark: they are moments of the capture that was (N1.0). */
    a->ev_view = false;
    a->ev_id = 0;
    a->ev_fresh = false;
    a->ev_due = false;
    a->ev_asked = false;
    a->mark_wait = false;
    a->mark_got = false;
}

static void send_view(struct psk_app *a)
{
    int rc;

    a->view_id++;
    if (a->vx_clear_due) {
        /* EVIDENCE OUT: an expression let go by a way to packets goes first,
         * under the same view id, so the view never shows both */
        a->vx_clear_due = false;
        if (psk_session_vexpr(a->session, a->model, a->view_id, a->sort, "") != 0) {
            LOG_DEBUG("packetshark: the expression could not be cleared");
        }
    }
    /* One flow's packets (protocol 12) is the view's ninth word; without
     * one the view is as it was before FLOW. */
    if (a->flowf) {
        rc = psk_session_view_flow(a->session, a->view_id, a->sort, a->classes, a->host, a->port, a->pinned_only,
                                   a->sigmask, a->diagf, a->flowf);
    } else {
        rc = psk_session_view_diag(a->session, a->view_id, a->sort, a->classes, a->host, a->port, a->pinned_only,
                                   a->sigmask, a->diagf);
    }
    if (rc != 0) {
        LOG_DEBUG("packetshark: the view could not be sent");
    }
    a->window_due = true;
    a->window_inflight = false;
    a->marks_due = true;
}

static void send_window(struct psk_app *a)
{
    uint32_t vis = (uint32_t)(a->vis > 0 ? a->vis : 1);
    uint32_t before;
    uint32_t after;
    enum ppc_anchor anchor;
    uint64_t at = 0;

    if (a->follow) {
        anchor = PPC_ANCHOR_TAIL;
        before = vis - 1u;
        after = vis - 1u;
    } else {
        /* Rows above and below the top one, so a short drag is painted
         * from what is here while the next window is on its way. */
        before = vis;
        after = 2u * vis - 1u;
        switch (a->jump) {
        case PSK_JUMP_RANK:
            anchor = PPC_ANCHOR_RANK;
            at = a->jump_at;
            break;
        case PSK_JUMP_TIME:
            anchor = PPC_ANCHOR_US;
            at = a->jump_at;
            before = 0;
            break;
        default:
            if (a->top_seq) {
                anchor = PPC_ANCHOR_SEQ;
                at = a->top_seq;
            } else {
                anchor = PPC_ANCHOR_RANK;
                at = a->top_rank;
            }
            break;
        }
    }
    if (before > PPC_WINDOW_MAX - 1u) {
        before = PPC_WINDOW_MAX - 1u;
    }
    if (after > PPC_WINDOW_MAX - 1u - before) {
        after = PPC_WINDOW_MAX - 1u - before;
    }
    if (psk_session_window_at(a->session, a->model, anchor, at, before, after) == 0) {
        a->window_inflight = true;
        a->window_sent_ms = psk_now();
        a->window_last_seq = a->model->c.last_seq;
        a->window_due = false;
    }
}

/* Ask for a window when the list needs one: shown, and something moved -
 * its place, its filter, new packets while it follows them, or a second
 * gone by while it is held (the ranks shift as the buffer turns). One
 * request at a time. */
static void list_poll(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    int64_t now = psk_now();
    bool due = a->window_due;

    if (!psk_capture_present(a) || a->cur != PSK_TAB_PACKETS) {
        return;
    }
    if (a->retry_ms && now < a->retry_ms) {
        return;
    }
    a->retry_ms = 0;
    if (a->window_inflight && now - a->window_sent_ms < 600) {
        return;
    }
    if (!due && a->follow && m->c.last_seq != a->window_last_seq && now - a->window_sent_ms >= PSK_FOLLOW_REFRESH_MS) {
        due = true;
    }
    if (!due && !a->follow && m->state != PPC_STATE_STOPPED && now - a->window_sent_ms >= PSK_HELD_REFRESH_MS) {
        due = true;
    }
    if (due) {
        send_window(a);
    }
    /* The rail's marks: where the view's findings are (M7). Asked for when
     * the view changes and, while packets arrive, once a second; a view
     * that shows only findings needs none. */
    if (!a->sigmask && (a->marks_due || (m->state == PPC_STATE_CAPTURING &&
                                         now - a->marks_sent_ms >= PSK_MARKS_REFRESH_MS))) {
        int32_t h = lv_obj_get_height(a->pk_rail);
        uint32_t buckets = h > 0 ? (uint32_t)h / 12u : 0;

        if (buckets > PPC_MARK_BUCKETS) {
            buckets = PPC_MARK_BUCKETS;
        }
        if (buckets && psk_session_marks(a->session, a->model, buckets) == 0) {
            a->marks_due = false;
            a->marks_sent_ms = now;
        }
    }
}

static uint32_t max_top(const struct psk_app *a)
{
    uint32_t match = a->model->rows_match;

    return match > (uint32_t)a->vis ? match - (uint32_t)a->vis : 0;
}

static void top_seq_from_rows(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    int64_t k = (int64_t)a->top_rank - (int64_t)m->rows_first_rank;

    if (k >= 0 && k < (int64_t)m->row_count) {
        a->top_seq = m->rows[k].seq;
    }
}

/* A window arrived: where the list now starts. */
static void rows_arrived(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    uint32_t vis = (uint32_t)(a->vis > 0 ? a->vis : 1);

    a->window_inflight = false;
    if (m->rows_filter_id != a->view_id) {
        a->window_due = true; /* rows of a filter that has since changed */
        return;
    }
    if (a->dragging) {
        /* The finger leads: keep its place, take what rows came. */
        top_seq_from_rows(a);
    } else if (a->follow) {
        a->top_rank = m->rows_first_rank;
        if (a->sort == 0 && m->row_count > vis) {
            a->top_rank += m->row_count - vis;
        }
        top_seq_from_rows(a);
    } else {
        a->top_rank = m->rows_anchor;
        if (a->top_rank > max_top(a)) {
            a->top_rank = max_top(a);
        }
        a->jump = PSK_JUMP_SEQ;
        top_seq_from_rows(a);
    }
}

void psk_set_view(struct psk_app *a, uint8_t classes, const char *host, uint16_t port, bool pinned)
{
    psk_set_view_signals(a, classes, host, port, pinned, 0);
}

void psk_set_view_signals(struct psk_app *a, uint8_t classes, const char *host, uint16_t port, bool pinned,
                          unsigned signals)
{
    psk_set_view_diag(a, classes, host, port, pinned, signals, 0);
}

/* The list's view, whole: every way to the list sets all of it. A flow
 * (protocol 12) is kept only by the ways that name one. The display
 * filter's expression (protocol 13) is the filter sheet's: the sheet, the
 * sort and FILTER BY keep it; a way to packets lets it go (keep_expr
 * false), and Back from it puts it back (psk_nav_return). */
static void set_view(struct psk_app *a, uint8_t classes, const char *host, uint16_t port, bool pinned,
                     unsigned signals, unsigned diag, uint32_t flow, const char *flow_words, bool keep_expr)
{
    char keep[PPC_HOST_TEXT];
    char words[sizeof(a->flowf_words)];

    if (!keep_expr && a->vexpr[0]) {
        a->vexpr[0] = '\0';
        a->vx_clear_due = true;
    }

    /* host and flow_words may be a->host and a->flowf_words themselves (the
     * sort changes nothing else). */
    snprintf(keep, sizeof(keep), "%s", host ? host : "");
    snprintf(words, sizeof(words), "%s", flow && flow_words ? flow_words : "");
    a->classes = classes ? classes : PPC_CLASSES_ALL;
    snprintf(a->host, sizeof(a->host), "%s", keep);
    a->port = port;
    a->pinned_only = pinned;
    a->sigmask = (uint8_t)(signals & PPC_SIG_FINDINGS_ALL);
    a->diagf = (uint8_t)(diag < PPC_DIAG_COUNT ? diag : 0);
    a->flowf = flow;
    snprintf(a->flowf_words, sizeof(a->flowf_words), "%s", words);
    a->follow = a->sort != 2;
    a->top_rank = 0;
    a->top_seq = 0;
    a->jump = a->follow ? PSK_JUMP_NONE : PSK_JUMP_RANK;
    a->jump_at = 0;
    send_view(a);
    psk_list_paint(a);
}

void psk_set_view_diag(struct psk_app *a, uint8_t classes, const char *host, uint16_t port, bool pinned,
                       unsigned signals, unsigned diag)
{
    set_view(a, classes, host, port, pinned, signals, diag, 0, NULL, false);
}

void psk_set_view_flow(struct psk_app *a, uint8_t classes, const char *host, uint16_t port, bool pinned,
                       unsigned signals, unsigned diag, uint32_t flow, const char *flow_words)
{
    set_view(a, classes, host, port, pinned, signals, diag, flow, flow_words, true);
}

void psk_set_sort(struct psk_app *a, unsigned sort)
{
    a->sort = (uint8_t)(sort % 3u);
    set_view(a, a->classes, a->host, a->port, a->pinned_only, a->sigmask, a->diagf, a->flowf, a->flowf_words, true);
}

void psk_set_follow(struct psk_app *a, bool on)
{
    if (a->sort == 2) {
        on = false; /* the length order has no newest end */
    }
    if (on == a->follow) {
        return;
    }
    a->follow = on;
    if (on) {
        a->jump = PSK_JUMP_NONE;
    } else {
        top_seq_from_rows(a);
        a->jump = PSK_JUMP_SEQ;
    }
    a->window_due = true;
    a->window_inflight = false;
    psk_list_paint(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
}

void psk_show_second(struct psk_app *a, int64_t second)
{
    if (second >= 0 && a->sort != 2) {
        a->follow = false;
        a->jump = PSK_JUMP_TIME;
        a->jump_at = (uint64_t)second * 1000000u;
        a->window_due = true;
        a->window_inflight = false;
    }
    psk_select_tab(a, PSK_TAB_PACKETS);
}

void psk_show_class(struct psk_app *a, unsigned cls)
{
    if (cls < PPC_CLASS_COUNT) {
        psk_set_view(a, (uint8_t)(1u << cls), "", 0, false);
    }
    psk_select_tab(a, PSK_TAB_PACKETS);
}

/* A finding's way to its packets (M7): the list shows them alone. */
void psk_show_signal(struct psk_app *a, unsigned index)
{
    psk_nav_from(a);
    if (index < PPC_SIGNAL_COUNT) {
        psk_set_view_signals(a, PPC_CLASSES_ALL, "", 0, false, 1u << index);
    }
    psk_select_tab(a, PSK_TAB_PACKETS);
}

void psk_diag_go(struct psk_app *a, const struct psk_diag_line *l)
{
    if (!l || l->go == PSK_GO_NONE || !psk_capture_present(a)) {
        return;
    }
    if (l->go == PSK_GO_FLOWS) {
        /* FLOWS of an address (protocol 12): Back returns to this sheet. */
        psk_flows_for(a, l->host);
        return;
    }
    psk_nav_from(a); /* R4: Back returns to this sheet, as it was */
    a->origin.at_inspect = l->go == PSK_GO_OPEN;
    psk_dsheet_hide(a);
    if (l->go == PSK_GO_LIST) {
        psk_set_view_diag(a, PPC_CLASSES_ALL, "", 0, false, l->signals, l->diag);
        psk_select_tab(a, PSK_TAB_PACKETS);
    } else if (l->go == PSK_GO_HOST) {
        /* The packets of a class and a host (M12.1): the ARP messages that
         * name an address, every DHCP message. */
        psk_set_view_diag(a, l->classes ? l->classes : PPC_CLASSES_ALL, l->host, 0, false, 0, 0);
        psk_select_tab(a, PSK_TAB_PACKETS);
    } else if (l->seq) {
        /* The packet alone, in the inspector: the list shows everything, so
         * the arrows walk its neighbours. */
        psk_set_view_diag(a, PPC_CLASSES_ALL, "", 0, false, 0, 0);
        psk_open_packet(a, l->seq, 0);
    }
}

bool psk_inspect_visible(const struct psk_app *a)
{
    return a->cur == PSK_TAB_INSPECT || (a->wide && a->cur == PSK_TAB_PACKETS);
}

/* ---- the way back (R4) -------------------------------------------------------------------- *
 *
 * A finding, a diagnosis line, a device or a SIGNALS cell leads to packets.
 * Where it was taken from is remembered: the page, the sheet it had open,
 * both scrolls, and the list as the person had it, since the way filters it
 * for its own packets. Back from PACKETS (or from INSPECT, when the way
 * opened a packet) puts all of it back. One level only; a tab tapped, a new
 * capture or another way replaces or forgets it. */

void psk_nav_from(struct psk_app *a)
{
    struct psk_origin *o = &a->origin;
    bool fw = psk_fw_shown(a);

    /* From PACKETS or INSPECT itself the way back stays the older one; a
     * flow sheet over them (ITS FLOW) is a place to come back to. */
    if (a->cur != PSK_TAB_LIVE && a->cur != PSK_TAB_NETWORK && a->cur != PSK_TAB_PORT && a->cur != PSK_TAB_FLOWS &&
        !fw) {
        return;
    }
    memset(o, 0, sizeof(*o));
    o->set = true;
    o->tab = a->cur;
    o->sheet = psk_dsheet_shown(a) ? (int)a->ds_kind : -1;
    o->ev = a->ds_event;
    snprintf(o->mac, sizeof(o->mac), "%s", a->ds_mac);
    o->port_ref = a->ds_port;
    o->scroll = lv_obj_get_scroll_y(a->page[a->cur]);
    o->sheet_scroll = o->sheet >= 0 ? lv_obj_get_scroll_y(a->dsheet) : fw ? lv_obj_get_scroll_y(a->fl.sheet) : 0;
    o->fw_id = fw ? a->fw_id : 0;
    o->flowf = a->flowf;
    snprintf(o->flowf_words, sizeof(o->flowf_words), "%s", a->flowf_words);
    o->fl_seg = a->fl_seg;
    snprintf(o->fl_host, sizeof(o->fl_host), "%s", a->fl_host);
    o->classes = a->classes;
    snprintf(o->host, sizeof(o->host), "%s", a->host);
    o->port = a->port;
    o->pinned = a->pinned_only;
    o->sigmask = a->sigmask;
    o->diagf = a->diagf;
    o->sort = a->sort;
    o->follow = a->follow;
    o->top_seq = a->top_seq;
    o->sel_seq = a->sel_seq;
    snprintf(o->vexpr, sizeof(o->vexpr), "%s", a->vexpr);
}

/* A scroll put back once the page has been laid out at its size. */
static void scroll_back(lv_obj_t *obj, int32_t y)
{
    if (!obj || y <= 0) {
        return;
    }
    lv_obj_update_layout(obj);
    lv_obj_scroll_to_y(obj, y, LV_ANIM_OFF);
}

bool psk_nav_return(struct psk_app *a)
{
    struct psk_origin o = a->origin;

    if (!o.set) {
        return false;
    }
    a->origin.set = false;
    /* The list as it was, held where it was when it was held. */
    a->sort = o.sort;
    set_view(a, o.classes, o.host, o.port, o.pinned, o.sigmask, o.diagf, o.flowf, o.flowf_words, true);
    if (strcmp(o.vexpr, a->vexpr) != 0) {
        /* the display filter's expression as it was (protocol 13) */
        psk_vexpr_apply(a, o.vexpr);
    }
    if (!o.follow && o.top_seq) {
        a->follow = false;
        a->top_seq = o.top_seq;
        a->jump = PSK_JUMP_SEQ;
        a->window_due = true;
    }
    a->sel_seq = o.sel_seq;
    if (o.to_flows) {
        /* FLOWS' own list as it was before the way filtered it (FLOW). */
        a->fl_seg = o.fl_seg;
        snprintf(a->fl_host, sizeof(a->fl_host), "%s", o.fl_host);
        a->fl_offset = 0;
        a->flow_due = true;
    }
    psk_select_tab(a, o.tab);
    if (!psk_capture_present(a)) {
        return true;
    }
    if (o.fw_id) {
        /* The flow sheet the way was taken from, where it was scrolled. */
        psk_flow_open(a, o.fw_id, NULL);
        scroll_back(a->fl.sheet, o.sheet_scroll);
    }
    if (o.sheet >= 0) {
        if (o.sheet == PSK_DIAG_FINDING) {
            a->ds_event = o.ev;
        }
        if (o.sheet == PSK_DIAG_DEVICE) {
            snprintf(a->ds_mac, sizeof(a->ds_mac), "%s", o.mac);
        }
        if (o.sheet == PSK_DIAG_PORT) {
            a->ds_port = o.port_ref;
        }
        psk_dsheet_show(a, (unsigned)o.sheet);
        scroll_back(a->dsheet, o.sheet_scroll);
    }
    scroll_back(a->page[o.tab], o.scroll);
    return true;
}

void psk_finding_open(struct psk_app *a, const struct psk_find_entry *f)
{
    if (!f || !psk_capture_present(a)) {
        return;
    }
    switch (f->src) {
    case PSK_FS_EVENT:
        a->ds_event = f->ev;
        psk_dsheet_show(a, PSK_DIAG_FINDING);
        break;
    case PSK_FS_DIAG:
        psk_dsheet_show(a, f->kind);
        break;
    case PSK_FS_SIGNAL:
        psk_show_signal(a, f->kind);
        break;
    case PSK_FS_AIR: { /* the frame that showed it, or once that has left the buffer, the access point's */
        struct psk_diag_line l;

        memset(&l, 0, sizeof(l));
        l.go = f->evd == PSK_EVD_PACKET ? PSK_GO_OPEN : PSK_GO_HOST;
        l.seq = f->ev.seq;
        snprintf(l.host, sizeof(l.host), "%s", f->ev.mac);
        psk_diag_go(a, &l);
        break;
    }
    default:
        break;
    }
}

void psk_device_open(struct psk_app *a, const char *mac)
{
    if (!mac || !mac[0] || !psk_capture_present(a)) {
        return;
    }
    snprintf(a->ds_mac, sizeof(a->ds_mac), "%s", mac);
    psk_dsheet_show(a, PSK_DIAG_DEVICE);
}

void psk_tab_tapped(struct psk_app *a, enum psk_tab t)
{
    a->origin.set = false; /* the person chose where to go */
    psk_select_tab(a, t);
}

/* ---- PORT (protocol 11, docs/apps/packetshark/PORT.md §7) ------------------------------------- */

bool psk_port_offered(const struct psk_app *a)
{
    /* AIR has no PORT: the capture on the screen's medium, or on setup the
     * adapter chosen for the next one. */
    if (psk_capture_present(a)) {
        return !a->model->air;
    }
    return !(a->sel >= 0 && a->sel < a->nifs && a->ifs[a->sel].air);
}

unsigned psk_screen_tabs(const struct psk_app *a, enum psk_tab *out)
{
    unsigned n = 0;

    out[n++] = PSK_TAB_LIVE;
    if (psk_port_offered(a)) {
        out[n++] = PSK_TAB_PORT;
    }
    out[n++] = PSK_TAB_NETWORK;
    if (psk_flows_offered(a)) {
        out[n++] = PSK_TAB_FLOWS;
    }
    out[n++] = PSK_TAB_PACKETS;
    return n;
}

void psk_port_open(struct psk_app *a, const struct psk_port_ref *r)
{
    if (!r || !psk_capture_present(a)) {
        return;
    }
    a->ds_port = *r;
    psk_dsheet_show(a, PSK_DIAG_PORT);
}

/* The packet PORT's headline rests on, alone in the inspector; the list
 * shows everything and stands at it. Back returns to PORT as it was. */
void psk_port_packet(struct psk_app *a, uint32_t seq)
{
    if (!seq || !psk_capture_present(a)) {
        return;
    }
    psk_nav_from(a);
    a->origin.at_inspect = true;
    psk_ev_packet(a, seq);
}

/* ---- FLOW (protocol 12, docs/apps/packetshark/FLOW.md §5) -------------------------------------- */

bool psk_flows_offered(const struct psk_app *a)
{
    /* AIR has neither PORT nor FLOWS: the same rule. */
    return psk_port_offered(a);
}

/* FLOWS' lists are asked for again at once, whatever was asked before. */
static void flows_ask_now(struct psk_app *a)
{
    a->flow_due = true;
    a->flow_asked = false;
}

void psk_flows_for(struct psk_app *a, const char *host)
{
    if (!host || !host[0] || !psk_capture_present(a) || !psk_flows_offered(a)) {
        return;
    }
    psk_nav_from(a); /* R4: Back from FLOWS returns to this sheet, as it was */
    a->origin.to_flows = true;
    psk_dsheet_hide(a);
    a->fl_seg = PSK_FSEG_CONV;
    snprintf(a->fl_host, sizeof(a->fl_host), "%s", host);
    a->fl_offset = 0;
    flows_ask_now(a);
    psk_select_tab(a, PSK_TAB_FLOWS);
    lv_obj_scroll_to_y(a->page[PSK_TAB_FLOWS], 0, LV_ANIM_OFF);
}

void psk_flows_seg(struct psk_app *a, unsigned seg)
{
    if (seg >= PSK_FSEGS) {
        return;
    }
    a->fl_seg = (uint8_t)seg;
    psk_flow_close(a); /* the right column shows the segment again */
    flows_ask_now(a);
    psk_flows_paint(a);
}

void psk_flows_sort(struct psk_app *a, unsigned sort)
{
    if (sort >= PSK_FSORTS) {
        return;
    }
    a->fl_sort = (uint8_t)sort;
    a->fl_offset = 0;
    flows_ask_now(a);
    psk_flows_paint(a);
}

void psk_flows_filt(struct psk_app *a, unsigned filt)
{
    if (filt >= PSK_FFILTS) {
        return;
    }
    a->fl_filt = (uint8_t)filt;
    a->fl_offset = 0;
    flows_ask_now(a);
    psk_flows_paint(a);
}

/* An address (a map node): the list of its flows; the same address again,
 * or "", every flow. */
void psk_flows_host(struct psk_app *a, const char *host)
{
    if (!host || !host[0] || strcmp(host, a->fl_host) == 0) {
        a->fl_host[0] = '\0';
    } else {
        snprintf(a->fl_host, sizeof(a->fl_host), "%s", host);
    }
    a->fl_seg = PSK_FSEG_CONV;
    a->fl_offset = 0;
    psk_flow_close(a);
    flows_ask_now(a);
    psk_flows_paint(a);
}

void psk_flows_page(struct psk_app *a, int step)
{
    const struct psk_flow_page *p = &a->model->flows;
    int64_t at = (int64_t)a->fl_offset + (int64_t)step * PSK_FL_ROWS;

    if (at < 0) {
        at = 0;
    }
    if (a->model->have_flows && (uint64_t)at >= p->head.total) {
        return; /* no page past the last */
    }
    a->fl_offset = (uint32_t)at;
    flows_ask_now(a);
    psk_flows_paint(a);
}

void psk_flow_open(struct psk_app *a, uint32_t id, const struct ppc_evt_flow_row *row)
{
    const struct psk_model *m = a->model;

    if (!id || !psk_capture_present(a)) {
        return;
    }
    a->fw_id = id;
    a->fw_gone = false;
    if (row) {
        a->fw_row = *row;
    } else if (m->have_flow_one && m->flow1.d.row.id == id) {
        a->fw_row = m->flow1.d.row;
    } else {
        memset(&a->fw_row, 0, sizeof(a->fw_row));
        a->fw_row.id = id;
    }
    a->fw_due = true;
    a->fw_asked = false;
    a->flow_due = true;
    psk_fw_show(a, true);
}

void psk_flow_close(struct psk_app *a)
{
    psk_fw_show(a, false);
    a->fw_id = 0;
    a->fw_gone = false;
}

void psk_flow_packet(struct psk_app *a, uint32_t seq)
{
    if (!seq || !psk_capture_present(a)) {
        return;
    }
    psk_nav_from(a); /* R4: Back returns to the sheet, as it was */
    a->origin.at_inspect = true;
    psk_fw_show(a, false);
    psk_ev_packet(a, seq);
}

void psk_flow_packets(struct psk_app *a)
{
    char words[sizeof(a->flowf_words)];

    if (!a->fw_id || !psk_capture_present(a)) {
        return;
    }
    psk_nav_from(a);
    psk_fw_show(a, false);
    psk_flow_filter_words(&a->fw_row, words, sizeof(words));
    set_view(a, PPC_CLASSES_ALL, "", 0, false, 0, 0, a->fw_id, words, false);
    psk_select_tab(a, PSK_TAB_PACKETS);
}

void psk_its_flow(struct psk_app *a)
{
    const struct psk_model *m = a->model;

    if (!m->have_pkt || !psk_capture_present(a) || !psk_flows_offered(a)) {
        return;
    }
    if (psk_session_flowof(a->session, a->model, m->pkt.head.seq) == 0) {
        a->fo_seq = m->pkt.head.seq;
        a->fo_note[0] = '\0';
        psk_inspect_paint(a);
    }
}

/* The flow's sheet's answer to ITS FLOW: its sheet, or that it has none. */
static void flowof_arrived(struct psk_app *a)
{
    const struct psk_model *m = a->model;

    if (!a->fo_seq || m->flowof.seq != a->fo_seq) {
        return;
    }
    a->fo_seq = 0;
    if (m->flowof.id) {
        psk_flow_open(a, m->flowof.id, NULL);
    } else {
        snprintf(a->fo_note, sizeof(a->fo_note), "IN NO FLOW THE TABLE HOLDS NOW");
    }
    psk_inspect_paint(a);
}

/* FLOWS' questions, all at once: the list's page, the map's when the list
 * asks another question, the talkers (whose own address centres the map)
 * and, on SERVICES, the services. */
static int flows_ask(struct psk_app *a)
{
    struct ppc_flow_query q;
    struct ppc_flow_query mq;

    psk_flow_query(a->fl_sort, a->fl_filt, a->fl_host, a->fl_offset, &q);
    psk_flow_query(PSK_FSORT_BYTES, PSK_FFILT_ALL, "", 0, &mq);
    a->fl_map_apart = memcmp(&q, &mq, sizeof(q)) != 0;
    if (psk_session_flows(a->session, a->model, &q, false) != 0) {
        return -1;
    }
    if (a->fl_map_apart) {
        psk_session_flows(a->session, a->model, &mq, true);
    }
    psk_session_talkers(a->session, a->model, psk_flow_talk_sort(a->fl_sort));
    if (a->fl_seg == PSK_FSEG_SVC) {
        psk_session_services(a->session, a->model);
    }
    return 0;
}

/* FLOW's lists (protocol 12): asked for when FLOWS or a flow sheet comes
 * up, and once a second while one shows and the capture runs; the sheet's
 * flow the same way while the sheet shows. Never otherwise: LIVE's FLOWS
 * line and the summary need only the totals the helper sends by itself. */
static void flow_poll(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    int64_t now = psk_now();
    bool running = m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD;
    bool sheet = psk_fw_shown(a) && a->fw_id != 0;
    bool wanted = psk_flows_shown(a) || sheet;

    if (!wanted || !psk_capture_present(a) || m->air) {
        return;
    }
    if (sheet && !a->fw_gone) {
        if (a->fw_asked && now - a->fw_sent_ms >= PSK_NET_REFRESH_MS) {
            a->fw_due = true; /* the helper had no room for the answer then */
        }
        if ((a->fw_due || (running && now - a->fw_sent_ms >= PSK_NET_REFRESH_MS)) && now - a->fw_sent_ms >= 200 &&
            psk_session_flow(a->session, a->model, a->fw_id) == 0) {
            a->fw_due = false;
            a->fw_asked = true;
            a->fw_sent_ms = now;
        }
    }
    if (a->flow_asked && now - a->flow_sent_ms >= PSK_NET_REFRESH_MS) {
        a->flow_due = true;
    }
    if (!a->flow_due && !(running && now - a->flow_sent_ms >= PSK_NET_REFRESH_MS)) {
        return;
    }
    if (now - a->flow_sent_ms < 200) {
        return; /* one asked for a moment ago is on its way */
    }
    if (flows_ask(a) == 0) {
        a->flow_due = false;
        a->flow_asked = true;
        a->flow_sent_ms = now;
    }
}

void psk_list_scroll_to(struct psk_app *a, uint32_t rank, bool final)
{
    bool live = a->model->state == PPC_STATE_CAPTURING || a->model->state == PPC_STATE_HOLD;

    if (rank > max_top(a)) {
        rank = max_top(a);
    }
    if (a->follow) {
        a->follow = false;
        psk_live_paint(a, PSK_CHANGED_STATE);
    }
    if (rank != a->top_rank || final) {
        a->top_rank = rank;
        a->top_seq = 0;
        top_seq_from_rows(a);
        a->jump = PSK_JUMP_RANK;
        a->jump_at = rank;
        a->window_due = true;
        psk_list_paint(a);
    }
    if (final && live && ((a->sort == 0 && rank >= max_top(a)) || (a->sort == 1 && rank == 0))) {
        /* Back at the newest end: the list follows again. */
        psk_set_follow(a, true);
    } else if (final) {
        psk_live_paint(a, PSK_CHANGED_STATE);
    }
}

void psk_open_packet(struct psk_app *a, uint32_t seq, int step)
{
    if (!seq || !psk_capture_present(a)) {
        return;
    }
    if (step == 0 && a->follow) {
        /* Opening a packet holds the list where it is, so it is there on
         * the way back. */
        psk_set_follow(a, false);
    }
    if (psk_session_inspect(a->session, a->model, seq, step) != 0) {
        return;
    }
    a->insp_seq = seq;
    a->insp_note[0] = '\0';
    a->key_nav = false;
    if (step == 0) {
        a->sel_seq = seq;
        psk_list_paint(a);
        psk_select_tab(a, PSK_TAB_INSPECT);
    }
}

void psk_select_field(struct psk_app *a, int index)
{
    a->insp_field = a->insp_field == index ? -1 : index;
    psk_inspect_paint(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
}

void psk_filter_by(struct psk_app *a, const char *token)
{
    uint8_t classes = PPC_CLASSES_ALL;
    char host[PPC_HOST_TEXT] = "";
    uint16_t port = 0;

    if (psk_filter_token(token, &classes, host, sizeof(host), &port) != 0) {
        return;
    }
    /* The list shows what the field stands for, and only that, within the
     * display filter's expression (protocol 13), which it keeps. */
    set_view(a, classes, host, port, false, 0, 0, 0, NULL, true);
    psk_select_tab(a, PSK_TAB_PACKETS);
}

void psk_toggle_pin(struct psk_app *a)
{
    const struct psk_model *m = a->model;

    if (m->have_pkt) {
        psk_session_pin(a->session, m->pkt.head.seq, !(m->pkt.head.flags & PPC_ROWF_PINNED));
    }
}

static void pins_changed(struct psk_app *a)
{
    struct psk_model *m = a->model;
    uint32_t i;

    a->insp_note[0] = '\0';
    for (i = 0; i < m->row_count; i++) {
        if (m->rows[i].seq == m->pin_seq) {
            if (m->pin_on) {
                m->rows[i].flags |= PPC_ROWF_PINNED;
            } else {
                m->rows[i].flags &= (uint8_t)~PPC_ROWF_PINNED;
            }
        }
    }
    if (a->pinned_only) {
        a->window_due = true;
    }
}

/* The packet a key moved to stays among the rows shown: when it is not,
 * the list is held with it near the middle. */
static void keep_selected_in_view(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    uint32_t rank = m->pkt.head.rank;
    uint32_t vis = (uint32_t)(a->vis > 0 ? a->vis : 1);

    if (!m->have_pkt || rank >= m->pkt.head.match || a->sort == 2) {
        return; /* not in the view, or an order a rank says little about */
    }
    if (rank >= a->top_rank && rank < a->top_rank + vis && !a->follow) {
        return;
    }
    a->follow = false;
    a->top_rank = rank > vis / 2u ? rank - vis / 2u : 0;
    a->top_seq = 0;
    a->jump = PSK_JUMP_RANK;
    a->jump_at = a->top_rank;
    a->window_due = true;
    a->window_inflight = false;
}

static void back_to_setup(struct psk_app *a);

void psk_back_to_setup(struct psk_app *a)
{
    back_to_setup(a);
}

/* ---- the saved captures (M8), CAPTURES since EVIDENCE OUT -------------------------------------- */

void psk_saves_refresh(struct psk_app *a)
{
    a->nfiles = psk_files_list(a->files, PSK_CAP_ROWS, a->cap_show, &a->ftot);
    if (!(psk_xo_show_offered(&a->ftot) && psk_xo_show_has(a->cap_show, &a->ftot)) && a->cap_show != PSK_FILES_ALL) {
        /* one kind left, or none of this one: every file shows */
        a->cap_show = PSK_FILES_ALL;
        a->nfiles = psk_files_list(a->files, PSK_CAP_ROWS, a->cap_show, &a->ftot);
    }
    if (psk_cap_shown(a)) {
        psk_cap_paint(a);
    }
    if (psk_ssheet_shown(a)) {
        psk_ssheet_paint(a);
    }
}

void psk_file_delete_ask(struct psk_app *a, const struct psk_file *f)
{
    if (!f || psk_file_of(f->name, NULL) != 0) {
        return;
    }
    a->del_file = *f;
    psk_sheet_show(a, PSK_SHEET_DELETE);
}

/* ---- EVIDENCE OUT (protocol 13; docs/apps/packetshark/EVIDENCE.md, DS §59.16) ------------------- *
 *
 * CAPTURES, LIVE's face that lists the folder; the EXPORT sheet, opened
 * from each page with its scope set and only for a stopped or reopened
 * capture (ADR-016 amendment 9, rule 53: never while capturing, never from
 * a companion or a key alone); and the display filter's expression. The
 * helper counts (`xcount`), writes (`export`) and compiles (`vexpr`): the
 * shell sends a spec and text, and shows what it answers. */

void psk_cap_show(struct psk_app *a, bool on)
{
    if (on) {
        enum psk_view v = a->view;

        /* a face of setup and of a stopped capture, not of one that runs */
        if (v == PSK_VIEW_ERROR || (v == PSK_VIEW_LIVE && psk_capture_present(a) &&
                                    a->model->state != PPC_STATE_STOPPED && a->model->state != PPC_STATE_SAVING &&
                                    !psk_reopened(a))) {
            return;
        }
        psk_fsheet_hide(a);
        psk_dsheet_hide(a);
        psk_fw_show(a, false);
        a->ev_view = false;
        a->tl.view = false;
        a->cap_view = true;
        a->cap_said[0] = '\0';
        a->cur = PSK_TAB_LIVE;
        psk_saves_refresh(a);
        lv_obj_scroll_to_y(a->cap.page, 0, LV_ANIM_OFF);
    } else {
        a->cap_view = false;
        psk_ssheet_hide(a);
    }
    psk_paint_tabs(a);
    psk_cap_paint(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
}

void psk_cap_switch(struct psk_app *a, unsigned show)
{
    if (show >= PSK_FILES_SHOWS) {
        return;
    }
    a->cap_show = (uint8_t)show;
    a->cap_said[0] = '\0';
    psk_saves_refresh(a);
    psk_cap_paint(a);
}

unsigned psk_file_open_state(const struct psk_app *a, const struct psk_file *f)
{
    const char *open = a->tl.src == PSK_TL_STORED || a->tl.src == PSK_TL_WINDOW ? a->tl.name /* RECORDER */
                       : a->model->reopened                                    ? a->model->ro.name
                                                                               : a->reopen_name;

    if (f && psk_rec_session(a) && strcmp(a->model->rc.name, f->name) == 0) {
        return PSK_XO_OPEN_IS_OPEN; /* the recording this session made: its timeline is here */
    }
    if (f && psk_reopened(a) && strcmp(open, f->name) == 0) {
        return PSK_XO_OPEN_IS_OPEN;
    }
    if (a->starting || (psk_capture_present(a) && !psk_reopened(a))) {
        return PSK_XO_OPEN_BUSY; /* a capture in memory: DISCARD or NEW CAPTURE first */
    }
    return PSK_XO_OPEN_CAN;
}

bool psk_ref_offered_now(const struct psk_app *a)
{
    return psk_ref_offered(a->model, psk_export_offered(a), a->tl.src == PSK_TL_WINDOW);
}

bool psk_export_offered(const struct psk_app *a)
{
    return psk_xo_available(a->model, psk_capture_present(a), psk_reopened(a));
}

/* What an export is asked: counted when the sheet opens and each time a
 * choice changes the question. */
static void export_count(struct psk_app *a)
{
    struct ppc_export_spec s;

    if (!psk_xo_spec(&a->xs.x, &s)) {
        a->xs.counted = false;
        return;
    }
    if (a->xs.counted && memcmp(&s, &a->xs.spec, sizeof(s)) == 0) {
        return;
    }
    if (psk_session_xcount(a->session, a->model, &s) == 0) {
        a->xs.spec = s;
        a->xs.counted = true;
    }
}

void psk_export_open(struct psk_app *a, unsigned from, const struct psk_xo_scope *entry)
{
    const struct psk_model *m = a->model;
    bool reopened = psk_reopened(a);
    unsigned keep = reopened ? (m->reopened ? m->ro.keep : PPC_REOPEN_KEEP_UNKNOWN)
                             : (a->run_full ? PPC_KEEP_FULL : PPC_KEEP_HEADERS);

    if (!psk_export_offered(a)) {
        return;
    }
    psk_xo_open(&a->xs.x, from, entry, m->pins, m->air, keep, reopened ? m->ro.name : NULL);
    psk_xo_recording(&a->xs.x, psk_rec_session(a) || a->tl.src == PSK_TL_WINDOW);
    /* a new sheet: the last export's outcome is not this one's */
    a->model->want_export = 0;
    a->model->xp_phase = PSK_XP_NONE;
    a->xs.counted = false;
    export_count(a);
    psk_xsheet_show(a, true);
}

void psk_export_packets(struct psk_app *a)
{
    struct psk_xo_scope s;
    struct psk_xo_view v;
    char words[PSK_VIEW_WORDS];

    memset(&v, 0, sizeof(v));
    v.id = a->view_id;
    v.filtered = psk_view_filtered(a);
    v.words = psk_view_words(a, words, sizeof(words));
    v.expr = a->vexpr;
    psk_xo_scope_shown(&s, &v);
    psk_export_open(a, PSK_XO_PACKETS, &s);
}

void psk_export_flow(struct psk_app *a)
{
    struct psk_xo_scope s;

    if (!a->fw_id) {
        return;
    }
    psk_xo_scope_flow(&s, &a->fw_row);
    psk_export_open(a, PSK_XO_FLOW, &s);
}

void psk_export_mark(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    struct psk_xo_scope s;

    if (!m->have_ev || !a->ev_fresh) {
        return;
    }
    psk_xo_scope_mark(&s, m->ev.head.id, m->ev.head.at_ms);
    psk_export_open(a, PSK_XO_MARK, &s);
}

void psk_export_pick(struct psk_app *a, unsigned pick)
{
    psk_xo_pick(&a->xs.x, pick);
    export_count(a);
    psk_xsheet_paint(a);
}

void psk_export_format(struct psk_app *a, unsigned format)
{
    psk_xo_format(&a->xs.x, format);
    export_count(a);
    psk_xsheet_paint(a);
}

void psk_export_table(struct psk_app *a, unsigned table)
{
    psk_xo_table(&a->xs.x, table);
    export_count(a);
    psk_xsheet_paint(a);
}

/* EXPORT: the helper writes the file into the captures folder; its
 * progress, its name or its refusal come with the poll. A tap only. */
void psk_export_go(struct psk_app *a)
{
    struct ppc_export_spec s;

    if (!psk_export_offered(a) || !psk_xo_can_export(&a->xs.x, a->model) || !psk_xo_spec(&a->xs.x, &s)) {
        return;
    }
    if (psk_session_export(a->session, a->model, &s) != 0) {
        LOG_WARN("packetshark: the export could not be asked for");
        return;
    }
    LOG_INFO("packetshark: an export was asked for (%s, %s)", ppc_export_scope_word(s.scope),
             ppc_export_format_word(s.format));
    psk_xsheet_paint(a);
}

/* The display filter's expression: the helper compiles it for the view and
 * answers vexpr.ok with its canonical text or vexpr.bad with where and why
 * (react). A new view id, so rows of the view before it are not taken for
 * its own; the id becomes the list's when the helper takes it. */
void psk_vexpr_apply(struct psk_app *a, const char *text)
{
    uint32_t id = a->view_id + 1u;

    if (!psk_capture_present(a)) {
        return;
    }
    a->vx_bad = false;
    if (psk_session_vexpr(a->session, a->model, id, a->sort, text ? text : "") == 0) {
        a->vx_wait = id;
    } else {
        /* a text the line cannot carry (a tab, past 255 bytes): said as
         * the helper would */
        a->vx_wait = 0;
        a->vx_bad = true;
        a->model->have_vexpr = true;
        memset(&a->model->vx, 0, sizeof(a->model->vx));
        snprintf(a->model->vx.text, sizeof(a->model->vx.text), "%s", psk_xo_expr_word(PSK_XO_E_UNSENT));
    }
}

/* vexpr's answer (the model takes only the answer to the vexpr sent last). */
static void vexpr_arrived(struct psk_app *a)
{
    const struct ppc_evt_vexpr *v = &a->model->vx;

    a->vx_wait = 0;
    if (v->ok) {
        snprintf(a->vexpr, sizeof(a->vexpr), "%s", strcmp(v->text, "-") == 0 ? "" : v->text);
        a->vx_bad = false;
        if (v->view_id > a->view_id) {
            /* the helper's view is this id now: its rows from here on */
            a->view_id = v->view_id;
            a->follow = a->sort != 2;
            a->top_rank = 0;
            a->top_seq = 0;
            a->jump = a->follow ? PSK_JUMP_NONE : PSK_JUMP_RANK;
            a->jump_at = 0;
            a->window_due = true;
            a->window_inflight = false;
            a->marks_due = true;
        }
        if (psk_fsheet_shown(a)) {
            lv_textarea_set_text(a->fs_expr, a->vexpr);
            if (a->fs_close_on_ok) {
                bool to_packets = a->fs_to_packets;

                psk_fsheet_hide(a);
                if (to_packets) {
                    psk_select_tab(a, PSK_TAB_PACKETS);
                }
            }
        }
    } else {
        a->vx_bad = true; /* the view stays as it was; the sheet says where */
        if (a->fs_close_on_ok && psk_fsheet_shown(a)) {
            psk_fsheet_expr_reveal(a);
        }
        a->fs_close_on_ok = false;
    }
    psk_fsheet_expr_paint(a);
    psk_list_paint(a);
}

/* R5's reopen, by a file's name, from its sheet in CAPTURES. */
void psk_reopen_file(struct psk_app *a, const char *name, bool export)
{
    if (!name || !ppc_save_name_ok(name) || a->starting) {
        return;
    }
    if (psk_reopened(a) && (psk_capture_present(a) || a->tl.src == PSK_TL_STORED)) {
        /* another saved capture or a recording on the screen: closed (its
         * file stays) */
        psk_session_discard(a->session);
        a->discarding = psk_session_active(a->session);
        back_to_setup(a);
    }
    if (psk_capture_present(a)) {
        return; /* a capture in memory: DISCARD or NEW CAPTURE first */
    }
    psk_ssheet_hide(a);
    a->cap_view = false;
    a->notice[0] = '\0';
    if (!psk_new_helper(a)) {
        psk_paint_tabs(a);
        psk_live_paint(a, PSK_CHANGED_STATE);
        return;
    }
    psk_tl_reset(a);
    a->run_rec = false;
    a->model->reopening = true;
    snprintf(a->reopen_name, sizeof(a->reopen_name), "%s", name);
    a->reopen_export = export;
    a->keep = PPC_KEEP_HEADERS;
    a->starting = true;
    a->pending_start = true;
    LOG_INFO("packetshark: reopening a saved capture");
    psk_paint_tabs(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
}

/* The network intelligence's lists (M12.1): asked for when the overview or
 * a sheet that shows them comes up, and once a second while it shows and
 * the capture runs. Never otherwise: LIVE's own line needs only the totals
 * the helper sends by itself. */
static void net_poll(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    int64_t now = psk_now();
    bool running = m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD;
    /* The session summary (R1.1) names the first findings of a stopped
     * capture: the lists are asked for once when it stopped (net_due). */
    bool wanted = psk_net_shown(a) ||
                  (psk_dsheet_shown(a) && a->ds_kind >= PSK_DIAG_KINDS && a->ds_kind != PSK_DIAG_PORT) ||
                  (psk_summary_shown(a) && !running && !m->air);
    /* PORT's ROUTERS names the IPv4 router a DHCP server gave: the lists
     * once when PORT opens, not each second (PORT asks for its own). */
    bool port_once = psk_port_shown(a) && !m->air && a->net_due;

    if ((!wanted && !port_once) || !psk_capture_present(a)) {
        return;
    }
    if (a->net_asked && now - a->net_sent_ms >= PSK_NET_REFRESH_MS) {
        a->net_due = true; /* the helper had no room for the answer then */
    }
    if (!a->net_due && !(running && now - a->net_sent_ms >= PSK_NET_REFRESH_MS)) {
        return;
    }
    if (now - a->net_sent_ms < 200) {
        return; /* one asked for a moment ago is on its way */
    }
    if ((m->air ? psk_session_air(a->session, a->model) : psk_session_net(a->session, a->model)) == 0) {
        a->net_due = false;
        a->net_asked = true;
        a->net_sent_ms = now;
    }
}

/* PORT's lists (protocol 11): asked for when the tab or one of its sheets
 * comes up, and once a second while it shows and the capture runs, as the
 * network overview's are. Never otherwise: LIVE's PORT line and the summary
 * need only the totals and the identity the helper sends by itself. */
static void port_poll(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    int64_t now = psk_now();
    bool running = m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD;
    bool wanted = psk_port_shown(a) || (psk_dsheet_shown(a) && a->ds_kind == PSK_DIAG_PORT);

    if (!wanted || !psk_capture_present(a) || m->air) {
        return;
    }
    if (a->port_asked && now - a->port_sent_ms >= PSK_NET_REFRESH_MS) {
        a->port_due = true; /* the helper had no room for the answer then */
    }
    if (!a->port_due && !(running && now - a->port_sent_ms >= PSK_NET_REFRESH_MS)) {
        return;
    }
    if (now - a->port_sent_ms < 200) {
        return; /* one asked for a moment ago is on its way */
    }
    if (psk_session_port(a->session, a->model) == 0) {
        a->port_due = false;
        a->port_asked = true;
        a->port_sent_ms = now;
    }
}

/* ---- marks and their evidence (N1.0, docs/apps/PACKETSHARK.md §4d) ----------------------- */

static void ev_ask(struct psk_app *a)
{
    /* The mark's comparisons (N1.2) ride along: after against before, and
     * before against its reference. */
    psk_session_intel(a->session, a->model, a->ev_id, 1);
    psk_session_intel(a->session, a->model, a->ev_id, 0);
    if (psk_session_evid(a->session, a->model, a->ev_id) == 0) {
        a->ev_due = false;
        a->ev_asked = true;
        a->ev_sent_ms = psk_now();
    } else {
        a->ev_due = true;
    }
}

/* MARK: this moment of the capture. The helper sets the mark and says so at
 * once; its evidence is asked for in the same breath, and the page opens
 * when that is here, so the tap is answered with what was seen and not with
 * an empty page. The capture goes on as it was: nothing else is sent. */
void psk_mark(struct psk_app *a)
{
    if (!psk_mark_offered(a) || a->mark_wait || a->model->state == PPC_STATE_SAVING) {
        return;
    }
    if (psk_session_mark(a->session) != 0) {
        return;
    }
    a->mark_wait = true;
    a->mark_got = false;
    a->mark_sent_ms = psk_now();
    a->ev_id = 0; /* the newest: the one being set */
    a->ev_fresh = false;
    ev_ask(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
}

void psk_ev_go(struct psk_app *a, uint32_t id)
{
    if (!psk_capture_present(a) || a->model->nmarks == 0) {
        return;
    }
    /* What the page last showed stays until the answer is here, a poll or
     * two later: no empty page in between. */
    a->ev_id = id;
    ev_ask(a);
    if (psk_evp_shown(a)) {
        lv_obj_scroll_to_y(a->ev_page, 0, LV_ANIM_OFF);
    } else {
        psk_evp_show(a, true);
    }
}

/* A mark that was just set, with its evidence or without: on the screen.
 * Its page may be what LIVE shows already (MARK is on it too): then it is
 * that page, from its top. */
static void mark_opens(struct psk_app *a)
{
    a->mark_wait = false;
    if (psk_tlp_shown(a)) {
        /* RECORDER: marked from the timeline, which shows it; its evidence
         * is a tap on the marks' count away */
        a->tl.hist_due = true;
        psk_live_paint(a, PSK_CHANGED_STATE);
        return;
    }
    if (psk_evp_shown(a)) {
        lv_obj_scroll_to_y(a->ev_page, 0, LV_ANIM_OFF);
        psk_evp_paint(a);
        psk_live_paint(a, PSK_CHANGED_STATE);
    } else {
        psk_evp_show(a, true);
    }
}

/* The list stands at a packet: not following, that packet at its top. */
static void list_at(struct psk_app *a, uint32_t seq)
{
    if (!seq) {
        return;
    }
    a->follow = false;
    a->top_seq = seq;
    a->jump = PSK_JUMP_SEQ;
    a->window_due = true;
    a->window_inflight = false;
}

void psk_ev_packet(struct psk_app *a, uint32_t seq)
{
    if (!seq || !psk_capture_present(a)) {
        return;
    }
    /* The packet alone, in the inspector; the list shows everything and
     * stands at it, so the arrows walk its neighbours. */
    psk_set_view_diag(a, PPC_CLASSES_ALL, "", 0, false, 0, 0);
    list_at(a, seq);
    psk_open_packet(a, seq, 0);
}

void psk_ev_packets(struct psk_app *a)
{
    const struct psk_evidence *ev = &a->model->ev;
    uint32_t seq;

    if (!psk_capture_present(a) || !a->model->have_ev) {
        return;
    }
    /* Where the evidence shown begins: its oldest observation, or the mark
     * itself when it has none before. */
    seq = ev->nobs[0] ? ev->obs[0][0].seq : ev->nobs[1] ? ev->obs[1][0].seq : ev->head.seq;
    psk_set_view_diag(a, psk_ev_classes(), "", 0, false, 0, 0);
    list_at(a, seq);
    psk_select_tab(a, PSK_TAB_PACKETS);
}

/* A mark's evidence is asked for while its page shows: each second while
 * the window after the mark is filling, then at a slower beat for what the
 * buffer still holds of its packets, and once when the capture changes
 * state. Never otherwise. A tap on MARK that is still waiting is settled
 * here too: the page opens without its evidence when that is late, and MARK
 * is offered again when the helper never answered. */
static void ev_poll(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    int64_t now = psk_now();
    bool running = m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD;
    bool filling;

    if (a->mark_wait && a->mark_got && now - a->mark_sent_ms >= PSK_MARK_OPEN_MS) {
        mark_opens(a);
    } else if (a->mark_wait && !a->mark_got && now - a->mark_sent_ms >= PSK_MARK_WAIT_MS) {
        a->mark_wait = false;
        psk_live_paint(a, PSK_CHANGED_STATE);
    }
    if ((!psk_evp_shown(a) && !a->mark_wait) || !psk_capture_present(a)) {
        return;
    }
    filling = !a->ev_fresh || !m->have_ev || (m->ev.win[1].flags & PPC_EVW_OPEN) != 0;
    if (a->ev_asked && now - a->ev_sent_ms >= PSK_EV_REFRESH_MS) {
        a->ev_due = true; /* the helper had no room for the answer then */
    }
    if (!a->ev_due && !(running && now - a->ev_sent_ms >= (filling ? PSK_EV_REFRESH_MS : PSK_EV_SLOW_MS))) {
        return;
    }
    if (now - a->ev_sent_ms < 200) {
        return; /* one asked for a moment ago is on its way */
    }
    ev_ask(a);
}

/* What the poll brought, beyond painting. */
static void start_failed(struct psk_app *a);
static void back_to_setup(struct psk_app *a);

static void react(struct psk_app *a, uint64_t changed)
{
    struct psk_model *m = a->model;

    if (psk_tl_early(a, changed)) {
        return; /* RECORDER: a recording could not be opened; said */
    }
    if (a->pending_start && m->hello && m->state == PPC_STATE_IDLE && a->reopen_name[0]) {
        /* R5: a saved capture, by its name, instead of an interface */
        a->pending_start = false;
        a->run_full = false;
        a->run_limit_s = 0;
        if (psk_session_reopen(a->session, a->reopen_name) != 0) {
            snprintf(a->notice, sizeof(a->notice), "THE SAVED CAPTURE COULD NOT BE REOPENED");
            a->starting = false;
            a->reopen_name[0] = '\0';
            psk_session_discard(a->session);
        }
    }
    if (a->pending_start && m->hello && m->state == PPC_STATE_IDLE) {
        const struct psk_iface *f = a->sel >= 0 ? &a->ifs[a->sel] : NULL;

        a->pending_start = false;
        /* What this capture is asked for, kept as it is sent (the setup
         * rows take no tap from START on, psk_option). */
        a->run_full = a->keep == PPC_KEEP_FULL && !a->run_rec;
        a->stay = a->stay && !(f && f->air);
        a->run_names = a->names && f && !f->air && !a->run_rec && !a->run_live && !a->by_companion;
        if (a->run_names && psk_session_names(a->session) != 0) {
            f = NULL;
        }
        if (f && a->run_mirror) {
            psk_promisc_begin(f->name); /* how the interface is before it (rule 87) */
        }
        a->run_limit_s = a->run_rec ? psk_rec_dur_s(a->rec.dur) : psk_limit_min[a->limit_idx] * 60u;
        if (f && a->run_live && psk_session_live(a->session, a->lv.token, a->lv.client, a->lv.cport, a->lv.server, a->lv.sport) != 0) {
            f = NULL;
        }
        if (f && a->run_rec) {
            /* RECORDER: HEADERS, a mirror port's when that was answered, with its duration, its
             * budget and WHEN FULL (ADR-016 amendment 10, rules 58 to 62) */
            if (psk_session_record(a->session, f->name, a->run_mirror, a->cfilter, a->run_limit_s, psk_rec_budget_mib(a->rec.budget),
                                        a->rec.roll) != 0) {
                f = NULL;
            }
        } else if (f && f->air) {
            /* AIR (protocol 8): the plan chosen on setup, no filter, never promiscuous */
            struct ppc_air_plan plan;

            if (psk_air_plan_of(a->air_plan, &plan) != 0 ||
                psk_session_capture_air(a->session, f->name, a->run_full ? PPC_KEEP_FULL : PPC_KEEP_HEADERS,
                                        a->run_limit_s, &plan) != 0) {
                f = NULL;
            }
        }
        if (!f || (!f->air && !a->run_rec && psk_session_capture(a->session, f->name, a->run_full ? PPC_KEEP_FULL : PPC_KEEP_HEADERS,
                                                  a->run_mirror, a->cfilter, a->run_limit_s) != 0)) {
            snprintf(a->notice, sizeof(a->notice), "THE CAPTURE COULD NOT START");
            a->starting = false;
            start_failed(a);
            psk_session_discard(a->session);
        }
    }
    if ((changed & PSK_CHANGED_EXITED) || ((changed & PSK_CHANGED_STATE) && m->state == PPC_STATE_STOPPED)) {
        psk_promisc_ended();
    }
    if (a->starting && m->had_capture && m->state != PPC_STATE_IDLE) {
        a->starting = false;
        LOG_INFO("packetshark: capturing on %s", m->iface);
        /* LIVE from its top: setup may have been scrolled to its options, and
         * the first panel (a recording's) would start out of sight */
        lv_obj_scroll_to_y(a->page[PSK_TAB_LIVE], 0, LV_ANIM_OFF);
        /* A new helper knows no view: tell it the list's, and the display
         * filter's expression (protocol 13), which the person keeps. */
        reset_list(a);
        send_view(a);
        if (a->vexpr[0]) {
            psk_vexpr_apply(a, a->vexpr);
        }
    }
    if (changed & PSK_CHANGED_VEXPR) {
        vexpr_arrived(a);
    }
    if (changed & PSK_CHANGED_EXPORT) {
        if (m->xp_phase == PSK_XP_DONE) {
            LOG_INFO("packetshark: an export was written");
            psk_saves_refresh(a);
        } else if (m->xp_phase == PSK_XP_FAIL) {
            LOG_WARN("packetshark: an export was not written (%s)", m->xp.name);
        }
        psk_xsheet_paint(a);
    }
    if (a->reopen_export && psk_export_offered(a)) {
        /* EXPORT… on a capture in CAPTURES: reopened and read, the sheet */
        a->reopen_export = false;
        psk_export_open(a, PSK_XO_CAPTURES, NULL);
    }
    if ((changed & PSK_CHANGED_ERROR) && !a->starting && a->reopen_name[0] && strcmp(m->err_code, "badfile") == 0) {
        /* R5: the file was cut short or damaged part of the way: rejected,
         * nothing of it offered as whole; back to setup, saying why */
        snprintf(a->notice, sizeof(a->notice), "%s", refusal(m->err_code));
        LOG_WARN("packetshark: a saved capture was rejected (badfile)");
        a->reopen_name[0] = '\0';
        psk_session_discard(a->session);
        a->discarding = psk_session_active(a->session);
        back_to_setup(a);
        return;
    }
    if ((changed & PSK_CHANGED_ERROR) && a->starting) {
        /* The helper refused to start: say why on the setup screen and let
         * the idle helper go. */
        if (strcmp(m->err_code, "tuner") == 0 && m->err_text[0]) {
            /* the tuner's own reason: an adapter in use, a driver not verified */
            snprintf(a->notice, sizeof(a->notice), "%s: %.48s", refusal(m->err_code), m->err_text);
            for (char *c = a->notice; *c; c++) {
                if (*c >= 'a' && *c <= 'z') {
                    *c = (char)(*c - 'a' + 'A');
                }
            }
        } else {
            const char *rec = a->run_rec ? psk_rec_refusal(m->err_code, false) : NULL;

            snprintf(a->notice, sizeof(a->notice), "%s", rec ? rec : refusal(m->err_code));
        }
        a->run_rec = false;
        LOG_WARN("packetshark: capture refused (%s)", m->err_code);
        a->starting = false;
        a->reopen_name[0] = '\0';
        a->pending_start = false;
        start_failed(a);
        psk_session_discard(a->session);
    }
    if ((changed & PSK_CHANGED_ERROR) && !a->starting) {
        if (strcmp(m->err_code, "busy") == 0) {
            /* The helper's queue was full: ask again shortly. */
            a->window_inflight = false;
            a->window_due = true;
            a->retry_ms = psk_now() + 150;
        } else if (strcmp(m->err_code, "gone") == 0 && a->insp_seq) {
            snprintf(a->insp_note, sizeof(a->insp_note), "! THE PACKET HAS LEFT THE BUFFER");
        } else if (strcmp(m->err_code, "pins") == 0) {
            snprintf(a->insp_note, sizeof(a->insp_note), "! EVERY PIN IS TAKEN · UNPIN ONE FIRST");
        } else if (strcmp(m->err_code, "nomark") == 0) {
            /* The mark asked for is no longer held (a capture keeps its
             * newest eight): the newest one instead. */
            a->ev_id = 0;
            a->ev_asked = false;
            a->ev_due = true;
        } else if (strcmp(m->err_code, "state") == 0 && a->mark_wait && !a->mark_got) {
            a->mark_wait = false; /* no mark was set: MARK is offered again */
        } else if (strcmp(m->err_code, "noflow") == 0 && a->fw_id) {
            /* The sheet's flow has left the helper's table (protocol 12):
             * the sheet says so, and stops asking. */
            a->fw_gone = true;
            a->fw_asked = false;
            psk_fw_paint(a);
        }
    }
    if (changed & PSK_CHANGED_MARK) {
        if (a->mark_wait) {
            /* The app's own: its evidence was asked for with it. */
            a->mark_got = true;
            a->ev_id = m->last_mark.id;
        } else {
            a->ev_due = true; /* which mark of how many: the page's head follows */
        }
    }
    if (changed & PSK_CHANGED_INTEL) {
        psk_evp_paint(a);
        psk_live_paint(a, PSK_CHANGED_STATE);
    }
    if (changed & PSK_CHANGED_EVID) {
        a->ev_asked = false;
        a->ev_fresh = true;
        if (a->ev_id == 0) {
            a->ev_id = m->ev.head.id; /* the newest, by its number from here on */
        }
        if (a->mark_wait && a->mark_got && m->ev.head.id == a->ev_id) {
            /* The mark just set, with what was seen around it. */
            mark_opens(a);
        } else if (psk_evp_shown(a)) {
            psk_evp_paint(a);
        }
    }
    if (changed & PSK_CHANGED_ROWS) {
        rows_arrived(a);
    }
    if (changed & PSK_CHANGED_PACKET) {
        a->insp_note[0] = '\0';
        a->insp_seq = m->pkt.head.seq;
        a->sel_seq = m->pkt.head.seq;
        if (a->key_nav) {
            keep_selected_in_view(a);
        }
    }
    if ((changed & PSK_CHANGED_SAVE) && m->save != PSK_SAVE_RUNNING) {
        if (m->save == PSK_SAVE_DONE) {
            LOG_INFO("packetshark: the capture was saved");
        } else {
            LOG_WARN("packetshark: the capture was not saved (%s)", m->save_fail);
        }
        psk_saves_refresh(a);
    }
    if (changed & PSK_CHANGED_PINS) {
        pins_changed(a);
    }
    if (changed & PSK_CHANGED_STATE) {
        a->net_due = true; /* a capture that stopped: its last word */
        a->ev_due = true;  /* and its windows close where it stopped */
        a->port_due = true;
        a->flow_due = true;
        a->fw_due = true;
    }
    /* FLOW (protocol 12): each answer whole, the page and the sheet painted
     * while they show; ITS FLOW's answer opens the sheet. */
    if (changed & PSK_CHANGED_FLOWS) {
        a->flow_asked = false;
    }
    if (changed & PSK_CHANGED_FLOWONE) {
        a->fw_asked = false;
        if (a->fw_id && a->model->flow1.d.row.id == a->fw_id) {
            a->fw_row = a->model->flow1.d.row;
            a->fw_gone = false;
        }
    }
    if (changed & PSK_CHANGED_FLOWOF) {
        flowof_arrived(a);
    }
    {
        /* A capture's second: "LAST PACKET AT" and the durations follow. */
        bool second = (changed & PSK_CHANGED_STATS) && (int64_t)(m->c.elapsed_ms / 1000u) != a->fl.paint_s;

        if (((changed & (PSK_CHANGED_FLOWANY | PSK_CHANGED_STATE | PSK_CHANGED_NETLIST | PSK_CHANGED_PORTLIST)) ||
             second) &&
            psk_flows_shown(a)) {
            psk_flows_paint(a);
        }
        if (((changed & (PSK_CHANGED_FLOWONE | PSK_CHANGED_FLOW | PSK_CHANGED_STATE)) || second) && psk_fw_shown(a)) {
            psk_fw_paint(a);
            a->fl.paint_s = (int64_t)(m->c.elapsed_ms / 1000u);
        }
    }
    if (changed & (PSK_CHANGED_NETLIST | PSK_CHANGED_AIRLIST)) {
        a->net_asked = false;
    }
    if (changed & PSK_CHANGED_PORTLIST) {
        a->port_asked = false;
    }
    /* PORT (protocol 11): its page while it shows - the time listened and
     * "12 S AGO" follow the stats line, a second at a time - and its sheet
     * while that shows. */
    if (((changed & (PSK_CHANGED_PORT | PSK_CHANGED_PORTLIST | PSK_CHANGED_STATE | PSK_CHANGED_NETLIST |
                     PSK_CHANGED_MEDIUM)) ||
         ((changed & PSK_CHANGED_STATS) && (int64_t)(m->c.elapsed_ms / 1000u) != a->pt_paint_s)) &&
        psk_port_shown(a)) {
        psk_port_paint(a);
    }
    if ((changed & (PSK_CHANGED_PORT | PSK_CHANGED_PORTLIST | PSK_CHANGED_STATE)) && psk_dsheet_shown(a) &&
        a->ds_kind == PSK_DIAG_PORT) {
        psk_dsheet_paint(a);
    }
    if ((changed & PSK_CHANGED_REF)) {
        psk_ref_saved(a);
        psk_refsheet_paint(a);
    }
    if ((changed & (PSK_CHANGED_STATE | PSK_CHANGED_EXITED)) && psk_refsheet_shown(a) && !psk_ref_offered_now(a)) {
        psk_refsheet_show(a, false); /* the capture it was about is gone */
    }
    if ((changed & (PSK_CHANGED_AIR | PSK_CHANGED_AIRLIST | PSK_CHANGED_MEDIUM)) && psk_net_shown(a)) {
        psk_net_paint(a);
    }
    if ((changed & (PSK_CHANGED_DIAG | PSK_CHANGED_STATE | PSK_CHANGED_EXITED | PSK_CHANGED_NET | PSK_CHANGED_NETLIST)) &&
        psk_dsheet_shown(a)) {
        psk_dsheet_paint(a);
    }
    if ((changed & (PSK_CHANGED_DIAG | PSK_CHANGED_STATE | PSK_CHANGED_NET | PSK_CHANGED_NETLIST)) && psk_net_shown(a)) {
        psk_net_paint(a);
    }
    if (changed & PSK_CHANGED_EXITED) {
        bool bad = m->exit != PSK_EXIT_NORMAL;

        reset_list(a);
        /* an export is of the capture that went with the helper */
        psk_xsheet_show(a, false);
        a->reopen_export = false;

        a->discarding = false;

        if (m->exit == PSK_EXIT_VERSION) {
            /* A helper of another install (ppc_proto.h, lockstep): said
             * once, by protocol numbers only. */
            LOG_WARN("packetshark: the capture helper speaks protocol %d, this shell needs %d; "
                     "they are installed together",
                     m->exit_value, PPC_PROTO_VERSION);
        }
        if (a->starting || a->pending_start) {
            a->starting = false;
            a->pending_start = false;
            start_failed(a);
            if (bad && !a->notice[0]) {
                char why[PSK_EXIT_TEXT_MAX];

                snprintf(a->notice, sizeof(a->notice), "%s",
                         m->exit == PSK_EXIT_START     ? "THE CAPTURE HELPER IS NOT INSTALLED"
                         : m->exit == PSK_EXIT_VERSION ? psk_exit_text(m->exit, m->exit_value, why, sizeof(why))
                                                       : "THE CAPTURE HELPER DID NOT ANSWER");
            }
        }
        if (bad && m->had_capture) {
            char why[PSK_EXIT_TEXT_MAX];

            /* The packets went with it (D10). Said on screen, logged here
             * without a word of what was captured. */
            a->failed_view = true;
            LOG_WARN("packetshark: the capture helper ended: %s",
                     psk_exit_text(m->exit, m->exit_value, why, sizeof(why)));
        }
        if (a->sheet_kind == PSK_SHEET_DISCARD || a->sheet_kind == PSK_SHEET_NEW ||
            a->sheet_kind == PSK_SHEET_LEAVE || a->sheet_kind == PSK_SHEET_STRETCH) {
            psk_sheet_hide(a);
        }
        read_ifaces(a);
    }
    psk_tl_late(a, changed); /* RECORDER */
}

static void layout(struct psk_app *a);
static int psk_back(void *priv);

/* A display refresh while the app is open: render and flush (B5). */
static void on_refresh(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    if (lv_event_get_code(e) == LV_EVENT_REFR_START) {
        a->frame_start_us = now_us();
    } else if (a->frame_start_us) {
        int64_t d = now_us() - a->frame_start_us;

        if (d > a->worst_frame_us) {
            a->worst_frame_us = d;
        }
        a->frame_start_us = 0;
    }
}

static void log_cost(struct psk_app *a)
{
    if (psk_now() < a->next_cost_log_ms) {
        return;
    }
    a->next_cost_log_ms = psk_now() + COST_LOG_MS;
    if (a->worst_poll_us || a->worst_frame_us) {
        LOG_DEBUG("packetshark: worst poll %lld us, worst frame %lld us in the last minute",
                  (long long)a->worst_poll_us, (long long)a->worst_frame_us);
        a->worst_poll_us = 0;
        a->worst_frame_us = 0;
    }
}

/* ---- what the app says of its capture to the shell's listeners ------------------------------ */

/* The figures of what the screen shows (psk_remote.h says what can be in
 * them): the error panel, a capture, or setup. */
static void remote_figures(const struct psk_app *a, struct psk_remote_figures *f)
{
    /* R5: a reopened capture is local and offline: a listener is told of
     * none (ADR-016 amendment 6, accepted 2026-12-02). */
    enum psk_remote_phase phase = a->failed_view                                ? PSK_REMOTE_ENDED
                                  : psk_capture_present(a) && !psk_reopened(a) ? PSK_REMOTE_CAPTURE
                                                                              : PSK_REMOTE_IDLE;

    psk_remote_take(a->model, phase, a->run_full, a->run_limit_s, a->by_companion, f);
    if (f->state == PSK_RS_IDLE && a->req_outcome) {
        /* A start request that came to nothing: setup says why, until it
         * has been said to the listeners (announce). */
        f->reason = a->req_outcome;
    }
    /* Where a start request stands, for an asker that reads and does not
     * listen: up now, or how the last one ended (until the next request or
     * capture). */
    f->request = a->sheet_kind == PSK_SHEET_REQUEST ? PSK_RQ_SHOWN : a->req_last;
}

/* The person's own interface and time limit, as they were before START on
 * a request's sheet chose others for one capture. */
static void request_restore(struct psk_app *a)
{
    if (a->req_saved) {
        a->req_saved = false;
        a->limit_idx = a->req_saved_limit;
        snprintf(a->chosen, sizeof(a->chosen), "%s", a->req_saved_chosen);
    }
}

/* START on a request's sheet is taken only once the sheet has been up for
 * PSK_REQUEST_SETTLE_MS. */
static bool request_settled(const struct psk_app *a)
{
    return psk_now() >= a->req_shown_ms && psk_now() - a->req_shown_ms >= PSK_REQUEST_SETTLE_MS;
}

/* A start request ends without a capture: refused, or nobody answered
 * (outcome 0: it ends unsaid, as a capture the person started themselves
 * took its place). */
static void request_over(struct psk_app *a, unsigned outcome)
{
    a->req_client[0] = '\0';
    a->req_token[0] = '\0';
    a->req_last = outcome == PSK_RR_REFUSED ? PSK_RQ_REFUSED : outcome == PSK_RR_TIMEOUT ? PSK_RQ_TIMEOUT : PSK_RQ_NONE;
    a->req_iface[0] = '\0';
    a->req_limit_s = 0;
    a->req_deadline_ms = 0;
    a->by_companion = false;
    a->req_outcome = (uint8_t)outcome;
}

/* The capture a start request's START began did not come to be (the helper
 * is missing, refused it, or went): the request is refused after all. */
static void start_failed(struct psk_app *a)
{
    if (a->run_live) {
        a->run_live = false;
        a->lv.state = PSK_LV_FAILED;
        snprintf(a->lv.why, sizeof(a->lv.why), "%s", a->notice);
        request_restore(a);
    }
    if (a->by_companion) {
        request_over(a, PSK_RR_REFUSED);
        request_restore(a);
    }
}

static bool live_settled(const struct psk_app *a)
{
    return psk_now() >= a->lv.shown_ms && psk_now() - a->lv.shown_ms >= PSK_REQUEST_SETTLE_MS;
}

/* A live request's sheet, as request_watch() has a companion's: it goes when
 * nobody answers, when a capture comes to be under it, and at once when the
 * unit is locked or an alarm comes over the app. */
static void live_watch(struct psk_app *a)
{
    psk_button_look(a->sheet_go, false, live_settled(a));
    if (a->starting || psk_capture_present(a) || !pocketos_shell_app_in_front()) {
        psk_sheet_hide(a);
        a->lv.state = PSK_LV_REFUSED;
    } else if (psk_now() < a->lv.shown_ms || psk_now() - a->lv.shown_ms >= PSK_REQUEST_MS) {
        psk_sheet_hide(a);
        a->lv.state = PSK_LV_TIMEOUT;
    }
}

/* The request's sheet while it is up: gone after PSK_REQUEST_MS, and gone
 * at once when the unit is locked or an alarm comes over the app - nobody
 * who finds the unit later is shown a START they did not see asked for. */
static void request_watch(struct psk_app *a)
{
    if (a->sheet_kind == PSK_SHEET_LIVE) {
        live_watch(a);
        return;
    }
    if (a->sheet_kind != PSK_SHEET_REQUEST) {
        return;
    }
    psk_button_look(a->sheet_go, false, request_settled(a));
    if (a->starting || psk_capture_present(a)) {
        /* A capture came to be under the sheet (START on the setup screen
         * was already under a finger): the sheet no longer asks anything. */
        psk_sheet_hide(a);
        request_over(a, 0);
    } else if (!pocketos_shell_app_in_front()) {
        psk_sheet_hide(a);
        request_over(a, PSK_RR_REFUSED);
    } else if (psk_now() >= a->req_deadline_ms || a->req_deadline_ms - psk_now() > PSK_REQUEST_MS) {
        /* (the second: the tick counter wrapped, and the deadline with it) */
        psk_sheet_hide(a);
        request_over(a, PSK_RR_TIMEOUT);
    }
}

/* ADR-016 rule 20: the header says that a companion is reading while one
 * asks, and stops saying it PSK_READER_MS after the last request. */
static void reader_watch(struct psk_app *a)
{
    bool reading = a->reader_seen && psk_now() >= a->reader_ms && psk_now() - a->reader_ms < PSK_READER_MS;

    if (reading != a->reading) {
        a->reading = reading;
        if (!reading) {
            a->reader_seen = false;
        }
        psk_live_paint(a, PSK_CHANGED_STATE);
    }
}

/* capture.state on a change and capture.stats once a second while a capture
 * runs: at most one event a poll, as psk_remote_due() says (it bounds them).
 * The shell passes an event on only while this app is in front; one it did
 * not pass on is tried again. */
static void announce(struct psk_app *a)
{
    struct psk_remote_figures f;
    int64_t now = psk_now();
    unsigned due;
    cJSON *data;
    bool raised;

    if (!pocketos_shell_app_in_front()) {
        /* Locked, or an alarm over the app: nothing would be passed on, so
         * nothing is made. What changed meanwhile is due when it is back. */
        return;
    }
    remote_figures(a, &f);
    due = psk_remote_due(&a->emit, &f, now);
    if (!due || (due == PSK_REMOTE_DUE_STATS && !a->reading)) {
        /* Figures go out only while the header says a companion is reading
         * (rule 20; reader_watch): nobody is sent figures unmarked. They
         * stay due, and go when somebody asks again. */
        return;
    }
    data = due == PSK_REMOTE_DUE_STATE ? psk_remote_state_json(&f) : psk_remote_json(&f);
    raised = data && pocketos_shell_app_event(due == PSK_REMOTE_DUE_STATE ? "capture.state" : "capture.stats", data);
    psk_remote_tried(&a->emit, due, &f, now, raised);
    if (raised && due == PSK_REMOTE_DUE_STATE && f.state == PSK_RS_IDLE && a->req_outcome) {
        /* The request's outcome has been said, once. Setup is plain setup
         * again, and that is not a second event. */
        a->req_outcome = 0;
        a->emit.reason = PSK_RR_NONE;
    }
}

/* ---- a turn of the display while packets are in memory (app.h) ------------------------------ *
 *
 * A turn of the display restarts the screen, and this app with it, so a
 * capture whose packets are in memory holds it off (pocketos_shell_hold_turn):
 * the captures LEAVE asks about (psk_back) - capturing, held, saving, stopped
 * - and not setup, an error panel or a reopened file, which is on disk. A
 * turn that then waits is said once a hold, on the TURN sheet. KEEP CAPTURE
 * (or Back) leaves it waiting. TURN NOW lets it go with the capture still
 * in hand: the shell's restart closes the app, and the capture goes as
 * LEAVE's does - should the restart not come (the turn put back in that
 * moment), the capture is held again after PSK_TURN_NOW_MS. Whatever ends
 * the capture - DISCARD, NEW CAPTURE, a helper that ends - lets the turn go
 * too, and leaving the app does (the shell ends a hold as the app closes). */
static bool turn_worth_holding(const struct psk_app *a)
{
    return psk_model_has_packets(a->model) && !a->discarding && !a->failed_view && !psk_reopened(a) &&
           !(a->turn_now_ms && psk_now() - a->turn_now_ms < PSK_TURN_NOW_MS);
}

static void turn_watch(struct psk_app *a)
{
    bool hold = turn_worth_holding(a);

    if (hold != a->turn_held) {
        a->turn_held = hold;
        if (!hold) {
            a->turn_told = false;
        }
        pocketos_shell_hold_turn(hold);
    }
    if (a->sheet_kind == PSK_SHEET_TURN) {
        if (!hold || !pocketos_shell_turn_waiting()) {
            psk_sheet_hide(a); /* the capture or the turn went: the sheet would say nothing true */
        }
    } else if (hold && !a->turn_told && a->sheet_kind == PSK_SHEET_NONE && pocketos_shell_turn_waiting()) {
        a->turn_told = true;
        psk_sheet_show(a, PSK_SHEET_TURN);
    }
}

/* ---- KEEP RUNNING WHEN I LEAVE (ADR-016 amendment 11) ----------------------------------------- */

bool psk_stay_offered(const struct psk_app *a)
{
    bool here = psk_capture_present(a);

    return here ? !a->model->air && !psk_reopened(a) : !(a->sel >= 0 && a->sel < a->nifs && a->ifs[a->sel].air);
}

void psk_stay_toggle(struct psk_app *a)
{
    if (a->starting) {
        return; /* START has been tapped (psk_option) */
    }
    if (!psk_stay_offered(a)) {
        snprintf(a->notice, sizeof(a->notice), "AIR ENDS WHEN YOU LEAVE");
    } else {
        a->stay = !a->stay;
    }
    psk_paint_options(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
}

bool psk_stays(const struct psk_app *a)
{
    const struct psk_model *m = a->model;

    if (!a->stay || a->starting || a->discarding || a->failed_view || !psk_capture_present(a) || !psk_stay_offered(a) ||
        !psk_session_active(a->session) || (a->turn_now_ms && psk_now() - a->turn_now_ms < PSK_TURN_NOW_MS)) {
        return false;
    }
    switch (m->state) {
    case PPC_STATE_CAPTURING:
    case PPC_STATE_HOLD:
    case PPC_STATE_SAVING:
        return true;
    case PPC_STATE_STOPPED:
        /* A recording is on the card, a saved capture in its file. */
        return !a->run_rec && m->save != PSK_SAVE_DONE;
    default:
        return false;
    }
}

static void remote_go(struct psk_app *a);

/* The screen may go dark over it, by the timer too (rule 78). */
static void stay_watch(struct psk_app *a)
{
    bool runs = psk_stays(a) && (a->model->state == PPC_STATE_CAPTURING || a->model->state == PPC_STATE_HOLD);

    a->stay_ran |= runs;
    /* Nor does a capture a phone started, once it has stopped, hold the screen
     * on: there may be nobody here to put it out. */
    runs |= a->by_companion && psk_capture_present(a) && a->model->state == PPC_STATE_STOPPED;
    if (runs != a->dark_let) {
        a->dark_let = runs;
        pocketos_shell_let_dark(runs);
    }
}

static void on_poll(lv_timer_t *t)
{
    struct psk_app *a = lv_timer_get_user_data(t);
    int64_t t0 = now_us();
    int64_t c0 = cpu_us();
    uint64_t changed = psk_session_poll(a->session, a->model, psk_now()) | a->taken;

    a->taken = 0;
    react(a, changed);
    stay_watch(a);
    request_watch(a);
    remote_go(a);
    reader_watch(a);
    announce(a);
    turn_watch(a);
    if (a->back_pending) {
        /* The app's own back slab (wide): one level back, as the Back
         * action; at the top level the shell goes home. */
        a->back_pending = false;
        if (!psk_back(a)) {
            pocketos_shell_go_home();
            return;
        }
    }
    if (a->relayout) {
        /* Never inside a layout pass: the size event only marks it. */
        a->relayout = false;
        layout(a);
    }
    if (a->view == PSK_VIEW_SETUP && !a->starting && psk_now() >= a->next_ifs_ms) {
        int before = a->sel;
        int nbefore = a->nifs;

        read_ifaces(a);
        if (before != a->sel || nbefore != a->nifs) {
            changed |= PSK_CHANGED_STATE;
        }
        psk_paint_ifaces(a);
    }
    if (changed || a->state_due) {
        /* a new size or text size: the wide state's line and chip are fitted
         * again, measured afresh (paint_status takes state_due) */
        psk_live_paint(a, changed | (a->state_due ? PSK_CHANGED_STATE : 0));
    }
    if (changed || a->fit_due) {
        psk_live_fit(a);
    }
    psk_live_tick(a);
    psk_edge_place(a);
    psk_list_fit(a);
    list_poll(a);
    net_poll(a);
    port_poll(a);
    flow_poll(a);
    ev_poll(a);
    psk_tl_poll(a);
    psk_mark_fit(a);
    if (psk_net_shown(a) && a->nv_line_h != pocketui_role_line_height(POS_STYLE_VALUE)) {
        psk_net_paint(a); /* a new text size: its lines' heights follow */
    }
    if (psk_port_shown(a) && a->pt_line_h != pocketui_role_line_height(POS_STYLE_VALUE)) {
        psk_port_paint(a); /* a new text size: the port id's size is fitted again */
    }
    if (psk_flows_shown(a) && a->fl.line_h != pocketui_role_line_height(POS_STYLE_VALUE)) {
        psk_flows_paint(a); /* a new text size: the map's labels are placed again */
    }
    /* EVIDENCE OUT: lines broken between words for the room they had */
    if (psk_cap_shown(a) && a->cap.line_h != pocketui_role_line_height(POS_STYLE_VALUE)) {
        psk_cap_paint(a);
    }
    if (psk_xsheet_shown(a) && a->xs.line_h != pocketui_role_line_height(POS_STYLE_VALUE)) {
        psk_xsheet_paint(a);
    }
    /* RECORDER: the same for its sheet, its panel and the timeline */
    if (psk_recsheet_shown(a) && a->ru.line_h != pocketui_role_line_height(POS_STYLE_VALUE)) {
        psk_recsheet_paint(a);
    }
    if (a->view == PSK_VIEW_LIVE && a->cur == PSK_TAB_LIVE && a->ru.panel_line_h != pocketui_role_line_height(POS_STYLE_VALUE)) {
        psk_recpanel_paint(a);
    }
    if (psk_tlp_shown(a) && a->tl.line_h != pocketui_role_line_height(POS_STYLE_VALUE)) {
        psk_tlp_paint(a);
    }
    t0 = now_us() - t0;
    c0 = cpu_us() - c0;
    if (t0 > a->worst_poll_us) {
        a->worst_poll_us = t0;
    }
    if (c0 > a->worst_poll_cpu_us) {
        a->worst_poll_cpu_us = c0;
    }
    log_cost(a);
}

/* ---- actions ------------------------------------------------------------------------------ */

void psk_select_tab(struct psk_app *a, enum psk_tab t)
{
    if ((unsigned)t >= PSK_TAB_COUNT) {
        return;
    }
    if (t == PSK_TAB_INSPECT && a->wide) {
        t = PSK_TAB_PACKETS; /* the inspector is beside the list */
    }
    if (t == PSK_TAB_INSPECT && (a->insp_seq == 0 || !psk_capture_present(a))) {
        return; /* no packet has been opened */
    }
    if (t == PSK_TAB_PORT && !psk_port_offered(a)) {
        return; /* AIR has no PORT (protocol 11) */
    }
    if (t == PSK_TAB_FLOWS && !psk_flows_offered(a)) {
        return; /* nor FLOWS (protocol 12) */
    }
    if (t == PSK_TAB_LIVE && a->cur == PSK_TAB_LIVE) {
        a->ev_view = false; /* LIVE tapped on LIVE: its first face */
        a->cap_view = false;
        if (a->tl.view && a->tl.src == PSK_TL_STORED) {
            psk_tl_close(a); /* RECORDER: a timeline without packets has no LIVE of its own: setup */
        }
        a->tl.view = false;
    }
    if (t != a->cur) {
        psk_fm_show(a, false);
    }
    if (t != a->cur && psk_fw_shown(a)) {
        psk_fw_show(a, false); /* a flow sheet belongs to the page it was opened over */
    }
    a->cur = t;
    psk_paint_tabs(a);
    if (psk_flows_shown(a)) {
        a->flow_due = true;
        psk_flows_paint(a);
    }
    if (psk_net_shown(a)) {
        a->net_due = true;
        psk_net_paint(a);
    }
    if (psk_port_shown(a)) {
        a->port_due = true;
        a->net_due = true; /* the IPv4 router of ROUTERS: the network's lists, once */
        psk_port_paint(a);
    }
    if (psk_evp_shown(a)) {
        a->ev_due = true;
        psk_evp_paint(a);
    }
    if (psk_tlp_shown(a)) {
        /* RECORDER: LIVE's face again, as it was left */
        a->tl.hist_due = true;
        psk_tlp_paint(a);
    }
    if (t == PSK_TAB_PACKETS) {
        a->window_due = true;
        psk_list_fit(a);
    }
    psk_live_paint(a, PSK_CHANGED_STATE);
}

void psk_select_iface(struct psk_app *a, int index)
{
    if (a->starting) {
        return; /* START has been tapped: what it asked for is settled */
    }
    if (index >= 0 && index < a->nifs && psk_iface_usable(&a->ifs[index])) {
        a->sel = index;
        snprintf(a->chosen, sizeof(a->chosen), "%s", a->ifs[index].name);
        if (a->ifs[index].air && a->rec.on) {
            /* RECORDER: AIR is not recorded (rule 59): off, and said */
            a->rec.on = false;
            snprintf(a->notice, sizeof(a->notice), "%s", psk_rec_word(PSK_REC_W_AIR_OFF));
        }
        if (!psk_mirror_can(a)) {
            a->mirror = false; /* a mirror port is a cable's */
        }
        psk_paint_options(a); /* the third row is the filter, or AIR's channels */
        psk_live_paint(a, PSK_CHANGED_STATE);
    }
}

bool psk_names_can(const struct psk_app *a)
{
    return a->sel >= 0 && a->sel < a->nifs && !a->ifs[a->sel].air && !a->rec.on;
}

bool psk_mirror_can(const struct psk_app *a)
{
    return psk_mirror_offered && a->sel >= 0 && a->sel < a->nifs && !a->ifs[a->sel].wifi && !a->ifs[a->sel].air;
}

void psk_option(struct psk_app *a, int which)
{
    if (a->starting) {
        /* START has been tapped. A row changed now would show a choice the
         * capture was not started with: the rows wait until it is capturing
         * (and gone from the screen) or back on setup. */
        return;
    }
    switch (which) {
    case 0:
        if (a->keep == PPC_KEEP_FULL) {
            a->keep = PPC_KEEP_HEADERS;
        } else {
            psk_sheet_show(a, PSK_SHEET_FULL);
            return;
        }
        break;
    case 1:
        if (a->rec.on && !psk_rec_air(a)) {
            psk_rec_open(a); /* RECORDER: a recording has its own duration, on its sheet */
            return;
        }
        if (psk_limit_min[(a->limit_idx + 1) % PSK_LIMITS] == 0) {
            psk_sheet_show(a, PSK_SHEET_NOLIMIT);
            return;
        }
        a->limit_idx = (a->limit_idx + 1) % PSK_LIMITS;
        break;
    case 2:
        if (a->sel >= 0 && a->sel < a->nifs && a->ifs[a->sel].air) {
            /* AIR: the row is the channel plan (rule 28) */
            a->air_plan = (a->air_plan + 1u) % PSK_AIR_PLANS;
        } else {
            a->cfilter = (enum ppc_cfilter)((a->cfilter + 1) % PPC_CFILTER_COUNT);
        }
        break;
    case PSK_OPT_STAY:
        psk_stay_toggle(a);
        return;
    case PSK_OPT_NAMES:
        if (!psk_names_can(a)) {
            snprintf(a->notice, sizeof(a->notice), "NO SERVER NAMES IN A RECORDING OR AIR");
            psk_live_paint(a, PSK_CHANGED_STATE);
        } else {
            a->names = !a->names;
        }
        break;
    case PSK_OPT_PORT:
        if (!psk_mirror_can(a)) {
            return; /* promiscuous mode: not offered in this version, or not of this interface */
        }
        a->mirror = !a->mirror;
        break;
    default:
        return;
    }
    psk_paint_options(a);
}

static void back_to_setup(struct psk_app *a)
{
    a->reopen_name[0] = '\0';
    a->model->reopening = false; /* R5: the file is closed; the helper goes on its own */
    a->model->reopened = false;
    /* RECORDER: a recording was chosen for one START alone (rule 58), and no
     * timeline is open */
    psk_rec_setup_init(&a->rec);
    a->run_rec = false;
    psk_tl_reset(a);
    psk_saves_refresh(a);
    a->failed_view = false;
    a->starting = false;
    a->pending_start = false;
    a->by_companion = false;
    request_restore(a);
    /* FULL and no limit last one capture (ADR-016 rule 7, ARCHITECTURE §9). */
    a->keep = PPC_KEEP_HEADERS;
    a->stay = false; /* never remembered (amendment 11, rule 72) */
    a->mirror = false; /* nor is MIRROR (amendment 12) */
    a->names = false;  /* nor are SERVER NAMES (amendment 16, rule 105) */
    a->run_names = false;
    a->run_live = false;
    a->run_mirror = false;
    a->stay_ran = false;
    if (psk_limit_min[a->limit_idx] == 0) {
        a->limit_idx = LIMIT_DEFAULT;
    }
    read_ifaces(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
}

/* ---- reopening a saved capture (R5) ---------------------------------------------------------- *
 *
 * OPEN on a saved capture starts a new helper and asks it to replay the
 * file by its name (`reopen`, protocol 10); the helper checks it, confines
 * itself and reads it to its end, then says what its record held. The app
 * shows it as a stopped capture: LIVE's summary from the record, NETWORK,
 * PACKETS and INSPECT from the packets. Nothing is written (no SAVE), no
 * mark is taken, nothing is said to a companion, and closing it confirms
 * nothing: the file stays as it was. */

bool psk_reopened(const struct psk_app *a)
{
    /* RECORDER: a recording that is open is one, with a stretch in the
     * buffer or its timeline alone */
    return a->reopen_name[0] != '\0' || a->model->reopening || a->model->reopened || a->tl.src == PSK_TL_STORED ||
           a->tl.src == PSK_TL_WINDOW;
}

static bool sheet_up(const struct psk_app *a);

static void close_reopened(struct psk_app *a)
{
    psk_session_discard(a->session);
    a->discarding = psk_session_active(a->session);
    back_to_setup(a);
}

bool psk_action_offered(const struct psk_app *a, enum psk_action act)
{
    enum ppc_state s = a->model->state;

    if (!psk_capture_present(a)) {
        return false;
    }
    switch (act) {
    case PSK_ACT_HOLD:
        return s == PPC_STATE_CAPTURING;
    case PSK_ACT_RESUME:
        return s == PPC_STATE_HOLD;
    case PSK_ACT_STOP:
        return s == PPC_STATE_CAPTURING || s == PPC_STATE_HOLD;
    default:
        return false;
    }
}

/* HOLD, RESUME and STOP: the one way they are done, for the capture bar's
 * buttons and for capture.hold and capture.stop alike. The helper is told;
 * the state changes when it answers. 0, or -1 when it did not take the
 * line. */
static int capture_command(struct psk_app *a, enum psk_action act)
{
    int rc;

    switch (act) {
    case PSK_ACT_HOLD:
        rc = psk_session_hold(a->session, true);
        break;
    case PSK_ACT_RESUME:
        rc = psk_session_hold(a->session, false);
        break;
    case PSK_ACT_STOP:
        rc = psk_session_stop(a->session);
        break;
    default:
        return -1;
    }
    psk_live_paint(a, PSK_CHANGED_STATE);
    return rc;
}

void psk_do(struct psk_app *a, enum psk_action act)
{
    switch (act) {
    case PSK_ACT_START:
        /* START on the setup screen: nobody's request. One that is still
         * asking, or whose outcome is still unsaid, is over with it. */
        if (a->sheet_kind == PSK_SHEET_REQUEST) {
            psk_sheet_hide(a);
        }
        request_over(a, 0);
        if (a->sel >= 0 && a->sel < a->nifs && a->ifs[a->sel].air) {
            /* AIR: every START says what monitor mode sees (rule 22) */
            psk_sheet_show(a, PSK_SHEET_AIR);
            return;
        }
        if (a->mirror && psk_mirror_can(a)) {
            /* MIRROR: every START says whose traffic it takes (rule 46) */
            psk_sheet_show(a, PSK_SHEET_MIRROR);
            return;
        }
        start_capture(a);
        break;
    case PSK_ACT_HOLD:
    case PSK_ACT_RESUME:
    case PSK_ACT_STOP:
        capture_command(a, act);
        return;
    case PSK_ACT_TIMELINE:
        psk_tl_open(a); /* RECORDER */
        return;
    case PSK_ACT_DISCARD:
        if (psk_tlp_shown(a) && psk_reopened(a)) {
            psk_tl_leave(a); /* CLOSE on a stored recording's timeline: CAPTURES */
            return;
        }
        if (psk_reopened(a)) {
            close_reopened(a); /* the file stays: nothing to confirm */
            return;
        }
        psk_sheet_show(a, PSK_SHEET_DISCARD);
        return;
    case PSK_ACT_NEW:
        if (a->tl.src == PSK_TL_STORED || a->tl.src == PSK_TL_WINDOW) {
            psk_tl_close(a); /* RECORDER: its files stay, nothing to confirm */
            return;
        }
        if (a->failed_view || !psk_model_has_packets(a->model)) {
            back_to_setup(a);
            return;
        }
        if (psk_reopened(a)) {
            close_reopened(a);
            return;
        }
        psk_sheet_show(a, PSK_SHEET_NEW);
        return;
    case PSK_ACT_FILTER:
        psk_fsheet_show(a, a->cur == PSK_TAB_LIVE);
        return;
    case PSK_ACT_LIVE:
        psk_set_follow(a, true);
        return;
    case PSK_ACT_FILTER_BY:
        if (a->model->have_pkt && a->insp_field >= 0 && (uint32_t)a->insp_field < a->model->pkt.nfields) {
            psk_filter_by(a, a->model->pkt.field[a->insp_field].filter);
        }
        return;
    case PSK_ACT_EXPORT:
        psk_export_packets(a); /* EVIDENCE OUT: the packets shown */
        return;
    case PSK_ACT_SAVE:
        if (a->model->state == PPC_STATE_STOPPED && a->model->save != PSK_SAVE_RUNNING && !psk_reopened(a)) {
            psk_sheet_show(a, PSK_SHEET_SAVE);
        }
        return;
    case PSK_ACT_NONE:
    default:
        return;
    }
    psk_live_paint(a, PSK_CHANGED_STATE);
}

/* The answer to a start request's sheet, by a finger on one of its two
 * buttons (or Back, which is REFUSE). START starts exactly what the sheet
 * said, through the START of the setup screen: the interface it named if
 * the screen still offers it, HEADERS, its time limit. This is the only
 * place a request leads to a capture, and only a tap comes here (ADR-016
 * rules 1 and 1a). */
static void request_answer(struct psk_app *a, bool go)
{
    int i;
    int idx = -1;
    int limit = -1;

    for (i = 0; go && i < a->nifs; i++) {
        if (strcmp(a->ifs[i].name, a->req_iface) == 0 && psk_iface_usable(&a->ifs[i]) && !a->ifs[i].air) {
            idx = i;
        }
    }
    for (i = 0; go && i < PSK_LIMITS; i++) {
        if (psk_limit_min[i] && psk_limit_min[i] * 60u == a->req_limit_s) {
            limit = i;
        }
    }
    if (!go || idx < 0 || limit < 0 || a->starting || psk_capture_present(a) || a->failed_view || a->discarding) {
        if (go && idx < 0) {
            snprintf(a->notice, sizeof(a->notice), "THE INTERFACE IS GONE");
        }
        request_over(a, PSK_RR_REFUSED);
        psk_live_paint(a, PSK_CHANGED_STATE);
        return;
    }
    /* For this one capture; the person's own choices come back with setup. */
    a->req_saved = true;
    a->req_saved_limit = a->limit_idx;
    snprintf(a->req_saved_chosen, sizeof(a->req_saved_chosen), "%s", a->chosen);
    a->sel = idx;
    snprintf(a->chosen, sizeof(a->chosen), "%s", a->ifs[idx].name);
    a->keep = PPC_KEEP_HEADERS;
    a->stay = false;   /* nor asks for a capture that stays (amendment 11, rule 72) */
    a->names = false;  /* nor for server names (amendment 16, rule 105) */
    a->rec.on = false; /* a companion's request never records (ADR-016 amendment 10, rule 71) */
    a->limit_idx = limit;
    request_over(a, 0); /* nothing of the request is kept past its sheet */
    a->by_companion = true;
    start_capture(a);
    if (!a->starting) {
        start_failed(a); /* no helper could be started: said on the setup screen */
    }
    psk_live_paint(a, PSK_CHANGED_STATE);
}

/* A start a phone with Remote start asked for (psk_ipc_start; ADR-016
 * amendment 15): begun by the poll, never inside the answer. What was on the
 * screen and is safe to leave goes first: a capture an earlier start from a
 * phone left stopped, an error panel, a file that is on the card. */
static void remote_go(struct psk_app *a)
{
    char who[PSK_CLIENT_TEXT];

    if (!a->remote_go) {
        return;
    }
    if (a->starting || sheet_up(a) || psk_now() < a->remote_go_ms || psk_now() - a->remote_go_ms >= PSK_REMOTE_GO_MS) {
        a->remote_go = false; /* somebody here was first, or the helper never went */
        request_over(a, a->starting ? 0 : PSK_RR_REFUSED);
        return;
    }
    if (psk_reopened(a)) {
        close_reopened(a);
    } else if (psk_capture_present(a)) {
        psk_session_discard(a->session);
        a->discarding = psk_session_active(a->session);
        back_to_setup(a);
    } else if (a->failed_view) {
        back_to_setup(a);
    }
    if (a->discarding) {
        return;
    }
    a->remote_go = false;
    snprintf(who, sizeof(who), "%s", a->req_client);
    if (a->cur != PSK_TAB_LIVE) {
        psk_select_tab(a, PSK_TAB_LIVE);
    }
    request_answer(a, true);
    if (a->starting) {
        char body[96];
        struct pocketos_notice n = { .app_id = "packetshark", .source = "PACKETSHARK", .title = "Started from a phone",
                                     .body = body, .accent = -1, .hold_ms = 6000 };

        snprintf(body, sizeof(body), "%s started this capture.", who[0] ? who : "A paired phone");
        LOG_INFO("packetshark: a capture was started from a paired phone");
        pocketos_shell_notify(&n);
    }
}

/* The answer to a live request's sheet, by a finger on one of its buttons or
 * Back, which is REFUSE. START starts what the sheet said, once: its
 * interface if setup still offers it, HEADERS or the FULL it named, its time
 * limit (ADR-016 amendment 13, rules 92 and 93). The person's own choices
 * come back with setup. */
static void live_answer(struct psk_app *a, bool go)
{
    int idx = -1;
    int limit = -1;
    int i;

    for (i = 0; go && i < a->nifs; i++) {
        if (strcmp(a->ifs[i].name, a->lv.iface) == 0 && psk_iface_usable(&a->ifs[i]) && !a->ifs[i].air) {
            idx = i;
        }
    }
    for (i = 0; go && i < PSK_LIMITS; i++) {
        if (psk_limit_min[i] && psk_limit_min[i] * 60u == a->lv.limit_s) {
            limit = i;
        }
    }
    if (idx < 0 || limit < 0 || a->starting || psk_capture_present(a) || a->failed_view || a->discarding) {
        a->lv.state = PSK_LV_REFUSED;
        psk_live_paint(a, PSK_CHANGED_STATE);
        return;
    }
    a->req_saved = true;
    a->req_saved_limit = a->limit_idx;
    snprintf(a->req_saved_chosen, sizeof(a->req_saved_chosen), "%s", a->chosen);
    a->sel = idx;
    snprintf(a->chosen, sizeof(a->chosen), "%s", a->ifs[idx].name);
    a->keep = a->lv.full ? PPC_KEEP_FULL : PPC_KEEP_HEADERS;
    a->stay = false;
    a->names = false;
    a->rec.on = false;
    a->limit_idx = limit;
    start_capture(a);
    a->run_live = true;
    if (a->starting) {
        a->lv.state = PSK_LV_RUNNING;
        LOG_INFO("packetshark: a live capture was started on the unit");
    } else {
        start_failed(a);
    }
    psk_live_paint(a, PSK_CHANGED_STATE);
}

void psk_sheet_answer(struct psk_app *a, bool go)
{
    enum psk_sheet kind = a->sheet_kind;

    if (kind == PSK_SHEET_LIVE) {
        if (!go || live_settled(a)) {
            psk_sheet_hide(a);
            live_answer(a, go);
        }
        return;
    }

    if (kind == PSK_SHEET_REQUEST && go && !request_settled(a)) {
        return; /* too soon to be an answer: the sheet stays, START is not taken */
    }
    psk_sheet_hide(a);
    if (kind == PSK_SHEET_REQUEST) {
        request_answer(a, go);
        return;
    }
    if (!go) {
        return;
    }
    switch (kind) {
    case PSK_SHEET_AIR:
        if (!a->starting) {
            start_capture(a);
        }
        break;
    case PSK_SHEET_MIRROR:
        if (!a->starting && psk_mirror_can(a)) {
            start_capture(a);
            a->run_mirror = a->starting;
        }
        break;
    case PSK_SHEET_FULL:
        if (!a->starting) {
            a->keep = PPC_KEEP_FULL;
            a->rec.on = false; /* RECORDER keeps headers only (rule 59): the sheet said so */
            psk_paint_options(a);
            psk_live_paint(a, PSK_CHANGED_STATE);
        }
        break;
    case PSK_SHEET_NOLIMIT:
        if (!a->starting) {
            a->limit_idx = PSK_LIMITS - 1;
            psk_paint_options(a);
        }
        break;
    case PSK_SHEET_DISCARD:
    case PSK_SHEET_NEW:
        /* The helper frees its packets and leaves; the poll sees it go and
         * the setup view returns. Never a wait on the LVGL thread. */
        psk_session_discard(a->session);
        a->discarding = psk_session_active(a->session);
        back_to_setup(a);
        break;
    case PSK_SHEET_LEAVE:
        pocketos_shell_go_home();
        break;
    case PSK_SHEET_TURN:
        /* TURN NOW: the hold is let go (turn_watch, at the next poll) and
         * the shell's restart closes the app the ordinary way, the capture
         * with it, as LEAVE's goes (psk_destroy). A turn that no longer
         * waits (the keyboard went back) lets nothing go. */
        if (pocketos_shell_turn_waiting() && turn_worth_holding(a)) {
            LOG_INFO("packetshark: the display turns now; the capture goes with the app");
            a->turn_now_ms = psk_now();
        }
        break;
    case PSK_SHEET_SAVE:
        /* The helper writes the file, in the format the sheet chose
         * (protocol 13: pcapng, or classic pcap); the poll brings its
         * progress. */
        if (psk_session_save_format(a->session, a->save_format) != 0) {
            LOG_WARN("packetshark: the save could not be asked for");
        }
        psk_live_paint(a, PSK_CHANGED_STATE);
        break;
    case PSK_SHEET_STRETCH:
        psk_tl_stretch(a); /* RECORDER */
        break;
    case PSK_SHEET_DELETE:
        a->cap_said[0] = '\0';
        if (a->del_file.kind == PSK_FILE_RECORDING) {
            /* RECORDER: whole, or what is not the recorder's left and named;
             * never the one being written (ADR-016 amendment 10, rule 70) */
            char foreign[48];
            unsigned del = psk_rec_delete(a->del_file.name, psk_model_rec_alive(a->model) ? a->model->rc.name : "",
                                          (int64_t)time(NULL), foreign, sizeof(foreign));

            psk_rec_deleted(del, a->del_file.name, foreign, a->cap_said, sizeof(a->cap_said));
            LOG_INFO("packetshark: a recording was asked to be deleted (%s)",
                     del == PSK_RDEL_GONE ? "gone" : del == PSK_RDEL_LEFT ? "its folder holds more" : "not deleted");
            if (del == PSK_RDEL_GONE || del == PSK_RDEL_LEFT) {
                psk_ssheet_hide(a);
            }
        } else if (psk_files_delete(a->del_file.name) != 0) {
            /* A capture with its record, an export alone (EVIDENCE OUT). */
            LOG_WARN("packetshark: a saved file could not be deleted");
        } else {
            LOG_INFO("packetshark: a saved file was deleted");
            psk_ssheet_hide(a);
        }
        memset(&a->del_file, 0, sizeof(a->del_file));
        psk_saves_refresh(a);
        psk_live_paint(a, PSK_CHANGED_STATE);
        break;
    default:
        break;
    }
}

/* ---- layout ------------------------------------------------------------------------------- */

static void layout(struct psk_app *a)
{
    struct pos_insets in;
    const lv_area_t *box;
    int32_t w;
    int32_t h;
    bool wide;

    if (!pocketui_layout_begin(&a->guard, a->frame, &in)) {
        return;
    }
    box = &a->guard.area;
    /* At the display's top edge - landscape, where the shell builds no
     * header above PacketShark (DS §37.2, §59.7) - the app's top row is the
     * screen's top row: it starts at the edge and keeps clear of the rounded
     * corners sideways, as RIFT's strip does (rift_app.c). */
    a->top_inset_l = 0;
    a->top_inset_r = 0;
    if (box->y1 <= 0 && in.top > 0) {
        const struct pos_display_geometry *g = pocketui_display_geometry();
        struct pos_insets bar = pos_display_bar_insets(g, POS_EDGE_TOP);
        int32_t left = bar.left - box->x1 - in.left;
        int32_t right = bar.right - (g->width - 1 - box->x2) - in.right;

        /* What the row still needs past the frame's own side margins. */
        in.top = bar.top;
        a->top_inset_l = left > 0 ? left : 0;
        a->top_inset_r = right > 0 ? right : 0;
    }
    /* Nothing inside the panel's unsafe corners (DS §21.3). */
    lv_obj_set_style_pad_left(a->frame, in.left, 0);
    lv_obj_set_style_pad_right(a->frame, in.right, 0);
    lv_obj_set_style_pad_top(a->frame, in.top, 0);
    lv_obj_set_style_pad_bottom(a->frame, in.bottom, 0);
    /* The shape is chosen from the room, not from the orientation: a
     * landscape body with a keyboard sheet over it may not have it. */
    w = lv_area_get_width(box) - in.left - in.right;
    h = lv_area_get_height(box) - in.top - in.bottom;
    wide = w > h && w >= PSK_WIDE_MIN_W;
    a->lw.big = w >= PSK_LIVE_BIG_W;
    {
        /* Wide: the body's top padding is given up, so the top row starts
         * at the display's edge as the shell's header would (RIFT zeroes
         * its root's padding for the same reason); tall gives the top
         * row what it has over PSK_TAB_H, a gap still under the shell's
         * header, and the pages stay where they were. The frame's size
         * changes with it and this runs once more. */
        lv_obj_t *root = lv_obj_get_parent(a->frame);
        int32_t want = wide ? 0 : LV_MAX(a->root_pad_top - (PSK_TOP_H - PSK_TAB_H), PSK_GAP);

        if (lv_obj_get_style_pad_top(root, LV_PART_MAIN) != want) {
            lv_obj_set_style_pad_top(root, want, 0);
            a->relayout = true;
        }
    }
    if (wide != a->wide || !a->shaped) {
        a->wide = wide;
        a->shaped = true;
        psk_shape(a);
        /* What LIVE offers depends on the shape (MARK is not in the wide top
         * row of a stopped capture, N1.0): painted for the new one now, not
         * at the capture's next change, which a stopped capture never has. */
        psk_live_paint(a, PSK_CHANGED_STATE);
    } else if (a->wide) {
        lv_obj_set_style_pad_left(a->top, a->top_inset_l, 0);
        lv_obj_set_style_pad_right(a->top, a->top_inset_r, 0);
    }
    a->fit_due = true; /* a new size: the fits follow at the next poll */
    a->state_due = true;
}

static void on_frame_size(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    a->relayout = true;
}

/* ---- keys (M9) ----------------------------------------------------------------------------- *
 *
 * A keyboard does what the screen's own controls do, and no more: no key
 * starts a capture, confirms a sheet or deletes anything (ADR-016 rule 1:
 * an explicit START on the app's own screen).
 *
 *   Esc            one level back, as the Back action
 *   1 to 5, Tab    the tabs as the screen has them: LIVE, PORT, NETWORK,
 *                  FLOWS, PACKETS (AIR: LIVE, NETWORK, PACKETS); Tab goes
 *                  to the next
 *   Space          HOLD or RESUME
 *   S              STOP
 *   F              the filter sheet
 *   Up, Down       PACKETS: the previous or next packet of the list;
 *                  INSPECT: the previous or next field
 *   Left, Right    INSPECT (and the wide shape): the previous or next packet;
 *                  the timeline (RECORDER): a step of the cursor
 *   Home, End      PACKETS: the oldest end; the newest (FOLLOW)
 *   Enter          PACKETS: open the selected packet in INSPECT;
 *                  INSPECT: FILTER BY the selected field
 *   P              PIN or unpin the inspected packet
 *   M              LIVE: MARK this moment, where MARK is offered (N1.0)
 */

/* The packet before or after the inspected one in the list's order; with
 * none inspected yet, the first row shown. The tab does not change. */
static void key_packet(struct psk_app *a, int step)
{
    uint32_t seq = a->insp_seq;
    int i;

    if (!psk_capture_present(a)) {
        return;
    }
    if (!seq || !a->model->have_pkt) {
        step = 0;
        for (i = 0; i < a->vis && i < PSK_LIST_ROWS && !seq; i++) {
            seq = a->lrow[i].seq;
        }
    }
    if (!seq) {
        return;
    }
    if (a->follow) {
        psk_set_follow(a, false);
    }
    if (psk_session_inspect(a->session, a->model, seq, step) == 0) {
        a->insp_seq = seq;
        a->insp_note[0] = '\0';
        a->key_nav = true;
        if (step == 0) {
            a->sel_seq = seq;
            psk_list_paint(a);
        }
        psk_paint_tabs(a);
    }
}

static void key_field(struct psk_app *a, int step)
{
    const struct psk_model *m = a->model;
    int n = m->have_pkt ? (int)m->pkt.nfields : 0;
    int want = a->insp_field;
    int tries;

    /* Only fields of an open layer are on screen. */
    for (tries = 0; tries < n; tries++) {
        want = want < 0 ? (step > 0 ? 0 : n - 1) : want + step;
        if (want < 0 || want >= n) {
            return;
        }
        if (a->layer_open[m->pkt.field[want].layer]) {
            a->insp_field = -1;
            psk_select_field(a, want);
            if (a->field[want].row) {
                lv_obj_scroll_to_view_recursive(a->field[want].row, LV_ANIM_OFF);
            }
            return;
        }
    }
}

bool psk_key(struct psk_app *a, uint32_t key)
{
    const struct psk_model *m = a->model;
    bool capture = psk_capture_present(a);
    bool running = capture && (m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD);
    bool sheet = a->sheet_kind != PSK_SHEET_NONE || psk_fsheet_shown(a) || psk_ssheet_shown(a) || psk_dsheet_shown(a) ||
                 psk_refsheet_shown(a) ||
                 psk_fw_shown(a) || psk_xsheet_shown(a) || psk_recsheet_shown(a) || psk_fm_shown(a);

    if (key == LV_KEY_ESC) {
        a->back_pending = true; /* handled by the poll, outside this event */
        return true;
    }
    if (sheet) {
        return false; /* a sheet is answered on the screen */
    }
    if (key >= 'A' && key <= 'Z') {
        key += 'a' - 'A';
    }
    switch (key) {
    /* The digits follow the tabs as the screen has them (R4, PORT, FLOW):
     * LIVE, PORT, NETWORK, FLOWS, PACKETS - LIVE, NETWORK, PACKETS for AIR,
     * which has neither PORT nor FLOWS; INSPECT is Enter from PACKETS. */
    case '1':
    case '2':
    case '3':
    case '4':
    case '5': {
        enum psk_tab order[PSK_TAB_COUNT];
        unsigned n = psk_screen_tabs(a, order);

        if (key - '1' >= n) {
            return false;
        }
        psk_tab_tapped(a, order[key - '1']);
        return true;
    }
    case LV_KEY_NEXT: {
        /* The next tab on the screen; INSPECT after PACKETS once a packet
         * has been opened in the tall shape. */
        enum psk_tab order[PSK_TAB_COUNT];
        unsigned n = psk_screen_tabs(a, order);
        unsigned i;
        enum psk_tab next = PSK_TAB_LIVE;

        if (a->cur == PSK_TAB_PACKETS && !a->wide && a->insp_seq) {
            next = PSK_TAB_INSPECT;
        } else {
            for (i = 0; i < n; i++) {
                if (order[i] == a->cur) {
                    next = i + 1 < n ? order[i + 1] : PSK_TAB_LIVE;
                }
            }
        }
        psk_tab_tapped(a, next);
        return true;
    }
    case ' ':
        if (running) {
            psk_do(a, m->state == PPC_STATE_HOLD ? PSK_ACT_RESUME : PSK_ACT_HOLD);
        }
        return running;
    case 's':
        if (running) {
            psk_do(a, PSK_ACT_STOP);
        }
        return running;
    case 'f':
        if (capture) {
            psk_do(a, PSK_ACT_FILTER);
        }
        return capture;
    case 'm':
        /* Only where the screen offers MARK. */
        if (a->cur == PSK_TAB_LIVE && psk_mark_offered(a)) {
            psk_mark(a);
            return true;
        }
        return false;
    case 'p':
        if (capture && psk_inspect_visible(a)) {
            psk_toggle_pin(a);
            return true;
        }
        return false;
    case LV_KEY_UP:
    case LV_KEY_DOWN:
        if (a->cur == PSK_TAB_INSPECT) {
            key_field(a, key == LV_KEY_DOWN ? 1 : -1);
            return true;
        }
        if (a->cur == PSK_TAB_PACKETS) {
            key_packet(a, key == LV_KEY_DOWN ? 1 : -1);
            return true;
        }
        return false;
    case LV_KEY_LEFT:
    case LV_KEY_RIGHT:
        if (psk_tlp_shown(a)) {
            psk_tl_step(a, key == LV_KEY_RIGHT ? 1 : -1);
            return true;
        }
        if (psk_inspect_visible(a)) {
            key_packet(a, key == LV_KEY_RIGHT ? 1 : -1);
            return true;
        }
        return false;
    case LV_KEY_HOME:
        if (capture && a->cur == PSK_TAB_PACKETS) {
            psk_list_scroll_to(a, 0, true);
            return true;
        }
        return false;
    case LV_KEY_END:
        if (capture && a->cur == PSK_TAB_PACKETS) {
            if (running && a->sort != 2) {
                psk_set_follow(a, true);
            } else {
                psk_list_scroll_to(a, UINT32_MAX, true);
            }
            return true;
        }
        return false;
    case LV_KEY_ENTER:
        if (a->cur == PSK_TAB_INSPECT || (a->wide && a->cur == PSK_TAB_PACKETS && a->insp_field >= 0)) {
            psk_do(a, PSK_ACT_FILTER_BY);
            return true;
        }
        if (a->cur == PSK_TAB_PACKETS && a->insp_seq) {
            psk_select_tab(a, PSK_TAB_INSPECT);
            return true;
        }
        return false;
    default:
        return false;
    }
}

static void on_key(lv_event_t *e)
{
    psk_key(lv_event_get_user_data(e), lv_event_get_key(e));
}

/* ---- the app ------------------------------------------------------------------------------ */

/* Lays out what has been built so far. This LVGL gives the display a handler
 * for every label whose text changed, until the next layout, and walks all of
 * them for every property set after it: the app's 2,000 labels built in one
 * go took 8.8 s of the C908 (Unit A, 2026-12-25). So the list is kept short:
 * every part built is settled before the next. */
void psk_settle(struct psk_app *a)
{
    lv_obj_update_layout(a->frame);
}

/* The capture goes to psk_bg.c, with what the next screen needs of this one.
 * False: it could not be marked, and ends as any other (rule 76). */
static bool stay_behind(struct psk_app *a)
{
    struct psk_bg_ui u;

    memset(&u, 0, sizeof(u));
    u.cur = a->cur == PSK_TAB_INSPECT ? PSK_TAB_PACKETS : a->cur;
    u.keep = a->keep;
    u.limit_idx = a->limit_idx;
    u.cfilter = a->cfilter;
    snprintf(u.chosen, sizeof(u.chosen), "%s", a->chosen);
    u.rec = a->rec;
    u.run_full = a->run_full;
    u.run_rec = a->run_rec;
    u.run_limit_s = a->run_limit_s;
    u.by_companion = a->by_companion;
    u.req_saved = a->req_saved;
    u.req_saved_limit = a->req_saved_limit;
    snprintf(u.req_saved_chosen, sizeof(u.req_saved_chosen), "%s", a->req_saved_chosen);
    u.save_format = a->save_format;
    u.view_id = a->view_id;
    u.sort = a->sort;
    u.classes = a->classes;
    snprintf(u.host, sizeof(u.host), "%s", a->host);
    u.port = a->port;
    u.pinned_only = a->pinned_only;
    u.sigmask = a->sigmask;
    u.diagf = a->diagf;
    u.flowf = a->flowf;
    snprintf(u.flowf_words, sizeof(u.flowf_words), "%s", a->flowf_words);
    snprintf(u.vexpr, sizeof(u.vexpr), "%s", a->vexpr);
    return psk_bg_take(a->session, a->model, &u);
}

/* And back, before anything of the new screen is built. */
static bool stay_back(struct psk_app *a)
{
    struct psk_bg_ui u;

    if (!psk_bg_active()) {
        return false;
    }
    /* This screen holds turns of the display from here on, as the mark did
     * until now: no gap for one that waited (turn_watch). */
    a->turn_held = true;
    pocketos_shell_hold_turn(true);
    if (!psk_bg_give(&a->session, &a->model, &u, &a->taken)) {
        a->turn_held = false;
        pocketos_shell_hold_turn(false);
        return false;
    }
    a->taken |= PSK_CHANGED_STATE;
    a->stay = true;
    a->cur = u.cur;
    a->keep = u.keep;
    a->limit_idx = u.limit_idx;
    a->cfilter = u.cfilter;
    snprintf(a->chosen, sizeof(a->chosen), "%s", u.chosen);
    a->rec = u.rec;
    a->run_full = u.run_full;
    a->run_rec = u.run_rec;
    a->run_limit_s = u.run_limit_s;
    a->by_companion = u.by_companion;
    a->req_saved = u.req_saved;
    a->req_saved_limit = u.req_saved_limit;
    snprintf(a->req_saved_chosen, sizeof(a->req_saved_chosen), "%s", u.req_saved_chosen);
    a->save_format = u.save_format;
    a->view_id = u.view_id;
    a->sort = u.sort;
    a->follow = u.sort != 2;
    a->classes = u.classes;
    snprintf(a->host, sizeof(a->host), "%s", u.host);
    a->port = u.port;
    a->pinned_only = u.pinned_only;
    a->sigmask = u.sigmask;
    a->diagf = u.diagf;
    a->flowf = u.flowf;
    snprintf(a->flowf_words, sizeof(a->flowf_words), "%s", u.flowf_words);
    snprintf(a->vexpr, sizeof(a->vexpr), "%s", u.vexpr);
    return true;
}

static void *psk_create(lv_obj_t *root)
{
    struct psk_app *a = calloc(1, sizeof(*a));
    enum psk_tab cur;
    bool back;

    if (!a) {
        return NULL;
    }
    a->sel = -1;
    a->keep = PPC_KEEP_HEADERS;
    a->limit_idx = LIMIT_DEFAULT;
    psk_remote_emit_init(&a->emit);
    a->cfilter = PPC_CFILTER_ALL;
    a->simulated = psk_session_default_source() != NULL;
    a->cur = PSK_TAB_LIVE;
    a->classes = PPC_CLASSES_ALL;
    a->follow = true;
    a->vis = 1;
    a->insp_field = -1;
    a->row_h = PSK_ROW_H;
    a->marks_due = true;
    psk_rec_setup_init(&a->rec);
    back = stay_back(a);
    if (!back) {
        a->session = malloc(sizeof(*a->session));
        a->model = malloc(sizeof(*a->model));
        if (!a->session || !a->model) {
            free(a->session);
            free(a->model);
            free(a);
            return NULL;
        }
        psk_session_init(a->session);
        psk_model_init(a->model);
    }

    cur = a->cur;
    a->cur = PSK_TAB_LIVE; /* built on LIVE, as ever */
    a->root_pad_top = lv_obj_get_style_pad_top(root, LV_PART_MAIN);
    a->frame = psk_box(root);
    lv_obj_set_size(a->frame, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(a->frame, LV_FLEX_FLOW_COLUMN);
    psk_live_build(a);
    psk_settle(a);
    psk_sheet_build(a);
    psk_settle(a);
    psk_fsheet_build(a);
    psk_settle(a);
    psk_ssheet_build(a);
    psk_settle(a);
    psk_refsheet_build(a);
    psk_settle(a);
    psk_dsheet_build(a);
    psk_settle(a);
    psk_fw_build(a);
    psk_settle(a);
    psk_xsheet_build(a); /* EVIDENCE OUT: off the active screen until they show */
    psk_settle(a);
    psk_recsheet_build(a); /* RECORDER */
    psk_settle(a);
    psk_edge_build(a);     /* over the pages; a sheet turns it off */
    psk_settle(a);
    psk_saves_refresh(a);
    read_ifaces(a);
    psk_paint_tabs(a);
    psk_live_paint(a, ~0u);
    a->timer = lv_timer_create(on_poll, PSK_POLL_MS, a);
    a->next_cost_log_ms = psk_now() + COST_LOG_MS;
    if (lv_display_get_default()) {
        lv_display_add_event_cb(lv_display_get_default(), on_refresh, LV_EVENT_REFR_START, a);
        lv_display_add_event_cb(lv_display_get_default(), on_refresh, LV_EVENT_REFR_READY, a);
    }
    lv_obj_add_event_cb(a->frame, on_frame_size, LV_EVENT_SIZE_CHANGED, a);
    /* Keys (M9): the frame is the app's one focusable object. */
    lv_obj_add_event_cb(a->frame, on_key, LV_EVENT_KEY, a);
    pos_input_add_obj(a->frame);
    pos_input_focus(a->frame);
    lv_obj_update_layout(a->frame);
    layout(a);
    lv_obj_update_layout(a->frame);
    if (a->relayout) {
        /* The wide shape moved the frame to the top edge: its insets again. */
        a->relayout = false;
        layout(a);
        lv_obj_update_layout(a->frame);
    }
    psk_live_paint(a, ~0u);
    psk_live_fit(a);
    if (back) {
        /* The tab that was left, and the list's view, which the helper is
         * told again under a new number. */
        a->cur = PSK_TAB_LIVE;
        if (psk_session_active(a->session)) {
            send_view(a);
            if (a->vexpr[0]) {
                psk_vexpr_apply(a, a->vexpr);
            }
            psk_select_tab(a, cur);
        }
        psk_paint_tabs(a);
    }
    return a;
}

static void psk_destroy(void *priv)
{
    struct psk_app *a = priv;
    bool stays;

    if (!a) {
        return;
    }
    lv_obj_remove_event_cb_with_user_data(a->frame, on_frame_size, a);
    lv_obj_remove_event_cb_with_user_data(a->frame, on_key, a);
    if (lv_display_get_default()) {
        lv_display_remove_event_cb_with_user_data(lv_display_get_default(), on_refresh, a);
    }
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    if (a->sheet_kind == PSK_SHEET_REQUEST) {
        /* Leaving with a start request unanswered refuses it (ADR-016
         * rule 1a): said once, here, as nothing of the app is left to say
         * it later. */
        struct psk_remote_figures f;
        cJSON *data;

        request_over(a, PSK_RR_REFUSED);
        remote_figures(a, &f);
        data = psk_remote_state_json(&f);
        if (data) {
            pocketos_shell_app_event("capture.state", data);
        }
    }
    stays = psk_stays(a) && stay_behind(a);
    if (!stays && psk_capture_present(a)) {
        /* A capture goes with the app: say so, once, with no figure, past
         * the emitter's pacing (it is the last word). Only a capture that
         * is there now: not setup, not one whose helper already ended. If
         * nobody can be told (the unit is locked) it is not kept. */
        struct psk_remote_figures f;
        cJSON *data;

        remote_figures(a, &f);
        psk_remote_left(&f);
        data = psk_remote_state_json(&f);
        if (data) {
            pocketos_shell_app_event("capture.state", data);
        }
    }
    /* Leaving the app ends the capture and discards its packets (ADR-016
     * rule 5): at most PSK_DESTROY_GRACE_MS + PSK_KILL_REAP_MS. A save in
     * hand is cut short; the helper removes its part file. Unless the person
     * chose otherwise for this one (amendment 11): then it changes hands. */
    if (!stays) {
        if (psk_session_active(a->session)) {
            LOG_INFO("packetshark: closed, the capture helper is ended");
        }
        psk_session_abandon(a->session, PSK_DESTROY_GRACE_MS);
        psk_promisc_ended();
    }
    /* The evidence page's own screen is not under the app's root, nor
     * PORT's, nor FLOWS'. */
    psk_evp_destroy(a);
    psk_port_destroy(a);
    psk_flows_destroy(a);
    /* EVIDENCE OUT's screens: CAPTURES, a file's sheet, the EXPORT sheet,
     * the filter sheet */
    psk_cap_destroy(a);
    psk_refsheet_destroy(a);
    psk_xsheet_destroy(a);
    psk_recsheet_destroy(a); /* RECORDER: its sheet and the timeline */
    psk_tlp_destroy(a);
    if (a->fs_park) {
        lv_obj_delete(a->fs_park);
        a->fs_park = NULL;
    }
    if (!stays) {
        free(a->session);
        free(a->model);
    }
    free(a);
}

/* The Back action (UI_UX.md §4.3): a sheet closes; a capture with packets in
 * memory asks before it is discarded; otherwise the shell goes home. */
static int psk_back(void *priv)
{
    struct psk_app *a = priv;

    if (!a) {
        return 0;
    }
    if (a->sheet_kind == PSK_SHEET_REQUEST || a->sheet_kind == PSK_SHEET_LIVE) {
        psk_sheet_answer(a, false); /* Back is REFUSE */
        return 1;
    }
    if (a->sheet_kind != PSK_SHEET_NONE) {
        psk_sheet_hide(a);
        return 1;
    }
    if (psk_fsheet_shown(a)) {
        psk_fsheet_hide(a);
        return 1;
    }
    if (psk_xsheet_shown(a)) {
        psk_xsheet_show(a, false); /* EVIDENCE OUT: the page under it */
        return 1;
    }
    if (psk_recsheet_shown(a)) {
        psk_recsheet_show(a, false); /* RECORDER: setup, nothing changed */
        return 1;
    }
    if (psk_refsheet_shown(a)) {
        psk_refsheet_back(a); /* COMPARE: the places, then the summary */
        return 1;
    }
    if (psk_ssheet_shown(a)) {
        psk_ssheet_hide(a);
        return 1;
    }
    if (psk_cap_shown(a)) {
        psk_cap_show(a, false); /* CAPTURES: back to LIVE */
        return 1;
    }
    if (psk_dsheet_shown(a)) {
        psk_dsheet_hide(a);
        return 1;
    }
    if (psk_fm_shown(a)) {
        psk_fm_show(a, false); /* the map on the full screen: FLOWS under it */
        return 1;
    }
    if (psk_fw_shown(a)) {
        psk_flow_close(a); /* a flow's sheet: back to the page under it */
        return 1;
    }
    if (psk_evp_shown(a)) {
        psk_evp_show(a, false); /* a mark's evidence: back to LIVE */
        return 1;
    }
    if (psk_tlp_shown(a)) {
        psk_tl_leave(a); /* RECORDER: LIVE, or CAPTURES with the recording closed */
        return 1;
    }
    /* A way to packets (R4): back where it was taken from, as it was. From
     * a packet the way opened, at once; from one opened in the list, to
     * the list first. */
    if (a->origin.set && (a->cur == PSK_TAB_PACKETS || a->cur == PSK_TAB_INSPECT)) {
        if (a->cur == PSK_TAB_INSPECT && !a->origin.at_inspect) {
            psk_select_tab(a, PSK_TAB_PACKETS);
            return 1;
        }
        psk_nav_return(a);
        return 1;
    }
    /* FLOWS reached from a device's or a router's sheet (FLOW): back to it. */
    if (a->origin.set && a->origin.to_flows && a->cur == PSK_TAB_FLOWS) {
        psk_nav_return(a);
        return 1;
    }
    if (a->cur == PSK_TAB_INSPECT) {
        psk_select_tab(a, PSK_TAB_PACKETS);
        return 1;
    }
    if (a->cur != PSK_TAB_LIVE) {
        psk_select_tab(a, PSK_TAB_LIVE);
        return 1;
    }
    if (a->tl.src == PSK_TL_WINDOW) {
        psk_tlp_show(a, true); /* RECORDER: a stretch is the timeline's: back to where it was opened */
        a->tl.hist_due = true;
        return 1;
    }
    if (psk_stays(a)) {
        return 0; /* leaving loses nothing: nothing to ask */
    }
    if (psk_model_has_packets(a->model) && !a->discarding && !a->failed_view && !psk_reopened(a)) {
        psk_sheet_show(a, PSK_SHEET_LEAVE);
        return 1;
    }
    return 0;
}

/* ---- test seams ----------------------------------------------------------------------------- */

lv_obj_t *psk_app_part(void *priv, const char *name)
{
    struct psk_app *a = priv;
    int i;

    if (!a || !name) {
        return NULL;
    }
    if (strcmp(name, "traffic") == 0) {
        return a->traffic;
    }
    if (strcmp(name, "graph") == 0) {
        return a->graph;
    }
    if (strcmp(name, "protocols") == 0) {
        return a->wide ? a->lw.strip : a->protos;
    }
    if (strcmp(name, "readout") == 0) {
        return a->readout;
    }
    if (strcmp(name, "session") == 0) {
        /* value label -> its cell -> the row -> the panel */
        return lv_obj_get_parent(lv_obj_get_parent(lv_obj_get_parent(a->cell[0])));
    }
    if (strcmp(name, "status") == 0) {
        return lv_obj_get_parent(a->chip);
    }
    if (strncmp(name, "tab", 3) == 0 && (i = name[3] - '0') >= 0 && i < PSK_TAB_COUNT) {
        return a->tab[i];
    }
    if (strncmp(name, "bar", 3) == 0 && (i = name[3] - '0') >= 0 && i < 3) {
        return a->btn[i];
    }
    if (strncmp(name, "proto", 5) == 0 && (i = name[5] - '0') >= 0 && i < PPC_CLASS_COUNT) {
        if (a->wide) {
            int k;

            for (k = 0; k < PSK_LW_CLASSES; k++) {
                if (a->lw.cls_of[k] == i) {
                    return a->lw.cls[k];
                }
            }
            return NULL;
        }
        return a->proto_cell[i];
    }
    /* The figures' labels: SESSION's, LAST SESSION's, each class's rate and share. */
    if (strncmp(name, "cell", 4) == 0 && (i = name[4] - '0') >= 0 && i < 4) {
        return a->cell[i];
    }
    if (strncmp(name, "last", 4) == 0 && (i = name[4] - '0') >= 0 && i < 4) {
        return a->last[i];
    }
    /* R1.1: the session summary and its lines' texts */
    if (strcmp(name, "summary") == 0) {
        return a->summary;
    }
    if (strncmp(name, "sumrow", 6) == 0 && (i = name[6] - '0') >= 0 && i < PSK_SUM_LINES && name[7] == '\0') {
        return a->sum_row[i];
    }
    if (strncmp(name, "sum", 3) == 0 && (i = name[3] - '0') >= 0 && i < PSK_SUM_LINES && name[4] == '\0') {
        return a->sum_text[i];
    }
    if (strncmp(name, "rate", 4) == 0 && (i = name[4] - '0') >= 0 && i < PPC_CLASS_COUNT) {
        return a->proto_rate[i];
    }
    if (strncmp(name, "share", 5) == 0 && (i = name[5] - '0') >= 0 && i < PPC_CLASS_COUNT) {
        return a->proto_share[i];
    }
    /* M5, M6 */
    if (strcmp(name, "list") == 0) {
        return a->pk_list;
    }
    if (strcmp(name, "rail") == 0) {
        return a->pk_rail;
    }
    if (strcmp(name, "filter") == 0) {
        return a->pk_filter;
    }
    if (strcmp(name, "sort") == 0) {
        return a->pk_sort;
    }
    if (strcmp(name, "follow") == 0) {
        return a->pk_follow;
    }
    if (strcmp(name, "prev") == 0) {
        return a->in_prev;
    }
    if (strcmp(name, "next") == 0) {
        return a->in_next;
    }
    if (strcmp(name, "pin") == 0) {
        return a->in_pin;
    }
    if (strcmp(name, "hex") == 0) {
        return a->in_hex;
    }
    if (strncmp(name, "end", 3) == 0 && (i = name[3] - '0') >= 0 && i < 2) {
        return a->in_end[i];
    }
    if (strncmp(name, "row", 3) == 0 && (i = atoi(name + 3)) >= 0 && i < PSK_LIST_ROWS) {
        return a->lrow[i].row;
    }
    if (strncmp(name, "layer", 5) == 0 && (i = name[5] - '0') >= 0 && i < PSK_LAYERS) {
        return a->layer[i].row;
    }
    if (strncmp(name, "field", 5) == 0 && (i = atoi(name + 5)) >= 0 && i < PSK_FIELDS) {
        return a->field[i].row;
    }
    /* M7 to M9 */
    if (strcmp(name, "signals") == 0) {
        return a->signals;
    }
    if (strncmp(name, "sig", 3) == 0 && (i = name[3] - '0') >= 0 && i < PPC_SIGNAL_COUNT) {
        return a->sig_cell[i];
    }
    if (strcmp(name, "saves") == 0) {
        return a->saves_row;
    }
    if (strncmp(name, "save", 4) == 0 && name[4] >= '0' && name[4] <= '9' && (i = atoi(name + 4)) < PSK_CAP_ROWS) {
        return a->cap.row[i]; /* CAPTURES' rows (EVIDENCE OUT) */
    }
    /* EVIDENCE OUT: CAPTURES, a file's sheet, the EXPORT sheet, the ways to
     * it, the filter's EXPRESSION */
    {
        static const struct {
            const char *name;
            size_t off;
        } one[] = {
            { "cappage", offsetof(struct psk_app, cap.page) },      { "capclose", offsetof(struct psk_app, cap.close) },
            { "caphead", offsetof(struct psk_app, cap.head) },      { "capfree", offsetof(struct psk_app, cap.free) },
            { "capsaid", offsetof(struct psk_app, cap.said) },
            { "capshows", offsetof(struct psk_app, cap.shows) },    { "capnote", offsetof(struct psk_app, cap.note) },
            { "capnone", offsetof(struct psk_app, cap.none) },      { "capmore", offsetof(struct psk_app, cap.more) },
            { "sumcompare", offsetof(struct psk_app, sum_compare) },
            { "refsheet", offsetof(struct psk_app, rf.sheet) },
            { "reftitle", offsetof(struct psk_app, rf.title) },
            { "refnote", offsetof(struct psk_app, rf.note) },
            { "reffield", offsetof(struct psk_app, rf.field) },
            { "refkeep", offsetof(struct psk_app, rf.keep) },
            { "refkept", offsetof(struct psk_app, rf.kept_note) },
            { "refclose", offsetof(struct psk_app, rf.close) },
            { "ssheet", offsetof(struct psk_app, cap.sheet) },      { "sstitle", offsetof(struct psk_app, cap.s_title) },
            { "ssname", offsetof(struct psk_app, cap.s_name) },     { "sswhen", offsetof(struct psk_app, cap.s_when) },
            { "sswhat", offsetof(struct psk_app, cap.s_what) },     { "ssopens", offsetof(struct psk_app, cap.s_opens) },
            { "ssleaves", offsetof(struct psk_app, cap.s_leaves) }, { "ssnote", offsetof(struct psk_app, cap.s_note) },
            { "ssopen", offsetof(struct psk_app, cap.s_open) },     { "ssexport", offsetof(struct psk_app, cap.s_export) },
            { "ssdelete", offsetof(struct psk_app, cap.s_delete) }, { "ssclose", offsetof(struct psk_app, cap.s_close) },
            { "xsheet", offsetof(struct psk_app, xs.sheet) },       { "xshead", offsetof(struct psk_app, xs.head) },
            { "xsdetail", offsetof(struct psk_app, xs.detail) },    { "xswarn", offsetof(struct psk_app, xs.warn) },
            { "xsnote", offsetof(struct psk_app, xs.note) },        { "xsscopes", offsetof(struct psk_app, xs.scopes) },
            { "xsfmtsub", offsetof(struct psk_app, xs.fmt_sub) },   { "xstables", offsetof(struct psk_app, xs.tables) },
            { "xstablesub", offsetof(struct psk_app, xs.table_sub) }, { "xsoutcome", offsetof(struct psk_app, xs.outcome) },
            { "xstocaps", offsetof(struct psk_app, xs.to_caps) },   { "xsclose", offsetof(struct psk_app, xs.close) },
            { "xsgo", offsetof(struct psk_app, xs.go) },            { "sumways", offsetof(struct psk_app, sum_ways) },
            { "sumexport", offsetof(struct psk_app, sum_export) },  { "sumfiles", offsetof(struct psk_app, sum_files) },
            { "flowexport", offsetof(struct psk_app, fl.s_export) }, { "portexport", offsetof(struct psk_app, pt_export) },
            { "evexport", offsetof(struct psk_app, ev_export) },    { "fsexpr", offsetof(struct psk_app, fs_expr) },
            { "fsapply", offsetof(struct psk_app, fs_apply) },      { "fseclear", offsetof(struct psk_app, fs_eclear) },
            { "fsenote", offsetof(struct psk_app, fs_enote) },      { "fsterms", offsetof(struct psk_app, fs_terms) },
            { "fshelp", offsetof(struct psk_app, fs_help) },        { "fsfilters", offsetof(struct psk_app, fs_filters) },
            { "fsheet", offsetof(struct psk_app, fsheet) },         { "savefmts", offsetof(struct psk_app, sheet_fmts) },
            { "savefmtsub", offsetof(struct psk_app, sheet_fmt_sub) },
        };
        static const struct {
            const char *prefix;
            size_t off;
            int count;
        } many[] = {
            { "refrow", offsetof(struct psk_app, rf.row), PSK_REF_LINES },
            { "reftag", offsetof(struct psk_app, rf.tag), PSK_REF_LINES },
            { "reftext", offsetof(struct psk_app, rf.text), PSK_REF_LINES },
            { "refwhy", offsetof(struct psk_app, rf.why), PSK_REF_LINES },
            { "capshow", offsetof(struct psk_app, cap.show), PSK_FILES_SHOWS },
            { "capwhen", offsetof(struct psk_app, cap.row_when), PSK_CAP_ROWS },
            { "capwhat", offsetof(struct psk_app, cap.row_what), PSK_CAP_ROWS },
            { "xsscope", offsetof(struct psk_app, xs.scope), PSK_XO_SCOPES },
            { "xsfmt", offsetof(struct psk_app, xs.fmt), PPC_XF_COUNT },
            { "xstable", offsetof(struct psk_app, xs.table), PPC_XT_COUNT },
            { "xshold", offsetof(struct psk_app, xs.holds), PSK_XS_HOLDS },
            { "xspriv", offsetof(struct psk_app, xs.priv), PSK_XS_PRIV },
            { "xswhere", offsetof(struct psk_app, xs.where), PSK_XS_WHERE },
            { "xsout", offsetof(struct psk_app, xs.out), PSK_XS_OUT },
            { "fsterm", offsetof(struct psk_app, fs_term), PSK_FS_TERMS },
            { "fsfkey", offsetof(struct psk_app, fs_fkey), PSK_FS_FILTERS },
            { "fsfval", offsetof(struct psk_app, fs_fval), PSK_FS_FILTERS },
            { "savefmt", offsetof(struct psk_app, sheet_fmt), 2 },
        };
        size_t k;

        for (k = 0; k < sizeof(one) / sizeof(one[0]); k++) {
            if (strcmp(name, one[k].name) == 0) {
                return *(lv_obj_t **)((char *)a + one[k].off);
            }
        }
        for (k = 0; k < sizeof(many) / sizeof(many[0]); k++) {
            size_t n = strlen(many[k].prefix);

            if (strncmp(name, many[k].prefix, n) == 0 && name[n] >= '0' && name[n] <= '9' &&
                (name[n + 1] == '\0' || (name[n + 1] >= '0' && name[n + 1] <= '9' && name[n + 2] == '\0')) &&
                (i = atoi(name + n)) < many[k].count) {
                return ((lv_obj_t **)((char *)a + many[k].off))[i];
            }
        }
    }
    if (strcmp(name, "top") == 0) {
        return a->top;
    }
    if (strcmp(name, "back") == 0) {
        return a->back;
    }
    if (strcmp(name, "back_reach") == 0) {
        return a->edge.hit[0];
    }
    if (strcmp(name, "inspect") == 0) {
        return a->page[PSK_TAB_INSPECT];
    }
    if (strncmp(name, "finding", 7) == 0 && (i = name[7] - '0') >= 0 && i < PSK_LAYERS) {
        return a->layer[i].finding;
    }
    /* M11.1 */
    if (strncmp(name, "diag", 4) == 0 && (i = name[4] - '0') >= 0 && i < PSK_LIVE_DIAGS) {
        return a->diag_row[i];
    }
    /* M12.1 */
    if (strcmp(name, "netpage") == 0) {
        return a->nv_page;
    }
    if (strcmp(name, "netclose") == 0) {
        return a->nv_close;
    }
    if (strcmp(name, "netnote") == 0) {
        return a->nv_note;
    }
    if (strncmp(name, "netcell", 7) == 0 && (i = name[7] - '0') >= 0 && i < PSK_NV_CELLS) {
        return a->nv_cell[i];
    }
    if (strncmp(name, "netfindlim", 10) == 0 && (i = name[10] - '0') >= 0 && i < PSK_NV_FINDS) {
        return a->nv_find_lim[i];
    }
    if (strncmp(name, "netfind", 7) == 0 && (i = name[7] - '0') >= 0 && i < PSK_NV_FINDS) {
        return a->nv_find[i];
    }
    if (strcmp(name, "netempty") == 0) {
        return a->nv_empty;
    }
    if (strncmp(name, "netdiag", 7) == 0 && (i = name[7] - '0') >= 0 && i < PSK_NV_DIAGS) {
        return a->nv_diag[i];
    }
    if (strncmp(name, "nethost", 7) == 0 && (i = name[7] - '0') >= 0 && i < PSK_NV_HOSTS) {
        return a->nv_host[i];
    }
    /* N1.0 */
    if (strcmp(name, "mark") == 0) {
        return a->mark_btn;
    }
    if (strcmp(name, "marks") == 0) {
        return a->marks_btn;
    }
    if (strcmp(name, "markstrip") == 0) {
        return a->mark_strip;
    }
    if (strcmp(name, "evpage") == 0) {
        return a->ev_page;
    }
    if (strcmp(name, "evtitle") == 0) {
        return a->ev_title;
    }
    if (strcmp(name, "evwhen") == 0) {
        return a->ev_when;
    }
    if (strcmp(name, "evprev") == 0) {
        return a->ev_prev;
    }
    if (strcmp(name, "evnext") == 0) {
        return a->ev_next;
    }
    if (strcmp(name, "evclose") == 0) {
        return a->ev_close;
    }
    if (strncmp(name, "evwin", 5) == 0 && (i = name[5] - '0') >= 0 && i < 2) {
        return a->ev_win[i];
    }
    if (strcmp(name, "evfilter") == 0) {
        return a->ev_filter;
    }
    if (strcmp(name, "evcounts") == 0) {
        return a->ev_counts_panel;
    }
    if (strcmp(name, "evnothing") == 0) {
        return a->ev_nothing;
    }
    if (strncmp(name, "evcount", 7) == 0 && name[7] >= '0' && name[7] <= '9' && (i = atoi(name + 7)) >= 0 &&
        i < (int)PSK_EV_COUNTS) {
        return a->ev_count[i];
    }
    if (strcmp(name, "evobs") == 0) {
        return a->ev_obs_panel;
    }
    if (strncmp(name, "evside", 6) == 0 && (i = name[6] - '0') >= 0 && i < 2) {
        return a->ev_side_cap[i];
    }
    if (strcmp(name, "evat") == 0) {
        return a->ev_at;
    }
    if (strncmp(name, "evrow", 5) == 0 && (i = atoi(name + 5)) >= 0 && i < (int)PSK_EV_ROWS) {
        return a->ev_row[i];
    }
    if (strcmp(name, "evlist") == 0) {
        return a->ev_list;
    }
    if (strcmp(name, "evlimits") == 0) {
        return a->ev_limits;
    }
    /* N1.2: WHEN */
    if (strcmp(name, "inpanel") == 0) {
        return a->in_panel;
    }
    if (strcmp(name, "inhead") == 0) {
        return a->in_head;
    }
    if (strcmp(name, "inseeing") == 0) {
        return a->in_seeing;
    }
    if (strcmp(name, "inpaira") == 0) {
        return a->in_pair_a;
    }
    if (strncmp(name, "infig", 5) == 0 && (i = name[5] - '0') >= 0 && i < (int)PPC_IN_METRICS) {
        return a->in_fig[i];
    }
    if (strncmp(name, "inevd", 5) == 0 && (i = name[5] - '0') >= 0 && i < (int)PPC_IN_METRICS) {
        return a->in_evd[i];
    }
    if (strncmp(name, "inrefs", 6) == 0 && (i = name[6] - '0') >= 0 && i < (int)PPC_IN_METRICS) {
        return a->in_refs[i];
    }
    if (strcmp(name, "dsheet") == 0) {
        return a->dsheet;
    }
    if (strncmp(name, "dline", 5) == 0 && (i = name[5] - '0') >= 0 && i < PSK_DIAG_LINES) {
        return a->ds_row[i];
    }
    if (strncmp(name, "detail", 6) == 0 && (i = name[6] - '0') >= 0 && i < PSK_LAYERS) {
        return a->layer[i].detail;
    }
    /* FLOW (protocol 12) */
    if (strncmp(name, "flow", 4) == 0 || strcmp(name, "itsflow") == 0 || strcmp(name, "fsflow") == 0) {
        static const struct {
            const char *name;
            size_t off;
        } one[] = {
            { "flowline", offsetof(struct psk_app, flow_row) },
            { "flowlinetext", offsetof(struct psk_app, flow_text) },
            { "itsflow", offsetof(struct psk_app, in_flow) },
            { "fsflow", offsetof(struct psk_app, fs_flow_row) },
            { "flowempty", offsetof(struct psk_app, fl.empty) },
            { "flowhero", offsetof(struct psk_app, fl.hero) },
            { "flowactive", offsetof(struct psk_app, fl.active) },
            { "flowrate", offsetof(struct psk_app, fl.rate) },
            { "flowheadline", offsetof(struct psk_app, fl.line) },
            { "flowmap", offsetof(struct psk_app, fl.map) },
            { "flowmapcap", offsetof(struct psk_app, fl.map_cap) },
            { "flowlegend", offsetof(struct psk_app, fl.legend) },
            { "flowfull", offsetof(struct psk_app, fl.full) },
            { "flowfullbtn", offsetof(struct psk_app, fl.full_btn) },
            { "flowfullclose", offsetof(struct psk_app, fl.full_close) },
            { "flowfullline", offsetof(struct psk_app, fl.full_line) },
            { "flowsegs", offsetof(struct psk_app, fl.segs) },
            { "flowconv", offsetof(struct psk_app, fl.conv) },
            { "flowsorts", offsetof(struct psk_app, fl.sorts) },
            { "flowfilts", offsetof(struct psk_app, fl.filts) },
            { "flowonly", offsetof(struct psk_app, fl.only) },
            { "flownone", offsetof(struct psk_app, fl.list_none) },
            { "flowpager", offsetof(struct psk_app, fl.pager) },
            { "flowprev", offsetof(struct psk_app, fl.prev) },
            { "flownext", offsetof(struct psk_app, fl.next) },
            { "flowpagetext", offsetof(struct psk_app, fl.page_text) },
            { "flowtalk", offsetof(struct psk_app, fl.talk) },
            { "flowtalknone", offsetof(struct psk_app, fl.talk_none) },
            { "flowsvc", offsetof(struct psk_app, fl.svc) },
            { "flowsvcnone", offsetof(struct psk_app, fl.svc_none) },
            { "flowlimits", offsetof(struct psk_app, fl.limits) },
            { "flowsheet", offsetof(struct psk_app, fl.sheet) },
            { "flowsheettitle", offsetof(struct psk_app, fl.s_title) },
            { "flowsheetsub", offsetof(struct psk_app, fl.s_sub) },
            { "flowsheetwait", offsetof(struct psk_app, fl.s_wait) },
            { "flowsheetsvc", offsetof(struct psk_app, fl.s_svc) },
            { "flowsheetname", offsetof(struct psk_app, fl.s_name) },
            { "flowspark", offsetof(struct psk_app, fl.s_spark_panel) },
            { "flowtimeline", offsetof(struct psk_app, fl.s_tl_panel) },
            { "flowstate", offsetof(struct psk_app, fl.s_state) },
            { "flowpartial", offsetof(struct psk_app, fl.s_partial) },
            { "flowmarks", offsetof(struct psk_app, fl.s_marks) },
            { "flowfirst", offsetof(struct psk_app, fl.s_first) },
            { "flowlast", offsetof(struct psk_app, fl.s_last) },
            { "flowall", offsetof(struct psk_app, fl.s_all) },
            { "flowsheetlimits", offsetof(struct psk_app, fl.s_limits) },
            { "flowclose", offsetof(struct psk_app, fl.s_close) },
        };
        static const struct {
            const char *prefix;
            size_t off;
            int count;
        } many[] = {
            { "flownode", offsetof(struct psk_app, fl.node), PSK_MAP_NODES },
            { "flowseg", offsetof(struct psk_app, fl.seg), PSK_FSEGS },
            { "flowsort", offsetof(struct psk_app, fl.sort), PSK_FSORTS },
            { "flowfilt", offsetof(struct psk_app, fl.filt), PSK_FFILTS },
            { "flowrow", offsetof(struct psk_app, fl.row), PSK_FL_ROWS },
            { "flowtitle", offsetof(struct psk_app, fl.row_title), PSK_FL_ROWS },
            { "flowfig", offsetof(struct psk_app, fl.row_fig), PSK_FL_ROWS },
            { "flowtalk", offsetof(struct psk_app, fl.trow), PSK_FL_TALK },
            { "flowsvc", offsetof(struct psk_app, fl.srow), PSK_FL_SVC },
            { "flowend", offsetof(struct psk_app, fl.s_end), 2 },
            { "flowdir", offsetof(struct psk_app, fl.s_dir_bar), 2 },
            { "flowtl", offsetof(struct psk_app, fl.s_tl), PSK_FLOW_TL },
        };
        size_t k;

        if (strcmp(name, "flowpage") == 0) {
            return a->page[PSK_TAB_FLOWS];
        }
        for (k = 0; k < sizeof(one) / sizeof(one[0]); k++) {
            if (strcmp(name, one[k].name) == 0) {
                return *(lv_obj_t **)((char *)a + one[k].off);
            }
        }
        for (k = 0; k < sizeof(many) / sizeof(many[0]); k++) {
            size_t n = strlen(many[k].prefix);

            if (strncmp(name, many[k].prefix, n) == 0 && name[n] >= '0' && name[n] <= '9' &&
                (name[n + 1] == '\0' || (name[n + 1] >= '0' && name[n + 1] <= '9' && name[n + 2] == '\0')) &&
                (i = atoi(name + n)) < many[k].count) {
                return ((lv_obj_t **)((char *)a + many[k].off))[i];
            }
        }
        return NULL;
    }
    /* PORT (protocol 11) */
    if (strncmp(name, "port", 4) == 0) {
        static const struct {
            const char *name;
            size_t off;
        } one[] = {
            { "portline", offsetof(struct psk_app, port_row) },   { "portempty", offsetof(struct psk_app, pt_empty) },
            { "porthero", offsetof(struct psk_app, pt_hero) },    { "portid", offsetof(struct psk_app, pt_port) },
            { "portname", offsetof(struct psk_app, pt_name) },    { "portdesc", offsetof(struct psk_app, pt_desc) },
            { "portfrom", offsetof(struct psk_app, pt_from) },    { "portnote", offsetof(struct psk_app, pt_note) },
            { "portfinds", offsetof(struct psk_app, pt_finds_panel) },
            { "portnbrs", offsetof(struct psk_app, pt_nbr_panel) }, { "portv6", offsetof(struct psk_app, pt_v6_panel) },
            { "portlimits", offsetof(struct psk_app, pt_limits) }, { "portchips", offsetof(struct psk_app, pt_chips) },
            { "porttiles", offsetof(struct psk_app, pt_tiles) },
        };
        static const struct {
            const char *prefix;
            size_t off;
            int count;
        } many[] = {
            { "portchip", offsetof(struct psk_app, pt_chip), PSK_PORT_CHIPS },
            { "porttile", offsetof(struct psk_app, pt_tile), PSK_PORT_TILES },
            { "porttag", offsetof(struct psk_app, pt_tile_tag), PSK_PORT_TILES },
            { "portvalue", offsetof(struct psk_app, pt_tile_value), PSK_PORT_TILES },
            { "portfind", offsetof(struct psk_app, pt_find), PSK_PT_FINDS },
            { "portnbr", offsetof(struct psk_app, pt_nbr), PSK_PT_NBRS },
            { "portrtr", offsetof(struct psk_app, pt_rtr), PSK_PT_RTRS },
        };
        size_t k;

        if (strcmp(name, "portpage") == 0) {
            return a->page[PSK_TAB_PORT];
        }
        for (k = 0; k < sizeof(one) / sizeof(one[0]); k++) {
            if (strcmp(name, one[k].name) == 0) {
                return *(lv_obj_t **)((char *)a + one[k].off);
            }
        }
        for (k = 0; k < sizeof(many) / sizeof(many[0]); k++) {
            size_t n = strlen(many[k].prefix);

            if (strncmp(name, many[k].prefix, n) == 0 && name[n] >= '0' && name[n] <= '9' && name[n + 1] == '\0' &&
                (i = name[n] - '0') < many[k].count) {
                return ((lv_obj_t **)((char *)a + many[k].off))[i];
            }
        }
        return NULL;
    }
    /* RECORDER (protocol 14) */
    if (strncmp(name, "rec", 3) == 0 || strncmp(name, "tl", 2) == 0) {
        static const struct {
            const char *name;
            size_t off;
        } one[] = {
            { "recrow", offsetof(struct psk_app, ru.row) },          { "recrowval", offsetof(struct psk_app, ru.row_val) },
            { "recsheet", offsetof(struct psk_app, ru.sheet) },      { "recuntil", offsetof(struct psk_app, ru.until) },
            { "recroom", offsetof(struct psk_app, ru.room) },        { "rectaken", offsetof(struct psk_app, ru.taken) },
            { "recfullsub", offsetof(struct psk_app, ru.full_sub) }, { "reclastsnote", offsetof(struct psk_app, ru.lasts_note) },
            { "recruns", offsetof(struct psk_app, ru.runs) },        { "recoff", offsetof(struct psk_app, ru.off) },
            { "recon", offsetof(struct psk_app, ru.on) },            { "recpanel", offsetof(struct psk_app, ru.panel) },
            { "rechero", offsetof(struct psk_app, ru.hero) },        { "recherocap", offsetof(struct psk_app, ru.hero_cap) },
            { "recsize", offsetof(struct psk_app, ru.size) },        { "recsizecap", offsetof(struct psk_app, ru.size_cap) },
            { "recgo", offsetof(struct psk_app, ru.go) },            { "tlpage", offsetof(struct psk_app, tl.page) },
            { "tlhead", offsetof(struct psk_app, tl.head) },         { "tlclose", offsetof(struct psk_app, tl.close) },
            { "tlchart", offsetof(struct psk_app, tl.chart) },       { "tlwhen", offsetof(struct psk_app, tl.when) },
            { "tlinto", offsetof(struct psk_app, tl.into) },         { "tlprev", offsetof(struct psk_app, tl.prev) },
            { "tlnext", offsetof(struct psk_app, tl.next) },         { "tlstate", offsetof(struct psk_app, tl.state) },
            { "tlstatetext", offsetof(struct psk_app, tl.state_text) }, { "tlopen", offsetof(struct psk_app, tl.open) },
            { "tlopennote", offsetof(struct psk_app, tl.open_note) }, { "tlevthead", offsetof(struct psk_app, tl.evt_head) },
            { "tlnear", offsetof(struct psk_app, tl.near) },         { "tlneartext", offsetof(struct psk_app, tl.near_text) },
            { "tlpager", offsetof(struct psk_app, tl.pager) },       { "tlevtprev", offsetof(struct psk_app, tl.evt_prev) },
            { "tlevtnext", offsetof(struct psk_app, tl.evt_next) },  { "tlflownote", offsetof(struct psk_app, tl.flow_note) },
            { "tllimits", offsetof(struct psk_app, tl.limits) },
        };
        static const struct {
            const char *prefix;
            size_t off;
            int count;
        } many[] = {
            { "recdur", offsetof(struct psk_app, ru.dur), PSK_REC_DURS },
            { "recbud", offsetof(struct psk_app, ru.bud), PSK_REC_BUDGETS },
            { "recfull", offsetof(struct psk_app, ru.full), PPC_REC_FULLS },
            { "reclasts", offsetof(struct psk_app, ru.lasts), PSK_REC_RATES },
            { "recholds", offsetof(struct psk_app, ru.holds), PSK_RS_LINES },
            { "recwhere", offsetof(struct psk_app, ru.where), PSK_RS_LINES },
            { "recline", offsetof(struct psk_app, ru.line), PSK_REC_PANEL_LINES },
            { "tlzoom", offsetof(struct psk_app, tl.zoom), PSK_RZOOMS },
            { "tlnote", offsetof(struct psk_app, tl.note), PSK_TL_NOTES },
            { "tlleg", offsetof(struct psk_app, tl.leg), PSK_RLEGENDS },
            { "tlthen", offsetof(struct psk_app, tl.then), PSK_TL_THEN },
            { "tlevt", offsetof(struct psk_app, tl.evt), PSK_TL_EVTS },
            { "tlevttitle", offsetof(struct psk_app, tl.evt_title), PSK_TL_EVTS },
            { "tlevtsub", offsetof(struct psk_app, tl.evt_sub), PSK_TL_EVTS },
            { "tlflow", offsetof(struct psk_app, tl.flow), PSK_TL_FLOWS },
            { "tlflowone", offsetof(struct psk_app, tl.flow_l1), PSK_TL_FLOWS },
        };
        size_t k;

        for (k = 0; k < sizeof(one) / sizeof(one[0]); k++) {
            if (strcmp(name, one[k].name) == 0) {
                return *(lv_obj_t **)((char *)a + one[k].off);
            }
        }
        for (k = 0; k < sizeof(many) / sizeof(many[0]); k++) {
            size_t n = strlen(many[k].prefix);

            if (strncmp(name, many[k].prefix, n) == 0 && name[n] >= '0' && name[n] <= '9' && name[n + 1] == '\0' &&
                (i = name[n] - '0') < many[k].count) {
                return ((lv_obj_t **)((char *)a + many[k].off))[i];
            }
        }
        return NULL;
    }
    if (strncmp(name, "dtag", 4) == 0 && (i = atoi(name + 4)) >= 0 && i < PSK_DIAG_LINES) {
        return a->ds_tag[i];
    }
    return NULL;
}

void psk_app_cost(void *priv, int64_t *worst_poll_us, int64_t *worst_frame_us, int reset)
{
    struct psk_app *a = priv;

    if (!a) {
        return;
    }
    if (worst_poll_us) {
        *worst_poll_us = a->worst_poll_us;
    }
    if (worst_frame_us) {
        *worst_frame_us = a->worst_frame_us;
    }
    if (reset) {
        a->worst_poll_us = 0;
        a->worst_poll_cpu_us = 0;
        a->worst_frame_us = 0;
    }
}

int64_t psk_app_cost_cpu(void *priv)
{
    const struct psk_app *a = priv;

    return a ? a->worst_poll_cpu_us : 0;
}

/* ---- the methods served on the shell's socket (app.h ipc_*, docs/api/shell.md) -------------- */

/* The shell calls these only while this app is in front (open, not locked, no
 * alarm). Not in front it answers capture.status with {"available": false}
 * itself and refuses every other capture.* name.
 *
 *   capture.status          reads
 *   capture.hold            HOLD and RESUME, as the capture bar's buttons
 *   capture.stop            STOP, as the capture bar's button
 *   capture.request_start   raises a sheet that asks; the shell opens the app
 *                           for it (ipc_opens), never through the lock
 *   capture.request_cancel  takes that sheet down again
 *   capture.start           starts a capture for a phone with Remote start
 *                           (amendment 15); opens the app, through the lock too
 *   capture.open            opens the app the same way, and starts nothing
 *   capture.request_live    raises a sheet that asks for a capture to be sent to
 *                           a command in an SSH session (amendment 13)
 *   capture.live_status     where that request stands, and its account
 *   capture.live_cancel     takes its sheet down again
 *
 * Nothing here saves a capture. One starts when a finger taps START, on the
 * setup screen or on the request's sheet (ADR-016 rules 1 and 1a), or by
 * capture.start, which only a phone with Remote start reaches. */
static const char *const psk_ipc_status[] = { "capture.status", NULL };
static const char *const psk_ipc_opens[] = { "capture.request_start", "capture.request_live", "capture.start",
                                             "capture.open", NULL };
static const char *const psk_ipc_unlocks[] = { "capture.start", "capture.open", NULL };

/* capture.status: the capture's state and aggregate figures, from the model
 * this app already holds. It reads; it sends the helper nothing, starts
 * nothing, changes nothing on the screen. */
static int psk_ipc_read(const struct psk_app *a, cJSON **result, const char **message)
{
    struct psk_remote_figures f;

    if (!a || !a->model) {
        /* The app could not be made: it is not there to be read. */
        *result = cJSON_CreateObject();
        if (!*result || !cJSON_AddBoolToObject(*result, "available", false)) {
            cJSON_Delete(*result);
            *result = NULL;
            *message = "out of memory";
            return POCKETIPC_ERR_BACKEND;
        }
        return 0;
    }
    remote_figures(a, &f);
    *result = psk_remote_json(&f);
    if (!*result) {
        *message = "out of memory";
        return POCKETIPC_ERR_BACKEND;
    }
    return 0;
}

/* A sheet is up over the capture bar: a confirmation, the filter, the saved
 * captures or a diagnosis. */
static bool sheet_up(const struct psk_app *a)
{
    return a->sheet_kind != PSK_SHEET_NONE || psk_fsheet_shown(a) || psk_ssheet_shown(a) || psk_dsheet_shown(a) ||
                 psk_refsheet_shown(a) ||
           psk_fw_shown(a) || psk_xsheet_shown(a) || psk_recsheet_shown(a) || psk_fm_shown(a);
}

bool psk_covered(const struct psk_app *a)
{
    return sheet_up(a);
}

/* capture.hold {on} and capture.stop: what the button of the same name does,
 * through the same function, and only when the capture bar offers it. The
 * answer is the state as it is now and whether the helper was told; the
 * change itself arrives as it does on the screen, when the helper answers
 * (capture.state). Asking for the state a capture is already in is no
 * fault and does nothing. */
static int psk_ipc_command(struct psk_app *a, const char *method, const cJSON *params, cJSON **result,
                           const char **message)
{
    struct psk_remote_figures f;
    enum psk_action act;
    bool told;
    cJSON *o;

    if (!a || !a->model) {
        *message = "PacketShark is not ready";
        return POCKETIPC_ERR_POLICY;
    }
    if (strcmp(method, "capture.stop") == 0) {
        act = PSK_ACT_STOP;
    } else {
        const cJSON *on = cJSON_IsObject(params) ? cJSON_GetObjectItemCaseSensitive(params, "on") : NULL;

        if (!cJSON_IsBool(on)) {
            *message = "on must be true or false";
            return POCKETIPC_ERR_INVALID_PARAMS;
        }
        act = cJSON_IsTrue(on) ? PSK_ACT_HOLD : PSK_ACT_RESUME;
    }
    if (!psk_action_offered(a, PSK_ACT_STOP)) {
        /* Setup, starting, stopped, saving, a helper that ended, a discard
         * on its way: there is no running capture to hold or stop. */
        *message = "nothing is capturing";
        return POCKETIPC_ERR_POLICY;
    }
    if (a->run_rec || psk_model_rec_alive(a->model)) {
        /* RECORDER: a recording is the person's own, hours of it: nobody
         * elsewhere holds or stops one (ADR-016 amendment 10, rule 71). */
        *message = "a recording runs on the unit";
        return POCKETIPC_ERR_POLICY;
    }
    if (sheet_up(a)) {
        /* A sheet covers the capture bar: no finger and no key reaches
         * HOLD or STOP now (psk_key), so no request does either. */
        *message = "a sheet is open on the unit";
        return POCKETIPC_ERR_POLICY;
    }
    remote_figures(a, &f);
    told = psk_action_offered(a, act);
    o = cJSON_CreateObject();
    if (!o || !cJSON_AddStringToObject(o, "state", psk_remote_state_name(f.state)) ||
        !cJSON_AddBoolToObject(o, "changing", told)) {
        cJSON_Delete(o);
        *message = "out of memory";
        return POCKETIPC_ERR_BACKEND;
    }
    if (told && capture_command(a, act) != 0) {
        cJSON_Delete(o);
        *message = "the capture helper did not take it";
        return POCKETIPC_ERR_BACKEND;
    }
    *result = o;
    return 0;
}

/* The name a request gives for who is asking, as the sheet may show it:
 * letters, digits, space, dot, dash and underscore, PSK_CLIENT_TEXT - 1 at
 * most. Anything else in it is left out; nothing of it is kept after the
 * sheet. */
static void client_text(const cJSON *v, char *out, size_t n)
{
    const char *s = cJSON_IsString(v) ? v->valuestring : "";
    size_t at = 0;

    for (; *s && at + 1 < n; s++) {
        if ((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '.' ||
            *s == '-' || *s == '_' || (*s == ' ' && at > 0 && out[at - 1] != ' ')) {
            out[at++] = *s;
        }
    }
    while (at > 0 && out[at - 1] == ' ') {
        at--;
    }
    out[at] = '\0';
}

/* The name an asker gives its request, so that only it can take it back:
 * 1 to PSK_TOKEN_TEXT - 1 hex digits. */
static bool token_ok(const cJSON *v)
{
    const char *s = cJSON_IsString(v) ? v->valuestring : "";
    size_t n = strlen(s);
    size_t i;

    if (n == 0 || n >= PSK_TOKEN_TEXT) {
        return false;
    }
    for (i = 0; i < n; i++) {
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) {
            return false;
        }
    }
    return true;
}

/* capture.request_start {iface, limit_s, client, request}: asks the person at the
 * unit. It raises the sheet and does nothing else: no helper, no capture, no
 * choice changed. Only setup can be asked, only for what a tap could choose
 * there with HEADERS and a time limit, and only one request at a time; it is
 * not queued and not remembered. The answer says the sheet is up; what the
 * person does arrives as capture.state. */
static int psk_ipc_ask(struct psk_app *a, const cJSON *params, cJSON **result, const char **message)
{
    const cJSON *iface = cJSON_IsObject(params) ? cJSON_GetObjectItemCaseSensitive(params, "iface") : NULL;
    const cJSON *limit = cJSON_IsObject(params) ? cJSON_GetObjectItemCaseSensitive(params, "limit_s") : NULL;
    const cJSON *client = cJSON_IsObject(params) ? cJSON_GetObjectItemCaseSensitive(params, "client") : NULL;
    const cJSON *token = cJSON_IsObject(params) ? cJSON_GetObjectItemCaseSensitive(params, "request") : NULL;
    bool offered = false;
    cJSON *o;
    int i;

    if (!a || !a->model) {
        *message = "PacketShark is not ready";
        return POCKETIPC_ERR_POLICY;
    }
    if (!cJSON_IsString(iface) || !cJSON_IsNumber(limit) || (client && !cJSON_IsString(client)) ||
        (token && !token_ok(token))) {
        *message = "iface and limit_s are needed; client is a text and request a short hex name";
        return POCKETIPC_ERR_INVALID_PARAMS;
    }
    if (a->sheet_kind == PSK_SHEET_REQUEST) {
        *message = "a request is already shown";
        return POCKETIPC_ERR_POLICY;
    }
    if (a->starting || psk_capture_present(a)) {
        *message = "a capture is running";
        return POCKETIPC_ERR_POLICY;
    }
    if (a->failed_view || a->discarding) {
        *message = "PacketShark is not on its setup screen";
        return POCKETIPC_ERR_POLICY;
    }
    if (sheet_up(a)) {
        *message = "a sheet is open on the unit";
        return POCKETIPC_ERR_POLICY;
    }
    for (i = 0; i < a->nifs; i++) {
        /* a companion never asks for AIR (ADR-016 amendment 4, rule 22) */
        offered |= strcmp(a->ifs[i].name, iface->valuestring) == 0 && psk_iface_usable(&a->ifs[i]) && !a->ifs[i].air;
    }
    if (!offered) {
        *message = "that interface is not offered";
        return POCKETIPC_ERR_POLICY;
    }
    offered = false;
    for (i = 0; i < PSK_LIMITS; i++) {
        offered |= psk_limit_min[i] != 0 && limit->valuedouble == (double)(psk_limit_min[i] * 60u);
    }
    if (!offered) {
        *message = "that time limit is not offered";
        return POCKETIPC_ERR_POLICY;
    }
    o = cJSON_CreateObject();
    if (!o || !cJSON_AddBoolToObject(o, "shown", true)) {
        cJSON_Delete(o);
        *message = "out of memory";
        return POCKETIPC_ERR_BACKEND;
    }
    client_text(client, a->req_client, sizeof(a->req_client));
    snprintf(a->req_token, sizeof(a->req_token), "%s", token ? token->valuestring : "");
    a->req_last = PSK_RQ_NONE;
    snprintf(a->req_iface, sizeof(a->req_iface), "%s", iface->valuestring);
    a->req_limit_s = (uint32_t)limit->valuedouble;
    a->req_deadline_ms = psk_now() + PSK_REQUEST_MS;
    a->req_shown_ms = psk_now();
    a->req_outcome = 0;
    if (a->cur != PSK_TAB_LIVE) {
        psk_select_tab(a, PSK_TAB_LIVE); /* the sheet is over the setup screen it asks about */
    }
    psk_sheet_show(a, PSK_SHEET_REQUEST);
    *result = o;
    return 0;
}

/* What a START from outside may ask for: an interface setup offers and never
 * AIR, a time limit of the list. */
static bool remote_offered(const struct psk_app *a, const char *iface, double limit_s, const char **message)
{
    bool offered = false;
    bool timed = false;
    int i;

    for (i = 0; i < a->nifs; i++) {
        offered |= strcmp(a->ifs[i].name, iface) == 0 && psk_iface_usable(&a->ifs[i]) && !a->ifs[i].air;
    }
    for (i = 0; i < PSK_LIMITS; i++) {
        timed |= psk_limit_min[i] != 0 && limit_s == (double)(psk_limit_min[i] * 60u);
    }
    if (!offered || !timed) {
        *message = offered ? "that time limit is not offered" : "that interface is not offered";
    }
    return offered && timed;
}

/* capture.start {iface, limit_s, client}: a phone the owner gave Remote start
 * begins a capture with nobody here (ADR-016 amendment 15). HEADERS with a
 * time limit, as a request's START; never FULL, never a recording. The
 * packets of a capture a person here began are never thrown away for it. */
static int psk_ipc_start(struct psk_app *a, const cJSON *params, cJSON **result, const char **message)
{
    const cJSON *iface = cJSON_GetObjectItemCaseSensitive(params, "iface");
    const cJSON *limit = cJSON_GetObjectItemCaseSensitive(params, "limit_s");
    const cJSON *client = cJSON_GetObjectItemCaseSensitive(params, "client");

    if (!a || !a->model) {
        *message = "PacketShark is not ready";
        return POCKETIPC_ERR_POLICY;
    }
    if (!cJSON_IsString(iface) || !cJSON_IsNumber(limit) || (client && !cJSON_IsString(client))) {
        *message = "iface and limit_s are needed; client is a text";
        return POCKETIPC_ERR_INVALID_PARAMS;
    }
    if (a->starting || a->remote_go) {
        *message = "a capture is starting";
        return POCKETIPC_ERR_POLICY;
    }
    if (sheet_up(a)) {
        *message = "a sheet is open on the unit";
        return POCKETIPC_ERR_POLICY;
    }
    if (psk_capture_present(a) && !psk_reopened(a) &&
        (a->model->state != PPC_STATE_STOPPED || !a->by_companion)) {
        *message = "a capture is on the unit";
        return POCKETIPC_ERR_POLICY;
    }
    if (!remote_offered(a, iface->valuestring, limit->valuedouble, message)) {
        return POCKETIPC_ERR_POLICY;
    }
    client_text(client, a->req_client, sizeof(a->req_client));
    a->req_token[0] = '\0';
    a->req_last = PSK_RQ_NONE;
    a->req_outcome = 0;
    snprintf(a->req_iface, sizeof(a->req_iface), "%s", iface->valuestring);
    a->req_limit_s = (uint32_t)limit->valuedouble;
    a->remote_go = true;
    a->remote_go_ms = psk_now();
    *result = cJSON_CreateObject();
    if (*result) {
        cJSON_AddBoolToObject(*result, "starting", true);
    }
    return 0;
}

/* Leaving PacketShark now would end a capture (app.h busy): not one that is
 * kept when it is left, nor a file that is on the card. */
static bool psk_busy(void *priv)
{
    const struct psk_app *a = priv;

    return a && a->model && (a->starting || (psk_capture_present(a) && !psk_reopened(a) && !psk_stays(a) &&
                                             !(a->by_companion && a->model->state == PPC_STATE_STOPPED)));
}

/* capture.request_cancel {request}: whoever asked no longer does (the phone
 * went, or lost its right to ask). The sheet goes as if refused.
 *
 * It takes down the sheet and nothing else: a capture that a tap on START
 * has begun is not a request any more and is out of its reach. And it takes
 * down only the request it names: a cancel that was meant for an earlier
 * request, arriving late, leaves a newer one alone. A request that was
 * given no name is cancelled by a cancel with none. */
static int psk_ipc_unask(struct psk_app *a, const cJSON *params, cJSON **result, const char **message)
{
    const cJSON *token = cJSON_IsObject(params) ? cJSON_GetObjectItemCaseSensitive(params, "request") : NULL;
    cJSON *o;

    if (token && !token_ok(token)) {
        *message = "request is a short hex name";
        return POCKETIPC_ERR_INVALID_PARAMS;
    }
    if (!a || !a->model || a->sheet_kind != PSK_SHEET_REQUEST) {
        *message = "no request is shown";
        return POCKETIPC_ERR_POLICY;
    }
    if (strcmp(a->req_token, token ? token->valuestring : "") != 0) {
        *message = "that is not the request shown";
        return POCKETIPC_ERR_POLICY;
    }
    o = cJSON_CreateObject();
    if (!o || !cJSON_AddBoolToObject(o, "shown", false)) {
        cJSON_Delete(o);
        *message = "out of memory";
        return POCKETIPC_ERR_BACKEND;
    }
    psk_sheet_hide(a);
    request_over(a, PSK_RR_REFUSED);
    *result = o;
    return 0;
}

static const char *live_word(unsigned state)
{
    static const char *const words[] = { "none", "shown", "running", "refused", "timeout", "failed" };

    return state < sizeof(words) / sizeof(words[0]) ? words[state] : "none";
}

/* An address's characters and no other: the sheet shows it and the helper
 * reads it (ppc_live_exclude). */
static bool addr_text(const cJSON *v, char out[PPC_ADDR_TEXT])
{
    const char *s = cJSON_IsString(v) ? v->valuestring : "";
    size_t n = strlen(s);

    if (n < 2 || n >= PPC_ADDR_TEXT || strspn(s, "0123456789abcdefABCDEF:.") != n) {
        return false;
    }
    memcpy(out, s, n + 1);
    return true;
}

static bool port_of(const cJSON *v, uint16_t *out)
{
    if (!cJSON_IsNumber(v) || v->valuedouble < 1 || v->valuedouble > 65535 || v->valuedouble != (int)v->valuedouble) {
        return false;
    }
    *out = (uint16_t)v->valuedouble;
    return true;
}

/* capture.request_live {request, iface, limit_s, full, client_addr,
 * client_port, server_addr, server_port}: a command in an SSH session asks
 * for a capture to be sent to it. It raises a sheet and does nothing else,
 * as capture.request_start does; the gateway does not know its name. */
static int psk_ipc_live(struct psk_app *a, const cJSON *params, cJSON **result, const char **message)
{
    const cJSON *token = cJSON_GetObjectItemCaseSensitive(params, "request");
    const cJSON *iface = cJSON_GetObjectItemCaseSensitive(params, "iface");
    const cJSON *limit = cJSON_GetObjectItemCaseSensitive(params, "limit_s");
    const cJSON *full = cJSON_GetObjectItemCaseSensitive(params, "full");
    bool offered = false;
    bool timed = false;
    cJSON *o;
    int i;

    if (!a || !a->model) {
        *message = "PacketShark is not ready";
        return POCKETIPC_ERR_POLICY;
    }
    if (!cJSON_IsString(token) || !ppc_live_token_ok(token->valuestring) || !cJSON_IsString(iface) ||
        !cJSON_IsNumber(limit) || (full && !cJSON_IsBool(full))) {
        *message = "request, iface and limit_s are needed";
        return POCKETIPC_ERR_INVALID_PARAMS;
    }
    if (a->starting || psk_capture_present(a)) {
        *message = "a capture is on the unit; it is never joined";
        return POCKETIPC_ERR_POLICY;
    }
    if (a->failed_view || a->discarding || sheet_up(a)) {
        *message = "PacketShark is not on its setup screen";
        return POCKETIPC_ERR_POLICY;
    }
    for (i = 0; i < a->nifs; i++) {
        offered |= strcmp(a->ifs[i].name, iface->valuestring) == 0 && psk_iface_usable(&a->ifs[i]) && !a->ifs[i].air;
    }
    for (i = 0; i < PSK_LIMITS; i++) {
        timed |= psk_limit_min[i] != 0 && limit->valuedouble == (double)(psk_limit_min[i] * 60u);
    }
    if (!offered || !timed) {
        *message = offered ? "that time limit is not offered" : "that interface is not offered";
        return POCKETIPC_ERR_POLICY;
    }
    o = cJSON_CreateObject();
    if (!o || !cJSON_AddBoolToObject(o, "shown", true)) {
        cJSON_Delete(o);
        *message = "out of memory";
        return POCKETIPC_ERR_BACKEND;
    }
    memset(&a->lv, 0, sizeof(a->lv));
    snprintf(a->lv.token, sizeof(a->lv.token), "%s", token->valuestring);
    snprintf(a->lv.iface, sizeof(a->lv.iface), "%s", iface->valuestring);
    a->lv.limit_s = (uint32_t)limit->valuedouble;
    a->lv.full = cJSON_IsTrue(full);
    if (!addr_text(cJSON_GetObjectItemCaseSensitive(params, "client_addr"), a->lv.client) ||
        !addr_text(cJSON_GetObjectItemCaseSensitive(params, "server_addr"), a->lv.server) ||
        !port_of(cJSON_GetObjectItemCaseSensitive(params, "client_port"), &a->lv.cport) ||
        !port_of(cJSON_GetObjectItemCaseSensitive(params, "server_port"), &a->lv.sport)) {
        a->lv.client[0] = '\0'; /* no whole connection: the helper leaves out all of port 22 */
    }
    a->lv.shown_ms = psk_now();
    a->lv.state = PSK_LV_SHOWN;
    if (a->cur != PSK_TAB_LIVE) {
        psk_select_tab(a, PSK_TAB_LIVE);
    }
    psk_sheet_show(a, PSK_SHEET_LIVE);
    *result = o;
    return 0;
}

/* capture.live_status and capture.live_cancel {request}: for whoever asked,
 * by the name it gave. Counts, and nothing a packet said. */
static int psk_ipc_live_of(struct psk_app *a, bool cancel, const cJSON *params, cJSON **result, const char **message)
{
    const cJSON *token = cJSON_GetObjectItemCaseSensitive(params, "request");
    cJSON *o;

    if (!a || !a->model || !cJSON_IsString(token) || !a->lv.token[0] || strcmp(a->lv.token, token->valuestring) != 0) {
        *message = "that is not the live request of this unit";
        return POCKETIPC_ERR_POLICY;
    }
    if (cancel && a->sheet_kind == PSK_SHEET_LIVE) {
        psk_sheet_hide(a);
        a->lv.state = PSK_LV_REFUSED;
    }
    o = cJSON_CreateObject();
    if (!o || !cJSON_AddStringToObject(o, "state", live_word(a->lv.state)) ||
        !cJSON_AddStringToObject(o, "why", a->lv.why) ||
        !cJSON_AddNumberToObject(o, "sent", (double)a->model->live_sent) ||
        !cJSON_AddNumberToObject(o, "not_sent", (double)a->model->live_unsent)) {
        cJSON_Delete(o);
        *message = "out of memory";
        return POCKETIPC_ERR_BACKEND;
    }
    *result = o;
    return 0;
}

static int psk_ipc_request(void *priv, const char *method, const cJSON *params, cJSON **result,
                           const char **message)
{
    struct psk_app *a = priv;

    if (a && strcmp(method, "capture.status") == 0) {
        /* Somebody outside the app is reading the capture's figures: the
         * header says so (rule 20; the poll paints it). Reading is this
         * method and no other: a request to hold or stop, a start request
         * or the taking back of one reads nothing and does not say so. */
        a->reader_ms = psk_now();
        a->reader_seen = true;
    }
    if (strcmp(method, "capture.request_start") == 0) {
        return psk_ipc_ask(priv, params, result, message);
    }
    if (strcmp(method, "capture.start") == 0) {
        return psk_ipc_start(priv, params, result, message);
    }
    if (strcmp(method, "capture.open") == 0) {
        *result = cJSON_CreateObject(); /* the shell has opened it */
        return 0;
    }
    if (strcmp(method, "capture.request_live") == 0) {
        return psk_ipc_live(priv, params, result, message);
    }
    if (strcmp(method, "capture.live_status") == 0 || strcmp(method, "capture.live_cancel") == 0) {
        return psk_ipc_live_of(priv, strcmp(method, "capture.live_cancel") == 0, params, result, message);
    }
    if (strcmp(method, "capture.request_cancel") == 0) {
        return psk_ipc_unask(priv, params, result, message);
    }
    if (strcmp(method, "capture.status") == 0) {
        return psk_ipc_read(priv, result, message);
    }
    if (strcmp(method, "capture.hold") == 0 || strcmp(method, "capture.stop") == 0) {
        return psk_ipc_command(priv, method, params, result, message);
    }
    *message = "unknown method";
    return POCKETIPC_ERR_UNKNOWN_METHOD;
}

LV_IMAGE_DECLARE(pos_app_icon_packetshark);

/* The power key while PacketShark is open (app.h screen_off; ADR-016 rule
 * 14, and rule 64 of amendment 10). A capture never goes on behind a dark
 * panel: the screen stays on and says how to put it out. The exception is a
 * recording, which the owner started for hours and alone may darken the
 * screen over; with no capture there is nothing to hide. */
static const char *psk_screen_off(void *priv)
{
    struct psk_app *a = priv;
    bool hold;

    if (!a) {
        return NULL;
    }
    if (a->stay && a->stay_ran) {
        return NULL; /* amendment 11, rule 78 */
    }
    a->dark_rec = psk_model_recording(a->model);
    hold = a->model->running && a->model->state == PPC_STATE_HOLD;
    if (a->dark_rec || (!a->starting && !hold && !(a->model->running && a->model->state == PPC_STATE_CAPTURING))) {
        return NULL;
    }
    return hold ? "A capture is on hold. Stop it to turn the screen off." : "A capture is running. Stop it to turn the screen off.";
}

static void wake_read(void *user)
{
    (void)user;
}

/* Back on: a recording that ran under the cover is said, as running or as
 * ended, before anything else is done. A tap puts the words away; it opens
 * nothing, as opening PacketShark anew would end the recording. */
static void psk_screen_on(void *priv)
{
    struct psk_app *a = priv;
    char title[64];
    char body[160];
    struct pocketos_notice n = { .app_id = "packetshark", .source = "PACKETSHARK", .title = title, .body = body,
                                 .accent = -1, .on_open = wake_read, .hold_ms = 6000 };

    if (a && a->stay && a->stay_ran) {
        char text[200];

        a->stay_ran = false; /* said again only if it still runs (stay_watch) */
        n.body = text;
        psk_bg_title(a->model, a->run_rec, title, sizeof(title));
        psk_bg_text(a->model, a->run_rec, a->run_full, a->run_limit_s, text, sizeof(text));
        pocketos_shell_notify(&n);
        return;
    }
    if (!a || !a->dark_rec) {
        return;
    }
    a->dark_rec = false;
    psk_rec_awake(a->model, title, sizeof(title), body, sizeof(body));
    pocketos_shell_notify(&n);
}

const struct pocketos_app app_packetshark = {
    .id = "packetshark",
    .name = "PacketShark",
    .icon = LV_SYMBOL_WIFI,
    /* First-party, drawn in the icon extension's line language: a fin over a
     * baseline that runs on as stepped bars (docs/design/doors-app-icons,
     * the concept the owner accepted with DS §59.8). */
    .icon_mask = &pos_app_icon_packetshark,
    .create = psk_create,
    .tick = NULL,
    .destroy = psk_destroy,
    /* Fullscreen (DS §30.8): no status cluster competes with the state hint
     * in the header. */
    .chrome = POCKETOS_CHROME_NONE,
    .back = psk_back,
    /* The header's back slab leaves the app; Back asks first (above). */
    .back_slab_in_app = true,
    /* Landscape draws its own top row, with a back slab of its own, the
     * state and the capture's buttons (DS §59.7, mockup 08; M9). */
    .header = POCKETOS_HEADER_NONE_LANDSCAPE,
    .ipc_prefix = "capture.",
    .ipc_request = psk_ipc_request,
    .ipc_status = psk_ipc_status,
    .ipc_opens = psk_ipc_opens,
    .ipc_unlocks = psk_ipc_unlocks,
    .busy = psk_busy,
    .screen_off = psk_screen_off,
    .screen_on = psk_screen_on,
    /* A capture that stayed when the app was left (psk_bg.h) */
    .shutdown = psk_bg_end,
    .ipc_away = psk_bg_status,
};
