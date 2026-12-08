/*
 * The DOORS launcher's geometry (DS §69, Launcher 2.0), as a pure function
 * of the content area and the group sizes. No LVGL, so the host suite can
 * hold the layout to its rules in every orientation and for app sets that
 * do not exist yet.
 *
 * The launcher is a wall of door tiles (tile.h): every place is a picture
 * 220 px tall - a door 168 px wide, or a hero 258 px wide for the group
 * that leads the page (the essentials). The tiles are never scaled; the two
 * orientations arrange the same tiles differently:
 *
 *   portrait   the time and the date at the top left; the heroes two
 *              across; then each other group under its caption, three doors
 *              across; Lock and Controls at the foot
 *   landscape  one header row - the time, the date, Lock and Controls -
 *              and under it the heroes two across at the left and the other
 *              groups three across at the right, row for row, the whole
 *              centred; no captions: there is no line for them
 *
 * The groups are drawn in `order` (home_layout_groups: the essentials, the
 * folders, MORE, then the favorites nearest the thumb), which is not the
 * order of the cells: cells 0 .. HOME_FAVORITES-1 stay the favorites, as
 * everything that names a cell by number expects.
 *
 * Nothing is shortened to fit: when the whole does not fit the content area
 * the layout grows past it (content_h > height) and the launcher scrolls.
 * With today's ten places (three favorites, four apps, three folders, DS
 * §47) neither orientation scrolls on the panel.
 *
 * A folder (an app group, "the folders" below) is one tile on this page
 * that stands for several apps; opening it shows a wall of its own, laid
 * out by home_folder_layout_compute().
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOORS_HOME_LAYOUT_H
#define DOORS_HOME_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>

#define HOME_MAX_GROUPS 8
#define HOME_MAX_APPS 48

#define HOME_TILE_W 168         /* a door (tile.h TILE_W; home.c asserts the two agree) */
#define HOME_TILE_H 220
#define HOME_HERO_W 258         /* a hero: (3 doors and their gaps - one gap) / 2 */
#define HOME_GAP 12             /* between tiles */
#define HOME_TILE_COLUMNS 3     /* doors across a wall on the panel in portrait */
#define HOME_HERO_COLUMNS 2
#define HOME_WALL_W (HOME_TILE_COLUMNS * HOME_TILE_W + (HOME_TILE_COLUMNS - 1) * HOME_GAP) /* 528 */
#define HOME_MARGIN 20          /* the wall's side margin on the 568 px panel */
#define HOME_CAPTION_H 26       /* a group's caption line */
#define HOME_GROUP_GAP 14       /* between a group and the next caption */
#define HOME_BUTTON_H 64        /* POCKETUI_TOUCH_MIN */
#define HOME_BUTTON_H_COMPACT 64 /* in the landscape header row: the same target */
#define HOME_BUTTON_W_COMPACT 150
#define HOME_HEADER_H_COMPACT 72 /* the landscape header row */
#define HOME_WINDOW_MIN_H 180   /* the least a doorway's opening may be, portrait: the time, the date, air */
#define HOME_WINDOW_MIN_W 132   /* and landscape: the time in sans 40 */

struct home_rect {
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
};

struct home_layout_in {
    int32_t width;          /* the content area: the whole display but the keyboard (DS §36) */
    int32_t height;
    bool landscape;
    /* What the panel's rounded corners take from the content area's bottom
     * corners (pos_display_rect_insets), so the footer keeps clear of them. */
    int32_t inset_left;
    int32_t inset_right;
    int32_t inset_bottom;
    /* The side of the square the panel's top-left corner may cut (DS §21.1:
     * 30 px in portrait, 50 in landscape). The time and the date start to
     * its right when the wall's margin would put them inside it: on unit A
     * the corner cut text 20 px from the edge. Taken as 30 px at least, so a
     * rectangular panel (0) lays out as the T-Display's does. */
    int32_t inset_top;
    /* The status cluster's widest box, in content coordinates (DS §36): the
     * time, the date's row in landscape, and the landscape buttons keep to
     * its left. w == 0: no cluster. */
    struct home_rect keepout;
    uint8_t ngroups;
    uint8_t count[HOME_MAX_GROUPS]; /* places in each group, in cell order; 0 = group absent */
    /* The group drawn as heroes, counted from 1; 0: none. */
    uint8_t hero;
    /* The order the groups are drawn in, nearest the top first: norder
     * group indices. norder == 0: cell order. */
    uint8_t norder;
    uint8_t order[HOME_MAX_GROUPS];
    /* The doorway composition (DS §69.13): the wall parts round an opening
     * the home photograph shows through, and the time stands in it. Where
     * the opening would be too small the wall is laid out whole, as without
     * it. */
    bool doorway;
};

