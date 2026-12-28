/*
 * PacketShark's line protocol. See ppc_proto.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_proto.h"

#include <arpa/inet.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ppc_sanitize(char *s)
{
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;

        if (c < 0x20 || c >= 0x7f) {
            *s = '.';
        }
    }
}

void ppc_sanitize_marks(char *s)
{
    unsigned char *p = (unsigned char *)s;

    while (p && *p) {
        if (p[0] == 0xc2 && p[1] == 0xb7) {
            p += 2; /* the middle dot */
        } else if (p[0] == 0xe2 && p[1] == 0x86 && p[2] == 0x92) {
            p += 3; /* the right arrow */
        } else {
            if (*p < 0x20 || *p >= 0x7f) {
                *p = '.';
            }
            p++;
        }
    }
}

/* ---- names ------------------------------------------------------------------------- */

static const char *const state_names[] = { "idle", "capturing", "hold", "saving", "stopped" };
static const char *const reason_names[] = { "none", "user", "limit", "link", "end", "error", "storage", "receiver" };
static const char *const cfilter_ids[PPC_CFILTER_COUNT] = { "all", "ip", "names", "noself" };

const char *ppc_state_name(enum ppc_state s)
{
    return (unsigned)s < sizeof(state_names) / sizeof(state_names[0]) ? state_names[s] : "idle";
}

const char *ppc_reason_name(enum ppc_reason r)
{
    return (unsigned)r < sizeof(reason_names) / sizeof(reason_names[0]) ? reason_names[r] : "none";
}

const char *ppc_cfilter_id(enum ppc_cfilter f)
{
    return (unsigned)f < PPC_CFILTER_COUNT ? cfilter_ids[f] : "all";
}

int ppc_cfilter_parse(const char *id)
{
    int i;

    for (i = 0; id && i < PPC_CFILTER_COUNT; i++) {
        if (strcmp(id, cfilter_ids[i]) == 0) {
            return i;
        }
    }
    return -1;
}

uint8_t ppc_cfilter_excludes(enum ppc_cfilter f)
{
    switch (f) {
    case PPC_CFILTER_NAMES:
        return (uint8_t)(1u << PPC_CLASS_ARP);
    case PPC_CFILTER_IP:
    case PPC_CFILTER_NOSELF:
    case PPC_CFILTER_ALL:
    default:
        return 0;
    }
}

const char *ppc_cfilter_expr(enum ppc_cfilter f, const char *self, char *buf, size_t buflen)
{
    switch (f) {
    case PPC_CFILTER_IP:
        snprintf(buf, buflen, "ip or ip6 or arp");
        break;
    case PPC_CFILTER_NAMES:
        snprintf(buf, buflen,
                 "port 53 or port 67 or port 68 or port 5353 or port 5355 or port 546 or port 547");
        break;
    case PPC_CFILTER_NOSELF:
        if (self && *self) {
            snprintf(buf, buflen, "not (tcp port 22 and ether host %s)", self);
        } else {
            snprintf(buf, buflen, "not tcp port 22");
        }
        break;
    case PPC_CFILTER_ALL:
    default:
        snprintf(buf, buflen, "%s", "");
        break;
    }
    return buf;
}

static int parse_state(const char *w)
{
    unsigned i;

    for (i = 0; i < sizeof(state_names) / sizeof(state_names[0]); i++) {
        if (strcmp(w, state_names[i]) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int parse_reason(const char *w)
{
    unsigned i;

    for (i = 0; i < sizeof(reason_names) / sizeof(reason_names[0]); i++) {
        if (strcmp(w, reason_names[i]) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* ---- fields ------------------------------------------------------------------------ */

/* Split a copy of line into fields. Tabs always separate; spaces too when
 * spaces is set (commands). Runs of separators count as one only for
 * spaces, so an empty tab field stays a field. Returns the count, or -1 for
 * a line too long or with too many fields. */
static int split(const char *line, char *buf, size_t buflen, char **f, int max, int spaces)
{
    size_t len = strlen(line);
    int n = 0;
    char *p;

    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        len--;
    }
    if (len >= buflen || len >= PPC_LINE_MAX) {
        return -1;
    }
    memcpy(buf, line, len);
    buf[len] = '\0';
    p = buf;
    if (spaces) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (!*p) {
            return 0;
        }
    }
    for (;;) {
        char *s = p;

        if (n == max) {
            return -1;
        }
        f[n++] = p;
        while (*s && *s != '\t' && !(spaces && *s == ' ')) {
            s++;
        }
        if (!*s) {
            break;
        }
        *s++ = '\0';
        if (spaces) {
            while (*s == ' ' || *s == '\t') {
                s++;
            }
            if (!*s) {
                break;
            }
        }
        p = s;
    }
    return n;
}

static int u64(const char *s, uint64_t *out)
{
    char *end;
    unsigned long long v;

    if (!s || *s < '0' || *s > '9' || strlen(s) > 20) {
        return -1;
    }
    v = strtoull(s, &end, 10);
    if (*end) {
        return -1;
    }
    *out = v;
    return 0;
}

static int u32(const char *s, uint32_t *out)
{
    uint64_t v;

    if (u64(s, &v) != 0 || v > UINT32_MAX) {
        return -1;
    }
    *out = (uint32_t)v;
    return 0;
}

/* A signed decimal of at most 11 characters ("-128"). */
static int i32(const char *s, int32_t *out)
{
    char *end;
    long v;

    if (!s || !*s || strlen(s) > 11 || !((s[0] >= '0' && s[0] <= '9') || (s[0] == '-' && s[1] >= '0' && s[1] <= '9'))) {
        return -1;
    }
    v = strtol(s, &end, 10);
    if (*end || v < INT32_MIN || v > INT32_MAX) {
        return -1;
    }
    *out = (int32_t)v;
    return 0;
}

static int copy(char *dst, size_t n, const char *src)
{
    size_t len = strlen(src);

    if (len >= n) {
        return -1;
    }
    memcpy(dst, src, len + 1);
    return 0;
}

/* "-" on the line stands for an empty field. */
static void none_dash(char *s)
{
    if (strcmp(s, "-") == 0) {
        s[0] = '\0';
    }
}

int ppc_iface_ok(const char *name)
{
    size_t i;
    size_t len = name ? strlen(name) : 0;

    if (len == 0 || len >= PPC_IFACE_MAX || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];

        if (c <= ' ' || c >= 0x7f || c == '/' || c == ':') {
            return 0;
        }
    }
    return 1;
}

static const char *const sort_words[] = { "time", "newest", "len" };

static int sort_parse(const char *w)
{
    unsigned i;

    for (i = 0; i < sizeof(sort_words) / sizeof(sort_words[0]); i++) {
        if (strcmp(w, sort_words[i]) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* An address as a view names its host: hex digits, dots and colons only
 * (IPv4, IPv6, MAC). The helper parses it properly; this keeps anything
 * else off the line. */
static int host_ok(const char *h)
{
    size_t i;
    size_t len = strlen(h);

    if (len == 0 || len >= PPC_HOST_TEXT) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        char c = h[i];

        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == '.' || c == ':')) {
            return 0;
        }
    }
    return 1;
}

/* ---- commands ---------------------------------------------------------------------- */

/* FLOW (protocol 12): its commands and its lines, at the end of this file. */
static enum ppc_cmd_kind flow_cmd_parse(char **f, int n, struct ppc_cmd *c);
static enum ppc_evt_kind flow_evt_parse(char **f, int n, struct ppc_evt *e);
/* EVIDENCE OUT (protocol 13): the commands whose last field is an
 * expression, and the lines, after FLOW's. */
static int evidence_cmd_word(const char *line);
static enum ppc_cmd_kind evidence_cmd_parse(const char *line, struct ppc_cmd *c);
static enum ppc_evt_kind evidence_evt_parse(char **f, int n, struct ppc_evt *e);
/* protocol 14 (RECORDER), at the end of the file */
static int rec_start_parse(char **f, struct ppc_cmd *c);
static enum ppc_cmd_kind rec_cmd_parse(char **f, int n, struct ppc_cmd *c);
static enum ppc_evt_kind rec_evt_parse(char **f, int n, struct ppc_evt *e);

enum ppc_cmd_kind ppc_cmd_parse(const char *line, struct ppc_cmd *c)
{
    char buf[PPC_LINE_MAX];
    char *f[PPC_FIELDS_MAX];
    int n;
    uint32_t v;

    if (evidence_cmd_word(line)) {
        return evidence_cmd_parse(line, c); /* the expression may hold more words than PPC_FIELDS_MAX */
    }
    n = split(line, buf, sizeof(buf), f, PPC_FIELDS_MAX, 1);
    memset(c, 0, sizeof(*c));
    if (n <= 0) {
        c->kind = n < 0 ? PPC_CMD_BAD : PPC_CMD_NONE;
        return c->kind;
    }
    c->kind = PPC_CMD_BAD;
    if (strcmp(f[0], "start") == 0) {
        int cf;

        if ((n != 6 && n != 8 && n != 9) || !ppc_iface_ok(f[1]) || copy(c->iface, sizeof(c->iface), f[1]) != 0) {
            return c->kind;
        }
        if (n == 9 && rec_start_parse(f, c) != 0) {
            return c->kind;
        }
        if (n == 8) {
            /* protocol 8: an AIR capture, never promiscuous, no filter */
            if (strcmp(f[6], "air") != 0 || ppc_air_plan_parse(f[7], &c->plan) != 0 || strcmp(f[3], "0") != 0 ||
                strcmp(f[4], "all") != 0) {
                return c->kind;
            }
            c->air = 1;
        }
        if (strcmp(f[2], "headers") == 0) {
            c->keep = PPC_KEEP_HEADERS;
        } else if (strcmp(f[2], "full") == 0) {
            c->keep = PPC_KEEP_FULL;
        } else {
            return c->kind;
        }
        if (u32(f[3], &v) != 0 || v > 1) {
            return c->kind;
        }
        c->promisc = (uint8_t)v;
        cf = ppc_cfilter_parse(f[4]);
        if (cf < 0 || u32(f[5], &c->limit_s) != 0) {
            return c->kind;
        }
        c->cfilter = (uint8_t)cf;
        c->kind = PPC_CMD_START;
    } else if (strcmp(f[0], "hold") == 0) {
        if (n != 2 || u32(f[1], &v) != 0 || v > 1) {
            return c->kind;
        }
        c->on = (uint8_t)v;
        c->kind = PPC_CMD_HOLD;
    } else if (strcmp(f[0], "marks") == 0) {
        if (n != 3 || u32(f[1], &c->req) != 0 || u32(f[2], &c->buckets) != 0 || c->buckets == 0 ||
            c->buckets > PPC_MARK_BUCKETS) {
            return c->kind;
        }
        c->kind = PPC_CMD_MARKS;
    } else if (strcmp(f[0], "net") == 0) {
        if (n != 2 || u32(f[1], &c->req) != 0) {
            return c->kind;
        }
        c->kind = PPC_CMD_NET;
    } else if (strcmp(f[0], "air") == 0) {
        if (n != 2 || u32(f[1], &c->req) != 0) {
            return c->kind;
        }
        c->kind = PPC_CMD_AIR;
    } else if (strcmp(f[0], "port") == 0) {
        /* protocol 11 (PORT): the port's lists as they stand */
        if (n != 2 || u32(f[1], &c->req) != 0) {
            return c->kind;
        }
        c->kind = PPC_CMD_PORT;
    } else if (strcmp(f[0], "mark") == 0) {
        c->kind = n == 1 ? PPC_CMD_MARK : PPC_CMD_BAD;
    } else if (strcmp(f[0], "evid") == 0) {
        if (n != 3 || u32(f[1], &c->req) != 0 || u32(f[2], &c->mark_id) != 0) {
            return c->kind;
        }
        c->kind = PPC_CMD_EVID;
    } else if (strcmp(f[0], "intel") == 0) {
        uint32_t pair = 0;

        if (n != 4 || u32(f[1], &c->req) != 0 || u32(f[2], &c->mark_id) != 0 || u32(f[3], &pair) != 0 || pair > 1u) {
            return c->kind;
        }
        c->pair = (uint8_t)pair;
        c->kind = PPC_CMD_INTEL;
    } else if (strcmp(f[0], "save") == 0) {
        /* protocol 13: `save [pcapng|pcap]`; the bare word (every shell
         * before it) writes pcapng */
        c->save_format = PPC_XF_PCAPNG;
        if (n == 2 && strcmp(f[1], "pcap") == 0) {
            c->save_format = PPC_XF_PCAP;
        } else if (n != 1 && !(n == 2 && strcmp(f[1], "pcapng") == 0)) {
            return c->kind;
        }
        c->kind = PPC_CMD_SAVE;
    } else if (strncmp(f[0], "ref.", 4) == 0) {
        /* protocol 17 */
        if (n != 2 || !ppc_ref_place_ok(f[1])) {
            return c->kind;
        }
        snprintf(c->place, sizeof(c->place), "%s", f[1]);
        c->kind = strcmp(f[0], "ref.look") == 0      ? PPC_CMD_REF_LOOK
                  : strcmp(f[0], "ref.save") == 0    ? PPC_CMD_REF_SAVE
                  : strcmp(f[0], "ref.compare") == 0 ? PPC_CMD_REF_COMPARE
                                                     : PPC_CMD_BAD;
    } else if (strcmp(f[0], "names") == 0) {
        c->kind = n == 1 ? PPC_CMD_NAMES : PPC_CMD_BAD;
    } else if (strcmp(f[0], "live") == 0) {
        /* protocol 16: what an address is, ppc_live_exclude() decides */
        uint32_t cp = 0;
        uint32_t sp = 0;

        if ((n != 3 && n != 6) || !ppc_live_token_ok(f[1]) || copy(c->token, sizeof(c->token), f[1]) != 0) {
            return c->kind;
        }
        if (n == 3 ? strcmp(f[2], "-") != 0
                   : copy(c->live_client, sizeof(c->live_client), f[2]) != 0 || u32(f[3], &cp) != 0 ||
                         copy(c->live_server, sizeof(c->live_server), f[4]) != 0 || u32(f[5], &sp) != 0 || cp == 0 ||
                         cp > 65535u || sp == 0 || sp > 65535u || strcmp(f[2], "-") == 0) {
            return c->kind;
        }
        c->live_cport = (uint16_t)cp;
        c->live_sport = (uint16_t)sp;
        c->kind = PPC_CMD_LIVE;
    } else if (strcmp(f[0], "reopen") == 0) {
        /* R5: only a name the helper makes; never a path */
        if (n != 2 || copy(c->name, sizeof(c->name), f[1]) != 0 || !ppc_save_name_ok(c->name)) {
            return c->kind;
        }
        c->kind = PPC_CMD_REOPEN;
    } else if (strcmp(f[0], "stop") == 0) {
        c->kind = n == 1 ? PPC_CMD_STOP : PPC_CMD_BAD;
    } else if (strcmp(f[0], "discard") == 0) {
        c->kind = n == 1 ? PPC_CMD_DISCARD : PPC_CMD_BAD;
    } else if (strcmp(f[0], "stats") == 0) {
        c->kind = n == 1 ? PPC_CMD_STATS : PPC_CMD_BAD;
    } else if (strcmp(f[0], "quit") == 0) {
        c->kind = n == 1 ? PPC_CMD_QUIT : PPC_CMD_BAD;
    } else if (strcmp(f[0], "window") == 0) {
        if (n != 5 || u32(f[1], &c->req) != 0 || u32(f[3], &c->before) != 0 ||
            u32(f[4], &c->after) != 0) {
            return c->kind;
        }
        if (strcmp(f[2], "tail") == 0) {
            c->tail = 1;
            c->anchor = PPC_ANCHOR_TAIL;
        } else if (strncmp(f[2], "seq:", 4) == 0 && u32(f[2] + 4, &c->seq) == 0 && c->seq > 0) {
            c->tail = 0;
            c->anchor = PPC_ANCHOR_SEQ;
        } else if (strncmp(f[2], "rank:", 5) == 0 && u32(f[2] + 5, &v) == 0) {
            c->anchor = PPC_ANCHOR_RANK;
            c->at = v;
        } else if (strncmp(f[2], "us:", 3) == 0 && u64(f[2] + 3, &c->at) == 0) {
            c->anchor = PPC_ANCHOR_US;
        } else {
            return c->kind;
        }
        c->kind = PPC_CMD_WINDOW;
    } else if (strcmp(f[0], "view") == 0) {
        int sort;
        unsigned long classes;
        char *end;

        if ((n != 7 && n != 8 && n != 9 && n != 10) || u32(f[1], &c->view_id) != 0) {
            return c->kind;
        }
        if (n >= 8) {
            unsigned long sig = strtoul(f[7], &end, 16);

            if (*end || f[7][0] == '\0' || strlen(f[7]) > 2 || sig > PPC_SIG_FINDINGS_ALL) {
                return c->kind;
            }
            c->signals = (uint8_t)sig;
        }
        if (n >= 9) {
            if (u32(f[8], &v) != 0 || v >= PPC_DIAG_COUNT) {
                return c->kind;
            }
            c->diag = (uint8_t)v;
        }
        if (n == 10 && u32(f[9], &c->view_flow) != 0) {
            return c->kind; /* protocol 12: a flow's id, 0 any packet */
        }
        sort = sort_parse(f[2]);
        classes = strtoul(f[3], &end, 16);
        if (sort < 0 || *end || f[3][0] == '\0' || strlen(f[3]) > 2 || classes > 0xff) {
            return c->kind;
        }
        if (strcmp(f[4], "-") != 0 && (!host_ok(f[4]) || copy(c->host, sizeof(c->host), f[4]) != 0)) {
            return c->kind;
        }
        if (u32(f[5], &v) != 0 || v > 65535) {
            return c->kind;
        }
        c->port = (uint16_t)v;
        if (u32(f[6], &v) != 0 || v > 1) {
            return c->kind;
        }
        c->pinned = (uint8_t)v;
        c->sort = (uint8_t)sort;
        c->classes = (uint8_t)classes;
        c->kind = PPC_CMD_VIEW;
    } else if (strcmp(f[0], "inspect") == 0) {
        if (n != 4 || u32(f[1], &c->req) != 0 || u32(f[2], &c->seq) != 0 || c->seq == 0) {
            return c->kind;
        }
        if (strcmp(f[3], "-1") == 0) {
            c->step = -1;
        } else if (strcmp(f[3], "0") == 0) {
            c->step = 0;
        } else if (strcmp(f[3], "1") == 0) {
            c->step = 1;
        } else {
            return c->kind;
        }
        c->kind = PPC_CMD_INSPECT;
    } else if (strcmp(f[0], "pin") == 0) {
        if (n != 3 || u32(f[1], &c->seq) != 0 || c->seq == 0 || u32(f[2], &v) != 0 || v > 1) {
            return c->kind;
        }
        c->on = (uint8_t)v;
        c->kind = PPC_CMD_PIN;
    } else if (strcmp(f[0], "flows") == 0 || strcmp(f[0], "flow") == 0 || strcmp(f[0], "flowof") == 0 ||
               strcmp(f[0], "talkers") == 0 || strcmp(f[0], "services") == 0) {
        c->kind = flow_cmd_parse(f, n, c);
    } else {
        c->kind = rec_cmd_parse(f, n, c); /* protocol 14, or a word this helper does not know */
    }
    return c->kind;
}

static int fmt(char *buf, size_t n, const char *f, ...) __attribute__((format(printf, 3, 4)));

static int fmt(char *buf, size_t n, const char *f, ...)
{
    va_list ap;
    int len;

    if (!buf || n == 0) {
        return -1;
    }
    va_start(ap, f);
    len = vsnprintf(buf, n, f, ap);
    va_end(ap);
    if (len < 0 || (size_t)len >= n || len >= PPC_LINE_MAX) {
        buf[0] = '\0';
        return -1;
    }
    return len;
}

int ppc_cmd_format_start(char *buf, size_t n, const char *iface, enum ppc_keep keep, int promisc,
                         enum ppc_cfilter cf, uint32_t limit_s)
{
    if (!ppc_iface_ok(iface) || (unsigned)cf >= PPC_CFILTER_COUNT) {
        return -1;
    }
    return fmt(buf, n, "start\t%s\t%s\t%d\t%s\t%u", iface, keep == PPC_KEEP_FULL ? "full" : "headers",
               promisc ? 1 : 0, ppc_cfilter_id(cf), (unsigned)limit_s);
}

/* ---- AIR's channel plan (protocol 8) -------------------------------------------------- */

static int chan_ok(unsigned c)
{
    return (c >= 1 && c <= 14) || (c >= 32 && c <= 177);
}

int ppc_air_plan_parse(const char *text, struct ppc_air_plan *p)
{
    char buf[PPC_AIR_PLAN_TEXT];
    char *w;
    char *d;
    char *list;
    char *end;
    unsigned long v;
    unsigned i;

    memset(p, 0, sizeof(*p));
    if (!text || copy(buf, sizeof(buf), text) != 0) {
        return -1;
    }
    w = buf;
    d = strchr(w, ':');
    if (!d) {
        return -1;
    }
    *d++ = '\0';
    list = strchr(d, ':');
    if (!list) {
        return -1;
    }
    *list++ = '\0';
    v = strtoul(w, &end, 10);
    if (*end || w[0] == '\0' || (v != 20 && v != 40 && v != 80)) {
        return -1;
    }
    p->width = (uint8_t)v;
    v = strtoul(d, &end, 10);
    if (*end || d[0] == '\0' || v < PPC_AIR_DWELL_MIN_MS || v > PPC_AIR_DWELL_MAX_MS) {
        return -1;
    }
    p->dwell_ms = (uint16_t)v;
    for (;;) {
        char *comma = strchr(list, ',');

        if (comma) {
            *comma = '\0';
        }
        if (list[0] < '0' || list[0] > '9') {
            return -1;
        }
        v = strtoul(list, &end, 10);
        if (*end || !chan_ok((unsigned)v) || p->n >= PPC_AIR_PLAN_MAX) {
            return -1;
        }
        for (i = 0; i < p->n; i++) {
            if (p->chans[i] == v) {
                return -1;
            }
        }
        p->chans[p->n++] = (uint8_t)v;
        if (!comma) {
            break;
        }
        list = comma + 1;
    }
    if (p->width != 20 && (p->n != 1 || p->chans[0] < 32)) {
        return -1;
    }
    return 0;
}

int ppc_air_plan_format(const struct ppc_air_plan *p, char *buf, size_t n)
{
    size_t o;
    unsigned i;
    int k;

    if (!p || !buf || p->n == 0 || p->n > PPC_AIR_PLAN_MAX || (p->width != 20 && p->width != 40 && p->width != 80) ||
        p->dwell_ms < PPC_AIR_DWELL_MIN_MS || p->dwell_ms > PPC_AIR_DWELL_MAX_MS ||
        (p->width != 20 && (p->n != 1 || p->chans[0] < 32))) {
        return -1;
    }
    k = snprintf(buf, n, "%u:%u:", (unsigned)p->width, (unsigned)p->dwell_ms);
    if (k < 0 || (size_t)k >= n) {
        return -1;
    }
    o = (size_t)k;
    for (i = 0; i < p->n; i++) {
        if (!chan_ok(p->chans[i])) {
            return -1;
        }
        k = snprintf(buf + o, n - o, "%s%u", i ? "," : "", (unsigned)p->chans[i]);
        if (k < 0 || (size_t)k >= n - o) {
            return -1;
        }
        o += (size_t)k;
    }
    return (int)o;
}

int ppc_cmd_format_start_air(char *buf, size_t n, const char *iface, enum ppc_keep keep, uint32_t limit_s,
                             const struct ppc_air_plan *plan)
{
    char pl[PPC_AIR_PLAN_TEXT];

    if (!ppc_iface_ok(iface) || ppc_air_plan_format(plan, pl, sizeof(pl)) < 0) {
        return -1;
    }
    return fmt(buf, n, "start\t%s\t%s\t0\tall\t%u\tair\t%s", iface, keep == PPC_KEEP_FULL ? "full" : "headers",
               (unsigned)limit_s, pl);
}

int ppc_cmd_format_air(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "air\t%u", (unsigned)req);
}

int ppc_cmd_format_port(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "port\t%u", (unsigned)req);
}

int ppc_cmd_format_hold(char *buf, size_t n, int on)
{
    return fmt(buf, n, "hold\t%d", on ? 1 : 0);
}

int ppc_cmd_format_window(char *buf, size_t n, uint32_t req, uint32_t seq, uint32_t before,
                          uint32_t after)
{
    if (seq == 0) {
        return fmt(buf, n, "window\t%u\ttail\t%u\t%u", (unsigned)req, (unsigned)before, (unsigned)after);
    }
    return fmt(buf, n, "window\t%u\tseq:%u\t%u\t%u", (unsigned)req, (unsigned)seq, (unsigned)before,
               (unsigned)after);
}

int ppc_cmd_format_window_at(char *buf, size_t n, uint32_t req, enum ppc_anchor anchor, uint64_t at,
                             uint32_t before, uint32_t after)
{
    switch (anchor) {
    case PPC_ANCHOR_TAIL:
        return ppc_cmd_format_window(buf, n, req, 0, before, after);
    case PPC_ANCHOR_SEQ:
        if (at == 0 || at > UINT32_MAX) {
            return -1;
        }
        return ppc_cmd_format_window(buf, n, req, (uint32_t)at, before, after);
    case PPC_ANCHOR_RANK:
        if (at > UINT32_MAX) {
            return -1;
        }
        return fmt(buf, n, "window\t%u\trank:%u\t%u\t%u", (unsigned)req, (unsigned)at, (unsigned)before,
                   (unsigned)after);
    case PPC_ANCHOR_US:
        return fmt(buf, n, "window\t%u\tus:%llu\t%u\t%u", (unsigned)req, (unsigned long long)at, (unsigned)before,
                   (unsigned)after);
    default:
        return -1;
    }
}

int ppc_cmd_format_view_diag(char *buf, size_t n, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                             uint16_t port, int pinned, unsigned signals, unsigned diag)
{
    if (sort >= sizeof(sort_words) / sizeof(sort_words[0]) || (host && *host && !host_ok(host)) ||
        signals > PPC_SIG_FINDINGS_ALL || diag >= PPC_DIAG_COUNT) {
        return -1;
    }
    if (diag != 0) {
        return fmt(buf, n, "view\t%u\t%s\t%x\t%s\t%u\t%d\t%x\t%u", (unsigned)id, sort_words[sort], (unsigned)classes,
                   host && *host ? host : "-", (unsigned)port, pinned ? 1 : 0, signals, diag);
    }
    if (signals == 0) {
        /* The protocol-2 line: a helper that knows no findings reads it. */
        return fmt(buf, n, "view\t%u\t%s\t%x\t%s\t%u\t%d", (unsigned)id, sort_words[sort], (unsigned)classes,
                   host && *host ? host : "-", (unsigned)port, pinned ? 1 : 0);
    }
    return fmt(buf, n, "view\t%u\t%s\t%x\t%s\t%u\t%d\t%x", (unsigned)id, sort_words[sort], (unsigned)classes,
               host && *host ? host : "-", (unsigned)port, pinned ? 1 : 0, signals);
}

int ppc_cmd_format_view_signals(char *buf, size_t n, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                                uint16_t port, int pinned, unsigned signals)
{
    return ppc_cmd_format_view_diag(buf, n, id, sort, classes, host, port, pinned, signals, 0);
}

int ppc_cmd_format_view(char *buf, size_t n, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                        uint16_t port, int pinned)
{
    return ppc_cmd_format_view_signals(buf, n, id, sort, classes, host, port, pinned, 0);
}

int ppc_cmd_format_marks(char *buf, size_t n, uint32_t req, uint32_t buckets)
{
    if (buckets == 0 || buckets > PPC_MARK_BUCKETS) {
        return -1;
    }
    return fmt(buf, n, "marks\t%u\t%u", (unsigned)req, (unsigned)buckets);
}

int ppc_cmd_format_inspect(char *buf, size_t n, uint32_t req, uint32_t seq, int step)
{
    if (seq == 0 || step < -1 || step > 1) {
        return -1;
    }
    return fmt(buf, n, "inspect\t%u\t%u\t%d", (unsigned)req, (unsigned)seq, step);
}

int ppc_cmd_format_pin(char *buf, size_t n, uint32_t seq, int on)
{
    if (seq == 0) {
        return -1;
    }
    return fmt(buf, n, "pin\t%u\t%d", (unsigned)seq, on ? 1 : 0);
}

int ppc_cmd_format_net(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "net\t%u", (unsigned)req);
}

