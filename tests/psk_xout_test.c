/*
 * PacketShark EVIDENCE OUT in words (apps/packetshark/psk_xout.h) and the
 * CAPTURES workspace's listing (apps/packetshark/psk_saves.h), from model
 * states built as the helper words them (protocol 13's structs, put into the
 * model by psk_model_apply) and a captures folder the test fills: no helper,
 * no screen.
 *
 * What is checked:
 *   - the model takes vexpr.ok and vexpr.bad for the view asked last, an
 *     xcount (or the export.fail that answered it) and an export's run,
 *     done and fail for the request asked last, and drops the rest;
 *   - every scope in words and as the spec the helper is sent: the whole
 *     capture, the packets shown (the expression ANDed with the chips an
 *     expression can say, the rest said in the warning tone, nothing
 *     filtered as the whole capture, too long refused), PINNED, a flow, a
 *     device by address or MAC, a finding by its spec, two minutes around a
 *     mark;
 *   - the sheet from each entry: its scopes and switch, the formats and the
 *     tables each offers, CSV and REPORT asked for the whole capture and
 *     said to be, what it holds before it is made (counting, counted,
 *     refused, nothing in scope), privacy for HEADERS, FULL, unknown, CSV
 *     and AIR, where it goes, its progress, its file and its refusals;
 *   - the folder: captures (with and without their record) and exports of
 *     every format and scope listed newest first, by kind, never a link, a
 *     second name or another file; totals and free space; an export
 *     deleted alone, a capture with its record;
 *   - the rows' and the sheet's words: when, what, where it opens, how it
 *     leaves, DELETE's question;
 *   - the filter's words: the bar's, vexpr.bad with its place, the quick
 *     terms from INSPECT's packet, a term appended, the three filters;
 *   - no verdict word anywhere.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "psk_xout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define DOT " \xc2\xb7 "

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

/* No word of EVIDENCE OUT calls anything missing, broken or a fault, and
 * nothing is scored. */
static int verdicts;

static void no_verdict(const char *s)
{
    static const char *const bad[] = { "MISSING", "BROKEN", "FAULT", "SCORE", "HEALTH", "LIKELY", "PROBABLY", "%" };
    size_t i;

    for (i = 0; s && i < sizeof(bad) / sizeof(bad[0]); i++) {
        if (strstr(s, bad[i])) {
            printf("     a verdict word in '%s'\n", s);
            verdicts++;
        }
    }
}

static unsigned apply(const struct ppc_evt *e)
{
    return psk_model_apply(&M, e, 1000);
}

/* ---- the model ---------------------------------------------------------------------------------- */

static void test_model(void)
{
    struct ppc_evt e;

    psk_model_init(&M);
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_VEXPR;
    e.u.vexpr.view_id = 7;
    e.u.vexpr.ok = 1;
    snprintf(e.u.vexpr.text, sizeof(e.u.vexpr.text), "tcp");
    check("a vexpr answer nobody asked for is dropped", apply(&e) == 0 && !M.have_vexpr);
    M.want_vexpr = 7;
    check("vexpr.ok for the view asked last is taken", apply(&e) == PSK_CHANGED_VEXPR && M.have_vexpr && M.vx.ok &&
                                                           strcmp(M.vx.text, "tcp") == 0);
    e.u.vexpr.view_id = 6;
    check("and an older view's is not", apply(&e) == 0);
    e.u.vexpr.view_id = 7;
    e.u.vexpr.ok = 0;
    e.u.vexpr.pos = 4;
    snprintf(e.u.vexpr.text, sizeof(e.u.vexpr.text), "UNKNOWN WORD");
    check("vexpr.bad is taken with its place", apply(&e) == PSK_CHANGED_VEXPR && !M.vx.ok && M.vx.pos == 4);

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_XCOUNT;
    e.u.xcount.req = 3;
    e.u.xcount.packets = 10;
    e.u.xcount.whole = 8;
    e.u.xcount.summary_only = 2;
    check("an xcount nobody asked for is dropped", apply(&e) == 0 && !M.have_xcount);
    M.want_xcount = 3;
    check("the newest xcount is taken", apply(&e) == PSK_CHANGED_EXPORT && M.have_xcount && M.xc.packets == 10 &&
                                            M.xc_fail[0] == '\0');
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_EXPORT;
    e.u.export_.req = 3;
    e.u.export_.phase = PPC_XP_FAIL;
    snprintf(e.u.export_.name, sizeof(e.u.export_.name), "state");
    check("an export.fail answering the count says why it was not counted",
          apply(&e) == PSK_CHANGED_EXPORT && M.have_xcount && strcmp(M.xc_fail, "state") == 0 && M.xc.packets == 0);
    M.want_export = 4;
    M.xp_phase = PSK_XP_ASKED;
    e.u.export_.req = 4;
    e.u.export_.phase = PPC_XP_RUN;
    e.u.export_.done = 10;
    e.u.export_.total = 40;
    e.u.export_.name[0] = '\0';
    check("export.run for the newest export", apply(&e) == PSK_CHANGED_EXPORT && M.xp_phase == PSK_XP_RUN &&
                                                  M.xp.done == 10);
    e.u.export_.req = 2;
    check("and another request's is dropped", apply(&e) == 0 && M.xp.done == 10);
    e.u.export_.req = 4;
    e.u.export_.phase = PPC_XP_DONE;
    e.u.export_.done = 40;
    e.u.export_.bytes = 4096;
    e.u.export_.omitted = 2;
    snprintf(e.u.export_.name, sizeof(e.u.export_.name), "export-20261215-153000-flow.pcapng");
    check("export.done with its file", apply(&e) == PSK_CHANGED_EXPORT && M.xp_phase == PSK_XP_DONE &&
                                           strcmp(M.xp.name, "export-20261215-153000-flow.pcapng") == 0);
    psk_model_clear_packets(&M);
    check("nothing of it outlives the helper", M.want_vexpr == 0 && M.want_xcount == 0 && M.want_export == 0 &&
                                                   M.xp_phase == PSK_XP_NONE && !M.have_xcount);
}

/* ---- scopes ------------------------------------------------------------------------------------- */

