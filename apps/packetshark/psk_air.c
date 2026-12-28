/*
 * PacketShark AIR's words (psk_air.h).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_air.h"

#include <stdio.h>
#include <string.h>

#define DOT " \xc2\xb7 "

bool psk_air_driver_ok(const char *driver)
{
    /* the same list as the tuner's (tools/capture/capture_tune.c) */
    return driver && strcmp(driver, "rtw_8822bu") == 0;
}

bool psk_air_stale_monitor(const char *name, const char *driver)
{
    /* the tuner's monitor interface (tools/capture/capture_tune.h) */
    return name && strcmp(name, "psk-mon0") == 0 && psk_air_driver_ok(driver);
}

static const struct {
    const char *label;
    const char *plan;
} plans[PSK_AIR_PLANS] = {
    { "SURVEY 2.4 + 5 GHZ", "20:250:1,6,11,36,40,44,48,149,153,157,161" },
    { "2.4 GHZ 1 6 11", "20:250:1,6,11" },
    { "5 GHZ", "20:250:36,40,44,48,149,153,157,161" },
    { "CH 1", "20:1000:1" },
    { "CH 6", "20:1000:6" },
    { "CH 11", "20:1000:11" },
    { "CH 36", "20:1000:36" },
    { "CH 44", "20:1000:44" },
    { "CH 149", "20:1000:149" },
};

const char *psk_air_plan_label(unsigned i)
{
    return i < PSK_AIR_PLANS ? plans[i].label : "";
}

int psk_air_plan_of(unsigned i, struct ppc_air_plan *p)
{
    if (i >= PSK_AIR_PLANS) {
        return -1;
    }
    return ppc_air_plan_parse(plans[i].plan, p);
}

static const char *sec_word(unsigned sec)
{
    static const char *const n[] = { "?", "OPEN", "WEP", "WPA", "WPA2", "WPA3", "WPA2/3", "OWE", "ENTERPRISE" };

    return sec < sizeof(n) / sizeof(n[0]) ? n[sec] : "?";
}

static unsigned chan_of(uint32_t freq)
{
    if (freq == 2484) {
        return 14;
    }
    if (freq >= 2412 && freq <= 2472) {
        return (freq - 2407) / 5;
    }
    if (freq >= 5000 && freq <= 5900) {
        return (freq - 5000) / 5;
    }
    return 0;
}

const char *psk_air_name(const char *mac, char *buf, size_t buflen)
{
    if (strncmp(mac, "0e:", 3) == 0 && strlen(mac) == 17) {
        snprintf(buf, buflen, "STA-%c%c%c%c%c%c", mac[9], mac[10], mac[12], mac[13], mac[15], mac[16]);
        for (char *c = buf; *c; c++) {
            if (*c >= 'a' && *c <= 'f') {
                *c = (char)(*c - 'a' + 'A');
            }
        }
    } else {
        snprintf(buf, buflen, "%s", mac);
    }
    return buf;
}

unsigned psk_air_summary(const struct psk_model *m, char *buf, size_t buflen)
{
    const struct ppc_air_totals *t = &m->at;
    char a[24];
    char b[24];

    if (!m->have_air) {
        snprintf(buf, buflen, "LISTENING");
        return PSK_SEV_NOTE;
    }
    if (t->tuner == 2 /* PPC_AIR_TUNER_FAILED */) {
        snprintf(buf, buflen, "THE TUNER FAILED" DOT "%s ACCESS POINTS", psk_fmt_count(t->bss, a, sizeof(a)));
        return PSK_SEV_WARN;
    }
    snprintf(buf, buflen, "%s ACCESS POINT%s" DOT "%s STATION%s", psk_fmt_count(t->bss, a, sizeof(a)),
             t->bss == 1 ? "" : "S", psk_fmt_count(t->sta, b, sizeof(b)), t->sta == 1 ? "" : "S");
    if (t->cur_freq && chan_of(t->cur_freq)) {
        size_t n = strlen(buf);

        snprintf(buf + n, buflen - n, DOT "CH %u", chan_of(t->cur_freq));
    }
    return t->tuner == 3 /* PPC_AIR_TUNER_GONE */ && (m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD)
               ? PSK_SEV_WARN
               : PSK_SEV_OK;
}

