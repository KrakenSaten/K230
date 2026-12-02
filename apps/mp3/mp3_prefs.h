/*
 * What RetroAmp remembers between visits, in $POCKETOS_STATE_DIR/mp3/:
 *
 *   prefs   the owner's choices: the skin, the visualisation, shuffle,
 *           repeat, and whether the clock counts down
 *   resume  the track that was current when the app was left and how far
 *           into it: PLAY carries on from there (a long recording or an
 *           audiobook is not started over)
 *
 * Both are suggestions: anything missing, damaged or out of range reads as
 * the default, and a resume is used only if its folder and file are still
 * there (mp3_ctl.c). Each is written whole to a temporary file and renamed.
 *
 * Pure C, no LVGL.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETMP3_PREFS_H
#define POCKETMP3_PREFS_H

#include "mp3_library.h"

#include <stdint.h>

enum mp3_repeat {
    MP3_REPEAT_OFF,
    MP3_REPEAT_ALL,   /* the queue again from its start */
    MP3_REPEAT_ONE,   /* the track again */
    MP3_REPEAT_COUNT
};

#define MP3_PREF_ID_MAX 24

struct mp3_prefs {
    char skin[MP3_PREF_ID_MAX];  /* a skin's id (pos_styles.h); "" is the default */
    char vis[MP3_PREF_ID_MAX];   /* a visualisation's id (mp3_app.c); "" likewise */
    int shuffle;
    enum mp3_repeat repeat;
    int remaining;               /* the clock shows what is left */
    int vis_auto;                /* the fullscreen visualisation changes by itself */
};

struct mp3_resume {
    char dir[MP3_PATH_MAX];
    char name[MP3_NAME_MAX];
    int64_t pos_ms;
};

void mp3_prefs_load(struct mp3_prefs *p);
/* 0, or -1 (nothing changes on disk). */
int mp3_prefs_save(const struct mp3_prefs *p);

/* 0 with *r filled, -1 when there is none. */
int mp3_resume_load(struct mp3_resume *r);
/* dir "" forgets it. 0, or -1. */
int mp3_resume_save(const char *dir, const char *name, int64_t pos_ms);

#endif
