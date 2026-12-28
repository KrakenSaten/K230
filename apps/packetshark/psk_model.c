/*
 * PacketShark's model in the shell. See psk_model.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_model.h"
#include "psk_net.h"

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void psk_model_init(struct psk_model *m)
{
    memset(m, 0, sizeof(*m));
    psk_class_legend(false);
    m->state = PPC_STATE_IDLE;
    m->in_open = -1;
}

void psk_model_helper_started(struct psk_model *m, int64_t now_ms)
{
    (void)now_ms;
    m->running = true;
    m->hello = false;
    m->exit = PSK_EXIT_NONE;
    m->exit_value = 0;
    m->had_capture = false;
    m->shed = false;
    m->caps[0] = '\0';
    m->err_code[0] = '\0';
    m->err_text[0] = '\0';
    /* a new helper: Ethernet's words until its medium line says otherwise */
    m->air = false;
    m->mirror = false;
    m->live = PPC_LIVE_NONE;
    memset(&m->ref, 0, sizeof(m->ref));
    m->live_sent = m->live_unsent = 0;
    memset(&m->plan, 0, sizeof(m->plan));
    m->reopening = false; /* R5: the app says so when this helper reopens a file */
    m->reopened = false;
    memset(&m->ro, 0, sizeof(m->ro));
    /* RECORDER: the recording this helper is to make or open says itself;
     * the timeline stays until another recording's takes its place */
    m->have_rec = false;
    memset(&m->rc, 0, sizeof(m->rc));
    m->have_rinfo = false;
    memset(&m->ri, 0, sizeof(m->ri));
    m->have_rwin = false;
    memset(&m->rw, 0, sizeof(m->rw));
    psk_class_legend(false);
    psk_model_clear_packets(m);
}

void psk_model_clear_packets(struct psk_model *m)
{
    m->rows_open = false;
    m->row_count = 0;
    m->rows_match = 0;
    m->rows_first_rank = 0;
    m->rows_anchor = 0;
    m->pkt_open = false;
    m->have_pkt = false;
    m->pins = 0;
    m->pin_seq = 0;
    m->want_marks = 0;
    m->marks_buckets = 0;
    m->marks_mask = 0;
    /* The network intelligence's lists name packets: they go too. */
    m->want_net = 0;
    m->net_open = false;
    m->have_net_lists = false;
    memset(&m->net, 0, sizeof(m->net));
    /* And the marks: they are moments of that capture. */
    m->nmarks = 0;
    m->first_mark = 0;
    memset(&m->last_mark, 0, sizeof(m->last_mark));
    m->want_in[0] = m->want_in[1] = 0;
    m->in_open = -1;
    m->have_in[0] = m->have_in[1] = false;
    m->want_ev = 0;
    m->ev_open = false;
    m->have_ev = false;
    /* PORT's lists name packets too (protocol 11); its totals and identity
     * stay, as the network's totals do. */
    m->want_port = 0;
    m->port_open = false;
    m->have_port_lists = false;
    memset(&m->port, 0, sizeof(m->port));
    /* FLOW (protocol 12): its lists name packets and its totals a capture
     * that is gone; all of it goes with the helper. */
    psk_model_clear_flow(m);
    /* EVIDENCE OUT (protocol 13): a view's expression and an export are
     * this helper's; nothing of them outlives it. */
    m->want_vexpr = 0;
    m->have_vexpr = false;
    memset(&m->vx, 0, sizeof(m->vx));
    m->want_xcount = 0;
    m->have_xcount = false;
    memset(&m->xc, 0, sizeof(m->xc));
    m->xc_fail[0] = '\0';
    m->want_export = 0;
    m->xp_phase = PSK_XP_NONE;
    memset(&m->xp, 0, sizeof(m->xp));
    /* RECORDER (protocol 14): no answer of a helper that went is awaited;
     * what the timeline shows is the recording's, and stays */
    m->want_hist = 0;
    m->hist_open = false;
    m->want_hevts = 0;
    m->hevts_req = 0;
    m->want_hflows = 0;
    m->hflows_req = 0;
}

void psk_model_clear_flow(struct psk_model *m)
{
    m->have_flow = false;
    memset(&m->ft, 0, sizeof(m->ft));
    m->want_flows = 0;
    m->want_fmap = 0;
    m->flows_open = 0;
    m->have_flows = false;
    m->have_fmap = false;
    memset(&m->flows, 0, sizeof(m->flows));
    memset(&m->fmap, 0, sizeof(m->fmap));
    m->want_flow = 0;
    m->flow_open = false;
    m->have_flow_one = false;
    memset(&m->flow1, 0, sizeof(m->flow1));
    m->want_flowof = 0;
    m->have_flowof = false;
    memset(&m->flowof, 0, sizeof(m->flowof));
    m->want_talk = 0;
    m->talk_open = false;
    m->have_talk = false;
    memset(&m->talk, 0, sizeof(m->talk));
    m->want_svc = 0;
    m->svc_open = false;
    m->have_svc = false;
    memset(&m->svc, 0, sizeof(m->svc));
}

void psk_model_helper_stopped(struct psk_model *m, enum psk_exit why, int value, int64_t now_ms)
{
    (void)now_ms;
    m->running = false;
    m->hello = false;
    /* A helper that left on its own while it held a capture went wrong,
     * whatever its status: the packets went with it. */
    if (why == PSK_EXIT_NORMAL && m->had_capture &&
        (m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD || m->state == PPC_STATE_SAVING)) {
        why = PSK_EXIT_UNEXPECTED;
    }
    m->exit = why;
    m->exit_value = value;
    /* The packets went with the helper (D10): no row or packet stays. */
    psk_model_clear_packets(m);
}

bool psk_model_has_packets(const struct psk_model *m)
{
    return m->running && m->had_capture && m->state != PPC_STATE_IDLE;
}

static void bin_clear_steps(struct psk_model *m)
{
    memset(m->bin_found, 0, sizeof(m->bin_found));
    memset(m->bin_lost, 0, sizeof(m->bin_lost));
    m->step_found = 0;
    m->step_lost = 0;
}

static uint32_t step_of(uint64_t now, uint64_t before)
{
    uint64_t d = now > before ? now - before : 0;

    return d > UINT32_MAX ? UINT32_MAX : (uint32_t)d;
}

/* The new stats line against the one in force: what it counted more, in the
 * newest second there is a bin for, or kept for the next bin when the line
 * is of a second whose bin has not come yet. */
static void stats_step(struct psk_model *m, const struct ppc_counters *now)
{
    const struct ppc_counters *was = &m->c;
    uint64_t second = now->elapsed_ms / 1000u;
    uint64_t f = 0;
    uint64_t g = 0;
    uint32_t found;
    uint32_t lost;
    unsigned i;

    if (now->elapsed_ms < was->elapsed_ms || now->elapsed_ms - was->elapsed_ms > PSK_STEP_MS) {
        return;
    }
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        f += now->sig[i];
        g += was->sig[i];
    }
    found = step_of(f, g);
    lost = step_of(now->kdrop + now->ifdrop, was->kdrop + was->ifdrop);
    if (second < m->bin_next && m->bin_next - second <= PSK_BINS) {
        m->bin_found[second % PSK_BINS] += found;
        m->bin_lost[second % PSK_BINS] += lost;
    } else if (second >= m->bin_next) {
        m->step_found += found;
        m->step_lost += lost;
    }
}

static void bin_store(struct psk_model *m, uint64_t second, const uint32_t cls[PPC_CLASS_COUNT], uint32_t held)
{
    unsigned i = (unsigned)(second % PSK_BINS);
    uint64_t s;

    /* Seconds the helper skipped (a dropped snapshot) are cleared, so an
     * old second never shows in a new one's place. */
    if (second >= m->bin_next && second - m->bin_next < PSK_BINS) {
        for (s = m->bin_next; s < second; s++) {
            memset(m->bins[s % PSK_BINS], 0, sizeof(m->bins[0]));
            m->bin_held[s % PSK_BINS] = 0;
            m->bin_found[s % PSK_BINS] = 0;
            m->bin_lost[s % PSK_BINS] = 0;
        }
    } else if (second >= m->bin_next) {
        memset(m->bins, 0, sizeof(m->bins));
        memset(m->bin_held, 0, sizeof(m->bin_held));
        memset(m->bin_found, 0, sizeof(m->bin_found));
        memset(m->bin_lost, 0, sizeof(m->bin_lost));
    }
    if (second >= m->bin_next) {
        m->bin_found[i] = m->step_found;
        m->bin_lost[i] = m->step_lost;
        m->step_found = 0;
        m->step_lost = 0;
    }
    memcpy(m->bins[i], cls, sizeof(m->bins[i]));
    m->bin_held[i] = held;
    if (second + 1u > m->bin_next) {
        m->bin_next = second + 1u;
    }
}

void psk_model_clear_hist(struct psk_model *m)
{
    m->want_hist = 0;
    m->hist_open = false;
    m->have_hist = false;
    memset(&m->hist, 0, sizeof(m->hist));
    m->want_hevts = 0;
    m->hevts_req = 0;
    m->have_hevts = false;
    memset(&m->hevts, 0, sizeof(m->hevts));
    m->want_hflows = 0;
    m->hflows_req = 0;
    m->have_hflows = false;
    memset(&m->hflows, 0, sizeof(m->hflows));
}

bool psk_model_rec_alive(const struct psk_model *m)
{
    return m->running && m->have_rec && (m->rc.phase == PPC_RECP_ON || m->rc.phase == PPC_RECP_ENDING);
}

bool psk_model_recording(const struct psk_model *m)
{
    return m->running && m->have_rec && m->rc.phase == PPC_RECP_ON;
}

/* RECORDER (protocol 14): the recording's figures any time; each answer of
 * the timeline whole, for the newest request of its kind only. */
