/*
 * RIFT's session, which outlives its screen (rift_app.h, DS §51): the one
 * block, how it starts, how it ends, and how a screen is let go of. Split from
 * rift_app.c, which builds the screens over it, so neither is a monolith
 * (tests/rift_lint.sh).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_app.h"

#include "app.h"
#include "pocketlog/pocketlog.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The one session: NULL while RIFT is not running at all. */
static struct rift_app *session;

struct rift_app *rift_app_session(void)
{
    return session;
}

int rift_app_in_background(void)
{
    return session && !session->frame;
}

struct rift_app *rift_bg_new(void)
{
    struct rift_app *a = calloc(1, sizeof(*a));

    if (!a) {
        return NULL;
    }
    rift_model_init(&a->model);
    rift_engine_init(&a->engine);
    rift_ipc_init(&a->ipc, &a->model, rift_engine_service(&a->engine));
    rift_rxlog_init(&a->rxlog);
    a->ipc.rxlog = &a->rxlog;
    /* The reader's choices, or the defaults when there are none (or none
     * that could be read): opening the app writes nothing. */
    if (rift_store_load(&a->prefs) < 0) {
        LOG_WARN("rift: %s could not be read; using the defaults", rift_store_path());
    }
    a->prefs_saved = 1;
    /* Everything the model holds now is history: nothing has arrived yet. */
    rift_notify_init(&a->notify, &a->model, a->prefs.dm_sound);
    rift_app_sound_attach(a);
    rift_app_banner_start(a);
    a->section = RIFT_SEC_ACTIVITY;
    return a;
}

void rift_bg_adopt(struct rift_app *a)
{
    session = a;
}

static int muted(const char *conv_key, const void *prefs)
{
    return rift_prefs_channel_muted(prefs, conv_key);
}

void rift_bg_say_unread(struct rift_app *a, int64_t now)
{
    if (a->unread_said_ms && now - a->unread_said_ms < 1000) {
        return;
    }
    a->unread_said_ms = now;
    pocketos_shell_set_unread(RIFT_APP_ID, rift_model_unread_but(&a->model, muted, &a->prefs));
}

/* Only what is RIFT's: its timer, its one meshcored connection
 * (the subscription given back, the socket closed), its memory and its mark
 * in the status cluster. meshcored, and the radio meshcored owns, carry on
 * exactly as they were. */
void rift_bg_end(void)
{
    struct rift_app *a = session;

    if (!a) {
        return;
    }
    /* The timer first: it reaches the model and the connection, and one more
     * pass after either has been released is a use after free. */
    if (a->pump) {
        lv_timer_delete(a->pump);
        a->pump = NULL;
    }
    /* No sound to stop: the screen's destroy stopped it, and nothing sounds
     * with no screen (rift_app.c pump). A repeater session goes with RIFT -
     * the shell stopping included - before the connection does. */
    rift_ipc_repeater_leave(&a->ipc);
    rift_ipc_close(&a->ipc);
    rift_engine_close(&a->engine);
    session = NULL;
    pocketos_shell_set_background(RIFT_APP_ID, NULL, NULL);
    pocketos_shell_set_unread(RIFT_APP_ID, -1);
    LOG_INFO("rift: session ended after %u open(s)", a->opens);
    free(a);
}

int rift_bg_follow_engine(struct rift_app *a)
{
    const char *want;
    char was[sizeof(a->ipc.service)];

    if (!a) {
        return 0;
    }
    want = rift_engine_service(&a->engine);
    if (strcmp(a->ipc.service, want) == 0) {
        return 0;
    }
    snprintf(was, sizeof(was), "%s", a->ipc.service);
    LOG_INFO("rift: the mesh engine is %s now; reading %s instead of %s",
             rift_engine_label(a->engine.engine), want, was);
    rift_ipc_repeater_leave(&a->ipc);
    rift_ipc_close(&a->ipc);
    /* One engine's mesh is never shown as the other's: their keys,
     * channels, message ids and read marks are different things. */
    rift_model_init(&a->model);
    rift_rxlog_clear(&a->rxlog);
    rift_ipc_init(&a->ipc, &a->model, want);
    a->ipc.rxlog = &a->rxlog;
    a->have_selected = 0;
    a->selected[0] = '\0';
    a->have_conv = 0;
    a->conv[0] = '\0';
    a->detail_open = 0;
    a->contacts_sel[0] = '\0';
    rift_notify_init(&a->notify, &a->model, a->prefs.dm_sound);
    rift_app_sound_attach(a);
    rift_app_banner_start(a);
    /* MeshCore's own views have nothing to show on the other engine. */
    if (a->section == RIFT_SEC_NET || a->section == RIFT_SEC_REPEATER || a->section == RIFT_SEC_RXLOG) {
        a->section = RIFT_SEC_SYSTEM;
    }
    a->ipc.revision++;
    return 1;
}

void rift_app_end(struct rift_app *a)
{
    if (!a || a != session) {
        return;
    }
    a->ending = 1;
    /* Home, as the back slab goes: the shell destroys this screen (in the
     * press that asked, as the back slab's press does), and destroy ends the
     * session rather than keeping it. */
    pocketos_shell_go_home();
}

void rift_bg_forget_screen(struct rift_app *a)
{
    /* Everything before `section` is the screen's (rift_app.h). */
    memset(a, 0, offsetof(struct rift_app, section));
}
