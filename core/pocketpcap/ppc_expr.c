/*
 * pocketpcap: filter expressions. See ppc_expr.h for the grammar and what
 * each term means.
 *
 * Shape: a lexer that hands out one token at a time, a recursive-descent
 * parser whose depth is the parentheses' (at most PPC_EXPR_DEPTH), and a
 * postfix program it emits as it goes. Matching runs the program over a
 * stack of truth values. The canonical text is rebuilt from the program,
 * with the parentheses precedence needs and no more. No allocation, no
 * clock, nothing read but the text and the record.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_expr.h"
#include "ppc_flow.h"
#include "ppc_l2ctl.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

enum term_kind {
    K_NONE = 0,
    K_HOST,      /* side; len 4 or 16; a */
    K_NET,       /* len: the prefix; op: 4 or 16; a, cleared past the prefix */
    K_MAC,       /* side; a[0..5] */
    K_PORT,      /* side; lo */
    K_PORTRANGE, /* lo .. hi */
    K_VLAN,      /* lo */
    K_IN,
    K_OUT,
    K_PROTO,     /* op: enum proto */
    K_FLOW,      /* lo: the flow's id */
    K_LEN,       /* op: enum cmp; lo (.. hi for a range) */
    K_TIME,      /* lo <= rel_ns < hi */
    K_FINDING,   /* lo: PPC_SIG_* bits; op 1 when one was named */
    K_PINNED,
    K_COUNT
};

enum proto {
    P_TCP = 0,
    P_UDP,
    P_ICMP,
    P_ICMP6,
    P_ARP,
    P_IP,
    P_IP6,
    P_DNS,
    P_DHCP,
    P_DHCP6,
    P_MDNS,
    P_NTP,
    P_LLDP,
    P_CDP,
    P_STP,
    P_EAPOL,
    P_OTHER,
    P_COUNT
};

static const char *const proto_words[P_COUNT] = { "tcp", "udp",  "icmp",  "icmp6", "arp", "ip",  "ip6",   "dns",  "dhcp",
                                                  "dhcp6", "mdns", "ntp", "lldp",  "cdp", "stp", "eapol", "other" };

enum cmp { C_LT = 0, C_LE, C_GT, C_GE, C_EQ, C_RANGE };
static const char *const cmp_words[C_RANGE] = { "<", "<=", ">", ">=", "=" };

/* The findings by name, in the order of their PPC_SIG_* bits. */
static const char *const finding_words[PPC_SIGNAL_COUNT] = { "retrans",       "rst",       "dnsfail", "unreach",
                                                             "synunanswered", "dnsnoreply" };
_Static_assert(PPC_SIGNAL_COUNT == 6, "a finding name for every signal");
_Static_assert(PPC_EXPR_OPS <= 0xf0u, "term indices stay below the operator codes");

/* Operator codes in ops[]; anything below PPC_EXPR_TERMS is a term. */
#define OP_AND 0xf0u
#define OP_OR 0xf1u
#define OP_NOT 0xf2u

#define NS_PER_S 1000000000ull
#define TIME_MAX_S 4294967295ull /* seconds; their nanoseconds fit 64 bits */

/* ---- the lexer ---------------------------------------------------------------------------- */

enum tok { T_END = 0, T_LP, T_RP, T_WORD, T_CMP, T_BAD };

struct parser {
    const char *s;
    uint32_t n;            /* the text's length */
    uint32_t pos;          /* the next byte to read */
    enum tok tok;          /* the current token */
    uint32_t at;           /* where it starts */
    char w[PPC_EXPR_TEXT]; /* a word, lower case; a comparison as typed */
    uint32_t depth;        /* parentheses open now */
    struct ppc_expr *e;
    int bad;
    uint32_t err_pos;
    const char *why;
};

static void fail(struct parser *p, uint32_t at, const char *why)
{
    if (!p->bad) {
        p->bad = 1;
        p->err_pos = at;
        p->why = why;
    }
}

static int word_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == ':' ||
           c == '/' || c == '-' || c == '_';
}

static int cmp_char(char c)
{
    return c == '<' || c == '>' || c == '=';
}

