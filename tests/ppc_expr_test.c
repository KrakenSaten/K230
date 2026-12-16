/*
 * Host tests for the filter expressions (core/pocketpcap/ppc_expr.h,
 * docs/apps/packetshark/EVIDENCE.md §2).
 *
 * What is checked: every term and operator compiles, case-insensitively,
 * to its canonical text, which compiles again to itself; precedence (not,
 * and, or) and implicit and; every error at its byte with its reason (an
 * unknown word, ranges, addresses, a stray byte, parentheses, too deep, too
 * many terms, too long, a canonical text too long); matching on records the
 * real decoder made: Ethernet IPv4 (TCP, UDP, DNS, ICMP), IPv6, ARP, VLAN
 * and QinQ, the switch's protocols, another ethertype, a runt, AIR frames
 * (pseudonymised TA and RA, the BSSID), records whose bytes left the
 * buffer, the direction a source knew, a flow through the flow table, time,
 * length, findings and pins; what a program needs beyond the record; the
 * view with an expression (ANDed with the chips, rebuilt in one pass, the
 * pinned view, flow context).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_air.h"
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_expr.h"
#include "pocketpcap/ppc_flow.h"
#include "pocketpcap/ppc_source.h"
#include "pocketpcap/ppc_store.h"
#include "pocketpcap/ppc_view.h"
#include "ppc_portframes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S 1000000000ull

static int failures;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failures++;
    }
}

static struct fb F;

/* ---- compiling ----------------------------------------------------------------------------- */

/* text compiles, its canonical text is want, and that compiles to itself. */
static int canon(const char *text, const char *want)
{
    struct ppc_expr e;
    struct ppc_expr again;
    char got[PPC_EXPR_TEXT];
    char twice[PPC_EXPR_TEXT];
    char why[64];
    uint32_t pos = 99;

    if (ppc_expr_compile(text, &e, &pos, why, sizeof(why)) != 0) {
        printf("     %s: refused at %u: %s\n", text, (unsigned)pos, why);
        return 0;
    }
    ppc_expr_text(&e, got, sizeof(got));
    if (strcmp(got, want) != 0) {
        printf("     %s: canonical \"%s\", wanted \"%s\"\n", text, got, want);
        return 0;
    }
    if (ppc_expr_compile(got, &again, &pos, why, sizeof(why)) != 0 ||
        strcmp(ppc_expr_text(&again, twice, sizeof(twice)), got) != 0) {
        printf("     %s: the canonical text is not a fixed point\n", text);
        return 0;
    }
    return 1;
}

/* text is refused at byte at with reason why. */
static int refused(const char *text, uint32_t at, const char *why)
{
    struct ppc_expr e;
    char got[64];
    uint32_t pos = 0;

    if (ppc_expr_compile(text, &e, &pos, got, sizeof(got)) == 0) {
        printf("     %s: accepted\n", text);
        return 0;
    }
    if (pos != at || strcmp(got, why) != 0) {
        printf("     %s: refused at %u \"%s\", wanted %u \"%s\"\n", text, (unsigned)pos, got, (unsigned)at, why);
        return 0;
    }
    /* a failed compile leaves the empty program */
    return e.empty && e.nops == 0 && ppc_expr_match(&e, NULL, 0, NULL);
}

