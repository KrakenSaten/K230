/*
 * pocketpcap: pcapng, written and read. See ppc_pcapng.h.
 *
 * Every block is formatted little-endian byte by byte (never by casting a
 * struct), so the bytes are the same on every host. A block is
 *   type (4) | total length (4) | body, padded to 32 bits | total length (4)
 * and an option is
 *   code (2) | length (2) | value, padded to 32 bits
 * with an option list ending in opt_endofopt when it holds an option. A
 * string option (a comment, a name) is UTF-8 without a terminating NUL, cut
 * to PPC_PCAPNG_COMMENT_MAX bytes at a character's start.
 *
 * The reader trusts nothing: every length is checked against the block it
 * is in, the trailing length must repeat the leading one, a block is at
 * most PPC_PCAPNG_BLOCK_MAX bytes, and it reads through read() alone.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_pcapng.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define BT_SHB 0x0A0D0D0Au
#define BT_IDB 0x00000001u
#define BT_PB 0x00000002u  /* the obsolete Packet Block */
#define BT_SPB 0x00000003u
#define BT_ISB 0x00000005u
#define BT_EPB 0x00000006u
#define BOM 0x1A2B3C4Du
#define BOM_SWAPPED 0x4D3C2B1Au

#define OPT_END 0u
#define OPT_COMMENT 1u
#define SHB_OS 3u
#define SHB_USERAPPL 4u
#define IF_NAME 2u
#define IF_DESCRIPTION 3u
#define IF_TSRESOL 9u
#define IF_FILTER 11u
#define IF_TSOFFSET 14u
#define EPB_FLAGS 2u
#define EPB_PACKETID 5u
#define ISB_STARTTIME 2u
#define ISB_ENDTIME 3u
#define ISB_IFRECV 4u
#define ISB_IFDROP 5u
#define ISB_OSDROP 7u
#define ISB_USRDELIV 8u

#define NS_PER_S 1000000000ull

static uint32_t pad4(uint32_t n)
{
    return (n + 3u) & ~3u;
}

/* ---- writing -------------------------------------------------------------------------------- */

struct wr {
    uint8_t *b;
    size_t cap;
    size_t n;    /* bytes of the block so far; the block starts at b[0] */
    int opts;    /* options written: the list ends with opt_endofopt */
    int bad;     /* out of room */
};

static void put(struct wr *w, const void *p, size_t n)
{
    if (w->bad || !w->b || n > w->cap - w->n) {
        w->bad = 1;
        return;
    }
    if (n) {
        memcpy(w->b + w->n, p, n);
    }
    w->n += n;
}

static void put16(struct wr *w, uint16_t v)
{
    uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };

    put(w, b, 2);
}

static void put32(struct wr *w, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };

    put(w, b, 4);
}

static void put64(struct wr *w, uint64_t v)
{
    put32(w, (uint32_t)v);
    put32(w, (uint32_t)(v >> 32));
}

static void pad(struct wr *w)
{
    static const uint8_t zero[3];

    put(w, zero, (4u - (w->n & 3u)) & 3u);
}

static void opt(struct wr *w, uint16_t code, const void *v, uint16_t len)
{
    put16(w, code);
    put16(w, len);
    put(w, v, len);
    pad(w);
    w->opts++;
}

/* A string's length cut to PPC_PCAPNG_COMMENT_MAX, never inside a UTF-8
 * character. */
static uint16_t text_len(const char *s)
{
    size_t n = strlen(s);

    if (n > PPC_PCAPNG_COMMENT_MAX) {
        n = PPC_PCAPNG_COMMENT_MAX;
        while (n > 0 && ((unsigned char)s[n] & 0xc0u) == 0x80u) {
            n--;
        }
    }
    return (uint16_t)n;
}

static void opt_text(struct wr *w, uint16_t code, const char *s)
{
    if (s && *s) {
        opt(w, code, s, text_len(s));
    }
}

/* A timestamp option: the 64-bit count of units, upper word first, as the
 * packet blocks carry it. */
