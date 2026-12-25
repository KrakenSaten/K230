/*
 * A capture behind another screen (ADR-016 amendment 11).
 *
 * When PacketShark is left and the person chose KEEP RUNNING WHEN I LEAVE,
 * its session and its model come here instead of ending, with the choices of
 * the screen that was left; opening PacketShark takes them back. Nothing else
 * changes hands: the helper stays the shell's child, on the same socket, and
 * ends with the shell as it always did.
 *
 * While it is here the helper is read four times a second, nothing is asked
 * of it, and the shell shows its mark (app.h pocketos_shell_set_live). There
 * is one capture (ADR-016 rule 4), so there is one of these.
 *
 * Copyright (c) 2026 Doors authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_BG_H
#define PSK_BG_H

#include "psk_app.h"

#include <stdbool.h>
#include <stdint.h>

#define PSK_BG_POLL_MS 250
#define PSK_BG_LEAVE_MS 3000 /* a recording's helper that was told to go has this long */

/* What of the screen comes back with the capture. */
struct psk_bg_ui {
    enum psk_tab cur;
    enum ppc_keep keep;
    int limit_idx;
    enum ppc_cfilter cfilter;
    char chosen[PPC_IFACE_MAX];
    struct psk_rec_setup rec;
    bool run_full;
    bool run_rec;
    uint32_t run_limit_s;
    bool by_companion;
    bool req_saved;
    int req_saved_limit;
    char req_saved_chosen[PPC_IFACE_MAX];
    uint8_t save_format;
    /* the packet list's own view */
    uint32_t view_id;
    uint8_t sort;
    uint8_t classes;
    char host[PPC_HOST_TEXT];
    uint16_t port;
    bool pinned_only;
    uint8_t sigmask;
    uint8_t diagf;
    uint32_t flowf;
    char flowf_words[128];
    char vexpr[PPC_EXPR_LINE];
};

/* Take the running (or stopped and unsaved) capture. False when the mark
 * cannot be shown: nothing was taken, and the caller ends the capture (rule
 * 76). True: session and model are not the caller's any more. */
bool psk_bg_take(struct psk_session *session, struct psk_model *model, const struct psk_bg_ui *ui);
/* Give it back to PacketShark's new screen; false when there is none.
 * *changed: what happened meanwhile (PSK_CHANGED_*). The mark goes. */
bool psk_bg_give(struct psk_session **session, struct psk_model **model, struct psk_bg_ui *ui, uint64_t *changed);
bool psk_bg_active(void);
/* The shell exits, restarts or turns: ended as leaving ends one. */
void psk_bg_end(void);
/* capture.status with PacketShark not in front (app.h ipc_away). */
void psk_bg_status(const char *method, struct cJSON *result);

/* A sentence or two on a capture that goes on behind another screen or a
 * dark one: for how long, how much, and what ends it; or how it ended. No
 * address and no name of a packet's is in it: it is shown on the lock too. */
void psk_bg_text(const struct psk_model *m, bool rec, bool full, uint32_t limit_s, char *buf, size_t n);
void psk_bg_title(const struct psk_model *m, bool rec, char *buf, size_t n);

#endif
