/*
 * PacketShark AIR's core (core/pocketpcap/ppc_air.c; protocol 8; ADR-016
 * amendment 4): radiotap, the 802.11 decoder, pseudonyms, what HEADERS
 * keeps, the nearby tables, the row text, the inspector, the channel plan,
 * the protocol's AIR lines, and a mutation fuzz of the decoder.
 *
 * The privacy invariant (rule 24) is checked over every frame of the
 * synthetic neighbourhood: no real station address survives in a stored
 * copy, a row or an inspector item.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_air.h"
#include "pocketpcap/ppc_dissect.h"
#include "pocketpcap/ppc_format.h"
#include "pocketpcap/ppc_proto.h"
#include "pocketpcap/ppc_source.h"
#include "pocketpcap/ppc_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failed++;
    }
}

/* The synthetic stations' real addresses (ppc_source_synth.c). */
static void real_sta(unsigned i, uint8_t m[6])
{
    m[0] = (i & 1u) ? 0x9a : 0x00;
    m[1] = 0x1b;
    m[2] = 0x5e;
    m[3] = 0x70;
    m[4] = 0x00;
    m[5] = (uint8_t)(0x10 + i);
}

static int has_real_sta(const uint8_t *b, size_t n)
{
    unsigned i;

    for (i = 0; i < 12; i++) {
        uint8_t m[6];

        real_sta(i, m);
        if (n >= 6 && memmem(b, n, m, 6)) {
            return 1;
        }
    }
    return 0;
}