static void test_compile(void)
{
    struct ppc_expr e;
    char t[PPC_EXPR_TEXT];
    char longtext[400];
    uint32_t pos = 7;
    int i;

    check("empty, all-space and NULL text: the program that matches everything",
          ppc_expr_compile("", &e, &pos, NULL, 0) == 0 && e.empty && pos == 0 && ppc_expr_match(&e, NULL, 0, NULL) &&
              strcmp(ppc_expr_text(&e, t, sizeof(t)), "") == 0 && ppc_expr_compile("    ", &e, NULL, NULL, 0) == 0 &&
              e.empty && ppc_expr_compile(NULL, &e, NULL, NULL, 0) == 0 && e.empty);
    memset(&e, 0, sizeof(e));
    check("a zeroed program is the empty one", ppc_expr_match(&e, NULL, 0, NULL) &&
                                                  strcmp(ppc_expr_text(&e, t, sizeof(t)), "") == 0 &&
                                                  ppc_expr_needs(&e) == 0);
    check("every protocol word, any case",
          canon("TCP", "tcp") && canon("udp", "udp") && canon("Icmp", "icmp") && canon("icmp6", "icmp6") &&
              canon("arp", "arp") && canon("ip", "ip") && canon("IP6", "ip6") && canon("dns", "dns") &&
              canon("dhcp", "dhcp") && canon("dhcp6", "dhcp6") && canon("mdns", "mdns") && canon("ntp", "ntp") &&
              canon("lldp", "lldp") && canon("cdp", "cdp") && canon("stp", "stp") && canon("eapol", "eapol") &&
              canon("other", "other"));
    check("addresses: IPv4, IPv6 written as inet_ntop() writes it, with a side",
          canon("host 192.0.2.10", "host 192.0.2.10") && canon("Src Host 192.0.2.10", "src host 192.0.2.10") &&
              canon("dst host 2001:DB8:0:0:0:0:0:A", "dst host 2001:db8::a") &&
              canon("host ::ffff:192.0.2.1", "host ::ffff:192.0.2.1"));
    check("networks: the bits past the prefix cleared",
          canon("net 10.1.2.3/8", "net 10.0.0.0/8") && canon("net 192.0.2.0/24", "net 192.0.2.0/24") &&
              canon("net 2001:db8::1/32", "net 2001:db8::/32") && canon("net 0.0.0.0/0", "net 0.0.0.0/0") &&
              canon("net 2001:db8::1/128", "net 2001:db8::1/128"));
    check("MACs, colons or dashes, written lower case with colons",
          canon("mac 02:00:00:00:00:0A", "mac 02:00:00:00:00:0a") &&
              canon("src mac 02-00-5E-10-00-01", "src mac 02:00:5e:10:00:01") &&
              canon("dst mac ff:ff:ff:ff:ff:ff", "dst mac ff:ff:ff:ff:ff:ff"));
    check("ports, ranges, VLANs, flows, direction, pins",
          canon("port 443", "port 443") && canon("src port 0080", "src port 80") && canon("dst port 65535", "dst port 65535") &&
              canon("portrange 1000-2000", "portrange 1000-2000") && canon("portrange 53-53", "portrange 53-53") &&
              canon("vlan 0", "vlan 0") && canon("vlan 4095", "vlan 4095") && canon("flow 4294967295", "flow 4294967295") &&
              canon("in", "in") && canon("OUT", "out") && canon("pinned", "pinned"));
    check("lengths: each comparison, spaced or not, and a range",
          canon("len<64", "len < 64") && canon("len <= 64", "len <= 64") && canon("len>1500", "len > 1500") &&
              canon("len >=1500", "len >= 1500") && canon("len=60", "len = 60") && canon("len 100-200", "len 100-200"));
    check("time: seconds, decimals to the nanosecond, trailing zeros dropped",
          canon("time 1.5-3", "time 1.5-3") && canon("time 0-10", "time 0-10") &&
              canon("time 0.000000001-1.250000000", "time 0.000000001-1.25") &&
              canon("time 4294967294-4294967295", "time 4294967294-4294967295"));
    check("findings: any, or one by name",
          canon("finding", "finding") && canon("finding retrans", "finding retrans") && canon("FINDING RST", "finding rst") &&
              canon("finding dnsfail", "finding dnsfail") && canon("finding unreach", "finding unreach") &&
              canon("finding synunanswered", "finding synunanswered") &&
              canon("finding dnsnoreply", "finding dnsnoreply") && canon("finding tcp", "finding and tcp"));
    check("implicit and, explicit and, or, not; parentheses only where precedence needs them",
          canon("tcp port 80", "tcp and port 80") && canon("tcp and port 80", "tcp and port 80") &&
              canon("udp or tcp and port 80", "udp or tcp and port 80") &&
              canon("(udp or tcp) and port 53", "(udp or tcp) and port 53") &&
              canon("not tcp", "not tcp") && canon("not (tcp or udp)", "not (tcp or udp)") &&
              canon("not (not tcp)", "not (not tcp)") && canon("((tcp))", "tcp") &&
              canon("tcp and (udp and arp)", "tcp and udp and arp") && canon("tcp or (udp or arp)", "tcp or udp or arp") &&
              canon("(tcp or udp)(port 53 or port 5353)", "(tcp or udp) and (port 53 or port 5353)") &&
              canon("  host   192.0.2.10   and(  port 53 )", "host 192.0.2.10 and port 53") &&
              canon("not tcp and not udp", "not tcp and not udp") && canon("in out", "in and out"));
    check("eight parentheses deep is allowed",
          canon("((((((((tcp))))))))", "tcp") && canon("not (not (not (not (not (not (not (not tcp)))))))",
                                                   "not (not (not (not (not (not (not (not tcp)))))))"));

    /* errors, at their byte */
    check("an unknown word, where it stands", refused("foo", 0, "UNKNOWN WORD") && refused("tcp or bogus", 7, "UNKNOWN WORD") &&
                                                 refused("port 80 443", 8, "UNKNOWN WORD"));
    check("a missing term", refused("tcp and", 7, "EXPECTED A TERM") && refused("or tcp", 0, "EXPECTED A TERM") &&
                               refused("not not tcp", 4, "EXPECTED A TERM") && refused("tcp or", 6, "EXPECTED A TERM") &&
                               refused("()", 1, "UNEXPECTED )") && refused("not", 3, "EXPECTED A TERM") &&
                               refused("tcp and and udp", 8, "EXPECTED A TERM") && refused("<", 0, "EXPECTED A TERM"));
    check("parentheses", refused("(tcp", 4, "MISSING )") && refused("tcp)", 3, "UNEXPECTED )") &&
                            refused("(tcp))", 5, "UNEXPECTED )") && refused("tcp > 3", 4, "EXPECTED AND OR OR") &&
                            refused("(((((((((tcp)))))))))", 8, "TOO DEEP"));
    check("a stray byte: a tab, a control byte, anything not ASCII, punctuation",
          refused("tcp\tudp", 3, "BAD CHARACTER") && refused("tcp & udp", 4, "BAD CHARACTER") &&
              refused("tcp || udp", 4, "BAD CHARACTER") && refused("!tcp", 0, "BAD CHARACTER") &&
              refused("host \"x\"", 5, "BAD CHARACTER") && refused("tcp\x01", 3, "BAD CHARACTER") &&
              refused("tcp \xc3\xa6", 4, "BAD CHARACTER") && refused("tcp\n", 3, "BAD CHARACTER"));
    check("addresses and networks", refused("host", 4, "EXPECTED AN ADDRESS") && refused("host 999.1.1.1", 5, "BAD ADDRESS") &&
                                       refused("host 192.0.2", 5, "BAD ADDRESS") && refused("host tcp", 5, "BAD ADDRESS") &&
                                       refused("host (", 5, "EXPECTED AN ADDRESS") && refused("src tcp", 4, "EXPECTED HOST, MAC OR PORT") &&
                                       refused("src net 10.0.0.0/8", 4, "EXPECTED HOST, MAC OR PORT") &&
                                       refused("src", 3, "EXPECTED HOST, MAC OR PORT") &&
                                       refused("net 10.0.0.0", 4, "NET NEEDS A PREFIX LENGTH") &&
                                       refused("net 10.0.0.0/33", 13, "PREFIX OUT OF RANGE") &&
                                       refused("net 2001:db8::/129", 15, "PREFIX OUT OF RANGE") &&
                                       refused("net 10.0.0.0/", 13, "PREFIX OUT OF RANGE") &&
                                       refused("net 10.0.0.0/8/8", 13, "PREFIX OUT OF RANGE") &&
                                       refused("net x/8", 4, "BAD ADDRESS"));
    check("MACs", refused("mac 02:00:00:00:00", 4, "BAD MAC") && refused("mac 02:00:00:00:00:0g", 4, "BAD MAC") &&
                     refused("mac 02:00-00:00:00:00", 4, "BAD MAC") && refused("mac", 3, "EXPECTED A MAC") &&
                     refused("mac 192.0.2.1", 4, "BAD MAC"));
    check("ports and ranges", refused("port 70000", 5, "PORT OUT OF RANGE") && refused("port http", 5, "EXPECTED A PORT") &&
                                 refused("port -1", 5, "EXPECTED A PORT") && refused("port", 4, "EXPECTED A PORT") &&
                                 refused("portrange 2000-1000", 10, "BAD RANGE") &&
                                 refused("portrange 1-70000", 10, "PORT OUT OF RANGE") &&
                                 refused("portrange 1000", 10, "BAD RANGE") && refused("portrange 1-2-3", 10, "BAD RANGE"));
    check("VLANs and flows", refused("vlan 4096", 5, "VLAN OUT OF RANGE") && refused("vlan x", 5, "EXPECTED A VLAN") &&
                                refused("flow 0", 5, "FLOW OUT OF RANGE") &&
                                refused("flow 4294967296", 5, "FLOW OUT OF RANGE") && refused("flow", 4, "EXPECTED A FLOW"));
    check("lengths", refused("len 64", 4, "EXPECTED A COMPARISON OR A RANGE") && refused("len << 3", 4, "BAD COMPARISON") &&
                        refused("len == 3", 4, "BAD COMPARISON") && refused("len <", 5, "EXPECTED A LENGTH") &&
                        refused("len < x", 6, "EXPECTED A LENGTH") && refused("len 5-3", 4, "BAD RANGE") &&
                        refused("len < 4294967296", 6, "LENGTH OUT OF RANGE") && refused("len", 3, "EXPECTED A COMPARISON OR A RANGE"));
    check("times", refused("time 2-1", 5, "BAD TIME RANGE") && refused("time 1-1", 5, "BAD TIME RANGE") &&
                      refused("time 1.1234567890-2", 5, "BAD TIME RANGE") && refused("time .5-1", 5, "BAD TIME RANGE") &&
                      refused("time 1.-2", 5, "BAD TIME RANGE") && refused("time 0-4294967296", 5, "BAD TIME RANGE") &&
                      refused("time 5", 5, "BAD TIME RANGE") && refused("time", 4, "EXPECTED A TIME RANGE"));

    /* the bounds */
    {
        char text[PPC_EXPR_TEXT];
        size_t o = 0;

        for (i = 0; i < 32; i++) {
            o += (size_t)snprintf(text + o, sizeof(text) - o, "%sip", i ? " or " : "");
        }
        check("32 terms compile", ppc_expr_compile(text, &e, NULL, NULL, 0) == 0 && e.nterms == 32 && e.nops == 63);
        o += (size_t)snprintf(text + o, sizeof(text) - o, " or tcp");
        check("a 33rd term is refused where it starts", refused(text, (uint32_t)(o - 3), "TOO MANY TERMS"));
    }
    {
        char text[PPC_EXPR_TEXT];
        size_t o = 0;

        for (i = 0; i < 32; i++) {
            o += (size_t)snprintf(text + o, sizeof(text) - o, "%snot ip", i ? " " : "");
        }
        check("more operations than a program holds: too complex",
              ppc_expr_compile(text, &e, &pos, t, sizeof(t)) != 0 && strcmp(t, "TOO COMPLEX") == 0);
    }
    memset(longtext, 'a', sizeof(longtext) - 1);
    longtext[sizeof(longtext) - 1] = '\0';
    check("a text of PPC_EXPR_TEXT bytes or more is refused at its 255th byte",
          refused(longtext, PPC_EXPR_TEXT - 1u, "TOO LONG"));
    {
        char text[PPC_EXPR_TEXT];
        size_t o = 0;

        for (i = 0; i < 32; i++) {
            o += (size_t)snprintf(text + o, sizeof(text) - o, "%slen<1", i ? " " : "");
        }
        check("a text whose canonical text would not fit is refused (TOO LONG at its end)",
              refused(text, (uint32_t)o, "TOO LONG"));
    }
    check("a reason fits a small buffer, cut", ppc_expr_compile("foo", &e, &pos, t, 5) != 0 && strcmp(t, "UNKN") == 0);
    check("ppc_expr_text: \"\" when the buffer is too small",
          ppc_expr_compile("host 192.0.2.10", &e, NULL, NULL, 0) == 0 &&
              strcmp(ppc_expr_text(&e, t, 8), "") == 0 && strcmp(ppc_expr_text(&e, t, 16), "host 192.0.2.10") == 0);
    check("needs: pinned, flow and finding said", ppc_expr_compile("pinned or flow 3 or finding", &e, NULL, NULL, 0) == 0 &&
                                                        ppc_expr_needs(&e) == (PPC_EXPR_NEEDS_PINNED | PPC_EXPR_NEEDS_FLOW |
                                                                               PPC_EXPR_NEEDS_FINDING) &&
                                                        ppc_expr_compile("tcp", &e, NULL, NULL, 0) == 0 &&
                                                        ppc_expr_needs(&e) == 0);
    /* Every prefix and every one-byte change of a long expression either
     * compiles or is refused inside the text: nothing else. */
    {
        const char *base = "(src host 192.0.2.10 or net 2001:db8::/32) and not (port 53 or portrange 67-68) "
                           "and len >= 64 and time 0.5-9 and vlan 20 mac 02:00:00:00:00:0a finding retrans";
        char text[PPC_EXPR_TEXT];
        size_t n = strlen(base);
        size_t k;
        int ok = ppc_expr_compile(base, &e, NULL, NULL, 0) == 0;

        for (k = 0; k <= n && ok; k++) {
            int c;

            memcpy(text, base, k);
            text[k] = '\0';
            pos = 0;
            if (ppc_expr_compile(text, &e, &pos, t, sizeof(t)) != 0 && pos > k) {
                ok = 0;
            }
            for (c = 1; c < 256 && k < n; c += 7) {
                memcpy(text, base, n + 1);
                text[k] = (char)c;
                pos = 0;
                if (ppc_expr_compile(text, &e, &pos, t, sizeof(t)) != 0 && (pos > n || t[0] == '\0')) {
                    ok = 0;
                }
            }
        }
        check("every prefix and changed byte of a long expression compiles or is refused within the text", ok);
    }
}

