/*
 * PacketShark's line protocol between the shell and pos-capture
 * (ARCHITECTURE §3; DESIGN_DECISIONS D2).
 *
 * Transport: one AF_UNIX stream socketpair, the helper's stdin and stdout.
 * Lines of at most PPC_LINE_MAX bytes ending in '\n'. Helper-to-shell lines
 * separate fields with a tab. Shell-to-helper lines may use tabs or spaces,
 * so the helper can be driven by hand from a serial console during bring-up
 * (BusyBox ash completes a typed tab). Text derived from a packet never
 * carries a tab or newline (ppc_format.h sanitizes it).
 *
 * Implemented (M2/M3; view, the window's rank and time anchors, inspect and
 * pin since M5/M6, protocol 2; the view's findings, marks, save and the
 * finding line since M7/M8, protocol 3; the sixth finding, the view's
 * diagnosis, the diag and detail lines since M11.1, protocol 4; the network
 * intelligence, the net command and the net lines since M12.1, protocol 5;
 * marks and their evidence since N1.0, protocol 6; AIR, passive Wi-Fi
 * monitoring on a USB adapter, since protocol 8: start's air plan, the air
 * command, the medium, air and air.* lines, and four evidence kinds;
 * ADR-016 amendment 4; the session record SAVE writes beside the capture,
 * and the record line, since protocol 9, R1.0; PORT, what the switch's own
 * protocols and IPv6's infrastructure messages say about the port, the port
 * command and the port lines, since protocol 11, ADR-016 amendment 7):
 *
 *   shell -> helper
 *     start <iface> <headers|full> <promisc 0|1> <cfilter> <limit_s> [air <plan>]
 *                                     with "air", an AIR capture on that
 *                                     adapter (protocol 8): plan is
 *                                     <width>:<dwell_ms>:<ch>[,<ch>...]
 *                                     (struct ppc_air_plan); promisc 0 and
 *                                     cfilter all
 *     hold <0|1>
 *     stop
 *     discard
 *     view <id> <time|newest|len> <classes> <host|-> <port> <pinned 0|1> [<signals> [<diag> [<flow>]]]
 *                                     the list's display filter and sort;
 *                                     classes is a hex mask of enum ppc_class,
 *                                     signals a hex mask of PPC_SIG_* (M7): only
 *                                     packets with one of those findings;
 *                                     diag an enum ppc_diag_code (M11.1): only
 *                                     packets with that diagnosis, 0 any
 *     window <req> <tail|seq:N|rank:N|us:N> <before> <after>
 *                                     at most PPC_WINDOW_MAX rows of the view
 *     inspect <req> <seq> <step -1|0|1>
 *                                     one packet's layers, fields and bytes; a
 *                                     step moves to its neighbour in the view
 *     pin <seq> <0|1>
 *     marks <req> <buckets>           where the view's findings are (M7): the
 *                                     view cut into at most 64 equal parts
 *     names                           before `start`, once: the capture reads the
 *                                     server names TLS clients ask for
 *                                     (protocol 21, ADR-016 amendment 16)
 *     save                            write the stopped capture to a file (M8)
 *     net <req>                       the devices, DHCP servers, leases and
 *                                     events as they stand (M12.1)
 *     mark                            mark this moment (N1.0): answered at
 *                                     once by a `mark` line
 *     evid <req> <id>                 a mark's evidence as it stands; id 0 is
 *                                     the newest mark
 *     intel <req> <mark> <pair>       a mark's comparisons (N1.2, protocol 7):
 *                                     pair 1 the minute after against the
 *                                     minute before, pair 0 the minute before
 *                                     against its reference; mark 0 is the
 *                                     newest. Answered by in.begin, two in.vis,
 *                                     five in.cmp and in.end, queued whole
 *     air <req>                       the access points, stations and
 *                                     channels as they stand (protocol 8)
 *     port <req>                      the port's neighbours, bridges, 802.1X,
 *                                     VLANs, routers, prefixes, DHCPv6
 *                                     servers and events as they stand
 *                                     (protocol 11, PORT)
 *     flows <req> <sort> <l4> <scope> <state> <service> <host|-> <offset> <count>
 *     flow <req> <id>
 *     flowof <req> <seq>
 *     talkers <req> <sort>
 *     services <req>                  FLOW (protocol 12): a page of flows, one
 *                                     flow, a packet's flow, the top talkers,
 *                                     the services; the view's ninth word is a
 *                                     flow's id. Field by field in ppc_proto.c,
 *                                     section FLOW
 *     stats                           one snapshot now
 *     quit
 *
 *   helper -> shell
 *     hello <proto> <version> <backend>
 *     state <idle|capturing|hold|saving|stopped> <reason> <iface|-> <speed_mbps> <clock_set>
 *     stats <elapsed_ms> <seen> <stored> <held> <kdrop> <ifdrop> <shed> <bytes> <pps> <bps>
 *           <first_seq> <last_seq> <match> <fill_permille> <ui_skipped> <c0..c7> <s0..s5>
 *     diag <36 figures of struct ppc_diag, in its order>
 *                                     the DNS and TCP diagnosis (M11.1), once
 *                                     a second while capturing, and on stop
 *     net <33 figures of struct ppc_net_totals, in its order>
 *                                     the network intelligence's totals (M12.1),
 *                                     once a second while capturing, on stop,
 *                                     and before each answer below
 *     net.begin <req>
 *     net.host <mac> <ip|-> <flags> <pkts> <bytes> <name|->
 *     net.srv <ip> <mac> <relayed 0|1> <offers> <acks> <naks> <seq> <lease_s>
 *             <router|-> <dns|-> <mask|->
 *     net.lease <ip> <mac> <server> <lease_s> <rel_us> <seq> <name|->
 *     net.evt <kind> <sev> <count> <seq> <first_us> <last_us> <ip|-> <mac|->
 *             <ip2|-> <mac2|->
 *     net.end <req>                   the answer to `net`, queued whole: at
 *                                     most PPC_NET_WIRE_HOSTS devices (most
 *                                     bytes first), _SERVERS, _LEASES (newest
 *                                     first) and _EVENTS (warnings first)
 *     bin <second> <c0..c7> <held>
 *     rows.begin <req> <filter_id> <first_rank> <match> <first_seq> <last_seq> [<anchor_rank>]
 *     row <seq> <rel_us> <gap_us> <dir> <class> <word> <len> <signal> <src> <dst> <info> [<flags>]
 *     rows.end <req>
 *     pkt.begin <req> <seq> <rank> <match> <rel_us> <gap_us> <dir> <class> <word>
 *               <wire_len> <stored> <signal> <flags>
 *     pkt.ends <src> <src_sub> <src_filter> <dst> <dst_sub> <dst_filter>
 *     layer <index> <class|-> <name> <summary>
 *     field <layer> <name> <value> <off|-> <len> <filter|->
 *     hex <off> <hex> <ascii>
 *     pkt.end <req>
 *     pinned <seq> <0|1> <pins>
 *     finding <layer> <text>          inside pkt.begin..pkt.end: a finding of
 *                                     the packet, under that layer (M7)
 *     detail <layer> <text>           inside pkt.begin..pkt.end: what the DNS
 *                                     or TCP diagnosis says of the packet, not
 *                                     a fault (M11.1)
 *     marks <req> <view_id> <match> <buckets> <hex mask>
 *     mark <id> <first> <at_ms> <state> <seq> <wall_s>
 *                                     a mark was set (N1.0): its id, the oldest
 *                                     id still held, when (ms since START),
 *                                     what the capture was doing, the newest
 *                                     packet then, and the wall clock (0 when
 *                                     it is not set)
 *     ev.begin <req> <id> <first> <last> <at_ms> <state> <seq> <wall_s> <now_ms>
 *              <cfilter> <unanalyzed> <edge_lost|-> <edge_from|-> <edge_to|->
 *                                     the head of a mark's evidence: which
 *                                     mark of the ones held, when, and the
 *                                     wall clock then (after STOP: at STOP);
 *                                     the capture filter the source applied
 *                                     (all, ip, names, noself), the classes
 *                                     whose analysis could not start (a hex
 *                                     mask of enum ppc_class among DHCP, ARP
 *                                     and DNS); and when the drop counters
 *                                     could not be read at the mark, the last
 *                                     good reading before it, the first after
 *                                     it, and what that one told was lost in
 *                                     between: "0 - -" when they were read,
 *                                     "- <from> -" while no reading has come
 *     ev.win <side 0|1> <flags> <span_ms> <watched_s> <held_s> <shed_s> <lost>
 *            <kept> <more> <k1..k18> <lost_near> <unknown_from|->
 *                                     one side of the mark: the window before
 *                                     it (0) or after it (1), how much of it was
 *                                     watched, and every observation counted by
 *                                     kind (enum ppc_ev_kind, in its order);
 *                                     lost in a spell without a counter reading
 *                                     that reaches past its far end (apart), and
 *                                     the last good reading before a spell still
 *                                     open in it, whose losses are not known
 *     ev.obs <side> <kind> <flags> <t_ms> <seq> <alive> <mac|-> <ip|-> <ip2|->
 *            <a> <b>                  one observation kept as a row; alive says
 *                                     what the buffer still holds of its packet
 *     ev.end <req>                    the answer to `evid`, queued whole
 *     in.begin <req> <mark> <pair> <at_ms> <now_ms> <final 0|1>
 *                                     the head of a mark's comparisons (N1.2):
 *                                     final once the window and the wait of its
 *                                     last questions have passed, or STOP
 *     in.vis <side 0|1> <from_ms> <to_ms> <watched_s> <held_s> <shed_s> <gap_s>
 *            <frames> <lost_lo> <lost_hi> <loss_known 0|1> <own_in> <own_out>
 *                                     what the capture saw of each window
 *     in.cmp <metric> <verdict> <quality> <reason> <notes> <n0> <n1> <k0> <k1>
 *            <stat0> <stat1> <und0> <und1> <p_e6> <ref1> <ref2> <ref3> <ref4>
 *                                     one comparison, as the engine made it
 *                                     (ppc_intel.h): its words, its counts,
 *                                     and up to four packets as <seq>:<alive>
 *                                     (alive: 0 gone, 1 summary, 2 whole) or -
 *     in.end <req>                    the answer to `intel`, queued whole
 *     medium <eth|air> <plan|->       what the capture is (protocol 8), sent
 *                                     once START is accepted, before its state
 *     air <PPC_AIR_FIELDS figures of struct ppc_air_totals, in its order>
 *                                     an AIR capture's totals, once a second
 *                                     while capturing, on stop, and before
 *                                     each answer below
 *     air.begin <req> <bss> <sta> <chans> <facts>
 *     air.bss <bssid> <freq> <chan> <sec> <rssi> <rssi_max> <beacons> <frames>
 *             <stations> <leaves> <first_us> <last_us> <heard> <due>
 *             <load|-> <load_sta> <flags> <ssid|->
 *                                     heard of due: beacons, while the radio
 *                                     listened there; load (of 255) and
 *                                     load_sta: what it says itself
 *     air.sta <pseudonym> <bssid|-> <freq> <rssi> <frames> <bytes> <probes>
 *             <joins> <leaves> <first_us> <last_us> <flags>
 *     air.ch <freq> <chan> <frames> <bytes> <beacons> <mgmt> <data>
 *            <airtime_us> <dwell_ms> <rssi_max> <retries> <says|-> <said_by>
 *                                     retries: of data; says: the median
 *                                     (of 255) of what said_by access points
 *                                     say of the channel's use
 *     air.fact <kind> <from> <to> <bssid> <bssid|-> <seq> <count>
 *              <first_us> <last_us>   what an access point did that is worth
 *                                     a look (protocol 22; ADR-016 amendment
 *                                     17, rule 114), the newest first, at
 *                                     most PPC_AIR_WIRE_FACTS; air.begin's
 *                                     <facts> is how many there are
 *     air.end <req>                   the answer to `air`, queued whole: at
 *                                     most PPC_AIR_WIRE_BSS access points
 *                                     (strongest first), PPC_AIR_WIRE_STA
 *                                     stations (most frames first) and every
 *                                     channel. Stations appear by pseudonym
 *                                     only (ADR-016 amendment 4, rule 24)
 *     port <PPC_PORT_FIELDS figures of struct ppc_port_totals, in its order>
 *                                     PORT's totals (protocol 11), once a
 *                                     second while capturing, on stop, and
 *                                     before each answer below
 *     port.id <src> <seq> <last_us> <ttl_s> <name|-> <chassis|-> <port|->
 *             <port_desc|-> <vlan> <voice_vlan> <poe> <poe_class>
 *             <poe_alloc_dw> <nbrs>
 *                                     what PORT headlines (src 0 nothing
 *                                     heard yet, 1 LLDP, 2 CDP), queued whole
 *                                     whenever it changes and once after START
 *     port.begin <req> <now_us> <listen_ms> <joined> <cfilter> <wired 0|1>
 *     port.nbr <proto> <nflags> <mac> <seq> <count> <first_us> <last_us> <ttl_s>
 *              <chassis_sub> <chassis|-> <port_sub> <port|-> <port_desc|->
 *              <name|-> <sys_desc|-> <platform|-> <caps> <caps_on> <mgmt|->
 *              <pvid> <voice_vlan> <voice_prio> <voice_dscp> <vlans|-> <poe>
 *              <poe_class> <poe_req_dw> <poe_alloc_dw> <mau_type> <macphy>
 *              <duplex> <max_frame> <med_class> <vtp|->
 *                                     vlans is <id>:<name> for each 802.1 VLAN
 *                                     name, joined by commas (a name's own
 *                                     commas are sent as dots; its first colon
 *                                     ends the id)
 *     port.stp <bridge> <root|-> <mac|-> <root_cost> <port_id> <version> <bflags>
 *              <pvst> <pvst_vlan> <hello_ms> <max_age_ms> <fwd_delay_ms> <count>
 *              <tc> <seq> <first_us> <last_us> <mst_name|-> <mst_rev>
 *                                     bridge and root as PPC_BRIDGE_TEXT
 *     port.dot1x <frames> <starts> <logoffs> <keys> <requests> <id_requests>
 *                <responses> <successes> <failures> <own> <methods|->
 *                <auth_mac|-> <seq> <first_us> <last_us>
 *                                     methods: EAP types in decimal joined by
 *                                     commas; never an identity or method data
 *     port.vlan <vid> <prios> <advertised> <frames> <seq> <last_us>
 *     port.rtr <ip> <mac|-> <raflags> <rflags> <hop_limit> <lifetime_s> <mtu>
 *              <prefixes_n> <dns_n> <dns|-> <count> <seq> <first_us> <last_us>
 *     port.pfx <prefix> <len> <pflags> <valid_s> <preferred_s> <router|->
 *              <routers> <seq> <last_us>
 *     port.d6 <duid_type> <duid_len> <ip|-> <mac|-> <advertises> <replies>
 *             <dns|-> <seq> <first_us>
 *     port.evt <kind> <sev> <count> <seq> <seq2> <first_us> <last_us> <a|-> <b|->
 *              <mac|-> <mac2|-> <v1> <v2>
 *                                     a and b as enum ppc_port_kind says: an
 *                                     address, a bridge id, a port or a name,
 *                                     as printable text
 *     port.end <req>                  the answer to `port`, queued whole: at
 *                                     most PPC_PORT_WIRE_NBRS neighbours,
 *                                     _STP bridges, one dot1x, _VLANS, _RTRS,
 *                                     _PFX, _D6 and _EVENTS. Every figure in
 *                                     decimal; text from a frame is printable
 *                                     ASCII cut to its field; a PORT line may
 *                                     carry words after its fields, which an
 *                                     older app ignores
 *     flow <PPC_FLOW_FIELDS figures of struct ppc_flow_totals, in its order>
 *                                     FLOW's totals (protocol 12), once a
 *                                     second while capturing, on stop, and
 *                                     before each answer below
 *     flows.begin <req> <total> <offset> <now_us>
 *     flows.row <the fields of struct ppc_evt_flow_row, in its order>
 *     flows.end <req>                 the answer to `flows`, queued whole
 *     flow.detail <a row's fields> <first_seq> <last_seq> <syn_seq> <synack_seq>
 *                 <end_seq> <name_seq> <handshake_us> <peak_bps> <active_s>
 *                 <init_reason>
 *     flow.series <id> <dir> <n> <b1,b2,...|->
 *     flow.end <req>                  the answer to `flow`: its detail and, when
 *                                     tracked, a series each way; `error noflow`
 *                                     when it is not in the table
 *     flow.of <req> <seq> <id|0>
 *     talk.begin <req> <total>, talk.row <ip> <flags> <name|-> <bytes_out>
 *              <bytes_in> <pkts_out> <pkts_in> <flows> <peers> <rate_bps>
 *              <first_us> <last_us>, talk.end <req>
 *     svc.begin <req> <total>, svc.row <service> <bytes> <packets> <flows>
 *              <permille>, svc.end <req>
 *                                     every FLOW line has exactly its fields
 *                                     (ppc_proto.c, section FLOW)
 *     saved <run|done|fail> <packets> <total> <bytes> <name|code>
 *                                     SAVE's progress and outcome (M8); name is
 *                                     the file's name, without its folder
 *     record <done|fail> <bytes> <name|code>
 *                                     the session record SAVE writes beside
 *                                     the capture (protocol 9, R1.0), sent just
 *                                     before `saved done`: its name, or why it
 *                                     was not written (the capture is saved
 *                                     either way)
 *     error <code> <text>
 *     note <key> <value>
 *     bye
 *
 * Unknown words are ignored on both sides, for robustness: a line that is
 * not understood is skipped, not acted on. That is not compatibility
 * between versions. The contract is lockstep: the shell and the helper are
 * installed together, and the shell refuses a helper whose hello names
 * another protocol than its own PPC_PROTO_VERSION, saying both
 * (apps/packetshark/psk_session.c, PSK_EXIT_VERSION; PACKETSHARK.md §6).
 *
 * Pure C, no LVGL, no allocation (tests/ppc_proto_test.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_PROTO_H
#define PPC_PROTO_H

#include "ppc_format.h"
#include "ppc_l2ctl.h"
#include "ppc_record.h"

#include <stddef.h>
#include <stdint.h>

#define PPC_PROTO_VERSION 22 /* AIR's health: air.fact, four fields on air.bss, three on air.ch, one on air.begin, a kind of evidence (21 brought server names) */

