/*
 * PacketShark EVIDENCE OUT in words. See psk_xout.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_xout.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define DOT " \xc2\xb7 "
#define ELLIPSIS "\xe2\x80\xa6"
#define ARROWS "\xe2\x87\x84" /* ⇄ */
#define CLOCK_SET_FROM 1735689600 /* 2025-01-01, as psk_saves.c */

/* snprintf at an offset, never past the end, and the new offset. */
static size_t put(char *buf, size_t n, size_t o, const char *fmt, ...) __attribute__((format(printf, 4, 5)));

static size_t put(char *buf, size_t n, size_t o, const char *fmt, ...)
{
    va_list ap;
    int k;

    if (!buf || n == 0 || o >= n) {
        return o;
    }
    va_start(ap, fmt);
    k = vsnprintf(buf + o, n - o, fmt, ap);
    va_end(ap);
    if (k < 0) {
        return o;
    }
    return o + (size_t)k < n ? o + (size_t)k : n - 1;
}

/* "1 PACKET", "312 PACKETS". */
static const char *count_of(uint64_t v, const char *one, const char *many, char *buf, size_t n)
{
    char c[32];

    snprintf(buf, n, "%s %s", psk_fmt_count(v, c, sizeof(c)), v == 1 ? one : many);
    return buf;
}

/* ---- where an export is asked from ----------------------------------------------------------- */

const char *psk_xo_entry_title(void)
{
    return "EXPORT" ELLIPSIS;
}

const char *psk_xo_entry_sub(unsigned from)
{
    switch (from) {
    case PSK_XO_SUMMARY:
        return "THE WHOLE CAPTURE OR A PART" DOT "PCAPNG, PCAP, CSV OR A REPORT";
    case PSK_XO_PACKETS:
        return "THE PACKETS SHOWN, AS A FILE";
    case PSK_XO_FLOW:
        return "THIS FLOW'S PACKETS, BOTH WAYS, AS A FILE";
    case PSK_XO_DEVICE:
        return "THIS DEVICE'S PACKETS, AS A FILE";
    case PSK_XO_FINDING:
        return "THE PACKETS THIS FINDING RESTS ON, AS A FILE";
    case PSK_XO_PORT:
        return "PORT AS A REPORT OR A TABLE";
    case PSK_XO_MARK:
        return "THE TWO MINUTES AROUND THIS MARK, AS A FILE";
    case PSK_XO_CAPTURES:
        return "OPENS IT, THEN ASKS WHAT TO WRITE";
    default:
        return "";
    }
}

bool psk_xo_available(const struct psk_model *m, bool present, bool reopened)
{
    /* ADR-016 amendment 9, rule 53: a stopped or reopened capture, never
     * while capturing; not while SAVE writes, nor a file still being read. */
    return present && m->state == PPC_STATE_STOPPED && (!reopened || m->reopened);
}

/* ---- scopes ---------------------------------------------------------------------------------- */

static void scope_init(struct psk_xo_scope *s, unsigned scope)
{
    memset(s, 0, sizeof(*s));
    s->spec.scope = (uint8_t)scope;
    s->spec.format = PPC_XF_PCAPNG;
    s->ok = true;
}

void psk_xo_scope_all(struct psk_xo_scope *s, const char *file)
{
    scope_init(s, PPC_XS_ALL);
    snprintf(s->chip, sizeof(s->chip), "WHOLE CAPTURE");
    snprintf(s->head, sizeof(s->head), "THE WHOLE CAPTURE");
    if (file && ppc_rec_name_ok(file)) {
        /* RECORDER: a stretch of a recording, opened as a capture */
        snprintf(s->detail, sizeof(s->detail), "EVERY PACKET OF THE STRETCH OPENED" DOT "%s", file);
    } else if (file && file[0]) {
        snprintf(s->detail, sizeof(s->detail), "EVERY PACKET OF %s", file);
    } else {
        snprintf(s->detail, sizeof(s->detail), "EVERY PACKET THE BUFFER HOLDS");
    }
}

/* A MAC as the filter writes one: six pairs of hex digits. */
static bool is_mac(const char *s)
{
    unsigned colons = 0;
    size_t i;

    for (i = 0; s[i]; i++) {
        colons += s[i] == ':';
    }
    return i == 17 && colons == 5;
}

void psk_xo_scope_shown(struct psk_xo_scope *s, const struct psk_xo_view *v)
{
    char w[PSK_XO_TEXT];

    if (!v || !v->filtered) {
        /* What is shown is every packet held. */
        psk_xo_scope_all(s, NULL);
        snprintf(s->chip, sizeof(s->chip), "SHOWN");
        snprintf(s->head, sizeof(s->head), "PACKETS SHOWN");
        snprintf(s->detail, sizeof(s->detail), "NOTHING IS FILTERED" DOT "EVERY PACKET HELD");
        return;
    }
    scope_init(s, PPC_XS_SHOWN);
    snprintf(s->chip, sizeof(s->chip), "SHOWN");
    snprintf(s->head, sizeof(s->head), "PACKETS SHOWN");
    /* The list itself is named, not its filter retold: the helper exports
     * by the filter the list is made with, or refuses when the list is
     * another by then ("view"). */
    s->spec.id = v->id;
    snprintf(s->detail, sizeof(s->detail), "%s", psk_xo_list_words(v->words, v->expr, w, sizeof(w)));
    if (v->id == 0) {
        s->ok = false;
        snprintf(s->warn, sizeof(s->warn), "THE PACKET LIST IS NOT SHOWN YET");
    }
}

void psk_xo_scope_pinned(struct psk_xo_scope *s, uint32_t pins)
{
    char n[48];

    scope_init(s, PPC_XS_PINNED);
    snprintf(s->chip, sizeof(s->chip), "PINNED");
    snprintf(s->head, sizeof(s->head), "PINNED PACKETS");
    snprintf(s->detail, sizeof(s->detail), "%s PINNED IN THIS CAPTURE", count_of(pins, "PACKET", "PACKETS", n, sizeof(n)));
}

/* An address with its port, as a technician writes it: "192.0.2.7:443",
 * "[2001:db8::1]:443"; the address alone without one. */
static const char *end_text(const char *addr, uint16_t port, bool ports, char *buf, size_t n)
{
    if (!ports || port == 0) {
        snprintf(buf, n, "%s", addr);
    } else if (strchr(addr, ':')) {
        snprintf(buf, n, "[%s]:%u", addr, (unsigned)port);
    } else {
        snprintf(buf, n, "%s:%u", addr, (unsigned)port);
    }
    return buf;
}

