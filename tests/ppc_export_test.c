/*
 * PacketShark's exports (core/pocketpcap/ppc_export.c; EVIDENCE OUT,
 * docs/apps/packetshark/EVIDENCE.md §3; ADR-016 amendment 9).
 *
 * A capture in miniature - the store and every analysis, fed frame by frame
 * as the helper feeds them: the synthetic source's frames, then frames that
 * carry what must never leave (a DNS answer's name, an EAP identity, a
 * station's LLDP names and port ids) and an infrastructure neighbour whose
 * name needs quoting and escaping.
 *
 * What is checked: each scope resolves, or is refused (BADSCOPE), as
 * ppc_export.h says; its counts against the store read here (held, whole,
 * summary only, a finding's expired packets); a pcapng and a pcap read back
 * with the library's own readers hold `whole` packets, the pcapng's
 * comments PacketShark's own (the scope, the evidence it names, the gap
 * before its first packet); a CSV's leading "# " lines, its header, CRLF
 * records and RFC 4180 quoting; a report's HTML escaping and that it holds
 * no script and no external resource; the privacy rules in every format
 * (no DNS name, no EAP identity, no DHCP host name, a station neighbour's
 * names only under FULL, AIR stations by pseudonym and network names as the
 * file has them); the same bytes whatever the step's budget; EMPTY; a disk
 * that is full (NOSPACE) and a descriptor that cannot be written (IO); the
 * screens' titles of the events, as the app has them; a recording's two
 * tables (RECORDER: HISTORY, EVENTS), row by row against what its history
 * was fed, refused without one.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_air.h"
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_evid.h"
#include "pocketpcap/ppc_export.h"
#include "pocketpcap/ppc_flow.h"
#include "pocketpcap/ppc_hist.h"
#include "pocketpcap/ppc_net.h"
#include "pocketpcap/ppc_pcapfile.h"
#include "pocketpcap/ppc_pcapng.h"
#include "pocketpcap/ppc_port.h"
#include "pocketpcap/ppc_signals.h"
#include "pocketpcap/ppc_source.h"
#include "pocketpcap/ppc_stats.h"
#include "pocketpcap/ppc_store.h"
#include "ppc_portframes.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The app's titles (apps/packetshark/psk_net.c, psk_port.c), linked in so
 * the export's words are held equal to the screens'. */
const char *psk_net_event_title(unsigned kind);
const char *psk_port_event_title(unsigned kind);
const char *psk_diag_plural(unsigned diag);

static int failures;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failures++;
    }
}

#define NS 1000000000ull
#define WALL0 (1797350000ull * NS) /* 2026-12-15: a clock that was set */

/* ---- a capture in miniature ---------------------------------------------------------------- */

struct cap {
    struct ppc_store store;
    struct ppc_stats st;
    struct ppc_timebase tb;
    struct ppc_signals sig;
    struct ppc_net net;
    struct ppc_port *port;
    struct ppc_flow *fl;
    struct ppc_evid ev;
    struct ppc_air air;
    int is_air;
    unsigned keep;
    uint64_t ns;
    int self_set;
    struct ppc_export_view v;
};

static struct fb F;
static uint8_t B[4096];

static void feed(struct cap *c, const uint8_t *d, uint32_t n, uint8_t pkttype, uint64_t step_ns)
{
    struct ppc_frame f = { d, n, n, WALL0 + c->ns + step_ns, pkttype };
    struct ppc_record r;
    uint32_t seq = c->store.last_seq + 1u;
    uint32_t pay;
    unsigned b;

    c->ns += step_ns;
    if (c->is_air) {
        struct ppc_air_frame af;

        ppc_air_decode(&c->air, d, n, n, &r, &af);
        r.rel_ns = ppc_timebase_rel(&c->tb, f.ts_ns);
        ppc_air_account(&c->air, &r, &af, seq, r.rel_ns);
        ppc_store_add(&c->store, &r, af.bytes, c->keep == PPC_KEEP_FULL ? af.len : af.keep_headers);
        ppc_stats_frame(&c->st, r.cls, r.wire_len, PPC_FATE_STORED);
        return;
    }
    pay = ppc_decode(&f, &r);
    r.rel_ns = ppc_timebase_rel(&c->tb, f.ts_ns);
    if ((r.flags & PPC_F_OUT) && !c->self_set && n >= 12) {
        c->self_set = 1;
        ppc_port_set_self(c->port, d + 6);
        ppc_flow_set_self(c->fl, d + 6);
    }
    r.signal = ppc_signals_frame(&c->sig, &r, r.info == PPC_INFO_TCP ? ppc_tcp_payload_len(d, n, pay) : 0, seq);
    for (b = 0; b < PPC_SIGNAL_COUNT; b++) {
        c->st.signals[b] += (r.signal >> b) & 1u;
    }
    ppc_net_frame(&c->net, &r, d, n, pay, seq);
    ppc_port_frame(c->port, &r, d, n, pay, seq);
    ppc_flow_frame(c->fl, &r, d, n, pay, seq);
    ppc_store_add(&c->store, &r, d, ppc_store_len(&r, pay, n, c->keep));
    ppc_stats_frame(&c->st, r.cls, r.wire_len, PPC_FATE_STORED);
}

static void feed_fb(struct cap *c, uint8_t pkttype)
{
    feed(c, F.b, F.n, pkttype, 1000000u);
}

static void lldp(struct cap *c, unsigned src, const char *port, const char *name, const char *desc, uint16_t caps)
{
    struct pf_lldp x;

    memset(&x, 0, sizeof(x));
    x.src = src;
    x.chassis = src;
    x.port = port;
    x.ttl = 120;
    x.name = name;
    x.port_desc = desc;
    x.caps = caps;
    x.caps_on = caps;
    x.mgmt4 = src;
    pf_lldp_frame(&F, &x);
    feed_fb(c, PPC_PKT_UNKNOWN);
}

static void view_of(struct cap *c)
{
    struct ppc_export_view *v = &c->v;

    memset(v, 0, sizeof(*v));
    v->store = &c->store;
    v->st = &c->st;
    v->tb = &c->tb;
    v->sig = c->is_air ? NULL : &c->sig;
    v->net = c->is_air ? NULL : &c->net;
    v->port = c->is_air ? NULL : c->port;
    v->flow = c->is_air ? NULL : c->fl;
    v->ev = &c->ev;
    v->airt = c->is_air ? &c->air : NULL;
    v->keep = c->keep;
    v->air = c->is_air;
    v->iface = "eth0";
    v->live = 0;
    v->cfilter = PPC_CFILTER_ALL;
    v->losses_known = 1;
    v->start_wall_s = WALL0 / NS;
    v->stop_wall_s = (WALL0 + c->ns) / NS + 1u;
    v->duration_ms = c->ns / 1000000u;
    v->source = "capture-20261215-101500.pcapng";
    v->version = "0.6.0";
}

static const uint8_t ME[4] = { 192, 0, 2, 10 };
static const uint8_t RESOLVER[4] = { 192, 0, 2, 53 };
static const uint8_t SERVER[4] = { 198, 51, 100, 7 };
static const uint8_t MAC_ME[6] = { 0x02, 0x00, 0x5e, 0x10, 0x00, 0x01 };
static const uint8_t MAC_GW[6] = { 0x02, 0x00, 0x5e, 0x10, 0x00, 0x02 };
static const char EAP_ID[] = "alice@corp.example.net";
static const char ODD_NAME[] = "core \"sw\", <script>rack</script> & 2";

/* An Ethernet capture: frames of the synthetic source, then the frames
 * that carry what an export must never write. */
static void eth_cap(struct cap *c, unsigned keep, uint32_t summaries, uint64_t ring, uint32_t frames)
{
    uint32_t i;
    uint32_t ip;
    uint32_t udp;

    memset(c, 0, sizeof(*c));
    c->keep = keep;
    c->port = ppc_port_new();
    c->fl = ppc_flow_new();
    check("eth: the tables allocate", ppc_store_init(&c->store, summaries, ring) == 0 &&
                                          ppc_signals_init(&c->sig, PPC_SIG_FLOWS) == 0 && ppc_net_init(&c->net) == 0 &&
                                          ppc_evid_init(&c->ev) == 0 && c->port && c->fl);
    ppc_stats_init(&c->st);
    ppc_timebase_init(&c->tb);
    ppc_evid_coverage(&c->ev, PPC_CFILTER_ALL, 0);
    ppc_flow_set_self(c->fl, MAC_ME);
    ppc_port_set_self(c->port, MAC_ME);
    c->self_set = 1;
    for (i = 0; i < frames; i++) {
        uint32_t n = ppc_synth_frame(i, 1, B);

        feed(c, B, n, PPC_PKT_UNKNOWN, 500000u);
        if (i == frames / 2) {
            uint32_t ms = (uint32_t)(c->ns / 1000000u);

            ppc_evid_tick(&c->ev, ms, PPC_EVS_WATCHED);
            ppc_evid_mark(&c->ev, ms, PPC_STATE_CAPTURING, c->store.last_seq, 0);
        }
    }
    /* a DNS answer that names a server, and a connection to it */
    fb_reset(&F);
    fb_eth(&F, MAC_ME, MAC_GW, 0x0800);
    ip = fb_ip4(&F, 17, RESOLVER, ME, 0, 1);
    udp = fb_udp(&F, 53, 40000);
    fb_dns(&F, 0x4242, 0x8180, "secret-name.example.net", 1, 1);
    fb_udp4_end(&F, ip, udp);
    feed_fb(c, PPC_PKT_HOST);
    fb_reset(&F);
    fb_eth(&F, MAC_GW, MAC_ME, 0x0800);
    ip = fb_ip4(&F, 6, ME, SERVER, 0, 2);
    fb_tcp(&F, 50123, 443, 1000, 0, PPC_TCP_SYN);
    fb_ip4_end(&F, ip);
    fb_pad(&F);
    feed_fb(c, PPC_PKT_OUTGOING);
    /* an EAP-Response/Identity a station sent */
    pf_eapol_frame(&F, 60, PPC_EAPOL_EAP, PPC_EAP_RESPONSE, 7, 1, EAP_ID, (uint32_t)strlen(EAP_ID), 0);
    feed_fb(c, PPC_PKT_UNKNOWN);
    /* a phone's LLDP, its port changed; and a switch whose name needs care */
    lldp(c, 60, "bobs-port-1", "phone-of-bob.example.net", "bob's desk", PPC_CAP_PHONE | PPC_CAP_STATION);
    lldp(c, 60, "bobs-port-2", "phone-of-bob.example.net", "bob's desk", PPC_CAP_PHONE | PPC_CAP_STATION);
    lldp(c, 70, "Te1/0/1", ODD_NAME, "uplink, \"A\"", PPC_CAP_BRIDGE);
    ppc_flow_tick(c->fl, c->ns + NS);
    ppc_evid_stop(&c->ev, (uint32_t)(c->ns / 1000000u), 0);
    view_of(c);
}

static void air_cap(struct cap *c, unsigned keep)
{
    uint8_t key[PPC_AIR_KEY] = { 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 1, 2, 3, 4, 5, 6 };
    uint32_t i;

    memset(c, 0, sizeof(*c));
    c->is_air = 1;
    c->keep = keep;
    check("air: the tables allocate", ppc_air_init(&c->air) == 0 && ppc_store_init(&c->store, 16384, 4u << 20) == 0 &&
                                          ppc_evid_init(&c->ev) == 0);
    ppc_air_set_key(&c->air, key);
    ppc_air_set_full(&c->air, keep == PPC_KEEP_FULL);
    ppc_stats_init(&c->st);
    ppc_timebase_init(&c->tb);
    for (i = 0; i < 8000; i++) {
        uint32_t n = ppc_synth_air_frame(i, 1, B);

        feed(c, B, n, PPC_PKT_UNKNOWN, 1000000u);
    }
    ppc_evid_stop(&c->ev, (uint32_t)(c->ns / 1000000u), 0);
    view_of(c);
}

