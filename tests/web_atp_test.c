/*
 * ATLAS tile packs (core/web/web_atp.h): a pack written the way ATLAS
 * writes one is read whole; a pack broken in any of the ways a card or a
 * stranger can break one is refused when it is opened, and no byte of a
 * pack can send the reader outside the file or its own buffers.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "atp_fixture.h"
#include "web/web_atp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int checks;
static int failed;
static char root[] = "/tmp/web_atp_test.XXXXXX";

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

static const char *path_of(const char *name)
{
    static char p[600];

    snprintf(p, sizeof(p), "%s/%s", root, name);
    return p;
}

/* Oslo at zoom 10: tile 541/297 and its neighbours, as ATLAS's
 * oslo-nordmarka pack starts. */
static struct atp_fixture oslo(int format)
{
    struct atp_fixture f = { format, 10, 12, 541, 297, 2, { 105200000, 598600000, 109800000, 601200000 } };

    return f;
}

/* The pack with one change made by `change`, saved, and whether it opens. */
static int opens(const char *name, const struct atp_fixture *f, void (*change)(unsigned char *b, size_t *len),
                 const char *want_why)
{
    size_t len = 0;
    unsigned char *b = atp_fixture_build(f, &len);
    struct web_atp p;
    char why[16] = "";
    int r;

    if (change) {
        change(b, &len);
    }
    atp_fixture_save(path_of(name), b, len);
    free(b);
    r = web_atp_open(&p, path_of(name), why, sizeof(why));
    if (r == 0) {
        web_atp_close(&p);
    } else if (want_why && strcmp(why, want_why) != 0) {
        printf("     (%s: refused as \"%s\", expected \"%s\")\n", name, why, want_why);
        return 1; /* refused for the wrong reason: reported as "opened" */
    }
    return r == 0;
}

static void magic(unsigned char *b, size_t *len) { (void)len; b[0] = 'X'; }
static void version(unsigned char *b, size_t *len) { (void)len; b[8] = 2; }
static void tilesize(unsigned char *b, size_t *len) { (void)len; atp_put16(b + 10, 512); }
static void payload(unsigned char *b, size_t *len) { (void)len; b[12] = 9; }
static void empty(unsigned char *b, size_t *len) { (void)len; atp_put32(b + 16, 0); }
static void huge(unsigned char *b, size_t *len) { (void)len; atp_put32(b + 16, 0x7fffffffu); }
static void unsorted_flag(unsigned char *b, size_t *len) { (void)len; b[15] = 0; }
static void zooms_swapped(unsigned char *b, size_t *len) { (void)len; b[13] = 12; b[14] = 10; }
static void zoom_past(unsigned char *b, size_t *len) { (void)len; b[14] = 40; }
static void index_in_header(unsigned char *b, size_t *len) { (void)len; atp_put32(b + 20, 32); }
static void data_past_end(unsigned char *b, size_t *len) { atp_put32(b + 24, (uint32_t)*len + 1); }
static void index_over_data(unsigned char *b, size_t *len) { (void)len; atp_put32(b + 24, WEB_ATP_HEADER_BYTES + 20); }
static void short_header(unsigned char *b, size_t *len) { (void)b; *len = 40; }
static void cut_index(unsigned char *b, size_t *len) { (void)b; *len = WEB_ATP_HEADER_BYTES + 30; }
static void cut_data(unsigned char *b, size_t *len) { (void)b; *len -= 1; }
static void crc(unsigned char *b, size_t *len) { (void)len; b[44] ^= 1; }
static void index_bit(unsigned char *b, size_t *len) { (void)len; b[WEB_ATP_HEADER_BYTES + 4] ^= 1; }

static unsigned char *entry(unsigned char *b, int i)
{
    return b + WEB_ATP_HEADER_BYTES + (size_t)i * WEB_ATP_ENTRY_BYTES;
}

/* Changes to the index that keep its CRC right: a pack made wrong, not one
 * damaged on the way. */
static void swap_two(unsigned char *b, size_t *len)
{
    unsigned char t[WEB_ATP_ENTRY_BYTES];

    (void)len;
    memcpy(t, entry(b, 0), sizeof(t));
    memcpy(entry(b, 0), entry(b, 1), sizeof(t));
    memcpy(entry(b, 1), t, sizeof(t));
    atp_fixture_recrc(b);
}

