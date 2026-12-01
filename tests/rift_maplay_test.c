/*
 * MAP's marker layout (apps/rift/rift_maplay.h), without a display: what a
 * marker says of a node, what a filter hides, which nodes become one
 * marker, that a cluster does not change while the map is dragged, where
 * names go and that none collides, and that a thousand nodes are laid out
 * within a frame's budget on this machine.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "rift_format.h"
#include "rift_map.h"
#include "rift_maplay.h"
#include "rift_model.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int checks;
static int failed;
static struct rift_model m;
static struct rift_map_layout lay;
static const int64_t NOW = 100LL * 24 * 3600 * 1000;

static void check(const char *name, int ok)
{
    checks++;
    if (ok) {
        printf("ok   %s\n", name);
    } else {
        printf("FAIL %s\n", name);
        failed++;
    }
}

/* A node that said where it is, of a type, heard `ago_ms` ago (-1: never). */
static struct rift_node *node(const char *name, int type, double lat, double lon, int64_t ago_ms)
{
    struct rift_node *n = &m.nodes[m.node_count];

    memset(n, 0, sizeof(*n));
    snprintf(n->key, sizeof(n->key), "%064x", m.node_count + 1);
    snprintf(n->name, sizeof(n->name), "%s", name);
    n->have_name = 1;
    n->type = type;
    n->have_type = type > 0;
    n->lat = lat;
    n->lon = lon;
    n->have_location = !(lat == 0 && lon == 0);
    n->have_heard = ago_ms >= 0;
    n->heard_mono_ms = NOW - (ago_ms >= 0 ? ago_ms : 0);
    m.node_count++;
    return n;
}

static int32_t name_w(void *ctx, const struct rift_node *n)
{
    (void)ctx;
    return (int32_t)strlen(n->name) * 9 + 2; /* a 9 px monospace */
}

static int is_fav(void *ctx, const struct rift_node *n)
{
    return ctx && n == ctx;
}

static struct rift_map_layout_in in_for(const struct rift_map_view *v)
{
    struct rift_map_layout_in in;

    memset(&in, 0, sizeof(in));
    in.model = &m;
    in.view = v;
    in.now_ms = NOW;
    in.name_w = name_w;
    in.line_h = 18;
    in.labels_max = RIFT_MAPLAY_LABELS_MAX;
    return in;
}

static const struct rift_map_mark *mark_of(const struct rift_node *n)
{
    int k = lay.mark_of[n - m.nodes];

    return k >= 0 ? &lay.mark[k] : NULL;
}

static int boxes_overlap(const struct rift_map_label *a, const struct rift_map_label *b)
{
    return a->x1 <= b->x2 && a->x2 >= b->x1 && a->y1 <= b->y2 && a->y2 >= b->y1;
}

/* No two names overlap, none is over a marker that is not its own, none
 * leaves the area, none is in a reserved box. */
static int names_clean(const struct rift_map_layout_in *in, int allow_selected)
{
    int i;
    int j;

    for (i = 0; i < lay.labels; i++) {
        const struct rift_map_label *a = &lay.label[i];
        int forced = allow_selected && (lay.mark[a->mark].flags & RIFT_MARK_SELECTED);

        if (!forced && (a->x1 < 0 || a->y1 < 0 || a->x2 > in->view->w || a->y2 > in->view->h)) {
            return 0;
        }
        for (j = i + 1; j < lay.labels; j++) {
            if (boxes_overlap(a, &lay.label[j]) && !forced &&
                !(allow_selected && (lay.mark[lay.label[j].mark].flags & RIFT_MARK_SELECTED))) {
                return 0;
            }
        }
        for (j = 0; j < lay.marks && !forced; j++) {
            const struct rift_map_mark *k = &lay.mark[j];

            if (j != a->mark && k->x - 8 <= a->x2 && k->x + 8 >= a->x1 && k->y - 8 <= a->y2 && k->y + 8 >= a->y1) {
                return 0;
            }
        }
        for (j = 0; j < in->nreserved && !forced; j++) {
            const struct rift_map_box *r = &in->reserved[j];

            if (r->x1 <= a->x2 && r->x2 >= a->x1 && r->y1 <= a->y2 && r->y2 >= a->y1) {
                return 0;
            }
        }
    }
    return 1;
}

