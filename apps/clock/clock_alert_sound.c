/*
 * The sound of an alert. See clock_alert_sound.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "clock_alert_sound.h"

#include "clock_chime.h"
#include "audio_effects/fx_client.h"

#include <string.h>

/* How soon a busy audio is asked for again. An alarm keeps asking; eight
 * seconds, the games' default, is a long time to lie silent after a recorder
 * has stopped. */
#define ALERT_RETRY_MS 1500

static struct {
    struct fx_client fx;
    bool ready;      /* fx is initialised */
    bool ringing;    /* an alert is in hand */
    bool preview;    /* or one turn of a sound is */
    const struct clock_chime *chime;
    int64_t began;   /* when it began, on the caller's clock */
    int64_t last;    /* elapsed at the last poll: notes up to here are sent */
    int volume;      /* what the session in hand was started at */
} s;

static void ensure(void)
{
    if (!s.ready) {
        fx_client_init(&s.fx);
        s.fx.retry_busy_ms = ALERT_RETRY_MS;
        s.ready = true;
    }
}

static void start(const struct clock_chime *chime, int64_t now_ms)
{
    ensure();
    s.chime = chime;
    s.began = now_ms;
    /* Before the beginning, so the note at 0 is the first one due. */
    s.last = -1;
    /* A new alert is a new reason to ask: whatever made the last start wait
     * is not held against this one. */
    s.fx.retry_after = 0;
    s.fx.status = "SOUND ON";
}

void clock_alert_sound_begin(enum clock_alert_kind kind, unsigned sound, int64_t now_ms)
{
    if (s.ringing) {
        return;
    }
    s.ringing = true;
    s.preview = false;
    start(kind == CLOCK_ALERT_TIMER ? clock_chime_timer() : clock_chime_alarm(sound), now_ms);
}

void clock_alert_sound_preview(unsigned sound, int64_t now_ms)
{
    if (s.ringing) {
        return;
    }
    s.preview = true;
    start(clock_chime_alarm(sound), now_ms);
}

void clock_alert_sound_end(void)
{
    if (!s.ringing && !s.preview) {
        return;
    }
    s.ringing = false;
    s.preview = false;
    /* Now, not when the last note has rung out: Stop means stop. */
    fx_client_release(&s.fx);
}

void clock_alert_sound_poll(int64_t now_ms, int volume)
{
    if (!s.ready) {
        return;
    }
    if (s.ringing || s.preview) {
        int64_t elapsed = now_ms - s.began;
        uint8_t due[CLOCK_CHIME_NOTES];
        int n;
        int i;

        if (elapsed < 0) {
            elapsed = 0;
        }
        /* A session opened at one volume plays at that volume. Turned up or
         * down while it rings, it is let go and the next note opens another
         * at the volume the system now has. */
        if (s.fx.pid > 0 && !s.fx.stopping && volume > 0 && volume != s.volume) {
            fx_client_release(&s.fx);
        }
        if (volume > 0) {
            n = clock_chime_due(s.chime, s.last, elapsed, due, CLOCK_CHIME_NOTES);
            for (i = 0; i < n; i++) {
                fx_client_play(&s.fx, due[i]);
            }
        }
        s.last = elapsed;
        if (s.preview && elapsed > s.chime->period_ms) {
            /* One turn. Its last note is left to ring out: the client lets
             * the session go by itself when nothing more is asked of it. */
            s.preview = false;
        }
    }
    if (s.fx.pid <= 0) {
        s.volume = volume;
    }
    fx_client_poll(&s.fx, volume, 1);
}

bool clock_alert_sound_busy(void)
{
    return s.ready && (s.ringing || s.preview || s.fx.pid > 0 || s.fx.recovery > 0);
}

enum clock_sound_state clock_alert_sound_outlook(int volume)
{
    if (!fx_client_available()) {
        return CLOCK_SOUND_UNAVAILABLE;
    }
    return volume <= 0 ? CLOCK_SOUND_MUTED : CLOCK_SOUND_IDLE;
}

enum clock_sound_state clock_alert_sound_state(int volume)
{
    const char *status;

    if (!s.ready || (!s.ringing && !s.preview)) {
        return CLOCK_SOUND_IDLE;
    }
    if (!fx_client_available()) {
        return CLOCK_SOUND_UNAVAILABLE;
    }
    if (volume <= 0) {
        return CLOCK_SOUND_MUTED;
    }
    if (s.fx.pid > 0 && s.fx.ready && !s.fx.stopping) {
        return CLOCK_SOUND_PLAYING;
    }
    /* Not ready: either still starting, or the last start was refused and
     * the client is waiting to ask again. Its last word says which. */
    status = fx_client_status(&s.fx, volume);
    if (s.fx.pid <= 0 && strcmp(status, "AUDIO IN USE") == 0) {
        return CLOCK_SOUND_BUSY;
    }
    if (s.fx.pid <= 0 && strcmp(status, "NO SOUND HERE") == 0) {
        return CLOCK_SOUND_UNAVAILABLE;
    }
    return CLOCK_SOUND_STARTING;
}

const char *clock_alert_sound_text(enum clock_sound_state state)
{
    switch (state) {
    case CLOCK_SOUND_STARTING:
        return "Starting sound";
    case CLOCK_SOUND_PLAYING:
        return "Sounding";
    case CLOCK_SOUND_MUTED:
        return "Muted - no sound";
    case CLOCK_SOUND_BUSY:
        return "Audio in use - no sound";
    case CLOCK_SOUND_UNAVAILABLE:
        return "No sound here - screen only";
    case CLOCK_SOUND_IDLE:
        break;
    }
    return "";
}

void clock_alert_sound_shutdown(void)
{
    if (!s.ready) {
        return;
    }
    s.ringing = false;
    s.preview = false;
    fx_client_destroy(&s.fx);
    s.ready = false;
}

unsigned clock_alert_sound_sent(void)
{
    return s.ready ? s.fx.sent : 0;
}

int clock_alert_sound_pid(void)
{
    return s.ready ? (int)s.fx.pid : -1;
}