static const char *l4_word(uint8_t l4, char *buf, size_t n)
{
    switch (l4) {
    case 6:
        return "TCP";
    case 17:
        return "UDP";
    case 1:
        return "ICMP";
    case 58:
        return "ICMPV6";
    default:
        snprintf(buf, n, "IP %u", (unsigned)l4);
        return buf;
    }
}

void psk_xo_scope_flow(struct psk_xo_scope *s, const struct ppc_evt_flow_row *r)
{
    char a[PPC_ADDR_TEXT + 12];
    char b[PPC_ADDR_TEXT + 12];
    char p[16];
    bool ports;

    scope_init(s, PPC_XS_FLOW);
    if (!r || r->id == 0) {
        s->ok = false;
        snprintf(s->chip, sizeof(s->chip), "FLOW");
        snprintf(s->head, sizeof(s->head), "A FLOW");
        snprintf(s->warn, sizeof(s->warn), "THE FLOW IS NOT KNOWN YET");
        return;
    }
    ports = r->l4 == 6 || r->l4 == 17;
    s->spec.id = r->id;
    snprintf(s->chip, sizeof(s->chip), "FLOW %u", (unsigned)r->id);
    snprintf(s->head, sizeof(s->head), "FLOW %u", (unsigned)r->id);
    snprintf(s->detail, sizeof(s->detail), "%s " ARROWS " %s" DOT "%s", end_text(r->a, r->a_port, ports, a, sizeof(a)),
             end_text(r->b, r->b_port, ports, b, sizeof(b)), l4_word(r->l4, p, sizeof(p)));
}

void psk_xo_scope_device(struct psk_xo_scope *s, const char *ip, const char *mac)
{
    bool by_ip = ip && ip[0];
    const char *key = by_ip ? ip : mac && mac[0] ? mac : "";

    scope_init(s, PPC_XS_DEVICE);
    snprintf(s->chip, sizeof(s->chip), "DEVICE");
    snprintf(s->head, sizeof(s->head), "DEVICE %s", key);
    snprintf(s->spec.arg, sizeof(s->spec.arg), "%s", key);
    if (!key[0]) {
        s->ok = false;
        snprintf(s->head, sizeof(s->head), "A DEVICE");
        snprintf(s->warn, sizeof(s->warn), "THE DEVICE HAS NO ADDRESS OR MAC TO EXPORT BY");
    } else if (by_ip && mac && mac[0]) {
        /* MAC and its address held together by a no-break space */
        snprintf(s->detail, sizeof(s->detail), "ITS PACKETS, BOTH WAYS, ARP INCLUDED" DOT "MAC\xc2\xa0%s", mac);
    } else if (by_ip) {
        snprintf(s->detail, sizeof(s->detail), "ITS PACKETS, BOTH WAYS, ARP INCLUDED");
    } else {
        snprintf(s->detail, sizeof(s->detail), "ITS FRAMES, BOTH WAYS, BY ITS MAC");
    }
}

void psk_xo_scope_finding(struct psk_xo_scope *s, const char *arg, const char *title, const char *sub)
{
    scope_init(s, PPC_XS_FINDING);
    snprintf(s->chip, sizeof(s->chip), "FINDING");
    snprintf(s->head, sizeof(s->head), "FINDING");
    snprintf(s->spec.arg, sizeof(s->spec.arg), "%s", arg ? arg : "");
    snprintf(s->detail, sizeof(s->detail), "%s%s%s", title ? title : "", sub && sub[0] ? DOT : "", sub ? sub : "");
    if (!arg || !arg[0]) {
        s->ok = false;
        snprintf(s->warn, sizeof(s->warn), "THIS FINDING NAMES NO PACKET TO EXPORT");
    }
}

const char *psk_xo_finding_net(const struct ppc_evt_net_event *e, char *buf, size_t buflen)
{
    snprintf(buf, buflen, "net:%u:%u", e ? (unsigned)e->kind : 0u, e ? (unsigned)e->seq : 0u);
    return buf;
}

const char *psk_xo_finding_port(const struct ppc_evt_port_event *e, char *buf, size_t buflen)
{
    snprintf(buf, buflen, "port:%u:%u", e ? (unsigned)e->kind : 0u, e ? (unsigned)e->seq : 0u);
    return buf;
}

const char *psk_xo_finding_sig(unsigned index, char *buf, size_t buflen)
{
    snprintf(buf, buflen, "sig:%u", index);
    return buf;
}

void psk_xo_scope_mark(struct psk_xo_scope *s, uint32_t id, uint64_t at_ms)
{
    char f[24];
    char t[24];

    scope_init(s, PPC_XS_TIME);
    s->spec.from_ms = at_ms >= 60000u ? at_ms - 60000u : 0;
    s->spec.to_ms = at_ms + 60000u;
    snprintf(s->chip, sizeof(s->chip), "MARK %u", (unsigned)id);
    snprintf(s->head, sizeof(s->head), "2 MINUTES AROUND MARK %u", (unsigned)id);
    snprintf(s->detail, sizeof(s->detail), "%s TO %s INTO THE CAPTURE", psk_fmt_elapsed(s->spec.from_ms, f, sizeof(f)),
             psk_fmt_elapsed(s->spec.to_ms, t, sizeof(t)));
}

/* ---- the sheet ------------------------------------------------------------------------------- */

#define TABLES_ALL ((1u << PPC_XT_FLOWS) | (1u << PPC_XT_TALKERS) | (1u << PPC_XT_DEVICES) | (1u << PPC_XT_FINDINGS) | \
                    (1u << PPC_XT_PORT))

/* RECORDER: a recording's own, from its journal and not from memory. */
#define TABLES_REC ((1u << PPC_XT_HISTORY) | (1u << PPC_XT_EVENTS))

bool psk_xo_summary_format(unsigned format)
{
    return format == PPC_XF_CSV || format == PPC_XF_REPORT;
}

const struct psk_xo_scope *psk_xo_scope_now(const struct psk_xo_sheet *x)
{
    return &x->scopes[x->pick < x->nscopes ? x->pick : 0];
}

static bool rec_table(const struct psk_xo_sheet *x)
{
    return x->format == PPC_XF_CSV && (TABLES_REC & (1u << x->table)) != 0;
}

void psk_xo_recording(struct psk_xo_sheet *x, bool open)
{
    x->rec = open && !x->air; /* AIR is not recorded */
}

