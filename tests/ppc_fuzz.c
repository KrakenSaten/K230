/*
 * A fuzz target for PacketShark's packet path: decode, the stored-bytes
 * rule, the row formatter and the DNS name reader, on arbitrary bytes.
 *
 * Built two ways:
 *   - with clang and -fsanitize=fuzzer (PPC_LIBFUZZER defined): the
 *     libFuzzer entry point below, nothing else;
 *   - with any compiler (the build host has no clang): a small mutation
 *     driver of its own, seeded from every frame of the .pcap files in the
 *     directories given, run for -seconds S. Under packetshark-san-test it
 *     runs with ASan and UBSan.
 *
 *   ppc_fuzz [-seconds S] [-seed N] DIR...
 *
 * Each input is checked, not only survived: the payload offset and the
 * stored length never exceed the bytes, and every text is terminated,
 * printable and free of tabs and newlines. FLOW's engine takes every
 * input too, its sums and bounds checked as its tables fill and let go.
 * EVIDENCE OUT (protocol 13): every input is also an expression's text,
 * compiled (refused inside the text with a reason, or a program whose
 * canonical text is clean, its own fixed point and matches the decoded
 * record as the program does), and the rest of a vexpr, xcount or export
 * command and of their answer lines (what parses formats back and parses
 * to the same).
 *
 * The pcapng reader (EVIDENCE OUT, ppc_pcapng.h) is fuzzed on whole files:
 * the .pcapng files in the directories given (ppc_mkfixtures writes some)
 * and files the writer makes here, mutated where lengths and options live,
 * read through a memory file; every packet it returns stays inside its
 * block and goes down the packet path above. Under libFuzzer an input that
 * starts with a Section Header is read as a file too.
 *
 * RECORDER's journal reader (ppc_rjournal.h) takes every input twice: as a
 * journal's bytes, and as one record's type and payload given the length
 * and CRC they would have, so its contents are read and not only its CRC.
 * A record it hands on is inside every range and text, and is written back
 * to the same bytes. The history (ppc_hist.h) takes every one of them, as
 * it is and with its number and times folded into a day, so its tables
 * fill; its bounds, its sums and its answers' lines are checked as it goes.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_expr.h"
#include "pocketpcap/ppc_net.h"
#include "pocketpcap/ppc_signals.h"
#include "pocketpcap/ppc_dissect.h"
#include "pocketpcap/ppc_flow.h"
#include "pocketpcap/ppc_sni.h"
#include "pocketpcap/ppc_format.h"
#include "pocketpcap/ppc_hist.h"
#include "pocketpcap/ppc_hist_answer.h"
#include "pocketpcap/ppc_l2ctl.h"
#include "pocketpcap/ppc_nd6.h"
#include "pocketpcap/ppc_pcapfile.h"
#include "pocketpcap/ppc_pcapng.h"
#include "pocketpcap/ppc_port.h"
#include "pocketpcap/ppc_rjournal.h"
#include "pocketpcap/ppc_source.h"
#include "ppc_portframes.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static int text_ok(const char *s, size_t cap)
{
    size_t i;

    for (i = 0; i < cap; i++) {
        unsigned char c = (unsigned char)s[i];

        if (c == 0) {
            return 1;
        }
        if (c < 0x20 || c >= 0x7f) {
            return 0;
        }
    }
    return 0;
}

/* The inspector's dissector on the same bytes: every field inside what was
 * kept, every text clean (the two marks of the dissector's own words aside). */
static uint32_t ds_kept;

static int ds_clean(const char *s, size_t cap)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;

    while (i < cap && p[i]) {
        if (p[i] == 0xc2 && p[i + 1] == 0xb7) {
            i += 2;
        } else if (p[i] == 0xe2 && p[i + 1] == 0x86 && p[i + 2] == 0x92) {
            i += 3;
        } else if (p[i] < 0x20 || p[i] >= 0x7f) {
            return 0;
        } else {
            i++;
        }
    }
    return i < cap;
}

static void ds_item(void *ctx, const struct ppc_ds_item *it)
{
    (void)ctx;
    if ((it->off >= 0 && ((uint32_t)it->off > ds_kept || it->len > ds_kept - (uint32_t)it->off)) ||
        !ds_clean(it->name, sizeof(it->name)) || !ds_clean(it->text, sizeof(it->text)) ||
        !text_ok(it->filter, sizeof(it->filter))) {
        fprintf(stderr, "ppc_fuzz: a dissected field out of bounds or unclean\n");
        abort();
    }
}

static void fuzz_fail(const char *what)
{
    fprintf(stderr, "ppc_fuzz: %s\n", what);
    abort();
}

/* PORT (docs/apps/packetshark/PORT.md): the switch's protocols' and IPv6's
 * parsers on the bytes whatever the decoder made of them, what HEADERS
 * keeps of a control frame, and PORT's tables on the record, kept across
 * inputs so entries are found, made and replaced. */
