/*
 * What RetroAmp's visualisations move by: the helper's frames of what is
 * being heard (mp3_session.h, `vis`), given the inertia a picture needs.
 *
 * The helper sends a frame about thirty times a second; the screen draws at
 * its own pace. Between the two sits this: bars that rise at once and fall
 * at a steady rate, peak caps that hold and then drop, needles with a VU
 * meter's weight, the waveform with three older ones behind it, and a beat
 * taken from the bass. With no frame - paused, stopped, between tracks -
 * everything falls to rest and `silent` says when it has, so the screen can
 * stop redrawing. Nothing here invents a signal: no frame, no movement.
 *
 * THE FIELD is the MilkDrop-like part: a small 8-bit picture that is fed
 * back into itself through a fixed warp (zoom, turn, swirl), blurred and
 * faded a little every frame, with the waveform and the spectrum drawn into
 * it as light. The screen colours it through a palette and draws it scaled
 * up. It costs one pass over a few tens of thousands of bytes a frame.
 *
 * Pure C, no LVGL, no allocation outside mp3_field_init().
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETMP3_VIZ_H
#define POCKETMP3_VIZ_H

#include "mp3_session.h"

#include <stdint.h>

#define MP3_VIZ_TRAILS 3
/* A peak cap stays this long, then falls. */
#define MP3_VIZ_PEAK_HOLD_S 0.45f

struct mp3_viz {
    float bands[MP3_VIS_BANDS];      /* 0..1, low to high */
    float peaks[MP3_VIS_BANDS];
    float peak_hold[MP3_VIS_BANDS];  /* seconds a cap still holds */
    float peak_fall[MP3_VIS_BANDS];  /* its speed once it falls */
    float wave[MP3_VIS_SCOPE];       /* -1..1 */
    float trail[MP3_VIZ_TRAILS][MP3_VIS_SCOPE]; /* older waveforms, newest first */
    float vu;                        /* the level needle, 0..1 */
    float vu_peak;                   /* the peak needle */
    float level;                     /* overall, smoothed */
    float bass;
    float treble;
    float beat;                      /* 1 at a beat, falling to 0 */
    unsigned beat_count;
    float flux_avg;
    float bass_seen;
    float since_beat;
    unsigned seq;                    /* the last frame taken */
    int have_seq;
    int silent;                      /* everything is at rest */
};

void mp3_viz_init(struct mp3_viz *z);
/* dt seconds have passed. frame is the newest picture and seq its number
 * (mp3_ctl_vis), or NULL when nothing plays. */
void mp3_viz_update(struct mp3_viz *z, const struct mp3_vis_data *frame, unsigned seq, float dt);

/* ---- the field ------------------------------------------------------------- */

enum mp3_field_kind {
    MP3_FIELD_NEBULA,  /* the waveform as a ring, blown outwards */
    MP3_FIELD_TUNNEL,  /* the spectrum on a rim, drawn into a turning tunnel */
    MP3_FIELD_KALEIDO, /* a swirl, mirrored four ways when drawn */
    MP3_FIELD_COUNT
};

#define MP3_FIELD_MAX_PIXELS (320 * 320)

struct mp3_field {
    int w;
    int h;
    enum mp3_field_kind kind;
    uint8_t *cur;
    uint8_t *prev;
    int32_t *map;   /* for each pixel, the one of the last frame it comes from */
    float spin;
};

/* 0, or -1 (no memory, or a size out of range): the field is then empty and
 * every other call is harmless. */
int mp3_field_init(struct mp3_field *f, int w, int h, enum mp3_field_kind kind);
void mp3_field_free(struct mp3_field *f);
/* One frame on. */
void mp3_field_step(struct mp3_field *f, const struct mp3_viz *z, float dt);

#endif
