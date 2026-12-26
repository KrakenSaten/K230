/*
 * PacketShark's confirmations (UI_UX.md §4.3, §5.5; DS §17.5): one sheet
 * over the app, a sentence that says what happens, the safe choice first
 * and accented, the other beside it; and the packet list's filter sheet
 * (M5). The save and files sheets are milestone M8.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"
#include "pos_input.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static void on_safe(lv_event_t *e)
{
    psk_sheet_answer(lv_event_get_user_data(e), false);
}

static void on_go(lv_event_t *e)
{
    psk_sheet_answer(lv_event_get_user_data(e), true);
}

/* SAVE's format (protocol 13): PCAPNG or PCAP, the sheet's words follow. */
static void on_save_fmt(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    a->save_format = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e)) ? PPC_XF_PCAP : PPC_XF_PCAPNG;
    if (a->sheet_kind == PSK_SHEET_SAVE) {
        psk_sheet_show(a, PSK_SHEET_SAVE);
    }
}

/* A chip (DS §9, 36 px) in a holder that is its target. */
static lv_obj_t *fmt_chip(lv_obj_t *parent, const char *word, lv_obj_t **chip_out, int index)
{
    lv_obj_t *h = psk_box(parent);
    lv_obj_t *c;

    lv_obj_set_size(h, LV_SIZE_CONTENT, POCKETUI_TOUCH_MIN);
    lv_obj_set_style_min_width(h, POCKETUI_TOUCH_MIN + 24, 0);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_radius(h, POCKETUI_RADIUS, 0);
    lv_obj_add_flag(h, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(h, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    pos_style_add(h, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_user_data(h, (void *)(intptr_t)index);
    c = pocketui_label(h, word, POS_STYLE_CHIP);
    pos_style_add(c, POS_STYLE_CHIP_OFF, 0);
    lv_label_set_long_mode(c, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(c, LV_SIZE_CONTENT);
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_user_data(c, (void *)(intptr_t)0);
    *chip_out = c;
    return h;
}

/* A chip's look, CHIP_ACTIVE for the chosen one; only a change is applied. */
static void chip_look(lv_obj_t *c, bool on)
{
    intptr_t want = on ? 2 : 1;

    if ((intptr_t)lv_obj_get_user_data(c) == want) {
        return;
    }
    lv_obj_set_user_data(c, (void *)want);
    lv_obj_remove_style(c, pos_style(on ? POS_STYLE_CHIP_OFF : POS_STYLE_CHIP_ACTIVE), 0);
    pos_style_add(c, on ? POS_STYLE_CHIP_ACTIVE : POS_STYLE_CHIP_OFF, 0);
}

void psk_sheet_build(struct psk_app *a)
{
    lv_obj_t *card;
    lv_obj_t *buttons;
    int i;

    /* Over everything in the frame, outside its flex column. */
    a->sheet = psk_box(a->frame);
    lv_obj_add_flag(a->sheet, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(a->sheet, LV_OBJ_FLAG_CLICKABLE); /* takes taps meant for what is under it */
    pos_style_add(a->sheet, POS_STYLE_SCREEN, 0);
    lv_obj_set_size(a->sheet, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(a->sheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(a->sheet, PSK_TAB_H + 14, 0);

    card = pocketui_card(a->sheet);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(card, 12, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    a->sheet_title = pocketui_label(card, "", POS_STYLE_TITLE);
    lv_label_set_long_mode(a->sheet_title, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(a->sheet_title, LV_PCT(100));
    a->sheet_text = pocketui_label(card, "", POS_STYLE_TEXT_SECONDARY);
    lv_label_set_long_mode(a->sheet_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(a->sheet_text, LV_PCT(100));
    lv_obj_set_style_pad_bottom(a->sheet_text, 8, 0);
    /* SAVE alone: its format, PCAPNG or PCAP, and what each keeps */
    a->sheet_fmts = psk_box(card);
    lv_obj_set_width(a->sheet_fmts, LV_PCT(100));
    lv_obj_set_height(a->sheet_fmts, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->sheet_fmts, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(a->sheet_fmts, PSK_GAP, 0);
    for (i = 0; i < 2; i++) {
        a->sheet_fmt[i] = fmt_chip(a->sheet_fmts, psk_xo_format_word(i ? PPC_XF_PCAP : PPC_XF_PCAPNG),
                                   &a->sheet_fmt_word[i], i);
        lv_obj_add_event_cb(a->sheet_fmt[i], on_save_fmt, LV_EVENT_CLICKED, a);
    }
    a->sheet_fmt_sub = pocketui_label(card, "", POS_STYLE_CAPTION);
    lv_label_set_long_mode(a->sheet_fmt_sub, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(a->sheet_fmt_sub, LV_PCT(100));
    lv_obj_set_style_pad_bottom(a->sheet_fmt_sub, 8, 0);
    lv_obj_add_flag(a->sheet_fmts, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(a->sheet_fmt_sub, LV_OBJ_FLAG_HIDDEN);
    a->save_format = PPC_XF_PCAPNG;

    buttons = psk_box(card);
    lv_obj_set_width(buttons, LV_PCT(100));
    lv_obj_set_height(buttons, POCKETUI_TOUCH_MIN);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(buttons, PSK_GAP, 0);
    a->sheet_safe = psk_button(buttons, "", true, on_safe, a);
    a->sheet_go = psk_button(buttons, "", false, on_go, a);
    lv_obj_set_flex_grow(a->sheet_safe, 1);
    lv_obj_set_flex_grow(a->sheet_go, 1);
    lv_obj_set_height(a->sheet_safe, POCKETUI_TOUCH_MIN);
    lv_obj_set_height(a->sheet_go, POCKETUI_TOUCH_MIN);
    lv_obj_add_flag(a->sheet, LV_OBJ_FLAG_HIDDEN);
    a->sheet_kind = PSK_SHEET_NONE;
}

void psk_sheet_show(struct psk_app *a, enum psk_sheet kind)
{
    char n[32];
    char text[640];
    const char *title = "";
    const char *safe = "STAY";
    const char *go = "";
    uint64_t packets = a->model->c.seen;
    bool saved = a->model->save == PSK_SAVE_DONE;
    bool saving = a->model->state == PPC_STATE_SAVING;
    /* RECORDER: what is at stake is a recording, which stays, and memory */
    bool rec = psk_rec_session(a);

    psk_fmt_count(packets, n, sizeof(n));
    switch (kind) {
    case PSK_SHEET_AIR:
        /* ADR-016 amendment 4, rule 22: every AIR START */
        title = "Listen to the air around?";
        snprintf(text, sizeof(text),
                 "The adapter will receive every Wi-Fi network and device in range, not only yours. Devices "
                 "are shown by pseudonyms that last this capture; the names they ask for are not kept. Use it "
                 "only where you administer the network or are allowed to analyse it.%s",
                 a->keep == PPC_KEEP_FULL ? " FULL keeps whole frames: encrypted data, probed names and what "
                                            "management frames say about devices."
                                          : "");
        safe = "CANCEL";
        go = "LISTEN";
        break;
    case PSK_SHEET_LIVE:
        /* ADR-016 amendment 13, rules 92 and 93: who asks, for what, and that
         * every packet goes there. */
        title = "Send a capture to a computer?";
        snprintf(text, sizeof(text),
                 "%s%s asks over SSH for a capture of %s, for %u minutes. Every packet is sent to that computer while it "
                 "runs: %s. Nothing is captured unless you tap START. This is refused by itself after %u seconds.",
                 a->lv.client[0] ? "The computer at " : "Somebody signed in on this device", a->lv.client, a->lv.iface,
                 (unsigned)(a->lv.limit_s / 60u),
                 a->lv.full ? "FULL, the content of what is not encrypted too, passwords among it"
                            : "headers, with payload only for DNS, DHCP, ARP, ICMP and NTP",
                 (unsigned)(PSK_REQUEST_MS / 1000u));
        safe = "REFUSE";
        go = a->lv.full ? "START FULL" : "START";
        break;
    case PSK_SHEET_MIRROR: {
        /* ADR-016 amendment 12, rule 46: every MIRROR START, in three steps.
         * What is kept is said here too, so FULL does not ask again. */
        char lim[24];

        if (a->rec.on) {
            snprintf(lim, sizeof(lim), "for %s", psk_rec_dur_word(a->rec.dur));
        } else if (psk_limit_min[a->limit_idx]) {
            snprintf(lim, sizeof(lim), "for %u minutes", (unsigned)psk_limit_min[a->limit_idx]);
        } else {
            snprintf(lim, sizeof(lim), "until you stop it");
        }
        title = "Capture a mirror port?";
        snprintf(text, sizeof(text),
                 "1. Switch: copy the port you look at to this one, both ways. One source port; more can lose packets "
                 "in the switch, which this port cannot see (100 Mb/s).\n"
                 "2. Cable: in the mirror's destination port. This device may have no network there, SSH and Companion "
                 "included.\n"
                 "3. This captures other people's traffic. Use it only where you are authorized. Kept: %s, %s.",
                 a->keep == PPC_KEEP_FULL && !a->rec.on ? "FULL packets, passwords in clear text among them"
                                                        : "headers",
                 lim);
        safe = "CANCEL";
        go = "START MIRROR";
        break;
    }
    case PSK_SHEET_FULL:
        title = "Keep full packets?";
        snprintf(text, sizeof(text),
                 "Full packets include whatever passes in clear text, such as passwords and message "
                 "contents. This applies to the next capture only.%s",
                 a->rec.on ? " Record to the card is turned off: a recording keeps headers only." : "");
        safe = "HEADERS";
        go = "FULL";
        break;
    case PSK_SHEET_NOLIMIT:
        title = "Capture without a time limit?";
        snprintf(text, sizeof(text),
                 "The capture runs until you stop it. Leaving PacketShark ends it too, unless Keep running when I "
                 "leave is on. This applies to the next capture only.");
        safe = "CANCEL";
        go = "NO LIMIT";
        break;
    case PSK_SHEET_DISCARD:
    case PSK_SHEET_NEW:
        if (rec) {
            title = psk_rec_ask_title(PSK_REC_ASK_CLOSE, a->model);
            psk_rec_ask_text(PSK_REC_ASK_CLOSE, a->model, text, sizeof(text));
            go = kind == PSK_SHEET_NEW ? "NEW CAPTURE" : psk_rec_ask_go(PSK_REC_ASK_CLOSE);
            break;
        }
        title = "Discard this capture?";
        snprintf(text, sizeof(text), "Its %s packets are removed from memory. %s", n,
                 saved ? "The file you saved stays in Captures." : "Nothing has been saved.");
        go = kind == PSK_SHEET_NEW ? "NEW CAPTURE" : "DISCARD";
        break;
    case PSK_SHEET_STRETCH:
        title = psk_rec_ask_title(PSK_REC_ASK_OPEN, a->model);
        psk_rec_ask_text(PSK_REC_ASK_OPEN, a->model, text, sizeof(text));
        go = psk_rec_ask_go(PSK_REC_ASK_OPEN);
        break;
    case PSK_SHEET_LEAVE:
        if (rec) {
            title = psk_rec_ask_title(PSK_REC_ASK_LEAVE, a->model);
            psk_rec_ask_text(PSK_REC_ASK_LEAVE, a->model, text, sizeof(text));
            go = psk_rec_ask_go(PSK_REC_ASK_LEAVE);
            break;
        }
        title = "Leave PacketShark?";
        snprintf(text, sizeof(text), "The capture stops and its %s packets are removed from memory. %s", n,
                 saving  ? "The file being saved is not finished and is removed."
                 : saved ? "The file you saved stays in Captures."
                 : a->model->state != PPC_STATE_STOPPED && psk_stay_offered(a)
                     ? "Nothing has been saved. Keep running when I leave, on LIVE, keeps it instead."
                     : "Nothing has been saved.");
        go = "LEAVE";
        break;
    case PSK_SHEET_TURN: {
        /* The shell holds a turn of the display off while packets are in
         * memory (app.h pocketos_shell_hold_turn); turning restarts the
         * screen, and the capture would go with it. */
        struct pocketos_orientation o;

        if (rec) {
            title = psk_rec_ask_title(PSK_REC_ASK_TURN, a->model);
            psk_rec_ask_text(PSK_REC_ASK_TURN, a->model, text, sizeof(text));
            safe = "KEEP RECORDING";
            go = psk_rec_ask_go(PSK_REC_ASK_TURN);
            break;
        }
        pocketos_shell_orientation(&o);
        title = "Turn the screen after this capture?";
        snprintf(text, sizeof(text),
                 "The screen is asked to turn to %s. Turning it now stops the capture and removes its %s packets "
                 "from memory. %s KEEP CAPTURE leaves the screen as it is until the capture ends: DISCARD, NEW "
                 "CAPTURE or leaving PacketShark.",
                 o.next_landscape ? "landscape" : "portrait", n,
                 saving  ? "The file being saved is not finished and is removed."
                 : saved ? "The file you saved stays in Captures."
                         : "Nothing has been saved.");
        safe = "KEEP CAPTURE";
        go = "TURN NOW";
        break;
    }
    case PSK_SHEET_SAVE: {
        char held[32];
        const struct ppc_counters *c = &a->model->c;
        uint64_t in_buffer = c->last_seq && c->last_seq >= c->first_seq ? (uint64_t)c->last_seq - c->first_seq + 1u : 0;

        /* Where the file goes, what is in it, and who can read it (ADR-016
         * rules 9 and 16). */
        title = "Save this capture?";
        snprintf(text, sizeof(text),
                 "The %s packets in the buffer are written as one %s file in Captures on this device, with "
                 "%s.%s A summary of the session goes beside it as .json: figures, findings and addresses, %s. "
                 "Files in /root can be read over SSH on this image until a device password is set.",
                 psk_fmt_count(in_buffer, held, sizeof(held)), psk_xo_format_word(a->save_format),
                 a->keep == PPC_KEEP_FULL ? "everything that was captured of them" : "their headers",
                 /* ADR-016 amendment 4, rule 26: what the helper's export does */
                 !a->model->air ? ""
                 : a->run_full  ? " It holds nearby networks' names and addresses and whole frames, which can "
                                  "name devices; in the headers devices appear only by pseudonym."
                                : " Network names are replaced by pseudonyms; access points keep their "
                                  "addresses; devices appear only by pseudonym.",
                 /* R1.0 (ADR-016 amendment 5, accepted 2026-12-01): what the record never holds */
                 !a->model->air ? "no names and no payload"
                 : a->run_full  ? "network names as the capture has them, devices only by pseudonym"
                                : "no network name and devices only by pseudonym");
        safe = "CANCEL";
        go = "SAVE";
        break;
    }
    case PSK_SHEET_DELETE: {
        /* a capture goes with its record; an export alone (EVIDENCE OUT); a
         * recording whole (RECORDER) */
        if (a->del_file.kind == PSK_FILE_RECORDING) {
            title = psk_rec_delete_title();
            psk_rec_delete_text(&a->del_file, text, sizeof(text));
        } else {
            title = psk_xo_delete_title(&a->del_file);
            psk_xo_delete_text(&a->del_file, text, sizeof(text));
        }
        safe = "KEEP";
        go = "DELETE";
        break;
    }
    case PSK_SHEET_REQUEST:
        /* Who asks, for what, what they will and will not see, and that
         * nothing happens without a tap here (ADR-016 rules 1a and 11a). */
        title = "Start a capture?";
        snprintf(text, sizeof(text),
                 "%s asks to capture on %s for %u minutes, headers only (filter: %s). Nothing is captured unless you "
                 "tap START. "
                 "A companion sees counts and rates, never packets, addresses or names. "
                 "This is refused by itself after %u seconds.",
                 a->req_client[0] ? a->req_client : "A companion", a->req_iface, (unsigned)(a->req_limit_s / 60u),
                 psk_cfilter_label(a->cfilter), (unsigned)(PSK_REQUEST_MS / 1000u));
        safe = "REFUSE";
        go = "START";
        break;
    case PSK_SHEET_NONE:
    default:
        psk_sheet_hide(a);
        return;
    }
    a->sheet_kind = kind;
    psk_text(a->sheet_title, title);
    psk_text(a->sheet_text, text);
    psk_set_hidden(a->sheet_fmts, kind != PSK_SHEET_SAVE);
    psk_set_hidden(a->sheet_fmt_sub, kind != PSK_SHEET_SAVE);
    if (kind == PSK_SHEET_SAVE) {
        chip_look(a->sheet_fmt_word[0], a->save_format != PPC_XF_PCAP);
        chip_look(a->sheet_fmt_word[1], a->save_format == PPC_XF_PCAP);
        psk_fit_words(a->sheet_fmt_sub, psk_xo_save_sub(a->save_format));
    }
    psk_text(lv_obj_get_child(a->sheet_safe, 0), safe);
    psk_text(lv_obj_get_child(a->sheet_go, 0), go);
    /* A request's START takes no tap in its first moment (psk_app.c
     * request_settled), and looks it. */
    psk_button_look(a->sheet_go, false, kind != PSK_SHEET_REQUEST && kind != PSK_SHEET_LIVE);
    psk_set_hidden(a->sheet, false);
    if (rec || kind == PSK_SHEET_STRETCH) {
        psk_fit_words(a->sheet_text, text); /* RECORDER: a time is never broken at a colon */
    }
    lv_obj_move_foreground(a->sheet);
}

void psk_sheet_hide(struct psk_app *a)
{
    a->sheet_kind = PSK_SHEET_NONE;
    psk_set_hidden(a->sheet, true);
    psk_text(a->sheet_text, ""); /* what a sheet said is not kept under it */
}

/* ---- the filter sheet (M5) -------------------------------------------------------------- *
 *
 * The list's display filter, as a draft: one protocol class or all of them,
 * and the host and the port a FILTER BY or an end's slab set (they can be
 * cleared here, not typed: there is no keyboard in this sheet), and PINNED
 * ONLY. SHOW applies it; Back or CANCEL leaves the list as it was. */

static const char *const class_choice[PPC_CLASS_COUNT + 1] = { "ALL", "TCP", "UDP", "DNS", "DHCP",
                                                                "ARP", "ICMP", "IPV6", "OTHER" };

/* The findings a view shows, in words: one finding's plural, or FINDINGS. */
static const char *signal_words(unsigned signals)
{
    unsigned i;

    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        if (signals == (1u << i)) {
            return psk_signal_plural(i);
        }
    }
    return signals ? "FINDINGS" : "ANY PACKET";
}

const char *psk_filter_words(uint8_t classes, const char *host, uint16_t port, bool pinned, unsigned signals,
                             unsigned diag, char *buf, size_t buflen)
{
    size_t o = 0;
    unsigned c;

    buf[0] = '\0';
    if (pinned) {
        o += (size_t)snprintf(buf + o, buflen - o, "PINNED");
    }
    if (signals && o < buflen) {
        o += (size_t)snprintf(buf + o, buflen - o, "%s%s", o ? " · " : "", signal_words(signals));
    }
    if (diag && o < buflen) {
        o += (size_t)snprintf(buf + o, buflen - o, "%s%s", o ? " · " : "", psk_diag_plural(diag));
    }
    if (classes != PPC_CLASSES_ALL && classes != 0) {
        for (c = 0; c < PPC_CLASS_COUNT && o < buflen; c++) {
            if (classes & (1u << c)) {
                o += (size_t)snprintf(buf + o, buflen - o, "%s%s", o ? " · " : "", psk_class_word(c));
            }
        }
    }
    if (host && host[0] && o < buflen) {
        o += (size_t)snprintf(buf + o, buflen - o, "%sHOST %s", o ? " · " : "", host);
    }
    if (port && o < buflen) {
        o += (size_t)snprintf(buf + o, buflen - o, "%sPORT %u", o ? " · " : "", (unsigned)port);
    }
    if (o == 0) {
        snprintf(buf, buflen, "ALL PROTOCOLS");
    }
    return buf;
}

bool psk_view_filtered(const struct psk_app *a)
{
    return (a->classes != PPC_CLASSES_ALL && a->classes != 0) || a->host[0] || a->port || a->pinned_only || a->sigmask ||
           a->diagf || a->flowf || a->vexpr[0];
}

const char *psk_view_words(const struct psk_app *a, char *buf, size_t buflen)
{
    bool chips = (a->classes != PPC_CLASSES_ALL && a->classes != 0) || a->host[0] || a->port || a->pinned_only ||
                 a->sigmask || a->diagf;
    size_t o = 0;

    buf[0] = '\0';
    if (a->flowf) {
        o = (size_t)snprintf(buf, buflen, "%s%s", a->flowf_words, chips ? " · " : "");
    }
    if (o < buflen && (chips || !a->flowf)) {
        psk_filter_words(a->classes, a->host, a->port, a->pinned_only, a->sigmask, a->diagf, buf + o, buflen - o);
    }
    return buf;
}

static void fs_paint(struct psk_app *a)
{
    char n[32];
    char b[64];
    int i;

    for (i = 0; i <= PPC_CLASS_COUNT; i++) {
        bool on = i == 0 ? a->fs_classes == PPC_CLASSES_ALL : a->fs_classes == (uint8_t)(1u << (i - 1));
        lv_obj_t *lb = lv_obj_get_child(a->fs_cls[i], 0);

        /* Only a change is applied: adding a style that is there removes
         * and re-adds it. */
        if (on && a->fs_shown != i) {
            pos_style_add(a->fs_cls[i], POS_STYLE_SELECTED, 0);
            pos_style_add(lb, POS_STYLE_ACCENT_TEXT, 0);
        } else if (!on && a->fs_shown == i) {
            lv_obj_remove_style(a->fs_cls[i], pos_style(POS_STYLE_SELECTED), 0);
            lv_obj_remove_style(lb, pos_style(POS_STYLE_ACCENT_TEXT), 0);
        }
    }
    for (i = 0; i <= PPC_CLASS_COUNT; i++) {
        if (i == 0 ? a->fs_classes == PPC_CLASSES_ALL : a->fs_classes == (uint8_t)(1u << (i - 1))) {
            break;
        }
    }
    a->fs_shown = i <= PPC_CLASS_COUNT ? i : -1;
    psk_text(a->fs_host, a->fs_hostv[0] ? a->fs_hostv : "ANY");
    psk_set_hidden(lv_obj_get_child(a->fs_host_row, 2), a->fs_hostv[0] == '\0');
    if (a->fs_portv) {
        snprintf(b, sizeof(b), "%u", (unsigned)a->fs_portv);
    } else {
        snprintf(b, sizeof(b), "ANY");
    }
    psk_text(a->fs_port, b);
    psk_set_hidden(lv_obj_get_child(a->fs_port_row, 2), a->fs_portv == 0);
    snprintf(b, sizeof(b), "%s · %s HELD", a->fs_pinnedv ? "ON" : "OFF", psk_fmt_count(a->model->pins, n, sizeof(n)));
    psk_text(a->fs_pinned, b);
    if (a->fs_diagv) {
        psk_text(a->fs_sig, psk_diag_plural(a->fs_diagv));
    } else {
        psk_text(a->fs_sig, signal_words(a->fs_sigv));
    }
    /* One flow's packets (protocol 12): shown while the draft keeps it. */
    psk_set_hidden(a->fs_flow_row, a->fs_flowv == 0);
    psk_text(a->fs_flow, a->fs_flowv ? a->flowf_words : "");
}

static void on_fs_class(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));

    a->fs_classes = i == 0 ? PPC_CLASSES_ALL : (uint8_t)(1u << (i - 1));
    fs_paint(a);
}

static void on_fs_row(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));

    if (i == 0) {
        a->fs_hostv[0] = '\0';
    } else if (i == 1) {
        a->fs_portv = 0;
    } else if (i == 4) {
        a->fs_flowv = 0;
    } else if (i == 3) {
        /* Findings (M7): any packet, any finding, then each finding. A
         * diagnosis a diagnosis line chose (M11.1) gives way to them. */
        if (a->fs_diagv) {
            a->fs_diagv = 0;
            a->fs_sigv = 0;
        } else if (a->fs_sigv == 0) {
            a->fs_sigv = PPC_SIG_FINDINGS_ALL;
        } else if (a->fs_sigv == PPC_SIG_FINDINGS_ALL) {
            a->fs_sigv = 0x01;
        } else if (a->fs_sigv >= 0x20) {
            a->fs_sigv = 0;
        } else {
            a->fs_sigv = (uint8_t)(a->fs_sigv << 1);
        }
    } else {
        a->fs_pinnedv = !a->fs_pinnedv;
    }
    fs_paint(a);
}

static void on_fs_clear(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    a->fs_classes = PPC_CLASSES_ALL;
    a->fs_hostv[0] = '\0';
    a->fs_portv = 0;
    a->fs_pinnedv = false;
    a->fs_sigv = 0;
    a->fs_diagv = 0;
    a->fs_flowv = 0;
    if (a->fs_expr) {
        lv_textarea_set_text(a->fs_expr, ""); /* the expression too, on SHOW */
    }
    fs_paint(a);
}

/* The field's text with the spaces at its ends dropped. */
static const char *field_text(const struct psk_app *a, char *buf, size_t n)
{
    const char *t = a->fs_expr ? lv_textarea_get_text(a->fs_expr) : "";
    size_t b = 0;
    size_t e = strlen(t);

    while (t[b] == ' ') {
        b++;
    }
    while (e > b && t[e - 1] == ' ') {
        e--;
    }
    snprintf(buf, n, "%.*s", (int)(e - b), t + b);
    return buf;
}

static void on_fs_show(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    bool to_packets = a->fs_to_packets;
    char x[PPC_EXPR_LINE];
    bool expr_new = strcmp(field_text(a, x, sizeof(x)), a->vexpr) != 0;

    /* The chips at once; a changed expression is the helper's to take: the
     * sheet goes when it says vexpr.ok, and stays to say where it is wrong
     * when it says vexpr.bad (protocol 13). */
    psk_set_view_flow(a, a->fs_classes, a->fs_hostv, a->fs_portv, a->fs_pinnedv, a->fs_sigv, a->fs_diagv,
                      a->fs_flowv == a->flowf ? a->fs_flowv : 0, a->flowf_words);
    if (expr_new) {
        a->fs_close_on_ok = true;
        psk_vexpr_apply(a, x);
        psk_fsheet_expr_paint(a);
        if (a->vx_bad) { /* it could not even be sent */
            a->fs_close_on_ok = false;
            psk_fsheet_expr_reveal(a);
        }
        return;
    }
    psk_fsheet_hide(a);
    if (to_packets) {
        psk_select_tab(a, PSK_TAB_PACKETS);
    }
}

/* ---- the EXPRESSION (EVIDENCE OUT, protocol 13; EVIDENCE.md §2) -------------------------------- */

static void on_fs_apply(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    char x[PPC_EXPR_LINE];

    a->fs_close_on_ok = false;
    psk_vexpr_apply(a, field_text(a, x, sizeof(x)));
    psk_fsheet_expr_paint(a);
}

static void on_fs_eclear(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    lv_textarea_set_text(a->fs_expr, "");
    a->fs_close_on_ok = false;
    psk_vexpr_apply(a, "");
    psk_fsheet_expr_paint(a);
}

/* A quick term: appended to what the field holds, with "and". */
static void on_fs_term(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    char x[PPC_EXPR_LINE];
    char b[PPC_EXPR_LINE + PSK_XO_TERM];

    if (i < 0 || i >= PSK_FS_TERMS || !a->fs_term_text[i][0]) {
        return;
    }
    psk_xo_append(field_text(a, x, sizeof(x)), a->fs_term_text[i], b, sizeof(b));
    if (strlen(b) < PPC_EXPR_LINE) {
        lv_textarea_set_text(a->fs_expr, b);
    }
}

/* The field tapped: the system's touch keyboard, in the tall shape (the
 * wide one has the keyboard base), as Browser and RIFT ask for it. */
static void on_fs_field(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    if (!a->wide && !pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_show(POCKETOS_KB_DONE, NULL, NULL);
    }
    lv_obj_scroll_to_view_recursive(a->fs_expr, LV_ANIM_OFF);
}

/* Enter, or the keyboard's Done: APPLY. */
static void on_fs_ready(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    char x[PPC_EXPR_LINE];

    if (pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_hide();
    }
    a->fs_close_on_ok = false;
    psk_vexpr_apply(a, field_text(a, x, sizeof(x)));
    psk_fsheet_expr_paint(a);
}

/* Esc while the field has the keys: one level back, as everywhere else in the
 * app. The text area's own handler runs first and puts the key in the text
 * (rift_focus.c has the same), where it is a character nobody sees and no
 * expression may hold: it is taken out again. */
static void on_fs_key(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);

    if (lv_event_get_key(e) == LV_KEY_ESC) {
        lv_textarea_delete_char(a->fs_expr);
        a->back_pending = true; /* handled by the poll, outside this event */
    }
}

/* SHOW is at the sheet's foot and the field at its head: an expression that
 * was refused is brought on screen with its reason, or SHOW seems dead. */
void psk_fsheet_expr_reveal(struct psk_app *a)
{
    lv_obj_scroll_to_y(a->fsheet, 0, LV_ANIM_OFF);
}

/* A chip (DS §9, 36 px) in a holder that is its target: a quick term. */
static lv_obj_t *term_chip(lv_obj_t *parent, lv_obj_t **word, struct psk_app *a, int index)
{
    lv_obj_t *h = psk_box(parent);
    lv_obj_t *c;

    lv_obj_set_size(h, LV_SIZE_CONTENT, POCKETUI_TOUCH_MIN);
    lv_obj_set_style_min_width(h, POCKETUI_TOUCH_MIN, 0);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_radius(h, POCKETUI_RADIUS, 0);
    lv_obj_add_flag(h, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(h, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    pos_style_add(h, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_user_data(h, (void *)(intptr_t)index);
    lv_obj_add_event_cb(h, on_fs_term, LV_EVENT_CLICKED, a);
    c = pocketui_label(h, "", POS_STYLE_CHIP);
    pos_style_add(c, POS_STYLE_CHIP_OFF, 0);
    lv_label_set_long_mode(c, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(c, LV_SIZE_CONTENT);
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_flag(h, LV_OBJ_FLAG_HIDDEN);
    *word = c;
    return h;
}

static void build_expr(struct psk_app *a, lv_obj_t *card)
{
    lv_obj_t *r;
    lv_obj_t *b;
    int i;

    pocketui_label(card, psk_xo_expr_word(PSK_XO_E_HEAD), POS_STYLE_CAPTION);
    a->fs_expr = pocketui_text_field(card, psk_xo_expr_word(PSK_XO_E_HINT), true);
    lv_textarea_set_max_length(a->fs_expr, PPC_EXPR_LINE - 1);
    /* In the focus group only while the sheet shows: Tab, and the keys,
     * stay the app's (M9) */
    lv_group_remove_obj(a->fs_expr);
    lv_obj_add_event_cb(a->fs_expr, on_fs_field, LV_EVENT_CLICKED, a);
    lv_obj_add_event_cb(a->fs_expr, on_fs_ready, LV_EVENT_READY, a);
    lv_obj_add_event_cb(a->fs_expr, on_fs_key, LV_EVENT_KEY, a);
    a->fs_enote = pocketui_label(card, "", POS_STYLE_CAPTION);
    lv_label_set_long_mode(a->fs_enote, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(a->fs_enote, LV_PCT(100));
    r = psk_box(card);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, POCKETUI_TOUCH_MIN);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, PSK_GAP, 0);
    a->fs_eclear = psk_button(r, psk_xo_expr_word(PSK_XO_E_CLEAR), false, on_fs_eclear, a);
    lv_obj_set_flex_grow(a->fs_eclear, 1);
    lv_obj_set_height(a->fs_eclear, POCKETUI_TOUCH_MIN);
    a->fs_apply = psk_button(r, psk_xo_expr_word(PSK_XO_E_APPLY), false, on_fs_apply, a);
    lv_obj_set_flex_grow(a->fs_apply, 1);
    lv_obj_set_height(a->fs_apply, POCKETUI_TOUCH_MIN);
    /* quick terms from the context, each appended with "and" */
    b = pocketui_label(card, psk_xo_expr_word(PSK_XO_E_TERMS), POS_STYLE_CAPTION);
    a->fs_terms = psk_box(card);
    lv_obj_set_width(a->fs_terms, LV_PCT(100));
    lv_obj_set_height(a->fs_terms, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->fs_terms, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(a->fs_terms, PSK_GAP, 0);
    lv_obj_set_user_data(a->fs_terms, b); /* its caption, hidden with it */
    for (i = 0; i < PSK_FS_TERMS; i++) {
        a->fs_term[i] = term_chip(a->fs_terms, &a->fs_term_word[i], a, i);
    }
    a->fs_help = pocketui_label(card, "", POS_STYLE_TEXT_SECONDARY);
    lv_label_set_long_mode(a->fs_help, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(a->fs_help, LV_PCT(100));
}

/* The three filters told apart: a block of three keyed lines. */
static void build_filters(struct psk_app *a, lv_obj_t *card)
{
    int i;

    a->fs_filters = psk_box(card);
    pos_style_add(a->fs_filters, POS_STYLE_SLAB, 0);
    lv_obj_set_style_radius(a->fs_filters, POCKETUI_RADIUS, 0);
    lv_obj_set_width(a->fs_filters, LV_PCT(100));
    lv_obj_set_height(a->fs_filters, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->fs_filters, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(a->fs_filters, 12, 0);
    lv_obj_set_style_pad_row(a->fs_filters, 4, 0);
    pocketui_label(a->fs_filters, psk_xo_expr_word(PSK_XO_E_FILTERS), POS_STYLE_CAPTION);
    for (i = 0; i < PSK_FS_FILTERS; i++) {
        a->fs_fkey[i] = pocketui_label(a->fs_filters, "", POS_STYLE_ROW_TITLE);
        lv_obj_set_style_margin_top(a->fs_fkey[i], 4, 0);
        a->fs_fval[i] = pocketui_label(a->fs_filters, "", POS_STYLE_CAPTION);
        lv_label_set_long_mode(a->fs_fval[i], LV_LABEL_LONG_WRAP);
        lv_obj_set_width(a->fs_fval[i], LV_PCT(100));
    }
}

void psk_fsheet_expr_paint(struct psk_app *a)
{
    char terms[PSK_FS_TERMS][PSK_XO_TERM];
    char keys[PSK_FS_FILTERS][32];
    char vals[PSK_FS_FILTERS][PSK_XO_LINE];
    char words[PSK_VIEW_WORDS + PPC_EXPR_LINE];
    char chips[PSK_VIEW_WORDS];
    char b[PPC_EXPR_LINE + 96];
    unsigned n;
    int i;

    if (!psk_fsheet_shown(a)) {
        return;
    }
    /* what the helper said: the canonical text, or where it went wrong */
    if (a->vx_wait) {
        pocketui_text_field_set_error(a->fs_expr, NULL);
        psk_text(a->fs_enote, psk_xo_expr_word(PSK_XO_E_CHECKING));
        psk_tone(a->fs_enote, -1, false);
    } else if (a->vx_bad && a->model->have_vexpr && !a->model->vx.ok) {
        char x[PPC_EXPR_LINE];

        field_text(a, x, sizeof(x));
        const char *raw = lv_textarea_get_text(a->fs_expr);
        uint32_t lead = 0;

        field_text(a, x, sizeof(x));
        pocketui_text_field_set_error(a->fs_expr, psk_xo_vexpr_bad(a->model->vx.text, a->model->vx.pos, x, b, sizeof(b)));
        /* the caret where it went wrong (the helper counts past the spaces
         * the line drops at its start) */
        while (raw[lead] == ' ') {
            lead++;
        }
        lv_textarea_set_cursor_pos(a->fs_expr, (int32_t)(lead + a->model->vx.pos));
        psk_text(a->fs_enote, "");
    } else {
        pocketui_text_field_set_error(a->fs_expr, NULL);
        psk_fit_words(a->fs_enote, psk_xo_vexpr_ok(a->vexpr, b, sizeof(b)));
        psk_tone(a->fs_enote, -1, false);
    }
    psk_set_hidden(a->fs_enote, lv_label_get_text(a->fs_enote)[0] == '\0');
    /* quick terms: INSPECT's packet, the flow the list is held to */
    n = psk_xo_terms(a->model, a->flowf ? a->flowf : a->fw_id, terms, PSK_FS_TERMS);
    for (i = 0; i < PSK_FS_TERMS; i++) {
        bool on = (unsigned)i < n;

        snprintf(a->fs_term_text[i], sizeof(a->fs_term_text[i]), "%s", on ? terms[i] : "");
        psk_text(a->fs_term_word[i], a->fs_term_text[i]);
        psk_set_hidden(a->fs_term[i], !on);
    }
    psk_set_hidden(a->fs_terms, n == 0);
    psk_set_hidden(lv_obj_get_user_data(a->fs_terms), n == 0);
    psk_fit_words(a->fs_help, psk_xo_expr_help());
    /* the three filters */
    psk_view_words(a, chips, sizeof(chips));
    psk_xo_list_words(chips, a->vexpr, words, sizeof(words));
    n = psk_xo_filters(psk_cfilter_label(a->cfilter), a->model->air, psk_reopened(a), words, keys, vals,
                       PSK_FS_FILTERS);
    for (i = 0; i < PSK_FS_FILTERS; i++) {
        psk_text(a->fs_fkey[i], (unsigned)i < n ? keys[i] : "");
        psk_fit_words(a->fs_fval[i], (unsigned)i < n ? vals[i] : "");
    }
}

static void on_fs_cancel(lv_event_t *e)
{
    psk_fsheet_hide(lv_event_get_user_data(e));
}

static lv_obj_t *fs_row(lv_obj_t *parent, const char *key, lv_obj_t **value, const char *action, struct psk_app *a,
                        intptr_t index)
{
    lv_obj_t *r = psk_box(parent);
    lv_obj_t *k;
    lv_obj_t *act;

    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(r, POCKETUI_ROW_H, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 8, 0);
    pos_style_add(r, POS_STYLE_DIVIDER, 0);
    pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(r, (void *)index);
    lv_obj_add_event_cb(r, on_fs_row, LV_EVENT_CLICKED, a);
    k = pocketui_label(r, key, POS_STYLE_TEXT_SECONDARY);
    lv_obj_set_width(k, LV_SIZE_CONTENT);
    *value = pocketui_label(r, "", POS_STYLE_VALUE);
    lv_label_set_long_mode(*value, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(*value, 1);
    lv_obj_set_flex_grow(*value, 1);
    lv_obj_set_style_text_align(*value, LV_TEXT_ALIGN_RIGHT, 0);
    act = pocketui_label(r, action, POS_STYLE_CAPTION);
    pos_style_add(act, POS_STYLE_ACCENT_TEXT, 0);
    return r;
}

void psk_fsheet_build(struct psk_app *a)
{
    lv_obj_t *card;
    lv_obj_t *grid;
    lv_obj_t *buttons;
    lv_obj_t *b;
    int i;

    a->fsheet = psk_box(a->frame);
    lv_obj_add_flag(a->fsheet, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(a->fsheet, LV_OBJ_FLAG_CLICKABLE);
    pos_style_add(a->fsheet, POS_STYLE_SCREEN, 0);
    lv_obj_set_size(a->fsheet, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(a->fsheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(a->fsheet, PSK_TAB_H + 14, 0);
    lv_obj_set_style_pad_bottom(a->fsheet, 8, 0);
    /* Tall at a large text size and in landscape: the sheet scrolls. */
    lv_obj_add_flag(a->fsheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(a->fsheet, LV_DIR_VER);

    card = pocketui_card(a->fsheet);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(card, 12, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    pocketui_label(card, "Filter packets", POS_STYLE_TITLE);
    build_expr(a, card);
    pocketui_label(card, "PROTOCOL", POS_STYLE_CAPTION);
    grid = psk_box(card);
    lv_obj_set_width(grid, LV_PCT(100));
    lv_obj_set_height(grid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, PSK_GAP, 0);
    lv_obj_set_style_pad_row(grid, PSK_GAP, 0);
    /* Room for the selected outline, which is drawn outside its button. */
    lv_obj_set_style_pad_all(grid, 3, 0);
    for (i = 0; i <= PPC_CLASS_COUNT; i++) {
        b = psk_button(grid, class_choice[i], false, on_fs_class, a);
        lv_obj_set_height(b, PSK_TAB_H);
        lv_obj_set_width(b, LV_PCT(31)); /* three to a row */
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
        a->fs_cls[i] = b;
    }
    a->fs_host_row = fs_row(card, "Host", &a->fs_host, "CLEAR", a, 0);
    a->fs_port_row = fs_row(card, "Port", &a->fs_port, "CLEAR", a, 1);
    fs_row(card, "Pinned only", &a->fs_pinned, "", a, 2);
    fs_row(card, "Findings", &a->fs_sig, "CHANGE", a, 3);
    a->fs_flow_row = fs_row(card, "Flow", &a->fs_flow, "CLEAR", a, 4);
    lv_obj_add_flag(a->fs_flow_row, LV_OBJ_FLAG_HIDDEN);
    b = pocketui_label(card,
                       "Host and port come from FILTER BY in INSPECT or from a packet's ends; the EXPRESSION takes "
                       "any address, port or word.",
                       POS_STYLE_TEXT_SECONDARY);
    lv_label_set_long_mode(b, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(b, LV_PCT(100));
    build_filters(a, card);

    buttons = psk_box(card);
    lv_obj_set_width(buttons, LV_PCT(100));
    lv_obj_set_height(buttons, POCKETUI_TOUCH_MIN);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(buttons, PSK_GAP, 0);
    b = psk_button(buttons, "CANCEL", false, on_fs_cancel, a);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_height(b, POCKETUI_TOUCH_MIN);
    b = psk_button(buttons, "CLEAR ALL", false, on_fs_clear, a);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_height(b, POCKETUI_TOUCH_MIN);
    b = psk_button(buttons, "SHOW", true, on_fs_show, a);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_height(b, POCKETUI_TOUCH_MIN);
    lv_obj_add_flag(a->fsheet, LV_OBJ_FLAG_HIDDEN);
    a->fs_shown = -1;
    /* Off the active screen while it does not show (a layout pass walks
     * every object of the active screen, hidden or not). */
    a->fs_park = lv_obj_create(NULL);
    lv_obj_remove_style_all(a->fs_park);
    lv_obj_set_parent(a->fsheet, a->fs_park);
}

void psk_fsheet_show(struct psk_app *a, bool to_packets)
{
    a->fs_classes = a->classes;
    snprintf(a->fs_hostv, sizeof(a->fs_hostv), "%s", a->host);
    a->fs_portv = a->port;
    a->fs_pinnedv = a->pinned_only;
    a->fs_sigv = a->sigmask;
    a->fs_diagv = a->diagf;
    a->fs_flowv = a->flowf;
    a->fs_to_packets = to_packets;
    a->fs_close_on_ok = false;
    a->vx_bad = false;
    if (lv_obj_get_parent(a->fsheet) != a->frame) {
        lv_obj_set_parent(a->fsheet, a->frame);
    }
    if (!lv_obj_get_group(a->fs_expr)) {
        pos_input_add_obj(a->fs_expr);
    }
    lv_textarea_set_text(a->fs_expr, a->vexpr);
    fs_paint(a);
    psk_set_hidden(a->fsheet, false);
    psk_fsheet_expr_paint(a);
    lv_obj_scroll_to_y(a->fsheet, 0, LV_ANIM_OFF);
    lv_obj_move_foreground(a->fsheet);
}

void psk_fsheet_hide(struct psk_app *a)
{
    if (!a->fsheet) {
        return;
    }
    a->fs_close_on_ok = false;
    psk_set_hidden(a->fsheet, true);
    if (pos_input_focused() == a->fs_expr) {
        /* the keys are the app's again (M9) */
        if (pocketos_shell_keyboard_visible()) {
            pocketos_shell_keyboard_hide();
        }
        pos_input_focus(a->frame);
    }
    if (a->fs_expr && lv_obj_get_group(a->fs_expr)) {
        lv_group_remove_obj(a->fs_expr);
    }
    if (a->fs_park && lv_obj_get_parent(a->fsheet) != a->fs_park) {
        lv_obj_set_parent(a->fsheet, a->fs_park);
    }
}

bool psk_fsheet_shown(const struct psk_app *a)
{
    return a->fsheet && !lv_obj_has_flag(a->fsheet, LV_OBJ_FLAG_HIDDEN);
}

/* ---- the diagnosis sheet (M11.1) --------------------------------------------------------- *
 *
 * The DNS or TCP diagnosis line by line: how far it can be trusted, then the
 * summary and each kind of finding or non-finding there is, with its
 * severity in words and colour (status_ok, plain, status_warn with `!`), an
 * explanation, and where it leads: LIST its packets, or OPEN the packet it
 * names. Repainted while it shows, as the helper's diag line comes. */

static void ds_export(struct psk_app *a);

static void on_ds_row(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    unsigned i = (unsigned)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));

    if (i < a->ds_n) {
        struct psk_diag_line l = a->ds_lines[i];

        if (l.go == PSK_GO_EXPORT) {
            ds_export(a); /* EVIDENCE OUT: over the sheet, which stays under it */
            return;
        }
        psk_diag_go(a, &l);
    }
}

static void on_ds_close(lv_event_t *e)
{
    psk_dsheet_hide(lv_event_get_user_data(e));
}

void psk_dsheet_build(struct psk_app *a)
{
    lv_obj_t *card;
    lv_obj_t *b;
    lv_obj_t *buttons;
    int i;

    a->dsheet = psk_box(a->frame);
    lv_obj_add_flag(a->dsheet, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(a->dsheet, LV_OBJ_FLAG_CLICKABLE);
    pos_style_add(a->dsheet, POS_STYLE_SCREEN, 0);
    lv_obj_set_size(a->dsheet, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(a->dsheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(a->dsheet, PSK_TAB_H + 14, 0);
    lv_obj_set_style_pad_bottom(a->dsheet, 8, 0);
    lv_obj_add_flag(a->dsheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(a->dsheet, LV_DIR_VER);

    card = pocketui_card(a->dsheet);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(card, 8, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    a->ds_title = pocketui_label(card, "", POS_STYLE_TITLE);
    a->ds_note = pocketui_label(card, "", POS_STYLE_TEXT_SECONDARY);
    lv_label_set_long_mode(a->ds_note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(a->ds_note, LV_PCT(100));
    for (i = 0; i < PSK_DIAG_LINES; i++) {
        lv_obj_t *r = psk_box(card);
        lv_obj_t *left = psk_box(r);

        lv_obj_set_width(r, LV_PCT(100));
        lv_obj_set_height(r, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(r, POCKETUI_ROW_H, 0);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(r, 8, 0);
        lv_obj_set_style_pad_ver(r, 8, 0);
        pos_style_add(r, POS_STYLE_DIVIDER, 0);
        pos_style_add(r, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(r, (void *)(intptr_t)i);
        lv_obj_add_event_cb(r, on_ds_row, LV_EVENT_CLICKED, a);
        lv_obj_set_width(left, 1);
        lv_obj_set_flex_grow(left, 1);
        lv_obj_set_height(left, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(left, 2, 0);
        lv_obj_add_flag(left, LV_OBJ_FLAG_EVENT_BUBBLE);
        /* PORT: what kind of statement the line is, over it (DS §59.14) */
        a->ds_tag[i] = pocketui_label(left, "", POS_STYLE_CAPTION);
        lv_obj_add_flag(a->ds_tag[i], LV_OBJ_FLAG_HIDDEN);
        a->ds_text[i] = pocketui_label(left, "", POS_STYLE_VALUE);
        lv_label_set_long_mode(a->ds_text[i], LV_LABEL_LONG_WRAP);
        lv_obj_set_width(a->ds_text[i], LV_PCT(100));
        a->ds_why[i] = pocketui_label(left, "", POS_STYLE_CAPTION);
        lv_label_set_long_mode(a->ds_why[i], LV_LABEL_LONG_WRAP);
        lv_obj_set_width(a->ds_why[i], LV_PCT(100));
        a->ds_go[i] = pocketui_label(r, "", POS_STYLE_CAPTION);
        pos_style_add(a->ds_go[i], POS_STYLE_ACCENT_TEXT, 0);
        a->ds_tone[i] = -1;
        a->ds_row[i] = r;
    }
    buttons = psk_box(card);
    lv_obj_set_width(buttons, LV_PCT(100));
    lv_obj_set_height(buttons, POCKETUI_TOUCH_MIN);
    lv_obj_set_style_margin_top(buttons, 8, 0);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    b = psk_button(buttons, "CLOSE", true, on_ds_close, a);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_height(b, POCKETUI_TOUCH_MIN);
    lv_obj_add_flag(a->dsheet, LV_OBJ_FLAG_HIDDEN);
}

/* FLOW (protocol 12): a device's sheet and a router's lead to their flows
 * as their last line, when the address is known. */
static void ds_flows_line(struct psk_app *a)
{
    const struct psk_model *m = a->model;
    const char *host = NULL;
    bool router = false;
    uint32_t i;

    if (!psk_flows_offered(a) || m->air || a->ds_n >= PSK_DIAG_LINES) {
        return;
    }
    if (a->ds_kind == PSK_DIAG_DEVICE) {
        for (i = 0; i < m->net.nhosts && i < PPC_NET_WIRE_HOSTS; i++) {
            if (strcmp(m->net.host[i].mac, a->ds_mac) == 0 && m->net.host[i].ip[0]) {
                host = m->net.host[i].ip;
                break;
            }
        }
    } else if (a->ds_kind == PSK_DIAG_PORT && a->ds_port.what == PSK_PSH_TILE && a->ds_port.tile == PSK_TILE_ROUTERS) {
        host = psk_flow_router(m);
        router = true;
    } else if (a->ds_kind == PSK_DIAG_PORT && a->ds_port.what == PSK_PSH_RTR && a->ds_port.key[0]) {
        host = a->ds_port.key;
        router = true;
    }
    if (host && host[0]) {
        psk_flow_go_line(&a->ds_lines[a->ds_n++], router, host);
    }
}

/* EVIDENCE OUT: what the sheet's EXPORT… exports - a device's packets (by
 * its address, else its MAC), a finding's (NETWORK's event, PORT's TO
 * CHECK). false for a sheet that exports nothing of its own. */
static bool ds_scope(const struct psk_app *a, struct psk_xo_scope *s, unsigned *from)
{
    const struct psk_model *m = a->model;
    char arg[PPC_HOST_TEXT];
    uint32_t i;

    if (a->ds_kind == PSK_DIAG_DEVICE) {
        const char *ip = "";

        for (i = 0; i < m->net.nhosts && i < PPC_NET_WIRE_HOSTS; i++) {
            if (strcmp(m->net.host[i].mac, a->ds_mac) == 0) {
                ip = m->net.host[i].ip;
                break;
            }
        }
        psk_xo_scope_device(s, ip, a->ds_mac);
        *from = PSK_XO_DEVICE;
        return true;
    }
    if (a->ds_kind == PSK_DIAG_FINDING) {
        psk_xo_scope_finding(s, psk_xo_finding_net(&a->ds_event, arg, sizeof(arg)),
                             psk_net_event_title(a->ds_event.kind), a->ds_event.ip);
        *from = PSK_XO_FINDING;
        return true;
    }
    if (a->ds_kind == PSK_DIAG_PORT && a->ds_port.what == PSK_PSH_EVENT) {
        psk_xo_scope_finding(s, psk_xo_finding_port(&a->ds_port.ev, arg, sizeof(arg)),
                             psk_port_event_title(a->ds_port.ev.kind), a->ds_port.ev.a);
        *from = PSK_XO_FINDING;
        return true;
    }
    return false;
}

/* ... as the sheet's last line, while an export can be asked for (a stopped
 * or reopened capture; not while capturing, as SAVE). */
static void ds_export_line(struct psk_app *a)
{
    struct psk_xo_scope s;
    unsigned from;
    struct psk_diag_line *l;

    if (a->ds_n >= PSK_DIAG_LINES || !psk_export_offered(a) || !ds_scope(a, &s, &from)) {
        return;
    }
    l = &a->ds_lines[a->ds_n++];
    memset(l, 0, sizeof(*l));
    l->sev = PSK_SEV_NOTE;
    l->go = PSK_GO_EXPORT;
    snprintf(l->text, sizeof(l->text), "%s", psk_xo_entry_title());
    snprintf(l->why, sizeof(l->why), "%s", psk_xo_entry_sub(from));
}

static void ds_export(struct psk_app *a)
{
    struct psk_xo_scope s;
    unsigned from;

    if (ds_scope(a, &s, &from)) {
        psk_export_open(a, from, &s);
    }
}

/* A line's severity as a colour over its own role; only a change is applied. */
static void ds_tone(struct psk_app *a, int i, int sev)
{
    if (a->ds_tone[i] == sev) {
        return;
    }
    lv_obj_remove_style(a->ds_text[i], pos_style(POS_STYLE_STATUS_OK_TEXT), 0);
    lv_obj_remove_style(a->ds_text[i], pos_style(POS_STYLE_STATUS_WARN_TEXT), 0);
    if (sev == PSK_SEV_OK) {
        pos_style_add(a->ds_text[i], POS_STYLE_STATUS_OK_TEXT, 0);
    } else if (sev == PSK_SEV_WARN) {
        pos_style_add(a->ds_text[i], POS_STYLE_STATUS_WARN_TEXT, 0);
    }
    a->ds_tone[i] = sev;
}

void psk_dsheet_paint(struct psk_app *a)
{
    static const char *const title[PSK_DIAG_ALL] = { "DNS diagnosis", "TCP diagnosis", "DHCP diagnosis",
                                                     "ARP diagnosis", "Network",       "Finding",
                                                     "Device",        "Port" };
    char note[512];
    unsigned i;
    bool present = psk_capture_present(a);

    if (a->ds_kind == PSK_DIAG_PORT) {
        /* PORT (protocol 11): a tile, an event, a neighbour or a router,
         * from the lists as they are now; each line says its kind. */
        a->ds_n = psk_port_sheet_lines(a->model, (unsigned)a->cfilter, &a->ds_port, a->ds_lines, PSK_DIAG_LINES);
        psk_text(a->ds_title, psk_port_sheet_title(&a->ds_port));
        psk_text(a->ds_note, psk_port_sheet_note(a->model, (unsigned)a->cfilter, &a->ds_port, note, sizeof(note)));
    } else if (a->ds_kind == PSK_DIAG_FINDING) {
        /* The event as the helper tells it now (it may have been seen
         * again); when it has left the helper's ring, as it was. */
        const struct ppc_evt_net_event *now = psk_net_event_same(a->model, &a->ds_event);

        if (now) {
            a->ds_event = *now;
        }
        a->ds_n = psk_net_event_lines(&a->ds_event, a->ds_lines, PSK_DIAG_LINES);
    } else if (a->ds_kind == PSK_DIAG_DEVICE) {
        /* A device and what names it (R4), from the lists as they are now. */
        a->ds_n = psk_net_device_lines(a->model, a->ds_mac, a->ds_lines, PSK_DIAG_LINES);
    } else {
        a->ds_n = psk_diag_lines(a->model, a->ds_kind, a->ds_lines, PSK_DIAG_LINES);
    }
    if (a->ds_kind != PSK_DIAG_PORT) {
        psk_text(a->ds_title, title[a->ds_kind < PSK_DIAG_ALL ? a->ds_kind : 0]);
        psk_text(a->ds_note, psk_diag_confidence(a->model, a->ds_kind, note, sizeof(note)));
    }
    ds_flows_line(a);
    ds_export_line(a);
    for (i = 0; i < PSK_DIAG_LINES; i++) {
        const struct psk_diag_line *l = &a->ds_lines[i];
        char t[sizeof(l->text) + 4];
        bool go;

        psk_set_hidden(a->ds_row[i], i >= a->ds_n);
        if (i >= a->ds_n) {
            continue;
        }
        /* status_warn always with `!` and a word (DS §59.2). */
        snprintf(t, sizeof(t), "%s%s", l->sev == PSK_SEV_WARN ? "! " : "", l->text);
        psk_text(a->ds_text[i], t);
        psk_text(a->ds_tag[i], psk_port_tag_word(l->tag));
        psk_set_hidden(a->ds_tag[i], l->tag == PSK_TAG_NONE);
        ds_tone(a, (int)i, l->sev);
        psk_text(a->ds_why[i], l->why);
        go = present && l->go != PSK_GO_NONE;
        psk_text(a->ds_go[i], !go                       ? ""
                              : l->go == PSK_GO_OPEN    ? "OPEN"
                              : l->go == PSK_GO_FLOWS   ? "FLOWS"
                              : l->go == PSK_GO_EXPORT  ? psk_xo_word(PSK_XO_W_GO)
                                                        : "LIST");
        psk_set_hidden(a->ds_go[i], !go);
        if (go) {
            lv_obj_add_flag(a->ds_row[i], LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_clear_flag(a->ds_row[i], LV_OBJ_FLAG_CLICKABLE);
        }
    }
}

void psk_dsheet_show(struct psk_app *a, unsigned kind)
{
    a->ds_kind = kind < PSK_DIAG_ALL && kind != PSK_DIAG_NET ? kind : PSK_DIAG_DNS;
    if (a->ds_kind == PSK_DIAG_PORT) {
        a->port_due = true; /* PORT's sheets come with PORT's lists */
    } else {
        a->net_due = true; /* what DHCP, ARP and a finding show comes with the lists */
    }
    psk_dsheet_paint(a);
    psk_set_hidden(a->dsheet, false);
    lv_obj_scroll_to_y(a->dsheet, 0, LV_ANIM_OFF);
    lv_obj_move_foreground(a->dsheet);
}

void psk_dsheet_hide(struct psk_app *a)
{
    if (a->dsheet) {
        psk_set_hidden(a->dsheet, true);
    }
}

bool psk_dsheet_shown(const struct psk_app *a)
{
    return a->dsheet && !lv_obj_has_flag(a->dsheet, LV_OBJ_FLAG_HIDDEN);
}
