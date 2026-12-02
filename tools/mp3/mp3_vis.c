/*
 * pos-mp3's analyser. See mp3_vis.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "mp3_vis.h"

#include <math.h>
#include <string.h>

#define N MP3_VIS_FFT
#define RATE 48000.0f
#define PI_F 3.14159265358979323846f
#define LO_HZ 50.0f
#define HI_HZ 16000.0f
/* A level byte: 0 is this many dB below the top (or less), 255 the top. */
#define RANGE_DB 60.0f
/* The top of a band's scale, in dB below a full-scale sine after the tilt:
 * loud music's strongest bands sit about here, so they reach the top of the
 * picture without living there. */
#define BAND_TOP_DB (-12.0f)
/* The tilt, about 1 kHz: music falls about 3 dB an octave, so the bass is
 * taken down and the treble up, within limits. Measured on Unit A with
 * mastered MP3s: tilted up from 100 Hz, every band sat in the top third. */
#define TILT_DB_PER_OCTAVE 3.0f
#define TILT_ABOUT_HZ 1000.0f
#define TILT_MIN_DB (-9.0f)
#define TILT_MAX_DB 12.0f

/* The window, the twiddle factors and the band edges, built on first use.
 * The helper is one thread. */
static float hann[N];
static float tw_re[N / 2];
static float tw_im[N / 2];
static int band_lo[MP3_VIS_BANDS];
static int band_hi[MP3_VIS_BANDS]; /* exclusive */
static float band_tilt[MP3_VIS_BANDS];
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
    for (i = 0; i < MP3_VIS_BANDS; i++) {
        float lo = LO_HZ * powf(HI_HZ / LO_HZ, (float)i / (float)MP3_VIS_BANDS);
        float hi = LO_HZ * powf(HI_HZ / LO_HZ, (float)(i + 1) / (float)MP3_VIS_BANDS);
        float mid = sqrtf(lo * hi);
        int a = (int)floorf(lo * (float)N / RATE + 0.5f);
        int b = (int)floorf(hi * (float)N / RATE + 0.5f);

        if (a < 1) {
            a = 1;
        }
        if (b <= a) {
            b = a + 1;
        }
        if (b > N / 2) {
            b = N / 2;
        }
        band_lo[i] = a;
        band_hi[i] = b;
        band_tilt[i] = TILT_DB_PER_OCTAVE * log2f(mid / TILT_ABOUT_HZ);
        band_tilt[i] = band_tilt[i] < TILT_MIN_DB ? TILT_MIN_DB : band_tilt[i] > TILT_MAX_DB ? TILT_MAX_DB : band_tilt[i];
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

static uint8_t level(float db_below_top)
{
    float v = (RANGE_DB + db_below_top) * 255.0f / RANGE_DB;

    return v <= 0.0f ? 0 : v >= 255.0f ? 255 : (uint8_t)(v + 0.5f);
}

static float db_of(float amplitude)
{
    return amplitude > 1e-6f ? 20.0f * log10f(amplitude) : -120.0f;
}

void mp3_vis_init(struct mp3_vis *v)
{
    memset(v, 0, sizeof(*v));
}

void mp3_vis_reset(struct mp3_vis *v)
{
    v->head = 0;
    v->filled = 0;
}

void mp3_vis_feed(struct mp3_vis *v, const int16_t *samples, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        v->ring[v->head] = samples[i];
        v->head = (v->head + 1) % MP3_VIS_RING;
    }
    v->filled = v->filled + n > MP3_VIS_RING ? MP3_VIS_RING : v->filled + n;
}

/* The sample `back` behind the newest one (1 is the newest). */
static int16_t at(const struct mp3_vis *v, size_t back)
{
    return v->ring[(v->head + MP3_VIS_RING - back) % MP3_VIS_RING];
}

void mp3_vis_frame(const struct mp3_vis *v, struct mp3_vis_frame *out)
{
    static float re[N];
    static float im[N];
    size_t delay = MP3_VIS_DELAY;
    size_t start;
    double sum = 0.0;
    int peak = 0;
    int i;
    int trig;

    memset(out->bands, 0, sizeof(out->bands));
    memset(out->scope, 128, sizeof(out->scope));
    out->rms = 0;
    out->peak = 0;
    /* A track's first 80 ms: the newest window there is, behind as far as
     * can be. */
    if (v->filled < (size_t)N) {
        return;
    }
    if (v->filled < delay + (size_t)N) {
        delay = v->filled - (size_t)N;
    }
    tables();
    start = delay + (size_t)N; /* the window is [start .. delay + 1] behind */
    for (i = 0; i < N; i++) {
        int s = at(v, start - (size_t)i);
        int mag = s < 0 ? -s : s;

        re[i] = (float)s / 32768.0f * hann[i];
        im[i] = 0.0f;
        sum += (double)s * (double)s;
        if (mag > peak) {
            peak = mag;
        }
    }
    out->rms = level(db_of((float)sqrt(sum / N) / 32768.0f) + 3.0f);
    out->peak = level(db_of((float)peak / 32768.0f));
    fft(re, im);
    for (i = 0; i < MP3_VIS_BANDS; i++) {
        float best = 0.0f;
        int k;

        for (k = band_lo[i]; k < band_hi[i]; k++) {
            float p = re[k] * re[k] + im[k] * im[k];

            if (p > best) {
                best = p;
            }
        }
        /* |X| * 4 / N is a sine's amplitude under a Hann window. */
        out->bands[i] = level(db_of(sqrtf(best) * 4.0f / (float)N) + band_tilt[i] - BAND_TOP_DB);
    }
    /* The scope: from the first rising zero crossing in the window's first
     * quarter, else from its start. */
    trig = 0;
    for (i = 1; i < N / 4; i++) {
        if (at(v, start - (size_t)(i - 1)) < 0 && at(v, start - (size_t)i) >= 0) {
            trig = i;
            break;
        }
    }
    for (i = 0; i < MP3_VIS_SCOPE; i++) {
        int s = at(v, start - (size_t)(trig + i * MP3_VIS_SCOPE_STEP));
        int b = 128 + s / 256;

        out->scope[i] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
    }
}

void mp3_vis_hex(const struct mp3_vis_frame *f, char *bands_hex, char *scope_hex)
{
    static const char digits[] = "0123456789abcdef";
    int i;

    for (i = 0; i < MP3_VIS_BANDS; i++) {
        bands_hex[2 * i] = digits[f->bands[i] >> 4];
        bands_hex[2 * i + 1] = digits[f->bands[i] & 15];
    }
    bands_hex[2 * MP3_VIS_BANDS] = '\0';
    for (i = 0; i < MP3_VIS_SCOPE; i++) {
        scope_hex[2 * i] = digits[f->scope[i] >> 4];
        scope_hex[2 * i + 1] = digits[f->scope[i] & 15];
    }
    scope_hex[2 * MP3_VIS_SCOPE] = '\0';
}
