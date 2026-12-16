/*
 * PacketShark's pcapng writer and reader (core/pocketpcap/ppc_pcapng.h;
 * docs/apps/packetshark/EVIDENCE.md §1).
 *
 * What is checked:
 *   - every block and option the writer makes, read back by an independent
 *     walk of the bytes here: the Section Header (byte-order magic, version
 *     1.0, no section length, shb_os, shb_userappl, a comment per line), the
 *     Interface Description (link type, snaplen, if_name, if_description,
 *     if_tsresol 9, if_filter with its type byte), the Enhanced Packet
 *     (interface 0, ns stamp high and low, lengths, data padded, epb_flags
 *     only when the direction is known, comments), the Interface Statistics
 *     (start and end, and each counter only when known); every block's two
 *     lengths, its padding and opt_endofopt; strings left out when empty and
 *     cut at a character's start; the writer refusing what the reader would;
 *   - the reader on what the writer made: the packets, stamps, lengths and
 *     directions (a record's PPC_F_DIRKNOWN and PPC_F_OUT to epb_flags and
 *     back to pkttype);
 *   - a packet's number (epb_packetid, RECORDER): written when asked for,
 *     the block as it was to the byte when not, and read back;
 *   - files built by hand, as another tool writes them: the default
 *     microsecond resolution, every if_tsresol form (powers of 10 and 2)
 *     and if_tsoffset, Simple and obsolete Packet Blocks, blocks to skip;
 *   - damaged files refused with a reason and never read past: every cut
 *     of a whole file, lying lengths, huge lengths, a big-endian section,
 *     two interfaces, a second section, a zero-length block, a packet
 *     before its interface or of another, an option past its block, a link
 *     type that is neither Ethernet nor radiotap, another version;
 *   - ppc_capfile (ppc_pcapfile.h) telling the two formats apart.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_pcapfile.h"
#include "pocketpcap/ppc_pcapng.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failed;
static int checks;
static char path[128];

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    } else {
        printf("ok   %s\n", what);
    }
}

/* ---- bytes ------------------------------------------------------------------------------- */

#define BB_MAX (256u * 1024u)

struct bb {
    uint8_t b[BB_MAX];
    size_t n;
};

static struct bb F; /* the file being built */

static void b_raw(struct bb *x, const void *p, size_t n)
{
    if (x->n + n <= BB_MAX) {
        memcpy(x->b + x->n, p, n);
        x->n += n;
    }
}

static void b8(struct bb *x, uint8_t v)
{
    b_raw(x, &v, 1);
}

static void b16(struct bb *x, uint16_t v)
{
    b8(x, (uint8_t)v);
    b8(x, (uint8_t)(v >> 8));
}

static void b32(struct bb *x, uint32_t v)
{
    b16(x, (uint16_t)v);
    b16(x, (uint16_t)(v >> 16));
}

static void b64(struct bb *x, uint64_t v)
{
    b32(x, (uint32_t)v);
    b32(x, (uint32_t)(v >> 32));
}

static void bpad(struct bb *x)
{
    while (x->n & 3u) {
        b8(x, 0);
    }
}