static unsigned capture_tables(const struct psk_xo_sheet *x)
{
    const struct psk_xo_scope *s = psk_xo_scope_now(x);

    if (x->air) {
        return 1u << PPC_XT_DEVICES; /* AIR: access points and stations, by pseudonym */
    }
    if (s->spec.scope == PPC_XS_ALL) {
        return TABLES_ALL;
    }
    switch (x->from) {
    case PSK_XO_PACKETS:
        return (1u << PPC_XT_FLOWS) | (1u << PPC_XT_TALKERS) | (1u << PPC_XT_DEVICES) | (1u << PPC_XT_FINDINGS);
    case PSK_XO_FLOW:
        return (1u << PPC_XT_FLOWS) | (1u << PPC_XT_TALKERS);
    case PSK_XO_DEVICE:
        return (1u << PPC_XT_DEVICES) | (1u << PPC_XT_FLOWS) | (1u << PPC_XT_TALKERS);
    case PSK_XO_FINDING:
        return (1u << PPC_XT_FINDINGS) | (strncmp(s->spec.arg, "port:", 5) == 0 ? 1u << PPC_XT_PORT : 0u);
    case PSK_XO_MARK:
        return (1u << PPC_XT_FINDINGS) | (1u << PPC_XT_FLOWS);
    default:
        return TABLES_ALL;
    }
}

unsigned psk_xo_tables(const struct psk_xo_sheet *x)
{
    return capture_tables(x) | (x->rec ? TABLES_REC : 0u);
}

unsigned psk_xo_formats(const struct psk_xo_sheet *x)
{
    unsigned f = (1u << PPC_XF_PCAPNG) | (1u << PPC_XF_PCAP) | (1u << PPC_XF_REPORT);

    return psk_xo_tables(x) ? f | (1u << PPC_XF_CSV) : f;
}

/* The table the entry names first, else the first one offered. */
static void table_fit(struct psk_xo_sheet *x, int want)
{
    unsigned mask = psk_xo_tables(x);
    unsigned t;

    if (want >= 0 && (mask & (1u << want))) {
        x->table = (uint8_t)want;
        return;
    }
    if (mask & (1u << x->table)) {
        return;
    }
    for (t = 0; t < PPC_XT_COUNT; t++) {
        if (mask & (1u << t)) {
            x->table = (uint8_t)t;
            return;
        }
    }
    x->table = PPC_XT_FLOWS;
}

static int entry_table(unsigned from)
{
    switch (from) {
    case PSK_XO_FLOW:
        return PPC_XT_FLOWS;
    case PSK_XO_DEVICE:
        return PPC_XT_DEVICES;
    case PSK_XO_FINDING:
    case PSK_XO_MARK:
        return PPC_XT_FINDINGS;
    case PSK_XO_PORT:
        return PPC_XT_PORT;
    default:
        return PPC_XT_FLOWS;
    }
}

void psk_xo_open(struct psk_xo_sheet *x, unsigned from, const struct psk_xo_scope *entry, uint32_t pins, bool air,
                 unsigned keep, const char *file)
{
    memset(x, 0, sizeof(*x));
    x->from = (uint8_t)(from < PSK_XO_FROMS ? from : PSK_XO_SUMMARY);
    x->air = air;
    x->keep = (uint8_t)keep;
    if (entry) {
        x->scopes[x->nscopes++] = *entry;
    } else {
        psk_xo_scope_all(&x->scopes[x->nscopes++], file);
    }
    if (x->from == PSK_XO_PACKETS && pins > 0 && x->scopes[0].spec.scope != PPC_XS_PINNED) {
        psk_xo_scope_pinned(&x->scopes[x->nscopes++], pins);
    }
    if (x->scopes[0].spec.scope != PPC_XS_ALL) {
        psk_xo_scope_all(&x->scopes[x->nscopes++], file);
    }
    x->format = x->from == PSK_XO_PORT ? PPC_XF_REPORT : PPC_XF_PCAPNG;
    table_fit(x, entry_table(x->from));
}

void psk_xo_pick(struct psk_xo_sheet *x, unsigned pick)
{
    if (pick < x->nscopes) {
        x->pick = (uint8_t)pick;
        table_fit(x, -1);
        if (!(psk_xo_formats(x) & (1u << x->format))) {
            x->format = PPC_XF_PCAPNG;
        }
    }
}

void psk_xo_format(struct psk_xo_sheet *x, unsigned format)
{
    if (format < PPC_XF_COUNT && (psk_xo_formats(x) & (1u << format))) {
        x->format = (uint8_t)format;
    }
}

void psk_xo_table(struct psk_xo_sheet *x, unsigned table)
{
    if (table < PPC_XT_COUNT && (psk_xo_tables(x) & (1u << table))) {
        x->table = (uint8_t)table;
    }
}

bool psk_xo_spec(const struct psk_xo_sheet *x, struct ppc_export_spec *out)
{
    const struct psk_xo_scope *s = psk_xo_scope_now(x);

    memset(out, 0, sizeof(*out));
    if (psk_xo_summary_format(x->format)) {
        /* CSV and REPORT are session summaries: the whole capture's */
        out->scope = PPC_XS_ALL;
        out->format = x->format;
        out->table = x->format == PPC_XF_CSV ? x->table : 0;
        return true;
    }
    if (!s->ok) {
        return false;
    }
    *out = s->spec;
    out->format = x->format;
    out->table = 0;
    return true;
}

void psk_xo_what(const struct psk_xo_sheet *x, char *head, size_t hn, char *detail, size_t dn, char *note, size_t nn)
{
    const struct psk_xo_scope *s = psk_xo_scope_now(x);

    note[0] = '\0';
    if (rec_table(x)) {
        snprintf(head, hn, "THE WHOLE RECORDING");
        snprintf(detail, dn, "A SUMMARY OF ITS LENGTH" DOT "ONE TABLE OF ITS %s", psk_xo_table_word(x->table));
        snprintf(note, nn, "OF THE WHOLE RECORDING, NOT ONLY OF WHAT IS IN MEMORY");
        return;
    }
    if (psk_xo_summary_format(x->format)) {
        snprintf(head, hn, "THE WHOLE CAPTURE");
        if (x->format == PPC_XF_CSV) {
            snprintf(detail, dn, "A SESSION SUMMARY" DOT "ONE TABLE OF ITS %s", psk_xo_table_word(x->table));
        } else {
            snprintf(detail, dn, "A SESSION SUMMARY" DOT "ONE READABLE PAGE");
        }
        if (s->spec.scope != PPC_XS_ALL) {
            snprintf(note, nn, "%s DESCRIBES THE WHOLE CAPTURE, NOT ONLY %s",
                     x->format == PPC_XF_CSV ? "A CSV TABLE" : "A REPORT", s->head);
        }
        return;
    }
    snprintf(head, hn, "%s", s->head);
    snprintf(detail, dn, "%s", s->detail);
}

