/*
 * PocketClock's drawn instruments: the clock faces, the stopwatch's dial,
 * the timer's ring and the alert's pulse.
 *
 * Each is one LVGL object that draws itself, natively and procedurally -
 * lines, arcs, rectangles and the product's own type; no images, no canvas,
 * no buffer of its own - in the active theme's tokens, by name. Where a hand
 * points and how full a ring is are clock_face.c's arithmetic on a reading
 * that is handed in. An object is told what to show (..._set) and repaints
 * only when what it shows has changed, so a face is drawn once a second, not
 * once a refresh, and a stopped stopwatch is not drawn at all.
 *
 * Nothing here reads a clock, steps an engine or decides a time.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETCLOCK_DRAW_H
#define POCKETCLOCK_DRAW_H

#include "clock_engine.h"
#include "clock_face.h"

#include "lvgl.h"

/* ---- a clock face ---- */

lv_obj_t *clock_draw_face_create(lv_obj_t *parent);
/* Show `face` at `wall`. With wall->valid false every face draws the same
 * thing: dashes, and no hand anywhere - never a time the board does not
 * have. note is a line a face may show under the time (the next alarm), or
 * NULL; date is the date in words, or NULL. Both are copied. */
void clock_draw_face_set(lv_obj_t *obj, unsigned face, const struct clock_wall *wall, const char *date,
                         const char *note);
/* What the object last drew: for the tests. */
unsigned clock_draw_face_kind(const lv_obj_t *obj);
bool clock_draw_face_shows_time(const lv_obj_t *obj);

/* ---- the stopwatch's dial ---- */

lv_obj_t *clock_draw_dial_create(lv_obj_t *parent);
/* elapsed_ms is the engine's; laps are its cumulative lap times, marked on
 * the rim. */
void clock_draw_dial_set(lv_obj_t *obj, int64_t elapsed_ms, const int64_t *laps, int lap_count);
int clock_draw_dial_angle(const lv_obj_t *obj);

/* ---- the timer's ring ---- */

lv_obj_t *clock_draw_ring_create(lv_obj_t *parent);
/* How much of duration_ms is left. done marks a countdown that has ended:
 * the ring is drawn whole, in the ok colour. */
void clock_draw_ring_set(lv_obj_t *obj, int64_t remaining_ms, int64_t duration_ms, bool done);
int clock_draw_ring_sweep(const lv_obj_t *obj);

/* ---- the alert's pulse ---- */

lv_obj_t *clock_draw_pulse_create(lv_obj_t *parent);
/* phase 0-999: where the rings are in their outward turn. A fixed phase is
 * a still picture, which is what reduced motion gets. */
void clock_draw_pulse_set(lv_obj_t *obj, int phase);

#endif