static uint64_t rec_apply(struct psk_model *m, const struct ppc_evt *e)
{
    switch (e->kind) {
    case PPC_EVT_REC:
        if (e->u.rec.phase == PPC_RECP_FAILED && !(m->have_rec && m->rc.phase == PPC_RECP_FAILED)) {
            /* The card took no more: what the helper says from here on is of
             * what the card has, which may be less than it had said. What
             * was answered before is of the old figures. */
            m->have_hist = false;
            m->have_hevts = false;
            m->have_hflows = false;
        }
        m->rc = e->u.rec;
        m->have_rec = true;
        return PSK_CHANGED_REC;
    case PPC_EVT_REC_INFO:
        m->ri = e->u.rec_info;
        m->have_rinfo = true;
        return PSK_CHANGED_REC;
    case PPC_EVT_REC_WINDOW:
        /* A stretch is in the buffer: from here on it is a reopened capture
         * (R5), HEADERS as every recording is (ADR-016 amendment 10, rule
         * 59), named by its recording. */
        m->rw = e->u.rec_window;
        m->have_rwin = true;
        m->reopened = true;
        memset(&m->ro, 0, sizeof(m->ro));
        m->ro.keep = PPC_KEEP_HEADERS;
        snprintf(m->ro.name, sizeof(m->ro.name), "%s", m->have_rec ? m->rc.name : "");
        return PSK_CHANGED_RECWIN | PSK_CHANGED_REOPEN | PSK_CHANGED_STATE;
    case PPC_EVT_HIST_BEGIN:
        if (m->want_hist == 0 || e->u.hist_head.req != m->want_hist) {
            m->hist_open = false; /* stale: an answer to an older request */
            return 0;
        }
        memset(&m->hist_next, 0, sizeof(m->hist_next));
        m->hist_next.head = e->u.hist_head;
        m->hist_open = true;
        return 0;
    case PPC_EVT_HIST_COL:
        if (m->hist_open && e->u.hist_col.req == m->want_hist && e->u.hist_col.i < m->hist_next.head.cols &&
            e->u.hist_col.i < PPC_HIST_COLS) {
            m->hist_next.col[e->u.hist_col.i] = e->u.hist_col;
            m->hist_next.n++;
        }
        return 0;
    case PPC_EVT_HIST_END:
        if (m->hist_open && e->u.hist_head.req == m->want_hist) {
            m->hist_open = false;
            m->hist = m->hist_next;
            m->have_hist = true;
            return PSK_CHANGED_HIST;
        }
        m->hist_open = false;
        return 0;
    case PPC_EVT_HIST_EVT:
        if (m->want_hevts == 0 || e->u.hist_evt.req != m->want_hevts) {
            return 0;
        }
        if (m->hevts_req != m->want_hevts) {
            memset(&m->hevts_next, 0, sizeof(m->hevts_next));
            m->hevts_req = m->want_hevts;
        }
        if (m->hevts_next.n < PPC_HIST_EVT_PAGE) {
            m->hevts_next.e[m->hevts_next.n++] = e->u.hist_evt;
        }
        return 0;
    case PPC_EVT_HIST_EVTS_END:
        if (m->want_hevts == 0 || e->u.hist_total.req != m->want_hevts) {
            return 0;
        }
        if (m->hevts_req != m->want_hevts) {
            memset(&m->hevts_next, 0, sizeof(m->hevts_next)); /* none in the stretch */
        }
        m->hevts = m->hevts_next;
        m->hevts.total = e->u.hist_total.total;
        m->hevts_req = 0;
        m->have_hevts = true;
        return PSK_CHANGED_HEVTS;
    case PPC_EVT_HIST_FLOW:
        if (m->want_hflows == 0 || e->u.hist_flow.req != m->want_hflows) {
            return 0;
        }
        if (m->hflows_req != m->want_hflows) {
            memset(&m->hflows_next, 0, sizeof(m->hflows_next));
            m->hflows_req = m->want_hflows;
        }
        if (m->hflows_next.n < PPC_HIST_FLOW_MAX) {
            m->hflows_next.f[m->hflows_next.n++] = e->u.hist_flow;
        }
        return 0;
    case PPC_EVT_HIST_FLOWS_END:
        if (m->want_hflows == 0 || e->u.hist_total.req != m->want_hflows) {
            return 0;
        }
        if (m->hflows_req != m->want_hflows) {
            memset(&m->hflows_next, 0, sizeof(m->hflows_next));
        }
        m->hflows = m->hflows_next;
        m->hflows.minutes = e->u.hist_total.total;
        m->hflows_req = 0;
        m->have_hflows = true;
        return PSK_CHANGED_HFLOWS;
    default:
        return 0;
    }
}

