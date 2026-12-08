/*
 * The DOORS launcher's geometry. See home_layout.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "home_layout.h"

#include <string.h>

/* The top of the header: level with the top of the status cluster (DS §36,
 * POCKETOS_CHROME_CLUSTER_Y), which shares the top edge with it. */
#define HEADER_Y 14
#define CLOCK_H 64              /* the 64 px digits */
#define DATE_Y 82               /* the date's line, portrait */
#define DATE_H 28
#define WALL_Y_PORTRAIT 124
#define WALL_Y_COMPACT 80       /* under the landscape header row */
#define CLOCK_W_COMPACT 124     /* "23:59" in sans 40 semibold */
#define COMPACT_GAP 16
#define BLOCK_GAP 24            /* between the heroes and the doors, landscape */
#define HEADER_CLEAR 16         /* between what the header holds and the status cluster */
#define HEADER_CORNER 30        /* the panel's top corner square in portrait (DS §21.1) */
#define HEADER_CORNER_LANDSCAPE 50
#define BUTTON_Y_COMPACT 6
/* Under the footer: clear of a 30 px rounded corner with 12 px to spare, and
 * the same on a rectangular panel, so the launcher above it does not move
 * with the corners (a larger bench corner pushes it up, footer_pad()). */
#define FOOTER_PAD 42
#define WALL_PAD 28             /* under a wall that ends the page */

static int32_t max32(int32_t a, int32_t b)
{
    return a > b ? a : b;
}

static int32_t min32(int32_t a, int32_t b)
{
    return a < b ? a : b;
}

static struct home_rect rect(int32_t x, int32_t y, int32_t w, int32_t h)
{
    struct home_rect r = { x, y, w, h };

    return r;
}

static int32_t footer_pad(const struct home_layout_in *in)
{
    return max32(FOOTER_PAD, in->inset_bottom + 12);
}

/* Under a wall that ends the page, whose doors start at x: WALL_PAD, or -
 * when they start inside the bottom corner's square (the inset is as wide as
 * it is tall) - clear of the corner as the footer is. */
static int32_t wall_pad(int32_t x, int32_t inset_bottom)
{
    return x >= inset_bottom + 12 ? WALL_PAD : max32(WALL_PAD, inset_bottom + 12);
}

/* How many tiles w wide fit across `room`, at most `most`, at least one. */
static int columns(int32_t room, int32_t w, int most)
{
    int n = (int)((room + HOME_GAP) / (w + HOME_GAP));

    return n > most ? most : n < 1 ? 1 : n;
}

static int32_t span(int cols, int32_t w)
{
    return cols * w + (cols - 1) * HOME_GAP;
}

/* The cells of group g start here in out->cell. */
static int first_cell(const struct home_layout_in *in, int g)
{
    int k;
    int n = 0;

    for (k = 0; k < g; k++) {
        n += in->count[k];
    }
    return n;
}

/* Group g's tiles from (x, y), cols across, each w wide; its box into
 * out->panel[g]. Returns the y under its last row. */
static int32_t place_group(const struct home_layout_in *in, struct home_layout *out, int g, int cols, int32_t w,
                           int32_t x, int32_t y)
{
    int n = in->count[g];
    int first = first_cell(in, g);
    int rows = (n + cols - 1) / cols;
    int i;

    for (i = 0; i < n; i++) {
        out->cell[first + i] = rect(x + (i % cols) * (w + HOME_GAP), y + (i / cols) * (HOME_TILE_H + HOME_GAP), w,
                                    HOME_TILE_H);
    }
    out->panel[g] = rect(x, y, span(n < cols ? n : cols, w), rows * HOME_TILE_H + (rows - 1) * HOME_GAP);
    return y + out->panel[g].h;
}

/* The k-th group drawn, or -1 past the last. */
static int drawn(const struct home_layout_in *in, int k)
{
    if (in->norder) {
        return k < in->norder && in->order[k] < in->ngroups ? in->order[k] : -1;
    }
    return k < in->ngroups ? k : -1;
}

/* Where what the header holds must end: the content's right margin, or the
 * status cluster's left when the cluster shares rows y .. y+h with it. */
static int32_t header_right(const struct home_layout_in *in, int32_t right, int32_t y, int32_t h)
{
    const struct home_rect *k = &in->keepout;

    if (k->w > 0 && k->h > 0 && k->y < y + h && y < k->y + k->h && k->x - HEADER_CLEAR < right) {
        right = k->x - HEADER_CLEAR;
    }
    return right;
}

