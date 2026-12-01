/*
 * MAP's marker layout. See rift_maplay.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_maplay.h"

#include "rift_format.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* A pinned marker this far outside the area is still laid out. */
#define EDGE_PX 48
/* Whole cells are laid out or left out, never part of one, and this many
 * cells beyond the area: what a marker in view becomes depends on the cells
 * two away from it (see the merge), so those are always complete, and a
 * cluster does not change as the map is dragged. */
#define EDGE_CELLS 3
/* The cells' hash table: open addressing, never more than half full. */
#define TABLE 2048
/* A cluster's box, for a name to keep clear of. */
#define CLUSTER_PX 34
#define LABEL_GAP 4
#define LABEL_CLEAR 3

struct cell {
    int32_t cx;
    int32_t cy;
    int mark; /* -1: free */
};

/* What a marker is made of while it is being built. One layout at a time:
 * the LVGL thread's, or a test's. */
struct build {
    double sx[RIFT_MAX_NODES];
    double sy[RIFT_MAX_NODES];
    int32_t cx[RIFT_MAX_NODES];
    int32_t cy[RIFT_MAX_NODES];
    int alias[RIFT_MAX_NODES]; /* the marker this one was merged into, or itself */
    int into[RIFT_MAX_NODES];  /* the neighbour it would merge into, or -1 */
    int64_t heard[RIFT_MAX_NODES];
    struct cell table[TABLE];
};

static struct build work;

enum rift_map_role rift_map_role_of(const struct rift_node *n)
{
    if (!n || !n->have_type) {
        return RIFT_ROLE_COMPANION;
    }
    switch (n->type) {
    case 2:
        return RIFT_ROLE_REPEATER;
    case 3:
        return RIFT_ROLE_ROOM;
    case 4:
        return RIFT_ROLE_SENSOR;
    default:
        return RIFT_ROLE_COMPANION;
    }
}

enum rift_map_age rift_map_age_of(const struct rift_node *n, int64_t now_ms)
{
    if (!n || !n->have_heard) {
        return RIFT_AGE_QUIET; /* never heard by this device: not fresh, and not known to be old */
    }
    if (rift_node_is_stale(n, now_ms)) {
        return RIFT_AGE_STALE;
    }
    return now_ms - n->heard_mono_ms <= RIFT_MAPLAY_FRESH_MS ? RIFT_AGE_FRESH : RIFT_AGE_QUIET;
}

int rift_map_filter_active(const struct rift_map_filter *f)
{
    return f && (f->roles != 0 || f->heard != 0 || f->favourites_only != 0);
}

int rift_map_filter_passes(const struct rift_map_filter *f, const struct rift_node *n, int64_t now_ms,
                           int favourite)
{
    if (!f || !n) {
        return n != NULL;
    }
    if (f->roles && !(f->roles & (1u << rift_map_role_of(n)))) {
        return 0;
    }
    if (f->favourites_only && !favourite) {
        return 0;
    }
    if (f->heard) {
        enum rift_map_age age = rift_map_age_of(n, now_ms);

        /* "Heard within" is about being heard: a node never heard is out. */
        if (!n->have_heard || age == RIFT_AGE_STALE || (f->heard >= 2 && age != RIFT_AGE_FRESH)) {
            return 0;
        }
    }
    return 1;
}

void rift_maplay_reset(struct rift_map_layout *l)
{
    if (l) {
        memset(l, 0, sizeof(*l));
        memset(l->mark_of, 0xFF, sizeof(l->mark_of));
        memset(l->side_of, 0xFF, sizeof(l->side_of));
    }
}

/* ---- cells ------------------------------------------------------------------------ */

static unsigned slot_of(int32_t cx, int32_t cy)
{
    uint32_t h = (uint32_t)cx * 73856093u ^ (uint32_t)cy * 19349663u;

    return (h ^ (h >> 13)) & (TABLE - 1);
}

/* The cell's entry, or the free entry where it would go. */
static struct cell *cell_at(int32_t cx, int32_t cy)
{
    unsigned s = slot_of(cx, cy);
    int n;