/* ---- records from the decoder ------------------------------------------------------------------ */

static const uint8_t MAC_C[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0c };
static const uint8_t IP_C[4] = { 198, 51, 100, 7 };

static struct ppc_record dec(uint8_t pkttype)
{
    struct ppc_frame f;
    struct ppc_record r;

    f.data = F.b;
    f.cap_len = F.n;
    f.wire_len = F.n;
    f.ts_ns = 0;
    f.pkttype = pkttype;
    ppc_decode(&f, &r);
    return r;
}

static int m(const char *text, const struct ppc_record *r)
{
    struct ppc_expr e;
    uint32_t pos = 0;
    char why[64];

    if (ppc_expr_compile(text, &e, &pos, why, sizeof(why)) != 0) {
        printf("     %s: refused at %u: %s\n", text, (unsigned)pos, why);
        return -1;
    }
    return ppc_expr_match(&e, r, 0, NULL);
}

/* Every expression in yes matches r, none in no does. */
static int all(const struct ppc_record *r, const char *const *yes, const char *const *no)
{
    int ok = 1;

    for (; yes && *yes; yes++) {
        if (m(*yes, r) != 1) {
            printf("     should match: %s\n", *yes);
            ok = 0;
        }
    }
    for (; no && *no; no++) {
        if (m(*no, r) != 0) {
            printf("     should not match: %s\n", *no);
            ok = 0;
        }
    }
    return ok;
}

