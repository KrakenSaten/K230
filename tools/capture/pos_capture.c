/*
 * pos-capture: PacketShark's capture helper (docs/apps/PACKETSHARK.md,
 * ADR-016 accepted). The only Doors program that opens a capture socket.
 *
 *   pos-capture session [--source SPEC]
 *       PacketShark's helper. stdin and stdout are a socketpair to the shell;
 *       the protocol is core/pocketpcap/ppc_proto.h. One helper serves ONE
 *       capture: it opens the source on `start`, drops every capability once
 *       the socket is open (so it cannot open another), and a new capture is
 *       a new helper. It leaves on `quit`, `discard`, end of input, SIGTERM,
 *       and - through PR_SET_PDEATHSIG, set by the app before exec - when the
 *       shell dies. Packets live in its memory only (DESIGN_DECISIONS D10,
 *       accepted): one capture file is ever written, by `save` on a stopped
 *       capture, 0600 in the 0700 captures folder (ADR-016 rule 9, M8),
 *       pcapng unless `save pcap` asks for classic pcap (EVIDENCE OUT,
 *       protocol 13), with its session record beside it under the same
 *       name, .json (R1.0, ppc_report.h; ADR-016 amendment 5, accepted
 *       2026-12-01).
 *       SPEC: an interface (the default: the one `start` names), file:PATH,
 *       or synth:PPS[:SEED][:crash=N][:step=N,S][:mirror][:own]
 *       (ppc_source.h; mirror: FLOW's fixture of what a mirror port
 *       delivers; own: a clock of its own; both for tests).
 *       $POCKETOS_CAPTURE_SOURCE is the default for SPEC.
 *       RECORDER (protocol 14, ADR-016 amendment 10): `start ...
 *       rec` also writes the stored packets to the card as they come, in a
 *       folder of the recording's own, through a process that does nothing
 *       else (capture_rec.h); `hopen` and `hwindow` read a recording back.
 *   pos-capture decode FILE [--keep headers|full]
 *       One tab-separated row per frame of a .pcapng or .pcap, as the app
 *       would show it, built only from the bytes the stored-bytes rule keeps.
 *   pos-capture bench [FRAMES]
 *       Nanoseconds per frame for decode, decode+store and decode+store+
 *       account on synthetic frames, and per formatted row; the list's view
 *       over a full store (a filter set, the length order built) and one
 *       packet dissected for the inspector. No network.
 *   pos-capture backend
 *       "pcap" when this build captures live interfaces, "none" when not.
 *   pos-capture tune <iface> <plan>
 *       AIR's tuner (capture_tune.h; ADR-016 amendment 4, rule 27): started by
 *       a session for an AIR capture, never by hand.
 *
 * AIR (protocol 8): a `start ... air <plan>` on a USB adapter makes this an
 * 802.11 monitor capture. The tuner, a child started before the privilege
 * drop, turns the adapter into the monitor interface and runs the channel
 * plan; this helper reads radiotap frames from it, pseudonymises every
 * station address before anything else reads the frame (rule 24), keeps
 * what rule 25 allows, and keeps the access points, stations and channels
 * (ppc_air.h). The Ethernet analysers do not run on AIR frames.
 *
 * Receive only: nothing in this program or the library it links can send a
 * frame (tests/packetshark_lint.sh). It runs at nice 5 (DESIGN_DECISIONS D5,
 * accepted): under contention the shell wins the one hart and the cost
 * shows as counted kernel drops instead of a frozen panel.
 *
 * Logs are lifecycle lines only, through core/pocketlog: never an address,
 * a name or a byte of a packet (ADR-016 rule 12).
 *
 * Exit codes: 0 done, 1 failure, 2 usage.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketlog/pocketlog.h"
#include "pocketpaths.h"
#include "pocketpcap/ppc_air.h"
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_dissect.h"
#include "pocketpcap/ppc_evid.h"
#include "pocketpcap/ppc_export.h"
#include "pocketpcap/ppc_flow.h"
#include "pocketpcap/ppc_intel.h"
#include "pocketpcap/ppc_format.h"
#include "pocketpcap/ppc_pcapfile.h"
#include "pocketpcap/ppc_pcapng.h"
#include "pocketpcap/ppc_port.h"
#include "pocketpcap/ppc_proto.h"
#include "pocketpcap/ppc_live.h"
#include "pocketpcap/ppc_mirror.h"
#include "pocketpcap/ppc_net.h"
#include "pocketpcap/ppc_ref.h"
#include "pocketpcap/ppc_hist.h"
#include "pocketpcap/ppc_hist_answer.h"
#include "pocketpcap/ppc_rec.h"
#include "pocketpcap/ppc_report.h"
#include "pocketpcap/ppc_reread.h"
#include "pocketpcap/ppc_signals.h"
#include "pocketpcap/ppc_source.h"
#include "pocketpcap/ppc_stats.h"
#include "pocketpcap/ppc_store.h"
#include "pocketpcap/ppc_view.h"
#include "capture_priv.h"
#include "capture_rec.h"
#include "capture_tune.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* A build for the tests alone (tests/pos-capture-testhooks) can be told to
 * run without an analyser, as a capture whose table could not be allocated
 * does: POS_CAPTURE_TEST_NO_ANALYZER=dns, net, port, flow or a list of them
 * joined by commas; and to fail every
 * reading of the drop counters from <from> ms after START until <to> ms (0:
 * to the end), as a source that cannot be read does, the readings after it
 * <lost> higher, as if that many frames had been dropped meanwhile:
 * POS_CAPTURE_TEST_STATS_FAIL=<from>,<to>[,<lost>]. And its clocks can be
 * the synthetic source's own (synth:...:own) from START to STOP, so that a
 * recording of hours is one of seconds: POS_CAPTURE_TEST_CLOCK=source. The
 * shipped helper has none of these switches. */
#ifndef POS_CAPTURE_TEST_HOOKS
#define POS_CAPTURE_TEST_HOOKS 0
#endif

#define BATCH 256
#define DISPATCH_ROUNDS 32
#define SHED_AFTER_FULL_BATCHES 50
#define STATS_EVERY_MS 250
#define LINK_EVERY_MS 1000
#define OUT_BUF (64 * 1024)
#define ROW_BYTES 2048
#define PKT_TEXT (40 * 1024)
#define HELPER_NICE 5
#define HELPER_OOM_SCORE "500"
#define LOCK_NAME "capture.lock"
#define SIGNAL_EVERY_MS 500
#define DIAG_EVERY_MS 1000
/* PORT (protocol 11): its clock, and how often its identity is checked. */
#define PORT_EVERY_MS 1000
/* FLOW (protocol 12): its second (rates, series, idle ends). */
#define FLOW_EVERY_MS 1000
#define ORIGINAL_LOOKBACK 8192u
#define SAVE_BATCH 1024u
#define SAVE_SNAPLEN 65535u
#define SAVE_MARGIN (4u * 1024u * 1024u)
/* A part file nobody has written to for this long is abandoned: a save
 * writes on every turn of its helper's loop until it is whole (R3). */
#define PART_STALE_S 600
/* pcapng's cost over a packet's stored bytes (EVIDENCE OUT), at most: the
 * Enhanced Packet Block's fields, its padding, the direction and the end of
 * its options (48), a comment for each finding (at most 48 bytes each), and
 * two gap comments (at most 96 bytes each). The Section Header, the
 * Interface Description, the statistics and the marks' comments are counted
 * once (SAVE_NG_FIXED). */
#define SAVE_NG_PACKET 48u
#define SAVE_NG_FINDING 48u
#define SAVE_NG_GAP 96u
#define SAVE_NG_FIXED (8u * 1024u)
#define SAVE_NG_PACKET_MAX (SAVE_NG_PACKET + PPC_SIGNAL_COUNT * SAVE_NG_FINDING + 2u * SAVE_NG_GAP)
/* The largest saved capture a reopen reads (R5): what SAVE can write - the
 * byte ring, a record's or a block's overhead for every summary the store
 * keeps (pcapng's, the larger), the file's header - with room to spare. A
 * larger file is not one SAVE made. */
#define REOPEN_MAX_BYTES (PPC_STORE_RING_BYTES + (uint64_t)SAVE_NG_PACKET_MAX * PPC_STORE_SUMMARIES + 1024u * 1024u)
#define TUNER_READY_MS 6000
#define TUNER_REAP_MS 3000 /* a refused tuner's time to put the adapter back and end */
#define AIR_EVERY_MS 1000
/* RECORDER (protocol 14) */
#define REC_LEAVE_MS 200   /* a helper that is leaving waits this long at most for its recording's end to go */
#define REC_START_FREE (PPC_REC_RESERVE + 2ull * PPC_REC_SEG_BYTES) /* a recording is not begun with less on the card */
#define REC_SETTLE_MS 100  /* an ending recording is looked at this often */

static volatile sig_atomic_t stop_flag;

static void on_signal(int sig)
{
    (void)sig;
    stop_flag = 1;
}

static uint64_t real_ns(clockid_t id)
{
    struct timespec t;

    clock_gettime(id, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

#if POS_CAPTURE_TEST_HOOKS
/* POS_CAPTURE_TEST_CLOCK=source: both clocks stand where they were at START
 * and go on as the synthetic source's own does; after STOP they go on from
 * there as clocks do. */
static struct {
    const struct ppc_source *src; /* while the capture runs */
    uint64_t wall0, mono0;        /* at START */
    int64_t ahead;                /* after STOP: what the source's clock gained */
} test_clock;
#endif

static uint64_t clock_ns(clockid_t id)
{
#if POS_CAPTURE_TEST_HOOKS
    if (test_clock.src) {
        return (id == CLOCK_REALTIME ? test_clock.wall0 : test_clock.mono0) + ppc_synth_own_ns(test_clock.src);
    }
    return real_ns(id) + (uint64_t)test_clock.ahead;
#else
    return real_ns(id);
#endif
}

static uint64_t mono_ms(void)
{
    return clock_ns(CLOCK_MONOTONIC) / 1000000u;
}

/* The source is about to be closed: the test's clocks go on without it. */
static void test_clock_stop(void)
{
#if POS_CAPTURE_TEST_HOOKS
    if (test_clock.src) {
        int64_t ahead = (int64_t)(clock_ns(CLOCK_MONOTONIC) - real_ns(CLOCK_MONOTONIC));

        test_clock.src = NULL;
        test_clock.ahead = ahead;
    }
#endif
}

/* ---- the session ------------------------------------------------------------------- */

struct helper {
    const char *source_spec;  /* --source, or NULL: the interface `start` names */
    enum ppc_state state;
    enum ppc_reason reason;
    int used;                 /* a start was accepted: this helper is spent */
    char iface[PPC_IFACE_MAX];
    uint32_t speed;
    int wireless;             /* a live Wi-Fi interface in managed mode */
    struct ppc_source src;
    int src_open;
    struct ppc_store store;
    int store_ready;
    /* the packet list's filter and sort (M5); asked for before START, it
     * waits in pend_* until the view exists */
    struct ppc_view view;
    int view_ready;
    struct ppc_filter pend_f;
    enum ppc_sort pend_sort;
    uint32_t pend_id;
    struct ppc_stats st;
    struct ppc_timebase tb;
    /* findings (M7) */
    struct ppc_signals sig;
    int sig_ready;
    int view_stale;           /* a finding was added to a stored packet: the view is rebuilt */
    uint64_t next_signal_ms;
    uint64_t next_diag_ms;    /* the DNS and TCP diagnosis (M11.1) */
    /* the network intelligence (M12.1): devices, ARP, DHCP, events */
    struct ppc_net net;
    int net_ready;
    /* PORT (protocol 11, docs/apps/packetshark/PORT.md): the switch's own
     * protocols and IPv6's infrastructure. NULL: not running (AIR, or its
     * allocation failed: the capture runs without it and `port` says so). */
    struct ppc_port *port;
    uint32_t port_gen;        /* the identity last sent as port.id; 0: none yet */
    uint64_t next_port_ms;
    /* FLOW (protocol 12, docs/apps/packetshark/FLOW.md): the conversations,
     * fed the frames the store keeps. NULL: not running (AIR, or its
     * allocation failed: the capture runs without it and `flows` says so). */
    struct ppc_flow *flow;
    uint64_t next_flow_ms;
    uint64_t flow_last_ns;    /* the newest frame given to it (rel_ns) */
    uint64_t flow_tick_ns;    /* the last second boundary told: never goes back */
    uint64_t flow_next_ns;    /* a replay's next second boundary (rel_ns): its frames' clock */
    uint64_t flow_drops;      /* kernel and interface drops at the last reading */
    uint64_t next_net_ms;
    /* marks and their evidence (N1.0): the history, the session clock it
     * runs on, and what tells this device's own frames from the rest */
    struct ppc_evid ev;
    int ev_ready;
    struct ppc_intel intl;    /* N1.2: the comparisons (protocol 7), fed beside the evidence */
    int in_ready;
    int ev_lead_set;
    uint32_t ev_lead_ms;      /* the session time of the first packet */
    uint32_t ev_last_ms;      /* the session time last told to the history */
    uint64_t next_ev_ms;
#if POS_CAPTURE_TEST_HOOKS
    uint64_t test_fail_from_ms; /* POS_CAPTURE_TEST_STATS_FAIL */
    uint64_t test_fail_to_ms;
    uint64_t test_fail_lost;
    int test_fail;
#endif
    uint8_t self_mac[6];
    int self_known;
    /* AIR (protocol 8): the tables, the plan, and the tuner child */
    int air;                  /* this capture is AIR: radiotap 802.11 frames */
    int air_ready;
    struct ppc_air airt;
    struct ppc_air_plan plan; /* n 0: a replay, no plan */
    char src_iface[PPC_IFACE_MAX]; /* the interface the source reads (the tuner's psk-mon0) */
    pid_t tune_pid;
    int tune_w;               /* the tuner's input: closing it stops the tuner */
    int tune_r;               /* its status lines */
    char tune_buf[512];
    size_t tune_len;
    /* SAVE (M8): one file, written a batch a turn so the helper keeps answering */
    int save_fd;              /* -1: none being written */
    char save_name[PPC_SAVE_NAME];
    char save_part[PPC_SAVE_NAME + 8]; /* names inside the captures folder (cap_dirfd) */
    char save_path[PPC_SAVE_NAME + 8];
    int cap_dirfd;            /* the captures folder, opened before the privilege drop; -1: none */
    /* R5: a saved capture reopened - read-only, offline, through cap_dirfd */
    int reopen;               /* this helper replays a saved capture */
    int reopen_fd;            /* the capture's descriptor until the source takes it; -1 */
    char reopen_name[PPC_SAVE_NAME];
    uint64_t reopen_bytes;    /* the file's size as it was opened */
    uint8_t reopen_rec;       /* enum ppc_rr before the record is parsed: NONE, UNREADABLE, TOOLARGE or OK (read) */
    size_t reopen_rec_len;    /* the record's bytes in rec_buf */
    int reopen_said;          /* `reopened` has gone */
    struct ppc_reread reopen_rr; /* its record as read and checked; status PPC_RR_NONE until then (audit H2) */
    int conf_fd;              /* the source descriptor the system call filter keeps receive-only; -1: none */
    pid_t parent;             /* the shell that started this helper */
    pid_t self_pid;           /* this helper: the tuner checks it is still its parent */
    uint32_t save_next;       /* the next seq to write */
    uint32_t save_last;
    uint32_t save_done;
    uint32_t save_total;
    uint64_t save_bytes;
    /* EVIDENCE OUT (protocol 13): the file's format, and what pcapng's
     * comments say as the packets are written */
    uint8_t save_fmt;         /* PPC_XF_PCAPNG (the default) or PPC_XF_PCAP */
    uint32_t save_gap;        /* packets since the last written one whose bytes left the buffer (or the record) */
    uint32_t save_gap_empty;  /* ... that had no bytes stored at all */
    unsigned save_nmarks;     /* the marks held, by id, and the packet each is said on (0: none in the file) */
    uint32_t save_mark_id[PPC_EV_MARKS];
    uint32_t save_mark_ms[PPC_EV_MARKS];
    uint32_t save_mark_seq[PPC_EV_MARKS];
    uint64_t save_last_ns;    /* the last written packet's time */
    /* EVIDENCE OUT's exports (protocol 13; ppc_export.h): one at a time, of
     * a stopped or reopened capture, written a batch a turn as SAVE is */
    int xp_active;            /* an export is being written */
    int xp_fd;                /* its part file in the captures folder; -1: none */
    uint32_t xp_req;
    char xp_name[PPC_EXPORT_NAME];
    char xp_part[PPC_EXPORT_NAME + 8];
    char xp_source[PPC_SAVE_NAME]; /* the capture this helper saved, once whole; "" none */
    /* the session record (R1.0): written whole when the capture file is,
     * under the same name with .json, renamed after it */
    char rec_name[PPC_SAVE_NAME];
    char rec_part[PPC_SAVE_NAME + 8];
    int rec_ready;            /* rec_part is whole and synced: rename it after the capture */
    uint64_t rec_bytes;
    enum ppc_cfilter cfilter; /* what the source applied: a replay applies none */
    int promisc;
    /* LIVE TO WIRESHARK (ADR-016 amendment 13): the pipe a command in an SSH
     * session reads, opened before the drop; what waits for it (live_q) */
    int names;                /* server names were asked for (`names`, amendment 16) */
    char live_token[PPC_LIVE_TOKEN];
    char live_not[PPC_LIVE_EXPR]; /* the filter that leaves its connection out */
    int live_fd;
    uint8_t live_state;       /* enum ppc_live_state */
    uint64_t live_said_ms;
    uint64_t live_end_ms;     /* when the capture stopped: what waits has PPC_LIVE_DRAIN_MS from here */
    /* REFERENCE (ADR-016 amendment 14): this device's own gateway on the
     * interface, read before the drop */
    uint8_t gw_ip[4];
    int have_gw;
    int dns_to_self;          /* the frame at hand came to this device (sig_dns) */
    int mirror;               /* a mirror port's traffic, live or read back: its copies are recognised (rule 88) */
    uint64_t start_wall_s;    /* the wall clock at START and at STOP; 0: not set */
    uint64_t stop_wall_s;
    enum ppc_keep keep;
    uint32_t limit_s;
    uint64_t start_ms;        /* monotonic, at start */
    uint64_t air_since_ms;    /* monotonic: a plan of one channel has its listening time booked up to here */
    uint64_t frozen_ms;       /* elapsed when it stopped */
    /* RECORDER (protocol 14, docs/apps/packetshark/RECORDER.md): what a
     * `start ... rec` keeps beside the capture. rcd NULL: no recording */
    struct ppc_rec *rcd;      /* the recorder: segments, WHEN FULL, the journal */
    struct capture_rec *rcw;  /* the queue to the writer process; NULL once it has left */
    char rcd_name[PPC_REC_NAME]; /* the recording's folder: being made, or opened */
    uint8_t rcd_phase;        /* enum ppc_rec_phase */
    uint8_t rcd_card_failed;  /* the writer failed: hist is what the card has (rcd_as_written) */
    uint32_t rcd_sec;         /* the session's second the recorder was last told */
    struct ppc_hist *hist;    /* the recording's whole length: as it runs, or as it was read */
    /* a recording opened (hopen, hwindow): as a reopened capture, of the
     * packets of a stretch or of none */
    uint8_t hread;            /* enum hread */
    int hr_dirfd;             /* its folder; -1: none */
    uint32_t hr_journal;      /* its journal's bytes */
    uint32_t hr_missing;      /* files the journal says are kept that are not there, and their packets */
    uint64_t hr_missing_packets;
    struct ppc_seg_feed hr_feed; /* what the source reads */
    int lock_fd;
    int shed;
    int full_batches;
    uint64_t disp_mono_ns;    /* monotonic time when the current dispatch began */
    uint64_t checked_mono_ns; /* the dispatch whose clock was already resampled */
    uint64_t next_stats_ms;
    uint64_t next_link_ms;
    /* output to the shell */
    char out[OUT_BUF];
    size_t out_len;
    int out_socket;
    int peer_gone;
    /* input from the shell */
    char in[PPC_LINE_MAX + 1];
    size_t in_len;
    int overlong;
    int in_socket;
};

static void out_flush(struct helper *h)
{
    while (h->out_len > 0 && !h->peer_gone) {
        ssize_t w;

        if (h->out_socket) {
            w = send(STDOUT_FILENO, h->out, h->out_len, MSG_DONTWAIT | MSG_NOSIGNAL);
            if (w < 0 && errno == ENOTSOCK) {
                h->out_socket = 0;
                continue;
            }
        } else {
            w = write(STDOUT_FILENO, h->out, h->out_len);
        }
        if (w < 0 && errno == EINTR) {
            continue;
        }
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        }
        if (w <= 0) {
            h->peer_gone = 1;
            h->out_len = 0;
            break;
        }
        memmove(h->out, h->out + w, h->out_len - (size_t)w);
        h->out_len -= (size_t)w;
    }
}

/* Queue one line. A snapshot (stats, bin) is dropped and counted when the
 * shell has not yet taken what was sent before: it is replaced by the next
 * one anyway. Anything else is queued while the buffer has room. Returns 0,
 * or -1 when the line was not queued. */
static int out_line(struct helper *h, const char *line, int len, int snapshot)
{
    if (len <= 0) {
        return -1;
    }
    if (snapshot && h->out_len > 0) {
        h->st.ui_skipped++;
        return -1;
    }
    if (h->out_len + (size_t)len > sizeof(h->out)) {
        if (snapshot) {
            h->st.ui_skipped++;
        }
        return -1;
    }
    memcpy(h->out + h->out_len, line, (size_t)len);
    h->out_len += (size_t)len;
    out_flush(h);
    return 0;
}

static void say_error(struct helper *h, const char *code, const char *text)
{
    char line[PPC_LINE_MAX];

    out_line(h, line, ppc_evt_format_error(line, sizeof(line), code, text), 0);
}

static void say_note(struct helper *h, const char *key, const char *value)
{
    char line[PPC_LINE_MAX];

    out_line(h, line, ppc_evt_format_note(line, sizeof(line), key, value), 0);
}

static int clock_set_now(void)
{
    return ppc_clock_is_set(clock_ns(CLOCK_REALTIME));
}

/* The wall clock in seconds, 0 while it is not set. */
static uint64_t wall_s_now(void)
{
    return clock_set_now() ? clock_ns(CLOCK_REALTIME) / 1000000000u : 0;
}

static void say_state(struct helper *h)
{
    char line[PPC_LINE_MAX];

    out_line(h, line,
             ppc_evt_format_state(line, sizeof(line), h->state, h->reason, h->iface[0] ? h->iface : NULL,
                                  h->speed, clock_set_now()),
             0);
}

static uint64_t elapsed_ms(const struct helper *h)
{
    if (h->state == PPC_STATE_STOPPED || !h->start_ms) {
        return h->frozen_ms;
    }
    return mono_ms() - h->start_ms;
}

static void view_refresh(struct helper *h);

static void fill_counters(struct helper *h, struct ppc_counters *c)
{
    int i;

    memset(c, 0, sizeof(*c));
    c->elapsed_ms = elapsed_ms(h);
    c->seen = h->st.seen;
    c->stored = h->st.stored;
    c->held = h->st.held;
    c->kdrop = h->st.kdrop;
    c->ifdrop = h->st.ifdrop;
    c->shed = h->st.shed;
    c->bytes = h->st.bytes;
    c->pps = h->st.last_pps;
    c->bps = h->st.last_bps;
    if (h->store_ready) {
        c->first_seq = ppc_store_count(&h->store) ? h->store.first_seq : 0;
        c->last_seq = h->store.last_seq;
        c->match = ppc_store_count(&h->store);
        if (h->view_ready) {
            view_refresh(h);
            c->match = ppc_view_count(&h->view);
        }
        c->fill_permille = ppc_store_fill_permille(&h->store);
    }
    c->ui_skipped = h->st.ui_skipped;
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        c->cls[i] = h->st.cls_pkts[i];
    }
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        c->sig[i] = h->st.signals[i];
    }
}

static void say_stats(struct helper *h, int snapshot)
{
    char line[PPC_LINE_MAX];
    struct ppc_counters c;

    fill_counters(h, &c);
    out_line(h, line, ppc_evt_format_stats(line, sizeof(line), &c), snapshot);
}

static void emit_bin(void *ctx, uint64_t second, const uint32_t cls[PPC_CLASS_COUNT], uint32_t held)
{
    struct helper *h = ctx;
    char line[PPC_LINE_MAX];

    out_line(h, line, ppc_evt_format_bin(line, sizeof(line), second, cls, held), 1);
}

/* ---- privilege ----------------------------------------------------------------------- */

/* After the capture is open and before a frame is read (ADR-016 rule 17,
 * amended): leave root for the capture identity, empty every capability
 * set, set no_new_privs, and prove it (capture_priv.c). The open socket
 * keeps working: capabilities and identity are checked when a socket is
 * made, not when it is read. Changing the identity clears the parent-death
 * signal, so it is set again here: the helper still dies with the shell.
 * Last, the system call filter (amendment 3): from here on the capture
 * socket only receives, and nothing outside the helper's few calls runs.
 * 0, or -1 with why: the caller refuses the capture (fail closed). */
static int drop_privileges(struct helper *h, char *why, size_t whylen)
{
    struct capture_priv p;
    char note[96];
    int sfd = h->src.ops->fd ? h->src.ops->fd(&h->src) : -1;

    pocketlog_keep(); /* the log's descriptor stays; it is never reopened or rotated */
    if (capture_drop(&p) != 0) {
        snprintf(why, whylen, "%s", p.why);
        LOG_ERROR("capture: privilege reduction failed (%s): capture refused", p.why);
        return -1;
    }
    prctl(PR_SET_PDEATHSIG, SIGTERM, 0, 0, 0);
    if (getppid() != h->parent) {
        snprintf(why, whylen, "the shell went away");
        return -1;
    }
    if (capture_confine(sfd, h->hread != 0, &p) != 0) {
        snprintf(why, whylen, "%s", p.why);
        LOG_ERROR("capture: system call filter failed (%s): capture refused", p.why);
        return -1;
    }
    h->conf_fd = sfd;
    snprintf(note, sizeof(note), "dropped bnd=%s", p.cap_bnd == 0 ? "empty" : "kept");
    LOG_INFO("capture: capabilities %s", note);
    say_note(h, "caps", note);
    snprintf(note, sizeof(note), "%s uid=%u gid=%u groups=%d%s", p.was_root ? "switched" : "unprivileged",
             (unsigned)p.euid, (unsigned)p.egid, p.ngroups, p.was_root ? " netns=own" : "");
    LOG_INFO("capture: identity %s", note);
    say_note(h, "identity", note);
    snprintf(note, sizeof(note), "filter=%d receive-only=%s", p.seccomp_mode, sfd >= 0 ? "source" : "none");
    LOG_INFO("capture: seccomp %s", note);
    say_note(h, "seccomp", note);
    return 0;
}

/* ---- the lock ------------------------------------------------------------------------ */

static int take_lock(void)
{
    char path[POCKETOS_PATH_MAX];
    const char *dir = pocketos_runtime_dir();
    int fd;

    pocketos_mkdir_p(dir, 0755);
    snprintf(path, sizeof(path), "%s/%s", dir, LOCK_NAME);
    fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -2;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void release_lock(struct helper *h)
{
    if (h->lock_fd >= 0) {
        flock(h->lock_fd, LOCK_UN);
        close(h->lock_fd);
        h->lock_fd = -1;
    }
}

/* ---- AIR: the tuner (capture_tune.h) ----------------------------------------------------- */

static void close_inherited(void);
static void stop_capture(struct helper *h, enum ppc_reason why, const char *detail);
static void say_reopened(struct helper *h);
static void rcd_note(struct helper *h, enum ppc_rj_note note, int64_t value);
static int rec_line(struct helper *h, char *line, size_t n);

/* Whether AIR's frames are read now: on HOLD and while the helper sheds they
 * are not, and what was not read is not held against an access point. */
static void air_unseen(struct helper *h)
{
    if (h->air_ready) {
        ppc_air_unseen(&h->airt, h->shed || h->state == PPC_STATE_HOLD);
    }
}

/* A plan of one channel never moves, so its tuner never says how long it has
 * listened: its time is booked here, once a second. */
static void air_stays(struct helper *h)
{
    uint64_t now = mono_ms();

    if (h->plan.n == 1 && h->air_since_ms && h->airt.t.tuner == PPC_AIR_TUNER_READY && now > h->air_since_ms) {
        ppc_air_tuned(&h->airt, h->airt.t.cur_freq, now - h->air_since_ms, h->airt.t.cur_freq);
        h->air_since_ms = now;
    }
}

/* One status line from the tuner. Its lines carry no address or name, and
 * none is logged (ADR-016 amendment 4, rule 30). */
static void tuner_line(struct helper *h, char *line)
{
    unsigned f = 0;
    unsigned w = 0;
    unsigned prev = 0;
    unsigned long long dwell = 0;

    if (sscanf(line, "ch %u %u %u %llu", &f, &w, &prev, &dwell) == 4) {
        if (h->air_ready) {
            uint64_t now = mono_ms();

            /* The tuner's time ends when it asks for the next channel, and
             * the radio hears the old one while that is done: about 16 ms
             * of 267 on Unit B (2026-12-28), which made HEARD read up to
             * 107 %. So a visit lasts from one line to the next. */
            if (prev && h->air_since_ms && now > h->air_since_ms && now - h->air_since_ms > dwell) {
                dwell = now - h->air_since_ms;
            }
            ppc_air_tuned(&h->airt, prev, dwell, f);
            h->airt.t.tuner = PPC_AIR_TUNER_READY;
            h->air_since_ms = now;
        }
    } else if (strncmp(line, "err ", 4) == 0) {
        char code[16] = "";

        sscanf(line + 4, "%15s", code);
        LOG_WARN("capture: tuner: %s", code);
        if (h->air_ready) {
            h->airt.t.tuner = PPC_AIR_TUNER_FAILED;
        }
        say_note(h, "tuner", code);
    } else if (strcmp(line, "restored") == 0) {
        LOG_INFO("capture: tuner: the adapter is back as it was");
        say_note(h, "tuner", "restored");
    } else if (strcmp(line, "gone") == 0) {
        LOG_INFO("capture: tuner: the adapter left; nothing to put back");
    }
}

/* Every whole line read from the tuner so far. */
static void tuner_lines(struct helper *h)
{
    char *nl;

    while ((nl = strchr(h->tune_buf, '\n')) != NULL) {
        size_t used = (size_t)(nl - h->tune_buf) + 1;

        *nl = '\0';
        tuner_line(h, h->tune_buf);
        memmove(h->tune_buf, nl + 1, h->tune_len - used);
        h->tune_len -= used;
        h->tune_buf[h->tune_len] = '\0';
    }
}

/* Read what the tuner said, after poll() said there is something. At its
 * end of output the tuner is gone: a capture still running ends. */
static void tuner_read(struct helper *h)
{
    for (;;) {
        ssize_t n;

        if (h->tune_r < 0) {
            return;
        }
        if (h->tune_len + 1 >= sizeof(h->tune_buf)) {
            h->tune_len = 0; /* a line longer than any the tuner writes */
        }
        n = read(h->tune_r, h->tune_buf + h->tune_len, sizeof(h->tune_buf) - 1 - h->tune_len);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        }
        if (n <= 0) {
            close(h->tune_r);
            h->tune_r = -1;
            if (h->air_ready && h->airt.t.tuner != PPC_AIR_TUNER_FAILED) {
                h->airt.t.tuner = PPC_AIR_TUNER_GONE;
            }
            if (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD) {
                stop_capture(h, PPC_REASON_LINK, "the tuner ended");
            }
            return;
        }
        h->tune_len += (size_t)n;
        h->tune_buf[h->tune_len] = '\0';
        tuner_lines(h);
    }
}

/* Stop the tuner: the end of its input. It puts the adapter back and ends;
 * its last lines are read while the helper lives. */
static void tuner_stop(struct helper *h)
{
    if (h->tune_w >= 0) {
        close(h->tune_w);
        h->tune_w = -1;
    }
}

/* Start the tuner for iface and wait for it to be listening (rule 27). 0
 * with the monitor interface's name in ifname, or -1 with why: the tuner
 * has then put the adapter back, or never changed it. Before the drop: it
 * forks and executes this program again. */
static int tuner_start(struct helper *h, const char *iface, const struct ppc_air_plan *plan, char *ifname,
                       size_t ifn, char *why, size_t whylen)
{
    int to[2];
    int from[2];
    char pl[PPC_AIR_PLAN_TEXT];
    uint64_t until;
    pid_t pid;

    ifname[0] = '\0';
    if (ppc_air_plan_format(plan, pl, sizeof(pl)) < 0) {
        snprintf(why, whylen, "the channel plan cannot be used");
        return -1;
    }
    if (pipe2(to, O_CLOEXEC) != 0) {
        snprintf(why, whylen, "no pipe for the tuner");
        return -1;
    }
    if (pipe2(from, O_CLOEXEC) != 0) {
        close(to[0]);
        close(to[1]);
        snprintf(why, whylen, "no pipe for the tuner");
        return -1;
    }
    pid = fork();
    if (pid < 0) {
        close(to[0]);
        close(to[1]);
        close(from[0]);
        close(from[1]);
        snprintf(why, whylen, "the tuner could not be started");
        return -1;
    }
    if (pid == 0) {
        int null = open("/dev/null", O_WRONLY | O_CLOEXEC);

        if (dup2(to[0], STDIN_FILENO) < 0 || dup2(from[1], STDOUT_FILENO) < 0 ||
            (null >= 0 && dup2(null, STDERR_FILENO) < 0)) {
            _exit(127);
        }
        close_inherited();
        prctl(PR_SET_PDEATHSIG, SIGTERM, 0, 0, 0);
        if (getppid() != h->self_pid) {
            _exit(127);
        }
        execl("/proc/self/exe", "pos-capture", "tune", iface, pl, (char *)NULL);
        _exit(127);
    }
    close(to[0]);
    close(from[1]);
    h->tune_pid = pid;
    h->tune_w = to[1];
    h->tune_r = from[0];
    h->tune_len = 0;
    fcntl(h->tune_r, F_SETFL, fcntl(h->tune_r, F_GETFL) | O_NONBLOCK);
    until = mono_ms() + TUNER_READY_MS;
    for (;;) {
        struct pollfd p = { h->tune_r, POLLIN, 0 };
        uint64_t now = mono_ms();
        char *nl;
        ssize_t n;

        if (now >= until) {
            snprintf(why, whylen, "the tuner did not get ready");
            break;
        }
        if (poll(&p, 1, (int)(until - now)) <= 0) {
            continue;
        }
        n = read(h->tune_r, h->tune_buf + h->tune_len, sizeof(h->tune_buf) - 1 - h->tune_len);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
            continue;
        }
        if (n <= 0) {
            snprintf(why, whylen, "the tuner ended before it was ready");
            break;
        }
        h->tune_len += (size_t)n;
        h->tune_buf[h->tune_len] = '\0';
        nl = strchr(h->tune_buf, '\n');
        if (!nl) {
            if (h->tune_len + 1 >= sizeof(h->tune_buf)) {
                snprintf(why, whylen, "the tuner said something unreadable");
                break;
            }
            continue;
        }
        *nl = '\0';
        if (strncmp(h->tune_buf, "ready ", 6) == 0 && ppc_iface_ok(h->tune_buf + 6)) {
            size_t used = (size_t)(nl - h->tune_buf) + 1;

            snprintf(ifname, ifn, "%.15s", h->tune_buf + 6);
            memmove(h->tune_buf, nl + 1, h->tune_len - used);
            h->tune_len -= used;
            h->tune_buf[h->tune_len] = '\0';
            return 0;
        }
        if (strncmp(h->tune_buf, "err ", 4) == 0) {
            const char *text = strchr(h->tune_buf + 4, ' ');

            snprintf(why, whylen, "%s", text ? text + 1 : "the tuner failed");
            break;
        }
        snprintf(why, whylen, "the tuner said something unreadable");
        break;
    }
    tuner_stop(h);
    /* Rule 27: a capture refused changes nothing. A tuner that was late
     * may still be setting up as root; the end of its input makes it put
     * the adapter back and end, which is waited for (bounded) before the
     * refusal is told, so a START right after finds the adapter as it was. */
    until = mono_ms() + TUNER_REAP_MS;
    for (;;) {
        struct pollfd p = { h->tune_r, POLLIN, 0 };
        uint64_t now = mono_ms();
        char junk[128];
        ssize_t n;

        if (now >= until || poll(&p, 1, (int)(until - now)) < 0) {
            break;
        }
        n = read(h->tune_r, junk, sizeof(junk));
        if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN)) {
            break; /* its output closed: it has ended */
        }
    }
    close(h->tune_r);
    h->tune_r = -1;
    if (waitpid(pid, NULL, WNOHANG) == pid) {
        h->tune_pid = 0;
    }
    return -1;
}

/* An AIR frame's event, as the evidence history keeps it (rule 29). */
static void on_air_said(void *ctx, const struct ppc_air_said *s)
{
    struct helper *h = ctx;
    struct ppc_ev_obs o;

    if (h->ev_ready && ppc_evid_from_air(s, h->ev_lead_ms, &o)) {
        ppc_evid_note(&h->ev, &o);
    }
}

/* ---- the interface ------------------------------------------------------------------- */

/* 1 carrier, 0 none (or the interface is down: the kernel answers EINVAL),
 * -1 the interface is gone. A sysfs read: no socket, no privilege. */
static int carrier(const char *iface)
{
    char path[96];
    char buf[8] = "";
    int fd;
    ssize_t n;

    snprintf(path, sizeof(path), "/sys/class/net/%s/carrier", iface);
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        return 0;
    }
    return buf[0] == '1';
}

static uint32_t link_speed(const char *iface)
{
    char path[96];
    FILE *f;
    long v = 0;

    snprintf(path, sizeof(path), "/sys/class/net/%s/speed", iface);
    f = fopen(path, "re");
    if (!f) {
        return 0;
    }
    if (fscanf(f, "%ld", &v) != 1 || v < 0 || v > 400000) {
        v = 0;
    }
    fclose(f);
    return (uint32_t)v;
}

/* Whether a plain interface name is a Wi-Fi interface: the kernel gives
 * one a `wireless` directory (DOCUMENTED, sysfs-class-net). */
static int iface_wireless(const char *iface)
{
    char path[96];
    struct stat sb;

    snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", iface);
    return stat(path, &sb) == 0 && S_ISDIR(sb.st_mode);
}

/* ---- capture ------------------------------------------------------------------------- */

