/*
 * PacketShark's session summary (R1.1). See psk_summary.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_summary.h"

#include "psk_flow.h"
#include "psk_net.h"
#include "psk_port.h"

#include <stdio.h>
#include <string.h>

#define DOT " \xc2\xb7 "

static void add(char *buf, size_t n, const char *word)
{
    size_t len = strlen(buf);

    if (len >= n - 1) {
        return;
    }
    snprintf(buf + len, n - len, "%s%s", len ? DOT : "", word);
}

static const char *stopped_by(enum ppc_reason r)
{
    switch (r) {
    case PPC_REASON_USER:
        return "STOPPED BY YOU";
    case PPC_REASON_LIMIT:
        return "STOPPED AT THE TIME LIMIT";
    case PPC_REASON_LINK:
        return "STOPPED: THE LINK WENT";
    case PPC_REASON_END:
        return "THE REPLAYED FILE ENDED";
    case PPC_REASON_ERROR:
        return "STOPPED: THE SOURCE FAILED";
    case PPC_REASON_RECEIVER:
        return "STOPPED: THE RECEIVER WENT AWAY";
    case PPC_REASON_STORAGE:
        return "STOPPED WITH THE RECORDING'S STORAGE"; /* RECORDER: its panel says which */
    default:
        return "STOPPED";
    }
}

const char *psk_record_fail_text(const char *code)
{
    if (code && strcmp(code, "nospace") == 0) {
        return "NOT ENOUGH FREE STORAGE";
    }
    if (code && strcmp(code, "toolarge") == 0) {
        return "IT WOULD BE TOO LARGE";
    }
    return "IT COULD NOT BE WRITTEN";
}

static void line(struct psk_sum *o, unsigned i, const char *caption, unsigned sev)
{
    snprintf(o->caption[i], sizeof(o->caption[i]), "%s", caption);
    o->sev[i] = (uint8_t)sev;
}

const char *psk_reopen_record_text(unsigned rec, unsigned version, char *buf, size_t buflen)
{
    switch (rec) {
    case 1: /* PPC_RR_OK */
        snprintf(buf, buflen, "RECORD READ (SCHEMA %u)", version);
        break;
    case 0:
        snprintf(buf, buflen, "NO RECORD BESIDE IT");
        break;
    case 3:
        snprintf(buf, buflen, "RECORD OF A NEWER SCHEMA (%u): NOT READ", version);
        break;
    case 4:
        snprintf(buf, buflen, "THE RECORD BESIDE IT IS ANOTHER CAPTURE'S: NOT READ");
        break;
    case 5:
        snprintf(buf, buflen, "THE RECORD DOES NOT MATCH THE FILE: NOT READ");
        break;
    case 6:
        snprintf(buf, buflen, "RECORD LARGER THAN ONE CAN BE: NOT READ");
        break;
    case 7:
        snprintf(buf, buflen, "RECORD NOT A FILE PACKETSHARK MAY READ: NOT READ");
        break;
    default:
        snprintf(buf, buflen, "RECORD DAMAGED: NOT READ");
        break;
    }
    return buf;
}

/* What the switch said of the port (PORT, protocol 11): the identity the
 * helper headlines, or what not hearing one means. AIR has no PORT: its
 * line stays empty, and is not shown. */
static void port_line(const struct psk_model *m, const struct psk_sum_setup *s, struct psk_sum *o)
{
    line(o, PSK_SUM_PORT, "PORT", PSK_SEV_NOTE);
    if (!m->air) {
        o->sev[PSK_SUM_PORT] = (uint8_t)psk_port_summary(m, s ? s->cfilter : PPC_CFILTER_ALL, o->text[PSK_SUM_PORT],
                                                         sizeof(o->text[0]));
    }
    /* FLOW (protocol 12): the conversations, from the totals alone; none
     * for AIR. */
    line(o, PSK_SUM_FLOWS, "FLOWS", PSK_SEV_NOTE);
    psk_flow_summary(m, o->text[PSK_SUM_FLOWS], sizeof(o->text[0]));
}

/* R5: a reopened capture. What the record says of how it was made and seen;
 * what the packets say of what was in it; nothing the record did not hold
 * is made up (a replay has no losses, no HOLD, no marks of its own). */
