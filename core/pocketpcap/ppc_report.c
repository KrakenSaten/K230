/*
 * pocketpcap session record (R1.0). See ppc_report.h and
 * docs/apps/packetshark/SESSION_RECORD.md.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_report.h"

#include <stdio.h>
#include <string.h>

/* ---- a bounded JSON writer ------------------------------------------------------------ */

#define JW_DEPTH 16

struct jw {
    char *b;
    size_t cap;
    size_t len;
    int bad;               /* it did not fit, or was misused: the record is refused */
    int depth;
    uint8_t first[JW_DEPTH];
    uint8_t after_key;
};

static void put(struct jw *w, const char *s, size_t n)
{
    if (w->bad) {
        return;
    }
    if (w->len + n + 1 > w->cap) {
        w->bad = 1;
        return;
    }
    memcpy(w->b + w->len, s, n);
    w->len += n;
    w->b[w->len] = '\0';
}

static void putc_(struct jw *w, char c)
{
    put(w, &c, 1);
}

/* Before a value: after a key nothing, else a comma unless it is the first
 * in its container. */
static void pre(struct jw *w)
{
    if (w->after_key) {
        w->after_key = 0;
        return;
    }
    if (w->depth > 0) {
        if (!w->first[w->depth - 1]) {
            putc_(w, ',');
        }
        w->first[w->depth - 1] = 0;
    }
}

/* A string: printable ASCII as it is, '"' and '\' escaped, anything else
 * (there should be nothing else: no text from a packet is ever written)
 * as '?'. */
static void str_raw(struct jw *w, const char *s)
{
    putc_(w, '"');
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;

        if (c == '"' || c == '\\') {
            putc_(w, '\\');
            putc_(w, (char)c);
        } else if (c >= 0x20 && c < 0x7f) {
            putc_(w, (char)c);
        } else {
            putc_(w, '?');
        }
    }
    putc_(w, '"');
}

static void open_(struct jw *w, char c)
{
    pre(w);
    putc_(w, c);
    if (w->depth >= JW_DEPTH) {
        w->bad = 1;
        return;
    }
    w->first[w->depth++] = 1;
}

static void close_(struct jw *w, char c)
{
    if (w->depth <= 0) {
        w->bad = 1;
        return;
    }
    w->depth--;
    putc_(w, c);
}

static void key(struct jw *w, const char *k)
{
    pre(w);
    str_raw(w, k);
    putc_(w, ':');
    w->after_key = 1;
}

static void v_u64(struct jw *w, uint64_t v)
{
    char t[24];
    int n = snprintf(t, sizeof(t), "%llu", (unsigned long long)v);

    pre(w);
    put(w, t, (size_t)n);
}

static void v_i64(struct jw *w, int64_t v)
{
    char t[24];
    int n = snprintf(t, sizeof(t), "%lld", (long long)v);

    pre(w);
    put(w, t, (size_t)n);
}

static void v_str(struct jw *w, const char *s)
{
    pre(w);
    str_raw(w, s);
}

static void v_null(struct jw *w)
{
    pre(w);
    put(w, "null", 4);
}

static void v_bool(struct jw *w, int b)
{
    pre(w);
    if (b) {
        put(w, "true", 4);
    } else {
        put(w, "false", 5);
    }
}

static void k_u64(struct jw *w, const char *k, uint64_t v)
{
    key(w, k);
    v_u64(w, v);
}

static void k_str(struct jw *w, const char *k, const char *s)
{
    key(w, k);
    if (s) {
        v_str(w, s);
    } else {
        v_null(w);
    }
}

static void k_bool(struct jw *w, const char *k, int b)
{
    key(w, k);
    v_bool(w, b);
}

static void k_null(struct jw *w, const char *k)
{
    key(w, k);
    v_null(w);
}

static void k_obj(struct jw *w, const char *k)
{
    key(w, k);
    open_(w, '{');
}

static void k_arr(struct jw *w, const char *k)
{
    key(w, k);
    open_(w, '[');
}

/* ---- words ------------------------------------------------------------------------------ */

static const char *const eth_class[PPC_CLASS_COUNT] = { "tcp", "udp", "dns", "dhcp", "arp", "icmp", "ipv6", "other" };
static const char *const air_class[PPC_CLASS_COUNT] = { "beacon", "probe",     "management", "control",
                                                        "data",   "protected", "leave",      "other" };
/* PPC_SIG_* by bit */
static const char *const signal_id[6] = { "retransmission", "tcp_reset",      "dns_failure",
                                          "unreachable",    "syn_unanswered", "dns_no_reply" };

const char *ppc_report_kind_id(unsigned k)
{
    static const char *const n[PPC_EV_KINDS] = {
        "none",          "dhcp_discover", "dhcp_offer",  "dhcp_request", "dhcp_ack",     "dhcp_nak",
        "dhcp_decline",  "dhcp_release",  "dhcp_inform", "arp_request",  "arp_reply",    "arp_probe",
        "arp_announce",  "arp_changed",   "arp_two_macs", "dns_query",   "dns_retry",    "dns_answer",
        "dns_failure",   "air_ap_new",    "air_station_new", "air_join", "air_leave",
        "air_fact",
    };

    return k < PPC_EV_KINDS ? n[k] : "unknown";
}

const char *ppc_report_event_id(unsigned k)
{
    static const char *const n[PPC_NK_COUNT] = {
        "none",           "dhcp_second_server", "dhcp_nak",         "dhcp_decline",   "dhcp_no_offer",
        "dhcp_no_ack",    "dhcp_short_lease",   "arp_conflict",     "arp_duplicate",  "arp_moved",
        "arp_router_moved", "arp_no_reply",     "arp_sweep",        "arp_sender_mismatch",
    };

    return k < PPC_NK_COUNT ? n[k] : "unknown";
}

/* ---- values ------------------------------------------------------------------------------ */

static const uint8_t zero6[6];

