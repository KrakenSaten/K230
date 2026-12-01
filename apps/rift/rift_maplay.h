/*
 * MAP's marker layout: which located nodes a view shows, which of them are
 * drawn as one marker because they would sit on top of each other, and
 * where each marker's name goes so that no two names and no name and
 * marker collide. No LVGL and no I/O: the width of a name is asked of the
 * caller. Host-tested by tests/rift_maplay_test.c, drawn by
 * ui/rift_map_draw.c.
 *
 * WHAT A MARKER SAYS. Its shape is the node's advertised type (a square
 * repeater, a round companion, a diamond room server, a triangle sensor),
 * and how it is filled is how lately this device heard the node: within the
 * hour, within twelve (RIFT_STALE_MS, the boundary NODES uses), or not.
 * Neither is ever carried by colour alone. Both are what the node said and
 * when it was heard - not a measurement of where it is or whether it can be
 * reached.
 *
 * CLUSTERS. Nodes whose markers would overlap are drawn as one, with their
 * number. Cells are fixed to the world at each zoom, not to the screen, so
 * a cluster does not change while the map is dragged. The selected node and
 * the nodes a route or an observed path is drawn through are never taken
 * into a cluster: what the reader is working on stays visible.
 *
 * NAMES. Placed in order of what matters - the selected node, pinned nodes,
 * favourites, repeaters, then by how lately heard - each on the first of
 * four sides where it fits inside the map, clear of the floating controls,
 * of every marker and of every name already placed. A name that fits
 * nowhere is left out: the marker is a tap away. A name keeps the side it
 * had last time when that still fits, so names do not jump as the map moves.
 *
 * Only nodes whose adverts carried a valid location are placed, as in
 * rift_map.h; a filter hides, it never invents.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef RIFT_MAPLAY_H
#define RIFT_MAPLAY_H

#include "rift_map.h"
#include "rift_model.h"

#include <stdint.h>

/* A cluster's cell, in pixels at the view's zoom; markers nearer than
 * RIFT_MAPLAY_MERGE_PX are one marker whatever cell they are in. */
#define RIFT_MAPLAY_CELL_PX 44
#define RIFT_MAPLAY_MERGE_PX 26
/* A marker's box, for a name to keep clear of and a tap to land in. */
#define RIFT_MAPLAY_MARK_PX 22
#define RIFT_MAPLAY_LABELS_MAX 40
/* Names are tried for this many markers at most, the most important first. */
#define RIFT_MAPLAY_LABEL_TRIES 160
#define RIFT_MAPLAY_RESERVED_MAX 6
/* Heard within this long: fresh. */
#define RIFT_MAPLAY_FRESH_MS (60 * 60 * 1000LL)

enum rift_map_role {
    RIFT_ROLE_COMPANION = 0, /* ADV_TYPE_CHAT, and a node that never said its type */
    RIFT_ROLE_REPEATER,
    RIFT_ROLE_ROOM,
    RIFT_ROLE_SENSOR,
    RIFT_ROLE_COUNT
};

enum rift_map_age {
    RIFT_AGE_FRESH = 0, /* heard within RIFT_MAPLAY_FRESH_MS */
    RIFT_AGE_QUIET,     /* within RIFT_STALE_MS, or never heard by this device */
    RIFT_AGE_STALE      /* not heard for RIFT_STALE_MS */
};

/* What of the located nodes is shown. All zero shows them all. */
struct rift_map_filter {
    unsigned roles;      /* a bit per enum rift_map_role; 0: every role */
    int heard;           /* 0: whenever, 1: within RIFT_STALE_MS, 2: within the hour */
    int favourites_only; /* only nodes for which fav(ctx, node) says so */
};

#define RIFT_MARK_SELECTED 0x01u
#define RIFT_MARK_PINNED 0x02u
#define RIFT_MARK_FAVOURITE 0x04u
#define RIFT_MARK_REPEATERS 0x08u /* a cluster with a repeater in it */