const char *psk_xo_warn(const struct psk_xo_sheet *x)
{
    return psk_xo_summary_format(x->format) ? "" : psk_xo_scope_now(x)->warn;
}

const char *psk_xo_format_word(unsigned format)
{
    return ppc_export_format_word(format);
}

const char *psk_xo_format_sub(unsigned format)
{
    switch (format) {
    case PPC_XF_PCAPNG:
        return "FOR WIRESHARK OR TCPDUMP" DOT "PACKETSHARK'S FINDINGS AND MARKS AS PACKET COMMENTS";
    case PPC_XF_PCAP:
        return "CLASSIC, FOR OLDER TOOLS" DOT "NO COMMENTS, NO STATISTICS";
    case PPC_XF_CSV:
        return "ONE TABLE FOR A SPREADSHEET" DOT "ADVERTISED, SEEN OR INFERRED IN A COLUMN OF ITS OWN";
    case PPC_XF_REPORT:
        return "ONE PAGE FOR A WEB BROWSER" DOT "THE CAPTURE, ITS LIMITS, ITS FINDINGS AND THEIR PACKETS";
    default:
        return "";
    }
}

const char *psk_xo_table_word(unsigned table)
{
    return ppc_export_table_word(table);
}

const char *psk_xo_table_sub(unsigned table)
{
    switch (table) {
    case PPC_XT_FLOWS:
        return "ONE ROW PER CONVERSATION, BOTH WAYS";
    case PPC_XT_TALKERS:
        return "ONE ROW PER ADDRESS, ITS BYTES OUT AND IN";
    case PPC_XT_DEVICES:
        return "ONE ROW PER DEVICE SEEN";
    case PPC_XT_FINDINGS:
        return "ONE ROW PER FINDING, WITH THE PACKETS IT RESTS ON";
    case PPC_XT_PORT:
        return "THE SWITCH, ITS PORT, VLANS, ROUTERS AND EVENTS";
    case PPC_XT_HISTORY:
        return "ONE ROW PER TEN SECONDS OF THE RECORDING, AND WHAT IS KEPT OF THEM";
    case PPC_XT_EVENTS:
        return "ONE ROW PER EVENT, MARK AND NOTE OF THE RECORDING";
    default:
        return "";
    }
}

/* ---- what it holds --------------------------------------------------------------------------- */

unsigned psk_xo_holds(const struct psk_xo_sheet *x, const struct psk_model *m, char lines[][PSK_XO_LINE], bool *warn,
                      unsigned max)
{
    const struct ppc_evt_xcount *c = &m->xc;
    bool summary = psk_xo_summary_format(x->format);
    char n1[48];
    char n2[48];
    char n3[48];
    char b[32];
    unsigned n = 0;

    if (max < 5) {
        return 0;
    }
    memset(warn, 0, sizeof(bool) * max);
    if (!m->want_xcount || !m->have_xcount) {
        snprintf(lines[n++], PSK_XO_LINE, "COUNTING WHAT IT WOULD HOLD" ELLIPSIS);
        return n;
    }
    if (m->xc_fail[0]) {
        warn[n] = true;
        snprintf(lines[n++], PSK_XO_LINE, "! NOT COUNTED" DOT "%s", psk_xo_fail_text(m->xc_fail));
        return n;
    }
    if (rec_table(x)) {
        snprintf(lines[n++], PSK_XO_LINE, "%s", x->table == PPC_XT_HISTORY ? "WHAT WAS COUNTED, NOT THE PACKETS"
                                                                           : "WHAT HAPPENED, NOT THE PACKETS");
        snprintf(lines[n++], PSK_XO_LINE, "KEPT, PARTLY, SUMMARY ONLY AND NOT RECORDED ARE SAID ON EACH ROW");
        snprintf(lines[n++], PSK_XO_LINE, "ABOUT %s", psk_fmt_bytes(c->bytes, b, sizeof(b)));
        return n;
    }
    if (summary) {
        bool w = c->summary_only || c->expired;

        snprintf(lines[n++], PSK_XO_LINE, "A SESSION SUMMARY OF THE WHOLE CAPTURE");
        snprintf(lines[n++], PSK_XO_LINE, "%s" DOT "%s KEEP THEIR BYTES",
                 count_of(c->packets, "PACKET", "PACKETS", n1, sizeof(n1)), psk_fmt_count(c->whole, b, sizeof(b)));
        warn[n] = w;
        snprintf(lines[n], PSK_XO_LINE, "%s%s SUMMARY ONLY AND %s EXPIRED" DOT "COUNTED IN IT, NOT RECONSTRUCTED",
                 w ? "! " : "", psk_fmt_count(c->summary_only, n2, sizeof(n2)), psk_fmt_count(c->expired, n3, sizeof(n3)));
        n++;
        snprintf(lines[n++], PSK_XO_LINE, "ABOUT %s", psk_fmt_bytes(c->bytes, b, sizeof(b)));
        return n;
    }
    if (c->packets == 0) {
        warn[n] = true;
        snprintf(lines[n++], PSK_XO_LINE, "! NO PACKET OF THIS SCOPE IS HELD" DOT "NOTHING TO WRITE");
        if (c->expired) {
            snprintf(lines[n++], PSK_XO_LINE, "%s EXPIRED" DOT "GONE FROM THE BUFFER", psk_fmt_count(c->expired, b, sizeof(b)));
        }
        return n;
    }
    snprintf(lines[n++], PSK_XO_LINE, "%s IN SCOPE", count_of(c->packets, "PACKET", "PACKETS", n1, sizeof(n1)));
    snprintf(lines[n++], PSK_XO_LINE, "%s KEEP THEIR BYTES AND GO IN THE FILE", psk_fmt_count(c->whole, b, sizeof(b)));
    warn[n] = c->summary_only > 0;
    snprintf(lines[n], PSK_XO_LINE, "%s%s SUMMARY ONLY" DOT "THEIR BYTES LEFT THE BUFFER" DOT "NOT IN THE FILE",
             warn[n] ? "! " : "", psk_fmt_count(c->summary_only, b, sizeof(b)));
    n++;
    warn[n] = c->expired > 0;
    snprintf(lines[n], PSK_XO_LINE, "%s%s EXPIRED" DOT "GONE FROM THE BUFFER", warn[n] ? "! " : "",
             psk_fmt_count(c->expired, b, sizeof(b)));
    n++;
    snprintf(lines[n++], PSK_XO_LINE, "ABOUT %s", psk_fmt_bytes(c->bytes, b, sizeof(b)));
    return n;
}

