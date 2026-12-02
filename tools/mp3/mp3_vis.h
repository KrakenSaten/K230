/*
 * pos-mp3's analyser: what RetroAmp's visualisations draw, worked out from
 * the samples the decoder produced for the speaker - the music itself, never
 * the microphone and never a made-up signal.
 *
 * It runs inside the helper, the one process that holds the decoded audio:
 * every block on its way to the device is also fed here (before the volume,
 * so the picture does not shrink when the volume is turned down), and `play
 * --vis` prints a frame about thirty times a second (`vis`, mp3_protocol.h).
 * The shell only draws.
 *
 * A frame is taken MP3_VIS_DELAY samples behind the newest one - the device
 * buffer's length - so the picture is of what is being heard, not of what
 * was just queued. It is a Hann-windowed 1024-point FFT folded into
 * MP3_VIS_BANDS bands spaced evenly in pitch from 50 Hz to 16 kHz, each one
 * byte of level tilted 3 dB an octave about 1 kHz (music falls about that
 * much, and a spectrum that only ever moves at the left is no picture); the RMS and
 * the peak of the same window; and MP3_VIS_SCOPE points of waveform that
 * start at a rising zero crossing, so a steady tone stands still.
 *
 * Pure C, no allocation, no state beyond the struct.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETMP3_VIS_H
#define POCKETMP3_VIS_H

#include "mp3_protocol.h"

#include <stddef.h>
#include <stdint.h>

#define MP3_VIS_FFT 1024
#define MP3_VIS_RING 8192
/* The device buffer (pocketaudio's four periods of 960): 80 ms. */
#define MP3_VIS_DELAY 3840
/* Samples between scope points: 96 x 8 = 768 = 16 ms. */
#define MP3_VIS_SCOPE_STEP 8

struct mp3_vis_frame {
    uint8_t bands[MP3_VIS_BANDS];
    uint8_t scope[MP3_VIS_SCOPE]; /* around 128 */
    uint8_t rms;                  /* level bytes, as the bands' without the tilt */
    uint8_t peak;
};

struct mp3_vis {
    int16_t ring[MP3_VIS_RING];
    size_t head;   /* where the next sample goes */
    size_t filled; /* samples held, at most MP3_VIS_RING */
};

void mp3_vis_init(struct mp3_vis *v);
/* Forget what was fed: after a seek, or a pause. */
void mp3_vis_reset(struct mp3_vis *v);
void mp3_vis_feed(struct mp3_vis *v, const int16_t *samples, size_t n);
/* One frame of what is being heard now. Silence until enough has been fed. */
void mp3_vis_frame(const struct mp3_vis *v, struct mp3_vis_frame *out);
/* The frame as the event line's two hex words. bands_hex holds
 * 2 * MP3_VIS_BANDS + 1 bytes, scope_hex 2 * MP3_VIS_SCOPE + 1. */
void mp3_vis_hex(const struct mp3_vis_frame *f, char *bands_hex, char *scope_hex);

#endif
