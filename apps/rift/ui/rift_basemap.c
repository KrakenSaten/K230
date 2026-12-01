/*
 * MAP's basemap on screen. See rift_basemap.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_basemap.h"

#include "pocketlog/pocketlog.h"
#include "pos_styles.h"
#include "rift_format.h"
#include "src/misc/cache/instance/lv_image_cache.h" /* lv_image_cache_drop: not in lvgl.h */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The scrim over the tiles: the theme's surface, so a dark theme darkens a
 * bright map and the markers and names keep their contrast. */
#define SCRIM_OPA LV_OPA_40

struct rift_basemap {
    struct rift_tiles t;
    enum rift_map_source source;
    struct rift_atlas atlas; /* the packs, when source is ATLAS */
    int dark;                /* a map drawn for the dark: no scrim */
    lv_image_dsc_t dsc[RIFT_TILES_MEM_MAX];
    const uint16_t *dsc_px[RIFT_TILES_MEM_MAX]; /* what dsc[i] points at, or NULL */
    struct rift_map_tile view[RIFT_MAP_TILES_MAX];
};

/* Before rift_tiles frees a tile's pixels: LVGL's image cache must not keep
 * a pointer into them. */
static void evict(void *ctx, int slot)
{
    struct rift_basemap *b = ctx;

    if (slot >= 0 && slot < RIFT_TILES_MEM_MAX && b->dsc_px[slot]) {
        lv_image_cache_drop(&b->dsc[slot]);
        b->dsc_px[slot] = NULL;
    }
}

struct rift_basemap *rift_basemap_new(void)
{
    struct rift_basemap *b = calloc(1, sizeof(*b));

    if (b) {
        rift_tiles_init(&b->t);
        b->t.evict = evict;
        b->t.evict_ctx = b;
    }
    return b;
}

void rift_basemap_free(struct rift_basemap *b)
{
    if (b) {
        rift_tiles_stop(&b->t);
        free(b);
    }
}

void rift_basemap_set_source(struct rift_basemap *b, enum rift_map_source source, const struct rift_atlas *packs)
{
    int same;
    int i;

    if (!b) {
        return;
    }
    if (source == RIFT_MAP_ATLAS && (!packs || packs->count <= 0)) {
        source = RIFT_MAP_GRID; /* no pack: the graticule, never the network */
    }
    same = source == b->source;
    if (same && source == RIFT_MAP_ATLAS) {
        same = packs->count == b->atlas.count;
        for (i = 0; same && i < packs->count; i++) {
            same = strcmp(packs->pack[i].path, b->atlas.pack[i].path) == 0;
        }
    }
    if (same) {
        return;
    }
    /* Also forgets a helper that gave up: a provider chosen again is a
     * fresh start. The next pump starts the helper for the new one. */
    rift_tiles_stop(&b->t);
    b->source = source;
    memset(&b->atlas, 0, sizeof(b->atlas));
    b->dark = 0;
    if (source == RIFT_MAP_ATLAS) {
        b->atlas = *packs;
        /* Dark when every pack is: one bright pack among them gets the scrim. */
        b->dark = 1;
        for (i = 0; i < b->atlas.count; i++) {
            b->dark = b->dark && rift_atlas_id_dark(b->atlas.pack[i].id);
        }
    }
}

void rift_basemap_apply(struct rift_basemap *b, const struct rift_prefs *prefs)
{
    struct rift_atlas packs;
    int n = rift_atlas_scan(&packs, NULL);

    rift_basemap_set_source(b, rift_map_source_for((enum rift_map_choice)prefs->map_source, prefs->basemap, n),
                            &packs);
}

void rift_basemap_toggle(struct rift_basemap *b, struct rift_prefs *prefs)
{
    struct rift_atlas packs;

    if (rift_basemap_on(b)) {
        prefs->map_source = RIFT_MAP_CHOICE_GRID;
        prefs->basemap = 0;
    } else if (rift_atlas_scan(&packs, NULL) > 0) {
        prefs->map_source = RIFT_MAP_CHOICE_ATLAS;
        prefs->basemap = 0;
    } else {
        prefs->map_source = RIFT_MAP_CHOICE_OSM;
        prefs->basemap = 1;
    }
    rift_basemap_apply(b, prefs);
}