/* Where the time starts: the wall's left edge, or - when a header at row y
 * would begin inside the top corner's square - to the right of it. The
 * square is taken as HEADER_CORNER at least, the panel's own (DS §21.1), so
 * the header is in the same place on a rectangular panel and does not move
 * with the corners, as the footer does not (FOOTER_PAD); a larger bench
 * corner pushes it further. */
static int32_t header_left(const struct home_layout_in *in, int32_t x0, int32_t y)
{
    int32_t corner = max32(in->inset_top, HEADER_CORNER);

    return (y < corner && x0 < corner) ? corner : x0;
}

/* Stacked: the heroes, then each group under its caption. The header is the
 * tall one unless `compact`. */
static void stacked(const struct home_layout_in *in, struct home_layout *out, bool compact)
{
    int32_t m = HOME_MARGIN;
    int32_t room = in->width - 2 * m;
    int cols = columns(room, HOME_TILE_W, HOME_TILE_COLUMNS);
    int hcols = columns(room, HOME_HERO_W, HOME_HERO_COLUMNS);
    int32_t wall = max32(span(cols, HOME_TILE_W), span(hcols, HOME_HERO_W));
    int32_t x0 = (in->width - wall) / 2;
    int32_t y;
    int32_t end;
    int32_t by;
    int32_t bw;
    int32_t hx;
    bool placed = false;
    int k;
    int g;

    if (compact) {
        int32_t right = header_right(in, x0 + wall, BUTTON_Y_COMPACT, HOME_BUTTON_H_COMPACT);

        hx = header_left(in, x0, BUTTON_Y_COMPACT);
        out->header = rect(hx, BUTTON_Y_COMPACT, CLOCK_W_COMPACT, HOME_BUTTON_H_COMPACT);
        out->date = rect(hx + CLOCK_W_COMPACT + COMPACT_GAP, BUTTON_Y_COMPACT,
                         max32(right - (hx + CLOCK_W_COMPACT + COMPACT_GAP), 0), HOME_BUTTON_H_COMPACT);
        y = WALL_Y_COMPACT;
    } else {
        /* The date under the time, on the time's left edge. */
        hx = header_left(in, x0, HEADER_Y);
        out->header = rect(hx, HEADER_Y, max32(header_right(in, x0 + wall, HEADER_Y, CLOCK_H) - hx, 0), CLOCK_H);
        out->date = rect(hx, DATE_Y, wall - (hx - x0), DATE_H);
        y = WALL_Y_PORTRAIT;
    }
    end = y;
    for (k = 0; (g = drawn(in, k)) >= 0; k++) {
        bool hero = in->hero == g + 1;

        if (!in->count[g]) {
            continue;
        }
        if (placed) {
            y = end + HOME_GROUP_GAP;
        }
        placed = true;
        if (!hero) {
            out->caption[g] = rect(x0, y, wall, HOME_CAPTION_H);
            y += HOME_CAPTION_H;
        }
        end = hero ? place_group(in, out, g, hcols, HOME_HERO_W, x0 + (wall - span(hcols, HOME_HERO_W)) / 2, y)
                   : place_group(in, out, g, cols, HOME_TILE_W, x0 + (wall - span(cols, HOME_TILE_W)) / 2, y);
        y = end;
    }
    by = max32(in->height - footer_pad(in) - HOME_BUTTON_H, end + 16);
    bw = (wall - HOME_GAP) / 2;
    out->lock_button = rect(x0, by, bw, HOME_BUTTON_H);
    out->controls_button = rect(x0 + wall - bw, by, bw, HOME_BUTTON_H);
    out->content_h = max32(in->height, by + HOME_BUTTON_H + footer_pad(in));
    out->compact = compact;
}

/* Side by side: one header row; the heroes at the left, the other groups in
 * rows at the right. False when the content area is too narrow for both
 * blocks, and nothing is placed. */
