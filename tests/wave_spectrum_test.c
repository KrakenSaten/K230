/*
 * Wave's acoustic analyser (apps/wave/wave_spectrum.c) on synthetic samples:
 * a tone is found where it is and as loud as it is, silence is silence, a DC
 * offset is not a tone, the chunking of the input does not matter, and the
 * waveform columns hold what was fed.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "wave_spectrum.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 48000

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    if (ok) {
        printf("ok   %s\n", what);
    } else {
        failed++;
        printf("FAIL %s\n", what);
    }
}

static void tone(int16_t *out, size_t n, double hz, double amplitude, int dc)
{
    size_t i;

    for (i = 0; i < n; i++) {
        out[i] = (int16_t)(dc + amplitude * 32767.0 * sin(2.0 * M_PI * hz * (double)i / RATE));
    }
}

static int loudest(const struct wave_spectrum_frame *f)
{
    int i;
    int best = 0;

    for (i = 1; i < WAVE_SPECTRUM_BINS; i++) {
        if (f->bins[i] > f->bins[best]) {
            best = i;
        }
    }
    return best;
}

int main(void)
{
    static int16_t pcm[4 * WAVE_SPECTRUM_FFT];
    struct wave_analyser a;
    struct wave_analyser b;
    struct wave_spectrum_frame f;
    struct wave_spectrum_frame g;
    size_t i;
    int quiet = 1;

    wave_analyser_init(&a);
    check("no frame before a full window", wave_analyser_frame(&a, RATE, &f) == 0);
    memset(pcm, 0, sizeof(pcm));
    wave_analyser_feed(&a, pcm, WAVE_SPECTRUM_FFT - 1);
    check("nor one sample short of it", wave_analyser_frame(&a, RATE, &f) == 0);
    wave_analyser_feed(&a, pcm, 1);
    check("silence is a frame", wave_analyser_frame(&a, RATE, &f) == 1);
    for (i = 0; i < WAVE_SPECTRUM_BINS; i++) {
        quiet = quiet && f.bins[i] == 0;
    }
    check("of nothing: every band at the floor, no tone, level at the floor",
          quiet && f.peak_hz == 0 && f.peak_db == WAVE_SPECTRUM_FLOOR_DB &&
              f.rms_db == WAVE_SPECTRUM_FLOOR_DB);
    check("and a flat waveform", f.scope[0] == 128 && f.scope[WAVE_SCOPE_BYTES - 1] == 128);

    tone(pcm, 4 * WAVE_SPECTRUM_FFT, 1050.0, 0.5, 0);
    wave_analyser_feed(&a, pcm, 4 * WAVE_SPECTRUM_FFT);
    wave_analyser_frame(&a, RATE, &f);
    check("a 1050 Hz tone is found at 1050 Hz", abs(f.peak_hz - 1050) <= 6);
    check("at half scale it reads 6 dB down, tone and level", abs(f.peak_db - 6) <= 1 &&
                                                                  abs(f.rms_db - 6) <= 1);
    check("its band is the loudest, at the level the byte scale says",
          loudest(&f) == wave_spectrum_bin_of(1050) &&
              abs(wave_spectrum_byte_db(f.bins[loudest(&f)]) - 6) <= 2);
    check("and bands far from it are far below", f.bins[wave_spectrum_bin_of(6000)] < 60 &&
                                                     f.bins[wave_spectrum_bin_of(11000)] < 60);

    tone(pcm, 4 * WAVE_SPECTRUM_FFT, 4937.0, 0.1, 0);
    wave_analyser_feed(&a, pcm, 4 * WAVE_SPECTRUM_FFT);
    wave_analyser_frame(&a, RATE, &f);
    check("a tone between two FFT bins is still placed within 8 Hz", abs(f.peak_hz - 4937) <= 8);
    check("in the Wave band", f.peak_hz >= WAVE_BAND_LO_HZ && f.peak_hz <= WAVE_BAND_HI_HZ);
    check("at a tenth of full scale it reads 20 dB down", abs(f.peak_db - 20) <= 2);

    tone(pcm, 4 * WAVE_SPECTRUM_FFT, 3000.0, 0.05, 9000);
    wave_analyser_feed(&a, pcm, 4 * WAVE_SPECTRUM_FFT);
    wave_analyser_frame(&a, RATE, &f);
    check("a microphone's DC offset is not a tone and not the level",
          abs(f.peak_hz - 3000) <= 8 && loudest(&f) == wave_spectrum_bin_of(3000) && f.rms_db > 20);

    /* The same samples in 20 ms periods, as the helper reads them, and in
     * odd pieces. */
    tone(pcm, 4 * WAVE_SPECTRUM_FFT, 2500.0, 0.3, 0);
    wave_analyser_init(&a);
    wave_analyser_init(&b);
    wave_analyser_feed(&a, pcm, 4 * WAVE_SPECTRUM_FFT);
    for (i = 0; i < 4 * WAVE_SPECTRUM_FFT;) {
        size_t n = i % 3 == 0 ? 960 : 333;

        if (i + n > 4 * WAVE_SPECTRUM_FFT) {
            n = 4 * WAVE_SPECTRUM_FFT - i;
        }
        wave_analyser_feed(&b, pcm + i, n);
        i += n;
    }
    wave_analyser_frame(&a, RATE, &f);
    wave_analyser_frame(&b, RATE, &g);
    check("the chunking of the input does not change the frame", memcmp(&f, &g, sizeof(f)) == 0);

    for (i = 0; i < 4 * WAVE_SPECTRUM_FFT; i++) {
        pcm[i] = (i / 6) % 2 ? 32767 : -32768;
    }
    wave_analyser_feed(&a, pcm, 4 * WAVE_SPECTRUM_FFT);
    wave_analyser_frame(&a, RATE, &f);
    check("the waveform columns hold the extremes that were fed",
          f.scope[0] == 0 && f.scope[1] == 255 && f.scope[WAVE_SCOPE_BYTES - 2] == 0 &&
              f.scope[WAVE_SCOPE_BYTES - 1] == 255);

    check("frequencies map to bands, and not outside the range",
          wave_spectrum_bin_of(0) == 0 && wave_spectrum_bin_of(11999) == WAVE_SPECTRUM_BINS - 1 &&
              wave_spectrum_bin_of(12000) == -1 && wave_spectrum_bin_of(-1) == -1);
    check("the byte scale runs from the floor to full scale",
          wave_spectrum_byte_db(0) == WAVE_SPECTRUM_FLOOR_DB && wave_spectrum_byte_db(255) == 0);

    printf("wave_spectrum_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