enum rift_map_source rift_basemap_source(const struct rift_basemap *b)
{
    return b ? b->source : RIFT_MAP_GRID;
}

int rift_basemap_on(const struct rift_basemap *b)
{
    return b && b->source != RIFT_MAP_GRID;
}

const char *rift_basemap_attribution(const struct rift_basemap *b)
{
    if (!rift_basemap_on(b)) {
        return "";
    }
    return b->source == RIFT_MAP_ATLAS ? RIFT_TILE_ATTRIBUTION_ATLAS : RIFT_TILE_ATTRIBUTION;
}

const struct rift_atlas *rift_basemap_atlas(const struct rift_basemap *b)
{
    return b && b->source == RIFT_MAP_ATLAS ? &b->atlas : NULL;
}

int rift_basemap_zooms(const struct rift_basemap *b, int *min_zoom, int *max_zoom)
{
    int lo = 99;
    int hi = -1;
    int i;

    for (i = 0; b && b->source == RIFT_MAP_ATLAS && i < rift_tiles_packs(&b->t); i++) {
        const struct rift_pack_info *k = rift_tiles_pack(&b->t, i);

        if (k && k->said > 0) {
            lo = k->min_zoom < lo ? k->min_zoom : lo;
            hi = k->max_zoom > hi ? k->max_zoom : hi;
        }
    }
    if (hi < 0) {
        return 0;
    }
    if (min_zoom) {
        *min_zoom = lo;
    }
    if (max_zoom) {
        *max_zoom = hi;
    }
    return 1;
}

const struct rift_tiles *rift_basemap_tiles(const struct rift_basemap *b)
{
    return b ? &b->t : NULL;
}

/* The fake network, for the tests and the simulator's demo: no socket at
 * all. Which of its tile servers is a test's choice; nothing it names can
 * leave the device. The real tile server is never configurable here. */
static void config(const struct rift_basemap *b, struct rift_tiles_config *c)
{
    const char *backend = getenv("POCKETOS_RIFT_TILES");
    const char *url = getenv("POCKETOS_RIFT_TILE_URL");

    memset(c, 0, sizeof(*c));
    if (b->source == RIFT_MAP_ATLAS) {
        /* Packs: the helper is given no tile server at all. */
        int i;

        for (i = 0; i < b->atlas.count && i < RIFT_TILES_PACKS_MAX; i++) {
            c->pack[c->npack++] = b->atlas.pack[i].path;
        }
        return;
    }
    c->fake = backend && strcmp(backend, "fake") == 0;
    /* Any https template, for the fake network alone: it opens no socket. */
    c->url = c->fake ? (url && strncmp(url, RIFT_TILE_URL_FAKE, 8) == 0 ? url : RIFT_TILE_URL_FAKE)
                     : RIFT_TILE_URL_OSM;
}

int rift_basemap_pump(struct rift_basemap *b, const struct rift_map_view *v, int shown, int64_t now_ms)
{
    int n;
    int changed;

    if (!b) {
        return 0;
    }
    if (!rift_basemap_on(b) || !shown || !v) {
        if (b->t.on) {
            rift_tiles_stop(&b->t);
            return 1;
        }
        return 0;
    }
    if (!b->t.on) {
        struct rift_tiles_config c;

        config(b, &c);
        if (rift_tiles_start(&b->t, &c, now_ms) != 0) {
            LOG_WARN("rift: basemap: %s", b->t.err);
        }
        changed = 1;
    } else {
        changed = 0;
    }
    n = rift_map_tiles(v, b->view, RIFT_MAP_TILES_MAX);
    rift_tiles_want(&b->t, b->view, n, now_ms);
    changed |= rift_tiles_poll(&b->t, now_ms) ? 1 : 0;
    /* What arrived may make another want due (a helper that just said hello). */
    if (changed) {
        rift_tiles_want(&b->t, b->view, n, now_ms);
    }
    return changed;
}

