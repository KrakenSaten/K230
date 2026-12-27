/*
 * pocketpcap exports (EVIDENCE OUT; docs/apps/packetshark/EVIDENCE.md §3;
 * ppc_export.h says what each format holds and which rules it keeps).
 *
 * Shape: resolve the question into a scope (a compiled expression, or the
 * packets a finding's evidence names); one pass over the store counts it
 * (and, for a table of a scope that is not ALL, notes the flows, devices
 * and findings its packets touch); then the head, the body in steps of a
 * bounded number of packets or rows, and the end. Everything it writes goes
 * through put() into one buffer, or through ppc_pcapfile for classic pcap,
 * to the one descriptor it was given.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "ppc_export.h"
#include "ppc_decode.h"
#include "ppc_l2ctl.h"
#include "ppc_nd6.h"
#include "ppc_pcapfile.h"

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define NS 1000000000ull
#define CLINE 480 /* a comment line; the longest is SHOWN's filter (PPC_VIEW_FTEXT) */
#define SHB_LINES (24u + PPC_EV_MARKS)
#define PKT_LINES (4u + PPC_EV_MARKS + PPC_SIGNAL_COUNT)
#define SNAPLEN 65535u
/* pcapng's cost over a packet's bytes, at most, as SAVE counts it
 * (pos_capture.c SAVE_NG_*), with the export's evidence comment; the
 * section's own blocks and the marks' comments once */
#define NG_PACKET 48u
#define NG_FINDING 48u
#define NG_GAP 112u
#define NG_EVID 160u
#define NG_FIXED (16u * 1024u)
/* a text file's own lines, and each row at most (estimates, upper bounds) */
#define TEXT_FIXED (8u * 1024u)
#define REPORT_FIXED (48u * 1024u)

enum { PH_IDLE = 0, PH_HEAD, PH_BODY, PH_TAIL, PH_DONE, PH_FAILED };
enum { K_NONE = 0, K_ADV, K_SEEN, K_INF };
enum { EV_NONE = 0, EV_NET, EV_PORT, EV_SIG };

static const char *const err_codes[] = { "", "badscope", "empty", "toolarge", "io", "nospace", "view" };
static const char *const scope_names[PPC_XS_COUNT] = { "all", "shown", "flow", "device", "finding", "time", "pinned" };
static const char *const exts[PPC_XF_COUNT] = { "pcapng", "pcap", "csv", "html" };
static const char *const kind_words[4] = { "", "ADVERTISED", "SEEN", "INFERRED" };
/* the expression's names of the findings, by bit (ppc_expr.h) */
static const char *const finding_names[PPC_SIGNAL_COUNT] = { "retrans",       "rst",       "dnsfail",
                                                             "unreach",       "synunanswered", "dnsnoreply" };
/* what each per-packet finding is: a reset, an error code and an ICMP
 * message arrived (SEEN); a retransmission and the two unanswered ones are
 * the tables' reading of what arrived and did not (INFERRED) */
static const uint8_t sig_kind[PPC_SIGNAL_COUNT] = { K_INF, K_SEEN, K_SEEN, K_SEEN, K_INF, K_INF };

/* The screens' titles of the network's and PORT's events
 * (apps/packetshark/psk_net.c psk_net_event_title, psk_port.c
 * psk_port_event_title); tests/ppc_export_test.c holds them equal. */
static const char *const net_titles[PPC_NK_COUNT] = {
    "?",
    "SECOND DHCP SERVER ANSWERING",
    "DHCP SERVER REFUSED A REQUEST",
    "CLIENT DECLINED ITS ADDRESS",
    "DHCP DISCOVER NOT ANSWERED",
    "DHCP REQUEST NOT ANSWERED",
    "VERY SHORT DHCP LEASE",
    "PROBED ADDRESS IS IN USE",
    "TWO MACS CLAIM ONE ADDRESS",
    "ADDRESS MOVED TO ANOTHER MAC",
    "ROUTER'S ADDRESS AT ANOTHER MAC",
    "NO ARP REPLY FOR AN ADDRESS",
    "DEVICE ASKING FOR MANY ADDRESSES",
    "ARP SENDER IS NOT THE FRAME'S SOURCE",
};
static const char *const port_titles[PPC_PK_COUNT] = {
    "?",
    "A SECOND IPV6 ROUTER ADVERTISES",
    "IPV6 ROUTERS DISAGREE",
    "A ROUTER SAYS IT IS NOT A DEFAULT ROUTER",
    "A SECOND DHCPV6 SERVER ANSWERS",
    "TWO MACS CLAIM ONE IPV6 ADDRESS",
    "A PROBE FOR A CLAIMED IPV6 ADDRESS",
    "THE SPANNING TREE ROOT CHANGED",
    "TOPOLOGY CHANGES FLAGGED",
    "BPDUS FROM MORE THAN ONE BRIDGE",
    "THE NEIGHBOUR CHANGED",
    "MORE THAN ONE SWITCH ADVERTISES",
    "A NEIGHBOUR WITHDREW OR WENT QUIET",
    "LLDP AND CDP NAME DIFFERENT VLANS",
    "TAGGED FRAMES ARRIVE",
    "THE SWITCH ASKS FOR 802.1X",
    "AN EAP-FAILURE WAS SEEN",
    "A PROBED IPV6 ADDRESS IS IN USE",
    "NOTHING HEARD FROM AN IPV6 ADDRESS",
    "NO IPV6 ROUTER HEARD",
    "A ROUTER NAMES A BETTER FIRST HOP",
    "TWO AUTHENTICATORS ASK FOR 802.1X",
    "AN EAP-SUCCESS WAS SEEN",
    "TRAFFIC ARRIVES WITHOUT 802.1X",
    "MACSEC KEY AGREEMENT IS SPOKEN",
};

/* What a recording's notes say of it (enum ppc_rj_note); LEAD and
 * LOSS_UNKNOWN are not among its events. */
static const char *const note_titles[PPC_RJN_NOTES] = {
    "?",
    "THE CLOCK WAS STEPPED",
    "HOLD BEGAN",
    "HOLD ENDED",
    "COUNTING ONLY BEGAN",
    "COUNTING ONLY ENDED",
    "PACKETS NOT WRITTEN",
    "MARKS NO LONGER KEEP THEIR PACKETS",
    "?",
    "?",
};
static const char *const state_words[PPC_HS_COUNT] = { "NOT RECORDED", "SUMMARY ONLY", "PARTLY", "KEPT" };
static const char *const end_texts[PPC_REC_ENDS] = {
    "its journal holds no end",
    "stopped",
    "its duration was reached",
    "its storage budget was reached",
    "the card had no more room",
    "the card could not be written",
    "the link went",
    "PacketShark was left",
    "the capture helper ended",
    "the source ended",
    "it was interrupted (a power cut or a kill) and closed when it was opened",
};

const char *ppc_export_note_title(unsigned note)
{
    return note < PPC_RJN_NOTES ? note_titles[note] : "?";
}

const char *ppc_export_state_word(unsigned state)
{
    return state < PPC_HS_COUNT ? state_words[state] : "?";
}

const char *ppc_export_err_code(unsigned e)
{
    return e < sizeof(err_codes) / sizeof(err_codes[0]) ? err_codes[e] : "io";
}

const char *ppc_export_ext(unsigned format)
{
    return format < PPC_XF_COUNT ? exts[format] : "";
}

const char *ppc_export_scope_name(unsigned scope)
{
    return scope < PPC_XS_COUNT ? scope_names[scope] : "";
}

const char *ppc_export_event_title(unsigned source, unsigned kind)
{
    if (source == 0) {
        return kind < PPC_NK_COUNT ? net_titles[kind] : "?";
    }
    return kind < PPC_PK_COUNT ? port_titles[kind] : "?";
}

/* What a network event is: an absence where an answer would have been seen
 * is INFERRED, a lease is what its server said (ADVERTISED), the rest is
 * what arrived (SEEN). */
static unsigned net_kind_of(unsigned k)
{
    if (k == PPC_NK_DHCP_NO_OFFER || k == PPC_NK_DHCP_NO_ACK || k == PPC_NK_ARP_NO_REPLY) {
        return K_INF;
    }
    return k == PPC_NK_DHCP_SHORT_LEASE ? K_ADV : K_SEEN;
}

/* ---- output -------------------------------------------------------------------------------- */

static int failed(struct ppc_export *x, int e)
{
    if (!x->err) {
        x->out.err = e ? e : EIO;
        x->err = (uint8_t)(x->out.err == ENOSPC || x->out.err == EDQUOT ? PPC_XE_NOSPACE : PPC_XE_IO);
    }
    x->phase = PH_FAILED;
    return -1;
}

/* The one place bytes leave: the descriptor the caller gave. */
static int write_all(struct ppc_export *x, const void *p, size_t n)
{
    const uint8_t *b = p;

    while (n > 0) {
        ssize_t w;

        if (x->out.fd < 0) {
            return failed(x, EBADF);
        }
        w = write(x->out.fd, b, n);
        if (w < 0 && errno == EINTR) {
            continue;
        }
        if (w <= 0) {
            return failed(x, w < 0 ? errno : EIO);
        }
        b += w;
        n -= (size_t)w;
        x->out.bytes += (uint64_t)w;
    }
    return 0;
}

static int flush(struct ppc_export *x)
{
    uint32_t n = x->olen;

    x->olen = 0;
    if (x->err) {
        return -1;
    }
    return n ? write_all(x, x->obuf, n) : 0;
}

static void put(struct ppc_export *x, const void *p, size_t n)
{
    if (x->err) {
        return;
    }
    if (n > sizeof(x->obuf) - x->olen && flush(x) != 0) {
        return;
    }
    if (n > sizeof(x->obuf)) {
        write_all(x, p, n);
        return;
    }
    memcpy(x->obuf + x->olen, p, n);
    x->olen += (uint32_t)n;
}

static void puts_(struct ppc_export *x, const char *s)
{
    put(x, s, strlen(s));
}