int ppc_cmd_format_mark(char *buf, size_t n)
{
    return fmt(buf, n, "mark");
}

int ppc_cmd_format_evid(char *buf, size_t n, uint32_t req, uint32_t id)
{
    return fmt(buf, n, "evid\t%u\t%u", (unsigned)req, (unsigned)id);
}

int ppc_cmd_format_intel(char *buf, size_t n, uint32_t req, uint32_t id, unsigned pair)
{
    if (pair > 1u) {
        return -1;
    }
    return fmt(buf, n, "intel\t%u\t%u\t%u", (unsigned)req, (unsigned)id, pair);
}

/* ---- events ------------------------------------------------------------------------- */

/* Free text for a field: no tabs, newlines or anything else unprintable. */
static void field_text(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src && *src ? src : "-");
    ppc_sanitize(dst);
}

/* The same for the inspector's own words, which may carry the two marks. A
 * mark cut in half by the buffer's end is turned into dots like any other
 * stray byte. */
static void mark_text(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src && *src ? src : "-");
    ppc_sanitize_marks(dst);
}

int ppc_evt_format_hello(char *buf, size_t n, const char *version, const char *backend)
{
    char v[32];
    char b[16];

    field_text(v, sizeof(v), version);
    field_text(b, sizeof(b), backend);
    return fmt(buf, n, "hello\t%d\t%s\t%s\n", PPC_PROTO_VERSION, v, b);
}

int ppc_evt_format_state(char *buf, size_t n, enum ppc_state s, enum ppc_reason r, const char *iface,
                         uint32_t speed, int clock_set)
{
    return fmt(buf, n, "state\t%s\t%s\t%s\t%u\t%d\n", ppc_state_name(s), ppc_reason_name(r),
               ppc_iface_ok(iface) ? iface : "-", (unsigned)speed, clock_set ? 1 : 0);
}

int ppc_evt_format_stats(char *buf, size_t n, const struct ppc_counters *c)
{
    return fmt(buf, n,
               "stats\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%u\t%u\t%u\t%u\t%llu"
               "\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%u\t%u\t%u\t%u\t%u\t%u\n",
               (unsigned long long)c->elapsed_ms, (unsigned long long)c->seen,
               (unsigned long long)c->stored, (unsigned long long)c->held, (unsigned long long)c->kdrop,
               (unsigned long long)c->ifdrop, (unsigned long long)c->shed, (unsigned long long)c->bytes,
               (unsigned long long)c->pps, (unsigned long long)c->bps, (unsigned)c->first_seq,
               (unsigned)c->last_seq, (unsigned)c->match, (unsigned)c->fill_permille,
               (unsigned long long)c->ui_skipped, (unsigned long long)c->cls[0],
               (unsigned long long)c->cls[1], (unsigned long long)c->cls[2], (unsigned long long)c->cls[3],
               (unsigned long long)c->cls[4], (unsigned long long)c->cls[5], (unsigned long long)c->cls[6],
               (unsigned long long)c->cls[7], (unsigned)c->sig[0], (unsigned)c->sig[1], (unsigned)c->sig[2],
               (unsigned)c->sig[3], (unsigned)c->sig[4], (unsigned)c->sig[5]);
}

/* The diagnosis's figures in struct order: every one but the two sums is
 * 32 bits. */
#define DIAG_LIST(X)                                                                                                   \
    X(dns_queries) X(dns_retries) X(dns_answered) X(dns_late) X(dns_noreply) X(dns_waiting) X(dns_orphan)            \
    X(dns_unjudged) X(dns_nxdomain) X(dns_servfail) X(dns_refused) X(dns_other) X(dns_rtt_sum_us) X(dns_rtt_max_us) \
    X(dns_rtt_max_seq) X(tcp_attempts) X(tcp_connected) X(tcp_timed) X(tcp_hs_max_us) X(tcp_hs_sum_us)               \
    X(tcp_hs_max_seq) X(tcp_refused) X(tcp_aborted) X(tcp_rst_closed) X(tcp_rst_unseen) X(tcp_segments)              \
    X(tcp_retrans) X(tcp_retrans_acked) X(tcp_retrans_unseen) X(tcp_syn_again) X(tcp_ooo) X(tcp_midstream)           \
    X(tcp_flows) X(tcp_oneway) X(tcp_replaced) X(blinded) X(tcp_ack_unseen) X(copies)           \
    X(dns_tcp) X(dns_tcp_lost)
#define DIAG_ONE(name) +1
_Static_assert((0 DIAG_LIST(DIAG_ONE)) == PPC_DIAG_FIELDS, "the diag line names every figure of struct ppc_diag");
_Static_assert(sizeof(struct ppc_diag) == (PPC_DIAG_FIELDS + 2) * 4, "struct ppc_diag: 38 figures of 32 bits and 2 of 64, no padding");
#undef DIAG_ONE

int ppc_evt_format_diag(char *buf, size_t n, const struct ppc_diag *d)
{
    size_t o;
    int k;

    if (!buf || n < 8) {
        return -1;
    }
    memcpy(buf, "diag", 4);
    o = 4;
#define DIAG_OUT(name)                                                                                                 \
    k = snprintf(buf + o, n - o, "\t%llu", (unsigned long long)d->name);                                              \
    if (k < 0 || (size_t)k >= n - o) {                                                                                 \
        return -1;                                                                                                     \
    }                                                                                                                  \
    o += (size_t)k;
    DIAG_LIST(DIAG_OUT)
#undef DIAG_OUT
    if (o + 2 > n) {
        return -1;
    }
    buf[o++] = '\n';
    buf[o] = '\0';
    return (int)o;
}

/* ---- the network intelligence (M12.1) ----------------------------------------------- */

/* The totals' figures in struct order, all 32 bits. */
#define NET_LIST(X)                                                                                                    \
    X(hosts) X(hosts_replaced) X(arp_requests) X(arp_replies) X(arp_gratuitous) X(arp_probes) X(arp_other)            \
    X(arp_binds) X(arp_moved) X(arp_flips) X(arp_conflicts) X(arp_noreply) X(dhcp_discover) X(dhcp_offer)             \
    X(dhcp_request) X(dhcp_ack) X(dhcp_nak) X(dhcp_decline) X(dhcp_release) X(dhcp_inform) X(dhcp_tx)                 \
    X(dhcp_complete) X(dhcp_no_offer) X(dhcp_no_ack) X(dhcp_unseen) X(dhcp_unjudged) X(dhcp_late) X(dhcp_waiting)     \
    X(dhcp_servers) X(events_warn) X(events_note) X(events_lost) X(blinded)
#define NET_ONE(name) +1
_Static_assert((0 NET_LIST(NET_ONE)) == PPC_NET_FIELDS, "the net line names every figure of struct ppc_net_totals");
_Static_assert(sizeof(struct ppc_net_totals) == PPC_NET_FIELDS * 4, "struct ppc_net_totals: figures of 32 bits, no padding");
#undef NET_ONE

int ppc_evt_format_net(char *buf, size_t n, const struct ppc_net_totals *t)
{
    size_t o;
    int k;

    if (!buf || n < 8) {
        return -1;
    }
    memcpy(buf, "net", 3);
    o = 3;
#define NET_OUT(name)                                                                                                  \
    k = snprintf(buf + o, n - o, "\t%u", (unsigned)t->name);                                                          \
    if (k < 0 || (size_t)k >= n - o) {                                                                                 \
        return -1;                                                                                                     \
    }                                                                                                                  \
    o += (size_t)k;
    NET_LIST(NET_OUT)
#undef NET_OUT
    if (o + 2 > n) {
        return -1;
    }
    buf[o++] = '\n';
    buf[o] = '\0';
    return (int)o;
}

/* An address as the helper writes one: an IPv4 address in dotted form or a
 * MAC with colons, or nothing. Anything else is not put on a line and not
 * taken from one. */
static int addr_ok(const char *s, size_t max, int mac)
{
    size_t i;
    size_t len = strlen(s);

    if (len >= max) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        char c = s[i];

        if (!((c >= '0' && c <= '9') || (mac ? ((c >= 'a' && c <= 'f') || c == ':') : c == '.'))) {
            return 0;
        }
    }
    return 1;
}

static const char *dash(const char *s)
{
    return s && *s ? s : "-";
}

int ppc_evt_format_net_begin(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "net.begin\t%u\n", (unsigned)req);
}

int ppc_evt_format_net_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "net.end\t%u\n", (unsigned)req);
}

int ppc_evt_format_net_host(char *buf, size_t n, const struct ppc_evt_net_host *h)
{
    char name[PPC_NET_NAME];

    if (!h->mac[0] || !addr_ok(h->mac, PPC_MAC_TEXT, 1) || !addr_ok(h->ip, PPC_IP_TEXT, 0) ||
        !addr_ok(h->ll6, PPC_ADDR_TEXT, 1) || !addr_ok(h->ip6, PPC_ADDR_TEXT, 1)) {
        return -1;
    }
    field_text(name, sizeof(name), h->name);
    return fmt(buf, n, "net.host\t%s\t%s\t%u\t%u\t%llu\t%s\t%s\t%s\n", h->mac, dash(h->ip), (unsigned)(h->flags & PPC_NH_ALL),
               (unsigned)h->pkts, (unsigned long long)h->bytes, name, dash(h->ll6), dash(h->ip6));
}

int ppc_evt_format_net_srv(char *buf, size_t n, const struct ppc_evt_net_srv *s)
{
    if (!s->ip[0] || !addr_ok(s->ip, PPC_IP_TEXT, 0) || !addr_ok(s->mac, PPC_MAC_TEXT, 1) ||
        !addr_ok(s->router, PPC_IP_TEXT, 0) || !addr_ok(s->dns, PPC_IP_TEXT, 0) || !addr_ok(s->mask, PPC_IP_TEXT, 0)) {
        return -1;
    }
    return fmt(buf, n, "net.srv\t%s\t%s\t%d\t%u\t%u\t%u\t%u\t%u\t%s\t%s\t%s\n", s->ip, dash(s->mac), s->relayed ? 1 : 0,
               (unsigned)s->offers, (unsigned)s->acks, (unsigned)s->naks, (unsigned)s->seq, (unsigned)s->lease_s,
               dash(s->router), dash(s->dns), dash(s->mask));
}

int ppc_evt_format_net_lease(char *buf, size_t n, const struct ppc_evt_net_lease *l)
{
    char name[PPC_NET_NAME];

    if (!l->ip[0] || !addr_ok(l->ip, PPC_IP_TEXT, 0) || !addr_ok(l->mac, PPC_MAC_TEXT, 1) ||
        !addr_ok(l->server, PPC_IP_TEXT, 0)) {
        return -1;
    }
    field_text(name, sizeof(name), l->name);
    return fmt(buf, n, "net.lease\t%s\t%s\t%s\t%u\t%llu\t%u\t%s\n", l->ip, dash(l->mac), dash(l->server),
               (unsigned)l->lease_s, (unsigned long long)l->rel_us, (unsigned)l->seq, name);
}

int ppc_evt_format_net_evt(char *buf, size_t n, const struct ppc_evt_net_event *e)
{
    if (e->kind == PPC_NK_NONE || e->kind >= PPC_NK_COUNT || e->sev > PPC_NS_WARN || !addr_ok(e->ip, PPC_IP_TEXT, 0) ||
        !addr_ok(e->mac, PPC_MAC_TEXT, 1) || !addr_ok(e->ip2, PPC_IP_TEXT, 0) || !addr_ok(e->mac2, PPC_MAC_TEXT, 1)) {
        return -1;
    }
    return fmt(buf, n, "net.evt\t%u\t%u\t%u\t%u\t%llu\t%llu\t%s\t%s\t%s\t%s\n", (unsigned)e->kind, (unsigned)e->sev,
               (unsigned)e->count, (unsigned)e->seq, (unsigned long long)e->first_us, (unsigned long long)e->last_us,
               dash(e->ip), dash(e->mac), dash(e->ip2), dash(e->mac2));
}

/* ---- marks and their evidence (N1.0) -------------------------------------------------- */

_Static_assert(PPC_EV_KINDS == 24, "the ev.win line carries twenty-three counts (protocol 22): a new kind is a new protocol");

/* ---- AIR (protocol 8) ---------------------------------------------------------------------- */

#define AIR_LIST(X)                                                                                                    \
    X(bss) X(sta) X(bss_unlisted) X(sta_unlisted) X(frames) X(beacons) X(probe_req) X(probe_resp) X(mgmt) X(ctrl)    \
    X(data) X(protected_data) X(leaves) X(joins) X(bad_fcs) X(malformed) X(rt_partial) X(truncated) X(cur_freq)       \
    X(hops) X(tuner) X(chans)
#define AIR_ONE(name) +1
_Static_assert((0 AIR_LIST(AIR_ONE)) == PPC_AIR_FIELDS, "the air line names every figure of struct ppc_air_totals");
#undef AIR_ONE

int ppc_evt_format_medium(char *buf, size_t n, int air, const struct ppc_air_plan *plan)
{
    char pl[PPC_AIR_PLAN_TEXT];

    if (!air) {
        return fmt(buf, n, "medium\teth\t-\n");
    }
    if (!plan) {
        return fmt(buf, n, "medium\tair\t-\n");
    }
    if (ppc_air_plan_format(plan, pl, sizeof(pl)) < 0) {
        return -1;
    }
    return fmt(buf, n, "medium\tair\t%s\n", pl);
}

int ppc_evt_format_air(char *buf, size_t n, const struct ppc_air_totals *t)
{
    size_t o;
    int k;

    if (!buf || n < 8) {
        return -1;
    }
    memcpy(buf, "air", 3);
    o = 3;
#define AIR_OUT(name)                                                                                                  \
    k = snprintf(buf + o, n - o, "\t%llu", (unsigned long long)t->name);                                              \
    if (k < 0 || (size_t)k >= n - o) {                                                                                 \
        return -1;                                                                                                     \
    }                                                                                                                  \
    o += (size_t)k;
    AIR_LIST(AIR_OUT)
#undef AIR_OUT
    if (o + 2 > n) {
        return -1;
    }
    buf[o++] = '\n';
    buf[o] = '\0';
    return (int)o;
}

int ppc_evt_format_air_begin(char *buf, size_t n, const struct ppc_evt_air_head *h)
{
    return fmt(buf, n, "air.begin\t%u\t%u\t%u\t%u\t%u\n", (unsigned)h->req, (unsigned)h->bss, (unsigned)h->sta,
               (unsigned)h->chans, (unsigned)h->facts);
}

int ppc_evt_format_air_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "air.end\t%u\n", (unsigned)req);
}

/* A channel's use of 255, a dash when nobody said. */
static void load_text(char *buf, size_t n, int load)
{
    if (load < 0) {
        snprintf(buf, n, "-");
    } else {
        snprintf(buf, n, "%d", load);
    }
}

static int load_in(const char *s, int16_t *load)
{
    uint32_t v;

    if (strcmp(s, "-") == 0) {
        *load = -1;
        return 0;
    }
    if (u32(s, &v) != 0 || v > 255) {
        return -1;
    }
    *load = (int16_t)v;
    return 0;
}

int ppc_evt_format_air_bss(char *buf, size_t n, const struct ppc_evt_air_bss *b)
{
    char ssid[PPC_AIR_SSID_TEXT];
    char load[8];

    if (b->load < -1 || b->load > 255) {
        return -1;
    }
    load_text(load, sizeof(load), b->load);
    if (!b->bssid[0] || !addr_ok(b->bssid, PPC_MAC_TEXT, 1) || (b->flags & ~PPC_AB_ALL) || b->sec > 15) {
        return -1;
    }
    field_text(ssid, sizeof(ssid), b->ssid);
    return fmt(buf, n, "air.bss\t%s\t%u\t%u\t%u\t%d\t%d\t%u\t%u\t%u\t%u\t%llu\t%llu\t%u\t%u\t%s\t%u\t%u\t%s\n", b->bssid,
               (unsigned)b->freq, (unsigned)b->chan, (unsigned)b->sec, (int)b->rssi, (int)b->rssi_max,
               (unsigned)b->beacons, (unsigned)b->frames, (unsigned)b->stations, (unsigned)b->leaves,
               (unsigned long long)b->first_us, (unsigned long long)b->last_us, (unsigned)b->heard, (unsigned)b->due,
               load, (unsigned)b->load_sta, (unsigned)b->flags, ssid);
}

int ppc_evt_format_air_sta(char *buf, size_t n, const struct ppc_evt_air_sta *s)
{
    if (!s->mac[0] || !addr_ok(s->mac, PPC_MAC_TEXT, 1) || !addr_ok(s->bssid, PPC_MAC_TEXT, 1) || (s->flags & ~PPC_AS_ALL)) {
        return -1;
    }
    return fmt(buf, n, "air.sta\t%s\t%s\t%u\t%d\t%u\t%llu\t%u\t%u\t%u\t%llu\t%llu\t%u\n", s->mac, dash(s->bssid),
               (unsigned)s->freq, (int)s->rssi, (unsigned)s->frames, (unsigned long long)s->bytes, (unsigned)s->probes,
               (unsigned)s->joins, (unsigned)s->leaves, (unsigned long long)s->first_us,
               (unsigned long long)s->last_us, (unsigned)s->flags);
}

int ppc_evt_format_air_ch(char *buf, size_t n, const struct ppc_evt_air_ch *c)
{
    char says[8];

    if (c->says < -1 || c->says > 255) {
        return -1;
    }
    load_text(says, sizeof(says), c->says);
    return fmt(buf, n, "air.ch\t%u\t%u\t%u\t%llu\t%u\t%u\t%u\t%llu\t%llu\t%d\t%u\t%s\t%u\n", (unsigned)c->freq,
               (unsigned)c->chan, (unsigned)c->frames, (unsigned long long)c->bytes, (unsigned)c->beacons,
               (unsigned)c->mgmt, (unsigned)c->data, (unsigned long long)c->airtime_us, (unsigned long long)c->dwell_ms,
               (int)c->rssi_max, (unsigned)c->retries, says, (unsigned)c->said_by);
}

int ppc_evt_format_air_fact(char *buf, size_t n, const struct ppc_evt_air_fact *f)
{
    if (!f->kind || f->kind >= PPC_AIR_FACT_KINDS || !f->bssid[0] || !addr_ok(f->bssid, PPC_MAC_TEXT, 1) ||
        !addr_ok(f->other, PPC_MAC_TEXT, 1)) {
        return -1;
    }
    return fmt(buf, n, "air.fact\t%u\t%u\t%u\t%s\t%s\t%u\t%u\t%llu\t%llu\n", (unsigned)f->kind, (unsigned)f->from,
               (unsigned)f->to, f->bssid, dash(f->other), (unsigned)f->seq, (unsigned)f->count,
               (unsigned long long)f->first_us, (unsigned long long)f->last_us);
}

int ppc_evt_format_mark(char *buf, size_t n, const struct ppc_evt_mark *m)
{
    if (!m->id || !m->first || m->first > m->id || m->state > PPC_STATE_STOPPED) {
        return -1;
    }
    return fmt(buf, n, "mark\t%u\t%u\t%u\t%s\t%u\t%llu\n", (unsigned)m->id, (unsigned)m->first, (unsigned)m->at_ms,
               ppc_state_name((enum ppc_state)m->state), (unsigned)m->seq, (unsigned long long)m->wall_s);
}

int ppc_evt_format_ev_begin(char *buf, size_t n, const struct ppc_evt_ev_head *h)
{
    char edge[64];

    if (!h->id || !h->first || h->first > h->id || h->id > h->last || h->state > PPC_STATE_STOPPED ||
        h->cfilter >= PPC_CFILTER_COUNT || (h->unanalyzed & ~PPC_EV_CLASSES) || h->edge > PPC_EV_EDGE_UNKNOWN ||
        (h->edge == PPC_EV_EDGE_COUNTED && h->edge_to_ms <= h->edge_from_ms)) {
        return -1;
    }
    if (h->edge == PPC_EV_EDGE_COUNTED) {
        snprintf(edge, sizeof(edge), "%llu\t%u\t%u", (unsigned long long)h->edge_lost, (unsigned)h->edge_from_ms,
                 (unsigned)h->edge_to_ms);
    } else if (h->edge == PPC_EV_EDGE_UNKNOWN) {
        snprintf(edge, sizeof(edge), "-\t%u\t-", (unsigned)h->edge_from_ms);
    } else {
        snprintf(edge, sizeof(edge), "0\t-\t-");
    }
    return fmt(buf, n, "ev.begin\t%u\t%u\t%u\t%u\t%u\t%s\t%u\t%llu\t%u\t%s\t%x\t%s\n", (unsigned)h->req,
               (unsigned)h->id, (unsigned)h->first, (unsigned)h->last, (unsigned)h->at_ms,
               ppc_state_name((enum ppc_state)h->state), (unsigned)h->seq, (unsigned long long)h->wall_s,
               (unsigned)h->now_ms, ppc_cfilter_id((enum ppc_cfilter)h->cfilter), (unsigned)h->unanalyzed, edge);
}

int ppc_evt_format_ev_win(char *buf, size_t n, const struct ppc_evt_ev_win *w)
{
    size_t o;
    int k;
    int i;

    if (!buf || w->side > 1 || (w->flags & ~PPC_EVW_ALL) || w->kept > PPC_EV_KEEP || w->span_ms > PPC_EV_WINDOW_MS) {
        return -1;
    }
    k = snprintf(buf, n, "ev.win\t%u\t%u\t%u\t%u\t%u\t%u\t%llu\t%u\t%u", (unsigned)w->side, (unsigned)w->flags,
                 (unsigned)w->span_ms, (unsigned)w->watched_s, (unsigned)w->held_s, (unsigned)w->shed_s,
                 (unsigned long long)w->lost, (unsigned)w->kept, (unsigned)w->more);
    if (k < 0 || (size_t)k >= n) {
        return -1;
    }
    o = (size_t)k;
    for (i = 1; i < PPC_EV_KINDS; i++) {
        k = snprintf(buf + o, n - o, "\t%u", (unsigned)w->count[i]);
        if (k < 0 || (size_t)k >= n - o) {
            return -1;
        }
        o += (size_t)k;
    }
    if (w->unknown) {
        k = snprintf(buf + o, n - o, "\t%llu\t%u", (unsigned long long)w->lost_near, (unsigned)w->unknown_from_ms);
    } else {
        k = snprintf(buf + o, n - o, "\t%llu\t-", (unsigned long long)w->lost_near);
    }
    if (k < 0 || (size_t)k >= n - o) {
        return -1;
    }
    o += (size_t)k;
    if (o + 2 > n || o + 1 >= PPC_LINE_MAX) {
        return -1;
    }
    buf[o++] = '\n';
    buf[o] = '\0';
    return (int)o;
}

int ppc_evt_format_ev_obs(char *buf, size_t n, const struct ppc_evt_ev_obs *o)
{
    if (o->side > 1 || o->kind == PPC_EV_NONE || o->kind >= PPC_EV_KINDS || (o->flags & ~PPC_EVF_ALL) ||
        o->alive > PPC_EV_WHOLE || !o->seq || !addr_ok(o->mac, PPC_MAC_TEXT, 1) || !addr_ok(o->ip, PPC_IP_TEXT, 0) ||
        !addr_ok(o->ip2, PPC_IP_TEXT, 0)) {
        return -1;
    }
    return fmt(buf, n, "ev.obs\t%u\t%u\t%u\t%u\t%u\t%u\t%s\t%s\t%s\t%u\t%u\n", (unsigned)o->side, (unsigned)o->kind,
               (unsigned)o->flags, (unsigned)o->t_ms, (unsigned)o->seq, (unsigned)o->alive, dash(o->mac), dash(o->ip),
               dash(o->ip2), (unsigned)o->a, (unsigned)o->b);
}

int ppc_evt_format_ev_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "ev.end\t%u\n", (unsigned)req);
}

/* ---- protocol 7 (N1.2): a mark's comparisons ---- */

int ppc_evt_format_in_begin(char *buf, size_t n, const struct ppc_evt_in_head *h)
{
    if (!h->mark || h->pair > 1u || h->final > 1u) {
        return -1;
    }
    return fmt(buf, n, "in.begin\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned)h->req, (unsigned)h->mark,
               (unsigned)h->pair, (unsigned)h->at_ms, (unsigned)h->now_ms, (unsigned)h->final);
}

int ppc_evt_format_in_vis(char *buf, size_t n, const struct ppc_evt_in_vis *v)
{
    if (v->side > 1u || v->loss_known > 1u || v->from_ms > v->to_ms) {
        return -1;
    }
    return fmt(buf, n, "in.vis\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned)v->side,
               (unsigned)v->from_ms, (unsigned)v->to_ms, (unsigned)v->watched_s, (unsigned)v->held_s,
               (unsigned)v->shed_s, (unsigned)v->gap_s, (unsigned)v->frames, (unsigned)v->lost_lo,
               (unsigned)v->lost_hi, (unsigned)v->loss_known, (unsigned)v->own_in, (unsigned)v->own_out);
}

int ppc_evt_format_in_cmp(char *buf, size_t n, const struct ppc_evt_in_cmp *m)
{
    char refs[PPC_IN_REF_MAX][24];
    unsigned i;

    if (m->metric >= PPC_IN_METRICS || m->verdict > 5u || m->quality > 2u || m->reason > 11u || m->notes > 0x3fu) {
        return -1;
    }
    for (i = 0; i < PPC_IN_REF_MAX; i++) {
        if (m->ref[i] && m->alive[i] > PPC_EV_WHOLE) {
            return -1;
        }
        if (m->ref[i]) {
            snprintf(refs[i], sizeof(refs[i]), "%u:%u", (unsigned)m->ref[i], (unsigned)m->alive[i]);
        } else {
            snprintf(refs[i], sizeof(refs[i]), "-");
        }
    }
    return fmt(buf, n, "in.cmp\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%s\t%s\t%s\t%s\n",
               (unsigned)m->metric, (unsigned)m->verdict, (unsigned)m->quality, (unsigned)m->reason,
               (unsigned)m->notes, (unsigned)m->n[0], (unsigned)m->n[1], (unsigned)m->k[0], (unsigned)m->k[1],
               (unsigned)m->stat[0], (unsigned)m->stat[1], (unsigned)m->und[0], (unsigned)m->und[1],
               (unsigned)m->p_e6, refs[0], refs[1], refs[2], refs[3]);
}

int ppc_evt_format_in_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "in.end\t%u\n", (unsigned)req);
}

int ppc_evt_format_bin(char *buf, size_t n, uint64_t second, const uint32_t c[PPC_CLASS_COUNT],
                       uint32_t held)
{
    return fmt(buf, n, "bin\t%llu\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned long long)second,
               (unsigned)c[0], (unsigned)c[1], (unsigned)c[2], (unsigned)c[3], (unsigned)c[4],
               (unsigned)c[5], (unsigned)c[6], (unsigned)c[7], (unsigned)held);
}

int ppc_evt_format_rows_begin(char *buf, size_t n, uint32_t req, uint32_t filter_id,
                              uint32_t first_rank, uint32_t match, uint32_t first_seq,
                              uint32_t last_seq)
{
    return fmt(buf, n, "rows.begin\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned)req, (unsigned)filter_id,
               (unsigned)first_rank, (unsigned)match, (unsigned)first_seq, (unsigned)last_seq);
}

int ppc_evt_format_rows_begin_at(char *buf, size_t n, uint32_t req, uint32_t filter_id, uint32_t first_rank,
                                 uint32_t match, uint32_t first_seq, uint32_t last_seq, uint32_t anchor_rank)
{
    return fmt(buf, n, "rows.begin\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned)req, (unsigned)filter_id,
               (unsigned)first_rank, (unsigned)match, (unsigned)first_seq, (unsigned)last_seq, (unsigned)anchor_rank);
}

