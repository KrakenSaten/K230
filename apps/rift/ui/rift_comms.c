/*
 * COMMS. See rift_comms.h.
 *
 * This file owns the conversation list and the three panes; the open
 * conversation is rift_thread.c, the way NODES keeps its detail in
 * rift_detail.c.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_comms.h"

#include "app.h"
#include "pos_styles.h"
#include "rift_conv_list.h"
#include "rift_route_bar.h"
#include "rift_thread.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Column widths, chosen the way NODES chose its: the widest value each one
 * holds, in Mono 14, with room to spare in Outdoor. Everything but the name
 * and the preview is fixed, so a row cannot reflow as its values change.
 * At a larger text size (DS §46) they grow to their widest word
 * (rift_conv_cols_widen). */
#define COL_GAP 8
#define COL_ROUTE 72
#define COL_HEARD 44
#define PULSE_PULL (5 - COL_GAP) /* the pulse 5 px after its age, as in NODES */
#define HEAD_TITLE "CONVERSATIONS"
/* The landscape split (DS §37.2): a narrow list - glyph, name, pill, age -
 * and the thread with everything else. The details pane is shown only
 * while a reader has asked for it, and takes its width from the thread
 * then. The handoff's 372 / 560 / 300 gave the thread 45 % of the width
 * all the time; this gives it 79 %, and 55 % with the details open. */
#define LIST_W_WIDE 260
#define CTX_W_WIDE 300
/* The open row's slab is 2 px taller top and bottom than a row, with 2 px
 * of air each side for the focus outline: 8 px on the list's height. */
#define SELECTED_EXTRA 8
/* Portrait stacks them. The list is as tall as its rows, and no taller than
 * this many while a conversation is open - enough to switch between the
 * last few without scrolling, and the rest of the height is the thread's.
 * With nothing open the list may take everything but THREAD_MIN_H: there is
 * no thread to read, only a composer saying what it is waiting for. It used
 * to be a fixed 268 px slice, which with two conversations was 150 px of
 * nothing between the list and the thread. */
#define PORTRAIT_OPEN_ROWS 5
#define THREAD_MIN_H 168

struct rift_comms {
    struct rift_app *app;
    lv_obj_t *root;

    lv_obj_t *pane_list;
    lv_obj_t *head;
    lv_obj_t *head_title; /* CONVERSATIONS, fitted to what the columns leave */
    lv_obj_t *head_heard;
    lv_obj_t *head_route; /* the ROUTE column header, portrait only */
    /* CONTACTS, the way to the address book: the header's first word in
     * portrait, a button under the list in landscape, whose 260 px header
     * has no room left beside the title and HEARD. */
    lv_obj_t *head_contacts;
    lv_obj_t *contacts_btn;
    lv_obj_t *list;       /* the rows' scrolling object (rift_conv_list.h) */
    struct rift_conv_list *rows;
    lv_obj_t *note;

    lv_obj_t *pane_thread;
    struct rift_thread *thread;

    lv_obj_t *pane_ctx;
    lv_obj_t *ctx_chain;
    lv_obj_t *ctx_stats;
    lv_obj_t *ctx_tally;
    lv_obj_t *ctx_history;
    /* Landscape: how the next message goes, and SET ROUTE / AUTO, in the
     * route pane (ui/rift_route_bar.h); portrait has it under the thread. */
    struct rift_route_bar *ctx_route;

    /* which conversation the list last revealed */
    char shape_open[RIFT_KEY_HEX];
    int shape_valid;

    /* the order of the last refresh, so a key press can step through it */
    char order_key[RIFT_MAX_CONVERSATIONS][RIFT_KEY_HEX];
    int order_count;
};