static void cap_free(struct cap *c)
{
    ppc_store_free(&c->store);
    ppc_evid_free(&c->ev);
    if (c->is_air) {
        ppc_air_free(&c->air);
        return;
    }
    ppc_signals_free(&c->sig);
    ppc_net_free(&c->net);
    ppc_port_free(c->port);
    ppc_flow_free(c->fl);
}

/* ---- running an export ------------------------------------------------------------------------- */

static struct ppc_export X;
static char OUT[8u << 20];
static size_t OUTN;

static struct ppc_export_spec spec(unsigned scope, unsigned format, unsigned table, uint32_t id, const char *arg,
                                   const char *expr)
{
    struct ppc_export_spec xs;

    memset(&xs, 0, sizeof(xs));
    xs.scope = (uint8_t)scope;
    xs.format = (uint8_t)format;
    xs.table = (uint8_t)table;
    xs.id = id;
    snprintf(xs.arg, sizeof(xs.arg), "%s", arg ? arg : "");
    snprintf(xs.expr, sizeof(xs.expr), "%s", expr ? expr : "");
    return xs;
}

/* An export into a file of its own, read back into OUT. Its begin code, or
 * -1 when a step or the end failed (X.err says why). */
static int run(struct cap *c, const struct ppc_export_spec *xs, uint32_t budget)
{
    FILE *f = tmpfile();
    int fd = f ? fileno(f) : -1;
    int rc;
    ssize_t r;

    OUTN = 0;
    OUT[0] = '\0';
    if (fd < 0) {
        return -2;
    }
    rc = ppc_export_begin(&X, &c->v, xs, fd);
    if (rc != PPC_XE_OK) {
        fclose(f);
        return rc;
    }
    while ((rc = ppc_export_step(&X, budget)) > 0) {
    }
    if (rc < 0 || ppc_export_finish(&X) != 0) {
        fclose(f);
        return -1;
    }
    r = pread(fd, OUT, sizeof(OUT) - 1, 0);
    OUTN = r > 0 ? (size_t)r : 0;
    OUT[OUTN] = '\0';
    fclose(f);
    return PPC_XE_OK;
}

static int has(const char *needle)
{
    return memmem(OUT, OUTN, needle, strlen(needle)) != NULL;
}

/* A pcapng's comments, every one, NUL-separated into C (the section's and
 * the packets'); how many packets; whether every block is whole. */
static char C[1u << 20];
static size_t CN;

static int walk(uint32_t *packets)
{
    const uint8_t *p = (const uint8_t *)OUT;
    size_t off = 0;

    CN = 0;
    *packets = 0;
    while (off + 12 <= OUTN) {
        uint32_t t;
        uint32_t len;
        uint32_t o;
        uint32_t end;

        memcpy(&t, p + off, 4);
        memcpy(&len, p + off + 4, 4);
        if (len < 12 || len % 4 || off + len > OUTN || memcmp(p + off + len - 4, &len, 4) != 0) {
            return -1;
        }
        o = t == 0x0A0D0D0Au ? 24u : 0u;
        if (t == 6u) {
            uint32_t cap;

            memcpy(&cap, p + off + 20, 4);
            o = 28u + ((cap + 3u) & ~3u);
            (*packets)++;
        }
        end = len - 4u;
        while (o && o + 4 <= end) {
            uint16_t code;
            uint16_t ol;

            memcpy(&code, p + off + o, 2);
            memcpy(&ol, p + off + o + 2, 2);
            if (code == 0) {
                break;
            }
            if (code == 1 && CN + ol + 1 < sizeof(C)) {
                memcpy(C + CN, p + off + o + 4, ol);
                CN += ol;
                C[CN++] = '\n';
            }
            o += 4u + ((ol + 3u) & ~3u);
        }
        off += len;
    }
    C[CN] = '\0';
    return off == OUTN ? 0 : -1;
}

static int comment(const char *needle)
{
    return memmem(C, CN, needle, strlen(needle)) != NULL;
}

/* OUT read back by the capture library (either format): its packets, and
 * whether it was pcapng. */
static uint32_t readback(int *ng)
{
    struct ppc_capfile cf;
    struct ppc_frame fr;
    FILE *f = tmpfile();
    uint32_t k = 0;

    *ng = -1;
    if (!f) {
        return 0;
    }
    memset(&cf, 0, sizeof(cf));
    if (fwrite(OUT, 1, OUTN, f) == OUTN && fflush(f) == 0 && lseek(fileno(f), 0, SEEK_SET) == 0 &&
        ppc_capfile_open_fd(&cf, dup(fileno(f))) == 0) {
        *ng = cf.ng;
        while (ppc_capfile_next(&cf, &fr) == 1) {
            k++;
        }
        ppc_capfile_close(&cf);
    }
    fclose(f);
    return k;
}

/* Every comment PacketShark's own: each line starts with its name. */
static int comments_own(void)
{
    const char *l = C;

    while (l < C + CN) {
        const char *e = memchr(l, '\n', (size_t)(C + CN - l));

        if (strncmp(l, "PacketShark: ", 13) != 0) {
            return 0;
        }
        l = e ? e + 1 : C + CN;
    }
    return 1;
}

/* The words that must never leave, in any file: a DNS answer's names, an
 * EAP identity, DHCP host names. */
static int leaks_names(const char *s, size_t n)
{
    static const char *const never[] = { "secret-name", "www.example.net", "api.example.net", "alice@", "corp.example",
                                         "desk-1",      "desk-2",          "desk-3" };
    size_t i;

    for (i = 0; i < sizeof(never) / sizeof(never[0]); i++) {
        if (memmem(s, n, never[i], strlen(never[i]))) {
            return 1;
        }
    }
    return 0;
}

/* ---- the scopes ----------------------------------------------------------------------------------- */

static uint32_t first_flow(struct cap *c, const char *b)
{
    struct ppc_evt_flow_row rows[24];
    struct ppc_flow_query q;
    uint32_t total = 0;
    uint32_t n;
    uint32_t i;

    memset(&q, 0, sizeof(q));
    q.count = 24;
    do {
        n = ppc_flow_list(c->fl, &q, rows, 24, &total);
        for (i = 0; i < n; i++) {
            if (!b || strcmp(rows[i].b, b) == 0) {
                return rows[i].id;
            }
        }
        q.offset += n;
    } while (n == 24);
    return 0;
}

static void test_scopes(struct cap *c)
{
    struct ppc_export_counts n;
    struct ppc_export_spec xs;
    const struct ppc_net_event *evs[PPC_NET_EVENTS];
    struct ppc_evt_port_event pe;
    char arg[48];
    uint32_t flow = first_flow(c, "198.51.100.80");
    uint32_t seq;
    uint32_t held = 0;
    uint32_t whole = 0;
    uint32_t dev = 0;
    uint32_t tm = 0;
    uint32_t fl = 0;
    uint32_t rst = 0;
    unsigned ne;
    int ok;

    for (seq = c->store.first_seq; seq <= c->store.last_seq; seq++) {
        const struct ppc_record *r = ppc_store_get(&c->store, seq);

        if (!r) {
            continue;
        }
        held++;
        whole += r->cap_len > 0 && ppc_store_has_bytes(&c->store, r);
        dev += r->l3 == PPC_L3_IPV4 && (memcmp(r->src, ME, 4) == 0 || memcmp(r->dst, ME, 4) == 0);
        tm += r->rel_ns >= c->ns - 2000000000ull && r->rel_ns < c->ns - 1000000000ull;
        fl += flow && ppc_flow_of(c->fl, r) == flow;
        rst += (r->signal & PPC_SIG_RST) != 0;
    }
    xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    check("ALL: every packet held, whole or summary only, none expired",
          ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets == held && n.whole == whole &&
              n.summary_only == held - whole && n.expired == 0);
    printf("     %u held, %u whole, first packet %u\n", (unsigned)held, (unsigned)whole, (unsigned)c->store.first_seq);
    check("the store turned: packets expired, some summary only", c->store.first_seq > 1 && whole < held);
    xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, "tcp");
    check("no scope takes an expression of its own: BADSCOPE, never an export that leaves it out",
          ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE);
    xs = spec(PPC_XS_FLOW, PPC_XF_PCAPNG, 0, flow, NULL, NULL);
    check("FLOW: its packets, both ways, as flowof finds them",
          flow && ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets == fl && fl > 0 &&
              strstr(X.canon, "flow ") == X.canon);
    xs = spec(PPC_XS_FLOW, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE;
    xs = spec(PPC_XS_FLOW, PPC_XF_PCAPNG, 0, 999999u, NULL, NULL);
    check("FLOW: no id, or one the table does not hold, is BADSCOPE",
          ok && ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE);
    xs = spec(PPC_XS_DEVICE, PPC_XF_PCAPNG, 0, 0, "192.0.2.10", NULL);
    check("DEVICE by address: `host`, its packets either way",
          ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets >= dev && dev > 0 &&
              strcmp(X.canon, "host 192.0.2.10") == 0);
    xs = spec(PPC_XS_DEVICE, PPC_XF_PCAPNG, 0, 0, "02:00:5e:10:00:01", NULL);
    check("DEVICE by MAC: `mac`", ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets > 0 &&
                                      strcmp(X.canon, "mac 02:00:5e:10:00:01") == 0);
    xs = spec(PPC_XS_DEVICE, PPC_XF_PCAPNG, 0, 0, "router", NULL);
    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE;
    xs = spec(PPC_XS_DEVICE, PPC_XF_PCAPNG, 0, 0, "", NULL);
    check("DEVICE: no address, or one that is neither address nor MAC, is BADSCOPE",
          ok && ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE);
    /* the last two seconds but one: the oldest have left the buffer
     * (c->ns counts from the first packet's step, so rel_ns lags it by one) */
    xs = spec(PPC_XS_TIME, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    xs.from_ms = (c->ns - 2000000000ull) / 1000000u;
    xs.to_ms = (c->ns - 1000000000ull) / 1000000u;
    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK;
    printf("     time: %u held in it, counted %u, as \"%s\"\n", (unsigned)tm, (unsigned)n.packets, X.canon);
    check("TIME: from <= t < to since the first packet, as `time`",
          ok && n.packets == tm && tm > 0 && strncmp(X.canon, "time ", 5) == 0);
    /* a mark's window is on START's clock: the first packet came lead_ms
     * after START, so the same packets lie lead_ms later on it */
    c->v.lead_ms = 1500;
    xs.from_ms += 1500;
    xs.to_ms += 1500;
    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets == tm &&
         strstr(X.words, "after START") != NULL;
    xs.from_ms = 0;
    xs.to_ms = 1500;
    check("TIME: on START's clock, the first packet lead_ms after it; a window that ends before it holds none",
          ok && ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets == 0 &&
              strstr(X.words, "before the first packet") != NULL);
    c->v.lead_ms = 0;
    xs.from_ms = xs.to_ms;
    check("TIME: an interval that ends where it starts is BADSCOPE", ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE);
    ppc_store_pin(&c->store, c->store.last_seq - 3u);
    xs = spec(PPC_XS_PINNED, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    check("PINNED: the pinned packet", ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets == 1);
    ppc_store_unpin(&c->store, c->store.last_seq - 3u);
    check("PINNED: none pinned, none held", ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets == 0);
    xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, "sig:1", NULL);
    check("FINDING sig:1: `finding rst`, the held packets that carry it; those gone are expired",
          ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets == rst && rst > 0 &&
              n.expired == c->st.signals[1] - rst && n.expired > 0 && strcmp(X.canon, "finding rst") == 0);
    printf("     resets: %u held, %u gone\n", (unsigned)rst, (unsigned)n.expired);
    xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, "sig:rst", NULL);
    check("FINDING by the expression's name is the same", ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets == rst);
    xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, "sig:6", NULL);
    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE;
    xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, "everything", NULL);
    check("FINDING: a bit past six, or no source at all, is BADSCOPE",
          ok && ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE);
    ne = ppc_net_events(&c->net, evs, PPC_NET_EVENTS);
    check("the network made events to name", ne > 0);
    if (ne > 0) {
        const struct ppc_record *r = ppc_store_get(&c->store, evs[0]->seq);

        snprintf(arg, sizeof(arg), "net:%u:%u", (unsigned)evs[0]->kind, (unsigned)evs[0]->seq);
        xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, arg, NULL);
        check("FINDING net:<kind>:<seq>: the packet its evidence names, held or expired",
              ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets + n.expired == 1 && n.packets == (r != NULL));
        snprintf(arg, sizeof(arg), "net:%u:%u", (unsigned)evs[0]->kind, (unsigned)evs[0]->seq + 100000u);
        xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, arg, NULL);
        ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE;
        snprintf(arg, sizeof(arg), "net:99:%u", (unsigned)evs[0]->seq);
        xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, arg, NULL);
        check("FINDING net: an event the table does not hold, or a kind past the list, is BADSCOPE",
              ok && ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE);
    }
    ok = 0;
    for (seq = 0; ppc_port_event(c->port, seq, &pe) == 0; seq++) {
        if (pe.kind == PPC_PK_NBR_CHANGED) {
            ok = 1;
            break;
        }
    }
    check("PORT made the neighbour's change to name", ok);
    if (ok) {
        snprintf(arg, sizeof(arg), "port:%u:%u", (unsigned)pe.kind, (unsigned)pe.seq);
        xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, arg, NULL);
        check("FINDING port:<kind>:<seq>: its packet and the earlier one it is weighed against",
              ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.packets == 2 && X.nnamed == 2);
    }
    xs = spec(PPC_XS_COUNT, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE;
    xs = spec(PPC_XS_ALL, PPC_XF_COUNT, 0, 0, NULL, NULL);
    ok &= ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE;
    xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_COUNT, 0, NULL, NULL);
    check("a scope, a format or a table past the list is BADSCOPE",
          ok && ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE);
}