uint64_t psk_model_apply(struct psk_model *m, const struct ppc_evt *e, int64_t now_ms)
{
    switch (e->kind) {
    case PPC_EVT_HELLO:
        m->hello = true;
        snprintf(m->version, sizeof(m->version), "%s", e->u.hello.version);
        snprintf(m->backend, sizeof(m->backend), "%s", e->u.hello.backend);
        return PSK_CHANGED_HELLO;
    case PPC_EVT_STATE:
        if (e->u.state.state == PPC_STATE_CAPTURING && m->state == PPC_STATE_IDLE) {
            /* A new capture: the last one's figures and graph go. */
            memset(&m->c, 0, sizeof(m->c));
            m->have_stats = false;
            memset(m->bins, 0, sizeof(m->bins));
            memset(m->bin_held, 0, sizeof(m->bin_held));
            bin_clear_steps(m);
            m->bin_next = 0;
            m->save = PSK_SAVE_NONE;
            m->save_name[0] = '\0';
            m->save_fail[0] = '\0';
            m->rec = PSK_SAVE_NONE;
            m->rec_name[0] = '\0';
            m->rec_fail[0] = '\0';
            m->rec_bytes = 0;
            memset(&m->d, 0, sizeof(m->d));
            m->have_diag = false;
            memset(&m->nt, 0, sizeof(m->nt));
            m->have_net = false;
            memset(&m->net, 0, sizeof(m->net));
            m->have_net_lists = false;
            m->net_open = false;
            memset(&m->at, 0, sizeof(m->at));
            m->have_air = false;
            memset(&m->airl, 0, sizeof(m->airl));
            m->have_air_lists = false;
            m->air_open = false;
            /* PORT (protocol 11): what the last capture heard of its port */
            memset(&m->pt, 0, sizeof(m->pt));
            m->have_port = false;
            memset(&m->pid, 0, sizeof(m->pid));
            m->have_port_id = false;
            m->port_id_ms = 0;
            memset(&m->port, 0, sizeof(m->port));
            m->have_port_lists = false;
            m->port_open = false;
            /* FLOW (protocol 12): the last capture's flows */
            psk_model_clear_flow(m);
        }
        if (e->u.state.state != PPC_STATE_IDLE) {
            m->had_capture = true;
        }
        m->state = e->u.state.state;
        m->reason = e->u.state.reason;
        snprintf(m->iface, sizeof(m->iface), "%s", e->u.state.iface);
        m->speed = e->u.state.speed;
        m->clock_set = e->u.state.clock_set != 0;
        return PSK_CHANGED_STATE;
    case PPC_EVT_STATS:
        /* Counters only grow within a session; a stats line from before the
         * session's own state (there is none) cannot arrive, so this is a
         * plain replace. */
        stats_step(m, &e->u.stats);
        m->c = e->u.stats;
        m->have_stats = true;
        m->stats_ms = now_ms;
        return PSK_CHANGED_STATS;
    case PPC_EVT_BIN:
        bin_store(m, e->u.bin.second, e->u.bin.cls, e->u.bin.held);
        return PSK_CHANGED_BIN;
    case PPC_EVT_ERROR:
        snprintf(m->err_code, sizeof(m->err_code), "%s", e->u.error.code);
        snprintf(m->err_text, sizeof(m->err_text), "%s", e->u.error.text);
        m->err_ms = now_ms;
        return PSK_CHANGED_ERROR;
    case PPC_EVT_LIVE:
        m->live_sent = e->u.live.sent;
        m->live_unsent = e->u.live.unsent;
        if (m->live != e->u.live.state) {
            m->live = e->u.live.state;
            return PSK_CHANGED_LIVE | PSK_CHANGED_STATE;
        }
        return PSK_CHANGED_LIVE;
    case PPC_EVT_REF_ITEM:
        /* a place looked at; or, asked to compare, why it could not */
        if (m->ref.state == PSK_REF_ASKED && strcmp(e->u.ref.code, "ok") != 0) {
            m->ref.at = e->u.ref;
            m->ref.state = PSK_REF_REFUSED;
        } else if (m->ref.nitem < PPC_REF_FILES) {
            m->ref.item[m->ref.nitem++] = e->u.ref;
        }
        return PSK_CHANGED_REF;
    case PPC_EVT_REF_SAVED:
        snprintf(m->ref.saved_code, sizeof(m->ref.saved_code), "%s", e->u.ref.code);
        return PSK_CHANGED_REF;
    case PPC_EVT_REF_BEGIN:
        m->ref.at = e->u.ref;
        m->ref.rows = m->ref.nnamed = 0;
        m->ref.state = PSK_REF_COMING;
        return 0;
    case PPC_EVT_REF_ROW:
        m->ref.row[e->u.ref_row.row] = e->u.ref_row;
        m->ref.rows |= (uint8_t)(1u << e->u.ref_row.row);
        return 0;
    case PPC_EVT_REF_NAME:
        if (m->ref.nnamed < PSK_REF_NAMES) {
            m->ref.name[m->ref.nnamed++] = e->u.ref_name;
        }
        return 0;
    case PPC_EVT_REF_END:
        if (m->ref.state == PSK_REF_COMING && m->ref.rows == (1u << PPC_RFR_COUNT) - 1u) {
            m->ref.state = PSK_REF_DONE;
            return PSK_CHANGED_REF;
        }
        return 0;
    case PPC_EVT_NOTE:
        if (strcmp(e->u.note.key, "caps") == 0) {
            snprintf(m->caps, sizeof(m->caps), "%s", e->u.note.value);
        } else if (strcmp(e->u.note.key, "shed") == 0) {
            m->shed = strcmp(e->u.note.value, "1") == 0;
        } else if (strcmp(e->u.note.key, "mirror") == 0) {
            m->mirror = strcmp(e->u.note.value, "1") == 0;
            return PSK_CHANGED_NOTE | PSK_CHANGED_STATE;
        }
        return PSK_CHANGED_NOTE;
    case PPC_EVT_ROWS_BEGIN:
        if (e->u.rows.req != m->want_req || m->want_req == 0) {
            m->rows_open = false; /* stale: an answer to an older request */
            return 0;
        }
        m->rows_open = true;
        m->row_count = 0;
        m->rows_first_seq = e->u.rows.first_seq;
        m->rows_last_seq = e->u.rows.last_seq;
        m->rows_filter_id = e->u.rows.filter_id;
        m->rows_first_rank = e->u.rows.first_rank;
        m->rows_match = e->u.rows.match;
        m->rows_anchor = e->u.rows.anchor_rank;
        return 0;
    case PPC_EVT_ROW:
        if (m->rows_open && m->row_count < PSK_ROW_CACHE) {
            m->rows[m->row_count++] = e->u.row;
        }
        return 0;
    case PPC_EVT_ROWS_END:
        if (m->rows_open && e->u.rows.req == m->want_req) {
            m->rows_open = false;
            return PSK_CHANGED_ROWS;
        }
        m->rows_open = false;
        return 0;
    case PPC_EVT_PKT_BEGIN:
        if (e->u.pkt.req != m->want_pkt || m->want_pkt == 0) {
            m->pkt_open = false;
            return 0;
        }
        memset(&m->pkt_next, 0, sizeof(m->pkt_next));
        m->pkt_next.head = e->u.pkt;
        m->pkt_open = true;
        return 0;
    case PPC_EVT_PKT_ENDS:
        if (m->pkt_open) {
            m->pkt_next.src = e->u.ends.src;
            m->pkt_next.dst = e->u.ends.dst;
        }
        return 0;
    case PPC_EVT_LAYER:
        if (m->pkt_open && m->pkt_next.nlayers < PSK_LAYERS && e->u.layer.index == m->pkt_next.nlayers) {
            struct psk_layer *l = &m->pkt_next.layer[m->pkt_next.nlayers++];

            l->cls = e->u.layer.cls;
            snprintf(l->name, sizeof(l->name), "%s", e->u.layer.name);
            snprintf(l->text, sizeof(l->text), "%s", e->u.layer.text);
        }
        return 0;
    case PPC_EVT_FIELD:
        if (m->pkt_open && m->pkt_next.nfields < PSK_FIELDS && e->u.field.layer < m->pkt_next.nlayers) {
            struct psk_field *f = &m->pkt_next.field[m->pkt_next.nfields++];

            f->layer = (uint8_t)e->u.field.layer;
            snprintf(f->name, sizeof(f->name), "%s", e->u.field.name);
            snprintf(f->text, sizeof(f->text), "%s", e->u.field.text);
            f->off = e->u.field.off;
            f->len = e->u.field.len;
            snprintf(f->filter, sizeof(f->filter), "%s", e->u.field.filter);
        }
        return 0;
    case PPC_EVT_HEX:
        if (m->pkt_open && m->pkt_next.nhex < PSK_HEX_LINES) {
            struct psk_hex *h = &m->pkt_next.hex[m->pkt_next.nhex++];

            h->off = e->u.hex.off;
            snprintf(h->hex, sizeof(h->hex), "%s", e->u.hex.hex);
            snprintf(h->ascii, sizeof(h->ascii), "%s", e->u.hex.ascii);
        }
        return 0;
    case PPC_EVT_FINDING:
        if (m->pkt_open && m->pkt_next.nfindings < PSK_FINDINGS) {
            struct psk_finding *fd = &m->pkt_next.finding[m->pkt_next.nfindings++];

            fd->layer = (uint8_t)(e->u.finding.layer < PSK_LAYERS ? e->u.finding.layer : 0);
            snprintf(fd->text, sizeof(fd->text), "%s", e->u.finding.text);
        }
        return 0;
    case PPC_EVT_DETAIL:
        if (m->pkt_open && m->pkt_next.ndetails < PSK_DETAILS) {
            struct psk_finding *fd = &m->pkt_next.detail[m->pkt_next.ndetails++];

            fd->layer = (uint8_t)(e->u.finding.layer < PSK_LAYERS ? e->u.finding.layer : 0);
            snprintf(fd->text, sizeof(fd->text), "%s", e->u.finding.text);
        }
        return 0;
    case PPC_EVT_DIAG:
        m->d = e->u.diag;
        m->have_diag = true;
        return PSK_CHANGED_DIAG;
    case PPC_EVT_NET:
        m->nt = e->u.net;
        m->have_net = true;
        return PSK_CHANGED_NET;
    case PPC_EVT_NET_BEGIN:
        if (e->u.net_req != m->want_net || m->want_net == 0) {
            m->net_open = false; /* stale: an answer to an older request */
            return 0;
        }
        memset(&m->net_next, 0, sizeof(m->net_next));
        m->net_open = true;
        return 0;
    case PPC_EVT_NET_HOST:
        if (m->net_open && m->net_next.nhosts < PPC_NET_WIRE_HOSTS) {
            m->net_next.host[m->net_next.nhosts++] = e->u.net_host;
        }
        return 0;
    case PPC_EVT_NET_SRV:
        if (m->net_open && m->net_next.nservers < PPC_NET_WIRE_SERVERS) {
            m->net_next.srv[m->net_next.nservers++] = e->u.net_srv;
        }
        return 0;
    case PPC_EVT_NET_LEASE:
        if (m->net_open && m->net_next.nleases < PPC_NET_WIRE_LEASES) {
            m->net_next.lease[m->net_next.nleases++] = e->u.net_lease;
        }
        return 0;
    case PPC_EVT_NET_EVT:
        if (m->net_open && m->net_next.nevents < PPC_NET_WIRE_EVENTS) {
            m->net_next.evt[m->net_next.nevents++] = e->u.net_evt;
        }
        return 0;
    case PPC_EVT_NET_END:
        if (m->net_open && e->u.net_req == m->want_net) {
            m->net_open = false;
            m->net = m->net_next;
            m->have_net_lists = true;
            return PSK_CHANGED_NETLIST;
        }
        m->net_open = false;
        return 0;
    case PPC_EVT_PORT:
        m->pt = e->u.port;
        m->have_port = true;
        return PSK_CHANGED_PORT;
    case PPC_EVT_PORT_ID:
        /* What PORT headlines, whole, whenever it changes (any time). */
        m->pid = e->u.port_id;
        m->have_port_id = true;
        m->port_id_ms = now_ms;
        return PSK_CHANGED_PORT;
    case PPC_EVT_PORT_BEGIN:
        if (e->u.port_head.req != m->want_port || m->want_port == 0) {
            m->port_open = false; /* stale: an answer to an older request */
            return 0;
        }
        memset(&m->port_next, 0, sizeof(m->port_next));
        m->port_next.head = e->u.port_head;
        m->port_open = true;
        return 0;
    case PPC_EVT_PORT_NBR:
        if (m->port_open && m->port_next.nnbr < PPC_PORT_WIRE_NBRS) {
            m->port_next.nbr[m->port_next.nnbr++] = e->u.port_nbr;
        }
        return 0;
    case PPC_EVT_PORT_STP:
        if (m->port_open && m->port_next.nstp < PPC_PORT_WIRE_STP) {
            m->port_next.stp[m->port_next.nstp++] = e->u.port_stp;
        }
        return 0;
    case PPC_EVT_PORT_DOT1X:
        if (m->port_open) {
            m->port_next.dot1x = e->u.port_dot1x;
            m->port_next.have_dot1x = true;
        }
        return 0;
    case PPC_EVT_PORT_VLAN:
        if (m->port_open && m->port_next.nvlan < PPC_PORT_WIRE_VLANS) {
            m->port_next.vlan[m->port_next.nvlan++] = e->u.port_vlan;
        }
        return 0;
    case PPC_EVT_PORT_RTR:
        if (m->port_open && m->port_next.nrtr < PPC_PORT_WIRE_RTRS) {
            m->port_next.rtr[m->port_next.nrtr++] = e->u.port_rtr;
        }
        return 0;
    case PPC_EVT_PORT_PFX:
        if (m->port_open && m->port_next.npfx < PPC_PORT_WIRE_PFX) {
            m->port_next.pfx[m->port_next.npfx++] = e->u.port_pfx;
        }
        return 0;
    case PPC_EVT_PORT_D6:
        if (m->port_open && m->port_next.nd6 < PPC_PORT_WIRE_D6) {
            m->port_next.d6[m->port_next.nd6++] = e->u.port_d6;
        }
        return 0;
    case PPC_EVT_PORT_EVT:
        if (m->port_open && m->port_next.nevt < PPC_PORT_WIRE_EVENTS && e->u.port_evt.kind != PPC_PK_NONE &&
            e->u.port_evt.kind < PPC_PK_COUNT) {
            m->port_next.evt[m->port_next.nevt++] = e->u.port_evt;
        }
        return 0;
    case PPC_EVT_PORT_END:
        if (m->port_open && e->u.port_head.req == m->want_port) {
            m->port_open = false;
            m->port = m->port_next;
            m->have_port_lists = true;
            return PSK_CHANGED_PORTLIST;
        }
        m->port_open = false;
        return 0;
    /* FLOW (protocol 12): the totals any time; each answer whole, for the
     * newest request of its kind only. A page is the list's or the map's
     * by its request. */
    case PPC_EVT_FLOW_TOTALS:
        m->ft = e->u.flow_totals;
        m->have_flow = true;
        return PSK_CHANGED_FLOW;
    case PPC_EVT_FLOWS_BEGIN:
        if (m->want_flows && e->u.flows_head.req == m->want_flows) {
            m->flows_open = 1;
        } else if (m->want_fmap && e->u.flows_head.req == m->want_fmap) {
            m->flows_open = 2;
        } else {
            m->flows_open = 0; /* stale: an answer to an older request */
            return 0;
        }
        memset(&m->flows_next, 0, sizeof(m->flows_next));
        m->flows_next.head = e->u.flows_head;
        return 0;
    case PPC_EVT_FLOWS_ROW:
        if (m->flows_open && m->flows_next.nrows < PPC_FLOW_WIRE_ROWS) {
            m->flows_next.row[m->flows_next.nrows++] = e->u.flow_row;
        }
        return 0;
    case PPC_EVT_FLOWS_END:
        if (m->flows_open == 1 && e->u.flows_head.req == m->want_flows) {
            m->flows_open = 0;
            m->flows = m->flows_next;
            m->have_flows = true;
            return PSK_CHANGED_FLOWS;
        }
        if (m->flows_open == 2 && e->u.flows_head.req == m->want_fmap) {
            m->flows_open = 0;
            m->fmap = m->flows_next;
            m->have_fmap = true;
            return PSK_CHANGED_FLOWS;
        }
        m->flows_open = 0;
        return 0;
    case PPC_EVT_FLOW_DETAIL:
        /* flow.detail opens one flow's answer; it carries no request, so it
         * is the newest request's when that asked for this flow. */
        if (m->want_flow == 0) {
            m->flow_open = false;
            return 0;
        }
        memset(&m->flow1_next, 0, sizeof(m->flow1_next));
        m->flow1_next.d = e->u.flow_detail;
        m->flow_open = true;
        return 0;
    case PPC_EVT_FLOW_SERIES:
        if (m->flow_open && e->u.flow_series.id == m->flow1_next.d.row.id && e->u.flow_series.dir < 2u &&
            e->u.flow_series.n <= PPC_FLOW_SERIES_N) {
            m->flow1_next.series[e->u.flow_series.dir] = e->u.flow_series;
            m->flow1_next.have_series |= (uint8_t)(1u << e->u.flow_series.dir);
        }
        return 0;
    case PPC_EVT_FLOW_END:
        if (m->flow_open && e->u.flows_head.req == m->want_flow) {
            m->flow_open = false;
            m->flow1 = m->flow1_next;
            m->have_flow_one = true;
            return PSK_CHANGED_FLOWONE;
        }
        m->flow_open = false;
        return 0;
    case PPC_EVT_FLOW_OF:
        if (m->want_flowof == 0 || e->u.flow_of.req != m->want_flowof) {
            return 0;
        }
        m->flowof = e->u.flow_of;
        m->have_flowof = true;
        return PSK_CHANGED_FLOWOF;
    case PPC_EVT_TALK_BEGIN:
        if (e->u.flows_head.req != m->want_talk || m->want_talk == 0) {
            m->talk_open = false;
            return 0;
        }
        memset(&m->talk_next, 0, sizeof(m->talk_next));
        m->talk_next.head = e->u.flows_head;
        m->talk_open = true;
        return 0;
    case PPC_EVT_TALK_ROW:
        if (m->talk_open && m->talk_next.n < PPC_FLOW_WIRE_TALKERS) {
            m->talk_next.t[m->talk_next.n++] = e->u.flow_talker;
        }
        return 0;
    case PPC_EVT_TALK_END:
        if (m->talk_open && e->u.flows_head.req == m->want_talk) {
            m->talk_open = false;
            m->talk = m->talk_next;
            m->have_talk = true;
            return PSK_CHANGED_TALKERS;
        }
        m->talk_open = false;
        return 0;
    case PPC_EVT_SVC_BEGIN:
        if (e->u.flows_head.req != m->want_svc || m->want_svc == 0) {
            m->svc_open = false;
            return 0;
        }
        memset(&m->svc_next, 0, sizeof(m->svc_next));
        m->svc_next.head = e->u.flows_head;
        m->svc_open = true;
        return 0;
    case PPC_EVT_SVC_ROW:
        if (m->svc_open && m->svc_next.n < PPC_FLOW_WIRE_SVC && e->u.flow_svc.service < PPC_SVC_COUNT) {
            m->svc_next.s[m->svc_next.n++] = e->u.flow_svc;
        }
        return 0;
    case PPC_EVT_SVC_END:
        if (m->svc_open && e->u.flows_head.req == m->want_svc) {
            m->svc_open = false;
            m->svc = m->svc_next;
            m->have_svc = true;
            return PSK_CHANGED_SERVICES;
        }
        m->svc_open = false;
        return 0;
    case PPC_EVT_MARK:
        m->last_mark = e->u.mark;
        m->nmarks = e->u.mark.id;
        m->first_mark = e->u.mark.first;
        m->last_mark_ms = now_ms;
        return PSK_CHANGED_MARK;
    case PPC_EVT_MEDIUM:
        /* Before the capture's first state: the legend and the views follow it. */
        m->air = e->u.medium.air != 0;
        m->plan = e->u.medium.plan;
        psk_class_legend(m->air);
        return PSK_CHANGED_MEDIUM;
    case PPC_EVT_AIR:
        m->at = e->u.air;
        m->have_air = true;
        return PSK_CHANGED_AIR;
    case PPC_EVT_AIR_BEGIN:
        if (e->u.air_head.req != m->want_air || m->want_air == 0) {
            m->air_open = false;
            return 0;
        }
        memset(&m->air_next, 0, sizeof(m->air_next));
        m->air_next.facts = e->u.air_head.facts;
        m->air_open = true;
        return 0;
    case PPC_EVT_AIR_BSS:
        if (m->air_open && m->air_next.nbss < PPC_AIR_WIRE_BSS) {
            m->air_next.bss[m->air_next.nbss++] = e->u.air_bss;
        }
        return 0;
    case PPC_EVT_AIR_STA:
        if (m->air_open && m->air_next.nsta < PPC_AIR_WIRE_STA) {
            m->air_next.sta[m->air_next.nsta++] = e->u.air_sta;
        }
        return 0;
    case PPC_EVT_AIR_CH:
        if (m->air_open && m->air_next.nch < PPC_AIR_WIRE_CHANS) {
            m->air_next.ch[m->air_next.nch++] = e->u.air_ch;
        }
        return 0;
    case PPC_EVT_AIR_FACT:
        if (m->air_open && m->air_next.nfact < PPC_AIR_WIRE_FACTS) {
            m->air_next.fact[m->air_next.nfact++] = e->u.air_fact;
        }
        return 0;
    case PPC_EVT_AIR_END:
        if (m->air_open && e->u.air_head.req == m->want_air) {
            m->air_open = false;
            m->airl = m->air_next;
            m->have_air_lists = true;
            return PSK_CHANGED_AIRLIST;
        }
        m->air_open = false;
        return 0;
    case PPC_EVT_EV_BEGIN:
        if (e->u.ev_head.req != m->want_ev || m->want_ev == 0) {
            m->ev_open = false; /* stale: an answer to an older request */
            return 0;
        }
        memset(&m->ev_next, 0, sizeof(m->ev_next));
        m->ev_next.air = m->air ? 1u : 0u;
        m->ev_next.head = e->u.ev_head;
        m->ev_open = true;
        return 0;
    case PPC_EVT_EV_WIN:
        if (m->ev_open) {
            m->ev_next.win[e->u.ev_win.side] = e->u.ev_win;
        }
        return 0;
    case PPC_EVT_EV_OBS:
        if (m->ev_open && m->ev_next.nobs[e->u.ev_obs.side] < PPC_EV_KEEP) {
            m->ev_next.obs[e->u.ev_obs.side][m->ev_next.nobs[e->u.ev_obs.side]++] = e->u.ev_obs;
        }
        return 0;
    case PPC_EVT_EV_END:
        if (m->ev_open && e->u.ev_req == m->want_ev) {
            m->ev_open = false;
            m->ev = m->ev_next;
            m->have_ev = true;
            /* The answer says which marks are held now. */
            m->first_mark = m->ev.head.first;
            if (m->ev.head.last > m->nmarks) {
                m->nmarks = m->ev.head.last;
            }
            return PSK_CHANGED_EVID;
        }
        m->ev_open = false;
        return 0;
    case PPC_EVT_IN_BEGIN: {
        unsigned p = e->u.in_head.pair;

        if (p > 1u || e->u.in_head.req != m->want_in[p] || m->want_in[p] == 0) {
            m->in_open = -1; /* stale: an answer to an older request */
            return 0;
        }
        memset(&m->in_next, 0, sizeof(m->in_next));
        m->in_next.head = e->u.in_head;
        m->in_open = (int8_t)p;
        return 0;
    }
    case PPC_EVT_IN_VIS:
        if (m->in_open >= 0 && m->in_next.nvis < 2) {
            m->in_next.vis[e->u.in_vis.side] = e->u.in_vis;
            m->in_next.nvis++;
        }
        return 0;
    case PPC_EVT_IN_CMP:
        if (m->in_open >= 0 && e->u.in_cmp.metric < PPC_IN_METRICS) {
            m->in_next.cmp[e->u.in_cmp.metric] = e->u.in_cmp;
            m->in_next.have |= (uint8_t)(1u << e->u.in_cmp.metric);
        }
        return 0;
    case PPC_EVT_IN_END:
        if (m->in_open >= 0 && e->u.ev_req == m->want_in[m->in_open] && m->in_next.nvis == 2 &&
            m->in_next.have == (1u << PPC_IN_METRICS) - 1u) {
            unsigned p = (unsigned)m->in_open;

            m->insight[p] = m->in_next;
            m->have_in[p] = true;
            m->in_open = -1;
            return PSK_CHANGED_INTEL;
        }
        m->in_open = -1;
        return 0;
    case PPC_EVT_MARKS:
        if (e->u.marks.req != m->want_marks || m->want_marks == 0) {
            return 0;
        }
        m->marks_view = e->u.marks.view_id;
        m->marks_match = e->u.marks.match;
        m->marks_buckets = e->u.marks.buckets;
        m->marks_mask = e->u.marks.mask;
        return PSK_CHANGED_MARKS;
    case PPC_EVT_RECORD:
        /* The session record beside the capture (protocol 9, R1.0): its
         * name, only one the helper could have made, or why it is not
         * there. */
        if (e->u.saved.phase == PPC_SAVE_DONE && ppc_record_name_ok(e->u.saved.name)) {
            m->rec = PSK_SAVE_DONE;
            m->rec_bytes = e->u.saved.bytes;
            snprintf(m->rec_name, sizeof(m->rec_name), "%s", e->u.saved.name);
            m->rec_fail[0] = '\0';
        } else {
            m->rec = PSK_SAVE_FAILED;
            m->rec_bytes = 0;
            m->rec_name[0] = '\0';
            snprintf(m->rec_fail, sizeof(m->rec_fail), "%.*s", (int)sizeof(m->rec_fail) - 1,
                     e->u.saved.phase == PPC_SAVE_FAIL ? e->u.saved.name : "io");
        }
        return PSK_CHANGED_SAVE;
    case PPC_EVT_REOPENED:
        /* R5: only a name the helper could have made (the parser checked
         * it); the figures are the record's, already checked by the helper */
        m->reopened = true;
        m->ro = e->u.reopened;
        return PSK_CHANGED_REOPEN | PSK_CHANGED_STATE;
    case PPC_EVT_SAVED:
        m->save_packets = e->u.saved.packets;
        m->save_total = e->u.saved.total;
        m->save_bytes = e->u.saved.bytes;
        if (e->u.saved.phase == PPC_SAVE_RUN && m->save != PSK_SAVE_RUNNING) {
            /* a new save: its record is not known yet */
            m->rec = PSK_SAVE_NONE;
            m->rec_name[0] = '\0';
            m->rec_fail[0] = '\0';
            m->rec_bytes = 0;
        }
        if (e->u.saved.phase == PPC_SAVE_FAIL) {
            m->save = PSK_SAVE_FAILED;
            snprintf(m->save_fail, sizeof(m->save_fail), "%.*s", (int)sizeof(m->save_fail) - 1, e->u.saved.name);
        } else {
            /* Only a name the helper could have made is ever shown. */
            m->save = e->u.saved.phase == PPC_SAVE_DONE ? PSK_SAVE_DONE : PSK_SAVE_RUNNING;
            snprintf(m->save_name, sizeof(m->save_name), "%s", ppc_save_name_ok(e->u.saved.name) ? e->u.saved.name : "");
            m->save_fail[0] = '\0';
        }
        return PSK_CHANGED_SAVE;
    case PPC_EVT_PKT_END:
        if (m->pkt_open && e->u.pkt.req == m->want_pkt) {
            m->pkt_open = false;
            m->pkt = m->pkt_next;
            m->have_pkt = true;
            return PSK_CHANGED_PACKET;
        }
        m->pkt_open = false;
        return 0;
    case PPC_EVT_PINNED:
        m->pins = e->u.pinned.pins;
        m->pin_seq = e->u.pinned.seq;
        m->pin_on = e->u.pinned.on != 0;
        if (m->have_pkt && m->pkt.head.seq == e->u.pinned.seq) {
            if (m->pin_on) {
                m->pkt.head.flags |= PPC_ROWF_PINNED;
            } else {
                m->pkt.head.flags &= (uint8_t)~PPC_ROWF_PINNED;
            }
        }
        return PSK_CHANGED_PINS;
    case PPC_EVT_VEXPR:
        /* The view's expression (protocol 13): only the answer to the vexpr
         * asked last, by the view id it named. */
        if (m->want_vexpr == 0 || e->u.vexpr.view_id != m->want_vexpr) {
            return 0;
        }
        m->vx = e->u.vexpr;
        m->have_vexpr = true;
        return PSK_CHANGED_VEXPR;
    case PPC_EVT_XCOUNT:
        if (m->want_xcount == 0 || e->u.xcount.req != m->want_xcount) {
            return 0;
        }
        m->xc = e->u.xcount;
        m->xc_fail[0] = '\0';
        m->have_xcount = true;
        return PSK_CHANGED_EXPORT;
    case PPC_EVT_EXPORT:
        if (m->want_xcount && e->u.export_.req == m->want_xcount && e->u.export_.phase == PPC_XP_FAIL) {
            /* the count was refused: its code says why */
            memset(&m->xc, 0, sizeof(m->xc));
            snprintf(m->xc_fail, sizeof(m->xc_fail), "%.*s", (int)sizeof(m->xc_fail) - 1, e->u.export_.name);
            m->have_xcount = true;
            return PSK_CHANGED_EXPORT;
        }
        if (m->want_export == 0 || e->u.export_.req != m->want_export) {
            return 0;
        }
        m->xp = e->u.export_;
        m->xp_phase = e->u.export_.phase == PPC_XP_DONE   ? PSK_XP_DONE
                      : e->u.export_.phase == PPC_XP_FAIL ? PSK_XP_FAIL
                                                          : PSK_XP_RUN;
        return PSK_CHANGED_EXPORT;
    case PPC_EVT_REC:
    case PPC_EVT_REC_INFO:
    case PPC_EVT_REC_WINDOW:
    case PPC_EVT_HIST_BEGIN:
    case PPC_EVT_HIST_COL:
    case PPC_EVT_HIST_END:
    case PPC_EVT_HIST_EVT:
    case PPC_EVT_HIST_EVTS_END:
    case PPC_EVT_HIST_FLOW:
    case PPC_EVT_HIST_FLOWS_END:
        return rec_apply(m, e);
    case PPC_EVT_BYE:
    case PPC_EVT_NONE:
    case PPC_EVT_BAD:
    default:
        return 0;
    }
}

