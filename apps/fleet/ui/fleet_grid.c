/*
 * PocketFleet tactical grid. See fleet_grid.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "fleet_grid.h"

#include "fleet_art.h"
#include "pocketui.h"

#include <stdlib.h>
#include <string.h>

#define CELL_RADIUS 2

/* Motion (DS §12, §63.4): never blocking, and entirely absent when the
 * reduced-motion setting is on. One timer per board on show; each tick moves
 * the sweep, turns the fires over and steps whatever shot is in the air, and
 * invalidates the board and nothing else. 66 ms is fifteen pictures a
 * second; the sweep takes a little under five seconds to come round. */
#define MOTION_PERIOD_MS 66
#define SWEEP_STEP_DEG 5
/* A shot: the ring closes on the square, then the water or the steel answers. */
#define FX_FLIGHT_MS 240
#define FX_IMPACT_MS 620
/* A shot with no answer yet (multiplayer) keeps its ring this long at most. */
#define FX_PENDING_MS 8000
#define FX_MAX 8

enum fx_kind {
    FX_NONE = 0,
    FX_SHOT,        /* flight, then splash or blast as the square turned out */
    FX_BLAST        /* a blast alone: the rest of a ship going down */
};

struct fleet_fx {
    uint8_t kind;
    int8_t row;
    int8_t col;
    uint32_t start;     /* lv_tick; may be a little ahead of now */
};

struct fleet_grid {
    const struct fleet_board *board;
    uint8_t mode;
    int cell_w;
    int cell_h;
    int gutter;
    int8_t cursor_row;
    int8_t cursor_col;
    int8_t preview_row;
    int8_t preview_col;
    uint8_t preview_len;
    uint8_t preview_vertical;
    uint8_t preview_valid;
    uint8_t alert;
    void (*tap)(void *user, int row, int col);
    void *user;
    lv_timer_t *motion;
    uint16_t sweep_deg;
    uint8_t phase;      /* 0-255, round and round: fires, the reticle, the swell */
    struct fleet_fx fx[FX_MAX];
};

/* What a cell should look like. Every value has both a ground and a shape, so
 * the states stay apart without relying on hue (DS §2). */
enum cell_look {
    LOOK_WATER = 0,
    LOOK_MISS,
    LOOK_HIT,
    LOOK_SUNK,
    LOOK_SHIP,
    LOOK_SHIP_HIT,
    LOOK_SHIP_SUNK
};

static struct fleet_grid *state_of(lv_obj_t *grid)
{
    return grid ? lv_obj_get_user_data(grid) : NULL;
}

int fleet_grid_span_for(int cell, int labels)
{
    return (labels ? FLEET_GRID_GUTTER : 0) + FLEET_GRID * cell +
           (FLEET_GRID - 1) * FLEET_GRID_GAP;
}

int fleet_grid_cell_for_span(int span, int labels)
{
    int room = span - (labels ? FLEET_GRID_GUTTER : 0) -
               (FLEET_GRID - 1) * FLEET_GRID_GAP;

    return room > 0 ? room / FLEET_GRID : 0;
}

static int span_w(const struct fleet_grid *g)
{
    return fleet_grid_span_for(g->cell_w, g->gutter != 0);
}

static int span_h(const struct fleet_grid *g)
{
    return fleet_grid_span_for(g->cell_h, g->gutter != 0);
}

/* Everything drawn inside a cell - the ring of a miss, a fire, the reticle's
 * arms - is sized from the shorter side, so a cell that is wider than it is
 * tall carries the same marks rather than stretched ones. */
static int mark_side(const struct fleet_grid *g)
{
    return g->cell_w < g->cell_h ? g->cell_w : g->cell_h;
}

static void cell_area(const struct fleet_grid *g, const lv_area_t *coords, int row, int col,
                      lv_area_t *out)
{
    int32_t x = coords->x1 + g->gutter + col * (g->cell_w + FLEET_GRID_GAP);
    int32_t y = coords->y1 + g->gutter + row * (g->cell_h + FLEET_GRID_GAP);

    out->x1 = x;
    out->y1 = y;
    out->x2 = x + g->cell_w - 1;
    out->y2 = y + g->cell_h - 1;
}

/* A shot still in the air over this square: until it lands the square is
 * drawn as it was, so the picture and the report arrive together. */
static int in_flight(const struct fleet_grid *g, int idx)
{
    int i;

    if (!g->motion) {
        return 0;
    }
    for (i = 0; i < FX_MAX; i++) {
        const struct fleet_fx *fx = &g->fx[i];
        uint32_t age;

        if (fx->kind != FX_SHOT || fleet_index(fx->row, fx->col) != idx) {
            continue;
        }
        age = lv_tick_elaps(fx->start);
        if (age < FX_FLIGHT_MS) {
            return 1;
        }
    }
    return 0;
}

