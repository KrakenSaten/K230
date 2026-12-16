/*
 * RECORDER in the app (protocol 14; docs/apps/packetshark/RECORDER.md §6;
 * ADR-016 amendment 10, proposed; DS §59.17): what setup's choices, the
 * timeline's parts and the poll do. What they show is ui/psk_recview.c's and
 * ui/psk_timeline.c's, every word psk_rec.c's.
 *
 * A recording is started by START on setup alone, when the person turned
 * Record to the card on for it (psk_app.c): nothing here starts one. The
 * timeline is of one of three things (enum psk_tl_src):
 *   - this session's recording, while it runs and once it has ended: asked
 *     of the helper that makes it;
 *   - a stored one, from CAPTURES: a new helper is told `hopen`, and answers
 *     its timeline; no packet is in memory;
 *   - a stretch of one: another new helper is told `hwindow`, reads that
 *     stretch's packets into its buffer as a reopened capture's (R5), and
 *     answers the same timeline. What the timeline showed is kept, so Back
 *     returns to the moment the stretch was opened from.
 *
 * Asked for: the columns when the timeline opens, when the stretch on the
 * screen changes, and at most every PSK_TL_REFRESH_MS while the recording
 * runs and the timeline shows; the events and the flows of the chosen
 * stretch once the finger has lifted. Never otherwise.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"

#include "pocketlog/pocketlog.h"

#include <stdio.h>
#include <string.h>

/* ---- setup ------------------------------------------------------------------------------------ */

bool psk_rec_air(const struct psk_app *a)
{
    return a->sel >= 0 && a->sel < a->nifs && a->ifs[a->sel].air;
}

bool psk_rec_session(const struct psk_app *a)
{
    return psk_capture_present(a) && a->model->have_rec && a->tl.src != PSK_TL_STORED && a->tl.src != PSK_TL_WINDOW;
}

void psk_rec_open(struct psk_app *a)
{
    if (a->starting || psk_rec_air(a)) {
        return;
    }
    /* the card's room as it is now: the choices are those that fit */
    a->ru.free_known = psk_saves_free(&a->ru.free_bytes);
    psk_rec_fit(&a->rec, a->ru.free_bytes, a->ru.free_known);
    psk_saves_refresh(a);
    psk_recsheet_show(a, true);
}

void psk_rec_choose(struct psk_app *a, unsigned what, unsigned i)
{
    if (a->starting) {
        return;
    }
    if (what == PSK_RC_DUR && i < PSK_REC_DURS) {
        a->rec.dur = (uint8_t)i;
    } else if (what == PSK_RC_BUDGET && (psk_rec_budgets(a->ru.free_bytes, a->ru.free_known) & (1u << i))) {
        a->rec.budget = (uint8_t)i;
    } else if (what == PSK_RC_FULL && i < PPC_REC_FULLS) {
        a->rec.roll = (uint8_t)i;
    }
    psk_recsheet_paint(a);
    psk_paint_options(a);
}

/* On or off, for the next START alone (rule 58). A recording is HEADERS
 * (rule 59): turning it on sets stored bytes back, as its sheet says. */