/* Show the list's note only when there is something in it. */
static void note_shown(lv_obj_t *note, int shown)
{
    if (shown) {
        lv_obj_remove_flag(note, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(note, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---- small shared bits ---------------------------------------------------- */

static lv_obj_t *dense_row(lv_obj_t *parent, int32_t height)
{
    lv_obj_t *r = lv_obj_create(parent);

    lv_obj_remove_style_all(r);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, height);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, COL_GAP, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    /* A layout box takes no taps, so it cannot swallow the one meant for the
     * row under it (RIFT-DEV-1 wants the whole row width as the hit area). */
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
    return r;
}

/* Copy a public key into a field of the same fixed size.
 *
 * A plain "%s" here draws -Wformat-truncation: the source is a char array
 * inside a bigger object - one conversation in an array of them - and the
 * compiler has to assume a string in it might not be terminated before the
 * end of that object, which is thousands of bytes. The precision says what
 * the field actually is, which is both true and what the compiler needs. */
static void copy_key(char *dst, size_t dst_len, const char *src)
{
    if (dst && dst_len > 0) {
        snprintf(dst, dst_len, "%.*s", (int)(dst_len - 1), src ? src : "");
    }
}

static lv_obj_t *wrap_label(lv_obj_t *parent, enum pos_style_role role)
{
    lv_obj_t *l = lv_label_create(parent);

    lv_obj_remove_style_all(l);
    pos_style_add(l, role, 0);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_label_set_text(l, "");
    return l;
}

const char *rift_comms_open_peer(const struct rift_app *app)
{
    if (!app || !app->have_conv || !app->conv[0]) {
        return NULL;
    }
    return app->conv;
}

int rift_comms_rows_built(const struct rift_app *app)
{
    return (app && app->comms) ? rift_conv_list_rows_built(app->comms->rows) : 0;
}

void rift_comms_target_label(const struct rift_app *app, char *out, size_t out_len)
{
    const char *peer;
    const char *name;

    if (!out || out_len == 0) {
        return;
    }
    out[0] = '\0';
    peer = rift_comms_open_peer(app);
    if (!peer) {
        return;
    }
    name = rift_model_conv_name(&app->model, peer);
    if (name && name[0]) {
        rift_utf8_ellipsis(out, out_len, name);
        return;
    }
    if (rift_key_is_channel(peer) >= 0) {
        /* A channel with no name: the slot is what it is addressed by. */
        snprintf(out, out_len, "CHANNEL %d", rift_key_is_channel(peer));
        return;
    }
    /* No name anywhere: the node hash is what MeshCore routes on, and is the
     * only other thing that identifies this peer to a reader. */
    snprintf(out, out_len, "%.2s", peer);
}

/* The keyboard's Done. Its Enter has gone to whatever holds the focus - the
 * composer, which sends, or the key sink after a section change, which does
 * nothing - so putting the sheet away is this callback's alone. */
static void on_keyboard_done(void *user)
{
    (void)user;
    if (pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_hide();
    }
}

void rift_comms_keyboard(struct rift_app *app)
{
    /* Portrait only: there is no physical keyboard, so the Doors touch
     * keyboard comes up on focus (handoff §10). In landscape the base is
     * attached and no software keyboard is ever shown. And only for a
     * finger: Done's Enter reaches the field as READY and then as a CLICKED,
     * and the sheet Done put away must not come straight back (rift_find.c). */
    if (!app || app->wide || lv_indev_get_type(lv_indev_active()) != LV_INDEV_TYPE_POINTER) {
        return;
    }
    if (!pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_show(POCKETOS_KB_DONE, on_keyboard_done, app);
        /* The capital for a new message comes up with the keyboard, not on
         * the next pass of RIFT's timer: until then the sheet showed lower
         * case, and a first key tapped in that window - a longer one while
         * a busy mesh keeps the timer late - went in lower case. */
        rift_focus_autocap(app);
    }
}

void rift_comms_submit(struct rift_app *app, const char *text)
{
    const char *peer;
    const char *refusal;

    if (!app) {
        return;
    }
    peer = rift_comms_open_peer(app);
    refusal = rift_thread_refusal(app);
    if (refusal) {
        rift_model_send_refused(&app->model, refusal);
        rift_app_refresh(app);
        return;
    }
    if (!text || !text[0]) {
        /* Nothing typed is not a failure worth a caption; it is nothing to
         * do. */
        return;
    }
    rift_model_send_clear(&app->model);
    if (rift_route_staged(&app->model.route, peer)) {
        /* The route chosen for this conversation, and never AUTO in its
         * place: refused, it is refused (rift_ipc_send_explicit). */
        if (rift_ipc_send_explicit(&app->ipc, peer, text) == 0) {
            snprintf(app->route_sent, sizeof(app->route_sent), "%s", text);
            app->route_sent_pending = 1;
        }
        rift_app_refresh(app);
        return;
    }
    if (rift_ipc_send_message(&app->ipc, peer, text) == 0) {
        /* The field is emptied only once the request has been written. A
         * composer that cleared itself and then failed would have thrown
         * away what the reader typed. */
        if (app->comms) {
            rift_thread_composer_clear(app->comms->thread);
        }
        if (app->composer) {
            lv_textarea_set_text(app->composer, "");
        }
    }
    rift_app_refresh(app);
}

/* A send on a chosen route has ended: the composer is emptied only when the
 * service accepted the message, and only of the words that were sent. A
 * refusal - at the route's check or by the service at SEND - leaves them. */
static void settle_route_send(struct rift_app *app)
{
    const struct rift_outbox *o = &app->model.outbox;

    if (!app->route_sent_pending || o->active) {
        return;
    }
    app->route_sent_pending = 0;
    if (o->failed || o->message_id <= 0) {
        return;
    }
    if (app->comms && rift_thread_field(app->comms->thread) &&
        strcmp(lv_textarea_get_text(rift_thread_field(app->comms->thread)), app->route_sent) == 0) {
        rift_thread_composer_clear(app->comms->thread);
    }
    if (app->composer && strcmp(lv_textarea_get_text(app->composer), app->route_sent) == 0) {
        lv_textarea_set_text(app->composer, "");
    }
}

void rift_comms_resend(struct rift_app *app, int64_t message_id)
{
    if (!app) {
        return;
    }
    /* RESEND sends what was sent: the message's own text, never the
     * composer's, so what the reader is typing stays where it is. */
    rift_model_send_clear(&app->model);
    (void)rift_ipc_resend_message(&app->ipc, message_id);
    rift_app_refresh(app);
}

int rift_comms_select_message(struct rift_app *app)
{
    return (app && app->comms) ? rift_thread_select_newest(app->comms->thread) : 0;
}

struct rift_msgact *rift_comms_actions(const struct rift_app *app)
{
    return (app && app->comms) ? rift_thread_actions(app->comms->thread) : NULL;
}

/* ---- the conversation list -------------------------------------------------- */

/* CONTACTS, from the list's header: the stored contacts as an address book
 * (ui/rift_contacts_view.h). It sends nothing and changes nothing. */
static void on_contacts(lv_event_t *e)
{
    rift_app_show_section(lv_event_get_user_data(e), RIFT_SEC_CONTACTS);
}

/* ---- the landscape route pane ------------------------------------------------ */

static void build_ctx(struct rift_comms *v)
{
    lv_obj_t *panel;

    v->pane_ctx = lv_obj_create(v->root);
    lv_obj_remove_style_all(v->pane_ctx);
    /* A DS panel: the hairline in `line` is what divides the panes, and the
     * panel role is where that hairline is defined. */
    pos_style_add(v->pane_ctx, POS_STYLE_PANEL, 0);
    lv_obj_set_style_pad_all(v->pane_ctx, RIFT_PANE_PAD, 0);
    lv_obj_set_width(v->pane_ctx, CTX_W_WIDE);
    lv_obj_set_height(v->pane_ctx, LV_PCT(100));
    lv_obj_set_flex_flow(v->pane_ctx, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(v->pane_ctx, 8, 0);
    lv_obj_set_scroll_dir(v->pane_ctx, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(v->pane_ctx, LV_SCROLLBAR_MODE_AUTO);

    panel = rift_panel(v->pane_ctx, "ROUTE");
    v->ctx_chain = wrap_label(panel, POS_STYLE_CAPTION);
    v->ctx_route = rift_route_bar_create(v->app, panel, 1);
    v->ctx_stats = wrap_label(v->pane_ctx, POS_STYLE_CAPTION);
    v->ctx_tally = wrap_label(v->pane_ctx, POS_STYLE_CAPTION);
    v->ctx_history = wrap_label(v->pane_ctx, POS_STYLE_TEXT_MUTED);
    lv_obj_add_flag(v->pane_ctx, LV_OBJ_FLAG_HIDDEN);
}

/* The one thing about a thread's history that looking at it does not tell
 * you. Said once, in the route pane where there is room, rather than under
 * every thread in two lines (mesh.messages, "persistent": false). */
static const char *history_note(const struct rift_model *m)
{
    if (m->messages_valid && !m->messages_persistent) {
        return "This history is the radio service's, and does not survive a restart of it.";
    }
    return "";
}

static void refresh_ctx(struct rift_comms *v, const struct rift_conv *conv, int64_t now)
{
    struct rift_app *a = v->app;
    const struct rift_model *m = &a->model;
    const char *peer = rift_comms_open_peer(a);
    const struct rift_node *n = peer ? rift_model_find(m, peer) : NULL;
    char chain[RIFT_CHAIN_MAX];
    char label[RIFT_LABEL_MAX];
    char rssi[RIFT_SIGNAL_MAX];
    char snr[RIFT_SIGNAL_MAX];
    char heard[RIFT_AGE_MAX];
    struct rift_path p;

    if (!v->pane_ctx) {
        return;
    }
    rift_route_bar_refresh(v->ctx_route, peer); /* hidden for a channel, or none */
    if (!peer) {
        lv_label_set_text(v->ctx_chain, "No conversation is open.");
        lv_label_set_text(v->ctx_stats, "");
        lv_label_set_text(v->ctx_tally, "");
        lv_label_set_text(v->ctx_history, history_note(m));
        return;
    }
    if (rift_key_is_channel(peer) >= 0) {
        const struct rift_channel *ch = rift_model_key_channel(m, peer);

        /* A channel has no route and no signal of its own. What it has is a
         * key, the one-byte hash that key derives, and the fact that every
         * message on it is flooded to whoever holds the same bytes. Drawing
         * a hop chain here would be drawing a path that does not exist. */
        lv_label_set_text(v->ctx_chain, "No route: a channel is a shared key. Every node "
                                        "holding it hears a message; nothing acknowledges "
                                        "one.");
        if (ch && ch->have_hash) {
            if (ch->have_key_bits) {
                lv_label_set_text_fmt(v->ctx_stats, "HASH %s" RIFT_SEP "%d-BIT KEY",
                                      ch->hash, ch->key_bits);
            } else {
                lv_label_set_text_fmt(v->ctx_stats, "HASH %s", ch->hash);
            }
        } else {
            lv_label_set_text(v->ctx_stats, "");
        }
        if (conv && conv->outgoing > 0) {
            /* No DELIVERED and no NO ACK: neither is a number this protocol
             * can produce for a channel. */
            lv_label_set_text_fmt(v->ctx_tally,
                                  "%d SENT" RIFT_SEP "%d HEARD BACK" RIFT_SEP
                                  "NOTHING ACKNOWLEDGES A CHANNEL",
                                  conv->outgoing, conv->heard_back);
        } else {
            lv_label_set_text(v->ctx_tally, "Nothing sent on this channel yet.");
        }
        lv_label_set_text(v->ctx_history, history_note(m));
        return;
    }
    if (!n) {
        lv_label_set_text(v->ctx_chain,
                          "This peer is not in the node list, so no route to it is known.");
        lv_label_set_text(v->ctx_stats, "");
    } else {
        const char *self = (m->have_identity && m->self_name[0]) ? m->self_name : "this device";

        if (rift_path_parse(n, &p) != 0) {
            memset(&p, 0, sizeof(p));
        }
        rift_fmt_label(n, label, sizeof(label));
        rift_path_chain(self, &p, label, rift_app_resolve, a, chain, sizeof(chain));
        lv_label_set_text(v->ctx_chain, chain);
        rift_fmt_rssi(n->rssi_dbm, n->have_rssi, rssi, sizeof(rssi));
        rift_fmt_snr(n->snr_db, n->have_snr, snr, sizeof(snr));
        rift_fmt_age(now - n->heard_mono_ms, n->have_heard, heard, sizeof(heard));
        lv_label_set_text_fmt(v->ctx_stats, "HEARD %s" RIFT_SEP "LAST HOP %s" RIFT_SEP "SNR %s",
                              heard, rssi, snr);
    }
    /* The delivery tally is this app's own arithmetic over the messages it
     * still holds. meshcored keeps no such count, and the window is
     * bounded, so it is what RIFT has seen and not a total. */
    if (conv && conv->outgoing > 0) {
        lv_label_set_text_fmt(v->ctx_tally,
                              "OF %d SENT" RIFT_SEP "%d DELIVERED" RIFT_SEP "%d NO ACK" RIFT_SEP
                              "%d FAILED",
                              conv->outgoing, conv->acked, conv->no_ack, conv->failed);
    } else {
        lv_label_set_text(v->ctx_tally, "Nothing sent to this peer yet.");
    }
    lv_label_set_text(v->ctx_history, history_note(m));
}

/* ---- layout -------------------------------------------------------------------- */

void rift_comms_shape(struct rift_app *app)
{
    struct rift_comms *v = app ? app->comms : NULL;

    if (!v) {
        return;
    }
    lv_obj_set_flex_flow(v->root, app->wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    if (app->wide) {
        lv_obj_set_width(v->pane_list, LIST_W_WIDE);
        lv_obj_set_height(v->pane_list, LV_PCT(100));
        lv_obj_set_flex_grow(v->pane_list, 0);
        /* The list takes the pane's height by flex grow, never as a
         * percentage: a percentage left on it into portrait, where the pane
         * is sized by its content, is a size LVGL can never settle, and it
         * lays the frame out for ever (found 2026-09-28). */
        lv_obj_set_flex_grow(v->list, 1);
        lv_obj_set_height(v->list, RIFT_ROW_H);
        lv_obj_set_height(v->pane_thread, LV_PCT(100));
        lv_obj_set_flex_grow(v->pane_thread, 1);
        lv_obj_add_flag(v->head_route, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(v->head_contacts, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(v->contacts_btn, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(lv_obj_get_parent(v->head_contacts), LV_OBJ_FLAG_CLICKABLE);
        /* The details pane only while asked for: the thread has the width
         * the rest of the time (DS §37.2). */
        if (app->details_open) {
            lv_obj_remove_flag(v->pane_ctx, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(v->pane_ctx, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_remove_flag(v->head_route, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(v->head_contacts, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(v->contacts_btn, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lv_obj_get_parent(v->head_contacts), LV_OBJ_FLAG_CLICKABLE);
        /* As tall as what is in it; the list inside is sized to its rows on
         * every refresh (size_portrait_list). */
        lv_obj_set_width(v->pane_list, LV_PCT(100));
        lv_obj_set_height(v->pane_list, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(v->pane_list, 0);
        lv_obj_set_flex_grow(v->list, 0);
        lv_obj_set_width(v->pane_thread, LV_PCT(100));
        lv_obj_set_flex_grow(v->pane_thread, 1);
        lv_obj_add_flag(v->pane_ctx, LV_OBJ_FLAG_HIDDEN);
    }
    rift_thread_shape(v->thread, app->wide);
    rift_conv_list_shape(v->rows, app->wide);
    v->shape_valid = 0;
}

/* Portrait: the list as tall as its rows, up to PORTRAIT_OPEN_ROWS while a
 * thread is open, or up to all but THREAD_MIN_H of the section when none
 * is. What does not fit scrolls, and the selected row is scrolled into
 * view as it always was. */
static void size_portrait_list(struct rift_comms *v, int count, int open, int labels)
{
    /* What every row laid out takes: a row each, the open one's slab 8 px
     * more, and a label over each group (the list lays them out the same
     * way, rift_conv_list.c). */
    int32_t rows_h = (int32_t)count * RIFT_ROW_H + (open && count > 0 ? SELECTED_EXTRA : 0) +
                     (int32_t)labels * rift_group_h();
    int32_t cap;

    if (open && count > 0) {
        /* Room for the open row's group to be named over it as well. */
        cap = PORTRAIT_OPEN_ROWS * RIFT_ROW_H + SELECTED_EXTRA + rift_group_h();
    } else {
        cap = lv_obj_get_height(v->root) - rift_header_row_h() - 1 - THREAD_MIN_H;
        if (cap < RIFT_ROW_H) {
            cap = RIFT_ROW_H;
        }
    }
    if (rows_h > cap) {
        rows_h = cap;
    }
    if (lv_obj_get_height(v->list) != rows_h ||
        lv_obj_get_style_height(v->list, LV_PART_MAIN) != rows_h) {
        lv_obj_set_height(v->list, rows_h);
    }
}

/* ---- create, destroy, refresh --------------------------------------------------- */

lv_obj_t *rift_comms_create(struct rift_app *app, lv_obj_t *parent)
{
    struct rift_comms *v = calloc(1, sizeof(*v));
    lv_obj_t *head;
    lv_obj_t *cell;

    if (!v) {
        return NULL;
    }
    app->comms = v;
    v->app = app;

    v->root = lv_obj_create(parent);
    lv_obj_remove_style_all(v->root);
    lv_obj_set_size(v->root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(v->root, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(v->root, LV_OBJ_FLAG_SCROLLABLE);

    v->pane_list = lv_obj_create(v->root);
    lv_obj_remove_style_all(v->pane_list);
    lv_obj_set_width(v->pane_list, LV_PCT(100));
    lv_obj_set_flex_flow(v->pane_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(v->pane_list, RIFT_PAD, 0);
    lv_obj_remove_flag(v->pane_list, LV_OBJ_FLAG_SCROLLABLE);

    head = dense_row(v->pane_list, rift_header_row_h());
    v->head = head;
    /* The title takes what the columns leave, and is fitted to it on every
     * refresh (rift_comms_refresh): at a larger text size it does not fit
     * landscape's list column whole, and drawn as it was it ran under HEARD. */
    v->head_title = rift_cell(head, POS_STYLE_CAPTION, 0, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_flex_grow(v->head_title, 1);
    lv_obj_set_width(v->head_title, 1);
    lv_label_set_text(v->head_title, HEAD_TITLE);
    cell = rift_cell(head, POS_STYLE_CAPTION, COL_HEARD, LV_TEXT_ALIGN_RIGHT);
    lv_label_set_text(cell, "HEARD");
    v->head_heard = cell;
    cell = rift_cell(head, POS_STYLE_CAPTION, RIFT_PULSE_W, LV_TEXT_ALIGN_RIGHT);
    lv_obj_set_style_margin_left(cell, PULSE_PULL, 0);
    v->head_route = rift_cell(head, POS_STYLE_CAPTION, COL_ROUTE, LV_TEXT_ALIGN_RIGHT);
    lv_label_set_text(v->head_route, "ROUTE");
    rift_conv_cols_widen(v->head_heard, v->head_route);
    /* In portrait the header row is the tap target for CONTACTS, the way
     * the thread's header is for DETAILS in landscape: the word sits first,
     * in the accent, and the title takes what is left. */
    v->head_contacts = rift_cell(head, POS_STYLE_CAPTION, 0, LV_TEXT_ALIGN_LEFT);
    pos_style_add(v->head_contacts, POS_STYLE_ACCENT_TEXT, 0);
    lv_label_set_text(v->head_contacts, "CONTACTS \xE2\x80\xBA");
    lv_obj_move_to_index(v->head_contacts, 0);
    lv_obj_add_flag(head, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(head, on_contacts, LV_EVENT_CLICKED, app);
    rift_rule(v->pane_list);

    /* The rows: virtual, a pool over a spacer (rift_conv_list.h). */
    v->rows = rift_conv_list_create(app, v->pane_list);
    v->list = rift_conv_list_obj(v->rows);

    v->note = wrap_label(v->pane_list, POS_STYLE_CAPTION);
    v->contacts_btn = rift_action(v->pane_list, "CONTACTS", 0, 1, on_contacts, app);
    lv_obj_set_flex_grow(v->contacts_btn, 0);
    lv_obj_set_width(v->contacts_btn, LV_PCT(100));
    lv_obj_set_height(v->contacts_btn, RIFT_ROW_H);
    lv_obj_add_flag(v->contacts_btn, LV_OBJ_FLAG_HIDDEN);

    v->pane_thread = lv_obj_create(v->root);
    lv_obj_remove_style_all(v->pane_thread);
    lv_obj_set_width(v->pane_thread, LV_PCT(100));
    lv_obj_set_flex_grow(v->pane_thread, 1);
    lv_obj_remove_flag(v->pane_thread, LV_OBJ_FLAG_SCROLLABLE);
    v->thread = rift_thread_create(app, v->pane_thread);

    build_ctx(v);
    return v->root;
}

void rift_comms_destroy(struct rift_app *app)
{
    struct rift_comms *v = app ? app->comms : NULL;

    if (!v) {
        return;
    }
    rift_thread_destroy(v->thread);
    rift_route_bar_destroy(v->ctx_route);
    rift_conv_list_destroy(v->rows);
    /* Every object is a child of the section container and is deleted with
     * it by the shell; the private block is this app's to release. */
    free(v);
    app->comms = NULL;
}

void rift_comms_refresh(struct rift_app *app)
{
    struct rift_comms *v = app ? app->comms : NULL;
    /* Static, not on the stack: 256 conversations of about 200 bytes, and
     * this is the one caller, on the one thread. */
    static struct rift_conv conv[RIFT_MAX_CONVERSATIONS];
    const struct rift_conv *open_conv = NULL;
    const struct rift_model *m;
    const char *peer;
    int64_t now;
    int count;
    int reveal;
    int groups[RIFT_GROUP_COUNT];
    int group_unread[RIFT_GROUP_COUNT];
    int labels;
    int i;

    if (!v) {
        return;
    }
    settle_route_send(app);
    m = &app->model;
    now = rift_app_now(app);
    peer = rift_comms_open_peer(app);
    /* Read before drawing, not after.
     *
     * This refresh is about to put the open thread on screen, so by the time
     * anything is visible it has been read - and the conversation row, the
     * unread pill and the count on the COMMS tab are all drawn from the same
     * numbers in this one pass. Marking afterwards left the badge for the
     * peer whose thread was open showing on the frame that opened it, and
     * cleared it on whichever frame came next, which made the whole screen
     * depend on when the next repaint happened to land. */
    if (peer) {
        rift_model_mark_read(&app->model, peer);
    }
    rift_cell_set_text_fit(v->head_title, HEAD_TITLE);
    count = rift_model_conversations(m, conv, RIFT_MAX_CONVERSATIONS);

    /* Every channel the service holds is a row, whether or not anything has
     * been said on it.
     *
     * The model does not call a channel with no messages a conversation -
     * it holds no messages, and inventing history is what this app must not
     * do - but a joined channel that is invisible until somebody speaks is
     * a channel nobody can be the first to speak on. So the channels are
     * added here, as rows with no preview, no unread and a total of zero,
     * which is exactly what they are. They go after the conversations that
     * do hold messages, because those have something to show. */
    for (i = 0; i < m->channel_count && count < RIFT_MAX_CONVERSATIONS; i++) {
        const struct rift_channel *ch = &m->channels[i];
        char key[RIFT_KEY_HEX];
        int held = 0;
        int j;

        rift_channel_conv_key(ch, key, sizeof(key));
        if (!key[0]) {
            continue;
        }
        for (j = 0; j < count; j++) {
            if (strcmp(conv[j].key, key) == 0) {
                held = 1;
            }
        }
        if (held) {
            continue;
        }
        memset(&conv[count], 0, sizeof(conv[count]));
        copy_key(conv[count].key, sizeof(conv[count].key), key);
        conv[count].is_channel = 1;
        conv[count].channel_slot = ch->slot;
        if (ch->have_name && ch->name[0]) {
            rift_utf8_copy(conv[count].name, sizeof(conv[count].name), ch->name);
            conv[count].have_name = 1;
        }
        count++;
    }

    /* A conversation can be open before anything has been said in it:
     * NODES' MESSAGE points the composer at a peer that may have no
     * messages at all. The model does not call that a conversation - it
     * holds no messages, and inventing one there would be inventing history
     * - but the list has to show it, because it is where what you type is
     * going. Nothing is fabricated: no preview, no unread, a total of zero.
     * It goes first because it is the one being written to. */
    if (peer && count < RIFT_MAX_CONVERSATIONS) {
        int held = 0;

        for (i = 0; i < count; i++) {
            if (strcmp(conv[i].key, peer) == 0) {
                held = 1;
            }
        }
        if (!held) {
            const char *nm = rift_model_conv_name(m, peer);
            int slot = rift_key_is_channel(peer);

            for (i = count; i > 0; i--) {
                conv[i] = conv[i - 1];
            }
            memset(&conv[0], 0, sizeof(conv[0]));
            copy_key(conv[0].key, sizeof(conv[0].key), peer);
            if (slot >= 0) {
                conv[0].is_channel = 1;
                conv[0].channel_slot = slot;
            }
            if (nm && nm[0]) {
                rift_utf8_copy(conv[0].name, sizeof(conv[0].name), nm);
                conv[0].have_name = 1;
            }
            count++;
        }
    }

    /* Three groups in the one list (rift_comms_group.h): CHANNELS, with
     * MeshCore's Public channel first, always - it is the one channel every
     * node is expected to hold, and a reader should not have to look for it
     * among whatever spoke last; which row that is, is the service's word
     * about the key (rift_channel.is_public), not a name - then DIRECT
     * MESSAGES and CHAT ROOMS, unread first and then the most recent. */
    count = rift_conv_group_sort(m, conv, count, groups, group_unread);
    labels = 0;
    for (i = 0; i < RIFT_GROUP_COUNT; i++) {
        labels += groups[i] > 0;
    }
    rift_conv_list_set_groups(v->rows, groups, group_unread);

    v->order_count = count;
    for (i = 0; i < count; i++) {
        copy_key(v->order_key[i], sizeof(v->order_key[i]), conv[i].key);
        if (peer && strcmp(conv[i].key, peer) == 0) {
            open_conv = &conv[i];
        }
    }

    reveal = !v->shape_valid || strcmp(peer ? peer : "", v->shape_open) != 0;
    v->shape_valid = 1;
    copy_key(v->shape_open, sizeof(v->shape_open), peer);
    /* The list's own note, only for what the rows cannot say themselves. A
     * count of rows is not that - they are on screen - and that a channel
     * is unacknowledged is said under every message sent on one. */
    if (m->have_channel_fault) {
        /* Said before anything else about this list, because it is the one
         * thing here the mesh cannot put right: a channel key is not
         * re-advertised by anybody. */
        lv_label_set_text_fmt(v->note,
                              "The radio service could not read its stored channels: %s",
                              m->channel_fault);
        note_shown(v->note, 1);
    } else if (count == 0) {
        if (!m->messages_valid || !m->channels_valid) {
            lv_label_set_text_fmt(v->note, "Waiting for %s.", rift_model_service(m));
        } else {
            lv_label_set_text(v->note,
                              "No conversations and no channels. A channel is joined on "
                              "SYSTEM, under CHANNELS; a conversation is started from a "
                              "node's MESSAGE.");
        }
        note_shown(v->note, 1);
    } else if (m->stale) {
        lv_label_set_text_fmt(v->note, "%d row%s, cached: %s is not answering.", count,
                              count == 1 ? "" : "s", rift_model_service(m));
        note_shown(v->note, 1);
    } else {
        note_shown(v->note, 0);
    }
    if (!app->wide) {
        size_portrait_list(v, count, peer != NULL, labels);
    }
    /* The pane laid out first, so the list has the height its rows are
     * bound against; then the rows, from the pool, for what is on screen. */
    lv_obj_update_layout(v->pane_list);
    rift_conv_list_refresh(v->rows, conv, count, peer, now, reveal);

    rift_thread_refresh(v->thread, peer, open_conv);
    if (app->wide) {
        refresh_ctx(v, open_conv, now);
    }
}

/* ---- keys ------------------------------------------------------------------------ */

int rift_comms_step(struct rift_app *app, int dir)
{
    struct rift_comms *v = app ? app->comms : NULL;
    int at = -1;
    int i;

    if (!v || v->order_count == 0 || dir == 0) {
        return 0;
    }
    for (i = 0; i < v->order_count; i++) {
        if (app->have_conv && strcmp(v->order_key[i], app->conv) == 0) {
            at = i;
            break;
        }
    }
    if (dir < 0) {
        at = at <= 0 ? 0 : at - 1;
    } else {
        at = (at < 0 || at + 1 >= v->order_count) ? (at < 0 ? 0 : at) : at + 1;
    }
    rift_app_open_conversation(app, v->order_key[at]);
    return 1;
}

int rift_comms_key(struct rift_app *app, uint32_t key)
{
    struct rift_comms *v = app ? app->comms : NULL;

    if (!v) {
        return 0;
    }
    /* The actions on one message have the keys while they are open. */
    if (rift_thread_key(v->thread, key)) {
        return 1;
    }
    /* C opens CONTACTS from the list (the composer types a "c"). */
    if (!app->composer_focused && (key == 'c' || key == 'C')) {
        rift_app_show_section(app, RIFT_SEC_CONTACTS);
        return 1;
    }
    /* While the composer holds focus the keys are its own: left and right
     * move a caret through what is being typed, and up and down - which a
     * one-line field has no use for - are handed back here by the composer
     * itself (rift_app.c, on_composer_key), so stepping through the list
     * works from either place. TAB is what moves between the two panes
     * (handoff §9), and rift_app owns it, because the landscape composer is
     * the command line. */
    if (app->composer_focused || v->order_count == 0) {
        return 0;
    }
    switch (key) {
    case LV_KEY_UP:
    case LV_KEY_LEFT:
        return rift_comms_step(app, -1);
    case LV_KEY_DOWN:
    case LV_KEY_RIGHT:
        return rift_comms_step(app, 1);
    default:
        return 0;
    }
}

lv_obj_t *rift_comms_field(const struct rift_app *app)
{
    return (app && app->comms) ? rift_thread_field(app->comms->thread) : NULL;
}

int rift_comms_order_count(const struct rift_app *app)
{
    const struct rift_comms *v = app ? app->comms : NULL;

    return v ? v->order_count : 0;
}

const char *rift_comms_order_key(const struct rift_app *app, int i)
{
    const struct rift_comms *v = app ? app->comms : NULL;

    return (v && i >= 0 && i < v->order_count) ? v->order_key[i] : NULL;
}