    for (n = 0; n < TABLE; n++, s = (s + 1) & (TABLE - 1)) {
        struct cell *c = &work.table[s];

        if (c->mark < 0 || (c->cx == cx && c->cy == cy)) {
            return c;
        }
    }
    return NULL; /* never: at most RIFT_MAX_NODES cells in TABLE entries */
}

static int resolve(int mark)
{
    return work.alias[mark]; /* one level: a marker merged into is never itself merged */
}

/* Which of two raw markers the other merges into: the one of more nodes,
 * and between equals the one whose cell comes first. The same answer
 * whatever else is on the map. */
static int outranks(const struct rift_map_layout *l, int a, int b)
{
    if (l->mark[a].count != l->mark[b].count) {
        return l->mark[a].count > l->mark[b].count;
    }
    if (work.cy[a] != work.cy[b]) {
        return work.cy[a] < work.cy[b];
    }
    return work.cx[a] < work.cx[b];
}

/* ---- names ------------------------------------------------------------------------ */

static const struct rift_map_layout *sort_layout;
static const struct rift_model *sort_model;

static long score(const struct rift_map_mark *k)
{
    long s = 0;

    s += (k->flags & RIFT_MARK_SELECTED) ? 1000000L : 0;
    s += (k->flags & RIFT_MARK_PINNED) ? 500000L : 0;
    s += (k->flags & RIFT_MARK_FAVOURITE) ? 200000L : 0;
    s += k->role == RIFT_ROLE_REPEATER ? 100000L : 0;
    s += k->age == RIFT_AGE_FRESH ? 50000L : k->age == RIFT_AGE_QUIET ? 20000L : 0;
    return s;
}

static int by_importance(const void *a, const void *b)
{
    const struct rift_map_mark *ka = &sort_layout->mark[*(const int *)a];
    const struct rift_map_mark *kb = &sort_layout->mark[*(const int *)b];
    const struct rift_node *na = &sort_model->nodes[ka->node];
    const struct rift_node *nb = &sort_model->nodes[kb->node];
    long sa = score(ka);
    long sb = score(kb);
    int64_t ha = na->have_heard ? na->heard_mono_ms : INT64_MIN;
    int64_t hb = nb->have_heard ? nb->heard_mono_ms : INT64_MIN;

    if (sa != sb) {
        return sa > sb ? -1 : 1;
    }
    if (ha != hb) {
        return ha > hb ? -1 : 1;
    }
    return ka->node - kb->node;
}

static int overlap(const struct rift_map_box *a, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    return a->x1 <= x2 && a->x2 >= x1 && a->y1 <= y2 && a->y2 >= y1;
}

static void side_box(const struct rift_map_mark *k, int side, int32_t w, int32_t h, struct rift_map_box *b)
{
    int32_t gap = (k->count > 1 ? CLUSTER_PX : RIFT_MAPLAY_MARK_PX) / 2 + LABEL_GAP;

    switch (side) {
    case 0:
        b->x1 = k->x + gap;
        b->y1 = k->y - h / 2;
        break;
    case 1:
        b->x1 = k->x - gap - w;
        b->y1 = k->y - h / 2;
        break;
    case 2:
        b->x1 = k->x - w / 2;
        b->y1 = k->y + gap;
        break;
    default:
        b->x1 = k->x - w / 2;
        b->y1 = k->y - gap - h;
        break;
    }
    b->x2 = b->x1 + w;
    b->y2 = b->y1 + h;
}

static int box_free(const struct rift_map_layout *l, const struct rift_map_layout_in *in, int mark,
                    const struct rift_map_box *b)
{
    int i;

    if (b->x1 < 2 || b->y1 < 2 || b->x2 > in->view->w - 2 || b->y2 > in->view->h - 2) {
        return 0;
    }
    for (i = 0; i < in->nreserved && i < RIFT_MAPLAY_RESERVED_MAX; i++) {
        if (overlap(&in->reserved[i], b->x1, b->y1, b->x2, b->y2)) {
            return 0;
        }
    }
    for (i = 0; i < l->labels; i++) {
        const struct rift_map_label *p = &l->label[i];

        if (p->x1 - LABEL_CLEAR <= b->x2 && p->x2 + LABEL_CLEAR >= b->x1 && p->y1 - LABEL_CLEAR <= b->y2 &&
            p->y2 + LABEL_CLEAR >= b->y1) {
            return 0;
        }
    }
    for (i = 0; i < l->marks; i++) {
        const struct rift_map_mark *k = &l->mark[i];
        int32_t r = (k->count > 1 ? CLUSTER_PX : RIFT_MAPLAY_MARK_PX) / 2;

        if (i != mark && k->x - r <= b->x2 && k->x + r >= b->x1 && k->y - r <= b->y2 && k->y + r >= b->y1) {
            return 0;
        }
    }
    return 1;
}