static void twice(unsigned char *b, size_t *len)
{
    (void)len;
    memcpy(entry(b, 1), entry(b, 0), WEB_ATP_ENTRY_BYTES);
    atp_fixture_recrc(b);
}

static void offset_past_end(unsigned char *b, size_t *len)
{
    atp_put32(entry(b, 2) + 12, (uint32_t)*len - 4);
    atp_fixture_recrc(b);
}

static void offset_in_index(unsigned char *b, size_t *len)
{
    (void)len;
    atp_put32(entry(b, 2) + 12, WEB_ATP_HEADER_BYTES);
    atp_fixture_recrc(b);
}

static void offset_wraps(unsigned char *b, size_t *len)
{
    (void)len;
    atp_put32(entry(b, 2) + 12, 0xfffffff0u);
    atp_put32(entry(b, 2) + 16, 0x40u);
    atp_fixture_recrc(b);
}

static void length_none(unsigned char *b, size_t *len)
{
    (void)len;
    atp_put32(entry(b, 2) + 16, 0);
    atp_fixture_recrc(b);
}

static void length_huge(unsigned char *b, size_t *len)
{
    (void)len;
    atp_put32(entry(b, 2) + 16, WEB_ATP_PAYLOAD_MAX + 1);
    atp_fixture_recrc(b);
}

static void off_the_grid(unsigned char *b, size_t *len)
{
    (void)len;
    atp_put32(entry(b, 3) + 4, 1u << 10); /* x = 1024 at zoom 10 */
    atp_fixture_recrc(b);
}

static void zoom_outside(unsigned char *b, size_t *len)
{
    uint32_t count = atp_fixture_count(&(struct atp_fixture){ 2, 10, 12, 541, 297, 2, { 0, 0, 0, 0 } });

    (void)len;
    entry(b, (int)count - 1)[0] = 13; /* the header says 10-12 */
    atp_fixture_recrc(b);
}

static void rgb565_short(unsigned char *b, size_t *len)
{
    (void)len;
    atp_put32(entry(b, 0) + 16, WEB_ATP_RGB565_BYTES - 2);
    atp_fixture_recrc(b);
}

static void no_bounds(unsigned char *b, size_t *len)
{
    (void)len;
    atp_put32(b + 28, (uint32_t)2000000000); /* west of nowhere */
}

static void whole(void)
{
    struct atp_fixture f = oslo(WEB_ATP_RGB565);
    struct web_atp p;
    unsigned char *body = NULL;
    unsigned char *want = malloc(WEB_ATP_RGB565_BYTES);
    size_t len = 0;
    uint32_t off;
    uint32_t n;
    char why[16] = "";
    int ok = 1;
    int z;

    check("a pack is written", atp_fixture_write(path_of("oslo.atp"), &f) == 0);
    check("and opens", web_atp_open(&p, path_of("oslo.atp"), why, sizeof(why)) == 0);
    check("its header is read: RGB565, zoom 10 to 12, 84 tiles",
          p.format == WEB_ATP_RGB565 && p.min_zoom == 10 && p.max_zoom == 12 && p.count == 84);
    check("and its bounds", p.have_bounds && p.west == 105200000 && p.north == 601200000);
    for (z = f.z0; z <= f.z1; z++) {
        int side = f.span << (z - f.z0);
        int x;
        int y;

        for (x = f.x0 << (z - f.z0); x < (f.x0 << (z - f.z0)) + side; x++) {
            for (y = f.y0 << (z - f.z0); y < (f.y0 << (z - f.z0)) + side; y++) {
                ok = ok && web_atp_find(&p, z, x, y, &off, &n) == 0 && n == WEB_ATP_RGB565_BYTES;
            }
        }
    }
    check("every tile in it is found", ok);
    p.probes = 0;
    web_atp_find(&p, 12, 2165, 1189, &off, &n);
    check("by a binary search of the index on disk: at most 7 entries read for 84", p.probes > 0 && p.probes <= 7);
    check("a tile beside the pack is not in it", web_atp_find(&p, 10, 540, 297, &off, &n) != 0 &&
                                                     web_atp_find(&p, 10, 543, 297, &off, &n) != 0 &&
                                                     web_atp_find(&p, 12, 2164, 1196, &off, &n) != 0);
    check("nor one at a zoom it has not", web_atp_find(&p, 9, 270, 148, &off, &n) != 0 &&
                                              web_atp_find(&p, 13, 4330, 2378, &off, &n) != 0);
    check("nor one with a negative address", web_atp_find(&p, 10, -1, 297, &off, &n) != 0 &&
                                                 web_atp_find(&p, -1, 0, 0, &off, &n) != 0);
    atp_fixture_pixels(11, 1083, 595, want);
    check("a tile's payload is the bytes that were packed",
          web_atp_read(&p, 11, 1083, 595, &body, &len) == 0 && len == WEB_ATP_RGB565_BYTES &&
              memcmp(body, want, len) == 0);
    free(body);
    check("and a tile not there gives nothing", web_atp_read(&p, 11, 1, 1, &body, &len) != 0 && body == NULL);
    web_atp_close(&p);
    check("closed, it finds nothing", web_atp_find(&p, 10, 541, 297, &off, &n) != 0);
    web_atp_close(&p); /* twice is harmless */
    free(want);

    f = oslo(WEB_ATP_PNG);
    check("a pack of encoded pictures opens too", opens("png.atp", &f, NULL, NULL));
    f = oslo(WEB_ATP_JPEG);
    check("PNG or JPEG", opens("jpeg.atp", &f, NULL, NULL));
    check("the CRC-32 is the IEEE one", web_atp_crc32(0, (const unsigned char *)"123456789", 9) == 0xCBF43926u);
}