/* Whether any square of a ship has a shot in the air over it: she is not
 * shown as gone until it has landed. */
static int ship_in_flight(const struct fleet_grid *g, uint8_t ship)
{
    int i;

    if (!g->motion) {
        return 0;
    }
    for (i = 0; i < FX_MAX; i++) {
        const struct fleet_fx *fx = &g->fx[i];
        int idx = fleet_index(fx->row, fx->col);

        if (fx->kind == FX_SHOT && idx >= 0 && g->board->ship_at[idx] == ship &&
            lv_tick_elaps(fx->start) < FX_FLIGHT_MS) {
            return 1;
        }
    }
    return 0;
}

static enum cell_look look_of(const struct fleet_grid *g, int idx)
{
    const struct fleet_board *b = g->board;
    uint8_t ship = b->ship_at[idx];
    int shot = b->shot[idx] && !in_flight(g, idx);
    int sunk = ship != FLEET_NO_SHIP && fleet_board_ship_sunk(b, (enum fleet_ship)ship) &&
               !ship_in_flight(g, ship);

    if (g->mode == FLEET_GRID_TARGET) {
        /* Enemy waters: a square says only what a shot at it was told. */
        if (!shot) {
            return LOOK_WATER;
        }
        if (ship == FLEET_NO_SHIP) {
            return LOOK_MISS;
        }
        return sunk ? LOOK_SUNK : LOOK_HIT;
    }
    if (ship == FLEET_NO_SHIP) {
        return shot ? LOOK_MISS : LOOK_WATER;
    }
    if (!shot) {
        return LOOK_SHIP;
    }
    return sunk ? LOOK_SHIP_SUNK : LOOK_SHIP_HIT;
}

static void fill_area(lv_layer_t *layer, const lv_area_t *a, int radius, lv_color_t color,
                      lv_opa_t opa)
{
    lv_draw_rect_dsc_t dsc;

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = radius;
    dsc.bg_color = color;
    dsc.bg_opa = opa;
    lv_draw_rect(layer, &dsc, a);
}

static void outline_area(lv_layer_t *layer, const lv_area_t *a, int radius, lv_color_t color,
                         int width, lv_opa_t opa)
{
    lv_draw_rect_dsc_t dsc;

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = radius;
    dsc.bg_opa = LV_OPA_TRANSP;
    dsc.border_color = color;
    dsc.border_width = width;
    dsc.border_opa = opa;
    lv_draw_rect(layer, &dsc, a);
}

/* The playing area: the hundred squares and their seams, without the gutter. */
static void play_area(const struct fleet_grid *g, const lv_area_t *coords, lv_area_t *out)
{
    out->x1 = coords->x1 + g->gutter;
    out->y1 = coords->y1 + g->gutter;
    out->x2 = out->x1 + FLEET_GRID * g->cell_w + (FLEET_GRID - 1) * FLEET_GRID_GAP - 1;
    out->y2 = out->y1 + FLEET_GRID * g->cell_h + (FLEET_GRID - 1) * FLEET_GRID_GAP - 1;
}

/* How brightly the water of a square is lit, 0-4: the sweep's afterglow on
 * the target board, a slow swell on any board that moves, flat otherwise.
 * Worked out from the square's place alone - never from what is in it. */
static int water_glow(const struct fleet_grid *g, int row, int col)
{
    int glow = 0;

    if (!g->motion) {
        return (row + col) & 1 ? 0 : 1;
    }
    if (g->mode == FLEET_GRID_TARGET) {
        /* The square's centre from the board's, in half cells, against the
         * beam and three bearings behind it: which wedge it lies in is two
         * cross products, and no arctangent. */
        static const int lag[4] = { 0, 14, 30, 50 };
        int32_t dx = (2 * col - (FLEET_GRID - 1)) * g->cell_w;
        int32_t dy = (2 * row - (FLEET_GRID - 1)) * g->cell_h;
        int32_t cross[4];
        int i;

        for (i = 0; i < 4; i++) {
            int16_t a = (int16_t)((g->sweep_deg + 360 - lag[i]) % 360);

            cross[i] = (lv_trigo_cos(a) >> 5) * dy - (lv_trigo_sin(a) >> 5) * dx;
        }
        for (i = 0; i < 3; i++) {
            if (cross[i] <= 0 && cross[i + 1] > 0) {
                glow = 3 - i;
            }
        }
    }
    if (((row * 2 + col + (g->phase >> 3)) % 16) < 2) {
        glow++;
    }
    return glow + ((row + col) & 1 ? 0 : 1) > 4 ? 4 : glow + ((row + col) & 1 ? 0 : 1);
}