/* ---- the formats ------------------------------------------------------------------------------------- */

static void test_packets(struct cap *c)
{
    struct ppc_export_counts n;
    struct ppc_export_spec xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    uint32_t flow = first_flow(c, "198.51.100.80");
    uint32_t packets = 0;
    char want[128];
    int ng = 0;
    int ok;
    int rc;

    ppc_export_count(&X, &c->v, &xs, &n);
    rc = run(c, &xs, 1024);
    check("ALL pcapng: written, every block whole, its packets the whole ones",
          rc == PPC_XE_OK && walk(&packets) == 0 && packets == n.whole && X.done == n.whole && X.out.bytes == OUTN &&
              OUTN <= n.bytes);
    check("ALL pcapng: the section names the source, the scope, the filter, what left the buffer, the privacy rule",
          comment("PacketShark: EXPORT of capture-20261215-101500.pcapng") && comment("PacketShark: scope: ALL: every packet held") &&
              comment("PacketShark: filter: none") && comment(" packets of this capture left the buffer before this file was written: not in it") &&
              comment("of the scope had their bytes leave the buffer (summary only): not in this file") &&
              comment("PacketShark: privacy: no comment holds text taken from a packet"));
    {
        /* before the first packet in the file: what expired, and the
         * packets after it whose bytes left first (SAVE counts them alike) */
        uint32_t before = c->store.first_seq - 1u;
        uint32_t seq;

        for (seq = c->store.first_seq; seq <= c->store.last_seq; seq++) {
            const struct ppc_record *r = ppc_store_get(&c->store, seq);

            if (r && r->cap_len > 0 && ppc_store_has_bytes(&c->store, r)) {
                break;
            }
            before++;
        }
        snprintf(want, sizeof(want), "PacketShark: %u packets before this one are not in this file: they left the buffer\n",
                 (unsigned)before);
    }
    check("ALL pcapng: its first packet says what left the buffer before it, as SAVE's does", comment(want));
    check("ALL pcapng: its comments are PacketShark's own and name nothing a packet said",
          comments_own() && !leaks_names(C, CN) && !memmem(C, CN, "phone-of-bob", 12) && comment("PacketShark: MARK 1 \xc2\xb7 "));
    check("ALL pcapng: the capture library reads back as many packets", readback(&ng) == n.whole && ng);
    xs.format = PPC_XF_PCAP;
    ppc_export_count(&X, &c->v, &xs, &n);
    rc = run(c, &xs, 1024);
    check("ALL pcap: written, its size the estimate exactly (24 + 16 a packet + its bytes)",
          rc == PPC_XE_OK && X.out.bytes == OUTN && OUTN == n.bytes && X.done == n.whole);
    check("ALL pcap: the capture library reads back as many packets, classic", readback(&ng) == n.whole && !ng);
    /* FLOW: the evidence it names (the connection fed last: its one packet
     * is its first, its SYN and its last, and the buffer still holds it) */
    flow = first_flow(c, "198.51.100.7");
    xs = spec(PPC_XS_FLOW, PPC_XF_PCAPNG, 0, flow, NULL, NULL);
    rc = run(c, &xs, 64);
    snprintf(want, sizeof(want),
             "PacketShark: evidence \xc2\xb7 FLOW %u \xc2\xb7 FIRST PACKET \xc2\xb7 SYN \xc2\xb7 LAST PACKET\n",
             (unsigned)flow);
    ok = flow && rc == PPC_XE_OK && walk(&packets) == 0 && packets == 1 && comment(want) && comments_own();
    check("FLOW pcapng: its packet named as the evidence it is (first, SYN, last)", ok);
    if (!ok) {
        printf("     flow %u, %u packets, comments:\n%s", (unsigned)flow, (unsigned)packets, C);
    }
    /* FINDING sig: every packet is the evidence; the gone ones said first */
    xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, "sig:1", NULL);
    ppc_export_count(&X, &c->v, &xs, &n);
    rc = run(c, &xs, 7);
    snprintf(want, sizeof(want), "PacketShark: %u packets this finding names left the buffer: not in this file",
             (unsigned)n.expired);
    check("FINDING pcapng: its expired packets said in the section and before its first packet, each packet its evidence",
          rc == PPC_XE_OK && walk(&packets) == 0 && packets == n.whole && comment(want) &&
              comment("PacketShark: evidence \xc2\xb7 FINDING CONNECTION RESET") &&
              comment("of the scope before this one are not in this file: they left the buffer") && X.omitted == n.summary_only + n.expired);
    /* the same bytes whatever the budget */
    xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    run(c, &xs, 1);
    {
        static char first[8u << 20];
        size_t fn = OUTN;

        memcpy(first, OUT, OUTN);
        run(c, &xs, 100000);
        check("the same file a packet a step or all at once (no clock read, nothing but the tables)",
              fn == OUTN && memcmp(first, OUT, OUTN) == 0);
    }
}

static void test_tables(struct cap *c, int full)
{
    /* the buffer's; a recording's are test_recording()'s */
    static const char *const tables[PPC_XT_SERVICES + 1] = { "FLOWS", "TALKERS", "DEVICES", "FINDINGS", "PORT", "SERVICES" };
    struct ppc_export_spec xs;
    struct ppc_export_counts n;
    char what[160];
    unsigned t;
    int rc;

    for (t = 0; t <= PPC_XT_SERVICES; t++) {
        const char *h;
        const char *body;
        int crlf = 1;
        size_t i;

        xs = spec(PPC_XS_ALL, PPC_XF_CSV, t, 0, NULL, NULL);
        ppc_export_count(&X, &c->v, &xs, &n);
        rc = run(c, &xs, 3);
        for (i = 0; i < OUTN; i++) {
            if (OUT[i] == '\n' && (i == 0 || OUT[i - 1] != '\r')) {
                crlf = 0;
            }
        }
        /* the leading lines, then the header */
        body = OUT;
        while (strncmp(body, "# ", 2) == 0 && strstr(body, "\r\n")) {
            body = strstr(body, "\r\n") + 2;
        }
        h = strstr(OUT, "# kinds: ADVERTISED = ");
        snprintf(what, sizeof(what), "%s %s CSV: %u rows, '# ' lines then the header, CRLF records, the kinds said, no name a "
                                     "packet carried",
                 full ? "FULL" : "HEADERS", tables[t], (unsigned)n.rows);
        check(what, rc == PPC_XE_OK && n.rows > 0 && X.done == n.rows && strncmp(OUT, "# PacketShark ", 14) == 0 && h &&
                        h < body && strstr(body, ",kind,") != NULL && crlf && !leaks_names(OUT, OUTN) &&
                        !memchr(body, '#', OUTN - (size_t)(body - OUT)));
    }
    xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_PORT, 0, NULL, NULL);
    rc = run(c, &xs, 1000);
    check("PORT CSV: an infrastructure neighbour's name quoted as RFC 4180 says (quotes doubled, a comma inside)",
          rc == PPC_XE_OK && has(",\"core \"\"sw\"\", <script>rack</script> & 2\",") && has(",\"uplink, \"\"A\"\"\","));
    if (!full) {
        check("PORT CSV under HEADERS: a phone's names and port ids withheld (rule 44), and said so",
              !has("phone-of-bob") && !has("bobs-port") && !has("bob's desk") && has(",WITHHELD\r\n"));
    } else {
        check("PORT CSV under FULL: a phone's names written as the file has them", has("phone-of-bob.example.net") &&
                                                                                       has("bobs-port-2"));
    }
    check("PORT CSV: 802.1X by its counts, never an identity", has("802.1X,SEEN,EAPOL,") && !has("alice"));
    xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_FINDINGS, 0, NULL, NULL);
    rc = run(c, &xs, 1000);
    check(full ? "FINDINGS CSV under FULL: the neighbour's change names its ports"
               : "FINDINGS CSV under HEADERS: the neighbour's change names no port id of a phone",
          rc == PPC_XE_OK && has("PORT,THE NEIGHBOUR CHANGED,SEEN,") && (full ? has("bobs-port") : !has("bobs-port") && has(",withheld,")));
    xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_FLOWS, 0, NULL, NULL);
    rc = run(c, &xs, 1000);
    check("FLOWS CSV: the connection to the named server by its address alone",
          rc == PPC_XE_OK && has(",192.0.2.10,50123,198.51.100.7,443,HTTPS,INFERRED,") && !has("secret"));
    xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_TALKERS, 0, NULL, NULL);
    rc = run(c, &xs, 1000);
    check("TALKERS CSV: the named server by its address alone", rc == PPC_XE_OK && has("\r\n198.51.100.7,SEEN,") && !has("secret"));
    xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_DEVICES, 0, NULL, NULL);
    rc = run(c, &xs, 1000);
    check("DEVICES CSV: no DHCP host name", rc == PPC_XE_OK && has("\r\n02:00:5e:10:00:01,SEEN,") && !has("desk-"));
    /* the report */
    xs = spec(PPC_XS_ALL, PPC_XF_REPORT, 0, 0, NULL, NULL);
    rc = run(c, &xs, 5);
    check(full ? "FULL REPORT: standalone HTML, every text escaped, no script, no external resource, no name a packet carried"
               : "HEADERS REPORT: standalone HTML, every text escaped, no script, no external resource, no name a packet carried",
          rc == PPC_XE_OK && strncmp(OUT, "<!DOCTYPE html>\n", 16) == 0 && has("</html>\n") && !has("<script") &&
              !has("http://") && !has("https://") && !has("@import") && !has("url(") && !has("<link") && !has("src=") &&
              has("core &quot;sw&quot;, &lt;script&gt;rack&lt;/script&gt; &amp; 2") && !leaks_names(OUT, OUTN));
    check("REPORT: its sections, ADVERTISED, SEEN and INFERRED on the statements, what it leaves out",
          has("<h2>The capture and its limits</h2>") && has("<h2>PORT</h2>") && has("<h2>NETWORK: devices</h2>") &&
              has("<h2>FLOWS: top conversations</h2>") && has("<h2>Talkers</h2>") && has("<h2>Services</h2>") &&
              has("<h2>Findings</h2>") && has("<h2>What this report leaves out, and why</h2>") &&
              has("<span class=\"k ADVERTISED\">") && has("<span class=\"k SEEN\">") && has("<span class=\"k INFERRED\">"));
    check(full ? "REPORT under FULL: the phone named, as its file names it" : "REPORT under HEADERS: the phone's names withheld",
          full ? has("phone-of-bob") : !has("phone-of-bob") && !has("bobs-port") && !has("bob&#39;s desk"));
    snprintf(what, sizeof(what), "     report %u bytes, %u rows", (unsigned)OUTN, (unsigned)X.done);
    puts(what);
}