const char *psk_signal_word(unsigned index)
{
    static const char *const words[PPC_SIGNAL_COUNT] = { "RETRANS", "TCP RST",   "DNS FAIL",
                                                         "UNREACH", "NO ANSWER", "NO DNS REPLY" };

    return index < PPC_SIGNAL_COUNT ? words[index] : "?";
}

const char *psk_signal_plural(unsigned index)
{
    static const char *const words[PPC_SIGNAL_COUNT] = { "RETRANSMISSIONS", "RESETS",          "DNS FAILURES",
                                                         "UNREACHABLES",    "UNANSWERED SYNS", "UNANSWERED DNS QUERIES" };

    return index < PPC_SIGNAL_COUNT ? words[index] : "?";
}

const char *psk_save_fail_text(const char *code)
{
    if (strcmp(code, "nospace") == 0) {
        return "NOT ENOUGH FREE STORAGE";
    }
    if (strcmp(code, "nodir") == 0) {
        return "THE CAPTURES FOLDER CANNOT BE USED";
    }
    if (strcmp(code, "empty") == 0) {
        return "NO PACKET BYTES ARE LEFT IN THE BUFFER";
    }
    return "THE FILE COULD NOT BE WRITTEN";
}

const char *psk_exit_text(enum psk_exit e, int value, char *buf, size_t buflen)
{
    switch (e) {
    case PSK_EXIT_CRASHED:
        /* SIGKILL is never the helper's own fault: something killed it.
         * SIGSYS is its system call filter ending it (ADR-016 rule 17,
         * amendment 3): a call outside the allow list, told apart so that
         * a missing entry is found, not taken for a crash. */
        snprintf(buf, buflen, "%s (SIG %d)",
                 value == 128 + 9 ? "KILLED" : value == 128 + SIGSYS ? "FILTERED" : "CRASHED",
                 value > 128 ? value - 128 : value);
        break;
    case PSK_EXIT_HUNG:
        snprintf(buf, buflen, "NOT RESPONDING");
        break;
    case PSK_EXIT_PROTOCOL:
        snprintf(buf, buflen, "PROTOCOL ERROR");
        break;
    case PSK_EXIT_START:
        snprintf(buf, buflen, "HELPER MISSING");
        break;
    case PSK_EXIT_UNEXPECTED:
        snprintf(buf, buflen, "EXITED (%d)", value);
        break;
    case PSK_EXIT_VERSION:
        /* Lockstep (ppc_proto.h): what each side speaks, and the remedy. */
        snprintf(buf, buflen, "HELPER PROTOCOL %d \xC2\xB7 THIS SHELL NEEDS %d \xC2\xB7 INSTALL THEM TOGETHER", value,
                 PPC_PROTO_VERSION);
        break;
    case PSK_EXIT_NORMAL:
        snprintf(buf, buflen, "ENDED");
        break;
    case PSK_EXIT_NONE:
    default:
        snprintf(buf, buflen, "RUNNING");
        break;
    }
    return buf;
}