bool psk_xo_can_export(const struct psk_xo_sheet *x, const struct psk_model *m)
{
    struct ppc_export_spec s;

    if (!psk_xo_spec(x, &s) || m->xp_phase == PSK_XP_ASKED || m->xp_phase == PSK_XP_RUN) {
        return false;
    }
    /* a count that found nothing of a packet scope: nothing to write */
    if (m->want_xcount && m->have_xcount && m->xc_fail[0] && strcmp(m->xc_fail, "state") != 0) {
        return false; /* refused for what it asks, not for the moment: the export would be too */
    }
    return !(m->want_xcount && m->have_xcount && !m->xc_fail[0] && m->xc.packets == 0 &&
             !psk_xo_summary_format(x->format));
}

unsigned psk_xo_privacy(const struct psk_xo_sheet *x, char lines[][PSK_XO_LINE], bool *warn, unsigned max)
{
    unsigned n = 0;

    if (max < 3) {
        return 0;
    }
    memset(warn, 0, sizeof(bool) * max);
    if (!psk_xo_summary_format(x->format)) {
        if (x->keep == PPC_KEEP_FULL) {
            warn[n] = true;
            snprintf(lines[n++], PSK_XO_LINE,
                     "! FULL" DOT "WHOLE PACKETS, INCLUDING PAYLOAD THAT MAY CONTAIN PASSWORDS OR PERSONAL DATA");
        } else if (x->keep == PPC_KEEP_HEADERS) {
            snprintf(lines[n++], PSK_XO_LINE, "HEADERS" DOT "HEADERS AND NETWORK PLUMBING ONLY, NO PAYLOAD");
        } else {
            /* the helper writes what HEADERS keeps (audit H1) */
            snprintf(lines[n++], PSK_XO_LINE,
                     "PAYLOAD LEFT OUT" DOT "NO RECORD SAYS THAT THIS CAPTURE KEPT IT");
        }
    } else {
        snprintf(lines[n++], PSK_XO_LINE, "NO DNS NAMES AND NO IDENTITIES");
        snprintf(lines[n++], PSK_XO_LINE, "%s", x->keep == PPC_KEEP_FULL
                                                     ? "NEIGHBOURS ARE NAMED AS THE FULL CAPTURE NAMES THEM"
                                                     : "NEIGHBOURS ARE NAMED ONLY FOR INFRASTRUCTURE");
    }
    if (x->air) {
        snprintf(lines[n++], PSK_XO_LINE, "%s",
                 x->keep == PPC_KEEP_FULL && !psk_xo_summary_format(x->format)
                     ? "AIR" DOT "NETWORK NAMES AS HEARD" DOT "STATIONS BY PSEUDONYM IN THE HEADERS"
                     : "AIR" DOT "NEARBY STATIONS ONLY BY PSEUDONYM");
    }
    return n;
}

unsigned psk_xo_where(char lines[][PSK_XO_LINE], unsigned max)
{
    if (max < 2) {
        return 0;
    }
    snprintf(lines[0], PSK_XO_LINE, "CAPTURES ON THIS DEVICE" DOT "NOTHING IS SENT");
    snprintf(lines[1], PSK_XO_LINE, "IT LEAVES THIS DEVICE ONLY BY SSH OR THE CARD");
    return 2;
}

unsigned psk_xo_outcome(const struct psk_model *m, char lines[][PSK_XO_LINE], bool *warn, unsigned max, bool *to_captures)
{
    const struct ppc_evt_export *x = &m->xp;
    char a[32];
    char b[32];
    unsigned n = 0;

    *to_captures = false;
    if (max < 3) {
        return 0;
    }
    memset(warn, 0, sizeof(bool) * max);
    switch (m->xp_phase) {
    case PSK_XP_ASKED:
        snprintf(lines[n++], PSK_XO_LINE, "ASKING THE HELPER TO WRITE IT" ELLIPSIS);
        break;
    case PSK_XP_RUN:
        snprintf(lines[n++], PSK_XO_LINE, "WRITING" DOT "%s OF %s", psk_fmt_count(x->done, a, sizeof(a)),
                 psk_fmt_count(x->total, b, sizeof(b)));
        break;
    case PSK_XP_DONE:
        snprintf(lines[n++], PSK_XO_LINE, "WRITTEN" DOT "%s", x->name);
        snprintf(lines[n++], PSK_XO_LINE, "%s" DOT "%s WRITTEN", psk_fmt_bytes(x->bytes, a, sizeof(a)),
                 psk_fmt_count(x->done, b, sizeof(b)));
        if (x->omitted) {
            warn[n] = true;
            snprintf(lines[n++], PSK_XO_LINE, "! %s OF THE SCOPE LEFT OUT" DOT "SUMMARY ONLY OR EXPIRED" DOT "THE FILE SAYS SO",
                     psk_fmt_count(x->omitted, a, sizeof(a)));
        } else {
            snprintf(lines[n++], PSK_XO_LINE, "NOTHING OF THE SCOPE LEFT OUT");
        }
        *to_captures = true;
        break;
    case PSK_XP_FAIL:
        warn[n] = true;
        snprintf(lines[n++], PSK_XO_LINE, "! NOT WRITTEN" DOT "%s", psk_xo_fail_text(x->name));
        break;
    default:
        break;
    }
    return n;
}

const char *psk_xo_fail_text(const char *code)
{
    if (!code) {
        return "THE HELPER REFUSED IT";
    }
    if (strcmp(code, "nospace") == 0) {
        return "NOT ENOUGH ROOM ON THE CARD FOR IT AND 4 MB TO SPARE";
    }
    if (strcmp(code, "io") == 0) {
        return "THE CARD COULD NOT BE WRITTEN" DOT "NOTHING HALF WRITTEN IS KEPT";
    }
    if (strcmp(code, "empty") == 0) {
        return "NO PACKET OF THIS SCOPE IS HELD";
    }
    if (strcmp(code, "toolarge") == 0) {
        return "TOO LARGE FOR ONE FILE";
    }
    if (strcmp(code, "state") == 0) {
        return "NOT NOW" DOT "AN EXPORT IS MADE FROM A STOPPED OR REOPENED CAPTURE, ONE AT A TIME";
    }
    if (strcmp(code, "badscope") == 0) {
        return "THE HELPER DOES NOT TAKE THIS SCOPE";
    }
    if (strcmp(code, "view") == 0) {
        return "THE PACKET LIST HAS CHANGED SINCE" DOT "CLOSE THIS AND EXPORT THE LIST AS IT IS NOW";
    }
    return "THE HELPER REFUSED IT";
}