struct rift_map_mark {
    int32_t x;      /* relative to the area's top left */
    int32_t y;
    int node;       /* the node (index in m->nodes), or a cluster's most lately heard */
    int count;      /* 1: a node; more: a cluster of that many */
    uint8_t role;   /* enum rift_map_role (a cluster: of `node`) */
    uint8_t age;    /* enum rift_map_age (a cluster: of its most lately heard) */
    uint8_t flags;
    int8_t label;   /* its name's place in label[], or -1 */
};

struct rift_map_label {
    int mark;
    int32_t x1;     /* the text's box, relative to the area's top left */
    int32_t y1;
    int32_t x2;
    int32_t y2;
    uint8_t side;   /* 0 right, 1 left, 2 below, 3 above */
};

struct rift_map_box {
    int32_t x1;
    int32_t y1;
    int32_t x2;
    int32_t y2;
};

struct rift_map_layout_in {
    const struct rift_model *model;
    const struct rift_map_view *view;
    struct rift_map_filter filter;
    int64_t now_ms;
    const struct rift_node *selected; /* never clustered, named first; or NULL */
    /* pinned[i] != 0: node i is part of what is drawn over the map (a route,
     * an observed path): never clustered. NULL: none. */
    const uint8_t *pinned;
    /* Whether a node is a favourite, or NULL. */
    int (*fav)(void *ctx, const struct rift_node *n);
    /* The width in pixels of a node's name as drawn; NULL: no names. */
    int32_t (*name_w)(void *ctx, const struct rift_node *n);
    void *ctx;
    int32_t line_h;                 /* a name's height */
    int labels_max;                 /* at most RIFT_MAPLAY_LABELS_MAX */
    /* Where no name may go: the floating controls. */
    struct rift_map_box reserved[RIFT_MAPLAY_RESERVED_MAX];
    int nreserved;
};

struct rift_map_layout {
    struct rift_map_mark mark[RIFT_MAX_NODES];
    int marks;
    struct rift_map_label label[RIFT_MAPLAY_LABELS_MAX];
    int labels;
    /* Which marker each node went into, or -1: no location, filtered out, or
     * out of view. */
    int16_t mark_of[RIFT_MAX_NODES];
    /* The side each node's name last took (0..3), or -1. Kept from one
     * layout to the next; set all to -1 before the first. */
    int8_t side_of[RIFT_MAX_NODES];
    int located;   /* nodes with a location */
    int passing;   /* of those, the ones the filter lets through */
    int in_view;   /* of those, the ones inside the area */
    int clusters;  /* markers that stand for more than one node */
    int clustered; /* nodes inside them */
};

/* Clear a layout before its first use (no marks, no side remembered). */
void rift_maplay_reset(struct rift_map_layout *l);
/* Lay the view out. Everything in `out` but side_of is written anew. */
void rift_maplay_build(struct rift_map_layout *out, const struct rift_map_layout_in *in);

/* The marker nearest (x, y) and within radius pixels, or -1. A node's own
 * marker is preferred to a cluster at the same distance. */
int rift_maplay_hit(const struct rift_map_layout *l, double x, double y, double radius);
/* The nodes of marker `mark`, most lately heard first: their indices into
 * `out`, at most max. Returns how many. */
int rift_maplay_members(const struct rift_map_layout *l, const struct rift_model *m, int mark, int *out,
                        int max);

enum rift_map_role rift_map_role_of(const struct rift_node *n);
enum rift_map_age rift_map_age_of(const struct rift_node *n, int64_t now_ms);
/* Whether the filter lets a node through (location apart). */
int rift_map_filter_passes(const struct rift_map_filter *f, const struct rift_node *n, int64_t now_ms,
                           int favourite);
/* Whether the filter hides anything at all. */
int rift_map_filter_active(const struct rift_map_filter *f);

#endif
