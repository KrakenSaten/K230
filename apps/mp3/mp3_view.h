/*
 * What the RetroAmp screen shows, worked out from the controller: every
 * word on the display, every control's state, the progress, the rows. No
 * LVGL, so it can be tested on its own; mp3_app.c only draws it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETMP3_VIEW_H
#define POCKETMP3_VIEW_H

#include "mp3_ctl.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The display's status mark. */
enum mp3_show {
    MP3_SHOW_READY,    /* nothing chosen */
    MP3_SHOW_STOPPED,
    MP3_SHOW_OPENING,
    MP3_SHOW_PLAYING,
    MP3_SHOW_PAUSED
};

struct mp3_view {
    enum mp3_show show;
    const char *state;            /* READY, OPENING, PLAYING, PAUSED, STOPPED */

    /* The display. */
    char clock[12];               /* "03:21", "-03:21", "1:02:03"; digits, ':' and '-' only */
    bool clock_lit;               /* false: only the unlit segments (nothing to time) */
    char track[32];               /* "TRACK 3/9", "TRACK --/--" */
    char volume[24];              /* "VOL 70%", "MUTED", "NO AUDIO" */
    char codec[16];               /* "MP3", or "---" */
    char rate[16];                /* "44.1 KHZ", or "--- KHZ" */
    const char *channels;         /* STEREO, MONO */
    bool format_lit;              /* the three above are the playing file's */
    bool shuffle;
    enum mp3_repeat repeat;
    /* The line under the clock: the track ("3. Title - Artist (3:45)"), or
     * what happened, or what to do. */
    char marquee[420];
    bool marquee_notice;          /* it is a message, not the track */
    enum mp3_tone marquee_tone;

    char title[MP3_NAME_MAX];     /* the title tag, else the file name */
    char subtitle[MP3_NAME_MAX];  /* the artist tag, else the folder */
    char elapsed[16];
    char total[16];               /* "--:--" when not known */
    int progress;                 /* 0..1000 */
    bool seek_enabled;

    bool pause_shown;             /* the play button shows PAUSE */
    bool play_enabled;
    bool prev_enabled;
    bool next_enabled;
    bool stop_enabled;
    int volume_level;             /* 0..100; 0 when muted or there is no device */
    bool volume_enabled;

    char caption[MP3_PATH_MAX];   /* LIBRARY, or the place and folder */
    char count[32];               /* "9 TRACKS", "3 FOLDERS", "" */
    bool up_enabled;
    char note[160];               /* in the list: loading, empty, more; "" none */
    const char *hint;             /* the header hint: "PLAYING", or NULL */
};

void mp3_view_refresh(const struct mp3_ctl *c, struct mp3_view *v);

struct mp3_view_row {
    uint8_t kind;                 /* enum mp3_entry_kind */
    bool current;
    char number[12];               /* a track's place in its folder, "" otherwise */
    char title[MP3_NAME_MAX];     /* a track without its extension */
    char detail[MP3_PATH_MAX];    /* a track's length when known, else its size; a place's path */
};

/* One row of the list. */
void mp3_view_row(const struct mp3_ctl *c, int index, struct mp3_view_row *row);

/* m:ss, or h:mm:ss from an hour. */
void mp3_view_time(int64_t ms, char *out, size_t n);
/* 3.8 MB, 512 KB, 900 B. */
void mp3_view_size(int64_t bytes, char *out, size_t n);

#endif