/* ---- a recording's tables (RECORDER) --------------------------------------------------------- */

static struct ppc_rj_rec *rec(unsigned type)
{
    static struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = (uint8_t)type;
    return &r;
}

/* Three files of ten seconds each and a bit: the first removed, then one
 * kept, then HOLD, packets the card was behind for, and four seconds more. */
static struct ppc_hist *recording(uint64_t wall_ns)
{
    struct ppc_hist *h = ppc_hist_new();
    struct ppc_rj_rec *r = rec(PPC_RJ_SESSION);
    uint32_t i;

    r->u.session.start_wall_ns = wall_ns;
    r->u.session.limit_s = 3600;
    r->u.session.budget = 1u << 28;
    r->u.session.cfilter = PPC_CFILTER_NOSELF;
    r->u.session.live = 1;
    snprintf(r->u.session.iface, sizeof(r->u.session.iface), "eth0");
    ppc_hist_feed(h, r);
    for (i = 0; i < 5; i++) {
        r = rec(PPC_RJ_BUCKET);
        r->u.bucket.index = i;
        r->u.bucket.frames = 100u + i;
        r->u.bucket.bytes = 64000u + i;
        r->u.bucket.cls_bytes[PPC_CLASS_TCP] = 60000u + i;
        r->u.bucket.cls_bytes[PPC_CLASS_OTHER] = 4000;
        r->u.bucket.peak_bytes = 9000;
        r->u.bucket.peak_frames = 31;
        r->u.bucket.written = i < 2 ? 100u + i : i == 3 ? 63 : 0;
        r->u.bucket.held = i == 2 ? 102 : 0;
        r->u.bucket.unwritten = i == 3 ? 40 : 0;
        r->u.bucket.shed = i == 4 ? 104 : 0;
        r->u.bucket.kdrop = 5;
        r->u.bucket.ifdrop = 2;
        r->u.bucket.findings[0] = 3;
        r->u.bucket.findings[5] = 1;
        r->u.bucket.flows_active = 7;
        r->u.bucket.flows_new = 4;
        r->u.bucket.flags = i == 4 ? PPC_RJB_SHORT | PPC_RJB_LOSS_UNKNOWN : 0;
        ppc_hist_feed(h, r);
    }
    r = rec(PPC_RJ_EVENT);
    r->u.event = (struct ppc_rj_event){ .id = 3, .t_ms = 4500, .first_ms = 4100, .count = 2, .seq = 41, .seq2 = 17, .src = PPC_RJ_SRC_NET,
                                        .kind = PPC_NK_ARP_DUPLICATE, .sev = PPC_NS_WARN, .a = "192.0.2.10",
                                        .mac = "02:00:5e:10:00:01", .mac2 = "02:00:5e:10:00:02" };
    ppc_hist_feed(h, r);
    r = rec(PPC_RJ_EVENT);
    r->u.event = (struct ppc_rj_event){ .id = 4, .t_ms = 12000, .first_ms = 12000, .count = 1, .seq = 130, .src = PPC_RJ_SRC_NET,
                                        .kind = PPC_NK_DHCP_NO_OFFER, .sev = PPC_NS_NOTE, .mac = "02:00:5e:10:00:03" };
    ppc_hist_feed(h, r);
    r = rec(PPC_RJ_EVENT);
    r->u.event = (struct ppc_rj_event){ .id = 5, .t_ms = 13000, .first_ms = 13000, .count = 1, .seq = 133, .src = PPC_RJ_SRC_PORT,
                                        .kind = PPC_PK_NBR_CHANGED, .sev = PPC_NS_NOTE, .a = "Gi1/0/14, \"A\"", .b = "withheld" };
    ppc_hist_feed(h, r);
    r = rec(PPC_RJ_MARK);
    r->u.mark.id = 1;
    r->u.mark.at_ms = 14000;
    ppc_hist_feed(h, r);
    r = rec(PPC_RJ_NOTE);
    r->u.note.note = PPC_RJN_HOLD_ON;
    r->u.note.t_ms = 20000;
    ppc_hist_feed(h, r);
    r = rec(PPC_RJ_NOTE);
    r->u.note.note = PPC_RJN_UNWRITTEN;
    r->u.note.t_ms = 33000;
    r->u.note.value = 40;
    ppc_hist_feed(h, r);
    r = rec(PPC_RJ_NOTE);
    r->u.note.note = PPC_RJN_CLOCK_STEP;
    r->u.note.t_ms = 34000;
    r->u.note.value = -2500;
    ppc_hist_feed(h, r);
    for (i = 0; i < 2; i++) {
        r = rec(PPC_RJ_SEG_CLOSE);
        r->u.seg = (struct ppc_rj_seg){ .n = i + 1u, .t0_ms = i * 10000u, .t1_ms = i ? 39000 : 9999, .first_seq = 1, .last_seq = 2,
                                        .packets = 2 };
        ppc_hist_feed(h, r);
    }
    r = rec(PPC_RJ_SEG_GONE);
    r->u.seg.n = 1;
    ppc_hist_feed(h, r);
    r = rec(PPC_RJ_END);
    r->u.end.t_ms = 44250;
    r->u.end.why = PPC_REC_END_LIMIT;
    ppc_hist_feed(h, r);
    return h;
}

/* The header row and everything after it. */
static const char *csv_body(void)
{
    const char *p = OUT;

    while (strncmp(p, "# ", 2) == 0 && strstr(p, "\r\n")) {
        p = strstr(p, "\r\n") + 2;
    }
    return p;
}

static unsigned fields(const char *row)
{
    unsigned n = 1;
    int q = 0;

    for (; *row && *row != '\r'; row++) {
        q ^= *row == '"';
        n += *row == ',' && !q;
    }
    return n;
}

/* Every record as wide as the header. */
static int even(const char *body, unsigned *rows)
{
    unsigned w = fields(body);
    const char *p = body;

    for (*rows = 0; p && *p; (*rows)++) {
        if (fields(p) != w) {
            return 0;
        }
        p = strstr(p, "\r\n");
        p = p ? p + 2 : NULL;
    }
    return 1;
}