static void place_names(struct rift_map_layout *l, const struct rift_map_layout_in *in)
{
    static int order[RIFT_MAX_NODES];
    int max = in->labels_max < RIFT_MAPLAY_LABELS_MAX ? in->labels_max : RIFT_MAPLAY_LABELS_MAX;
    int n = 0;
    int i;

    if (!in->name_w || max <= 0 || in->line_h <= 0) {
        return;
    }
    for (i = 0; i < l->marks; i++) {
        const struct rift_map_mark *k = &l->mark[i];

        if (k->count == 1 && k->x >= 0 && k->y >= 0 && k->x < in->view->w && k->y < in->view->h) {
            order[n++] = i;
        }
    }
    sort_layout = l;
    sort_model = in->model;
    qsort(order, (size_t)n, sizeof(order[0]), by_importance);
    for (i = 0; i < n && i < RIFT_MAPLAY_LABEL_TRIES && l->labels < max; i++) {
        struct rift_map_mark *k = &l->mark[order[i]];
        const struct rift_node *node = &in->model->nodes[k->node];
        int32_t w = in->name_w(in->ctx, node);
        int first = l->side_of[k->node];
        struct rift_map_box b = { 0, 0, 0, 0 };
        int side = -1;
        int t;

        if (w <= 0) {
            continue;
        }
        /* The side it had last, then right, left, below, above. */
        for (t = first >= 0 && first <= 3 ? -1 : 0; t < 4 && side < 0; t++) {
            int s = t < 0 ? first : t;

            if (t >= 0 && s == first) {
                continue;
            }
            side_box(k, s, w, in->line_h, &b);
            if (box_free(l, in, order[i], &b)) {
                side = s;
            }
        }
        if (side < 0 && (k->flags & RIFT_MARK_SELECTED)) {
            /* The selected node is always named: to its right, or to its
             * left when the right runs off the map, over whatever is there. */
            side = k->x + RIFT_MAPLAY_MARK_PX + w < in->view->w ? 0 : 1;
            side_box(k, side, w, in->line_h, &b);
        }
        if (side < 0) {
            continue;
        }
        l->label[l->labels].mark = order[i];
        l->label[l->labels].x1 = b.x1;
        l->label[l->labels].y1 = b.y1;
        l->label[l->labels].x2 = b.x2;
        l->label[l->labels].y2 = b.y2;
        l->label[l->labels].side = (uint8_t)side;
        k->label = (int8_t)l->labels;
        l->side_of[k->node] = (int8_t)side;
        l->labels++;
    }
}

/* ---- the layout --------------------------------------------------------------------- */