static bool side_by_side(const struct home_layout_in *in, struct home_layout *out)
{
    int32_t left = 0;
    int32_t right = 0;
    int32_t total;
    int32_t x0;
    int32_t xr;
    int32_t y;
    int32_t end = WALL_Y_COMPACT;
    int32_t bx;
    int32_t hx;
    int k;
    int g;

    for (k = 0; (g = drawn(in, k)) >= 0; k++) {
        if (!in->count[g]) {
            continue;
        }
        if (in->hero == g + 1) {
            left = span(HOME_HERO_COLUMNS, HOME_HERO_W);
        } else {
            right = span(HOME_TILE_COLUMNS, HOME_TILE_W);
        }
    }
    total = left + right + (left && right ? BLOCK_GAP : 0);
    if (total > in->width - 2 * HOME_MARGIN) {
        return false;
    }
    x0 = (in->width - total) / 2;
    xr = x0 + (left ? left + BLOCK_GAP : 0);
    y = WALL_Y_COMPACT;
    for (k = 0; (g = drawn(in, k)) >= 0; k++) {
        if (!in->count[g]) {
            continue;
        }
        if (in->hero == g + 1) {
            end = max32(end, place_group(in, out, g, HOME_HERO_COLUMNS, HOME_HERO_W, x0, WALL_Y_COMPACT));
        } else {
            y = place_group(in, out, g, HOME_TILE_COLUMNS, HOME_TILE_W, xr, y);
            end = max32(end, y);
            y += HOME_GAP;
        }
    }
    /* The header row: the time and the date from the wall's left edge, the
     * two buttons ending at its right edge or at the status cluster. */
    bx = header_right(in, x0 + total, BUTTON_Y_COMPACT, HOME_BUTTON_H_COMPACT);
    out->controls_button = rect(bx - HOME_BUTTON_W_COMPACT, BUTTON_Y_COMPACT, HOME_BUTTON_W_COMPACT,
                                HOME_BUTTON_H_COMPACT);
    out->lock_button = rect(out->controls_button.x - HOME_GAP - HOME_BUTTON_W_COMPACT, BUTTON_Y_COMPACT,
                            HOME_BUTTON_W_COMPACT, HOME_BUTTON_H_COMPACT);
    hx = header_left(in, x0, BUTTON_Y_COMPACT);
    out->header = rect(hx, BUTTON_Y_COMPACT, CLOCK_W_COMPACT, HOME_BUTTON_H_COMPACT);
    out->date = rect(hx + CLOCK_W_COMPACT + COMPACT_GAP, BUTTON_Y_COMPACT,
                     max32(out->lock_button.x - COMPACT_GAP - (hx + CLOCK_W_COMPACT + COMPACT_GAP), 0),
                     HOME_BUTTON_H_COMPACT);
    out->content_h = max32(in->height, end + wall_pad(x0, in->inset_bottom));
    out->compact = true;
    return true;
}

/* ---- the doorway (DS §69.13) ------------------------------------------------ *
 *
 * The same tiles, parted so the photograph behind the launcher is seen
 * through an opening, and the time stands in the opening.
 *
 *   portrait   Lock and Controls in a row at the top, beside the status
 *              cluster; the first group drawn (the heroes); the opening,
 *              the whole width; the other groups to the foot. On the panel
 *              the opening is over the photograph's lake.
 *   landscape  Lock and Controls in the same row; the heroes at the left
 *              edge, the other groups at the right edge, and the opening
 *              between them from top to bottom, where the photograph's
 *              doorway is.
 *
 * No captions: the opening is the room they took. False, with nothing
 * placed, when the opening would be smaller than HOME_WINDOW_MIN_*.
 */
#define DOORWAY_MARGIN_SIDE 12  /* landscape: the leaves out to the edges, the opening as wide as it can be */
#define DOORWAY_FOOT 32         /* under the last row: the floor; the bottom corners' 30 px square and the
                                 * line outside a door's frame clear of it */
#define DOORWAY_CLOCK_GAP 8     /* between the time and the date */
#define DOORWAY_DATE_H2 60      /* the date on two lines */
#define DOORWAY_CLOCK_H_COMPACT 48
#define DOORWAY_CLOCK_Y_COMPACT 138 /* the time in a narrow opening: over the photograph's mountains */

static int32_t rows_h(int n, int cols)
{
    int rows = (n + cols - 1) / cols;

    return rows * HOME_TILE_H + (rows - 1) * HOME_GAP;
}

/* Lock and Controls from the left edge, clear of the top corner's square:
 * the panel's own at least (DS §21.1: 30 px in portrait, 50 in landscape),
 * so they are in the same place on a rectangular panel (header_left). */
static bool doorway_buttons(const struct home_layout_in *in, struct home_layout *out)
{
    int32_t corner = max32(in->inset_top, in->landscape ? HEADER_CORNER_LANDSCAPE : HEADER_CORNER);
    int32_t x = max32(HOME_MARGIN, corner);
    int32_t right = header_right(in, in->width - HOME_MARGIN, BUTTON_Y_COMPACT, HOME_BUTTON_H_COMPACT);

    out->lock_button = rect(x, BUTTON_Y_COMPACT, HOME_BUTTON_W_COMPACT, HOME_BUTTON_H_COMPACT);
    out->controls_button = rect(x + HOME_BUTTON_W_COMPACT + HOME_GAP, BUTTON_Y_COMPACT, HOME_BUTTON_W_COMPACT,
                                HOME_BUTTON_H_COMPACT);
    return out->controls_button.x + out->controls_button.w <= right;
}

