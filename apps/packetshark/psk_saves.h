/*
 * PacketShark's saved captures, as the app lists and deletes them (M8;
 * ADR-016 rules 9 and 10): the capture files the capture helper wrote to
 * the captures folder (/root/Captures on the unit, ppc_captures_dir()):
 * .pcapng since EVIDENCE OUT, .pcap from a classic save or one made before.
 *
 * The shell never opens a capture: it reads the folder's names, sizes and
 * dates, and removes one file when the owner confirms. Since R5 a capture
 * can be reopened, by its name, by a new and confined helper (protocol 10,
 * ADR-016 amendment 6, accepted 2026-12-02); the shell still reads no byte of it. Only names the
 * helper could have made (ppc_save_name_ok()) are listed or deleted, only
 * regular files, and never through a link, so nothing outside the folder
 * can be named. No packet byte is read here: the shell stays free of the
 * decoder (docs/apps/PACKETSHARK.md §3).
 *
 * Pure C, no LVGL (tests/psk_session_test.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_SAVES_H
#define PSK_SAVES_H

#include "pocketpcap/ppc_proto.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PSK_SAVES_SCAN 512 /* entries of the folder looked at, at most */

struct psk_saved {
    char name[PPC_SAVE_NAME];
    uint64_t bytes;
    int64_t mtime; /* seconds since 1970 */
};

/* The newest `max` saved captures, newest first. Returns how many were put
 * in out; *count and *bytes (either may be NULL) get the totals of every
 * capture in the folder. A folder that is not there is an empty one. */
int psk_saves_list(struct psk_saved *out, int max, uint32_t *count, uint64_t *bytes);

/* Delete one saved capture by name, and its session record (the same name,
 * .json; R1.0) when it has one. 0, or -1 when the name is not one the
 * helper makes, is not a regular file in the folder, or cannot be removed
 * (the record is then left as well). */
int psk_saves_delete(const char *name);

/* "JUST NOW", "12 MIN AGO", "3 H AGO", "5 D AGO"; "" when either clock
 * reading is from before the clock was set. */
const char *psk_saves_age(int64_t mtime, int64_t now, char *buf, size_t buflen);

/* ---- CAPTURES: captures and exports together (EVIDENCE OUT, protocol 13;
 * docs/apps/packetshark/EVIDENCE.md §3, §4) ---------------------------------
 *
 * The CAPTURES workspace lists both kinds of file the helper makes in the
 * folder: a capture (ppc_save_name_ok: "capture-...pcapng" once SAVE writes
 * pcapng, "capture-...pcap" from a classic save or one made before) and an
 * export (ppc_export_name_ok: "export-<stamp>-<scope>.pcapng|pcap|csv|html").
 * The same rules as the saved captures': names the helper makes only,
 * single-name regular files only, never through a link; names, sizes and
 * dates are read, no byte of a file. A capture is deleted with its session
 * record; an export alone (it has none). */

enum psk_file_kind { PSK_FILE_CAPTURE = 0, PSK_FILE_EXPORT };

/* What the workspace shows: every file, captures only, or exports only. */
enum psk_files_show { PSK_FILES_ALL = 0, PSK_FILES_CAPTURES, PSK_FILES_EXPORTS, PSK_FILES_SHOWS };

struct psk_file {
    char name[PPC_EXPORT_NAME];
    uint8_t kind;   /* enum psk_file_kind */
    uint8_t format; /* enum ppc_export_format, as the name's extension says */
    uint8_t scope;  /* an export's: enum ppc_export_scope, as its name says; PPC_XS_ALL for a capture */
    bool record;    /* a capture whose session record (.json) is beside it */
    uint64_t bytes;
    int64_t mtime;  /* seconds since 1970 */
};

struct psk_files_totals {
    uint32_t captures;   /* every capture in the folder, shown or not */
    uint32_t exports;
    uint64_t bytes;      /* both kinds together */
    bool free_known;     /* the folder exists and its file system said */
    uint64_t free_bytes; /* what an unprivileged writer may still use */
};

/* What a name is: a capture or an export the helper makes, its format and
 * (an export's) scope; the size and date are not read. 0, or -1 when the
 * name is neither. */
int psk_file_of(const char *name, struct psk_file *out);

/* The newest `max` files of `show` (enum psk_files_show), newest first;
 * returns how many were put in out. t (may be NULL) gets the folder's
 * totals and its free space. A folder that is not there is an empty one. */
int psk_files_list(struct psk_file *out, int max, unsigned show, struct psk_files_totals *t);

/* Delete one file of the workspace by name: a capture with its session
 * record (psk_saves_delete), an export alone. 0, or -1 as psk_saves_delete. */
int psk_files_delete(const char *name);

#endif
