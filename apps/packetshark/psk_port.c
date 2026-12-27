/*
 * PacketShark PORT in words. See psk_port.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_port.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define DOT " \xc2\xb7 "
/* Switches announce LLDP every 30 s by default (IEEE 802.1AB msgTxInterval)
 * and CDP every 60 s: three LLDP intervals and a grace before the screen
 * says nothing was heard, and what that may mean. */
#define ANNOUNCE_S 30u
#define QUIET_MS 95000u

/* ---- small things ----------------------------------------------------------------------- */

static const char *plural(uint32_t n)
{
    return n == 1 ? "" : "S";
}

/* More text after what is there, never past the buffer. */
static void more(char *buf, size_t buflen, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void more(char *buf, size_t buflen, const char *fmt, ...)
{
    size_t o = strlen(buf);
    va_list ap;

    if (o + 1 >= buflen) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(buf + o, buflen - o, fmt, ap);
    va_end(ap);
}

/* One more part of a line of parts, after a middle dot when it is not the
 * first. */
static void part(char *buf, size_t buflen, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void part(char *buf, size_t buflen, const char *fmt, ...)
{
    size_t o = strlen(buf);
    va_list ap;

    if (o && o + sizeof(DOT) < buflen) {
        memcpy(buf + o, DOT, sizeof(DOT));
        o += sizeof(DOT) - 1;
    }
    if (o + 1 >= buflen) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(buf + o, buflen - o, fmt, ap);
    va_end(ap);
}

static const char *count(uint64_t n, char *buf, size_t buflen)
{
    return psk_fmt_count(n, buf, buflen);
}

/* A time into the capture: "00:42". */
static const char *at(uint64_t us, char *buf, size_t buflen)
{
    return psk_fmt_elapsed(us / 1000u, buf, buflen);
}

static void upper(char *s)
{
    for (; *s; s++) {
        if (*s >= 'a' && *s <= 'z') {
            *s = (char)(*s - 'a' + 'A');
        }
    }
}

/* Whether the buffer still holds a packet. */
static int in_buffer(const struct psk_model *m, uint32_t seq)
{
    return seq != 0 && m->c.first_seq != 0 && seq >= m->c.first_seq && seq <= m->c.last_seq;
}

static bool running(const struct psk_model *m)
{
    return m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD;
}

static struct psk_diag_line *add_line(struct psk_diag_line *out, unsigned *n, unsigned max, unsigned sev, unsigned tag)
{
    struct psk_diag_line *l;

    if (*n >= max) {
        return NULL;
    }
    l = &out[(*n)++];
    memset(l, 0, sizeof(*l));
    l->sev = (uint8_t)sev;
    l->tag = (uint8_t)tag;
    return l;
}

/* A line that opens its packet: only while the buffer holds it. Says so
 * when it has left. */
static void go_open_say(const struct psk_model *m, struct psk_diag_line *l, uint32_t seq, bool say)
{
    char a[24];

    if (in_buffer(m, seq)) {
        l->go = PSK_GO_OPEN;
        l->seq = seq;
        if (say) {
            more(l->why, sizeof(l->why), " Packet #%s opens.", count(seq, a, sizeof(a)));
        }
    } else if (seq) {
        more(l->why, sizeof(l->why), " Its packet has left the buffer.");
    }
}

static void go_open(const struct psk_model *m, struct psk_diag_line *l, uint32_t seq)
{
    go_open_say(m, l, seq, true);
}

/* A line that lists every packet to or from a sender: its MAC, or a
 * router's address (the view's FILTER BY host). */
static void go_host(struct psk_diag_line *l, const char *host)
{
    l->go = PSK_GO_HOST;
    l->classes = PPC_CLASSES_ALL;
    snprintf(l->host, sizeof(l->host), "%s", host);
}

/* ---- what the model holds ---------------------------------------------------------------- */

static bool is_wifi(const struct psk_model *m)
{
    return strncmp(m->iface, "wlan", 4) == 0;
}

static unsigned cfilter_of(const struct psk_model *m, unsigned cfilter)
{
    return m->have_port_lists ? m->port.head.cfilter : cfilter;
}

/* IP AND ARP and DNS AND DHCP pass IP, IPv6 and ARP only: no layer 2
 * control frame (PORT.md §2). */
static bool keeps_l2_out(unsigned cf)
{
    return cf == PPC_CFILTER_IP || cf == PPC_CFILTER_NAMES;
}

uint64_t psk_port_listened_ms(const struct psk_model *m)
{
    return m->have_port_lists ? m->port.head.listen_ms : m->c.elapsed_ms;
}

/* The capture clock now, as near as the model knows it. */
static uint64_t now_us(const struct psk_model *m)
{
    uint64_t s = m->c.elapsed_ms * 1000u;

    return m->have_port_lists && m->port.head.now_us > s ? m->port.head.now_us : s;
}

/* "12 S AGO" while the capture runs, "AT 03:12" once it has stopped. */
static const char *ago(const struct psk_model *m, uint64_t last_us, char *buf, size_t buflen)
{
    uint64_t now = now_us(m);
    uint64_t s = now > last_us ? (now - last_us) / 1000000u : 0;
    char t[24];

    if (!running(m)) {
        snprintf(buf, buflen, "LAST AT %s", at(last_us, t, sizeof(t)));
    } else if (s < 120u) {
        snprintf(buf, buflen, "%u S AGO", (unsigned)s);
    } else {
        snprintf(buf, buflen, "%u MIN AGO", (unsigned)(s / 60u));
    }
    return buf;
}

static const char *proto_word(unsigned proto)
{
    return proto == PPC_L2C_LLDP ? "LLDP" : proto == PPC_L2C_CDP ? "CDP" : "";
}

/* The neighbour PORT headlines, from the lists: flagged primary, else the
 * first. NULL before an answer, or with none. */
static const struct ppc_evt_port_nbr *primary(const struct psk_model *m)
{
    uint32_t i;

    if (!m->have_port_lists || m->port.nnbr == 0) {
        return NULL;
    }
    for (i = 0; i < m->port.nnbr; i++) {
        if (m->port.nbr[i].nflags & PPC_PN_PRIMARY) {
            return &m->port.nbr[i];
        }
    }
    return &m->port.nbr[0];
}

/* A neighbour that advertises capabilities and none of a switch's: a phone
 * or a computer running an LLDP agent. */
static bool station(const struct ppc_evt_port_nbr *n)
{
    return n && n->caps != 0 && !(n->caps & PPC_CAP_INFRA);
}

static void caps_words(uint16_t caps, char *buf, size_t buflen)
{
    static const struct {
        uint16_t bit;
        const char *word;
    } w[] = {
        { PPC_CAP_BRIDGE, "BRIDGE" },     { PPC_CAP_ROUTER, "ROUTER" },   { PPC_CAP_WLAN_AP, "WLAN AP" },
        { PPC_CAP_PHONE, "PHONE" },       { PPC_CAP_STATION, "STATION" }, { PPC_CAP_REPEATER, "REPEATER" },
        { PPC_CAP_DOCSIS, "DOCSIS" },     { PPC_CAP_CVLAN, "C-VLAN" },    { PPC_CAP_SVLAN, "S-VLAN" },
        { PPC_CAP_TPMR, "TPMR" },         { PPC_CAP_OTHER, "OTHER" },
    };
    unsigned i;
    size_t o;

    buf[0] = '\0';
    for (i = 0; i < sizeof(w) / sizeof(w[0]); i++) {
        if (caps & w[i].bit) {
            o = strlen(buf);
            snprintf(buf + o, buflen - o, "%s%s", o ? ", " : "", w[i].word);
        }
    }
}

static const char *stp_version(uint8_t v)
{
    return v == 0 ? "STP" : v == 2 ? "RSTP" : v == 3 ? "MSTP" : "STP";
}

/* The port role a BPDU says (RST and MST BPDUs carry one). */
static const char *stp_role(uint8_t bflags, uint8_t version)
{
    static const char *const role[4] = { "", "ALTERNATE OR BACKUP", "ROOT", "DESIGNATED" };

    return version >= 2 ? role[(bflags & PPC_STP_FLAG_ROLE) >> 2] : "";
}

/* EAP types an authenticator asks for (RFC 3748 and the IANA registry). */
static const char *eap_word(uint8_t t, char *buf, size_t buflen)
{
    switch (t) {
    case 1:
        return "IDENTITY";
    case 4:
        return "MD5";
    case 13:
        return "TLS";
    case 21:
        return "TTLS";
    case 25:
        return "PEAP";
    case 26:
        return "MSCHAPV2";
    case 43:
        return "FAST";
    default:
        snprintf(buf, buflen, "TYPE %u", (unsigned)t);
        return buf;
    }
}

/* Operational MAU types of twisted-pair Ethernet (RFC 4836, IANA-MAU-MIB);
 * any other is named by its number. */
static const char *mau_word(uint16_t mau, char *buf, size_t buflen)
{
    switch (mau) {
    case 10:
        return "10BASE-T HALF DUPLEX";
    case 11:
        return "10BASE-T FULL DUPLEX";
    case 15:
        return "100BASE-TX HALF DUPLEX";
    case 16:
        return "100BASE-TX FULL DUPLEX";
    case 29:
        return "1000BASE-T HALF DUPLEX";
    case 30:
        return "1000BASE-T FULL DUPLEX";
    default:
        snprintf(buf, buflen, "MAU TYPE %u", (unsigned)mau);
        return buf;
    }
}

/* Tenths of a watt: "15.4 W". */
static const char *watts(uint16_t dw, char *buf, size_t buflen)
{
    snprintf(buf, buflen, "%u.%u W", (unsigned)(dw / 10u), (unsigned)(dw % 10u));
    return buf;
}

static const char *iface_upper(const struct psk_model *m, char *buf, size_t buflen)
{
    snprintf(buf, buflen, "%s", m->iface[0] ? m->iface : "THE INTERFACE");
    upper(buf);
    return buf;
}

/* How many of the helper's events of one kind the lists hold. */
static unsigned events_of(const struct psk_model *m, unsigned kind, unsigned sev_min)
{
    unsigned n = 0;
    uint32_t i;

    for (i = 0; m->have_port_lists && i < m->port.nevt; i++) {
        if (m->port.evt[i].kind == kind && m->port.evt[i].sev >= sev_min) {
            n++;
        }
    }
    return n;
}

/* The groups the socket joined, by name, for what was not joined. */
static void groups_not_joined(uint32_t joined, char *buf, size_t buflen)
{
    static const struct {
        uint32_t bit;
        const char *word;
    } g[] = { { PPC_PJ_LLDP, "LLDP" },   { PPC_PJ_CDP, "CDP" },   { PPC_PJ_STP, "SPANNING TREE" },
              { PPC_PJ_PAE, "802.1X" }, { PPC_PJ_PVST, "PVST+" }, { PPC_PJ_D6, "DHCPV6" } };
    unsigned i;

    buf[0] = '\0';
    for (i = 0; i < sizeof(g) / sizeof(g[0]); i++) {
        if (!(joined & g[i].bit)) {
            size_t o = strlen(buf);

            snprintf(buf + o, buflen - o, "%s%s", o ? ", " : "", g[i].word);
        }
    }
}

static unsigned joined_n(uint32_t joined)
{
    unsigned n = 0;
    unsigned b;

    for (b = 0; b < 6; b++) {
        n += (joined >> b) & 1u;
    }
    return n;
}

/* ---- kinds and state ---------------------------------------------------------------------- */

const char *psk_port_tag_word(unsigned tag)
{
    switch (tag) {
    case PSK_TAG_ADVERTISED:
        return "ADVERTISED";
    case PSK_TAG_SEEN:
        return "SEEN";
    case PSK_TAG_INFERRED:
        return "INFERRED";
    default:
        return "";
    }
}

unsigned psk_port_state(const struct psk_model *m, unsigned cfilter)
{
    if (m->air) {
        return PSK_PS_NONE;
    }
    if (m->have_port_id && m->pid.src != PPC_PS_NONE) {
        return PSK_PS_HEARD;
    }
    if (is_wifi(m)) {
        return PSK_PS_WIFI;
    }
    if (keeps_l2_out(cfilter_of(m, cfilter))) {
        return PSK_PS_FILTERED;
    }
    return PSK_PS_LISTENING;
}

/* ---- the headline ------------------------------------------------------------------------- */

void psk_port_hero(const struct psk_model *m, unsigned cfilter, struct psk_port_hero *h)
{
    const struct ppc_evt_port_id *id = &m->pid;
    unsigned cf = cfilter_of(m, cfilter);
    char a[24];
    char b[24];

    memset(h, 0, sizeof(*h));
    h->state = (uint8_t)psk_port_state(m, cfilter);
    switch (h->state) {
    case PSK_PS_HEARD: {
        const struct ppc_evt_port_nbr *p = primary(m);

        snprintf(h->port, sizeof(h->port), "%s", id->port);
        if (id->name[0]) {
            snprintf(h->name, sizeof(h->name), "%s", id->name);
        } else if (id->chassis[0]) {
            snprintf(h->name, sizeof(h->name), "CHASSIS %s", id->chassis);
        } else {
            snprintf(h->name, sizeof(h->name), "A SWITCH THAT GAVE NO NAME");
        }
        snprintf(h->desc, sizeof(h->desc), "%s", id->port_desc);
        snprintf(h->from, sizeof(h->from), "ADVERTISED BY %s", proto_word(id->src));
        part(h->from, sizeof(h->from), "%s", ago(m, id->last_us, a, sizeof(a)));
        if (in_buffer(m, id->seq)) {
            part(h->from, sizeof(h->from), "PACKET %s", count(id->seq, b, sizeof(b)));
            h->seq = id->seq;
        } else if (id->seq) {
            part(h->from, sizeof(h->from), "ITS PACKET HAS LEFT THE BUFFER");
        }
        if (m->mirror) {
            /* rule 50: both readings of what was heard */
            snprintf(h->note, sizeof(h->note),
                     "SEEN ON THE MIRROR: THIS CABLE'S SWITCH PORT, OR A NEIGHBOUR OF A PORT THAT IS COPIED. NOT CERTAIN "
                     "WHICH");
        } else if (p && station(p)) {
            snprintf(h->note, sizeof(h->note),
                     "THE NEIGHBOUR ADVERTISES AS A STATION (A PHONE OR A COMPUTER), NOT AS A SWITCH: THE SWITCH "
                     "ITSELF MAY SEND NOTHING HERE");
        } else if (id->nbrs > 1) {
            snprintf(h->note, sizeof(h->note), "%u NEIGHBOURS ADVERTISE HERE: SEE NEIGHBOURS", (unsigned)id->nbrs);
        }
        break;
    }
    case PSK_PS_WIFI:
        snprintf(h->name, sizeof(h->name), "WI-FI");
        snprintf(h->desc, sizeof(h->desc), "SWITCH PROTOCOLS DO NOT CROSS WI-FI");
        snprintf(h->note, sizeof(h->note), "ROUTERS AND IPV6 ARE WHAT THIS LINK CAN SHOW: SEE ROUTERS AND IPV6");
        break;
    case PSK_PS_FILTERED:
        snprintf(h->name, sizeof(h->name), "SWITCH PROTOCOLS NOT CAPTURED");
        snprintf(h->desc, sizeof(h->desc), "FILTER %s PASSES IP, IPV6 AND ARP ONLY", psk_cfilter_label((enum ppc_cfilter)cf));
        snprintf(h->note, sizeof(h->note), "A CAPTURE WITH THE FILTER EVERYTHING HEARS WHAT THE SWITCH ANNOUNCES");
        break;
    case PSK_PS_LISTENING: {
        uint64_t ms = psk_port_listened_ms(m);

        snprintf(h->name, sizeof(h->name), "LISTENING FOR THE SWITCH");
        snprintf(h->desc, sizeof(h->desc), "LISTENED %s" DOT "SWITCHES USUALLY ANNOUNCE EVERY %u S",
                 psk_fmt_elapsed(ms, a, sizeof(a)), ANNOUNCE_S);
        if (m->have_port && !(m->pt.joined & PPC_PJ_TRIED)) {
            snprintf(h->note, sizeof(h->note),
                     "THIS SOURCE JOINED NO SWITCH GROUP: WHAT THE SWITCH ANNOUNCES ARRIVES ONLY BY CHANCE");
        } else if (ms >= QUIET_MS) {
            snprintf(h->note, sizeof(h->note),
                     "NOTHING HEARD IN %s. THE SWITCH MAY NOT SEND LLDP OR CDP, OR NOT ON THIS PORT: ORDINARY ON "
                     "MANY NETWORKS",
                     psk_fmt_elapsed(ms, b, sizeof(b)));
        }
        break;
    }
    default:
        break;
    }
}

/* The neighbour's power words are about power it takes, not power it gives:
 * a phone's PC port, say. LLDP says PSE of a source, and CDP's power is
 * always an allocation; what is neither is a powered device. */
static bool takes_power(uint8_t poe)
{
    return (poe & PPC_POE_ADVERTISED) && !(poe & (PPC_POE_PSE | PPC_POE_ALLOC));
}

/* ---- the chips ---------------------------------------------------------------------------- */

void psk_port_chips(const struct psk_model *m, char out[PSK_PORT_CHIPS][24])
{
    const struct ppc_evt_port_id *id = &m->pid;
    bool heard = m->have_port_id && id->src != PPC_PS_NONE && !m->air;
    char w[16];

    memset(out, 0, sizeof(char[PSK_PORT_CHIPS][24]));
    if (m->air) {
        return;
    }
    if (heard && id->vlan) {
        snprintf(out[PSK_CHIP_VLAN], 24, "VLAN %u", (unsigned)id->vlan);
    } else if (m->have_port && m->pt.tagged) {
        snprintf(out[PSK_CHIP_VLAN], 24, "TAGGED FRAMES");
    }
    if (heard && id->voice_vlan) {
        snprintf(out[PSK_CHIP_VOICE], 24, "VOICE %u", (unsigned)id->voice_vlan);
    }
    if (heard && (id->poe & PPC_POE_ADVERTISED) && !takes_power(id->poe)) {
        if (id->poe & PPC_POE_ALLOC) {
            snprintf(out[PSK_CHIP_POWER], 24, "POE %s", watts(id->poe_alloc_dw, w, sizeof(w)));
        } else if (id->poe & PPC_POE_CLASS) {
            snprintf(out[PSK_CHIP_POWER], 24, "POE CLASS %u", (unsigned)id->poe_class);
        } else {
            snprintf(out[PSK_CHIP_POWER], 24, "POE");
        }
    }
    if (m->have_port && m->pt.eapol) {
        snprintf(out[PSK_CHIP_DOT1X], 24, "%s", m->pt.eap_req ? "802.1X ASKED" : "802.1X");
    }
}

unsigned psk_port_chip_tile(unsigned chip)
{
    switch (chip) {
    case PSK_CHIP_POWER:
        return PSK_TILE_POWER;
    case PSK_CHIP_DOT1X:
        return PSK_TILE_ACCESS;
    default:
        return PSK_TILE_VLAN;
    }
}

/* ---- the tiles ---------------------------------------------------------------------------- */

/* The IPv4 router a DHCP server named, from the network's lists when the
 * model has them; and which server named it. */
static const struct ppc_evt_net_srv *ipv4_router(const struct psk_model *m)
{
    uint32_t i;

    for (i = 0; m->have_net_lists && i < m->net.nservers; i++) {
        if (m->net.srv[i].router[0]) {
            return &m->net.srv[i];
        }
    }
    return NULL;
}

static void tile_link(const struct psk_model *m, struct psk_port_tile *t)
{
    const struct ppc_evt_port_nbr *p = primary(m);
    char a[32];

    t->tag = PSK_TAG_SEEN;
    if (m->speed) {
        snprintf(t->value, sizeof(t->value), "%u MBIT/S", (unsigned)m->speed);
        snprintf(t->sub, sizeof(t->sub), "AS THIS INTERFACE REPORTS IT");
    } else if (is_wifi(m)) {
        snprintf(t->value, sizeof(t->value), "WI-FI");
        snprintf(t->sub, sizeof(t->sub), "A WI-FI LINK REPORTS NO SPEED HERE");
    } else {
        snprintf(t->value, sizeof(t->value), "SPEED NOT REPORTED");
        snprintf(t->sub, sizeof(t->sub), "THE INTERFACE GAVE NO SPEED");
    }
    if (p && p->mau_type) {
        part(t->sub, sizeof(t->sub), "SWITCH: %s", mau_word(p->mau_type, a, sizeof(a)));
    } else if (p && p->duplex) {
        part(t->sub, sizeof(t->sub), "SWITCH: %s DUPLEX", p->duplex == 2 ? "FULL" : "HALF");
    }
}

static void tile_vlan(const struct psk_model *m, struct psk_port_tile *t)
{
    const struct ppc_evt_port_id *id = &m->pid;
    bool heard = m->have_port_id && id->src != PPC_PS_NONE;
    char a[24];

    if (heard && id->vlan) {
        t->tag = PSK_TAG_ADVERTISED;
        snprintf(t->value, sizeof(t->value), "VLAN %u", (unsigned)id->vlan);
        snprintf(t->sub, sizeof(t->sub), "%s", id->src == PPC_PS_CDP ? "NATIVE VLAN, BY CDP" : "PORT VLAN, BY LLDP");
        if (id->voice_vlan) {
            part(t->sub, sizeof(t->sub), "VOICE %u", (unsigned)id->voice_vlan);
        }
        if (m->pt.tagged) {
            part(t->sub, sizeof(t->sub), "TAGGED FRAMES SEEN");
        }
    } else if (m->pt.tagged) {
        uint32_t i;

        t->tag = PSK_TAG_SEEN;
        snprintf(t->value, sizeof(t->value), "TAGGED FRAMES");
        for (i = 0; m->have_port_lists && i < m->port.nvlan && i < 3; i++) {
            if (m->port.vlan[i].frames) {
                part(t->sub, sizeof(t->sub), "VLAN %u", (unsigned)m->port.vlan[i].vid);
            }
        }
        part(t->sub, sizeof(t->sub), "%s TAGGED", count(m->pt.tagged, a, sizeof(a)));
        if (heard) {
            part(t->sub, sizeof(t->sub), "NONE ADVERTISED");
        }
    } else if (heard || m->pt.untagged) {
        t->tag = PSK_TAG_SEEN;
        snprintf(t->value, sizeof(t->value), "%s", heard ? "NONE ADVERTISED" : "UNTAGGED");
        snprintf(t->sub, sizeof(t->sub), "FRAMES ARRIVE UNTAGGED" DOT "ORDINARY FOR AN ACCESS PORT");
    } else {
        t->tag = PSK_TAG_NONE;
        snprintf(t->value, sizeof(t->value), "NOTHING HEARD YET");
        snprintf(t->sub, sizeof(t->sub), "READ FROM WHAT THE SWITCH ADVERTISES AND THE TAGS FRAMES CARRY");
    }
    if (events_of(m, PPC_PK_VLAN_MISMATCH, PPC_NS_WARN)) {
        t->sev = PSK_SEV_WARN;
    }
}

static void tile_power(const struct psk_model *m, unsigned state, struct psk_port_tile *t)
{
    const struct ppc_evt_port_id *id = &m->pid;
    char w[16];

    if (state == PSK_PS_HEARD && (id->poe & PPC_POE_ADVERTISED)) {
        t->tag = PSK_TAG_ADVERTISED;
        if (id->poe & PPC_POE_ALLOC) {
            snprintf(t->value, sizeof(t->value), "%s", watts(id->poe_alloc_dw, w, sizeof(w)));
            snprintf(t->sub, sizeof(t->sub), "ALLOCATED, AS ADVERTISED" DOT "NOT MEASURED");
        } else if (takes_power(id->poe)) {
            snprintf(t->value, sizeof(t->value), "NONE ADVERTISED");
            snprintf(t->sub, sizeof(t->sub), "THE NEIGHBOUR TAKES POWER ITSELF" DOT "NOT MEASURED HERE");
        } else if (id->poe & PPC_POE_CLASS) {
            snprintf(t->value, sizeof(t->value), "CLASS %u", (unsigned)id->poe_class);
            snprintf(t->sub, sizeof(t->sub), "AS ADVERTISED" DOT "NOT MEASURED");
        } else {
            snprintf(t->value, sizeof(t->value), "POWER ADVERTISED");
            snprintf(t->sub, sizeof(t->sub), "THE SWITCH ADVERTISES POWER OVER ETHERNET" DOT "NOT MEASURED");
        }
        if ((id->poe & PPC_POE_CLASS) && (id->poe & PPC_POE_ALLOC)) {
            part(t->sub, sizeof(t->sub), "CLASS %u", (unsigned)id->poe_class);
        }
    } else if (state == PSK_PS_HEARD) {
        t->tag = PSK_TAG_SEEN;
        snprintf(t->value, sizeof(t->value), "NONE ADVERTISED");
        snprintf(t->sub, sizeof(t->sub), "THE SWITCH'S ADVERTISEMENTS CARRY NO POWER" DOT "NOT MEASURED HERE");
    } else {
        t->tag = PSK_TAG_NONE;
        snprintf(t->value, sizeof(t->value), "%s", state == PSK_PS_LISTENING ? "NOTHING HEARD YET" : "NOT READ HERE");
        snprintf(t->sub, sizeof(t->sub), "POWER IS READ FROM WHAT THE SWITCH ADVERTISES, NEVER MEASURED");
    }
}

static void tile_access(const struct psk_model *m, unsigned state, struct psk_port_tile *t)
{
    const struct ppc_port_totals *pt = &m->pt;
    char a[24];

    if (pt->eap_req) {
        /* The switch asks (the value); the sheet says it whole, with what
         * that may mean (INFERRED). */
        t->tag = PSK_TAG_SEEN;
        snprintf(t->value, sizeof(t->value), "802.1X ASKED");
        snprintf(t->sub, sizeof(t->sub), "BY THE SWITCH" DOT "THIS DEVICE DOES NOT ANSWER IT");
        if (pt->eap_fail) {
            part(t->sub, sizeof(t->sub), "EAP-FAILURE SEEN");
        }
    } else if (pt->eapol) {
        t->tag = PSK_TAG_SEEN;
        snprintf(t->value, sizeof(t->value), "EAPOL SEEN");
        snprintf(t->sub, sizeof(t->sub), "%s FRAME%s" DOT "NO REQUEST TO THIS PORT YET", count(pt->eapol, a, sizeof(a)),
                 plural(pt->eapol));
    } else if (state == PSK_PS_HEARD || state == PSK_PS_LISTENING) {
        t->tag = PSK_TAG_SEEN;
        snprintf(t->value, sizeof(t->value), "NO 802.1X SEEN");
        snprintf(t->sub, sizeof(t->sub), "NO EAPOL FRAME IN %s OF LISTENING",
                 psk_fmt_elapsed(psk_port_listened_ms(m), a, sizeof(a)));
    } else {
        t->tag = PSK_TAG_NONE;
        snprintf(t->value, sizeof(t->value), "NOT READ HERE");
        snprintf(t->sub, sizeof(t->sub), "%s",
                 state == PSK_PS_WIFI ? "SWITCH PROTOCOLS DO NOT CROSS WI-FI" : "THE CAPTURE FILTER KEEPS EAPOL OUT");
    }
}

static void tile_stp(const struct psk_model *m, unsigned state, struct psk_port_tile *t)
{
    const struct ppc_port_totals *pt = &m->pt;
    char a[24];

    if (m->have_port_lists && m->port.nstp) {
        const struct ppc_evt_port_stp *s = &m->port.stp[0];

        t->tag = PSK_TAG_ADVERTISED;
        snprintf(t->value, sizeof(t->value), "%s%s", stp_version(s->version), s->pvst ? " (PVST+)" : "");
        snprintf(t->sub, sizeof(t->sub), "ROOT %s", s->root);
        part(t->sub, sizeof(t->sub), "%s TOPOLOGY CHANGE%s", count(pt->stp_tc, a, sizeof(a)), plural(pt->stp_tc));
        if (m->port.nstp > 1) {
            part(t->sub, sizeof(t->sub), "%u BRIDGES", (unsigned)m->port.nstp);
        }
    } else if (pt->stp) {
        t->tag = PSK_TAG_SEEN;
        snprintf(t->value, sizeof(t->value), "BPDUS SEEN");
        snprintf(t->sub, sizeof(t->sub), "%s BPDU%s", count(pt->stp, a, sizeof(a)), plural(pt->stp));
        part(t->sub, sizeof(t->sub), "%u WITH A TOPOLOGY CHANGE", (unsigned)pt->stp_tc);
    } else if (state == PSK_PS_HEARD || state == PSK_PS_LISTENING) {
        t->tag = PSK_TAG_SEEN;
        snprintf(t->value, sizeof(t->value), "NO BPDU SEEN");
        snprintf(t->sub, sizeof(t->sub), "ORDINARY FOR AN ACCESS PORT");
    } else {
        t->tag = PSK_TAG_NONE;
        snprintf(t->value, sizeof(t->value), "NOT READ HERE");
        snprintf(t->sub, sizeof(t->sub), "%s",
                 state == PSK_PS_WIFI ? "SWITCH PROTOCOLS DO NOT CROSS WI-FI" : "THE CAPTURE FILTER KEEPS BPDUS OUT");
    }
    if (events_of(m, PPC_PK_STP_ROOT, PPC_NS_WARN)) {
        t->sev = PSK_SEV_WARN;
    }
}

static void tile_routers(const struct psk_model *m, struct psk_port_tile *t)
{
    const struct ppc_evt_net_srv *v4 = ipv4_router(m);
    uint32_t v6 = m->have_port_lists ? m->port.nrtr : m->pt.routers;

    if (v4 || v6) {
        t->tag = PSK_TAG_ADVERTISED;
        if (v4 && v6) {
            snprintf(t->value, sizeof(t->value), "IPV4 AND %u IPV6", (unsigned)v6);
        } else if (v4) {
            snprintf(t->value, sizeof(t->value), "%s", v4->router);
        } else {
            snprintf(t->value, sizeof(t->value), "%u IPV6 ROUTER%s", (unsigned)v6, plural(v6));
        }
        if (v4) {
            part(t->sub, sizeof(t->sub), "IPV4 %s BY DHCP", v4->router);
        }
        if (m->have_port_lists && m->port.nrtr) {
            part(t->sub, sizeof(t->sub), "%s", m->port.rtr[0].ip);
        }
        if (m->pt.prefixes) {
            part(t->sub, sizeof(t->sub), "%u PREFIX%s", (unsigned)m->pt.prefixes, m->pt.prefixes == 1 ? "" : "ES");
        }
    } else {
        t->tag = PSK_TAG_SEEN;
        snprintf(t->value, sizeof(t->value), "NONE HEARD");
        snprintf(t->sub, sizeof(t->sub), "NO ROUTER ADVERTISEMENT" DOT "A NETWORK WITHOUT IPV6 IS ORDINARY");
        if (!m->have_net_lists) {
            part(t->sub, sizeof(t->sub), "IPV4 NOT READ YET");
        }
    }
    if (events_of(m, PPC_PK_RA_CONFLICT, PPC_NS_WARN) || events_of(m, PPC_PK_D6_SERVERS, PPC_NS_WARN)) {
        t->sev = PSK_SEV_WARN;
    }
}

void psk_port_tile(const struct psk_model *m, unsigned cfilter, unsigned id, struct psk_port_tile *t)
{
    static const char *const title[PSK_PORT_TILES] = { "LINK", "VLAN", "POWER", "ACCESS", "SPANNING TREE", "ROUTERS" };
    unsigned state = psk_port_state(m, cfilter);

    memset(t, 0, sizeof(*t));
    t->sev = PSK_SEV_NOTE;
    if (id >= PSK_PORT_TILES) {
        return;
    }
    snprintf(t->title, sizeof(t->title), "%s", title[id]);
    switch (id) {
    case PSK_TILE_LINK:
        tile_link(m, t);
        break;
    case PSK_TILE_VLAN:
        if (state == PSK_PS_WIFI || state == PSK_PS_FILTERED) {
            t->tag = PSK_TAG_NONE;
            snprintf(t->value, sizeof(t->value), "NOT READ HERE");
            snprintf(t->sub, sizeof(t->sub), "%s",
                     state == PSK_PS_WIFI ? "SWITCH PROTOCOLS DO NOT CROSS WI-FI" : "THE CAPTURE FILTER KEEPS LLDP AND CDP OUT");
        } else {
            tile_vlan(m, t);
        }
        break;
    case PSK_TILE_POWER:
        tile_power(m, state, t);
        break;
    case PSK_TILE_ACCESS:
        tile_access(m, state, t);
        break;
    case PSK_TILE_STP:
        tile_stp(m, state, t);
        break;
    default:
        tile_routers(m, t);
        break;
    }
}

/* ---- PORT's events ------------------------------------------------------------------------ */

const char *psk_port_event_title(unsigned kind)
{
    static const char *const titles[PPC_PK_COUNT] = {
        "?",
        "A SECOND IPV6 ROUTER ADVERTISES",
        "IPV6 ROUTERS DISAGREE",
        "A ROUTER SAYS IT IS NOT A DEFAULT ROUTER",
        "A SECOND DHCPV6 SERVER ANSWERS",
        "TWO MACS CLAIM ONE IPV6 ADDRESS",
        "A PROBE FOR A CLAIMED IPV6 ADDRESS",
        "THE SPANNING TREE ROOT CHANGED",
        "TOPOLOGY CHANGES FLAGGED",
        "BPDUS FROM MORE THAN ONE BRIDGE",
        "THE NEIGHBOUR CHANGED",
        "MORE THAN ONE SWITCH ADVERTISES",
        "A NEIGHBOUR WITHDREW OR WENT QUIET",
        "LLDP AND CDP NAME DIFFERENT VLANS",
        "TAGGED FRAMES ARRIVE",
        "THE SWITCH ASKS FOR 802.1X",
        "AN EAP-FAILURE WAS SEEN",
        "A PROBED IPV6 ADDRESS IS IN USE",
        "NOTHING HEARD FROM AN IPV6 ADDRESS",
        "NO IPV6 ROUTER HEARD",
        "A ROUTER NAMES A BETTER FIRST HOP",
        "TWO AUTHENTICATORS ASK FOR 802.1X",
        "AN EAP-SUCCESS WAS SEEN",
        "TRAFFIC ARRIVES WITHOUT 802.1X",
        "MACSEC KEY AGREEMENT IS SPOKEN",
    };

    return kind < PPC_PK_COUNT ? titles[kind] : "?";
}

/* What was seen, with its addresses (a sentence); what it may mean (a
 * sentence, said with "may"); and what else it could be, short, for the
 * row. A part of a sentence the event does not carry is said in words. */
static void event_words(const struct ppc_evt_port_event *e, char *seen, size_t sn, char *means, size_t mn, char *doubt,
                        size_t dn)
{
    const char *a = e->a[0] ? e->a : "one";
    const char *b = e->b[0] ? e->b : "another";
    const char *mac = e->mac[0] ? e->mac : "a device";
    const char *mac2 = e->mac2[0] ? e->mac2 : "another device";

    seen[0] = means[0] = doubt[0] = '\0';
    switch (e->kind) {
    case PPC_PK_RA_SECOND:
        snprintf(seen, sn, "A second IPv6 router, %s (frames from %s), advertises itself as a default router, as %s does.",
                 a, mac, b);
        snprintf(means, mn,
                 "The two may be a redundant pair, meant and picked by their preference; a router nobody set up would "
                 "look the same.");
        snprintf(doubt, dn, "REDUNDANT ROUTERS ARE COMMON");
        break;
    case PPC_PK_RA_CONFLICT:
        if (e->v1 == 2) {
            snprintf(seen, sn, "Routers %s and %s disagree on a prefix: one advertises it, the other withdraws it.", a, b);
        } else if (e->v1 == 3) {
            snprintf(seen, sn, "Routers %s and %s advertise different MTUs.", a, b);
        } else {
            snprintf(seen, sn,
                     "Routers %s and %s advertise different M and O flags: hosts are told differently whether to use "
                     "DHCPv6.",
                     a, b);
        }
        snprintf(means, mn,
                 "They may be two routers set up differently, a change under way, or a router nobody meant to have. RA "
                 "guard on the switch keeps unexpected routers out where it is used.");
        snprintf(doubt, dn, "ONE MAY BE UNINTENDED, OR A CHANGE UNDER WAY");
        break;
    case PPC_PK_RA_ZERO:
        snprintf(seen, sn, "%s (frames from %s) advertises a router lifetime of 0: it says it is not a default router.",
                 a, mac);
        snprintf(means, mn,
                 "It may be routine: a router leaving, or one that only announces prefixes. Hosts stop using it as "
                 "their way out.");
        snprintf(doubt, dn, "ROUTINE WHEN A ROUTER LEAVES");
        break;
    case PPC_PK_D6_SERVERS:
        snprintf(seen, sn, "A second DHCPv6 server, %s (frames from %s), answers as well as %s.", a, mac, b);
        snprintf(means, mn,
                 "They may be a pair set up to share the work, or one nobody meant to have: a router plugged in by "
                 "mistake, a virtual machine, or an attack.");
        snprintf(doubt, dn, "A PAIR, OR ONE NOBODY MEANT TO HAVE");
        break;
    case PPC_PK_ND_DUPLICATE:
        snprintf(seen, sn, "%s was claimed by %s and by %s within a minute (neighbour discovery).", a, mac, mac2);
        snprintf(means, mn,
                 "It may be a duplicate address; failover pairs and proxies look the same. Duplicate address detection "
                 "is mostly not visible here: its probes go to groups this capture does not join.");
        snprintf(doubt, dn, "FAILOVER PAIRS AND PROXIES LOOK THE SAME");
        break;
    case PPC_PK_ND_DAD:
        snprintf(seen, sn, "A device probed for %s (duplicate address detection) while %s claims it.", a, mac);
        snprintf(means, mn,
                 "Another device may be about to take an address in use. A probe exists to find exactly this, and the "
                 "prober then backs off; if it does not, both claims keep coming.");
        snprintf(doubt, dn, "THE PROBER MAY BACK OFF, AS IT SHOULD");
        break;
    case PPC_PK_ND_DEFENDED:
        snprintf(seen, sn, "%s probed for %s (duplicate address detection), and %s answered that it holds it.", mac2, a, mac);
        snprintf(means, mn,
                 "The address is in use, and the prober may now do without it or choose another. A device moved to another "
                 "adapter, or a proxy, looks the same.");
        snprintf(doubt, dn, "THE PROBE DID WHAT IT IS FOR");
        break;
    case PPC_PK_ND_NO_REPLY:
        snprintf(seen, sn, "This device asked for %s%s three times or more, and nothing was heard from it (neighbour discovery).", a,
                 e->v1 ? ", a router that advertises here," : "");
        snprintf(means, mn,
                 "It may be off, gone or asleep, or on another segment; or what it sent was lost. An address nobody has gives the "
                 "same silence.");
        snprintf(doubt, dn, "IT MAY BE OFF, ASLEEP OR ELSEWHERE");
        break;
    case PPC_PK_RS_NO_RA:
        snprintf(seen, sn, "This device asked for an IPv6 router, and none was heard in the 10 s after.");
        snprintf(means, mn,
                 "There may be no IPv6 here, which is ordinary. Where there should be, a switch that filters router "
                 "advertisements or multicast may be why.");
        snprintf(doubt, dn, "ORDINARY WHERE THERE IS NO IPV6");
        break;
    case PPC_PK_ND_REDIRECT:
        snprintf(seen, sn, "A router (frames from %s) told a device to reach %s through %s.", mac, a, b);
        snprintf(means, mn,
                 "It may be routine: two routers on one segment, or a destination on this link. A device that poses as a router "
                 "can send the same.");
        snprintf(doubt, dn, "ROUTINE WITH TWO ROUTERS ON A SEGMENT");
        break;
    case PPC_PK_STP_ROOT:
        snprintf(seen, sn, "The spanning tree root changed from %s to %s.", b, a);
        snprintf(means, mn,
                 "A switch may have been added, restarted or given another priority, or a link changed. Frames may be "
                 "held while the tree settles.");
        snprintf(doubt, dn, "A SWITCH ADDED, RESTARTED OR RE-PRIORITISED");
        break;
    case PPC_PK_STP_TC:
        snprintf(seen, sn, "BPDUs from %s flag a topology change, %u time%s.", a, (unsigned)e->count,
                 e->count == 1 ? "" : "s");
        snprintf(means, mn,
                 "A port going up or down anywhere in this spanning tree may do this; switches then forget learned "
                 "addresses for a while and flood.");
        snprintf(doubt, dn, "ANY PORT GOING UP OR DOWN DOES THIS");
        break;
    case PPC_PK_STP_BRIDGES:
        snprintf(seen, sn, "BPDUs come from two bridges, %s and %s.", a, b);
        snprintf(means, mn, "A second switch, a hub or a loop guard may be between this jack and the switch.");
        snprintf(doubt, dn, "A SECOND SWITCH OR A HUB MAY BE IN BETWEEN");
        break;
    case PPC_PK_NBR_CHANGED:
        snprintf(seen, sn, "The neighbour (frames from %s) now advertises port %s; it advertised %s before.", mac, a, b);
        snprintf(means, mn,
                 "The jack may have been re-patched, a failover may have happened, or a desk switch may sit between "
                 "this jack and the switch.");
        snprintf(doubt, dn, "RE-PATCHED, A FAILOVER, OR A DESK SWITCH");
        break;
    case PPC_PK_NBR_MANY:
        snprintf(seen, sn, "Two neighbours advertise as bridges: %s and %s.", a, b);
        snprintf(means, mn,
                 "An unmanaged switch or a hub may sit between this jack and the switch, passing on what both say.");
        snprintf(doubt, dn, "A DESK SWITCH OR A HUB MAY BE IN BETWEEN");
        break;
    case PPC_PK_NBR_LEFT:
        snprintf(seen, sn,
                 "The neighbour at port %s (frames from %s) withdrew its information, or went quiet past its TTL.", a,
                 mac);
        snprintf(means, mn, "It may have been unplugged or restarted, or its announcements turned off.");
        snprintf(doubt, dn, "UNPLUGGED, RESTARTED, OR TURNED OFF");
        break;
    case PPC_PK_VLAN_MISMATCH:
        snprintf(seen, sn, "LLDP advertises VLAN %u and CDP VLAN %u for this port.", (unsigned)e->v1, (unsigned)e->v2);
        snprintf(means, mn,
                 "One of the two advertisements may be stale, or the switch sets the two protocols apart.");
        snprintf(doubt, dn, "ONE ADVERTISEMENT MAY BE STALE");
        break;
    case PPC_PK_VLAN_TAGGED:
        snprintf(seen, sn, "Frames with a VLAN tag arrive, VLAN %u first.", (unsigned)e->v1);
        snprintf(means, mn,
                 "A trunk, or a voice VLAN, may reach this jack. An access port usually sends untagged frames only.");
        snprintf(doubt, dn, "A TRUNK OR A VOICE VLAN MAY REACH THIS JACK");
        break;
    case PPC_PK_DOT1X_ASKED:
        snprintf(seen, sn, "The switch (%s) asks for 802.1X: an EAP-Request/Identity to this port.", mac);
        snprintf(means, mn,
                 "The port may admit traffic only after authentication. This device does not answer it: Doors has no "
                 "802.1X client.");
        snprintf(doubt, dn, "THE PORT MAY WAIT FOR AUTHENTICATION");
        break;
    case PPC_PK_DOT1X_FAILURE:
        snprintf(seen, sn, "An EAP-Failure from %s was seen.", mac);
        snprintf(means, mn,
                 "Another device's login may have been turned down, or the switch may have ended an attempt that timed "
                 "out.");
        snprintf(doubt, dn, "ANOTHER DEVICE'S LOGIN, OR A TIMEOUT");
        break;
    case PPC_PK_DOT1X_AUTHS:
        snprintf(seen, sn, "Two devices ask for 802.1X on this link: %s and %s.", mac, mac2);
        snprintf(means, mn,
                 "The cable may have been moved to another port, or a desk switch that asks for 802.1X itself may be in "
                 "between.");
        snprintf(doubt, dn, "THE CABLE MOVED, OR A SWITCH IS IN BETWEEN");
        break;
    case PPC_PK_DOT1X_SUCCESS:
        snprintf(seen, sn, "An EAP-Success from %s was seen. %s", mac,
                 e->v1 ? "This device sent EAPOL frames itself." : "This device sent no EAPOL frame.");
        snprintf(means, mn,
                 "%sThe switch may have let another device on this link in, or it may be set to open the port without "
                 "asking.",
                 e->v1 ? "Something on this device may have logged in. " : "");
        snprintf(doubt, dn, "ANOTHER DEVICE'S LOGIN, OR A PORT SET TO OPEN");
        break;
    case PPC_PK_DOT1X_OPEN:
        snprintf(seen, sn,
                 "The switch (%s) asked for 802.1X and this device did not answer. A frame to this device came all the "
                 "same, from %s.",
                 mac, mac2);
        snprintf(means, mn,
                 "The port may be in a guest VLAN, may have let this device in by its MAC address, or may only monitor. "
                 "Another device on this link may also have logged in, or have sent the frame itself.");
        snprintf(doubt, dn, "GUEST VLAN, LET IN BY MAC, OR ANOTHER'S LOGIN");
        break;
    case PPC_PK_DOT1X_MKA:
        snprintf(seen, sn, "MACsec key agreement (MKA) frames from %s were seen.", mac);
        snprintf(means, mn,
                 "The port may want encrypted frames, or only offer to. Doors has no MACsec client. What is encrypted "
                 "can't be read here.");
        snprintf(doubt, dn, "THE PORT MAY WANT MACSEC, OR ONLY OFFER IT");
        break;
    default:
        snprintf(seen, sn, "An event this version has no words for.");
        break;
    }
}

/* What every PORT statement could not see: frames lost, frames that passed
 * unjudged (HOLD, shedding). */
static void common_limits(const struct psk_model *m, char *buf, size_t buflen)
{
    uint64_t lost = m->c.kdrop + m->c.ifdrop;
    char a[24];

    if (lost) {
        part(buf, buflen, "%s FRAMES LOST", count(lost, a, sizeof(a)));
    }
    if (m->pt.blinded || m->c.shed || m->c.held) {
        part(buf, buflen, "SOME FRAMES PASSED UNJUDGED");
    }
}

static void find_of(const struct psk_model *m, const struct ppc_evt_port_event *e, struct psk_port_find *f)
{
    char seen[288];
    char means[288];
    char a[24];
    char b[24];

    memset(f, 0, sizeof(*f));
    f->sev = e->sev == PPC_NS_WARN ? PSK_SEV_WARN : PSK_SEV_NOTE;
    f->tag = PSK_TAG_SEEN;
    f->ev = *e;
    snprintf(f->observed, sizeof(f->observed), "%s", psk_port_event_title(e->kind));
    f->evd = in_buffer(m, e->seq) ? PSK_EVD_PACKET : e->seq ? PSK_EVD_GONE : PSK_EVD_NONE;
    if (e->kind == PPC_PK_VLAN_MISMATCH) {
        part(f->evidence, sizeof(f->evidence), "LLDP %u, CDP %u", (unsigned)e->v1, (unsigned)e->v2);
    } else if (e->kind == PPC_PK_VLAN_TAGGED) {
        part(f->evidence, sizeof(f->evidence), "VLAN %u", (unsigned)e->v1);
    } else if (e->a[0] || e->mac[0]) {
        part(f->evidence, sizeof(f->evidence), "%s", e->a[0] ? e->a : e->mac);
    }
    if (f->evd == PSK_EVD_PACKET) {
        part(f->evidence, sizeof(f->evidence), "PACKET #%s", count(e->seq, a, sizeof(a)));
    } else if (f->evd == PSK_EVD_GONE) {
        part(f->evidence, sizeof(f->evidence), "ITS PACKET HAS LEFT THE BUFFER");
    }
    if (e->count > 1) {
        part(f->evidence, sizeof(f->evidence), "%s TIMES", count(e->count, a, sizeof(a)));
    }
    part(f->evidence, sizeof(f->evidence), "LAST AT %s", at(e->last_us, b, sizeof(b)));
    snprintf(f->limits, sizeof(f->limits), "FROM ONE SWITCH PORT");
    common_limits(m, f->limits, sizeof(f->limits));
    event_words(e, seen, sizeof(seen), means, sizeof(means), f->doubt, sizeof(f->doubt));
}

unsigned psk_port_finds(const struct psk_model *m, struct psk_port_find *out, unsigned max)
{
    unsigned n = 0;
    unsigned pass;
    uint32_t i;

    if (m->air || !m->have_port_lists) {
        return 0;
    }
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < m->port.nevt; i++) {
            const struct ppc_evt_port_event *e = &m->port.evt[i];

            if ((e->sev == PPC_NS_WARN) != (pass == 0)) {
                continue;
            }
            if (n < max) {
                find_of(m, e, &out[n]);
            }
            n++;
        }
    }
    return n;
}

