/*
 * ATLAS Tile Pack reader. See web_atp.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "web/web_atp.h"

#include "web/web_tiles.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Index entries checked per read when a pack is opened. */
#define CHECK_BATCH 512

struct entry {
    int z;
    uint32_t x;
    uint32_t y;
    uint32_t off;
    uint32_t len;
};

static uint16_t le16(const unsigned char *b)
{
    return (uint16_t)(b[0] | (b[1] << 8));
}

static uint32_t le32(const unsigned char *b)
{
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

uint32_t web_atp_crc32(uint32_t crc, const unsigned char *data, size_t len)
{
    size_t i;
    int k;

    crc = ~crc;
    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc & 1) ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
        }
    }
    return ~crc;
}

/* Exactly len bytes at off, or -1. */
static int read_at(int fd, uint64_t off, unsigned char *buf, size_t len)
{
    size_t got = 0;

    while (got < len) {
        ssize_t r = pread(fd, buf + got, len - got, (off_t)(off + got));

        if (r < 0 && errno == EINTR) {
            continue;
        }
        if (r <= 0) {
            return -1;
        }
        got += (size_t)r;
    }
    return 0;
}

static void entry_of(const unsigned char *b, struct entry *e)
{
    e->z = b[0];
    e->x = le32(b + 4);
    e->y = le32(b + 8);
    e->off = le32(b + 12);
    e->len = le32(b + 16);
}

/* -1, 0 or 1 as a sorts before, with or after (z, x, y). */
static int order(const struct entry *a, int z, uint32_t x, uint32_t y)
{
    if (a->z != z) {
        return a->z < z ? -1 : 1;
    }
    if (a->x != x) {
        return a->x < x ? -1 : 1;
    }
    if (a->y != y) {
        return a->y < y ? -1 : 1;
    }
    return 0;
}

static int refuse(struct web_atp *p, char *why, size_t why_len, const char *what)
{
    if (why && why_len) {
        snprintf(why, why_len, "%s", what);
    }
    web_atp_close(p);
    return -1;
}

/* The whole index, once: its CRC, its order, and every entry inside the
 * file, inside the pack's zooms and inside its zoom's grid. */
static int check_index(struct web_atp *p, uint32_t want_crc)
{
    unsigned char buf[CHECK_BATCH * WEB_ATP_ENTRY_BYTES];
    struct entry prev = { -1, 0, 0, 0, 0 };
    uint32_t crc = 0;
    uint32_t done = 0;

    while (done < p->count) {
        uint32_t n = p->count - done < CHECK_BATCH ? p->count - done : CHECK_BATCH;
        uint32_t i;

        if (read_at(p->fd, (uint64_t)p->index_off + (uint64_t)done * WEB_ATP_ENTRY_BYTES, buf,
                    (size_t)n * WEB_ATP_ENTRY_BYTES) != 0) {
            return -1;
        }
        crc = web_atp_crc32(crc, buf, (size_t)n * WEB_ATP_ENTRY_BYTES);
        for (i = 0; i < n; i++) {
            struct entry e;

            entry_of(buf + (size_t)i * WEB_ATP_ENTRY_BYTES, &e);
            if (e.z < p->min_zoom || e.z > p->max_zoom || e.x >= (1u << e.z) || e.y >= (1u << e.z)) {
                return -1;
            }
            if (e.len == 0 || e.len > WEB_ATP_PAYLOAD_MAX || e.off < p->data_off ||
                (uint64_t)e.off + e.len > p->size) {
                return -1;
            }
            if (p->format == WEB_ATP_RGB565 && e.len != WEB_ATP_RGB565_BYTES) {
                return -1;
            }
            /* Strictly ascending: sorted, and no tile twice. */
            if (prev.z >= 0 && order(&prev, e.z, e.x, e.y) >= 0) {
                return -1;
            }
            prev = e;
        }
        done += n;
    }
    return crc == want_crc ? 0 : -1;
}