static void tcp4(uint8_t flags)
{
    uint32_t ip;

    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x0800);
    ip = fb_ip4(&F, 6, IP_A, IP_B, 0, 1);
    fb_tcp(&F, 50000, 443, 1000, 2000, flags);
    fb_zero(&F, 100);
    fb_ip4_end(&F, ip);
}

static void test_ethernet(void)
{
    struct ppc_record r;
    uint32_t ip;
    uint32_t u;

    tcp4(PPC_TCP_ACK);
    r = dec(PPC_PKT_OUTGOING);
    {
        const char *yes[] = { "tcp", "ip", "out", "host 192.0.2.10", "src host 192.0.2.10", "dst host 192.0.2.20",
                              "net 192.0.2.0/24", "net 0.0.0.0/0", "port 443", "dst port 443", "src port 50000",
                              "portrange 400-500", "portrange 50000-50000", "mac 02:00:00:00:00:0a",
                              "src mac 02:00:00:00:00:0a", "dst mac 02:00:00:00:00:0b", "len = 154", "len > 100",
                              "len 154-154", "len <= 154", "len >= 154", "not udp", "tcp and port 443 and out",
                              "udp or tcp", "not (udp or arp)", "time 0-1", NULL };
        const char *no[] = { "udp", "ip6", "arp", "in", "dns", "other", "icmp", "dst host 192.0.2.10",
                             "src host 192.0.2.20", "host 192.0.2.11", "host 2001:db8::a", "net 198.51.100.0/24",
                             "src port 443", "dst port 50000", "port 80", "portrange 1-442", "dst mac 02:00:00:00:00:0a",
                             "mac 02:00:00:00:00:0c", "vlan 0", "len < 154", "len > 154", "finding", "flow 1",
                             "pinned", "time 1-2", "lldp", "eapol", NULL };

        check("Ethernet IPv4 TCP, sent by this device: every term as the record says",
              (r.flags & PPC_F_DIRKNOWN) && all(&r, yes, no));
    }
    r = dec(PPC_PKT_HOST);
    check("received (the source knew): in, not out", (r.flags & PPC_F_DIRKNOWN) && m("in", &r) == 1 && m("out", &r) == 0);
    r = dec(PPC_PKT_OTHERHOST);
    check("to another host (a mirror's): in", m("in", &r) == 1 && m("out", &r) == 0);
    r = dec(PPC_PKT_BROADCAST);
    check("a broadcast received: in", m("in", &r) == 1);
    r = dec(PPC_PKT_UNKNOWN);
    check("a source that does not know: neither in nor out",
          !(r.flags & PPC_F_DIRKNOWN) && m("in", &r) == 0 && m("out", &r) == 0 && m("not in and not out", &r) == 1);

    /* DNS over UDP */
    fb_reset(&F);
    fb_eth(&F, MAC_C, MAC_A, 0x0800);
    ip = fb_ip4(&F, 17, IP_A, IP_DNS, 0, 1);
    u = fb_udp(&F, 40000, 53);
    fb_dns(&F, 0x1234, 0x0100, "example.net", 1, 0);
    fb_udp4_end(&F, ip, u);
    fb_pad(&F);
    r = dec(PPC_PKT_UNKNOWN);
    {
        const char *yes[] = { "udp", "dns", "ip", "port 53", "dst port 53", "host 192.0.2.53", "dst host 192.0.2.53",
                              "udp port 53", "dns and not tcp", NULL };
        const char *no[] = { "tcp", "mdns", "dhcp", "ntp", "dhcp6", "src port 53", "other", NULL };

        check("a DNS query over UDP: udp, dns, port 53", all(&r, yes, no));
    }
    /* DNS over TCP is dns too, as the record takes it from the port */
    fb_reset(&F);
    fb_eth(&F, MAC_C, MAC_A, 0x0800);
    ip = fb_ip4(&F, 6, IP_A, IP_DNS, 0, 1);
    fb_tcp(&F, 40001, 53, 1, 0, PPC_TCP_SYN);
    fb_ip4_end(&F, ip);
    fb_pad(&F);
    r = dec(PPC_PKT_UNKNOWN);
    check("DNS over TCP: tcp and dns", m("tcp and dns", &r) == 1 && m("udp", &r) == 0);

    /* mDNS, DHCP, NTP */
    {
        struct {
            unsigned sp, dp;
            const char *word;
        } apps[] = { { 5353, 5353, "mdns" }, { 68, 67, "dhcp" }, { 546, 547, "dhcp6" }, { 123, 123, "ntp" } };
        unsigned k;
        int ok = 1;

        for (k = 0; k < sizeof(apps) / sizeof(apps[0]); k++) {
            fb_reset(&F);
            fb_eth(&F, MAC_BCAST, MAC_A, 0x0800);
            ip = fb_ip4(&F, 17, IP_A, IP_B, 0, 1);
            u = fb_udp(&F, apps[k].sp, apps[k].dp);
            fb_zero(&F, 300);
            fb_udp4_end(&F, ip, u);
            r = dec(PPC_PKT_UNKNOWN);
            ok &= m(apps[k].word, &r) == 1 && m("udp", &r) == 1 && m("dns", &r) == 0 && m("other", &r) == 0;
        }
        check("mdns, dhcp, dhcp6 (on IPv4 here: the ports decide) and ntp by their ports", ok);
    }

    /* ICMP */
    fb_reset(&F);
    fb_eth(&F, MAC_A, MAC_B, 0x0800);
    ip = fb_ip4(&F, 1, IP_B, IP_A, 0, 1);
    fb_u8(&F, 8);
    fb_u8(&F, 0);
    fb_zero(&F, 6);
    fb_ip4_end(&F, ip);
    fb_pad(&F);
    r = dec(PPC_PKT_UNKNOWN);
    check("ICMP: icmp and ip, no port", m("icmp and ip", &r) == 1 && m("icmp6", &r) == 0 && m("port 0", &r) == 0 &&
                                           m("tcp or udp", &r) == 0);

    /* a later IPv4 fragment of TCP: tcp, but no port */
    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x0800);
    ip = fb_ip4(&F, 6, IP_A, IP_B, 185, 7);
    fb_zero(&F, 200);
    fb_ip4_end(&F, ip);
    r = dec(PPC_PKT_UNKNOWN);
    check("a later TCP fragment: tcp and its addresses, never a port",
          (r.flags & PPC_F_NONFIRST) && m("tcp and host 192.0.2.10", &r) == 1 && m("port 50000", &r) == 0 &&
              m("portrange 0-65535", &r) == 0);
}