static void test_scopes(void)
{
    struct psk_xo_scope s;
    struct psk_xo_view v;
    struct ppc_evt_flow_row r;
    char arg[48];
    char longexpr[300];
    struct ppc_evt_net_event ne;
    struct ppc_evt_port_event pe;

    psk_xo_scope_all(&s, NULL);
    check("ALL: the whole capture", s.ok && s.spec.scope == PPC_XS_ALL && strcmp(s.head, "THE WHOLE CAPTURE") == 0 &&
                                        strcmp(s.chip, "WHOLE CAPTURE") == 0);
    psk_xo_scope_all(&s, "capture-20261215-120000.pcap");
    check("a reopened one names its file", strstr(s.detail, "capture-20261215-120000.pcap") != NULL);

    memset(&v, 0, sizeof(v));
    v.id = 17;
    v.filtered = true;
    v.words = "ALL PROTOCOLS";
    v.expr = "tcp and host 192.0.2.7";
    psk_xo_scope_shown(&s, &v);
    check("SHOWN: the list itself by its id, its expression said and not retold",
          s.ok && s.spec.scope == PPC_XS_SHOWN && s.spec.id == 17 && s.spec.expr[0] == '\0' &&
              strcmp(s.head, "PACKETS SHOWN") == 0 && strcmp(s.detail, "tcp and host 192.0.2.7") == 0 && !s.warn[0]);
    v.words = "REFUSED CONNECTIONS" DOT "TCP" DOT "HOST 02:00:5e:10:00:fe";
    v.expr = "";
    psk_xo_scope_shown(&s, &v);
    check("a protocol choice, a diagnosis and a MAC: the same list, never the whole capture, nothing left out to warn of",
          s.ok && s.spec.scope == PPC_XS_SHOWN && s.spec.id == 17 && !s.warn[0] &&
              strcmp(s.detail, "REFUSED CONNECTIONS" DOT "TCP" DOT "HOST 02:00:5e:10:00:fe") == 0);
    v.expr = "dns or ntp";
    psk_xo_scope_shown(&s, &v);
    check("chips and an expression: both said", strstr(s.detail, "02:00:5e:10:00:fe" DOT "dns or ntp") != NULL);
    memset(longexpr, 'a', 255);
    longexpr[255] = '\0';
    v.expr = longexpr;
    psk_xo_scope_shown(&s, &v);
    check("the longest expression beside chips is said whole, and is still the list",
          s.ok && s.spec.id == 17 && strstr(s.detail, longexpr) != NULL);
    v.id = 0;
    psk_xo_scope_shown(&s, &v);
    check("no list asked for yet: not asked, and said", !s.ok && strstr(s.warn, "NOT SHOWN YET") != NULL);
    memset(&v, 0, sizeof(v));
    v.words = "ALL PROTOCOLS";
    psk_xo_scope_shown(&s, &v);
    check("nothing filtered: the whole capture, which is what is shown", s.ok && s.spec.scope == PPC_XS_ALL &&
                                                                              strstr(s.detail, "NOTHING IS FILTERED") != NULL);
    check("a list that changed since is refused in words", strstr(psk_xo_fail_text("view"), "HAS CHANGED SINCE") != NULL);

    psk_xo_scope_pinned(&s, 4);
    check("PINNED", s.spec.scope == PPC_XS_PINNED && strcmp(s.head, "PINNED PACKETS") == 0 &&
                        strstr(s.detail, "4 PACKETS PINNED") != NULL);
    memset(&r, 0, sizeof(r));
    r.id = 9;
    r.l4 = 6;
    snprintf(r.a, sizeof(r.a), "192.0.2.7");
    snprintf(r.b, sizeof(r.b), "198.51.100.4");
    r.a_port = 51514;
    r.b_port = 443;
    psk_xo_scope_flow(&s, &r);
    check("FLOW: its id and its ends", s.ok && s.spec.scope == PPC_XS_FLOW && s.spec.id == 9 &&
                                           strcmp(s.head, "FLOW 9") == 0 &&
                                           strcmp(s.detail, "192.0.2.7:51514 \xe2\x87\x84 198.51.100.4:443" DOT "TCP") == 0);
    snprintf(r.a, sizeof(r.a), "2001:db8::7");
    snprintf(r.b, sizeof(r.b), "2001:db8::1");
    r.l4 = 58;
    psk_xo_scope_flow(&s, &r);
    check("an ICMPv6 flow has no ports", strcmp(s.detail, "2001:db8::7 \xe2\x87\x84 2001:db8::1" DOT "ICMPV6") == 0);
    r.l4 = 17;
    psk_xo_scope_flow(&s, &r);
    check("an IPv6 address with its port in brackets", strstr(s.detail, "[2001:db8::7]:51514") != NULL);
    psk_xo_scope_flow(&s, NULL);
    check("no flow: not asked", !s.ok);

    psk_xo_scope_device(&s, "192.0.2.7", "02:00:5e:10:00:07");
    check("DEVICE by its address", s.ok && s.spec.scope == PPC_XS_DEVICE && strcmp(s.spec.arg, "192.0.2.7") == 0 &&
                                       strcmp(s.head, "DEVICE 192.0.2.7") == 0 && strstr(s.detail, "MAC\xc2\xa0" "02:00:5e") != NULL);
    psk_xo_scope_device(&s, "", "02:00:5e:10:00:07");
    check("or by its MAC", s.ok && strcmp(s.spec.arg, "02:00:5e:10:00:07") == 0 && strstr(s.detail, "BY ITS MAC"));
    psk_xo_scope_device(&s, "", "");
    check("nothing to name it by: not asked", !s.ok);

    memset(&ne, 0, sizeof(ne));
    ne.kind = 3;
    ne.seq = 812;
    memset(&pe, 0, sizeof(pe));
    pe.kind = 5;
    pe.seq = 1204;
    check("a finding's specs, as ppc_proto.h names them",
          strcmp(psk_xo_finding_net(&ne, arg, sizeof(arg)), "net:3:812") == 0 &&
              strcmp(psk_xo_finding_port(&pe, arg, sizeof(arg)), "port:5:1204") == 0 &&
              strcmp(psk_xo_finding_sig(2, arg, sizeof(arg)), "sig:2") == 0);
    psk_xo_scope_finding(&s, "net:3:812", "TWO MACS CLAIM ONE ADDRESS", "192.0.2.77");
    check("FINDING", s.ok && s.spec.scope == PPC_XS_FINDING && strcmp(s.spec.arg, "net:3:812") == 0 &&
                         strcmp(s.detail, "TWO MACS CLAIM ONE ADDRESS" DOT "192.0.2.77") == 0);
    psk_xo_scope_finding(&s, "", "X", "");
    check("a finding naming no packet: not asked", !s.ok);

    psk_xo_scope_mark(&s, 2, 192000);
    check("TIME: a minute either side of the mark", s.spec.scope == PPC_XS_TIME && s.spec.from_ms == 132000 &&
                                                         s.spec.to_ms == 252000 &&
                                                         strcmp(s.head, "2 MINUTES AROUND MARK 2") == 0 &&
                                                         strcmp(s.detail, "02:12 TO 04:12 INTO THE CAPTURE") == 0);
    psk_xo_scope_mark(&s, 1, 20000);
    check("never before the capture began", s.spec.from_ms == 0 && s.spec.to_ms == 80000);
}

