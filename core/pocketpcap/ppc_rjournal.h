/*
 * pocketpcap recording journal (RECORDER; docs/apps/packetshark/RECORDER.md
 * §4; ADR-016 amendment 10).
 *
 * A recording is a folder: packet segments (pcapng files) and one journal.
 * The journal is the recording's single source of truth for everything but
 * the packets' bytes: when it ran and how, what it counted every ten
 * seconds, the events and the busiest flows, each segment's birth, close and
 * removal, every gap, and why it ended. It is append-only and nothing in it
 * is ever rewritten, so a power cut can tear its last record and nothing
 * else.
 *
 * Layout: a 16-byte head ("PSJRNL1\n", version u16, 6 zero bytes), then
 * records: type u8, flags u8 (0), payload length u16, CRC-32 u32 (IEEE, over
 * type, flags, length and payload), payload. Little-endian throughout, every
 * field written by itself (no struct is copied). A reader stops at the first
 * record that is short or whose CRC is wrong: what is before it stands, what
 * is after it is not read.
 *
 * Privacy (ADR-016 amendment 10): a journal holds counts, addresses, flows'
 * ends and events, never a packet's bytes, a DNS name, a host name, an
 * identity or a network name. An event's a and b are written as rule 44 lets
 * the session record write them (the caller asks ppc_port_event_names()).
 *
 * Pure: formats and reads bytes, opens no file. Every byte read is hostile.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_RJOURNAL_H
#define PPC_RJOURNAL_H

#include "ppc_proto.h"
#include "ppc_record.h"

#include <stddef.h>
#include <stdint.h>

#define PPC_RJ_VERSION 1u
#define PPC_RJ_HEAD_LEN 16u
#define PPC_RJ_REC_HEAD 8u
#define PPC_RJ_REC_MAX 1024u     /* a record whole, head included */

#define PPC_RJ_BUCKET_MS 10000u  /* a bucket of the history */
#define PPC_RJ_FLOWS_MS 60000u   /* a record of the busiest flows */
#define PPC_RJ_FLOWS 8u          /* flows in one */

enum ppc_rj_type {
    PPC_RJ_SESSION = 1, /* first, once */
    PPC_RJ_BUCKET,      /* every PPC_RJ_BUCKET_MS, the last one shorter */
    PPC_RJ_EVENT,       /* a NETWORK or PORT event: new, or seen again (at most once a minute) */
    PPC_RJ_FLOWS_T,     /* every PPC_RJ_FLOWS_MS */
    PPC_RJ_MARK,
    PPC_RJ_SEG_OPEN,    /* before the segment's file is made */
    PPC_RJ_SEG_CLOSE,   /* once its file is whole, synced and named. Segments close by rising number; a
                         * second one for a segment closed before only sets PPC_RJS_PROTECTED (a mark came to
                         * keep it) and changes nothing else: it is not counted again */
    PPC_RJ_SEG_GONE,    /* before its file is removed (WHEN FULL: KEEP THE NEWEST); and by recovery, before
                         * RECOVERED, for a closed segment whose file it did not find */
    PPC_RJ_NOTE,        /* something that happened to the recording itself */
    PPC_RJ_END,         /* last, once; a journal without one was interrupted */
    PPC_RJ_RECOVERED,   /* an interrupted recording was opened: what was found, what was cut */
    PPC_RJ_TYPES
};

/* Times are ms on the session's clock (since START), as marks are. */

struct ppc_rj_session {
    uint64_t start_wall_ns;       /* 0: the clock was not set */
    uint64_t budget;              /* bytes, the journal included */
    uint32_t limit_s;
    uint32_t lead_ms;             /* unused at START (0): the first bucket says nothing of it */
    uint16_t proto;               /* PPC_PROTO_VERSION */
    uint8_t roll;                 /* enum ppc_rec_full */
    uint8_t cfilter;              /* enum ppc_cfilter */
    uint8_t live;                 /* 0: a replay or the generator */
    uint8_t wireless;
    uint8_t mirror;               /* a mirror port (amendment 12, rule 91); never with wireless */
    char iface[PPC_IFACE_MAX];    /* what the person chose; "" when not plain */
    char version[24];             /* "0.6.0" */
};