/* MIRROR (ADR-016 amendment 12, rule 85): a capture on a switch's mirror
 * port, the one that asks for promiscuous mode. 0, as every shipped build
 * has it: the helper refuses a promiscuous start and the app does not offer
 * one. 1 is the test kit's, until gates H-PROMISC and H-SPAN have passed on
 * the unit and the product owner turns it on. */
#ifndef PPC_MIRROR
#define PPC_MIRROR 0
#endif
#define PPC_LINE_MAX 1024
#define PPC_IFACE_MAX 16
#define PPC_WINDOW_MAX 48
#define PPC_TEXT_MAX 160
#define PPC_FIELDS_MAX 48

enum ppc_state {
    PPC_STATE_IDLE = 0,
    PPC_STATE_CAPTURING,
    PPC_STATE_HOLD,
    PPC_STATE_SAVING,
    PPC_STATE_STOPPED,
};

/* Why a session is in its state. */
enum ppc_reason {
    PPC_REASON_NONE = 0,
    PPC_REASON_USER,   /* STOP pressed */
    PPC_REASON_LIMIT,  /* the session's time limit */
    PPC_REASON_LINK,   /* the interface went down or lost its carrier */
    PPC_REASON_END,    /* a replayed file ended */
    PPC_REASON_ERROR,  /* the source failed */
    PPC_REASON_STORAGE, /* protocol 14: a recording ended it (its budget, the card): the `rec` line says which */
    PPC_REASON_RECEIVER, /* protocol 16: the capture was sent live, and its receiver went away */
};

/* Where a live stream stands (ADR-016 amendment 13). */
enum ppc_live_state {
    PPC_LIVE_NONE = 0,
    PPC_LIVE_ON,
    PPC_LIVE_DONE, /* the capture ended, and all that waited was taken */
    PPC_LIVE_GONE, /* the receiver went away, or took nothing more */
    PPC_LIVE_STATES
};
#define PPC_LIVE_TOKEN 33 /* 16 to 32 hex digits: the pipe is "live-<token>" in the runtime folder */

/* Capture-filter presets (ARCHITECTURE §7.1). Fixed strings, whose text
 * tests/ppc_proto_test.c checks. No host test compiles them with libpcap
 * (the host build has no libpcap unless PACKETSHARK_PCAP=1, and nothing calls
 * ppc_source_pcap_compile_check yet): a live source compiles the one asked
 * for at START and refuses the capture if it does not compile. All four
 * were applied on a live source on Unit A (PACKETSHARK.md §9.16). */
enum ppc_cfilter {
    PPC_CFILTER_ALL = 0,
    PPC_CFILTER_IP,
    PPC_CFILTER_NAMES,
    PPC_CFILTER_NOSELF,
    PPC_CFILTER_COUNT
};

/* Replace what is not printable ASCII with '.', in place. */
void ppc_sanitize(char *s);
/* The same, keeping exactly two well-formed UTF-8 marks the inspector's own
 * words use, the middle dot (U+00B7) and the right arrow (U+2192). Never
 * used on bytes taken from a packet, which ppc_sanitize() makes ASCII. */
void ppc_sanitize_marks(char *s);

const char *ppc_state_name(enum ppc_state s);
const char *ppc_reason_name(enum ppc_reason r);
const char *ppc_cfilter_id(enum ppc_cfilter f);
/* -1 for an unknown id. */
int ppc_cfilter_parse(const char *id);
/* The classes of a mark's evidence (PPC_EV_CLASSES) a preset keeps out of
 * the capture, read from its expression below: NAMES passes DNS and DHCP
 * by their ports and no ARP; IP passes ARP by name; ALL and NOSELF keep
 * every one of them. */
uint8_t ppc_cfilter_excludes(enum ppc_cfilter f);
/* The tcpdump expression of a preset, "" for ALL. self is this device's
 * IPv4 address in dotted form, or NULL when it has none: NOSELF then
 * excludes SSH by port alone. Returns buf. */
const char *ppc_cfilter_expr(enum ppc_cfilter f, const char *self, char *buf, size_t buflen);

/* ---- commands -------------------------------------------------------------------- */

enum ppc_cmd_kind {
    PPC_CMD_NONE = 0, /* an empty line, or a word this helper does not know */
    PPC_CMD_BAD,      /* a known word with bad arguments */
    PPC_CMD_START,
    PPC_CMD_HOLD,
    PPC_CMD_STOP,
    PPC_CMD_DISCARD,
    PPC_CMD_WINDOW,
    PPC_CMD_STATS,
    PPC_CMD_QUIT,
    PPC_CMD_VIEW,
    PPC_CMD_INSPECT,
    PPC_CMD_PIN,
    PPC_CMD_MARKS,
    PPC_CMD_SAVE,
    PPC_CMD_NET, /* M12.1 */
    PPC_CMD_MARK, /* N1.0 */
    PPC_CMD_EVID, /* N1.0 */
    PPC_CMD_INTEL, /* N1.2 */
    PPC_CMD_AIR,   /* protocol 8 */
    PPC_CMD_REF_LOOK, /* protocol 17 */
    PPC_CMD_REF_SAVE,
    PPC_CMD_REF_COMPARE,
    PPC_CMD_LIVE,   /* protocol 16: the start that follows is sent live */
    PPC_CMD_NAMES,  /* protocol 21: the start that follows reads server names (amendment 16) */
    PPC_CMD_REOPEN, /* protocol 10 (R5): a saved capture, by name */
    PPC_CMD_PORT,   /* protocol 11 (PORT): the port's lists, u.req */
    PPC_CMD_FLOWS,  /* protocol 12 (FLOW): a page of flows, req + flowq */
    PPC_CMD_FLOW,   /* one flow's detail and series, req + flow_id */
    PPC_CMD_FLOWOF, /* the flow a stored packet belongs to, req + seq */
    PPC_CMD_TALKERS,/* the top talkers, req + flowq.sort */
    PPC_CMD_SERVICES, /* the service distribution, req */
    PPC_CMD_VEXPR,    /* protocol 13: a view's filter as an expression: view_id, sort, expr */
    PPC_CMD_XCOUNT,   /* what an export of a scope would hold: req, xs */
    PPC_CMD_EXPORT,   /* an export: req, xs */
    PPC_CMD_HOPEN,    /* protocol 14 (RECORDER): a recording's history, by its folder's name: rec_name */
    PPC_CMD_HWINDOW,  /* a stretch of a recording's packets into the buffer: rec_name, h_from, h_to, seq */
    PPC_CMD_HIST,     /* the timeline's columns: req, h_from, h_to, h_n */
    PPC_CMD_HEVENTS,  /* its events and marks: req, h_from, h_to, h_skip */
    PPC_CMD_HFLOWS,   /* its busiest flows: req, h_from, h_to */
};

/* ---- AIR's channel plan (protocol 8; ADR-016 amendment 4, rule 28) ----------------- */

#define PPC_AIR_PLAN_MAX 16u
#define PPC_AIR_DWELL_MIN_MS 100u
#define PPC_AIR_DWELL_MAX_MS 5000u
#define PPC_AIR_PLAN_TEXT 96

/* Where the radio listens: one channel, or up to PPC_AIR_PLAN_MAX hopped in
 * order with dwell_ms on each. width is 20, or 40 and 80 for one 5 GHz
 * channel; a wider width listens on that channel's 40 or 80 MHz block. */
struct ppc_air_plan {
    uint8_t n;
    uint8_t chans[PPC_AIR_PLAN_MAX];
    uint8_t width;
    uint16_t dwell_ms;
};

/* "<width>:<dwell_ms>:<ch>[,<ch>...]", e.g. "20:250:1,6,11,36". 0, or -1
 * when it does not parse or breaks a rule above (a channel outside 1..14
 * and 32..177, the same channel twice, a wide plan of more than one
 * channel or on 2.4 GHz). */
int ppc_air_plan_parse(const char *text, struct ppc_air_plan *p);
int ppc_air_plan_format(const struct ppc_air_plan *p, char *buf, size_t n);

/* Where a window is anchored. */
enum ppc_anchor {
    PPC_ANCHOR_TAIL = 0, /* the newest packet's end of the view */
    PPC_ANCHOR_SEQ,      /* this packet, or its nearest neighbour in the view */
    PPC_ANCHOR_RANK,     /* this position in the view */
    PPC_ANCHOR_US,       /* the first packet at or after this time (us since the first) */
};

#define PPC_HOST_TEXT 48
/* A view's classes mask for every class. */
#define PPC_CLASSES_ALL 0xffu
/* The inspector's hex lines carry this many bytes each. */
#define PPC_HEX_PER_LINE 8u

/* Row and packet flags (the row's last field, pkt.begin's flags). */
#define PPC_ROWF_PINNED 0x01u
#define PPC_ROWF_GONE 0x02u      /* the bytes left the buffer: summary only */
#define PPC_ROWF_TRUNCATED 0x04u
#define PPC_ROWF_MALFORMED 0x08u
#define PPC_ROWF_GRO 0x10u

/* ---- FLOW (protocol 12; docs/apps/packetshark/FLOW.md) ----------------------------- */

/* A flow is one conversation: an IP protocol between two addresses (and two
 * ports for TCP and UDP), both directions in one entry. "a" is the side
 * that began it when that was SEEN (a SYN) or INFERRED (the first packet,
 * or the ephemeral port); "b" the other. Part of the protocol. */

/* What a list is ordered by. */
enum ppc_flow_sort {
    PPC_FS_BYTES = 0,   /* bytes both ways, most first */
    PPC_FS_PACKETS,
    PPC_FS_RATE,        /* the last second's rate, highest first */
    PPC_FS_RECENT,      /* last packet, newest first */
    PPC_FS_DURATION,    /* last - first, longest first */
    PPC_FS_START,       /* first packet, oldest first */
    PPC_FS_COUNT
};

/* Which flows a list keeps. */
enum ppc_flow_scope {
    PPC_FSC_ALL = 0,
    PPC_FSC_OWN,        /* this device is one end */
    PPC_FSC_OTHERS,     /* neither end is this device (unicast between others: a mirror port's view) */
    PPC_FSC_GROUP,      /* to a broadcast or multicast address */
    PPC_FSC_COUNT
};

enum ppc_flow_state_filter { PPC_FST_ALL = 0, PPC_FST_ACTIVE, PPC_FST_ENDED, PPC_FST_COUNT };

/* The service, from the server's port and the IP protocol. ALWAYS INFERRED:
 * a port says what a service usually is, not what this flow carries. */
enum ppc_flow_service {
    PPC_SVC_NONE = 0,
    PPC_SVC_OTHER_TCP,
    PPC_SVC_OTHER_UDP,
    PPC_SVC_ICMP,
    PPC_SVC_ICMP6,
    PPC_SVC_OTHER_IP,   /* another IP protocol (ESP, GRE, IGMP ...) */
    PPC_SVC_HTTP,       /* 80, 8080 */
    PPC_SVC_HTTPS,      /* 443/TCP, 8443 */
    PPC_SVC_QUIC,       /* 443/UDP */
    PPC_SVC_DNS,        /* 53 */
    PPC_SVC_DOT,        /* 853 */
    PPC_SVC_MDNS,       /* 5353 */
    PPC_SVC_LLMNR,      /* 5355 */
    PPC_SVC_NETBIOS,    /* 137, 138, 139 */
    PPC_SVC_SMB,        /* 445 */
    PPC_SVC_SSH,        /* 22 */
    PPC_SVC_TELNET,     /* 23 */
    PPC_SVC_FTP,        /* 20, 21 */
    PPC_SVC_SMTP,       /* 25, 465, 587 */
    PPC_SVC_IMAP,       /* 143, 993 */
    PPC_SVC_POP3,       /* 110, 995 */
    PPC_SVC_NTP,        /* 123 */
    PPC_SVC_SNMP,       /* 161, 162 */
    PPC_SVC_SYSLOG,     /* 514 */
    PPC_SVC_DHCP,       /* 67, 68 */
    PPC_SVC_DHCP6,      /* 546, 547 */
    PPC_SVC_SSDP,       /* 1900 */
    PPC_SVC_RDP,        /* 3389 */
    PPC_SVC_VNC,        /* 5900 */
    PPC_SVC_MQTT,       /* 1883, 8883 */
    PPC_SVC_COAP,       /* 5683 */
    PPC_SVC_RTSP,       /* 554 */
    PPC_SVC_SIP,        /* 5060, 5061 */
    PPC_SVC_LDAP,       /* 389, 636 */
    PPC_SVC_KERBEROS,   /* 88 */
    PPC_SVC_IPP,        /* 631, 9100 */
    PPC_SVC_DB,         /* 1433, 3306, 5432, 6379, 27017 */
    PPC_SVC_COUNT
};

/* Flow flags (`flows.row`, `flow.detail`). */
#define PPC_FF_OWN 0x0001u       /* this device is one end (SEEN: its MAC sent or received the frames) */
#define PPC_FF_GROUP 0x0002u     /* to a broadcast or multicast address */
#define PPC_FF_INIT_SEEN 0x0004u /* a's role SEEN: it sent the SYN (TCP) or the first packet of a request seen whole */
#define PPC_FF_ENDED 0x0008u     /* TCP: FIN both ways or RST; others: idle past PPC_FLOW_IDLE_S */
#define PPC_FF_PARTIAL 0x0010u   /* frames of its time passed unseen (HOLD, shedding, kernel drops): its counts are low */
#define PPC_FF_TRACKED 0x0020u   /* it has a 60 s series now */
#define PPC_FF_NAMED 0x0040u     /* b has a name from a DNS answer this capture saw (INFERRED) */
#define PPC_FF_MIDSTREAM 0x0080u /* TCP: first seen without its handshake (began before the capture or unseen) */
#define PPC_FF_RETRANS 0x0100u   /* retransmissions were seen in it */
#define PPC_FF_RESET 0x0200u     /* a reset ended or hit it */

/* TCP states as seen. */
enum ppc_flow_tcp {
    PPC_FT_NONE = 0,    /* not TCP */
    PPC_FT_SYN,         /* a SYN, no answer yet */
    PPC_FT_SYNACK,      /* SYN and SYN-ACK */
    PPC_FT_OPEN,        /* the handshake completed (or data both ways, mid-stream) */
    PPC_FT_CLOSING,     /* a FIN one way */
    PPC_FT_CLOSED,      /* FIN both ways */
    PPC_FT_RESET,
    PPC_FT_COUNT
};

#define PPC_FLOW_ASK_NAME 254   /* a server name a TLS client asked for, whole */
#define PPC_FLOW_NAME 40        /* a DNS name a flow's b was given, cut */
#define PPC_FLOW_WIRE_ROWS 24u  /* rows in one `flows` page */
#define PPC_FLOW_WIRE_TALKERS 16u
#define PPC_FLOW_WIRE_SVC 16u
#define PPC_FLOW_SERIES_N 60u   /* seconds in a tracked flow's series */

