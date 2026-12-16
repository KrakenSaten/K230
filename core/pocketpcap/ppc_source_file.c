/*
 * pocketpcap replay source: a capture file through the capture pipeline, for
 * tests, the simulator and reopening a saved capture (R5). See ppc_source.h.
 * Either format SAVE writes: pcapng (EVIDENCE OUT) or classic pcap, told
 * apart by the file's first four bytes (ppc_capfile, ppc_pcapfile.h).
 *
 * A classic pcap file of Ethernet frames carries no direction; a pcapng
 * carries one for the packets whose epb_flags give it. A replay that needs
 * one for the rest (the evidence history's fixtures, N1.0) names this
 * device's MAC in POCKETOS_CAPTURE_SELF_MAC ("02:00:5e:00:00:10"): frames
 * from it are then handed over as sent by this device, frames to it as
 * addressed to it, the rest as a live interface would call them. Without
 * it, or when it does not parse, direction stays what the file says.
 *
 * A recording's segments (RECORDER) are read by the same reader, one after
 * another: ppc_source_open_segs().
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "ppc_pcapfile.h"
#include "ppc_pcapng.h"
#include "ppc_source.h"
#include "ppc_store.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#define FILE_PATH_MAX 512
#define TICK_NS 10000000L

struct file_src {
    struct ppc_capfile rd;
    int fd;
    struct ppc_seg_feed *feed; /* a recording's segments (ppc_source_open_segs); NULL: one file */
    uint32_t feed_at;          /* the next of them */
    int open;                  /* one is open in rd */
    int counted;               /* it had a packet of the stretch */
    uint64_t wall0_ns;         /* its first packet, on the file's clock; 0: none read yet */
    uint64_t ring;             /* bytes the buffer's ring has taken */
    uint32_t pps;       /* 0: as fast as the loop takes it */
    uint64_t start_ns;  /* monotonic, for the pace */
    uint64_t sent;
    int ended;
    int have_self;      /* POCKETOS_CAPTURE_SELF_MAC was given and parsed */
    uint8_t self[6];
};