static void putf(struct ppc_export *x, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(struct ppc_export *x, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(x->line, sizeof(x->line), fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if ((size_t)n >= sizeof(x->line)) {
        n = (int)sizeof(x->line) - 1;
    }
    put(x, x->line, (size_t)n);
}

/* ---- cells: a CSV field (RFC 4180) or an HTML cell, every text escaped ---------------------- */

static char printable(char c)
{
    return (unsigned char)c >= 0x20 && (unsigned char)c < 0x7f ? c : '.';
}

/* Audit 2026-12-17, M2: a cell a spreadsheet would take for a formula. A
 * name a device advertised (`=HYPERLINK(...)`) must stay text: such a cell
 * is written with a leading apostrophe (OWASP's CSV injection rule; the
 * header says so). A number (`-1`, `+3.5`) and the lone "-" are left as
 * they are. Tab and CR never reach a cell (printable()). */
static int formula_like(const char *s)
{
    size_t i;
    int digits = 0;

    if (!(s[0] == '=' || s[0] == '+' || s[0] == '-' || s[0] == '@')) {
        return 0;
    }
    if (s[0] == '=' || s[0] == '@') {
        return 1;
    }
    if (s[1] == '\0') {
        return 0; /* "-" or "+": a placeholder */
    }
    for (i = 1; s[i]; i++) {
        if (s[i] >= '0' && s[i] <= '9') {
            digits = 1;
        } else if (s[i] != '.') {
            return 1;
        }
    }
    return !digits;
}

static void csv_text(struct ppc_export *x, const char *s)
{
    size_t n = strlen(s);
    size_t i;
    int quote = n > 0 && (s[0] == ' ' || s[n - 1] == ' ');
    int plain = 1;

    if (x->col++ > 0) {
        put(x, ",", 1);
    }
    if (n > 0 && formula_like(s)) {
        put(x, "\"'", 2);
        for (i = 0; i < n; i++) {
            char c = printable(s[i]);

            put(x, c == '"' ? "\"\"" : &c, c == '"' ? 2u : 1u);
        }
        put(x, "\"", 1);
        return;
    }
    for (i = 0; i < n; i++) {
        quote |= s[i] == ',' || s[i] == '"';
        plain &= printable(s[i]) == s[i] && s[i] != '"';
    }
    if (quote) {
        put(x, "\"", 1);
    }
    if (plain) {
        put(x, s, n);
    } else {
        for (i = 0; i < n; i++) {
            char c = printable(s[i]);

            if (c == '"') {
                put(x, "\"\"", 2);
            } else {
                put(x, &c, 1);
            }
        }
    }
    if (quote) {
        put(x, "\"", 1);
    }
}

static void html_text(struct ppc_export *x, const char *s)
{
    for (; *s; s++) {
        char c = printable(*s);

        switch (c) {
        case '&':
            puts_(x, "&amp;");
            break;
        case '<':
            puts_(x, "&lt;");
            break;
        case '>':
            puts_(x, "&gt;");
            break;
        case '"':
            puts_(x, "&quot;");
            break;
        case '\'':
            puts_(x, "&#39;");
            break;
        default:
            put(x, &c, 1);
            break;
        }
    }
}

static void row_begin(struct ppc_export *x)
{
    x->col = 0;
    if (x->html) {
        puts_(x, "<tr>");
    }
}

static void row_end(struct ppc_export *x)
{
    puts_(x, x->html ? "</tr>\n" : "\r\n");
}

static void cell(struct ppc_export *x, const char *s)
{
    if (!x->html) {
        csv_text(x, s ? s : "");
        return;
    }
    puts_(x, "<td>");
    html_text(x, s ? s : "");
    puts_(x, "</td>");
}

static void celln(struct ppc_export *x, uint64_t v)
{
    char b[24];

    snprintf(b, sizeof(b), "%llu", (unsigned long long)v);
    if (!x->html) {
        csv_text(x, b);
        return;
    }
    puts_(x, "<td class=\"n\">");
    puts_(x, b);
    puts_(x, "</td>");
}

static void cellk(struct ppc_export *x, unsigned k)
{
    if (k > K_INF) {
        k = K_NONE;
    }
    if (!x->html) {
        csv_text(x, kind_words[k]);
        return;
    }
    if (k == K_NONE) {
        puts_(x, "<td></td>");
        return;
    }
    putf(x, "<td><span class=\"k %s\">%s</span></td>", kind_words[k], kind_words[k]);
}

static void head(struct ppc_export *x, const char *const *cols, unsigned n)
{
    unsigned i;

    if (x->html) {
        puts_(x, "<tr>");
        for (i = 0; i < n; i++) {
            puts_(x, "<th>");
            html_text(x, cols[i]);
            puts_(x, "</th>");
        }
        puts_(x, "</tr>\n");
        return;
    }
    x->col = 0;
    for (i = 0; i < n; i++) {
        csv_text(x, cols[i]);
    }
    puts_(x, "\r\n");
}

/* ---- times and addresses ------------------------------------------------------------------- */

static const char *secs(uint64_t ns, char *b, size_t n)
{
    snprintf(b, n, "%llu.%06llu", (unsigned long long)(ns / NS), (unsigned long long)(ns % NS / 1000u));
    return b;
}

/* Days since 1970-01-01 to a civil date (H. Hinnant's algorithm, as the
 * record's): no time zone, no clock. */
static void civil(int64_t z, int *y, unsigned *m, unsigned *d)
{
    int64_t era;
    unsigned doe;
    unsigned yoe;
    unsigned doy;
    unsigned mp;

    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (unsigned)(z - era * 146097);
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

/* A wall time in ns as ISO 8601 UTC; frac: with microseconds. "" when the
 * clock was not set. */
static const char *iso(uint64_t wall_ns, int frac, char *b, size_t n)
{
    uint64_t s = wall_ns / NS;
    uint64_t sod = s % 86400u;
    int y;
    unsigned mo;
    unsigned d;

    b[0] = '\0';
    if (!ppc_clock_is_set(wall_ns) || s > 253402300799ull) {
        return b;
    }
    civil((int64_t)(s / 86400u), &y, &mo, &d);
    if (frac) {
        snprintf(b, n, "%04d-%02u-%02uT%02u:%02u:%02u.%06uZ", y, mo, d, (unsigned)(sod / 3600u),
                 (unsigned)(sod / 60u % 60u), (unsigned)(sod % 60u), (unsigned)(wall_ns % NS / 1000u));
    } else {
        snprintf(b, n, "%04d-%02u-%02uT%02u:%02u:%02uZ", y, mo, d, (unsigned)(sod / 3600u), (unsigned)(sod / 60u % 60u),
                 (unsigned)(sod % 60u));
    }
    return b;
}

/* A packet's time (ns since the first packet) as UTC, "" unknown. */
static const char *utc_of(const struct ppc_export *x, uint64_t rel_ns, char *b, size_t n)
{
    b[0] = '\0';
    if (!x->v->tb || !x->v->tb->started) {
        return b;
    }
    return iso(ppc_timebase_wall(x->v->tb, rel_ns), 1, b, n);
}

/* Seconds since the first packet; the CSV adds the UTC time beside it. */
static void cell_time(struct ppc_export *x, uint64_t rel_ns, int known)
{
    char a[32];
    char u[48];

    if (!known) {
        cell(x, "");
        if (!x->html) {
            cell(x, "");
        }
        return;
    }
    cell(x, secs(rel_ns, a, sizeof(a)));
    if (!x->html) {
        cell(x, utc_of(x, rel_ns, u, sizeof(u)));
    }
}

static const uint8_t zero16[16];

static const char *ip4s(const uint8_t *ip, char *b, size_t n)
{
    b[0] = '\0';
    if (memcmp(ip, zero16, 4) != 0) {
        snprintf(b, n, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    }
    return b;
}

static const char *macs(const uint8_t *m, char *b, size_t n)
{
    b[0] = '\0';
    if (memcmp(m, zero16, 6) != 0) {
        snprintf(b, n, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    }
    return b;
}

/* An address FLOW or PORT formatted from a header, written only when it
 * holds nothing but an address's characters (the record's rule). */
static const char *addr(const char *s)
{
    size_t n = strnlen(s, PPC_ADDR_TEXT);
    size_t i;

    if (n == 0 || n >= PPC_ADDR_TEXT) {
        return "";
    }
    for (i = 0; i < n; i++) {
        char c = s[i];

        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == '.' || c == ':' ||
              c == '/')) {
            return "";
        }
    }
    return s;
}

/* An interface or a file name worth writing (the record's plain names). */
static int plain(const char *s, size_t max)
{
    size_t n = s ? strnlen(s, max + 1) : 0;
    size_t i;

    if (n == 0 || n > max) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        char c = s[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
              c == '_')) {
            return 0;
        }
    }
    return 1;
}

static unsigned bits6(unsigned v)
{
    unsigned n = 0;

    for (v &= PPC_SIG_FINDINGS_ALL; v; v &= v - 1u) {
        n++;
    }
    return n;
}

/* A time in the capture as the screens write it: "04:13", "1:04:13". */
static const char *elapsed(uint32_t ms, char *b, size_t n)
{
    uint32_t s = ms / 1000u;

    if (s >= 3600u) {
        snprintf(b, n, "%u:%02u:%02u", (unsigned)(s / 3600u), (unsigned)(s / 60u % 60u), (unsigned)(s % 60u));
    } else {
        snprintf(b, n, "%02u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
    }
    return b;
}

/* ---- the scope ------------------------------------------------------------------------------- */

/* The pin of a packet as it was when the export began, or NULL. */
static const struct ppc_pin *pin_of(const struct ppc_export *x, uint32_t seq)
{
    unsigned i;

    for (i = 0; seq && i < x->npin; i++) {
        if (x->pin[i].seq == seq) {
            return &x->pin[i];
        }
    }
    return NULL;
}

static int pinned_now(const struct ppc_export *x, uint32_t seq)
{
    return pin_of(x, seq) != NULL;
}

/* A scope that is the pins: the PINNED list shows a pinned packet after it
 * left the buffer, from the pin's own copy, so the scope holds it too. */
static int of_pins(const struct ppc_export *x)
{
    return x->xs.scope == PPC_XS_PINNED || (x->byview && x->shown.pinned);
}

/* The scope's passes go over the pins that left the store first (nold, only
 * for a scope of_pins), then the store, oldest first: how many, and the
 * i-th. */
static uint32_t recs(const struct ppc_export *x)
{
    const struct ppc_store *s = x->v->store;

    return x->nold + (s->first_seq != 0 && s->last_seq >= s->first_seq ? s->last_seq - s->first_seq + 1u : 0u);
}

static const struct ppc_record *rec_at(const struct ppc_export *x, uint32_t i)
{
    return i < x->nold ? &x->pin[i].rec : ppc_store_get(x->v->store, x->v->store->first_seq + (i - x->nold));
}

static const struct ppc_record *rec_of(const struct ppc_export *x, uint32_t seq)
{
    const struct ppc_record *r = seq ? ppc_store_get(x->v->store, seq) : NULL;
    const struct ppc_pin *p = !r && of_pins(x) ? pin_of(x, seq) : NULL;

    return p ? &p->rec : r;
}

static int in_scope(const struct ppc_export *x, const struct ppc_record *r)
{
    if (x->all) {
        return 1;
    }
    if (x->none) {
        return 0;
    }
    if (x->nnamed) {
        return r->seq == x->named[0] || (x->nnamed > 1 && r->seq == x->named[1]);
    }
    if (x->byview) {
        /* The list's own matcher on the list's own filter, so the scope is
         * what PACKETS shows, whatever is chosen there. */
        int pinned = pinned_now(x, r->seq);

        return (!x->shown.pinned || pinned) && ppc_filter_match_ex(&x->shown, r, pinned, &x->ctx);
    }
    return ppc_expr_match(&x->expr, r, pinned_now(x, r->seq), &x->ctx);
}

/* The pin that still has a packet's bytes, all that were stored of them,
 * for a scope of_pins; NULL otherwise. */
static const struct ppc_pin *pin_bytes(const struct ppc_export *x, const struct ppc_record *r)
{
    const struct ppc_pin *p = of_pins(x) ? pin_of(x, r->seq) : NULL;

    return p && p->n == r->cap_len ? p : NULL;
}

/* The privacy level an export follows is the capture's own, never the way a
 * reopened file is read (audit 2026-12-17, H1): the replay reads every byte
 * the file holds, keep FULL, whatever the capture kept. What its record or
 * journal does not say, or no readable record says, is taken as HEADERS. */
static int level_known(const struct ppc_export_view *v)
{
    return !v->reopened || (v->orig && v->orig->known &&
                            (v->orig->keep == PPC_KEEP_FULL || v->orig->keep == PPC_KEEP_HEADERS));
}

static int level_full(const struct ppc_export_view *v)
{
    return level_known(v) && (v->reopened ? v->orig->keep : v->keep) == PPC_KEEP_FULL;
}

/* AIR: whether an export replaces the network names it finds by pseudonyms. A
 * capture saved under HEADERS has pseudonyms in its file already (rule 26):
 * a second one would no longer be the file's. */
static int air_pseudonymise(const struct ppc_export_view *v)
{
    return !level_full(v) && !(v->reopened && level_known(v));
}

/* Whether a packet file holds a packet: it has bytes and they are still in
 * the buffer (SAVE's rule), or, for a scope of_pins, in its pin. */
static int whole(const struct ppc_export *x, const struct ppc_record *r)
{
    return r->cap_len > 0 && (ppc_store_has_bytes(x->v->store, r) || pin_bytes(x, r) != NULL);
}

/* Its bytes into x->pkt: how many, 0 when they are gone. */
static uint32_t take_bytes(struct ppc_export *x, const struct ppc_record *r)
{
    uint32_t n = ppc_store_copy(x->v->store, r, x->pkt, sizeof(x->pkt));
    const struct ppc_pin *p = n ? NULL : pin_bytes(x, r);

    if (p) {
        n = p->n;
        memcpy(x->pkt, p->bytes, n);
    }
    if (n && !level_known(x->v)) {
        /* the file may hold payload and nothing says a person chose to keep
         * it: what HEADERS keeps of the packet, and no more */
        if (x->v->air) {
            n = ppc_air_minimise(x->pkt, n);
        } else {
            struct ppc_frame f = { x->pkt, n, r->wire_len > n ? r->wire_len : n, 0, PPC_PKT_UNKNOWN };
            struct ppc_record t;
            uint32_t pay = ppc_decode(&f, &t);

            n = ppc_store_len(&t, pay, n, PPC_KEEP_HEADERS);
        }
    }
    return n;
}

/* Whether a row's packet is one of the scope's packets the buffer holds. */
static int seq_in(const struct ppc_export *x, uint32_t seq)
{
    const struct ppc_record *r;

    r = rec_of(x, seq);
    return r && in_scope(x, r);
}

/* Where a named packet is: "IN THE BUFFER", "SUMMARY ONLY", "LEFT THE BUFFER". */
static const char *where_of(const struct ppc_export *x, uint32_t seq)
{
    const struct ppc_record *r = rec_of(x, seq);

    if (!r) {
        return "LEFT THE BUFFER";
    }
    return whole(x, r) ? "IN THE BUFFER" : "SUMMARY ONLY";
}

static int compile(struct ppc_export *x, const char *text)
{
    uint32_t pos = 0;
    char why[64];

    if (ppc_expr_compile(text, &x->expr, &pos, why, sizeof(why)) != 0) {
        return -1;
    }
    ppc_expr_text(&x->expr, x->canon, sizeof(x->canon));
    return 0;
}

static int u32_of(const char *s, size_t n, uint32_t *v)
{
    uint64_t a = 0;
    size_t i;

    if (n == 0 || n > 10) {
        return -1;
    }
    for (i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return -1;
        }
        a = a * 10u + (uint64_t)(s[i] - '0');
    }
    if (a > 0xffffffffull) {
        return -1;
    }
    *v = (uint32_t)a;
    return 0;
}

static int resolve_finding(struct ppc_export *x, const struct ppc_export_view *v, const char *a)
{
    const char *c1;
    const char *c2;
    uint32_t kind = 0;
    uint32_t seq = 0;
    char text[64];
    unsigned i;

    if (v->air) {
        return PPC_XE_BADSCOPE; /* AIR names no finding (ADR-016 amendment 4, rule 29) */
    }
    if (strncmp(a, "sig:", 4) == 0) {
        const char *w = a + 4;
        unsigned bit = PPC_SIGNAL_COUNT;

        if (w[0] >= '0' && w[0] <= '5' && w[1] == '\0') {
            bit = (unsigned)(w[0] - '0');
        }
        for (i = 0; i < PPC_SIGNAL_COUNT && bit == PPC_SIGNAL_COUNT; i++) {
            if (strcmp(w, finding_names[i]) == 0) {
                bit = i;
            }
        }
        if (bit >= PPC_SIGNAL_COUNT) {
            return PPC_XE_BADSCOPE;
        }
        snprintf(text, sizeof(text), "finding %s", finding_names[bit]);
        if (compile(x, text) != 0) {
            return PPC_XE_BADSCOPE;
        }
        x->sig_bit = (uint8_t)bit;
        x->ev_src = EV_SIG;
        snprintf(x->words, sizeof(x->words), "FINDING %s: the packets that carry it", ppc_signal_name(bit));
        snprintf(x->evid, sizeof(x->evid), "evidence \xc2\xb7 FINDING %s", ppc_signal_name(bit));
        return PPC_XE_OK;
    }
    if (strncmp(a, "net:", 4) != 0 && strncmp(a, "port:", 5) != 0) {
        return PPC_XE_BADSCOPE;
    }
    c1 = strchr(a, ':');
    c2 = c1 ? strchr(c1 + 1, ':') : NULL;
    if (!c2 || u32_of(c1 + 1, (size_t)(c2 - c1 - 1), &kind) != 0 || u32_of(c2 + 1, strlen(c2 + 1), &seq) != 0 ||
        seq == 0) {
        return PPC_XE_BADSCOPE;
    }
    if (a[0] == 'n') {
        const struct ppc_net_event *evs[PPC_NET_EVENTS];
        unsigned n;

        if (!v->net || kind == 0 || kind >= PPC_NK_COUNT) {
            return PPC_XE_BADSCOPE;
        }
        n = ppc_net_events(v->net, evs, PPC_NET_EVENTS);
        for (i = 0; i < n; i++) {
            if (evs[i]->kind == kind && evs[i]->seq == seq) {
                break;
            }
        }
        if (i == n) {
            return PPC_XE_BADSCOPE;
        }
        x->named[0] = seq;
        x->nnamed = 1;
        x->ev_src = EV_NET;
        x->ev_kind = (uint8_t)kind;
        snprintf(x->words, sizeof(x->words), "FINDING NETWORK %s: the packet its evidence names, packet %u",
                 net_titles[kind], (unsigned)seq);
        snprintf(x->evid, sizeof(x->evid), "evidence \xc2\xb7 NETWORK %s", net_titles[kind]);
        return PPC_XE_OK;
    }
    {
        struct ppc_evt_port_event pe;

        if (!v->port || kind == 0 || kind >= PPC_PK_COUNT) {
            return PPC_XE_BADSCOPE;
        }
        for (i = 0; ppc_port_event(v->port, i, &pe) == 0; i++) {
            if (pe.kind == kind && pe.seq == seq) {
                break;
            }
        }
        if (ppc_port_event(v->port, i, &pe) != 0) {
            return PPC_XE_BADSCOPE;
        }
        x->named[0] = seq;
        x->nnamed = 1;
        if (pe.seq2 && pe.seq2 != seq) {
            x->named[x->nnamed++] = pe.seq2;
        }
        x->ev_src = EV_PORT;
        x->ev_kind = (uint8_t)kind;
        if (x->nnamed > 1) {
            snprintf(x->words, sizeof(x->words),
                     "FINDING PORT %s: the packet its evidence names, packet %u, and packet %u it is weighed against",
                     port_titles[kind], (unsigned)seq, (unsigned)pe.seq2);
        } else {
            snprintf(x->words, sizeof(x->words), "FINDING PORT %s: the packet its evidence names, packet %u",
                     port_titles[kind], (unsigned)seq);
        }
        snprintf(x->evid, sizeof(x->evid), "evidence \xc2\xb7 PORT %s", port_titles[kind]);
        return PPC_XE_OK;
    }
}

/* A scope of_pins: the pins that left the store are the first of them. */
static void old_pins(struct ppc_export *x)
{
    while (of_pins(x) && x->nold < x->npin && !ppc_store_get(x->v->store, x->pin[x->nold].seq)) {
        x->nold++;
    }
}

/* The tables that are a recording's, not the buffer's. */
static int of_recording(const struct ppc_export *x)
{
    return x->xs.format == PPC_XF_CSV && (x->xs.table == PPC_XT_HISTORY || x->xs.table == PPC_XT_EVENTS);
}

static int resolve(struct ppc_export *x, const struct ppc_export_view *v, const struct ppc_export_spec *xs)
{
    char text[PPC_EXPR_LINE + 48];
    const char *sp;
    unsigned i;

    memset(x, 0, offsetof(struct ppc_export, rows));
    memset(x->tk_in, 0, sizeof(x->tk_in));
    x->nrows = 0;
    x->rowi = 0;
    x->ntk = 0;
    x->nsvc = 0;
    x->olen = 0;
    x->out.fd = -1;
    x->sig_bit = 0xff;
    if (!v || !v->store || !v->st || !xs) {
        return PPC_XE_BADSCOPE;
    }
    x->xs = *xs;
    x->xs.arg[sizeof(x->xs.arg) - 1] = '\0';
    x->xs.expr[sizeof(x->xs.expr) - 1] = '\0';
    x->v = v;
    x->ctx.flow = v->air ? NULL : v->flow;
    x->html = xs->format == PPC_XF_REPORT;
    if (xs->scope >= PPC_XS_COUNT || xs->format >= PPC_XF_COUNT ||
        (xs->format == PPC_XF_CSV && xs->table >= PPC_XT_COUNT)) {
        return PPC_XE_BADSCOPE;
    }
    if (x->xs.expr[0]) {
        return PPC_XE_BADSCOPE; /* no scope takes one: SHOWN's is the view's */
    }
    if (of_recording(x)) {
        struct ppc_hist_info in;

        ppc_hist_info(v->hist, &in);
        if (xs->scope != PPC_XS_ALL || !in.have_session) {
            return PPC_XE_BADSCOPE;
        }
        x->all = 1;
        x->rec_wall_ns = in.s.start_wall_ns;
        snprintf(x->words, sizeof(x->words), "ALL: the whole recording, whatever stretch of it is open");
        return PPC_XE_OK;
    }
    for (i = 0; i < PPC_PINS; i++) {
        const struct ppc_pin *p = &v->store->pins[i];
        unsigned j;

        if (p->seq) {
            for (j = x->npin; j > 0 && x->pin[j - 1u].seq > p->seq; j--) {
                x->pin[j] = x->pin[j - 1u];
            }
            x->pin[j] = *p;
            x->npin++;
        }
    }
    switch (xs->scope) {
    case PPC_XS_ALL:
        x->all = 1;
        snprintf(x->words, sizeof(x->words), "ALL: every packet held");
        return PPC_XE_OK;
    case PPC_XS_SHOWN:
        if (!v->view || xs->id == 0 || v->view->id != xs->id) {
            return PPC_XE_VIEW; /* never a guess at what another view showed */
        }
        if (ppc_filter_none(&v->view->f)) {
            x->all = 1;
            snprintf(x->words, sizeof(x->words), "SHOWN: no display filter, every packet held");
            return PPC_XE_OK;
        }
        x->byview = 1;
        x->shown = v->view->f;
        x->ctx = v->view->ctx;
        ppc_filter_text(&x->shown, x->chips, sizeof(x->chips));
        if (!x->shown.expr.empty && x->shown.expr.nops) {
            ppc_expr_text(&x->shown.expr, x->canon, sizeof(x->canon));
        }
        old_pins(x);
        snprintf(x->words, sizeof(x->words), "SHOWN: the packets the packet list shows");
        return PPC_XE_OK;
    case PPC_XS_FLOW:
        if (v->air || !v->flow || xs->id == 0 || ppc_flow_get(v->flow, xs->id, &x->fdet, NULL, NULL) != 0) {
            return PPC_XE_BADSCOPE;
        }
        snprintf(text, sizeof(text), "flow %u", (unsigned)xs->id);
        if (compile(x, text) != 0) {
            return PPC_XE_BADSCOPE;
        }
        snprintf(x->words, sizeof(x->words), "FLOW %u: one conversation, both ways", (unsigned)xs->id);
        snprintf(x->evid, sizeof(x->evid), "evidence \xc2\xb7 FLOW %u", (unsigned)xs->id);
        return PPC_XE_OK;
    case PPC_XS_DEVICE:
        if (!x->xs.arg[0]) {
            return PPC_XE_BADSCOPE;
        }
        snprintf(text, sizeof(text), "host %s", x->xs.arg);
        if (compile(x, text) != 0) {
            snprintf(text, sizeof(text), "mac %s", x->xs.arg);
            if (compile(x, text) != 0) {
                return PPC_XE_BADSCOPE;
            }
        }
        sp = strchr(x->canon, ' ');
        snprintf(x->words, sizeof(x->words), "DEVICE %.48s: its packets, sent or received", sp ? sp + 1 : x->canon);
        return PPC_XE_OK;
    case PPC_XS_TIME: {
        /* from and to are on START's clock, the marks' (a mark's two
         * minutes); `time` counts from the first packet, which came lead_ms
         * after START (0 for a replay, the generator or a reopened file). */
        uint64_t lead = v->lead_ms;
        uint64_t lo = xs->from_ms > lead ? xs->from_ms - lead : 0;
        uint64_t hi = xs->to_ms > lead ? xs->to_ms - lead : 0;

        if (xs->to_ms <= xs->from_ms || xs->to_ms / 1000u > 4294967295ull) {
            return PPC_XE_BADSCOPE;
        }
        if (hi == 0) {
            /* it ends before the first packet: the scope holds none */
            x->none = 1;
            snprintf(x->words, sizeof(x->words),
                     "TIME: from %llu.%03u s to %llu.%03u s after START, before the first packet (%u.%03u s)",
                     (unsigned long long)(xs->from_ms / 1000u), (unsigned)(xs->from_ms % 1000u),
                     (unsigned long long)(xs->to_ms / 1000u), (unsigned)(xs->to_ms % 1000u),
                     (unsigned)(lead / 1000u), (unsigned)(lead % 1000u));
            return PPC_XE_OK;
        }
        snprintf(text, sizeof(text), "time %llu.%03u-%llu.%03u", (unsigned long long)(lo / 1000u),
                 (unsigned)(lo % 1000u), (unsigned long long)(hi / 1000u), (unsigned)(hi % 1000u));
        if (compile(x, text) != 0) {
            return PPC_XE_BADSCOPE;
        }
        if (lead) {
            snprintf(x->words, sizeof(x->words),
                     "TIME: from %llu.%03u s to %llu.%03u s after START (the marks' clock; the first packet came "
                     "%u.%03u s after START)",
                     (unsigned long long)(xs->from_ms / 1000u), (unsigned)(xs->from_ms % 1000u),
                     (unsigned long long)(xs->to_ms / 1000u), (unsigned)(xs->to_ms % 1000u),
                     (unsigned)(lead / 1000u), (unsigned)(lead % 1000u));
        } else {
            snprintf(x->words, sizeof(x->words), "TIME: from %llu.%03u s to %llu.%03u s after the first packet",
                     (unsigned long long)(lo / 1000u), (unsigned)(lo % 1000u), (unsigned long long)(hi / 1000u),
                     (unsigned)(hi % 1000u));
        }
        return PPC_XE_OK;
    }
    case PPC_XS_PINNED:
        if (compile(x, "pinned") != 0) {
            return PPC_XE_BADSCOPE;
        }
        old_pins(x);
        snprintf(x->words, sizeof(x->words), "PINNED: the pinned packets");
        return PPC_XE_OK;
    case PPC_XS_FINDING:
        return resolve_finding(x, v, x->xs.arg);
    default:
        return PPC_XE_BADSCOPE;
    }
}

/* ---- what the scope's packets touch (tables of a scope that is not ALL) -------------------- */

#define FSET_MASK (2u * PPC_FLOW_MAX - 1u)

static int fset_has(const struct ppc_export *x, uint32_t id)
{
    uint32_t h = (id * 2654435761u) & FSET_MASK;
    uint32_t i;

    for (i = 0; id != 0 && i <= FSET_MASK; i++, h = (h + 1u) & FSET_MASK) {
        if (x->fset[h] == id) {
            return 1;
        }
        if (x->fset[h] == 0) {
            return 0;
        }
    }
    return 0;
}

static void fset_add(struct ppc_export *x, uint32_t id)
{
    uint32_t h = (id * 2654435761u) & FSET_MASK;
    uint32_t i;

    for (i = 0; id != 0 && i <= FSET_MASK; i++, h = (h + 1u) & FSET_MASK) {
        if (x->fset[h] == id) {
            return;
        }
        if (x->fset[h] == 0) {
            if (x->nfset < PPC_FLOW_MAX) {
                x->fset[h] = id;
                x->nfset++;
            }
            return;
        }
    }
}

/* A device's address by its slot: Ethernet a host of the network's table;
 * AIR an access point's BSSID (slots below PPC_AIR_BSS) or a station's
 * pseudonym. */
static const uint8_t *dev_mac(const struct ppc_export *x, uint32_t slot)
{
    if (!x->v->air) {
        return x->v->net->hosts[slot].mac;
    }
    return slot < PPC_AIR_BSS ? x->v->airt->bss[slot].bssid : x->v->airt->sta[slot - PPC_AIR_BSS].mac;
}

typedef int (*before_fn)(const struct ppc_export *x, uint16_t a, uint16_t b);

/* Shell sort of slots, in place (no qsort: glibc's may ask the kernel how
 * much memory there is, which the helper's filter refuses). */
static void sort_slots(const struct ppc_export *x, uint16_t *v, uint32_t n, before_fn before)
{
    static const uint32_t gaps[] = { 701, 301, 132, 57, 23, 10, 4, 1 };
    unsigned g;

    for (g = 0; g < sizeof(gaps) / sizeof(gaps[0]); g++) {
        uint32_t gap = gaps[g];
        uint32_t i;

        for (i = gap; i < n; i++) {
            uint16_t t = v[i];
            uint32_t j = i;

            while (j >= gap && before(x, t, v[j - gap])) {
                v[j] = v[j - gap];
                j -= gap;
            }
            v[j] = t;
        }
    }
}

static int by_mac(const struct ppc_export *x, uint16_t a, uint16_t b)
{
    return memcmp(dev_mac(x, a), dev_mac(x, b), 6) < 0;
}

/* The table's order: Ethernet the most bytes first, then by MAC; AIR the
 * access points, then the stations, each the most frames first, then by
 * address (the record's orders). */
static int by_table(const struct ppc_export *x, uint16_t a, uint16_t b)
{
    if (!x->v->air) {
        const struct ppc_net_host *ha = &x->v->net->hosts[a];
        const struct ppc_net_host *hb = &x->v->net->hosts[b];

        if (ha->bytes != hb->bytes) {
            return ha->bytes > hb->bytes;
        }
    } else {
        uint32_t fa;
        uint32_t fb;

        if ((a < PPC_AIR_BSS) != (b < PPC_AIR_BSS)) {
            return a < PPC_AIR_BSS;
        }
        fa = a < PPC_AIR_BSS ? x->v->airt->bss[a].frames : x->v->airt->sta[a - PPC_AIR_BSS].frames;
        fb = b < PPC_AIR_BSS ? x->v->airt->bss[b].frames : x->v->airt->sta[b - PPC_AIR_BSS].frames;
        if (fa != fb) {
            return fa > fb;
        }
    }
    return by_mac(x, a, b);
}

static void dev_build(struct ppc_export *x)
{
    const struct ppc_export_view *v = x->v;
    uint32_t i;

    x->ndev = 0;
    x->nap = 0;
    x->withheld = 0;
    if (!v->air && v->net) {
        for (i = 0; i < PPC_NET_HOSTS; i++) {
            if (v->net->hosts[i].used) {
                x->dev_sorted[x->ndev++] = (uint16_t)i;
            }
        }
    } else if (v->air && v->airt) {
        for (i = 0; i < v->airt->nbss && i < PPC_AIR_BSS; i++) {
            if (v->airt->bss[i].used) {
                x->dev_sorted[x->ndev++] = (uint16_t)i;
                x->nap++;
            }
        }
        for (i = 0; i < v->airt->nsta && i < PPC_AIR_STA; i++) {
            if (!v->airt->sta[i].used) {
                continue;
            }
            /* defence in depth (rule 24): an entry that is not a pseudonym
             * is withheld, never written */
            if (!ppc_air_is_pseudo(v->airt->sta[i].mac)) {
                x->withheld++;
                continue;
            }
            x->dev_sorted[x->ndev++] = (uint16_t)(PPC_AIR_BSS + i);
        }
    }
    sort_slots(x, x->dev_sorted, x->ndev, by_mac);
}

static void dev_mark(struct ppc_export *x, const uint8_t *m)
{
    uint32_t lo = 0;
    uint32_t hi = x->ndev;

    if (memcmp(m, zero16, 6) == 0) {
        return;
    }
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        int c = memcmp(dev_mac(x, x->dev_sorted[mid]), m, 6);

        if (c == 0) {
            x->dev_in[x->dev_sorted[mid]] = 1;
            /* AIR: an access point and a station never share an address,
             * but two equal entries would sit side by side */
            if (mid > 0 && memcmp(dev_mac(x, x->dev_sorted[mid - 1]), m, 6) == 0) {
                x->dev_in[x->dev_sorted[mid - 1]] = 1;
            }
            if (mid + 1 < x->ndev && memcmp(dev_mac(x, x->dev_sorted[mid + 1]), m, 6) == 0) {
                x->dev_in[x->dev_sorted[mid + 1]] = 1;
            }
            return;
        }
        if (c < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
}

/* One packet of the scope, for the tables. */
static void scan_record(struct ppc_export *x, const struct ppc_record *r)
{
    unsigned b;

    if (!x->v->air) {
        for (b = 0; b < PPC_SIGNAL_COUNT; b++) {
            if (ppc_sig_findings(r->signal) & (1u << b)) {
                x->sig_n[b]++;
                if (x->sig_nref[b] < PPC_EXPORT_SIG_REFS) {
                    x->sig_ref[b][x->sig_nref[b]++] = r->seq;
                }
            }
        }
    }
    if (x->all) {
        return;
    }
    if (x->v->flow && !x->v->air) {
        fset_add(x, ppc_flow_of(x->v->flow, r));
    }
    if (x->ndev) {
        dev_mark(x, r->smac);
        dev_mark(x, r->dmac);
    }
}

/* A page of the flows, in the table's order for this file: the CSV by
 * start, the report by bytes. */
static uint32_t flows_page(struct ppc_export *x, uint32_t off, unsigned sort)
{
    struct ppc_flow_query q;
    uint32_t total = 0;

    memset(&q, 0, sizeof(q));
    q.sort = (uint8_t)sort;
    q.offset = off;
    q.count = PPC_EXPORT_FLOW_PAGE;
    x->rowi = off;
    x->nrows = ppc_flow_list(x->v->flow, &q, x->rows, PPC_EXPORT_FLOW_PAGE, &total);
    return x->nrows;
}

static int tk_before(const struct ppc_export *x, uint16_t a, uint16_t b)
{
    return strcmp(x->tk[a].ip, x->tk[b].ip) < 0;
}

static void tk_mark(struct ppc_export *x, const char *ip)
{
    uint32_t lo = 0;
    uint32_t hi = x->ntk;

    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        int c = strcmp(x->tk[x->tk_sorted[mid]].ip, ip);

        if (c == 0) {
            x->tk_in[x->tk_sorted[mid]] = 1;
            return;
        }
        if (c < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
}

static int svc_before(const struct ppc_evt_flow_svc *a, const struct ppc_evt_flow_svc *b)
{
    if (a->bytes != b->bytes) {
        return a->bytes > b->bytes;
    }
    return a->service < b->service;
}

/* The talkers and services a table of this scope lists, the devices in the
 * table's order. */
static void prepare_tables(struct ppc_export *x)
{
    const struct ppc_export_view *v = x->v;
    uint32_t total = 0;
    uint32_t off;
    uint32_t i;

    sort_slots(x, x->dev_sorted, x->ndev, by_table);
    x->nnev = !v->air && v->net ? ppc_net_events(v->net, x->nevs, PPC_NET_EVENTS) : 0;
    x->npev = 0;
    if (!v->air && v->port) {
        struct ppc_evt_port_event pe;

        while (x->npev < PPC_PORT_EVENTS && ppc_port_event(v->port, x->npev, &pe) == 0) {
            x->npev++;
        }
    }
    x->ntk = 0;
    x->nsvc = 0;
    x->svc_bytes = 0;
    if (!v->flow || v->air) {
        return;
    }
    x->ntk = ppc_flow_talkers(v->flow, PPC_FS_BYTES, x->tk, PPC_FLOW_HOSTS, &total);
    if (x->all) {
        x->nsvc = ppc_flow_services(v->flow, x->svc, PPC_SVC_COUNT, &total);
        for (i = 0; i < x->nsvc; i++) {
            x->svc_bytes += x->svc[i].bytes;
        }
        return;
    }
    /* the flows the scope's packets belong to: their ends, their services */
    for (i = 0; i < x->ntk; i++) {
        x->tk_sorted[i] = (uint16_t)i;
    }
    sort_slots(x, x->tk_sorted, x->ntk, tk_before);
    memset(x->svc, 0, sizeof(x->svc));
    for (off = 0; flows_page(x, off, PPC_FS_BYTES) > 0; off += x->nrows) {
        for (i = 0; i < x->nrows; i++) {
            const struct ppc_evt_flow_row *r = &x->rows[i];

            if (!fset_has(x, r->id)) {
                continue;
            }
            tk_mark(x, r->a);
            tk_mark(x, r->b);
            if (r->service < PPC_SVC_COUNT) {
                struct ppc_evt_flow_svc *s = &x->svc[r->service];

                s->service = r->service;
                s->bytes += r->bytes_ab + r->bytes_ba;
                s->packets += r->pkts_ab + r->pkts_ba;
                s->flows++;
                x->svc_bytes += r->bytes_ab + r->bytes_ba;
            }
        }
        if (x->nrows < PPC_EXPORT_FLOW_PAGE) {
            break;
        }
    }
    x->nrows = 0;
    x->rowi = 0;
    for (i = 0; i < PPC_SVC_COUNT; i++) {
        if (x->svc[i].flows) {
            struct ppc_evt_flow_svc s = x->svc[i];
            uint32_t j = x->nsvc++;

            s.permille = (uint16_t)(x->svc_bytes ? s.bytes * 1000u / x->svc_bytes : 0);
            while (j > 0 && svc_before(&s, &x->svc[j - 1])) {
                x->svc[j] = x->svc[j - 1];
                j--;
            }
            x->svc[j] = s;
        }
    }
}

/* ---- marks ------------------------------------------------------------------------------- */

static void marks_held(struct ppc_export *x)
{
    uint32_t first = 0;
    uint32_t last = 0;
    uint32_t id;

    x->nmarks = 0;
    if (!x->v->ev || ppc_evid_ids(x->v->ev, &first, &last) == 0) {
        return;
    }
    for (id = first; id != 0 && id <= last && x->nmarks < PPC_EV_MARKS; id++) {
        const struct ppc_ev_mark *m = ppc_evid_get(x->v->ev, id);

        if (m) {
            x->mark_id[x->nmarks] = m->id;
            x->mark_ms[x->nmarks] = m->at_ms;
            x->mark_seq[x->nmarks] = 0;
            x->nmarks++;
        }
    }
}

/* The roles a packet plays in a FLOW scope's evidence, "" none. */
static const char *flow_roles(const struct ppc_export *x, uint32_t seq, char *b, size_t n)
{
    const struct ppc_evt_flow_detail *d = &x->fdet;
    size_t at = 0;

    b[0] = '\0';
    if (x->xs.scope != PPC_XS_FLOW || seq == 0) {
        return b;
    }
#define ROLE(cond, word)                                                                                               \
    if ((cond) && at < n) {                                                                                            \
        int k = snprintf(b + at, n - at, " \xc2\xb7 %s", word);                                                        \
        at += k > 0 ? (size_t)k : 0;                                                                                   \
    }
    ROLE(seq == d->first_seq, "FIRST PACKET")
    ROLE(seq == d->syn_seq, "SYN")
    ROLE(seq == d->synack_seq, "SYN-ACK")
    ROLE(seq == d->end_seq, "END")
    ROLE(seq == d->last_seq, "LAST PACKET")
#undef ROLE
    if (at >= n) {
        b[n - 1] = '\0';
    }
    return b;
}

/* Whether a written packet carries the evidence comment. */
static int evidence_of(const struct ppc_export *x, const struct ppc_record *r)
{
    char b[96];

    switch (x->ev_src) {
    case EV_NET:
    case EV_PORT:
    case EV_SIG:
        return 1; /* every packet of the scope is the finding's */
    default:
        return flow_roles(x, r->seq, b, sizeof(b))[0] != '\0';
    }
}

/* ---- counting ------------------------------------------------------------------------------ */

typedef int (*row_fn)(struct ppc_export *x, uint32_t i, int write);
static row_fn table_fn(unsigned table);
static uint32_t report_rows(struct ppc_export *x);

static uint32_t table_rows(struct ppc_export *x, row_fn f)
{
    uint32_t n = 0;
    uint32_t i;
    int rc;

    for (i = 0; (rc = f(x, i, 0)) >= 0; i++) {
        n += (uint32_t)rc;
    }
    return n;
}

/* An upper bound of a row's bytes, by table. */
static uint32_t row_bound(unsigned table)
{
    static const uint32_t b[PPC_XT_COUNT] = { 640, 384, 512, 768, 3072, 160, 640, 768 };

    return table < PPC_XT_COUNT ? b[table] : 4096u;
}

static uint32_t initial_gap(const struct ppc_export *x)
{
    const struct ppc_store *s = x->v->store;

    if (x->all) {
        return s->first_seq > 1 ? s->first_seq - 1u : 0; /* as SAVE: expired before the file */
    }
    return x->ev_src != EV_NONE ? x->cnt.expired : 0;
}

static void count_all(struct ppc_export *x)
{
    const struct ppc_export_view *v = x->v;
    const struct ppc_store *s = v->store;
    struct ppc_export_counts *c = &x->cnt;
    unsigned fmt = x->xs.format;
    int text = fmt >= PPC_XF_CSV;
    uint64_t lead_ns = (uint64_t)v->lead_ms * 1000000u;
    uint32_t k;
    uint32_t nk = recs(x);
    unsigned i;
    int gap;

    memset(c, 0, sizeof(*c));
    x->nobytes = 0;
    if (of_recording(x)) { /* nothing of the buffer is in it */
        c->rows = table_rows(x, table_fn(x->xs.table));
        c->bytes = TEXT_FIXED + (uint64_t)c->rows * row_bound(x->xs.table);
        return;
    }
    if (text) {
        dev_build(x);
    }
    if (fmt == PPC_XF_PCAPNG) {
        marks_held(x);
    }
    /* the named packets that are gone (a finding's), before the pass: the
     * first written packet says so */
    if (x->ev_src == EV_NET || x->ev_src == EV_PORT) {
        for (i = 0; i < x->nnamed; i++) {
            c->expired += ppc_store_get(s, x->named[i]) == NULL;
        }
    }
    gap = x->all ? s->first_seq > 1 : c->expired > 0;
    c->bytes = fmt == PPC_XF_PCAPNG ? NG_FIXED : fmt == PPC_XF_PCAP ? PPC_PCAP_HEADER_LEN : 0;
    for (k = 0; k < nk; k++) {
        const struct ppc_record *r = rec_at(x, k);

        if (!r || !in_scope(x, r)) {
            continue;
        }
        c->packets++;
        if (text) {
            scan_record(x, r);
        }
        if (!whole(x, r)) {
            c->summary_only++;
            x->nobytes += r->cap_len == 0;
            gap = 1;
            continue;
        }
        c->whole++;
        if (fmt == PPC_XF_PCAP) {
            c->bytes += PPC_PCAP_RECORD_HEADER_LEN + r->cap_len;
        } else if (fmt == PPC_XF_PCAPNG) {
            c->bytes += NG_PACKET + r->cap_len + 3u + bits6(r->signal) * NG_FINDING + (gap ? 2u * NG_GAP : 0u) +
                        (evidence_of(x, r) ? NG_EVID : 0u);
            gap = 0;
            /* a mark is said on the first written packet at or after it */
            for (i = 0; i < x->nmarks; i++) {
                if (x->mark_seq[i] == 0 && lead_ns + r->rel_ns >= (uint64_t)x->mark_ms[i] * 1000000u) {
                    x->mark_seq[i] = r->seq;
                }
            }
        }
    }
    if (x->ev_src == EV_SIG) {
        uint32_t all = v->st->signals[x->sig_bit];

        c->expired = all > c->packets ? all - c->packets : 0;
    }
    if (!text) {
        return;
    }
    prepare_tables(x);
    if (fmt == PPC_XF_CSV) {
        c->rows = table_rows(x, table_fn(x->xs.table));
        c->bytes = TEXT_FIXED + (uint64_t)c->rows * row_bound(x->xs.table);
    } else {
        c->rows = report_rows(x);
        c->bytes = REPORT_FIXED + (uint64_t)c->rows * 8192u;
    }
}

/* ---- what the capture kept and left out, in SAVE's sentences ------------------------------- */

#define LINE(...)                                                                                                      \
    do {                                                                                                               \
        if (n < max) {                                                                                                 \
            snprintf(l[n++], CLINE, __VA_ARGS__);                                                                      \
        }                                                                                                              \
    } while (0)

static const char *const cfilter_texts[PPC_CFILTER_COUNT] = { "EVERYTHING", "IP AND ARP", "DNS AND DHCP",
                                                              "NOT MY SSH (SSH to and from this device left out)" };

/* How the capture was made (audit 2026-12-17, H2). A reopened capture or a
 * recording opened again is described by its record or journal (v->orig),
 * never by the replay that read it: its mode, its source, its filter, its
 * times and its losses. What the record does not give is "not known". The
 * naming rules follow the same level (level_full()). */
#define XD_UNKNOWN 0xffu
struct xdesc {
    unsigned keep;          /* enum ppc_keep or XD_UNKNOWN */
    unsigned cfilter;       /* enum ppc_cfilter or XD_UNKNOWN */
    unsigned live;          /* 0, 1 or XD_UNKNOWN */
    unsigned promisc;       /* 0, 1 or XD_UNKNOWN */
    unsigned losses_known;  /* 0, 1 or XD_UNKNOWN */
    const char *iface;
    uint64_t start_s, stop_s; /* 0: not known, or the clock was not set */
    int have_dur;
    uint64_t dur_ms;
    int have_counts;
    uint64_t seen, kdrop, ifdrop, shed, held;
    int reopened;           /* the description is a record's, not this replay's */
    int known;              /* the record or journal was read */
};

static void desc_of(const struct ppc_export_view *v, struct xdesc *d)
{
    const struct ppc_export_orig *o = v->reopened ? v->orig : NULL;

    memset(d, 0, sizeof(*d));
    if (!v->reopened) {
        d->keep = v->keep;
        d->cfilter = v->cfilter < PPC_CFILTER_COUNT ? v->cfilter : XD_UNKNOWN;
        d->live = v->live ? 1u : 0u;
        d->promisc = v->promisc ? 1u : 0u;
        d->losses_known = v->losses_known ? 1u : 0u;
        d->iface = v->iface;
        d->start_s = v->start_wall_s;
        d->stop_s = v->stop_wall_s;
        d->have_dur = 1;
        d->dur_ms = v->duration_ms;
        d->have_counts = 1;
        d->seen = v->st->seen;
        d->kdrop = v->st->kdrop;
        d->ifdrop = v->st->ifdrop;
        d->shed = v->st->shed;
        d->held = v->st->held;
        d->known = 1;
        return;
    }
    d->reopened = 1;
    d->keep = d->cfilter = d->live = d->promisc = d->losses_known = XD_UNKNOWN;
    d->iface = "";
    if (!o || !o->known) {
        return;
    }
    d->known = 1;
    d->keep = o->keep == PPC_KEEP_FULL || o->keep == PPC_KEEP_HEADERS ? o->keep : XD_UNKNOWN;
    d->cfilter = o->cfilter < PPC_CFILTER_COUNT ? o->cfilter : XD_UNKNOWN;
    d->live = o->live <= 1 ? o->live : XD_UNKNOWN;
    d->promisc = o->promisc <= 1 ? o->promisc : XD_UNKNOWN;
    d->losses_known = o->losses_known <= 1 ? o->losses_known : XD_UNKNOWN;
    d->iface = o->iface;
    d->start_s = o->start_wall_s;
    d->stop_s = o->stop_wall_s;
    d->have_dur = o->have_duration;
    d->dur_ms = o->duration_ms;
    d->have_counts = o->have_counts;
    d->seen = o->frames_seen;
    d->kdrop = o->kernel_dropped;
    d->ifdrop = o->interface_dropped;
    d->shed = o->counted_only;
    d->held = o->held;
}

/* The capture's limits: the mode, the source, where losses are counted and
 * where not (R3), what was counted and not stored, HOLD, what left the
 * buffer, the capture filter. packets: the sentences of a packet file. */
static unsigned limit_lines(const struct ppc_export *x, char (*l)[CLINE], unsigned max, int packets)
{
    const struct ppc_export_view *v = x->v;
    uint32_t left = v->store->first_seq > 1 ? v->store->first_seq - 1u : 0;
    unsigned n = 0;
    struct xdesc d;
    char a[48];
    char b[48];

    desc_of(v, &d);
    if (d.keep == PPC_KEEP_FULL) {
        LINE("FULL: every byte captured of each frame, payload included");
    } else if (d.keep == PPC_KEEP_HEADERS) {
        LINE("HEADERS: headers and network plumbing only, no payload");
    } else {
        LINE("mode not known: no readable record says it; written as under HEADERS: no payload");
    }
    if (v->air && !level_full(v)) {
        LINE("AIR: each network name is replaced by the session's pseudonym of it");
    }
    if (d.reopened) {
        LINE("%s: these packets are read from what was saved, with the times they were captured at",
             v->orig && v->orig->recording ? "a recording opened again" : "a saved capture reopened");
        if (!d.known) {
            LINE("how it was captured is not known: no readable record is beside it");
        }
    }
    if (d.live == 0) {
        LINE("a replayed or generated source, not an interface; %s", v->air ? "802.11 with radiotap" : "Ethernet");
        LINE("a replay: no loss is counted");
    } else if (d.live == 1) {
        if (d.reopened) {
            LINE("interface %s when it was captured, %s", plain(d.iface, 15) ? d.iface : "-",
                 v->air ? "AIR: 802.11 monitor with radiotap" : "Ethernet frames");
        } else {
            LINE("interface %s, %s", plain(d.iface, 15) ? d.iface : "-",
                 v->air        ? "AIR: 802.11 monitor with radiotap"
                 : v->wireless ? "Wi-Fi in managed mode"
                               : "Ethernet");
        }
        LINE("losses are counted at the capture socket only");
        LINE("losses before the socket are not counted: %s%sNIC, driver, bus", v->air || v->wireless ? "radio, " : "",
             d.promisc == 1 ? "mirror source, " : "");
        if (d.losses_known == 0) {
            LINE("the last reading of the loss counters failed: losses are not known");
        } else if (d.losses_known == XD_UNKNOWN) {
            LINE("whether the loss counters could be read is not known");
        }
        if (d.reopened && d.have_counts) {
            LINE("its record counted %llu %s lost at the capture socket (%llu by the kernel, %llu by the interface)",
                 (unsigned long long)(d.kdrop + d.ifdrop), d.kdrop + d.ifdrop == 1 ? "frame" : "frames",
                 (unsigned long long)d.kdrop, (unsigned long long)d.ifdrop);
        }
    } else {
        LINE("the source it was captured from is not known, nor its losses");
    }
    if (d.have_counts) {
        LINE("%llu %s counted but not stored: the capture fell behind", (unsigned long long)d.shed,
             d.shed == 1 ? "frame was" : "frames were");
        if (d.held > 0) {
            LINE("HOLD: %llu %s counted, not stored", (unsigned long long)d.held, d.held == 1 ? "frame was" : "frames were");
        }
    } else {
        LINE("frames counted but not stored, or held, when it was captured: not known");
    }
    if (d.start_s && d.stop_s) {
        LINE("captured from %s to %s", iso(d.start_s * NS, 0, a, sizeof(a)), iso(d.stop_s * NS, 0, b, sizeof(b)));
    } else if (d.known) {
        LINE("when it was captured: %s", d.reopened ? "not known (the clock was not set, or the record does not say)"
                                                     : "the clock was not set; times are since the first packet");
    } else {
        LINE("when it was captured: not known");
    }
    if (d.reopened) {
        LINE("reopened %s", v->opened_wall_s ? iso(v->opened_wall_s * NS, 0, a, sizeof(a)) : "while the clock was not set");
    }
    LINE("exported %s", v->export_wall_s ? iso(v->export_wall_s * NS, 0, a, sizeof(a)) : "while the clock was not set");
    if (packets) {
        LINE("%u %s of this capture left the buffer before this file was written: not in it", (unsigned)left,
             left == 1 ? "packet" : "packets");
    } else {
        LINE("%u %s of this capture left the buffer before this file was written: only the tables' counts remain of "
             "%s",
             (unsigned)left, left == 1 ? "packet" : "packets", left == 1 ? "it" : "them");
    }
    if (!x->all && x->ev_src == EV_NONE && left > 0) {
        LINE("the scope was not checked against the packets that left the buffer: some of them may have been in it");
    }
    if (x->ev_src != EV_NONE && x->cnt.expired > 0) {
        LINE("%u %s this finding names left the buffer: %s", (unsigned)x->cnt.expired,
             x->cnt.expired == 1 ? "packet" : "packets", packets ? "not in this file" : "named here, nothing more");
    }
    if (x->cnt.summary_only > x->nobytes) {
        uint32_t k = x->cnt.summary_only - x->nobytes;

        LINE("%u %s of the scope had %s bytes leave the buffer (summary only): %s", (unsigned)k,
             k == 1 ? "packet" : "packets", k == 1 ? "its" : "their", packets ? "not in this file" : "counted here");
    }
    if (x->nobytes > 0) {
        LINE("%u %s no bytes stored: %s", (unsigned)x->nobytes, x->nobytes == 1 ? "packet had" : "packets had",
             packets ? "not in this file" : "counted here");
    }
    LINE("capture filter: %s", d.cfilter < PPC_CFILTER_COUNT ? cfilter_texts[d.cfilter] : "not known");
    return n;
}

static const char *source_of(const struct ppc_export *x, char *b, size_t n)
{
    if (x->v->source && plain(x->v->source, 63)) {
        snprintf(b, n, "EXPORT of %s%s", x->v->source, x->v->reopened ? " (reopened)" : "");
    } else {
        snprintf(b, n, "EXPORT of a capture that was not saved");
    }
    return b;
}

/* ---- pcapng and pcap ------------------------------------------------------------------------ */

static void ng_put(struct ppc_export *x, int len)
{
    if (len < 0) {
        failed(x, EINVAL);
        return;
    }
    put(x, x->blk, (size_t)len);
}

static void ng_head(struct ppc_export *x)
{
    static char lines[SHB_LINES][CLINE];
    static char lim[SHB_LINES][CLINE];
    const struct ppc_export_view *v = x->v;
    const char *lp[SHB_LINES];
    char os[64];
    char appl[80];
    char fexpr[160];
    char t[24];
    struct ppc_pcapng_section s;
    struct ppc_pcapng_iface ifc;
    struct xdesc d;
    char src[96];
    unsigned n = 0;
    unsigned k;
    unsigned i;

    snprintf(lines[n++], CLINE, "PacketShark: %s", source_of(x, src, sizeof(src)));
    snprintf(lines[n++], CLINE, "PacketShark: scope: %s", x->words);
    if (x->chips[0]) {
        snprintf(lines[n++], CLINE, "PacketShark: filter: %s", x->chips);
        if (x->canon[0]) {
            snprintf(lines[n++], CLINE, "PacketShark: filter, and the expression: %s", x->canon);
        }
    } else if (x->canon[0]) {
        snprintf(lines[n++], CLINE, "PacketShark: filter: %s", x->canon);
    } else {
        snprintf(lines[n++], CLINE, "PacketShark: filter: none%s",
                 x->nnamed ? ": the packets the finding's evidence names" : "");
    }
    k = limit_lines(x, lim, SHB_LINES, 1);
    for (i = 0; i < k && n < SHB_LINES; i++) {
        snprintf(lines[n++], CLINE, "PacketShark: %s", lim[i]);
    }
    if (n < SHB_LINES) {
        snprintf(lines[n++], CLINE,
                 "PacketShark: privacy: no comment holds text taken from a packet; no name resolution block is "
                 "written");
    }
    for (i = 0; i < x->nmarks && n < SHB_LINES; i++) {
        if (x->mark_seq[i] == 0) {
            snprintf(lines[n++], CLINE, "PacketShark: MARK %u \xc2\xb7 %s into the capture: after the last packet in "
                                        "this file",
                     (unsigned)x->mark_id[i], elapsed(x->mark_ms[i], t, sizeof(t)));
        }
    }
    for (i = 0; i < n; i++) {
        lp[i] = lines[i];
    }
    snprintf(os, sizeof(os), "Doors %s", v->version && plain(v->version, 31) ? v->version : "unknown");
    snprintf(appl, sizeof(appl), "PacketShark %s (protocol %d)", v->version && plain(v->version, 31) ? v->version : "",
             PPC_PROTO_VERSION);
    memset(&s, 0, sizeof(s));
    s.os = os;
    s.appl = appl;
    s.comments = lp;
    s.ncomments = n;
    ng_put(x, ppc_pcapng_section(x->blk, sizeof(x->blk), &s));
    memset(&ifc, 0, sizeof(ifc));
    ifc.linktype = (uint16_t)(v->air ? PPC_PCAP_LINKTYPE_RADIOTAP : PPC_PCAP_LINKTYPE_ETHERNET);
    ifc.snaplen = SNAPLEN;
    desc_of(v, &d);
    ifc.name = d.live == 1 && plain(d.iface, 15) ? d.iface : NULL;
    ifc.description = d.keep == PPC_KEEP_FULL ? "FULL" : d.keep == PPC_KEEP_HEADERS ? "HEADERS" : "MODE NOT KNOWN";
    /* the capture filter's expression when it is the one the source applied
     * (NOT MY SSH's named the address at START: the section names it) */
    if (d.cfilter == PPC_CFILTER_IP || d.cfilter == PPC_CFILTER_NAMES) {
        ifc.filter = ppc_cfilter_expr((enum ppc_cfilter)d.cfilter, NULL, fexpr, sizeof(fexpr));
    }
    ng_put(x, ppc_pcapng_iface(x->blk, sizeof(x->blk), &ifc));
}

static void ng_packet(struct ppc_export *x, const struct ppc_record *r, uint32_t len)
{
    static char cl[PKT_LINES][CLINE];
    const char *cp[PKT_LINES];
    const char *p = "PacketShark: ";
    const struct ppc_export_view *v = x->v;
    uint64_t ts = v->tb ? ppc_timebase_wall(v->tb, r->rel_ns) : r->rel_ns;
    int scoped = !x->all;
    unsigned nc = 0;
    unsigned i;

    if (x->gap) {
        snprintf(cl[nc++], CLINE, "%s%u %s%s not in this file: %s the buffer", p, (unsigned)x->gap,
                 x->gap == 1 ? "packet " : "packets ", scoped ? (x->gap == 1 ? "of the scope before this one is"
                                                                                : "of the scope before this one are")
                                                              : (x->gap == 1 ? "before this one is" : "before this one are"),
                 x->gap == 1 ? "it left" : "they left");
    }
    if (x->gap_empty) {
        snprintf(cl[nc++], CLINE, "%s%u %s not in this file: no bytes of %s stored", p, (unsigned)x->gap_empty,
                 x->gap_empty == 1 ? "packet before this one is" : "packets before this one are",
                 x->gap_empty == 1 ? "it were" : "them were");
    }
    for (i = 0; i < x->nmarks; i++) {
        char t[24];

        if (x->mark_seq[i] == r->seq) {
            snprintf(cl[nc++], CLINE, "%sMARK %u \xc2\xb7 %s into the capture", p, (unsigned)x->mark_id[i],
                     elapsed(x->mark_ms[i], t, sizeof(t)));
        }
    }
    if (!v->air && !(r->flags & PPC_F_AIR)) {
        /* AIR names no finding (ADR-016 amendment 4, rule 29) */
        for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
            if (ppc_sig_findings(r->signal) & (1u << i)) {
                snprintf(cl[nc++], CLINE, "%s%s", p, ppc_signal_name(i));
            }
        }
    }
    if (x->ev_src == EV_NET || x->ev_src == EV_SIG || (x->ev_src == EV_PORT && r->seq == x->named[0])) {
        snprintf(cl[nc++], CLINE, "%s%s", p, x->evid);
    } else if (x->ev_src == EV_PORT) {
        snprintf(cl[nc++], CLINE, "%s%s \xc2\xb7 THE EARLIER PACKET IT IS WEIGHED AGAINST", p, x->evid);
    } else if (x->xs.scope == PPC_XS_FLOW) {
        char roles[96];

        if (flow_roles(x, r->seq, roles, sizeof(roles))[0]) {
            snprintf(cl[nc++], CLINE, "%s%s%s", p, x->evid, roles);
        }
    }
    for (i = 0; i < nc; i++) {
        cp[i] = cl[i];
    }
    ng_put(x, ppc_pcapng_packet(x->blk, sizeof(x->blk), ts, x->pkt, len, r->wire_len, ppc_pcapng_dir_of(r->flags), cp,
                                nc));
    x->gap = 0;
    x->gap_empty = 0;
    x->last_ns = ts;
}

/* The Interface Statistics at the end, as SAVE writes them, with the
 * packets in this file. */
static void ng_end(struct ppc_export *x)
{
    const struct ppc_export_view *v = x->v;
    struct ppc_pcapng_stats st;
    struct xdesc d;
    int clock;

    desc_of(v, &d);
    clock = d.start_s != 0 && d.stop_s != 0;
    memset(&st, 0, sizeof(st));
    st.start_ns = clock ? d.start_s * NS : 0;
    st.end_ns = clock ? d.stop_s * NS : 0;
    /* a reopened capture: what its interface gave when it was captured,
     * when the record says; otherwise left out, never the replay's count */
    st.ifrecv = d.have_counts ? d.seen : 0;
    st.have_ifrecv = d.have_counts;
    if (d.live == 1 && d.losses_known == 1 && d.have_counts) {
        st.ifdrop = d.ifdrop;
        st.osdrop = d.kdrop;
        st.have_ifdrop = 1;
        st.have_osdrop = 1;
    }
    st.usrdeliv = x->done;
    st.have_usrdeliv = 1;
    ng_put(x, ppc_pcapng_stats(x->blk, sizeof(x->blk), st.end_ns ? st.end_ns : x->last_ns, &st));
}

static int body_packets(struct ppc_export *x, uint32_t budget)
{
    const struct ppc_export_view *v = x->v;
    uint32_t n = 0;

    while (x->next < x->last && n < budget && !x->err) {
        const struct ppc_record *r = rec_at(x, x->next++);
        uint32_t len;

        n++;
        if (!r || !in_scope(x, r)) {
            continue;
        }
        if (r->cap_len == 0) {
            x->gap_empty++; /* not in the file: the next written packet says so */
            continue;
        }
        len = take_bytes(x, r);
        if (len == 0) {
            x->gap++; /* its bytes left the buffer */
            continue;
        }
        if (v->air && v->airt && air_pseudonymise(v)) {
            /* a HEADERS file keeps no network name: each becomes the
             * session's pseudonym of it (rule 26), as SAVE writes it */
            ppc_air_export(v->airt, x->pkt, len);
        }
        if (x->xs.format == PPC_XF_PCAPNG) {
            ng_packet(x, r, len);
        } else {
            uint64_t ts = v->tb ? ppc_timebase_wall(v->tb, r->rel_ns) : r->rel_ns;

            if (flush(x) != 0) {
                break;
            }
            if (ppc_pcap_write_record(x->out.fd, ts, x->pkt, len, r->wire_len) != 0) {
                failed(x, errno);
                break;
            }
            x->out.bytes += PPC_PCAP_RECORD_HEADER_LEN + len;
        }
        if (!x->err) {
            x->done++;
        }
    }
    return x->next < x->last;
}

/* ---- the tables ------------------------------------------------------------------------------- */

static const char *l4_word(uint8_t l4, char *b, size_t n)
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
        snprintf(b, n, "IP %u", (unsigned)l4);
        return b;
    }
}

