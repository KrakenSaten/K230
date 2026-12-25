/*
 * The recording's writer (RECORDER; docs/apps/packetshark/RECORDER.md §3;
 * ADR-016 amendment 10): a process of its own that puts a
 * recording's segments and journal on the card, so a slow card never holds
 * the capture up.
 *
 * Why a process. The capture helper is one thread: it reads the socket,
 * answers the app and analyses. A write or a sync on an SD card can take
 * seconds (2.6 s for 40 MB on Unit A, FILES_GATE.md), longer than the
 * kernel's ring lasts under load, and a helper silent for 5 s is killed. The
 * helper may make no process or thread after its drop, so the writer is
 * started before it, as AIR's tuner is.
 *
 *   helper ── a bounded queue in memory ── a pipe ──> writer ──> the folder
 *          <────────── a pipe of fixed status messages ─────────
 *
 * The helper's end never blocks: capture_rec_pump() moves what the pipe
 * takes. The queue keeps room for the journal and for closing a segment;
 * packets get what is left, and are refused when there is none.
 *
 * The writer knows nothing of packets. It is told: open segment n, append
 * these bytes, close and name it, remove segment n, append to the journal,
 * end. It can only name files ppc_rec_seg_name() makes, in the one folder it
 * was given. It leaves root as the helper does (capture_drop()), holds no
 * capture socket, and installs its own system call filter
 * (capture_confine_writer()).
 *
 * Durability:
 *   - a segment grows as ".seg-000123.pcapng.part"; every
 *     CAPTURE_REC_SYNC_MS, or CAPTURE_REC_SYNC_BYTES, it and the journal are
 *     synced, so a power cut takes at most that much and what the card had
 *     not committed;
 *   - closing: synced, renamed without replacing, the folder synced;
 *   - order: a SEG_OPEN record is on the card before the file is made, a
 *     SEG_CLOSE record is written once the file has its name, a SEG_GONE
 *     record is on the card before the file is removed;
 *   - when the helper goes without an end (its pipe closes), the writer
 *     closes the open segment, writes the end as PPC_REC_END_HELPER and
 *     leaves: it outlives the helper by the time that takes and no more.
 *
 * When the card fails. It is said once and for good (NOSPACE, IO), and no
 * file is made or marked as gone after it. A segment the card took only part of is closed
 * after its last whole block, and the journal gets a SEG_CLOSE of the
 * writer's own, PPC_RJS_SALVAGED and with what the file holds; the
 * recorder's for it, if it comes, is left out, as are a SEG_OPEN for a file
 * that is not made and a SEG_GONE for one that stays. A segment that could not be synced or named stays a
 * part file, and the journal then gets no end, so that opening the
 * recording closes it (capture_rec_load()) from what the card really has.
 * A journal about to pass PPC_REC_JOURNAL_MAX, more than is ever read
 * again, is said as NOSPACE while there is still room for its last records.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef CAPTURE_REC_H
#define CAPTURE_REC_H

#include "pocketpcap/ppc_proto.h"
#include "pocketpcap/ppc_rec.h"
#include "pocketpcap/ppc_rjournal.h"

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifndef POS_CAPTURE_TEST_HOOKS
#define POS_CAPTURE_TEST_HOOKS 0
#endif

#define CAPTURE_REC_QUEUE (2u * 1024u * 1024u)
#define CAPTURE_REC_ROOM (192u * 1024u)        /* of it, kept for the journal and a segment's close */
#define CAPTURE_REC_SYNC_MS 5000u
#define CAPTURE_REC_SYNC_BYTES (4u * 1024u * 1024u)

struct capture_rec;

/* Before the helper's drop: make the recording's folder in cap_dirfd (the
 * captures folder; "recording-" and the UTC time, "-2" when taken, or a
 * number while the clock is not set), 0700 and the capture identity's, its
 * journal's head written and synced, and start the writer, which drops and
 * confines itself and says it is ready. NULL with why ("nodir", "nospace",
 * "privilege", "io") and a sentence when any of it failed: nothing is left.
 * The writer lets go of every descriptor and shared mapping of the helper's
 * (a capture socket's ring among them); it is cheapest called before the
 * helper has filled its tables, whose pages the two share until then. */
struct capture_rec *capture_rec_start(int cap_dirfd, char name[PPC_REC_NAME], const char **why, char *text, size_t textlen);

/* The recorder's sink, over the queue. After data() was refused it is
 * refused until the queue is half empty: one long gap, not a thousand
 * short ones. The first data() after an open() is taken from the room kept
 * for the journal, so a file never lacks the blocks it begins with. A piece
 * may be as long as CAPTURE_REC_ROOM, data() longer. */
void capture_rec_sink(struct capture_rec *cr, struct ppc_rec_sink *out);