/* ---- the sheet ---------------------------------------------------------------------------------- */

static void test_sheet(void)
{
    struct psk_xo_sheet x;
    struct psk_xo_scope s;
    struct ppc_export_spec sp;
    struct ppc_evt_flow_row r;
    char head[96];
    char detail[PSK_XO_TEXT];
    char note[PSK_XO_TEXT];
    char lines[6][PSK_XO_LINE];
    bool warn[6];
    unsigned n;
    unsigned i;
    bool to;

    psk_xo_open(&x, PSK_XO_SUMMARY, NULL, 0, false, PPC_KEEP_HEADERS, NULL);
    check("from the summary: the whole capture alone, PCAPNG", x.nscopes == 1 && x.format == PPC_XF_PCAPNG &&
                                                                   psk_xo_scope_now(&x)->spec.scope == PPC_XS_ALL);
    check("every format, every table", psk_xo_formats(&x) == 0xfu && psk_xo_tables(&x) == 0x1fu);
    psk_xo_spec(&x, &sp);
    check("its spec: ALL as PCAPNG", sp.scope == PPC_XS_ALL && sp.format == PPC_XF_PCAPNG);

    memset(&r, 0, sizeof(r));
    r.id = 9;
    r.l4 = 6;
    snprintf(r.a, sizeof(r.a), "192.0.2.7");
    snprintf(r.b, sizeof(r.b), "198.51.100.4");
    psk_xo_scope_flow(&s, &r);
    psk_xo_open(&x, PSK_XO_FLOW, &s, 3, false, PPC_KEEP_HEADERS, NULL);
    check("from a flow: the flow, then the whole capture (no PINNED but in PACKETS)",
          x.nscopes == 2 && strcmp(x.scopes[0].chip, "FLOW 9") == 0 && strcmp(x.scopes[1].chip, "WHOLE CAPTURE") == 0);
    check("a flow offers the FLOWS and TALKERS tables, FLOWS first",
          psk_xo_tables(&x) == ((1u << PPC_XT_FLOWS) | (1u << PPC_XT_TALKERS)) && x.table == PPC_XT_FLOWS);
    psk_xo_spec(&x, &sp);
    check("its spec: FLOW 9 as PCAPNG", sp.scope == PPC_XS_FLOW && sp.id == 9 && sp.format == PPC_XF_PCAPNG);
    psk_xo_format(&x, PPC_XF_CSV);
    psk_xo_spec(&x, &sp);
    psk_xo_what(&x, head, sizeof(head), detail, sizeof(detail), note, sizeof(note));
    check("CSV: a session summary of the whole capture, and said to be",
          sp.scope == PPC_XS_ALL && sp.format == PPC_XF_CSV && sp.table == PPC_XT_FLOWS && sp.id == 0 &&
              strcmp(head, "THE WHOLE CAPTURE") == 0 && strstr(detail, "ONE TABLE OF ITS FLOWS") &&
              strcmp(note, "A CSV TABLE DESCRIBES THE WHOLE CAPTURE, NOT ONLY FLOW 9") == 0);
    psk_xo_format(&x, PPC_XF_REPORT);
    psk_xo_what(&x, head, sizeof(head), detail, sizeof(detail), note, sizeof(note));
    check("REPORT likewise", strstr(note, "A REPORT DESCRIBES THE WHOLE CAPTURE") != NULL && psk_xo_warn(&x)[0] == '\0');
    psk_xo_table(&x, PPC_XT_PORT);
    check("a table the scope does not offer is not taken", x.table == PPC_XT_FLOWS);
    psk_xo_pick(&x, 1);
    check("switched to the whole capture: every table", psk_xo_tables(&x) == 0x1fu);
    psk_xo_table(&x, PPC_XT_PORT);
    check("and PORT's taken", x.table == PPC_XT_PORT);

    psk_xo_open(&x, PSK_XO_PORT, NULL, 0, false, PPC_KEEP_HEADERS, NULL);
    check("from PORT: a REPORT, and CSV's table PORT", x.format == PPC_XF_REPORT && x.table == PPC_XT_PORT);
    psk_xo_open(&x, PSK_XO_SUMMARY, NULL, 0, true, PPC_KEEP_HEADERS, NULL);
    check("AIR: DEVICES alone", psk_xo_tables(&x) == (1u << PPC_XT_DEVICES) && x.table == PPC_XT_DEVICES);
    psk_xo_recording(&x, true);
    check("AIR is not recorded: no table of a recording", psk_xo_tables(&x) == (1u << PPC_XT_DEVICES));
    {
        /* RECORDER: a recording is open */
        struct psk_xo_sheet r;
        struct ppc_export_spec rs;
        struct psk_xo_scope flow;
        struct ppc_evt_flow_row row;
        char rh[PSK_XO_LINE];
        char rd[PSK_XO_LINE];
        char rn[PSK_XO_LINE];
        char rl[6][PSK_XO_LINE];
        bool rw[6];
        unsigned k;

        memset(&row, 0, sizeof(row));
        row.id = 9;
        row.l4 = 6;
        snprintf(row.a, sizeof(row.a), "192.0.2.10");
        snprintf(row.b, sizeof(row.b), "198.51.100.7");
        psk_xo_scope_flow(&flow, &row);
        psk_xo_open(&r, PSK_XO_FLOW, &flow, 0, false, PPC_KEEP_HEADERS, NULL);
        check("no recording open: HISTORY and EVENTS are not offered",
              !(psk_xo_tables(&r) & ((1u << PPC_XT_HISTORY) | (1u << PPC_XT_EVENTS))));
        psk_xo_recording(&r, true);
        psk_xo_format(&r, PPC_XF_CSV);
        check("a recording open: both, after the entry's own tables", r.table == PPC_XT_FLOWS &&
                  psk_xo_tables(&r) == ((1u << PPC_XT_FLOWS) | (1u << PPC_XT_TALKERS) | (1u << PPC_XT_HISTORY) | (1u << PPC_XT_EVENTS)));
        for (k = PPC_XT_HISTORY; k <= PPC_XT_EVENTS; k++) {
            psk_xo_table(&r, k);
            psk_xo_what(&r, rh, sizeof(rh), rd, sizeof(rd), rn, sizeof(rn));
            check("asked for the whole recording, and said to be, not only what is in memory",
                  psk_xo_spec(&r, &rs) && rs.scope == PPC_XS_ALL && rs.format == PPC_XF_CSV && rs.table == k &&
                      strcmp(rh, "THE WHOLE RECORDING") == 0 && strstr(rd, psk_xo_table_word(k)) && strstr(rn, "NOT ONLY OF WHAT IS IN MEMORY") &&
                      psk_xo_table_sub(k)[0]);
        }
        psk_model_init(&M);
        M.want_xcount = 1;
        M.have_xcount = true;
        M.xc.bytes = 640000;
        k = psk_xo_holds(&r, &M, rl, rw, 6);
        check("what they hold: counts and events, never the packets, and about how large",
              k == 3 && strstr(rl[0], "NOT THE PACKETS") && strstr(rl[1], "SUMMARY ONLY") && strcmp(rl[2], "ABOUT 640 KB") == 0 && !rw[0] &&
                  psk_xo_can_export(&r, &M));
    }
    psk_xo_scope_finding(&s, "port:5:1204", "A SECOND IPV6 ROUTER ADVERTISES", "");
    psk_xo_open(&x, PSK_XO_FINDING, &s, 0, false, PPC_KEEP_HEADERS, NULL);
    check("a PORT finding: FINDINGS and PORT", psk_xo_tables(&x) == ((1u << PPC_XT_FINDINGS) | (1u << PPC_XT_PORT)) &&
                                                  x.table == PPC_XT_FINDINGS);
    {
        struct psk_xo_view v;

        memset(&v, 0, sizeof(v));
        v.id = 8;
        v.filtered = true;
        v.words = "ALL PROTOCOLS";
        v.expr = "udp";
        psk_xo_scope_shown(&s, &v);
        psk_xo_open(&x, PSK_XO_PACKETS, &s, 2, false, PPC_KEEP_HEADERS, NULL);
        check("from PACKETS with pins: SHOWN, PINNED, the whole capture",
              x.nscopes == 3 && strcmp(x.scopes[0].chip, "SHOWN") == 0 && strcmp(x.scopes[1].chip, "PINNED") == 0 &&
                  x.scopes[2].spec.scope == PPC_XS_ALL);
        psk_xo_open(&x, PSK_XO_PACKETS, &s, 0, false, PPC_KEEP_HEADERS, NULL);
        check("and without pins, no PINNED", x.nscopes == 2);
        v.id = 0;
        psk_xo_scope_shown(&s, &v);
        psk_xo_open(&x, PSK_XO_PACKETS, &s, 0, false, PPC_KEEP_HEADERS, NULL);
        {
            struct ppc_export_spec xs;

            check("a list not shown yet is the sheet's warning, and nothing is asked",
                  strstr(psk_xo_warn(&x), "NOT SHOWN YET") != NULL && !psk_xo_spec(&x, &xs));
        }
    }

    /* what it holds */
    psk_model_init(&M);
    psk_xo_open(&x, PSK_XO_SUMMARY, NULL, 0, false, PPC_KEEP_HEADERS, NULL);
    M.want_xcount = 5;
    n = psk_xo_holds(&x, &M, lines, warn, 6);
    M.have_xcount = true;
    snprintf(M.xc_fail, sizeof(M.xc_fail), "view");
    n = psk_xo_holds(&x, &M, lines, warn, 6);
    check("a count refused for what it asks: said, and EXPORT not offered",
          n == 1 && warn[0] && strstr(lines[0], "HAS CHANGED SINCE") != NULL && !psk_xo_can_export(&x, &M));
    snprintf(M.xc_fail, sizeof(M.xc_fail), "state");
    check("refused for the moment only: EXPORT stays", psk_xo_can_export(&x, &M));
    M.xc_fail[0] = '\0';
    M.have_xcount = false;
    n = psk_xo_holds(&x, &M, lines, warn, 6);
    check("asked, not answered: counting", n == 1 && strstr(lines[0], "COUNTING") != NULL && !warn[0]);
    M.have_xcount = true;
    M.xc.packets = 312;
    M.xc.whole = 300;
    M.xc.summary_only = 12;
    M.xc.expired = 3;
    M.xc.bytes = 1200000;
    n = psk_xo_holds(&x, &M, lines, warn, 6);
    for (i = 0; i < n; i++) {
        no_verdict(lines[i]);
    }
    check("counted: in scope, kept whole and in the file, summary only and not in it, expired and gone, its size",
          n == 5 && strcmp(lines[0], "312 PACKETS IN SCOPE") == 0 &&
              strcmp(lines[1], "300 KEEP THEIR BYTES AND GO IN THE FILE") == 0 &&
              strcmp(lines[2], "! 12 SUMMARY ONLY" DOT "THEIR BYTES LEFT THE BUFFER" DOT "NOT IN THE FILE") == 0 && warn[2] &&
              strcmp(lines[3], "! 3 EXPIRED" DOT "GONE FROM THE BUFFER") == 0 && warn[3] && strcmp(lines[4], "ABOUT 1.2 MB") == 0 &&
              !warn[0] && !warn[1]);
    M.xc.summary_only = 0;
    M.xc.expired = 0;
    n = psk_xo_holds(&x, &M, lines, warn, 6);
    check("none left out: said plainly, not in the warning tone", n == 5 && !warn[2] && !warn[3] &&
                                                                       strncmp(lines[2], "0 SUMMARY ONLY", 14) == 0);
    check("EXPORT can be tapped", psk_xo_can_export(&x, &M));
    psk_xo_format(&x, PPC_XF_REPORT);
    n = psk_xo_holds(&x, &M, lines, warn, 6);
    check("a REPORT: a summary of the whole capture", n == 4 && strcmp(lines[0], "A SESSION SUMMARY OF THE WHOLE CAPTURE") == 0);
    psk_xo_format(&x, PPC_XF_PCAPNG);
    M.xc.packets = 0;
    M.xc.whole = 0;
    n = psk_xo_holds(&x, &M, lines, warn, 6);
    check("nothing in scope: said, and EXPORT not offered", n == 1 && warn[0] && strstr(lines[0], "NO PACKET") &&
                                                               !psk_xo_can_export(&x, &M));
    snprintf(M.xc_fail, sizeof(M.xc_fail), "state");
    n = psk_xo_holds(&x, &M, lines, warn, 6);
    check("refused: why, in the warning tone; EXPORT still asks the helper itself",
          n == 1 && warn[0] && strstr(lines[0], "! NOT COUNTED") && strstr(lines[0], "STOPPED OR REOPENED") &&
              psk_xo_can_export(&x, &M));
    M.xp_phase = PSK_XP_RUN;
    check("not while an export is being made", !psk_xo_can_export(&x, &M));

    /* privacy and where */
    psk_xo_open(&x, PSK_XO_SUMMARY, NULL, 0, false, PPC_KEEP_HEADERS, NULL);
    n = psk_xo_privacy(&x, lines, warn, 6);
    check("HEADERS: headers and plumbing, no payload", n == 1 && !warn[0] &&
                                                           strcmp(lines[0], "HEADERS" DOT "HEADERS AND NETWORK PLUMBING ONLY, NO PAYLOAD") == 0);
    x.keep = PPC_KEEP_FULL;
    n = psk_xo_privacy(&x, lines, warn, 6);
    check("FULL: whole packets and what they may hold, in the warning tone",
          n == 1 && warn[0] && strstr(lines[0], "PASSWORDS OR PERSONAL DATA") && strncmp(lines[0], "! FULL", 6) == 0);
    x.keep = PPC_REOPEN_KEEP_UNKNOWN;
    n = psk_xo_privacy(&x, lines, warn, 6);
    check("not known: payload is left out, as the helper leaves it out (H1)",
          n == 1 && !warn[0] && strstr(lines[0], "PAYLOAD LEFT OUT") && !strstr(lines[0], "MAY HOLD"));
    x.keep = PPC_KEEP_HEADERS;
    x.format = PPC_XF_CSV;
    n = psk_xo_privacy(&x, lines, warn, 6);
    check("CSV and REPORT: no DNS name, no identity, infrastructure alone named",
          n == 2 && strcmp(lines[0], "NO DNS NAMES AND NO IDENTITIES") == 0 && strstr(lines[1], "ONLY FOR INFRASTRUCTURE"));
    x.keep = PPC_KEEP_FULL;
    n = psk_xo_privacy(&x, lines, warn, 6);
    check("unless FULL", n == 2 && strstr(lines[1], "AS THE FULL CAPTURE NAMES THEM") != NULL);
    x.air = true;
    x.keep = PPC_KEEP_HEADERS;
    n = psk_xo_privacy(&x, lines, warn, 6);
    check("AIR: stations by pseudonym", n == 3 && strstr(lines[2], "STATIONS ONLY BY PSEUDONYM") != NULL);
    n = psk_xo_where(lines, 6);
    check("where: on this device, nothing sent, out only by SSH or the card",
          n == 2 && strstr(lines[0], "NOTHING IS SENT") && strstr(lines[1], "ONLY BY SSH OR THE CARD"));

    /* its outcome */
    psk_model_init(&M);
    M.xp_phase = PSK_XP_RUN;
    M.xp.done = 1024;
    M.xp.total = 4096;
    n = psk_xo_outcome(&M, lines, warn, 6, &to);
    check("writing: how far", n == 1 && strcmp(lines[0], "WRITING" DOT "1 024 OF 4 096") == 0 && !to);
    M.xp_phase = PSK_XP_DONE;
    M.xp.done = 4096;
    M.xp.bytes = 1200000;
    M.xp.omitted = 12;
    snprintf(M.xp.name, sizeof(M.xp.name), "export-20261215-153000-flow.pcapng");
    n = psk_xo_outcome(&M, lines, warn, 6, &to);
    check("written: its name, its size, what was left out, and a way to CAPTURES",
          n == 3 && strcmp(lines[0], "WRITTEN" DOT "export-20261215-153000-flow.pcapng") == 0 &&
              strcmp(lines[1], "1.2 MB" DOT "4 096 WRITTEN") == 0 && warn[2] && strstr(lines[2], "12 OF THE SCOPE LEFT OUT") &&
              to);
    M.xp_phase = PSK_XP_FAIL;
    snprintf(M.xp.name, sizeof(M.xp.name), "nospace");
    n = psk_xo_outcome(&M, lines, warn, 6, &to);
    check("refused: the code in words", n == 1 && warn[0] && strstr(lines[0], "NOT ENOUGH ROOM") && !to);
    {
        static const char *const codes[] = { "nospace", "io", "empty", "toolarge", "state", "badscope" };
        bool all = true;
        bool distinct = true;

        for (i = 0; i < 6; i++) {
            unsigned k;

            all = all && strcmp(psk_xo_fail_text(codes[i]), psk_xo_fail_text("x")) != 0;
            for (k = 0; k < i; k++) {
                distinct = distinct && strcmp(psk_xo_fail_text(codes[i]), psk_xo_fail_text(codes[k])) != 0;
            }
            no_verdict(psk_xo_fail_text(codes[i]));
        }
        check("every refusal code in its own words", all && distinct);
    }
    for (i = 0; i < PPC_XF_COUNT; i++) {
        no_verdict(psk_xo_format_sub(i));
    }
    for (i = 0; i < PPC_XT_COUNT; i++) {
        no_verdict(psk_xo_table_sub(i));
    }
    for (i = 0; i < PSK_XO_FROMS; i++) {
        no_verdict(psk_xo_entry_sub(i));
    }
    check("the entries: one word, EXPORT…, and what each exports",
          strcmp(psk_xo_entry_title(), "EXPORT\xe2\x80\xa6") == 0 && strstr(psk_xo_entry_sub(PSK_XO_FLOW), "FLOW") &&
              strstr(psk_xo_entry_sub(PSK_XO_MARK), "TWO MINUTES"));
    psk_model_init(&M);
    M.state = PPC_STATE_STOPPED;
    M.reopened = false;
    check("available: a stopped capture, a reopened one read to its end; not capturing, not saving",
          psk_xo_available(&M, true, false) && !psk_xo_available(&M, true, true) && !psk_xo_available(&M, false, false) &&
              (M.state = PPC_STATE_CAPTURING, !psk_xo_available(&M, true, false)) &&
              (M.state = PPC_STATE_SAVING, !psk_xo_available(&M, true, false)) &&
              (M.state = PPC_STATE_STOPPED, M.reopened = true, psk_xo_available(&M, true, true)));
}