static const char *end_text(const char *ip, uint16_t port, int ports, char *b, size_t n)
{
    const char *a = addr(ip);

    if (!a[0]) {
        b[0] = '\0';
    } else if (!ports) {
        snprintf(b, n, "%s", a);
    } else {
        snprintf(b, n, strchr(a, ':') ? "[%s]:%u" : "%s:%u", a, (unsigned)port);
    }
    return b;
}

static void flow_cells(struct ppc_export *x, const struct ppc_evt_flow_row *row)
{
    static const char *const tcp_word[PPC_FT_COUNT] = { "",       "SYN SENT", "SYN ANSWERED", "OPEN",
                                                        "CLOSING", "CLOSED",   "RESET" };
    struct ppc_evt_flow_detail d;
    const struct ppc_evt_flow_row *r;
    char a[64];
    char b[64];
    char w[16];
    char flags[96] = "";
    int ports;
    int ended;
    unsigned svck;
    unsigned initk;
    unsigned endk;

    memset(&d, 0, sizeof(d));
    if (ppc_flow_get(x->v->flow, row->id, &d, NULL, NULL) != 0) {
        d.row = *row; /* its row alone, no evidence */
    }
    r = &d.row;
    ports = r->l4 == 6 || r->l4 == 17;
    ended = (r->flags & PPC_FF_ENDED) != 0;
    svck = r->service == PPC_SVC_ICMP || r->service == PPC_SVC_ICMP6 || r->service == PPC_SVC_OTHER_IP ? K_SEEN : K_INF;
    initk = (r->flags & PPC_FF_INIT_SEEN) ? K_SEEN : d.init_reason ? K_INF : K_NONE;
    endk = !ended ? K_NONE : (r->tcp == PPC_FT_CLOSED || r->tcp == PPC_FT_RESET) ? K_SEEN : K_INF;
    snprintf(flags, sizeof(flags), "%s%s%s%s%s%s", (r->flags & PPC_FF_OWN) ? "THIS DEVICE;" : "",
             (r->flags & PPC_FF_GROUP) ? "GROUP;" : "", (r->flags & PPC_FF_MIDSTREAM) ? "MIDSTREAM;" : "",
             (r->flags & PPC_FF_PARTIAL) ? "PARTIAL;" : "", (r->flags & PPC_FF_RETRANS) ? "RETRANSMISSIONS;" : "",
             (r->flags & PPC_FF_RESET) ? "RESET;" : "");
    if (flags[0]) {
        flags[strlen(flags) - 1] = '\0';
    }
    row_begin(x);
    celln(x, r->id);
    cellk(x, K_SEEN);
    if (x->html) {
        cell(x, end_text(r->a, r->a_port, ports, a, sizeof(a)));
        cell(x, end_text(r->b, r->b_port, ports, b, sizeof(b)));
        cell(x, l4_word(r->l4, w, sizeof(w)));
        cell(x, ppc_flow_service_word(r->service));
        cellk(x, svck);
        cellk(x, initk);
        celln(x, r->bytes_ab);
        celln(x, r->bytes_ba);
        celln(x, (uint64_t)r->pkts_ab + r->pkts_ba);
        cell_time(x, r->first_us * 1000u, 1);
        cell_time(x, r->last_us * 1000u, 1);
        cell(x, ended ? "ENDED" : "ACTIVE");
        cellk(x, endk);
        {
            char ev[96];
            size_t at = 0;
            int k;

            ev[0] = '\0';
            if (d.first_seq) {
                k = snprintf(ev + at, sizeof(ev) - at, "first %u", (unsigned)d.first_seq);
                at += k > 0 ? (size_t)k : 0;
            }
            if (d.syn_seq && at < sizeof(ev)) {
                k = snprintf(ev + at, sizeof(ev) - at, "%sSYN %u", at ? ", " : "", (unsigned)d.syn_seq);
                at += k > 0 ? (size_t)k : 0;
            }
            if (d.end_seq && at < sizeof(ev)) {
                k = snprintf(ev + at, sizeof(ev) - at, "%send %u", at ? ", " : "", (unsigned)d.end_seq);
                at += k > 0 ? (size_t)k : 0;
            }
            if (d.last_seq && at < sizeof(ev)) {
                snprintf(ev + at, sizeof(ev) - at, "%slast %u", at ? ", " : "", (unsigned)d.last_seq);
            }
            cell(x, ev);
        }
        row_end(x);
        return;
    }
    cell(x, l4_word(r->l4, w, sizeof(w)));
    celln(x, r->ipv6 ? 6 : 4);
    cell(x, addr(r->a));
    if (ports) {
        celln(x, r->a_port);
    } else {
        cell(x, "");
    }
    cell(x, addr(r->b));
    if (ports) {
        celln(x, r->b_port);
    } else {
        cell(x, "");
    }
    cell(x, ppc_flow_service_word(r->service));
    cellk(x, svck);
    cellk(x, initk);
    celln(x, r->bytes_ab);
    celln(x, r->bytes_ba);
    celln(x, r->pkts_ab);
    celln(x, r->pkts_ba);
    cell_time(x, r->first_us * 1000u, 1);
    cell_time(x, r->last_us * 1000u, 1);
    cell(x, ended ? "ENDED" : "ACTIVE");
    cellk(x, endk);
    cell(x, r->l4 == 6 && r->tcp < PPC_FT_COUNT ? tcp_word[r->tcp] : "");
    cell(x, flags);
    celln(x, r->retrans);
    celln(x, r->resets);
    if (d.handshake_us) {
        celln(x, d.handshake_us);
    } else {
        cell(x, "");
    }
#define SEQCELL(s)                                                                                                     \
    if (s) {                                                                                                           \
        celln(x, s);                                                                                                   \
    } else {                                                                                                           \
        cell(x, "");                                                                                                   \
    }
    SEQCELL(d.first_seq)
    SEQCELL(d.syn_seq)
    SEQCELL(d.end_seq)
    SEQCELL(d.last_seq)
    row_end(x);
}

