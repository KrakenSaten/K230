/*
 * Work that goes on behind another screen and must be seen to (app.h
 * pocketos_shell_set_live; ADR-016 amendment 11, rules 75 to 79 and 82).
 *
 * DS §51's mark says that an app is kept; it is part of the status cluster,
 * takes no touch and is hidden by every app that takes the whole screen. This
 * is the stronger one: a mark on the top layer, over every app, the launcher,
 * Controls, the lock and an alarm, which no app can hide or move, and which a
 * tap opens into a small sheet of the shell's with STOP on it. One at a time.
 *
 * The shell knows nothing of what the work is. It shows the words it was
 * given and calls what it was given; when the mark cannot be shown it ends
 * the work.
 *
 * Copyright (c) 2026 Doors authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOORS_SHELL_LIVE_H
#define DOORS_SHELL_LIVE_H

#include "app.h"

#include <stdbool.h>
#include <stddef.h>

struct shell_live_hooks {
    void (*open_app)(const char *id); /* on the next timer pass */
    void (*let_go)(void);             /* the work ended: a turn that waited for it may go */
};

void shell_live_init(const struct shell_live_hooks *hooks);

/* pocketos_shell_set_live(). False when the mark could not be shown: nothing
 * is kept of it and the caller ends its work. */
bool shell_live_set(const struct pocketos_live *live);
/* Something is marked; and it still runs (it has not ended and waits). */
bool shell_live_active(void);
bool shell_live_running(void);
/* Once a second: the sheet's words, and rule 76 (no mark, no work). */
void shell_live_tick(void);

/* pocketos_shell_live_ended(): said now, or when the screen is back on. */
void shell_live_ended(const char *app_id, const char *title, const char *body);
/* The screen came back on: what runs, or what ended meanwhile, is said. */
void shell_live_woke(void);
/* The lock came down: a sheet that was open goes, as Cancel. */
void shell_live_locked(void);

/* One line for Controls and for a question that would end it ("Recording ·
 * 12 min"). False, and nothing written, when nothing is marked. */
bool shell_live_line(char *buf, size_t n);
void shell_live_sheet(void);
/* An app that runs in portrait only would turn the display, which ends the
 * work: asked first. True when it asked, and the app is not to be opened. */
bool shell_live_asks_turn(const char *app_id, const char *app_name);

/* For shell.info and the tests. */
const char *shell_live_label(void);
bool shell_live_mark_visible(void);
bool shell_live_sheet_visible(void);
/* Back and Home close it before they do anything else. */
void shell_live_sheet_close(void);

#endif
