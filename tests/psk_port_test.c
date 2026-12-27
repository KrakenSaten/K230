/*
 * PacketShark PORT in words (apps/packetshark/psk_port.h), from model
 * states built as the helper words them (protocol 11's structs, put into the
 * model by psk_model_apply): no helper, no screen.
 *
 * What is checked:
 *   - the states: listening (with the time listened and what to expect, and
 *     after three announcements' worth of quiet what that may mean), heard,
 *     Wi-Fi (routers only), a capture filter that keeps the switch out, AIR
 *     (no PORT at all);
 *   - the headline: the port, the switch's name or its chassis, the
 *     description, where it came from and its packet, the packet gone;
 *   - the chips, the six tiles and the kind each is (ADVERTISED, SEEN,
 *     INFERRED), power never measured, absence said as ordinary;
 *   - every event kind in the findings' three lines, warnings first, and
 *     its sheet: the observation, what it may mean (INFERRED), its packet
 *     (OPEN while the buffer holds it), its sender's packets (LIST by MAC or
 *     the router's address), its limits;
 *   - every tile's sheet, a neighbour's, a router's;
 *   - the limits panel: groups joined or not, the filter by name, Wi-Fi,
 *     HOLD, the buffer;
 *   - LIVE's line and the summary's;
 *   - singular and plural, every sentence whole in its buffer, and no
 *     verdict word anywhere (amendment 7, rule 45; the lint's list).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_port.h"
#include "psk_summary.h"

#include <stdio.h>
#include <string.h>

static int failed;
static int checks;
static struct psk_model M;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    } else {
        printf("ok   %s\n", what);
    }
}

/* ---- what every word must be ------------------------------------------------------------- */

/* A word PORT must never use (tests/packetshark_lint.sh holds the same list
 * over the source): no fault, no failure, nothing missing or misconfigured,
 * no score. Matched at the start of a word: a DEFAULT router is RFC 4861's
 * term, not a fault. EAP-Failure is a protocol message's name, said as such. */
static bool word_at(const char *up, const char *at)
{
    return at == up || !((at[-1] >= 'A' && at[-1] <= 'Z') || (at[-1] >= '0' && at[-1] <= '9'));
}

static const char *verdict_in(const char *text)
{
    static const char *const never[] = { "MISSING", "UNANSWERED", "NOT ANSWERED", "NO REPLY", "NO ANSWER", "FAULT",
                                         "BROKEN",  "FAILED",     "SCORE",        "CONFIDENCE", "HEALTH",  "LIKELY",
                                         "PROBABLY", "DIAGNOS",   "MISCONFIG",    "%" };
    char up[1400];
    size_t k;
    unsigned i;
    const char *f;

    for (k = 0; text[k] && k + 1 < sizeof(up); k++) {
        up[k] = (char)(text[k] >= 'a' && text[k] <= 'z' ? text[k] - 'a' + 'A' : text[k]);
    }
    up[k] = '\0';
    for (i = 0; i < sizeof(never) / sizeof(never[0]); i++) {
        for (f = strstr(up, never[i]); f; f = strstr(f + 1, never[i])) {
            if (word_at(up, f) || never[i][0] == '%') {
                return never[i];
            }
        }
    }
    for (f = strstr(up, "FAILURE"); f; f = strstr(f + 1, "FAILURE")) {
        if (f - up < 4 || strncmp(f - 4, "EAP-", 4) != 0) {
            return "FAILURE";
        }
    }
    return NULL;
}

static int bad_words;
static int bad_fits;

/* A text is sound: no verdict word, and whole in its buffer (a text cut by
 * snprintf fills it to the last byte). Prints what breaks it. */
static void sound(const char *where, const char *text, size_t cap)
{
    const char *v = verdict_in(text);

    if (v) {
        bad_words++;
        printf("     %s: '%s' says %s\n", where, text, v);
    }
    if (strlen(text) + 1 >= cap) {
        bad_fits++;
        printf("     %s: '%s' fills its %u bytes\n", where, text, (unsigned)cap);
    }
}

/* A sentence ends as one does. */
static int sentence(const char *s)
{
    size_t n = strlen(s);

    return n > 0 && (s[n - 1] == '.' || s[n - 1] == ')');
}

/* Everything PORT says of the model as it stands, swept for verdicts and
 * cut text; returns how many sheet lines were empty or not sentences. */
static int sweep(const char *state, unsigned cfilter)
{
    struct psk_port_hero h;
    struct psk_port_tile t;
    struct psk_port_find f[16];
    struct psk_diag_line l[PSK_DIAG_LINES];
    struct psk_port_ref r;
    char chips[PSK_PORT_CHIPS][24];
    char b[1400];
    char l1[160];
    char l2[160];
    const char *word;
    unsigned i;
    unsigned j;
    unsigned n;
    int bad = 0;

    psk_port_hero(&M, cfilter, &h);
    sound(state, h.port, sizeof(h.port));
    sound(state, h.name, sizeof(h.name));
    sound(state, h.desc, sizeof(h.desc));
    sound(state, h.from, sizeof(h.from));
    sound(state, h.note, sizeof(h.note));
    psk_port_chips(&M, chips);
    for (i = 0; i < PSK_PORT_CHIPS; i++) {
        sound(state, chips[i], sizeof(chips[i]));
    }
    for (i = 0; i < PSK_PORT_TILES; i++) {
        psk_port_tile(&M, cfilter, i, &t);
        sound(state, t.title, sizeof(t.title));
        sound(state, t.value, sizeof(t.value));
        sound(state, t.sub, sizeof(t.sub));
        bad += !t.title[0] || !t.value[0] || !t.sub[0];
    }
    n = psk_port_finds(&M, f, 16);
    for (i = 0; i < n && i < 16; i++) {
        sound(state, f[i].observed, sizeof(f[i].observed));
        sound(state, f[i].evidence, sizeof(f[i].evidence));
        sound(state, f[i].limits, sizeof(f[i].limits));
        sound(state, f[i].doubt, sizeof(f[i].doubt));
        bad += !f[i].observed[0] || !f[i].evidence[0] || !f[i].limits[0] || !f[i].doubt[0];
    }
    sound(state, psk_port_finds_state(&M, cfilter, n, b, sizeof(b)), sizeof(b));
    sound(state, psk_port_limits(&M, cfilter, b, sizeof(b)), sizeof(b));
    bad += !sentence(b);
    sound(state, psk_port_ipv6_text(&M, cfilter, b, sizeof(b)), sizeof(b));
    psk_port_live(&M, cfilter, b, 96, &word);
    sound(state, b, 96);
    psk_port_summary(&M, cfilter, b, 160);
    sound(state, b, 160);
    for (i = 0; M.have_port_lists && i < M.port.nnbr; i++) {
        psk_port_nbr_lines(&M, i, l1, sizeof(l1), l2, sizeof(l2));
        sound(state, l1, sizeof(l1));
        sound(state, l2, sizeof(l2));
    }
    for (i = 0; M.have_port_lists && i < M.port.nrtr; i++) {
        psk_port_rtr_lines(&M, i, l1, sizeof(l1), l2, sizeof(l2));
        sound(state, l1, sizeof(l1));
        sound(state, l2, sizeof(l2));
    }
    /* every sheet */
    for (j = 0; j < PSK_PORT_TILES + 16 + 16; j++) {
        memset(&r, 0, sizeof(r));
        if (j < PSK_PORT_TILES) {
            r.what = PSK_PSH_TILE;
            r.tile = (uint8_t)j;
        } else if (j < PSK_PORT_TILES + 16) {
            if (j - PSK_PORT_TILES >= n || j - PSK_PORT_TILES >= 16) {
                continue;
            }
            r.what = PSK_PSH_EVENT;
            r.ev = f[j - PSK_PORT_TILES].ev;
        } else {
            unsigned k = j - PSK_PORT_TILES - 16;

            if (!M.have_port_lists || k >= M.port.nnbr + M.port.nrtr) {
                continue;
            }
            r.what = k < M.port.nnbr ? PSK_PSH_NBR : PSK_PSH_RTR;
            snprintf(r.key, sizeof(r.key), "%s", k < M.port.nnbr ? M.port.nbr[k].mac : M.port.rtr[k - M.port.nnbr].ip);
        }
        sound(state, psk_port_sheet_note(&M, cfilter, &r, b, sizeof(b)), sizeof(b));
        n = psk_port_sheet_lines(&M, cfilter, &r, l, PSK_DIAG_LINES);
        bad += n == 0;
        for (i = 0; i < n; i++) {
            sound(state, l[i].text, sizeof(l[i].text));
            sound(state, l[i].why, sizeof(l[i].why));
            if (!l[i].text[0] || !sentence(l[i].why)) {
                printf("     %s: sheet %u line %u '%s' / '%s'\n", state, j, i, l[i].text, l[i].why);
                bad++;
            }
            if (l[i].tag == PSK_TAG_INFERRED && !strstr(l[i].text, "MAY") && !strstr(l[i].why, "may")) {
                printf("     %s: an INFERRED line without may: '%s'\n", state, l[i].text);
                bad++;
            }
        }
        n = psk_port_finds(&M, f, 16);
    }
    return bad;
}

