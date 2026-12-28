/*
 * PacketShark's link to its helper: one pos-capture process per capture,
 * driven without ever blocking the LVGL thread (ADR-016 accepted; the
 * pattern of apps/zabbix/zabbix_session.h, ADR-007 accepted).
 *
 * Why a helper process: the capture socket, the parser of hostile bytes and
 * every packet live in pos-capture, so a decoder fault takes the helper and
 * not the panel, and the shell never holds a raw socket. One helper serves
 * ONE capture (it gives up its capabilities once the socket is open), so
 * NEW CAPTURE is a new helper.
 *
 * Lifecycle:
 *   - spawn: socketpair, fork, PR_SET_PDEATHSIG(SIGTERM) and a parent check,
 *     every inherited descriptor above stderr closed, stderr to /dev/null,
 *     execv. If the shell dies the helper gets SIGTERM; a rotation restart
 *     is an exec, which that signal does not see, so the shell closes the
 *     app first (shell.c app_close) and the socket is close-on-exec besides;
 *   - watchdog: the hello within PSK_HELLO_MS; while a capture is running,
 *     silence longer than PSK_SILENCE_MS (stats come four times a second)
 *     kills it and the session ends with PSK_EXIT_HUNG. An idle or stopped
 *     helper may be silent;
 *   - protocol damage: an over-long line, or more than PSK_BAD_LINES lines
 *     that do not parse, kills it (PSK_EXIT_PROTOCOL);
 *   - another protocol: a hello naming any protocol but PPC_PROTO_VERSION
 *     kills it (PSK_EXIT_VERSION, the protocol it named as the exit value).
 *     The shell and the helper are installed together (ppc_proto.h);
 *     nothing is negotiated;
 *   - abandon: `quit`, SIGTERM, up to grace_ms, then SIGKILL and at most
 *     PSK_KILL_REAP_MS more. Never longer, whatever the helper does.
 *
 * No callbacks: lines are applied to the caller's model inside
 * psk_session_poll(), so nothing here calls into a destroyed app.
 *
 * Pure C, no LVGL, clock passed in (tests/psk_session_test.c runs it against
 * the real helper on the synthetic source).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_SESSION_H
#define PSK_SESSION_H

#include "pocketpcap/ppc_proto.h"
#include "psk_model.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define PSK_HELLO_MS 3000
#define PSK_SILENCE_MS 5000
#define PSK_BAD_LINES 16
#define PSK_DESTROY_GRACE_MS 300
#define PSK_KILL_REAP_MS 200
#define PSK_HELPER_PATH_MAX 256
#define PSK_SOURCE_MAX 256

struct psk_session_config {
    const char *helper;  /* NULL: psk_session_helper_path() */
    const char *source;  /* NULL: psk_session_default_source(); "" for none */
};

struct psk_session {
    pid_t pid;
    int fd;              /* our end of the socketpair, or -1 */
    bool running;
    bool eof;
    bool killed;
    enum psk_exit exit_reason;
    char line[PPC_LINE_MAX + 1];
    size_t line_len;
    bool overlong;
    unsigned bad;
    int64_t hello_by;    /* 0 when not waiting */
    int64_t last_line_ms;
    uint32_t next_req;
    uint32_t helper_proto; /* the protocol a refused hello named (PSK_EXIT_VERSION) */
};

void psk_session_init(struct psk_session *s);

/* Start a helper. 0, or -1 with a reason in err (the session stays idle). */
int psk_session_start(struct psk_session *s, const struct psk_session_config *cfg, int64_t now_ms,
                      char *err, size_t errlen);

/* Read what the helper wrote and apply it to m; enforce the deadlines; reap
 * it when it has gone (and say so in m). Never blocks. Returns
 * PSK_CHANGED_* bits. */
uint64_t psk_session_poll(struct psk_session *s, struct psk_model *m, int64_t now_ms);

/* Commands. Each returns 0, or -1 when there is no helper or the line could
 * not be sent whole. */