static void refused(void)
{
    struct atp_fixture f = oslo(WEB_ATP_RGB565);
    struct web_atp p;
    char why[16] = "";
    char link[700];

    check("no such file is not a pack", web_atp_open(&p, path_of("absent.atp"), why, sizeof(why)) != 0 &&
                                            strcmp(why, "open") == 0 && p.fd < 0);
    check("nor is a directory", web_atp_open(&p, root, why, sizeof(why)) != 0 && strcmp(why, "open") == 0);
    atp_fixture_write(path_of("real.atp"), &f);
    snprintf(link, sizeof(link), "%s/link.atp", root);
    check("nor a link to one: a pack is never opened through a link",
          symlink(path_of("real.atp"), link) == 0 && web_atp_open(&p, link, why, sizeof(why)) != 0 &&
              strcmp(why, "open") == 0);
    check("an empty path is refused", web_atp_open(&p, "", why, sizeof(why)) != 0);

    check("a file that is not an ATP pack", !opens("magic.atp", &f, magic, "format"));
    check("one cut off inside its header", !opens("short.atp", &f, short_header, "format"));
    check("a version this reader does not know", !opens("version.atp", &f, version, "version"));
    check("tiles that are not 256 pixels", !opens("tilesize.atp", &f, tilesize, "tilesize"));
    check("a payload format it does not know", !opens("payload.atp", &f, payload, "payload"));
    check("a pack of no tiles", !opens("empty.atp", &f, empty, "empty"));
    check("a pack claiming two thousand million tiles", !opens("huge.atp", &f, huge, "large"));
    check("an index not said to be sorted", !opens("flag.atp", &f, unsorted_flag, "broken"));
    check("zooms the wrong way round", !opens("zooms.atp", &f, zooms_swapped, "broken"));
    check("a zoom past any map", !opens("zoom40.atp", &f, zoom_past, "broken"));
    check("an index inside the header", !opens("index.atp", &f, index_in_header, "broken"));
    check("data starting past the end of the file", !opens("data.atp", &f, data_past_end, "broken"));
    check("an index that runs into the data", !opens("overlap.atp", &f, index_over_data, "broken"));
    check("a file cut off inside its index", !opens("cutindex.atp", &f, cut_index, "broken"));
    check("a file cut off inside its last tile", !opens("cutdata.atp", &f, cut_data, "broken"));
    check("an index whose CRC does not hold", !opens("crc.atp", &f, crc, "broken"));
    check("an index with one bit changed", !opens("bit.atp", &f, index_bit, "broken"));
    check("two entries out of order, CRC and all", !opens("swap.atp", &f, swap_two, "broken"));
    check("the same tile twice", !opens("twice.atp", &f, twice, "broken"));
    check("a tile said to lie past the end of the file", !opens("past.atp", &f, offset_past_end, "broken"));
    check("a tile said to lie in the index", !opens("inindex.atp", &f, offset_in_index, "broken"));
    check("an offset and length that wrap round 4 GiB", !opens("wrap.atp", &f, offset_wraps, "broken"));
    check("a tile of no bytes", !opens("none.atp", &f, length_none, "broken"));
    check("a tile over the payload limit", !opens("big.atp", &f, length_huge, "broken"));
    check("a tile off its zoom's grid", !opens("grid.atp", &f, off_the_grid, "broken"));
    check("a tile at a zoom the header does not have", !opens("zoomout.atp", &f, zoom_outside, "broken"));
    check("a raw tile that is not exactly a tile of pixels", !opens("rgb.atp", &f, rgb565_short, "broken"));
    check("bounds that are no box on the globe are left out, and the pack still read",
          opens("nobounds.atp", &f, no_bounds, NULL) &&
              web_atp_open(&p, path_of("nobounds.atp"), why, sizeof(why)) == 0 && !p.have_bounds);
    web_atp_close(&p);
}

