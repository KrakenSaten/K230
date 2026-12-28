/*
 * pocketpcap server names: the host a TLS client asks for (SNI, RFC 6066) in
 * its first message (ADR-016 amendment 16; docs/apps/packetshark/FLOW.md).
 *
 * Only where a person chose it for a capture (rule 105). Of the ClientHello
 * the lengths are read to find the way and the host name is kept, nothing
 * else: no version, cipher, extension list or fingerprint (rule 106). No
 * other byte is held while a message comes in several segments.
 *
 * The client's side is followed from its SYN, in order. Nothing is guessed:
 * a message not seen whole to its name is let go and counted (rule 110).
 *
 * A fixed table, no allocation, no clock of its own; every length is held
 * against what was captured (tests/ppc_sni_test.c, tests/ppc_fuzz.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_SNI_H
#define PPC_SNI_H

#include <stdint.h>

#define PPC_SNI_NAME 254u    /* a host name (at most 253) and its NUL */
#define PPC_SNI_CONNS 64u    /* connections that have begun and not yet said a name; a power of two */
#define PPC_SNI_BYTES 16384u /* of a client's first bytes, at most */
#define PPC_SNI_WAIT_NS 10000000000ull

struct ppc_sni_conn {
    uint32_t id;             /* the connection, 0 none */
    uint32_t next;           /* the sequence number that comes next */
    uint32_t seen;           /* bytes read so far */
    uint64_t begun_ns;
    uint8_t tls;             /* its first bytes read as a TLS handshake */
    uint8_t stage;
    uint8_t have;            /* bytes of acc */
    uint8_t rec_have;        /* bytes of the record's header */
    uint16_t rec_left;       /* bytes left of the record */
    uint16_t rec_len;
    uint32_t acc;            /* the number being read */
    uint32_t skip;           /* bytes to pass over */
    uint32_t hs_left;        /* bytes left of the message, of its extensions, of the one at hand */
    uint32_t exts_left;
    uint32_t ext_left;
    uint16_t name_len;
    uint16_t name_have;
    char name[PPC_SNI_NAME];
};

struct ppc_sni {
    struct ppc_sni_conn conn[PPC_SNI_CONNS];
    uint32_t names;          /* read */
    uint32_t missed;         /* TLS connections without one: none said, not a host name, or not seen whole */
};

/* A client's SYN: follow connection id (not 0) from sequence number next. */
void ppc_sni_begin(struct ppc_sni *t, uint32_t id, uint32_t next, uint64_t now_ns);
/* A segment of the client's on connection id: its len bytes from sequence
 * number seq, of which the first have are at p. Returns the name, lower case
 * and valid until the next call, when this segment ends it; else NULL. */
const char *ppc_sni_segment(struct ppc_sni *t, uint32_t id, uint32_t seq, uint32_t len, const uint8_t *p, uint32_t have,
                            uint64_t now_ns);
/* Frames pass unseen from now on: every one that waits is let go. */
void ppc_sni_blind(struct ppc_sni *t);
/* A host name: letters, digits, '-', '_' in labels of 1 to 63 between dots,
 * at most 253 in all, and not an IPv4 address. */
int ppc_sni_host_ok(const char *s);

#endif