static void test_recording(struct cap *c)
{
    struct ppc_export_spec xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_HISTORY, 0, NULL, NULL);
    struct ppc_export_spec ev = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_EVENTS, 0, NULL, NULL);
    struct ppc_export_counts n;
    struct ppc_hist *h = recording(1797408900ull * NS); /* 2026-12-16T08:15:00Z */
    struct ppc_hist *empty = ppc_hist_new();
    static char first[1u << 20];
    unsigned rows;
    size_t fn;
    int ok;
    uint32_t i;

    c->v.hist = NULL;
    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE && ppc_export_count(&X, &c->v, &ev, &n) == PPC_XE_BADSCOPE;
    c->v.hist = empty;
    check("HISTORY and EVENTS without a recording are BADSCOPE", ok && ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_BADSCOPE);
    c->v.hist = h;
    for (i = 1, ok = 1; i < PPC_XS_COUNT; i++) {
        struct ppc_export_spec a = spec(i, PPC_XF_CSV, PPC_XT_HISTORY, 1, "192.0.2.10", NULL);
        struct ppc_export_spec b = spec(i, PPC_XF_CSV, PPC_XT_EVENTS, 1, "sig:1", NULL);

        a.to_ms = b.to_ms = 5000;
        ok = ok && ppc_export_count(&X, &c->v, &a, &n) == PPC_XE_BADSCOPE && ppc_export_count(&X, &c->v, &b, &n) == PPC_XE_BADSCOPE;
    }
    check("and with any scope but ALL: they are the whole recording's", ok);

    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.rows == 5 && n.packets == 0;
    ok = run(c, &xs, 2) == PPC_XE_OK && ok && X.done == 5 && OUTN <= n.bytes;
    check("HISTORY CSV: a row a bucket, each as wide as the header", ok && even(csv_body(), &rows) && rows == 6 &&
                                                                         fields(csv_body()) == 32);
    check("HISTORY CSV: a removed bucket: START's clock and the wall, its counts, its busiest second, its drops, findings, flows, "
          "SUMMARY ONLY",
          has("\r\n0.000000,2026-12-16T08:15:00.000000Z,10.000000,SUMMARY ONLY,100,64000,60000,0,0,0,0,0,0,4000,9000,31,100,0,0,0,"
              "5,2,YES,4,3,0,0,0,0,1,7,4\r\n"));
    check("HISTORY CSV: KEPT, on HOLD, the card behind, counting only and shorter: each in its words",
          has("\r\n10.000000,2026-12-16T08:15:10.000000Z,10.000000,KEPT,101,") &&
              has("\r\n20.000000,2026-12-16T08:15:20.000000Z,10.000000,NOT RECORDED,102,64002,60002,0,0,0,0,0,0,4000,9000,31,0,0,0,102,") &&
              has("\r\n30.000000,2026-12-16T08:15:30.000000Z,10.000000,PARTLY,103,") && has(",9000,31,63,40,0,0,5,2,YES,") &&
              has("\r\n40.000000,2026-12-16T08:15:40.000000Z,4.250000,NOT RECORDED,104,") && has(",0,0,104,0,5,2,NO,"));
    check("HISTORY CSV: its lines say whose it is, when, why it ended, its filter, what a summary is and is not, whose clock",
          strncmp(OUT, "# PacketShark HISTORY table: EXPORT of ", 39) == 0 &&
              has("# scope: ALL: the whole recording, whatever stretch of it is open; filter: none\r\n") &&
              has("# recording: from 2026-12-16T08:15:00Z, 44.250000 s; its duration was reached\r\n") &&
              has("# limits: interface eth0, Ethernet\r\n") && has("# limits: capture filter: NOT MY SSH") &&
              has("It is not the packets") && has("A time in which nothing came is as the files around it\r\n") && has("seconds since START") && !has("left the buffer"));
    fn = OUTN;
    memcpy(first, OUT, OUTN);
    run(c, &xs, 100000);
    check("HISTORY CSV: the same a row a step or all at once", fn == OUTN && memcmp(first, OUT, OUTN) == 0);

    ok = ppc_export_count(&X, &c->v, &ev, &n) == PPC_XE_OK && n.rows == 7;
    ok = run(c, &ev, 1) == PPC_XE_OK && ok && X.done == 7 && OUTN <= n.bytes;
    check("EVENTS CSV: a row an occurrence, each as wide as the header", ok && even(csv_body(), &rows) && rows == 8 &&
                                                                             strncmp(OUT, "# PacketShark EVENTS table: ", 28) == 0);
    check("EVENTS CSV: the screens' title, SEEN, its severity, the state of its moment, its addresses and its two packets",
          has("\r\nNETWORK,TWO MACS CLAIM ONE ADDRESS,SEEN,WARNING,SUMMARY ONLY,4.500000,2026-12-16T08:15:04.500000Z,4.100000,"
              "2026-12-16T08:15:04.100000Z,2,3,192.0.2.10,,02:00:5e:10:00:01,02:00:5e:10:00:02,,41,17\r\n"));
    check("EVENTS CSV: an absence INFERRED; PORT's as journaled, quoted",
          has("\r\nNETWORK,DHCP DISCOVER NOT ANSWERED,INFERRED,NOTE,KEPT,12.000000,") &&
              has("\r\nPORT,THE NEIGHBOUR CHANGED,SEEN,NOTE,KEPT,13.000000,") && has(",\"Gi1/0/14, \"\"A\"\"\",withheld,,,,133,\r\n"));
    check("EVENTS CSV: a mark and the recorder's notes, of no kind, in time",
          has("\r\nMARK,MARK 1,,,KEPT,14.000000,") && has("\r\nRECORDING,HOLD BEGAN,,NOTE,NOT RECORDED,20.000000,") &&
              has("\r\nRECORDING,PACKETS NOT WRITTEN,,WARNING,PARTLY,33.000000,2026-12-16T08:15:33.000000Z,,,,,,,,,40 in a row: the "
                  "card was behind,,\r\n") &&
              has("\r\nRECORDING,THE CLOCK WAS STEPPED,,NOTE,PARTLY,34.000000,2026-12-16T08:15:34.000000Z,,,,,,,,,by -2500 ms,,\r\n") &&
              strstr(OUT, "MARK,MARK 1") < strstr(OUT, "HOLD BEGAN"));
    check("EVENTS CSV: its lines say what a row is and whose packet numbers they are", has("# kinds: ADVERTISED = ") &&
              has("epb_packetid") && has("at most once a minute") && !has("more were not kept"));
    ppc_hist_free(h);

    /* more events than a page, and than are kept; no clock */
    h = recording(0);
    c->v.hist = h;
    ppc_hist_free(empty);
    empty = ppc_hist_new();
    {
        struct ppc_rj_rec *r = rec(PPC_RJ_SESSION);

        ppc_hist_feed(empty, r);
        for (i = 0; i < 5000; i++) {
            r = rec(PPC_RJ_EVENT);
            r->u.event = (struct ppc_rj_event){ .id = i % 50u + 1u, .t_ms = i * 1000u, .first_ms = i % 50u * 1000u, .count = i / 50u + 1u,
                                                .src = PPC_RJ_SRC_NET, .kind = PPC_NK_ARP_MOVED };
            ppc_hist_feed(empty, r);
        }
    }
    run(c, &xs, 3);
    check("HISTORY CSV while the clock was not set: no UTC, and it says so", has("# recording: from a START while the clock was not set, ") &&
                                                                                 has("\r\n10.000000,,10.000000,KEPT,"));
    c->v.hist = empty;
    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_OK && n.rows == 0 && run(c, &xs, 3) == PPC_XE_EMPTY;
    ok = ok && run(c, &ev, 7) == PPC_XE_OK;
    {
        struct ppc_hist_info in;
        char want[64];

        ppc_hist_info(empty, &in);
        snprintf(want, sizeof(want), "# limits: %u more were not kept for want of room", (unsigned)in.events_lost);
        check("EVENTS CSV of a long recording: every occurrence kept, how many were not; HISTORY of one with no bucket is EMPTY",
              ok && even(csv_body(), &rows) && rows == in.events + 1u && X.done == in.events && in.events_lost > 2000 && has(want));
    }
    c->v.hist = NULL;
    ppc_hist_free(h);
    ppc_hist_free(empty);
}

static void test_refusals(struct cap *c)
{
    struct ppc_export_spec xs = spec(PPC_XS_TIME, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    int fd;

    xs.from_ms = 999000000ull;
    xs.to_ms = 999001000ull;
    check("EMPTY: a time with no packet, before a byte is written", run(c, &xs, 10) == PPC_XE_EMPTY && OUTN == 0);
    xs = spec(PPC_XS_PINNED, PPC_XF_REPORT, 0, 0, NULL, NULL);
    check("EMPTY: a report of no pinned packet", run(c, &xs, 10) == PPC_XE_EMPTY);
    xs = spec(PPC_XS_FLOW, PPC_XF_CSV, PPC_XT_PORT, first_flow(c, "198.51.100.80"), NULL, NULL);
    check("EMPTY: a table whose rows the scope does not touch", run(c, &xs, 10) == PPC_XE_EMPTY);
    fd = open("/dev/full", O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
        int rc;

        xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
        rc = ppc_export_begin(&X, &c->v, &xs, fd);
        while (rc == PPC_XE_OK && ppc_export_step(&X, 1024) > 0) {
        }
        check("a full disk: the step fails, NOSPACE, its errno kept",
              rc == PPC_XE_OK && (X.err == PPC_XE_NOSPACE || ppc_export_finish(&X) != 0) && X.err == PPC_XE_NOSPACE &&
                  X.out.err == ENOSPC && strcmp(ppc_export_err_code(X.err), "nospace") == 0);
        ppc_export_abort(&X);
        close(fd);
    }
    fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        int rc;

        xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_FLOWS, 0, NULL, NULL);
        rc = ppc_export_begin(&X, &c->v, &xs, fd);
        while (rc == PPC_XE_OK && ppc_export_step(&X, 1024) > 0) {
        }
        check("a descriptor that cannot be written: IO", rc == PPC_XE_OK && (ppc_export_finish(&X) != 0) && X.err == PPC_XE_IO &&
                                                             strcmp(ppc_export_err_code(X.err), "io") == 0);
        ppc_export_abort(&X);
        close(fd);
    }
    xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    check("a step before a descriptor is given fails, writing nothing",
          ppc_export_begin(&X, &c->v, &xs, -1) == PPC_XE_OK && ppc_export_step(&X, 10) < 0 && X.err == PPC_XE_IO);
    ppc_export_abort(&X);
}

static void test_air(int full)
{
    static struct cap a;
    static const char *const ssids[] = { "DOORS-LAB", "Cafe Guest", "Neighbour", "Library-OWE" };
    struct ppc_export_spec xs;
    struct ppc_export_counts n;
    char what[128];
    unsigned i;
    int names = 0;
    int real = 0;
    int rc;

    air_cap(&a, full ? PPC_KEEP_FULL : PPC_KEEP_HEADERS);
    xs = spec(PPC_XS_FINDING, PPC_XF_PCAPNG, 0, 0, "sig:0", NULL);
    rc = ppc_export_count(&X, &a.v, &xs, &n);
    xs = spec(PPC_XS_FLOW, PPC_XF_PCAPNG, 0, 1, NULL, NULL);
    check("AIR: no finding and no flow to name (BADSCOPE)", rc == PPC_XE_BADSCOPE &&
                                                               ppc_export_count(&X, &a.v, &xs, &n) == PPC_XE_BADSCOPE);
    for (i = 0; i < 2; i++) {
        xs = spec(PPC_XS_ALL, i ? PPC_XF_REPORT : PPC_XF_CSV, PPC_XT_DEVICES, 0, NULL, NULL);
        rc = run(&a, &xs, 50);
        for (unsigned s = 0; s < sizeof(ssids) / sizeof(ssids[0]); s++) {
            names += has(ssids[s]);
        }
        for (unsigned s = 0; s < 12; s++) {
            char m[24];

            snprintf(m, sizeof(m), "%02x:1b:5e:70:00:%02x", (s & 1u) ? 0x9a : 0x00, 0x10 + s);
            real += has(m);
        }
        snprintf(what, sizeof(what), "AIR %s %s: access points and stations, never a station's real address",
                 full ? "FULL" : "HEADERS", i ? "REPORT" : "DEVICES CSV");
        check(what, rc == PPC_XE_OK && has("ACCESS POINT") && has("STATION") && real == 0 && !has("<script"));
        if (!i) {
            check("AIR DEVICES CSV: every station by its pseudonym", has("\r\nSTATION,0e:") && !has("\r\nSTATION,02:") &&
                                                                       !has("\r\nSTATION,00:"));
        }
    }
    check(full ? "AIR under FULL: network names written as its file has them"
               : "AIR under HEADERS: network names only as the session's pseudonyms",
          full ? names > 0 : names == 0);
    xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    rc = run(&a, &xs, 1000);
    {
        uint32_t packets = 0;

        check("AIR pcapng: whole, no finding claimed", rc == PPC_XE_OK && walk(&packets) == 0 && packets > 0 &&
                                                          !comment("RETRANSMISSION") && !comment("CONNECTION RESET") &&
                                                          (full || comment("AIR: each network name is replaced")));
        if (!full) {
            names = 0;
            for (unsigned s = 0; s < sizeof(ssids) / sizeof(ssids[0]); s++) {
                names += has(ssids[s]);
            }
            check("AIR pcapng under HEADERS: the frames' network names pseudonymised, as SAVE writes them", names == 0);
        }
    }
    cap_free(&a);
}

/* ---- SHOWN is what the packet list shows ------------------------------------------------------ */

static struct ppc_view W;

/* The list as the helper makes it for f, and an export of it: the same
 * count, and the file's packets the list's, one for one and in order (by
 * time and length), but those whose bytes are gone. Returns the list's
 * count, or -1 and what differed. */
static int shown_same(struct cap *c, const struct ppc_filter *f, const char *what)
{
    static uint32_t id = 40;
    struct ppc_export_counts n;
    struct ppc_export_spec xs;
    struct ppc_capfile cf;
    struct ppc_frame fr;
    FILE *t;
    uint32_t i;
    uint32_t count;
    uint32_t k = 0;
    int rc;

    W.ctx.flow = c->is_air ? NULL : c->fl;
    ppc_view_set(&W, &c->store, ++id, PPC_SORT_TIME, f);
    ppc_view_prepare(&W, &c->store, 1);
    count = ppc_view_count(&W);
    c->v.view = &W;
    xs = spec(PPC_XS_SHOWN, PPC_XF_PCAPNG, 0, id, NULL, NULL);
    rc = ppc_export_count(&X, &c->v, &xs, &n);
    if (rc != PPC_XE_OK || n.packets != count) {
        printf("     %s: the list %u, the count %u (%d)\n", what, (unsigned)count, (unsigned)n.packets, rc);
        return -1;
    }
    if (n.whole == 0) {
        return run(c, &xs, 100) == PPC_XE_EMPTY ? (int)count : -1;
    }
    if (run(c, &xs, 77) != PPC_XE_OK || X.done != n.whole || !(t = tmpfile())) {
        return -1;
    }
    memset(&cf, 0, sizeof(cf));
    rc = -1;
    if (fwrite(OUT, 1, OUTN, t) == OUTN && fflush(t) == 0 && lseek(fileno(t), 0, SEEK_SET) == 0 &&
        ppc_capfile_open_fd(&cf, dup(fileno(t))) == 0) {
        rc = (int)count;
        for (i = 0; i < count && rc >= 0; i++) {
            const struct ppc_pin *pin = NULL;
            const struct ppc_record *r = ppc_view_record(&c->store, ppc_view_at(&W, i), &pin);

            if (!r || r->cap_len == 0 ||
                !(ppc_store_has_bytes(&c->store, r) || (f->pinned && (pin = ppc_store_pinned(&c->store, r->seq)) && pin->n == r->cap_len))) {
                continue;
            }
            if (ppc_capfile_next(&cf, &fr) != 1 || fr.ts_ns != ppc_timebase_wall(&c->tb, r->rel_ns) ||
                fr.wire_len != r->wire_len || fr.cap_len != r->cap_len) {
                printf("     %s: packet %u of the list is not the file's %u\n", what, (unsigned)r->seq, (unsigned)k);
                rc = -1;
            }
            k++;
        }
        if (rc >= 0 && (ppc_capfile_next(&cf, &fr) == 1 || k != n.whole)) {
            printf("     %s: the file holds more than the list\n", what);
            rc = -1;
        }
        ppc_capfile_close(&cf);
    }
    fclose(t);
    return rc;
}