/* ---- the model, as the helper would fill it ---------------------------------------------- */

static void apply(const struct ppc_evt *e)
{
    psk_model_apply(&M, e, 1000);
}

static void capturing(const char *iface)
{
    struct ppc_evt e;

    psk_model_init(&M);
    psk_model_helper_started(&M, 0);
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_HELLO;
    apply(&e);
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_STATE;
    e.u.state.state = PPC_STATE_CAPTURING;
    snprintf(e.u.state.iface, sizeof(e.u.state.iface), "%s", iface);
    e.u.state.speed = strncmp(iface, "wlan", 4) == 0 ? 0 : 1000;
    apply(&e);
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_STATS;
    e.u.stats.elapsed_ms = 12000;
    e.u.stats.seen = 5000;
    e.u.stats.first_seq = 1;
    e.u.stats.last_seq = 5000;
    apply(&e);
}

static void totals(uint32_t joined)
{
    struct ppc_evt e;

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT;
    e.u.port = M.pt;
    e.u.port.joined = joined;
    apply(&e);
}

static void identity(void)
{
    struct ppc_evt e;

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_ID;
    e.u.port_id.src = PPC_PS_LLDP;
    e.u.port_id.seq = 1204;
    e.u.port_id.last_us = 0;
    e.u.port_id.ttl_s = 120;
    snprintf(e.u.port_id.name, sizeof(e.u.port_id.name), "SW-ACCESS-12");
    snprintf(e.u.port_id.chassis, sizeof(e.u.port_id.chassis), "00:00:5e:00:53:cc");
    snprintf(e.u.port_id.port, sizeof(e.u.port_id.port), "Gi1/0/14");
    snprintf(e.u.port_id.port_desc, sizeof(e.u.port_id.port_desc), "Floor 2 desk 14");
    e.u.port_id.vlan = 20;
    e.u.port_id.voice_vlan = 30;
    e.u.port_id.poe = PPC_POE_ADVERTISED | PPC_POE_PSE | PPC_POE_SUPPORTED | PPC_POE_ENABLED | PPC_POE_CLASS | PPC_POE_ALLOC;
    e.u.port_id.poe_class = 4;
    e.u.port_id.poe_alloc_dw = 154;
    e.u.port_id.nbrs = 2;
    apply(&e);
}

static struct ppc_evt_port_event event(unsigned kind, unsigned sev, uint32_t seq, const char *a, const char *b,
                                       const char *mac)
{
    struct ppc_evt_port_event x;

    memset(&x, 0, sizeof(x));
    x.kind = (uint8_t)kind;
    x.sev = (uint8_t)sev;
    x.count = kind == PPC_PK_STP_TC ? 3 : 1;
    x.seq = seq;
    x.seq2 = seq > 10 ? seq - 10 : 0;
    x.first_us = 2000000u + kind;
    x.last_us = 9000000u;
    snprintf(x.a, sizeof(x.a), "%s", a);
    snprintf(x.b, sizeof(x.b), "%s", b);
    snprintf(x.mac, sizeof(x.mac), "%s", mac);
    snprintf(x.mac2, sizeof(x.mac2), "02:00:00:00:00:02");
    x.v1 = kind == PPC_PK_RA_CONFLICT ? 1 : 20;
    x.v2 = 21;
    return x;
}