static const char *const flow_cols[] = { "flow_id",       "kind",          "protocol",       "ip_version",
                                         "a",             "a_port",        "b",              "b_port",
                                         "service",       "service_kind",  "initiator_kind", "bytes_ab",
                                         "bytes_ba",      "packets_ab",    "packets_ba",     "first_t_s",
                                         "first_utc",     "last_t_s",      "last_utc",       "state",
                                         "state_kind",    "tcp_state",     "flags",          "retransmissions",
                                         "resets",        "handshake_us",  "evidence_first", "evidence_syn",
                                         "evidence_end",  "evidence_last" };
static const char *const flow_hcols[] = { "Flow",   "Kind",      "A",          "B",     "Protocol",
                                          "Service", "Service kind", "Began",   "Bytes A to B", "Bytes B to A",
                                          "Packets", "First (s)", "Last (s)",  "State", "State kind",
                                          "Evidence (packets)" };

static int row_flow(struct ppc_export *x, uint32_t i, int write)
{
    const struct ppc_evt_flow_row *r;

    if (!x->v->flow || x->v->air) {
        return -1;
    }
    if (i < x->rowi || i >= x->rowi + x->nrows) {
        if (flows_page(x, i, x->html ? PPC_FS_BYTES : PPC_FS_START) == 0) {
            return -1;
        }
    }
    r = &x->rows[i - x->rowi];
    if (!x->all && !fset_has(x, r->id) && !(x->xs.scope == PPC_XS_FLOW && r->id == x->xs.id)) {
        return 0;
    }
    if (write) {
        flow_cells(x, r);
    }
    return 1;
}