static void test_ipv6_arp_vlan(void)
{
    struct ppc_record r;
    uint32_t ip;
    uint32_t u;

    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x86dd);
    ip = fb_ip6(&F, 17, IP6_A, IP6_B);
    u = fb_udp(&F, 40000, 443);
    fb_zero(&F, 50);
    fb_udp_end(&F, u);
    fb_ip6_end(&F, ip);
    r = dec(PPC_PKT_HOST);
    {
        const char *yes[] = { "ip6", "udp", "host 2001:db8::a", "src host 2001:db8::a", "dst host 2001:db8::b",
                              "net 2001:db8::/32", "net 2001:db8::a/128", "port 443", "in", "not ip", NULL };
        const char *no[] = { "ip", "tcp", "icmp6", "host 192.0.2.10", "net 0.0.0.0/0", "net 2001:db9::/32",
                             "dst host 2001:db8::a", "arp", "other", "out", NULL };

        check("IPv6 UDP: ip6 and its addresses, never an IPv4 one", all(&r, yes, no));
    }
    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x86dd);
    ip = fb_ip6(&F, 58, IP6_A, IP6_B);
    fb_u8(&F, 128);
    fb_u8(&F, 0);
    fb_zero(&F, 6);
    fb_ip6_end(&F, ip);
    fb_pad(&F);
    r = dec(PPC_PKT_UNKNOWN);
    check("ICMPv6: icmp6 and ip6, not icmp", m("icmp6 and ip6", &r) == 1 && m("icmp", &r) == 0);

    /* ARP who-has from A for B */
    fb_reset(&F);
    fb_eth(&F, MAC_BCAST, MAC_A, 0x0806);
    fb_u16(&F, 1);
    fb_u16(&F, 0x0800);
    fb_u8(&F, 6);
    fb_u8(&F, 4);
    fb_u16(&F, 1);
    fb_put(&F, MAC_A, 6);
    fb_put(&F, IP_A, 4);
    fb_zero(&F, 6);
    fb_put(&F, IP_B, 4);
    fb_pad(&F);
    r = dec(PPC_PKT_BROADCAST);
    {
        const char *yes[] = { "arp", "host 192.0.2.10", "src host 192.0.2.10", "dst host 192.0.2.20", "host 192.0.2.20",
                              "net 192.0.2.0/28", "mac 02:00:00:00:00:0a", "src mac 02:00:00:00:00:0a",
                              "dst mac ff:ff:ff:ff:ff:ff", "len = 60", "in", NULL };
        const char *no[] = { "ip", "ip6", "tcp", "udp", "other", "port 0", "src host 192.0.2.20", "vlan 0",
                             "dst mac 02:00:00:00:00:0a", NULL };

        check("ARP: the sender and target IPv4 addresses as host, the frame's MACs as mac", all(&r, yes, no));
    }

    /* 802.1Q, VLAN 20, carrying IPv4 UDP */
    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x8100);
    fb_vlan(&F, 20, 0x0800);
    ip = fb_ip4(&F, 17, IP_A, IP_B, 0, 1);
    u = fb_udp(&F, 1000, 2000);
    fb_zero(&F, 30);
    fb_udp4_end(&F, ip, u);
    r = dec(PPC_PKT_UNKNOWN);
    check("an 802.1Q frame: vlan 20, and what it carries",
          r.vlan == 20 && m("vlan 20 and ip and udp and port 2000 and mac 02:00:00:00:00:0a", &r) == 1 &&
              m("vlan 21", &r) == 0 && m("vlan 0", &r) == 0);
    /* QinQ: 802.1ad outer 100, 802.1Q inner 20 */
    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x88a8);
    fb_vlan(&F, 100, 0x8100);
    fb_vlan(&F, 20, 0x0800);
    ip = fb_ip4(&F, 17, IP_A, IP_B, 0, 1);
    u = fb_udp(&F, 1000, 2000);
    fb_zero(&F, 30);
    fb_udp4_end(&F, ip, u);
    r = dec(PPC_PKT_UNKNOWN);
    check("QinQ: the outer tag's id", r.vlan == 100 && m("vlan 100 and udp", &r) == 1 && m("vlan 20", &r) == 0);
    /* untagged: no vlan, even vlan 0 */
    tcp4(PPC_TCP_ACK);
    r = dec(PPC_PKT_UNKNOWN);
    check("an untagged frame has no VLAN, not even 0", m("vlan 0", &r) == 0 && m("not vlan 0", &r) == 1);
    /* a tag cut short */
    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x8100);
    fb_u8(&F, 0);
    r = dec(PPC_PKT_UNKNOWN);
    check("a tag cut before its id: tagged, malformed, VLAN unknown (0)",
          (r.flags & PPC_F_VLAN) && (r.flags & PPC_F_MALFORMED) && r.vlan == 0 && m("other", &r) == 1);
}