static size_t blk_begin(struct bb *x, uint32_t type)
{
    size_t at = x->n;

    b32(x, type);
    b32(x, 0);
    return at;
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void blk_end(struct bb *x, size_t at)
{
    uint32_t len;

    bpad(x);
    b32(x, 0);
    len = (uint32_t)(x->n - at);
    put_le32(x->b + at + 4, len);
    put_le32(x->b + x->n - 4, len);
}

static void bopt(struct bb *x, uint16_t code, const void *v, uint16_t len)
{
    b16(x, code);
    b16(x, len);
    b_raw(x, v, len);
    bpad(x);
}

static void bopt_end(struct bb *x)
{
    b32(x, 0);
}

static void h_shb(struct bb *x)
{
    size_t at = blk_begin(x, 0x0A0D0D0Au);

    b32(x, 0x1A2B3C4Du);
    b16(x, 1);
    b16(x, 0);
    b64(x, UINT64_MAX);
    blk_end(x, at);
}

/* An Interface Description; res < 0: no if_tsresol; off: if_tsoffset when has_off. */
static void h_idb(struct bb *x, uint16_t lt, uint32_t snap, int res, int has_off, int64_t off)
{
    size_t at = blk_begin(x, 1);

    b16(x, lt);
    b16(x, 0);
    b32(x, snap);
    if (res >= 0 || has_off) {
        if (res >= 0) {
            uint8_t r = (uint8_t)res;

            bopt(x, 9, &r, 1);
        }
        if (has_off) {
            uint8_t o[8];
            uint64_t u = (uint64_t)off;
            int i;

            for (i = 0; i < 8; i++) {
                o[i] = (uint8_t)(u >> (8 * i));
            }
            bopt(x, 14, o, 8);
        }
        bopt_end(x);
    }
    blk_end(x, at);
}

/* An Enhanced Packet Block; flags < 0: no epb_flags. */
static void h_epb(struct bb *x, uint32_t ifc, uint64_t ts, const uint8_t *d, uint32_t cap, uint32_t orig, long flags)
{
    size_t at = blk_begin(x, 6);

    b32(x, ifc);
    b32(x, (uint32_t)(ts >> 32));
    b32(x, (uint32_t)ts);
    b32(x, cap);
    b32(x, orig);
    b_raw(x, d, cap);
    bpad(x);
    if (flags >= 0) {
        uint8_t f[4] = { (uint8_t)flags, (uint8_t)(flags >> 8), 0, 0 };

        bopt(x, 2, f, 4);
        bopt(x, 1, "a comment another tool wrote", 28);
        bopt_end(x);
    }
    blk_end(x, at);
}

static void h_spb(struct bb *x, const uint8_t *d, uint32_t orig, uint32_t in_block)
{
    size_t at = blk_begin(x, 3);

    b32(x, orig);
    b_raw(x, d, in_block);
    blk_end(x, at);
}

static void h_other(struct bb *x, uint32_t type, uint32_t body)
{
    size_t at = blk_begin(x, type);
    uint32_t i;

    for (i = 0; i < body; i++) {
        b8(x, (uint8_t)(0x40 + (i % 26)));
    }
    blk_end(x, at);
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int store(const struct bb *x, size_t n)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    int ok;

    if (fd < 0) {
        return -1;
    }
    ok = write(fd, x->b, n) == (ssize_t)n;
    close(fd);
    return ok ? 0 : -1;
}

/* ---- the reader on a stored file ----------------------------------------------------------- */

static struct ppc_pcapng_reader rd;

#define READ_MAX 64

struct got {
    int open;          /* ppc_pcapng_open's result */
    int end;           /* the last ppc_pcapng_next's: 0 a clean end, -1 damaged */
    unsigned n;
    uint64_t ts[READ_MAX];
    uint32_t cap[READ_MAX];
    uint32_t wire[READ_MAX];
    uint8_t dir[READ_MAX];
    uint8_t first[READ_MAX];
    char why[96];
};

static void read_file(const struct bb *x, size_t n, struct got *g)
{
    struct ppc_frame f;
    int fd;
    int r;

    memset(g, 0, sizeof(*g));
    g->open = -1;
    g->end = -2;
    if (store(x, n) != 0 || (fd = open(path, O_RDONLY)) < 0) {
        return;
    }
    g->open = ppc_pcapng_open(&rd, fd);
    if (g->open == 0) {
        while ((r = ppc_pcapng_next(&rd, &f)) == 1) {
            if (g->n < READ_MAX) {
                g->ts[g->n] = f.ts_ns;
                g->cap[g->n] = f.cap_len;
                g->wire[g->n] = f.wire_len;
                g->dir[g->n] = f.pkttype;
                g->first[g->n] = f.cap_len ? f.data[0] : 0;
            }
            g->n++;
        }
        g->end = r;
        /* after the end, the end again; after damage, damage again */
        if (ppc_pcapng_next(&rd, &f) != r) {
            g->end = -3;
        }
    }
    snprintf(g->why, sizeof(g->why), "%s", rd.why);
    close(fd);
}

/* ---- an independent walk of the writer's bytes --------------------------------------------- */

/* The option list of a block: whether it is well formed (each option
 * inside, padded, ending with opt_endofopt when it has any), and the
 * value of option `code`'s k-th occurrence. */
struct opt_find {
    int ok;
    int count;
    const uint8_t *v;
    uint16_t len;
    int ended;
};

static struct opt_find opt_in(const uint8_t *blk, uint32_t from, uint16_t code, int k)
{
    struct opt_find o;
    uint32_t len = le32(blk + 4);
    uint32_t off = from;
    int seen = 0;
    int any = 0;

    memset(&o, 0, sizeof(o));
    o.ok = 1;
    while (off < len - 4u) {
        uint16_t c = le16(blk + off);
        uint16_t l = le16(blk + off + 2);

        if (c == 0) {
            o.ended = l == 0 && off + 4u == len - 4u;
            break;
        }
        any = 1;
        if (off + 4u + ((l + 3u) & ~3u) > len - 4u) {
            o.ok = 0;
            return o;
        }
        if (c == code) {
            if (seen == k) {
                o.v = blk + off + 4;
                o.len = l;
            }
            seen++;
        }
        off += 4u + ((l + 3u) & ~3u);
    }
    o.count = seen;
    if (any && !o.ended) {
        o.ok = 0;
    }
    if (!any && off != len - 4u) {
        o.ok = 0;
    }
    return o;
}

static int block_ok(const uint8_t *b, int n, uint32_t type)
{
    return n >= 12 && (n & 3) == 0 && le32(b) == type && le32(b + 4) == (uint32_t)n && le32(b + n - 4) == (uint32_t)n;
}

static int text_is(struct opt_find o, const char *s)
{
    return o.v && o.len == strlen(s) && memcmp(o.v, s, o.len) == 0;
}

static uint8_t blk[PPC_PCAPNG_BLOCK_MAX];

static void test_writer(void)
{
    static const char *const lines[] = { "PacketShark: HEADERS: headers and network plumbing only, no payload",
                                         "", "PacketShark: capture filter: EVERYTHING" };
    struct ppc_pcapng_section s = { "Doors 0.6.0", "PacketShark 0.6.0 (protocol 13)", lines, 3 };
    struct ppc_pcapng_iface ifc = { 1, 65535, "eth0", "HEADERS", "ip or ip6 or arp" };
    struct ppc_pcapng_stats st;
    struct opt_find o;
    uint8_t data[61];
    char longc[700];
    const char *cm[2];
    int n;

    /* the Section Header */
    n = ppc_pcapng_section(blk, sizeof(blk), &s);
    check("SHB: a whole block, its two lengths the same", block_ok(blk, n, 0x0A0D0D0Au));
    check("SHB: little-endian magic, version 1.0, section length not given",
          le32(blk + 8) == 0x1A2B3C4Du && le16(blk + 12) == 1 && le16(blk + 14) == 0 && le32(blk + 16) == 0xffffffffu &&
              le32(blk + 20) == 0xffffffffu);
    check("SHB: shb_os and shb_userappl", text_is(opt_in(blk, 24, 3, 0), "Doors 0.6.0") &&
                                               text_is(opt_in(blk, 24, 4, 0), "PacketShark 0.6.0 (protocol 13)"));
    o = opt_in(blk, 24, 1, 0);
    check("SHB: a comment per line, an empty one left out, and opt_endofopt last",
          o.ok && o.count == 2 && text_is(o, lines[0]) && text_is(opt_in(blk, 24, 1, 1), lines[2]));
    n = ppc_pcapng_section(blk, sizeof(blk), NULL);
    check("SHB: no options at all, and then no opt_endofopt", block_ok(blk, n, 0x0A0D0D0Au) && n == 28);
    check("SHB: a buffer too small is refused", ppc_pcapng_section(blk, 40, &s) == -1);

    /* the Interface Description */
    n = ppc_pcapng_iface(blk, sizeof(blk), &ifc);
    check("IDB: a whole block", block_ok(blk, n, 1));
    check("IDB: link type 1, snaplen 65535", le16(blk + 8) == 1 && le16(blk + 10) == 0 && le32(blk + 12) == 65535);
    o = opt_in(blk, 16, 9, 0);
    check("IDB: if_name, if_description, if_tsresol 9 (ns)",
          text_is(opt_in(blk, 16, 2, 0), "eth0") && text_is(opt_in(blk, 16, 3, 0), "HEADERS") && o.ok && o.len == 1 &&
              o.v[0] == 9);
    o = opt_in(blk, 16, 11, 0);
    check("IDB: if_filter is a type byte 0 then the expression",
          o.ok && o.len == 17 && o.v[0] == 0 && memcmp(o.v + 1, "ip or ip6 or arp", 16) == 0);
    ifc.linktype = 127;
    ifc.name = NULL;
    ifc.description = "";
    ifc.filter = NULL;
    n = ppc_pcapng_iface(blk, sizeof(blk), &ifc);
    check("IDB: radiotap (127); no name, description or filter written when there is none",
          block_ok(blk, n, 1) && le16(blk + 8) == 127 && opt_in(blk, 16, 2, 0).count == 0 &&
              opt_in(blk, 16, 3, 0).count == 0 && opt_in(blk, 16, 11, 0).count == 0 && opt_in(blk, 16, 9, 0).count == 1);
    ifc.linktype = 105;
    check("IDB: another link type is refused", ppc_pcapng_iface(blk, sizeof(blk), &ifc) == -1);

    /* the Enhanced Packet */
    memset(data, 0xab, sizeof(data));
    cm[0] = "PacketShark: RETRANSMISSION";
    cm[1] = "PacketShark: MARK 2 \xc2\xb7 04:13 into the capture";
    n = ppc_pcapng_packet(blk, sizeof(blk), 1735776000123456789ull, data, 61, 1514, PPC_PCAPNG_DIR_OUT, cm, 2);
    check("EPB: a whole block", block_ok(blk, n, 6));
    check("EPB: interface 0, the ns stamp high then low, captured and original lengths",
          le32(blk + 8) == 0 && ((uint64_t)le32(blk + 12) << 32 | le32(blk + 16)) == 1735776000123456789ull &&
              le32(blk + 20) == 61 && le32(blk + 24) == 1514);
    check("EPB: the data, then zeros to 32 bits",
          memcmp(blk + 28, data, 61) == 0 && blk[89] == 0 && blk[90] == 0 && blk[91] == 0);
    o = opt_in(blk, 92, 2, 0);
    check("EPB: epb_flags 2 (outbound)", o.ok && o.len == 4 && le32(o.v) == 2);
    check("EPB: the comments, and opt_endofopt last",
          text_is(opt_in(blk, 92, 1, 0), cm[0]) && text_is(opt_in(blk, 92, 1, 1), cm[1]) && opt_in(blk, 92, 1, 0).ended);
    n = ppc_pcapng_packet(blk, sizeof(blk), 5, data, 60, 60, PPC_PCAPNG_DIR_UNKNOWN, NULL, 0);
    check("EPB: an unknown direction and no comments: no options at all", block_ok(blk, n, 6) && n == 32 + 60);
    n = ppc_pcapng_packet(blk, sizeof(blk), 5, data, 60, 10, PPC_PCAPNG_DIR_IN, NULL, 0);
    check("EPB: inbound is 1; an original length below the captured one is raised to it",
          block_ok(blk, n, 6) && le32(blk + 24) == 60 && le32(opt_in(blk, 88, 2, 0).v) == 1);
    n = ppc_pcapng_packet(blk, sizeof(blk), 5, NULL, 0, 0, PPC_PCAPNG_DIR_UNKNOWN, NULL, 0);
    check("EPB: an empty packet", block_ok(blk, n, 6) && n == 32);
    memset(longc, 0, sizeof(longc));
    longc[0] = 'a';
    for (n = 1; n + 1 < (int)sizeof(longc) - 1; n += 2) {
        longc[n] = (char)0xc2;
        longc[n + 1] = (char)0xb7;
    }
    cm[0] = longc;
    n = ppc_pcapng_packet(blk, sizeof(blk), 5, data, 4, 4, PPC_PCAPNG_DIR_UNKNOWN, cm, 1);
    o = opt_in(blk, 32, 1, 0);
    check("EPB: a long comment is cut to PPC_PCAPNG_COMMENT_MAX, never inside a character",
          block_ok(blk, n, 6) && o.ok && o.len == PPC_PCAPNG_COMMENT_MAX - 1u && (uint8_t)o.v[o.len - 1] == 0xb7);
    check("EPB: refused: data missing, larger than a block, or a buffer too small",
          ppc_pcapng_packet(blk, sizeof(blk), 5, NULL, 4, 4, 0, NULL, 0) == -1 &&
              ppc_pcapng_packet(blk, sizeof(blk), 5, data, PPC_PCAPNG_BLOCK_MAX + 1u, PPC_PCAPNG_BLOCK_MAX + 1u, 0,
                                NULL, 0) == -1 &&
              ppc_pcapng_packet(blk, 40, 5, data, 60, 60, 0, NULL, 0) == -1);

    /* direction from a record's flags (the decoder sets PPC_F_DIRKNOWN) */
    check("direction: PPC_F_DIRKNOWN with PPC_F_OUT is outbound, without it inbound, no PPC_F_DIRKNOWN unknown",
          ppc_pcapng_dir_of(PPC_F_DIRKNOWN | PPC_F_OUT) == PPC_PCAPNG_DIR_OUT &&
              ppc_pcapng_dir_of(PPC_F_DIRKNOWN | PPC_F_BROADCAST) == PPC_PCAPNG_DIR_IN &&
              ppc_pcapng_dir_of(PPC_F_OUT) == PPC_PCAPNG_DIR_UNKNOWN && ppc_pcapng_dir_of(0) == PPC_PCAPNG_DIR_UNKNOWN);

    /* the Interface Statistics */
    memset(&st, 0, sizeof(st));
    st.start_ns = 1735776000000000000ull;
    st.end_ns = 1735776060500000000ull;
    st.ifrecv = 4000;
    st.ifdrop = 3;
    st.osdrop = 7;
    st.usrdeliv = 3990;
    st.have_ifrecv = st.have_ifdrop = st.have_osdrop = st.have_usrdeliv = 1;
    n = ppc_pcapng_stats(blk, sizeof(blk), st.end_ns, &st);
    check("ISB: a whole block, interface 0, its stamp", block_ok(blk, n, 5) && le32(blk + 8) == 0 &&
                                                          ((uint64_t)le32(blk + 12) << 32 | le32(blk + 16)) == st.end_ns);
    o = opt_in(blk, 20, 2, 0);
    check("ISB: isb_starttime and isb_endtime, high word first",
          o.ok && o.len == 8 && ((uint64_t)le32(o.v) << 32 | le32(o.v + 4)) == st.start_ns &&
              opt_in(blk, 20, 3, 0).len == 8 &&
              ((uint64_t)le32(opt_in(blk, 20, 3, 0).v) << 32 | le32(opt_in(blk, 20, 3, 0).v + 4)) == st.end_ns);
    check("ISB: isb_ifrecv, isb_ifdrop, isb_osdrop, isb_usrdeliv as 64-bit counts",
          le32(opt_in(blk, 20, 4, 0).v) == 4000 && le32(opt_in(blk, 20, 5, 0).v) == 3 &&
              le32(opt_in(blk, 20, 7, 0).v) == 7 && le32(opt_in(blk, 20, 8, 0).v) == 3990 &&
              le32(opt_in(blk, 20, 8, 0).v + 4) == 0 && opt_in(blk, 20, 8, 0).ended);
    st.have_ifdrop = st.have_osdrop = 0;
    st.start_ns = 0;
    n = ppc_pcapng_stats(blk, sizeof(blk), 9, &st);
    check("ISB: what is not known is left out", block_ok(blk, n, 5) && opt_in(blk, 20, 2, 0).count == 0 &&
                                                    opt_in(blk, 20, 5, 0).count == 0 && opt_in(blk, 20, 7, 0).count == 0 &&
                                                    opt_in(blk, 20, 3, 0).count == 1 && opt_in(blk, 20, 4, 0).count == 1);
    memset(&st, 0, sizeof(st));
    n = ppc_pcapng_stats(blk, sizeof(blk), 9, &st);
    check("ISB: nothing known: no options", block_ok(blk, n, 5) && n == 24);
}

/* ---- the writer's file, read back -------------------------------------------------------------- */

static void w_put(int n)
{
    if (n > 0) {
        b_raw(&F, blk, (size_t)n);
    }
}

static void test_round_trip(void)
{
    static const char *const lines[] = { "PacketShark: FULL: every byte captured of each frame, payload included" };
    struct ppc_pcapng_section s = { "Doors 0.6.0", "PacketShark 0.6.0 (protocol 13)", lines, 1 };
    struct ppc_pcapng_iface ifc = { 1, 65535, "eth0", "FULL", NULL };
    struct ppc_pcapng_stats st;
    const char *cm[1] = { "PacketShark: 3 packets before this one are not in this file: they left the buffer" };
    uint8_t a[60];
    uint8_t b[1514];
    struct got g;

    memset(a, 0x11, sizeof(a));
    memset(b, 0x22, sizeof(b));
    F.n = 0;
    w_put(ppc_pcapng_section(blk, sizeof(blk), &s));
    w_put(ppc_pcapng_iface(blk, sizeof(blk), &ifc));
    w_put(ppc_pcapng_packet(blk, sizeof(blk), 1735776000123456789ull, a, sizeof(a), sizeof(a),
                            ppc_pcapng_dir_of(PPC_F_DIRKNOWN | PPC_F_OUT), cm, 1));
    w_put(ppc_pcapng_packet(blk, sizeof(blk), 1735776001000000001ull, b, 54, sizeof(b),
                            ppc_pcapng_dir_of(PPC_F_DIRKNOWN), NULL, 0));
    w_put(ppc_pcapng_packet(blk, sizeof(blk), 1735776002000000000ull, b, 1514, 1514, ppc_pcapng_dir_of(0), NULL, 0));
    w_put(ppc_pcapng_packet(blk, sizeof(blk), 1735776002000000005ull, NULL, 0, 0, PPC_PCAPNG_DIR_UNKNOWN, NULL, 0));
    memset(&st, 0, sizeof(st));
    st.ifrecv = 4;
    st.have_ifrecv = 1;
    w_put(ppc_pcapng_stats(blk, sizeof(blk), 1735776003000000000ull, &st));
    read_file(&F, F.n, &g);
    check("round trip: it opens: Ethernet, snaplen, ns", g.open == 0 && rd.linktype == 1 && rd.snaplen == 65535 &&
                                                             rd.tsresol == 9 && rd.ts_div == 1000000000ull);
    check("round trip: four packets, then the statistics skipped and a clean end", g.n == 4 && g.end == 0);
    check("round trip: stamps to the nanosecond", g.ts[0] == 1735776000123456789ull &&
                                                      g.ts[1] == 1735776001000000001ull && g.ts[3] == 1735776002000000005ull);
    check("round trip: lengths (captured below original kept) and bytes",
          g.cap[0] == 60 && g.wire[0] == 60 && g.first[0] == 0x11 && g.cap[1] == 54 && g.wire[1] == 1514 &&
              g.first[1] == 0x22 && g.cap[2] == 1514 && g.cap[3] == 0);
    check("round trip: a record's direction to epb_flags and back: outbound, inbound, unknown",
          g.dir[0] == PPC_PKT_OUTGOING && g.dir[1] == PPC_PKT_HOST && g.dir[2] == PPC_PKT_UNKNOWN &&
              g.dir[3] == PPC_PKT_UNKNOWN);
    /* AIR */
    F.n = 0;
    ifc.linktype = 127;
    w_put(ppc_pcapng_section(blk, sizeof(blk), &s));
    w_put(ppc_pcapng_iface(blk, sizeof(blk), &ifc));
    w_put(ppc_pcapng_packet(blk, sizeof(blk), 7, a, 40, 40, PPC_PCAPNG_DIR_UNKNOWN, NULL, 0));
    read_file(&F, F.n, &g);
    check("round trip: a radiotap interface (AIR) reads as link type 127", g.open == 0 && rd.linktype == 127 && g.n == 1);
}

/* ---- a packet's number (RECORDER) --------------------------------------------------------------- */

static void test_packet_id(void)
{
    static uint8_t plain[256];
    struct ppc_pcapng_section s = { "Doors 0.6.0", NULL, NULL, 0 };
    struct ppc_pcapng_iface ifc = { 1, 65535, NULL, "HEADERS", NULL };
    const char *cm[1] = { "PacketShark: a comment" };
    struct ppc_frame f;
    struct opt_find o;
    uint64_t ids[4] = { 0, 0, 0, 0 };
    uint8_t data[61];
    unsigned i;
    int n;
    int p;

    memset(data, 0x33, sizeof(data));
    p = ppc_pcapng_packet(plain, sizeof(plain), 77, data, sizeof(data), 70, PPC_PCAPNG_DIR_OUT, cm, 1);
    n = ppc_pcapng_packet_id(blk, sizeof(blk), 77, data, sizeof(data), 70, PPC_PCAPNG_DIR_OUT, 0, cm, 1);
    check("epb_packetid: none asked for, the block is the one before it to the byte (SAVE's, EXPORT's)",
          n == p && n > 0 && memcmp(blk, plain, (size_t)n) == 0);
    n = ppc_pcapng_packet_id(blk, sizeof(blk), 77, data, sizeof(data), 70, PPC_PCAPNG_DIR_OUT, 0x1122334455667788ull, cm,
                             1);
    o = opt_in(blk, 28 + 64, 5, 0);
    check("epb_packetid: option 5, 8 bytes little-endian, 12 bytes more and nothing else moved",
          block_ok(blk, n, 6) && n == p + 12 && o.ok && o.count == 1 && o.len == 8 && le32(o.v) == 0x55667788u &&
              le32(o.v + 4) == 0x11223344u && opt_in(blk, 28 + 64, 2, 0).count == 1 &&
              text_is(opt_in(blk, 28 + 64, 1, 0), cm[0]));
    F.n = 0;
    w_put(ppc_pcapng_section(blk, sizeof(blk), &s));
    w_put(ppc_pcapng_iface(blk, sizeof(blk), &ifc));
    w_put(ppc_pcapng_packet_id(blk, sizeof(blk), 1, data, 60, 60, PPC_PCAPNG_DIR_UNKNOWN, 41, NULL, 0));
    w_put(ppc_pcapng_packet(blk, sizeof(blk), 2, data, 60, 60, PPC_PCAPNG_DIR_UNKNOWN, NULL, 0));
    w_put(ppc_pcapng_packet_id(blk, sizeof(blk), 3, data, 60, 60, PPC_PCAPNG_DIR_IN, 0xffffffffffull, cm, 1));
    store(&F, F.n);
    n = open(path, O_RDONLY);
    i = 0;
    if (ppc_pcapng_open(&rd, n) == 0) {
        while (i < 4 && ppc_pcapng_next(&rd, &f) == 1) {
            ids[i++] = rd.packet_id;
        }
    }
    close(n);
    check("epb_packetid: read back beside each packet, 0 for one without",
          i == 3 && ids[0] == 41 && ids[1] == 0 && ids[2] == 0xffffffffffull);
    /* another length is not a number */
    n = ppc_pcapng_packet_id(blk, sizeof(blk), 3, data, 60, 60, PPC_PCAPNG_DIR_UNKNOWN, 9, NULL, 0);
    blk[28 + 60 + 2] = 4; /* the option says 4 bytes; what follows reads as another option */
    F.n = 0;
    b_raw(&F, blk, (size_t)n);
    n = ppc_pcapng_section(blk, sizeof(blk), &s);
    {
        static struct bb G;

        G.n = 0;
        b_raw(&G, blk, (size_t)n);
        n = ppc_pcapng_iface(blk, sizeof(blk), &ifc);
        b_raw(&G, blk, (size_t)n);
        b_raw(&G, F.b, F.n);
        store(&G, G.n);
    }
    n = open(path, O_RDONLY);
    check("epb_packetid: one of another length is not taken",
          ppc_pcapng_open(&rd, n) == 0 && ppc_pcapng_next(&rd, &f) == 1 && rd.packet_id == 0);
    close(n);
}

/* ---- by hand, as other tools write ---------------------------------------------------------- */

static uint8_t frame[1600];

static void test_resolutions(void)
{
    static const struct {
        int res;
        uint64_t ts;
        uint64_t want;
        const char *what;
    } t[] = {
        { -1, 1735776000123456ull, 1735776000123456000ull, "no if_tsresol: microseconds" },
        { 6, 1735776000123456ull, 1735776000123456000ull, "10^-6" },
        { 3, 1735776000123ull, 1735776000123000000ull, "10^-3" },
        { 0, 1735776000ull, 1735776000000000000ull, "10^0 (seconds)" },
        { 9, 1735776000123456789ull, 1735776000123456789ull, "10^-9" },
        { 12, 1735776000123456789ull, 1735776000123456ull, "10^-12 (ns kept, ps cut)" },
        { 19, 17357760001234567891ull, 1735776000ull, "10^-19" },
        { 0x80 | 10, (1735776000ull << 10) | 512u, 1735776000500000000ull, "2^-10" },
        { 0x80 | 30, (1735776000ull << 30) | (1u << 28), 1735776000250000000ull, "2^-30" },
        { 0x80, 1735776000ull, 1735776000000000000ull, "2^0" },
        { 0x80 | 40, (1735776ull << 40) | (1ull << 39), 1735776500000000ull, "2^-40" },
        { 0x80 | 63, (1ull << 62), 500000000ull, "2^-63" },
    };
    struct got g;
    unsigned i;
    char name[128];

    for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        F.n = 0;
        h_shb(&F);
        h_idb(&F, 1, 0, t[i].res, 0, 0);
        h_epb(&F, 0, t[i].ts, frame, 60, 60, -1);
        read_file(&F, F.n, &g);
        snprintf(name, sizeof(name), "if_tsresol %s: %llu ns (read %llu)", t[i].what, (unsigned long long)t[i].want,
                 (unsigned long long)g.ts[0]);
        check(name, g.open == 0 && g.n == 1 && g.end == 0 && g.ts[0] == t[i].want);
    }
    F.n = 0;
    h_shb(&F);
    h_idb(&F, 1, 0, 6, 1, 3600);
    h_epb(&F, 0, 1000000ull, frame, 60, 60, -1);
    read_file(&F, F.n, &g);
    check("if_tsoffset: seconds added", g.open == 0 && g.n == 1 && g.ts[0] == 3601000000000ull);
    F.n = 0;
    h_shb(&F);
    h_idb(&F, 1, 0, 6, 1, -3600);
    h_epb(&F, 0, 1000000ull, frame, 60, 60, -1);
    read_file(&F, F.n, &g);
    check("if_tsoffset: a time before 1970 is refused", g.open == 0 && g.n == 0 && g.end == -1 && g.why[0]);
    F.n = 0;
    h_shb(&F);
    h_idb(&F, 1, 0, 9, 1, INT64_MIN);
    h_epb(&F, 0, 1, frame, 60, 60, -1);
    read_file(&F, F.n, &g);
    check("if_tsoffset: the most negative offset is refused, not overflowed", g.n == 0 && g.end == -1);
    F.n = 0;
    h_shb(&F);
    h_idb(&F, 1, 0, 0, 0, 0);
    h_epb(&F, 0, UINT64_MAX, frame, 60, 60, -1);
    read_file(&F, F.n, &g);
    check("a time past 2554 in ns is refused, not overflowed", g.open == 0 && g.n == 0 && g.end == -1 && g.why[0]);
    F.n = 0;
    h_shb(&F);
    h_idb(&F, 1, 0, 20, 0, 0);
    read_file(&F, F.n, &g);
    check("if_tsresol 10^-20 is refused", g.open == -1 && g.why[0]);
    F.n = 0;
    h_shb(&F);
    h_idb(&F, 1, 0, 0x80 | 64, 0, 0);
    read_file(&F, F.n, &g);
    check("if_tsresol 2^-64 is refused", g.open == -1 && g.why[0]);
}

