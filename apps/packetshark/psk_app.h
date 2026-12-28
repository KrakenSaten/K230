/*
 * PacketShark's screen, inside the app (not an API): the state the sources
 * of the app share - psk_app.c (lifecycle, the poll, the actions),
 * ui/psk_live.c (LIVE: setup, live status, the error panel; the tabs and
 * the capture bar), ui/psk_list.c (PACKETS, M5), ui/psk_inspect.c (INSPECT,
 * M6) and ui/psk_sheets.c (the confirmations, the filter sheet and the saved
 * captures).
 *
 * Milestones M3 to M9 (docs/apps/PACKETSHARK.md): setup, START, live
 * counters, HOLD, STOP, the error state; the traffic graph and the protocol
 * distribution (M4); the packet list with its display filter and sort (M5);
 * the packet inspector and pins (M6); findings on LIVE, in the list, on its
 * rail and in the inspector (M7); SAVE and the saved captures (M8); the wide
 * shape of its own and the keys (M9).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_APP_H
#define PSK_APP_H

#include "app.h"
#include "pocketui.h"
#include "psk_air.h"
#include "psk_ev.h"
#include "psk_flow.h"
#include "psk_model.h"
#include "psk_net.h"
#include "psk_port.h"
#include "psk_rec.h"
#include "psk_remote.h"
#include "psk_ref.h"
#include "psk_saves.h"
#include "psk_session.h"
#include "psk_summary.h"
#include "psk_xout.h"

#include <stdbool.h>
#include <stdint.h>

#define PSK_POLL_MS 33
/* TURN NOW lets the display's turn go; the shell's restart comes within a
 * timer pass or two. Should it not come, the capture is held again. */
#define PSK_TURN_NOW_MS 1000
#define PSK_IFACE_POLL_MS 2000
#define PSK_IFACES 6
#define PSK_TAB_H 56 /* small navigation buttons inside a page (DS §59.6) */
#define PSK_BAR_H 64
#define PSK_GAP 8
#define PSK_PANEL_GAP 22
#define PSK_LIST_ROWS 16 /* the row pool: a portrait list shows 15 (DS §59.4) */
#define PSK_ROW_H 56     /* DS §59.6 */
#define PSK_FIELD_H 36   /* DS §59.6 */
#define PSK_HELD_REFRESH_MS 1000
/* A following list is repainted twice a second: at a busy rate every row
 * changes each time, and a repaint of the whole list is the costliest
 * frame the app draws (measured on Unit B, docs/apps/PACKETSHARK.md §9.4). */
#define PSK_FOLLOW_REFRESH_MS 500
/* The wide shape (M9, mockup 08, DS §59.7): the app's own top row, the list
 * and the inspector side by side, list rows of one line. Chosen from the
 * room, not from the orientation. */
#define PSK_WIDE_MIN_W 900
/* The top row in both shapes: the tabs, and wide also the back slab, MARK
 * and the capture's buttons. As high as the shell's own header: at 56 px
 * (4 to 5 mm on the panel) the owner's fingers missed on Unit A
 * (2026-12-16). Tall, what it has over PSK_TAB_H comes from the room above
 * it (layout()), so the pages stay where they were. */
#define PSK_TOP_H 72
/* Half the gap between two controls of the top row: each answers that far
 * beside itself, so the gap between two tabs is no dead strip. */
#define PSK_TOP_SIDE (PSK_GAP / 2)
/* The wide top row (DS §59.18): 92 px (10.5 mm) along the display's top
 * edge, its targets to the glass at both ends and PSK_TOP_REACH below it
 * (ui/psk_edge.c). No page in the wide shape starts what it shows higher
 * than PSK_PAGE_TOP_WIDE, so no control lies under that reach (a panel's
 * title reaches up into the padding, and takes no tap). */
#define PSK_TOP_H_WIDE 92
#define PSK_TOP_REACH 12
#define PSK_PAGE_TOP_WIDE PSK_TOP_REACH
#define PSK_TAB_W_WIDE 84
#define PSK_BACK_W 72
#define PSK_EDGES (1 + PSK_TAB_COUNT + 2 + 3) /* back, the tabs, MARK and the marks, the capture's buttons */
/* LIVE wide: the traffic beside what needs a look, the larger graph where
 * the body is wide enough for it. */
#define PSK_LIVE_BIG_W 1100
#define PSK_LIVE_BIG_LEFT_W 640
#define PSK_LW_CLASSES 4 /* the largest classes named under the strip */
#define PSK_LW_FLASH_MS 350
#define PSK_LW_QUIET_MS 5000 /* a finding's row flashes when it is counted again after this long */
#define PSK_ROW_H_WIDE 40
#define PSK_INSPECT_W 452
#define PSK_LIVE_LEFT_W 528
/* The rail's finding marks are asked for this often while packets arrive. */
#define PSK_MARKS_REFRESH_MS 1000
#define PSK_SAVES_ROWS 6
/* A start request's sheet refuses itself after this long (ADR-016 rule 1a). */
#define PSK_REQUEST_MS 60000
/* START on that sheet takes no tap for this long after the sheet appears:
 * a finger already on its way to something else is not an answer. */
#define PSK_REQUEST_SETTLE_MS 1500
/* A start from a phone waits this long at most for the old helper to go. */
#define PSK_REMOTE_GO_MS 5000
/* The header says a companion is reading for this long after the last
 * capture.status (ADR-016 rule 20). Whoever reads for a phone asks at
 * least this often while the phone reads, and not when it does not. */
#define PSK_READER_MS 5000
/* LIVE's diagnosis lines: DNS, TCP, and the way to the network overview
 * (M12.1). */
#define PSK_LIVE_DIAGS (PSK_DIAG_KINDS + 1)
/* The network overview (M12.1): its figures, the findings and devices it
 * has rows for, its four diagnosis lines, and how often it asks the helper
 * for its lists while it shows. */
#define PSK_NV_CELLS 4
#define PSK_NV_FINDS 8   /* the findings overview's rows (R4) */
#define PSK_NV_DIAGS 4
#define PSK_NV_HOSTS 8
#define PSK_NV_AIR 10  /* NEARBY's access points and stations, each (protocol 8) */
#define PSK_NET_REFRESH_MS 1000
/* PORT (protocol 11, DS §59.14): its events' rows, its neighbours' and its
 * IPv6 routers'; the hero's port id in HERO_48 where it fits. Its lists are
 * asked for at the network overview's beat, PSK_NET_REFRESH_MS. */
#define PSK_PT_FINDS 8
#define PSK_PT_NBRS PPC_PORT_WIRE_NBRS
#define PSK_PT_RTRS 4
#define PSK_PT_TILE_H 88
/* Marks and their evidence (N1.0): MARK's strip on LIVE; how often a mark's
 * evidence is asked for while its page shows - each second while the window
 * after the mark is filling, then only for what the buffer still holds of
 * its packets; how long a tap on MARK waits for its evidence before the
 * page opens without it, and for the helper's word at all. */
#define PSK_MARK_H 56
#define PSK_EV_REFRESH_MS 1000
#define PSK_EV_SLOW_MS 5000
#define PSK_MARK_OPEN_MS 400
#define PSK_MARK_WAIT_MS 1500
#define PSK_CLIENT_TEXT 28
#define PSK_TOKEN_TEXT 33
/* EVIDENCE OUT (docs/apps/packetshark/EVIDENCE.md §4, DS §59.16): the
 * CAPTURES page's rows (the newest files), the EXPORT sheet's lines, the
 * filter sheet's quick terms and its three filters. */
#define PSK_CAP_ROWS 16
#define PSK_XS_HOLDS 5
#define PSK_XS_PRIV 3
#define PSK_XS_WHERE 2
#define PSK_XS_OUT 3
#define PSK_FS_TERMS PSK_XO_TERMS
/* RECORDER (protocol 14; docs/apps/packetshark/RECORDER.md §6, DS §59.17):
 * the timeline's lists a page at a time, its notes and figures; how often a
 * running recording's is asked for again while it shows, and how long an
 * answer is waited for. */
#define PSK_TL_EVTS 8
#define PSK_TL_FLOWS 6
#define PSK_TL_NOTES 4
#define PSK_TL_THEN 4
#define PSK_TL_REFRESH_MS 10000
#define PSK_TL_WAIT_MS 1000
#define PSK_TL_CHART_COLS PPC_HIST_COLS
#define PSK_RS_LINES 3
#define PSK_FS_FILTERS 3

/* The pages (R4, PORT, FLOW): LIVE, PORT, NETWORK, FLOWS and PACKETS have a
 * tab each, in that order on the screen; INSPECT is PACKETS' second page in
 * the tall shape (its tab stays PACKETS) and lies beside the list in the
 * wide one. PORT and FLOWS have no tab on an AIR capture. The values keep
 * their order before R4, PORT and FLOWS are appended (the test seams
 * "tab0".."tab5" follow them). */
enum psk_tab {
    PSK_TAB_LIVE = 0,
    PSK_TAB_PACKETS,
    PSK_TAB_INSPECT,
    PSK_TAB_NETWORK,
    PSK_TAB_PORT,
    PSK_TAB_FLOWS,
    PSK_TAB_COUNT
};

/* FLOWS (protocol 12; docs/apps/packetshark/FLOW.md §5, DS §59.15): its
 * segments, the rows of its lists, and the flow sheet's timeline. */
enum psk_flow_seg { PSK_FSEG_CONV = 0, PSK_FSEG_TALK, PSK_FSEG_SVC, PSK_FSEGS };
#define PSK_FL_ROWS PPC_FLOW_WIRE_ROWS
#define PSK_FL_TALK PPC_FLOW_WIRE_TALKERS
#define PSK_FL_SVC PPC_FLOW_WIRE_SVC
#define PSK_FL_MAP_H 360      /* the map's own height, portrait */
#define PSK_FL_MAP_H_WIDE 306 /* and in the wide shape's left column */
#define PSK_FL_SEG_H 56       /* a segment: a navigation row (DS §59.1) */
#define PSK_FL_ROW_H 64       /* a list's row: a finger's target */
#define PSK_FL_SPARK_H 44     /* a direction's last minute */

/* Where a way to packets was taken from (R4), so Back returns there as it
 * was: the page, the sheet it had open, how far it was scrolled, and the
 * list as the person had it before the way filtered it. One level: a new
 * way replaces it, and a tab tapped forgets it. */
struct psk_origin {
    bool set;
    bool at_inspect;      /* the way opened INSPECT itself, not the list */
    enum psk_tab tab;     /* LIVE, PORT or NETWORK */
    int sheet;            /* the diagnosis sheet open then (its kind), -1 none */
    struct ppc_evt_net_event ev; /* PSK_DIAG_FINDING's event */
    char mac[PPC_MAC_TEXT];      /* PSK_DIAG_DEVICE's device */
    struct psk_port_ref port_ref; /* PSK_DIAG_PORT's tile, event, neighbour or router */
    int32_t scroll;       /* the page's scroll */
    int32_t sheet_scroll; /* the sheet's */
    uint8_t classes;      /* the list as it was */
    char host[PPC_HOST_TEXT];
    uint16_t port;
    bool pinned;
    uint8_t sigmask;
    uint8_t diagf;
    uint8_t sort;
    bool follow;
    uint32_t top_seq;
    uint32_t sel_seq;
    /* FLOW (protocol 12): the list's flow criterion as it was, the flow
     * sheet open then (its flow, 0 none), and FLOWS' own list as it was
     * when the way led to FLOWS itself (to_flows: a device's or a router's
     * flows), so Back from FLOWS returns to the sheet it came from. */
    uint32_t flowf;
    char flowf_words[128];
    uint32_t fw_id;
    bool to_flows;
    uint8_t fl_seg;
    char fl_host[PPC_HOST_TEXT];
    /* EVIDENCE OUT (protocol 13): the display filter's expression as it was,
     * which a way to packets lets go and Back puts back */
    char vexpr[PPC_EXPR_LINE];
};

/* The EXPORT sheet (EVIDENCE OUT, ui/psk_xsheet.c): what it holds now, and
 * its objects, kept on a screen of their own while it does not show. */