static const char *const tk_cols[] = { "address",     "kind",      "this_device", "group",    "bytes_out",
                                       "bytes_in",    "packets_out", "packets_in", "flows",    "peers",
                                       "first_t_s",   "first_utc", "last_t_s",    "last_utc" };
static const char *const tk_hcols[] = { "Address", "Kind",  "This device", "Group",    "Bytes out", "Bytes in",
                                        "Packets out", "Packets in", "Flows", "Peers", "First (s)", "Last (s)" };

static int row_talker(struct ppc_export *x, uint32_t i, int write)
{
    const struct ppc_evt_flow_talker *t;

    if (i >= x->ntk) {
        return -1;
    }
    t = &x->tk[i];
    if (!x->all && !x->tk_in[i]) {
        return 0;
    }
    if (!write) {
        return 1;
    }
    /* the address alone: never the name a DNS answer gave it */
    row_begin(x);
    cell(x, addr(t->ip));
    cellk(x, K_SEEN);
    cell(x, (t->flags & PPC_FTK_OWN) ? "YES" : "");
    cell(x, (t->flags & PPC_FTK_GROUP) ? "YES" : "");
    celln(x, t->bytes_out);
    celln(x, t->bytes_in);
    celln(x, t->pkts_out);
    celln(x, t->pkts_in);
    celln(x, t->flows);
    celln(x, t->peers);
    cell_time(x, t->first_us * 1000u, 1);
    cell_time(x, t->last_us * 1000u, 1);
    row_end(x);
    return 1;
}

static const char *const dev_cols[] = { "mac",       "kind",     "ipv4",     "ipv4_kind", "roles",    "frames",
                                        "bytes",     "first_t_s", "first_utc", "last_t_s", "last_utc" };
static const char *const dev_hcols[] = { "MAC", "Kind", "IPv4", "IPv4 kind", "Roles", "Frames", "Bytes", "First (s)",
                                         "Last (s)" };
static const char *const air_cols[] = { "type",       "address",  "kind",      "network",   "network_form",
                                        "network_kind", "security", "channel",  "access_point", "frames",
                                        "bytes",      "first_t_s", "first_utc", "last_t_s",  "last_utc" };
static const char *const air_hcols[] = { "Type",     "Address", "Kind",          "Network", "Network form",
                                         "Network kind", "Security", "Channel", "Access point", "Frames",
                                         "Bytes",    "First (s)", "Last (s)" };

static void host_cells(struct ppc_export *x, const struct ppc_net_host *h)
{
    char m[24];
    char ip[24];
    char roles[96];

    /* never its DHCP host name: a device is its addresses (rule 33) */
    snprintf(roles, sizeof(roles), "%s%s%s", (h->flags & PPC_NH_SELF) ? "THIS DEVICE (SEEN); " : "",
             (h->flags & PPC_NH_DHCP) ? "DHCP SERVER (SEEN); " : "",
             (h->flags & PPC_NH_ROUTER) ? "ROUTER (ADVERTISED BY DHCP); " : "");
    if (roles[0]) {
        roles[strlen(roles) - 2] = '\0';
    }
    row_begin(x);
    cell(x, macs(h->mac, m, sizeof(m)));
    cellk(x, K_SEEN);
    cell(x, (h->flags & PPC_NH_IP) ? ip4s(h->ip, ip, sizeof(ip)) : "");
    cellk(x, (h->flags & PPC_NH_IP) ? K_ADV : K_NONE);
    cell(x, roles);
    celln(x, h->pkts);
    celln(x, h->bytes);
    cell_time(x, h->first_ns, 1);
    cell_time(x, h->last_ns, 1);
    row_end(x);
}

static void ap_cells(struct ppc_export *x, const struct ppc_air_bss *b)
{
    char m[24];
    char name[PPC_AIR_SSID + 1];
    const char *form = "HIDDEN";

    name[0] = '\0';
    /* the network's name as the capture file has it: the session's
     * pseudonym under HEADERS (rule 26), the name under FULL (amendment 5,
     * rule 33) */
    if (!b->hidden && b->ssid_len > 0 && b->ssid_len <= PPC_AIR_SSID) {
        if (air_pseudonymise(x->v)) {
            ppc_air_ssid_pseudonym(x->v->airt->key, (const uint8_t *)b->ssid, b->ssid_len, (uint8_t *)name);
            name[b->ssid_len] = '\0';
            form = "PSEUDONYM";
        } else {
            snprintf(name, sizeof(name), "%s", b->ssid);
            form = level_full(x->v) ? "NAME" : "PSEUDONYM";
        }
    }
    row_begin(x);
    cell(x, "ACCESS POINT");
    cell(x, macs(b->bssid, m, sizeof(m)));
    cellk(x, K_SEEN);
    cell(x, name);
    cell(x, form);
    cellk(x, K_ADV);
    cell(x, ppc_air_sec_name(b->sec));
    celln(x, b->chan);
    cell(x, "");
    celln(x, b->frames);
    cell(x, "");
    cell_time(x, b->first_us * 1000u, 1);
    cell_time(x, b->last_us * 1000u, 1);
    row_end(x);
}

static void sta_cells(struct ppc_export *x, const struct ppc_air_sta *s)
{
    char m[24];
    char ap[24];

    row_begin(x);
    cell(x, "STATION");
    cell(x, macs(s->mac, m, sizeof(m))); /* its pseudonym (rule 24) */
    cellk(x, K_SEEN);
    cell(x, "");
    cell(x, "");
    cellk(x, K_NONE);
    cell(x, "");
    celln(x, ppc_air_freq_chan(s->freq));
    cell(x, s->has_bssid ? macs(s->bssid, ap, sizeof(ap)) : "");
    celln(x, s->frames);
    celln(x, s->bytes);
    cell_time(x, s->first_us * 1000u, 1);
    cell_time(x, s->last_us * 1000u, 1);
    row_end(x);
}

static int row_dev(struct ppc_export *x, uint32_t i, int write)
{
    uint16_t slot;

    if (i >= x->ndev) {
        return -1;
    }
    slot = x->dev_sorted[i];
    if (!x->all && !x->dev_in[slot]) {
        return 0;
    }
    if (!write) {
        return 1;
    }
    if (!x->v->air) {
        host_cells(x, &x->v->net->hosts[slot]);
    } else if (slot < PPC_AIR_BSS) {
        ap_cells(x, &x->v->airt->bss[slot]);
    } else {
        sta_cells(x, &x->v->airt->sta[slot - PPC_AIR_BSS]);
    }
    return 1;
}

/* A PORT event's a and b: addresses as they are; a neighbour's port id,
 * chassis or name (the neighbour events) only where rule 44 lets its names
 * be written, else "withheld" (ppc_port_event_names, as the session record
 * writes them). */
static void port_event_ab(const struct ppc_export *x, const struct ppc_evt_port_event *e, const char **a, const char **b)
{
    (void)ppc_port_event_names(x->v->port, level_full(x->v), e, a, b);
}

static const char *port_event_detail(const struct ppc_evt_port_event *e, char *b, size_t n)
{
    b[0] = '\0';
    switch (e->kind) {
    case PPC_PK_RA_CONFLICT:
        snprintf(b, n, "%s", e->v1 == 2 ? "THEY DISAGREE ON A PREFIX" : e->v1 == 3 ? "THEY ADVERTISE DIFFERENT MTUS"
                                                                                  : "THEY ADVERTISE DIFFERENT M AND O FLAGS");
        break;
    case PPC_PK_VLAN_MISMATCH:
        snprintf(b, n, "LLDP VLAN %u; CDP VLAN %u", (unsigned)e->v1, (unsigned)e->v2);
        break;
    case PPC_PK_VLAN_TAGGED:
        snprintf(b, n, "VLAN %u FIRST", (unsigned)e->v1);
        break;
    default:
        break;
    }
    return b;
}

static const char *const find_cols[] = { "source",    "finding",  "kind",    "severity", "count",
                                         "first_t_s", "first_utc", "last_t_s", "last_utc", "address",
                                         "address_2", "mac",      "mac_2",   "detail",   "evidence",
                                         "evidence_state" };
static const char *const find_hcols[] = { "Source", "Finding", "Kind",     "Severity", "Count", "First (s)",
                                          "Last (s)", "About", "Detail", "Evidence (packets)", "Where they are" };

/* The evidence cells: the packets, and where each is. */
static void evidence_cells(struct ppc_export *x, const uint32_t *seqs, unsigned n)
{
    char a[128] = "";
    char b[160] = "";
    size_t la = 0;
    size_t lb = 0;
    unsigned i;

    for (i = 0; i < n; i++) {
        int k;

        if (!seqs[i]) {
            continue;
        }
        k = snprintf(a + la, sizeof(a) - la, "%s%u", la ? " " : "", (unsigned)seqs[i]);
        la += k > 0 && (size_t)k < sizeof(a) - la ? (size_t)k : 0;
        k = snprintf(b + lb, sizeof(b) - lb, "%s%s", lb ? "; " : "", where_of(x, seqs[i]));
        lb += k > 0 && (size_t)k < sizeof(b) - lb ? (size_t)k : 0;
    }
    cell(x, a);
    cell(x, b);
}

static void finding_row(struct ppc_export *x, const char *source, const char *title, unsigned kind, const char *sev,
                        uint32_t count, uint64_t first_ns, uint64_t last_ns, int timed, const char *a1, const char *a2,
                        const char *m1, const char *m2, const char *detail, const uint32_t *seqs, unsigned nseq)
{
    row_begin(x);
    cell(x, source);
    cell(x, title);
    cellk(x, kind);
    cell(x, sev);
    celln(x, count);
    cell_time(x, first_ns, timed);
    cell_time(x, last_ns, timed);
    if (x->html) {
        char about[192];

        snprintf(about, sizeof(about), "%s%s%s%s%s%s%s", a1, a1[0] && (a2[0] || m1[0]) ? " " : "", a2,
                 a2[0] && m1[0] ? " " : "", m1, (a1[0] || a2[0] || m1[0]) && m2[0] ? " " : "", m2);
        cell(x, about);
    } else {
        cell(x, a1);
        cell(x, a2);
        cell(x, m1);
        cell(x, m2);
    }
    cell(x, detail);
    evidence_cells(x, seqs, nseq);
    row_end(x);
}

