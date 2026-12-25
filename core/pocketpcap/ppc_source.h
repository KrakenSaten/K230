/*
 * pocketpcap capture sources: where frames come from.
 *
 *   <iface>              a live interface through libpcap (ppc_source_pcap.c;
 *                        ppc_source_none.c in a build without libpcap)
 *   file:<path>[:<pps>]  a .pcap replayed through the same pipeline, as fast
 *                        as the loop takes it, or at pps frames a second
 *   synthair:<pps>[:<seed>]
 *                        the same for AIR (protocol 8): radiotap 802.11
 *                        frames from a fixed neighbourhood of access points
 *                        and stations (ppc_source_synth.c)
 *   synth:<pps>[:<seed>][:crash=<n>][:step=<n>,<s>][:burst=<n>,<ms>][:own]
 *                        a deterministic generator: benchmarks, the simulator,
 *                        UI tests; its traffic includes PORT's (the switch's
 *                        LLDP, CDP, BPDUs and EAP, IPv6 routers, DHCPv6, an
 *                        address two stations claim; ppc_source_synth.c).
 *                        crash=n makes the helper die by SIGSEGV
 *                        after n frames, step=n,s steps the wall clock by s
 *                        seconds after n frames, burst=n,ms hands over n frames
 *                        more ms after the start, all stamped then and all due
 *                        at once, so the reader falls behind briefly; own:
 *                        the source's clock is its own and goes as fast as it
 *                        is read, so a test sees hours in seconds (tests only)
 *
 * Only a live source applies a capture filter (enum ppc_cfilter): a replay
 * and the generator pass every frame they have.
 *
 * Every source is receive-only: none of them has a way to send a frame
 * (tests/packetshark_lint.sh). Each one gives the helper a descriptor to
 * poll and a non-blocking dispatch that hands over at most `max` frames.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_SOURCE_H
#define PPC_SOURCE_H

#include "ppc_proto.h"
#include "ppc_record.h"

#include <stdint.h>

#define PPC_SRC_EOF (-1)   /* a replay ended */
#define PPC_SRC_ERR (-2)   /* the source failed: the interface went away or down */

/* Why an open failed: the `error` code the helper sends. */
enum ppc_open_err {
    PPC_OPEN_OK = 0,
    PPC_OPEN_NODEV,     /* no such interface */
    PPC_OPEN_DOWN,      /* the interface is down */
    PPC_OPEN_PERM,      /* not permitted (not root) */
    PPC_OPEN_NOTETHER,  /* not an Ethernet-framed link */
    PPC_OPEN_NOTRADIO,  /* AIR asked for, and the interface is not a radiotap monitor (protocol 8) */
    PPC_OPEN_NOBACKEND, /* this build has no capture backend */
    PPC_OPEN_FILTER,    /* the capture filter did not compile */
    PPC_OPEN_BADARG,    /* a source spec that does not parse */
    PPC_OPEN_NOMEM,
    PPC_OPEN_OTHER,
    PPC_OPEN_BADFILE,   /* R5: a saved capture that is not one (damaged, cut, another link type) */
};

const char *ppc_open_err_code(enum ppc_open_err e);

struct ppc_open_opts {
    const char *iface;
    enum ppc_keep keep;
    int promisc;
    enum ppc_cfilter cfilter;
    const char *exclude; /* one more filter expression, joined to the preset (a live source); NULL none */
    int air;            /* an AIR capture: the link must be radiotap 802.11 (DLT 127) */
};

typedef void (*ppc_frame_fn)(void *ctx, const struct ppc_frame *f);

struct ppc_source;

struct ppc_source_ops {
    const char *name;
    int (*fd)(struct ppc_source *s);
    /* Hand at most max frames to fn. Returns how many (0 when none were
     * ready), PPC_SRC_EOF or PPC_SRC_ERR (s->err says why). Never blocks. */
    int (*dispatch)(struct ppc_source *s, int max, ppc_frame_fn fn, void *ctx);
    /* The kernel's drop counters, cumulative. 0, or -1 when unknown. */
    int (*stats)(struct ppc_source *s, uint64_t *kdrop, uint64_t *ifdrop);
    /* The wall clock as this source's stamps see it, in nanoseconds; NULL
     * means CLOCK_REALTIME. The synthetic source steps it on request. */
    uint64_t (*wall_ns)(struct ppc_source *s);
    void (*close)(struct ppc_source *s);
};