struct psk_xsui {
    lv_obj_t *park;
    lv_obj_t *sheet;
    lv_obj_t *title;
    lv_obj_t *head;
    lv_obj_t *detail;
    lv_obj_t *warn;
    lv_obj_t *note;
    lv_obj_t *scopes;
    lv_obj_t *scope[PSK_XO_SCOPES];
    lv_obj_t *scope_word[PSK_XO_SCOPES];
    lv_obj_t *fmt[PPC_XF_COUNT];
    lv_obj_t *fmt_word[PPC_XF_COUNT];
    lv_obj_t *fmt_sub;
    lv_obj_t *tables_cap;
    lv_obj_t *tables;
    lv_obj_t *table[PPC_XT_COUNT];
    lv_obj_t *table_word[PPC_XT_COUNT];
    lv_obj_t *table_sub;
    lv_obj_t *holds[PSK_XS_HOLDS];
    lv_obj_t *priv[PSK_XS_PRIV];
    lv_obj_t *where[PSK_XS_WHERE];
    lv_obj_t *outcome;
    lv_obj_t *out[PSK_XS_OUT];
    lv_obj_t *to_caps;        /* written: a slab to CAPTURES */
    lv_obj_t *to_caps_text;
    lv_obj_t *close;
    lv_obj_t *go;             /* EXPORT, the primary */
    int32_t line_h;           /* the value role's line when it was painted */
    uint8_t phase_seen;       /* the export's phase last painted (enum psk_xp) */
    struct psk_xo_sheet x;
    bool counted;             /* `spec` was asked to be counted */
    struct ppc_export_spec spec;
};

/* CAPTURES (EVIDENCE OUT, ui/psk_captures.c): LIVE's face that lists the
 * captures folder, kept on a screen of its own while it does not show; and
 * a file's sheet over it. */
/* COMPARE's sheet (ui/psk_refview.c). */
#define PSK_REF_LINES 16
struct psk_refui {
    lv_obj_t *park;
    lv_obj_t *sheet;
    lv_obj_t *title;
    lv_obj_t *note;
    lv_obj_t *row[PSK_REF_LINES];
    lv_obj_t *tag[PSK_REF_LINES];
    lv_obj_t *text[PSK_REF_LINES];
    lv_obj_t *why[PSK_REF_LINES];
    lv_obj_t *chev[PSK_REF_LINES];
    lv_obj_t *keep_box;
    lv_obj_t *field;
    lv_obj_t *keep;
    lv_obj_t *kept_note;
    lv_obj_t *keeps;
    lv_obj_t *close;
    bool toned[PSK_REF_LINES];
    struct psk_ref_line line[PSK_REF_LINES];
    unsigned n;
    struct psk_file file[PSK_REF_LINES]; /* the places that have one */
    uint8_t order[PSK_REF_LINES];        /* the file each line is */
    int nfile;
    char place[PPC_REF_PLACE];   /* compared with; "" the places show */
    char replace[PPC_REF_PLACE]; /* asked about: a second tap replaces it */
    char code[16];
    const char *said;            /* what KEEP came to: a code, "" nothing */
    bool keeping;
    bool kept;                   /* CAPTURES has a new file */
};

struct psk_capui {
    lv_obj_t *park;
    lv_obj_t *page;
    lv_obj_t *title;
    lv_obj_t *close;
    lv_obj_t *cols;
    lv_obj_t *l;
    lv_obj_t *r;
    lv_obj_t *head;
    lv_obj_t *free;
    lv_obj_t *said;           /* what a DELETE could not do (RECORDER) */
    lv_obj_t *shows;
    lv_obj_t *show[PSK_FILES_SHOWS];
    lv_obj_t *show_word[PSK_FILES_SHOWS];
    lv_obj_t *note;
    lv_obj_t *none;
    lv_obj_t *more;
    lv_obj_t *row[PSK_CAP_ROWS];
    lv_obj_t *row_when[PSK_CAP_ROWS];
    lv_obj_t *row_what[PSK_CAP_ROWS];
    int32_t line_h;
    /* a file's sheet */
    lv_obj_t *s_park;
    lv_obj_t *sheet;
    lv_obj_t *s_title;
    lv_obj_t *s_name;
    lv_obj_t *s_when;
    lv_obj_t *s_what;
    lv_obj_t *s_opens;
    lv_obj_t *s_leaves;
    lv_obj_t *s_note;
    lv_obj_t *s_open;
    lv_obj_t *s_export;
    lv_obj_t *s_delete;
    lv_obj_t *s_close;
    struct psk_file file;     /* the file the sheet shows */
};

/* FLOWS' objects (ui/psk_flowview.c, ui/psk_flowmap.c): the page, kept on a
 * screen of its own while it does not show, and the flow sheet. */
struct psk_flowui {
    lv_obj_t *park;      /* a screen that is never loaded */
    lv_obj_t *empty;     /* FLOWS without a capture */
    lv_obj_t *cols;
    lv_obj_t *l;
    lv_obj_t *r;
    /* TRAFFIC MAP: the headline figures, the map, its caption and legend */
    lv_obj_t *hero;
    lv_obj_t *active;
    lv_obj_t *active_cap;
    lv_obj_t *rate;
    lv_obj_t *rate_cap;
    lv_obj_t *line;
    lv_obj_t *map;       /* ui/psk_flowmap.c, a custom-draw object */
    lv_obj_t *node[PSK_MAP_NODES];      /* each a finger's target: FLOWS of that address */
    lv_obj_t *node_label[PSK_MAP_NODES];
    char node_addr[PSK_MAP_NODES][PPC_ADDR_TEXT]; /* each node's address whole (its label may be cut) */
    /* What the finger pressed: the map's nodes, the conversations and the
     * talkers are ordered again each second, and a tap opens what was under
     * the finger when it went down, not what came to its place since. */
    lv_obj_t *press_obj;
    char press_addr[PPC_ADDR_TEXT];
    struct ppc_evt_flow_row press_row;
    lv_obj_t *mapbox;    /* the map and its foot: in the panel, or on the full screen */
    lv_obj_t *map_cap;
    lv_obj_t *full_btn;  /* EXPAND: the map on the full screen */
    lv_obj_t *full_close;
    lv_obj_t *full;      /* the full screen: over the whole frame, as a sheet */
    lv_obj_t *full_head;
    lv_obj_t *full_line; /* the capture's state (ADR-016 rule 13) and the headline */
    lv_obj_t *legend;
    lv_obj_t *legend_word[PPC_CLASS_COUNT];
    /* the segments */
    lv_obj_t *segs;
    lv_obj_t *seg[PSK_FSEGS];
    lv_obj_t *seg_label[PSK_FSEGS];
    bool seg_on[PSK_FSEGS];
    /* CONVERSATIONS */
    lv_obj_t *conv;
    lv_obj_t *sorts;
    lv_obj_t *sort[PSK_FSORTS];
    lv_obj_t *sort_word[PSK_FSORTS];
    lv_obj_t *filts;
    lv_obj_t *filt[PSK_FFILTS];
    lv_obj_t *filt_word[PSK_FFILTS];
    int8_t sort_lit;
    int8_t filt_lit;
    lv_obj_t *only;      /* the list filtered to an address: a slab that clears it */
    lv_obj_t *only_text;
    lv_obj_t *list_none;
    lv_obj_t *row[PSK_FL_ROWS];
    lv_obj_t *row_bar[PSK_FL_ROWS];
    lv_obj_t *row_title[PSK_FL_ROWS];
    lv_obj_t *row_fig[PSK_FL_ROWS];
    uint32_t row_id[PSK_FL_ROWS];
    lv_obj_t *pager;
    lv_obj_t *prev;
    lv_obj_t *next;
    lv_obj_t *page_text;
    /* TALKERS */
    lv_obj_t *talk;
    lv_obj_t *talk_none;
    lv_obj_t *trow[PSK_FL_TALK];
    lv_obj_t *trow_l1[PSK_FL_TALK];
    lv_obj_t *trow_l2[PSK_FL_TALK];
    lv_obj_t *trow_out[PSK_FL_TALK];
    lv_obj_t *trow_in[PSK_FL_TALK];
    /* SERVICES */
    lv_obj_t *svc;
    lv_obj_t *svc_none;
    lv_obj_t *srow[PSK_FL_SVC];
    lv_obj_t *srow_l1[PSK_FL_SVC];
    lv_obj_t *srow_tag[PSK_FL_SVC]; /* its kind: INFERRED, or SEEN for ICMP and IP */
    lv_obj_t *srow_l2[PSK_FL_SVC];
    lv_obj_t *srow_bar[PSK_FL_SVC];
    /* WHAT THIS CAN AND CANNOT TELL */
    lv_obj_t *limits;
    int32_t line_h;      /* the value role's line when the page was last painted (a text size changed) */
    int64_t paint_s;     /* the capture's second it was last painted for */

    /* the flow sheet: tall, over the page it was opened from; wide, over
     * FLOWS' right column, the map beside it */
    lv_obj_t *sheet;
    lv_obj_t *s_title;
    lv_obj_t *s_sub;
    lv_obj_t *s_wait;
    lv_obj_t *s_body;
    lv_obj_t *s_end[2];
    lv_obj_t *s_end_addr[2];
    lv_obj_t *s_end_role[2];
    lv_obj_t *s_end_why[2];
    lv_obj_t *s_svc;
    lv_obj_t *s_svc_text;
    lv_obj_t *s_svc_why;
    lv_obj_t *s_name;
    lv_obj_t *s_name_text;
    lv_obj_t *s_name_why;
    lv_obj_t *s_name_chev;
    lv_obj_t *s_dir_cap[2];
    lv_obj_t *s_dir_fig[2];
    lv_obj_t *s_dir_bar[2];  /* bytes each way */
    lv_obj_t *s_pkt_bar[2];  /* packets each way */
    lv_obj_t *s_spark_panel;
    lv_obj_t *s_spark[2];    /* ui/psk_flowmap.c: the last minute, each way */
    lv_obj_t *s_spark_dir[2]; /* which way, over each */
    lv_obj_t *s_spark_cap;
    lv_obj_t *s_tl_panel;
    lv_obj_t *s_tl[PSK_FLOW_TL];
    lv_obj_t *s_tl_text[PSK_FLOW_TL];
    lv_obj_t *s_tl_chev[PSK_FLOW_TL];
    lv_obj_t *s_state;
    lv_obj_t *s_state_why;
    lv_obj_t *s_partial;
    lv_obj_t *s_marks;
    lv_obj_t *s_first;
    lv_obj_t *s_first_text;
    lv_obj_t *s_last;
    lv_obj_t *s_last_text;
    lv_obj_t *s_all;
    lv_obj_t *s_all_text;
    lv_obj_t *s_export;      /* EVIDENCE OUT: EXPORT… this flow, a stopped capture's */
    lv_obj_t *s_export_title;
    lv_obj_t *s_export_text;
    lv_obj_t *s_limits;
    lv_obj_t *s_close;
    struct psk_flow_sheet words; /* what the sheet shows now */
};

/* RECORDER on LIVE (ui/psk_recview.c): setup's row, its sheet - on a screen
 * of its own while it does not show - and the RECORDING panel. */
struct psk_recui {
    lv_obj_t *row;            /* setup: Record to the card */
    lv_obj_t *row_key;
    lv_obj_t *row_val;
    lv_obj_t *row_chev;
    /* the sheet */
    lv_obj_t *park;
    lv_obj_t *sheet;
    lv_obj_t *card;
    lv_obj_t *headrow;        /* the title, and when wide the two buttons */
    lv_obj_t *btns;
    lv_obj_t *cols;
    lv_obj_t *l;              /* what is chosen */
    lv_obj_t *r;              /* what that means */
    lv_obj_t *until;
    lv_obj_t *dur[PSK_REC_DURS];
    lv_obj_t *dur_word[PSK_REC_DURS];
    lv_obj_t *bud[PSK_REC_BUDGETS];
    lv_obj_t *bud_word[PSK_REC_BUDGETS];
    lv_obj_t *room;
    lv_obj_t *taken;
    lv_obj_t *full[PPC_REC_FULLS];
    lv_obj_t *full_word[PPC_REC_FULLS];
    lv_obj_t *full_sub;
    lv_obj_t *rate[PSK_REC_RATES];
    lv_obj_t *lasts[PSK_REC_RATES];
    lv_obj_t *lasts_head;
    lv_obj_t *lasts_note;
    lv_obj_t *holds[PSK_RS_LINES];
    lv_obj_t *where[PSK_RS_LINES];
    lv_obj_t *runs;
    lv_obj_t *off;            /* KEEP OFF, TURN OFF */
    lv_obj_t *on;             /* TURN ON, DONE: the primary */
    int32_t line_h;
    uint64_t free_bytes;      /* the card's, read when the sheet opens */
    bool free_known;
    /* LIVE's panel */
    lv_obj_t *panel;
    lv_obj_t *figures;
    lv_obj_t *hero;
    lv_obj_t *hero_cap;
    lv_obj_t *size;
    lv_obj_t *size_cap;
    lv_obj_t *track;          /* how far into its duration: a bar of the accent on its track */
    lv_obj_t *fill;
    lv_obj_t *line[PSK_REC_PANEL_LINES];
    lv_obj_t *go;             /* the way to the timeline, a finger's slab */
    lv_obj_t *go_sub;
    int32_t panel_line_h;
};