struct home_layout {
    struct home_rect header;                 /* the time, clear of the status cluster */
    struct home_rect date;                   /* the date: under it in portrait, beside it in landscape */
    struct home_rect caption[HOME_MAX_GROUPS]; /* a group's caption line; w == 0: it has none here */
    struct home_rect panel[HOME_MAX_GROUPS]; /* the box of a group's tiles; w == 0: group absent */
    struct home_rect cell[HOME_MAX_APPS];    /* every place, group by group in cell order, in content coordinates */
    struct home_rect lock_button;
    struct home_rect controls_button;
    bool compact;                            /* the one-row header (landscape) */
    /* The doorway's opening, clear of every tile and button; w == 0: the
     * wall is whole. The time and the date are centred in it (`centred`),
     * the date on two lines when the opening is a narrow one (`date_lines`). */
    struct home_rect window;
    bool centred;
    uint8_t date_lines;
    int32_t cell_w;                          /* a door's width */
    int32_t content_h;                       /* > height: the launcher scrolls */
    uint16_t napps;
};

/* 0, or -1 when the input cannot be laid out (too many groups or apps, or
 * an area too small for one tile). */
int home_layout_compute(const struct home_layout_in *in, struct home_layout *out);

/* ---- the groups (DS §31.2) ------------------------------------------------ *
 *
 * Which group an app is shown in, and in what colour, is the shell's
 * decision, not the app's: a table keyed by app id, so no app declares or
 * even knows its group. An app the table does not name is not lost - it is
 * shown under MORE, after the named groups, in registry order - and a group
 * nothing is installed in is simply not drawn.
 *
 * Two groups (DS §47): ESSENTIALS, the apps that stay one tap from home
 * (Terminal, RIFT, Browser, Settings), and FOLDERS, whose apps are all in a
 * folder, so the panel shows the folders' cells (Apps, Utilities, Games).
 *
 * HOME_GROUP_NONE is not a group: the app is a page of another app (System,
 * of Settings; the shell's app_pages table in shell.c) and has no place on
 * the launcher at all - no cell, no folder, not offered as a favorite. It is
 * still installed: a favorite that holds it still opens it.
 */
enum home_group {
    HOME_GROUP_ESSENTIALS = 0,
    HOME_GROUP_FOLDERS,
    HOME_GROUP_MORE,
    HOME_GROUP_COUNT,
    HOME_GROUP_NONE = HOME_GROUP_COUNT
};

/* The package hues, in pos_styles.h enum pos_env_hue order (home.c asserts it). */
enum home_hue {
    HOME_HUE_RADIO = 0,
    HOME_HUE_MESH,
    HOME_HUE_NETWORK,
    HOME_HUE_TOOLS,
    HOME_HUE_AI,
    HOME_HUE_GAMES,
    HOME_HUE_SETTINGS,
    HOME_HUE_FILES,
    HOME_HUE_APPS,
};

/* ---- the folders (app groups) ------------------------------------------- *
 *
 * A folder gathers apps the launcher would otherwise show one by one: its
 * page shows a single cell for all of them, where the first of them would
 * have been (in FOLDERS), and opening that cell shows a page with the apps.
 * Which folder an
 * app is in is the same table's decision as its group and its colour
 * (`folder` below), so a folder is one column of metadata, not a list of
 * exceptions, and an app still neither declares nor knows where it is shown.
 *
 * APPS, UTILITIES and GAMES exist, their cells in that order in FOLDERS
 * (DS §47). Another folder is one more enum value, one more row in the
 * folder table (home_layout.c), a door tile for it
 * (tools/design/gen_launcher_art.py) and its apps' `folder` set - nothing in
 * the launcher itself changes.
 */
enum home_folder {
    HOME_FOLDER_NONE = 0, /* shown on the launcher's own page */
    HOME_FOLDER_GAMES,
    HOME_FOLDER_UTILITIES,
    HOME_FOLDER_APPS,
    HOME_FOLDER_COUNT
};

struct home_folder_def {
    const char *id;        /* stable: its art is tile-<id>, and shell.folder and shell.info name it */
    const char *name;      /* the tile's name and the folder wall's title */
    enum home_hue hue;     /* its family colour: Neon's rim round its tile */
};

struct home_entry {
    const char *id;
    enum home_group group;
    enum home_hue hue;
    enum home_folder folder;
};

const char *home_group_name(enum home_group g);
/* The table's entry for an app id, or NULL: an app the shell has no place for. */
const struct home_entry *home_entry_find(const char *id);
/* Sort n app ids into launcher order: order[k] is the index into ids of the
 * k-th app shown, count[g] how many each group holds. Returns how many were
 * placed (n, or HOME_MAX_APPS if there were more). Folders are not applied:
 * this is every app, as the table orders them - but for HOME_GROUP_NONE's,
 * which are placed nowhere and not counted. */
int home_group_order(const char *const *ids, int n, uint8_t order[HOME_MAX_APPS],
                     uint8_t count[HOME_GROUP_COUNT]);

/* A folder's definition, or NULL for HOME_FOLDER_NONE and anything out of
 * range. */
const struct home_folder_def *home_folder_get(enum home_folder f);
/* The folder with this id, or HOME_FOLDER_NONE. */
enum home_folder home_folder_find(const char *id);