/* One whole answer to `port`, as the helper queues it. */
static void answer(bool events, uint32_t nevents_cap)
{
    struct ppc_evt e;
    unsigned k;

    M.want_port = 7;
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_BEGIN;
    e.u.port_head.req = 7;
    e.u.port_head.now_us = 12000000u;
    e.u.port_head.listen_ms = 12000;
    e.u.port_head.joined = PPC_PJ_TRIED | PPC_PJ_ALL;
    e.u.port_head.cfilter = PPC_CFILTER_ALL;
    e.u.port_head.wired = 1;
    apply(&e);

    /* the switch, and a phone behind a desk switch */
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_NBR;
    e.u.port_nbr.proto = PPC_L2C_LLDP;
    e.u.port_nbr.nflags = PPC_PN_PRIMARY;
    snprintf(e.u.port_nbr.mac, sizeof(e.u.port_nbr.mac), "00:00:5e:00:53:12");
    e.u.port_nbr.seq = 1204;
    e.u.port_nbr.count = 1;
    e.u.port_nbr.ttl_s = 120;
    snprintf(e.u.port_nbr.chassis, sizeof(e.u.port_nbr.chassis), "00:00:5e:00:53:cc");
    snprintf(e.u.port_nbr.port, sizeof(e.u.port_nbr.port), "Gi1/0/14");
    snprintf(e.u.port_nbr.port_desc, sizeof(e.u.port_nbr.port_desc), "Floor 2 desk 14");
    snprintf(e.u.port_nbr.name, sizeof(e.u.port_nbr.name), "SW-ACCESS-12");
    snprintf(e.u.port_nbr.sys_desc, sizeof(e.u.port_nbr.sys_desc), "Cisco IOS Software, C2960X");
    e.u.port_nbr.caps = PPC_CAP_BRIDGE | PPC_CAP_ROUTER;
    e.u.port_nbr.caps_on = PPC_CAP_BRIDGE;
    snprintf(e.u.port_nbr.mgmt, sizeof(e.u.port_nbr.mgmt), "192.0.2.2");
    e.u.port_nbr.pvid = 20;
    e.u.port_nbr.voice_vlan = 30;
    e.u.port_nbr.voice_prio = 5;
    e.u.port_nbr.voice_dscp = 46;
    e.u.port_nbr.vlans_n = 1;
    e.u.port_nbr.vlan_id[0] = 20;
    snprintf(e.u.port_nbr.vlan_name[0], sizeof(e.u.port_nbr.vlan_name[0]), "USERS");
    e.u.port_nbr.poe = M.pid.poe | PPC_POE_REQ;
    e.u.port_nbr.poe_class = 4;
    e.u.port_nbr.poe_req_dw = 130;
    e.u.port_nbr.poe_alloc_dw = 154;
    e.u.port_nbr.mau_type = 30;
    e.u.port_nbr.macphy = 0x07;
    e.u.port_nbr.max_frame = 1522;
    apply(&e);
    e.u.port_nbr.nflags = 0;
    snprintf(e.u.port_nbr.mac, sizeof(e.u.port_nbr.mac), "00:00:5e:00:53:33");
    snprintf(e.u.port_nbr.name, sizeof(e.u.port_nbr.name), "SEP00005E005333");
    e.u.port_nbr.caps = PPC_CAP_PHONE;
    e.u.port_nbr.mau_type = 0;
    e.u.port_nbr.seq = 900;
    apply(&e);

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_STP;
    snprintf(e.u.port_stp.bridge, sizeof(e.u.port_stp.bridge), "8000.00:00:5e:00:53:cc");
    snprintf(e.u.port_stp.root, sizeof(e.u.port_stp.root), "1000.00:00:5e:00:53:01");
    snprintf(e.u.port_stp.mac, sizeof(e.u.port_stp.mac), "00:00:5e:00:53:12");
    e.u.port_stp.root_cost = 4;
    e.u.port_stp.port_id = 0x800e;
    e.u.port_stp.version = 2;
    e.u.port_stp.bflags = 0x0c | PPC_STP_FLAG_FORWARDING;
    e.u.port_stp.hello_ms = 2000;
    e.u.port_stp.count = 6;
    e.u.port_stp.tc = 1;
    e.u.port_stp.seq = 1300;
    apply(&e);

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_DOT1X;
    e.u.port_dot1x.frames = 4;
    e.u.port_dot1x.requests = 3;
    e.u.port_dot1x.id_requests = 3;
    e.u.port_dot1x.failures = 1;
    e.u.port_dot1x.methods_n = 2;
    e.u.port_dot1x.method[0] = 25;
    e.u.port_dot1x.method[1] = 99;
    snprintf(e.u.port_dot1x.auth_mac, sizeof(e.u.port_dot1x.auth_mac), "00:00:5e:00:53:12");
    e.u.port_dot1x.seq = 1400;
    apply(&e);

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_VLAN;
    e.u.port_vlan.vid = 30;
    e.u.port_vlan.prios = 1u << 5;
    e.u.port_vlan.frames = 1;
    e.u.port_vlan.seq = 1500;
    apply(&e);
    e.u.port_vlan.vid = 40;
    e.u.port_vlan.prios = 1u | (1u << 3);
    e.u.port_vlan.frames = 12;
    apply(&e);

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_RTR;
    snprintf(e.u.port_rtr.ip, sizeof(e.u.port_rtr.ip), "fe80::1");
    snprintf(e.u.port_rtr.mac, sizeof(e.u.port_rtr.mac), "00:00:5e:00:53:01");
    e.u.port_rtr.raflags = PPC_RA_O;
    e.u.port_rtr.lifetime_s = 1800;
    e.u.port_rtr.mtu = 1500;
    e.u.port_rtr.prefixes_n = 1;
    snprintf(e.u.port_rtr.dns, sizeof(e.u.port_rtr.dns), "2001:db8::53");
    e.u.port_rtr.count = 1;
    e.u.port_rtr.seq = 1600;
    apply(&e);
    snprintf(e.u.port_rtr.ip, sizeof(e.u.port_rtr.ip), "fe80::2");
    e.u.port_rtr.rflags = PPC_PR_CONFLICT;
    e.u.port_rtr.lifetime_s = 0;
    e.u.port_rtr.count = 4;
    apply(&e);

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_PFX;
    snprintf(e.u.port_pfx.prefix, sizeof(e.u.port_pfx.prefix), "2001:db8:1::");
    e.u.port_pfx.len = 64;
    e.u.port_pfx.pflags = PPC_PFX_L | PPC_PFX_A;
    e.u.port_pfx.valid_s = 2592000;
    e.u.port_pfx.preferred_s = 604800;
    snprintf(e.u.port_pfx.router, sizeof(e.u.port_pfx.router), "fe80::1");
    e.u.port_pfx.routers = 1;
    e.u.port_pfx.seq = 1600;
    apply(&e);

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_D6;
    e.u.port_d6.duid_type = 1;
    e.u.port_d6.duid_len = 14;
    snprintf(e.u.port_d6.ip, sizeof(e.u.port_d6.ip), "fe80::5");
    snprintf(e.u.port_d6.mac, sizeof(e.u.port_d6.mac), "02:00:00:00:00:05");
    e.u.port_d6.advertises = 1;
    e.u.port_d6.replies = 2;
    e.u.port_d6.seq = 1700;
    apply(&e);

    for (k = 1; events && k < PPC_PK_COUNT && k <= nevents_cap; k++) {
        static const uint8_t warn[PPC_PK_COUNT] = { 0, 0, 1, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0 };
        const char *a = k <= PPC_PK_ND_DAD ? "fe80::2" : k <= PPC_PK_STP_BRIDGES ? "8000.00:00:5e:00:53:cc" : "Gi1/0/15";

        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_PORT_EVT;
        e.u.port_evt = event(k, warn[k] ? PPC_NS_WARN : PPC_NS_NOTE, 2000 + k,
                             a, k <= PPC_PK_ND_DAD ? "fe80::1" : "1000.00:00:5e:00:53:01", "00:00:5e:00:53:12");
        apply(&e);
    }
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_END;
    e.u.port_head.req = 7;
    apply(&e);
}

/* ---- the checks --------------------------------------------------------------------------- */