static void opt_ts(struct wr *w, uint16_t code, uint64_t ts)
{
    put16(w, code);
    put16(w, 8);
    put32(w, (uint32_t)(ts >> 32));
    put32(w, (uint32_t)ts);
    w->opts++;
}

static void opt_u64(struct wr *w, uint16_t code, uint64_t v)
{
    put16(w, code);
    put16(w, 8);
    put64(w, v);
    w->opts++;
}

static void begin(struct wr *w, uint8_t *buf, size_t cap, uint32_t type)
{
    w->b = buf;
    w->cap = buf ? cap : 0;
    w->n = 0;
    w->opts = 0;
    w->bad = 0;
    put32(w, type);
    put32(w, 0); /* the total length, once known */
}

/* The options' end, the trailing length, and the leading one filled in.
 * The block's length, or -1. */
static int finish(struct wr *w)
{
    uint32_t total;

    if (w->opts) {
        put16(w, OPT_END);
        put16(w, 0);
    }
    put32(w, 0);
    if (w->bad || w->n > PPC_PCAPNG_BLOCK_MAX || (w->n & 3u)) {
        return -1;
    }
    total = (uint32_t)w->n;
    w->n = 4;
    put32(w, total);
    w->n = total - 4u;
    put32(w, total);
    return (int)total;
}

int ppc_pcapng_section(uint8_t *buf, size_t cap, const struct ppc_pcapng_section *s)
{
    struct wr w;
    uint32_t i;

    begin(&w, buf, cap, BT_SHB);
    put32(&w, BOM);
    put16(&w, 1); /* version 1.0 */
    put16(&w, 0);
    put64(&w, UINT64_MAX); /* section length: not given */
    if (s) {
        opt_text(&w, SHB_OS, s->os);
        opt_text(&w, SHB_USERAPPL, s->appl);
        for (i = 0; s->comments && i < s->ncomments; i++) {
            opt_text(&w, OPT_COMMENT, s->comments[i]);
        }
    }
    return finish(&w);
}

int ppc_pcapng_iface(uint8_t *buf, size_t cap, const struct ppc_pcapng_iface *i)
{
    struct wr w;
    static const uint8_t ns = 9; /* if_tsresol: 10^-9 s */

    if (!i || (i->linktype != 1u && i->linktype != 127u)) {
        return -1;
    }
    begin(&w, buf, cap, BT_IDB);
    put16(&w, i->linktype);
    put16(&w, 0);
    put32(&w, i->snaplen);
    opt_text(&w, IF_NAME, i->name);
    opt_text(&w, IF_DESCRIPTION, i->description);
    opt(&w, IF_TSRESOL, &ns, 1);
    if (i->filter && *i->filter) {
        /* if_filter: a type byte (0, a libpcap filter string), then the
         * expression */
        static const uint8_t libpcap = 0;
        uint16_t n = text_len(i->filter);

        put16(&w, IF_FILTER);
        put16(&w, (uint16_t)(n + 1u));
        put(&w, &libpcap, 1);
        put(&w, i->filter, n);
        pad(&w);
        w.opts++;
    }
    return finish(&w);
}

int ppc_pcapng_packet(uint8_t *buf, size_t cap, uint64_t ts_ns, const uint8_t *data, uint32_t caplen,
                      uint32_t origlen, unsigned dir, const char *const *comments, uint32_t ncomments)
{
    return ppc_pcapng_packet_id(buf, cap, ts_ns, data, caplen, origlen, dir, 0, comments, ncomments);
}