const char *psk_port_finds_state(const struct psk_model *m, unsigned cfilter, unsigned total, char *buf, size_t buflen)
{
    unsigned state = psk_port_state(m, cfilter);

    buf[0] = '\0';
    if (!m->have_port_lists) {
        snprintf(buf, buflen, "Reading what the capture has heard.");
        return buf;
    }
    if (total == 0) {
        more(buf, buflen, "Nothing to check from what this %s showed.", state == PSK_PS_WIFI ? "link" : "port");
    }
    if (m->pt.events_lost) {
        more(buf, buflen, "%s%u older event%s made room for newer ones.", buf[0] ? " " : "", (unsigned)m->pt.events_lost,
             m->pt.events_lost == 1 ? "" : "s");
    }
    if (m->pt.blinded || m->c.shed || m->c.held) {
        more(buf, buflen, "%sFrames counted only or held were not judged.", buf[0] ? " " : "");
    }
    if (total == 0) {
        more(buf, buflen, "%sAn event listed here is worth a look, not proof of a problem.", buf[0] ? " " : "");
    }
    return buf;
}

/* The same event: its kind, when it was first seen, and what it is about. */
const struct ppc_evt_port_event *psk_port_event_same(const struct psk_model *m, const struct ppc_evt_port_event *e)
{
    uint32_t i;

    for (i = 0; e && m->have_port_lists && i < m->port.nevt; i++) {
        const struct ppc_evt_port_event *o = &m->port.evt[i];

        if (o->kind == e->kind && o->first_us == e->first_us && strcmp(o->a, e->a) == 0) {
            return o;
        }
    }
    return NULL;
}

