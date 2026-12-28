/*
 * A saved capture's record, read back (core/pocketpcap/ppc_reread.c; R5;
 * docs/apps/packetshark/REOPEN.md; ADR-016 amendment 6, accepted 2026-12-02).
 *
 * What is checked: a record the writer made reads back with its figures,
 * with its flows object too (schema 4); a version 4, 3, 2 or 1 record reads
 * too; schema 5 names its capture's format, which must be the file's
 * (.pcapng or .pcap, EVIDENCE OUT); a newer version, another
 * capture's record, text that is not JSON, JSON cut short, a field of the
 * wrong type or out of its form, and a record larger than any can be are
 * each said for what they are, and nothing of them is kept; an interface
 * that is not a plain name and a time not of the UTC form are dropped, not
 * passed on; a record whose packets or size are not the file's is a
 * mismatch; the protocol's line round-trips.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_flow.h"
#include "pocketpcap/ppc_proto.h"
#include "pocketpcap/ppc_report.h"
#include "pocketpcap/ppc_reread.h"
#include "pocketpcap/ppc_source.h"
#include "pocketpcap/ppc_stats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;
static int checks;
static char buf[PPC_REPORT_MAX + 1024];
static char work[PPC_REPORT_MAX + 1024];

static void check(const char *what, int ok)
{
    checks++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failed++;
    }
}

/* The capture's format the records below are written for: classic pcap,
 * whose names the checks use, unless a check says otherwise (schema 5). */
static unsigned w_format = PPC_XF_PCAP;

static int written(void)
{
    static struct ppc_stats st;
    struct ppc_report_in in;

    ppc_stats_init(&st);
    st.seen = 1500;
    st.kdrop = 12;
    st.shed = 3;
    st.held = 40;
    memset(&in, 0, sizeof(in));
    in.format = w_format;
    in.stem = "capture-20261201-101500";
    in.version = "0.5.0";
    in.build = "r5test";
    in.iface = "eth0";
    in.speed = 100;
    in.keep = PPC_KEEP_FULL;
    in.cfilter = PPC_CFILTER_ALL;
    in.clock_set = 1;
    in.start_wall_s = 1796119200; /* 2026-12-01T10:00:00Z */
    in.stop_wall_s = 1796119260;
    in.duration_ms = 60000;
    in.reason = PPC_REASON_USER;
    in.losses_known = 1;
    in.in_file = 1488;
    in.pcap_bytes = 900000;
    in.st = &st;
    return ppc_report_write(&in, buf, sizeof(buf));
}

/* The same record with a flows object: FLOW fed two seconds of the
 * synthetic source. */
static struct ppc_flow *flows_fed(void)
{
    static uint8_t b[2048];
    struct ppc_flow *fl = ppc_flow_new();
    uint32_t i;

    for (i = 0; fl && i < 2000; i++) {
        struct ppc_frame f = { b, 0, 0, 0, PPC_PKT_UNKNOWN };
        struct ppc_record r;
        uint32_t pay;

        f.cap_len = f.wire_len = ppc_synth_frame(i, 1, b);
        pay = ppc_decode(&f, &r);
        r.rel_ns = (uint64_t)i * 1000000u;
        ppc_flow_frame(fl, &r, b, f.cap_len, pay, i + 1u);
        if (i % 1000u == 999u) {
            ppc_flow_tick(fl, r.rel_ns);
        }
    }
    return fl;
}

static int written_with_flows(void)
{
    static struct ppc_stats st;
    struct ppc_report_in in;
    struct ppc_flow *fl = flows_fed();
    int n;

    ppc_stats_init(&st);
    st.seen = 1500;
    st.kdrop = 12;
    st.shed = 3;
    st.held = 40;
    memset(&in, 0, sizeof(in));
    in.format = w_format;
    in.stem = "capture-20261201-101500";
    in.version = "0.5.0";
    in.build = "r5test";
    in.iface = "eth0";
    in.speed = 100;
    in.keep = PPC_KEEP_FULL;
    in.cfilter = PPC_CFILTER_ALL;
    in.clock_set = 1;
    in.start_wall_s = 1796119200;
    in.stop_wall_s = 1796119260;
    in.duration_ms = 60000;
    in.reason = PPC_REASON_USER;
    in.losses_known = 1;
    in.in_file = 1488;
    in.pcap_bytes = 900000;
    in.st = &st;
    in.flow = fl;
    n = fl ? ppc_report_write(&in, buf, sizeof(buf)) : -1;
    if (fl) {
        ppc_flow_free(fl);
    }
    return n;
}

/* buf with one piece of text replaced, into work. */
static size_t swap(const char *from, const char *to)
{
    const char *at = strstr(buf, from);
    size_t pre;

    if (!at) {
        work[0] = '\0';
        return 0;
    }
    pre = (size_t)(at - buf);
    memcpy(work, buf, pre);
    snprintf(work + pre, sizeof(work) - pre, "%s%s", to, at + strlen(from));
    return strlen(work);
}

