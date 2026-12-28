/*
 * pocketpcap AIR: 802.11 monitor-mode frames with radiotap
 * (docs/apps/packetshark/WIFI_MONITOR.md; ADR-016 amendment 4).
 *
 *   radiotap   the header a monitor interface puts before every frame:
 *              walked word by word with the radiotap alignment rules;
 *              unknown or vendor fields end the walk (what was read so far
 *              stands, the frame is still decoded: PPC_AIRF_RT_PARTIAL)
 *   decode     one frame to the 96-byte record (PPC_F_AIR set), and the
 *              stored copy: the FCS removed, every station address replaced
 *              by its pseudonym (rule 24), the bytes HEADERS keeps counted
 *              (rule 25)
 *   tables     access points by BSSID, stations by pseudonym, channels by
 *              frequency: fixed-size, allocated once at START, full tables
 *              count what they could not list
 *
 * The bytes are hostile: every read is bounds-checked, there is no
 * allocation after init, no recursion, and every loop has a fixed bound
 * (eight radiotap present words, the IEs inside the stored body).
 *
 * How an AIR record uses the fields of struct ppc_record:
 *   cls       enum ppc_air_class (the eight class counters, AIR's legend)
 *   l3, l4    PPC_L3_NONE, 0 (port filters never match)
 *   app       frame type << 4 | subtype
 *   tcp_flags the frame control's flags byte
 *   info      PPC_INFO_AIR
 *   sport     the frequency in MHz (radiotap), 0 unknown
 *   dport     the sequence number (management and data frames)
 *   src       transmitter (TA) in [0..5]; the BSSID in [8..13], with
 *             src[14] = 1 when the frame names one
 *   dst       receiver (RA) in [0..5]
 *   smac/dmac the same TA and RA (protocol 13's filter); no direction flag,
 *             no VLAN
 *   a        (uint8_t)rssi << 24 | channel << 16 | rate (see PPC_AIR_RATE_*)
 *   b         PPC_AIRF_* in the low 16 bits; a reason or status code in the
 *             high 16 (deauthentication, disassociation, authentication,
 *             association response); for a beacon or probe response, the
 *             security summary (enum ppc_air_sec) in bits 12..15
 *   wire_len  the 802.11 frame's length without radiotap and FCS
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_AIR_H
#define PPC_AIR_H

#include "ppc_proto.h"
#include "ppc_record.h"

#include <stddef.h>
#include <stdint.h>

/* The eight classes of an AIR capture, in the order of the class counters
 * (part of the protocol: the shell's legend). */
enum ppc_air_class {
    PPC_AC_BEACON = 0, /* beacons */
    PPC_AC_PROBE,      /* probe requests and responses */
    PPC_AC_MGMT,       /* other management: authentication, association, action */
    PPC_AC_CTRL,       /* control: RTS, CTS, ACK, block ack, PS-poll */
    PPC_AC_DATA,       /* data frames sent in the clear (and null frames) */
    PPC_AC_PROTECTED,  /* data frames with the protected bit: encrypted */
    PPC_AC_LEAVE,      /* deauthentication and disassociation */
    PPC_AC_OTHER,      /* extension frames, malformed, unknown */
};

/* Frame types. */
#define PPC_AIR_T_MGMT 0u
#define PPC_AIR_T_CTRL 1u
#define PPC_AIR_T_DATA 2u
#define PPC_AIR_T_EXT 3u

/* Management subtypes used by name. */
#define PPC_AIR_ST_ASSOC_REQ 0u
#define PPC_AIR_ST_ASSOC_RESP 1u
#define PPC_AIR_ST_REASSOC_REQ 2u
#define PPC_AIR_ST_REASSOC_RESP 3u
#define PPC_AIR_ST_PROBE_REQ 4u
#define PPC_AIR_ST_PROBE_RESP 5u
#define PPC_AIR_ST_BEACON 8u
#define PPC_AIR_ST_ATIM 9u
#define PPC_AIR_ST_DISASSOC 10u
#define PPC_AIR_ST_AUTH 11u
#define PPC_AIR_ST_DEAUTH 12u
#define PPC_AIR_ST_ACTION 13u
#define PPC_AIR_ST_ACTION_NOACK 14u