/* Where an event's packets are listed: a router's or a claimed address, the
 * sender's MAC; a bridge's frames by the MAC they came from. "" when it has
 * no single sender (the VLAN events). */
static const char *event_host(const struct psk_model *m, const struct ppc_evt_port_event *e)
{
    uint32_t i;

    switch (e->kind) {
    case PPC_PK_RA_SECOND:
    case PPC_PK_RA_CONFLICT:
    case PPC_PK_RA_ZERO:
    case PPC_PK_D6_SERVERS:
    case PPC_PK_ND_DUPLICATE:
    case PPC_PK_ND_DAD:
    case PPC_PK_ND_DEFENDED:
    case PPC_PK_ND_NO_REPLY:
    case PPC_PK_ND_REDIRECT:
        return strchr(e->a, ':') ? e->a : e->mac;
    case PPC_PK_STP_ROOT:
    case PPC_PK_STP_TC:
    case PPC_PK_STP_BRIDGES:
        if (e->mac[0]) {
            return e->mac;
        }
        for (i = 0; m->have_port_lists && i < m->port.nstp; i++) {
            if (strcmp(m->port.stp[i].bridge, e->a) == 0) {
                return m->port.stp[i].mac;
            }
        }
        return "";
    case PPC_PK_VLAN_MISMATCH:
    case PPC_PK_VLAN_TAGGED:
        return "";
    default:
        return e->mac;
    }
}

