/*
 * A capture kept as a place's reference, and one held against it
 * (core/pocketpcap/ppc_ref.h, ADR-016 amendment 14): what is taken from the
 * tables, the file written and read back, each row's words, how often two
 * captures of the same network are called different, and hostile files.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_intel.h"
#include "pocketpcap/ppc_ref.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;

static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}

static uint64_t rng = 88172645463325252ull;
static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (uint32_t)(rng >> 16);
}
static double uni(void)
{
    return (rnd() + 0.5) / 4294967296.0;
}
/* log-normal: a median and a spread, as answer times go */
static uint32_t rtt(double median_us, double sigma)
{
    double z = sqrt(-2.0 * log(uni())) * cos(6.283185307179586 * uni());

    return (uint32_t)(median_us * exp(sigma * z));
}

static void dns(struct ppc_ref *r, uint32_t answered, uint32_t noreply, uint32_t failed, double median_us)
{
    uint32_t i;

    memset(r->hist, 0, sizeof(r->hist));
    r->dns_answered = answered;
    r->dns_noreply = noreply;
    r->dns_failed = failed;
    for (i = 0; i < answered; i++) {
        r->hist[ppc_rtt_bin(rtt(median_us, 0.8))]++;
    }
}

static void dev(struct ppc_ref *r, uint8_t id, uint8_t roles)
{
    struct ppc_ref_dev *d = &r->dev[r->ndev++];
    const uint8_t mac[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, id };
    const uint8_t ip[4] = { 192, 0, 2, id };

    memcpy(d->mac, mac, 6);
    memcpy(d->ip, ip, 4);
    d->have_ip = 1;
    d->roles = roles;
    r->dev_total++;
}

/* An hour at a small office. */
static void office(struct ppc_ref *r)
{
    const uint8_t gw[4] = { 192, 0, 2, 1 };
    const uint8_t gm[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 1 };
    uint8_t i;

    memset(r, 0, sizeof(*r));
    r->at_s = 1766700000u;
    r->dur_s = 3600;
    r->losses_known = r->dns_ok = r->net_ok = 1;
    r->seen = 500000;
    dns(r, 900, 9, 12, 12000);
    r->discovers = 2;
    r->nsrv = 1;
    memcpy(r->srv[0].ip, gw, 4);
    memcpy(r->srv[0].mac, gm, 6);
    r->have_gw = r->have_gw_mac = 1;
    memcpy(r->gw_ip, gw, 4);
    memcpy(r->gw_mac, gm, 6);
    dev(r, 1, PPC_NH_ROUTER | PPC_NH_DHCP);
    for (i = 10; i < 22; i++) {
        dev(r, i, i == 10 ? PPC_NH_SELF : 0);
    }
    r->dev_random = 5;
    r->dev_total += 5;
}

static struct ppc_ref a, b, c;
static struct ppc_ref_cmp row[PPC_RFR_COUNT];

/* Every row as `want` says (S, D, C), and the reason of the first C. */
static void rows(const char *want, int reason, const char *what)
{
    char got[PPC_RFR_COUNT + 1];
    char line[200];
    int why = -1;
    unsigned i;

    ppc_ref_compare(&a, &b, row);
    for (i = 0; i < PPC_RFR_COUNT; i++) {
        got[i] = "SDC"[row[i].verdict];
        if (why < 0 && row[i].verdict == PPC_RFV_CANT_TELL) {
            why = row[i].reason;
        }
    }
    got[i] = '\0';
    snprintf(line, sizeof(line), "%s: %s, %d", what, got, why);
    check(strcmp(got, want) == 0 && (reason < 0 || why == reason), line);
}

static unsigned nnamed, nnew, ngone, nrandom;
static void named(void *ctx, const struct ppc_ref_named *n)
{
    unsigned first = 0;

    (void)ctx;
    nnamed++;
    if (n->row == PPC_RFR_DEVICES) {
        nnew += n->now;
        ngone += !n->now;
        sscanf(n->mac, "%2x", &first);
        nrandom += (first & 2u) != 0;
    }
}
static void names(void)
{
    nnamed = nnew = ngone = nrandom = 0;
    ppc_ref_names(&a, &b, named, NULL);
}

