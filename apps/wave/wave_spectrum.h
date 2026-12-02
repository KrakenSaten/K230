/*
 * Wave's acoustic analyser: what the SPECTRUM tab and the signal strip show,
 * computed from the same microphone samples the decoder is fed.
 *
 * It runs inside pos-wave's listen (the one process that holds the
 * microphone), never in the shell: the helper feeds every period it read to
 * the decoder and to this, and prints a frame ten times a second (`spectrum`
 * and `scope` event lines, wave_session.h). So the analyser cannot conflict
 * with reception - it is the same capture - and the shell only draws.
 *
 * A frame is a Hann-windowed 1024-point FFT of the newest samples, folded
 * into WAVE_SPECTRUM_BINS bands of 125 Hz from 0 to 12 kHz (ggwave's audible
 * tones sit at 1875-6328 Hz, WAVE_BAND_*), each as one byte of level; the
 * strongest tone with its frequency interpolated between bins; the RMS level;
 * and the newest 20 ms of waveform as WAVE_SCOPE_COLUMNS min/max pairs.
 *
 * Pure C, no allocation, no state beyond the struct: tests/wave_spectrum_test.c.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETWAVE_SPECTRUM_H
#define POCKETWAVE_SPECTRUM_H

#include <stddef.h>
#include <stdint.h>

#define WAVE_SPECTRUM_FFT 1024
#define WAVE_SPECTRUM_BINS 96
#define WAVE_SPECTRUM_MAX_HZ 12000
/* A level byte: 0 is this many dB below full scale (or less), 255 is 0 dBFS. */
#define WAVE_SPECTRUM_FLOOR_DB 96
/* Waveform columns per frame; each is a (min, max) pair of bytes around 128. */
#define WAVE_SCOPE_COLUMNS 80
#define WAVE_SCOPE_BYTES (2 * WAVE_SCOPE_COLUMNS)
/* Samples per scope column: 80 x 12 = 960 = 20 ms at 48 kHz. */
#define WAVE_SCOPE_DECIMATE 12
/* Where ggwave's audible protocols put their tones (docs/apps/WAVE.md). */
#define WAVE_BAND_LO_HZ 1875
#define WAVE_BAND_HI_HZ 6328

struct wave_spectrum_frame {
    uint8_t bins[WAVE_SPECTRUM_BINS];
    uint8_t scope[WAVE_SCOPE_BYTES];
    int peak_hz;  /* the strongest tone, 0 when the input is silent */
    int peak_db;  /* its level in dB below full scale, 0..WAVE_SPECTRUM_FLOOR_DB */
    int rms_db;   /* the RMS level of the window, likewise */
};

struct wave_analyser {
    int16_t ring[WAVE_SPECTRUM_FFT];
    size_t head;   /* where the next sample goes */
    size_t filled; /* samples held, at most WAVE_SPECTRUM_FFT */
};

void wave_analyser_init(struct wave_analyser *a);
/* Any number of samples; the newest WAVE_SPECTRUM_FFT are kept. */
void wave_analyser_feed(struct wave_analyser *a, const int16_t *samples, size_t n);
/* One frame from what is held, at the given sample rate. 0 until a full
 * window has been fed, 1 with *out filled. */
int wave_analyser_frame(const struct wave_analyser *a, int rate, struct wave_spectrum_frame *out);

/* The band a frequency falls in, or -1 outside 0..WAVE_SPECTRUM_MAX_HZ. Here,
 * not in the .c: the shell draws with it and links no analyser. */
static inline int wave_spectrum_bin_of(int hz)
{
    if (hz < 0 || hz >= WAVE_SPECTRUM_MAX_HZ) {
        return -1;
    }
    return hz * WAVE_SPECTRUM_BINS / WAVE_SPECTRUM_MAX_HZ;
}

/* A level byte as dB below full scale (0..WAVE_SPECTRUM_FLOOR_DB). */
int wave_spectrum_byte_db(uint8_t level);

#endif