static void what_a_marker_says(void)
{
    struct rift_node *n;

    memset(&m, 0, sizeof(m));
    n = node("A", 1, 60, 10, 0);
    check("a chat node is a companion", rift_map_role_of(n) == RIFT_ROLE_COMPANION);
    n->type = 2;
    check("a repeater a repeater", rift_map_role_of(n) == RIFT_ROLE_REPEATER);
    n->type = 3;
    check("a room server a room", rift_map_role_of(n) == RIFT_ROLE_ROOM);
    n->type = 4;
    check("a sensor a sensor", rift_map_role_of(n) == RIFT_ROLE_SENSOR);
    n->have_type = 0;
    check("a node that never said its type is drawn as a companion, not guessed to be more",
          rift_map_role_of(n) == RIFT_ROLE_COMPANION);
    n->type = 99;
    n->have_type = 1;
    check("and so is a type this build does not know", rift_map_role_of(n) == RIFT_ROLE_COMPANION);

    n->heard_mono_ms = NOW - 59 * 60 * 1000;
    check("heard within the hour is fresh", rift_map_age_of(n, NOW) == RIFT_AGE_FRESH);
    n->heard_mono_ms = NOW - 61 * 60 * 1000;
    check("an hour on it is quiet", rift_map_age_of(n, NOW) == RIFT_AGE_QUIET);
    n->heard_mono_ms = NOW - RIFT_STALE_MS - 1000;
    check("past twelve hours it is stale, at the boundary NODES uses",
          rift_map_age_of(n, NOW) == RIFT_AGE_STALE && rift_node_is_stale(n, NOW));
    n->have_heard = 0;
    check("a node never heard by this device is not fresh, and not called stale",
          rift_map_age_of(n, NOW) == RIFT_AGE_QUIET);
}

static void what_a_filter_hides(void)
{
    struct rift_map_filter f;
    struct rift_node *rpt;
    struct rift_node *chat;
    struct rift_node *old;
    struct rift_node *never;

    memset(&m, 0, sizeof(m));
    rpt = node("RPT", 2, 60, 10, 1000);
    chat = node("CHAT", 1, 60, 10.1, 2 * 3600 * 1000);
    old = node("OLD", 2, 60, 10.2, 20LL * 3600 * 1000);
    never = node("NEVER", 4, 60, 10.3, -1);
    memset(&f, 0, sizeof(f));
    check("no filter hides nothing", !rift_map_filter_active(&f) && rift_map_filter_passes(&f, rpt, NOW, 0) &&
                                         rift_map_filter_passes(&f, old, NOW, 0) &&
                                         rift_map_filter_passes(&f, never, NOW, 0));
    f.roles = 1u << RIFT_ROLE_REPEATER;
    check("repeaters only: the repeaters, fresh or stale", rift_map_filter_active(&f) &&
                                                               rift_map_filter_passes(&f, rpt, NOW, 0) &&
                                                               rift_map_filter_passes(&f, old, NOW, 0) &&
                                                               !rift_map_filter_passes(&f, chat, NOW, 0) &&
                                                               !rift_map_filter_passes(&f, never, NOW, 0));
    f.roles = (1u << RIFT_ROLE_COMPANION) | (1u << RIFT_ROLE_SENSOR);
    check("two roles together", rift_map_filter_passes(&f, chat, NOW, 0) && rift_map_filter_passes(&f, never, NOW, 0) &&
                                    !rift_map_filter_passes(&f, rpt, NOW, 0));
    f.roles = 0;
    f.heard = 1;
    check("heard within twelve hours: not the stale one, and not one never heard",
          rift_map_filter_passes(&f, rpt, NOW, 0) && rift_map_filter_passes(&f, chat, NOW, 0) &&
              !rift_map_filter_passes(&f, old, NOW, 0) && !rift_map_filter_passes(&f, never, NOW, 0));
    f.heard = 2;
    check("heard within the hour: only the fresh", rift_map_filter_passes(&f, rpt, NOW, 0) &&
                                                       !rift_map_filter_passes(&f, chat, NOW, 0));
    f.heard = 0;
    f.favourites_only = 1;
    check("favourites only", rift_map_filter_passes(&f, chat, NOW, 1) && !rift_map_filter_passes(&f, chat, NOW, 0));
}

static int inside(const struct rift_map_mark *k, const struct rift_map_view *v)
{
    return k->x >= 0 && k->y >= 0 && k->x < v->w && k->y < v->h;
}

