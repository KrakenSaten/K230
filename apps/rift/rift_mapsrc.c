/*
 * MAP's basemap providers and the ATLAS packs on the device. See rift_mapsrc.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "rift_mapsrc.h"

#include "pocketpaths.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* The most directory entries looked at under one root: a root is a folder
 * of packs, not a place to walk. */
#define SCAN_ENTRIES_MAX 256

int rift_atlas_id_ok(const char *name)
{
    size_t i;

    if (!name || !name[0] || name[0] == '.') {
        return 0;
    }
    for (i = 0; name[i]; i++) {
        char c = name[i];

        if (i + 1 >= RIFT_ATLAS_ID_MAX ||
            !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
              c == '-')) {
            return 0;
        }
    }
    return 1;
}

int rift_atlas_id_dark(const char *id)
{
    return id && (strstr(id, "night") != NULL || strstr(id, "dark") != NULL);
}

static int by_id(const void *a, const void *b)
{
    return strcmp(((const struct rift_atlas_pack *)a)->id, ((const struct rift_atlas_pack *)b)->id);
}

static int have(const struct rift_atlas *a, const char *id)
{
    int i;

    for (i = 0; i < a->count; i++) {
        if (strcmp(a->pack[i].id, id) == 0) {
            return 1;
        }
    }
    return 0;
}

/* The packs under one root, by name, after those already found; one of a
 * name already found (an earlier root's) is that pack, not another. */
static void scan_root(struct rift_atlas *a, const char *root)
{
    struct rift_atlas_pack found[RIFT_TILES_PACKS_MAX];
    int nfound = 0;
    int more = 0;
    int seen = 0;
    struct dirent *e;
    DIR *d;
    int i;

    if (!root || !*root || !(d = opendir(root))) {
        return;
    }
    while ((e = readdir(d)) != NULL && seen++ < SCAN_ENTRIES_MAX) {
        struct rift_atlas_pack p;
        struct stat st;
        int n;

        if (!rift_atlas_id_ok(e->d_name) || have(a, e->d_name)) {
            continue;
        }
        n = snprintf(p.path, sizeof(p.path), "%s/%s/%s", root, e->d_name, RIFT_ATLAS_PACK_FILE);
        if (n < 0 || (size_t)n >= sizeof(p.path) || lstat(p.path, &st) != 0 || !S_ISREG(st.st_mode)) {
            continue;
        }
        memcpy(p.id, e->d_name, strlen(e->d_name) + 1); /* rift_atlas_id_ok: it fits */
        if (nfound < RIFT_TILES_PACKS_MAX) {
            found[nfound++] = p;
        } else {
            /* Keep the first by name, whatever order the directory gave. */
            int last = 0;

            for (i = 1; i < nfound; i++) {
                if (strcmp(found[i].id, found[last].id) > 0) {
                    last = i;
                }
            }
            if (strcmp(p.id, found[last].id) < 0) {
                found[last] = p;
            }
            more++;
        }
    }
    closedir(d);
    qsort(found, (size_t)nfound, sizeof(found[0]), by_id);
    for (i = 0; i < nfound; i++) {
        if (a->count < RIFT_TILES_PACKS_MAX) {
            a->pack[a->count++] = found[i];
        } else {
            more++;
        }
    }
    a->more += more;
}

int rift_atlas_scan(struct rift_atlas *a, const char *state)
{
    const char *env = getenv(RIFT_ATLAS_ENV);
    char own[RIFT_TILES_PATH_MAX];
    int n;

    memset(a, 0, sizeof(*a));
    if (env && *env) {
        scan_root(a, env);
        return a->count;
    }
    n = snprintf(own, sizeof(own), "%s/rift/atlas", state ? state : pocketos_state_dir());
    if (n > 0 && (size_t)n < sizeof(own)) {
        scan_root(a, own);
    }
    scan_root(a, "/data/pocketos/maps/atlas");
    scan_root(a, "/media/usb/atlas");
    return a->count;
}

enum rift_map_source rift_map_source_for(enum rift_map_choice choice, int basemap, int packs)
{
    switch (choice) {
    case RIFT_MAP_CHOICE_GRID:
        return RIFT_MAP_GRID;
    case RIFT_MAP_CHOICE_OSM:
        return RIFT_MAP_OSM;
    case RIFT_MAP_CHOICE_ATLAS:
        /* The pack has gone: the graticule, never the network instead. */
        return packs > 0 ? RIFT_MAP_ATLAS : RIFT_MAP_GRID;
    case RIFT_MAP_CHOICE_AUTO:
        break;
    }
    if (packs > 0) {
        return RIFT_MAP_ATLAS;
    }
    return basemap ? RIFT_MAP_OSM : RIFT_MAP_GRID;
}