/* The timeline (ui/psk_timeline.c), a face of LIVE, kept on a screen of its
 * own while it does not show; what it shows, and what it is of. */
enum psk_tl_src {
    PSK_TL_NONE = 0,
    PSK_TL_SESSION, /* the recording this helper makes, or has just ended */
    PSK_TL_STORED,  /* a recording from CAPTURES: a helper that opened it, no packet */
    PSK_TL_WINDOW   /* the same, with a stretch of it in the buffer */
};
struct psk_tlui {
    lv_obj_t *park;
    lv_obj_t *page;
    lv_obj_t *headrow;
    lv_obj_t *title;
    lv_obj_t *close;
    lv_obj_t *head;
    lv_obj_t *note[PSK_TL_NOTES];
    lv_obj_t *chart_box;
    lv_obj_t *chart_panel;
    lv_obj_t *zooms;
    lv_obj_t *zoom[PSK_RZOOMS];
    lv_obj_t *zoom_word[PSK_RZOOMS];
    lv_obj_t *chart_row;
    lv_obj_t *chart;          /* ui/psk_tlgraph.c, a custom-draw object */
    lv_obj_t *scale[3];
    lv_obj_t *axis;
    lv_obj_t *tick[PSK_REC_TICKS];
    lv_obj_t *classes;        /* the protocols in view, each in its hue */
    lv_obj_t *legend;
    lv_obj_t *leg[PSK_RLEGENDS];
    lv_obj_t *leg_word[PSK_RLEGENDS];
    lv_obj_t *cls_word[PPC_CLASS_COUNT];
    lv_obj_t *cols;
    lv_obj_t *l;              /* the moment */
    lv_obj_t *r;              /* its lists */
    lv_obj_t *r2;             /* the flows, beside the events when wide */
    lv_obj_t *cursor_row;
    lv_obj_t *prev;
    lv_obj_t *next;
    lv_obj_t *when;
    lv_obj_t *into;
    lv_obj_t *then_panel;
    lv_obj_t *facts;          /* the state, the figures, the losses */
    lv_obj_t *act;            /* OPEN THESE PACKETS and its note: under them, or beside them when wide */
    lv_obj_t *state;
    lv_obj_t *state_text;
    lv_obj_t *then[PSK_TL_THEN];
    lv_obj_t *open;
    lv_obj_t *open_note;
    lv_obj_t *evt_panel;
    lv_obj_t *evt_head;
    lv_obj_t *evt[PSK_TL_EVTS];
    lv_obj_t *evt_when[PSK_TL_EVTS];
    lv_obj_t *evt_title[PSK_TL_EVTS];
    lv_obj_t *evt_sub[PSK_TL_EVTS];
    lv_obj_t *evt_chev[PSK_TL_EVTS];
    lv_obj_t *near;           /* none in the stretch: a slab to the nearest */
    lv_obj_t *near_text;
    lv_obj_t *pager;
    lv_obj_t *evt_prev;
    lv_obj_t *evt_next;
    lv_obj_t *flow_panel;
    lv_obj_t *flow_note;
    lv_obj_t *flow[PSK_TL_FLOWS];
    lv_obj_t *flow_bar[PSK_TL_FLOWS];
    lv_obj_t *flow_l1[PSK_TL_FLOWS];
    lv_obj_t *flow_l2[PSK_TL_FLOWS];
    lv_obj_t *limits;
    int32_t line_h;
    int64_t paint_s;          /* the recording's second the head was last painted for */

    /* what it is of */
    bool view;                /* the timeline is what LIVE shows */
    uint8_t src;              /* enum psk_tl_src */
    char name[PPC_REC_NAME];
    /* what it shows: kept while a stretch is open, so Back returns to it */
    struct psk_rec_view v;
    uint32_t at_ms;           /* the cursor */
    bool placed;              /* the cursor has its first place */
    uint32_t from_ms;         /* the stretch it chooses */
    uint32_t to_ms;
    uint32_t evt_first;       /* the events' page */
    struct ppc_evt_hist_evt press; /* the line under the finger when it went down */
    uint32_t drag_was;        /* the cursor before a finger moved it */
    bool dragging;
    /* what is asked of the helper, and when */
    bool ready;               /* the helper has the recording: the timeline can be asked for */
    bool hist_due;
    bool hist_asked;
    int64_t hist_ms;
    bool detail_due;
    bool detail_asked;
    int64_t detail_ms;
    /* opening: a helper that is to be told `hopen` or `hwindow` once it has
     * said hello, and the stretch it reads */
    bool pending;
    bool opening;             /* a stretch is being read */
    uint32_t open_from;
    uint32_t open_to;
    uint32_t open_seq;        /* the event's packet to find again, 0 none */
    char note_text[PSK_REC_LINE]; /* why a stretch was not opened */
};

/* What LIVE shows. */
enum psk_view { PSK_VIEW_SETUP = 0, PSK_VIEW_LIVE, PSK_VIEW_ERROR };

enum psk_sheet {
    PSK_SHEET_NONE = 0,
    PSK_SHEET_FULL,     /* stored bytes FULL: confirm */
    PSK_SHEET_AIR,      /* an AIR capture: what monitor mode sees (ADR-016 amendment 4, rule 22) */
    PSK_SHEET_MIRROR,   /* a MIRROR capture: switch, cable, what is taken in (amendment 12, rule 46) */
    PSK_SHEET_LIVE,     /* a computer asks for a capture to be sent to it: START or REFUSE (amendment 13, rule 92) */
    PSK_SHEET_NOLIMIT,  /* no time limit: confirm */
    PSK_SHEET_DISCARD,  /* DISCARD: its packets go */
    PSK_SHEET_NEW,      /* NEW CAPTURE: its packets go */
    PSK_SHEET_LEAVE,    /* Back with packets in memory */
    PSK_SHEET_SAVE,     /* SAVE: where the file goes and who can read it (ADR-016 rule 16) */
    PSK_SHEET_DELETE,   /* delete one saved capture (ADR-016 rule 10) */
    PSK_SHEET_REQUEST,  /* a companion asks for a capture: START or REFUSE (ADR-016 rule 1a) */
    PSK_SHEET_TURN,     /* the display is asked to turn while packets are in memory: KEEP CAPTURE or TURN NOW */
    PSK_SHEET_STRETCH,  /* RECORDER: a stretch of the recording in place of the capture in memory */
};

/* What a window was last asked to be anchored at, so its answer can put the
 * anchor at the top of the list. */
enum psk_jump { PSK_JUMP_NONE = 0, PSK_JUMP_SEQ, PSK_JUMP_RANK, PSK_JUMP_TIME };

/* The capture bar's buttons, by what they do. */
enum psk_action {
    PSK_ACT_NONE = 0,
    PSK_ACT_START,
    PSK_ACT_FILTER,
    PSK_ACT_HOLD,
    PSK_ACT_RESUME,
    PSK_ACT_STOP,
    PSK_ACT_SAVE,
    PSK_ACT_NEW,
    PSK_ACT_DISCARD,
    PSK_ACT_LIVE,       /* PACKETS: back to the newest packets (FOLLOW on) */
    PSK_ACT_FILTER_BY,  /* INSPECT: filter on the selected field */
    PSK_ACT_EXPORT,     /* PACKETS of a stopped capture: EXPORT… the packets shown (EVIDENCE OUT) */
    PSK_ACT_TIMELINE,   /* LIVE once a recording has ended: its timeline (RECORDER) */
};

/* Stop-after choices, minutes; 0 is no limit. */
#define PSK_LIMITS 4
extern const uint32_t psk_limit_min[PSK_LIMITS];

struct psk_iface {
    char name[PPC_IFACE_MAX];
    bool wifi;
    bool synthetic;
    bool up;
    bool carrier;
    bool air;            /* a Wi-Fi adapter verified for monitor mode: offered as AIR (protocol 8) */
    bool stale;          /* AIR: psk-mon0 left by a tuner killed outright; a capture recovers it */
    char ipv4[20];
    char ssid[48]; /* Wi-Fi: the joined network's display text from netd, or empty */
};

struct psk_ifrow {
    lv_obj_t *row;
    lv_obj_t *name;
    lv_obj_t *sub;
    lv_obj_t *chip;
};

/* One row of the list's pool (DS §59.6: two Mono 14 lines in 56 px). */
struct psk_listrow {
    lv_obj_t *row;
    lv_obj_t *bar;   /* the 4 px class bar */
    lv_obj_t *time;
    lv_obj_t *dir;
    lv_obj_t *word;
    lv_obj_t *addr;
    lv_obj_t *len;
    lv_obj_t *gap;
    lv_obj_t *info;
    lv_obj_t *pin;
    uint32_t seq;    /* 0: shows nothing */
    bool selected;   /* the selected outline is on (applied only on a change) */
};

struct psk_layerrow {
    lv_obj_t *row;
    lv_obj_t *bar;
    lv_obj_t *tri;
    lv_obj_t *name;
    lv_obj_t *summary;
    lv_obj_t *fields; /* the column its fields go in */
    lv_obj_t *finding; /* the packet's findings about this layer (M7) */
    lv_obj_t *detail;  /* what the DNS and TCP diagnosis says of it (M11.1) */
};

struct psk_fieldrow {
    lv_obj_t *row;
    lv_obj_t *name;
    lv_obj_t *value;
    bool selected;
};

#define PSK_OPTS 6
/* capture.live_status's words */
enum psk_lv { PSK_LV_NONE = 0, PSK_LV_SHOWN, PSK_LV_RUNNING, PSK_LV_REFUSED, PSK_LV_TIMEOUT, PSK_LV_FAILED };
#define PSK_OPT_PORT 3 /* PORT VIEW or MIRROR, where MIRROR is offered (psk_promisc.h) */
#define PSK_OPT_STAY 4 /* KEEP RUNNING WHEN I LEAVE */
#define PSK_OPT_NAMES 5 /* SERVER NAMES (ADR-016 amendment 16) */

struct psk_app {
    lv_obj_t *frame;
    struct pocketui_layout_guard guard;
    bool relayout;

    /* the shape (M9) */
    bool wide;           /* the top row of its own, list and inspector side by side */
    bool shaped;         /* psk_shape() has run for `wide` */
    bool back_pending;   /* the app's own back slab was tapped */
    bool key_nav;        /* the inspected packet was last moved by a key */
    int row_h;           /* a list row: PSK_ROW_H, PSK_ROW_H_WIDE when wide */
    int32_t root_pad_top; /* the body's own top padding, given back in the tall shape */
    int32_t top_inset_l; /* the top row's own insets at the display's top edge */
    int32_t top_inset_r;
    lv_obj_t *top;       /* the row holding the tabs (and, wide, back, status and bar) */
    lv_obj_t *back;       /* wide: the back slab, first in the top row */
    struct {              /* wide: the top row's targets (ui/psk_edge.c) */
        lv_obj_t *box;
        lv_obj_t *hit[PSK_EDGES];
        lv_obj_t *bar[PSK_EDGES]; /* lit under the row while pressed */
        lv_obj_t *ctl[PSK_EDGES]; /* the control each answers for, NULL none */
        int at;                   /* the one pressed, -1 none */
    } edge;
    struct {              /* LIVE in the wide shape (DS §59.18) */
        bool big;                 /* the larger graph fits */
        lv_obj_t *head;           /* the rate's row */
        lv_obj_t *thr;            /* THROUGHPUT, tall */
        lv_obj_t *totals;         /* packets and bytes, wide */
        lv_obj_t *band;           /* the graph and its scale */
        lv_obj_t *scale[4];
        lv_obj_t *axis;
        lv_obj_t *session;        /* SESSION, tall */
        lv_obj_t *strip;          /* the classes' shares, in one strip */
        lv_obj_t *cls[PSK_LW_CLASSES];
        lv_obj_t *cls_text[PSK_LW_CLASSES];
        int8_t cls_of[PSK_LW_CLASSES]; /* the class each names, -1 none */
        lv_obj_t *more;
        lv_obj_t *more_text;
        uint16_t share[PPC_CLASS_COUNT]; /* permille, as drawn */
        lv_obj_t *buf;            /* the buffer's line */
        lv_obj_t *buf_text;
        lv_obj_t *buf_bar;
        lv_obj_t *buf_drop;
        uint16_t fill;            /* permille, as drawn */
        lv_obj_t *look;           /* NEEDS A LOOK */
        lv_obj_t *look_text;
        lv_obj_t *look_quiet;
        uint64_t sig_was[PPC_SIGNAL_COUNT];
        int64_t sig_rise_ms[PPC_SIGNAL_COUNT];
        int64_t sig_off_ms[PPC_SIGNAL_COUNT]; /* when its flash ends, 0 none */
    } lw;
    lv_obj_t *tabs;
    lv_obj_t *status_row;
    lv_obj_t *content;
    lv_obj_t *live_l;
    lv_obj_t *live_r;
    lv_obj_t *setup_l;
    lv_obj_t *setup_r;