int rift_basemap_draw(struct rift_basemap *b, lv_layer_t *layer, const lv_area_t *a,
                      const struct rift_map_view *v)
{
    int n;
    int drawn = 0;
    int i;

    if (!rift_basemap_on(b) || !b->t.on) {
        return 0;
    }
    n = rift_map_tiles(v, b->view, RIFT_MAP_TILES_MAX);
    for (i = 0; i < n; i++) {
        const struct rift_map_tile *mt = &b->view[i];
        int slot = -1;
        bool stale = false;
        const uint16_t *px = rift_tiles_pixels(&b->t, mt->z, mt->x, mt->y, &slot, &stale);
        lv_draw_image_dsc_t d;
        lv_draw_rect_dsc_t s;
        lv_area_t at;

        if (!px || slot < 0) {
            continue; /* the graticule shows through */
        }
        if (b->dsc_px[slot] != px) {
            lv_image_dsc_t *im = &b->dsc[slot];

            if (b->dsc_px[slot]) {
                lv_image_cache_drop(im);
            }
            memset(im, 0, sizeof(*im));
            im->header.magic = LV_IMAGE_HEADER_MAGIC;
            im->header.cf = LV_COLOR_FORMAT_RGB565;
            im->header.w = RIFT_MAP_TILE_PX;
            im->header.h = RIFT_MAP_TILE_PX;
            im->header.stride = RIFT_MAP_TILE_PX * 2;
            im->data = (const uint8_t *)px;
            im->data_size = RIFT_MAP_TILE_PX * RIFT_MAP_TILE_PX * 2;
            b->dsc_px[slot] = px;
        }
        at.x1 = a->x1 + mt->sx;
        at.y1 = a->y1 + mt->sy;
        at.x2 = at.x1 + RIFT_MAP_TILE_PX - 1;
        at.y2 = at.y1 + RIFT_MAP_TILE_PX - 1;
        lv_draw_image_dsc_init(&d);
        d.src = &b->dsc[slot];
        lv_draw_image(layer, &d, &at);
        if (!b->dark) {
            lv_draw_rect_dsc_init(&s);
            s.bg_color = pos_theme_color(POS_COLOR_SURFACE);
            s.bg_opa = SCRIM_OPA;
            lv_draw_rect(layer, &s, &at);
        }
        drawn++;
    }
    return drawn;
}

/* "http-503" -> "HTTP 503", "tls" -> "TLS". */
static void shout(const char *why, char *out, size_t len)
{
    size_t i;

    if (strcmp(why, "broken") == 0 || strcmp(why, "format") == 0) {
        snprintf(out, len, "A TILE COULD NOT BE READ");
        return;
    }
    if (strcmp(why, "no-network-build") == 0) {
        snprintf(out, len, "THIS BUILD HAS NO HTTP CLIENT");
        return;
    }
    for (i = 0; why[i] && i + 1 < len; i++) {
        out[i] = why[i] == '-' ? ' ' : (char)toupper((unsigned char)why[i]);
    }
    out[i] = '\0';
}

/* The packs by name, as the panel says them: "OSLO-NIGHT-Z10-14", and how
 * many more with it. */
static void pack_names(const struct rift_basemap *b, char *out, size_t len)
{
    char id[RIFT_ATLAS_ID_MAX];
    size_t i;

    snprintf(id, sizeof(id), "%s", b->atlas.count > 0 ? b->atlas.pack[0].id : "?");
    for (i = 0; id[i]; i++) {
        id[i] = (char)toupper((unsigned char)id[i]);
    }
    if (b->atlas.count > 1) {
        snprintf(out, len, "%s +%d", id, b->atlas.count - 1);
    } else {
        snprintf(out, len, "%s", id);
    }
}

/* An ATLAS pack's words. It is on the card: nothing is fetched, whatever
 * else is the matter, and the panel always says so. */