/* Record b, low 16 bits. */
#define PPC_AIRF_FCS 0x0001u        /* the frame came with an FCS, removed from the stored copy */
#define PPC_AIRF_BAD_FCS 0x0002u    /* the radio said the FCS was wrong */
#define PPC_AIRF_PROTECTED 0x0004u  /* the protected bit: encrypted body */
#define PPC_AIRF_TA_RANDOM 0x0008u  /* the transmitter's real address was locally administered */
#define PPC_AIRF_TA_PSEUDO 0x0010u  /* the transmitter is shown by pseudonym */
#define PPC_AIRF_RA_PSEUDO 0x0020u  /* the receiver is shown by pseudonym */
#define PPC_AIRF_TA_AP 0x0040u      /* the transmitter is an access point (its BSSID) */
#define PPC_AIRF_RT_PARTIAL 0x0080u /* radiotap had a field this walk does not know: read up to it */
#define PPC_AIRF_RETRY 0x0100u      /* the retry bit */
#define PPC_AIRF_HIDDEN 0x0200u     /* a beacon with an empty or zeroed SSID */
#define PPC_AIRF_IES_CUT 0x0400u    /* a beacon or probe response whose elements do not end where it ends */
#define PPC_AIR_SEC_SHIFT 12u       /* beacons and probe responses: enum ppc_air_sec in bits 12..15 */

/* Record a, low 16 bits: the rate. */
#define PPC_AIR_RATE_MCS 0x8000u    /* HT MCS in the low 7 bits */
#define PPC_AIR_RATE_VHT 0x4000u    /* VHT: MCS in bits 0..3, streams in bits 4..6 */
/* otherwise the legacy rate in 500 kb/s units (0: unknown) */

/* An access point's security, from its beacon or probe response. */
enum ppc_air_sec {
    PPC_AIR_SEC_UNKNOWN = 0,
    PPC_AIR_SEC_OPEN,
    PPC_AIR_SEC_WEP,
    PPC_AIR_SEC_WPA,     /* WPA (vendor IE) only */
    PPC_AIR_SEC_WPA2,    /* RSN with PSK or 802.1X */
    PPC_AIR_SEC_WPA3,    /* RSN with SAE (or SAE-EXT, Suite B) */
    PPC_AIR_SEC_WPA23,   /* RSN offering both PSK and SAE */
    PPC_AIR_SEC_OWE,     /* RSN with OWE: encrypted, no password */
    PPC_AIR_SEC_ENT,     /* RSN with 802.1X only: enterprise */
    PPC_AIR_SEC_COUNT
};
const char *ppc_air_sec_name(unsigned sec);

/* ---- radiotap ------------------------------------------------------------------------ */

struct ppc_rtap {
    uint16_t len;          /* the header's length: the 802.11 frame starts here */
    uint32_t present0;     /* the first present word */
    uint8_t words;         /* present words read */
    uint8_t partial;       /* the walk stopped at a field it does not know */
    uint8_t has_tsft, has_flags, has_rate, has_chan, has_signal, has_mcs, has_vht;
    uint64_t tsft;
    uint8_t flags;         /* IEEE80211_RADIOTAP_F_*: 0x10 FCS at the end, 0x40 bad FCS */
    uint16_t flags_off;    /* where the flags byte is, from the header's start */
    uint8_t rate;          /* 500 kb/s units */
    uint16_t freq;         /* MHz */
    uint16_t chan_flags;
    int8_t signal;         /* dBm, the combined signal */
    uint8_t chains;        /* per-chain signals read (at most 4) */
    int8_t chain_signal[4];
    uint8_t mcs_known, mcs_flags, mcs_index;
    uint16_t vht_known;
    uint8_t vht_flags, vht_bw, vht_mcs, vht_nss;
};
#define PPC_RT_F_FCS 0x10u
#define PPC_RT_F_BADFCS 0x40u
#define PPC_RT_F_SHORTGI 0x80u

