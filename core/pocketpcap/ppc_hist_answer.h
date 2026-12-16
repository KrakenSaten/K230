/*
 * pocketpcap history's answers (RECORDER, protocol 14;
 * docs/apps/packetshark/RECORDER.md §5): a parsed `hist`, `hevents` or
 * `hflows` and a history in, the lines of its answer out, so the helper
 * needs a call for the three and none of their figures.
 *
 * Bounded: hist at most PPC_HIST_COLS lines and two, hevents at most
 * PPC_HIST_EVT_PAGE and one, hflows at most PPC_HIST_FLOW_MAX and one, each
 * at most PPC_LINE_MAX bytes. Nothing is kept between calls.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_HIST_ANSWER_H
#define PPC_HIST_ANSWER_H

#include "ppc_hist.h"
#include "ppc_proto.h"

/* One whole line, its '\n' included; not 0 ends the answer there. */
typedef int (*ppc_hist_emit)(void *ctx, const char *line, int len);

/* c->kind is PPC_CMD_HIST, PPC_CMD_HEVENTS or PPC_CMD_HFLOWS. The lines
 * written; -1 when c is another command, h is NULL or holds no session (the
 * caller says `error nohist`: nothing was written), or emit refused. */
int ppc_hist_answer(const struct ppc_hist *h, const struct ppc_cmd *c, ppc_hist_emit emit, void *ctx);

/* The `rec.info` line's figures. 0, or -1 when h holds no session. */
int ppc_hist_rec_info(const struct ppc_hist *h, struct ppc_evt_rec_info *out);

#endif