int ppc_evt_format_row(char *buf, size_t n, const struct ppc_evt_row *r)
{
    char dir[sizeof(r->dir)];
    char word[sizeof(r->word)];
    char src[PPC_ADDR_TEXT];
    char dst[PPC_ADDR_TEXT];
    char info[PPC_INFO_TEXT];

    field_text(dir, sizeof(dir), r->dir);
    field_text(word, sizeof(word), r->word);
    field_text(src, sizeof(src), r->src);
    field_text(dst, sizeof(dst), r->dst);
    field_text(info, sizeof(info), r->info);
    return fmt(buf, n, "row\t%u\t%llu\t%llu\t%s\t%u\t%s\t%u\t%u\t%s\t%s\t%s\t%u\n", (unsigned)r->seq,
               (unsigned long long)r->rel_us, (unsigned long long)r->gap_us, dir, (unsigned)r->cls,
               word, (unsigned)r->len, (unsigned)r->signal, src, dst, info, (unsigned)r->flags);
}

int ppc_evt_format_rows_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "rows.end\t%u\n", (unsigned)req);
}

int ppc_evt_format_error(char *buf, size_t n, const char *code, const char *text)
{
    char c[16];
    char t[PPC_TEXT_MAX];

    field_text(c, sizeof(c), code);
    field_text(t, sizeof(t), text);
    return fmt(buf, n, "error\t%s\t%s\n", c, t);
}

int ppc_evt_format_note(char *buf, size_t n, const char *key, const char *value)
{
    char k[16];
    char v[64];

    field_text(k, sizeof(k), key);
    field_text(v, sizeof(v), value);
    return fmt(buf, n, "note\t%s\t%s\n", k, v);
}

/* ---- REFERENCE (protocol 17) ------------------------------------------------------ */

int ppc_ref_place_ok(const char *place)
{
    size_t n = place ? strlen(place) : 0;
    size_t i;

    if (n == 0 || n >= PPC_REF_PLACE || place[0] == '.' || place[0] == '-' || place[0] == '_' || place[n - 1] == '_') {
        return 0;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)place[i];

        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '.' || c == '_') {
            continue;
        }
        /* U+00C0 to U+00FF but the two signs among them */
        if (c == 0xc3 && (unsigned char)place[i + 1] >= 0x80 && (unsigned char)place[i + 1] <= 0xbf &&
            (unsigned char)place[i + 1] != 0x97 && (unsigned char)place[i + 1] != 0xb7) {
            i++;
            continue;
        }
        return 0;
    }
    return 1;
}

int ppc_ref_name_of(const char *place, char *out, size_t n)
{
    int k = ppc_ref_place_ok(place) ? snprintf(out, n, "reference-%s.json", place) : -1;

    return k > 0 && (size_t)k < n ? 0 : -1;
}

int ppc_ref_place_of(const char *name, char *out, size_t n)
{
    size_t len = name ? strlen(name) : 0;

    if (len < 16 || strncmp(name, "reference-", 10) != 0 || strcmp(name + len - 5, ".json") != 0 || len - 15 >= n) {
        return -1;
    }
    memcpy(out, name + 10, len - 15);
    out[len - 15] = '\0';
    return ppc_ref_place_ok(out) ? 0 : -1;
}

unsigned ppc_rtt_bin(uint32_t us)
{
    unsigned o = 0;

    if (us < 64u) {
        return 0;
    }
    while (o < 17u && us >> (o + 7u)) {
        o++;
    }
    if (us >> (o + 7u)) {
        return PPC_RTT_BINS - 1u;
    }
    return o * 8u + ((us >> (o + 3u)) & 7u);
}

uint32_t ppc_rtt_bin_us(unsigned bin)
{
    unsigned o = (bin < PPC_RTT_BINS ? bin : PPC_RTT_BINS - 1u) / 8u;

    return ((8u + bin % 8u) << (o + 3u)) + (1u << (o + 2u));
}

int ppc_cmd_format_ref(char *buf, size_t n, const char *what, const char *place)
{
    return ppc_ref_place_ok(place) ? fmt(buf, n, "ref.%s\t%s", what, place) : -1;
}

int ppc_evt_format_ref_item(char *buf, size_t n, const struct ppc_evt_ref *r)
{
    return fmt(buf, n, "ref.item\t%s\t%s\t%llu\t%u\t%u\n", r->place, r->code, (unsigned long long)r->at_s, (unsigned)r->dur_s,
               (unsigned)r->same);
}

int ppc_evt_format_ref_saved(char *buf, size_t n, const char *place, const char *code)
{
    return fmt(buf, n, "ref.saved\t%s\t%s\n", place, code);
}

int ppc_evt_format_ref_begin(char *buf, size_t n, const struct ppc_evt_ref *r)
{
    return fmt(buf, n, "ref.begin\t%s\t%llu\t%u\t%u\n", r->place, (unsigned long long)r->at_s, (unsigned)r->dur_s,
               (unsigned)r->now_s);
}

int ppc_evt_format_ref_row(char *buf, size_t n, const struct ppc_ref_cmp *c)
{
    return fmt(buf, n, "ref.row\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned)c->row, (unsigned)c->verdict,
               (unsigned)c->reason, (unsigned)c->partly, (unsigned)c->n[0], (unsigned)c->n[1], (unsigned)c->v[0], (unsigned)c->v[1],
               (unsigned)c->random[0], (unsigned)c->random[1]);
}

int ppc_evt_format_ref_name(char *buf, size_t n, const struct ppc_ref_named *m)
{
    return fmt(buf, n, "ref.name\t%u\t%u\t%s\t%s\n", (unsigned)m->row, (unsigned)m->now, m->ip[0] ? m->ip : "-",
               m->mac[0] ? m->mac : "-");
}

int ppc_evt_format_ref_end(char *buf, size_t n)
{
    return fmt(buf, n, "ref.end\n");
}

/* Every ref.* line. */
static enum ppc_evt_kind ref_parse(char **f, unsigned n, struct ppc_evt *e)
{
    struct ppc_evt_ref *r = &e->u.ref;
    uint32_t v[10];
    unsigned i;

    if (strcmp(f[0], "ref.end") == 0) {
        return n == 1 ? PPC_EVT_REF_END : PPC_EVT_BAD;
    }
    if (strcmp(f[0], "ref.row") == 0) {
        struct ppc_ref_cmp *c = &e->u.ref_row;

        if (n != 11) {
            return PPC_EVT_BAD;
        }
        for (i = 0; i < 10; i++) {
            if (u32(f[i + 1], &v[i]) != 0) {
                return PPC_EVT_BAD;
            }
        }
        if (v[0] >= PPC_RFR_COUNT || v[1] >= PPC_RFV_COUNT || v[2] >= PPC_RFW_COUNT || v[3] > 1) {
            return PPC_EVT_BAD;
        }
        c->row = (uint8_t)v[0];
        c->verdict = (uint8_t)v[1];
        c->reason = (uint8_t)v[2];
        c->partly = (uint8_t)v[3];
        memcpy(c->n, &v[4], sizeof(c->n));
        memcpy(c->v, &v[6], sizeof(c->v));
        memcpy(c->random, &v[8], sizeof(c->random));
        return PPC_EVT_REF_ROW;
    }
    if (strcmp(f[0], "ref.name") == 0) {
        struct ppc_ref_named *m = &e->u.ref_name;

        if (n != 5 || u32(f[1], &v[0]) != 0 || v[0] >= PPC_RFR_COUNT || u32(f[2], &v[1]) != 0 || v[1] > 1 ||
            (strcmp(f[3], "-") != 0 && copy(m->ip, sizeof(m->ip), f[3]) != 0) ||
            (strcmp(f[4], "-") != 0 && copy(m->mac, sizeof(m->mac), f[4]) != 0)) {
            return PPC_EVT_BAD;
        }
        m->row = (uint8_t)v[0];
        m->now = (uint8_t)v[1];
        return PPC_EVT_REF_NAME;
    }
    if (n < 3 || !ppc_ref_place_ok(f[1])) {
        return PPC_EVT_BAD;
    }
    snprintf(r->place, sizeof(r->place), "%s", f[1]);
    if (strcmp(f[0], "ref.saved") == 0) {
        return n == 3 && copy(r->code, sizeof(r->code), f[2]) == 0 ? PPC_EVT_REF_SAVED : PPC_EVT_BAD;
    }
    if (strcmp(f[0], "ref.item") == 0) {
        if (n != 6 || copy(r->code, sizeof(r->code), f[2]) != 0 || u64(f[3], &r->at_s) != 0 || u32(f[4], &r->dur_s) != 0 ||
            u32(f[5], &v[0]) != 0 || v[0] > 1) {
            return PPC_EVT_BAD;
        }
        r->same = (uint8_t)v[0];
        return PPC_EVT_REF_ITEM;
    }
    if (strcmp(f[0], "ref.begin") == 0) {
        return n == 5 && u64(f[2], &r->at_s) == 0 && u32(f[3], &r->dur_s) == 0 && u32(f[4], &r->now_s) == 0 ? PPC_EVT_REF_BEGIN
                                                                                                          : PPC_EVT_BAD;
    }
    return PPC_EVT_BAD;
}

int ppc_live_token_ok(const char *s)
{
    size_t n = s ? strlen(s) : 0;

    return n >= 16 && n < PPC_LIVE_TOKEN && strspn(s, "0123456789abcdef") == n;
}

int ppc_cmd_format_live(char *buf, size_t n, const char *token, const char *client, uint16_t cport, const char *server,
                        uint16_t sport)
{
    if (!ppc_live_token_ok(token)) {
        return -1;
    }
    if (!client || !*client) {
        return fmt(buf, n, "live\t%s\t-", token);
    }
    return fmt(buf, n, "live\t%s\t%s\t%u\t%s\t%u", token, client, (unsigned)cport, server, (unsigned)sport);
}

int ppc_evt_format_live(char *buf, size_t n, unsigned state, uint64_t sent, uint64_t unsent, uint64_t bytes)
{
    return fmt(buf, n, "live\t%u\t%llu\t%llu\t%llu\n", state, (unsigned long long)sent, (unsigned long long)unsent,
               (unsigned long long)bytes);
}

int ppc_evt_format_bye(char *buf, size_t n)
{
    return fmt(buf, n, "bye\n");
}

int ppc_evt_format_pkt_begin(char *buf, size_t n, const struct ppc_evt_pkt *p)
{
    char dir[sizeof(p->dir)];
    char word[sizeof(p->word)];

    field_text(dir, sizeof(dir), p->dir);
    field_text(word, sizeof(word), p->word);
    return fmt(buf, n, "pkt.begin\t%u\t%u\t%u\t%u\t%llu\t%llu\t%s\t%u\t%s\t%u\t%u\t%u\t%u\n", (unsigned)p->req,
               (unsigned)p->seq, (unsigned)p->rank, (unsigned)p->match, (unsigned long long)p->rel_us,
               (unsigned long long)p->gap_us, dir, (unsigned)p->cls, word, (unsigned)p->wire_len,
               (unsigned)p->stored, (unsigned)p->signal, (unsigned)p->flags);
}

int ppc_evt_format_pkt_ends(char *buf, size_t n, const struct ppc_evt_end *src, const struct ppc_evt_end *dst)
{
    char t[6][PPC_FILTER_TEXT];

    field_text(t[0], sizeof(t[0]), src->addr);
    mark_text(t[1], sizeof(t[1]), src->sub);
    field_text(t[2], sizeof(t[2]), src->filter);
    field_text(t[3], sizeof(t[3]), dst->addr);
    mark_text(t[4], sizeof(t[4]), dst->sub);
    field_text(t[5], sizeof(t[5]), dst->filter);
    return fmt(buf, n, "pkt.ends\t%s\t%s\t%s\t%s\t%s\t%s\n", t[0], t[1], t[2], t[3], t[4], t[5]);
}

int ppc_evt_format_layer(char *buf, size_t n, uint32_t index, int cls, const char *name, const char *text)
{
    char nm[PPC_FIELD_NAME];
    char tx[PPC_FIELD_TEXT];
    char c[8];

    field_text(nm, sizeof(nm), name);
    mark_text(tx, sizeof(tx), text);
    if (cls < 0 || cls >= PPC_CLASS_COUNT) {
        snprintf(c, sizeof(c), "-");
    } else {
        snprintf(c, sizeof(c), "%d", cls);
    }
    return fmt(buf, n, "layer\t%u\t%s\t%s\t%s\n", (unsigned)index, c, nm, tx);
}

int ppc_evt_format_field(char *buf, size_t n, uint32_t layer, const char *name, const char *text, int32_t off,
                         uint32_t len, const char *filter)
{
    char nm[PPC_FIELD_NAME];
    char tx[PPC_FIELD_TEXT];
    char fl[PPC_FILTER_TEXT];
    char o[16];

    field_text(nm, sizeof(nm), name);
    mark_text(tx, sizeof(tx), text);
    field_text(fl, sizeof(fl), filter);
    if (off < 0) {
        snprintf(o, sizeof(o), "-");
        len = 0;
    } else {
        snprintf(o, sizeof(o), "%d", (int)off);
    }
    return fmt(buf, n, "field\t%u\t%s\t%s\t%s\t%u\t%s\n", (unsigned)layer, nm, tx, o, (unsigned)len, fl);
}

int ppc_evt_format_hex(char *buf, size_t n, uint32_t off, const char *hex, const char *ascii)
{
    char hx[PPC_HEX_TEXT];
    char as[PPC_ASCII_TEXT];

    field_text(hx, sizeof(hx), hex);
    field_text(as, sizeof(as), ascii);
    return fmt(buf, n, "hex\t%u\t%s\t%s\n", (unsigned)off, hx, as);
}

int ppc_evt_format_pkt_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "pkt.end\t%u\n", (unsigned)req);
}

int ppc_evt_format_pinned(char *buf, size_t n, uint32_t seq, int on, uint32_t pins)
{
    return fmt(buf, n, "pinned\t%u\t%d\t%u\n", (unsigned)seq, on ? 1 : 0, (unsigned)pins);
}

int ppc_evt_format_finding(char *buf, size_t n, uint32_t layer, const char *text)
{
    char t[PPC_FIELD_TEXT];

    mark_text(t, sizeof(t), text);
    return fmt(buf, n, "finding\t%u\t%s\n", (unsigned)layer, t);
}

int ppc_evt_format_detail(char *buf, size_t n, uint32_t layer, const char *text)
{
    char t[PPC_FIELD_TEXT];

    mark_text(t, sizeof(t), text);
    return fmt(buf, n, "detail\t%u\t%s\n", (unsigned)layer, t);
}

int ppc_evt_format_marks(char *buf, size_t n, uint32_t req, uint32_t view_id, uint32_t match, uint32_t buckets,
                         uint64_t mask)
{
    return fmt(buf, n, "marks\t%u\t%u\t%u\t%u\t%llx\n", (unsigned)req, (unsigned)view_id, (unsigned)match,
               (unsigned)buckets, (unsigned long long)mask);
}

static const char *const save_words[] = { "run", "done", "fail" };

int ppc_evt_format_saved(char *buf, size_t n, enum ppc_save_phase phase, uint32_t packets, uint32_t total,
                         uint64_t bytes, const char *name)
{
    char nm[PPC_SAVE_NAME];

    if ((unsigned)phase >= sizeof(save_words) / sizeof(save_words[0])) {
        return -1;
    }
    field_text(nm, sizeof(nm), name);
    return fmt(buf, n, "saved\t%s\t%u\t%u\t%llu\t%s\n", save_words[phase], (unsigned)packets, (unsigned)total,
               (unsigned long long)bytes, nm);
}

/* `save pcapng` or `save pcap` (protocol 13); a helper reads a bare `save`
 * as pcapng. Only the two packet formats: CSV and REPORT are exports'. */
int ppc_cmd_format_save_format(char *buf, size_t n, unsigned format)
{
    if (format != PPC_XF_PCAPNG && format != PPC_XF_PCAP) {
        return -1;
    }
    return fmt(buf, n, "save\t%s", format == PPC_XF_PCAP ? "pcap" : "pcapng");
}

int ppc_cmd_format_reopen(char *buf, size_t n, const char *name)
{
    if (!ppc_save_name_ok(name)) {
        return -1;
    }
    return fmt(buf, n, "reopen\t%s\n", name);
}

static const char *const keep_word3[3] = { "headers", "full", "unknown" };
static const char *const rr_word[] = { "none",  "ok",       "bad",      "newer",
                                       "other", "mismatch", "toolarge", "unreadable" };
#define RR_WORDS (sizeof(rr_word) / sizeof(rr_word[0]))

int ppc_evt_format_reopened(char *buf, size_t n, const struct ppc_evt_reopened *r)
{
    char nm[PPC_SAVE_NAME];
    char ifc[PPC_IFACE_MAX];
    char utc[24];
    unsigned k = r->keep == PPC_KEEP_HEADERS ? 0u : r->keep == PPC_KEEP_FULL ? 1u : 2u;

    if (!ppc_save_name_ok(r->name) || r->rec >= RR_WORDS) {
        return -1;
    }
    field_text(nm, sizeof(nm), r->name);
    field_text(ifc, sizeof(ifc), r->iface);
    field_text(utc, sizeof(utc), r->started_utc);
    return fmt(buf, n,
               "reopened\t%s\t%s\t%u\t%s\t%s\t%llu\t%u\t%llu\t%llu\t%llu\t%llu\t%u\t%llu\t%s\t%s\t%s\n", nm,
               rr_word[r->rec], (unsigned)r->version, keep_word3[k], r->air ? "air" : "ethernet",
               (unsigned long long)r->frames_lost, r->losses_known ? 1u : 0u, (unsigned long long)r->counted_only,
               (unsigned long long)r->held, (unsigned long long)r->records_expired,
               (unsigned long long)r->bytes_expired, (unsigned)r->marks, (unsigned long long)r->duration_ms,
               utc[0] ? utc : "-", ppc_reason_name((enum ppc_reason)r->stopped_by), ifc[0] ? ifc : "-");
}

int ppc_evt_format_record(char *buf, size_t n, int written, uint64_t bytes, const char *name)
{
    char nm[PPC_SAVE_NAME];

    field_text(nm, sizeof(nm), name);
    return fmt(buf, n, "record\t%s\t%llu\t%s\n", written ? "done" : "fail", (unsigned long long)bytes, nm);
}

const char *ppc_captures_dir(char *buf, size_t n)
{
    const char *env = getenv("POCKETOS_CAPTURES_DIR");
    const char *home = getenv("HOME");
    int len;

    if (env && *env) {
        len = snprintf(buf, n, "%s", env);
    } else {
        len = snprintf(buf, n, "%s/Captures", home && *home ? home : "/root");
    }
    if (len <= 0 || (size_t)len >= n || buf[0] != '/' || strncmp(buf, "/tmp", 4) == 0) {
        return NULL;
    }
    return buf;
}

/* The length of a saved capture's extension: 7 for ".pcapng" (SAVE's
 * default since protocol 13), 5 for ".pcap", 0 for anything else. */
static size_t save_ext_len(const char *name, size_t len)
{
    if (len > 7 && strcmp(name + len - 7, ".pcapng") == 0) {
        return 7;
    }
    if (len > 5 && strcmp(name + len - 5, ".pcap") == 0) {
        return 5;
    }
    return 0;
}

int ppc_save_name_ok(const char *name)
{
    size_t len = name ? strlen(name) : 0;
    size_t ext = name ? save_ext_len(name, len) : 0;
    size_t i;

    if (ext == 0 || len - ext < 9 || len >= PPC_SAVE_NAME || strncmp(name, "capture-", 8) != 0) {
        return 0;
    }
    for (i = 8; i < len - ext; i++) {
        if (!((name[i] >= '0' && name[i] <= '9') || name[i] == '-')) {
            return 0;
        }
    }
    return 1;
}

int ppc_record_name_of(const char *pcap, char *out, size_t outlen)
{
    size_t len;
    size_t stem;

    if (!out || outlen == 0) {
        return -1;
    }
    out[0] = '\0';
    if (!ppc_save_name_ok(pcap)) {
        return -1;
    }
    len = strlen(pcap);
    stem = len - save_ext_len(pcap, len); /* ".pcap" or ".pcapng" off, ".json" on */
    if (stem + 6 > outlen) {
        return -1;
    }
    memcpy(out, pcap, stem);
    memcpy(out + stem, ".json", 6);
    return 0;
}

int ppc_record_name_ok(const char *name)
{
    char as_pcap[PPC_SAVE_NAME];
    size_t len = name ? strlen(name) : 0;

    if (len < 5 || len >= sizeof(as_pcap) || strcmp(name + len - 5, ".json") != 0) {
        return 0;
    }
    memcpy(as_pcap, name, len - 5);
    memcpy(as_pcap + len - 5, ".pcap", 6);
    return ppc_save_name_ok(as_pcap);
}

/* ---- PORT (protocol 11) ------------------------------------------------------------------- */

/* The `port` line's figures in struct order, all 32 bits. */
#define PORT_LIST(X)                                                                                                   \
    X(joined) X(lldp) X(cdp) X(stp) X(stp_tc) X(eapol) X(eap_req) X(eap_fail) X(bad) X(nbrs) X(bridges) X(tagged)    \
    X(untagged) X(vlans) X(rs) X(ra) X(routers) X(prefixes) X(ns) X(na) X(dad) X(d6_msgs) X(d6_servers) X(d6_tx)      \
    X(d6_complete) X(events_warn) X(events_note) X(events_lost) X(replaced) X(blinded)
#define PORT_ONE(name) +1
_Static_assert((0 PORT_LIST(PORT_ONE)) == PPC_PORT_FIELDS, "the port line names every figure of struct ppc_port_totals");
_Static_assert(sizeof(struct ppc_port_totals) == PPC_PORT_FIELDS * 4, "struct ppc_port_totals: figures of 32 bits, no padding");
#undef PORT_ONE

#define POE_ALL (PPC_POE_ADVERTISED | PPC_POE_PSE | PPC_POE_SUPPORTED | PPC_POE_ENABLED | PPC_POE_CLASS | PPC_POE_ALLOC | \
                 PPC_POE_REQ)
#define PN_ALL (PPC_PN_PRIMARY | PPC_PN_SHUTDOWN | PPC_PN_EXPIRED | PPC_PN_CHANGED)
#define PR_ALL (PPC_PR_ZERO | PPC_PR_CONFLICT)
#define PJ_ALL (PPC_PJ_ALL | PPC_PJ_TRIED)

/* A text field of a PORT line: at most srcmax bytes of src (a fixed array
 * need not end in a NUL), cut to n - 1, printable ASCII, "-" when empty. */
static void port_text(char *dst, size_t n, const char *src, size_t srcmax)
{
    size_t len = strnlen(src, srcmax);

    snprintf(dst, n, "%.*s", (int)len, src);
    if (!dst[0]) {
        snprintf(dst, n, "-");
    }
    ppc_sanitize(dst);
}

/* The same into a struct's array, from a line: "-" is empty; too long is
 * refused; what is not printable ASCII becomes a dot. */
static int port_text_in(char *dst, size_t n, char *src)
{
    none_dash(src);
    if (copy(dst, n, src) != 0) {
        return -1;
    }
    ppc_sanitize(dst);
    return 0;
}

/* An IPv6 address as text: lower-case hex digits, colons and dots (an
 * embedded IPv4 address), at least one colon; or nothing. */
static int addr6_ok(const char *s)
{
    size_t len = strnlen(s, PPC_ADDR_TEXT);
    size_t i;
    int colon = 0;

    if (len >= PPC_ADDR_TEXT) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        char c = s[i];

        if (c == ':') {
            colon = 1;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == '.')) {
            return 0;
        }
    }
    return len == 0 || colon;
}

/* A management address: IPv4, IPv6 or a MAC, as the helper writes them. */
static int mgmt_ok(const char *s)
{
    return addr_ok(s, PPC_ADDR_TEXT, 0) || addr6_ok(s);
}

static int mac_ok(const char *s)
{
    return strnlen(s, PPC_MAC_TEXT) < PPC_MAC_TEXT && addr_ok(s, PPC_MAC_TEXT, 1);
}

/* "8000.aa:bb:cc:dd:ee:ff": four hex digits, a dot, a MAC. */
static int bridge_ok(const char *s)
{
    size_t i;

    if (strnlen(s, PPC_BRIDGE_TEXT) != 22) {
        return 0;
    }
    for (i = 0; i < 22; i++) {
        char c = s[i];

        if (i == 4) {
            if (c != '.') {
                return 0;
            }
        } else if (i > 4 && (i - 5) % 3 == 2) {
            if (c != ':') {
                return 0;
            }
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return 0;
        }
    }
    return 1;
}

const char *ppc_bridge_text(const uint8_t id[8], char *buf, size_t n)
{
    if (buf && n) {
        snprintf(buf, n, "%02x%02x.%02x:%02x:%02x:%02x:%02x:%02x", id[0], id[1], id[2], id[3], id[4], id[5], id[6],
                 id[7]);
    }
    return buf;
}

/* ---- FLOW's services (protocol 12) ------------------------------------------------- */

static const char *const flow_service_words[PPC_SVC_COUNT] = {
    "NONE",   "OTHER TCP", "OTHER UDP", "ICMP",   "ICMPV6", "OTHER IP", "HTTP", "HTTPS", "QUIC",  "DNS",
    "DOT",    "MDNS",      "LLMNR",     "NETBIOS", "SMB",   "SSH",      "TELNET", "FTP", "SMTP",  "IMAP",
    "POP3",   "NTP",       "SNMP",      "SYSLOG", "DHCP",   "DHCPV6",   "SSDP", "RDP",   "VNC",   "MQTT",
    "COAP",   "RTSP",      "SIP",       "LDAP",   "KERBEROS", "IPP",    "DB",
};

_Static_assert(sizeof(flow_service_words) / sizeof(flow_service_words[0]) == PPC_SVC_COUNT,
               "a word for every service");

const char *ppc_flow_service_word(unsigned service)
{
    return service < PPC_SVC_COUNT ? flow_service_words[service] : "?";
}

/* The service one TCP or UDP port is taken for; PPC_SVC_NONE when none. */
static unsigned flow_service_port(uint8_t l4, uint16_t p)
{
    switch (p) {
    case 80:
    case 8080:
        return PPC_SVC_HTTP;
    case 443:
    case 8443:
        return l4 == 17 ? PPC_SVC_QUIC : PPC_SVC_HTTPS; /* HTTP/3 runs on UDP's 443 */
    case 53:
        return PPC_SVC_DNS;
    case 853:
        return PPC_SVC_DOT;
    case 5353:
        return PPC_SVC_MDNS;
    case 5355:
        return PPC_SVC_LLMNR;
    case 137:
    case 138:
    case 139:
        return PPC_SVC_NETBIOS;
    case 445:
        return PPC_SVC_SMB;
    case 22:
        return PPC_SVC_SSH;
    case 23:
        return PPC_SVC_TELNET;
    case 20:
    case 21:
        return PPC_SVC_FTP;
    case 25:
    case 465:
    case 587:
        return PPC_SVC_SMTP;
    case 143:
    case 993:
        return PPC_SVC_IMAP;
    case 110:
    case 995:
        return PPC_SVC_POP3;
    case 123:
        return PPC_SVC_NTP;
    case 161:
    case 162:
        return PPC_SVC_SNMP;
    case 514:
        return PPC_SVC_SYSLOG;
    case 67:
    case 68:
        return PPC_SVC_DHCP;
    case 546:
    case 547:
        return PPC_SVC_DHCP6;
    case 1900:
        return PPC_SVC_SSDP;
    case 3389:
        return PPC_SVC_RDP;
    case 5900:
        return PPC_SVC_VNC;
    case 1883:
    case 8883:
        return PPC_SVC_MQTT;
    case 5683:
        return PPC_SVC_COAP;
    case 554:
        return PPC_SVC_RTSP;
    case 5060:
    case 5061:
        return PPC_SVC_SIP;
    case 389:
    case 636:
        return PPC_SVC_LDAP;
    case 88:
        return PPC_SVC_KERBEROS;
    case 631:
    case 9100:
        return PPC_SVC_IPP;
    case 1433:
    case 3306:
    case 5432:
    case 6379:
    case 27017:
        return PPC_SVC_DB;
    default:
        return PPC_SVC_NONE;
    }
}

