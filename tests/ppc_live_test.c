/*
 * Host tests for a capture sent live (core/pocketpcap/ppc_live.h; ADR-016
 * amendment 13): the queue, its bound and its wrap, what a gap says, the
 * account, and the filter that leaves out the stream's own connection.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_live.h"
#include "pocketpcap/ppc_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures;
static struct ppc_live L;
static struct ppc_pcapng_reader R;

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

static void begin(uint32_t queue)
{
    static const char *const lines[] = { "PacketShark: a test" };
    struct ppc_pcapng_section s = { "Doors", "PacketShark", lines, 1 };
    struct ppc_pcapng_iface i = { 1, 65535, "eth0", "HEADERS", "" };

    ppc_live_free(&L);
    check("a stream begins", ppc_live_init(&L, queue) == 0 && ppc_live_begin(&L, &s, &i) == 0);
}

/* Take up to max bytes into the file. */
static void take(FILE *f, uint32_t max)
{
    while (max) {
        uint32_t n;
        const uint8_t *b = ppc_live_peek(&L, &n);

        if (!b) {
            return;
        }
        n = n < max ? n : max;
        fwrite(b, 1, n, f);
        ppc_live_took(&L, n);
        max -= n;
    }
}

static uint32_t size_of(uint32_t i)
{
    return 14u + (i * 37u) % 1400u;
}

static int read_back(FILE *f, uint32_t want)
{
    static uint8_t d[2048];
    struct ppc_frame fr;
    uint32_t n = 0;
    int rc;

    fflush(f);
    if (lseek(fileno(f), 0, SEEK_SET) != 0 || ppc_pcapng_open(&R, fileno(f)) != 0) {
        return 0;
    }
    while ((rc = ppc_pcapng_next(&R, &fr)) == 1) {
        memset(d, (int)(n & 0xff), sizeof(d));
        if (fr.cap_len != size_of(n) || fr.wire_len != size_of(n) + 7u || memcmp(fr.data, d, fr.cap_len) != 0 ||
            fr.ts_ns != 1000u + n) {
            return 0;
        }
        n++;
    }
    return rc == 0 && n == want;
}

static void queue(void)
{
    static uint8_t d[2048];
    struct ppc_pcapng_stats st;
    FILE *f = tmpfile();
    uint32_t i;
    int ok = f != NULL;
    uint32_t n;

    if (!f) {
        check("a file to write to", 0);
        return;
    }
    begin(16384);
    for (i = 0; i < 5000; i++) {
        memset(d, (int)(i & 0xff), sizeof(d));
        ok = ok && ppc_live_packet(&L, 1000u + i, d, size_of(i), size_of(i) + 7u, PPC_PCAPNG_DIR_IN) == 1;
        take(f, 977u + (i % 3u) * 700u); /* never a block's end, round the queue a few hundred times */
        ok = ok && L.len < L.cap;
        if (L.len > 8000) {
            take(f, 6000);
        }
    }
    memset(&st, 0, sizeof(st));
    ok = ok && ppc_live_end(&L, 0, &st) == 0 && st.usrdeliv == 5000;
    take(f, UINT32_MAX);
    check("5,000 packets taken in odd pieces, round the end of the queue: read back to the byte",
          ok && L.sent == 5000 && L.unsent == 0 && read_back(f, 5000));
    check("every byte is accounted for", L.bytes == (uint64_t)ftell(f) || L.bytes == (uint64_t)lseek(fileno(f), 0, SEEK_END));
    fclose(f);

    /* a reader that stops */
    begin(65536);
    ok = 1;
    memset(d, 0, sizeof(d));
    for (i = 0; i < 1000; i++) {
        ppc_live_packet(&L, i, d, 1000, 1000, 0);
    }
    check("a full queue leaves packets out and is never written past", L.sent > 50 && L.sent + L.unsent == 1000 &&
                                                                           L.len <= L.cap - PPC_LIVE_RESERVE);
    check("the end's statistics always have room", ppc_live_end(&L, 0, &st) == 0);

    /* what a gap says */
    begin(8192);
    while (ppc_live_packet(&L, 1, d, 1000, 1000, 0)) {
    }
    ppc_live_packet(&L, 1, d, 1000, 1000, 0);
    ppc_live_held(&L);
    ppc_live_took(&L, L.len);
    ppc_live_packet(&L, 1, d, 60, 60, 0);
    {
        uint32_t len;
        const uint8_t *b = ppc_live_peek(&L, &len);
        static const char want[] = "PacketShark: 3 packets before this one not in this stream; 2 not sent, the receiver was slow; "
                                   "1 counted only";

        ok = 0;
        for (n = 0; b && n + sizeof(want) < len; n++) {
            ok |= memcmp(b + n, want, sizeof(want) - 1) == 0;
        }
        /* the queue may have wrapped inside it: read it as one */
        if (!ok) {
            uint8_t whole[4096];
            uint32_t at = 0;

            while ((b = ppc_live_peek(&L, &len)) != NULL && at + len <= sizeof(whole)) {
                memcpy(whole + at, b, len);
                at += len;
                ppc_live_took(&L, len);
            }
            for (n = 0; n + sizeof(want) < at; n++) {
                ok |= memcmp(whole + n, want, sizeof(want) - 1) == 0;
            }
        }
        check("the packet after a gap says how many are missing, and why", ok);
    }
    ppc_live_took(&L, L.len);
    ppc_live_packet(&L, 1, d, 60, 60, 0);
    check("and the one after it says nothing", L.len == 32u + 60u && L.gap_full == 0 && L.gap_held == 0);
    ppc_live_free(&L);
}