/* Bucket flags. */
#define PPC_RJB_LOSS_UNKNOWN 0x01u /* a drop counter could not be read */
#define PPC_RJB_SHED 0x02u         /* counted only, for some of it */
#define PPC_RJB_HOLD 0x04u
#define PPC_RJB_UNWRITTEN 0x08u    /* packets stored in memory but not written */
#define PPC_RJB_SHORT 0x10u        /* shorter than PPC_RJ_BUCKET_MS: the last one */

struct ppc_rj_bucket {
    uint32_t index;               /* starts at index * PPC_RJ_BUCKET_MS */
    uint32_t frames;              /* everything seen, whatever became of it */
    uint64_t bytes;               /* on the wire */
    uint32_t cls_bytes[PPC_CLASS_COUNT];
    uint32_t peak_bytes;          /* its busiest second */
    uint32_t peak_frames;
    uint32_t written;             /* packets that went to a segment */
    uint32_t unwritten;           /* stored in memory, not written: the card was behind */
    uint32_t shed;                /* counted, not stored */
    uint32_t held;                /* counted on HOLD */
    uint32_t kdrop;               /* the capture socket's drops */
    uint32_t ifdrop;
    uint16_t findings[PPC_SIGNAL_COUNT]; /* at most 65535 */
    uint16_t flows_active;        /* flows with a packet in it */
    uint16_t flows_new;
    uint8_t flags;                /* PPC_RJB_* */
};

enum ppc_rj_src { PPC_RJ_SRC_NET = 1, PPC_RJ_SRC_PORT = 2 };

struct ppc_rj_event {
    uint32_t id;                  /* the event within the recording: the same when seen again */
    uint32_t t_ms;                /* when the packet that showed it last came */
    uint32_t first_ms;
    uint32_t count;               /* times seen so far */
    uint32_t seq;                 /* that packet, by its number in the session; 0 none */
    uint32_t seq2;                /* the earlier packet it is weighed against; 0 none */
    uint8_t src;                  /* enum ppc_rj_src */
    uint8_t kind;                 /* enum ppc_net_kind or ppc_port_kind */
    uint8_t sev;                  /* enum ppc_net_sev */
    char a[PPC_ADDR_TEXT];        /* addresses, or what rule 44 lets be written; "" none */
    char b[PPC_ADDR_TEXT];
    char mac[PPC_MAC_TEXT];
    char mac2[PPC_MAC_TEXT];
};

struct ppc_rj_flow {
    uint32_t id;                  /* FLOW's, never reused in a session */
    uint8_t l4;
    uint8_t alen;                 /* 4 or 16 */
    uint8_t a[16];
    uint8_t b[16];
    uint16_t a_port;
    uint16_t b_port;
    uint32_t bytes_ab;            /* in this minute */
    uint32_t bytes_ba;
    uint32_t packets;
};

/* The busiest flows of one minute, the most bytes first. Not every flow:
 * said wherever it is shown. */
struct ppc_rj_flows {
    uint32_t index;               /* starts at index * PPC_RJ_FLOWS_MS */
    uint32_t active;              /* flows with a packet in the minute */
    uint8_t n;
    struct ppc_rj_flow f[PPC_RJ_FLOWS];
};

struct ppc_rj_mark {
    uint32_t id;
    uint32_t at_ms;
};

#define PPC_RJS_PROTECTED 0x01u   /* a mark keeps it: not removed while others can be */
#define PPC_RJS_SALVAGED 0x02u    /* closed by recovery, not by the recording */