static void test_words(void)
{
    unsigned i;

    printf("-- the rows' words --\n");
    office(&a);
    b = a;
    rows("SSSSSS", -1, "a capture against itself is the same in every row");
    names();
    check(nnamed == 2 && !nnew && !ngone, "and only the gateway is named, for both");

    dns(&b, 900, 9, 12, 90000);
    rows("DSSSSS", -1, "answers seven times slower: that row alone");
    check(row[0].v[1] > row[0].v[0] * 5u && row[0].v[0] > 10000 && row[0].v[0] < 14500, "with both medians");
    c = a, a = b, b = c;
    rows("DSSSSS", -1, "and faster is a difference like slower");
    office(&a), b = a;
    dns(&b, 900, 9, 12, 15000);
    rows("SSSSSS", -1, "a quarter slower, 3 ms: the same");
    check(row[0].reason == PPC_RFW_SMALL, "and said to be a difference below what matters");
    b = a;
    dns(&b, 600, 300, 8, 12000);
    rows("SDSSSS", -1, "a third not answered: that row alone");
    b = a;
    b.dns_failed = 200;
    rows("SSDSSS", -1, "one answer in five an error: that row alone");
    b = a;
    dns(&b, 4, 0, 0, 12000);
    rows("CCCSSS", PPC_RFW_FEW, "four questions: too little for DNS, the rest stands");
    b = a;
    dns(&b, 0, 0, 0, 12000);
    rows("CCCSSS", PPC_RFW_FEW, "no question at all: the same");
    b = a;
    b.dns_answered = 700, b.dns_noreply = 209, b.lost = 200000;
    ppc_ref_compare(&a, &b, row);
    check(row[1].verdict == PPC_RFV_CANT_TELL && row[1].reason == PPC_RFW_LOSS, "answers missing where frames were lost: can't tell");
    b = a;
    b.wireless = 1;
    rows("CCCSSC", PPC_RFW_LINK, "wired against Wi-Fi: DNS and devices can't be told");
    b = a;
    b.cfilter = PPC_CFILTER_IP;
    b.net_ok = 0;
    rows("CCCCCC", PPC_RFW_FILTER, "another filter that kept ARP out: nothing can");
    b = a;
    b.dns_ok = 0;
    rows("CCCSSS", PPC_RFW_NOT_ANALYSED, "DNS not analysed: said, and the network stands");

    b = a;
    b.srv[0].mac[5] = 9;
    rows("SSSDSS", -1, "the DHCP server's MAC is another: that row alone");
    names();
    check(nnamed == 4, "and both servers are named");
    b.srv[0].relayed = 1;
    rows("SSSSSS", -1, "unless a relay's: the server's address is what counts");
    b = a;
    b.srv[1] = b.srv[0], b.srv[1].ip[3] = 77, b.srv[1].mac[5] = 77, b.nsrv = 2;
    rows("SSSDSS", -1, "a second DHCP server: that row alone");
    c = a, a = b, b = c;
    rows("SSSDSS", -1, "one gone, though a device asked them all");
    b.discovers = 0;
    rows("SSSCSS", PPC_RFW_NOT_ASKED, "one gone, and no one asked: can't tell");
    b.nsrv = 0;
    rows("SSSCSS", PPC_RFW_NOT_SEEN, "no DHCP seen: can't tell");

    office(&a), b = a;
    b.gw_mac[5] = 5;
    rows("SSSSDS", -1, "the gateway's MAC is another");
    b.have_gw_mac = 0;
    rows("SSSSCS", PPC_RFW_NO_MAC, "its MAC not seen: can't tell");
    b.gw_ip[3] = 254;
    rows("SSSSDS", -1, "its address is another, that is enough");
    b.have_gw = 0;
    rows("SSSSCS", PPC_RFW_NOT_SEEN, "none learned: can't tell");
    check(!ppc_ref_same_gateway(&a, &b) && ppc_ref_same_gateway(&a, &a), "the same gateway needs both known and equal");
    a.have_gw = a.have_gw_mac = b.have_gw_mac = 0;
    check(!ppc_ref_same_gateway(&a, &b), "and none in both is not the same one");

    office(&a), b = a;
    dev(&b, 40, 0);
    b.dev[3].mac[5] = 41;
    rows("SSSSSD", -1, "devices came and went");
    names();
    check(row[5].v[0] == 2 && row[5].v[1] == 1 && nnew == 2 && ngone == 1, "two new, one not seen now, all named");
    b.dur_s = 1799;
    rows("SSSSSD", -1, "a capture less than half as long: what is new stands");
    names();
    check(row[5].reason == PPC_RFW_SHORT && nnew == 2 && ngone == 0, "and what is missing is not named");
    office(&a), b = a;
    b.ndev -= 4, b.dev_total -= 4, b.dur_s = 600;
    rows("SSSSSC", PPC_RFW_SHORT, "only missing ones in a short capture: can't tell");
    office(&a), b = a;
    b.dev_random = 90, b.dev_total += 85;
    rows("SSSSSS", -1, "random addresses are no difference");
    check(row[5].random[0] == 5 && row[5].random[1] == 90, "and are counted");
    b = a;
    b.dev[1].mac[5] = 99;
    rows("SSSSSS", -1, "this device's own adapter is no news");
    b = a;
    for (i = 100; i < 130; i++) {
        dev(&b, (uint8_t)i, 0);
    }
    names();
    check(nnew == PPC_REF_NAMED, "of thirty new devices, eight are named");
    ppc_ref_compare(&a, &b, row);
    check(row[5].v[0] == 30 && !row[5].partly, "and thirty counted");
    a.dev_total += 200;
    ppc_ref_compare(&a, &b, row);
    check(row[5].partly, "a reference that could not keep all it saw says so");
    a.dur_s = 299;
    check(strcmp(ppc_ref_keepable(&a), "short") == 0, "under five minutes is no reference");
    a.dur_s = 300;
    check(ppc_ref_keepable(&a) == NULL, "five are");
    a.dns_ok = a.net_ok = 0;
    check(strcmp(ppc_ref_keepable(&a), "nothing") == 0, "nor is one with nothing to compare");
}

