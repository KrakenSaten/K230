/*
 * What RetroAmp's visualisations move by. See mp3_viz.h.
 *
 * The constants of the bars, the caps and the needles are RetroAmp for
 * Android's (ui/vis/Analyzer.kt), so the three players move alike.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "mp3_viz.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265358979323846f
#define ATTACK_PER_S 38.0f
#define FALL_PER_S 1.35f
#define NEEDLE_S 0.11f
#define BEAT_FADE_PER_S 7.0f
#define BEAT_GAP_S 0.18f
/* The bands that are the bass: up to about 150 Hz. */
#define BASS_BANDS 6
#define TREBLE_FROM 22

void mp3_viz_init(struct mp3_viz *z)
{
    memset(z, 0, sizeof(*z));
    z->silent = 1;
    z->since_beat = 1.0f;
}

static float toward(float cur, float target, float rate, float dt)
{
    return cur + (target - cur) * (1.0f - expf(-dt * rate));
}

static void take(struct mp3_viz *z, const struct mp3_vis_data *f)
{
    int k;
    int i;

    for (k = MP3_VIZ_TRAILS - 1; k > 0; k--) {
        memcpy(z->trail[k], z->trail[k - 1], sizeof(z->trail[k]));
    }
    memcpy(z->trail[0], z->wave, sizeof(z->wave));
    for (i = 0; i < MP3_VIS_SCOPE; i++) {
        z->wave[i] = ((float)f->scope[i] - 128.0f) / 128.0f;
    }
}

void mp3_viz_update(struct mp3_viz *z, const struct mp3_vis_data *frame, unsigned seq, float dt)
{
    float attack;
    float fall;
    float bass_now = 0.0f;
    float treble_now = 0.0f;
    float level_now = 0.0f;
    float rest = 0.0f;
    float vu_now = 0.0f;
    float peak_now = 0.0f;
    int i;

    if (dt < 0.0f) {
        dt = 0.0f;
    } else if (dt > 0.25f) {
        dt = 0.25f;
    }
    attack = 1.0f - expf(-dt * ATTACK_PER_S);
    fall = dt * FALL_PER_S;
    if (frame && (!z->have_seq || seq != z->seq)) {
        take(z, frame);
        z->seq = seq;
        z->have_seq = 1;
    } else if (!frame) {
        /* Nothing plays: the beam settles on its line. */
        z->have_seq = 0;
        for (i = 0; i < MP3_VIS_SCOPE; i++) {
            z->wave[i] *= expf(-dt * 9.0f);
        }
    }
    for (i = 0; i < MP3_VIS_BANDS; i++) {
        float v = frame ? (float)frame->bands[i] / 255.0f : 0.0f;
        float cur = z->bands[i];

        cur = v > cur ? cur + (v - cur) * attack : (v > cur - fall ? v : cur - fall);
        z->bands[i] = cur < 0.0f ? 0.0f : cur;
        if (cur >= z->peaks[i]) {
            z->peaks[i] = cur;
            z->peak_hold[i] = MP3_VIZ_PEAK_HOLD_S;
            z->peak_fall[i] = 0.0f;
        } else if (z->peak_hold[i] > 0.0f) {
            z->peak_hold[i] -= dt;
        } else {
            z->peak_fall[i] += dt * 2.6f;
            z->peaks[i] -= z->peak_fall[i] * dt;
            if (z->peaks[i] < cur) {
                z->peaks[i] = cur;
            }
        }
        if (i < BASS_BANDS) {
            bass_now += v / (float)BASS_BANDS;
        } else if (i >= TREBLE_FROM) {
            treble_now += v / (float)(MP3_VIS_BANDS - TREBLE_FROM);
        }
        rest += z->bands[i] + z->peaks[i];
    }
    if (frame) {
        level_now = (float)frame->rms / 255.0f;
        /* The dials read -40 to +3 dB about a 0 VU of -8 dBFS, as the
         * family's do: the level byte is 60 dB wide and 3 dB hot, the peak
         * byte 60 dB wide. */
        vu_now = ((float)frame->rms * 60.0f / 255.0f - 63.0f + 8.0f + 40.0f) / 43.0f;
        peak_now = ((float)frame->peak * 60.0f / 255.0f - 60.0f + 40.0f) / 43.0f;
        vu_now = vu_now < 0.0f ? 0.0f : vu_now > 1.0f ? 1.0f : vu_now;
        peak_now = peak_now < 0.0f ? 0.0f : peak_now > 1.0f ? 1.0f : peak_now;
    }
    z->vu = toward(z->vu, vu_now, 1.0f / NEEDLE_S, dt);
    z->vu_peak = toward(z->vu_peak, peak_now, peak_now > z->vu_peak ? 40.0f : 2.2f, dt);
    z->level = toward(z->level, level_now, 10.0f, dt);
    z->bass = toward(z->bass, bass_now, bass_now > z->bass ? 30.0f : 6.0f, dt);
    z->treble = toward(z->treble, treble_now, 14.0f, dt);

    /* A beat: the bass rising clearly faster than it has been. */
    {
        float flux = bass_now - z->bass_seen;

        if (flux < 0.0f) {
            flux = 0.0f;
        }
        z->bass_seen = bass_now;
        z->flux_avg = toward(z->flux_avg, flux, 2.5f, dt);
        z->since_beat += dt;
        if (frame && flux > z->flux_avg * 1.7f + 0.035f && bass_now > 0.35f && z->since_beat > BEAT_GAP_S) {
            z->beat = 1.0f;
            z->beat_count++;
            z->since_beat = 0.0f;
        } else {
            z->beat *= expf(-dt * BEAT_FADE_PER_S);
        }
    }
    z->silent = !frame && rest < 0.004f && z->vu < 0.004f && z->vu_peak < 0.004f && z->beat < 0.01f;
    if (z->silent) {
        memset(z->wave, 0, sizeof(z->wave));
        memset(z->trail, 0, sizeof(z->trail));
    }
}