static int text_has_real_sta(const char *t)
{
    unsigned i;

    for (i = 0; i < 12; i++) {
        uint8_t m[6];
        char a[24];

        real_sta(i, m);
        snprintf(a, sizeof(a), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
        if (strstr(t, a)) {
            return 1;
        }
    }
    return 0;
}

/* ---- radiotap ------------------------------------------------------------------------ */

static void test_radiotap(void)
{
    /* the header of a frame the gate captured on Unit B (mac80211, three
     * present words: the combined signal, then one per antenna); 38 bytes,
     * no address in it */
    static const uint8_t real[38] = { 0x00, 0x00, 0x26, 0x00, 0x2f, 0x40, 0x00, 0xa0, 0x20, 0x08, 0x00, 0xa0, 0x20,
                                      0x08, 0x00, 0x00, 0x2e, 0x77, 0x0d, 0x20, 0x00, 0x00, 0x00, 0x00, 0x10, 0x02,
                                      0x6c, 0x09, 0xa0, 0x00, 0xb5, 0x00, 0x00, 0x00, 0xb5, 0x00, 0x00, 0x01 };
    uint8_t b[600];
    struct ppc_rtap rt;

    check("a mac80211 header of three words parses", ppc_rtap_parse(real, sizeof(real), &rt) == 0);
    check("its length, flags (FCS), rate, channel and signal", rt.len == 38 && rt.words == 3 && rt.has_flags &&
                                                                    (rt.flags & PPC_RT_F_FCS) && rt.rate == 2 &&
                                                                    rt.freq == 2412 && rt.signal == -75 && !rt.partial);
    check("its per-antenna signals come from the later words", rt.chains >= 1 && rt.chain_signal[0] == -75);
    check("the receiver's TSF is read", rt.has_tsft && rt.tsft == 0x200d772eull);
    check("nothing: refused", ppc_rtap_parse(real, 7, &rt) != 0);
    memcpy(b, real, sizeof(real));
    b[0] = 1;
    check("a version other than 0: refused", ppc_rtap_parse(b, sizeof(real), &rt) != 0);
    b[0] = 0;
    b[2] = 200;
    check("a length past the bytes: refused", ppc_rtap_parse(b, sizeof(real), &rt) != 0);
    /* nine present words, each saying another follows */
    memset(b, 0, sizeof(b));
    b[2] = 60;
    {
        int i;

        for (i = 0; i < 9; i++) {
            b[4 + 4 * i + 3] = 0x80;
        }
    }
    check("more present words than the walk follows: read as partial, not past the bytes",
          ppc_rtap_parse(b, 60, &rt) == 0 && rt.partial);
    /* a field past the header's end */
    memset(b, 0, sizeof(b));
    b[2] = 10;
    b[4] = 0x01; /* TSFT: 8 bytes at offset 8, past 10 */
    check("a field that does not fit: partial", ppc_rtap_parse(b, 10, &rt) == 0 && rt.partial && !rt.has_tsft);
    /* a vendor namespace */
    memset(b, 0, sizeof(b));
    b[2] = 16;
    b[4] = 0x02;
    b[7] = 0xc0; /* bit 30 and 31: a vendor word follows */
    b[11] = 0x00;
    check("a vendor namespace ends the walk", ppc_rtap_parse(b, 16, &rt) == 0 && rt.partial && rt.has_flags);
}

/* ---- pseudonyms ---------------------------------------------------------------------- */

static void test_pseudonyms(void)
{
    uint8_t key[16];
    uint8_t msg[15];
    uint8_t m[6] = { 0x00, 0x1b, 0x5e, 0x70, 0x00, 0x10 };
    uint8_t p1[6];
    uint8_t p2[6];
    uint8_t k2[16];
    int i;

    for (i = 0; i < 16; i++) {
        key[i] = (uint8_t)i;
        k2[i] = (uint8_t)(i + 1);
    }
    for (i = 0; i < 15; i++) {
        msg[i] = (uint8_t)i;
    }
    /* the reference vectors of the SipHash paper's implementation */
    check("SipHash-2-4 of nothing", ppc_siphash24(key, msg, 0) == 0x726fdb47dd0e0e31ull);
    check("SipHash-2-4 of 15 bytes", ppc_siphash24(key, msg, 15) == 0xa129ca6149be45e5ull);
    ppc_air_pseudonym(key, m, p1);
    ppc_air_pseudonym(key, m, p2);
    check("a pseudonym is stable under one key", memcmp(p1, p2, 6) == 0);
    check("it is unicast and locally administered (0e)", p1[0] == PPC_AIR_PSEUDO_OCTET && ppc_air_is_pseudo(p1));
    ppc_air_pseudonym(k2, m, p2);
    check("another session's key gives another pseudonym", memcmp(p1, p2, 6) != 0);
    check("it is not the address", memcmp(p1, m, 6) != 0);
}

/* ---- decode, keep, tables ----------------------------------------------------------- */

struct said_log {
    unsigned n[6];
};

static void on_said(void *ctx, const struct ppc_air_said *s)
{
    struct said_log *l = ctx;

    if ((unsigned)s->ev < 6) {
        l->n[s->ev]++;
    }
}

struct items {
    int bad;
    int layers;
    char ssid_field[64];
};

static void on_item(void *ctx, const struct ppc_ds_item *it)
{
    struct items *x = ctx;

    if (text_has_real_sta(it->text) || text_has_real_sta(it->filter)) {
        x->bad = 1;
    }
    if (it->kind == PPC_DS_LAYER) {
        x->layers++;
    }
}

static void test_neighbourhood(void)
{
    static struct ppc_air a;
    static uint8_t buf[2048];
    struct said_log log;
    uint8_t key[16] = { 7, 7, 7 };
    unsigned leaks = 0;
    unsigned raw_with_sta = 0;
    unsigned row_leaks = 0;
    unsigned item_leaks = 0;
    unsigned probe_names = 0;
    unsigned data_bodies = 0;
    unsigned fcs_kept = 0;
    unsigned no_layers = 0;
    unsigned i;
    struct ppc_air_totals t;
    int dl = 0;
    int cafe = 0;
    int hidden = 0;
    unsigned randomised = 0;

    memset(&log, 0, sizeof(log));
    check("the tables allocate", ppc_air_init(&a) == 0);
    ppc_air_set_key(&a, key);
    ppc_air_listen(&a, on_said, &log);
    for (i = 0; i < 20000; i++) {
        uint32_t n = ppc_synth_air_frame(i, 1, buf);
        struct ppc_record r;
        struct ppc_air_frame f;
        struct ppc_row_text row;
        struct items it;
        unsigned type;
        unsigned sub;

        raw_with_sta += has_real_sta(buf, n); /* the control: the detector does see real addresses */
        ppc_air_decode(&a, buf, n, n, &r, &f);
        ppc_air_account(&a, &r, &f, i + 1, (uint64_t)i * 1000000u);
        leaks += has_real_sta(f.bytes, f.len);
        ppc_format_row(&r, f.bytes, f.keep_headers, &row);
        row_leaks += text_has_real_sta(row.src) || text_has_real_sta(row.dst) || text_has_real_sta(row.info);
        memset(&it, 0, sizeof(it));
        ppc_dissect(&r, f.bytes, f.keep_headers, on_item, &it);
        item_leaks += it.bad;
        no_layers += it.layers < 3;
        type = r.app >> 4;
        sub = r.app & 0x0fu;
        if (type == 0 && sub == PPC_AIR_ST_PROBE_REQ &&
            memmem(f.bytes, f.keep_headers, "HOME-NETWORK", 12) != NULL) {
            probe_names++;
        }
        if (type == 2 && f.keep_headers > f.bytes[2] + 26u + 4u) {
            data_bodies++;
        }
        fcs_kept += f.len != n - 4u;
    }
    check("control: the raw frames do carry real station addresses", raw_with_sta > 10000);
    check("rule 24: no real station address in any stored copy (20000 frames)", leaks == 0);
    check("rule 24: nor in any row", row_leaks == 0);
    check("rule 24: nor in any inspector item", item_leaks == 0);
    check("rule 25: HEADERS keeps no probed network name", probe_names == 0);
    check("rule 25: HEADERS keeps no data body", data_bodies == 0);
    check("the FCS is never stored", fcs_kept == 0);
    check("every frame has a frame, radiotap and 802.11 layer", no_layers == 0);
    ppc_air_totals(&a, &t);
    check("six access points, twelve stations, six channels", t.bss == 6 && t.sta == 12 && t.chans == 6);
    for (i = 0; i < a.nbss; i++) {
        dl |= strcmp(a.bss[i].ssid, "DOORS-LAB") == 0 && a.bss[i].sec == PPC_AIR_SEC_WPA23 && a.bss[i].chan == 1;
        cafe |= strcmp(a.bss[i].ssid, "Cafe Guest") == 0 && a.bss[i].sec == PPC_AIR_SEC_OPEN;
        hidden |= a.bss[i].hidden && a.bss[i].sec == PPC_AIR_SEC_WPA2 && a.bss[i].chan == 11;
    }
    check("names, channels and security are read from beacons", dl && cafe);
    check("a hidden network is listed as hidden", hidden);
    for (i = 0; i < a.nsta; i++) {
        randomised += a.sta[i].randomised;
        if (!ppc_air_is_pseudo(a.sta[i].mac)) {
            randomised = 1000;
        }
    }
    check("every station is a pseudonym; the randomised ones are flagged", randomised == 6);
    check("events: access points, stations, joins and leaves",
          log.n[PPC_AIR_EV_BSS_NEW] == 6 && log.n[PPC_AIR_EV_STA_NEW] == 12 && log.n[PPC_AIR_EV_JOIN] > 0 &&
              log.n[PPC_AIR_EV_LEAVE] > 0);
    check("beacons and probes counted", t.beacons > 7000 && t.probe_req > 1000 && t.probe_resp > 1000);
    ppc_air_tuned(&a, 0, 0, 2412);
    ppc_air_tuned(&a, 2412, 250, 5180);
    check("the tuner's dwell is booked to the channel it left", t.hops == 0);
    ppc_air_totals(&a, &t);
    {
        unsigned c;
        uint64_t dwell = 0;

        for (c = 0; c < PPC_AIR_CHANS; c++) {
            if (a.chans[c].used && a.chans[c].freq == 2412) {
                dwell = a.chans[c].dwell_ms;
            }
        }
        check("... 250 ms on 2412 MHz, one hop, now on 5180", dwell == 250 && t.hops == 1 && t.cur_freq == 5180);
    }
    ppc_air_free(&a);
}

static void test_keep_and_cuts(void)
{
    static struct ppc_air a;
    static uint8_t buf[2048];
    unsigned i;
    unsigned leaks = 0;
    unsigned cut_ok = 1;

    ppc_air_init(&a);
    /* every frame cut at every length: no partial address may survive */
    for (i = 0; i < 600; i++) {
        uint32_t n = ppc_synth_air_frame(i, 3, buf);
        uint32_t cut;

        for (cut = 0; cut <= n && cut < 120; cut++) {
            struct ppc_record r;
            struct ppc_air_frame f;

            ppc_air_decode(&a, buf, cut, n, &r, &f);
            leaks += has_real_sta(f.bytes, f.len);
            if (f.len > cut || f.keep_headers > f.len) {
                cut_ok = 0;
            }
        }
    }
    check("a frame cut anywhere keeps no real address", leaks == 0);
    check("never more bytes than were captured", cut_ok);
    {
        uint8_t big[600];
        struct ppc_record r;
        struct ppc_air_frame f;

        memset(big, 0, sizeof(big));
        big[2] = 0x40;
        big[3] = 0x02; /* radiotap of 576 bytes: longer than the copy keeps */
        ppc_air_decode(&a, big, sizeof(big), sizeof(big), &r, &f);
        check("an oversized radiotap header: malformed, nothing stored", (r.flags & PPC_F_MALFORMED) && f.len == 0);
    }
    ppc_air_free(&a);
}

/* ---- the view and the words --------------------------------------------------------- */

static void test_view(void)
{
    static uint8_t buf[2048];
    struct ppc_record r;
    struct ppc_air_frame f;
    struct ppc_filter flt;
    uint32_t n = 0;
    uint32_t i;

    /* find a protected data frame */
    for (i = 0; i < 500; i++) {
        n = ppc_synth_air_frame(i, 1, buf);
        ppc_air_decode(NULL, buf, n, n, &r, &f);
        if (r.cls == PPC_AC_PROTECTED) {
            break;
        }
    }
    check("a protected data frame is ENCRYPTED, QDATA", r.cls == PPC_AC_PROTECTED &&
                                                            strcmp(ppc_air_word(&r), "QDATA") == 0);
    memset(&flt, 0, sizeof(flt));
    flt.host_len = 6;
    memcpy(flt.host, r.src + 8, 6);
    check("a MAC filter matches the frame's BSSID", r.src[14] && ppc_filter_match(&flt, &r));
    flt.port = 443;
    flt.host_len = 0;
    check("a port filter never matches an AIR frame", !ppc_filter_match(&flt, &r));
}

/* ---- the channel plan and the protocol --------------------------------------------- */

static void test_plan_and_proto(void)
{
    struct ppc_air_plan p;
    struct ppc_cmd c;
    struct ppc_evt e;
    char buf[PPC_LINE_MAX];
    struct ppc_air_totals t;
    struct ppc_evt_air_bss b;
    struct ppc_evt_air_sta s;
    struct ppc_evt_air_ch ch;
    struct ppc_evt_air_fact fa;
    int i;

    check("a hop plan parses", ppc_air_plan_parse("20:250:1,6,11,36,40,44,48,149", &p) == 0 && p.n == 8 &&
                                   p.dwell_ms == 250 && p.chans[7] == 149);
    check("and formats back", ppc_air_plan_format(&p, buf, sizeof(buf)) > 0 &&
                                  strcmp(buf, "20:250:1,6,11,36,40,44,48,149") == 0);
    check("80 MHz on one 5 GHz channel", ppc_air_plan_parse("80:250:36", &p) == 0 && p.width == 80);
    check("refused: wide on 2.4 GHz", ppc_air_plan_parse("40:250:6", &p) != 0);
    check("refused: wide hopping", ppc_air_plan_parse("80:250:36,149", &p) != 0);
    check("refused: a dwell too short", ppc_air_plan_parse("20:50:1", &p) != 0);
    check("refused: a channel twice", ppc_air_plan_parse("20:250:1,6,1", &p) != 0);
    check("refused: channel 15", ppc_air_plan_parse("20:250:15", &p) != 0);
    check("refused: seventeen channels",
          ppc_air_plan_parse("20:250:1,2,3,4,5,6,7,8,9,10,11,12,13,36,40,44,48", &p) != 0);
    check("refused: junk", ppc_air_plan_parse("20:250:1;6", &p) != 0 && ppc_air_plan_parse("", &p) != 0);
    ppc_air_plan_parse("20:250:1,6,11", &p);
    check("an AIR start formats", ppc_cmd_format_start_air(buf, sizeof(buf), "wlan2", PPC_KEEP_HEADERS, 900, &p) > 0);
    check("and parses back as AIR", ppc_cmd_parse(buf, &c) == PPC_CMD_START && c.air && c.plan.n == 3 &&
                                        c.cfilter == PPC_CFILTER_ALL && !c.promisc && c.limit_s == 900);
    check("refused: an AIR start asking for promiscuous mode",
          ppc_cmd_parse("start wlan2 headers 1 all 900 air 20:250:1", &c) == PPC_CMD_BAD);
    check("refused: an AIR start with a capture filter",
          ppc_cmd_parse("start wlan2 headers 0 ip 900 air 20:250:1", &c) == PPC_CMD_BAD);
    check("an Ethernet start is unchanged", ppc_cmd_parse("start eth0 headers 0 all 900", &c) == PPC_CMD_START && !c.air);
    check("the air command", ppc_cmd_parse("air 7", &c) == PPC_CMD_AIR && c.req == 7);
    ppc_evt_format_medium(buf, sizeof(buf), 1, &p);
    check("medium air <plan>", ppc_evt_parse(buf, &e) == PPC_EVT_MEDIUM && e.u.medium.air && e.u.medium.plan.n == 3);
    ppc_evt_format_medium(buf, sizeof(buf), 0, NULL);
    check("medium eth", ppc_evt_parse(buf, &e) == PPC_EVT_MEDIUM && !e.u.medium.air);
    ppc_evt_format_medium(buf, sizeof(buf), 1, NULL);
    check("medium air - (a replay)", ppc_evt_parse(buf, &e) == PPC_EVT_MEDIUM && e.u.medium.air && e.u.medium.plan.n == 0);
    memset(&t, 0, sizeof(t));
    t.bss = 6;
    t.frames = 1ull << 40;
    t.cur_freq = 5180;
    t.chans = 9;
    check("the air line round-trips", ppc_evt_format_air(buf, sizeof(buf), &t) > 0 &&
                                          ppc_evt_parse(buf, &e) == PPC_EVT_AIR && e.u.air.bss == 6 &&
                                          e.u.air.frames == 1ull << 40 && e.u.air.cur_freq == 5180 && e.u.air.chans == 9);
    memset(&b, 0, sizeof(b));
    snprintf(b.bssid, sizeof(b.bssid), "02:d0:0a:00:00:01");
    b.freq = 2412;
    b.chan = 1;
    b.sec = PPC_AIR_SEC_WPA23;
    b.rssi = -48;
    b.rssi_max = -40;
    b.flags = PPC_AB_HT;
    snprintf(b.ssid, sizeof(b.ssid), "Two words\tand a tab");
    check("air.bss round-trips, its name sanitised",
          ppc_evt_format_air_bss(buf, sizeof(buf), &b) > 0 && ppc_evt_parse(buf, &e) == PPC_EVT_AIR_BSS &&
              e.u.air_bss.rssi == -48 && e.u.air_bss.sec == PPC_AIR_SEC_WPA23 &&
              strcmp(e.u.air_bss.ssid, "Two words.and a tab") == 0);
    memset(&s, 0, sizeof(s));
    snprintf(s.mac, sizeof(s.mac), "0e:11:22:33:44:55");
    s.rssi = -90;
    s.flags = PPC_AS_RANDOM;
    check("air.sta round-trips with no access point",
          ppc_evt_format_air_sta(buf, sizeof(buf), &s) > 0 && ppc_evt_parse(buf, &e) == PPC_EVT_AIR_STA &&
              e.u.air_sta.rssi == -90 && !e.u.air_sta.bssid[0] && e.u.air_sta.flags == PPC_AS_RANDOM);
    snprintf(s.mac, sizeof(s.mac), "not a mac");
    check("air.sta refuses an address that is not one", ppc_evt_format_air_sta(buf, sizeof(buf), &s) < 0);
    memset(&ch, 0, sizeof(ch));
    ch.freq = 5180;
    ch.chan = 36;
    ch.airtime_us = 123456;
    ch.dwell_ms = 2500;
    ch.rssi_max = -45;
    ch.says = -1;
    ch.retries = 7;
    check("air.ch round-trips", ppc_evt_format_air_ch(buf, sizeof(buf), &ch) > 0 &&
                                    ppc_evt_parse(buf, &e) == PPC_EVT_AIR_CH && e.u.air_ch.airtime_us == 123456 &&
                                    e.u.air_ch.rssi_max == -45 && e.u.air_ch.says == -1 &&
                                    e.u.air_ch.retries == 7);
    memset(&fa, 0, sizeof(fa));
    fa.kind = PPC_AFK_CHANNEL;
    fa.from = 1;
    fa.to = 6;
    fa.seq = 99;
    fa.count = 2;
    fa.last_us = 5000000000ull;
    snprintf(fa.bssid, sizeof(fa.bssid), "02:00:00:00:00:01");
    check("air.fact round-trips", ppc_evt_format_air_fact(buf, sizeof(buf), &fa) > 0 &&
                                      ppc_evt_parse(buf, &e) == PPC_EVT_AIR_FACT && e.u.air_fact.from == 1 &&
                                      e.u.air_fact.to == 6 && e.u.air_fact.seq == 99 && !e.u.air_fact.other[0] &&
                                      e.u.air_fact.last_us == 5000000000ull);
    fa.kind = PPC_AFK_COUNT;
    check("air.fact of a kind not known is refused, either way",
          ppc_evt_format_air_fact(buf, sizeof(buf), &fa) < 0 && PPC_AFK_COUNT == PPC_AIR_FACT_KINDS &&
              ppc_evt_parse("air.fact\t5\t1\t6\t02:00:00:00:00:01\t-\t1\t1\t1\t1", &e) == PPC_EVT_BAD);
    check("air.bss with a byte too many is refused", ppc_evt_parse("air.bss\t02:00:00:00:00:01\t1\t1\t1\t-1\t-1\t1\t1\t1"
                                                                   "\t1\t1\t1\t0\t0\t-\t0\t9\tx",
                                                                   &e) == PPC_EVT_BAD);
    for (i = 0; i < 2; i++) {
        check(i ? "the evidence kinds: twenty-three counts" : "protocol 22 (8 brought AIR)", i ? PPC_EV_KINDS == 24 : PPC_PROTO_VERSION == 22);
    }
}

/* ---- a mutation fuzz of the decoder, the tables, the row and the inspector ---------- */

static void ignore_item(void *ctx, const struct ppc_ds_item *it)
{
    (void)ctx;
    (void)it;
}

static void test_fuzz(void)
{
    static struct ppc_air a;
    static uint8_t buf[2048];
    uint64_t x = 0x243f6a8885a308d3ull;
    unsigned i;

    ppc_air_init(&a);
    for (i = 0; i < 300000; i++) {
        uint32_t n = ppc_synth_air_frame(i % 4000, 5, buf);
        unsigned flips = 1 + (unsigned)(x % 6u);
        unsigned k;
        struct ppc_record r;
        struct ppc_air_frame f;
        struct ppc_row_text row;

        for (k = 0; k < flips; k++) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            buf[(x >> 8) % n] ^= (uint8_t)(x >> 32);
        }
        if (x & 1u) {
            n = (uint32_t)((x >> 20) % (n + 1));
        }
        ppc_air_decode(&a, buf, n, n + (uint32_t)((x >> 40) % 64u), &r, &f);
        ppc_air_account(&a, &r, &f, i + 1, i);
        ppc_format_row(&r, f.bytes, f.len, &row);
        ppc_dissect(&r, f.bytes, f.len, ignore_item, NULL);
    }
    check("300000 mutated frames: decoded, accounted, shown, dissected (no crash)", 1);
    ppc_air_free(&a);
}