/* ---- figures ------------------------------------------------------------------------ */

const char *psk_fmt_count(uint64_t n, char *buf, size_t buflen)
{
    char digits[24];
    size_t len;
    size_t i;
    size_t o = 0;

    snprintf(digits, sizeof(digits), "%llu", (unsigned long long)n);
    len = strlen(digits);
    for (i = 0; i < len && o + 2 < buflen; i++) {
        if (i > 0 && (len - i) % 3 == 0) {
            buf[o++] = ' ';
        }
        buf[o++] = digits[i];
    }
    buf[o] = '\0';
    return buf;
}

static const char *scaled(uint64_t n, const char *const *units, unsigned count, char *buf, size_t buflen)
{
    double v = (double)n;
    unsigned u = 0;

    while (v >= 1000.0 && u + 1 < count) {
        v /= 1000.0;
        u++;
    }
    if (u == 0) {
        snprintf(buf, buflen, "%llu %s", (unsigned long long)n, units[0]);
    } else {
        snprintf(buf, buflen, v < 100.0 ? "%.1f %s" : "%.0f %s", v, units[u]);
    }
    return buf;
}

const char *psk_fmt_bytes(uint64_t n, char *buf, size_t buflen)
{
    static const char *const units[] = { "B", "KB", "MB", "GB", "TB" };

    return scaled(n, units, 5, buf, buflen);
}

const char *psk_fmt_bits(uint64_t bps, char *buf, size_t buflen)
{
    static const char *const units[] = { "BIT/S", "KBIT/S", "MBIT/S", "GBIT/S" };

    return scaled(bps, units, 4, buf, buflen);
}

const char *psk_cfilter_label(enum ppc_cfilter f)
{
    static const char *const words[PPC_CFILTER_COUNT] = { "EVERYTHING", "IP AND ARP", "DNS AND DHCP",
                                                          "NOT MY SSH" };

    return (unsigned)f < PPC_CFILTER_COUNT ? words[f] : "EVERYTHING";
}

const char *psk_fmt_elapsed(uint64_t ms, char *buf, size_t buflen)
{
    uint64_t s = ms / 1000u;

    if (s >= 3600u) {
        snprintf(buf, buflen, "%llu:%02u:%02u", (unsigned long long)(s / 3600u), (unsigned)(s / 60u % 60u),
                 (unsigned)(s % 60u));
    } else {
        snprintf(buf, buflen, "%02u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
    }
    return buf;
}

/* ---- the graph and the protocol distribution ---------------------------------------- */

int32_t psk_graph_height_of(uint64_t n)
{
    double h;

    if (n == 0) {
        return 0;
    }
    h = 4.0 + 50.0 * log10((double)n);
    if (h >= PSK_GRAPH_BAND) {
        return PSK_GRAPH_BAND;
    }
    return (int32_t)(h + 0.5);
}

int psk_class_hue(unsigned cls)
{
    /* DS §59.2 (accepted 2026-11-16). Coral, index 0, is not used: it sits too
     * close to status_error. */
    static const int hue[PPC_CLASS_COUNT] = { 6, 5, 4, 1, 2, 7, 3, -1 };

    return cls < PPC_CLASS_COUNT ? hue[cls] : -1;
}

static bool legend_air;

void psk_class_legend(bool air)
{
    legend_air = air;
}

bool psk_class_legend_air(void)
{
    return legend_air;
}

const char *psk_class_word(unsigned cls)
{
    static const char *const words[PPC_CLASS_COUNT] = { "TCP", "UDP", "DNS", "DHCP",
                                                        "ARP", "ICMP", "IPV6", "OTHER" };
    /* AIR's classes (ppc_air.h, enum ppc_air_class) */
    static const char *const air_words[PPC_CLASS_COUNT] = { "BEACON", "PROBE", "MGMT", "CTRL",
                                                            "DATA", "ENCRYPTED", "LEAVE", "OTHER" };

    if (cls >= PPC_CLASS_COUNT) {
        return "OTHER";
    }
    return legend_air ? air_words[cls] : words[cls];
}

void psk_model_graph(const struct psk_model *m, struct psk_graph_window *w)
{
    int i;

    memset(w, 0, sizeof(*w));
    w->newest = (int64_t)m->bin_next - 1;
    for (i = 0; i < PSK_GRAPH_SECONDS; i++) {
        int64_t sec = w->newest - (PSK_GRAPH_SECONDS - 1) + i;
        unsigned slot;

        if (sec < 0) {
            continue;
        }
        slot = (unsigned)(sec % PSK_BINS);
        memcpy(w->cls[i], m->bins[slot], sizeof(w->cls[i]));
        w->held[i] = m->bin_held[slot];
        w->found[i] = m->bin_found[slot];
        w->lost[i] = m->bin_lost[slot];
        w->watched[i] = 1;
    }
}

static uint64_t bin_total(const uint32_t cls[PPC_CLASS_COUNT], unsigned *largest)
{
    uint64_t t = 0;
    unsigned c;

    *largest = 0;
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        t += cls[c];
        if (cls[c] > cls[*largest]) {
            *largest = c;
        }
    }
    return t;
}

