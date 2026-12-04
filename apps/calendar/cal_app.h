/*
 * PocketCalendar's screen, as far as anything outside it may ask.
 *
 * The month's marks - today's disc, the selection's ring - are drawn by the
 * month itself rather than being objects of their own, so there is nothing
 * in LVGL's tree to ask about them. tests/cal_app_test.c asks here instead,
 * and is told what the screen last painted: the same record the drawing
 * reads.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETCALENDAR_APP_H
#define POCKETCALENDAR_APP_H

#include <stdbool.h>

#define CAL_MARK_TODAY 1u    /* the filled disc */
#define CAL_MARK_SELECTED 2u /* the ring */
#define CAL_MARK_OUTSIDE 4u  /* a neighbouring month's day, muted */
#define CAL_MARK_WEEKEND 8u

/* What cell i (0-41, Monday-first) was last painted with. priv is what the
 * app's create() returned. */
unsigned cal_app_cell_marks(const void *priv, int i);
/* Whether the wide shape is the one in force. */
bool cal_app_wide(const void *priv);

#endif