/* Sample the wall and monotonic clocks together; report a step once. */
static void clock_check(struct helper *h)
{
    uint64_t wall = h->src.ops && h->src.ops->wall_ns ? h->src.ops->wall_ns(&h->src) : clock_ns(CLOCK_REALTIME);

    if (ppc_timebase_sample(&h->tb, wall, clock_ns(CLOCK_MONOTONIC))) {
        LOG_INFO("capture: clock-step of %lld s corrected", (long long)(h->tb.last_step_ns / 1000000000LL));
        rcd_note(h, PPC_RJN_CLOCK_STEP, h->tb.last_step_ns / 1000000LL);
        say_note(h, "clock-step", h->tb.last_step_ns > 0 ? "forward" : "back");
        say_state(h); /* clock_set may have changed */
    }
}

/* A packet's place on the capture's clock. A live interface and the
 * generator stamp by this machine's clock as frames arrive, so a step of it
 * is handled for them (audit H3); a replayed file's stamps are its own. */
static uint64_t pkt_rel(struct helper *h, uint64_t ts_ns)
{
    if (h->src.live || (h->src.ops && h->src.ops->wall_ns)) {
        return ppc_timebase_pkt(&h->tb, ts_ns, h->disp_mono_ns);
    }
    return ppc_timebase_rel(&h->tb, ts_ns);
}

static void count_signals(struct helper *h, uint16_t bits)
{
    int i;

    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        if (bits & (1u << i)) {
            h->st.signals[i]++;
        }
    }
}

/* A SYN or a DNS query that waited too long: the finding goes on the packet
 * it was, if the buffer still holds it, and is counted either way. */
static void on_late_signal(void *ctx, uint32_t seq, uint16_t bit)
{
    struct helper *h = ctx;

    count_signals(h, bit);
    if (ppc_store_mark(&h->store, seq, bit) == 0 &&
        (h->view.f.signals || (ppc_expr_needs(&h->view.f.expr) & PPC_EXPR_NEEDS_FINDING))) {
        h->view_stale = 1;
    }
}

/* A session record, as written beside a saved capture or read back (R5). */
static char rec_buf[PPC_REPORT_MAX]; /* (tentative: defined with the record, below) */

/* LIVE TO WIRESHARK: what waits for the pipe. */
static struct ppc_live live_q;

/* MIRROR: the packets seen lately. One helper captures once. */
static struct ppc_mirror mirror_seen;

/* The diagnosis's figures, with what the mirror gave twice. */
static void diag_now(const struct helper *h, struct ppc_diag *d)
{
    ppc_signals_diag(&h->sig, d);
    d->copies = h->mirror ? mirror_seen.copies : 0;
}

/* The DNS and TCP diagnosis (M11.1). A snapshot: when the shell has not
 * read what went before, it waits for the next turn. */
static int say_diag(struct helper *h, int snapshot)
{
    char line[PPC_LINE_MAX];
    struct ppc_diag d;

    if (!h->sig_ready) {
        return 0;
    }
    diag_now(h, &d);
    return out_line(h, line, ppc_evt_format_diag(line, sizeof(line), &d), snapshot);
}

/* The network intelligence's totals (M12.1). A snapshot like the diagnosis. */
static int say_net(struct helper *h, int snapshot)
{
    char line[PPC_LINE_MAX];
    struct ppc_net_totals t;

    if (!h->net_ready) {
        return 0;
    }
    ppc_net_totals(&h->net, &t);
    return out_line(h, line, ppc_evt_format_net(line, sizeof(line), &t), snapshot);
}

/* PORT's totals (protocol 11). A snapshot like the network's. */
static int say_port(struct helper *h, int snapshot)
{
    char line[PPC_LINE_MAX];
    struct ppc_port_totals t;

    if (!h->port) {
        return 0;
    }
    ppc_port_totals(h->port, &t);
    return out_line(h, line, ppc_evt_format_port(line, sizeof(line), &t), snapshot);
}

/* PORT's identity (protocol 11), queued whole, only when it changed
 * since it was last said (or force: after START and an answer). */
static void say_port_id(struct helper *h, int force)
{
    char line[PPC_LINE_MAX];
    struct ppc_evt_port_id id;
    uint32_t gen;

    if (!h->port) {
        return;
    }
    gen = ppc_port_identity(h->port, &id);
    if (!force && gen == h->port_gen) {
        return;
    }
    h->port_gen = gen;
    out_line(h, line, ppc_evt_format_port_id(line, sizeof(line), &id), 0);
}

/* FLOW's clock, as the records' rel_ns: now while the capture runs, never
 * before its newest frame; a replayed file has no clock but its frames', so
 * its time stands where the newest frame put it (as ev_now's does); a
 * stopped capture's stands where it stopped. */
static uint64_t flow_now_ns(struct helper *h)
{
    uint64_t wall;
    uint64_t rel;

    if (!h->tb.started || !h->src_open || (h->state != PPC_STATE_CAPTURING && h->state != PPC_STATE_HOLD)) {
        return h->flow_tick_ns > h->flow_last_ns ? h->flow_tick_ns : h->flow_last_ns;
    }
    if (!h->src.live && !h->src.ops->wall_ns) {
        return h->flow_last_ns;
    }
    wall = h->src.ops->wall_ns ? h->src.ops->wall_ns(&h->src) : clock_ns(CLOCK_REALTIME);
    rel = ppc_timebase_rel(&h->tb, wall);
    return rel > h->flow_last_ns ? rel : h->flow_last_ns;
}

/* FLOW's second boundary: rates, the series, idle ends. Its time never goes
 * back. */
static void flow_tick(struct helper *h)
{
    uint64_t now;

    if (!h->flow || !h->tb.started) {
        return;
    }
    now = flow_now_ns(h);
    if (now < h->flow_tick_ns) {
        now = h->flow_tick_ns;
    }
    h->flow_tick_ns = now;
    ppc_flow_tick(h->flow, now);
}

/* A replayed file (a reopened capture, a recording's stretch) has no clock
 * but its frames', and is read far faster than it was captured: the wall
 * clock's second would take many of its seconds at once, and a rate or a
 * peak would be bytes of several seconds as one. Its seconds are its
 * frames': each boundary a frame passes is told before the frame goes in.
 * A live source, or one with a clock of its own, keeps the wall clock's. */
static int flow_frames_clock(const struct helper *h)
{
    return h->src_open && !h->src.live && !h->src.ops->wall_ns;
}

/* Seconds a quiet stretch is told one by one: past them every window and
 * series is empty and nothing more changes; the rest is one jump. */
#define FLOW_CATCHUP_S 300u
#define FLOW_SECOND_NS 1000000000ull
_Static_assert(FLOW_CATCHUP_S > PPC_FLOW_IDLE_S && FLOW_CATCHUP_S > PPC_FLOW_SERIES_N && FLOW_CATCHUP_S > 10u,
               "a quiet stretch is told long enough to end idle flows and empty the series");

static void flow_follow_frame(struct helper *h, uint64_t rel_ns)
{
    uint32_t n = 0;

    if (h->flow_next_ns == 0) {
        h->flow_next_ns = FLOW_SECOND_NS;
    }
    while (rel_ns >= h->flow_next_ns) {
        if (n++ == FLOW_CATCHUP_S) {
            /* to the start of the frame's own second, told once */
            h->flow_next_ns = rel_ns - rel_ns % FLOW_SECOND_NS;
        }
        if (h->flow_next_ns > h->flow_tick_ns) {
            h->flow_tick_ns = h->flow_next_ns;
        }
        ppc_flow_tick(h->flow, h->flow_tick_ns);
        h->flow_next_ns += FLOW_SECOND_NS;
    }
}

/* FLOW's totals (protocol 12). A snapshot like PORT's. */
static int say_flow(struct helper *h, int snapshot)
{
    char line[PPC_LINE_MAX];
    struct ppc_flow_totals t;

    if (!h->flow) {
        return 0;
    }
    ppc_flow_totals(h->flow, &t);
    return out_line(h, line, ppc_evt_format_flow_totals(line, sizeof(line), &t), snapshot);
}

/* All of them once a second, as one snapshot: two snapshots in a turn
 * would have the second dropped as unread behind the first. */
static int say_figures(struct helper *h)
{
    char line[5 * PPC_LINE_MAX];
    struct ppc_diag d;
    struct ppc_net_totals t;
    int len = 0;
    int k;

    if (h->sig_ready) {
        diag_now(h, &d);
        k = ppc_evt_format_diag(line, PPC_LINE_MAX, &d);
        len = k > 0 ? k : 0;
    }
    if (h->net_ready) {
        ppc_net_totals(&h->net, &t);
        k = ppc_evt_format_net(line + len, PPC_LINE_MAX, &t);
        len += k > 0 ? k : 0;
    }
    if (h->port) {
        struct ppc_port_totals pt;

        ppc_port_totals(h->port, &pt);
        k = ppc_evt_format_port(line + len, PPC_LINE_MAX, &pt);
        len += k > 0 ? k : 0;
    }
    if (h->flow) {
        struct ppc_flow_totals ft;

        ppc_flow_totals(h->flow, &ft);
        k = ppc_evt_format_flow_totals(line + len, PPC_LINE_MAX, &ft);
        len += k > 0 ? k : 0;
    }
    if (h->rcd) {
        k = rec_line(h, line + len, PPC_LINE_MAX);
        len += k > 0 ? k : 0;
    }
    if (h->air_ready && len == 0) {
        struct ppc_air_totals at;

        air_stays(h);
        ppc_air_totals(&h->airt, &at);
        k = ppc_evt_format_air(line, PPC_LINE_MAX, &at);
        len = k > 0 ? k : 0;
    }
    return len ? out_line(h, line, len, 1) : 0;
}

/* The AIR totals (protocol 8), as a snapshot or queued. */
static int say_air(struct helper *h, int snapshot)
{
    char line[PPC_LINE_MAX];
    struct ppc_air_totals t;

    if (!h->air_ready) {
        return 0;
    }
    ppc_air_totals(&h->airt, &t);
    return out_line(h, line, ppc_evt_format_air(line, sizeof(line), &t), snapshot);
}

/* The view as it is now. A finding added to a packet the view had already
 * passed (above) makes a view that filters on findings rebuild itself. */
static void view_refresh(struct helper *h)
{
    if (!h->view_ready) {
        return;
    }
    h->view.ctx.flow = h->flow; /* the expression's `flow <id>` (protocol 13): the table as it is now */
    if (h->view_stale) {
        struct ppc_filter f = h->view.f;

        h->view_stale = 0;
        ppc_view_set(&h->view, &h->store, h->view.id, h->view.sort, &f);
    }
    ppc_view_update(&h->view, &h->store);
}

/* ---- marks and their evidence (N1.0) ---------------------------------------------------- */

/* The session's clock for the evidence history: milliseconds since START.
 * Before the first packet a live capture counts on the monotonic clock;
 * from the first packet on, on the clock the packets' relative times are
 * told by (step-corrected), so a mark and a packet compare. A replayed file
 * has no clock but its frames': time stands where the newest frame put it.
 * A stopped capture's clock stands still. */
static uint32_t ev_now(struct helper *h)
{
    uint64_t wall;

    if (!h->src_open || (h->state != PPC_STATE_CAPTURING && h->state != PPC_STATE_HOLD)) {
        return h->ev_last_ms;
    }
    if (!h->tb.started) {
        return h->src.live ? (uint32_t)(mono_ms() - h->start_ms) : 0;
    }
    if (!h->src.live && !h->src.ops->wall_ns) {
        return h->ev_last_ms;
    }
    wall = h->src.ops->wall_ns ? h->src.ops->wall_ns(&h->src) : clock_ns(CLOCK_REALTIME);
    return h->ev_lead_ms + (uint32_t)(ppc_timebase_rel(&h->tb, wall) / 1000000u);
}

/* Tell the history the time and what the capture is doing: watching, on
 * HOLD, or counting without judging. Returns the time, which never goes
 * back. */
static uint32_t ev_tick(struct helper *h)
{
    uint32_t t = ev_now(h);

    if (t < h->ev_last_ms) {
        t = h->ev_last_ms;
    }
    h->ev_last_ms = t;
    if (h->ev_ready && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD)) {
        ppc_evid_tick(&h->ev, t, h->state == PPC_STATE_HOLD ? PPC_EVS_HELD : h->shed ? PPC_EVS_SHED : PPC_EVS_WATCHED);
    }
    if (h->in_ready && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD)) {
        ppc_intel_tick(&h->intl, t, h->state == PPC_STATE_HOLD ? PPC_EVS_HELD : h->shed ? PPC_EVS_SHED : PPC_EVS_WATCHED);
    }
    return t;
}

/* Read the source's drop counters, and tell the history whether that could
 * be done (N1.0): every reading, wherever it is made - the periodic one, at
 * a MARK, for an answer to `evid`, at STOP - so that what was lost is
 * placed by the readings that actually happened. 1 when read. */
static int read_drops(struct helper *h)
{
    uint64_t kd = 0;
    uint64_t ifd = 0;
    int ok = h->src_open && h->src.ops->stats && h->src.ops->stats(&h->src, &kd, &ifd) == 0;

#if POS_CAPTURE_TEST_HOOKS
    if (ok && h->test_fail) {
        uint64_t el = mono_ms() - h->start_ms;

        if (el >= h->test_fail_from_ms && (h->test_fail_to_ms == 0 || el < h->test_fail_to_ms)) {
            ok = 0;
        } else if (h->test_fail_to_ms && el >= h->test_fail_to_ms) {
            kd += h->test_fail_lost;
        }
    }
#endif
    if (ok) {
        h->st.kdrop = kd;
        h->st.ifdrop = ifd;
        /* Frames the kernel or the interface dropped passed unseen: FLOW,
         * and every question waiting for its answer (audit M13). A reply
         * this unit itself lost must not become "not answered": the DNS
         * queries, SYNs, DHCP requests and ARP requests waiting now are not
         * judged, as on HOLD and when shedding. */
        if (kd + ifd > h->flow_drops && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD)) {
            if (h->flow) {
                ppc_flow_blind(h->flow);
            }
            if (h->sig_ready) {
                ppc_signals_blind(&h->sig);
            }
            if (h->net_ready) {
                ppc_net_blind(&h->net);
            }
        }
        h->flow_drops = kd + ifd;
    }
    if ((h->ev_ready || h->in_ready) && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD)) {
        uint32_t t = ev_tick(h);

        if (h->ev_ready) {
            ppc_evid_counters(&h->ev, t, ok, h->st.kdrop + h->st.ifdrop);
        }
        if (h->in_ready) {
            ppc_intel_counters(&h->intl, t, ok, h->st.kdrop + h->st.ifdrop);
        }
    }
    return ok;
}

/* What the network intelligence says of an ARP or DHCP frame, as it says
 * it: an observation, when the frame is one. */
static void on_said(void *ctx, const struct ppc_net_said *s)
{
    struct helper *h = ctx;
    struct ppc_ev_obs o;

    if (h->ev_ready && ppc_evid_from_net(s, h->ev_lead_ms, h->self_known ? h->self_mac : NULL, &o)) {
        ppc_evid_note(&h->ev, &o);
        if (h->in_ready) {
            ppc_intel_note(&h->intl, &o);
        }
    }
}

/* ---- RECORDER (protocol 14; docs/apps/packetshark/RECORDER.md; ADR-016 amendment 10) ------ *
 *
 * `start ... rec`: an ordinary HEADERS capture whose stored packets also go
 * to the card as they come. The recorder (ppc_rec.h) decides what is
 * written; the writer, a process of its own started before the privilege
 * drop (capture_rec.h), writes it; between them is a queue in memory that
 * never blocks, so nothing here waits for the card. The history
 * (ppc_hist.h) is fed each journal record as it is made.
 *
 * The recorder is told every second of the session's clock at its edge:
 * by the first frame after it, before that one is counted, or by the loop
 * when nothing comes. It ends with the capture, whatever ends that; a
 * budget or a card that is full ends the capture (PPC_REASON_STORAGE).
 * What is left to do then - the last file closed, synced and named, the
 * journal's last records - goes on in the loop beside everything a stopped
 * capture answers (phase `ending`, then `done` or `failed`).
 *
 * The recording's folder is never named in the log (rule 12). */

/* A recording opened: its history alone, or a stretch of its packets too. */
enum hread { HREAD_NONE = 0, HREAD_OPEN, HREAD_WINDOW };

static void hread_status(struct helper *h, struct ppc_evt_rec *r);
static int rcd_as_written(struct helper *h);
static int hread_load(struct helper *h);
static void say_rec_info(struct helper *h);
static void say_rec_window(struct helper *h);

/* Whether the capture is being recorded now. */
static int recording(const struct helper *h)
{
    return h->rcd != NULL && h->rcw != NULL && h->rcd_phase == PPC_RECP_ON && h->state != PPC_STATE_IDLE;
}

/* The `rec` line as it stands; its length, or -1. */
static int rec_line(struct helper *h, char *line, size_t n)
{
    struct ppc_evt_rec r;

    if (h->hread) {
        hread_status(h, &r);
    } else {
        ppc_rec_status(h->rcd, &r);
        if (h->rcd_card_failed) {
            uint8_t why = r.why;

            hread_status(h, &r); /* what the card has of it, and not what was sent there */
            r.why = why;
        }
        if (h->rcw) {
            uint32_t waiting = 0;

            capture_rec_queue(h->rcw, &waiting, NULL, NULL);
            r.behind = waiting >= CAPTURE_REC_QUEUE ? 1000u : (uint32_t)((uint64_t)waiting * 1000u / CAPTURE_REC_QUEUE);
        }
    }
    r.phase = h->rcd_phase;
    snprintf(r.name, sizeof(r.name), "%s", h->rcd_name);
    return ppc_evt_format_rec(line, n, &r);
}

static void say_rec(struct helper *h)
{
    char line[PPC_LINE_MAX];

    out_line(h, line, rec_line(h, line, sizeof(line)), 0);
}

/* What the recorder is told at t_ms. */
static void rcd_now(struct helper *h, uint32_t t_ms, struct ppc_rec_now *now, struct ppc_rec_card *card)
{
    memset(now, 0, sizeof(*now));
    memset(card, 0, sizeof(*card));
    now->t_ms = t_ms;
    now->lead_ms = h->ev_lead_set ? h->ev_lead_ms : 0;
    now->st = &h->st;
    now->losses_known = !h->ev.failing;
    now->net = h->net_ready ? &h->net : NULL;
    now->port = h->port;
    now->flow = h->flow;
    if (h->rcw) {
        uint32_t waiting = 0;

        capture_rec_card(h->rcw, card);
        capture_rec_queue(h->rcw, &waiting, NULL, NULL);
        card->pending_bytes = waiting; /* queued, not on the card yet: the reserve counts it (audit M1) */
        if (!card->failed && capture_rec_done(h->rcw) != 0) {
            card->failed = PPC_REC_END_IO; /* the writer left without being told to */
        }
        now->card = card;
    }
}

/* The session's clock has come to t_ms: the recorder is told once a second,
 * at the second's edge. */
static void rcd_second(struct helper *h, uint32_t t_ms)
{
    struct ppc_rec_now now;
    struct ppc_rec_card card;

    if (!recording(h) || t_ms / 1000u <= h->rcd_sec) {
        return;
    }
    h->rcd_sec = t_ms / 1000u;
    rcd_now(h, h->rcd_sec * 1000u, &now, &card);
    (void)ppc_rec_tick(h->rcd, &now); /* whether it has to end: rcd_over(), outside the source */
    ppc_hist_now(h->hist, now.t_ms);
}

/* Something that happened to the recording itself, now. */
static void rcd_note(struct helper *h, enum ppc_rj_note note, int64_t value)
{
    if (recording(h)) {
        ppc_rec_note(h->rcd, note, h->ev_last_ms, value);
    }
}

/* Whether the recording has to end, for its time, its budget or the card:
 * then the capture does. Never from within the source's dispatch. */
static int rcd_over(struct helper *h)
{
    unsigned why = recording(h) ? ppc_rec_ending(h->rcd) : PPC_REC_END_NONE;

    if (why == PPC_REC_END_NONE) {
        return 0;
    }
    stop_capture(h, why == PPC_REC_END_LIMIT ? PPC_REASON_LIMIT : PPC_REASON_STORAGE, ppc_rec_end_name(why));
    return 1;
}

/* The writer's pipes, and whether an ending recording has ended. Never
 * blocks. */
static void rcd_turn(struct helper *h)
{
    uint32_t high = 0;
    uint64_t refused = 0;
    int done;

    if (!h->rcw) {
        return;
    }
    capture_rec_pump(h->rcw);
    done = capture_rec_done(h->rcw);
    if (h->rcd_phase != PPC_RECP_ENDING || done == 0) {
        return;
    }
    capture_rec_queue(h->rcw, NULL, &high, &refused);
    capture_rec_free(h->rcw);
    h->rcw = NULL;
    /* A card that failed has less than it was sent: from here on the line
     * and the history are of what it has. All of it, when what failed cost
     * nothing (a journal that came to its end: NO ROOM). */
    h->rcd_phase = done > 0 || rcd_as_written(h) ? PPC_RECP_DONE : PPC_RECP_FAILED;
    LOG_INFO("capture: recording %s, queue at most %u B, refused %llu",
             h->rcd_phase == PPC_RECP_DONE ? "whole on the card" : "not all on the card", (unsigned)high,
             (unsigned long long)refused);
    say_rec(h);
    say_rec_info(h); /* what the history could not keep, its losses: as when it is opened */
}

/* The capture stops, and the recording with it. Called while the capture's
 * clock still runs. */
static void rcd_stop(struct helper *h, enum ppc_reason why)
{
    struct ppc_rec_now now;
    struct ppc_rec_card card;
    struct ppc_evt_rec r;
    enum ppc_rec_end end;

    if (!recording(h)) {
        return;
    }
    switch (why) {
    case PPC_REASON_USER:
        end = PPC_REC_END_USER;
        break;
    case PPC_REASON_LIMIT:
        end = PPC_REC_END_LIMIT;
        break;
    case PPC_REASON_LINK:
        end = PPC_REC_END_LINK;
        break;
    case PPC_REASON_STORAGE:
        end = (enum ppc_rec_end)ppc_rec_ending(h->rcd);
        break;
    case PPC_REASON_NONE: /* no stop: the helper is leaving */
        end = PPC_REC_END_LEFT;
        break;
    default:
        end = PPC_REC_END_SOURCE;
        break;
    }
    rcd_now(h, ev_tick(h), &now, &card);
    ppc_rec_end(h->rcd, &now, end);
    ppc_hist_now(h->hist, now.t_ms);
    h->rcd_phase = PPC_RECP_ENDING;
    capture_rec_finish(h->rcw); /* no more comes: it closes, names, says the end, and leaves */
    ppc_rec_status(h->rcd, &r);
    LOG_INFO("capture: recording ended (%s) files=%u removed=%u written=%llu unwritten=%llu", ppc_rec_end_name(r.why),
             (unsigned)r.segs, (unsigned)r.segs_gone, (unsigned long long)r.packets_written,
             (unsigned long long)r.packets_unwritten);
    say_rec(h);
    rcd_turn(h);
}

/* Wait at most ms for the writer's pipes to have something. */
static void rcd_wait(struct helper *h, int ms)
{
    struct pollfd p[2];
    int want = 0;

    p[1].fd = -1;
    p[0].fd = capture_rec_fd(h->rcw, &p[1].fd, &want);
    p[0].events = POLLIN;
    p[1].events = POLLOUT;
    p[0].revents = p[1].revents = 0;
    poll(p, want ? 2 : 1, ms);
}

/* The helper is leaving (PacketShark left, the shell gone, a signal): what
 * the recording still has to say goes to the writer if that takes no
 * longer than REC_LEAVE_MS. The writer closes what it has either way, and
 * finishes alone. */
static void rcd_leave(struct helper *h)
{
    uint64_t t0 = real_ns(CLOCK_MONOTONIC) / 1000000u;
    int out = -1;

    if (recording(h)) {
        read_drops(h);
        rcd_stop(h, PPC_REASON_NONE);
    }
    while (h->rcw && real_ns(CLOCK_MONOTONIC) / 1000000u - t0 < REC_LEAVE_MS) {
        capture_rec_fd(h->rcw, &out, NULL);
        if (out < 0) {
            break; /* it has all of it */
        }
        rcd_wait(h, 10);
        capture_rec_pump(h->rcw);
    }
    capture_rec_free(h->rcw);
    h->rcw = NULL;
}

/* First of a START: the recording's folder and its writer. 0, or -1 when it
 * is refused (said why), and nothing is left. */
static int rcd_prepare(struct helper *h)
{
    char dirbuf[POCKETOS_PATH_MAX];
    const char *why = "io";
    char text[96] = "the recording could not be started";
    struct statvfs vfs;

    if (h->cap_dirfd < 0) {
        h->cap_dirfd = capture_captures_dir(ppc_captures_dir(dirbuf, sizeof(dirbuf)));
    }
    if (h->cap_dirfd < 0) {
        say_error(h, "nodir", "the captures folder cannot be used");
        return -1;
    }
#if POS_CAPTURE_TEST_HOOKS
    {
        /* POS_CAPTURE_TEST_REC_FAULT=<step>,<nth>,<errno>: the writer's nth
         * step of a kind (capture_rec.h) fails, and every later one */
        const char *t = getenv("POS_CAPTURE_TEST_REC_FAULT");
        static char step[24];
        struct capture_rec_fault f;

        memset(&f, 0, sizeof(f));
        if (t && sscanf(t, "%23[a-z-],%u,%d", step, &f.nth, &f.err) == 3) {
            f.what = step;
            f.half = 1;
            f.stays = 1;
            capture_rec_test_fault(&f);
        }
    }
#endif
    if (fstatvfs(h->cap_dirfd, &vfs) == 0 && (uint64_t)vfs.f_bavail * vfs.f_frsize < REC_START_FREE) {
        say_error(h, "nospace", "not enough room on the card for a recording");
        return -1;
    }
    h->rcw = capture_rec_start(h->cap_dirfd, h->rcd_name, &why, text, sizeof(text));
    if (!h->rcw) {
        h->rcd_name[0] = '\0';
        LOG_WARN("capture: no recording (%s)", why);
        say_error(h, why, text);
        return -1;
    }
    return 0;
}

/* A START refused, after the folder was made or before. Nothing was
 * recorded, so the writer ends and its folder goes (capture_rec_free). */
static void rcd_undo(struct helper *h)
{
    capture_rec_free(h->rcw);
    h->rcw = NULL;
    ppc_rec_free(h->rcd);
    h->rcd = NULL;
    ppc_hist_free(h->hist);
    h->hist = NULL;
}

/* In the test-hooks build, POS_CAPTURE_TEST_REC_BEHIND=<from>,<to>: from
 * that ms of the session to that one the queue takes no packet, as with a
 * card that stands still. */
static int rcd_refuses(const struct helper *h)
{
#if POS_CAPTURE_TEST_HOOKS
    const char *t = getenv("POS_CAPTURE_TEST_REC_BEHIND");
    char *end = NULL;
    uint32_t from = t ? (uint32_t)strtoul(t, &end, 10) : 0;

    return t && end && *end == ',' && h->ev_last_ms >= from && h->ev_last_ms < (uint32_t)strtoul(end + 1, NULL, 10);
#else
    (void)h;
    return 0;
#endif
}

/* The recorder's sink: the writer's queue, and whether that has room. Once
 * it refused a packet the queue takes none until it is half empty, so one
 * gap is a long one and not a thousand short ones. */
static struct ppc_rec_sink rcd_queue;
static int rcd_behind;

static int rcd_room(void *ctx, uint32_t len)
{
    struct helper *h = ctx;
    uint32_t waiting = 0;

    if (rcd_refuses(h)) {
        return 0;
    }
    capture_rec_queue(h->rcw, &waiting, NULL, NULL);
    if (rcd_behind && waiting > CAPTURE_REC_QUEUE / 2u) {
        return 0;
    }
    /* 256: more than the queue adds to a file's begin and its first piece,
     * the journal's record with them */
    rcd_behind = (uint64_t)waiting + len + 256u + CAPTURE_REC_ROOM > CAPTURE_REC_QUEUE;
    return !rcd_behind;
}

static int rcd_file(void *ctx, uint32_t n)
{
    (void)ctx;
    return rcd_queue.open(rcd_queue.ctx, n);
}

static int rcd_data(void *ctx, const uint8_t *p, uint32_t len)
{
    rcd_behind = rcd_refuses(ctx) || rcd_queue.data(rcd_queue.ctx, p, len) != 0;
    return rcd_behind ? -1 : 0;
}

static int rcd_close(void *ctx, uint32_t n, const uint8_t *p, uint32_t len)
{
    (void)ctx;
    return rcd_queue.close(rcd_queue.ctx, n, p, len);
}

static int rcd_drop(void *ctx, uint32_t n)
{
    (void)ctx;
    return rcd_queue.drop(rcd_queue.ctx, n);
}

static int rcd_journal(void *ctx, const uint8_t *p, uint32_t len)
{
    (void)ctx;
    return rcd_queue.journal(rcd_queue.ctx, p, len);
}

/* The capture has begun: the recorder too, its journal's first record the
 * session's. 0, or -1. */
static int rcd_begin(struct helper *h, const struct ppc_cmd *c)
{
    struct ppc_rec_sink sink = { h, rcd_room, rcd_file, rcd_data, rcd_close, rcd_drop, rcd_journal };
    struct ppc_rec_cfg cfg;
    struct ppc_rj_session s;
    char os[64];
    char appl[80];

    memset(&rcd_queue, 0, sizeof(rcd_queue));
    rcd_behind = 0;
    capture_rec_sink(h->rcw, &rcd_queue);
    memset(&cfg, 0, sizeof(cfg));
    cfg.limit_s = c->limit_s;
    cfg.budget = (uint64_t)c->rec_budget_mib << 20;
    cfg.reserve = PPC_REC_RESERVE;
    cfg.roll = c->rec_roll;
#if POS_CAPTURE_TEST_HOOKS
    {
        /* POS_CAPTURE_TEST_REC_SEG=<packets>,<bytes>,<ms>: small files;
         * POS_CAPTURE_TEST_REC_SHARE=<bytes>: what they may take together */
        const char *t = getenv("POS_CAPTURE_TEST_REC_SEG");
        unsigned long v[3] = { 0, 0, 0 };

        if (t && sscanf(t, "%lu,%lu,%lu", &v[0], &v[1], &v[2]) == 3) {
            cfg.seg_packets = (uint32_t)v[0];
            cfg.seg_bytes = v[1];
            cfg.seg_ms = (uint32_t)v[2];
        }
        t = getenv("POS_CAPTURE_TEST_REC_SHARE");
        if (t && *t) {
            cfg.budget = PPC_REC_JOURNAL_MAX + strtoull(t, NULL, 10);
        }
    }
#endif
    memset(&s, 0, sizeof(s));
    s.start_wall_ns = h->start_wall_s ? clock_ns(CLOCK_REALTIME) : 0;
    s.proto = PPC_PROTO_VERSION;
    s.cfilter = (uint8_t)h->cfilter;
    s.live = h->src.live != 0;
    s.wireless = h->wireless != 0;
    s.mirror = h->mirror != 0;
    snprintf(s.iface, sizeof(s.iface), "%s", h->src.live && ppc_iface_ok(h->iface) ? h->iface : "");
    snprintf(s.version, sizeof(s.version), "%s", pocketlog_version());
    snprintf(os, sizeof(os), "Doors %s", pocketlog_version());
    snprintf(appl, sizeof(appl), "PacketShark %s (protocol %d)", pocketlog_version(), PPC_PROTO_VERSION);
    h->rcd_phase = PPC_RECP_ON;
    h->rcd_sec = 0;
    return ppc_rec_begin(h->rcd, &cfg, &sink, h->hist, &s, h->rcd_name, &h->st, os, appl);
}

/* A DNS message inside a TCP connection: evidence as one over UDP is. */
static void sig_dns(void *ctx, const struct ppc_record *m, unsigned diag, uint32_t rtt_us)
{
    struct helper *h = ctx;
    struct ppc_ev_obs o;

    if (h->ev_ready && ppc_evid_from_dns(m, diag, rtt_us, h->dns_to_self, h->ev_lead_ms, h->store.last_seq + 1u, &o)) {
        ppc_evid_note(&h->ev, &o);
        if (h->in_ready) {
            ppc_intel_note(&h->intl, &o);
        }
    }
}

static void on_frame(void *ctx, const struct ppc_frame *f)
{
    struct helper *h = ctx;
    struct ppc_record r;
    uint32_t pay;
    uint32_t t_ms = 0;
    int copy;

    if (h->state != PPC_STATE_CAPTURING) {
        /* HOLD (and SAVING): drained from the kernel, counted, not decoded
         * or kept (ARCHITECTURE §4.4). */
        ppc_stats_held(&h->st, f->wire_len);
        if (h->live_fd >= 0) {
            ppc_live_held(&live_q);
        }
        return;
    }
    /* A stamp more than a second from where the wall clock was when this
     * batch began may mean the clock stepped inside the batch: resample
     * before the stamp is used (once per batch; a resample that finds no
     * step changes nothing). */
    if (h->tb.have_offset && h->checked_mono_ns != h->disp_mono_ns) {
        int64_t d = (int64_t)f->ts_ns - ((int64_t)h->disp_mono_ns + h->tb.offset_ns);

        if (d > PPC_STEP_NS || d < -PPC_STEP_NS) {
            h->checked_mono_ns = h->disp_mono_ns;
            clock_check(h);
        }
    }
    if (h->air) {
        struct ppc_air_frame af;
        uint32_t keep;

        /* Decoding pseudonymises the frame's stations in the copy it
         * stores (rule 24): nothing below sees a real station address. */
        ppc_air_decode(&h->airt, f->data, f->cap_len, f->wire_len, &r, &af);
        r.rel_ns = pkt_rel(h, f->ts_ns);
        if (h->ev_ready && !h->ev_lead_set) {
            h->ev_lead_set = 1;
            h->ev_lead_ms = h->src.live ? (uint32_t)(mono_ms() - h->start_ms) : 0;
        }
        if (h->ev_ready) {
            t_ms = h->ev_lead_ms + (uint32_t)(r.rel_ns / 1000000u);
            if (t_ms > h->ev_last_ms) {
                h->ev_last_ms = t_ms;
            }
        }
        if (h->shed) {
            if (h->ev_ready) {
                ppc_evid_bypass(&h->ev, t_ms);
            }
            ppc_stats_frame(&h->st, r.cls, r.wire_len, PPC_FATE_SHED);
            return;
        }
        ppc_air_account(&h->airt, &r, &af, h->store.last_seq + 1u, r.rel_ns);
        keep = h->keep == PPC_KEEP_FULL ? af.len : af.keep_headers;
        ppc_store_add(&h->store, &r, af.bytes, keep);
        ppc_stats_frame(&h->st, r.cls, r.wire_len, PPC_FATE_STORED);
        return;
    }
    pay = ppc_decode(f, &r);
    r.rel_ns = pkt_rel(h, f->ts_ns);
    if (h->ev_ready) {
        if (!h->ev_lead_set) {
            /* The first packet: where it stands on the session's clock. */
            h->ev_lead_set = 1;
            h->ev_lead_ms = h->src.live ? (uint32_t)(mono_ms() - h->start_ms) : 0;
        }
        t_ms = h->ev_lead_ms + (uint32_t)(r.rel_ns / 1000000u);
        if (t_ms > h->ev_last_ms) {
            h->ev_last_ms = t_ms;
        }
        if ((r.flags & PPC_F_OUT) && !h->self_known && f->cap_len >= 12) {
            memcpy(h->self_mac, f->data + 6, 6);
            h->self_known = 1;
            if (h->port) {
                ppc_port_set_self(h->port, h->self_mac);
            }
            if (h->flow) {
                ppc_flow_set_self(h->flow, h->self_mac);
            }
        }
    }
    /* RECORDER: a second of the recording is over before this frame, which
     * is counted in the next */
    if (h->rcd && t_ms / 1000u > h->rcd_sec) {
        rcd_second(h, t_ms);
    }
    if (h->in_ready) {
        ppc_intel_frame(&h->intl, t_ms, f->pkttype, h->shed);
    }
    if (h->shed) {
        /* Counted, not analysed: its second was not watched whole, however
         * short the burst that left it so (N1.0). */
        if (h->ev_ready) {
            ppc_evid_bypass(&h->ev, t_ms);
        }
        ppc_stats_frame(&h->st, r.cls, r.wire_len, PPC_FATE_SHED);
        if (h->live_fd >= 0) {
            ppc_live_held(&live_q);
        }
        return;
    }
    /* MIRROR (amendment 12, rule 88): the second copy of a packet is kept and
     * listed as what it is, and no analyser is given it. */
    copy = h->mirror && ppc_mirror_copy(&mirror_seen, f->data, f->cap_len, r.rel_ns);
    if (copy) {
        r.flags |= PPC_F_COPY;
    }
    if (h->sig_ready && !copy) {
        h->dns_to_self = f->pkttype == PPC_PKT_HOST;
        r.signal = ppc_signals_segment(&h->sig, &r,
                                       r.info == PPC_INFO_TCP ? ppc_tcp_payload_len(f->data, f->cap_len, pay) : 0,
                                       f->data + pay, f->cap_len > pay ? f->cap_len - pay : 0, h->store.last_seq + 1u);
        if (r.signal) {
            count_signals(h, r.signal);
        }
        if (h->ev_ready && r.info == PPC_INFO_DNS) {
            struct ppc_ev_obs o;

            if (ppc_evid_from_dns(&r, ppc_sig_diag(r.signal), h->sig.dns_last_us, f->pkttype == PPC_PKT_HOST,
                                  h->ev_lead_ms, h->store.last_seq + 1u, &o)) {
                ppc_evid_note(&h->ev, &o);
                if (h->in_ready) {
                    ppc_intel_note(&h->intl, &o);
                }
            }
        }
    }
    if (h->net_ready && !copy) {
        ppc_net_frame(&h->net, &r, f->data, f->cap_len, pay, h->store.last_seq + 1u);
    }
    if (h->port && !copy) {
        ppc_port_frame(h->port, &r, f->data, f->cap_len, pay, h->store.last_seq + 1u);
    }
    if (h->flow && !copy) {
        /* FLOW counts the frames the store keeps (its findings set above,
         * the whole frame for a DNS answer's names); a shed frame never
         * reaches it, and the shedding made its flows PARTIAL (ingest) */
        if (flow_frames_clock(h)) {
            flow_follow_frame(h, r.rel_ns);
        }
        ppc_flow_frame(h->flow, &r, f->data, f->cap_len, pay, h->store.last_seq + 1u);
        if (r.rel_ns > h->flow_last_ns) {
            h->flow_last_ns = r.rel_ns;
        }
    }
    ppc_store_add(&h->store, &r, f->data, ppc_store_len(&r, pay, f->cap_len, h->hread ? PPC_KEEP_FULL : h->keep));
    ppc_stats_frame(&h->st, r.cls, r.wire_len, PPC_FATE_STORED);
    if (h->live_fd >= 0) {
        /* and to the receiver: the bytes the buffer took, as SAVE would write them (rule 98) */
        ppc_live_packet(&live_q, ppc_timebase_wall(&h->tb, r.rel_ns), f->data, r.cap_len, r.wire_len,
                        ppc_pcapng_dir_of(r.flags));
    }
    if (recording(h)) {
        /* what the buffer took goes to the card too: the same bytes */
        ppc_rec_packet(h->rcd, &r, f->data, r.cap_len, ppc_timebase_wall(&h->tb, r.rel_ns), t_ms);
    }
}

