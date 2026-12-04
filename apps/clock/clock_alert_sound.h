/*
 * The sound of an alert, as a thing somebody is in charge of.
 *
 * An alarm that rings until it is answered is not a sound effect played in a
 * loop. It has an owner - the shell, which owns the alert itself
 * (ui/shell/shell_alarm.c) - a beginning and an end, and in between it has
 * to keep going through whatever happens to the audio: the volume turned
 * down or muted, a recorder or a player holding the device, the service
 * killed, no service on this build at all. This file is that lifecycle and
 * nothing else:
 *
 *   begin    an alert started ringing. From here the pattern's notes
 *            (clock_chime.h) are handed to the effects service as each
 *            falls due, for as long as it takes.
 *   poll     about twenty times a second while anything is in hand. It never
 *            blocks. It is where notes are sent, where a mute, a busy device
 *            or a dead service is noticed, and where a session that was told
 *            to stop is seen to have stopped.
 *   end      the alert was stopped or snoozed. The session is told to go at
 *            once; the next polls see it gone. Nothing plays on.
 *
 * WHAT IT DOES NOT DO. It opens no device: the only owner of the hardware is
 * pos-audio-effects (ADR-014), reached through the shared client
 * (core/audio_effects/fx_client.h), with the platform's volume, peak ceiling
 * and route recovery. It does not take the audio from anyone: while another
 * owner holds it the alert is silent and says so, and it asks again every
 * second and a half, so it is heard soon after the audio comes free. It does
 * not override mute: at volume 0 nothing is started. And it never says an
 * alert is sounding unless the service has said it is ready - see
 * clock_alert_sound_state().
 *
 * No LVGL, no clock: the time is handed in, like everywhere in PocketClock.
 * One alert at a time, like the alert itself.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETCLOCK_ALERT_SOUND_H
#define POCKETCLOCK_ALERT_SOUND_H

#include "clock_alert.h"

#include <stdbool.h>
#include <stdint.h>

enum clock_sound_state {
    CLOCK_SOUND_IDLE = 0,    /* nothing is ringing and nothing is being tried */
    CLOCK_SOUND_STARTING,    /* asked for; the service has not answered yet */
    CLOCK_SOUND_PLAYING,     /* the service is ready and is being sent the notes */
    CLOCK_SOUND_MUTED,       /* the system volume is at 0 or muted: nothing is started */
    CLOCK_SOUND_BUSY,        /* another owner has the audio: silent, asking again */
    CLOCK_SOUND_UNAVAILABLE  /* no effects service here, or it cannot open the device */
};

/* An alert began ringing: alarm sound `sound` (clock_chime.h) for an alarm,
 * the timer's own for a timer. Idempotent while one is ringing. */
void clock_alert_sound_begin(enum clock_alert_kind kind, unsigned sound, int64_t now_ms);
/* One turn of an alarm sound, to hear what it is. An alert that begins
 * replaces it; it does nothing while one is ringing. */
void clock_alert_sound_preview(unsigned sound, int64_t now_ms);
/* The alert, or the preview, is over: stop now. Idempotent. */
void clock_alert_sound_end(void);

/* Call while clock_alert_sound_busy(), every 50 ms or so, with a monotonic
 * time and the system's effective volume (0 while muted). */
void clock_alert_sound_poll(int64_t now_ms, int volume);
/* Whether there is anything to poll for: something ringing or previewing, or
 * a session still on its way out. False means nothing is held - no process,
 * no descriptor, no audio lock. */
bool clock_alert_sound_busy(void);

/* What is true of the sound right now, for the screen to say. PLAYING is
 * reported only once the service has answered READY. */
enum clock_sound_state clock_alert_sound_state(int volume);
/* Whether a ring could sound at all on this build at this volume, without
 * one ringing: UNAVAILABLE, MUTED, or IDLE for "nothing known against it".
 * It cannot promise more - whether the audio is free is only known by
 * asking for it. */
enum clock_sound_state clock_alert_sound_outlook(int volume);
/* A short line for the owner: "Sounding", "Muted - no sound", ... "" for
 * IDLE. */
const char *clock_alert_sound_text(enum clock_sound_state state);

/* Let everything go and wait, briefly, for the service to be gone. For the
 * shell's way out, and the tests. */
void clock_alert_sound_shutdown(void);

/* For the tests: notes handed to the service so far, and its process (or -1). */
unsigned clock_alert_sound_sent(void);
int clock_alert_sound_pid(void);

#endif