static void expr_of(struct ppc_filter *f, const char *text)
{
    char why[64];
    uint32_t pos;

    if (ppc_expr_compile(text, &f->expr, &pos, why, sizeof(why)) != 0) {
        check("an expression of the test compiles", 0);
    }
}

static void test_shown(struct cap *c)
{
    struct ppc_export_counts n;
    struct ppc_export_spec xs;
    struct ppc_filter f;
    char t[PPC_VIEW_FTEXT];
    uint32_t held = c->store.last_seq - c->store.first_seq + 1u;
    uint32_t packets;
    unsigned k;
    int narrower = 0;
    int some = 0;
    int ok = 1;
    int r;

    memset(&f, 0, sizeof(f));
    ok = ppc_filter_none(&f) && shown_same(c, &f, "no filter") == (int)held && X.all;
    f.classes = PPC_CLASSES_ALL;
    check("SHOWN, nothing filtered: every packet held", ok && ppc_filter_none(&f) && shown_same(c, &f, "all") == (int)held);
    for (k = 0, ok = 1; k < PPC_CLASS_COUNT; k++) {
        f.classes = (uint8_t)(1u << k);
        r = shown_same(c, &f, ppc_class_name(k));
        ok &= r >= 0;
        narrower += r >= 0 && r < (int)held;
        some += r > 0;
    }
    check("SHOWN, each protocol choice: the list's packets, one for one, never more", ok && narrower == PPC_CLASS_COUNT && some >= 5);
    f.classes = (1u << PPC_CLASS_TCP) | (1u << PPC_CLASS_DNS);
    check("SHOWN, two protocols: either", shown_same(c, &f, "TCP or DNS") > 0);
    for (k = 1, ok = 1, some = 0; k < PPC_DIAG_COUNT; k++) {
        memset(&f, 0, sizeof(f));
        f.diag = (uint8_t)k;
        r = shown_same(c, &f, ppc_diag_plural(k));
        ok &= r >= 0 && r < (int)held;
        some += r > 0;
    }
    check("SHOWN, each diagnosis: the list's packets", ok && some >= 3);
    memset(&f, 0, sizeof(f));
    f.host_len = 6;
    memcpy(f.host, MAC_GW, 6);
    r = shown_same(c, &f, "a MAC");
    check("SHOWN, a MAC host: the list's packets (its ARP, as the list reads a MAC; the word `mac` would hold more)",
          r > 0 && r < (int)held);
    f.host_len = 4;
    memcpy(f.host, ME, 4);
    f.port = 443;
    f.classes = 1u << PPC_CLASS_TCP;
    f.signals = PPC_SIG_FINDINGS_ALL;
    check("SHOWN, an address, a port, a protocol and the findings at once", shown_same(c, &f, "four") >= 0);
    memset(&f, 0, sizeof(f));
    ok = ppc_flow_filter(c->fl, first_flow(c, "198.51.100.80"), &f) == 0 && shown_same(c, &f, "a flow") > 0;
    f.classes = 1u << PPC_CLASS_TCP;
    expr_of(&f, "port 443 or len < 100");
    check("SHOWN, a flow, then with a protocol and an expression over it", ok && shown_same(c, &f, "a flow and an expression") >= 0);
    memset(&f, 0, sizeof(f));
    f.classes = 1u << PPC_CLASS_TCP;
    f.host_len = 4;
    memcpy(f.host, ME, 4);
    f.diag = PPC_DIAG_TCP_SYN;
    expr_of(&f, "TCP and  port 443");
    ok = shown_same(c, &f, "all at once") > 0 && walk(&packets) == 0;
    check("the section says the list's filter: its chips, then its expression",
          ok && comment("PacketShark: scope: SHOWN: the packets the packet list shows") &&
              comment("PacketShark: filter: diagnosis CONNECTION ATTEMPTS; protocol TCP; host 192.0.2.10") &&
              comment("PacketShark: filter, and the expression: tcp and port 443"));
    xs = spec(PPC_XS_SHOWN, PPC_XF_CSV, PPC_XT_FLOWS, W.id, NULL, NULL);
    check("a table of SHOWN says the same filter", run(c, &xs, 100) == PPC_XE_OK &&
                                                       has("filter: diagnosis CONNECTION ATTEMPTS; protocol TCP; host "
                                                           "192.0.2.10; and the expression tcp and port 443\r\n"));
    xs = spec(PPC_XS_SHOWN, PPC_XF_PCAPNG, 0, W.id + 1u, NULL, NULL);
    ok = ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_VIEW && run(c, &xs, 10) == PPC_XE_VIEW && OUTN == 0;
    xs.id = 0;
    ok &= ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_VIEW;
    xs.id = W.id;
    c->v.view = NULL;
    ok &= ppc_export_count(&X, &c->v, &xs, &n) == PPC_XE_VIEW;
    check("SHOWN of another view than the helper's, of none, or without a list: refused (view), nothing written", ok);
    memset(&f, 0xff, sizeof(f));
    f.classes = 0x7f;
    f.host_len = 16;
    f.flow_alen = 16;
    f.diag = PPC_DIAG_TCP_RETRANS_UNSEEN;
    memset(&f.expr, 0, sizeof(f.expr));
    ppc_filter_text(&f, t, sizeof(t));
    check("the longest filter's words fit, whole", strlen(t) + 1u < sizeof(t) && strstr(t, ", IP protocol 255") != NULL);
    for (k = 0, ok = 1; k < PPC_DIAG_COUNT; k++) {
        ok &= strcmp(ppc_diag_plural(k), psk_diag_plural(k)) == 0;
    }
    check("the diagnoses' words are the list's (psk_diag_plural)", ok);
}

/* The PINNED list keeps a pinned packet after it left the buffer (D9), and
 * so does its export: the pin's own copy. */
static void test_old_pins(void)
{
    static struct cap c;
    struct ppc_export_counts n;
    struct ppc_export_spec xs;
    struct ppc_filter f;
    uint32_t i;
    int ok;

    eth_cap(&c, PPC_KEEP_HEADERS, 1024, 1u << 20, 900);
    ok = ppc_store_pin(&c.store, 12) == 0 && ppc_store_pin(&c.store, 700) == 0 && ppc_store_pin(&c.store, 30) == 0;
    for (i = 0; i < 600; i++) {
        lldp(&c, 1, "Gi1/0/14", "sw", "d", PPC_CAP_BRIDGE);
    }
    view_of(&c);
    check("two of three pinned packets left the buffer", ok && !ppc_store_get(&c.store, 12) && !ppc_store_get(&c.store, 30) &&
                                                             ppc_store_get(&c.store, 700));
    memset(&f, 0, sizeof(f));
    f.pinned = 1;
    check("SHOWN with PINNED: the three the list shows, the old ones from their pins", shown_same(&c, &f, "pinned") == 3 &&
                                                                                          X.cnt.whole == 3);
    f.classes = 0x7f & ~(1u << PPC_CLASS_UDP);
    check("and with a protocol beside it: as the list", shown_same(&c, &f, "pinned and a protocol") >= 0);
    xs = spec(PPC_XS_PINNED, PPC_XF_PCAP, 0, 0, NULL, NULL);
    check("PINNED: the same three, in capture order", ppc_export_count(&X, &c.v, &xs, &n) == PPC_XE_OK && n.packets == 3 &&
                                                          n.whole == 3 && n.expired == 0 && run(&c, &xs, 1) == PPC_XE_OK &&
                                                          X.done == 3 && readback(&ok) == 3 && ok == 0);
    memset(&f, 0, sizeof(f));
    expr_of(&f, "pinned");
    check("the word `pinned` in an expression reads the buffer, as its list does", shown_same(&c, &f, "the word") == 1);
    cap_free(&c);
}

static void test_words(void)
{
    unsigned k;
    int ok = 1;

    for (k = 0; k < PPC_NK_COUNT; k++) {
        ok &= strcmp(ppc_export_event_title(0, k), psk_net_event_title(k)) == 0;
    }
    for (k = 0; k < PPC_PK_COUNT; k++) {
        ok &= strcmp(ppc_export_event_title(1, k), psk_port_event_title(k)) == 0;
    }
    check("the events' titles are the screens' (psk_net_event_title, psk_port_event_title)", ok);
    check("a recording's notes and states in words, \"?\" past the last",
          strcmp(ppc_export_note_title(PPC_RJN_UNWRITTEN), "PACKETS NOT WRITTEN") == 0 &&
              strcmp(ppc_export_note_title(PPC_RJN_PROTECT_FULL), "MARKS NO LONGER KEEP THEIR PACKETS") == 0 &&
              strcmp(ppc_export_note_title(PPC_RJN_NOTES), "?") == 0 && strcmp(ppc_export_state_word(PPC_HS_SUMMARY), "SUMMARY ONLY") == 0 &&
              strcmp(ppc_export_state_word(PPC_HS_NOT_RECORDED), "NOT RECORDED") == 0 &&
              strcmp(ppc_export_state_word(PPC_HS_KEPT), "KEPT") == 0 && strcmp(ppc_export_state_word(PPC_HS_COUNT), "?") == 0);
    check("the words of the files: codes, extensions, scopes, the SERVICES table",
          strcmp(ppc_export_err_code(PPC_XE_BADSCOPE), "badscope") == 0 && strcmp(ppc_export_err_code(PPC_XE_EMPTY), "empty") == 0 &&
              strcmp(ppc_export_err_code(PPC_XE_TOOLARGE), "toolarge") == 0 && strcmp(ppc_export_ext(PPC_XF_REPORT), "html") == 0 &&
              strcmp(ppc_export_ext(PPC_XF_PCAPNG), "pcapng") == 0 && strcmp(ppc_export_scope_name(PPC_XS_PINNED), "pinned") == 0 &&
              strcmp(ppc_export_table_word(PPC_XT_SERVICES), "SERVICES") == 0 && PPC_XT_SERVICES == PPC_XT_PORT + 1);
}

/* ---- a reopened capture (audit 2026-12-17, H2) ------------------------------------------------ */

/* The Interface Statistics block's start and end times (options 2 and 3),
 * in ns; 0 when absent. */