const char *psk_model_readout(const struct psk_model *m, int64_t sec, char *buf, size_t buflen)
{
    int64_t newest = (int64_t)m->bin_next - 1;
    const uint32_t *cls;
    unsigned largest;
    uint64_t total;
    uint32_t held;
    char t[24];
    char n[32];

    if (sec < 0) {
        sec = newest;
    }
    if (!m->had_capture || (m->have_stats && m->c.seen == 0) || newest < 0) {
        snprintf(buf, buflen, "WAITING FOR PACKETS");
        return buf;
    }
    if (sec > newest || newest - sec >= PSK_BINS) {
        snprintf(buf, buflen, "-");
        return buf;
    }
    cls = m->bins[sec % PSK_BINS];
    held = m->bin_held[sec % PSK_BINS];
    total = bin_total(cls, &largest);
    psk_fmt_elapsed((uint64_t)sec * 1000u, t, sizeof(t));
    if (total == 0 && held > 0) {
        snprintf(buf, buflen, "%s · HELD · %s PASSED", t, psk_fmt_count(held, n, sizeof(n)));
    } else if (total == 0) {
        snprintf(buf, buflen, "%s · 0 PKT", t);
    } else {
        snprintf(buf, buflen, "%s · %s PKT · %s %u%%", t, psk_fmt_count(total, n, sizeof(n)),
                 psk_class_word(largest), (unsigned)((cls[largest] * 100u + total / 2u) / total));
    }
    return buf;
}

uint32_t psk_model_class_rate(const struct psk_model *m, unsigned cls)
{
    int64_t newest = (int64_t)m->bin_next - 1;

    if (cls >= PPC_CLASS_COUNT || newest < 0) {
        return 0;
    }
    return m->bins[newest % PSK_BINS][cls];
}

uint32_t psk_model_class_share_permille(const struct psk_model *m, unsigned cls)
{
    uint64_t total = 0;
    unsigned c;

    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        total += m->c.cls[c];
    }
    if (cls >= PPC_CLASS_COUNT || total == 0) {
        return 0;
    }
    return (uint32_t)((m->c.cls[cls] * 1000u + total / 2u) / total);
}

/* ---- the list and the inspector ------------------------------------------------- */

const char *psk_fmt_rel(uint64_t us, char *buf, size_t buflen)
{
    uint64_t s = us / 1000000u;

    snprintf(buf, buflen, "%02llu:%02llu.%06llu", (unsigned long long)(s / 60u), (unsigned long long)(s % 60u),
             (unsigned long long)(us % 1000000u));
    return buf;
}

const char *psk_fmt_gap(uint64_t us, char *buf, size_t buflen)
{
    snprintf(buf, buflen, "+%llu.%06llu", (unsigned long long)(us / 1000000u), (unsigned long long)(us % 1000000u));
    return buf;
}

const char *psk_dir_glyph(const char *dir)
{
    if (strcmp(dir, "out") == 0) {
        return "\xe2\x86\x91"; /* up: sent by this device */
    }
    if (strcmp(dir, "in") == 0) {
        return "\xe2\x86\x93";
    }
    return "\xc2\xb7";
}

int psk_filter_token(const char *token, uint8_t *classes, char *host, size_t hostlen, uint16_t *port)
{
    char *end;
    unsigned long v;

    if (!token) {
        return -1;
    }
    if (strncmp(token, "host:", 5) == 0 && token[5] && strlen(token + 5) < hostlen &&
        strlen(token + 5) < PPC_HOST_TEXT) {
        snprintf(host, hostlen, "%s", token + 5);
        return 0;
    }
    if (strncmp(token, "port:", 5) == 0) {
        v = strtoul(token + 5, &end, 10);
        if (token[5] && !*end && v > 0 && v <= 65535) {
            *port = (uint16_t)v;
            return 0;
        }
        return -1;
    }
    if (strncmp(token, "class:", 6) == 0) {
        v = strtoul(token + 6, &end, 10);
        if (token[6] && !*end && v < PPC_CLASS_COUNT) {
            *classes = (uint8_t)(1u << v);
            return 0;
        }
        return -1;
    }
    return -1;
}

/* ---- the DNS and TCP diagnosis (M11.1) ------------------------------------------------ */

#define DOT " \xc2\xb7 "

const char *psk_fmt_ms(uint64_t us, char *buf, size_t buflen)
{
    unsigned long long u = (unsigned long long)us;

    if (u < 10000ull) {
        snprintf(buf, buflen, "%llu.%llu MS", u / 1000u, u % 1000u / 100u);
    } else if (u < 1000000ull) {
        snprintf(buf, buflen, "%llu MS", (u + 500u) / 1000u);
    } else {
        snprintf(buf, buflen, "%llu.%llu S", u / 1000000u, u % 1000000u / 100000u);
    }
    return buf;
}

/* Lower case for the explanations, which are sentences: "23 ms". */
static const char *ms_lower(uint64_t us, char *buf, size_t buflen)
{
    char *p;

    psk_fmt_ms(us, buf, buflen);
    for (p = buf; *p; p++) {
        if (*p >= 'A' && *p <= 'Z') {
            *p = (char)(*p - 'A' + 'a');
        }
    }
    return buf;
}

static uint32_t dns_failed(const struct ppc_diag *d)
{
    return d->dns_nxdomain + d->dns_servfail + d->dns_refused + d->dns_other;
}

static uint32_t tcp_retrans(const struct ppc_diag *d)
{
    return d->tcp_retrans + d->tcp_retrans_acked + d->tcp_retrans_unseen;
}

/* Retransmissions worth a look: at least three, and at least one in a
 * hundred segments (a few are normal on any network). */
static int retrans_high(const struct ppc_diag *d)
{
    uint32_t n = tcp_retrans(d);

    return n >= 3 && d->tcp_segments > 0 && (uint64_t)n * 100u >= d->tcp_segments;
}

/* Queries nothing can be said of any more: let go while frames passed
 * unseen, or, with no answer seen at all, still waiting at the stop. */
static uint32_t dns_unjudged(const struct psk_model *m)
{
    const struct ppc_diag *d = &m->d;
    int waiting = d->dns_answered + d->dns_late == 0 && m->state != PPC_STATE_CAPTURING;

    return d->dns_unjudged + (waiting ? d->dns_waiting : 0u);
}

/* The same of SYNs, when no connection was seen to open: neither answered,
 * refused nor called unanswered, and frames passed unseen or it stopped. */
static uint32_t tcp_unjudged(const struct psk_model *m)
{
    const struct ppc_diag *d = &m->d;
    uint64_t known = (uint64_t)d->tcp_refused + d->tcp_aborted + m->c.sig[4];

    if (d->tcp_connected || d->tcp_attempts <= known || (m->state == PPC_STATE_CAPTURING && !d->blinded)) {
        return 0;
    }
    return (uint32_t)(d->tcp_attempts - known);
}

static unsigned dns_sev(const struct psk_model *m)
{
    const struct ppc_diag *d = &m->d;

    if (d->dns_servfail || d->dns_refused || d->dns_other || (d->dns_noreply && !m->mirror) || d->dns_rtt_max_us >= 1000000u) {
        return PSK_SEV_WARN;
    }
    if (d->dns_nxdomain || d->dns_orphan || d->dns_late || d->dns_retries || d->dns_noreply || dns_unjudged(m)) {
        return PSK_SEV_NOTE;
    }
    return d->dns_answered ? PSK_SEV_OK : PSK_SEV_NONE; /* asked and not answered yet is not health */
}

static unsigned tcp_sev(const struct psk_model *m)
{
    const struct ppc_diag *d = &m->d;

    if (m->c.sig[4] || d->tcp_aborted || retrans_high(d)) {
        return PSK_SEV_WARN;
    }
    if (d->tcp_refused || d->tcp_rst_unseen || tcp_retrans(d) || d->tcp_syn_again || d->tcp_oneway || tcp_unjudged(m)) {
        return PSK_SEV_NOTE;
    }
    return d->tcp_attempts && !d->tcp_connected ? PSK_SEV_NONE : PSK_SEV_OK;
}

/* One more part of a summary line, after a middle dot when it is not the
 * first. Returns the new length, held inside the buffer. */
static size_t append(char *buf, size_t buflen, size_t o, const char *fmt, const char *arg)
{
    int k;

    if (o >= buflen) {
        return o;
    }
    if (o > 0) {
        k = snprintf(buf + o, buflen - o, DOT);
        o = k > 0 ? o + (size_t)k : o;
        if (o >= buflen) {
            return buflen - 1;
        }
    }
    k = snprintf(buf + o, buflen - o, fmt, arg);
    o = k > 0 ? o + (size_t)k : o;
    return o < buflen ? o : buflen - 1;
}

const char *psk_sev_word(unsigned sev)
{
    return sev == PSK_SEV_WARN   ? "! CHECK"
           : sev == PSK_SEV_NOTE ? "NOTE"
           : sev == PSK_SEV_NONE ? "NOT SEEN"
                                 : "NO FINDINGS";
}

unsigned psk_diag_summary(const struct psk_model *m, unsigned kind, char *buf, size_t buflen)
{
    const struct ppc_diag *d = &m->d;
    char n[24];
    char t[24];
    size_t o;

    if (kind >= PSK_DIAG_KINDS) {
        return psk_net_summary(m, kind, buf, buflen);
    }
    if (kind == PSK_DIAG_DNS) {
        uint32_t timed = d->dns_answered + d->dns_late;

        if (d->dns_queries == 0 && d->dns_orphan == 0 && dns_failed(d) == 0) {
            snprintf(buf, buflen, "NO QUERY SEEN YET");
            return PSK_SEV_NONE; /* absence is not health (M10) */
        }
        /* What needs a look first, so a narrow line still shows it. */
        o = 0;
        buf[0] = '\0';
        if (d->dns_noreply) {
            o = append(buf, buflen, o, m->mirror ? "%s REPLY NOT SEEN" : "%s NO REPLY", psk_fmt_count(d->dns_noreply, n, sizeof(n)));
        }
        if (dns_failed(d)) {
            o = append(buf, buflen, o, "%s FAILED", psk_fmt_count(dns_failed(d), n, sizeof(n)));
        }
        if (dns_unjudged(m)) {
            o = append(buf, buflen, o, "%s NOT JUDGED", psk_fmt_count(dns_unjudged(m), n, sizeof(n)));
        }
        if (dns_sev(m) == PSK_SEV_NONE) {
            snprintf(buf, buflen, "NO ANSWER SEEN YET");
            return PSK_SEV_NONE;
        }
        o = append(buf, buflen, o, "%s ANSWERED", psk_fmt_count(timed, n, sizeof(n)));
        if (timed) {
            append(buf, buflen, o, "AVG %s", psk_fmt_ms(d->dns_rtt_sum_us / timed, t, sizeof(t)));
        }
        return dns_sev(m);
    }
    if (d->tcp_attempts == 0 && d->tcp_connected == 0 && d->tcp_midstream == 0 && m->c.sig[1] == 0) {
        snprintf(buf, buflen, "NO CONNECTION SEEN YET");
        return PSK_SEV_NONE;
    }
    o = 0;
    buf[0] = '\0';
    if (m->c.sig[4]) {
        o = append(buf, buflen, o, m->mirror ? "%s ANSWER NOT SEEN" : "%s NO ANSWER", psk_fmt_count(m->c.sig[4], n, sizeof(n)));
    }
    if (d->tcp_aborted) {
        o = append(buf, buflen, o, "%s ABORTED", psk_fmt_count(d->tcp_aborted, n, sizeof(n)));
    }
    if (d->tcp_refused) {
        o = append(buf, buflen, o, "%s REFUSED", psk_fmt_count(d->tcp_refused, n, sizeof(n)));
    }
    if (retrans_high(d)) { /* a few are normal: the sheet counts them */
        o = append(buf, buflen, o, "%s RETRANS", psk_fmt_count(tcp_retrans(d), n, sizeof(n)));
    }
    if (tcp_unjudged(m)) {
        o = append(buf, buflen, o, "%s NOT JUDGED", psk_fmt_count(tcp_unjudged(m), n, sizeof(n)));
    }
    if (tcp_sev(m) == PSK_SEV_NONE) {
        snprintf(buf, buflen, "NO CONNECTION OPENED YET");
        return PSK_SEV_NONE;
    }
    o = append(buf, buflen, o, "%s CONNECTED", psk_fmt_count(d->tcp_connected, n, sizeof(n)));
    if (d->tcp_timed) {
        append(buf, buflen, o, "AVG %s", psk_fmt_ms(d->tcp_hs_sum_us / d->tcp_timed, t, sizeof(t)));
    }
    return tcp_sev(m);
}