static enum rift_tiles_status atlas_words(const struct rift_basemap *b, enum rift_tiles_status st, const char *why,
                                          char *line, size_t len, char *detail, size_t dlen)
{
    char names[RIFT_ATLAS_ID_MAX + 16];
    char zooms[32] = "";
    char loud[48];
    int lo;
    int hi;

    pack_names(b, names, sizeof(names));
    if (rift_basemap_zooms(b, &lo, &hi)) {
        snprintf(zooms, sizeof(zooms), RIFT_SEP "Z%d-%d", lo, hi);
    }
    switch (st) {
    case RIFT_TILES_OFF:
    case RIFT_TILES_LOADING:
        snprintf(line, len, "LOADING MAP");
        snprintf(detail, dlen, "BASEMAP: ATLAS PACK %s, LOADING" RIFT_SEP "NOTHING IS FETCHED", names);
        break;
    case RIFT_TILES_OUTSIDE:
        if (strcmp(why, "zoom") == 0 && zooms[0]) {
            snprintf(line, len, "NO MAP AT THIS ZOOM" RIFT_SEP "PACK HAS Z%d-%d", lo, hi);
        } else {
            snprintf(line, len, "PAST THE MAP PACK'S EDGE");
        }
        snprintf(detail, dlen,
                 "BASEMAP: ATLAS PACK %s%s" RIFT_SEP "NOT ALL OF THIS VIEW IS IN IT" RIFT_SEP "NOTHING IS FETCHED",
                 names, zooms);
        break;
    case RIFT_TILES_BAD_PACK:
        shout(why, loud, sizeof(loud));
        snprintf(line, len, "MAP PACK UNREADABLE");
        snprintf(detail, dlen, "BASEMAP: THE ATLAS PACK %s COULD NOT BE READ (%s)" RIFT_SEP "NOTHING IS FETCHED", names,
                 loud[0] ? loud : "BROKEN");
        break;
    case RIFT_TILES_UNAVAILABLE:
        snprintf(line, len, "BASEMAP UNAVAILABLE");
        snprintf(detail, dlen, "BASEMAP UNAVAILABLE: %s", why[0] ? why : "no tile helper");
        break;
    case RIFT_TILES_ERROR:
        shout(why, loud, sizeof(loud));
        snprintf(line, len, "MAP PACK: %s", loud);
        snprintf(detail, dlen, "BASEMAP: ATLAS PACK %s%s" RIFT_SEP "%s" RIFT_SEP "NOTHING IS FETCHED", names, zooms,
                 loud);
        break;
    case RIFT_TILES_SHOWN:
    case RIFT_TILES_OFFLINE:
    case RIFT_TILES_NO_CLOCK:
        snprintf(detail, dlen, "BASEMAP: ATLAS PACK %s%s" RIFT_SEP "ON THE CARD, NOTHING IS FETCHED", names, zooms);
        break;
    }
    return st;
}

enum rift_tiles_status rift_basemap_words(const struct rift_basemap *b, char *line, size_t len, char *detail,
                                          size_t dlen)
{
    enum rift_tiles_status st;
    const char *why = "";
    char loud[48];

    line[0] = '\0';
    detail[0] = '\0';
    if (!rift_basemap_on(b)) {
        snprintf(detail, dlen, "BASEMAP OFF: NOTHING IS FETCHED");
        return RIFT_TILES_OFF;
    }
    st = rift_tiles_status(&b->t, &why);
    if (b->source == RIFT_MAP_ATLAS) {
        return atlas_words(b, st, why, line, len, detail, dlen);
    }
    switch (st) {
    case RIFT_TILES_OFF:
    case RIFT_TILES_LOADING:
        snprintf(line, len, "LOADING MAP TILES");
        snprintf(detail, dlen, "BASEMAP: OPENSTREETMAP, LOADING");
        break;
    case RIFT_TILES_SHOWN:
        snprintf(detail, dlen, "BASEMAP: OPENSTREETMAP");
        break;
    case RIFT_TILES_OFFLINE:
        snprintf(line, len, "OFFLINE" RIFT_SEP "SAVED TILES ONLY");
        snprintf(detail, dlen, "BASEMAP: NO NETWORK, TILES SEEN BEFORE ONLY");
        break;
    case RIFT_TILES_NO_CLOCK:
        snprintf(line, len, "CLOCK NOT SET" RIFT_SEP "SAVED TILES ONLY");
        snprintf(detail, dlen, "BASEMAP: THE CLOCK IS NOT SET, SO NO CERTIFICATE CAN BE CHECKED");
        break;
    case RIFT_TILES_ERROR:
        shout(why, loud, sizeof(loud));
        snprintf(line, len, "TILE ERROR: %s", loud);
        snprintf(detail, dlen, "BASEMAP: THE TILE SERVER FAILED (%s)", loud);
        break;
    case RIFT_TILES_UNAVAILABLE:
        snprintf(line, len, "BASEMAP UNAVAILABLE");
        snprintf(detail, dlen, "BASEMAP UNAVAILABLE: %s", why[0] ? why : "no tile helper");
        break;
    case RIFT_TILES_OUTSIDE:
    case RIFT_TILES_BAD_PACK:
        break; /* packs only */
    }
    return st;
}