int main(void)
{
    struct ppc_reread r;
    struct ppc_evt_reopened o;
    struct ppc_evt e;
    char line[PPC_LINE_MAX];
    int n = written();
    size_t len;

    check("a record is written to read back", n > 0);
    check("it reads back as the capture's own",
          ppc_reread_parse(buf, (size_t)n, "capture-20261201-101500.pcap", &r) == PPC_RR_OK && r.status == PPC_RR_OK &&
              r.version == 6);
    check("its figures: medium, keep, interface, start, why it stopped, duration",
          !r.air && r.keep == PPC_KEEP_FULL && strcmp(r.iface, "eth0") == 0 &&
              strcmp(r.started_utc, "2026-12-01T10:00:00Z") == 0 && r.stopped_by == PPC_REASON_USER &&
              r.duration_ms == 60000);
    check("and how much was seen: lost, known, counted only, held, the file's packets and size",
          r.frames_seen == 1500 && r.frames_lost == 12 && r.losses_known == 1 && r.counted_only == 3 && r.held == 40 &&
              r.capture_packets == 1488 && r.capture_bytes == 900000 && r.marks == 0);
    check("it matches a file of those packets and that size", ppc_reread_matches(&r, 1488, 900000) == 1);
    ppc_reread_parse(buf, (size_t)n, "capture-20261201-101500.pcap", &r);
    check("and not one of other packets: a mismatch, nothing kept",
          ppc_reread_matches(&r, 1487, 900000) == 0 && r.status == PPC_RR_MISMATCH && r.frames_lost == 0 &&
              r.keep == PPC_RR_KEEP_UNKNOWN);

    len = swap("\"schema_version\":6,", "\"schema_version\":5,");
    check("version 5 (no AIR facts) reads", ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_OK &&
                                                r.version == 5);
    len = swap("\"schema_version\":6,", "\"schema_version\":4,");
    check("version 4 (no format: a .pcap) reads", ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_OK &&
                                                    r.version == 4);
    len = swap("\"schema_version\":6,", "\"schema_version\":3,");
    check("version 3 (no flows) reads", ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_OK &&
                                          r.version == 3);
    len = swap("\"schema_version\":6,", "\"schema_version\":2,");
    check("version 2 (no port) reads", ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_OK &&
                                         r.version == 2);
    len = swap("\"schema_version\":6,", "\"schema_version\":1,");
    check("version 1 (no loss scope) reads", ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_OK &&
                                                 r.version == 1);
    len = swap("\"schema_version\":6,", "\"schema_version\":7,");
    check("a newer version is said to be one, and its figures are not taken",
          ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_NEWER && r.version == 7 &&
              r.frames_lost == 0 && r.keep == PPC_RR_KEEP_UNKNOWN);
    {
        /* version 4 with its flows object (FLOW): read as any record, the
         * flows taken for nothing */
        int m = written_with_flows();

        check("a record with its flows reads back the same", m > 0 && strstr(buf, "\"flows\":{") &&
                                                                 ppc_reread_parse(buf, (size_t)m, "capture-20261201-101500.pcap", &r) ==
                                                                     PPC_RR_OK &&
                                                                 r.version == 6 && r.frames_lost == 12);
        n = written();
    }
    /* schema 5 (EVIDENCE OUT): the format it names must be the file's */
    len = swap("\"format\":\"pcap\"}", "\"format\":\"pcapng\"}");
    check("version 5: a record that calls its .pcap pcapng is refused",
          len && ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD && r.version == 0);
    len = swap(",\"format\":\"pcap\"}", "}");
    check("version 5: a record that names no format is refused",
          len && ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    w_format = PPC_XF_PCAPNG;
    {
        int m = written();

        check("version 5: a pcapng's record reads back as its own",
              m > 0 && strstr(buf, "\"capture_file\":\"capture-20261201-101500.pcapng\"") &&
                  ppc_reread_parse(buf, (size_t)m, "capture-20261201-101500.pcapng", &r) == PPC_RR_OK && r.version == 6 &&
                  r.capture_packets == 1488);
        check("version 5: and not as the .pcap of the same stem",
              ppc_reread_parse(buf, (size_t)m, "capture-20261201-101500.pcap", &r) == PPC_RR_OTHER);
        len = swap("\"format\":\"pcapng\"}", "\"format\":\"pcap\"}");
        check("version 5: a pcapng's record that calls it pcap is refused",
              len && ppc_reread_parse(work, len, "capture-20261201-101500.pcapng", &r) == PPC_RR_BAD);
        len = swap("\"schema_version\":6,", "\"schema_version\":4,");
        check("version 4 naming a .pcapng (never written, but well formed) reads",
              len && ppc_reread_parse(work, len, "capture-20261201-101500.pcapng", &r) == PPC_RR_OK && r.version == 4);
    }
    w_format = PPC_XF_PCAP;
    n = written();
    check("another capture's record is not this one's",
          ppc_reread_parse(buf, (size_t)n, "capture-20261201-101501.pcap", &r) == PPC_RR_OTHER);
    check("text that is not JSON", ppc_reread_parse("not json", 8, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    check("JSON cut short", ppc_reread_parse(buf, (size_t)n / 2, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    check("another schema", (len = swap("doors.packetshark.session", "doors.something.else")) &&
                                ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    len = swap("\"frames_lost\":12", "\"frames_lost\":\"12\"");
    check("a figure of the wrong type", len && ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    len = swap("\"frames_lost\":12", "\"frames_lost\":-1");
    check("a negative figure", len && ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    len = swap("\"frames_lost\":12", "\"frames_lost\":1.5");
    check("a fraction", len && ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    len = swap("\"keep\":\"full\"", "\"keep\":\"everything\"");
    check("a word out of its set", len && ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    len = swap("\"capture_file\":\"capture-20261201-101500.pcap\"", "\"capture_file\":\"../../etc/shadow\"");
    check("a capture name the helper does not make",
          len && ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    len = swap("\"interface\":\"eth0\"", "\"interface\":\"eth0;rm -rf\"");
    check("an interface that is not a plain name is dropped, the rest read",
          len && ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_OK && r.iface[0] == '\0');
    len = swap("\"started_utc\":\"2026-12-01T10:00:00Z\"", "\"started_utc\":\"yesterday\"");
    check("a time not of the UTC form is dropped",
          len && ppc_reread_parse(work, len, "capture-20261201-101500.pcap", &r) == PPC_RR_OK && r.started_utc[0] == '\0');
    check("larger than a record can be", ppc_reread_parse(buf, PPC_REPORT_MAX + 1, "capture-20261201-101500.pcap", &r) ==
                                              PPC_RR_TOOLARGE);
    check("nothing at all", ppc_reread_parse(NULL, 0, "capture-20261201-101500.pcap", &r) == PPC_RR_BAD);
    check("the status words round-trip", ppc_rr_parse(ppc_rr_name(PPC_RR_MISMATCH)) == PPC_RR_MISMATCH &&
                                             ppc_rr_parse("whatever") == -1);

    /* protocol 10 */
    ppc_reread_parse(buf, (size_t)n, "capture-20261201-101500.pcap", &r);
    memset(&o, 0, sizeof(o));
    snprintf(o.name, sizeof(o.name), "capture-20261201-101500.pcap");
    o.rec = PPC_RR_OK;
    o.version = r.version;
    o.keep = r.keep;
    o.losses_known = r.losses_known;
    o.stopped_by = r.stopped_by;
    o.frames_lost = r.frames_lost;
    o.counted_only = r.counted_only;
    o.held = r.held;
    o.marks = 2;
    o.duration_ms = r.duration_ms;
    snprintf(o.started_utc, sizeof(o.started_utc), "%s", r.started_utc);
    snprintf(o.iface, sizeof(o.iface), "%s", r.iface);
    check("reopened: formats", ppc_evt_format_reopened(line, sizeof(line), &o) > 0);
    check("and parses back the same",
          ppc_evt_parse(line, &e) == PPC_EVT_REOPENED && e.u.reopened.rec == PPC_RR_OK &&
              e.u.reopened.keep == PPC_KEEP_FULL && e.u.reopened.frames_lost == 12 && e.u.reopened.marks == 2 &&
              strcmp(e.u.reopened.started_utc, "2026-12-01T10:00:00Z") == 0 && strcmp(e.u.reopened.iface, "eth0") == 0 &&
              e.u.reopened.stopped_by == PPC_REASON_USER &&
              strcmp(e.u.reopened.name, "capture-20261201-101500.pcap") == 0);
    memset(&o, 0, sizeof(o));
    snprintf(o.name, sizeof(o.name), "capture-0003.pcap");
    o.rec = PPC_RR_NONE;
    o.keep = PPC_REOPEN_KEEP_UNKNOWN;
    o.air = 1;
    check("without a record: keep unknown, no time, no interface",
          ppc_evt_format_reopened(line, sizeof(line), &o) > 0 && ppc_evt_parse(line, &e) == PPC_EVT_REOPENED &&
              e.u.reopened.rec == PPC_RR_NONE && e.u.reopened.keep == PPC_REOPEN_KEEP_UNKNOWN && e.u.reopened.air &&
              !e.u.reopened.started_utc[0] && !e.u.reopened.iface[0]);
    snprintf(o.name, sizeof(o.name), "../etc/passwd");
    check("a name the helper does not make is never formatted", ppc_evt_format_reopened(line, sizeof(line), &o) < 0);
    check("nor parsed", ppc_evt_parse("reopened\t../x.pcap\tok\t2\tfull\tethernet\t0\t1\t0\t0\t0\t0\t0\t0\t-\tuser\t-",
                                      &e) != PPC_EVT_REOPENED);
    check("reopen: the command takes a saved capture's name only",
          ppc_cmd_format_reopen(line, sizeof(line), "capture-0003.pcap") > 0 &&
              ppc_cmd_format_reopen(line, sizeof(line), "/root/Captures/capture-0003.pcap") < 0);
    printf("ppc_reread_test: %d checks, %d failed\n", checks, failed);
    return failed > 0;
}