int psk_session_capture(struct psk_session *s, const char *iface, enum ppc_keep keep, int promisc,
                        enum ppc_cfilter cf, uint32_t limit_s);
int psk_session_hold(struct psk_session *s, bool on);
/* R5: a saved capture, by its name (never a path), read-only. */
int psk_session_reopen(struct psk_session *s, const char *name);
int psk_session_stop(struct psk_session *s);
int psk_session_discard(struct psk_session *s);
/* Ask for a window of rows; the model takes only the answer to the newest
 * request (m->want_req is set here). seq 0: the tail. */
int psk_session_window(struct psk_session *s, struct psk_model *m, uint32_t seq, uint32_t before,
                       uint32_t after);
/* The same at any anchor: the tail, a seq, a rank, or a time in us. */
int psk_session_window_at(struct psk_session *s, struct psk_model *m, enum ppc_anchor anchor, uint64_t at,
                          uint32_t before, uint32_t after);
/* The list's display filter and sort (M5). */
int psk_session_view(struct psk_session *s, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                     uint16_t port, bool pinned);
/* One packet for the inspector, or its neighbour in the view (step -1, 1)
 * (M6); the model takes only the answer to the newest request. */
int psk_session_inspect(struct psk_session *s, struct psk_model *m, uint32_t seq, int step);
/* The view with the findings to show (PPC_SIG_* bits, 0: any packet) (M7). */
int psk_session_view_signals(struct psk_session *s, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                             uint16_t port, bool pinned, unsigned signals);
/* The same with a diagnosis to show (enum ppc_diag_code, 0: any) (M11.1). */
int psk_session_view_diag(struct psk_session *s, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                          uint16_t port, bool pinned, unsigned signals, unsigned diag);
/* Where the view's findings are, for the rail; the model takes only the
 * answer to the newest request. */
int psk_session_marks(struct psk_session *s, struct psk_model *m, uint32_t buckets);
/* The network intelligence's lists as they stand (M12.1); the model takes
 * only the answer to the newest request. */
int psk_session_net(struct psk_session *s, struct psk_model *m);
/* PORT's lists as they stand (protocol 11): neighbours, bridges, 802.1X,
 * VLANs, routers, prefixes, DHCPv6 servers and events; the model takes only
 * the answer to the newest request, whole. */
int psk_session_port(struct psk_session *s, struct psk_model *m);
/* FLOW (protocol 12; docs/apps/packetshark/FLOW.md §3): a page of flows (the
 * list's, or the map's when map is set: each kept by its own request), one
 * flow's detail and series, the flow a stored packet belongs to, the top
 * talkers and the services. The model takes only the newest request's
 * answer of each, whole. */
int psk_session_flows(struct psk_session *s, struct psk_model *m, const struct ppc_flow_query *q, bool map);
int psk_session_flow(struct psk_session *s, struct psk_model *m, uint32_t id);
int psk_session_flowof(struct psk_session *s, struct psk_model *m, uint32_t seq);
int psk_session_talkers(struct psk_session *s, struct psk_model *m, unsigned sort);
int psk_session_services(struct psk_session *s, struct psk_model *m);
/* The view with one flow's packets, both ways (the view's ninth word); a
 * flow_id of 0 is the view of psk_session_view_diag. */
int psk_session_view_flow(struct psk_session *s, uint32_t id, unsigned sort, uint8_t classes, const char *host,
                          uint16_t port, bool pinned, unsigned signals, unsigned diag, uint32_t flow_id);
/* An AIR capture on an adapter (protocol 8), and AIR's lists. */
int psk_session_capture_air(struct psk_session *s, const char *iface, enum ppc_keep keep, uint32_t limit_s,
                            const struct ppc_air_plan *plan);
int psk_session_air(struct psk_session *s, struct psk_model *m);
/* Mark this moment (N1.0): the helper answers with a `mark` line at once. */
int psk_session_mark(struct psk_session *s);
/* Ask for a mark's evidence as it stands; id 0 is the newest mark. The
 * answer comes whole, as the network intelligence's lists do. */