static struct psk_diag_line *add_line(struct psk_diag_line *out, unsigned *n, unsigned max, unsigned sev)
{
    struct psk_diag_line *l;

    if (*n >= max) {
        return NULL;
    }
    l = &out[(*n)++];
    memset(l, 0, sizeof(*l));
    l->sev = (uint8_t)sev;
    return l;
}

static void list_of(struct psk_diag_line *l, unsigned signals, unsigned diag)
{
    l->go = PSK_GO_LIST;
    l->signals = (uint8_t)signals;
    l->diag = (uint8_t)diag;
}

static unsigned dns_lines(const struct psk_model *m, struct psk_diag_line *out, unsigned max)
{
    const struct ppc_diag *d = &m->d;
    uint32_t timed = d->dns_answered + d->dns_late;
    struct psk_diag_line *l;
    unsigned n = 0;
    char a[24];
    char b[24];
    char c[24];

    l = add_line(out, &n, max, d->dns_rtt_max_us >= 1000000u ? PSK_SEV_WARN : PSK_SEV_OK);
    if (l && d->dns_queries == 0) {
        l->sev = PSK_SEV_NONE;
        snprintf(l->text, sizeof(l->text), "NO DNS QUERY SEEN");
        snprintf(l->why, sizeof(l->why),
                 "No query to a DNS server (port 53) has passed this interface. mDNS and LLMNR are counted in the DNS share "
                 "but not judged. DNS over TLS or HTTPS is encrypted and can't be told from other traffic.");
    } else if (l) {
        snprintf(l->text, sizeof(l->text), "%s OF %s QUERIES ANSWERED", psk_fmt_count(timed, a, sizeof(a)),
                 psk_fmt_count(d->dns_queries, b, sizeof(b)));
        if (timed) {
            snprintf(l->why, sizeof(l->why),
                     "Answers took %s on average and %s at most, timed from the latest copy of each query.",
                     ms_lower(d->dns_rtt_sum_us / timed, a, sizeof(a)), ms_lower(d->dns_rtt_max_us, c, sizeof(c)));
            if (d->dns_rtt_max_seq) {
                l->go = PSK_GO_OPEN;
                l->seq = d->dns_rtt_max_seq;
            }
        } else {
            l->sev = PSK_SEV_NONE;
            snprintf(l->why, sizeof(l->why), "No answer has been matched to its query yet.");
        }
    }
    if (d->dns_nxdomain && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s NAME NOT FOUND (NXDOMAIN)", psk_fmt_count(d->dns_nxdomain, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why),
                 "The server answered that the name does not exist. A confirmed answer, not a network fault: a "
                 "mistyped name, or a resolver trying its search domains.");
        list_of(l, PPC_SIG_DNS_FAIL, 0);
    }
    if (d->dns_servfail && (l = add_line(out, &n, max, PSK_SEV_WARN)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s SERVER FAILURE (SERVFAIL)", psk_fmt_count(d->dns_servfail, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why),
                 "The server could not answer: its own upstream servers or its DNSSEC check failed. Not caused by "
                 "this device.");
        list_of(l, PPC_SIG_DNS_FAIL, 0);
    }
    if (d->dns_refused + d->dns_other && (l = add_line(out, &n, max, PSK_SEV_WARN)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s REFUSED OR NOT HANDLED",
                 psk_fmt_count(d->dns_refused + d->dns_other, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why),
                 "The server refused this client or could not handle the query: it may not serve this network.");
        list_of(l, PPC_SIG_DNS_FAIL, 0);
    }
    if (d->dns_noreply && (l = add_line(out, &n, max, m->mirror ? PSK_SEV_NOTE : PSK_SEV_WARN)) != NULL) {
        snprintf(l->text, sizeof(l->text), m->mirror ? "%s ANSWER NOT SEEN ON THE MIRROR" : "%s NOT ANSWERED WITHIN 5 S",
                 psk_fmt_count(d->dns_noreply, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why),
                 "No answer seen. The query or its answer may have been lost, the answer may have come in on another "
                 "interface, or the server is down. Not proof of a DNS failure.%s%s%s",
                 d->dns_late ? " " : "", d->dns_late ? psk_fmt_count(d->dns_late, b, sizeof(b)) : "",
                 d->dns_late ? " answered later." : "");
        list_of(l, PPC_SIG_DNS_NOREPLY, 0);
    }
    if (d->dns_retries && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s %s ASKED AGAIN", psk_fmt_count(d->dns_retries, a, sizeof(a)),
                 d->dns_retries == 1 ? "QUERY" : "QUERIES");
        snprintf(l->why, sizeof(l->why),
                 "The resolver sent a query again before it had an answer: the first copy or its answer was slow or "
                 "lost.");
        list_of(l, 0, PPC_DIAG_DNS_RETRY);
    }
    if (d->dns_orphan && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s %s", psk_fmt_count(d->dns_orphan, a, sizeof(a)),
                 d->dns_orphan == 1 ? "ANSWER WITHOUT ITS QUERY" : "ANSWERS WITHOUT THEIR QUERY");
        snprintf(l->why, sizeof(l->why),
                 "Their query is not in this capture: sent before START, while held, or on another interface. Not "
                 "timed or judged.");
        list_of(l, 0, PPC_DIAG_DNS_ORPHAN);
    }
    if ((d->dns_tcp || d->dns_tcp_lost) && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        size_t o;

        snprintf(l->text, sizeof(l->text), "%s %s OVER TCP", psk_fmt_count(d->dns_tcp, a, sizeof(a)),
                 d->dns_tcp == 1 ? "MESSAGE" : "MESSAGES");
        snprintf(l->why, sizeof(l->why), "Used for long answers and zone transfers, and by resolvers that prefer it. "
                                         "Counted and timed with the others.");
        o = strlen(l->why);
        if (d->dns_tcp_lost) {
            snprintf(l->why + o, sizeof(l->why) - o,
                     " %s %s not followed whole: begun before the capture, with a part not seen, or not DNS.",
                     psk_fmt_count(d->dns_tcp_lost, b, sizeof(b)), d->dns_tcp_lost == 1 ? "connection was" : "connections were");
        }
    }
    if (d->dns_waiting && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        bool live = m->state == PPC_STATE_CAPTURING;

        snprintf(l->text, sizeof(l->text), "%s %s", psk_fmt_count(d->dns_waiting, a, sizeof(a)),
                 live ? "WAITING FOR AN ANSWER" : "NOT ANSWERED WHEN IT STOPPED");
        snprintf(l->why, sizeof(l->why), "%s",
                 live ? "Asked less than 5 s ago." : "Still waiting when the capture stopped or was held: not judged.");
    }
    return n;
}