/* Two captures of one network: how often is a row called different? */
static void test_rate(void)
{
    static const uint32_t size[4][2] = { { 60, 60 }, { 60, 720 }, { 720, 720 }, { 5000, 400 } };
    char line[160];
    unsigned k;
    unsigned i;

    printf("-- captures of the same network --\n");
    for (k = 0; k < 4; k++) {
        unsigned diff = 0;
        unsigned found = 0;

        for (i = 0; i < 1000; i++) {
            unsigned j;

            office(&a), office(&b);
            for (j = 0; j < 2; j++) {
                struct ppc_ref *r = j ? &b : &a;
                uint32_t n = size[k][j];
                uint32_t miss = 0;
                uint32_t bad = 0;
                uint32_t q;

                for (q = 0; q < n; q++) {
                    miss += uni() < 0.02;
                }
                for (q = 0; q < n - miss; q++) {
                    bad += uni() < 0.03;
                }
                dns(r, n - miss, miss, bad, 14000);
            }
            ppc_ref_compare(&a, &b, row);
            diff += row[0].verdict == PPC_RFV_DIFFERS || row[1].verdict == PPC_RFV_DIFFERS || row[2].verdict == PPC_RFV_DIFFERS;
            if (i < 200) {
                dns(&b, size[k][1], 0, 0, 70000);
                ppc_ref_compare(&a, &b, row);
                found += row[0].verdict == PPC_RFV_DIFFERS;
            }
        }
        snprintf(line, sizeof(line), "%u against %u questions: %u of 1000 called different; five times slower found in %u of 200",
                 size[k][0], size[k][1], diff, found);
        check(diff <= 20 && found >= 190, line);
    }
}