static void draw_water(lv_layer_t *layer, const struct fleet_grid *g, const lv_area_t *area,
                       int row, int col, enum cell_look look)
{
    lv_color_t sea = pos_fleet_ink(POS_FLEET_SEA);
    lv_color_t color;

    switch (look) {
    case LOOK_MISS:
        /* Spent: the water goes dark where a shot found nothing. */
        color = pos_fleet_ink(POS_FLEET_DEEP);
        break;
    case LOOK_HIT:
        color = lv_color_mix(pos_fleet_ink(POS_FLEET_EMBER_DIM), sea, 150);
        break;
    case LOOK_SUNK:
    case LOOK_SHIP_SUNK:
        color = lv_color_mix(pos_fleet_ink(POS_FLEET_EMBER_DIM), pos_fleet_ink(POS_FLEET_DEEP), 110);
        break;
    default:
        color = lv_color_mix(pos_fleet_ink(POS_FLEET_SEA_LIT), sea,
                             (lv_opa_t)(water_glow(g, row, col) * 48));
        break;
    }
    fill_area(layer, area, CELL_RADIUS, color, LV_OPA_COVER);
}

/* The squares a ship is known to lie on, as one box - or 0 when what is known
 * of her is not a whole straight hull. On your own boards that is always the
 * whole ship. On the target board it is only ever a ship that has been sunk,
 * and only when the reports leave no doubt which squares were hers
 * (fleet_match.c, build_target): nothing is drawn that a shot was not told. */
static int ship_box(const struct fleet_grid *g, const lv_area_t *coords, uint8_t ship,
                    lv_area_t *box, int *vertical)
{
    int r0 = FLEET_GRID;
    int r1 = -1;
    int c0 = FLEET_GRID;
    int c1 = -1;
    int count = 0;
    int i;
    lv_area_t a;
    lv_area_t b;

    for (i = 0; i < FLEET_CELLS; i++) {
        if (g->board->ship_at[i] == ship) {
            int r = i / FLEET_GRID;
            int c = i % FLEET_GRID;

            count++;
            r0 = LV_MIN(r0, r);
            r1 = LV_MAX(r1, r);
            c0 = LV_MIN(c0, c);
            c1 = LV_MAX(c1, c);
        }
    }
    if (count != fleet_ship_length((enum fleet_ship)ship) ||
        (r0 != r1 && c0 != c1) || (r1 - r0 + 1) * (c1 - c0 + 1) != count) {
        return 0;
    }
    cell_area(g, coords, r0, c0, &a);
    cell_area(g, coords, r1, c1, &b);
    box->x1 = a.x1;
    box->y1 = a.y1;
    box->x2 = b.x2;
    box->y2 = b.y2;
    *vertical = r0 != r1;
    return 1;
}

static void draw_ships(lv_layer_t *layer, const struct fleet_grid *g, const lv_area_t *coords)
{
    int ship;

    for (ship = 0; ship < FLEET_SHIP_COUNT; ship++) {
        const struct fleet_ship_state *s = &g->board->ships[ship];
        int sunk = fleet_board_ship_sunk(g->board, (enum fleet_ship)ship) &&
                   !ship_in_flight(g, (uint8_t)ship);
        enum fleet_art_look look = FLEET_ART_AFLOAT;
        lv_area_t box;
        int vertical = 0;

        if (g->mode == FLEET_GRID_TARGET) {
            if (!sunk) {
                continue;       /* afloat: she is not ours to draw */
            }
            look = FLEET_ART_WRECK;
        } else if (sunk) {
            look = FLEET_ART_LOST;
        } else if (g->mode == FLEET_GRID_DEPLOY && g->preview_len && s->placed &&
                   s->row == g->preview_row && s->col == g->preview_col) {
            look = g->preview_valid ? FLEET_ART_GHOST : FLEET_ART_BAD;
        }
        if (!ship_box(g, coords, (uint8_t)ship, &box, &vertical)) {
            continue;
        }
        fleet_art_ship(layer, &box, (enum fleet_ship)ship, vertical, look, LV_OPA_COVER);
        if (look == FLEET_ART_GHOST || look == FLEET_ART_BAD) {
            lv_area_t out = box;

            out.x1 -= 1;
            out.y1 -= 1;
            out.x2 += 1;
            out.y2 += 1;
            fleet_art_brackets(layer, &out,
                               pos_fleet_ink(look == FLEET_ART_BAD ? POS_FLEET_FIRE : POS_FLEET_SONAR),
                               mark_side(g) / 3, 2);
        }
    }
}