static void test_l2(void)
{
    struct ppc_record r;
    struct pf_lldp l = { 1, 0, "Gi1/0/14", 120, "sw-access-12.example.net", "desk 3.14", 0x14, 0x04, 20, 30, 2, 0 };
    struct pf_cdp c = { 1, "sw-access-12.example.net", "GigabitEthernet1/0/14", 0x28, 20, 30, 180, 2 };
    struct pf_bpdu b = { 1, 3, 2, 0x3c, 0x8000, 0, 4, 0x8000, 1, 0x8001, 0, 2, "region-a" };

    pf_lldp_frame(&F, &l);
    r = dec(PPC_PKT_UNKNOWN);
    check("LLDP: lldp, not other", m("lldp", &r) == 1 && m("other", &r) == 0 && m("cdp or stp or eapol", &r) == 0);
    pf_cdp_frame(&F, &c);
    r = dec(PPC_PKT_UNKNOWN);
    check("CDP: cdp, not other", m("cdp", &r) == 1 && m("other", &r) == 0);
    pf_bpdu_frame(&F, &b);
    r = dec(PPC_PKT_UNKNOWN);
    check("STP: stp, not other", m("stp", &r) == 1 && m("other", &r) == 0);
    pf_eapol_frame(&F, 1, 0, 1, 1, 1, NULL, 0, 0);
    r = dec(PPC_PKT_UNKNOWN);
    check("EAPOL: eapol, not other", m("eapol", &r) == 1 && m("other", &r) == 0);

    fb_reset(&F);
    fb_eth(&F, MAC_BCAST, MAC_A, 0x88b5);
    fb_zero(&F, 46);
    r = dec(PPC_PKT_UNKNOWN);
    check("another ethertype: other, and its MACs", m("other and mac 02:00:00:00:00:0a", &r) == 1 && m("ip or arp", &r) == 0);
    fb_reset(&F);
    fb_put(&F, MAC_A, 6);
    fb_put(&F, MAC_B, 4);
    r = dec(PPC_PKT_UNKNOWN);
    check("a runt: other, no MAC (not even zeros), no address",
          r.info == PPC_INFO_RUNT && m("other", &r) == 1 && m("mac 00:00:00:00:00:00", &r) == 0 &&
              m("host 0.0.0.0", &r) == 0 && m("len = 10", &r) == 1);
}

