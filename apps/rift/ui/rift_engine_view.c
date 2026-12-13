/*
 * SYSTEM's MESH PROTOCOL and UMSHNO RADIO. See rift_engine_view.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_engine_view.h"

#include "pocketui.h"
#include "pos_styles.h"
#include "rift_form.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct rift_engine_view {
    struct rift_app *app;

    /* MESH PROTOCOL */
    lv_obj_t *active;
    lv_obj_t *service;
    lv_obj_t *btn_meshcore;
    lv_obj_t *btn_umshno;
    lv_obj_t *note;
    lv_obj_t *confirm;
    lv_obj_t *confirm_title;
    lv_obj_t *confirm_text;
    char pending[16]; /* the engine a confirmation is up for; "" none */
    lv_obj_t *status;
    int status_warn;
    char drawn_engine[16];

    /* UMSHNO RADIO */
    lv_obj_t *radio_panel;
    lv_obj_t *radio_now;
    lv_obj_t *radio_list;
    lv_obj_t *radio_change;
    int radio_open; /* the list of profiles is shown */
    lv_obj_t *radio_btn[RIFT_UMSH_PROFILES_MAX];
    int radio_index[RIFT_UMSH_PROFILES_MAX];
    int radio_count;
    unsigned radio_sig; /* the profile set the list was built for */
    int radio_drawn;    /* the profile drawn as chosen; -2 not yet */
    lv_obj_t *radio_note;
    lv_obj_t *radio_confirm;
    lv_obj_t *radio_confirm_title;
    int radio_pending; /* the profile a confirmation is up for; -1 none */
    lv_obj_t *radio_status;
};

static struct rift_engine_view *of(const struct rift_app *app)
{
    return app ? app->engine_view : NULL;
}

/* ---- MESH PROTOCOL ---------------------------------------------------------- */

static void on_choose(lv_event_t *e)
{
    struct rift_app *a = lv_event_get_user_data(e);
    struct rift_engine_view *v = of(a);
    lv_obj_t *btn = lv_event_get_target_obj(e);
    const char *engine;

    if (!v) {
        return;
    }
    engine = btn == v->btn_umshno ? RIFT_ENGINE_UMSHNO : RIFT_ENGINE_MESHCORE;
    if (strcmp(engine, a->engine.engine) == 0 || rift_engine_busy(&a->engine)) {
        return;
    }
    /* Always asked first: a switch takes this node off one mesh. */
    snprintf(v->pending, sizeof(v->pending), "%s", engine);
    a->refresh_pending = 1;
}

static void on_stay(lv_event_t *e)
{
    struct rift_engine_view *v = of(lv_event_get_user_data(e));

    if (v) {
        v->pending[0] = '\0';
        v->app->refresh_pending = 1;
    }
}

/* The one place a switch is asked for. */
static void on_switch(lv_event_t *e)
{
    struct rift_app *a = lv_event_get_user_data(e);
    struct rift_engine_view *v = of(a);

    if (v && v->pending[0]) {
        rift_engine_switch(&a->engine, v->pending);
        v->pending[0] = '\0';
        a->refresh_pending = 1;
    }
}

static void build_protocol(struct rift_engine_view *v, lv_obj_t *parent)
{
    struct rift_app *app = v->app;
    lv_obj_t *panel = rift_panel(parent, "MESH PROTOCOL");
    lv_obj_t *row;
    lv_obj_t *bar;

    v->active = pocketui_kv_row(panel, "Active", RIFT_UNKNOWN);
    v->service = pocketui_kv_row(panel, "Service", RIFT_UNKNOWN);
    row = rift_form_row(panel, RIFT_TOUCH_H);
    v->btn_meshcore = rift_action(row, "MESHCORE", 0, 1, on_choose, app);
    v->btn_umshno = rift_action(row, "UMSHNO", 0, 1, on_choose, app);
    v->note = rift_form_text(panel, POS_STYLE_CAPTION);
    /* The confirmation (DS §17.5): what it costs, STAY first and accented. */
    v->confirm = rift_form_column(panel);
    v->confirm_title = rift_form_text(v->confirm, POS_STYLE_TITLE);
    v->confirm_text = rift_form_text(v->confirm, POS_STYLE_TEXT_SECONDARY);
    bar = rift_form_row(v->confirm, RIFT_TOUCH_H);
    rift_action(bar, "STAY", 1, 1, on_stay, app);
    rift_action(bar, "SWITCH", 0, 1, on_switch, app);
    lv_obj_add_flag(v->confirm, LV_OBJ_FLAG_HIDDEN);
    v->status = rift_form_text(panel, POS_STYLE_CAPTION);
}