static bool doorway_stacked(const struct home_layout_in *in, struct home_layout *out)
{
    int32_t room = in->width - 2 * HOME_MARGIN;
    int cols = columns(room, HOME_TILE_W, HOME_TILE_COLUMNS);
    int hcols = columns(room, HOME_HERO_W, HOME_HERO_COLUMNS);
    int32_t wall = max32(span(cols, HOME_TILE_W), span(hcols, HOME_HERO_W));
    int32_t x0 = (in->width - wall) / 2;
    int32_t foot = max32(DOORWAY_FOOT, in->inset_bottom);
    int32_t below = 0;
    int32_t y = WALL_Y_COMPACT;
    int32_t top;
    int32_t wh;
    int first = -1;
    int k;
    int g;

    for (k = 0; (g = drawn(in, k)) >= 0; k++) {
        bool hero = in->hero == g + 1;

        if (!in->count[g]) {
            continue;
        }
        if (first < 0) {
            first = g;
            y += rows_h(in->count[g], hero ? hcols : cols);
        } else {
            below += (below ? HOME_GAP : 0) + rows_h(in->count[g], hero ? hcols : cols);
        }
    }
    if (first < 0 || !below) {
        return false;
    }
    top = y;
    wh = in->height - foot - below - top;
    if (wh < HOME_WINDOW_MIN_H || !doorway_buttons(in, out)) {
        return false;
    }
    y = WALL_Y_COMPACT;
    for (k = 0; (g = drawn(in, k)) >= 0; k++) {
        bool hero = in->hero == g + 1;
        int c = hero ? hcols : cols;
        int32_t w = hero ? HOME_HERO_W : HOME_TILE_W;

        if (!in->count[g]) {
            continue;
        }
        y = place_group(in, out, g, c, w, x0 + (wall - span(c, w)) / 2, y);
        y += g == first ? wh : HOME_GAP;
    }
    out->window = rect(0, top, in->width, wh);
    y = top + (wh - (CLOCK_H + DOORWAY_CLOCK_GAP + DATE_H)) / 2;
    out->header = rect(x0, y, wall, CLOCK_H);
    out->date = rect(x0, y + CLOCK_H + DOORWAY_CLOCK_GAP, wall, DATE_H);
    out->centred = true;
    out->date_lines = 1;
    out->content_h = in->height;
    out->compact = false;
    return true;
}

static bool doorway_side_by_side(const struct home_layout_in *in, struct home_layout *out)
{
    int32_t left = span(HOME_HERO_COLUMNS, HOME_HERO_W);
    int32_t right = span(HOME_TILE_COLUMNS, HOME_TILE_W);
    int32_t xr = in->width - DOORWAY_MARGIN_SIDE - right;
    int32_t ww = xr - (DOORWAY_MARGIN_SIDE + left);
    int32_t end = WALL_Y_COMPACT;
    int32_t y = WALL_Y_COMPACT;
    bool heroes = false;
    bool doors = false;
    int k;
    int g;

    for (k = 0; (g = drawn(in, k)) >= 0; k++) {
        if (in->count[g]) {
            if (in->hero == g + 1) {
                heroes = true;
            } else {
                doors = true;
            }
        }
    }
    if (!heroes || !doors || ww < HOME_WINDOW_MIN_W || !doorway_buttons(in, out)) {
        return false;
    }
    for (k = 0; (g = drawn(in, k)) >= 0; k++) {
        if (!in->count[g]) {
            continue;
        }
        if (in->hero == g + 1) {
            end = max32(end, place_group(in, out, g, HOME_HERO_COLUMNS, HOME_HERO_W, DOORWAY_MARGIN_SIDE, WALL_Y_COMPACT));
        } else {
            y = place_group(in, out, g, HOME_TILE_COLUMNS, HOME_TILE_W, xr, y);
            end = max32(end, y);
            y += HOME_GAP;
        }
    }
    if (end + max32(DOORWAY_FOOT, 0) > in->height) {
        return false;
    }
    out->window = rect(DOORWAY_MARGIN_SIDE + left, 0, ww, in->height);
    out->header = rect(out->window.x, DOORWAY_CLOCK_Y_COMPACT, ww, DOORWAY_CLOCK_H_COMPACT);
    out->date = rect(out->window.x + 4, DOORWAY_CLOCK_Y_COMPACT + DOORWAY_CLOCK_H_COMPACT + DOORWAY_CLOCK_GAP, ww - 8,
                     DOORWAY_DATE_H2);
    out->centred = true;
    out->date_lines = 2;
    out->content_h = in->height;
    out->compact = true;
    return true;
}

static void blank(struct home_layout *out, int total)
{
    memset(out, 0, sizeof(*out));
    out->cell_w = HOME_TILE_W;
    out->napps = (uint16_t)total;
}