/* ---- LIVE TO WIRESHARK (ADR-016 amendment 13; LIVE.md) ------------------------------------------- *
 *
 * `live` before `start` names a pipe that a command in an SSH session made
 * and reads. It is opened here, before the privilege drop; the confined
 * helper then only writes to it, which its filter allows of any descriptor
 * but the capture socket. It is written without waiting: what it does not
 * take stays in live_q, and what live_q has no room for is left out of the
 * stream, never out of the capture. */
#define LIVE_DRAIN_MS 5000
#define LIVE_SAY_MS 500

static void say_live(struct helper *h)
{
    char line[PPC_LINE_MAX];

    h->live_said_ms = mono_ms();
    out_line(h, line, ppc_evt_format_live(line, sizeof(line), h->live_state, live_q.sent, live_q.unsent, live_q.bytes), 0);
}

/* The pipe: a FIFO of this user's, 0600, one name, no link, with its reader
 * there (without one it does not open). -1 with why. */
static int live_open(const char *token, const char **why)
{
    char path[POCKETOS_PATH_MAX];
    struct stat sb;
    int n = snprintf(path, sizeof(path), "%s/live-%s", pocketos_runtime_dir(), token);
    int fd;

    *why = "the pipe is not there, or nobody reads it";
    if (n < 0 || (size_t)n >= sizeof(path)) {
        return -1;
    }
    fd = open(path, O_WRONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    if (fstat(fd, &sb) != 0 || !S_ISFIFO(sb.st_mode) || sb.st_uid != geteuid() || (sb.st_mode & 07777) != 0600 ||
        sb.st_nlink != 1) {
        close(fd);
        *why = "the pipe is not this command's own";
        return -1;
    }
    return fd;
}

static void live_close(struct helper *h, enum ppc_live_state st)
{
    if (h->live_fd < 0) {
        return;
    }
    close(h->live_fd);
    h->live_fd = -1;
    h->live_state = (uint8_t)st;
    say_live(h);
    LOG_INFO("capture: live: %s, %llu sent, %llu not sent", st == PPC_LIVE_DONE ? "ended" : "the receiver went away",
             (unsigned long long)live_q.sent, (unsigned long long)live_q.unsent);
    ppc_live_free(&live_q);
}

/* The stream's statistics, when the capture has stopped. */
static void live_ended(struct helper *h)
{
    struct ppc_pcapng_stats st;
    uint64_t now = wall_s_now() ? clock_ns(CLOCK_REALTIME) : 0;

    if (h->live_fd < 0 || h->live_end_ms) {
        return;
    }
    memset(&st, 0, sizeof(st));
    st.start_ns = now && h->start_wall_s ? h->start_wall_s * 1000000000u : 0;
    st.end_ns = st.start_ns ? now : 0;
    st.ifrecv = h->st.seen;
    st.have_ifrecv = 1;
    if (h->src.live && (!h->ev_ready || !h->ev.failing)) {
        st.ifdrop = h->st.ifdrop;
        st.osdrop = h->st.kdrop;
        st.have_ifdrop = st.have_osdrop = 1;
    }
    ppc_live_end(&live_q, now, &st);
    h->live_end_ms = mono_ms();
}

static void stop_capture(struct helper *h, enum ppc_reason why, const char *detail);

/* Every turn: what the pipe takes now, and how it ends. */
static void live_turn(struct helper *h)
{
    unsigned i;

    for (i = 0; h->live_fd >= 0 && i < 64; i++) {
        uint32_t n;
        const uint8_t *b = ppc_live_peek(&live_q, &n);
        ssize_t w;

        if (!b) {
            break;
        }
        w = write(h->live_fd, b, n);
        if (w > 0) {
            ppc_live_took(&live_q, (uint32_t)w);
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else if (w < 0 && errno == EAGAIN) {
            break;
        } else {
            live_close(h, PPC_LIVE_GONE);
            if (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD) {
                stop_capture(h, PPC_REASON_RECEIVER, NULL); /* rule 96 */
            }
            return;
        }
    }
    if (h->live_fd < 0) {
        return;
    }
    if (h->live_end_ms && (live_q.len == 0 || mono_ms() - h->live_end_ms >= LIVE_DRAIN_MS)) {
        live_close(h, live_q.len == 0 ? PPC_LIVE_DONE : PPC_LIVE_GONE);
    } else if (mono_ms() - h->live_said_ms >= LIVE_SAY_MS) {
        say_live(h);
    }
}

static void stop_capture(struct helper *h, enum ppc_reason why, const char *detail)
{
    if (h->src_open) {
        read_drops(h); /* the last reading, or the last that could not be made */
        /* The history's windows close where the capture stops. */
        if ((h->ev_ready || h->in_ready) && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD)) {
            uint32_t t = ev_tick(h);

            if (h->ev_ready) {
                ppc_evid_stop(&h->ev, t, wall_s_now());
            }
            if (h->in_ready) {
                ppc_intel_stop(&h->intl, t);
            }
        }
        /* FLOW: the last second counts, its boundary where the capture stops */
        if (h->flow && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD)) {
            flow_tick(h);
        }
        rcd_stop(h, why); /* a recording ends where its capture does */
        live_ended(h);
        test_clock_stop();
        ppc_source_close(&h->src);
        h->src_open = 0;
        tuner_stop(h); /* the radio goes back once nothing reads it */
        /* The filter refuses writes to the socket's number for good: keep
         * the number taken, so the save does not get it. */
        if (capture_reserve_fd(h->conf_fd) != 0) {
            LOG_WARN("capture: the source's descriptor number could not be held");
        }
    }
    release_lock(h);
    if (h->state != PPC_STATE_STOPPED && h->state != PPC_STATE_IDLE) {
        h->frozen_ms = mono_ms() - h->start_ms;
        h->stop_wall_s = wall_s_now();
        h->state = PPC_STATE_STOPPED;
        h->reason = why;
        LOG_INFO("capture: stopped (%s%s%s) seen=%llu stored=%llu held=%llu shed=%llu kdrop=%llu",
                 ppc_reason_name(why), detail ? ": " : "", detail ? detail : "",
                 (unsigned long long)h->st.seen, (unsigned long long)h->st.stored,
                 (unsigned long long)h->st.held, (unsigned long long)h->st.shed,
                 (unsigned long long)h->st.kdrop);
        say_state(h);
        say_stats(h, 0);
        say_diag(h, 0);
        say_net(h, 0);
        say_port(h, 0);
        say_port_id(h, 0);
        say_flow(h, 0);
        say_air(h, 0);
    }
    /* R5: however a reopened capture's replay ended (its end, or STOP part
     * of the way: then its record cannot match what was read), say so */
    if (h->reopen) {
        say_reopened(h);
    }
    if (h->hread == HREAD_WINDOW) {
        say_rec_window(h);
    }
}

/* POS_CAPTURE_TEST_CLOCK=source (see test_clock): from here on time is the
 * synthetic source's own. */
static void test_clock_start(struct helper *h, const char *spec)
{
#if POS_CAPTURE_TEST_HOOKS
    const char *t = getenv("POS_CAPTURE_TEST_CLOCK");

    if (t && strcmp(t, "source") == 0 && spec && strncmp(spec, "synth:", 6) == 0 && strstr(spec, ":own")) {
        test_clock.wall0 = real_ns(CLOCK_REALTIME);
        test_clock.mono0 = real_ns(CLOCK_MONOTONIC);
        test_clock.src = &h->src;
    }
#else
    (void)h;
    (void)spec;
#endif
}

/* ... and it stands still while the writer catches up: a test of hours is
 * not one of how fast this machine's disk is. */
static void test_clock_wait(struct helper *h)
{
#if POS_CAPTURE_TEST_HOOKS
    uint32_t waiting = 0;
    int i;

    for (i = 0; test_clock.src && h->rcw && i < 500; i++) {
        capture_rec_queue(h->rcw, &waiting, NULL, NULL);
        if (waiting < CAPTURE_REC_QUEUE / 4u) {
            break;
        }
        rcd_wait(h, 10);
        capture_rec_pump(h->rcw);
    }
#else
    (void)h;
#endif
}

static void ingest(struct helper *h)
{
    int round;

    test_clock_wait(h);
    clock_check(h);
    for (round = 0; round < DISPATCH_ROUNDS && h->src_open; round++) {
        int n;

        h->disp_mono_ns = clock_ns(CLOCK_MONOTONIC);
        n = h->src.ops->dispatch(&h->src, BATCH, on_frame, h);

        if (n == PPC_SRC_EOF) {
            stop_capture(h, PPC_REASON_END, NULL);
            return;
        }
        if (n == PPC_SRC_ERR) {
            /* The source error text can name the interface; nothing else.
             * A live source failing is the link going; a replay failing is
             * a damaged file. A reopened file that is damaged or cut is
             * rejected: said so, and nothing of it is offered as whole. */
            if (h->reopen) {
                say_error(h, "badfile", h->src.err);
                h->reopen_said = 1; /* rejected: never said to have been read */
            }
            stop_capture(h, h->src.live ? PPC_REASON_LINK : PPC_REASON_ERROR, h->src.err);
            return;
        }
        if (recording(h)) {
            rcd_turn(h); /* to the writer what its pipe takes: the queue is for when it takes nothing */
            if (rcd_over(h)) {
                return;
            }
        }
        if (n < BATCH) {
            h->full_batches = 0;
            if (h->shed) {
                ev_tick(h); /* up to here the capture only counted */
                h->shed = 0;
                ev_tick(h); /* and from here it watches again */
                air_unseen(h);
                rcd_note(h, PPC_RJN_SHED_OFF, 0);
                LOG_INFO("capture: storing again after shedding %llu", (unsigned long long)h->st.shed);
                say_note(h, "shed", "0");
            }
            return;
        }
        /* R5: a reopened file has no kernel ring to fall behind: it is read
         * as fast as the loop takes it, and every packet is stored (found on
         * Unit B: a full capture shed 31 720 of its 44 520 packets). */
        if (++h->full_batches >= SHED_AFTER_FULL_BATCHES && !h->shed && !h->reopen) {
            /* The kernel ring is not being emptied: classify and count,
             * stop storing, until a dispatch comes back short (§12.3). */
            ev_tick(h); /* up to here the capture was watching */
            h->shed = 1;
            ev_tick(h); /* and from here it only counts */
            rcd_note(h, PPC_RJN_SHED_ON, 0);
            if (h->sig_ready) {
                ppc_signals_blind(&h->sig);
            }
            if (h->net_ready) {
                ppc_net_blind(&h->net);
            }
            if (h->port) {
                ppc_port_blind(h->port);
            }
            if (h->flow) {
                ppc_flow_blind(h->flow);
            }
            if (h->air_ready) {
                ppc_air_blind(&h->airt);
            }
            air_unseen(h);
            LOG_WARN("capture: falling behind, counting without storing");
            say_note(h, "shed", "1");
        }
    }
}

/* ---- abandoned part files (R3) ------------------------------------------------------------- *
 *
 * A save writes `.capture-X.pcapng.part` (or `.pcap.part`) and `.capture-X.json.part` and
 * renames them when whole; a failure removes them. A helper that dies
 * mid-save (a crash, `kill -9`, a power cut) cannot: its parts stay, hidden
 * from the app's list, and under FULL they hold payload and network names.
 * Each START removes them, narrowly:
 *   - only a name this helper makes for a part: "." + a capture's or a
 *     record's name (ppc_save_name_ok, ppc_record_name_ok) + ".part";
 *   - only a regular file with one name (never a link, a folder, or a file
 *     that has a second name somewhere), seen without following a link;
 *   - only one owned by the capture identity, by root (saves before ADR-016
 *     amendment 2) or by this process's own user (the host tests);
 *   - only one no save has written to for PART_STALE_S (a save writes every
 *     turn until it is whole, so a part another helper is still writing is
 *     never that old); a time in the future (a clock set back) keeps it;
 *   - through the folder's descriptor, and only when the name still names
 *     the file that was checked.
 * A finished capture or record is never touched: it has no leading dot and
 * no ".part". Nothing is logged but the count. */

static int part_name_ok(const char *name)
{
    char inner[PPC_EXPORT_NAME > PPC_SAVE_NAME ? PPC_EXPORT_NAME : PPC_SAVE_NAME];
    char place[PPC_REF_PLACE];
    size_t len = strlen(name);

    if (len < 7 || name[0] != '.' || strcmp(name + len - 5, ".part") != 0 || len - 6 >= sizeof(inner)) {
        return 0;
    }
    memcpy(inner, name + 1, len - 6);
    inner[len - 6] = '\0';
    /* a capture's, its record's, an export's (EVIDENCE OUT), or a reference's */
    return ppc_ref_place_of(inner, place, sizeof(place)) == 0 || ppc_save_name_ok(inner) || ppc_record_name_ok(inner) || ppc_export_name_ok(inner);
}

static int part_abandoned(const struct stat *sb, time_t now)
{
    uid_t me = geteuid();

    if (!S_ISREG(sb->st_mode) || sb->st_nlink != 1) {
        return 0;
    }
    if (sb->st_uid != (uid_t)POS_CAPTURE_ID && sb->st_uid != 0 && sb->st_uid != me) {
        return 0;
    }
    return sb->st_mtime <= now && now - sb->st_mtime >= PART_STALE_S;
}

static unsigned parts_sweep(int dirfd)
{
    time_t now = time(NULL);
    unsigned removed = 0;
    unsigned kept = 0;
    struct dirent *e;
    DIR *d;
    int fd = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    if (fd < 0) {
        return 0;
    }
    d = fdopendir(fd);
    if (!d) {
        close(fd);
        return 0;
    }
    while ((e = readdir(d)) != NULL) {
        struct stat a;
        struct stat b;

        if (!part_name_ok(e->d_name) || fstatat(dirfd, e->d_name, &a, AT_SYMLINK_NOFOLLOW) != 0) {
            continue;
        }
        if (!part_abandoned(&a, now)) {
            kept++;
            continue;
        }
        if (fstatat(dirfd, e->d_name, &b, AT_SYMLINK_NOFOLLOW) != 0 || b.st_dev != a.st_dev || b.st_ino != a.st_ino ||
            !part_abandoned(&b, now)) {
            continue;
        }
        if (unlinkat(dirfd, e->d_name, 0) == 0) {
            removed++;
        }
    }
    closedir(d);
    if (removed) {
        fsync(dirfd); /* the removals outlive a power cut */
        LOG_INFO("capture: removed %u abandoned part file(s)", removed);
    }
    if (kept) {
        LOG_INFO("capture: left %u part file(s) that are recent or not ours", kept);
    }
    return removed;
}

/* Give back what a refused start had taken: a recording's folder and its
 * writer, tables, the source, the lock. */
static void start_undo(struct helper *h)
{
    rcd_undo(h); /* through the captures folder's descriptor, which goes below */
    if (h->live_fd >= 0) {
        close(h->live_fd); /* the command sees its pipe end */
        h->live_fd = -1;
    }
    ppc_live_free(&live_q);
    if (h->hr_dirfd >= 0) {
        close(h->hr_dirfd);
        h->hr_dirfd = -1;
    }
    if (h->src_open) {
        ppc_source_close(&h->src);
        h->src_open = 0;
    }
    if (h->cap_dirfd >= 0) {
        close(h->cap_dirfd);
        h->cap_dirfd = -1;
    }
    ppc_view_free(&h->view);
    h->view_ready = 0;
    if (h->sig_ready) {
        ppc_signals_free(&h->sig);
        h->sig_ready = 0;
    }
    if (h->net_ready) {
        ppc_net_free(&h->net);
        h->net_ready = 0;
    }
    ppc_port_free(h->port);
    h->port = NULL;
    h->port_gen = 0;
    if (h->flow) {
        ppc_flow_free(h->flow);
        h->flow = NULL;
    }
    if (h->ev_ready) {
        ppc_evid_free(&h->ev);
        h->ev_ready = 0;
    }
    if (h->in_ready) {
        ppc_intel_free(&h->intl);
        h->in_ready = 0;
    }
    if (h->air_ready) {
        ppc_air_free(&h->airt);
        h->air_ready = 0;
    }
    tuner_stop(h);
    ppc_store_free(&h->store);
    h->store_ready = 0;
    release_lock(h);
}

static int live_begin(struct helper *h);

/* REFERENCE: the default route's gateway on this interface, from
 * /proc/net/route (a read). 1, or 0 when there is none. */
static int own_gateway(const char *iface, uint8_t ip[4])
{
    char line[256];
    char name[32];
    unsigned long dest;
    unsigned long gw;
    unsigned flags;
    FILE *f = fopen("/proc/net/route", "re");
    int have = 0;

    while (f && !have && fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%31s %lx %lx %x", name, &dest, &gw, &flags) == 4 && strcmp(name, iface) == 0 && dest == 0 && gw != 0 &&
            (flags & 2u)) {
            uint32_t v = (uint32_t)gw; /* as the kernel holds it: network order in memory */

            memcpy(ip, &v, 4);
            have = 1;
        }
    }
    if (f) {
        fclose(f);
    }
    return have;
}

static void cmd_start(struct helper *h, const struct ppc_cmd *c)
{
    struct ppc_open_opts o;
    enum ppc_open_err e;
    const char *spec;
    char dirbuf[POCKETOS_PATH_MAX];
    char why[96];
    uint8_t gateway[4] = { 0 };
    int have_gateway;

    if (h->used) {
        say_error(h, "state", "this helper has captured once; a new capture is a new helper");
        return;
    }
    if (c->rec && (c->keep != PPC_KEEP_HEADERS || c->air || !c->limit_s)) {
        /* (the line's reader refuses these already) */
        say_error(h, "badarg", "a recording keeps headers, of an Ethernet interface, for a time chosen for it");
        return;
    }
    if (c->promisc && !PPC_MIRROR) {
        /* Before anything is made or opened (amendment 12, rule 85) */
        LOG_WARN("capture: a mirror capture was asked for; this build has none");
        say_error(h, "nomirror", "this build offers no mirror capture");
        return;
    }
    if (h->live_token[0] && (c->rec || c->air || c->promisc)) {
        say_error(h, "badarg", "a live capture is an ordinary one, of an Ethernet or Wi-Fi interface");
        return;
    }
    if (h->names && (c->rec || c->air || h->live_token[0] || h->reopen || h->hread)) {
        say_error(h, "badarg", "server names are read in an ordinary capture only");
        return;
    }
    h->lock_fd = take_lock();
    if (h->lock_fd < 0) {
        say_error(h, "busy", h->lock_fd == -1 ? "another capture is running" : "cannot open the lock");
        h->lock_fd = -1;
        return;
    }
    if (h->live_token[0]) {
        const char *no = "";

        h->live_fd = live_open(h->live_token, &no);
        if (h->live_fd < 0 || ppc_live_init(&live_q, 0) != 0) {
            if (h->live_fd >= 0) {
                close(h->live_fd);
                h->live_fd = -1;
                no = "not enough memory for the stream";
            }
            release_lock(h);
            say_error(h, "nopipe", no);
            return;
        }
    }
    /* RECORDER: the recording's folder and the process that writes to it,
     * before anything else is made. It is a fork: what this helper's tables
     * hold by then it would hold too, and it never has the capture's source.
     * A START that cannot record is refused: it was a recording that was
     * asked for. Whatever fails after this takes the folder away again. */
    if (c->rec && rcd_prepare(h) != 0) {
        release_lock(h);
        return;
    }
    if (ppc_store_init(&h->store, PPC_STORE_SUMMARIES, PPC_STORE_RING_BYTES) != 0) {
        rcd_undo(h);
        release_lock(h);
        say_error(h, "nomem", "not enough memory for the capture buffer");
        return;
    }
    h->store_ready = 1;
    if (ppc_view_init(&h->view, PPC_STORE_SUMMARIES) != 0) {
        ppc_store_free(&h->store);
        h->store_ready = 0;
        rcd_undo(h);
        release_lock(h);
        say_error(h, "nomem", "not enough memory for the packet list");
        return;
    }
    h->view_ready = 1;
    ppc_view_set(&h->view, &h->store, h->pend_id, h->pend_sort, &h->pend_f);
    /* Findings need their table; a capture without it still captures. */
    h->sig_ready = ppc_signals_init(&h->sig, PPC_SIG_FLOWS) == 0;
    h->sig.dns_fn = sig_dns;
    h->sig.dns_ctx = h;
    /* The same of the network intelligence and its tables. */
    h->net_ready = ppc_net_init(&h->net) == 0;
    /* PORT (protocol 11): one allocation, here, before the privilege drop;
     * not for AIR, whose frames carry no switch protocol (rule 29). */
    h->port = c->air ? NULL : ppc_port_new();
    h->port_gen = 0;
    h->next_port_ms = 0;
    /* FLOW (protocol 12): its tables in one allocation, here, before the
     * privilege drop and the system call filter; not for AIR, whose frames
     * carry no IP conversation it may read (rule 29). */
    h->flow = c->air ? NULL : ppc_flow_new();
    if (h->names && ppc_flow_ask_names(h->flow) != 0) {
        say_error(h, "nomem", "not enough memory for the server names");
        start_undo(h);
        return;
    }
    h->next_flow_ms = 0;
    h->flow_last_ns = 0;
    h->flow_tick_ns = 0;
    h->flow_next_ns = 0;
    h->flow_drops = 0;
#if POS_CAPTURE_TEST_HOOKS
    {
        const char *fail = getenv("POS_CAPTURE_TEST_STATS_FAIL");
        char *end = NULL;

        if (fail && *fail) {
            h->test_fail_from_ms = strtoull(fail, &end, 10);
            h->test_fail_to_ms = end && *end == ',' ? strtoull(end + 1, &end, 10) : 0;
            h->test_fail_lost = end && *end == ',' ? strtoull(end + 1, NULL, 10) : 0;
            h->test_fail = 1;
        }
    }
    {
        const char *drop = getenv("POS_CAPTURE_TEST_DROP_FAIL");

        capture_priv_test_fail(drop && (*drop == '1' || *drop == '2') ? *drop - '0' : 0);
    }
    {
        const char *no = getenv("POS_CAPTURE_TEST_NO_ANALYZER");

        if (no && strstr(no, "dns") && h->sig_ready) {
            ppc_signals_free(&h->sig);
            h->sig_ready = 0;
        }
        if (no && strstr(no, "net") && h->net_ready) {
            ppc_net_free(&h->net);
            h->net_ready = 0;
        }
        if (no && strstr(no, "port")) {
            ppc_port_free(h->port);
            h->port = NULL;
        }
        if (no && strstr(no, "flow") && h->flow) {
            ppc_flow_free(h->flow);
            h->flow = NULL;
        }
    }
#endif
    if (c->air) {
        /* AIR: the Ethernet analysers have nothing to read (rule 29) */
        if (h->sig_ready) {
            ppc_signals_free(&h->sig);
            h->sig_ready = 0;
        }
        if (h->net_ready) {
            ppc_net_free(&h->net);
            h->net_ready = 0;
        }
    }
    /* Marks and their evidence (N1.0), fed by the two above. */
    h->ev_ready = ppc_evid_init(&h->ev) == 0;
    /* The comparisons (N1.2): one allocation, here, before the privilege
     * drop and the system call filter; a capture without them still
     * captures, and `intel` says so. */
    h->in_ready = !c->air && h->ev_ready && ppc_intel_init(&h->intl) == 0;
    if (h->ev_ready && h->net_ready) {
        ppc_net_listen(&h->net, on_said, h);
    }
    /* RECORDER: the recorder and the history, one allocation each, here,
     * before the drop. Without them, or the session's clock, which the
     * evidence keeps, there is no recording. */
    if (c->rec || h->hread) {
        h->rcd = c->rec ? ppc_rec_new() : NULL;
        h->hist = ppc_hist_new();
        if ((c->rec && (!h->rcd || !h->ev_ready)) || !h->hist) {
            say_error(h, "nomem", "not enough memory for the recording");
            start_undo(h);
            return;
        }
    }
    memset(&o, 0, sizeof(o));
    o.iface = c->iface;
    o.keep = (enum ppc_keep)c->keep;
    o.promisc = c->promisc;
    o.cfilter = (enum ppc_cfilter)c->cfilter;
    o.air = c->air;
    o.exclude = h->live_fd >= 0 ? h->live_not : NULL;
    spec = h->source_spec && *h->source_spec ? h->source_spec : c->iface;
    snprintf(h->src_iface, sizeof(h->src_iface), "%s", c->iface);
    if (c->air) {
        static char air_spec[160];
        int tune = !(h->source_spec && *h->source_spec);
        uint8_t key[PPC_AIR_KEY];

#if POS_CAPTURE_TEST_HOOKS
        {
            const char *fake = getenv("POS_CAPTURE_TEST_TUNER");

            tune = tune || (fake && strcmp(fake, "fake") == 0);
        }
#endif
        h->plan = c->plan;
        if (ppc_air_init(&h->airt) != 0) {
            say_error(h, "nomem", "not enough memory for the nearby tables");
            start_undo(h);
            return;
        }
        h->air_ready = 1;
        /* the session's pseudonym key: drawn now, never sent or kept (rule 24) */
        if (getrandom(key, sizeof(key), 0) != (ssize_t)sizeof(key)) {
            say_error(h, "privilege", "no random key for the pseudonyms");
            start_undo(h);
            return;
        }
        ppc_air_set_key(&h->airt, key);
        memset(key, 0, sizeof(key));
        ppc_air_listen(&h->airt, on_air_said, h);
        if (tune) {
            char why[96];

            if (tuner_start(h, c->iface, &c->plan, h->src_iface, sizeof(h->src_iface), why, sizeof(why)) != 0) {
                LOG_WARN("capture: the tuner could not make a monitor interface");
                say_error(h, "tuner", why);
                start_undo(h);
                return;
            }
            if (!(h->source_spec && *h->source_spec)) {
                spec = h->src_iface;
            }
        }
        if (strncmp(spec, "synth:", 6) == 0) {
            /* the synthetic source, its AIR form (the simulator, the tests) */
            snprintf(air_spec, sizeof(air_spec), "synthair:%s", spec + 6);
            spec = air_spec;
        }
        o.iface = h->src_iface;
    }
    if (h->hread) {
        /* RECORDER: a recording's files, once its journal is read (hread_load) */
        memset(&h->src, 0, sizeof(h->src));
        e = ppc_source_open_segs(&h->src, &h->hr_feed);
    } else if (h->reopen) {
        /* R5: the saved capture, as checked and opened by cmd_reopen; the
         * source owns the descriptor from here */
        memset(&h->src, 0, sizeof(h->src));
        e = ppc_source_open_fd(&h->src, h->reopen_fd);
        h->reopen_fd = -1;
    } else {
        e = ppc_source_open(&h->src, spec, &o);
    }
    if (e == PPC_OPEN_OK && c->air && h->src.linktype != 127u) {
        ppc_source_close(&h->src);
        snprintf(h->src.err, sizeof(h->src.err), "the source is not radiotap 802.11");
        e = PPC_OPEN_NOTRADIO;
    }
    if (e == PPC_OPEN_OK && !c->air && h->src.linktype == 127u) {
        /* a radiotap file replayed without the word: it is AIR all the same */
        if (h->sig_ready) {
            ppc_signals_free(&h->sig);
            h->sig_ready = 0;
        }
        if (h->net_ready) {
            ppc_net_free(&h->net);
            h->net_ready = 0;
        }
        if (h->in_ready) {
            ppc_intel_free(&h->intl);
            h->in_ready = 0;
        }
        ppc_port_free(h->port);
        h->port = NULL;
        if (h->flow) {
            ppc_flow_free(h->flow);
            h->flow = NULL;
        }
        if (ppc_air_init(&h->airt) == 0) {
            uint8_t rkey[PPC_AIR_KEY];

            h->air_ready = 1;
            /* its own key too: never the zero key, under which a pseudonym
             * could be searched back and would match across sessions */
            if (getrandom(rkey, sizeof(rkey), 0) != (ssize_t)sizeof(rkey)) {
                ppc_source_close(&h->src);
                say_error(h, "privilege", "no random key for the pseudonyms");
                start_undo(h);
                return;
            }
            ppc_air_set_key(&h->airt, rkey);
            memset(rkey, 0, sizeof(rkey));
            ppc_air_listen(&h->airt, on_air_said, h);
        }
        memset(&h->plan, 0, sizeof(h->plan));
    }
    if (e != PPC_OPEN_OK) {
        LOG_WARN("capture: could not open the source (%s)", ppc_open_err_code(e));
        say_error(h, ppc_open_err_code(e), h->src.err);
        start_undo(h);
        return;
    }
    h->air = h->src.linktype == 127u;
    if (h->air && !h->air_ready) {
        ppc_source_close(&h->src);
        say_error(h, "nomem", "not enough memory for the nearby tables");
        start_undo(h);
        return;
    }
    h->src_open = 1;
    if (h->air && c->rec) {
        say_error(h, "badarg", "a recording is of Ethernet frames, not of AIR");
        start_undo(h);
        return;
    }
    h->used = 1;
    if (h->port) {
        /* What the source joined for PORT (ADR-016 amendment 7, rule 42),
         * before the drop: said once, never an address. */
        uint8_t joined = ppc_source_joined(&h->src);
        char jtext[8];

        ppc_port_set_joined(h->port, joined);
        if (joined & PPC_PJ_TRIED) {
            snprintf(jtext, sizeof(jtext), "%02x", (unsigned)joined);
            say_note(h, "port.joined", jtext);
            LOG_INFO("capture: port groups joined %s", jtext);
        }
    }
    /* The captures folder, while the helper may still reach it: SAVE writes
     * through this descriptor after the drop (ADR-016 rule 9, amended). */
    if (h->cap_dirfd < 0) {
        h->cap_dirfd = capture_captures_dir(ppc_captures_dir(dirbuf, sizeof(dirbuf)));
    }
    if (h->cap_dirfd >= 0) {
        parts_sweep(h->cap_dirfd);
    }
    have_gateway = own_gateway(c->iface, gateway);
    /* Least privilege before the first frame is read; fail closed. A
     * failed reduction may have left this process partly privileged, so it
     * says why and ends: the next START is a new helper. */
    if (drop_privileges(h, why, sizeof(why)) != 0) {
        start_undo(h);
        say_error(h, "privilege", why);
        out_flush(h);
        _exit(3);
    }
    if (h->ev_ready && h->air) {
        /* AIR: no capture filter; DNS, DHCP and ARP are not seen at all */
        ppc_evid_coverage(&h->ev, PPC_CFILTER_ALL, PPC_EV_CLASSES);
    } else if (h->ev_ready) {
        /* What the evidence can observe: the capture filter only a live
         * source applies, and the analyses that could not start. */
        ppc_evid_coverage(&h->ev, h->src.live ? c->cfilter : PPC_CFILTER_ALL,
                          ppc_evid_unanalyzed(h->sig_ready, h->net_ready));
        if (h->in_ready) {
            ppc_intel_coverage(&h->intl, h->src.live ? c->cfilter : PPC_CFILTER_ALL,
                               ppc_evid_unanalyzed(h->sig_ready, h->net_ready));
        }
    }
    snprintf(h->iface, sizeof(h->iface), "%s", c->iface);
    h->speed = h->src.live && !h->air ? link_speed(c->iface) : 0;
    h->wireless = h->src.live && !h->air ? iface_wireless(c->iface) : 0;
    memcpy(h->gw_ip, gateway, 4);
    h->have_gw = h->src.live && !h->air && have_gateway;
    h->keep = (enum ppc_keep)c->keep;
    if (h->air_ready) {
        /* HEADERS minimises management bodies in the copy (rule 25) */
        ppc_air_set_full(&h->airt, h->keep == PPC_KEEP_FULL);
    }
    h->limit_s = c->limit_s;
    h->cfilter = h->src.live ? (enum ppc_cfilter)c->cfilter : PPC_CFILTER_ALL;
    h->promisc = c->promisc ? 1 : 0;
    h->mirror = h->promisc && !h->air;
    if (h->reopen && !h->air && h->reopen_rec == PPC_RR_OK) {
        /* A saved mirror capture is judged as it was when it was made. Its
         * record says so: read here, confined, for that word alone
         * (say_reopened weighs the rest against the file). */
        static struct ppc_reread rr;

        ppc_reread_parse(rec_buf, h->reopen_rec_len, h->reopen_name, &rr);
        h->mirror = rr.status == PPC_RR_OK && rr.promisc == 1;
    }
    ppc_stats_init(&h->st);
    ppc_timebase_init(&h->tb);
    if (h->hread && hread_load(h) != 0) {
        start_undo(h); /* it said why */
        return;
    }
    ppc_mirror_init(&mirror_seen);
    h->sig.mirror = h->mirror != 0;
    test_clock_start(h, spec);
    clock_check(h);
    h->start_ms = mono_ms();
    h->start_wall_s = wall_s_now();
    h->next_stats_ms = h->start_ms + STATS_EVERY_MS;
    h->next_link_ms = h->start_ms + LINK_EVERY_MS;
    h->next_signal_ms = h->start_ms + SIGNAL_EVERY_MS;
    h->next_diag_ms = h->start_ms + DIAG_EVERY_MS;
    h->next_net_ms = h->start_ms + DIAG_EVERY_MS;
    h->next_ev_ms = h->start_ms;
    h->state = PPC_STATE_CAPTURING;
    h->reason = PPC_REASON_NONE;
    LOG_INFO("capture: start %s source=%s keep=%s promisc=%d filter=%s limit=%us%s", c->iface,
             h->src.ops->name, h->keep == PPC_KEEP_FULL ? "full" : "headers", c->promisc ? 1 : 0,
             ppc_cfilter_id((enum ppc_cfilter)c->cfilter), (unsigned)c->limit_s, h->air ? " medium=air" : "");
    if (h->tune_r >= 0) {
        /* The first channel can come in the same read as "ready"
         * (tuner_start). On a plan of one channel no line follows to have it
         * read, and the capture never knew where it listened (found on
         * Unit B, 2026-12-28). */
        tuner_lines(h);
    }
    if (h->air) {
        LOG_INFO("capture: air plan of %u channel(s), dwell %u ms", (unsigned)h->plan.n, (unsigned)h->plan.dwell_ms);
    }
    {
        char line[PPC_LINE_MAX];

        out_line(h, line, ppc_evt_format_medium(line, sizeof(line), h->air, h->plan.n ? &h->plan : NULL), 0);
    }
    if (h->mirror) {
        say_note(h, "mirror", "1");
    }
    if (h->live_fd >= 0) {
        if (live_begin(h) != 0) {
            start_undo(h);
            say_error(h, "io", "the stream could not be begun");
            out_flush(h);
            _exit(3);
        }
        h->live_state = PPC_LIVE_ON;
        LOG_INFO("capture: live: sent as it is captured");
        say_live(h);
    }
    if (h->flow) {
        /* what FLOW's tables take, said once: the bench's figure (FLOW.md §6) */
        char fb[16];

        snprintf(fb, sizeof(fb), "%u", (unsigned)ppc_flow_bytes());
        say_note(h, "flow.bytes", fb);
    }
    if (c->rec) {
        if (rcd_begin(h, c) != 0) {
            /* a writer gone before its first record: ends as a drop that
             * failed does */
            start_undo(h);
            say_error(h, "io", "the recording's journal could not be begun");
            out_flush(h);
            _exit(3);
        }
        LOG_INFO("capture: recording to the card, budget %u MiB, when full %s", (unsigned)c->rec_budget_mib,
                 c->rec_roll == PPC_REC_ROLL ? "keep the newest" : "stop");
        say_rec(h);
    } else if (h->hread) {
        say_rec(h);
        say_rec_info(h);
        if (h->hread == HREAD_OPEN) {
            stop_capture(h, PPC_REASON_END, NULL); /* its history alone: no packet comes */
            return;
        }
    }
    say_state(h);
}

static void cmd_hold(struct helper *h, int on)
{
    if (on && h->state == PPC_STATE_CAPTURING) {
        ev_tick(h); /* up to here the capture was watching */
        h->state = PPC_STATE_HOLD;
        if (h->sig_ready) {
            ppc_signals_blind(&h->sig); /* answers pass unseen from here */
        }
        if (h->net_ready) {
            ppc_net_blind(&h->net);
        }
        if (h->port) {
            ppc_port_blind(h->port);
        }
        if (h->flow) {
            ppc_flow_blind(h->flow);
        }
        if (h->air_ready) {
            ppc_air_blind(&h->airt);
        }
    } else if (!on && h->state == PPC_STATE_HOLD) {
        ev_tick(h);
        h->state = PPC_STATE_CAPTURING;
    } else if (!((on && h->state == PPC_STATE_HOLD) || (!on && h->state == PPC_STATE_CAPTURING))) {
        say_error(h, "state", "nothing to hold or resume");
        return;
    }
    air_unseen(h);
    ev_tick(h); /* and from here on it is what it now is */
    rcd_note(h, h->state == PPC_STATE_HOLD ? PPC_RJN_HOLD_ON : PPC_RJN_HOLD_OFF, 0);
    say_state(h);
}

/* The record of seq and its stored bytes, from the store or from its pin. */
static const struct ppc_record *record_bytes(struct helper *h, uint32_t seq, uint8_t *bytes, uint32_t max,
                                             uint32_t *n)
{
    const struct ppc_pin *pin = NULL;
    const struct ppc_record *r = ppc_view_record(&h->store, seq, &pin);

    *n = 0;
    if (!r) {
        return NULL;
    }
    if (pin) {
        *n = pin->n < max ? pin->n : max;
        memcpy(bytes, pin->bytes, *n);
    } else {
        *n = ppc_store_copy(&h->store, r, bytes, max);
    }
    return r;
}

static uint8_t row_flags(struct helper *h, const struct ppc_record *r, uint32_t n)
{
    uint8_t f = 0;

    if (ppc_store_pinned(&h->store, r->seq)) {
        f |= PPC_ROWF_PINNED;
    }
    if (n == 0 && r->cap_len > 0) {
        f |= PPC_ROWF_GONE;
    }
    if (r->flags & PPC_F_TRUNCATED) {
        f |= PPC_ROWF_TRUNCATED;
    }
    if (r->flags & PPC_F_MALFORMED) {
        f |= PPC_ROWF_MALFORMED;
    }
    if (r->flags & PPC_F_GRO) {
        f |= PPC_ROWF_GRO;
    }
    return f;
}

/* The packet before seq in the view's capture order (the one a row's gap
 * is measured from): the previous row in time order, the next one when the
 * newest come first, and the previous packet captured for the length order
 * and the pins. */