const char *psk_air_cell_caption(unsigned i)
{
    static const char *const cap[PSK_AIR_CELLS] = { "ACCESS POINTS", "STATIONS", "LISTENING ON", "BEACONS" };

    return i < PSK_AIR_CELLS ? cap[i] : "";
}

const char *psk_air_cell(const struct psk_model *m, unsigned i, char *buf, size_t buflen)
{
    const struct ppc_air_totals *t = &m->at;

    switch (i) {
    case 0:
        return psk_fmt_count(t->bss, buf, buflen);
    case 1:
        return psk_fmt_count(t->sta, buf, buflen);
    case 2:
        if (t->cur_freq && chan_of(t->cur_freq)) {
            snprintf(buf, buflen, "CH %u", chan_of(t->cur_freq));
        } else {
            snprintf(buf, buflen, "-");
        }
        return buf;
    case 3:
        return psk_fmt_count(t->beacons, buf, buflen);
    default:
        buf[0] = '\0';
        return buf;
    }
}

const char *psk_air_mix(const struct psk_model *m, char *buf, size_t buflen)
{
    const struct ppc_air_totals *t = &m->at;
    char a[24];
    char b[24];
    char c[24];
    unsigned enc = t->data ? (unsigned)((t->protected_data * 100u + t->data / 2u) / t->data) : 0;

    snprintf(buf, buflen, "%s PROBES" DOT "%s JOINS" DOT "%s LEAVES" DOT "%u%% OF DATA ENCRYPTED",
             psk_fmt_count(t->probe_req, a, sizeof(a)), psk_fmt_count(t->joins, b, sizeof(b)),
             psk_fmt_count(t->leaves, c, sizeof(c)), enc);
    if (t->bss_unlisted || t->sta_unlisted) {
        size_t n = strlen(buf);

        snprintf(buf + n, buflen - n, DOT "TABLES FULL: SOME NOT LISTED");
    }
    return buf;
}

const char *psk_air_note(const struct psk_model *m, char *buf, size_t buflen)
{
    if (!m->plan.n) {
        snprintf(buf, buflen, "A replayed radiotap capture. Stations are shown by pseudonym.");
    } else if (m->plan.n == 1) {
        snprintf(buf, buflen, "Listening on channel %u only. Stations are shown by pseudonyms that last this "
                              "capture alone; the names devices ask for are not kept.",
                 (unsigned)m->plan.chans[0]);
    } else {
        snprintf(buf, buflen, "Hopping %u channels, %u ms each: a channel is heard only while the radio is on it, "
                              "so counts are samples, not every frame. Stations are shown by pseudonyms that last "
                              "this capture alone.",
                 (unsigned)m->plan.n, (unsigned)m->plan.dwell_ms);
    }
    return buf;
}

/* A channel's use, of 255, as a percentage. */
static unsigned busy_pc(int load)
{
    return ((unsigned)load * 100u + 127u) / 255u;
}

const char *psk_air_heard(const struct psk_model *m, const struct ppc_evt_air_bss *b, char *buf, size_t buflen)
{
    buf[0] = '\0';
    if (!m->plan.n) {
        return buf; /* a replay: how long the radio listened is not known */
    }
    if (b->due < PSK_AIR_HEARD_MIN) {
        snprintf(buf, buflen, "TOO SHORT TO TELL");
    } else {
        uint64_t pc = ((uint64_t)b->heard * 100u + b->due / 2u) / b->due;

        snprintf(buf, buflen, "HEARD %u%%", (unsigned)(pc > 100u ? 100u : pc));
    }
    return buf;
}

