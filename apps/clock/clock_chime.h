/*
 * What PocketClock's alerts sound like: which notes, when, and how often.
 *
 * Pure. No audio is touched here and no clock is read: a sound is a short
 * pattern of single notes from the shared effects bank
 * (core/audio_effects/effects.h, ids 37-42), repeated at a fixed period, and
 * this file answers one question about it - given how long an alert has been
 * ringing, which notes fall due between two moments. Whoever owns the alert
 * (clock_alert_sound.c) asks that on every poll and hands the answers to the
 * effects service. So the rhythm of an alarm is arithmetic on elapsed time
 * and can be tested without a speaker, and playing it is repetition that
 * somebody is in charge of - it has a beginning and an end - rather than a
 * sound effect left looping.
 *
 * The sounds are original to Doors: four alarm sounds to choose from, and
 * one for a finished timer that is none of them, so the two are told apart
 * with the screen face down.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETCLOCK_CHIME_H
#define POCKETCLOCK_CHIME_H

#include <stdint.h>

#define CLOCK_SOUND_COUNT 4
#define CLOCK_SOUND_DEFAULT 0
/* Notes in one turn of a pattern, at most. */
#define CLOCK_CHIME_NOTES 6

struct clock_chime_note {
    uint16_t at_ms; /* from the start of the turn */
    uint8_t effect; /* the bank's id */
};

struct clock_chime {
    const char *id;     /* stored: "chime", "beacon", "wood", "pulse" */
    const char *name;   /* shown: "Chime" */
    uint16_t period_ms; /* one turn, start to start */
    uint8_t notes;
    struct clock_chime_note note[CLOCK_CHIME_NOTES];
};

/* Alarm sound `sound`, 0 to CLOCK_SOUND_COUNT - 1. Anything else is the
 * default: a stored choice from a newer build is still an alarm that sounds. */
const struct clock_chime *clock_chime_alarm(unsigned sound);
/* What a finished timer plays. */
const struct clock_chime *clock_chime_timer(void);
/* The stored id of a sound, and the sound of a stored id (the default for
 * one that is not known, NULL or empty). */
const char *clock_chime_id(unsigned sound);
unsigned clock_chime_from_id(const char *id);

/* The notes of c that fall due after from_ms and at or before to_ms, counted
 * from the moment the alert began - which is itself a note's time, so pass
 * from_ms < 0 to include it. The pattern repeats for ever. Writes at most
 * max effect ids to out, in order, and returns how many; a span longer than
 * a turn gives one turn's worth, never a burst to catch up with. 0 for no
 * pattern, an empty span, or to_ms before the beginning. */
int clock_chime_due(const struct clock_chime *c, int64_t from_ms, int64_t to_ms, uint8_t *out, int max);

#endif
