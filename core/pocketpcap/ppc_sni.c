/*
 * pocketpcap server names. See ppc_sni.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_sni.h"

#include <string.h>

#define REC_HEAD 5u
#define REC_MAX 16384u
#define HANDSHAKE 22u
#define CLIENT_HELLO 1u
#define EXT_SERVER_NAME 0u

/* What of the ClientHello comes next, each a number of so many bytes. */
enum { HELLO_TYPE = 0, HELLO_LEN, SESSION_LEN, CIPHERS_LEN, COMPRESSION_LEN, EXTENSIONS_LEN, EXT_TYPE, EXT_LEN, LIST_LEN,
       NAME_TYPE, NAME_LEN, NAME, STAGES };
static const uint8_t width[STAGES] = { 1, 3, 1, 2, 1, 2, 2, 2, 2, 1, 2, 0 };

enum { MORE = 0, FOUND, NOTHING };

_Static_assert((PPC_SNI_CONNS & (PPC_SNI_CONNS - 1u)) == 0, "a power of two");

int ppc_sni_host_ok(const char *s)
{
    unsigned label = 0;
    unsigned n = 0;
    int numeric = 1;

    for (; *s; s++, n++) {
        char c = *s;

        if (n >= PPC_SNI_NAME - 1u) {
            return 0;
        }
        if (c == '.') {
            if (label == 0) {
                return 0;
            }
            label = 0;
            continue;
        }
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') ||
            ++label > 63u) {
            return 0;
        }
        numeric &= c >= '0' && c <= '9';
    }
    return label > 0 && !numeric;
}

/* A number is whole. */
static int step(struct ppc_sni_conn *c, uint32_t v)
{
    switch (c->stage) {
    case HELLO_TYPE:
        if (v != CLIENT_HELLO) {
            return NOTHING;
        }
        c->stage = HELLO_LEN;
        return MORE;
    case HELLO_LEN:
        c->hs_left = v;
        c->skip = 2u + 32u; /* version and random */
        c->stage = SESSION_LEN;
        return MORE;
    case SESSION_LEN:
        c->skip = v;
        c->stage = CIPHERS_LEN;
        return v > 32u ? NOTHING : MORE;
    case CIPHERS_LEN:
        c->skip = v;
        c->stage = COMPRESSION_LEN;
        return MORE;
    case COMPRESSION_LEN:
        c->skip = v;
        c->stage = EXTENSIONS_LEN;
        return MORE;
    case EXTENSIONS_LEN:
        c->exts_left = v;
        c->stage = EXT_TYPE;
        return v > c->hs_left || v < 4u ? NOTHING : MORE;
    case EXT_TYPE:
        c->ext_left = v; /* its type, until its length is read */
        c->stage = EXT_LEN;
        return MORE;
    case EXT_LEN:
        if (v > c->exts_left) {
            return NOTHING;
        }
        if (c->ext_left == EXT_SERVER_NAME) {
            c->ext_left = v;
            c->stage = LIST_LEN;
            return v < 5u ? NOTHING : MORE;
        }
        c->skip = v;
        c->stage = EXT_TYPE;
        return c->exts_left - v < 4u ? NOTHING : MORE;
    case LIST_LEN:
        c->stage = NAME_TYPE;
        return v != c->ext_left - 2u ? NOTHING : MORE;
    case NAME_TYPE:
        c->stage = NAME_LEN;
        return v != 0 ? NOTHING : MORE; /* a host name is the one type there is */
    case NAME_LEN:
        c->name_len = (uint16_t)v;
        c->name_have = 0;
        c->stage = NAME;
        return v == 0 || v > c->ext_left - 5u || v >= PPC_SNI_NAME ? NOTHING : MORE;
    default:
        return NOTHING;
    }
}