/* The `flow` line: totals since START, in this order. Counters are 64-bit. */
struct ppc_flow_totals {
    uint64_t flows;       /* flows seen */
    uint64_t active;      /* in the table and not ended */
    uint64_t ended;
    uint64_t tcp;
    uint64_t udp;
    uint64_t icmp;        /* ICMP and ICMPv6 */
    uint64_t other;       /* another IP protocol */
    uint64_t own;         /* flows of this device */
    uint64_t others;      /* unicast flows between other devices */
    uint64_t group;       /* to broadcast or multicast */
    uint64_t replaced;    /* flows let go for room */
    uint64_t hosts;       /* addresses in the talkers' table now */
    uint64_t hosts_replaced;
    uint64_t services;    /* services seen */
    uint64_t bytes;       /* IP bytes on the wire counted into flows */
    uint64_t packets;
    uint64_t rate_bps;    /* the last whole second, bits a second */
    uint64_t rate_pps;
    uint64_t peak_bps;    /* the busiest second so far */
    uint64_t fragments;   /* later IP fragments: counted to their IP pair, no ports */
    uint64_t non_ip;      /* frames in no flow (ARP, LLDP ...) */
    uint64_t names;       /* addresses a DNS answer named */
    uint64_t blinded;     /* times frames passed unseen (HOLD, shedding) */
    uint64_t asked;       /* server names read from TLS clients (amendment 16); 0 when not chosen */
    uint64_t not_asked;   /* TLS connections begun without one: none said, or not seen whole */
};
#define PPC_FLOW_FIELDS 25

/* A list's question (`flows`, `talkers`). */
struct ppc_flow_query {
    uint8_t sort;         /* enum ppc_flow_sort */
    uint8_t l4;           /* 0 every protocol; 6 TCP, 17 UDP, 1 ICMP (and ICMPv6), 255 the rest */
    uint8_t scope;        /* enum ppc_flow_scope */
    uint8_t state;        /* enum ppc_flow_state_filter */
    uint8_t service;      /* enum ppc_flow_service, 0 any */
    uint8_t host_len;     /* 0 any; 4 IPv4, 16 IPv6: flows with this address at either end */
    uint8_t host[16];
    uint32_t offset;      /* the page's first row */
    uint32_t count;       /* at most PPC_FLOW_WIRE_ROWS */
};

/* The head of `flows`, `talkers`, `services` and the end lines. */
struct ppc_evt_flows_head {
    uint32_t req;
    uint32_t total;       /* rows that match, of which this page is part */
    uint32_t offset;
    uint64_t now_us;      /* the capture clock when answered */
};

struct ppc_evt_flow_row {
    uint32_t id;          /* never reused in a capture */
    uint8_t l4;           /* IP protocol number */
    uint8_t ipv6;
    uint16_t flags;       /* PPC_FF_* */
    uint8_t service;      /* enum ppc_flow_service (INFERRED) */
    uint8_t tcp;          /* enum ppc_flow_tcp */
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];
    uint16_t a_port;      /* 0 without ports */
    uint16_t b_port;
    char name[PPC_FLOW_NAME]; /* b's DNS name, "" none (INFERRED: from a DNS answer seen here) */
    uint64_t bytes_ab;
    uint64_t bytes_ba;
    uint32_t pkts_ab;
    uint32_t pkts_ba;
    uint64_t first_us;
    uint64_t last_us;
    uint32_t rate_bps;    /* the last whole second, both ways */
    uint32_t retrans;     /* retransmissions the findings marked */
    uint32_t resets;
};

/* `flow.detail`: a row and what only one flow is asked for. */
struct ppc_evt_flow_detail {
    struct ppc_evt_flow_row row;
    uint32_t first_seq;   /* evidence: its first and last packet; 0 none */
    uint32_t last_seq;
    uint32_t syn_seq;     /* TCP: the SYN, the SYN-ACK, the FIN or RST; 0 none */
    uint32_t synack_seq;
    uint32_t end_seq;
    uint32_t name_seq;    /* the DNS answer that named b; 0 none */
    uint32_t handshake_us; /* SYN to the handshake's last segment; 0 not timed */
    uint32_t peak_bps;
    uint32_t active_s;    /* seconds with a packet */
    char asked[PPC_FLOW_ASK_NAME]; /* the server name its client asked for (SEEN), "" none (protocol 21) */
    uint32_t asked_seq;   /* the packet that ended it; 0 none */
    uint8_t init_reason;  /* 0 unknown, 1 SYN seen, 2 first packet seen, 3 ephemeral port (INFERRED) */
};

/* `flow.series`: a tracked flow's last seconds, one direction a line. */
struct ppc_evt_flow_series {
    uint32_t id;
    uint8_t dir;          /* 0 a to b, 1 b to a */
    uint8_t n;            /* at most PPC_FLOW_SERIES_N; oldest first, the last the newest whole second */
    uint32_t bytes[PPC_FLOW_SERIES_N];
};

struct ppc_evt_flow_of {
    uint32_t req;
    uint32_t seq;
    uint32_t id;          /* 0: the packet is in no flow, or its flow left the table */
};

/* Talker flags. */
#define PPC_FTK_OWN 0x01u     /* this device */
#define PPC_FTK_GROUP 0x02u   /* a broadcast or multicast address */
#define PPC_FTK_NAMED 0x04u

struct ppc_evt_flow_talker {
    char ip[PPC_ADDR_TEXT];
    uint8_t flags;        /* PPC_FTK_* */
    char name[PPC_FLOW_NAME];
    uint64_t bytes_out;
    uint64_t bytes_in;
    uint32_t pkts_out;
    uint32_t pkts_in;
    uint32_t flows;
    uint32_t peers;       /* other addresses it had flows with (counted to 255) */
    uint32_t rate_bps;
    uint64_t first_us;
    uint64_t last_us;
};

struct ppc_evt_flow_svc {
    uint8_t service;      /* enum ppc_flow_service */
    uint64_t bytes;
    uint32_t packets;
    uint32_t flows;
    uint16_t permille;    /* its share of the flows' bytes */
};

/* ---- EVIDENCE OUT (protocol 13; docs/apps/packetshark/EVIDENCE.md) ---------------- */

#define PPC_EXPR_LINE 256      /* an expression's text on the wire (ppc_expr.h PPC_EXPR_TEXT) */
#define PPC_EXPORT_NAME 64     /* "export-20261215-153000-flow.pcapng" */

/* What an export holds. Part of the protocol. */
enum ppc_export_scope {
    PPC_XS_ALL = 0,     /* every packet held, as SAVE */
    PPC_XS_SHOWN,       /* the packets the view xs.id shows: the helper's own filter of it, every chip and the
                         * expression; refused ("view") when the view is another by now */
    PPC_XS_FLOW,        /* one flow's, both ways: xs.id */
    PPC_XS_DEVICE,      /* an address's or a MAC's: xs.arg */
    PPC_XS_FINDING,     /* the packets a finding rests on: xs.arg names it ("net:<kind>:<seq>", "port:<kind>:<seq>", "sig:<bit>") */
    PPC_XS_TIME,        /* an interval in ms on START's clock (the marks'): xs.from_ms, xs.to_ms */
    PPC_XS_PINNED,      /* the pinned packets, those that left the buffer too (a pin keeps its bytes) */
    PPC_XS_COUNT
};

enum ppc_export_format {
    PPC_XF_PCAPNG = 0,
    PPC_XF_PCAP,        /* classic: no comments, no statistics */
    PPC_XF_CSV,         /* one table: xs.table */
    PPC_XF_REPORT,      /* one readable HTML file */
    PPC_XF_COUNT
};

enum ppc_export_table {
    PPC_XT_FLOWS = 0,
    PPC_XT_TALKERS,
    PPC_XT_DEVICES,
    PPC_XT_FINDINGS,
    PPC_XT_PORT,        /* PORT's neighbours, bridges, routers and events */
    PPC_XT_SERVICES,    /* the service distribution (FLOW): bytes, packets, flows by the service a port is taken for */
    PPC_XT_HISTORY,     /* RECORDER: a recording's ten seconds, one row each; scope ALL, the whole recording */
    PPC_XT_EVENTS,      /* RECORDER: its events, marks and notes, one row an occurrence; the same */
    PPC_XT_COUNT
};

/* An export's question (`xcount`, `export`). */
struct ppc_export_spec {
    uint8_t scope;              /* enum ppc_export_scope */
    uint8_t format;             /* enum ppc_export_format */
    uint8_t table;              /* enum ppc_export_table (CSV) */
    uint32_t id;                /* PPC_XS_FLOW: the flow; PPC_XS_SHOWN: the view */
    uint64_t from_ms;           /* PPC_XS_TIME */
    uint64_t to_ms;
    char arg[PPC_HOST_TEXT];    /* PPC_XS_DEVICE: an address or MAC; PPC_XS_FINDING: its spec; "" none */
    char expr[PPC_EXPR_LINE];   /* no scope takes one: "" (the line's "-"), else badscope */
};

/* `vexpr.ok <view> <canonical>` / `vexpr.bad <view> <pos> <why>`. */
struct ppc_evt_vexpr {
    uint32_t view_id;
    uint8_t ok;
    uint32_t pos;               /* bad: the byte where the error is */
    char text[PPC_EXPR_LINE];   /* ok: the canonical text; bad: the reason */
};

/* `xcount`: what an export of a scope would hold, before it is made. */
struct ppc_evt_xcount {
    uint32_t req;
    uint32_t packets;           /* in the scope and held (summary or bytes) */
    uint32_t whole;             /* of them, with their stored bytes: what a pcapng holds */
    uint32_t summary_only;      /* their bytes left the buffer: not in a packet file, counted in reports */
    uint32_t expired;           /* in the scope but gone from the store: named in reports only */
    uint64_t bytes;             /* an estimate of the file's size */
};

enum ppc_export_phase { PPC_XP_RUN = 0, PPC_XP_DONE, PPC_XP_FAIL };

struct ppc_evt_export {
    uint32_t req;
    uint8_t phase;              /* enum ppc_export_phase */
    uint32_t done;              /* run: packets or rows written so far */
    uint32_t total;
    uint64_t bytes;             /* done: the file's size */
    uint32_t omitted;           /* done: packets of the scope not in the file (summary only or expired) */
    char name[PPC_EXPORT_NAME]; /* done: the file's name; fail: the code (nospace, io, empty, toolarge, state, badscope, view) */
};

/* ---- RECORDER (protocol 14; docs/apps/packetshark/RECORDER.md; ADR-016 amendment 10,
 * proposed) ------------------------------------------------------------------------
 *
 * A recording is a capture whose stored packets also go to the card as they
 * come, in a folder of its own, with a history of its whole length. Started
 * by a person at START and by nothing else, HEADERS only, never AIR, always
 * with a duration and a storage budget.
 *
 * Commands:
 *   start <iface> headers 0 <cfilter> <limit_s> rec <budget_mib> <roll|stop>
 *                         limit_s PPC_REC_LIMIT_MIN_S .. PPC_REC_LIMIT_MAX_S;
 *                         full, promisc 1, air or no limit with rec: refused
 *   hopen <name>          a new helper: the recording's journal read (and the
 *                         recording recovered when it was interrupted), then
 *                         `rec` (phase read) and `rec.info`, then `state
 *                         stopped end`: a stopped capture of no packet
 *   hwindow <name> <from_ms> <to_ms> <seq>
 *                         a new helper: as hopen, and the packets kept of
 *                         [from, to) read into the buffer as a reopened
 *                         capture is, until it is full; then `rec.window`.
 *                         seq: a packet of the session to find again, 0 none
 *                         (a recording that is refused: `error` nofile,
 *                         notours, unsafe, busy, badfile, toolarge or io)
 *   hist <req> <from_ms> <to_ms> <cols>
 *   hevents <req> <from_ms> <to_ms> <skip>
 *   hflows <req> <from_ms> <to_ms>
 *                         answered while a recording runs, after it, and
 *                         after hopen or hwindow; `error nohist` otherwise
 * Events:
 *   rec ...               struct ppc_evt_rec, in its order: once a second
 *                         while it runs, and when its phase changes
 *   rec.info ...          struct ppc_evt_rec_info
 *   rec.window ...        struct ppc_evt_rec_window
 *   hist.begin, hist.col (one a column), hist.end
 *   hist.evt (at most PPC_HIST_EVT_PAGE), hist.evts.end <req> <total>
 *   hist.flow (at most PPC_HIST_FLOW_MAX), hist.flows.end <req> <minutes>
 */

#define PPC_REC_LIMIT_MIN_S 60u
#define PPC_REC_LIMIT_MAX_S 86400u   /* 24 hours */
#define PPC_REC_BUDGET_MIN_MIB 64u
#define PPC_REC_BUDGET_MAX_MIB 4096u
/* What a recording always leaves free on the card. Provisional: the card is
 * the system's too (the root file system); the unit decides the final value. */
#define PPC_REC_RESERVE (64ull * 1024u * 1024u)

#define PPC_REC_NAME 40              /* "recording-20261216-081500-12" */
#define PPC_REC_SEG_NAME 24          /* "seg-000123.pcapng" */
#define PPC_REC_JOURNAL_FILE "journal.psj"

#define PPC_HIST_COLS 120u
#define PPC_HIST_EVT_PAGE 32u
#define PPC_HIST_FLOW_MAX 12u

/* WHEN FULL. */
enum ppc_rec_full {
    PPC_REC_STOP = 0,   /* the recording ends: its beginning is what is kept */
    PPC_REC_ROLL,       /* KEEP THE NEWEST: its own oldest packets go, never anything else */
    PPC_REC_FULLS
};

/* Why a recording ended. */
enum ppc_rec_end {
    PPC_REC_END_NONE = 0,     /* it runs, or nothing is known */
    PPC_REC_END_USER,         /* STOP */
    PPC_REC_END_LIMIT,        /* its duration */
    PPC_REC_END_BUDGET,       /* its storage, WHEN FULL: STOP */
    PPC_REC_END_NOSPACE,      /* the card's reserve was reached and nothing of its own could go */
    PPC_REC_END_IO,           /* the card could not be written */
    PPC_REC_END_LINK,         /* the link went */
    PPC_REC_END_LEFT,         /* PacketShark was left, or the shell went */
    PPC_REC_END_HELPER,       /* the capture helper ended without a word; the writer closed what it had */
    PPC_REC_END_SOURCE,       /* the source failed, or a replay ended */
    PPC_REC_END_INTERRUPTED,  /* no end was written: a power cut or a kill (recovery says so) */
    PPC_REC_ENDS
};

enum ppc_rec_phase {
    PPC_RECP_ON = 0,          /* it runs */
    PPC_RECP_ENDING,          /* it ended; the last file is being closed */
    PPC_RECP_DONE,            /* every file is whole, synced and named */
    PPC_RECP_FAILED,          /* it ended and something could not be written: what was synced stands */
    PPC_RECP_READ,            /* a recording opened (hopen, hwindow) */
    PPC_RECP_COUNT
};

/* What is left of a moment of a recording (RECORDER.md §5). */
enum ppc_hist_state {
    PPC_HS_NOT_RECORDED = 0,  /* nothing was watched then */
    PPC_HS_SUMMARY,           /* counted; its packets are not on the card (removed, or never written) */
    PPC_HS_PARTLY,            /* some of its packets are */
    PPC_HS_KEPT,              /* its packets are on the card */
    PPC_HS_COUNT
};

struct ppc_evt_rec {
    uint8_t phase;            /* enum ppc_rec_phase */
    uint8_t roll;             /* enum ppc_rec_full */
    uint8_t why;              /* enum ppc_rec_end */
    char name[PPC_REC_NAME];
    uint32_t elapsed_ms;
    uint32_t limit_s;
    uint64_t budget;          /* bytes */
    uint64_t bytes_kept;      /* on the card now, the journal included */
    uint64_t bytes_written;   /* ever, what was removed since included */
    uint64_t free_bytes;      /* of the card, for PacketShark; 0 not known */
    uint32_t segs;            /* files kept */
    uint32_t segs_gone;
    uint32_t segs_protected;  /* kept for a mark */
    uint64_t packets_kept;
    uint64_t packets_written;
    uint64_t packets_unwritten; /* stored in memory, not written: the card was behind */
    uint32_t kept_from_ms;    /* the oldest packet kept, marks' apart; UINT32_MAX none */
    uint32_t behind;          /* per mille of the queue to the writer in use */
};

