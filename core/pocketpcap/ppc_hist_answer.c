/*
 * pocketpcap history's answers (ppc_hist_answer.h).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_hist_answer.h"

#include <string.h>

struct out {
    ppc_hist_emit emit;
    void *ctx;
    int lines;
    int failed;
    char line[PPC_LINE_MAX];
};

/* The line a formatter left in o->line. One it refused is a fault of this
 * library's own: the answer ends there rather than short of a line. */
static int say(struct out *o, int len)
{
    if (o->failed || len <= 0 || (size_t)len >= sizeof(o->line) || o->emit(o->ctx, o->line, len) != 0) {
        o->failed = 1;
        return -1;
    }
    o->lines++;
    return 0;
}

static void answer_cols(struct out *o, const struct ppc_hist *h, const struct ppc_cmd *c)
{
    struct ppc_evt_hist_col col[PPC_HIST_COLS];
    struct ppc_evt_hist_head head = { .req = c->req, .from_ms = c->h_from, .to_ms = c->h_to, .bucket_ms = PPC_RJ_BUCKET_MS };
    struct ppc_hist_info in;
    uint32_t i;

    head.cols = ppc_hist_cols(h, &head.from_ms, &head.to_ms, c->h_n, col);
    ppc_hist_info(h, &in);
    head.dur_ms = in.dur_ms;
    say(o, ppc_evt_format_hist_begin(o->line, sizeof(o->line), &head));
    for (i = 0; i < head.cols && !o->failed; i++) {
        col[i].req = c->req;
        say(o, ppc_evt_format_hist_col(o->line, sizeof(o->line), &col[i]));
    }
    say(o, ppc_evt_format_hist_end(o->line, sizeof(o->line), c->req));
}

static void answer_events(struct out *o, const struct ppc_hist *h, const struct ppc_cmd *c)
{
    struct ppc_evt_hist_evt ev[PPC_HIST_EVT_PAGE];
    uint32_t total = 0;
    uint32_t n = ppc_hist_events(h, c->h_from, c->h_to, c->h_skip, ev, PPC_HIST_EVT_PAGE, &total);
    uint32_t i;

    for (i = 0; i < n && !o->failed; i++) {
        ev[i].req = c->req;
        say(o, ppc_evt_format_hist_evt(o->line, sizeof(o->line), &ev[i]));
    }
    say(o, ppc_evt_format_hist_evts_end(o->line, sizeof(o->line), c->req, total));
}

static void answer_flows(struct out *o, const struct ppc_hist *h, const struct ppc_cmd *c)
{
    struct ppc_evt_hist_flow f[PPC_HIST_FLOW_MAX];
    uint32_t minutes = 0;
    uint32_t n = ppc_hist_flows(h, c->h_from, c->h_to, f, PPC_HIST_FLOW_MAX, &minutes);
    uint32_t i;

    for (i = 0; i < n && !o->failed; i++) {
        f[i].req = c->req;
        say(o, ppc_evt_format_hist_flow(o->line, sizeof(o->line), &f[i]));
    }
    say(o, ppc_evt_format_hist_flows_end(o->line, sizeof(o->line), c->req, minutes));
}

int ppc_hist_answer(const struct ppc_hist *h, const struct ppc_cmd *c, ppc_hist_emit emit, void *ctx)
{
    struct out o = { .emit = emit, .ctx = ctx };
    struct ppc_hist_info in;

    ppc_hist_info(h, &in);
    if (!in.have_session) {
        return -1;
    }
    switch (c->kind) {
    case PPC_CMD_HIST:
        answer_cols(&o, h, c);
        break;
    case PPC_CMD_HEVENTS:
        answer_events(&o, h, c);
        break;
    case PPC_CMD_HFLOWS:
        answer_flows(&o, h, c);
        break;
    default:
        return -1;
    }
    return o.failed ? -1 : o.lines;
}

int ppc_hist_rec_info(const struct ppc_hist *h, struct ppc_evt_rec_info *out)
{
    struct ppc_hist_info in;

    memset(out, 0, sizeof(*out));
    ppc_hist_info(h, &in);
    if (!in.have_session) {
        return -1;
    }
    out->start_wall_s = in.s.start_wall_ns / 1000000000ull;
    out->dur_ms = in.dur_ms;
    memcpy(out->iface, in.s.iface, sizeof(out->iface));
    out->cfilter = in.s.cfilter;
    out->live = in.s.live;
    out->wireless = in.s.wireless;
    out->recovered = in.have_recovered;
    out->losses_known = in.losses_known;
    out->seen = in.seen;
    out->lost = in.lost;
    out->shed = in.shed;
    out->held = in.held;
    out->marks = in.marks;
    out->events = in.events;
    out->events_lost = in.events_lost;
    out->salvaged_packets = in.rec.salvaged_packets;
    out->cut_bytes = in.rec.cut_bytes > UINT32_MAX - in.rec.journal_cut ? UINT32_MAX : in.rec.cut_bytes + in.rec.journal_cut;
    out->missing = in.rec.missing;
    return 0;
}
