/*
 * A capture behind another screen. See psk_bg.h.
 *
 * Copyright (c) 2026 Doors authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_bg.h"
#include "psk_promisc.h"

#include "psk_remote.h"

#include "pocketlog/pocketlog.h"

#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    bool on;
    struct psk_session *session;
    struct psk_model *model;
    struct psk_bg_ui ui;
    uint64_t changed;
    lv_timer_t *timer;
    bool ended;        /* it runs no more: its packets, or why it failed, wait */
    int64_t leaving_ms; /* a recording is over and its helper was told to go; 0 not */
} bg;

/* ---- words ------------------------------------------------------------------------------------ */

static const char *span(uint64_t ms, char *buf, size_t n)
{
    unsigned s = (unsigned)(ms / 1000u);

    if (s >= 3600u && s % 3600u < 60u) {
        snprintf(buf, n, "%u h", s / 3600u);
    } else if (s >= 3600u) {
        snprintf(buf, n, "%u h %02u min", s / 3600u, s / 60u % 60u);
    } else if (s >= 60u && s % 60u == 0) {
        snprintf(buf, n, "%u min", s / 60u);
    } else if (s >= 60u) {
        snprintf(buf, n, "%u min %02u s", s / 60u, s % 60u);
    } else {
        snprintf(buf, n, "%u s", s);
    }
    return buf;
}

static const char *why(const struct psk_model *m)
{
    if (!m->running) {
        return "the capture helper stopped, and its packets went with it";
    }
    switch (m->reason) {
    case PPC_REASON_USER:
        return "you stopped it";
    case PPC_REASON_LIMIT:
        return "its time was up";
    case PPC_REASON_LINK:
        return "the link was lost";
    case PPC_REASON_END:
        return "the replay ended";
    case PPC_REASON_RECEIVER:
        return "the computer it was sent to went away";
    case PPC_REASON_STORAGE:
        return "the storage ended it";
    default:
        return "the interface could not be read any more";
    }
}

static bool is_running(const struct psk_model *m)
{
    return m->running && (m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD);
}

void psk_bg_title(const struct psk_model *m, bool rec, char *buf, size_t n)
{
    if (!is_running(m)) {
        snprintf(buf, n, "%s", rec ? "The recording has ended" : m->running ? "Capture stopped" : "The capture has ended");
    } else {
        snprintf(buf, n, "%s%s %s", m->mirror ? (rec ? "Recording a mirror port" : "Capturing a mirror port") : rec ? "Recording" : "Capturing", m->state == PPC_STATE_HOLD ? " on hold," : " on", m->iface);
    }
}

void psk_bg_text(const struct psk_model *m, bool rec, bool full, uint32_t limit_s, char *buf, size_t n)
{
    char t[32];
    char l[32];
    char c[24];

    span(m->c.elapsed_ms, t, sizeof(t));
    psk_fmt_count(m->c.seen > UINT32_MAX ? UINT32_MAX : (uint32_t)m->c.seen, c, sizeof(c));
    if (!is_running(m)) {
        snprintf(buf, n, "It ended after %s: %s.%s", t, why(m),
                 rec ? " It is in Captures." : m->running ? " Its packets stay in memory until you save or discard them." : "");
        return;
    }
    if (limit_s) {
        span((uint64_t)limit_s * 1000u, l, sizeof(l));
    }
    snprintf(buf, n, "%s so far, %s packets.%s%s It ends %s%s.", t, c, m->mirror ? " Other people's traffic is in it."
             : m->live == PPC_LIVE_ON ? " Every packet is sent to a computer over SSH." : "", full ? " FULL: payload is kept too." : "",
             limit_s ? "by itself after " : "when you stop it", limit_s ? l : "");
}

/* ---- the mark ----------------------------------------------------------------------------------- */

static void describe(char *buf, size_t n)
{
    psk_bg_text(bg.model, bg.ui.run_rec, bg.ui.run_full, bg.ui.run_limit_s, buf, n);
}

static void stop(void)
{
    if (bg.on && is_running(bg.model)) {
        psk_session_stop(bg.session); /* the poll hears that it has */
    }
}

static void release(void)
{
    if (bg.timer) {
        lv_timer_delete(bg.timer);
    }
    free(bg.session);
    free(bg.model);
    memset(&bg, 0, sizeof(bg));
}

void psk_bg_end(void)
{
    if (!bg.on) {
        return;
    }
    LOG_INFO("packetshark: the capture behind another screen is ended");
    psk_session_abandon(bg.session, PSK_DESTROY_GRACE_MS);
    psk_promisc_ended();
    release();
    pocketos_shell_set_live(NULL);
}

