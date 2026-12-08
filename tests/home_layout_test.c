/*
 * The DOORS launcher's geometry and groups (ui/shell/home_layout.h, DS §31,
 * §39, §42, §47, §69):
 *
 *   - the registry's apps land in two groups in the table's order:
 *     ESSENTIALS (Terminal, RIFT, Browser, Settings) and FOLDERS (every
 *     other app, each in a folder); System is a page of Settings and is
 *     placed nowhere; an app the table does not name goes to MORE (after
 *     the named groups, in registry order), an empty group is not drawn;
 *   - the launcher's page is three favorites, the four essentials and the
 *     three folders' cells - Apps, Utilities, Games - and nothing else; no
 *     app is in two places, and every app but System is in exactly one;
 *   - the door wall (DS §69): on the reference panel the ten places are
 *     four 258 x 220 heroes and six 168 x 220 doors at exactly the
 *     rectangles the DS gives, in both orientations; every tile is one of
 *     the two sizes the art is drawn at, inside its group's box and the
 *     content area, clear of the status cluster, the header and the
 *     buttons; no two overlap; portrait stacks the groups under captions
 *     with Lock and Controls at the foot, landscape sets them side by side
 *     under one header row that holds the two buttons; neither scrolls;
 *   - nothing is shortened: more groups or places than fit grow the page
 *     past the content area (it scrolls), a content area too narrow for the
 *     side-by-side wall stacks it, and a wider one centres it;
 *   - folders: an empty folder has no cell, one app is still a folder, an
 *     app that is not installed is not in it; a folder's wall holds 0 to 48
 *     doors in both orientations, three across in portrait and in even rows
 *     of up to six in landscape, clear of the cluster, and scrolls exactly
 *     when it runs past the foot;
 *   - favorites: the settings keys, which ids a slot takes, an app a
 *     favorite once, the picker's list (every installed app once, in
 *     launcher order, less the other slots' and less System), a favorite
 *     already holding a grouped app or System still resolving, and the
 *     favorites as cells 0..2, the wall's last row in both orientations.
 *
 * Pure C: built and run by the root Makefile (make test).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "home_layout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The reference panel. The launcher's content area is the whole display:
 * there is no status bar (DS §36), only the status cluster in the top-right
 * corner, whose box the header keeps clear of - here as the shell makes it
 * on the launcher (chrome_cluster_box of the chip alone, about 113 px, 30 px
 * from the right edge in portrait and 50 in landscape, 14 px down, 44 tall). */
#define PANEL_W 568
#define PANEL_H 1232
#define CORNER 30
#define CORNER_LANDSCAPE_TOP 50
#define TOUCH_MIN 64
#define CLUSTER_W 113
#define CLUSTER_Y 14
#define CLUSTER_H 44

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    }
}

/* The shell's registry order (ui/shell/shell.c apps[], then OPTIONAL_APPS).
 * tests/launcher_groups_shell_test.sh holds the running shell to the same
 * structure, from its own shell.info. */
static const char *const registry[] = { "radio", "system", "fleet", "radar", "timber", "notes",
                                        "clock", "calendar", "calculator", "settings", "wave", "rift",
                                        "files", "camera", "browser", "recorder", "vision", "video",
                                        "solitaire", "blackjack", "poker", "2048", "mp3", "deskbuddy", "terminal",
                                        "photo", "zabbix" };
#define NREG ((int)(sizeof(registry) / sizeof(registry[0])))

/* Every app the launcher places, as the table orders them (groups, then the
 * table's rows); System, a page of Settings, is not among them. */
static const char *const launcher_order[] = { "terminal", "rift", "browser", "settings",
                                              "deskbuddy", "mp3", "photo", "radio", "video", "vision", "wave",
                                              "zabbix", "clock", "calendar", "calculator", "notes", "files",
                                              "recorder", "camera", "fleet", "radar", "timber", "solitaire",
                                              "blackjack", "poker", "2048" };
#define NPLACED ((int)(sizeof(launcher_order) / sizeof(launcher_order[0])))

/* DS §47. */
static const char *const essentials[] = { "terminal", "rift", "browser", "settings" };
static const char *const apps_folder[] = { "deskbuddy", "mp3", "photo", "radio", "video", "vision", "wave", "zabbix" };
static const char *const utilities_folder[] = { "clock", "calendar", "calculator", "notes", "files", "recorder",
                                                "camera" };
static const char *const games_folder[] = { "fleet", "radar", "timber", "solitaire", "blackjack", "poker", "2048" };
#define LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

static int inside(const struct home_rect *a, const struct home_rect *b)
{
    return a->x >= b->x && a->y >= b->y && a->x + a->w <= b->x + b->w && a->y + a->h <= b->y + b->h;
}

static int overlap(const struct home_rect *a, const struct home_rect *b)
{
    return a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h;
}

static void test_groups(void)
{
    uint8_t order[HOME_MAX_APPS];
    uint8_t count[HOME_GROUP_COUNT];
    int n = home_group_order(registry, NREG, order, count);
    int k;
    int same = n == NPLACED && NPLACED == NREG - 1;

    for (k = 0; same && k < n; k++) {
        same = strcmp(registry[order[k]], launcher_order[k]) == 0;
    }
    check("every app but System is placed, once, in the table's order", same);
    for (k = 0; k < n; k++) {
        check("System is placed nowhere", strcmp(registry[order[k]], "system") != 0);
    }
    check("ESSENTIALS holds Terminal, RIFT, Browser and Settings", count[HOME_GROUP_ESSENTIALS] == 4);
    check("FOLDERS holds the other twenty-two", count[HOME_GROUP_FOLDERS] == 22);
    check("nothing is left for MORE", count[HOME_GROUP_MORE] == 0);
    check("group names are the package's capitals",
          strcmp(home_group_name(HOME_GROUP_ESSENTIALS), "ESSENTIALS") == 0 &&
              strcmp(home_group_name(HOME_GROUP_FOLDERS), "FOLDERS") == 0 &&
              strcmp(home_group_name(HOME_GROUP_MORE), "MORE") == 0);
    check("every table entry has a hue in range", home_entry_find("rift") && home_entry_find("rift")->hue == HOME_HUE_MESH &&
                                                  home_entry_find("system")->hue <= HOME_HUE_APPS);
    check("System is in the table, in no group and no folder (a page of Settings)",
          home_entry_find("system") && home_entry_find("system")->group == HOME_GROUP_NONE &&
              home_entry_find("system")->folder == HOME_FOLDER_NONE);
    for (k = 0; k < LEN(essentials); k++) {
        const struct home_entry *en = home_entry_find(essentials[k]);

        check("an essential is in ESSENTIALS and in no folder",
              en && en->group == HOME_GROUP_ESSENTIALS && en->folder == HOME_FOLDER_NONE);
    }

    {
        /* An app the table does not know, and one group missing entirely. */
        static const char *const ids[] = { "zeta", "notes", "alpha", "rift", "clock" };
        n = home_group_order(ids, 5, order, count);
        check("an unknown app is not lost", n == 5);
        check("unknown apps go to MORE, after the named groups, in registry order",
              count[HOME_GROUP_MORE] == 2 && strcmp(ids[order[3]], "zeta") == 0 && strcmp(ids[order[4]], "alpha") == 0);
        check("home_entry_find says no for an unknown id", home_entry_find("zeta") == NULL && home_entry_find(NULL) == NULL);
    }
    {
        static const char *const ids[] = { "notes", "clock" };

        n = home_group_order(ids, 2, order, count);
        check("a group nothing is installed in is empty", n == 2 && count[HOME_GROUP_ESSENTIALS] == 0);
    }
    {
        /* A page of another app is not lost to MORE either. */
        static const char *const ids[] = { "system", "settings" };

        n = home_group_order(ids, 2, order, count);
        check("System alone is placed nowhere, not under MORE",
              n == 1 && strcmp(ids[order[0]], "settings") == 0 && count[HOME_GROUP_MORE] == 0);
    }
}