unsigned ppc_flow_service_of(uint8_t l4, uint16_t port_a, uint16_t port_b)
{
    unsigned sa;
    unsigned sb;

    switch (l4) {
    case 6:
    case 17:
        break;
    case 1:
        return PPC_SVC_ICMP;
    case 58:
        return PPC_SVC_ICMP6;
    default:
        return PPC_SVC_OTHER_IP;
    }
    sa = flow_service_port(l4, port_a);
    sb = flow_service_port(l4, port_b);
    if (sa != PPC_SVC_NONE && sb != PPC_SVC_NONE) {
        return port_a <= port_b ? sa : sb;
    }
    if (sa != PPC_SVC_NONE) {
        return sa;
    }
    if (sb != PPC_SVC_NONE) {
        return sb;
    }
    return l4 == 6 ? PPC_SVC_OTHER_TCP : PPC_SVC_OTHER_UDP;
}

/* A number from a line held to its field's width. */
static int u16in(const char *s, uint16_t *out)
{
    uint32_t v;

    if (u32(s, &v) != 0 || v > 0xffffu) {
        return -1;
    }
    *out = (uint16_t)v;
    return 0;
}

static int u8in(const char *s, uint8_t *out, unsigned max)
{
    uint32_t v;

    if (u32(s, &v) != 0 || v > max) {
        return -1;
    }
    *out = (uint8_t)v;
    return 0;
}

/* A neighbour's 802.1 VLAN names as one field: "<id>:<name>" for each,
 * joined by commas, or "-" for none. A name is printable ASCII with its
 * commas made dots, so neither a tab nor the list's own comma can come from
 * it; the first colon of an item ends its id, so a name may hold colons. */
static int vlans_text(char *dst, size_t n, const struct ppc_evt_port_nbr *x)
{
    size_t o = 0;
    unsigned i;

    if (x->vlans_n > PPC_L2C_VLANS) {
        return -1;
    }
    if (x->vlans_n == 0) {
        snprintf(dst, n, "-");
        return 0;
    }
    for (i = 0; i < x->vlans_n; i++) {
        char nm[PPC_L2C_VNAME];
        char *p;
        int k;

        snprintf(nm, sizeof(nm), "%.*s", (int)strnlen(x->vlan_name[i], PPC_L2C_VNAME), x->vlan_name[i]);
        ppc_sanitize(nm);
        for (p = nm; *p; p++) {
            if (*p == ',') {
                *p = '.';
            }
        }
        k = snprintf(dst + o, n - o, "%s%u:%s", i ? "," : "", (unsigned)x->vlan_id[i], nm);
        if (k < 0 || (size_t)k >= n - o) {
            return -1;
        }
        o += (size_t)k;
    }
    return 0;
}

static int vlans_in(char *s, struct ppc_evt_port_nbr *x)
{
    if (strcmp(s, "-") == 0) {
        return 0;
    }
    for (;;) {
        char *comma = strchr(s, ',');
        char *colon;

        if (comma) {
            *comma = '\0';
        }
        colon = strchr(s, ':');
        if (!colon || x->vlans_n >= PPC_L2C_VLANS) {
            return -1;
        }
        *colon = '\0';
        if (u16in(s, &x->vlan_id[x->vlans_n]) != 0 ||
            copy(x->vlan_name[x->vlans_n], sizeof(x->vlan_name[x->vlans_n]), colon + 1) != 0) {
            return -1;
        }
        ppc_sanitize(x->vlan_name[x->vlans_n]);
        x->vlans_n++;
        if (!comma) {
            return 0;
        }
        s = comma + 1;
    }
}

/* The EAP methods an authenticator asked for, as decimal types joined by
 * commas ("1,25"), or "-". */
static int methods_text(char *dst, size_t n, const struct ppc_evt_port_dot1x *x)
{
    size_t o = 0;
    unsigned i;

    if (x->methods_n > PPC_PORT_EAP_METHODS) {
        return -1;
    }
    if (x->methods_n == 0) {
        snprintf(dst, n, "-");
        return 0;
    }
    for (i = 0; i < x->methods_n; i++) {
        int k = snprintf(dst + o, n - o, "%s%u", i ? "," : "", (unsigned)x->method[i]);

        if (k < 0 || (size_t)k >= n - o) {
            return -1;
        }
        o += (size_t)k;
    }
    return 0;
}

static int methods_in(char *s, struct ppc_evt_port_dot1x *x)
{
    if (strcmp(s, "-") == 0) {
        return 0;
    }
    for (;;) {
        char *comma = strchr(s, ',');

        if (comma) {
            *comma = '\0';
        }
        if (x->methods_n >= PPC_PORT_EAP_METHODS || u8in(s, &x->method[x->methods_n], 255u) != 0) {
            return -1;
        }
        x->methods_n++;
        if (!comma) {
            return 0;
        }
        s = comma + 1;
    }
}

int ppc_evt_format_port(char *buf, size_t n, const struct ppc_port_totals *t)
{
    size_t o;
    int k;

    if (!buf || n < 8) {
        return -1;
    }
    memcpy(buf, "port", 4);
    o = 4;
#define PORT_OUT(name)                                                                                                 \
    k = snprintf(buf + o, n - o, "\t%u", (unsigned)t->name);                                                          \
    if (k < 0 || (size_t)k >= n - o) {                                                                                 \
        buf[0] = '\0';                                                                                                 \
        return -1;                                                                                                     \
    }                                                                                                                  \
    o += (size_t)k;
    PORT_LIST(PORT_OUT)
#undef PORT_OUT
    if (o + 2 > n || o + 1 >= PPC_LINE_MAX) {
        buf[0] = '\0';
        return -1;
    }
    buf[o++] = '\n';
    buf[o] = '\0';
    return (int)o;
}

int ppc_evt_format_port_id(char *buf, size_t n, const struct ppc_evt_port_id *id)
{
    char name[PPC_L2C_NAME];
    char chassis[PPC_L2C_ID];
    char port[PPC_L2C_ID];
    char desc[PPC_L2C_DESC];

    if (id->src > PPC_PS_CDP || (id->poe & ~POE_ALL)) {
        return -1;
    }
    port_text(name, sizeof(name), id->name, sizeof(id->name));
    port_text(chassis, sizeof(chassis), id->chassis, sizeof(id->chassis));
    port_text(port, sizeof(port), id->port, sizeof(id->port));
    port_text(desc, sizeof(desc), id->port_desc, sizeof(id->port_desc));
    return fmt(buf, n, "port.id\t%u\t%u\t%llu\t%u\t%s\t%s\t%s\t%s\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned)id->src,
               (unsigned)id->seq, (unsigned long long)id->last_us, (unsigned)id->ttl_s, name, chassis, port, desc,
               (unsigned)id->vlan, (unsigned)id->voice_vlan, (unsigned)id->poe, (unsigned)id->poe_class,
               (unsigned)id->poe_alloc_dw, (unsigned)id->nbrs);
}

int ppc_evt_format_port_begin(char *buf, size_t n, const struct ppc_evt_port_head *h)
{
    if ((h->joined & ~PJ_ALL) || h->cfilter >= PPC_CFILTER_COUNT || h->wired > 1u) {
        return -1;
    }
    return fmt(buf, n, "port.begin\t%u\t%llu\t%llu\t%u\t%s\t%u\n", (unsigned)h->req, (unsigned long long)h->now_us,
               (unsigned long long)h->listen_ms, (unsigned)h->joined, ppc_cfilter_id((enum ppc_cfilter)h->cfilter),
               (unsigned)h->wired);
}

int ppc_evt_format_port_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "port.end\t%u\n", (unsigned)req);
}

int ppc_evt_format_port_nbr(char *buf, size_t n, const struct ppc_evt_port_nbr *x)
{
    char chassis[PPC_L2C_ID];
    char port[PPC_L2C_ID];
    char port_desc[PPC_L2C_DESC];
    char name[PPC_L2C_NAME];
    char sys_desc[PPC_L2C_DESC];
    char platform[PPC_L2C_PLAT];
    char vtp[PPC_L2C_VTP];
    char vlans[PPC_L2C_VLANS * (6 + PPC_L2C_VNAME)];

    if ((x->proto != PPC_L2C_LLDP && x->proto != PPC_L2C_CDP) || (x->nflags & ~PN_ALL) || !x->mac[0] ||
        !mac_ok(x->mac) || strnlen(x->mgmt, sizeof(x->mgmt)) >= sizeof(x->mgmt) || !mgmt_ok(x->mgmt) ||
        (x->poe & ~POE_ALL) || x->macphy > 7u || x->duplex > 2u || x->med_class > 4u ||
        vlans_text(vlans, sizeof(vlans), x) != 0) {
        return -1;
    }
    port_text(chassis, sizeof(chassis), x->chassis, sizeof(x->chassis));
    port_text(port, sizeof(port), x->port, sizeof(x->port));
    port_text(port_desc, sizeof(port_desc), x->port_desc, sizeof(x->port_desc));
    port_text(name, sizeof(name), x->name, sizeof(x->name));
    port_text(sys_desc, sizeof(sys_desc), x->sys_desc, sizeof(x->sys_desc));
    port_text(platform, sizeof(platform), x->platform, sizeof(x->platform));
    port_text(vtp, sizeof(vtp), x->vtp, sizeof(x->vtp));
    return fmt(buf, n,
               "port.nbr\t%u\t%u\t%s\t%u\t%u\t%llu\t%llu\t%u\t%u\t%s\t%u\t%s\t%s\t%s\t%s\t%s\t%u\t%u\t%s\t%u\t%u\t%u\t%u"
               "\t%s\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%s\n",
               (unsigned)x->proto, (unsigned)x->nflags, x->mac, (unsigned)x->seq, (unsigned)x->count,
               (unsigned long long)x->first_us, (unsigned long long)x->last_us, (unsigned)x->ttl_s,
               (unsigned)x->chassis_sub, chassis, (unsigned)x->port_sub, port, port_desc, name, sys_desc, platform,
               (unsigned)x->caps, (unsigned)x->caps_on, dash(x->mgmt), (unsigned)x->pvid, (unsigned)x->voice_vlan,
               (unsigned)x->voice_prio, (unsigned)x->voice_dscp, vlans, (unsigned)x->poe, (unsigned)x->poe_class,
               (unsigned)x->poe_req_dw, (unsigned)x->poe_alloc_dw, (unsigned)x->mau_type, (unsigned)x->macphy,
               (unsigned)x->duplex, (unsigned)x->max_frame, (unsigned)x->med_class, vtp);
}

int ppc_evt_format_port_stp(char *buf, size_t n, const struct ppc_evt_port_stp *x)
{
    char mst[PPC_L2C_MST];

    if (!bridge_ok(x->bridge) || (x->root[0] && !bridge_ok(x->root)) || !mac_ok(x->mac) || x->pvst > 1u) {
        return -1;
    }
    port_text(mst, sizeof(mst), x->mst_name, sizeof(x->mst_name));
    return fmt(buf, n, "port.stp\t%s\t%s\t%s\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%llu\t%llu\t%s\t%u\n",
               x->bridge, dash(x->root), dash(x->mac), (unsigned)x->root_cost, (unsigned)x->port_id,
               (unsigned)x->version, (unsigned)x->bflags, (unsigned)x->pvst, (unsigned)x->pvst_vlan,
               (unsigned)x->hello_ms, (unsigned)x->max_age_ms, (unsigned)x->fwd_delay_ms, (unsigned)x->count,
               (unsigned)x->tc, (unsigned)x->seq, (unsigned long long)x->first_us, (unsigned long long)x->last_us, mst,
               (unsigned)x->mst_rev);
}

int ppc_evt_format_port_dot1x(char *buf, size_t n, const struct ppc_evt_port_dot1x *x)
{
    char methods[PPC_PORT_EAP_METHODS * 4];

    if (!mac_ok(x->auth_mac) || methods_text(methods, sizeof(methods), x) != 0) {
        return -1;
    }
    return fmt(buf, n, "port.dot1x\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%s\t%s\t%u\t%llu\t%llu\n",
               (unsigned)x->frames, (unsigned)x->starts, (unsigned)x->logoffs, (unsigned)x->keys,
               (unsigned)x->requests, (unsigned)x->id_requests, (unsigned)x->responses, (unsigned)x->successes,
               (unsigned)x->failures, (unsigned)x->own, methods, dash(x->auth_mac), (unsigned)x->seq,
               (unsigned long long)x->first_us, (unsigned long long)x->last_us);
}

int ppc_evt_format_port_vlan(char *buf, size_t n, const struct ppc_evt_port_vlan *x)
{
    if (x->advertised > 0x0fu) {
        return -1;
    }
    return fmt(buf, n, "port.vlan\t%u\t%u\t%u\t%u\t%u\t%llu\n", (unsigned)x->vid, (unsigned)x->prios,
               (unsigned)x->advertised, (unsigned)x->frames, (unsigned)x->seq, (unsigned long long)x->last_us);
}

int ppc_evt_format_port_rtr(char *buf, size_t n, const struct ppc_evt_port_rtr *x)
{
    if (!x->ip[0] || !addr6_ok(x->ip) || !mac_ok(x->mac) || !addr6_ok(x->dns) || (x->rflags & ~PR_ALL)) {
        return -1;
    }
    return fmt(buf, n, "port.rtr\t%s\t%s\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%s\t%u\t%u\t%llu\t%llu\n", x->ip, dash(x->mac),
               (unsigned)x->raflags, (unsigned)x->rflags, (unsigned)x->hop_limit, (unsigned)x->lifetime_s,
               (unsigned)x->mtu, (unsigned)x->prefixes_n, (unsigned)x->dns_n, dash(x->dns), (unsigned)x->count,
               (unsigned)x->seq, (unsigned long long)x->first_us, (unsigned long long)x->last_us);
}

int ppc_evt_format_port_pfx(char *buf, size_t n, const struct ppc_evt_port_pfx *x)
{
    if (!x->prefix[0] || !addr6_ok(x->prefix) || x->len > 128u || !addr6_ok(x->router)) {
        return -1;
    }
    return fmt(buf, n, "port.pfx\t%s\t%u\t%u\t%u\t%u\t%s\t%u\t%u\t%llu\n", x->prefix, (unsigned)x->len,
               (unsigned)x->pflags, (unsigned)x->valid_s, (unsigned)x->preferred_s, dash(x->router),
               (unsigned)x->routers, (unsigned)x->seq, (unsigned long long)x->last_us);
}

int ppc_evt_format_port_d6(char *buf, size_t n, const struct ppc_evt_port_d6 *x)
{
    if (!addr6_ok(x->ip) || !mac_ok(x->mac) || !addr6_ok(x->dns)) {
        return -1;
    }
    return fmt(buf, n, "port.d6\t%u\t%u\t%s\t%s\t%u\t%u\t%s\t%u\t%llu\n", (unsigned)x->duid_type, (unsigned)x->duid_len,
               dash(x->ip), dash(x->mac), (unsigned)x->advertises, (unsigned)x->replies, dash(x->dns),
               (unsigned)x->seq, (unsigned long long)x->first_us);
}

int ppc_evt_format_port_evt(char *buf, size_t n, const struct ppc_evt_port_event *x)
{
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];

    if (x->kind == PPC_PK_NONE || x->kind >= PPC_PK_COUNT || x->sev > PPC_NS_WARN || !mac_ok(x->mac) ||
        !mac_ok(x->mac2)) {
        return -1;
    }
    /* a and b are what the kind says: an address, a bridge id, a port or a
     * name taken from a frame; free text, so made printable and cut */
    port_text(a, sizeof(a), x->a, sizeof(x->a));
    port_text(b, sizeof(b), x->b, sizeof(x->b));
    return fmt(buf, n, "port.evt\t%u\t%u\t%u\t%u\t%u\t%llu\t%llu\t%s\t%s\t%s\t%s\t%u\t%u\n", (unsigned)x->kind,
               (unsigned)x->sev, (unsigned)x->count, (unsigned)x->seq, (unsigned)x->seq2,
               (unsigned long long)x->first_us, (unsigned long long)x->last_us, a, b, dash(x->mac), dash(x->mac2),
               (unsigned)x->v1, (unsigned)x->v2);
}

/* The PORT lines, from f[0] "port" or "port.*". Each has at least its
 * fields; words after them are ignored, so a later helper may add fields at
 * a line's end. An unknown "port.*" word is not an event (NONE). */
static enum ppc_evt_kind port_parse(char **f, int n, struct ppc_evt *e)
{
    int i;