int ppc_pcapng_packet_id(uint8_t *buf, size_t cap, uint64_t ts_ns, const uint8_t *data, uint32_t caplen,
                         uint32_t origlen, unsigned dir, uint64_t id, const char *const *comments, uint32_t ncomments)
{
    struct wr w;
    uint32_t i;

    if ((caplen && !data) || caplen > PPC_PCAPNG_BLOCK_MAX) {
        return -1;
    }
    if (origlen < caplen) {
        origlen = caplen;
    }
    begin(&w, buf, cap, BT_EPB);
    put32(&w, 0); /* interface 0 */
    put32(&w, (uint32_t)(ts_ns >> 32));
    put32(&w, (uint32_t)ts_ns);
    put32(&w, caplen);
    put32(&w, origlen);
    put(&w, data, caplen);
    pad(&w);
    if (dir == PPC_PCAPNG_DIR_IN || dir == PPC_PCAPNG_DIR_OUT) {
        uint8_t f[4] = { (uint8_t)dir, 0, 0, 0 };

        opt(&w, EPB_FLAGS, f, 4);
    }
    if (id) {
        opt_u64(&w, EPB_PACKETID, id);
    }
    for (i = 0; comments && i < ncomments; i++) {
        opt_text(&w, OPT_COMMENT, comments[i]);
    }
    return finish(&w);
}

unsigned ppc_pcapng_dir_of(uint16_t record_flags)
{
    if (!(record_flags & PPC_F_DIRKNOWN)) {
        return PPC_PCAPNG_DIR_UNKNOWN;
    }
    return (record_flags & PPC_F_OUT) ? PPC_PCAPNG_DIR_OUT : PPC_PCAPNG_DIR_IN;
}

int ppc_pcapng_stats(uint8_t *buf, size_t cap, uint64_t ts_ns, const struct ppc_pcapng_stats *st)
{
    struct wr w;

    if (!st) {
        return -1;
    }
    begin(&w, buf, cap, BT_ISB);
    put32(&w, 0);
    put32(&w, (uint32_t)(ts_ns >> 32));
    put32(&w, (uint32_t)ts_ns);
    if (st->start_ns) {
        opt_ts(&w, ISB_STARTTIME, st->start_ns);
    }
    if (st->end_ns) {
        opt_ts(&w, ISB_ENDTIME, st->end_ns);
    }
    if (st->have_ifrecv) {
        opt_u64(&w, ISB_IFRECV, st->ifrecv);
    }
    if (st->have_ifdrop) {
        opt_u64(&w, ISB_IFDROP, st->ifdrop);
    }
    if (st->have_osdrop) {
        opt_u64(&w, ISB_OSDROP, st->osdrop);
    }
    if (st->have_usrdeliv) {
        opt_u64(&w, ISB_USRDELIV, st->usrdeliv);
    }
    return finish(&w);
}

/* ---- reading -------------------------------------------------------------------------------- */

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t le64(const uint8_t *p)
{
    return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32);
}

int ppc_pcapng_sniff(const uint8_t *head, size_t n)
{
    return head && n >= 4 && le32(head) == BT_SHB;
}

static int fail(struct ppc_pcapng_reader *r, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(r->why, sizeof(r->why), fmt, ap);
    va_end(ap);
    r->state = -1;
    return -1;
}

/* Up to n bytes: how many were read before the end, or -1. */
static ssize_t read_full(int fd, uint8_t *p, size_t n)
{
    size_t got = 0;

    while (got < n) {
        ssize_t k = read(fd, p + got, n - got);

        if (k < 0 && errno == EINTR) {
            continue;
        }
        if (k < 0) {
            return -1;
        }
        if (k == 0) {
            break;
        }
        got += (size_t)k;
    }
    return (ssize_t)got;
}

/* The rest of a block whose first `have` bytes are in r->buf and whose
 * total length is len: read, and its trailing length checked. 0 or -1. */
static int block_rest(struct ppc_pcapng_reader *r, uint32_t len, uint32_t have)
{
    ssize_t got;

    if (len < 12u || (len & 3u) || len > PPC_PCAPNG_BLOCK_MAX) {
        return fail(r, "block %llu: a length of %u bytes", (unsigned long long)r->blocks + 1, (unsigned)len);
    }
    if (len < have) {
        return fail(r, "block %llu: shorter than its own fields", (unsigned long long)r->blocks + 1);
    }
    got = read_full(r->fd, r->buf + have, len - have);
    if (got < 0) {
        return fail(r, "cannot read: %s", strerror(errno));
    }
    if ((uint32_t)got != len - have) {
        return fail(r, "block %llu: cut short", (unsigned long long)r->blocks + 1);
    }
    if (le32(r->buf + len - 4u) != len) {
        return fail(r, "block %llu: its two lengths differ", (unsigned long long)r->blocks + 1);
    }
    r->blocks++;
    return 0;
}