static void draw_mark(lv_layer_t *layer, const struct fleet_grid *g, const lv_area_t *area,
                      enum cell_look look, int idx)
{
    int32_t cx = (area->x1 + area->x2) / 2;
    int32_t cy = (area->y1 + area->y2) / 2;
    int32_t r = mark_side(g) / 2;

    switch (look) {
    case LOOK_MISS:
        fleet_art_miss(layer, cx, cy, r);
        break;
    case LOOK_HIT:
    case LOOK_SHIP_HIT:
        /* Each fire turns over in its own time, so a burning ship flickers
         * rather than pulses. */
        fleet_art_fire(layer, cx, cy, r, g->motion ? (uint8_t)(g->phase * 2 + idx * 37) : -1);
        break;
    case LOOK_SUNK:
    case LOOK_SHIP_SUNK: {
        /* A cross on every square of a ship that is gone: with the wreck
         * drawn under it where her whole hull is known, and by itself where
         * it is not. */
        lv_color_t c = pos_fleet_ink(look == LOOK_SUNK ? POS_FLEET_FLAME : POS_FLEET_EMBER);
        int32_t d = r * 4 / 10;
        int w = r >= 14 ? 2 : 1;

        fleet_art_line(layer, cx - d, cy - d, cx + d, cy + d, w, c, LV_OPA_COVER);
        fleet_art_line(layer, cx + d, cy - d, cx - d, cy + d, w, c, LV_OPA_COVER);
        break;
    }
    default:
        break;
    }
}

static void draw_labels(lv_layer_t *layer, lv_obj_t *obj, const struct fleet_grid *g,
                        const lv_area_t *coords)
{
    lv_draw_label_dsc_t dsc;
    char text[4];
    lv_area_t area;
    int i;

    lv_draw_label_dsc_init(&dsc);
    /* The caption role is on the object, so the font comes from the theme
     * rather than from a font symbol named here (style_lint). */
    dsc.font = lv_obj_get_style_text_font(obj, LV_PART_MAIN);
    dsc.align = LV_TEXT_ALIGN_CENTER;
    dsc.text = text;
    dsc.text_local = 1;
    if (!dsc.font) {
        return;
    }
    for (i = 0; i < FLEET_GRID; i++) {
        /* The aimed square's column and row are named in the sweep's colour:
         * the readout's "F6", found again on the board's own edge. */
        dsc.color = pos_fleet_ink(i == g->cursor_col ? POS_FLEET_SONAR : POS_FLEET_TEXT_DIM);
        text[0] = (char)('A' + i);
        text[1] = '\0';
        cell_area(g, coords, 0, i, &area);
        area.y1 = coords->y1;
        area.y2 = coords->y1 + g->gutter - 4;
        lv_draw_label(layer, &dsc, &area);
    }
    for (i = 0; i < FLEET_GRID; i++) {
        dsc.color = pos_fleet_ink(i == g->cursor_row ? POS_FLEET_SONAR : POS_FLEET_TEXT_DIM);
        if (i == 9) {
            text[0] = '1';
            text[1] = '0';
            text[2] = '\0';
        } else {
            text[0] = (char)('1' + i);
            text[1] = '\0';
        }
        cell_area(g, coords, i, 0, &area);
        area.x1 = coords->x1;
        area.x2 = coords->x1 + g->gutter - 6;
        /* Nudge onto the row's optical centre for the caption line height. */
        area.y1 += (g->cell_h - 16) / 2;
        lv_draw_label(layer, &dsc, &area);
    }
}

/* The instrument under the marks: range rings and the two bearings, and with
 * motion the beam itself. Low and thin: it must never hide a mark. */