static void set_warn(struct rift_engine_view *v, int warn)
{
    if (warn == v->status_warn) {
        return;
    }
    if (warn) {
        pos_style_add(v->status, POS_STYLE_STATUS_WARN_TEXT, 0);
    } else {
        lv_obj_remove_style(v->status, pos_style(POS_STYLE_STATUS_WARN_TEXT), 0);
    }
    v->status_warn = warn;
}

static void refresh_protocol(struct rift_engine_view *v)
{
    const struct rift_app *a = v->app;
    const struct rift_engine *e = &a->engine;
    const struct rift_model *m = &a->model;
    int busy = rift_engine_busy(e);
    int umsh = strcmp(e->engine, RIFT_ENGINE_UMSHNO) == 0;
    char text[480];
    int warn = 0;

    lv_label_set_text(v->active, rift_engine_label(e->engine));
    snprintf(text, sizeof(text), "%s" RIFT_SEP "%s", rift_model_service(m),
             m->stale || m->state == RIFT_SVC_ABSENT ? "not answering" : "answering");
    lv_label_set_text(v->service, text);
    if (strcmp(v->drawn_engine, e->engine) != 0) {
        rift_form_chosen(v->btn_meshcore, !umsh);
        rift_form_chosen(v->btn_umshno, umsh);
        snprintf(v->drawn_engine, sizeof(v->drawn_engine), "%s", e->engine);
    }
    /* The engine in force is drawn chosen; pressing it does nothing. The
     * other is pressable when sysd answers, nothing is switching, and it is
     * there to be switched to. */
    rift_action_set_enabled(v->btn_meshcore, !umsh,
                            e->have_status && !busy && e->available_meshcore && !v->pending[0]);
    rift_action_set_enabled(v->btn_umshno, umsh,
                            e->have_status && !busy && e->available_umshno && !v->pending[0]);
    if (strcmp(v->drawn_engine, e->engine) != 0 || busy) {
        rift_form_chosen(v->btn_meshcore, !umsh);
        rift_form_chosen(v->btn_umshno, umsh);
    }
    if (!e->have_status) {
        rift_label_set(v->note, "sysd has not said which engine is chosen; RIFT reads MeshCore until it does.");
    } else if (!umsh && !e->available_umshno) {
        rift_label_set(v->note, "UMSHNO is not installed on this unit.");
    } else if (umsh && !e->available_meshcore) {
        rift_label_set(v->note, e->meshcore_enabled ? "MeshCore is not installed on this unit."
                                                    : "MeshCore is not enabled on this unit: set the LoRa "
                                                      "radio up in Controls first.");
    } else {
        rift_label_set(v->note, "Each engine keeps its own identity, contacts, channels and messages. "
                                "Switching restarts only the mesh service, not Doors, and sends nothing.");
    }
    rift_form_show(v->confirm, v->pending[0] != '\0');
    if (v->pending[0]) {
        const char *to = rift_engine_label(v->pending);
        const char *from = rift_engine_label(e->engine);

        snprintf(text, sizeof(text), "Switch to %s?", to);
        rift_label_set(v->confirm_title, text);
        snprintf(text, sizeof(text),
                 "RIFT stops %s and starts %s, then reconnects. %s keeps its own nodes, channels and "
                 "messages for when you switch back. While on %s, this node cannot hear or be heard "
                 "by %s nodes.",
                 from, to, from, to, from);
        rift_label_set(v->confirm_text, text);
    }
    text[0] = '\0';
    switch (e->job) {
    case RIFT_ENGINE_JOB_ASKED:
        snprintf(text, sizeof(text), "Asking sysd to switch to %s" RIFT_ELLIPSIS, rift_engine_label(e->job_to));
        break;
    case RIFT_ENGINE_JOB_RUNNING:
        snprintf(text, sizeof(text), "Switching to %s: stopping %s, starting %s" RIFT_ELLIPSIS,
                 rift_engine_label(e->job_to),
                 rift_engine_label(strcmp(e->job_to, RIFT_ENGINE_UMSHNO) == 0 ? RIFT_ENGINE_MESHCORE
                                                                              : RIFT_ENGINE_UMSHNO),
                 rift_engine_label(e->job_to));
        break;
    case RIFT_ENGINE_JOB_DONE:
        snprintf(text, sizeof(text), "%s is the mesh engine now.", rift_engine_label(e->job_to));
        break;
    case RIFT_ENGINE_JOB_FAILED:
        snprintf(text, sizeof(text), "Not switched: %s.", e->error[0] ? e->error : "sysd did not say why");
        warn = 1;
        break;
    case RIFT_ENGINE_JOB_IDLE:
    default:
        break;
    }
    rift_label_set(v->status, text);
    rift_form_show(v->status, text[0] != '\0');
    set_warn(v, warn);
}