static void input(struct home_layout_in *in, bool landscape, const uint8_t *counts, int ng)
{
    memset(in, 0, sizeof(*in));
    in->width = landscape ? PANEL_H : PANEL_W;
    in->height = landscape ? PANEL_W : PANEL_H;
    in->landscape = landscape;
    in->inset_bottom = CORNER; /* the content area reaches the bottom corners */
    in->inset_top = landscape ? CORNER_LANDSCAPE_TOP : CORNER; /* DS §21.1 */
    in->keepout.x = in->width - (landscape ? CORNER_LANDSCAPE_TOP : CORNER) - CLUSTER_W;
    in->keepout.y = CLUSTER_Y;
    in->keepout.w = CLUSTER_W;
    in->keepout.h = CLUSTER_H;
    in->ngroups = (uint8_t)ng;
    memcpy(in->count, counts, (size_t)ng);
}

/* The launcher's own page: the favorites, then the three groups, drawn as
 * the shell draws them (home_layout_groups). */
static void page_input(struct home_layout_in *in, bool landscape, int essentials_n, int folders_n, int more_n)
{
    uint8_t count[HOME_GROUP_COUNT] = { 0 };

    input(in, landscape, count, 0);
    count[HOME_GROUP_ESSENTIALS] = (uint8_t)essentials_n;
    count[HOME_GROUP_FOLDERS] = (uint8_t)folders_n;
    count[HOME_GROUP_MORE] = (uint8_t)more_n;
    home_layout_groups(in, count);
}

static int is_rect(const struct home_rect *r, int x, int y, int w, int h)
{
    return r->x == x && r->y == y && r->w == w && r->h == h;
}

/* The rules every wall keeps, whatever it holds. `side`: the groups are side
 * by side under the one-row header (landscape on the panel). */
static void check_layout(const char *name, const struct home_layout_in *in, const struct home_layout *l,
                         bool expect_scroll, bool side)
{
    char what[200];
    struct home_rect area = { 0, 0, in->width, l->content_h };
    int g;
    int k;
    int j;
    int c = 0;
    int ok_inside = 1;
    int ok_overlap = 1;
    int ok_size = 1;
    int ok_caption = 1;
    int ok_clear = 1;

    snprintf(what, sizeof(what), "%s: scrolls only when expected (content %d of %d)", name, (int)l->content_h,
             (int)in->height);
    check(what, (l->content_h > in->height) == expect_scroll);
    for (g = 0; g < in->ngroups; g++) {
        bool hero = in->hero == g + 1;

        if (!in->count[g]) {
            if (l->caption[g].w || l->panel[g].w) {
                ok_caption = 0;
            }
            continue;
        }
        if (!inside(&l->panel[g], &area) || l->panel[g].x < HOME_MARGIN ||
            l->panel[g].x + l->panel[g].w > in->width - HOME_MARGIN) {
            ok_inside = 0;
        }
        for (j = 0; j < in->count[g]; j++, c++) {
            if (!inside(&l->cell[c], &l->panel[g])) {
                ok_inside = 0;
            }
            /* The two sizes the art is drawn at, and nothing else. */
            if (l->cell[c].h != HOME_TILE_H || l->cell[c].w != (hero ? HOME_HERO_W : HOME_TILE_W) ||
                l->cell[c].w < TOUCH_MIN || l->cell[c].h < TOUCH_MIN) {
                ok_size = 0;
            }
            if (overlap(&l->cell[c], &l->header) || overlap(&l->cell[c], &l->date) ||
                overlap(&l->cell[c], &l->lock_button) || overlap(&l->cell[c], &l->controls_button) ||
                (in->keepout.w > 0 && overlap(&l->cell[c], &in->keepout))) {
                ok_clear = 0;
            }
        }
        for (k = g + 1; k < in->ngroups; k++) {
            if (in->count[k] && overlap(&l->panel[g], &l->panel[k])) {
                ok_overlap = 0;
            }
        }
        /* A caption: over its own doors and nothing else's, in the stacked
         * wall, for every group but the heroes. */
        if (side || hero) {
            if (l->caption[g].w) {
                ok_caption = 0;
            }
        } else if (l->caption[g].w <= 0 || l->caption[g].h < 19 ||
                   l->caption[g].y + l->caption[g].h != l->panel[g].y || l->caption[g].x != l->panel[g].x) {
            ok_caption = 0;
        } else {
            for (k = 0; k < in->ngroups; k++) {
                if (in->count[k] && overlap(&l->caption[g], &l->panel[k])) {
                    ok_caption = 0;
                }
            }
        }
    }
    for (k = 0; k < c; k++) {
        for (j = k + 1; j < c; j++) {
            /* No two tiles overlap, and neighbours are a whole gap apart. */
            struct home_rect grown = { l->cell[k].x - HOME_GAP + 1, l->cell[k].y - HOME_GAP + 1,
                                       l->cell[k].w + 2 * HOME_GAP - 2, l->cell[k].h + 2 * HOME_GAP - 2 };

            if (overlap(&grown, &l->cell[j])) {
                ok_overlap = 0;
            }
        }
    }
    snprintf(what, sizeof(what), "%s: %d cells laid out", name, c);
    check(what, c == l->napps);
    snprintf(what, sizeof(what), "%s: every tile inside its group's box, every box inside the area and its margins",
             name);
    check(what, ok_inside);
    snprintf(what, sizeof(what), "%s: no two tiles or groups overlap, and tiles keep the %d px gap", name, HOME_GAP);
    check(what, ok_overlap);
    snprintf(what, sizeof(what), "%s: every tile is a %d x %d door, or a %d x %d hero in the hero group", name,
             HOME_TILE_W, HOME_TILE_H, HOME_HERO_W, HOME_TILE_H);
    check(what, ok_size);
    snprintf(what, sizeof(what), "%s: captions %s", name,
             side ? "are not drawn beside a wall with no line for them" : "sit on their own doors, the heroes have none");
    check(what, ok_caption);
    snprintf(what, sizeof(what), "%s: no tile under the time, the date, a button or the status cluster", name);
    check(what, ok_clear);
    snprintf(what, sizeof(what), "%s: one header: %s", name, side ? "compact" : "tall");
    check(what, l->compact == side);

    snprintf(what, sizeof(what), "%s: Lock and Controls are full touch targets, side by side, Lock first", name);
    check(what, l->lock_button.h >= TOUCH_MIN && l->controls_button.h >= TOUCH_MIN && l->lock_button.w >= 2 * TOUCH_MIN &&
                    l->controls_button.w == l->lock_button.w && l->lock_button.y == l->controls_button.y &&
                    l->lock_button.x + l->lock_button.w < l->controls_button.x && inside(&l->lock_button, &area) &&
                    inside(&l->controls_button, &area));
    {
        int rel = 1;

        for (g = 0; g < in->ngroups; g++) {
            if (!in->count[g]) {
                continue;
            }
            if (l->compact ? l->lock_button.y + l->lock_button.h > l->panel[g].y
                           : l->panel[g].y + l->panel[g].h > l->lock_button.y) {
                rel = 0;
            }
            if (l->header.y + l->header.h > l->panel[g].y || (!l->compact && l->date.y + l->date.h > l->panel[g].y)) {
                rel = 0;
            }
        }
        snprintf(what, sizeof(what), "%s: the header is above the wall, the buttons %s", name,
                 l->compact ? "in the header row" : "under it");
        check(what, rel && l->header.h > 0);
    }
    if (!l->compact) {
        snprintf(what, sizeof(what), "%s: the footer keeps clear of the bottom corners", name);
        check(what, l->lock_button.y + l->lock_button.h <= l->content_h - in->inset_bottom &&
                        l->controls_button.x + l->controls_button.w <= in->width);
    } else {
        snprintf(what, sizeof(what), "%s: the header row holds the time, the date and the buttons, in that order", name);
        check(what, l->header.y == l->lock_button.y && l->header.h == l->lock_button.h && l->date.y == l->header.y &&
                        l->header.x + l->header.w <= l->date.x &&
                        (l->date.w == 0 || l->date.x + l->date.w <= l->lock_button.x ||
                         l->lock_button.y >= l->date.y + l->date.h));
    }
    /* DS §36: the status cluster lies over the top right of the launcher. */
    if (in->keepout.w > 0) {
        snprintf(what, sizeof(what), "%s: the time, the date and the buttons keep clear of the status cluster", name);
        check(what, !overlap(&l->header, &in->keepout) && !overlap(&l->date, &in->keepout) &&
                        !overlap(&l->lock_button, &in->keepout) && !overlap(&l->controls_button, &in->keepout));
        snprintf(what, sizeof(what), "%s: the time has room (%d px) at the wall's left edge", name, (int)l->header.w);
        check(what, l->header.w >= 124 && l->header.x >= HOME_MARGIN);
    }
    /* DS §21.1: the panel's top-left corner cut text 20 px from the edge on
     * unit A. Neither the time nor the date begins inside its square. */
    {
        struct home_rect corner = { 0, 0, in->inset_top > 30 ? in->inset_top : 30, in->inset_top > 30 ? in->inset_top : 30 };

        snprintf(what, sizeof(what), "%s: the time and the date start clear of the top-left corner's %d px square", name,
                 (int)in->inset_top);
        check(what, !overlap(&l->header, &corner) && !overlap(&l->date, &corner) && l->date.x >= l->header.x);
    }
}

