/*
 * PacketShark's line protocol (core/pocketpcap/ppc_proto.h).
 *
 * What is checked: every command the app sends parses back to what was
 * meant; commands typed by hand with spaces parse too; every event the
 * helper sends parses back field for field; bad arguments, wrong field
 * counts, over-long lines, interface names that could be paths and numbers
 * out of range are refused (BAD), unknown words are ignored (NONE); free
 * text loses its tabs and newlines; a full stats line and a row with the
 * longest fields stay within PPC_LINE_MAX; the capture-filter presets.
 * PORT (protocol 11): every port line round-trips field for field, at its
 * widest within PPC_LINE_MAX; addresses, bridge ids, lists and ranges are
 * refused when damaged, at both ends; words after a port line's fields are
 * ignored. FLOW (protocol 12): every flow line and command round-trips field
 * for field, at its widest within PPC_LINE_MAX; a line or command with one
 * field more or less, an address of another family, a count its figures do
 * not match or a number out of range is refused, at both ends. EVIDENCE OUT
 * (protocol 13): vexpr, xcount and export carry their expression as the
 * rest of the line (spaces kept, a tab or control byte refused, more words
 * than a line has fields); vexpr.ok, vexpr.bad, xcount and export.* round-
 * trip and are refused when damaged; export names and the scope, format and
 * table words.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;
static int checks;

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

static void test_commands(void)
{
    char line[PPC_LINE_MAX];
    struct ppc_cmd c;

    check("start formats", ppc_cmd_format_start(line, sizeof(line), "eth0", PPC_KEEP_HEADERS, 0,
                                                PPC_CFILTER_NAMES, 900) > 0 &&
                               strcmp(line, "start\teth0\theaders\t0\tnames\t900") == 0);
    check("and parses back", ppc_cmd_parse(line, &c) == PPC_CMD_START && strcmp(c.iface, "eth0") == 0 &&
                                 c.keep == PPC_KEEP_HEADERS && c.promisc == 0 && c.cfilter == PPC_CFILTER_NAMES &&
                                 c.limit_s == 900);
    check("typed by hand with spaces", ppc_cmd_parse("  start eth0 full 1 all 0  \n", &c) == PPC_CMD_START &&
                                           c.keep == PPC_KEEP_FULL && c.promisc == 1 && c.limit_s == 0);
    check("an interface that is a path is refused at both ends",
          ppc_cmd_format_start(line, sizeof(line), "../x", PPC_KEEP_HEADERS, 0, 0, 0) < 0 &&
              ppc_cmd_parse("start ../x headers 0 all 0", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("start abcdefghijklmnop headers 0 all 0", &c) == PPC_CMD_BAD);
    check("a bad keep, promisc, filter or limit is refused",
          ppc_cmd_parse("start eth0 most 0 all 0", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("start eth0 headers 2 all 0", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("start eth0 headers 0 bpf 0", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("start eth0 headers 0 all -1", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("start eth0 headers 0 all 99999999999", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("start eth0 headers 0 all", &c) == PPC_CMD_BAD);
    check("hold", ppc_cmd_format_hold(line, sizeof(line), 1) > 0 && ppc_cmd_parse(line, &c) == PPC_CMD_HOLD &&
                      c.on == 1 && ppc_cmd_parse("hold 0", &c) == PPC_CMD_HOLD && c.on == 0 &&
                      ppc_cmd_parse("hold 2", &c) == PPC_CMD_BAD && ppc_cmd_parse("hold", &c) == PPC_CMD_BAD);
    check("stop, discard, stats, quit", ppc_cmd_parse("stop", &c) == PPC_CMD_STOP &&
                                            ppc_cmd_parse("discard\n", &c) == PPC_CMD_DISCARD &&
                                            ppc_cmd_parse("stats", &c) == PPC_CMD_STATS &&
                                            ppc_cmd_parse("quit", &c) == PPC_CMD_QUIT &&
                                            ppc_cmd_parse("stop now", &c) == PPC_CMD_BAD);
    check("window by seq", ppc_cmd_format_window(line, sizeof(line), 7, 1234, 5, 6) > 0 &&
                               ppc_cmd_parse(line, &c) == PPC_CMD_WINDOW && c.req == 7 && !c.tail &&
                               c.seq == 1234 && c.before == 5 && c.after == 6);
    check("window at the tail", ppc_cmd_format_window(line, sizeof(line), 8, 0, 20, 0) > 0 &&
                                    ppc_cmd_parse(line, &c) == PPC_CMD_WINDOW && c.tail && c.before == 20);
    check("window with a bad anchor", ppc_cmd_parse("window 1 seq:0 1 1", &c) == PPC_CMD_BAD &&
                                          ppc_cmd_parse("window 1 middle 1 1", &c) == PPC_CMD_BAD);
    check("an unknown word is ignored, an empty line too",
          ppc_cmd_parse("filter 1 255", &c) == PPC_CMD_NONE && ppc_cmd_parse("", &c) == PPC_CMD_NONE &&
              ppc_cmd_parse("   \n", &c) == PPC_CMD_NONE);
    {
        char longline[PPC_LINE_MAX + 50];

        memset(longline, 'a', sizeof(longline) - 1);
        longline[sizeof(longline) - 1] = '\0';
        check("an over-long line is refused", ppc_cmd_parse(longline, &c) == PPC_CMD_BAD);
    }
}

static void test_events(void)
{
    char line[PPC_LINE_MAX];
    struct ppc_evt e;
    struct ppc_counters c;
    struct ppc_evt_row row;
    uint32_t bins[PPC_CLASS_COUNT] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    int i;
    int ok = 1;

    check("hello", ppc_evt_format_hello(line, sizeof(line), "0.4.0", "pcap") > 0 &&
                       ppc_evt_parse(line, &e) == PPC_EVT_HELLO && e.u.hello.proto == PPC_PROTO_VERSION &&
                       strcmp(e.u.hello.version, "0.4.0") == 0 && strcmp(e.u.hello.backend, "pcap") == 0);
    check("state", ppc_evt_format_state(line, sizeof(line), PPC_STATE_STOPPED, PPC_REASON_LINK, "eth0", 100, 1) > 0 &&
                       ppc_evt_parse(line, &e) == PPC_EVT_STATE && e.u.state.state == PPC_STATE_STOPPED &&
                       e.u.state.reason == PPC_REASON_LINK && strcmp(e.u.state.iface, "eth0") == 0 &&
                       e.u.state.speed == 100 && e.u.state.clock_set == 1);
    check("state without an interface", ppc_evt_format_state(line, sizeof(line), PPC_STATE_IDLE, PPC_REASON_NONE,
                                                             NULL, 0, 0) > 0 &&
                                            ppc_evt_parse(line, &e) == PPC_EVT_STATE && e.u.state.iface[0] == 0);
    memset(&c, 0, sizeof(c));
    c.elapsed_ms = 123456;
    c.seen = 18446744073709551615ull;
    c.stored = 2;
    c.held = 3;
    c.kdrop = 4;
    c.ifdrop = 5;
    c.shed = 6;
    c.bytes = 7;
    c.pps = 8;
    c.bps = 9;
    c.first_seq = 10;
    c.last_seq = 4294967295u;
    c.match = 12;
    c.fill_permille = 1000;
    c.ui_skipped = 14;
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        c.cls[i] = 18446744073709551615ull - (uint64_t)i;
    }
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        c.sig[i] = 4294967295u;
    }
    check("the largest stats line fits", ppc_evt_format_stats(line, sizeof(line), &c) > 0 && strlen(line) < PPC_LINE_MAX);
    check("and parses back field for field", ppc_evt_parse(line, &e) == PPC_EVT_STATS &&
                                                 memcmp(&e.u.stats, &c, sizeof(c)) == 0);
    check("bin", ppc_evt_format_bin(line, sizeof(line), 42, bins, 9) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_BIN &&
                     e.u.bin.second == 42 && e.u.bin.cls[7] == 8 && e.u.bin.held == 9);
    check("rows.begin and rows.end",
          ppc_evt_format_rows_begin(line, sizeof(line), 3, 0, 5, 100, 6, 105) > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_ROWS_BEGIN && e.u.rows.req == 3 && e.u.rows.first_rank == 5 &&
              e.u.rows.last_seq == 105 && ppc_evt_format_rows_end(line, sizeof(line), 3) > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_ROWS_END && e.u.rows.req == 3);
    memset(&row, 0, sizeof(row));
    row.seq = 4294967295u;
    row.rel_us = 18446744073709551615ull;
    row.gap_us = 1;
    snprintf(row.dir, sizeof(row.dir), "bcast");
    row.cls = 7;
    snprintf(row.word, sizeof(row.word), "DHCPv6");
    row.len = 65535;
    row.signal = 65535;
    memset(row.src, 'f', sizeof(row.src) - 1);
    memset(row.dst, 'e', sizeof(row.dst) - 1);
    memset(row.info, 'i', sizeof(row.info) - 1);
    check("the longest row fits", ppc_evt_format_row(line, sizeof(line), &row) > 0 && strlen(line) < PPC_LINE_MAX);
    check("and parses back", ppc_evt_parse(line, &e) == PPC_EVT_ROW && memcmp(&e.u.row, &row, sizeof(row)) == 0);
    snprintf(row.info, sizeof(row.info), "a\tb\nc");
    check("tabs and newlines in text are made harmless", ppc_evt_format_row(line, sizeof(line), &row) > 0 &&
                                                             ppc_evt_parse(line, &e) == PPC_EVT_ROW &&
                                                             strcmp(e.u.row.info, "a.b.c") == 0);
    check("error with text", ppc_evt_format_error(line, sizeof(line), "busy", "another\tcapture") > 0 &&
                                 ppc_evt_parse(line, &e) == PPC_EVT_ERROR && strcmp(e.u.error.code, "busy") == 0 &&
                                 strcmp(e.u.error.text, "another.capture") == 0);
    check("note, bye", ppc_evt_format_note(line, sizeof(line), "caps", "dropped bnd=empty") > 0 &&
                           ppc_evt_parse(line, &e) == PPC_EVT_NOTE && strcmp(e.u.note.value, "dropped bnd=empty") == 0 &&
                           ppc_evt_format_bye(line, sizeof(line)) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_BYE);
    {
        static const char *const bad[] = {
            "hello\t1\t0.4.0",                       /* a field short */
            "state\tflying\tnone\t-\t0\t0",          /* unknown state */
            "state\tidle\tnone\t../x\t0\t0",         /* not an interface */
            "state\tidle\tnone\t-\t0\t2",            /* clock_set not 0/1 */
            "stats\t1\t2",                           /* far too short */
            "bin\t1\t2\t3",                          /* too short */
            "row\t1\t2\t3\tin\t9\tTCP\t60\t0\ta\tb\tc", /* class 9 */
            "row\t-1\t2\t3\tin\t0\tTCP\t60\t0\ta\tb\tc",
            "rows.begin\t1\t2\t3",
            "bye\tnow",
            "error\tonly-code",
        };
        unsigned k;

        for (k = 0; k < sizeof(bad) / sizeof(bad[0]); k++) {
            if (ppc_evt_parse(bad[k], &e) != PPC_EVT_BAD) {
                ok = 0;
                printf("     accepted: %s\n", bad[k]);
            }
        }
        check("damaged lines are refused", ok);
    }
    check("an unknown event is ignored", ppc_evt_parse("graph\t1\t2", &e) == PPC_EVT_NONE &&
                                             ppc_evt_parse("", &e) == PPC_EVT_NONE);
    check("a buffer too small is refused, not overrun", ppc_evt_format_hello(line, 8, "0.4.0", "pcap") == -1 &&
                                                            line[0] == '\0');
}

static void test_presets(void)
{
    char buf[160];

    check("EVERYTHING is no filter", ppc_cfilter_expr(PPC_CFILTER_ALL, NULL, buf, sizeof(buf))[0] == '\0');
    check("NOT MY SSH names the address when there is one",
          strcmp(ppc_cfilter_expr(PPC_CFILTER_NOSELF, "02:00:00:00:00:01", buf, sizeof(buf)),
                 "not (tcp port 22 and ether host 02:00:00:00:00:01)") == 0);
    check("and the port alone when there is none",
          strcmp(ppc_cfilter_expr(PPC_CFILTER_NOSELF, NULL, buf, sizeof(buf)), "not tcp port 22") == 0);
    check("ids round trip", ppc_cfilter_parse(ppc_cfilter_id(PPC_CFILTER_IP)) == PPC_CFILTER_IP &&
                                ppc_cfilter_parse("nonsense") == -1 && ppc_cfilter_parse(NULL) == -1);
    check("interface names", ppc_iface_ok("eth0") && ppc_iface_ok("wlan1") && !ppc_iface_ok("") &&
                                 !ppc_iface_ok(".") && !ppc_iface_ok("..") && !ppc_iface_ok("a/b") &&
                                 !ppc_iface_ok("a b") && !ppc_iface_ok("x\t") && !ppc_iface_ok(NULL));
}