const char *psk_xo_word(unsigned w)
{
    static const char *const words[PSK_XO_WORDS] = {
        "Export",    "WHAT",  "AS",     "TABLE",    "WHAT IT HOLDS", "PRIVACY", "WHERE",  "EXPORT", "EXPORTING",
        "CLOSE",     "CANCEL", "CAPTURES", "OPEN CAPTURES", "OPEN",  "DELETE",  "BACK",   "Captures", "EXPORT",
    };

    return w < PSK_XO_WORDS ? words[w] : "";
}

const char *psk_xo_entry_button(unsigned from)
{
    switch (from) {
    case PSK_XO_MARK:
        return "EXPORT THESE 2 MINUTES" ELLIPSIS;
    case PSK_XO_PACKETS:
        return "EXPORT" ELLIPSIS;
    default:
        return psk_xo_entry_title();
    }
}

const char *psk_xo_files_note(void)
{
    return "Files in /root can be read over SSH on this image until a device password is set. Nothing here is "
           "sent anywhere: a file leaves this device only by SSH or the card.";
}

/* ---- CAPTURES -------------------------------------------------------------------------------- */

const char *psk_xo_files_head(const struct psk_files_totals *t, char *buf, size_t buflen)
{
    char a[48];
    char b[48];
    char s[32];
    size_t o = 0;

    if (!t || t->captures + t->exports + t->recordings + t->references == 0) {
        snprintf(buf, buflen, "NOTHING SAVED OR EXPORTED YET");
        return buf;
    }
    buf[0] = '\0';
    if (t->captures) {
        o = put(buf, buflen, o, "%s", count_of(t->captures, "CAPTURE", "CAPTURES", a, sizeof(a)));
    }
    if (t->recordings) {
        o = put(buf, buflen, o, "%s%s", o ? DOT : "", count_of(t->recordings, "RECORDING", "RECORDINGS", b, sizeof(b)));
    }
    if (t->exports) {
        o = put(buf, buflen, o, "%s%s", o ? DOT : "", count_of(t->exports, "EXPORT", "EXPORTS", b, sizeof(b)));
    }
    if (t->references) {
        o = put(buf, buflen, o, "%s%s", o ? DOT : "", count_of(t->references, "REFERENCE", "REFERENCES", b, sizeof(b)));
    }
    put(buf, buflen, o, DOT "%s", psk_fmt_bytes(t->bytes, s, sizeof(s)));
    return buf;
}

const char *psk_xo_files_free(const struct psk_files_totals *t, char *buf, size_t buflen)
{
    char b[32];

    if (!t || !t->free_known) {
        snprintf(buf, buflen, "%s", "");
    } else {
        snprintf(buf, buflen, "%s FREE ON THIS DEVICE", psk_fmt_bytes(t->free_bytes, b, sizeof(b)));
    }
    return buf;
}

const char *psk_xo_files_count(const struct psk_files_totals *t, char *buf, size_t buflen)
{
    char b[32];

    if (!t || t->captures + t->exports + t->recordings + t->references == 0) {
        snprintf(buf, buflen, "NONE");
    } else {
        snprintf(buf, buflen, "%u" DOT "%s", (unsigned)(t->captures + t->exports + t->recordings + t->references),
                 psk_fmt_bytes(t->bytes, b, sizeof(b)));
    }
    return buf;
}

const char *psk_xo_show_word(unsigned show)
{
    static const char *const words[PSK_FILES_SHOWS] = { "ALL", "CAPTURES", "EXPORTS", "RECORDINGS", "REFERENCES" };

    return show < PSK_FILES_SHOWS ? words[show] : "";
}

bool psk_xo_show_offered(const struct psk_files_totals *t)
{
    return t && (t->captures > 0) + (t->exports > 0) + (t->recordings > 0) + (t->references > 0) > 1;
}

bool psk_xo_show_has(unsigned show, const struct psk_files_totals *t)
{
    switch (show) {
    case PSK_FILES_CAPTURES:
        return t && t->captures > 0;
    case PSK_FILES_EXPORTS:
        return t && t->exports > 0;
    case PSK_FILES_RECORDINGS:
        return t && t->recordings > 0;
    case PSK_FILES_REFERENCES:
        return t && t->references > 0;
    default:
        return true;
    }
}

const char *psk_xo_files_empty(unsigned show, const struct psk_files_totals *t, char *buf, size_t buflen)
{
    (void)t;
    switch (show) {
    case PSK_FILES_CAPTURES:
        snprintf(buf, buflen, "No capture has been saved. STOP a capture and press SAVE to keep it here.");
        break;
    case PSK_FILES_EXPORTS:
        snprintf(buf, buflen, "Nothing has been exported. STOP a capture, then EXPORT a part of it, or all of it.");
        break;
    case PSK_FILES_RECORDINGS:
        snprintf(buf, buflen, "Nothing has been recorded. Turn Record to the card on, then START.");
        break;
    default:
        snprintf(buf, buflen,
                 "No capture has been saved or exported. STOP a capture, then SAVE it or EXPORT a part of it: the "
                 "files appear here, in Captures on this device.");
        break;
    }
    return buf;
}

const char *psk_xo_files_more(unsigned show, const struct psk_files_totals *t, int listed, char *buf, size_t buflen)
{
    uint32_t total = !t                             ? 0
                     : show == PSK_FILES_CAPTURES   ? t->captures
                     : show == PSK_FILES_EXPORTS    ? t->exports
                     : show == PSK_FILES_RECORDINGS ? t->recordings
                     : show == PSK_FILES_REFERENCES ? t->references
                                                    : t->captures + t->exports + t->recordings + t->references;

    if (listed < 0 || (uint32_t)listed >= total) {
        snprintf(buf, buflen, "%s", "");
    } else {
        snprintf(buf, buflen, "THE NEWEST %d OF %u ARE LISTED", listed, (unsigned)total);
    }
    return buf;
}