/* ---- UMSHNO RADIO ------------------------------------------------------------- */

static void on_profile(lv_event_t *e)
{
    struct rift_app *a = lv_event_get_user_data(e);
    struct rift_engine_view *v = of(a);
    lv_obj_t *btn = lv_event_get_target_obj(e);
    int i;

    for (i = 0; v && i < v->radio_count; i++) {
        if (v->radio_btn[i] == btn && v->radio_index[i] != a->model.umsh_radio.current) {
            v->radio_pending = v->radio_index[i];
            a->refresh_pending = 1;
        }
    }
}

static void on_profile_change(lv_event_t *e)
{
    struct rift_engine_view *v = of(lv_event_get_user_data(e));

    if (v) {
        v->radio_open = !v->radio_open;
        v->radio_pending = -1;
        v->app->refresh_pending = 1;
    }
}

static void on_profile_cancel(lv_event_t *e)
{
    struct rift_engine_view *v = of(lv_event_get_user_data(e));

    if (v) {
        v->radio_pending = -1;
        v->app->refresh_pending = 1;
    }
}

/* The one place a radio profile is asked for. */
static void on_profile_confirm(lv_event_t *e)
{
    struct rift_app *a = lv_event_get_user_data(e);
    struct rift_engine_view *v = of(a);
    const struct rift_umsh_radio *r = &a->model.umsh_radio;

    if (v && v->radio_pending >= 0 && v->radio_pending < r->count) {
        rift_ipc_set_radio_profile(&a->ipc, r->profiles[v->radio_pending].id, r->profiles[v->radio_pending].name);
        v->radio_pending = -1;
        v->radio_open = 0;
        a->refresh_pending = 1;
    }
}

static void build_radio(struct rift_engine_view *v, lv_obj_t *parent)
{
    struct rift_app *app = v->app;
    lv_obj_t *bar;

    v->radio_panel = rift_panel(parent, "UMSHNO RADIO");
    v->radio_now = rift_form_text(v->radio_panel, POS_STYLE_ROW_TITLE);
    bar = rift_form_row(v->radio_panel, RIFT_TOUCH_H);
    v->radio_change = rift_action(bar, "CHANGE PROFILE", 0, 1, on_profile_change, app);
    v->radio_list = rift_form_column(v->radio_panel);
    v->radio_note = rift_form_text(v->radio_panel, POS_STYLE_CAPTION);
    v->radio_confirm = rift_form_column(v->radio_panel);
    v->radio_confirm_title = rift_form_text(v->radio_confirm, POS_STYLE_TITLE);
    lv_label_set_text(rift_form_text(v->radio_confirm, POS_STYLE_TEXT_SECONDARY),
                      "This node then hears, and is heard by, only UMSH nodes on the same profile. "
                      "Nothing is transmitted to change it.");
    bar = rift_form_row(v->radio_confirm, RIFT_TOUCH_H);
    rift_action(bar, "CANCEL", 1, 1, on_profile_cancel, app);
    rift_action(bar, "USE IT", 0, 1, on_profile_confirm, app);
    lv_obj_add_flag(v->radio_confirm, LV_OBJ_FLAG_HIDDEN);
    v->radio_status = rift_form_text(v->radio_panel, POS_STYLE_CAPTION);
    v->radio_pending = -1;
    v->radio_drawn = -2;
}

static unsigned profile_sig(const struct rift_umsh_radio *r)
{
    unsigned sig = (unsigned)r->count * 2654435761u;
    int i;

    for (i = 0; i < r->count; i++) {
        sig = sig * 31u + (r->profiles[i].allowed ? 7u : 3u) + (unsigned)(unsigned char)r->profiles[i].id[0];
    }
    return sig ? sig : 1u;
}

static void rebuild_list(struct rift_engine_view *v)
{
    const struct rift_umsh_radio *r = &v->app->model.umsh_radio;
    int i;

    lv_obj_clean(v->radio_list);
    v->radio_count = 0;
    for (i = 0; i < r->count && v->radio_count < RIFT_UMSH_PROFILES_MAX; i++) {
        lv_obj_t *row;
        lv_obj_t *btn;

        if (!r->profiles[i].allowed) {
            continue;
        }
        row = rift_form_row(v->radio_list, RIFT_TOUCH_H);
        btn = rift_action(row, r->profiles[i].name, 0, 1, on_profile, v->app);
        v->radio_btn[v->radio_count] = btn;
        v->radio_index[v->radio_count] = i;
        v->radio_count++;
    }
    v->radio_sig = profile_sig(r);
    v->radio_drawn = -2;
}