static void clusters(void)
{
    struct rift_map_view v;
    struct rift_map_layout_in in;
    struct rift_node *a;
    struct rift_node *b;
    struct rift_node *c;
    struct rift_node *far;
    struct rift_node *nowhere;
    int members[8];
    int n;
    int before;
    int same = 1;
    int i;

    memset(&m, 0, sizeof(m));
    /* Three within a hundred metres of each other in Oslo, one 8 km east,
     * one that never said where it is. */
    a = node("RPT-A", 2, 59.91390, 10.75220, 5000);
    b = node("B", 1, 59.91430, 10.75300, 1000);
    c = node("C", 1, 59.91350, 10.75140, 9000);
    far = node("FAR", 1, 59.9139, 10.8950, 2000);
    nowhere = node("NOWHERE", 1, 0, 0, 100);
    rift_map_fit(&v, &m, 600, 500);
    rift_maplay_reset(&lay);
    in = in_for(&v);
    rift_maplay_build(&lay, &in);
    check("only nodes that said where they are are placed", lay.located == 4 && lay.passing == 4 &&
                                                                lay.mark_of[nowhere - m.nodes] == -1);
    check("three on top of each other are one marker, the fourth its own", lay.marks == 2 && lay.clusters == 1 &&
                                                                               lay.clustered == 3);
    check("the cluster says how many", mark_of(a) && mark_of(a) == mark_of(b) && mark_of(b) == mark_of(c) &&
                                           mark_of(a)->count == 3);
    check("and stands for its most lately heard node", mark_of(a)->node == (int)(b - m.nodes) &&
                                                           mark_of(a)->age == RIFT_AGE_FRESH);
    check("and says there is a repeater in it", (mark_of(a)->flags & RIFT_MARK_REPEATERS) != 0);
    check("a node by itself is not a cluster", mark_of(far) && mark_of(far)->count == 1 &&
                                                   !(mark_of(far)->flags & RIFT_MARK_REPEATERS));
    n = rift_maplay_members(&lay, &m, lay.mark_of[a - m.nodes], members, 8);
    check("its members are named, most lately heard first",
          n == 3 && members[0] == (int)(b - m.nodes) && members[1] == (int)(a - m.nodes) &&
              members[2] == (int)(c - m.nodes));
    check("a list too short for them keeps the most lately heard",
          rift_maplay_members(&lay, &m, lay.mark_of[a - m.nodes], members, 2) == 2 &&
              members[0] == (int)(b - m.nodes) && members[1] == (int)(a - m.nodes));
    check("a cluster has no name; the node by itself has", mark_of(a)->label == -1 && mark_of(far)->label >= 0);
    check("a tap on the cluster finds it, and one far from both nothing",
          rift_maplay_hit(&lay, mark_of(a)->x + 6, mark_of(a)->y - 5, 28) == lay.mark_of[a - m.nodes] &&
              rift_maplay_hit(&lay, 300, 20, 28) == -1);

    /* The selected node is never inside a cluster. */
    in.selected = c;
    rift_maplay_build(&lay, &in);
    check("the selected node comes out of its cluster, and is named",
          lay.marks == 3 && mark_of(c)->count == 1 && (mark_of(c)->flags & RIFT_MARK_SELECTED) &&
              mark_of(c)->label >= 0 && mark_of(a)->count == 2);
    check("a tap there finds the node rather than the cluster beside it",
          rift_maplay_hit(&lay, mark_of(c)->x, mark_of(c)->y, 28) == lay.mark_of[c - m.nodes]);
    in.selected = NULL;
    {
        uint8_t pinned[RIFT_MAX_NODES];

        memset(pinned, 0, sizeof(pinned));
        pinned[a - m.nodes] = 1;
        in.pinned = pinned;
        rift_maplay_build(&lay, &in);
        check("nor is a node a route or a path is drawn through", mark_of(a)->count == 1 &&
                                                                      (mark_of(a)->flags & RIFT_MARK_PINNED) &&
                                                                      mark_of(b)->count == 2);
        in.pinned = NULL;
    }

    /* Zoomed in far enough, they come apart. */
    for (i = 0; i < 12 && v.zoom < RIFT_MAP_ZOOM_MAX; i++) {
        rift_map_zoom(&v, 1);
    }
    rift_map_fit_nodes(&v, &m, (int[]){ 0, 1, 2 }, 3, 600, 500);
    rift_maplay_build(&lay, &in);
    check("zoomed in, nodes a street apart are each their own marker",
          mark_of(a)->count == 1 && mark_of(b)->count == 1 && mark_of(c)->count == 1 && lay.clusters == 0);
    b->lat = a->lat + 0.00002; /* two metres: one mast */
    b->lon = a->lon;
    rift_map_fit_nodes(&v, &m, (int[]){ 0, 1, 2 }, 3, 600, 500);
    while (v.zoom < RIFT_MAP_ZOOM_MAX) {
        rift_map_zoom(&v, 1);
    }
    rift_map_fit_nodes(&v, &m, (int[]){ 0, 1 }, 2, 600, 500);
    rift_maplay_build(&lay, &in);
    check("two on one mast stay one marker at the closest zoom there is, and say they are two",
          v.zoom == RIFT_MAP_ZOOM_MAX && mark_of(a) == mark_of(b) && mark_of(a)->count == 2);

    /* Dragging the map does not change who is in which cluster. */
    memset(&m, 0, sizeof(m));
    for (i = 0; i < 300; i++) {
        char name[16];

        snprintf(name, sizeof(name), "N%d", i);
        node(name, 1 + i % 4, 59.80 + (i % 20) * 0.011 + (i % 7) * 0.0007, 10.50 + (i / 20) * 0.021 + (i % 5) * 0.0009,
             (int64_t)i * 60000);
    }
    rift_map_fit(&v, &m, 1232, 496);
    rift_map_zoom(&v, 1);
    rift_maplay_reset(&lay);
    in = in_for(&v);
    rift_maplay_build(&lay, &in);
    before = lay.clusters;
    {
        static int16_t was[RIFT_MAX_NODES];
        static int size[RIFT_MAX_NODES];
        static int in_area[RIFT_MAX_NODES];
        int step;

        for (step = 0; step < 40 && same; step++) {
            for (i = 0; i < m.node_count; i++) {
                was[i] = lay.mark_of[i];
                size[i] = was[i] >= 0 ? lay.mark[was[i]].count : 0;
                in_area[i] = was[i] >= 0 && inside(&lay.mark[was[i]], &v);
            }
            rift_map_pan(&v, 7, -3);
            rift_maplay_build(&lay, &in);
            for (i = 0; i < m.node_count && same; i++) {
                /* A node whose marker is in view before and after is in one of the same size. */
                if (was[i] >= 0 && lay.mark_of[i] >= 0 && in_area[i] && inside(&lay.mark[lay.mark_of[i]], &v)) {
                    same = lay.mark[lay.mark_of[i]].count == size[i];
                }
            }
        }
    }
    check("300 nodes make clusters", before > 0 && lay.marks < 300);
    check("and a cluster keeps its members while the map is dragged (40 steps)", same);
    check("every node in view is in exactly one marker",
          lay.clustered + (lay.marks - lay.clusters) >= lay.in_view);
}