int home_layout_compute(const struct home_layout_in *in, struct home_layout *out)
{
    int total = 0;
    int g;

    if (!in || !out || in->ngroups > HOME_MAX_GROUPS || in->norder > HOME_MAX_GROUPS ||
        in->width < HOME_TILE_W + 2 * HOME_MARGIN || in->height < HOME_TILE_H) {
        return -1;
    }
    for (g = 0; g < in->ngroups; g++) {
        total += in->count[g];
    }
    if (total > HOME_MAX_APPS) {
        return -1;
    }
    blank(out, total);
    if (in->doorway) {
        if (in->landscape ? doorway_side_by_side(in, out) : doorway_stacked(in, out)) {
            return 0;
        }
        blank(out, total);
    }
    if (!in->landscape) {
        stacked(in, out, false);
    } else if (!side_by_side(in, out)) {
        blank(out, total);
        stacked(in, out, true);
    }
    return 0;
}

/* ---- the groups ------------------------------------------------------------ */

/* Launcher order within a group is this table's order. The colour is the
 * app's family (the package's hues): Neon's rim round its tile (DS §58.4,
 * §69.6). Every row has a door tile, tile-<id> (tools/design/
 * gen_launcher_art.py; tests/doors_ui_assets_test.sh holds the table and
 * the art together). The last column is the folder an app is shown in
 * (home_layout.h). DS §47:
 * ESSENTIALS holds Terminal, RIFT, Browser and Settings, one tap from home;
 * every other app is in FOLDERS, inside a folder, and the folders' cells
 * come in the order of their first rows here - Apps, Utilities, Games.
 * APPS is alphabetical by name; UTILITIES keeps the order it had (DS §42.2:
 * Clock, Calendar, Calculator, Notes, Files, Recorder, Camera) and GAMES the
 * order it had (§39). Radio, which no group named after the change, is in
 * APPS. System is a page of Settings (shell.c app_pages): HOME_GROUP_NONE,
 * no place on the launcher; its row keeps its colour for a favorite that
 * still holds it. */
static const struct home_entry entries[] = {
    { "terminal", HOME_GROUP_ESSENTIALS, HOME_HUE_TOOLS, HOME_FOLDER_NONE },
    { "rift", HOME_GROUP_ESSENTIALS, HOME_HUE_MESH, HOME_FOLDER_NONE },
    { "browser", HOME_GROUP_ESSENTIALS, HOME_HUE_NETWORK, HOME_FOLDER_NONE },
    { "settings", HOME_GROUP_ESSENTIALS, HOME_HUE_SETTINGS, HOME_FOLDER_NONE },
    { "deskbuddy", HOME_GROUP_FOLDERS, HOME_HUE_AI, HOME_FOLDER_APPS },
    { "mp3", HOME_GROUP_FOLDERS, HOME_HUE_APPS, HOME_FOLDER_APPS },
    { "packetshark", HOME_GROUP_FOLDERS, HOME_HUE_NETWORK, HOME_FOLDER_APPS },
    { "photo", HOME_GROUP_FOLDERS, HOME_HUE_FILES, HOME_FOLDER_APPS },
    { "radio", HOME_GROUP_FOLDERS, HOME_HUE_RADIO, HOME_FOLDER_APPS },
    { "video", HOME_GROUP_FOLDERS, HOME_HUE_TOOLS, HOME_FOLDER_APPS },
    { "vision", HOME_GROUP_FOLDERS, HOME_HUE_AI, HOME_FOLDER_APPS },
    { "wave", HOME_GROUP_FOLDERS, HOME_HUE_NETWORK, HOME_FOLDER_APPS },
    { "zabbix", HOME_GROUP_FOLDERS, HOME_HUE_TOOLS, HOME_FOLDER_APPS },
    { "clock", HOME_GROUP_FOLDERS, HOME_HUE_AI, HOME_FOLDER_UTILITIES },
    { "calendar", HOME_GROUP_FOLDERS, HOME_HUE_TOOLS, HOME_FOLDER_UTILITIES },
    { "calculator", HOME_GROUP_FOLDERS, HOME_HUE_APPS, HOME_FOLDER_UTILITIES },
    { "notes", HOME_GROUP_FOLDERS, HOME_HUE_FILES, HOME_FOLDER_UTILITIES },
    { "files", HOME_GROUP_FOLDERS, HOME_HUE_FILES, HOME_FOLDER_UTILITIES },
    { "recorder", HOME_GROUP_FOLDERS, HOME_HUE_TOOLS, HOME_FOLDER_UTILITIES },
    { "camera", HOME_GROUP_FOLDERS, HOME_HUE_TOOLS, HOME_FOLDER_UTILITIES },
    { "fleet", HOME_GROUP_FOLDERS, HOME_HUE_GAMES, HOME_FOLDER_GAMES },
    { "radar", HOME_GROUP_FOLDERS, HOME_HUE_RADIO, HOME_FOLDER_GAMES },
    { "timber", HOME_GROUP_FOLDERS, HOME_HUE_FILES, HOME_FOLDER_GAMES },
    { "solitaire", HOME_GROUP_FOLDERS, HOME_HUE_GAMES, HOME_FOLDER_GAMES },
    { "blackjack", HOME_GROUP_FOLDERS, HOME_HUE_GAMES, HOME_FOLDER_GAMES },
    { "poker", HOME_GROUP_FOLDERS, HOME_HUE_GAMES, HOME_FOLDER_GAMES },
    { "neon-outpost", HOME_GROUP_FOLDERS, HOME_HUE_GAMES, HOME_FOLDER_GAMES },
    { "rotorterror", HOME_GROUP_FOLDERS, HOME_HUE_GAMES, HOME_FOLDER_GAMES },
    { "2048", HOME_GROUP_FOLDERS, HOME_HUE_GAMES, HOME_FOLDER_GAMES },
    { "system", HOME_GROUP_NONE, HOME_HUE_APPS, HOME_FOLDER_NONE },
/* A test seam: tests/home_folder_test.c builds this file with more rows
 * (tests/home_folder_entries.h), to fill a folder past one screen. No shell
 * build defines it. */
#ifdef HOME_LAYOUT_TEST_ENTRIES_FILE
#include HOME_LAYOUT_TEST_ENTRIES_FILE
#endif
};

