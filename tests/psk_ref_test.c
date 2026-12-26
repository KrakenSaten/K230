/*
 * PacketShark's COMPARE in words (apps/packetshark/psk_ref.h): a place's
 * name as typed and as a file has it, the places' list, and the comparison's
 * lines, from the lines the helper sends (protocol 17). No helper, no screen.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "psk_ref.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int failed;
static struct psk_model M;
static struct psk_ref_line L[16];

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}

static uint64_t apply(const char *line)
{
    struct ppc_evt e;

    if (ppc_evt_parse(line, &e) == PPC_EVT_BAD) {
        printf("     bad: %s\n", line);
        return 0;
    }
    return psk_model_apply(&M, &e, 1000);
}

static void names(void)
{
    static const struct {
        const char *typed, *place;
    } ok[] = {
        { "office", "OFFICE" },
        { "  2nd floor  ", "2ND_FLOOR" },
        { "b\xc3\xb8 - \xc3\xa5s", "B\xc3\x98_-_\xc3\x85S" },
        { "Lab  2.etg", "LAB_2.ETG" },
    };
    static const char *const bad[] = { "", "   ", "../x", "a/b", "-x", ".x", "a\"b", "a\tb", "\xe2\x82\xac", "a\xc3",
                                       "abcdefghijklmnopqrstuvwxyz0123456" };
    char p[PPC_REF_PLACE];
    char b[PPC_REF_PLACE];
    unsigned i;

    for (i = 0; i < sizeof(ok) / sizeof(ok[0]); i++) {
        check(ok[i].place, psk_ref_place_from(ok[i].typed, p, sizeof(p)) == 0 && strcmp(p, ok[i].place) == 0);
    }
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        if (psk_ref_place_from(bad[i], p, sizeof(p)) == 0) {
            printf("     taken: %s\n", bad[i]);
            break;
        }
    }
    check("names no file may have are refused", i == sizeof(bad) / sizeof(bad[0]));
    check("and a name reads as it was typed, in capitals", strcmp(psk_ref_place_text("2ND_FLOOR", b, sizeof(b)), "2ND FLOOR") == 0);
}

static void places(void)
{
    struct psk_file f[3];
    uint8_t order[16];
    unsigned n;

    memset(f, 0, sizeof(f));
    check("a reference's file is one", psk_file_of("reference-HOME.json", &f[0]) == 0 && f[0].kind == PSK_FILE_REFERENCE &&
                                           psk_file_of("reference-OFFICE.json", &f[1]) == 0 && psk_file_of("reference-OLD.json", &f[2]) == 0);
    check("another JSON is not", psk_file_of("notes.json", NULL) != 0 && psk_file_of("reference-a/b.json", NULL) != 0);
    psk_model_init(&M);
    n = psk_ref_places(&M, f, 3, 1766750000, L, order, 16);
    check("before the helper answered: listed, and none can be tapped", n == 3 && !L[0].go && !L[1].go && strstr(L[0].why, "READING"));
    apply("ref.item\tHOME\tok\t1766700000\t3600\t0\n");
    apply("ref.item\tOFFICE\tok\t1766600000\t720\t1\n");
    check("a place's answer is news", apply("ref.item\tOLD\tbadfile\t0\t0\t0\n") == PSK_CHANGED_REF);
    n = psk_ref_places(&M, f, 3, 1766750000, L, order, 16);
    check("the same gateway first, and said", n == 3 && order[0] == 1 && strcmp(L[0].text, "OFFICE") == 0 &&
                                                  strcmp(L[0].tag, "SAME GATEWAY") == 0 && L[0].go && strstr(L[0].why, "12 MIN OF CAPTURE"));
    check("another without it", strcmp(L[1].text, "HOME") == 0 && !L[1].tag[0] && L[1].go && strstr(L[1].why, "1 H 0 MIN"));
    check("one that can't be read says so and leads nowhere", !L[2].go && strstr(L[2].why, "can't be read"));
}

static void rows(void)
{
    static const char *const judges[] = { "healthy", "worse", "better", "fault", "problem", "attack", "wrong", "because", "rogue",
                                          "suspicious", "normal" };
    char b[400];
    unsigned n;
    unsigned i;
    unsigned k;
    int said = 0;

    psk_model_init(&M);
    M.ref.state = PSK_REF_ASKED;
    check("nothing until all of it is there", psk_ref_rows(&M, L, 16) == 0 && strstr(psk_ref_rows_note(&M, 0, b, sizeof(b)), "Comparing"));
    apply("ref.begin\tOFFICE\t1766700000\t3600\t720\n");
    apply("ref.row\t0\t1\t0\t0\t900\t410\t12000\t90000\t0\t0\n");
    apply("ref.row\t1\t0\t0\t0\t909\t412\t900\t410\t0\t0\n");
    apply("ref.row\t2\t2\t1\t0\t900\t4\t12\t0\t0\t0\n");
    apply("ref.row\t3\t1\t0\t0\t1\t2\t1\t0\t0\t0\n");
    apply("ref.row\t4\t0\t0\t0\t0\t0\t0\t0\t0\t0\n");
    check("an end without every row is no end", apply("ref.end\n") == 0 && psk_ref_rows(&M, L, 16) == 0);
    apply("ref.row\t5\t1\t11\t1\t18\t30\t3\t1\t5\t14\n");
    apply("ref.name\t4\t0\t192.0.2.1\t00:11:22:33:44:01\n");
    apply("ref.name\t4\t1\t192.0.2.1\t00:11:22:33:44:01\n");
    apply("ref.name\t3\t1\t192.0.2.77\t00:11:22:33:44:77\n");
    apply("ref.name\t5\t1\t-\t00:11:22:33:44:40\n");
    apply("ref.name\t5\t0\t192.0.2.9\t00:11:22:33:44:09\n");
    check("whole, it is news", apply("ref.end\n") == PSK_CHANGED_REF);
    n = psk_ref_rows(&M, L, 16);
    for (i = 0; i < n; i++) {
        printf("     [%s] %s: %s\n", L[i].tag, L[i].text, L[i].why);
    }
    check("what differs first, each marked", n == 9 && L[0].differs && L[1].differs && L[2].differs && !L[3].differs &&
                                                 strcmp(L[0].text, "DNS ANSWER TIME") == 0 && strcmp(L[0].tag, "DIFFERS") == 0);
    check("with both medians and how many", strstr(L[0].why, "Median 12 ms then, 90 ms now. 900 answers then, 410 now.") != NULL);
    check("a share is never rounded to all", strstr(L[3].why, "99.0 % of 909 questions then, 99.5 % of 412 now.") != NULL);
    check("too little says so", strcmp(L[4].tag, "CAN'T TELL") == 0 && strstr(L[4].why, "Too few"));
    check("the same gateway, by address and MAC", strstr(L[5].why, "192.0.2.1 \xc2\xb7 00:11:22:33:44:01, then and now.") != NULL);
    check("devices: the random ones, the short capture and what the reference left out are said",
          strstr(L[2].why, "5 and 14 of them") && strstr(L[2].why, "may only have been silent") && strstr(L[2].why, "128 devices"));
    check("then the new and the missing, by address", strcmp(L[6].tag, "NEW DHCP SERVER") == 0 && strcmp(L[7].text, "00:11:22:33:44:40") == 0 &&
                                                          strncmp(L[8].tag, "NOT SEEN NOW", 12) == 0);
    check("a list that is full stops there", psk_ref_rows(&M, L, 7) == 7);
    psk_ref_rows_note(&M, 1766750000, b, sizeof(b));
    check("the note says both captures' lengths", strstr(b, "1 H 0 MIN") && strstr(b, "12 MIN"));
    check("and that a difference is not a fault (amendment 14)", strstr(b, "a difference is not a fault.") != NULL);
    apply("ref.begin\tOFFICE\t1766700000\t3600\t720\n");
    apply("ref.row\t4\t1\t0\t0\t0\t0\t0\t0\t0\t0\n");
    apply("ref.name\t4\t0\t192.0.2.1\t00:11:22:33:44:01\n");
    apply("ref.name\t4\t1\t192.0.2.1\t00:11:22:33:44:05\n");
    for (i = 0; i < 6; i++) {
        snprintf(b, sizeof(b), "ref.row\t%u\t%u\t0\t0\t9\t9\t0\t0\t0\t0\n", i, i == 4);
        apply(b);
    }
    apply("ref.end\n");
    psk_ref_rows(&M, L, 16);
    check("another MAC at the gateway's address: both, and both readings", strstr(L[0].why, "44:01 then") != NULL &&
                                                                                strstr(L[0].why, "44:05 now") != NULL && strstr(L[0].why, "replaced router") != NULL);
    /* every reason of every row, and each code: a sentence, and no judgement */
    for (i = 0; i < PPC_RFR_COUNT * PPC_RFV_COUNT * PPC_RFW_COUNT; i++) {
        struct ppc_ref_cmp *c = &M.ref.row[i % PPC_RFR_COUNT];
        unsigned j;

        c->verdict = (uint8_t)(i / PPC_RFR_COUNT % PPC_RFV_COUNT);
        c->reason = (uint8_t)(i / PPC_RFR_COUNT / PPC_RFV_COUNT);
        c->n[0] = c->n[1] = c->v[0] = c->v[1] = c->random[0] = c->random[1] = 4294967295u;
        n = psk_ref_rows(&M, L, 16);
        for (j = 0; j < n; j++) {
            for (k = 0; k < sizeof(judges) / sizeof(judges[0]); k++) {
                said += strcasestr(L[j].why, judges[k]) != NULL || strcasestr(L[j].tag, judges[k]) != NULL;
            }
            said += strlen(L[j].why) >= sizeof(L[j].why) - 1u;
        }
    }
    check("no row judges or guesses why, and none is cut at its widest", said == 0);
    M.ref.state = PSK_REF_ASKED;
    check("a place that can't be compared with ends it", apply("ref.item\tOFFICE\tnofile\t0\t0\t0\n") == PSK_CHANGED_REF &&
                                                             M.ref.state == PSK_REF_REFUSED && strstr(psk_ref_rows_note(&M, 0, b, sizeof(b)), "no longer there"));
}

static void offered(void)
{
    psk_model_init(&M);
    check("offered for a capture that can be exported", psk_ref_offered(&M, true, false) && !psk_ref_offered(&M, false, false));
    M.air = true;
    check("not AIR's", !psk_ref_offered(&M, true, false));
    M.air = false, M.mirror = true;
    check("not a mirror port's, nor a recording's stretch", !psk_ref_offered(&M, true, false) && (M.mirror = false, !psk_ref_offered(&M, true, true)));
}

int main(void)
{
    setenv("TZ", "UTC", 1);
    names();
    places();
    rows();
    offered();
    printf("psk_ref_test: %d failed\n", failed);
    return failed != 0;
}