struct ppc_source {
    const struct ppc_source_ops *ops;
    void *impl;
    int live;            /* a real interface (carrier and speed apply) */
    uint32_t linktype;   /* PPC_PCAP_LINKTYPE_*: 1 Ethernet, 127 radiotap 802.11 */
    uint8_t joined;      /* PORT's memberships: ppc_source_joined() */
    char err[128];
};

/* The backend this build captures live interfaces with: "pcap" or "none". */
const char *ppc_source_backend(void);

/* PORT (ADR-016 amendment 7, rule 42; docs/apps/packetshark/PORT.md §2):
 * the link-layer groups the open added to the capture socket, as
 * PPC_PJ_* bits with PPC_PJ_TRIED when it tried at all. Only a live, wired
 * Ethernet interface (Ethernet framing, no `wireless` in its sysfs entry)
 * is tried: a replay, the generator, AIR and managed Wi-Fi give 0. The
 * memberships are made right after pcap_activate(), as root, before the
 * helper drops its privileges; a failed one is not fatal and is simply
 * missing here. They belong to the socket and leave with it (close, any
 * end of the helper, kill -9); the value stays readable after close, for
 * the record, until the next open. */
uint8_t ppc_source_joined(const struct ppc_source *s);

/* Open spec (see above; a bare interface name is live). 0, or a
 * PPC_OPEN_* with s->err set and nothing to close. */
enum ppc_open_err ppc_source_open(struct ppc_source *s, const char *spec,
                                  const struct ppc_open_opts *o);
void ppc_source_close(struct ppc_source *s);

/* The individual openers, for ppc_source_open(). */
enum ppc_open_err ppc_source_open_live(struct ppc_source *s, const struct ppc_open_opts *o);
enum ppc_open_err ppc_source_open_file(struct ppc_source *s, const char *arg);
/* R5: a saved capture from a descriptor the caller opened and checked; the
 * source owns fd from here, also on failure. */
enum ppc_open_err ppc_source_open_fd(struct ppc_source *s, int fd);

/* RECORDER (docs/apps/packetshark/RECORDER.md §5): a stretch of a
 * recording, its segments one after another as one replay. The caller
 * keeps the feed until the source is closed, and may fill it in after the
 * open (the segments are known once the journal is read, after the
 * privilege drop): nothing of it is read before the first dispatch. It
 * ends where the segments do, or before the packet that would make the
 * buffer let its first one go. */
struct ppc_feed_seg {
    uint32_t n;           /* its file */
    uint32_t t0_ms;       /* its first packet's time on the session's clock: the others' follow from it */
    int64_t shift_ns;     /* what the wall clock was stepped by since: its packets' times are told by the clock at the end */
};

struct ppc_seg_feed {
    const struct ppc_feed_seg *segs;
    uint32_t nsegs;
    int (*open)(void *ctx, uint32_t n); /* a descriptor of file n, the source's from then on; -1: it is not there */
    void *ctx;
    uint32_t from_ms;     /* packets of [from, to) */
    uint32_t to_ms;
    uint32_t seq;         /* a packet to find again, by its number in the session; 0 none */
    uint32_t max_packets; /* what the buffer holds: packets, and bytes of its ring */
    uint64_t max_ring;
    /* what came of it */
    uint32_t packets;
    uint32_t files;       /* with a packet of the stretch */
    uint32_t missing;     /* files that were not there */
    uint32_t last_ms;     /* the last packet's time */
    uint32_t found;       /* that packet, by its number among these; 0 not there */
    uint8_t cut;          /* it ended for the buffer */
};

enum ppc_open_err ppc_source_open_segs(struct ppc_source *s, struct ppc_seg_feed *feed);
enum ppc_open_err ppc_source_open_synth(struct ppc_source *s, const char *arg);
enum ppc_open_err ppc_source_open_synthair(struct ppc_source *s, const char *arg);

/* How far the synthetic source's own clock has come since its start
 * (synth:...:own), in ns; 0 for any other source. For a test build of the
 * helper, whose clock it then is. */
uint64_t ppc_synth_own_ns(const struct ppc_source *s);

/* The synthetic generator's frame n (deterministic for a seed), into buf of
 * at least 1600 bytes. Returns its length. For the bench and the tests. */
uint32_t ppc_synth_frame(uint64_t n, uint32_t seed, uint8_t *buf);
/* The AIR generator's frame n: radiotap and an 802.11 frame with an FCS,
 * into buf of at least 1600 bytes. Returns its length. */
uint32_t ppc_synth_air_frame(uint64_t n, uint32_t seed, uint8_t *buf);

#endif