static bool mark(void)
{
    char title[64];
    const struct psk_model *m = bg.model;
    bool run = is_running(m);
    bool held = m->state == PPC_STATE_HOLD;
    struct pocketos_live l = {
        .app_id = "packetshark",
        .title = title,
        .held = run && held,
        .warn = run && (held || bg.ui.run_full),
        .ended = bg.ended,
        .describe = describe,
        .stop = stop,
        .discard = bg.ui.run_rec ? NULL : psk_bg_end, /* a recording is on the card */
        .end = psk_bg_end,
    };

    psk_bg_title(m, bg.ui.run_rec, title, sizeof(title));
    l.label = m->live == PPC_LIVE_ON && run
                  ? (held ? "SENDING HELD" : bg.ui.run_full ? "SENDING FULL" : "SENDING")
              : m->mirror && !bg.ended
                  ? (bg.ui.run_rec ? (held && run ? "MIRROR REC HELD" : "MIRROR REC")
                                   : (held && run ? "MIRROR HELD" : bg.ui.run_full ? "MIRROR FULL" : "MIRROR"))
              : bg.ended ? (bg.ui.run_rec ? "RECORDING ENDED" : "CAPTURE STOPPED")
              : held && run ? (bg.ui.run_rec ? "RECORDING HELD" : "CAPTURE HELD")
              : bg.ui.run_rec ? "RECORDING"
              : bg.ui.run_full ? "CAPTURE FULL"
                               : "CAPTURE";
    return pocketos_shell_set_live(&l);
}

static void tell_end(void)
{
    char title[64];
    char text[200];

    psk_bg_title(bg.model, bg.ui.run_rec, title, sizeof(title));
    describe(text, sizeof(text));
    pocketos_shell_live_ended("packetshark", title, text);
}

static void on_poll(lv_timer_t *t)
{
    struct psk_model *m = bg.model;
    uint64_t changed = psk_session_poll(bg.session, m, psk_now());

    (void)t;
    bg.changed |= changed;
    if (bg.leaving_ms) {
        /* A recording is over and said; its files are whole. */
        if (!psk_session_active(bg.session) || psk_now() - bg.leaving_ms >= PSK_BG_LEAVE_MS) {
            psk_bg_end();
        }
        return;
    }
    if (bg.ended || !(changed & (PSK_CHANGED_STATE | PSK_CHANGED_EXITED | PSK_CHANGED_REC | PSK_CHANGED_LIVE))) {
        return;
    }
    if (is_running(m)) {
        if (!mark()) {
            psk_bg_end(); /* no mark, no capture (rule 76) */
        }
        return;
    }
    if (bg.ui.run_rec && m->running && psk_model_rec_alive(m)) {
        return; /* its last file is being closed */
    }
    psk_promisc_ended();
    LOG_INFO("packetshark: the capture behind another screen ended (%s)", m->running ? "stopped" : "helper gone");
    if (bg.ui.run_rec) {
        tell_end();
        psk_session_discard(bg.session);
        bg.leaving_ms = psk_now();
        bg.ended = true;
        if (!mark()) {
            psk_bg_end();
        }
        return;
    }
    bg.ended = true;
    if (m->reason != PPC_REASON_USER || !m->running) {
        tell_end(); /* not said to the person who has just tapped STOP */
    }
    if (!mark()) {
        psk_bg_end();
    }
}

/* ---- changing hands ----------------------------------------------------------------------------- */

bool psk_bg_active(void)
{
    return bg.on;
}

bool psk_bg_take(struct psk_session *session, struct psk_model *model, const struct psk_bg_ui *ui)
{
    if (bg.on) {
        return false; /* cannot be: opening PacketShark took it back */
    }
    memset(&bg, 0, sizeof(bg));
    bg.session = session;
    bg.model = model;
    bg.ui = *ui;
    bg.ended = !is_running(model);
    bg.timer = lv_timer_create(on_poll, PSK_BG_POLL_MS, NULL);
    if (!bg.timer || !mark()) {
        if (bg.timer) {
            lv_timer_delete(bg.timer);
        }
        memset(&bg, 0, sizeof(bg));
        return false;
    }
    bg.on = true;
    LOG_INFO("packetshark: left; the capture goes on behind other screens");
    return true;
}

bool psk_bg_give(struct psk_session **session, struct psk_model **model, struct psk_bg_ui *ui, uint64_t *changed)
{
    if (!bg.on) {
        return false;
    }
    if (bg.leaving_ms) {
        psk_bg_end(); /* a recording that is over: it is in CAPTURES, and setup opens */
        return false;
    }
    *session = bg.session;
    *model = bg.model;
    *ui = bg.ui;
    *changed = bg.changed;
    bg.session = NULL;
    bg.model = NULL;
    release();
    pocketos_shell_set_live(NULL);
    LOG_INFO("packetshark: opened; its capture is back in front");
    return true;
}

void psk_bg_status(const char *method, struct cJSON *result)
{
    struct psk_remote_figures f;

    if (!bg.on || strcmp(method, "capture.status") != 0) {
        return;
    }
    cJSON_AddBoolToObject(result, "background", true);
    psk_remote_take(bg.model, bg.model->running ? PSK_REMOTE_CAPTURE : PSK_REMOTE_ENDED, bg.ui.run_full, bg.ui.run_limit_s,
                    bg.ui.by_companion, &f);
    cJSON_AddStringToObject(result, "state", psk_remote_state_name(f.state));
}