static const struct ppc_record *previous_of(struct helper *h, uint32_t seq, uint32_t rank)
{
    const struct ppc_view *v = &h->view;
    uint32_t prev = 0;

    if (!v->f.pinned && v->sort == PPC_SORT_TIME) {
        prev = rank > 0 ? ppc_view_at(v, rank - 1u) : 0;
    } else if (!v->f.pinned && v->sort == PPC_SORT_NEWEST) {
        prev = ppc_view_at(v, rank + 1u);
    } else {
        prev = seq - 1u;
    }
    return prev ? ppc_view_record(&h->store, prev, NULL) : NULL;
}

static void cmd_view(struct helper *h, const struct ppc_cmd *c)
{
    struct ppc_filter f;
    int len;

    memset(&f, 0, sizeof(f));
    f.classes = c->classes ? c->classes : PPC_CLASSES_ALL;
    f.port = c->port;
    f.pinned = c->pinned;
    f.signals = c->signals;
    f.diag = c->diag;
    if (c->host[0]) {
        len = ppc_filter_host(c->host, f.host);
        if (len < 0) {
            say_error(h, "badarg", "a host this helper cannot read");
            return;
        }
        f.host_len = (uint8_t)len;
    }
    /* Protocol 12: one flow's packets, both ways. A flow the table does not
     * hold (never was, let go, or no FLOW in this capture) is refused, and
     * the view stays as it was. */
    if (c->view_flow && (!h->flow || ppc_flow_filter(h->flow, c->view_flow, &f) != 0)) {
        say_error(h, "noflow", "a flow this capture does not hold");
        return;
    }
    f.expr = h->pend_f.expr; /* protocol 13: `view` keeps the expression `vexpr` set */
    h->pend_f = f;
    h->pend_sort = (enum ppc_sort)c->sort;
    h->pend_id = c->view_id;
    if (h->view_ready) {
        h->view_stale = 0;
        h->view.ctx.flow = h->flow;
        ppc_view_set(&h->view, &h->store, c->view_id, (enum ppc_sort)c->sort, &f);
    }
}

/* Protocol 13: the view's expression, compiled here (the shell only sends
 * the text), ANDed with what `view` set. A good one becomes the view's at
 * once and is answered with its canonical text; a bad one is answered with
 * where and why, and the view stays as it was. "-" (none) clears it. */
static void cmd_vexpr(struct helper *h, const struct ppc_cmd *c)
{
    char line[PPC_LINE_MAX];
    char why[PPC_EXPR_LINE];
    struct ppc_evt_vexpr ev;
    struct ppc_filter f;
    uint32_t pos = 0;

    memset(&ev, 0, sizeof(ev));
    ev.view_id = c->view_id;
    f = h->pend_f;
    if (ppc_expr_compile(c->expr, &f.expr, &pos, why, sizeof(why)) != 0) {
        ev.pos = pos;
        snprintf(ev.text, sizeof(ev.text), "%s", why);
        out_line(h, line, ppc_evt_format_vexpr(line, sizeof(line), &ev), 0);
        return;
    }
    h->pend_f = f;
    h->pend_sort = (enum ppc_sort)c->sort;
    h->pend_id = c->view_id;
    if (h->view_ready) {
        h->view_stale = 0;
        h->view.ctx.flow = h->flow;
        ppc_view_set(&h->view, &h->store, c->view_id, (enum ppc_sort)c->sort, &f);
    }
    ev.ok = 1;
    ppc_expr_text(&f.expr, ev.text, sizeof(ev.text));
    out_line(h, line, ppc_evt_format_vexpr(line, sizeof(line), &ev), 0);
}

/* Where the view's findings are (M7): the view cut into `buckets` equal
 * parts, a bit for each part that holds a packet with a finding. A view
 * that shows only findings has no marks to add. */
static void cmd_marks(struct helper *h, const struct ppc_cmd *c)
{
    char line[PPC_LINE_MAX];
    struct ppc_view *v = &h->view;
    uint64_t mask = 0;
    uint32_t count = 0;
    uint32_t rank;

    if (h->view_ready) {
        view_refresh(h);
        ppc_view_prepare(v, &h->store, mono_ms());
        count = ppc_view_count(v);
    }
    for (rank = 0; rank < count && !v->f.signals; rank++) {
        uint32_t seq = ppc_view_at(v, rank);
        const struct ppc_record *r = seq ? ppc_view_record(&h->store, seq, NULL) : NULL;

        if (r && ppc_sig_findings(r->signal)) {
            mask |= 1ull << (uint32_t)((uint64_t)rank * c->buckets / count);
        }
    }
    out_line(h, line,
             ppc_evt_format_marks(line, sizeof(line), c->req, h->view_ready ? v->id : h->pend_id, count, c->buckets, mask),
             0);
}

/* One window of the view: at most PPC_WINDOW_MAX rows around an anchor. */
static void cmd_window(struct helper *h, const struct ppc_cmd *c)
{
    static uint8_t bytes[ROW_BYTES];
    char line[PPC_LINE_MAX];
    struct ppc_view *v = &h->view;
    uint32_t count = 0;
    uint32_t first = 0;
    uint32_t last = 0;
    uint32_t anchor = 0;
    uint32_t rank;
    size_t room;

    if (h->view_ready) {
        view_refresh(h);
        ppc_view_prepare(v, &h->store, mono_ms());
        count = ppc_view_count(v);
    }
    if (count) {
        int time_order = v->sort == PPC_SORT_TIME;
        uint32_t before = c->before < PPC_WINDOW_MAX - 1u ? c->before : PPC_WINDOW_MAX - 1u;
        uint32_t after = c->after < PPC_WINDOW_MAX - 1u - before ? c->after : PPC_WINDOW_MAX - 1u - before;
        uint32_t a;

        switch (c->anchor) {
        case PPC_ANCHOR_SEQ:
            a = ppc_view_rank_of(v, c->seq, NULL);
            break;
        case PPC_ANCHOR_RANK:
            a = c->at < count ? (uint32_t)c->at : count - 1u;
            break;
        case PPC_ANCHOR_US:
            a = ppc_view_rank_of_time(v, &h->store, c->at > UINT64_MAX / 1000u ? UINT64_MAX : c->at * 1000u);
            break;
        case PPC_ANCHOR_TAIL:
        default:
            /* The newest packet's end: the bottom of a time-ordered list,
             * the top of the others. */
            if (time_order) {
                a = count - 1u;
                after = 0;
                before = c->before < PPC_WINDOW_MAX - 1u ? c->before : PPC_WINDOW_MAX - 1u;
            } else {
                a = 0;
                before = 0;
                after = c->after < PPC_WINDOW_MAX - 1u ? c->after : PPC_WINDOW_MAX - 1u;
            }
            break;
        }
        if (a >= count) {
            a = count - 1u;
        }
        first = a - (a < before ? a : before);
        last = count - 1u - a < after ? count - 1u : a + after;
        anchor = a;
    }
    /* The whole answer goes in or none of it: a half window is worse than
     * an "ask again". A row line is at most a few hundred bytes. */
    room = sizeof(h->out) - h->out_len;
    if (room < (size_t)(count ? last - first + 3u : 2u) * 400u) {
        say_error(h, "busy", "the answer does not fit now; ask again");
        return;
    }
    out_line(h, line,
             ppc_evt_format_rows_begin_at(line, sizeof(line), c->req, h->view_ready ? v->id : h->pend_id, first,
                                          count, h->store_ready && ppc_store_count(&h->store) ? h->store.first_seq : 0,
                                          h->store_ready ? h->store.last_seq : 0, anchor),
             0);
    for (rank = first; count && rank <= last; rank++) {
        uint32_t seq = ppc_view_at(v, rank);
        const struct ppc_record *r;
        const struct ppc_record *prev;
        struct ppc_row_text t;
        struct ppc_evt_row row;
        uint32_t n;

        r = seq ? record_bytes(h, seq, bytes, sizeof(bytes), &n) : NULL;
        if (!r) {
            continue; /* left the store since the length order was built */
        }
        prev = previous_of(h, seq, rank);
        ppc_format_row(r, bytes, n, &t);
        memset(&row, 0, sizeof(row));
        row.seq = r->seq;
        row.rel_us = r->rel_ns / 1000u;
        row.gap_us = prev && r->rel_ns >= prev->rel_ns ? (r->rel_ns - prev->rel_ns) / 1000u : 0;
        snprintf(row.dir, sizeof(row.dir), "%s", t.dir);
        row.cls = r->cls;
        snprintf(row.word, sizeof(row.word), "%s", t.word);
        row.len = r->wire_len;
        row.signal = (uint16_t)ppc_sig_findings(r->signal);
        snprintf(row.src, sizeof(row.src), "%s", t.src);
        snprintf(row.dst, sizeof(row.dst), "%s", t.dst);
        snprintf(row.info, sizeof(row.info), "%s", t.info);
        row.flags = row_flags(h, r, n);
        out_line(h, line, ppc_evt_format_row(line, sizeof(line), &row), 0);
    }
    out_line(h, line, ppc_evt_format_rows_end(line, sizeof(line), c->req), 0);
}

/* The inspector's answer is built here first and queued whole. */
struct pkt_text {
    char buf[PKT_TEXT];
    size_t len;
    int full;
    int layers;      /* layers seen */
    int tcp_layer;   /* -1: none */
    int icmp_layer;
};

static void pkt_add(struct pkt_text *p, const char *line, int len)
{
    if (len <= 0 || p->full) {
        return;
    }
    if (p->len + (size_t)len > sizeof(p->buf)) {
        p->full = 1;
        return;
    }
    memcpy(p->buf + p->len, line, (size_t)len);
    p->len += (size_t)len;
}

static void on_item(void *ctx, const struct ppc_ds_item *it)
{
    struct pkt_text *p = ctx;
    char line[PPC_LINE_MAX];

    if (it->kind == PPC_DS_LAYER) {
        p->layers = it->layer + 1;
        if (strcmp(it->name, "TCP") == 0) {
            p->tcp_layer = it->layer;
        } else if (strncmp(it->name, "ICMP", 4) == 0) {
            p->icmp_layer = it->layer;
        }
        pkt_add(p, line, ppc_evt_format_layer(line, sizeof(line), (uint32_t)it->layer, it->cls, it->name, it->text));
    } else {
        pkt_add(p, line,
                ppc_evt_format_field(line, sizeof(line), (uint32_t)it->layer, it->name, it->text, it->off, it->len,
                                     it->filter));
    }
}

/* The packet a retransmission repeats: the nearest earlier one in the buffer
 * going the same way on the same connection with the same sequence number,
 * no further back than ORIGINAL_LOOKBACK packets. NULL when it has gone. */
static const struct ppc_record *original_of(struct helper *h, const struct ppc_record *r)
{
    uint32_t seq;
    uint32_t looked = 0;

    for (seq = r->seq - 1u; seq != 0 && seq >= h->store.first_seq && looked < ORIGINAL_LOOKBACK; seq--, looked++) {
        const struct ppc_record *o = ppc_store_get(&h->store, seq);

        if (o && o->info == PPC_INFO_TCP && o->a == r->a && o->sport == r->sport && o->dport == r->dport &&
            o->l3 == r->l3 && memcmp(o->src, r->src, 16) == 0 && memcmp(o->dst, r->dst, 16) == 0 &&
            !(o->flags & PPC_F_NONFIRST)) {
            return o;
        }
    }
    return NULL;
}

/* The packet's findings as lines for the inspector (M7), each under the
 * layer it is about. */
static void add_findings(struct helper *h, struct pkt_text *p, const struct ppc_record *r)
{
    char line[PPC_LINE_MAX];
    char text[PPC_FIELD_TEXT];
    int deepest = p->layers > 0 ? p->layers - 1 : 0;
    int tcp = p->tcp_layer >= 0 ? p->tcp_layer : deepest;

    if (r->signal & PPC_SIG_RETRANS) {
        const struct ppc_record *o =
            ppc_sig_diag(r->signal) == PPC_DIAG_TCP_RETRANS_UNSEEN ? NULL : original_of(h, r);

        if (ppc_sig_diag(r->signal) == PPC_DIAG_TCP_RETRANS_UNSEEN) {
            snprintf(text, sizeof(text), "RETRANSMISSION \xc2\xb7 ITS ORIGINAL NEVER CAME BY THIS INTERFACE");
        } else if (o && r->rel_ns >= o->rel_ns) {
            uint64_t us = (r->rel_ns - o->rel_ns) / 1000u;

            snprintf(text, sizeof(text), "RETRANSMISSION OF #%u \xc2\xb7 %llu.%01llu MS EARLIER", (unsigned)o->seq,
                     (unsigned long long)(us / 1000u), (unsigned long long)(us % 1000u / 100u));
        } else {
            snprintf(text, sizeof(text), "RETRANSMISSION \xc2\xb7 THIS SEQUENCE WAS SEEN BEFORE");
        }
        pkt_add(p, line, ppc_evt_format_finding(line, sizeof(line), (uint32_t)tcp, text));
    }
    if (r->signal & PPC_SIG_RST) {
        pkt_add(p, line, ppc_evt_format_finding(line, sizeof(line), (uint32_t)tcp, "CONNECTION RESET"));
    }
    if (r->signal & PPC_SIG_SYN_UNANSWERED) {
        pkt_add(p, line, ppc_evt_format_finding(line, sizeof(line), (uint32_t)tcp, "SYN NOT ANSWERED WITHIN 3 S"));
    }
    if ((r->signal & PPC_SIG_DNS_FAIL) && r->info == PPC_INFO_TCP) {
        /* one of the messages in the segment; its layer shows the code when it can be read alone */
        pkt_add(p, line, ppc_evt_format_finding(line, sizeof(line), (uint32_t)deepest, "DNS FAILURE \xc2\xb7 IN AN ANSWER OVER TCP"));
    } else if (r->signal & PPC_SIG_DNS_FAIL) {
        const char *rc = ppc_dns_rcode_text(r->a & 0xfu);
        size_t i;

        snprintf(text, sizeof(text), "DNS FAILURE \xc2\xb7 %s", rc ? rc : "ERROR");
        for (i = 0; text[i]; i++) {
            if (text[i] >= 'a' && text[i] <= 'z') {
                text[i] = (char)(text[i] - 'a' + 'A');
            }
        }
        pkt_add(p, line, ppc_evt_format_finding(line, sizeof(line), (uint32_t)deepest, text));
    }
    if (r->signal & PPC_SIG_UNREACH) {
        pkt_add(p, line,
                ppc_evt_format_finding(line, sizeof(line), (uint32_t)(p->icmp_layer >= 0 ? p->icmp_layer : deepest),
                                       "DESTINATION UNREACHABLE"));
    }
    if (r->signal & PPC_SIG_DNS_NOREPLY) {
        pkt_add(p, line,
                ppc_evt_format_finding(line, sizeof(line), (uint32_t)deepest, "DNS QUERY NOT ANSWERED WITHIN 5 S"));
    }
}

/* ---- the diagnosis of one packet (M11.1) ---------------------------------------------- */

/* A duration as the inspector says it: 0.4 MS, 12.3 MS, 6.21 S. */
static const char *dur_text(uint64_t ns, char *b, size_t n)
{
    unsigned long long us = (unsigned long long)(ns / 1000u);

    if (us < 1000000ull) {
        snprintf(b, n, "%llu.%01llu MS", us / 1000u, us % 1000u / 100u);
    } else {
        snprintf(b, n, "%llu.%02llu S", us / 1000000u, us % 1000000u / 10000u);
    }
    return b;
}

static int same_ends(const struct ppc_record *o, const struct ppc_record *r, int swapped)
{
    if (o->l3 != r->l3 || o->l4 != r->l4) {
        return 0;
    }
    if (swapped) {
        return o->sport == r->dport && o->dport == r->sport && memcmp(o->src, r->dst, 16) == 0 &&
               memcmp(o->dst, r->src, 16) == 0;
    }
    return o->sport == r->sport && o->dport == r->dport && memcmp(o->src, r->src, 16) == 0 &&
           memcmp(o->dst, r->dst, 16) == 0;
}

typedef int (*want_fn)(const struct ppc_record *o, const struct ppc_record *r);

/* The nearest packet `want` accepts, walking the buffer from r back (dir
 * -1) or forward (+1), no further than ORIGINAL_LOOKBACK packets. */
static const struct ppc_record *walk(struct helper *h, const struct ppc_record *r, int dir, want_fn want)
{
    uint32_t seq = r->seq;
    uint32_t looked;

    for (looked = 0; looked < ORIGINAL_LOOKBACK; looked++) {
        const struct ppc_record *o;

        if (dir < 0) {
            if (seq <= h->store.first_seq) {
                break;
            }
            seq--;
        } else {
            if (seq >= h->store.last_seq) {
                break;
            }
            seq++;
        }
        o = ppc_store_get(&h->store, seq);
        if (o && !(o->flags & (PPC_F_NONFIRST | PPC_F_MALFORMED)) && want(o, r)) {
            return o;
        }
    }
    return NULL;
}

#define DNS_ID(rec) ((rec)->a >> 16)
#define DNS_IS_ANSWER(rec) (((rec)->a & 0x8000u) != 0)

static int is_dns(const struct ppc_record *o)
{
    return o->info == PPC_INFO_DNS && o->app == PPC_APP_DNS;
}

static int want_dns_query(const struct ppc_record *o, const struct ppc_record *r)
{
    return is_dns(o) && !DNS_IS_ANSWER(o) && DNS_ID(o) == DNS_ID(r) && same_ends(o, r, 1);
}

static int want_dns_answer(const struct ppc_record *o, const struct ppc_record *r)
{
    return is_dns(o) && DNS_IS_ANSWER(o) && DNS_ID(o) == DNS_ID(r) && same_ends(o, r, 1);
}

static int want_dns_copy(const struct ppc_record *o, const struct ppc_record *r)
{
    return is_dns(o) && !DNS_IS_ANSWER(o) && DNS_ID(o) == DNS_ID(r) && same_ends(o, r, 0);
}

static int is_syn(const struct ppc_record *o)
{
    return o->info == PPC_INFO_TCP && (o->tcp_flags & (PPC_TCP_SYN | PPC_TCP_ACK | PPC_TCP_RST)) == PPC_TCP_SYN;
}

/* What answered a SYN: its SYN-ACK, or a reset. */
static int want_syn_answer(const struct ppc_record *o, const struct ppc_record *r)
{
    return o->info == PPC_INFO_TCP && same_ends(o, r, 1) &&
           (((o->tcp_flags & (PPC_TCP_SYN | PPC_TCP_ACK)) == (PPC_TCP_SYN | PPC_TCP_ACK) && o->b == r->a + 1u) ||
            (o->tcp_flags & PPC_TCP_RST));
}

/* The SYN of a SYN-ACK, or of a reset that refused it. */
static int want_syn_back(const struct ppc_record *o, const struct ppc_record *r)
{
    return is_syn(o) && same_ends(o, r, 1) && (!(r->tcp_flags & PPC_TCP_SYN) || o->a + 1u == r->b);
}

/* The SYN of the segment that completed the handshake: the same way. */
static int want_syn_same(const struct ppc_record *o, const struct ppc_record *r)
{
    return is_syn(o) && same_ends(o, r, 0);
}

static int want_syn_copy(const struct ppc_record *o, const struct ppc_record *r)
{
    return is_syn(o) && same_ends(o, r, 0) && o->a == r->a;
}

/* The first copy of a SYN or query: earlier copies, a few at most. */
static const struct ppc_record *first_copy(struct helper *h, const struct ppc_record *r, want_fn want, unsigned *copies)
{
    const struct ppc_record *first = r;
    unsigned i;

    *copies = 1;
    for (i = 0; i < 8; i++) {
        const struct ppc_record *o = walk(h, first, -1, want);

        if (!o) {
            break;
        }
        first = o;
        (*copies)++;
    }
    return first;
}

static void detail(struct pkt_text *p, int layer, const char *text)
{
    char line[PPC_LINE_MAX];

    pkt_add(p, line, ppc_evt_format_detail(line, sizeof(line), (uint32_t)layer, text));
}

static uint64_t rel_now(struct helper *h)
{
    uint64_t wall = h->src_open && h->src.ops->wall_ns ? h->src.ops->wall_ns(&h->src) : clock_ns(CLOCK_REALTIME);

    return ppc_timebase_rel(&h->tb, wall);
}

static void upper(char *s)
{
    for (; *s; s++) {
        if (*s >= 'a' && *s <= 'z') {
            *s = (char)(*s - 'a' + 'A');
        }
    }
}

/* What a response code means, for the one who reads it. */
static const char *rcode_meaning(unsigned rcode)
{
    switch (rcode) {
    case 3:
        return "THE SERVER SAYS THE NAME DOES NOT EXIST: A CONFIRMED ANSWER, NOT A NETWORK FAULT";
    case 2:
        return "THE SERVER COULD NOT ANSWER: ITS UPSTREAM OR ITS DNSSEC CHECK FAILED";
    case 5:
        return "THE SERVER REFUSES TO ANSWER THIS CLIENT";
    default:
        return "THE SERVER COULD NOT HANDLE THE QUERY";
    }
}

static void dns_details(struct helper *h, struct pkt_text *p, const struct ppc_record *r, int layer)
{
    unsigned dg = ppc_sig_diag(r->signal);
    char text[PPC_FIELD_TEXT];
    char t[24];
    const struct ppc_record *o;
    unsigned copies;

    if (dg == PPC_DIAG_DNS_QUERY || dg == PPC_DIAG_DNS_RETRY) {
        if (dg == PPC_DIAG_DNS_RETRY) {
            detail(p, layer, "THE SAME QUERY AGAIN: THE RESOLVER HAD NO ANSWER YET");
        }
        o = walk(h, r, 1, want_dns_answer);
        if (o && o->rel_ns >= r->rel_ns) {
            const char *rc = ppc_dns_rcode_text(o->a & 0xfu);
            char code[16];

            snprintf(code, sizeof(code), "%s", rc ? rc : "ERROR");
            upper(code);
            snprintf(text, sizeof(text), "%s BY #%u AFTER %s \xc2\xb7 %s",
                     ppc_sig_diag(o->signal) == PPC_DIAG_DNS_LATE ? "ANSWERED LATE" : "ANSWERED", (unsigned)o->seq,
                     dur_text(o->rel_ns - r->rel_ns, t, sizeof(t)), code);
            detail(p, layer, text);
        } else if (r->signal & PPC_SIG_DNS_NOREPLY) {
            detail(p, layer, "NO REPLY SEEN: LOST, SENT ON ANOTHER INTERFACE, OR MISSED BY THIS CAPTURE");
            detail(p, layer, "NOT PROOF OF A DNS FAILURE");
        } else if (h->state == PPC_STATE_CAPTURING && rel_now(h) < r->rel_ns + PPC_DNS_WAIT_NS) {
            detail(p, layer, "WAITING FOR ITS ANSWER");
        } else {
            detail(p, layer, "NO ANSWER IN THIS CAPTURE \xc2\xb7 NOT JUDGED: THE CAPTURE STOPPED, HELD OR LOST TRACK");
        }
    } else if (dg == PPC_DIAG_DNS_ANSWER || dg == PPC_DIAG_DNS_LATE) {
        o = walk(h, r, -1, want_dns_query);
        if (o && r->rel_ns >= o->rel_ns) {
            const struct ppc_record *first = first_copy(h, o, want_dns_copy, &copies);
            char more[48] = "";

            if (copies > 1 && r->rel_ns >= first->rel_ns) {
                char t2[24];

                snprintf(more, sizeof(more), " \xc2\xb7 ASKED %u TIMES OVER %s", copies,
                         dur_text(r->rel_ns - first->rel_ns, t2, sizeof(t2)));
            }
            snprintf(text, sizeof(text), "%s TO #%u \xc2\xb7 %s AFTER IT%s",
                     dg == PPC_DIAG_DNS_LATE ? "LATE ANSWER" : "ANSWER", (unsigned)o->seq,
                     dur_text(r->rel_ns - o->rel_ns, t, sizeof(t)), more);
        } else {
            snprintf(text, sizeof(text), "%s TO A QUERY THAT HAS LEFT THE BUFFER",
                     dg == PPC_DIAG_DNS_LATE ? "LATE ANSWER" : "ANSWER");
        }
        detail(p, layer, text);
    } else if (dg == PPC_DIAG_DNS_ORPHAN) {
        detail(p, layer, "ITS QUERY IS NOT IN THIS CAPTURE: SENT BEFORE START, WHILE HELD, OR ON ANOTHER INTERFACE");
    }
    if (r->signal & PPC_SIG_DNS_FAIL) {
        detail(p, layer, rcode_meaning(r->a & 0xfu));
    }
}

/* A DNS message inside a segment (DNS over TCP). The other end of the
 * transaction is not named: a record of TCP does not hold the id. */
static void dns_tcp_details(struct pkt_text *p, const struct ppc_record *r, int layer)
{
    switch (ppc_sig_diag(r->signal)) {
    case PPC_DIAG_DNS_QUERY:
        detail(p, layer, "A DNS QUERY OVER TCP");
        break;
    case PPC_DIAG_DNS_RETRY:
        detail(p, layer, "THE SAME DNS QUERY AGAIN, OVER TCP");
        break;
    case PPC_DIAG_DNS_ANSWER:
        detail(p, layer, "ANSWERS A DNS QUERY ON THIS CONNECTION");
        break;
    case PPC_DIAG_DNS_LATE:
        detail(p, layer, "ANSWERS A DNS QUERY ON THIS CONNECTION, MORE THAN 5 S AFTER IT");
        break;
    case PPC_DIAG_DNS_ORPHAN:
        detail(p, layer, "A DNS ANSWER WHOSE QUERY IS NOT IN THIS CAPTURE");
        break;
    default:
        return;
    }
    if (r->signal & PPC_SIG_DNS_NOREPLY) {
        detail(p, layer, "NO REPLY SEEN: LOST, OR MISSED BY THIS CAPTURE \xc2\xb7 NOT PROOF OF A DNS FAILURE");
    }
}

static void tcp_details(struct helper *h, struct pkt_text *p, const struct ppc_record *r, int layer)
{
    char text[PPC_FIELD_TEXT];
    char t[24];
    const struct ppc_record *o;
    unsigned copies;

    switch (ppc_sig_diag(r->signal)) {
    case PPC_DIAG_TCP_SYN:
        o = walk(h, r, 1, want_syn_answer);
        if (o && o->rel_ns >= r->rel_ns) {
            snprintf(text, sizeof(text), "%s #%u AFTER %s", (o->tcp_flags & PPC_TCP_RST) ? "REFUSED BY" : "ANSWERED BY",
                     (unsigned)o->seq, dur_text(o->rel_ns - r->rel_ns, t, sizeof(t)));
            detail(p, layer, text);
        } else if (r->signal & PPC_SIG_SYN_UNANSWERED) {
            detail(p, layer, "NOTHING CAME BACK: HOST DOWN, SYN DROPPED BY A FIREWALL, OR THE ANSWER TOOK ANOTHER PATH");
        } else {
            detail(p, layer, "A CONNECTION ATTEMPT \xc2\xb7 NO ANSWER IN THIS CAPTURE YET");
        }
        break;
    case PPC_DIAG_TCP_SYN_AGAIN:
        detail(p, layer, "SENT AGAIN: THE FIRST GOT NO ANSWER IN TIME");
        break;
    case PPC_DIAG_TCP_SYNACK:
        o = walk(h, r, -1, want_syn_back);
        if (o && r->rel_ns >= o->rel_ns) {
            snprintf(text, sizeof(text), "ANSWERS SYN #%u \xc2\xb7 %s AFTER IT", (unsigned)o->seq,
                     dur_text(r->rel_ns - o->rel_ns, t, sizeof(t)));
            detail(p, layer, text);
        } else {
            detail(p, layer, "ANSWERS A SYN THAT HAS LEFT THE BUFFER");
        }
        break;
    case PPC_DIAG_TCP_CONNECTED:
        o = walk(h, r, -1, want_syn_same);
        if (o) {
            const struct ppc_record *first = first_copy(h, o, want_syn_copy, &copies);

            if (r->rel_ns >= first->rel_ns) {
                snprintf(text, sizeof(text), "HANDSHAKE COMPLETE \xc2\xb7 CONNECTED %s AFTER SYN #%u%s",
                         dur_text(r->rel_ns - first->rel_ns, t, sizeof(t)), (unsigned)first->seq,
                         copies > 1 ? " (SENT AGAIN)" : "");
                detail(p, layer, text);
                break;
            }
        }
        detail(p, layer, "HANDSHAKE COMPLETE");
        break;
    case PPC_DIAG_TCP_MIDSTREAM:
        detail(p, layer, "FIRST SEEN WITHOUT ITS HANDSHAKE: IT BEGAN BEFORE THE CAPTURE OR ITS START PASSED UNSEEN");
        break;
    case PPC_DIAG_TCP_REFUSED:
        o = walk(h, r, -1, want_syn_back);
        if (o && r->rel_ns >= o->rel_ns) {
            snprintf(text, sizeof(text), "CONNECTION REFUSED \xc2\xb7 THE ANSWER TO SYN #%u, %s AFTER IT", (unsigned)o->seq,
                     dur_text(r->rel_ns - o->rel_ns, t, sizeof(t)));
            detail(p, layer, text);
        } else {
            detail(p, layer, "CONNECTION REFUSED \xc2\xb7 THE ANSWER TO A SYN");
        }
        detail(p, layer, "THE HOST IS REACHABLE: NOTHING LISTENS ON THE PORT, OR A FIREWALL REJECTS IT");
        detail(p, layer, "NOT A NETWORK FAULT");
        break;
    case PPC_DIAG_TCP_ABORTED:
        detail(p, layer, "RESET OF A CONNECTION THAT WAS OPEN OR OPENING: ONE END ABORTED IT");
        break;
    case PPC_DIAG_TCP_RST_CLOSED:
        detail(p, layer, "RESET AFTER THE CONNECTION WAS CLOSING OR RESET \xc2\xb7 USUALLY NORMAL");
        break;
    case PPC_DIAG_TCP_RST_UNSEEN:
        detail(p, layer, "RESET OF A CONNECTION THIS CAPTURE NEVER SAW");
        break;
    case PPC_DIAG_TCP_RETRANS:
        detail(p, layer, "ITS ORIGINAL PASSED HERE: LOST FURTHER ON, OR ITS ACKNOWLEDGEMENT WAS");
        break;
    case PPC_DIAG_TCP_RETRANS_ACKED:
        detail(p, layer, "THE RECEIVER HAD ALREADY ACKNOWLEDGED THESE BYTES: A SPURIOUS RETRANSMISSION");
        break;
    case PPC_DIAG_TCP_RETRANS_UNSEEN:
        detail(p, layer, "IT FILLS A GAP MORE THAN A ROUND TRIP LATE: LOST BEFORE IT REACHED THIS INTERFACE");
        break;
    case PPC_DIAG_TCP_OUT_OF_ORDER:
        detail(p, layer, "OUT OF ORDER: ARRIVED AFTER LATER DATA, WITHIN A ROUND TRIP");
        detail(p, layer, "REORDERING, NOT LOSS \xc2\xb7 NOT COUNTED AS A RETRANSMISSION");
        break;
    default:
        break;
    }
}

/* What the DNS and TCP tables made of the packet, under its layer. */
static void add_details(struct helper *h, struct pkt_text *p, const struct ppc_record *r)
{
    int deepest = p->layers > 0 ? p->layers - 1 : 0;

    if (!h->store_ready) {
        return;
    }
    if (r->info == PPC_INFO_DNS) {
        dns_details(h, p, r, deepest);
    } else if (r->info == PPC_INFO_TCP) {
        tcp_details(h, p, r, p->tcp_layer >= 0 ? p->tcp_layer : deepest);
        dns_tcp_details(p, r, deepest);
    }
}

/* One packet for the inspector (M6): its head, its two ends, its layers and
 * fields, and the hex of its first PPC_HEX_MAX stored bytes. A step moves to
 * its neighbour in the list's order. */
static void cmd_inspect(struct helper *h, const struct ppc_cmd *c)
{
    static uint8_t bytes[65536];
    static struct pkt_text p;
    char line[PPC_LINE_MAX];
    struct ppc_view *v = &h->view;
    const struct ppc_record *r;
    const struct ppc_record *prev;
    struct ppc_row_text t;
    struct ppc_evt_pkt head;
    struct ppc_endpoint es;
    struct ppc_endpoint ed;
    struct ppc_evt_end src;
    struct ppc_evt_end dst;
    uint32_t seq = c->seq;
    uint32_t count = 0;
    uint32_t rank = 0;
    uint32_t n = 0;
    uint32_t off;
    int exact = 0;

    if (!h->view_ready) {
        say_error(h, "gone", "no capture holds packets");
        return;
    }
    view_refresh(h);
    ppc_view_prepare(v, &h->store, mono_ms());
    count = ppc_view_count(v);
    if (c->step != 0 && count > 0) {
        rank = ppc_view_rank_of(v, seq, &exact);
        if (exact) {
            if (c->step > 0 && rank + 1u < count) {
                rank++;
            } else if (c->step < 0 && rank > 0) {
                rank--;
            }
        } else if (c->step < 0 && rank > 0 && v->sort != PPC_SORT_LEN && !v->f.pinned) {
            rank--; /* rank_of gave the next one in the order */
        }
        seq = ppc_view_at(v, rank) ? ppc_view_at(v, rank) : seq;
    }
    r = record_bytes(h, seq, bytes, sizeof(bytes), &n);
    if (!r) {
        say_error(h, "gone", "the packet has left the buffer");
        return;
    }
    rank = ppc_view_rank_of(v, seq, &exact);
    prev = ppc_view_record(&h->store, seq - 1u, NULL);
    ppc_format_row(r, bytes, n, &t);
    memset(&head, 0, sizeof(head));
    head.req = c->req;
    head.seq = seq;
    head.rank = exact ? rank : count;
    head.match = count;
    head.rel_us = r->rel_ns / 1000u;
    head.gap_us = prev && r->rel_ns >= prev->rel_ns ? (r->rel_ns - prev->rel_ns) / 1000u : 0;
    snprintf(head.dir, sizeof(head.dir), "%s", t.dir);
    head.cls = r->cls;
    snprintf(head.word, sizeof(head.word), "%s", t.word);
    head.wire_len = r->wire_len;
    head.stored = n;
    head.signal = (uint16_t)ppc_sig_findings(r->signal);
    head.flags = row_flags(h, r, n);
    ppc_endpoints(r, &es, &ed);
    snprintf(src.addr, sizeof(src.addr), "%s", es.addr);
    snprintf(src.sub, sizeof(src.sub), "%s", es.sub);
    snprintf(src.filter, sizeof(src.filter), "%s", es.filter);
    snprintf(dst.addr, sizeof(dst.addr), "%s", ed.addr);
    snprintf(dst.sub, sizeof(dst.sub), "%s", ed.sub);
    snprintf(dst.filter, sizeof(dst.filter), "%s", ed.filter);

    p.len = 0;
    p.full = 0;
    p.layers = 0;
    p.tcp_layer = -1;
    p.icmp_layer = -1;
    pkt_add(&p, line, ppc_evt_format_pkt_begin(line, sizeof(line), &head));
    pkt_add(&p, line, ppc_evt_format_pkt_ends(line, sizeof(line), &src, &dst));
    ppc_dissect(r, bytes, n, on_item, &p);
    if (ppc_sig_findings(r->signal)) {
        add_findings(h, &p, r);
    }
    add_details(h, &p, r);
    for (off = 0; off < n && off < PPC_HEX_MAX; off += PPC_HEX_PER_LINE) {
        char hex[PPC_HEX_TEXT];
        char ascii[PPC_ASCII_TEXT];

        ppc_hex_line(bytes, n, off, hex, sizeof(hex), ascii, sizeof(ascii));
        pkt_add(&p, line, ppc_evt_format_hex(line, sizeof(line), off, hex, ascii));
    }
    pkt_add(&p, line, ppc_evt_format_pkt_end(line, sizeof(line), c->req));
    if (p.full || sizeof(h->out) - h->out_len < p.len) {
        say_error(h, "busy", "the answer does not fit now; ask again");
        return;
    }
    memcpy(h->out + h->out_len, p.buf, p.len);
    h->out_len += p.len;
    out_flush(h);
}

static void cmd_pin(struct helper *h, const struct ppc_cmd *c)
{
    char line[PPC_LINE_MAX];
    uint32_t pins = 0;
    int rc;
    int i;

    if (!h->store_ready) {
        say_error(h, "gone", "no capture holds packets");
        return;
    }
    rc = c->on ? ppc_store_pin(&h->store, c->seq) : ppc_store_unpin(&h->store, c->seq);
    if (rc == -2) {
        say_error(h, "pins", "every pin is taken");
        return;
    }
    if (rc != 0) {
        say_error(h, "gone", c->on ? "the packet has left the buffer" : "the packet is not pinned");
        return;
    }
    if (ppc_expr_needs(&h->view.f.expr) & PPC_EXPR_NEEDS_PINNED) {
        h->view_stale = 1; /* an expression's `pinned` (protocol 13) reads the pins */
    }
    for (i = 0; i < PPC_PINS; i++) {
        pins += h->store.pins[i].seq != 0;
    }
    out_line(h, line, ppc_evt_format_pinned(line, sizeof(line), c->seq, c->on, pins), 0);
}

/* ---- SAVE (M8; ADR-016 rules 9 and 16) ----------------------------------------------- */

static void say_saved(struct helper *h, enum ppc_save_phase phase, const char *name, int snapshot)
{
    char line[PPC_LINE_MAX];

    out_line(h, line,
             ppc_evt_format_saved(line, sizeof(line), phase, h->save_done, h->save_total, h->save_bytes, name),
             snapshot);
}

/* A new file in the captures folder, through its descriptor: never over a
 * file that is there, never through a link, 0600. The capture and its
 * record are made here and nowhere else. */