static void test_other_blocks(void)
{
    struct got g;
    size_t i;

    for (i = 0; i < sizeof(frame); i++) {
        frame[i] = (uint8_t)i;
    }
    /* What another tool may write: a name resolution block, a custom block,
     * statistics and a decryption secrets block between packets; epb_flags
     * and comments; a Simple Packet Block, snapped; the obsolete Packet Block. */
    F.n = 0;
    h_shb(&F);
    h_other(&F, 4, 12);          /* NRB before the interface: skipped */
    h_idb(&F, 1, 128, -1, 0, 0); /* snaplen 128, microseconds */
    h_epb(&F, 0, 1000001ull, frame, 60, 60, 1);
    h_other(&F, 0x00000BADu, 20);
    h_other(&F, 0x0000000Au, 8);
    h_epb(&F, 0, 2000002ull, frame + 1, 60, 70, 2);
    h_spb(&F, frame + 2, 200, 128); /* captured min(200, snaplen 128) */
    h_other(&F, 5, 4);
    {
        size_t at = blk_begin(&F, 2); /* the obsolete Packet Block */

        b16(&F, 0);
        b16(&F, 0);
        b32(&F, 0);
        b32(&F, 3000003u);
        b32(&F, 61);
        b32(&F, 61);
        b_raw(&F, frame + 3, 61);
        bpad(&F);
        blk_end(&F, at);
    }
    h_epb(&F, 0, 4000004ull, frame + 4, 60, 60, 3); /* direction bits 3: not a direction */
    read_file(&F, F.n, &g);
    check("other tools: five packets, every other block skipped, a clean end", g.open == 0 && g.n == 5 && g.end == 0);
    check("other tools: epb_flags inbound and outbound to pkttype", g.dir[0] == PPC_PKT_HOST && g.dir[1] == PPC_PKT_OUTGOING &&
                                                                     g.dir[4] == PPC_PKT_UNKNOWN);
    check("other tools: microseconds by default", g.ts[0] == 1000001000ull && g.ts[1] == 2000002000ull);
    check("other tools: a Simple Packet Block: snapped to snaplen, the original kept, the time of the packet before it",
          g.cap[2] == 128 && g.wire[2] == 200 && g.first[2] == 2 && g.ts[2] == g.ts[1] && g.dir[2] == PPC_PKT_UNKNOWN);
    check("other tools: the obsolete Packet Block is read", g.cap[3] == 61 && g.first[3] == 3 && g.ts[3] == 3000003000ull);
    check("other tools: lengths and bytes of the rest", g.cap[1] == 60 && g.wire[1] == 70 && g.first[1] == 1 &&
                                                          g.first[4] == 4);
    check("sniff: a Section Header's first four bytes, and nothing else",
          ppc_pcapng_sniff(F.b, 4) && !ppc_pcapng_sniff(F.b, 3) && !ppc_pcapng_sniff((const uint8_t *)"\xd4\xc3\xb2\xa1", 4) &&
              !ppc_pcapng_sniff(NULL, 4));
}