static void names(void)
{
    struct rift_map_view v;
    struct rift_map_layout_in in;
    struct rift_node *sel;
    struct rift_node *rpt;
    struct rift_node *fav;
    int placed_before;
    int sides_kept = 1;
    int i;

    memset(&m, 0, sizeof(m));
    /* Six columns of ten, a marker's width or two apart at the fitted zoom. */
    for (i = 0; i < 60; i++) {
        char name[24];

        snprintf(name, sizeof(name), "N-%03d", i);
        node(name, 1, 59.70 + (i % 10) * 0.04, 10.40 + (i / 10) * 0.09, (int64_t)(i + 1) * 3600 * 1000);
    }
    rpt = &m.nodes[31];
    rpt->type = 2;
    fav = &m.nodes[47];
    sel = &m.nodes[59]; /* the least lately heard of them all */
    rift_map_fit(&v, &m, 568, 1000);
    rift_maplay_reset(&lay);
    in = in_for(&v);
    in.selected = sel;
    in.fav = is_fav;
    in.ctx = fav;
    in.reserved[0] = (struct rift_map_box){ 0, 0, 380, 72 };
    in.reserved[1] = (struct rift_map_box){ 568 - 72, 0, 568, 200 };
    in.nreserved = 2;
    rift_maplay_build(&lay, &in);
    check("many nodes: some are named, not all, and never more than the limit",
          lay.labels > 5 && lay.labels <= RIFT_MAPLAY_LABELS_MAX && lay.labels < lay.marks);
    check("no name is over another, over a marker, off the map or under a control", names_clean(&in, 1));
    check("the selected node is named whatever else is", mark_of(sel) && mark_of(sel)->label >= 0);
    check("a favourite and a repeater are named before the rest",
          mark_of(fav) && mark_of(fav)->label >= 0 && mark_of(rpt) && mark_of(rpt)->label >= 0);
    check("and the most lately heard before the long silent",
          mark_of(&m.nodes[0])->label >= 0 || mark_of(&m.nodes[0])->count > 1);

    /* The same view again, and a small drag: names stay on their side. */
    placed_before = lay.labels;
    {
        static int8_t side[RIFT_MAX_NODES];

        memcpy(side, lay.side_of, sizeof(side));
        rift_map_pan(&v, 3, 2);
        rift_maplay_build(&lay, &in);
        for (i = 0; i < lay.labels; i++) {
            int node_i = lay.mark[lay.label[i].mark].node;

            if (side[node_i] >= 0 && lay.label[i].side != side[node_i]) {
                sides_kept = 0;
            }
        }
    }
    check("after a small drag the names are where they were, not on another side",
          sides_kept && abs(lay.labels - placed_before) <= 2 && names_clean(&in, 1));

    in.labels_max = 3;
    rift_maplay_build(&lay, &in);
    check("a smaller limit is kept", lay.labels == 3);
    in.name_w = NULL;
    rift_maplay_build(&lay, &in);
    check("with no way to measure a name, none is placed", lay.labels == 0 && lay.marks > 0);
}