static int row_find(struct ppc_export *x, uint32_t i, int write)
{
    const struct ppc_export_view *v = x->v;

    if (v->air) {
        return -1; /* AIR names no finding (rule 29) */
    }
    if (i < x->nnev) {
        const struct ppc_net_event *e = x->nevs[i];
        int named = x->ev_src == EV_NET && e->kind == x->ev_kind && e->seq == x->named[0];
        char a1[24];
        char a2[24];
        char m1[24];
        char m2[24];

        if (!x->all && !named && !seq_in(x, e->seq)) {
            return 0;
        }
        if (write) {
            finding_row(x, "NETWORK", e->kind < PPC_NK_COUNT ? net_titles[e->kind] : "?", net_kind_of(e->kind),
                        e->sev == PPC_NS_WARN ? "WARNING" : "NOTE", e->count, e->first_ns, e->last_ns, 1,
                        ip4s(e->ip, a1, sizeof(a1)), ip4s(e->ip2, a2, sizeof(a2)), macs(e->mac, m1, sizeof(m1)),
                        macs(e->mac2, m2, sizeof(m2)), "", &e->seq, 1);
        }
        return 1;
    }
    i -= x->nnev;
    if (i < x->npev) {
        struct ppc_evt_port_event e;
        uint32_t seqs[2];
        const char *a;
        const char *b;
        char detail[64];
        int named;

        if (ppc_port_event(v->port, i, &e) != 0) {
            return 0;
        }
        named = x->ev_src == EV_PORT && e.kind == x->ev_kind && e.seq == x->named[0];
        if (!x->all && !named && !seq_in(x, e.seq) && !seq_in(x, e.seq2)) {
            return 0;
        }
        if (write) {
            seqs[0] = e.seq;
            seqs[1] = e.seq2;
            port_event_ab(x, &e, &a, &b);
            finding_row(x, "PORT", e.kind < PPC_PK_COUNT ? port_titles[e.kind] : "?", K_SEEN,
                        e.sev == PPC_NS_WARN ? "WARNING" : "NOTE", e.count, e.first_us * 1000u, e.last_us * 1000u, 1,
                        a, b, e.mac, e.mac2, port_event_detail(&e, detail, sizeof(detail)), seqs, 2);
        }
        return 1;
    }
    i -= x->npev;
    if (i < PPC_SIGNAL_COUNT) {
        int named = x->ev_src == EV_SIG && i == x->sig_bit;
        uint32_t count = x->all || named ? v->st->signals[i] : x->sig_n[i];

        if (count == 0 || (!x->all && !named && x->sig_n[i] == 0)) {
            return 0;
        }
        if (write) {
            char detail[96];

            snprintf(detail, sizeof(detail), "the first %u %s the buffer holds named",
                     (unsigned)x->sig_nref[i], x->sig_nref[i] == 1 ? "packet" : "packets");
            finding_row(x, "PACKETS", ppc_signal_name(i), sig_kind[i], "OBSERVATION", count, 0, 0, 0, "", "", "", "",
                        detail, x->sig_ref[i], x->sig_nref[i]);
        }
        return 1;
    }
    return -1;
}

static const char *const port_cols[] = { "type",       "kind",      "protocol",  "mac",      "address",
                                         "name",       "port",      "description", "capabilities", "vlan",
                                         "detail",     "count",     "first_t_s", "first_utc", "last_t_s",
                                         "last_utc",   "evidence",  "names" };
static const char *const port_hcols[] = { "Type", "Kind", "Protocol", "MAC", "Address", "Name", "Port", "Description",
                                          "Capabilities", "VLAN", "Detail", "Count", "First (s)", "Last (s)",
                                          "Evidence (packet)", "Names" };

static const char *caps_text(uint16_t caps, char *b, size_t n)
{
    static const char *const word[11] = { "OTHER",  "REPEATER", "BRIDGE", "WLAN AP", "ROUTER", "TELEPHONE",
                                          "DOCSIS", "STATION",  "C-VLAN", "S-VLAN",  "TPMR" };
    size_t at = 0;
    unsigned i;

    b[0] = '\0';
    for (i = 0; i < 11u; i++) {
        if ((caps & (1u << i)) && at < n) {
            int k = snprintf(b + at, n - at, "%s%s", at ? ";" : "", word[i]);

            at += k > 0 ? (size_t)k : 0;
        }
    }
    return b;
}

static void port_row(struct ppc_export *x, const char *type, unsigned kind, const char *proto, const char *mac,
                     const char *address, const char *name, const char *port, const char *desc, const char *caps,
                     uint32_t vlan, const char *detail, uint32_t count, uint64_t first_us, uint64_t last_us, int timed,
                     uint32_t seq, const char *names)
{
    row_begin(x);
    cell(x, type);
    cellk(x, kind);
    cell(x, proto);
    cell(x, mac);
    cell(x, address);
    cell(x, name);
    cell(x, port);
    cell(x, desc);
    cell(x, caps);
    if (vlan) {
        celln(x, vlan);
    } else {
        cell(x, "");
    }
    cell(x, detail);
    if (count) {
        celln(x, count);
    } else {
        cell(x, "");
    }
    cell_time(x, first_us * 1000u, timed && first_us);
    cell_time(x, last_us * 1000u, timed && last_us);
    if (seq) {
        celln(x, seq);
    } else {
        cell(x, "");
    }
    cell(x, names);
    row_end(x);
}

/* PORT's rows, as one list of blocks: neighbours, bridges, 802.1X, VLANs,
 * IPv6 routers, prefixes, DHCPv6 servers, events. */
enum { PB_NBR = 0, PB_STP, PB_DOT1X, PB_VLAN, PB_RTR, PB_PFX, PB_D6, PB_EVT, PB_COUNT };
static const uint32_t port_block[PB_COUNT] = { PPC_PORT_NBRS, PPC_PORT_BRIDGES, 1,
                                               PPC_PORT_VLANS, PPC_PORT_ROUTERS, PPC_PORT_PREFIXES,
                                               PPC_PORT_D6SRV, PPC_PORT_EVENTS };

static int row_port(struct ppc_export *x, uint32_t i, int write)
{
    const struct ppc_port *p = x->v->port;
    unsigned blk = 0;
    char d[384];
    char t[96];

    if (!p || x->v->air) {
        return -1;
    }
    while (blk < PB_COUNT && i >= port_block[blk]) {
        i -= port_block[blk++];
    }
    switch (blk) {
    case PB_NBR: {
        struct ppc_evt_port_nbr nb;
        int named;

        if (ppc_port_nbr(p, i, &nb) != 0) {
            return 0;
        }
        if (!x->all && !seq_in(x, nb.seq)) {
            return 0;
        }
        if (!write) {
            return 1;
        }
        /* rule 44: names only for infrastructure, or when the capture kept FULL */
        named = (nb.caps & PPC_CAP_INFRA) != 0 || level_full(x->v);
        d[0] = '\0';
        if (named) {
            snprintf(d, sizeof(d), "chassis %s%s%s%s%s", nb.chassis, nb.sys_desc[0] ? "; system " : "", nb.sys_desc,
                     nb.platform[0] ? "; platform " : "", nb.platform);
        }
        if (nb.voice_vlan) {
            size_t at = strlen(d);

            snprintf(d + at, sizeof(d) - at, "%svoice VLAN %u", at ? "; " : "", (unsigned)nb.voice_vlan);
        }
        if (nb.poe & PPC_POE_ADVERTISED) {
            size_t at = strlen(d);

            snprintf(d + at, sizeof(d) - at, "%spower advertised%s", at ? "; " : "",
                     (nb.poe & PPC_POE_PSE) ? " by power sourcing equipment" : "");
        }
        port_row(x, "NEIGHBOUR", K_ADV, nb.proto == PPC_L2C_CDP ? "CDP" : "LLDP", nb.mac, named ? addr(nb.mgmt) : "",
                 named ? nb.name : "", named ? nb.port : "", named ? nb.port_desc : "", caps_text(nb.caps, t, sizeof(t)),
                 nb.pvid, d, nb.count, nb.first_us, nb.last_us, 1, nb.seq, named ? "" : "WITHHELD");
        return 1;
    }
    case PB_STP: {
        struct ppc_evt_port_stp st;

        if (ppc_port_stp(p, i, &st) != 0) {
            return 0;
        }
        if (!x->all && !seq_in(x, st.seq)) {
            return 0;
        }
        if (write) {
            snprintf(d, sizeof(d), "root %s; root cost %u; topology changes flagged %u", st.root, (unsigned)st.root_cost,
                     (unsigned)st.tc);
            snprintf(t, sizeof(t), "%u", (unsigned)st.port_id);
            port_row(x, "BRIDGE", K_ADV, ppc_stp_version_word(st.version), st.mac, st.bridge, "", t, "", "",
                     st.pvst_vlan, d, st.count, st.first_us, st.last_us, 1, st.seq, "");
        }
        return 1;
    }
    case PB_DOT1X: {
        struct ppc_evt_port_dot1x dx;
        size_t at;
        unsigned k;

        if (i > 0 || ppc_port_dot1x(p, &dx) != 0) {
            return 0;
        }
        if (!x->all && !seq_in(x, dx.seq)) {
            return 0;
        }
        if (write) {
            /* counts and the methods asked for: never an EAP identity */
            at = (size_t)snprintf(d, sizeof(d), "requests %u; identity requests %u; responses %u; successes %u; "
                                                "failures %u; sent by this device %u; methods asked:",
                                  (unsigned)dx.requests, (unsigned)dx.id_requests, (unsigned)dx.responses,
                                  (unsigned)dx.successes, (unsigned)dx.failures, (unsigned)dx.own);
            for (k = 0; k < dx.methods_n && k < PPC_PORT_EAP_METHODS && at < sizeof(d); k++) {
                int w = snprintf(d + at, sizeof(d) - at, " %s", ppc_eap_type_word(dx.method[k]));

                at += w > 0 ? (size_t)w : 0;
            }
            port_row(x, "802.1X", K_SEEN, "EAPOL", dx.auth_mac, "", "", "", "", "", 0, d, dx.frames, dx.first_us,
                     dx.last_us, 1, dx.seq, "");
        }
        return 1;
    }
    case PB_VLAN: {
        struct ppc_evt_port_vlan vl;

        if (ppc_port_vlan(p, i, &vl) != 0) {
            return 0;
        }
        if (!x->all && !seq_in(x, vl.seq)) {
            return 0;
        }
        if (write) {
            snprintf(d, sizeof(d), "frames with this tag %u%s%s%s%s", (unsigned)vl.frames,
                     (vl.advertised & 1u) ? "; LLDP port VLAN" : "", (vl.advertised & 2u) ? "; LLDP VLAN name" : "",
                     (vl.advertised & 4u) ? "; CDP native VLAN" : "", (vl.advertised & 8u) ? "; voice VLAN" : "");
            port_row(x, "VLAN", K_SEEN, "802.1Q", "", "", "", "", "", "", vl.vid, d, vl.frames, 0, vl.last_us, 1,
                     vl.seq, "");
        }
        return 1;
    }
    case PB_RTR: {
        struct ppc_evt_port_rtr rt;

        if (ppc_port_rtr(p, i, &rt) != 0) {
            return 0;
        }
        if (!x->all && !seq_in(x, rt.seq)) {
            return 0;
        }
        if (write) {
            snprintf(d, sizeof(d), "router lifetime %u s; MTU %u; managed %s; other config %s; prefixes %u%s%s%s",
                     (unsigned)rt.lifetime_s, (unsigned)rt.mtu, (rt.raflags & PPC_RA_M) ? "yes" : "no",
                     (rt.raflags & PPC_RA_O) ? "yes" : "no", (unsigned)rt.prefixes_n, rt.dns[0] ? "; DNS " : "",
                     addr(rt.dns), (rt.rflags & PPC_PR_CONFLICT) ? "; disagrees with another router" : "");
            port_row(x, "IPV6 ROUTER", K_ADV, "RA", rt.mac, addr(rt.ip), "", "", "", "", 0, d, rt.count, rt.first_us,
                     rt.last_us, 1, rt.seq, "");
        }
        return 1;
    }
    case PB_PFX: {
        struct ppc_evt_port_pfx pf;

        if (ppc_port_pfx(p, i, &pf) != 0) {
            return 0;
        }
        if (!x->all && !seq_in(x, pf.seq)) {
            return 0;
        }
        if (write) {
            snprintf(t, sizeof(t), "%s/%u", addr(pf.prefix), (unsigned)pf.len);
            snprintf(d, sizeof(d), "valid %u s; preferred %u s; on-link %s; autonomous %s; routers %u",
                     (unsigned)pf.valid_s, (unsigned)pf.preferred_s, (pf.pflags & PPC_PFX_L) ? "yes" : "no",
                     (pf.pflags & PPC_PFX_A) ? "yes" : "no", (unsigned)pf.routers);
            port_row(x, "IPV6 PREFIX", K_ADV, "RA", "", t, "", "", "", "", 0, d, 0, 0, pf.last_us, 1, pf.seq, "");
        }
        return 1;
    }
    case PB_D6: {
        struct ppc_evt_port_d6 s6;

        if (ppc_port_d6(p, i, &s6) != 0) {
            return 0;
        }
        if (!x->all && !seq_in(x, s6.seq)) {
            return 0;
        }
        if (write) {
            /* a DUID by its type and length, never its bytes (rule 44) */
            snprintf(d, sizeof(d), "DUID type %u, %u bytes; advertises %u; replies %u%s%s", (unsigned)s6.duid_type,
                     (unsigned)s6.duid_len, (unsigned)s6.advertises, (unsigned)s6.replies, s6.dns[0] ? "; DNS " : "",
                     addr(s6.dns));
            port_row(x, "DHCPV6 SERVER", K_ADV, "DHCPV6", s6.mac, addr(s6.ip), "", "", "", "", 0, d, 0, s6.first_us, 0,
                     1, s6.seq, "");
        }
        return 1;
    }
    case PB_EVT: {
        struct ppc_evt_port_event e;
        const char *a;
        const char *b;
        char ab[128];

        if (ppc_port_event(p, i, &e) != 0) {
            return 0;
        }
        if (!x->all && !seq_in(x, e.seq) && !seq_in(x, e.seq2) &&
            !(x->ev_src == EV_PORT && e.kind == x->ev_kind && e.seq == x->named[0])) {
            return 0;
        }
        if (write) {
            port_event_ab(x, &e, &a, &b);
            snprintf(ab, sizeof(ab), "%s%s%s", a, a[0] && b[0] ? " / " : "", b);
            port_row(x, "EVENT", K_SEEN, port_titles[e.kind < PPC_PK_COUNT ? e.kind : 0], e.mac, ab, "", "", "", "", 0,
                     port_event_detail(&e, d, sizeof(d)), e.count, e.first_us, e.last_us, 1, e.seq, "");
        }
        return 1;
    }
    default:
        return -1;
    }
}

static const char *const svc_cols[] = { "service", "kind", "bytes", "packets", "flows", "permille" };
static const char *const svc_hcols[] = { "Service", "Kind", "Bytes", "Packets", "Flows", "Share (per mille)" };

static int row_svc(struct ppc_export *x, uint32_t i, int write)
{
    const struct ppc_evt_flow_svc *s;

    if (i >= x->nsvc) {
        return -1;
    }
    s = &x->svc[i];
    if (write) {
        row_begin(x);
        cell(x, ppc_flow_service_word(s->service));
        cellk(x, s->service == PPC_SVC_ICMP || s->service == PPC_SVC_ICMP6 || s->service == PPC_SVC_OTHER_IP ? K_SEEN
                                                                                                             : K_INF);
        celln(x, s->bytes);
        celln(x, s->packets);
        celln(x, s->flows);
        celln(x, s->permille);
        row_end(x);
    }
    return 1;
}

/* The report's own lists: the DHCP servers and the leases they gave. */
static const char *const srv_hcols[] = { "IPv4", "Kind", "MAC", "Relayed", "Offers", "ACKs", "NAKs", "Router", "DNS",
                                         "Mask", "Lease (s)", "First (s)", "Evidence (packet)" };

static int row_srv(struct ppc_export *x, uint32_t i, int write)
{
    const struct ppc_net_server *srv[PPC_NET_SERVERS];
    unsigned n;
    char a[24];

    if (!x->v->net || x->v->air) {
        return -1;
    }
    n = ppc_net_servers(x->v->net, srv, PPC_NET_SERVERS);
    if (i >= n) {
        return -1;
    }
    if (!x->all && !seq_in(x, srv[i]->seq)) {
        return 0;
    }
    if (write) {
        row_begin(x);
        cell(x, ip4s(srv[i]->ip, a, sizeof(a)));
        cellk(x, K_ADV);
        cell(x, macs(srv[i]->mac, a, sizeof(a)));
        cell(x, srv[i]->relayed ? "YES" : "");
        celln(x, srv[i]->offers);
        celln(x, srv[i]->acks);
        celln(x, srv[i]->naks);
        cell(x, ip4s(srv[i]->router, a, sizeof(a)));
        cell(x, ip4s(srv[i]->dns, a, sizeof(a)));
        cell(x, ip4s(srv[i]->mask, a, sizeof(a)));
        celln(x, srv[i]->lease_s);
        cell_time(x, srv[i]->first_ns, 1);
        celln(x, srv[i]->seq);
        row_end(x);
    }
    return 1;
}

static const char *const lease_hcols[] = { "IPv4", "Kind", "MAC", "Server", "Lease (s)", "At (s)", "Evidence (packet)" };

static int row_lease(struct ppc_export *x, uint32_t i, int write)
{
    const struct ppc_net_lease *ls[PPC_NET_LEASES];
    unsigned n;
    char a[24];

    if (!x->v->net || x->v->air) {
        return -1;
    }
    n = ppc_net_leases(x->v->net, ls, PPC_NET_LEASES);
    if (i >= n) {
        return -1;
    }
    if (!x->all && !seq_in(x, ls[i]->seq)) {
        return 0;
    }
    if (write) {
        /* never the host name the client sent */
        row_begin(x);
        cell(x, ip4s(ls[i]->ip, a, sizeof(a)));
        cellk(x, K_ADV);
        cell(x, macs(ls[i]->mac, a, sizeof(a)));
        cell(x, ip4s(ls[i]->server, a, sizeof(a)));
        celln(x, ls[i]->lease_s);
        cell_time(x, ls[i]->ns, 1);
        celln(x, ls[i]->seq);
        row_end(x);
    }
    return 1;
}

/* ---- a recording's own tables (RECORDER.md §5) --------------------------------------------- */

static const char *const hist_cols[] = { "start_t_s",     "start_utc",     "length_s",     "state",
                                         "frames",        "bytes",         "tcp_bytes",    "udp_bytes",
                                         "dns_bytes",     "dhcp_bytes",    "arp_bytes",    "icmp_bytes",
                                         "ipv6_bytes",    "other_bytes",   "busiest_second_bytes", "busiest_second_frames",
                                         "written",       "not_written",   "counted_only", "held",
                                         "socket_drops",  "interface_drops", "drops_known", "findings",
                                         "retrans",       "rst",           "dnsfail",      "unreach",
                                         "synunanswered", "dnsnoreply",    "flows_active", "flows_new" };