/* ---- the field --------------------------------------------------------------- */

static void build_map(struct mp3_field *f)
{
    float cx = (float)(f->w - 1) / 2.0f;
    float cy = (float)(f->h - 1) / 2.0f;
    float span = (float)(f->w < f->h ? f->w : f->h) / 2.0f;
    int x;
    int y;

    for (y = 0; y < f->h; y++) {
        for (x = 0; x < f->w; x++) {
            float dx = (float)x - cx;
            float dy = (float)y - cy;
            float r = hypotf(dx, dy) / span;
            float zoom;
            float turn;
            float sx;
            float sy;
            int ix;
            int iy;

            switch (f->kind) {
            case MP3_FIELD_TUNNEL:
                /* Light falls towards the middle, turning as it goes. */
                zoom = 1.045f + 0.02f * r;
                turn = 0.035f;
                break;
            case MP3_FIELD_KALEIDO:
                zoom = 0.965f;
                turn = 0.05f * sinf(r * 4.2f);
                break;
            default:
                /* Light is blown outwards, faster near the edge. */
                zoom = 0.955f - 0.012f * r;
                turn = -0.012f;
                break;
            }
            sx = cx + (dx * cosf(turn) - dy * sinf(turn)) * zoom;
            sy = cy + (dx * sinf(turn) + dy * cosf(turn)) * zoom;
            ix = (int)lrintf(sx);
            iy = (int)lrintf(sy);
            /* From outside the picture comes darkness: pixel 0 is kept black. */
            f->map[y * f->w + x] = ix < 1 || iy < 1 || ix > f->w - 2 || iy > f->h - 2 ? 0 : iy * f->w + ix;
        }
    }
}

int mp3_field_init(struct mp3_field *f, int w, int h, enum mp3_field_kind kind)
{
    size_t n;

    memset(f, 0, sizeof(*f));
    if (w < 8 || h < 8 || (long)w * h > MP3_FIELD_MAX_PIXELS || kind < 0 || kind >= MP3_FIELD_COUNT) {
        return -1;
    }
    n = (size_t)w * (size_t)h;
    f->cur = calloc(n, 1);
    f->prev = calloc(n, 1);
    f->map = malloc(n * sizeof(*f->map));
    if (!f->cur || !f->prev || !f->map) {
        mp3_field_free(f);
        return -1;
    }
    f->w = w;
    f->h = h;
    f->kind = kind;
    build_map(f);
    return 0;
}

void mp3_field_free(struct mp3_field *f)
{
    free(f->cur);
    free(f->prev);
    free(f->map);
    memset(f, 0, sizeof(*f));
}

static void glow(struct mp3_field *f, int x, int y, int v)
{
    if (x > 0 && y > 0 && x < f->w - 1 && y < f->h - 1) {
        int s = f->cur[y * f->w + x] + v;

        f->cur[y * f->w + x] = (uint8_t)(s > 255 ? 255 : s);
    }
}