struct ppc_evt_rec_info {
    uint64_t start_wall_s;    /* 0: the clock was not set */
    uint32_t dur_ms;
    char iface[PPC_IFACE_MAX];
    uint8_t cfilter;
    uint8_t live;
    uint8_t wireless;
    uint8_t recovered;        /* it was interrupted, and closed when it was opened (now or before) */
    uint8_t losses_known;
    uint64_t seen;
    uint64_t lost;            /* the drops it could count */
    uint64_t shed;
    uint64_t held;
    uint32_t marks;
    uint32_t events;
    uint32_t events_lost;
    uint32_t salvaged_packets; /* recovered: in the file that was open */
    uint32_t cut_bytes;       /* recovered: torn bytes cut */
    uint32_t missing;         /* files the journal names that are not there */
};

struct ppc_evt_rec_window {
    uint32_t from_ms;         /* what was read, which may end before what was asked */
    uint32_t to_ms;
    uint32_t packets;
    uint32_t files;
    uint32_t seq;             /* the packet asked for, by its number in this buffer; 0 not kept, or none asked */
    uint8_t cut;              /* the buffer was full before `to` */
    uint8_t state;            /* enum ppc_hist_state of the stretch */
};

struct ppc_evt_hist_head {
    uint32_t req;
    uint32_t from_ms;         /* as answered: whole buckets */
    uint32_t to_ms;
    uint32_t cols;
    uint32_t dur_ms;          /* the recording's length so far */
    uint32_t bucket_ms;
};

struct ppc_evt_hist_col {
    uint32_t req;
    uint32_t i;
    uint32_t frames;
    uint64_t bytes;
    uint64_t cls_bytes[PPC_CLASS_COUNT];
    uint32_t peak_bps;        /* bits a second of its busiest second */
    uint32_t lost;            /* kernel and interface drops, frames only counted or held */
    uint32_t unwritten;
    uint32_t findings;
    uint32_t events;          /* events and marks in it */
    uint8_t marks;            /* of them, marks (255 at most) */
    uint8_t warns;            /* of them, warnings (255 at most) */
    uint8_t state;            /* enum ppc_hist_state */
    uint8_t flags;            /* PPC_RJB_* (ppc_rjournal.h) of its buckets together, and PPC_HCF_REPEAT */
};
/* A column narrower than a bucket that no bucket starts in: its figures are
 * the bucket's it lies in, drawn again and never added up. Its events, marks
 * and warns are its own. */
#define PPC_HCF_REPEAT 0x80u

enum ppc_hist_what { PPC_HW_EVENT = 0, PPC_HW_MARK, PPC_HW_NOTE, PPC_HW_COUNT };

struct ppc_evt_hist_evt {
    uint32_t req;
    uint32_t i;               /* its place among the stretch's, from 0 */
    uint8_t what;             /* enum ppc_hist_what */
    uint8_t src;              /* EVENT: 1 NETWORK, 2 PORT */
    uint8_t kind;             /* EVENT: enum ppc_net_kind or ppc_port_kind; NOTE: enum ppc_rj_note */
    uint8_t sev;              /* enum ppc_net_sev */
    uint8_t state;            /* enum ppc_hist_state of its moment: can its packets be opened */
    uint32_t id;              /* EVENT: the same event seen again has the same; MARK: the mark's */
    uint32_t t_ms;
    uint32_t first_ms;
    uint32_t count;
    uint32_t seq;             /* the packet, by its number in the session; 0 none */
    uint32_t seq2;
    int64_t value;            /* NOTE */
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];
    char mac[18];
    char mac2[18];
};

struct ppc_evt_hist_flow {
    uint32_t req;
    uint32_t id;              /* FLOW's id in the session */
    uint8_t l4;
    uint8_t ipv6;
    uint8_t service;          /* enum ppc_flow_service (INFERRED) */
    uint16_t a_port;
    uint16_t b_port;
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];
    uint64_t bytes_ab;        /* in the minutes it was among the busiest */
    uint64_t bytes_ba;
    uint32_t packets;
    uint32_t minutes;
};

/* ---- REFERENCE (protocol 17; ADR-016 amendment 14, ppc_ref.h) ------------------ *
 *
 *   ref.look <place>     -> ref.item: whether it can be read, from when, how
 *                           long, and the same gateway as this capture's
 *   ref.save <place>     -> ref.saved: a stopped or reopened capture kept as
 *                           that place's, in place of one that was there
 *   ref.compare <place>  -> ref.begin, a ref.row for each row, a ref.name for
 *                           each server, gateway and device named, ref.end
 *
 * A place is what a person calls it, as a part of the file's name:
 * letters, digits, '-', '.' and '_' (a space on the screen), and the letters
 * of Latin-1 in UTF-8. */
#define PPC_MAC_TEXT 18
#define PPC_REF_PLACE 33u /* 32 bytes */
#define PPC_REF_NAME (PPC_REF_PLACE + 16u)
#define PPC_REF_NAMED 8u  /* devices named, new and not seen each */
#define PPC_REF_FILES 16u /* places, at most */

enum ppc_ref_row { PPC_RFR_DNS_TIME = 0, PPC_RFR_DNS_ANSWERED, PPC_RFR_DNS_FAILED, PPC_RFR_DHCP, PPC_RFR_GATEWAY, PPC_RFR_DEVICES, PPC_RFR_COUNT };
enum ppc_ref_verdict { PPC_RFV_SAME = 0, PPC_RFV_DIFFERS, PPC_RFV_CANT_TELL, PPC_RFV_COUNT };
enum ppc_ref_why {
    PPC_RFW_NONE = 0,
    PPC_RFW_FEW,          /* too little in one of them for the test */
    PPC_RFW_LINK,         /* one was wired, the other Wi-Fi */
    PPC_RFW_FILTER,       /* another capture filter */
    PPC_RFW_NOT_ANALYSED, /* the protocol was kept out, or not analysed */
    PPC_RFW_LOSS,         /* frames lost, or losses not known, could explain it */
    PPC_RFW_UNSEEN,       /* the answers never seen could explain it */
    PPC_RFW_SMALL,        /* SAME: a difference, below what matters */
    PPC_RFW_NOT_SEEN,     /* no DHCP exchange, or no gateway learned, in one of them */
    PPC_RFW_NOT_ASKED,    /* nobody asked every DHCP server this time */
    PPC_RFW_NO_MAC,       /* the gateway's address is the same, its MAC not seen in both */
    PPC_RFW_SHORT,        /* this capture is less than half as long: what is missing may not have spoken */
    PPC_RFW_COUNT
};

struct ppc_ref_cmp {
    uint8_t row;       /* enum ppc_ref_row */
    uint8_t verdict;   /* enum ppc_ref_verdict */
    uint8_t reason;    /* enum ppc_ref_why */
    uint8_t partly;    /* devices: the reference does not keep all it saw */
    uint32_t n[2];     /* then, now: answers timed, questions, answers, servers, -, devices */
    uint32_t v[2];     /* then, now: median us, answered, failed. DHCP and devices: new, and not seen now */
    uint32_t random[2];/* devices: with an address that may change by itself */
};

struct ppc_ref_named {
    uint8_t row;       /* DHCP, GATEWAY or DEVICES */
    uint8_t now;       /* 1: this capture's (new), 0: the reference's (not seen now) */
    char ip[16];
    char mac[PPC_MAC_TEXT];
};

struct ppc_evt_ref {
    char place[PPC_REF_PLACE];
    char code[16];     /* ref.item, ref.saved: "ok", or why not */
    uint8_t same;      /* ref.item: the same gateway */
    uint64_t at_s;
    uint32_t dur_s;    /* the reference's */
    uint32_t now_s;    /* ref.begin: this capture's */
};

int ppc_ref_place_ok(const char *place);
/* "reference-<place>.json", and back. 0, or -1. */
int ppc_ref_name_of(const char *place, char *out, size_t n);
int ppc_ref_place_of(const char *name, char *out, size_t n);

/* An answer time's bin: eight an octave from 64 us, the last from 15.7 s;
 * and the middle of one. */
#define PPC_RTT_BINS 144u
unsigned ppc_rtt_bin(uint32_t us);
uint32_t ppc_rtt_bin_us(unsigned bin);

struct ppc_cmd {
    enum ppc_cmd_kind kind;
    char place[PPC_REF_PLACE]; /* ref.* */
    /* live: the pipe's name, and the connection it is read over ("" when none is known) */
    char token[PPC_LIVE_TOKEN];
    char live_client[PPC_ADDR_TEXT];
    char live_server[PPC_ADDR_TEXT];
    uint16_t live_cport;
    uint16_t live_sport;
    char iface[PPC_IFACE_MAX];
    char name[48];     /* reopen (R5): the saved capture's name */
    uint8_t keep;      /* enum ppc_keep */
    uint8_t promisc;
    uint8_t cfilter;   /* enum ppc_cfilter */
    uint32_t limit_s;  /* 0: no limit */
    uint8_t on;        /* hold */
    uint32_t req;
    uint8_t tail;      /* window anchored at the newest packet */
    uint32_t seq;      /* window anchored at this packet; inspect, pin: the packet */
    uint32_t before;
    uint32_t after;
    uint8_t anchor;    /* enum ppc_anchor (tail and seq say it too) */
    uint64_t at;       /* the rank or the microseconds of those anchors */
    /* view */
    uint32_t view_id;
    uint8_t sort;      /* enum ppc_sort (ppc_view.h) */
    uint8_t classes;
    char host[PPC_HOST_TEXT]; /* "" for any */
    uint16_t port;
    uint8_t pinned;
    uint8_t signals;   /* PPC_SIG_* bits, 0 for any packet */
    uint8_t diag;      /* enum ppc_diag_code, 0 for any packet (M11.1) */
    uint32_t view_flow; /* protocol 12: a flow's id, 0 for any packet: its packets, both ways */
    /* flows (protocol 12) */
    uint32_t flow_id;
    struct ppc_flow_query flowq;
    /* evidence out (protocol 13) */
    char expr[PPC_EXPR_LINE];   /* vexpr: the expression, the line's last field (may hold spaces) */
    struct ppc_export_spec xs;  /* xcount, export */
    uint8_t save_format;        /* save [pcapng|pcap]: enum ppc_export_format, PPC_XF_PCAPNG when not given */
    /* recorder (protocol 14) */
    uint8_t rec;                /* start ... rec: record it */
    uint8_t rec_roll;           /* enum ppc_rec_full */
    uint32_t rec_budget_mib;
    char rec_name[PPC_REC_NAME]; /* hopen, hwindow */
    uint32_t h_from;            /* ms on the session's clock */
    uint32_t h_to;
    uint32_t h_n;               /* hist: columns */
    uint32_t h_skip;            /* hevents */
    /* inspect */
    int8_t step;
    /* marks */
    uint32_t buckets;
    /* evid (N1.0), intel (N1.2) */
    uint32_t mark_id;  /* 0: the newest mark */
    uint8_t pair;      /* intel: 1 after against before, 0 before against its reference */
    /* start ... air <plan> (protocol 8) */
    uint8_t air;
    struct ppc_air_plan plan;
};

/* An interface name as the kernel allows it: 1..15 characters, no slash,
 * no space, not "." or "..". */
int ppc_iface_ok(const char *name);

enum ppc_cmd_kind ppc_cmd_parse(const char *line, struct ppc_cmd *c);

/* Command lines for the shell, without the newline. Each returns the length,
 * or -1 when an argument cannot be sent or the buffer is too small. */
int ppc_cmd_format_start(char *buf, size_t n, const char *iface, enum ppc_keep keep, int promisc,
                         enum ppc_cfilter cf, uint32_t limit_s);
/* Before `start`: read the server names TLS clients ask for (amendment 16). */
int ppc_cmd_format_names(char *buf, size_t n);
int ppc_cmd_format_hold(char *buf, size_t n, int on);
int ppc_cmd_format_window(char *buf, size_t n, uint32_t req, uint32_t seq, uint32_t before,
                          uint32_t after);
int ppc_cmd_format_window_at(char *buf, size_t n, uint32_t req, enum ppc_anchor anchor, uint64_t at,
                             uint32_t before, uint32_t after);
/* sort: 0 time, 1 newest, 2 len (enum ppc_sort). host NULL or "" for any. */
int ppc_cmd_format_view(char *buf, size_t n, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                        uint16_t port, int pinned);
/* The same with the findings to show (PPC_SIG_* bits, 0: any packet). */
int ppc_cmd_format_view_signals(char *buf, size_t n, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                                uint16_t port, int pinned, unsigned signals);
/* The same with a diagnosis to show (enum ppc_diag_code, 0: any packet; M11.1). */
int ppc_cmd_format_view_diag(char *buf, size_t n, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                             uint16_t port, int pinned, unsigned signals, unsigned diag);
int ppc_cmd_format_inspect(char *buf, size_t n, uint32_t req, uint32_t seq, int step);
int ppc_cmd_format_marks(char *buf, size_t n, uint32_t req, uint32_t buckets);
int ppc_cmd_format_pin(char *buf, size_t n, uint32_t seq, int on);
int ppc_cmd_format_net(char *buf, size_t n, uint32_t req);
int ppc_cmd_format_mark(char *buf, size_t n);
int ppc_cmd_format_evid(char *buf, size_t n, uint32_t req, uint32_t id);
int ppc_cmd_format_intel(char *buf, size_t n, uint32_t req, uint32_t id, unsigned pair);
/* An AIR start (protocol 8): HEADERS or FULL, never promiscuous, no filter. */
int ppc_cmd_format_start_air(char *buf, size_t n, const char *iface, enum ppc_keep keep, uint32_t limit_s,
                             const struct ppc_air_plan *plan);
int ppc_cmd_format_air(char *buf, size_t n, uint32_t req);

/* ---- events ---------------------------------------------------------------------- */

enum ppc_evt_kind {
    PPC_EVT_NONE = 0, /* a word this app does not know */
    PPC_EVT_BAD,      /* a known word that did not parse */
    PPC_EVT_HELLO,
    PPC_EVT_STATE,
    PPC_EVT_STATS,
    PPC_EVT_BIN,
    PPC_EVT_ROWS_BEGIN,
    PPC_EVT_ROW,
    PPC_EVT_ROWS_END,
    PPC_EVT_ERROR,
    PPC_EVT_NOTE,
    PPC_EVT_LIVE,
    PPC_EVT_REF_ITEM, /* protocol 17 */
    PPC_EVT_REF_SAVED,
    PPC_EVT_REF_BEGIN,
    PPC_EVT_REF_ROW,
    PPC_EVT_REF_NAME,
    PPC_EVT_REF_END,
    PPC_EVT_BYE,
    PPC_EVT_PKT_BEGIN,
    PPC_EVT_PKT_ENDS,
    PPC_EVT_LAYER,
    PPC_EVT_FIELD,
    PPC_EVT_HEX,
    PPC_EVT_PKT_END,
    PPC_EVT_PINNED,
    PPC_EVT_FINDING,
    PPC_EVT_MARKS,
    PPC_EVT_SAVED,
    PPC_EVT_DIAG,   /* M11.1 */
    PPC_EVT_DETAIL, /* M11.1: u.finding carries it */
    PPC_EVT_NET,       /* M12.1: the totals */
    PPC_EVT_NET_BEGIN, /* u.net_req */
    PPC_EVT_NET_HOST,
    PPC_EVT_NET_SRV,
    PPC_EVT_NET_LEASE,
    PPC_EVT_NET_EVT,
    PPC_EVT_NET_END,   /* u.net_req */
    PPC_EVT_MARK,      /* N1.0: a mark was set */
    PPC_EVT_EV_BEGIN,  /* u.ev_head */
    PPC_EVT_EV_WIN,
    PPC_EVT_EV_OBS,
    PPC_EVT_EV_END,    /* u.ev_req */
    PPC_EVT_IN_BEGIN,  /* N1.2: u.in_head */
    PPC_EVT_IN_VIS,    /* u.in_vis */
    PPC_EVT_IN_CMP,    /* u.in_cmp */
    PPC_EVT_IN_END,    /* u.ev_req */
    PPC_EVT_MEDIUM,    /* protocol 8: u.medium */
    PPC_EVT_AIR,       /* u.air */
    PPC_EVT_AIR_BEGIN, /* u.air_head */
    PPC_EVT_AIR_BSS,
    PPC_EVT_AIR_STA,
    PPC_EVT_AIR_CH,
    PPC_EVT_AIR_FACT,
    PPC_EVT_AIR_END,   /* u.air_head (req only) */
    PPC_EVT_RECORD,    /* protocol 9: u.saved (phase PPC_SAVE_DONE or PPC_SAVE_FAIL, bytes, name) */
    PPC_EVT_REOPENED,  /* protocol 10: u.reopened */
    PPC_EVT_PORT,      /* protocol 11 (PORT): u.port, the totals */
    PPC_EVT_PORT_ID,   /* u.port_id */
    PPC_EVT_PORT_BEGIN,/* u.port_head */
    PPC_EVT_PORT_NBR,  /* u.port_nbr */
    PPC_EVT_PORT_STP,  /* u.port_stp */
    PPC_EVT_PORT_DOT1X,/* u.port_dot1x */
    PPC_EVT_PORT_VLAN, /* u.port_vlan */
    PPC_EVT_PORT_RTR,  /* u.port_rtr */
    PPC_EVT_PORT_PFX,  /* u.port_pfx */
    PPC_EVT_PORT_D6,   /* u.port_d6 */
    PPC_EVT_PORT_EVT,  /* u.port_evt */
    PPC_EVT_PORT_END,  /* u.port_head (req only) */
    PPC_EVT_FLOW_TOTALS, /* protocol 12 (FLOW): u.flow_totals */
    PPC_EVT_FLOWS_BEGIN, /* u.flows_head */
    PPC_EVT_FLOWS_ROW,   /* u.flow_row */
    PPC_EVT_FLOWS_END,   /* u.flows_head (req only) */
    PPC_EVT_FLOW_DETAIL, /* u.flow_detail */
    PPC_EVT_FLOW_SERIES, /* u.flow_series */
    PPC_EVT_FLOW_END,    /* u.flows_head (req only) */
    PPC_EVT_FLOW_OF,     /* u.flow_of */
    PPC_EVT_TALK_BEGIN,  /* u.flows_head (req, total) */
    PPC_EVT_TALK_ROW,    /* u.flow_talker */
    PPC_EVT_TALK_END,    /* u.flows_head (req only) */
    PPC_EVT_SVC_BEGIN,   /* u.flows_head (req, total) */
    PPC_EVT_SVC_ROW,     /* u.flow_svc */
    PPC_EVT_SVC_END,     /* u.flows_head (req only) */
    PPC_EVT_REC,         /* protocol 14 (RECORDER): u.rec */
    PPC_EVT_REC_INFO,    /* u.rec_info */
    PPC_EVT_REC_WINDOW,  /* u.rec_window */
    PPC_EVT_HIST_BEGIN,  /* u.hist_head */
    PPC_EVT_HIST_COL,    /* u.hist_col */
    PPC_EVT_HIST_END,    /* u.hist_head (req only) */
    PPC_EVT_HIST_EVT,    /* u.hist_evt */
    PPC_EVT_HIST_EVTS_END, /* u.hist_total */
    PPC_EVT_HIST_FLOW,   /* u.hist_flow */
    PPC_EVT_HIST_FLOWS_END, /* u.hist_total */
    PPC_EVT_VEXPR,       /* protocol 13: u.vexpr */
    PPC_EVT_XCOUNT,      /* u.xcount */
    PPC_EVT_EXPORT,      /* u.export */
};

