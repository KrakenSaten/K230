/*
 * One piece of copied text, for the apps of the shell: what Browser's "Copy
 * link address" puts down, its address field picks up. Plain UTF-8, at most
 * POS_CLIPBOARD_MAX bytes.
 *
 * PRIVACY. The text is kept in the shell's memory only: never written to a
 * file, never logged, not readable over any socket (shell.sock has no method
 * for it), never sent to any service, and gone when the shell restarts - a
 * restart in place to turn the display included. A new copy overwrites the
 * whole of the old one.
 *
 * Text copied from somewhere that promises to leave nothing behind - a
 * private tab - is put down with pos_clipboard_set_private(), and the one
 * who put it there calls pos_clipboard_drop_private() when that promise
 * falls due (the last private tab closes, the app closes): the text goes
 * then, unless something else was copied over it in the meantime.
 *
 * Text only, and only what a person copied with a control that says so. An
 * app that takes it puts it in a field the person sees before anything is
 * done with it; nothing is ever opened, run or sent because it was pasted.
 *
 * Pure C: tests/pos_clipboard_test.c.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POS_CLIPBOARD_H
#define POS_CLIPBOARD_H

#include <stdbool.h>
#include <stddef.h>

#define POS_CLIPBOARD_MAX 4096

/* Keep a copy of text (cut at a character boundary past the limit; control
 * characters but the line break dropped). NULL or "" empties it. */
void pos_clipboard_set(const char *text);
/* The same, marked as private: pos_clipboard_drop_private() empties it. */
void pos_clipboard_set_private(const char *text);
/* Empty it if what it holds was put there as private. */
void pos_clipboard_drop_private(void);
/* What was copied, "" when nothing was. Valid until the next set or drop. */
const char *pos_clipboard_get(void);
bool pos_clipboard_has(void);
bool pos_clipboard_is_private(void);

#endif