static int save_create(struct helper *h, const char *part)
{
    return openat(h->cap_dirfd, part, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
}

/* fsync, and in the test-hooks build a failure on demand:
 * POS_CAPTURE_TEST_SYNC_FAIL=capture|record|export|folder makes that one
 * sync fail as a broken disk would (EIO). */
static int save_sync(int fd, const char *what)
{
#if POS_CAPTURE_TEST_HOOKS
    const char *t = getenv("POS_CAPTURE_TEST_SYNC_FAIL");

    if (t && strcmp(t, what) == 0) {
        errno = EIO;
        return -1;
    }
#else
    (void)what;
#endif
    return fsync(fd);
}

/* A whole part file takes its final name, never over a file that is there:
 * renameat2(RENAME_NOREPLACE), or where the file system cannot, a rename
 * after the name was seen free (the folder is the capture identity's own,
 * 0700). 0, or -1 with errno (EEXIST: the name was taken meanwhile). */
static int save_publish(int dirfd, const char *part, const char *name)
{
    struct stat sb;

    if (renameat2(dirfd, part, dirfd, name, RENAME_NOREPLACE) == 0) {
        return 0;
    }
    if (errno != EINVAL && errno != ENOSYS) {
        return -1;
    }
    if (fstatat(dirfd, name, &sb, AT_SYMLINK_NOFOLLOW) == 0) {
        errno = EEXIST;
        return -1;
    }
    return renameat(dirfd, part, dirfd, name);
}

/* Give up the files being written: nothing half-written is left behind. */
static void save_abort(struct helper *h, const char *code)
{
    if (h->save_fd >= 0) {
        close(h->save_fd);
        h->save_fd = -1;
        unlinkat(h->cap_dirfd, h->save_part, 0);
    }
    if (h->rec_ready) {
        h->rec_ready = 0;
        unlinkat(h->cap_dirfd, h->rec_part, 0);
    }
    if (code) {
        LOG_WARN("capture: save failed (%s)", code);
        h->save_done = 0;
        h->save_bytes = 0;
        say_saved(h, PPC_SAVE_FAIL, code, 0);
    }
    if (h->state == PPC_STATE_SAVING) {
        h->state = PPC_STATE_STOPPED;
        say_state(h);
    }
}

/* Whether a name is free in the captures folder (nothing there, not even a
 * link). */
static int name_free(int dirfd, const char *name)
{
    struct stat sb;

    return fstatat(dirfd, name, &sb, AT_SYMLINK_NOFOLLOW) != 0 && errno == ENOENT;
}

/* A name no file has, for the capture and for its record: the UTC time
 * when the clock is set, else a number; ".pcapng" or ".pcap" by the save's
 * format. Names only: the folder is the descriptor opened before the drop. */
static int save_pick_name(struct helper *h)
{
    const char *ext = h->save_fmt == PPC_XF_PCAP ? "pcap" : "pcapng";
    char stem[32];
    char other[PPC_SAVE_NAME];
    int i;

    if (clock_set_now()) {
        time_t now = time(NULL);
        struct tm tm;

        if (!gmtime_r(&now, &tm) || strftime(stem, sizeof(stem), "capture-%Y%m%d-%H%M%S", &tm) == 0) {
            return -1;
        }
    } else {
        snprintf(stem, sizeof(stem), "capture");
    }
    for (i = clock_set_now() ? 0 : 1; i < 10000; i++) {
        char sfx[16] = "";

        if (i > 0) {
            snprintf(sfx, sizeof(sfx), clock_set_now() ? "-%d" : "-%04d", clock_set_now() ? i + 1 : i);
        }
        if (snprintf(h->save_name, sizeof(h->save_name), "%s%s.%s", stem, sfx, ext) >= (int)sizeof(h->save_name) ||
            snprintf(other, sizeof(other), "%s%s.%s", stem, sfx, h->save_fmt == PPC_XF_PCAP ? "pcapng" : "pcap") >=
                (int)sizeof(other) ||
            snprintf(h->save_path, sizeof(h->save_path), "%s", h->save_name) >= (int)sizeof(h->save_path) ||
            snprintf(h->save_part, sizeof(h->save_part), ".%s.part", h->save_name) >= (int)sizeof(h->save_part) ||
            ppc_record_name_of(h->save_name, h->rec_name, sizeof(h->rec_name)) != 0 ||
            snprintf(h->rec_part, sizeof(h->rec_part), ".%s.part", h->rec_name) >= (int)sizeof(h->rec_part)) {
            return -1;
        }
        /* Every name of the stem free - the capture in either format and
         * the record they share: a record never lands beside another
         * capture, and no stem holds two captures. Their part files too
         * (audit M3): one left by a save a power cut ended, while the
         * clock is not set, is not old enough to be swept, and O_EXCL
         * would refuse this name on every SAVE. */
        if (name_free(h->cap_dirfd, h->save_path) && name_free(h->cap_dirfd, other) &&
            name_free(h->cap_dirfd, h->rec_name) && name_free(h->cap_dirfd, h->save_part) &&
            name_free(h->cap_dirfd, h->rec_part)) {
            return ppc_save_name_ok(h->save_name) && ppc_record_name_ok(h->rec_name) ? 0 : -1;
        }
    }
    return -1;
}

/* Whether SAVE writes a stored packet into the file: it has bytes and they
 * are still in the buffer. cmd_save counts by it and the record's frame
 * numbers follow it. */
static int save_writes(const struct helper *h, const struct ppc_record *r)
{
    return r && r->cap_len > 0 && ppc_store_has_bytes(&h->store, r);
}


/* ---- reopening a saved capture (R5; ADR-016 amendment 6, accepted 2026-12-02) ----------------------- *
 *
 * `reopen <name>`: a capture SAVE wrote, replayed into this helper's tables
 * as a stopped capture, read-only and offline. Before anything is read, as
 * root and through the captures folder's descriptor (never a path):
 *   - the name is one SAVE makes (ppc_save_name_ok);
 *   - the file is opened without following a link, and must be a regular
 *     file with one name, owned by the capture identity, root (saves before
 *     amendment 2) or this process's user (the host tests), writable by no
 *     group or other user, and no larger than SAVE can write;
 *   - its record, when there is one, the same, at most PPC_REPORT_MAX bytes,
 *     read whole into memory.
 * Then the capture is START's: the same privilege drop and system call
 * filter before the first byte of either file is parsed (the record is
 * parsed only once the file has been read to its end), no interface, no
 * tuner, no capture filter, nothing sent anywhere. The file is replayed as
 * it was saved, every byte it holds: what it holds is what was retained. A
 * damaged, cut or foreign file ends the replay with its reason and is
 * rejected. Neither file is written, renamed or removed; SAVE and MARK are
 * refused. When the replay ends, `reopened` says what became of the record
 * and its figures (protocol 10). */

/* A saved file under the captures folder, checked. Its descriptor, or -1
 * with *code set: "nofile", "notours", "toolarge", "unsafe". */
static int open_saved(int dirfd, const char *name, uint64_t max, uint64_t *size, const char **code)
{
    struct stat sb;
    uid_t me = geteuid();
    int fd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);

    if (fd < 0) {
        *code = errno == ENOENT ? "nofile" : "unsafe";
        return -1;
    }
    if (fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode) || sb.st_nlink != 1 || (sb.st_mode & (S_IWGRP | S_IWOTH))) {
        *code = "unsafe";
        close(fd);
        return -1;
    }
    if (sb.st_uid != (uid_t)POS_CAPTURE_ID && sb.st_uid != 0 && sb.st_uid != me) {
        *code = "notours";
        close(fd);
        return -1;
    }
    if (sb.st_size < 0 || (uint64_t)sb.st_size > max) {
        *code = "toolarge";
        close(fd);
        return -1;
    }
    *size = (uint64_t)sb.st_size;
    return fd;
}

/* ---- REFERENCE (ADR-016 amendment 14; REFERENCE.md) ------------------------------------------------- *
 *
 * A stopped or reopened capture is kept as a named place's reference, and
 * held against one. The files are named and listed by the app; only this
 * confined helper reads or writes one, through the captures folder's
 * descriptor. */
static struct ppc_ref ref_now;
static struct ppc_ref ref_then;
static char ref_text[PPC_REF_MAX + 1];

/* This capture as a reference holds one. NULL, or the code why it is none:
 * "state", "kind" (AIR, a mirror port, a recording's stretch, or how it was
 * made is not known). */
static const char *ref_of(struct helper *h)
{
    const struct ppc_reread *rr = &h->reopen_rr;
    struct ppc_ref *r = &ref_now;

    memset(r, 0, sizeof(*r));
    if (h->state != PPC_STATE_STOPPED || !h->store_ready || h->save_fd >= 0 || h->xp_active) {
        return "state";
    }
    if (h->air || h->mirror || h->hread) {
        return "kind";
    }
    if (h->reopen) {
        const struct ppc_record *first = ppc_store_get(&h->store, h->store.first_seq);
        const struct ppc_record *last = ppc_store_get(&h->store, h->store.last_seq);

        if (rr->status != PPC_RR_OK || rr->cfilter == PPC_RR_UNKNOWN || !first || !last) {
            return "kind";
        }
        /* what the file holds is what was analysed again */
        r->at_s = rr->start_wall_s;
        r->dur_s = last->rel_ns > first->rel_ns ? (uint32_t)((last->rel_ns - first->rel_ns) / 1000000000u) : 0;
        r->cfilter = rr->cfilter;
        r->wireless = strncmp(rr->iface, "wl", 2) == 0;
        r->losses_known = rr->losses_known;
        r->seen = rr->frames_seen;
        r->lost = rr->kernel_dropped + rr->interface_dropped + rr->counted_only;
        memcpy(r->gw_ip, rr->gw, 4);
        r->have_gw = rr->have_gw;
    } else {
        r->at_s = h->start_wall_s;
        r->dur_s = (uint32_t)(h->frozen_ms / 1000u);
        r->cfilter = (uint8_t)h->cfilter;
        r->wireless = h->wireless != 0;
        r->losses_known = h->ev_ready ? !h->ev.failing : 1;
        r->seen = h->st.seen;
        r->lost = h->st.kdrop + h->st.ifdrop + h->st.shed;
        memcpy(r->gw_ip, h->gw_ip, 4);
        r->have_gw = h->have_gw != 0;
    }
    ppc_ref_make(r, h->sig_ready ? &h->sig : NULL, h->net_ready ? &h->net : NULL);
    return NULL;
}

/* A place's file, whole and checked, in ref_then. NULL, or why not. */
static const char *ref_load(struct helper *h, const char *place)
{
    char name[PPC_REF_NAME];
    const char *code = "nofile";
    uint64_t size = 0;
    size_t off = 0;
    int fd;

    memset(&ref_then, 0, sizeof(ref_then));
    if (h->cap_dirfd < 0 || ppc_ref_name_of(place, name, sizeof(name)) != 0) {
        return "nofile";
    }
    fd = open_saved(h->cap_dirfd, name, PPC_REF_MAX, &size, &code);
    if (fd < 0) {
        return code;
    }
    while (off < size) {
        ssize_t n = read(fd, ref_text + off, (size_t)size - off);

        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        off += (size_t)n;
    }
    close(fd);
    return off == size && ppc_ref_read(ref_text, off, place, &ref_then) == 0 ? NULL : "badfile";
}

static void cmd_ref_look(struct helper *h, const char *place)
{
    char line[PPC_LINE_MAX];
    struct ppc_evt_ref r;
    const char *code = ref_load(h, place);

    memset(&r, 0, sizeof(r));
    snprintf(r.place, sizeof(r.place), "%s", place);
    snprintf(r.code, sizeof(r.code), "%s", code ? code : "ok");
    r.at_s = ref_then.at_s;
    r.dur_s = ref_then.dur_s;
    r.same = !code && !ref_of(h) && ppc_ref_same_gateway(&ref_then, &ref_now);
    out_line(h, line, ppc_evt_format_ref_item(line, sizeof(line), &r), 0);
}

/* Written whole under another name and then given its own, in place of one
 * that was there: the app has asked. */
static const char *ref_put(struct helper *h, const char *place)
{
    char name[PPC_REF_NAME];
    char part[PPC_REF_NAME + 8];
    const char *code = ref_of(h);
    int len;
    int off = 0;
    int fd;

    if (code) {
        return code;
    }
#if !POS_CAPTURE_TEST_HOOKS
    /* A place's reference is of the place: an interface's, not a generated
     * source's or a replayed file's (rule 99). */
    if (h->reopen ? h->reopen_rr.live != 1 : !h->src.live) {
        return "kind";
    }
#endif
    code = ppc_ref_keepable(&ref_now);
#if POS_CAPTURE_TEST_HOOKS
    if (code && strcmp(code, "short") == 0 && getenv("POS_CAPTURE_TEST_REF_SHORT")) {
        code = NULL;
    }
#endif
    if (code) {
        return code;
    }
    len = ppc_ref_write(&ref_now, place, ref_text, sizeof(ref_text));
    if (len < 0 || h->cap_dirfd < 0 || ppc_ref_name_of(place, name, sizeof(name)) != 0) {
        return h->cap_dirfd < 0 ? "nodir" : "io";
    }
    snprintf(part, sizeof(part), ".%s.part", name);
    (void)unlinkat(h->cap_dirfd, part, 0); /* what a helper that was killed left */
    fd = save_create(h, part);
    if (fd < 0) {
        return errno == ENOSPC ? "nospace" : "io";
    }
    while (off < len) {
        ssize_t n = write(fd, ref_text + off, (size_t)(len - off));

        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            code = errno == ENOSPC ? "nospace" : "io";
            break;
        }
        off += (int)n;
    }
    if (!code && save_sync(fd, "record") != 0) {
        code = "io";
    }
    close(fd);
    if (!code && renameat(h->cap_dirfd, part, h->cap_dirfd, name) != 0) {
        code = "io";
    }
    if (code) {
        (void)unlinkat(h->cap_dirfd, part, 0);
        return code;
    }
    (void)save_sync(h->cap_dirfd, "folder");
    return NULL;
}

static void cmd_ref_save(struct helper *h, const char *place)
{
    char line[PPC_LINE_MAX];
    const char *code = ref_put(h, place);

    LOG_INFO("capture: a reference %s%s", code ? "was not kept: " : "was kept", code ? code : "");
    out_line(h, line, ppc_evt_format_ref_saved(line, sizeof(line), place, code ? code : "ok"), 0);
}

static void ref_named(void *ctx, const struct ppc_ref_named *n)
{
    char line[PPC_LINE_MAX];

    out_line(ctx, line, ppc_evt_format_ref_name(line, sizeof(line), n), 0);
}

static void cmd_ref_compare(struct helper *h, const char *place)
{
    char line[PPC_LINE_MAX];
    struct ppc_ref_cmp c[PPC_RFR_COUNT];
    struct ppc_evt_ref r;
    const char *code = ref_of(h);
    unsigned i;

    code = code ? code : ref_load(h, place);
    memset(&r, 0, sizeof(r));
    snprintf(r.place, sizeof(r.place), "%s", place);
    if (code) {
        snprintf(r.code, sizeof(r.code), "%s", code);
        out_line(h, line, ppc_evt_format_ref_item(line, sizeof(line), &r), 0);
        return;
    }
    r.at_s = ref_then.at_s;
    r.dur_s = ref_then.dur_s;
    r.now_s = ref_now.dur_s;
    ppc_ref_compare(&ref_then, &ref_now, c);
    out_line(h, line, ppc_evt_format_ref_begin(line, sizeof(line), &r), 0);
    for (i = 0; i < PPC_RFR_COUNT; i++) {
        out_line(h, line, ppc_evt_format_ref_row(line, sizeof(line), &c[i]), 0);
    }
    ppc_ref_names(&ref_then, &ref_now, ref_named, h);
    out_line(h, line, ppc_evt_format_ref_end(line, sizeof(line)), 0);
}

static void cmd_start(struct helper *h, const struct ppc_cmd *c);

static void cmd_reopen(struct helper *h, const struct ppc_cmd *c)
{
    char dirbuf[POCKETOS_PATH_MAX];
    char json[PPC_SAVE_NAME];
    struct ppc_cmd start;
    const char *code = "nofile";
    uint64_t jsize = 0;
    int jfd;

    if (h->used) {
        say_error(h, "state", "this helper has captured once; a new capture is a new helper");
        return;
    }
    if (!ppc_save_name_ok(c->name) || ppc_record_name_of(c->name, json, sizeof(json)) != 0) {
        say_error(h, "badarg", "not a saved capture's name");
        return;
    }
    h->cap_dirfd = capture_captures_dir(ppc_captures_dir(dirbuf, sizeof(dirbuf)));
    if (h->cap_dirfd < 0) {
        say_error(h, "nodir", "the captures folder cannot be used");
        return;
    }
    h->reopen_fd = open_saved(h->cap_dirfd, c->name, REOPEN_MAX_BYTES, &h->reopen_bytes, &code);
    if (h->reopen_fd < 0) {
        LOG_WARN("capture: reopen refused (%s)", code);
        say_error(h, code, strcmp(code, "nofile") == 0     ? "the saved capture is not there"
                           : strcmp(code, "toolarge") == 0 ? "larger than a saved capture can be"
                           : strcmp(code, "notours") == 0  ? "not a file PacketShark saved"
                                                           : "not a plain file only PacketShark may write");
        close(h->cap_dirfd);
        h->cap_dirfd = -1;
        return;
    }
    /* Its record, whole, or why there is none to read. */
    h->reopen_rec = PPC_RR_NONE;
    h->reopen_rec_len = 0;
    jfd = open_saved(h->cap_dirfd, json, PPC_REPORT_MAX, &jsize, &code);
    if (jfd >= 0) {
        size_t off = 0;

        while (off < jsize) {
            ssize_t r = read(jfd, &rec_buf[off], (size_t)jsize - off);

            if (r < 0 && errno == EINTR) {
                continue;
            }
            if (r <= 0) {
                break;
            }
            off += (size_t)r;
        }
        close(jfd);
        h->reopen_rec = off == jsize ? PPC_RR_OK : PPC_RR_UNREADABLE;
        h->reopen_rec_len = off == jsize ? off : 0;
    } else if (strcmp(code, "nofile") != 0) {
        h->reopen_rec = strcmp(code, "toolarge") == 0 ? PPC_RR_TOOLARGE : PPC_RR_UNREADABLE;
    }
    h->reopen = 1;
    snprintf(h->reopen_name, sizeof(h->reopen_name), "%s", c->name);
    memset(&start, 0, sizeof(start));
    start.kind = PPC_CMD_START;
    snprintf(start.iface, sizeof(start.iface), "saved");
    start.keep = PPC_KEEP_FULL; /* every byte the file holds, and no more: what it holds is what was retained */
    start.cfilter = PPC_CFILTER_ALL;
    {
        unsigned long long size = h->reopen_bytes;

        LOG_INFO("capture: reopening a saved capture of %llu B (record %s)", size, ppc_rr_name(h->reopen_rec));
    }
    cmd_start(h, &start);
    if (!h->src_open) {
        /* START refused it (a damaged header, a link type that is not one
         * SAVE writes): nothing more is read */
        h->reopen = 0;
    }
}

/* The replay has ended: the record, parsed now that the helper is confined,
 * and checked against what the file held. */
static void say_reopened(struct helper *h)
{
    struct ppc_evt_reopened r;
    struct ppc_reread rr;
    char line[PPC_LINE_MAX];

    if (!h->reopen || h->reopen_said) {
        return;
    }
    h->reopen_said = 1;
    memset(&r, 0, sizeof(r));
    memset(&rr, 0, sizeof(rr));
    rr.status = h->reopen_rec;
    if (h->reopen_rec == PPC_RR_OK) {
        ppc_reread_parse(rec_buf, h->reopen_rec_len, h->reopen_name, &rr);
        ppc_reread_matches(&rr, h->st.seen, h->reopen_bytes);
        memset(rec_buf, 0, h->reopen_rec_len);
    }
    h->reopen_rr = rr; /* what an export says of how it was made */
    snprintf(r.name, sizeof(r.name), "%s", h->reopen_name);
    r.rec = rr.status;
    r.version = rr.version;
    r.keep = rr.status == PPC_RR_OK ? rr.keep : PPC_REOPEN_KEEP_UNKNOWN;
    r.air = rr.status == PPC_RR_OK ? rr.air : (uint8_t)h->air;
    if (rr.status == PPC_RR_OK) {
        r.losses_known = rr.losses_known;
        r.stopped_by = rr.stopped_by;
        r.frames_lost = rr.frames_lost;
        r.counted_only = rr.counted_only;
        r.held = rr.held;
        r.records_expired = rr.records_expired;
        r.bytes_expired = rr.bytes_expired;
        r.marks = rr.marks;
        r.duration_ms = rr.duration_ms;
        snprintf(r.started_utc, sizeof(r.started_utc), "%s", rr.started_utc);
        snprintf(r.iface, sizeof(r.iface), "%s", rr.iface);
    }
    LOG_INFO("capture: reopened %llu packets, record %s", (unsigned long long)h->st.seen, ppc_rr_name(r.rec));
    out_line(h, line, ppc_evt_format_reopened(line, sizeof(line), &r), 0);
}

/* ---- opening a recording (protocol 14; RECORDER.md §4, §5) ------------------------------------------- *
 *
 * `hopen` and `hwindow`: a recording, by its folder's name, read into this
 * helper as a reopened capture is (amendment 6): before the drop only its
 * folder is opened, checked as capture_rec_open_dir() says; the journal is
 * read, an interrupted recording closed (rule 68) and every segment opened
 * only by the confined helper, through that descriptor. Then the history
 * answers, and the packets a stretch still has fill the buffer, its first
 * packet never pushed out: what was read is said (`rec.window`). SAVE and
 * MARK are refused as for a reopened capture; an export works. The tables
 * are the stretch's own. */

static struct ppc_rj_seg hr_segs[PPC_HIST_SEGS];

static const char *hread_text(const char *code)
{
    return strcmp(code, "nofile") == 0     ? "the recording is not there"
           : strcmp(code, "notours") == 0  ? "not a recording PacketShark made"
           : strcmp(code, "unsafe") == 0   ? "not a plain folder only PacketShark may write"
           : strcmp(code, "busy") == 0     ? "the recording is still being written"
           : strcmp(code, "badfile") == 0  ? "its journal cannot be read"
           : strcmp(code, "toolarge") == 0 ? "its journal is larger than a recording's can be"
                                           : "the recording could not be read";
}

static void cmd_hread(struct helper *h, const struct ppc_cmd *c)
{
    char dirbuf[POCKETOS_PATH_MAX];
    const char *code = "nofile";
    struct ppc_cmd start;

    if (h->used) {
        say_error(h, "state", "this helper has captured once; a new capture is a new helper");
        return;
    }
    h->cap_dirfd = capture_captures_dir(ppc_captures_dir(dirbuf, sizeof(dirbuf)));
    if (h->cap_dirfd < 0) {
        say_error(h, "nodir", "the captures folder cannot be used");
        return;
    }
    h->hr_dirfd = capture_rec_open_dir(h->cap_dirfd, c->rec_name, &code);
    if (h->hr_dirfd < 0) {
        LOG_WARN("capture: a recording not opened (%s)", code);
        say_error(h, code, hread_text(code));
        close(h->cap_dirfd);
        h->cap_dirfd = -1;
        return;
    }
    h->hread = c->kind == PPC_CMD_HWINDOW ? HREAD_WINDOW : HREAD_OPEN;
    h->rcd_phase = PPC_RECP_READ;
    snprintf(h->rcd_name, sizeof(h->rcd_name), "%s", c->rec_name);
    h->reopen = 1;      /* a replay of what is saved: no SAVE, no MARK, nothing shed, named in an export */
    h->reopen_said = 1; /* (`rec` and `rec.window` say what it is: it has no session record) */
    snprintf(h->reopen_name, sizeof(h->reopen_name), "%s", c->rec_name);
    memset(&h->hr_feed, 0, sizeof(h->hr_feed));
    h->hr_feed.from_ms = c->h_from;
    h->hr_feed.to_ms = c->h_to;
    h->hr_feed.seq = c->seq;
    h->hr_feed.max_packets = PPC_STORE_SUMMARIES;
    h->hr_feed.max_ring = PPC_STORE_RING_BYTES;
    memset(&start, 0, sizeof(start));
    start.kind = PPC_CMD_START;
    snprintf(start.iface, sizeof(start.iface), "saved");
    start.keep = PPC_KEEP_HEADERS; /* what a recording keeps; every byte its files hold is read */
    start.cfilter = PPC_CFILTER_ALL;
    cmd_start(h, &start);
    if (h->state == PPC_STATE_IDLE) { /* refused: it said why */
        h->hread = HREAD_NONE;
        h->reopen = 0;
    }
}

static int hread_file(void *ctx, uint32_t n)
{
    const struct helper *h = ctx;
    uint64_t bytes = 0;

    return capture_rec_seg_fd(h->hr_dirfd, n, &bytes);
}

/* What the wall clock was stepped by after each file was begun: packets are
 * told by the clock as it was at the end, as SAVE tells them. */
static void hread_steps(const uint8_t *j, size_t n, struct ppc_feed_seg *seg, uint32_t nsegs)
{
    size_t at = PPC_RJ_HEAD_LEN;
    int64_t sum = 0;
    struct ppc_rj_rec r;
    uint32_t i = 0;
    int k;

    while (at < n && (k = ppc_rj_get(j + at, n - at, &r)) > 0) {
        at += (size_t)k;
        if (r.type == PPC_RJ_NOTE && r.u.note.note == PPC_RJN_CLOCK_STEP &&
            r.u.note.value > -(INT64_MAX / 2000000) && r.u.note.value < INT64_MAX / 2000000) {
            sum = (int64_t)((uint64_t)sum + (uint64_t)(r.u.note.value * 1000000));
        } else if (r.type == PPC_RJ_SEG_OPEN) {
            while (i < nsegs && seg[i].n < r.u.seg.n) {
                i++;
            }
            if (i < nsegs && seg[i].n == r.u.seg.n) {
                seg[i].shift_ns = sum;
            }
        }
    }
    for (i = 0; i < nsegs; i++) {
        seg[i].shift_ns = (int64_t)((uint64_t)sum - (uint64_t)seg[i].shift_ns);
    }
}

/* The files the journal says are kept that are not in the folder: somebody
 * removed them, over SSH say, and nothing on the card tells. The history is
 * told that they are gone, so their time is SUMMARY ONLY. In memory alone:
 * opening a recording that has its end changes no byte of it. */
static void hread_missing(struct helper *h)
{
    uint32_t n = ppc_hist_segs(h->hist, 0, UINT32_MAX, hr_segs, PPC_HIST_SEGS);
    uint32_t i;

    h->hr_missing = 0;
    h->hr_missing_packets = 0;
    for (i = 0; i < n && i < PPC_HIST_SEGS; i++) {
        int fd = hread_file(h, hr_segs[i].n);
        struct ppc_rj_rec r;

        if (fd >= 0) {
            close(fd);
            continue;
        }
        memset(&r, 0, sizeof(r));
        r.type = PPC_RJ_SEG_GONE;
        r.u.seg = hr_segs[i];
        ppc_hist_feed(h->hist, &r);
        h->hr_missing++;
        h->hr_missing_packets += hr_segs[i].packets;
    }
    if (h->hr_missing) {
        LOG_WARN("capture: %u file(s) of the recording are not there", (unsigned)h->hr_missing);
    }
}

/* The writer said that the card failed, or went without a word. What it was
 * sent after that is not there, and it left the records of it out of the
 * journal, or wrote its own of a file it had to cut. So the history is read
 * again from the journal as it is, without recovery: that is for the one who
 * opens it. When the journal has no end, this one's is told to the history
 * alone. 1 when the card has all the recording had, whole and with its end;
 * else 0. */
static int rcd_as_written(struct helper *h)
{
    struct ppc_hist *now = ppc_hist_new();
    struct ppc_evt_rec live;
    struct ppc_hist_info info;
    const char *code;
    uint64_t size = 0;
    size_t have = 0;
    uint8_t *j = NULL;
    int torn = 1;
    int whole;
    int fd = -1;

    ppc_rec_status(h->rcd, &live);
    h->hr_dirfd = capture_rec_open_dir(h->cap_dirfd, h->rcd_name, &code);
    if (h->hr_dirfd >= 0) {
        fd = open_saved(h->hr_dirfd, PPC_REC_JOURNAL_FILE, PPC_REC_JOURNAL_MAX, &size, &code);
    }
    j = fd >= 0 ? malloc((size_t)size + 1u) : NULL;
    while (j && have < size) {
        ssize_t k = read(fd, j + have, (size_t)size - have);

        if (k < 0 && errno == EINTR) {
            continue;
        }
        if (k <= 0) {
            break;
        }
        have += (size_t)k;
    }
    if (fd >= 0) {
        close(fd);
    }
    h->rcd_card_failed = 1;
    if (!now || !j || ppc_hist_load(now, j, have, &torn) == 0) {
        /* it cannot be read back either: nothing is said to be there */
        ppc_hist_free(now);
        now = NULL;
    }
    free(j);
    if (now) {
        ppc_hist_free(h->hist);
        h->hist = now;
    }
    h->hr_journal = (uint32_t)have;
    ppc_hist_info(h->hist, &info);
    whole = now && info.have_end && !torn && info.packets_kept == live.packets_kept && info.segs == live.segs;
    if (!info.have_end) {
        struct ppc_rj_rec r;

        memset(&r, 0, sizeof(r));
        r.type = PPC_RJ_END;
        r.u.end.t_ms = live.elapsed_ms;
        r.u.end.why = live.why;
        r.u.end.losses_known = !h->ev.failing;
        r.u.end.seen = h->st.seen;
        r.u.end.stored = h->st.stored;
        r.u.end.held = h->st.held;
        r.u.end.shed = h->st.shed;
        r.u.end.kdrop = h->st.kdrop;
        r.u.end.ifdrop = h->st.ifdrop;
        r.u.end.written = live.packets_written;
        r.u.end.unwritten = live.packets_unwritten;
        r.u.end.removed = live.packets_written - live.packets_kept;
        r.u.end.segments_gone = live.segs_gone;
        ppc_hist_feed(h->hist, &r);
    }
    hread_missing(h);
    return whole && h->hr_missing == 0;
}

/* After the drop: the journal into the history, and for a stretch which
 * files it is in. 0, or -1 (said why). */
static int hread_load(struct helper *h)
{
    static struct ppc_feed_seg feed[PPC_HIST_SEGS];
    struct ppc_seg_feed *d = &h->hr_feed;
    struct ppc_hist_info info;
    const char *code = "io";
    size_t len = 0;
    size_t good = 0;
    uint8_t *j = capture_rec_load(h->hr_dirfd, &len, &code);
    int torn = 0;
    uint32_t n = 0;
    uint32_t i;

    if (j) {
        good = ppc_hist_load(h->hist, j, len, &torn);
        code = "badfile";
    }
    ppc_hist_info(h->hist, &info);
    if (!good || !info.have_session) {
        free(j);
        LOG_WARN("capture: a recording not read (%s)", code);
        say_error(h, code, hread_text(code));
        return -1;
    }
    h->hr_journal = (uint32_t)good;
    hread_missing(h);
    if (info.s.cfilter < PPC_CFILTER_COUNT) {
        h->cfilter = (enum ppc_cfilter)info.s.cfilter; /* what an export says of it */
    }
    h->mirror = info.s.mirror != 0;
    if (h->hread == HREAD_WINDOW) {
        n = ppc_hist_segs(h->hist, d->from_ms, d->to_ms, hr_segs, PPC_HIST_SEGS);
        n = n < PPC_HIST_SEGS ? n : PPC_HIST_SEGS;
        for (i = 0; i < n; i++) {
            memset(&feed[i], 0, sizeof(feed[i]));
            feed[i].n = hr_segs[i].n;
            feed[i].t0_ms = hr_segs[i].t0_ms;
        }
        hread_steps(j, good, feed, n);
    }
    free(j);
    d->segs = feed;
    d->nsegs = n;
    d->open = hread_file;
    d->ctx = h;
    LOG_INFO("capture: opening a recording of %u s, %u file(s) in the stretch%s", (unsigned)(info.dur_ms / 1000u),
             (unsigned)n, info.have_recovered ? ", it was interrupted" : "");
    return 0;
}

/* An opened recording as the `rec` line says it. */
static void hread_status(struct helper *h, struct ppc_evt_rec *r)
{
    struct ppc_hist_info info;
    struct statvfs vfs;
    uint32_t n;
    uint32_t i;

    memset(r, 0, sizeof(*r));
    ppc_hist_info(h->hist, &info);
    r->roll = info.s.roll;
    r->why = info.have_end ? info.end.why : PPC_REC_END_NONE;
    r->elapsed_ms = info.dur_ms;
    r->limit_s = info.s.limit_s;
    r->budget = info.s.budget;
    r->bytes_kept = info.bytes_kept + h->hr_journal;
    r->bytes_written = (info.end.bytes_written > info.bytes_kept ? info.end.bytes_written : info.bytes_kept) + h->hr_journal;
    if (h->hr_dirfd >= 0 && fstatvfs(h->hr_dirfd, &vfs) == 0) {
        r->free_bytes = (uint64_t)vfs.f_bavail * vfs.f_frsize;
    }
    r->segs = info.segs;
    r->segs_gone = info.segs_gone;
    n = ppc_hist_segs(h->hist, 0, UINT32_MAX, hr_segs, PPC_HIST_SEGS);
    for (i = 0; i < n && i < PPC_HIST_SEGS; i++) {
        r->segs_protected += (hr_segs[i].flags & PPC_RJS_PROTECTED) != 0;
    }
    r->packets_kept = info.packets_kept;
    r->packets_written = info.packets_written;
    r->packets_unwritten = info.packets_unwritten;
    if (info.have_end) {
        /* An end counts as written what was sent. When the card failed not
         * all of that got there: what neither stands nor was removed. */
        uint64_t there = info.packets_kept + info.end.removed + h->hr_missing_packets;

        if (r->packets_written > there) {
            r->packets_unwritten += r->packets_written - there;
            r->packets_written = there;
        }
    }
    r->kept_from_ms = info.kept_from_ms;
}

static void say_rec_info(struct helper *h)
{
    char line[PPC_LINE_MAX];
    struct ppc_evt_rec_info r;

    if (ppc_hist_rec_info(h->hist, &r) == 0) {
        r.missing += h->hr_missing; /* beside those recovery found */
        out_line(h, line, ppc_evt_format_rec_info(line, sizeof(line), &r), 0);
    }
}

/* `hist`, `hevents` and `hflows`: a recording's history, while it runs,
 * after it, or of one that was opened. Built first and queued whole. */
struct hist_text {
    char buf[40 * 1024]; /* more than PPC_HIST_COLS of the longest lines */
    size_t len;
};

static int hist_put(void *ctx, const char *line, int len)
{
    struct hist_text *t = ctx;

    if (len <= 0 || t->len + (size_t)len > sizeof(t->buf)) {
        return -1;
    }
    memcpy(t->buf + t->len, line, (size_t)len);
    t->len += (size_t)len;
    return 0;
}

static void cmd_hist(struct helper *h, const struct ppc_cmd *c)
{
    static struct hist_text t;

    t.len = 0;
    if (!h->hist || ppc_hist_answer(h->hist, c, hist_put, &t) < 0) {
        say_error(h, "nohist", "there is no recording to answer for");
        return;
    }
    if (sizeof(h->out) - h->out_len < t.len) {
        say_error(h, "busy", "the answer does not fit now; ask again");
        return;
    }
    memcpy(h->out + h->out_len, t.buf, t.len);
    h->out_len += t.len;
    out_flush(h);
}

/* The stretch is in the buffer, or as much of it as goes in. */
static void say_rec_window(struct helper *h)
{
    char line[PPC_LINE_MAX];
    const struct ppc_seg_feed *d = &h->hr_feed;
    struct ppc_evt_rec_window w;
    struct ppc_evt_hist_col col;
    struct ppc_hist_info info;
    uint32_t from = d->from_ms;
    uint32_t to = d->to_ms;
    uint32_t last = d->packets ? d->last_ms + 1u : d->from_ms; /* just past its last packet */

    ppc_hist_info(h->hist, &info);
    memset(&w, 0, sizeof(w));
    w.cut = d->cut || h->reason != PPC_REASON_END; /* full, or stopped part of the way */
    w.from_ms = d->from_ms;
    w.to_ms = w.cut ? last : d->to_ms <= info.dur_ms ? d->to_ms : last > info.dur_ms ? last : info.dur_ms;
    w.packets = d->packets;
    w.files = d->files;
    w.seq = d->found;
    memset(&col, 0, sizeof(col));
    ppc_hist_cols(h->hist, &from, &to, 1, &col);
    w.state = d->missing && col.state == PPC_HS_KEPT ? PPC_HS_PARTLY : col.state; /* (gone since hread_missing() looked) */
    LOG_INFO("capture: a stretch read, packets %u files %u%s", (unsigned)w.packets, (unsigned)w.files, w.cut ? ", cut" : "");
    out_line(h, line, ppc_evt_format_rec_window(line, sizeof(line), &w), 0);
}

/* ---- pcapng (EVIDENCE OUT, protocol 13; docs/apps/packetshark/EVIDENCE.md §1) ------------------ *
 *
 * SAVE's default format. What the file says beside its packets is in
 * PacketShark's own words, never text taken from a packet (ADR-016
 * amendment 9, rules 54 to 56): the Section Header's comments say
 * what the capture kept and what the file leaves out; a packet's comments
 * name the packets before it that are not in the file, the marks it is the
 * first packet at or after, and its findings; the Interface Statistics at
 * the end are the counters the helper read, and leave out what it did not.
 * No Name Resolution Block is written. Each block is formatted into ng_buf
 * and written whole, under the part name SAVE has always used. */

#define NG_LINE 128
#define NG_SHB_LINES (12u + PPC_EV_MARKS)
#define NG_PKT_LINES (2u + PPC_EV_MARKS + PPC_SIGNAL_COUNT)
#define NG_NS 1000000000ull

static uint8_t ng_buf[PPC_PCAPNG_BLOCK_MAX];

