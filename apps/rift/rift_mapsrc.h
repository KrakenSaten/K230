/*
 * Where MAP's basemap comes from: which of the providers is in use, and the
 * ATLAS map packs found on this device. No LVGL, no network and nothing of
 * a pack is read here - only directory names and whether a file is there;
 * the packs themselves are the tile helper's to open (rift_tiles.h, ADR-009
 * Amendment 2). Host-tested by tests/rift_tiles_test.c.
 *
 * THE PROVIDERS, in the order MAP prefers them:
 *
 *   ATLAS  an offline map pack on the card, rendered beforehand by ATLAS
 *          (KrakenSaten/ATLAS, docs/K230.md). Nothing is fetched, so it is
 *          what MAP shows by itself when a pack is there.
 *   OSM    OpenStreetMap's standard tiles over the network (ADR-009
 *          Amendment 1). Only ever by the reader's own choice.
 *   GRID   the latitude/longitude graticule: always there, under either of
 *          the others and alone when there is no map to show.
 *
 * What the reader chose is `map_source` in prefs.v1 (rift_store.h); with no
 * choice made, ATLAS when a pack is found, else what `basemap` said before
 * this build (1: OSM), else the graticule. A chosen ATLAS with no pack left
 * on the card falls back to the graticule - never to the network.
 *
 * WHERE PACKS ARE LOOKED FOR: `<root>/<pack-id>/tiles.atp`, the layout
 * ATLAS's exporter writes (its ZIP's `atlas/` folder is the root), in
 *
 *   $POCKETOS_ATLAS_DIR            when set: that directory only (tests, the simulator)
 *   <state>/rift/atlas             RIFT's own state directory
 *   /data/pocketos/maps/atlas      the data partition's map directory (docs/STORAGE_PLAN_v0.0.3.md)
 *   /media/usb/atlas               a USB drive, where Files shows it
 *
 * A pack-id is a directory name of letters, digits, '.', '_' and '-'; a
 * tiles.atp that is a link is not a pack. The first RIFT_TILES_PACKS_MAX
 * found, by root and then by name, are used together: where two overlap the
 * earlier gives the tile.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef RIFT_MAPSRC_H
#define RIFT_MAPSRC_H

#include "rift_store.h"
#include "rift_tiles.h"

#define RIFT_ATLAS_ID_MAX 64
#define RIFT_ATLAS_PACK_FILE "tiles.atp"
#define RIFT_ATLAS_ENV "POCKETOS_ATLAS_DIR"

/* What MAP draws under the nodes. */
enum rift_map_source {
    RIFT_MAP_GRID = 0,
    RIFT_MAP_ATLAS,
    RIFT_MAP_OSM
};

struct rift_atlas_pack {
    char id[RIFT_ATLAS_ID_MAX];
    char path[RIFT_TILES_PATH_MAX]; /* its tiles.atp */
};

struct rift_atlas {
    struct rift_atlas_pack pack[RIFT_TILES_PACKS_MAX];
    int count;
    int more; /* packs found past RIFT_TILES_PACKS_MAX, not used */
};

/* The packs on this device now. state is RIFT's state root (NULL:
 * pocketos_state_dir()). Returns a->count. */
int rift_atlas_scan(struct rift_atlas *a, const char *state);
/* A directory name that may be a pack's id. */
int rift_atlas_id_ok(const char *name);
/* Whether a pack's id says its map is a dark one (ATLAS names a pack
 * "<area>-<style>-z<from>-<to>", and its dark style is "night"): MAP lays
 * no scrim over a map drawn for the dark. */
int rift_atlas_id_dark(const char *id);

/* The provider for a choice: see the top of this file. basemap is the
 * older `basemap` setting, packs how many were found. */
enum rift_map_source rift_map_source_for(enum rift_map_choice choice, int basemap, int packs);

#endif