const char *home_group_name(enum home_group g)
{
    static const char *const names[HOME_GROUP_COUNT] = { "ESSENTIALS", "FOLDERS", "MORE" };

    return (g >= 0 && g < HOME_GROUP_COUNT) ? names[g] : "MORE";
}

const struct home_entry *home_entry_find(const char *id)
{
    size_t k;

    for (k = 0; id && k < sizeof(entries) / sizeof(entries[0]); k++) {
        if (strcmp(entries[k].id, id) == 0) {
            return &entries[k];
        }
    }
    return NULL;
}

int home_group_order(const char *const *ids, int n, uint8_t order[HOME_MAX_APPS],
                     uint8_t count[HOME_GROUP_COUNT])
{
    int placed = 0;
    int g;
    size_t k;
    int i;

    memset(count, 0, HOME_GROUP_COUNT);
    for (g = 0; g < HOME_GROUP_MORE; g++) {
        for (k = 0; k < sizeof(entries) / sizeof(entries[0]); k++) {
            if ((int)entries[k].group != g) {
                continue;
            }
            for (i = 0; i < n && placed < HOME_MAX_APPS; i++) {
                if (ids[i] && strcmp(ids[i], entries[k].id) == 0) {
                    order[placed++] = (uint8_t)i;
                    count[g]++;
                    break;
                }
            }
        }
    }
    for (i = 0; i < n && placed < HOME_MAX_APPS; i++) {
        if (!home_entry_find(ids[i])) {
            order[placed++] = (uint8_t)i;
            count[HOME_GROUP_MORE]++;
        }
    }
    return placed;
}

/* ---- the folders ----------------------------------------------------------- */

/* One row per folder, in enum home_folder order; the art for a folder's tile
 * is tile-<id> (tools/design/gen_launcher_art.py: four of its apps). */
static const struct home_folder_def folders[HOME_FOLDER_COUNT] = {
    [HOME_FOLDER_NONE] = { NULL, NULL, HOME_HUE_APPS },
    [HOME_FOLDER_GAMES] = { "games", "Games", HOME_HUE_GAMES },
    [HOME_FOLDER_UTILITIES] = { "utilities", "Utilities", HOME_HUE_TOOLS },
    [HOME_FOLDER_APPS] = { "apps", "Apps", HOME_HUE_APPS },
};

const struct home_folder_def *home_folder_get(enum home_folder f)
{
    return (f > HOME_FOLDER_NONE && f < HOME_FOLDER_COUNT) ? &folders[f] : NULL;
}

enum home_folder home_folder_find(const char *id)
{
    int f;

    for (f = HOME_FOLDER_NONE + 1; id && f < HOME_FOLDER_COUNT; f++) {
        if (strcmp(folders[f].id, id) == 0) {
            return (enum home_folder)f;
        }
    }
    return HOME_FOLDER_NONE;
}