void psk_rec_turn(struct psk_app *a, bool on)
{
    if (!a->starting) {
        if (on && psk_rec_budgets(a->ru.free_bytes, a->ru.free_known) == 0) {
            return; /* no room for one: the sheet says so */
        }
        a->rec.on = on && !psk_rec_air(a);
        if (a->rec.on) {
            a->keep = PPC_KEEP_HEADERS;
        }
    }
    psk_recsheet_show(a, false);
    psk_paint_options(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
}

/* ---- the timeline: what it is of ---------------------------------------------------------------- */

uint32_t psk_tl_dur(const struct psk_app *a)
{
    const struct psk_model *m = a->model;

    if (a->tl.src == PSK_TL_SESSION) {
        return m->rc.elapsed_ms;
    }
    return m->have_rinfo ? m->ri.dur_ms : m->have_hist ? m->hist.head.dur_ms : 0;
}

void psk_tl_reset(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;

    t->view = false;
    t->src = PSK_TL_NONE;
    t->name[0] = '\0';
    t->placed = false;
    t->at_ms = t->from_ms = t->to_ms = 0;
    t->evt_first = 0;
    t->dragging = false;
    t->ready = false;
    t->hist_due = t->hist_asked = false;
    t->detail_due = t->detail_asked = false;
    t->pending = false;
    t->opening = false;
    t->open_seq = 0;
    t->note_text[0] = '\0';
    memset(&t->v, 0, sizeof(t->v));
}

/* The view for the length as it is now, and the stretch the cursor chooses
 * in it. */
static void frame(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    uint32_t dur = psk_tl_dur(a);

    if (t->v.cols == 0 || t->v.zoom == PSK_RZ_WHOLE) {
        psk_rec_view_at(dur, PSK_RZ_WHOLE, 0, &t->v);
    }
    psk_rec_sel(&t->v, dur, t->at_ms, &t->from_ms, &t->to_ms);
}

/* The columns there are cover what the cursor chooses. */
static bool have_cols(const struct psk_app *a)
{
    const struct psk_model *m = a->model;

    return m->have_hist && m->hist.head.from_ms == a->tl.v.from_ms && m->hist.head.cols == a->tl.v.cols &&
           m->hist.head.to_ms >= a->tl.to_ms;
}

static void show(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;

    t->hist_due = true;
    frame(a);
    psk_tlp_show(a, true);
}

void psk_tl_open(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;

    if (!a->model->have_rec || a->model->rc.name[0] == '\0') {
        return;
    }
    if (t->src == PSK_TL_WINDOW || t->src == PSK_TL_STORED) {
        show(a); /* the one that is open, as it was left */
        return;
    }
    if (t->src != PSK_TL_SESSION) {
        psk_tl_reset(a);
        psk_model_clear_hist(a->model);
        t->src = PSK_TL_SESSION;
        snprintf(t->name, sizeof(t->name), "%s", a->model->rc.name);
    }
    t->ready = true;
    show(a);
}

/* OPEN TIMELINE on a stored recording: a new helper opens it by its name.
 * Another recording or a reopened capture on the screen is closed first (its
 * files stay); a capture in memory is not let go from here. */
void psk_tl_open_file(struct psk_app *a, const struct psk_file *f)
{
    struct psk_tlui *t = &a->tl;
    char name[PPC_REC_NAME];

    if (!f || !ppc_rec_name_ok(f->name) || a->starting) {
        return;
    }
    snprintf(name, sizeof(name), "%.*s", (int)sizeof(name) - 1, f->name);
    if (psk_rec_session(a) && strcmp(a->model->rc.name, name) == 0) {
        psk_ssheet_hide(a); /* this session's own: its helper answers */
        psk_tl_open(a);
        return;
    }
    if ((t->src == PSK_TL_STORED || t->src == PSK_TL_WINDOW) && strcmp(t->name, name) == 0) {
        psk_ssheet_hide(a); /* it is the one that is open */
        show(a);
        return;
    }
    if (psk_capture_present(a) && !psk_reopened(a)) {
        return; /* a capture in memory: DISCARD or NEW CAPTURE first */
    }
    if (psk_reopened(a)) {
        psk_session_discard(a->session);
        psk_back_to_setup(a);
    }
    psk_ssheet_hide(a);
    psk_tl_reset(a);
    psk_model_clear_hist(a->model);
    a->notice[0] = '\0';
    if (!psk_new_helper(a)) {
        a->cap_view = false;
        psk_paint_tabs(a);
        psk_live_paint(a, PSK_CHANGED_STATE);
        return;
    }
    t->src = PSK_TL_STORED;
    snprintf(t->name, sizeof(t->name), "%s", name);
    t->pending = true;
    LOG_INFO("packetshark: opening a recording");
    show(a);
}

void psk_tl_close(struct psk_app *a)
{
    if (psk_session_active(a->session)) {
        psk_session_discard(a->session);
        a->discarding = psk_session_active(a->session);
    }
    psk_back_to_setup(a);
}

/* Back from the timeline, and its BACK: this session's leads to LIVE, a
 * stored one to CAPTURES, where it came from or lies now; it is closed. */
void psk_tl_leave(struct psk_app *a)
{
    if (a->tl.src == PSK_TL_STORED || a->tl.src == PSK_TL_WINDOW) {
        psk_tl_close(a);
        psk_cap_show(a, true);
        return;
    }
    psk_tlp_show(a, false);
}

/* ---- its parts ----------------------------------------------------------------------------------- */

static void chosen(struct psk_app *a)
{
    a->tl.evt_first = 0;
    a->tl.detail_due = true;
    a->tl.note_text[0] = '\0';
    a->model->have_hevts = false; /* another stretch's: said to be read, not shown for this one */
    a->model->have_hflows = false;
}

void psk_tl_cursor(struct psk_app *a, uint32_t at_ms, bool final)
{
    struct psk_tlui *t = &a->tl;
    uint32_t from = t->from_ms;
    uint32_t to = t->to_ms;

    t->at_ms = at_ms;
    t->placed = true;
    frame(a);
    if (final && (t->from_ms != from || t->to_ms != to || t->dragging)) {
        chosen(a);
    }
    if (final) {
        psk_tlp_paint(a);
    } else {
        psk_tlp_paint_moment(a); /* the finger leads: the figures there are, at once */
    }
}

void psk_tl_step(struct psk_app *a, int dir)
{
    struct psk_tlui *t = &a->tl;
    uint32_t dur = psk_tl_dur(a);
    uint32_t at = psk_rec_step(&t->v, dur, t->at_ms, dir);
    uint32_t from = t->v.from_ms;

    if (!t->ready || dur == 0) {
        return;
    }
    psk_rec_view_to(dur, at, &t->v);
    t->hist_due |= t->v.from_ms != from;
    psk_tl_cursor(a, at, true);
}

void psk_tl_zoom(struct psk_app *a, unsigned zoom)
{
    struct psk_tlui *t = &a->tl;
    uint32_t dur = psk_tl_dur(a);
    uint32_t at = t->at_ms;

    if (!t->ready || dur == 0 || !(psk_rec_zooms(dur) & (1u << zoom))) {
        return;
    }
    if (zoom > t->v.zoom && a->model->have_hevts) {
        /* closer: to what happened in the stretch, when something did */
        at = psk_rec_anchor(&a->model->hevts, t->from_ms, t->to_ms, at);
    }
    psk_rec_view_at(dur, zoom, at, &t->v);
    t->hist_due = true;
    psk_rec_sel(&t->v, dur, at, &t->from_ms, &t->to_ms);
    t->at_ms = at;
    chosen(a);
    psk_tlp_paint(a);
}

void psk_tl_near(struct psk_app *a)
{
    uint32_t at = a->model->have_hist ? psk_rec_near(&a->model->hist, a->tl.from_ms, a->tl.to_ms) : UINT32_MAX;

    if (at != UINT32_MAX) {
        psk_tl_cursor(a, at, true);
    }
}

void psk_tl_page(struct psk_app *a, int dir)
{
    struct psk_tlui *t = &a->tl;
    uint32_t total = a->model->hevts.total;

    if (dir < 0) {
        t->evt_first = t->evt_first > PSK_TL_EVTS ? t->evt_first - PSK_TL_EVTS : 0;
    } else if (t->evt_first + PSK_TL_EVTS < total) {
        t->evt_first += PSK_TL_EVTS;
    } else {
        return;
    }
    t->detail_due = true;
}

/* A stretch of the recording into a new helper's buffer. The timeline stays
 * on the screen, saying so, until it is there. */
static void read_stretch(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;

    psk_sheet_hide(a);
    if (!psk_new_helper(a)) {
        psk_tl_close(a); /* no helper: setup says why */
        return;
    }
    t->src = PSK_TL_WINDOW;
    t->pending = true;
    t->opening = true;
    t->ready = false;
    t->hist_asked = t->detail_asked = false;
    t->note_text[0] = '\0';
    a->model->reopening = true;
    a->run_full = false;
    a->run_limit_s = 0;
    a->starting = true;
    LOG_INFO("packetshark: opening a stretch of a recording");
    psk_paint_tabs(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
    psk_tlp_paint(a);
}

/* A stretch is asked for: at once from a recording that is open; a capture
 * in memory - this session's, just recorded - is let go only when asked. */
static void ask_stretch(struct psk_app *a, uint32_t from, uint32_t to, uint32_t seq)
{
    struct psk_tlui *t = &a->tl;

    if (to <= from || t->opening || t->pending) {
        return;
    }
    t->open_from = from;
    t->open_to = to;
    t->open_seq = seq;
    if (t->src == PSK_TL_SESSION) {
        psk_sheet_show(a, PSK_SHEET_STRETCH);
        return;
    }
    read_stretch(a);
}

void psk_tl_stretch(struct psk_app *a)
{
    if (a->tl.view && a->tl.src == PSK_TL_SESSION && !psk_model_rec_alive(a->model)) {
        read_stretch(a);
    }
}

void psk_tl_packets(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    struct psk_rec_sum s;

    psk_rec_add_up(&a->model->hist, psk_rec_now(a->model), t->from_ms, t->to_ms, &s);
    if (!have_cols(a) || psk_rec_open_state(a->model, &s, t->opening) != PSK_RO_CAN) {
        return;
    }
    ask_stretch(a, t->from_ms, t->to_ms, 0);
}

void psk_tl_event(struct psk_app *a, const struct ppc_evt_hist_evt *e)
{
    struct psk_tlui *t = &a->tl;
    struct psk_rec_sum s;
    uint32_t from;
    uint32_t to;

    if (!e) {
        return;
    }
    switch (psk_rec_evt_way(a->model, e, t->src == PSK_TL_SESSION, NULL)) {
    case PSK_RW_MEMORY:
        /* the capture that records still holds it: the inspector, and Back
         * returns to the timeline (R4's way back) */
        psk_nav_from(a);
        a->origin.at_inspect = true;
        psk_ev_packet(a, e->seq);
        break;
    case PSK_RW_CARD:
        psk_rec_add_up(&a->model->hist, psk_rec_now(a->model), t->from_ms, t->to_ms, &s);
        psk_rec_evt_stretch(e, s.frames, t->to_ms - t->from_ms, &from, &to);
        ask_stretch(a, from, to, e->seq);
        break;
    default:
        break;
    }
}

/* ---- the poll -------------------------------------------------------------------------------------- */

void psk_tl_poll(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    struct psk_model *m = a->model;
    int64_t now = psk_now();
    bool runs = psk_model_recording(m);

    if (!psk_tlp_shown(a) || !t->ready || t->dragging || !m->running) {
        return;
    }
    if (runs && now - t->hist_ms >= PSK_TL_REFRESH_MS) {
        t->hist_due = true;
    }
    if (t->hist_asked && now - t->hist_ms >= PSK_TL_WAIT_MS) {
        t->hist_due = true; /* the helper had no room for the answer then */
    }
    if (t->hist_due && now - t->hist_ms >= 200 && psk_tl_dur(a) > 0) {
        frame(a);
        if (psk_session_hist(a->session, m, t->v.from_ms, t->v.to_ms, t->v.cols) == 0) {
            t->hist_due = false;
            t->hist_asked = true;
            t->hist_ms = now;
            /* the chosen stretch's lists follow a recording that runs */
            t->detail_due |= runs && t->placed;
        }
    }
    if (t->detail_asked && now - t->detail_ms >= PSK_TL_WAIT_MS) {
        t->detail_due = true;
    }
    if (t->detail_due && t->placed && t->to_ms > t->from_ms && now - t->detail_ms >= 100) {
        if (psk_session_hevents(a->session, m, t->from_ms, t->to_ms, t->evt_first) == 0 &&
            psk_session_hflows(a->session, m, psk_rec_flows_from(t->from_ms), t->to_ms) == 0) {
            t->detail_due = false;
            t->detail_asked = true;
            t->detail_ms = now;
        }
    }
}

/* A stretch that could not be opened: the timeline again, as it was, saying
 * why. A recording that could not be: closed, and why on setup's banner, as
 * a saved capture that is rejected is (R5). */
static void refused(struct psk_app *a, const char *code)
{
    struct psk_tlui *t = &a->tl;
    const char *why = psk_rec_refusal(code, true);
    char text[sizeof(a->notice)];

    snprintf(text, sizeof(text), "%s", why ? why : "NOT OPENED: THE RECORDING COULD NOT BE READ");
    LOG_WARN("packetshark: a recording was not opened (%s)", code);
    if (t->opening && psk_new_helper(a)) {
        t->src = PSK_TL_STORED;
        t->pending = true;
        t->opening = false;
        t->ready = false;
        a->starting = false;
        snprintf(t->note_text, sizeof(t->note_text), "! %s", text);
        psk_paint_tabs(a);
        psk_live_paint(a, PSK_CHANGED_STATE);
        psk_tlp_paint(a);
        return;
    }
    psk_tl_close(a);
    snprintf(a->notice, sizeof(a->notice), "%s", text);
    psk_paint_tabs(a);
    psk_live_paint(a, PSK_CHANGED_STATE);
}

bool psk_tl_early(struct psk_app *a, uint64_t changed)
{
    struct psk_tlui *t = &a->tl;
    struct psk_model *m = a->model;
    bool opens = t->src == PSK_TL_STORED || t->src == PSK_TL_WINDOW;

    if (!opens) {
        return false;
    }
    if (t->pending && m->hello) {
        int rc = t->src == PSK_TL_STORED
                     ? psk_session_hopen(a->session, t->name)
                     : psk_session_hwindow(a->session, t->name, t->open_from, t->open_to, t->open_seq);

        t->pending = false;
        if (rc != 0) {
            refused(a, "");
            return true;
        }
    }
    if ((changed & PSK_CHANGED_ERROR) && (!t->ready || t->opening)) {
        refused(a, m->err_code);
        return true;
    }
    if (changed & PSK_CHANGED_EXITED) {
        char why[PSK_EXIT_TEXT_MAX];

        if (a->discarding) {
            return false; /* it was closed: the app's own words for that are none */
        }
        LOG_WARN("packetshark: the helper of an open recording ended: %s",
                 psk_exit_text(m->exit, m->exit_value, why, sizeof(why)));
        snprintf(a->notice, sizeof(a->notice), "%s",
                 m->exit == PSK_EXIT_START     ? "THE CAPTURE HELPER IS NOT INSTALLED"
                 : m->exit == PSK_EXIT_VERSION ? why
                                               : "THE RECORDING WAS CLOSED: THE CAPTURE HELPER STOPPED");
        a->starting = false;
        a->discarding = false;
        {
            char text[sizeof(a->notice)];

            snprintf(text, sizeof(text), "%s", a->notice);
            psk_back_to_setup(a);
            snprintf(a->notice, sizeof(a->notice), "%s", text);
        }
        psk_paint_tabs(a);
        psk_live_paint(a, PSK_CHANGED_STATE);
        return true;
    }
    if ((changed & PSK_CHANGED_REC) && m->have_rec && m->have_rinfo && m->rc.phase == PPC_RECP_READ && !t->ready) {
        t->ready = true; /* its journal is read: the timeline can be asked for */
        t->hist_due = true;
        frame(a);
    }
    return false;
}

/* The stretch is in the buffer: PACKETS, every packet of it, or the event's
 * own packet in INSPECT; Back returns to the timeline (R4's way back). */
static void stretch_in(struct psk_app *a)
{
    struct psk_tlui *t = &a->tl;
    const struct ppc_evt_rec_window *w = &a->model->rw;

    t->opening = false;
    t->ready = true;
    if (w->packets == 0) {
        snprintf(t->note_text, sizeof(t->note_text), "! NO PACKET OF THIS STRETCH IS ON THE CARD");
        t->hist_due = true;
        psk_tlp_paint(a);
        return;
    }
    a->cur = PSK_TAB_LIVE;
    psk_nav_from(a);
    if (w->seq) {
        a->origin.at_inspect = true;
        psk_ev_packet(a, w->seq);
        return;
    }
    psk_set_view_diag(a, PPC_CLASSES_ALL, "", 0, false, 0, 0);
    psk_select_tab(a, PSK_TAB_PACKETS);
}

void psk_tl_late(struct psk_app *a, uint64_t changed)
{
    struct psk_tlui *t = &a->tl;
    struct psk_model *m = a->model;
    int64_t s;

    if ((changed & PSK_CHANGED_REC) && psk_rec_session(a)) {
        if (m->rc.phase != PPC_RECP_ON && a->run_rec) {
            /* it ended: once when it did, and again when its files are whole */
            t->hist_due = true;
            t->detail_due = t->placed;
            if (m->rc.phase != PPC_RECP_ENDING) {
                LOG_INFO("packetshark: the recording ended (%s)", ppc_rec_end_name(m->rc.why));
                a->run_rec = false;
                psk_saves_refresh(a);
            }
        }
        psk_recpanel_paint(a);
        if (m->rc.phase != PPC_RECP_ON && a->view == PSK_VIEW_LIVE) {
            psk_live_paint(a, PSK_CHANGED_STATE); /* the summary's figures of it: its last ones, whatever was said before */
        }
    }
    if ((changed & PSK_CHANGED_RECWIN) && t->src == PSK_TL_WINDOW && t->opening) {
        stretch_in(a);
    }
    if (changed & PSK_CHANGED_HIST) {
        t->hist_asked = false;
        if (!t->placed) {
            t->placed = true;
            t->at_ms = psk_rec_first_at(&m->hist);
            frame(a);
            t->detail_due = true;
        }
    }
    if (changed & (PSK_CHANGED_HEVTS | PSK_CHANGED_HFLOWS)) {
        t->detail_asked = false;
    }
    if (!psk_tlp_shown(a)) {
        return;
    }
    s = (int64_t)(m->rc.elapsed_ms / 1000u);
    if ((changed & (PSK_CHANGED_HISTANY | PSK_CHANGED_STATE | PSK_CHANGED_RECWIN)) ||
        ((changed & PSK_CHANGED_REC) && m->rc.phase != PPC_RECP_ON)) {
        t->paint_s = s;
        psk_tlp_paint(a);
    } else if ((changed & PSK_CHANGED_REC) && s != t->paint_s) {
        t->paint_s = s;
        psk_tlp_paint_head(a);
    } else if ((changed & PSK_CHANGED_STATS) && t->opening) {
        psk_tlp_paint_moment(a); /* how much of the stretch is read */
    }
}