static unsigned tcp_lines(const struct psk_model *m, struct psk_diag_line *out, unsigned max)
{
    const struct ppc_diag *d = &m->d;
    struct psk_diag_line *l;
    unsigned n = 0;
    char a[24];
    char b[24];
    char c[24];

    l = add_line(out, &n, max, PSK_SEV_OK);
    if (l && d->tcp_attempts == 0 && d->tcp_connected == 0) {
        l->sev = PSK_SEV_NONE;
        snprintf(l->text, sizeof(l->text), "NO CONNECTION ATTEMPT SEEN");
        snprintf(l->why, sizeof(l->why),
                 "No SYN has passed this interface. Connections already open are followed from their first segment.");
    } else if (l) {
        snprintf(l->text, sizeof(l->text), "%s OF %s CONNECTIONS OPENED", psk_fmt_count(d->tcp_connected, a, sizeof(a)),
                 psk_fmt_count(d->tcp_attempts, b, sizeof(b)));
        l->sev = d->tcp_connected ? PSK_SEV_OK : PSK_SEV_NONE;
        if (d->tcp_timed) {
            snprintf(l->why, sizeof(l->why),
                     "Handshakes took %s on average and %s at most, from the first SYN to the segment that completed "
                     "it.",
                     ms_lower(d->tcp_hs_sum_us / d->tcp_timed, a, sizeof(a)), ms_lower(d->tcp_hs_max_us, c, sizeof(c)));
            if (d->tcp_hs_max_seq) {
                l->go = PSK_GO_OPEN;
                l->seq = d->tcp_hs_max_seq;
            }
        } else {
            snprintf(l->why, sizeof(l->why), "No handshake has been seen whole yet, so none is timed.");
        }
    }
    if (m->mirror && d->tcp_ack_unseen && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        /* MIRROR (ADR-016 amendment 12, rule 89) */
        snprintf(l->text, sizeof(l->text), "ACKNOWLEDGED BUT NOT SEEN: %s", psk_fmt_count(d->tcp_ack_unseen, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why),
                 "One end confirmed data that never came by here: the mirror did not copy it, or this port did not "
                 "take it in. The least there was, not a loss rate.");
    }
    if (m->mirror && d->copies && (l = add_line(out, &n, max, PSK_SEV_OK)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s COPIES NOT JUDGED", psk_fmt_count(d->copies, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why),
                 "The mirror gave these packets twice. They are listed with [COPY] and left out of the findings and "
                 "the flows.");
    }
    if (m->c.sig[4] && (l = add_line(out, &n, max, m->mirror ? PSK_SEV_NOTE : PSK_SEV_WARN)) != NULL) {
        snprintf(l->text, sizeof(l->text), m->mirror ? "%s SYN: ANSWER NOT SEEN ON THE MIRROR" : "%s SYN NOT ANSWERED WITHIN 3 S",
                 psk_fmt_count(m->c.sig[4], a, sizeof(a)));
        snprintf(l->why, sizeof(l->why), "%s",
                 m->mirror ? "No answer came by within 3 seconds. The mirror may not copy that direction, or there was none."
                           : "Nothing came back: the host may be down, a firewall may drop the SYN, or the answer took "
                             "another path.");
        list_of(l, PPC_SIG_SYN_UNANSWERED, 0);
    }
    if (d->tcp_refused && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s REFUSED", psk_fmt_count(d->tcp_refused, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why),
                 "A reset answered the SYN: the host is reachable, but nothing listens on that port or a firewall "
                 "rejects it. Not a network fault.");
        list_of(l, 0, PPC_DIAG_TCP_REFUSED);
    }
    if (d->tcp_aborted && (l = add_line(out, &n, max, PSK_SEV_WARN)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s %s", psk_fmt_count(d->tcp_aborted, a, sizeof(a)),
                 d->tcp_aborted == 1 ? "RESET OF AN OPEN CONNECTION" : "RESETS OF OPEN CONNECTIONS");
        snprintf(l->why, sizeof(l->why),
                 "One end aborted a connection that was open or opening. Applications do this too; many of them point "
                 "to a failing service or a middlebox.");
        list_of(l, 0, PPC_DIAG_TCP_ABORTED);
    }
    if (d->tcp_rst_closed && (l = add_line(out, &n, max, PSK_SEV_OK)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s %s AFTER CLOSE", psk_fmt_count(d->tcp_rst_closed, a, sizeof(a)),
                 d->tcp_rst_closed == 1 ? "RESET" : "RESETS");
        snprintf(l->why, sizeof(l->why), "Sent while a connection was closing or already reset: usually normal.");
        list_of(l, 0, PPC_DIAG_TCP_RST_CLOSED);
    }
    if (d->tcp_rst_unseen && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s %s", psk_fmt_count(d->tcp_rst_unseen, a, sizeof(a)),
                 d->tcp_rst_unseen == 1 ? "RESET OF A CONNECTION NOT SEEN" : "RESETS OF CONNECTIONS NOT SEEN");
        snprintf(l->why, sizeof(l->why), "Their connection began before the capture, or was not tracked.");
        list_of(l, 0, PPC_DIAG_TCP_RST_UNSEEN);
    }
    if (tcp_retrans(d) && (l = add_line(out, &n, max, retrans_high(d) ? PSK_SEV_WARN : PSK_SEV_NOTE)) != NULL) {
        uint32_t r = tcp_retrans(d);
        uint64_t pm = d->tcp_segments ? (uint64_t)r * 1000u / d->tcp_segments : 0;

        /* A share means little over a few segments: then the count. */
        if (d->tcp_segments >= 100u) {
            snprintf(l->text, sizeof(l->text), "%s %s" DOT "%llu.%llu%% OF SEGMENTS", psk_fmt_count(r, a, sizeof(a)),
                     r == 1 ? "RETRANSMISSION" : "RETRANSMISSIONS", (unsigned long long)(pm / 10u),
                     (unsigned long long)(pm % 10u));
        } else {
            snprintf(l->text, sizeof(l->text), "%s %s IN %s SEGMENTS", psk_fmt_count(r, a, sizeof(a)),
                     r == 1 ? "RETRANSMISSION" : "RETRANSMISSIONS", psk_fmt_count(d->tcp_segments, b, sizeof(b)));
        }
        {
            char kinds[128];
            size_t k = 0;

            /* Only the kinds there are: what passed here before, what
             * never came by, what was already acknowledged. */
            kinds[0] = '\0';
            if (d->tcp_retrans) {
                k += (size_t)snprintf(kinds + k, sizeof(kinds) - k, "%u had passed here before",
                                      (unsigned)d->tcp_retrans);
            }
            if (d->tcp_retrans_unseen && k < sizeof(kinds)) {
                k += (size_t)snprintf(kinds + k, sizeof(kinds) - k, "%s%u never reached this interface", k ? ", " : "",
                                      (unsigned)d->tcp_retrans_unseen);
            }
            if (d->tcp_retrans_acked && k < sizeof(kinds)) {
                snprintf(kinds + k, sizeof(kinds) - k, "%s%u were already acknowledged (spurious)", k ? ", " : "",
                         (unsigned)d->tcp_retrans_acked);
            }
            if (kinds[0] >= 'a' && kinds[0] <= 'z') {
                kinds[0] = (char)(kinds[0] - 'a' + 'A');
            }
            snprintf(l->why, sizeof(l->why), "%s. A few are normal; more than one in a hundred slows connections.",
                     kinds);
        }
        list_of(l, PPC_SIG_RETRANS, 0);
    }
    if (d->tcp_syn_again && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s %s SENT AGAIN", psk_fmt_count(d->tcp_syn_again, a, sizeof(a)),
                 d->tcp_syn_again == 1 ? "HANDSHAKE STEP" : "HANDSHAKE STEPS");
        snprintf(l->why, sizeof(l->why), "A SYN or SYN-ACK was repeated: the first copy or its answer was slow or lost.");
        list_of(l, 0, PPC_DIAG_TCP_SYN_AGAIN);
    }
    if (d->tcp_ooo && (l = add_line(out, &n, max, PSK_SEV_OK)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s OUT OF ORDER", psk_fmt_count(d->tcp_ooo, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why),
                 "Arrived after later data, within a round trip: reordering, not loss. Not counted as "
                 "retransmissions.");
        list_of(l, 0, PPC_DIAG_TCP_OUT_OF_ORDER);
    }
    if ((d->tcp_midstream || d->tcp_oneway) && (l = add_line(out, &n, max, PSK_SEV_NOTE)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s WITHOUT HANDSHAKE" DOT "%s ONE WAY",
                 psk_fmt_count(d->tcp_midstream, a, sizeof(a)), psk_fmt_count(d->tcp_oneway, b, sizeof(b)));
        snprintf(l->why, sizeof(l->why),
                 "Their start was not seen, so they are not timed. One way: only one direction reached this "
                 "interface, as with asymmetric routing, or the other passed unseen.");
        list_of(l, 0, PPC_DIAG_TCP_MIDSTREAM);
    }
    return n;
}

unsigned psk_diag_lines(const struct psk_model *m, unsigned kind, struct psk_diag_line *out, unsigned max)
{
    if (kind >= PSK_DIAG_KINDS) {
        return psk_net_lines(m, kind, out, max);
    }
    return kind == PSK_DIAG_DNS ? dns_lines(m, out, max) : tcp_lines(m, out, max);
}

const char *psk_diag_confidence(const struct psk_model *m, unsigned kind, char *buf, size_t buflen)
{
    const struct ppc_diag *d = &m->d;
    uint64_t drops = m->c.kdrop + m->c.ifdrop;
    char n[24];
    char t[24];
    char iface[PPC_IFACE_MAX];
    size_t o;
    size_t i;

    if (kind >= PSK_DIAG_KINDS) {
        return psk_net_confidence(m, kind, buf, buflen);
    }
    snprintf(iface, sizeof(iface), "%s", m->iface[0] ? m->iface : "THE INTERFACE");
    for (i = 0; iface[i]; i++) {
        if (iface[i] >= 'a' && iface[i] <= 'z') {
            iface[i] = (char)(iface[i] - 'a' + 'A');
        }
    }
    o = (size_t)snprintf(buf, buflen, "What %s saw in %s, judged as it passed: heuristics, not proof.", iface,
                         psk_fmt_elapsed(m->c.elapsed_ms, t, sizeof(t)));
    if (drops && o < buflen) {
        o += (size_t)snprintf(buf + o, buflen - o, " The kernel dropped %s %s: a missing answer may be one of them.",
                              psk_fmt_count(drops, n, sizeof(n)), drops == 1 ? "packet" : "packets");
    }
    if (d->blinded && o < buflen) {
        o += (size_t)snprintf(buf + o, buflen - o,
                              " Packets passed unjudged %u time%s (HOLD, or too fast to store): what was waiting then "
                              "was let go.",
                              (unsigned)d->blinded, d->blinded == 1 ? "" : "s");
    }
    if (kind == PSK_DIAG_DNS && d->dns_unjudged && o < buflen) {
        o += (size_t)snprintf(buf + o, buflen - o, " %s %s let go unjudged.", psk_fmt_count(d->dns_unjudged, n, sizeof(n)),
                              d->dns_unjudged == 1 ? "query was" : "queries were");
    }
    if (kind == PSK_DIAG_TCP && d->tcp_replaced && o < buflen) {
        o += (size_t)snprintf(buf + o, buflen - o, " The connection table was full: %s %s forgotten.",
                              psk_fmt_count(d->tcp_replaced, n, sizeof(n)),
                              d->tcp_replaced == 1 ? "connection was" : "connections were");
    }
    if (kind == PSK_DIAG_TCP && o < buflen) {
        snprintf(buf + o, buflen - o, " %s %s followed now.", psk_fmt_count(d->tcp_flows, n, sizeof(n)),
                 d->tcp_flows == 1 ? "connection" : "connections");
    }
    return buf;
}

const char *psk_diag_plural(unsigned diag)
{
    static const char *const words[PPC_DIAG_COUNT] = {
        "ANY PACKET",
        "DNS QUERIES",
        "DNS QUERIES ASKED AGAIN",
        "DNS ANSWERS",
        "LATE DNS ANSWERS",
        "ANSWERS WITHOUT THEIR QUERY",
        "CONNECTION ATTEMPTS",
        "HANDSHAKE STEPS SENT AGAIN",
        "SYN-ACKS",
        "COMPLETED HANDSHAKES",
        "CONNECTIONS WITHOUT HANDSHAKE",
        "REFUSED CONNECTIONS",
        "RESETS OF OPEN CONNECTIONS",
        "RESETS AFTER CLOSE",
        "RESETS OF UNSEEN CONNECTIONS",
        "RETRANSMISSIONS SEEN BEFORE",
        "SPURIOUS RETRANSMISSIONS",
        "RETRANSMISSIONS OF UNSEEN DATA",
        "OUT-OF-ORDER SEGMENTS",
    };

    return diag < PPC_DIAG_COUNT ? words[diag] : "?";
}