/* The next block into r->buf: 1 with its type and length, 0 at a clean
 * end of the file, -1. */
static int read_block(struct ppc_pcapng_reader *r, uint32_t *type, uint32_t *len)
{
    ssize_t got = read_full(r->fd, r->buf, 8);

    if (got == 0) {
        return 0;
    }
    if (got < 0) {
        return fail(r, "cannot read: %s", strerror(errno));
    }
    if (got != 8) {
        return fail(r, "block %llu: its header cut short", (unsigned long long)r->blocks + 1);
    }
    *type = le32(r->buf);
    *len = le32(r->buf + 4);
    if (*type == BT_SHB) {
        return fail(r, "a second section: only one is read");
    }
    return block_rest(r, *len, 8) == 0 ? 1 : -1;
}

/* Walk an option list from off to end (the trailing length): each
 * option's code, its value and its length to fn. 0, or -1 when an option
 * runs past the block. */
typedef void (*opt_fn)(struct ppc_pcapng_reader *r, uint16_t code, const uint8_t *v, uint16_t len, void *ctx);

static int walk_options(struct ppc_pcapng_reader *r, uint32_t off, uint32_t end, opt_fn fn, void *ctx)
{
    while (off < end) {
        uint16_t code;
        uint16_t len;

        if (end - off < 4u) {
            return fail(r, "block %llu: an option cut short", (unsigned long long)r->blocks);
        }
        code = le16(r->buf + off);
        len = le16(r->buf + off + 2);
        if (code == OPT_END) {
            return 0;
        }
        if (pad4(len) > end - off - 4u) {
            return fail(r, "block %llu: an option runs past its block", (unsigned long long)r->blocks);
        }
        if (fn) {
            fn(r, code, r->buf + off + 4, len, ctx);
        }
        off += 4u + pad4(len);
    }
    return 0;
}

struct idb_opts {
    int have_res;
    uint8_t res;
    int have_off;
    int64_t off;
    int bad;
};

static void idb_opt(struct ppc_pcapng_reader *r, uint16_t code, const uint8_t *v, uint16_t len, void *ctx)
{
    struct idb_opts *o = ctx;

    (void)r;
    if (code == IF_TSRESOL) {
        if (len != 1u) {
            o->bad = 1;
        } else {
            o->have_res = 1;
            o->res = v[0];
        }
    } else if (code == IF_TSOFFSET) {
        if (len != 8u) {
            o->bad = 1;
        } else {
            o->have_off = 1;
            o->off = (int64_t)le64(v);
        }
    }
}

/* An Interface Description in r->buf of len bytes. 0 or -1. */
static int read_idb(struct ppc_pcapng_reader *r, uint32_t len)
{
    struct idb_opts o;
    uint64_t units = 1;
    unsigned k;

    if (len < 20u) {
        return fail(r, "the interface description is too short");
    }
    r->linktype = le16(r->buf + 8);
    r->snaplen = le32(r->buf + 12);
    if (r->linktype != 1u && r->linktype != 127u) {
        return fail(r, "link type %u is neither Ethernet nor radiotap 802.11", (unsigned)r->linktype);
    }
    memset(&o, 0, sizeof(o));
    if (walk_options(r, 16, len - 4u, idb_opt, &o) != 0) {
        return -1;
    }
    if (o.bad) {
        return fail(r, "the interface's time resolution or offset is malformed");
    }
    r->tsresol = o.have_res ? o.res : 6u;
    if (r->tsresol & 0x80u) {
        if ((r->tsresol & 0x7fu) > 63u) {
            return fail(r, "a time resolution of 2^-%u s is not read", (unsigned)(r->tsresol & 0x7fu));
        }
        units = 1ull << (r->tsresol & 0x7fu);
    } else {
        if (r->tsresol > 19u) {
            return fail(r, "a time resolution of 10^-%u s is not read", (unsigned)r->tsresol);
        }
        for (k = 0; k < r->tsresol; k++) {
            units *= 10u;
        }
    }
    r->ts_div = units;
    r->ts_off_s = o.have_off ? o.off : 0;
    return 0;
}