static void isb_times(uint64_t *start, uint64_t *end, int *have_recv)
{
    const uint8_t *p = (const uint8_t *)OUT;
    size_t off = 0;

    *start = *end = 0;
    *have_recv = 0;
    while (off + 12 <= OUTN) {
        uint32_t t;
        uint32_t len;

        memcpy(&t, p + off, 4);
        memcpy(&len, p + off + 4, 4);
        if (len < 12 || off + len > OUTN) {
            return;
        }
        if (t == 5u) {
            uint32_t o = 20u;

            while (o + 4 <= len - 4u) {
                uint16_t code;
                uint16_t ol;
                uint32_t hi;
                uint32_t lo;

                memcpy(&code, p + off + o, 2);
                memcpy(&ol, p + off + o + 2, 2);
                if (code == 0) {
                    break;
                }
                if ((code == 2 || code == 3) && ol == 8) {
                    memcpy(&hi, p + off + o + 4, 4);
                    memcpy(&lo, p + off + o + 8, 4);
                    *(code == 2 ? start : end) = ((uint64_t)hi << 32) | lo; /* nanoseconds: SAVE and EXPORT write if_tsresol 9 */
                }
                if (code == 4) {
                    *have_recv = 1;
                }
                o += 4u + ((ol + 3u) & ~3u);
            }
        }
        off += len;
    }
}

static void test_reopened(struct cap *c)
{
    static struct ppc_export_orig o;
    struct ppc_export_spec xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    const uint64_t cap0 = 1797331200ull; /* 2026-12-15T10:40:00Z, when it was captured */
    uint64_t a;
    uint64_t b;
    uint32_t packets = 0;
    int recv;
    int rc;

    /* As the helper reads one: every byte the file holds (FULL as a way of
     * reading), reopened a day later; its record says HEADERS, IP AND ARP,
     * eth0, ten minutes from cap0, 3 frames lost. */
    c->v.keep = PPC_KEEP_FULL;
    c->v.reopened = 1;
    c->v.live = 0;
    c->v.cfilter = PPC_CFILTER_ALL;
    c->v.start_wall_s = cap0 + 86400u;
    c->v.stop_wall_s = cap0 + 86400u;
    c->v.duration_ms = 12;
    memset(&o, 0, sizeof(o));
    o.known = 1;
    o.keep = PPC_KEEP_HEADERS;
    o.cfilter = PPC_CFILTER_IP;
    o.live = 1;
    o.promisc = 0;
    o.losses_known = 1;
    snprintf(o.iface, sizeof(o.iface), "eth0");
    o.start_wall_s = cap0;
    o.stop_wall_s = cap0 + 600u;
    o.have_duration = 1;
    o.duration_ms = 600000u;
    o.have_counts = 1;
    o.frames_seen = 12345u;
    o.kernel_dropped = 2u;
    o.interface_dropped = 1u;
    c->v.orig = &o;
    c->v.opened_wall_s = cap0 + 86400u;
    c->v.export_wall_s = cap0 + 86400u + 60u;
    rc = run(c, &xs, 1024);
    check("H2 reopened HEADERS pcapng: written whole", rc == PPC_XE_OK && walk(&packets) == 0 && packets > 0);
    check("H2 reopened HEADERS pcapng: it says HEADERS, never FULL",
          comment("PacketShark: HEADERS: headers and network plumbing only, no payload") &&
              !comment("PacketShark: FULL: every byte captured") && has("HEADERS") && !comment("FULL"));
    check("H2 reopened pcapng: the times it was captured at, then when it was reopened and exported",
          comment("PacketShark: captured from 2026-12-15T10:40:00Z to 2026-12-15T10:50:00Z") &&
              comment("PacketShark: reopened 2026-12-16T10:40:00Z") && comment("PacketShark: exported 2026-12-16T10:41:00Z"));
    check("H2 reopened pcapng: its capture filter and its interface, as recorded",
          comment("PacketShark: capture filter: IP AND ARP") &&
              comment("PacketShark: interface eth0 when it was captured, Ethernet frames") && has("eth0"));
    check("H2 reopened pcapng: the losses its record counted, not 'a replay: no loss is counted'",
          comment("PacketShark: its record counted 3 frames lost at the capture socket (2 by the kernel, 1 by the interface)") &&
              !comment("a replay: no loss is counted"));
    isb_times(&a, &b, &recv);
    check("H2 reopened pcapng: the statistics block's start and end are the capture's, not the reopening's",
          a == cap0 * NS && b == (cap0 + 600u) * NS && recv);
    xs = spec(PPC_XS_ALL, PPC_XF_REPORT, 0, 0, NULL, NULL);
    rc = run(c, &xs, 1024);
    check("H2 reopened report: mode, start, stop, duration and filter are the record's",
          rc == PPC_XE_OK && has("<td>HEADERS: headers and network plumbing only, no payload</td>") &&
              has("<td>2026-12-15T10:40:00Z</td>") && has("<td>2026-12-15T10:50:00Z</td>") && has("<td>600.000 s</td>") &&
              has("capture filter: IP AND ARP") && has("Reopened (UTC)") && !has("FULL: every byte"));
    xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_FLOWS, 0, NULL, NULL);
    rc = run(c, &xs, 1024);
    check("H2 reopened CSV: its limits say HEADERS, the capture's times and filter",
          rc == PPC_XE_OK && has("# limits: HEADERS: headers and network plumbing only") &&
              has("# limits: captured from 2026-12-15T10:40:00Z") && has("# limits: capture filter: IP AND ARP") &&
              !has("# limits: FULL"));

    /* No readable record: nothing is filled in by default. */
    memset(&o, 0, sizeof(o));
    xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    rc = run(c, &xs, 1024);
    isb_times(&a, &b, &recv);
    check("H2 reopened, no record: mode, source, times, filter and losses are said to be not known",
          rc == PPC_XE_OK && walk(&packets) == 0 && comment("PacketShark: mode not known") &&
              comment("PacketShark: how it was captured is not known") && comment("PacketShark: when it was captured: not known") &&
              comment("PacketShark: capture filter: not known") && !comment("capture filter: EVERYTHING") &&
              !comment("PacketShark: FULL") && has("MODE NOT KNOWN") && a == 0 && b == 0 && !recv);
    xs = spec(PPC_XS_ALL, PPC_XF_REPORT, 0, 0, NULL, NULL);
    rc = run(c, &xs, 1024);
    check("H2 reopened, no record: the report says not known, never the reopening's time as its start",
          rc == PPC_XE_OK && has("<td>not known: no readable record</td>") && has("<td>Captured (UTC)</td><td>not known</td>") &&
              !has("Started (UTC)"));
    c->v.orig = NULL;
    c->v.reopened = 0;
    view_of(c);
}

/* ---- H1: an export follows the capture's own privacy level ------------------------------------ */

static struct ppc_view LV; /* SHOWN's list */

/* One spec of every scope a person can choose, each of which holds the
 * phone's frames or the ones with payload. */
static void every_scope(struct cap *c, unsigned format, unsigned table, struct ppc_export_spec sc[PPC_XS_COUNT])
{
    static uint32_t id = 900;
    static const struct ppc_filter all;
    struct ppc_evt_port_event e;
    uint32_t last = c->store.last_seq; /* the HTTP request; the identity before it */
    char arg[48] = "port:0:0";
    uint32_t i;

    LV.ctx.flow = c->fl;
    ppc_view_set(&LV, &c->store, ++id, PPC_SORT_TIME, &all);
    ppc_view_prepare(&LV, &c->store, 1);
    c->v.view = &LV;
    for (i = 0; ppc_port_event(c->port, i, &e) == 0; i++) {
        if (e.kind == PPC_PK_NBR_CHANGED) {
            snprintf(arg, sizeof(arg), "port:%u:%u", (unsigned)e.kind, (unsigned)e.seq);
        }
    }
    sc[PPC_XS_ALL] = spec(PPC_XS_ALL, format, table, 0, NULL, NULL);
    sc[PPC_XS_SHOWN] = spec(PPC_XS_SHOWN, format, table, id, NULL, NULL);
    sc[PPC_XS_FLOW] = spec(PPC_XS_FLOW, format, table, ppc_flow_of(c->fl, ppc_store_get(&c->store, last)), NULL, NULL);
    sc[PPC_XS_DEVICE] = spec(PPC_XS_DEVICE, format, table, 0, "00:00:5e:00:53:3c", NULL); /* the phone, id 60 */
    sc[PPC_XS_FINDING] = spec(PPC_XS_FINDING, format, table, 0, arg, NULL);
    sc[PPC_XS_TIME] = spec(PPC_XS_TIME, format, table, 0, NULL, NULL);
    sc[PPC_XS_TIME].to_ms = c->ns / 1000000u + 1000u;
    sc[PPC_XS_PINNED] = spec(PPC_XS_PINNED, format, table, 0, NULL, NULL);
}

/* What names the phone, in a text export. A switch keeps its name. */
static int names_phone(void)
{
    return has("phone-of-bob") || has("bobs-port") || has("bob's desk") || has("bob&#39;s desk");
}

/* Every table and the report, over every scope. Returns how many were
 * written; *named counts those that name the phone, *said_full those that
 * say the capture kept FULL, *scopes a bit for each scope that wrote PORT. */
static unsigned text_exports(struct cap *c, unsigned *named, unsigned *said_full, unsigned *scopes)
{
    static const unsigned tables[] = { PPC_XT_FLOWS, PPC_XT_TALKERS,  PPC_XT_DEVICES, PPC_XT_FINDINGS,
                                       PPC_XT_PORT,  PPC_XT_SERVICES, 0 /* the report */ };
    struct ppc_export_spec sc[PPC_XS_COUNT];
    unsigned done = 0;
    unsigned s;
    unsigned t;

    *named = *said_full = *scopes = 0;
    for (t = 0; t < sizeof(tables) / sizeof(tables[0]); t++) {
        int report = t == sizeof(tables) / sizeof(tables[0]) - 1u;

        every_scope(c, report ? PPC_XF_REPORT : PPC_XF_CSV, tables[t], sc);
        for (s = 0; s < PPC_XS_COUNT; s++) {
            if (run(c, &sc[s], 1024) != PPC_XE_OK) {
                continue; /* a table with no row in this scope */
            }
            done++;
            *named += names_phone();
            *said_full += has("here, the capture kept FULL") || has("the FULL capture file names them");
            *scopes |= report ? 1u << s : 0u;
        }
    }
    return done;
}