static void light_line(struct mp3_field *f, float x0, float y0, float x1, float y1, int v)
{
    float dx = x1 - x0;
    float dy = y1 - y0;
    int steps = (int)(fabsf(dx) > fabsf(dy) ? fabsf(dx) : fabsf(dy)) + 1;
    int i;

    if (steps > 4 * (f->w + f->h)) {
        return;
    }
    for (i = 0; i <= steps; i++) {
        float t = (float)i / (float)steps;

        glow(f, (int)lrintf(x0 + dx * t), (int)lrintf(y0 + dy * t), v);
    }
}

void mp3_field_step(struct mp3_field *f, const struct mp3_viz *z, float dt)
{
    uint8_t *t;
    float cx;
    float cy;
    float span;
    int n;
    int i;
    int fade;
    int light;

    if (!f->cur) {
        return;
    }
    n = f->w * f->h;
    cx = (float)(f->w - 1) / 2.0f;
    cy = (float)(f->h - 1) / 2.0f;
    span = (float)(f->w < f->h ? f->w : f->h) / 2.0f;
    t = f->prev;
    f->prev = f->cur;
    f->cur = t;
    f->prev[0] = 0;
    /* Feed the last frame back through the warp, softened and faded. The
     * map never points at an edge pixel, so the four neighbours exist. */
    fade = f->kind == MP3_FIELD_TUNNEL ? 244 : 247;
    for (i = 0; i < n; i++) {
        int m = f->map[i];

        if (m == 0) {
            f->cur[i] = 0;
        } else {
            const uint8_t *p = f->prev + m;
            int v = (p[0] * 4 + p[-1] + p[1] + p[-f->w] + p[f->w]) >> 3;

            f->cur[i] = (uint8_t)((v * fade) >> 8);
        }
    }
    f->spin += dt * (0.25f + z->level * 0.9f);
    light = 70 + (int)(z->level * 120.0f) + (int)(z->beat * 60.0f);
    if (z->silent) {
        return;
    }
    switch (f->kind) {
    case MP3_FIELD_TUNNEL: {
        /* The spectrum on a rim, twice round: a spoke of light per band. */
        /* Half way between the short side and the long one, so a wide
         * screen is filled and the spokes run off its top and bottom. */
        float rim = (float)(f->w + f->h) / 4.0f * (0.86f + z->beat * 0.06f);

        for (i = 0; i < 2 * MP3_VIS_BANDS; i++) {
            float v = z->bands[i % MP3_VIS_BANDS];
            float a = f->spin * 0.6f + (float)i * PI_F / (float)MP3_VIS_BANDS;
            float r0 = rim * (1.0f - v * 0.45f);

            if (v > 0.04f) {
                light_line(f, cx + cosf(a) * r0, cy + sinf(a) * r0, cx + cosf(a) * rim, cy + sinf(a) * rim,
                           60 + (int)(v * 190.0f));
            }
        }
        break;
    }
    case MP3_FIELD_KALEIDO: {
        /* The waveform through the middle, turning: the mirror makes it a star. */
        float len = span * 0.95f;
        float a = f->spin * 0.8f;
        float ux = cosf(a);
        float uy = sinf(a);
        float px = 0.0f;
        float py = 0.0f;

        for (i = 0; i < MP3_VIS_SCOPE; i++) {
            float along = ((float)i / (float)(MP3_VIS_SCOPE - 1) - 0.5f) * 2.0f * len;
            float off = z->wave[i] * span * (0.35f + z->bass * 0.3f);
            float x = cx + ux * along - uy * off;
            float y = cy + uy * along + ux * off;

            if (i > 0) {
                light_line(f, px, py, x, y, light);
            }
            px = x;
            py = y;
        }
        break;
    }
    default: {
        /* The waveform as a ring that breathes with the bass. */
        float base = span * (0.26f + z->bass * 0.10f + z->beat * 0.05f);
        float px = 0.0f;
        float py = 0.0f;

        for (i = 0; i <= MP3_VIS_SCOPE; i++) {
            int k = i % MP3_VIS_SCOPE;
            /* Tapered to nothing where the ring closes, so it has no seam. */
            float taper = sinf(PI_F * (float)k / (float)MP3_VIS_SCOPE);
            float r = base + z->wave[k] * span * 0.22f * (taper * 3.0f > 1.0f ? 1.0f : taper * 3.0f);
            float a = f->spin * 0.3f + 2.0f * PI_F * (float)k / (float)MP3_VIS_SCOPE;
            float x = cx + cosf(a) * r;
            float y = cy + sinf(a) * r;

            if (i > 0) {
                light_line(f, px, py, x, y, light);
            }
            px = x;
            py = y;
        }
        break;
    }
    }
}