/* A pack that changes after it was opened (the card pulled, the file
 * rewritten): a find that reads a bad entry gives nothing. */
static void changed_under(void)
{
    struct atp_fixture f = oslo(WEB_ATP_RGB565);
    struct web_atp p;
    unsigned char *body = NULL;
    size_t len = 0;
    char why[16];
    uint32_t off;
    uint32_t n;

    atp_fixture_write(path_of("live.atp"), &f);
    check("a pack opened", web_atp_open(&p, path_of("live.atp"), why, sizeof(why)) == 0);
    check("and then cut short under the reader", truncate(path_of("live.atp"), WEB_ATP_HEADER_BYTES + 100) == 0);
    check("gives no tile, and no read past the file", web_atp_read(&p, 12, 2167, 1191, &body, &len) != 0 &&
                                                         web_atp_find(&p, 12, 2167, 1191, &off, &n) != 0);
    web_atp_close(&p);
}

/* Any bytes at all in the header and the index: opened or refused, never a
 * crash, and what an opened one finds is inside the file. */
static void scrambled(void)
{
    struct atp_fixture f = oslo(WEB_ATP_PNG);
    size_t len = 0;
    unsigned char *clean = atp_fixture_build(&f, &len);
    unsigned char *b = malloc(len);
    size_t head = WEB_ATP_HEADER_BYTES + (size_t)atp_fixture_count(&f) * WEB_ATP_ENTRY_BYTES;
    unsigned seed = 20261201u;
    int opened = 0;
    int ok = 1;
    int round;

    for (round = 0; round < 3000; round++) {
        struct web_atp p;
        char why[16];
        int flips = 1 + (int)(seed % 4);
        int i;

        memcpy(b, clean, len);
        for (i = 0; i < flips; i++) {
            seed = seed * 1103515245u + 12345u;
            b[(seed >> 8) % head] = (unsigned char)(seed >> 20);
        }
        if (round % 3 == 0 && memcmp(b + 16, clean + 16, 4) == 0) {
            atp_fixture_recrc(b); /* a pack made wrong, with a CRC that holds */
        }
        atp_fixture_save(path_of("fuzz.atp"), b, len);
        if (web_atp_open(&p, path_of("fuzz.atp"), why, sizeof(why)) == 0) {
            int z;

            opened++;
            for (z = 0; z <= 19 && ok; z++) {
                uint32_t off = 0;
                uint32_t n = 0;

                if (web_atp_find(&p, z, 541 << (z > 10 ? z - 10 : 0), 297 << (z > 10 ? z - 10 : 0), &off, &n) == 0) {
                    ok = n > 0 && n <= WEB_ATP_PAYLOAD_MAX && (uint64_t)off + n <= len && off >= p.data_off;
                }
            }
            web_atp_close(&p);
        }
    }
    printf("     3000 scrambled packs: %d still opened\n", opened);
    check("3000 scrambled packs: each refused or read inside its own file", ok);
    free(clean);
    free(b);
}

int main(void)
{
    char cmd[700];

    if (!mkdtemp(root)) {
        perror("mkdtemp");
        return 1;
    }
    whole();
    refused();
    changed_under();
    scrambled();
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", root);
    if (system(cmd) != 0) {
        printf("note: %s was not removed\n", root);
    }
    printf("web_atp_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