static int excl(const char *c, uint32_t cp, const char *s, uint32_t sp, const char *want)
{
    char b[PPC_LIVE_EXPR];
    int rc = ppc_live_exclude(b, sizeof(b), c, cp, s, sp);

    return want ? rc == 0 && strcmp(b, want) == 0 : rc != 0;
}

static void exclude(void)
{
    static const char *const bad[] = { "", "192.0.2", "192.0.2.1 or tcp", "192.0.2.1)", "eth0", "fe80::1%eth0", "2001:db8::g",
                                       "192.0.2.256", "example.org" };
    unsigned i;
    int ok = 1;

    check("IPv4: both ends and both ports", excl("192.0.2.7", 51000, "192.0.2.44", 22,
          "not (tcp and host 192.0.2.7 and host 192.0.2.44 and port 51000 and port 22)"));
    check("IPv6, written in its one form", excl("2001:DB8:0:0::7", 51000, "2001:db8::44", 2222,
          "not (tcp and host 2001:db8::7 and host 2001:db8::44 and port 51000 and port 2222)"));
    check("IPv4 inside IPv6 is IPv4, as on the wire", excl("::ffff:192.0.2.7", 1, "::ffff:192.0.2.44", 22,
          "not (tcp and host 192.0.2.7 and host 192.0.2.44 and port 1 and port 22)"));
    check("no connection known: SSH's port whole", excl(NULL, 0, NULL, 0, "not tcp port 22") && excl("-", 0, "", 0, "not tcp port 22"));
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        ok &= excl(bad[i], 1, "192.0.2.44", 22, NULL) && excl("192.0.2.44", 1, bad[i], 22, NULL);
    }
    check("what is no address is refused, whatever it holds", ok);
    check("two families, and ports there are none of", excl("192.0.2.7", 1, "2001:db8::44", 22, NULL) &&
          excl("192.0.2.7", 0, "192.0.2.44", 22, NULL) && excl("192.0.2.7", 1, "192.0.2.44", 65536, NULL));
}

static void lines(void)
{
    char l[PPC_LINE_MAX];
    struct ppc_cmd c;
    struct ppc_evt e;
    static const char tok[] = "0123456789abcdef";
    static const char *const bad[] = {
        "live 0123456789abcde -", "live 0123456789ABCDEF -", "live ../0123456789abcdef -", "live 0123456789abcdef",
        "live 0123456789abcdef 192.0.2.7", "live 0123456789abcdef 192.0.2.7 0 192.0.2.44 22",
        "live 0123456789abcdef 192.0.2.7 1 192.0.2.44 65536", "live 0123456789abcdef - 1 192.0.2.44 22",
        "live 0123456789abcdef0123456789abcdef0 -",
    };
    unsigned i;
    int ok;

    ok = ppc_cmd_format_live(l, sizeof(l), tok, "2001:db8::7", 51000, "2001:db8::44", 22) > 0 &&
         ppc_cmd_parse(l, &c) == PPC_CMD_LIVE && strcmp(c.token, tok) == 0 && strcmp(c.live_client, "2001:db8::7") == 0 &&
         c.live_cport == 51000 && strcmp(c.live_server, "2001:db8::44") == 0 && c.live_sport == 22;
    ok = ok && ppc_cmd_format_live(l, sizeof(l), tok, NULL, 0, NULL, 0) > 0 && ppc_cmd_parse(l, &c) == PPC_CMD_LIVE &&
         c.live_client[0] == '\0';
    check("live: there and back, with a connection and without", ok);
    for (i = 0, ok = 1; i < sizeof(bad) / sizeof(bad[0]); i++) {
        ok &= ppc_cmd_parse(bad[i], &c) == PPC_CMD_BAD;
    }
    check("live: a name that is a path or no hex, half a connection: no command", ok);
    ok = ppc_evt_format_live(l, sizeof(l), PPC_LIVE_ON, 5000000000ull, 7, 9) > 0 && ppc_evt_parse(l, &e) == PPC_EVT_LIVE &&
         e.u.live.state == PPC_LIVE_ON && e.u.live.sent == 5000000000ull && e.u.live.unsent == 7 && e.u.live.bytes == 9;
    check("live: its figures there and back; a state there is none of refused",
          ok && ppc_evt_parse("live\t0\t1\t1\t1", &e) == PPC_EVT_BAD && ppc_evt_parse("live\t4\t1\t1\t1", &e) == PPC_EVT_BAD);
}

int main(void)
{
    queue();
    exclude();
    lines();
    ppc_live_free(&L);
    printf("ppc_live_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