static void listening(void)
{
    struct psk_port_hero h;
    struct psk_port_tile t;
    char b[256];
    const char *word = "x";
    unsigned sev;

    capturing("eth0");
    totals(PPC_PJ_TRIED | PPC_PJ_ALL);
    check("listening: the state", psk_port_state(&M, PPC_CFILTER_ALL) == PSK_PS_LISTENING);
    psk_port_hero(&M, PPC_CFILTER_ALL, &h);
    check("listening: LISTENING FOR THE SWITCH, the time listened and what to expect",
          strcmp(h.name, "LISTENING FOR THE SWITCH") == 0 &&
              strcmp(h.desc, "LISTENED 00:12 \xc2\xb7 SWITCHES USUALLY ANNOUNCE EVERY 30 S") == 0 && !h.port[0] &&
              !h.from[0] && h.seq == 0 && !h.note[0]);
    sev = psk_port_live(&M, PPC_CFILTER_ALL, b, sizeof(b), &word);
    check("listening: LIVE's line, no severity word",
          strcmp(b, "LISTENING FOR THE SWITCH \xc2\xb7 00:12") == 0 && !word[0] && sev == PSK_SEV_NOTE);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_POWER, &t);
    check("listening: POWER has nothing to say yet, and never measures",
          strcmp(t.value, "NOTHING HEARD YET") == 0 && t.tag == PSK_TAG_NONE && strstr(t.sub, "NEVER MEASURED"));
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_STP, &t);
    check("listening: no BPDU, ordinary for an access port (SEEN)",
          strcmp(t.value, "NO BPDU SEEN") == 0 && t.tag == PSK_TAG_SEEN && strcmp(t.sub, "ORDINARY FOR AN ACCESS PORT") == 0);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_ACCESS, &t);
    check("listening: no 802.1X seen, in how long (SEEN)",
          strcmp(t.value, "NO 802.1X SEEN") == 0 && t.tag == PSK_TAG_SEEN &&
              strcmp(t.sub, "NO EAPOL FRAME IN 00:12 OF LISTENING") == 0);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_ROUTERS, &t);
    check("listening: no router, a network without IPv6 is ordinary; IPv4 not read yet",
          strcmp(t.value, "NONE HEARD") == 0 && strstr(t.sub, "A NETWORK WITHOUT IPV6 IS ORDINARY") &&
              strstr(t.sub, "IPV4 NOT READ YET"));
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_LINK, &t);
    check("listening: LINK from the interface (SEEN)", strcmp(t.value, "1000 MBIT/S") == 0 && t.tag == PSK_TAG_SEEN);
    check("listening: every word sound", sweep("listening", PPC_CFILTER_ALL) == 0);

    M.c.elapsed_ms = 95000;
    psk_port_hero(&M, PPC_CFILTER_ALL, &h);
    check("quiet for three announcements: what not hearing may mean, never a fault",
          strstr(h.note, "NOTHING HEARD IN 01:35") && strstr(h.note, "THE SWITCH MAY NOT SEND LLDP OR CDP") &&
              strstr(h.note, "ORDINARY") && !verdict_in(h.note));
    psk_port_summary(&M, PPC_CFILTER_ALL, b, sizeof(b));
    check("the summary: nothing heard from a switch, and a switch may announce nothing",
          strcmp(b, "NOTHING HEARD FROM A SWITCH IN 01:35 \xc2\xb7 A SWITCH MAY ANNOUNCE NOTHING") == 0);
    {
        /* Audit M11: PORT's own warnings (two IPv6 routers, say) while no
         * switch is heard are on LIVE's line and in the summary too. */
        struct ppc_port_totals was = M.pt;
        int had = M.have_port;
        unsigned s2;

        M.have_port = 1;
        M.pt.events_warn = 2;
        M.pt.events_note = 1;
        sev = psk_port_live(&M, PPC_CFILTER_ALL, b, sizeof(b), &word);
        check("M11: listening with two PORT warnings: LIVE's line says 2 TO CHECK, ! CHECK, a warning",
              strstr(b, "LISTENING FOR THE SWITCH") && strstr(b, "2 TO CHECK") && strcmp(word, "! CHECK") == 0 &&
                  sev == PSK_SEV_WARN);
        s2 = psk_port_summary(&M, PPC_CFILTER_ALL, b, sizeof(b));
        check("M11: and the summary says them, as a warning",
              strstr(b, "NOTHING HEARD FROM A SWITCH") && strstr(b, "2 TO CHECK") && s2 == PSK_SEV_WARN);
        M.pt.events_warn = 0;
        sev = psk_port_live(&M, PPC_CFILTER_ALL, b, sizeof(b), &word);
        check("M11: a note alone: counted, still a note, no CHECK", strstr(b, "1 NOTE") && !strstr(b, "TO CHECK") &&
                                                                         sev == PSK_SEV_NOTE && !word[0]);
        M.pt = was;
        M.have_port = had;
    }
    totals(0);
    psk_port_hero(&M, PPC_CFILTER_ALL, &h);
    check("a source that joined no group says frames arrive only by chance",
          strstr(h.note, "JOINED NO SWITCH GROUP") != NULL);
    psk_port_limits(&M, PPC_CFILTER_ALL, b, sizeof(b));
    check("and so do the limits", strstr(b, "This source joined no switch group") != NULL);
}