/* ---- damaged ------------------------------------------------------------------------------------ */

static void refused(const char *what, const struct bb *x, int at_open)
{
    struct got g;
    char name[200];

    read_file(x, x->n, &g);
    snprintf(name, sizeof(name), "refused: %s (%s)", what, g.why);
    if (at_open) {
        check(name, g.open == -1 && g.why[0]);
    } else {
        check(name, g.open == 0 && g.end == -1 && g.why[0]);
    }
}

static void base(void)
{
    F.n = 0;
    h_shb(&F);
    h_idb(&F, 1, 65535, 9, 0, 0);
}

static void test_damaged(void)
{
    struct got g;
    size_t whole;
    size_t cut;
    size_t bounds[16];
    unsigned nb = 0;
    unsigned bad = 0;
    size_t at;

    /* every cut of a whole file: refused at the cut, or a clean end exactly
     * at a block's end, never more packets than were whole */
    base();
    bounds[nb++] = F.n;
    h_epb(&F, 0, 1, frame, 60, 60, 1);
    bounds[nb++] = F.n;
    h_other(&F, 4, 8);
    bounds[nb++] = F.n;
    h_epb(&F, 0, 2, frame, 33, 40, -1);
    bounds[nb++] = F.n;
    whole = F.n;
    for (cut = 0; cut < whole; cut++) {
        unsigned k;
        int boundary = 0;
        unsigned want = 0;

        for (k = 0; k < nb; k++) {
            if (bounds[k] == cut) {
                boundary = 1;
            }
        }
        want = cut >= bounds[3] ? 2u : cut >= bounds[1] ? 1u : 0u;
        read_file(&F, cut, &g);
        if (cut < bounds[0]) {
            bad += g.open != -1;
        } else if (boundary) {
            bad += !(g.open == 0 && g.end == 0 && g.n == want);
        } else {
            bad += !(g.open == 0 && g.end == -1 && g.n == want && g.why[0]);
        }
    }
    {
        char name[96];

        snprintf(name, sizeof(name), "every one of %zu cuts: refused at the cut, or a clean end at a block's end", whole);
        check(name, bad == 0);
    }

    base();
    F.n -= 4; /* the IDB's trailing length */
    b32(&F, 99);
    refused("trailing length differs", &F, 1);
    base();
    at = F.n;
    h_epb(&F, 0, 1, frame, 60, 60, -1);
    put_le32(F.b + at + 4, le32(F.b + at + 4) + 4u);
    refused("a block's length lies (past the next)", &F, 0);
    base();
    at = F.n;
    h_epb(&F, 0, 1, frame, 60, 60, -1);
    put_le32(F.b + at + 20, 61); /* caplen past the block */
    refused("captured length past its block", &F, 0);
    base();
    at = F.n;
    h_epb(&F, 0, 1, frame, 60, 60, -1);
    put_le32(F.b + at + 20, 0xfffffffcu);
    refused("captured length huge", &F, 0);
    base();
    at = blk_begin(&F, 6);
    b32(&F, 0);
    b32(&F, 0);
    b32(&F, 1);
    b32(&F, 4);
    b32(&F, 4);
    b32(&F, 0x01020304u);
    b16(&F, 1); /* a comment of 200 bytes in a block that has 4 */
    b16(&F, 200);
    b32(&F, 0);
    blk_end(&F, at);
    refused("an option past its block", &F, 0);
    base();
    b32(&F, 6);
    b32(&F, 0xfffffff0u);
    refused("a huge block length", &F, 0);
    base();
    b32(&F, 6);
    b32(&F, PPC_PCAPNG_BLOCK_MAX + 4u);
    refused("a block longer than PPC_PCAPNG_BLOCK_MAX", &F, 0);
    base();
    b32(&F, 6);
    b32(&F, 0);
    refused("a zero-length block", &F, 0);
    base();
    b32(&F, 6);
    b32(&F, 30);
    refused("a length not a multiple of 4", &F, 0);
    base();
    b32(&F, 6);
    b32(&F, 8);
    refused("a block shorter than its header and trailer", &F, 0);
    base();
    at = blk_begin(&F, 6);
    b32(&F, 0);
    blk_end(&F, at);
    refused("an Enhanced Packet Block shorter than its fields", &F, 0);
    base();
    h_idb(&F, 1, 65535, 9, 0, 0);
    refused("two interfaces", &F, 0);
    base();
    h_shb(&F);
    h_idb(&F, 1, 65535, 9, 0, 0);
    refused("a second section", &F, 0);
    base();
    h_epb(&F, 1, 1, frame, 60, 60, -1);
    refused("a packet of an interface the file does not describe", &F, 0);

    F.n = 0;
    h_shb(&F);
    h_epb(&F, 0, 1, frame, 60, 60, -1);
    h_idb(&F, 1, 65535, 9, 0, 0);
    refused("a packet before its interface description", &F, 1);
    F.n = 0;
    h_shb(&F);
    refused("no interface description", &F, 1);
    F.n = 0;
    h_shb(&F);
    h_shb(&F);
    h_idb(&F, 1, 65535, 9, 0, 0);
    refused("a second section before any interface", &F, 1);
    F.n = 0;
    h_shb(&F);
    h_idb(&F, 105, 65535, 9, 0, 0);
    refused("a link type that is neither Ethernet nor radiotap", &F, 1);
    F.n = 0;
    h_shb(&F);
    h_idb(&F, 1, 65535, 9, 0, 0);
    F.b[F.n - 14] = 7; /* if_tsresol with a length of 7 */
    refused("a malformed if_tsresol", &F, 1);
    F.n = 0;
    h_shb(&F);
    F.b[12] = 2; /* version 2.0 */
    h_idb(&F, 1, 65535, 9, 0, 0);
    refused("pcapng version 2", &F, 1);
    F.n = 0;
    h_shb(&F);
    F.b[8] = 0x1a; /* the byte-order magic as a big-endian file writes it */
    F.b[9] = 0x2b;
    F.b[10] = 0x3c;
    F.b[11] = 0x4d;
    F.b[4] = 0;
    F.b[5] = 0;
    F.b[6] = 0;
    F.b[7] = 28;
    h_idb(&F, 1, 65535, 9, 0, 0);
    refused("a big-endian section", &F, 1);
    F.n = 0;
    h_shb(&F);
    F.b[8] = 0x55;
    refused("a byte-order magic that is neither", &F, 1);
    F.n = 0;
    h_shb(&F);
    put_le32(F.b + 4, 20);
    refused("a section header shorter than its fields", &F, 1);
    F.n = 0;
    b32(&F, 0xa1b23c4du);
    b16(&F, 2);
    b16(&F, 4);
    b32(&F, 0);
    b32(&F, 0);
    b32(&F, 65535);
    b32(&F, 1);
    refused("a classic pcap file is not pcapng", &F, 1);
    F.n = 0;
    refused("an empty file", &F, 1);
    {
        struct ppc_pcapng_reader r2;

        check("a descriptor that is not one is refused", ppc_pcapng_open(&r2, -1) == -1 && r2.why[0]);
    }
}