static void draw_scope(lv_layer_t *layer, const struct fleet_grid *g, const lv_area_t *play)
{
    lv_color_t line = pos_fleet_ink(POS_FLEET_SEA_LINE);
    int32_t cx = (play->x1 + play->x2 + 1) / 2;
    int32_t cy = (play->y1 + play->y2 + 1) / 2;
    int32_t w = lv_area_get_width(play);
    int32_t h = lv_area_get_height(play);
    int32_t r = LV_MIN(w, h) / 2;

    fleet_art_ring(layer, cx, cy, r - 1, 1, line, LV_OPA_50);
    fleet_art_ring(layer, cx, cy, r * 2 / 3, 1, line, LV_OPA_40);
    fleet_art_ring(layer, cx, cy, r / 3, 1, line, LV_OPA_40);
    if (g->motion) {
        lv_color_t sonar = pos_fleet_ink(POS_FLEET_SONAR);
        int tail;

        /* The beam reaches the board's edge wherever it points, corners
         * included, and stops there: its length is worked out, not clipped. */
        for (tail = 2; tail >= 0; tail--) {
            int16_t a = (int16_t)((g->sweep_deg + 360 - tail * 2) % 360);
            int32_t c = lv_trigo_cos(a);
            int32_t s = lv_trigo_sin(a);
            int32_t ac = LV_ABS(c);
            int32_t as = LV_ABS(s);
            int32_t reach_x = ac > 64 ? (w / 2 - 2) * 32767 / ac : 100000;
            int32_t reach_y = as > 64 ? (h / 2 - 2) * 32767 / as : 100000;
            int32_t reach = LV_MIN(reach_x, reach_y);

            fleet_art_line(layer, cx, cy, cx + ((c * reach) >> LV_TRIGO_SHIFT),
                           cy + ((s * reach) >> LV_TRIGO_SHIFT), 2, sonar,
                           (lv_opa_t)(tail == 0 ? LV_OPA_70 : LV_OPA_30 / tail));
        }
    }
}

static void draw_fx(lv_layer_t *layer, const struct fleet_grid *g, const lv_area_t *coords)
{
    int theirs = g->mode != FLEET_GRID_TARGET;
    int i;

    for (i = 0; i < FX_MAX; i++) {
        const struct fleet_fx *fx = &g->fx[i];
        lv_area_t area;
        uint32_t age;
        int32_t cx;
        int32_t cy;
        int32_t r = mark_side(g) / 2;
        int idx;

        if (!fx->kind) {
            continue;
        }
        age = lv_tick_elaps(fx->start);
        if (age >= 0x80000000u) {
            continue;           /* not started yet */
        }
        idx = fleet_index(fx->row, fx->col);
        cell_area(g, coords, fx->row, fx->col, &area);
        cx = (area.x1 + area.x2) / 2;
        cy = (area.y1 + area.y2) / 2;
        if (fx->kind == FX_BLAST) {
            if (age < FX_IMPACT_MS) {
                fleet_art_blast(layer, cx, cy, r, (int)(age * 1000 / FX_IMPACT_MS));
            }
            continue;
        }
        if (age < FX_FLIGHT_MS) {
            fleet_art_inbound(layer, cx, cy, r, (int)(age * 1000 / FX_FLIGHT_MS), theirs);
        } else if (!g->board->shot[idx]) {
            /* Fired, and no word yet: the ring stays on the square, closing
             * again and again, until the report comes. */
            fleet_art_inbound(layer, cx, cy, r, (int)((age % 900) * 1000 / 900), theirs);
        } else if (age < FX_FLIGHT_MS + FX_IMPACT_MS) {
            int t = (int)((age - FX_FLIGHT_MS) * 1000 / FX_IMPACT_MS);

            if (g->board->ship_at[idx] == FLEET_NO_SHIP) {
                fleet_art_splash(layer, cx, cy, r, t);
            } else {
                fleet_art_blast(layer, cx, cy, r, t);
            }
        }
    }
}