static void reopen_summary(const struct psk_model *m, const struct psk_sum_setup *s, struct psk_sum *o)
{
    const struct ppc_evt_reopened *r = s->ro;
    bool rec = r && r->rec == 1;
    char a[32];
    char b[64];
    char t[160];

    line(o, PSK_SUM_DURATION, "DURATION", rec ? PSK_SEV_OK : PSK_SEV_NOTE);
    if (rec) {
        snprintf(o->text[PSK_SUM_DURATION], sizeof(o->text[0]), "%s" DOT "%s", psk_fmt_elapsed(r->duration_ms, a, sizeof(a)),
                 stopped_by((enum ppc_reason)r->stopped_by));
    } else {
        snprintf(o->text[PSK_SUM_DURATION], sizeof(o->text[0]), "%s", r ? "NOT KNOWN WITHOUT ITS RECORD" : "READING THE FILE");
    }

    line(o, PSK_SUM_COVERAGE, "COVERAGE", PSK_SEV_NOTE);
    t[0] = '\0';
    if (rec) {
        uint64_t lost = r->frames_lost;

        if (!r->losses_known) {
            add(t, sizeof(t), "! LOSSES NOT KNOWN");
            o->sev[PSK_SUM_COVERAGE] = PSK_SEV_WARN;
        } else if (lost) {
            snprintf(b, sizeof(b), "! %s LOST", psk_fmt_count(lost, a, sizeof(a)));
            add(t, sizeof(t), b);
            o->sev[PSK_SUM_COVERAGE] = PSK_SEV_WARN;
        }
        if (r->counted_only) {
            snprintf(b, sizeof(b), "%s COUNTED ONLY", psk_fmt_count(r->counted_only, a, sizeof(a)));
            add(t, sizeof(t), b);
        }
        if (r->held) {
            snprintf(b, sizeof(b), "%s HELD", psk_fmt_count(r->held, a, sizeof(a)));
            add(t, sizeof(t), b);
        }
        if (!t[0]) {
            add(t, sizeof(t), "NO LOSS COUNTED");
            o->sev[PSK_SUM_COVERAGE] = PSK_SEV_OK;
        }
    } else {
        add(t, sizeof(t), "NOT KNOWN WITHOUT ITS RECORD");
    }
    snprintf(b, sizeof(b), "%s PACKETS IN THE FILE", psk_fmt_count(m->c.seen, a, sizeof(a)));
    add(t, sizeof(t), b);
    snprintf(o->text[PSK_SUM_COVERAGE], sizeof(o->text[0]), "%s", t);

    /* SEEN and FINDINGS: of the packets, as the analyses read them again */
    line(o, PSK_SUM_SEEN, "SEEN", PSK_SEV_OK);
    if (m->air) {
        snprintf(o->text[PSK_SUM_SEEN], sizeof(o->text[0]), "%s NETWORK%s" DOT "%s DEVICE%s BY PSEUDONYM",
                 psk_fmt_count(m->at.bss, a, sizeof(a)), m->at.bss == 1 ? "" : "S",
                 psk_fmt_count(m->at.sta, b, sizeof(b)), m->at.sta == 1 ? "" : "S");
    } else if (m->have_net) {
        snprintf(o->text[PSK_SUM_SEEN], sizeof(o->text[0]), "%s DEVICE%s" DOT "%s DHCP SERVER%s",
                 psk_fmt_count(m->nt.hosts, a, sizeof(a)), m->nt.hosts == 1 ? "" : "S",
                 psk_fmt_count(m->nt.dhcp_servers, b, sizeof(b)), m->nt.dhcp_servers == 1 ? "" : "S");
    } else {
        snprintf(o->text[PSK_SUM_SEEN], sizeof(o->text[0]), "NOT ANALYZED");
        o->sev[PSK_SUM_SEEN] = PSK_SEV_NOTE;
    }
    port_line(m, s, o);
    line(o, PSK_SUM_FINDINGS, "FINDINGS", PSK_SEV_NOTE);
    if (m->air) {
        snprintf(o->text[PSK_SUM_FINDINGS], sizeof(o->text[0]), "%u ABOUT ACCESS POINTS",
                 (unsigned)m->airl.facts);
    } else {
        snprintf(o->text[PSK_SUM_FINDINGS], sizeof(o->text[0]), "%s TO CHECK" DOT "READ AGAIN FROM THE FILE",
                 psk_fmt_count(m->nt.events_warn, a, sizeof(a)));
        if (m->nt.events_warn) {
            o->sev[PSK_SUM_FINDINGS] = PSK_SEV_WARN;
        }
    }

    line(o, PSK_SUM_MARKS, "MARKS", PSK_SEV_NOTE);
    if (rec && r->marks) {
        snprintf(o->text[PSK_SUM_MARKS], sizeof(o->text[0]), "%s IN THE RECORD" DOT "NOT REPLAYED",
                 psk_fmt_count(r->marks, a, sizeof(a)));
    } else {
        snprintf(o->text[PSK_SUM_MARKS], sizeof(o->text[0]), "%s", rec ? "NONE IN THE RECORD" : "NOT KNOWN");
    }

    line(o, PSK_SUM_LIMITS, "LIMITS", PSK_SEV_NOTE);
    t[0] = '\0';
    add(t, sizeof(t), "REOPENED FROM A FILE");
    if (rec) {
        add(t, sizeof(t), r->keep == PPC_KEEP_FULL ? "FULL" : "HEADERS ONLY");
        add(t, sizeof(t), r->air ? "RADIO AND DRIVER LOSS NOT COUNTED" : "LOSS BEFORE CAPTURE NOT COUNTED");
        if (r->records_expired) {
            snprintf(b, sizeof(b), "%s LEFT THE BUFFER BEFORE SAVE", psk_fmt_count(r->records_expired, a, sizeof(a)));
            add(t, sizeof(t), b);
        }
    } else {
        add(t, sizeof(t), "STORED BYTES NOT KNOWN");
    }
    if (!m->air) {
        add(t, sizeof(t), "DIRECTION NOT KNOWN");
    }
    snprintf(o->text[PSK_SUM_LIMITS], sizeof(o->text[0]), "%s", t);

    line(o, PSK_SUM_RECORD, "RECORD", rec ? PSK_SEV_OK : r ? PSK_SEV_WARN : PSK_SEV_NOTE);
    if (r) {
        char w[80];

        snprintf(o->text[PSK_SUM_RECORD], sizeof(o->text[0]), "%s%s" DOT "%s", rec ? "" : "! ",
                 psk_reopen_record_text(r->rec, r->version, w, sizeof(w)), r->name);
    } else {
        snprintf(o->text[PSK_SUM_RECORD], sizeof(o->text[0]), "READING THE SAVED CAPTURE");
    }
}

