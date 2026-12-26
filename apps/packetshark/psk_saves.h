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

enum psk_file_kind { PSK_FILE_CAPTURE = 0, PSK_FILE_EXPORT, PSK_FILE_RECORDING, PSK_FILE_REFERENCE /* a place's, ppc_ref_place_of() */ };

/* What the workspace shows: everything, or one kind. */
enum psk_files_show { PSK_FILES_ALL = 0, PSK_FILES_CAPTURES, PSK_FILES_EXPORTS, PSK_FILES_RECORDINGS, PSK_FILES_REFERENCES, PSK_FILES_SHOWS };

struct psk_file {
    char name[PPC_EXPORT_NAME];
    uint8_t kind;   /* enum psk_file_kind */
    uint8_t format; /* enum ppc_export_format, as the name's extension says */
    uint8_t scope;  /* an export's: enum ppc_export_scope, as its name says; PPC_XS_ALL for a capture */
    bool record;    /* a capture whose session record (.json) is beside it */
    uint64_t bytes;
    int64_t mtime;  /* seconds since 1970 */
    /* a recording's (RECORDER, below), from names, sizes and dates alone */
    uint32_t segs;    /* its packet files, whole ones and one still open */
    uint32_t dur_s;   /* about how long it is; 0 not known */
    bool unclosed;    /* a file of it is still open: it is being written, or was interrupted */
};

struct psk_files_totals {
    uint32_t captures;   /* every capture in the folder, shown or not */
    uint32_t exports;
    uint32_t recordings;
    uint32_t references;
    uint64_t bytes;      /* all kinds together */
    uint64_t rec_bytes;  /* of them, the recordings' */
    bool free_known;     /* the folder exists and its file system said */
    uint64_t free_bytes; /* what an unprivileged writer may still use */
};

/* What a name is: a capture, an export or a recording the helper makes, its
 * format and (an export's) scope; the size and date are not read. 0, or -1
 * when the name is none of them. */
int psk_file_of(const char *name, struct psk_file *out);

/* The newest `max` files of `show` (enum psk_files_show), newest first;
 * returns how many were put in out. t (may be NULL) gets the folder's
 * totals and its free space. A folder that is not there is an empty one. */
int psk_files_list(struct psk_file *out, int max, unsigned show, struct psk_files_totals *t);

/* Delete one file of the workspace by name: a capture with its session
 * record (psk_saves_delete), an export alone. 0, or -1 as psk_saves_delete.
 * A recording is not deleted by this: psk_rec_delete(). */
int psk_files_delete(const char *name);

/* ---- recordings (RECORDER, protocol 14; docs/apps/packetshark/RECORDER.md
 * §2; ADR-016 amendment 10, rules 61 and 70) --------------------------------
 *
 * The third kind: a folder of its own, "recording-..." (ppc_rec_name_ok), a
 * real one, never through a link, holding packet files and a journal by the
 * names ppc_proto.h gives (ppc_rec_seg_of, PPC_REC_JOURNAL_FILE). The shell
 * reads names, sizes and dates and opens none of them; whether a recording
 * was interrupted is the helper's to say when it opens it.
 *
 * How long one is follows from its name (the start, UTC) and from when its
 * newest packet file was last written. A file is closed within ten minutes,
 * so a newest file dated much later than the one before it was touched since
 * (a recording that was interrupted is closed when it is first opened), and
 * then the length is not known from here. */

#define PSK_REC_SCAN 2048    /* entries of one recording's folder looked at, at most */
#define PSK_REC_SEG_S 600    /* a packet file is closed after this long at most (PPC_REC_SEG_MS) */
#define PSK_REC_WRITING_S 30 /* one with an open file written this lately is being written */

/* The start a recording's name carries, seconds since 1970 (UTC): 0 when it
 * carries none (the clock was not set). */
int64_t psk_rec_name_start(const char *name);

/* A recording deleted whole: the packet files and the journal, by the names
 * this code makes and only those, then its folder. */
enum psk_rec_del {
    PSK_RDEL_GONE = 0,  /* nothing of it is left */
    PSK_RDEL_LEFT,      /* something in the folder is not the recorder's: that and the folder stay */
    PSK_RDEL_WRITING,   /* it is being written: nothing was removed */
    PSK_RDEL_FAILED     /* not a recording, or a file of it could not be removed */
};
/* writing: the recording this app's helper writes now, "" or NULL none.
 * foreign (may be NULL) gets the first name that is not the recorder's, as
 * far as it is plain text. */
unsigned psk_rec_delete(const char *name, const char *writing, int64_t now, char *foreign, size_t foreignlen);

/* The free space of the file system the captures folder is on, or will be
 * on: the folder is made by the first save or recording. false when it
 * cannot be told. */
bool psk_saves_free(uint64_t *bytes);

#endif