static void grid_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    struct fleet_grid *g = state_of(obj);
    lv_layer_t *layer = lv_event_get_layer(e);
    enum cell_look look[FLEET_CELLS];
    lv_area_t coords;
    lv_area_t play;
    lv_area_t area;
    int row;
    int col;

    if (!g || !g->board || !layer) {
        return;
    }
    lv_obj_get_coords(obj, &coords);
    play_area(g, &coords, &play);
    /* The seams between the squares are the deep under them. */
    fill_area(layer, &play, CELL_RADIUS + 1, pos_fleet_ink(POS_FLEET_DEEP), LV_OPA_COVER);
    for (row = 0; row < FLEET_GRID; row++) {
        for (col = 0; col < FLEET_GRID; col++) {
            int idx = fleet_index(row, col);

            look[idx] = look_of(g, idx);
            cell_area(g, &coords, row, col, &area);
            draw_water(layer, g, &area, row, col, look[idx]);
        }
    }
    if (g->mode == FLEET_GRID_TARGET) {
        draw_scope(layer, g, &play);
    }
    draw_ships(layer, g, &coords);
    for (row = 0; row < FLEET_GRID; row++) {
        for (col = 0; col < FLEET_GRID; col++) {
            int idx = fleet_index(row, col);

            if (look[idx] != LOOK_WATER && look[idx] != LOOK_SHIP) {
                cell_area(g, &coords, row, col, &area);
                draw_mark(layer, g, &area, look[idx], idx);
            }
        }
    }
    if (g->preview_len && g->mode != FLEET_GRID_DEPLOY) {
        lv_color_t color = pos_fleet_ink(g->preview_valid ? POS_FLEET_SONAR : POS_FLEET_FIRE);
        int n;

        for (n = 0; n < g->preview_len; n++) {
            int r = g->preview_row + (g->preview_vertical ? n : 0);
            int c = g->preview_col + (g->preview_vertical ? 0 : n);

            if (!fleet_in_bounds(r, c)) {
                continue;
            }
            cell_area(g, &coords, r, c, &area);
            outline_area(layer, &area, CELL_RADIUS, color, 2, LV_OPA_COVER);
        }
    }
    if (g->cursor_row >= 0) {
        lv_color_t sonar = pos_fleet_ink(POS_FLEET_SONAR);
        int idx = fleet_index(g->cursor_row, g->cursor_col);
        int32_t cx;
        int32_t cy;

        cell_area(g, &coords, g->cursor_row, g->cursor_col, &area);
        cx = (area.x1 + area.x2) / 2;
        cy = (area.y1 + area.y2) / 2;
        /* Two hairlines across the board through the aimed square: the eye
         * finds the row and the column without counting. */
        fleet_art_line(layer, play.x1, cy, area.x1 - 2, cy, 1, sonar, LV_OPA_40);
        fleet_art_line(layer, area.x2 + 2, cy, play.x2, cy, 1, sonar, LV_OPA_40);
        fleet_art_line(layer, cx, play.y1, cx, area.y1 - 2, 1, sonar, LV_OPA_40);
        fleet_art_line(layer, cx, area.y2 + 2, cx, play.y2, 1, sonar, LV_OPA_40);
        fleet_art_reticle(layer, &area, g->motion ? g->phase * 3 : -1, !g->board->shot[idx]);
    }
    if (g->motion) {
        draw_fx(layer, g, &coords);
    }
    /* The frame: quiet, or lit when this is the board the turn is about. */
    area = play;
    area.x1 -= 1;
    area.y1 -= 1;
    area.x2 += 1;
    area.y2 += 1;
    if (g->alert) {
        outline_area(layer, &area, CELL_RADIUS + 2,
                     pos_fleet_ink(g->mode == FLEET_GRID_TARGET ? POS_FLEET_SONAR : POS_FLEET_FIRE),
                     2, LV_OPA_COVER);
    } else {
        outline_area(layer, &area, CELL_RADIUS + 2, pos_fleet_ink(POS_FLEET_SEA_LINE), 1,
                     LV_OPA_70);
    }
    if (g->gutter) {
        draw_labels(layer, obj, g, &coords);
    }
}

static void grid_motion_tick(lv_timer_t *timer)
{
    lv_obj_t *obj = lv_timer_get_user_data(timer);
    struct fleet_grid *g = state_of(obj);
    int i;

    if (!g) {
        return;
    }
    g->sweep_deg = (uint16_t)((g->sweep_deg + SWEEP_STEP_DEG) % 360);
    g->phase = (uint8_t)(g->phase + 3);
    for (i = 0; i < FX_MAX; i++) {
        struct fleet_fx *fx = &g->fx[i];
        uint32_t age;

        if (!fx->kind) {
            continue;
        }
        age = lv_tick_elaps(fx->start);
        if (age >= 0x80000000u) {
            continue;
        }
        if (fx->kind == FX_BLAST ? age >= FX_IMPACT_MS
                                 : (age >= FX_PENDING_MS ||
                                    (age >= FX_FLIGHT_MS + FX_IMPACT_MS && g->board &&
                                     g->board->shot[fleet_index(fx->row, fx->col)]))) {
            fx->kind = FX_NONE;
        }
    }
    /* Only the board is invalidated, never the screen. */
    lv_obj_invalidate(obj);
}

static void grid_click(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    struct fleet_grid *g = state_of(obj);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t point;
    lv_area_t coords;
    int32_t x;
    int32_t y;
    int row;
    int col;

    if (!g || !g->tap || !indev) {
        return;
    }
    lv_indev_get_point(indev, &point);
    lv_obj_get_coords(obj, &coords);
    x = point.x - coords.x1 - g->gutter;
    y = point.y - coords.y1 - g->gutter;
    if (x < 0 || y < 0) {
        return;
    }
    col = (int)(x / (g->cell_w + FLEET_GRID_GAP));
    row = (int)(y / (g->cell_h + FLEET_GRID_GAP));
    if (!fleet_in_bounds(row, col)) {
        return;
    }
    g->tap(g->user, row, col);
}