#define PPC_FIELD_NAME 24
#define PPC_FIELD_TEXT 112
#define PPC_FILTER_TEXT 56
#define PPC_HEX_TEXT 32
#define PPC_ASCII_TEXT 12
#define PPC_MARK_BUCKETS 64u
#define PPC_SAVE_NAME 48

/* A saved capture reopened (protocol 10, R5): which file, what became of its
 * session record, and the record's figures when it was taken (all 0 and
 * unknown otherwise). Sent once the file has been read to its end. */
#define PPC_REOPEN_KEEP_UNKNOWN 0xffu
struct ppc_evt_reopened {
    char name[PPC_SAVE_NAME];   /* "capture-X.pcapng" or "capture-X.pcap" */
    uint8_t rec;                /* enum ppc_rr (ppc_reread.h) */
    uint8_t version;            /* the record's schema_version, 0 when none */
    uint8_t keep;               /* enum ppc_keep, or PPC_REOPEN_KEEP_UNKNOWN */
    uint8_t air;                /* the record says AIR */
    uint8_t losses_known;
    uint8_t stopped_by;         /* enum ppc_reason */
    uint64_t frames_lost;
    uint64_t counted_only;
    uint64_t held;
    uint64_t records_expired;
    uint64_t bytes_expired;
    uint32_t marks;
    uint64_t duration_ms;
    char started_utc[24];       /* "2026-12-01T10:00:00Z" or "" */
    char iface[PPC_IFACE_MAX];  /* a plain name or "" */
};

/* SAVE's phases (the `saved` line). */
enum ppc_save_phase { PPC_SAVE_RUN = 0, PPC_SAVE_DONE, PPC_SAVE_FAIL };

struct ppc_counters {
    uint64_t elapsed_ms;
    uint64_t seen;
    uint64_t stored;
    uint64_t held;
    uint64_t kdrop;
    uint64_t ifdrop;
    uint64_t shed;
    uint64_t bytes;
    uint64_t pps;
    uint64_t bps;
    uint32_t first_seq;
    uint32_t last_seq;
    uint32_t match;
    uint32_t fill_permille;
    uint64_t ui_skipped;
    uint64_t cls[PPC_CLASS_COUNT];
    uint32_t sig[PPC_SIGNAL_COUNT];
};

/* The DNS and TCP diagnosis (M11.1, docs/apps/PACKETSHARK.md §4b): running
 * totals since START, and what the connection table holds now. The `diag`
 * line carries them in this order, which leaves the struct no padding. */
struct ppc_diag {
    /* DNS transactions (port 53, UDP and TCP) */
    uint32_t dns_queries;      /* distinct queries */
    uint32_t dns_retries;      /* copies of a query sent again */
    uint32_t dns_answered;     /* answered within PPC_DNS_WAIT_NS */
    uint32_t dns_late;         /* answered after they were called unanswered */
    uint32_t dns_noreply;      /* no answer seen within PPC_DNS_WAIT_NS */
    uint32_t dns_waiting;      /* asked, the wait not over */
    uint32_t dns_orphan;       /* answers whose query this capture did not see */
    uint32_t dns_unjudged;     /* queries forgotten unjudged (frames passed unseen, table full) */
    /* response codes of DNS and LLMNR answers */
    uint32_t dns_nxdomain;
    uint32_t dns_servfail;
    uint32_t dns_refused;
    uint32_t dns_other;        /* any other code but NOERROR */
    /* response time, from the latest copy of the query; over answered + late */
    uint64_t dns_rtt_sum_us;
    uint32_t dns_rtt_max_us;
    uint32_t dns_rtt_max_seq;  /* the slowest answer's packet */
    /* TCP connections */
    uint32_t tcp_attempts;     /* SYNs that began a connection */
    uint32_t tcp_connected;    /* handshakes completed */
    uint32_t tcp_timed;        /* of those, timed from their first SYN */
    uint32_t tcp_hs_max_us;
    uint64_t tcp_hs_sum_us;    /* first SYN to the segment that completed it */
    uint32_t tcp_hs_max_seq;   /* the slowest handshake's completing packet */
    uint32_t tcp_refused;      /* resets answering a SYN */
    uint32_t tcp_aborted;      /* resets of connections open or opening */
    uint32_t tcp_rst_closed;   /* resets after a FIN or an earlier reset */
    uint32_t tcp_rst_unseen;   /* resets of connections never seen */
    uint32_t tcp_segments;     /* segments that carry sequence space, SYNs aside */
    uint32_t tcp_retrans;      /* sent again, the original seen here */
    uint32_t tcp_retrans_acked;/* sent again after the receiver had acknowledged it */
    uint32_t tcp_retrans_unseen;/* filled a gap later than a round trip */
    uint32_t tcp_syn_again;    /* a SYN or SYN-ACK sent again */
    uint32_t tcp_ooo;          /* filled a gap within a round trip: reordering */
    uint32_t tcp_midstream;    /* connections first seen without their handshake */
    uint32_t tcp_flows;        /* connections in the table now */
    uint32_t tcp_oneway;       /* of those, seen in one direction only (three segments or more) */
    uint32_t tcp_replaced;     /* entries replaced for lack of room */
    uint32_t blinded;          /* times frames passed unjudged (HOLD, shedding) */
    /* MIRROR (protocol 15; ADR-016 amendment 12): 0 in any other capture */
    uint32_t tcp_ack_unseen;   /* times one end acknowledged bytes of the other's that never came by */
    uint32_t copies;           /* packets the mirror gave twice: the second ones, not judged */
    /* DNS over TCP: messages read inside connections (counted above too), and
     * the connections that could not be followed whole */
    uint32_t dns_tcp;
    uint32_t dns_tcp_lost;
};
#define PPC_DIAG_FIELDS 40

/* ---- the network intelligence (M12.1, docs/apps/PACKETSHARK.md §4c) ----------- */

/* What a device was seen to be (net.host's flags). */
#define PPC_NH_IP 0x01u      /* its IPv4 address is known, from ARP or a DHCP ACK */
#define PPC_NH_SELF 0x02u    /* this device: it sent the frames the capture calls outgoing */
#define PPC_NH_ROUTER 0x04u  /* a DHCP server named its address as the router */
#define PPC_NH_DHCP 0x08u    /* it answered as a DHCP server */
#define PPC_NH_ALL 0x0fu

/* An event's kind. The comment says what its addresses are; the app's words
 * for each are in apps/packetshark/psk_net.c. Part of the protocol. */
enum ppc_net_kind {
    PPC_NK_NONE = 0,
    PPC_NK_DHCP_SERVERS,     /* a second DHCP server answered: ip it, mac its frame's source, ip2 the first */
    PPC_NK_DHCP_NAK,         /* a server refused a request: ip the server, mac the client */
    PPC_NK_DHCP_DECLINE,     /* a client declined its address as in use: ip it, mac the client, ip2 the server */
    PPC_NK_DHCP_NO_OFFER,    /* a DISCOVER no OFFER was seen to: mac the client */
    PPC_NK_DHCP_NO_ACK,      /* a REQUEST no ACK or NAK was seen to: mac the client, ip asked for, ip2 the server */
    PPC_NK_DHCP_SHORT_LEASE, /* a lease under PPC_NET_SHORT_LEASE_S: ip the server, mac the client, ip2 the address */
    PPC_NK_ARP_CONFLICT,     /* an address claimed during a probe for it: ip, mac the claimant, mac2 the prober */
    PPC_NK_ARP_DUPLICATE,    /* two MACs claim one address in turn: ip, mac, mac2 */
    PPC_NK_ARP_MOVED,        /* an address changed MAC: ip, mac the new, mac2 the old */
    PPC_NK_ARP_ROUTER_MOVED, /* the same, of the router a DHCP server named */
    PPC_NK_ARP_NO_REPLY,     /* this device's ARP requests unanswered: ip asked for */
    PPC_NK_ARP_SWEEP,        /* a station asking for many addresses: mac, ip its own */
    PPC_NK_ARP_SENDER,       /* an ARP sender MAC that is not the frame's source: ip, mac the frame's, mac2 ARP's */
    PPC_NK_COUNT
};

enum ppc_net_sev { PPC_NS_NOTE = 0, PPC_NS_WARN };

/* The totals since START. The `net` line carries them in this order. */
struct ppc_net_totals {
    uint32_t hosts;          /* devices in the table now */
    uint32_t hosts_replaced; /* devices forgotten for lack of room */
    /* ARP */
    uint32_t arp_requests;
    uint32_t arp_replies;
    uint32_t arp_gratuitous; /* of those, sender and target address the same */
    uint32_t arp_probes;     /* requests with no sender address (RFC 5227) */
    uint32_t arp_other;      /* any other opcode */
    uint32_t arp_binds;      /* addresses a MAC has claimed */
    uint32_t arp_moved;      /* times an address changed MAC */
    uint32_t arp_flips;      /* times two MACs claimed one address in turn */
    uint32_t arp_conflicts;  /* claims during a probe */
    uint32_t arp_noreply;    /* this device's requests left unanswered */
    /* DHCP messages */
    uint32_t dhcp_discover;
    uint32_t dhcp_offer;
    uint32_t dhcp_request;
    uint32_t dhcp_ack;
    uint32_t dhcp_nak;
    uint32_t dhcp_decline;
    uint32_t dhcp_release;
    uint32_t dhcp_inform;
    /* DHCP transactions */
    uint32_t dhcp_tx;        /* transactions seen (transaction id and client MAC) */
    uint32_t dhcp_complete;  /* of those, acknowledged */
    uint32_t dhcp_no_offer;  /* a DISCOVER whose OFFER would have been seen here, and was not */
    uint32_t dhcp_no_ack;    /* the same of a REQUEST */
    uint32_t dhcp_unseen;    /* requests not judged: their answer is unicast to another device */
    uint32_t dhcp_unjudged;  /* requests forgotten unjudged (frames passed unseen, table full) */
    uint32_t dhcp_late;      /* answered after they were called unanswered */
    uint32_t dhcp_waiting;   /* requests whose wait is not over */
    uint32_t dhcp_servers;   /* servers seen answering */
    /* events */
    uint32_t events_warn;    /* in the ring now, by severity */
    uint32_t events_note;
    uint32_t events_lost;    /* events that left the ring for newer ones */
    uint32_t blinded;        /* times frames passed unjudged (HOLD, shedding) */
};
#define PPC_NET_FIELDS 33

#define PPC_NET_NAME 20      /* a DHCP host name, cut to fit */
#define PPC_IP_TEXT 16
#define PPC_NET_WIRE_HOSTS 8u
#define PPC_NET_WIRE_SERVERS 4u
#define PPC_NET_WIRE_LEASES 6u
#define PPC_NET_WIRE_EVENTS 12u

struct ppc_evt_net_host {
    char mac[PPC_MAC_TEXT];
    char ip[PPC_IP_TEXT];    /* "" when not known */
    char ll6[PPC_ADDR_TEXT]; /* its IPv6 link-local address, and the other it used last, by neighbour discovery; "" (protocol 19) */
    char ip6[PPC_ADDR_TEXT];
    uint8_t flags;           /* PPC_NH_* */
    uint32_t pkts;
    uint64_t bytes;
    char name[PPC_NET_NAME];
};

struct ppc_evt_net_srv {
    char ip[PPC_IP_TEXT];
    char mac[PPC_MAC_TEXT];
    uint8_t relayed;
    uint32_t offers;
    uint32_t acks;
    uint32_t naks;
    uint32_t seq;
    uint32_t lease_s;
    char router[PPC_IP_TEXT];
    char dns[PPC_IP_TEXT];
    char mask[PPC_IP_TEXT];
};

struct ppc_evt_net_lease {
    char ip[PPC_IP_TEXT];
    char mac[PPC_MAC_TEXT];
    char server[PPC_IP_TEXT];
    uint32_t lease_s;
    uint64_t rel_us;
    uint32_t seq;
    char name[PPC_NET_NAME];
};

struct ppc_evt_net_event {
    uint8_t kind;            /* enum ppc_net_kind */
    uint8_t sev;             /* enum ppc_net_sev */
    uint32_t count;
    uint32_t seq;
    uint64_t first_us;
    uint64_t last_us;
    char ip[PPC_IP_TEXT];
    char mac[PPC_MAC_TEXT];
    char ip2[PPC_IP_TEXT];
    char mac2[PPC_MAC_TEXT];
};

/* ---- marks and their evidence (N1.0, docs/apps/PACKETSHARK.md §4d) ---------------- */

/* What a packet stated: an observation's kind. Part of the protocol (the
 * `ev.obs` line carries one, the `ev.win` line a count for each after the
 * first, in this order). */
enum ppc_ev_kind {
    PPC_EV_NONE = 0,
    PPC_EV_DHCP_DISCOVER,
    PPC_EV_DHCP_OFFER,
    PPC_EV_DHCP_REQUEST,
    PPC_EV_DHCP_ACK,
    PPC_EV_DHCP_NAK,
    PPC_EV_DHCP_DECLINE,
    PPC_EV_DHCP_RELEASE,
    PPC_EV_DHCP_INFORM,
    PPC_EV_ARP_REQUEST,
    PPC_EV_ARP_REPLY,
    PPC_EV_ARP_PROBE,    /* a request with no sender address (RFC 5227) */
    PPC_EV_ARP_ANNOUNCE, /* sender and target address the same */
    PPC_EV_ARP_CHANGED,  /* an address answered for by another MAC than before */
    PPC_EV_ARP_TWO_MACS, /* two MACs claimed one address in turn; a claim answering a probe is not one (audit M14) */
    PPC_EV_DNS_QUERY,
    PPC_EV_DNS_RETRY,    /* the same query sent again */
    PPC_EV_DNS_ANSWER,
    PPC_EV_DNS_FAILURE,  /* an answer with a response code other than NOERROR */
    /* AIR (protocol 8; ADR-016 amendment 4, rule 29): what 802.11 frames
     * stated. mac is the station's pseudonym (the BSSID for AIR_BSS_NEW),
     * ip and ip2 none; a is the frequency << 16 | (uint8_t)rssi << 8 | the
     * subtype; b is the reason or status code */
    PPC_EV_AIR_BSS_NEW,  /* an access point heard for the first time */
    PPC_EV_AIR_STA_NEW,  /* a station heard for the first time */
    PPC_EV_AIR_JOIN,     /* authentication or (re)association, either way */
    PPC_EV_AIR_LEAVE,    /* deauthentication or disassociation */
    PPC_EV_AIR_FACT,     /* an access point's fact (protocol 22): mac is its BSSID, b enum ppc_air_fact_kind */
    PPC_EV_KINDS
};