static void heard(void)
{
    struct psk_port_hero h;
    struct psk_port_tile t;
    char chips[PSK_PORT_CHIPS][24];
    char b[1400];
    const char *word = "";
    unsigned sev;

    capturing("eth0");
    totals(PPC_PJ_TRIED | PPC_PJ_ALL);
    identity();
    check("heard: the state", psk_port_state(&M, PPC_CFILTER_ALL) == PSK_PS_HEARD && M.have_port_id);
    psk_port_hero(&M, PPC_CFILTER_ALL, &h);
    check("heard: the port as advertised, the switch's name, its description",
          strcmp(h.port, "Gi1/0/14") == 0 && strcmp(h.name, "SW-ACCESS-12") == 0 &&
              strcmp(h.desc, "Floor 2 desk 14") == 0);
    check("heard: where it came from, how long ago, and its packet",
          strcmp(h.from, "ADVERTISED BY LLDP \xc2\xb7 12 S AGO \xc2\xb7 PACKET 1 204") == 0 && h.seq == 1204);
    check("heard: two neighbours are pointed at", strstr(h.note, "2 NEIGHBOURS") != NULL);
    sev = psk_port_live(&M, PPC_CFILTER_ALL, b, 96, &word);
    check("heard: LIVE's line (name, port, VLAN), NO FINDINGS with nothing to check, never OK (audit M10)",
          strcmp(b, "SW-ACCESS-12 \xc2\xb7 Gi1/0/14 \xc2\xb7 VLAN 20") == 0 && strcmp(word, "NO FINDINGS") == 0 &&
              sev == PSK_SEV_OK);
    psk_port_chips(&M, chips);
    check("heard: the chips VLAN, VOICE and POE; no 802.1X chip without EAPOL",
          strcmp(chips[PSK_CHIP_VLAN], "VLAN 20") == 0 && strcmp(chips[PSK_CHIP_VOICE], "VOICE 30") == 0 &&
              strcmp(chips[PSK_CHIP_POWER], "POE 15.4 W") == 0 && !chips[PSK_CHIP_DOT1X][0]);
    check("a chip opens its tile", psk_port_chip_tile(PSK_CHIP_VOICE) == PSK_TILE_VLAN &&
                                       psk_port_chip_tile(PSK_CHIP_POWER) == PSK_TILE_POWER &&
                                       psk_port_chip_tile(PSK_CHIP_DOT1X) == PSK_TILE_ACCESS);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_VLAN, &t);
    check("heard: VLAN 20, ADVERTISED, by LLDP, with the voice VLAN",
          strcmp(t.value, "VLAN 20") == 0 && t.tag == PSK_TAG_ADVERTISED &&
              strcmp(t.sub, "PORT VLAN, BY LLDP \xc2\xb7 VOICE 30") == 0);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_POWER, &t);
    check("heard: POWER as advertised, never measured",
          strcmp(t.value, "15.4 W") == 0 && t.tag == PSK_TAG_ADVERTISED &&
              strcmp(t.sub, "ALLOCATED, AS ADVERTISED \xc2\xb7 NOT MEASURED \xc2\xb7 CLASS 4") == 0);
    {
        /* Audit M7: the switch speaks CDP alone and sends Power Available */
        struct ppc_evt_port_id was = M.pid;

        M.pid.src = PPC_PS_CDP;
        M.pid.poe = PPC_POE_ADVERTISED | PPC_POE_ALLOC;
        M.pid.poe_alloc_dw = 154;
        psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_POWER, &t);
        check("M7: CDP's Power Available: 15.4 W allocated as advertised, never NONE ADVERTISED",
              strcmp(t.value, "15.4 W") == 0 && t.tag == PSK_TAG_ADVERTISED && strstr(t.sub, "ALLOCATED, AS ADVERTISED") &&
                  !strstr(t.value, "NONE"));
        M.pid = was;
    }
    M.pid.poe = PPC_POE_ADVERTISED | PPC_POE_CLASS | PPC_POE_REQ;
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_POWER, &t);
    psk_port_chips(&M, chips);
    check("a neighbour that takes power itself: none for this port, and no POWER chip",
          strcmp(t.value, "NONE ADVERTISED") == 0 && strstr(t.sub, "THE NEIGHBOUR TAKES POWER ITSELF") &&
              !chips[PSK_CHIP_POWER][0]);
    M.pid.poe = 0;
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_POWER, &t);
    check("heard without power: NONE ADVERTISED, said as what the switch said (SEEN)",
          strcmp(t.value, "NONE ADVERTISED") == 0 && t.tag == PSK_TAG_SEEN && strstr(t.sub, "NOT MEASURED HERE"));
    psk_port_chips(&M, chips);
    check("and no POWER chip", !chips[PSK_CHIP_POWER][0]);
    check("heard: every word sound", sweep("heard", PPC_CFILTER_ALL) == 0);

    /* the packet has left the buffer */
    M.c.first_seq = 2000;
    psk_port_hero(&M, PPC_CFILTER_ALL, &h);
    check("its packet gone: said, and nothing to open",
          strstr(h.from, "ITS PACKET HAS LEFT THE BUFFER") && h.seq == 0 && !strstr(h.from, "PACKET 1 204"));
    M.c.first_seq = 1;
    /* stopped: when, not how long ago */
    M.state = PPC_STATE_STOPPED;
    psk_port_hero(&M, PPC_CFILTER_ALL, &h);
    check("a stopped capture says when it was heard last", strstr(h.from, "LAST AT 00:00") != NULL);
    M.state = PPC_STATE_CAPTURING;
    /* no name: the chassis */
    M.pid.name[0] = '\0';
    psk_port_hero(&M, PPC_CFILTER_ALL, &h);
    check("no system name: the chassis id instead", strcmp(h.name, "CHASSIS 00:00:5e:00:53:cc") == 0);
    M.pid.src = PPC_PS_CDP;
    snprintf(M.pid.name, sizeof(M.pid.name), "sw-cdp.example");
    psk_port_hero(&M, PPC_CFILTER_ALL, &h);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_VLAN, &t);
    check("CDP: its device id, and the native VLAN",
          strcmp(h.name, "sw-cdp.example") == 0 && strstr(h.from, "ADVERTISED BY CDP") &&
              strncmp(t.sub, "NATIVE VLAN, BY CDP", 19) == 0);
    {
        struct psk_sum s;
        struct psk_sum_setup set = { false, PPC_CFILTER_ALL, false, false, NULL };

        M.state = PPC_STATE_STOPPED;
        psk_summary(&M, &set, &s);
        check("the summary's PORT line: name, port and VLAN",
              strcmp(s.caption[PSK_SUM_PORT], "PORT") == 0 &&
                  strcmp(s.text[PSK_SUM_PORT], "sw-cdp.example \xc2\xb7 Gi1/0/14 \xc2\xb7 VLAN 20") == 0);
        M.state = PPC_STATE_CAPTURING;
    }
}