/* ---- the folder ---------------------------------------------------------------------------------- */

static char caps[400];

static void touch(const char *name, const char *text, int64_t mtime)
{
    char path[600];
    FILE *f;
    struct timeval tv[2];

    snprintf(path, sizeof(path), "%s/%s", caps, name);
    f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
    tv[0].tv_sec = tv[1].tv_sec = (time_t)mtime;
    tv[0].tv_usec = tv[1].tv_usec = 0;
    utimes(path, tv);
}

static bool exists(const char *name)
{
    char path[600];

    snprintf(path, sizeof(path), "%s/%s", caps, name);
    return access(path, F_OK) == 0;
}

static void test_folder(void)
{
    struct psk_file list[12];
    struct psk_file f;
    struct psk_files_totals t;
    char cwd[256];
    char path[600];
    char b[512];
    int n;
    bool pcapng = ppc_save_name_ok("capture-20261215-120000.pcapng");

    snprintf(caps, sizeof(caps), "%s/psk-xout-captures-%ld", getcwd(cwd, sizeof(cwd)) ? cwd : ".", (long)getpid());
    setenv("POCKETOS_CAPTURES_DIR", caps, 1);
    n = psk_files_list(list, 12, PSK_FILES_ALL, &t);
    check("no folder: nothing, and no free space said", n == 0 && t.captures == 0 && t.exports == 0 && !t.free_known);
    mkdir(caps, 0700);

    check("names: a capture, an export of each format and scope, and nothing else",
          psk_file_of("capture-20261215-120000.pcap", &f) == 0 && f.kind == PSK_FILE_CAPTURE && f.format == PPC_XF_PCAP &&
              psk_file_of("export-20261215-153000-flow.pcapng", &f) == 0 && f.kind == PSK_FILE_EXPORT &&
              f.format == PPC_XF_PCAPNG && f.scope == PPC_XS_FLOW &&
              psk_file_of("export-20261215-153000-all.html", &f) == 0 && f.format == PPC_XF_REPORT && f.scope == PPC_XS_ALL &&
              psk_file_of("export-20261215-153000-device.csv", &f) == 0 && f.format == PPC_XF_CSV &&
              f.scope == PPC_XS_DEVICE && psk_file_of("export-20261215-153000-pinned.pcap", &f) == 0 &&
              f.scope == PPC_XS_PINNED && psk_file_of("export-20261215-153000-other.pcap", &f) != 0 &&
              psk_file_of("capture-20261215-120000.csv", &f) != 0 && psk_file_of("notes.txt", &f) != 0 &&
              psk_file_of("capture-20261215-120000.json", &f) != 0 && psk_file_of("../x.pcap", &f) != 0 &&
              psk_file_of(NULL, &f) != 0);
    check(pcapng ? "a pcapng capture is one (SAVE's default)" : "a pcapng capture waits for SAVE's pcapng (not merged)",
          (psk_file_of("capture-20261215-120000.pcapng", &f) == 0) == pcapng);

    touch("capture-20261210-090000.pcap", "an old classic capture", 1765357200);
    touch("capture-20261210-090000.json", "{}", 1765357200);
    touch("capture-20261212-100000.pcap", "a capture without its record", 1765533600);
    touch("export-20261213-110000-flow.csv", "a,b\n", 1765623600);
    touch("export-20261214-120000-all.html", "<html></html>", 1765713600);
    touch("notes.txt", "not ours", 1765800000);
    touch("capture-20261215-120000.json", "{} a record with no capture", 1765800000);
    snprintf(path, sizeof(path), "%s/export-20261215-130000-all.pcapng", caps);
    if (symlink("/etc/passwd", path) != 0) {
        printf("note: no link made\n");
    }
    n = psk_files_list(list, 12, PSK_FILES_ALL, &t);
    check("listed newest first: the two exports, then the captures; no link, no record, nothing else",
          n == 4 && strcmp(list[0].name, "export-20261214-120000-all.html") == 0 &&
              strcmp(list[1].name, "export-20261213-110000-flow.csv") == 0 &&
              strcmp(list[2].name, "capture-20261212-100000.pcap") == 0 &&
              strcmp(list[3].name, "capture-20261210-090000.pcap") == 0);
    check("a capture says whether its record is beside it", n == 4 && !list[2].record && list[3].record &&
                                                                !list[0].record);
    check("the totals of both kinds, and the free space", t.captures == 2 && t.exports == 2 && t.free_known &&
                                                              t.free_bytes > 0 && t.bytes > 30);
    n = psk_files_list(list, 12, PSK_FILES_EXPORTS, &t);
    check("EXPORTS alone", n == 2 && list[0].kind == PSK_FILE_EXPORT && list[1].kind == PSK_FILE_EXPORT && t.captures == 2);
    n = psk_files_list(list, 12, PSK_FILES_CAPTURES, &t);
    check("CAPTURES alone", n == 2 && list[0].kind == PSK_FILE_CAPTURE);
    n = psk_files_list(list, 1, PSK_FILES_ALL, &t);
    check("the newest few when asked for fewer", n == 1 && strcmp(list[0].name, "export-20261214-120000-all.html") == 0);
    check("and the list says how many more", strcmp(psk_xo_files_more(PSK_FILES_ALL, &t, 1, b, sizeof(b)),
                                                    "THE NEWEST 1 OF 4 ARE LISTED") == 0 &&
                                                 psk_xo_files_more(PSK_FILES_ALL, &t, 4, b, sizeof(b))[0] == '\0');
    /* Audit M4: a capture saved while the clock was not set is dated 1970;
     * with the list full it must still be shown, first. */
    touch("capture-0001.pcap", "saved with no clock", 600);
    n = psk_files_list(list, 2, PSK_FILES_ALL, &t);
    check("M4: a file saved while the clock was not set comes first, not last and out of a full list",
          n == 2 && strcmp(list[0].name, "capture-0001.pcap") == 0 &&
              strcmp(list[1].name, "export-20261214-120000-all.html") == 0);
    check("M4: and it is counted", t.captures == 3);
    check("M4: removed again", psk_files_delete("capture-0001.pcap") == 0 && !exists("capture-0001.pcap"));
    check("an export is deleted alone", psk_files_delete("export-20261213-110000-flow.csv") == 0 &&
                                            !exists("export-20261213-110000-flow.csv") &&
                                            exists("capture-20261210-090000.json"));
    check("a capture with its record", psk_files_delete("capture-20261210-090000.pcap") == 0 &&
                                           !exists("capture-20261210-090000.pcap") &&
                                           !exists("capture-20261210-090000.json"));
    check("never a link, another file or a path", psk_files_delete("export-20261215-130000-all.pcapng") != 0 &&
                                                      psk_files_delete("notes.txt") != 0 &&
                                                      psk_files_delete("../notes.txt") != 0 && psk_files_delete(NULL) != 0 &&
                                                      exists("notes.txt") && access("/etc/passwd", F_OK) == 0);
    snprintf(b, sizeof(b), "rm -rf '%s'", caps);
    if (system(b) != 0) {
        printf("note: could not remove %s\n", caps);
    }
}

