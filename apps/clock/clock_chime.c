/*
 * PocketClock's alert sounds. See clock_chime.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "clock_chime.h"

#include "audio_effects/effects.h"

#include <string.h>

/* Every period is under the effects client's idle release (2.5 s), so a
 * ringing alert holds one audio session from its first note to its last
 * rather than opening the device once a turn (tests/clock_chime_test.c). */
static const struct clock_chime alarms[CLOCK_SOUND_COUNT] = {
    /* Two struck notes, a fourth apart, and room to breathe. */
    { "chime", "Chime", 2000, 2,
      { { 0, AUDIO_EFFECT_ALERT_CHIME_LOW }, { 380, AUDIO_EFFECT_ALERT_CHIME_HIGH } } },
    /* The quartz alarm: four quick beeps and a rest. */
    { "beacon", "Beacon", 1200, 4,
      { { 0, AUDIO_EFFECT_ALERT_BEEP }, { 150, AUDIO_EFFECT_ALERT_BEEP },
        { 300, AUDIO_EFFECT_ALERT_BEEP }, { 450, AUDIO_EFFECT_ALERT_BEEP } } },
    /* A wooden bar, low-high-high-low. */
    { "wood", "Wood", 2200, 4,
      { { 0, AUDIO_EFFECT_ALERT_WOOD_LOW }, { 240, AUDIO_EFFECT_ALERT_WOOD_HIGH },
        { 480, AUDIO_EFFECT_ALERT_WOOD_HIGH }, { 840, AUDIO_EFFECT_ALERT_WOOD_LOW } } },
    /* The gentle one: two soft swells. */
    { "pulse", "Pulse", 1800, 2,
      { { 0, AUDIO_EFFECT_ALERT_PULSE }, { 520, AUDIO_EFFECT_ALERT_PULSE } } },
};

/* Three high notes, evenly: unlike any of the alarms. */
static const struct clock_chime timer_done = {
    "timer", "Timer", 2100, 3,
    { { 0, AUDIO_EFFECT_ALERT_CHIME_HIGH }, { 280, AUDIO_EFFECT_ALERT_CHIME_HIGH },
      { 560, AUDIO_EFFECT_ALERT_CHIME_HIGH } },
};

const struct clock_chime *clock_chime_alarm(unsigned sound)
{
    return &alarms[sound < CLOCK_SOUND_COUNT ? sound : CLOCK_SOUND_DEFAULT];
}

const struct clock_chime *clock_chime_timer(void)
{
    return &timer_done;
}

const char *clock_chime_id(unsigned sound)
{
    return clock_chime_alarm(sound)->id;
}

unsigned clock_chime_from_id(const char *id)
{
    unsigned i;

    for (i = 0; id && i < CLOCK_SOUND_COUNT; i++) {
        if (strcmp(id, alarms[i].id) == 0) {
            return i;
        }
    }
    return CLOCK_SOUND_DEFAULT;
}

int clock_chime_due(const struct clock_chime *c, int64_t from_ms, int64_t to_ms, uint8_t *out, int max)
{
    int64_t turn;
    int64_t last_turn;
    int n = 0;

    if (!c || !out || max <= 0 || c->period_ms == 0 || c->notes == 0 || to_ms < 0 || to_ms <= from_ms) {
        return 0;
    }
    /* Late by more than a turn - the process was held up, or the audio has
     * only now come free: start from the turn in hand. Nobody wants the
     * notes they missed played all at once. */
    if (to_ms - from_ms > c->period_ms) {
        from_ms = to_ms - c->period_ms;
    }
    turn = from_ms < 0 ? 0 : from_ms / c->period_ms;
    last_turn = to_ms / c->period_ms;
    for (; turn <= last_turn; turn++) {
        int i;

        for (i = 0; i < c->notes && i < CLOCK_CHIME_NOTES; i++) {
            int64_t at = turn * c->period_ms + c->note[i].at_ms;

            if (at > from_ms && at <= to_ms && n < max) {
                out[n++] = c->note[i].effect;
            }
        }
    }
    return n;
}