/* An observation's flags. */
#define PPC_EVF_OWN 0x01u        /* this device sent it, or it was addressed to this device */
#define PPC_EVF_BCAST 0x02u      /* broadcast or multicast: every port of the segment sees it */
#define PPC_EVF_REPLY_HERE 0x04u /* a request whose reply would pass this interface */
#define PPC_EVF_PLAIN 0x08u      /* routine: another station's ordinary ARP request or reply */
#define PPC_EVF_UNPAIRED 0x10u   /* a DNS answer with no matching query to time it by: never
                                  * seen, or no longer remembered (PPC_DNS_KEEP_NS, PPC_DNS_QUERIES) */
#define PPC_EVF_V6 0x20u         /* over IPv6: the addresses are not carried */
#define PPC_EVF_ALL 0x3fu

/* A window's flags. */
#define PPC_EVW_CUT_START 0x01u /* the capture started inside the window */
#define PPC_EVW_CUT_STOP 0x02u  /* the capture stopped inside it */
#define PPC_EVW_OPEN 0x04u      /* the window is still filling */
#define PPC_EVW_HISTORY 0x08u   /* observations had left the history: the counts are of what remained */
#define PPC_EVW_LOSSES_DROPPED 0x10u /* the record of spells without a counter reading did not keep them all */
#define PPC_EVW_ALL 0x1fu

/* What is known of the frames lost around a mark, in neither window. */
enum ppc_ev_edge {
    PPC_EV_EDGE_NONE = 0, /* the counters were read at the mark: every loss is on one side */
    PPC_EV_EDGE_COUNTED,  /* not read at the mark; the next reading told how many, not when */
    PPC_EV_EDGE_UNKNOWN,  /* not read since before the mark: not known yet, or never (STOP) */
};

#define PPC_EV_WINDOW_MS 60000u
#define PPC_EV_KEEP 12u      /* rows kept with a mark, each side */
/* The classes a mark's evidence observes, as a mask of enum ppc_class. */
#define PPC_EV_CLASSES ((uint8_t)(1u << PPC_CLASS_DHCP | 1u << PPC_CLASS_ARP | 1u << PPC_CLASS_DNS))

/* What the buffer still holds of an observation's packet. */
enum ppc_ev_alive {
    PPC_EV_GONE = 0,   /* the packet has left the buffer: its number is all that is left */
    PPC_EV_SUMMARY,    /* its row is there, its bytes have gone */
    PPC_EV_WHOLE,
};

struct ppc_evt_mark {
    uint32_t id;
    uint32_t first;    /* the oldest mark still held */
    uint32_t at_ms;    /* since START */
    uint8_t state;     /* enum ppc_state when it was set */
    uint32_t seq;      /* the newest packet then; 0: none yet */
    uint64_t wall_s;   /* the wall clock then; 0: not set */
};

/* Protocol 7 (N1.2): a mark's comparisons, as ppc_intel made them. */
#define PPC_IN_METRICS 5u /* dns.time, dns.answered, dns.failed, dhcp.discover, arp.request */
#define PPC_IN_REF_MAX 4u

struct ppc_evt_in_head {
    uint32_t req;
    uint32_t mark;     /* the mark's id */
    uint8_t pair;
    uint32_t at_ms;
    uint32_t now_ms;
    uint8_t final;
};

struct ppc_evt_in_vis {
    uint8_t side;
    uint32_t from_ms, to_ms;
    uint32_t watched_s, held_s, shed_s, gap_s;
    uint32_t frames;
    uint32_t lost_lo, lost_hi;
    uint8_t loss_known;
    uint32_t own_in, own_out;
};

struct ppc_evt_in_cmp {
    uint8_t metric;    /* enum ppc_in_metric */
    uint8_t verdict;   /* enum ppc_in_verdict */
    uint8_t quality;   /* enum ppc_in_quality */
    uint8_t reason;    /* enum ppc_in_reason */
    uint8_t notes;     /* PPC_INN_* */
    uint32_t n[2], k[2], stat[2], und[2];
    uint32_t p_e6;
    uint32_t ref[PPC_IN_REF_MAX];   /* 0: none */
    uint8_t alive[PPC_IN_REF_MAX];  /* PPC_EV_GONE .. PPC_EV_WHOLE */
};

struct ppc_evt_ev_head {
    uint32_t req;
    uint32_t id;
    uint32_t first;
    uint32_t last;
    uint32_t at_ms;
    uint8_t state;
    uint32_t seq;
    uint64_t wall_s;
    uint32_t now_ms;   /* the session's clock as the answer was made */
    uint8_t cfilter;   /* enum ppc_cfilter: the capture filter the source applied */
    uint8_t unanalyzed; /* PPC_EV_CLASSES whose analysis could not start */
    uint8_t edge;       /* enum ppc_ev_edge */
    uint32_t edge_from_ms; /* PPC_EV_EDGE_COUNTED, _UNKNOWN: the last good reading before the mark */
    uint32_t edge_to_ms;   /* PPC_EV_EDGE_COUNTED: the first after it */
    uint64_t edge_lost;    /* PPC_EV_EDGE_COUNTED: what it told was lost in between */
};

struct ppc_evt_ev_win {
    uint8_t side;      /* 0 before the mark, 1 after it */
    uint8_t flags;     /* PPC_EVW_* */
    uint32_t span_ms;
    uint32_t watched_s;
    uint32_t held_s;
    uint32_t shed_s;
    uint64_t lost;
    uint32_t kept;
    uint32_t more;
    uint32_t count[PPC_EV_KINDS]; /* [0] is not sent */
    uint64_t lost_near;  /* lost in a spell reaching past the window's far end: apart */
    uint8_t unknown;     /* a spell without a counter reading is open in the window */
    uint32_t unknown_from_ms; /* the last good reading before it */
};

struct ppc_evt_ev_obs {
    uint8_t side;
    uint8_t kind;      /* enum ppc_ev_kind */
    uint8_t flags;     /* PPC_EVF_* */
    uint8_t alive;     /* enum ppc_ev_alive */
    uint32_t t_ms;
    uint32_t seq;
    char mac[PPC_MAC_TEXT];
    char ip[PPC_IP_TEXT];
    char ip2[PPC_IP_TEXT];
    uint32_t a;
    uint32_t b;
};

/* ---- AIR (protocol 8; docs/apps/packetshark/WIFI_MONITOR.md) ------------------------- */

/* An AIR capture's totals since START. The `air` line carries them in this
 * order: four of 32 bits, fourteen of 64, then four of 32. */
struct ppc_air_totals {
    uint32_t bss, sta, bss_unlisted, sta_unlisted;
    uint64_t frames, beacons, probe_req, probe_resp, mgmt, ctrl, data, protected_data, leaves, joins;
    uint64_t bad_fcs, malformed, rt_partial, truncated;
    uint32_t cur_freq; /* the tuner's channel now, MHz; 0 unknown */
    uint32_t hops;     /* channel changes the tuner made */
    uint32_t tuner;    /* enum ppc_air_tuner_state (ppc_air.h) */
    uint32_t chans;    /* channels with frames or listening time */
};
#define PPC_AIR_FIELDS 22
#define PPC_AIR_WIRE_BSS 48u
#define PPC_AIR_WIRE_STA 48u
#define PPC_AIR_WIRE_CHANS 48u
#define PPC_AIR_WIRE_FACTS 24u
#define PPC_AIR_FACT_KINDS 5u /* enum ppc_air_fact_kind (ppc_air.h), its none counted */
#define PPC_AIR_SSID_TEXT 33

/* air.bss's flags */
#define PPC_AB_HIDDEN 0x01u
#define PPC_AB_HT 0x02u
#define PPC_AB_VHT 0x04u
#define PPC_AB_ALL 0x07u
/* air.sta's flags */
#define PPC_AS_RANDOM 0x01u /* its real address was locally administered (a randomised MAC) */
#define PPC_AS_ALL 0x01u

struct ppc_evt_air_head {
    uint32_t req;
    uint32_t bss, sta, chans, facts;
};

struct ppc_evt_air_bss {
    char bssid[PPC_MAC_TEXT];
    uint32_t freq;
    uint32_t chan;
    uint8_t sec;           /* enum ppc_air_sec (ppc_air.h) */
    int8_t rssi, rssi_max; /* dBm, 0 unknown */
    uint32_t beacons, frames, stations, leaves;
    uint64_t first_us, last_us;
    uint32_t heard, due;   /* beacons, while the radio listened there; due 0: not known */
    int16_t load;          /* the channel's use, of 255, as it says; -1 it says nothing */
    uint16_t load_sta;     /* the stations it says it has */
    uint8_t flags;         /* PPC_AB_* */
    char ssid[PPC_AIR_SSID_TEXT]; /* "" when hidden or not heard */
};

struct ppc_evt_air_sta {
    char mac[PPC_MAC_TEXT];   /* a pseudonym (0e:...) */
    char bssid[PPC_MAC_TEXT]; /* "" none */
    uint32_t freq;
    int8_t rssi;
    uint32_t frames;
    uint64_t bytes;
    uint32_t probes, joins, leaves;
    uint64_t first_us, last_us;
    uint8_t flags;            /* PPC_AS_* */
};

struct ppc_evt_air_ch {
    uint32_t freq, chan;
    uint32_t frames;
    uint64_t bytes;
    uint32_t beacons, mgmt, data;
    uint64_t airtime_us, dwell_ms;
    int8_t rssi_max;
    uint32_t retries;      /* of data */
    int16_t says;          /* the median of what its access points say, of 255; -1 none did */
    uint32_t said_by;
};

struct ppc_evt_air_fact {
    uint8_t kind;          /* enum ppc_air_fact_kind (ppc_air.h) */
    uint8_t from, to;
    char bssid[PPC_MAC_TEXT];
    char other[PPC_MAC_TEXT]; /* "" none */
    uint32_t seq, count;
    uint64_t first_us, last_us;
};

struct ppc_evt_row {
    uint32_t seq;
    uint64_t rel_us;
    uint64_t gap_us;
    char dir[6];
    uint8_t cls;
    char word[8];
    uint32_t len;
    uint16_t signal;
    char src[PPC_ADDR_TEXT];
    char dst[PPC_ADDR_TEXT];
    char info[PPC_INFO_TEXT];
    uint8_t flags;     /* PPC_ROWF_* */
};

/* pkt.begin: the inspected packet's head. */
struct ppc_evt_pkt {
    uint32_t req;
    uint32_t seq;
    uint32_t rank;     /* its place in the view; match when it is not in it */
    uint32_t match;
    uint64_t rel_us;
    uint64_t gap_us;
    char dir[6];
    uint8_t cls;
    char word[8];
    uint32_t wire_len;
    uint32_t stored;
    uint16_t signal;
    uint8_t flags;     /* PPC_ROWF_* */
};

struct ppc_evt_end {
    char addr[PPC_ADDR_TEXT];
    char sub[PPC_ADDR_TEXT];
    char filter[PPC_FILTER_TEXT];
};

/* ---- PORT (protocol 11; docs/apps/packetshark/PORT.md, ADR-016 amendment 7) -------- */

/* The link-layer groups the capture socket joins on a wired Ethernet
 * capture, before the privilege drop (PORT.md §2). The `port` totals'
 * `joined` carries them; PPC_PJ_TRIED says memberships were attempted at
 * all (a live, wired, Ethernet-framed source). */
#define PPC_PJ_STP 0x01u   /* 01:80:c2:00:00:00 bridge group: STP, RSTP, MSTP */
#define PPC_PJ_PAE 0x02u   /* 01:80:c2:00:00:03 802.1X PAE, LLDP nearest non-TPMR bridge */
#define PPC_PJ_LLDP 0x04u  /* 01:80:c2:00:00:0e LLDP nearest bridge */
#define PPC_PJ_CDP 0x08u   /* 01:00:0c:cc:cc:cc CDP, VTP, DTP */
#define PPC_PJ_PVST 0x10u  /* 01:00:0c:cc:cc:cd PVST+ */
#define PPC_PJ_D6 0x20u    /* 33:33:00:01:00:02 All_DHCP_Relay_Agents_and_Servers */
#define PPC_PJ_ALL 0x3fu
#define PPC_PJ_TRIED 0x80u

/* What PORT tells (PORT.md §4). Part of the protocol (`port.evt`). The
 * comment says what a, b, mac, mac2, v1 and v2 carry. */
enum ppc_port_kind {
    PPC_PK_NONE = 0,
    PPC_PK_RA_SECOND,     /* a second IPv6 router advertises: a it, mac its MAC, b the first router */
    PPC_PK_RA_CONFLICT,   /* routers disagree: a, b the two routers; v1 1 M/O flags, 2 a prefix, 3 MTU */
    PPC_PK_RA_ZERO,       /* a router lifetime of 0: a the router, mac */
    PPC_PK_D6_SERVERS,    /* a second DHCPv6 server: a its address, mac, b the first's address */
    PPC_PK_ND_DUPLICATE,  /* two MACs claim one IPv6 address: a the address, mac, mac2 */
    PPC_PK_ND_DAD,        /* a DAD probe for an address another MAC claims: a, mac the claimant */
    PPC_PK_STP_ROOT,      /* the root bridge changed: a the new root, b the old */
    PPC_PK_STP_TC,        /* topology changes flagged: a the bridge, count rising */
    PPC_PK_STP_BRIDGES,   /* BPDUs from more than one bridge: a, b the two bridge ids */
    PPC_PK_NBR_CHANGED,   /* the neighbour's chassis or port changed: a the new port, b the old, mac */
    PPC_PK_NBR_MANY,      /* more than one neighbour advertises the bridge capability: a, b their names or chassis */
    PPC_PK_NBR_LEFT,      /* a neighbour withdrew (TTL 0) or went silent past its TTL: a its port, mac */
    PPC_PK_VLAN_MISMATCH, /* LLDP's PVID and CDP's native VLAN differ: v1 LLDP's, v2 CDP's */
    PPC_PK_VLAN_TAGGED,   /* frames with a VLAN tag arrive: v1 the first VLAN id */
    PPC_PK_DOT1X_ASKED,   /* the switch asks for 802.1X (EAP-Request/Identity): mac the authenticator */
    PPC_PK_DOT1X_FAILURE, /* an EAP-Failure: mac the authenticator */
    /* phase 6; after the others, since a recording's journal holds the number */
    PPC_PK_ND_DEFENDED,   /* a DAD probe was answered, the address is in use: a, mac the holder, mac2 the prober */
    PPC_PK_ND_NO_REPLY,   /* this device's neighbour solicitations unanswered: a the address; v1 1 a router's */
    PPC_PK_RS_NO_RA,      /* this device's router solicitation, and no advertisement seen */
    PPC_PK_ND_REDIRECT,   /* a router says there is a better first hop: a the destination, b the hop, mac the router */
    PPC_PK_DOT1X_AUTHS,   /* two authenticators ask: mac, mac2, the lower first */
    PPC_PK_DOT1X_SUCCESS, /* an EAP-Success: mac the authenticator; v1 1 this device sent EAPOL itself */
    PPC_PK_DOT1X_OPEN,    /* 802.1X asked and not answered by this device, and a frame came to it all the same: mac
                           * the authenticator, mac2 the frame's sender, seq2 the request */
    PPC_PK_DOT1X_MKA,     /* MACsec key agreement on the link: mac its sender */
    PPC_PK_COUNT
};
/* Severities: enum ppc_net_sev (PPC_NS_NOTE, PPC_NS_WARN). */

