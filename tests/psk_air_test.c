/*
 * PacketShark AIR's words in the app (apps/packetshark/psk_air.c; protocol
 * 8): the channel plans, the model's AIR lines and the NEARBY text, from the
 * protocol's own lines. Stations are shown by pseudonym only, probe names
 * never (ADR-016 amendment 4, rules 24 and 26).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_air.h"
#include "psk_net.h"
#include "psk_model.h"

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

static struct psk_model M;

static unsigned feed(const char *line)
{
    struct ppc_evt e;

    ppc_evt_parse(line, &e);
    return psk_model_apply(&M, &e, 0);
}

/* The facts, as the findings list has them (ADR-016 amendment 17). */
static void test_facts(void)
{
    struct psk_find_entry f[4];
    unsigned n = psk_findings_all(&M, f, 4);

    check("facts: the whole counted, two told, as notes", n == 30 && f[0].src == PSK_FS_AIR && f[0].sev == PSK_SEV_NOTE &&
                                                              f[1].sev == PSK_SEV_NOTE);
    check("facts: one name, two securities, by its name",
          strcmp(f[0].observed, "SAME NAME, OTHER SECURITY") == 0 && strstr(f[0].evidence, "DOORS-LAB") &&
              strstr(f[0].evidence, "OPEN AND WPA2") && strcmp(f[0].ev.mac, "02:d0:0a:00:00:01") == 0);
    check("facts: a changed channel of a hidden network, by its address, how often",
          strstr(f[1].evidence, "02:d0:0a:00:00:03") && strstr(f[1].evidence, "CH 1 TO CH 6") &&
              strstr(f[1].evidence, "3 TIMES") && strstr(f[1].doubt, "RADAR"));
}