    /* tabs and pages */
    lv_obj_t *tab[PSK_TAB_COUNT];
    lv_obj_t *tab_label[PSK_TAB_COUNT];
    lv_obj_t *tab_rule[PSK_TAB_COUNT];
    lv_obj_t *page[PSK_TAB_COUNT];
    enum psk_tab cur;

    /* LIVE: the status row and the banner, on every view */
    lv_obj_t *chip;
    lv_obj_t *status_text;
    lv_obj_t *elapsed;
    lv_obj_t *banner;
    lv_obj_t *banner_label;

    /* LIVE: setup */
    lv_obj_t *setup;
    lv_obj_t *if_panel;
    struct psk_ifrow ifrow[PSK_IFACES];
    lv_obj_t *if_none;
    lv_obj_t *opt_row[PSK_OPTS];
    lv_obj_t *opt_val[PSK_OPTS];
    lv_obj_t *opt_key[PSK_OPTS];
    lv_obj_t *priv_text; /* the PRIVACY panel: Ethernet's words or AIR's */

    /* LIVE: capturing, held, stopped */
    lv_obj_t *live;
    lv_obj_t *traffic;   /* the TRAFFIC panel (M4) */
    lv_obj_t *rate;
    lv_obj_t *throughput;
    lv_obj_t *graph;     /* ui/psk_graph.c */
    lv_obj_t *readout;
    lv_obj_t *protos;    /* the PROTOCOLS panel (M4) */
    lv_obj_t *proto_cell[PPC_CLASS_COUNT];
    lv_obj_t *proto_swatch[PPC_CLASS_COUNT];
    lv_obj_t *proto_word[PPC_CLASS_COUNT];
    lv_obj_t *proto_rate[PPC_CLASS_COUNT];
    lv_obj_t *proto_share[PPC_CLASS_COUNT];
    lv_obj_t *proto_bar[PPC_CLASS_COUNT];
    lv_obj_t *proto_paint;
    bool proto_rate_below; /* each rate on a line of its own under its word (DS §46.5) */
    lv_obj_t *cell[4];   /* PACKETS, BYTES, DROPPED, BUFFER */
    bool cells_two_by_two; /* SESSION's figures two by two, as they do not fit four in a line */
    bool sig_words_wrap;   /* tall: the findings' words on two lines, as one does not fit its cell */
    bool fit_due;          /* LIVE's fits to be made again once it is shown: its shape or the text
                            * size changed, which a quiet capture would not repaint */
    bool state_due;        /* the same for the state's line, on every view (the wide top row) */
    uint8_t top_closed;       /* the wide top row closed up so the state's chip stays whole (psk_live.c) */
    lv_obj_t *later;     /* what leaving does to the capture */
    lv_obj_t *send_row;  /* a live capture's account: sent, and not sent */
    lv_obj_t *send_val;
    lv_obj_t *stay_row;  /* and the choice of it, while it runs (ADR-016 amendment 11, rule 72) */
    lv_obj_t *stay_val;
    lv_obj_t *signals;   /* the SIGNALS panel (M7) */
    lv_obj_t *sig_cell[PPC_SIGNAL_COUNT];
    lv_obj_t *sig_val[PPC_SIGNAL_COUNT];
    lv_obj_t *sig_word[PPC_SIGNAL_COUNT];
    lv_obj_t *diag_box;                  /* the two below: in SIGNALS, or (wide) under TRAFFIC */
    lv_obj_t *diag_row[PSK_LIVE_DIAGS];  /* the DNS and TCP diagnosis on SIGNALS (M11.1), */
    lv_obj_t *diag_sev[PSK_LIVE_DIAGS];  /* and the network's line (M12.1) */
    lv_obj_t *diag_word[PSK_LIVE_DIAGS]; /* their words: NETWORK becomes NEARBY for AIR */
    lv_obj_t *diag_text[PSK_LIVE_DIAGS];
    /* PORT's line (protocol 11), first among them: from the identity and the
     * totals alone, a tap to the PORT tab; not on an AIR capture */
    lv_obj_t *port_row;
    lv_obj_t *port_sev;
    lv_obj_t *port_text;
    /* FLOWS' line (protocol 12), after PORT's: from the totals alone, a tap
     * to the FLOWS tab; not on an AIR capture */
    lv_obj_t *flow_row;
    lv_obj_t *flow_text;
    /* the session summary (R1.1): on LIVE above its panels once the capture
     * has stopped; its lines from psk_summary() */
    lv_obj_t *summary;
    lv_obj_t *sum_row[PSK_SUM_LINES];   /* R4: a line with somewhere to go takes a tap */
    lv_obj_t *sum_chev[PSK_SUM_LINES];
    lv_obj_t *sum_cap[PSK_SUM_LINES];
    lv_obj_t *sum_text[PSK_SUM_LINES];
    /* EVIDENCE OUT: under the summary, its two ways on, EXPORT… (the whole
     * capture or a part) and CAPTURES (the folder) */
    lv_obj_t *sum_ways;
    lv_obj_t *sum_export;
    lv_obj_t *sum_export_text;
    lv_obj_t *sum_files;
    lv_obj_t *sum_files_text;
    lv_obj_t *saves_row; /* setup: CAPTURES, the folder (M8; EVIDENCE OUT) */
    lv_obj_t *saves_val;
    lv_obj_t *saves_title;

    /* LIVE: the helper stopped */
    lv_obj_t *error;
    lv_obj_t *err_text;
    lv_obj_t *err_reason;
    lv_obj_t *err_iface;
    lv_obj_t *err_report;
    lv_obj_t *last[4];   /* PACKETS, BYTES, DROPPED, SAVED */
    bool last_two_by_two;

    /* PACKETS (M5): the view the app asked for, and the list's position */
    uint32_t view_id;
    uint8_t sort;        /* enum ppc_sort: 0 time, 1 newest, 2 len */
    uint8_t classes;     /* PPC_CLASSES_ALL or one class's bit */
    char host[PPC_HOST_TEXT];
    uint16_t port;
    bool pinned_only;
    uint8_t sigmask;     /* PPC_SIG_* bits: only packets with one of these findings; 0: any */
    uint8_t diagf;       /* enum ppc_diag_code: only packets with this diagnosis; 0: any (M11.1) */
    uint32_t flowf;      /* one flow's packets, both ways (protocol 12): its id; 0: any */
    char flowf_words[128]; /* that flow in the filter's words */
    bool marks_due;      /* the rail's finding marks are to be asked for */
    int64_t marks_sent_ms;
    bool follow;         /* the list keeps to the newest packets */
    uint32_t top_rank;   /* the rank of the top row shown */
    uint32_t top_seq;    /* its packet, which anchors the next window */
    enum psk_jump jump;  /* the anchor of the window asked for last */
    uint64_t jump_at;
    int vis;             /* rows that fit */
    uint32_t sel_seq;    /* the outlined row: the inspected packet */
    bool window_due;
    bool window_inflight;
    int64_t window_sent_ms;
    uint32_t window_last_seq;
    int64_t retry_ms;
    bool dragging;
    bool dragged;
    int32_t drag_y0;
    uint32_t drag_rank0;
    lv_obj_t *pk_tools;
    lv_obj_t *pk_filter;
    lv_obj_t *pk_sum1;
    lv_obj_t *pk_sum2;
    lv_obj_t *pk_sort;
    lv_obj_t *pk_follow;
    lv_obj_t *pk_head;
    lv_obj_t *pk_body;
    lv_obj_t *pk_list;
    lv_obj_t *pk_rail;
    lv_obj_t *pk_foot;
    lv_obj_t *pk_foot_l;
    lv_obj_t *pk_foot_r;
    lv_obj_t *pk_none;   /* a filter that matches nothing */
    lv_obj_t *pk_empty;  /* no capture: the panel */
    lv_obj_t *pk_title;
    lv_obj_t *pk_text;
    struct psk_listrow lrow[PSK_LIST_ROWS];
    int32_t char_w;      /* the fixed face's advance, for the columns */
    bool sum_below;      /* the filter in words on a line of its own (DS §46.5) */

    /* INSPECT (M6) */
    uint32_t insp_seq;   /* the packet asked for last; 0: none */
    uint32_t insp_shown; /* the packet the page shows */
    int insp_field;      /* the selected field, -1 none */
    bool layer_open[PSK_LAYERS];
    char insp_note[96];  /* "! THE PACKET HAS LEFT THE BUFFER", ... */
    lv_obj_t *in_empty;
    lv_obj_t *in_body;
    lv_obj_t *in_num;
    lv_obj_t *in_word;
    lv_obj_t *in_finding;
    lv_obj_t *in_meta1;
    lv_obj_t *in_meta2;
    lv_obj_t *in_note;
    lv_obj_t *in_pin;
    lv_obj_t *in_prev;
    lv_obj_t *in_next;
    lv_obj_t *in_end[2];
    lv_obj_t *in_end_addr[2];
    lv_obj_t *in_end_sub[2];
    struct psk_layerrow layer[PSK_LAYERS];
    struct psk_fieldrow field[PSK_FIELDS];
    lv_obj_t *in_flow;      /* ITS FLOW (protocol 12): a slab to the packet's flow's sheet */
    lv_obj_t *in_flow_text;
    lv_obj_t *in_bytes_row;
    lv_obj_t *in_bytes_tri;
    lv_obj_t *in_bytes_sum;
    lv_obj_t *in_hex;
    lv_obj_t *in_hex_note;
    bool bytes_open;
    bool pin_selected;

    /* the filter sheet (M5): a draft, applied by SHOW */
    lv_obj_t *fsheet;
    lv_obj_t *fs_cls[PPC_CLASS_COUNT + 1];
    lv_obj_t *fs_host;
    lv_obj_t *fs_port;
    lv_obj_t *fs_pinned;
    lv_obj_t *fs_sig;
    uint8_t fs_sigv;
    uint8_t fs_diagv;    /* the diagnosis a diagnosis line chose (M11.1); cleared by the Findings row */
    lv_obj_t *fs_host_row;
    lv_obj_t *fs_port_row;
    lv_obj_t *fs_flow_row;  /* the list's flow (protocol 12): shown while one is in the draft */
    lv_obj_t *fs_flow;
    uint32_t fs_flowv;
    uint8_t fs_classes;
    char fs_hostv[PPC_HOST_TEXT];
    uint16_t fs_portv;
    bool fs_pinnedv;
    bool fs_to_packets;  /* opened from LIVE: SHOW goes to PACKETS */
    int fs_shown;        /* the class choice outlined, -1 none */
    /* EVIDENCE OUT (protocol 13): the EXPRESSION, its field (the system
     * touch keyboard types into it), APPLY and CLEAR, what the helper said
     * of it, quick terms from the context, the words, and the three filters
     * told apart */
    lv_obj_t *fs_expr;       /* the text area */
    lv_obj_t *fs_apply;
    lv_obj_t *fs_eclear;
    lv_obj_t *fs_enote;      /* vexpr.ok's or vexpr.bad's words */
    lv_obj_t *fs_terms;
    lv_obj_t *fs_term[PSK_FS_TERMS];
    lv_obj_t *fs_term_word[PSK_FS_TERMS];
    char fs_term_text[PSK_FS_TERMS][PSK_XO_TERM];
    lv_obj_t *fs_help;
    lv_obj_t *fs_filters;
    lv_obj_t *fs_fkey[PSK_FS_FILTERS];
    lv_obj_t *fs_fval[PSK_FS_FILTERS];
    bool fs_close_on_ok;     /* SHOW waits for vexpr.ok before the sheet goes */
    lv_obj_t *fs_park;       /* the sheet's screen while it does not show */
    /* The display filter's expression as the helper last took it
     * (canonical), "" for none; the view id a vexpr was sent for, 0 none;
     * a cleared expression still to be sent with the next view. */
    char vexpr[PPC_EXPR_LINE];
    uint32_t vx_wait;
    bool vx_clear_due;
    bool vx_bad;

    /* the capture bar */
    lv_obj_t *bar;
    lv_obj_t *btn[3];
    enum psk_action act[3];

