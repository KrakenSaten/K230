/*
 * PacketShark's COMPARE (ADR-016 amendment 14, docs/apps/packetshark/
 * REFERENCE.md): the words for the places a reference is kept from, and for
 * what the helper found when this capture was held against one.
 *
 * Pure: it reads the model and formats text. It says SAME, DIFFERS or CAN'T
 * TELL and on what; never why something differs, nor that it is a fault.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_REF_H
#define PSK_REF_H

#include "psk_model.h"
#include "psk_saves.h"

struct psk_ref_line {
    bool differs;       /* its tag is drawn with the accent */
    bool go;            /* a place that can be compared with */
    char tag[32];       /* "DIFFERS", "SAME", "NEW DEVICE"; "" none */
    char text[96];
    char why[448];      /* "" none */
};

/* What was typed as a place's name in a file: capitals, '_' for a space.
 * 0, or -1 when it holds something no name may, or nothing. */
int psk_ref_place_from(const char *typed, char *out, size_t n);
/* A place as the screen writes it. */
const char *psk_ref_place_text(const char *place, char *buf, size_t n);

/* A capture that can be kept or compared, as far as the shell knows (the
 * helper decides): stopped or reopened, not AIR, a mirror port's traffic or
 * a recording's stretch. */
bool psk_ref_offered(const struct psk_model *m, bool available, bool stretch);

/* The places: those of the same gateway first, then the newest. file[] are
 * the CAPTURES entries of kind PSK_FILE_REFERENCE; order[] gets which of
 * them each line is. How many. */
unsigned psk_ref_places(const struct psk_model *m, const struct psk_file *file, int nfile, int64_t now,
                        struct psk_ref_line *out, uint8_t *order, unsigned max);
const char *psk_ref_places_note(int nfile);
const char *psk_ref_keeps(void); /* what a reference holds, under the button */

/* The comparison: a row each, what differs first, then what they name. */
unsigned psk_ref_rows(const struct psk_model *m, struct psk_ref_line *out, unsigned max);
const char *psk_ref_rows_note(const struct psk_model *m, int64_t now, char *buf, size_t n);

/* Why the helper did not keep, or could not read, one; "" for "ok". */
const char *psk_ref_code_text(const char *code);

#endif
