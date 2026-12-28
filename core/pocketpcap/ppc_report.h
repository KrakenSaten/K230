/*
 * pocketpcap session record (PacketShark R1.0; docs/apps/packetshark/
 * SESSION_RECORD.md is the schema; ADR-016 amendment 5, accepted 2026-12-01).
 *
 * A stopped capture's own account of itself, written as JSON beside the
 * .pcap that SAVE writes, under the same name: what was captured, how, for
 * how long, how much of it was seen, what the analyses found and what each
 * finding rests on, the marks and their evidence, and what the capture
 * could not see. Built from the tables the helper already keeps
 * (ppc_stats, ppc_signals, ppc_net, ppc_evid, ppc_intel, ppc_air); nothing
 * here analyses a frame again.
 *
 * Rules the writer keeps by construction (tests/ppc_report_test.c):
 *
 *   - No text taken from a packet. Strings are this file's own words, the
 *     helper's version, the file's stem, a plain interface name, and
 *     addresses the writer formats itself (dotted IPv4, colon MAC) or FLOW
 *     formatted from a header's bytes (IPv4, IPv6; written only when they
 *     hold nothing but an address's characters). No DNS name, no DHCP host
 *     name, no payload byte.
 *   - AIR: a station appears only by its pseudonym (rule 24): a station
 *     entry whose address is not a pseudonym's form is withheld and
 *     counted. A network's name is written as the capture file has it:
 *     under HEADERS only the session's pseudonym of it (rule 26); under
 *     FULL, whose confirmation keeps names, the name itself (ADR-016
 *     amendment 5, owner's decision 2026-12-01). Probed names never.
 *   - WHEN (N1.2) is observation-only: the comparisons' figures, quality and
 *     reasons are written, never a verdict.
 *   - Deterministic: the same tables give the same bytes. No clock is read,
 *     no allocation is made, every list has a fixed bound and a fixed
 *     order with a full tie-break, and every number is an integer.
 *   - Bounded: at most PPC_REPORT_MAX bytes; the bounds below keep the
 *     largest record under it (asserted with saturated tables), and the
 *     writer refuses rather than cut a record short.
 *
 * Evidence references: every packet the record points at is
 * {"packet": <the session's number>, "state": "in_file" | "not_in_file" |
 * "expired", "frame": <its 1-based number in the .pcap> | null}, decided
 * by the caller's locate function (the helper knows which packets the file
 * holds). A first pass with a collecting locate function lists them.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_REPORT_H
#define PPC_REPORT_H

#include "ppc_air.h"
#include "ppc_evid.h"
#include "ppc_flow.h"
#include "ppc_intel.h"
#include "ppc_net.h"
#include "ppc_port.h"
#include "ppc_proto.h"
#include "ppc_signals.h"
#include "ppc_stats.h"
#include "ppc_store.h"

#include <stddef.h>
#include <stdint.h>

#define PPC_REPORT_SCHEMA "doors.packetshark.session"
/* Version 2 (R3): coverage says where its losses are counted
 * (`loss_counted_at`) and where they cannot be (`losses_not_counted`), and
 * the limitations carry `losses_before_capture_not_counted`. No key of
 * version 1 changed its meaning. */
#define PPC_REPORT_VERSION 6
/* Version 3 (PORT, ADR-016 amendment 7): a `port` object - the groups
 * joined, the switch's own protocols, VLANs and IPv6's infrastructure,
 * their events. Under rule 44 a neighbour's names are written only when
 * it advertises an infrastructure capability (or the capture kept FULL);
 * they are the one text from a packet a record holds. No key of version 2
 * changed its meaning. */
/* Version 4 (FLOW, docs/apps/packetshark/FLOW.md §4): a `flows` object -
 * the totals, the PPC_REPORT_FLOWS flows with the most bytes (their ends,
 * ports, protocol, the service a port is taken for, marked inferred,
 * bytes and packets each way, first and last ms, state and flags, who
 * began it as seen or inferred, evidence references), the
 * PPC_REPORT_TALKERS top talkers and the services. No name a DNS answer
 * gave is written (privacy.flow_names "withheld"). Null for AIR and when
 * FLOW did not run. No key of version 3 changed its meaning. */
/* Version 5 (EVIDENCE OUT, docs/apps/packetshark/EVIDENCE.md §1): SAVE
 * writes pcapng by default, classic pcap when asked. The `capture` object
 * gains `format` ("pcapng" or "pcap"); session.capture_file names the file
 * with its extension, and session.capture_format is "pcapng-ethernet" or
 * "pcapng-radiotap" for a pcapng (as before, "pcap-ethernet" or
 * "pcap-radiotap", for a classic file). A frame number is the packet's
 * place in either file. No key of version 4 changed its meaning. */
