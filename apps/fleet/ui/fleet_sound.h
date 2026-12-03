/*
 * Fleet's sound effects: ten short cues through the foreground effects
 * service (docs/decisions/ADR-014). Fleet never opens an audio device; it
 * names a cue and the service - the one owner of the hardware, with the
 * platform's volume, peak ceiling and route recovery - plays it.
 *
 * Fleet is a turn game, so it does not hold the audio session the way an
 * action game does. The service is started when a cue is asked for and let
 * go a couple of seconds after the last one, so between turns the audio lock
 * is free for whoever wants it. A cue that cannot sound - sound off, the
 * system muted, the audio in use, no service on this build, the start too
 * slow - is dropped, never queued for later and never waited for: nothing
 * here blocks, and the game does not know or care whether it was heard.
 *
 * Everything runs on the LVGL thread from fleet_sound_poll(); there are no
 * threads and no blocking calls.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETFLEET_SOUND_H
#define POCKETFLEET_SOUND_H

#include <stdint.h>
#include <sys/types.h>

enum fleet_cue {
    FLEET_CUE_KEY = 0,      /* a key that starts something */
    FLEET_CUE_INVITE,       /* an invitation has arrived */
    FLEET_CUE_TURN,         /* your turn (multiplayer) */
    FLEET_CUE_AIM,          /* the reticle moved to another square */
    FLEET_CUE_GUN,          /* a shot leaves */
    FLEET_CUE_SPLASH,       /* it found water */
    FLEET_CUE_HIT,
    FLEET_CUE_SUNK,
    FLEET_CUE_WON,
    FLEET_CUE_LOST,
    FLEET_CUE_COUNT
};

#define FLEET_SOUND_QUEUE 6

struct fleet_sound {
    int enabled;                        /* the player's own switch */
    pid_t pid;                          /* the service, or -1 */
    pid_t recovery;                     /* a route recovery in flight, or -1 */
    int fd;
    int ready;                          /* the service said READY */
    int stopping;
    uint64_t started;
    uint64_t deadline;
    uint64_t last_use;                  /* when a cue was last asked for or sent */
    uint64_t retry_after;               /* no new start before this */
    struct {
        uint8_t cue;
        uint64_t due;                   /* not before */
    } queue[FLEET_SOUND_QUEUE];
    int queued;
    /* What was asked for, whether or not it could sound: the game's side of
     * the seam, for the tests (one cue per event, never one per packet). */
    unsigned asked[FLEET_CUE_COUNT];
    unsigned sent;
    unsigned dropped;
    const char *status;
};

void fleet_sound_init(struct fleet_sound *s);
void fleet_sound_set_enabled(struct fleet_sound *s, int on);
/* Ask for a cue now, or delay_ms from now (a shell takes a moment to land).
 * Returns at once in every case. */
void fleet_sound_play(struct fleet_sound *s, enum fleet_cue cue);
void fleet_sound_play_after(struct fleet_sound *s, enum fleet_cue cue, unsigned delay_ms);
/* Every tick. volume is the system's effective volume (0 while muted);
 * in_front is 0 while the lock screen or an alert covers the app. */
void fleet_sound_poll(struct fleet_sound *s, int volume, int in_front);
/* Let the session go now: the app is leaving the front, or closing. */
void fleet_sound_release(struct fleet_sound *s);
void fleet_sound_destroy(struct fleet_sound *s);
/* "SOUND ON", "SOUND OFF", "SYSTEM MUTED", "AUDIO IN USE", "NO SOUND HERE". */
const char *fleet_sound_status(const struct fleet_sound *s, int volume);

#endif