static void test_reference(void)
{
    struct home_layout_in in;
    struct home_layout l;
    int k;

    /* Today's page (DS §47), as DS §69.2 draws it on the panel. Cells: the
     * favorites 0..2, the essentials 3..6, the folders 7..9. */
    page_input(&in, false, 4, 3, 0);
    check("portrait lays out", home_layout_compute(&in, &l) == 0);
    check_layout("portrait", &in, &l, false, false);
    check("portrait: the wall is 528 px between 20 px margins", HOME_WALL_W == 528 && PANEL_W - 2 * HOME_MARGIN == 528 &&
                                                                    2 * HOME_HERO_W + HOME_GAP == HOME_WALL_W);
    check("portrait: the time at 30,14 - right of the corner's square - up to the cluster, the date under it on its edge",
          l.header.x == 30 && l.header.y == 14 && l.header.x + l.header.w == in.keepout.x - 16 && l.date.x == 30 &&
              l.date.y == 82 && l.date.x + l.date.w == 548);
    in.inset_top = 0;
    home_layout_compute(&in, &l);
    check("portrait on a rectangular panel: the same header, so the launcher does not move with the corners",
          l.header.x == 30 && l.date.x == 30);
    in.inset_top = 44;
    home_layout_compute(&in, &l);
    check("portrait with a larger bench corner: the time starts right of it", l.header.x == 44 && l.date.x == 44);
    page_input(&in, false, 4, 3, 0);
    home_layout_compute(&in, &l);
    check("portrait: the four heroes two across from y 124",
          is_rect(&l.cell[3], 20, 124, 258, 220) && is_rect(&l.cell[4], 290, 124, 258, 220) &&
              is_rect(&l.cell[5], 20, 356, 258, 220) && is_rect(&l.cell[6], 290, 356, 258, 220));
    check("portrait: FOLDERS under them, three doors across from y 616",
          is_rect(&l.caption[2], 20, 590, 528, 26) && is_rect(&l.cell[7], 20, 616, 168, 220) &&
              is_rect(&l.cell[8], 200, 616, 168, 220) && is_rect(&l.cell[9], 380, 616, 168, 220));
    check("portrait: FAVORITES last, nearest the thumb, from y 876",
          is_rect(&l.caption[0], 20, 850, 528, 26) && is_rect(&l.cell[0], 20, 876, 168, 220) &&
              is_rect(&l.cell[1], 200, 876, 168, 220) && is_rect(&l.cell[2], 380, 876, 168, 220));
    check("portrait: Lock and Controls at the foot, each half the wall",
          is_rect(&l.lock_button, 20, 1126, 258, 64) && is_rect(&l.controls_button, 290, 1126, 258, 64));
    check("portrait: the page is the panel, to the pixel", l.content_h == PANEL_H && l.cell_w == HOME_TILE_W);

    page_input(&in, true, 4, 3, 0);
    check("landscape lays out", home_layout_compute(&in, &l) == 0);
    check_layout("landscape", &in, &l, false, true);
    check("landscape: the heroes two across at the left from 76,80",
          is_rect(&l.cell[3], 76, 80, 258, 220) && is_rect(&l.cell[4], 346, 80, 258, 220) &&
              is_rect(&l.cell[5], 76, 312, 258, 220) && is_rect(&l.cell[6], 346, 312, 258, 220));
    check("landscape: the folders' row beside them, the favorites' row under it",
          is_rect(&l.cell[7], 628, 80, 168, 220) && is_rect(&l.cell[8], 808, 80, 168, 220) &&
              is_rect(&l.cell[9], 988, 80, 168, 220) && is_rect(&l.cell[0], 628, 312, 168, 220) &&
              is_rect(&l.cell[1], 808, 312, 168, 220) && is_rect(&l.cell[2], 988, 312, 168, 220));
    check("landscape: the wall is centred", l.cell[3].x == in.width - (l.cell[9].x + l.cell[9].w));
    check("landscape: the header row - the time, the date, Lock, Controls up to the cluster",
          is_rect(&l.header, 76, 6, 124, 64) && l.date.x == 216 && l.date.y == 6 && l.date.h == 64 &&
              is_rect(&l.controls_button, in.keepout.x - 16 - 150, 6, 150, 64) &&
              is_rect(&l.lock_button, in.keepout.x - 16 - 150 - 12 - 150, 6, 150, 64) &&
              l.date.x + l.date.w == l.lock_button.x - 16);
    check("landscape: the page is the panel, 36 px under the wall", l.content_h == PANEL_W && l.cell[5].y + 220 == 532);
    /* With no cluster the buttons end with the wall. */
    in.keepout.w = 0;
    home_layout_compute(&in, &l);
    check("landscape without a cluster: Controls ends at the wall's right edge",
          l.controls_button.x + l.controls_button.w == l.cell[9].x + l.cell[9].w);

    /* A shorter content area (the on-screen keyboard up): nothing is made
     * smaller; the page scrolls. */
    page_input(&in, true, 4, 3, 0);
    in.height = 452;
    check("landscape in a short area lays out", home_layout_compute(&in, &l) == 0);
    check_layout("landscape, short", &in, &l, true, true);
    page_input(&in, false, 4, 3, 0);
    in.height = 900;
    check("portrait in a short area lays out", home_layout_compute(&in, &l) == 0);
    check_layout("portrait, short", &in, &l, true, false);
    check("portrait, short: the buttons follow the wall", l.lock_button.y == l.cell[0].y + 220 + 16);

    /* An external display: the same tiles, centred. */
    page_input(&in, true, 4, 3, 0);
    in.width = 1920;
    in.height = 1080;
    in.keepout.x = 1920 - 50 - CLUSTER_W;
    check("1920 x 1080 lays out", home_layout_compute(&in, &l) == 0);
    check_layout("1920 x 1080", &in, &l, false, true);
    check("1920 x 1080: the same wall, centred", l.cell[3].x == (1920 - 1080) / 2 && l.cell[3].w == 258);
    /* Landscape too narrow for both blocks: stacked, under the one-row header. */
    page_input(&in, true, 4, 3, 0);
    in.width = 900;
    in.keepout.x = 900 - 50 - CLUSTER_W;
    check("a 900 px landscape lays out", home_layout_compute(&in, &l) == 0);
    check("a 900 px landscape stacks the groups and scrolls", l.compact && l.cell[7].y > l.cell[5].y &&
                                                                  l.cell[0].y > l.cell[7].y && l.content_h > in.height);
    for (k = 0; k < l.napps; k++) {
        check("a 900 px landscape keeps every tile inside it", l.cell[k].x >= HOME_MARGIN &&
                                                                   l.cell[k].x + l.cell[k].w <= 900 - HOME_MARGIN);
    }
}

