/*
 * ATLAS tile packs for the tests: tiles.atp files written the way ATLAS's
 * exporter writes them (KrakenSaten/ATLAS src/app/k230export.ts, buildAtp),
 * small enough to make in a test's temporary directory. The reader under
 * test is core/web/web_atp.c; this writer shares nothing with it but the
 * documented layout (web_atp.h's constants), and has a CRC-32 of its own.
 *
 * A fixture pack covers a square block of tiles: `span` tiles a side at
 * zoom z0 from tile (x0, y0), and the same ground at every zoom up to z1
 * (each level four times the tiles). Payloads are raw RGB565 (format 2), or
 * the fake network's stand-in picture (format 1 or 3: web_image.c decodes
 * "DOORS-FAKE-IMAGE w h" in every build, with or without libpng).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETOS_TESTS_ATP_FIXTURE_H
#define POCKETOS_TESTS_ATP_FIXTURE_H

#include "web/web_atp.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct atp_fixture {
    int format; /* 1 PNG (fake picture), 2 RGB565, 3 JPEG (fake picture) */
    int z0;
    int z1;
    int x0; /* at z0 */
    int y0;
    int span; /* tiles a side at z0 */
    /* The bounds written to the header, 1e-7 degrees; all 0 writes none. */
    int32_t bounds[4];
};

/* CRC-32 (IEEE 802.3) of a pack's index. */
static inline uint32_t atp_fixture_crc32(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc & 1) ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
        }
    }
    return ~crc;
}

static inline void atp_put16(unsigned char *b, unsigned v)
{
    b[0] = (unsigned char)(v & 255);
    b[1] = (unsigned char)(v >> 8);
}

static inline void atp_put32(unsigned char *b, uint32_t v)
{
    b[0] = (unsigned char)(v & 255);
    b[1] = (unsigned char)((v >> 8) & 255);
    b[2] = (unsigned char)((v >> 16) & 255);
    b[3] = (unsigned char)(v >> 24);
}

/* The colour a fixture's RGB565 tile is filled with: its own for every
 * tile, so a test can tell which tile it was handed. Never 0. */
static inline uint16_t atp_fixture_colour(int z, int x, int y)
{
    return (uint16_t)(((unsigned)z * 2654435761u + (unsigned)x * 40503u + (unsigned)y * 9973u) | 0x0821u);
}

/* A tile's RGB565 payload: its colour, with the top-left quarter a second
 * one (the colour of z + 1) so an enlarged quarter can be told apart. */
static inline void atp_fixture_pixels(int z, int x, int y, unsigned char *out)
{
    uint16_t a = atp_fixture_colour(z, x, y);
    uint16_t b = atp_fixture_colour(z + 1, x, y);
    int px;
    int py;

    for (py = 0; py < WEB_ATP_TILE_SIZE; py++) {
        for (px = 0; px < WEB_ATP_TILE_SIZE; px++) {
            uint16_t v = (px < WEB_ATP_TILE_SIZE / 2 && py < WEB_ATP_TILE_SIZE / 2) ? b : a;

            out[2 * (py * WEB_ATP_TILE_SIZE + px)] = (unsigned char)(v & 255);
            out[2 * (py * WEB_ATP_TILE_SIZE + px) + 1] = (unsigned char)(v >> 8);
        }
    }
}

static inline uint32_t atp_fixture_count(const struct atp_fixture *f)
{
    uint32_t n = 0;
    int z;

    for (z = f->z0; z <= f->z1; z++) {
        uint32_t side = (uint32_t)f->span << (z - f->z0);

        n += side * side;
    }
    return n;
}

/* The pack in memory: malloc'd, *len its size. Tiles in (z, x, y) order. */
static inline unsigned char *atp_fixture_build(const struct atp_fixture *f, size_t *len)
{
    static const char fake[] = "DOORS-FAKE-IMAGE 256 256\n";
    uint32_t count = atp_fixture_count(f);
    size_t payload = f->format == WEB_ATP_RGB565 ? (size_t)WEB_ATP_RGB565_BYTES : sizeof(fake) - 1;
    size_t data_off = WEB_ATP_HEADER_BYTES + (size_t)count * WEB_ATP_ENTRY_BYTES;
    size_t total = data_off + (size_t)count * payload;
    unsigned char *b = calloc(1, total);
    uint32_t i = 0;
    int z;

    if (!b) {
        return NULL;
    }
    for (z = f->z0; z <= f->z1; z++) {
        int side = f->span << (z - f->z0);
        int bx = f->x0 << (z - f->z0);
        int by = f->y0 << (z - f->z0);
        int x;
        int y;

        for (x = bx; x < bx + side; x++) {
            for (y = by; y < by + side; y++) {
                unsigned char *e = b + WEB_ATP_HEADER_BYTES + (size_t)i * WEB_ATP_ENTRY_BYTES;
                size_t off = data_off + (size_t)i * payload;

                e[0] = (unsigned char)z;
                atp_put32(e + 4, (uint32_t)x);
                atp_put32(e + 8, (uint32_t)y);
                atp_put32(e + 12, (uint32_t)off);
                atp_put32(e + 16, (uint32_t)payload);
                if (f->format == WEB_ATP_RGB565) {
                    atp_fixture_pixels(z, x, y, b + off);
                } else {
                    memcpy(b + off, fake, payload);
                }
                i++;
            }
        }
    }
    memcpy(b, "ATLASTP1", 8);
    atp_put16(b + 8, WEB_ATP_VERSION);
    atp_put16(b + 10, WEB_ATP_TILE_SIZE);
    b[12] = (unsigned char)f->format;
    b[13] = (unsigned char)f->z0;
    b[14] = (unsigned char)f->z1;
    b[15] = 1;
    atp_put32(b + 16, count);
    atp_put32(b + 20, WEB_ATP_HEADER_BYTES);
    atp_put32(b + 24, (uint32_t)data_off);
    for (i = 0; i < 4; i++) {
        atp_put32(b + 28 + 4 * i, (uint32_t)f->bounds[i]);
    }
    atp_put32(b + 44, atp_fixture_crc32(b + WEB_ATP_HEADER_BYTES, (size_t)count * WEB_ATP_ENTRY_BYTES));
    *len = total;
    return b;
}

/* Set the header's index CRC again, after a test changed the index. */
static inline void atp_fixture_recrc(unsigned char *b)
{
    uint32_t count = (uint32_t)b[16] | ((uint32_t)b[17] << 8) | ((uint32_t)b[18] << 16) | ((uint32_t)b[19] << 24);

    atp_put32(b + 44, atp_fixture_crc32(b + WEB_ATP_HEADER_BYTES, (size_t)count * WEB_ATP_ENTRY_BYTES));
}

static inline int atp_fixture_save(const char *path, const unsigned char *b, size_t len)
{
    FILE *f = fopen(path, "wb");
    int ok;

    if (!f) {
        return -1;
    }
    ok = fwrite(b, 1, len, f) == len;
    return fclose(f) == 0 && ok ? 0 : -1;
}

/* Build and write in one. 0, or -1. */
static inline int atp_fixture_write(const char *path, const struct atp_fixture *f)
{
    size_t len = 0;
    unsigned char *b = atp_fixture_build(f, &len);
    int r = b ? atp_fixture_save(path, b, len) : -1;

    free(b);
    return r;
}

#endif