/* The `port` line: totals since START, in this order. */
struct ppc_port_totals {
    uint32_t joined;      /* PPC_PJ_* */
    uint32_t lldp;        /* LLDP frames */
    uint32_t cdp;
    uint32_t stp;         /* BPDUs */
    uint32_t stp_tc;      /* of those, with the topology change flag */
    uint32_t eapol;
    uint32_t eap_req;     /* EAP requests from an authenticator */
    uint32_t eap_fail;
    uint32_t bad;         /* control or ND/DHCPv6 messages that did not parse */
    uint32_t nbrs;        /* neighbours in the table now */
    uint32_t bridges;     /* BPDU senders in the table now */
    uint32_t tagged;      /* frames that carried a VLAN tag */
    uint32_t untagged;
    uint32_t vlans;       /* VLAN ids in the table now */
    uint32_t rs;          /* router solicitations */
    uint32_t ra;          /* router advertisements */
    uint32_t routers;     /* routers in the table now */
    uint32_t prefixes;
    uint32_t ns;
    uint32_t na;
    uint32_t dad;         /* NS from the unspecified address (DAD probes) */
    uint32_t d6_msgs;     /* DHCPv6 messages */
    uint32_t d6_servers;
    uint32_t d6_tx;       /* exchanges seen */
    uint32_t d6_complete; /* of those, answered with a REPLY */
    uint32_t events_warn; /* in the ring now */
    uint32_t events_note;
    uint32_t events_lost;
    uint32_t replaced;    /* table entries let go for room */
    uint32_t blinded;     /* times frames passed unjudged (HOLD, shedding) */
};
#define PPC_PORT_FIELDS 30

#define PPC_PORT_WIRE_NBRS 8u
#define PPC_PORT_WIRE_STP 4u
#define PPC_PORT_WIRE_VLANS 16u
#define PPC_PORT_WIRE_RTRS 8u
#define PPC_PORT_WIRE_PFX 16u
#define PPC_PORT_WIRE_D6 4u
#define PPC_PORT_WIRE_EVENTS 12u
#define PPC_BRIDGE_TEXT 24 /* "8000.aa:bb:cc:dd:ee:ff": priority in hex, a dot, the MAC */
#define PPC_PORT_EAP_METHODS 4u

/* Where a neighbour's identity came from. */
enum ppc_port_src { PPC_PS_NONE = 0, PPC_PS_LLDP = PPC_L2C_LLDP, PPC_PS_CDP = PPC_L2C_CDP };

/* Neighbour flags (`port.nbr`). */
#define PPC_PN_PRIMARY 0x01u  /* the one PORT headlines (port.id) */
#define PPC_PN_SHUTDOWN 0x02u /* it sent TTL 0 */
#define PPC_PN_EXPIRED 0x04u  /* silent longer than its TTL */
#define PPC_PN_CHANGED 0x08u  /* its chassis or port changed during the capture */

/* `port.id`: what PORT headlines, queued whole when it changes. src
 * PPC_PS_NONE: nothing heard yet (the rest empty). */
struct ppc_evt_port_id {
    uint8_t src;                   /* enum ppc_port_src */
    uint32_t seq;                  /* the frame it came from */
    uint64_t last_us;              /* when it was heard last, capture clock */
    uint16_t ttl_s;
    char name[PPC_L2C_NAME];       /* system name or CDP device id; "" */
    char chassis[PPC_L2C_ID];
    char port[PPC_L2C_ID];
    char port_desc[PPC_L2C_DESC];
    uint16_t vlan;                 /* LLDP PVID, else CDP native VLAN; 0 none */
    uint16_t voice_vlan;           /* 0 none */
    uint8_t poe;                   /* PPC_POE_* */
    uint8_t poe_class;
    uint16_t poe_alloc_dw;
    uint8_t nbrs;                  /* neighbours in the table */
};

/* `port.begin`: the answer's head. */
struct ppc_evt_port_head {
    uint32_t req;
    uint64_t now_us;               /* the capture clock when answered */
    uint64_t listen_ms;            /* how long the capture has listened (watched time, not HOLD) */
    uint8_t joined;                /* PPC_PJ_* */
    uint8_t cfilter;               /* enum ppc_cfilter the source applied */
    uint8_t wired;                 /* the interface is wired Ethernet (sysfs has no `wireless`) */
};

struct ppc_evt_port_nbr {
    uint8_t proto;                 /* PPC_L2C_LLDP or PPC_L2C_CDP */
    uint8_t nflags;                /* PPC_PN_* */
    char mac[PPC_MAC_TEXT];        /* the frames' source */
    uint32_t seq;                  /* its latest frame */
    uint32_t count;
    uint64_t first_us;
    uint64_t last_us;
    uint16_t ttl_s;
    uint8_t chassis_sub;
    char chassis[PPC_L2C_ID];
    uint8_t port_sub;              /* LLDP's subtype; 0 for CDP */
    char port[PPC_L2C_ID];
    char port_desc[PPC_L2C_DESC];
    char name[PPC_L2C_NAME];
    char sys_desc[PPC_L2C_DESC];
    char platform[PPC_L2C_PLAT];   /* CDP */
    uint16_t caps;                 /* PPC_CAP_* */
    uint16_t caps_on;
    char mgmt[PPC_ADDR_TEXT];      /* the management address as text; "" none */
    uint16_t pvid;                 /* LLDP PVID or CDP native VLAN; 0 none */
    uint16_t voice_vlan;
    uint8_t voice_prio;
    uint8_t voice_dscp;
    uint8_t vlans_n;               /* LLDP 802.1 VLAN names */
    uint16_t vlan_id[PPC_L2C_VLANS];
    char vlan_name[PPC_L2C_VLANS][PPC_L2C_VNAME];
    uint8_t poe;                   /* PPC_POE_* */
    uint8_t poe_class;
    uint16_t poe_req_dw;
    uint16_t poe_alloc_dw;
    uint16_t mau_type;
    uint8_t macphy;
    uint8_t duplex;                /* CDP: 0 none, 1 half, 2 full */
    uint16_t max_frame;
    uint8_t med_class;
    char vtp[PPC_L2C_VTP];         /* CDP VTP domain */
};

struct ppc_evt_port_stp {
    char bridge[PPC_BRIDGE_TEXT];  /* the sender */
    char root[PPC_BRIDGE_TEXT];
    char mac[PPC_MAC_TEXT];        /* the frames' source */
    uint32_t root_cost;
    uint16_t port_id;
    uint8_t version;               /* 0 STP, 2 RSTP, 3 MSTP */
    uint8_t bflags;                /* the latest BPDU's PPC_STP_FLAG_* */
    uint8_t pvst;
    uint16_t pvst_vlan;
    uint16_t hello_ms;
    uint16_t max_age_ms;
    uint16_t fwd_delay_ms;
    uint32_t count;
    uint32_t tc;                   /* BPDUs with the TC flag */
    uint32_t seq;
    uint64_t first_us;
    uint64_t last_us;
    char mst_name[PPC_L2C_MST];
    uint16_t mst_rev;
};

struct ppc_evt_port_dot1x {
    uint32_t frames;
    uint32_t starts;
    uint32_t logoffs;
    uint32_t keys;
    uint32_t requests;
    uint32_t id_requests;          /* EAP-Request/Identity */
    uint32_t responses;
    uint32_t successes;
    uint32_t failures;
    uint32_t own;                  /* EAPOL this device sent (Doors has no supplicant: expected 0) */
    uint8_t methods_n;
    uint8_t method[PPC_PORT_EAP_METHODS]; /* EAP types the authenticator asked for, first seen first */
    char auth_mac[PPC_MAC_TEXT];   /* the authenticator: the source of EAP requests; "" none */
    uint32_t seq;                  /* the latest EAPOL frame */
    uint64_t first_us;
    uint64_t last_us;
};

struct ppc_evt_port_vlan {
    uint16_t vid;
    uint8_t prios;                 /* bit p: 802.1p priority p was seen */
    uint8_t advertised;            /* bit 0 an LLDP PVID, 1 an LLDP VLAN name, 2 a CDP native VLAN, 3 a voice VLAN */
    uint32_t frames;
    uint32_t seq;
    uint64_t last_us;
};

/* Router flags (`port.rtr`). */
#define PPC_PR_ZERO 0x01u      /* it advertised lifetime 0 */
#define PPC_PR_CONFLICT 0x02u  /* it disagrees with another router */

struct ppc_evt_port_rtr {
    char ip[PPC_ADDR_TEXT];        /* its link-local source address */
    char mac[PPC_MAC_TEXT];        /* its frames' source */
    uint8_t raflags;               /* PPC_RA_* (ppc_nd6.h) */
    uint8_t rflags;                /* PPC_PR_* */
    uint8_t hop_limit;
    uint16_t lifetime_s;
    uint32_t mtu;
    uint8_t prefixes_n;
    uint8_t dns_n;
    char dns[PPC_ADDR_TEXT];       /* the first RDNSS server; "" */
    uint32_t count;
    uint32_t seq;
    uint64_t first_us;
    uint64_t last_us;
};

struct ppc_evt_port_pfx {
    char prefix[PPC_ADDR_TEXT];
    uint8_t len;
    uint8_t pflags;                /* PPC_PFX_* (ppc_nd6.h) */
    uint32_t valid_s;
    uint32_t preferred_s;
    char router[PPC_ADDR_TEXT];    /* who advertised it last */
    uint8_t routers;               /* how many routers advertise it */
    uint32_t seq;
    uint64_t last_us;
};

struct ppc_evt_port_d6 {
    uint16_t duid_type;            /* never the DUID itself */
    uint8_t duid_len;
    char ip[PPC_ADDR_TEXT];        /* its source address */
    char mac[PPC_MAC_TEXT];
    uint32_t advertises;
    uint32_t replies;
    char dns[PPC_ADDR_TEXT];       /* the first DNS server it gave; "" */
    uint32_t seq;
    uint64_t first_us;
};

struct ppc_evt_port_event {
    uint8_t kind;                  /* enum ppc_port_kind */
    uint8_t sev;                   /* enum ppc_net_sev */
    uint32_t count;
    uint32_t seq;                  /* the latest packet that showed it */
    uint32_t seq2;                 /* the earlier packet it is weighed against; 0 none */
    uint64_t first_us;
    uint64_t last_us;
    char a[PPC_ADDR_TEXT];         /* as the kind says; "" none */
    char b[PPC_ADDR_TEXT];
    char mac[PPC_MAC_TEXT];
    char mac2[PPC_MAC_TEXT];
    uint32_t v1;
    uint32_t v2;
};

struct ppc_evt {
    enum ppc_evt_kind kind;
    union {
        struct {
            uint32_t proto;
            char version[32];
            char backend[16];
        } hello;
        struct {
            enum ppc_state state;
            enum ppc_reason reason;
            char iface[PPC_IFACE_MAX];
            uint32_t speed;
            uint8_t clock_set;
        } state;
        struct ppc_counters stats;
        struct {
            uint64_t second;
            uint32_t cls[PPC_CLASS_COUNT];
            uint32_t held;
        } bin;
        struct {
            uint32_t req;
            uint32_t filter_id;
            uint32_t first_rank;
            uint32_t match;
            uint32_t first_seq;
            uint32_t last_seq;
            uint32_t anchor_rank; /* the anchor's rank; first_rank when not sent */
        } rows;
        struct ppc_evt_row row;
        struct {
            char code[16];
            char text[PPC_TEXT_MAX];
        } error;
        struct {
            char key[16];
            char value[64];
        } note;
        struct {
            uint8_t state; /* enum ppc_live_state */
            uint64_t sent;
            uint64_t unsent;
            uint64_t bytes;
        } live;
        struct ppc_evt_ref ref;
        struct ppc_ref_cmp ref_row;
        struct ppc_ref_named ref_name;
        struct ppc_evt_pkt pkt;
        struct {
            struct ppc_evt_end src;
            struct ppc_evt_end dst;
        } ends;
        struct {
            uint32_t index;
            int cls;           /* -1 for none */
            char name[PPC_FIELD_NAME];
            char text[PPC_FIELD_TEXT];
        } layer;
        struct {
            uint32_t layer;
            char name[PPC_FIELD_NAME];
            char text[PPC_FIELD_TEXT];
            int32_t off;       /* -1 for none */
            uint32_t len;
            char filter[PPC_FILTER_TEXT]; /* "" for none */
        } field;
        struct {
            uint32_t off;
            char hex[PPC_HEX_TEXT];
            char ascii[PPC_ASCII_TEXT];
        } hex;
        struct {
            uint32_t seq;
            uint8_t on;
            uint32_t pins;
        } pinned;
        struct {
            uint32_t layer;
            char text[PPC_FIELD_TEXT];
        } finding;
        struct {
            uint32_t req;
            uint32_t view_id;
            uint32_t match;
            uint32_t buckets;
            uint64_t mask;     /* bit i: a finding in part i of the view */
        } marks;
        struct {
            uint8_t phase;     /* enum ppc_save_phase */
            uint32_t packets;
            uint32_t total;
            uint64_t bytes;
            char name[PPC_SAVE_NAME]; /* the file's name, or the failure's code */
        } saved;
        struct ppc_evt_reopened reopened;
        struct ppc_diag diag;
        struct ppc_net_totals net;
        uint32_t net_req;
        struct ppc_evt_net_host net_host;
        struct ppc_evt_net_srv net_srv;
        struct ppc_evt_net_lease net_lease;
        struct ppc_evt_net_event net_evt;
        struct ppc_evt_mark mark;
        struct ppc_evt_ev_head ev_head;
        struct ppc_evt_ev_win ev_win;
        struct ppc_evt_ev_obs ev_obs;
        uint32_t ev_req;
        struct ppc_evt_in_head in_head;
        struct ppc_evt_in_vis in_vis;
        struct ppc_evt_in_cmp in_cmp;
        struct {
            uint8_t air; /* 0 eth, 1 air */
            struct ppc_air_plan plan;
        } medium;
        struct ppc_air_totals air;
        struct ppc_evt_air_head air_head;
        struct ppc_evt_air_bss air_bss;
        struct ppc_evt_air_sta air_sta;
        struct ppc_evt_air_ch air_ch;
        struct ppc_evt_air_fact air_fact;
        struct ppc_port_totals port;
        struct ppc_evt_port_id port_id;
        struct ppc_evt_port_head port_head;
        struct ppc_evt_port_nbr port_nbr;
        struct ppc_evt_port_stp port_stp;
        struct ppc_evt_port_dot1x port_dot1x;
        struct ppc_evt_port_vlan port_vlan;
        struct ppc_evt_port_rtr port_rtr;
        struct ppc_evt_port_pfx port_pfx;
        struct ppc_evt_port_d6 port_d6;
        struct ppc_evt_port_event port_evt;
        struct ppc_flow_totals flow_totals;
        struct ppc_evt_flows_head flows_head;
        struct ppc_evt_flow_row flow_row;
        struct ppc_evt_flow_detail flow_detail;
        struct ppc_evt_flow_series flow_series;
        struct ppc_evt_flow_of flow_of;
        struct ppc_evt_flow_talker flow_talker;
        struct ppc_evt_flow_svc flow_svc;
        struct ppc_evt_vexpr vexpr;
        struct ppc_evt_xcount xcount;
        struct ppc_evt_export export_;
        struct ppc_evt_rec rec;
        struct ppc_evt_rec_info rec_info;
        struct ppc_evt_rec_window rec_window;
        struct ppc_evt_hist_head hist_head;
        struct ppc_evt_hist_col hist_col;
        struct ppc_evt_hist_evt hist_evt;
        struct ppc_evt_hist_flow hist_flow;
        struct {
            uint32_t req;
            uint32_t total; /* events in the stretch; minutes read */
        } hist_total;
    } u;
};

enum ppc_evt_kind ppc_evt_parse(const char *line, struct ppc_evt *e);

/* Event lines for the helper, WITH the newline. Each returns the length, or
 * -1 when the buffer is too small (nothing useful written). Free text is
 * sanitized and cut to fit. */
int ppc_evt_format_hello(char *buf, size_t n, const char *version, const char *backend);
int ppc_evt_format_state(char *buf, size_t n, enum ppc_state s, enum ppc_reason r, const char *iface,
                         uint32_t speed, int clock_set);
int ppc_evt_format_stats(char *buf, size_t n, const struct ppc_counters *c);
int ppc_evt_format_bin(char *buf, size_t n, uint64_t second, const uint32_t cls[PPC_CLASS_COUNT],
                       uint32_t held);
int ppc_evt_format_rows_begin(char *buf, size_t n, uint32_t req, uint32_t filter_id,
                              uint32_t first_rank, uint32_t match, uint32_t first_seq,
                              uint32_t last_seq);
int ppc_evt_format_row(char *buf, size_t n, const struct ppc_evt_row *row);
/* The same with the rank the window was anchored at (protocol 2). */
int ppc_evt_format_rows_begin_at(char *buf, size_t n, uint32_t req, uint32_t filter_id, uint32_t first_rank,
                                 uint32_t match, uint32_t first_seq, uint32_t last_seq, uint32_t anchor_rank);