/* Version 6 (AIR W2, ADR-016 amendment 17): `air` gains `facts` - what
 * access points did, by BSSID and with the session's pseudonym of a name
 * under HEADERS (rule 117); each access point its beacons heard of those
 * due and what it says of its channel; each channel its retries and what
 * its access points say. The evidence counts gain `air_fact`. No key of
 * version 5 changed its meaning. */
#define PPC_REPORT_MAX (192u * 1024u)
/* Lists and how many of each are written, at most. */
#define PPC_REPORT_DEVICES 64u
#define PPC_REPORT_APS 64u
#define PPC_REPORT_STATIONS 64u
#define PPC_REPORT_SIGNAL_REFS 4u /* packets named for each finding counter */
#define PPC_REPORT_FLOWS 32u
#define PPC_REPORT_TALKERS 16u
/* Distinct packets one record can name, at most: findings, signals,
 * servers, leases, the slowest answers, the marks' rows and comparisons,
 * PORT's entries, and four for each flow listed (version 4). */
#define PPC_REPORT_REFS (1024u + 4u * PPC_REPORT_FLOWS)

/* Where a referenced packet is. */
enum ppc_report_where {
    PPC_RW_EXPIRED = 0, /* it has left the buffer: its number is all that is left */
    PPC_RW_NOT_IN_FILE, /* its summary is in memory, its bytes are not, so the file does not hold it */
    PPC_RW_IN_FILE,     /* the file holds it, as frame `frame` */
};

struct ppc_report_ref {
    uint8_t where;  /* enum ppc_report_where */
    uint32_t frame; /* PPC_RW_IN_FILE: 1-based frame number in the .pcap */
};

typedef void (*ppc_report_locate_fn)(void *ctx, uint32_t seq, struct ppc_report_ref *out);

struct ppc_report_in {
    /* the files */
    const char *stem;            /* "capture-20261201-101500": the session's id */
    unsigned format;             /* the capture file's: PPC_XF_PCAPNG (0, the default) or PPC_XF_PCAP (version 5) */
    uint32_t in_file;            /* packets the capture file holds */
    uint64_t pcap_bytes;         /* its size */
    /* who wrote it */
    const char *version;         /* the helper's */
    const char *build;           /* "" or "unknown" when not known */
    /* the capture */
    int air;
    const char *iface;           /* written only when it is a plain name */
    const uint8_t *gateway;      /* this device's own IPv4 gateway on it, for COMPARE; NULL not known */
    uint32_t speed;              /* Mbit/s, 0 unknown */
    unsigned keep;               /* enum ppc_keep */
    unsigned cfilter;            /* enum ppc_cfilter */
    int promisc;
    int mirror;                  /* a mirror port's: copies recognised (ADR-016 amendment 12) */
    uint32_t copies;             /* and how many there were */
    int live_out;                /* it was sent live: the connection it went over was left out (amendment 13) */
    uint32_t limit_s;            /* 0: no limit */
    const struct ppc_air_plan *plan; /* AIR; NULL or n 0: a replay */
    int replay;                  /* a file or the synthetic source, not an interface */
    int wireless;                /* a live Wi-Fi interface in managed mode (AIR is `air`) */
    int clock_set;
    uint64_t start_wall_s;       /* 0: the clock was not set */
    uint64_t stop_wall_s;
    uint32_t clock_steps;
    uint64_t duration_ms;
    unsigned reason;             /* enum ppc_reason */
    uint32_t lead_ms;            /* the first packet, in ms since START: the tables count from it */
    int losses_known;            /* the last reading of the drop counters succeeded */
    /* what was kept and counted */
    const struct ppc_stats *st;
    const struct ppc_store *store; /* NULL: nothing was stored */
    /* the analyses: NULL when they could not start or do not apply */
    const struct ppc_signals *sig;
    const struct ppc_net *net;
    const struct ppc_evid *ev;
    const struct ppc_intel *intl;
    const struct ppc_air *airt;
    const struct ppc_port *port;   /* PORT (version 3); NULL: not running */
    const struct ppc_flow *flow;   /* FLOW (version 4); NULL: not running */
    /* evidence references */
    ppc_report_locate_fn locate;
    void *ctx;
};

/* The record, NUL-terminated, into buf. Returns its length, or -1 when it
 * does not fit (the caller writes no record then). */
int ppc_report_write(const struct ppc_report_in *in, char *buf, size_t cap);

/* The record's file name is the capture's with ".json" for ".pcap":
 * ppc_record_name_of() and ppc_record_name_ok() in ppc_proto.h, which the
 * shell links to delete a record with its capture. */

/* Words, for the schema's tests. */
const char *ppc_report_kind_id(unsigned ev_kind);   /* enum ppc_ev_kind */
const char *ppc_report_event_id(unsigned net_kind); /* enum ppc_net_kind */

#endif