static void test_growth(void)
{
    struct home_layout_in in;
    struct home_layout l;

    /* A launcher with more than today's: MORE holds five apps the table
     * does not name, the folders are four. */
    page_input(&in, false, 4, 4, 5);
    check("17 places in portrait lay out", home_layout_compute(&in, &l) == 0);
    check_layout("portrait, 17 places", &in, &l, true, false);
    check("portrait: four folders take two rows, MORE has its caption, the favorites stay last",
          l.panel[2].h == 2 * HOME_TILE_H + HOME_GAP && l.caption[3].w > 0 && l.panel[3].y > l.panel[2].y &&
              l.panel[0].y > l.panel[3].y);
    page_input(&in, true, 4, 4, 5);
    check("17 places in landscape lay out", home_layout_compute(&in, &l) == 0);
    check_layout("landscape, 17 places", &in, &l, true, true);
    check("landscape: the rows run on under the folders, beside the heroes, and the page scrolls",
          l.panel[3].y > l.panel[2].y && l.panel[0].y > l.panel[3].y && l.panel[2].x == l.panel[0].x &&
              l.panel[1].x < l.panel[2].x);

    /* Fewer: one essential, no folder. */
    page_input(&in, false, 1, 0, 0);
    check("one app in portrait lays out", home_layout_compute(&in, &l) == 0);
    check_layout("portrait, one app", &in, &l, false, false);
    check("portrait: a lone hero keeps its size, at the wall's left", is_rect(&l.cell[3], 20, 124, 258, 220));
    page_input(&in, true, 1, 0, 0);
    check("one app in landscape lays out", home_layout_compute(&in, &l) == 0);
    check_layout("landscape, one app", &in, &l, false, true);
    /* No essential at all: the doors alone, centred. */
    page_input(&in, true, 0, 3, 0);
    check("no essentials in landscape lays out", home_layout_compute(&in, &l) == 0);
    check_layout("landscape, no essentials", &in, &l, false, true);
    check("landscape: with no heroes the doors are centred", l.cell[3].x == (PANEL_H - HOME_WALL_W) / 2);

    /* The plain form (no hero, cell order): every group a row of doors. */
    {
        static const uint8_t plain[] = { 2, 5 };

        input(&in, false, plain, 2);
        check("a plain wall lays out", home_layout_compute(&in, &l) == 0);
        check_layout("portrait, plain", &in, &l, false, false);
        check("a plain wall: groups in cell order, each under its caption",
              l.caption[0].w > 0 && l.panel[1].y > l.panel[0].y && l.cell[0].w == HOME_TILE_W);
    }
    {
        static const uint8_t too_many[] = { 40, 10 };

        input(&in, false, too_many, 2);
        check("more apps than the launcher holds is refused", home_layout_compute(&in, &l) < 0);
        check("NULL is refused", home_layout_compute(NULL, &l) < 0);
        input(&in, false, too_many, 1);
        in.width = HOME_TILE_W + 2 * HOME_MARGIN - 1;
        check("an area narrower than one door is refused", home_layout_compute(&in, &l) < 0);
        in.width = PANEL_W;
        in.height = HOME_TILE_H - 1;
        check("an area shorter than one door is refused", home_layout_compute(&in, &l) < 0);
    }
}

/* ---- folders (app groups) ------------------------------------------------ */

static int items_hold(const struct home_item *items, int n, const char *const *ids, const char *id)
{
    int k;

    for (k = 0; k < n; k++) {
        if (items[k].folder == HOME_FOLDER_NONE && strcmp(ids[items[k].index], id) == 0) {
            return 1;
        }
    }
    return 0;
}

static int folder_place(const struct home_item *items, int n, enum home_folder f)
{
    int k;

    for (k = 0; k < n; k++) {
        if (items[k].folder == f) {
            return k;
        }
    }
    return -1;
}

/* Whether folder f holds exactly want[0..nwant-1], in that order. */
static int folder_is(enum home_folder f, const char *const *want, int nwant)
{
    uint8_t order[HOME_MAX_APPS];
    int n = home_folder_order(registry, NREG, f, order);
    int k;

    if (n != nwant) {
        printf("     folder %d holds %d app(s), not %d\n", (int)f, n, nwant);
        return 0;
    }
    for (k = 0; k < n; k++) {
        if (strcmp(registry[order[k]], want[k]) != 0) {
            printf("     folder %d: %s where %s was expected\n", (int)f, registry[order[k]], want[k]);
            return 0;
        }
    }
    return 1;
}