void psk_summary(const struct psk_model *m, const struct psk_sum_setup *s, struct psk_sum *o)
{
    const struct ppc_counters *c = &m->c;
    uint64_t lost = c->kdrop + c->ifdrop;
    char a[32];
    char b[32];
    char t[160];
    unsigned i;

    memset(o, 0, sizeof(*o));
    if (s && s->reopened) {
        reopen_summary(m, s, o);
        return;
    }

    /* How long, and why it ended. */
    line(o, PSK_SUM_DURATION, "DURATION", PSK_SEV_OK);
    snprintf(o->text[PSK_SUM_DURATION], sizeof(o->text[0]), "%s" DOT "%s", psk_fmt_elapsed(c->elapsed_ms, a, sizeof(a)),
             stopped_by(m->reason));

    /* How much of it was seen: lost frames first, then what was only
     * counted or held. A loss is a warning; the rest is said. Only what the
     * capture can count: "NO LOSS COUNTED", never "every frame seen" - a
     * frame lost before the capture's socket is counted nowhere (R3; LIMITS
     * says so). */
    line(o, PSK_SUM_COVERAGE, "COVERAGE", lost ? PSK_SEV_WARN : (c->shed || c->held) ? PSK_SEV_NOTE : PSK_SEV_OK);
    t[0] = '\0';
    if (lost) {
        uint64_t base = c->seen + lost;
        uint64_t pm = base ? (lost * 1000u + base - 1u) / base : 0;

        snprintf(t, sizeof(t), "! %s LOST (%u.%u%%)", psk_fmt_count(lost, a, sizeof(a)), (unsigned)(pm / 10u),
                 (unsigned)(pm % 10u));
    }
    if (c->shed) {
        snprintf(b, sizeof(b), "%s COUNTED ONLY", psk_fmt_count(c->shed, a, sizeof(a)));
        add(t, sizeof(t), b);
    }
    if (c->held) {
        snprintf(b, sizeof(b), "%s HELD", psk_fmt_count(c->held, a, sizeof(a)));
        add(t, sizeof(t), b);
    }
    if (!t[0]) {
        add(t, sizeof(t), "NO LOSS COUNTED");
    }
    snprintf(b, sizeof(b), "%s PACKETS", psk_fmt_count(c->seen, a, sizeof(a)));
    add(t, sizeof(t), b);
    snprintf(o->text[PSK_SUM_COVERAGE], sizeof(o->text[0]), "%s", t);

    /* Who and what it saw. */
    line(o, PSK_SUM_SEEN, "SEEN", PSK_SEV_OK);
    if (m->air) {
        snprintf(o->text[PSK_SUM_SEEN], sizeof(o->text[0]), "%s NETWORK%s" DOT "%s DEVICE%s BY PSEUDONYM",
                 psk_fmt_count(m->at.bss, a, sizeof(a)), m->at.bss == 1 ? "" : "S",
                 psk_fmt_count(m->at.sta, b, sizeof(b)), m->at.sta == 1 ? "" : "S");
    } else if (m->have_net) {
        snprintf(o->text[PSK_SUM_SEEN], sizeof(o->text[0]), "%s DEVICE%s" DOT "%s DHCP SERVER%s",
                 psk_fmt_count(m->nt.hosts, a, sizeof(a)), m->nt.hosts == 1 ? "" : "S",
                 psk_fmt_count(m->nt.dhcp_servers, b, sizeof(b)), m->nt.dhcp_servers == 1 ? "" : "S");
    } else {
        snprintf(o->text[PSK_SUM_SEEN], sizeof(o->text[0]), "NOT ANALYZED");
        o->sev[PSK_SUM_SEEN] = PSK_SEV_NOTE;
    }
    port_line(m, s, o);

    /* What is worth a look: counted, then the first two named as the
     * overview names them. AIR has facts about access points, no
     * verdict (ADR-016 amendment 17, rule 114). */
    if (m->air) {
        line(o, PSK_SUM_FINDINGS, "FINDINGS", PSK_SEV_NOTE);
        snprintf(o->text[PSK_SUM_FINDINGS], sizeof(o->text[0]), "%u ABOUT ACCESS POINTS" DOT "%s JOINS" DOT "%s LEAVES",
                 (unsigned)m->airl.facts,
                 psk_fmt_count(m->at.joins, a, sizeof(a)), psk_fmt_count(m->at.leaves, b, sizeof(b)));
    } else {
        struct psk_find f[2];
        uint64_t in_packets = 0;
        unsigned nf = m->have_net_lists ? psk_findings(m, f, 2) : 0;

        for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
            in_packets += c->sig[i];
        }
        line(o, PSK_SUM_FINDINGS, "FINDINGS",
             m->nt.events_warn ? PSK_SEV_WARN : (m->nt.events_note || in_packets) ? PSK_SEV_NOTE : PSK_SEV_OK);
        t[0] = '\0';
        if (m->nt.events_warn) {
            snprintf(b, sizeof(b), "! %s TO CHECK", psk_fmt_count(m->nt.events_warn, a, sizeof(a)));
            add(t, sizeof(t), b);
        }
        if (m->nt.events_note) {
            snprintf(b, sizeof(b), "%s NOTE%s", psk_fmt_count(m->nt.events_note, a, sizeof(a)),
                     m->nt.events_note == 1 ? "" : "S");
            add(t, sizeof(t), b);
        }
        if (in_packets) {
            snprintf(b, sizeof(b), "%s IN PACKETS", psk_fmt_count(in_packets, a, sizeof(a)));
            add(t, sizeof(t), b);
        }
        if (!t[0]) {
            add(t, sizeof(t), "NONE");
        }
        for (i = 0; i < nf; i++) {
            add(t, sizeof(t), f[i].text);
        }
        snprintf(o->text[PSK_SUM_FINDINGS], sizeof(o->text[0]), "%s", t);
    }

    /* The marks. */
    line(o, PSK_SUM_MARKS, "MARKS", m->nmarks ? PSK_SEV_OK : PSK_SEV_NOTE);
    if (m->nmarks) {
        snprintf(o->text[PSK_SUM_MARKS], sizeof(o->text[0]), "%s MARK%s" DOT "THE NEWEST AT %s",
                 psk_fmt_count(m->nmarks, a, sizeof(a)), m->nmarks == 1 ? "" : "S",
                 psk_fmt_elapsed(m->last_mark.at_ms, b, sizeof(b)));
    } else {
        snprintf(o->text[PSK_SUM_MARKS], sizeof(o->text[0]), "NONE");
    }

    /* What it could not see. */
    line(o, PSK_SUM_LIMITS, "LIMITS", PSK_SEV_NOTE);
    t[0] = '\0';
    if (s && s->simulated) {
        add(t, sizeof(t), "REPLAYED OR SIMULATED");
    } else if (m->air) {
        add(t, sizeof(t), m->plan.n > 1 ? "ONE CHANNEL AT A TIME" : "ONE CHANNEL");
    } else {
        add(t, sizeof(t), "SWITCH PORT VIEW");
    }
    /* Where a loss would not be counted: in the interface, its driver and
     * its bus, and for AIR on the air itself (R3). A replay has none. */
    if (!s || !s->simulated) {
        add(t, sizeof(t), m->air ? "RADIO AND DRIVER LOSS NOT COUNTED" : "LOSS BEFORE CAPTURE NOT COUNTED");
    }
    if (m->air) {
        add(t, sizeof(t), "DEVICES BY PSEUDONYM");
    }
    if (!s || !s->full) {
        add(t, sizeof(t), "HEADERS ONLY");
    }
    if (s && !m->air && s->cfilter != PPC_CFILTER_ALL) {
        snprintf(b, sizeof(b), "FILTER %s", psk_cfilter_label((enum ppc_cfilter)s->cfilter));
        add(t, sizeof(t), b);
    }
    if (c->first_seq > 1) {
        snprintf(b, sizeof(b), "%s LEFT THE BUFFER", psk_fmt_count((uint64_t)c->first_seq - 1u, a, sizeof(a)));
        add(t, sizeof(t), b);
    }
    snprintf(o->text[PSK_SUM_LIMITS], sizeof(o->text[0]), "%s", t);

    /* What SAVE writes, or wrote. */
    line(o, PSK_SUM_RECORD, "RECORD", PSK_SEV_NOTE);
    if (m->save == PSK_SAVE_DONE && m->rec == PSK_SAVE_DONE) {
        o->sev[PSK_SUM_RECORD] = PSK_SEV_OK;
        snprintf(o->text[PSK_SUM_RECORD], sizeof(o->text[0]), "%s" DOT "%s", m->rec_name,
                 psk_fmt_bytes(m->rec_bytes, a, sizeof(a)));
    } else if (m->save == PSK_SAVE_DONE && m->rec == PSK_SAVE_FAILED) {
        o->sev[PSK_SUM_RECORD] = PSK_SEV_WARN;
        snprintf(o->text[PSK_SUM_RECORD], sizeof(o->text[0]), "! NOT WRITTEN: %s" DOT "THE CAPTURE IS SAVED",
                 psk_record_fail_text(m->rec_fail));
    } else if (m->state == PPC_STATE_SAVING || m->save == PSK_SAVE_RUNNING) {
        snprintf(o->text[PSK_SUM_RECORD], sizeof(o->text[0]), "WRITTEN WITH THE CAPTURE");
    } else {
        snprintf(o->text[PSK_SUM_RECORD], sizeof(o->text[0]), "ON SAVE: THE CAPTURE (PCAPNG) AND THIS SUMMARY (JSON)");
    }
}