/* M5, M6: the view, the window's anchors, inspect, pin and their events. */
static void test_list_and_inspector(void)
{
    char line[PPC_LINE_MAX];
    struct ppc_cmd c;
    struct ppc_evt e;
    struct ppc_evt_pkt p;
    struct ppc_evt_end src;
    struct ppc_evt_end dst;
    struct ppc_evt_row row;
    char marks[64];

    check("view formats and parses", ppc_cmd_format_view(line, sizeof(line), 9, 2, 0x01, "192.0.2.10", 443, 1) > 0 &&
                                         strcmp(line, "view\t9\tlen\t1\t192.0.2.10\t443\t1") == 0 &&
                                         ppc_cmd_parse(line, &c) == PPC_CMD_VIEW && c.view_id == 9 && c.sort == 2 &&
                                         c.classes == 1 && strcmp(c.host, "192.0.2.10") == 0 && c.port == 443 &&
                                         c.pinned == 1);
    check("view with no host, by hand", ppc_cmd_parse("view 1 time ff - 0 0", &c) == PPC_CMD_VIEW && c.host[0] == '\0' &&
                                            c.classes == 0xff && c.sort == 0);
    check("a view's bad words are refused at both ends",
          ppc_cmd_format_view(line, sizeof(line), 1, 3, 0xff, NULL, 0, 0) < 0 &&
              ppc_cmd_format_view(line, sizeof(line), 1, 0, 0xff, "a b", 0, 0) < 0 &&
              ppc_cmd_parse("view 1 size ff - 0 0", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("view 1 time 100 - 0 0", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("view 1 time ff host;rm 0 0", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("view 1 time ff - 70000 0", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("view 1 time ff - 0 2", &c) == PPC_CMD_BAD);
    /* Protocol 3 (M7, M8). */
    check("a view with findings formats and parses; without them it is the protocol-2 line",
          ppc_cmd_format_view_signals(line, sizeof(line), 9, 0, 0xff, NULL, 0, 0, 0x12) > 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_VIEW && c.signals == 0x12 && c.view_id == 9 &&
              ppc_cmd_format_view_signals(line, sizeof(line), 9, 0, 0xff, NULL, 0, 0, 0) > 0 &&
              strcmp(line, "view\t9\ttime\tff\t-\t0\t0") == 0 && ppc_cmd_parse(line, &c) == PPC_CMD_VIEW &&
              c.signals == 0);
    check("findings out of range are refused at both ends",
          ppc_cmd_format_view_signals(line, sizeof(line), 1, 0, 0xff, NULL, 0, 0, 0x40) < 0 &&
              ppc_cmd_parse("view 1 time ff - 0 0 40", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("view 1 time ff - 0 0 zz", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("view 1 time ff - 0 0 1 1 1 1", &c) == PPC_CMD_BAD);
    /* Protocol 4 (M11.1). */
    check("the sixth finding (no DNS reply) is a finding a view can ask for",
          ppc_cmd_parse("view 1 time ff - 0 0 20", &c) == PPC_CMD_VIEW && c.signals == 0x20 && c.diag == 0);
    check("a view of one diagnosis formats and parses, with or without findings",
          ppc_cmd_format_view_diag(line, sizeof(line), 4, 0, 0xff, NULL, 0, 0, 0, PPC_DIAG_TCP_REFUSED) > 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_VIEW && c.diag == PPC_DIAG_TCP_REFUSED && c.signals == 0 &&
              ppc_cmd_format_view_diag(line, sizeof(line), 4, 0, 0xff, NULL, 0, 0, PPC_SIG_RST, PPC_DIAG_TCP_ABORTED) > 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_VIEW && c.diag == PPC_DIAG_TCP_ABORTED && c.signals == PPC_SIG_RST &&
              ppc_cmd_format_view_diag(line, sizeof(line), 4, 0, 0xff, NULL, 0, 0, 0, 0) > 0 &&
              strcmp(line, "view\t4\ttime\tff\t-\t0\t0") == 0);
    check("a diagnosis out of range is refused at both ends",
          ppc_cmd_format_view_diag(line, sizeof(line), 4, 0, 0xff, NULL, 0, 0, 0, PPC_DIAG_COUNT) < 0 &&
              ppc_cmd_parse("view 1 time ff - 0 0 0 99", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("view 1 time ff - 0 0 0 x", &c) == PPC_CMD_BAD);
    {
        struct ppc_diag d;
        uint32_t *w = (uint32_t *)(void *)&d;
        size_t i;

        memset(&d, 0xff, sizeof(d));
        check("the largest diag line fits", ppc_evt_format_diag(line, sizeof(line), &d) > 0 &&
                                                strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_DIAG &&
                                                memcmp(&e.u.diag, &d, sizeof(d)) == 0);
        memset(&d, 0, sizeof(d));
        for (i = 0; i < sizeof(d) / 4; i++) {
            w[i] = (uint32_t)(i + 1);
        }
        check("every figure of the diag line comes back in its place",
              ppc_evt_format_diag(line, sizeof(line), &d) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_DIAG &&
                  memcmp(&e.u.diag, &d, sizeof(d)) == 0);
        check("a diag line short of a figure, or with a 32-bit figure too large, is refused",
              ppc_evt_parse("diag\t1\t2\t3", &e) == PPC_EVT_BAD &&
                  ppc_evt_parse("diag\t4294967296\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0"
                                "\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0",
                                &e) == PPC_EVT_BAD);
        check("the detail line", ppc_evt_format_detail(line, sizeof(line), 2, "CONNECTION REFUSED \xc2\xb7 SYN #4") > 0 &&
                                     ppc_evt_parse(line, &e) == PPC_EVT_DETAIL && e.u.finding.layer == 2 &&
                                     strstr(e.u.finding.text, "REFUSED \xc2\xb7 SYN #4") != NULL);
    }
    check("marks and save", ppc_cmd_format_marks(line, sizeof(line), 7, 40) > 0 &&
                                ppc_cmd_parse(line, &c) == PPC_CMD_MARKS && c.req == 7 && c.buckets == 40 &&
                                ppc_cmd_format_marks(line, sizeof(line), 7, 65) < 0 &&
                                ppc_cmd_parse("marks 7 0", &c) == PPC_CMD_BAD &&
                                ppc_cmd_parse("marks 7 65", &c) == PPC_CMD_BAD &&
                                ppc_cmd_parse("save", &c) == PPC_CMD_SAVE &&
                                ppc_cmd_parse("save /etc/passwd", &c) == PPC_CMD_BAD);
    check("the marks, finding and saved lines",
          ppc_evt_format_marks(line, sizeof(line), 7, 3, 48417, 64, 0x8000000000000001ull) > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_MARKS && e.u.marks.req == 7 && e.u.marks.view_id == 3 &&
              e.u.marks.match == 48417 && e.u.marks.buckets == 64 && e.u.marks.mask == 0x8000000000000001ull &&
              ppc_evt_format_finding(line, sizeof(line), 3, "RETRANSMISSION OF #48195 \xc2\xb7 187.6 MS EARLIER") > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_FINDING && e.u.finding.layer == 3 &&
              strstr(e.u.finding.text, "#48195 \xc2\xb7 187.6") != NULL &&
              ppc_evt_format_saved(line, sizeof(line), PPC_SAVE_DONE, 48417, 48417, 3300000, "capture-20261116-101500.pcap") > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_SAVED && e.u.saved.phase == PPC_SAVE_DONE && e.u.saved.packets == 48417 &&
              e.u.saved.bytes == 3300000 && strcmp(e.u.saved.name, "capture-20261116-101500.pcap") == 0 &&
              ppc_evt_parse("saved\tgone\t1\t1\t1\tx", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("marks\t1\t1\t1\t65\t0", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("marks\t1\t1\t1\t64\t11112222333344445", &e) == PPC_EVT_BAD);
    check("only a name the helper makes is a saved capture's",
          ppc_save_name_ok("capture-20261116-101500.pcap") && ppc_save_name_ok("capture-0001.pcap") &&
              ppc_save_name_ok("capture-20261116-101500-2.pcap") && !ppc_save_name_ok("capture-.pcap") &&
              !ppc_save_name_ok("../capture-0001.pcap") && !ppc_save_name_ok("capture-0001.pcap.part") &&
              !ppc_save_name_ok("capture-00/01.pcap") && !ppc_save_name_ok("capture-0001.PCAP") &&
              !ppc_save_name_ok(".capture-0001.pcap") && !ppc_save_name_ok("") && !ppc_save_name_ok(NULL));
    /* EVIDENCE OUT (protocol 13): SAVE writes pcapng by default, classic pcap when asked */
    check("save [pcapng|pcap]: the bare word and pcapng write pcapng, pcap classic, another word is refused",
          ppc_cmd_parse("save", &c) == PPC_CMD_SAVE && c.save_format == PPC_XF_PCAPNG &&
              ppc_cmd_parse("save pcapng", &c) == PPC_CMD_SAVE && c.save_format == PPC_XF_PCAPNG &&
              ppc_cmd_parse("save\tpcap", &c) == PPC_CMD_SAVE && c.save_format == PPC_XF_PCAP &&
              ppc_cmd_parse("save csv", &c) == PPC_CMD_BAD && ppc_cmd_parse("save PCAPNG", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("save pcap pcap", &c) == PPC_CMD_BAD && ppc_cmd_parse("save pcapng x", &c) == PPC_CMD_BAD);
    check("save's format line: pcapng and pcap, nothing else, and it parses back",
          ppc_cmd_format_save_format(line, sizeof(line), PPC_XF_PCAPNG) > 0 && strcmp(line, "save\tpcapng") == 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_SAVE && c.save_format == PPC_XF_PCAPNG &&
              ppc_cmd_format_save_format(line, sizeof(line), PPC_XF_PCAP) > 0 && strcmp(line, "save\tpcap") == 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_SAVE && c.save_format == PPC_XF_PCAP &&
              ppc_cmd_format_save_format(line, sizeof(line), PPC_XF_CSV) < 0 &&
              ppc_cmd_format_save_format(line, sizeof(line), PPC_XF_REPORT) < 0 &&
              ppc_cmd_format_save_format(line, sizeof(line), 99) < 0);
    check("a saved capture's name may end .pcapng or .pcap, and nothing like them",
          ppc_save_name_ok("capture-20261215-153000.pcapng") && ppc_save_name_ok("capture-20261215-153000-2.pcapng") &&
              ppc_save_name_ok("capture-0001.pcapng") && !ppc_save_name_ok("capture-.pcapng") &&
              !ppc_save_name_ok("capture-0001.pcapng.part") && !ppc_save_name_ok("capture-0001.PCAPNG") &&
              !ppc_save_name_ok("capture-0001.pcapn") && !ppc_save_name_ok("capture-0001.pcapngx") &&
              !ppc_save_name_ok("capture-0001.ng") && !ppc_save_name_ok("capture-0001pcapng") &&
              !ppc_save_name_ok("../capture-0001.pcapng") && !ppc_save_name_ok("capture-0001.json") &&
              ppc_cmd_parse("reopen capture-20261215-153000.pcapng", &c) == PPC_CMD_REOPEN &&
              strcmp(c.name, "capture-20261215-153000.pcapng") == 0);
    {
        char rn[PPC_SAVE_NAME];
        char tiny[12];

        check("a capture's record: .json for .pcapng or .pcap, the same stem; refused for another name or no room",
              ppc_record_name_of("capture-20261215-153000.pcapng", rn, sizeof(rn)) == 0 &&
                  strcmp(rn, "capture-20261215-153000.json") == 0 &&
                  ppc_record_name_of("capture-20261215-153000-2.pcap", rn, sizeof(rn)) == 0 &&
                  strcmp(rn, "capture-20261215-153000-2.json") == 0 && ppc_record_name_ok(rn) &&
                  ppc_record_name_of("capture-0001.pcapng", rn, sizeof(rn)) == 0 && strcmp(rn, "capture-0001.json") == 0 &&
                  ppc_record_name_of("capture-0001.json", rn, sizeof(rn)) == -1 && rn[0] == '\0' &&
                  ppc_record_name_of("capture-0001.pcapng", tiny, sizeof(tiny)) == -1 &&
                  ppc_record_name_of("capture-0001.pcapng", rn, 0) == -1);
    }
    /* protocol 9 (R1.0): the session record's outcome */
    check("the record line: written, with its size and name; or not, with why",
          ppc_evt_format_record(line, sizeof(line), 1, 17163, "capture-20261116-101500.json") > 0 &&
              strcmp(line, "record\tdone\t17163\tcapture-20261116-101500.json\n") == 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_RECORD && e.u.saved.phase == PPC_SAVE_DONE &&
              e.u.saved.bytes == 17163 && strcmp(e.u.saved.name, "capture-20261116-101500.json") == 0 &&
              ppc_evt_format_record(line, sizeof(line), 0, 0, "nospace") > 0 &&
              strcmp(line, "record\tfail\t0\tnospace\n") == 0 && ppc_evt_parse(line, &e) == PPC_EVT_RECORD &&
              e.u.saved.phase == PPC_SAVE_FAIL && strcmp(e.u.saved.name, "nospace") == 0);
    check("a record line that does not parse is refused",
          ppc_evt_parse("record\tdone\t1", &e) == PPC_EVT_BAD && ppc_evt_parse("record\tkept\t1\tx", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("record\tdone\t-1\tx", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("record\tdone\t1\tx\ty", &e) == PPC_EVT_BAD);
    check("a capture's record is its name with .json, and only of a name the helper makes",
          ppc_record_name_ok("capture-20261116-101500.json") && !ppc_record_name_ok("capture-20261116-101500.pcap") &&
              !ppc_record_name_ok("../capture-1.json") && !ppc_record_name_ok(".capture-1.json.part") &&
              !ppc_record_name_ok("capture-1.JSON") && !ppc_record_name_ok(""));
    {
        char dir[64];

        setenv("POCKETOS_CAPTURES_DIR", "/tmp/captures", 1);
        check("a captures folder under /tmp is refused", ppc_captures_dir(dir, sizeof(dir)) == NULL);
        setenv("POCKETOS_CAPTURES_DIR", "relative/captures", 1);
        check("and one that is not absolute", ppc_captures_dir(dir, sizeof(dir)) == NULL);
        unsetenv("POCKETOS_CAPTURES_DIR");
        setenv("HOME", "/root", 1);
        check("the unit's folder is /root/Captures", ppc_captures_dir(dir, sizeof(dir)) != NULL &&
                                                         strcmp(dir, "/root/Captures") == 0);
    }
    check("window at a rank and at a time",
          ppc_cmd_format_window_at(line, sizeof(line), 3, PPC_ANCHOR_RANK, 40, 15, 29) > 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_WINDOW && c.anchor == PPC_ANCHOR_RANK && c.at == 40 &&
              ppc_cmd_format_window_at(line, sizeof(line), 4, PPC_ANCHOR_US, 4000000000ull, 0, 29) > 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_WINDOW && c.anchor == PPC_ANCHOR_US && c.at == 4000000000ull &&
              ppc_cmd_format_window_at(line, sizeof(line), 5, PPC_ANCHOR_SEQ, 0, 1, 1) < 0);
    check("the tail and a seq say their anchor too", ppc_cmd_parse("window 1 tail 3 0", &c) == PPC_CMD_WINDOW &&
                                                         c.anchor == PPC_ANCHOR_TAIL &&
                                                         ppc_cmd_parse("window 1 seq:9 3 0", &c) == PPC_CMD_WINDOW &&
                                                         c.anchor == PPC_ANCHOR_SEQ && c.seq == 9);
    check("inspect and its steps", ppc_cmd_format_inspect(line, sizeof(line), 6, 48196, -1) > 0 &&
                                       ppc_cmd_parse(line, &c) == PPC_CMD_INSPECT && c.req == 6 && c.seq == 48196 &&
                                       c.step == -1 && ppc_cmd_parse("inspect 1 5 2", &c) == PPC_CMD_BAD &&
                                       ppc_cmd_parse("inspect 1 0 0", &c) == PPC_CMD_BAD);
    check("pin", ppc_cmd_format_pin(line, sizeof(line), 5, 1) > 0 && ppc_cmd_parse(line, &c) == PPC_CMD_PIN &&
                     c.seq == 5 && c.on == 1 && ppc_cmd_parse("pin 5 2", &c) == PPC_CMD_BAD);

    memset(&row, 0, sizeof(row));
    row.seq = 3;
    snprintf(row.dir, sizeof(row.dir), "in");
    snprintf(row.word, sizeof(row.word), "TCP");
    row.flags = PPC_ROWF_PINNED | PPC_ROWF_GONE;
    check("a row carries its flags", ppc_evt_format_row(line, sizeof(line), &row) > 0 &&
                                         ppc_evt_parse(line, &e) == PPC_EVT_ROW && e.u.row.flags == 3);
    check("a row of protocol 1 (no flags) still parses",
          ppc_evt_parse("row\t1\t0\t0\tin\t0\tTCP\t60\t0\ta\tb\tc", &e) == PPC_EVT_ROW && e.u.row.flags == 0);
    check("rows.begin with its anchor, and without",
          ppc_evt_format_rows_begin_at(line, sizeof(line), 2, 7, 10, 500, 1, 600, 14) > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_ROWS_BEGIN && e.u.rows.anchor_rank == 14 &&
              e.u.rows.filter_id == 7 && ppc_evt_parse("rows.begin\t2\t7\t10\t500\t1\t600", &e) == PPC_EVT_ROWS_BEGIN &&
              e.u.rows.anchor_rank == 10);

    memset(&p, 0, sizeof(p));
    p.req = 4;
    p.seq = 48196;
    p.rank = 12;
    p.match = 900;
    p.rel_us = 252318430;
    p.gap_us = 187554;
    snprintf(p.dir, sizeof(p.dir), "in");
    p.cls = PPC_CLASS_TCP;
    snprintf(p.word, sizeof(p.word), "TCP");
    p.wire_len = 1514;
    p.stored = 66;
    p.flags = PPC_ROWF_PINNED;
    check("pkt.begin round-trips", ppc_evt_format_pkt_begin(line, sizeof(line), &p) > 0 &&
                                       ppc_evt_parse(line, &e) == PPC_EVT_PKT_BEGIN && e.u.pkt.seq == 48196 &&
                                       e.u.pkt.rank == 12 && e.u.pkt.match == 900 && e.u.pkt.rel_us == 252318430 &&
                                       e.u.pkt.stored == 66 && e.u.pkt.flags == PPC_ROWF_PINNED &&
                                       strcmp(e.u.pkt.word, "TCP") == 0);
    memset(&src, 0, sizeof(src));
    memset(&dst, 0, sizeof(dst));
    snprintf(src.addr, sizeof(src.addr), "203.0.113.42");
    snprintf(src.sub, sizeof(src.sub), "PORT 443 \xc2\xb7 HTTPS");
    snprintf(src.filter, sizeof(src.filter), "host:203.0.113.42");
    snprintf(dst.addr, sizeof(dst.addr), "192.0.2.20");
    check("pkt.ends: the mark in a sub line survives, an empty one comes back empty",
          ppc_evt_format_pkt_ends(line, sizeof(line), &src, &dst) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PKT_ENDS &&
              strcmp(e.u.ends.src.sub, "PORT 443 \xc2\xb7 HTTPS") == 0 && e.u.ends.dst.sub[0] == '\0' &&
              e.u.ends.dst.filter[0] == '\0' && strcmp(e.u.ends.src.filter, "host:203.0.113.42") == 0);
    check("layer, with and without a class",
          ppc_evt_format_layer(line, sizeof(line), 3, PPC_CLASS_TCP, "TCP", "443 \xe2\x86\x92 51234 \xc2\xb7 ACK") > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_LAYER && e.u.layer.index == 3 && e.u.layer.cls == 0 &&
              strcmp(e.u.layer.text, "443 \xe2\x86\x92 51234 \xc2\xb7 ACK") == 0 &&
              ppc_evt_format_layer(line, sizeof(line), 0, -1, "Frame", "60 B") > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_LAYER && e.u.layer.cls == -1);
    check("field, with bytes and a filter, and without",
          ppc_evt_format_field(line, sizeof(line), 3, "SOURCE PORT", "443 https", 34, 2, "port:443") > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_FIELD && e.u.field.off == 34 && e.u.field.len == 2 &&
              strcmp(e.u.field.filter, "port:443") == 0 &&
              ppc_evt_format_field(line, sizeof(line), 0, "STORED", "66 bytes", -1, 9, NULL) > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_FIELD && e.u.field.off == -1 && e.u.field.len == 0 &&
              e.u.field.filter[0] == '\0');
    check("hex, pkt.end and pinned", ppc_evt_format_hex(line, sizeof(line), 8, "5e 10 00 01  08 00 45 00", "^.....E.") > 0 &&
                                         ppc_evt_parse(line, &e) == PPC_EVT_HEX && e.u.hex.off == 8 &&
                                         strcmp(e.u.hex.ascii, "^.....E.") == 0 &&
                                         ppc_evt_format_pkt_end(line, sizeof(line), 4) > 0 &&
                                         ppc_evt_parse(line, &e) == PPC_EVT_PKT_END && e.u.pkt.req == 4 &&
                                         ppc_evt_format_pinned(line, sizeof(line), 48196, 1, 3) > 0 &&
                                         ppc_evt_parse(line, &e) == PPC_EVT_PINNED && e.u.pinned.on == 1 &&
                                         e.u.pinned.pins == 3);
    check("damaged inspector lines are refused", ppc_evt_parse("layer\t1\t9\tX\ty", &e) == PPC_EVT_BAD &&
                                                     ppc_evt_parse("field\t1\tN\tv\t70000\t1\t-", &e) == PPC_EVT_BAD &&
                                                     ppc_evt_parse("pkt.begin\t1\t2", &e) == PPC_EVT_BAD &&
                                                     ppc_evt_parse("pinned\t1\t2\t3", &e) == PPC_EVT_BAD);
    snprintf(marks, sizeof(marks), "a\xc2\xb7" "b\xe2\x86\x92" "c\xe2\x86\t\xc3\xa9\x01");
    ppc_sanitize_marks(marks);
    check("the marks survive, a broken mark and other bytes do not",
          strcmp(marks, "a\xc2\xb7" "b\xe2\x86\x92" "c......") == 0);
    snprintf(marks, sizeof(marks), "a\xc2\xb7" "b");
    ppc_sanitize(marks);
    check("packet text keeps no mark", strcmp(marks, "a..b") == 0);
}

/* A mark's comparisons (N1.2, protocol 7). */
static void test_intel(void)
{
    char line[PPC_LINE_MAX];
    struct ppc_cmd c;
    struct ppc_evt e;
    struct ppc_evt_in_head h;
    struct ppc_evt_in_vis v;
    struct ppc_evt_in_cmp m;
    char total[4096];
    size_t len = 0;
    int k;
    unsigned i;

    check("intel: a request, a mark (0 the newest) and a pair 0|1",
          ppc_cmd_format_intel(line, sizeof(line), 5, 2, 1) > 0 && ppc_cmd_parse(line, &c) == PPC_CMD_INTEL &&
              c.req == 5 && c.mark_id == 2 && c.pair == 1 && ppc_cmd_parse("intel 6 0 0", &c) == PPC_CMD_INTEL &&
              c.mark_id == 0 && c.pair == 0);
    check("intel: a pair other than 0 or 1, or a missing word, is refused",
          ppc_cmd_parse("intel 6 0 2", &c) == PPC_CMD_BAD && ppc_cmd_parse("intel 6 0", &c) == PPC_CMD_BAD &&
              ppc_cmd_format_intel(line, sizeof(line), 1, 1, 2) < 0);
    memset(&h, 0, sizeof(h));
    h.req = 5;
    h.mark = 2;
    h.pair = 1;
    h.at_ms = 60000;
    h.now_ms = 125000;
    h.final = 1;
    k = ppc_evt_format_in_begin(line, sizeof(line), &h);
    memcpy(total + len, line, (size_t)k);
    len += (size_t)k;
    check("in.begin round trip",
          k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_IN_BEGIN && e.u.in_head.req == 5 && e.u.in_head.mark == 2 &&
              e.u.in_head.pair == 1 && e.u.in_head.at_ms == 60000 && e.u.in_head.now_ms == 125000 &&
              e.u.in_head.final == 1);
    h.mark = 0;
    check("in.begin: no mark 0 on the wire", ppc_evt_format_in_begin(line, sizeof(line), &h) < 0 &&
                                                 ppc_evt_parse("in.begin\t5\t0\t1\t60000\t125000\t1", &e) != PPC_EVT_IN_BEGIN);
    for (i = 0; i < 2; i++) {
        memset(&v, 0, sizeof(v));
        v.side = (uint8_t)i;
        v.from_ms = i ? 60000 : 0;
        v.to_ms = i ? 120000 : 60000;
        v.watched_s = 60;
        v.frames = 4321;
        v.lost_lo = 10;
        v.lost_hi = 56;
        v.loss_known = 1;
        v.own_in = 99;
        v.own_out = 101;
        k = ppc_evt_format_in_vis(line, sizeof(line), &v);
        memcpy(total + len, line, (size_t)k);
        len += (size_t)k;
    }
    check("in.vis round trip", k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_IN_VIS && e.u.in_vis.side == 1 &&
                                   e.u.in_vis.to_ms == 120000 && e.u.in_vis.lost_hi == 56 && e.u.in_vis.loss_known == 1 &&
                                   e.u.in_vis.own_out == 101);
    v.from_ms = 2;
    v.to_ms = 1;
    check("in.vis: a window that ends before it begins is refused", ppc_evt_format_in_vis(line, sizeof(line), &v) < 0);
    for (i = 0; i < PPC_IN_METRICS; i++) {
        memset(&m, 0, sizeof(m));
        m.metric = (uint8_t)i;
        m.verdict = 4;
        m.quality = 2;
        m.reason = 11;
        m.notes = 0x3f;
        m.n[0] = 4294967295u;
        m.n[1] = 4294967295u;
        m.k[0] = m.k[1] = m.stat[0] = m.stat[1] = m.und[0] = m.und[1] = 4294967295u;
        m.p_e6 = 1000000;
        m.ref[0] = 4294967295u;
        m.alive[0] = 2;
        m.ref[2] = 7;
        m.alive[2] = 0;
        k = ppc_evt_format_in_cmp(line, sizeof(line), &m);
        if (k > 0) {
            memcpy(total + len, line, (size_t)k);
            len += (size_t)k;
        }
    }
    check("in.cmp round trip at the widest figures, references with their state or a dash",
          k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_IN_CMP && e.u.in_cmp.metric == 4 && e.u.in_cmp.reason == 11 &&
              e.u.in_cmp.n[1] == 4294967295u && e.u.in_cmp.ref[0] == 4294967295u && e.u.in_cmp.alive[0] == 2 &&
              e.u.in_cmp.ref[1] == 0 && e.u.in_cmp.ref[2] == 7 && e.u.in_cmp.alive[2] == 0);
    m.metric = 5;
    check("in.cmp: a metric, verdict or reason past the engine's is refused",
          ppc_evt_format_in_cmp(line, sizeof(line), &m) < 0 &&
              ppc_evt_parse("in.cmp\t0\t6\t0\t0\t0\t1\t1\t1\t1\t1\t1\t0\t0\t1\t-\t-\t-\t-", &e) != PPC_EVT_IN_CMP &&
              ppc_evt_parse("in.cmp\t0\t1\t0\t12\t0\t1\t1\t1\t1\t1\t1\t0\t0\t1\t-\t-\t-\t-", &e) != PPC_EVT_IN_CMP &&
              ppc_evt_parse("in.cmp\t0\t1\t0\t0\t0\t1\t1\t1\t1\t1\t1\t0\t0\t1\t5:3\t-\t-\t-", &e) != PPC_EVT_IN_CMP &&
              ppc_evt_parse("in.cmp\t0\t1\t0\t0\t0\t1\t1\t1\t1\t1\t1\t0\t0\t1000001\t-\t-\t-\t-", &e) != PPC_EVT_IN_CMP);
    k = ppc_evt_format_in_end(line, sizeof(line), 5);
    memcpy(total + len, line, (size_t)k);
    len += (size_t)k;
    check("in.end round trip", k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_IN_END && e.u.ev_req == 5);
    printf("     a whole answer at its widest: %zu bytes\n", len);
    check("a whole answer, every figure at its widest, stays under 4 KiB", len < 4096);
}

/* Marks and their evidence (N1.0, protocol 6; unchanged in protocol 7). */
static void test_evidence(void)
{
    char line[PPC_LINE_MAX];
    struct ppc_cmd c;
    struct ppc_evt e;
    struct ppc_evt_mark m;
    struct ppc_evt_ev_head h;
    struct ppc_evt_ev_win w;
    struct ppc_evt_ev_obs o;
    unsigned i;
    int ok;

    check("protocol 21 (server names: names, flow, flow.detail; 802.1X brought 20)",
          PPC_PROTO_VERSION == 21);
    check("mark: the command takes nothing", ppc_cmd_format_mark(line, sizeof(line)) > 0 &&
                                                 ppc_cmd_parse(line, &c) == PPC_CMD_MARK &&
                                                 ppc_cmd_parse("mark 1", &c) == PPC_CMD_BAD);
    check("mark is not marks: the rail's command still needs its arguments",
          ppc_cmd_parse("marks", &c) == PPC_CMD_BAD && ppc_cmd_parse("marks 1 64", &c) == PPC_CMD_MARKS);
    check("evid: a request and a mark, 0 for the newest",
          ppc_cmd_format_evid(line, sizeof(line), 7, 3) > 0 && ppc_cmd_parse(line, &c) == PPC_CMD_EVID && c.req == 7 &&
              c.mark_id == 3 && ppc_cmd_parse("evid 9 0", &c) == PPC_CMD_EVID && c.mark_id == 0 &&
              ppc_cmd_parse("evid 9", &c) == PPC_CMD_BAD && ppc_cmd_parse("evid x 1", &c) == PPC_CMD_BAD);

    memset(&m, 0, sizeof(m));
    m.id = 3;
    m.first = 1;
    m.at_ms = 253117;
    m.state = PPC_STATE_HOLD;
    m.seq = 48196;
    m.wall_s = 1795000000u;
    check("mark: the line round-trips", ppc_evt_format_mark(line, sizeof(line), &m) > 0 &&
                                            ppc_evt_parse(line, &e) == PPC_EVT_MARK && e.u.mark.id == 3 &&
                                            e.u.mark.first == 1 && e.u.mark.at_ms == 253117 &&
                                            e.u.mark.state == PPC_STATE_HOLD && e.u.mark.seq == 48196 &&
                                            e.u.mark.wall_s == 1795000000u);
    m.first = 4;
    ok = ppc_evt_format_mark(line, sizeof(line), &m) < 0;
    m.first = 1;
    m.id = 0;
    check("a mark without an id, or older than the oldest held, is not put on a line",
          ok && ppc_evt_format_mark(line, sizeof(line), &m) < 0);
    check("damaged mark lines are refused", ppc_evt_parse("mark\t0\t1\t5\tcapturing\t0\t0", &e) == PPC_EVT_BAD &&
                                                ppc_evt_parse("mark\t2\t3\t5\tcapturing\t0\t0", &e) == PPC_EVT_BAD &&
                                                ppc_evt_parse("mark\t2\t1\t5\tsleeping\t0\t0", &e) == PPC_EVT_BAD &&
                                                ppc_evt_parse("mark\t2\t1\t5\tcapturing\t0", &e) == PPC_EVT_BAD);

    memset(&h, 0, sizeof(h));
    h.req = 11;
    h.id = 2;
    h.first = 1;
    h.last = 3;
    h.at_ms = 50000;
    h.state = PPC_STATE_CAPTURING;
    h.seq = 5;
    h.now_ms = 61234;
    check("ev.begin and ev.end round-trip",
          ppc_evt_format_ev_begin(line, sizeof(line), &h) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_EV_BEGIN &&
              e.u.ev_head.req == 11 && e.u.ev_head.id == 2 && e.u.ev_head.first == 1 && e.u.ev_head.last == 3 &&
              e.u.ev_head.at_ms == 50000 && e.u.ev_head.state == PPC_STATE_CAPTURING && e.u.ev_head.seq == 5 &&
              e.u.ev_head.wall_s == 0 && e.u.ev_head.now_ms == 61234 && e.u.ev_head.cfilter == PPC_CFILTER_ALL &&
              e.u.ev_head.unanalyzed == 0 && e.u.ev_head.edge == PPC_EV_EDGE_NONE && e.u.ev_head.edge_lost == 0 &&
              strstr(line, "\tall\t0\t0\t-\t-\n") && ppc_evt_format_ev_end(line, sizeof(line), 11) > 0 &&
              ppc_evt_parse(line, &e) == PPC_EVT_EV_END && e.u.ev_req == 11);
    /* What the capture could see travels with the head (PR #188 review), and
     * the losses at the mark with the readings around them (its follow-up). */
    h.cfilter = PPC_CFILTER_NAMES;
    h.unanalyzed = (uint8_t)(1u << PPC_CLASS_DHCP | 1u << PPC_CLASS_ARP);
    h.edge = PPC_EV_EDGE_COUNTED;
    h.edge_lost = 123456789012ull;
    h.edge_from_ms = 750;
    h.edge_to_ms = 3000;
    h.wall_s = 1700000000u;
    check("ev.begin carries the filter applied, the classes not analysed, and the losses at the mark between readings",
          ppc_evt_format_ev_begin(line, sizeof(line), &h) > 0 && strstr(line, "\tnames\t18\t123456789012\t750\t3000\n") &&
              ppc_evt_parse(line, &e) == PPC_EVT_EV_BEGIN && e.u.ev_head.cfilter == PPC_CFILTER_NAMES &&
              e.u.ev_head.unanalyzed == h.unanalyzed && e.u.ev_head.edge == PPC_EV_EDGE_COUNTED &&
              e.u.ev_head.edge_lost == 123456789012ull && e.u.ev_head.edge_from_ms == 750 &&
              e.u.ev_head.edge_to_ms == 3000 && e.u.ev_head.wall_s == 1700000000u);
    h.edge = PPC_EV_EDGE_UNKNOWN;
    h.edge_lost = 0;
    h.edge_to_ms = 0;
    check("and losses not known at the mark as a dash, with the last good reading before it",
          ppc_evt_format_ev_begin(line, sizeof(line), &h) > 0 && strstr(line, "\tnames\t18\t-\t750\t-\n") &&
              ppc_evt_parse(line, &e) == PPC_EVT_EV_BEGIN && e.u.ev_head.edge == PPC_EV_EDGE_UNKNOWN &&
              e.u.ev_head.edge_lost == 0 && e.u.ev_head.edge_from_ms == 750 && e.u.ev_head.edge_to_ms == 0);
    h.edge = PPC_EV_EDGE_UNKNOWN + 1u;
    ok = ppc_evt_format_ev_begin(line, sizeof(line), &h) < 0;
    h.edge = PPC_EV_EDGE_COUNTED;
    h.edge_to_ms = 750;
    check("a state of the mark's losses out of range, or readings not in order, is not put on a line",
          ok && ppc_evt_format_ev_begin(line, sizeof(line), &h) < 0);
    h.edge = PPC_EV_EDGE_NONE;
    h.edge_from_ms = 0;
    h.edge_to_ms = 0;
    h.cfilter = PPC_CFILTER_COUNT;
    ok = ppc_evt_format_ev_begin(line, sizeof(line), &h) < 0;
    h.cfilter = PPC_CFILTER_ALL;
    h.unanalyzed = 1u << PPC_CLASS_TCP;
    check("a filter out of range, or a class other than DHCP, ARP and DNS, is not put on a line",
          ok && ppc_evt_format_ev_begin(line, sizeof(line), &h) < 0);
    h.unanalyzed = 0;
    check("damaged heads are refused: the old ten and thirteen fields, an unknown filter, a mask beyond the three, a "
          "signed or empty mask, a negative loss",
          ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t0\t0", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\teverything\t0\t0\t-\t-", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t1\t0\t-\t-", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t-4\t0\t-\t-", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t\t0\t-\t-", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t1c\t-1\t750\t3000", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tnoself\t1c\t0\t-\t-", &e) == PPC_EVT_EV_BEGIN &&
              e.u.ev_head.cfilter == PPC_CFILTER_NOSELF && e.u.ev_head.unanalyzed == PPC_EV_CLASSES);
    check("damaged losses at the mark are refused: a loss without readings, readings out of order or equal, a dash "
          "without the reading before, or with one after",
          ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t0\t5\t-\t-", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t0\t5\t3000\t750", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t0\t5\t750\t750", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t0\t-\t-\t-", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t0\t-\t750\t3000", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t0\t0\t750\t-", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.begin\t1\t2\t1\t3\t0\tcapturing\t0\t0\t0\tall\t0\t0\t750\t3000", &e) == PPC_EVT_EV_BEGIN &&
              e.u.ev_head.edge == PPC_EV_EDGE_COUNTED && e.u.ev_head.edge_lost == 0);
    h.id = 4;
    check("a mark outside the held range is not put on a line, nor taken from one",
          ppc_evt_format_ev_begin(line, sizeof(line), &h) < 0 &&
              ppc_evt_parse("ev.begin\t1\t4\t1\t3\t0\tcapturing\t0\t0\t0\tall\t0\t0\t-\t-", &e) == PPC_EVT_BAD);

    memset(&w, 0, sizeof(w));
    w.side = 1;
    w.flags = PPC_EVW_OPEN;
    w.span_ms = 19000;
    w.watched_s = 20;
    w.held_s = 3;
    w.shed_s = 1;
    w.lost = 5000000000ull;
    w.kept = PPC_EV_KEEP;
    w.more = 4000000000u;
    for (i = 1; i < PPC_EV_KINDS; i++) {
        w.count[i] = 4000000000u + i;
    }
    ok = ppc_evt_format_ev_win(line, sizeof(line), &w) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_EV_WIN &&
         e.u.ev_win.side == 1 && e.u.ev_win.flags == PPC_EVW_OPEN && e.u.ev_win.span_ms == 19000 &&
         e.u.ev_win.watched_s == 20 && e.u.ev_win.held_s == 3 && e.u.ev_win.shed_s == 1 &&
         e.u.ev_win.lost == 5000000000ull && e.u.ev_win.kept == PPC_EV_KEEP && e.u.ev_win.more == 4000000000u;
    for (i = 1; i < PPC_EV_KINDS; i++) {
        ok = ok && e.u.ev_win.count[i] == 4000000000u + i;
    }
    ok = ok && e.u.ev_win.lost_near == 0 && e.u.ev_win.unknown == 0 && strstr(line, "\t0\t-\n");
    check("ev.win: every figure in its place, losses known as a dash", ok);
    /* What a window lost near its far end and since when its losses are not
     * known (the follow-up review of PR #188). */
    w.lost_near = 6000000000ull;
    w.unknown = 1;
    w.unknown_from_ms = 4294967295u;
    ok = ppc_evt_format_ev_win(line, sizeof(line), &w) > 0 && strstr(line, "\t6000000000\t4294967295\n") &&
         ppc_evt_parse(line, &e) == PPC_EVT_EV_WIN && e.u.ev_win.lost_near == 6000000000ull &&
         e.u.ev_win.unknown == 1 && e.u.ev_win.unknown_from_ms == 4294967295u;
    check("ev.win: lost near its end and not known since, the largest line fits", ok && strlen(line) < PPC_LINE_MAX);
    {
        char bad[PPC_LINE_MAX];
        char *t;

        snprintf(bad, sizeof(bad), "%s", line);
        t = strrchr(bad, '\t');
        snprintf(t, sizeof(bad) - (size_t)(t - bad), "\tsoon\n");
        ok = ppc_evt_parse(bad, &e) == PPC_EVT_BAD;
        *t = '\0';
        ok = ok && ppc_evt_parse(bad, &e) == PPC_EVT_BAD; /* the old line, without it */
        t = strrchr(bad, '\t');
        snprintf(t, sizeof(bad) - (size_t)(t - bad), "\t-\t-\n");
        check("damaged windows are refused: a time not a number, a line without the new fields, a dash for a count",
              ok && ppc_evt_parse(bad, &e) == PPC_EVT_BAD);
    }
    w.lost_near = 0;
    w.unknown = 0;
    w.unknown_from_ms = 0;
    w.span_ms = PPC_EV_WINDOW_MS + 1u;
    ok = ppc_evt_format_ev_win(line, sizeof(line), &w) < 0;
    w.span_ms = 1;
    w.kept = PPC_EV_KEEP + 1u;
    ok = ok && ppc_evt_format_ev_win(line, sizeof(line), &w) < 0;
    w.kept = 0;
    w.side = 2;
    check("a window longer than 60 s, with more rows than it keeps, or of a third side is refused",
          ok && ppc_evt_format_ev_win(line, sizeof(line), &w) < 0 &&
              ppc_evt_parse("ev.win\t0\t0\t1\t0\t0\t0\t0\t0\t0\t1\t2\t3", &e) == PPC_EVT_BAD);

    memset(&o, 0, sizeof(o));
    o.side = 0;
    o.kind = PPC_EV_DHCP_REQUEST;
    o.flags = PPC_EVF_BCAST;
    o.alive = PPC_EV_SUMMARY;
    o.t_ms = 10200;
    o.seq = 2;
    snprintf(o.mac, sizeof(o.mac), "02:00:5e:00:00:31");
    snprintf(o.ip, sizeof(o.ip), "192.0.2.57");
    snprintf(o.ip2, sizeof(o.ip2), "192.0.2.1");
    o.a = 0x5e310001u;
    check("ev.obs round-trips with its addresses",
          ppc_evt_format_ev_obs(line, sizeof(line), &o) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_EV_OBS &&
              e.u.ev_obs.side == 0 && e.u.ev_obs.kind == PPC_EV_DHCP_REQUEST && e.u.ev_obs.flags == PPC_EVF_BCAST &&
              e.u.ev_obs.alive == PPC_EV_SUMMARY && e.u.ev_obs.t_ms == 10200 && e.u.ev_obs.seq == 2 &&
              strcmp(e.u.ev_obs.mac, "02:00:5e:00:00:31") == 0 && strcmp(e.u.ev_obs.ip, "192.0.2.57") == 0 &&
              strcmp(e.u.ev_obs.ip2, "192.0.2.1") == 0 && e.u.ev_obs.a == 0x5e310001u);
    o.mac[0] = '\0';
    o.ip[0] = '\0';
    o.ip2[0] = '\0';
    o.kind = PPC_EV_DNS_ANSWER;
    o.b = 31000;
    check("and without them: a dash on the line, nothing in the fields",
          ppc_evt_format_ev_obs(line, sizeof(line), &o) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_EV_OBS &&
              e.u.ev_obs.mac[0] == '\0' && e.u.ev_obs.ip[0] == '\0' && e.u.ev_obs.ip2[0] == '\0' &&
              e.u.ev_obs.b == 31000);
    snprintf(o.ip, sizeof(o.ip), "host name");
    ok = ppc_evt_format_ev_obs(line, sizeof(line), &o) < 0;
    o.ip[0] = '\0';
    o.kind = PPC_EV_KINDS;
    ok = ok && ppc_evt_format_ev_obs(line, sizeof(line), &o) < 0;
    o.kind = PPC_EV_DNS_QUERY;
    o.seq = 0;
    check("text that is not an address, an unknown kind or no packet is never put on a line",
          ok && ppc_evt_format_ev_obs(line, sizeof(line), &o) < 0);
    check("damaged ev.obs lines are refused",
          ppc_evt_parse("ev.obs\t0\t0\t0\t1\t1\t2\t-\t-\t-\t0\t0", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.obs\t0\t99\t0\t1\t1\t2\t-\t-\t-\t0\t0", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.obs\t0\t1\t0\t1\t1\t3\t-\t-\t-\t0\t0", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.obs\t0\t1\t0\t1\t1\t2\tnot-a-mac\t-\t-\t0\t0", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.obs\t0\t1\t0\t1\t0\t2\t-\t-\t-\t0\t0", &e) == PPC_EVT_BAD &&
              ppc_evt_parse("ev.obs\t0\t1\t0\t1\t1\t2\t-\t-\t-\t0", &e) == PPC_EVT_BAD);
}

/* ---- PORT (protocol 11) --------------------------------------------------------------- */

/* A text field at its longest: n - 1 characters of c. */
static void fill(char *dst, size_t n, char c)
{
    memset(dst, c, n - 1);
    dst[n - 1] = '\0';
}

/* An address field at its longest that an address field still takes: hex
 * digits and colons up to its size. */
static void fill6(char *dst, size_t n)
{
    size_t i;

    for (i = 0; i + 1 < n; i++) {
        dst[i] = i % 5 == 4 ? ':' : 'f';
    }
    dst[n - 1] = '\0';
}

/* The line with its field i (0: the word) replaced by v. */
static const char *with_field(const char *line, int i, const char *v)
{
    static char out[2 * PPC_LINE_MAX];
    const char *p = line;
    size_t o = 0;
    int k = 0;

    for (;;) {
        const char *q = p;

        while (*q && *q != '\t' && *q != '\n') {
            q++;
        }
        if (k == i) {
            o += (size_t)snprintf(out + o, sizeof(out) - o, "%s%s", k ? "\t" : "", v);
        } else {
            o += (size_t)snprintf(out + o, sizeof(out) - o, "%s%.*s", k ? "\t" : "", (int)(q - p), p);
        }
        k++;
        if (*q != '\t') {
            break;
        }
        p = q + 1;
    }
    snprintf(out + o, sizeof(out) - o, "\n");
    return out;
}

/* The line without its last field. */
static const char *short_line(const char *line)
{
    static char out[PPC_LINE_MAX];
    char *t;

    snprintf(out, sizeof(out), "%s", line);
    t = strrchr(out, '\t');
    if (t) {
        t[0] = '\n';
        t[1] = '\0';
    }
    return out;
}

/* Words after a line's fields change nothing. */
static int same_with_more_words(const char *line)
{
    char more[PPC_LINE_MAX];
    struct ppc_evt a;
    struct ppc_evt b;
    size_t len = strlen(line);

    if (len && line[len - 1] == '\n') {
        len--;
    }
    if ((size_t)snprintf(more, sizeof(more), "%.*s\tlater\t42\n", (int)len, line) >= sizeof(more)) {
        return 0;
    }
    return ppc_evt_parse(line, &a) != PPC_EVT_BAD && ppc_evt_parse(more, &b) == a.kind &&
           memcmp(&a, &b, sizeof(a)) == 0;
}

struct damage {
    int field;          /* 0 the word; -1: the line one field short */
    const char *value;
};

/* Every damage of a good line is refused. */
static int refused(const char *good, const struct damage *d, unsigned n)
{
    struct ppc_evt e;
    unsigned i;
    int ok = 1;

    for (i = 0; i < n; i++) {
        const char *bad = d[i].field < 0 ? short_line(good) : with_field(good, d[i].field, d[i].value);

        if (ppc_evt_parse(bad, &e) != PPC_EVT_BAD) {
            ok = 0;
            printf("     accepted: %s", bad);
        }
    }
    return ok;
}

static void port_nbr_sample(struct ppc_evt_port_nbr *x)
{
    memset(x, 0, sizeof(*x));
    x->proto = PPC_L2C_LLDP;
    x->nflags = PPC_PN_PRIMARY;
    snprintf(x->mac, sizeof(x->mac), "00:00:5e:00:53:12");
    x->seq = 31;
    x->count = 4;
    x->first_us = 1000;
    x->last_us = 90001000;
    x->ttl_s = 120;
    x->chassis_sub = 4;
    snprintf(x->chassis, sizeof(x->chassis), "00:00:5e:00:53:01");
    x->port_sub = 5;
    snprintf(x->port, sizeof(x->port), "Gi1/0/14");
    snprintf(x->port_desc, sizeof(x->port_desc), "desk 3.14 east");
    snprintf(x->name, sizeof(x->name), "sw-access-12.example.net");
    snprintf(x->sys_desc, sizeof(x->sys_desc), "Example switch OS 1.0");
    x->caps = PPC_CAP_BRIDGE | PPC_CAP_ROUTER;
    x->caps_on = PPC_CAP_BRIDGE;
    snprintf(x->mgmt, sizeof(x->mgmt), "192.0.2.2");
    x->pvid = 20;
    x->voice_vlan = 30;
    x->voice_prio = 5;
    x->voice_dscp = 46;
    x->vlans_n = 2;
    x->vlan_id[0] = 20;
    snprintf(x->vlan_name[0], sizeof(x->vlan_name[0]), "DATA");
    x->vlan_id[1] = 30;
    snprintf(x->vlan_name[1], sizeof(x->vlan_name[1]), "VOICE: desks");
    x->poe = PPC_POE_ADVERTISED | PPC_POE_PSE | PPC_POE_SUPPORTED | PPC_POE_ENABLED | PPC_POE_CLASS | PPC_POE_ALLOC;
    x->poe_class = 4;
    x->poe_alloc_dw = 255;
    x->mau_type = 30;
    x->macphy = 7;
    x->max_frame = 1522;
    x->med_class = 4;
}

static void test_port(void)
{
    char line[PPC_LINE_MAX];
    char good[PPC_LINE_MAX];
    struct ppc_cmd c;
    struct ppc_evt e;
    size_t widest[13];
    size_t answer;
    int k;
    int ok;
    unsigned i;

    memset(widest, 0, sizeof(widest));

    /* the command */
    check("port: a request, formatted and by hand",
          ppc_cmd_format_port(line, sizeof(line), 5) > 0 && strcmp(line, "port\t5") == 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_PORT && c.req == 5 && ppc_cmd_parse(" port 4294967295 \n", &c) == PPC_CMD_PORT &&
              c.req == 4294967295u);
    check("port: no request, two, or not a number is refused",
          ppc_cmd_parse("port", &c) == PPC_CMD_BAD && ppc_cmd_parse("port 1 2", &c) == PPC_CMD_BAD &&
              ppc_cmd_parse("port x", &c) == PPC_CMD_BAD && ppc_cmd_parse("port -1", &c) == PPC_CMD_BAD);

    /* the totals */
    {
        struct ppc_port_totals t;
        uint32_t *w = (uint32_t *)(void *)&t;

        for (i = 0; i < PPC_PORT_FIELDS; i++) {
            w[i] = 4294967295u - i;
        }
        t.joined = PPC_PJ_ALL | PPC_PJ_TRIED;
        k = ppc_evt_format_port(line, sizeof(line), &t);
        widest[0] = (size_t)k;
        check("port: the widest totals line fits and comes back field for field",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_PORT &&
                  memcmp(&e.u.port, &t, sizeof(t)) == 0);
        for (i = 0; i < PPC_PORT_FIELDS; i++) {
            w[i] = i + 1;
        }
        t.joined = PPC_PJ_STP | PPC_PJ_LLDP | PPC_PJ_TRIED;
        ok = ppc_evt_format_port(line, sizeof(line), &t) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT &&
             memcmp(&e.u.port, &t, sizeof(t)) == 0 && strncmp(line, "port\t133\t2\t3\t", 13) == 0;
        check("port: every figure in its place, joined first", ok);
        snprintf(good, sizeof(good), "%s", line);
        {
            static const struct damage d[] = { { 1, "64" }, { 1, "256" }, { 2, "4294967296" }, { 30, "x" }, { 5, "" },
                                               { -1, NULL } };

            check("port: damaged totals are refused (a group not among the six, a figure too large or not a "
                  "number, a field short)",
                  refused(good, d, sizeof(d) / sizeof(d[0])));
        }
        check("port: words after the totals are ignored", same_with_more_words(good));
    }

    /* port.id */
    {
        struct ppc_evt_port_id id;

        memset(&id, 0, sizeof(id));
        id.src = PPC_PS_CDP;
        id.seq = 4294967295u;
        id.last_us = 18446744073709551615ull;
        id.ttl_s = 65535;
        fill(id.name, sizeof(id.name), 'n');
        fill(id.chassis, sizeof(id.chassis), 'c');
        fill(id.port, sizeof(id.port), 'p');
        fill(id.port_desc, sizeof(id.port_desc), 'd');
        id.vlan = 65535;
        id.voice_vlan = 65535;
        id.poe = 0x7f;
        id.poe_class = 255;
        id.poe_alloc_dw = 65535;
        id.nbrs = 255;
        k = ppc_evt_format_port_id(line, sizeof(line), &id);
        widest[1] = (size_t)k;
        check("port.id: the widest line fits and comes back field for field",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_PORT_ID &&
                  memcmp(&e.u.port_id, &id, sizeof(id)) == 0);
        memset(&id, 0, sizeof(id));
        check("port.id: nothing heard yet is src 0 and dashes, and comes back empty",
              ppc_evt_format_port_id(line, sizeof(line), &id) > 0 &&
                  strcmp(line, "port.id\t0\t0\t0\t0\t-\t-\t-\t-\t0\t0\t0\t0\t0\t0\n") == 0 &&
                  ppc_evt_parse(line, &e) == PPC_EVT_PORT_ID && memcmp(&e.u.port_id, &id, sizeof(id)) == 0);
        id.src = PPC_PS_LLDP;
        snprintf(id.name, sizeof(id.name), "sw-access-12\texample\n");
        snprintf(id.port, sizeof(id.port), "Gi1/0/14");
        snprintf(id.port_desc, sizeof(id.port_desc), "desk \xc3\xa9 3.14");
        id.vlan = 20;
        id.voice_vlan = 30;
        id.poe = PPC_POE_ADVERTISED | PPC_POE_CLASS | PPC_POE_ALLOC;
        id.poe_class = 4;
        id.poe_alloc_dw = 255;
        id.nbrs = 2;
        k = ppc_evt_format_port_id(line, sizeof(line), &id);
        snprintf(good, sizeof(good), "%s", line);
        check("port.id: a tab, a newline or a byte that is not ASCII in a frame's text becomes a dot",
              k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_ID &&
                  strcmp(e.u.port_id.name, "sw-access-12.example.") == 0 &&
                  strcmp(e.u.port_id.port_desc, "desk .. 3.14") == 0 && strcmp(e.u.port_id.port, "Gi1/0/14") == 0 &&
                  e.u.port_id.vlan == 20 && e.u.port_id.voice_vlan == 30 && e.u.port_id.poe_alloc_dw == 255);
        id.src = 3;
        ok = ppc_evt_format_port_id(line, sizeof(line), &id) < 0;
        id.src = PPC_PS_LLDP;
        id.poe = 0x80;
        check("port.id: a source other than none, LLDP or CDP, or power flags not defined, is not put on a line",
              ok && ppc_evt_format_port_id(line, sizeof(line), &id) < 0);
        {
            char longtext[PPC_L2C_NAME + 1];
            struct damage d[] = { { 1, "3" }, { 4, "65536" }, { 9, "-1" }, { 11, "128" }, { 14, "256" },
                                         { 5, NULL }, { -1, NULL } };

            fill(longtext, sizeof(longtext), 'x');
            d[5].value = longtext;
            check("port.id: damaged lines are refused (a source past CDP, figures too wide, a name longer than its "
                  "field, a field short)",
                  refused(good, d, sizeof(d) / sizeof(d[0])));
        }
        check("port.id: words after its fields are ignored", same_with_more_words(good));
    }

    /* port.begin and port.end */
    {
        struct ppc_evt_port_head h;

        memset(&h, 0, sizeof(h));
        h.req = 4294967295u;
        h.now_us = 18446744073709551615ull;
        h.listen_ms = 18446744073709551615ull;
        h.joined = PPC_PJ_ALL | PPC_PJ_TRIED;
        h.cfilter = PPC_CFILTER_NOSELF;
        h.wired = 1;
        k = ppc_evt_format_port_begin(line, sizeof(line), &h);
        widest[2] = (size_t)k;
        check("port.begin: the widest line fits and comes back field for field, the filter by its id",
              k > 0 && strstr(line, "\t191\tnoself\t1\n") && ppc_evt_parse(line, &e) == PPC_EVT_PORT_BEGIN &&
                  memcmp(&e.u.port_head, &h, sizeof(h)) == 0);
        snprintf(good, sizeof(good), "%s", line);
        h.joined = 0x40;
        ok = ppc_evt_format_port_begin(line, sizeof(line), &h) < 0;
        h.joined = 0;
        h.cfilter = PPC_CFILTER_COUNT;
        ok = ok && ppc_evt_format_port_begin(line, sizeof(line), &h) < 0;
        h.cfilter = 0;
        h.wired = 2;
        check("port.begin: a group not among the six, an unknown filter or wired not 0|1 is not put on a line",
              ok && ppc_evt_format_port_begin(line, sizeof(line), &h) < 0);
        {
            static const struct damage d[] = { { 4, "64" }, { 4, "256" }, { 5, "everything" }, { 6, "2" },
                                               { 2, "-" }, { -1, NULL } };

            check("port.begin: damaged lines are refused", refused(good, d, sizeof(d) / sizeof(d[0])));
        }
        check("port.begin: words after its fields are ignored", same_with_more_words(good));
        k = ppc_evt_format_port_end(line, sizeof(line), 4294967295u);
        widest[12] = (size_t)k;
        check("port.end round-trips; without its request or with a word for it, it is refused",
              k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_END && e.u.port_head.req == 4294967295u &&
                  ppc_evt_parse("port.end", &e) == PPC_EVT_BAD && ppc_evt_parse("port.end\tx", &e) == PPC_EVT_BAD &&
                  same_with_more_words(line));
    }

    /* port.nbr */
    {
        struct ppc_evt_port_nbr x;

        memset(&x, 0, sizeof(x));
        x.proto = PPC_L2C_CDP;
        x.nflags = PPC_PN_PRIMARY | PPC_PN_SHUTDOWN | PPC_PN_EXPIRED | PPC_PN_CHANGED;
        snprintf(x.mac, sizeof(x.mac), "ff:ff:ff:ff:ff:ff");
        x.seq = 4294967295u;
        x.count = 4294967295u;
        x.first_us = 18446744073709551615ull;
        x.last_us = 18446744073709551615ull;
        x.ttl_s = 65535;
        x.chassis_sub = 255;
        fill(x.chassis, sizeof(x.chassis), 'c');
        x.port_sub = 255;
        fill(x.port, sizeof(x.port), 'p');
        fill(x.port_desc, sizeof(x.port_desc), 'd');
        fill(x.name, sizeof(x.name), 'n');
        fill(x.sys_desc, sizeof(x.sys_desc), 's');
        fill(x.platform, sizeof(x.platform), 'P');
        x.caps = 65535;
        x.caps_on = 65535;
        fill6(x.mgmt, sizeof(x.mgmt));
        x.pvid = 65535;
        x.voice_vlan = 65535;
        x.voice_prio = 255;
        x.voice_dscp = 255;
        x.vlans_n = PPC_L2C_VLANS;
        for (i = 0; i < PPC_L2C_VLANS; i++) {
            x.vlan_id[i] = 65535;
            fill(x.vlan_name[i], sizeof(x.vlan_name[i]), (char)('v' + i));
        }
        x.poe = 0x7f;
        x.poe_class = 255;
        x.poe_req_dw = 65535;
        x.poe_alloc_dw = 65535;
        x.mau_type = 65535;
        x.macphy = 7;
        x.duplex = 2;
        x.max_frame = 65535;
        x.med_class = 4;
        fill(x.vtp, sizeof(x.vtp), 't');
        k = ppc_evt_format_port_nbr(line, sizeof(line), &x);
        widest[3] = (size_t)k;
        printf("     port.nbr at its widest: %d bytes\n", k);
        check("port.nbr: the widest line fits and comes back field for field",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_PORT_NBR &&
                  memcmp(&e.u.port_nbr, &x, sizeof(x)) == 0);

        port_nbr_sample(&x);
        k = ppc_evt_format_port_nbr(line, sizeof(line), &x);
        snprintf(good, sizeof(good), "%s", line);
        check("port.nbr: an LLDP neighbour round-trips, its VLAN names as id:name joined by commas (a colon in a "
              "name kept)",
              k > 0 && strstr(line, "\t20:DATA,30:VOICE: desks\t") && ppc_evt_parse(line, &e) == PPC_EVT_PORT_NBR &&
                  memcmp(&e.u.port_nbr, &x, sizeof(x)) == 0);
        check("port.nbr: words after its fields are ignored", same_with_more_words(good));
        snprintf(x.vlan_name[1], sizeof(x.vlan_name[1]), "voice,data\tx");
        x.mgmt[0] = '\0';
        x.vlans_n = 2;
        check("port.nbr: a comma or a tab in a VLAN name becomes a dot; no management address is a dash",
              ppc_evt_format_port_nbr(line, sizeof(line), &x) > 0 && strstr(line, "\t20:DATA,30:voice.data.x\t") &&
                  ppc_evt_parse(line, &e) == PPC_EVT_PORT_NBR && e.u.port_nbr.vlans_n == 2 &&
                  strcmp(e.u.port_nbr.vlan_name[1], "voice.data.x") == 0 && e.u.port_nbr.mgmt[0] == '\0');
        memset(&x, 0, sizeof(x));
        x.proto = PPC_L2C_CDP;
        snprintf(x.mac, sizeof(x.mac), "00:00:5e:00:53:12");
        snprintf(x.name, sizeof(x.name), "sw-access-12");
        snprintf(x.mgmt, sizeof(x.mgmt), "2001:db8::2");
        x.pvid = 20;
        x.voice_vlan = 30;
        x.duplex = 2;
        check("port.nbr: a CDP neighbour with no VLAN names and empty texts comes back the same",
              ppc_evt_format_port_nbr(line, sizeof(line), &x) > 0 && strstr(line, "\t-\t0\t0\t0\t0\t0\t0\t2\t0\t0\t-\n") &&
                  ppc_evt_parse(line, &e) == PPC_EVT_PORT_NBR && memcmp(&e.u.port_nbr, &x, sizeof(x)) == 0);
        snprintf(x.mgmt, sizeof(x.mgmt), "02:00:5e:00:53:01");
        check("port.nbr: a management address may be a MAC",
              ppc_evt_format_port_nbr(line, sizeof(line), &x) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_NBR &&
                  strcmp(e.u.port_nbr.mgmt, "02:00:5e:00:53:01") == 0);
        {
            struct ppc_evt_port_nbr y = x;

            ok = 1;
            y.proto = 0;
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            y.proto = PPC_L2C_STP;
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            y.mac[0] = '\0';
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            snprintf(y.mac, sizeof(y.mac), "02:00:5E:00:53:01");
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            snprintf(y.mgmt, sizeof(y.mgmt), "sw-access-12");
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            y.vlans_n = PPC_L2C_VLANS + 1;
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            y.nflags = 0x10;
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            y.poe = 0x80;
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            y.duplex = 3;
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            y.med_class = 5;
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            y = x;
            y.macphy = 8;
            ok = ok && ppc_evt_format_port_nbr(line, sizeof(line), &y) < 0;
            check("port.nbr: a protocol other than LLDP or CDP, no MAC, a MAC or management address that is not "
                  "one, too many VLAN names, flags, duplex, class or MAC/PHY out of range are not put on a line",
                  ok);
        }
        {
            char longtext[PPC_L2C_DESC + 1];
            struct damage d[] = {
                { 1, "3" },         { 1, "0" },         { 2, "16" },        { 3, "-" },
                { 3, "02:00:5E:00:53:12" }, { 3, "not-a-mac" }, { 4, "-1" }, { 8, "65536" },
                { 9, "256" },       { 19, "sw access" }, { 19, "2001:db8::g" }, { 24, "20" },
                { 24, "20:a,,30:b" }, { 24, "1:a,2:b,3:c,4:d,5:e" }, { 24, "65536:x" }, { 24, "x:y" },
                { 24, "" },         { 25, "128" },      { 30, "8" },        { 31, "3" },
                { 33, "5" },        { 13, NULL },       { -1, NULL },
            };

            fill(longtext, sizeof(longtext), 'x');
            d[21].value = longtext;
            check("port.nbr: damaged lines are refused (protocol, flags, MAC, figures, management address, VLAN list, "
                  "power, MAC/PHY, duplex, class, a description longer than its field, a field short)",
                  refused(good, d, sizeof(d) / sizeof(d[0])));
        }
    }

    /* port.stp */
    {
        struct ppc_evt_port_stp x;
        uint8_t id[8] = { 0x80, 0x00, 0x00, 0x00, 0x5e, 0x00, 0x53, 0x01 };
        char bt[PPC_BRIDGE_TEXT];

        check("a bridge id as text: priority in hex, a dot, the MAC",
              strcmp(ppc_bridge_text(id, bt, sizeof(bt)), "8000.00:00:5e:00:53:01") == 0 && strlen(bt) == 22);
        memset(&x, 0, sizeof(x));
        snprintf(x.bridge, sizeof(x.bridge), "ffff.ff:ff:ff:ff:ff:ff");
        snprintf(x.root, sizeof(x.root), "ffff.ff:ff:ff:ff:ff:ff");
        snprintf(x.mac, sizeof(x.mac), "ff:ff:ff:ff:ff:ff");
        x.root_cost = 4294967295u;
        x.port_id = 65535;
        x.version = 255;
        x.bflags = 255;
        x.pvst = 1;
        x.pvst_vlan = 65535;
        x.hello_ms = 65535;
        x.max_age_ms = 65535;
        x.fwd_delay_ms = 65535;
        x.count = 4294967295u;
        x.tc = 4294967295u;
        x.seq = 4294967295u;
        x.first_us = 18446744073709551615ull;
        x.last_us = 18446744073709551615ull;
        fill(x.mst_name, sizeof(x.mst_name), 'm');
        x.mst_rev = 65535;
        k = ppc_evt_format_port_stp(line, sizeof(line), &x);
        widest[4] = (size_t)k;
        check("port.stp: the widest line fits and comes back field for field",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_PORT_STP &&
                  memcmp(&e.u.port_stp, &x, sizeof(x)) == 0);
        memset(&x, 0, sizeof(x));
        ppc_bridge_text((const uint8_t[8]){ 0x80, 0x14, 0x00, 0x00, 0x5e, 0x00, 0x53, 0x12 }, x.bridge, sizeof(x.bridge));
        ppc_bridge_text(id, x.root, sizeof(x.root));
        snprintf(x.mac, sizeof(x.mac), "00:00:5e:00:53:12");
        x.root_cost = 20000;
        x.port_id = 0x800e;
        x.version = 2;
        x.bflags = PPC_STP_FLAG_TC | PPC_STP_FLAG_FORWARDING | PPC_STP_FLAG_LEARNING | 0x0c;
        x.hello_ms = 2000;
        x.max_age_ms = 20000;
        x.fwd_delay_ms = 15000;
        x.count = 45;
        x.tc = 3;
        x.seq = 812;
        x.first_us = 2000000;
        x.last_us = 90000000;
        k = ppc_evt_format_port_stp(line, sizeof(line), &x);
        snprintf(good, sizeof(good), "%s", line);
        check("port.stp: an RSTP bridge round-trips, no MSTP name as a dash",
              k > 0 && strncmp(line, "port.stp\t8014.00:00:5e:00:53:12\t8000.00:00:5e:00:53:01\t", 55) == 0 &&
                  strstr(line, "\t-\t0\n") && ppc_evt_parse(line, &e) == PPC_EVT_PORT_STP &&
                  memcmp(&e.u.port_stp, &x, sizeof(x)) == 0 && same_with_more_words(good));
        {
            struct ppc_evt_port_stp y = x;

            y.bridge[0] = '\0';
            ok = ppc_evt_format_port_stp(line, sizeof(line), &y) < 0;
            y = x;
            snprintf(y.root, sizeof(y.root), "8000.00:00:5e:00:53");
            ok = ok && ppc_evt_format_port_stp(line, sizeof(line), &y) < 0;
            y = x;
            y.pvst = 2;
            ok = ok && ppc_evt_format_port_stp(line, sizeof(line), &y) < 0;
            y = x;
            y.root[0] = '\0';
            ok = ok && ppc_evt_format_port_stp(line, sizeof(line), &y) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_STP &&
                 e.u.port_stp.root[0] == '\0';
            check("port.stp: no sender, a bridge id that is not one or PVST+ not 0|1 is not put on a line; no root "
                  "travels as a dash",
                  ok);
        }
        {
            char longtext[PPC_L2C_MST + 1];
            struct damage d[] = {
                { 1, "-" }, { 1, "8000.00:00:5e:00:53" }, { 1, "8000-00:00:5e:00:53:12" }, { 1, "80000.00:00:5e:00:53:1" },
                { 1, "8000.00:00:5E:00:53:12" }, { 2, "root" }, { 3, "zz" }, { 5, "65536" }, { 8, "2" },
                { 18, NULL }, { -1, NULL },
            };

            fill(longtext, sizeof(longtext), 'm');
            d[9].value = longtext;
            check("port.stp: damaged lines are refused (bridge ids, MAC, figures, PVST+, a name longer than its "
                  "field, a field short)",
                  refused(good, d, sizeof(d) / sizeof(d[0])));
        }
    }

    /* port.dot1x */
    {
        struct ppc_evt_port_dot1x x;

        memset(&x, 0, sizeof(x));
        x.frames = x.starts = x.logoffs = x.keys = x.requests = 4294967295u;
        x.id_requests = x.responses = x.successes = x.failures = x.own = 4294967295u;
        x.methods_n = PPC_PORT_EAP_METHODS;
        for (i = 0; i < PPC_PORT_EAP_METHODS; i++) {
            x.method[i] = 255;
        }
        snprintf(x.auth_mac, sizeof(x.auth_mac), "ff:ff:ff:ff:ff:ff");
        x.seq = 4294967295u;
        x.first_us = 18446744073709551615ull;
        x.last_us = 18446744073709551615ull;
        k = ppc_evt_format_port_dot1x(line, sizeof(line), &x);
        widest[5] = (size_t)k;
        check("port.dot1x: the widest line fits and comes back field for field",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_PORT_DOT1X &&
                  memcmp(&e.u.port_dot1x, &x, sizeof(x)) == 0);
        memset(&x, 0, sizeof(x));
        x.frames = 6;
        x.requests = 3;
        x.id_requests = 3;
        x.methods_n = 2;
        x.method[0] = 1;
        x.method[1] = 25;
        snprintf(x.auth_mac, sizeof(x.auth_mac), "00:00:5e:00:53:12");
        x.seq = 77;
        x.first_us = 5000000;
        x.last_us = 65000000;
        k = ppc_evt_format_port_dot1x(line, sizeof(line), &x);
        snprintf(good, sizeof(good), "%s", line);
        check("port.dot1x: the methods as decimal types joined by commas",
              k > 0 && strstr(line, "\t1,25\t00:00:5e:00:53:12\t") && ppc_evt_parse(line, &e) == PPC_EVT_PORT_DOT1X &&
                  memcmp(&e.u.port_dot1x, &x, sizeof(x)) == 0 && same_with_more_words(good));
        x.methods_n = 0;
        memset(x.method, 0, sizeof(x.method));
        memset(x.auth_mac, 0, sizeof(x.auth_mac));
        check("port.dot1x: no method and no authenticator are dashes",
              ppc_evt_format_port_dot1x(line, sizeof(line), &x) > 0 && strstr(line, "\t-\t-\t77\t") &&
                  ppc_evt_parse(line, &e) == PPC_EVT_PORT_DOT1X && memcmp(&e.u.port_dot1x, &x, sizeof(x)) == 0);
        x.methods_n = PPC_PORT_EAP_METHODS + 1;
        ok = ppc_evt_format_port_dot1x(line, sizeof(line), &x) < 0;
        x.methods_n = 0;
        snprintf(x.auth_mac, sizeof(x.auth_mac), "aa-bb-cc");
        check("port.dot1x: too many methods or an authenticator that is not a MAC is not put on a line",
              ok && ppc_evt_format_port_dot1x(line, sizeof(line), &x) < 0);
        {
            static const struct damage d[] = { { 11, "1,256" }, { 11, "1,4,13,25,43" }, { 11, "1,,4" }, { 11, "" },
                                               { 11, "x" }, { 12, "aa-bb" }, { 1, "x" }, { 15, "-1" }, { -1, NULL } };

            check("port.dot1x: damaged lines are refused (methods, the authenticator, figures, a field short)",
                  refused(good, d, sizeof(d) / sizeof(d[0])));
        }
    }

    /* port.vlan */
    {
        struct ppc_evt_port_vlan x;

        memset(&x, 0, sizeof(x));
        x.vid = 65535;
        x.prios = 255;
        x.advertised = 0x0f;
        x.frames = 4294967295u;
        x.seq = 4294967295u;
        x.last_us = 18446744073709551615ull;
        k = ppc_evt_format_port_vlan(line, sizeof(line), &x);
        widest[6] = (size_t)k;
        check("port.vlan: the widest line fits and comes back field for field",
              k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_VLAN && memcmp(&e.u.port_vlan, &x, sizeof(x)) == 0);
        memset(&x, 0, sizeof(x));
        x.vid = 30;
        x.prios = 1u << 5;
        x.advertised = 1u << 3;
        x.frames = 12;
        x.seq = 40;
        x.last_us = 7000000;
        k = ppc_evt_format_port_vlan(line, sizeof(line), &x);
        snprintf(good, sizeof(good), "%s", line);
        x.advertised = 0x10;
        check("port.vlan: round trip; an advertisement bit past the four is not put on a line",
              k > 0 && strcmp(good, "port.vlan\t30\t32\t8\t12\t40\t7000000\n") == 0 &&
                  ppc_evt_format_port_vlan(line, sizeof(line), &x) < 0 && same_with_more_words(good));
        {
            static const struct damage d[] = { { 1, "65536" }, { 2, "256" }, { 3, "16" }, { 6, "x" }, { -1, NULL } };

            check("port.vlan: damaged lines are refused", refused(good, d, sizeof(d) / sizeof(d[0])));
        }
    }

    /* port.rtr */
    {
        struct ppc_evt_port_rtr x;

        memset(&x, 0, sizeof(x));
        fill6(x.ip, sizeof(x.ip));
        snprintf(x.mac, sizeof(x.mac), "ff:ff:ff:ff:ff:ff");
        x.raflags = 255;
        x.rflags = PPC_PR_ZERO | PPC_PR_CONFLICT;
        x.hop_limit = 255;
        x.lifetime_s = 65535;
        x.mtu = 4294967295u;
        x.prefixes_n = 255;
        x.dns_n = 255;
        fill6(x.dns, sizeof(x.dns));
        x.count = 4294967295u;
        x.seq = 4294967295u;
        x.first_us = 18446744073709551615ull;
        x.last_us = 18446744073709551615ull;
        k = ppc_evt_format_port_rtr(line, sizeof(line), &x);
        widest[7] = (size_t)k;
        check("port.rtr: the widest line fits and comes back field for field",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_PORT_RTR &&
                  memcmp(&e.u.port_rtr, &x, sizeof(x)) == 0);
        memset(&x, 0, sizeof(x));
        snprintf(x.ip, sizeof(x.ip), "fe80::1");
        snprintf(x.mac, sizeof(x.mac), "00:00:5e:00:53:01");
        x.raflags = 0x40;
        x.hop_limit = 64;
        x.lifetime_s = 1800;
        x.mtu = 1500;
        x.prefixes_n = 1;
        x.dns_n = 1;
        snprintf(x.dns, sizeof(x.dns), "2001:db8:1::53");
        x.count = 9;
        x.seq = 120;
        x.first_us = 3000000;
        x.last_us = 93000000;
        k = ppc_evt_format_port_rtr(line, sizeof(line), &x);
        snprintf(good, sizeof(good), "%s", line);
        check("port.rtr: a router round-trips",
              k > 0 && strncmp(line, "port.rtr\tfe80::1\t00:00:5e:00:53:01\t64\t0\t64\t1800\t1500\t", 50) == 0 &&
                  ppc_evt_parse(line, &e) == PPC_EVT_PORT_RTR && memcmp(&e.u.port_rtr, &x, sizeof(x)) == 0 &&
                  same_with_more_words(good));
        {
            struct ppc_evt_port_rtr y = x;

            y.ip[0] = '\0';
            ok = ppc_evt_format_port_rtr(line, sizeof(line), &y) < 0;
            y = x;
            snprintf(y.ip, sizeof(y.ip), "192.0.2.1");
            ok = ok && ppc_evt_format_port_rtr(line, sizeof(line), &y) < 0;
            y = x;
            snprintf(y.dns, sizeof(y.dns), "dns.example.net");
            ok = ok && ppc_evt_format_port_rtr(line, sizeof(line), &y) < 0;
            y = x;
            y.rflags = 4;
            ok = ok && ppc_evt_format_port_rtr(line, sizeof(line), &y) < 0;
            check("port.rtr: no address, an IPv4 address, a name for a DNS server or router flags past the two are "
                  "not put on a line",
                  ok);
        }
        {
            static const struct damage d[] = { { 1, "-" },  { 1, "192.0.2.1" }, { 1, "fe80::1%eth0" }, { 1, "FE80::1" },
                                               { 2, "x" },  { 4, "4" },         { 6, "65536" },        { 10, "dns" },
                                               { -1, NULL } };

            check("port.rtr: damaged lines are refused (addresses, flags, figures, a field short)",
                  refused(good, d, sizeof(d) / sizeof(d[0])));
        }
    }

    /* port.pfx */
    {
        struct ppc_evt_port_pfx x;

        memset(&x, 0, sizeof(x));
        fill6(x.prefix, sizeof(x.prefix));
        x.len = 128;
        x.pflags = 255;
        x.valid_s = 4294967295u;
        x.preferred_s = 4294967295u;
        fill6(x.router, sizeof(x.router));
        x.routers = 255;
        x.seq = 4294967295u;
        x.last_us = 18446744073709551615ull;
        k = ppc_evt_format_port_pfx(line, sizeof(line), &x);
        widest[8] = (size_t)k;
        check("port.pfx: the widest line fits and comes back field for field",
              k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_PFX && memcmp(&e.u.port_pfx, &x, sizeof(x)) == 0);
        memset(&x, 0, sizeof(x));
        snprintf(x.prefix, sizeof(x.prefix), "2001:db8:1::");
        x.len = 64;
        x.pflags = 0xc0;
        x.valid_s = 86400;
        x.preferred_s = 14400;
        snprintf(x.router, sizeof(x.router), "fe80::1");
        x.routers = 1;
        x.seq = 120;
        x.last_us = 93000000;
        k = ppc_evt_format_port_pfx(line, sizeof(line), &x);
        snprintf(good, sizeof(good), "%s", line);
        x.len = 129;
        check("port.pfx: a prefix round-trips; a length past 128 is not put on a line",
              k > 0 && strcmp(good, "port.pfx\t2001:db8:1::\t64\t192\t86400\t14400\tfe80::1\t1\t120\t93000000\n") == 0 &&
                  ppc_evt_parse(good, &e) == PPC_EVT_PORT_PFX && e.u.port_pfx.len == 64 &&
                  ppc_evt_format_port_pfx(line, sizeof(line), &x) < 0 && same_with_more_words(good));
        {
            static const struct damage d[] = { { 1, "-" }, { 1, "2001:db8:1::/64" }, { 2, "129" }, { 6, "router" },
                                               { -1, NULL } };

            check("port.pfx: damaged lines are refused", refused(good, d, sizeof(d) / sizeof(d[0])));
        }
    }

    /* port.d6 */
    {
        struct ppc_evt_port_d6 x;

        memset(&x, 0, sizeof(x));
        x.duid_type = 65535;
        x.duid_len = 255;
        fill6(x.ip, sizeof(x.ip));
        snprintf(x.mac, sizeof(x.mac), "ff:ff:ff:ff:ff:ff");
        x.advertises = 4294967295u;
        x.replies = 4294967295u;
        fill6(x.dns, sizeof(x.dns));
        x.seq = 4294967295u;
        x.first_us = 18446744073709551615ull;
        k = ppc_evt_format_port_d6(line, sizeof(line), &x);
        widest[9] = (size_t)k;
        check("port.d6: the widest line fits and comes back field for field",
              k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_D6 && memcmp(&e.u.port_d6, &x, sizeof(x)) == 0);
        memset(&x, 0, sizeof(x));
        x.duid_type = 1;
        x.duid_len = 14;
        snprintf(x.ip, sizeof(x.ip), "fe80::53");
        snprintf(x.mac, sizeof(x.mac), "00:00:5e:00:53:35");
        x.advertises = 2;
        x.replies = 2;
        snprintf(x.dns, sizeof(x.dns), "2001:db8:1::53");
        x.seq = 88;
        x.first_us = 4000000;
        k = ppc_evt_format_port_d6(line, sizeof(line), &x);
        snprintf(good, sizeof(good), "%s", line);
        check("port.d6: a server round-trips by its DUID's type and length only",
              k > 0 && strncmp(line, "port.d6\t1\t14\tfe80::53\t", 22) == 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_D6 &&
                  memcmp(&e.u.port_d6, &x, sizeof(x)) == 0 && same_with_more_words(good));
        {
            static const struct damage d[] = { { 1, "65536" }, { 2, "256" }, { 3, "192.0.2.53" }, { 4, "zz" },
                                               { 7, "x" }, { -1, NULL } };

            check("port.d6: damaged lines are refused", refused(good, d, sizeof(d) / sizeof(d[0])));
        }
    }

    /* port.evt */
    {
        struct ppc_evt_port_event x;
        char kind[8];

        memset(&x, 0, sizeof(x));
        x.kind = PPC_PK_COUNT - 1;
        x.sev = PPC_NS_WARN;
        x.count = 4294967295u;
        x.seq = 4294967295u;
        x.seq2 = 4294967295u;
        x.first_us = 18446744073709551615ull;
        x.last_us = 18446744073709551615ull;
        fill(x.a, sizeof(x.a), 'a');
        fill(x.b, sizeof(x.b), 'b');
        snprintf(x.mac, sizeof(x.mac), "ff:ff:ff:ff:ff:ff");
        snprintf(x.mac2, sizeof(x.mac2), "ff:ff:ff:ff:ff:fe");
        x.v1 = 4294967295u;
        x.v2 = 4294967295u;
        k = ppc_evt_format_port_evt(line, sizeof(line), &x);
        widest[10] = (size_t)k;
        check("port.evt: the widest line fits and comes back field for field",
              k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_EVT && memcmp(&e.u.port_evt, &x, sizeof(x)) == 0);
        memset(&x, 0, sizeof(x));
        x.kind = PPC_PK_NBR_CHANGED;
        x.sev = PPC_NS_NOTE;
        x.count = 1;
        x.seq = 300;
        x.seq2 = 31;
        x.first_us = 61000000;
        x.last_us = 61000000;
        snprintf(x.a, sizeof(x.a), "Gi1/0/15");
        snprintf(x.b, sizeof(x.b), "Gi1/0/14");
        snprintf(x.mac, sizeof(x.mac), "00:00:5e:00:53:12");
        k = ppc_evt_format_port_evt(line, sizeof(line), &x);
        snprintf(good, sizeof(good), "%s", line);
        check("port.evt: a neighbour that changed port round-trips, its ports as text, no second MAC a dash",
              k > 0 && strcmp(good, "port.evt\t10\t0\t1\t300\t31\t61000000\t61000000\tGi1/0/15\tGi1/0/14\t"
                                    "00:00:5e:00:53:12\t-\t0\t0\n") == 0 &&
                  ppc_evt_parse(good, &e) == PPC_EVT_PORT_EVT && memcmp(&e.u.port_evt, &x, sizeof(x)) == 0 &&
                  same_with_more_words(good));
        snprintf(x.a, sizeof(x.a), "sw\taccess\n");
        ok = ppc_evt_format_port_evt(line, sizeof(line), &x) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_PORT_EVT &&
             strcmp(e.u.port_evt.a, "sw.access.") == 0;
        x.kind = PPC_PK_NONE;
        ok = ok && ppc_evt_format_port_evt(line, sizeof(line), &x) < 0;
        x.kind = PPC_PK_COUNT;
        ok = ok && ppc_evt_format_port_evt(line, sizeof(line), &x) < 0;
        x.kind = PPC_PK_RA_SECOND;
        x.sev = 2;
        ok = ok && ppc_evt_format_port_evt(line, sizeof(line), &x) < 0;
        x.sev = 0;
        snprintf(x.mac2, sizeof(x.mac2), "two");
        check("port.evt: text in a or b is made printable; no kind, an unknown one, a third severity or a MAC that is "
              "not one is not put on a line",
              ok && ppc_evt_format_port_evt(line, sizeof(line), &x) < 0);
        snprintf(kind, sizeof(kind), "%u", (unsigned)PPC_PK_COUNT);
        {
            char longtext[PPC_ADDR_TEXT + 1];
            struct damage d[] = { { 1, "0" }, { 1, NULL }, { 2, "2" }, { 10, "x" }, { 11, "ZZ" },
                                         { 8, NULL }, { 13, "-" }, { -1, NULL } };

            fill(longtext, sizeof(longtext), 'x');
            d[1].value = kind;
            d[5].value = longtext;
            check("port.evt: damaged lines are refused (kind, severity, MACs, a text longer than its field, figures, "
                  "a field short)",
                  refused(good, d, sizeof(d) / sizeof(d[0])));
        }
    }

    check("an unknown port line is ignored, as any unknown word",
          ppc_evt_parse("port.future\t1\t2", &e) == PPC_EVT_NONE && ppc_evt_parse("portal\t1", &e) == PPC_EVT_NONE &&
              ppc_evt_parse("port.\t1", &e) == PPC_EVT_NONE);
    check("a port line too short for its buffer is refused, not overrun",
          ppc_evt_format_port_end(line, 6, 1) == -1 && line[0] == '\0');

    /* A whole answer at its widest: begin, the most of each list, end. */
    answer = widest[2] + PPC_PORT_WIRE_NBRS * widest[3] + PPC_PORT_WIRE_STP * widest[4] + widest[5] +
             PPC_PORT_WIRE_VLANS * widest[6] + PPC_PORT_WIRE_RTRS * widest[7] + PPC_PORT_WIRE_PFX * widest[8] +
             PPC_PORT_WIRE_D6 * widest[9] + PPC_PORT_WIRE_EVENTS * widest[10] + widest[12];
    printf("     widest lines: port %zu, port.id %zu, port.begin %zu, port.nbr %zu, port.stp %zu, port.dot1x %zu, "
           "port.vlan %zu, port.rtr %zu, port.pfx %zu, port.d6 %zu, port.evt %zu, port.end %zu\n",
           widest[0], widest[1], widest[2], widest[3], widest[4], widest[5], widest[6], widest[7], widest[8], widest[9],
           widest[10], widest[12]);
    printf("     a whole port answer at its widest: %zu bytes\n", answer);
    ok = 1;
    for (i = 0; i < 13; i++) {
        ok = ok && (i == 11 || (widest[i] > 0 && widest[i] < PPC_LINE_MAX));
    }
    check("every port line at its widest stays under PPC_LINE_MAX", ok);
    check("a whole port answer at its widest stays under 16 KiB", answer < 16u * 1024u);
}

/* ---- FLOW (protocol 12) --------------------------------------------------------------- */

/* The line with one more field: refused like one less (FLOW's lines have
 * exactly their fields). */
static const char *long_line(const char *line)
{
    static char out[PPC_LINE_MAX + 16];
    size_t len = strlen(line);

    if (len && line[len - 1] == '\n') {
        len--;
    }
    snprintf(out, sizeof(out), "%.*s\t7\n", (int)len, line);
    return out;
}

/* A line that parses back to e's kind, and whose one-short and one-long
 * forms are refused. */
static int exact(const char *line, enum ppc_evt_kind kind)
{
    struct ppc_evt e;

    return ppc_evt_parse(line, &e) == kind && ppc_evt_parse(short_line(line), &e) == PPC_EVT_BAD &&
           ppc_evt_parse(long_line(line), &e) == PPC_EVT_BAD;
}

#define WIDE6 "ffff:ffff:ffff:ffff:ffff:ffff:255.255.255.255" /* the longest text inet_pton() reads */

static void flow_row_widest(struct ppc_evt_flow_row *r)
{
    memset(r, 0, sizeof(*r));
    r->id = 4294967295u;
    r->l4 = 255;
    r->ipv6 = 1;
    r->flags = PPC_FF_OWN | PPC_FF_GROUP | PPC_FF_INIT_SEEN | PPC_FF_ENDED | PPC_FF_PARTIAL | PPC_FF_TRACKED |
               PPC_FF_NAMED | PPC_FF_MIDSTREAM | PPC_FF_RETRANS | PPC_FF_RESET;
    r->service = PPC_SVC_COUNT - 1;
    r->tcp = PPC_FT_COUNT - 1;
    snprintf(r->a, sizeof(r->a), WIDE6);
    snprintf(r->b, sizeof(r->b), WIDE6);
    r->a_port = 65535;
    r->b_port = 65535;
    fill(r->name, sizeof(r->name), 'n');
    r->bytes_ab = 18446744073709551615ull;
    r->bytes_ba = 18446744073709551615ull;
    r->pkts_ab = 4294967295u;
    r->pkts_ba = 4294967295u;
    r->first_us = 18446744073709551615ull;
    r->last_us = 18446744073709551615ull;
    r->rate_bps = 4294967295u;
    r->retrans = 4294967295u;
    r->resets = 4294967295u;
}

static void flow_row_sample(struct ppc_evt_flow_row *r)
{
    memset(r, 0, sizeof(*r));
    r->id = 12;
    r->l4 = 6;
    r->flags = PPC_FF_OWN | PPC_FF_INIT_SEEN | PPC_FF_TRACKED;
    r->service = PPC_SVC_HTTPS;
    r->tcp = PPC_FT_OPEN;
    snprintf(r->a, sizeof(r->a), "192.0.2.10");
    snprintf(r->b, sizeof(r->b), "198.51.100.80");
    r->a_port = 50443;
    r->b_port = 443;
    r->bytes_ab = 30120;
    r->bytes_ba = 4380000;
    r->pkts_ab = 501;
    r->pkts_ba = 3000;
    r->first_us = 1200;
    r->last_us = 9800000;
    r->rate_bps = 1600000;
}

static void test_flow(void)
{
    char line[PPC_LINE_MAX];
    char good[PPC_LINE_MAX];
    struct ppc_cmd c;
    struct ppc_evt e;
    struct ppc_flow_query q;
    size_t w_row;
    size_t w_detail;
    size_t w_series;
    size_t w_talk;
    size_t w_svc;
    size_t w_begin;
    int k;
    int ok;
    unsigned i;

    /* ---- commands ---- */
    memset(&q, 0, sizeof(q));
    q.sort = PPC_FS_DURATION;
    q.l4 = 17;
    q.scope = PPC_FSC_OTHERS;
    q.state = PPC_FST_ENDED;
    q.service = PPC_SVC_DNS;
    q.host_len = 16;
    q.host[0] = 0x20;
    q.host[1] = 0x01;
    q.host[2] = 0x0d;
    q.host[3] = 0xb8;
    q.host[5] = 0x01;
    q.host[15] = 0x10;
    q.offset = 48;
    q.count = PPC_FLOW_WIRE_ROWS;
    check("flows: a page's question formats and parses back, its IPv6 host as an address",
          ppc_cmd_format_flows(line, sizeof(line), 7, &q) > 0 &&
              strcmp(line, "flows\t7\t4\t17\t2\t2\t9\t2001:db8:1::10\t48\t24") == 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_FLOWS && c.req == 7 && memcmp(&c.flowq, &q, sizeof(q)) == 0);
    memset(&q, 0, sizeof(q));
    q.host_len = 4;
    q.host[0] = 192;
    q.host[2] = 2;
    q.host[3] = 1;
    q.count = 1;
    ok = ppc_cmd_format_flows(line, sizeof(line), 8, &q) > 0 && ppc_cmd_parse(line, &c) == PPC_CMD_FLOWS &&
         memcmp(&c.flowq, &q, sizeof(q)) == 0;
    q.host_len = 0;
    memset(q.host, 0, sizeof(q.host));
    check("an IPv4 host and no host (a dash), and typed by hand with spaces",
          ok && ppc_cmd_format_flows(line, sizeof(line), 9, &q) > 0 &&
              strcmp(line, "flows\t9\t0\t0\t0\t0\t0\t-\t0\t1") == 0 && ppc_cmd_parse(line, &c) == PPC_CMD_FLOWS &&
              memcmp(&c.flowq, &q, sizeof(q)) == 0 &&
              ppc_cmd_parse("  flows 3 1 6 1 1 7 192.0.2.10 0 24 \n", &c) == PPC_CMD_FLOWS && c.flowq.sort == 1 &&
              c.flowq.l4 == 6 && c.flowq.host_len == 4 && c.flowq.count == 24);
    ok = 1;
    q.count = PPC_FLOW_WIRE_ROWS + 1;
    ok = ok && ppc_cmd_format_flows(line, sizeof(line), 1, &q) < 0;
    q.count = 1;
    q.sort = PPC_FS_COUNT;
    ok = ok && ppc_cmd_format_flows(line, sizeof(line), 1, &q) < 0;
    q.sort = 0;
    q.scope = PPC_FSC_COUNT;
    ok = ok && ppc_cmd_format_flows(line, sizeof(line), 1, &q) < 0;
    q.scope = 0;
    q.state = PPC_FST_COUNT;
    ok = ok && ppc_cmd_format_flows(line, sizeof(line), 1, &q) < 0;
    q.state = 0;
    q.service = PPC_SVC_COUNT;
    ok = ok && ppc_cmd_format_flows(line, sizeof(line), 1, &q) < 0;
    q.service = 0;
    q.host_len = 6;
    ok = ok && ppc_cmd_format_flows(line, sizeof(line), 1, &q) < 0;
    check("flows: a page too long, an order, scope, state or service out of range, or a MAC as host is not sent", ok);
    {
        static const char *const bad[] = {
            "flows 1 0 0 0 0 0 - 0 25",          /* more than a page */
            "flows 1 6 0 0 0 0 - 0 1",           /* no such order */
            "flows 1 0 256 0 0 0 - 0 1",         /* not an IP protocol */
            "flows 1 0 0 4 0 0 - 0 1",           /* no such scope */
            "flows 1 0 0 0 3 0 - 0 1",           /* no such state */
            "flows 1 0 0 0 0 37 - 0 1",          /* no such service */
            "flows 1 0 0 0 0 0 example.net 0 1", /* a name is not an address */
            "flows 1 0 0 0 0 0 02:00:5e:10:00:01 0 1", /* a MAC is not one either */
            "flows 1 0 0 0 0 0 192.0.2.300 0 1",
            "flows 1 0 0 0 0 0 - 0",             /* a field short */
            "flows 1 0 0 0 0 0 - 0 1 1",         /* a field more */
            "flows 1 0 0 0 0 0 - -1 1",
            "flow 1 0",                          /* no flow 0 */
            "flow 1",
            "flow 1 2 3",
            "flow 1 x",
            "flowof 1 0",                        /* no packet 0 */
            "flowof 1 2 3",
            "flowof 1",
            "talkers 1 6",
            "talkers 1",
            "talkers 1 0 0",
            "services",
            "services 1 2",
            "view 1 time ff - 0 0 0 0 x",        /* a flow that is not a number */
            "view 1 time ff - 0 0 0 0 4294967296",
        };
        ok = 1;
        for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            if (ppc_cmd_parse(bad[i], &c) != PPC_CMD_BAD) {
                ok = 0;
                printf("     accepted: %s\n", bad[i]);
            }
        }
        check("damaged FLOW commands are refused: exact fields, ranges, addresses", ok);
    }
    check("flow, flowof, talkers, services format and parse back",
          ppc_cmd_format_flow(line, sizeof(line), 3, 4294967295u) > 0 && strcmp(line, "flow\t3\t4294967295") == 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_FLOW && c.req == 3 && c.flow_id == 4294967295u &&
              ppc_cmd_format_flowof(line, sizeof(line), 4, 77) > 0 && ppc_cmd_parse(line, &c) == PPC_CMD_FLOWOF &&
              c.req == 4 && c.seq == 77 && ppc_cmd_format_talkers(line, sizeof(line), 5, PPC_FS_RECENT) > 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_TALKERS && c.req == 5 && c.flowq.sort == PPC_FS_RECENT &&
              ppc_cmd_format_services(line, sizeof(line), 6) > 0 && strcmp(line, "services\t6") == 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_SERVICES && c.req == 6);
    check("no flow 0, no packet 0 and no order past the last is sent",
          ppc_cmd_format_flow(line, sizeof(line), 1, 0) < 0 && ppc_cmd_format_flowof(line, sizeof(line), 1, 0) < 0 &&
              ppc_cmd_format_talkers(line, sizeof(line), 1, PPC_FS_COUNT) < 0);
    check("view: a flow's id is the ninth word and parses back with the rest",
          ppc_cmd_format_view_flow(line, sizeof(line), 11, 1, 0xff, "192.0.2.10", 443, 0, PPC_SIG_RST,
                                   PPC_DIAG_TCP_ABORTED, 77) > 0 &&
              ppc_cmd_parse(line, &c) == PPC_CMD_VIEW && c.view_id == 11 && c.sort == 1 && c.classes == 0xff &&
              strcmp(c.host, "192.0.2.10") == 0 && c.port == 443 && c.signals == PPC_SIG_RST &&
              c.diag == PPC_DIAG_TCP_ABORTED && c.view_flow == 77 &&
              ppc_cmd_format_view_flow(line, sizeof(line), 12, 0, 0xff, NULL, 0, 0, 0, 0, 5) > 0 &&
              strcmp(line, "view\t12\ttime\tff\t-\t0\t0\t0\t0\t5") == 0 && ppc_cmd_parse(line, &c) == PPC_CMD_VIEW &&
              c.view_flow == 5);
    check("without a flow it is the line a protocol-11 helper read, and no view of another kind carries one",
          ppc_cmd_format_view_flow(line, sizeof(line), 12, 0, 0xff, NULL, 0, 0, 0, 0, 0) > 0 &&
              strcmp(line, "view\t12\ttime\tff\t-\t0\t0") == 0 && ppc_cmd_parse(line, &c) == PPC_CMD_VIEW &&
              c.view_flow == 0 && ppc_cmd_parse("view 1 time ff - 0 0 1 1", &c) == PPC_CMD_VIEW && c.view_flow == 0 &&
              ppc_cmd_format_view_flow(line, sizeof(line), 12, 9, 0xff, NULL, 0, 0, 0, 0, 5) < 0 &&
              ppc_cmd_format_view_flow(line, sizeof(line), 12, 0, 0xff, NULL, 0, 0, 0, PPC_DIAG_COUNT, 5) < 0);

    /* ---- the totals ---- */
    {
        struct ppc_flow_totals t;
        uint64_t *v = (uint64_t *)(void *)&t;

        for (i = 0; i < PPC_FLOW_FIELDS; i++) {
            v[i] = 18446744073709551615ull - i;
        }
        k = ppc_evt_format_flow_totals(line, sizeof(line), &t);
        check("flow: the largest totals line fits and parses back figure for figure, in struct order",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_FLOW_TOTALS &&
                  memcmp(&e.u.flow_totals, &t, sizeof(t)) == 0);
        for (i = 0; i < PPC_FLOW_FIELDS; i++) {
            v[i] = i + 1;
        }
        k = ppc_evt_format_flow_totals(good, sizeof(good), &t);
        check("its fields in order (flows first, server names last), exactly 25 of them",
              k > 0 && strncmp(good, "flow\t1\t2\t3\t", 11) == 0 && strstr(good, "\t24\t25\n") &&
                  ppc_evt_parse(good, &e) == PPC_EVT_FLOW_TOTALS && e.u.flow_totals.flows == 1 &&
                  e.u.flow_totals.blinded == 23 && e.u.flow_totals.not_asked == 25 && e.u.flow_totals.bytes == 15 && exact(good, PPC_EVT_FLOW_TOTALS));
        {
            struct damage d[] = { { 1, "-1" }, { 23, "x" }, { 15, "1.5" }, { 5, "" } };

            check("flow: a figure that is not one is refused", refused(good, d, sizeof(d) / sizeof(d[0])));
        }
        check("a totals line too short for its buffer is refused, not overrun",
              ppc_evt_format_flow_totals(line, 40, &t) == -1 && line[0] == '\0');
    }

    /* ---- heads and ends ---- */
    {
        struct ppc_evt_flows_head h;

        memset(&h, 0, sizeof(h));
        h.req = 4294967295u;
        h.total = 4096;
        h.offset = 24;
        h.now_us = 18446744073709551615ull;
        k = ppc_evt_format_flows_begin(line, sizeof(line), &h);
        w_begin = (size_t)k;
        ok = k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_FLOWS_BEGIN && memcmp(&e.u.flows_head, &h, sizeof(h)) == 0 &&
             exact(line, PPC_EVT_FLOWS_BEGIN);
        h.offset = 0;
        h.now_us = 0;
        ok = ok && ppc_evt_format_talk_begin(line, sizeof(line), &h) > 0 &&
             strcmp(line, "talk.begin\t4294967295\t4096\n") == 0 && ppc_evt_parse(line, &e) == PPC_EVT_TALK_BEGIN &&
             memcmp(&e.u.flows_head, &h, sizeof(h)) == 0 && exact(line, PPC_EVT_TALK_BEGIN);
        ok = ok && ppc_evt_format_svc_begin(line, sizeof(line), &h) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_SVC_BEGIN &&
             e.u.flows_head.total == 4096 && exact(line, PPC_EVT_SVC_BEGIN);
        check("flows.begin carries the total, the offset and the clock; talk.begin and svc.begin the total", ok);
        ok = ppc_evt_format_flows_end(line, sizeof(line), 9) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_FLOWS_END &&
             e.u.flows_head.req == 9 && exact(line, PPC_EVT_FLOWS_END);
        ok = ok && ppc_evt_format_flow_end(line, sizeof(line), 10) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_FLOW_END &&
             e.u.flows_head.req == 10 && exact(line, PPC_EVT_FLOW_END);
        ok = ok && ppc_evt_format_talk_end(line, sizeof(line), 11) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_TALK_END &&
             e.u.flows_head.req == 11 && exact(line, PPC_EVT_TALK_END);
        ok = ok && ppc_evt_format_svc_end(line, sizeof(line), 12) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_SVC_END &&
             e.u.flows_head.req == 12 && exact(line, PPC_EVT_SVC_END);
        check("flows.end, flow.end, talk.end, svc.end: their request, nothing more or less", ok);
    }

    /* ---- a row ---- */
    {
        struct ppc_evt_flow_row r;
        struct ppc_evt_flow_row x;

        flow_row_widest(&r);
        k = ppc_evt_format_flows_row(line, sizeof(line), &r);
        w_row = (size_t)k;
        check("flows.row: the widest row fits and parses back field for field",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_FLOWS_ROW &&
                  memcmp(&e.u.flow_row, &r, sizeof(r)) == 0 && exact(line, PPC_EVT_FLOWS_ROW));
        flow_row_sample(&x);
        k = ppc_evt_format_flows_row(good, sizeof(good), &x);
        check("flows.row: a row in the struct's order, no name a dash",
              k > 0 && strcmp(good, "flows.row\t12\t6\t0\t37\t7\t3\t192.0.2.10\t198.51.100.80\t50443\t443\t-\t30120\t"
                                    "4380000\t501\t3000\t1200\t9800000\t1600000\t0\t0\n") == 0 &&
                  ppc_evt_parse(good, &e) == PPC_EVT_FLOWS_ROW && memcmp(&e.u.flow_row, &x, sizeof(x)) == 0);
        snprintf(x.name, sizeof(x.name), "cdn\t1.example.net\n");
        ok = ppc_evt_format_flows_row(line, sizeof(line), &x) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_FLOWS_ROW &&
             strcmp(e.u.flow_row.name, "cdn.1.example.net.") == 0;
        x.name[0] = '\0';
        x.id = 0;
        ok = ok && ppc_evt_format_flows_row(line, sizeof(line), &x) < 0;
        x.id = 12;
        x.flags = 0x400;
        ok = ok && ppc_evt_format_flows_row(line, sizeof(line), &x) < 0;
        x.flags = 0;
        x.service = PPC_SVC_COUNT;
        ok = ok && ppc_evt_format_flows_row(line, sizeof(line), &x) < 0;
        x.service = 0;
        x.tcp = PPC_FT_COUNT;
        ok = ok && ppc_evt_format_flows_row(line, sizeof(line), &x) < 0;
        x.tcp = 0;
        x.ipv6 = 1; /* IPv4 addresses in an IPv6 row */
        ok = ok && ppc_evt_format_flows_row(line, sizeof(line), &x) < 0;
        x.ipv6 = 2;
        ok = ok && ppc_evt_format_flows_row(line, sizeof(line), &x) < 0;
        x.ipv6 = 0;
        x.b[0] = '\0';
        ok = ok && ppc_evt_format_flows_row(line, sizeof(line), &x) < 0;
        snprintf(x.b, sizeof(x.b), "server.example.net");
        check("flows.row: a name is made printable; no id, a flag, service or state past the last, an address of "
              "another family, none or a name for one is not put on a line",
              ok && ppc_evt_format_flows_row(line, sizeof(line), &x) < 0);
        {
            char longname[PPC_FLOW_NAME + 1];
            struct damage d[] = {
                { 1, "0" },          { 2, "256" },        { 3, "2" },           { 4, "1024" },
                { 5, "37" },         { 6, "7" },          { 7, "2001:db8::1" }, { 8, "198.51.100" },
                { 8, "-" },          { 9, "65536" },      { 11, NULL },         { 12, "x" },
                { 14, "4294967296" }, { 20, "-1" },       { -1, NULL },
            };

            fill(longname, sizeof(longname), 'n');
            d[10].value = longname;
            check("flows.row: damaged rows are refused (id, protocol, family, flags, service, state, addresses, "
                  "ports, a name longer than its field, figures, a field short)",
                  refused(good, d, sizeof(d) / sizeof(d[0])));
        }
    }

    /* ---- one flow ---- */
    {
        struct ppc_evt_flow_detail d;
        struct ppc_evt_flow_series s;

        memset(&d, 0, sizeof(d));
        flow_row_widest(&d.row);
        d.first_seq = 4294967295u;
        d.last_seq = 4294967295u;
        d.syn_seq = 4294967295u;
        d.synack_seq = 4294967295u;
        d.end_seq = 4294967295u;
        d.name_seq = 4294967295u;
        d.handshake_us = 4294967295u;
        d.peak_bps = 4294967295u;
        d.active_s = 4294967295u;
        d.init_reason = 3;
        memset(d.asked, 'a', sizeof(d.asked) - 1);
        d.asked_seq = 4294967295u;
        k = ppc_evt_format_flow_detail(line, sizeof(line), &d);
        w_detail = (size_t)k;
        check("flow.detail: the widest fits and parses back field for field",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_FLOW_DETAIL &&
                  memcmp(&e.u.flow_detail, &d, sizeof(d)) == 0 && exact(line, PPC_EVT_FLOW_DETAIL));
        memset(&d, 0, sizeof(d));
        flow_row_sample(&d.row);
        d.first_seq = 100;
        d.last_seq = 3600;
        d.syn_seq = 100;
        d.synack_seq = 101;
        d.end_seq = 0;
        d.handshake_us = 1840;
        d.peak_bps = 2400000;
        d.active_s = 9;
        d.init_reason = 1;
        snprintf(d.asked, sizeof(d.asked), "example.test");
        d.asked_seq = 104;
        k = ppc_evt_format_flow_detail(good, sizeof(good), &d);
        ok = k > 0 && strcmp(good, "flow.detail\t12\t6\t0\t37\t7\t3\t192.0.2.10\t198.51.100.80\t50443\t443\t-\t30120\t"
                                   "4380000\t501\t3000\t1200\t9800000\t1600000\t0\t0\t100\t3600\t100\t101\t0\t0\t"
                                   "1840\t2400000\t9\t1\texample.test\t104\n") == 0 &&
             ppc_evt_parse(good, &e) == PPC_EVT_FLOW_DETAIL && memcmp(&e.u.flow_detail, &d, sizeof(d)) == 0;
        d.init_reason = 4;
        check("flow.detail: the row, then its evidence and figures; no fifth reason for who began it",
              ok && ppc_evt_format_flow_detail(line, sizeof(line), &d) < 0);
        {
            struct damage dm[] = { { 1, "0" }, { 21, "x" }, { 30, "4" }, { 26, "-1" }, { -1, NULL } };

            check("flow.detail: damaged lines are refused", refused(good, dm, sizeof(dm) / sizeof(dm[0])));
        }

        memset(&s, 0, sizeof(s));
        s.id = 4294967295u;
        s.dir = 1;
        s.n = PPC_FLOW_SERIES_N;
        for (i = 0; i < PPC_FLOW_SERIES_N; i++) {
            s.bytes[i] = 4294967295u;
        }
        k = ppc_evt_format_flow_series(line, sizeof(line), &s);
        w_series = (size_t)k;
        check("flow.series: a minute of the largest seconds fits and parses back",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_FLOW_SERIES &&
                  memcmp(&e.u.flow_series, &s, sizeof(s)) == 0 && exact(line, PPC_EVT_FLOW_SERIES));
        memset(&s, 0, sizeof(s));
        s.id = 12;
        s.n = 3;
        s.bytes[0] = 0;
        s.bytes[1] = 1460;
        s.bytes[2] = 4380;
        ok = ppc_evt_format_flow_series(good, sizeof(good), &s) > 0 && strcmp(good, "flow.series\t12\t0\t3\t0,1460,4380\n") == 0 &&
             ppc_evt_parse(good, &e) == PPC_EVT_FLOW_SERIES && memcmp(&e.u.flow_series, &s, sizeof(s)) == 0;
        s.n = 0;
        memset(s.bytes, 0, sizeof(s.bytes));
        ok = ok && ppc_evt_format_flow_series(line, sizeof(line), &s) > 0 && strcmp(line, "flow.series\t12\t0\t0\t-\n") == 0 &&
             ppc_evt_parse(line, &e) == PPC_EVT_FLOW_SERIES && memcmp(&e.u.flow_series, &s, sizeof(s)) == 0;
        s.n = PPC_FLOW_SERIES_N + 1;
        ok = ok && ppc_evt_format_flow_series(line, sizeof(line), &s) < 0;
        s.n = 1;
        s.dir = 2;
        ok = ok && ppc_evt_format_flow_series(line, sizeof(line), &s) < 0;
        s.dir = 0;
        s.id = 0;
        check("flow.series: the figures joined by commas, none a dash; too many, a third way or no flow is not sent",
              ok && ppc_evt_format_flow_series(line, sizeof(line), &s) < 0);
        {
            struct damage dm[] = { { 1, "0" }, { 2, "2" },        { 3, "2" },       { 3, "4" },
                                   { 3, "61" }, { 4, "0,1460" },  { 4, "0,,4380" }, { 4, "0,1460,4380," },
                                   { 4, "-" },  { 4, "0,x,4380" }, { -1, NULL } };

            check("flow.series: damaged lines are refused (no flow, a third way, a count the figures do not match, "
                  "an empty or a bad figure)",
                  refused(good, dm, sizeof(dm) / sizeof(dm[0])));
        }
    }

    /* ---- flow.of ---- */
    {
        struct ppc_evt_flow_of o;

        memset(&o, 0, sizeof(o));
        o.req = 5;
        o.seq = 4294967295u;
        o.id = 4294967295u;
        ok = ppc_evt_format_flow_of(line, sizeof(line), &o) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_FLOW_OF &&
             memcmp(&e.u.flow_of, &o, sizeof(o)) == 0 && exact(line, PPC_EVT_FLOW_OF);
        o.id = 0;
        ok = ok && ppc_evt_format_flow_of(line, sizeof(line), &o) > 0 && strcmp(line, "flow.of\t5\t4294967295\t0\n") == 0 &&
             ppc_evt_parse(line, &e) == PPC_EVT_FLOW_OF && e.u.flow_of.id == 0;
        o.seq = 0;
        check("flow.of: a packet and its flow, 0 for none; no packet 0 at either end",
              ok && ppc_evt_format_flow_of(line, sizeof(line), &o) < 0 &&
                  ppc_evt_parse("flow.of\t5\t0\t3\n", &e) == PPC_EVT_BAD);
    }

    /* ---- talkers and services ---- */
    {
        struct ppc_evt_flow_talker t;
        struct ppc_evt_flow_svc s;

        memset(&t, 0, sizeof(t));
        snprintf(t.ip, sizeof(t.ip), WIDE6);
        t.flags = PPC_FTK_OWN | PPC_FTK_GROUP | PPC_FTK_NAMED;
        fill(t.name, sizeof(t.name), 'n');
        t.bytes_out = 18446744073709551615ull;
        t.bytes_in = 18446744073709551615ull;
        t.pkts_out = 4294967295u;
        t.pkts_in = 4294967295u;
        t.flows = 4294967295u;
        t.peers = 4294967295u;
        t.rate_bps = 4294967295u;
        t.first_us = 18446744073709551615ull;
        t.last_us = 18446744073709551615ull;
        k = ppc_evt_format_talk_row(line, sizeof(line), &t);
        w_talk = (size_t)k;
        check("talk.row: the widest fits and parses back field for field",
              k > 0 && strlen(line) < PPC_LINE_MAX && ppc_evt_parse(line, &e) == PPC_EVT_TALK_ROW &&
                  memcmp(&e.u.flow_talker, &t, sizeof(t)) == 0 && exact(line, PPC_EVT_TALK_ROW));
        memset(&t, 0, sizeof(t));
        snprintf(t.ip, sizeof(t.ip), "192.0.2.10");
        t.flags = PPC_FTK_OWN;
        t.bytes_out = 30120;
        t.bytes_in = 4380000;
        t.pkts_out = 501;
        t.pkts_in = 3000;
        t.flows = 7;
        t.peers = 5;
        t.rate_bps = 99;
        t.first_us = 1;
        t.last_us = 2;
        ok = ppc_evt_format_talk_row(good, sizeof(good), &t) > 0 &&
             strcmp(good, "talk.row\t192.0.2.10\t1\t-\t30120\t4380000\t501\t3000\t7\t5\t99\t1\t2\n") == 0 &&
             ppc_evt_parse(good, &e) == PPC_EVT_TALK_ROW && memcmp(&e.u.flow_talker, &t, sizeof(t)) == 0;
        t.flags = 8;
        ok = ok && ppc_evt_format_talk_row(line, sizeof(line), &t) < 0;
        t.flags = 0;
        snprintf(t.ip, sizeof(t.ip), "02:00:5e:10:00:01");
        check("talk.row: an address, its flags and figures; a flag past the last or a MAC is not sent",
              ok && ppc_evt_format_talk_row(line, sizeof(line), &t) < 0);
        {
            struct damage dm[] = { { 1, "-" }, { 1, "example.net" }, { 2, "8" }, { 4, "x" }, { 12, "-1" }, { -1, NULL } };

            check("talk.row: damaged lines are refused", refused(good, dm, sizeof(dm) / sizeof(dm[0])));
        }

        memset(&s, 0, sizeof(s));
        s.service = PPC_SVC_COUNT - 1;
        s.bytes = 18446744073709551615ull;
        s.packets = 4294967295u;
        s.flows = 4294967295u;
        s.permille = 1000;
        k = ppc_evt_format_svc_row(line, sizeof(line), &s);
        w_svc = (size_t)k;
        ok = k > 0 && ppc_evt_parse(line, &e) == PPC_EVT_SVC_ROW && memcmp(&e.u.flow_svc, &s, sizeof(s)) == 0 &&
             exact(line, PPC_EVT_SVC_ROW);
        snprintf(good, sizeof(good), "%s", line);
        s.permille = 1001;
        ok = ok && ppc_evt_format_svc_row(line, sizeof(line), &s) < 0;
        s.permille = 0;
        s.service = PPC_SVC_COUNT;
        check("svc.row: a service's share parses back; a share past the whole or a service past the last is not sent",
              ok && ppc_evt_format_svc_row(line, sizeof(line), &s) < 0);
        {
            struct damage dm[] = { { 1, "37" }, { 2, "x" }, { 5, "1001" }, { 5, "65536" }, { -1, NULL } };

            check("svc.row: damaged lines are refused", refused(good, dm, sizeof(dm) / sizeof(dm[0])));
        }
    }

    check("an unknown FLOW word is ignored, as any unknown word",
          ppc_evt_parse("flow.later\t1\t2", &e) == PPC_EVT_NONE && ppc_evt_parse("flows.later\t1", &e) == PPC_EVT_NONE &&
              ppc_evt_parse("talk.later\t1", &e) == PPC_EVT_NONE && ppc_evt_parse("svc.later\t1", &e) == PPC_EVT_NONE &&
              ppc_evt_parse("flowx\t1", &e) == PPC_EVT_NONE);
    {
        size_t flows_answer = w_begin + PPC_FLOW_WIRE_ROWS * w_row + 20;
        size_t flow_answer = w_detail + 2 * w_series + 20;
        size_t talk_answer = 40 + PPC_FLOW_WIRE_TALKERS * w_talk + 20;
        size_t svc_answer = 40 + PPC_FLOW_WIRE_SVC * w_svc + 20;

        printf("     widest lines: flows.row %zu, flow.detail %zu, flow.series %zu, talk.row %zu, svc.row %zu\n", w_row,
               w_detail, w_series, w_talk, w_svc);
        printf("     whole answers at their widest: flows %zu, flow %zu, talkers %zu, services %zu bytes\n", flows_answer,
               flow_answer, talk_answer, svc_answer);
        check("every FLOW line at its widest stays under PPC_LINE_MAX",
              w_row < PPC_LINE_MAX && w_detail < PPC_LINE_MAX && w_series < PPC_LINE_MAX && w_talk < PPC_LINE_MAX &&
                  w_svc < PPC_LINE_MAX && w_begin < PPC_LINE_MAX);
        check("and each whole answer stays under 12 KiB", flows_answer < 12u * 1024u && flow_answer < 12u * 1024u &&
                                                              talk_answer < 12u * 1024u && svc_answer < 12u * 1024u);
    }
}

/* ---- EVIDENCE OUT (protocol 13) -------------------------------------------------------- */

/* A command line that is refused (BAD) and leaves nothing behind. */
static int cmd_bad(const char *line)
{
    struct ppc_cmd c;
    struct ppc_cmd zero;

    memset(&zero, 0, sizeof(zero));
    zero.kind = PPC_CMD_BAD;
    if (ppc_cmd_parse(line, &c) != PPC_CMD_BAD || memcmp(&c, &zero, sizeof(c)) != 0) {
        printf("     accepted or half-filled: %s\n", line);
        return 0;
    }
    return 1;
}

static void xspec_widest(struct ppc_export_spec *xs)
{
    memset(xs, 0, sizeof(*xs));
    xs->scope = PPC_XS_COUNT - 1;
    xs->format = PPC_XF_COUNT - 1;
    xs->table = PPC_XT_COUNT - 1;
    xs->id = 4294967295u;
    xs->from_ms = 18446744073709551615ull;
    xs->to_ms = 18446744073709551615ull;
    fill(xs->arg, sizeof(xs->arg), 'a');
    fill(xs->expr, sizeof(xs->expr), 'e');
}

static void test_evidence_out(void)
{
    char line[PPC_LINE_MAX];
    char good[PPC_LINE_MAX];
    char big[PPC_LINE_MAX + 64];
    char expr[PPC_EXPR_LINE + 8];
    struct ppc_cmd c;
    struct ppc_evt e;
    struct ppc_export_spec xs;
    size_t w_cmd;
    int ok;
    int i;

    /* ---- vexpr ---- */
    ok = ppc_cmd_format_vexpr(line, sizeof(line), 7, 2, "tcp and port 443") > 0 &&
         strcmp(line, "vexpr\t7\tlen\ttcp and port 443") == 0 && ppc_cmd_parse(line, &c) == PPC_CMD_VEXPR &&
         c.view_id == 7 && c.sort == 2 && strcmp(c.expr, "tcp and port 443") == 0;
    check("vexpr: the view, its sort and the expression with its spaces, parsed back", ok);
    ok = ppc_cmd_format_vexpr(line, sizeof(line), 1, 0, "") > 0 && strcmp(line, "vexpr\t1\ttime\t-") == 0 &&
         ppc_cmd_parse(line, &c) == PPC_CMD_VEXPR && c.expr[0] == '\0' &&
         ppc_cmd_format_vexpr(line, sizeof(line), 1, 0, "   ") > 0 && strcmp(line, "vexpr\t1\ttime\t-") == 0 &&
         ppc_cmd_format_vexpr(line, sizeof(line), 1, 0, NULL) > 0 && strcmp(line, "vexpr\t1\ttime\t-") == 0;
    check("vexpr: no expression travels as \"-\" and clears", ok);
    ok = ppc_cmd_format_vexpr(line, sizeof(line), 1, 1, "  udp  ") > 0 && strcmp(line, "vexpr\t1\tnewest\tudp") == 0 &&
         ppc_cmd_parse("  vexpr 9 time   host 192.0.2.1   and  tcp   \r\n", &c) == PPC_CMD_VEXPR && c.view_id == 9 &&
         strcmp(c.expr, "host 192.0.2.1   and  tcp") == 0 &&
         ppc_cmd_parse("vexpr\t9\ttime\t\tdns", &c) == PPC_CMD_VEXPR && strcmp(c.expr, "dns") == 0;
    check("vexpr: spaces at the ends dropped, inside kept; typed by hand with spaces or tabs between the words", ok);
    {
        size_t o = (size_t)snprintf(big, sizeof(big), "vexpr 1 time ");

        for (i = 0; i < 40; i++) {
            o += (size_t)snprintf(big + o, sizeof(big) - o, "%sip", i ? " or " : "");
        }
        check("vexpr: an expression of more words than a line has fields (PPC_FIELDS_MAX)",
              ppc_cmd_parse(big, &c) == PPC_CMD_VEXPR && strlen(c.expr) == o - 13 && strncmp(c.expr, "ip or ip", 8) == 0);
    }
    fill(expr, PPC_EXPR_LINE, 'x');
    ok = ppc_cmd_format_vexpr(line, sizeof(line), 4294967295u, 2, expr) > 0 && ppc_cmd_parse(line, &c) == PPC_CMD_VEXPR &&
         strcmp(c.expr, expr) == 0 && c.view_id == 4294967295u;
    fill(expr, PPC_EXPR_LINE + 1, 'x');
    snprintf(big, sizeof(big), "vexpr 1 time %s", expr);
    check("vexpr: an expression of PPC_EXPR_LINE - 1 bytes travels, one more is refused at both ends",
          ok && ppc_cmd_format_vexpr(line, sizeof(line), 1, 0, expr) < 0 && cmd_bad(big));
    check("vexpr: a tab, a control byte or a byte past ASCII inside the expression is refused at both ends",
          ppc_cmd_format_vexpr(line, sizeof(line), 1, 0, "tcp\tudp") < 0 &&
              ppc_cmd_format_vexpr(line, sizeof(line), 1, 0, "tcp\x01") < 0 &&
              ppc_cmd_format_vexpr(line, sizeof(line), 1, 0, "tcp \xc3\xa6") < 0 &&
              ppc_cmd_format_vexpr(line, sizeof(line), 1, 0, "-") < 0 && cmd_bad("vexpr 1 time tcp\tudp") &&
              cmd_bad("vexpr 1 time tcp \x01") && cmd_bad("vexpr 1 time tcp \x7f") && cmd_bad("vexpr 1 time \xc3\xa6") &&
              cmd_bad("vexpr 1 time tcp\t"));
    check("vexpr: a bad view, a bad sort, no expression field, an over-long line are refused",
          ppc_cmd_format_vexpr(line, sizeof(line), 1, 3, "tcp") < 0 && cmd_bad("vexpr x time tcp") &&
              cmd_bad("vexpr -1 time tcp") && cmd_bad("vexpr 1 size tcp") && cmd_bad("vexpr 1 time") &&
              cmd_bad("vexpr 1 time    ") && cmd_bad("vexpr 1") && cmd_bad("vexpr") &&
              (memset(big, 'a', sizeof(big) - 1), big[sizeof(big) - 1] = '\0', memcpy(big, "vexpr 1 time ", 13),
               cmd_bad(big)));
    check("vexpr is a word of its own: vexprs, a vexpr. prefix are not it",
          ppc_cmd_parse("vexprs 1 time tcp", &c) == PPC_CMD_NONE && ppc_cmd_parse("vexpr.ok 1 tcp", &c) == PPC_CMD_NONE &&
              ppc_cmd_parse("exports 1", &c) == PPC_CMD_NONE);

    /* ---- xcount and export ---- */
    xspec_widest(&xs);
    w_cmd = (size_t)ppc_cmd_format_export(line, sizeof(line), 4294967295u, &xs);
    ok = w_cmd > 0 && w_cmd < PPC_LINE_MAX && ppc_cmd_parse(line, &c) == PPC_CMD_EXPORT && c.req == 4294967295u &&
         memcmp(&c.xs, &xs, sizeof(xs)) == 0 && c.expr[0] == '\0';
    check("export: the widest spec fits a line and parses back field for field", ok);
    ok = ppc_cmd_format_xcount(line, sizeof(line), 4294967295u, &xs) > 0 && ppc_cmd_parse(line, &c) == PPC_CMD_XCOUNT &&
         memcmp(&c.xs, &xs, sizeof(xs)) == 0;
    check("xcount: the same, its own word", ok);
    memset(&xs, 0, sizeof(xs));
    xs.scope = PPC_XS_SHOWN;
    xs.format = PPC_XF_PCAPNG;
    snprintf(xs.expr, sizeof(xs.expr), "tcp and port 443");
    ok = ppc_cmd_format_export(good, sizeof(good), 12, &xs) > 0 &&
         strcmp(good, "export\t12\t1\t0\t0\t0\t0\t0\t-\ttcp and port 443") == 0 &&
         ppc_cmd_parse(good, &c) == PPC_CMD_EXPORT && memcmp(&c.xs, &xs, sizeof(xs)) == 0;
    memset(&xs, 0, sizeof(xs));
    xs.scope = PPC_XS_DEVICE;
    xs.format = PPC_XF_CSV;
    xs.table = PPC_XT_DEVICES;
    snprintf(xs.arg, sizeof(xs.arg), "02:00:5e:10:00:01");
    ok = ok && ppc_cmd_format_xcount(line, sizeof(line), 3, &xs) > 0 &&
         strcmp(line, "xcount\t3\t3\t2\t2\t0\t0\t0\t02:00:5e:10:00:01\t-") == 0 && ppc_cmd_parse(line, &c) == PPC_CMD_XCOUNT &&
         memcmp(&c.xs, &xs, sizeof(xs)) == 0;
    snprintf(xs.arg, sizeof(xs.arg), "net:dhcp_rogue:4294967295");
    xs.scope = PPC_XS_FINDING;
    ok = ok && ppc_cmd_format_xcount(line, sizeof(line), 3, &xs) > 0 && ppc_cmd_parse(line, &c) == PPC_CMD_XCOUNT &&
         strcmp(c.xs.arg, "net:dhcp_rogue:4294967295") == 0 &&
         ppc_cmd_parse("export 1 5 1 0 0 1000 2000 - -", &c) == PPC_CMD_EXPORT && c.xs.scope == PPC_XS_TIME &&
         c.xs.format == PPC_XF_PCAP && c.xs.from_ms == 1000 && c.xs.to_ms == 2000 && c.xs.arg[0] == '\0' &&
         c.xs.expr[0] == '\0';
    check("xcount and export: a shown filter, a device, a finding's spec, an interval; \"-\" for none", ok);
    memset(&xs, 0, sizeof(xs));
    ok = 1;
    xs.scope = PPC_XS_COUNT;
    ok = ok && ppc_cmd_format_export(line, sizeof(line), 1, &xs) < 0;
    xs.scope = 0;
    xs.format = PPC_XF_COUNT;
    ok = ok && ppc_cmd_format_export(line, sizeof(line), 1, &xs) < 0;
    xs.format = 0;
    xs.table = PPC_XT_COUNT;
    ok = ok && ppc_cmd_format_export(line, sizeof(line), 1, &xs) < 0;
    xs.table = 0;
    snprintf(xs.arg, sizeof(xs.arg), "a/b");
    ok = ok && ppc_cmd_format_export(line, sizeof(line), 1, &xs) < 0;
    snprintf(xs.arg, sizeof(xs.arg), "-");
    ok = ok && ppc_cmd_format_export(line, sizeof(line), 1, &xs) < 0;
    xs.arg[0] = '\0';
    snprintf(xs.expr, sizeof(xs.expr), "tcp\tudp");
    ok = ok && ppc_cmd_format_export(line, sizeof(line), 1, &xs) < 0 && ppc_cmd_format_export(line, sizeof(line), 1, NULL) < 0;
    check("export: a scope, format or table past the last, an argument with a slash or a dash alone, a tab in the "
          "expression is not sent",
          ok);
    check("xcount and export: damaged commands are refused and leave nothing behind",
          cmd_bad("export 1 7 0 0 0 0 0 - -") && cmd_bad("export 1 0 4 0 0 0 0 - -") && cmd_bad("export 1 0 0 8 0 0 0 - -") &&
              cmd_bad("export 1 0 0 0 -1 0 0 - -") && cmd_bad("export 1 0 0 0 0 x 0 - -") &&
              cmd_bad("export 1 0 0 0 0 0 1844674407370955161600 - -") && cmd_bad("export x 0 0 0 0 0 0 - -") &&
              cmd_bad("export 1 0 0 0 0 0 0 ../etc -") && cmd_bad("export 1 0 0 0 0 0 0 a\"b -") &&
              cmd_bad("export 1 0 0 0 0 0 0 aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa -") &&
              cmd_bad("export 1 0 0 0 0 0 0 -") && cmd_bad("export 1 0 0 0 0 0 0") &&
              cmd_bad("xcount 1 0 0 0 0 0 0 - tcp\tudp") && cmd_bad("xcount 1 0 0 0 0 0 - -") && cmd_bad("export"));

    /* ---- the events ---- */
    {
        struct ppc_evt_vexpr v;

        memset(&v, 0, sizeof(v));
        v.view_id = 4294967295u;
        v.ok = 1;
        fill(v.text, sizeof(v.text), 't');
        v.text[5] = ' ';
        ok = ppc_evt_format_vexpr(line, sizeof(line), &v) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_VEXPR &&
             memcmp(&e.u.vexpr, &v, sizeof(v)) == 0 && exact(line, PPC_EVT_VEXPR);
        check("vexpr.ok: the canonical text at its longest, its spaces kept, parsed back field for field", ok);
        memset(&v, 0, sizeof(v));
        v.view_id = 3;
        v.ok = 1;
        ok = ppc_evt_format_vexpr(line, sizeof(line), &v) > 0 && strcmp(line, "vexpr.ok\t3\t-\n") == 0 &&
             ppc_evt_parse(line, &e) == PPC_EVT_VEXPR && e.u.vexpr.ok && e.u.vexpr.text[0] == '\0';
        check("vexpr.ok: no expression is \"-\"", ok);
        memset(&v, 0, sizeof(v));
        v.view_id = 3;
        v.pos = PPC_EXPR_LINE - 1;
        snprintf(v.text, sizeof(v.text), "EXPECTED HOST, MAC OR PORT");
        ok = ppc_evt_format_vexpr(good, sizeof(good), &v) > 0 &&
             strcmp(good, "vexpr.bad\t3\t255\tEXPECTED HOST, MAC OR PORT\n") == 0 && ppc_evt_parse(good, &e) == PPC_EVT_VEXPR &&
             memcmp(&e.u.vexpr, &v, sizeof(v)) == 0 && exact(good, PPC_EVT_VEXPR);
        check("vexpr.bad: the view, the byte and the reason, parsed back", ok);
        v.pos = PPC_EXPR_LINE;
        ok = ppc_evt_format_vexpr(line, sizeof(line), &v) < 0;
        v.pos = 0;
        v.text[0] = '\0';
        ok = ok && ppc_evt_format_vexpr(line, sizeof(line), &v) < 0;
        snprintf(v.text, sizeof(v.text), "BAD\x01");
        ok = ok && ppc_evt_format_vexpr(line, sizeof(line), &v) < 0;
        v.ok = 1;
        snprintf(v.text, sizeof(v.text), "-");
        check("vexpr.*: a byte past the text, no reason, a control byte or a canonical \"-\" is not sent",
              ok && ppc_evt_format_vexpr(line, sizeof(line), &v) < 0);
        {
            struct damage dm[] = { { 1, "x" }, { 2, "256" }, { 2, "-1" }, { 3, "" }, { 3, "BAD\x7f" }, { -1, NULL } };

            check("vexpr.bad: damaged lines are refused", refused(good, dm, sizeof(dm) / sizeof(dm[0])));
        }
        check("vexpr.ok: damaged lines are refused",
              ppc_evt_parse("vexpr.ok\tx\ttcp\n", &e) == PPC_EVT_BAD && ppc_evt_parse("vexpr.ok\t1\t\n", &e) == PPC_EVT_BAD &&
                  ppc_evt_parse("vexpr.ok\t1\ttcp\x01\n", &e) == PPC_EVT_BAD && ppc_evt_parse("vexpr.ok\t1\n", &e) == PPC_EVT_BAD &&
                  ppc_evt_parse("vexpr.ok\t1\ttcp\t7\n", &e) == PPC_EVT_BAD);
    }
    {
        struct ppc_evt_xcount x;

        memset(&x, 0, sizeof(x));
        x.req = 4294967295u;
        x.packets = 4294967295u;
        x.whole = 4294967290u;
        x.summary_only = 5;
        x.expired = 4294967295u;
        x.bytes = 18446744073709551615ull;
        ok = ppc_evt_format_xcount(line, sizeof(line), &x) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_XCOUNT &&
             memcmp(&e.u.xcount, &x, sizeof(x)) == 0 && exact(line, PPC_EVT_XCOUNT);
        snprintf(good, sizeof(good), "%s", line);
        x.summary_only = 6;
        check("xcount: what a scope holds, parsed back; whole and summary only must add up to its packets, at both ends",
              ok && ppc_evt_format_xcount(line, sizeof(line), &x) < 0 &&
                  ppc_evt_parse("xcount\t1\t10\t6\t5\t0\t100\n", &e) == PPC_EVT_BAD &&
                  ppc_evt_parse("xcount\t1\t10\t6\t4\t0\t100\n", &e) == PPC_EVT_XCOUNT);
        {
            struct damage dm[] = { { 1, "x" }, { 2, "-1" }, { 6, "1x" }, { 3, "4294967296" }, { -1, NULL } };

            check("xcount: damaged lines are refused", refused(good, dm, sizeof(dm) / sizeof(dm[0])));
        }
    }
    {
        struct ppc_evt_export x;

        memset(&x, 0, sizeof(x));
        x.req = 4294967295u;
        x.phase = PPC_XP_RUN;
        x.done = 4294967295u;
        x.total = 4294967295u;
        ok = ppc_evt_format_export(line, sizeof(line), &x) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_EXPORT &&
             memcmp(&e.u.export_, &x, sizeof(x)) == 0 && exact(line, PPC_EVT_EXPORT);
        x.done = 5;
        x.total = 4;
        check("export.run: written and to write, parsed back; more done than the total is refused at both ends",
              ok && ppc_evt_format_export(line, sizeof(line), &x) < 0 &&
                  ppc_evt_parse("export.run\t1\t5\t4\n", &e) == PPC_EVT_BAD);
        memset(&x, 0, sizeof(x));
        x.req = 9;
        x.phase = PPC_XP_DONE;
        x.done = 1200;
        x.total = 1200;
        x.bytes = 18446744073709551615ull;
        x.omitted = 4294967295u;
        snprintf(x.name, sizeof(x.name), "export-20261215-153000-flow.pcapng");
        ok = ppc_evt_format_export(good, sizeof(good), &x) > 0 &&
             strcmp(good, "export.done\t9\t1200\t1200\t18446744073709551615\t4294967295\texport-20261215-153000-flow.pcapng\n") ==
                 0 &&
             ppc_evt_parse(good, &e) == PPC_EVT_EXPORT && memcmp(&e.u.export_, &x, sizeof(x)) == 0 &&
             exact(good, PPC_EVT_EXPORT);
        snprintf(x.name, sizeof(x.name), "capture-20261215-153000.pcap");
        check("export.done: its file's name, size and what it left out, parsed back; a name the helper does not make is "
              "not sent",
              ok && ppc_evt_format_export(line, sizeof(line), &x) < 0);
        {
            struct damage dm[] = { { 2, "1201" }, { 4, "x" }, { 6, "export-20261215-153000-flow.txt" },
                                   { 6, "../export-1-all.csv" }, { 6, "-" }, { -1, NULL } };

            check("export.done: damaged lines are refused", refused(good, dm, sizeof(dm) / sizeof(dm[0])));
        }
        ok = 1;
        for (i = 0; i < 6; i++) {
            static const char *const codes[] = { "nospace", "io", "empty", "toolarge", "state", "badscope" };

            memset(&x, 0, sizeof(x));
            x.req = 4;
            x.phase = PPC_XP_FAIL;
            snprintf(x.name, sizeof(x.name), "%s", codes[i]);
            ok = ok && ppc_evt_format_export(line, sizeof(line), &x) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_EXPORT &&
                 memcmp(&e.u.export_, &x, sizeof(x)) == 0 && exact(line, PPC_EVT_EXPORT);
        }
        snprintf(x.name, sizeof(x.name), "busy");
        ok = ok && ppc_evt_format_export(line, sizeof(line), &x) < 0 &&
             ppc_evt_parse("export.fail\t4\tbusy\n", &e) == PPC_EVT_BAD;
        x.phase = 3;
        check("export.fail: each of its six codes, parsed back; another code or phase is refused",
              ok && ppc_evt_format_export(line, sizeof(line), &x) < 0);
        check("an unknown EVIDENCE OUT word is ignored, as any unknown word",
              ppc_evt_parse("export.later\t1\n", &e) == PPC_EVT_NONE && ppc_evt_parse("vexpr.later\t1\n", &e) == PPC_EVT_NONE);
    }

    /* ---- names and words ---- */
    check("export names: each scope and extension the helper makes",
          ppc_export_name_ok("export-20261215-153000-all.pcapng") && ppc_export_name_ok("export-20261215-153000-shown.pcap") &&
              ppc_export_name_ok("export-20261215-153000-flow.csv") && ppc_export_name_ok("export-20261215-153000-device.html") &&
              ppc_export_name_ok("export-20261215-153000-finding.pcapng") && ppc_export_name_ok("export-1-time.pcap") &&
              ppc_export_name_ok("export-20261215-153000-2-pinned.csv"));
    check("export names: nothing else",
          !ppc_export_name_ok(NULL) && !ppc_export_name_ok("") && !ppc_export_name_ok("export-") &&
              !ppc_export_name_ok("export-20261215-153000-flow") && !ppc_export_name_ok("export-20261215-153000-flow.txt") &&
              !ppc_export_name_ok("export-20261215-153000-flow.pcapng.json") &&
              !ppc_export_name_ok("export-20261215-153000-FLOW.csv") && !ppc_export_name_ok("export-20261215-153000-.csv") &&
              !ppc_export_name_ok("export--flow.csv") && !ppc_export_name_ok("export-flow.csv") &&
              !ppc_export_name_ok("export-2026a-flow.csv") && !ppc_export_name_ok("export--1-flow.csv") &&
              !ppc_export_name_ok("export-1--flow.csv") && !ppc_export_name_ok("export-1-flows.csv") &&
              !ppc_export_name_ok("../export-1-all.csv") && !ppc_export_name_ok("export-1-all.csv/") &&
              !ppc_export_name_ok("export-1/2-all.csv") && !ppc_export_name_ok("capture-20261215-153000.pcap") &&
              !ppc_export_name_ok("export-12345678901234567890123456789012345678901234567890-all.pcapng"));
    check("the words of scopes, formats and tables; \"?\" past the last",
          strcmp(ppc_export_scope_word(PPC_XS_ALL), "ALL") == 0 && strcmp(ppc_export_scope_word(PPC_XS_PINNED), "PINNED") == 0 &&
              strcmp(ppc_export_scope_word(PPC_XS_COUNT), "?") == 0 &&
              strcmp(ppc_export_format_word(PPC_XF_PCAPNG), "PCAPNG") == 0 &&
              strcmp(ppc_export_format_word(PPC_XF_REPORT), "REPORT") == 0 &&
              strcmp(ppc_export_format_word(PPC_XF_COUNT), "?") == 0 &&
              strcmp(ppc_export_table_word(PPC_XT_FLOWS), "FLOWS") == 0 &&
              strcmp(ppc_export_table_word(PPC_XT_PORT), "PORT") == 0 && strcmp(ppc_export_table_word(99), "?") == 0);
    check("the SERVICES table, added after PORT: its word, and `export ... 5` carries it",
          PPC_XT_SERVICES == 5 && strcmp(ppc_export_table_word(PPC_XT_SERVICES), "SERVICES") == 0 &&
              ppc_cmd_parse("export 9 0 2 5 0 0 0 - -", &c) == PPC_CMD_EXPORT && c.xs.table == PPC_XT_SERVICES);
    check("RECORDER's tables, added after SERVICES: their words, and `export ... 6` and `7` carry them",
          PPC_XT_HISTORY == 6 && PPC_XT_EVENTS == 7 && PPC_XT_COUNT == 8 &&
              strcmp(ppc_export_table_word(PPC_XT_HISTORY), "HISTORY") == 0 &&
              strcmp(ppc_export_table_word(PPC_XT_EVENTS), "EVENTS") == 0 &&
              ppc_cmd_parse("export 9 0 2 6 0 0 0 - -", &c) == PPC_CMD_EXPORT && c.xs.table == PPC_XT_HISTORY &&
              ppc_cmd_parse("xcount 9 0 2 7 0 0 0 - -", &c) == PPC_CMD_XCOUNT && c.xs.table == PPC_XT_EVENTS &&
              ppc_cmd_parse("export 9 0 2 8 0 0 0 - -", &c) == PPC_CMD_BAD);
    printf("     widest export command: %zu bytes\n", w_cmd);
}

/* ---- RECORDER (protocol 14) ------------------------------------------------------------- */

/* An event line and the kind it is: parsed back to the same struct, refused
 * with a field more or a field less, and with any one field made a word. */
static int rec_line(const char *line, enum ppc_evt_kind want, const void *part, size_t size)
{
    char m[PPC_LINE_MAX + 16];
    struct ppc_evt e;
    const char *t;
    int ok = ppc_evt_parse(line, &e) == want && memcmp(&e.u, part, size) == 0;

    snprintf(m, sizeof(m), "%.*s\t1\n", (int)strlen(line) - 1, line);
    ok = ok && ppc_evt_parse(m, &e) == PPC_EVT_BAD;
    snprintf(m, sizeof(m), "%.*s\n", (int)(strrchr(line, '\t') - line), line);
    ok = ok && ppc_evt_parse(m, &e) == PPC_EVT_BAD;
    for (t = strchr(line, '\t'); t; t = strchr(t + 1, '\t')) {
        const char *end = strpbrk(t + 1, "\t\n");
        enum ppc_evt_kind k;

        snprintf(m, sizeof(m), "%.*s\t%s%s", (int)(t - line), line, "~/x", end);
        k = ppc_evt_parse(m, &e);
        /* an event's a and b are free text: any printable word is one */
        ok = ok && (k == PPC_EVT_BAD || (want == PPC_EVT_HIST_EVT && k == want));
    }
    return ok;
}

static void test_recorder(void)
{
    char l[PPC_LINE_MAX];
    char b[64];
    struct ppc_cmd c;
    struct ppc_evt e;
    struct ppc_evt_rec rc;
    struct ppc_evt_rec_info ri;
    struct ppc_evt_rec_window rw;
    struct ppc_evt_hist_head hh;
    struct ppc_evt_hist_col hc;
    struct ppc_evt_hist_evt he;
    struct ppc_evt_hist_flow hf;
    unsigned i;
    int part;
    int ok;

    ok = ppc_cmd_format_start_rec(l, sizeof(l), "eth0", 0, PPC_CFILTER_ALL, 28800, 1024, PPC_REC_ROLL) > 0 &&
         strcmp(l, "start\teth0\theaders\t0\tall\t28800\trec\t1024\troll") == 0 && ppc_cmd_parse(l, &c) == PPC_CMD_START &&
         c.rec && c.rec_roll == PPC_REC_ROLL && c.rec_budget_mib == 1024 && c.limit_s == 28800 && !c.air &&
         c.keep == PPC_KEEP_HEADERS;
    ok = ok && ppc_cmd_parse("start eth0 headers 0 all 900", &c) == PPC_CMD_START && !c.rec && !c.promisc;
    ok = ok && ppc_cmd_format_start_rec(l, sizeof(l), "eth0", 1, PPC_CFILTER_ALL, 600, 64, PPC_REC_STOP) > 0 &&
         ppc_cmd_parse(l, &c) == PPC_CMD_START && c.rec && c.promisc && c.keep == PPC_KEEP_HEADERS;
    check("start ... rec: what it records with; an ordinary start has none of it", ok);
    {
        static const char *const bad[] = {
            "start eth0 full 0 all 3600 rec 256 roll",     "start eth0 full 1 all 3600 rec 256 roll",
            "start eth0 headers 0 all 0 rec 256 roll",     "start eth0 headers 0 all 59 rec 256 roll",
            "start eth0 headers 0 all 86401 rec 256 roll", "start eth0 headers 0 all 3600 rec 63 roll",
            "start eth0 headers 0 all 3600 rec 4097 stop", "start eth0 headers 0 all 3600 rec 256 keep",
            "start eth0 headers 0 all 3600 rec 256",       "start eth0 headers 0 all 3600 rec",
            "start eth0 headers 0 all 3600 air 256 roll",  "start eth0 headers 0 all 3600 rec 256 roll 1",
        };

        for (i = 0, ok = 1; i < sizeof(bad) / sizeof(bad[0]); i++) {
            ok = ok && ppc_cmd_parse(bad[i], &c) == PPC_CMD_BAD;
        }
        ok = ok && ppc_cmd_format_start_rec(l, sizeof(l), "eth0", 0, PPC_CFILTER_ALL, 0, 256, PPC_REC_STOP) < 0 &&
             ppc_cmd_format_start_rec(l, sizeof(l), "eth0", 0, PPC_CFILTER_ALL, 60, 63, PPC_REC_STOP) < 0 &&
             ppc_cmd_format_start_rec(l, sizeof(l), "eth0", 0, PPC_CFILTER_ALL, 60, 64, PPC_REC_FULLS) < 0;
        check("a recording of FULL, without an end, or past its limits is no command", ok);
    }
    ok = ppc_cmd_format_hopen(l, sizeof(l), "recording-20261216-081500") > 0 && ppc_cmd_parse(l, &c) == PPC_CMD_HOPEN &&
         strcmp(c.rec_name, "recording-20261216-081500") == 0 &&
         ppc_cmd_format_hwindow(l, sizeof(l), "recording-0007", 60000, 180000, 4711) > 0 &&
         ppc_cmd_parse(l, &c) == PPC_CMD_HWINDOW && c.h_from == 60000 && c.h_to == 180000 && c.seq == 4711 &&
         ppc_cmd_format_hist(l, sizeof(l), 3, 0, 3600000, 96) > 0 && ppc_cmd_parse(l, &c) == PPC_CMD_HIST && c.req == 3 &&
         c.h_n == 96 && ppc_cmd_format_hevents(l, sizeof(l), 4, 0, 3600000, 32) > 0 &&
         ppc_cmd_parse(l, &c) == PPC_CMD_HEVENTS && c.h_skip == 32 && ppc_cmd_format_hflows(l, sizeof(l), 5, 0, 60000) > 0 &&
         ppc_cmd_parse(l, &c) == PPC_CMD_HFLOWS && c.req == 5 && c.h_to == 60000;
    check("hopen, hwindow, hist, hevents, hflows: there and back", ok);
    ok = ppc_cmd_parse("hopen ../etc", &c) == PPC_CMD_BAD && ppc_cmd_parse("hopen capture-20261216-081500", &c) == PPC_CMD_BAD &&
         ppc_cmd_parse("hwindow recording-1 5 5 0", &c) == PPC_CMD_BAD && ppc_cmd_parse("hist 1 0 10 0", &c) == PPC_CMD_BAD &&
         ppc_cmd_parse("hist 1 0 10 121", &c) == PPC_CMD_BAD && ppc_cmd_parse("hflows 1 9 3", &c) == PPC_CMD_BAD &&
         ppc_cmd_parse("hevents 1 0 10", &c) == PPC_CMD_BAD && ppc_cmd_parse("history 1", &c) == PPC_CMD_NONE &&
         ppc_cmd_format_hopen(l, sizeof(l), "recording-") < 0;
    check("a folder that is no recording's, an empty stretch, too many columns: refused", ok);

    ok = ppc_rec_name_ok("recording-20261216-081500") && ppc_rec_name_ok("recording-20261216-081500-2") &&
         ppc_rec_name_ok("recording-0001") && !ppc_rec_name_ok("recording-") && !ppc_rec_name_ok("recording--1") &&
         !ppc_rec_name_ok("recording-1-") && !ppc_rec_name_ok("recording-1/2") && !ppc_rec_name_ok("recording-1.a") &&
         !ppc_rec_name_ok(".recording-1") && !ppc_rec_name_ok(NULL) &&
         !ppc_rec_name_ok("recording-1111111111111111111111111111111111111111");
    ok = ok && strcmp(ppc_rec_seg_name(42, b, sizeof(b)), "seg-000042.pcapng") == 0 &&
         ppc_rec_seg_of("seg-000042.pcapng", &part) == 42 && !part &&
         ppc_rec_seg_of(".seg-000042.pcapng.part", &part) == 42 && part && ppc_rec_seg_of("seg-000042.pcapng.part", &part) == 0 &&
         ppc_rec_seg_of(".seg-000042.pcapng", &part) == 0 && ppc_rec_seg_of("seg-42.pcapng", &part) == 0 &&
         ppc_rec_seg_of("seg-0000420.pcapng", &part) == 0 && ppc_rec_seg_of("seg-000000.pcapng", &part) == 0 &&
         ppc_rec_seg_of("journal.psj", &part) == 0 && ppc_rec_seg_of(NULL, &part) == 0 && ppc_rec_seg_of(".", &part) == 0 &&
         ppc_rec_seg_name(1000000, b, sizeof(b))[0] == '\0' && ppc_rec_seg_name(0, b, sizeof(b))[0] == '\0';
    check("the names of a recording, its files and its open file, and nothing else", ok);
    for (i = 0, ok = 1; i < PPC_REC_ENDS; i++) {
        ok = ok && ppc_rec_end_parse(ppc_rec_end_name(i)) == (int)i;
    }
    check("why a recording ended: every word back to its number", ok && ppc_rec_end_parse("later") < 0);

    memset(&rc, 0, sizeof(rc));
    rc.phase = PPC_RECP_FAILED;
    rc.roll = PPC_REC_ROLL;
    rc.why = PPC_REC_END_INTERRUPTED;
    snprintf(rc.name, sizeof(rc.name), "recording-20261216-081500-1234567890123");
    rc.elapsed_ms = rc.limit_s = rc.segs = rc.segs_gone = rc.segs_protected = rc.kept_from_ms = UINT32_MAX;
    rc.budget = rc.bytes_kept = rc.bytes_written = rc.free_bytes = UINT64_MAX;
    rc.packets_kept = rc.packets_written = rc.packets_unwritten = UINT64_MAX;
    rc.behind = 1000;
    check("rec: the widest fits its line, back whole, exactly its fields",
          ppc_evt_format_rec(l, sizeof(l), &rc) > 0 && rec_line(l, PPC_EVT_REC, &rc, sizeof(rc)));
    rc.behind = 1001;
    check("rec: more than all of the queue is refused", ppc_evt_format_rec(l, sizeof(l), &rc) < 0);
    memset(&ri, 0, sizeof(ri));
    ri.start_wall_s = 1797408900;
    ri.dur_ms = 28800000;
    snprintf(ri.iface, sizeof(ri.iface), "eth0");
    ri.cfilter = PPC_CFILTER_NOSELF;
    ri.live = ri.recovered = ri.losses_known = 1;
    ri.seen = ri.lost = ri.shed = ri.held = UINT64_MAX;
    ri.marks = ri.events = ri.events_lost = ri.salvaged_packets = ri.cut_bytes = ri.missing = UINT32_MAX;
    check("rec.info: the same", ppc_evt_format_rec_info(l, sizeof(l), &ri) > 0 && rec_line(l, PPC_EVT_REC_INFO, &ri, sizeof(ri)));
    memset(&rw, 0, sizeof(rw));
    rw.from_ms = 60000;
    rw.to_ms = 90000;
    rw.packets = 65536;
    rw.files = 3;
    rw.seq = 12;
    rw.cut = 1;
    rw.state = PPC_HS_PARTLY;
    check("rec.window: the same",
          ppc_evt_format_rec_window(l, sizeof(l), &rw) > 0 && rec_line(l, PPC_EVT_REC_WINDOW, &rw, sizeof(rw)));
    memset(&hh, 0, sizeof(hh));
    hh.req = 9;
    hh.to_ms = 86400000;
    hh.cols = PPC_HIST_COLS;
    hh.dur_ms = 86400000;
    hh.bucket_ms = 10000;
    check("hist.begin: the same", ppc_evt_format_hist_begin(l, sizeof(l), &hh) > 0 && rec_line(l, PPC_EVT_HIST_BEGIN, &hh, sizeof(hh)));
    memset(&hc, 0, sizeof(hc));
    hc.req = hc.frames = hc.peak_bps = hc.lost = hc.unwritten = hc.findings = hc.events = UINT32_MAX;
    hc.i = PPC_HIST_COLS - 1u;
    hc.bytes = UINT64_MAX;
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        hc.cls_bytes[i] = UINT64_MAX - i;
    }
    hc.marks = hc.warns = hc.flags = 255;
    hc.state = PPC_HS_KEPT;
    check("hist.col: the widest fits, every class in its place",
          ppc_evt_format_hist_col(l, sizeof(l), &hc) > 0 && rec_line(l, PPC_EVT_HIST_COL, &hc, sizeof(hc)));
    memset(&he, 0, sizeof(he));
    he.req = 1;
    he.i = 31;
    he.src = 2;
    he.kind = PPC_PK_NBR_CHANGED;
    he.sev = PPC_NS_WARN;
    he.state = PPC_HS_SUMMARY;
    he.id = 5;
    he.t_ms = 777;
    he.first_ms = 700;
    he.count = 3;
    he.seq = 4711;
    he.seq2 = 4000;
    he.value = INT64_MIN + 1;
    snprintf(he.a, sizeof(he.a), "Gi1/0/15");
    snprintf(he.b, sizeof(he.b), "withheld");
    snprintf(he.mac, sizeof(he.mac), "00:00:5e:00:53:01");
    check("hist.evt: an event, its texts and a negative value",
          ppc_evt_format_hist_evt(l, sizeof(l), &he) > 0 && rec_line(l, PPC_EVT_HIST_EVT, &he, sizeof(he)));
    he.kind = PPC_PK_COUNT;
    ok = ppc_evt_format_hist_evt(l, sizeof(l), &he) > 0 && ppc_evt_parse(l, &e) == PPC_EVT_BAD;
    he.src = 1;
    he.kind = PPC_NK_COUNT;
    ok = ok && ppc_evt_format_hist_evt(l, sizeof(l), &he) > 0 && ppc_evt_parse(l, &e) == PPC_EVT_BAD;
    check("hist.evt: a kind past its source's list is refused, never given another's title", ok);
    memset(&hf, 0, sizeof(hf));
    hf.req = 2;
    hf.id = 9;
    hf.l4 = 6;
    hf.ipv6 = 1;
    hf.a_port = 51514;
    hf.b_port = 443;
    snprintf(hf.a, sizeof(hf.a), "2001:db8::7");
    snprintf(hf.b, sizeof(hf.b), "2001:db8::1");
    hf.bytes_ab = hf.bytes_ba = UINT64_MAX;
    hf.packets = hf.minutes = 60;
    ok = ppc_evt_format_hist_flow(l, sizeof(l), &hf) > 0 && rec_line(l, PPC_EVT_HIST_FLOW, &hf, sizeof(hf));
    hf.ipv6 = 0;
    ok = ok && ppc_evt_format_hist_flow(l, sizeof(l), &hf) < 0;
    hf.ipv6 = 1;
    hf.b[0] = '\0';
    check("hist.flow: ends of its own version, none empty", ok && ppc_evt_format_hist_flow(l, sizeof(l), &hf) < 0);
    ok = ppc_evt_format_hist_end(l, sizeof(l), 7) > 0 && ppc_evt_parse(l, &e) == PPC_EVT_HIST_END && e.u.hist_head.req == 7 &&
         ppc_evt_format_hist_evts_end(l, sizeof(l), 8, 2048) > 0 && ppc_evt_parse(l, &e) == PPC_EVT_HIST_EVTS_END &&
         e.u.hist_total.total == 2048 && ppc_evt_format_hist_flows_end(l, sizeof(l), 9, 60) > 0 &&
         ppc_evt_parse(l, &e) == PPC_EVT_HIST_FLOWS_END && e.u.hist_total.req == 9;
    check("the ends of the three answers", ok && ppc_evt_parse("hist.later\t1\n", &e) == PPC_EVT_NONE &&
                                               ppc_evt_parse("rec.later\t1\n", &e) == PPC_EVT_NONE);
    ok = ppc_evt_format_state(l, sizeof(l), PPC_STATE_STOPPED, PPC_REASON_STORAGE, "eth0", 0, 1) > 0 &&
         ppc_evt_parse(l, &e) == PPC_EVT_STATE && e.u.state.reason == PPC_REASON_STORAGE;
    check("state: a recording's storage ended the capture", ok);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    test_commands();
    test_events();
    test_presets();
    test_list_and_inspector();
    test_evidence();
    test_intel();
    test_port();
    test_flow();
    test_evidence_out();
    test_recorder();
    printf("ppc_proto_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