/* Walk the radiotap header at b[0..n). 0, or -1 when there is none (too
 * short, a version other than 0, a length past the bytes). */
int ppc_rtap_parse(const uint8_t *b, uint32_t n, struct ppc_rtap *rt);

/* ---- pseudonyms (ADR-016 amendment 4, rule 24) ---------------------------------------- */

#define PPC_AIR_KEY 16u
/* The pseudonym's first octet: unicast, locally administered. */
#define PPC_AIR_PSEUDO_OCTET 0x0eu

/* SipHash-2-4 of n bytes under a 16-byte key. */
uint64_t ppc_siphash24(const uint8_t key[PPC_AIR_KEY], const uint8_t *in, size_t n);
/* The pseudonym of a MAC under key: 0e followed by 40 bits of its hash. */
void ppc_air_pseudonym(const uint8_t key[PPC_AIR_KEY], const uint8_t mac[6], uint8_t out[6]);
/* 1 when m is a pseudonym's form (first octet 0e). */
int ppc_air_is_pseudo(const uint8_t m[6]);

/* ---- channels ------------------------------------------------------------------------ */

/* The channel number of a frequency in MHz (2.4, 5 and 6 GHz), 0 when none. */
unsigned ppc_air_freq_chan(unsigned freq);
/* The frequency of a channel: 1..14 is 2.4 GHz, 32..177 is 5 GHz. 0 when none. */
unsigned ppc_air_chan_freq(unsigned chan);

/* ---- the tables and the decoder ------------------------------------------------------- */

#define PPC_AIR_BSS 256u
#define PPC_AIR_STA 1024u
#define PPC_AIR_CHANS 48u
#define PPC_AIR_SSID 32u
/* The largest 802.11 frame kept (A-MSDU in a VHT MPDU is 11454 bytes): a
 * longer one is stored cut and flagged truncated. */
#define PPC_AIR_FRAME_MAX 12288u
/* The longest radiotap header stored: a longer one (the field allows 65535
 * bytes) makes the frame malformed and nothing of it is stored. */
#define PPC_AIR_RTAP_MAX 512u

/* How long after a new channel label a frame may still be the last channel's
 * (heard_at). On Unit B 119 of 120 such beacons came within 5 ms and the last
 * at 5.3 ms, none later (VERIFIED, 2026-12-28; PACKETSHARK_R2_GATE.md). */
#define PPC_AIR_SETTLE_US 10000u

#define PPC_AIR_NAMES 3u      /* names answered before it is a fact */
#define PPC_AIR_FACTS 64u     /* facts held; the one longest quiet makes room */
#define PPC_AIR_RECENT_US 60000000u /* an access point unheard for this long is not counted on */

struct ppc_air_bss {
    uint8_t bssid[6];
    uint8_t used;
    uint8_t ssid_len;          /* 0 with hidden: a hidden network */
    char ssid[PPC_AIR_SSID + 1]; /* printable ASCII, others '.'; NUL-terminated */
    uint8_t hidden;
    uint8_t sec;               /* enum ppc_air_sec */
    uint8_t chan;              /* from its DS set or HT operation, else the radio's */
    uint8_t ht, vht;           /* it advertised HT / VHT capabilities */
    uint16_t freq;             /* where it was heard last */
    uint16_t bint;             /* beacon interval in TU */
    int8_t rssi_last, rssi_min, rssi_max;
    uint16_t stations;         /* stations seen associated with it */
    uint32_t beacons, probe_resps, frames, leaves;
    uint64_t first_us, last_us;
    /* W2 (ADR-016 amendment 17). */
    uint64_t exp_milli;        /* thousandths of a beacon due while the radio listened on its channel */
    uint32_t heard;            /* beacons heard in that time (rule 112) */
    uint32_t visit;            /* and since the radio last came to its channel */
    uint8_t counting;          /* 0 until the visit it was first heard in is over: that one was chosen by hearing it */
    uint8_t has_load, load;    /* its last BSS Load: channel use, of 255 (rule 113) */
    uint16_t load_sta;         /* and the stations it says it has */
    uint8_t own_chan, next_chan; /* its channel in two beacons running, and one seen once */
    uint8_t own_sec, next_sec;   /* its security, the same way */
    uint8_t name_sec;          /* the security its name was last compared with */
    uint8_t name_said;         /* its name is in a SAME NAME fact */
    uint8_t nanswers;          /* names it answered probes with, at most PPC_AIR_NAMES */
    uint64_t name_id;          /* its name, keyed; 0 none heard */
    uint64_t answers[PPC_AIR_NAMES];
};