/* ---- the merge-readiness review's findings (2026-12-01) ------------------------------- */

/* A frame behind the smallest radiotap header (8 bytes, nothing present). */
static uint32_t rt8(uint8_t *b, const uint8_t *frame, uint32_t n)
{
    static const uint8_t h[8] = { 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00 };

    memcpy(b, h, 8);
    memcpy(b + 8, frame, n);
    return 8 + n;
}

/* The inspector reads 802.11's fixed fields little-endian. */
struct want {
    const char *name;
    const char *text;
    int hit;
};

static void on_want(void *ctx, const struct ppc_ds_item *it)
{
    struct want *w = ctx;

    if (it->kind != PPC_DS_LAYER && strcmp(it->name, w->name) == 0 &&
        strncmp(it->text, w->text, strlen(w->text)) == 0) {
        w->hit = 1;
    }
}

static int says(struct ppc_air *a, const uint8_t *frame, uint32_t len, const char *name, const char *text)
{
    struct want w = { name, text, 0 };
    struct ppc_air_frame f;
    struct ppc_record r;
    uint8_t b[128];
    uint32_t n = rt8(b, frame, len);

    ppc_air_decode(a, b, n, n, &r, &f);
    ppc_dissect(&r, f.bytes, f.len, on_want, &w);
    return w.hit;
}