/* "02:00:5e:00:00:10" into six bytes. 0, or -1 when it is not a MAC. */
static int mac_parse(const char *t, uint8_t *m)
{
    int i;

    for (i = 0; i < 6; i++) {
        unsigned v = 0;
        int k;

        for (k = 0; k < 2; k++) {
            char c = t[i * 3 + k];

            if (c >= '0' && c <= '9') {
                v = v * 16u + (unsigned)(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                v = v * 16u + (unsigned)(c - 'a') + 10u;
            } else {
                return -1;
            }
        }
        if (t[i * 3 + 2] != (i < 5 ? ':' : '\0')) {
            return -1;
        }
        m[i] = (uint8_t)v;
    }
    return 0;
}

/* What a live interface would call the frame, knowing this device's MAC. */
static uint8_t direction(const struct file_src *f, const struct ppc_frame *fr)
{
    if (fr->cap_len < 12) {
        return PPC_PKT_UNKNOWN;
    }
    if (memcmp(fr->data + 6, f->self, 6) == 0) {
        return PPC_PKT_OUTGOING;
    }
    if (memcmp(fr->data, f->self, 6) == 0) {
        return PPC_PKT_HOST;
    }
    if (fr->data[0] & 1u) {
        static const uint8_t all[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

        return memcmp(fr->data, all, 6) == 0 ? PPC_PKT_BROADCAST : PPC_PKT_MULTICAST;
    }
    return PPC_PKT_OTHERHOST;
}

static uint64_t mono_ns(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

static int file_fd(struct ppc_source *s)
{
    return ((struct file_src *)s->impl)->fd;
}

static int file_dispatch(struct ppc_source *s, int max, ppc_frame_fn fn, void *ctx)
{
    struct file_src *f = s->impl;
    uint64_t allowed = (uint64_t)max;
    int n = 0;

    if (f->ended) {
        return PPC_SRC_EOF;
    }
    if (f->pps) {
        uint64_t tick;
        uint64_t due = (mono_ns() - f->start_ns) * f->pps / 1000000000u;

        if (read(f->fd, &tick, sizeof(tick)) < 0 && errno != EAGAIN) {
            /* nothing: the next tick reads it */
        }
        allowed = due > f->sent ? due - f->sent : 0;
        if (allowed > (uint64_t)max) {
            allowed = (uint64_t)max;
        }
    }
    while ((uint64_t)n < allowed) {
        struct ppc_frame fr;
        int r = ppc_capfile_next(&f->rd, &fr);

        if (r == 0) {
            f->ended = 1;
            return n > 0 ? n : PPC_SRC_EOF;
        }
        if (r < 0) {
            snprintf(s->err, sizeof(s->err), "%s", f->rd.err);
            f->ended = 1;
            return PPC_SRC_ERR;
        }
        if (f->have_self && fr.pkttype == PPC_PKT_UNKNOWN) {
            fr.pkttype = direction(f, &fr);
        }
        fn(ctx, &fr);
        f->sent++;
        n++;
    }
    return n;
}

#define FEED_LOOK 4096 /* packets looked at in a turn: those before the stretch are read and passed over */

/* A recording's stretch: each segment's packets of [from, to). A packet's
 * time on the session's clock is its segment's first one's and what its
 * own stamp is past that one's: a segment is of one wall clock. */
static int feed_dispatch(struct ppc_source *s, int max, ppc_frame_fn fn, void *ctx)
{
    struct file_src *f = s->impl;
    struct ppc_seg_feed *d = f->feed;
    int looked = 0;
    int n = 0;

    while (n < max && looked < FEED_LOOK && !f->ended) {
        const struct ppc_feed_seg *g;
        struct ppc_frame fr;
        uint64_t t;
        uint64_t need;
        int r;

        if (!f->open) {
            int fd;

            if (f->feed_at >= d->nsegs) {
                f->ended = 1;
                break;
            }
            fd = d->open(d->ctx, d->segs[f->feed_at++].n);
            if (fd < 0) {
                d->missing++;
                continue;
            }
            if (ppc_capfile_open_fd(&f->rd, fd) != 0) {
                snprintf(s->err, sizeof(s->err), "%s", f->rd.err);
                f->ended = 1;
                return PPC_SRC_ERR;
            }
            f->open = 1;
            f->counted = 0;
            f->wall0_ns = 0;
            if (!f->rd.ng || f->rd.linktype != s->linktype) {
                snprintf(s->err, sizeof(s->err), "not a file of a recording");
                f->ended = 1;
                return PPC_SRC_ERR;
            }
        }
        g = &d->segs[f->feed_at - 1u];
        r = ppc_capfile_next(&f->rd, &fr);
        if (r < 0) {
            snprintf(s->err, sizeof(s->err), "%s", f->rd.err);
            f->ended = 1;
            return PPC_SRC_ERR;
        }
        if (r == 0) {
            ppc_capfile_close(&f->rd);
            f->open = 0;
            continue;
        }
        looked++;
        if (!f->wall0_ns) {
            f->wall0_ns = fr.ts_ns ? fr.ts_ns : 1u;
        }
        t = g->t0_ms + (fr.ts_ns > f->wall0_ns ? (fr.ts_ns - f->wall0_ns) / 1000000u : 0);
        if (t < d->from_ms || t >= d->to_ms) {
            continue;
        }
        need = PPC_STORE_ENTRY_HDR + (((uint64_t)fr.cap_len + 7u) & ~7ull);
        if (d->packets >= d->max_packets || f->ring + need > d->max_ring) {
            d->cut = 1;
            f->ended = 1;
            break;
        }
        f->ring += need;
        d->packets++;
        d->last_ms = (uint32_t)t;
        if (!f->counted) {
            f->counted = 1;
            d->files++;
        }
        if (d->seq && f->rd.png->packet_id == d->seq) {
            d->found = d->packets;
        }
        fr.ts_ns = (uint64_t)((int64_t)fr.ts_ns + g->shift_ns);
        if (f->have_self && fr.pkttype == PPC_PKT_UNKNOWN) {
            fr.pkttype = direction(f, &fr);
        }
        fn(ctx, &fr);
        f->sent++;
        n++;
    }
    return f->ended && n == 0 ? PPC_SRC_EOF : n;
}

static int file_stats(struct ppc_source *s, uint64_t *kdrop, uint64_t *ifdrop)
{
    (void)s;
    *kdrop = 0;
    *ifdrop = 0;
    return 0;
}

static void file_close(struct ppc_source *s)
{
    struct file_src *f = s->impl;

    if (f) {
        if (!f->feed || f->open) {
            ppc_capfile_close(&f->rd);
        }
        if (f->fd >= 0) {
            close(f->fd);
        }
        free(f);
    }
}

static const struct ppc_source_ops file_ops = {
    .name = "file",
    .fd = file_fd,
    .dispatch = file_dispatch,
    .stats = file_stats,
    .wall_ns = NULL,
    .close = file_close,
};

static const struct ppc_source_ops feed_ops = {
    .name = "recording",
    .fd = file_fd,
    .dispatch = feed_dispatch,
    .stats = file_stats,
    .wall_ns = NULL,
    .close = file_close,
};

static enum ppc_open_err finish_open(struct ppc_source *s, struct file_src *f, uint32_t pps);

enum ppc_open_err ppc_source_open_file(struct ppc_source *s, const char *arg)
{
    char path[FILE_PATH_MAX];
    const char *colon = strrchr(arg, ':');
    uint32_t pps = 0;
    struct file_src *f;

    snprintf(path, sizeof(path), "%s", arg);
    if (colon && colon[1]) {
        const char *p = colon + 1;

        while (*p && isdigit((unsigned char)*p)) {
            p++;
        }
        if (!*p) {
            pps = (uint32_t)strtoul(colon + 1, NULL, 10);
            path[colon - arg] = '\0';
        }
    }
    if (!path[0] || strlen(arg) >= sizeof(path)) {
        snprintf(s->err, sizeof(s->err), "file: needs a path");
        return PPC_OPEN_BADARG;
    }
    f = calloc(1, sizeof(*f));
    if (!f) {
        snprintf(s->err, sizeof(s->err), "out of memory");
        return PPC_OPEN_NOMEM;
    }
    f->fd = -1;
    if (ppc_capfile_open(&f->rd, path) != 0) {
        snprintf(s->err, sizeof(s->err), "%s", f->rd.err);
        free(f);
        return PPC_OPEN_NODEV;
    }
    return finish_open(s, f, pps);
}

/* A saved capture reopened (R5): the descriptor was opened through the
 * captures folder's, and checked, by the caller. As fast as the loop takes
 * it; a damaged or cut file ends the replay with the reader's reason. */
enum ppc_open_err ppc_source_open_fd(struct ppc_source *s, int fd)
{
    struct file_src *f = calloc(1, sizeof(*f));

    if (!f) {
        if (fd >= 0) {
            close(fd);
        }
        snprintf(s->err, sizeof(s->err), "out of memory");
        return PPC_OPEN_NOMEM;
    }
    f->fd = -1;
    if (ppc_capfile_open_fd(&f->rd, fd) != 0) {
        snprintf(s->err, sizeof(s->err), "%s", f->rd.err);
        free(f);
        return PPC_OPEN_BADFILE;
    }
    return finish_open(s, f, 0);
}

enum ppc_open_err ppc_source_open_segs(struct ppc_source *s, struct ppc_seg_feed *feed)
{
    struct file_src *f = calloc(1, sizeof(*f));
    enum ppc_open_err e;

    if (!f) {
        snprintf(s->err, sizeof(s->err), "out of memory");
        return PPC_OPEN_NOMEM;
    }
    f->fd = -1;
    f->feed = feed;
    f->rd.linktype = PPC_PCAP_LINKTYPE_ETHERNET; /* a recording is never AIR's */
    e = finish_open(s, f, 0);
    if (e == PPC_OPEN_OK) {
        s->ops = &feed_ops;
    }
    return e;
}

static enum ppc_open_err finish_open(struct ppc_source *s, struct file_src *f, uint32_t pps)
{
    f->pps = pps;
    {
        const char *self = getenv("POCKETOS_CAPTURE_SELF_MAC");

        f->have_self = self && strlen(self) == 17 && mac_parse(self, f->self) == 0;
    }
    if (pps) {
        struct itimerspec it = { { 0, TICK_NS }, { 0, TICK_NS } };

        f->fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        if (f->fd >= 0) {
            timerfd_settime(f->fd, 0, &it, NULL);
        }
    } else {
        /* Always readable: replay as fast as the loop takes frames. */
        f->fd = eventfd(1, EFD_NONBLOCK | EFD_CLOEXEC);
    }
    if (f->fd < 0) {
        snprintf(s->err, sizeof(s->err), "timer: %s", strerror(errno));
        if (!f->feed) {
            ppc_capfile_close(&f->rd);
        }
        free(f);
        return PPC_OPEN_OTHER;
    }
    f->start_ns = mono_ns();
    s->ops = &file_ops;
    s->linktype = f->rd.linktype;
    s->impl = f;
    s->live = 0;
    return PPC_OPEN_OK;
}