struct ppc_rj_seg {               /* SEG_OPEN (n, t0_ms, first_seq), SEG_CLOSE (all), SEG_GONE (all, as it was) */
    uint32_t n;                   /* from 1; its file is seg-<n, six digits>.pcapng */
    uint32_t t0_ms;               /* its first and last packet */
    uint32_t t1_ms;
    uint32_t first_seq;
    uint32_t last_seq;
    uint32_t packets;
    uint64_t bytes;               /* the file's */
    uint8_t flags;                /* PPC_RJS_* */
};

enum ppc_rj_note {
    PPC_RJN_CLOCK_STEP = 1,       /* value: the step in ms, signed */
    PPC_RJN_HOLD_ON,
    PPC_RJN_HOLD_OFF,
    PPC_RJN_SHED_ON,
    PPC_RJN_SHED_OFF,
    PPC_RJN_UNWRITTEN,            /* value: packets in a row that were not written */
    PPC_RJN_PROTECT_FULL,         /* marks no longer keep their packets: half the budget is kept for marks already */
    PPC_RJN_LEAD,                 /* value: the first packet, ms after START */
    PPC_RJN_LOSS_UNKNOWN,
    PPC_RJN_NOTES
};

struct ppc_rj_note_rec {
    uint32_t t_ms;
    uint8_t note;                 /* enum ppc_rj_note; another one is kept and ignored */
    int64_t value;
};

struct ppc_rj_end {
    uint32_t t_ms;
    uint8_t why;                  /* enum ppc_rec_end (ppc_proto.h) */
    uint8_t losses_known;
    uint64_t seen, stored, held, shed, kdrop, ifdrop;
    uint64_t written;             /* packets ever written */
    uint64_t unwritten;
    uint64_t removed;             /* packets written and removed since */
    uint32_t segments;            /* files kept */
    uint32_t segments_gone;
    uint64_t bytes_kept;          /* the kept segments' */
    uint64_t bytes_written;       /* every segment's, removed ones included */
};

struct ppc_rj_recovered {
    uint32_t t_ms;                /* the last moment anything is known of */
    uint32_t salvaged_seg;        /* the open segment that was closed; 0 none */
    uint32_t salvaged_packets;
    uint32_t cut_bytes;           /* torn bytes cut from that segment */
    uint32_t journal_cut;         /* torn bytes cut from the journal */
    uint32_t missing;             /* closed segments whose file was not there: each got its SEG_GONE */
};

struct ppc_rj_rec {
    uint8_t type;                 /* enum ppc_rj_type */
    union {
        struct ppc_rj_session session;
        struct ppc_rj_bucket bucket;
        struct ppc_rj_event event;
        struct ppc_rj_flows flows;
        struct ppc_rj_mark mark;
        struct ppc_rj_seg seg;
        struct ppc_rj_note_rec note;
        struct ppc_rj_end end;
        struct ppc_rj_recovered recovered;
    } u;
};

/* The head: PPC_RJ_HEAD_LEN bytes, or -1 when cap is smaller. */
int ppc_rj_head(uint8_t *buf, size_t cap);
/* 0 when buf starts with a head this version reads; -1 otherwise. */
int ppc_rj_head_ok(const uint8_t *buf, size_t n);

/* One record: its bytes, or -1 when it does not fit or cannot be written
 * (a text that is not printable ASCII, n past PPC_RJ_FLOWS). */
int ppc_rj_put(uint8_t *buf, size_t cap, const struct ppc_rj_rec *r);

/* The record at buf: the bytes it took; 0 when n holds no whole one (the
 * end, or a torn tail); -1 when what is there is not a record (a wrong CRC,
 * a length past PPC_RJ_REC_MAX or not its type's, a field past its range).
 * A type this version does not know but whose CRC holds is returned with
 * its type and nothing else: the caller skips it. */
int ppc_rj_get(const uint8_t *buf, size_t n, struct ppc_rj_rec *r);

uint32_t ppc_rj_crc32(uint32_t crc, const uint8_t *p, size_t n);

/* The names of a recording's folder and files, and enum ppc_rec_end, are
 * ppc_proto.h's (RECORDER, protocol 14): the app lists, names and deletes by
 * them without this library. */

#endif
