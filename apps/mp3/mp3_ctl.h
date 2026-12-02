/*
 * The MP3 app's controller: the folder on screen (mp3_library.h), the play
 * queue, the track that plays (mp3_player.h) and the system volume, driven
 * by the owner's taps and a 50 ms poll from the screen. No LVGL: the screen
 * (mp3_app.c) reads what is here through mp3_view.h and paints it.
 *
 * Every call returns at once: folders are read on the scanner's thread and
 * each track is a helper process. The only wait on the LVGL thread is
 * mp3_ctl_close() giving a running helper MP3_DESTROY_GRACE_MS to close the
 * device before it is killed.
 *
 * THE QUEUE is the audio files of the folder a track was chosen in, as the
 * list showed them (at most MP3_LIST_MAX). Browsing elsewhere does not
 * change it. NEXT and PREV move in it; at its end playback stops. PREV more
 * than MP3_PREV_RESTART_MS into a track starts the track again.
 *
 * SHUFFLE plays the queue in a drawn order - every track once, the chosen
 * one first - and draws a new one when REPEAT ALL takes it round again.
 * REPEAT is OFF (the queue's end stops), ALL (the queue again; NEXT and PREV
 * wrap) or ONE (the track again at its end; NEXT and PREV still move). Both
 * are remembered (mp3_prefs.h).
 *
 * RESUME: the current track and the place in it are remembered when the app
 * is left, a track is paused or one starts. The next visit opens that
 * folder with the track chosen, and PLAY carries on from there.
 *
 * END OF A TRACK: the next one starts. A track that fails to play is said on
 * screen and playback stops - unless it was reached by the previous track's
 * end, in which case it is skipped and the one after it tried, at most once
 * round the queue, so a folder of damaged files cannot loop.
 *
 * VOLUME is the one system volume (app.h: pocketos_shell_volume_*, the same
 * as Controls), changed here in 10 % steps and passed to the helper at once.
 * Nothing starts while the sound is muted, and muting (here or in Controls)
 * pauses what plays.
 *
 * Tested against a scripted fake helper and the real pos-mp3 over the
 * file-backed fake sound card (tests/mp3_ctl_test.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETMP3_CTL_H
#define POCKETMP3_CTL_H

#include "mp3_library.h"
#include "mp3_player.h"
#include "mp3_prefs.h"

#include <stdint.h>

/* Leaving the app while playing: the helper closes the device within one
 * audio wait (200 ms); this is how long the LVGL thread waits for it before
 * killing it. */
#define MP3_DESTROY_GRACE_MS 1000
#define MP3_PREV_RESTART_MS 3000
#define MP3_VOLUME_STEP 10
#define MP3_VOLUME_MIN 10
#define MP3_VOLUME_MAX 100

enum mp3_tone {
    MP3_TONE_PRIMARY,
    MP3_TONE_MUTED,
    MP3_TONE_OK,
    MP3_TONE_WARN,
    MP3_TONE_ERROR
};

/* The system volume (app.h). Any may be NULL: no volume control, always
 * 100 %, never muted. */
struct mp3_volume_ops {
    int (*get)(void);
    int (*muted)(void);
    int (*available)(void);
    int (*set)(int percent);
    int (*set_muted)(int muted);
};

struct mp3_track {
    char name[MP3_NAME_MAX];
};

struct mp3_ctl {
    struct mp3_player player;
    struct mp3_scanner scanner;
    struct mp3_volume_ops vol;
    struct mp3_place places[MP3_PLACES_MAX];
    int n_places;

    struct mp3_list *list;          /* the folder on screen; NULL until the first read */
    char root[MP3_PATH_MAX];        /* its place's folder ("" for the places) */
    int loading;                    /* a folder is being read */
    int restoring;                  /* ... and it is the remembered one */
    char want_dir[MP3_PATH_MAX];
    char want_root[MP3_PATH_MAX];
    unsigned changes;               /* bumped when the list or the current track changes */

    char q_dir[MP3_PATH_MAX];
    struct mp3_track *queue;        /* MP3_LIST_MAX entries */
    int q_n;
    int q_index;                    /* -1 before a track is chosen */
    int32_t *q_ms;                  /* each queued track's length once it has played; 0 not known */
    int advancing;                  /* the running track followed the last one's end */
    int skipped;                    /* failed tracks skipped in a row */
    unsigned notices_seen;
    int vol_sent;                   /* the volume the helper was last given; 0 muted */