/* ---- NEIGHBOURS and IPv6 ------------------------------------------------------------------ */

bool psk_port_nbrs_shown(const struct psk_model *m)
{
    return !m->air && m->have_port_lists && (m->port.nnbr > 1 || (m->port.nnbr == 1 && station(&m->port.nbr[0])));
}

void psk_port_nbr_lines(const struct psk_model *m, unsigned i, char *l1, size_t n1, char *l2, size_t n2)
{
    const struct ppc_evt_port_nbr *n;
    char caps[96];
    char a[24];

    l1[0] = l2[0] = '\0';
    if (!m->have_port_lists || i >= m->port.nnbr) {
        return;
    }
    n = &m->port.nbr[i];
    snprintf(l1, n1, "%s", proto_word(n->proto));
    part(l1, n1, "%s", n->name[0] ? n->name : n->chassis[0] ? n->chassis : "NO NAME");
    if (n->port[0]) {
        part(l1, n1, "%s", n->port);
    }
    snprintf(l2, n2, "%s", n->mac);
    caps_words(n->caps, caps, sizeof(caps));
    if (station(n)) {
        part(l2, n2, "A STATION (%s)", caps);
    } else if (caps[0]) {
        part(l2, n2, "%s", caps);
    }
    if (n->nflags & PPC_PN_SHUTDOWN) {
        part(l2, n2, "WITHDREW (TTL 0)");
    } else if (n->nflags & PPC_PN_EXPIRED) {
        part(l2, n2, "QUIET PAST ITS TTL");
    }
    part(l2, n2, "LAST AT %s", at(n->last_us, a, sizeof(a)));
}