    /* the confirmation sheet */
    lv_obj_t *sheet;
    lv_obj_t *sheet_title;
    lv_obj_t *sheet_text;
    lv_obj_t *sheet_safe;
    lv_obj_t *sheet_go;
    enum psk_sheet sheet_kind;
    /* SAVE's format (EVIDENCE OUT, protocol 13): PCAPNG, the default, or
     * classic PCAP, chosen on its sheet */
    lv_obj_t *sheet_fmts;
    lv_obj_t *sheet_fmt[2];
    lv_obj_t *sheet_fmt_word[2];
    lv_obj_t *sheet_fmt_sub;
    uint8_t save_format;     /* enum ppc_export_format: PPC_XF_PCAPNG or PPC_XF_PCAP */

    /* A turn of the display while packets are in memory (app.h
     * pocketos_shell_hold_turn): the shell holds it off while turn_held,
     * and the TURN sheet says so once a hold (turn_told); TURN NOW lets it
     * go for PSK_TURN_NOW_MS from turn_now_ms (psk_app.c turn_watch). */
    bool turn_held;
    bool turn_told;
    int64_t turn_now_ms;

    /* CAPTURES (M8's saved captures, grown into EVIDENCE OUT's workspace):
     * the newest files of the folder, captures and exports, read from it
     * by name, size and date (psk_saves.c); LIVE's fourth face */
    bool cap_view;           /* CAPTURES is what LIVE shows */
    uint8_t cap_show;        /* enum psk_files_show */
    struct psk_file files[PSK_CAP_ROWS];
    int nfiles;
    struct psk_files_totals ftot;
    struct psk_capui cap;
    struct psk_refui rf;
    lv_obj_t *sum_compare;          /* the summary's way to COMPARE */
    struct psk_file del_file;       /* the file DELETE asks about, "" none */
    char cap_said[PSK_REC_LINE];    /* what a recording's DELETE could not do */
    /* R5: the saved capture this helper reopens, "" when it captures */
    char reopen_name[PPC_SAVE_NAME];
    bool reopen_export;      /* EXPORT… on a capture: the EXPORT sheet once it is reopened */
    /* the EXPORT sheet (EVIDENCE OUT) */
    struct psk_xsui xs;
    /* RECORDER (protocol 14; ADR-016 amendment 10): what the next
     * START records - off until chosen, for that START alone (rule 58) -
     * whether the capture that runs was asked to, its parts of LIVE, and the
     * timeline */
    struct psk_rec_setup rec;
    bool run_rec;
    bool dark_rec;       /* the owner put the screen out over a recording; said when it is back */
    struct psk_recui ru;
    struct psk_tlui tl;

    /* the diagnosis sheet (M11.1): DNS or TCP, its lines, each a way to the
     * packets it counts or the packet it names */
    lv_obj_t *dsheet;
    lv_obj_t *ds_title;
    lv_obj_t *ds_note;
    lv_obj_t *ds_row[PSK_DIAG_LINES];
    lv_obj_t *ds_text[PSK_DIAG_LINES];
    lv_obj_t *ds_why[PSK_DIAG_LINES];
    lv_obj_t *ds_go[PSK_DIAG_LINES];
    lv_obj_t *ds_tag[PSK_DIAG_LINES];  /* PORT: ADVERTISED, SEEN or INFERRED over the line */
    int ds_tone[PSK_DIAG_LINES];
    struct psk_diag_line ds_lines[PSK_DIAG_LINES];
    unsigned ds_n;
    unsigned ds_kind;
    struct ppc_evt_net_event ds_event; /* PSK_DIAG_FINDING: the event it shows (M12.1) */
    char ds_mac[PPC_MAC_TEXT];         /* PSK_DIAG_DEVICE: the device it shows (R4) */
    struct psk_port_ref ds_port;       /* PSK_DIAG_PORT: what it shows (PORT) */

    /* R4: where Back from a way to packets returns */
    struct psk_origin origin;

    /* the network overview (M12.1): the NETWORK tab since R4 */
    /* (R4: NETWORK is a tab; what LIVE shows is LIVE or a mark's evidence) */
    bool net_due;        /* its lists are to be asked for */
    bool net_asked;      /* asked, and no answer yet: asked again after a second */
    int64_t net_sent_ms;
    lv_obj_t *nv_page;
    lv_obj_t *nv_close;
    lv_obj_t *nv_note;
    lv_obj_t *nv_cols;
    lv_obj_t *nv_l;
    lv_obj_t *nv_r;
    lv_obj_t *nv_cell[PSK_NV_CELLS];
    lv_obj_t *nv_cellbox[PSK_NV_CELLS];
    lv_obj_t *nv_mix;
    lv_obj_t *nv_finds_panel;
    lv_obj_t *nv_find_none;
    lv_obj_t *nv_find_more;
    lv_obj_t *nv_find[PSK_NV_FINDS];
    lv_obj_t *nv_find_text[PSK_NV_FINDS];
    lv_obj_t *nv_find_sub[PSK_NV_FINDS];  /* its evidence */
    lv_obj_t *nv_find_lim[PSK_NV_FINDS];  /* its limits and what else it could be */
    int nv_find_tone[PSK_NV_FINDS];
    struct psk_find_entry nv_finds[PSK_NV_FINDS];
    struct psk_find_entry nv_press; /* the finding under the finger when it went down: what its row opens,
                                     * though a new warning moves the rows before the finger lifts */
    lv_obj_t *nv_press_obj;
    unsigned nv_nfinds;
    unsigned nv_total;   /* findings in all, shown or not */
    lv_obj_t *nv_empty;  /* NETWORK without a capture */
    lv_obj_t *nv_diag[PSK_NV_DIAGS];
    lv_obj_t *nv_diag_sev[PSK_NV_DIAGS];
    lv_obj_t *nv_diag_text[PSK_NV_DIAGS];
    lv_obj_t *nv_host_none;
    lv_obj_t *nv_host[PSK_NV_HOSTS];
    lv_obj_t *nv_host_l1[PSK_NV_HOSTS];
    lv_obj_t *nv_host_l2[PSK_NV_HOSTS];
    lv_obj_t *nv_host_bar[PSK_NV_HOSTS];
    int nv_host_share[PSK_NV_HOSTS];
    int32_t nv_line_h;   /* the value role's line when its one-line labels were last sized */
    /* the same page for AIR (protocol 8): NEARBY's access points, stations
     * and channels; the Ethernet panels hide */
    lv_obj_t *nv_title;
    lv_obj_t *nv_diag_panel;
    lv_obj_t *nv_host_panel;
    lv_obj_t *nv_bss_panel;
    lv_obj_t *nv_bss_none;
    lv_obj_t *nv_bss[PSK_NV_AIR];
    lv_obj_t *nv_bss_l1[PSK_NV_AIR];
    lv_obj_t *nv_bss_l2[PSK_NV_AIR];
    lv_obj_t *nv_sta_panel;
    lv_obj_t *nv_sta_none;
    lv_obj_t *nv_sta[PSK_NV_AIR];
    lv_obj_t *nv_sta_l1[PSK_NV_AIR];
    lv_obj_t *nv_sta_l2[PSK_NV_AIR];
    lv_obj_t *nv_ch_panel;
    lv_obj_t *nv_ch_text;
    bool nv_air;         /* the page is in its AIR shape */

    /* PORT (protocol 11; docs/apps/packetshark/PORT.md §7, DS §59.14): the
     * tab between LIVE and NETWORK. Its lists are asked for once a second
     * while it or one of its sheets shows, never otherwise; the page waits
     * on a screen of its own while it does not show (ui/psk_portview.c). */
    bool port_due;
    bool port_asked;
    int64_t port_sent_ms;
    lv_obj_t *pt_park;   /* a screen that is never loaded */
    lv_obj_t *pt_empty;  /* PORT without a capture */
    lv_obj_t *pt_cols;
    lv_obj_t *pt_l;
    lv_obj_t *pt_r;
    lv_obj_t *pt_hero;   /* CONNECTED TO */
    lv_obj_t *pt_port;   /* the port id, large */
    lv_obj_t *pt_name;
    lv_obj_t *pt_desc;
    lv_obj_t *pt_from;   /* where it came from: a target to its packet */
    lv_obj_t *pt_from_text;
    lv_obj_t *pt_from_chev;
    lv_obj_t *pt_note;
    int pt_port_role;    /* the role the port id is set in now */
    int32_t pt_line_h;   /* the value role's line when the page was last fitted (a text size changed) */
    int64_t pt_paint_s;  /* the capture's second it was last painted for */
    uint32_t pt_seq;     /* the packet `from` opens; 0 none */
    lv_obj_t *pt_chips;
    lv_obj_t *pt_chip[PSK_PORT_CHIPS];    /* each a target of POCKETUI_TOUCH_MIN around its chip */
    lv_obj_t *pt_chip_word[PSK_PORT_CHIPS];
    lv_obj_t *pt_tiles;
    lv_obj_t *pt_tile[PSK_PORT_TILES];
    lv_obj_t *pt_tile_title[PSK_PORT_TILES];
    lv_obj_t *pt_tile_tag[PSK_PORT_TILES];
    lv_obj_t *pt_tile_value[PSK_PORT_TILES];
    lv_obj_t *pt_tile_sub[PSK_PORT_TILES];
    int pt_tile_tone[PSK_PORT_TILES];
    lv_obj_t *pt_finds_panel;
    lv_obj_t *pt_find_none;
    lv_obj_t *pt_find_more;
    lv_obj_t *pt_find[PSK_PT_FINDS];
    lv_obj_t *pt_find_text[PSK_PT_FINDS];
    lv_obj_t *pt_find_sub[PSK_PT_FINDS];
    lv_obj_t *pt_find_lim[PSK_PT_FINDS];
    int pt_find_tone[PSK_PT_FINDS];
    struct psk_port_find pt_finds[PSK_PT_FINDS];
    unsigned pt_nfinds;
    lv_obj_t *pt_nbr_panel;
    lv_obj_t *pt_nbr[PSK_PT_NBRS];
    lv_obj_t *pt_nbr_l1[PSK_PT_NBRS];
    lv_obj_t *pt_nbr_l2[PSK_PT_NBRS];
    lv_obj_t *pt_v6_panel;
    lv_obj_t *pt_rtr[PSK_PT_RTRS];
    lv_obj_t *pt_rtr_l1[PSK_PT_RTRS];
    lv_obj_t *pt_rtr_l2[PSK_PT_RTRS];
    lv_obj_t *pt_v6_text;
    lv_obj_t *pt_limits;
    lv_obj_t *pt_export;      /* EVIDENCE OUT: EXPORT… PORT, a stopped capture's */
    lv_obj_t *pt_export_title;
    lv_obj_t *pt_export_text;

    /* FLOWS (protocol 12; docs/apps/packetshark/FLOW.md §5, DS §59.15): the
     * tab between NETWORK and PACKETS. Its lists - the list's page, the
     * map's page when the list asks another question, the talkers and, on
     * SERVICES, the services - are asked for once a second while it or a
     * flow sheet shows, never otherwise; a flow sheet asks for its flow once
     * a second while it shows. The page waits on a screen of its own while
     * it does not show (ui/psk_flowview.c). */
    bool flow_due;
    bool flow_asked;
    int64_t flow_sent_ms;
    uint8_t fl_seg;           /* enum psk_flow_seg */
    uint8_t fl_sort;          /* enum psk_flow_sort_chip */
    uint8_t fl_filt;          /* enum psk_flow_filt_chip */
    char fl_host[PPC_HOST_TEXT]; /* the list filtered to an address (a map node, a way in); "" any */
    uint32_t fl_offset;       /* the page's first row */
    bool fl_map_apart;        /* the map's page is asked for apart: the list asks another question */
    uint32_t fw_id;           /* the flow sheet's flow; 0: no sheet */
    struct ppc_evt_flow_row fw_row; /* that flow as its row said, until its detail is here */
    bool fw_due;
    bool fw_asked;
    bool fw_gone;             /* the helper said the flow has left its table */
    int64_t fw_sent_ms;
    uint32_t fo_seq;          /* ITS FLOW: the packet whose flow was asked for; 0 none */
    char fo_note[64];         /* "IN NO FLOW THE TABLE HOLDS" */
    struct psk_flowui fl;