static void test_folders(void)
{
    struct home_item items[HOME_MAX_APPS];
    uint8_t order[HOME_MAX_APPS];
    uint8_t count[HOME_GROUP_COUNT];
    const struct home_folder_def *games = home_folder_get(HOME_FOLDER_GAMES);
    const struct home_folder_def *u = home_folder_get(HOME_FOLDER_UTILITIES);
    const struct home_folder_def *a = home_folder_get(HOME_FOLDER_APPS);
    int seen[NREG];
    int n;
    int k;
    int f;
    int ok;

    check("GAMES is a folder with an id and a name", games && strcmp(games->id, "games") == 0 &&
                                                        strcmp(games->name, "Games") == 0 &&
                                                        games->hue == HOME_HUE_GAMES);
    check("UTILITIES is a folder with an id, a name and the tools colour",
          u && strcmp(u->id, "utilities") == 0 && strcmp(u->name, "Utilities") == 0 && u->hue == HOME_HUE_TOOLS);
    check("APPS is a folder with an id, a name and the apps colour",
          a && strcmp(a->id, "apps") == 0 && strcmp(a->name, "Apps") == 0 && a->hue == HOME_HUE_APPS);
    check("each is found by its id, and nothing else is",
          home_folder_find("games") == HOME_FOLDER_GAMES && home_folder_find("utilities") == HOME_FOLDER_UTILITIES &&
              home_folder_find("apps") == HOME_FOLDER_APPS && home_folder_find("fleet") == HOME_FOLDER_NONE &&
              home_folder_find("system") == HOME_FOLDER_NONE && home_folder_find(NULL) == HOME_FOLDER_NONE &&
              home_folder_find("") == HOME_FOLDER_NONE);
    check("NONE and out-of-range have no definition",
          !home_folder_get(HOME_FOLDER_NONE) && !home_folder_get(HOME_FOLDER_COUNT) &&
              !home_folder_get((enum home_folder)-1));
    check("no folder id is an app id", home_favorite_resolve(registry, NREG, "apps") < 0 &&
                                           home_favorite_resolve(registry, NREG, "utilities") < 0 &&
                                           home_favorite_resolve(registry, NREG, "games") < 0);

    /* The launcher's page (DS §47): Terminal, RIFT, Browser, Settings, then
     * the Apps, Utilities and Games cells - seven places for twenty-six apps. */
    n = home_root_order(registry, NREG, items, count);
    check("the launcher's page has seven places", n == 7);
    ok = n == 7;
    for (k = 0; ok && k < LEN(essentials); k++) {
        ok = items[k].folder == HOME_FOLDER_NONE && strcmp(registry[items[k].index], essentials[k]) == 0;
    }
    check("Terminal, RIFT, Browser and Settings, in that order, are its first four", ok);
    check("then the Apps, Utilities and Games cells, in that order",
          n == 7 && items[4].folder == HOME_FOLDER_APPS && items[5].folder == HOME_FOLDER_UTILITIES &&
              items[6].folder == HOME_FOLDER_GAMES);
    check("ESSENTIALS holds four places, FOLDERS three, MORE none",
          count[HOME_GROUP_ESSENTIALS] == 4 && count[HOME_GROUP_FOLDERS] == 3 && count[HOME_GROUP_MORE] == 0);
    {
        static const char *const off_page[] = { "system", "photo", "vision", "deskbuddy", "wave", "mp3", "video",
                                                "zabbix", "radio", "camera", "clock", "calendar", "calculator",
                                                "notes", "files", "recorder", "fleet", "radar", "timber",
                                                "solitaire", "blackjack", "2048" };

        ok = 1;
        for (k = 0; k < LEN(off_page); k++) {
            if (items_hold(items, n, registry, off_page[k])) {
                printf("     %s is on the launcher's page\n", off_page[k]);
                ok = 0;
            }
        }
        check("System, every app of Apps and Utilities and every game are off the launcher's page", ok);
    }

    check("Apps holds DeskBuddy, MP3, Photo, Radio, Video, Vision, Wave and Zabbix, in that order",
          folder_is(HOME_FOLDER_APPS, apps_folder, LEN(apps_folder)));
    check("Utilities holds Clock, Calendar, Calculator, Notes, Files, Recorder and Camera, in that order",
          folder_is(HOME_FOLDER_UTILITIES, utilities_folder, LEN(utilities_folder)));
    check("Games holds Fleet, Radar, Timber, Solitaire, Blackjack and 2048, in that order",
          folder_is(HOME_FOLDER_GAMES, games_folder, LEN(games_folder)));
    check("NONE and an unknown folder hold nothing",
          home_folder_order(registry, NREG, HOME_FOLDER_NONE, order) == 0 &&
              home_folder_order(registry, NREG, HOME_FOLDER_COUNT, order) == 0);

    /* Every app in one place: its own cell or one folder - System in none. */
    memset(seen, 0, sizeof(seen));
    for (k = 0; k < n; k++) {
        if (items[k].folder == HOME_FOLDER_NONE) {
            seen[items[k].index]++;
        }
    }
    for (f = HOME_FOLDER_NONE + 1; f < HOME_FOLDER_COUNT; f++) {
        int m = home_folder_order(registry, NREG, (enum home_folder)f, order);

        for (k = 0; k < m; k++) {
            seen[order[k]]++;
        }
    }
    ok = 1;
    for (k = 0; k < NREG; k++) {
        int want = strcmp(registry[k], "system") == 0 ? 0 : 1;

        if (seen[k] != want) {
            printf("     %s is in %d place(s)\n", registry[k], seen[k]);
            ok = 0;
        }
    }
    check("no app is in two places, and every app but System is in exactly one", ok);

    {
        /* An empty folder: no game installed. */
        static const char *const ids[] = { "notes", "radio", "settings" };

        n = home_root_order(ids, 3, items, count);
        check("with no game installed there is no Games cell", n == 3 && folder_place(items, n, HOME_FOLDER_GAMES) < 0);
        check("and the folder is empty", home_folder_order(ids, 3, HOME_FOLDER_GAMES, order) == 0);
        check("Settings, Apps and Utilities are the places",
              items_hold(items, n, ids, "settings") && folder_place(items, n, HOME_FOLDER_APPS) == 1 &&
                  folder_place(items, n, HOME_FOLDER_UTILITIES) == 2);
    }
    {
        /* One game: still a folder, so the game is always found in the same place. */
        static const char *const ids[] = { "notes", "timber", "radio" };

        n = home_root_order(ids, 3, items, count);
        check("one game is still behind the Games cell", n == 3 && folder_place(items, n, HOME_FOLDER_GAMES) >= 0 &&
                                                              !items_hold(items, n, ids, "timber"));
        check("which holds it", home_folder_order(ids, 3, HOME_FOLDER_GAMES, order) == 1 &&
                                    strcmp(ids[order[0]], "timber") == 0);
    }
    {
        /* A shell built without Zabbix (-DPOCKETOS_WITH_ZABBIX=OFF): Apps is
         * one app shorter and still in its place. */
        static const char *const ids[] = { "radio", "system", "settings", "photo", "vision", "terminal" };

        n = home_root_order(ids, 6, items, count);
        check("without Zabbix the Apps cell is still after the essentials",
              n == 3 && folder_place(items, n, HOME_FOLDER_APPS) == 2 && items_hold(items, n, ids, "terminal") &&
                  items_hold(items, n, ids, "settings") && !items_hold(items, n, ids, "system"));
        check("and holds what is installed, in its order",
              home_folder_order(ids, 6, HOME_FOLDER_APPS, order) == 3 && strcmp(ids[order[0]], "photo") == 0 &&
                  strcmp(ids[order[1]], "radio") == 0 && strcmp(ids[order[2]], "vision") == 0);
    }
    {
        /* An app that is not installed (a shell built without it) is not in
         * the folder, and one the table does not know is not either. */
        static const char *const ids[] = { "radar", "zeta", "fleet", "clock" };

        n = home_root_order(ids, 4, items, count);
        check("an unknown app still goes to MORE, not to a folder",
              count[HOME_GROUP_MORE] == 1 && items_hold(items, n, ids, "zeta"));
        check("Games holds the two installed games, in the table's order",
              home_folder_order(ids, 4, HOME_FOLDER_GAMES, order) == 2 && strcmp(ids[order[0]], "fleet") == 0 &&
                  strcmp(ids[order[1]], "radar") == 0);
    }
}

