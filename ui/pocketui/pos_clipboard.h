/*
 * One piece of copied text, for the apps of the shell: what Browser's "Copy
 * link address" puts down, its address field picks up. Plain UTF-8, at most
 * POS_CLIPBOARD_MAX bytes, kept in the shell's memory only - never written
 * anywhere, gone when the shell restarts - and never sent to any service.
 *
 * Text only, and only what a person copied with a control that says so. An
 * app that takes it puts it in a field the person sees before anything is
 * done with it; nothing is ever opened, run or sent because it was pasted.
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
/* What was copied, "" when nothing was. Valid until the next set. */
const char *pos_clipboard_get(void);
bool pos_clipboard_has(void);

#endif