    /* marks and their evidence (N1.0): MARK on LIVE, and LIVE's third face */
    lv_obj_t *mark_strip;
    lv_obj_t *mark_btn;
    lv_obj_t *marks_btn; /* the way to the marks there are */
    lv_obj_t *marks_text;
    bool top_moved;      /* wide: the top row's buttons changed, so the state's line has other room */
    bool mark_wait;      /* MARK was tapped: its page opens when its evidence is here */
    bool mark_got;       /* the helper has said the mark is set */
    int64_t mark_sent_ms;
    bool ev_view;        /* the evidence is what LIVE shows */
    uint32_t ev_id;      /* the mark it shows; 0: the newest */
    bool ev_fresh;       /* the model's evidence is of a mark asked for since the last MARK */
    bool ev_due;         /* it is to be asked for */
    bool ev_asked;       /* asked, and no answer yet: asked again after a second */
    int64_t ev_sent_ms;
    /* The WHEN face (N1.2, DS §59.12): a mark's comparisons, observed. */
    lv_obj_t *in_panel;
    lv_obj_t *in_head;
    lv_obj_t *in_seeing;
    lv_obj_t *in_title[PPC_IN_METRICS];
    lv_obj_t *in_fig[PPC_IN_METRICS];
    lv_obj_t *in_evd[PPC_IN_METRICS];
    lv_obj_t *in_refs[PPC_IN_METRICS];
    lv_obj_t *in_pair_a;
    lv_obj_t *ev_page;
    lv_obj_t *ev_park;   /* a screen that is never loaded: the page waits on it while it is not shown */
    lv_obj_t *ev_title;
    lv_obj_t *ev_prev;
    lv_obj_t *ev_next;
    lv_obj_t *ev_close;
    lv_obj_t *ev_when;
    lv_obj_t *ev_wait;
    lv_obj_t *ev_cols;
    lv_obj_t *ev_l;
    lv_obj_t *ev_r;
    lv_obj_t *ev_win[2]; /* before the mark, after it */
    lv_obj_t *ev_win_head[2];
    lv_obj_t *ev_win_why[2];
    lv_obj_t *ev_win_seen[2];
    lv_obj_t *ev_filter; /* the capture filter, always named */
    lv_obj_t *ev_counts_panel;
    lv_obj_t *ev_nothing;
    lv_obj_t *ev_counts;
    lv_obj_t *ev_count[PSK_EV_COUNTS];
    lv_obj_t *ev_count_cls[PSK_EV_COUNTS];
    lv_obj_t *ev_count_name[PSK_EV_COUNTS];
    lv_obj_t *ev_count_b[PSK_EV_COUNTS];
    lv_obj_t *ev_count_a[PSK_EV_COUNTS];
    lv_obj_t *ev_obs_panel;
    lv_obj_t *ev_side_cap[2];
    lv_obj_t *ev_at;
    lv_obj_t *ev_row[PSK_EV_ROWS]; /* a side's rows together: PPC_EV_KEEP before, then after */
    lv_obj_t *ev_row_cls[PSK_EV_ROWS];
    lv_obj_t *ev_row_when[PSK_EV_ROWS];
    lv_obj_t *ev_row_what[PSK_EV_ROWS];
    lv_obj_t *ev_row_sub[PSK_EV_ROWS];
    lv_obj_t *ev_row_held[PSK_EV_ROWS];
    lv_obj_t *ev_row_chev[PSK_EV_ROWS];
    uint32_t ev_row_seq[PSK_EV_ROWS]; /* the packet a tap opens; 0: none, it has left the buffer */
    bool ev_row_can[PSK_EV_ROWS];
    lv_obj_t *ev_list;
    lv_obj_t *ev_export;  /* EVIDENCE OUT: EXPORT… the two minutes around the mark */
    lv_obj_t *ev_limits_panel;
    lv_obj_t *ev_limits;

    /* state */
    struct psk_session *session;
    struct psk_model *model;
    lv_timer_t *timer;
    struct psk_iface ifs[PSK_IFACES];
    int nifs;
    int sel;             /* index into ifs, or -1 */
    char chosen[PPC_IFACE_MAX]; /* the interface last tapped: chosen again when usable */
    bool simulated;      /* a synthetic or replayed source stands in for the interfaces */
    enum ppc_keep keep;
    int limit_idx;
    enum ppc_cfilter cfilter;
    unsigned air_plan;   /* AIR's channel plan, an index of psk_air_plan_of() */
    bool starting;       /* START pressed, the capture not yet confirmed */
    /* KEEP RUNNING WHEN I LEAVE (ADR-016 amendment 11): chosen for this
     * capture alone, never remembered. The shell's timer may put the screen
     * out over it (dark_let); stay_ran: it ran since the screen was last
     * spoken of; taken: opened with a capture that ran behind another
     * screen, and what happened to it meanwhile (psk_bg.h). */
    bool stay;
    /* MIRROR (ADR-016 amendment 12): chosen on setup for one START, never
     * remembered; run_mirror: this START's, after its sheet was answered */
    bool mirror;
    bool run_mirror;
    /* SERVER NAMES (ADR-016 amendment 16): chosen on setup for one START,
     * never remembered; run_names: this capture's */
    bool names;
    bool run_names;
    /* LIVE TO WIRESHARK (ADR-016 amendment 13): what a command in an SSH
     * session asked for (capture.request_live), while its sheet is up and for
     * the one START that answers it; and how it went, for
     * capture.live_status, which names it. */
    struct {
        char token[PPC_LIVE_TOKEN]; /* the pipe's name, and the request's */
        char iface[PPC_IFACE_MAX];
        char client[PPC_ADDR_TEXT]; /* "" when the command ran over no SSH that says */
        char server[PPC_ADDR_TEXT];
        uint16_t cport;
        uint16_t sport;
        uint32_t limit_s;
        bool full;
        uint8_t state;   /* enum psk_lv */
        int64_t shown_ms;
        char why[96];
    } lv;
    bool run_live;
    bool dark_let;
    bool stay_ran;
    uint64_t taken;
    bool run_full;       /* what the capture command last sent asked for: FULL, */
    uint32_t run_limit_s; /* and its time limit (capture.status reports these) */
    struct psk_remote_emit emit; /* which of capture.state and capture.stats were raised, and when */
    /* a start request (capture.request_start; ADR-016 rule 1a): what its
     * sheet says and what START on it starts. Held only while the sheet is
     * up: never queued, never remembered */
    char req_client[PSK_CLIENT_TEXT];
    char req_iface[PPC_IFACE_MAX];
    uint32_t req_limit_s;
    int64_t req_deadline_ms;
    int64_t req_shown_ms;
    /* the person's own setup choices, put back when a requested capture is over */
    bool req_saved;
    int req_saved_limit;
    char req_saved_chosen[PPC_IFACE_MAX];
    uint8_t req_outcome; /* enum psk_remote_reason: REFUSED or TIMEOUT until it has been said; 0 none */
    uint8_t req_last;    /* enum psk_remote_request: how the last request ended, for capture.status */
    char req_token[PSK_TOKEN_TEXT]; /* what the asker called this request: a cancel must name it */
    bool by_companion;   /* the capture was started from that sheet, or by a phone with Remote start */
    /* capture.start (ADR-016 amendment 15), taken by the next poll and given
     * up after PSK_REMOTE_GO_MS; it uses the request's fields above */
    bool remote_go;
    int64_t remote_go_ms;
    /* rule 20: somebody outside the app is reading */
    bool reader_seen;
    int64_t reader_ms;   /* the last capture.* request */
    bool reading;        /* the header says so */
    bool pending_start;  /* the capture command waits for the helper's hello */
    bool discarding;     /* discard sent: the helper is on its way out */
    bool failed_view;    /* the helper ended a capture badly: the error panel */
    enum psk_view view;
    char notice[96];     /* why the last START was refused, on the setup banner */
    int64_t next_ifs_ms;
    char hint[48];

    /* Cost, measured (DS §59.9, M4-M6 brief B5): the worst poll (read, apply,
     * paint) and the worst display refresh while the app is open, in
     * microseconds, logged once a minute at debug level. */
    int64_t worst_poll_us;
    int64_t worst_poll_cpu_us; /* the same poll's own processor time: what the app costs, whatever the host does */
    int64_t worst_frame_us;
    int64_t frame_start_us;
    int64_t next_cost_log_ms;
};

/* Test seams (tests/packetshark_app_test.c): a named part of the screen
 * ("traffic", "graph", "protocols", "session", "status", "tab0".."tab2",
 * "bar0".."bar2", "readout", "proto0".."proto7"; M5/M6: "list", "rail",
 * "row0".."row9", "filter", "sort", "follow", "prev", "next", "pin",
 * "end0", "end1", "hex", "layer0".."layer7", "field0".."field9"; M7-M9:
 * "signals", "sig0".."sig5", "saves", "save0".."save5", "top", "back",
 * "back_reach" (H6), "inspect", "finding0".."finding7"; M11.1: "diag0"
 * (DNS), "diag1" (TCP),
 * "dsheet", "dline0".."dline9", "detail0".."detail7"; M12.1: "diag2" (the
 * network's line on LIVE), "netpage", "netclose", "netnote", "netcell0"..
 * "netcell3", "netfind0".."netfind5", "netdiag0".."netdiag3" (DHCP, ARP,
 * DNS, TCP), "nethost0".."nethost7"; N1.0: "mark", "marks", "markstrip",
 * "evpage", "evtitle", "evwhen", "evprev", "evnext", "evclose", "evwin0",
 * "evwin1", "evcounts", "evnothing", "evcount0".."evcount17", "evobs",
 * "evside0", "evside1", "evat", "evrow0".."evrow23" (a side's twelve
 * together), "evlist", "evlimits"; R1.1: "summary", "sum0".."sum6", the
 * texts of its lines in enum psk_sum_line's order), and the measured costs.
 * R4: "tab3" (NETWORK), "sumrow0".."sumrow6" (a summary line's row),
 * "netempty", "netfindlim0".."netfindlim7". PORT: "tab4" (PORT), "sum7"
 * and "sumrow7" (the summary gained a line, PSK_SUM_PORT after SEEN),
 * "portline" (LIVE's), "portpage", "portempty", "porthero", "portid",
 * "portname", "portdesc", "portfrom", "portnote", "portchip0".."portchip3",
 * "porttile0".."porttile5", "porttag0".."porttag5", "portvalue0"..
 * "portvalue5", "portfinds", "portfind0".."portfind7", "portnbrs",
 * "portnbr0".."portnbr7", "portv6", "portrtr0".."portrtr3", "portlimits",
 * "dtag0".."dtag9" (a sheet line's kind). FLOW: "tab5" (FLOWS), "sum8" and
 * "sumrow8" (the summary gained a line, PSK_SUM_FLOWS after PORT),
 * "flowline" and "flowlinetext" (LIVE's), "itsflow" (INSPECT's), "fsflow"
 * (the filter sheet's flow), "flowpage", "flowempty", "flowhero",
 * "flowactive", "flowrate", "flowheadline", "flowmap", "flowmapcap",
 * "flowlegend", "flowfull" (the full screen), "flowfullbtn", "flowfullclose",
 * "flowfullline", "flownode0".."flownode8", "flowsegs", "flowseg0".."flowseg2",
 * "flowconv", "flowsorts", "flowsort0".."flowsort3", "flowfilts",
 * "flowfilt0".."flowfilt4", "flowonly", "flownone", "flowrow0".."flowrow23",
 * "flowtitle0".., "flowfig0".., "flowpager", "flowprev", "flownext",
 * "flowpagetext", "flowtalk", "flowtalknone", "flowtalk0".."flowtalk15",
 * "flowsvc", "flowsvcnone", "flowsvc0".."flowsvc15", "flowlimits", and the
 * flow sheet's "flowsheet", "flowsheettitle", "flowsheetsub",
 * "flowsheetwait", "flowend0", "flowend1", "flowsheetsvc", "flowsheetname",
 * "flowdir0", "flowdir1", "flowspark", "flowtimeline", "flowtl0".."flowtl3",
 * "flowstate", "flowpartial", "flowmarks", "flowfirst", "flowlast",
 * "flowall", "flowsheetlimits", "flowclose". */
lv_obj_t *psk_app_part(void *priv, const char *name);
void psk_app_cost(void *priv, int64_t *worst_poll_us, int64_t *worst_frame_us, int reset);
/* The worst poll's own thread processor time since the last reset of
 * psk_app_cost (audit M18: a test holds the app to this, and reports the
 * wall time beside it). */
int64_t psk_app_cost_cpu(void *priv);

/* psk_app.c */
int64_t psk_now(void);
void psk_do(struct psk_app *a, enum psk_action act);
/* Whether the capture bar offers HOLD, RESUME or STOP now: a capture is on
 * the screen and its state has that button. */
/* Whether KEEP RUNNING WHEN I LEAVE can be had: not with AIR, nor for a file
 * (ADR-016 amendment 11, rule 73). */