static void next(struct parser *p)
{
    uint32_t i = 0;
    char c;

    if (p->bad) {
        p->tok = T_END;
        return;
    }
    while (p->pos < p->n && p->s[p->pos] == ' ') {
        p->pos++;
    }
    p->at = p->pos;
    p->w[0] = '\0';
    if (p->pos >= p->n) {
        p->tok = T_END;
        return;
    }
    c = p->s[p->pos];
    if (c == '(' || c == ')') {
        p->pos++;
        p->tok = c == '(' ? T_LP : T_RP;
        return;
    }
    if (cmp_char(c)) {
        while (p->pos < p->n && cmp_char(p->s[p->pos]) && i + 1 < sizeof(p->w)) {
            p->w[i++] = p->s[p->pos++];
        }
        p->w[i] = '\0';
        p->tok = T_CMP;
        return;
    }
    if (!word_char(c)) {
        p->tok = T_BAD;
        fail(p, p->pos, "BAD CHARACTER");
        return;
    }
    while (p->pos < p->n && word_char(p->s[p->pos]) && i + 1 < sizeof(p->w)) {
        c = p->s[p->pos++];
        p->w[i++] = (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    p->w[i] = '\0';
    p->tok = T_WORD;
}

static int is_word(const struct parser *p, const char *w)
{
    return p->tok == T_WORD && strcmp(p->w, w) == 0;
}

/* ---- numbers and addresses ------------------------------------------------------------------- */

/* Decimal digits only, at most max. 0, or -1. */
static int num(const char *s, size_t len, uint64_t max, uint64_t *out)
{
    uint64_t v = 0;
    size_t i;

    if (len == 0 || len > 20) {
        return -1;
    }
    for (i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return -1;
        }
        if (v > (max - (uint64_t)(s[i] - '0')) / 10u) {
            return -1;
        }
        v = v * 10u + (uint64_t)(s[i] - '0');
    }
    *out = v;
    return 0;
}

static int digits_only(const char *s, size_t len)
{
    size_t i;

    for (i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
    }
    return len > 0;
}

/* "<n>-<m>": the two halves, or -1 without exactly one dash between digits. */
static int split_range(const char *s, const char **a, size_t *alen, const char **b, size_t *blen)
{
    const char *dash = strchr(s, '-');

    if (!dash || strchr(dash + 1, '-')) {
        return -1;
    }
    *a = s;
    *alen = (size_t)(dash - s);
    *b = dash + 1;
    *blen = strlen(dash + 1);
    return *alen && *blen ? 0 : -1;
}

/* Seconds with up to nine decimals, as nanoseconds. */
static int seconds(const char *s, size_t len, uint64_t *ns)
{
    const char *dot = memchr(s, '.', len);
    size_t ilen = dot ? (size_t)(dot - s) : len;
    uint64_t whole;
    uint64_t frac = 0;
    size_t i;

    if (num(s, ilen, TIME_MAX_S, &whole) != 0) {
        return -1;
    }
    if (dot) {
        size_t flen = len - ilen - 1u;

        if (flen == 0 || flen > 9 || !digits_only(dot + 1, flen)) {
            return -1;
        }
        for (i = 0; i < 9; i++) {
            frac = frac * 10u + (i < flen ? (uint64_t)(dot[1 + i] - '0') : 0u);
        }
    }
    *ns = whole * NS_PER_S + frac;
    return 0;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

/* "aa:bb:cc:dd:ee:ff" (or with dashes), lower case already. */
static int mac_parse(const char *t, uint8_t out[6])
{
    char sep;
    int i;

    if (strlen(t) != 17) {
        return -1;
    }
    sep = t[2];
    if (sep != ':' && sep != '-') {
        return -1;
    }
    for (i = 0; i < 6; i++) {
        int hi = hexval(t[i * 3]);
        int lo = hexval(t[i * 3 + 1]);

        if (hi < 0 || lo < 0 || (i < 5 && t[i * 3 + 2] != sep)) {
            return -1;
        }
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return 0;
}

/* An IPv4 or IPv6 address: its length (4, 16), or 0. */
static int addr_parse(const char *t, uint8_t out[16])
{
    struct in_addr a4;
    struct in6_addr a6;

    memset(out, 0, 16);
    if (strchr(t, ':') == NULL && inet_pton(AF_INET, t, &a4) == 1) {
        memcpy(out, &a4, 4);
        return 4;
    }
    if (strchr(t, ':') != NULL && inet_pton(AF_INET6, t, &a6) == 1) {
        memcpy(out, &a6, 16);
        return 16;
    }
    return 0;
}

static void clear_past(uint8_t *a, unsigned alen, unsigned prefix)
{
    unsigned i;

    for (i = 0; i < alen; i++) {
        unsigned bits = prefix > i * 8u ? prefix - i * 8u : 0u;

        if (bits < 8u) {
            a[i] &= (uint8_t)(0xffu << (8u - bits));
        }
    }
}

/* ---- the parser ------------------------------------------------------------------------------- */

static void emit(struct parser *p, unsigned op, uint32_t at)
{
    if (p->bad) {
        return;
    }
    if (p->e->nops >= PPC_EXPR_OPS) {
        fail(p, at, "TOO COMPLEX");
        return;
    }
    p->e->ops[p->e->nops++] = (uint8_t)op;
}

static struct ppc_expr_term *new_term(struct parser *p)
{
    struct ppc_expr_term *t;

    if (p->e->nterms >= PPC_EXPR_TERMS) {
        fail(p, p->at, "TOO MANY TERMS");
        return NULL;
    }
    t = &p->e->terms[p->e->nterms];
    memset(t, 0, sizeof(*t));
    return t;
}

/* The word after a keyword; its position is p->at. 0, or -1 (failed). */
static int argument(struct parser *p, const char *missing)
{
    next(p);
    if (p->bad) {
        return -1;
    }
    if (p->tok != T_WORD) {
        fail(p, p->at, missing);
        return -1;
    }
    return 0;
}

static void parse_or(struct parser *p);

/* One term, the current token its first word. Leaves the token after it. */
static void parse_term(struct parser *p)
{
    uint32_t start = p->at;
    struct ppc_expr_term *t;
    unsigned side = 0;
    uint64_t v;
    uint64_t v2;
    const char *a;
    const char *b;
    size_t alen;
    size_t blen;
    unsigned i;

    if (is_word(p, "src") || is_word(p, "dst")) {
        side = p->w[0] == 's' ? 1u : 2u;
        next(p);
        if (!is_word(p, "host") && !is_word(p, "mac") && !is_word(p, "port")) {
            fail(p, p->at, "EXPECTED HOST, MAC OR PORT");
            return;
        }
    }
    if (p->bad || !(t = new_term(p))) {
        return;
    }
    t->side = (uint8_t)side;
    if (is_word(p, "host")) {
        if (argument(p, "EXPECTED AN ADDRESS") != 0) {
            return;
        }
        t->kind = K_HOST;
        t->len = (uint8_t)addr_parse(p->w, t->a);
        if (!t->len) {
            fail(p, p->at, "BAD ADDRESS");
            return;
        }
    } else if (is_word(p, "net")) {
        char *slash;
        int alen4;

        if (argument(p, "EXPECTED A NETWORK") != 0) {
            return;
        }
        slash = strchr(p->w, '/');
        if (!slash) {
            fail(p, p->at, "NET NEEDS A PREFIX LENGTH");
            return;
        }
        *slash = '\0';
        alen4 = addr_parse(p->w, t->a);
        if (!alen4) {
            fail(p, p->at, "BAD ADDRESS");
            return;
        }
        if (num(slash + 1, strlen(slash + 1), (uint64_t)alen4 * 8u, &v) != 0) {
            fail(p, p->at + (uint32_t)(slash + 1 - p->w), "PREFIX OUT OF RANGE");
            return;
        }
        t->kind = K_NET;
        t->op = (uint8_t)alen4;
        t->len = (uint8_t)v;
        clear_past(t->a, (unsigned)alen4, (unsigned)v);
    } else if (is_word(p, "mac")) {
        if (argument(p, "EXPECTED A MAC") != 0) {
            return;
        }
        t->kind = K_MAC;
        t->len = 6;
        if (mac_parse(p->w, t->a) != 0) {
            fail(p, p->at, "BAD MAC");
            return;
        }
    } else if (is_word(p, "port")) {
        if (argument(p, "EXPECTED A PORT") != 0) {
            return;
        }
        t->kind = K_PORT;
        if (!digits_only(p->w, strlen(p->w))) {
            fail(p, p->at, "EXPECTED A PORT");
            return;
        }
        if (num(p->w, strlen(p->w), 65535u, &t->lo) != 0) {
            fail(p, p->at, "PORT OUT OF RANGE");
            return;
        }
    } else if (is_word(p, "portrange")) {
        if (argument(p, "EXPECTED A RANGE") != 0) {
            return;
        }
        t->kind = K_PORTRANGE;
        if (split_range(p->w, &a, &alen, &b, &blen) != 0 || !digits_only(a, alen) || !digits_only(b, blen)) {
            fail(p, p->at, "BAD RANGE");
            return;
        }
        if (num(a, alen, 65535u, &t->lo) != 0 || num(b, blen, 65535u, &t->hi) != 0) {
            fail(p, p->at, "PORT OUT OF RANGE");
            return;
        }
        if (t->lo > t->hi) {
            fail(p, p->at, "BAD RANGE");
            return;
        }
    } else if (is_word(p, "vlan")) {
        if (argument(p, "EXPECTED A VLAN") != 0) {
            return;
        }
        t->kind = K_VLAN;
        if (!digits_only(p->w, strlen(p->w))) {
            fail(p, p->at, "EXPECTED A VLAN");
            return;
        }
        if (num(p->w, strlen(p->w), 4095u, &t->lo) != 0) {
            fail(p, p->at, "VLAN OUT OF RANGE");
            return;
        }
    } else if (is_word(p, "flow")) {
        if (argument(p, "EXPECTED A FLOW") != 0) {
            return;
        }
        t->kind = K_FLOW;
        if (!digits_only(p->w, strlen(p->w))) {
            fail(p, p->at, "EXPECTED A FLOW");
            return;
        }
        if (num(p->w, strlen(p->w), UINT32_MAX, &t->lo) != 0 || t->lo == 0) {
            fail(p, p->at, "FLOW OUT OF RANGE");
            return;
        }
    } else if (is_word(p, "len")) {
        next(p);
        if (p->bad) {
            return;
        }
        t->kind = K_LEN;
        if (p->tok == T_CMP) {
            for (i = 0; i < C_RANGE && strcmp(p->w, cmp_words[i]) != 0; i++) {
            }
            if (i == C_RANGE) {
                fail(p, p->at, "BAD COMPARISON");
                return;
            }
            t->op = (uint8_t)i;
            if (argument(p, "EXPECTED A LENGTH") != 0) {
                return;
            }
            if (!digits_only(p->w, strlen(p->w))) {
                fail(p, p->at, "EXPECTED A LENGTH");
                return;
            }
            if (num(p->w, strlen(p->w), UINT32_MAX, &t->lo) != 0) {
                fail(p, p->at, "LENGTH OUT OF RANGE");
                return;
            }
        } else if (p->tok == T_WORD && strchr(p->w, '-')) {
            t->op = C_RANGE;
            if (split_range(p->w, &a, &alen, &b, &blen) != 0 || !digits_only(a, alen) || !digits_only(b, blen)) {
                fail(p, p->at, "BAD RANGE");
                return;
            }
            if (num(a, alen, UINT32_MAX, &t->lo) != 0 || num(b, blen, UINT32_MAX, &t->hi) != 0) {
                fail(p, p->at, "LENGTH OUT OF RANGE");
                return;
            }
            if (t->lo > t->hi) {
                fail(p, p->at, "BAD RANGE");
                return;
            }
        } else {
            fail(p, p->at, "EXPECTED A COMPARISON OR A RANGE");
            return;
        }
    } else if (is_word(p, "time")) {
        if (argument(p, "EXPECTED A TIME RANGE") != 0) {
            return;
        }
        t->kind = K_TIME;
        if (split_range(p->w, &a, &alen, &b, &blen) != 0 || seconds(a, alen, &v) != 0 || seconds(b, blen, &v2) != 0) {
            fail(p, p->at, "BAD TIME RANGE");
            return;
        }
        if (v >= v2) {
            fail(p, p->at, "BAD TIME RANGE");
            return;
        }
        t->lo = v;
        t->hi = v2;
    } else if (is_word(p, "finding")) {
        t->kind = K_FINDING;
        t->lo = PPC_SIG_FINDINGS_ALL;
        next(p);
        for (i = 0; p->tok == T_WORD && i < PPC_SIGNAL_COUNT; i++) {
            if (strcmp(p->w, finding_words[i]) == 0) {
                t->lo = 1u << i;
                t->op = 1;
                next(p);
                break;
            }
        }
        p->e->nterms++;
        emit(p, p->e->nterms - 1u, start);
        return; /* the token after it is read already */
    } else if (is_word(p, "in") || is_word(p, "out") || is_word(p, "pinned")) {
        t->kind = p->w[0] == 'i' ? K_IN : p->w[0] == 'o' ? K_OUT : K_PINNED;
    } else {
        for (i = 0; i < P_COUNT && !is_word(p, proto_words[i]); i++) {
        }
        if (i == P_COUNT) {
            fail(p, p->at, "UNKNOWN WORD");
            return;
        }
        t->kind = K_PROTO;
        t->op = (uint8_t)i;
    }
    p->e->nterms++;
    emit(p, p->e->nterms - 1u, start);
    next(p);
}

static void parse_atom(struct parser *p)
{
    if (p->bad) {
        return;
    }
    switch (p->tok) {
    case T_LP: {
        uint32_t at = p->at;

        if (p->depth >= PPC_EXPR_DEPTH) {
            fail(p, at, "TOO DEEP");
            return;
        }
        p->depth++;
        next(p);
        parse_or(p);
        if (p->bad) {
            return;
        }
        if (p->tok != T_RP) {
            fail(p, p->at, "MISSING )");
            return;
        }
        p->depth--;
        next(p);
        return;
    }
    case T_WORD:
        if (is_word(p, "and") || is_word(p, "or") || is_word(p, "not")) {
            fail(p, p->at, "EXPECTED A TERM");
            return;
        }
        parse_term(p);
        return;
    case T_RP:
        fail(p, p->at, "UNEXPECTED )");
        return;
    case T_CMP:
    case T_END:
    default:
        fail(p, p->at, "EXPECTED A TERM");
        return;
    }
}

static void parse_not(struct parser *p)
{
    if (is_word(p, "not")) {
        uint32_t at = p->at;

        next(p);
        parse_atom(p);
        emit(p, OP_NOT, at);
        return;
    }
    parse_atom(p);
}

static int starts_atom(const struct parser *p)
{
    return p->tok == T_LP || (p->tok == T_WORD && !is_word(p, "or") && !is_word(p, "and"));
}

static void parse_and(struct parser *p)
{
    parse_not(p);
    while (!p->bad) {
        uint32_t at = p->at;

        if (is_word(p, "and")) {
            next(p);
        } else if (!starts_atom(p)) {
            break;
        }
        parse_not(p);
        emit(p, OP_AND, at);
    }
}

static void parse_or(struct parser *p)
{
    parse_and(p);
    while (!p->bad && is_word(p, "or")) {
        uint32_t at = p->at;

        next(p);
        parse_and(p);
        emit(p, OP_OR, at);
    }
}

static void set_empty(struct ppc_expr *e)
{
    memset(e, 0, sizeof(*e));
    e->empty = 1;
}

static void say_why(char *why, size_t whylen, const char *text)
{
    if (why && whylen) {
        snprintf(why, whylen, "%s", text);
    }
}

int ppc_expr_compile(const char *text, struct ppc_expr *out, uint32_t *err_pos, char *why, size_t whylen)
{
    struct parser p;
    char canon[PPC_EXPR_TEXT];
    size_t len;

    if (err_pos) {
        *err_pos = 0;
    }
    say_why(why, whylen, "");
    if (!out) {
        return -1;
    }
    set_empty(out);
    if (!text) {
        return 0;
    }
    len = strnlen(text, PPC_EXPR_TEXT);
    if (len >= PPC_EXPR_TEXT) {
        if (err_pos) {
            *err_pos = PPC_EXPR_TEXT - 1u;
        }
        say_why(why, whylen, "TOO LONG");
        return -1;
    }
    memset(&p, 0, sizeof(p));
    p.s = text;
    p.n = (uint32_t)len;
    p.e = out;
    out->empty = 0;
    next(&p);
    if (!p.bad && p.tok == T_END) {
        set_empty(out);
        return 0;
    }
    parse_or(&p);
    if (!p.bad && p.tok != T_END) {
        fail(&p, p.at, p.tok == T_RP ? "UNEXPECTED )" : "EXPECTED AND OR OR");
    }
    if (!p.bad && (ppc_expr_text(out, canon, sizeof(canon)), canon[0] == '\0')) {
        fail(&p, p.n, "TOO LONG"); /* its canonical text would not fit */
    }
    if (p.bad) {
        set_empty(out);
        if (err_pos) {
            *err_pos = p.err_pos;
        }
        say_why(why, whylen, p.why);
        return -1;
    }
    return 0;
}

/* ---- matching ------------------------------------------------------------------------------------ */

static int sides(unsigned side, int s, int d)
{
    return side == 1 ? s : side == 2 ? d : (s || d);
}

static int ip_record(const struct ppc_record *r)
{
    return !(r->flags & PPC_F_AIR) && (r->l3 == PPC_L3_IPV4 || r->l3 == PPC_L3_IPV6);
}

static int l2c(const struct ppc_record *r, unsigned kind)
{
    return !(r->flags & PPC_F_AIR) && r->info == PPC_INFO_L2CTL && r->a == kind;
}

static int proto_match(unsigned p, const struct ppc_record *r)
{
    switch (p) {
    case P_TCP:
        return ip_record(r) && r->l4 == 6;
    case P_UDP:
        return ip_record(r) && r->l4 == 17;
    case P_ICMP:
        return ip_record(r) && r->l3 == PPC_L3_IPV4 && r->l4 == 1;
    case P_ICMP6:
        return ip_record(r) && r->l3 == PPC_L3_IPV6 && r->l4 == 58;
    case P_ARP:
        return !(r->flags & PPC_F_AIR) && r->l3 == PPC_L3_ARP;
    case P_IP:
        return ip_record(r) && r->l3 == PPC_L3_IPV4;
    case P_IP6:
        return ip_record(r) && r->l3 == PPC_L3_IPV6;
    case P_DNS:
        return ip_record(r) && r->app == PPC_APP_DNS;
    case P_DHCP:
        return ip_record(r) && r->app == PPC_APP_DHCP;
    case P_DHCP6:
        return ip_record(r) && r->app == PPC_APP_DHCP6;
    case P_MDNS:
        return ip_record(r) && r->app == PPC_APP_MDNS;
    case P_NTP:
        return ip_record(r) && r->app == PPC_APP_NTP;
    case P_LLDP:
        return l2c(r, PPC_L2C_LLDP);
    case P_CDP:
        return l2c(r, PPC_L2C_CDP);
    case P_STP:
        return l2c(r, PPC_L2C_STP);
    case P_EAPOL:
        return l2c(r, PPC_L2C_EAPOL);
    case P_OTHER:
        return !proto_match(P_IP, r) && !proto_match(P_IP6, r) && !proto_match(P_ARP, r) && !proto_match(P_LLDP, r) &&
               !proto_match(P_CDP, r) && !proto_match(P_STP, r) && !proto_match(P_EAPOL, r);
    default:
        return 0;
    }
}

static int addr_in(const uint8_t *addr, const uint8_t *net, unsigned prefix)
{
    unsigned whole = prefix / 8u;
    unsigned bits = prefix % 8u;

    if (whole && memcmp(addr, net, whole) != 0) {
        return 0;
    }
    return bits == 0 || ((addr[whole] ^ net[whole]) & (uint8_t)(0xffu << (8u - bits))) == 0;
}

static int family(const struct ppc_record *r, unsigned alen)
{
    if (r->flags & PPC_F_AIR) {
        return 0;
    }
    return alen == 4 ? (r->l3 == PPC_L3_IPV4 || r->l3 == PPC_L3_ARP) : alen == 16 && r->l3 == PPC_L3_IPV6;
}

/* What one match has looked up already: a record's flow is probed once,
 * however many `flow` terms ask. */
struct memo {
    int flow_known;
    uint32_t flow_id;
};

static int term_match(const struct ppc_expr_term *t, const struct ppc_record *r, int pinned, const struct ppc_expr_ctx *c,
                      struct memo *mo)
{
    uint64_t v;

    switch (t->kind) {
    case K_HOST:
        return family(r, t->len) && sides(t->side, memcmp(r->src, t->a, t->len) == 0, memcmp(r->dst, t->a, t->len) == 0);
    case K_NET:
        return family(r, t->op) && t->len <= t->op * 8u && (addr_in(r->src, t->a, t->len) || addr_in(r->dst, t->a, t->len));
    case K_MAC: {
        int s;
        int d;

        if (r->info == PPC_INFO_RUNT) {
            return 0;
        }
        s = memcmp(r->smac, t->a, 6) == 0;
        d = memcmp(r->dmac, t->a, 6) == 0;
        if (t->side == 0 && (r->flags & PPC_F_AIR) && r->src[14] && memcmp(r->src + 8, t->a, 6) == 0) {
            return 1; /* the access point the frame names */
        }
        return sides(t->side, s, d);
    }
    case K_PORT:
        if (!ip_record(r) || (r->l4 != 6 && r->l4 != 17) || (r->flags & PPC_F_NONFIRST)) {
            return 0;
        }
        return sides(t->side, r->sport == t->lo, r->dport == t->lo);
    case K_PORTRANGE:
        if (!ip_record(r) || (r->l4 != 6 && r->l4 != 17) || (r->flags & PPC_F_NONFIRST)) {
            return 0;
        }
        return (r->sport >= t->lo && r->sport <= t->hi) || (r->dport >= t->lo && r->dport <= t->hi);
    case K_VLAN:
        return !(r->flags & PPC_F_AIR) && (r->flags & PPC_F_VLAN) && r->vlan == t->lo;
    case K_IN:
        return (r->flags & (PPC_F_DIRKNOWN | PPC_F_OUT)) == PPC_F_DIRKNOWN;
    case K_OUT:
        return (r->flags & PPC_F_OUT) != 0;
    case K_PROTO:
        return proto_match(t->op, r);
    case K_FLOW:
        if (!c || !c->flow) {
            return 0;
        }
        if (!mo->flow_known) {
            mo->flow_id = ppc_flow_of((const struct ppc_flow *)c->flow, r);
            mo->flow_known = 1;
        }
        return mo->flow_id == t->lo;
    case K_LEN:
        v = r->wire_len;
        switch (t->op) {
        case C_LT:
            return v < t->lo;
        case C_LE:
            return v <= t->lo;
        case C_GT:
            return v > t->lo;
        case C_GE:
            return v >= t->lo;
        case C_EQ:
            return v == t->lo;
        case C_RANGE:
            return v >= t->lo && v <= t->hi;
        default:
            return 0;
        }
    case K_TIME:
        return r->rel_ns >= t->lo && r->rel_ns < t->hi;
    case K_FINDING:
        return (ppc_sig_findings(r->signal) & t->lo) != 0;
    case K_PINNED:
        return pinned != 0;
    default:
        return 0;
    }
}

int ppc_expr_match(const struct ppc_expr *e, const struct ppc_record *r, int pinned, const struct ppc_expr_ctx *c)
{
    uint8_t st[PPC_EXPR_OPS];
    struct memo mo = { 0, 0 };
    unsigned sp = 0;
    unsigned i;

    if (!e || e->empty || e->nops == 0) {
        return 1;
    }
    if (!r || e->nops > PPC_EXPR_OPS || e->nterms > PPC_EXPR_TERMS) {
        return 0;
    }
    for (i = 0; i < e->nops; i++) {
        unsigned op = e->ops[i];

        if (op < e->nterms) {
            if (sp >= PPC_EXPR_OPS) {
                return 0;
            }
            st[sp++] = (uint8_t)term_match(&e->terms[op], r, pinned, c, &mo);
        } else if (op == OP_NOT) {
            if (sp < 1) {
                return 0;
            }
            st[sp - 1] = (uint8_t)!st[sp - 1];
        } else if (op == OP_AND || op == OP_OR) {
            if (sp < 2) {
                return 0;
            }
            sp--;
            st[sp - 1] = (uint8_t)(op == OP_AND ? (st[sp - 1] && st[sp]) : (st[sp - 1] || st[sp]));
        } else {
            return 0;
        }
    }
    return sp == 1 && st[0];
}

unsigned ppc_expr_needs(const struct ppc_expr *e)
{
    unsigned needs = 0;
    unsigned i;

    if (!e || e->empty || e->nops == 0) {
        return 0;
    }
    for (i = 0; i < e->nterms && i < PPC_EXPR_TERMS; i++) {
        switch (e->terms[i].kind) {
        case K_PINNED:
            needs |= PPC_EXPR_NEEDS_PINNED;
            break;
        case K_FLOW:
            needs |= PPC_EXPR_NEEDS_FLOW;
            break;
        case K_FINDING:
            needs |= PPC_EXPR_NEEDS_FINDING;
            break;
        default:
            break;
        }
    }
    return needs;
}

/* ---- the canonical text ------------------------------------------------------------------------------ */

struct out {
    char *b;
    size_t n;
    size_t o;
    int over;
};

static void put(struct out *w, const char *s)
{
    size_t len = strlen(s);

    if (w->over || w->o + len >= w->n) {
        w->over = 1;
        return;
    }
    memcpy(w->b + w->o, s, len + 1);
    w->o += len;
}

static void put_u(struct out *w, uint64_t v)
{
    char t[24];

    snprintf(t, sizeof(t), "%llu", (unsigned long long)v);
    put(w, t);
}

static void put_seconds(struct out *w, uint64_t ns)
{
    char t[40];
    int k = snprintf(t, sizeof(t), "%llu", (unsigned long long)(ns / NS_PER_S));

    if (ns % NS_PER_S && k > 0) {
        int e = k + snprintf(t + k, sizeof(t) - (size_t)k, ".%09llu", (unsigned long long)(ns % NS_PER_S));

        while (e > k && t[e - 1] == '0') {
            t[--e] = '\0';
        }
    }
    put(w, t);
}

static void put_addr(struct out *w, const uint8_t *a, unsigned alen)
{
    char t[INET6_ADDRSTRLEN];

    if (!inet_ntop(alen == 16 ? AF_INET6 : AF_INET, a, t, sizeof(t))) {
        w->over = 1;
        return;
    }
    put(w, t);
}

static void put_term(struct out *w, const struct ppc_expr_term *t)
{
    char m[24];

    if (t->side == 1 || t->side == 2) {
        put(w, t->side == 1 ? "src " : "dst ");
    }
    switch (t->kind) {
    case K_HOST:
        put(w, "host ");
        put_addr(w, t->a, t->len);
        return;
    case K_NET:
        put(w, "net ");
        put_addr(w, t->a, t->op);
        put(w, "/");
        put_u(w, t->len);
        return;
    case K_MAC:
        snprintf(m, sizeof(m), "%02x:%02x:%02x:%02x:%02x:%02x", t->a[0], t->a[1], t->a[2], t->a[3], t->a[4], t->a[5]);
        put(w, "mac ");
        put(w, m);
        return;
    case K_PORT:
        put(w, "port ");
        put_u(w, t->lo);
        return;
    case K_PORTRANGE:
        put(w, "portrange ");
        put_u(w, t->lo);
        put(w, "-");
        put_u(w, t->hi);
        return;
    case K_VLAN:
        put(w, "vlan ");
        put_u(w, t->lo);
        return;
    case K_IN:
        put(w, "in");
        return;
    case K_OUT:
        put(w, "out");
        return;
    case K_PROTO:
        put(w, t->op < P_COUNT ? proto_words[t->op] : "?");
        w->over |= t->op >= P_COUNT;
        return;
    case K_FLOW:
        put(w, "flow ");
        put_u(w, t->lo);
        return;
    case K_LEN:
        put(w, "len ");
        if (t->op == C_RANGE) {
            put_u(w, t->lo);
            put(w, "-");
            put_u(w, t->hi);
        } else if (t->op < C_RANGE) {
            put(w, cmp_words[t->op]);
            put(w, " ");
            put_u(w, t->lo);
        } else {
            w->over = 1;
        }
        return;
    case K_TIME:
        put(w, "time ");
        put_seconds(w, t->lo);
        put(w, "-");
        put_seconds(w, t->hi);
        return;
    case K_FINDING: {
        unsigned i;

        put(w, "finding");
        for (i = 0; t->op && i < PPC_SIGNAL_COUNT; i++) {
            if (t->lo == (1u << i)) {
                put(w, " ");
                put(w, finding_words[i]);
            }
        }
        return;
    }
    case K_PINNED:
        put(w, "pinned");
        return;
    default:
        w->over = 1;
        return;
    }
}

/* The tree the postfix program makes: each operator's operands. */
struct tree {
    int16_t l[PPC_EXPR_OPS];
    int16_t r[PPC_EXPR_OPS];
};

static unsigned prec(const struct ppc_expr *e, int i)
{
    switch (e->ops[i]) {
    case OP_OR:
        return 1;
    case OP_AND:
        return 2;
    case OP_NOT:
        return 3;
    default:
        return 4;
    }
}

/* Node i, in parentheses when its precedence is below min. Depth: at most
 * the program's length. */
static void put_node(struct out *w, const struct ppc_expr *e, const struct tree *t, int i, unsigned min)
{
    unsigned op = e->ops[i];
    int paren = prec(e, i) < min;

    if (w->over) {
        return;
    }
    if (paren) {
        put(w, "(");
    }
    if (op == OP_AND || op == OP_OR) {
        put_node(w, e, t, t->l[i], op == OP_OR ? 1u : 2u);
        put(w, op == OP_OR ? " or " : " and ");
        put_node(w, e, t, t->r[i], op == OP_OR ? 1u : 2u);
    } else if (op == OP_NOT) {
        put(w, "not ");
        put_node(w, e, t, t->l[i], 4u);
    } else {
        put_term(w, &e->terms[op]);
    }
    if (paren) {
        put(w, ")");
    }
}

const char *ppc_expr_text(const struct ppc_expr *e, char *buf, size_t n)
{
    struct tree t;
    int16_t st[PPC_EXPR_OPS];
    unsigned sp = 0;
    unsigned i;
    struct out w;

    if (!buf || n == 0) {
        return buf;
    }
    buf[0] = '\0';
    if (!e || e->empty || e->nops == 0 || e->nops > PPC_EXPR_OPS || e->nterms > PPC_EXPR_TERMS) {
        return buf;
    }
    for (i = 0; i < e->nops; i++) {
        unsigned op = e->ops[i];

        t.l[i] = t.r[i] = -1;
        if (op < e->nterms) {
            st[sp++] = (int16_t)i;
        } else if (op == OP_NOT && sp >= 1) {
            t.l[i] = st[sp - 1];
            st[sp - 1] = (int16_t)i;
        } else if ((op == OP_AND || op == OP_OR) && sp >= 2) {
            t.r[i] = st[--sp];
            t.l[i] = st[sp - 1];
            st[sp - 1] = (int16_t)i;
        } else {
            return buf; /* not a program compile makes */
        }
    }
    if (sp != 1) {
        return buf;
    }
    w.b = buf;
    w.n = n;
    w.o = 0;
    w.over = 0;
    put_node(&w, e, &t, st[0], 0);
    if (w.over) {
        buf[0] = '\0';
    }
    return buf;
}