static void folder_input(struct home_folder_layout_in *in, bool landscape, int n)
{
    memset(in, 0, sizeof(*in));
    in->width = landscape ? PANEL_H : PANEL_W;
    in->height = landscape ? PANEL_W : PANEL_H;
    in->landscape = landscape;
    in->inset_bottom = CORNER;
    in->keepout.x = in->width - (landscape ? CORNER_LANDSCAPE_TOP : CORNER) - CLUSTER_W;
    in->keepout.y = CLUSTER_Y;
    in->keepout.w = CLUSTER_W;
    in->keepout.h = CLUSTER_H;
    in->n = n;
}

static void check_folder_layout(const char *name, const struct home_folder_layout_in *in,
                                const struct home_folder_layout *l)
{
    char what[160];
    struct home_rect area = { 0, 0, in->width, l->content_h };
    int ok_inside = 1;
    int ok_overlap = 1;
    int ok_size = 1;
    int j;
    int k;

    for (k = 0; k < in->n; k++) {
        if (!inside(&l->cell[k], &l->panel)) {
            ok_inside = 0;
        }
        if (l->cell[k].w != HOME_TILE_W || l->cell[k].h != HOME_TILE_H) {
            ok_size = 0;
        }
        for (j = 0; j < k; j++) {
            struct home_rect grown = { l->cell[k].x - HOME_GAP + 1, l->cell[k].y - HOME_GAP + 1,
                                       l->cell[k].w + 2 * HOME_GAP - 2, l->cell[k].h + 2 * HOME_GAP - 2 };

            if (overlap(&grown, &l->cell[j])) {
                ok_overlap = 0;
            }
        }
    }
    snprintf(what, sizeof(what), "%s: every door is inside the wall's box", name);
    check(what, ok_inside && l->napps == in->n);
    snprintf(what, sizeof(what), "%s: no two doors overlap, and they keep the gap", name);
    check(what, ok_overlap);
    snprintf(what, sizeof(what), "%s: every door is %d x %d", name, HOME_TILE_W, HOME_TILE_H);
    check(what, ok_size && l->cell_w == HOME_TILE_W);
    snprintf(what, sizeof(what), "%s: the wall is inside the page and centred, the back slab and the title above it", name);
    check(what, inside(&l->panel, &area) && inside(&l->back, &area) && l->back.y + l->back.h <= l->panel.y &&
                    l->title.y + l->title.h <= l->panel.y && l->panel.x == in->width - (l->panel.x + l->panel.w) &&
                    l->panel.x >= HOME_MARGIN);
    snprintf(what, sizeof(what), "%s: the way back is the app header's slab, at the left", name);
    check(what, l->back.w == HOME_BACK_W && l->back.h == HOME_BACK_H && l->back.x < l->title.x &&
                    !overlap(&l->back, &l->title));
    snprintf(what, sizeof(what), "%s: the title keeps clear of the status cluster", name);
    check(what, !overlap(&l->title, &in->keepout) && !overlap(&l->back, &in->keepout) && l->title.w >= 200);
    snprintf(what, sizeof(what), "%s: the count line is clear of the slab, the title, the cluster and the doors", name);
    check(what, l->meta.w >= 200 && l->meta.h >= 19 && !overlap(&l->meta, &l->back) && !overlap(&l->meta, &l->title) &&
                    !overlap(&l->meta, &in->keepout) && !overlap(&l->meta, &l->panel) && inside(&l->meta, &area));
    /* 42 px under a wall that starts inside the bottom corner's square
     * (portrait, 20 px in), 28 under one that does not. */
    snprintf(what, sizeof(what), "%s: the page scrolls exactly when the wall runs past the foot", name);
    check(what, (l->content_h > in->height) ==
                    (l->panel.y + l->panel.h + (l->panel.x >= in->inset_bottom + 12 ? 28 : 42) > in->height));
}

static void test_folder_layout(void)
{
    static const int sizes[] = { 0, 1, 3, 6, 7, 9, 13, 30, 40, HOME_MAX_APPS };
    struct home_folder_layout_in in;
    static struct home_folder_layout l;
    char name[64];
    size_t s;
    int o;

    for (o = 0; o < 2; o++) {
        for (s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
            folder_input(&in, o == 1, sizes[s]);
            snprintf(name, sizeof(name), "%s wall, %d door(s)", o ? "landscape" : "portrait", sizes[s]);
            check(name, home_folder_layout_compute(&in, &l) == 0);
            check_folder_layout(name, &in, &l);
        }
    }
    folder_input(&in, false, 9);
    home_folder_layout_compute(&in, &l);
    check("portrait: Apps' nine doors three across in three rows from 20,116, the page the panel",
          l.cols == 3 && l.panel.x == 20 && l.panel.y == 116 && l.panel.w == HOME_WALL_W &&
              l.panel.h == 3 * HOME_TILE_H + 2 * HOME_GAP && l.cell[8].x == 380 && l.cell[8].y == 116 + 2 * 232 &&
              l.content_h == PANEL_H);
    check("portrait: the count line under the header row, the wall's width", l.meta.x == 20 && l.meta.y == 80 &&
                                                                               l.meta.w == HOME_WALL_W);
    folder_input(&in, true, 9);
    home_folder_layout_compute(&in, &l);
    check("landscape: nine doors are five and four, not six and three, centred, on one screen",
          l.cols == 5 && l.cell[4].y == l.cell[0].y && l.cell[5].y == l.cell[0].y + 232 && l.cell[5].x == l.cell[0].x &&
              l.panel.y == 80 && l.panel.x == (PANEL_H - (5 * 168 + 4 * 12)) / 2 && l.content_h == PANEL_W);
    check("landscape: the count line in the header row, ending at the cluster",
          l.meta.y == l.back.y && l.meta.x + l.meta.w == in.keepout.x - 16 && l.title.x + l.title.w <= l.meta.x);
    folder_input(&in, true, 7);
    home_folder_layout_compute(&in, &l);
    check("landscape: Utilities' seven doors are four and three", l.cols == 4 && l.cell[4].y > l.cell[3].y);
    folder_input(&in, true, 6);
    home_folder_layout_compute(&in, &l);
    check("landscape: six doors on one row", l.cols == 6 && l.cell[5].y == l.cell[0].y && l.content_h == PANEL_W);
    folder_input(&in, true, 30);
    home_folder_layout_compute(&in, &l);
    check("landscape: thirty doors (the picker) are five rows of six and the page scrolls",
          l.cols == HOME_FOLDER_COLUMNS_MAX && l.cell[29].y == l.cell[0].y + 4 * 232 && l.content_h > PANEL_W);
    folder_input(&in, false, 40);
    home_folder_layout_compute(&in, &l);
    check("portrait: forty doors take fourteen rows and the page scrolls", l.cell[39].y == l.cell[0].y + 13 * 232 &&
                                                                             l.content_h > PANEL_H);
    folder_input(&in, false, 0);
    home_folder_layout_compute(&in, &l);
    check("an empty folder is a wall one row tall", l.panel.h == HOME_TILE_H);
    folder_input(&in, false, HOME_MAX_APPS + 1);
    check("more apps than a folder holds is refused", home_folder_layout_compute(&in, &l) < 0);
    check("NULL is refused", home_folder_layout_compute(NULL, &l) < 0);
}

/* ---- favorites ------------------------------------------------------------- */