    if (strcmp(f[0], "port") == 0) {
        struct ppc_port_totals *t = &e->u.port;
        int k = 1;

        if (n < 1 + PPC_PORT_FIELDS) {
            return PPC_EVT_BAD;
        }
#define PORT_IN(name)                                                                                                  \
    if (u32(f[k++], &t->name) != 0) {                                                                                  \
        return PPC_EVT_BAD;                                                                                            \
    }
        PORT_LIST(PORT_IN)
#undef PORT_IN
        if (t->joined & ~PJ_ALL) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_PORT;
    }
    if (strcmp(f[0], "port.id") == 0) {
        struct ppc_evt_port_id *x = &e->u.port_id;

        if (n < 15 || u8in(f[1], &x->src, PPC_PS_CDP) != 0 || u32(f[2], &x->seq) != 0 || u64(f[3], &x->last_us) != 0 ||
            u16in(f[4], &x->ttl_s) != 0 || port_text_in(x->name, sizeof(x->name), f[5]) != 0 ||
            port_text_in(x->chassis, sizeof(x->chassis), f[6]) != 0 || port_text_in(x->port, sizeof(x->port), f[7]) != 0 ||
            port_text_in(x->port_desc, sizeof(x->port_desc), f[8]) != 0 || u16in(f[9], &x->vlan) != 0 ||
            u16in(f[10], &x->voice_vlan) != 0 || u8in(f[11], &x->poe, POE_ALL) != 0 ||
            u8in(f[12], &x->poe_class, 255u) != 0 || u16in(f[13], &x->poe_alloc_dw) != 0 ||
            u8in(f[14], &x->nbrs, 255u) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_PORT_ID;
    }
    if (strcmp(f[0], "port.begin") == 0) {
        struct ppc_evt_port_head *h = &e->u.port_head;
        int cf;

        if (n < 7 || u32(f[1], &h->req) != 0 || u64(f[2], &h->now_us) != 0 || u64(f[3], &h->listen_ms) != 0 ||
            u8in(f[4], &h->joined, PJ_ALL) != 0 || (h->joined & ~PJ_ALL) || u8in(f[6], &h->wired, 1u) != 0) {
            return PPC_EVT_BAD;
        }
        cf = ppc_cfilter_parse(f[5]);
        if (cf < 0) {
            return PPC_EVT_BAD;
        }
        h->cfilter = (uint8_t)cf;
        return PPC_EVT_PORT_BEGIN;
    }
    if (strcmp(f[0], "port.end") == 0) {
        if (n < 2 || u32(f[1], &e->u.port_head.req) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_PORT_END;
    }
    if (strcmp(f[0], "port.nbr") == 0) {
        struct ppc_evt_port_nbr *x = &e->u.port_nbr;

        if (n < 35) {
            return PPC_EVT_BAD;
        }
        none_dash(f[19]);
        if (u8in(f[1], &x->proto, PPC_L2C_CDP) != 0 || x->proto < PPC_L2C_LLDP || u8in(f[2], &x->nflags, PN_ALL) != 0 ||
            (x->nflags & ~PN_ALL) || !f[3][0] || !mac_ok(f[3]) || u32(f[4], &x->seq) != 0 ||
            u32(f[5], &x->count) != 0 || u64(f[6], &x->first_us) != 0 || u64(f[7], &x->last_us) != 0 ||
            u16in(f[8], &x->ttl_s) != 0 || u8in(f[9], &x->chassis_sub, 255u) != 0 ||
            port_text_in(x->chassis, sizeof(x->chassis), f[10]) != 0 || u8in(f[11], &x->port_sub, 255u) != 0 ||
            port_text_in(x->port, sizeof(x->port), f[12]) != 0 ||
            port_text_in(x->port_desc, sizeof(x->port_desc), f[13]) != 0 ||
            port_text_in(x->name, sizeof(x->name), f[14]) != 0 ||
            port_text_in(x->sys_desc, sizeof(x->sys_desc), f[15]) != 0 ||
            port_text_in(x->platform, sizeof(x->platform), f[16]) != 0 || u16in(f[17], &x->caps) != 0 ||
            u16in(f[18], &x->caps_on) != 0 || !mgmt_ok(f[19]) || copy(x->mgmt, sizeof(x->mgmt), f[19]) != 0 ||
            u16in(f[20], &x->pvid) != 0 || u16in(f[21], &x->voice_vlan) != 0 || u8in(f[22], &x->voice_prio, 255u) != 0 ||
            u8in(f[23], &x->voice_dscp, 255u) != 0 || vlans_in(f[24], x) != 0 || u8in(f[25], &x->poe, POE_ALL) != 0 ||
            (x->poe & ~POE_ALL) || u8in(f[26], &x->poe_class, 255u) != 0 || u16in(f[27], &x->poe_req_dw) != 0 ||
            u16in(f[28], &x->poe_alloc_dw) != 0 || u16in(f[29], &x->mau_type) != 0 || u8in(f[30], &x->macphy, 7u) != 0 ||
            u8in(f[31], &x->duplex, 2u) != 0 || u16in(f[32], &x->max_frame) != 0 ||
            u8in(f[33], &x->med_class, 4u) != 0 || port_text_in(x->vtp, sizeof(x->vtp), f[34]) != 0) {
            return PPC_EVT_BAD;
        }
        copy(x->mac, sizeof(x->mac), f[3]);
        return PPC_EVT_PORT_NBR;
    }
    if (strcmp(f[0], "port.stp") == 0) {
        struct ppc_evt_port_stp *x = &e->u.port_stp;

        if (n < 20) {
            return PPC_EVT_BAD;
        }
        none_dash(f[2]);
        none_dash(f[3]);
        if (!bridge_ok(f[1]) || (f[2][0] && !bridge_ok(f[2])) || !mac_ok(f[3]) || u32(f[4], &x->root_cost) != 0 ||
            u16in(f[5], &x->port_id) != 0 || u8in(f[6], &x->version, 255u) != 0 || u8in(f[7], &x->bflags, 255u) != 0 ||
            u8in(f[8], &x->pvst, 1u) != 0 || u16in(f[9], &x->pvst_vlan) != 0 || u16in(f[10], &x->hello_ms) != 0 ||
            u16in(f[11], &x->max_age_ms) != 0 || u16in(f[12], &x->fwd_delay_ms) != 0 || u32(f[13], &x->count) != 0 ||
            u32(f[14], &x->tc) != 0 || u32(f[15], &x->seq) != 0 || u64(f[16], &x->first_us) != 0 ||
            u64(f[17], &x->last_us) != 0 || port_text_in(x->mst_name, sizeof(x->mst_name), f[18]) != 0 ||
            u16in(f[19], &x->mst_rev) != 0) {
            return PPC_EVT_BAD;
        }
        copy(x->bridge, sizeof(x->bridge), f[1]);
        copy(x->root, sizeof(x->root), f[2]);
        copy(x->mac, sizeof(x->mac), f[3]);
        return PPC_EVT_PORT_STP;
    }
    if (strcmp(f[0], "port.dot1x") == 0) {
        struct ppc_evt_port_dot1x *x = &e->u.port_dot1x;
        uint32_t *c[] = { &x->frames,    &x->starts,    &x->logoffs,   &x->keys,     &x->requests,
                          &x->id_requests, &x->responses, &x->successes, &x->failures, &x->own };

        if (n < 16) {
            return PPC_EVT_BAD;
        }
        for (i = 0; i < 10; i++) {
            if (u32(f[1 + i], c[i]) != 0) {
                return PPC_EVT_BAD;
            }
        }
        none_dash(f[12]);
        if (methods_in(f[11], x) != 0 || !mac_ok(f[12]) || u32(f[13], &x->seq) != 0 || u64(f[14], &x->first_us) != 0 ||
            u64(f[15], &x->last_us) != 0) {
            return PPC_EVT_BAD;
        }
        copy(x->auth_mac, sizeof(x->auth_mac), f[12]);
        return PPC_EVT_PORT_DOT1X;
    }
    if (strcmp(f[0], "port.vlan") == 0) {
        struct ppc_evt_port_vlan *x = &e->u.port_vlan;

        if (n < 7 || u16in(f[1], &x->vid) != 0 || u8in(f[2], &x->prios, 255u) != 0 ||
            u8in(f[3], &x->advertised, 0x0fu) != 0 || u32(f[4], &x->frames) != 0 || u32(f[5], &x->seq) != 0 ||
            u64(f[6], &x->last_us) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_PORT_VLAN;
    }
    if (strcmp(f[0], "port.rtr") == 0) {
        struct ppc_evt_port_rtr *x = &e->u.port_rtr;

        if (n < 15) {
            return PPC_EVT_BAD;
        }
        none_dash(f[2]);
        none_dash(f[10]);
        if (!f[1][0] || !addr6_ok(f[1]) || !mac_ok(f[2]) || u8in(f[3], &x->raflags, 255u) != 0 ||
            u8in(f[4], &x->rflags, PR_ALL) != 0 || (x->rflags & ~PR_ALL) || u8in(f[5], &x->hop_limit, 255u) != 0 ||
            u16in(f[6], &x->lifetime_s) != 0 || u32(f[7], &x->mtu) != 0 || u8in(f[8], &x->prefixes_n, 255u) != 0 ||
            u8in(f[9], &x->dns_n, 255u) != 0 || !addr6_ok(f[10]) || u32(f[11], &x->count) != 0 ||
            u32(f[12], &x->seq) != 0 || u64(f[13], &x->first_us) != 0 || u64(f[14], &x->last_us) != 0) {
            return PPC_EVT_BAD;
        }
        copy(x->ip, sizeof(x->ip), f[1]);
        copy(x->mac, sizeof(x->mac), f[2]);
        copy(x->dns, sizeof(x->dns), f[10]);
        return PPC_EVT_PORT_RTR;
    }
    if (strcmp(f[0], "port.pfx") == 0) {
        struct ppc_evt_port_pfx *x = &e->u.port_pfx;

        if (n < 10) {
            return PPC_EVT_BAD;
        }
        none_dash(f[6]);
        if (!f[1][0] || !addr6_ok(f[1]) || u8in(f[2], &x->len, 128u) != 0 || u8in(f[3], &x->pflags, 255u) != 0 ||
            u32(f[4], &x->valid_s) != 0 || u32(f[5], &x->preferred_s) != 0 || !addr6_ok(f[6]) ||
            u8in(f[7], &x->routers, 255u) != 0 || u32(f[8], &x->seq) != 0 || u64(f[9], &x->last_us) != 0) {
            return PPC_EVT_BAD;
        }
        copy(x->prefix, sizeof(x->prefix), f[1]);
        copy(x->router, sizeof(x->router), f[6]);
        return PPC_EVT_PORT_PFX;
    }
    if (strcmp(f[0], "port.d6") == 0) {
        struct ppc_evt_port_d6 *x = &e->u.port_d6;

        if (n < 10) {
            return PPC_EVT_BAD;
        }
        none_dash(f[3]);
        none_dash(f[4]);
        none_dash(f[7]);
        if (u16in(f[1], &x->duid_type) != 0 || u8in(f[2], &x->duid_len, 255u) != 0 || !addr6_ok(f[3]) ||
            !mac_ok(f[4]) || u32(f[5], &x->advertises) != 0 || u32(f[6], &x->replies) != 0 || !addr6_ok(f[7]) ||
            u32(f[8], &x->seq) != 0 || u64(f[9], &x->first_us) != 0) {
            return PPC_EVT_BAD;
        }
        copy(x->ip, sizeof(x->ip), f[3]);
        copy(x->mac, sizeof(x->mac), f[4]);
        copy(x->dns, sizeof(x->dns), f[7]);
        return PPC_EVT_PORT_D6;
    }
    if (strcmp(f[0], "port.evt") == 0) {
        struct ppc_evt_port_event *x = &e->u.port_evt;

        if (n < 14) {
            return PPC_EVT_BAD;
        }
        none_dash(f[10]);
        none_dash(f[11]);
        if (u8in(f[1], &x->kind, PPC_PK_COUNT - 1u) != 0 || x->kind == PPC_PK_NONE ||
            u8in(f[2], &x->sev, PPC_NS_WARN) != 0 || u32(f[3], &x->count) != 0 || u32(f[4], &x->seq) != 0 ||
            u32(f[5], &x->seq2) != 0 || u64(f[6], &x->first_us) != 0 || u64(f[7], &x->last_us) != 0 ||
            port_text_in(x->a, sizeof(x->a), f[8]) != 0 || port_text_in(x->b, sizeof(x->b), f[9]) != 0 ||
            !mac_ok(f[10]) || !mac_ok(f[11]) || u32(f[12], &x->v1) != 0 || u32(f[13], &x->v2) != 0) {
            return PPC_EVT_BAD;
        }
        copy(x->mac, sizeof(x->mac), f[10]);
        copy(x->mac2, sizeof(x->mac2), f[11]);
        return PPC_EVT_PORT_EVT;
    }
    return PPC_EVT_NONE;
}

enum ppc_evt_kind ppc_evt_parse(const char *line, struct ppc_evt *e)
{
    char buf[PPC_LINE_MAX];
    char *f[PPC_FIELDS_MAX];
    int n = split(line, buf, sizeof(buf), f, PPC_FIELDS_MAX, 0);
    int i;

    memset(e, 0, sizeof(*e));
    if (n <= 0 || (n == 1 && f[0][0] == '\0')) {
        e->kind = n < 0 ? PPC_EVT_BAD : PPC_EVT_NONE;
        return e->kind;
    }
    e->kind = PPC_EVT_BAD;
    if (strcmp(f[0], "hello") == 0) {
        if (n != 4 || u32(f[1], &e->u.hello.proto) != 0 ||
            copy(e->u.hello.version, sizeof(e->u.hello.version), f[2]) != 0 ||
            copy(e->u.hello.backend, sizeof(e->u.hello.backend), f[3]) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_HELLO;
    } else if (strcmp(f[0], "state") == 0) {
        int s;
        int r;
        uint32_t cs;

        if (n != 6) {
            return e->kind;
        }
        s = parse_state(f[1]);
        r = parse_reason(f[2]);
        if (s < 0 || r < 0 || u32(f[4], &e->u.state.speed) != 0 || u32(f[5], &cs) != 0 || cs > 1) {
            return e->kind;
        }
        if (strcmp(f[3], "-") != 0) {
            if (!ppc_iface_ok(f[3])) {
                return e->kind;
            }
            copy(e->u.state.iface, sizeof(e->u.state.iface), f[3]);
        }
        e->u.state.state = (enum ppc_state)s;
        e->u.state.reason = (enum ppc_reason)r;
        e->u.state.clock_set = (uint8_t)cs;
        e->kind = PPC_EVT_STATE;
    } else if (strcmp(f[0], "stats") == 0) {
        struct ppc_counters *c = &e->u.stats;
        uint64_t *wide[] = { &c->elapsed_ms, &c->seen, &c->stored, &c->held, &c->kdrop, &c->ifdrop,
                             &c->shed,       &c->bytes, &c->pps,   &c->bps };
        uint32_t *narrow[] = { &c->first_seq, &c->last_seq, &c->match, &c->fill_permille };
        int k = 1;

        if (n != 1 + 10 + 4 + 1 + PPC_CLASS_COUNT + PPC_SIGNAL_COUNT) {
            return e->kind;
        }
        for (i = 0; i < 10; i++) {
            if (u64(f[k++], wide[i]) != 0) {
                return e->kind;
            }
        }
        for (i = 0; i < 4; i++) {
            if (u32(f[k++], narrow[i]) != 0) {
                return e->kind;
            }
        }
        if (u64(f[k++], &c->ui_skipped) != 0) {
            return e->kind;
        }
        for (i = 0; i < PPC_CLASS_COUNT; i++) {
            if (u64(f[k++], &c->cls[i]) != 0) {
                return e->kind;
            }
        }
        for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
            if (u32(f[k++], &c->sig[i]) != 0) {
                return e->kind;
            }
        }
        e->kind = PPC_EVT_STATS;
    } else if (strcmp(f[0], "bin") == 0) {
        if (n != 2 + PPC_CLASS_COUNT + 1 || u64(f[1], &e->u.bin.second) != 0) {
            return e->kind;
        }
        for (i = 0; i < PPC_CLASS_COUNT; i++) {
            if (u32(f[2 + i], &e->u.bin.cls[i]) != 0) {
                return e->kind;
            }
        }
        if (u32(f[2 + PPC_CLASS_COUNT], &e->u.bin.held) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_BIN;
    } else if (strcmp(f[0], "rows.begin") == 0) {
        if ((n != 7 && n != 8) || u32(f[1], &e->u.rows.req) != 0 || u32(f[2], &e->u.rows.filter_id) != 0 ||
            u32(f[3], &e->u.rows.first_rank) != 0 || u32(f[4], &e->u.rows.match) != 0 ||
            u32(f[5], &e->u.rows.first_seq) != 0 || u32(f[6], &e->u.rows.last_seq) != 0 ||
            (n == 8 && u32(f[7], &e->u.rows.anchor_rank) != 0)) {
            return e->kind;
        }
        if (n == 7) {
            e->u.rows.anchor_rank = e->u.rows.first_rank;
        }
        e->kind = PPC_EVT_ROWS_BEGIN;
    } else if (strcmp(f[0], "rows.end") == 0) {
        if (n != 2 || u32(f[1], &e->u.rows.req) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_ROWS_END;
    } else if (strcmp(f[0], "row") == 0) {
        struct ppc_evt_row *r = &e->u.row;
        uint32_t cls;
        uint32_t sig;

        uint32_t flags = 0;

        if ((n != 12 && n != 13) || (n == 13 && (u32(f[12], &flags) != 0 || flags > 0xff)) ||
            u32(f[1], &r->seq) != 0 || u64(f[2], &r->rel_us) != 0 ||
            u64(f[3], &r->gap_us) != 0 || copy(r->dir, sizeof(r->dir), f[4]) != 0 ||
            u32(f[5], &cls) != 0 || cls >= PPC_CLASS_COUNT || copy(r->word, sizeof(r->word), f[6]) != 0 ||
            u32(f[7], &r->len) != 0 || u32(f[8], &sig) != 0 || sig > 0xffffu ||
            copy(r->src, sizeof(r->src), f[9]) != 0 || copy(r->dst, sizeof(r->dst), f[10]) != 0 ||
            copy(r->info, sizeof(r->info), f[11]) != 0) {
            return e->kind;
        }
        r->cls = (uint8_t)cls;
        r->signal = (uint16_t)sig;
        r->flags = (uint8_t)flags;
        e->kind = PPC_EVT_ROW;
    } else if (strcmp(f[0], "error") == 0) {
        if (n != 3 || copy(e->u.error.code, sizeof(e->u.error.code), f[1]) != 0) {
            return e->kind;
        }
        snprintf(e->u.error.text, sizeof(e->u.error.text), "%s", f[2]);
        e->kind = PPC_EVT_ERROR;
    } else if (strcmp(f[0], "note") == 0) {
        if (n != 3 || copy(e->u.note.key, sizeof(e->u.note.key), f[1]) != 0) {
            return e->kind;
        }
        snprintf(e->u.note.value, sizeof(e->u.note.value), "%s", f[2]);
        e->kind = PPC_EVT_NOTE;
    } else if (strncmp(f[0], "ref.", 4) == 0) {
        e->kind = ref_parse(f, (unsigned)n, e);
    } else if (strcmp(f[0], "live") == 0) {
        uint32_t st;

        if (n != 5 || u32(f[1], &st) != 0 || st == PPC_LIVE_NONE || st >= PPC_LIVE_STATES ||
            u64(f[2], &e->u.live.sent) != 0 || u64(f[3], &e->u.live.unsent) != 0 || u64(f[4], &e->u.live.bytes) != 0) {
            return e->kind;
        }
        e->u.live.state = (uint8_t)st;
        e->kind = PPC_EVT_LIVE;
    } else if (strcmp(f[0], "bye") == 0) {
        e->kind = n == 1 ? PPC_EVT_BYE : PPC_EVT_BAD;
    } else if (strcmp(f[0], "pkt.begin") == 0) {
        struct ppc_evt_pkt *p = &e->u.pkt;
        uint32_t cls;
        uint32_t sig;
        uint32_t flags;

        if (n != 14 || u32(f[1], &p->req) != 0 || u32(f[2], &p->seq) != 0 || u32(f[3], &p->rank) != 0 ||
            u32(f[4], &p->match) != 0 || u64(f[5], &p->rel_us) != 0 || u64(f[6], &p->gap_us) != 0 ||
            copy(p->dir, sizeof(p->dir), f[7]) != 0 || u32(f[8], &cls) != 0 || cls >= PPC_CLASS_COUNT ||
            copy(p->word, sizeof(p->word), f[9]) != 0 || u32(f[10], &p->wire_len) != 0 ||
            u32(f[11], &p->stored) != 0 || u32(f[12], &sig) != 0 || sig > 0xffffu || u32(f[13], &flags) != 0 ||
            flags > 0xff) {
            return e->kind;
        }
        p->cls = (uint8_t)cls;
        p->signal = (uint16_t)sig;
        p->flags = (uint8_t)flags;
        e->kind = PPC_EVT_PKT_BEGIN;
    } else if (strcmp(f[0], "pkt.ends") == 0) {
        if (n != 7 || copy(e->u.ends.src.addr, sizeof(e->u.ends.src.addr), f[1]) != 0 ||
            copy(e->u.ends.src.sub, sizeof(e->u.ends.src.sub), f[2]) != 0 ||
            copy(e->u.ends.src.filter, sizeof(e->u.ends.src.filter), f[3]) != 0 ||
            copy(e->u.ends.dst.addr, sizeof(e->u.ends.dst.addr), f[4]) != 0 ||
            copy(e->u.ends.dst.sub, sizeof(e->u.ends.dst.sub), f[5]) != 0 ||
            copy(e->u.ends.dst.filter, sizeof(e->u.ends.dst.filter), f[6]) != 0) {
            return e->kind;
        }
        none_dash(e->u.ends.src.sub);
        none_dash(e->u.ends.src.filter);
        none_dash(e->u.ends.dst.sub);
        none_dash(e->u.ends.dst.filter);
        e->kind = PPC_EVT_PKT_ENDS;
    } else if (strcmp(f[0], "layer") == 0) {
        uint32_t cls = 0;

        if (n != 5 || u32(f[1], &e->u.layer.index) != 0 ||
            (strcmp(f[2], "-") != 0 && (u32(f[2], &cls) != 0 || cls >= PPC_CLASS_COUNT)) ||
            copy(e->u.layer.name, sizeof(e->u.layer.name), f[3]) != 0 ||
            copy(e->u.layer.text, sizeof(e->u.layer.text), f[4]) != 0) {
            return e->kind;
        }
        e->u.layer.cls = strcmp(f[2], "-") == 0 ? -1 : (int)cls;
        none_dash(e->u.layer.text);
        e->kind = PPC_EVT_LAYER;
    } else if (strcmp(f[0], "field") == 0) {
        uint32_t off = 0;

        if (n != 7 || u32(f[1], &e->u.field.layer) != 0 ||
            copy(e->u.field.name, sizeof(e->u.field.name), f[2]) != 0 ||
            copy(e->u.field.text, sizeof(e->u.field.text), f[3]) != 0 ||
            (strcmp(f[4], "-") != 0 && (u32(f[4], &off) != 0 || off > 65535u)) || u32(f[5], &e->u.field.len) != 0 ||
            e->u.field.len > 65535u || copy(e->u.field.filter, sizeof(e->u.field.filter), f[6]) != 0) {
            return e->kind;
        }
        e->u.field.off = strcmp(f[4], "-") == 0 ? -1 : (int32_t)off;
        if (e->u.field.off < 0) {
            e->u.field.len = 0;
        }
        none_dash(e->u.field.filter);
        e->kind = PPC_EVT_FIELD;
    } else if (strcmp(f[0], "hex") == 0) {
        if (n != 4 || u32(f[1], &e->u.hex.off) != 0 || copy(e->u.hex.hex, sizeof(e->u.hex.hex), f[2]) != 0 ||
            copy(e->u.hex.ascii, sizeof(e->u.hex.ascii), f[3]) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_HEX;
    } else if (strcmp(f[0], "pkt.end") == 0) {
        if (n != 2 || u32(f[1], &e->u.pkt.req) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_PKT_END;
    } else if (strcmp(f[0], "pinned") == 0) {
        uint32_t on;

        if (n != 4 || u32(f[1], &e->u.pinned.seq) != 0 || u32(f[2], &on) != 0 || on > 1 ||
            u32(f[3], &e->u.pinned.pins) != 0) {
            return e->kind;
        }
        e->u.pinned.on = (uint8_t)on;
        e->kind = PPC_EVT_PINNED;
    } else if (strcmp(f[0], "finding") == 0 || strcmp(f[0], "detail") == 0) {
        if (n != 3 || u32(f[1], &e->u.finding.layer) != 0 ||
            copy(e->u.finding.text, sizeof(e->u.finding.text), f[2]) != 0) {
            return e->kind;
        }
        e->kind = f[0][0] == 'f' ? PPC_EVT_FINDING : PPC_EVT_DETAIL;
    } else if (strcmp(f[0], "diag") == 0) {
        struct ppc_diag *d = &e->u.diag;
        uint64_t v64;
        int k = 1;

        if (n != 1 + PPC_DIAG_FIELDS) {
            return e->kind;
        }
        /* Each figure parsed as 64 bits, then held to its field's width:
         * a 32-bit field given more is refused. */
#define DIAG_IN(name)                                                                                                  \
    if (u64(f[k++], &v64) != 0 || (sizeof(d->name) == 4 && v64 > 0xffffffffull)) {                                   \
        return e->kind;                                                                                                \
    }                                                                                                                  \
    d->name = (__typeof__(d->name))v64;
        DIAG_LIST(DIAG_IN)
#undef DIAG_IN
        e->kind = PPC_EVT_DIAG;
    } else if (strcmp(f[0], "medium") == 0) {
        if (n != 3) {
            return e->kind;
        }
        if (strcmp(f[1], "eth") == 0 && strcmp(f[2], "-") == 0) {
            e->u.medium.air = 0;
        } else if (strcmp(f[1], "air") == 0 && strcmp(f[2], "-") == 0) {
            e->u.medium.air = 1; /* a replayed radiotap file: no plan */
        } else if (strcmp(f[1], "air") == 0 && ppc_air_plan_parse(f[2], &e->u.medium.plan) == 0) {
            e->u.medium.air = 1;
        } else {
            return e->kind;
        }
        e->kind = PPC_EVT_MEDIUM;
    } else if (strcmp(f[0], "air") == 0) {
        struct ppc_air_totals *t = &e->u.air;
        uint64_t v64;
        int k = 1;

        if (n != 1 + PPC_AIR_FIELDS) {
            return e->kind;
        }
#define AIR_IN(name)                                                                                                   \
    if (u64(f[k++], &v64) != 0 || (sizeof(t->name) == 4 && v64 > 0xffffffffull)) {                                   \
        return e->kind;                                                                                                \
    }                                                                                                                  \
    t->name = (__typeof__(t->name))v64;
        AIR_LIST(AIR_IN)
#undef AIR_IN
        e->kind = PPC_EVT_AIR;
    } else if (strcmp(f[0], "air.begin") == 0) {
        struct ppc_evt_air_head *h = &e->u.air_head;

        if (n != 6 || u32(f[1], &h->req) != 0 || u32(f[2], &h->bss) != 0 || u32(f[3], &h->sta) != 0 ||
            u32(f[4], &h->chans) != 0 || u32(f[5], &h->facts) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_AIR_BEGIN;
    } else if (strcmp(f[0], "air.end") == 0) {
        if (n != 2 || u32(f[1], &e->u.air_head.req) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_AIR_END;
    } else if (strcmp(f[0], "air.bss") == 0) {
        struct ppc_evt_air_bss *b = &e->u.air_bss;
        uint32_t sec;
        uint32_t flags;
        uint32_t said;
        int32_t r1;
        int32_t r2;

        if (n != 19) {
            return e->kind;
        }
        none_dash(f[18]);
        if (!f[1][0] || !addr_ok(f[1], PPC_MAC_TEXT, 1) || u32(f[2], &b->freq) != 0 || u32(f[3], &b->chan) != 0 ||
            u32(f[4], &sec) != 0 || sec > 15 || i32(f[5], &r1) != 0 || i32(f[6], &r2) != 0 || r1 < -128 || r1 > 127 ||
            r2 < -128 || r2 > 127 || u32(f[7], &b->beacons) != 0 || u32(f[8], &b->frames) != 0 ||
            u32(f[9], &b->stations) != 0 || u32(f[10], &b->leaves) != 0 || u64(f[11], &b->first_us) != 0 ||
            u64(f[12], &b->last_us) != 0 || u32(f[13], &b->heard) != 0 || u32(f[14], &b->due) != 0 ||
            load_in(f[15], &b->load) != 0 || u32(f[16], &said) != 0 || said > 0xffffu || u32(f[17], &flags) != 0 ||
            (flags & ~PPC_AB_ALL) || copy(b->ssid, sizeof(b->ssid), f[18]) != 0) {
            return e->kind;
        }
        copy(b->bssid, sizeof(b->bssid), f[1]);
        b->sec = (uint8_t)sec;
        b->load_sta = (uint16_t)said;
        b->rssi = (int8_t)r1;
        b->rssi_max = (int8_t)r2;
        b->flags = (uint8_t)flags;
        ppc_sanitize(b->ssid);
        e->kind = PPC_EVT_AIR_BSS;
    } else if (strcmp(f[0], "air.sta") == 0) {
        struct ppc_evt_air_sta *st = &e->u.air_sta;
        uint32_t flags;
        int32_t r1;

        if (n != 13) {
            return e->kind;
        }
        none_dash(f[2]);
        if (!f[1][0] || !addr_ok(f[1], PPC_MAC_TEXT, 1) || !addr_ok(f[2], PPC_MAC_TEXT, 1) ||
            u32(f[3], &st->freq) != 0 || i32(f[4], &r1) != 0 || r1 < -128 || r1 > 127 || u32(f[5], &st->frames) != 0 ||
            u64(f[6], &st->bytes) != 0 || u32(f[7], &st->probes) != 0 || u32(f[8], &st->joins) != 0 ||
            u32(f[9], &st->leaves) != 0 || u64(f[10], &st->first_us) != 0 || u64(f[11], &st->last_us) != 0 ||
            u32(f[12], &flags) != 0 || (flags & ~PPC_AS_ALL)) {
            return e->kind;
        }
        copy(st->mac, sizeof(st->mac), f[1]);
        copy(st->bssid, sizeof(st->bssid), f[2]);
        st->rssi = (int8_t)r1;
        st->flags = (uint8_t)flags;
        e->kind = PPC_EVT_AIR_STA;
    } else if (strcmp(f[0], "air.ch") == 0) {
        struct ppc_evt_air_ch *ch = &e->u.air_ch;
        int32_t r1;

        if (n != 14 || u32(f[1], &ch->freq) != 0 || u32(f[2], &ch->chan) != 0 || u32(f[3], &ch->frames) != 0 ||
            u64(f[4], &ch->bytes) != 0 || u32(f[5], &ch->beacons) != 0 || u32(f[6], &ch->mgmt) != 0 ||
            u32(f[7], &ch->data) != 0 || u64(f[8], &ch->airtime_us) != 0 || u64(f[9], &ch->dwell_ms) != 0 ||
            i32(f[10], &r1) != 0 || r1 < -128 || r1 > 127 || u32(f[11], &ch->retries) != 0 ||
            load_in(f[12], &ch->says) != 0 || u32(f[13], &ch->said_by) != 0) {
            return e->kind;
        }
        ch->rssi_max = (int8_t)r1;
        e->kind = PPC_EVT_AIR_CH;
    } else if (strcmp(f[0], "air.fact") == 0) {
        struct ppc_evt_air_fact *x = &e->u.air_fact;
        uint32_t kind;
        uint32_t from;
        uint32_t to;

        if (n != 10) {
            return e->kind;
        }
        none_dash(f[5]);
        if (u32(f[1], &kind) != 0 || !kind || kind >= PPC_AIR_FACT_KINDS || u32(f[2], &from) != 0 || from > 255 ||
            u32(f[3], &to) != 0 || to > 255 || !f[4][0] || !addr_ok(f[4], PPC_MAC_TEXT, 1) ||
            !addr_ok(f[5], PPC_MAC_TEXT, 1) || u32(f[6], &x->seq) != 0 || u32(f[7], &x->count) != 0 ||
            u64(f[8], &x->first_us) != 0 || u64(f[9], &x->last_us) != 0) {
            return e->kind;
        }
        copy(x->bssid, sizeof(x->bssid), f[4]);
        copy(x->other, sizeof(x->other), f[5]);
        x->kind = (uint8_t)kind;
        x->from = (uint8_t)from;
        x->to = (uint8_t)to;
        e->kind = PPC_EVT_AIR_FACT;
    } else if (strcmp(f[0], "net") == 0) {
        struct ppc_net_totals *t = &e->u.net;
        int k = 1;

        if (n != 1 + PPC_NET_FIELDS) {
            return e->kind;
        }
#define NET_IN(name)                                                                                                   \
    if (u32(f[k++], &t->name) != 0) {                                                                                  \
        return e->kind;                                                                                                \
    }
        NET_LIST(NET_IN)
#undef NET_IN
        e->kind = PPC_EVT_NET;
    } else if (strcmp(f[0], "net.begin") == 0 || strcmp(f[0], "net.end") == 0) {
        if (n != 2 || u32(f[1], &e->u.net_req) != 0) {
            return e->kind;
        }
        e->kind = f[0][4] == 'b' ? PPC_EVT_NET_BEGIN : PPC_EVT_NET_END;
    } else if (strcmp(f[0], "net.host") == 0) {
        struct ppc_evt_net_host *h = &e->u.net_host;
        uint32_t flags;

        if (n != 9) {
            return e->kind;
        }
        none_dash(f[2]);
        none_dash(f[6]);
        none_dash(f[7]);
        none_dash(f[8]);
        if (!addr_ok(f[7], PPC_ADDR_TEXT, 1) || !addr_ok(f[8], PPC_ADDR_TEXT, 1) || !f[1][0] || !addr_ok(f[1], PPC_MAC_TEXT, 1) || !addr_ok(f[2], PPC_IP_TEXT, 0) || u32(f[3], &flags) != 0 ||
            flags > PPC_NH_ALL || u32(f[4], &h->pkts) != 0 || u64(f[5], &h->bytes) != 0 ||
            copy(h->name, sizeof(h->name), f[6]) != 0) {
            return e->kind;
        }
        copy(h->mac, sizeof(h->mac), f[1]);
        copy(h->ip, sizeof(h->ip), f[2]);
        copy(h->ll6, sizeof(h->ll6), f[7]);
        copy(h->ip6, sizeof(h->ip6), f[8]);
        h->flags = (uint8_t)flags;
        ppc_sanitize(h->name);
        e->kind = PPC_EVT_NET_HOST;
    } else if (strcmp(f[0], "net.srv") == 0) {
        struct ppc_evt_net_srv *s = &e->u.net_srv;
        uint32_t relayed;

        if (n != 12) {
            return e->kind;
        }
        none_dash(f[2]);
        none_dash(f[9]);
        none_dash(f[10]);
        none_dash(f[11]);
        if (!f[1][0] || !addr_ok(f[1], PPC_IP_TEXT, 0) || !addr_ok(f[2], PPC_MAC_TEXT, 1) || u32(f[3], &relayed) != 0 ||
            relayed > 1 || u32(f[4], &s->offers) != 0 || u32(f[5], &s->acks) != 0 || u32(f[6], &s->naks) != 0 ||
            u32(f[7], &s->seq) != 0 || u32(f[8], &s->lease_s) != 0 || !addr_ok(f[9], PPC_IP_TEXT, 0) ||
            !addr_ok(f[10], PPC_IP_TEXT, 0) || !addr_ok(f[11], PPC_IP_TEXT, 0)) {
            return e->kind;
        }
        copy(s->ip, sizeof(s->ip), f[1]);
        copy(s->mac, sizeof(s->mac), f[2]);
        s->relayed = (uint8_t)relayed;
        copy(s->router, sizeof(s->router), f[9]);
        copy(s->dns, sizeof(s->dns), f[10]);
        copy(s->mask, sizeof(s->mask), f[11]);
        e->kind = PPC_EVT_NET_SRV;
    } else if (strcmp(f[0], "net.lease") == 0) {
        struct ppc_evt_net_lease *l = &e->u.net_lease;

        if (n != 8) {
            return e->kind;
        }
        none_dash(f[2]);
        none_dash(f[3]);
        none_dash(f[7]);
        if (!f[1][0] || !addr_ok(f[1], PPC_IP_TEXT, 0) || !addr_ok(f[2], PPC_MAC_TEXT, 1) ||
            !addr_ok(f[3], PPC_IP_TEXT, 0) || u32(f[4], &l->lease_s) != 0 || u64(f[5], &l->rel_us) != 0 ||
            u32(f[6], &l->seq) != 0 || copy(l->name, sizeof(l->name), f[7]) != 0) {
            return e->kind;
        }
        copy(l->ip, sizeof(l->ip), f[1]);
        copy(l->mac, sizeof(l->mac), f[2]);
        copy(l->server, sizeof(l->server), f[3]);
        ppc_sanitize(l->name);
        e->kind = PPC_EVT_NET_LEASE;
    } else if (strcmp(f[0], "net.evt") == 0) {
        struct ppc_evt_net_event *v = &e->u.net_evt;
        uint32_t kind;
        uint32_t sev;

        if (n != 11) {
            return e->kind;
        }
        for (i = 7; i <= 10; i++) {
            none_dash(f[i]);
        }
        if (u32(f[1], &kind) != 0 || kind == PPC_NK_NONE || kind >= PPC_NK_COUNT || u32(f[2], &sev) != 0 ||
            sev > PPC_NS_WARN || u32(f[3], &v->count) != 0 || u32(f[4], &v->seq) != 0 || u64(f[5], &v->first_us) != 0 ||
            u64(f[6], &v->last_us) != 0 || !addr_ok(f[7], PPC_IP_TEXT, 0) || !addr_ok(f[8], PPC_MAC_TEXT, 1) ||
            !addr_ok(f[9], PPC_IP_TEXT, 0) || !addr_ok(f[10], PPC_MAC_TEXT, 1)) {
            return e->kind;
        }
        v->kind = (uint8_t)kind;
        v->sev = (uint8_t)sev;
        copy(v->ip, sizeof(v->ip), f[7]);
        copy(v->mac, sizeof(v->mac), f[8]);
        copy(v->ip2, sizeof(v->ip2), f[9]);
        copy(v->mac2, sizeof(v->mac2), f[10]);
        e->kind = PPC_EVT_NET_EVT;
    } else if (strcmp(f[0], "mark") == 0) {
        struct ppc_evt_mark *m = &e->u.mark;
        int st;

        if (n != 7) {
            return e->kind;
        }
        st = parse_state(f[4]);
        if (u32(f[1], &m->id) != 0 || !m->id || u32(f[2], &m->first) != 0 || !m->first || m->first > m->id ||
            u32(f[3], &m->at_ms) != 0 || st < 0 || u32(f[5], &m->seq) != 0 || u64(f[6], &m->wall_s) != 0) {
            return e->kind;
        }
        m->state = (uint8_t)st;
        e->kind = PPC_EVT_MARK;
    } else if (strcmp(f[0], "ev.begin") == 0) {
        struct ppc_evt_ev_head *h = &e->u.ev_head;
        unsigned long mask;
        char *end = NULL;
        int st;
        int cf;

        if (n != 15) {
            return e->kind;
        }
        st = parse_state(f[6]);
        cf = ppc_cfilter_parse(f[10]);
        mask = strtoul(f[11], &end, 16);
        if (u32(f[1], &h->req) != 0 || u32(f[2], &h->id) != 0 || !h->id || u32(f[3], &h->first) != 0 || !h->first ||
            u32(f[4], &h->last) != 0 || h->first > h->id || h->id > h->last || u32(f[5], &h->at_ms) != 0 || st < 0 ||
            u32(f[7], &h->seq) != 0 || u64(f[8], &h->wall_s) != 0 || u32(f[9], &h->now_ms) != 0 || cf < 0 ||
            !f[11][0] || f[11][0] == '-' || f[11][0] == '+' || !end || *end || (mask & ~(unsigned long)PPC_EV_CLASSES)) {
            return e->kind;
        }
        /* The counters at the mark: read ("0 - -"), not read and told later
         * ("<lost> <from> <to>", to after from), or not known ("- <from> -"). */
        if (strcmp(f[12], "0") == 0 && strcmp(f[13], "-") == 0 && strcmp(f[14], "-") == 0) {
            h->edge = PPC_EV_EDGE_NONE;
        } else if (strcmp(f[12], "-") == 0 && strcmp(f[14], "-") == 0 && u32(f[13], &h->edge_from_ms) == 0) {
            h->edge = PPC_EV_EDGE_UNKNOWN;
        } else if (u64(f[12], &h->edge_lost) == 0 && u32(f[13], &h->edge_from_ms) == 0 &&
                   u32(f[14], &h->edge_to_ms) == 0 && h->edge_to_ms > h->edge_from_ms) {
            h->edge = PPC_EV_EDGE_COUNTED;
        } else {
            return e->kind;
        }
        h->state = (uint8_t)st;
        h->cfilter = (uint8_t)cf;
        h->unanalyzed = (uint8_t)mask;
        e->kind = PPC_EVT_EV_BEGIN;
    } else if (strcmp(f[0], "ev.win") == 0) {
        struct ppc_evt_ev_win *w = &e->u.ev_win;
        uint32_t side;
        uint32_t flags;

        if (n != 10 + (PPC_EV_KINDS - 1) + 2) {
            return e->kind;
        }
        if (u32(f[1], &side) != 0 || side > 1 || u32(f[2], &flags) != 0 || (flags & ~PPC_EVW_ALL) ||
            u32(f[3], &w->span_ms) != 0 || w->span_ms > PPC_EV_WINDOW_MS || u32(f[4], &w->watched_s) != 0 ||
            u32(f[5], &w->held_s) != 0 || u32(f[6], &w->shed_s) != 0 || u64(f[7], &w->lost) != 0 ||
            u32(f[8], &w->kept) != 0 || w->kept > PPC_EV_KEEP || u32(f[9], &w->more) != 0) {
            return e->kind;
        }
        for (i = 1; i < PPC_EV_KINDS; i++) {
            if (u32(f[9 + i], &w->count[i]) != 0) {
                return e->kind;
            }
        }
        if (u64(f[9 + PPC_EV_KINDS], &w->lost_near) != 0) {
            return e->kind;
        }
        if (strcmp(f[10 + PPC_EV_KINDS], "-") != 0) {
            if (u32(f[10 + PPC_EV_KINDS], &w->unknown_from_ms) != 0) {
                return e->kind;
            }
            w->unknown = 1;
        }
        w->side = (uint8_t)side;
        w->flags = (uint8_t)flags;
        e->kind = PPC_EVT_EV_WIN;
    } else if (strcmp(f[0], "ev.obs") == 0) {
        struct ppc_evt_ev_obs *o = &e->u.ev_obs;
        uint32_t side;
        uint32_t kind;
        uint32_t flags;
        uint32_t alive;

        if (n != 12) {
            return e->kind;
        }
        for (i = 7; i <= 9; i++) {
            none_dash(f[i]);
        }
        if (u32(f[1], &side) != 0 || side > 1 || u32(f[2], &kind) != 0 || kind == PPC_EV_NONE || kind >= PPC_EV_KINDS ||
            u32(f[3], &flags) != 0 || (flags & ~PPC_EVF_ALL) || u32(f[4], &o->t_ms) != 0 || u32(f[5], &o->seq) != 0 ||
            !o->seq || u32(f[6], &alive) != 0 || alive > PPC_EV_WHOLE || !addr_ok(f[7], PPC_MAC_TEXT, 1) ||
            !addr_ok(f[8], PPC_IP_TEXT, 0) || !addr_ok(f[9], PPC_IP_TEXT, 0) || u32(f[10], &o->a) != 0 ||
            u32(f[11], &o->b) != 0) {
            return e->kind;
        }
        o->side = (uint8_t)side;
        o->kind = (uint8_t)kind;
        o->flags = (uint8_t)flags;
        o->alive = (uint8_t)alive;
        copy(o->mac, sizeof(o->mac), f[7]);
        copy(o->ip, sizeof(o->ip), f[8]);
        copy(o->ip2, sizeof(o->ip2), f[9]);
        e->kind = PPC_EVT_EV_OBS;
    } else if (strcmp(f[0], "ev.end") == 0) {
        if (n != 2 || u32(f[1], &e->u.ev_req) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_EV_END;
    } else if (strcmp(f[0], "in.begin") == 0) {
        struct ppc_evt_in_head *ih = &e->u.in_head;
        uint32_t pair = 0, fin = 0;

        if (n != 7 || u32(f[1], &ih->req) != 0 || u32(f[2], &ih->mark) != 0 || !ih->mark || u32(f[3], &pair) != 0 ||
            pair > 1u || u32(f[4], &ih->at_ms) != 0 || u32(f[5], &ih->now_ms) != 0 || u32(f[6], &fin) != 0 || fin > 1u) {
            return e->kind;
        }
        ih->pair = (uint8_t)pair;
        ih->final = (uint8_t)fin;
        e->kind = PPC_EVT_IN_BEGIN;
    } else if (strcmp(f[0], "in.vis") == 0) {
        struct ppc_evt_in_vis *v = &e->u.in_vis;
        uint32_t side = 0, known = 0;

        if (n != 14 || u32(f[1], &side) != 0 || side > 1u || u32(f[2], &v->from_ms) != 0 || u32(f[3], &v->to_ms) != 0 ||
            v->from_ms > v->to_ms || u32(f[4], &v->watched_s) != 0 || u32(f[5], &v->held_s) != 0 ||
            u32(f[6], &v->shed_s) != 0 || u32(f[7], &v->gap_s) != 0 || u32(f[8], &v->frames) != 0 ||
            u32(f[9], &v->lost_lo) != 0 || u32(f[10], &v->lost_hi) != 0 || u32(f[11], &known) != 0 || known > 1u ||
            u32(f[12], &v->own_in) != 0 || u32(f[13], &v->own_out) != 0) {
            return e->kind;
        }
        v->side = (uint8_t)side;
        v->loss_known = (uint8_t)known;
        e->kind = PPC_EVT_IN_VIS;
    } else if (strcmp(f[0], "in.cmp") == 0) {
        struct ppc_evt_in_cmp *m = &e->u.in_cmp;
        uint32_t v[5];
        unsigned i;

        if (n != 19) {
            return e->kind;
        }
        for (i = 0; i < 5; i++) {
            if (u32(f[1 + i], &v[i]) != 0) {
                return e->kind;
            }
        }
        if (v[0] >= PPC_IN_METRICS || v[1] > 5u || v[2] > 2u || v[3] > 11u || v[4] > 0x3fu) {
            return e->kind;
        }
        m->metric = (uint8_t)v[0];
        m->verdict = (uint8_t)v[1];
        m->quality = (uint8_t)v[2];
        m->reason = (uint8_t)v[3];
        m->notes = (uint8_t)v[4];
        if (u32(f[6], &m->n[0]) != 0 || u32(f[7], &m->n[1]) != 0 || u32(f[8], &m->k[0]) != 0 ||
            u32(f[9], &m->k[1]) != 0 || u32(f[10], &m->stat[0]) != 0 || u32(f[11], &m->stat[1]) != 0 ||
            u32(f[12], &m->und[0]) != 0 || u32(f[13], &m->und[1]) != 0 || u32(f[14], &m->p_e6) != 0 ||
            m->p_e6 > 1000000u) {
            return e->kind;
        }
        for (i = 0; i < PPC_IN_REF_MAX; i++) {
            const char *s = f[15 + i];
            char *colon;
            char tmp[24];
            uint32_t a = 0;

            m->ref[i] = 0;
            m->alive[i] = 0;
            if (strcmp(s, "-") == 0) {
                continue;
            }
            if (strlen(s) >= sizeof(tmp)) {
                return e->kind;
            }
            memcpy(tmp, s, strlen(s) + 1);
            colon = strchr(tmp, ':');
            if (!colon) {
                return e->kind;
            }
            *colon = '\0';
            if (u32(tmp, &m->ref[i]) != 0 || !m->ref[i] || u32(colon + 1, &a) != 0 || a > PPC_EV_WHOLE) {
                return e->kind;
            }
            m->alive[i] = (uint8_t)a;
        }
        e->kind = PPC_EVT_IN_CMP;
    } else if (strcmp(f[0], "in.end") == 0) {
        if (n != 2 || u32(f[1], &e->u.ev_req) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_IN_END;
    } else if (strcmp(f[0], "marks") == 0) {
        char *end = NULL;

        if (n != 6 || u32(f[1], &e->u.marks.req) != 0 || u32(f[2], &e->u.marks.view_id) != 0 ||
            u32(f[3], &e->u.marks.match) != 0 || u32(f[4], &e->u.marks.buckets) != 0 ||
            e->u.marks.buckets > PPC_MARK_BUCKETS || f[5][0] == '\0' || strlen(f[5]) > 16) {
            return e->kind;
        }
        e->u.marks.mask = strtoull(f[5], &end, 16);
        if (*end) {
            return e->kind;
        }
        e->kind = PPC_EVT_MARKS;
    } else if (strcmp(f[0], "saved") == 0) {
        unsigned ph;

        if (n != 6) {
            return e->kind;
        }
        for (ph = 0; ph < sizeof(save_words) / sizeof(save_words[0]); ph++) {
            if (strcmp(f[1], save_words[ph]) == 0) {
                break;
            }
        }
        if (ph >= sizeof(save_words) / sizeof(save_words[0]) || u32(f[2], &e->u.saved.packets) != 0 ||
            u32(f[3], &e->u.saved.total) != 0 || u64(f[4], &e->u.saved.bytes) != 0 ||
            copy(e->u.saved.name, sizeof(e->u.saved.name), f[5]) != 0) {
            return e->kind;
        }
        e->u.saved.phase = (uint8_t)ph;
        e->kind = PPC_EVT_SAVED;
    } else if (strcmp(f[0], "record") == 0) {
        if (n != 4) {
            return e->kind;
        }
        if (strcmp(f[1], "done") == 0) {
            e->u.saved.phase = PPC_SAVE_DONE;
        } else if (strcmp(f[1], "fail") == 0) {
            e->u.saved.phase = PPC_SAVE_FAIL;
        } else {
            return e->kind;
        }
        if (u64(f[2], &e->u.saved.bytes) != 0 || copy(e->u.saved.name, sizeof(e->u.saved.name), f[3]) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_RECORD;
    } else if (strcmp(f[0], "reopened") == 0) {
        struct ppc_evt_reopened *r = &e->u.reopened;
        uint32_t v = 0;
        uint32_t lk = 0;
        unsigned i;
        int found = -1;

        memset(r, 0, sizeof(*r));
        if (n != 17 || copy(r->name, sizeof(r->name), f[1]) != 0 || !ppc_save_name_ok(r->name)) {
            return e->kind;
        }
        for (i = 0; i < RR_WORDS; i++) {
            if (strcmp(f[2], rr_word[i]) == 0) {
                found = (int)i;
            }
        }
        if (found < 0 || u32(f[3], &v) != 0 || v > 255u) {
            return e->kind;
        }
        r->rec = (uint8_t)found;
        r->version = (uint8_t)v;
        r->keep = strcmp(f[4], "headers") == 0 ? PPC_KEEP_HEADERS : strcmp(f[4], "full") == 0 ? PPC_KEEP_FULL
                  : strcmp(f[4], "unknown") == 0                    ? PPC_REOPEN_KEEP_UNKNOWN
                                                                    : 0xfeu;
        if (r->keep == 0xfeu || (strcmp(f[5], "ethernet") != 0 && strcmp(f[5], "air") != 0)) {
            return e->kind;
        }
        r->air = strcmp(f[5], "air") == 0;
        if (u64(f[6], &r->frames_lost) != 0 || u32(f[7], &lk) != 0 || lk > 1u || u64(f[8], &r->counted_only) != 0 ||
            u64(f[9], &r->held) != 0 || u64(f[10], &r->records_expired) != 0 || u64(f[11], &r->bytes_expired) != 0 ||
            u32(f[12], &r->marks) != 0 || u64(f[13], &r->duration_ms) != 0) {
            return e->kind;
        }
        r->losses_known = (uint8_t)lk;
        if (strcmp(f[14], "-") != 0 && copy(r->started_utc, sizeof(r->started_utc), f[14]) != 0) {
            return e->kind;
        }
        found = -1;
        for (i = 0; i <= PPC_REASON_RECEIVER; i++) {
            if (strcmp(f[15], ppc_reason_name((enum ppc_reason)i)) == 0) {
                found = (int)i;
            }
        }
        if (found < 0) {
            return e->kind;
        }
        r->stopped_by = (uint8_t)found;
        if (strcmp(f[16], "-") != 0 && copy(r->iface, sizeof(r->iface), f[16]) != 0) {
            return e->kind;
        }
        e->kind = PPC_EVT_REOPENED;
    } else if (strcmp(f[0], "port") == 0 || strncmp(f[0], "port.", 5) == 0) {
        enum ppc_evt_kind k = port_parse(f, n, e);

        if (k == PPC_EVT_BAD || k == PPC_EVT_NONE) {
            memset(e, 0, sizeof(*e)); /* nothing half-filled is left behind */
        }
        e->kind = k;
    } else if (strcmp(f[0], "flow") == 0 || strncmp(f[0], "flow.", 5) == 0 || strncmp(f[0], "flows.", 6) == 0 ||
               strncmp(f[0], "talk.", 5) == 0 || strncmp(f[0], "svc.", 4) == 0) {
        enum ppc_evt_kind k = flow_evt_parse(f, n, e);

        if (k == PPC_EVT_BAD || k == PPC_EVT_NONE) {
            memset(e, 0, sizeof(*e)); /* nothing half-filled is left behind */
        }
        e->kind = k;
    } else if (strncmp(f[0], "vexpr.", 6) == 0 || strcmp(f[0], "xcount") == 0 || strncmp(f[0], "export.", 7) == 0) {
        enum ppc_evt_kind k = evidence_evt_parse(f, n, e); /* protocol 13 */

        if (k == PPC_EVT_BAD || k == PPC_EVT_NONE) {
            memset(e, 0, sizeof(*e));
        }
        e->kind = k;
    } else if (strcmp(f[0], "rec") == 0 || strncmp(f[0], "rec.", 4) == 0 || strncmp(f[0], "hist.", 5) == 0) {
        enum ppc_evt_kind k = rec_evt_parse(f, n, e); /* protocol 14 */

        if (k == PPC_EVT_BAD || k == PPC_EVT_NONE) {
            memset(e, 0, sizeof(*e));
        }
        e->kind = k;
    } else {
        e->kind = PPC_EVT_NONE;
    }
    return e->kind;
}

/* ---- FLOW (protocol 12; docs/apps/packetshark/FLOW.md) ----------------------------------- *
 *
 * Every figure in decimal; every line has exactly its fields, and a line
 * with one more or one less is refused (the convention of the lines before
 * PORT). Addresses are written as the engine writes them (dotted IPv4, IPv6
 * as inet_ntop() makes it) and taken back only when they read as an address
 * of the flow's family. A name is the one text from a packet FLOW sends:
 * printable ASCII, cut to PPC_FLOW_NAME, "-" when there is none. Enums go
 * as their numbers.
 *
 *   shell -> helper
 *     flows <req> <sort> <l4> <scope> <state> <service> <host|-> <offset> <count>
 *                                     count at most PPC_FLOW_WIRE_ROWS; host an
 *                                     IPv4 or IPv6 address at either end
 *     flow <req> <id>                 id 1 and up
 *     flowof <req> <seq>              seq 1 and up
 *     talkers <req> <sort>
 *     services <req>
 *     view <id> <sort> <classes> <host|-> <port> <pinned> <signals> <diag> <flow>
 *                                     the view's ninth word: a flow's id, 0 any
 *   helper -> shell
 *     flow <PPC_FLOW_FIELDS figures of struct ppc_flow_totals, in its order>
 *     flows.begin <req> <total> <offset> <now_us>
 *     flows.row <id> <l4> <ipv6> <flags> <service> <tcp> <a> <b> <a_port> <b_port>
 *               <name|-> <bytes_ab> <bytes_ba> <pkts_ab> <pkts_ba> <first_us>
 *               <last_us> <rate_bps> <retrans> <resets>
 *                                     struct ppc_evt_flow_row in its order
 *     flows.end <req>
 *     flow.detail <the twenty fields of flows.row> <first_seq> <last_seq> <syn_seq>
 *                 <synack_seq> <end_seq> <name_seq> <handshake_us> <peak_bps>
 *                 <active_s> <init_reason> <asked|-> <asked_seq>
 *     flow.series <id> <dir 0|1> <n> <b1,b2,...|->
 *                                     n bytes a second, oldest first; "-" for none
 *     flow.end <req>
 *     flow.of <req> <seq> <id|0>
 *     talk.begin <req> <total>
 *     talk.row <ip> <flags> <name|-> <bytes_out> <bytes_in> <pkts_out> <pkts_in>
 *              <flows> <peers> <rate_bps> <first_us> <last_us>
 *     talk.end <req>
 *     svc.begin <req> <total>
 *     svc.row <service> <bytes> <packets> <flows> <permille>
 *     svc.end <req>
 */

#define FLOW_LIST(X)                                                                                                   \
    X(flows) X(active) X(ended) X(tcp) X(udp) X(icmp) X(other) X(own) X(others) X(group) X(replaced) X(hosts)          \
    X(hosts_replaced) X(services) X(bytes) X(packets) X(rate_bps) X(rate_pps) X(peak_bps) X(fragments) X(non_ip)    \
    X(names) X(blinded) X(asked) X(not_asked)
#define FLOW_ONE(name) +1
_Static_assert((0 FLOW_LIST(FLOW_ONE)) == PPC_FLOW_FIELDS, "the flow line names every figure of struct ppc_flow_totals");
_Static_assert(sizeof(struct ppc_flow_totals) == PPC_FLOW_FIELDS * 8, "struct ppc_flow_totals: figures of 64 bits, no padding");
#undef FLOW_ONE

#define FF_ALL                                                                                                         \
    (PPC_FF_OWN | PPC_FF_GROUP | PPC_FF_INIT_SEEN | PPC_FF_ENDED | PPC_FF_PARTIAL | PPC_FF_TRACKED | PPC_FF_NAMED |    \
     PPC_FF_MIDSTREAM | PPC_FF_RETRANS | PPC_FF_RESET)
#define FTK_ALL (PPC_FTK_OWN | PPC_FTK_GROUP | PPC_FTK_NAMED)
#define FLOW_INIT_REASONS 3u /* 0 unknown .. 3 the ephemeral port */
#define ROW_FIELDS 20

/* An address as text: what inet_pton() reads, inside its field. v6 0
 * IPv4, 1 IPv6, -1 either. Returns 4, 16, or 0 when it is not one. */
static int flow_addr(const char *s, size_t max, int v6, uint8_t out[16])
{
    struct in_addr a4;
    struct in6_addr a6;

    if (!s || !s[0] || strnlen(s, max) >= max || !host_ok(s)) {
        return 0;
    }
    if (v6 <= 0 && inet_pton(AF_INET, s, &a4) == 1) {
        memcpy(out, &a4, 4);
        return 4;
    }
    if (v6 != 0 && inet_pton(AF_INET6, s, &a6) == 1) {
        memcpy(out, &a6, 16);
        return 16;
    }
    return 0;
}

static int row_ok(const struct ppc_evt_flow_row *r)
{
    uint8_t a[16];

    return r->id != 0 && r->ipv6 <= 1u && !(r->flags & ~FF_ALL) && r->service < PPC_SVC_COUNT && r->tcp < PPC_FT_COUNT &&
           flow_addr(r->a, sizeof(r->a), r->ipv6, a) && flow_addr(r->b, sizeof(r->b), r->ipv6, a);
}

/* The twenty fields of a row, without a word before them or a newline. */
static int row_fields(char *buf, size_t n, const struct ppc_evt_flow_row *r)
{
    char name[PPC_FLOW_NAME];
    int k;

    if (!row_ok(r)) {
        return -1;
    }
    port_text(name, sizeof(name), r->name, sizeof(r->name));
    k = snprintf(buf, n, "%u\t%u\t%u\t%u\t%u\t%u\t%s\t%s\t%u\t%u\t%s\t%llu\t%llu\t%u\t%u\t%llu\t%llu\t%u\t%u\t%u",
                 (unsigned)r->id, (unsigned)r->l4, (unsigned)r->ipv6, (unsigned)r->flags, (unsigned)r->service,
                 (unsigned)r->tcp, r->a, r->b, (unsigned)r->a_port, (unsigned)r->b_port, name,
                 (unsigned long long)r->bytes_ab, (unsigned long long)r->bytes_ba, (unsigned)r->pkts_ab,
                 (unsigned)r->pkts_ba, (unsigned long long)r->first_us, (unsigned long long)r->last_us,
                 (unsigned)r->rate_bps, (unsigned)r->retrans, (unsigned)r->resets);
    return k < 0 || (size_t)k >= n ? -1 : k;
}

/* The same fields from a line, f[0] the id. */
static int row_in(char **f, struct ppc_evt_flow_row *r)
{
    uint8_t a[16];
    uint32_t v;

    if (u32(f[0], &r->id) != 0 || !r->id || u8in(f[1], &r->l4, 255u) != 0 || u8in(f[2], &r->ipv6, 1u) != 0 ||
        u32(f[3], &v) != 0 || (v & ~FF_ALL) || u8in(f[4], &r->service, PPC_SVC_COUNT - 1u) != 0 ||
        u8in(f[5], &r->tcp, PPC_FT_COUNT - 1u) != 0 || !flow_addr(f[6], sizeof(r->a), r->ipv6, a) ||
        !flow_addr(f[7], sizeof(r->b), r->ipv6, a) || u16in(f[8], &r->a_port) != 0 || u16in(f[9], &r->b_port) != 0 ||
        port_text_in(r->name, sizeof(r->name), f[10]) != 0 || u64(f[11], &r->bytes_ab) != 0 ||
        u64(f[12], &r->bytes_ba) != 0 || u32(f[13], &r->pkts_ab) != 0 || u32(f[14], &r->pkts_ba) != 0 ||
        u64(f[15], &r->first_us) != 0 || u64(f[16], &r->last_us) != 0 || u32(f[17], &r->rate_bps) != 0 ||
        u32(f[18], &r->retrans) != 0 || u32(f[19], &r->resets) != 0) {
        return -1;
    }
    r->flags = (uint16_t)v;
    copy(r->a, sizeof(r->a), f[6]);
    copy(r->b, sizeof(r->b), f[7]);
    return 0;
}

/* A list's host as the line names it: "-" for none. */
static int flowq_host_text(const struct ppc_flow_query *q, char *buf, size_t n)
{
    if (q->host_len == 0) {
        snprintf(buf, n, "-");
        return 0;
    }
    if ((q->host_len == 4 && inet_ntop(AF_INET, q->host, buf, (socklen_t)n)) ||
        (q->host_len == 16 && inet_ntop(AF_INET6, q->host, buf, (socklen_t)n))) {
        return 0;
    }
    return -1;
}

int ppc_cmd_format_flows(char *buf, size_t n, uint32_t req, const struct ppc_flow_query *q)
{
    char host[PPC_ADDR_TEXT];

    if (!q || q->sort >= PPC_FS_COUNT || q->scope >= PPC_FSC_COUNT || q->state >= PPC_FST_COUNT ||
        q->service >= PPC_SVC_COUNT || q->count > PPC_FLOW_WIRE_ROWS || flowq_host_text(q, host, sizeof(host)) != 0) {
        return -1;
    }
    return fmt(buf, n, "flows\t%u\t%u\t%u\t%u\t%u\t%u\t%s\t%u\t%u", (unsigned)req, (unsigned)q->sort, (unsigned)q->l4,
               (unsigned)q->scope, (unsigned)q->state, (unsigned)q->service, host, (unsigned)q->offset,
               (unsigned)q->count);
}

int ppc_cmd_format_flow(char *buf, size_t n, uint32_t req, uint32_t id)
{
    if (id == 0) {
        return -1;
    }
    return fmt(buf, n, "flow\t%u\t%u", (unsigned)req, (unsigned)id);
}

int ppc_cmd_format_flowof(char *buf, size_t n, uint32_t req, uint32_t seq)
{
    if (seq == 0) {
        return -1;
    }
    return fmt(buf, n, "flowof\t%u\t%u", (unsigned)req, (unsigned)seq);
}

int ppc_cmd_format_talkers(char *buf, size_t n, uint32_t req, unsigned sort)
{
    if (sort >= PPC_FS_COUNT) {
        return -1;
    }
    return fmt(buf, n, "talkers\t%u\t%u", (unsigned)req, sort);
}

int ppc_cmd_format_services(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "services\t%u", (unsigned)req);
}

int ppc_cmd_format_view_flow(char *buf, size_t n, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                             uint16_t port, int pinned, uint8_t signals, uint8_t diag, uint32_t flow_id)
{
    if (flow_id == 0) {
        /* no flow: the line a protocol-11 helper read */
        return ppc_cmd_format_view_diag(buf, n, id, sort, classes, host, port, pinned, signals, diag);
    }
    if (sort >= sizeof(sort_words) / sizeof(sort_words[0]) || (host && *host && !host_ok(host)) ||
        signals > PPC_SIG_FINDINGS_ALL || diag >= PPC_DIAG_COUNT) {
        return -1;
    }
    return fmt(buf, n, "view\t%u\t%s\t%x\t%s\t%u\t%d\t%x\t%u\t%u", (unsigned)id, sort_words[sort], (unsigned)classes,
               host && *host ? host : "-", (unsigned)port, pinned ? 1 : 0, (unsigned)signals, (unsigned)diag,
               (unsigned)flow_id);
}

static enum ppc_cmd_kind flow_cmd_parse(char **f, int n, struct ppc_cmd *c)
{
    struct ppc_flow_query *q = &c->flowq;

    if (strcmp(f[0], "flows") == 0) {
        if (n != 10 || u32(f[1], &c->req) != 0 || u8in(f[2], &q->sort, PPC_FS_COUNT - 1u) != 0 ||
            u8in(f[3], &q->l4, 255u) != 0 || u8in(f[4], &q->scope, PPC_FSC_COUNT - 1u) != 0 ||
            u8in(f[5], &q->state, PPC_FST_COUNT - 1u) != 0 || u8in(f[6], &q->service, PPC_SVC_COUNT - 1u) != 0 ||
            u32(f[8], &q->offset) != 0 || u32(f[9], &q->count) != 0 || q->count > PPC_FLOW_WIRE_ROWS) {
            return PPC_CMD_BAD;
        }
        if (strcmp(f[7], "-") != 0) {
            int len = flow_addr(f[7], PPC_ADDR_TEXT, -1, q->host);

            if (!len) {
                return PPC_CMD_BAD;
            }
            q->host_len = (uint8_t)len;
        }
        return PPC_CMD_FLOWS;
    }
    if (strcmp(f[0], "flow") == 0) {
        if (n != 3 || u32(f[1], &c->req) != 0 || u32(f[2], &c->flow_id) != 0 || c->flow_id == 0) {
            return PPC_CMD_BAD;
        }
        return PPC_CMD_FLOW;
    }
    if (strcmp(f[0], "flowof") == 0) {
        if (n != 3 || u32(f[1], &c->req) != 0 || u32(f[2], &c->seq) != 0 || c->seq == 0) {
            return PPC_CMD_BAD;
        }
        return PPC_CMD_FLOWOF;
    }
    if (strcmp(f[0], "talkers") == 0) {
        if (n != 3 || u32(f[1], &c->req) != 0 || u8in(f[2], &q->sort, PPC_FS_COUNT - 1u) != 0) {
            return PPC_CMD_BAD;
        }
        return PPC_CMD_TALKERS;
    }
    if (n != 2 || u32(f[1], &c->req) != 0) { /* services */
        return PPC_CMD_BAD;
    }
    return PPC_CMD_SERVICES;
}

int ppc_evt_format_flow_totals(char *buf, size_t n, const struct ppc_flow_totals *t)
{
    size_t o;
    int k;

    if (!buf || n < 8) {
        return -1;
    }
    memcpy(buf, "flow", 4);
    o = 4;
#define FLOW_OUT(name)                                                                                                 \
    k = snprintf(buf + o, n - o, "\t%llu", (unsigned long long)t->name);                                              \
    if (k < 0 || (size_t)k >= n - o) {                                                                                 \
        buf[0] = '\0';                                                                                                 \
        return -1;                                                                                                     \
    }                                                                                                                  \
    o += (size_t)k;
    FLOW_LIST(FLOW_OUT)
#undef FLOW_OUT
    if (o + 2 > n || o + 1 >= PPC_LINE_MAX) {
        buf[0] = '\0';
        return -1;
    }
    buf[o++] = '\n';
    buf[o] = '\0';
    return (int)o;
}

int ppc_evt_format_flows_begin(char *buf, size_t n, const struct ppc_evt_flows_head *h)
{
    return fmt(buf, n, "flows.begin\t%u\t%u\t%u\t%llu\n", (unsigned)h->req, (unsigned)h->total, (unsigned)h->offset,
               (unsigned long long)h->now_us);
}

int ppc_evt_format_flows_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "flows.end\t%u\n", (unsigned)req);
}

int ppc_evt_format_flows_row(char *buf, size_t n, const struct ppc_evt_flow_row *r)
{
    char f[PPC_LINE_MAX];

    if (row_fields(f, sizeof(f), r) < 0) {
        return -1;
    }
    return fmt(buf, n, "flows.row\t%s\n", f);
}

int ppc_evt_format_flow_detail(char *buf, size_t n, const struct ppc_evt_flow_detail *d)
{
    char f[PPC_LINE_MAX];
    char asked[PPC_FLOW_ASK_NAME];

    if (d->init_reason > FLOW_INIT_REASONS || row_fields(f, sizeof(f), &d->row) < 0) {
        return -1;
    }
    port_text(asked, sizeof(asked), d->asked, sizeof(d->asked));
    return fmt(buf, n, "flow.detail\t%s\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%s\t%u\n", f, (unsigned)d->first_seq,
               (unsigned)d->last_seq, (unsigned)d->syn_seq, (unsigned)d->synack_seq, (unsigned)d->end_seq,
               (unsigned)d->name_seq, (unsigned)d->handshake_us, (unsigned)d->peak_bps, (unsigned)d->active_s,
               (unsigned)d->init_reason, asked, (unsigned)d->asked_seq);
}

int ppc_evt_format_flow_series(char *buf, size_t n, const struct ppc_evt_flow_series *x)
{
    char v[PPC_FLOW_SERIES_N * 11u + 2u];
    size_t o = 0;
    unsigned i;

    if (!x->id || x->dir > 1u || x->n > PPC_FLOW_SERIES_N) {
        return -1;
    }
    if (x->n == 0) {
        snprintf(v, sizeof(v), "-");
    }
    for (i = 0; i < x->n; i++) {
        int k = snprintf(v + o, sizeof(v) - o, "%s%u", i ? "," : "", (unsigned)x->bytes[i]);

        if (k < 0 || (size_t)k >= sizeof(v) - o) {
            return -1;
        }
        o += (size_t)k;
    }
    return fmt(buf, n, "flow.series\t%u\t%u\t%u\t%s\n", (unsigned)x->id, (unsigned)x->dir, (unsigned)x->n, v);
}

int ppc_evt_format_flow_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "flow.end\t%u\n", (unsigned)req);
}

int ppc_evt_format_flow_of(char *buf, size_t n, const struct ppc_evt_flow_of *o)
{
    if (!o->seq) {
        return -1;
    }
    return fmt(buf, n, "flow.of\t%u\t%u\t%u\n", (unsigned)o->req, (unsigned)o->seq, (unsigned)o->id);
}

int ppc_evt_format_talk_begin(char *buf, size_t n, const struct ppc_evt_flows_head *h)
{
    return fmt(buf, n, "talk.begin\t%u\t%u\n", (unsigned)h->req, (unsigned)h->total);
}

int ppc_evt_format_talk_row(char *buf, size_t n, const struct ppc_evt_flow_talker *t)
{
    char name[PPC_FLOW_NAME];
    uint8_t a[16];

    if (!flow_addr(t->ip, sizeof(t->ip), -1, a) || (t->flags & ~FTK_ALL)) {
        return -1;
    }
    port_text(name, sizeof(name), t->name, sizeof(t->name));
    return fmt(buf, n, "talk.row\t%s\t%u\t%s\t%llu\t%llu\t%u\t%u\t%u\t%u\t%u\t%llu\t%llu\n", t->ip, (unsigned)t->flags,
               name, (unsigned long long)t->bytes_out, (unsigned long long)t->bytes_in, (unsigned)t->pkts_out,
               (unsigned)t->pkts_in, (unsigned)t->flows, (unsigned)t->peers, (unsigned)t->rate_bps,
               (unsigned long long)t->first_us, (unsigned long long)t->last_us);
}

int ppc_evt_format_talk_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "talk.end\t%u\n", (unsigned)req);
}

int ppc_evt_format_svc_begin(char *buf, size_t n, const struct ppc_evt_flows_head *h)
{
    return fmt(buf, n, "svc.begin\t%u\t%u\n", (unsigned)h->req, (unsigned)h->total);
}

int ppc_evt_format_svc_row(char *buf, size_t n, const struct ppc_evt_flow_svc *s)
{
    if (s->service >= PPC_SVC_COUNT || s->permille > 1000u) {
        return -1;
    }
    return fmt(buf, n, "svc.row\t%u\t%llu\t%u\t%u\t%u\n", (unsigned)s->service, (unsigned long long)s->bytes,
               (unsigned)s->packets, (unsigned)s->flows, (unsigned)s->permille);
}

int ppc_evt_format_svc_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "svc.end\t%u\n", (unsigned)req);
}

/* A series' figures: n numbers joined by commas, or "-" for none. */
static int series_in(char *s, struct ppc_evt_flow_series *x)
{
    unsigned i = 0;

    if (strcmp(s, "-") == 0) {
        return x->n == 0 ? 0 : -1;
    }
    for (;;) {
        char *comma = strchr(s, ',');

        if (comma) {
            *comma = '\0';
        }
        if (i >= x->n || u32(s, &x->bytes[i]) != 0) {
            return -1;
        }
        i++;
        if (!comma) {
            break;
        }
        s = comma + 1;
    }
    return i == x->n ? 0 : -1;
}

/* The FLOW lines, from f[0] "flow", "flow.*", "flows.*", "talk.*" or
 * "svc.*". Each has exactly its fields. An unknown word of these families
 * is not an event (NONE). */
static enum ppc_evt_kind flow_evt_parse(char **f, int n, struct ppc_evt *e)
{
    if (strcmp(f[0], "flow") == 0) {
        struct ppc_flow_totals *t = &e->u.flow_totals;
        int k = 1;

        if (n != 1 + PPC_FLOW_FIELDS) {
            return PPC_EVT_BAD;
        }
#define FLOW_IN(name)                                                                                                  \
    if (u64(f[k++], &t->name) != 0) {                                                                                  \
        return PPC_EVT_BAD;                                                                                            \
    }
        FLOW_LIST(FLOW_IN)
#undef FLOW_IN
        return PPC_EVT_FLOW_TOTALS;
    }
    if (strcmp(f[0], "flows.begin") == 0) {
        struct ppc_evt_flows_head *h = &e->u.flows_head;

        if (n != 5 || u32(f[1], &h->req) != 0 || u32(f[2], &h->total) != 0 || u32(f[3], &h->offset) != 0 ||
            u64(f[4], &h->now_us) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_FLOWS_BEGIN;
    }
    if (strcmp(f[0], "talk.begin") == 0 || strcmp(f[0], "svc.begin") == 0) {
        struct ppc_evt_flows_head *h = &e->u.flows_head;

        if (n != 3 || u32(f[1], &h->req) != 0 || u32(f[2], &h->total) != 0) {
            return PPC_EVT_BAD;
        }
        return f[0][0] == 't' ? PPC_EVT_TALK_BEGIN : PPC_EVT_SVC_BEGIN;
    }
    if (strcmp(f[0], "flows.end") == 0 || strcmp(f[0], "flow.end") == 0 || strcmp(f[0], "talk.end") == 0 ||
        strcmp(f[0], "svc.end") == 0) {
        if (n != 2 || u32(f[1], &e->u.flows_head.req) != 0) {
            return PPC_EVT_BAD;
        }
        if (f[0][0] == 't') {
            return PPC_EVT_TALK_END;
        }
        if (f[0][0] == 's') {
            return PPC_EVT_SVC_END;
        }
        return f[0][4] == 's' ? PPC_EVT_FLOWS_END : PPC_EVT_FLOW_END;
    }
    if (strcmp(f[0], "flows.row") == 0) {
        if (n != 1 + ROW_FIELDS || row_in(f + 1, &e->u.flow_row) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_FLOWS_ROW;
    }
    if (strcmp(f[0], "flow.detail") == 0) {
        struct ppc_evt_flow_detail *d = &e->u.flow_detail;
        char **x = f + 1 + ROW_FIELDS;

        if (n != 1 + ROW_FIELDS + 12 || row_in(f + 1, &d->row) != 0 || u32(x[0], &d->first_seq) != 0 ||
            u32(x[1], &d->last_seq) != 0 || u32(x[2], &d->syn_seq) != 0 || u32(x[3], &d->synack_seq) != 0 ||
            u32(x[4], &d->end_seq) != 0 || u32(x[5], &d->name_seq) != 0 || u32(x[6], &d->handshake_us) != 0 ||
            u32(x[7], &d->peak_bps) != 0 || u32(x[8], &d->active_s) != 0 ||
            u8in(x[9], &d->init_reason, FLOW_INIT_REASONS) != 0 || port_text_in(d->asked, sizeof(d->asked), x[10]) != 0 ||
            u32(x[11], &d->asked_seq) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_FLOW_DETAIL;
    }
    if (strcmp(f[0], "flow.series") == 0) {
        struct ppc_evt_flow_series *x = &e->u.flow_series;

        if (n != 5 || u32(f[1], &x->id) != 0 || !x->id || u8in(f[2], &x->dir, 1u) != 0 ||
            u8in(f[3], &x->n, PPC_FLOW_SERIES_N) != 0 || series_in(f[4], x) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_FLOW_SERIES;
    }
    if (strcmp(f[0], "flow.of") == 0) {
        struct ppc_evt_flow_of *o = &e->u.flow_of;

        if (n != 4 || u32(f[1], &o->req) != 0 || u32(f[2], &o->seq) != 0 || !o->seq || u32(f[3], &o->id) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_FLOW_OF;
    }
    if (strcmp(f[0], "talk.row") == 0) {
        struct ppc_evt_flow_talker *t = &e->u.flow_talker;
        uint8_t a[16];

        if (n != 13 || !flow_addr(f[1], sizeof(t->ip), -1, a) || u8in(f[2], &t->flags, FTK_ALL) != 0 ||
            (t->flags & ~FTK_ALL) || port_text_in(t->name, sizeof(t->name), f[3]) != 0 ||
            u64(f[4], &t->bytes_out) != 0 || u64(f[5], &t->bytes_in) != 0 || u32(f[6], &t->pkts_out) != 0 ||
            u32(f[7], &t->pkts_in) != 0 || u32(f[8], &t->flows) != 0 || u32(f[9], &t->peers) != 0 ||
            u32(f[10], &t->rate_bps) != 0 || u64(f[11], &t->first_us) != 0 || u64(f[12], &t->last_us) != 0) {
            return PPC_EVT_BAD;
        }
        copy(t->ip, sizeof(t->ip), f[1]);
        return PPC_EVT_TALK_ROW;
    }
    if (strcmp(f[0], "svc.row") == 0) {
        struct ppc_evt_flow_svc *s = &e->u.flow_svc;

        if (n != 6 || u8in(f[1], &s->service, PPC_SVC_COUNT - 1u) != 0 || u64(f[2], &s->bytes) != 0 ||
            u32(f[3], &s->packets) != 0 || u32(f[4], &s->flows) != 0 || u16in(f[5], &s->permille) != 0 ||
            s->permille > 1000u) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_SVC_ROW;
    }
    return PPC_EVT_NONE;
}

/* ---- EVIDENCE OUT (protocol 13; docs/apps/packetshark/EVIDENCE.md) ------------------------- *
 *
 * FLOW's conventions: figures in decimal, enums as their numbers (a sort as
 * the word `view` gives it), every line exactly its fields. A command's
 * expression is its last field and the rest of the line: printable ASCII
 * with spaces, never a tab or another control byte, at most
 * PPC_EXPR_LINE - 1 bytes, "-" for none. The helper compiles it
 * (ppc_expr.h); here it is only carried. `save [pcapng|pcap]` is SAVE's.
 *
 *   shell -> helper
 *     vexpr <view-id> <time|newest|len> <expr...|->
 *                                     the view's expression, ANDed with what
 *                                     `view` set; "-" clears it
 *     xcount <req> <scope> <format> <table> <id> <from_ms> <to_ms> <arg|-> <expr...|->
 *     export <req> <scope> <format> <table> <id> <from_ms> <to_ms> <arg|-> <expr...|->
 *                                     struct ppc_export_spec in its order; arg
 *                                     is letters, digits and . : _ - only
 *   helper -> shell
 *     vexpr.ok <view-id> <canonical|->
 *     vexpr.bad <view-id> <pos> <why>  pos the byte of the expression where it
 *                                     went wrong; why upper-case words
 *     xcount <req> <packets> <whole> <summary_only> <expired> <bytes>
 *                                     whole + summary_only = packets
 *     export.run <req> <done> <total>
 *     export.done <req> <done> <total> <bytes> <omitted> <name>
 *     export.fail <req> <code>        nospace io empty toolarge state badscope
 */

static const char *const export_scope_words[PPC_XS_COUNT] = { "ALL", "SHOWN", "FLOW", "DEVICE", "FINDING", "TIME",
                                                              "PINNED" };
static const char *const export_scope_names[PPC_XS_COUNT] = { "all", "shown", "flow", "device", "finding", "time",
                                                              "pinned" };
static const char *const export_format_words[PPC_XF_COUNT] = { "PCAPNG", "PCAP", "CSV", "REPORT" };
static const char *const export_table_words[PPC_XT_COUNT] = { "FLOWS", "TALKERS", "DEVICES", "FINDINGS", "PORT",
                                                              "SERVICES", "HISTORY", "EVENTS" };
static const char *const export_exts[] = { ".pcapng", ".pcap", ".csv", ".html" };
static const char *const export_fail_codes[] = { "nospace", "io",       "empty", "toolarge",
                                               "state",   "badscope", "view" };
#define EXPORT_FAIL_CODES (sizeof(export_fail_codes) / sizeof(export_fail_codes[0]))

const char *ppc_export_scope_word(unsigned scope)
{
    return scope < PPC_XS_COUNT ? export_scope_words[scope] : "?";
}

const char *ppc_export_format_word(unsigned format)
{
    return format < PPC_XF_COUNT ? export_format_words[format] : "?";
}

const char *ppc_export_table_word(unsigned table)
{
    return table < PPC_XT_COUNT ? export_table_words[table] : "?";
}

int ppc_export_name_ok(const char *name)
{
    size_t len = name ? strnlen(name, PPC_EXPORT_NAME) : 0;
    const char *dot;
    const char *dash = NULL;
    const char *p;
    size_t i;
    int ext = 0;

    if (len < 7 || len >= PPC_EXPORT_NAME || strncmp(name, "export-", 7) != 0 || !(dot = strrchr(name, '.'))) {
        return 0;
    }
    for (i = 0; i < sizeof(export_exts) / sizeof(export_exts[0]); i++) {
        ext |= strcmp(dot, export_exts[i]) == 0;
    }
    for (p = name + 7; p < dot; p++) {
        if (*p == '-') {
            dash = p;
        }
    }
    if (!ext || !dash || dash == name + 7) {
        return 0;
    }
    /* the stamp: digits and dashes, a digit at each end */
    for (p = name + 7; p < dash; p++) {
        if (!((*p >= '0' && *p <= '9') || *p == '-')) {
            return 0;
        }
    }
    if (name[7] < '0' || name[7] > '9' || dash[-1] < '0' || dash[-1] > '9') {
        return 0;
    }
    for (i = 0; i < PPC_XS_COUNT; i++) {
        size_t w = strlen(export_scope_names[i]);

        if ((size_t)(dot - dash - 1) == w && strncmp(dash + 1, export_scope_names[i], w) == 0) {
            return 1;
        }
    }
    return 0;
}

/* An expression as a command's last field: spaces at its ends dropped, "-"
 * for none. -1 when it cannot be sent: too long, a tab or another control
 * byte, anything not ASCII, or "-" itself. */
static int expr_field(char *out, size_t n, const char *expr)
{
    size_t b = 0;
    size_t e = expr ? strlen(expr) : 0;
    size_t i;

    if (e >= PPC_EXPR_LINE) {
        return -1;
    }
    while (b < e && expr[b] == ' ') {
        b++;
    }
    while (e > b && expr[e - 1] == ' ') {
        e--;
    }
    for (i = b; i < e; i++) {
        unsigned char c = (unsigned char)expr[i];

        if (c < 0x20 || c >= 0x7f) {
            return -1;
        }
    }
    if (e == b) {
        return snprintf(out, n, "-") == 1 ? 0 : -1;
    }
    if ((e - b == 1 && expr[b] == '-') || e - b >= n) {
        return -1;
    }
    memcpy(out, expr + b, e - b);
    out[e - b] = '\0';
    return 0;
}

/* An export's argument: an address, a MAC or a finding's spec. */
static int xarg_ok(const char *s)
{
    size_t len = strlen(s);
    size_t i;

    if (len == 0 || len >= PPC_HOST_TEXT) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        char c = s[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == ':' ||
              c == '_' || c == '-')) {
            return 0;
        }
    }
    return strcmp(s, "-") != 0;
}

/* Printable ASCII, at most n - 1 bytes (a field already split at tabs). */
static int printable_in(char *dst, size_t n, const char *src)
{
    size_t i;

    for (i = 0; src[i]; i++) {
        if ((unsigned char)src[i] < 0x20 || (unsigned char)src[i] >= 0x7f) {
            return -1;
        }
    }
    return copy(dst, n, src);
}

int ppc_cmd_format_vexpr(char *buf, size_t n, uint32_t view_id, unsigned sort, const char *expr)
{
    char x[PPC_EXPR_LINE];

    if (sort >= sizeof(sort_words) / sizeof(sort_words[0]) || expr_field(x, sizeof(x), expr) != 0) {
        return -1;
    }
    return fmt(buf, n, "vexpr\t%u\t%s\t%s", (unsigned)view_id, sort_words[sort], x);
}

static int format_xspec(char *buf, size_t n, const char *word, uint32_t req, const struct ppc_export_spec *xs)
{
    char x[PPC_EXPR_LINE];

    if (!xs || xs->scope >= PPC_XS_COUNT || xs->format >= PPC_XF_COUNT || xs->table >= PPC_XT_COUNT ||
        (xs->arg[0] && !xarg_ok(xs->arg)) || strnlen(xs->arg, sizeof(xs->arg)) >= sizeof(xs->arg) ||
        strnlen(xs->expr, sizeof(xs->expr)) >= sizeof(xs->expr) || expr_field(x, sizeof(x), xs->expr) != 0) {
        return -1;
    }
    return fmt(buf, n, "%s\t%u\t%u\t%u\t%u\t%u\t%llu\t%llu\t%s\t%s", word, (unsigned)req, (unsigned)xs->scope,
               (unsigned)xs->format, (unsigned)xs->table, (unsigned)xs->id, (unsigned long long)xs->from_ms,
               (unsigned long long)xs->to_ms, xs->arg[0] ? xs->arg : "-", x);
}

int ppc_cmd_format_xcount(char *buf, size_t n, uint32_t req, const struct ppc_export_spec *xs)
{
    return format_xspec(buf, n, "xcount", req, xs);
}

int ppc_cmd_format_export(char *buf, size_t n, uint32_t req, const struct ppc_export_spec *xs)
{
    return format_xspec(buf, n, "export", req, xs);
}

/* Whether a command line's first word is one whose last field is an
 * expression. */
static int evidence_cmd_word(const char *line)
{
    const char *p = line;
    size_t k = 0;

    while (*p == ' ' || *p == '\t') {
        p++;
    }
    while (p[k] && p[k] != ' ' && p[k] != '\t' && p[k] != '\n' && p[k] != '\r') {
        k++;
    }
    return (k == 5 && memcmp(p, "vexpr", 5) == 0) || (k == 6 && memcmp(p, "xcount", 6) == 0) ||
           (k == 6 && memcmp(p, "export", 6) == 0);
}

/* The command's words before its expression (separated by spaces or tabs,
 * as any command's), then the rest of the line as the expression: its
 * spaces kept inside, dropped at its end. */
static enum ppc_cmd_kind evidence_cmd_parse(const char *line, struct ppc_cmd *c)
{
    char buf[PPC_LINE_MAX];
    char *f[10];
    char *p = buf;
    char *rest;
    size_t len = strlen(line);
    int heads;
    int i;

    memset(c, 0, sizeof(*c));
    c->kind = PPC_CMD_BAD;
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        len--;
    }
    if (len >= sizeof(buf)) {
        return c->kind;
    }
    memcpy(buf, line, len);
    buf[len] = '\0';
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    heads = p[0] == 'v' ? 3 : 9;
    for (i = 0; i < heads; i++) {
        if (!*p) {
            return c->kind; /* a field short */
        }
        f[i] = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = '\0';
        }
        while (*p == ' ' || *p == '\t') {
            p++;
        }
    }
    rest = p;
    len = strlen(rest);
    while (len > 0 && rest[len - 1] == ' ') {
        rest[--len] = '\0';
    }
    if (len == 0 || len >= sizeof(c->expr)) {
        return c->kind; /* no expression field, or too long */
    }
    for (i = 0; rest[i]; i++) {
        if ((unsigned char)rest[i] < 0x20 || (unsigned char)rest[i] >= 0x7f) {
            return c->kind; /* a tab or another control byte inside it */
        }
    }
    if (strcmp(rest, "-") != 0) {
        memcpy(c->expr, rest, len + 1);
    }
    if (heads == 3) {
        int sort = sort_parse(f[2]);

        if (u32(f[1], &c->view_id) != 0 || sort < 0) {
            memset(c, 0, sizeof(*c));
            c->kind = PPC_CMD_BAD;
            return c->kind;
        }
        c->sort = (uint8_t)sort;
        c->kind = PPC_CMD_VEXPR;
        return c->kind;
    }
    {
        struct ppc_export_spec *xs = &c->xs;

        if (u32(f[1], &c->req) != 0 || u8in(f[2], &xs->scope, PPC_XS_COUNT - 1u) != 0 ||
            u8in(f[3], &xs->format, PPC_XF_COUNT - 1u) != 0 || u8in(f[4], &xs->table, PPC_XT_COUNT - 1u) != 0 ||
            u32(f[5], &xs->id) != 0 || u64(f[6], &xs->from_ms) != 0 || u64(f[7], &xs->to_ms) != 0 ||
            (strcmp(f[8], "-") != 0 && (!xarg_ok(f[8]) || copy(xs->arg, sizeof(xs->arg), f[8]) != 0))) {
            memset(c, 0, sizeof(*c));
            c->kind = PPC_CMD_BAD;
            return c->kind;
        }
        memcpy(xs->expr, c->expr, sizeof(xs->expr));
        memset(c->expr, 0, sizeof(c->expr));
        c->kind = f[0][1] == 'c' ? PPC_CMD_XCOUNT : PPC_CMD_EXPORT;
        return c->kind;
    }
}

int ppc_evt_format_vexpr(char *buf, size_t n, const struct ppc_evt_vexpr *v)
{
    char t[PPC_EXPR_LINE];
    size_t len = strnlen(v->text, sizeof(v->text));
    size_t i;

    if (len >= sizeof(v->text)) {
        return -1;
    }
    for (i = 0; i < len; i++) {
        if ((unsigned char)v->text[i] < 0x20 || (unsigned char)v->text[i] >= 0x7f) {
            return -1;
        }
    }
    if (v->ok) {
        if (strcmp(v->text, "-") == 0) {
            return -1;
        }
        return fmt(buf, n, "vexpr.ok\t%u\t%s\n", (unsigned)v->view_id, len ? v->text : "-");
    }
    if (len == 0 || v->pos >= PPC_EXPR_LINE) {
        return -1;
    }
    memcpy(t, v->text, len + 1);
    return fmt(buf, n, "vexpr.bad\t%u\t%u\t%s\n", (unsigned)v->view_id, (unsigned)v->pos, t);
}

int ppc_evt_format_xcount(char *buf, size_t n, const struct ppc_evt_xcount *x)
{
    if ((uint64_t)x->whole + x->summary_only != x->packets) {
        return -1;
    }
    return fmt(buf, n, "xcount\t%u\t%u\t%u\t%u\t%u\t%llu\n", (unsigned)x->req, (unsigned)x->packets, (unsigned)x->whole,
               (unsigned)x->summary_only, (unsigned)x->expired, (unsigned long long)x->bytes);
}

int ppc_evt_format_export(char *buf, size_t n, const struct ppc_evt_export *x)
{
    unsigned i;

    switch (x->phase) {
    case PPC_XP_RUN:
        if (x->done > x->total) {
            return -1;
        }
        return fmt(buf, n, "export.run\t%u\t%u\t%u\n", (unsigned)x->req, (unsigned)x->done, (unsigned)x->total);
    case PPC_XP_DONE:
        if (x->done > x->total || !ppc_export_name_ok(x->name)) {
            return -1;
        }
        return fmt(buf, n, "export.done\t%u\t%u\t%u\t%llu\t%u\t%s\n", (unsigned)x->req, (unsigned)x->done,
                   (unsigned)x->total, (unsigned long long)x->bytes, (unsigned)x->omitted, x->name);
    case PPC_XP_FAIL:
        for (i = 0; i < EXPORT_FAIL_CODES; i++) {
            if (strncmp(x->name, export_fail_codes[i], sizeof(x->name)) == 0) {
                return fmt(buf, n, "export.fail\t%u\t%s\n", (unsigned)x->req, export_fail_codes[i]);
            }
        }
        return -1;
    default:
        return -1;
    }
}

/* The EVIDENCE OUT lines: vexpr.ok, vexpr.bad, xcount, export.*. Each has
 * exactly its fields. An unknown word of these families is not an event. */
static enum ppc_evt_kind evidence_evt_parse(char **f, int n, struct ppc_evt *e)
{
    if (strcmp(f[0], "vexpr.ok") == 0 || strcmp(f[0], "vexpr.bad") == 0) {
        struct ppc_evt_vexpr *v = &e->u.vexpr;
        int ok = f[0][6] == 'o';

        if (n != (ok ? 3 : 4) || u32(f[1], &v->view_id) != 0) {
            return PPC_EVT_BAD;
        }
        v->ok = (uint8_t)ok;
        if (ok) {
            if (strcmp(f[2], "-") != 0 && (f[2][0] == '\0' || printable_in(v->text, sizeof(v->text), f[2]) != 0)) {
                return PPC_EVT_BAD;
            }
            return PPC_EVT_VEXPR;
        }
        if (u32(f[2], &v->pos) != 0 || v->pos >= PPC_EXPR_LINE || f[3][0] == '\0' ||
            printable_in(v->text, sizeof(v->text), f[3]) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_VEXPR;
    }
    if (strcmp(f[0], "xcount") == 0) {
        struct ppc_evt_xcount *x = &e->u.xcount;

        if (n != 7 || u32(f[1], &x->req) != 0 || u32(f[2], &x->packets) != 0 || u32(f[3], &x->whole) != 0 ||
            u32(f[4], &x->summary_only) != 0 || u32(f[5], &x->expired) != 0 || u64(f[6], &x->bytes) != 0 ||
            (uint64_t)x->whole + x->summary_only != x->packets) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_XCOUNT;
    }
    if (strcmp(f[0], "export.run") == 0) {
        struct ppc_evt_export *x = &e->u.export_;

        if (n != 4 || u32(f[1], &x->req) != 0 || u32(f[2], &x->done) != 0 || u32(f[3], &x->total) != 0 ||
            x->done > x->total) {
            return PPC_EVT_BAD;
        }
        x->phase = PPC_XP_RUN;
        return PPC_EVT_EXPORT;
    }
    if (strcmp(f[0], "export.done") == 0) {
        struct ppc_evt_export *x = &e->u.export_;

        if (n != 7 || u32(f[1], &x->req) != 0 || u32(f[2], &x->done) != 0 || u32(f[3], &x->total) != 0 ||
            x->done > x->total || u64(f[4], &x->bytes) != 0 || u32(f[5], &x->omitted) != 0 ||
            !ppc_export_name_ok(f[6]) || copy(x->name, sizeof(x->name), f[6]) != 0) {
            return PPC_EVT_BAD;
        }
        x->phase = PPC_XP_DONE;
        return PPC_EVT_EXPORT;
    }
    if (strcmp(f[0], "export.fail") == 0) {
        struct ppc_evt_export *x = &e->u.export_;
        unsigned i;

        if (n != 3 || u32(f[1], &x->req) != 0) {
            return PPC_EVT_BAD;
        }
        for (i = 0; i < EXPORT_FAIL_CODES; i++) {
            if (strcmp(f[2], export_fail_codes[i]) == 0) {
                copy(x->name, sizeof(x->name), f[2]);
                x->phase = PPC_XP_FAIL;
                return PPC_EVT_EXPORT;
            }
        }
        return PPC_EVT_BAD;
    }
    return PPC_EVT_NONE;
}

/* ---- RECORDER (protocol 14; docs/apps/packetshark/RECORDER.md) ------------------------------ */

static const char *const rec_full_words[PPC_REC_FULLS] = { "stop", "roll" };
static const char *const rec_phase_words[PPC_RECP_COUNT] = { "on", "ending", "done", "failed", "read" };
static const char *const rec_end_words[PPC_REC_ENDS] = { "none", "user", "limit", "budget", "nospace",     "io",
                                                         "link", "left", "helper", "source", "interrupted" };

static int word_in(const char *s, const char *const *w, unsigned n)
{
    unsigned i;

    for (i = 0; s && i < n; i++) {
        if (strcmp(s, w[i]) == 0) {
            return (int)i;
        }
    }
    return -1;
}

const char *ppc_rec_end_name(unsigned why)
{
    return why < PPC_REC_ENDS ? rec_end_words[why] : "none";
}

int ppc_rec_end_parse(const char *word)
{
    return word_in(word, rec_end_words, PPC_REC_ENDS);
}

int ppc_rec_name_ok(const char *name)
{
    size_t len = name ? strlen(name) : 0;
    size_t i;

    if (len < 11 || len >= PPC_REC_NAME || strncmp(name, "recording-", 10) != 0 || name[10] == '-' ||
        name[len - 1] == '-') {
        return 0;
    }
    for (i = 10; i < len; i++) {
        if (!((name[i] >= '0' && name[i] <= '9') || name[i] == '-')) {
            return 0;
        }
    }
    return 1;
}

const char *ppc_rec_seg_name(uint32_t n, char *buf, size_t len)
{
    if (n == 0 || n > 999999u || len < PPC_REC_SEG_NAME) {
        if (len) {
            buf[0] = '\0';
        }
        return buf;
    }
    snprintf(buf, len, "seg-%06u.pcapng", (unsigned)n);
    return buf;
}

uint32_t ppc_rec_seg_of(const char *name, int *part)
{
    char want[PPC_REC_SEG_NAME + 8];
    char seg[PPC_REC_SEG_NAME];
    const char *d;
    uint32_t n = 0;
    int dot = name && name[0] == '.';
    int i;

    if (part) {
        *part = 0;
    }
    if (!name || strncmp(name + dot, "seg-", 4) != 0) {
        return 0;
    }
    d = name + dot + 4;
    for (i = 0; i < 6; i++) {
        if (d[i] < '0' || d[i] > '9') {
            return 0;
        }
        n = n * 10u + (uint32_t)(d[i] - '0');
    }
    ppc_rec_seg_name(n, seg, sizeof(seg));
    snprintf(want, sizeof(want), dot ? ".%s.part" : "%s", seg);
    if (n == 0 || strcmp(want, name) != 0) {
        return 0;
    }
    if (part) {
        *part = dot;
    }
    return n;
}

int ppc_cmd_format_names(char *buf, size_t n)
{
    return fmt(buf, n, "names");
}

int ppc_cmd_format_start_rec(char *buf, size_t n, const char *iface, int promisc, enum ppc_cfilter cf, uint32_t limit_s,
                             uint32_t budget_mib, unsigned roll)
{
    if (!ppc_iface_ok(iface) || (unsigned)cf >= PPC_CFILTER_COUNT || limit_s < PPC_REC_LIMIT_MIN_S ||
        limit_s > PPC_REC_LIMIT_MAX_S || budget_mib < PPC_REC_BUDGET_MIN_MIB || budget_mib > PPC_REC_BUDGET_MAX_MIB ||
        roll >= PPC_REC_FULLS) {
        return -1;
    }
    return fmt(buf, n, "start\t%s\theaders\t%d\t%s\t%u\trec\t%u\t%s", iface, promisc ? 1 : 0, ppc_cfilter_id(cf), (unsigned)limit_s,
               (unsigned)budget_mib, rec_full_words[roll]);
}

/* start's nine words: the six every start has (parsed by the caller), then
 * rec, the budget and WHEN FULL. HEADERS only, always a duration
 * (ADR-016 amendment 10, rules 59 and 60); a mirror port's too (amendment 12,
 * rule 91). */
static int rec_start_parse(char **f, struct ppc_cmd *c)
{
    uint32_t limit;
    int roll = word_in(f[8], rec_full_words, PPC_REC_FULLS);

    if (strcmp(f[6], "rec") != 0 || strcmp(f[2], "headers") != 0 || u32(f[5], &limit) != 0 ||
        limit < PPC_REC_LIMIT_MIN_S || limit > PPC_REC_LIMIT_MAX_S || u32(f[7], &c->rec_budget_mib) != 0 ||
        c->rec_budget_mib < PPC_REC_BUDGET_MIN_MIB || c->rec_budget_mib > PPC_REC_BUDGET_MAX_MIB || roll < 0) {
        return -1;
    }
    c->rec = 1;
    c->rec_roll = (uint8_t)roll;
    return 0;
}

int ppc_cmd_format_hopen(char *buf, size_t n, const char *name)
{
    return ppc_rec_name_ok(name) ? fmt(buf, n, "hopen\t%s", name) : -1;
}

int ppc_cmd_format_hwindow(char *buf, size_t n, const char *name, uint32_t from_ms, uint32_t to_ms, uint32_t seq)
{
    if (!ppc_rec_name_ok(name) || to_ms <= from_ms) {
        return -1;
    }
    return fmt(buf, n, "hwindow\t%s\t%u\t%u\t%u", name, (unsigned)from_ms, (unsigned)to_ms, (unsigned)seq);
}

int ppc_cmd_format_hist(char *buf, size_t n, uint32_t req, uint32_t from_ms, uint32_t to_ms, uint32_t cols)
{
    if (to_ms <= from_ms || cols == 0 || cols > PPC_HIST_COLS) {
        return -1;
    }
    return fmt(buf, n, "hist\t%u\t%u\t%u\t%u", (unsigned)req, (unsigned)from_ms, (unsigned)to_ms, (unsigned)cols);
}

int ppc_cmd_format_hevents(char *buf, size_t n, uint32_t req, uint32_t from_ms, uint32_t to_ms, uint32_t skip)
{
    if (to_ms <= from_ms) {
        return -1;
    }
    return fmt(buf, n, "hevents\t%u\t%u\t%u\t%u", (unsigned)req, (unsigned)from_ms, (unsigned)to_ms, (unsigned)skip);
}

int ppc_cmd_format_hflows(char *buf, size_t n, uint32_t req, uint32_t from_ms, uint32_t to_ms)
{
    if (to_ms <= from_ms) {
        return -1;
    }
    return fmt(buf, n, "hflows\t%u\t%u\t%u", (unsigned)req, (unsigned)from_ms, (unsigned)to_ms);
}

/* hopen, hwindow, hist, hevents, hflows; PPC_CMD_NONE for another word. */
static enum ppc_cmd_kind rec_cmd_parse(char **f, int n, struct ppc_cmd *c)
{
    if (strcmp(f[0], "hopen") == 0) {
        return n == 2 && ppc_rec_name_ok(f[1]) && copy(c->rec_name, sizeof(c->rec_name), f[1]) == 0 ? PPC_CMD_HOPEN
                                                                                                      : PPC_CMD_BAD;
    }
    if (strcmp(f[0], "hwindow") == 0) {
        return n == 5 && ppc_rec_name_ok(f[1]) && copy(c->rec_name, sizeof(c->rec_name), f[1]) == 0 &&
                       u32(f[2], &c->h_from) == 0 && u32(f[3], &c->h_to) == 0 && c->h_to > c->h_from &&
                       u32(f[4], &c->seq) == 0
                   ? PPC_CMD_HWINDOW
                   : PPC_CMD_BAD;
    }
    if (strcmp(f[0], "hist") == 0 || strcmp(f[0], "hevents") == 0 || strcmp(f[0], "hflows") == 0) {
        int cols = f[0][1] == 'i';
        int evts = f[0][1] == 'e';

        if (n != (cols || evts ? 5 : 4) || u32(f[1], &c->req) != 0 || u32(f[2], &c->h_from) != 0 ||
            u32(f[3], &c->h_to) != 0 || c->h_to <= c->h_from ||
            (cols && (u32(f[4], &c->h_n) != 0 || c->h_n == 0 || c->h_n > PPC_HIST_COLS)) ||
            (evts && u32(f[4], &c->h_skip) != 0)) {
            return PPC_CMD_BAD;
        }
        return cols ? PPC_CMD_HIST : evts ? PPC_CMD_HEVENTS : PPC_CMD_HFLOWS;
    }
    return PPC_CMD_NONE;
}

int ppc_evt_format_rec(char *buf, size_t n, const struct ppc_evt_rec *r)
{
    if (r->phase >= PPC_RECP_COUNT || r->roll >= PPC_REC_FULLS || r->why >= PPC_REC_ENDS || !ppc_rec_name_ok(r->name) ||
        r->behind > 1000u) {
        return -1;
    }
    return fmt(buf, n,
               "rec\t%s\t%s\t%s\t%s\t%u\t%u\t%llu\t%llu\t%llu\t%llu\t%u\t%u\t%u\t%llu\t%llu\t%llu\t%u\t%u\n",
               rec_phase_words[r->phase], r->name, rec_full_words[r->roll], rec_end_words[r->why], (unsigned)r->elapsed_ms,
               (unsigned)r->limit_s, (unsigned long long)r->budget, (unsigned long long)r->bytes_kept,
               (unsigned long long)r->bytes_written, (unsigned long long)r->free_bytes, (unsigned)r->segs,
               (unsigned)r->segs_gone, (unsigned)r->segs_protected, (unsigned long long)r->packets_kept,
               (unsigned long long)r->packets_written, (unsigned long long)r->packets_unwritten, (unsigned)r->kept_from_ms,
               (unsigned)r->behind);
}

int ppc_evt_format_rec_info(char *buf, size_t n, const struct ppc_evt_rec_info *r)
{
    const char *iface = r->iface[0] && ppc_iface_ok(r->iface) ? r->iface : "-";

    if (r->cfilter >= PPC_CFILTER_COUNT || r->live > 1 || r->wireless > 1 || r->recovered > 1 || r->losses_known > 1) {
        return -1;
    }
    return fmt(buf, n, "rec.info\t%llu\t%u\t%s\t%s\t%u\t%u\t%u\t%u\t%llu\t%llu\t%llu\t%llu\t%u\t%u\t%u\t%u\t%u\t%u\n",
               (unsigned long long)r->start_wall_s, (unsigned)r->dur_ms, iface, ppc_cfilter_id((enum ppc_cfilter)r->cfilter),
               (unsigned)r->live, (unsigned)r->wireless, (unsigned)r->recovered, (unsigned)r->losses_known,
               (unsigned long long)r->seen, (unsigned long long)r->lost, (unsigned long long)r->shed,
               (unsigned long long)r->held, (unsigned)r->marks, (unsigned)r->events, (unsigned)r->events_lost,
               (unsigned)r->salvaged_packets, (unsigned)r->cut_bytes, (unsigned)r->missing);
}

int ppc_evt_format_rec_window(char *buf, size_t n, const struct ppc_evt_rec_window *w)
{
    if (w->to_ms < w->from_ms || w->cut > 1 || w->state >= PPC_HS_COUNT) {
        return -1;
    }
    return fmt(buf, n, "rec.window\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned)w->from_ms, (unsigned)w->to_ms,
               (unsigned)w->packets, (unsigned)w->files, (unsigned)w->seq, (unsigned)w->cut, (unsigned)w->state);
}

int ppc_evt_format_hist_begin(char *buf, size_t n, const struct ppc_evt_hist_head *h)
{
    if (h->to_ms < h->from_ms || h->cols > PPC_HIST_COLS) {
        return -1;
    }
    return fmt(buf, n, "hist.begin\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned)h->req, (unsigned)h->from_ms,
               (unsigned)h->to_ms, (unsigned)h->cols, (unsigned)h->dur_ms, (unsigned)h->bucket_ms);
}

int ppc_evt_format_hist_col(char *buf, size_t n, const struct ppc_evt_hist_col *c)
{
    char cls[PPC_CLASS_COUNT * 21 + 1];
    size_t o = 0;
    unsigned i;

    if (c->i >= PPC_HIST_COLS || c->state >= PPC_HS_COUNT) {
        return -1;
    }
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        o += (size_t)snprintf(cls + o, sizeof(cls) - o, "%s%llu", i ? "\t" : "", (unsigned long long)c->cls_bytes[i]);
    }
    return fmt(buf, n, "hist.col\t%u\t%u\t%u\t%llu\t%s\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", (unsigned)c->req,
               (unsigned)c->i, (unsigned)c->frames, (unsigned long long)c->bytes, cls, (unsigned)c->peak_bps,
               (unsigned)c->lost, (unsigned)c->unwritten, (unsigned)c->findings, (unsigned)c->events, (unsigned)c->marks,
               (unsigned)c->warns, (unsigned)c->state, (unsigned)c->flags);
}

int ppc_evt_format_hist_end(char *buf, size_t n, uint32_t req)
{
    return fmt(buf, n, "hist.end\t%u\n", (unsigned)req);
}

int ppc_evt_format_hist_evt(char *buf, size_t n, const struct ppc_evt_hist_evt *e)
{
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];

    if (e->what >= PPC_HW_COUNT || e->sev > PPC_NS_WARN || e->state >= PPC_HS_COUNT || !mac_ok(e->mac) || !mac_ok(e->mac2)) {
        return -1;
    }
    port_text(a, sizeof(a), e->a, sizeof(e->a));
    port_text(b, sizeof(b), e->b, sizeof(e->b));
    return fmt(buf, n, "hist.evt\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%lld\t%s\t%s\t%s\t%s\n",
               (unsigned)e->req, (unsigned)e->i, (unsigned)e->what, (unsigned)e->src, (unsigned)e->kind, (unsigned)e->sev,
               (unsigned)e->state, (unsigned)e->id, (unsigned)e->t_ms, (unsigned)e->first_ms, (unsigned)e->count,
               (unsigned)e->seq, (unsigned)e->seq2, (long long)e->value, a, b, dash(e->mac), dash(e->mac2));
}

int ppc_evt_format_hist_evts_end(char *buf, size_t n, uint32_t req, uint32_t total)
{
    return fmt(buf, n, "hist.evts.end\t%u\t%u\n", (unsigned)req, (unsigned)total);
}

/* A flow's end as its version says: never empty. */
static int hflow_addr(const char *s, unsigned v6)
{
    return s[0] && strlen(s) < PPC_ADDR_TEXT && (v6 ? addr6_ok(s) : addr_ok(s, PPC_ADDR_TEXT, 0));
}

int ppc_evt_format_hist_flow(char *buf, size_t n, const struct ppc_evt_hist_flow *f)
{
    if (f->ipv6 > 1 || f->service >= PPC_SVC_COUNT || !hflow_addr(f->a, f->ipv6) || !hflow_addr(f->b, f->ipv6)) {
        return -1;
    }
    return fmt(buf, n, "hist.flow\t%u\t%u\t%u\t%u\t%u\t%s\t%u\t%s\t%u\t%llu\t%llu\t%u\t%u\n", (unsigned)f->req,
               (unsigned)f->id, (unsigned)f->l4, (unsigned)f->ipv6, (unsigned)f->service, f->a, (unsigned)f->a_port, f->b,
               (unsigned)f->b_port, (unsigned long long)f->bytes_ab, (unsigned long long)f->bytes_ba, (unsigned)f->packets,
               (unsigned)f->minutes);
}

int ppc_evt_format_hist_flows_end(char *buf, size_t n, uint32_t req, uint32_t minutes)
{
    return fmt(buf, n, "hist.flows.end\t%u\t%u\n", (unsigned)req, (unsigned)minutes);
}

static int i64_in(const char *s, int64_t *out)
{
    uint64_t v;
    int neg = s[0] == '-';

    if (u64(s + neg, &v) != 0 || v > (uint64_t)INT64_MAX) {
        return -1;
    }
    *out = neg ? -(int64_t)v : (int64_t)v;
    return 0;
}

static int port_no(const char *s, uint16_t *out)
{
    uint32_t v;

    if (u32(s, &v) != 0 || v > 65535u) {
        return -1;
    }
    *out = (uint16_t)v;
    return 0;
}

/* The RECORDER lines. Each has exactly its fields. */
static enum ppc_evt_kind rec_evt_parse(char **f, int n, struct ppc_evt *e)
{
    if (strcmp(f[0], "rec") == 0) {
        struct ppc_evt_rec *r = &e->u.rec;
        int phase;
        int roll;
        int why;

        if (n != 19) {
            return PPC_EVT_BAD;
        }
        phase = word_in(f[1], rec_phase_words, PPC_RECP_COUNT);
        roll = word_in(f[3], rec_full_words, PPC_REC_FULLS);
        why = word_in(f[4], rec_end_words, PPC_REC_ENDS);
        if (phase < 0 || roll < 0 || why < 0 || !ppc_rec_name_ok(f[2]) || copy(r->name, sizeof(r->name), f[2]) != 0 ||
            u32(f[5], &r->elapsed_ms) != 0 || u32(f[6], &r->limit_s) != 0 || u64(f[7], &r->budget) != 0 ||
            u64(f[8], &r->bytes_kept) != 0 || u64(f[9], &r->bytes_written) != 0 || u64(f[10], &r->free_bytes) != 0 ||
            u32(f[11], &r->segs) != 0 || u32(f[12], &r->segs_gone) != 0 || u32(f[13], &r->segs_protected) != 0 ||
            u64(f[14], &r->packets_kept) != 0 || u64(f[15], &r->packets_written) != 0 ||
            u64(f[16], &r->packets_unwritten) != 0 || u32(f[17], &r->kept_from_ms) != 0 || u32(f[18], &r->behind) != 0 ||
            r->behind > 1000u) {
            return PPC_EVT_BAD;
        }
        r->phase = (uint8_t)phase;
        r->roll = (uint8_t)roll;
        r->why = (uint8_t)why;
        return PPC_EVT_REC;
    }
    if (strcmp(f[0], "rec.info") == 0) {
        struct ppc_evt_rec_info *r = &e->u.rec_info;
        int cf;

        if (n != 19) {
            return PPC_EVT_BAD;
        }
        cf = ppc_cfilter_parse(f[4]);
        if (cf < 0 || u64(f[1], &r->start_wall_s) != 0 || u32(f[2], &r->dur_ms) != 0 ||
            (strcmp(f[3], "-") != 0 && (!ppc_iface_ok(f[3]) || copy(r->iface, sizeof(r->iface), f[3]) != 0)) ||
            u8in(f[5], &r->live, 1) != 0 || u8in(f[6], &r->wireless, 1) != 0 || u8in(f[7], &r->recovered, 1) != 0 ||
            u8in(f[8], &r->losses_known, 1) != 0 || u64(f[9], &r->seen) != 0 || u64(f[10], &r->lost) != 0 ||
            u64(f[11], &r->shed) != 0 || u64(f[12], &r->held) != 0 || u32(f[13], &r->marks) != 0 ||
            u32(f[14], &r->events) != 0 || u32(f[15], &r->events_lost) != 0 || u32(f[16], &r->salvaged_packets) != 0 ||
            u32(f[17], &r->cut_bytes) != 0 || u32(f[18], &r->missing) != 0) {
            return PPC_EVT_BAD;
        }
        r->cfilter = (uint8_t)cf;
        return PPC_EVT_REC_INFO;
    }
    if (strcmp(f[0], "rec.window") == 0) {
        struct ppc_evt_rec_window *w = &e->u.rec_window;

        if (n != 8 || u32(f[1], &w->from_ms) != 0 || u32(f[2], &w->to_ms) != 0 || w->to_ms < w->from_ms ||
            u32(f[3], &w->packets) != 0 || u32(f[4], &w->files) != 0 || u32(f[5], &w->seq) != 0 ||
            u8in(f[6], &w->cut, 1) != 0 || u8in(f[7], &w->state, PPC_HS_COUNT - 1u) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_REC_WINDOW;
    }
    if (strcmp(f[0], "hist.begin") == 0) {
        struct ppc_evt_hist_head *h = &e->u.hist_head;

        if (n != 7 || u32(f[1], &h->req) != 0 || u32(f[2], &h->from_ms) != 0 || u32(f[3], &h->to_ms) != 0 ||
            h->to_ms < h->from_ms || u32(f[4], &h->cols) != 0 || h->cols > PPC_HIST_COLS || u32(f[5], &h->dur_ms) != 0 ||
            u32(f[6], &h->bucket_ms) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_HIST_BEGIN;
    }
    if (strcmp(f[0], "hist.col") == 0) {
        struct ppc_evt_hist_col *c = &e->u.hist_col;
        uint32_t *tail[5] = { &c->peak_bps, &c->lost, &c->unwritten, &c->findings, &c->events };
        unsigned i;

        if (n != 5 + PPC_CLASS_COUNT + 9 || u32(f[1], &c->req) != 0 || u32(f[2], &c->i) != 0 || c->i >= PPC_HIST_COLS ||
            u32(f[3], &c->frames) != 0 || u64(f[4], &c->bytes) != 0) {
            return PPC_EVT_BAD;
        }
        for (i = 0; i < PPC_CLASS_COUNT; i++) {
            if (u64(f[5 + i], &c->cls_bytes[i]) != 0) {
                return PPC_EVT_BAD;
            }
        }
        for (i = 0; i < 5; i++) {
            if (u32(f[5 + PPC_CLASS_COUNT + i], tail[i]) != 0) {
                return PPC_EVT_BAD;
            }
        }
        f += 10 + PPC_CLASS_COUNT;
        if (u8in(f[0], &c->marks, 255) != 0 || u8in(f[1], &c->warns, 255) != 0 ||
            u8in(f[2], &c->state, PPC_HS_COUNT - 1u) != 0 || u8in(f[3], &c->flags, 255) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_HIST_COL;
    }
    if (strcmp(f[0], "hist.end") == 0) {
        return n == 2 && u32(f[1], &e->u.hist_head.req) == 0 ? PPC_EVT_HIST_END : PPC_EVT_BAD;
    }
    if (strcmp(f[0], "hist.evt") == 0) {
        struct ppc_evt_hist_evt *x = &e->u.hist_evt;

        if (n != 19) {
            return PPC_EVT_BAD;
        }
        none_dash(f[17]);
        none_dash(f[18]);
        if (u32(f[1], &x->req) != 0 || u32(f[2], &x->i) != 0 || u8in(f[3], &x->what, PPC_HW_COUNT - 1u) != 0 ||
            u8in(f[4], &x->src, 2) != 0 || u8in(f[5], &x->kind, 255) != 0 || u8in(f[6], &x->sev, PPC_NS_WARN) != 0 ||
            u8in(f[7], &x->state, PPC_HS_COUNT - 1u) != 0 || u32(f[8], &x->id) != 0 || u32(f[9], &x->t_ms) != 0 ||
            u32(f[10], &x->first_ms) != 0 || u32(f[11], &x->count) != 0 || u32(f[12], &x->seq) != 0 ||
            u32(f[13], &x->seq2) != 0 || i64_in(f[14], &x->value) != 0 || port_text_in(x->a, sizeof(x->a), f[15]) != 0 ||
            port_text_in(x->b, sizeof(x->b), f[16]) != 0 || !mac_ok(f[17]) || !mac_ok(f[18]) ||
            copy(x->mac, sizeof(x->mac), f[17]) != 0 || copy(x->mac2, sizeof(x->mac2), f[18]) != 0) {
            return PPC_EVT_BAD;
        }
        /* a kind past its list is a newer helper's: never a wrong title */
        if (x->what == PPC_HW_EVENT && (x->src == 0 || x->kind == 0 ||
                                        x->kind >= (x->src == 1 ? (unsigned)PPC_NK_COUNT : (unsigned)PPC_PK_COUNT))) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_HIST_EVT;
    }
    if (strcmp(f[0], "hist.evts.end") == 0 || strcmp(f[0], "hist.flows.end") == 0) {
        if (n != 3 || u32(f[1], &e->u.hist_total.req) != 0 || u32(f[2], &e->u.hist_total.total) != 0) {
            return PPC_EVT_BAD;
        }
        return f[0][5] == 'e' ? PPC_EVT_HIST_EVTS_END : PPC_EVT_HIST_FLOWS_END;
    }
    if (strcmp(f[0], "hist.flow") == 0) {
        struct ppc_evt_hist_flow *x = &e->u.hist_flow;

        if (n != 14 || u32(f[1], &x->req) != 0 || u32(f[2], &x->id) != 0 || u8in(f[3], &x->l4, 255) != 0 ||
            u8in(f[4], &x->ipv6, 1) != 0 || u8in(f[5], &x->service, PPC_SVC_COUNT - 1u) != 0 ||
            !hflow_addr(f[6], x->ipv6) || copy(x->a, sizeof(x->a), f[6]) != 0 || port_no(f[7], &x->a_port) != 0 ||
            !hflow_addr(f[8], x->ipv6) || copy(x->b, sizeof(x->b), f[8]) != 0 || port_no(f[9], &x->b_port) != 0 ||
            u64(f[10], &x->bytes_ab) != 0 || u64(f[11], &x->bytes_ba) != 0 || u32(f[12], &x->packets) != 0 ||
            u32(f[13], &x->minutes) != 0) {
            return PPC_EVT_BAD;
        }
        return PPC_EVT_HIST_FLOW;
    }
    return PPC_EVT_NONE;
}