/* A time in the interface's units as ns since 1970. 0, or -1 when it does
 * not fit in 64 bits of ns (past 2554) or falls before 1970. */
static int to_ns(const struct ppc_pcapng_reader *r, uint64_t t, uint64_t *ns)
{
    uint64_t u = r->ts_div;
    uint64_t sec = t / u;
    uint64_t frac = t % u;
    uint64_t fns;

    if (r->tsresol & 0x80u) {
        unsigned e = r->tsresol & 0x7fu;

        /* frac < 2^e; frac * 10^9 fits in 64 bits while frac < 2^34 */
        if (e > 34u) {
            frac >>= e - 34u;
            e = 34u;
        }
        fns = (frac * NS_PER_S) >> e;
    } else if (u <= NS_PER_S) {
        fns = frac * (NS_PER_S / u);
    } else {
        fns = frac / (u / NS_PER_S);
    }
    if (r->ts_off_s < 0) {
        uint64_t back = (uint64_t)(-(r->ts_off_s + 1)) + 1u;

        if (back > sec) {
            return -1;
        }
        sec -= back;
    } else {
        if ((uint64_t)r->ts_off_s > UINT64_MAX - sec) {
            return -1;
        }
        sec += (uint64_t)r->ts_off_s;
    }
    if (sec > (UINT64_MAX - fns) / NS_PER_S) {
        return -1;
    }
    *ns = sec * NS_PER_S + fns;
    return 0;
}

int ppc_pcapng_open(struct ppc_pcapng_reader *r, int fd)
{
    ssize_t got;
    uint32_t bom;
    uint32_t len;

    r->fd = fd;
    r->linktype = 0;
    r->snaplen = 0;
    r->tsresol = 6;
    r->ts_div = 1000000u;
    r->ts_off_s = 0;
    r->last_ns = 0;
    r->blocks = 0;
    r->packets = 0;
    r->packet_id = 0;
    r->state = 0;
    r->why[0] = '\0';
    if (fd < 0) {
        return fail(r, "no file");
    }
    got = read_full(fd, r->buf, 12);
    if (got < 0) {
        return fail(r, "cannot read: %s", strerror(errno));
    }
    if (got < 12 || le32(r->buf) != BT_SHB) {
        return fail(r, "not a pcapng file");
    }
    bom = le32(r->buf + 8);
    if (bom == BOM_SWAPPED) {
        return fail(r, "a big-endian pcapng file is not read");
    }
    if (bom != BOM) {
        return fail(r, "not a pcapng file: its byte-order magic is 0x%08x", (unsigned)bom);
    }
    len = le32(r->buf + 4);
    if (len < 28u) {
        return fail(r, "the section header is too short");
    }
    if (block_rest(r, len, 12) != 0) {
        return -1;
    }
    if (le16(r->buf + 12) != 1u) {
        return fail(r, "pcapng version %u.%u is not read", (unsigned)le16(r->buf + 12), (unsigned)le16(r->buf + 14));
    }
    /* Up to the first Interface Description: what comes before it is
     * skipped, but no packet may. */
    for (;;) {
        uint32_t type = 0;
        int rb = read_block(r, &type, &len);

        if (rb < 0) {
            return -1;
        }
        if (rb == 0) {
            return fail(r, "no interface description");
        }
        if (type == BT_IDB) {
            return read_idb(r, len);
        }
        if (type == BT_EPB || type == BT_SPB || type == BT_PB) {
            return fail(r, "a packet before its interface description");
        }
    }
}