static void test_favorites(void)
{
    uint8_t order[HOME_MAX_APPS];
    const char *none[HOME_FAVORITES] = { NULL, NULL, NULL };
    const char *some[HOME_FAVORITES] = { "rift", NULL, "calculator" };
    int n;
    int k;
    int same;

    check("three favorite slots", HOME_FAVORITES == 3);
    check("each has its settings key, counted from 1",
          strcmp(home_favorite_key(0), "launcher_favorite_1") == 0 &&
              strcmp(home_favorite_key(2), "launcher_favorite_3") == 0 && !home_favorite_key(-1) &&
              !home_favorite_key(3));
    check("an app id is lower-case letters, digits, _ and -, 1 to 31 of them",
          home_favorite_id_ok("rift") && home_favorite_id_ok("2048") && home_favorite_id_ok("a_b-c") &&
              home_favorite_id_ok("abcdefghijklmnopqrstuvwxyz01234") &&
              !home_favorite_id_ok("abcdefghijklmnopqrstuvwxyz012345") && !home_favorite_id_ok("") &&
              !home_favorite_id_ok(NULL) && !home_favorite_id_ok("Rift") && !home_favorite_id_ok("a b") &&
              !home_favorite_id_ok("../etc") && !home_favorite_id_ok("rift\n"));
    check("an installed app resolves to its place in the registry",
          home_favorite_resolve(registry, NREG, "rift") == 11 && home_favorite_resolve(registry, NREG, "radio") == 0);
    check("an app that is not installed, or no app, does not",
          home_favorite_resolve(registry, NREG, "ghost") < 0 && home_favorite_resolve(registry, NREG, NULL) < 0 &&
              home_favorite_resolve(registry, NREG, "") < 0 && home_favorite_resolve(registry, 0, "rift") < 0);

    /* Favorites stored before DS §47 are app ids, not places, so they still
     * resolve when their app has moved into a folder - and System, which has
     * no place on the launcher any more, still resolves and opens. */
    {
        static const char *const moved[] = { "photo", "vision", "deskbuddy", "wave", "mp3", "video", "zabbix",
                                              "radio", "camera", "clock", "notes", "fleet", "2048", "system",
                                              "terminal", "settings" };
        int ok = 1;

        for (k = 0; k < LEN(moved); k++) {
            int i = home_favorite_resolve(registry, NREG, moved[k]);

            if (i < 0 || strcmp(registry[i], moved[k]) != 0 || home_favorite_check(registry, NREG, none, 1, moved[k]) != 0) {
                printf("     a favorite holding %s no longer resolves\n", moved[k]);
                ok = 0;
            }
        }
        check("a favorite holding an app now in a folder, or System, still resolves to it", ok);
    }

    /* Assign, change, duplicates. */
    check("an empty slot may be given any installed app", home_favorite_check(registry, NREG, none, 0, "rift") == 0 &&
                                                              home_favorite_check(registry, NREG, none, 2, "2048") == 0);
    check("and an app inside any folder",
          home_favorite_check(registry, NREG, none, 1, "calculator") == 0 &&
              home_favorite_check(registry, NREG, none, 1, "photo") == 0 &&
              home_favorite_check(registry, NREG, none, 1, "solitaire") == 0);
    check("a slot may be given what it holds, or changed",
          home_favorite_check(registry, NREG, some, 0, "rift") == 0 &&
              home_favorite_check(registry, NREG, some, 0, "vision") == 0);
    check("but not an app another slot holds (an app is a favorite once)",
          home_favorite_check(registry, NREG, some, 1, "rift") == -2 &&
              home_favorite_check(registry, NREG, some, 0, "calculator") == -2);
    check("nor an app that is not installed, nor a slot out of range",
          home_favorite_check(registry, NREG, none, 0, "ghost") == -1 &&
              home_favorite_check(registry, NREG, none, 3, "rift") == -1 &&
              home_favorite_check(registry, NREG, none, -1, "rift") == -1 &&
              home_favorite_check(registry, NREG, none, 0, NULL) == -1);
    check("nor a folder", home_favorite_check(registry, NREG, none, 0, "apps") == -1 &&
                              home_favorite_check(registry, NREG, none, 0, "games") == -1);

    /* The picker's list. */
    n = home_favorite_candidates(registry, NREG, none, 0, order);
    same = n == NPLACED;
    for (k = 0; same && k < n; k++) {
        same = strcmp(registry[order[k]], launcher_order[k]) == 0;
    }
    check("with nothing set the picker offers every app but System, once, in launcher order, folders' apps too",
          same);
    n = home_favorite_candidates(registry, NREG, some, 1, order);
    same = n == NPLACED - 2;
    for (k = 0; k < n; k++) {
        same = same && strcmp(registry[order[k]], "rift") != 0 && strcmp(registry[order[k]], "calculator") != 0 &&
               strcmp(registry[order[k]], "system") != 0;
    }
    check("it leaves out what the other slots hold", same);
    n = home_favorite_candidates(registry, NREG, some, 0, order);
    same = n == NPLACED - 1;
    for (k = 0; k < n; k++) {
        same = same && strcmp(registry[order[k]], "calculator") != 0;
    }
    check("but offers the slot's own app (choosing it changes nothing)",
          same && home_favorite_resolve(registry, NREG, "rift") >= 0 && strcmp(registry[order[1]], "rift") == 0);
    {
        /* A slot holding System, kept from before DS §47: the picker for it
         * offers everything else, and the slot keeps System until changed. */
        const char *with_system[HOME_FAVORITES] = { "system", NULL, NULL };

        n = home_favorite_candidates(registry, NREG, with_system, 1, order);
        same = n == NPLACED;
        for (k = 0; k < n; k++) {
            same = same && strcmp(registry[order[k]], "system") != 0;
        }
        check("a slot holding System is not disturbed: the picker never offers System", same);
        check("and another slot may not take it while one holds it",
              home_favorite_check(registry, NREG, with_system, 1, "system") == -2);
    }
    {
        /* Not launchable (NULL), twice in the registry, unknown to the table,
         * not an id. */
        static const char *const ids[] = { "radio", NULL, "radio", "zeta", "Bad Id", "notes" };

        n = home_favorite_candidates(ids, 6, none, 0, order);
        check("an app is offered once, a non-launchable entry or a bad id never, an unknown app under MORE",
              n == 3 && strcmp(ids[order[0]], "radio") == 0 && strcmp(ids[order[1]], "notes") == 0 &&
                  strcmp(ids[order[2]], "zeta") == 0);
        check("resolving steps over a non-launchable entry", home_favorite_resolve(ids, 6, "notes") == 5);
    }
    {
        const char *all3[HOME_FAVORITES] = { "radio", "notes", "zeta" };
        static const char *const ids[] = { "radio", "notes", "zeta" };

        check("with three apps, all favorites, the third slot is offered only its own",
              home_favorite_candidates(ids, 3, all3, 2, order) == 1 && strcmp(ids[order[0]], "zeta") == 0);
    }

    /* The launcher's page: the favorites are cells 0..2 - what everything
     * that names a cell by number expects - and the wall's last row, nearest
     * the thumb, in both orientations (DS §69.2). */
    {
        struct home_item items[HOME_MAX_APPS];
        uint8_t count[HOME_GROUP_COUNT];
        struct home_layout_in in;
        struct home_layout l;
        int o;

        n = home_root_order(registry, NREG, items, count);
        for (o = 0; o < 2; o++) {
            bool land = o == 1;
            const char *name = land ? "landscape, favorites" : "portrait, favorites";
            char what[160];
            int last = 1;

            input(&in, land, count, 0);
            home_layout_groups(&in, count);
            snprintf(what, sizeof(what), "%s: the favorites and the groups", name);
            check(what, in.ngroups == HOME_GROUP_COUNT + 1 && in.count[0] == HOME_FAVORITES &&
                            in.count[1] == count[HOME_GROUP_ESSENTIALS] && in.count[2] == count[HOME_GROUP_FOLDERS] &&
                            in.count[HOME_GROUP_COUNT] == count[HOME_GROUP_MORE]);
            snprintf(what, sizeof(what), "%s: the essentials are the heroes; drawn essentials, folders, MORE, favorites",
                     name);
            check(what, in.hero == 2 && in.norder == 4 && in.order[0] == 1 && in.order[1] == 2 && in.order[2] == 3 &&
                            in.order[3] == 0);
            snprintf(what, sizeof(what), "%s: lays out", name);
            check(what, home_layout_compute(&in, &l) == 0);
            check_layout(name, &in, &l, false, land);
            snprintf(what, sizeof(what), "%s: 10 cells, three favorites and seven places", name);
            check(what, l.napps == HOME_FAVORITES + n && n == 7);
            for (k = 0; k < HOME_FAVORITES; k++) {
                last = last && inside(&l.cell[k], &l.panel[0]) && l.cell[k].y == l.cell[0].y &&
                       (k == 0 || l.cell[k].x > l.cell[k - 1].x);
            }
            for (k = HOME_FAVORITES; k < l.napps; k++) {
                last = last && l.cell[k].y <= l.cell[0].y && (l.cell[k].y < l.cell[0].y || l.cell[k].x < l.cell[0].x);
            }
            snprintf(what, sizeof(what), "%s: the favorites are one row, left to right, under or after every other cell",
                     name);
            check(what, last);
            snprintf(what, sizeof(what), "%s: a favorite is a door like a folder's", name);
            check(what, l.cell[0].w == l.cell[HOME_FAVORITES + 4].w && l.cell[0].h == HOME_TILE_H);
        }
        check("landscape with favorites does not scroll", l.content_h == in.height);
    }
}