void rift_maplay_build(struct rift_map_layout *out, const struct rift_map_layout_in *in)
{
    const struct rift_model *m = in->model;
    const struct rift_map_view *v = in->view;
    double world = (double)RIFT_MAP_TILE_PX * (double)(1 << v->zoom);
    double ox = v->cx * world - v->w / 2.0;
    double oy = v->cy * world - v->h / 2.0;
    int raw = 0;
    int kept = 0;
    int i;

    out->marks = 0;
    out->labels = 0;
    out->located = 0;
    out->passing = 0;
    out->in_view = 0;
    out->clusters = 0;
    out->clustered = 0;
    memset(out->mark_of, 0xFF, sizeof(out->mark_of));
    for (i = 0; i < TABLE; i++) {
        work.table[i].mark = -1;
    }
    /* Every node that passes, into its cell's marker or one of its own. */
    for (i = 0; i < m->node_count && i < RIFT_MAX_NODES; i++) {
        const struct rift_node *n = &m->nodes[i];
        int favourite;
        int pinned;
        double x;
        double y;
        struct rift_map_mark *k;
        int at = -1;

        if (!n->have_location) {
            continue;
        }
        out->located++;
        favourite = in->fav ? in->fav(in->ctx, n) != 0 : 0;
        pinned = n == in->selected || (in->pinned && in->pinned[i]);
        /* What the reader is working on is shown whatever the filter says. */
        if (!pinned && !rift_map_filter_passes(&in->filter, n, in->now_ms, favourite)) {
            continue;
        }
        out->passing++;
        rift_map_project(v, n->lat, n->lon, &x, &y);
        if (x >= 0 && y >= 0 && x < v->w && y < v->h) {
            out->in_view++;
        }
        if (pinned) {
            if (x < -EDGE_PX || y < -EDGE_PX || x > v->w + EDGE_PX || y > v->h + EDGE_PX) {
                continue;
            }
        } else {
            int32_t cx = (int32_t)floor((x + ox) / RIFT_MAPLAY_CELL_PX);
            int32_t cy = (int32_t)floor((y + oy) / RIFT_MAPLAY_CELL_PX);
            double left = (double)cx * RIFT_MAPLAY_CELL_PX - ox;
            double top = (double)cy * RIFT_MAPLAY_CELL_PX - oy;
            double edge = (double)EDGE_CELLS * RIFT_MAPLAY_CELL_PX;
            struct cell *c;

            /* By the cell, not the node: a cell is laid out whole or not at all. */
            if (left + RIFT_MAPLAY_CELL_PX < -edge || top + RIFT_MAPLAY_CELL_PX < -edge || left > v->w + edge ||
                top > v->h + edge) {
                continue;
            }
            c = cell_at(cx, cy);

            if (c && c->mark >= 0) {
                at = c->mark;
            } else if (c) {
                c->cx = cx;
                c->cy = cy;
                c->mark = raw;
            }
            work.cx[raw] = cx;
            work.cy[raw] = cy;
        }
        if (at < 0) {
            at = raw++;
            k = &out->mark[at];
            memset(k, 0, sizeof(*k));
            k->node = i;
            k->label = -1;
            k->flags = (uint8_t)((n == in->selected ? RIFT_MARK_SELECTED : 0) | (pinned ? RIFT_MARK_PINNED : 0));
            work.sx[at] = 0;
            work.sy[at] = 0;
            work.alias[at] = at;
            work.heard[at] = INT64_MIN;
        }
        k = &out->mark[at];
        k->count++;
        work.sx[at] += x;
        work.sy[at] += y;
        k->flags |= (uint8_t)((favourite ? RIFT_MARK_FAVOURITE : 0) |
                              (rift_node_is_repeater(n) ? RIFT_MARK_REPEATERS : 0));
        /* A cluster stands for its most lately heard node. */
        if (k->count == 1 || (n->have_heard && n->heard_mono_ms > work.heard[at])) {
            k->node = i;
            work.heard[at] = n->have_heard ? n->heard_mono_ms : INT64_MIN;
        }
        out->mark_of[i] = (int16_t)at;
    }
    /* Markers in neighbouring cells that would still overlap become one.
     * Decided for each marker from what its neighbours were before any
     * merge - never from the order they are met in - so the same nodes make
     * the same markers wherever the map's edge is: each marker picks the
     * neighbour it would merge into (the nearest-ranked above it within
     * RIFT_MAPLAY_MERGE_PX), and merges only when that neighbour is itself
     * merging into nothing. */
    for (i = 0; i < raw; i++) {
        const struct rift_map_mark *a = &out->mark[i];
        int dx;
        int dy;

        work.into[i] = -1;
        if (a->flags & RIFT_MARK_PINNED) {
            continue;
        }
        for (dy = -1; dy <= 1; dy++) {
            for (dx = -1; dx <= 1; dx++) {
                struct cell *c = (dx || dy) ? cell_at(work.cx[i] + dx, work.cy[i] + dy) : NULL;
                const struct rift_map_mark *b;
                double ex;
                double ey;
                int j;

                if (!c || c->mark < 0) {
                    continue;
                }
                j = c->mark;
                b = &out->mark[j];
                ex = work.sx[i] / a->count - work.sx[j] / b->count;
                ey = work.sy[i] / a->count - work.sy[j] / b->count;
                if (ex * ex + ey * ey >= (double)RIFT_MAPLAY_MERGE_PX * RIFT_MAPLAY_MERGE_PX ||
                    !outranks(out, j, i)) {
                    continue;
                }
                if (work.into[i] < 0 || outranks(out, j, work.into[i])) {
                    work.into[i] = j;
                }
            }
        }
    }
    for (i = 0; i < raw; i++) {
        int j = work.into[i];

        if (j >= 0 && work.into[j] < 0) {
            work.alias[i] = j;
        }
    }
    for (i = 0; i < raw; i++) {
        struct rift_map_mark *b = &out->mark[i];
        struct rift_map_mark *a;
        int j = work.alias[i];

        if (j == i) {
            continue;
        }
        a = &out->mark[j];
        work.sx[j] += work.sx[i];
        work.sy[j] += work.sy[i];
        a->flags |= b->flags;
        if (work.heard[i] > work.heard[j]) {
            work.heard[j] = work.heard[i];
            a->node = b->node;
        }
        a->count += b->count;
        b->count = 0;
    }
    /* Close the gaps the merges left, and say what each marker is. */
    for (i = 0; i < raw; i++) {
        struct rift_map_mark *k = &out->mark[i];
        const struct rift_node *n;

        if (k->count == 0) {
            continue;
        }
        n = &m->nodes[k->node];
        k->x = (int32_t)lround(work.sx[i] / k->count);
        k->y = (int32_t)lround(work.sy[i] / k->count);
        k->role = (uint8_t)rift_map_role_of(n);
        k->age = (uint8_t)rift_map_age_of(n, in->now_ms);
        if (k->count == 1) {
            k->flags &= (uint8_t)~RIFT_MARK_REPEATERS;
        } else {
            out->clusters++;
            out->clustered += k->count;
        }
        work.cx[i] = kept; /* where it goes: reused as the old-to-new map */
        out->mark[kept++] = *k;
    }
    out->marks = kept;
    for (i = 0; i < m->node_count && i < RIFT_MAX_NODES; i++) {
        if (out->mark_of[i] >= 0) {
            out->mark_of[i] = (int16_t)work.cx[resolve(out->mark_of[i])];
        }
    }
    place_names(out, in);
}