bool psk_stay_offered(const struct psk_app *a);
/* SERVER NAMES: not for AIR, nor for a recording (amendment 16, rule 105). */
bool psk_names_can(const struct psk_app *a);
/* The chosen interface can be a mirror's port: wired, and this build offers it. */
bool psk_mirror_can(const struct psk_app *a);
void psk_stay_toggle(struct psk_app *a);
/* Whether leaving now keeps the capture. */
bool psk_stays(const struct psk_app *a);
bool psk_action_offered(const struct psk_app *a, enum psk_action act);
void psk_select_tab(struct psk_app *a, enum psk_tab t);
void psk_select_iface(struct psk_app *a, int index);
/* Whether an interface can be captured on: it has a carrier (Ethernet with a
 * cable, Wi-Fi associated), or it is the simulator's stand-in. */
bool psk_iface_usable(const struct psk_iface *f);
void psk_option(struct psk_app *a, int which);
void psk_sheet_answer(struct psk_app *a, bool go);
/* PACKETS and INSPECT (M5, M6) */
void psk_set_view(struct psk_app *a, uint8_t classes, const char *host, uint16_t port, bool pinned);
/* The same with the findings to show (PPC_SIG_* bits, 0: any packet). */
void psk_set_view_signals(struct psk_app *a, uint8_t classes, const char *host, uint16_t port, bool pinned,
                          unsigned signals);
void psk_show_signal(struct psk_app *a, unsigned index);
/* The same with a diagnosis to show (enum ppc_diag_code, 0: any; M11.1). */
void psk_set_view_diag(struct psk_app *a, uint8_t classes, const char *host, uint16_t port, bool pinned,
                       unsigned signals, unsigned diag);
/* The same with one flow's packets, both ways (protocol 12; flow 0: any)
 * and that flow in words for the list's head. */
void psk_set_view_flow(struct psk_app *a, uint8_t classes, const char *host, uint16_t port, bool pinned,
                       unsigned signals, unsigned diag, uint32_t flow, const char *flow_words);
/* A diagnosis line's way: its packets in PACKETS, or its packet in INSPECT. */
void psk_diag_go(struct psk_app *a, const struct psk_diag_line *l);
/* R4: remember where a way to packets is taken from (psk_origin); Back
 * from PACKETS or INSPECT returns there. psk_nav_return() does it, and
 * returns false when there is nowhere to return to. */
void psk_nav_from(struct psk_app *a);
bool psk_nav_return(struct psk_app *a);
/* A finding of the overview (R4): its sheet, or its packets. */
void psk_finding_open(struct psk_app *a, const struct psk_find_entry *f);
/* A device's observations (R4): its sheet. */
void psk_device_open(struct psk_app *a, const char *mac);
/* The tab bar was tapped (R4): the page, and the way back forgotten. */
void psk_tab_tapped(struct psk_app *a, enum psk_tab t);
/* PORT (protocol 11): whether the tab is offered - not for AIR, the capture
 * on the screen's or, on setup, the chosen adapter's; the tabs as the
 * screen has them (n of them, at most PSK_TAB_COUNT), which the keys 1 to 5
 * and Tab follow (FLOW: LIVE, PORT, NETWORK, FLOWS, PACKETS). */
bool psk_port_offered(const struct psk_app *a);
unsigned psk_screen_tabs(const struct psk_app *a, enum psk_tab *out);
/* A PORT sheet (a tile, an event, a neighbour or a router), and a packet
 * opened from PORT's headline: Back returns to PORT as it was (R4). */
void psk_port_open(struct psk_app *a, const struct psk_port_ref *r);
void psk_port_packet(struct psk_app *a, uint32_t seq);
/* FLOW (protocol 12): whether FLOWS is offered (not for AIR, as PORT). */
bool psk_flows_offered(const struct psk_app *a);
/* FLOWS filtered to an address, from a sheet's line (a device's, a
 * router's): Back from FLOWS returns to that sheet (R4). */
void psk_flows_for(struct psk_app *a, const char *host);
/* FLOWS' list questions: a segment, a sort, a filter, an address (a map
 * node; "" any), a page. Each asks again at once. */
void psk_flows_seg(struct psk_app *a, unsigned seg);
void psk_flows_sort(struct psk_app *a, unsigned sort);
void psk_flows_filt(struct psk_app *a, unsigned filt);
void psk_flows_host(struct psk_app *a, const char *host);
void psk_flows_page(struct psk_app *a, int step);
/* A flow's sheet, by its id; the row it was tapped in says what it can
 * until the detail is here (NULL: nothing yet). */
void psk_flow_open(struct psk_app *a, uint32_t id, const struct ppc_evt_flow_row *row);
void psk_flow_close(struct psk_app *a);
/* The sheet's evidence: its first or last packet in INSPECT, a timeline's
 * or the naming DNS answer's packet; every packet of it in PACKETS (the
 * view's flow criterion). Back returns to the sheet (R4). */
void psk_flow_packet(struct psk_app *a, uint32_t seq);
void psk_flow_packets(struct psk_app *a);
/* INSPECT's ITS FLOW: the flow of the packet shown (flowof), whose sheet
 * opens when the helper answers. */
void psk_its_flow(struct psk_app *a);
/* INSPECT is on screen: its tab, or beside the list in the wide shape. */
bool psk_inspect_visible(const struct psk_app *a);
/* CAPTURES (M8's saved captures; EVIDENCE OUT): the folder read again, the
 * files of the switch's kind. */
void psk_saves_refresh(struct psk_app *a);
/* DELETE on a file's sheet: its question (a capture with its record, an
 * export alone). */
void psk_file_delete_ask(struct psk_app *a, const struct psk_file *f);
/* R5: reopen a saved capture, read-only and offline (ADR-016 amendment 6,
 * accepted 2026-12-02): a new helper replays it; nothing is written or sent.
 * A reopened capture on the screen is closed first (its file stays);
 * export: the EXPORT sheet, the whole capture, once it has been read. */
void psk_reopen_file(struct psk_app *a, const char *name, bool export);
/* A capture's OPEN and EXPORT… now: enum psk_xo_open_state. */
unsigned psk_file_open_state(const struct psk_app *a, const struct psk_file *f);
/* EVIDENCE OUT (docs/apps/packetshark/EVIDENCE.md, DS §59.16). Whether an
 * export can be asked for now (a stopped or reopened capture); the EXPORT
 * sheet from an entry, its scope set (NULL: the whole capture); and each
 * entry's own: PACKETS (the packets shown), a flow's sheet, a device's, a
 * finding's (NETWORK's event, PORT's TO CHECK), PORT, a mark. */
bool psk_export_offered(const struct psk_app *a);
void psk_export_open(struct psk_app *a, unsigned from, const struct psk_xo_scope *entry);
void psk_export_packets(struct psk_app *a);
void psk_export_flow(struct psk_app *a);
void psk_export_mark(struct psk_app *a);
/* The EXPORT sheet's choices and its button; each a new count. */
void psk_export_pick(struct psk_app *a, unsigned pick);
void psk_export_format(struct psk_app *a, unsigned format);
void psk_export_table(struct psk_app *a, unsigned table);
void psk_export_go(struct psk_app *a);
/* CAPTURES on LIVE, or LIVE again; and the switch. */
void psk_cap_show(struct psk_app *a, bool on);
void psk_cap_switch(struct psk_app *a, unsigned show);
/* RECORDER (docs/apps/packetshark/RECORDER.md §6, DS §59.17), psk_tl.c.
 * Setup: the sheet of Record to the card, its choices, and on or off for the
 * next START. */
void psk_rec_open(struct psk_app *a);
enum psk_rec_choice { PSK_RC_DUR = 0, PSK_RC_BUDGET, PSK_RC_FULL };
void psk_rec_choose(struct psk_app *a, unsigned what, unsigned i);
void psk_rec_turn(struct psk_app *a, bool on);
/* The chosen interface is AIR, which is not recorded (rule 59). */
bool psk_rec_air(const struct psk_app *a);
/* A capture on the screen that is, or was, recorded by this helper. */
bool psk_rec_session(const struct psk_app *a);
/* The timeline: of this session's recording (LIVE's panel, the bar), or of a
 * stored one (CAPTURES: a new helper opens it). Back leaves it: to LIVE, or
 * to CAPTURES, the recording closed. */
void psk_tl_open(struct psk_app *a);
void psk_tl_open_file(struct psk_app *a, const struct psk_file *f);
void psk_tl_leave(struct psk_app *a);
/* The recording that is open is closed; setup. */
void psk_tl_close(struct psk_app *a);
/* Forget what a timeline was of: a new capture, or none. */
void psk_tl_reset(struct psk_app *a);
/* Its cursor (final: the finger has lifted), a step of it, a zoom, the
 * nearest event, a page of the events, an event's line, OPEN THESE PACKETS -
 * and the answer to its question when a capture is in memory. */
void psk_tl_cursor(struct psk_app *a, uint32_t at_ms, bool final);
void psk_tl_step(struct psk_app *a, int dir);
void psk_tl_zoom(struct psk_app *a, unsigned zoom);
void psk_tl_near(struct psk_app *a);
void psk_tl_page(struct psk_app *a, int dir);
void psk_tl_event(struct psk_app *a, const struct ppc_evt_hist_evt *e);
void psk_tl_packets(struct psk_app *a);
void psk_tl_stretch(struct psk_app *a);
uint32_t psk_tl_dur(const struct psk_app *a);
/* The poll: what it asks while the timeline shows; what a helper said,
 * before the app's own (true: the recording could not be opened, and setup
 * says why) and after it. */
void psk_tl_poll(struct psk_app *a);
bool psk_tl_early(struct psk_app *a, uint64_t changed);
void psk_tl_late(struct psk_app *a, uint64_t changed);
/* psk_app.c's, for it: setup as it was before a capture; a new helper in
 * place of the one there (false: none could be started, and setup says so). */
void psk_back_to_setup(struct psk_app *a);
bool psk_new_helper(struct psk_app *a);
/* The display filter's expression (protocol 13): sent as the view's
 * (`vexpr`), its answer taken in the poll. "" clears it. */
void psk_vexpr_apply(struct psk_app *a, const char *text);
/* A reopened capture is on the screen (or being read). */
bool psk_reopened(const struct psk_app *a);
/* A key from the keyboard (M9). Returns true when it was used. */
bool psk_key(struct psk_app *a, uint32_t key);
void psk_set_sort(struct psk_app *a, unsigned sort);
void psk_set_follow(struct psk_app *a, bool on);
void psk_show_second(struct psk_app *a, int64_t second); /* < 0: the newest */
void psk_show_class(struct psk_app *a, unsigned cls);
void psk_list_scroll_to(struct psk_app *a, uint32_t rank, bool final);
void psk_open_packet(struct psk_app *a, uint32_t seq, int step);
void psk_select_field(struct psk_app *a, int index);
void psk_filter_by(struct psk_app *a, const char *token);
void psk_toggle_pin(struct psk_app *a);
bool psk_capture_present(const struct psk_app *a);
/* Marks and their evidence (N1.0, docs/apps/PACKETSHARK.md §4d). MARK: this
 * moment of the capture; its evidence opens when the helper has answered. */
void psk_mark(struct psk_app *a);
/* The evidence of a mark on LIVE; 0 is the newest. */
void psk_ev_go(struct psk_app *a, uint32_t id);
/* An observation's packet in INSPECT, and every DHCP, ARP and DNS packet in
 * PACKETS from where the evidence shown begins. */
void psk_ev_packet(struct psk_app *a, uint32_t seq);
void psk_ev_packets(struct psk_app *a);

/* ui/psk_live.c */
void psk_settle(struct psk_app *a); /* after each part built (psk_app.c) */
void psk_live_build(struct psk_app *a);
void psk_live_paint(struct psk_app *a, uint64_t changed);
/* Gives the figures the shape they fit in at the text size in force: four
 * SESSION figures in a line or two by two, a class's rate beside its word or
 * under it (DS §46.5). Lays out first if a part has not been yet, so it is
 * called from the poll timer and at create, never inside a layout pass. */
void psk_live_fit(struct psk_app *a);
void psk_paint_ifaces(struct psk_app *a);
void psk_paint_options(struct psk_app *a);
void psk_paint_tabs(struct psk_app *a);
/* Puts the parts where the shape has them: tall (the shell's header above,
 * the tabs, a page, the capture bar at the foot) or wide (M9). */
void psk_shape(struct psk_app *a);
/* The back slab and its target over the top row's spacer, where the row's
 * inset at the display's edge has put it (wide; layout and psk_shape). */
/* The wide top row's targets (ui/psk_edge.c). */
void psk_edge_build(struct psk_app *a);
void psk_edge_place(struct psk_app *a);
/* LIVE's flashes end by the clock. */
void psk_live_tick(struct psk_app *a);
/* A sheet is over the app. */
bool psk_covered(const struct psk_app *a);
/* Whether MARK is offered now: a capture is on the screen and, in the wide
 * shape, it is neither stopped nor being saved. There MARK leaves the top
 * row once the capture has ended, so the state's line has its room back
 * (owner, 2026-11-25); the count of marks stays, and with it the evidence.
 * The tall shape offers MARK on a stopped capture too. */