static void test_air(void)
{
    static uint8_t buf[2048];
    struct ppc_record r;
    struct ppc_air_frame f;
    char t[96];
    uint32_t i;
    int found = 0;
    int ok = 1;

    for (i = 0; i < 2000 && !found; i++) {
        uint32_t n = ppc_synth_air_frame(i, 1, buf);

        ppc_air_decode(NULL, buf, n, n, &r, &f);
        found = r.src[14] && (r.b & PPC_AIRF_TA_PSEUDO) && memcmp(r.src, r.src + 8, 6) != 0;
    }
    check("AIR: a frame from a station (a pseudonym) to its access point", found);
    check("AIR: smac and dmac are the TA and RA as stored", memcmp(r.smac, r.src, 6) == 0 && memcmp(r.dmac, r.dst, 6) == 0);
    snprintf(t, sizeof(t), "src mac %02x:%02x:%02x:%02x:%02x:%02x", r.smac[0], r.smac[1], r.smac[2], r.smac[3], r.smac[4],
             r.smac[5]);
    ok &= m(t, &r) == 1 && m(t + 4, &r) == 1;
    snprintf(t, sizeof(t), "dst mac %02x:%02x:%02x:%02x:%02x:%02x", r.dmac[0], r.dmac[1], r.dmac[2], r.dmac[3], r.dmac[4],
             r.dmac[5]);
    ok &= m(t, &r) == 1;
    snprintf(t, sizeof(t), "mac %02x:%02x:%02x:%02x:%02x:%02x", r.src[8], r.src[9], r.src[10], r.src[11], r.src[12],
             r.src[13]);
    ok &= m(t, &r) == 1;
    check("AIR: mac matches the transmitter's pseudonym, the receiver and the BSSID", ok);
    snprintf(t, sizeof(t), "src mac %02x:%02x:%02x:%02x:%02x:%02x", r.src[8], r.src[9], r.src[10], r.src[11], r.src[12],
             r.src[13]);
    check("AIR: src mac is the transmitter only, never the BSSID",
          memcmp(r.smac, r.src + 8, 6) == 0 || m(t, &r) == 0);
    {
        const char *yes[] = { "other", "not ip", "not in and not out", NULL };
        const char *no[] = { "ip", "ip6", "arp", "tcp", "udp", "dns", "dhcp", "mdns", "ntp", "lldp", "cdp", "stp", "eapol",
                             "in", "out", "port 0", "portrange 0-65535", "vlan 0", "host 0.0.0.0", "net 0.0.0.0/0", NULL };

        check("AIR: every frame is other; no IP word, port, VLAN or direction", all(&r, yes, no));
    }
    r.wire_len = 300;
    check("AIR: len is the 802.11 frame's", m("len = 300", &r) == 1);
}

/* ---- context: time, findings, pins, flows, evicted records ---------------------------------------- */

static void test_context(void)
{
    struct ppc_record r;
    struct ppc_expr e;
    struct ppc_expr_ctx cx;
    struct ppc_flow *fl = ppc_flow_new();
    struct ppc_record a;
    struct ppc_record b;
    uint32_t ida;
    uint32_t idb;
    char t[64];
    uint32_t ip;

    tcp4(PPC_TCP_ACK);
    r = dec(PPC_PKT_UNKNOWN);
    r.rel_ns = 1500000000ull;
    check("time: from inclusive, to exclusive, decimals",
          m("time 1-2", &r) == 1 && m("time 1.5-2", &r) == 1 && m("time 0-1.5", &r) == 0 &&
              m("time 1.499999999-1.500000001", &r) == 1 && m("time 0-1", &r) == 0 && m("time 2-3", &r) == 0);
    r.signal = PPC_SIG_RETRANS | (uint16_t)(PPC_DIAG_TCP_RETRANS << PPC_DIAG_SHIFT);
    check("finding: any, the one named, never another",
          m("finding", &r) == 1 && m("finding retrans", &r) == 1 && m("finding rst", &r) == 0 &&
              m("finding retrans or finding rst", &r) == 1);
    r.signal = (uint16_t)(PPC_DIAG_TCP_SYN << PPC_DIAG_SHIFT);
    check("a diagnosis alone is no finding", m("finding", &r) == 0);
    r.signal = PPC_SIG_DNS_NOREPLY;
    check("a late finding by its name", m("finding dnsnoreply", &r) == 1 && m("finding synunanswered", &r) == 0);
    ppc_expr_compile("pinned and tcp", &e, NULL, NULL, 0);
    check("pinned: as the caller says", ppc_expr_match(&e, &r, 1, NULL) == 1 && ppc_expr_match(&e, &r, 0, NULL) == 0);

    /* flows through the flow table, as flowof finds them */
    check("the flow table allocates", fl != NULL);
    if (!fl) {
        return;
    }
    tcp4(PPC_TCP_SYN);
    a = dec(PPC_PKT_UNKNOWN);
    ppc_flow_frame(fl, &a, F.b, F.n, 54, 1);
    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_C, 0x0800);
    ip = fb_ip4(&F, 6, IP_C, IP_B, 0, 1);
    fb_tcp(&F, 40000, 80, 1, 0, PPC_TCP_SYN);
    fb_ip4_end(&F, ip);
    fb_pad(&F);
    b = dec(PPC_PKT_UNKNOWN);
    b.rel_ns = 1000;
    ppc_flow_frame(fl, &b, F.b, F.n, 54, 2);
    ida = ppc_flow_of(fl, &a);
    idb = ppc_flow_of(fl, &b);
    memset(&cx, 0, sizeof(cx));
    cx.flow = fl;
    snprintf(t, sizeof(t), "flow %u", (unsigned)ida);
    ppc_expr_compile(t, &e, NULL, NULL, 0);
    check("flow: a packet of the flow matches, a packet of another does not",
          ida && idb && ida != idb && ppc_expr_match(&e, &a, 0, &cx) == 1 && ppc_expr_match(&e, &b, 0, &cx) == 0);
    {
        struct ppc_record back = a;

        /* the answer from b to a is the same flow */
        memcpy(back.src, a.dst, 16);
        memcpy(back.dst, a.src, 16);
        back.sport = a.dport;
        back.dport = a.sport;
        check("flow: both ways", ppc_expr_match(&e, &back, 0, &cx) == 1);
    }
    cx.flow = NULL;
    check("flow: nothing without the flow table, or without a context",
          ppc_expr_match(&e, &a, 0, &cx) == 0 && ppc_expr_match(&e, &a, 0, NULL) == 0 &&
              (ppc_expr_compile("not flow 1", &e, NULL, NULL, 0), ppc_expr_match(&e, &a, 0, NULL)) == 1);
    ppc_flow_free(fl);

    /* a packet whose bytes left the buffer is judged as before */
    {
        struct ppc_store s;
        struct ppc_record x;
        const struct ppc_record *got;
        uint32_t k;
        uint32_t first;
        int ok = 1;

        ppc_store_init(&s, 64, 1024);
        tcp4(PPC_TCP_ACK);
        x = dec(PPC_PKT_OUTGOING);
        x.signal = PPC_SIG_RST;
        first = ppc_store_add(&s, &x, F.b, F.n);
        for (k = 0; k < 20; k++) {
            struct ppc_record y = dec(PPC_PKT_HOST);

            ppc_store_add(&s, &y, F.b, F.n);
        }
        got = ppc_store_get(&s, first);
        ok = got && !ppc_store_has_bytes(&s, got);
        ok = ok && m("out and tcp and port 443 and host 192.0.2.20 and mac 02:00:00:00:00:0b and finding rst and len = 154",
                     got) == 1;
        check("a record whose bytes left the buffer (summary only) matches as before", ok);
        ppc_store_free(&s);
    }
}