/* The doorway (DS §69.13, proposed): the same tiles parted round an opening. */
static void test_doorway(void)
{
    struct home_layout_in in;
    struct home_layout l;
    struct home_layout whole;
    int k;
    int j;
    int clear = 1;
    int same = 1;
    int apart = 1;

    page_input(&in, false, 4, 3, 0);
    home_layout_compute(&in, &whole);
    in.doorway = true;
    check("doorway, portrait: lays out", home_layout_compute(&in, &l) == 0);
    check("doorway, portrait: the opening is the whole width, 216 px, under the heroes",
          is_rect(&l.window, 0, 532, 568, 216) && l.centred && l.date_lines == 1);
    check("doorway, portrait: the heroes from y 80, the folders from 748, the favorites end 32 px over the foot",
          is_rect(&l.cell[3], 20, 80, 258, 220) && is_rect(&l.cell[6], 290, 312, 258, 220) &&
              is_rect(&l.cell[7], 20, 748, 168, 220) && is_rect(&l.cell[0], 20, 980, 168, 220) &&
              is_rect(&l.cell[2], 380, 980, 168, 220));
    check("doorway, portrait: the time and the date in the opening, and no captions",
          inside(&l.header, &l.window) && inside(&l.date, &l.window) && l.caption[0].w == 0 && l.caption[2].w == 0);
    check("doorway, portrait: Lock and Controls right of the corner's square, left of the cluster, 150 x 64",
          is_rect(&l.lock_button, 30, 6, 150, 64) && is_rect(&l.controls_button, 192, 6, 150, 64) &&
              l.controls_button.x + l.controls_button.w <= in.keepout.x - 16);
    for (k = 0; k < l.napps; k++) {
        clear = clear && !overlap(&l.cell[k], &l.window) && !overlap(&l.cell[k], &l.lock_button) &&
                !overlap(&l.cell[k], &l.controls_button) && !overlap(&l.cell[k], &in.keepout);
        same = same && l.cell[k].w == whole.cell[k].w && l.cell[k].h == whole.cell[k].h;
        for (j = 0; j < k; j++) {
            apart = apart && !overlap(&l.cell[k], &l.cell[j]);
        }
    }
    check("doorway, portrait: no tile in the opening, under a button or under the cluster", clear);
    check("doorway, portrait: every tile the size it is on the whole wall", same && l.napps == whole.napps);
    check("doorway, portrait: no two tiles overlap, and nothing scrolls", apart && l.content_h == in.height);

    page_input(&in, true, 4, 3, 0);
    home_layout_compute(&in, &whole);
    in.doorway = true;
    check("doorway, landscape: lays out", home_layout_compute(&in, &l) == 0);
    check("doorway, landscape: the opening 152 px wide between the leaves, top to bottom",
          is_rect(&l.window, 540, 0, 152, 568) && l.centred && l.date_lines == 2);
    check("doorway, landscape: the heroes at the left edge, the doors at the right",
          is_rect(&l.cell[3], 12, 80, 258, 220) && is_rect(&l.cell[6], 282, 312, 258, 220) &&
              is_rect(&l.cell[7], 692, 80, 168, 220) && is_rect(&l.cell[2], 1052, 312, 168, 220));
    check("doorway, landscape: the time and the date in the opening; the buttons right of the 50 px corner",
          inside(&l.header, &l.window) && inside(&l.date, &l.window) && l.lock_button.x == 50 &&
              l.lock_button.y == 6 && l.controls_button.x == 212);
    in.inset_top = 0;
    home_layout_compute(&in, &whole);
    check("doorway, landscape, a rectangular panel: the same layout, so the launcher does not move with the corners",
          memcmp(&l, &whole, sizeof(l)) == 0);
    clear = same = apart = 1;
    for (k = 0; k < l.napps; k++) {
        clear = clear && !overlap(&l.cell[k], &l.window) && !overlap(&l.cell[k], &l.lock_button) &&
                !overlap(&l.cell[k], &l.controls_button) && !overlap(&l.cell[k], &in.keepout);
        same = same && l.cell[k].w == whole.cell[k].w && l.cell[k].h == whole.cell[k].h;
        for (j = 0; j < k; j++) {
            apart = apart && !overlap(&l.cell[k], &l.cell[j]);
        }
    }
    check("doorway, landscape: no tile in the opening, under a button or under the cluster", clear);
    check("doorway, landscape: every tile the size it is on the whole wall, none overlapping",
          same && apart && l.content_h == in.height);

    /* Where the opening would be too small, the wall is whole. */
    page_input(&in, false, 4, 3, 0);
    in.height = 1100;
    home_layout_compute(&in, &whole);
    in.doorway = true;
    home_layout_compute(&in, &l);
    check("doorway on a short area: no opening, the whole wall as without it",
          l.window.w == 0 && !l.centred && memcmp(&l, &whole, sizeof(l)) == 0);
    page_input(&in, false, 4, 6, 0);
    home_layout_compute(&in, &whole);
    in.doorway = true;
    home_layout_compute(&in, &l);
    check("doorway with more places than leave an opening: the whole wall",
          l.window.w == 0 && memcmp(&l, &whole, sizeof(l)) == 0);
}

int main(void)
{
    test_groups();
    test_reference();
    test_growth();
    test_folders();
    test_folder_layout();
    test_favorites();
    test_doorway();
    printf("home_layout_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