int rift_maplay_hit(const struct rift_map_layout *l, double x, double y, double radius)
{
    double best = radius * radius;
    int at = -1;
    int i;

    for (i = 0; l && i < l->marks; i++) {
        const struct rift_map_mark *k = &l->mark[i];
        double dx = k->x - x;
        double dy = k->y - y;
        /* A node's own marker wins a tie with a cluster beside it. */
        double d = dx * dx + dy * dy + (k->count > 1 ? 1.0 : 0.0);

        if (d <= best) {
            best = d;
            at = i;
        }
    }
    return at;
}

static int by_heard(const void *a, const void *b)
{
    const struct rift_node *na = &sort_model->nodes[*(const int *)a];
    const struct rift_node *nb = &sort_model->nodes[*(const int *)b];
    int64_t ha = na->have_heard ? na->heard_mono_ms : INT64_MIN;
    int64_t hb = nb->have_heard ? nb->heard_mono_ms : INT64_MIN;

    if (ha != hb) {
        return ha > hb ? -1 : 1;
    }
    return *(const int *)a - *(const int *)b;
}

int rift_maplay_members(const struct rift_map_layout *l, const struct rift_model *m, int mark, int *out,
                        int max)
{
    static int all[RIFT_MAX_NODES];
    int n = 0;
    int i;

    if (!l || !m || mark < 0 || mark >= l->marks || max <= 0) {
        return 0;
    }
    for (i = 0; i < m->node_count && i < RIFT_MAX_NODES; i++) {
        if (l->mark_of[i] == mark) {
            all[n++] = i;
        }
    }
    /* Most lately heard first; a list too short for them all keeps those. */
    sort_model = m;
    qsort(all, (size_t)n, sizeof(all[0]), by_heard);
    n = n < max ? n : max;
    memcpy(out, all, (size_t)n * sizeof(all[0]));
    return n;
}