void psk_port_rtr_lines(const struct psk_model *m, unsigned i, char *l1, size_t n1, char *l2, size_t n2)
{
    const struct ppc_evt_port_rtr *r;
    char a[24];

    l1[0] = l2[0] = '\0';
    if (!m->have_port_lists || i >= m->port.nrtr) {
        return;
    }
    r = &m->port.rtr[i];
    snprintf(l1, n1, "%s", r->ip);
    if (r->lifetime_s == 0) {
        snprintf(l2, n2, "NOT A DEFAULT ROUTER (LIFETIME 0)");
    } else {
        snprintf(l2, n2, "LIFETIME %s", psk_fmt_lease(r->lifetime_s, a, sizeof(a)));
    }
    part(l2, n2, "M %u O %u", (r->raflags & PPC_RA_M) ? 1u : 0u, (r->raflags & PPC_RA_O) ? 1u : 0u);
    part(l2, n2, "%u PREFIX%s", (unsigned)r->prefixes_n, r->prefixes_n == 1 ? "" : "ES");
    part(l2, n2, "%s ADVERTISEMENT%s", count(r->count, a, sizeof(a)), plural(r->count));
}

static const char *lifetime(uint32_t s, char *buf, size_t buflen)
{
    if (s == 0xffffffffu) {
        snprintf(buf, buflen, "INFINITE");
        return buf;
    }
    return psk_fmt_lease(s, buf, buflen);
}

const char *psk_port_ipv6_text(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen)
{
    uint32_t i;
    char a[24];

    buf[0] = '\0';
    if (cfilter_of(m, cfilter) == PPC_CFILTER_NAMES) {
        snprintf(buf, buflen, "The capture filter DNS AND DHCP keeps router advertisements out.");
        return buf;
    }
    if (!m->have_port_lists) {
        snprintf(buf, buflen, "Reading what the capture has heard.");
        return buf;
    }
    for (i = 0; i < m->port.npfx; i++) {
        const struct ppc_evt_port_pfx *p = &m->port.pfx[i];

        more(buf, buflen, "%s%s/%u", buf[0] ? "\n" : "", p->prefix, (unsigned)p->len);
        if (p->pflags & PPC_PFX_A) {
            more(buf, buflen, DOT "AUTONOMOUS");
        }
        if (p->pflags & PPC_PFX_L) {
            more(buf, buflen, DOT "ON-LINK");
        }
        more(buf, buflen, DOT "VALID %s", lifetime(p->valid_s, a, sizeof(a)));
        if (p->routers > 1) {
            more(buf, buflen, DOT "%u ROUTERS", (unsigned)p->routers);
        }
    }
    for (i = 0; i < m->port.nd6; i++) {
        const struct ppc_evt_port_d6 *d = &m->port.d6[i];

        more(buf, buflen, "%sDHCPV6 SERVER %s" DOT "%s ANSWER%s", buf[0] ? "\n" : "", d->ip[0] ? d->ip : d->mac,
             count(d->advertises + d->replies, a, sizeof(a)), plural(d->advertises + d->replies));
        if (d->dns[0]) {
            more(buf, buflen, DOT "DNS %s", d->dns);
        }
    }
    if (!buf[0]) {
        if (m->port.nrtr) {
            snprintf(buf, buflen, "No prefix advertised and no DHCPv6 server heard.");
        } else {
            snprintf(buf, buflen,
                     "No IPv6 router advertisement heard in %s. A network without IPv6 is ordinary; routers announce "
                     "every few minutes, and at once only when a host asks.",
                     psk_fmt_elapsed(psk_port_listened_ms(m), a, sizeof(a)));
        }
    }
    return buf;
}

/* ---- WHAT THIS CAN AND CANNOT TELL --------------------------------------------------------- */

const char *psk_port_limits(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen)
{
    const struct ppc_port_totals *pt = &m->pt;
    unsigned cf = cfilter_of(m, cfilter);
    uint64_t lost = m->c.kdrop + m->c.ifdrop;
    char ifc[PPC_IFACE_MAX];
    char a[24];
    char g[64];

    if (m->reopening || m->reopened) {
        snprintf(buf, buflen, "Read again from a saved capture: what it holds is what was captured then.");
    } else {
        snprintf(buf, buflen, "Listened for %s on %s, passively: nothing was sent to the switch.",
                 psk_fmt_elapsed(psk_port_listened_ms(m), a, sizeof(a)), iface_upper(m, ifc, sizeof(ifc)));
    }
    if (is_wifi(m)) {
        more(buf, buflen, " Switch protocols do not cross Wi-Fi: only routers and IPv6 can be read here.");
    } else if (m->have_port && (pt->joined & PPC_PJ_TRIED) && joined_n(pt->joined) == 6) {
        more(buf, buflen, " The capture joined the six switch groups for its own socket, receive only.");
    } else if (m->have_port && (pt->joined & PPC_PJ_TRIED)) {
        groups_not_joined(pt->joined, g, sizeof(g));
        more(buf, buflen, " The capture joined %u of the six switch groups; %s frames arrive only by chance.",
             joined_n(pt->joined), g);
    } else if (!m->reopening && !m->reopened) {
        more(buf, buflen, " This source joined no switch group: what the switch announces arrives only by chance.");
    }
    if (keeps_l2_out(cf)) {
        more(buf, buflen,
             " The capture filter %s passes IP, IPv6 and ARP only: LLDP, CDP, spanning tree and 802.1X are not "
             "captured.",
             psk_cfilter_label((enum ppc_cfilter)cf));
    }
    more(buf, buflen,
         " Switches usually announce every %u s. Other stations' unicast never reaches a switch port, so what they "
         "say to each other is not seen.",
         ANNOUNCE_S);
    if (lost) {
        more(buf, buflen, " The kernel dropped %s packet%s.", count(lost, a, sizeof(a)), lost == 1 ? "" : "s");
    }
    if (pt->blinded) {
        more(buf, buflen, " Frames passed unjudged %u time%s (HOLD, or too fast to store): what waited then was let go.",
             (unsigned)pt->blinded, pt->blinded == 1 ? "" : "s");
    }
    if (pt->replaced) {
        more(buf, buflen, " The tables were full: %s entr%s let go for room.", count(pt->replaced, a, sizeof(a)),
             pt->replaced == 1 ? "y was" : "ies were");
    }
    if (m->c.first_seq > 1) {
        more(buf, buflen, " Older packets have left the buffer: evidence that has says so.");
    }
    more(buf, buflen,
         " ADVERTISED is what a device says of itself and may be wrong or stale; SEEN is what arrived here; "
         "INFERRED says may. A switch that announces nothing, an access port without spanning tree and a network "
         "without IPv6 are ordinary.");
    return buf;
}

/* ---- the sheets --------------------------------------------------------------------------- */

const char *psk_port_sheet_title(const struct psk_port_ref *r)
{
    static const char *const tile[PSK_PORT_TILES] = { "Link", "VLAN", "Power", "Access", "Spanning tree", "Routers" };

    switch (r->what) {
    case PSK_PSH_TILE:
        return r->tile < PSK_PORT_TILES ? tile[r->tile] : "Port";
    case PSK_PSH_EVENT:
        return "To check";
    case PSK_PSH_NBR:
        return "Neighbour";
    default:
        return "IPv6 router";
    }
}

const char *psk_port_sheet_note(const struct psk_model *m, unsigned cfilter, const struct psk_port_ref *r, char *buf,
                                size_t buflen)
{
    char ifc[PPC_IFACE_MAX];
    char a[24];

    (void)cfilter;
    (void)r;
    snprintf(buf, buflen,
             "From one switch port (%s), passively, in %s. ADVERTISED is what a device says of itself and may be "
             "stale; SEEN is what arrived here; INFERRED says may.",
             iface_upper(m, ifc, sizeof(ifc)), psk_fmt_elapsed(psk_port_listened_ms(m), a, sizeof(a)));
    if (m->c.kdrop + m->c.ifdrop) {
        more(buf, buflen, " The kernel dropped %s packets.", count(m->c.kdrop + m->c.ifdrop, a, sizeof(a)));
    }
    return buf;
}