int web_atp_open(struct web_atp *p, const char *path, char *why, size_t why_len)
{
    unsigned char h[WEB_ATP_HEADER_BYTES];
    struct stat st;
    int64_t b[4];
    int i;

    memset(p, 0, sizeof(*p));
    p->fd = -1;
    if (!path || !*path) {
        return refuse(p, why, why_len, "open");
    }
    p->fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (p->fd < 0 || fstat(p->fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        return refuse(p, why, why_len, "open");
    }
    p->size = (uint64_t)st.st_size;
    if (p->size < WEB_ATP_HEADER_BYTES || read_at(p->fd, 0, h, sizeof(h)) != 0 ||
        memcmp(h, "ATLASTP1", 8) != 0) {
        return refuse(p, why, why_len, "format");
    }
    if (le16(h + 8) != WEB_ATP_VERSION) {
        return refuse(p, why, why_len, "version");
    }
    if (le16(h + 10) != WEB_ATP_TILE_SIZE) {
        return refuse(p, why, why_len, "tilesize");
    }
    p->format = h[12];
    if (p->format != WEB_ATP_PNG && p->format != WEB_ATP_RGB565 && p->format != WEB_ATP_JPEG) {
        return refuse(p, why, why_len, "payload");
    }
    p->min_zoom = h[13];
    p->max_zoom = h[14];
    p->count = le32(h + 16);
    p->index_off = le32(h + 20);
    p->data_off = le32(h + 24);
    if (p->count == 0) {
        return refuse(p, why, why_len, "empty");
    }
    if (p->count > WEB_ATP_TILES_MAX) {
        return refuse(p, why, why_len, "large");
    }
    /* The index is sorted (bit 0: the search depends on it), sits after the
     * header and before the data, whole, and all of it is in the file. */
    if (!(h[15] & 1) || p->min_zoom > p->max_zoom || p->max_zoom > WEB_TILE_ZOOM_MAX ||
        p->index_off < WEB_ATP_HEADER_BYTES ||
        (uint64_t)p->index_off + (uint64_t)p->count * WEB_ATP_ENTRY_BYTES > p->data_off ||
        p->data_off > p->size) {
        return refuse(p, why, why_len, "broken");
    }
    if (check_index(p, le32(h + 44)) != 0) {
        return refuse(p, why, why_len, "broken");
    }
    for (i = 0; i < 4; i++) {
        b[i] = (int32_t)le32(h + 28 + 4 * i);
    }
    p->have_bounds = b[0] >= -1800000000LL && b[2] <= 1800000000LL && b[0] < b[2] && b[1] >= -900000000LL &&
                     b[3] <= 900000000LL && b[1] < b[3];
    if (p->have_bounds) {
        p->west = (int32_t)b[0];
        p->south = (int32_t)b[1];
        p->east = (int32_t)b[2];
        p->north = (int32_t)b[3];
    }
    return 0;
}

void web_atp_close(struct web_atp *p)
{
    if (p && p->fd >= 0) {
        close(p->fd);
    }
    if (p) {
        p->fd = -1;
    }
}

int web_atp_find(struct web_atp *p, int z, int x, int y, uint32_t *off, uint32_t *len)
{
    uint32_t lo = 0;
    uint32_t hi;

    if (!p || p->fd < 0 || z < p->min_zoom || z > p->max_zoom || x < 0 || y < 0) {
        return -1;
    }
    hi = p->count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        unsigned char b[WEB_ATP_ENTRY_BYTES];
        struct entry e;
        int c;

        if (read_at(p->fd, (uint64_t)p->index_off + (uint64_t)mid * WEB_ATP_ENTRY_BYTES, b, sizeof(b)) != 0) {
            return -1;
        }
        p->probes++;
        entry_of(b, &e);
        c = order(&e, z, (uint32_t)x, (uint32_t)y);
        if (c == 0) {
            /* Checked when the pack was opened, and again now: the file is
             * someone else's, and may have changed under us. */
            if (e.len == 0 || e.len > WEB_ATP_PAYLOAD_MAX || e.off < p->data_off ||
                (uint64_t)e.off + e.len > p->size) {
                return -1;
            }
            *off = e.off;
            *len = e.len;
            return 0;
        }
        if (c < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return -1;
}

int web_atp_read(struct web_atp *p, int z, int x, int y, unsigned char **body, size_t *len)
{
    uint32_t off;
    uint32_t n;
    unsigned char *b;

    *body = NULL;
    *len = 0;
    if (web_atp_find(p, z, x, y, &off, &n) != 0) {
        return -1;
    }
    b = malloc((size_t)n + 1);
    if (!b) {
        return -1;
    }
    if (read_at(p->fd, off, b, n) != 0) {
        free(b);
        return -1;
    }
    b[n] = '\0';
    *body = b;
    *len = n;
    return 0;
}