static void test_inspector_fields(void)
{
    static struct ppc_air a;
    static const uint8_t bss[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
    uint8_t key[PPC_AIR_KEY] = { 1, 2, 3 };
    uint8_t fr[64];

    check("inspector: the tables allocate", ppc_air_init(&a) == 0);
    ppc_air_set_key(&a, key);
    memset(fr, 0, sizeof(fr));
    memset(fr + 4, 0xff, 6);
    memcpy(fr + 10, bss, 6);
    memcpy(fr + 16, bss, 6);
    fr[0] = 0x80; /* beacon */
    fr[24 + 8] = 0x64;
    fr[24 + 10] = 0x11;
    check("inspector: a beacon's interval is 100 TU", says(&a, fr, 24 + 14, "INTERVAL", "100 TU"));
    check("inspector: its capability word 0x0011, ESS and privacy",
          says(&a, fr, 24 + 14, "CAPABILITY", "0x0011 \xc2\xb7 ESS \xc2\xb7 privacy"));
    memset(fr + 24, 0, sizeof(fr) - 24);
    fr[0] = 0xc0; /* deauthentication */
    fr[24] = 3;
    check("inspector: a deauthentication's reason is 3", says(&a, fr, 24 + 2, "REASON", "3 "));
    fr[0] = 0xb0; /* authentication: SAE, step 1, status 0 */
    fr[26] = 1;
    check("inspector: an authentication's algorithm and sequence",
          says(&a, fr, 24 + 6, "ALGORITHM", "3 \xc2\xb7 SAE") && says(&a, fr, 24 + 6, "SEQUENCE", "1"));
    memset(fr + 24, 0, 6);
    fr[0] = 0x10; /* association response: status 17, AID 1 */
    fr[26] = 17;
    fr[28] = 1;
    fr[29] = 0xc0;
    check("inspector: an association's status and AID",
          says(&a, fr, 24 + 6, "STATUS", "17") && says(&a, fr, 24 + 6, "AID", "1"));
    ppc_air_free(&a);
}

/* One frame at a channel label and a time, accounted. */
static void at(struct ppc_air *a, unsigned freq, uint64_t us, const uint8_t *frame, uint32_t n)
{
    uint8_t b[160] = { 0x00, 0x00, 0x0c, 0x00, 0x08, 0x00, 0x00, 0x00, (uint8_t)freq, (uint8_t)(freq >> 8), 0x00, 0x00 };
    struct ppc_record r;
    struct ppc_air_frame f;

    memcpy(b + 12, frame, n);
    ppc_air_decode(a, b, 12 + n, 12 + n, &r, &f);
    ppc_air_account(a, &r, &f, 1, us * 1000u);
}

static uint32_t chan_frames(const struct ppc_air *a, unsigned freq)
{
    unsigned i;

    for (i = 0; i < PPC_AIR_CHANS; i++) {
        if (a->chans[i].used && a->chans[i].freq == freq) {
            return a->chans[i].frames;
        }
    }
    return 0;
}

/* The driver's label is late: the last frames before a hop carry the next
 * channel's (R2 suspicion S3, seen on Unit B 2026-12-28). */
static void test_hop_labels(void)
{
    static struct ppc_air a;
    static const uint8_t ap36[6] = { 0x02, 0x36, 0, 0, 0, 1 };
    uint8_t beacon[24 + 12 + 3 + 24] = { 0x80 };
    uint8_t data[24 + 8] = { 0x08, 0x02 }; /* from the access point */
    const struct ppc_air_bss *e;

    memset(beacon + 4, 0xff, 6);
    memcpy(beacon + 10, ap36, 6);
    memcpy(beacon + 16, ap36, 6);
    beacon[32] = 100;
    beacon[36] = 0; /* SSID "x" */
    beacon[37] = 1;
    beacon[38] = 'x';
    beacon[39] = 61; /* HT operation, primary channel 36: no DS set on 5 GHz */
    beacon[40] = 22;
    beacon[41] = 36;
    memset(data + 4, 0xff, 6);
    memcpy(data + 10, ap36, 6);
    memcpy(data + 16, ap36, 6);

    ppc_air_init(&a);
    at(&a, 5180, 1000, beacon, sizeof(beacon));
    e = ppc_air_find_bss(&a, ap36);
    check("hop: a 5 GHz access point's channel is its HT operation's", e && e->chan == 36 && e->freq == 5180);
    at(&a, 5200, 250000, beacon, sizeof(beacon));
    check("hop: its beacon under the next channel's label stays on 36",
          e && e->chan == 36 && e->freq == 5180 && chan_frames(&a, 5180) == 2 && chan_frames(&a, 5200) == 0);
    at(&a, 5200, 252000, data, sizeof(data));
    check("hop: and so does its data", chan_frames(&a, 5180) == 3 && chan_frames(&a, 5200) == 0);
    at(&a, 5200, 250000 + PPC_AIR_SETTLE_US + 1, beacon, sizeof(beacon));
    check("hop: later than that the radio's label is believed", chan_frames(&a, 5200) == 1 && e && e->freq == 5200);
    at(&a, 5745, 500000, beacon, sizeof(beacon));
    check("hop: a channel that is not the one just left is not guessed", chan_frames(&a, 5745) == 1);
    ppc_air_free(&a);
}

static void test_review_findings(void)
{
    static struct ppc_air a;
    uint8_t key[PPC_AIR_KEY] = { 9, 8, 7, 6, 5 };
    static const uint8_t real[6] = { 0xa4, 0xbb, 0xcc, 0xdd, 0xee, 0xff };
    static const uint8_t bss[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
    uint8_t pseudo[6];
    uint8_t frame[64];
    uint8_t b[128];
    struct ppc_record r;
    struct ppc_air_frame f;
    struct ppc_rtap rt;
    const struct ppc_air_bss *e;
    uint32_t n;
    int i;

    check("review: the tables allocate", ppc_air_init(&a) == 0);
    ppc_air_set_key(&a, key);
    ppc_air_pseudonym(key, real, pseudo);

    /* 1. A VHT RTS whose TA carries the bandwidth-signalling bit: the
     * station's address with bit 0 set. It is no group address; before the
     * fix it was kept as sent. */
    memset(frame, 0, sizeof(frame));
    frame[0] = 0xb4; /* RTS */
    frame[2] = 0x2c;
    memcpy(frame + 4, bss, 6);
    memcpy(frame + 10, real, 6);
    frame[10] |= 0x01u;
    n = rt8(b, frame, 16);
    ppc_air_decode(&a, b, n, n, &r, &f);
    check("review: a bandwidth-signalling TA is pseudonymised, its bit kept",
          f.len >= 24 && f.bytes[18] == (pseudo[0] | 0x01u) && memcmp(f.bytes + 19, pseudo + 1, 5) == 0);
    check("review: no five octets of the real TA are left in the copy", !memmem(f.bytes, f.len, real + 1, 5));
    check("review: the row's source is the station's pseudonym, as its other frames have it",
          memcmp(r.src, pseudo, 6) == 0);

    /* ...and an access point's own bandwidth-signalling TA stays as sent. */
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x80; /* beacon */
    memset(frame + 4, 0xff, 6);
    memcpy(frame + 10, bss, 6);
    memcpy(frame + 16, bss, 6);
    frame[24 + 8] = 0x64; /* interval 100 TU */
    frame[24 + 10] = 0x01;
    frame[24 + 12] = 0x00; /* SSID */
    frame[24 + 13] = 0x04;
    memcpy(frame + 24 + 14, "TEST", 4);
    n = rt8(b, frame, 24 + 18);
    ppc_air_decode(&a, b, n, n, &r, &f);
    ppc_air_account(&a, &r, &f, 1, 0);
    memset(frame, 0, sizeof(frame));
    frame[0] = 0xb4;
    memcpy(frame + 4, real, 6);
    frame[4] = 0x02; /* some station's RA: pseudonymised, not checked here */
    memcpy(frame + 10, bss, 6);
    frame[10] |= 0x01u;
    n = rt8(b, frame, 16);
    ppc_air_decode(&a, b, n, n, &r, &f);
    /* (Before the final review an access point that had beaconed was kept as
     * sent here; a control frame has no BSSID field, so now it is not.) */
    {
        uint8_t ap_pseudo[6];

        ppc_air_pseudonym(key, bss, ap_pseudo);
        check("review: an access point's bandwidth-signalling TA is pseudonymised too (no BSSID field)",
              f.bytes[18] == (ap_pseudo[0] | 0x01u) && memcmp(f.bytes + 19, ap_pseudo + 1, 5) == 0);
    }

    /* 2. A control wrapper carrying an RTS: the carried TA at offset 16. */
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x74; /* control wrapper */
    memcpy(frame + 4, bss, 6);
    frame[10] = 0xb4; /* carried: RTS */
    memcpy(frame + 16, real, 6);
    n = rt8(b, frame, 22);
    ppc_air_decode(&a, b, n, n, &r, &f);
    check("review: a control wrapper's carried TA is pseudonymised",
          f.len >= 30 && memcmp(f.bytes + 24, pseudo, 6) == 0 && !memmem(f.bytes, f.len, real, 6));

    /* 3. A beacon with the order bit (+HTC): its interval from after the
     * HT control. */
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x80;
    frame[1] = 0x80; /* order: an HT control follows the header */
    memset(frame + 4, 0xff, 6);
    memcpy(frame + 10, bss, 6);
    frame[10] = 0x06;
    memcpy(frame + 16, frame + 10, 6);
    memset(frame + 28, 0x00, 8); /* timestamp */
    frame[28 + 8] = 0x64;        /* interval 100 TU */
    frame[28 + 10] = 0x01;
    frame[28 + 12] = 0x00;
    frame[28 + 13] = 0x02;
    memcpy(frame + 28 + 14, "HT", 2);
    n = rt8(b, frame, 28 + 16);
    ppc_air_decode(&a, b, n, n, &r, &f);
    ppc_air_account(&a, &r, &f, 2, 1000);
    e = ppc_air_find_bss(&a, frame + 16);
    check("review: a beacon with an HT control: its interval is read after it", e && e->bint == 100);

    /* 4. More present words than the walk follows: no field is read from
     * where the words go on (a flags byte with FCS there would cut four
     * bytes of the frame). */
    memset(b, 0, sizeof(b));
    b[2] = 48;
    for (i = 0; i < 9; i++) {
        b[4 + 4 * i + 3] = 0x80;
    }
    b[4] = 0x02;  /* flags present in word 0 */
    b[36] = 0x10; /* the ninth word's low octet: FCS, if read as flags */
    check("review: nine present words: partial, and no flags read from the ninth",
          ppc_rtap_parse(b, 48, &rt) == 0 && rt.partial && !rt.has_flags);
    ppc_air_free(&a);
}

/* ---- the final privacy rules (2026-12-01): rules 24 to 26 as built --------------------- */

static int has(const uint8_t *b, uint32_t n, const void *what, size_t wn)
{
    return n >= wn && memmem(b, n, what, wn) != NULL;
}

static void test_final_privacy(void)
{
    static struct ppc_air a;
    uint8_t key[PPC_AIR_KEY] = { 3, 1, 4, 1, 5, 9 };
    uint8_t key2[PPC_AIR_KEY] = { 2, 7, 1, 8 };
    static const uint8_t victim[6] = { 0x00, 0x1b, 0x5e, 0x70, 0x99, 0x01 }; /* a station's real address */
    static const uint8_t ap[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x01 };
    static const uint8_t ap2[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x02 };
    static const char wps_name[] = "Annas-Printer";
    uint8_t frame[256];
    uint8_t b[300];
    uint8_t copy[300];
    uint8_t pseudo[6];
    struct ppc_record r;
    struct ppc_air_frame f;
    const struct ppc_air_bss *e;
    uint32_t n;
    uint32_t o;
    uint32_t i;
    int letters;

    check("final: the tables allocate", ppc_air_init(&a) == 0);
    ppc_air_set_key(&a, key);

    /* A beacon: SSID, RSN (PSK), HT, then elements that can carry a
     * station's address or name: Wi-Fi Direct (P2P Group Info with a
     * client's address), WPS (a device name), Multi-Link (an MLD address). */
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x80;
    memset(frame + 4, 0xff, 6);
    memcpy(frame + 10, ap, 6);
    memcpy(frame + 16, ap, 6);
    o = 24;
    frame[o + 8] = 0x64;
    frame[o + 10] = 0x11; /* privacy */
    o += 12;
    frame[o++] = 0; frame[o++] = 8; memcpy(frame + o, "HOME-LAB", 8); o += 8;
    {
        static const uint8_t rsn[] = { 48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
                                       1, 0, 0x00, 0x0f, 0xac, 2, 0, 0 };
        memcpy(frame + o, rsn, sizeof(rsn));
        o += sizeof(rsn);
    }
    frame[o++] = 45; frame[o++] = 2; frame[o++] = 0x6e; frame[o++] = 0x01;
    frame[o++] = 221; frame[o++] = 4 + 3 + 6; /* P2P: OUI, type, attribute 14 (Group Info) */
    frame[o++] = 0x50; frame[o++] = 0x6f; frame[o++] = 0x9a; frame[o++] = 0x09;
    frame[o++] = 14; frame[o++] = 6; frame[o++] = 0;
    memcpy(frame + o, victim, 6); o += 6;
    frame[o++] = 221; frame[o++] = (uint8_t)(4 + sizeof(wps_name) - 1); /* WPS with a device name */
    frame[o++] = 0x00; frame[o++] = 0x50; frame[o++] = 0xf2; frame[o++] = 0x04;
    memcpy(frame + o, wps_name, sizeof(wps_name) - 1); o += sizeof(wps_name) - 1;
    frame[o++] = 255; frame[o++] = 1 + 2 + 1 + 6; /* Multi-Link (107): control, info length, MLD address */
    frame[o++] = 107; frame[o++] = 0; frame[o++] = 0; frame[o++] = 7;
    memcpy(frame + o, victim, 6); o += 6;
    n = rt8(b, frame, o);

    ppc_air_decode(&a, b, n, n, &r, &f);
    check("final: HEADERS: a beacon's elements that can name a station are cut from the copy",
          !has(f.bytes, f.len, victim, 6) && !has(f.bytes, f.len, wps_name, sizeof(wps_name) - 1));
    check("final: ...and what describes the network stays (SSID, RSN, HT), facts read before",
          has(f.bytes, f.keep_headers, "HOME-LAB", 8) && f.keep_headers == f.len &&
              ((r.b >> PPC_AIR_SEC_SHIFT) & 0x0fu) == PPC_AIR_SEC_WPA2 && !(r.b & PPC_AIRF_HIDDEN));
    ppc_air_account(&a, &r, &f, 1, 0);
    e = ppc_air_find_bss(&a, ap);
    check("final: NEARBY still has its name and HT", e && strcmp(e->ssid, "HOME-LAB") == 0 && e->ht == 1);

    /* Export: the name becomes the session's pseudonym of it. */
    memcpy(copy, f.bytes, f.len);
    ppc_air_export(&a, copy, f.len);
    o = 8 + 24 + 12;
    letters = copy[o] == 0 && copy[o + 1] == 8;
    for (i = 0; i < 8 && letters; i++) {
        letters = (copy[o + 2 + i] >= 'a' && copy[o + 2 + i] <= 'z') || (copy[o + 2 + i] >= '2' && copy[o + 2 + i] <= '7');
    }
    check("final: a HEADERS export replaces the network name, same length, letters and digits",
          letters && !has(copy, f.len, "HOME-LAB", 8) && has(copy, f.len, ap, 6));
    {
        uint8_t p1[8];
        uint8_t p2[8];

        ppc_air_ssid_pseudonym(key, (const uint8_t *)"HOME-LAB", 8, p1);
        ppc_air_ssid_pseudonym(key2, (const uint8_t *)"HOME-LAB", 8, p2);
        check("final: the name's pseudonym is the session's: stable under one key, another under another",
              memcmp(copy + o + 2, p1, 8) == 0 && memcmp(p1, p2, 8) != 0);
    }

    /* FULL keeps the frame whole, as its confirmation says. */
    ppc_air_set_full(&a, 1);
    ppc_air_decode(&a, b, n, n, &r, &f);
    check("final: FULL keeps a beacon whole (its own confirmation)", f.len == n && has(f.bytes, f.len, victim, 6));
    ppc_air_set_full(&a, 0);

    /* A hidden network's empty name stays empty in an export. */
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x80;
    memset(frame + 4, 0xff, 6);
    memcpy(frame + 10, ap2, 6);
    memcpy(frame + 16, ap2, 6);
    frame[24 + 12] = 0;
    frame[24 + 13] = 4; /* four zero bytes: hidden */
    n = rt8(b, frame, 24 + 12 + 6);
    ppc_air_decode(&a, b, n, n, &r, &f);
    memcpy(copy, f.bytes, f.len);
    ppc_air_export(&a, copy, f.len);
    check("final: a hidden name stays hidden in an export", memcmp(copy, f.bytes, f.len) == 0);

    /* An association request with a Multi-Link element naming the client's
     * MLD address: HEADERS keeps its capability and listen interval. */
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x00;
    memcpy(frame + 4, ap, 6);
    memcpy(frame + 10, victim, 6);
    memcpy(frame + 16, ap, 6);
    o = 24 + 4;
    frame[o++] = 0; frame[o++] = 8; memcpy(frame + o, "HOME-LAB", 8); o += 8;
    frame[o++] = 255; frame[o++] = 10; frame[o++] = 107; frame[o++] = 0; frame[o++] = 0; frame[o++] = 7;
    memcpy(frame + o, victim, 6); o += 6;
    n = rt8(b, frame, o);
    ppc_air_decode(&a, b, n, n, &r, &f);
    check("final: HEADERS: an association request keeps its fixed fields, no element (no MLD address)",
          f.keep_headers == 8 + 24 + 4 && !has(f.bytes, f.keep_headers, victim, 6) &&
              !has(f.bytes, f.keep_headers, "HOME-LAB", 8));
    check("final: its header's station address is the pseudonym", (ppc_air_pseudonym(key, victim, pseudo), 1) &&
                                                                       memcmp(f.bytes + 8 + 10, pseudo, 6) == 0);

    /* A reassociation request names the previous access point in its body. */
    frame[0] = 0x20;
    memcpy(frame + 24 + 4, victim, 6);
    n = rt8(b, frame, 24 + 10);
    ppc_air_decode(&a, b, n, n, &r, &f);
    check("final: HEADERS: a reassociation request keeps no address from its body",
          f.keep_headers == 8 + 24 + 4 && !has(f.bytes, f.keep_headers, victim, 6));

    /* A public action frame (Wi-Fi Direct carries device addresses in it). */
    memset(frame, 0, sizeof(frame));
    frame[0] = 0xd0;
    memset(frame + 4, 0xff, 6);
    memcpy(frame + 10, ap2, 6);
    memcpy(frame + 16, ap2, 6);
    frame[24] = 4; /* public */
    frame[25] = 9; /* vendor specific */
    memcpy(frame + 26, victim, 6);
    n = rt8(b, frame, 32);
    ppc_air_decode(&a, b, n, n, &r, &f);
    check("final: HEADERS: an action frame keeps its category and action alone",
          f.keep_headers == 8 + 24 + 2 && !has(f.bytes, f.keep_headers, victim, 6));
    /* A deauthentication keeps its reason, which the record read too. */
    frame[0] = 0xc0;
    frame[24] = 3;
    frame[25] = 0;
    n = rt8(b, frame, 26);
    ppc_air_decode(&a, b, n, n, &r, &f);
    check("final: HEADERS: a deauthentication keeps its reason", f.keep_headers == 8 + 26 && (r.b >> 16) == 3);

    /* A forged beacon with a station's address as BSSID does not make that
     * station's own frames keep its address (rule 24 as revised). */
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x80;
    memset(frame + 4, 0xff, 6);
    memcpy(frame + 10, victim, 6);
    memcpy(frame + 16, victim, 6);
    frame[24 + 12] = 0;
    frame[24 + 13] = 4;
    memcpy(frame + 24 + 14, "FAKE", 4);
    n = rt8(b, frame, 24 + 18);
    ppc_air_decode(&a, b, n, n, &r, &f);
    ppc_air_account(&a, &r, &f, 3, 2000);
    check("final: the forged beacon itself names its BSSID (it says so in its own header)",
          ppc_air_find_bss(&a, victim) != NULL);
    memset(frame, 0, sizeof(frame));
    frame[0] = 0xb4; /* RTS from the station */
    memcpy(frame + 4, ap, 6);
    memcpy(frame + 10, victim, 6);
    n = rt8(b, frame, 16);
    ppc_air_decode(&a, b, n, n, &r, &f);
    check("final: ...yet the station's RTS carries its pseudonym, not its address",
          memcmp(f.bytes + 8 + 10, pseudo, 6) == 0 && !has(f.bytes, f.len, victim, 6));
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x08; /* data */
    frame[1] = 0x01; /* to DS: addr1 is the BSSID */
    memcpy(frame + 4, ap, 6);
    memcpy(frame + 10, victim, 6);
    memset(frame + 16, 0xff, 6);
    n = rt8(b, frame, 24);
    ppc_air_decode(&a, b, n, n, &r, &f);
    check("final: ...and so does its data frame to another access point", !has(f.bytes, f.len, victim, 6));
    ppc_air_free(&a);
}

/* ---- W2: how well, and facts (ADR-016 amendment 17) --------------------------------- */

struct bcn {
    uint8_t id;        /* the access point */
    const char *name;
    uint8_t chan;
    uint8_t sec;       /* enum ppc_air_sec: OPEN, WPA2 or WPA3 */
    int load;          /* -1 none */
    int probe;         /* a probe response */
    int cut;           /* its last element says more than there is */
    int retry;
};

static unsigned freq_of(unsigned chan)
{
    return chan > 14 ? 5000 + 5 * chan : 2407 + 5 * chan;
}

static void send_on(struct ppc_air *a, const struct bcn *x, unsigned radio_freq, uint64_t us)
{
    uint8_t b[140] = { 0x80 };
    uint32_t n = 36;
    size_t l = strlen(x->name);

    b[0] = x->probe ? 0x50 : 0x80;
    b[1] = x->retry ? 0x08 : 0;
    memset(b + 4, 0xff, 6);
    b[10] = b[16] = 0x02;
    b[15] = b[21] = x->id;
    b[32] = 100;
    b[34] = x->sec == PPC_AIR_SEC_OPEN ? 0 : 0x10;
    b[n++] = 0;
    b[n++] = (uint8_t)l;
    memcpy(b + n, x->name, l);
    n += (uint32_t)l;
    b[n++] = 3;
    b[n++] = 1;
    b[n++] = x->chan;
    if (x->load >= 0) {
        const uint8_t e[7] = { 11, 5, 9, 0, (uint8_t)x->load, 0, 0 };

        memcpy(b + n, e, sizeof(e));
        n += sizeof(e);
    }
    if (x->sec != PPC_AIR_SEC_OPEN) {
        const uint8_t e[22] = { 48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac,
                                x->sec == PPC_AIR_SEC_WPA3 ? 8 : 2, 0, 0 };

        memcpy(b + n, e, sizeof(e));
        n += sizeof(e);
    }
    if (x->cut) {
        b[n++] = 221;
        b[n++] = 40;
    }
    at(a, radio_freq, us, b, n);
}

static void snd(struct ppc_air *a, const struct bcn *x, uint64_t us)
{
    send_on(a, x, freq_of(x->chan), us);
}

static unsigned facts_of(const struct ppc_air *a, unsigned kind)
{
    unsigned n = 0;
    unsigned i;

    for (i = 0; i < a->nfacts; i++) {
        n += a->fact[i].kind == kind;
    }
    return n;
}

/* A minute on one channel, hearing pc of every hundred beacons, booked a
 * second at a time; or hopped, a quarter second in every one. */
static unsigned heard_pc(unsigned pc, int hopped, unsigned secs)
{
    static struct ppc_air a;
    struct bcn x = { 1, "one", 1, PPC_AIR_SEC_WPA2, -1, 0, 0, 0 };
    const struct ppc_air_bss *e;
    uint32_t rnd = 12345;
    uint64_t us;
    uint64_t book = 0;
    unsigned r;
    static const uint8_t id[6] = { 0x02, 0, 0, 0, 0, 1 };

    ppc_air_init(&a);
    ppc_air_tuned(&a, 0, 0, 2412);
    for (us = 50000; us < (uint64_t)secs * 1000000u; us += 102400) {
        uint64_t in = us % 1000000u;

        while (us >= book + 1000000u) {
            if (hopped) {
                ppc_air_tuned(&a, 2412, 250, 2437);
                ppc_air_tuned(&a, 2437, 750, 2412);
            } else {
                ppc_air_tuned(&a, 2412, 1000, 2412);
            }
            book += 1000000u;
        }
        rnd = rnd * 1103515245u + 12345u;
        if ((!hopped || in < 250000) && (rnd >> 16) % 100u < pc) {
            snd(&a, &x, us);
        }
    }
    e = ppc_air_find_bss(&a, id);
    r = e && ppc_air_due(e) ? (unsigned)((e->heard * 1000ull + ppc_air_due(e) / 2) / ppc_air_due(e)) : 0;
    ppc_air_free(&a);
    return r;
}

static void test_health(void)
{
    static const unsigned pc[4] = { 100, 60, 10, 3 };
    static const uint8_t id1[6] = { 0x02, 0, 0, 0, 0, 1 };
    static struct ppc_air a;
    struct bcn x = { 1, "one", 1, PPC_AIR_SEC_WPA2, 186, 0, 0, 0 };
    const struct ppc_air_bss *e;
    unsigned i;
    unsigned n = 0;
    char what[96];

    for (i = 0; i < 4; i++) {
        /* an hour or more: the sample's own spread is far under the point asked for */
        unsigned got = heard_pc(pc[i], 0, 7200);
        unsigned hop = heard_pc(pc[i], 1, 7200);

        snprintf(what, sizeof(what), "heard: %u %% reads %u.%u %%, hopped %u.%u %%", pc[i], got / 10, got % 10, hop / 10,
                 hop % 10);
        check(what, got + 10 >= pc[i] * 10 && got <= pc[i] * 10 + 10 && hop + 10 >= pc[i] * 10 && hop <= pc[i] * 10 + 10);
    }
    ppc_air_init(&a);
    snd(&a, &x, 1000);
    snd(&a, &x, 103400);
    e = ppc_air_find_bss(&a, id1);
    check("says: its channel's use and its stations", e && e->has_load && e->load == 186 && e->load_sta == 9);
    ppc_air_tuned(&a, 2412, 1000, 2412);
    check("heard: the visit it was first heard in counts for nothing", e && ppc_air_due(e) == 0 && e->heard == 0);
    snd(&a, &x, 1200000);
    ppc_air_unseen(&a, 1);
    ppc_air_unseen(&a, 0);
    ppc_air_tuned(&a, 2412, 1000, 2412);
    check("heard: nor a visit of which a part passed unread", e && ppc_air_due(e) == 0 && e->heard == 0);
    snd(&a, &x, 2200000);
    ppc_air_tuned(&a, 2412, 1000, 2412);
    check("heard: the next one does", e && ppc_air_due(e) == 10 && e->heard == 1);
    x.id = 2;
    x.load = 20;
    snd(&a, &x, 2300000);
    x.id = 3;
    x.load = 100;
    snd(&a, &x, 2400000);
    x.id = 4;
    x.load = -1;
    snd(&a, &x, 2500000);
    check("says: a channel's is the median of those that say, and how many", ppc_air_chan_load(&a, 1, &n) == 100 && n == 3);
    check("says: a channel nobody speaks for has none", ppc_air_chan_load(&a, 6, &n) == -1 && n == 0);
    ppc_air_free(&a);
}

static void test_facts(void)
{
    static struct ppc_air a;
    struct said_log log;
    struct bcn x = { 1, "one", 1, PPC_AIR_SEC_WPA2, -1, 0, 0, 0 };
    struct bcn y;
    unsigned i;
    uint64_t t = 1000;

#define FRESH()                                                                                                        \
    do {                                                                                                               \
        ppc_air_free(&a);                                                                                              \
        ppc_air_init(&a);                                                                                              \
        memset(&log, 0, sizeof(log));                                                                                  \
        ppc_air_listen(&a, on_said, &log);                                                                             \
    } while (0)
    memset(&a, 0, sizeof(a));
    FRESH();
    y = x;
    for (i = 0; i < 40; i++, t += 102400) {
        y.retry = i & 1;
        snd(&a, &y, t);
    }
    y.chan = 6; /* one beacon alone may be another's, or damaged */
    snd(&a, &y, t += 102400);
    y.chan = 1;
    snd(&a, &y, t += 102400);
    check("facts: ordinary beacons, retries and one stray make none", a.nfacts == 0);
    send_on(&a, &x, 2417, t += 102400);
    send_on(&a, &x, 2417, t += 102400);
    check("facts: nor does the radio's label", a.nfacts == 0);
    y.chan = 6;
    snd(&a, &y, t += 102400);
    snd(&a, &y, t += 102400);
    check("facts: a changed channel after two beacons, from and to, told as evidence",
          a.nfacts == 1 && a.fact[0].kind == PPC_AFK_CHANNEL && a.fact[0].from == 1 && a.fact[0].to == 6 &&
              a.fact[0].count == 1 && log.n[PPC_AIR_EV_FACT] == 1);
    for (i = 0; i < 5; i++) {
        snd(&a, &y, t += 102400);
    }
    check("facts: and once", a.nfacts == 1 && a.fact[0].count == 1);
    y.chan = 1;
    snd(&a, &y, t += 102400);
    snd(&a, &y, t += 102400);
    check("facts: again is the same fact, counted", a.nfacts == 1 && a.fact[0].count == 2 && a.fact[0].from == 6);

    FRESH();
    y = x;
    snd(&a, &y, t += 102400);
    snd(&a, &y, t += 102400);
    y.sec = PPC_AIR_SEC_OPEN;
    y.cut = 1;
    for (i = 0; i < 6; i++) {
        snd(&a, &y, t += 102400);
    }
    check("facts: elements cut short say nothing of security", a.nfacts == 0);
    y.cut = 0;
    snd(&a, &y, t += 102400);
    check("facts: one beacon of another security is none", a.nfacts == 0);
    snd(&a, &y, t += 102400);
    check("facts: two are: changed security",
          a.nfacts == 1 && a.fact[0].kind == PPC_AFK_SECURITY && a.fact[0].from == PPC_AIR_SEC_WPA2 &&
              a.fact[0].to == PPC_AIR_SEC_OPEN);

    FRESH();
    for (i = 0; i < 4; i++) {
        x.id = 1;
        x.sec = PPC_AIR_SEC_WPA2;
        snd(&a, &x, t += 102400);
        x.id = 2;
        x.sec = PPC_AIR_SEC_WPA3;
        snd(&a, &x, t += 102400);
        x.id = 4;
        x.name = "two";
        x.sec = PPC_AIR_SEC_OPEN;
        snd(&a, &x, t += 102400);
        x.name = "one";
    }
    check("facts: WPA2 beside WPA3 is one kind, another name is another network", a.nfacts == 0);
    for (i = 0; i < 8; i++) {
        x.id = (uint8_t)(10 + i / 2);
        x.sec = PPC_AIR_SEC_OPEN;
        snd(&a, &x, t += 102400);
    }
    check("facts: one name with and without a password, once a name however many",
          a.nfacts == 1 && a.fact[0].kind == PPC_AFK_NAME_SEC && a.fact[0].bssid[5] == 10 &&
              a.fact[0].from == PPC_AIR_SEC_WPA2 + (a.fact[0].other[5] == 2) && a.fact[0].to == PPC_AIR_SEC_OPEN);

    FRESH();
    x.id = 1;
    x.sec = PPC_AIR_SEC_WPA2;
    x.probe = 1;
    for (i = 0; i < 6; i++) {
        x.name = i & 1 ? "one" : "two";
        snd(&a, &x, t += 1000);
    }
    check("facts: answering for two names is none", a.nfacts == 0);
    x.name = "three";
    snd(&a, &x, t += 1000);
    x.name = "four";
    snd(&a, &x, t += 1000);
    check("facts: for three it is, once", a.nfacts == 1 && a.fact[0].kind == PPC_AFK_NAMES && a.fact[0].count == 1);

    FRESH();
    x.probe = 0;
    x.name = "";
    for (i = 0; i < 200; i++) {
        x.id = (uint8_t)(i + 1);
        x.chan = 1;
        snd(&a, &x, t += 1000);
        snd(&a, &x, t += 1000);
        x.chan = 6;
        snd(&a, &x, t += 1000);
        snd(&a, &x, t += 1000);
    }
    check("facts: a full ring lets the longest quiet go, and counts it",
          a.nfacts == PPC_AIR_FACTS && a.facts_gone == 200 - PPC_AIR_FACTS && facts_of(&a, PPC_AFK_CHANNEL) == PPC_AIR_FACTS);
    ppc_air_free(&a);
#undef FRESH
}

int main(void)
{
    test_radiotap();
    test_review_findings();
    test_hop_labels();
    test_health();
    test_facts();
    test_inspector_fields();
    test_final_privacy();
    test_pseudonyms();
    test_neighbourhood();
    test_keep_and_cuts();
    test_view();
    test_plan_and_proto();
    test_fuzz();
    printf("ppc_air_test: %d failure(s)\n", failed);
    return failed ? 1 : 0;
}