/* What access points did that is worth a look (rule 114): a fact each, never
 * a verdict. The order is the protocol's (air.fact). */
enum ppc_air_fact_kind {
    PPC_AFK_NONE = 0,
    PPC_AFK_NAME_SEC, /* one name, two kinds of security: from, to (enum ppc_air_sec), other the earlier one */
    PPC_AFK_CHANNEL,  /* its own channel changed: from, to */
    PPC_AFK_SECURITY, /* its security changed: from, to (enum ppc_air_sec) */
    PPC_AFK_NAMES,    /* it answered probes with several names: to how many */
    PPC_AFK_COUNT
};

struct ppc_air_fact {
    uint8_t kind;
    uint8_t from, to;
    uint8_t bssid[6];
    uint8_t other[6];         /* zero none */
    uint32_t seq;             /* the frame that showed it last */
    uint32_t count;           /* how often */
    uint64_t first_us, last_us;
};

struct ppc_air_sta {
    uint8_t mac[6];            /* the pseudonym, never the real address */
    uint8_t used;
    uint8_t randomised;        /* its real address was locally administered */
    uint8_t bssid[6];          /* the access point it was seen with, zero none */
    uint8_t has_bssid;
    int8_t rssi_last, rssi_min, rssi_max;
    uint16_t freq;
    uint32_t frames, bytes, probes, joins, leaves;
    uint64_t first_us, last_us;
};

struct ppc_air_chan {
    uint16_t freq;
    uint8_t used;
    int8_t rssi_max;
    uint32_t frames, bytes, beacons, mgmt, data;
    uint32_t retries;          /* of data, sent again (the retry bit) */
    uint64_t airtime_us;       /* estimated from length and rate */
    uint64_t dwell_ms;         /* time the radio was told to listen here (the tuner) */
};

/* struct ppc_air_totals is the `air` line's (ppc_proto.h). */

enum ppc_air_tuner_state {
    PPC_AIR_TUNER_NONE = 0, /* not an AIR capture, or not yet */
    PPC_AIR_TUNER_READY,    /* listening as planned */
    PPC_AIR_TUNER_FAILED,   /* it reported a failure */
    PPC_AIR_TUNER_GONE,     /* it ended (its pipe closed) */
};

/* What an AIR frame says that the evidence history keeps (ADR-016
 * amendment 4, rule 29): enum ppc_ev_kind's AIR kinds. */
enum ppc_air_event {
    PPC_AIR_EV_NONE = 0,
    PPC_AIR_EV_BSS_NEW, /* an access point heard for the first time */
    PPC_AIR_EV_STA_NEW, /* a station heard for the first time */
    PPC_AIR_EV_JOIN,    /* authentication or (re)association */
    PPC_AIR_EV_LEAVE,   /* deauthentication or disassociation */
    PPC_AIR_EV_FACT,    /* an access point's fact: code is enum ppc_air_fact_kind */
};

