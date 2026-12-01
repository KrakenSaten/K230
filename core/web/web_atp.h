/*
 * ATLAS Tile Pack (ATP v1): an offline map package for RIFT's basemap, read
 * by the tile helper (`pos-browser tiles --pack`, tools/browser/
 * pos_browser_tiles.c) and never by the shell. The format is ATLAS's
 * (KrakenSaten/ATLAS docs/K230.md, tools/k230/atlas_tiles.py is its
 * reference reader); ADR-009 Amendment 2 is why it is read here.
 *
 * THE FILE, little-endian, absolute offsets, under 4 GiB:
 *
 *   header, 64 bytes
 *      0   8  magic "ATLASTP1"
 *      8   2  version, 1
 *     10   2  tile size, 256
 *     12   1  payload format: 1 PNG, 2 RGB565 (little-endian), 3 JPEG
 *     13   1  min zoom
 *     14   1  max zoom
 *     15   1  flags; bit 0: the index is sorted by (z, x, y)
 *     16   4  tile count N
 *     20   4  index offset
 *     24   4  data offset
 *     28  16  bounds W, S, E, N, int32 of 1e-7 degrees
 *     44   4  CRC-32 (IEEE) of the index
 *     48  16  reserved
 *   index, N entries of 20 bytes, sorted by (z, x, y)
 *      u8 z, 3 bytes of padding, u32 x, u32 y, u32 offset, u32 length
 *   data: the tiles' payloads
 *
 * A PACK IS UNTRUSTED: it came on a card or a drive, from anywhere. It is
 * opened read-only and never through a link; the header and the whole index
 * are checked once when it is opened (the CRC, the order, every entry inside
 * the file and inside its zoom's grid, no payload over WEB_ATP_PAYLOAD_MAX),
 * and a pack that fails any of it is not used at all. After that a tile is
 * found by a binary search of the index on disk - twenty bytes a probe, no
 * index in memory - and its payload read into a buffer of its own length.
 * Decoding the payload is web_image.h's, as for any picture from the network.
 *
 * Pure C apart from the file: tests/web_atp_test.c.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETOS_WEB_ATP_H
#define POCKETOS_WEB_ATP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WEB_ATP_HEADER_BYTES 64
#define WEB_ATP_ENTRY_BYTES 20
#define WEB_ATP_VERSION 1
#define WEB_ATP_TILE_SIZE 256
/* The most tiles a pack may hold: a 20 MB index, read once when it is
 * opened. A region at zoom 10-14 is under a thousand. */
#define WEB_ATP_TILES_MAX (1u << 20)
/* The most one tile's payload may be; ATLAS's PNGs are about 100 KB, a raw
 * RGB565 tile exactly 131072 bytes. */
#define WEB_ATP_PAYLOAD_MAX (1024u * 1024u)
#define WEB_ATP_RGB565_BYTES (WEB_ATP_TILE_SIZE * WEB_ATP_TILE_SIZE * 2)

enum web_atp_format {
    WEB_ATP_PNG = 1,
    WEB_ATP_RGB565 = 2,
    WEB_ATP_JPEG = 3
};

struct web_atp {
    int fd;                 /* -1: not open */
    uint64_t size;          /* of the file */
    int format;             /* enum web_atp_format */
    int min_zoom;
    int max_zoom;
    uint32_t count;
    uint32_t index_off;
    uint32_t data_off;
    /* The pack's own word for what it covers, 1e-7 degrees; have_bounds is
     * false when they are not a box on the globe. Told to the reader, never
     * used to find a tile: the index alone says what is in the pack. */
    bool have_bounds;
    int32_t west;
    int32_t south;
    int32_t east;
    int32_t north;
    unsigned probes;        /* index entries read by web_atp_find, for the tests */
};

/* Open and check a pack. 0, or -1 with why: "open" (no such file, a link,
 * not a regular file), "format" (not an ATP file), "version", "tilesize",
 * "payload" (a payload format this reader does not know), "empty", "large"
 * (more than WEB_ATP_TILES_MAX tiles), "broken" (the header, the index or
 * its CRC does not hold). Nothing is left open on failure. */
int web_atp_open(struct web_atp *p, const char *path, char *why, size_t why_len);
void web_atp_close(struct web_atp *p);

/* Where a tile's payload is: 0 with *off and *len, or -1 when the pack has
 * no such tile (or the file can no longer be read). */
int web_atp_find(struct web_atp *p, int z, int x, int y, uint32_t *off, uint32_t *len);
/* A tile's payload: 0 with *body malloc'd, or -1. */
int web_atp_read(struct web_atp *p, int z, int x, int y, unsigned char **body, size_t *len);

/* CRC-32 (IEEE 802.3), as the pack's header carries for its index:
 * crc = web_atp_crc32(0, data, len), and again with the result to go on. */
uint32_t web_atp_crc32(uint32_t crc, const unsigned char *data, size_t len);

#endif
