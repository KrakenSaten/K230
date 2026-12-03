/*
 * Fleet's colour contract (DS section 63.2): the pairs the boards and the
 * screens actually put on top of each other must stay legible in every
 * display mode.
 *
 * Through v0.5 Fleet composed Design System tokens and this test held every
 * theme to the pairs it chose. Fleet 2.0 has an authored palette of its own -
 * a game's inks (DS 61.1), the same in every theme - so there is one palette
 * to hold, in three modes: Normal as authored, Outdoor lifted, Night dimmed
 * and warmed (pos_fleet_rgb_in). The pairs below are every foreground on
 * every ground that fleet_grid.c, fleet_art.c and the POS_STYLE_FLEET_ roles
 * draw.
 *
 * Night is deliberately below AA (DS 13), so it has its own lower floors.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pos_theme.h"

#include <stdio.h>
#include <string.h>

static int failed;
static int checks;

struct pair {
    const char *what;
    enum pos_fleet_ink fg;
    enum pos_fleet_ink bg;
    double floor_normal;   /* also used for Outdoor */
    double floor_night;
};

static const struct pair pairs[] = {
    /* What is read. */
    { "text on the ground", POS_FLEET_TEXT, POS_FLEET_ABYSS, 7.0, 4.5 },
    { "text on a console plate", POS_FLEET_TEXT, POS_FLEET_PANEL, 7.0, 4.5 },
    { "text on a key", POS_FLEET_TEXT, POS_FLEET_PANEL_HI, 7.0, 4.5 },
    { "text on a chosen key", POS_FLEET_TEXT, POS_FLEET_SONAR_DIM, 4.5, 3.0 },
    { "quiet text and grid captions on the ground", POS_FLEET_TEXT_DIM, POS_FLEET_ABYSS, 4.5, 3.0 },
    { "quiet text on a plate", POS_FLEET_TEXT_DIM, POS_FLEET_PANEL, 4.5, 3.0 },
    { "brass titles on the ground", POS_FLEET_BRASS, POS_FLEET_ABYSS, 7.0, 4.5 },
    { "the ground's ink on the brass key", POS_FLEET_ABYSS, POS_FLEET_BRASS, 7.0, 4.5 },
    { "and on the brass key's foot", POS_FLEET_ABYSS, POS_FLEET_BRASS_LO, 4.5, 2.5 },
    { "the ground's ink on FIRE", POS_FLEET_ABYSS, POS_FLEET_FIRE, 4.5, 3.0 },
    { "and on FIRE's foot", POS_FLEET_ABYSS, POS_FLEET_EMBER, 4.5, 2.5 },
    { "ready and yours, on a plate", POS_FLEET_SONAR, POS_FLEET_PANEL, 7.0, 4.0 },
    { "refused and theirs, on a plate", POS_FLEET_FIRE, POS_FLEET_PANEL, 4.5, 3.0 },
    /* What is seen on a board. */
    { "the reticle on open water", POS_FLEET_SONAR, POS_FLEET_SEA, 7.0, 4.0 },
    { "the reticle on water under the sweep", POS_FLEET_SONAR, POS_FLEET_SEA_LIT, 4.5, 3.0 },
    { "a miss's ring on a spent square", POS_FLEET_FOAM, POS_FLEET_DEEP, 7.0, 4.5 },
    { "a hit on open water", POS_FLEET_FIRE, POS_FLEET_SEA, 4.5, 3.0 },
    { "a hit's heart on the hit", POS_FLEET_FLAME, POS_FLEET_FIRE, 1.5, 1.4 },
    { "a hull's rim on open water", POS_FLEET_STEEL, POS_FLEET_SEA, 4.5, 3.0 },
    { "a hull's rim on its deck", POS_FLEET_STEEL, POS_FLEET_DECK, 3.0, 2.2 },
    { "a wreck's rim on its ground", POS_FLEET_EMBER, POS_FLEET_DEEP, 4.5, 2.5 },
    { "the cross on a wreck", POS_FLEET_FLAME, POS_FLEET_EMBER_DIM, 7.0, 4.5 },
    { "a lost hull's rim on the deep", POS_FLEET_STEEL_LO, POS_FLEET_DEEP, 2.5, 1.8 },
    { "an incoming hit on your deck", POS_FLEET_FIRE, POS_FLEET_DECK, 4.5, 3.0 },
    /* Instrument lines: there to be glanced past, never to carry a state. */
    { "range rings on open water", POS_FLEET_SEA_LINE, POS_FLEET_SEA, 1.5, 1.2 },
    { "a plate's hairline on the ground", POS_FLEET_PANEL_LINE, POS_FLEET_ABYSS, 1.5, 1.2 },
    /* Deliberately near 1: a spent square is told from open water by its
     * ring and its point, and a square by its seam - never by fill alone
     * (DS 2; RGB565 would not hold a finer step anyway). */
    { "open water against a spent square", POS_FLEET_SEA, POS_FLEET_DEEP, 1.02, 1.02 },
};

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    }
}

int main(void)
{
    static const enum pos_mode modes[POS_MODE_COUNT] = {
        POS_MODE_NORMAL, POS_MODE_OUTDOOR, POS_MODE_NIGHT
    };
    double worst[sizeof(pairs) / sizeof(pairs[0])];
    size_t p;
    int m;

    for (p = 0; p < sizeof(pairs) / sizeof(pairs[0]); p++) {
        worst[p] = 1e9;
    }
    for (m = 0; m < POS_MODE_COUNT; m++) {
        char what[160];

        /* Yours and theirs are a hue apart as well as a shape apart. */
        snprintf(what, sizeof(what), "%s: your colour differs from theirs",
                 pos_mode_name(modes[m]));
        check(what, pos_contrast(pos_fleet_rgb_in(POS_FLEET_SONAR, modes[m]),
                                 pos_fleet_rgb_in(POS_FLEET_FIRE, modes[m])) > 1.2 &&
                        pos_fleet_rgb_in(POS_FLEET_SONAR, modes[m]) !=
                            pos_fleet_rgb_in(POS_FLEET_FIRE, modes[m]));
        /* The ground is the panel switched off, in every mode. */
        snprintf(what, sizeof(what), "%s: the ground is black", pos_mode_name(modes[m]));
        check(what, pos_fleet_rgb_in(POS_FLEET_ABYSS, modes[m]) == 0x000000);

        for (p = 0; p < sizeof(pairs) / sizeof(pairs[0]); p++) {
            double ratio = pos_contrast(pos_fleet_rgb_in(pairs[p].fg, modes[m]),
                                        pos_fleet_rgb_in(pairs[p].bg, modes[m]));
            double floor = modes[m] == POS_MODE_NIGHT ? pairs[p].floor_night
                                                      : pairs[p].floor_normal;

            if (ratio < worst[p]) {
                worst[p] = ratio;
            }
            snprintf(what, sizeof(what), "%s: %s is %.2f, needs %.2f", pos_mode_name(modes[m]),
                     pairs[p].what, ratio, floor);
            check(what, ratio >= floor);
        }
    }
    for (p = 0; p < sizeof(pairs) / sizeof(pairs[0]); p++) {
        printf("     worst across the three modes: %-44s %.2f\n", pairs[p].what, worst[p]);
    }
    printf("fleet_theme_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