static int save_write_all(int fd, const uint8_t *p, size_t n)
{
    while (n > 0) {
        ssize_t w = write(fd, p, n);

        if (w < 0 && errno == EINTR) {
            continue;
        }
        if (w <= 0) {
            if (w == 0) {
                errno = EIO;
            }
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

/* One block formatted into ng_buf (len, or -1 when it did not format) to
 * the file. 0, or -1 with errno. */
static int ng_put(struct helper *h, int len)
{
    if (len < 0) {
        errno = EINVAL;
        return -1;
    }
    if (save_write_all(h->save_fd, ng_buf, (size_t)len) != 0) {
        return -1;
    }
    h->save_bytes += (uint64_t)len;
    return 0;
}

/* A time in the capture as the screens write it: "04:13", "1:04:13". */
static const char *ng_elapsed(uint32_t ms, char *b, size_t n)
{
    uint32_t s = ms / 1000u;

    if (s >= 3600u) {
        snprintf(b, n, "%u:%02u:%02u", (unsigned)(s / 3600u), (unsigned)(s / 60u % 60u), (unsigned)(s % 60u));
    } else {
        snprintf(b, n, "%02u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
    }
    return b;
}

/* The capture filter as setup names it (the app's words, psk_model.c). */
static const char *ng_cfilter_words(enum ppc_cfilter f)
{
    static const char *const words[PPC_CFILTER_COUNT] = { "EVERYTHING", "IP AND ARP", "DNS AND DHCP",
                                                          "NOT MY SSH (SSH to and from this device left out)" };

    return (unsigned)f < PPC_CFILTER_COUNT ? words[f] : words[0];
}

/* The marks the capture holds, oldest first, none placed yet. */
static void ng_marks_held(struct helper *h)
{
    uint32_t first = 0;
    uint32_t last = 0;
    uint32_t id;

    h->save_nmarks = 0;
    if (!h->ev_ready || ppc_evid_ids(&h->ev, &first, &last) == 0) {
        return;
    }
    for (id = first; id != 0 && id <= last && h->save_nmarks < PPC_EV_MARKS; id++) {
        const struct ppc_ev_mark *m = ppc_evid_get(&h->ev, id);

        if (m) {
            h->save_mark_id[h->save_nmarks] = m->id;
            h->save_mark_ms[h->save_nmarks] = m->at_ms;
            h->save_mark_seq[h->save_nmarks] = 0;
            h->save_nmarks++;
        }
    }
}

/* What a file or a stream says of its source: the mode, the interface and
 * its medium, where losses are counted and where not (R3). */
static unsigned ng_source_lines(const struct helper *h, char (*l)[NG_LINE])
{
    const char *p = "PacketShark: ";
    int losses_known = h->ev_ready ? !h->ev.failing : 1;
    unsigned n = 0;

    if (h->keep == PPC_KEEP_FULL) {
        snprintf(l[n++], NG_LINE, "%sFULL: every byte captured of each frame, payload included", p);
    } else {
        snprintf(l[n++], NG_LINE, "%sHEADERS: headers and network plumbing only, no payload", p);
    }
    if (h->air && h->keep != PPC_KEEP_FULL) {
        snprintf(l[n++], NG_LINE, "%sAIR: each network name is replaced by the session's pseudonym of it", p);
    }
    if (!h->src.live) {
        snprintf(l[n++], NG_LINE, "%sa replayed or generated source, not an interface; %s", p,
                 h->air ? "802.11 with radiotap" : "Ethernet");
    } else {
        snprintf(l[n++], NG_LINE, "%sinterface %s, %s", p, ppc_iface_ok(h->iface) ? h->iface : "-",
                 h->air        ? "AIR: 802.11 monitor with radiotap"
                 : h->wireless ? "Wi-Fi in managed mode"
                               : "Ethernet");
    }
    if (!h->src.live) {
        snprintf(l[n++], NG_LINE, "%sa replay: no loss is counted", p);
    } else {
        snprintf(l[n++], NG_LINE, "%slosses are counted at the capture socket only", p);
        snprintf(l[n++], NG_LINE, "%slosses before the socket are not counted: %s%sNIC, driver, bus", p,
                 h->air || h->wireless ? "radio, " : "", h->promisc ? "mirror source, " : "");
        if (!losses_known) {
            snprintf(l[n++], NG_LINE, "%sthe last reading of the loss counters failed: losses are not known", p);
        }
    }
    return n;
}

/* The Section Header's lines: the capture's mode, its interface and
 * medium, where losses are counted and where not (R3, as the record says
 * it), what was counted and not stored, HOLD, what left the buffer before
 * the file was written, the capture filter, and the marks no packet of
 * the file comes at or after. left and empty: the packets of the capture
 * that are not in the file. */
static unsigned ng_section_lines(const struct helper *h, char (*l)[NG_LINE], uint32_t left, uint32_t empty)
{
    const char *p = "PacketShark: ";
    unsigned n = ng_source_lines(h, l);
    unsigned i;

    snprintf(l[n++], NG_LINE, "%s%llu %s counted but not stored: the capture fell behind", p,
             (unsigned long long)h->st.shed, h->st.shed == 1 ? "frame was" : "frames were");
    if (h->st.held > 0) {
        snprintf(l[n++], NG_LINE, "%sHOLD: %llu %s counted, not stored", p, (unsigned long long)h->st.held,
                 h->st.held == 1 ? "frame was" : "frames were");
    }
    snprintf(l[n++], NG_LINE, "%s%u %s of this capture left the buffer before this file was written: not in it", p,
             (unsigned)left, left == 1 ? "packet" : "packets");
    if (empty > 0) {
        snprintf(l[n++], NG_LINE, "%s%u %s no bytes stored: not in this file", p, (unsigned)empty,
                 empty == 1 ? "packet had" : "packets had");
    }
    snprintf(l[n++], NG_LINE, "%scapture filter: %s", p, ng_cfilter_words(h->cfilter));
    for (i = 0; i < h->save_nmarks && n < NG_SHB_LINES; i++) {
        char t[24];

        if (h->save_mark_seq[i] == 0) {
            snprintf(l[n++], NG_LINE, "%sMARK %u \xc2\xb7 %s into the capture: after the last packet in this file", p,
                     (unsigned)h->save_mark_id[i], ng_elapsed(h->save_mark_ms[i], t, sizeof(t)));
        }
    }
    return n;
}

/* LIVE TO WIRESHARK: how the stream begins. 0, or -1. */
static int live_begin(struct helper *h)
{
    static char lines[NG_SHB_LINES][NG_LINE];
    const char *lp[NG_SHB_LINES];
    char os[64];
    char appl[80];
    char preset[160];
    char expr[PPC_LIVE_EXPR + 180];
    struct ppc_pcapng_section s;
    struct ppc_pcapng_iface ifc;
    unsigned n = ng_source_lines(h, lines);
    unsigned i;

    snprintf(lines[n++], NG_LINE, "PacketShark: capture filter: %s", ng_cfilter_words(h->cfilter));
    snprintf(lines[n++], NG_LINE, "PacketShark: sent live, as it is captured; a gap is said by the packet after it");
    if (h->src.live) {
        snprintf(lines[n++], NG_LINE, "PacketShark: %s",
                 strncmp(h->live_not, "not (", 5) == 0 ? "the SSH connection this stream goes over is left out"
                                                       : "every SSH connection (TCP port 22) is left out");
    }
    for (i = 0; i < n; i++) {
        lp[i] = lines[i];
    }
    snprintf(os, sizeof(os), "Doors %s", pocketlog_version());
    snprintf(appl, sizeof(appl), "PacketShark %s (protocol %d)", pocketlog_version(), PPC_PROTO_VERSION);
    memset(&s, 0, sizeof(s));
    s.os = os;
    s.appl = appl;
    s.comments = lp;
    s.ncomments = n;
    memset(&ifc, 0, sizeof(ifc));
    ifc.linktype = PPC_PCAP_LINKTYPE_ETHERNET;
    ifc.snaplen = SAVE_SNAPLEN;
    ifc.name = h->src.live && ppc_iface_ok(h->iface) ? h->iface : NULL;
    ifc.description = h->keep == PPC_KEEP_FULL ? "FULL" : "HEADERS";
    if (h->src.live) {
        ppc_cfilter_expr(h->cfilter, NULL, preset, sizeof(preset));
        snprintf(expr, sizeof(expr), "%s%s%s%s", preset[0] ? "(" : "", preset, preset[0] ? ") and " : "", h->live_not);
        ifc.filter = expr;
    }
    return ppc_live_begin(&live_q, &s, &ifc);
}

/* The Section Header and the Interface Description. 0, or -1 with errno. */
static int ng_begin(struct helper *h, uint32_t left, uint32_t empty)
{
    static char lines[NG_SHB_LINES][NG_LINE];
    const char *lp[NG_SHB_LINES];
    char os[64];
    char appl[80];
    char expr[160];
    struct ppc_pcapng_section s;
    struct ppc_pcapng_iface ifc;
    unsigned n = ng_section_lines(h, lines, left, empty);
    unsigned i;

    for (i = 0; i < n; i++) {
        lp[i] = lines[i];
    }
    snprintf(os, sizeof(os), "Doors %s", pocketlog_version());
    snprintf(appl, sizeof(appl), "PacketShark %s (protocol %d)", pocketlog_version(), PPC_PROTO_VERSION);
    memset(&s, 0, sizeof(s));
    s.os = os;
    s.appl = appl;
    s.comments = lp;
    s.ncomments = n;
    if (ng_put(h, ppc_pcapng_section(ng_buf, sizeof(ng_buf), &s)) != 0) {
        return -1;
    }
    memset(&ifc, 0, sizeof(ifc));
    ifc.linktype = (uint16_t)(h->air ? PPC_PCAP_LINKTYPE_RADIOTAP : PPC_PCAP_LINKTYPE_ETHERNET);
    ifc.snaplen = SAVE_SNAPLEN;
    ifc.name = h->src.live && ppc_iface_ok(h->iface) ? h->iface : NULL;
    ifc.description = h->keep == PPC_KEEP_FULL ? "FULL" : "HEADERS";
    /* The capture filter's expression when it is the one the source
     * applied: NOT MY SSH's named the interface's address at START, which
     * the helper does not keep, so its section comment names it instead. */
    if (h->cfilter == PPC_CFILTER_IP || h->cfilter == PPC_CFILTER_NAMES) {
        ifc.filter = ppc_cfilter_expr(h->cfilter, NULL, expr, sizeof(expr));
    }
    return ng_put(h, ppc_pcapng_iface(ng_buf, sizeof(ng_buf), &ifc));
}

/* One packet: its stored bytes, its direction when the record knows it,
 * and its comments. 0, or -1 with errno. */
static int ng_packet(struct helper *h, const struct ppc_record *r, const uint8_t *bytes, uint32_t len)
{
    static char cl[NG_PKT_LINES][NG_LINE];
    const char *cp[NG_PKT_LINES];
    const char *p = "PacketShark: ";
    uint64_t ts = ppc_timebase_wall(&h->tb, r->rel_ns);
    unsigned nc = 0;
    unsigned i;

    if (h->save_gap) {
        snprintf(cl[nc++], NG_LINE, "%s%u %s not in this file: %s the buffer", p, (unsigned)h->save_gap,
                 h->save_gap == 1 ? "packet before this one is" : "packets before this one are",
                 h->save_gap == 1 ? "it left" : "they left");
    }
    if (h->save_gap_empty) {
        snprintf(cl[nc++], NG_LINE, "%s%u %s not in this file: no bytes of %s stored", p, (unsigned)h->save_gap_empty,
                 h->save_gap_empty == 1 ? "packet before this one is" : "packets before this one are",
                 h->save_gap_empty == 1 ? "it were" : "them were");
    }
    for (i = 0; i < h->save_nmarks; i++) {
        char t[24];

        if (h->save_mark_seq[i] == r->seq) {
            snprintf(cl[nc++], NG_LINE, "%sMARK %u \xc2\xb7 %s into the capture", p, (unsigned)h->save_mark_id[i],
                     ng_elapsed(h->save_mark_ms[i], t, sizeof(t)));
        }
    }
    if (!h->air && !(r->flags & PPC_F_AIR)) {
        /* AIR names no finding (ADR-016 amendment 4, rule 29) */
        for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
            if (ppc_sig_findings(r->signal) & (1u << i)) {
                snprintf(cl[nc++], NG_LINE, "%s%s", p, ppc_signal_name(i));
            }
        }
    }
    for (i = 0; i < nc; i++) {
        cp[i] = cl[i];
    }
    if (ng_put(h, ppc_pcapng_packet(ng_buf, sizeof(ng_buf), ts, bytes, len, r->wire_len, ppc_pcapng_dir_of(r->flags),
                                    cp, nc)) != 0) {
        return -1;
    }
    h->save_gap = 0;
    h->save_gap_empty = 0;
    h->save_last_ns = ts;
    return 0;
}

/* The Interface Statistics, at the end: the capture's start and end on the
 * wall clock (when it was set), the frames it saw, the drops the kernel's
 * socket and the interface reported (a live capture whose counters were
 * last read), and the packets in this file. 0, or -1 with errno. */
static int ng_end(struct helper *h)
{
    struct ppc_pcapng_stats st;
    int clock = h->start_wall_s != 0 && h->stop_wall_s != 0;
    int losses_known = h->ev_ready ? !h->ev.failing : 1;

    memset(&st, 0, sizeof(st));
    st.start_ns = clock ? h->start_wall_s * NG_NS : 0;
    st.end_ns = clock ? h->stop_wall_s * NG_NS : 0;
    st.ifrecv = h->st.seen;
    st.have_ifrecv = 1;
    if (h->src.live && losses_known) {
        st.ifdrop = h->st.ifdrop;
        st.osdrop = h->st.kdrop;
        st.have_ifdrop = 1;
        st.have_osdrop = 1;
    }
    st.usrdeliv = h->save_done;
    st.have_usrdeliv = 1;
    return ng_put(h, ppc_pcapng_stats(ng_buf, sizeof(ng_buf), st.end_ns ? st.end_ns : h->save_last_ns, &st));
}

static unsigned bits6(unsigned v)
{
    unsigned n = 0;

    for (v &= PPC_SIG_FINDINGS_ALL; v; v &= v - 1u) {
        n++;
    }
    return n;
}

/* `save [pcapng|pcap]`: the stopped capture's packets, as they are in the
 * buffer, to one new capture file in the captures folder - pcapng unless
 * classic pcap is asked for: 0700 folder, 0600 file, written under another
 * name and renamed when whole, never over a file that is there. Its session
 * record (R1.0) goes beside it the same way. */
static void cmd_save(struct helper *h, const struct ppc_cmd *c)
{
    struct statvfs vfs;
    uint64_t need;
    uint64_t lead_ns;
    uint32_t seq;
    uint32_t left;
    uint32_t empty = 0;
    int ng = c->save_format != PPC_XF_PCAP;
    int gap;

    if (h->state != PPC_STATE_STOPPED || !h->store_ready || h->save_fd >= 0 || h->xp_active) {
        say_error(h, "state", "only a stopped capture can be saved, and not while an export is written");
        return;
    }
    if (h->reopen) {
        /* R5: it is saved already; a reopened capture writes nothing */
        say_saved(h, PPC_SAVE_FAIL, "reopened", 0);
        return;
    }
    h->save_done = 0;
    h->save_total = 0;
    h->save_bytes = 0;
    h->save_name[0] = '\0';
    h->rec_ready = 0;
    h->rec_bytes = 0;
    h->save_fmt = ng ? PPC_XF_PCAPNG : PPC_XF_PCAP;
    h->save_gap = h->store.first_seq > 1 ? h->store.first_seq - 1u : 0; /* expired before SAVE */
    h->save_gap_empty = 0;
    h->save_last_ns = 0;
    ng_marks_held(h);
    left = h->save_gap;
    gap = left > 0;
    need = ng ? SAVE_NG_FIXED : PPC_PCAP_HEADER_LEN;
    lead_ns = (uint64_t)(h->ev_lead_set ? h->ev_lead_ms : 0) * 1000000u;
    for (seq = h->store.first_seq; seq != 0 && seq <= h->store.last_seq; seq++) {
        const struct ppc_record *r = ppc_store_get(&h->store, seq);
        unsigned i;

        if (!save_writes(h, r)) {
            gap = 1;
            if (r && r->cap_len == 0) {
                empty++;
            } else {
                left++;
            }
            continue;
        }
        h->save_total++;
        if (!ng) {
            need += PPC_PCAP_RECORD_HEADER_LEN + r->cap_len;
            continue;
        }
        need += SAVE_NG_PACKET + r->cap_len + bits6(r->signal) * SAVE_NG_FINDING + (gap ? 2u * SAVE_NG_GAP : 0u);
        gap = 0;
        /* a mark is said on the first written packet at or after it */
        for (i = 0; i < h->save_nmarks; i++) {
            if (h->save_mark_seq[i] == 0 && lead_ns + r->rel_ns >= (uint64_t)h->save_mark_ms[i] * 1000000u) {
                h->save_mark_seq[i] = seq;
            }
        }
    }
    if (h->save_total == 0) {
        say_saved(h, PPC_SAVE_FAIL, "empty", 0);
        return;
    }
    if (h->cap_dirfd < 0) {
        LOG_WARN("capture: the captures folder cannot be used");
        say_saved(h, PPC_SAVE_FAIL, "nodir", 0);
        return;
    }
    /* Room for the capture, its record at its largest, and the margin. */
    if (fstatvfs(h->cap_dirfd, &vfs) == 0 &&
        (uint64_t)vfs.f_bavail * vfs.f_frsize < need + PPC_REPORT_MAX + SAVE_MARGIN) {
        say_saved(h, PPC_SAVE_FAIL, "nospace", 0);
        return;
    }
    if (save_pick_name(h) != 0) {
        say_saved(h, PPC_SAVE_FAIL, "name", 0);
        return;
    }
    h->save_fd = save_create(h, h->save_part);
    if (h->save_fd < 0) {
        save_abort(h, "io");
        return;
    }
    if (ng) {
        if (ng_begin(h, left, empty) != 0) {
            save_abort(h, errno == ENOSPC ? "nospace" : "io");
            return;
        }
    } else {
        if (ppc_pcap_write_header_linktype(h->save_fd, SAVE_SNAPLEN,
                                           h->air ? PPC_PCAP_LINKTYPE_RADIOTAP : PPC_PCAP_LINKTYPE_ETHERNET) != 0) {
            save_abort(h, "io");
            return;
        }
        h->save_bytes = PPC_PCAP_HEADER_LEN;
    }
    h->save_next = h->store.first_seq;
    h->save_last = h->store.last_seq;
    h->state = PPC_STATE_SAVING;
    LOG_INFO("capture: saving %u packets as %s", (unsigned)h->save_total, ng ? "pcapng" : "pcap");
    say_state(h);
    say_saved(h, PPC_SAVE_RUN, h->save_name, 0);
}

/* ---- the session record (R1.0) ------------------------------------------------------------ *
 *
 * Built in two passes of the same writer over the same tables, once the
 * capture file is whole: the first lists the packets the record names, the
 * second writes it with each one's place in the file. Nothing in it is
 * kept after SAVE; nothing of it is logged. */

static uint32_t rec_refs[PPC_REPORT_REFS];
static uint32_t rec_frame[PPC_REPORT_REFS]; /* 0: not in the file */
static unsigned rec_nrefs;
static int rec_trouble;      /* a reference the first pass did not list, or too many */
static char rec_buf[PPC_REPORT_MAX];

static void rec_collect(void *ctx, uint32_t seq, struct ppc_report_ref *out)
{
    (void)ctx;
    out->where = PPC_RW_EXPIRED;
    out->frame = 0;
    if (rec_nrefs < PPC_REPORT_REFS) {
        rec_refs[rec_nrefs++] = seq;
    } else {
        rec_trouble = 1;
    }
}

/* Shell sort, in place. Not qsort(): glibc's may ask the kernel how much
 * memory there is, a call the system call filter does not allow. */
static void u32_sort(uint32_t *v, unsigned n)
{
    static const unsigned gaps[] = { 701, 301, 132, 57, 23, 10, 4, 1 };
    unsigned g;

    for (g = 0; g < sizeof(gaps) / sizeof(gaps[0]); g++) {
        unsigned gap = gaps[g];
        unsigned i;

        for (i = gap; i < n; i++) {
            uint32_t t = v[i];
            unsigned j = i;

            while (j >= gap && v[j - gap] > t) {
                v[j] = v[j - gap];
                j -= gap;
            }
            v[j] = t;
        }
    }
}

static void rec_locate(void *ctx, uint32_t seq, struct ppc_report_ref *out)
{
    const struct helper *h = ctx;
    unsigned lo = 0;
    unsigned hi = rec_nrefs;

    out->where = PPC_RW_EXPIRED;
    out->frame = 0;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;

        if (rec_refs[mid] < seq) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo >= rec_nrefs || rec_refs[lo] != seq) {
        rec_trouble = 1;
        return;
    }
    if (rec_frame[lo]) {
        out->where = PPC_RW_IN_FILE;
        out->frame = rec_frame[lo];
    } else if (h->store_ready && ppc_store_get(&h->store, seq)) {
        out->where = PPC_RW_NOT_IN_FILE;
    }
}

static void rec_input(struct helper *h, struct ppc_report_in *in, ppc_report_locate_fn fn)
{
    memset(in, 0, sizeof(*in));
    in->format = h->save_fmt;
    in->in_file = h->save_done;
    in->pcap_bytes = h->save_bytes;
    in->version = pocketlog_version();
    in->build = POCKETOS_BUILD_ID;
    in->air = h->air;
    in->gateway = h->have_gw ? h->gw_ip : NULL;
    in->iface = h->iface; /* what the person chose; AIR's monitor interface is the tuner's own */
    in->speed = h->speed;
    in->keep = h->keep;
    in->cfilter = h->cfilter;
    in->promisc = h->promisc;
    in->mirror = h->mirror;
    in->copies = h->mirror ? mirror_seen.copies : 0;
    in->live_out = h->live_state != PPC_LIVE_NONE;
    in->wireless = h->wireless;
    in->limit_s = h->limit_s;
    in->plan = h->air ? &h->plan : NULL;
    in->replay = !h->src.live;
    in->clock_set = h->start_wall_s != 0 && h->stop_wall_s != 0;
    in->start_wall_s = h->start_wall_s;
    in->stop_wall_s = h->stop_wall_s;
    in->clock_steps = h->tb.steps;
    in->duration_ms = h->frozen_ms;
    in->reason = h->reason;
    in->lead_ms = h->ev_lead_set ? h->ev_lead_ms : 0;
    in->losses_known = h->ev_ready ? !h->ev.failing : 1;
    in->st = &h->st;
    in->store = h->store_ready ? &h->store : NULL;
    in->sig = h->sig_ready ? &h->sig : NULL;
    in->net = h->net_ready ? &h->net : NULL;
    in->port = h->port;
    in->flow = h->flow;
    in->ev = h->ev_ready ? &h->ev : NULL;
    in->intl = h->in_ready ? &h->intl : NULL;
    in->airt = h->air_ready ? &h->airt : NULL;
    in->locate = fn;
    in->ctx = h;
}

/* The record into rec_buf: its length, or -1 with *code why not. */
static int rec_build(struct helper *h, const char **code)
{
    static char stem[PPC_SAVE_NAME];
    struct ppc_report_in in;
    const char *dot = strrchr(h->save_name, '.'); /* ".pcapng" or ".pcap" */
    uint32_t seq;
    uint32_t frame = 0;
    unsigned i = 0;
    unsigned u;
    int len;

    snprintf(stem, sizeof(stem), "%.*s", dot ? (int)(dot - h->save_name) : 0, h->save_name);
    rec_nrefs = 0;
    rec_trouble = 0;
    rec_input(h, &in, rec_collect);
    in.stem = stem;
    if (ppc_report_write(&in, rec_buf, sizeof(rec_buf)) < 0) {
        *code = "toolarge";
        return -1;
    }
    /* The packets it names, once each, in order; then where each is in the
     * file, by the rule SAVE wrote it by. */
    u32_sort(rec_refs, rec_nrefs);
    for (u = 0; u < rec_nrefs; u++) {
        if (i == 0 || rec_refs[i - 1] != rec_refs[u]) {
            rec_refs[i++] = rec_refs[u];
        }
    }
    rec_nrefs = i;
    memset(rec_frame, 0, sizeof(rec_frame));
    i = 0;
    for (seq = h->store.first_seq; seq != 0 && seq <= h->store.last_seq; seq++) {
        int written = save_writes(h, ppc_store_get(&h->store, seq));

        if (written) {
            frame++;
        }
        while (i < rec_nrefs && rec_refs[i] < seq) {
            i++;
        }
        if (i < rec_nrefs && rec_refs[i] == seq && written) {
            rec_frame[i] = frame;
        }
    }
    if (frame != h->save_done || rec_trouble) {
        *code = "refs";
        return -1;
    }
    rec_input(h, &in, rec_locate);
    in.stem = stem;
    len = ppc_report_write(&in, rec_buf, sizeof(rec_buf));
    if (len < 0 || rec_trouble) {
        *code = len < 0 ? "toolarge" : "refs";
        return -1;
    }
    return len;
}

/* The record, whole and synced, under its part name: 0, or -1 with *code
 * (nothing is left behind then). */
static int rec_write(struct helper *h, const char **code)
{
    int len = rec_build(h, code);
    size_t off = 0;
    int fd;

    if (len < 0) {
        return -1;
    }
#if POS_CAPTURE_TEST_HOOKS
    {
        /* POS_CAPTURE_TEST_RECORD_FAIL=nospace|io: the record's write
         * fails as a full or broken disk makes it. */
        const char *t = getenv("POS_CAPTURE_TEST_RECORD_FAIL");

        if (t && (strcmp(t, "nospace") == 0 || strcmp(t, "io") == 0)) {
            *code = t[0] == 'n' ? "nospace" : "io";
            fd = save_create(h, h->rec_part);
            if (fd >= 0) {
                if (write(fd, rec_buf, (size_t)len / 2) < 0) {
                    *code = "io";
                }
                close(fd);
                unlinkat(h->cap_dirfd, h->rec_part, 0);
            }
            return -1;
        }
    }
#endif
    fd = save_create(h, h->rec_part);
    if (fd < 0) {
        *code = "io";
        return -1;
    }
    while (off < (size_t)len) {
        ssize_t w = write(fd, rec_buf + off, (size_t)len - off);

        if (w < 0 && errno == EINTR) {
            continue;
        }
        if (w <= 0) {
            *code = w < 0 && errno == ENOSPC ? "nospace" : "io";
            close(fd);
            unlinkat(h->cap_dirfd, h->rec_part, 0);
            return -1;
        }
        off += (size_t)w;
    }
    if (save_sync(fd, "record") != 0) {
        *code = errno == ENOSPC ? "nospace" : "io";
        close(fd);
        unlinkat(h->cap_dirfd, h->rec_part, 0);
        return -1;
    }
    if (close(fd) != 0) {
        *code = errno == ENOSPC ? "nospace" : "io";
        unlinkat(h->cap_dirfd, h->rec_part, 0);
        return -1;
    }
    h->rec_ready = 1;
    h->rec_bytes = (uint64_t)len;
    return 0;
}

static void say_record(struct helper *h, int written, const char *name_or_code)
{
    char line[PPC_LINE_MAX];

    out_line(h, line, ppc_evt_format_record(line, sizeof(line), written, written ? h->rec_bytes : 0, name_or_code), 0);
}

/* One batch of the file. The loop calls this each turn while a save runs. */
static void save_step(struct helper *h)
{
    static uint8_t bytes[65536];
    const char *rec_code = NULL;
    uint32_t n = 0;

    while (h->save_next != 0 && h->save_next <= h->save_last && n < SAVE_BATCH) {
        const struct ppc_record *r = ppc_store_get(&h->store, h->save_next++);
        uint32_t len;

        n++;
        if (!r || r->cap_len == 0) {
            /* not in the file: the next written packet's comment says so */
            if (r) {
                h->save_gap_empty++;
            } else {
                h->save_gap++;
            }
            continue;
        }
        len = ppc_store_copy(&h->store, r, bytes, sizeof(bytes));
        if (len == 0) {
            h->save_gap++; /* its bytes left the buffer */
            continue;
        }
        if (h->air && h->air_ready && h->keep != PPC_KEEP_FULL) {
            /* A HEADERS export keeps no network name: each becomes the
             * session's pseudonym of it (rule 26). FULL keeps them, as its
             * confirmation says. */
            ppc_air_export(&h->airt, bytes, len);
        }
#if POS_CAPTURE_TEST_HOOKS
        /* POS_CAPTURE_TEST_CAPTURE_FAIL=nospace: the disk fills halfway
         * through the capture's file. */
        if (h->save_done * 2u >= h->save_total && getenv("POS_CAPTURE_TEST_CAPTURE_FAIL") &&
            strcmp(getenv("POS_CAPTURE_TEST_CAPTURE_FAIL"), "nospace") == 0) {
            save_abort(h, "nospace");
            return;
        }
#endif
        if (h->save_fmt == PPC_XF_PCAPNG) {
            if (ng_packet(h, r, bytes, len) != 0) {
                save_abort(h, errno == ENOSPC ? "nospace" : "io");
                return;
            }
        } else {
            if (ppc_pcap_write_record(h->save_fd, ppc_timebase_wall(&h->tb, r->rel_ns), bytes, len, r->wire_len) != 0) {
                save_abort(h, errno == ENOSPC ? "nospace" : "io");
                return;
            }
            h->save_bytes += PPC_PCAP_RECORD_HEADER_LEN + len;
        }
        h->save_done++;
    }
    if (h->save_next != 0 && h->save_next <= h->save_last) {
        say_saved(h, PPC_SAVE_RUN, h->save_name, 1);
        return;
    }
    /* pcapng ends with what the capture counted (its statistics) */
    if (h->save_fmt == PPC_XF_PCAPNG && ng_end(h) != 0) {
        save_abort(h, errno == ENOSPC ? "nospace" : "io");
        return;
    }
    /* Crash consistency (R3). The order: the capture's part synced, the
     * record's part written and synced, the capture renamed, the record
     * renamed, then the folder synced so both names outlive a power cut.
     * What a crash can leave: parts only (removed by a later START, see
     * parts_sweep), or the capture under its name with the record's part
     * (a capture without a record, as when the record fails), or both.
     * Never a record without its capture, never a final name on a file that
     * is not whole. */
    if (save_sync(h->save_fd, "capture") != 0) {
        close(h->save_fd);
        h->save_fd = -1;
        unlinkat(h->cap_dirfd, h->save_part, 0);
        save_abort(h, "io");
        return;
    }
    if (close(h->save_fd) != 0) {
        h->save_fd = -1;
        unlinkat(h->cap_dirfd, h->save_part, 0);
        save_abort(h, "io");
        return;
    }
    h->save_fd = -1;
    /* The record, whole, before either file takes its name. A record that
     * cannot be written does not cost the capture: it is saved, and the
     * app is told the record is not there and why. */
    if (rec_write(h, &rec_code) != 0) {
        LOG_WARN("capture: session record not written (%s)", rec_code ? rec_code : "io");
    }
    if (save_publish(h->cap_dirfd, h->save_part, h->save_path) != 0) {
        int taken = errno == EEXIST;

        unlinkat(h->cap_dirfd, h->save_part, 0);
        save_abort(h, taken ? "name" : "io");
        return;
    }
    if (h->rec_ready) {
        h->rec_ready = 0;
        if (save_publish(h->cap_dirfd, h->rec_part, h->rec_name) != 0) {
            unlinkat(h->cap_dirfd, h->rec_part, 0);
            rec_code = "io";
            h->rec_bytes = 0;
        } else {
            rec_code = NULL;
        }
    }
    /* The names, durable. A folder that cannot be synced may lose them at
     * a power cut while the app said SAVED: so it is a failed save, and
     * what was published is taken back, as any failed save leaves nothing. */
    if (save_sync(h->cap_dirfd, "folder") != 0) {
        unlinkat(h->cap_dirfd, h->save_path, 0);
        if (!rec_code) {
            unlinkat(h->cap_dirfd, h->rec_name, 0);
        }
        (void)fsync(h->cap_dirfd);
        h->rec_bytes = 0;
        save_abort(h, "io");
        return;
    }
    h->state = PPC_STATE_STOPPED;
    snprintf(h->xp_source, sizeof(h->xp_source), "%s", h->save_name); /* what an export names as its source */
    {
        unsigned long long size = h->save_bytes;

        unsigned long long rec_size = h->rec_bytes;

        LOG_INFO("capture: saved %u packets in a file of %llu B", (unsigned)h->save_done, size);
        if (!rec_code) {
            LOG_INFO("capture: session record of %llu B", rec_size);
        }
    }
    say_state(h);
    say_record(h, rec_code == NULL, rec_code ? rec_code : h->rec_name);
    say_saved(h, PPC_SAVE_DONE, h->save_name, 0);
}

/* ---- exports (EVIDENCE OUT, protocol 13; docs/apps/packetshark/EVIDENCE.md §3) ------------------ *
 *
 * `xcount` and `export` of a stopped or reopened capture (ADR-016
 * amendment 9, rule 53): never while capturing or saving, one at
 * a time. The engine (ppc_export.h) reads the helper's tables and writes to
 * one descriptor; everything about the file is SAVE's: a name this helper
 * makes, a part file made through the captures folder's descriptor
 * (save_create), written a batch a turn, synced, renamed without replacing,
 * the folder synced. A failure, `quit`, `discard`, a signal or the shell
 * going removes the part file. Nothing about it is logged but its counts. */

#define XP_BATCH 1024u

static struct ppc_export xp;           /* the engine and its buffers */
static struct ppc_export_view xp_view; /* what it reads: the helper's tables */

/* How a reopened capture or an opened recording was made, for an export
 * (audit H2): from its record or journal, each figure it lacks unknown. */
static struct ppc_export_orig xp_orig;

static void xp_orig_fill(struct helper *h)
{
    struct ppc_export_orig *o = &xp_orig;

    memset(o, 0, sizeof(*o));
    o->keep = o->cfilter = o->live = o->promisc = o->losses_known = PPC_XO_UNKNOWN;
    if (h->hread != HREAD_NONE && h->hist) {
        struct ppc_hist_info in;
        uint64_t from = 0;
        uint64_t to;

        ppc_hist_info(h->hist, &in);
        if (!in.have_session) {
            return;
        }
        o->known = 1;
        o->recording = 1;
        o->keep = PPC_KEEP_HEADERS; /* a recording keeps headers only (amendment 10) */
        o->cfilter = in.s.cfilter < PPC_CFILTER_COUNT ? in.s.cfilter : PPC_XO_UNKNOWN;
        o->live = in.s.live ? 1 : 0;
        o->promisc = in.s.mirror;
        snprintf(o->iface, sizeof(o->iface), "%s", in.s.iface);
        to = in.dur_ms;
        if (h->hread == HREAD_WINDOW) {
            /* the stretch that was opened, inside the recording */
            from = h->hr_feed.from_ms < to ? h->hr_feed.from_ms : to;
            to = h->hr_feed.to_ms < to ? h->hr_feed.to_ms : to;
        }
        if (in.s.start_wall_ns) {
            o->start_wall_s = (in.s.start_wall_ns + from * 1000000u) / 1000000000u;
            o->stop_wall_s = (in.s.start_wall_ns + to * 1000000u + 999999999u) / 1000000000u;
        }
        o->have_duration = 1;
        o->duration_ms = to - from;
        /* its losses are the history's, minute by minute (HISTORY): not one figure */
        return;
    }
    if (h->reopen_rr.status != PPC_RR_OK) {
        return;
    }
    o->known = 1;
    o->keep = h->reopen_rr.keep;
    o->cfilter = h->reopen_rr.cfilter;
    o->live = h->reopen_rr.live;
    o->promisc = h->reopen_rr.promisc;
    o->losses_known = h->reopen_rr.losses_known ? 1 : 0;
    snprintf(o->iface, sizeof(o->iface), "%s", h->reopen_rr.iface);
    o->start_wall_s = h->reopen_rr.start_wall_s;
    o->stop_wall_s = h->reopen_rr.stop_wall_s;
    o->have_duration = 1;
    o->duration_ms = h->reopen_rr.duration_ms;
    o->have_counts = 1;
    o->frames_seen = h->reopen_rr.frames_seen;
    o->kernel_dropped = h->reopen_rr.kernel_dropped;
    o->interface_dropped = h->reopen_rr.interface_dropped;
    o->counted_only = h->reopen_rr.counted_only;
    o->held = h->reopen_rr.held;
}

static void xp_view_fill(struct helper *h)
{
    struct ppc_export_view *v = &xp_view;

    memset(v, 0, sizeof(*v));
    v->store = h->store_ready ? &h->store : NULL;
    v->st = &h->st;
    v->tb = &h->tb;
    v->sig = h->sig_ready ? &h->sig : NULL;
    v->net = h->net_ready ? &h->net : NULL;
    v->port = h->port;
    v->flow = h->flow;
    v->ev = h->ev_ready ? &h->ev : NULL;
    v->airt = h->air_ready ? &h->airt : NULL;
    v->keep = h->keep;
    v->air = h->air;
    v->iface = h->iface; /* what the person chose; written only for a live interface */
    v->live = h->src.live;
    v->wireless = h->wireless;
    v->promisc = h->promisc;
    v->cfilter = h->cfilter;
    v->losses_known = h->ev_ready ? !h->ev.failing : 1;
    v->lead_ms = h->ev_lead_set ? h->ev_lead_ms : 0;
    v->start_wall_s = h->start_wall_s;
    v->stop_wall_s = h->stop_wall_s;
    v->duration_ms = h->frozen_ms;
    v->source = h->reopen ? h->reopen_name : h->xp_source[0] ? h->xp_source : NULL;
    v->reopened = h->reopen;
    v->version = pocketlog_version();
    v->view = h->view_ready ? &h->view : NULL; /* SHOWN: what the list shows, by its own filter */
    v->hist = h->hist; /* a recording's: HISTORY and EVENTS */
    if (h->reopen) {
        xp_orig_fill(h);
        v->orig = &xp_orig;
        v->opened_wall_s = h->start_wall_s; /* its START was the reopening */
    }
    v->export_wall_s = wall_s_now();
}

static void export_fail(struct helper *h, uint32_t req, const char *code)
{
    char line[PPC_LINE_MAX];
    struct ppc_evt_export e;

    memset(&e, 0, sizeof(e));
    e.req = req;
    e.phase = PPC_XP_FAIL;
    snprintf(e.name, sizeof(e.name), "%s", code);
    out_line(h, line, ppc_evt_format_export(line, sizeof(line), &e), 0);
}

static void say_export(struct helper *h, enum ppc_export_phase phase, int snapshot)
{
    char line[PPC_LINE_MAX];
    struct ppc_evt_export e;

    memset(&e, 0, sizeof(e));
    e.req = h->xp_req;
    e.phase = (uint8_t)phase;
    e.total = xp.total;
    e.done = xp.done < xp.total ? xp.done : xp.total;
    if (phase == PPC_XP_DONE) {
        e.bytes = xp.out.bytes;
        e.omitted = xp.omitted;
        snprintf(e.name, sizeof(e.name), "%s", h->xp_name);
    }
    out_line(h, line, ppc_evt_format_export(line, sizeof(line), &e), snapshot);
}

/* Give up the export being written: its part file goes, nothing of it is
 * left. code NULL: said to no one (the helper is ending). */
static void export_abort(struct helper *h, const char *code)
{
    if (h->xp_fd >= 0) {
        close(h->xp_fd);
        h->xp_fd = -1;
        unlinkat(h->cap_dirfd, h->xp_part, 0);
    }
    if (h->xp_active) {
        h->xp_active = 0;
        ppc_export_abort(&xp);
        if (code) {
            LOG_WARN("capture: export failed (%s)", code);
            export_fail(h, h->xp_req, code);
        }
    }
}

/* A stopped capture (a reopened one once its replay ended), nothing being
 * saved or exported. */
static int export_state_ok(const struct helper *h)
{
    return h->state == PPC_STATE_STOPPED && h->store_ready && h->save_fd < 0 && !h->xp_active;
}

/* What an export of a scope would hold, at once, writing nothing. */
static void cmd_xcount(struct helper *h, const struct ppc_cmd *c)
{
    char line[PPC_LINE_MAX];
    struct ppc_export_counts n;
    struct ppc_evt_xcount e;
    int rc;

    if (!export_state_ok(h)) {
        export_fail(h, c->req, "state");
        return;
    }
    xp_view_fill(h);
    rc = ppc_export_count(&xp, &xp_view, &c->xs, &n);
    if (rc != PPC_XE_OK) {
        export_fail(h, c->req, ppc_export_err_code((unsigned)rc));
        return;
    }
    memset(&e, 0, sizeof(e));
    e.req = c->req;
    e.packets = n.packets;
    e.whole = n.whole;
    e.summary_only = n.summary_only;
    e.expired = n.expired;
    e.bytes = n.bytes;
    out_line(h, line, ppc_evt_format_xcount(line, sizeof(line), &e), 0);
}

/* A name no file has: "export-" the UTC time when the clock is set (else a
 * number), the scope's word, the format's extension; its part name free
 * too. Names only: the folder is the descriptor opened before the drop. */
static int export_pick_name(struct helper *h, unsigned scope, unsigned format)
{
    char stem[32];
    int set = clock_set_now();
    int i;

    if (set) {
        time_t now = time(NULL);
        struct tm tm;

        if (!gmtime_r(&now, &tm) || strftime(stem, sizeof(stem), "export-%Y%m%d-%H%M%S", &tm) == 0) {
            return -1;
        }
    } else {
        snprintf(stem, sizeof(stem), "export");
    }
    for (i = set ? 0 : 1; i < 10000; i++) {
        char sfx[16] = "";

        if (i > 0) {
            snprintf(sfx, sizeof(sfx), set ? "-%d" : "-%04d", set ? i + 1 : i);
        }
        if (snprintf(h->xp_name, sizeof(h->xp_name), "%s%s-%s.%s", stem, sfx, ppc_export_scope_name(scope),
                     ppc_export_ext(format)) >= (int)sizeof(h->xp_name) ||
            snprintf(h->xp_part, sizeof(h->xp_part), ".%s.part", h->xp_name) >= (int)sizeof(h->xp_part)) {
            return -1;
        }
        if (name_free(h->cap_dirfd, h->xp_name) && name_free(h->cap_dirfd, h->xp_part)) {
            return ppc_export_name_ok(h->xp_name) ? 0 : -1;
        }
    }
    return -1;
}

/* `export`: refused before a byte is written when the scope is bad or
 * empty, or there is no room for the file at its largest and SAVE's margin;
 * then the part file, and the steps. */
static void cmd_export(struct helper *h, const struct ppc_cmd *c)
{
    struct statvfs vfs;
    int floor = 0;
    int rc;

    if (!export_state_ok(h)) {
        export_fail(h, c->req, "state");
        return;
    }
    xp_view_fill(h);
    rc = ppc_export_begin(&xp, &xp_view, &c->xs, -1);
    if (rc != PPC_XE_OK) {
        export_fail(h, c->req, ppc_export_err_code((unsigned)rc));
        return;
    }
    if (h->cap_dirfd < 0) {
        LOG_WARN("capture: the captures folder cannot be used");
        ppc_export_abort(&xp);
        export_fail(h, c->req, "io");
        return;
    }
    floor = fstatvfs(h->cap_dirfd, &vfs) == 0 &&
            (uint64_t)vfs.f_bavail * vfs.f_frsize < xp.cnt.bytes + PPC_EXPORT_MARGIN;
#if POS_CAPTURE_TEST_HOOKS
    {
        /* POS_CAPTURE_TEST_EXPORT_FAIL=floor: the folder has less room
         * than the export at its largest and the margin. */
        const char *t = getenv("POS_CAPTURE_TEST_EXPORT_FAIL");

        floor |= t && strcmp(t, "floor") == 0;
    }
#endif
    if (floor) {
        ppc_export_abort(&xp);
        export_fail(h, c->req, "nospace");
        return;
    }
    if (export_pick_name(h, c->xs.scope, c->xs.format) != 0) {
        ppc_export_abort(&xp);
        export_fail(h, c->req, "io");
        return;
    }
    h->xp_fd = save_create(h, h->xp_part);
    if (h->xp_fd < 0) {
        ppc_export_abort(&xp);
        export_fail(h, c->req, errno == ENOSPC ? "nospace" : "io");
        return;
    }
    ppc_export_output(&xp, h->xp_fd);
    h->xp_active = 1;
    h->xp_req = c->req;
    LOG_INFO("capture: exporting %u %s as %s", (unsigned)xp.total, c->xs.format <= PPC_XF_PCAP ? "packets" : "rows",
             ppc_export_format_word(c->xs.format));
    say_export(h, PPC_XP_RUN, 0);
}

/* One batch of the export. The loop calls this each turn while one runs. */
static void export_step(struct helper *h)
{
    uint32_t batch = XP_BATCH;
    int rc;

#if POS_CAPTURE_TEST_HOOKS
    {
        /* POS_CAPTURE_TEST_EXPORT_BATCH=<n>: n packets or rows a turn, so
         * a test can stop an export halfway. */
        const char *b = getenv("POS_CAPTURE_TEST_EXPORT_BATCH");

        if (b && atoi(b) > 0) {
            batch = (uint32_t)atoi(b);
        }
    }
#endif
    rc = ppc_export_step(&xp, batch);
#if POS_CAPTURE_TEST_HOOKS
    {
        /* POS_CAPTURE_TEST_EXPORT_FAIL=nospace: the disk fills halfway
         * through the export's file. */
        const char *t = getenv("POS_CAPTURE_TEST_EXPORT_FAIL");

        if (rc >= 0 && t && strcmp(t, "nospace") == 0 && xp.done > 0 && xp.done * 2u >= xp.total) {
            export_abort(h, "nospace");
            return;
        }
    }
#endif
    if (rc < 0) {
        export_abort(h, ppc_export_err_code(xp.err));
        return;
    }
    if (rc > 0) {
        say_export(h, PPC_XP_RUN, 1);
        return;
    }
    if (ppc_export_finish(&xp) != 0) {
        export_abort(h, ppc_export_err_code(xp.err));
        return;
    }
    /* SAVE's durability: the part synced and closed, renamed without
     * replacing, then the folder synced so the name outlives a power cut;
     * a final name is never on a file that is not whole. */
    if (save_sync(h->xp_fd, "export") != 0) {
        export_abort(h, errno == ENOSPC ? "nospace" : "io");
        return;
    }
    if (close(h->xp_fd) != 0) {
        h->xp_fd = -1;
        unlinkat(h->cap_dirfd, h->xp_part, 0);
        export_abort(h, "io");
        return;
    }
    h->xp_fd = -1;
    if (save_publish(h->cap_dirfd, h->xp_part, h->xp_name) != 0) {
        unlinkat(h->cap_dirfd, h->xp_part, 0);
        export_abort(h, "io");
        return;
    }
    if (save_sync(h->cap_dirfd, "folder") != 0) {
        unlinkat(h->cap_dirfd, h->xp_name, 0);
        (void)fsync(h->cap_dirfd);
        export_abort(h, "io");
        return;
    }
    h->xp_active = 0;
    {
        unsigned long long size = xp.out.bytes;

        LOG_INFO("capture: exported %u of %u in a file of %llu B", (unsigned)xp.done, (unsigned)xp.total, size);
    }
    say_export(h, PPC_XP_DONE, 0);
}

/* ---- the network intelligence's answer (M12.1) ------------------------------------------ */

static const uint8_t no_addr[6];

/* An address as text, or "" when there is none (all zeros). */
static const char *ip_text(const uint8_t *ip, char *b, size_t n)
{
    if (memcmp(ip, no_addr, 4) == 0) {
        b[0] = '\0';
    } else {
        snprintf(b, n, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    }
    return b;
}

static const char *mac_text(const uint8_t *m, char *b, size_t n)
{
    if (memcmp(m, no_addr, 6) == 0) {
        b[0] = '\0';
    } else {
        snprintf(b, n, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    }
    return b;
}

/* The devices, servers, leases and events as they stand, after the totals:
 * built first and queued whole, like the inspector's packet. An answer that
 * does not fit now is not sent; the app asks again within a second. */
/* `port <req>` (protocol 11): PORT's lists, queued whole after the totals,
 * as `net` answers. Asked once a second while the PORT tab shows. */
static void cmd_port(struct helper *h, const struct ppc_cmd *c)
{
    static char buf[32 * 1024];
    static struct ppc_evt_port_nbr nbr;
    struct ppc_evt_port_head head;
    struct ppc_evt_port_stp stp;
    struct ppc_evt_port_dot1x dx;
    struct ppc_evt_port_vlan vl;
    struct ppc_evt_port_rtr rt;
    struct ppc_evt_port_pfx pf;
    struct ppc_evt_port_d6 d6;
    struct ppc_evt_port_event ev;
    char line[PPC_LINE_MAX];
    size_t len = 0;
    uint32_t i;
    int k;

    if (!h->port) {
        say_error(h, "state", h->used ? "port is not analysed in this capture" : "nothing has been captured");
        return;
    }
#define PORT_ADD(expr)                                                                                                 \
    do {                                                                                                               \
        k = (expr);                                                                                                    \
        if (k > 0 && len + (size_t)k <= sizeof(buf)) {                                                                 \
            memcpy(buf + len, line, (size_t)k);                                                                        \
            len += (size_t)k;                                                                                          \
        }                                                                                                              \
    } while (0)
    memset(&head, 0, sizeof(head));
    head.req = c->req;
    head.now_us = h->tb.started ? ppc_timebase_rel(&h->tb, h->src_open && h->src.ops->wall_ns
                                                                ? h->src.ops->wall_ns(&h->src)
                                                                : clock_ns(CLOCK_REALTIME)) /
                                      1000u
                                : 0;
    head.listen_ms = elapsed_ms(h);
    {
        struct ppc_port_totals t;

        ppc_port_totals(h->port, &t);
        head.joined = (uint8_t)t.joined;
    }
    head.cfilter = (uint8_t)h->cfilter;
    head.wired = !h->wireless && !h->air;
    PORT_ADD(ppc_evt_format_port_begin(line, sizeof(line), &head));
    for (i = 0; i < PPC_PORT_WIRE_NBRS && ppc_port_nbr(h->port, i, &nbr) == 0; i++) {
        PORT_ADD(ppc_evt_format_port_nbr(line, sizeof(line), &nbr));
    }
    for (i = 0; i < PPC_PORT_WIRE_STP && ppc_port_stp(h->port, i, &stp) == 0; i++) {
        PORT_ADD(ppc_evt_format_port_stp(line, sizeof(line), &stp));
    }
    if (ppc_port_dot1x(h->port, &dx) == 0) {
        PORT_ADD(ppc_evt_format_port_dot1x(line, sizeof(line), &dx));
    }
    for (i = 0; i < PPC_PORT_WIRE_VLANS && ppc_port_vlan(h->port, i, &vl) == 0; i++) {
        PORT_ADD(ppc_evt_format_port_vlan(line, sizeof(line), &vl));
    }
    for (i = 0; i < PPC_PORT_WIRE_RTRS && ppc_port_rtr(h->port, i, &rt) == 0; i++) {
        PORT_ADD(ppc_evt_format_port_rtr(line, sizeof(line), &rt));
    }
    for (i = 0; i < PPC_PORT_WIRE_PFX && ppc_port_pfx(h->port, i, &pf) == 0; i++) {
        PORT_ADD(ppc_evt_format_port_pfx(line, sizeof(line), &pf));
    }
    for (i = 0; i < PPC_PORT_WIRE_D6 && ppc_port_d6(h->port, i, &d6) == 0; i++) {
        PORT_ADD(ppc_evt_format_port_d6(line, sizeof(line), &d6));
    }
    for (i = 0; i < PPC_PORT_WIRE_EVENTS && ppc_port_event(h->port, i, &ev) == 0; i++) {
        PORT_ADD(ppc_evt_format_port_evt(line, sizeof(line), &ev));
    }
    PORT_ADD(ppc_evt_format_port_end(line, sizeof(line), c->req));
#undef PORT_ADD
    if (sizeof(h->out) - h->out_len < len + 2 * PPC_LINE_MAX) {
        say_error(h, "busy", "the answer does not fit now");
        return;
    }
    say_port(h, 0);
    say_port_id(h, 1);
    memcpy(h->out + h->out_len, buf, len);
    h->out_len += len;
    out_flush(h);
}

/* ---- FLOW's answers (protocol 12, docs/apps/packetshark/FLOW.md §3) ---------------------- */

/* 0 when FLOW runs in this capture; else it says why not. */
static int flow_running(struct helper *h)
{
    if (h->flow) {
        return 0;
    }
    say_error(h, "state",
              h->air    ? "an AIR capture has no flows"
              : h->used ? "flows are not followed in this capture"
                        : "nothing has been captured");
    return -1;
}

/* An answer built whole, queued after the totals as PORT's is. One that
 * does not fit now is not sent: the app asks again within a second. */
static void flow_answer(struct helper *h, const char *buf, size_t len)
{
    if (sizeof(h->out) - h->out_len < len + 2 * PPC_LINE_MAX) {
        say_error(h, "busy", "the answer does not fit now");
        return;
    }
    say_flow(h, 0);
    memcpy(h->out + h->out_len, buf, len);
    h->out_len += len;
    out_flush(h);
}

#define FLOW_ADD(expr)                                                                                                 \
    do {                                                                                                               \
        k = (expr);                                                                                                    \
        if (k > 0 && len + (size_t)k <= sizeof(buf)) {                                                                 \
            memcpy(buf + len, line, (size_t)k);                                                                        \
            len += (size_t)k;                                                                                          \
        }                                                                                                              \
    } while (0)

/* `flows <req> <sort> <l4> <scope> <state> <service> <host> <offset> <count>`:
 * a page of at most PPC_FLOW_WIRE_ROWS flows in the order asked. Asked once
 * a second while FLOWS or a flow's sheet shows. */
static void cmd_flows(struct helper *h, const struct ppc_cmd *c)
{
    static char buf[12 * 1024];
    static struct ppc_evt_flow_row rows[PPC_FLOW_WIRE_ROWS];
    struct ppc_evt_flows_head head;
    char line[PPC_LINE_MAX];
    uint32_t want = c->flowq.count < PPC_FLOW_WIRE_ROWS ? c->flowq.count : PPC_FLOW_WIRE_ROWS;
    uint32_t total = 0;
    uint32_t n;
    uint32_t i;
    size_t len = 0;
    int k;

    if (flow_running(h) != 0) {
        return;
    }
    n = ppc_flow_list(h->flow, &c->flowq, rows, want, &total);
    memset(&head, 0, sizeof(head));
    head.req = c->req;
    head.total = total;
    head.offset = c->flowq.offset;
    head.now_us = flow_now_ns(h) / 1000u;
    FLOW_ADD(ppc_evt_format_flows_begin(line, sizeof(line), &head));
    for (i = 0; i < n && i < want; i++) {
        FLOW_ADD(ppc_evt_format_flows_row(line, sizeof(line), &rows[i]));
    }
    FLOW_ADD(ppc_evt_format_flows_end(line, sizeof(line), c->req));
    flow_answer(h, buf, len);
}

/* `flow <req> <id>`: one flow, and its last minute both ways when it is
 * tracked; `error noflow` when the table does not hold it. */
static void cmd_flow(struct helper *h, const struct ppc_cmd *c)
{
    static char buf[4 * 1024];
    static struct ppc_evt_flow_series ab;
    static struct ppc_evt_flow_series ba;
    struct ppc_evt_flow_detail d;
    char line[PPC_LINE_MAX];
    size_t len = 0;
    int k;

    if (flow_running(h) != 0) {
        return;
    }
    memset(&d, 0, sizeof(d));
    memset(&ab, 0, sizeof(ab));
    memset(&ba, 0, sizeof(ba));
    ab.id = c->flow_id;
    ba.id = c->flow_id;
    ba.dir = 1;
    if (ppc_flow_get(h->flow, c->flow_id, &d, &ab, &ba) != 0) {
        say_error(h, "noflow", "that flow is not in the table");
        return;
    }
    FLOW_ADD(ppc_evt_format_flow_detail(line, sizeof(line), &d));
    if (d.row.flags & PPC_FF_TRACKED) {
        FLOW_ADD(ppc_evt_format_flow_series(line, sizeof(line), &ab));
        FLOW_ADD(ppc_evt_format_flow_series(line, sizeof(line), &ba));
    }
    FLOW_ADD(ppc_evt_format_flow_end(line, sizeof(line), c->req));
    flow_answer(h, buf, len);
}

/* `flowof <req> <seq>`: the flow a packet the buffer holds (or a pin does)
 * belongs to; 0 when none is in the table. INSPECT's way to its flow. */
static void cmd_flowof(struct helper *h, const struct ppc_cmd *c)
{
    char line[PPC_LINE_MAX];
    struct ppc_evt_flow_of o;
    const struct ppc_record *r;

    if (flow_running(h) != 0) {
        return;
    }
    memset(&o, 0, sizeof(o));
    o.req = c->req;
    o.seq = c->seq;
    r = h->store_ready ? ppc_view_record(&h->store, c->seq, NULL) : NULL;
    o.id = r ? ppc_flow_of(h->flow, r) : 0;
    out_line(h, line, ppc_evt_format_flow_of(line, sizeof(line), &o), 0);
}

/* `talkers <req> <sort>`: at most PPC_FLOW_WIRE_TALKERS addresses. */
static void cmd_talkers(struct helper *h, const struct ppc_cmd *c)
{
    static char buf[6 * 1024];
    static struct ppc_evt_flow_talker t[PPC_FLOW_WIRE_TALKERS];
    struct ppc_evt_flows_head head;
    char line[PPC_LINE_MAX];
    uint32_t total = 0;
    uint32_t n;
    uint32_t i;
    size_t len = 0;
    int k;

    if (flow_running(h) != 0) {
        return;
    }
    n = ppc_flow_talkers(h->flow, c->flowq.sort, t, PPC_FLOW_WIRE_TALKERS, &total);
    memset(&head, 0, sizeof(head));
    head.req = c->req;
    head.total = total;
    FLOW_ADD(ppc_evt_format_talk_begin(line, sizeof(line), &head));
    for (i = 0; i < n && i < PPC_FLOW_WIRE_TALKERS; i++) {
        FLOW_ADD(ppc_evt_format_talk_row(line, sizeof(line), &t[i]));
    }
    FLOW_ADD(ppc_evt_format_talk_end(line, sizeof(line), c->req));
    flow_answer(h, buf, len);
}

/* `services <req>`: at most PPC_FLOW_WIRE_SVC services by bytes. */
static void cmd_services(struct helper *h, const struct ppc_cmd *c)
{
    static char buf[2 * 1024];
    struct ppc_evt_flow_svc s[PPC_FLOW_WIRE_SVC];
    struct ppc_evt_flows_head head;
    char line[PPC_LINE_MAX];
    uint32_t total = 0;
    uint32_t n;
    uint32_t i;
    size_t len = 0;
    int k;

    if (flow_running(h) != 0) {
        return;
    }
    n = ppc_flow_services(h->flow, s, PPC_FLOW_WIRE_SVC, &total);
    memset(&head, 0, sizeof(head));
    head.req = c->req;
    head.total = total;
    FLOW_ADD(ppc_evt_format_svc_begin(line, sizeof(line), &head));
    for (i = 0; i < n && i < PPC_FLOW_WIRE_SVC; i++) {
        FLOW_ADD(ppc_evt_format_svc_row(line, sizeof(line), &s[i]));
    }
    FLOW_ADD(ppc_evt_format_svc_end(line, sizeof(line), c->req));
    flow_answer(h, buf, len);
}

#undef FLOW_ADD

static void ip6_or_none(const uint8_t *a, char *out, size_t size)
{
    static const uint8_t zero[16];

    out[0] = '\0';
    if (memcmp(a, zero, 16) != 0) {
        ppc_format_addr(out, size, a, 16);
    }
}

static void cmd_net(struct helper *h, const struct ppc_cmd *c)
{
    static char buf[8 * 1024];
    const struct ppc_net_host *hosts[PPC_NET_WIRE_HOSTS];
    const struct ppc_net_server *servers[PPC_NET_WIRE_SERVERS];
    const struct ppc_net_lease *leases[PPC_NET_WIRE_LEASES];
    const struct ppc_net_event *events[PPC_NET_WIRE_EVENTS];
    char line[PPC_LINE_MAX];
    size_t len = 0;
    unsigned n;
    unsigned i;
    int k;

    if (!h->net_ready) {
        say_error(h, "state", "nothing has been captured");
        return;
    }
#define NET_ADD(expr)                                                                                                  \
    do {                                                                                                               \
        k = (expr);                                                                                                    \
        if (k > 0 && len + (size_t)k <= sizeof(buf)) {                                                                 \
            memcpy(buf + len, line, (size_t)k);                                                                        \
            len += (size_t)k;                                                                                          \
        }                                                                                                              \
    } while (0)
    NET_ADD(ppc_evt_format_net_begin(line, sizeof(line), c->req));
    n = ppc_net_top(&h->net, hosts, PPC_NET_WIRE_HOSTS);
    for (i = 0; i < n; i++) {
        struct ppc_evt_net_host e;

        memset(&e, 0, sizeof(e));
        mac_text(hosts[i]->mac, e.mac, sizeof(e.mac));
        if (hosts[i]->flags & PPC_NH_IP) {
            ip_text(hosts[i]->ip, e.ip, sizeof(e.ip));
        }
        e.flags = hosts[i]->flags;
        e.pkts = hosts[i]->pkts;
        e.bytes = hosts[i]->bytes;
        ip6_or_none(hosts[i]->ll6, e.ll6, sizeof(e.ll6));
        ip6_or_none(hosts[i]->ip6, e.ip6, sizeof(e.ip6));
        snprintf(e.name, sizeof(e.name), "%s", hosts[i]->name);
        NET_ADD(ppc_evt_format_net_host(line, sizeof(line), &e));
    }
    n = ppc_net_servers(&h->net, servers, PPC_NET_WIRE_SERVERS);
    for (i = 0; i < n; i++) {
        struct ppc_evt_net_srv e;

        memset(&e, 0, sizeof(e));
        ip_text(servers[i]->ip, e.ip, sizeof(e.ip));
        mac_text(servers[i]->mac, e.mac, sizeof(e.mac));
        e.relayed = servers[i]->relayed;
        e.offers = servers[i]->offers;
        e.acks = servers[i]->acks;
        e.naks = servers[i]->naks;
        e.seq = servers[i]->seq;
        e.lease_s = servers[i]->lease_s;
        ip_text(servers[i]->router, e.router, sizeof(e.router));
        ip_text(servers[i]->dns, e.dns, sizeof(e.dns));
        ip_text(servers[i]->mask, e.mask, sizeof(e.mask));
        NET_ADD(ppc_evt_format_net_srv(line, sizeof(line), &e));
    }
    n = ppc_net_leases(&h->net, leases, PPC_NET_WIRE_LEASES);
    for (i = 0; i < n; i++) {
        struct ppc_evt_net_lease e;

        memset(&e, 0, sizeof(e));
        ip_text(leases[i]->ip, e.ip, sizeof(e.ip));
        mac_text(leases[i]->mac, e.mac, sizeof(e.mac));
        ip_text(leases[i]->server, e.server, sizeof(e.server));
        e.lease_s = leases[i]->lease_s;
        e.rel_us = leases[i]->ns / 1000u;
        e.seq = leases[i]->seq;
        snprintf(e.name, sizeof(e.name), "%s", leases[i]->name);
        NET_ADD(ppc_evt_format_net_lease(line, sizeof(line), &e));
    }
    n = ppc_net_events(&h->net, events, PPC_NET_WIRE_EVENTS);
    for (i = 0; i < n; i++) {
        struct ppc_evt_net_event e;

        memset(&e, 0, sizeof(e));
        e.kind = events[i]->kind;
        e.sev = events[i]->sev;
        e.count = events[i]->count;
        e.seq = events[i]->seq;
        e.first_us = events[i]->first_ns / 1000u;
        e.last_us = events[i]->last_ns / 1000u;
        ip_text(events[i]->ip, e.ip, sizeof(e.ip));
        mac_text(events[i]->mac, e.mac, sizeof(e.mac));
        ip_text(events[i]->ip2, e.ip2, sizeof(e.ip2));
        mac_text(events[i]->mac2, e.mac2, sizeof(e.mac2));
        NET_ADD(ppc_evt_format_net_evt(line, sizeof(line), &e));
    }
    NET_ADD(ppc_evt_format_net_end(line, sizeof(line), c->req));
#undef NET_ADD
    if (sizeof(h->out) - h->out_len < len + PPC_LINE_MAX) {
        return;
    }
    say_net(h, 0);
    memcpy(h->out + h->out_len, buf, len);
    h->out_len += len;
    out_flush(h);
}

/* The access points, stations and channels as they stand (protocol 8),
 * after the totals, queued whole like `net`: strongest access points first,
 * the stations with most frames first, every channel by frequency.
 * Stations go by pseudonym only (rule 24). */
static void cmd_air(struct helper *h, const struct ppc_cmd *c)
{
    static char buf[32 * 1024];
    static const struct ppc_air_bss *bss[PPC_AIR_BSS];
    static const struct ppc_air_sta *sta[PPC_AIR_STA];
    const struct ppc_air_chan *ch[PPC_AIR_CHANS];
    const struct ppc_air_fact *fact[PPC_AIR_FACTS];
    struct ppc_evt_air_head hd;
    char line[PPC_LINE_MAX];
    size_t len = 0;
    unsigned nb = 0;
    unsigned ns = 0;
    unsigned nc = 0;
    unsigned i;
    unsigned j;
    int k;

    if (!h->air_ready) {
        say_error(h, "state", "not an AIR capture");
        return;
    }
#define AIR_ADD(expr)                                                                                                  \
    do {                                                                                                               \
        k = (expr);                                                                                                    \
        if (k > 0 && len + (size_t)k <= sizeof(buf)) {                                                                 \
            memcpy(buf + len, line, (size_t)k);                                                                        \
            len += (size_t)k;                                                                                          \
        }                                                                                                              \
    } while (0)
    for (i = 0; i < h->airt.nbss; i++) {
        const struct ppc_air_bss *b = &h->airt.bss[i];
        int8_t key = b->rssi_last ? b->rssi_last : -127;

        for (j = nb; j > 0; j--) {
            int8_t other = bss[j - 1]->rssi_last ? bss[j - 1]->rssi_last : -127;

            if (other >= key) {
                break;
            }
            bss[j] = bss[j - 1];
        }
        bss[j] = b;
        nb++;
    }
    for (i = 0; i < h->airt.nsta; i++) {
        const struct ppc_air_sta *t = &h->airt.sta[i];

        for (j = ns; j > 0 && sta[j - 1]->frames < t->frames; j--) {
            sta[j] = sta[j - 1];
        }
        sta[j] = t;
        ns++;
    }
    for (i = 0; i < PPC_AIR_CHANS; i++) {
        const struct ppc_air_chan *x = &h->airt.chans[i];

        if (!x->used) {
            continue;
        }
        for (j = nc; j > 0 && ch[j - 1]->freq > x->freq; j--) {
            ch[j] = ch[j - 1];
        }
        ch[j] = x;
        nc++;
    }
    memset(&hd, 0, sizeof(hd));
    hd.req = c->req;
    hd.bss = nb < PPC_AIR_WIRE_BSS ? nb : PPC_AIR_WIRE_BSS;
    hd.sta = ns < PPC_AIR_WIRE_STA ? ns : PPC_AIR_WIRE_STA;
    hd.chans = nc;
    hd.facts = h->airt.nfacts;
    AIR_ADD(ppc_evt_format_air_begin(line, sizeof(line), &hd));
    for (i = 0; i < hd.bss; i++) {
        struct ppc_evt_air_bss e;
        unsigned m;

        memset(&e, 0, sizeof(e));
        mac_text(bss[i]->bssid, e.bssid, sizeof(e.bssid));
        e.freq = bss[i]->freq;
        e.chan = bss[i]->chan;
        e.sec = bss[i]->sec;
        e.rssi = bss[i]->rssi_last;
        e.rssi_max = bss[i]->rssi_max > -128 ? bss[i]->rssi_max : 0;
        e.beacons = bss[i]->beacons;
        e.frames = bss[i]->frames + bss[i]->beacons + bss[i]->probe_resps;
        for (m = 0; m < h->airt.nsta; m++) {
            e.stations += h->airt.sta[m].has_bssid && memcmp(h->airt.sta[m].bssid, bss[i]->bssid, 6) == 0;
        }
        e.leaves = bss[i]->leaves;
        e.first_us = bss[i]->first_us;
        e.last_us = bss[i]->last_us;
        e.flags = (uint8_t)((bss[i]->hidden || !bss[i]->ssid_len ? PPC_AB_HIDDEN : 0u) | (bss[i]->ht ? PPC_AB_HT : 0u) |
                            (bss[i]->vht ? PPC_AB_VHT : 0u));
        e.heard = bss[i]->heard;
        e.due = ppc_air_due(bss[i]);
        e.load = bss[i]->has_load ? (int16_t)bss[i]->load : (int16_t)-1;
        e.load_sta = bss[i]->load_sta;
        snprintf(e.ssid, sizeof(e.ssid), "%s", bss[i]->ssid);
        AIR_ADD(ppc_evt_format_air_bss(line, sizeof(line), &e));
    }
    for (i = 0; i < hd.sta; i++) {
        struct ppc_evt_air_sta e;

        memset(&e, 0, sizeof(e));
        mac_text(sta[i]->mac, e.mac, sizeof(e.mac));
        if (sta[i]->has_bssid) {
            mac_text(sta[i]->bssid, e.bssid, sizeof(e.bssid));
        }
        e.freq = sta[i]->freq;
        e.rssi = sta[i]->rssi_last;
        e.frames = sta[i]->frames;
        e.bytes = sta[i]->bytes;
        e.probes = sta[i]->probes;
        e.joins = sta[i]->joins;
        e.leaves = sta[i]->leaves;
        e.first_us = sta[i]->first_us;
        e.last_us = sta[i]->last_us;
        e.flags = sta[i]->randomised ? PPC_AS_RANDOM : 0u;
        AIR_ADD(ppc_evt_format_air_sta(line, sizeof(line), &e));
    }
    for (i = 0; i < nc; i++) {
        struct ppc_evt_air_ch e;

        memset(&e, 0, sizeof(e));
        e.freq = ch[i]->freq;
        e.chan = ppc_air_freq_chan(ch[i]->freq);
        e.frames = ch[i]->frames;
        e.bytes = ch[i]->bytes;
        e.beacons = ch[i]->beacons;
        e.mgmt = ch[i]->mgmt;
        e.data = ch[i]->data;
        e.airtime_us = ch[i]->airtime_us;
        e.dwell_ms = ch[i]->dwell_ms;
        e.rssi_max = ch[i]->rssi_max > -128 ? ch[i]->rssi_max : 0;
        e.retries = ch[i]->retries;
        e.says = (int16_t)ppc_air_chan_load(&h->airt, e.chan, &j);
        e.said_by = j;
        AIR_ADD(ppc_evt_format_air_ch(line, sizeof(line), &e));
    }
    for (i = 0, nb = 0; i < h->airt.nfacts; i++) { /* the newest first */
        const struct ppc_air_fact *x = &h->airt.fact[i];

        for (j = nb; j > 0 && fact[j - 1]->last_us < x->last_us; j--) {
            fact[j] = fact[j - 1];
        }
        fact[j] = x;
        nb++;
    }
    for (i = 0; i < nb && i < PPC_AIR_WIRE_FACTS; i++) {
        struct ppc_evt_air_fact e;

        memset(&e, 0, sizeof(e));
        e.kind = fact[i]->kind;
        e.from = fact[i]->from;
        e.to = fact[i]->to;
        mac_text(fact[i]->bssid, e.bssid, sizeof(e.bssid));
        if (e.kind == PPC_AFK_NAME_SEC) {
            mac_text(fact[i]->other, e.other, sizeof(e.other));
        }
        e.seq = fact[i]->seq;
        e.count = fact[i]->count;
        e.first_us = fact[i]->first_us;
        e.last_us = fact[i]->last_us;
        AIR_ADD(ppc_evt_format_air_fact(line, sizeof(line), &e));
    }
    AIR_ADD(ppc_evt_format_air_end(line, sizeof(line), c->req));
#undef AIR_ADD
    if (sizeof(h->out) - h->out_len < len + PPC_LINE_MAX) {
        return; /* the app asks again */
    }
    say_air(h, 0);
    memcpy(h->out + h->out_len, buf, len);
    h->out_len += len;
    out_flush(h);
}

/* MARK (N1.0): this moment, on the session's clock. Answered at once, and
 * queued like a refusal is: never dropped as a snapshot would be. A mark on
 * a stopped capture stands where it stopped, on both clocks. The counters
 * of lost frames are read at the mark, so that what was lost before it and
 * what after are told apart (ppc_evid_mark). */
static void cmd_mark(struct helper *h)
{
    char line[PPC_LINE_MAX];
    const struct ppc_ev_mark *m;
    struct ppc_evt_mark e;
    uint32_t first;
    uint32_t last;

    if (!h->ev_ready || h->state == PPC_STATE_IDLE) {
        say_error(h, "state", "nothing has been captured");
        return;
    }
    if (h->reopen) {
        /* R5: a mark is a moment of a capture as it runs; a reopened one
         * is not running (its record's marks are listed by the app) */
        say_error(h, "state", "a reopened capture takes no mark");
        return;
    }
    if (h->src_open && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD)) {
        read_drops(h);
    }
    m = ppc_evid_mark(&h->ev, ev_tick(h), h->state, h->store_ready ? h->store.last_seq : 0, wall_s_now());
    if (!m) {
        say_error(h, "state", "nothing has been captured");
        return;
    }
    if (h->in_ready) {
        ppc_intel_mark(&h->intl, m->id, m->at_ms);
    }
    if (recording(h)) {
        ppc_rec_mark(h->rcd, m->id, m->at_ms); /* said in the files, and the packets around it kept */
    }
    ppc_evid_ids(&h->ev, &first, &last);
    memset(&e, 0, sizeof(e));
    e.id = m->id;
    e.first = first;
    e.at_ms = m->at_ms;
    e.state = m->state;
    e.seq = m->seq;
    e.wall_s = m->wall_s;
    out_line(h, line, ppc_evt_format_mark(line, sizeof(line), &e), 0);
    LOG_INFO("capture: mark %u at %u ms", (unsigned)m->id, (unsigned)m->at_ms);
}

/* What the buffer still holds of a packet: all of it, its row without its
 * bytes, or nothing. */
static unsigned ev_alive(struct helper *h, uint32_t seq)
{
    const struct ppc_pin *pin = NULL;
    const struct ppc_record *r;
    uint8_t one[1];

    if (!h->store_ready) {
        return PPC_EV_GONE;
    }
    r = ppc_view_record(&h->store, seq, &pin);
    if (!r) {
        return PPC_EV_GONE;
    }
    if (pin || r->cap_len == 0 || ppc_store_copy(&h->store, r, one, sizeof(one)) > 0) {
        return PPC_EV_WHOLE;
    }
    return PPC_EV_SUMMARY;
}

/* A mark's evidence as it stands: built first and queued whole, like the
 * network intelligence's lists. An answer that does not fit now is not
 * sent; the app asks again within a second. */
static void cmd_evid(struct helper *h, const struct ppc_cmd *c)
{
    static char buf[8 * 1024];
    char line[PPC_LINE_MAX];
    const struct ppc_ev_mark *m;
    struct ppc_evt_ev_head hd;
    uint32_t first;
    uint32_t last;
    size_t len = 0;
    unsigned w;
    unsigned i;
    int k;

    if (!h->ev_ready) {
        say_error(h, "state", "nothing has been captured");
        return;
    }
    memset(&hd, 0, sizeof(hd));
    /* Read now, so that an open window's losses are told up to now, or are
     * said not to be known. */
    if (h->src_open && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD)) {
        read_drops(h);
    }
    hd.now_ms = ev_tick(h); /* a window still filling is told up to now */
    m = ppc_evid_get(&h->ev, c->mark_id);
    if (!m) {
        say_error(h, "nomark", "that mark is not held");
        return;
    }
    ppc_evid_ids(&h->ev, &first, &last);
    hd.req = c->req;
    hd.id = m->id;
    hd.first = first;
    hd.last = last;
    hd.at_ms = m->at_ms;
    hd.state = m->state;
    hd.seq = m->seq;
    hd.wall_s = m->wall_s;
    hd.cfilter = h->ev.cfilter;
    hd.unanalyzed = h->ev.unanalyzed;
    hd.edge = m->edge;
    hd.edge_from_ms = m->edge_from_ms;
    hd.edge_to_ms = m->edge_to_ms;
    hd.edge_lost = m->edge_lost;
#define EV_ADD(expr)                                                                                                   \
    do {                                                                                                               \
        k = (expr);                                                                                                    \
        if (k > 0 && len + (size_t)k <= sizeof(buf)) {                                                                 \
            memcpy(buf + len, line, (size_t)k);                                                                        \
            len += (size_t)k;                                                                                          \
        }                                                                                                              \
    } while (0)
    EV_ADD(ppc_evt_format_ev_begin(line, sizeof(line), &hd));
    for (w = 0; w < 2; w++) {
        const struct ppc_ev_side *s = &m->side[w];
        struct ppc_evt_ev_win e;

        memset(&e, 0, sizeof(e));
        e.side = (uint8_t)w;
        e.flags = s->flags;
        e.span_ms = s->span_ms;
        e.watched_s = s->watched_s;
        e.held_s = s->held_s;
        e.shed_s = s->shed_s;
        e.lost = s->lost;
        e.kept = s->nkept;
        e.more = s->more;
        memcpy(e.count, s->count, sizeof(e.count));
        e.lost_near = s->lost_near;
        e.unknown = s->unknown;
        e.unknown_from_ms = s->unknown_from_ms;
        /* The window before, of a mark set while no reading could be made:
         * unknown from the last good one (its window after says it too). */
        if (w == 0 && m->edge == PPC_EV_EDGE_UNKNOWN) {
            e.unknown = 1;
            e.unknown_from_ms = m->edge_from_ms;
        }
        EV_ADD(ppc_evt_format_ev_win(line, sizeof(line), &e));
        for (i = 0; i < s->nkept; i++) {
            const struct ppc_ev_obs *o = &s->kept[i];
            struct ppc_evt_ev_obs r;

            memset(&r, 0, sizeof(r));
            r.side = (uint8_t)w;
            r.kind = o->kind;
            r.flags = o->flags;
            r.alive = (uint8_t)ev_alive(h, o->seq);
            r.t_ms = o->t_ms;
            r.seq = o->seq;
            mac_text(o->mac, r.mac, sizeof(r.mac));
            ip_text(o->ip, r.ip, sizeof(r.ip));
            ip_text(o->ip2, r.ip2, sizeof(r.ip2));
            r.a = o->a;
            r.b = o->b;
            EV_ADD(ppc_evt_format_ev_obs(line, sizeof(line), &r));
        }
    }
    EV_ADD(ppc_evt_format_ev_end(line, sizeof(line), c->req));
#undef EV_ADD
    if (sizeof(h->out) - h->out_len < len + PPC_LINE_MAX) {
        return;
    }
    memcpy(h->out + h->out_len, buf, len);
    h->out_len += len;
    out_flush(h);
}

/* A mark's comparisons (N1.2, protocol 7): in.begin, the two windows'
 * visibility, the five comparisons as the engine made them (verdict,
 * quality, reason, notes, counts, figures, packets with what the buffer
 * still holds of them), in.end; queued whole, like `evid`. The helper sends
 * the engine's words; what the screen shows of them is the shell's
 * (observation-only first). Nothing here is logged. */
static void cmd_intel(struct helper *h, const struct ppc_cmd *c)
{
    static char buf[4096];
    char line[PPC_LINE_MAX];
    const struct ppc_ev_mark *m;
    struct ppc_evt_in_head hd;
    struct ppc_in_cmp cmp;
    size_t len = 0;
    unsigned metric;
    unsigned i;
    int k;

    if (!h->in_ready) {
        say_error(h, "state", h->ev_ready ? "comparisons are not available" : "nothing has been captured");
        return;
    }
    if (h->src_open && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD)) {
        read_drops(h);
    }
    memset(&hd, 0, sizeof(hd));
    hd.now_ms = ev_tick(h);
    m = ppc_evid_get(&h->ev, c->mark_id);
    if (!m) {
        say_error(h, "nomark", "that mark is not held");
        return;
    }
    hd.req = c->req;
    hd.mark = m->id;
    hd.pair = c->pair;
    hd.at_ms = m->at_ms;
    hd.final = (uint8_t)(h->intl.stopped != 0);
    for (i = 0; i < PPC_IN_MARKS; i++) {
        if (h->intl.marks[i].id == m->id && h->intl.marks[i].done[c->pair]) {
            hd.final = 1;
        }
    }
#define IN_ADD(expr)                                                                                                   \
    do {                                                                                                               \
        k = (expr);                                                                                                    \
        if (k > 0 && len + (size_t)k <= sizeof(buf)) {                                                                 \
            memcpy(buf + len, line, (size_t)k);                                                                        \
            len += (size_t)k;                                                                                          \
        }                                                                                                              \
    } while (0)
    IN_ADD(ppc_evt_format_in_begin(line, sizeof(line), &hd));
    for (metric = 0; metric < PPC_INM_COUNT; metric++) {
        struct ppc_evt_in_cmp e;

        if (ppc_intel_compare(&h->intl, m->id, c->pair, metric, &cmp) != 0) {
            continue;
        }
        if (metric == 0) {
            for (i = 0; i < 2; i++) {
                struct ppc_evt_in_vis v;

                memset(&v, 0, sizeof(v));
                v.side = (uint8_t)i;
                v.from_ms = cmp.vis[i].from_ms;
                v.to_ms = cmp.vis[i].to_ms;
                v.watched_s = cmp.vis[i].watched_s;
                v.held_s = cmp.vis[i].held_s;
                v.shed_s = cmp.vis[i].shed_s;
                v.gap_s = cmp.vis[i].gap_s;
                v.frames = cmp.vis[i].frames;
                v.lost_lo = cmp.vis[i].lost_lo;
                v.lost_hi = cmp.vis[i].lost_hi;
                v.loss_known = cmp.vis[i].loss_known;
                v.own_in = cmp.vis[i].own_in;
                v.own_out = cmp.vis[i].own_out;
                IN_ADD(ppc_evt_format_in_vis(line, sizeof(line), &v));
            }
        }
        memset(&e, 0, sizeof(e));
        e.metric = cmp.metric;
        e.verdict = cmp.verdict;
        e.quality = cmp.quality;
        e.reason = cmp.reason;
        e.notes = cmp.notes;
        for (i = 0; i < 2; i++) {
            e.n[i] = cmp.n[i];
            e.k[i] = cmp.k[i];
            e.stat[i] = cmp.stat[i];
            e.und[i] = cmp.undecided[i];
        }
        e.p_e6 = cmp.p_e6;
        for (i = 0; i < PPC_IN_REF_MAX && i < PPC_IN_REFS; i++) {
            e.ref[i] = cmp.refs[i];
            e.alive[i] = cmp.refs[i] ? (uint8_t)ev_alive(h, cmp.refs[i]) : 0u;
        }
        IN_ADD(ppc_evt_format_in_cmp(line, sizeof(line), &e));
    }
    IN_ADD(ppc_evt_format_in_end(line, sizeof(line), c->req));
#undef IN_ADD
    if (sizeof(h->out) - h->out_len < len + PPC_LINE_MAX) {
        return;
    }
    memcpy(h->out + h->out_len, buf, len);
    h->out_len += len;
    out_flush(h);
}

/* One command line. Returns 0 to go on, 1 to leave. */
static int command(struct helper *h, const char *line)
{
    struct ppc_cmd c;

    switch (ppc_cmd_parse(line, &c)) {
    case PPC_CMD_START:
        cmd_start(h, &c);
        return 0;
    case PPC_CMD_LIVE:
        if (h->used || h->state != PPC_STATE_IDLE || h->live_token[0]) {
            say_error(h, "state", "a live capture is asked for once, before its start");
        } else if (ppc_live_exclude(h->live_not, sizeof(h->live_not), c.live_client[0] ? c.live_client : NULL,
                                    c.live_cport, c.live_server, c.live_sport) != 0) {
            say_error(h, "badarg", "the connection is no pair of addresses and ports");
        } else {
            snprintf(h->live_token, sizeof(h->live_token), "%s", c.token);
        }
        return 0;
    case PPC_CMD_NAMES:
        if (h->used || h->state != PPC_STATE_IDLE || h->names) {
            say_error(h, "state", "server names are asked for once, before the start");
        } else {
            h->names = 1;
        }
        return 0;
    case PPC_CMD_HOLD:
        cmd_hold(h, c.on);
        return 0;
    case PPC_CMD_STOP:
        if (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD) {
            stop_capture(h, PPC_REASON_USER, NULL);
        } else {
            say_error(h, "state", "nothing is capturing");
        }
        return 0;
    case PPC_CMD_STATS:
        say_stats(h, 0);
        say_diag(h, 0);
        say_net(h, 0);
        say_port(h, 0);
        say_flow(h, 0);
        say_air(h, 0);
        return 0;
    case PPC_CMD_NET:
        cmd_net(h, &c);
        return 0;
    case PPC_CMD_PORT:
        cmd_port(h, &c);
        return 0;
    case PPC_CMD_FLOWS:
        cmd_flows(h, &c);
        return 0;
    case PPC_CMD_FLOW:
        cmd_flow(h, &c);
        return 0;
    case PPC_CMD_FLOWOF:
        cmd_flowof(h, &c);
        return 0;
    case PPC_CMD_TALKERS:
        cmd_talkers(h, &c);
        return 0;
    case PPC_CMD_SERVICES:
        cmd_services(h, &c);
        return 0;
    case PPC_CMD_AIR:
        cmd_air(h, &c);
        return 0;
    case PPC_CMD_MARK:
        cmd_mark(h);
        return 0;
    case PPC_CMD_EVID:
        cmd_evid(h, &c);
        return 0;
    case PPC_CMD_INTEL:
        cmd_intel(h, &c);
        return 0;
    case PPC_CMD_WINDOW:
        cmd_window(h, &c);
        return 0;
    case PPC_CMD_VIEW:
        cmd_view(h, &c);
        return 0;
    case PPC_CMD_VEXPR:
        cmd_vexpr(h, &c);
        return 0;
    case PPC_CMD_XCOUNT:
        cmd_xcount(h, &c);
        return 0;
    case PPC_CMD_EXPORT:
        cmd_export(h, &c);
        return 0;
    case PPC_CMD_INSPECT:
        cmd_inspect(h, &c);
        return 0;
    case PPC_CMD_PIN:
        cmd_pin(h, &c);
        return 0;
    case PPC_CMD_MARKS:
        cmd_marks(h, &c);
        return 0;
    case PPC_CMD_SAVE:
        cmd_save(h, &c);
        return 0;
    case PPC_CMD_REF_LOOK:
        cmd_ref_look(h, c.place);
        return 0;
    case PPC_CMD_REF_SAVE:
        cmd_ref_save(h, c.place);
        return 0;
    case PPC_CMD_REF_COMPARE:
        cmd_ref_compare(h, c.place);
        return 0;
    case PPC_CMD_REOPEN:
        cmd_reopen(h, &c);
        return 0;
    case PPC_CMD_HOPEN:
    case PPC_CMD_HWINDOW:
        cmd_hread(h, &c);
        return 0;
    case PPC_CMD_HIST:
    case PPC_CMD_HEVENTS:
    case PPC_CMD_HFLOWS:
        cmd_hist(h, &c);
        return 0;
    case PPC_CMD_DISCARD:
        LOG_INFO("capture: discarded by the app");
        return 1;
    case PPC_CMD_QUIT:
        return 1;
    case PPC_CMD_BAD:
        say_error(h, "badarg", "a command this helper cannot read");
        return 0;
    case PPC_CMD_NONE:
    default:
        return 0; /* a word from a newer app, or an empty line */
    }
}

/* Read what the app sent, after poll() said there is something. Returns 1 at
 * end of input or when a command says to leave. stdin and stdout are one
 * socket, so the descriptor is never made non-blocking (pos_zabbix.c explains
 * why): each read is non-blocking by itself, and on a pipe or a terminal one
 * read is made, which poll() said will not block. */
static int read_commands(struct helper *h)
{
    char buf[512];
    int reads = 0;

    for (;;) {
        ssize_t n;
        ssize_t i;

        if (h->in_socket) {
            n = recv(STDIN_FILENO, buf, sizeof(buf), MSG_DONTWAIT);
            if (n < 0 && errno == ENOTSOCK) {
                h->in_socket = 0;
                continue;
            }
        } else if (reads > 0) {
            return 0;
        } else {
            n = read(STDIN_FILENO, buf, sizeof(buf));
        }
        reads++;
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return 0;
        }
        if (n <= 0) {
            return 1;
        }
        for (i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                int leave = 0;

                h->in[h->in_len] = '\0';
                if (h->overlong) {
                    say_error(h, "badarg", "line too long");
                } else {
                    leave = command(h, h->in);
                }
                h->in_len = 0;
                h->overlong = 0;
                if (leave) {
                    return 1;
                }
            } else if (h->in_len + 1 < sizeof(h->in)) {
                h->in[h->in_len++] = buf[i];
            } else {
                h->overlong = 1;
            }
        }
    }
}