/* For the helper's poll(): the status pipe, and whether the queue waits for
 * the other pipe (then POLLOUT on *out_fd). */
int capture_rec_fd(const struct capture_rec *cr, int *out_fd, int *want_out);

/* Move what can be moved without blocking, both ways. Cheap when there is
 * nothing to do. A little in the queue waits up to 200 ms for more, so call
 * it every turn and at least once a second, not only when the pipes ask. */
void capture_rec_pump(struct capture_rec *cr);
void capture_rec_card(const struct capture_rec *cr, struct ppc_rec_card *out);
/* Bytes waiting in the queue, its high-water mark, and refusals so far. */
void capture_rec_queue(const struct capture_rec *cr, uint32_t *waiting, uint32_t *high, uint64_t *refused);

/* No more will come: the writer finishes and leaves. capture_rec_done() is 1
 * once it has (all synced), -1 when it ended badly, 0 while it works;
 * capture_rec_pump() goes on meanwhile. A helper that leaves pumps until
 * capture_rec_fd() gives -1 for *out_fd: then the writer has everything and
 * finishes alone. capture_rec_free() before that gives up what still waits;
 * before anything was recorded (a START that failed later) it takes the
 * folder away again. */
void capture_rec_finish(struct capture_rec *cr);
int capture_rec_done(const struct capture_rec *cr);
void capture_rec_free(struct capture_rec *cr);

/* ---- opening a recording ------------------------------------------------------------- */

/* The folder of a recording, checked: a plain folder in cap_dirfd of the
 * capture identity's (or this user's), 0700, never through a link. -1 with
 * why: "nofile", "notours", "unsafe". */
int capture_rec_open_dir(int cap_dirfd, const char *name, const char **why);

/* Its journal read whole into memory the caller frees (at most
 * PPC_REC_JOURNAL_MAX), and, when the recording was interrupted, recovery
 * first. Recovery runs only when no end is written and no writer holds the
 * journal's lock ("busy" otherwise), and changes only tails:
 *   - the journal's torn bytes after its last whole record are cut;
 *   - a segment still named ".part" is walked block by block, cut after its
 *     last whole block, synced and given its name; one with no whole packet
 *     is removed;
 *   - RECOVERED and the END (PPC_REC_END_INTERRUPTED) are appended.
 *   - a segment that has its name but no SEG_CLOSE record gets one;
 *   - a segment that cannot be read is left as it is. The rest is returned
 *     closed, the journal on the card is not, and the next opening tries
 *     again;
 *   - a segment closed and not removed whose file is not there gets a
 *     SEG_GONE, as its close had it, so nothing says it is kept. One opened
 *     and never closed needs none: only a close says a file is kept.
 * It adds no packet, no time and no count that is not in the files. Run
 * twice it does nothing the second time. A journal damaged before a whole
 * END is not a torn one: nothing is changed and what stands before the
 * damage is returned, without an end.
 * *len is the journal's whole records'; NULL with why ("nofile", "busy",
 * "badfile", "toolarge", "io"). */
uint8_t *capture_rec_load(int dirfd, size_t *len, const char **why);

/* Segment n of the recording, open for reading and checked as a saved
 * capture is (a plain file of one name, ours); -1 when it is not there. */
int capture_rec_seg_fd(int dirfd, uint32_t n, uint64_t *bytes);

#if POS_CAPTURE_TEST_HOOKS
/* Test builds only (tests/capture_rec_test.c, tests/capture_rec_bench.c):
 * the nth durable step of a kind fails, or is the last thing the process
 * does, in the writer started next or in a recovery here. The kinds:
 * "make", "write", "read" (a segment's walk), "segment" (its sync), "name", "folder" (its sync),
 * "remove", "cut", "journal-make", "jwrite", "journal" (its sync), "jcut".
 * The shipped helper has no such switch. */
#define CAPTURE_REC_TEST_DIED 99
struct capture_rec_fault {
    const char *what;   /* NULL: any kind */
    uint32_t nth;       /* from 1; 0: no fault */
    int err;            /* the errno it fails with; 0: the process ends */
    uint8_t half;       /* a write: half of it is done first */
    uint8_t stays;      /* every later one fails too */
};
void capture_rec_test_fault(const struct capture_rec_fault *f);
/* For a test that does one thing a thousand times: a little does not wait
 * in the queue for more; a sync is counted and not done. */
void capture_rec_test_quick(int no_wait, int no_sync);
/* What the writer gave the card so far, as it last said. */
struct capture_rec_counts {
    uint64_t writes, bytes, syncs;
};
void capture_rec_test_counts(const struct capture_rec *cr, struct capture_rec_counts *out);
pid_t capture_rec_test_pid(const struct capture_rec *cr);
/* The one place a file is made shorter, asked directly. */
int capture_rec_test_cut(int dirfd, const char *name, int fd, uint64_t len);
#endif

#endif