static void port_one(const uint8_t *data, uint32_t n, const struct ppc_record *r, uint32_t pay, uint32_t keep, int full)
{
    static struct ppc_port *pt;
    static uint32_t pseq;
    uint32_t pdu = 0;
    enum ppc_l2c_kind k = ppc_l2c_classify(data, n, &pdu);

    if (k >= PPC_L2C_COUNT || pdu > n || (k == PPC_L2C_NONE && pdu != 0)) {
        fuzz_fail("a control frame classified out of range");
    }
    if (k != PPC_L2C_NONE) {
        struct ppc_lldp l;
        struct ppc_cdp c;
        struct ppc_stp s;
        struct ppc_eapol e;
        uint32_t kl = ppc_l2c_keep_len(k, data, n, pdu);

        ppc_lldp_parse(data + pdu, n - pdu, &l);
        ppc_cdp_parse(data + pdu, n - pdu, &c);
        ppc_stp_parse(data + pdu, n - pdu, (int)(n & 1u), &s);
        ppc_eapol_parse(data + pdu, n - pdu, &e);
        if (!text_ok(l.chassis, sizeof(l.chassis)) || !text_ok(l.port, sizeof(l.port)) ||
            !text_ok(l.port_desc, sizeof(l.port_desc)) || !text_ok(l.sys_name, sizeof(l.sys_name)) ||
            !text_ok(l.sys_desc, sizeof(l.sys_desc)) || l.vlans_n > PPC_L2C_VLANS ||
            !text_ok(l.vlan_name[0], sizeof(l.vlan_name[0])) || !text_ok(l.vlan_name[3], sizeof(l.vlan_name[3])) ||
            !text_ok(c.device_id, sizeof(c.device_id)) || !text_ok(c.port, sizeof(c.port)) ||
            !text_ok(c.platform, sizeof(c.platform)) || !text_ok(c.vtp_domain, sizeof(c.vtp_domain)) ||
            !text_ok(s.mst_name, sizeof(s.mst_name))) {
            fuzz_fail("a control frame's text unclean");
        }
        if (kl > n || kl < pdu || (k == PPC_L2C_EAPOL && kl > pdu + 9u)) {
            fuzz_fail("a control frame's keep length out of bounds");
        }
        if (r->info == PPC_INFO_L2CTL && r->a != (uint32_t)k) {
            fuzz_fail("the decoder and the classifier disagree");
        }
        /* HEADERS keeps exactly what the control frame's rule says. */
        if (r->info == PPC_INFO_L2CTL && !full && keep != kl) {
            fuzz_fail("HEADERS and ppc_l2c_keep_len disagree");
        }
    }
    if (pay <= n) {
        struct ppc_ra ra;
        struct ppc_nsna ns;
        struct ppc_dhcp6 d6;

        ppc_ra_parse(data + pay, n - pay, &ra);
        ppc_nsna_parse(data + pay, n - pay, &ns);
        ppc_dhcp6_parse(data + pay, n - pay, &d6);
        if (ra.prefixes_n > PPC_RA_PREFIXES || ra.dns_n > PPC_RA_DNS || d6.addrs_n > PPC_D6_ADDRS ||
            d6.dns_n > PPC_D6_DNS) {
            fuzz_fail("an IPv6 message's lists out of bounds");
        }
    }
    if (!pt && !(pt = ppc_port_new())) {
        abort();
    }
    ppc_port_frame(pt, r, data, n, pay, ++pseq);
    if ((pseq & 255u) == 0) {
        struct ppc_port_totals t;
        struct ppc_evt_port_id id;
        struct ppc_evt_port_nbr nb;
        struct ppc_evt_port_stp st;
        struct ppc_evt_port_rtr rt;
        struct ppc_evt_port_pfx pf;
        struct ppc_evt_port_d6 d6;
        struct ppc_evt_port_event ev;
        struct ppc_evt_port_dot1x x;
        uint32_t i;

        ppc_port_tick(pt, r->rel_ns + 200ull * 1000000000ull);
        ppc_port_totals(pt, &t);
        ppc_port_identity(pt, &id);
        if (t.nbrs > PPC_PORT_NBRS || t.bridges > PPC_PORT_BRIDGES || t.vlans > PPC_PORT_VLANS ||
            t.routers > PPC_PORT_ROUTERS || t.prefixes > PPC_PORT_PREFIXES || t.d6_servers > PPC_PORT_D6SRV ||
            t.events_warn + t.events_note > PPC_PORT_EVENTS || id.src > PPC_PS_CDP || id.nbrs > PPC_PORT_NBRS ||
            !text_ok(id.name, sizeof(id.name)) || !text_ok(id.port, sizeof(id.port)) ||
            !text_ok(id.chassis, sizeof(id.chassis)) || !text_ok(id.port_desc, sizeof(id.port_desc))) {
            fuzz_fail("PORT's tables out of range");
        }
        for (i = 0; ppc_port_nbr(pt, i, &nb) == 0; i++) {
            if (i >= PPC_PORT_NBRS || !text_ok(nb.name, sizeof(nb.name)) || !text_ok(nb.sys_desc, sizeof(nb.sys_desc)) ||
                !text_ok(nb.mgmt, sizeof(nb.mgmt)) || !text_ok(nb.mac, sizeof(nb.mac)) || nb.vlans_n > PPC_L2C_VLANS) {
                fuzz_fail("a neighbour row out of range");
            }
        }
        for (i = 0; ppc_port_stp(pt, i, &st) == 0; i++) {
            if (i >= PPC_PORT_BRIDGES || !text_ok(st.bridge, sizeof(st.bridge)) || !text_ok(st.root, sizeof(st.root))) {
                fuzz_fail("a bridge row out of range");
            }
        }
        for (i = 0; ppc_port_rtr(pt, i, &rt) == 0; i++) {
            if (i >= PPC_PORT_ROUTERS || !text_ok(rt.ip, sizeof(rt.ip)) || !text_ok(rt.dns, sizeof(rt.dns))) {
                fuzz_fail("a router row out of range");
            }
        }
        for (i = 0; ppc_port_pfx(pt, i, &pf) == 0; i++) {
            if (i >= PPC_PORT_PREFIXES || pf.routers > PPC_PORT_ROUTERS || !text_ok(pf.prefix, sizeof(pf.prefix))) {
                fuzz_fail("a prefix row out of range");
            }
        }
        for (i = 0; ppc_port_d6(pt, i, &d6) == 0; i++) {
            if (i >= PPC_PORT_D6SRV || !text_ok(d6.ip, sizeof(d6.ip))) {
                fuzz_fail("a DHCPv6 server row out of range");
            }
        }
        for (i = 0; ppc_port_event(pt, i, &ev) == 0; i++) {
            if (i >= PPC_PORT_EVENTS || ev.kind == PPC_PK_NONE || ev.kind >= PPC_PK_COUNT || ev.sev > PPC_NS_WARN ||
                !text_ok(ev.a, sizeof(ev.a)) || !text_ok(ev.b, sizeof(ev.b)) || !text_ok(ev.mac, sizeof(ev.mac))) {
                fuzz_fail("a PORT event out of range");
            }
        }
        if (ppc_port_dot1x(pt, &x) == 0 && (x.methods_n > PPC_PORT_EAP_METHODS || !text_ok(x.auth_mac, sizeof(x.auth_mac)))) {
            fuzz_fail("the 802.1X summary out of range");
        }
        if ((pseq & 4095u) == 0) {
            ppc_port_blind(pt);
        }
    }
}

/* FLOW (docs/apps/packetshark/FLOW.md): the engine on every frame,
 * whatever the decoder made of it, its tables kept across inputs so flows,
 * talkers and names are found, made and let go. After each frame its own
 * flow is in the table; every few frames a tick, the lists in every order
 * and the totals are checked: counts inside the tables, the services'
 * sums equal to the totals, shares at most 1000 permille, orders kept,
 * text printable. */
static const struct ppc_flow *flow_table; /* flow_one's, for the expressions' `flow` */

