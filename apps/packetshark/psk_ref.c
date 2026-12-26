/*
 * PacketShark's COMPARE: its words. See psk_ref.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_ref.h"

#include "psk_xout.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define DOT " \xc2\xb7 "

int psk_ref_place_from(const char *typed, char *out, size_t n)
{
    size_t o = 0;
    size_t i;

    while (typed && *typed == ' ') {
        typed++;
    }
    for (i = 0; typed && typed[i]; i++) {
        unsigned char c = (unsigned char)typed[i];

        if (o + 3 > n) {
            return -1;
        }
        if (c == ' ') {
            if (o && out[o - 1] == '_') {
                continue;
            }
            c = '_';
        } else if (c >= 'a' && c <= 'z') {
            c = (unsigned char)(c - 32);
        } else if (c == 0xc3 && (unsigned char)typed[i + 1] >= 0xa0 && (unsigned char)typed[i + 1] <= 0xbe &&
                   (unsigned char)typed[i + 1] != 0xb7) {
            out[o++] = (char)c; /* a small letter of Latin-1: its capital */
            c = (unsigned char)((unsigned char)typed[++i] - 32);
        }
        out[o++] = (char)c;
    }
    while (o && out[o - 1] == '_') {
        o--;
    }
    if (n == 0) {
        return -1;
    }
    out[o < n ? o : n - 1] = '\0';
    return ppc_ref_place_ok(out) ? 0 : -1;
}

const char *psk_ref_place_text(const char *place, char *buf, size_t n)
{
    size_t i;

    snprintf(buf, n, "%s", place);
    for (i = 0; buf[i]; i++) {
        buf[i] = buf[i] == '_' ? ' ' : buf[i];
    }
    return buf;
}

bool psk_ref_offered(const struct psk_model *m, bool available, bool stretch)
{
    return m && available && !stretch && !m->air && !m->mirror;
}

const char *psk_ref_code_text(const char *code)
{
    static const struct {
        const char *code, *text;
    } said[] = {
        { "ok", "" },
        { "short", "Not kept. A reference needs five minutes of capture or more." },
        { "nothing", "Not kept. Neither DNS nor the network was analysed in this capture." },
        { "kind", "This capture can't be used: how it was made is not known, or it is not from an interface." },
        { "state", "This capture is not ready yet. Stop it, and wait until it has been read or saved." },
        { "nofile", "The reference is no longer there." },
        { "badfile", "This reference can't be read: it is damaged, or of another version. Delete it in CAPTURES, or keep a new one." },
        { "toolarge", "This reference can't be read: it is larger than one can be." },
        { "unsafe", "This reference was not opened: it is not a plain file only PacketShark may write." },
        { "notours", "This reference was not opened: PacketShark did not write it." },
        { "nospace", "Not kept. There is no room left on the card." },
        { "nodir", "Not kept. The captures folder can't be used." },
        { "full", "Not kept. Sixteen places have one already: delete one in CAPTURES first." },
        { "name", "A name is letters, digits, spaces, - and a full stop, 32 at most, and begins with a letter or a digit." },
        { "gone", "PacketShark's helper did not answer." },
    };
    size_t i;

    for (i = 0; code && i < sizeof(said) / sizeof(said[0]); i++) {
        if (strcmp(said[i].code, code) == 0) {
            return said[i].text;
        }
    }
    return "It could not be written or read.";
}

static const char *length_of(uint32_t s, char *buf, size_t n)
{
    if (s >= 3600u) {
        snprintf(buf, n, "%u H %u MIN", (unsigned)(s / 3600u), (unsigned)(s % 3600u / 60u));
    } else if (s >= 60u) {
        snprintf(buf, n, "%u MIN", (unsigned)(s / 60u));
    } else {
        snprintf(buf, n, "%u S", (unsigned)s);
    }
    return buf;
}

static const struct ppc_evt_ref *item_of(const struct psk_model *m, const char *place)
{
    unsigned i;

    for (i = 0; i < m->ref.nitem; i++) {
        if (strcmp(m->ref.item[i].place, place) == 0) {
            return &m->ref.item[i];
        }
    }
    return NULL;
}

unsigned psk_ref_places(const struct psk_model *m, const struct psk_file *file, int nfile, int64_t now,
                        struct psk_ref_line *out, uint8_t *order, unsigned max)
{
    unsigned n = 0;
    int pass;
    int i;

    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < nfile && n < max; i++) {
            char place[PPC_REF_PLACE];
            const struct ppc_evt_ref *r;
            struct psk_ref_line *l = &out[n];
            char when[64];
            char len[32];

            if (ppc_ref_place_of(file[i].name, place, sizeof(place)) != 0) {
                continue;
            }
            r = item_of(m, place);
            if ((r && r->same) != (pass == 0)) {
                continue;
            }
            memset(l, 0, sizeof(*l));
            psk_ref_place_text(place, l->text, sizeof(l->text));
            if (!r) {
                snprintf(l->why, sizeof(l->why), "READING\xe2\x80\xa6");
            } else if (strcmp(r->code, "ok") != 0) {
                snprintf(l->why, sizeof(l->why), "%s", psk_ref_code_text(r->code));
            } else {
                l->go = true;
                l->differs = r->same;
                snprintf(l->tag, sizeof(l->tag), "%s", r->same ? "SAME GATEWAY" : "");
                snprintf(l->why, sizeof(l->why), "%s" DOT "%s OF CAPTURE", psk_xo_file_when((int64_t)r->at_s, now, when, sizeof(when)),
                         length_of(r->dur_s, len, sizeof(len)));
            }
            order[n++] = (uint8_t)i;
        }
    }
    return n;
}