static void tick(struct helper *h, uint64_t now)
{
    if (h->src_open) {
        clock_check(h);
    }
    if (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD) {
        uint64_t el = now - h->start_ms;

        ppc_stats_roll(&h->st, el / 1000u, emit_bin, h);
        if (now >= h->next_ev_ms) {
            h->next_ev_ms = now + STATS_EVERY_MS;
            ev_tick(h);
            rcd_second(h, h->ev_last_ms); /* a second in which nothing came */
        }
        if (rcd_over(h)) {
            return;
        }
        if (h->limit_s && el >= (uint64_t)h->limit_s * 1000u) {
            stop_capture(h, PPC_REASON_LIMIT, NULL);
        }
    }
    /* The drop counters are read before anything waiting is judged: a
     * reply lost here since the last reading makes it unjudged (M13). */
    if (h->src_open && h->src.live && h->tb.started && h->state == PPC_STATE_CAPTURING && !h->shed &&
        ((h->sig_ready && ppc_signals_pending(&h->sig) && now >= h->next_signal_ms) ||
         (h->net_ready && ppc_net_pending(&h->net) && now >= h->next_net_ms))) {
        read_drops(h);
    }
    if (h->sig_ready && ppc_signals_pending(&h->sig) && h->tb.started && now >= h->next_signal_ms &&
        h->state == PPC_STATE_CAPTURING && !h->shed) {
        uint64_t wall = h->src_open && h->src.ops->wall_ns ? h->src.ops->wall_ns(&h->src) : clock_ns(CLOCK_REALTIME);

        h->next_signal_ms = now + SIGNAL_EVERY_MS;
        ppc_signals_expire(&h->sig, ppc_timebase_rel(&h->tb, wall), on_late_signal, h);
    }
    /* The network intelligence's late decisions, by the same rule: only
     * while every frame is seen. Twice a second while something waits. */
    if (h->net_ready && ppc_net_pending(&h->net) && h->tb.started && now >= h->next_net_ms &&
        h->state == PPC_STATE_CAPTURING && !h->shed) {
        uint64_t wall = h->src_open && h->src.ops->wall_ns ? h->src.ops->wall_ns(&h->src) : clock_ns(CLOCK_REALTIME);

        h->next_net_ms = now + SIGNAL_EVERY_MS;
        ppc_net_expire(&h->net, ppc_timebase_rel(&h->tb, wall));
    }
    /* PORT's clock (TTLs, waits) only while every frame is seen; its
     * identity said when it changed, from the first second on. */
    if (h->port && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD) && now >= h->next_port_ms) {
        h->next_port_ms = now + PORT_EVERY_MS;
        if (h->tb.started && h->state == PPC_STATE_CAPTURING && !h->shed) {
            uint64_t wall = h->src_open && h->src.ops->wall_ns ? h->src.ops->wall_ns(&h->src) : clock_ns(CLOCK_REALTIME);

            ppc_port_tick(h->port, ppc_timebase_rel(&h->tb, wall));
        }
        say_port_id(h, h->port_gen == 0);
    }
    /* FLOW's second, every second the capture runs: on HOLD and while it
     * sheds too, whose frames pass it unseen (blind made its flows PARTIAL),
     * so its rates fall to what it saw and its series keep their time. */
    if (h->flow && (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD) && now >= h->next_flow_ms) {
        h->next_flow_ms = now + FLOW_EVERY_MS;
        if (!flow_frames_clock(h)) { /* a replay's seconds are its frames' (flow_follow_frame) */
            flow_tick(h);
        }
    }
    if ((h->sig_ready || h->net_ready || h->port || h->flow || h->air_ready) &&
        (h->state == PPC_STATE_CAPTURING || h->state == PPC_STATE_HOLD) && now >= h->next_diag_ms &&
        say_figures(h) == 0) {
        h->next_diag_ms = now + (h->air_ready ? AIR_EVERY_MS : DIAG_EVERY_MS);
    }
    if (h->src_open && h->src.live && now >= h->next_link_ms) {
        h->next_link_ms = now + LINK_EVERY_MS;
        if (h->air) {
            /* a monitor interface has no carrier to lose; it can go away
             * (the adapter unplugged) */
            if (carrier(h->src_iface) < 0) {
                stop_capture(h, PPC_REASON_LINK, "the monitor interface went away");
            }
        } else if (carrier(h->iface) != 1) {
            stop_capture(h, PPC_REASON_LINK, "carrier lost");
        }
    }
    if (now >= h->next_stats_ms) {
        h->next_stats_ms = now + STATS_EVERY_MS;
        if (h->src_open) {
            read_drops(h);
        }
        if (h->state != PPC_STATE_IDLE) {
            say_stats(h, 1);
        }
    }
}