/* ---- CAPTURES' words ----------------------------------------------------------------------------- */

static void test_files_words(void)
{
    struct psk_files_totals t;
    struct psk_file f;
    char b[400];
    int64_t now = 1765800000; /* 2025-12-15 12:00 UTC */

    setenv("TZ", "UTC", 1);
    tzset();
    memset(&t, 0, sizeof(t));
    check("an empty folder", strcmp(psk_xo_files_head(&t, b, sizeof(b)), "NOTHING SAVED OR EXPORTED YET") == 0 &&
                                 strcmp(psk_xo_files_count(&t, b, sizeof(b)), "NONE") == 0 &&
                                 psk_xo_files_free(&t, b, sizeof(b))[0] == '\0' && !psk_xo_show_offered(&t));
    check("its empty states", strstr(psk_xo_files_empty(PSK_FILES_ALL, &t, b, sizeof(b)), "No capture has been saved") &&
                                  strstr(psk_xo_files_empty(PSK_FILES_EXPORTS, &t, b, sizeof(b)), "Nothing has been exported"));
    t.captures = 1;
    t.bytes = 12400;
    t.free_known = true;
    t.free_bytes = 34200000000ull;
    check("one capture", strcmp(psk_xo_files_head(&t, b, sizeof(b)), "1 CAPTURE" DOT "12.4 KB") == 0 &&
                             strcmp(psk_xo_files_count(&t, b, sizeof(b)), "1" DOT "12.4 KB") == 0 &&
                             !psk_xo_show_offered(&t));
    t.captures = 3;
    t.exports = 2;
    t.bytes = 41200000;
    check("captures and exports, and the switch between them",
          strcmp(psk_xo_files_head(&t, b, sizeof(b)), "3 CAPTURES" DOT "2 EXPORTS" DOT "41.2 MB") == 0 &&
              psk_xo_show_offered(&t) && strcmp(psk_xo_show_word(PSK_FILES_EXPORTS), "EXPORTS") == 0);
    check("free space", strcmp(psk_xo_files_free(&t, b, sizeof(b)), "34.2 GB FREE ON THIS DEVICE") == 0);
    check("when: today, yesterday, a date; or a clock that was not set",
          strcmp(psk_xo_file_when(now - 3600, now, b, sizeof(b)), "TODAY" DOT "11:00") == 0 &&
              strcmp(psk_xo_file_when(now - 86400, now, b, sizeof(b)), "YESTERDAY" DOT "12:00") == 0 &&
              strcmp(psk_xo_file_when(now - 5 * 86400, now, b, sizeof(b)), "10 DEC 2025" DOT "12:00") == 0 &&
              strcmp(psk_xo_file_when(1000, now, b, sizeof(b)), "CLOCK NOT SET WHEN IT WAS WRITTEN") == 0);
    psk_file_of("capture-20261210-090000.pcap", &f);
    f.bytes = 1200000;
    f.record = true;
    check("what: a capture's format, size and record",
          strcmp(psk_xo_file_what(&f, b, sizeof(b)), "CAPTURE" DOT "PCAP" DOT "1.2 MB" DOT "WITH ITS RECORD") == 0 &&
              strcmp(psk_xo_file_title(&f), "Capture") == 0 && strstr(psk_xo_file_opens(&f), "WIRESHARK"));
    f.record = false;
    check("without its record", strstr(psk_xo_file_what(&f, b, sizeof(b)), "NO RECORD BESIDE IT") != NULL);
    check("DELETE: a capture goes with its record", strstr(psk_xo_delete_text(&f, b, sizeof(b)), "with its session record") &&
                                                       strstr(b, "cannot be undone"));
    psk_file_of("export-20261213-110000-flow.csv", &f);
    f.bytes = 12000;
    check("an export's scope, format and size; it opens in a spreadsheet",
          strcmp(psk_xo_file_what(&f, b, sizeof(b)), "EXPORT" DOT "FLOW" DOT "CSV" DOT "12.0 KB") == 0 &&
              strcmp(psk_xo_file_title(&f), "Export") == 0 && strstr(psk_xo_file_opens(&f), "SPREADSHEET"));
    psk_file_of("export-20261213-110000-all.html", &f);
    check("a report in a web browser", strstr(psk_xo_file_opens(&f), "WEB BROWSER") != NULL);
    psk_file_of("export-20261213-110000-shown.pcapng", &f);
    check("a packet file in Wireshark or tcpdump", strstr(psk_xo_file_opens(&f), "WIRESHARK OR TCPDUMP") != NULL);
    check("DELETE: an export alone", strstr(psk_xo_delete_text(&f, b, sizeof(b)), "the capture it was made from stays") &&
                                         !strstr(b, "record"));
    check("it leaves only by SSH or the card, and nothing is sent",
          strstr(psk_xo_file_leaves(), "ONLY BY SSH OR THE CARD") && strstr(psk_xo_file_leaves(), "NOTHING IS SENT"));
    check("OPEN's notes", psk_xo_file_open_note(PSK_XO_OPEN_CAN)[0] == '\0' &&
                              strstr(psk_xo_file_open_note(PSK_XO_OPEN_IS_OPEN), "OPEN NOW") &&
                              strstr(psk_xo_file_open_note(PSK_XO_OPEN_BUSY), "NEW CAPTURE OR DISCARD"));
}