/* A LIST line for a sender's packets. */
static void list_line(struct psk_diag_line *out, unsigned *n, unsigned max, const char *host, const char *what)
{
    struct psk_diag_line *l;

    if (!host || !host[0]) {
        return;
    }
    l = add_line(out, n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
    if (l) {
        snprintf(l->text, sizeof(l->text), "PACKETS OF %s", host);
        snprintf(l->why, sizeof(l->why), "Every packet to or from %s, in PACKETS: %s.", host, what);
        go_host(l, host);
    }
}

static unsigned sheet_link(const struct psk_model *m, struct psk_diag_line *out, unsigned max)
{
    const struct ppc_evt_port_nbr *p = primary(m);
    struct psk_port_tile t;
    struct psk_diag_line *l;
    unsigned n = 0;
    char a[32];

    tile_link(m, &t);
    l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
    if (l) {
        snprintf(l->text, sizeof(l->text), "%s", t.value);
        snprintf(l->why, sizeof(l->why),
                 "The link as this device has it: the speed its interface reports, not what the cable could carry.");
    }
    if (p && p->mau_type && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "SWITCH: %s", mau_word(p->mau_type, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why), "What the switch's LLDP says of its own end (MAC/PHY): autonegotiation %s.",
                 (p->macphy & 0x04u) ? "enabled" : (p->macphy & 0x02u) ? "supported, not enabled" : "not supported");
        go_open(m, l, p->seq);
    }
    if (p && p->duplex && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "SWITCH: %s DUPLEX", p->duplex == 2 ? "FULL" : "HALF");
        snprintf(l->why, sizeof(l->why), "What the switch's CDP says of its own end.");
        go_open(m, l, p->seq);
    }
    if (p && p->max_frame && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "MAXIMUM FRAME %u BYTES", (unsigned)p->max_frame);
        snprintf(l->why, sizeof(l->why), "The largest frame the switch says this port takes.");
    }
    if (!p || (!p->mau_type && !p->duplex)) {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (l) {
            snprintf(l->text, sizeof(l->text), "THE SWITCH SAID NOTHING OF ITS END");
            snprintf(l->why, sizeof(l->why),
                     "No LLDP MAC/PHY and no CDP duplex %s. Many switches leave them out.",
                     m->have_port_lists ? "was heard" : "has been read yet");
        }
    }
    if (p) {
        list_line(out, &n, max, p->mac, "what the switch sent this port");
    }
    return n;
}

static unsigned sheet_vlan(const struct psk_model *m, struct psk_diag_line *out, unsigned max)
{
    const struct ppc_evt_port_id *id = &m->pid;
    const struct ppc_evt_port_nbr *p = primary(m);
    bool heard = m->have_port_id && id->src != PPC_PS_NONE;
    struct psk_diag_line *l;
    unsigned n = 0;
    uint32_t i;
    char a[24];

    if (heard && id->vlan && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s VLAN %u", id->src == PPC_PS_CDP ? "NATIVE" : "PORT", (unsigned)id->vlan);
        snprintf(l->why, sizeof(l->why), "%s",
                 id->src == PPC_PS_CDP ? "CDP's native VLAN: the VLAN of untagged frames, as the switch says."
                                       : "LLDP's port VLAN id (PVID): the VLAN of untagged frames, as the switch says.");
        go_open(m, l, id->seq);
    }
    if (heard && id->voice_vlan && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "VOICE VLAN %u", (unsigned)id->voice_vlan);
        if (p && p->voice_vlan) {
            snprintf(l->why, sizeof(l->why),
                     "The network policy for phones: they tag their traffic with it (802.1p priority %u, DSCP %u).",
                     (unsigned)p->voice_prio, (unsigned)p->voice_dscp);
        } else {
            snprintf(l->why, sizeof(l->why), "The network policy for phones: they tag their traffic with it.");
        }
    }
    for (i = 0; p && i < p->vlans_n && i < PPC_L2C_VLANS; i++) {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED);
        if (!l) {
            break;
        }
        snprintf(l->text, sizeof(l->text), "VLAN %u NAMED %.40s", (unsigned)p->vlan_id[i], p->vlan_name[i]);
        snprintf(l->why, sizeof(l->why), "A VLAN name the switch's LLDP carries for this port.");
    }
    for (i = 0; m->have_port_lists && i < m->port.nvlan; i++) {
        const struct ppc_evt_port_vlan *v = &m->port.vlan[i];
        unsigned pr;

        if (!v->frames) {
            continue;
        }
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (!l) {
            break;
        }
        snprintf(l->text, sizeof(l->text), "VLAN %u ON %s FRAME%s", (unsigned)v->vid, count(v->frames, a, sizeof(a)),
                 plural(v->frames));
        snprintf(l->why, sizeof(l->why), "Frames that arrived with this tag; 802.1p priorit%s",
                 (v->prios & (v->prios - 1)) ? "ies" : "y");
        for (pr = 0; pr < 8; pr++) {
            if (v->prios & (1u << pr)) {
                more(l->why, sizeof(l->why), " %u", pr);
            }
        }
        more(l->why, sizeof(l->why), ". The latest is the evidence.");
        go_open(m, l, v->seq);
    }
    if (m->have_port && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s FRAME%s UNTAGGED", count(m->pt.untagged, a, sizeof(a)),
                 plural(m->pt.untagged));
        snprintf(l->why, sizeof(l->why), "Frames that arrived without a tag, against %s with one.",
                 count(m->pt.tagged, a, sizeof(a)));
    }
    for (i = 0; m->have_port_lists && i < m->port.nevt; i++) {
        const struct ppc_evt_port_event *e = &m->port.evt[i];

        if (e->kind != PPC_PK_VLAN_MISMATCH) {
            continue;
        }
        l = add_line(out, &n, max, e->sev == PPC_NS_WARN ? PSK_SEV_WARN : PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (l) {
            char means[288];
            char doubt[112];

            snprintf(l->text, sizeof(l->text), "%s", psk_port_event_title(e->kind));
            event_words(e, l->why, sizeof(l->why), means, sizeof(means), doubt, sizeof(doubt));
            go_open(m, l, e->seq);
        }
    }
    if (m->pt.tagged && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_INFERRED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "A TRUNK OR A VOICE VLAN MAY REACH THIS JACK");
        snprintf(l->why, sizeof(l->why),
                 "Tagged frames arrive, and an access port usually sends untagged frames only. A phone's voice VLAN "
                 "or a port set up as a trunk would both do this.");
    }
    if (!(heard && id->vlan) && !m->pt.tagged && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN)) != NULL) {
        snprintf(l->text, sizeof(l->text), "NO VLAN ADVERTISED, NO TAG SEEN");
        snprintf(l->why, sizeof(l->why),
                 "Ordinary for an access port: its frames are untagged, and many switches do not advertise the VLAN.");
    }
    if (p) {
        list_line(out, &n, max, p->mac, "what the switch sent this port");
    }
    return n;
}

static unsigned sheet_power(const struct psk_model *m, struct psk_diag_line *out, unsigned max)
{
    const struct ppc_evt_port_id *id = &m->pid;
    const struct ppc_evt_port_nbr *p = primary(m);
    bool heard = m->have_port_id && id->src != PPC_PS_NONE;
    uint8_t poe = p ? p->poe : id->poe;
    struct psk_diag_line *l;
    unsigned n = 0;
    char w[16];

    if (!heard) {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_NONE);
        if (l) {
            snprintf(l->text, sizeof(l->text), "NOTHING HEARD FROM THE SWITCH YET");
            snprintf(l->why, sizeof(l->why),
                     "Power is read from what the switch advertises in LLDP or CDP, never measured by this device.");
        }
        return n;
    }
    if (!(poe & PPC_POE_ADVERTISED)) {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (l) {
            snprintf(l->text, sizeof(l->text), "NONE ADVERTISED");
            snprintf(l->why, sizeof(l->why),
                     "The switch's advertisements carry no power. The port may still provide it: nothing here "
                     "measures power.");
            go_open(m, l, id->seq);
        }
    }
    if ((poe & PPC_POE_ALLOC) && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "ALLOCATED %s", watts(p ? p->poe_alloc_dw : id->poe_alloc_dw, w, sizeof(w)));
        snprintf(l->why, sizeof(l->why),
                 "The power the switch says it has set aside for this port. Not measured: this device reads what the "
                 "switch says.");
        go_open(m, l, id->seq);
    }
    if (p && (poe & PPC_POE_REQ) && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "REQUESTED %s", watts(p->poe_req_dw, w, sizeof(w)));
        snprintf(l->why, sizeof(l->why), "%s",
                 takes_power(poe) ? "The power the neighbour says it asks for itself. It takes power: none of this is "
                                    "for this port."
                                  : "The power the switch says the device on this port asked for.");
    }
    if ((poe & PPC_POE_CLASS) && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "CLASS %u", (unsigned)(p ? p->poe_class : id->poe_class));
        snprintf(l->why, sizeof(l->why), "%s",
                 takes_power(poe) ? "The neighbour's own power class, as a device that takes power (IEEE 802.3)."
                                  : "The power class the switch advertises for this port (IEEE 802.3).");
    }
    if ((poe & (PPC_POE_PSE | PPC_POE_SUPPORTED | PPC_POE_ENABLED)) &&
        (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%s", (poe & PPC_POE_PSE) ? "POWER SOURCING EQUIPMENT" : "POWER VIA MDI");
        snprintf(l->why, sizeof(l->why), "Power over the cable %s, and %s, as the switch says.",
                 (poe & PPC_POE_SUPPORTED) ? "supported" : "not said to be supported",
                 (poe & PPC_POE_ENABLED) ? "enabled" : "not said to be enabled");
    }
    if (p && p->med_class && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "LLDP-MED CLASS %u", (unsigned)p->med_class);
        snprintf(l->why, sizeof(l->why), "The media endpoint class the neighbour advertises.");
    }
    if (p) {
        list_line(out, &n, max, p->mac, "what the switch sent this port");
    }
    return n;
}

static const struct ppc_evt_port_event *event_of(const struct psk_model *m, unsigned kind)
{
    uint32_t i;

    for (i = 0; m->have_port_lists && i < m->port.nevt; i++) {
        if (m->port.evt[i].kind == kind) {
            return &m->port.evt[i];
        }
    }
    return NULL;
}

static unsigned sheet_access(const struct psk_model *m, struct psk_diag_line *out, unsigned max)
{
    const struct ppc_port_totals *pt = &m->pt;
    const struct ppc_evt_port_dot1x *d = m->have_port_lists && m->port.have_dot1x ? &m->port.dot1x : NULL;
    const struct ppc_evt_port_event *open;
    struct psk_diag_line *l;
    unsigned n = 0;
    unsigned i;
    char a[24];
    char b[24];

    if (!pt->eapol) {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (l) {
            snprintf(l->text, sizeof(l->text), "NO 802.1X SEEN");
            snprintf(l->why, sizeof(l->why), "No EAPOL frame in %s of listening.",
                     psk_fmt_elapsed(psk_port_listened_ms(m), a, sizeof(a)));
        }
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_INFERRED);
        if (l) {
            snprintf(l->text, sizeof(l->text), "THE PORT MAY ADMIT ANY DEVICE");
            snprintf(l->why, sizeof(l->why),
                     "A port that asks for 802.1X usually asks within seconds of a link. It may also check a device "
                     "by its MAC address, which leaves no frame here.");
        }
        return n;
    }
    if (pt->eap_req) {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (l) {
            snprintf(l->text, sizeof(l->text), "THE SWITCH ASKS FOR 802.1X");
            snprintf(l->why, sizeof(l->why), "%s EAP request%s from the authenticator%s%s.", count(pt->eap_req, a, sizeof(a)),
                     pt->eap_req == 1 ? "" : "s", d && d->auth_mac[0] ? " " : "", d ? d->auth_mac : "");
            if (d && d->id_requests) {
                more(l->why, sizeof(l->why), " %s asked for an identity.", count(d->id_requests, b, sizeof(b)));
            }
            if (d) {
                go_open(m, l, d->seq);
            }
        }
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (l) {
            if (d && d->own) {
                snprintf(l->text, sizeof(l->text), "THIS DEVICE SENT %s EAPOL FRAME%s", count(d->own, a, sizeof(a)),
                         plural(d->own));
                snprintf(l->why, sizeof(l->why), "Doors has no 802.1X client: something else on it sent these.");
            } else {
                snprintf(l->text, sizeof(l->text), "THIS DEVICE DOES NOT ANSWER IT");
                snprintf(l->why, sizeof(l->why), "Doors has no 802.1X client: it sent no EAPOL frame.");
            }
        }
        open = event_of(m, PPC_PK_DOT1X_OPEN);
        l = add_line(out, &n, max, PSK_SEV_NOTE, open ? PSK_TAG_SEEN : PSK_TAG_INFERRED);
        if (l && open) {
            snprintf(l->text, sizeof(l->text), "TRAFFIC ARRIVES ALL THE SAME");
            snprintf(l->why, sizeof(l->why),
                     "A frame to this device came after the switch had asked. The port may be in a guest VLAN, or have let "
                     "this device in by its MAC address.");
            go_open(m, l, open->seq);
        } else if (l) {
            snprintf(l->text, sizeof(l->text), "THE PORT MAY ADMIT TRAFFIC ONLY AFTER AUTHENTICATION");
            snprintf(l->why, sizeof(l->why),
                     "A switch that asks usually holds a port closed, or in a guest VLAN, until a client "
                     "authenticates. What else this capture sees says how far it lets frames through.");
        }
    } else {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (l) {
            snprintf(l->text, sizeof(l->text), "%s EAPOL FRAME%s", count(pt->eapol, a, sizeof(a)), plural(pt->eapol));
            snprintf(l->why, sizeof(l->why), "802.1X frames on the link, none a request to this port yet.");
            if (d) {
                go_open(m, l, d->seq);
            }
        }
    }
    if (d && d->methods_n && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN)) != NULL) {
        snprintf(l->text, sizeof(l->text), "METHODS ASKED");
        for (i = 0; i < d->methods_n && i < PPC_PORT_EAP_METHODS; i++) {
            part(l->text, sizeof(l->text), "%s", eap_word(d->method[i], a, sizeof(a)));
        }
        snprintf(l->why, sizeof(l->why), "The EAP methods the authenticator asked for, first seen first.");
    }
    if (d && (d->responses || d->successes || d->failures || d->starts) &&
        (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN)) != NULL) {
        snprintf(l->text, sizeof(l->text), "OTHER EAPOL ON THE LINK");
        snprintf(l->why, sizeof(l->why), "%u response%s, %u start%s, %u EAP-Success, %u EAP-Failure.",
                 (unsigned)d->responses, d->responses == 1 ? "" : "s", (unsigned)d->starts, d->starts == 1 ? "" : "s",
                 (unsigned)d->successes, (unsigned)d->failures);
    }
    if (d) {
        list_line(out, &n, max, d->auth_mac, "the authenticator's 802.1X frames");
    }
    return n;
}