static void lists(void)
{
    struct psk_port_find f[16];
    struct psk_port_tile t;
    struct psk_diag_line l[PSK_DIAG_LINES];
    struct psk_port_ref r;
    char chips[PSK_PORT_CHIPS][24];
    char b[1400];
    char l1[160];
    char l2[160];
    const char *word = "";
    unsigned n;
    unsigned i;
    unsigned k;
    int ok;

    capturing("eth0");
    M.pt.eapol = 4;
    M.pt.eap_req = 3;
    M.pt.eap_fail = 1;
    M.pt.stp = 6;
    M.pt.stp_tc = 1;
    M.pt.tagged = 13;
    M.pt.untagged = 4800;
    M.pt.routers = 2;
    M.pt.prefixes = 1;
    M.pt.bridges = 1;
    M.pt.events_warn = 6;
    M.pt.events_note = 10;
    totals(PPC_PJ_TRIED | PPC_PJ_ALL);
    identity();
    answer(true, PPC_PK_COUNT);
    check("the answer is taken whole", M.have_port_lists && M.port.nnbr == 2 && M.port.nstp == 1 &&
                                           M.port.have_dot1x && M.port.nvlan == 2 && M.port.nrtr == 2 &&
                                           M.port.npfx == 1 && M.port.nd6 == 1 && M.port.nevt == PPC_PORT_WIRE_EVENTS);

    n = psk_port_finds(&M, f, 16);
    ok = n == PPC_PORT_WIRE_EVENTS;
    for (i = 0; i < n; i++) {
        ok = ok && (i == 0 || f[i - 1].sev >= f[i].sev) && f[i].observed[0] && f[i].evidence[0] &&
             strncmp(f[i].limits, "FROM ONE SWITCH PORT", 20) == 0 && f[i].doubt[0] && f[i].tag == PSK_TAG_SEEN;
    }
    check("TO CHECK: every event in three lines, warnings first", ok);
    check("an event's evidence names its packet", strstr(f[0].evidence, "PACKET #2 00") != NULL &&
                                                       strstr(f[0].evidence, "LAST AT 00:09") != NULL);
    psk_port_live(&M, PPC_CFILTER_ALL, b, 96, &word);
    check("LIVE's line says ! CHECK with a warning in the ring", strcmp(word, "! CHECK") == 0);

    /* every kind of event has words of its own */
    ok = 1;
    for (k = 1; k < PPC_PK_COUNT; k++) {
        struct ppc_evt_port_event e = event(k, PPC_NS_NOTE, 3000, "fe80::9", "fe80::1", "02:00:00:00:00:09");

        memset(&r, 0, sizeof(r));
        r.what = PSK_PSH_EVENT;
        r.ev = e;
        n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
        ok = ok && n >= 4 && strcmp(l[0].text, psk_port_event_title(k)) == 0 && l[0].tag == PSK_TAG_SEEN &&
             strcmp(l[1].text, "WHAT IT MAY MEAN") == 0 && l[1].tag == PSK_TAG_INFERRED &&
             strstr(l[1].why, "may") && strncmp(l[2].text, "EVIDENCE", 8) == 0 && l[2].go == PSK_GO_OPEN &&
             l[2].seq == 3000 && strcmp(psk_port_event_title(k), "?") != 0 && !strstr(l[0].why, "no words");
        if (!ok) {
            printf("     kind %u: %u lines, '%s' / '%s'\n", k, n, n ? l[0].text : "", n > 1 ? l[1].text : "");
            break;
        }
    }
    check("every event kind: its observation (SEEN), what it may mean (INFERRED), its packet (OPEN)", ok);
    {
        struct ppc_evt_port_event e = event(PPC_PK_RA_SECOND, PPC_NS_NOTE, 3000, "fe80::9", "fe80::1", "02:00:00:00:00:09");

        memset(&r, 0, sizeof(r));
        r.what = PSK_PSH_EVENT;
        r.ev = e;
        n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
        ok = 0;
        for (i = 0; i < n; i++) {
            ok |= l[i].go == PSK_GO_HOST && strcmp(l[i].host, "fe80::9") == 0 && l[i].classes == PPC_CLASSES_ALL;
        }
        check("a router's event lists the router's packets by its IPv6 address", ok);
        e = event(PPC_PK_NBR_CHANGED, PPC_NS_NOTE, 3000, "Gi1/0/15", "Gi1/0/14", "00:00:5e:00:53:12");
        r.ev = e;
        n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
        ok = 0;
        for (i = 0; i < n; i++) {
            ok |= l[i].go == PSK_GO_HOST && strcmp(l[i].host, "00:00:5e:00:53:12") == 0;
        }
        check("a neighbour's event lists the sender's packets by its MAC", ok);
        e = event(PPC_PK_STP_ROOT, PPC_NS_WARN, 3000, "8000.00:00:5e:00:53:cc", "1000.00:00:5e:00:53:01", "");
        r.ev = e;
        n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
        ok = 0;
        for (i = 0; i < n; i++) {
            ok |= l[i].go == PSK_GO_HOST && strcmp(l[i].host, "00:00:5e:00:53:12") == 0;
        }
        check("a bridge's event lists the frames of the port that sent its BPDUs", ok && l[0].sev == PSK_SEV_WARN);
        e = event(PPC_PK_VLAN_MISMATCH, PPC_NS_WARN, 3000, "", "", "");
        r.ev = e;
        n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
        ok = 1;
        for (i = 0; i < n; i++) {
            ok &= l[i].go != PSK_GO_HOST;
        }
        check("the VLAN mismatch has no single sender to list, and says both VLANs",
              ok && strstr(l[0].why, "VLAN 20 and CDP VLAN 21") != NULL);
        M.c.first_seq = 4000;
        r.ev = event(PPC_PK_DOT1X_ASKED, PPC_NS_NOTE, 3000, "", "", "00:00:5e:00:53:12");
        n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
        {
            const char *had = NULL;
            const char *now = NULL;
            struct psk_port_ref q;
            struct ppc_evt_port_event keep;

            memset(&q, 0, sizeof(q));
            q.what = PSK_PSH_TILE;
            q.tile = PSK_TILE_ACCESS;
            ok = 1;
            n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &q, l, PSK_DIAG_LINES);
            for (i = 0; i < n; i++) {
                had = strncmp(l[i].text, "THE PORT MAY ADMIT", 18) == 0 ? l[i].text : had;
            }
            keep = M.port.evt[0];
            M.port.evt[0] = event(PPC_PK_DOT1X_OPEN, PPC_NS_NOTE, 4100, "", "", "00:00:5e:00:53:12");
            n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &q, l, PSK_DIAG_LINES);
            for (i = 0; i < n; i++) {
                ok &= strncmp(l[i].text, "THE PORT MAY ADMIT", 18) != 0;
                now = strcmp(l[i].text, "TRAFFIC ARRIVES ALL THE SAME") == 0 && l[i].tag == PSK_TAG_SEEN ? l[i].text : now;
            }
            check("ACCESS: a port that may be closed, until traffic is seen to arrive", ok && had && now);
            M.port.evt[0] = keep;
            n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
        }
        check("an event whose packet has left the buffer opens nothing, and says so",
              n >= 3 && l[2].go == PSK_GO_NONE && strstr(l[2].why, "Its packet has left the buffer."));
        n = psk_port_finds(&M, f, 16);
        check("and its row says so too", strstr(f[0].evidence, "ITS PACKET HAS LEFT THE BUFFER") != NULL &&
                                             f[0].evd == PSK_EVD_GONE);
        M.c.first_seq = 1;
    }

    /* tiles from the lists */
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_STP, &t);
    check("SPANNING TREE: RSTP, its root and topology changes (ADVERTISED), a warning when the root changed",
          strcmp(t.value, "RSTP") == 0 && t.tag == PSK_TAG_ADVERTISED &&
              strcmp(t.sub, "ROOT 1000.00:00:5e:00:53:01 \xc2\xb7 1 TOPOLOGY CHANGE") == 0 && t.sev == PSK_SEV_WARN);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_ACCESS, &t);
    check("ACCESS: the switch asks for 802.1X, this device does not answer it (SEEN)",
          strcmp(t.value, "802.1X ASKED") == 0 && t.tag == PSK_TAG_SEEN &&
              strcmp(t.sub, "BY THE SWITCH \xc2\xb7 THIS DEVICE DOES NOT ANSWER IT \xc2\xb7 EAP-FAILURE SEEN") == 0);
    psk_port_chips(&M, chips);
    check("the 802.1X chip says it was asked", strcmp(chips[PSK_CHIP_DOT1X], "802.1X ASKED") == 0);
    memset(&r, 0, sizeof(r));
    r.what = PSK_PSH_TILE;
    r.tile = PSK_TILE_ACCESS;
    n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
    check("ACCESS's sheet: asked (SEEN, its packet), not answered (SEEN), may admit only after authentication (INFERRED)",
          n >= 4 && strcmp(l[0].text, "THE SWITCH ASKS FOR 802.1X") == 0 && l[0].tag == PSK_TAG_SEEN &&
              l[0].go == PSK_GO_OPEN && l[0].seq == 1400 && strcmp(l[1].text, "THIS DEVICE DOES NOT ANSWER IT") == 0 &&
              l[1].tag == PSK_TAG_SEEN && strcmp(l[2].text, "THE PORT MAY ADMIT TRAFFIC ONLY AFTER AUTHENTICATION") == 0 &&
              l[2].tag == PSK_TAG_INFERRED);
    ok = 0;
    for (i = 0; i < n; i++) {
        ok |= strstr(l[i].text, "PEAP") && strstr(l[i].text, "TYPE 99");
        ok |= (l[i].go == PSK_GO_HOST && strcmp(l[i].host, "00:00:5e:00:53:12") == 0) << 1;
    }
    check("the methods asked, and the authenticator's frames listed", ok == 3);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_VLAN, &t);
    check("VLAN: advertised, and tagged frames seen", t.tag == PSK_TAG_ADVERTISED && strstr(t.sub, "TAGGED FRAMES SEEN"));
    r.tile = PSK_TILE_VLAN;
    n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
    ok = n > 4 && strcmp(l[0].text, "PORT VLAN 20") == 0 && l[0].tag == PSK_TAG_ADVERTISED && l[0].go == PSK_GO_OPEN;
    {
        int one = 0;
        int many = 0;
        int inferred = 0;

        for (i = 0; i < n; i++) {
            one |= strcmp(l[i].text, "VLAN 30 ON 1 FRAME") == 0 && l[i].tag == PSK_TAG_SEEN && strstr(l[i].why, "priority 5.");
            many |= strcmp(l[i].text, "VLAN 40 ON 12 FRAMES") == 0 && strstr(l[i].why, "priorities 0 3.");
            inferred |= l[i].tag == PSK_TAG_INFERRED && strstr(l[i].text, "MAY REACH THIS JACK");
        }
        check("VLAN's sheet: the advertised VLAN (OPEN), the tags seen, singular and plural, and what tags may mean",
              ok && one && many && inferred);
    }
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_ROUTERS, &t);
    check("ROUTERS: two IPv6 routers (ADVERTISED), a warning where they disagree",
          strcmp(t.value, "2 IPV6 ROUTERS") == 0 && t.tag == PSK_TAG_ADVERTISED && strstr(t.sub, "fe80::1") &&
              strstr(t.sub, "1 PREFIX") && !strstr(t.sub, "PREFIXES") && t.sev == PSK_SEV_WARN);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_LINK, &t);
    check("LINK: the interface's speed (SEEN), and what the switch says of its end",
          strcmp(t.sub, "AS THIS INTERFACE REPORTS IT \xc2\xb7 SWITCH: 1000BASE-T FULL DUPLEX") == 0);

    /* the IPv4 router, from the network's lists */
    M.have_net_lists = true;
    M.net.nservers = 1;
    snprintf(M.net.srv[0].ip, sizeof(M.net.srv[0].ip), "192.0.2.1");
    snprintf(M.net.srv[0].router, sizeof(M.net.srv[0].router), "192.0.2.1");
    M.net.srv[0].seq = 77;
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_ROUTERS, &t);
    check("ROUTERS with the network's lists: the IPv4 router a DHCP server named",
          strcmp(t.value, "IPV4 AND 2 IPV6") == 0 && strstr(t.sub, "IPV4 192.0.2.1 BY DHCP"));
    r.tile = PSK_TILE_ROUTERS;
    n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
    check("ROUTERS' sheet: IPv4 (ADVERTISED, OPEN, LIST), each IPv6 router with its packet and its packets",
          n >= 6 && strcmp(l[0].text, "IPV4 ROUTER 192.0.2.1") == 0 && l[0].go == PSK_GO_OPEN &&
              l[1].go == PSK_GO_HOST && strcmp(l[1].host, "192.0.2.1") == 0 &&
              strcmp(l[2].text, "IPV6 ROUTER fe80::1") == 0 && l[2].go == PSK_GO_OPEN &&
              l[3].go == PSK_GO_HOST && strcmp(l[3].host, "fe80::1") == 0 && l[4].sev == PSK_SEV_WARN);

    /* neighbours: the station shows them */
    check("NEIGHBOURS show with two", psk_port_nbrs_shown(&M));
    psk_port_nbr_lines(&M, 1, l1, sizeof(l1), l2, sizeof(l2));
    check("a phone is a station, by its capabilities",
          strcmp(l1, "LLDP \xc2\xb7 SEP00005E005333 \xc2\xb7 Gi1/0/14") == 0 && strstr(l2, "A STATION (PHONE)"));
    memset(&r, 0, sizeof(r));
    r.what = PSK_PSH_NBR;
    snprintf(r.key, sizeof(r.key), "00:00:5e:00:53:33");
    n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
    ok = 0;
    for (i = 0; i < n; i++) {
        ok |= strcmp(l[i].text, "A STATION, NOT A SWITCH") == 0 && l[i].tag == PSK_TAG_INFERRED;
        ok |= (l[i].go == PSK_GO_HOST && strcmp(l[i].host, "00:00:5e:00:53:33") == 0) << 1;
    }
    check("a station's sheet: inferred as one, and its frames listed by its MAC", ok == 3);
    psk_port_rtr_lines(&M, 1, l1, sizeof(l1), l2, sizeof(l2));
    check("a router with lifetime 0 is not a default router; four advertisements",
          strcmp(l1, "fe80::2") == 0 && strstr(l2, "NOT A DEFAULT ROUTER (LIFETIME 0)") &&
              strstr(l2, "4 ADVERTISEMENTS"));
    psk_port_rtr_lines(&M, 0, l1, sizeof(l1), l2, sizeof(l2));
    check("one advertisement, one prefix", strstr(l2, "1 ADVERTISEMENT") && !strstr(l2, "1 ADVERTISEMENTS") &&
                                               strstr(l2, "1 PREFIX") && strstr(l2, "M 0 O 1"));
    psk_port_ipv6_text(&M, PPC_CFILTER_ALL, b, sizeof(b));
    check("IPv6: the prefix and the DHCPv6 server",
          strstr(b, "2001:db8:1::/64 \xc2\xb7 AUTONOMOUS \xc2\xb7 ON-LINK \xc2\xb7 VALID 30 D") &&
              strstr(b, "DHCPV6 SERVER fe80::5 \xc2\xb7 3 ANSWERS"));
    memset(&r, 0, sizeof(r));
    r.what = PSK_PSH_RTR;
    snprintf(r.key, sizeof(r.key), "fe80::1");
    n = psk_port_sheet_lines(&M, PPC_CFILTER_ALL, &r, l, PSK_DIAG_LINES);
    check("a router's sheet: its advertisement, its prefix, its packets",
          n == 3 && strcmp(l[1].text, "PREFIX 2001:db8:1::/64") == 0 && l[2].go == PSK_GO_HOST);
    psk_port_limits(&M, PPC_CFILTER_ALL, b, sizeof(b));
    check("the limits: listened, passively, the six groups joined, absence ordinary",
          strstr(b, "Listened for 00:12 on ETH0, passively") && strstr(b, "joined the six switch groups") &&
              strstr(b, "receive only") && strstr(b, "are ordinary.") && strstr(b, "INFERRED says may"));
    M.pt.joined = PPC_PJ_TRIED | PPC_PJ_STP | PPC_PJ_PAE | PPC_PJ_PVST | PPC_PJ_D6;
    M.pt.blinded = 2;
    M.c.first_seq = 100;
    psk_port_limits(&M, PPC_CFILTER_ALL, b, sizeof(b));
    check("groups not joined are named; HOLD and the buffer are limits",
          strstr(b, "joined 4 of the six switch groups; LLDP, CDP frames arrive only by chance") &&
              strstr(b, "Frames passed unjudged 2 times") && strstr(b, "Older packets have left the buffer"));
    M.c.first_seq = 1;
    check("with every list: every word sound", sweep("lists", PPC_CFILTER_ALL) == 0);
    M.pt.blinded = 0;
}