static int run_session(const char *source_spec)
{
    static struct helper h;
    struct sigaction sa;
    char line[PPC_LINE_MAX];
    int leave = 0;

    memset(&h, 0, sizeof(h));
    h.source_spec = source_spec;
    h.pend_f.classes = PPC_CLASSES_ALL;
    h.lock_fd = -1;
    h.save_fd = -1;
    h.xp_fd = -1;
    h.cap_dirfd = -1;
    h.hr_dirfd = -1;
    h.reopen_fd = -1;
    h.conf_fd = -1;
    h.tune_w = -1;
    h.tune_r = -1;
    h.live_fd = -1;
    h.parent = getppid();
    h.self_pid = getpid();
    h.out_socket = 1;
    h.in_socket = 1;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    umask(077);
    errno = 0;
    {
        /* The first to go when memory runs out, never the shell (ADR-016
         * amendment 11, rule 84). Raising it needs no privilege, and it is
         * before the drop: no call is added to the filter. The writer of a
         * recording has it from the fork. */
        int fd = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);

        if (fd < 0 || write(fd, HELPER_OOM_SCORE, sizeof(HELPER_OOM_SCORE) - 1) < 0) {
            LOG_WARN("capture: oom_score_adj not set: %s", strerror(errno));
        }
        if (fd >= 0) {
            close(fd);
        }
        errno = 0;
    }
    if (nice(HELPER_NICE) == -1 && errno != 0) {
        LOG_WARN("capture: nice %d refused: %s", HELPER_NICE, strerror(errno));
    }
    pocketlog_install_crash_handler();
    LOG_INFO("capture: session open, backend %s, nice %d", ppc_source_backend(),
             getpriority(PRIO_PROCESS, 0));
    out_line(&h, line, ppc_evt_format_hello(line, sizeof(line), pocketlog_version(), ppc_source_backend()), 0);
    say_state(&h);

    while (!stop_flag && !leave && !h.peer_gone) {
        struct pollfd p[6];
        int np = 1;
        int ti = -1;
        int li = -1;
        uint64_t now = mono_ms();
        int wait = (int)(h.next_stats_ms > now ? h.next_stats_ms - now : 0);
        int pr;

        if (h.save_fd >= 0 || h.xp_active) {
            wait = 0; /* a save or an export in hand: its next batch, between the app's lines */
        } else if (h.state == PPC_STATE_IDLE || h.state == PPC_STATE_STOPPED) {
            wait = 1000;
        } else if (wait > STATS_EVERY_MS) {
            wait = STATS_EVERY_MS;
        }
        if (h.rcw && h.rcd_phase == PPC_RECP_ENDING && wait > REC_SETTLE_MS) {
            wait = REC_SETTLE_MS;
        }
        p[0].fd = STDIN_FILENO;
        p[0].events = POLLIN | (h.out_len ? POLLOUT : 0);
        p[0].revents = 0;
        if (h.src_open) {
            p[1].fd = h.src.ops->fd(&h.src);
            p[1].events = POLLIN;
            p[1].revents = 0;
            np = 2;
        }
        if (h.tune_r >= 0) {
            ti = np;
            p[ti].fd = h.tune_r;
            p[ti].events = POLLIN;
            p[ti].revents = 0;
            np++;
        }
        if (h.rcw) {
            /* RECORDER: what the writer says, and its pipe while the queue
             * waits for it; both are looked after below, each turn */
            int want = 0;

            p[np + 1].fd = -1;
            p[np].fd = capture_rec_fd(h.rcw, &p[np + 1].fd, &want);
            p[np].events = POLLIN;
            p[np + 1].events = POLLOUT;
            p[np].revents = p[np + 1].revents = 0;
            np += want ? 2 : 1;
        }
        if (h.live_fd >= 0) {
            /* room in the pipe while something waits for it; its reader's
             * going is told without being asked for */
            p[np].fd = h.live_fd;
            p[np].events = live_q.len ? POLLOUT : 0;
            p[np].revents = 0;
            li = np++;
        }
        pr = poll(p, (nfds_t)np, wait);
        if (pr < 0 && errno != EINTR) {
            break;
        }
        if (pr > 0 && (p[0].revents & POLLOUT)) {
            out_flush(&h);
        }
        if (pr > 0 && h.src_open && np >= 2 && ti != 1 && (p[1].revents & (POLLIN | POLLERR | POLLHUP))) {
            ingest(&h);
        }
        if (pr > 0 && ti >= 0 && (p[ti].revents & (POLLIN | POLLERR | POLLHUP))) {
            tuner_read(&h);
        }
        if (pr > 0 && (p[0].revents & (POLLIN | POLLHUP | POLLERR))) {
            leave = read_commands(&h);
        }
        rcd_turn(&h);
        if (pr > 0 && li >= 0 && (p[li].revents & POLLERR)) {
            live_close(&h, PPC_LIVE_GONE);
            if (h.state == PPC_STATE_CAPTURING || h.state == PPC_STATE_HOLD) {
                stop_capture(&h, PPC_REASON_RECEIVER, NULL);
            }
        }
        live_turn(&h);
        if (h.save_fd >= 0 && !leave) {
            save_step(&h);
        }
        if (h.xp_active && !leave) {
            export_step(&h);
        }
        tick(&h, mono_ms());
    }
    save_abort(&h, NULL); /* a save cut short leaves no part file */
    export_abort(&h, NULL); /* nor does an export */
    if (h.live_fd >= 0) {
        close(h.live_fd);
        h.live_fd = -1;
    }
    ppc_live_free(&live_q);
    rcd_leave(&h); /* a recording is left whole: its writer sees to that */
    test_clock_stop();
    if (h.src_open) {
        ppc_source_close(&h.src);
        h.src_open = 0;
    }
    release_lock(&h);
    if (h.view_ready) {
        ppc_view_free(&h.view);
        h.view_ready = 0;
    }
    if (h.sig_ready) {
        ppc_signals_free(&h.sig);
        h.sig_ready = 0;
    }
    if (h.net_ready) {
        ppc_net_free(&h.net);
        h.net_ready = 0;
    }
    if (h.flow) {
        ppc_flow_free(h.flow);
        h.flow = NULL;
    }
    if (h.ev_ready) {
        ppc_evid_free(&h.ev);
        h.ev_ready = 0;
    }
    if (h.in_ready) {
        ppc_intel_free(&h.intl);
        h.in_ready = 0;
    }
    tuner_stop(&h); /* the radio goes back (the tuner also leaves on its own when this helper ends) */
    if (h.air_ready) {
        ppc_air_free(&h.airt);
        h.air_ready = 0;
    }
    if (h.store_ready) {
        ppc_store_free(&h.store);
        h.store_ready = 0;
    }
    if (h.hr_dirfd >= 0) {
        close(h.hr_dirfd);
        h.hr_dirfd = -1;
    }
    ppc_rec_free(h.rcd);
    h.rcd = NULL;
    ppc_hist_free(h.hist);
    h.hist = NULL;
    out_line(&h, line, ppc_evt_format_bye(line, sizeof(line)), 0);
    out_flush(&h);
    LOG_INFO("capture: session end (%s)", stop_flag ? "signal" : h.peer_gone ? "app gone" : "asked");
    return 0;
}

/* ---- decode -------------------------------------------------------------------------- */

/* A capture file of either format SAVE writes (pcapng or classic pcap, by
 * its first four bytes), decoded row by row. */
static int run_decode(const char *path, enum ppc_keep keep)
{
    static struct ppc_capfile rd;
    struct ppc_frame f;
    uint64_t first = 0;
    uint32_t seq = 0;
    uint64_t stored = 0;
    uint64_t wire = 0;
    int r;

    if (ppc_capfile_open(&rd, path) != 0) {
        fprintf(stderr, "pos-capture: %s: %s\n", path, rd.err);
        return 1;
    }
    printf("# seq\trel_us\tdir\tproto\tsrc\tdst\tlen\tstored\tclass\tinfo\n");
    while ((r = ppc_capfile_next(&rd, &f)) == 1) {
        struct ppc_record rec;
        struct ppc_row_text t;
        uint32_t keepn;
        const uint8_t *bytes = f.data;

        if (rd.linktype == PPC_PCAP_LINKTYPE_RADIOTAP) {
            /* AIR: pseudonyms under a zero key, as no session drew one, and
             * management bodies minimised as HEADERS keeps them (rule 25);
             * the row is built from the pseudonymised copy (rule 24) */
            struct ppc_air_frame af;

            ppc_air_decode(NULL, f.data, f.cap_len, f.wire_len, &rec, &af);
            keepn = keep == PPC_KEEP_FULL ? af.len : af.keep_headers;
            bytes = af.bytes;
        } else {
            uint32_t pay = ppc_decode(&f, &rec);

            keepn = ppc_store_len(&rec, pay, f.cap_len, keep);
        }

        seq++;
        if (seq == 1) {
            first = f.ts_ns;
        }
        /* The row is built from what would be kept, exactly as the app
         * sees it, not from the whole frame. */
        ppc_format_row(&rec, bytes, keepn, &t);
        printf("%u\t%llu\t%s\t%s\t%s\t%s\t%u\t%u\t%s\t%s\n", seq,
               (unsigned long long)((f.ts_ns >= first ? f.ts_ns - first : 0) / 1000u), t.dir, t.word,
               t.src, t.dst, (unsigned)rec.wire_len, (unsigned)keepn,
               (rec.flags & PPC_F_AIR) ? ppc_air_class_name(rec.cls) : ppc_class_name(rec.cls), t.info);
        stored += keepn;
        wire += rec.wire_len;
    }
    printf("# frames=%u wire_bytes=%llu stored_bytes=%llu keep=%s\n", seq, (unsigned long long)wire,
           (unsigned long long)stored, keep == PPC_KEEP_FULL ? "full" : "headers");
    if (r < 0) {
        fprintf(stderr, "pos-capture: %s: %s\n", path, rd.err);
    }
    ppc_capfile_close(&rd);
    return r < 0 ? 1 : 0;
}

/* ---- bench --------------------------------------------------------------------------- */

#define BENCH_TEMPLATES 4096

static void bench_item(void *ctx, const struct ppc_ds_item *it)
{
    (*(uint64_t *)ctx) += (uint64_t)it->text[0];
}

/* The list's view and the inspector's dissector on what the store holds
 * (M5, M6): what a filter change, a length order and an inspected packet
 * cost, the helper's work behind a window or an inspect. */
static void bench_view(struct ppc_store *store)
{
    static uint8_t b[65536];
    struct ppc_view v;
    struct ppc_filter f;
    uint64_t t0;
    uint64_t sink = 0;
    double ms_all;
    double ms_tcp;
    double ms_len;
    double us_dissect;
    uint32_t i;
    uint32_t n;

    if (ppc_view_init(&v, PPC_STORE_SUMMARIES) != 0) {
        printf("bench view: no memory\n");
        return;
    }
    memset(&f, 0, sizeof(f));
    f.classes = PPC_CLASSES_ALL;
    t0 = clock_ns(CLOCK_MONOTONIC);
    ppc_view_set(&v, store, 1, PPC_SORT_TIME, &f);
    ms_all = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / 1e6;
    f.classes = 1u << PPC_CLASS_TCP;
    t0 = clock_ns(CLOCK_MONOTONIC);
    ppc_view_set(&v, store, 2, PPC_SORT_LEN, &f);
    ms_tcp = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / 1e6;
    t0 = clock_ns(CLOCK_MONOTONIC);
    ppc_view_prepare(&v, store, 0);
    ms_len = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / 1e6;
    t0 = clock_ns(CLOCK_MONOTONIC);
    for (i = 0; i < 1000; i++) {
        const struct ppc_record *r = ppc_store_get(store, store->last_seq - i);

        n = r ? ppc_store_copy(store, r, b, sizeof(b)) : 0;
        if (r) {
            ppc_dissect(r, b, n, bench_item, &sink);
        }
    }
    us_dissect = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / 1000.0 / 1000.0;
    printf("bench view_all_ms=%.2f view_tcp_ms=%.2f (%u of %u) len_order_ms=%.2f dissect_us=%.1f sink=%llu\n",
           ms_all, ms_tcp, ppc_view_count(&v), ppc_store_count(store), ms_len, us_dissect,
           (unsigned long long)(sink & 1u));
    ppc_view_free(&v);
}

struct bench_evid {
    struct ppc_evid ev;
    struct ppc_intel in;
    int with_in;
};

static void bench_said(void *ctx, const struct ppc_net_said *s)
{
    struct bench_evid *b = ctx;
    struct ppc_ev_obs o;

    if (ppc_evid_from_net(s, 0, NULL, &o)) {
        ppc_evid_note(&b->ev, &o);
        if (b->with_in) {
            ppc_intel_note(&b->in, &o);
        }
    }
}

static int run_bench(uint64_t frames)
{
    static uint8_t tpl[BENCH_TEMPLATES][1600];
    static uint32_t tpl_len[BENCH_TEMPLATES];
    struct ppc_store store;
    struct ppc_stats st;
    struct ppc_frame f;
    struct ppc_record r;
    struct ppc_row_text t;
    uint64_t i;
    uint64_t t0;
    uint64_t sink = 0;
    double ns_decode;
    double ns_store;
    double ns_account;
    double ns_format;
    double ns_net = 0;
    double ns_evid = 0;
    double ns_intel = 0;
    struct ppc_net net;
    struct bench_evid be;
    uint64_t rows;

    for (i = 0; i < BENCH_TEMPLATES; i++) {
        tpl_len[i] = ppc_synth_frame(i, 7, tpl[i]);
    }
    if (ppc_store_init(&store, PPC_STORE_SUMMARIES, PPC_STORE_RING_BYTES) != 0) {
        fprintf(stderr, "pos-capture: bench: no memory for the store\n");
        return 1;
    }
    f.pkttype = PPC_PKT_UNKNOWN;
    f.ts_ns = 0;

    t0 = clock_ns(CLOCK_MONOTONIC);
    for (i = 0; i < frames; i++) {
        f.data = tpl[i % BENCH_TEMPLATES];
        f.cap_len = f.wire_len = tpl_len[i % BENCH_TEMPLATES];
        sink += ppc_decode(&f, &r);
    }
    ns_decode = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / (double)frames;

    t0 = clock_ns(CLOCK_MONOTONIC);
    for (i = 0; i < frames; i++) {
        uint32_t pay;

        f.data = tpl[i % BENCH_TEMPLATES];
        f.cap_len = f.wire_len = tpl_len[i % BENCH_TEMPLATES];
        pay = ppc_decode(&f, &r);
        ppc_store_add(&store, &r, f.data, ppc_store_len(&r, pay, f.cap_len, PPC_KEEP_HEADERS));
    }
    ns_store = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / (double)frames;

    ppc_stats_init(&st);
    t0 = clock_ns(CLOCK_MONOTONIC);
    for (i = 0; i < frames; i++) {
        uint32_t pay;

        f.data = tpl[i % BENCH_TEMPLATES];
        f.cap_len = f.wire_len = tpl_len[i % BENCH_TEMPLATES];
        pay = ppc_decode(&f, &r);
        ppc_store_add(&store, &r, f.data, ppc_store_len(&r, pay, f.cap_len, PPC_KEEP_HEADERS));
        ppc_stats_frame(&st, r.cls, r.wire_len, PPC_FATE_STORED);
        if ((i & 1023u) == 0) {
            ppc_stats_roll(&st, i >> 10, NULL, NULL);
        }
    }
    ns_account = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / (double)frames;

    /* The network intelligence on every frame (M12.1), beside the decoder
     * it follows: its cost is the difference to the first figure. */
    if (ppc_net_init(&net) == 0) {
        t0 = clock_ns(CLOCK_MONOTONIC);
        for (i = 0; i < frames; i++) {
            uint32_t pay;

            f.data = tpl[i % BENCH_TEMPLATES];
            f.cap_len = f.wire_len = tpl_len[i % BENCH_TEMPLATES];
            pay = ppc_decode(&f, &r);
            r.rel_ns = i * 500000u;
            ppc_net_frame(&net, &r, f.data, f.cap_len, pay, (uint32_t)i + 1u);
            if ((i & 1023u) == 0) {
                ppc_net_expire(&net, r.rel_ns);
            }
        }
        ns_net = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / (double)frames;
        sink += net.st.hosts;
        ppc_net_free(&net);
    }
    /* The same with the evidence history listening (N1.0), a mark set early
     * so one window is always filling: its cost is the difference to the
     * figure above. */
    memset(&be, 0, sizeof(be));
    if (ppc_net_init(&net) == 0 && ppc_evid_init(&be.ev) == 0) {
        ppc_net_listen(&net, bench_said, &be);
        t0 = clock_ns(CLOCK_MONOTONIC);
        for (i = 0; i < frames; i++) {
            uint32_t pay;

            f.data = tpl[i % BENCH_TEMPLATES];
            f.cap_len = f.wire_len = tpl_len[i % BENCH_TEMPLATES];
            pay = ppc_decode(&f, &r);
            r.rel_ns = i * 500000u;
            ppc_net_frame(&net, &r, f.data, f.cap_len, pay, (uint32_t)i + 1u);
            if ((i & 1023u) == 0) {
                ppc_net_expire(&net, r.rel_ns);
                ppc_evid_tick(&be.ev, (uint32_t)(r.rel_ns / 1000000u), PPC_EVS_WATCHED);
                if (i == 1024u || (i & 0xfffffu) == 0) {
                    ppc_evid_mark(&be.ev, (uint32_t)(r.rel_ns / 1000000u), PPC_STATE_CAPTURING, (uint32_t)i + 1u, 0);
                }
            }
        }
        ns_evid = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / (double)frames;
        sink += be.ev.total;
        ppc_evid_free(&be.ev);
        ppc_net_free(&net);
    }
    /* The same with the comparison engine fed as the session feeds it (N1.2):
     * every frame, every observation, a tick and a lost-frame reading each
     * 1024 frames; its cost is the difference to the figure above. */
    memset(&be, 0, sizeof(be));
    be.with_in = 1;
    if (ppc_net_init(&net) == 0 && ppc_evid_init(&be.ev) == 0 && ppc_intel_init(&be.in) == 0) {
        ppc_net_listen(&net, bench_said, &be);
        t0 = clock_ns(CLOCK_MONOTONIC);
        for (i = 0; i < frames; i++) {
            uint32_t pay;
            uint32_t ms;

            f.data = tpl[i % BENCH_TEMPLATES];
            f.cap_len = f.wire_len = tpl_len[i % BENCH_TEMPLATES];
            pay = ppc_decode(&f, &r);
            r.rel_ns = i * 500000u;
            ms = (uint32_t)(r.rel_ns / 1000000u);
            ppc_intel_frame(&be.in, ms, PPC_PKT_UNKNOWN, 0);
            ppc_net_frame(&net, &r, f.data, f.cap_len, pay, (uint32_t)i + 1u);
            if ((i & 1023u) == 0) {
                ppc_net_expire(&net, r.rel_ns);
                ppc_evid_tick(&be.ev, ms, PPC_EVS_WATCHED);
                ppc_intel_tick(&be.in, ms, PPC_EVS_WATCHED);
                ppc_intel_counters(&be.in, ms, 1, 0);
                if (i == 1024u || (i & 0xfffffu) == 0) {
                    const struct ppc_ev_mark *mk = ppc_evid_mark(&be.ev, ms, PPC_STATE_CAPTURING, (uint32_t)i + 1u, 0);

                    if (mk) {
                        ppc_intel_mark(&be.in, mk->id, mk->at_ms);
                    }
                }
            }
        }
        ns_intel = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / (double)frames;
        sink += be.ev.total;
        ppc_intel_free(&be.in);
        ppc_evid_free(&be.ev);
        ppc_net_free(&net);
    }

    rows = frames / 10u ? frames / 10u : 1u;
    t0 = clock_ns(CLOCK_MONOTONIC);
    for (i = 0; i < rows; i++) {
        uint8_t b[ROW_BYTES];
        const struct ppc_record *rec = ppc_store_get(&store, store.last_seq - (uint32_t)(i % 1000u));
        uint32_t n = rec ? ppc_store_copy(&store, rec, b, sizeof(b)) : 0;

        if (rec) {
            ppc_format_row(rec, b, n, &t);
            sink += (uint64_t)t.info[0];
        }
    }
    ns_format = (double)(clock_ns(CLOCK_MONOTONIC) - t0) / (double)rows;

    printf("bench frames=%llu\n", (unsigned long long)frames);
    printf("bench decode_ns_per_frame=%.0f\n", ns_decode);
    printf("bench decode_store_ns_per_frame=%.0f\n", ns_store);
    printf("bench decode_store_account_ns_per_frame=%.0f\n", ns_account);
    printf("bench format_row_ns=%.0f\n", ns_format);
    printf("bench decode_net_ns_per_frame=%.0f\n", ns_net);
    printf("bench net_tables_bytes=%u\n",
           (unsigned)(PPC_NET_HOSTS * sizeof(struct ppc_net_host) + PPC_NET_BINDS * sizeof(struct ppc_net_bind) +
                      PPC_NET_DHCP * sizeof(struct ppc_net_dhcp) + sizeof(struct ppc_net)));
    printf("bench decode_net_evid_ns_per_frame=%.0f\n", ns_evid);
    printf("bench evid_bytes=%u\n", (unsigned)(ppc_evid_bytes() + sizeof(struct ppc_evid)));
    printf("bench decode_net_evid_intel_ns_per_frame=%.0f\n", ns_intel);
    printf("bench intel_bytes=%u\n", (unsigned)(ppc_intel_bytes() + sizeof(struct ppc_intel)));
    printf("bench store_fill_permille=%u held=%u sink=%llu\n", ppc_store_fill_permille(&store),
           ppc_store_count(&store), (unsigned long long)(sink & 1u));
    bench_view(&store);
    ppc_store_free(&store);
    return 0;
}

/* ---- main ---------------------------------------------------------------------------- */

static int usage(void)
{
    fprintf(stderr, "usage: pos-capture session [--source SPEC]\n"
                    "       pos-capture decode FILE [--keep headers|full]\n"
                    "       pos-capture bench [FRAMES]\n"
                    "       pos-capture backend\n"
                    "       pos-capture tune IFACE PLAN   (AIR's tuner; started by a session)\n");
    return 2;
}

/* Every descriptor above stderr, however high: close_range where the
 * kernel has it (5.9), else every number up to the descriptor limit. */
static void close_inherited(void)
{
    long max;
    long fd;

#ifdef SYS_close_range
    if (syscall(SYS_close_range, 3u, ~0u, 0u) == 0) {
        return;
    }
#endif
    max = sysconf(_SC_OPEN_MAX);
    if (max < 1024 || max > 1048576) {
        max = max < 1024 ? 1024 : 1048576;
    }
    for (fd = 3; fd < max; fd++) {
        close((int)fd);
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        return usage();
    }
    if (strcmp(argv[1], "backend") == 0) {
        printf("%s\n", ppc_source_backend());
        return 0;
    }
    if (strcmp(argv[1], "decode") == 0) {
        enum ppc_keep keep = PPC_KEEP_HEADERS;

        if (argc == 5 && strcmp(argv[3], "--keep") == 0) {
            if (strcmp(argv[4], "full") == 0) {
                keep = PPC_KEEP_FULL;
            } else if (strcmp(argv[4], "headers") != 0) {
                return usage();
            }
        } else if (argc != 3) {
            return usage();
        }
        return run_decode(argv[2], keep);
    }
    if (strcmp(argv[1], "bench") == 0) {
        unsigned long long n = argc > 2 ? strtoull(argv[2], NULL, 10) : 200000ull;

        if (argc > 3 || n == 0 || n > 100000000ull) {
            return usage();
        }
        return run_bench(n);
    }
    if (strcmp(argv[1], "tune") == 0) {
        /* AIR's tuner (ADR-016 amendment 4, rule 27): stdin and stdout are
         * pipes from and to the session that started it */
        close_inherited();
        return capture_tune_main(argc, argv);
    }
    if (strcmp(argv[1], "session") == 0) {
        const char *spec = getenv("POCKETOS_CAPTURE_SOURCE");

        if (argc == 4 && strcmp(argv[2], "--source") == 0) {
            spec = argv[3];
        } else if (argc != 2) {
            return usage();
        }
        /* Nothing inherited reaches a capture: the session keeps stdin,
         * stdout and stderr (the shell's socketpair and /dev/null) and
         * closes every other descriptor before it opens its own. */
        close_inherited();
        pocketlog_init("pos-capture");
        return run_session(spec);
    }
    return usage();
}
