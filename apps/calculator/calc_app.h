/*
 * PocketCalculator's screen, as far as anything outside it may ask.
 *
 * The number on the main line is drawn in the display numerals when it is a
 * plain number that fits them, and by its label's own type otherwise. The
 * label holds the text either way; which of the three drew it is not in
 * LVGL's tree, so tests/calc_app_test.c asks here.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETCALCULATOR_APP_H
#define POCKETCALCULATOR_APP_H

enum calc_app_numerals {
    CALC_NUMERALS_LARGE = 0, /* the 96 px display numerals */
    CALC_NUMERALS_SMALL,     /* the 64 px ones */
    CALC_NUMERALS_TEXT       /* the label's own hero-48: long numbers, exponents, errors */
};

/* How the main line was last drawn. priv is what the app's create() returned. */
int calc_app_numerals(const void *priv);
/* How many calculations the tape holds. */
int calc_app_history_count(const void *priv);

#endif