struct ppc_air_said {
    enum ppc_air_event ev;
    uint32_t seq;        /* its packet */
    uint64_t rel_ns;     /* its time, as the record's */
    uint8_t mac[6];      /* the station's pseudonym, or the BSSID for BSS_NEW */
    uint8_t bssid[6];    /* the access point concerned, zero none */
    uint8_t group;       /* sent to a group address (a broadcast deauthentication) */
    uint8_t subtype;
    uint16_t code;       /* reason or status code */
    uint16_t freq;
    int8_t rssi;
};
typedef void (*ppc_air_said_fn)(void *ctx, const struct ppc_air_said *s);

struct ppc_air {
    void *mem;                    /* the one allocation */
    uint8_t key[PPC_AIR_KEY];
    struct ppc_air_bss *bss;      /* PPC_AIR_BSS */
    struct ppc_air_sta *sta;      /* PPC_AIR_STA */
    uint16_t *bss_slot;           /* open-addressing index: 0 empty, else entry + 1 */
    uint16_t *sta_slot;
    uint32_t nbss, nsta;
    struct ppc_air_chan chans[PPC_AIR_CHANS];
    struct ppc_air_totals t;
    uint16_t label_freq, prev_freq; /* the radio's label now, and the one before it */
    uint16_t at_freq;             /* where the frame being accounted was heard */
    uint64_t label_us;            /* when the label changed */
    uint64_t last_us;             /* the last frame's time */
    struct ppc_air_fact fact[PPC_AIR_FACTS];
    uint32_t nfacts, facts_gone;  /* held; and let go for newer ones */
    uint8_t unseen;               /* frames pass unread now (HOLD, shed) */
    uint8_t visit_unseen;         /* or did since the radio last changed channel: that visit counts for nothing */
    uint8_t blind;                /* frames passed unseen (HOLD, shed): a station's first frame may not be its first */
    uint8_t full;                 /* the session keeps FULL: the copy is not minimised (rule 25) */
    uint8_t frame[PPC_AIR_FRAME_MAX + PPC_AIR_RTAP_MAX]; /* the stored copy being built */
    ppc_air_said_fn said;
    void *said_ctx;
};

/* Allocate the tables; draw nothing yet. 0, or -1 with nothing held. */
int ppc_air_init(struct ppc_air *a);
void ppc_air_free(struct ppc_air *a);
/* The session's pseudonym key (from getrandom at START). */
void ppc_air_set_key(struct ppc_air *a, const uint8_t key[PPC_AIR_KEY]);
void ppc_air_listen(struct ppc_air *a, ppc_air_said_fn fn, void *ctx);
/* The session keeps FULL (1) or HEADERS (0, the default): under HEADERS the
 * decoder minimises management bodies in the copy itself (rule 25). */
void ppc_air_set_full(struct ppc_air *a, int full);

/* Frames pass unread (HOLD, shed) from here on (1), or no longer (0). */
void ppc_air_unseen(struct ppc_air *a, int on);
/* How well an access point is heard (rule 112): beacons heard of those due
 * while the radio listened on its channel. 0 due: not known. */
uint32_t ppc_air_due(const struct ppc_air_bss *b);
/* What the access points on a channel say of its use, the median of 255;
 * -1 when none said. n: how many said. */
int ppc_air_chan_load(const struct ppc_air *a, unsigned chan, unsigned *n);
/* Two securities are of different kinds: no password, WEP, a password, or
 * enterprise. WPA2 beside WPA3 is one kind. */
int ppc_air_sec_differ(unsigned a, unsigned b);
const char *ppc_air_fact_id(unsigned kind);

/* The result of decoding one frame. */
struct ppc_air_frame {
    const uint8_t *bytes;   /* the stored copy (radiotap, then the pseudonymised frame without FCS) */
    uint32_t len;           /* its length */
    uint32_t keep_headers;  /* of it, what HEADERS keeps (ADR-016 amendment 4, rule 25) */
};