static void refresh_radio(struct rift_engine_view *v)
{
    struct rift_app *a = v->app;
    const struct rift_model *m = &a->model;
    const struct rift_umsh_radio *r = &m->umsh_radio;
    const struct rift_action_state *op = &m->manage_op;
    int show = rift_model_is_umsh(m);
    int can = show && r->have && rift_form_service_ready(a) && !op->active && v->radio_pending < 0;
    char text[240];
    int allowed = 0;
    int i;

    rift_form_show(v->radio_panel, show);
    if (!show) {
        v->radio_pending = -1;
        return;
    }
    if (!r->have) {
        rift_label_set(v->radio_now, "Radio profile " RIFT_UNKNOWN);
    } else {
        const char *name = r->current >= 0 ? r->profiles[r->current].name : "Custom settings";

        snprintf(text, sizeof(text), "%s" RIFT_SEP "%u.%03u MHz" RIFT_SEP "%u.%u kHz" RIFT_SEP "SF%d" RIFT_SEP
                                     "CR 4/%d" RIFT_SEP "%d dBm%s",
                 name, r->freq_khz / 1000, r->freq_khz % 1000, r->bw_hz / 1000, (r->bw_hz % 1000) / 100, r->sf,
                 r->cr, r->tx_power_dbm, r->enabled ? "" : RIFT_SEP "RADIO OFF IN UMSHNO");
        rift_label_set(v->radio_now, text);
    }
    if (r->have && profile_sig(r) != v->radio_sig) {
        rebuild_list(v);
    }
    rift_label_set(lv_obj_get_child(v->radio_change, 0), v->radio_open ? "CLOSE" : "CHANGE PROFILE");
    rift_action_set_enabled(v->radio_change, 0, r->have && rift_form_service_ready(a));
    rift_form_show(v->radio_list, v->radio_open);
    for (i = 0; i < v->radio_count; i++) {
        int chosen = v->radio_index[i] == r->current;

        rift_action_set_enabled(v->radio_btn[i], chosen, can && !chosen);
    }
    if (r->current != v->radio_drawn) {
        for (i = 0; i < v->radio_count; i++) {
            rift_form_chosen(v->radio_btn[i], v->radio_index[i] == r->current);
        }
        v->radio_drawn = r->current;
    }
    for (i = 0; i < r->count; i++) {
        allowed += r->profiles[i].allowed;
    }
    snprintf(text, sizeof(text),
             "UMSHNO's vetted profiles that radiod's region allows: %d of %d. Two UMSH nodes hear "
             "each other only on the same profile.",
             allowed, r->count);
    rift_label_set(v->radio_note, text);
    rift_form_show(v->radio_confirm, v->radio_pending >= 0);
    if (v->radio_pending >= 0 && v->radio_pending < r->count) {
        snprintf(text, sizeof(text), "Use %s?", r->profiles[v->radio_pending].name);
        rift_label_set(v->radio_confirm_title, text);
    }
    text[0] = '\0';
    if (op->kind == RIFT_ACTION_RADIO_PROFILE) {
        rift_fmt_action(op, rift_app_now(a), text, sizeof(text));
    }
    rift_label_set(v->radio_status, text);
    rift_form_show(v->radio_status, text[0] != '\0');
}

/* ---- the entry points --------------------------------------------------------- */

void rift_engine_view_build(struct rift_app *app, lv_obj_t *parent)
{
    struct rift_engine_view *v = calloc(1, sizeof(*v));

    if (!v) {
        return;
    }
    app->engine_view = v;
    v->app = app;
    build_protocol(v, parent);
    build_radio(v, parent);
}

void rift_engine_view_refresh(struct rift_app *app)
{
    struct rift_engine_view *v = of(app);

    if (!v) {
        return;
    }
    refresh_protocol(v);
    refresh_radio(v);
}

void rift_engine_view_cancel(struct rift_app *app)
{
    struct rift_engine_view *v = of(app);

    if (v) {
        v->pending[0] = '\0';
        v->radio_pending = -1;
        v->radio_open = 0;
    }
}

void rift_engine_view_destroy(struct rift_app *app)
{
    if (!of(app)) {
        return;
    }
    free(app->engine_view);
    app->engine_view = NULL;
}
