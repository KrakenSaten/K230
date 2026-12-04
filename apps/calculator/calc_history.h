/*
 * PocketCalculator's history: the last calculations of this opening of the
 * app, so that an earlier result can be read again and used again.
 *
 * Pure, like the engine: no LVGL, no I/O, no clock. It is memory and nothing
 * else - a fixed ring inside the app's own state, so it is bounded by
 * construction, is gone when the app is closed, and is never written
 * anywhere (tests/calculator_lint.sh still fails the build if a file, a
 * socket or a clock appears under apps/calculator). "History" here means the
 * tape of a desk calculator, not a record of the user.
 *
 * Only calculations that came to a number are kept. An error is not a
 * result, and a lone "5 =" is kept like any other: it is what was asked.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETCALCULATOR_HISTORY_H
#define POCKETCALCULATOR_HISTORY_H

#include "calc_engine.h"

/* How many calculations are kept. The oldest is dropped for the newest. */
#define CALC_HISTORY_ITEMS 20

/* The expression of one item, "12 + 3 x 4 =" with the operators as drawn.
 * One longer than this keeps its end - the part nearest the result - behind
 * an ellipsis, cut at a space so it never starts with half a number. */
#define CALC_HISTORY_EXPRESSION_MAX 96

struct calc_history_item {
    char expression[CALC_HISTORY_EXPRESSION_MAX];
    char result[CALC_NUMBER_MAX]; /* as it was shown */
    double value;                 /* at full precision, for calc_recall() */
};

struct calc_history {
    int count;
    int first; /* index of the oldest item in items[] */
    struct calc_history_item items[CALC_HISTORY_ITEMS];
};

void calc_history_init(struct calc_history *h);

/* Keep one calculation. Returns false, and keeps nothing, when result is
 * empty or value is not finite. */
bool calc_history_add(struct calc_history *h, const char *expression, const char *result, double value);

/* How many are kept: 0 to CALC_HISTORY_ITEMS. */
int calc_history_count(const struct calc_history *h);

/* Item i, 0 the oldest and count - 1 the newest. NULL outside that. */
const struct calc_history_item *calc_history_at(const struct calc_history *h, int i);

/* Forget everything. Returns whether there was anything to forget. */
bool calc_history_clear(struct calc_history *h);

#endif