/* The counts give the exact test's answer on the binned values. */
static void test_bins(void)
{
    uint32_t h[2][PPC_RTT_BINS];
    unsigned bad = 0;
    unsigned i;
    uint32_t us;

    printf("-- the bins --\n");
    for (i = 0; i < PPC_RTT_BINS; i++) {
        bad += ppc_rtt_bin(ppc_rtt_bin_us(i)) != i;
    }
    check(bad == 0, "a bin's middle is in it");
    for (us = 1, bad = 0, i = 0; us < 0x40000000u; us += us / 16u + 1u) {
        bad += ppc_rtt_bin(us) < i;
        i = ppc_rtt_bin(us);
    }
    check(bad == 0 && ppc_rtt_bin(0) == 0 && ppc_rtt_bin(63) == 0 && ppc_rtt_bin(0xffffffffu) == PPC_RTT_BINS - 1u,
          "longer is never a lower bin, and both ends hold");
    memset(h, 0, sizeof(h));
    {
        struct ppc_in_cmp x;

        ppc_in_time_bins(h[0], 0, h[1], 0, &x);
        check(x.verdict == PPC_INV_CANT_TELL, "no answers: can't tell");
        h[0][20] = h[1][20] = 0xffffffffu, h[0][21] = h[1][40] = 0xffffffffu;
        ppc_in_time_bins(h[0], 0xffffffffu, h[1], 0xffffffffu, &x);
        check(x.verdict <= PPC_INV_SMALL, "and counts at their ends are weighed");
    }
}

static char buf[PPC_REF_MAX + 1];
static char mut[PPC_REF_MAX + 1];