static const char *const ev_cols[] = { "source",    "event",     "kind",    "severity", "state",   "t_s",
                                       "utc",       "first_t_s", "first_utc", "count",  "event_id", "address",
                                       "address_2", "mac",       "mac_2",   "detail",   "packet",  "packet_2" };

/* ms since START, and the wall by the clock as it stood there. */
static void cell_rec(struct ppc_export *x, uint64_t ms)
{
    char a[32];
    char u[48];

    cell(x, secs(ms * 1000000u, a, sizeof(a)));
    u[0] = '\0';
    cell(x, ppc_clock_is_set(x->rec_wall_ns) ? iso(x->rec_wall_ns + ms * 1000000u, 1, u, sizeof(u)) : u);
}

static int row_hist(struct ppc_export *x, uint32_t i, int write)
{
    struct ppc_rj_bucket b;
    uint32_t len = 0;
    uint32_t sum = 0;
    unsigned state = 0;
    unsigned k;
    char a[32];
    int rc = ppc_hist_bucket(x->v->hist, i, write ? &b : NULL, write ? &state : NULL, write ? &len : NULL);

    if (rc <= 0 || !write) {
        return rc;
    }
    row_begin(x);
    cell_rec(x, (uint64_t)i * PPC_RJ_BUCKET_MS);
    cell(x, secs((uint64_t)len * 1000000u, a, sizeof(a)));
    cell(x, ppc_export_state_word(state));
    celln(x, b.frames);
    celln(x, b.bytes);
    for (k = 0; k < PPC_CLASS_COUNT; k++) {
        celln(x, b.cls_bytes[k]);
    }
    celln(x, b.peak_bytes);
    celln(x, b.peak_frames);
    celln(x, b.written);
    celln(x, b.unwritten);
    celln(x, b.shed);
    celln(x, b.held);
    celln(x, b.kdrop);
    celln(x, b.ifdrop);
    cell(x, (b.flags & PPC_RJB_LOSS_UNKNOWN) ? "NO" : "YES");
    for (k = 0; k < PPC_SIGNAL_COUNT; k++) {
        sum += b.findings[k];
    }
    celln(x, sum);
    for (k = 0; k < PPC_SIGNAL_COUNT; k++) {
        celln(x, b.findings[k]);
    }
    celln(x, b.flows_active);
    celln(x, b.flows_new);
    row_end(x);
    return 1;
}

/* The i-th of the recording's events, a page read at a time. */
static const struct ppc_evt_hist_evt *hist_event(struct ppc_export *x, uint32_t i)
{
    if (i < x->hev_at || i - x->hev_at >= x->hev_n) {
        x->hev_at = i;
        x->hev_n = ppc_hist_events(x->v->hist, 0, UINT32_MAX, i, x->hev, PPC_HIST_EVT_PAGE, NULL);
    }
    return i - x->hev_at < x->hev_n ? &x->hev[i - x->hev_at] : NULL;
}

static int row_event(struct ppc_export *x, uint32_t i, int write)
{
    const struct ppc_evt_hist_evt *e = hist_event(x, i);
    int event;
    char t[64];

    if (!e) {
        return -1;
    }
    if (!write) {
        return 1;
    }
    event = e->what == PPC_HW_EVENT;
    row_begin(x);
    cell(x, !event ? (e->what == PPC_HW_MARK ? "MARK" : "RECORDING") : e->src == PPC_RJ_SRC_NET ? "NETWORK" : "PORT");
    if (e->what == PPC_HW_MARK) {
        snprintf(t, sizeof(t), "MARK %u", (unsigned)e->id);
        cell(x, t);
    } else {
        cell(x, event ? ppc_export_event_title(e->src == PPC_RJ_SRC_NET ? 0 : 1, e->kind) : ppc_export_note_title(e->kind));
    }
    /* a mark is a person's and a note the recorder's own: no statement of the network's */
    cellk(x, !event ? K_NONE : e->src == PPC_RJ_SRC_NET ? net_kind_of(e->kind) : K_SEEN);
    cell(x, e->what == PPC_HW_MARK ? "" : e->sev == PPC_NS_WARN ? "WARNING" : "NOTE");
    cell(x, ppc_export_state_word(e->state));
    cell_rec(x, e->t_ms);
    if (event) {
        cell_rec(x, e->first_ms);
        celln(x, e->count);
        celln(x, e->id);
    } else {
        cell(x, "");
        cell(x, "");
        cell(x, "");
        cell(x, "");
    }
    cell(x, e->a);
    cell(x, e->b);
    cell(x, e->mac);
    cell(x, e->mac2);
    t[0] = '\0';
    if (e->what == PPC_HW_NOTE && e->kind == PPC_RJN_CLOCK_STEP) {
        snprintf(t, sizeof(t), "by %lld ms", (long long)e->value);
    } else if (e->what == PPC_HW_NOTE && e->kind == PPC_RJN_UNWRITTEN) {
        snprintf(t, sizeof(t), "%lld in a row: the card was behind", (long long)e->value);
    }
    cell(x, t);
    if (e->seq) {
        celln(x, e->seq);
    } else {
        cell(x, "");
    }
    if (e->seq2) {
        celln(x, e->seq2);
    } else {
        cell(x, "");
    }
    row_end(x);
    return 1;
}

static row_fn table_fn(unsigned table)
{
    switch (table) {
    case PPC_XT_HISTORY:
        return row_hist;
    case PPC_XT_EVENTS:
        return row_event;
    case PPC_XT_FLOWS:
        return row_flow;
    case PPC_XT_TALKERS:
        return row_talker;
    case PPC_XT_DEVICES:
        return row_dev;
    case PPC_XT_FINDINGS:
        return row_find;
    case PPC_XT_PORT:
        return row_port;
    default:
        return row_svc;
    }
}

/* ---- CSV ------------------------------------------------------------------------------------ */

static const char format_line[] = "# format: RFC 4180 after these lines; lines that start with '# ' are comments: a strict "
                                  "reader skips them; pandas reads the file with comment='#'\r\n"
                                  "# format: a text cell that begins with = + - or @ (and is not a number) is written "
                                  "with a leading ' so a spreadsheet keeps it as text\r\n";
static const char kinds_line[] = "# kinds: ADVERTISED = what a device says of itself (it may be wrong or stale); SEEN = what "
                                 "arrived here; INFERRED = a correlation of the two (it may be)\r\n";

/* HISTORY's and EVENTS' lines: the recording's own figures, not the
 * buffer's, and what a summary is and is not. */
static void rec_head(struct ppc_export *x)
{
    const struct ppc_export_view *v = x->v;
    unsigned t = x->xs.table;
    struct ppc_hist_info in;
    char a[32];
    char u[48];

    ppc_hist_info(v->hist, &in);
    putf(x, "# PacketShark %s table: EXPORT of %s; Doors %s, protocol %d\r\n", ppc_export_table_word(t),
         v->source && plain(v->source, 63) ? v->source : "a recording",
         v->version && plain(v->version, 31) ? v->version : "unknown", PPC_PROTO_VERSION);
    putf(x, "# scope: %s; filter: none\r\n", x->words);
    iso(x->rec_wall_ns, 0, u, sizeof(u));
    putf(x, "# recording: from %s, %s s; %s\r\n", u[0] ? u : "a START while the clock was not set",
         secs((uint64_t)in.dur_ms * 1000000u, a, sizeof(a)), end_texts[in.have_end && in.end.why < PPC_REC_ENDS ? in.end.why : 0]);
    puts_(x, "# limits: HEADERS: headers and network plumbing only, no payload\r\n");
    if (!in.s.live) {
        puts_(x, "# limits: a replayed or generated source, not an interface; a replay: no loss is counted\r\n");
    } else {
        putf(x, "# limits: interface %s, %s\r\n", plain(in.s.iface, 15) ? in.s.iface : "-",
             in.s.wireless ? "Wi-Fi in managed mode" : "Ethernet");
        puts_(x, "# limits: losses are counted at the capture socket only\r\n");
        putf(x, "# limits: losses before the socket are not counted: %sNIC, driver, bus\r\n", in.s.wireless ? "radio, " : "");
    }
    putf(x, "# limits: capture filter: %s\r\n", cfilter_texts[in.s.cfilter < PPC_CFILTER_COUNT ? in.s.cfilter : 0]);
    if (t == PPC_XT_HISTORY) {
        puts_(x, "# summary: a row is what was counted in ten seconds (the last one less) while its packets passed. It is not "
                 "the packets: it says how many came and of what, never what was in them, and it stays when they are gone. "
                 "Nothing in it was counted again or filled in afterwards\r\n");
        puts_(x, "# columns: frames = written + not_written (the card was behind) + counted_only (the capture fell behind) + "
                 "held (on HOLD); drops are frames never seen and in no other column; drops_known = NO where a drop counter "
                 "could not be read\r\n");
        puts_(x, "# kinds: every count is SEEN, but retrans, synunanswered and dnsnoreply: INFERRED\r\n");
    } else {
        puts_(x, "# summary: a row is one time an event was told: when it was new, then at most once a minute while it went "
                 "on; count is how often it had been seen by then. Marks are a person's, RECORDING rows the recorder's own. "
                 "It is not the packets: packet and packet_2 name them\r\n");
        if (in.events_lost) {
            putf(x, "# limits: %u more were not kept for want of room: the oldest of events seen again first\r\n",
                 (unsigned)in.events_lost);
        }
        puts_(x, kinds_line);
    }
    puts_(x, "# state: what was on the card of that time's packets when this file was written: KEPT = all of them; PARTLY = some; "
             "SUMMARY ONLY = none: they were removed or never written; NOT RECORDED = on HOLD or counting only: counted at most, "
             "none stored. A time in which nothing came is as the files around it\r\n");
    puts_(x, "# privacy: no DNS name, no DHCP host name, no EAP identity, no text taken from a packet; PORT neighbours named "
             "only when they advertise an infrastructure capability\r\n");
    puts_(x, "# times: *_t_s are seconds since START, the marks' clock, not since the first packet; *_utc are ISO 8601 UTC by "
             "the clock as it stood at START, empty while it was not set\r\n");
    if (t == PPC_XT_EVENTS) {
        puts_(x, "# packets: by their number in the session, epb_packetid in the recording's files; an opened stretch counts "
                 "its own from 1\r\n");
    }
    puts_(x, format_line);
    if (t == PPC_XT_HISTORY) {
        head(x, hist_cols, sizeof(hist_cols) / sizeof(hist_cols[0]));
    } else {
        head(x, ev_cols, sizeof(ev_cols) / sizeof(ev_cols[0]));
    }
}

static void csv_head(struct ppc_export *x)
{
    static char lim[SHB_LINES][CLINE];
    const struct ppc_export_view *v = x->v;
    unsigned t = x->xs.table;
    char src[96];
    unsigned n;
    unsigned i;

    putf(x, "# PacketShark %s table: %s; Doors %s, protocol %d\r\n", ppc_export_table_word(t),
         source_of(x, src, sizeof(src)), v->version && plain(v->version, 31) ? v->version : "unknown", PPC_PROTO_VERSION);
    putf(x, "# scope: %s; filter: %s%s%s\r\n", x->words, x->chips, x->chips[0] && x->canon[0] ? "; and the expression " : "",
         x->canon[0] ? x->canon : x->chips[0] ? "" : x->nnamed ? "none: the packets the finding's evidence names" : "none");
    n = limit_lines(x, lim, SHB_LINES, 0);
    for (i = 0; i < n; i++) {
        putf(x, "# limits: %s\r\n", lim[i]);
    }
    if (!x->all) {
        puts_(x, "# rows: those the scope's packets still in the buffer touch; packets that left it were not checked\r\n");
    }
    if (t == PPC_XT_FLOWS || t == PPC_XT_TALKERS || t == PPC_XT_SERVICES) {
        puts_(x, "# limits: what one interface sees: this device's conversations and other stations' broadcast and "
                 "multicast; other stations' unicast only through a mirror port; counts are as seen, never complete\r\n");
    }
    if (v->air) {
        putf(x, "# limits: AIR: stations by the session's pseudonym; network names %s; %u station entries withheld "
                "(not a pseudonym's form); no finding is made of 802.11 frames\r\n",
             level_full(v) ? "as the FULL capture file names them" : "by the session's pseudonym",
             (unsigned)x->withheld);
    }
    puts_(x, kinds_line);
    putf(x, "# privacy: no DNS name, no DHCP host name, no EAP identity, no text taken from a packet; PORT neighbours "
            "named only when they advertise an infrastructure capability%s\r\n",
         level_full(v) ? " or, as here, the capture kept FULL" : "");
    puts_(x, "# times: *_t_s are seconds since the capture's first packet; *_utc are ISO 8601 UTC, empty while the "
             "clock was not set\r\n");
    puts_(x, format_line);
    switch (t) {
    case PPC_XT_FLOWS:
        head(x, flow_cols, sizeof(flow_cols) / sizeof(flow_cols[0]));
        break;
    case PPC_XT_TALKERS:
        head(x, tk_cols, sizeof(tk_cols) / sizeof(tk_cols[0]));
        break;
    case PPC_XT_DEVICES:
        if (v->air) {
            head(x, air_cols, sizeof(air_cols) / sizeof(air_cols[0]));
        } else {
            head(x, dev_cols, sizeof(dev_cols) / sizeof(dev_cols[0]));
        }
        break;
    case PPC_XT_FINDINGS:
        head(x, find_cols, sizeof(find_cols) / sizeof(find_cols[0]));
        break;
    case PPC_XT_PORT:
        head(x, port_cols, sizeof(port_cols) / sizeof(port_cols[0]));
        break;
    default:
        head(x, svc_cols, sizeof(svc_cols) / sizeof(svc_cols[0]));
        break;
    }
}

static int body_rows(struct ppc_export *x, row_fn f, uint32_t budget)
{
    uint32_t n = 0;

    while (n < budget && !x->err) {
        int rc = f(x, x->next, 1);

        if (rc < 0) {
            return 0;
        }
        x->next++;
        n++;
        x->done += (uint32_t)rc;
    }
    return 1;
}

/* ---- the report --------------------------------------------------------------------------------- */

static const char css[] =
    "body{font:14px/1.45 system-ui,-apple-system,\"Segoe UI\",Roboto,Helvetica,Arial,sans-serif;margin:24px auto;"
    "padding:0 16px;color:#1b1f24;background:#fff;max-width:1180px}"
    "h1{font-size:22px;margin:0 0 4px}h2{font-size:17px;margin:28px 0 8px;border-bottom:1px solid #d0d7de;"
    "padding-bottom:4px}p{margin:6px 0}p.sub{color:#57606a;margin:0 0 14px}"
    "table{border-collapse:collapse;width:100%;margin:6px 0 12px;font-size:12.5px}"
    "th,td{border:1px solid #d0d7de;padding:3px 6px;text-align:left;vertical-align:top}"
    "th{background:#f6f8fa;font-weight:600}td.n{text-align:right;font-variant-numeric:tabular-nums}"
    "table.kv td:first-child{width:28%;color:#57606a}"
    ".k{font-size:11px;font-weight:600;letter-spacing:.03em;padding:1px 4px;border-radius:3px;white-space:nowrap}"
    ".ADVERTISED{background:#ddf4ff;color:#0a3069}.SEEN{background:#dafbe1;color:#116329}"
    ".INFERRED{background:#fff8c5;color:#4d2d00}ul{margin:4px 0 12px 20px;padding:0}li{margin:2px 0}"
    "footer{margin-top:32px;color:#57606a;font-size:12px}@media print{body{margin:0;max-width:none}}";

enum { RS_CAPTURE = 0, RS_SCOPE, RS_PORT, RS_DEVICES, RS_SERVERS, RS_LEASES, RS_FLOWS, RS_TALKERS, RS_SERVICES,
       RS_FINDINGS, RS_LEFT, RS_COUNT };

struct rsect {
    const char *title;
    row_fn row;
    uint32_t cap;          /* rows listed at most; 0 every one */
    const char *const *cols;
    unsigned ncols;
    const char *intro;
};

static const struct rsect rsects[RS_COUNT] = {
    { "The capture and its limits", NULL, 0, NULL, 0, NULL },
    { "This report's scope", NULL, 0, NULL, 0, NULL },
    { "PORT", row_port, 0, port_hcols, sizeof(port_hcols) / sizeof(port_hcols[0]),
      "What the switch's own protocols and IPv6's infrastructure messages said, from one port, passively." },
    { "NETWORK: devices", row_dev, PPC_EXPORT_REPORT_DEVICES, dev_hcols, sizeof(dev_hcols) / sizeof(dev_hcols[0]),
      "The stations seen sending, by MAC, with the IPv4 address ARP or DHCP tied to each; the most bytes first." },
    { "NETWORK: DHCP servers", row_srv, 0, srv_hcols, sizeof(srv_hcols) / sizeof(srv_hcols[0]),
      "What each DHCP server said in its offers and acknowledgements." },
    { "NETWORK: leases", row_lease, 0, lease_hcols, sizeof(lease_hcols) / sizeof(lease_hcols[0]),
      "The leases DHCP servers gave, the newest first." },
    { "FLOWS: top conversations", row_flow, PPC_EXPORT_REPORT_FLOWS, flow_hcols, sizeof(flow_hcols) / sizeof(flow_hcols[0]),
      "The conversations with the most bytes. What one interface sees: this device's conversations and other "
      "stations' broadcast and multicast; other stations' unicast only through a mirror port. Counts are as seen, "
      "never complete." },
    { "Talkers", row_talker, PPC_EXPORT_REPORT_TALKERS, tk_hcols, sizeof(tk_hcols) / sizeof(tk_hcols[0]),
      "The addresses with the most bytes, by address alone." },
    { "Services", row_svc, 0, svc_hcols, sizeof(svc_hcols) / sizeof(svc_hcols[0]),
      "Bytes by the service a port is taken for: a port says what usually runs there, not what a flow carries." },
    { "Findings", row_find, 0, find_hcols, sizeof(find_hcols) / sizeof(find_hcols[0]),
      "Each is worth a look, not proof of a fault. Each rests on the packets named, by the session's packet number, "
      "with where each is: in the buffer, summary only (its bytes left), or left the buffer." },
    { "What this report leaves out, and why", NULL, 0, NULL, 0, NULL },
};