const char *psk_xo_file_when(int64_t mtime, int64_t now, char *buf, size_t buflen)
{
    static const char *const months[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                            "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    struct tm t;
    struct tm n;
    time_t a = (time_t)mtime;
    time_t b = (time_t)now;
    time_t yday = (time_t)(now - 86400);
    struct tm y;

    if (mtime < CLOCK_SET_FROM || !localtime_r(&a, &t)) {
        snprintf(buf, buflen, "CLOCK NOT SET WHEN IT WAS WRITTEN");
        return buf;
    }
    if (now >= CLOCK_SET_FROM && localtime_r(&b, &n) && t.tm_year == n.tm_year && t.tm_yday == n.tm_yday) {
        snprintf(buf, buflen, "TODAY" DOT "%02d:%02d", t.tm_hour, t.tm_min);
    } else if (now >= CLOCK_SET_FROM && localtime_r(&yday, &y) && t.tm_year == y.tm_year && t.tm_yday == y.tm_yday) {
        snprintf(buf, buflen, "YESTERDAY" DOT "%02d:%02d", t.tm_hour, t.tm_min);
    } else {
        snprintf(buf, buflen, "%d %s %d" DOT "%02d:%02d", t.tm_mday, months[t.tm_mon % 12], t.tm_year + 1900, t.tm_hour,
                 t.tm_min);
    }
    return buf;
}

const char *psk_xo_file_what(const struct psk_file *f, char *buf, size_t buflen)
{
    char b[32];

    if (f->kind == PSK_FILE_CAPTURE) {
        snprintf(buf, buflen, "CAPTURE" DOT "%s" DOT "%s" DOT "%s", psk_xo_format_word(f->format),
                 psk_fmt_bytes(f->bytes, b, sizeof(b)), f->record ? "WITH ITS RECORD" : "NO RECORD BESIDE IT");
    } else if (f->kind == PSK_FILE_REFERENCE) {
        char place[PPC_REF_PLACE] = "";
        char *c;

        (void)ppc_ref_place_of(f->name, place, sizeof(place));
        for (c = place; *c; c++) {
            *c = *c == '_' ? ' ' : *c; /* as COMPARE writes it */
        }
        snprintf(buf, buflen, "REFERENCE" DOT "%s" DOT "%s", place, psk_fmt_bytes(f->bytes, b, sizeof(b)));
    } else {
        snprintf(buf, buflen, "EXPORT" DOT "%s" DOT "%s" DOT "%s", ppc_export_scope_word(f->scope),
                 psk_xo_format_word(f->format), psk_fmt_bytes(f->bytes, b, sizeof(b)));
    }
    return buf;
}

const char *psk_xo_file_title(const struct psk_file *f)
{
    return f && f->kind == PSK_FILE_EXPORT ? "Export" : f && f->kind == PSK_FILE_REFERENCE ? "Reference" : "Capture";
}

const char *psk_xo_file_opens(const struct psk_file *f)
{
    if (f && f->kind == PSK_FILE_CAPTURE) {
        return "OPEN SHOWS IT HERE AGAIN, READ-ONLY" DOT "WIRESHARK OR TCPDUMP OPEN IT ON A COMPUTER";
    }
    if (f && f->kind == PSK_FILE_REFERENCE) {
        return "A STOPPED CAPTURE IS HELD AGAINST IT WITH COMPARE" DOT "IT HOLDS ADDRESSES, NO PACKETS";
    }
    switch (f ? f->format : PPC_XF_PCAPNG) {
    case PPC_XF_CSV:
        return "OPENS IN A SPREADSHEET ON A COMPUTER";
    case PPC_XF_REPORT:
        return "OPENS IN A WEB BROWSER ON A COMPUTER";
    default:
        return "OPENS IN WIRESHARK OR TCPDUMP ON A COMPUTER";
    }
}

const char *psk_xo_file_leaves(void)
{
    return "IT LEAVES THIS DEVICE ONLY BY SSH OR THE CARD" DOT "NOTHING IS SENT";
}

const char *psk_xo_file_open_note(unsigned state)
{
    switch (state) {
    case PSK_XO_OPEN_IS_OPEN:
        return "OPEN NOW" DOT "IT IS THE CAPTURE ON THE SCREEN" DOT "CLOSE IT BEFORE DELETING IT";
    case PSK_XO_OPEN_BUSY:
        return "A CAPTURE IS IN MEMORY" DOT "OPEN AND EXPORT AFTER NEW CAPTURE OR DISCARD";
    default:
        return "";
    }
}

const char *psk_xo_delete_text(const struct psk_file *f, char *buf, size_t buflen)
{
    if (f && f->kind == PSK_FILE_REFERENCE) {
        snprintf(buf, buflen,
                 "%s is removed from this device: captures from that place have nothing to be held against until another is "
                 "kept. This cannot be undone.",
                 f->name);
    } else if (f && f->kind == PSK_FILE_EXPORT) {
        snprintf(buf, buflen,
                 "%s is removed from this device. It is an export: the capture it was made from stays. This cannot "
                 "be undone.",
                 f->name);
    } else {
        snprintf(buf, buflen,
                 "%s is removed from this device, with its session record (.json) if it has one. This cannot be "
                 "undone.",
                 f ? f->name : "");
    }
    return buf;
}

const char *psk_xo_delete_title(const struct psk_file *f)
{
    return f && f->kind == PSK_FILE_EXPORT ? "Delete this export?"
           : f && f->kind == PSK_FILE_REFERENCE ? "Delete this reference?"
                                                : "Delete this capture?";
}

const char *psk_xo_save_sub(unsigned format)
{
    if (format == PPC_XF_PCAP) {
        return "PCAP" DOT "CLASSIC, FOR OLD TOOLS" DOT "NO COMMENTS, NO STATISTICS";
    }
    return "PCAPNG" DOT "PACKETSHARK'S FINDINGS AND MARKS AS PACKET COMMENTS" DOT "WIRESHARK AND TCPDUMP READ IT";
}

const char *psk_xo_sum_captures_sub(void)
{
    return "THE FILES ON THIS DEVICE";
}

/* ---- the display filter in words ------------------------------------------------------------- */

const char *psk_xo_list_words(const char *chips, const char *expr, char *buf, size_t buflen)
{
    if (!expr || !expr[0]) {
        snprintf(buf, buflen, "%s", chips ? chips : "");
    } else if (!chips || !chips[0] || strcmp(chips, "ALL PROTOCOLS") == 0) {
        snprintf(buf, buflen, "%s", expr);
    } else {
        snprintf(buf, buflen, "%s" DOT "%s", chips, expr);
    }
    return buf;
}

const char *psk_xo_vexpr_bad(const char *why, uint32_t pos, const char *expr, char *buf, size_t buflen)
{
    size_t len = expr ? strlen(expr) : 0;
    char near[28];
    size_t i;

    if (!why || !why[0]) {
        why = "NOT AN EXPRESSION";
    }
    if (pos >= len) {
        snprintf(buf, buflen, "%s AT THE END", why);
        return buf;
    }
    for (i = 0; i + 1 < sizeof(near) && expr[pos + i] && expr[pos + i] != ' '; i++) {
        near[i] = expr[pos + i];
    }
    near[i] = '\0';
    if (i == 0) {
        snprintf(buf, buflen, "%s AT CHARACTER %u", why, (unsigned)pos + 1u);
    } else {
        snprintf(buf, buflen, "%s AT CHARACTER %u" DOT "%s", why, (unsigned)pos + 1u, near);
    }
    return buf;
}

const char *psk_xo_vexpr_ok(const char *canonical, char *buf, size_t buflen)
{
    if (!canonical || !canonical[0] || strcmp(canonical, "-") == 0) {
        snprintf(buf, buflen, "NO EXPRESSION" DOT "PACKETS SHOWS WHAT THE CHOICES BELOW KEEP");
    } else {
        snprintf(buf, buflen, "SHOWN IN PACKETS AS %s", canonical);
    }
    return buf;
}

const char *psk_xo_expr_help(void)
{
    return "WORDS" DOT "host net mac port portrange vlan in out" DOT "tcp udp icmp icmp6 arp ip ip6 dns dhcp dhcp6 "
           "mdns ntp lldp cdp stp eapol other" DOT "flow len time finding pinned" DOT "and or not ( )" DOT
           "src and dst before host, mac and port";
}

/* A term once among out[]. */
static unsigned add_term(char out[][PSK_XO_TERM], unsigned n, unsigned max, const char *t)
{
    unsigned i;

    if (!t[0] || n >= max) {
        return n;
    }
    for (i = 0; i < n; i++) {
        if (strcmp(out[i], t) == 0) {
            return n;
        }
    }
    snprintf(out[n], PSK_XO_TERM, "%s", t);
    return n + 1;
}

/* A filter token of a field or an end ("host:ADDR", "port:N") as a term. */
static void token_term(const char *tok, char *t, size_t n)
{
    t[0] = '\0';
    if (strncmp(tok, "host:", 5) == 0 && tok[5]) {
        snprintf(t, n, "%s %s", is_mac(tok + 5) ? "mac" : "host", tok + 5);
    } else if (strncmp(tok, "port:", 5) == 0 && tok[5]) {
        snprintf(t, n, "port %s", tok + 5);
    }
}

unsigned psk_xo_terms(const struct psk_model *m, uint32_t flow, char out[][PSK_XO_TERM], unsigned max)
{
    static const char *const words[] = { "tcp", "udp", "icmp", "icmp6", "arp", "dns", "dhcp", "dhcp6",
                                         "mdns", "ntp", "lldp", "cdp", "stp", "eapol" };
    char t[PSK_XO_TERM];
    unsigned n = 0;
    uint32_t i;

    if (m->have_pkt) {
        const struct psk_packet *p = &m->pkt;
        char w[16];
        size_t k;

        token_term(p->src.filter, t, sizeof(t));
        n = add_term(out, n, max, t);
        token_term(p->dst.filter, t, sizeof(t));
        n = add_term(out, n, max, t);
        for (i = 0; i < p->nfields && i < PSK_FIELDS; i++) {
            unsigned vlan;

            if (strncmp(p->field[i].filter, "port:", 5) == 0) {
                token_term(p->field[i].filter, t, sizeof(t));
                n = add_term(out, n, max, t);
            } else if (strcmp(p->field[i].name, "VLAN") == 0 && sscanf(p->field[i].text, "ID %u", &vlan) == 1) {
                snprintf(t, sizeof(t), "vlan %u", vlan);
                n = add_term(out, n, max, t);
            }
        }
        /* its protocol, where an expression has the word */
        for (k = 0; k + 1 < sizeof(w) && p->head.word[k]; k++) {
            w[k] = (char)(p->head.word[k] >= 'A' && p->head.word[k] <= 'Z' ? p->head.word[k] - 'A' + 'a' : p->head.word[k]);
        }
        w[k] = '\0';
        if (strcmp(w, "icmpv6") == 0 || strcmp(w, "ndp") == 0 || strcmp(w, "mld") == 0) {
            snprintf(w, sizeof(w), "icmp6"); /* the list's words for ICMPv6's messages */
        } else if (strcmp(w, "dhcpv6") == 0) {
            snprintf(w, sizeof(w), "dhcp6");
        }
        for (k = 0; k < sizeof(words) / sizeof(words[0]); k++) {
            if (strcmp(w, words[k]) == 0) {
                n = add_term(out, n, max, w);
            }
        }
        if (p->head.signal & PPC_SIG_FINDINGS_ALL) {
            n = add_term(out, n, max, "finding");
        }
    }
    if (flow) {
        snprintf(t, sizeof(t), "flow %u", (unsigned)flow);
        n = add_term(out, n, max, t);
    }
    return n;
}

const char *psk_xo_append(const char *field, const char *term, char *buf, size_t buflen)
{
    size_t len = field ? strlen(field) : 0;

    while (len > 0 && field[len - 1] == ' ') {
        len--;
    }
    if (len == 0) {
        snprintf(buf, buflen, "%s", term ? term : "");
    } else {
        snprintf(buf, buflen, "%.*s and %s", (int)len, field, term ? term : "");
    }
    return buf;
}

unsigned psk_xo_filters(const char *cfilter, bool air, bool reopened, const char *display, char keys[][32],
                        char values[][PSK_XO_LINE], unsigned max)
{
    if (max < 3) {
        return 0;
    }
    snprintf(keys[0], 32, "CAPTURE FILTER");
    if (air) {
        snprintf(values[0], PSK_XO_LINE, "NONE FOR AIR" DOT "THE CHANNELS DECIDE WHAT IS HEARD");
    } else if (reopened) {
        snprintf(values[0], PSK_XO_LINE, "CHOSEN WHEN IT WAS CAPTURED" DOT "IT DECIDED WHAT WAS KEPT AT ALL");
    } else {
        snprintf(values[0], PSK_XO_LINE, "%s" DOT "CHOSEN AT START" DOT "IT DECIDES WHAT IS CAPTURED AT ALL",
                 cfilter ? cfilter : "");
    }
    snprintf(keys[1], 32, "DISPLAY FILTER");
    snprintf(values[1], PSK_XO_LINE, "%s" DOT "WHAT PACKETS SHOWS", display && display[0] ? display : "ALL PROTOCOLS");
    snprintf(keys[2], 32, "EXPORT" DOT "PACKETS SHOWN");
    snprintf(values[2], PSK_XO_LINE, "USES THE DISPLAY FILTER" DOT "EXPORT" ELLIPSIS " IN PACKETS");
    return 3;
}

const char *psk_xo_expr_word(unsigned w)
{
    static const char *const words[PSK_XO_E_WORDS] = {
        "EXPRESSION", "tcp and port 443", "APPLY", "CLEAR", "ADD A TERM", "THE THREE FILTERS", "CHECKING" ELLIPSIS,
        "BAD CHARACTER",
    };

    return w < PSK_XO_E_WORDS ? words[w] : "";
}