static unsigned sheet_stp(const struct psk_model *m, struct psk_diag_line *out, unsigned max)
{
    const struct ppc_port_totals *pt = &m->pt;
    struct psk_diag_line *l;
    unsigned n = 0;
    uint32_t i;
    char a[24];
    char b[24];

    if (!pt->stp) {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (l) {
            snprintf(l->text, sizeof(l->text), "NO BPDU SEEN");
            snprintf(l->why, sizeof(l->why),
                     "None in %s. Ordinary for an access port, where switches are often set to send none; a network "
                     "without spanning tree is ordinary too.",
                     psk_fmt_elapsed(psk_port_listened_ms(m), a, sizeof(a)));
        }
        return n;
    }
    l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
    if (l) {
        snprintf(l->text, sizeof(l->text), "%s BPDU%s" DOT "%s TOPOLOGY CHANGE%s", count(pt->stp, a, sizeof(a)),
                 plural(pt->stp), count(pt->stp_tc, b, sizeof(b)), plural(pt->stp_tc));
        snprintf(l->why, sizeof(l->why), "Spanning tree messages that reached this port, from %u bridge%s.",
                 (unsigned)pt->bridges, pt->bridges == 1 ? "" : "s");
    }
    for (i = 0; m->have_port_lists && i < m->port.nstp; i++) {
        const struct ppc_evt_port_stp *s = &m->port.stp[i];
        const char *role = stp_role(s->bflags, s->version);

        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED);
        if (!l) {
            break;
        }
        snprintf(l->text, sizeof(l->text), "%s FROM %s", stp_version(s->version), s->bridge);
        snprintf(l->why, sizeof(l->why), "Root %s, cost %u; port %04x", s->root, (unsigned)s->root_cost,
                 (unsigned)s->port_id);
        if (role[0]) {
            more(l->why, sizeof(l->why), ", %s", role);
        }
        if (s->bflags & PPC_STP_FLAG_FORWARDING) {
            more(l->why, sizeof(l->why), ", forwarding");
        } else if (s->bflags & PPC_STP_FLAG_LEARNING) {
            more(l->why, sizeof(l->why), ", learning");
        }
        if (s->pvst) {
            more(l->why, sizeof(l->why), "; PVST+ for VLAN %u", (unsigned)s->pvst_vlan);
        }
        if (s->mst_name[0]) {
            more(l->why, sizeof(l->why), "; MST region %s, revision %u", s->mst_name, (unsigned)s->mst_rev);
        }
        more(l->why, sizeof(l->why), ". Hello %u s. %s BPDU%s, %u with a topology change.",
             (unsigned)(s->hello_ms / 1000u), count(s->count, a, sizeof(a)), s->count == 1 ? "" : "s", (unsigned)s->tc);
        go_open(m, l, s->seq);
        list_line(out, &n, max, s->mac, "this bridge's BPDUs");
    }
    return n;
}

/* An IPv6 router's lines: what it advertises, its packet, its packets. */
static void router_lines(const struct psk_model *m, const struct ppc_evt_port_rtr *r, struct psk_diag_line *out,
                         unsigned *n, unsigned max, bool full)
{
    struct psk_diag_line *l;
    char a[24];
    char b[24];
    unsigned prf = (r->raflags & PPC_RA_PRF_MASK) >> 3;

    l = add_line(out, n, max, (r->rflags & PPC_PR_CONFLICT) ? PSK_SEV_WARN : PSK_SEV_NOTE, PSK_TAG_ADVERTISED);
    if (!l) {
        return;
    }
    snprintf(l->text, sizeof(l->text), "IPV6 ROUTER %s", r->ip);
    if (r->lifetime_s) {
        snprintf(l->why, sizeof(l->why), "A default router for %s", psk_fmt_lease(r->lifetime_s, a, sizeof(a)));
    } else {
        snprintf(l->why, sizeof(l->why), "Not a default router (lifetime 0)");
    }
    more(l->why, sizeof(l->why), "; M %u, O %u, preference %s; %u prefix%s", (r->raflags & PPC_RA_M) ? 1u : 0u,
         (r->raflags & PPC_RA_O) ? 1u : 0u, prf == 1 ? "high" : prf == 3 ? "low" : "medium", (unsigned)r->prefixes_n,
         r->prefixes_n == 1 ? "" : "es");
    if (r->mtu) {
        more(l->why, sizeof(l->why), "; MTU %u", (unsigned)r->mtu);
    }
    if (r->dns[0]) {
        more(l->why, sizeof(l->why), "; DNS %s", r->dns);
    }
    more(l->why, sizeof(l->why), ". Frames from %s; %s advertisement%s, first at %s.", r->mac[0] ? r->mac : "-",
         count(r->count, a, sizeof(a)), r->count == 1 ? "" : "s", at(r->first_us, b, sizeof(b)));
    go_open(m, l, r->seq);
    if (full) {
        uint32_t i;

        for (i = 0; m->have_port_lists && i < m->port.npfx; i++) {
            const struct ppc_evt_port_pfx *p = &m->port.pfx[i];

            if (strcmp(p->router, r->ip) != 0 || !(l = add_line(out, n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED))) {
                continue;
            }
            snprintf(l->text, sizeof(l->text), "PREFIX %.40s/%u", p->prefix, (unsigned)p->len);
            snprintf(l->why, sizeof(l->why), "%s%s; valid %s, preferred %s.",
                     (p->pflags & PPC_PFX_A) ? "Hosts may form addresses in it (autonomous)" : "Not for forming addresses",
                     (p->pflags & PPC_PFX_L) ? ", on-link" : "", lifetime(p->valid_s, a, sizeof(a)),
                     lifetime(p->preferred_s, b, sizeof(b)));
            go_open(m, l, p->seq);
        }
    }
    list_line(out, n, max, r->ip, "its advertisements and what it routed past this port");
}

static unsigned sheet_routers(const struct psk_model *m, struct psk_diag_line *out, unsigned max)
{
    const struct ppc_evt_net_srv *v4 = ipv4_router(m);
    struct psk_diag_line *l;
    unsigned n = 0;
    uint32_t i;
    char a[24];

    if (v4 && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "IPV4 ROUTER %s", v4->router);
        snprintf(l->why, sizeof(l->why), "Named as the router by the DHCP server %s.", v4->ip);
        go_open(m, l, v4->seq);
        list_line(out, &n, max, v4->router, "what it sent and was sent past this port");
    } else if (!v4 && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_NONE)) != NULL) {
        snprintf(l->text, sizeof(l->text), "IPV4 ROUTER");
        snprintf(l->why, sizeof(l->why), "%s",
                 m->have_net_lists ? "No DHCP answer seen here named one."
                                   : "Read from the DHCP answers NETWORK lists: not read yet.");
    }
    for (i = 0; m->have_port_lists && i < m->port.nrtr; i++) {
        router_lines(m, &m->port.rtr[i], out, &n, max, false);
    }
    if (m->have_port_lists && m->port.npfx && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%u PREFIX%s ADVERTISED", (unsigned)m->port.npfx,
                 m->port.npfx == 1 ? "" : "ES");
        snprintf(l->why, sizeof(l->why), "%s/%u first; each router's sheet lists its own.", m->port.pfx[0].prefix,
                 (unsigned)m->port.pfx[0].len);
    }
    for (i = 0; m->have_port_lists && i < m->port.nd6; i++) {
        const struct ppc_evt_port_d6 *d = &m->port.d6[i];
        char b[24];

        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
        if (!l) {
            break;
        }
        snprintf(l->text, sizeof(l->text), "DHCPV6 SERVER %.40s", d->ip[0] ? d->ip : d->mac);
        snprintf(l->why, sizeof(l->why), "%s advertise and %s reply message%s; identified by a DUID of type %u.",
                 count(d->advertises, a, sizeof(a)), count(d->replies, b, sizeof(b)), d->replies == 1 ? "" : "s",
                 (unsigned)d->duid_type);
        if (d->dns[0]) {
            more(l->why, sizeof(l->why), " It gives DNS %s.", d->dns);
        }
        go_open(m, l, d->seq);
    }
    if ((!m->have_port_lists || m->port.nrtr == 0) && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN)) != NULL) {
        snprintf(l->text, sizeof(l->text), "NO IPV6 ROUTER ADVERTISEMENT");
        snprintf(l->why, sizeof(l->why),
                 "None in %s. A network without IPv6 is ordinary; routers announce every few minutes, and at once only "
                 "when a host asks.",
                 psk_fmt_elapsed(psk_port_listened_ms(m), a, sizeof(a)));
    }
    return n;
}

static unsigned sheet_event(const struct psk_model *m, const struct ppc_evt_port_event *e, struct psk_diag_line *out,
                            unsigned max)
{
    struct psk_diag_line *l;
    unsigned n = 0;
    char means[288];
    char doubt[112];
    char a[24];
    char b[24];
    char c[24];

    if (!e || e->kind == PPC_PK_NONE || e->kind >= PPC_PK_COUNT) {
        return 0;
    }
    l = add_line(out, &n, max, e->sev == PPC_NS_WARN ? PSK_SEV_WARN : PSK_SEV_NOTE, PSK_TAG_SEEN);
    if (!l) {
        return n;
    }
    snprintf(l->text, sizeof(l->text), "%s", psk_port_event_title(e->kind));
    event_words(e, l->why, sizeof(l->why), means, sizeof(means), doubt, sizeof(doubt));
    if (means[0] && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_INFERRED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "WHAT IT MAY MEAN");
        snprintf(l->why, sizeof(l->why), "%s", means);
    }
    l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
    if (l) {
        snprintf(l->text, sizeof(l->text), "EVIDENCE" DOT "PACKET #%s", count(e->seq, a, sizeof(a)));
        if (e->count > 1) {
            snprintf(l->why, sizeof(l->why), "Seen %s times, first at %s and last at %s into the capture; the latest.",
                     count(e->count, a, sizeof(a)), at(e->first_us, b, sizeof(b)), at(e->last_us, c, sizeof(c)));
        } else {
            snprintf(l->why, sizeof(l->why), "Seen once, at %s into the capture.", at(e->last_us, b, sizeof(b)));
        }
        go_open_say(m, l, e->seq, false); /* the line names it already */
    }
    if (e->seq2 && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN)) != NULL) {
        snprintf(l->text, sizeof(l->text), "WEIGHED AGAINST PACKET #%s", count(e->seq2, a, sizeof(a)));
        snprintf(l->why, sizeof(l->why), "The earlier packet it differs from.");
        go_open_say(m, l, e->seq2, false);
    }
    list_line(out, &n, max, event_host(m, e), "the sender's frames around it");
    l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_NONE);
    if (l) {
        snprintf(l->text, sizeof(l->text), "LIMITS");
        snprintf(l->why, sizeof(l->why), "From one switch port: other stations' unicast never reaches it.");
        if (m->c.kdrop + m->c.ifdrop) {
            more(l->why, sizeof(l->why), " %s frames were lost.", count(m->c.kdrop + m->c.ifdrop, a, sizeof(a)));
        }
        if (m->pt.blinded || m->c.shed || m->c.held) {
            more(l->why, sizeof(l->why), " Some frames passed unjudged.");
        }
        more(l->why, sizeof(l->why), " Worth a look, not proof of a problem.");
    }
    return n;
}