static void test_level(void)
{
    static struct cap c;
    static struct ppc_export_orig o;
    static const struct {
        const char *what;
        int have_orig;
        uint8_t known;
        uint8_t keep;
    } strict[] = {
        { "its record says HEADERS", 1, 1, PPC_KEEP_HEADERS },
        { "its record says no mode", 1, 1, PPC_XO_UNKNOWN },
        { "its record says a mode there is not", 1, 1, 7 },
        { "no readable record (keep FULL left in the struct)", 1, 0, PPC_KEEP_FULL },
        { "nothing at all", 0, 0, 0 },
    };
    struct ppc_export_spec xs;
    char what[200];
    const unsigned every = (1u << PPC_XS_COUNT) - 1u;
    unsigned named;
    unsigned full;
    unsigned scopes;
    unsigned done;
    uint32_t packets = 0;
    size_t i;
    unsigned f;

    /* a file that holds everything, read whole: the worst a record can lie
     * or be missing about */
    eth_cap(&c, PPC_KEEP_FULL, 8192, 2u * 1024u * 1024u, 2000);
    pf_eapol_frame(&F, 61, PPC_EAPOL_EAP, PPC_EAP_RESPONSE, 8, 1, EAP_ID, (uint32_t)strlen(EAP_ID), 0);
    feed_fb(&c, PPC_PKT_UNKNOWN);
    {
        uint32_t ip;

        fb_reset(&F);
        fb_eth(&F, MAC_GW, MAC_ME, 0x0800);
        ip = fb_ip4(&F, 6, ME, SERVER, 0, 9);
        fb_tcp(&F, 50124, 80, 1, 1, PPC_TCP_ACK);
        fb_put(&F, "GET /?password=hunter2 HTTP/1.1", 31);
        fb_ip4_end(&F, ip);
        feed_fb(&c, PPC_PKT_OUTGOING);
    }
    view_of(&c);
    check("H1 setup: a list, and the last packets pinned", ppc_view_init(&LV, 8192) == 0 &&
                                                                  ppc_store_pin(&c.store, c.store.last_seq) == 0 &&
                                                                  ppc_store_pin(&c.store, c.store.last_seq - 1u) == 0 &&
                                                                  ppc_store_pin(&c.store, c.store.last_seq - 3u) == 0);
    done = text_exports(&c, &named, &full, &scopes);
    check("H1 a live FULL capture: CSV and report name the phone, and say FULL", done >= 20 && named > 3 && full > 3 && scopes == every);
    c.v.reopened = 1;
    c.v.orig = &o;
    memset(&o, 0, sizeof(o));
    o.known = 1;
    o.keep = PPC_KEEP_FULL;
    done = text_exports(&c, &named, &full, &scopes);
    check("H1 reopened, its record says FULL: named as the file names them, as the live one", done >= 20 && named > 3 && full > 3 && scopes == every);
    for (f = PPC_XF_PCAPNG; f <= PPC_XF_PCAP; f++) {
        xs = spec(PPC_XS_ALL, f, 0, 0, NULL, NULL);
        check(f == PPC_XF_PCAP ? "H1 reopened FULL, pcap: the payload it kept" : "H1 reopened FULL, pcapng: the payload it kept",
              run(&c, &xs, 1024) == PPC_XE_OK && has("hunter2") && has(EAP_ID));
    }
    for (i = 0; i < sizeof(strict) / sizeof(strict[0]); i++) {
        memset(&o, 0, sizeof(o));
        o.known = strict[i].known;
        o.keep = strict[i].keep;
        c.v.orig = strict[i].have_orig ? &o : NULL;
        done = text_exports(&c, &named, &full, &scopes);
        snprintf(what, sizeof(what), "H1 reopened, %s: no table and no report names the phone, in any scope (%u exports)",
                 strict[i].what, done);
        check(what, done >= 20 && named == 0 && full == 0 && scopes == every);
        xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_PORT, 0, NULL, NULL);
        snprintf(what, sizeof(what), "H1 reopened, %s: the switch is still named, the phone's row says WITHHELD", strict[i].what);
        check(what, run(&c, &xs, 1024) == PPC_XE_OK && has("Te1/0/1") && has(",WITHHELD\r\n"));
        if (i == 0) {
            continue; /* a HEADERS file holds no payload to leave out */
        }
        for (f = PPC_XF_PCAPNG; f <= PPC_XF_PCAP; f++) {
            struct ppc_export_spec sc[PPC_XS_COUNT];
            unsigned k;
            int ok = 1;
            unsigned n = 0;

            every_scope(&c, f, 0, sc);
            for (k = 0; k < PPC_XS_COUNT; k++) {
                n += run(&c, &sc[k], 1024) == PPC_XE_OK && OUTN > 24;
                ok &= !has("hunter2") && !has(EAP_ID) && (f == PPC_XF_PCAP || walk(&packets) == 0);
            }
            snprintf(what, sizeof(what), "H1 reopened, %s, %s: no payload and no identity in any scope (%u)", strict[i].what,
                     f == PPC_XF_PCAP ? "pcap" : "pcapng", n);
            check(what, ok && n == PPC_XS_COUNT);
        }
    }
    ppc_view_free(&LV);
    cap_free(&c);

    /* What HEADERS stores is what the cut leaves: a HEADERS file whose record
     * is lost exports the same packets. */
    eth_cap(&c, PPC_KEEP_HEADERS, 8192, 2u * 1024u * 1024u, 4000);
    xs = spec(PPC_XS_ALL, PPC_XF_PCAP, 0, 0, NULL, NULL);
    {
        static char first[sizeof(OUT)];
        size_t n;
        int rc = run(&c, &xs, 1024);

        n = OUTN;
        memcpy(first, OUT, n);
        c.v.reopened = 1;
        check("H1 a HEADERS file without its record: its packets byte for byte", rc == PPC_XE_OK && n > 100000 &&
                                                                                       run(&c, &xs, 1024) == PPC_XE_OK &&
                                                                                       OUTN == n && memcmp(first, OUT, n) == 0);
    }
    cap_free(&c);
}

/* The names an AIR export holds: a name of the synthetic source's? */
static int air_named(const struct cap *c)
{
    unsigned i;

    for (i = 0; i < PPC_AIR_BSS; i++) {
        const struct ppc_air_bss *b = &c->air.bss[i];

        if (!b->hidden && b->ssid_len > 3 && has(b->ssid)) {
            return 1;
        }
    }
    return 0;
}

static void test_level_air(void)
{
    static struct cap c;
    static struct ppc_export_orig o;
    struct ppc_export_spec png = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
    struct ppc_export_spec pcap = spec(PPC_XS_ALL, PPC_XF_PCAP, 0, 0, NULL, NULL);
    struct ppc_export_spec dev = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_DEVICES, 0, NULL, NULL);
    struct ppc_export_spec rep = spec(PPC_XS_ALL, PPC_XF_REPORT, 0, 0, NULL, NULL);
    const struct ppc_export_spec *all[4] = { &png, &pcap, &dev, &rep };
    size_t whole_n;
    int named = 0;
    int bad = 0;
    unsigned i;

    air_cap(&c, PPC_KEEP_FULL);
    c.v.reopened = 1;
    c.v.orig = &o;
    memset(&o, 0, sizeof(o));
    o.known = 1;
    o.keep = PPC_KEEP_FULL;
    for (i = 0; i < 4; i++) {
        bad |= run(&c, all[i], 1024) != PPC_XE_OK;
        named += air_named(&c);
    }
    check("H1 AIR reopened, its record says FULL: every format names the networks", !bad && named == 4);
    bad = run(&c, &pcap, 1024) != PPC_XE_OK;
    whole_n = OUTN;
    o.known = 0;
    named = 0;
    for (i = 0; i < 4; i++) {
        bad |= run(&c, all[i], 1024) != PPC_XE_OK;
        named += air_named(&c);
    }
    check("H1 AIR reopened, no record: no format names one", !bad && named == 0);
    bad = run(&c, &pcap, 1024) != PPC_XE_OK;
    check("H1 AIR reopened, no record: data bodies are left out of the packets", !bad && OUTN < whole_n);
    bad = run(&c, &dev, 1024) != PPC_XE_OK;
    check("H1 AIR: and each is said to be a pseudonym", !bad && has(",PSEUDONYM,") && !has(",NAME,"));
    o.known = 1;
    o.keep = PPC_KEEP_HEADERS;
    /* a HEADERS file has pseudonyms already: they are written as it has them
     * (here the source's names stand in for them) */
    bad = run(&c, &dev, 1024) != PPC_XE_OK;
    check("H1 AIR reopened, HEADERS: the file's own pseudonyms, not a second one, said to be such",
          !bad && has(",PSEUDONYM,") && !has(",NAME,") && air_named(&c));
    cap_free(&c);

    /* minimising what HEADERS stored changes nothing; what FULL stored
     * becomes what HEADERS would have, its addresses untouched */
    {
        static struct cap h;
        static uint8_t a[4096];
        static uint8_t b[4096];
        uint32_t s;
        unsigned differs = 0;
        unsigned seen = 0;

        air_cap(&c, PPC_KEEP_FULL);
        air_cap(&h, PPC_KEEP_HEADERS);
        for (s = h.store.first_seq; s <= h.store.last_seq; s++) {
            const struct ppc_record *rf = ppc_store_get(&c.store, s);
            const struct ppc_record *rh = ppc_store_get(&h.store, s);
            uint32_t nf = rf ? ppc_store_copy(&c.store, rf, a, sizeof(a)) : 0;
            uint32_t nh = rh ? ppc_store_copy(&h.store, rh, b, sizeof(b)) : 0;

            if (nf == 0 || nh == 0) {
                continue;
            }
            seen++;
            nf = ppc_air_minimise(a, nf);
            differs += nf != nh || memcmp(a, b, nh) != 0;
            differs += ppc_air_minimise(b, nh) != nh || memcmp(a, b, nh) != 0;
        }
        check("H1 AIR: a FULL copy minimised is the HEADERS copy, and a HEADERS copy stays as it is", seen > 5000 && differs == 0);
        if (differs) {
            printf("     %u of %u differ\n", differs, seen);
        }
        cap_free(&h);
        cap_free(&c);
    }
}

/* Audit 2026-12-17, M2: a switch that calls itself a formula. */
static void test_csv_formula(void)
{
    static struct cap c;
    struct ppc_export_spec xs;
    int rc;

    eth_cap(&c, PPC_KEEP_HEADERS, 4096, 256u * 1024u, 200);
    lldp(&c, 80, "@SUM(A1)", "=HYPERLINK(\"http://x.example\",\"y\")", "-cmd|' /C calc'!A0", PPC_CAP_BRIDGE);
    xs = spec(PPC_XS_ALL, PPC_XF_CSV, PPC_XT_PORT, 0, NULL, NULL);
    rc = run(&c, &xs, 1024);
    check("M2: a neighbour advertised as =HYPERLINK(...) is written as text, with a leading '",
          rc == PPC_XE_OK && has("\"'=HYPERLINK(\"\"http://x.example\"\",\"\"y\"\")\"") && !has(",=HYPERLINK") &&
              !has("\n=HYPERLINK"));
    check("M2: so are @ and - at the start of a port id or a description",
          has("\"'@SUM(A1)\"") && !has(",@SUM") && !has(",-cmd"));
    check("M2: the header says so", has("# format: a text cell that begins with = + - or @"));
    check("M2: numbers and the lone '-' stay as they are", !has("\"'-\"") && !has("'0"));
    cap_free(&c);
}

int main(void)
{
    static struct cap c;

    test_words();
    test_level();
    test_level_air();
    test_csv_formula();
    /* a small store, so the oldest packets expire and bytes go first */
    eth_cap(&c, PPC_KEEP_HEADERS, 8192, 256u * 1024u, 12000);
    test_scopes(&c);
    if (ppc_view_init(&W, 8192) == 0) {
        test_shown(&c);
        test_old_pins();
    }
    test_packets(&c);
    test_tables(&c, 0);
    test_recording(&c);
    test_refusals(&c);
    test_reopened(&c);
    cap_free(&c);
    eth_cap(&c, PPC_KEEP_FULL, 8192, 2u * 1024u * 1024u, 6000);
    test_tables(&c, 1);
    {
        struct ppc_export_spec xs = spec(PPC_XS_ALL, PPC_XF_PCAPNG, 0, 0, NULL, NULL);
        uint32_t packets = 0;

        check("FULL pcapng: the packets hold what the store held, the comments still nothing of it",
              run(&c, &xs, 1024) == PPC_XE_OK && walk(&packets) == 0 && has("alice@corp.example.net") &&
                  !leaks_names(C, CN) && comment("PacketShark: FULL: every byte captured of each frame, payload included"));
    }
    cap_free(&c);
    test_air(0);
    test_air(1);
    printf("ppc_export_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
