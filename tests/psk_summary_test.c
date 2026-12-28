/*
 * PacketShark's session summary after STOP (apps/packetshark/psk_summary.c,
 * R1.1) and the model's side of the session record's line (protocol 9).
 *
 * What is checked: each line of an Ethernet capture, an AIR capture, an
 * empty one and one with losses; a loss is a warning and its share is
 * rounded up, never to 0.0% while a frame was lost; AIR names no finding
 * and says devices appear by pseudonym; the RECORD line before SAVE, while
 * saving, once written and when not written; the record line of the
 * protocol is taken only with a name the helper could have made, and a new
 * save forgets the last one's record; no line ever says every frame was
 * seen, and LIMITS says where a loss is not counted (R3): before the
 * capture for an interface, the radio and driver for AIR, nowhere for a
 * replay.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_model.h"
#include "psk_summary.h"

#include <stdio.h>
#include <string.h>

static int failed;

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failed++;
    }
}

static unsigned apply(struct psk_model *m, const char *line)
{
    struct ppc_evt e;

    ppc_evt_parse(line, &e);
    return psk_model_apply(m, &e, 0);
}

static int clean(const struct psk_sum *s)
{
    unsigned i;

    for (i = 0; i < PSK_SUM_LINES; i++) {
        const char *p;

        if (!s->caption[i][0] || !s->text[i][0]) {
            return 0;
        }
        for (p = s->text[i]; *p; p++) {
            if (*p == '\t' || *p == '\n') {
                return 0;
            }
        }
    }
    return 1;
}

static void stopped(struct psk_model *m)
{
    psk_model_init(m);
    m->state = PPC_STATE_STOPPED;
    m->reason = PPC_REASON_USER;
    m->c.elapsed_ms = 253000;
    m->c.seen = 48417;
    m->c.first_seq = 1;
    m->c.last_seq = 48417;
}

int main(void)
{
    static struct psk_model m;
    struct psk_sum s;
    struct psk_sum_setup set = { false, PPC_CFILTER_ALL, false, false, NULL };
    char line[PPC_LINE_MAX];

    /* Ethernet, every frame seen */
    stopped(&m);
    m.have_net = true;
    m.nt.hosts = 14;
    m.nt.dhcp_servers = 1;
    m.nt.events_warn = 2;
    m.nt.events_note = 1;
    m.c.sig[0] = 30;
    m.c.sig[1] = 11;
    m.nmarks = 2;
    m.last_mark.at_ms = 190000;
    psk_summary(&m, &set, &s);
    check("ethernet: every line has a caption and one line of text", clean(&s));
    check("ethernet: duration and why it stopped",
          strcmp(s.text[PSK_SUM_DURATION], "04:13 \xc2\xb7 STOPPED BY YOU") == 0);
    check("ethernet: no loss counted, never every frame seen",
          strcmp(s.text[PSK_SUM_COVERAGE], "NO LOSS COUNTED \xc2\xb7 48 417 PACKETS") == 0 &&
                                            s.sev[PSK_SUM_COVERAGE] == PSK_SEV_OK);
    check("ethernet: devices and DHCP servers",
          strcmp(s.text[PSK_SUM_SEEN], "14 DEVICES \xc2\xb7 1 DHCP SERVER") == 0);
    check("ethernet: findings counted, warnings first, a warning tone",
          strncmp(s.text[PSK_SUM_FINDINGS], "! 2 TO CHECK \xc2\xb7 1 NOTE \xc2\xb7 41 IN PACKETS", 38) == 0 &&
              s.sev[PSK_SUM_FINDINGS] == PSK_SEV_WARN);
    check("ethernet: the marks", strcmp(s.text[PSK_SUM_MARKS], "2 MARKS \xc2\xb7 THE NEWEST AT 03:10") == 0);
    check("ethernet: the limits", strcmp(s.text[PSK_SUM_LIMITS], "SWITCH PORT VIEW \xc2\xb7 LOSS BEFORE CAPTURE NOT COUNTED \xc2\xb7 HEADERS ONLY") == 0);
    check("ethernet: before SAVE, what SAVE writes",
          strcmp(s.text[PSK_SUM_RECORD], "ON SAVE: THE CAPTURE (PCAPNG) AND THIS SUMMARY (JSON)") == 0);

    {
        unsigned k;
        int every = 0;

        for (k = 0; k < PSK_SUM_LINES; k++) {
            every |= strstr(s.text[k], "EVERY") != NULL || strstr(s.text[k], "ALL FRAMES") != NULL;
        }
        check("no line claims every frame was seen (R3)", !every);
    }

    /* losses, counting only, HOLD, a filter, packets gone */
    m.c.kdrop = 1;
    m.c.shed = 5;
    m.c.held = 300;
    m.c.first_seq = 1205;
    set.cfilter = PPC_CFILTER_NAMES;
    psk_summary(&m, &set, &s);
    check("loss: one frame of 48 418 is never 0.0%, and it is a warning",
          strcmp(s.text[PSK_SUM_COVERAGE],
                 "! 1 LOST (0.1%) \xc2\xb7 5 COUNTED ONLY \xc2\xb7 300 HELD \xc2\xb7 48 417 PACKETS") == 0 &&
              s.sev[PSK_SUM_COVERAGE] == PSK_SEV_WARN);
    check("limits: the filter and the packets that left the buffer",
          strcmp(s.text[PSK_SUM_LIMITS],
                 "SWITCH PORT VIEW \xc2\xb7 LOSS BEFORE CAPTURE NOT COUNTED \xc2\xb7 HEADERS ONLY \xc2\xb7 FILTER DNS AND DHCP \xc2\xb7 1 204 LEFT THE BUFFER") == 0);
    set.cfilter = PPC_CFILTER_ALL;

    /* SAVE and the record's line (protocol 9) */
    apply(&m, "saved\trun\t0\t100\t24\tcapture-20261201-101500.pcap");
    psk_summary(&m, &set, &s);
    check("saving: the record is written with the capture",
          m.rec == PSK_SAVE_NONE && strcmp(s.text[PSK_SUM_RECORD], "WRITTEN WITH THE CAPTURE") == 0);
    ppc_evt_format_record(line, sizeof(line), 1, 17163, "capture-20261201-101500.json");
    check("the record line is SAVE's", apply(&m, line) == PSK_CHANGED_SAVE);
    apply(&m, "saved\tdone\t100\t100\t9000\tcapture-20261201-101500.pcap");
    psk_summary(&m, &set, &s);
    {
        char want[96];
        char sz[24];

        snprintf(want, sizeof(want), "capture-20261201-101500.json \xc2\xb7 %s", psk_fmt_bytes(17163, sz, sizeof(sz)));
        check("saved: the record's name and size",
              m.rec == PSK_SAVE_DONE && strcmp(s.text[PSK_SUM_RECORD], want) == 0 && s.sev[PSK_SUM_RECORD] == PSK_SEV_OK);
    }
    apply(&m, "saved\trun\t0\t100\t24\tcapture-20261201-101501.pcap");
    check("a new save forgets the last one's record", m.rec == PSK_SAVE_NONE && m.rec_name[0] == '\0');
    ppc_evt_format_record(line, sizeof(line), 0, 0, "nospace");
    apply(&m, line);
    apply(&m, "saved\tdone\t100\t100\t9000\tcapture-20261201-101501.pcap");
    psk_summary(&m, &set, &s);
    check("not written: why, and that the capture is saved",
          m.rec == PSK_SAVE_FAILED &&
              strcmp(s.text[PSK_SUM_RECORD], "! NOT WRITTEN: NOT ENOUGH FREE STORAGE \xc2\xb7 THE CAPTURE IS SAVED") == 0 &&
              s.sev[PSK_SUM_RECORD] == PSK_SEV_WARN);
    apply(&m, "saved\trun\t0\t100\t24\tcapture-20261201-101502.pcap");
    apply(&m, "record\tdone\t100\t../../etc/shadow");
    check("a record name the helper would not make is never shown", m.rec == PSK_SAVE_FAILED && m.rec_name[0] == '\0');
    check("a record line that does not parse is refused",
          apply(&m, "record\tmaybe\t1\tcapture-1.json") == 0 && apply(&m, "record\tdone\tx\tcapture-1.json") == 0);

    /* AIR */
    stopped(&m);
    m.air = true;
    m.plan.n = 3;
    m.at.bss = 6;
    m.at.sta = 12;
    m.at.joins = 55;
    m.at.leaves = 19;
    psk_summary(&m, &set, &s);
    check("air: networks and devices by pseudonym",
          strcmp(s.text[PSK_SUM_SEEN], "6 NETWORKS \xc2\xb7 12 DEVICES BY PSEUDONYM") == 0);
    check("air: the facts about access points counted, no verdict (ADR-016 amendment 17)",
          strcmp(s.text[PSK_SUM_FINDINGS], "0 ABOUT ACCESS POINTS \xc2\xb7 55 JOINS \xc2\xb7 19 LEAVES") == 0);
    check("air: one channel at a time, radio and driver loss not counted, devices by pseudonym, headers only",
          strcmp(s.text[PSK_SUM_LIMITS], "ONE CHANNEL AT A TIME \xc2\xb7 RADIO AND DRIVER LOSS NOT COUNTED \xc2\xb7 DEVICES BY PSEUDONYM \xc2\xb7 HEADERS ONLY") == 0);

    /* empty, simulated, FULL */
    psk_model_init(&m);
    m.state = PPC_STATE_STOPPED;
    m.reason = PPC_REASON_END;
    set.full = true;
    set.simulated = true;
    psk_summary(&m, &set, &s);
    check("empty: every line is there", clean(&s));
    check("empty: a replay that ended, no packet, no mark, nothing analysed",
          strcmp(s.text[PSK_SUM_DURATION], "00:00 \xc2\xb7 THE REPLAYED FILE ENDED") == 0 &&
              strcmp(s.text[PSK_SUM_COVERAGE], "NO LOSS COUNTED \xc2\xb7 0 PACKETS") == 0 &&
              strcmp(s.text[PSK_SUM_MARKS], "NONE") == 0 && strcmp(s.text[PSK_SUM_SEEN], "NOT ANALYZED") == 0 &&
              strcmp(s.text[PSK_SUM_FINDINGS], "NONE") == 0);
    check("empty: simulated, no interface or radio to lose in, and FULL keeps more than headers",
          strcmp(s.text[PSK_SUM_LIMITS], "REPLAYED OR SIMULATED") == 0);
    check("record failure words", strcmp(psk_record_fail_text("toolarge"), "IT WOULD BE TOO LARGE") == 0 &&
                                      strcmp(psk_record_fail_text("io"), "IT COULD NOT BE WRITTEN") == 0 &&
                                      strcmp(psk_record_fail_text(NULL), "IT COULD NOT BE WRITTEN") == 0);
    /* R5: a reopened capture - how it was made and seen is the record's */
    {
        struct ppc_evt_reopened ro;

        stopped(&m);
        m.c.seen = 3000;
        m.have_net = true;
        m.nt.hosts = 9;
        m.nt.dhcp_servers = 1;
        memset(&ro, 0, sizeof(ro));
        snprintf(ro.name, sizeof(ro.name), "capture-20261201-101500.pcap");
        set.full = false;
        set.simulated = false;
        set.reopened = true;
        set.ro = NULL;
        psk_summary(&m, &set, &s);
        check("reopen: while the file is read, the record line says so",
              strcmp(s.text[PSK_SUM_RECORD], "READING THE SAVED CAPTURE") == 0 &&
                  strcmp(s.text[PSK_SUM_DURATION], "READING THE FILE") == 0);
        ro.rec = 1;
        ro.version = 2;
        ro.keep = PPC_KEEP_FULL;
        ro.losses_known = 1;
        ro.frames_lost = 12;
        ro.counted_only = 3;
        ro.marks = 2;
        ro.duration_ms = 253000;
        ro.stopped_by = PPC_REASON_USER;
        ro.records_expired = 1204;
        set.ro = &ro;
        psk_summary(&m, &set, &s);
        check("reopen: every line has a caption and one line of text", clean(&s));
        check("reopen: the duration and why it stopped are the record's",
              strcmp(s.text[PSK_SUM_DURATION], "04:13 \xc2\xb7 STOPPED BY YOU") == 0);
        check("reopen: the losses are the record's, a warning, and the file's packets",
              strcmp(s.text[PSK_SUM_COVERAGE], "! 12 LOST \xc2\xb7 3 COUNTED ONLY \xc2\xb7 3 000 PACKETS IN THE FILE") == 0 &&
                  s.sev[PSK_SUM_COVERAGE] == PSK_SEV_WARN);
        check("reopen: the marks are listed from the record, not replayed",
              strcmp(s.text[PSK_SUM_MARKS], "2 IN THE RECORD \xc2\xb7 NOT REPLAYED") == 0);
        check("reopen: the limits say it is a file, FULL, what was not counted, what left the buffer, no direction",
              strcmp(s.text[PSK_SUM_LIMITS], "REOPENED FROM A FILE \xc2\xb7 FULL \xc2\xb7 LOSS BEFORE CAPTURE NOT COUNTED \xc2\xb7 "
                                             "1 204 LEFT THE BUFFER BEFORE SAVE \xc2\xb7 DIRECTION NOT KNOWN") == 0);
        check("reopen: the record read, its schema and the file's name",
              strcmp(s.text[PSK_SUM_RECORD], "RECORD READ (SCHEMA 2) \xc2\xb7 capture-20261201-101500.pcap") == 0 &&
                  s.sev[PSK_SUM_RECORD] == PSK_SEV_OK);
        ro.frames_lost = 0;
        ro.counted_only = 0;
        ro.losses_known = 0;
        psk_summary(&m, &set, &s);
        check("reopen: losses the record did not know are never NO LOSS COUNTED",
              strncmp(s.text[PSK_SUM_COVERAGE], "! LOSSES NOT KNOWN", 18) == 0 && s.sev[PSK_SUM_COVERAGE] == PSK_SEV_WARN);
        memset(&ro, 0, sizeof(ro));
        snprintf(ro.name, sizeof(ro.name), "capture-0003.pcap");
        ro.rec = 0;
        ro.keep = PPC_REOPEN_KEEP_UNKNOWN;
        psk_summary(&m, &set, &s);
        check("reopen without a record: nothing of how it was made or seen is made up",
              strcmp(s.text[PSK_SUM_DURATION], "NOT KNOWN WITHOUT ITS RECORD") == 0 &&
                  strcmp(s.text[PSK_SUM_COVERAGE], "NOT KNOWN WITHOUT ITS RECORD \xc2\xb7 3 000 PACKETS IN THE FILE") == 0 &&
                  strcmp(s.text[PSK_SUM_MARKS], "NOT KNOWN") == 0 && strstr(s.text[PSK_SUM_LIMITS], "STORED BYTES NOT KNOWN") &&
                  strcmp(s.text[PSK_SUM_RECORD], "! NO RECORD BESIDE IT \xc2\xb7 capture-0003.pcap") == 0 &&
                  s.sev[PSK_SUM_RECORD] == PSK_SEV_WARN);
        {
            char w[96];

            check("reopen: each way a record is not read has its words",
                  strcmp(psk_reopen_record_text(3, 9, w, sizeof(w)), "RECORD OF A NEWER SCHEMA (9): NOT READ") == 0 &&
                      strstr(psk_reopen_record_text(4, 0, w, sizeof(w)), "ANOTHER CAPTURE'S") &&
                      strstr(psk_reopen_record_text(5, 0, w, sizeof(w)), "DOES NOT MATCH") &&
                      strstr(psk_reopen_record_text(2, 0, w, sizeof(w)), "DAMAGED"));
        }
        set.reopened = false;
        set.ro = NULL;
    }
    printf("psk_summary_test: %d failure(s)\n", failed);
    return failed > 0;
}