static void model(void)
{
    struct ppc_evt e;

    capturing("eth0");
    identity();
    answer(true, 3);
    check("model: an answer, then a stale one dropped whole", M.have_port_lists && M.port.nevt == 3);
    M.want_port = 9;
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_PORT_BEGIN;
    e.u.port_head.req = 8;
    check("model: an answer to an older request is not opened", psk_model_apply(&M, &e, 0) == 0 && !M.port_open);
    e.kind = PPC_EVT_PORT_END;
    check("model: nor taken", psk_model_apply(&M, &e, 0) == 0 && M.port.nevt == 3);
    M.want_port = 7;
    answer(false, 0);
    check("model: the newest answer replaces the last, whole", M.port.nevt == 0 && M.port.nnbr == 2);
    psk_model_helper_stopped(&M, PSK_EXIT_NORMAL, 0, 0);
    check("model: the lists go with the helper; the identity stays", !M.have_port_lists && M.have_port_id &&
                                                                          M.port.nnbr == 0 && M.want_port == 0);
}

static void wifi_filter_air(void)
{
    struct psk_port_hero h;
    struct psk_port_tile t;
    struct psk_port_find f[4];
    char b[1400];
    const char *word = "";
    unsigned i;
    int ok;

    capturing("wlan0");
    check("Wi-Fi: the state", psk_port_state(&M, PPC_CFILTER_ALL) == PSK_PS_WIFI);
    psk_port_live(&M, PPC_CFILTER_ALL, b, 96, &word);
    check("Wi-Fi: LIVE's line says routers only", strcmp(b, "WI-FI \xc2\xb7 ROUTERS ONLY") == 0);
    psk_port_hero(&M, PPC_CFILTER_ALL, &h);
    check("Wi-Fi: switch protocols do not cross Wi-Fi", strcmp(h.name, "WI-FI") == 0 &&
                                                          strcmp(h.desc, "SWITCH PROTOCOLS DO NOT CROSS WI-FI") == 0);
    psk_port_limits(&M, PPC_CFILTER_ALL, b, sizeof(b));
    check("Wi-Fi: and the limits say so", strstr(b, "Switch protocols do not cross Wi-Fi") != NULL);
    ok = 1;
    for (i = PSK_TILE_VLAN; i <= PSK_TILE_STP; i++) {
        psk_port_tile(&M, PPC_CFILTER_ALL, i, &t);
        ok = ok && strcmp(t.value, "NOT READ HERE") == 0 && t.tag == PSK_TAG_NONE;
    }
    check("Wi-Fi: the switch's tiles say they are not read here", ok);
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_LINK, &t);
    check("Wi-Fi: LINK says a Wi-Fi link reports no speed", strcmp(t.value, "WI-FI") == 0);
    check("Wi-Fi: every word sound", sweep("wifi", PPC_CFILTER_ALL) == 0);

    capturing("eth0");
    check("IP AND ARP: the state", psk_port_state(&M, PPC_CFILTER_IP) == PSK_PS_FILTERED);
    psk_port_live(&M, PPC_CFILTER_IP, b, 96, &word);
    check("IP AND ARP: LIVE's line names the filter", strcmp(b, "NOT CAPTURED \xc2\xb7 FILTER IP AND ARP") == 0);
    psk_port_limits(&M, PPC_CFILTER_NAMES, b, sizeof(b));
    check("DNS AND DHCP: the limits name it and what it keeps out",
          strstr(b, "The capture filter DNS AND DHCP passes IP, IPv6 and ARP only") != NULL);
    psk_port_ipv6_text(&M, PPC_CFILTER_NAMES, b, sizeof(b));
    check("DNS AND DHCP keeps router advertisements out too", strstr(b, "keeps router advertisements out") != NULL);
    check("filtered: every word sound", sweep("filtered", PPC_CFILTER_IP) == 0);

    capturing("wlan1");
    M.air = true;
    identity();
    answer(true, PPC_PK_COUNT);
    psk_port_live(&M, PPC_CFILTER_ALL, b, 96, &word);
    check("AIR: no PORT: no state, no line, no event", psk_port_state(&M, PPC_CFILTER_ALL) == PSK_PS_NONE && !b[0] &&
                                                          psk_port_finds(&M, f, 4) == 0);
    {
        struct psk_sum s;
        struct psk_sum_setup set = { false, PPC_CFILTER_ALL, false, false, NULL };

        psk_summary(&M, &set, &s);
        check("AIR: the summary's PORT line is empty (not shown)", !s.text[PSK_SUM_PORT][0]);
    }
}