static void filtered(void)
{
    struct rift_map_view v;
    struct rift_map_layout_in in;
    struct rift_node *rpt;
    struct rift_node *chat;

    memset(&m, 0, sizeof(m));
    rpt = node("RPT", 2, 59.95, 10.60, 1000);
    chat = node("CHAT", 1, 59.90, 10.80, 1000);
    rift_map_fit(&v, &m, 600, 500);
    rift_maplay_reset(&lay);
    in = in_for(&v);
    in.filter.roles = 1u << RIFT_ROLE_REPEATER;
    rift_maplay_build(&lay, &in);
    check("a filter hides what it does not want, and counts what there is",
          lay.located == 2 && lay.passing == 1 && lay.marks == 1 && mark_of(rpt) && !mark_of(chat));
    in.selected = chat;
    rift_maplay_build(&lay, &in);
    check("but never the node the reader has selected", lay.marks == 2 && mark_of(chat) &&
                                                            (mark_of(chat)->flags & RIFT_MARK_SELECTED));
}

static double ms_since(const struct timespec *t0)
{
    struct timespec t1;

    clock_gettime(CLOCK_MONOTONIC, &t1);
    return (t1.tv_sec - t0->tv_sec) * 1000.0 + (t1.tv_nsec - t0->tv_nsec) / 1e6;
}

static void dense(void)
{
    struct rift_map_view v;
    struct rift_map_layout_in in;
    struct timespec t0;
    unsigned seed = 7;
    double spent;
    int i;

    memset(&m, 0, sizeof(m));
    for (i = 0; i < RIFT_MAX_NODES; i++) {
        char name[24];

        seed = seed * 1103515245u + 12345u;
        snprintf(name, sizeof(name), "MESH-%04d-%c", i, 'A' + (int)(seed % 26));
        /* A town's worth: most within a few kilometres, some far out. */
        node(name, 1 + (int)((seed >> 8) % 4), 59.90 + ((int)((seed >> 4) % 2000) - 1000) / 20000.0,
             10.75 + ((int)((seed >> 14) % 2000) - 1000) / 10000.0, (int64_t)((seed >> 3) % (30 * 3600)) * 1000);
    }
    rift_map_fit(&v, &m, 1232, 496);
    rift_maplay_reset(&lay);
    in = in_for(&v);
    in.selected = &m.nodes[500];
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (i = 0; i < 50; i++) {
        rift_map_pan(&v, 5, 1);
        rift_maplay_build(&lay, &in);
    }
    spent = ms_since(&t0) / 50.0;
    printf("     %d located nodes: %d markers (%d clusters holding %d), %d names, %.3f ms a layout\n", lay.located,
           lay.marks, lay.clusters, lay.clustered, lay.labels, spent);
    check("a thousand nodes: every one in a marker or out of view", lay.located == RIFT_MAX_NODES &&
                                                                       lay.clustered + (lay.marks - lay.clusters) >=
                                                                           lay.in_view);
    check("far fewer markers than nodes", lay.marks < 500 && lay.clusters > 50);
    check("their names still clean", names_clean(&in, 1) && lay.labels > 0);
    check("laid out well inside a frame on this machine (under 5 ms)", spent < 5.0);
    for (i = 0; i < RIFT_MAP_ZOOM_MAX; i++) {
        rift_map_zoom(&v, -1);
        rift_maplay_build(&lay, &in);
    }
    check("the whole world at once: one town, a marker or two", lay.marks >= 1 && lay.marks <= 6);
}

int main(void)
{
    what_a_marker_says();
    what_a_filter_hides();
    clusters();
    names();
    filtered();
    dense();
    printf("     a layout is %zu KB, kept for as long as MAP is\n", sizeof(struct rift_map_layout) / 1024);
    printf("rift_maplay_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