void psk_air_bss_lines(const struct psk_model *m, unsigned i, char *l1, size_t n1, char *l2, size_t n2)
{
    const struct ppc_evt_air_bss *b;
    char x[24];
    char y[24];
    char h[32];

    l1[0] = l2[0] = '\0';
    if (i >= m->airl.nbss) {
        return;
    }
    b = &m->airl.bss[i];
    snprintf(l1, n1, "%s" DOT "CH %u" DOT "%s", (b->flags & PPC_AB_HIDDEN) || !b->ssid[0] ? "(HIDDEN NETWORK)" : b->ssid,
             (unsigned)b->chan, sec_word(b->sec));
    if (b->rssi) {
        snprintf(l2, n2, "%d dBm" DOT, (int)b->rssi);
    }
    psk_air_heard(m, b, h, sizeof(h));
    if (h[0]) {
        size_t n = strlen(l2);

        snprintf(l2 + n, n2 - n, "%s" DOT, h);
    }
    if (b->leaves) {
        size_t n = strlen(l2);

        snprintf(l2 + n, n2 - n, "%u LEAVE%s" DOT, (unsigned)b->leaves, b->leaves == 1 ? "" : "S");
    }
    if (b->load >= 0) { /* its own word, marked as that (rule 113) */
        size_t n = strlen(l2);

        snprintf(l2 + n, n2 - n, "SAYS %u%% BUSY, %u STATION%s", busy_pc(b->load), (unsigned)b->load_sta,
                 b->load_sta == 1 ? "" : "S");
    } else {
        size_t n = strlen(l2);

        snprintf(l2 + n, n2 - n, "%s STATION%s" DOT "%s FRAMES", psk_fmt_count(b->stations, x, sizeof(x)),
                 b->stations == 1 ? "" : "S", psk_fmt_count(b->frames, y, sizeof(y)));
    }
}

/* The name of the access point a station was seen with, from the lists. */
static const char *ap_name(const struct psk_model *m, const char *bssid)
{
    unsigned i;

    for (i = 0; i < m->airl.nbss; i++) {
        if (strcmp(m->airl.bss[i].bssid, bssid) == 0) {
            return m->airl.bss[i].ssid[0] && !(m->airl.bss[i].flags & PPC_AB_HIDDEN) ? m->airl.bss[i].ssid
                                                                                       : "A HIDDEN NETWORK";
        }
    }
    return bssid;
}

void psk_air_sta_lines(const struct psk_model *m, unsigned i, char *l1, size_t n1, char *l2, size_t n2)
{
    const struct ppc_evt_air_sta *s;
    char nm[24];
    char x[24];
    size_t n;

    l1[0] = l2[0] = '\0';
    if (i >= m->airl.nsta) {
        return;
    }
    s = &m->airl.sta[i];
    snprintf(l1, n1, "%s%s", psk_air_name(s->mac, nm, sizeof(nm)), (s->flags & PPC_AS_RANDOM) ? DOT "RANDOMISED MAC" : "");
    if (s->bssid[0]) {
        snprintf(l2, n2, "WITH %s", ap_name(m, s->bssid));
    } else {
        snprintf(l2, n2, "NOT SEEN WITH AN ACCESS POINT");
    }
    n = strlen(l2);
    if (s->rssi) {
        snprintf(l2 + n, n2 - n, DOT "%d dBm", (int)s->rssi);
        n = strlen(l2);
    }
    snprintf(l2 + n, n2 - n, DOT "%s FRAMES", psk_fmt_count(s->frames, x, sizeof(x)));
    if (s->probes) {
        n = strlen(l2);
        snprintf(l2 + n, n2 - n, DOT "%u PROBES", (unsigned)s->probes);
    }
}