const char *psk_ref_places_note(int nfile)
{
    return nfile > 0 ? "Hold this capture against one kept from the same place. What differs is shown, not why."
                     : "No place has a reference yet. Keep a capture of five minutes or more as one, taken while the "
                       "network works as you want it to. Later captures there can be held against it.";
}

const char *psk_ref_keeps(void)
{
    return "KEPT IN CAPTURES ON THIS DEVICE: DNS ANSWER TIMES AND COUNTS, DHCP SERVERS, THE GATEWAY, AND UP TO 128 DEVICES "
           "BY MAC AND IP ADDRESS" DOT "NO PACKETS, NO NAMES";
}

/* ---- the comparison --------------------------------------------------------------------------- */

static size_t add(char *buf, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static size_t add(char *buf, size_t n, const char *fmt, ...)
{
    size_t at = strlen(buf);
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(buf + at, n - at, fmt, ap);
    va_end(ap);
    return strlen(buf);
}

static const char *ms(uint32_t us, char *buf, size_t n)
{
    if (us < 10000u) {
        snprintf(buf, n, "%u.%u ms", (unsigned)(us / 1000u), (unsigned)(us % 1000u / 100u));
    } else {
        snprintf(buf, n, "%u ms", (unsigned)((us + 500u) / 1000u));
    }
    return buf;
}

static const char *share(uint32_t k, uint32_t n, char *buf, size_t len)
{
    uint64_t t = n ? ((uint64_t)k * 1000u + n / 2u) / n : 0;

    /* never rounded to all or none when it is not */
    t = n && t == 1000u && k < n ? 999u : n && t == 0 && k ? 1u : t;
    snprintf(buf, len, "%u.%u %%", (unsigned)(t / 10u), (unsigned)(t % 10u));
    return buf;
}

static const char *why_not(unsigned reason)
{
    static const char *const text[PPC_RFW_COUNT] = {
        [PPC_RFW_NONE] = "",
        [PPC_RFW_FEW] = " Too few in one of the captures to tell.",
        [PPC_RFW_LINK] = " One capture was wired and the other Wi-Fi.",
        [PPC_RFW_FILTER] = " The captures were made with different filters.",
        [PPC_RFW_NOT_ANALYSED] = " It was not analysed, or its packets were filtered out, in one of the captures.",
        [PPC_RFW_LOSS] = " Frames were lost, or losses are not known: that could be the difference.",
        [PPC_RFW_UNSEEN] = " Questions without an answer could hide a difference.",
        [PPC_RFW_SMALL] = " There is a difference, too small to matter.",
        [PPC_RFW_NOT_SEEN] = " One of the captures did not see any.",
        [PPC_RFW_NOT_ASKED] = " No device asked for all DHCP servers this time, so one that is not seen may still be there.",
        [PPC_RFW_NO_MAC] = " Its MAC address was not seen in both.",
        [PPC_RFW_SHORT] = " This capture is less than half as long: a device that is not seen may only have been silent.",
    };

    return reason < PPC_RFW_COUNT && text[reason] ? text[reason] : "";
}

static const struct ppc_ref_named *named(const struct psk_model *m, unsigned row, unsigned now)
{
    unsigned i;

    for (i = 0; i < m->ref.nnamed; i++) {
        if (m->ref.name[i].row == row && m->ref.name[i].now == now) {
            return &m->ref.name[i];
        }
    }
    return NULL;
}

static void row_text(const struct psk_model *m, const struct ppc_ref_cmp *c, struct psk_ref_line *l)
{
    static const char *const head[PPC_RFR_COUNT] = { "DNS ANSWER TIME", "DNS ANSWERED", "DNS FAILURES",
                                                     "DHCP SERVERS",    "GATEWAY",      "DEVICES" };
    static const char *const word[PPC_RFV_COUNT] = { "SAME", "DIFFERS", "CAN'T TELL" };
    char a[32];
    char b[32];
    size_t n = sizeof(l->why);

    memset(l, 0, sizeof(*l));
    l->differs = c->verdict == PPC_RFV_DIFFERS;
    snprintf(l->tag, sizeof(l->tag), "%s", word[c->verdict]);
    snprintf(l->text, sizeof(l->text), "%s", head[c->row]);
    switch (c->row) {
    case PPC_RFR_DNS_TIME:
        if (c->v[0] && c->v[1]) {
            add(l->why, n, "Median %s then, %s now. ", ms(c->v[0], a, sizeof(a)), ms(c->v[1], b, sizeof(b)));
        }
        add(l->why, n, "%u answers then, %u now.", (unsigned)c->n[0], (unsigned)c->n[1]);
        break;
    case PPC_RFR_DNS_ANSWERED:
    case PPC_RFR_DNS_FAILED: {
        const char *of = c->row == PPC_RFR_DNS_ANSWERED ? "questions" : "answers";

        add(l->why, n, "%s of %u %s then, ", c->n[0] ? share(c->v[0], c->n[0], a, sizeof(a)) : "None", (unsigned)c->n[0], of);
        add(l->why, n, "%s of %u now.", c->n[1] ? share(c->v[1], c->n[1], b, sizeof(b)) : "none", (unsigned)c->n[1]);
        break;
    }
    case PPC_RFR_DHCP:
        add(l->why, n, "%u seen then, %u now.", (unsigned)c->n[0], (unsigned)c->n[1]);
        if (l->differs) {
            add(l->why, n, " %u new, %u not seen now.", (unsigned)c->v[0], (unsigned)c->v[1]);
        }
        break;
    case PPC_RFR_GATEWAY: {
        const struct ppc_ref_named *t = named(m, PPC_RFR_GATEWAY, 0);
        const struct ppc_ref_named *w = named(m, PPC_RFR_GATEWAY, 1);

        if (t && w && l->differs) {
            add(l->why, n, "%s" DOT "%s then, %s" DOT "%s now.", t->ip, t->mac[0] ? t->mac : "MAC not seen", w->ip,
                w->mac[0] ? w->mac : "MAC not seen");
            if (strcmp(t->ip, w->ip) == 0) {
                add(l->why, n, " Another device answers for the same address: a replaced router does that, and so does anything else that claims it.");
            }
        } else if (w) {
            add(l->why, n, "%s" DOT "%s, then and now.", w->ip, w->mac);
        }
        break;
    }
    default:
        add(l->why, n, "%u then, %u now.", (unsigned)c->n[0], (unsigned)c->n[1]);
        if (c->v[0] || c->v[1]) {
            add(l->why, n, " %u new, %u not seen now.", (unsigned)c->v[0], (unsigned)c->v[1]);
        }
        if (c->random[0] || c->random[1]) {
            add(l->why, n, " %u and %u of them use an address that may change by itself, and are only counted.", (unsigned)c->random[0],
                (unsigned)c->random[1]);
        }
        if (c->partly) {
            add(l->why, n, " The reference keeps 128 devices and there were more: a new one may have been there.");
        }
        break;
    }
    if (c->row == PPC_RFR_GATEWAY && c->reason == PPC_RFW_NOT_SEEN) {
        add(l->why, n, "It is not known in one of the captures."); /* one saved by an older version, or without a route */
        return;
    }
    add(l->why, n, "%s", l->why[0] ? why_not(c->reason) : why_not(c->reason) + (c->reason ? 1 : 0));
}

unsigned psk_ref_rows(const struct psk_model *m, struct psk_ref_line *out, unsigned max)
{
    unsigned n = 0;
    unsigned pass;
    unsigned i;

    if (m->ref.state != PSK_REF_DONE) {
        return 0;
    }
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < PPC_RFR_COUNT && n < max; i++) {
            if ((m->ref.row[i].verdict == PPC_RFV_DIFFERS) == (pass == 0)) {
                row_text(m, &m->ref.row[i], &out[n++]);
            }
        }
    }
    for (i = 0; i < m->ref.nnamed && n < max; i++) {
        const struct ppc_ref_named *k = &m->ref.name[i];
        struct psk_ref_line *l = &out[n];

        if (k->row == PPC_RFR_GATEWAY) {
            continue;
        }
        memset(l, 0, sizeof(*l));
        snprintf(l->tag, sizeof(l->tag), "%s%s", k->now ? "NEW " : "NOT SEEN NOW" DOT,
                 k->row == PPC_RFR_DHCP ? "DHCP SERVER" : "DEVICE");
        snprintf(l->text, sizeof(l->text), "%s%s%s", k->ip, k->ip[0] && k->mac[0] ? DOT : "", k->mac);
        n++;
    }
    return n;
}

const char *psk_ref_rows_note(const struct psk_model *m, int64_t now, char *buf, size_t n)
{
    char when[64];
    char a[32];
    char b[32];

    if (m->ref.state == PSK_REF_REFUSED) {
        snprintf(buf, n, "%s", psk_ref_code_text(m->ref.at.code));
    } else if (m->ref.state != PSK_REF_DONE) {
        snprintf(buf, n, "Comparing\xe2\x80\xa6");
    } else {
        snprintf(buf, n, "REFERENCE: %s" DOT "%s\nTHIS CAPTURE: %s\nOne capture then, one now. Traffic differs from hour to hour; a difference is not a fault.",
                 psk_xo_file_when((int64_t)m->ref.at.at_s, now, when, sizeof(when)), length_of(m->ref.at.dur_s, a, sizeof(a)),
                 length_of(m->ref.at.now_s, b, sizeof(b)));
    }
    return buf;
}