/* ---- the filter's words -------------------------------------------------------------------------- */

static void test_filter_words(void)
{
    char b[400];
    char terms[PSK_XO_TERMS][PSK_XO_TERM];
    char keys[3][32];
    char vals[3][PSK_XO_LINE];
    unsigned n;

    check("the bar: the chips, then the expression",
          strcmp(psk_xo_list_words("ALL PROTOCOLS", "", b, sizeof(b)), "ALL PROTOCOLS") == 0 &&
              strcmp(psk_xo_list_words("ALL PROTOCOLS", "tcp and port 53", b, sizeof(b)), "tcp and port 53") == 0 &&
              strcmp(psk_xo_list_words("PINNED", "tcp", b, sizeof(b)), "PINNED" DOT "tcp") == 0);
    check("vexpr.bad: why, at which character, and what is there",
          strcmp(psk_xo_vexpr_bad("UNKNOWN WORD", 4, "tcp hots 1.2.3.4", b, sizeof(b)),
                 "UNKNOWN WORD AT CHARACTER 5" DOT "hots") == 0 &&
              strcmp(psk_xo_vexpr_bad("EXPECTED A TERM", 7, "tcp and", b, sizeof(b)), "EXPECTED A TERM AT THE END") == 0);
    check("vexpr.ok: what PACKETS shows", strcmp(psk_xo_vexpr_ok("tcp", b, sizeof(b)), "SHOWN IN PACKETS AS tcp") == 0 &&
                                              strstr(psk_xo_vexpr_ok("-", b, sizeof(b)), "NO EXPRESSION") != NULL);
    check("a term appended with and", strcmp(psk_xo_append("tcp ", "port 53", b, sizeof(b)), "tcp and port 53") == 0 &&
                                          strcmp(psk_xo_append("", "port 53", b, sizeof(b)), "port 53") == 0);
    check("the help names the words", strstr(psk_xo_expr_help(), "portrange") && strstr(psk_xo_expr_help(), "finding"));

    psk_model_init(&M);
    M.have_pkt = true;
    snprintf(M.pkt.head.word, sizeof(M.pkt.head.word), "DNS");
    M.pkt.head.signal = PPC_SIG_DNS_FAIL;
    snprintf(M.pkt.src.filter, sizeof(M.pkt.src.filter), "host:192.0.2.10");
    snprintf(M.pkt.dst.filter, sizeof(M.pkt.dst.filter), "host:02:00:5e:10:00:fe");
    M.pkt.nfields = 3;
    snprintf(M.pkt.field[0].name, sizeof(M.pkt.field[0].name), "VLAN");
    snprintf(M.pkt.field[0].text, sizeof(M.pkt.field[0].text), "ID 20 \xc2\xb7 PRIORITY 0");
    snprintf(M.pkt.field[1].filter, sizeof(M.pkt.field[1].filter), "port:53");
    snprintf(M.pkt.field[2].filter, sizeof(M.pkt.field[2].filter), "port:53");
    n = psk_xo_terms(&M, 9, terms, PSK_XO_TERMS);
    check("quick terms from INSPECT's packet and its flow, each once",
          n == 7 && strcmp(terms[0], "host 192.0.2.10") == 0 && strcmp(terms[1], "mac 02:00:5e:10:00:fe") == 0 &&
              strcmp(terms[2], "vlan 20") == 0 && strcmp(terms[3], "port 53") == 0 && strcmp(terms[4], "dns") == 0 &&
              strcmp(terms[5], "finding") == 0 && strcmp(terms[6], "flow 9") == 0);
    M.pkt.nfields = 0;
    M.pkt.head.signal = 0;
    M.pkt.src.filter[0] = M.pkt.dst.filter[0] = '\0';
    snprintf(M.pkt.head.word, sizeof(M.pkt.head.word), "NDP");
    n = psk_xo_terms(&M, 0, terms, PSK_XO_TERMS);
    check("an ICMPv6 message's word is icmp6", n == 1 && strcmp(terms[0], "icmp6") == 0);
    M.have_pkt = false;
    check("no packet, no flow: none", psk_xo_terms(&M, 0, terms, PSK_XO_TERMS) == 0);
    n = psk_xo_filters("EVERYTHING", false, false, "tcp", keys, vals, 3);
    check("the three filters told apart",
          n == 3 && strcmp(keys[0], "CAPTURE FILTER") == 0 && strstr(vals[0], "EVERYTHING") && strstr(vals[0], "AT START") &&
              strcmp(keys[1], "DISPLAY FILTER") == 0 && strstr(vals[1], "tcp" DOT "WHAT PACKETS SHOWS") &&
              strstr(vals[2], "USES THE DISPLAY FILTER"));
    psk_xo_filters("EVERYTHING", true, false, "", keys, vals, 3);
    check("AIR has no capture filter", strstr(vals[0], "NONE FOR AIR") != NULL);
    psk_xo_filters("EVERYTHING", false, true, "", keys, vals, 3);
    check("a reopened capture's was chosen when it was made", strstr(vals[0], "WHEN IT WAS CAPTURED") != NULL);
}

int main(void)
{
    test_model();
    test_scopes();
    test_sheet();
    test_folder();
    test_files_words();
    test_filter_words();
    check("no verdict word in EVIDENCE OUT's words", verdicts == 0);
    printf("psk_xout_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