static void v_mac(struct jw *w, const uint8_t *m)
{
    char t[18];

    if (memcmp(m, zero6, 6) == 0) {
        v_null(w);
        return;
    }
    snprintf(t, sizeof(t), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    v_str(w, t);
}

static void v_ip4(struct jw *w, const uint8_t *ip)
{
    char t[16];

    if (memcmp(ip, zero6, 4) == 0) {
        v_null(w);
        return;
    }
    snprintf(t, sizeof(t), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    v_str(w, t);
}

static void k_mac(struct jw *w, const char *k, const uint8_t *m)
{
    key(w, k);
    v_mac(w, m);
}

static void k_ip4(struct jw *w, const char *k, const uint8_t *ip)
{
    key(w, k);
    v_ip4(w, ip);
}

/* Days since 1970-01-01 to a civil date (H. Hinnant's algorithm): no libc
 * time zone is consulted, so the output depends on the input alone. */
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

static void k_utc(struct jw *w, const char *k, uint64_t s)
{
    char t[32];
    int y;
    unsigned mo;
    unsigned d;
    uint64_t sod;

    key(w, k);
    if (s == 0 || s > 253402300799ull) { /* not set, or past 9999 */
        v_null(w);
        return;
    }
    civil((int64_t)(s / 86400u), &y, &mo, &d);
    sod = s % 86400u;
    snprintf(t, sizeof(t), "%04d-%02u-%02uT%02u:%02u:%02uZ", y, mo, d, (unsigned)(sod / 3600u),
             (unsigned)(sod / 60u % 60u), (unsigned)(sod % 60u));
    v_str(w, t);
}

/* An interface name worth writing: a plain one (letters, digits, '-', '.'
 * and '_', 1 to 15 of them). */
static int plain_iface(const char *s)
{
    size_t n = s ? strlen(s) : 0;
    size_t i;

    if (n == 0 || n > 15) {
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

/* A stem as the helper makes it ("capture-" digits and dashes). */
static int stem_ok(const char *s)
{
    char pcap[PPC_SAVE_NAME];

    return s && snprintf(pcap, sizeof(pcap), "%s.pcap", s) < (int)sizeof(pcap) && ppc_save_name_ok(pcap);
}

/* A table time (us or ns since the first packet) as ms since START. */
static uint64_t ms_of_us(const struct ppc_report_in *in, uint64_t us)
{
    return (uint64_t)in->lead_ms + us / 1000u;
}

static uint64_t ms_of_ns(const struct ppc_report_in *in, uint64_t ns)
{
    return (uint64_t)in->lead_ms + ns / 1000000u;
}

/* An evidence reference. */
static void v_ref(struct jw *w, const struct ppc_report_in *in, uint32_t seq)
{
    static const char *const where[3] = { "expired", "not_in_file", "in_file" };
    struct ppc_report_ref r;

    if (seq == 0) {
        v_null(w);
        return;
    }
    memset(&r, 0, sizeof(r));
    if (in->locate) {
        in->locate(in->ctx, seq, &r);
    }
    if (r.where > PPC_RW_IN_FILE || (r.where == PPC_RW_IN_FILE && r.frame == 0)) {
        r.where = PPC_RW_EXPIRED;
    }
    open_(w, '{');
    k_u64(w, "packet", seq);
    k_str(w, "state", where[r.where]);
    key(w, "frame");
    if (r.where == PPC_RW_IN_FILE) {
        v_u64(w, r.frame);
    } else {
        v_null(w);
    }
    close_(w, '}');
}

static void k_ref(struct jw *w, const struct ppc_report_in *in, const char *k, uint32_t seq)
{
    key(w, k);
    v_ref(w, in, seq);
}

/* ---- what the store holds ---------------------------------------------------------------- */

struct store_facts {
    uint32_t first, last;       /* 0 0: nothing held */
    uint64_t records;           /* summaries in memory */
    uint64_t bytes_gone;        /* of them, those whose bytes left the buffer */
    uint32_t sig_refs[6][PPC_REPORT_SIGNAL_REFS];
    uint32_t sig_n[6];
};

static void store_scan(const struct ppc_report_in *in, struct store_facts *f)
{
    const struct ppc_store *s = in->store;
    uint32_t seq;

    memset(f, 0, sizeof(*f));
    if (!s || s->last_seq == 0 || s->first_seq > s->last_seq) {
        return;
    }
    f->first = s->first_seq;
    f->last = s->last_seq;
    for (seq = s->first_seq; seq != 0 && seq <= s->last_seq; seq++) {
        const struct ppc_record *r = ppc_store_get(s, seq);
        unsigned b;

        if (!r) {
            continue;
        }
        f->records++;
        if (r->cap_len > 0 && !ppc_store_has_bytes(s, r)) {
            f->bytes_gone++;
        }
        if (in->air) {
            continue;
        }
        for (b = 0; b < 6; b++) {
            if ((ppc_sig_findings(r->signal) & (1u << b)) && f->sig_n[b] < PPC_REPORT_SIGNAL_REFS) {
                f->sig_refs[b][f->sig_n[b]++] = seq;
            }
        }
    }
}

/* ---- the sections ------------------------------------------------------------------------ */

static void sec_session(struct jw *w, const struct ppc_report_in *in)
{
    char name[PPC_SAVE_NAME + 8];

    int ng = in->format != PPC_XF_PCAP;

    k_obj(w, "session");
    k_str(w, "id", in->stem);
    snprintf(name, sizeof(name), "%s.%s", in->stem, ng ? "pcapng" : "pcap");
    k_str(w, "capture_file", name);
    snprintf(name, sizeof(name), "%s.json", in->stem);
    k_str(w, "record_file", name);
    k_u64(w, "capture_packets", in->in_file);
    k_u64(w, "capture_bytes", in->pcap_bytes);
    k_str(w, "capture_format", ng ? (in->air ? "pcapng-radiotap" : "pcapng-ethernet")
                                  : (in->air ? "pcap-radiotap" : "pcap-ethernet"));
    close_(w, '}');
    k_obj(w, "producer");
    k_str(w, "program", "pos-capture");
    k_str(w, "version", in->version && plain_iface(in->version) ? in->version : NULL);
    k_str(w, "build", in->build && plain_iface(in->build) ? in->build : NULL);
    k_u64(w, "protocol", PPC_PROTO_VERSION);
    close_(w, '}');
}

static void sec_capture(struct jw *w, const struct ppc_report_in *in)
{
    k_obj(w, "capture");
    k_str(w, "medium", in->air ? "air" : "ethernet");
    k_str(w, "source", in->replay ? "replay" : "interface");
    k_str(w, "interface", plain_iface(in->iface) ? in->iface : NULL);
    if (in->gateway && !in->air) {
        char gw[16];

        snprintf(gw, sizeof(gw), "%u.%u.%u.%u", in->gateway[0], in->gateway[1], in->gateway[2], in->gateway[3]);
        k_str(w, "gateway_ipv4", gw);
    }
    key(w, "link_mbit");
    if (in->speed) {
        v_u64(w, in->speed);
    } else {
        v_null(w);
    }
    k_str(w, "keep", in->keep == PPC_KEEP_FULL ? "full" : "headers");
    k_str(w, "capture_filter", ppc_cfilter_id((enum ppc_cfilter)in->cfilter));
    k_bool(w, "promiscuous", in->promisc);
    key(w, "limit_s");
    if (in->limit_s) {
        v_u64(w, in->limit_s);
    } else {
        v_null(w);
    }
    if (in->air && in->plan && in->plan->n > 0) {
        unsigned i;

        k_obj(w, "air_plan");
        k_arr(w, "channels");
        for (i = 0; i < in->plan->n && i < PPC_AIR_PLAN_MAX; i++) {
            v_u64(w, in->plan->chans[i]);
        }
        close_(w, ']');
        k_u64(w, "width_mhz", in->plan->width);
        k_u64(w, "dwell_ms", in->plan->dwell_ms);
        close_(w, '}');
    } else {
        k_null(w, "air_plan");
    }
    k_bool(w, "clock_set", in->clock_set);
    k_utc(w, "started_utc", in->clock_set ? in->start_wall_s : 0);
    k_utc(w, "stopped_utc", in->clock_set ? in->stop_wall_s : 0);
    k_u64(w, "clock_steps", in->clock_steps);
    k_u64(w, "duration_ms", in->duration_ms);
    k_u64(w, "first_packet_ms", in->lead_ms);
    k_str(w, "stopped_by", ppc_reason_name((enum ppc_reason)in->reason));
    k_str(w, "format", in->format == PPC_XF_PCAP ? "pcap" : "pcapng"); /* version 5: the capture file's */
    close_(w, '}');
}

static uint64_t lost_of(const struct ppc_report_in *in)
{
    return in->st ? in->st->kdrop + in->st->ifdrop : 0;
}

static void sec_packets(struct jw *w, const struct ppc_report_in *in, const struct store_facts *f)
{
    const struct ppc_stats *st = in->st;
    const char *const *names = in->air ? air_class : eth_class;
    unsigned i;

    k_obj(w, "packets");
    k_u64(w, "seen", st->seen);
    k_u64(w, "stored", st->stored);
    k_u64(w, "held", st->held);
    k_u64(w, "counted_only", st->shed);
    k_u64(w, "bytes", st->bytes);
    k_u64(w, "kernel_dropped", st->kdrop);
    k_u64(w, "interface_dropped", st->ifdrop);
    k_obj(w, "by_class");
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        k_obj(w, names[i]);
        k_u64(w, "packets", st->cls_pkts[i]);
        k_u64(w, "bytes", st->cls_bytes[i]);
        close_(w, '}');
    }
    close_(w, '}');
    k_obj(w, "buffer");
    k_u64(w, "first_packet", f->first);
    k_u64(w, "last_packet", f->last);
    k_u64(w, "records_in_memory", f->records);
    k_u64(w, "records_expired", f->first > 1 ? f->first - 1u : 0);
    k_u64(w, "bytes_expired", f->bytes_gone);
    k_u64(w, "in_file", in->in_file);
    close_(w, '}');
    if (!in->air) {
        k_obj(w, "finding_counts");
        for (i = 0; i < 6; i++) {
            k_u64(w, signal_id[i], st->signals[i]);
        }
        close_(w, '}');
    }
    close_(w, '}');
}

static void ev_class_words(struct jw *w, uint8_t mask)
{
    if (mask & (1u << PPC_CLASS_DNS)) {
        v_str(w, "dns");
    }
    if (mask & (1u << PPC_CLASS_DHCP)) {
        v_str(w, "dhcp");
    }
    if (mask & (1u << PPC_CLASS_ARP)) {
        v_str(w, "arp");
    }
}

static uint8_t unanalyzed_of(const struct ppc_report_in *in)
{
    return in->air ? 0 : ppc_evid_unanalyzed(in->sig != NULL, in->net != NULL);
}

static void sec_coverage(struct jw *w, const struct ppc_report_in *in)
{
    const struct ppc_stats *st = in->st;
    uint64_t lost = lost_of(in);
    uint64_t base = st->seen + lost;
    struct ppc_net_totals nt;
    struct ppc_diag d;
    struct ppc_air_totals at;

    k_obj(w, "coverage");
    k_u64(w, "frames_seen", st->seen);
    k_u64(w, "frames_lost", lost);
    k_u64(w, "loss_permille", base ? (lost * 1000u + base - 1u) / base : 0);
    k_bool(w, "losses_known", in->losses_known);
    /* What frames_lost covers, and what it cannot (R3): the drops the
     * capture's socket reports (and the interface counters libpcap reads,
     * which the unit's drivers do not set). A frame lost before the socket
     * - on the air, at a mirror port's source, in the interface, its driver
     * or its bus - is counted nowhere. A replay has no such place. */
    if (in->replay) {
        k_null(w, "loss_counted_at");
    } else {
        k_str(w, "loss_counted_at", "capture_socket");
    }
    k_arr(w, "losses_not_counted");
    if (!in->replay) {
        if (in->air || in->wireless) {
            v_str(w, "radio");
        }
        if (in->promisc) {
            v_str(w, "mirror_source");
        }
        v_str(w, "nic");
        v_str(w, "driver");
        v_str(w, "bus");
    }
    close_(w, ']');
    k_u64(w, "counted_only", st->shed);
    k_u64(w, "held", st->held);
    k_arr(w, "excluded_by_filter");
    if (!in->air) {
        ev_class_words(w, ppc_cfilter_excludes((enum ppc_cfilter)in->cfilter));
        if (in->live_out && !in->replay) {
            v_str(w, "live_connection");
        }
    }
    close_(w, ']');
    k_arr(w, "not_analyzed");
    if (in->air) {
        if (!in->airt) {
            v_str(w, "air");
        }
    } else {
        ev_class_words(w, unanalyzed_of(in));
        if (!in->sig) {
            v_str(w, "tcp");
        }
    }
    if (!in->ev) {
        v_str(w, "marks");
    }
    close_(w, ']');
    k_obj(w, "tables");
    if (!in->air) {
        memset(&nt, 0, sizeof(nt));
        memset(&d, 0, sizeof(d));
        if (in->net) {
            ppc_net_totals(in->net, &nt);
        }
        if (in->sig) {
            ppc_signals_diag(in->sig, &d);
        }
        k_u64(w, "devices_forgotten", nt.hosts_replaced);
        k_u64(w, "network_events_lost", nt.events_lost);
        k_u64(w, "tcp_connections_replaced", d.tcp_replaced);
        k_u64(w, "dns_queries_unjudged", d.dns_unjudged);
        k_u64(w, "dhcp_requests_unjudged", nt.dhcp_unjudged);
    } else {
        memset(&at, 0, sizeof(at));
        if (in->airt) {
            ppc_air_totals(in->airt, &at);
        }
        k_u64(w, "access_points_unlisted", at.bss_unlisted);
        k_u64(w, "stations_unlisted", at.sta_unlisted);
    }
    k_bool(w, "observation_history_incomplete", in->ev && in->ev->gone);
    close_(w, '}');
    close_(w, '}');
}

static void sec_limitations(struct jw *w, const struct ppc_report_in *in, const struct store_facts *f)
{
    const struct ppc_stats *st = in->st;
    uint32_t first = 0;
    uint32_t last = 0;
    unsigned held = in->ev ? ppc_evid_ids(in->ev, &first, &last) : 0;
    int tables = 0;

    if (!in->air) {
        struct ppc_net_totals nt;
        struct ppc_diag d;

        memset(&nt, 0, sizeof(nt));
        memset(&d, 0, sizeof(d));
        if (in->net) {
            ppc_net_totals(in->net, &nt);
        }
        if (in->sig) {
            ppc_signals_diag(in->sig, &d);
        }
        tables = nt.hosts_replaced || nt.events_lost || d.tcp_replaced;
    } else if (in->airt) {
        struct ppc_air_totals at;

        ppc_air_totals(in->airt, &at);
        tables = at.bss_unlisted || at.sta_unlisted;
    }
    k_arr(w, "limitations");
    v_str(w, "one_interface");
    if (in->replay) {
        v_str(w, "replayed_source");
    } else if (!in->air && !in->promisc) {
        v_str(w, "switch_port_view");
    }
    if (!in->replay) {
        v_str(w, "losses_before_capture_not_counted");
    }
    if (in->air) {
        if (in->plan && in->plan->n > 1) {
            v_str(w, "air_channel_hopping");
        }
        v_str(w, "air_stations_pseudonymous");
        if (in->keep != PPC_KEEP_FULL) {
            v_str(w, "air_network_names_pseudonymous");
        }
        v_str(w, "air_no_conclusions");
    }
    if (in->keep != PPC_KEEP_FULL) {
        v_str(w, "headers_only");
    }
    if (in->cfilter != PPC_CFILTER_ALL) {
        v_str(w, "capture_filter");
    }
    if (lost_of(in) > 0) {
        v_str(w, "frames_lost");
    }
    if (!in->losses_known) {
        v_str(w, "losses_unknown");
    }
    if (st->shed > 0) {
        v_str(w, "counted_only");
    }
    if (st->held > 0) {
        v_str(w, "held");
    }
    if (f->first > 1) {
        v_str(w, "packets_expired");
    }
    if (f->bytes_gone > 0) {
        v_str(w, "bytes_expired");
    }
    if ((in->air && !in->airt) || (!in->air && unanalyzed_of(in)) || (!in->air && !in->sig) || !in->ev) {
        v_str(w, "analysis_unavailable");
    }
    if (tables) {
        v_str(w, "tables_full");
    }
    if (in->ev && in->ev->gone) {
        v_str(w, "observation_history_incomplete");
    }
    if (last > held) {
        v_str(w, "marks_replaced");
    }
    if (!in->clock_set) {
        v_str(w, "clock_not_set");
    }
    if (in->clock_steps > 0) {
        v_str(w, "clock_stepped");
    }
    close_(w, ']');
}

static void sec_findings(struct jw *w, const struct ppc_report_in *in, const struct store_facts *f)
{
    unsigned i;

    k_arr(w, "findings");
    if (!in->air && in->net) {
        const struct ppc_net_event *evs[PPC_NET_EVENTS];
        unsigned n = ppc_net_events(in->net, evs, PPC_NET_EVENTS);

        for (i = 0; i < n; i++) {
            const struct ppc_net_event *e = evs[i];

            open_(w, '{');
            k_str(w, "source", "network");
            k_str(w, "kind", ppc_report_event_id(e->kind));
            k_str(w, "severity", e->sev == PPC_NS_WARN ? "warning" : "note");
            k_u64(w, "count", e->count);
            k_u64(w, "first_ms", ms_of_ns(in, e->first_ns));
            k_u64(w, "last_ms", ms_of_ns(in, e->last_ns));
            k_ip4(w, "ipv4", e->ip);
            k_ip4(w, "ipv4_2", e->ip2);
            k_mac(w, "mac", e->mac);
            k_mac(w, "mac_2", e->mac2);
            k_arr(w, "evidence");
            if (e->seq) {
                v_ref(w, in, e->seq);
            }
            close_(w, ']');
            close_(w, '}');
        }
    }
    if (!in->air) {
        for (i = 0; i < 6; i++) {
            unsigned j;

            if (in->st->signals[i] == 0) {
                continue;
            }
            /* A count and the first packets the buffer still holds with it:
             * what was seen, not a verdict (docs/apps/PACKETSHARK.md §4a). */
            open_(w, '{');
            k_str(w, "source", "packets");
            k_str(w, "kind", signal_id[i]);
            k_str(w, "severity", "observation");
            k_u64(w, "count", in->st->signals[i]);
            k_arr(w, "evidence");
            for (j = 0; j < f->sig_n[i]; j++) {
                v_ref(w, in, f->sig_refs[i][j]);
            }
            close_(w, ']');
            close_(w, '}');
        }
    }
    close_(w, ']');
}

static void diag_section(struct jw *w, const struct ppc_report_in *in)
{
    struct ppc_diag d;
    uint64_t timed = 0;

    if (!in->sig) {
        k_null(w, "diagnosis");
        return;
    }
    ppc_signals_diag(in->sig, &d);
    k_obj(w, "diagnosis");
    k_obj(w, "dns");
    k_u64(w, "queries", d.dns_queries);
    k_u64(w, "retries", d.dns_retries);
    k_u64(w, "answered", d.dns_answered);
    k_u64(w, "answered_late", d.dns_late);
    k_u64(w, "not_answered", d.dns_noreply);
    k_u64(w, "waiting_at_stop", d.dns_waiting);
    k_u64(w, "answers_without_query", d.dns_orphan);
    k_u64(w, "unjudged", d.dns_unjudged);
    k_u64(w, "messages_over_tcp", d.dns_tcp);
    k_u64(w, "tcp_connections_not_followed", d.dns_tcp_lost);
    k_u64(w, "nxdomain", d.dns_nxdomain);
    k_u64(w, "servfail", d.dns_servfail);
    k_u64(w, "refused", d.dns_refused);
    k_u64(w, "other_failure", d.dns_other);
    timed = (uint64_t)d.dns_answered + d.dns_late;
    key(w, "answer_time_avg_us");
    if (timed) {
        v_u64(w, d.dns_rtt_sum_us / timed);
    } else {
        v_null(w);
    }
    key(w, "answer_time_max_us");
    if (timed) {
        v_u64(w, d.dns_rtt_max_us);
    } else {
        v_null(w);
    }
    k_ref(w, in, "slowest_answer", timed ? d.dns_rtt_max_seq : 0);
    close_(w, '}');
    k_obj(w, "tcp");
    k_u64(w, "attempts", d.tcp_attempts);
    k_u64(w, "connected", d.tcp_connected);
    k_u64(w, "handshakes_timed", d.tcp_timed);
    key(w, "handshake_avg_us");
    if (d.tcp_timed) {
        v_u64(w, d.tcp_hs_sum_us / d.tcp_timed);
    } else {
        v_null(w);
    }
    key(w, "handshake_max_us");
    if (d.tcp_timed) {
        v_u64(w, d.tcp_hs_max_us);
    } else {
        v_null(w);
    }
    k_ref(w, in, "slowest_handshake", d.tcp_timed ? d.tcp_hs_max_seq : 0);
    k_u64(w, "refused", d.tcp_refused);
    k_u64(w, "reset_open", d.tcp_aborted);
    k_u64(w, "reset_after_close", d.tcp_rst_closed);
    k_u64(w, "reset_unseen", d.tcp_rst_unseen);
    k_u64(w, "segments", d.tcp_segments);
    k_u64(w, "retransmitted", d.tcp_retrans);
    k_u64(w, "retransmitted_acked", d.tcp_retrans_acked);
    k_u64(w, "retransmitted_unseen_original", d.tcp_retrans_unseen);
    k_u64(w, "syn_again", d.tcp_syn_again);
    k_u64(w, "out_of_order", d.tcp_ooo);
    k_u64(w, "midstream", d.tcp_midstream);
    k_u64(w, "connections_at_stop", d.tcp_flows);
    k_u64(w, "one_way", d.tcp_oneway);
    close_(w, '}');
    k_u64(w, "times_blind", d.blinded);
    if (in->mirror) {
        /* MIRROR (amendment 12, rules 88 and 89): how far the mirror's copy
         * can be trusted; a lower bound, not a loss rate */
        k_obj(w, "mirror");
        k_u64(w, "copies_not_judged", in->copies);
        k_u64(w, "acknowledged_but_not_seen", d.tcp_ack_unseen);
        close_(w, '}');
    }
    close_(w, '}');
}

static void net_totals_section(struct jw *w, const struct ppc_net_totals *t)
{
    k_obj(w, "totals");
    k_u64(w, "devices", t->hosts);
    k_u64(w, "arp_requests", t->arp_requests);
    k_u64(w, "arp_replies", t->arp_replies);
    k_u64(w, "arp_gratuitous", t->arp_gratuitous);
    k_u64(w, "arp_probes", t->arp_probes);
    k_u64(w, "arp_other", t->arp_other);
    k_u64(w, "arp_bindings", t->arp_binds);
    k_u64(w, "arp_moved", t->arp_moved);
    k_u64(w, "arp_flips", t->arp_flips);
    k_u64(w, "arp_conflicts", t->arp_conflicts);
    k_u64(w, "arp_no_reply", t->arp_noreply);
    k_u64(w, "dhcp_discover", t->dhcp_discover);
    k_u64(w, "dhcp_offer", t->dhcp_offer);
    k_u64(w, "dhcp_request", t->dhcp_request);
    k_u64(w, "dhcp_ack", t->dhcp_ack);
    k_u64(w, "dhcp_nak", t->dhcp_nak);
    k_u64(w, "dhcp_decline", t->dhcp_decline);
    k_u64(w, "dhcp_release", t->dhcp_release);
    k_u64(w, "dhcp_inform", t->dhcp_inform);
    k_u64(w, "dhcp_transactions", t->dhcp_tx);
    k_u64(w, "dhcp_complete", t->dhcp_complete);
    k_u64(w, "dhcp_no_offer", t->dhcp_no_offer);
    k_u64(w, "dhcp_no_ack", t->dhcp_no_ack);
    k_u64(w, "dhcp_not_judged", t->dhcp_unseen);
    k_u64(w, "dhcp_late", t->dhcp_late);
    k_u64(w, "dhcp_waiting_at_stop", t->dhcp_waiting);
    k_u64(w, "dhcp_servers", t->dhcp_servers);
    k_u64(w, "warnings", t->events_warn);
    k_u64(w, "notes", t->events_note);
    k_u64(w, "times_blind", t->blinded);
    close_(w, '}');
}

static int host_before(const struct ppc_net_host *a, const struct ppc_net_host *b)
{
    if (a->bytes != b->bytes) {
        return a->bytes > b->bytes;
    }
    return memcmp(a->mac, b->mac, 6) < 0;
}

static void sec_ethernet(struct jw *w, const struct ppc_report_in *in)
{
    static const struct ppc_net_host *hosts[PPC_NET_HOSTS];
    const struct ppc_net_server *srv[PPC_NET_SERVERS];
    const struct ppc_net_lease *ls[PPC_NET_LEASES];
    struct ppc_net_totals nt;
    unsigned n = 0;
    unsigned i;
    unsigned j;

    if (in->air) {
        k_null(w, "ethernet");
        return;
    }
    k_obj(w, "ethernet");
    diag_section(w, in);
    if (!in->net) {
        k_null(w, "network");
        close_(w, '}');
        return;
    }
    ppc_net_totals(in->net, &nt);
    k_obj(w, "network");
    net_totals_section(w, &nt);
    /* Devices: most bytes first, then by MAC; no host name (they stay in
     * the capture file, where DHCP carried them). */
    for (i = 0; i < PPC_NET_HOSTS; i++) {
        const struct ppc_net_host *h = &in->net->hosts[i];

        if (!h->used) {
            continue;
        }
        for (j = n; j > 0 && host_before(h, hosts[j - 1]); j--) {
            hosts[j] = hosts[j - 1];
        }
        hosts[j] = h;
        n++;
    }
    k_obj(w, "devices");
    k_u64(w, "total", n);
    k_u64(w, "listed", n < PPC_REPORT_DEVICES ? n : PPC_REPORT_DEVICES);
    k_arr(w, "items");
    for (i = 0; i < n && i < PPC_REPORT_DEVICES; i++) {
        const struct ppc_net_host *h = hosts[i];

        open_(w, '{');
        k_mac(w, "mac", h->mac);
        key(w, "ipv4");
        if (h->flags & PPC_NH_IP) {
            v_ip4(w, h->ip);
        } else {
            v_null(w);
        }
        k_arr(w, "roles");
        if (h->flags & PPC_NH_SELF) {
            v_str(w, "this_device");
        }
        if (h->flags & PPC_NH_ROUTER) {
            v_str(w, "router");
        }
        if (h->flags & PPC_NH_DHCP) {
            v_str(w, "dhcp_server");
        }
        close_(w, ']');
        k_u64(w, "frames", h->pkts);
        k_u64(w, "bytes", h->bytes);
        k_u64(w, "first_ms", ms_of_ns(in, h->first_ns));
        k_u64(w, "last_ms", ms_of_ns(in, h->last_ns));
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
    n = ppc_net_servers(in->net, srv, PPC_NET_SERVERS);
    k_arr(w, "dhcp_servers");
    for (i = 0; i < n; i++) {
        open_(w, '{');
        k_ip4(w, "ipv4", srv[i]->ip);
        k_mac(w, "mac", srv[i]->mac);
        k_bool(w, "relayed", srv[i]->relayed);
        k_u64(w, "offers", srv[i]->offers);
        k_u64(w, "acks", srv[i]->acks);
        k_u64(w, "naks", srv[i]->naks);
        k_u64(w, "lease_s", srv[i]->lease_s);
        k_ip4(w, "router", srv[i]->router);
        k_ip4(w, "dns", srv[i]->dns);
        k_ip4(w, "mask", srv[i]->mask);
        k_u64(w, "first_ms", ms_of_ns(in, srv[i]->first_ns));
        k_ref(w, in, "evidence", srv[i]->seq);
        close_(w, '}');
    }
    close_(w, ']');
    n = ppc_net_leases(in->net, ls, PPC_NET_LEASES);
    k_arr(w, "leases");
    for (i = 0; i < n; i++) {
        open_(w, '{');
        k_ip4(w, "ipv4", ls[i]->ip);
        k_mac(w, "mac", ls[i]->mac);
        k_ip4(w, "server", ls[i]->server);
        k_u64(w, "lease_s", ls[i]->lease_s);
        k_u64(w, "at_ms", ms_of_ns(in, ls[i]->ns));
        k_ref(w, in, "evidence", ls[i]->seq);
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
    close_(w, '}');
}

static void k_rssi(struct jw *w, const char *k, int8_t v)
{
    key(w, k);
    if (v == 0) {
        v_null(w);
    } else {
        v_i64(w, v);
    }
}

static int bss_before(const struct ppc_air_bss *a, const struct ppc_air_bss *b)
{
    if (a->frames != b->frames) {
        return a->frames > b->frames;
    }
    return memcmp(a->bssid, b->bssid, 6) < 0;
}

static int sta_before(const struct ppc_air_sta *a, const struct ppc_air_sta *b)
{
    if (a->frames != b->frames) {
        return a->frames > b->frames;
    }
    return memcmp(a->mac, b->mac, 6) < 0;
}

/* A network's name as its capture file has it (rules 26, 33 and 117). */
static void k_ssid(struct jw *w, const struct ppc_report_in *in, const struct ppc_air *a, const struct ppc_air_bss *b)
{
    k_obj(w, "ssid");
    k_bool(w, "hidden", b->hidden || b->ssid_len == 0);
    k_u64(w, "length", b->ssid_len);
    if (!b->hidden && b->ssid_len > 0 && b->ssid_len <= PPC_AIR_SSID && in->keep != PPC_KEEP_FULL) {
        uint8_t ps[PPC_AIR_SSID + 1];

        ppc_air_ssid_pseudonym(a->key, (const uint8_t *)b->ssid, b->ssid_len, ps);
        ps[b->ssid_len] = '\0';
        k_str(w, "pseudonym", (const char *)ps);
        k_null(w, "name");
    } else if (!b->hidden && b->ssid_len > 0 && b->ssid_len <= PPC_AIR_SSID) {
        k_null(w, "pseudonym");
        k_str(w, "name", b->ssid);
    } else {
        k_null(w, "pseudonym");
        k_null(w, "name");
    }
    close_(w, '}');
}

/* What access points did (version 6; rule 114): facts, by BSSID. */
static void sec_air_facts(struct jw *w, const struct ppc_report_in *in, const struct ppc_air *a)
{
    unsigned i;
    unsigned j;

    k_obj(w, "facts");
    k_u64(w, "listed", a->nfacts);
    k_u64(w, "not_kept", a->facts_gone);
    k_arr(w, "items");
    for (i = 0; i < a->nfacts && i < PPC_AIR_FACTS; i++) {
        const struct ppc_air_fact *f = &a->fact[i];
        int sec = f->kind == PPC_AFK_NAME_SEC || f->kind == PPC_AFK_SECURITY;

        open_(w, '{');
        k_str(w, "kind", ppc_air_fact_id(f->kind));
        k_mac(w, "bssid", f->bssid);
        k_mac(w, "other_bssid", f->other);
        if (f->kind == PPC_AFK_NAME_SEC) {
            for (j = 0; j < a->nbss && memcmp(a->bss[j].bssid, f->bssid, 6) != 0; j++) {
            }
            if (j < a->nbss) {
                k_ssid(w, in, a, &a->bss[j]);
            }
        }
        if (sec) {
            k_str(w, "from", ppc_air_sec_name(f->from));
            k_str(w, "to", ppc_air_sec_name(f->to));
        } else if (f->kind == PPC_AFK_CHANNEL) {
            k_u64(w, "from", f->from);
            k_u64(w, "to", f->to);
        } else {
            k_u64(w, "names_at_least", f->to);
        }
        k_u64(w, "count", f->count);
        k_ref(w, in, "evidence", f->seq);
        k_u64(w, "first_ms", ms_of_us(in, f->first_us));
        k_u64(w, "last_ms", ms_of_us(in, f->last_us));
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
}

static void sec_air(struct jw *w, const struct ppc_report_in *in, unsigned *withheld)
{
    static const char *const tuner[4] = { "none", "ready", "failed", "gone" };
    static const struct ppc_air_bss *bss[PPC_AIR_BSS];
    static const struct ppc_air_sta *sta[PPC_AIR_STA];
    const struct ppc_air_chan *ch[PPC_AIR_CHANS];
    const struct ppc_air *a = in->airt;
    struct ppc_air_totals t;
    unsigned nb = 0;
    unsigned ns = 0;
    unsigned nc = 0;
    unsigned i;
    unsigned j;

    *withheld = 0;
    if (!in->air || !a) {
        if (in->air) {
            k_obj(w, "air");
            k_null(w, "totals");
            close_(w, '}');
        } else {
            k_null(w, "air");
        }
        return;
    }
    ppc_air_totals(a, &t);
    k_obj(w, "air");
    k_obj(w, "totals");
    k_u64(w, "access_points", t.bss);
    k_u64(w, "stations", t.sta);
    k_u64(w, "access_points_unlisted", t.bss_unlisted);
    k_u64(w, "stations_unlisted", t.sta_unlisted);
    k_u64(w, "frames", t.frames);
    k_u64(w, "beacons", t.beacons);
    k_u64(w, "probe_requests", t.probe_req);
    k_u64(w, "probe_responses", t.probe_resp);
    k_u64(w, "management", t.mgmt);
    k_u64(w, "control", t.ctrl);
    k_u64(w, "data", t.data);
    k_u64(w, "protected_data", t.protected_data);
    k_u64(w, "leaves", t.leaves);
    k_u64(w, "joins", t.joins);
    k_u64(w, "bad_fcs", t.bad_fcs);
    k_u64(w, "malformed", t.malformed);
    k_u64(w, "radiotap_partial", t.rt_partial);
    k_u64(w, "truncated", t.truncated);
    k_u64(w, "channel_changes", t.hops);
    k_str(w, "tuner", t.tuner < 4 ? tuner[t.tuner] : "none");
    k_u64(w, "channels", t.chans);
    close_(w, '}');
    for (i = 0; i < a->nbss && i < PPC_AIR_BSS; i++) {
        const struct ppc_air_bss *b = &a->bss[i];

        if (!b->used) {
            continue;
        }
        for (j = nb; j > 0 && bss_before(b, bss[j - 1]); j--) {
            bss[j] = bss[j - 1];
        }
        bss[j] = b;
        nb++;
    }
    k_obj(w, "access_points");
    k_u64(w, "total", nb);
    k_u64(w, "listed", nb < PPC_REPORT_APS ? nb : PPC_REPORT_APS);
    k_arr(w, "items");
    for (i = 0; i < nb && i < PPC_REPORT_APS; i++) {
        const struct ppc_air_bss *b = bss[i];

        open_(w, '{');
        k_mac(w, "bssid", b->bssid);
        /* The network's name as its capture file has it (ADR-016
         * amendment 5, rule 33, owner's decision 2026-12-01): under
         * HEADERS the session's pseudonym of it, as the export writes it
         * (rule 26); under FULL, whose own confirmation keeps names, the
         * name as the table holds it (printable ASCII, others '.'). Its
         * length, and whether the network hid it. */
        k_ssid(w, in, a, b);
        k_str(w, "security", ppc_air_sec_name(b->sec));
        k_u64(w, "channel", b->chan);
        k_u64(w, "freq_mhz", b->freq);
        k_bool(w, "ht", b->ht);
        k_bool(w, "vht", b->vht);
        k_u64(w, "beacon_interval_tu", b->bint);
        k_rssi(w, "rssi_last_dbm", b->rssi_last);
        k_rssi(w, "rssi_min_dbm", b->rssi_min);
        k_rssi(w, "rssi_max_dbm", b->rssi_max);
        k_u64(w, "beacons", b->beacons);
        k_u64(w, "probe_responses", b->probe_resps);
        k_u64(w, "frames", b->frames);
        k_u64(w, "stations", b->stations);
        k_u64(w, "leaves", b->leaves);
        k_u64(w, "first_ms", ms_of_us(in, b->first_us));
        k_u64(w, "last_ms", ms_of_us(in, b->last_us));
        k_u64(w, "beacons_heard", b->heard);
        k_u64(w, "beacons_due", ppc_air_due(b)); /* 0: not known */
        if (b->has_load) {
            k_u64(w, "says_busy_255", b->load);
            k_u64(w, "says_stations", b->load_sta);
        } else {
            k_null(w, "says_busy_255");
            k_null(w, "says_stations");
        }
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
    for (i = 0; i < a->nsta && i < PPC_AIR_STA; i++) {
        const struct ppc_air_sta *s = &a->sta[i];

        if (!s->used) {
            continue;
        }
        /* Defence in depth (rule 24): the table holds pseudonyms only; an
         * entry that is not one is withheld, never written. */
        if (!ppc_air_is_pseudo(s->mac)) {
            (*withheld)++;
            continue;
        }
        for (j = ns; j > 0 && sta_before(s, sta[j - 1]); j--) {
            sta[j] = sta[j - 1];
        }
        sta[j] = s;
        ns++;
    }
    k_obj(w, "stations");
    k_u64(w, "total", ns);
    k_u64(w, "listed", ns < PPC_REPORT_STATIONS ? ns : PPC_REPORT_STATIONS);
    k_arr(w, "items");
    for (i = 0; i < ns && i < PPC_REPORT_STATIONS; i++) {
        const struct ppc_air_sta *s = sta[i];

        open_(w, '{');
        k_mac(w, "pseudonym", s->mac);
        k_bool(w, "randomised", s->randomised);
        key(w, "bssid");
        if (s->has_bssid) {
            v_mac(w, s->bssid);
        } else {
            v_null(w);
        }
        k_u64(w, "freq_mhz", s->freq);
        k_rssi(w, "rssi_last_dbm", s->rssi_last);
        k_rssi(w, "rssi_min_dbm", s->rssi_min);
        k_rssi(w, "rssi_max_dbm", s->rssi_max);
        k_u64(w, "frames", s->frames);
        k_u64(w, "bytes", s->bytes);
        k_u64(w, "probes", s->probes);
        k_u64(w, "joins", s->joins);
        k_u64(w, "leaves", s->leaves);
        k_u64(w, "first_ms", ms_of_us(in, s->first_us));
        k_u64(w, "last_ms", ms_of_us(in, s->last_us));
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
    for (i = 0; i < PPC_AIR_CHANS; i++) {
        const struct ppc_air_chan *x = &a->chans[i];

        if (!x->used) {
            continue;
        }
        for (j = nc; j > 0 && ch[j - 1]->freq > x->freq; j--) {
            ch[j] = ch[j - 1];
        }
        ch[j] = x;
        nc++;
    }
    k_arr(w, "channels");
    for (i = 0; i < nc; i++) {
        open_(w, '{');
        k_u64(w, "freq_mhz", ch[i]->freq);
        k_u64(w, "channel", ppc_air_freq_chan(ch[i]->freq));
        k_u64(w, "frames", ch[i]->frames);
        k_u64(w, "bytes", ch[i]->bytes);
        k_u64(w, "beacons", ch[i]->beacons);
        k_u64(w, "management", ch[i]->mgmt);
        k_u64(w, "data", ch[i]->data);
        k_u64(w, "airtime_us", ch[i]->airtime_us);
        k_u64(w, "dwell_ms", ch[i]->dwell_ms);
        k_rssi(w, "rssi_max_dbm", ch[i]->rssi_max);
        k_u64(w, "data_retries", ch[i]->retries);
        {
            unsigned said = 0;
            int says = ppc_air_chan_load(a, ppc_air_freq_chan(ch[i]->freq), &said);

            if (says >= 0) {
                k_u64(w, "says_busy_255", (unsigned)says);
            } else {
                k_null(w, "says_busy_255");
            }
            k_u64(w, "said_by", said);
        }
        close_(w, '}');
    }
    close_(w, ']');
    sec_air_facts(w, in, a);
    close_(w, '}');
}

/* ---- marks, their evidence and WHEN ------------------------------------------------------ */

static void obs_flags(struct jw *w, uint8_t f)
{
    static const char *const n[6] = { "own", "broadcast", "reply_would_pass", "routine", "unpaired", "ipv6" };
    unsigned i;

    k_arr(w, "flags");
    for (i = 0; i < 6; i++) {
        if (f & (1u << i)) {
            v_str(w, n[i]);
        }
    }
    close_(w, ']');
}

static void obs_row(struct jw *w, const struct ppc_report_in *in, const struct ppc_ev_obs *o)
{
    open_(w, '{');
    k_str(w, "kind", ppc_report_kind_id(o->kind));
    k_u64(w, "t_ms", o->t_ms);
    k_ref(w, in, "evidence", o->seq);
    obs_flags(w, o->flags);
    k_mac(w, "mac", o->mac);
    if (!(o->flags & PPC_EVF_V6)) {
        k_ip4(w, "ipv4", o->ip);
        k_ip4(w, "ipv4_2", o->ip2);
    } else {
        k_null(w, "ipv4");
        k_null(w, "ipv4_2");
    }
    if (o->kind >= PPC_EV_DHCP_DISCOVER && o->kind <= PPC_EV_DHCP_INFORM) {
        k_obj(w, "dhcp");
        k_u64(w, "xid", o->a);
        key(w, "lease_s");
        if (o->b) {
            v_u64(w, o->b);
        } else {
            v_null(w);
        }
        close_(w, '}');
    } else if (o->kind >= PPC_EV_DNS_QUERY && o->kind <= PPC_EV_DNS_FAILURE) {
        k_obj(w, "dns");
        k_u64(w, "id", o->a & 0xffffu);
        k_u64(w, "rcode", o->a >> 16);
        key(w, "answer_time_us");
        if (o->b) {
            v_u64(w, o->b);
        } else {
            v_null(w);
        }
        close_(w, '}');
    } else if (o->kind >= PPC_EV_AIR_BSS_NEW && o->kind <= PPC_EV_AIR_FACT) {
        k_obj(w, "air");
        k_u64(w, "freq_mhz", o->a >> 16);
        k_rssi(w, "rssi_dbm", (int8_t)(uint8_t)(o->a >> 8));
        k_u64(w, "subtype", o->a & 0xffu);
        k_u64(w, "code", o->kind == PPC_EV_AIR_FACT ? 0 : o->b);
        if (o->kind == PPC_EV_AIR_FACT) {
            k_str(w, "fact", ppc_air_fact_id(o->b));
        }
        close_(w, '}');
    }
    close_(w, '}');
}

static void window(struct jw *w, const struct ppc_report_in *in, const struct ppc_ev_side *s, unsigned side)
{
    static const char *const wf[5] = { "cut_start", "cut_stop", "open", "history_gone", "losses_record_incomplete" };
    unsigned lo = in->air ? PPC_EV_AIR_BSS_NEW : PPC_EV_DHCP_DISCOVER;
    unsigned hi = in->air ? PPC_EV_AIR_FACT : PPC_EV_DNS_FAILURE;
    unsigned i;

    open_(w, '{');
    k_str(w, "side", side ? "after" : "before");
    k_u64(w, "span_ms", s->span_ms);
    k_u64(w, "watched_s", s->watched_s);
    k_u64(w, "held_s", s->held_s);
    k_u64(w, "counted_only_s", s->shed_s);
    k_bool(w, "losses_known", !s->unknown);
    k_u64(w, "frames_lost", s->lost);
    k_u64(w, "frames_lost_near_edge", s->lost_near);
    key(w, "losses_unknown_from_ms");
    if (s->unknown) {
        v_u64(w, s->unknown_from_ms);
    } else {
        v_null(w);
    }
    k_arr(w, "flags");
    for (i = 0; i < 5; i++) {
        if (s->flags & (1u << i)) {
            v_str(w, wf[i]);
        }
    }
    close_(w, ']');
    k_obj(w, "counts");
    for (i = lo; i <= hi && i < PPC_EV_KINDS; i++) {
        k_u64(w, ppc_report_kind_id(i), s->count[i]);
    }
    close_(w, '}');
    k_u64(w, "observations_not_listed", s->more);
    k_arr(w, "observations");
    for (i = 0; i < s->nkept && i < PPC_EV_KEEP; i++) {
        obs_row(w, in, &s->kept[i]);
    }
    close_(w, ']');
    close_(w, '}');
}

static void when_pair(struct jw *w, const struct ppc_report_in *in, uint32_t id, unsigned pair)
{
    static const char *const nn[6] = { "unwatched", "loss", "undecided", "retries", "stopped", "unseen" };
    struct ppc_in_cmp cmp;
    unsigned metric;
    unsigned i;
    int final = in->intl->stopped != 0;
    int vis_done = 0;

    for (i = 0; i < PPC_IN_MARKS; i++) {
        if (in->intl->marks[i].id == id && in->intl->marks[i].done[pair]) {
            final = 1;
        }
    }
    open_(w, '{');
    k_str(w, "pair", pair ? "after_vs_before" : "before_vs_reference");
    k_bool(w, "final", final);
    k_arr(w, "comparisons");
    for (metric = 0; metric < PPC_INM_COUNT; metric++) {
        if (ppc_intel_compare(in->intl, id, pair, metric, &cmp) != 0) {
            continue;
        }
        if (!vis_done) {
            /* how much of the two windows was seen: the same for every
             * comparison of the pair, written with the first */
            vis_done = 1;
            open_(w, '{');
            k_str(w, "metric", "seeing");
            k_arr(w, "windows");
            for (i = 0; i < 2; i++) {
                const struct ppc_in_vis *v = &cmp.vis[i];

                open_(w, '{');
                k_str(w, "role", i ? "compared" : "reference");
                k_u64(w, "from_ms", v->from_ms);
                k_u64(w, "to_ms", v->to_ms);
                k_u64(w, "watched_s", v->watched_s);
                k_u64(w, "held_s", v->held_s);
                k_u64(w, "counted_only_s", v->shed_s);
                k_u64(w, "not_kept_s", v->gap_s);
                k_u64(w, "frames", v->frames);
                k_u64(w, "frames_lost_min", v->lost_lo);
                k_u64(w, "frames_lost_max", v->lost_hi);
                k_bool(w, "losses_known", v->loss_known);
                k_u64(w, "to_this_device", v->own_in);
                k_u64(w, "from_this_device", v->own_out);
                close_(w, '}');
            }
            close_(w, ']');
            close_(w, '}');
        }
        /* Observation-only (docs/apps/PACKETSHARK.md §4e): the figures,
         * the evidence's quality and why it may not suffice; no verdict. */
        open_(w, '{');
        k_str(w, "metric", ppc_in_metric_id(cmp.metric));
        k_str(w, "quality", ppc_in_quality_id(cmp.quality));
        k_str(w, "reason", ppc_in_reason_id(cmp.reason));
        k_arr(w, "notes");
        for (i = 0; i < 6; i++) {
            if (cmp.notes & (1u << i)) {
                v_str(w, nn[i]);
            }
        }
        close_(w, ']');
        k_arr(w, "n");
        v_u64(w, cmp.n[0]);
        v_u64(w, cmp.n[1]);
        close_(w, ']');
        k_arr(w, "k");
        v_u64(w, cmp.k[0]);
        v_u64(w, cmp.k[1]);
        close_(w, ']');
        k_arr(w, "stat");
        v_u64(w, cmp.stat[0]);
        v_u64(w, cmp.stat[1]);
        close_(w, ']');
        k_arr(w, "undecided");
        v_u64(w, cmp.undecided[0]);
        v_u64(w, cmp.undecided[1]);
        close_(w, ']');
        k_arr(w, "evidence");
        for (i = 0; i < PPC_IN_REFS; i++) {
            if (cmp.refs[i]) {
                v_ref(w, in, cmp.refs[i]);
            }
        }
        close_(w, ']');
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
}

static void sec_marks(struct jw *w, const struct ppc_report_in *in)
{
    static const char *const edge[3] = { "read_at_mark", "counted_after", "unknown" };
    uint32_t first = 0;
    uint32_t last = 0;
    uint32_t id;
    unsigned held;

    if (!in->ev) {
        k_null(w, "marks");
        return;
    }
    held = ppc_evid_ids(in->ev, &first, &last);
    k_obj(w, "marks");
    k_u64(w, "total", last);
    k_u64(w, "listed", held);
    k_arr(w, "items");
    for (id = first; held > 0 && id != 0 && id <= last; id++) {
        const struct ppc_ev_mark *m = ppc_evid_get(in->ev, id);
        unsigned s;

        if (!m) {
            continue;
        }
        open_(w, '{');
        k_u64(w, "id", m->id);
        k_u64(w, "at_ms", m->at_ms);
        k_utc(w, "at_utc", in->clock_set ? m->wall_s : 0);
        k_str(w, "state", ppc_state_name((enum ppc_state)m->state));
        k_ref(w, in, "newest_packet", m->seq);
        k_obj(w, "loss_at_mark");
        k_str(w, "kind", m->edge < 3 ? edge[m->edge] : "unknown");
        k_u64(w, "frames_lost", m->edge == PPC_EV_EDGE_COUNTED ? m->edge_lost : 0);
        key(w, "from_ms");
        if (m->edge != PPC_EV_EDGE_NONE) {
            v_u64(w, m->edge_from_ms);
        } else {
            v_null(w);
        }
        key(w, "to_ms");
        if (m->edge == PPC_EV_EDGE_COUNTED) {
            v_u64(w, m->edge_to_ms);
        } else {
            v_null(w);
        }
        close_(w, '}');
        k_arr(w, "windows");
        for (s = 0; s < 2; s++) {
            window(w, in, &m->side[s], s);
        }
        close_(w, ']');
        if (in->intl && !in->air) {
            k_arr(w, "when");
            when_pair(w, in, m->id, 1);
            when_pair(w, in, m->id, 0);
            close_(w, ']');
        } else {
            k_null(w, "when");
        }
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
}

/* ---- the record --------------------------------------------------------------------------- */

/* ---- PORT (schema version 3; docs/apps/packetshark/PORT.md §6) ------------------------- */

static const char *const port_kind_id[PPC_PK_COUNT] = {
    "none",          "ipv6_second_router", "ipv6_routers_disagree", "ipv6_router_lifetime_zero",
    "dhcpv6_second_server", "ipv6_address_claimed_twice", "ipv6_dad_for_claimed_address",
    "stp_root_changed", "stp_topology_change", "stp_more_than_one_bridge", "neighbour_changed",
    "more_than_one_switch", "neighbour_left", "vlan_advertisements_disagree", "tagged_frames_seen",
    "dot1x_asked", "dot1x_failure", "ipv6_probed_address_in_use", "ipv6_neighbour_not_heard", "ipv6_router_not_heard",
    "ipv6_redirect", "dot1x_two_authenticators", "dot1x_success", "dot1x_traffic_without_answer", "macsec_key_agreement",
};

static void cap_words(struct jw *w, const char *k, uint16_t caps)
{
    static const char *const word[11] = { "other",  "repeater", "bridge", "wlan_ap", "router", "telephone",
                                          "docsis", "station",  "c_vlan", "s_vlan",  "tpmr" };
    unsigned i;

    k_arr(w, k);
    for (i = 0; i < 11u; i++) {
        if (caps & (1u << i)) {
            v_str(w, word[i]);
        }
    }
    close_(w, ']');
}

static void k_text(struct jw *w, const char *k, const char *s)
{
    if (s && *s) {
        k_str(w, k, s);
    } else {
        k_null(w, k);
    }
}

static void port_poe(struct jw *w, uint8_t poe, uint8_t cls, uint16_t req_dw, uint16_t alloc_dw)
{
    k_obj(w, "power");
    k_bool(w, "advertised", (poe & PPC_POE_ADVERTISED) != 0);
    k_bool(w, "pse", (poe & PPC_POE_PSE) != 0);
    if (poe & PPC_POE_CLASS) {
        k_u64(w, "class", cls);
    } else {
        k_null(w, "class");
    }
    if (poe & PPC_POE_REQ) {
        k_u64(w, "requested_dw", req_dw);
    } else {
        k_null(w, "requested_dw");
    }
    if (poe & PPC_POE_ALLOC) {
        k_u64(w, "allocated_dw", alloc_dw);
    } else {
        k_null(w, "allocated_dw");
    }
    close_(w, '}');
}

static void sec_port(struct jw *w, const struct ppc_report_in *in, unsigned *names_withheld)
{
    static struct ppc_evt_port_nbr nb;
    static const char *const group[6] = { "stp", "pae", "lldp", "cdp", "pvst", "dhcpv6" };
    struct ppc_port_totals t;
    struct ppc_evt_port_stp st;
    struct ppc_evt_port_dot1x dx;
    struct ppc_evt_port_vlan vl;
    struct ppc_evt_port_rtr rt;
    struct ppc_evt_port_pfx pf;
    struct ppc_evt_port_d6 d6;
    struct ppc_evt_port_event ev;
    const char *ea;
    const char *eb;
    uint32_t i;
    unsigned j;

    if (in->air || !in->port) {
        k_null(w, "port");
        return;
    }
    ppc_port_totals(in->port, &t);
    k_obj(w, "port");
    k_bool(w, "memberships_tried", (t.joined & PPC_PJ_TRIED) != 0);
    k_arr(w, "groups_joined");
    for (j = 0; j < 6u; j++) {
        if (t.joined & (1u << j)) {
            v_str(w, group[j]);
        }
    }
    close_(w, ']');
    k_obj(w, "totals");
    k_u64(w, "lldp", t.lldp);
    k_u64(w, "cdp", t.cdp);
    k_u64(w, "bpdus", t.stp);
    k_u64(w, "bpdus_topology_change", t.stp_tc);
    k_u64(w, "eapol", t.eapol);
    k_u64(w, "eap_requests", t.eap_req);
    k_u64(w, "eap_failures", t.eap_fail);
    k_u64(w, "unparsed", t.bad);
    k_u64(w, "tagged_frames", t.tagged);
    k_u64(w, "untagged_frames", t.untagged);
    k_u64(w, "router_solicitations", t.rs);
    k_u64(w, "router_advertisements", t.ra);
    k_u64(w, "neighbor_solicitations", t.ns);
    k_u64(w, "neighbor_advertisements", t.na);
    k_u64(w, "dad_probes", t.dad);
    k_u64(w, "dhcpv6_messages", t.d6_msgs);
    k_u64(w, "dhcpv6_exchanges", t.d6_tx);
    k_u64(w, "dhcpv6_exchanges_replied", t.d6_complete);
    k_u64(w, "events_lost", t.events_lost);
    k_u64(w, "entries_replaced", t.replaced);
    k_u64(w, "times_unjudged", t.blinded);
    close_(w, '}');
    /* Neighbours: names only for infrastructure, or when the capture kept
     * FULL (rule 44). */
    k_arr(w, "neighbours");
    for (i = 0; i < PPC_PORT_WIRE_NBRS && ppc_port_nbr(in->port, i, &nb) == 0; i++) {
        int named = (nb.caps & PPC_CAP_INFRA) != 0 || in->keep == PPC_KEEP_FULL;

        open_(w, '{');
        k_str(w, "protocol", nb.proto == PPC_L2C_CDP ? "cdp" : "lldp");
        k_bool(w, "primary", (nb.nflags & PPC_PN_PRIMARY) != 0);
        k_bool(w, "infrastructure", (nb.caps & PPC_CAP_INFRA) != 0);
        k_text(w, "mac", nb.mac);
        cap_words(w, "capabilities", nb.caps);
        cap_words(w, "capabilities_enabled", nb.caps_on);
        if (named) {
            k_text(w, "system_name", nb.name);
            k_text(w, "chassis_id", nb.chassis);
            k_text(w, "port_id", nb.port);
            k_text(w, "port_description", nb.port_desc);
            k_text(w, "system_description", nb.sys_desc);
            k_text(w, "platform", nb.platform);
            k_text(w, "management_address", nb.mgmt);
            k_arr(w, "vlan_names");
            for (j = 0; j < nb.vlans_n && j < PPC_L2C_VLANS; j++) {
                open_(w, '{');
                k_u64(w, "vlan", nb.vlan_id[j]);
                k_text(w, "name", nb.vlan_name[j]);
                close_(w, '}');
            }
            close_(w, ']');
        } else {
            k_str(w, "names", "withheld");
            (*names_withheld)++;
        }
        if (nb.pvid) {
            k_u64(w, "port_vlan", nb.pvid);
        } else {
            k_null(w, "port_vlan");
        }
        if (nb.voice_vlan) {
            k_obj(w, "voice_vlan");
            k_u64(w, "vlan", nb.voice_vlan);
            k_u64(w, "priority", nb.voice_prio);
            k_u64(w, "dscp", nb.voice_dscp);
            close_(w, '}');
        } else {
            k_null(w, "voice_vlan");
        }
        port_poe(w, nb.poe, nb.poe_class, nb.poe_req_dw, nb.poe_alloc_dw);
        k_u64(w, "ttl_s", nb.ttl_s);
        k_bool(w, "shutdown", (nb.nflags & PPC_PN_SHUTDOWN) != 0);
        k_bool(w, "expired", (nb.nflags & PPC_PN_EXPIRED) != 0);
        k_bool(w, "changed", (nb.nflags & PPC_PN_CHANGED) != 0);
        k_u64(w, "frames", nb.count);
        k_u64(w, "first_ms", ms_of_us(in, nb.first_us));
        k_u64(w, "last_ms", ms_of_us(in, nb.last_us));
        k_ref(w, in, "evidence", nb.seq);
        close_(w, '}');
    }
    close_(w, ']');
    k_arr(w, "bridges");
    for (i = 0; i < PPC_PORT_WIRE_STP && ppc_port_stp(in->port, i, &st) == 0; i++) {
        open_(w, '{');
        k_text(w, "bridge", st.bridge);
        k_text(w, "root", st.root);
        k_u64(w, "root_cost", st.root_cost);
        k_u64(w, "port_id", st.port_id);
        k_str(w, "version", ppc_stp_version_word(st.version));
        k_bool(w, "pvst", st.pvst != 0);
        if (st.pvst_vlan) {
            k_u64(w, "pvst_vlan", st.pvst_vlan);
        } else {
            k_null(w, "pvst_vlan");
        }
        k_u64(w, "bpdus", st.count);
        k_u64(w, "topology_changes", st.tc);
        k_u64(w, "first_ms", ms_of_us(in, st.first_us));
        k_u64(w, "last_ms", ms_of_us(in, st.last_us));
        k_ref(w, in, "evidence", st.seq);
        close_(w, '}');
    }
    close_(w, ']');
    if (ppc_port_dot1x(in->port, &dx) == 0) {
        k_obj(w, "dot1x");
        k_u64(w, "frames", dx.frames);
        k_u64(w, "starts", dx.starts);
        k_u64(w, "logoffs", dx.logoffs);
        k_u64(w, "keys", dx.keys);
        k_u64(w, "requests", dx.requests);
        k_u64(w, "identity_requests", dx.id_requests);
        k_u64(w, "responses", dx.responses);
        k_u64(w, "successes", dx.successes);
        k_u64(w, "failures", dx.failures);
        k_u64(w, "sent_by_this_device", dx.own);
        k_arr(w, "methods_asked");
        for (j = 0; j < dx.methods_n && j < PPC_PORT_EAP_METHODS; j++) {
            v_str(w, ppc_eap_type_word(dx.method[j]));
        }
        close_(w, ']');
        k_text(w, "authenticator", dx.auth_mac);
        k_ref(w, in, "evidence", dx.seq);
        close_(w, '}');
    } else {
        k_null(w, "dot1x");
    }
    k_arr(w, "vlans_seen");
    for (i = 0; i < PPC_PORT_WIRE_VLANS && ppc_port_vlan(in->port, i, &vl) == 0; i++) {
        open_(w, '{');
        k_u64(w, "vlan", vl.vid);
        k_u64(w, "frames", vl.frames);
        k_u64(w, "priorities_mask", vl.prios);
        k_u64(w, "advertised_mask", vl.advertised);
        k_ref(w, in, "evidence", vl.seq);
        close_(w, '}');
    }
    close_(w, ']');
    k_obj(w, "ipv6");
    k_arr(w, "routers");
    for (i = 0; i < PPC_PORT_WIRE_RTRS && ppc_port_rtr(in->port, i, &rt) == 0; i++) {
        open_(w, '{');
        k_text(w, "address", rt.ip);
        k_text(w, "mac", rt.mac);
        k_bool(w, "managed", (rt.raflags & PPC_RA_M) != 0);
        k_bool(w, "other_config", (rt.raflags & PPC_RA_O) != 0);
        k_u64(w, "router_lifetime_s", rt.lifetime_s);
        k_u64(w, "mtu", rt.mtu);
        k_u64(w, "prefixes", rt.prefixes_n);
        k_text(w, "dns", rt.dns);
        k_bool(w, "disagrees", (rt.rflags & PPC_PR_CONFLICT) != 0);
        k_u64(w, "advertisements", rt.count);
        k_ref(w, in, "evidence", rt.seq);
        close_(w, '}');
    }
    close_(w, ']');
    k_arr(w, "prefixes");
    for (i = 0; i < PPC_PORT_WIRE_PFX && ppc_port_pfx(in->port, i, &pf) == 0; i++) {
        open_(w, '{');
        k_text(w, "prefix", pf.prefix);
        k_u64(w, "length", pf.len);
        k_bool(w, "on_link", (pf.pflags & PPC_PFX_L) != 0);
        k_bool(w, "autonomous", (pf.pflags & PPC_PFX_A) != 0);
        k_u64(w, "valid_s", pf.valid_s);
        k_u64(w, "preferred_s", pf.preferred_s);
        k_u64(w, "routers", pf.routers);
        k_ref(w, in, "evidence", pf.seq);
        close_(w, '}');
    }
    close_(w, ']');
    k_arr(w, "dhcpv6_servers");
    for (i = 0; i < PPC_PORT_WIRE_D6 && ppc_port_d6(in->port, i, &d6) == 0; i++) {
        open_(w, '{');
        k_u64(w, "duid_type", d6.duid_type);
        k_u64(w, "duid_length", d6.duid_len);
        k_text(w, "address", d6.ip);
        k_text(w, "mac", d6.mac);
        k_u64(w, "advertises", d6.advertises);
        k_u64(w, "replies", d6.replies);
        k_text(w, "dns", d6.dns);
        k_ref(w, in, "evidence", d6.seq);
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
    k_arr(w, "events");
    for (i = 0; i < PPC_PORT_WIRE_EVENTS && ppc_port_event(in->port, i, &ev) == 0; i++) {
        open_(w, '{');
        k_str(w, "kind", ev.kind < PPC_PK_COUNT ? port_kind_id[ev.kind] : "unknown");
        k_str(w, "severity", ev.sev == PPC_NS_WARN ? "warning" : "note");
        k_u64(w, "count", ev.count);
        k_u64(w, "first_ms", ms_of_us(in, ev.first_us));
        k_u64(w, "last_ms", ms_of_us(in, ev.last_us));
        /* A neighbour event's port ids and names only where rule 44 names
         * the neighbour, as the exports write them. */
        (void)ppc_port_event_names(in->port, in->keep == PPC_KEEP_FULL, &ev, &ea, &eb);
        k_text(w, "a", ea);
        k_text(w, "b", eb);
        k_text(w, "mac", ev.mac);
        k_text(w, "mac2", ev.mac2);
        k_u64(w, "v1", ev.v1);
        k_u64(w, "v2", ev.v2);
        k_ref(w, in, "evidence", ev.seq);
        k_ref(w, in, "evidence_earlier", ev.seq2);
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
}

/* ---- FLOW (schema version 4; docs/apps/packetshark/FLOW.md §4) ------------------------- */

/* An address FLOW formatted from a header (IPv4 dotted, IPv6 with colons):
 * written when it holds nothing but an address's characters, else null. */
static void k_addr(struct jw *w, const char *k, const char *s)
{
    size_t n = strnlen(s, PPC_ADDR_TEXT);
    size_t i;

    if (n == 0 || n >= PPC_ADDR_TEXT) {
        k_null(w, k);
        return;
    }
    for (i = 0; i < n; i++) {
        char c = s[i];

        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == '.' || c == ':')) {
            k_null(w, k);
            return;
        }
    }
    k_str(w, k, s);
}

static const char *flow_l4_word(uint8_t l4)
{
    switch (l4) {
    case 6:
        return "tcp";
    case 17:
        return "udp";
    case 1:
        return "icmp";
    case 58:
        return "icmpv6";
    default:
        return "other";
    }
}

/* The service a port is taken for: its number, its word, and that it is
 * inferred - a port says what usually runs there, not what a flow carries. */
static void k_service(struct jw *w, unsigned svc)
{
    k_obj(w, "service");
    k_u64(w, "id", svc);
    k_str(w, "word", ppc_flow_service_word(svc));
    k_bool(w, "inferred", 1);
    close_(w, '}');
}

static void flow_entry(struct jw *w, const struct ppc_report_in *in, const struct ppc_evt_flow_detail *d)
{
    static const char *const tcp_word[PPC_FT_COUNT] = { NULL,     "syn_sent", "syn_answered", "open",
                                                        "closing", "closed",   "reset" };
    const struct ppc_evt_flow_row *r = &d->row;
    int ports = r->l4 == 6 || r->l4 == 17;
    int ended = (r->flags & PPC_FF_ENDED) != 0;

    open_(w, '{');
    k_u64(w, "id", r->id);
    k_u64(w, "ip_version", r->ipv6 ? 6 : 4);
    k_u64(w, "l4", r->l4);
    k_str(w, "protocol", flow_l4_word(r->l4));
    k_service(w, r->service);
    k_addr(w, "a", r->a);
    key(w, "a_port");
    if (ports) {
        v_u64(w, r->a_port);
    } else {
        v_null(w);
    }
    k_addr(w, "b", r->b);
    key(w, "b_port");
    if (ports) {
        v_u64(w, r->b_port);
    } else {
        v_null(w);
    }
    /* a began it: SEEN (its SYN, or the first packet of a request seen
     * whole), INFERRED (the first packet seen, the ephemeral port), or not
     * known */
    k_str(w, "initiator_kind", (r->flags & PPC_FF_INIT_SEEN) ? "seen" : d->init_reason ? "inferred" : "unknown");
    k_u64(w, "bytes_ab", r->bytes_ab);
    k_u64(w, "bytes_ba", r->bytes_ba);
    k_u64(w, "packets_ab", r->pkts_ab);
    k_u64(w, "packets_ba", r->pkts_ba);
    k_u64(w, "first_ms", ms_of_us(in, r->first_us));
    k_u64(w, "last_ms", ms_of_us(in, r->last_us));
    k_u64(w, "active_s", d->active_s);
    k_str(w, "state", ended ? "ended" : "active");
    /* ended SEEN: FIN both ways or a reset; INFERRED: silent past
     * PPC_FLOW_IDLE_S */
    k_str(w, "ended_kind", !ended ? NULL : (r->tcp == PPC_FT_CLOSED || r->tcp == PPC_FT_RESET) ? "seen" : "inferred");
    k_str(w, "tcp_state", r->l4 == 6 && r->tcp < PPC_FT_COUNT ? tcp_word[r->tcp] : NULL);
    k_arr(w, "flags");
    if (r->flags & PPC_FF_OWN) {
        v_str(w, "this_device");
    }
    if (r->flags & PPC_FF_GROUP) {
        v_str(w, "group");
    }
    if (r->flags & PPC_FF_MIDSTREAM) {
        v_str(w, "midstream");
    }
    if (r->flags & PPC_FF_PARTIAL) {
        v_str(w, "partial");
    }
    if (r->flags & PPC_FF_RETRANS) {
        v_str(w, "retransmissions");
    }
    if (r->flags & PPC_FF_RESET) {
        v_str(w, "reset");
    }
    close_(w, ']');
    k_u64(w, "retransmissions", r->retrans);
    k_u64(w, "resets", r->resets);
    key(w, "handshake_us");
    if (d->handshake_us) {
        v_u64(w, d->handshake_us);
    } else {
        v_null(w);
    }
    k_u64(w, "peak_bps", d->peak_bps);
    k_obj(w, "evidence");
    k_ref(w, in, "first", d->first_seq);
    k_ref(w, in, "last", d->last_seq);
    k_ref(w, in, "syn", d->syn_seq);
    k_ref(w, in, "end", d->end_seq);
    close_(w, '}');
    close_(w, '}');
}

static void sec_flows(struct jw *w, const struct ppc_report_in *in)
{
    static struct ppc_evt_flow_row rows[PPC_REPORT_FLOWS];
    static struct ppc_evt_flow_talker tk[PPC_REPORT_TALKERS];
    static struct ppc_evt_flow_svc sv[PPC_SVC_COUNT];
    struct ppc_flow_totals t;
    struct ppc_flow_query q;
    uint32_t total = 0;
    uint32_t n = 0;
    uint32_t i;

    if (in->air || !in->flow) {
        k_null(w, "flows");
        return;
    }
    ppc_flow_totals(in->flow, &t);
    k_obj(w, "flows");
    /* What one interface sees (FLOW.md §1): this device's conversations and
     * other stations' broadcast and multicast; other stations' unicast only
     * through a mirror port. */
    k_str(w, "seen_here", "this_device_and_broadcast_multicast");
    k_str(w, "other_stations_unicast", "only_through_a_mirror_port");
    k_str(w, "counts", "as_seen_never_complete");
    k_obj(w, "totals");
    k_u64(w, "flows", t.flows);
    k_u64(w, "active", t.active);
    k_u64(w, "ended", t.ended);
    k_u64(w, "tcp", t.tcp);
    k_u64(w, "udp", t.udp);
    k_u64(w, "icmp", t.icmp);
    k_u64(w, "other_ip", t.other);
    k_u64(w, "this_device", t.own);
    k_u64(w, "between_others", t.others);
    k_u64(w, "group", t.group);
    k_u64(w, "flows_replaced", t.replaced);
    k_u64(w, "hosts", t.hosts);
    k_u64(w, "hosts_replaced", t.hosts_replaced);
    k_u64(w, "services", t.services);
    k_u64(w, "bytes", t.bytes);
    k_u64(w, "packets", t.packets);
    k_u64(w, "peak_bps", t.peak_bps);
    k_u64(w, "later_fragments", t.fragments);
    k_u64(w, "frames_in_no_flow", t.non_ip);
    k_u64(w, "addresses_named", t.names);
    k_u64(w, "times_unseen", t.blinded);
    close_(w, '}');
    /* The flows with the most bytes, in pages as the protocol asks them. */
    memset(&q, 0, sizeof(q));
    q.sort = PPC_FS_BYTES;
    while (n < PPC_REPORT_FLOWS) {
        uint32_t want = PPC_REPORT_FLOWS - n < PPC_FLOW_WIRE_ROWS ? PPC_REPORT_FLOWS - n : PPC_FLOW_WIRE_ROWS;
        uint32_t got;

        q.offset = n;
        q.count = want;
        got = ppc_flow_list(in->flow, &q, rows + n, want, &total);
        n += got < want ? got : want;
        if (got < want) {
            break;
        }
    }
    k_obj(w, "top");
    k_str(w, "by", "bytes");
    k_u64(w, "total", total);
    k_u64(w, "listed", n);
    k_arr(w, "items");
    for (i = 0; i < n; i++) {
        struct ppc_evt_flow_detail d;

        memset(&d, 0, sizeof(d));
        if (ppc_flow_get(in->flow, rows[i].id, &d, NULL, NULL) != 0) {
            d.row = rows[i]; /* its row alone, no evidence */
        }
        flow_entry(w, in, &d);
    }
    close_(w, ']');
    close_(w, '}');
    /* The top talkers, by bytes; no name (privacy.flow_names). */
    total = 0;
    n = ppc_flow_talkers(in->flow, PPC_FS_BYTES, tk, PPC_REPORT_TALKERS, &total);
    k_obj(w, "talkers");
    k_u64(w, "total", total);
    k_u64(w, "listed", n);
    k_arr(w, "items");
    for (i = 0; i < n && i < PPC_REPORT_TALKERS; i++) {
        open_(w, '{');
        k_addr(w, "address", tk[i].ip);
        k_bool(w, "this_device", (tk[i].flags & PPC_FTK_OWN) != 0);
        k_bool(w, "group", (tk[i].flags & PPC_FTK_GROUP) != 0);
        k_u64(w, "bytes_out", tk[i].bytes_out);
        k_u64(w, "bytes_in", tk[i].bytes_in);
        k_u64(w, "packets_out", tk[i].pkts_out);
        k_u64(w, "packets_in", tk[i].pkts_in);
        k_u64(w, "flows", tk[i].flows);
        k_u64(w, "peers", tk[i].peers);
        k_u64(w, "first_ms", ms_of_us(in, tk[i].first_us));
        k_u64(w, "last_ms", ms_of_us(in, tk[i].last_us));
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
    /* Every service seen, by bytes; each inferred. */
    total = 0;
    n = ppc_flow_services(in->flow, sv, PPC_SVC_COUNT, &total);
    k_arr(w, "services");
    for (i = 0; i < n && i < PPC_SVC_COUNT; i++) {
        open_(w, '{');
        k_u64(w, "id", sv[i].service);
        k_str(w, "word", ppc_flow_service_word(sv[i].service));
        k_bool(w, "inferred", 1);
        k_u64(w, "bytes", sv[i].bytes);
        k_u64(w, "packets", sv[i].packets);
        k_u64(w, "flows", sv[i].flows);
        k_u64(w, "permille", sv[i].permille);
        close_(w, '}');
    }
    close_(w, ']');
    close_(w, '}');
}

int ppc_report_write(const struct ppc_report_in *in, char *buf, size_t cap)
{
    static struct store_facts f;
    struct jw w;
    unsigned withheld = 0;
    unsigned names_withheld = 0;

    if (!buf || cap == 0) {
        return -1;
    }
    buf[0] = '\0';
    if (!in || !in->st || !stem_ok(in->stem)) {
        return -1;
    }
    memset(&w, 0, sizeof(w));
    w.b = buf;
    w.cap = cap;
    store_scan(in, &f);
    open_(&w, '{');
    k_str(&w, "schema", PPC_REPORT_SCHEMA);
    k_u64(&w, "schema_version", PPC_REPORT_VERSION);
    sec_session(&w, in);
    sec_capture(&w, in);
    sec_packets(&w, in, &f);
    sec_coverage(&w, in);
    sec_limitations(&w, in, &f);
    sec_findings(&w, in, &f);
    sec_ethernet(&w, in);
    sec_air(&w, in, &withheld);
    sec_port(&w, in, &names_withheld);
    sec_flows(&w, in);
    sec_marks(&w, in);
    /* What the record leaves out, said in the record. */
    k_obj(&w, "privacy");
    k_str(&w, "packet_text", "none");
    k_str(&w, "host_names", "withheld");
    /* FLOW (version 4): the names DNS answers gave its addresses stay in
     * the session; the record has the addresses alone */
    k_str(&w, "flow_names", "withheld");
    /* PORT (rule 44): the one text from a packet a record may hold */
    k_str(&w, "neighbour_names", in->keep == PPC_KEEP_FULL ? "names" : "infrastructure_only");
    k_u64(&w, "neighbour_names_withheld", names_withheld);
    k_str(&w, "network_names", !in->air ? "none" : in->keep == PPC_KEEP_FULL ? "names" : "pseudonyms");
    k_str(&w, "stations", in->air ? "pseudonyms" : "addresses");
    k_u64(&w, "stations_withheld", withheld);
    k_str(&w, "verdicts", "none");
    close_(&w, '}');
    close_(&w, '}');
    putc_(&w, '\n');
    if (w.bad || w.depth != 0) {
        buf[0] = '\0';
        return -1;
    }
    return (int)w.len;
}