static void epb_opt(struct ppc_pcapng_reader *r, uint16_t code, const uint8_t *v, uint16_t len, void *ctx)
{
    if (code == EPB_FLAGS && len == 4u) {
        *(uint32_t *)ctx = le32(v) | 0x80000000u; /* the top bit: given */
    } else if (code == EPB_PACKETID && len == 8u) {
        r->packet_id = le64(v);
    }
}

static uint8_t pkttype_of(uint32_t flags)
{
    if (!(flags & 0x80000000u)) {
        return PPC_PKT_UNKNOWN;
    }
    switch (flags & 3u) {
    case PPC_PCAPNG_DIR_IN:
        return PPC_PKT_HOST;
    case PPC_PCAPNG_DIR_OUT:
        return PPC_PKT_OUTGOING;
    default:
        return PPC_PKT_UNKNOWN;
    }
}

int ppc_pcapng_next(struct ppc_pcapng_reader *r, struct ppc_frame *f)
{
    for (;;) {
        uint32_t type = 0;
        uint32_t len = 0;
        int rb;

        if (r->state) {
            return r->state > 0 ? 0 : -1;
        }
        rb = read_block(r, &type, &len);
        if (rb < 0) {
            return -1;
        }
        if (rb == 0) {
            r->state = 1;
            return 0;
        }
        if (type == BT_IDB) {
            return fail(r, "more than one interface: only one is read");
        }
        r->packet_id = 0; /* the next packet's, when its block gives one */
        if (type == BT_EPB || type == BT_PB) {
            uint32_t ifc = type == BT_EPB ? le32(r->buf + 8) : le16(r->buf + 8);
            uint32_t caplen;
            uint32_t origlen;
            uint32_t flags = 0;
            uint64_t ts;

            if (len < 32u) {
                return fail(r, "packet %llu: its block is too short", (unsigned long long)r->packets + 1);
            }
            if (ifc != 0) {
                return fail(r, "packet %llu: of interface %u, which the file does not describe",
                            (unsigned long long)r->packets + 1, (unsigned)ifc);
            }
            caplen = le32(r->buf + 20);
            origlen = le32(r->buf + 24);
            if (caplen > len - 32u || pad4(caplen) > len - 32u) {
                return fail(r, "packet %llu: its data runs past its block", (unsigned long long)r->packets + 1);
            }
            if (walk_options(r, 28u + pad4(caplen), len - 4u, epb_opt, &flags) != 0) {
                return -1;
            }
            ts = ((uint64_t)le32(r->buf + 12) << 32) | le32(r->buf + 16);
            if (to_ns(r, ts, &f->ts_ns) != 0) {
                return fail(r, "packet %llu: its time is out of range", (unsigned long long)r->packets + 1);
            }
            f->data = r->buf + 28;
            f->cap_len = caplen;
            f->wire_len = origlen < caplen ? caplen : origlen;
            f->pkttype = pkttype_of(flags);
        } else if (type == BT_SPB) {
            uint32_t origlen;
            uint32_t caplen;

            if (len < 16u) {
                return fail(r, "packet %llu: its block is too short", (unsigned long long)r->packets + 1);
            }
            origlen = le32(r->buf + 8);
            caplen = r->snaplen && r->snaplen < origlen ? r->snaplen : origlen;
            if (caplen > len - 16u || pad4(caplen) > len - 16u) {
                return fail(r, "packet %llu: its data runs past its block", (unsigned long long)r->packets + 1);
            }
            f->data = r->buf + 12;
            f->cap_len = caplen;
            f->wire_len = origlen;
            f->ts_ns = r->last_ns; /* a Simple Packet Block has no time of its own */
            f->pkttype = PPC_PKT_UNKNOWN;
        } else {
            continue; /* statistics, name resolution, decryption secrets, custom: not used */
        }
        r->last_ns = f->ts_ns;
        r->packets++;
        return 1;
    }
}