static void test_file(void)
{
    static const char *const bad_place[] = { "", ".X", "-X", "_X", "X_", "A/B", "A B", "..", "A\tB", "A\"B", "\xc3", "\xc3\x97",
                                             "\xc2\xa0", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456" };
    static const struct {
        const char *from, *to, *what;
    } edit[] = {
        { "\"schema_version\": 1", "\"schema_version\": 2", "a later schema" },
        { "doors.packetshark.reference", "doors.packetshark.session", "another schema" },
        { "\"place\": \"OFFICE\"", "\"place\": \"ELSEWHERE\"", "another place than its name says" },
        { "\"duration_s\": 3600", "\"duration_s\": -1", "a negative duration" },
        { "\"duration_s\": 3600", "\"duration_s\": 1e99", "one past what fits" },
        { "\"duration_s\": 3600", "\"duration_s\": 0.5", "a broken one" },
        { "\"wireless\": false", "\"wireless\": 0", "a number for a truth" },
        { "\"capture_filter\": \"all\"", "\"capture_filter\": \"tcpdump\"", "an unknown filter" },
        { "\"answered\": 900", "\"answered\": 10", "more times than answers" },
        { "\"failed\": 12", "\"failed\": 901", "more failures than answers" },
        { "00:11:22:33:44:0b", "00:11:22:33:44:0B", "a MAC spelled another way" },
        { "00:11:22:33:44:0b", "00:11:22:33:44", "a short MAC" },
        { "192.0.2.11", "192.0.2.011", "an address spelled another way" },
        { "192.0.2.11", "192.0.2.256", "one that is none" },
        { "\"roles\": 0", "\"roles\": 255", "unknown roles" },
        { "\"devices_total\": 18", "\"devices_total\": 3", "more devices than there were" },
        { "\"answer_time_bins\": [", "\"answer_time_bins\": [[144, 1], ", "a bin past the last" },
        { "\"answer_time_bins\": [", "\"answer_time_bins\": [[-1, 1], ", "one before the first" },
        { "\"answer_time_bins\": [", "\"answer_time_bins\": [[143, 1], ", "bins out of order" },
        { "\"answer_time_bins\": [", "\"answer_time_bins\": [[0], ", "half a bin" },
    };
    char line[160];
    unsigned i;
    unsigned took = 0;
    int n;

    printf("-- the file --\n");
    for (i = 0, n = 0; i < sizeof(bad_place) / sizeof(bad_place[0]); i++) {
        n += ppc_ref_place_ok(bad_place[i]);
    }
    check(n == 0 && ppc_ref_place_ok("B\xc3\x98-2.ETG_\xc3\x85S") && ppc_ref_place_ok("ABCDEFGHIJKLMNOPQRSTUVWXYZ012345"),
          "a place is letters, digits, - . _ and nothing that leaves the folder");
    check(ppc_ref_name_of("B\xc3\x98_1", buf, 64) == 0 && strcmp(buf, "reference-B\xc3\x98_1.json") == 0 &&
              ppc_ref_place_of(buf, mut, PPC_REF_PLACE) == 0 && strcmp(mut, "B\xc3\x98_1") == 0,
          "a file's name says its place, and back");
    check(ppc_ref_place_of("reference-.json", mut, PPC_REF_PLACE) != 0 && ppc_ref_place_of("reference-../X.json", mut, PPC_REF_PLACE) != 0 &&
              ppc_ref_place_of(".reference-A.json.part", mut, PPC_REF_PLACE) != 0,
          "and what is not one does not");

    office(&a);
    n = ppc_ref_write(&a, "OFFICE", buf, sizeof(buf));
    check(n > 0 && ppc_ref_read(buf, (size_t)n, "OFFICE", &b) == 0 && memcmp(&a, &b, sizeof(a)) == 0, "written and read back whole");
    check(!strstr(buf, "192.0.2.200") && !strstr(buf, "name"), "with no name in it");
    for (i = 0; i < sizeof(edit) / sizeof(edit[0]); i++) {
        const char *at = strstr(buf, edit[i].from);
        int m = at ? snprintf(mut, sizeof(mut), "%.*s%s%s", (int)(at - buf), buf, edit[i].to, at + strlen(edit[i].from)) : 0;

        snprintf(line, sizeof(line), "refused: %s", edit[i].what);
        check(m > 0 && ppc_ref_read(mut, (size_t)m, "OFFICE", &b) != 0 && b.ndev == 0 && b.at_s == 0, line);
    }
    for (i = 0; i < (unsigned)n; i++) {
        took += ppc_ref_read(buf, i, "OFFICE", &b) == 0;
    }
    check(took <= 1, "a file cut anywhere before its last brace is refused");
    check(ppc_ref_read(buf, PPC_REF_MAX + 1u, "OFFICE", &b) != 0, "and one too long");

    /* the largest: every device, every bin, every number at its widest */
    office(&a);
    a.ndev = a.dev_total = 0, a.dev_random = 0;
    for (i = 0; i < PPC_REF_SEEN; i++) {
        dev(&a, (uint8_t)i, PPC_NH_ALL);
        memset(a.dev[i].ip, 255, 4);
    }
    for (i = 0; i < PPC_RTT_BINS; i++) {
        a.hist[i] = 0xffffffffu / PPC_RTT_BINS;
    }
    a.dns_answered = 0xffffffffu;
    a.nsrv = PPC_NET_SERVERS;
    n = ppc_ref_write(&a, "OFFICE", buf, sizeof(buf));
    snprintf(line, sizeof(line), "the largest fits: %d of %u bytes, %u devices kept", n, PPC_REF_MAX, PPC_REF_DEVICES);
    check(n > 0 && ppc_ref_read(buf, (size_t)n, "OFFICE", &b) == 0 && b.ndev == PPC_REF_DEVICES, line);
    check(ppc_ref_write(&a, "OFFICE", mut, 4000) == -1, "and one that does not is not written in part");
}

static void test_fuzz(void)
{
    unsigned took = 0;
    unsigned i;
    int n;

    printf("-- hostile files --\n");
    office(&a);
    n = ppc_ref_write(&a, "OFFICE", buf, sizeof(buf));
    for (i = 0; i < 60000; i++) {
        unsigned k = 1u + rnd() % 4u;
        size_t len = (size_t)n;

        memcpy(mut, buf, (size_t)n);
        while (k--) {
            static const char bits[] = "0123456789-.eE[]{}\",:tfn\\u \n\0\xff";
            size_t at = rnd() % len;

            if (rnd() % 8u == 0) {
                size_t cut = rnd() % (len - at);

                memmove(mut + at, mut + at + cut, len - at - cut);
                len -= cut;
                len = len ? len : 1;
            } else {
                mut[at] = bits[rnd() % (sizeof(bits) - 1u)];
            }
        }
        if (ppc_ref_read(mut, len, "OFFICE", &b) == 0) {
            took++;
            ppc_ref_compare(&a, &b, row);
            ppc_ref_compare(&b, &a, row);
            ppc_ref_names(&b, &a, named, NULL);
            ppc_ref_names(&a, &b, named, NULL);
        }
    }
    printf("     %u of 60000 still read\n", took);
    check(took > 100 && took < 59000, "sixty thousand damaged files: each refused, or read and compared in bounds");
    memset(mut, '[', PPC_REF_MAX);
    check(ppc_ref_read(mut, PPC_REF_MAX, "OFFICE", &b) != 0, "nesting as deep as a file is long is refused");
}

/* What is taken from the tables. */
static void test_make(void)
{
    static struct ppc_signals sig;
    struct ppc_net net;
    unsigned i;

    printf("-- from the tables --\n");
    if (ppc_net_init(&net) != 0) {
        check(0, "the tables");
        return;
    }
    for (i = 0; i < 200; i++) {
        struct ppc_net_host *h = &net.hosts[i];

        h->used = 1;
        h->mac[0] = i % 4u == 3u ? 0x02 : 0x00;
        h->mac[5] = (uint8_t)i;
        h->ip[0] = 192, h->ip[2] = 2, h->ip[3] = (uint8_t)i;
        h->flags = PPC_NH_IP | (i == 7 ? PPC_NH_ROUTER : 0) | (i == 11 ? PPC_NH_SELF : 0);
        h->bytes = 1000u + i;
        snprintf(h->name, sizeof(h->name), "SECRET-%u", i);
    }
    memset(&a, 0, sizeof(a));
    a.dur_s = 600;
    ppc_ref_make(&a, &sig, &net);
    check(a.dns_ok && a.net_ok && a.dev_total == 200 && a.dev_random == 49 && a.ndev == 151, "devices counted, the random ones only that");
    for (i = 0; i < a.ndev && (!(a.dev[i].mac[0] & 2u) || (a.dev[i].roles & PPC_NH_ROUTER)); i++) {
    }
    check(i == a.ndev, "a random address is kept for a router alone, not for this device");
    check(a.dev[0].mac[5] == 198 && a.dev[1].mac[5] == 197, "those that sent most come first");
    i = (unsigned)ppc_ref_write(&a, "X", buf, sizeof(buf));
    check(i < sizeof(buf) && !strstr(buf, "SECRET") && ppc_ref_read(buf, i, "X", &b) == 0, "no host name reaches the file");
    memset(&a, 0, sizeof(a));
    a.cfilter = PPC_CFILTER_NAMES;
    ppc_ref_make(&a, &sig, &net);
    check(!a.net_ok, "a filter that keeps ARP out: the network was not analysed");
    memset(&a, 0, sizeof(a));
    ppc_ref_make(&a, NULL, NULL);
    check(!a.dns_ok && !a.net_ok, "nor is anything without tables");
    ppc_net_free(&net);
}

int main(void)
{
    test_make();
    test_words();
    test_bins();
    test_rate();
    test_file();
    test_fuzz();
    printf("ppc_ref_test: %d failure(s)\n", fails);
    return fails != 0;
}