static unsigned sheet_nbr(const struct psk_model *m, const char *mac, struct psk_diag_line *out, unsigned max)
{
    const struct ppc_evt_port_nbr *x = NULL;
    struct psk_diag_line *l;
    unsigned n = 0;
    uint32_t i;
    char caps[96];
    char a[24];
    char b[24];

    for (i = 0; m->have_port_lists && i < m->port.nnbr; i++) {
        if (strcmp(m->port.nbr[i].mac, mac) == 0) {
            x = &m->port.nbr[i];
            break;
        }
    }
    if (!x) {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_NONE);
        if (l) {
            snprintf(l->text, sizeof(l->text), "NO LONGER LISTED");
            snprintf(l->why, sizeof(l->why), "The neighbour is not among the ones the capture holds now.");
        }
        return n;
    }
    l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED);
    if (l) {
        snprintf(l->text, sizeof(l->text), "%.60s", x->name[0] ? x->name : x->chassis[0] ? x->chassis : "NO NAME");
        snprintf(l->why, sizeof(l->why), "%s, as it advertises itself in %s. Chassis %s.",
                 x->name[0] ? "Its system name" : "Its chassis id", proto_word(x->proto), x->chassis[0] ? x->chassis : "-");
        if (x->sys_desc[0]) {
            more(l->why, sizeof(l->why), " It describes itself as: %s.", x->sys_desc);
        }
        if (x->platform[0]) {
            more(l->why, sizeof(l->why), " Platform %s.", x->platform);
        }
    }
    if (x->port[0] && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "PORT %.56s", x->port);
        if (x->port_desc[0]) {
            snprintf(l->why, sizeof(l->why), "The port it sent from, described as: %s.", x->port_desc);
        } else {
            snprintf(l->why, sizeof(l->why), "The port it sent from; no port description advertised.");
        }
    }
    caps_words(x->caps, caps, sizeof(caps));
    if ((caps[0] || x->mgmt[0]) && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_ADVERTISED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "%.60s", caps[0] ? caps : "NO CAPABILITY ADVERTISED");
        snprintf(l->why, sizeof(l->why), "Its capabilities.");
        if (x->mgmt[0]) {
            more(l->why, sizeof(l->why), " Management address %s.", x->mgmt);
        }
        if (x->vtp[0]) {
            more(l->why, sizeof(l->why), " VTP domain %s.", x->vtp);
        }
    }
    if (station(x) && (l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_INFERRED)) != NULL) {
        snprintf(l->text, sizeof(l->text), "A STATION, NOT A SWITCH");
        snprintf(l->why, sizeof(l->why),
                 "It advertises no switch capability: it may be a phone or a computer running an LLDP agent. Its "
                 "names stay on the screen and are left out of the session record.");
    }
    l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_SEEN);
    if (l) {
        snprintf(l->text, sizeof(l->text), "%s FRAME%s FROM %s", count(x->count, a, sizeof(a)), plural(x->count), x->mac);
        snprintf(l->why, sizeof(l->why), "First at %s, last at %s; TTL %u s.", at(x->first_us, a, sizeof(a)),
                 at(x->last_us, b, sizeof(b)), (unsigned)x->ttl_s);
        if (x->nflags & PPC_PN_SHUTDOWN) {
            more(l->why, sizeof(l->why), " It withdrew its information (TTL 0).");
        } else if (x->nflags & PPC_PN_EXPIRED) {
            more(l->why, sizeof(l->why), " It has been quiet longer than its TTL.");
        }
        if (x->nflags & PPC_PN_CHANGED) {
            more(l->why, sizeof(l->why), " Its chassis or port changed during the capture.");
        }
        go_open(m, l, x->seq);
    }
    list_line(out, &n, max, x->mac, "everything it sent this port");
    return n;
}

static unsigned sheet_rtr(const struct psk_model *m, const char *ip, struct psk_diag_line *out, unsigned max)
{
    struct psk_diag_line *l;
    unsigned n = 0;
    uint32_t i;

    for (i = 0; m->have_port_lists && i < m->port.nrtr; i++) {
        if (strcmp(m->port.rtr[i].ip, ip) == 0) {
            router_lines(m, &m->port.rtr[i], out, &n, max, true);
            return n;
        }
    }
    l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_NONE);
    if (l) {
        snprintf(l->text, sizeof(l->text), "NO LONGER LISTED");
        snprintf(l->why, sizeof(l->why), "The router is not among the ones the capture holds now.");
    }
    return n;
}

unsigned psk_port_sheet_lines(const struct psk_model *m, unsigned cfilter, const struct psk_port_ref *r,
                              struct psk_diag_line *out, unsigned max)
{
    unsigned state = psk_port_state(m, cfilter);
    struct psk_diag_line *l;
    unsigned n = 0;

    if (!r) {
        return 0;
    }
    switch (r->what) {
    case PSK_PSH_EVENT: {
        const struct ppc_evt_port_event *now = psk_port_event_same(m, &r->ev);

        return sheet_event(m, now ? now : &r->ev, out, max);
    }
    case PSK_PSH_NBR:
        return sheet_nbr(m, r->key, out, max);
    case PSK_PSH_RTR:
        return sheet_rtr(m, r->key, out, max);
    default:
        break;
    }
    if ((state == PSK_PS_WIFI || state == PSK_PS_FILTERED) && r->tile != PSK_TILE_LINK && r->tile != PSK_TILE_ROUTERS) {
        l = add_line(out, &n, max, PSK_SEV_NOTE, PSK_TAG_NONE);
        if (l) {
            snprintf(l->text, sizeof(l->text), "NOT READ HERE");
            snprintf(l->why, sizeof(l->why), "%s",
                     state == PSK_PS_WIFI ? "Switch protocols do not cross Wi-Fi: only routers and IPv6 can be read here."
                                          : "The capture filter passes IP, IPv6 and ARP only: no switch protocol is "
                                            "captured.");
        }
        return n;
    }
    switch (r->tile) {
    case PSK_TILE_LINK:
        return sheet_link(m, out, max);
    case PSK_TILE_VLAN:
        return sheet_vlan(m, out, max);
    case PSK_TILE_POWER:
        return sheet_power(m, out, max);
    case PSK_TILE_ACCESS:
        return sheet_access(m, out, max);
    case PSK_TILE_STP:
        return sheet_stp(m, out, max);
    default:
        return sheet_routers(m, out, max);
    }
}

/* ---- LIVE and the summary ------------------------------------------------------------------ */

static unsigned events_sev(const struct psk_model *m, const char **word)
{
    if (m->have_port && m->pt.events_warn) {
        *word = "! CHECK";
        return PSK_SEV_WARN;
    }
    if (m->have_port && m->pt.events_note) {
        *word = "NOTE";
        return PSK_SEV_NOTE;
    }
    *word = psk_sev_word(PSK_SEV_OK); /* "NO FINDINGS": never a verdict of health (audit M10) */
    return PSK_SEV_OK;
}

/* PORT's own findings while no switch is heard (IPv6 routers, DHCPv6, two
 * claims of one address come with no switch at all): said on LIVE's line and
 * in the summary as they are when one is (audit 2026-12-17, M11). sev: what
 * the line was. */
static unsigned unheard_events(const struct psk_model *m, char *buf, size_t buflen, const char **word, unsigned sev)
{
    const char *w = "";

    if (events_sev(m, &w) == PSK_SEV_WARN) {
        part(buf, buflen, "%u TO CHECK", (unsigned)m->pt.events_warn);
        if (word) {
            *word = w;
        }
        return PSK_SEV_WARN;
    }
    if (m->have_port && m->pt.events_note) {
        part(buf, buflen, "%u NOTE%s", (unsigned)m->pt.events_note, plural(m->pt.events_note));
    }
    return sev;
}

unsigned psk_port_live(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen, const char **word)
{
    const struct ppc_evt_port_id *id = &m->pid;
    unsigned cf = cfilter_of(m, cfilter);
    char a[24];
    unsigned sev;

    buf[0] = '\0';
    *word = "";
    switch (psk_port_state(m, cfilter)) {
    case PSK_PS_HEARD:
        sev = events_sev(m, word);
        if (m->mirror) {
            snprintf(buf, buflen, "MIRROR" DOT "IDENTITY NOT CERTAIN"); /* rule 50 */
            return sev;
        }
        snprintf(buf, buflen, "%s", id->name[0] ? id->name : id->chassis);
        if (id->port[0]) {
            part(buf, buflen, "%s", id->port);
        }
        if (id->vlan) {
            part(buf, buflen, "VLAN %u", (unsigned)id->vlan);
        }
        return sev;
    case PSK_PS_WIFI:
        sev = events_sev(m, word);
        snprintf(buf, buflen, "WI-FI" DOT "ROUTERS ONLY");
        return sev;
    case PSK_PS_FILTERED:
        snprintf(buf, buflen, "NOT CAPTURED" DOT "FILTER %s", psk_cfilter_label((enum ppc_cfilter)cf));
        return unheard_events(m, buf, buflen, word, PSK_SEV_NOTE);
    case PSK_PS_LISTENING:
        snprintf(buf, buflen, "LISTENING FOR THE SWITCH" DOT "%s", psk_fmt_elapsed(psk_port_listened_ms(m), a, sizeof(a)));
        return unheard_events(m, buf, buflen, word, PSK_SEV_NOTE);
    default:
        return PSK_SEV_OK;
    }
}

unsigned psk_port_summary(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen)
{
    const struct ppc_evt_port_id *id = &m->pid;
    unsigned cf = cfilter_of(m, cfilter);
    const char *word;
    unsigned sev = PSK_SEV_NOTE;
    char a[24];

    buf[0] = '\0';
    switch (psk_port_state(m, cfilter)) {
    case PSK_PS_HEARD:
        sev = events_sev(m, &word);
        snprintf(buf, buflen, "%s", id->name[0] ? id->name : id->chassis);
        if (id->port[0]) {
            part(buf, buflen, "%s", id->port);
        }
        if (id->vlan) {
            part(buf, buflen, "VLAN %u", (unsigned)id->vlan);
        }
        break;
    case PSK_PS_WIFI:
        sev = events_sev(m, &word);
        snprintf(buf, buflen, "WI-FI: SWITCH PROTOCOLS DO NOT CROSS IT" DOT "ROUTERS ONLY");
        break;
    case PSK_PS_FILTERED:
        snprintf(buf, buflen, "SWITCH PROTOCOLS NOT CAPTURED (FILTER %s)", psk_cfilter_label((enum ppc_cfilter)cf));
        return unheard_events(m, buf, buflen, NULL, PSK_SEV_NOTE);
    case PSK_PS_LISTENING:
        snprintf(buf, buflen, "NOTHING HEARD FROM A SWITCH IN %s" DOT "A SWITCH MAY ANNOUNCE NOTHING",
                 psk_fmt_elapsed(psk_port_listened_ms(m), a, sizeof(a)));
        return unheard_events(m, buf, buflen, NULL, PSK_SEV_NOTE);
    default:
        return PSK_SEV_OK;
    }
    if (m->have_port && m->pt.events_warn) {
        part(buf, buflen, "%u TO CHECK", (unsigned)m->pt.events_warn);
    }
    if (m->have_port && m->pt.events_note) {
        part(buf, buflen, "%u NOTE%s", (unsigned)m->pt.events_note, plural(m->pt.events_note));
    }
    return sev == PSK_SEV_OK ? PSK_SEV_NOTE : sev;
}
