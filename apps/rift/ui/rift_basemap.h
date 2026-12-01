/*
 * MAP's basemap on screen: map tiles under the graticule and the markers,
 * while a provider other than the graticule is in use (rift_mapsrc.h: an
 * ATLAS pack on the card, or OpenStreetMap over the network) and MAP is the
 * section shown. The helper, the protocol and the tiles held are
 * rift_tiles.h; this is what LVGL needs on top - the tiles drawn as images,
 * a scrim over a bright map so the theme's markers stay legible, whose map
 * it is, and the words for what the basemap is doing.
 *
 * The helper runs only while it is wanted: the graticule alone, leaving MAP
 * for another section, leaving RIFT and CLOSE RIFT all stop it, free the
 * tiles held and remove its directory; nothing is asked for meanwhile.
 * Changing the provider stops the one helper and starts another: a session
 * is either packs or the network, never both.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef RIFT_BASEMAP_H
#define RIFT_BASEMAP_H

#include "rift_map.h"
#include "rift_mapsrc.h"
#include "rift_tiles.h"

#include "lvgl.h"

#include <stddef.h>
#include <stdint.h>

struct rift_basemap;

struct rift_basemap *rift_basemap_new(void);
/* Stops the helper and lets go of every tile. */
void rift_basemap_free(struct rift_basemap *b);
/* The provider, and for ATLAS the packs to read (copied; NULL or none makes
 * it the graticule). A change stops the helper at once; the next pump
 * starts the new one. */
void rift_basemap_set_source(struct rift_basemap *b, enum rift_map_source source, const struct rift_atlas *packs);
enum rift_map_source rift_basemap_source(const struct rift_basemap *b);
/* The provider for what the reader chose and the packs on the device now
 * (rift_mapsrc.h). Looks at directory names only; for when MAP is built and
 * when the choice changes, never from a draw. */
void rift_basemap_apply(struct rift_basemap *b, const struct rift_prefs *prefs);
/* BASEMAP pressed: off is the graticule; on is a map pack when one is on the
 * device - nothing fetched - and only with none OpenStreetMap over the
 * network, which that press then allows (basemap=1). Sets the choice in
 * prefs (the caller stores it) and applies it. */
void rift_basemap_toggle(struct rift_basemap *b, struct rift_prefs *prefs);
/* A provider other than the graticule is in use. */
int rift_basemap_on(const struct rift_basemap *b);
/* Whose map it is, to be shown on it whenever rift_basemap_on(); "" otherwise. */
const char *rift_basemap_attribution(const struct rift_basemap *b);
/* The packs in use (ATLAS), or NULL. */
const struct rift_atlas *rift_basemap_atlas(const struct rift_basemap *b);
/* ATLAS: the zooms the packs hold between them, as the helper said; 0 until
 * it has. A view further in is drawn enlarged, one further out not at all. */
int rift_basemap_zooms(const struct rift_basemap *b, int *min_zoom, int *max_zoom);
/* Every pass of the app's timer: the helper started or stopped for whether
 * the basemap is on and MAP is shown, the tiles in v's area asked for, and
 * the answers read. 1 when the map should be drawn again. */
int rift_basemap_pump(struct rift_basemap *b, const struct rift_map_view *v, int shown, int64_t now_ms);
/* Draw the tiles held for v's area, a the map's coordinates, and the scrim
 * over them. Returns how many tiles were drawn. */
int rift_basemap_draw(struct rift_basemap *b, lv_layer_t *layer, const lv_area_t *a,
                      const struct rift_map_view *v);
/* What the basemap is doing, in MAP's words: "" when there is nothing to
 * say (off is said by the BASEMAP button and the panel). detail gets the
 * longer reason, for the panel. */
enum rift_tiles_status rift_basemap_words(const struct rift_basemap *b, char *line, size_t len, char *detail,
                                          size_t dlen);
/* The client, for the tests. */
const struct rift_tiles *rift_basemap_tiles(const struct rift_basemap *b);

#endif