static void flow_one(const uint8_t *data, uint32_t n, const struct ppc_record *r, uint32_t pay)
{
    static const uint8_t self[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0a };
    static struct ppc_flow *fl;
    static uint32_t fseq;
    struct ppc_record x = *r;

    if (!fl) {
        if (!(fl = ppc_flow_new())) {
            abort();
        }
        ppc_flow_set_self(fl, self);
        if (ppc_flow_ask_names(fl) != 0) { /* server names (amendment 16), over every TCP frame */
            abort();
        }
        flow_table = fl;
    }
    x.seq = ++fseq;
    ppc_flow_frame(fl, &x, data, n, pay, fseq);
    if (!(x.flags & PPC_F_AIR) && (x.l3 == PPC_L3_IPV4 || x.l3 == PPC_L3_IPV6) &&
        (memcmp(x.src, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", x.l3 == PPC_L3_IPV6 ? 16 : 4) != 0 ||
         memcmp(x.dst, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", x.l3 == PPC_L3_IPV6 ? 16 : 4) != 0)) {
        struct ppc_filter f;

        memset(&f, 0, sizeof(f));
        if (ppc_flow_filter(fl, ppc_flow_of(fl, &x), &f) != 0 || !ppc_filter_match(&f, &x)) {
            fuzz_fail("a frame's own flow is not in the table, or its filter does not keep it");
        }
    }
    if ((fseq & 127u) == 0) {
        static struct ppc_evt_flow_row rows[PPC_FLOW_WIRE_ROWS];
        static struct ppc_evt_flow_talker tk[PPC_FLOW_WIRE_TALKERS];
        static struct ppc_evt_flow_svc sv[PPC_SVC_COUNT];
        struct ppc_evt_flow_detail d;
        struct ppc_evt_flow_series ab;
        struct ppc_evt_flow_series ba;
        struct ppc_flow_totals t;
        struct ppc_flow_query q;
        uint64_t sb = 0;
        uint64_t sp = 0;
        uint32_t permille = 0;
        uint32_t total = 0;
        uint32_t m;
        uint32_t i;
        unsigned s;

        ppc_flow_tick(fl, x.rel_ns + ((fseq & 1023u) == 0 ? 200ull * 1000000000ull : 0));
        ppc_flow_totals(fl, &t);
        if (t.active + t.ended > PPC_FLOW_MAX || t.active + t.ended > t.flows || t.hosts > PPC_FLOW_HOSTS ||
            t.names > PPC_FLOW_NAMES || t.services > PPC_SVC_COUNT || t.tcp + t.udp + t.icmp + t.other != t.flows ||
            t.others > t.flows || t.own > t.flows || t.group > t.flows || t.replaced > t.flows ||
            t.fragments > t.packets || t.rate_bps > t.peak_bps) {
            fuzz_fail("FLOW's totals out of range");
        }
        m = ppc_flow_services(fl, sv, PPC_SVC_COUNT, &total);
        for (i = 0; i < m; i++) {
            if (sv[i].service >= PPC_SVC_COUNT || sv[i].flows == 0 || (i && sv[i].bytes > sv[i - 1].bytes)) {
                fuzz_fail("a service row out of range or order");
            }
            sb += sv[i].bytes;
            sp += sv[i].packets;
            permille += sv[i].permille;
        }
        if (m != total || total != t.services || sb != t.bytes || sp != t.packets || permille > 1000u) {
            fuzz_fail("the services do not add up to the flows");
        }
        memset(&q, 0, sizeof(q));
        for (s = 0; s <= PPC_FS_COUNT; s++) {
            q.sort = (uint8_t)s;
            q.l4 = (uint8_t)(s == 1 ? 6 : s == 2 ? 17 : s == 3 ? 1 : s == 4 ? 255 : 0);
            q.scope = (uint8_t)(s % PPC_FSC_COUNT);
            q.state = (uint8_t)(s % PPC_FST_COUNT);
            /* first pages, and deep ones from either end */
            q.offset = (s & 1u) ? (fseq >> 7) % 8u : ((fseq * 2654435761u) >> 20) % (total + 8u);
            m = ppc_flow_list(fl, &q, rows, PPC_FLOW_WIRE_ROWS, &total);
            if (m > PPC_FLOW_WIRE_ROWS || m > total || total > PPC_FLOW_MAX ||
                m != (q.offset < total ? (total - q.offset < PPC_FLOW_WIRE_ROWS ? total - q.offset : PPC_FLOW_WIRE_ROWS)
                                       : 0)) {
                fuzz_fail("a flow list out of range");
            }
            for (i = 0; i < m; i++) {
                if (!text_ok(rows[i].a, sizeof(rows[i].a)) || !text_ok(rows[i].b, sizeof(rows[i].b)) ||
                    !text_ok(rows[i].name, sizeof(rows[i].name)) || rows[i].service >= PPC_SVC_COUNT ||
                    rows[i].tcp >= PPC_FT_COUNT || rows[i].first_us > rows[i].last_us ||
                    (s == PPC_FS_BYTES && i && rows[i].bytes_ab + rows[i].bytes_ba > rows[i - 1].bytes_ab + rows[i - 1].bytes_ba) ||
                    ppc_flow_get(fl, rows[i].id, &d, &ab, &ba) != 0 || d.row.id != rows[i].id ||
                    (d.asked[0] && !ppc_sni_host_ok(d.asked)) ||
                    ab.n > PPC_FLOW_SERIES_N || ba.n != ab.n || d.init_reason > 3 ||
                    ((rows[i].flags & PPC_FF_TRACKED) != 0) != (ab.n > 0)) {
                    fuzz_fail("a flow row out of range or order");
                }
            }
        }
        m = ppc_flow_talkers(fl, fseq % 5u, tk, PPC_FLOW_WIRE_TALKERS, &total);
        if (m > PPC_FLOW_WIRE_TALKERS || total != t.hosts) {
            fuzz_fail("the talkers out of range");
        }
        for (i = 0; i < m; i++) {
            if (!text_ok(tk[i].ip, sizeof(tk[i].ip)) || !text_ok(tk[i].name, sizeof(tk[i].name)) ||
                tk[i].bytes_out + tk[i].bytes_in > 2u * t.bytes || tk[i].peers > 255u) {
                fuzz_fail("a talker row out of range");
            }
        }
        if ((fseq & 4095u) == 0) {
            ppc_flow_blind(fl);
        }
    }
}

/* EVIDENCE OUT (protocol 13): the input as an expression's text (cut at
 * its first NUL). Refused: inside the text, with a clean reason, the empty
 * program left. Compiled: its canonical text is clean, within bounds, its
 * own fixed point, and matches the decoded record as the program does,
 * pinned or not, with the flow table or without. */
static uint64_t expr_compiled; /* inputs that compiled, and that parsed as protocol 13's lines */
static uint64_t proto_parsed;

static void expr_one(const uint8_t *data, size_t size, const struct ppc_record *r)
{
    char text[PPC_EXPR_TEXT + 64];
    char why[64];
    char canon[PPC_EXPR_TEXT];
    char twice[PPC_EXPR_TEXT];
    struct ppc_expr e;
    struct ppc_expr again;
    struct ppc_expr_ctx cx;
    size_t n = size < sizeof(text) - 1 ? size : sizeof(text) - 1;
    uint32_t pos = 0;
    int p;

    memcpy(text, data, n);
    text[n] = '\0';
    if (ppc_expr_compile(text, &e, &pos, why, sizeof(why)) != 0) {
        if (pos > strlen(text) || !why[0] || !text_ok(why, sizeof(why)) || !e.empty || e.nops) {
            fuzz_fail("an expression refused outside its text, without a reason, or not left empty");
        }
        return;
    }
    expr_compiled++;
    ppc_expr_text(&e, canon, sizeof(canon));
    if (e.nterms > PPC_EXPR_TERMS || e.nops > PPC_EXPR_OPS || !text_ok(canon, sizeof(canon)) ||
        ppc_expr_compile(canon, &again, NULL, NULL, 0) != 0 ||
        strcmp(ppc_expr_text(&again, twice, sizeof(twice)), canon) != 0) {
        fuzz_fail("an expression's canonical text unclean, out of bounds or not its own fixed point");
    }
    memset(&cx, 0, sizeof(cx));
    cx.flow = flow_table;
    for (p = 0; p < 4; p++) {
        const struct ppc_expr_ctx *c = (p & 2) ? &cx : NULL;

        if (ppc_expr_match(&e, r, p & 1, c) != ppc_expr_match(&again, r, p & 1, c)) {
            fuzz_fail("an expression and its canonical text disagree");
        }
    }
}

/* The input as the rest of protocol 13's lines: what parses formats back,
 * and that parses to the same. */
static void proto_one(const uint8_t *data, size_t size)
{
    static const char *const heads[] = {
        "",
        "vexpr 1 time ",
        "vexpr\t4294967295\tlen\t",
        "xcount 1 1 0 0 0 0 0 - ",
        "export 7 3 2 2 9 1 2 02:00:5e:10:00:01 ",
        "vexpr.ok\t1\t",
        "vexpr.bad\t2\t5\t",
        "xcount\t",
        "export.run\t",
        "export.done\t9\t1\t1\t5\t0\t",
        "export.fail\t3\t",
    };
    char text[PPC_LINE_MAX + 64];
    char line[PPC_LINE_MAX];
    size_t n = size < 700 ? size : 700;
    unsigned h;

    for (h = 0; h < sizeof(heads) / sizeof(heads[0]); h++) {
        size_t hl = strlen(heads[h]);
        struct ppc_cmd c;
        struct ppc_cmd c2;
        struct ppc_evt e;
        struct ppc_evt e2;
        enum ppc_cmd_kind ck;
        enum ppc_evt_kind ek;
        int k = -1;

        memcpy(text, heads[h], hl);
        memcpy(text + hl, data, n);
        text[hl + n] = '\0';
        ck = ppc_cmd_parse(text, &c);
        if (ck == PPC_CMD_VEXPR) {
            k = ppc_cmd_format_vexpr(line, sizeof(line), c.view_id, c.sort, c.expr);
        } else if (ck == PPC_CMD_XCOUNT) {
            k = ppc_cmd_format_xcount(line, sizeof(line), c.req, &c.xs);
        } else if (ck == PPC_CMD_EXPORT) {
            k = ppc_cmd_format_export(line, sizeof(line), c.req, &c.xs);
        }
        if (ck == PPC_CMD_VEXPR || ck == PPC_CMD_XCOUNT || ck == PPC_CMD_EXPORT) {
            proto_parsed++;
            if (k < 0 || ppc_cmd_parse(line, &c2) != ck || memcmp(&c, &c2, sizeof(c)) != 0) {
                fuzz_fail("an EVIDENCE OUT command does not format back to itself");
            }
        }
        ek = ppc_evt_parse(text, &e);
        k = -1;
        if (ek == PPC_EVT_VEXPR) {
            k = ppc_evt_format_vexpr(line, sizeof(line), &e.u.vexpr);
        } else if (ek == PPC_EVT_XCOUNT) {
            k = ppc_evt_format_xcount(line, sizeof(line), &e.u.xcount);
        } else if (ek == PPC_EVT_EXPORT) {
            k = ppc_evt_format_export(line, sizeof(line), &e.u.export_);
        }
        if (ek == PPC_EVT_VEXPR || ek == PPC_EVT_XCOUNT || ek == PPC_EVT_EXPORT) {
            proto_parsed++;
            if (k < 0 || ppc_evt_parse(line, &e2) != ek || memcmp(&e, &e2, sizeof(e)) != 0) {
                fuzz_fail("an EVIDENCE OUT line does not format back to itself");
            }
        }
    }
}

/* RECORDER: the journal reader (ppc_rjournal.h). */
static uint64_t rj_parsed;

/* RECORDER: the history (ppc_hist.h), fed whatever the reader hands on. */
static uint64_t hist_asked;

static int hist_line(void *ctx, const char *line, int len)
{
    char b[PPC_LINE_MAX];
    struct ppc_evt e;

    (void)ctx;
    if (len <= 1 || (size_t)len >= sizeof(b) || line[len - 1] != '\n') {
        fuzz_fail("a history's answer that is not a line");
    }
    memcpy(b, line, (size_t)len - 1u);
    b[len - 1] = '\0';
    if (ppc_evt_parse(b, &e) == PPC_EVT_BAD) {
        fuzz_fail("a history's answer the app does not read");
    }
    return 0;
}

static void hist_ask(const struct ppc_hist *h)
{
    static struct ppc_evt_hist_col c[PPC_HIST_COLS];
    static uint32_t salt = 1;
    struct ppc_cmd q;
    struct ppc_hist_info in;
    uint64_t sum = 0;
    uint64_t all = 0;
    uint32_t from;
    uint32_t to;
    uint32_t n;
    uint32_t i;

    salt = salt * 1103515245u + 12345u;
    memset(&q, 0, sizeof(q));
    q.h_from = (salt >> 3) % PPC_HIST_MAX_MS;
    q.h_to = q.h_from + 1u + (salt >> 7) % PPC_HIST_MAX_MS;
    q.h_n = 1u + (salt >> 11) % PPC_HIST_COLS;
    q.h_skip = (salt >> 13) % 64u;
    ppc_hist_info(h, &in);
    if (in.events > PPC_HIST_EVENTS || in.segs > PPC_HIST_SEGS || in.marks > PPC_HIST_MARKS || in.dur_ms > PPC_HIST_MAX_MS ||
        in.buckets > PPC_HIST_BUCKETS) {
        fuzz_fail("a history past its bounds");
    }
    from = q.h_from;
    to = q.h_to;
    n = ppc_hist_cols(h, &from, &to, q.h_n, c);
    for (i = 0; i < n; i++) {
        sum += c[i].flags & PPC_HCF_REPEAT ? 0 : c[i].frames;
    }
    for (i = from / PPC_RJ_BUCKET_MS; i < to / PPC_RJ_BUCKET_MS; i++) {
        struct ppc_rj_bucket b;

        all += ppc_hist_bucket(h, i, &b, NULL, NULL) > 0 ? b.frames : 0;
    }
    if (sum != all && all <= UINT32_MAX) {
        fuzz_fail("a history's columns do not add up to its buckets");
    }
    for (q.kind = PPC_CMD_HIST; in.have_session && q.kind <= PPC_CMD_HFLOWS; q.kind++) {
        if (ppc_hist_answer(h, &q, hist_line, NULL) < 1) {
            fuzz_fail("a history that does not answer");
        }
    }
    hist_asked++;
}

static void hist_one(const struct ppc_rj_rec *r)
{
    static struct ppc_hist *h;
    static uint32_t fed;
    static struct ppc_rj_rec x;

    if (!h || fed >= 4096u) {
        ppc_hist_free(h);
        h = ppc_hist_new();
        fed = 0;
        if (!h) {
            abort();
        }
        memset(&x, 0, sizeof(x));
        x.type = PPC_RJ_SESSION;
        ppc_hist_feed(h, &x);
    }
    fed++;
    if (r->type != PPC_RJ_END && r->type != PPC_RJ_RECOVERED) { /* it would be over at once */
        ppc_hist_feed(h, r);
        x = *r;
        switch (x.type) {
        case PPC_RJ_BUCKET:
            x.u.bucket.index = (x.u.bucket.index + fed) % PPC_HIST_BUCKETS;
            break;
        case PPC_RJ_FLOWS_T:
            x.u.flows.index = (x.u.flows.index + fed) % PPC_HIST_MINUTES;
            break;
        case PPC_RJ_EVENT:
            x.u.event.t_ms %= PPC_HIST_MAX_MS;
            break;
        case PPC_RJ_MARK:
            x.u.mark.at_ms %= PPC_HIST_MAX_MS;
            break;
        case PPC_RJ_NOTE:
            x.u.note.t_ms %= PPC_HIST_MAX_MS;
            break;
        case PPC_RJ_SEG_OPEN:
        case PPC_RJ_SEG_CLOSE:
        case PPC_RJ_SEG_GONE:
            x.u.seg.n = x.type == PPC_RJ_SEG_GONE ? fed / 3u + 1u : fed;
            x.u.seg.t0_ms %= PPC_HIST_MAX_MS;
            x.u.seg.t1_ms = x.u.seg.t0_ms + x.u.seg.t1_ms % (PPC_HIST_MAX_MS - x.u.seg.t0_ms);
            break;
        default:
            break;
        }
        ppc_hist_feed(h, &x);
    } else if (fed > 2048u) {
        ppc_hist_feed(h, r);
    }
    if (fed % 256u == 0) {
        hist_ask(h);
    }
}

static void rj_check(const uint8_t *b, int len, const struct ppc_rj_rec *r)
{
    uint8_t back[PPC_RJ_REC_MAX];

    if (r->type == 0) {
        fuzz_fail("a journal record of no type");
    }
    if (r->type >= PPC_RJ_TYPES) {
        return; /* a later version's: its type alone */
    }
    rj_parsed++;
    if ((r->type == PPC_RJ_SESSION &&
         (!text_ok(r->u.session.iface, sizeof(r->u.session.iface)) ||
          !text_ok(r->u.session.version, sizeof(r->u.session.version)) || r->u.session.roll >= PPC_REC_FULLS)) ||
        (r->type == PPC_RJ_EVENT &&
         (!text_ok(r->u.event.a, sizeof(r->u.event.a)) || !text_ok(r->u.event.b, sizeof(r->u.event.b)) ||
          !text_ok(r->u.event.mac, sizeof(r->u.event.mac)) || !text_ok(r->u.event.mac2, sizeof(r->u.event.mac2)))) ||
        (r->type == PPC_RJ_FLOWS_T && r->u.flows.n > PPC_RJ_FLOWS) ||
        (r->type == PPC_RJ_END && (r->u.end.why == 0 || r->u.end.why >= PPC_REC_ENDS))) {
        fuzz_fail("a journal record with a field or a text out of its range");
    }
    if (ppc_rj_put(back, sizeof(back), r) != len || memcmp(back, b, (size_t)len) != 0) {
        fuzz_fail("a journal record is not written back to its own bytes");
    }
    hist_one(r);
}

static void rj_one(const uint8_t *data, size_t size)
{
    struct ppc_rj_rec r;
    size_t at = ppc_rj_head_ok(data, size) == 0 ? PPC_RJ_HEAD_LEN : 0;
    int k;

    while ((k = ppc_rj_get(data + at, size - at, &r)) > 0) {
        if ((size_t)k > size - at) {
            fuzz_fail("a journal record past its bytes");
        }
        rj_check(data + at, k, &r);
        at += (size_t)k;
    }
    if (size >= 1 && size - 1 <= PPC_RJ_REC_MAX - PPC_RJ_REC_HEAD) {
        uint32_t len = (uint32_t)size - 1u;
        uint8_t *h = malloc(PPC_RJ_REC_HEAD + len); /* exactly its bytes */
        uint32_t crc;

        if (!h) {
            abort();
        }
        h[0] = data[0];
        h[1] = 0;
        h[2] = (uint8_t)len;
        h[3] = (uint8_t)(len >> 8);
        memcpy(h + PPC_RJ_REC_HEAD, data + 1, len);
        crc = ppc_rj_crc32(ppc_rj_crc32(0, h, 4), h + PPC_RJ_REC_HEAD, len);
        h[4] = (uint8_t)crc;
        h[5] = (uint8_t)(crc >> 8);
        h[6] = (uint8_t)(crc >> 16);
        h[7] = (uint8_t)(crc >> 24);
        k = ppc_rj_get(h, PPC_RJ_REC_HEAD + len, &r);
        if (k > 0) {
            if ((uint32_t)k != PPC_RJ_REC_HEAD + len) {
                fuzz_fail("a journal record shorter than its length");
            }
            rj_check(h, k, &r);
        }
        free(h);
    }
}

static int one(const uint8_t *data, size_t size)
{
    struct ppc_frame f;
    struct ppc_record r;
    struct ppc_row_text t;
    char name[PPC_NAME_TEXT];
    uint32_t pay;
    uint32_t keep;
    uint32_t next = 0;

    f.data = data;
    f.cap_len = (uint32_t)size;
    f.wire_len = (uint32_t)size + (size & 1u ? 100u : 0u);
    f.ts_ns = 0;
    f.pkttype = size ? (uint8_t)(data[0] % 5u) : PPC_PKT_UNKNOWN;
    pay = ppc_decode(&f, &r);
    keep = ppc_store_len(&r, pay, f.cap_len, (size & 2u) ? PPC_KEEP_FULL : PPC_KEEP_HEADERS);
    if (pay > f.cap_len || keep > f.cap_len) {
        fprintf(stderr, "ppc_fuzz: out of bounds: payload %u keep %u of %u\n", pay, keep, f.cap_len);
        abort();
    }
    {
        /* The findings on whatever the decoder made of it (M7): a small
         * table kept across inputs, so entries are found, made and
         * replaced; then the row's sentence with every finding set. */
        static struct ppc_signals sg;
        static uint32_t seq;
        uint32_t tcp_len = ppc_tcp_payload_len(data, f.cap_len, pay);

        if (!sg.flows && ppc_signals_init(&sg, 64) != 0) {
            abort();
        }
        r.rel_ns = (uint64_t)seq * 1000000u;
        r.signal = ppc_signals_segment(&sg, &r, tcp_len, data + pay, f.cap_len - pay, ++seq);
        if ((ppc_sig_findings(r.signal) & ~PPC_SIG_ALL) != 0 || ppc_sig_diag(r.signal) >= PPC_DIAG_COUNT ||
            sg.waiting > sg.cap || sg.dns_live > sg.dns_cap || sg.dns_waiting > sg.dns_live) {
            fprintf(stderr, "ppc_fuzz: findings out of range\n");
            abort();
        }
        if ((seq & 255u) == 0) {
            struct ppc_diag dg;

            ppc_signals_expire(&sg, r.rel_ns + PPC_DNS_WAIT_NS, NULL, NULL);
            ppc_signals_diag(&sg, &dg);
            if (dg.tcp_flows > sg.cap || dg.tcp_oneway > dg.tcp_flows) {
                fprintf(stderr, "ppc_fuzz: diagnosis out of range\n");
                abort();
            }
        }
        if (size & 4u) {
            r.signal = PPC_SIG_ALL;
            if (r.info == PPC_INFO_TCP) {
                r.signal |= PPC_DIAG_DNS_QUERY << PPC_DIAG_SHIFT; /* the inspector looks for the message */
            }
        }
    }
    {
        /* The network intelligence on the same frame (M12.1): its tables
         * kept across inputs, so devices, pairs and transactions are found,
         * made and replaced; its counts stay inside its tables, and what it
         * hands out is what it holds. */
        static struct ppc_net nt;
        static uint32_t nseq;
        struct ppc_net_totals tt;

        if (!nt.mem && ppc_net_init(&nt) != 0) {
            abort();
        }
        ppc_net_frame(&nt, &r, data, f.cap_len, pay, ++nseq);
        if (nt.waiting > PPC_NET_WAITS || nt.st.dhcp_waiting > PPC_NET_DHCP || nt.st.hosts > PPC_NET_HOSTS ||
            nt.st.arp_binds > PPC_NET_BINDS || nt.st.dhcp_servers > PPC_NET_SERVERS) {
            fprintf(stderr, "ppc_fuzz: network tables out of range\n");
            abort();
        }
        if ((nseq & 255u) == 0) {
            const struct ppc_net_host *hs[PPC_NET_WIRE_HOSTS];
            const struct ppc_net_event *ev[PPC_NET_EVENTS];
            unsigned n = ppc_net_events(&nt, ev, PPC_NET_EVENTS);
            unsigned k;

            ppc_net_expire(&nt, r.rel_ns + PPC_NET_DHCP_WAIT_NS);
            ppc_net_totals(&nt, &tt);
            if (ppc_net_top(&nt, hs, PPC_NET_WIRE_HOSTS) > PPC_NET_WIRE_HOSTS || n > PPC_NET_EVENTS ||
                tt.events_warn + tt.events_note > PPC_NET_EVENTS) {
                fprintf(stderr, "ppc_fuzz: network lists out of range\n");
                abort();
            }
            for (k = 0; k < n; k++) {
                if (ev[k]->kind == PPC_NK_NONE || ev[k]->kind >= PPC_NK_COUNT || ev[k]->sev > PPC_NS_WARN) {
                    fprintf(stderr, "ppc_fuzz: an event of no kind\n");
                    abort();
                }
            }
            if ((nseq & 4095u) == 0) {
                ppc_net_blind(&nt);
            }
        }
    }
    port_one(data, f.cap_len, &r, pay, keep, (size & 2u) != 0);
    flow_one(data, f.cap_len, &r, pay);
    expr_one(data, size, &r);
    proto_one(data, size);
    ppc_format_row(&r, data, keep, &t);
    ds_kept = keep;
    ppc_dissect(&r, data, keep, ds_item, NULL);
    {
        struct ppc_endpoint es;
        struct ppc_endpoint ed;
        char hex[PPC_HEX_TEXT];
        char ascii[PPC_ASCII_TEXT];

        ppc_endpoints(&r, &es, &ed);
        if (!ds_clean(es.sub, sizeof(es.sub)) || !text_ok(es.addr, sizeof(es.addr)) ||
            !text_ok(ed.filter, sizeof(ed.filter))) {
            fprintf(stderr, "ppc_fuzz: unclean ends\n");
            abort();
        }
        if (keep) {
            ppc_hex_line(data, keep, (keep - 1u) & ~7u, hex, sizeof(hex), ascii, sizeof(ascii));
            if (!text_ok(hex, sizeof(hex)) || !text_ok(ascii, sizeof(ascii))) {
                fprintf(stderr, "ppc_fuzz: unclean hex\n");
                abort();
            }
        }
    }
    if (!text_ok(t.info, sizeof(t.info)) || !text_ok(t.src, sizeof(t.src)) || !text_ok(t.dst, sizeof(t.dst)) ||
        !text_ok(t.word, sizeof(t.word)) || !text_ok(t.dir, sizeof(t.dir))) {
        fprintf(stderr, "ppc_fuzz: unprintable row text\n");
        abort();
    }
    /* The name reader on its own, from every offset a name could start at. */
    if (size > 12) {
        ppc_dns_name(data, (uint32_t)size, 12, name, sizeof(name), &next);
        if (!text_ok(name, sizeof(name)) || (next && next > size)) {
            fprintf(stderr, "ppc_fuzz: bad name\n");
            abort();
        }
    }
    rj_one(data, size);
    return 0;
}

/* ---- the pcapng reader on whole files (EVIDENCE OUT) -------------------------------------------- */

static struct ppc_pcapng_reader ng_rd;
static int ng_fd = -1;
static uint64_t ng_files;

/* A file's bytes through the reader, from a memory file: a refusal says
 * why in clean text, every packet lies inside the reader's block with a
 * direction it may give, damage is never forgotten, and the first packets
 * go down the packet path, each in a heap copy of exactly its bytes. */
static void ng_one(const uint8_t *data, size_t size)
{
    struct ppc_frame f;
    unsigned k = 0;
    int r;

    if (ng_fd < 0) {
        ng_fd = memfd_create("ppc_fuzz", MFD_CLOEXEC);
        if (ng_fd < 0) {
            fuzz_fail("no memory file for the pcapng reader");
        }
    }
    if (ftruncate(ng_fd, 0) != 0 || lseek(ng_fd, 0, SEEK_SET) != 0 ||
        (size && write(ng_fd, data, size) != (ssize_t)size) || lseek(ng_fd, 0, SEEK_SET) != 0) {
        fuzz_fail("the memory file cannot be written");
    }
    ng_files++;
    if (ppc_pcapng_open(&ng_rd, ng_fd) != 0) {
        if (!ng_rd.why[0] || !text_ok(ng_rd.why, sizeof(ng_rd.why))) {
            fuzz_fail("a pcapng refusal without a clean reason");
        }
        return;
    }
    if ((ng_rd.linktype != 1u && ng_rd.linktype != 127u) || ng_rd.ts_div == 0) {
        fuzz_fail("a pcapng interface out of range");
    }
    while ((r = ppc_pcapng_next(&ng_rd, &f)) == 1) {
        if (f.data < ng_rd.buf || f.cap_len > sizeof(ng_rd.buf) ||
            (size_t)(f.data - ng_rd.buf) + f.cap_len > sizeof(ng_rd.buf) || f.wire_len < f.cap_len ||
            (f.pkttype != PPC_PKT_HOST && f.pkttype != PPC_PKT_OUTGOING && f.pkttype != PPC_PKT_UNKNOWN)) {
            fuzz_fail("a pcapng packet out of its block");
        }
        if (k++ < 4u) {
            uint8_t *h = malloc(f.cap_len ? f.cap_len : 1);

            if (!h) {
                abort();
            }
            memcpy(h, f.data, f.cap_len);
            one(h, f.cap_len);
            free(h);
        }
    }
    if (r < 0 && (!ng_rd.why[0] || !text_ok(ng_rd.why, sizeof(ng_rd.why)))) {
        fuzz_fail("pcapng damage without a clean reason");
    }
    if (ppc_pcapng_next(&ng_rd, &f) != r) {
        fuzz_fail("the pcapng reader forgot how it ended");
    }
}

#ifdef PPC_LIBFUZZER
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (ppc_pcapng_sniff(data, size)) {
        ng_one(data, size);
    }
    return one(data, size);
}
#else

#define CORPUS_MAX 4096
#define INPUT_MAX 2048

static uint8_t *corpus[CORPUS_MAX];
static uint32_t corpus_len[CORPUS_MAX];
static unsigned corpus_n;
static uint64_t rng = 0x9e3779b97f4a7c15ull;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (uint32_t)(rng >> 16);
}

static void add_seed(const uint8_t *b, uint32_t n)
{
    if (corpus_n >= CORPUS_MAX) {
        return;
    }
    if (n > INPUT_MAX) {
        n = INPUT_MAX;
    }
    corpus[corpus_n] = malloc(n ? n : 1);
    if (!corpus[corpus_n]) {
        return;
    }
    memcpy(corpus[corpus_n], b, n);
    corpus_len[corpus_n++] = n;
}

/* PORT's frames as seeds, whatever the fixture directories hold. */
static void add_port_seeds(void)
{
    static struct fb pf;
    struct pf_lldp l = { 1, 0, "Gi1/0/14", 120, "sw-access-12.example.net", "desk 3.14", 0x14, 0x04, 20, 30, 2, 0 };
    struct pf_cdp c = { 1, "sw-access-12.example.net", "GigabitEthernet1/0/14", 0x28, 20, 30, 180, 2 };
    struct pf_bpdu b = { 1, 3, 2, 0x3c, 0x8000, 0, 4, 0x8000, 1, 0x8001, 0, 2, "region-a" };
    uint8_t a[16];
    uint8_t t[16];

    pf_lldp_frame(&pf, &l);
    add_seed(pf.b, pf.n);
    l.vid = 20;
    l.ttl = 0;
    pf_lldp_frame(&pf, &l);
    add_seed(pf.b, pf.n);
    pf_cdp_frame(&pf, &c);
    add_seed(pf.b, pf.n);
    pf_bpdu_frame(&pf, &b);
    add_seed(pf.b, pf.n);
    b.version = 2;
    b.pvst_vlan = 20;
    pf_bpdu_frame(&pf, &b);
    add_seed(pf.b, pf.n);
    b.version = 0;
    b.type = 0x80;
    b.pvst_vlan = 0;
    pf_bpdu_frame(&pf, &b);
    add_seed(pf.b, pf.n);
    pf_eapol_frame(&pf, 1, 0, 1, 1, 1, NULL, 0, 0);
    add_seed(pf.b, pf.n);
    pf_eapol_frame(&pf, 2, 0, 2, 1, 1, "alice@example.net", 17, 30);
    add_seed(pf.b, pf.n);
    pf_ra_frame(&pf, 1, 0xc8, 1800, 1, 86400, 1500);
    add_seed(pf.b, pf.n);
    pf_gua6(a, 0, 0x10);
    pf_gua6(t, 0, 0x20);
    pf_nsna_frame(&pf, 135, 0x10, a, t, 0x10, 0, 255);
    add_seed(pf.b, pf.n);
    pf_nsna_frame(&pf, 136, 0x20, t, t, 0x20, 0xe0, 255);
    add_seed(pf.b, pf.n);
    pf_d6_frame(&pf, 1, 0x123456, 0x31, 0, 0, 0);
    add_seed(pf.b, pf.n);
    pf_d6_frame(&pf, 7, 0x123456, 0x31, 0x41, 0x100, 1);
    add_seed(pf.b, pf.n);
}

/* EVIDENCE OUT's expressions and lines as seeds (text, for expr_one and
 * proto_one; the decoder takes them too). */
static void add_evidence_seeds(void)
{
    static const char *const seeds[] = {
        "tcp and port 443",
        "src host 192.0.2.10 or dst host 2001:db8::a",
        "not (arp or dns) and len >= 64",
        "net 198.51.100.0/24 and not net 2001:db8::/32",
        "vlan 20 and mac 02:00:5e:10:00:01 and dst mac ff:ff:ff:ff:ff:ff",
        "time 0.5-9.000000001 and finding retrans",
        "flow 1 or flow 2 or pinned or finding",
        "in or out or not in and not out",
        "portrange 1000-2000 udp len<60 len 100-200",
        "(((((((( tcp ))))))))",
        "lldp or cdp or stp or eapol or other or icmp or icmp6 or dhcp or dhcp6 or mdns or ntp or ip or ip6",
        "TCP Port 80 And Not Src Port 80",
        "vexpr 1 time tcp and port 443",
        "export 7 1 0 0 0 0 0 - host 192.0.2.10",
        "xcount 3 3 2 2 0 0 0 02:00:5e:10:00:01 -",
        "vexpr.ok\t1\ttcp and port 443",
        "vexpr.bad\t1\t5\tPORT OUT OF RANGE",
        "xcount\t1\t10\t6\t4\t0\t100",
        "export.run\t1\t5\t9",
        "export.done\t9\t1\t1\t5\t0\texport-20261215-153000-flow.pcapng",
        "export.fail\t3\tstate",
    };
    unsigned i;

    for (i = 0; i < sizeof(seeds) / sizeof(seeds[0]); i++) {
        add_seed((const uint8_t *)seeds[i], (uint32_t)strlen(seeds[i]));
    }
}

/* A recording's journal (rj_one): each type alone, as its type and payload,
 * and all of them as a journal's bytes. */
static void add_journal_seeds(void)
{
    static struct ppc_rj_rec r;
    uint8_t whole[INPUT_MAX];
    size_t n = PPC_RJ_HEAD_LEN;
    unsigned t;

    ppc_rj_head(whole, sizeof(whole));
    for (t = 1; t < PPC_RJ_TYPES; t++) {
        uint8_t b[PPC_RJ_REC_MAX];
        int k;

        memset(&r, 0, sizeof(r));
        r.type = (uint8_t)t;
        if (t == PPC_RJ_SESSION) {
            r.u.session.limit_s = 3600;
            r.u.session.budget = 256u << 20;
            r.u.session.roll = PPC_REC_ROLL;
            memcpy(r.u.session.iface, "eth0", 5);
            memcpy(r.u.session.version, "0.6.0", 6);
        } else if (t == PPC_RJ_EVENT) {
            r.u.event.src = PPC_RJ_SRC_NET;
            r.u.event.kind = PPC_NK_ARP_CONFLICT;
            memcpy(r.u.event.a, "192.0.2.10", 11);
            memcpy(r.u.event.mac, "02:00:5e:10:00:01", 18);
        } else if (t == PPC_RJ_FLOWS_T) {
            r.u.flows.n = 2;
            r.u.flows.f[0].alen = 4;
            r.u.flows.f[1].alen = 16;
        } else if (t == PPC_RJ_SEG_OPEN || t == PPC_RJ_SEG_CLOSE || t == PPC_RJ_SEG_GONE) {
            r.u.seg.n = 1;
        } else if (t == PPC_RJ_END) {
            r.u.end.why = PPC_REC_END_USER;
        }
        k = ppc_rj_put(b, sizeof(b), &r);
        if (k < 0) {
            fuzz_fail("a journal seed is not written");
        }
        if (n + (size_t)k <= sizeof(whole)) {
            memcpy(whole + n, b, (size_t)k);
            n += (size_t)k;
        }
        b[PPC_RJ_REC_HEAD - 1u] = (uint8_t)t; /* its type beside its payload */
        add_seed(b + PPC_RJ_REC_HEAD - 1u, (uint32_t)k - PPC_RJ_REC_HEAD + 1u);
    }
    add_seed(whole, (uint32_t)n);
}

/* Whole pcapng files, for the reader (ng_one). */
#define FCORPUS_MAX 64
#define FILE_MAX (64u * 1024u)

static uint8_t *fcorpus[FCORPUS_MAX];
static uint32_t fcorpus_len[FCORPUS_MAX];
static unsigned fcorpus_n;

static void add_file_seed(const uint8_t *b, size_t n)
{
    if (fcorpus_n >= FCORPUS_MAX) {
        return;
    }
    if (n > FILE_MAX) {
        n = FILE_MAX;
    }
    fcorpus[fcorpus_n] = malloc(n ? n : 1);
    if (!fcorpus[fcorpus_n]) {
        return;
    }
    memcpy(fcorpus[fcorpus_n], b, n);
    fcorpus_len[fcorpus_n++] = (uint32_t)n;
}

/* Files the writer makes, whatever the fixture directories hold: every
 * block and option it writes, Ethernet and radiotap. */
static void add_ng_seeds(void)
{
    static uint8_t file[FILE_MAX];
    static uint8_t blk[4096];
    static const char *const lines[] = { "PacketShark: HEADERS: headers and network plumbing only, no payload",
                                         "PacketShark: capture filter: IP AND ARP" };
    static const char *const cm[] = { "PacketShark: 3 packets before this one are not in this file: they left the buffer",
                                      "PacketShark: MARK 1 \xc2\xb7 00:01 into the capture",
                                      "PacketShark: RETRANSMISSION" };
    struct ppc_pcapng_section s = { "Doors 0.6.0", "PacketShark 0.6.0 (protocol 13)", lines, 2 };
    struct ppc_pcapng_iface ifc = { 1, 65535, "eth0", "HEADERS", "ip or ip6 or arp" };
    struct ppc_pcapng_stats st = { 1, 2, 3, 4, 5, 6, 1, 1, 1, 1 };
    unsigned lt;

    for (lt = 0; lt < 2; lt++) {
        size_t n = 0;
        int k;
        int i;

        ifc.linktype = lt ? 127 : 1;
        k = ppc_pcapng_section(blk, sizeof(blk), &s);
        memcpy(file + n, blk, (size_t)k);
        n += (size_t)k;
        k = ppc_pcapng_iface(blk, sizeof(blk), &ifc);
        memcpy(file + n, blk, (size_t)k);
        n += (size_t)k;
        for (i = 0; i < 8; i++) {
            uint8_t b[1600];
            uint32_t len = ppc_synth_frame((uint64_t)i, 11, b);

            k = ppc_pcapng_packet(blk, sizeof(blk), 1735776000000000000ull + (uint64_t)i * 1000u, b,
                                  len > 1200u ? 1200u : len, len, (unsigned)i % 3u, cm, (uint32_t)i % 4u);
            if (k > 0 && n + (size_t)k < sizeof(file)) {
                memcpy(file + n, blk, (size_t)k);
                n += (size_t)k;
            }
        }
        k = ppc_pcapng_stats(blk, sizeof(blk), 1735776001000000000ull, &st);
        memcpy(file + n, blk, (size_t)k);
        n += (size_t)k;
        add_file_seed(file, n);
    }
}

static void load_dir(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;

    while (d && (e = readdir(d)) != NULL) {
        char path[512];
        static struct ppc_capfile rd;
        struct ppc_frame f;
        size_t l = strlen(e->d_name);
        int ng = l > 7 && strcmp(e->d_name + l - 7, ".pcapng") == 0;

        if (!ng && (l < 6 || strcmp(e->d_name + l - 5, ".pcap") != 0)) {
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (ng) {
            /* the whole file for the reader, its packets for the packet path */
            static uint8_t whole[FILE_MAX];
            FILE *fp = fopen(path, "rb");

            if (fp) {
                add_file_seed(whole, fread(whole, 1, sizeof(whole), fp));
                fclose(fp);
            }
        }
        if (ppc_capfile_open(&rd, path) != 0) {
            continue;
        }
        while (ppc_capfile_next(&rd, &f) == 1) {
            add_seed(f.data, f.cap_len);
        }
        ppc_capfile_close(&rd);
    }
    if (d) {
        closedir(d);
    }
}

/* A file's mutation: where pcapng keeps its lengths, types and option
 * codes (32-bit fields at 4-byte offsets, 16-bit codes and lengths), cuts,
 * and one block's bytes copied over another's. */
static uint32_t mutate_file(uint8_t *b, uint32_t n)
{
    static const uint32_t v32[] = { 0,   4,          8,          12,         16,          20,          28,
                                    32,  0xffffffffu, 0x80000000u, 0x0A0D0D0Au, 0x1A2B3C4Du, 0x4D3C2B1Au, 1,
                                    2,   3,          5,          6,          0x00000BADu, PPC_PCAPNG_BLOCK_MAX,
                                    PPC_PCAPNG_BLOCK_MAX + 4u };
    static const uint16_t v16[] = { 0, 1, 2, 3, 4, 8, 9, 11, 14, 0x80, 0xffff, 512, 13 };
    unsigned k;
    unsigned edits = 1 + rnd() % 6u;

    for (k = 0; k < edits; k++) {
        switch (rnd() % 6u) {
        case 0:
            if (n) {
                b[rnd() % n] ^= (uint8_t)(1u << (rnd() % 8u));
            }
            break;
        case 1:
            if (n) {
                b[rnd() % n] = (uint8_t)rnd();
            }
            break;
        case 2:
            if (n >= 4) {
                uint32_t at = (rnd() % (n / 4u)) * 4u;
                uint32_t x = v32[rnd() % (sizeof(v32) / sizeof(v32[0]))];

                b[at] = (uint8_t)x;
                b[at + 1] = (uint8_t)(x >> 8);
                b[at + 2] = (uint8_t)(x >> 16);
                b[at + 3] = (uint8_t)(x >> 24);
            }
            break;
        case 3:
            if (n >= 2) {
                uint32_t at = (rnd() % (n / 2u)) * 2u;
                uint16_t x = v16[rnd() % (sizeof(v16) / sizeof(v16[0]))];

                b[at] = (uint8_t)x;
                b[at + 1] = (uint8_t)(x >> 8);
            }
            break;
        case 4:
            if (n) {
                n = rnd() % (n + 1u);
            }
            break;
        default:
            if (n >= 8) {
                uint32_t from = (rnd() % (n / 4u)) * 4u;
                uint32_t to = (rnd() % (n / 4u)) * 4u;
                uint32_t len = 4u * (1u + rnd() % 64u);

                if (from + len > n) {
                    len = n - from;
                }
                if (to + len > FILE_MAX) {
                    len = FILE_MAX - to;
                }
                memmove(b + to, b + from, len);
                if (to + len > n) {
                    n = to + len;
                }
            }
            break;
        }
    }
    return n;
}

static uint32_t mutate(uint8_t *b, uint32_t n)
{
    unsigned k;
    unsigned edits = 1 + rnd() % 8u;

    for (k = 0; k < edits; k++) {
        switch (rnd() % 7u) {
        case 0: /* flip a bit */
            if (n) {
                b[rnd() % n] ^= (uint8_t)(1u << (rnd() % 8u));
            }
            break;
        case 1: /* a random byte */
            if (n) {
                b[rnd() % n] = (uint8_t)rnd();
            }
            break;
        case 2: /* an interesting byte: lengths, pointers, ends */
            if (n) {
                static const uint8_t v[] = { 0, 1, 0x3f, 0x40, 0x7f, 0x80, 0xc0, 0xff, 5, 15, 53 };

                b[rnd() % n] = v[rnd() % sizeof(v)];
            }
            break;
        case 3: /* cut */
            if (n) {
                n = rnd() % (n + 1u);
            }
            break;
        case 4: /* grow with random bytes */
            while (n < INPUT_MAX && (rnd() & 3u)) {
                b[n++] = (uint8_t)rnd();
            }
            break;
        case 5: /* splice another seed's tail */
            if (corpus_n) {
                unsigned o = rnd() % corpus_n;
                uint32_t at = n ? rnd() % n : 0;
                uint32_t from = corpus_len[o] ? rnd() % corpus_len[o] : 0;
                uint32_t len = corpus_len[o] - from;

                if (at + len > INPUT_MAX) {
                    len = INPUT_MAX - at;
                }
                memcpy(b + at, corpus[o] + from, len);
                n = at + len;
            }
            break;
        default: /* a 16-bit field set to a boundary */
            if (n > 1) {
                static const uint16_t v[] = { 0, 1, 20, 40, 0x0800, 0x86dd, 0x8100, 0xffff, 0xc00c };
                uint32_t at = rnd() % (n - 1u);
                uint16_t x = v[rnd() % (sizeof(v) / sizeof(v[0]))];

                b[at] = (uint8_t)(x >> 8);
                b[at + 1] = (uint8_t)x;
            }
            break;
        }
    }
    return n;
}

int main(int argc, char **argv)
{
    double seconds = 10.0;
    uint64_t runs = 0;
    struct timespec t0;
    struct timespec t;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-seconds") == 0 && i + 1 < argc) {
            seconds = atof(argv[++i]);
        } else if (strcmp(argv[i], "-seed") == 0 && i + 1 < argc) {
            rng = strtoull(argv[++i], NULL, 10) | 1u;
        } else {
            load_dir(argv[i]);
        }
    }
    /* The synthetic generator's frames too, PORT's, and the empty input. */
    for (i = 0; i < 64; i++) {
        uint8_t b[1600];

        add_seed(b, ppc_synth_frame((uint64_t)i, 11, b));
    }
    add_port_seeds();
    add_evidence_seeds();
    add_journal_seeds();
    add_seed((const uint8_t *)"", 0);
    add_ng_seeds();
    for (i = 0; i < (int)corpus_n; i++) {
        one(corpus[i], corpus_len[i]);
    }
    for (i = 0; i < (int)fcorpus_n; i++) {
        ng_one(fcorpus[i], fcorpus_len[i]);
    }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        static uint8_t buf[INPUT_MAX];
        unsigned s = rnd() % corpus_n;
        uint32_t n = corpus_len[s];
        double el;

        if ((runs & 7u) == 7u && fcorpus_n) {
            /* one input in eight: a whole pcapng file, mutated, in a heap
             * copy of exactly its bytes */
            static uint8_t fbuf[FILE_MAX];
            unsigned fs = rnd() % fcorpus_n;
            uint32_t fn = fcorpus_len[fs];
            uint8_t *h;

            memcpy(fbuf, fcorpus[fs], fn);
            fn = mutate_file(fbuf, fn);
            h = malloc(fn ? fn : 1);
            if (!h) {
                abort();
            }
            memcpy(h, fbuf, fn);
            ng_one(h, fn);
            free(h);
        } else {
            memcpy(buf, corpus[s], n);
            n = mutate(buf, n);
            /* Exactly n bytes on the heap: a read past the input is a heap
             * overflow ASan reports, not a read of the static buffer's tail. */
            {
                uint8_t *h = malloc(n ? n : 1);

                memcpy(h, buf, n);
                one(h, n);
                free(h);
            }
        }
        runs++;
        if ((runs & 1023u) == 0) {
            clock_gettime(CLOCK_MONOTONIC, &t);
            el = (double)(t.tv_sec - t0.tv_sec) + (double)(t.tv_nsec - t0.tv_nsec) / 1e9;
            if (el >= seconds) {
                break;
            }
        }
    }
    printf("ppc_fuzz: %llu pcapng files read from %u file seeds\n", (unsigned long long)ng_files, fcorpus_n);
    printf("ppc_fuzz: %llu inputs in %.0f s from %u seeds, no finding\n", (unsigned long long)runs, seconds, corpus_n);
    printf("ppc_fuzz: %llu compiled as expressions, %llu protocol 13 lines parsed and formatted back\n",
           (unsigned long long)expr_compiled, (unsigned long long)proto_parsed);
    printf("ppc_fuzz: %llu journal records read and written back, the history asked %llu times\n",
           (unsigned long long)rj_parsed, (unsigned long long)hist_asked);
    for (i = 0; i < (int)corpus_n; i++) {
        free(corpus[i]);
    }
    for (i = 0; i < (int)fcorpus_n; i++) {
        free(fcorpus[i]);
    }
    if (ng_fd >= 0) {
        close(ng_fd);
    }
    return 0;
}
#endif