/* n bytes of the handshake, from inside one record. */
static int hello(struct ppc_sni_conn *c, const uint8_t *p, uint32_t n)
{
    while (n) {
        uint32_t take = 1;

        if (c->skip) {
            take = c->skip < n ? c->skip : n;
        }
        if (c->stage > HELLO_LEN) {
            if (take > c->hs_left) {
                return NOTHING; /* it ends before that */
            }
            c->hs_left -= take;
        }
        if (c->stage > EXTENSIONS_LEN) {
            if (take > c->exts_left) {
                return NOTHING;
            }
            c->exts_left -= take;
        }
        if (c->skip) {
            c->skip -= take;
        } else if (c->stage == NAME) {
            char ch = (char)*p;

            c->name[c->name_have++] = (char)(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch);
            if (c->name_have == c->name_len) {
                c->name[c->name_have] = '\0';
                return strlen(c->name) == c->name_len && ppc_sni_host_ok(c->name) ? FOUND : NOTHING;
            }
        } else {
            c->acc = c->acc << 8 | *p;
            if (++c->have == width[c->stage]) {
                uint32_t v = c->acc;
                int rc;

                c->acc = 0;
                c->have = 0;
                rc = step(c, v);
                if (rc != MORE) {
                    return rc;
                }
            }
        }
        p += take;
        n -= take;
    }
    return MORE;
}

/* n bytes of the connection: records, and the handshake inside them. */
static int records(struct ppc_sni_conn *c, const uint8_t *p, uint32_t n)
{
    while (n) {
        uint32_t take;
        int rc;

        if (c->rec_have < REC_HEAD) {
            uint8_t b = *p++;

            n--;
            switch (c->rec_have++) {
            case 0:
                if (b != HANDSHAKE) {
                    return NOTHING;
                }
                break;
            case 1:
                if (b != 3u) {
                    return NOTHING;
                }
                c->tls = 1;
                break;
            case 3:
                c->rec_len = b;
                break;
            case 4:
                c->rec_len = (uint16_t)(c->rec_len << 8 | b);
                if (c->rec_len == 0 || c->rec_len > REC_MAX) {
                    return NOTHING;
                }
                c->rec_left = c->rec_len;
                break;
            default:
                break;
            }
            continue;
        }
        take = c->rec_left < n ? c->rec_left : n;
        rc = hello(c, p, take);
        if (rc != MORE) {
            return rc;
        }
        p += take;
        n -= take;
        c->rec_left = (uint16_t)(c->rec_left - take);
        if (c->rec_left == 0) {
            c->rec_have = 0;
        }
    }
    return MORE;
}

/* Let one go: counted when it was TLS. What was read of a name goes too. */
static void drop(struct ppc_sni *t, struct ppc_sni_conn *c)
{
    if (c->id && c->tls) {
        t->missed++;
    }
    memset(c, 0, sizeof(*c));
}

void ppc_sni_begin(struct ppc_sni *t, uint32_t id, uint32_t next, uint64_t now_ns)
{
    /* The ids are given in turn, so a place is taken from a connection that
     * began PPC_SNI_CONNS or more before this one. */
    struct ppc_sni_conn *c = &t->conn[id & (PPC_SNI_CONNS - 1u)];

    if (c->id == id && c->next == next && c->seen == 0) {
        return; /* the same SYN again */
    }
    drop(t, c);
    c->id = id;
    c->next = next;
    c->begun_ns = now_ns;
}

const char *ppc_sni_segment(struct ppc_sni *t, uint32_t id, uint32_t seq, uint32_t len, const uint8_t *p, uint32_t have,
                            uint64_t now_ns)
{
    struct ppc_sni_conn *c = &t->conn[id & (PPC_SNI_CONNS - 1u)];
    uint32_t at;
    int rc;

    if (id == 0 || c->id != id || len == 0) {
        return NULL;
    }
    if (!p) {
        have = 0;
    }
    if ((int32_t)(c->next - seq) < 0 || (now_ns > c->begun_ns && now_ns - c->begun_ns > PPC_SNI_WAIT_NS)) {
        drop(t, c); /* bytes before these were not seen, or it took too long */
        return NULL;
    }
    at = c->next - seq; /* sent before, and read then */
    if (at >= len) {
        return NULL;
    }
    if (have > len) {
        have = len;
    }
    rc = have > at ? records(c, p + at, have - at) : MORE;
    if (rc == FOUND) {
        t->names++;
        c->id = 0; /* the name stays readable until the next call */
        c->tls = 0;
        return c->name;
    }
    c->seen += len - at;
    if (rc == NOTHING || have < len || c->seen > PPC_SNI_BYTES) {
        drop(t, c);
        return NULL;
    }
    c->next = seq + len;
    return NULL;
}

void ppc_sni_blind(struct ppc_sni *t)
{
    unsigned i;

    for (i = 0; i < PPC_SNI_CONNS; i++) {
        drop(t, &t->conn[i]);
    }
}