static int sect_present(const struct ppc_export *x, int part)
{
    const struct ppc_export_view *v = x->v;

    switch (part) {
    case RS_PORT:
        return !v->air && v->port;
    case RS_DEVICES:
        return v->air ? v->airt != NULL : v->net != NULL;
    case RS_SERVERS:
    case RS_LEASES:
        return !v->air && v->net;
    case RS_FLOWS:
    case RS_TALKERS:
    case RS_SERVICES:
        return !v->air && v->flow;
    default:
        return 1;
    }
}

static uint32_t report_rows(struct ppc_export *x)
{
    uint32_t total = 0;
    int part;

    for (part = 0; part < RS_COUNT; part++) {
        const struct rsect *s = &rsects[part];
        uint32_t n;

        if (!s->row || !sect_present(x, part)) {
            continue;
        }
        n = table_rows(x, s->row);
        total += s->cap && n > s->cap ? s->cap : n;
    }
    x->nrows = 0;
    x->rowi = 0;
    return total;
}

static void kv(struct ppc_export *x, const char *k, const char *v)
{
    puts_(x, "<tr><td>");
    html_text(x, k);
    puts_(x, "</td><td>");
    html_text(x, v);
    puts_(x, "</td></tr>\n");
}

static void kvf(struct ppc_export *x, const char *k, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void kvf(struct ppc_export *x, const char *k, const char *fmt, ...)
{
    char b[256];
    va_list ap;

    va_start(ap, fmt);
    if (vsnprintf(b, sizeof(b), fmt, ap) < 0) {
        b[0] = '\0';
    }
    va_end(ap);
    kv(x, k, b);
}

static void li(struct ppc_export *x, const char *s)
{
    puts_(x, "<li>");
    html_text(x, s);
    puts_(x, "</li>\n");
}

static void report_top(struct ppc_export *x)
{
    const struct ppc_export_view *v = x->v;
    char src[96];
    char title[160];

    snprintf(title, sizeof(title), "PacketShark report: %s", v->source && plain(v->source, 63) ? v->source : "a capture");
    puts_(x, "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
             "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>");
    html_text(x, title);
    puts_(x, "</title>\n<style>");
    puts_(x, css);
    puts_(x, "</style>\n</head>\n<body>\n<h1>PacketShark report</h1>\n<p class=\"sub\">");
    html_text(x, source_of(x, src, sizeof(src)));
    putf(x, " &middot; Doors ");
    html_text(x, v->version && plain(v->version, 31) ? v->version : "unknown");
    putf(x, " &middot; protocol %d &middot; scope: ", PPC_PROTO_VERSION);
    html_text(x, x->words);
    puts_(x, "</p>\n<p>Kinds: <span class=\"k ADVERTISED\">ADVERTISED</span> is what a device says of itself and may "
             "be wrong or stale; <span class=\"k SEEN\">SEEN</span> is what arrived here; <span class=\"k "
             "INFERRED\">INFERRED</span> is a correlation of the two, and says may.</p>\n");
}

static void sect_capture(struct ppc_export *x)
{
    static char lim[SHB_LINES][CLINE];
    const struct ppc_export_view *v = x->v;
    const struct ppc_stats *st = v->st;
    struct xdesc d;
    char a[48];
    unsigned n;
    unsigned i;

    puts_(x, "<table class=\"kv\">\n");
    desc_of(v, &d);
    kv(x, "Capture", v->source && plain(v->source, 63) ? v->source : "not saved");
    kv(x, "Medium", v->air ? "AIR: 802.11 with radiotap" : "Ethernet");
    kv(x, "Source", d.live == 0  ? "a replayed or generated source, not an interface"
                    : d.live == 1 ? (plain(d.iface, 15) ? d.iface : "an interface")
                                  : "not known: no readable record");
    kv(x, "Mode", d.keep == PPC_KEEP_FULL      ? "FULL: every byte captured of each frame, payload included"
                  : d.keep == PPC_KEEP_HEADERS ? "HEADERS: headers and network plumbing only, no payload"
                                               : "not known: no readable record");
    if (d.start_s && d.stop_s) {
        kv(x, "Started (UTC)", iso(d.start_s * NS, 0, a, sizeof(a)));
        kv(x, "Stopped (UTC)", iso(d.stop_s * NS, 0, a, sizeof(a)));
    } else if (d.known && !d.reopened) {
        kv(x, "Clock", "not set while capturing: times are since the first packet only");
    } else {
        kv(x, "Captured (UTC)", "not known");
    }
    if (d.have_dur) {
        kvf(x, "Duration", "%llu.%03llu s", (unsigned long long)(d.dur_ms / 1000u), (unsigned long long)(d.dur_ms % 1000u));
    } else {
        kv(x, "Duration", "not known");
    }
    if (d.reopened) {
        kv(x, "Reopened (UTC)", v->opened_wall_s ? iso(v->opened_wall_s * NS, 0, a, sizeof(a)) : "the clock was not set");
        kvf(x, "Packets in the saved file", "%llu", (unsigned long long)st->seen);
        if (d.have_counts) {
            kvf(x, "Frames seen when captured", "%llu", (unsigned long long)d.seen);
        }
    } else {
        kvf(x, "Frames seen", "%llu", (unsigned long long)st->seen);
        kvf(x, "Frames stored", "%llu", (unsigned long long)st->stored);
    }
    if (d.live == 1) {
        if (d.have_counts && d.losses_known == 1) {
            kvf(x, "Frames lost (counted)", "%llu by the kernel, %llu by the interface", (unsigned long long)d.kdrop,
                (unsigned long long)d.ifdrop);
        } else {
            kv(x, "Frames lost (counted)", "not known");
        }
    }
    kv(x, "Exported (UTC)", v->export_wall_s ? iso(v->export_wall_s * NS, 0, a, sizeof(a)) : "the clock was not set");
    puts_(x, "</table>\n<ul>\n");
    n = limit_lines(x, lim, SHB_LINES, 0);
    for (i = 0; i < n; i++) {
        li(x, lim[i]);
    }
    puts_(x, "</ul>\n");
}

static void sect_scope(struct ppc_export *x)
{
    const struct ppc_export_counts *c = &x->cnt;
    char named[64];

    puts_(x, "<table class=\"kv\">\n");
    kv(x, "Scope", x->words);
    if (x->chips[0]) {
        kv(x, "Filter", x->chips);
    }
    if (x->canon[0] || !x->chips[0]) {
        kv(x, x->chips[0] ? "Filter, and the expression" : "Filter",
           x->canon[0] ? x->canon : x->nnamed ? "none: the packets the finding's evidence names" : "none");
    }
    kvf(x, "Packets in the scope, held", "%u", (unsigned)c->packets);
    kvf(x, "Of them, with their bytes", "%u", (unsigned)c->whole);
    kvf(x, "Of them, summary only", "%u", (unsigned)c->summary_only);
    if (x->ev_src != EV_NONE) {
        kvf(x, "Named by the finding and gone from the buffer", "%u", (unsigned)c->expired);
    }
    if (x->nnamed) {
        snprintf(named, sizeof(named), "%u (%s)", (unsigned)x->named[0], where_of(x, x->named[0]));
        if (x->nnamed > 1) {
            size_t at = strlen(named);

            snprintf(named + at, sizeof(named) - at, ", %u (%s)", (unsigned)x->named[1], where_of(x, x->named[1]));
        }
        kv(x, "Packets the finding names", named);
    }
    puts_(x, "</table>\n");
    if (x->all) {
        puts_(x, "<p>Every table is listed whole, as the capture's analyses hold it.</p>\n");
    } else {
        puts_(x, "<p>The tables list the rows the scope's packets still in the buffer touch: the flows they belong to, "
                 "those flows' ends and services, the devices that sent or received them, and the findings and PORT "
                 "rows whose evidence is one of them. Packets that left the buffer were not checked.</p>\n");
    }
}

static void sect_left(struct ppc_export *x)
{
    const struct ppc_export_view *v = x->v;
    struct xdesc d;
    char b[CLINE];
    uint32_t left = v->store->first_seq > 1 ? v->store->first_seq - 1u : 0;

    puts_(x, "<ul>\n");
    li(x, "Names DNS answers gave to addresses: withheld. They stay on the unit's screens while the capture lives.");
    li(x, "DHCP host names, EAP identities and any other text a station sent about itself: withheld.");
    if (!v->air) {
        snprintf(b, sizeof(b), "%s",
                 level_full(v)
                     ? "PORT neighbours: named as the FULL capture file names them."
                     : "PORT neighbours: named only when they advertise an infrastructure capability (bridge, router, "
                       "access point and the like); other neighbours' names and port ids are withheld.");
        li(x, b);
    } else {
        snprintf(b, sizeof(b), "AIR stations: by the session's pseudonym; %u station entries not in a pseudonym's form "
                               "were withheld.",
                 (unsigned)x->withheld);
        li(x, b);
        li(x, level_full(v) ? "AIR network names: as the FULL capture file names them."
                            : "AIR network names: by the session's pseudonym of each.");
        li(x, "Findings: none. No conclusion is drawn from 802.11 frames.");
    }
    desc_of(v, &d);
    if (d.keep == PPC_KEEP_HEADERS) {
        li(x, "Payload: HEADERS kept headers and network plumbing only.");
    } else if (d.keep != PPC_KEEP_FULL) {
        li(x, "Payload: left out: no readable record says that the capture kept FULL.");
    }
    snprintf(b, sizeof(b), "Packets that left the buffer before this report: %u; only the tables' counts remain of "
                           "them%s.",
             (unsigned)left, !x->all && left ? ", and the scope was not checked against them" : "");
    li(x, b);
    if (d.have_counts) {
        snprintf(b, sizeof(b), "Frames counted but not stored: %llu when the capture fell behind, %llu on HOLD.",
                 (unsigned long long)d.shed, (unsigned long long)d.held);
    } else {
        snprintf(b, sizeof(b), "Frames counted but not stored when it was captured: not known.");
    }
    li(x, b);
    li(x, d.live == 1   ? "Losses before the capture socket (radio, a mirror port's source, the NIC, its driver and bus) "
                          "are not counted."
          : d.live == 0 ? "A replay counts no loss."
                        : "Losses when it was captured: not known.");
    snprintf(b, sizeof(b), "Lists cut: flows to the top %u by bytes, talkers to the top %u, devices to %u; the CSV "
                           "tables list every row.",
             (unsigned)PPC_EXPORT_REPORT_FLOWS, (unsigned)PPC_EXPORT_REPORT_TALKERS,
             (unsigned)PPC_EXPORT_REPORT_DEVICES);
    li(x, b);
    li(x, "Packet numbers are the session's: frame numbers of a capture file are not given.");
    li(x, "No verdict: a finding is worth a look, not proof of a fault.");
    puts_(x, "</ul>\n");
}

static void sect_open(struct ppc_export *x, int part)
{
    const struct rsect *s = &rsects[part];

    puts_(x, "<section>\n<h2>");
    html_text(x, part == RS_DEVICES && x->v->air ? "AIR: access points and stations" : s->title);
    puts_(x, "</h2>\n");
    if (part == RS_DEVICES && x->v->air) {
        puts_(x, "<p>Access points by BSSID, stations by the session's pseudonym; the most frames first.</p>\n");
    } else if (part == RS_FINDINGS && x->v->air) {
        puts_(x, "<p>AIR draws no conclusions: no finding is made of 802.11 frames.</p>\n");
    } else if (s->intro) {
        puts_(x, "<p>");
        html_text(x, s->intro);
        puts_(x, "</p>\n");
    }
    switch (part) {
    case RS_CAPTURE:
        sect_capture(x);
        return;
    case RS_SCOPE:
        sect_scope(x);
        return;
    case RS_LEFT:
        sect_left(x);
        return;
    default:
        break;
    }
    if (!s->row || (part == RS_FINDINGS && x->v->air)) {
        return;
    }
    puts_(x, "<table>\n");
    if (part == RS_DEVICES && x->v->air) {
        head(x, air_hcols, sizeof(air_hcols) / sizeof(air_hcols[0]));
    } else {
        head(x, s->cols, s->ncols);
    }
}

static void sect_close(struct ppc_export *x, int part)
{
    const struct rsect *s = &rsects[part];

    if (s->row && !(part == RS_FINDINGS && x->v->air)) {
        if (x->sect_rows == 0) {
            putf(x, "<tr><td colspan=\"%u\">None %s.</td></tr>\n", s->ncols ? s->ncols : 1u,
                 x->all ? "in this capture" : "in this scope");
        }
        puts_(x, "</table>\n");
        if (s->cap && x->sect_rows >= s->cap) {
            putf(x, "<p>The first %u listed.</p>\n", (unsigned)s->cap);
        }
    }
    puts_(x, "</section>\n");
}

static int body_report(struct ppc_export *x, uint32_t budget)
{
    uint32_t n = 0;

    while (x->part < RS_COUNT && n < budget && !x->err) {
        const struct rsect *s = &rsects[x->part];
        int ended = 1;

        if (!x->sect_open) {
            if (!sect_present(x, x->part)) {
                x->part++;
                continue;
            }
            sect_open(x, x->part);
            x->sect_open = 1;
            x->next = 0;
            x->sect_rows = 0;
            x->nrows = 0;
            x->rowi = 0;
        }
        if (s->row && !(x->part == RS_FINDINGS && x->v->air)) {
            ended = 0;
            while (n < budget && (s->cap == 0 || x->sect_rows < s->cap)) {
                int rc = s->row(x, x->next, 1);

                if (rc < 0) {
                    ended = 1;
                    break;
                }
                x->next++;
                n++;
                if (rc > 0) {
                    x->sect_rows++;
                    x->done++;
                }
            }
            if (s->cap && x->sect_rows >= s->cap) {
                ended = 1;
            }
        }
        if (!ended) {
            return 1;
        }
        sect_close(x, x->part);
        x->sect_open = 0;
        x->part++;
    }
    return x->part < RS_COUNT;
}

/* ---- the engine ----------------------------------------------------------------------------------- */

int ppc_export_count(struct ppc_export *x, const struct ppc_export_view *v, const struct ppc_export_spec *xs,
                     struct ppc_export_counts *c)
{
    int rc = resolve(x, v, xs);

    if (c) {
        memset(c, 0, sizeof(*c));
    }
    if (rc != PPC_XE_OK) {
        x->phase = PH_IDLE;
        return rc;
    }
    count_all(x);
    if (c) {
        *c = x->cnt;
    }
    x->phase = PH_IDLE;
    return PPC_XE_OK;
}

int ppc_export_begin(struct ppc_export *x, const struct ppc_export_view *v, const struct ppc_export_spec *xs, int fd)
{
    int rc = ppc_export_count(x, v, xs, NULL);
    const struct ppc_export_counts *c = &x->cnt;
    unsigned fmt;

    if (rc != PPC_XE_OK) {
        return rc;
    }
    fmt = x->xs.format;
    if (fmt == PPC_XF_PCAPNG || fmt == PPC_XF_PCAP ? c->whole == 0
        : fmt == PPC_XF_CSV                         ? c->rows == 0
                                                    : c->packets + c->expired == 0) {
        return PPC_XE_EMPTY;
    }
    if (c->bytes > PPC_EXPORT_MAX_BYTES) {
        return PPC_XE_TOOLARGE;
    }
    x->out.fd = fd;
    x->out.bytes = 0;
    x->out.err = 0;
    x->olen = 0;
    x->err = PPC_XE_OK;
    x->phase = PH_HEAD;
    x->part = 0;
    x->sect_open = 0;
    x->done = 0;
    x->next = 0;
    x->last = recs(x); /* packet files: the place in rec_at()'s order */
    x->total = fmt <= PPC_XF_PCAP ? c->whole : c->rows;
    x->omitted = fmt <= PPC_XF_PCAP ? c->summary_only + c->expired : c->expired;
    x->gap = fmt == PPC_XF_PCAPNG ? initial_gap(x) : 0;
    x->gap_empty = 0;
    x->last_ns = 0;
    x->nrows = 0;
    x->rowi = 0;
    x->hev_n = 0;
    return PPC_XE_OK;
}

void ppc_export_output(struct ppc_export *x, int fd)
{
    x->out.fd = fd;
}

static void write_head(struct ppc_export *x)
{
    switch (x->xs.format) {
    case PPC_XF_PCAPNG:
        ng_head(x);
        break;
    case PPC_XF_PCAP:
        if (ppc_pcap_write_header_linktype(x->out.fd, SNAPLEN,
                                           x->v->air ? PPC_PCAP_LINKTYPE_RADIOTAP : PPC_PCAP_LINKTYPE_ETHERNET) != 0) {
            failed(x, errno);
        } else {
            x->out.bytes += PPC_PCAP_HEADER_LEN;
        }
        break;
    case PPC_XF_CSV:
        if (of_recording(x)) {
            rec_head(x);
        } else {
            csv_head(x);
        }
        break;
    default:
        report_top(x);
        break;
    }
}

int ppc_export_step(struct ppc_export *x, uint32_t budget)
{
    int more;

    if (x->err || x->phase == PH_FAILED) {
        return -1;
    }
    if (x->phase != PH_HEAD && x->phase != PH_BODY) {
        return 0;
    }
    if (budget == 0) {
        budget = 1;
    }
    if (x->phase == PH_HEAD) {
        if (x->out.fd < 0) {
            return failed(x, EBADF);
        }
        write_head(x);
        x->phase = PH_BODY;
        if (x->err) {
            return -1;
        }
    }
    switch (x->xs.format) {
    case PPC_XF_PCAPNG:
    case PPC_XF_PCAP:
        more = body_packets(x, budget);
        break;
    case PPC_XF_CSV:
        more = body_rows(x, table_fn(x->xs.table), budget);
        break;
    default:
        more = body_report(x, budget);
        break;
    }
    if (x->err) {
        return -1;
    }
    if (!more) {
        x->phase = PH_TAIL;
    }
    return more ? 1 : 0;
}

int ppc_export_finish(struct ppc_export *x)
{
    if (x->err || x->phase == PH_FAILED) {
        return -1;
    }
    while (x->phase == PH_HEAD || x->phase == PH_BODY) {
        int rc = ppc_export_step(x, 4096u);

        if (rc < 0) {
            return -1;
        }
    }
    if (x->phase == PH_TAIL) {
        if (x->xs.format == PPC_XF_PCAPNG) {
            ng_end(x);
        } else if (x->xs.format == PPC_XF_REPORT) {
            puts_(x, "<footer>Made by PacketShark on the unit from the capture's own tables. Nothing was sent "
                     "anywhere; the file leaves the unit as saved captures do.</footer>\n</body>\n</html>\n");
        }
        if (flush(x) != 0) {
            return -1;
        }
        x->phase = PH_DONE;
    }
    return x->phase == PH_DONE ? 0 : -1;
}

void ppc_export_abort(struct ppc_export *x)
{
    x->olen = 0;
    x->out.fd = -1;
    x->phase = PH_IDLE;
}
