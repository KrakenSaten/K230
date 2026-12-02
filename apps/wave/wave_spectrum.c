/*
 * Wave's acoustic analyser. See wave_spectrum.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "wave_spectrum.h"

#include <math.h>
#include <string.h>

#define N WAVE_SPECTRUM_FFT
#define PI_F 3.14159265358979323846f

/* The window and the twiddle factors, built on first use. First-party code
 * has no threads, and the helper is one process per listen. */
static float hann[N];
static float tw_re[N / 2];
static float tw_im[N / 2];
static int tables_ready;

static void tables(void)
{
    int i;

    if (tables_ready) {
        return;
    }
    for (i = 0; i < N; i++) {
        hann[i] = 0.5f - 0.5f * cosf(2.0f * PI_F * (float)i / (float)N);
    }
    for (i = 0; i < N / 2; i++) {
        tw_re[i] = cosf(2.0f * PI_F * (float)i / (float)N);
        tw_im[i] = -sinf(2.0f * PI_F * (float)i / (float)N);
    }
    tables_ready = 1;
}

/* In-place radix-2 FFT of N points. */
static void fft(float *re, float *im)
{
    int i;
    int j = 0;
    int len;

    for (i = 1; i < N; i++) {
        int bit = N >> 1;

        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            float t = re[i];

            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (len = 2; len <= N; len <<= 1) {
        int half = len / 2;
        int step = N / len;

        for (i = 0; i < N; i += len) {
            int k;

            for (k = 0; k < half; k++) {
                float wr = tw_re[k * step];
                float wi = tw_im[k * step];
                float xr = re[i + k + half] * wr - im[i + k + half] * wi;
                float xi = re[i + k + half] * wi + im[i + k + half] * wr;

                re[i + k + half] = re[i + k] - xr;
                im[i + k + half] = im[i + k] - xi;
                re[i + k] += xr;
                im[i + k] += xi;
            }
        }
    }
}

void wave_analyser_init(struct wave_analyser *a)
{
    memset(a, 0, sizeof(*a));
}

void wave_analyser_feed(struct wave_analyser *a, const int16_t *samples, size_t n)
{
    size_t i;

    if (n > N) {
        samples += n - N;
        n = N;
    }
    for (i = 0; i < n; i++) {
        a->ring[a->head] = samples[i];
        a->head = (a->head + 1) % N;
    }
    a->filled = a->filled + n > N ? N : a->filled + n;
}

static int db_below(float amplitude)
{
    float db;

    if (amplitude <= 0.0f) {
        return WAVE_SPECTRUM_FLOOR_DB;
    }
    db = -20.0f * log10f(amplitude);
    if (db < 0.0f) {
        return 0;
    }
    return db > (float)WAVE_SPECTRUM_FLOOR_DB ? WAVE_SPECTRUM_FLOOR_DB : (int)(db + 0.5f);
}

static uint8_t level_byte(float amplitude)
{
    float db;
    float v;

    if (amplitude <= 0.0f) {
        return 0;
    }
    db = 20.0f * log10f(amplitude);
    v = (db + (float)WAVE_SPECTRUM_FLOOR_DB) * 255.0f / (float)WAVE_SPECTRUM_FLOOR_DB;
    if (v <= 0.0f) {
        return 0;
    }
    return v >= 255.0f ? 255 : (uint8_t)(v + 0.5f);
}

int wave_spectrum_byte_db(uint8_t level)
{
    return WAVE_SPECTRUM_FLOOR_DB - (int)level * WAVE_SPECTRUM_FLOOR_DB / 255;
}

int wave_analyser_frame(const struct wave_analyser *a, int rate, struct wave_spectrum_frame *out)
{
    float re[N];
    float im[N];
    float mag[N / 2];
    float sum_sq = 0.0f;
    float mean = 0.0f;
    float best = 0.0f;
    int best_k = 0;
    int i;

    if (a->filled < N || rate <= 0) {
        return 0;
    }
    tables();
    memset(out, 0, sizeof(*out));

    /* Oldest first; the microphone's DC offset is taken out so it does not
     * sit in the first band or in the level. */
    for (i = 0; i < N; i++) {
        mean += (float)a->ring[(a->head + (size_t)i) % N];
    }
    mean /= (float)N;
    for (i = 0; i < N; i++) {
        float s = ((float)a->ring[(a->head + (size_t)i) % N] - mean) / 32768.0f;

        sum_sq += s * s;
        re[i] = s * hann[i];
        im[i] = 0.0f;
    }
    fft(re, im);
    /* A full-scale sine reads 1.0: 2/N for the one-sided spectrum, and 2 more
     * for the Hann window's coherent gain of one half. */
    for (i = 0; i < N / 2; i++) {
        mag[i] = hypotf(re[i], im[i]) * 4.0f / (float)N;
    }
    for (i = 2; i < N / 2 - 1; i++) {
        if (mag[i] > best) {
            best = mag[i];
            best_k = i;
        }
    }

    for (i = 0; i < WAVE_SPECTRUM_BINS; i++) {
        float lo = (float)i * (float)WAVE_SPECTRUM_MAX_HZ / (float)WAVE_SPECTRUM_BINS;
        float hi = (float)(i + 1) * (float)WAVE_SPECTRUM_MAX_HZ / (float)WAVE_SPECTRUM_BINS;
        int k0 = (int)ceilf(lo * (float)N / (float)rate);
        int k1 = (int)ceilf(hi * (float)N / (float)rate);
        float m = 0.0f;
        int k;

        if (k0 < 1) {
            k0 = 1;
        }
        if (k1 <= k0) {
            k1 = k0 + 1;
        }
        for (k = k0; k < k1 && k < N / 2; k++) {
            if (mag[k] > m) {
                m = mag[k];
            }
        }
        out->bins[i] = level_byte(m);
    }

    out->rms_db = db_below(sqrtf(sum_sq / (float)N) * 1.41421356f);
    out->peak_db = db_below(best);
    if (best_k > 0 && out->peak_db < WAVE_SPECTRUM_FLOOR_DB) {
        /* Parabolic interpolation over the log magnitudes around the peak. */
        float l = logf(mag[best_k - 1] + 1e-12f);
        float c = logf(mag[best_k] + 1e-12f);
        float r = logf(mag[best_k + 1] + 1e-12f);
        float den = l - 2.0f * c + r;
        float delta = den != 0.0f ? 0.5f * (l - r) / den : 0.0f;

        if (delta < -0.5f || delta > 0.5f) {
            delta = 0.0f;
        }
        out->peak_hz = (int)(((float)best_k + delta) * (float)rate / (float)N + 0.5f);
    }

    /* The newest 20 ms, a (min, max) pair per column. */
    for (i = 0; i < WAVE_SCOPE_COLUMNS; i++) {
        size_t start = a->head + (size_t)N - (size_t)WAVE_SCOPE_COLUMNS * WAVE_SCOPE_DECIMATE +
                       (size_t)i * WAVE_SCOPE_DECIMATE;
        int lo = 32767;
        int hi = -32768;
        int k;

        for (k = 0; k < WAVE_SCOPE_DECIMATE; k++) {
            int s = a->ring[(start + (size_t)k) % N];

            if (s < lo) {
                lo = s;
            }
            if (s > hi) {
                hi = s;
            }
        }
        out->scope[2 * i] = (uint8_t)(128 + lo / 256);
        out->scope[2 * i + 1] = (uint8_t)(128 + hi / 256);
    }
    return 1;
}