int home_root_order(const char *const *ids, int n, struct home_item items[HOME_MAX_APPS],
                    uint8_t count[HOME_GROUP_COUNT])
{
    uint8_t order[HOME_MAX_APPS];
    uint8_t per_group[HOME_GROUP_COUNT];
    bool placed_folder[HOME_FOLDER_COUNT] = { false };
    int total = home_group_order(ids, n, order, per_group);
    int placed = 0;
    int g;
    int k = 0;

    memset(count, 0, HOME_GROUP_COUNT);
    /* home_group_order lists the apps group by group; walk it in step. */
    for (g = 0; g < HOME_GROUP_COUNT; g++) {
        int end = k + per_group[g];

        for (; k < end && k < total; k++) {
            const struct home_entry *en = home_entry_find(ids[order[k]]);
            enum home_folder f = en ? en->folder : HOME_FOLDER_NONE;

            if (f > HOME_FOLDER_NONE && f < HOME_FOLDER_COUNT) {
                if (placed_folder[f]) {
                    continue;
                }
                placed_folder[f] = true;
                items[placed].folder = (uint8_t)f;
                items[placed].index = 0;
            } else {
                items[placed].folder = HOME_FOLDER_NONE;
                items[placed].index = order[k];
            }
            placed++;
            count[g]++;
        }
    }
    return placed;
}

int home_folder_order(const char *const *ids, int n, enum home_folder f, uint8_t order[HOME_MAX_APPS])
{
    uint8_t all[HOME_MAX_APPS];
    uint8_t per_group[HOME_GROUP_COUNT];
    int total;
    int placed = 0;
    int k;

    if (f <= HOME_FOLDER_NONE || f >= HOME_FOLDER_COUNT) {
        return 0;
    }
    total = home_group_order(ids, n, all, per_group);
    for (k = 0; k < total; k++) {
        const struct home_entry *en = home_entry_find(ids[all[k]]);

        if (en && en->folder == f) {
            order[placed++] = all[k];
        }
    }
    return placed;
}

/* ---- favorites -------------------------------------------------------------- */

const char *home_favorite_key(int slot)
{
    static const char *const keys[HOME_FAVORITES] = { "launcher_favorite_1", "launcher_favorite_2",
                                                      "launcher_favorite_3" };

    return (slot >= 0 && slot < HOME_FAVORITES) ? keys[slot] : NULL;
}