/* Decode one radiotap frame: the record, and the copy to store in a->frame.
 * Does not touch the tables (see ppc_air_account). Without a (NULL) the
 * pseudonyms use a zero key: for the decode command, the bench and the
 * tests.
 *
 * Under HEADERS (a NULL, or not set full) a management frame keeps only
 * what carries no station address (rule 25): a beacon's or probe
 * response's fixed fields and the elements on a fixed list (SSID, rates,
 * channel, security, HT/VHT/HE/EHT capabilities and operation, WPA and
 * WMM), moved together in the copy, so its len is then shorter than the
 * frame; any other management frame its fixed fields alone (reason and
 * status codes, capabilities). The record's facts are read first. */
void ppc_air_decode(struct ppc_air *a, const uint8_t *data, uint32_t cap_len, uint32_t wire_len,
                    struct ppc_record *r, struct ppc_air_frame *out);
/* Account a decoded frame in the tables; seq is the number it is stored
 * under (0: it is not stored), rel_us its time. Events go to the listener. */
void ppc_air_account(struct ppc_air *a, const struct ppc_record *r, const struct ppc_air_frame *f, uint32_t seq,
                     uint64_t rel_ns);
/* A stored copy as a HEADERS export (SAVE) writes it, in place: every
 * network name (a beacon's or probe response's SSID element) becomes the
 * session's pseudonym of that name, of the same length, letters a-z and
 * digits 2-7, so the file keeps which frames share a network but not its
 * name. A hidden (empty or zero) name stays as it is. Live views keep the
 * names (rule 26). Nothing else changes. */
void ppc_air_export(const struct ppc_air *a, uint8_t *b, uint32_t n);
/* Cut a stored copy to what HEADERS keeps of it (rule 25), in place: no data
 * body, of a management body only its fixed fields and the listed elements.
 * Its addresses stay as stored. For a reopened file nothing says the mode
 * of. Returns the length left, never more than n. */
uint32_t ppc_air_minimise(uint8_t *b, uint32_t n);
/* The pseudonym of a network name of n bytes (n <= 32) into out (n bytes). */
void ppc_air_ssid_pseudonym(const uint8_t key[PPC_AIR_KEY], const uint8_t *ssid, unsigned n, uint8_t *out);
/* Frames pass unseen from here (HOLD, shedding). */
void ppc_air_blind(struct ppc_air *a);
/* The tuner moved to freq (MHz); dwell_ms is how long it listened where it
 * was. A plan of one channel never moves: its listening time is booked a
 * second at a time, prev_freq and freq the same. */
void ppc_air_tuned(struct ppc_air *a, unsigned prev_freq, uint64_t dwell_ms, unsigned freq);
void ppc_air_totals(const struct ppc_air *a, struct ppc_air_totals *t);
/* The entry of an access point, NULL when not listed. */
const struct ppc_air_bss *ppc_air_find_bss(const struct ppc_air *a, const uint8_t bssid[6]);
/* The airtime of a frame of len bytes as the record's rate says, in us
 * (an estimate: preamble plus the bits at that rate). */
uint32_t ppc_air_airtime_us(const struct ppc_record *r, uint32_t len);

/* Words for a frame: "BEACON", "PRBREQ", "QDATA" (at most 6 letters). */
const char *ppc_air_word(const struct ppc_record *r);
/* The long name: "Probe request", "QoS data". */
const char *ppc_air_subtype_name(unsigned type, unsigned subtype);
const char *ppc_air_class_name(unsigned cls);
/* The text of a reason code ("deauthenticated: leaving"), never NULL. */
const char *ppc_air_reason_text(unsigned code);
/* An address as the rows show it: a pseudonym as "sta-xxxxxx", a group or
 * a MAC as written. */
void ppc_air_addr_text(const uint8_t m[6], char *out, size_t outlen);
/* The rate as text ("54 Mb/s", "MCS 7", "VHT 9/2"), "" when unknown. */
void ppc_air_rate_text(uint32_t a, char *out, size_t outlen);

#endif