int main(void)
{
    struct ppc_air_plan p;
    char b[512];
    char l1[128];
    char l2[160];
    unsigned i;
    int all = 1;

    for (i = 0; i < PSK_AIR_PLANS; i++) {
        all &= psk_air_plan_of(i, &p) == 0 && psk_air_plan_label(i)[0];
    }
    check("every channel plan parses and has a label", all);
    /* A psk-mon0 left by a tuner killed outright is offered for recovery,
     * and nothing else is (rule 27). */
    check("psk-mon0 on the verified driver: offered to recover", psk_air_stale_monitor("psk-mon0", "rtw_8822bu"));
    check("psk-mon0 on another driver, or another name: not offered",
          !psk_air_stale_monitor("psk-mon0", "rtl8189fs") && !psk_air_stale_monitor("mon0", "rtw_8822bu") &&
              !psk_air_stale_monitor("wlan2", "rtw_8822bu") && !psk_air_stale_monitor(NULL, "rtw_8822bu") &&
              !psk_air_stale_monitor("psk-mon0", NULL));
    psk_air_plan_of(0, &p);
    check("the first plan surveys 2.4 and 5 GHz", p.n == 11 && p.chans[0] == 1 && p.chans[10] == 161 && p.width == 20);
    check("one verified driver", psk_air_driver_ok("rtw_8822bu") && !psk_air_driver_ok("rtl8189fs") &&
                                     !psk_air_driver_ok(NULL));

    psk_model_init(&M);
    psk_model_helper_started(&M, 0);
    check("before the medium line: Ethernet's words", strcmp(psk_class_word(0), "TCP") == 0);
    check("medium air <plan>", (feed("medium\tair\t20:250:1,6,36") & PSK_CHANGED_MEDIUM) && M.air && M.plan.n == 3);
    check("then AIR's words", strcmp(psk_class_word(0), "BEACON") == 0 && strcmp(psk_class_word(5), "ENCRYPTED") == 0);
    feed("state\tcapturing\tnone\twlan2\t0\t1");
    feed("air\t6\t12\t0\t0\t900\t353\t84\t51\t551\t109\t240\t210\t8\t32\t0\t0\t0\t0\t5180\t14\t1\t6");
    check("the air line fills the totals", M.have_air && M.at.bss == 6 && M.at.sta == 12 && M.at.cur_freq == 5180);
    check("LIVE's line", psk_air_summary(&M, b, sizeof(b)) == PSK_SEV_OK &&
                             strstr(b, "6 ACCESS POINTS") && strstr(b, "12 STATIONS") && strstr(b, "CH 36"));
    check("the figures", strcmp(psk_air_cell(&M, 0, b, sizeof(b)), "6") == 0 &&
                             strcmp(psk_air_cell(&M, 2, b, sizeof(b)), "CH 36") == 0);
    check("the mix: encrypted share of data", strstr(psk_air_mix(&M, b, sizeof(b)), "88% OF DATA ENCRYPTED") != NULL);
    check("the note says the channels are sampled", strstr(psk_air_note(&M, b, sizeof(b)), "samples") != NULL);

    M.want_air = 5;
    feed("air.begin\t4\t1\t1\t1\t0");
    feed("air.bss\t02:d0:0a:00:00:01\t2412\t1\t6\t-48\t-40\t55\t120\t2\t0\t1\t2\t0\t0\t-\t0\t2\tStale");
    feed("air.end\t4");
    check("an answer to an older request is not taken", !M.have_air_lists);
    feed("air.begin\t5\t2\t1\t1\t30");
    feed("air.bss\t02:d0:0a:00:00:01\t2412\t1\t6\t-48\t-40\t55\t120\t2\t0\t1\t2\t61\t100\t186\t9\t2\tDOORS-LAB");
    feed("air.bss\t02:d0:0a:00:00:03\t2462\t11\t4\t-77\t-74\t61\t107\t2\t3\t1\t2\t9\t9\t-\t0\t3\t-");
    feed("air.sta\t0e:70:a6:82:4b:0c\t02:d0:0a:00:00:01\t2412\t-58\t42\t10939\t6\t4\t1\t0\t2970000\t1");
    feed("air.ch\t5180\t36\t149\t23537\t56\t89\t37\t92968\t805\t-52\t3\t18\t10");
    feed("air.ch\t2412\t1\t149\t23537\t56\t89\t200\t92968\t805\t-52\t7\t-\t0");
    feed("air.fact\t1\t1\t4\t02:d0:0a:00:00:01\t02:d0:0a:00:00:09\t12\t1\t1000\t42000000");
    feed("air.fact\t2\t1\t6\t02:d0:0a:00:00:03\t-\t13\t3\t1000\t42000000");
    check("the whole answer is taken", (feed("air.end\t5") & PSK_CHANGED_AIRLIST) && M.have_air_lists &&
                                           M.airl.nbss == 2 && M.airl.nsta == 1 && M.airl.nch == 2 && M.airl.nfact == 2 &&
                                           M.airl.facts == 30);
    psk_air_bss_lines(&M, 0, l1, sizeof(l1), l2, sizeof(l2));
    check("an access point's lines", strstr(l1, "DOORS-LAB") && strstr(l1, "CH 1") && strstr(l1, "WPA2/3") &&
                                         strstr(l2, "-48 dBm") && strstr(l2, "HEARD 61%") &&
                                         strstr(l2, "SAYS 73% BUSY, 9 STATIONS"));
    psk_air_bss_lines(&M, 1, l1, sizeof(l1), l2, sizeof(l2));
    check("a hidden one says so, and its leaves", strstr(l1, "(HIDDEN NETWORK)") && strstr(l1, "WPA2") &&
                                                      strstr(l2, "3 LEAVES"));
    check("under ten beacons due it is too short to tell; one that says nothing has its stations counted",
          strstr(l2, "TOO SHORT TO TELL") && !strstr(l2, "SAYS") && strstr(l2, "2 STATIONS"));
    psk_air_sta_lines(&M, 0, l1, sizeof(l1), l2, sizeof(l2));
    check("a station by pseudonym, its access point by name", strcmp(l1, "STA-824B0C \xc2\xb7 RANDOMISED MAC") == 0 &&
                                                                  strstr(l2, "WITH DOORS-LAB") && strstr(l2, "6 PROBES"));
    check("its filter is the pseudonym, not a name", strcmp(psk_air_sta_filter(&M, 0), "0e:70:a6:82:4b:0c") == 0);
    psk_air_ch_line(&M, 0, b, sizeof(b));
    check("a channel's line: busy share over listening time", strstr(b, "CH 36") && strstr(b, "~12% BUSY") &&
                                                                   strstr(b, "0.8 S LISTENED"));
    check("and what its access points say, but no share of 37 data frames",
          strstr(b, "10 ACCESS POINTS SAY 7% BUSY") && !strstr(b, "SENT AGAIN"));
    psk_air_ch_line(&M, 1, b, sizeof(b));
    check("a share sent again from a hundred data frames, with their count",
          strstr(b, "4% OF 200 DATA FRAMES SENT AGAIN") && !strstr(b, "SAY"));
    test_facts();
    feed("air\t6\t12\t0\t0\t900\t353\t84\t51\t551\t109\t240\t210\t8\t32\t0\t0\t0\t0\t5180\t14\t2\t6");
    check("a failed tuner is a warning", psk_air_summary(&M, b, sizeof(b)) == PSK_SEV_WARN && strstr(b, "TUNER"));
    psk_model_helper_started(&M, 0);
    check("a new helper: Ethernet's words again", !M.air && strcmp(psk_class_word(0), "TCP") == 0);
    feed("medium\tair\t-");
    check("a replay: AIR without a plan", M.air && M.plan.n == 0 &&
                                              strstr(psk_air_note(&M, b, sizeof(b)), "replayed") != NULL);
    printf("psk_air_test: %d failure(s)\n", failed);
    return failed ? 1 : 0;
}