void psk_air_ch_line(const struct psk_model *m, unsigned i, char *buf, size_t buflen)
{
    const struct ppc_evt_air_ch *c;
    char x[24];
    size_t n;

    buf[0] = '\0';
    if (i >= m->airl.nch) {
        return;
    }
    c = &m->airl.ch[i];
    snprintf(buf, buflen, "CH %u" DOT "%u MHZ" DOT "%s FRAMES", (unsigned)c->chan, (unsigned)c->freq,
             psk_fmt_count(c->frames, x, sizeof(x)));
    n = strlen(buf);
    if (c->dwell_ms) {
        /* airtime over the time the radio listened there: an estimate */
        uint64_t pm = c->airtime_us / c->dwell_ms; /* us per ms: permille */

        snprintf(buf + n, buflen - n, DOT "~%u%% BUSY" DOT "%.1f S LISTENED", (unsigned)(pm > 1000 ? 100 : (pm + 5) / 10),
                 (double)c->dwell_ms / 1000.0);
    }
    /* no listening time: a replay, or a channel heard from the one beside it */
    if (c->says >= 0 && c->said_by) {
        n = strlen(buf);
        snprintf(buf + n, buflen - n, DOT "%u ACCESS POINT%s %u%% BUSY", (unsigned)c->said_by,
                 c->said_by == 1 ? " SAYS" : "S SAY", busy_pc(c->says));
    }
    if (c->data >= PSK_AIR_RETRY_MIN) {
        n = strlen(buf);
        snprintf(buf + n, buflen - n, DOT "%u%% OF %s DATA FRAMES SENT AGAIN",
                 (unsigned)(((uint64_t)c->retries * 100u + c->data / 2u) / c->data), psk_fmt_count(c->data, x, sizeof(x)));
    }
}

const char *psk_air_fact_title(unsigned kind)
{
    static const char *const n[PPC_AIR_FACT_KINDS] = { "", "SAME NAME, OTHER SECURITY", "CHANGED CHANNEL",
                                                       "CHANGED SECURITY", "ANSWERS FOR SEVERAL NAMES" };

    return kind < PPC_AIR_FACT_KINDS ? n[kind] : "";
}

const char *psk_air_fact_doubt(unsigned kind)
{
    static const char *const n[PPC_AIR_FACT_KINDS] = {
        "",
        "OFTEN AN OLD ACCESS POINT, A GUEST NETWORK OR A CHANGE UNDER WAY",
        "OFTEN AUTOMATIC CHANNEL CHOICE, OR RADAR ON 5 GHZ",
        "OFTEN SOMEONE CHANGED THE SETTING",
        "NOT COMMON: A TEST TOOL DOES IT",
    };

    return kind < PPC_AIR_FACT_KINDS ? n[kind] : "";
}

const char *psk_air_fact_what(const struct psk_model *m, const struct ppc_evt_air_fact *f, char *buf, size_t buflen)
{
    const char *name = f->bssid;
    unsigned i;

    for (i = 0; i < m->airl.nbss; i++) {
        const struct ppc_evt_air_bss *b = &m->airl.bss[i];

        if (strcmp(b->bssid, f->bssid) == 0 && b->ssid[0] && !(b->flags & PPC_AB_HIDDEN)) {
            name = b->ssid;
        }
    }
    switch (f->kind) {
    case 1: /* PPC_AFK_NAME_SEC */
        snprintf(buf, buflen, "%s" DOT "%s AND %s", name, sec_word(f->from), sec_word(f->to));
        break;
    case 2: /* PPC_AFK_CHANNEL */
        snprintf(buf, buflen, "%s" DOT "CH %u TO CH %u", name, (unsigned)f->from, (unsigned)f->to);
        break;
    case 3: /* PPC_AFK_SECURITY */
        snprintf(buf, buflen, "%s" DOT "%s TO %s", name, sec_word(f->from), sec_word(f->to));
        break;
    default:
        snprintf(buf, buflen, "%s" DOT "%u NAMES OR MORE", f->bssid, (unsigned)f->to);
        break;
    }
    return buf;
}

const char *psk_air_bss_filter(const struct psk_model *m, unsigned i)
{
    static char f[PPC_HOST_TEXT];

    f[0] = '\0';
    if (i < m->airl.nbss) {
        snprintf(f, sizeof(f), "%s", m->airl.bss[i].bssid);
    }
    return f;
}

const char *psk_air_sta_filter(const struct psk_model *m, unsigned i)
{
    static char f[PPC_HOST_TEXT];

    f[0] = '\0';
    if (i < m->airl.nsta) {
        snprintf(f, sizeof(f), "%s", m->airl.sta[i].mac);
    }
    return f;
}