bool home_favorite_id_ok(const char *id)
{
    size_t k;

    if (!id || !id[0] || strlen(id) >= HOME_FAVORITE_ID_MAX) {
        return false;
    }
    for (k = 0; id[k]; k++) {
        char c = id[k];

        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

int home_favorite_resolve(const char *const *ids, int n, const char *id)
{
    int i;

    if (!home_favorite_id_ok(id)) {
        return -1;
    }
    for (i = 0; i < n; i++) {
        if (ids[i] && strcmp(ids[i], id) == 0) {
            return i;
        }
    }
    return -1;
}

static bool held_elsewhere(const char *const stored[HOME_FAVORITES], int slot, const char *id)
{
    int s;

    for (s = 0; s < HOME_FAVORITES; s++) {
        if (s != slot && stored[s] && strcmp(stored[s], id) == 0) {
            return true;
        }
    }
    return false;
}

int home_favorite_check(const char *const *ids, int n, const char *const stored[HOME_FAVORITES], int slot,
                        const char *id)
{
    if (slot < 0 || slot >= HOME_FAVORITES || home_favorite_resolve(ids, n, id) < 0) {
        return -1;
    }
    return held_elsewhere(stored, slot, id) ? -2 : 0;
}

int home_favorite_candidates(const char *const *ids, int n, const char *const stored[HOME_FAVORITES], int slot,
                             uint8_t order[HOME_MAX_APPS])
{
    uint8_t all[HOME_MAX_APPS];
    uint8_t per_group[HOME_GROUP_COUNT];
    int total = home_group_order(ids, n, all, per_group);
    int placed = 0;
    int k;
    int j;

    for (k = 0; k < total; k++) {
        const char *id = ids[all[k]];
        bool seen = false;

        if (!home_favorite_id_ok(id) || held_elsewhere(stored, slot, id)) {
            continue;
        }
        for (j = 0; j < placed && !seen; j++) {
            seen = strcmp(ids[order[j]], id) == 0;
        }
        if (!seen) {
            order[placed++] = all[k];
        }
    }
    return placed;
}

void home_layout_groups(struct home_layout_in *in, const uint8_t count[HOME_GROUP_COUNT])
{
    int g;

    in->ngroups = HOME_GROUP_COUNT + 1;
    in->count[0] = HOME_FAVORITES;
    for (g = 0; g < HOME_GROUP_COUNT; g++) {
        in->count[g + 1] = count[g];
    }
    in->hero = HOME_GROUP_ESSENTIALS + 2;
    in->norder = 0;
    in->order[in->norder++] = HOME_GROUP_ESSENTIALS + 1;
    in->order[in->norder++] = HOME_GROUP_FOLDERS + 1;
    in->order[in->norder++] = HOME_GROUP_MORE + 1;
    in->order[in->norder++] = 0;
}

/* ---- a folder's wall --------------------------------------------------------- */

#define FOLDER_BACK_X_PORTRAIT 28 /* the back slab's place, as before Launcher 2.0 (DS §48) */
#define FOLDER_BACK_X_LANDSCAPE 36
#define FOLDER_BACK_Y 8          /* the back slab's row, as the app header's */
#define FOLDER_TITLE_GAP 16      /* between the back slab and the title */
#define FOLDER_META_Y 80         /* the count line, portrait */
#define FOLDER_META_H 24
#define FOLDER_META_W 220        /* the count line in the landscape header row */
#define FOLDER_WALL_Y_PORTRAIT 116
#define FOLDER_MARGIN_LANDSCAPE 30

int home_folder_layout_compute(const struct home_folder_layout_in *in, struct home_folder_layout *out)
{
    int32_t bx;
    int32_t title_right;
    int32_t wall;
    int32_t x0;
    int32_t y0;
    int rows;
    int cols;
    int most;
    int i;

    if (!in || !out || in->n < 0 || in->n > HOME_MAX_APPS || in->width < HOME_TILE_W + 2 * HOME_MARGIN ||
        in->height < HOME_TILE_H) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    bx = in->landscape ? FOLDER_BACK_X_LANDSCAPE : FOLDER_BACK_X_PORTRAIT;
    out->back = rect(bx, FOLDER_BACK_Y, HOME_BACK_W, HOME_BACK_H);
    /* The title runs from the slab to the status cluster, never under it. */
    title_right = in->width - bx;
    if (in->keepout.w > 0 && in->keepout.y < FOLDER_BACK_Y + HOME_BACK_H &&
        in->keepout.y + in->keepout.h > FOLDER_BACK_Y && in->keepout.x - HEADER_CLEAR < title_right) {
        title_right = in->keepout.x - HEADER_CLEAR;
    }

    if (in->landscape) {
        most = columns(in->width - 2 * FOLDER_MARGIN_LANDSCAPE, HOME_TILE_W, HOME_FOLDER_COLUMNS_MAX);
        rows = in->n > 0 ? (in->n + most - 1) / most : 1;
        cols = in->n > 0 ? (in->n + rows - 1) / rows : 1;
        y0 = WALL_Y_COMPACT;
    } else {
        most = columns(in->width - 2 * HOME_MARGIN, HOME_TILE_W, HOME_TILE_COLUMNS);
        cols = most;
        rows = in->n > 0 ? (in->n + cols - 1) / cols : 1;
        y0 = FOLDER_WALL_Y_PORTRAIT;
    }
    wall = span(cols, HOME_TILE_W);
    x0 = (in->width - wall) / 2;
    if (in->landscape) {
        /* In the header row, ending where the title's room ends. */
        out->meta = rect(max32(title_right - FOLDER_META_W, bx + HOME_BACK_W + FOLDER_TITLE_GAP), FOLDER_BACK_Y,
                         min32(FOLDER_META_W, max32(title_right - (bx + HOME_BACK_W + FOLDER_TITLE_GAP), 0)),
                         HOME_BACK_H);
        title_right = out->meta.x - FOLDER_TITLE_GAP;
    } else {
        out->meta = rect(x0, FOLDER_META_Y, wall, FOLDER_META_H);
    }
    out->title = rect(bx + HOME_BACK_W + FOLDER_TITLE_GAP, FOLDER_BACK_Y,
                      max32(title_right - (bx + HOME_BACK_W + FOLDER_TITLE_GAP), 0), HOME_BACK_H);
    for (i = 0; i < in->n; i++) {
        out->cell[i] = rect(x0 + (i % cols) * (HOME_TILE_W + HOME_GAP), y0 + (i / cols) * (HOME_TILE_H + HOME_GAP),
                            HOME_TILE_W, HOME_TILE_H);
    }
    out->panel = rect(x0, y0, wall, rows * HOME_TILE_H + (rows - 1) * HOME_GAP);
    out->napps = (uint16_t)in->n;
    out->cols = cols;
    out->cell_w = HOME_TILE_W;
    out->content_h = max32(in->height, out->panel.y + out->panel.h + wall_pad(x0, in->inset_bottom));
    return 0;
}