/* ---- either format ------------------------------------------------------------------------------- */

static void test_capfile(void)
{
    struct ppc_capfile c;
    struct ppc_frame f;
    int fd;
    int n = 0;

    base();
    h_epb(&F, 0, 1000000000ull, frame, 60, 60, 2);
    h_epb(&F, 0, 2000000000ull, frame, 50, 60, -1);
    store(&F, F.n);
    if (ppc_capfile_open(&c, path) == 0) {
        while (ppc_capfile_next(&c, &f) == 1) {
            n++;
        }
        check("capfile: a pcapng file is read as pcapng, both packets", c.ng && c.linktype == 1 && n == 2);
        ppc_capfile_close(&c);
    } else {
        check("capfile: a pcapng file opens", 0);
    }
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    n = 0;
    if (fd >= 0 && ppc_pcap_write_header_linktype(fd, 65535, PPC_PCAP_LINKTYPE_RADIOTAP) == 0 &&
        ppc_pcap_write_record(fd, 5, frame, 40, 40) == 0) {
        close(fd);
        fd = open(path, O_RDONLY);
        if (ppc_capfile_open_fd(&c, fd) == 0) {
            int r1 = ppc_capfile_next(&c, &f);

            check("capfile: a classic file is read as classic (from a descriptor)",
                  !c.ng && c.linktype == 127 && r1 == 1 && f.cap_len == 40 && f.ts_ns == 5 &&
                      f.pkttype == PPC_PKT_UNKNOWN && ppc_capfile_next(&c, &f) == 0);
            ppc_capfile_close(&c);
        } else {
            check("capfile: a classic file opens", 0);
        }
    } else {
        if (fd >= 0) {
            close(fd);
        }
        check("capfile: a classic file is written", 0);
    }
    base();
    h_idb(&F, 1, 65535, 9, 0, 0);
    store(&F, F.n);
    check("capfile: a damaged pcapng says why",
          ppc_capfile_open(&c, path) == 0 && ppc_capfile_next(&c, &f) == -1 && c.err[0]);
    ppc_capfile_close(&c);
    F.n = 0;
    b_raw(&F, "nothing", 7);
    store(&F, F.n);
    check("capfile: neither format is refused at open", ppc_capfile_open(&c, path) == -1 && c.err[0]);
    check("capfile: a missing file is refused", ppc_capfile_open(&c, "/nonexistent/x.pcapng") == -1 && c.err[0]);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    snprintf(path, sizeof(path), "/tmp/ppc_pcapng_test-%ld.pcapng", (long)getpid());
    test_writer();
    test_round_trip();
    test_packet_id();
    test_resolutions();
    test_other_blocks();
    test_damaged();
    test_capfile();
    unlink(path);
    printf("ppc_pcapng_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
