/*
 * Radar's colour contract (DS section 64.2): the pairs the scope and the
 * screens actually put on top of each other must stay legible in every
 * display mode.
 *
 * Radar 2.0 has an authored palette of its own - a game's inks (DS 61.1), the
 * same in every theme - so there is one palette to hold, in three modes:
 * Normal as authored, Outdoor lifted, Night dimmed and warmed
 * (pos_radar_rgb_in). The pairs below are every foreground on every ground
 * that radar_scope.c, radar_screens.c and the POS_STYLE_RADAR_ roles draw.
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
    enum pos_radar_ink fg;
    enum pos_radar_ink bg;
    double floor_normal;   /* also used for Outdoor */
    double floor_night;
};

static const struct pair pairs[] = {
    /* What is read. */
    { "text on the ground", POS_RADAR_TEXT, POS_RADAR_BLACK, 7.0, 4.5 },
    { "text on a plate", POS_RADAR_TEXT, POS_RADAR_PANEL, 7.0, 4.5 },
    { "a figure on a plate", POS_RADAR_PHOS_HOT, POS_RADAR_PANEL, 7.0, 4.5 },
    { "captions on a plate", POS_RADAR_TEXT_DIM, POS_RADAR_PANEL, 4.5, 3.0 },
    { "the cardinals on the glass", POS_RADAR_TEXT_DIM, POS_RADAR_BLACK, 4.5, 3.0 },
    { "amber on a plate: armed, worth, a record", POS_RADAR_AMBER, POS_RADAR_PANEL, 7.0, 4.5 },
    { "magenta on a plate: a decoy", POS_RADAR_MAGENTA, POS_RADAR_PANEL, 4.5, 3.0 },
    { "red on a plate: critical", POS_RADAR_RED, POS_RADAR_PANEL, 4.5, 3.0 },
    { "the start key's type on the key", POS_RADAR_PHOS_HOT, POS_RADAR_KEY, 7.0, 4.5 },
    { "the start key's edge on the ground", POS_RADAR_PHOS, POS_RADAR_BLACK, 7.0, 4.5 },
    { "the ground's ink on ENGAGE, armed", POS_RADAR_BLACK, POS_RADAR_AMBER, 7.0, 4.5 },
    { "ENGAGE on a decoy: type on the key", POS_RADAR_PHOS_HOT, POS_RADAR_MAGENTA_DIM, 7.0, 4.5 },
    { "a key not armed: its type", POS_RADAR_PHOS_DIM, POS_RADAR_PANEL, 3.0, 2.0 },
    /* What is seen on the glass. */
    { "a return on the glass", POS_RADAR_PHOS, POS_RADAR_BLACK, 7.0, 4.5 },
    { "a return under the beam's fan", POS_RADAR_PHOS_HOT, POS_RADAR_PHOS_DIM, 3.0, 2.5 },
    { "a decoy on the glass", POS_RADAR_MAGENTA, POS_RADAR_BLACK, 4.5, 3.0 },
    { "a lock, a high-value target", POS_RADAR_AMBER, POS_RADAR_BLACK, 7.0, 4.5 },
    { "a track lost, the alarm", POS_RADAR_RED, POS_RADAR_BLACK, 4.5, 3.0 },
    { "a trail on the glass", POS_RADAR_PHOS_DIM, POS_RADAR_BLACK, 3.0, 2.0 },
    { "a block of integrity held", POS_RADAR_PHOS, POS_RADAR_PANEL, 7.0, 4.5 },
    /* Instrument lines: there to be glanced past, never to carry a state. */
    { "range rings on the glass", POS_RADAR_GRID, POS_RADAR_BLACK, 1.5, 1.2 },
    { "the rim on the glass", POS_RADAR_GRID_HI, POS_RADAR_BLACK, 3.0, 1.8 },
    { "a plate's hairline", POS_RADAR_PANEL_LINE, POS_RADAR_BLACK, 1.5, 1.2 },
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
    /* The four things a contact can be drawn in must stay a hue apart, on
     * top of the shape each already has. */
    static const enum pos_radar_ink said[4] = {
        POS_RADAR_PHOS, POS_RADAR_AMBER, POS_RADAR_MAGENTA, POS_RADAR_RED
    };
    double worst[sizeof(pairs) / sizeof(pairs[0])];
    size_t p;
    int m;
    int i;
    int j;

    for (p = 0; p < sizeof(pairs) / sizeof(pairs[0]); p++) {
        worst[p] = 1e9;
    }
    for (m = 0; m < POS_MODE_COUNT; m++) {
        char what[160];

        snprintf(what, sizeof(what), "%s: the ground is black", pos_mode_name(modes[m]));
        check(what, pos_radar_rgb_in(POS_RADAR_BLACK, modes[m]) == 0x000000);
        for (i = 0; i < 4; i++) {
            for (j = i + 1; j < 4; j++) {
                snprintf(what, sizeof(what), "%s: inks %d and %d are different colours",
                         pos_mode_name(modes[m]), i, j);
                check(what, pos_radar_rgb_in(said[i], modes[m]) != pos_radar_rgb_in(said[j], modes[m]));
            }
        }
        for (p = 0; p < sizeof(pairs) / sizeof(pairs[0]); p++) {
            double ratio = pos_contrast(pos_radar_rgb_in(pairs[p].fg, modes[m]),
                                        pos_radar_rgb_in(pairs[p].bg, modes[m]));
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
    printf("radar_theme_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