static void grid_delete(lv_event_t *e)
{
    struct fleet_grid *g = state_of(lv_event_get_target_obj(e));

    if (g && g->motion) {
        lv_timer_delete(g->motion);
    }
    free(g);
}

/* Fallback for when the engine's watch table is full: the shared styles are
 * rewritten in place on a theme change, which does not invalidate a
 * custom-drawn object by itself. */
static void grid_theme_changed(lv_event_t *e)
{
    lv_obj_invalidate(lv_event_get_target_obj(e));
}

lv_obj_t *fleet_grid_create(lv_obj_t *parent, enum fleet_grid_mode mode, int cell, int labels)
{
    lv_obj_t *obj = lv_obj_create(parent);
    struct fleet_grid *g = calloc(1, sizeof(*g));

    if (!g) {
        lv_obj_delete(obj);
        return NULL;
    }
    g->mode = (uint8_t)mode;
    g->cell_w = cell;
    g->cell_h = cell;
    g->gutter = labels ? FLEET_GRID_GUTTER : 0;
    g->cursor_row = -1;
    g->cursor_col = -1;

    lv_obj_remove_style_all(obj);
    /* Only for the caption font the labels are drawn with. */
    pos_style_add(obj, POS_STYLE_CAPTION, 0);
    lv_obj_set_user_data(obj, g);
    lv_obj_set_size(obj, span_w(g), span_h(g));
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(obj, grid_draw, LV_EVENT_DRAW_MAIN, NULL);
    /* A press aims, and so does every moment of a drag: the square under the
     * finger is reported the whole way, so the player lands anywhere on the
     * board and slides to the cell they want, reading its name off the
     * readout beside the board rather than trying to hit a small square
     * exactly. Aim-then-confirm is untouched - none of this commits
     * anything, and FIRE is still the only thing that does.
     *
     * Both events, not just the second: a tap short enough to be pressed and
     * released inside one input read never produces a PRESSING at all, and it
     * still has to aim. */
    lv_obj_add_event_cb(obj, grid_click, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(obj, grid_click, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(obj, grid_delete, LV_EVENT_DELETE, NULL);
    /* The theme engine repaints registered custom-drawn objects itself; it
     * only asks the caller to subscribe when its table is full. */
    if (pos_theme_watch(obj) != 0) {
        lv_obj_add_event_cb(obj, grid_theme_changed,
                            (lv_event_code_t)pos_event_theme_changed(), NULL);
    }
    return obj;
}

int fleet_grid_cell(lv_obj_t *grid)
{
    const struct fleet_grid *g = state_of(grid);

    return g ? g->cell_h : 0;
}

int fleet_grid_cell_rect(lv_obj_t *grid, int row, int col, lv_area_t *out)
{
    struct fleet_grid *g = state_of(grid);
    lv_area_t coords;

    if (!g || !out || !fleet_in_bounds(row, col)) {
        return -1;
    }
    lv_obj_get_coords(grid, &coords);
    cell_area(g, &coords, row, col, out);
    return 0;
}

int fleet_grid_cell_across(lv_obj_t *grid)
{
    struct fleet_grid *g = state_of(grid);

    return g ? g->cell_w : 0;
}

void fleet_grid_set_cell(lv_obj_t *grid, int cell)
{
    fleet_grid_set_cell_size(grid, cell, cell);
}

void fleet_grid_set_cell_size(lv_obj_t *grid, int cell_w, int cell_h)
{
    struct fleet_grid *g = state_of(grid);

    if (!g || cell_w <= 0 || cell_h <= 0 ||
        (cell_w == g->cell_w && cell_h == g->cell_h)) {
        return;
    }
    /* One stored size per axis for the picture and for the hit test:
     * cell_area() and grid_click() both read g->cell_w and g->cell_h, so they
     * cannot fall out of step. */
    g->cell_w = cell_w;
    g->cell_h = cell_h;
    lv_obj_set_size(grid, span_w(g), span_h(g));
    lv_obj_invalidate(grid);
}

void fleet_grid_bind(lv_obj_t *grid, const struct fleet_board *board)
{
    struct fleet_grid *g = state_of(grid);

    if (!g) {
        return;
    }
    g->board = board;
    lv_obj_invalidate(grid);
}

void fleet_grid_set_cursor(lv_obj_t *grid, int row, int col)
{
    struct fleet_grid *g = state_of(grid);

    if (!g) {
        return;
    }
    if (!fleet_in_bounds(row, col)) {
        g->cursor_row = -1;
        g->cursor_col = -1;
    } else {
        g->cursor_row = (int8_t)row;
        g->cursor_col = (int8_t)col;
    }
    lv_obj_invalidate(grid);
}

int fleet_grid_get_cursor(lv_obj_t *grid, int *row, int *col)
{
    struct fleet_grid *g = state_of(grid);

    if (!g || g->cursor_row < 0) {
        return -1;
    }
    if (row) {
        *row = g->cursor_row;
    }
    if (col) {
        *col = g->cursor_col;
    }
    return 0;
}

void fleet_grid_set_preview(lv_obj_t *grid, int row, int col, int length, int vertical,
                            int valid)
{
    struct fleet_grid *g = state_of(grid);

    if (!g) {
        return;
    }
    g->preview_row = (int8_t)row;
    g->preview_col = (int8_t)col;
    g->preview_len = (uint8_t)(length > 0 ? length : 0);
    g->preview_vertical = (uint8_t)(vertical != 0);
    g->preview_valid = (uint8_t)(valid != 0);
    lv_obj_invalidate(grid);
}

void fleet_grid_clear_preview(lv_obj_t *grid)
{
    struct fleet_grid *g = state_of(grid);

    if (g) {
        g->preview_len = 0;
        lv_obj_invalidate(grid);
    }
}

void fleet_grid_set_tap_cb(lv_obj_t *grid, void (*cb)(void *user, int row, int col),
                           void *user)
{
    struct fleet_grid *g = state_of(grid);

    if (g) {
        g->tap = cb;
        g->user = user;
    }
}

void fleet_grid_refresh(lv_obj_t *grid)
{
    if (grid) {
        lv_obj_invalidate(grid);
    }
}

void fleet_grid_set_motion(lv_obj_t *grid, int enabled)
{
    struct fleet_grid *g = state_of(grid);

    if (!g) {
        return;
    }
    if (enabled && !g->motion) {
        g->motion = lv_timer_create(grid_motion_tick, MOTION_PERIOD_MS, grid);
    } else if (!enabled && g->motion) {
        lv_timer_delete(g->motion);
        g->motion = NULL;
        memset(g->fx, 0, sizeof(g->fx));
        lv_obj_invalidate(grid);
    }
}

static void fx_add(struct fleet_grid *g, int row, int col, int kind, uint32_t delay)
{
    int i;
    int slot = 0;
    uint32_t oldest = 0;

    for (i = 0; i < FX_MAX; i++) {
        uint32_t age;

        if (!g->fx[i].kind) {
            slot = i;
            break;
        }
        /* The same square again: the new shot replaces the old picture. */
        if (g->fx[i].row == row && g->fx[i].col == col && kind == FX_SHOT) {
            slot = i;
            break;
        }
        age = lv_tick_elaps(g->fx[i].start);
        if (age >= oldest && age < 0x80000000u) {
            oldest = age;
            slot = i;
        }
    }
    g->fx[slot].kind = (uint8_t)kind;
    g->fx[slot].row = (int8_t)row;
    g->fx[slot].col = (int8_t)col;
    g->fx[slot].start = lv_tick_get() + delay;
}

void fleet_grid_flash(lv_obj_t *grid, int row, int col)
{
    struct fleet_grid *g = state_of(grid);
    int idx = fleet_index(row, col);

    /* Without motion the cell has already changed its mark, which is the
     * whole message; a still frame of an explosion would only be noise. */
    if (!g || !g->motion || !g->board || idx < 0) {
        return;
    }
    fx_add(g, row, col, FX_SHOT, 0);
    if (g->board->shot[idx] && g->board->ship_at[idx] != FLEET_NO_SHIP &&
        fleet_board_ship_sunk(g->board, (enum fleet_ship)g->board->ship_at[idx])) {
        /* A ship going down: the fire runs along what is known of her. */
        uint8_t ship = g->board->ship_at[idx];
        int n = 0;
        int i;

        for (i = 0; i < FLEET_CELLS; i++) {
            if (i != idx && g->board->ship_at[i] == ship && g->board->shot[i]) {
                n++;
                fx_add(g, i / FLEET_GRID, i % FLEET_GRID, FX_BLAST, FX_FLIGHT_MS + (uint32_t)n * 90u);
            }
        }
    }
    lv_obj_invalidate(grid);
}

void fleet_grid_set_alert(lv_obj_t *grid, int on)
{
    struct fleet_grid *g = state_of(grid);

    if (g && g->alert != (uint8_t)(on != 0)) {
        g->alert = (uint8_t)(on != 0);
        lv_obj_invalidate(grid);
    }
}

int fleet_grid_busy(lv_obj_t *grid)
{
    struct fleet_grid *g = state_of(grid);
    int i;

    for (i = 0; g && i < FX_MAX; i++) {
        if (g->fx[i].kind) {
            return 1;
        }
    }
    return 0;
}