static void plurals(void)
{
    struct psk_port_tile t;
    char b[256];

    capturing("eth0");
    M.pt.eapol = 1;
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_ACCESS, &t);
    check("1 FRAME", strncmp(t.sub, "1 FRAME \xc2\xb7", 10) == 0);
    M.pt.eapol = 2;
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_ACCESS, &t);
    check("2 FRAMES", strncmp(t.sub, "2 FRAMES \xc2\xb7", 11) == 0);
    M.pt.stp = 1;
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_STP, &t);
    check("1 BPDU", strncmp(t.sub, "1 BPDU \xc2\xb7", 9) == 0);
    M.pt.stp = 1200;
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_STP, &t);
    check("1 200 BPDUS", strncmp(t.sub, "1 200 BPDUS", 11) == 0);
    M.pt.routers = 1;
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_ROUTERS, &t);
    check("1 IPV6 ROUTER", strcmp(t.value, "1 IPV6 ROUTER") == 0);
    M.pt.prefixes = 2;
    psk_port_tile(&M, PPC_CFILTER_ALL, PSK_TILE_ROUTERS, &t);
    check("2 PREFIXES", strstr(t.sub, "2 PREFIXES") != NULL);
    identity();
    M.have_port = true;
    M.pt.events_warn = 1;
    M.pt.events_note = 1;
    M.state = PPC_STATE_STOPPED;
    psk_port_summary(&M, PPC_CFILTER_ALL, b, sizeof(b));
    check("1 TO CHECK, 1 NOTE", strstr(b, "1 TO CHECK \xc2\xb7 1 NOTE") && !strstr(b, "NOTES"));
    M.pt.events_note = 3;
    psk_port_summary(&M, PPC_CFILTER_ALL, b, sizeof(b));
    check("3 NOTES", strstr(b, "3 NOTES") != NULL);
    check("the tag words", strcmp(psk_port_tag_word(PSK_TAG_ADVERTISED), "ADVERTISED") == 0 &&
                               strcmp(psk_port_tag_word(PSK_TAG_SEEN), "SEEN") == 0 &&
                               strcmp(psk_port_tag_word(PSK_TAG_INFERRED), "INFERRED") == 0 &&
                               strcmp(psk_port_tag_word(PSK_TAG_NONE), "") == 0);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    listening();
    heard();
    lists();
    model();
    wifi_filter_air();
    plurals();
    check("no verdict word anywhere PORT speaks (rule 45)", bad_words == 0);
    check("every sentence whole in its buffer", bad_fits == 0);
    printf("psk_port_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
