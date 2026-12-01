/*
 * What MAP's basemap client reports (rift_tiles.h): its status in the terms
 * MAP shows, and - on ATLAS map packs - what differs from a tile server:
 * the helper's arguments, and what it says of each pack. Nothing of a pack
 * is read here: these are the helper's lines about it. The helper, the
 * requests and the tiles held are rift_tiles.c.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "rift_tiles.h"

#include "pocketlog/pocketlog.h"
#include "web/web_tiles.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rift_tiles_pack_config(struct rift_tiles *t, const struct rift_tiles_config *cfg)
{
    int i;

    if (t->cfg.npack < 0 || t->cfg.npack > RIFT_TILES_PACKS_MAX) {
        t->cfg.npack = 0;
    }
    if (t->cfg.npack > 0) {
        t->cfg_url[0] = '\0'; /* packs: no tile server is named at all */
        t->cfg.fake = false;
    }
    for (i = 0; i < t->cfg.npack; i++) {
        snprintf(t->cfg_pack[i], sizeof(t->cfg_pack[i]), "%s", cfg->pack[i] ? cfg->pack[i] : "");
        t->cfg.pack[i] = t->cfg_pack[i];
    }
}

int rift_tiles_pack_args(const struct rift_tiles *t, char **argv, int argc)
{
    int i;

    /* Packs: no tile server, no cache, no certificate store - the helper is
     * given nothing it could reach a network with. */
    for (i = 0; i < t->cfg.npack; i++) {
        argv[argc++] = "--pack";
        argv[argc++] = (char *)t->cfg.pack[i];
    }
    return argc;
}

static int to_int(const char *s, long long lo, long long hi, int *out)
{
    char *end;
    long long v;

    errno = 0;
    v = strtoll(s, &end, 10);
    if (errno || end == s || *end || v < lo || v > hi) {
        return -1;
    }
    *out = (int)v;
    return 0;
}

/* A bound in 1e-7 degrees. */
static int to_e7(const char *s, int *out)
{
    return to_int(s, -1800000000LL, 1800000000LL, out);
}

bool rift_tiles_pack_line(struct rift_tiles *t, char **f, int n)
{
    struct rift_pack_info k;
    int i;

    memset(&k, 0, sizeof(k));
    if (strcmp(f[0], "pack") == 0 && n == 11) {
        int count;
        int hb;
        int b[4];

        if (to_int(f[1], 0, t->cfg.npack - 1, &i) || to_int(f[2], 0, 255, &k.format) ||
            to_int(f[3], 0, WEB_TILE_ZOOM_MAX, &k.min_zoom) || to_int(f[4], 0, WEB_TILE_ZOOM_MAX, &k.max_zoom) ||
            to_int(f[5], 0, 1 << 30, &count) || to_int(f[6], 0, 1, &hb) || k.min_zoom > k.max_zoom) {
            return false;
        }
        k.said = 1;
        k.count = (unsigned)count;
        if (hb == 1 && !to_e7(f[7], &b[0]) && !to_e7(f[8], &b[1]) && !to_e7(f[9], &b[2]) && !to_e7(f[10], &b[3]) &&
            b[0] < b[2] && b[1] < b[3]) {
            k.have_bounds = true;
            k.west = b[0] / 1e7;
            k.south = b[1] / 1e7;
            k.east = b[2] / 1e7;
            k.north = b[3] / 1e7;
        }
        t->pack[i] = k;
        return true;
    }
    if (strcmp(f[0], "nopack") == 0 && n == 3) {
        if (to_int(f[1], 0, t->cfg.npack - 1, &i)) {
            return false;
        }
        k.said = -1;
        snprintf(k.why, sizeof(k.why), "%s", f[2]);
        t->pack[i] = k;
        LOG_WARN("rift tiles: a map pack was refused: %s", k.why);
        return true;
    }
    return false;
}

const char *rift_tiles_pack_refusal(const struct rift_tiles *t)
{
    int i;

    /* Why the first pack was refused: the helper said, pack by pack. */
    for (i = 0; i < t->cfg.npack; i++) {
        if (t->pack[i].said < 0) {
            return t->pack[i].why;
        }
    }
    return "";
}

int rift_tiles_packs(const struct rift_tiles *t)
{
    return t && t->on ? t->cfg.npack : 0;
}

const struct rift_pack_info *rift_tiles_pack(const struct rift_tiles *t, int i)
{
    return t && t->on && i >= 0 && i < t->cfg.npack ? &t->pack[i] : NULL;
}

enum rift_tiles_status rift_tiles_status(const struct rift_tiles *t, const char **why)
{
    const char *w = t->why;

    if (why) {
        *why = "";
    }
    if (t->gave_up || (!t->running && t->err[0] && !t->restart_at)) {
        if (why) {
            *why = t->err;
        }
        return RIFT_TILES_UNAVAILABLE;
    }
    if (!t->on) {
        return RIFT_TILES_OFF;
    }
    if (!t->running || !t->hello || t->pending > 0) {
        return RIFT_TILES_LOADING;
    }
    if (!w[0]) {
        return RIFT_TILES_SHOWN;
    }
    if (why) {
        *why = w;
    }
    if (strcmp(w, "offline") == 0 || strcmp(w, "dns") == 0 || strcmp(w, "connect") == 0 ||
        strcmp(w, "timeout") == 0) {
        return RIFT_TILES_OFFLINE;
    }
    if (strcmp(w, "clock") == 0) {
        return RIFT_TILES_NO_CLOCK;
    }
    if (strcmp(w, "outside") == 0 || strcmp(w, "zoom") == 0) {
        return RIFT_TILES_OUTSIDE;
    }
    if (strcmp(w, "nopack") == 0) {
        if (why) {
            *why = rift_tiles_pack_refusal(t);
        }
        return RIFT_TILES_BAD_PACK;
    }
    return RIFT_TILES_ERROR;
}