int ppc_evt_format_rows_end(char *buf, size_t n, uint32_t req);
int ppc_evt_format_error(char *buf, size_t n, const char *code, const char *text);
int ppc_evt_format_note(char *buf, size_t n, const char *key, const char *value);
int ppc_evt_format_bye(char *buf, size_t n);
int ppc_evt_format_pkt_begin(char *buf, size_t n, const struct ppc_evt_pkt *p);
int ppc_evt_format_pkt_ends(char *buf, size_t n, const struct ppc_evt_end *src, const struct ppc_evt_end *dst);
/* cls < 0: none. */
int ppc_evt_format_layer(char *buf, size_t n, uint32_t index, int cls, const char *name, const char *text);
/* off < 0: none; filter NULL or "": none. */
int ppc_evt_format_field(char *buf, size_t n, uint32_t layer, const char *name, const char *text, int32_t off,
                         uint32_t len, const char *filter);
int ppc_evt_format_hex(char *buf, size_t n, uint32_t off, const char *hex, const char *ascii);
int ppc_evt_format_pkt_end(char *buf, size_t n, uint32_t req);
int ppc_evt_format_pinned(char *buf, size_t n, uint32_t seq, int on, uint32_t pins);
int ppc_evt_format_finding(char *buf, size_t n, uint32_t layer, const char *text);
int ppc_evt_format_detail(char *buf, size_t n, uint32_t layer, const char *text);
int ppc_evt_format_diag(char *buf, size_t n, const struct ppc_diag *d);
int ppc_evt_format_marks(char *buf, size_t n, uint32_t req, uint32_t view_id, uint32_t match, uint32_t buckets,
                         uint64_t mask);
/* The network intelligence (M12.1). Addresses are text the helper made
 * ("192.0.2.1", "02:00:5e:10:00:01"; "" for none); anything else in their
 * place is refused by the parser. A name is sanitized like any free text. */
int ppc_evt_format_net(char *buf, size_t n, const struct ppc_net_totals *t);
int ppc_evt_format_net_begin(char *buf, size_t n, uint32_t req);
int ppc_evt_format_net_host(char *buf, size_t n, const struct ppc_evt_net_host *h);
int ppc_evt_format_net_srv(char *buf, size_t n, const struct ppc_evt_net_srv *s);
int ppc_evt_format_net_lease(char *buf, size_t n, const struct ppc_evt_net_lease *l);
int ppc_evt_format_net_evt(char *buf, size_t n, const struct ppc_evt_net_event *e);
int ppc_evt_format_net_end(char *buf, size_t n, uint32_t req);
/* Marks and their evidence (N1.0). Addresses are text the helper made, as
 * in the network intelligence's lines. */
int ppc_evt_format_mark(char *buf, size_t n, const struct ppc_evt_mark *m);
int ppc_evt_format_ev_begin(char *buf, size_t n, const struct ppc_evt_ev_head *h);
int ppc_evt_format_ev_win(char *buf, size_t n, const struct ppc_evt_ev_win *w);
int ppc_evt_format_ev_obs(char *buf, size_t n, const struct ppc_evt_ev_obs *o);
int ppc_evt_format_ev_end(char *buf, size_t n, uint32_t req);
int ppc_evt_format_in_begin(char *buf, size_t n, const struct ppc_evt_in_head *h);
int ppc_evt_format_in_vis(char *buf, size_t n, const struct ppc_evt_in_vis *v);
int ppc_evt_format_in_cmp(char *buf, size_t n, const struct ppc_evt_in_cmp *m);
int ppc_evt_format_in_end(char *buf, size_t n, uint32_t req);
/* AIR (protocol 8). air 0: an Ethernet-framed capture; air 1 with a plan,
 * or NULL for a replayed radiotap file (no plan). */
int ppc_evt_format_medium(char *buf, size_t n, int air, const struct ppc_air_plan *plan);
int ppc_evt_format_air(char *buf, size_t n, const struct ppc_air_totals *t);
int ppc_evt_format_air_begin(char *buf, size_t n, const struct ppc_evt_air_head *h);
int ppc_evt_format_air_bss(char *buf, size_t n, const struct ppc_evt_air_bss *b);
int ppc_evt_format_air_sta(char *buf, size_t n, const struct ppc_evt_air_sta *s);
int ppc_evt_format_air_ch(char *buf, size_t n, const struct ppc_evt_air_ch *c);
int ppc_evt_format_air_fact(char *buf, size_t n, const struct ppc_evt_air_fact *f);
int ppc_evt_format_air_end(char *buf, size_t n, uint32_t req);
int ppc_evt_format_saved(char *buf, size_t n, enum ppc_save_phase phase, uint32_t packets, uint32_t total,
                         uint64_t bytes, const char *name);
/* The session record's outcome (protocol 9): written (name) or not (code). */
int ppc_evt_format_record(char *buf, size_t n, int written, uint64_t bytes, const char *name);
/* R5 (protocol 10): `reopen <name>`, and its answer. */
int ppc_cmd_format_reopen(char *buf, size_t n, const char *name);
int ppc_evt_format_reopened(char *buf, size_t n, const struct ppc_evt_reopened *r);
/* A saved capture's name as the helper makes it: "capture-" then digits
 * and dashes, ".pcapng" (SAVE's default since protocol 13) or ".pcap" (a
 * classic save, and every save before); nothing else is ever shown or
 * deleted. */
int ppc_save_name_ok(const char *name);
/* A capture's session record (R1.0, ppc_report.h) has the capture's name
 * with ".json" for ".pcapng" or ".pcap": "capture-X.pcapng" and
 * "capture-X.pcap" both give "capture-X.json" (SAVE never makes both). 0,
 * or -1 when pcap is not a name the helper makes or out is too small. */
int ppc_record_name_of(const char *pcap, char *out, size_t outlen);
/* A record's name as the helper makes it: "capture-" then digits and
 * dashes, ".json". */
int ppc_record_name_ok(const char *name);
/* The folder SAVE writes to and the app lists (ADR-016 rule 9):
 * $POCKETOS_CAPTURES_DIR for the simulator and the tests, else
 * $HOME/Captures, which is /root/Captures on the unit. Returns buf, or NULL
 * when it does not fit or names a place under /tmp, where no capture goes. */
const char *ppc_captures_dir(char *buf, size_t n);

/* PORT (protocol 11): `port <req>`, the totals, the identity and the
 * answer's lines. Text fields are sanitized and cut to their size; an empty
 * text travels as "-". */
int ppc_cmd_format_port(char *buf, size_t n, uint32_t req);
int ppc_evt_format_port(char *buf, size_t n, const struct ppc_port_totals *t);
int ppc_evt_format_port_id(char *buf, size_t n, const struct ppc_evt_port_id *id);
int ppc_evt_format_port_begin(char *buf, size_t n, const struct ppc_evt_port_head *h);
int ppc_evt_format_port_nbr(char *buf, size_t n, const struct ppc_evt_port_nbr *x);
int ppc_evt_format_port_stp(char *buf, size_t n, const struct ppc_evt_port_stp *x);
int ppc_evt_format_port_dot1x(char *buf, size_t n, const struct ppc_evt_port_dot1x *x);
int ppc_evt_format_port_vlan(char *buf, size_t n, const struct ppc_evt_port_vlan *x);
int ppc_evt_format_port_rtr(char *buf, size_t n, const struct ppc_evt_port_rtr *x);
int ppc_evt_format_port_pfx(char *buf, size_t n, const struct ppc_evt_port_pfx *x);
int ppc_evt_format_port_d6(char *buf, size_t n, const struct ppc_evt_port_d6 *x);
int ppc_evt_format_port_evt(char *buf, size_t n, const struct ppc_evt_port_event *x);
int ppc_evt_format_port_end(char *buf, size_t n, uint32_t req);
/* A bridge id (8 bytes: priority, MAC) as PPC_BRIDGE_TEXT. Returns buf. */
const char *ppc_bridge_text(const uint8_t id[8], char *buf, size_t n);

/* FLOW (protocol 12). Commands:
 *   flows <req> <sort> <l4> <scope> <state> <service> <host|-> <offset> <count>
 *   flow <req> <id>
 *   flowof <req> <seq>
 *   talkers <req> <sort>
 *   services <req>
 *   view ... <signals> <diag> <flow-id>   (the view's optional ninth word)
 * Events: flow (totals), flows.begin/row/end, flow.detail, flow.series,
 * flow.end, flow.of, talk.begin/row/end, svc.begin/row/end. */
int ppc_cmd_format_flows(char *buf, size_t n, uint32_t req, const struct ppc_flow_query *q);
int ppc_cmd_format_flow(char *buf, size_t n, uint32_t req, uint32_t id);
int ppc_cmd_format_flowof(char *buf, size_t n, uint32_t req, uint32_t seq);
int ppc_cmd_format_talkers(char *buf, size_t n, uint32_t req, unsigned sort);
int ppc_cmd_format_services(char *buf, size_t n, uint32_t req);
int ppc_cmd_format_view_flow(char *buf, size_t n, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                             uint16_t port, int pinned, uint8_t signals, uint8_t diag, uint32_t flow_id);
int ppc_evt_format_flow_totals(char *buf, size_t n, const struct ppc_flow_totals *t);
int ppc_evt_format_flows_begin(char *buf, size_t n, const struct ppc_evt_flows_head *h);
int ppc_evt_format_flows_row(char *buf, size_t n, const struct ppc_evt_flow_row *r);
int ppc_evt_format_flows_end(char *buf, size_t n, uint32_t req);
int ppc_evt_format_flow_detail(char *buf, size_t n, const struct ppc_evt_flow_detail *d);
int ppc_evt_format_flow_series(char *buf, size_t n, const struct ppc_evt_flow_series *x);
int ppc_evt_format_flow_end(char *buf, size_t n, uint32_t req);
int ppc_evt_format_flow_of(char *buf, size_t n, const struct ppc_evt_flow_of *o);
int ppc_evt_format_talk_begin(char *buf, size_t n, const struct ppc_evt_flows_head *h);
int ppc_evt_format_talk_row(char *buf, size_t n, const struct ppc_evt_flow_talker *t);
int ppc_evt_format_talk_end(char *buf, size_t n, uint32_t req);
int ppc_evt_format_svc_begin(char *buf, size_t n, const struct ppc_evt_flows_head *h);
int ppc_evt_format_svc_row(char *buf, size_t n, const struct ppc_evt_flow_svc *s);
int ppc_evt_format_svc_end(char *buf, size_t n, uint32_t req);
/* Short upper-case words: "HTTPS", "DNS", "OTHER TCP" ...; "?" past the
 * end. Shared by the helper, the shell and the record. */
const char *ppc_flow_service_word(unsigned service);
/* The service a port pair of an IP protocol is taken for (INFERRED):
 * the lower well-known port of the two decides. */
unsigned ppc_flow_service_of(uint8_t l4, uint16_t port_a, uint16_t port_b);

/* EVIDENCE OUT (protocol 13). Commands:
 *   vexpr <view-id> <sort> <expr...>     the rest of the line is the expression
 *   xcount <req> <scope> <format> <table> <id> <from_ms> <to_ms> <arg|-> <expr...|->
 *   export <req> <scope> <format> <table> <id> <from_ms> <to_ms> <arg|-> <expr...|->
 *   save [pcapng|pcap]                    (no word: pcapng)
 * Events: vexpr.ok, vexpr.bad, xcount, export.run, export.done, export.fail. */
int ppc_cmd_format_vexpr(char *buf, size_t n, uint32_t view_id, unsigned sort, const char *expr);
int ppc_cmd_format_xcount(char *buf, size_t n, uint32_t req, const struct ppc_export_spec *xs);
int ppc_cmd_format_export(char *buf, size_t n, uint32_t req, const struct ppc_export_spec *xs);
int ppc_cmd_format_save_format(char *buf, size_t n, unsigned format);
int ppc_evt_format_vexpr(char *buf, size_t n, const struct ppc_evt_vexpr *v);
int ppc_evt_format_xcount(char *buf, size_t n, const struct ppc_evt_xcount *x);
int ppc_evt_format_export(char *buf, size_t n, const struct ppc_evt_export *x);
/* An export's file name as the helper makes it: "export-" then digits and
 * dashes, "-", a scope word (all shown flow device finding time pinned),
 * and ".pcapng", ".pcap", ".csv" or ".html". */
int ppc_export_name_ok(const char *name);
/* Short words for the screens and the files: "ALL", "SHOWN", ... and
 * "PCAPNG", "PCAP", "CSV", "REPORT"; "FLOWS", "TALKERS", "DEVICES",
 * "FINDINGS", "PORT", "SERVICES", "HISTORY", "EVENTS". */
const char *ppc_export_scope_word(unsigned scope);
const char *ppc_export_format_word(unsigned format);
const char *ppc_export_table_word(unsigned table);

/* RECORDER (protocol 14): the lines of the section above. */
/* `live <token> <client> <cport> <server> <sport>`, or `live <token> -`:
 * before start, once. client NULL or "": no connection is known. */
int ppc_cmd_format_live(char *buf, size_t n, const char *token, const char *client, uint16_t cport, const char *server,
                        uint16_t sport);
int ppc_live_token_ok(const char *s);
/* what: "look", "save" or "compare" */
int ppc_cmd_format_ref(char *buf, size_t n, const char *what, const char *place);
int ppc_evt_format_ref_item(char *buf, size_t n, const struct ppc_evt_ref *r);
int ppc_evt_format_ref_saved(char *buf, size_t n, const char *place, const char *code);
int ppc_evt_format_ref_begin(char *buf, size_t n, const struct ppc_evt_ref *r);
int ppc_evt_format_ref_row(char *buf, size_t n, const struct ppc_ref_cmp *c);
int ppc_evt_format_ref_name(char *buf, size_t n, const struct ppc_ref_named *m);
int ppc_evt_format_ref_end(char *buf, size_t n);
int ppc_evt_format_live(char *buf, size_t n, unsigned state, uint64_t sent, uint64_t unsent, uint64_t bytes);
int ppc_cmd_format_start_rec(char *buf, size_t n, const char *iface, int promisc, enum ppc_cfilter cf, uint32_t limit_s,
                             uint32_t budget_mib, unsigned roll);
int ppc_cmd_format_hopen(char *buf, size_t n, const char *name);
int ppc_cmd_format_hwindow(char *buf, size_t n, const char *name, uint32_t from_ms, uint32_t to_ms, uint32_t seq);
int ppc_cmd_format_hist(char *buf, size_t n, uint32_t req, uint32_t from_ms, uint32_t to_ms, uint32_t cols);
int ppc_cmd_format_hevents(char *buf, size_t n, uint32_t req, uint32_t from_ms, uint32_t to_ms, uint32_t skip);
int ppc_cmd_format_hflows(char *buf, size_t n, uint32_t req, uint32_t from_ms, uint32_t to_ms);
int ppc_evt_format_rec(char *buf, size_t n, const struct ppc_evt_rec *r);
int ppc_evt_format_rec_info(char *buf, size_t n, const struct ppc_evt_rec_info *r);
int ppc_evt_format_rec_window(char *buf, size_t n, const struct ppc_evt_rec_window *w);
int ppc_evt_format_hist_begin(char *buf, size_t n, const struct ppc_evt_hist_head *h);
int ppc_evt_format_hist_col(char *buf, size_t n, const struct ppc_evt_hist_col *c);
int ppc_evt_format_hist_end(char *buf, size_t n, uint32_t req);
int ppc_evt_format_hist_evt(char *buf, size_t n, const struct ppc_evt_hist_evt *e);
int ppc_evt_format_hist_evts_end(char *buf, size_t n, uint32_t req, uint32_t total);
int ppc_evt_format_hist_flow(char *buf, size_t n, const struct ppc_evt_hist_flow *f);
int ppc_evt_format_hist_flows_end(char *buf, size_t n, uint32_t req, uint32_t minutes);

/* A recording's folder: "recording-" then digits and dashes as a capture's
 * name has them, never a slash or a dot. */
int ppc_rec_name_ok(const char *name);
/* "seg-000123.pcapng" for n 1..999999; "" otherwise. */
const char *ppc_rec_seg_name(uint32_t n, char *buf, size_t len);
/* The n of a segment's name, or of its part name (".seg-000123.pcapng.part")
 * with *part set; 0 for any other name. */
uint32_t ppc_rec_seg_of(const char *name, int *part);
/* "user", "limit", "budget", "nospace", "io", "link", "left", "helper",
 * "source", "interrupted"; "none". -1 for another word. */
const char *ppc_rec_end_name(unsigned why);
int ppc_rec_end_parse(const char *word);

#endif