/* ---- the view --------------------------------------------------------------------------------- */

static void test_view(void)
{
    struct ppc_store s;
    struct ppc_view v;
    struct ppc_filter f;
    uint32_t k;
    uint32_t want = 0;
    uint32_t pin_seq = 0;
    int ok = 1;

    ppc_store_init(&s, 1024, 1u << 20);
    for (k = 0; k < 600; k++) {
        struct ppc_record r;
        uint32_t ip;
        uint32_t u;

        fb_reset(&F);
        fb_eth(&F, MAC_B, k % 2 ? MAC_A : MAC_C, 0x0800);
        ip = fb_ip4(&F, k % 3 ? 17 : 6, k % 2 ? IP_A : IP_C, IP_B, 0, 1);
        if (k % 3) {
            u = fb_udp(&F, 1000 + k, k % 5 ? 53 : 123);
            fb_zero(&F, k % 50);
            fb_udp4_end(&F, ip, u);
        } else {
            fb_tcp(&F, 1000 + k, 443, 1, 0, PPC_TCP_ACK);
            fb_zero(&F, k % 50);
            fb_ip4_end(&F, ip);
        }
        fb_pad(&F);
        r = dec(k % 4 ? PPC_PKT_HOST : PPC_PKT_OUTGOING);
        r.rel_ns = (uint64_t)k * 10000000ull;
        ppc_store_add(&s, &r, F.b, F.n);
        if (k % 3 && k % 5 && k % 2 && r.rel_ns >= 1000000000ull && r.rel_ns < 4000000000ull) {
            want++;
        }
    }
    ppc_view_init(&v, 1024);
    memset(&f, 0, sizeof(f));
    f.classes = PPC_CLASSES_ALL;
    ok = ppc_expr_compile("dns and src host 192.0.2.10 and time 1-4", &f.expr, NULL, NULL, 0) == 0;
    ppc_view_set(&v, &s, 1, PPC_SORT_TIME, &f);
    check("a view with an expression holds exactly its packets, in one pass", ok && ppc_view_count(&v) == want && want > 0);
    for (k = 0; k < ppc_view_count(&v) && ok; k++) {
        const struct ppc_record *r = ppc_store_get(&s, ppc_view_at(&v, k));

        ok = r && r->app == PPC_APP_DNS && memcmp(r->src, IP_A, 4) == 0;
    }
    check("and every packet in it is one", ok);
    f.classes = 1u << PPC_CLASS_TCP; /* a chip the expression cannot meet */
    ppc_view_set(&v, &s, 2, PPC_SORT_TIME, &f);
    check("the expression is ANDed with the chips", ppc_view_count(&v) == 0);
    f.classes = PPC_CLASSES_ALL;
    f.port = 123;
    ppc_expr_compile("udp and not dns", &f.expr, NULL, NULL, 0);
    ppc_view_set(&v, &s, 3, PPC_SORT_TIME, &f);
    want = 0;
    for (k = 0; k < 600; k++) {
        want += k % 3 && !(k % 5);
    }
    check("and with the port chip", ppc_view_count(&v) == want);

    /* pinned: the store's pins, in the ring and in the pinned view */
    f.port = 0;
    ppc_expr_compile("pinned and tcp", &f.expr, NULL, NULL, 0);
    ppc_store_pin(&s, 3); /* seq 3 is k 2: UDP */
    ppc_store_pin(&s, 4); /* seq 4 is k 3: TCP */
    pin_seq = 4;
    ppc_view_set(&v, &s, 4, PPC_SORT_TIME, &f);
    check("pinned in an expression reads the store's pins", ppc_view_count(&v) == 1 && ppc_view_at(&v, 0) == pin_seq);
    f.pinned = 1;
    ppc_view_set(&v, &s, 5, PPC_SORT_TIME, &f);
    ppc_view_prepare(&v, &s, 0);
    check("the pinned view keeps the pins the expression takes", ppc_view_count(&v) == 1 && ppc_view_at(&v, 0) == pin_seq);
    f.pinned = 0;

    /* no context: flow terms keep nothing; ppc_filter_match judges without pins */
    ppc_expr_compile("flow 1", &f.expr, NULL, NULL, 0);
    ppc_view_set(&v, &s, 6, PPC_SORT_TIME, &f);
    check("flow terms keep nothing without the flow table", ppc_view_count(&v) == 0);
    ppc_expr_compile("pinned", &f.expr, NULL, NULL, 0);
    check("ppc_filter_match: an expression's pinned is false there, true through _ex",
          !ppc_filter_match(&f, ppc_store_get(&s, 4)) && ppc_filter_match_ex(&f, ppc_store_get(&s, 4), 1, NULL));
    memset(&f.expr, 0, sizeof(f.expr));
    ppc_view_set(&v, &s, 7, PPC_SORT_TIME, &f);
    check("no expression (zeroed): every packet", ppc_view_count(&v) == 600);
    ppc_view_free(&v);
    ppc_store_free(&s);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    test_compile();
    test_ethernet();
    test_ipv6_arp_vlan();
    test_l2();
    test_air();
    test_context();
    test_view();
    printf("ppc_expr_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