int psk_session_evid(struct psk_session *s, struct psk_model *m, uint32_t id);
/* A mark's comparisons (N1.2, protocol 7): id 0 the newest; pair 1 after
 * the mark against before it, 0 before it against its reference. */
int psk_session_intel(struct psk_session *s, struct psk_model *m, uint32_t id, unsigned pair);
/* Write the stopped capture to a file in the captures folder (M8). */
int psk_session_save(struct psk_session *s);
/* COMPARE (protocol 17): "look", "save" or "compare", and the place. */
int psk_session_ref(struct psk_session *s, const char *what, const char *place);
/* The same in a format (protocol 13, `save pcapng` or `save pcap`;
 * enum ppc_export_format): pcapng, SAVE's default, or classic pcap. */
int psk_session_save_format(struct psk_session *s, unsigned format);
/* EVIDENCE OUT (protocol 13; docs/apps/packetshark/EVIDENCE.md): the view's
 * expression ("" or "-" clears it), answered vexpr.ok or vexpr.bad for that
 * view id; what an export would hold (`xcount`); an export (`export`). The
 * model takes only the answer to the newest of each. The helper compiles
 * the expression and makes the file: the shell sends text and a spec. */
int psk_session_vexpr(struct psk_session *s, struct psk_model *m, uint32_t view_id, unsigned sort, const char *expr);
int psk_session_xcount(struct psk_session *s, struct psk_model *m, const struct ppc_export_spec *xs);
int psk_session_export(struct psk_session *s, struct psk_model *m, const struct ppc_export_spec *xs);
int psk_session_pin(struct psk_session *s, uint32_t seq, bool on);
/* RECORDER (protocol 14; docs/apps/packetshark/RECORDER.md; ADR-016
 * amendment 10): a capture that is also recorded to the card - HEADERS, not
 * promiscuous, always with a duration and a budget, so there is no word for
 * any other. A recording opened by its folder's name (never a path), and a
 * stretch of one read into a new helper's buffer; seq: a packet of the
 * recording to find again, 0 none. */
/* Before the start it belongs to: that capture is sent live (ADR-016
 * amendment 13). client NULL or "": no connection is known. */
/* Before psk_session_capture: that capture reads server names (amendment 16). */
int psk_session_names(struct psk_session *s);
int psk_session_live(struct psk_session *s, const char *token, const char *client, uint16_t cport, const char *server,
                     uint16_t sport);
int psk_session_record(struct psk_session *s, const char *iface, int promisc, enum ppc_cfilter cf, uint32_t limit_s,
                            uint32_t budget_mib, unsigned roll);
int psk_session_hopen(struct psk_session *s, const char *name);
int psk_session_hwindow(struct psk_session *s, const char *name, uint32_t from_ms, uint32_t to_ms, uint32_t seq);
/* The timeline of the recording this helper makes or has opened: its
 * columns, a page of a stretch's events and marks, its busiest flows. The
 * model takes only the newest request's answer of each, whole. */
int psk_session_hist(struct psk_session *s, struct psk_model *m, uint32_t from_ms, uint32_t to_ms, uint32_t cols);
int psk_session_hevents(struct psk_session *s, struct psk_model *m, uint32_t from_ms, uint32_t to_ms, uint32_t skip);
int psk_session_hflows(struct psk_session *s, struct psk_model *m, uint32_t from_ms, uint32_t to_ms);

/* For a destroyed app or a new capture: quit, SIGTERM, wait up to grace_ms,
 * SIGKILL, wait up to PSK_KILL_REAP_MS. Idle afterwards whatever happened. */
void psk_session_abandon(struct psk_session *s, int grace_ms);

bool psk_session_active(const struct psk_session *s);

/* $POCKETOS_CAPTURE_HELPER, else /usr/bin/pos-capture. */
const char *psk_session_helper_path(void);
/* $POCKETOS_CAPTURE_SOURCE, else the build's default: the simulator
 * captures synthetic traffic (PSK_SOURCE_DEFAULT), the device the
 * interface the user chose (NULL). */
const char *psk_session_default_source(void);

#endif
