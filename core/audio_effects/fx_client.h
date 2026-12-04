/*
 * A client for the foreground effects service (docs/decisions/ADR-014) for a
 * game that plays short cues and must not hold the audio while it is quiet.
 *
 * The game names an effect of the shared bank (effects.h) and forgets it.
 * The service - the one owner of the hardware, with the platform's volume,
 * peak ceiling and route recovery - is started when a cue is asked for and
 * let go a couple of seconds after the last one, so between bursts the audio
 * lock is free for whoever wants it. A cue that cannot sound - the game's own
 * switch off, the system muted, the audio in use, no service on this build,
 * the start too slow - is dropped at once, never queued for later and never
 * waited for.
 *
 * Everything runs on the caller's thread from fx_client_poll(): no threads,
 * no blocking calls, no file but the service's own pipe. No LVGL.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef AUDIO_EFFECTS_FX_CLIENT_H
#define AUDIO_EFFECTS_FX_CLIENT_H

#include "effects.h"

#include <stdint.h>
#include <sys/types.h>

#define FX_CLIENT_QUEUE 6

struct fx_client {
    int enabled;                        /* the game's own switch */
    pid_t pid;                          /* the service, or -1 */
    pid_t recovery;                     /* a route recovery in flight, or -1 */
    int fd;
    int ready;                          /* the service said READY */
    int stopping;
    uint64_t started;
    uint64_t deadline;
    uint64_t last_use;                  /* when a cue was last asked for or sent */
    uint64_t retry_after;               /* no new start before this */
    /* How long a busy or failed start is left alone before the next, in ms;
     * 0 for the default, eight seconds, which suits a game's cues. An owner
     * that keeps asking until it is answered - an alarm - sets it shorter,
     * so it is heard soon after whoever had the audio lets it go. Set after
     * fx_client_init(). */
    unsigned retry_busy_ms;
    struct {
        uint8_t effect;                 /* the bank's id */
        uint64_t due;                   /* not before */
    } queue[FX_CLIENT_QUEUE];
    int queued;
    /* What was asked for, whether or not it could sound: the game's side of
     * the seam, for tests. */
    unsigned asked[AUDIO_EFFECT_KINDS];
    unsigned sent;
    unsigned dropped;
    const char *status;
};

/* Whether there is an effects service to start on this build at all. It says
 * nothing about whether the audio is free: that is only known by asking. */
int fx_client_available(void);
void fx_client_init(struct fx_client *s);
void fx_client_set_enabled(struct fx_client *s, int on);
/* Ask for an effect now, or delay_ms from now. Returns at once in every case. */
void fx_client_play(struct fx_client *s, unsigned effect);
void fx_client_play_after(struct fx_client *s, unsigned effect, unsigned delay_ms);
/* Every tick. volume is the system's effective volume (0 while muted);
 * in_front is 0 while the lock screen or an alert covers the app. */
void fx_client_poll(struct fx_client *s, int volume, int in_front);
/* Let the session go now: the app is leaving the front, or closing. */
void fx_client_release(struct fx_client *s);
void fx_client_destroy(struct fx_client *s);
/* "SOUND ON", "SOUND OFF", "SYSTEM MUTED", "AUDIO IN USE", "NO SOUND HERE". */
const char *fx_client_status(const struct fx_client *s, int volume);

#endif