bool psk_mark_offered(const struct psk_app *a);
/* Whether the session summary (R1.1) is on LIVE: a capture has stopped (or
 * is being saved) and LIVE shows it, not its overview or a mark. */
bool psk_summary_shown(const struct psk_app *a);
/* MARK's strip in the tall shape: MARK as wide as two of the capture bar's
 * buttons and the marks' button as wide as the third, so the two rows line
 * up. Compares before it sets: called at every poll. */
void psk_mark_fit(struct psk_app *a);

/* ui/psk_sheets.c */
void psk_sheet_build(struct psk_app *a);
void psk_sheet_show(struct psk_app *a, enum psk_sheet kind);
void psk_sheet_hide(struct psk_app *a);
void psk_fsheet_build(struct psk_app *a);
void psk_fsheet_show(struct psk_app *a, bool to_packets);
void psk_fsheet_hide(struct psk_app *a);
bool psk_fsheet_shown(const struct psk_app *a);
/* The filter in words: "ALL PROTOCOLS", "TCP · HOST 192.0.2.10", "RESETS",
 * "REFUSED CONNECTIONS" (a diagnosis, M11.1). */
const char *psk_filter_words(uint8_t classes, const char *host, uint16_t port, bool pinned, unsigned signals,
                             unsigned diag, char *buf, size_t buflen);
/* The packet list as it is filtered, its expression apart: one flow first
 * (protocol 12), then every chip that is on too. */
#define PSK_VIEW_WORDS 320
const char *psk_view_words(const struct psk_app *a, char *buf, size_t buflen);
/* Whether a chip, a flow or an expression holds packets back. */
bool psk_view_filtered(const struct psk_app *a);
/* ui/psk_netview.c: the network overview (M12.1), the NETWORK tab (R4). */
void psk_net_build(struct psk_app *a, lv_obj_t *page);
void psk_net_shape(struct psk_app *a);
void psk_net_paint(struct psk_app *a);
void psk_net_show(struct psk_app *a, bool on);
bool psk_net_shown(const struct psk_app *a);
/* ui/psk_portview.c: the PORT tab (protocol 11, DS §59.14). Built off the
 * active screen; psk_port_place() puts it in the content row while it shows
 * and takes it off the screen while it does not (psk_paint_tabs). */
void psk_port_build(struct psk_app *a, lv_obj_t *page);
void psk_port_shape(struct psk_app *a);
void psk_port_place(struct psk_app *a);
void psk_port_destroy(struct psk_app *a);
void psk_port_paint(struct psk_app *a);
bool psk_port_shown(const struct psk_app *a);
/* ui/psk_flowview.c: the FLOWS tab (protocol 12, DS §59.15), built off the
 * active screen and placed as PORT is; and the flow sheet. */
void psk_flows_build(struct psk_app *a, lv_obj_t *page);
void psk_flows_shape(struct psk_app *a);
void psk_flows_place(struct psk_app *a);
void psk_flows_destroy(struct psk_app *a);
void psk_flows_paint(struct psk_app *a);
bool psk_flows_shown(const struct psk_app *a);
/* The traffic map on the full screen: the map itself, moved, not another. */
void psk_fm_show(struct psk_app *a, bool on);
bool psk_fm_shown(const struct psk_app *a);
void psk_fw_build(struct psk_app *a);
void psk_fw_paint(struct psk_app *a);
void psk_fw_show(struct psk_app *a, bool on);
bool psk_fw_shown(const struct psk_app *a);
/* Where the sheet lies: over FLOWS' right column in the wide shape, over
 * the page otherwise. */
void psk_fw_place(struct psk_app *a);
/* ui/psk_flowmap.c: the map (a custom-draw object, its nodes the view's
 * own targets laid over it) and a direction's last minute. */
lv_obj_t *psk_flowmap_create(lv_obj_t *parent);
/* The map to draw; returns whether it differs from the one drawn. */
bool psk_flowmap_set(lv_obj_t *map, const struct psk_flow_map *mp, int selected);
/* The full screen's slots and larger marks, or the page's; label_h: there,
 * the height of the tallest address. Returns whether anything changed. */
bool psk_flowmap_full(lv_obj_t *map, bool full, int32_t label_h);
/* Where node i's circle is, in the map's own coordinates, and its radius. */
void psk_flowmap_node_at(lv_obj_t *map, unsigned i, int32_t *x, int32_t *y, int32_t *r);
lv_obj_t *psk_spark_create(lv_obj_t *parent);
void psk_spark_set(lv_obj_t *spark, const struct ppc_evt_flow_series *x, uint32_t max, unsigned cls);
/* ui/psk_evidence.c: a mark's evidence (N1.0), LIVE's third face. */
void psk_evp_build(struct psk_app *a, lv_obj_t *page);
void psk_evp_shape(struct psk_app *a);
/* Puts the page in LIVE's place while it shows and takes it off the screen
 * altogether while it does not (psk_paint_tabs). */
void psk_evp_place(struct psk_app *a);
/* The page's own screen, deleted with the app (the page may be on it). */
void psk_evp_destroy(struct psk_app *a);
void psk_evp_paint(struct psk_app *a);
void psk_evp_show(struct psk_app *a, bool on);
bool psk_evp_shown(const struct psk_app *a);
/* The diagnosis sheet (M11.1): DNS or TCP (enum psk_diag_kind); DHCP, ARP,
 * or one finding - a->ds_event - and its evidence (M12.1). */
void psk_dsheet_build(struct psk_app *a);
void psk_dsheet_show(struct psk_app *a, unsigned kind);
void psk_dsheet_paint(struct psk_app *a);
void psk_dsheet_hide(struct psk_app *a);
bool psk_dsheet_shown(const struct psk_app *a);
/* ui/psk_captures.c: CAPTURES (EVIDENCE OUT), LIVE's face that lists the
 * captures folder, placed as a mark's evidence is; and a file's sheet (M8's
 * saved captures' sheet, now one file's: OPEN, EXPORT…, DELETE). */
void psk_cap_build(struct psk_app *a, lv_obj_t *page);
void psk_cap_shape(struct psk_app *a);
void psk_cap_place(struct psk_app *a);
void psk_cap_destroy(struct psk_app *a);
void psk_cap_paint(struct psk_app *a);
bool psk_cap_shown(const struct psk_app *a);
/* COMPARE (ui/psk_refview.c, protocol 17). */
bool psk_ref_offered_now(const struct psk_app *a);
void psk_refsheet_build(struct psk_app *a);
void psk_refsheet_destroy(struct psk_app *a);
void psk_refsheet_show(struct psk_app *a, bool on);
void psk_refsheet_back(struct psk_app *a);
bool psk_refsheet_shown(const struct psk_app *a);
void psk_refsheet_paint(struct psk_app *a);
void psk_ref_saved(struct psk_app *a);
void psk_ssheet_build(struct psk_app *a);
void psk_ssheet_show(struct psk_app *a, const struct psk_file *f);
void psk_ssheet_hide(struct psk_app *a);
bool psk_ssheet_shown(const struct psk_app *a);
void psk_ssheet_paint(struct psk_app *a);
/* ui/psk_recview.c: RECORDER on LIVE - setup's row, the sheet, the panel. */
void psk_recrow_build(struct psk_app *a, lv_obj_t *opts);
void psk_recrow_paint(struct psk_app *a);
void psk_recsheet_build(struct psk_app *a);
void psk_recsheet_shape(struct psk_app *a);
void psk_recsheet_show(struct psk_app *a, bool on);
bool psk_recsheet_shown(const struct psk_app *a);
void psk_recsheet_paint(struct psk_app *a);
void psk_recsheet_destroy(struct psk_app *a);
void psk_recpanel_build(struct psk_app *a, lv_obj_t *parent);
void psk_recpanel_paint(struct psk_app *a);
/* ui/psk_timeline.c: the timeline, LIVE's face, placed as CAPTURES is. */
void psk_tlp_build(struct psk_app *a, lv_obj_t *page);
void psk_tlp_shape(struct psk_app *a);
void psk_tlp_place(struct psk_app *a);
void psk_tlp_destroy(struct psk_app *a);
void psk_tlp_paint(struct psk_app *a);
/* Its head alone: how long it is by now (each second of one that runs). */
void psk_tlp_paint_head(struct psk_app *a);
/* The moment alone: the cursor, its stretch and its figures (a finger moves). */
void psk_tlp_paint_moment(struct psk_app *a);
void psk_tlp_show(struct psk_app *a, bool on);
bool psk_tlp_shown(const struct psk_app *a);
/* ui/psk_tlgraph.c: the timeline's chart, and a mark of its legend. */
lv_obj_t *psk_tlgraph_create(lv_obj_t *parent);
void psk_tlgraph_size(lv_obj_t *chart, int32_t col_w, int32_t band);
int32_t psk_tlgraph_height(int32_t band);
int32_t psk_tlgraph_rule_y(int32_t band, uint64_t bps);
/* The columns to draw, NULL for none; redrawn only when they differ. */
void psk_tlgraph_set(lv_obj_t *chart, const struct psk_hist *h, uint32_t now);
void psk_tlgraph_select(lv_obj_t *chart, uint32_t from_ms, uint32_t to_ms);
/* The moment under screen x. */
uint32_t psk_tlgraph_at(lv_obj_t *chart, int32_t x);
lv_obj_t *psk_tlgraph_mark(lv_obj_t *parent, unsigned legend);
/* ui/psk_xsheet.c: the EXPORT sheet (EVIDENCE OUT), over the app as the
 * other sheets, its objects off the active screen while it does not show. */
void psk_xsheet_build(struct psk_app *a);
void psk_xsheet_show(struct psk_app *a, bool on);
bool psk_xsheet_shown(const struct psk_app *a);
void psk_xsheet_paint(struct psk_app *a);
void psk_xsheet_destroy(struct psk_app *a);
/* The filter sheet's EXPRESSION: painted again when the helper answers. */
void psk_fsheet_expr_paint(struct psk_app *a);
/* ... and brought on screen, when SHOW had to refuse it. */
void psk_fsheet_expr_reveal(struct psk_app *a);
/* A wrapping label's text with its lines broken at spaces only, never inside
 * an address, a figure or a count's groups (this LVGL breaks lines at a dot,
 * a colon or a dash; DS §46.5, §59.15); a " · " at a break is left out. */
void psk_fit_words(lv_obj_t *lb, const char *text);

/* ui/psk_list.c */
void psk_list_build(struct psk_app *a, lv_obj_t *page);
void psk_list_paint(struct psk_app *a);
/* Rows that fit and the columns, from the laid-out list (the poll timer). */
void psk_list_fit(struct psk_app *a);
/* The rows' height and lines for the shape in force (M9). */
void psk_list_shape(struct psk_app *a);
/* The class bar of a row or a layer: a 4 px object drawn in the class's
 * hue (cls < 0 or OTHER: text_secondary), DS §59.2. */
lv_obj_t *psk_class_bar(lv_obj_t *parent);
void psk_class_bar_set(lv_obj_t *bar, int cls);
/* A colour role over a label (or none: -1; -10 - hue: an identity hue);
 * the role in force is kept in the user data, so only a change is applied,
 * and only the style in force is removed. fixed puts the fixed Small face
 * back on top for the list's labels when the role brings a font of its own.
 * Every style added or removed re-lays the label out: the list's paint
 * changes as few as it can. */
void psk_tone(lv_obj_t *lb, int role, bool fixed);
/* A role style on or off, applied only on a change (adding a style that is
 * there removes and re-adds it, two refreshes). */
void psk_style_on(lv_obj_t *obj, enum pos_style_role role, bool on, bool *state);

/* ui/psk_inspect.c */
void psk_inspect_build(struct psk_app *a, lv_obj_t *page);
void psk_inspect_paint(struct psk_app *a);

/* small LVGL helpers, ui/psk_live.c */
void psk_set_hidden(lv_obj_t *obj, bool hidden);
void psk_text(lv_obj_t *label, const char *text);
lv_obj_t *psk_box(lv_obj_t *parent);
/* A hairline panel with its title in the top line, and a figure under its
 * caption (the value's label is returned), as LIVE's own. */
lv_obj_t *psk_panel(lv_obj_t *parent, const char *title);
/* Whatever holds a column of panels lets their titles reach above them. */
void psk_titles_out(lv_obj_t *holder);
lv_obj_t *psk_button(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb, void *user);
void psk_button_look(lv_obj_t *b, bool primary, bool enabled);

#endif