/* One place on the launcher's own page: an app, or a folder standing for its
 * apps. */
struct home_item {
    uint8_t folder; /* HOME_FOLDER_NONE: an app, ids[index]; else this folder */
    uint8_t index;
};

/* The launcher's own page, in order: home_group_order's, except that every
 * app in a folder is left out and the folder takes one place instead, where
 * its first installed app would have been. A folder with no installed app
 * is not there at all; one with a single app is still a folder, so an app
 * is always found in the same place. count[g] is the places in each group.
 * Returns how many places. */
int home_root_order(const char *const *ids, int n, struct home_item items[HOME_MAX_APPS],
                    uint8_t count[HOME_GROUP_COUNT]);
/* The installed apps of folder f, in the table's order: order[k] is an index
 * into ids. Returns how many (0 for an empty or unknown folder). */
int home_folder_order(const char *const *ids, int n, enum home_folder f, uint8_t order[HOME_MAX_APPS]);

/* ---- favorites ------------------------------------------------------------- *
 *
 * The first HOME_FAVORITES places on the launcher's own page are the
 * owner's favorites: each empty, or holding one installed app's id. They
 * are a panel of their own above the groups (FAVORITES), the same in both
 * orientations. A favorite is a second way to an app, not a move: the app
 * keeps its own cell, or its folder's.
 *
 * Slots are 0-based here; people, the settings file and shell.* count them
 * from 1. What a slot holds is stored as the app's id under
 * home_favorite_key(slot) in settings.conf (settings.h) by the shell; a
 * stored id that names no installed app (a build without it, a hand-edited
 * file) is shown as an empty slot and opens nothing, and is kept until the
 * slot is given another app or cleared.
 */
#define HOME_FAVORITES 3
#define HOME_FAVORITE_ID_MAX 32 /* an app id, with its terminator */

/* "launcher_favorite_1" .. "launcher_favorite_3", or NULL for a slot out of range. */
const char *home_favorite_key(int slot);
/* Whether id could be an app's id: 1..31 characters of [a-z0-9_-]. */
bool home_favorite_id_ok(const char *id);
/* The index into ids of the installed app id names, or -1 (none, or not an id). */
int home_favorite_resolve(const char *const *ids, int n, const char *id);
/* Whether slot may be given id: 0; -1 when the slot is out of range or id is
 * not an installed app; -2 when another slot holds it already (an app is a
 * favorite once). stored[] is what each slot holds (NULL or "" = empty). */
int home_favorite_check(const char *const *ids, int n, const char *const stored[HOME_FAVORITES], int slot,
                        const char *id);
/* The apps the picker offers for slot, in launcher order (every group, apps
 * in folders included, each once): order[k] is an index into ids. Left out:
 * NULL ids (not launchable), apps another slot holds, and pages of another
 * app (HOME_GROUP_NONE: System). Returns how many. */
int home_favorite_candidates(const char *const *ids, int n, const char *const stored[HOME_FAVORITES], int slot,
                             uint8_t order[HOME_MAX_APPS]);
/* The launcher page's groups for home_layout_compute: the favorites first
 * (HOME_FAVORITES cells, so they are cells 0 .. HOME_FAVORITES-1 and group
 * 0), then count[g] for each group g as group g + 1; the essentials as the
 * heroes; drawn essentials, folders, MORE, favorites. */
void home_layout_groups(struct home_layout_in *in, const uint8_t count[HOME_GROUP_COUNT]);

/* ---- a folder's wall -------------------------------------------------------- *
 *
 * A way back and the folder's name at the top, clear of the status cluster,
 * a line that counts what is on the wall, then the apps' doors: three
 * across in portrait; in landscape up to six across, in rows as even as the
 * count allows (nine are five and four, not six and three), the wall
 * centred. A folder with more apps than fit the screen grows past it and
 * the page scrolls, as the launcher does. The favorites' picker is the same
 * wall.
 */
#define HOME_BACK_W 72          /* the back slab, as the app header's (DS §7) */
#define HOME_BACK_H 56
#define HOME_FOLDER_COLUMNS_MAX 6

struct home_folder_layout_in {
    int32_t width;
    int32_t height;
    bool landscape;
    int32_t inset_bottom;
    struct home_rect keepout; /* the status cluster, as home_layout_in's */
    int n;                    /* apps in the folder */
};

struct home_folder_layout {
    struct home_rect back;
    struct home_rect title;
    struct home_rect meta;    /* the count line: under the header row in portrait, in it in landscape */
    struct home_rect panel;   /* the box of the doors */
    struct home_rect cell[HOME_MAX_APPS];
    int cols;
    int32_t cell_w;
    int32_t content_h; /* > height: the page scrolls */
    uint16_t napps;
};

/* 0, or -1 when the input cannot be laid out (too many apps, or an area too
 * small for one tile). An empty folder lays out as a wall one row tall. */
int home_folder_layout_compute(const struct home_folder_layout_in *in, struct home_folder_layout *out);

#endif