    struct mp3_prefs prefs;
    uint8_t order[MP3_LIST_MAX];    /* the queue's playing order: indexes into queue */
    int o_pos;                      /* where q_index is in it */
    uint32_t rng;
    int64_t resume_ms;              /* PLAY starts the chosen track from here; 0 its start */
    struct mp3_resume resume;       /* what the last visit left, until the first folder is read */
    int resume_pending;

    char message[320];
    enum mp3_tone tone;
};

/* Read the places (or the remembered folder). vol may be NULL. helper NULL
 * means mp3_session_helper_path(). */
void mp3_ctl_open(struct mp3_ctl *c, const struct mp3_volume_ops *vol, const char *helper);
/* Take a finished folder, handle what the helper said, follow the system
 * volume. The number of things that changed (0: nothing to repaint). */
int mp3_ctl_poll(struct mp3_ctl *c, int64_t now_ms);

/* A row of the list: a place or folder opens, a track plays (its folder
 * becomes the queue). */
void mp3_ctl_open_entry(struct mp3_ctl *c, int index, int64_t now_ms);
/* The folder above, or the places from a place's own folder. */
void mp3_ctl_up(struct mp3_ctl *c);

/* PLAY / PAUSE: play the current track (or the folder's first), pause, or
 * resume. */
void mp3_ctl_play_pause(struct mp3_ctl *c, int64_t now_ms);
void mp3_ctl_stop(struct mp3_ctl *c, int64_t now_ms);
void mp3_ctl_next(struct mp3_ctl *c, int64_t now_ms);
void mp3_ctl_prev(struct mp3_ctl *c, int64_t now_ms);
/* To a place in the track, 0..1000 of its length. */
void mp3_ctl_seek_permille(struct mp3_ctl *c, int permille);
/* One step up (+1) or down (-1). Up also unmutes. */
void mp3_ctl_volume_step(struct mp3_ctl *c, int dir, int64_t now_ms);
/* To a level, rounded to a step and kept in MP3_VOLUME_MIN..MAX; unmutes. */
void mp3_ctl_volume_set(struct mp3_ctl *c, int percent, int64_t now_ms);
/* Forwards or back in the track by delta_ms (a held NEXT or PREV). */
void mp3_ctl_seek_relative(struct mp3_ctl *c, int64_t delta_ms);

/* The owner's choices, remembered at once. */
void mp3_ctl_toggle_shuffle(struct mp3_ctl *c, int64_t now_ms);
void mp3_ctl_cycle_repeat(struct mp3_ctl *c);
void mp3_ctl_toggle_remaining(struct mp3_ctl *c);
void mp3_ctl_set_skin(struct mp3_ctl *c, const char *id);
void mp3_ctl_set_vis(struct mp3_ctl *c, const char *id, int automatic);

/* For a destroyed app: the helper is stopped (bounded by
 * MP3_DESTROY_GRACE_MS), the scan abandoned, everything freed. */
void mp3_ctl_close(struct mp3_ctl *c);

/* ---- for the view ---------------------------------------------------------- */

/* Whether NEXT / PREV have somewhere to go from the current track. */
int mp3_ctl_has_next(const struct mp3_ctl *c);
int mp3_ctl_has_prev(const struct mp3_ctl *c);
/* The newest picture of what is being heard, and a number that changes with
 * every one. NULL while nothing plays. */
const struct mp3_vis_data *mp3_ctl_vis(const struct mp3_ctl *c, unsigned *seq);

/* Whether a helper runs that the owner has not stopped. */
int mp3_ctl_active(const struct mp3_ctl *c);
/* The current track's file name, or "". */
const char *mp3_ctl_current_name(const struct mp3_ctl *c);
/* Whether the player's facts (title, length, position) are the current
 * track's. */
int mp3_ctl_player_is_current(const struct mp3_ctl *c);
/* Whether row index of the list is the current track. */
int mp3_ctl_row_is_current(const struct mp3_ctl *c, int index);
/* The system volume now: 0 when muted. */
int mp3_ctl_volume_effective(const struct mp3_ctl *c);
int mp3_ctl_volume_level(const struct mp3_ctl *c);
int mp3_ctl_volume_available(const struct mp3_ctl *c);
int mp3_ctl_volume_muted(const struct mp3_ctl *c);
/* The label of the place root is in, or NULL. */
const char *mp3_ctl_place_label(const struct mp3_ctl *c, const char *root);

#endif
