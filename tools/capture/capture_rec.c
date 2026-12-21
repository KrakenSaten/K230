/*
 * The recording's writer, the queue to it, and recovery: see capture_rec.h.
 *
 * Four parts, in this order:
 *   - the files' durable steps, one function each, so a test can make any
 *     one of them fail or be the last (test builds only);
 *   - what both the writer and recovery need: a segment walked block by
 *     block, a part file closed after its last whole block, and the sums of
 *     the journal's records;
 *   - the writer process;
 *   - the helper's side: starting it, the queue, the two pipes;
 *   - opening a recording, recovery first.
 *
 * Nothing here reads a packet: a block's type, its lengths, its time and
 * its number are all that is looked at, and only to close a file that the
 * recording could not close itself.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "capture_rec.h"

#include "capture_priv.h"
#include "pocketpcap/ppc_pcapng.h"
#include "pocketpcap/ppc_stats.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define READY_MS 3000        /* the writer says it is ready within this, or there is no recording */
#define FREE_MS 1000u        /* how often it says how much room the card has */
#define FLUSH_MS 200u        /* a little in the queue waits this long for more, so a quiet capture */
#define FLUSH_BYTES (32u * 1024u) /* does not wake the writer for each packet */
#define JOURNAL_LAST (512u * 1024u) /* of PPC_REC_JOURNAL_MAX: what may still come once the recorder is told */
#define SEG_WALK_MAX (64ull * 1024u * 1024u) /* a segment is 12 MiB; a file past this is not one */

#define NS_PER_MS 1000000ull

/* What goes down the pipe: this head, then len bytes. Both ends are this
 * program, so it is the struct itself. */
enum msg_type { M_OPEN = 1, M_DATA, M_CLOSE, M_DROP, M_JOURNAL, M_TYPES };
struct msg {
    uint32_t type;
    uint32_t n;   /* the segment */
    uint32_t len;
};
#define MSG_MAX CAPTURE_REC_ROOM             /* the writer takes a message whole, or not at all */
#define IN_MAX (MSG_MAX + 64u * 1024u)
#define PEND_MAX (256u * 1024u)              /* journal records the card had no room for yet */
#define WALK_MAX (128u * 1024u)              /* holds the largest block, and the next one's head */

/* What comes back: always all of it, so one that was not sent is made good
 * by the next. Smaller than PIPE_BUF, so whole or not there. */
struct status {
    uint8_t ready;
    uint8_t done;      /* it has finished; nothing more comes */
    uint8_t good;      /* with done: every file whole, synced and named, the journal ended */
    uint8_t failed;    /* enum ppc_rec_end */
    uint32_t closed;
    uint64_t free_bytes;
    char text[96];     /* why it did not get ready */
#if POS_CAPTURE_TEST_HOOKS
    struct capture_rec_counts counts;
#endif
};

static uint64_t mono_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static uint32_t clip32(uint64_t v)
{
    return v > UINT32_MAX ? UINT32_MAX : (uint32_t)v;
}

static uint64_t less(uint64_t a, uint64_t b)
{
    return a > b ? a - b : 0;
}

/* ---- the durable steps --------------------------------------------------------------------- */

/* Each names what it does, as SAVE's save_sync() does. In a test build any
 * of them can be made to fail, to do half of it, or to be the last thing
 * the process does; the shipped helper has no such switch. */
#if POS_CAPTURE_TEST_HOOKS
static struct capture_rec_fault test_fault;
static uint32_t test_seen;
static uint32_t flush_ms = FLUSH_MS;
static int test_nosync;
static struct capture_rec_counts test_counts;

void capture_rec_test_fault(const struct capture_rec_fault *f)
{
    memset(&test_fault, 0, sizeof(test_fault));
    if (f) {
        test_fault = *f;
    }
    test_seen = 0;
}

void capture_rec_test_quick(int no_wait, int no_sync)
{
    flush_ms = no_wait ? 0 : FLUSH_MS;
    test_nosync = no_sync;
}

/* 1 when this step is the one, or one of them. */
static int test_hit(const char *what)
{
    if (test_fault.nth == 0 || (test_fault.what && strcmp(test_fault.what, what) != 0)) {
        return 0;
    }
    test_seen++;
    return test_seen == test_fault.nth || (test_fault.stays && test_seen > test_fault.nth);
}

/* The step fails (1, errno set), or the process ends here. */
static int step_fails(const char *what)
{
    if (strcmp(what, "segment") == 0 || strcmp(what, "journal") == 0 || strcmp(what, "folder") == 0) {
        test_counts.syncs++;
    }
    if (!test_hit(what)) {
        return 0;
    }
    if (test_fault.err == 0) {
        _exit(CAPTURE_REC_TEST_DIED);
    }
    errno = test_fault.err;
    return 1;
}

static ssize_t step_write(int fd, const void *p, size_t n, const char *what)
{
    ssize_t k = 0;

    test_counts.writes++;
    if (test_hit(what)) {
        if (test_fault.half && n > 1) {
            k = write(fd, p, n / 2u);
        }
        if (test_fault.err == 0) {
            _exit(CAPTURE_REC_TEST_DIED);
        }
        if (k <= 0) {
            errno = test_fault.err;
            return -1;
        }
    } else {
        k = write(fd, p, n);
    }
    test_counts.bytes += k > 0 ? (uint64_t)k : 0;
    return k;
}
#else
#define flush_ms FLUSH_MS

static int step_fails(const char *what)
{
    (void)what;
    return 0;
}

static ssize_t step_write(int fd, const void *p, size_t n, const char *what)
{
    (void)what;
    return write(fd, p, n);
}
#endif

static int rec_sync(int fd, const char *what)
{
    if (step_fails(what)) {
        return -1;
    }
#if POS_CAPTURE_TEST_HOOKS
    if (test_nosync) {
        return 0;
    }
#endif
    return fsync(fd);
}

/* The one place a file is made shorter (ADR-016 amendment 10, rule 68): the
 * journal, or the part file a segment is written as, in this recording's
 * folder, which fd is open on and which still has that name there. Never a
 * file with a second name or of another kind, never a segment that has its
 * final name, and never longer: nothing is filled in. */
static int rec_cut(int dirfd, const char *name, int fd, uint64_t len, const char *what)
{
    struct stat held;
    struct stat named;
    int part = 0;

    if (step_fails(what)) {
        return -1;
    }
    if (fstatat(fd, "", &held, AT_EMPTY_PATH) != 0 || fstatat(dirfd, name, &named, AT_SYMLINK_NOFOLLOW) != 0) {
        return -1;
    }
    if ((strcmp(name, PPC_REC_JOURNAL_FILE) != 0 && (ppc_rec_seg_of(name, &part) == 0 || !part)) ||
        !S_ISREG(held.st_mode) || held.st_nlink != 1 || named.st_dev != held.st_dev || named.st_ino != held.st_ino ||
        held.st_size < 0 || len > (uint64_t)held.st_size) {
        errno = EPERM;
        return -1;
    }
    return len == (uint64_t)held.st_size ? 0 : ftruncate(fd, (off_t)len);
}

static int rec_remove(int dirfd, const char *name)
{
    return step_fails("remove") ? -1 : unlinkat(dirfd, name, 0);
}

static int rec_write(int fd, const uint8_t *p, size_t n, const char *what)
{
    while (n) {
        ssize_t k = step_write(fd, p, n, what);

        if (k < 0 && errno == EINTR) {
            continue;
        }
        if (k <= 0) {
            errno = k == 0 ? ENOSPC : errno;
            return -1;
        }
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

/* A whole part file takes its final name, as save_publish() gives SAVE's
 * theirs: never over a file that is there. */
static int rec_publish(int dirfd, const char *part, const char *name)
{
    struct stat sb;

    if (step_fails("name")) {
        return -1;
    }
    if (renameat2(dirfd, part, dirfd, name, RENAME_NOREPLACE) == 0) {
        return 0;
    }
    if (errno != EINVAL && errno != ENOSYS) {
        return -1;
    }
    if (fstatat(dirfd, name, &sb, AT_SYMLINK_NOFOLLOW) == 0) {
        errno = EEXIST;
        return -1;
    }
    return renameat(dirfd, part, dirfd, name);
}

/* ---- names --------------------------------------------------------------------------------- */

#define PART_NAME (PPC_REC_SEG_NAME + 8u)

/* The two names of segment n (from 1 to 999999): ppc_rec_seg_name()'s, and
 * the one it has while it is written. */
static void seg_names(uint32_t n, char name[PPC_REC_SEG_NAME], char part[PART_NAME])
{
    ppc_rec_seg_name(n, name, PPC_REC_SEG_NAME);
    snprintf(part, PART_NAME, ".%s.part", name);
}

/* ---- a segment, block by block --------------------------------------------------------------- */

#define BT_SHB 0x0A0D0D0Au
#define BT_IDB 0x00000001u
#define BT_EPB 0x00000006u
#define EPB_PACKETID 5u

static uint32_t le16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | (le16(p + 2) << 16);
}

struct walk {
    uint64_t good;      /* where the last whole block ends */
    uint32_t packets;
    uint32_t first_id;  /* epb_packetid of the first and last one; 0 none */
    uint32_t last_id;
    uint64_t first_ns;  /* their times */
    uint64_t last_ns;
    uint8_t shb;
    uint8_t idb;
};

/* A whole Enhanced Packet Block of len bytes: its lengths hold, its options
 * end inside it. Its number and time are noted; its data is not looked at. */
static int epb_take(const uint8_t *b, uint32_t len, struct walk *w)
{
    uint32_t cap = len >= 32u ? le32(b + 20) : 0;
    uint32_t at;
    uint32_t id = 0;

    if (len < 32u || le32(b + 8) != 0 || cap > len - 32u || ((cap + 3u) & ~3u) > len - 32u) {
        return 0;
    }
    at = 28u + ((cap + 3u) & ~3u);
    while (at + 4u <= len - 4u) {
        uint32_t code = le16(b + at);
        uint32_t vl = le16(b + at + 2);

        if (code == 0) {
            break;
        }
        if (((vl + 3u) & ~3u) > len - 4u - at - 4u) {
            return 0;
        }
        if (code == EPB_PACKETID && vl == 8u && le32(b + at + 8) == 0) {
            id = le32(b + at + 4);
        }
        at += 4u + ((vl + 3u) & ~3u);
    }
    w->last_ns = ((uint64_t)le32(b + 12) << 32) | le32(b + 16);
    w->last_id = id;
    if (w->packets++ == 0) {
        w->first_ns = w->last_ns;
        w->first_id = id;
    }
    return 1;
}

/* Whether the len bytes at b are the next whole block of a segment: one
 * section, then one interface, then packets and what else a file may have. */
static int block_take(const uint8_t *b, uint32_t len, struct walk *w)
{
    uint32_t type = le32(b);

    if (le32(b + len - 4u) != len) {
        return 0;
    }
    if (!w->shb) {
        w->shb = type == BT_SHB && len >= 28u && le32(b + 8) == 0x1A2B3C4Du;
        return w->shb;
    }
    if (type == BT_SHB || (type == BT_IDB && (w->idb || len < 20u)) || (type == BT_EPB && !w->idb)) {
        return 0;
    }
    if (type == BT_IDB) {
        w->idb = 1;
    }
    return type != BT_EPB || epb_take(b, len, w);
}

/* Walk the segment fd from its start, in pieces of b (WALK_MAX bytes), up
 * to the first block that is not whole or not one. 0, or -1 when it could
 * not be read. */
static int seg_walk(int fd, uint8_t *b, struct walk *w)
{
    size_t have = 0;
    size_t at = 0;

    memset(w, 0, sizeof(*w));
    if (lseek(fd, 0, SEEK_SET) != 0) {
        return -1;
    }
    for (;;) {
        uint32_t len = have - at >= 12u ? le32(b + at + 4) : 0;
        ssize_t k;

        if (have - at >= 12u && (len < 12u || (len & 3u) || len > PPC_PCAPNG_BLOCK_MAX)) {
            return 0;
        }
        if (len && have - at >= len) {
            if (!block_take(b + at, len, w)) {
                return 0;
            }
            at += len;
            w->good += len;
            continue;
        }
        memmove(b, b + at, have - at);
        have -= at;
        at = 0;
        k = read(fd, b + have, WALK_MAX - have);
        if (k < 0 && errno == EINTR) {
            continue;
        }
        if (k <= 0) {
            return k < 0 ? -1 : 0;
        }
        have += (size_t)k;
    }
}

/* ---- the sums of a journal ------------------------------------------------------------------- */

/* What the records say so far. The writer keeps it of the records that
 * pass it, recovery of the ones it reads, so either can write an end that
 * says what the recording held and nothing more. */
struct tally {
    struct ppc_rj_session s;
    struct ppc_rj_seg open; /* the latest segment opened and not closed; n 0 none */
    uint32_t last_ms;       /* the last moment a record knows of */
    uint32_t max_n;         /* the highest segment named */
    uint32_t last_closed;   /* the highest one closed: a close at or below it is a repeat */
    uint32_t salvaged_n;
    uint32_t salvaged_packets;
    uint32_t closed;        /* segments */
    uint32_t gone;
    uint64_t frames, held, shed, kdrop, ifdrop;
    uint64_t written, unwritten;       /* as the buckets have them */
    uint64_t seg_packets, seg_bytes;   /* of every segment closed */
    uint64_t gone_packets, gone_bytes;
    uint8_t have_session;
    uint8_t have_end;
};

static void later(struct tally *t, uint32_t ms)
{
    t->last_ms = ms > t->last_ms ? ms : t->last_ms;
}

/* A segment's first SEG_CLOSE. Segments close by rising number, so one
 * that is not above the last is said again, to set PPC_RJS_PROTECTED
 * (ppc_rjournal.h): its packets and bytes are counted already, and so is
 * its removal if it has gone. */
static int first_close(const struct tally *t, const struct ppc_rj_rec *r)
{
    return r->type == PPC_RJ_SEG_CLOSE && r->u.seg.n > t->last_closed;
}

static void tally_add(struct tally *t, const struct ppc_rj_rec *r)
{
    switch (r->type) {
    case PPC_RJ_SESSION:
        if (!t->have_session) {
            t->have_session = 1;
            t->s = r->u.session;
        }
        break;
    case PPC_RJ_BUCKET: {
        const struct ppc_rj_bucket *b = &r->u.bucket;

        /* a short one ended before its time: only its start is known */
        later(t, (b->index + (b->flags & PPC_RJB_SHORT ? 0u : 1u)) * PPC_RJ_BUCKET_MS);
        t->frames += b->frames;
        t->held += b->held;
        t->shed += b->shed;
        t->kdrop += b->kdrop;
        t->ifdrop += b->ifdrop;
        t->written += b->written;
        t->unwritten += b->unwritten;
        break;
    }
    case PPC_RJ_EVENT:
        later(t, r->u.event.t_ms);
        break;
    case PPC_RJ_MARK:
        later(t, r->u.mark.at_ms);
        break;
    case PPC_RJ_NOTE:
        later(t, r->u.note.t_ms);
        break;
    case PPC_RJ_SEG_OPEN:
        later(t, r->u.seg.t0_ms);
        t->open = r->u.seg;
        t->max_n = r->u.seg.n > t->max_n ? r->u.seg.n : t->max_n;
        break;
    case PPC_RJ_SEG_CLOSE:
        if (!first_close(t, r)) {
            break;
        }
        later(t, r->u.seg.t1_ms);
        t->last_closed = r->u.seg.n;
        t->closed++;
        t->seg_packets += r->u.seg.packets;
        t->seg_bytes += r->u.seg.bytes;
        t->max_n = r->u.seg.n > t->max_n ? r->u.seg.n : t->max_n;
        if (r->u.seg.flags & PPC_RJS_SALVAGED) {
            t->salvaged_n = r->u.seg.n;
            t->salvaged_packets = r->u.seg.packets;
        }
        if (t->open.n == r->u.seg.n) {
            t->open.n = 0;
        }
        break;
    case PPC_RJ_SEG_GONE:
        t->gone++;
        t->gone_packets += r->u.seg.packets;
        t->gone_bytes += r->u.seg.bytes;
        break;
    case PPC_RJ_END:
        t->have_end = 1;
        break;
    default:
        break;
    }
}

/* A time no later than the recording may be long: a clock set forward while
 * a segment was open must not make a minute of it a year. */
static uint32_t in_session(const struct tally *t, uint64_t ms)
{
    uint64_t most = t->have_session && t->s.limit_s ? t->s.limit_s * 1000ull : UINT32_MAX;

    return (uint32_t)(ms > most ? most : ms);
}

/* The end of a recording that did not write its own. Its counts are those
 * of the journal's buckets and of the files: at least so much was seen. A
 * packet a bucket counted as written and no file holds was not written.
 * What was lost after the last bucket is not known, so neither is the sum. */
static void tally_end(const struct tally *t, unsigned why, struct ppc_rj_end *e)
{
    uint64_t sent = t->written > t->seg_packets ? t->written : t->seg_packets;

    memset(e, 0, sizeof(*e));
    e->t_ms = in_session(t, t->last_ms);
    e->why = (uint8_t)why;
    e->written = t->seg_packets;
    e->stored = sent + t->unwritten;
    e->unwritten = e->stored - e->written;
    e->held = t->held;
    e->shed = t->shed;
    e->seen = e->stored + e->held + e->shed;
    e->kdrop = t->kdrop;
    e->ifdrop = t->ifdrop;
    e->removed = t->gone_packets;
    e->segments = (uint32_t)less(t->closed, t->gone);
    e->segments_gone = t->gone;
    e->bytes_kept = less(t->seg_bytes, t->gone_bytes);
    e->bytes_written = t->seg_bytes;
}

/* ---- closing what was left open ---------------------------------------------------------------- */

/* A segment's record from its blocks. Its first packet came t0_ms into the
 * session, by the record written when it was opened; the others as long
 * after it as their times say. Without that record (the journal lost its
 * end, the file did not) its time is the wall clock's since START, or no
 * earlier than the last thing the journal knows. */
static void seg_record(const struct tally *t, uint32_t n, const struct walk *w, uint64_t bytes, struct ppc_rj_seg *s)
{
    int known = t->open.n == n;
    uint32_t t0 = t->last_ms;
    uint64_t span = less(w->last_ns, w->first_ns) / NS_PER_MS;

    if (known) {
        t0 = t->open.t0_ms;
    } else if (t->s.start_wall_ns && w->packets && w->first_ns >= t->s.start_wall_ns) {
        t0 = in_session(t, (w->first_ns - t->s.start_wall_ns) / NS_PER_MS);
    }
    memset(s, 0, sizeof(*s));
    s->n = n;
    s->t0_ms = t0;
    s->t1_ms = in_session(t, t0 + (span > UINT32_MAX ? UINT32_MAX : span));
    s->t1_ms = s->t1_ms < t0 ? t0 : s->t1_ms;
    s->first_seq = w->first_id ? w->first_id : known ? t->open.first_seq : 0;
    s->last_seq = w->last_id ? w->last_id : s->first_seq;
    s->packets = w->packets;
    s->bytes = bytes;
    s->flags = PPC_RJS_SALVAGED;
}

/* The part file of segment n, open as fd for reading and writing, becomes a
 * file of the recording: cut after its last whole block, synced, named, the
 * folder synced. The writer does it when the helper is gone, recovery when
 * both were: one function. 1 with its record in out; 0 when it held no
 * whole packet and was removed; -1 with errno, and then nothing but torn
 * bytes is gone. *cut gets the torn bytes. */
static int salvage(int dirfd, int fd, uint32_t n, const struct tally *t, uint8_t *b, struct ppc_rj_seg *out,
                   uint32_t *cut)
{
    char name[PPC_REC_SEG_NAME];
    char part[PART_NAME];
    struct walk w;
    off_t size = lseek(fd, 0, SEEK_END);

    *cut = 0;
    if (size < 0 || seg_walk(fd, b, &w) != 0) {
        return -1;
    }
    seg_names(n, name, part);
    if (w.packets == 0) {
        if (rec_remove(dirfd, part) != 0) {
            return -1;
        }
        *cut = clip32((uint64_t)size - w.good);
        return 0;
    }
    if ((uint64_t)size > w.good && rec_cut(dirfd, part, fd, w.good, "cut") != 0) {
        return -1;
    }
    if (rec_sync(fd, "segment") != 0 || rec_publish(dirfd, part, name) != 0 || rec_sync(dirfd, "folder") != 0) {
        return -1;
    }
    *cut = clip32((uint64_t)size - w.good);
    seg_record(t, n, &w, w.good, out);
    return 1;
}

/* ---- the writer process -------------------------------------------------------------------------- */

struct writer {
    int dirfd;
    int jfd;
    int in;
    int out;             /* -1 once the helper is gone */
    int fd;              /* the open segment's part file; -1 none */
    uint32_t n;          /* its number */
    uint32_t closed;     /* the newest segment that has its name */
    uint32_t salvaged;   /* one closed here, not as the recorder asked: its record is written already */
    uint32_t gone[8];    /* the latest the journal says are gone, and that may be removed */
    uint32_t ngone;
    uint8_t failed;      /* enum ppc_rec_end: said once, for good */
    uint8_t jdead;       /* the journal cannot be added to any more */
    uint8_t unnamed;     /* a part file could not be closed: opening the recording will */
    uint8_t seg_dirty, dir_dirty, j_dirty;
    uint8_t say;         /* the helper is to be told */
    uint64_t unsynced;   /* bytes since the last sync */
    uint64_t dirty_ms;   /* when the first of them was written */
    uint64_t said_ms;
    uint64_t jlen;       /* the journal's whole records */
    struct tally t;
    size_t have;
    size_t npend;
    uint8_t buf[IN_MAX];
    uint8_t pend[PEND_MAX];
    uint8_t walk[WALK_MAX];
};

static void failed(struct writer *w, int err)
{
    if (!w->failed) {
        w->failed = err == ENOSPC || err == EDQUOT ? PPC_REC_END_NOSPACE : PPC_REC_END_IO;
        w->say = 1;
    }
}

static void dirty(struct writer *w, size_t n)
{
    if (w->unsynced == 0) {
        w->dirty_ms = mono_ms();
    }
    w->unsynced += n ? n : 1u;
}

static void tell(struct writer *w, struct status *s)
{
    struct statfs fs;
    ssize_t k;

    s->failed = w->failed;
    s->closed = w->closed;
    if (fstatfs(w->dirfd, &fs) == 0) {
        s->free_bytes = (uint64_t)fs.f_bavail * (uint64_t)fs.f_bsize; /* what is left for one that is not root */
    }
#if POS_CAPTURE_TEST_HOOKS
    s->counts = test_counts;
#endif
    if (w->out >= 0) {
        do {
            k = write(w->out, s, sizeof(*s));
        } while (k < 0 && errno == EINTR);
        if (k < 0 && errno == EAGAIN) {
            w->say = 1; /* the helper is behind with its reading: at the next turn */
            w->said_ms = mono_ms();
            return;
        }
        if (k < 0) {
            close(w->out); /* it is gone; the end of its pipe says so too */
            w->out = -1;
        }
    }
    w->say = 0;
    w->said_ms = mono_ms();
}

static void tell_state(struct writer *w)
{
    struct status s;

    memset(&s, 0, sizeof(s));
    s.ready = 1;
    tell(w, &s);
}

/* The journal's records that wait are added to it. What the card had no
 * room for is cut away again and goes on waiting, so the journal ends with
 * a whole record whatever happens to it, and nothing in it is missing. */
static int journal_flush(struct writer *w)
{
    if (w->jdead) {
        return -1;
    }
    if (w->npend == 0) {
        return 0;
    }
    if (rec_write(w->jfd, w->pend, w->npend, "jwrite") != 0) {
        failed(w, errno);
        if (rec_cut(w->dirfd, PPC_REC_JOURNAL_FILE, w->jfd, w->jlen, "jcut") != 0) {
            w->jdead = 1; /* half a record ends it: more behind it would not be read */
        }
        return -1;
    }
    dirty(w, w->npend);
    w->j_dirty = 1;
    w->jlen += w->npend;
    w->npend = 0;
    return 0;
}

/* Every record so far is on the card. After a sync that failed nobody can
 * say which of its bytes are there, so no more is added. */
static int journal_sync(struct writer *w)
{
    if (journal_flush(w) != 0) {
        return -1;
    }
    if (w->j_dirty && rec_sync(w->jfd, "journal") != 0) {
        failed(w, errno);
        w->jdead = 1;
        return -1;
    }
    w->j_dirty = 0;
    return 0;
}

static void journal_add(struct writer *w, const uint8_t *p, size_t n, const struct ppc_rj_rec *r)
{
    if (w->npend + n > PEND_MAX) {
        journal_flush(w);
    }
    if (w->npend + n > PEND_MAX || w->jlen + w->npend + n > PPC_REC_JOURNAL_MAX) {
        w->jdead = 1; /* no room for long: the journal ends where it is, and not with a hole */
    }
    if (w->jlen + w->npend + n > PPC_REC_JOURNAL_MAX - JOURNAL_LAST) {
        /* longer than a journal may be to be opened again: the recording
         * ends, as at its budget, and its last records still fit */
        failed(w, ENOSPC);
    }
    if (!w->jdead) {
        memcpy(w->pend + w->npend, p, n);
        w->npend += n;
        tally_add(&w->t, r);
    }
}

/* A record of the writer's own. */
static void journal_own(struct writer *w, const struct ppc_rj_rec *r)
{
    uint8_t b[PPC_RJ_REC_MAX];
    int n = ppc_rj_put(b, sizeof(b), r);

    if (n > 0) {
        journal_add(w, b, (size_t)n, r);
    }
}

/* The open segment is closed after its last whole block, with a record that
 * says what it holds: the helper is gone, or the card took only part of it. */
static void close_short(struct writer *w)
{
    struct ppc_rj_rec r;
    uint32_t cut;
    int rc;

    if (w->fd < 0) {
        return;
    }
    memset(&r, 0, sizeof(r));
    rc = salvage(w->dirfd, w->fd, w->n, &w->t, w->walk, &r.u.seg, &cut);
    if (rc < 0) {
        failed(w, errno);
        w->unnamed = 1;
    } else if (rc > 0) {
        r.type = PPC_RJ_SEG_CLOSE;
        journal_own(w, &r);
        w->closed = w->n;
        w->salvaged = w->n;
    }
    close(w->fd);
    w->fd = -1;
    w->seg_dirty = 0;
    w->say = 1;
}

/* The open segment could not be synced, named, or its name synced: which of
 * its bytes are on the card is not known here. It is left as it is, and the
 * recording without an end: opening it reads what the card really has. */
static void give_up(struct writer *w, int err)
{
    failed(w, err);
    close(w->fd);
    w->fd = -1;
    w->seg_dirty = 0;
    w->unnamed = 1;
}

static void sync_all(struct writer *w)
{
    if (w->fd >= 0 && w->seg_dirty) {
        if (rec_sync(w->fd, "segment") != 0) {
            give_up(w, errno);
        }
        w->seg_dirty = 0;
    }
    if (w->dir_dirty) {
        if (rec_sync(w->dirfd, "folder") != 0) {
            failed(w, errno);
        }
        w->dir_dirty = 0;
    }
    journal_sync(w);
    w->unsynced = 0;
}

static void do_open(struct writer *w, uint32_t n)
{
    char name[PPC_REC_SEG_NAME];
    char part[PART_NAME];

    close_short(w); /* never: the recorder closes one before it opens the next */
    if (w->failed || n <= w->closed || n > 999999u) {
        return;
    }
    /* its record first, on the card: a file there is always one the journal
     * names, with the time its packets are counted from. With it goes the
     * close of the one before. */
    if (journal_sync(w) != 0) {
        return;
    }
    seg_names(n, name, part);
    w->fd = step_fails("make") ? -1
                               : openat(w->dirfd, part, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (w->fd < 0) {
        failed(w, errno);
        return;
    }
    w->n = n;
    w->dir_dirty = 1;
    w->unsynced = 0;
    dirty(w, 0);
}

static void do_data(struct writer *w, const uint8_t *p, uint32_t len)
{
    if (w->fd < 0) {
        return; /* it failed: said already */
    }
    if (rec_write(w->fd, p, len, "write") != 0) {
        failed(w, errno);
        close_short(w);
        return;
    }
    w->seg_dirty = 1;
    dirty(w, len);
}

static void do_close(struct writer *w, uint32_t n, const uint8_t *p, uint32_t len)
{
    char name[PPC_REC_SEG_NAME];
    char part[PART_NAME];

    if (w->fd < 0 || n != w->n) {
        return;
    }
    do_data(w, p, len);
    if (w->fd < 0) {
        return;
    }
    seg_names(n, name, part);
    if (rec_sync(w->fd, "segment") != 0 || rec_publish(w->dirfd, part, name) != 0 ||
        rec_sync(w->dirfd, "folder") != 0) {
        give_up(w, errno);
        return;
    }
    close(w->fd);
    w->fd = -1;
    w->seg_dirty = 0;
    w->dir_dirty = 0;
    w->unsynced = w->j_dirty || w->npend ? 1u : 0; /* its bytes are on the card */
    w->closed = n;
    w->say = 1;
}

static void do_drop(struct writer *w, uint32_t n)
{
    char name[PPC_REC_SEG_NAME];
    char part[PART_NAME];
    unsigned i;

    for (i = 0; i < 8u && w->gone[i] != n; i++) {
    }
    if (n == 0 || i == 8u) {
        return; /* the journal does not say that it goes */
    }
    w->gone[i] = 0;
    /* the record that it goes is on the card first, or it stays */
    if (journal_sync(w) != 0) {
        return;
    }
    seg_names(n, name, part);
    if (rec_remove(w->dirfd, name) != 0 && errno != ENOENT) {
        failed(w, errno);
    }
    w->say = 1;
}

/* Whether a record the recorder wrote says what became true. It is written
 * before its answer can be known: a segment that failed here was closed
 * short, with a record of its own, or not at all; none is opened or
 * removed after a failure, as the recording is over and what it has is all
 * it will have; and an end says every file is whole. */
static int still_true(const struct writer *w, const struct ppc_rj_rec *r)
{
    switch (r->type) {
    case PPC_RJ_SEG_OPEN:
        return !w->failed;
    case PPC_RJ_SEG_CLOSE:
        return r->u.seg.n <= w->closed && r->u.seg.n != w->salvaged;
    case PPC_RJ_SEG_GONE:
        return !w->failed && r->u.seg.n <= w->closed;
    case PPC_RJ_END:
        return !w->unnamed;
    default:
        return 1;
    }
}

static void do_journal(struct writer *w, const uint8_t *p, uint32_t len)
{
    struct ppc_rj_rec r;

    while (len) {
        int k = ppc_rj_get(p, len, &r);

        if (k <= 0) {
            failed(w, EIO); /* never: the recorder writes whole records */
            return;
        }
        if (still_true(w, &r)) {
            journal_add(w, p, (size_t)k, &r);
            if (r.type == PPC_RJ_SEG_GONE) {
                w->gone[w->ngone++ % 8u] = r.u.seg.n;
            }
        }
        p += k;
        len -= (uint32_t)k;
    }
}

/* The whole messages in buf; what is left of the last one stays. 0, or -1
 * when they cannot be read. */
static int take_messages(struct writer *w)
{
    size_t at = 0;

    while (w->have - at >= sizeof(struct msg)) {
        struct msg m;
        const uint8_t *p = w->buf + at + sizeof(m);

        memcpy(&m, w->buf + at, sizeof(m));
        if (m.type == 0 || m.type >= M_TYPES || m.len > MSG_MAX) {
            failed(w, EIO);
            return -1;
        }
        if (w->have - at - sizeof(m) < m.len) {
            break;
        }
        switch (m.type) {
        case M_OPEN:
            do_open(w, m.n);
            break;
        case M_DATA:
            do_data(w, p, m.len);
            break;
        case M_CLOSE:
            do_close(w, m.n, p, m.len);
            break;
        case M_DROP:
            do_drop(w, m.n);
            break;
        default:
            do_journal(w, p, m.len);
            break;
        }
        at += sizeof(m) + m.len;
    }
    memmove(w->buf, w->buf + at, w->have - at);
    w->have -= at;
    journal_flush(w);
    return 0;
}

/* Wait for the helper, at most until something is due. 1 when there is
 * something to read, or its end. */
static int wait_in(const struct writer *w)
{
    uint64_t now = mono_ms();
    uint64_t due = w->said_ms + FREE_MS;
    struct pollfd p = { w->in, POLLIN, 0 };
    struct timespec ts;

    if (w->unsynced && w->dirty_ms + CAPTURE_REC_SYNC_MS < due) {
        due = w->dirty_ms + CAPTURE_REC_SYNC_MS;
    }
    if (w->say && now + FLUSH_MS < due) {
        due = now + FLUSH_MS; /* it did not take the last one */
    }
    due = less(due, now);
    ts.tv_sec = (time_t)(due / 1000u);
    ts.tv_nsec = (long)(due % 1000u) * 1000000L;
    return ppoll(&p, 1, &ts, NULL) > 0;
}

/* From ready to the end. What the process returns: 0 when every file is
 * whole, synced and named and the journal has its end. */
static int write_on(struct writer *w)
{
    struct status last;
    uint64_t until;
    int good;

    tell_state(w);
    for (;;) {
        uint64_t now;

        if (wait_in(w)) {
            ssize_t k = read(w->in, w->buf + w->have, IN_MAX - w->have);

            if (k == 0 || (k < 0 && errno != EINTR && errno != EAGAIN)) {
                break; /* the helper finished, or is gone */
            }
            if (k > 0) {
                w->have += (size_t)k;
                if (take_messages(w) != 0) {
                    break;
                }
            }
        }
        now = mono_ms();
        if (w->unsynced && (now - w->dirty_ms >= CAPTURE_REC_SYNC_MS || w->unsynced >= CAPTURE_REC_SYNC_BYTES)) {
            sync_all(w);
        }
        if (w->say || now - w->said_ms >= FREE_MS) {
            tell_state(w);
        }
    }
    /* The end. Half a message is what a dead helper left: not taken. */
    close_short(w);
    if (!w->t.have_end && !w->unnamed) {
        struct ppc_rj_rec r;

        memset(&r, 0, sizeof(r));
        r.type = PPC_RJ_END;
        tally_end(&w->t, PPC_REC_END_HELPER, &r.u.end);
        journal_own(w, &r);
    }
    sync_all(w);
    good = !w->failed && !w->jdead && w->npend == 0;
    memset(&last, 0, sizeof(last));
    last.ready = 1;
    last.done = 1;
    last.good = (uint8_t)good;
    w->say = 1;
    for (until = mono_ms() + FREE_MS; w->say && w->out >= 0;) {
        struct pollfd p = { w->out, POLLOUT, 0 };
        struct timespec ts = { 0, 100000000L };

        tell(w, &last);
        if (!w->say || mono_ms() >= until || ppoll(&p, 1, &ts, NULL) < 0) {
            break;
        }
    }
    return good ? 0 : 1;
}

/* Every descriptor but the n in keep (3 and up, in order) is closed. */
static void close_others(const int *keep, int n)
{
    unsigned from = 3;
    int i;

    for (i = 0; i <= n; i++) {
        unsigned to = i < n ? (unsigned)keep[i] : ~0u;

        if (i == n || to > from) {
            unsigned last = i < n ? to - 1u : ~0u;
            int done = 0;

#ifdef SYS_close_range
            done = syscall(SYS_close_range, from, last, 0u) == 0;
#endif
            if (!done) {
                long max = sysconf(_SC_OPEN_MAX);
                long fd;

                max = max < 1024 ? 1024 : max > 1048576 ? 1048576 : max;
                for (fd = (long)from; fd <= (long)last && fd < max; fd++) {
                    close((int)fd);
                }
            }
        }
        from = to + 1u;
    }
}

/* Memory the helper shares with anyone is let go. A capture socket's ring
 * is one such mapping, and it holds the socket open as a descriptor does.
 * 0, or -1 when what is mapped cannot be read. */
static int unmap_shared(void)
{
    size_t cap = 1u << 20;
    char *text = malloc(cap);
    size_t have = 0;
    ssize_t k = 0;
    char *line;
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);

    while (text && fd >= 0 && have < cap - 1u && (k = read(fd, text + have, cap - 1u - have)) > 0) {
        have += (size_t)k;
    }
    if (fd >= 0) {
        close(fd);
    }
    if (!text || fd < 0 || k != 0 || have == 0) {
        free(text);
        return -1;
    }
    text[have] = '\0';
    for (line = text; *line;) {
        char *end = strchr(line, '\n');
        unsigned long a = 0;
        unsigned long b = 0;
        char perms[8] = "";

        if (end) {
            *end = '\0';
        }
        if (sscanf(line, "%lx-%lx %7s", &a, &b, perms) == 3 && perms[3] == 's' && b > a) {
            munmap((void *)a, b - a);
        }
        if (!end) {
            break;
        }
        line = end + 1;
    }
    free(text);
    return 0;
}

static void not_ready(int out, const char *text)
{
    struct status s;

    memset(&s, 0, sizeof(s));
    snprintf(s.text, sizeof(s.text), "%s", text);
    while (write(out, &s, sizeof(s)) < 0 && errno == EINTR) {
    }
    _exit(1);
}

/* The child. Nothing of the helper's is kept but the folder, the journal
 * and the two pipes: not the shell's socket on 0 and 1, not the capture's
 * lock, not its socket or the socket's ring, not the tuner's pipes, not the
 * log. Then it leaves root, confines itself and says it is ready. */
static void writer_main(int dirfd, int jfd, int in, int out) __attribute__((noreturn));
static void writer_main(int dirfd, int jfd, int in, int out)
{
    struct capture_priv p;
    struct writer *w;
    struct sigaction sa;
    sigset_t none;
    int fds[4];
    int sig;
    int root;
    int i;

    /* above the standard three, whatever the helper had there; taken one
     * after the other, so in order */
    fds[0] = fcntl(dirfd, F_DUPFD_CLOEXEC, 3);
    fds[1] = fcntl(jfd, F_DUPFD_CLOEXEC, fds[0] < 0 ? 3 : fds[0] + 1);
    fds[2] = fcntl(in, F_DUPFD_CLOEXEC, fds[1] < 0 ? 3 : fds[1] + 1);
    fds[3] = fcntl(out, F_DUPFD_CLOEXEC, fds[2] < 0 ? 3 : fds[2] + 1);
    if (fds[0] < 0 || fds[1] < 0 || fds[2] < 0 || fds[3] < 0) {
        not_ready(out, "the writer has no descriptors");
    }
    close_others(fds, 4);
    /* 0, 1 and 2 are taken by something nothing can be written to, so a
     * stray message never lands in a file of the recording */
    root = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    for (i = 0; i < 3; i++) {
#if defined(__SANITIZE_ADDRESS__)
        if (i == 2) {
            continue; /* a sanitizer's report has to be read by someone */
        }
#endif
        if (root < 0 || dup2(root, i) < 0) {
            not_ready(fds[3], "the writer could not let go of the session");
        }
    }
    close(root);
    if (unmap_shared() != 0) {
        not_ready(fds[3], "the writer could not let go of the capture's memory");
    }
    /* It ends when its pipe does, and for no signal: the helper is told to
     * end by one, and what it leaves has to be closed. */
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = SIG_DFL;
    for (sig = 1; sig < NSIG; sig++) {
        sigaction(sig, &sa, NULL); /* not the helper's handlers; KILL and STOP refuse */
    }
    sa.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    umask(077);
    prctl(PR_SET_NAME, "pos-capture-rec", 0, 0, 0);
    w = calloc(1, sizeof(*w));
    if (!w) {
        not_ready(fds[3], "the writer has no memory");
    }
    w->dirfd = fds[0];
    w->jfd = fds[1];
    w->in = fds[2];
    w->out = fds[3];
    w->fd = -1;
    w->jlen = PPC_RJ_HEAD_LEN;
    if (capture_drop(&p) != 0 || capture_confine_writer(&p) != 0) {
        not_ready(fds[3], p.why);
    }
    _exit(write_on(w));
}

/* ---- the helper's side ------------------------------------------------------------------------------- */

struct capture_rec {
    int cap_dirfd;       /* with dirfd: to take a folder nothing was written to away again */
    int dirfd;
    int out;             /* to the writer; -1 once it has everything, or is gone */
    int in;              /* from it; -1 once it has ended */
    pid_t pid;
    uint8_t *q;          /* CAPTURE_REC_QUEUE bytes, a ring */
    uint64_t put;        /* bytes ever put in, and taken out */
    uint64_t sent;
    uint64_t data_at;    /* where the last message's head is, while that is data that may grow */
    uint32_t data_len;   /* its length; 0: no such message */
    uint64_t since_ms;   /* when the queue last stopped being empty */
    uint32_t high;
    uint64_t refused;
    uint8_t behind;      /* data was refused: none is taken until the queue is half empty */
    uint8_t opening;     /* a segment was opened and has nothing in it yet */
    uint8_t blocked;     /* the pipe took no more */
    uint8_t finishing;
    int8_t done;
    struct ppc_rec_card card;
    struct status st;    /* the one being read */
    size_t st_have;
#if POS_CAPTURE_TEST_HOOKS
    struct capture_rec_counts counts;
#endif
    char name[PPC_REC_NAME];
};

static uint32_t waiting(const struct capture_rec *cr)
{
    return (uint32_t)(cr->put - cr->sent);
}

/* n bytes into the ring at the place at (ever put), which is there. */
static void ring_write(struct capture_rec *cr, uint64_t at, const void *p, uint32_t n)
{
    uint32_t i = (uint32_t)(at % CAPTURE_REC_QUEUE);
    uint32_t a = CAPTURE_REC_QUEUE - i < n ? CAPTURE_REC_QUEUE - i : n;

    memcpy(cr->q + i, p, a);
    if (n > a) {
        memcpy(cr->q, (const uint8_t *)p + a, n - a);
    }
}

/* One message into the queue; its room was checked. */
static void queue_put(struct capture_rec *cr, enum msg_type type, uint32_t n, const uint8_t *p, uint32_t len)
{
    struct msg m;

    memset(&m, 0, sizeof(m));
    if (cr->put == cr->sent) {
        cr->since_ms = mono_ms();
    }
    if (type == M_DATA && cr->data_len && cr->data_at >= cr->sent && len <= MSG_MAX - cr->data_len) {
        /* the last message is data nothing of which has left: it grows, so
         * a thousand packets are one message */
        m.type = M_DATA;
        m.len = cr->data_len + len;
        ring_write(cr, cr->data_at, &m, sizeof(m));
        cr->data_len = m.len;
    } else {
        m.type = (uint32_t)type;
        m.n = n;
        m.len = len;
        cr->data_at = cr->put;
        cr->data_len = type == M_DATA ? len : 0;
        ring_write(cr, cr->put, &m, sizeof(m));
        cr->put += sizeof(m);
    }
    if (len) {
        ring_write(cr, cr->put, p, len);
        cr->put += len;
    }
    if (waiting(cr) > cr->high) {
        cr->high = waiting(cr);
    }
}

/* Whether the queue takes len bytes (and the heads they need) and still has
 * `keep` left. */
static int room(const struct capture_rec *cr, uint32_t len, uint32_t keep)
{
    uint64_t need = (uint64_t)len + (len / MSG_MAX + 1u) * sizeof(struct msg);

    return cr->out >= 0 && !cr->finishing && need + keep <= CAPTURE_REC_QUEUE - waiting(cr);
}

static int s_open(void *ctx, uint32_t n)
{
    struct capture_rec *cr = ctx;

    if (!room(cr, 0, 0)) {
        return -1;
    }
    queue_put(cr, M_OPEN, n, NULL, 0);
    cr->opening = 1;
    return 0;
}

static int s_data(void *ctx, const uint8_t *p, uint32_t len)
{
    struct capture_rec *cr = ctx;
    int first = cr->opening && len <= CAPTURE_REC_ROOM / 2u;

    if (cr->behind && waiting(cr) <= CAPTURE_REC_QUEUE / 2u) {
        cr->behind = 0;
    }
    /* what a segment begins with belongs to its opening: without its first
     * blocks the file is none, whatever comes into it later */
    if (first ? !room(cr, len, 0) : cr->behind || !room(cr, len, CAPTURE_REC_ROOM)) {
        cr->behind = 1;
        cr->refused++;
        return -1;
    }
    cr->opening = cr->opening && len == 0;
    while (len > MSG_MAX) {
        queue_put(cr, M_DATA, 0, p, MSG_MAX);
        p += MSG_MAX;
        len -= MSG_MAX;
    }
    if (len) {
        queue_put(cr, M_DATA, 0, p, len);
    }
    return 0;
}

static int s_close(void *ctx, uint32_t n, const uint8_t *p, uint32_t len)
{
    struct capture_rec *cr = ctx;

    if (len > MSG_MAX || !room(cr, len, 0)) {
        return -1;
    }
    queue_put(cr, M_CLOSE, n, p, len);
    cr->opening = 0;
    return 0;
}

static int s_drop(void *ctx, uint32_t n)
{
    struct capture_rec *cr = ctx;

    if (!room(cr, 0, 0)) {
        return -1;
    }
    queue_put(cr, M_DROP, n, NULL, 0);
    return 0;
}

static int s_journal(void *ctx, const uint8_t *p, uint32_t len)
{
    struct capture_rec *cr = ctx;

    if (len > MSG_MAX || !room(cr, len, 0)) {
        return -1;
    }
    if (len) {
        queue_put(cr, M_JOURNAL, 0, p, len);
    }
    return 0;
}

void capture_rec_sink(struct capture_rec *cr, struct ppc_rec_sink *out)
{
    memset(out, 0, sizeof(*out));
    out->ctx = cr;
    out->open = s_open;
    out->data = s_data;
    out->close = s_close;
    out->drop = s_drop;
    out->journal = s_journal;
}

int capture_rec_fd(const struct capture_rec *cr, int *out_fd, int *want_out)
{
    if (out_fd) {
        *out_fd = cr->out;
    }
    if (want_out) {
        *want_out = cr->out >= 0 && cr->blocked;
    }
    return cr->in;
}

/* The writer takes no more: what waits for it is not written. */
static void out_gone(struct capture_rec *cr)
{
    if (cr->out >= 0) {
        close(cr->out);
        cr->out = -1;
    }
    cr->sent = cr->put;
    cr->data_len = 0;
    cr->blocked = 0;
}

static void read_status(struct capture_rec *cr)
{
    while (cr->in >= 0) {
        ssize_t k = read(cr->in, (uint8_t *)&cr->st + cr->st_have, sizeof(cr->st) - cr->st_have);

        if (k < 0 && errno == EINTR) {
            continue;
        }
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        }
        if (k <= 0) {
            /* it has ended. Without saying so, it was killed or it failed
             * beyond words: nothing more will be written. */
            close(cr->in);
            cr->in = -1;
            if (cr->done == 0) {
                cr->done = -1;
                cr->card.failed = cr->card.failed ? cr->card.failed : PPC_REC_END_IO;
            }
            out_gone(cr);
            return;
        }
        cr->st_have += (size_t)k;
        if (cr->st_have < sizeof(cr->st)) {
            continue;
        }
        cr->st_have = 0;
        cr->card.free_bytes = cr->st.free_bytes;
        cr->card.closed = cr->st.closed;
        cr->card.failed = cr->card.failed ? cr->card.failed : cr->st.failed;
        if (cr->st.done) {
            cr->done = cr->st.good ? 1 : -1;
        }
#if POS_CAPTURE_TEST_HOOKS
        cr->counts = cr->st.counts;
#endif
    }
}

void capture_rec_pump(struct capture_rec *cr)
{
    read_status(cr);
    if (cr->out < 0) {
        return;
    }
    if (waiting(cr) && (cr->finishing || cr->blocked || waiting(cr) >= FLUSH_BYTES ||
                        mono_ms() - cr->since_ms >= flush_ms)) {
        cr->blocked = 0;
        while (waiting(cr)) {
            uint32_t i = (uint32_t)(cr->sent % CAPTURE_REC_QUEUE);
            uint32_t n = CAPTURE_REC_QUEUE - i < waiting(cr) ? CAPTURE_REC_QUEUE - i : waiting(cr);
            ssize_t k = write(cr->out, cr->q + i, n);

            if (k < 0 && errno == EINTR) {
                continue;
            }
            if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                cr->blocked = 1;
                return;
            }
            if (k <= 0) {
                out_gone(cr);      /* the writer is gone */
                read_status(cr);   /* and what it last said */
                return;
            }
            cr->sent += (uint64_t)k;
        }
    }
    if (cr->finishing && !waiting(cr)) {
        close(cr->out); /* the end the writer waits for */
        cr->out = -1;
    }
}

void capture_rec_card(const struct capture_rec *cr, struct ppc_rec_card *out)
{
    *out = cr->card;
}

void capture_rec_queue(const struct capture_rec *cr, uint32_t *bytes, uint32_t *high, uint64_t *refused)
{
    if (bytes) {
        *bytes = waiting(cr);
    }
    if (high) {
        *high = cr->high;
    }
    if (refused) {
        *refused = cr->refused;
    }
}

void capture_rec_finish(struct capture_rec *cr)
{
    cr->finishing = 1;
    capture_rec_pump(cr);
}

int capture_rec_done(const struct capture_rec *cr)
{
    return cr->done;
}

#if POS_CAPTURE_TEST_HOOKS
int capture_rec_test_cut(int dirfd, const char *name, int fd, uint64_t len)
{
    return rec_cut(dirfd, name, fd, len, "cut");
}

pid_t capture_rec_test_pid(const struct capture_rec *cr)
{
    return cr->pid;
}

void capture_rec_test_counts(const struct capture_rec *cr, struct capture_rec_counts *out)
{
    *out = cr->counts;
}
#endif

/* ---- starting one ---------------------------------------------------------------------------------------- */

static struct capture_rec *refuse(const char **why, const char *code, char *text, size_t textlen, const char *what,
                                  int err)
{
    *why = err == ENOSPC || err == EDQUOT ? "nospace" : code;
    if (textlen) {
        snprintf(text, textlen, "%s%s%s", what, err ? ": " : "", err ? strerror(err) : "");
    }
    return NULL;
}

/* A new folder under a name nothing has, the capture identity's and 0700,
 * its name in name. Its descriptor, or -1 with errno. */
static int make_folder(int cap_dirfd, char name[PPC_REC_NAME])
{
    struct timespec ts;
    struct tm tm;
    struct stat sb;
    char stem[32] = "recording";
    int set;
    int fd = -1;
    int err;
    int i;

    clock_gettime(CLOCK_REALTIME, &ts);
    set = ppc_clock_is_set((uint64_t)ts.tv_sec * 1000000000ull) && gmtime_r(&ts.tv_sec, &tm) != NULL &&
          strftime(stem, sizeof(stem), "recording-%Y%m%d-%H%M%S", &tm) > 0;
    for (i = set ? 0 : 1; i < 10000; i++) {
        if (i == 0) {
            snprintf(name, PPC_REC_NAME, "%s", stem);
        } else {
            snprintf(name, PPC_REC_NAME, set ? "%s-%d" : "%s-%04d", stem, set ? i + 1 : i);
        }
        if (!ppc_rec_name_ok(name)) {
            break;
        }
        /* it has to be made here: a folder that is there is somebody's */
        if (mkdirat(cap_dirfd, name, 0700) != 0) {
            if (errno == EEXIST) {
                continue;
            }
            return -1;
        }
        fd = openat(cap_dirfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd >= 0 && fstat(fd, &sb) == 0 && S_ISDIR(sb.st_mode) && sb.st_uid == geteuid() && fchmod(fd, 0700) == 0 &&
            (geteuid() != 0 || fchown(fd, (uid_t)POS_CAPTURE_ID, (gid_t)POS_CAPTURE_ID) == 0)) {
            return fd;
        }
        err = errno ? errno : EPERM;
        if (fd >= 0) {
            close(fd);
        }
        unlinkat(cap_dirfd, name, AT_REMOVEDIR);
        errno = err;
        return -1;
    }
    errno = EEXIST;
    return -1;
}

/* The journal: made, locked for the writer, its head on the card, and the
 * folder's own name with it. Its descriptor, or -1 with errno. */
static int make_journal(int cap_dirfd, int dirfd)
{
    uint8_t head[PPC_RJ_HEAD_LEN];
    int fd = step_fails("journal-make") ? -1
                                        : openat(dirfd, PPC_REC_JOURNAL_FILE,
                                                 O_WRONLY | O_APPEND | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    int err;

    if (fd < 0) {
        return -1;
    }
    ppc_rj_head(head, sizeof(head));
    if (fchmod(fd, 0600) == 0 && (geteuid() != 0 || fchown(fd, (uid_t)POS_CAPTURE_ID, (gid_t)POS_CAPTURE_ID) == 0) &&
        flock(fd, LOCK_EX | LOCK_NB) == 0 && rec_write(fd, head, sizeof(head), "jwrite") == 0 &&
        rec_sync(fd, "journal") == 0 && rec_sync(dirfd, "folder") == 0 && rec_sync(cap_dirfd, "folder") == 0) {
        return fd;
    }
    err = errno;
    close(fd);
    errno = err;
    return -1;
}

/* The folder is taken away again: only what was made here, and only while
 * nothing else is in it. */
static void unmake(int cap_dirfd, int dirfd, const char *name)
{
    unlinkat(dirfd, PPC_REC_JOURNAL_FILE, 0);
    unlinkat(cap_dirfd, name, AT_REMOVEDIR);
}

/* The writer's first word, waited for. 0, or -1 with what it said. */
static int wait_ready(struct capture_rec *cr, char *what, size_t len)
{
    uint64_t until = mono_ms() + READY_MS;
    struct status s;

    snprintf(what, len, "the writer ended before it was ready");
    for (;;) {
        struct pollfd p = { cr->in, POLLIN, 0 };
        uint64_t now = mono_ms();
        ssize_t k;

        if (now >= until) {
            snprintf(what, len, "the writer did not get ready");
            return -1;
        }
        if (poll(&p, 1, (int)(until - now)) <= 0) {
            continue;
        }
        k = read(cr->in, &s, sizeof(s));
        if (k < 0 && (errno == EINTR || errno == EAGAIN)) {
            continue;
        }
        if (k != (ssize_t)sizeof(s)) {
            return -1;
        }
        if (!s.ready) {
            s.text[sizeof(s.text) - 1] = '\0';
            snprintf(what, len, "%s", s.text);
            return -1;
        }
        cr->card.free_bytes = s.free_bytes;
        return 0;
    }
}

static void shut(int *fd)
{
    if (*fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}

struct capture_rec *capture_rec_start(int cap_dirfd, char name[PPC_REC_NAME], const char **why, char *text, size_t textlen)
{
    struct capture_rec *cr;
    struct stat sb;
    char what[96];
    int to[2] = { -1, -1 };
    int from[2] = { -1, -1 };
    int jfd;
    int err;

    name[0] = '\0';
    if (cap_dirfd < 0 || fstat(cap_dirfd, &sb) != 0 || !S_ISDIR(sb.st_mode)) {
        return refuse(why, "nodir", text, textlen, "there is no captures folder", 0);
    }
    cr = calloc(1, sizeof(*cr));
    if (cr) {
        cr->q = malloc(CAPTURE_REC_QUEUE);
    }
    if (!cr || !cr->q) {
        free(cr);
        return refuse(why, "io", text, textlen, "not enough memory for a recording", 0);
    }
    cr->out = cr->in = cr->dirfd = -1;
    cr->cap_dirfd = fcntl(cap_dirfd, F_DUPFD_CLOEXEC, 3); /* the caller may close its own */
    if (cr->cap_dirfd >= 0) {
        cr->dirfd = make_folder(cap_dirfd, name);
    }
    if (cr->dirfd < 0) {
        err = errno;
        shut(&cr->cap_dirfd);
        free(cr->q);
        free(cr);
        name[0] = '\0';
        return refuse(why, "io", text, textlen, "the recording's folder could not be made", err);
    }
    snprintf(cr->name, sizeof(cr->name), "%s", name);
    jfd = make_journal(cap_dirfd, cr->dirfd);
    err = jfd < 0 ? errno : 0;
    if (!err && (pipe2(to, O_CLOEXEC) != 0 || pipe2(from, O_CLOEXEC) != 0)) {
        err = errno;
    }
    if (err) {
        refuse(why, "io", text, textlen, "the recording's journal could not be started", err);
    } else {
        cr->out = to[1];
        cr->in = from[0];
        fcntl(cr->out, F_SETFL, fcntl(cr->out, F_GETFL) | O_NONBLOCK);
        fcntl(from[1], F_SETFL, fcntl(from[1], F_GETFL) | O_NONBLOCK);
        fcntl(cr->in, F_SETFL, fcntl(cr->in, F_GETFL) | O_NONBLOCK);
        cr->pid = fork();
        if (cr->pid == 0) {
            writer_main(cr->dirfd, jfd, to[0], from[1]);
        }
        err = cr->pid < 0 ? errno : 0;
        /* the writer alone holds the journal, and with it the lock */
        shut(&jfd);
        shut(&to[0]);
        shut(&from[1]);
        if (!err && wait_ready(cr, what, sizeof(what)) == 0) {
            return cr;
        }
        refuse(why, "privilege", text, textlen, err ? "the writer could not be started" : what, err);
        if (cr->pid > 0) {
            kill(cr->pid, SIGKILL);
            waitpid(cr->pid, NULL, 0);
        }
    }
    shut(&jfd);
    if (cr->out < 0) {
        shut(&to[0]);
        shut(&to[1]);
        shut(&from[0]);
        shut(&from[1]);
    }
    shut(&cr->out);
    shut(&cr->in);
    unmake(cr->cap_dirfd, cr->dirfd, cr->name);
    shut(&cr->dirfd);
    shut(&cr->cap_dirfd);
    free(cr->q);
    free(cr);
    name[0] = '\0';
    return NULL;
}

void capture_rec_free(struct capture_rec *cr)
{
    if (!cr) {
        return;
    }
    shut(&cr->out);
    if (cr->put == 0) {
        /* nothing was ever recorded: START failed after this. The writer
         * ends at once; then the folder goes. */
        uint64_t until = mono_ms() + FREE_MS;

        while (cr->in >= 0 && mono_ms() < until) {
            struct pollfd p = { cr->in, POLLIN, 0 };

            poll(&p, 1, 100);
            read_status(cr);
        }
        unmake(cr->cap_dirfd, cr->dirfd, cr->name);
    }
    shut(&cr->in);
    shut(&cr->dirfd);
    shut(&cr->cap_dirfd);
    free(cr->q);
    free(cr);
}

/* ---- opening a recording ------------------------------------------------------------------------------------ */

static int ours(const struct stat *sb)
{
    return sb->st_uid == (uid_t)POS_CAPTURE_ID || sb->st_uid == geteuid();
}

/* A file of a recording, checked as SAVE's are: a plain file of one name
 * that is ours and nobody else may write. */
static int open_plain(int dirfd, const char *name, int flags, uint64_t *size)
{
    struct stat sb;
    int fd = openat(dirfd, name, flags | O_NOFOLLOW | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);

    if (fd < 0) {
        return -1;
    }
    if (fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode) || sb.st_nlink != 1 || (sb.st_mode & (S_IWGRP | S_IWOTH)) ||
        !ours(&sb) || sb.st_size < 0) {
        close(fd);
        errno = EPERM;
        return -1;
    }
    *size = (uint64_t)sb.st_size;
    return fd;
}

int capture_rec_open_dir(int cap_dirfd, const char *name, const char **why)
{
    struct stat sb;
    int fd;

    *why = "nofile";
    if (!ppc_rec_name_ok(name)) {
        return -1;
    }
    fd = openat(cap_dirfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        *why = errno == ENOENT ? "nofile" : "unsafe";
        return -1;
    }
    if (fstat(fd, &sb) != 0 || !S_ISDIR(sb.st_mode) || !ours(&sb)) {
        *why = "notours";
        close(fd);
        return -1;
    }
    if ((sb.st_mode & 07777) != 0700) {
        *why = "unsafe";
        close(fd);
        return -1;
    }
    return fd;
}

int capture_rec_seg_fd(int dirfd, uint32_t n, uint64_t *bytes)
{
    char name[PPC_REC_SEG_NAME];
    uint64_t size = 0;
    int fd;

    if (n == 0 || n > 999999u) {
        return -1;
    }
    ppc_rec_seg_name(n, name, sizeof(name));
    fd = open_plain(dirfd, name, O_RDONLY, &size);
    if (fd >= 0 && size > SEG_WALK_MAX) {
        close(fd);
        return -1;
    }
    if (fd >= 0 && bytes) {
        *bytes = size;
    }
    return fd;
}

#define SEG_BITS (1000000u / 8u + 1u) /* a bit for each number a segment can have */

static int bit(const uint8_t *map, uint32_t n)
{
    return (map[n / 8u] >> (n % 8u)) & 1;
}

static void bit_set(uint8_t *map, uint32_t n, int on)
{
    map[n / 8u] = (uint8_t)((map[n / 8u] & ~(1u << (n % 8u))) | ((on ? 1u : 0u) << (n % 8u)));
}

/* The records of a journal from its head on: how many bytes stand, and
 * their sums. named, when given, gets a bit for each segment closed and not
 * gone. */
static size_t journal_read(const uint8_t *b, size_t n, struct tally *t, uint8_t *named)
{
    struct ppc_rj_rec r;
    size_t at = PPC_RJ_HEAD_LEN;
    int k;

    memset(t, 0, sizeof(*t));
    while (!t->have_end && (k = ppc_rj_get(b + at, n - at, &r)) > 0) {
        int first = first_close(t, &r);

        tally_add(t, &r);
        if (named && first) {
            bit_set(named, r.u.seg.n, 1);
        } else if (named && r.type == PPC_RJ_SEG_GONE) {
            bit_set(named, r.u.seg.n, 0);
        }
        at += (size_t)k;
    }
    return at;
}

/* Whether a whole end stands in the bytes after what could be read. Then
 * the journal was finished and is damaged in its middle, not torn at its
 * end: cutting it would take what is still there. */
static int end_behind(const uint8_t *b, size_t from, size_t n)
{
    struct ppc_rj_rec r;
    size_t i;

    for (i = from; i + PPC_RJ_REC_HEAD <= n; i++) {
        if (b[i] == PPC_RJ_END && b[i + 1u] == 0 && ppc_rj_get(b + i, n - i, &r) > 0) {
            return 1;
        }
    }
    return 0;
}

#define RECOVERY_MAX (256u * 1024u)

struct recovery {
    uint8_t *rec; /* the records to add: RECOVERY_MAX bytes, more than any recording has segments for */
    size_t n;
    struct tally *t;
    uint32_t cut;
};

static int recovery_add(struct recovery *v, const struct ppc_rj_rec *r)
{
    int k = ppc_rj_put(v->rec + v->n, RECOVERY_MAX - v->n, r);

    if (k < 0) {
        return -1;
    }
    v->n += (size_t)k;
    tally_add(v->t, r);
    return 0;
}

/* Segment n, which the journal does not say is closed: 1 when it is there
 * and has its record now, 0 when there is nothing of it, -1 on an error. */
static int recover_seg(int dirfd, uint32_t n, uint8_t *b, struct recovery *v)
{
    char name[PPC_REC_SEG_NAME];
    char part[PART_NAME];
    struct ppc_rj_rec r;
    uint64_t size = 0;
    uint32_t cut = 0;
    int rc = 0;
    int fd;

    memset(&r, 0, sizeof(r));
    fd = capture_rec_seg_fd(dirfd, n, &size);
    if (fd >= 0) {
        /* it has its name, so it was whole: only its record is missing */
        struct walk w;

        rc = seg_walk(fd, b, &w) == 0 ? 1 : -1;
        if (rc > 0) {
            seg_record(v->t, n, &w, size, &r.u.seg);
        }
        close(fd);
    } else {
        seg_names(n, name, part);
        fd = open_plain(dirfd, part, O_RDWR, &size);
        if (fd < 0 || size > SEG_WALK_MAX) {
            if (fd >= 0) {
                close(fd);
            }
            return 0; /* none, or a thing that is not the recorder's: left alone */
        }
        rc = salvage(dirfd, fd, n, v->t, b, &r.u.seg, &cut);
        close(fd);
        v->cut = rc >= 0 ? clip32((uint64_t)v->cut + cut) : v->cut;
        if (rc == 0) {
            return 1; /* it was there, and held nothing */
        }
    }
    if (rc < 0) {
        return -1;
    }
    if (v->t->open.n != n) {
        /* the journal lost its opening too: a close follows an open */
        struct ppc_rj_rec o;

        memset(&o, 0, sizeof(o));
        o.type = PPC_RJ_SEG_OPEN;
        o.u.seg.n = n;
        o.u.seg.t0_ms = r.u.seg.t0_ms;
        o.u.seg.first_seq = r.u.seg.first_seq;
        if (recovery_add(v, &o) != 0) {
            return -1;
        }
    }
    r.type = PPC_RJ_SEG_CLOSE;
    return recovery_add(v, &r) == 0 ? 1 : -1;
}

/* Segment s->n, which the journal says is closed, has no file of its final
 * name. The writer may have ended between the journal's record of the close
 * and the rename (do_close): its part file is then still there. When the part
 * holds exactly what the record says, it is synced and named now, as do_close
 * would have. Otherwise (the last block never reached it, or it is torn) it
 * is removed, and the segment is journaled as gone, as one that is not there.
 * 1 named, 0 none or removed, -1 on an error. */
static int recover_closed_part(int dirfd, const struct ppc_rj_seg *s, uint8_t *b)
{
    char name[PPC_REC_SEG_NAME];
    char part[PART_NAME];
    struct walk w;
    uint64_t size = 0;
    int whole;
    int fd;

    seg_names(s->n, name, part);
    fd = open_plain(dirfd, part, O_RDWR, &size);
    if (fd < 0) {
        return 0; /* none, or a thing that is not the recorder's: left alone */
    }
    if (size > SEG_WALK_MAX) {
        close(fd);
        return 0;
    }
    whole = seg_walk(fd, b, &w) == 0 && w.good == size && size == s->bytes && w.packets == s->packets &&
            (w.packets == 0 || (w.first_id == s->first_seq && w.last_id == s->last_seq));
    if (!whole) {
        close(fd);
        return rec_remove(dirfd, part) == 0 ? 0 : -1;
    }
    if (rec_sync(fd, "segment") != 0 || rec_publish(dirfd, part, name) != 0 || rec_sync(dirfd, "folder") != 0) {
        close(fd);
        return -1;
    }
    close(fd);
    return 1;
}

/* Each segment the journal says is kept (its bit in named) and whose file is
 * not there, and whose part file is not whole as the record says
 * (recover_closed_part), gets a SEG_GONE, as its close had it: its time is then counted
 * and not kept, for every reader alike. How many, or -1. */
static int recover_gone(int dirfd, const uint8_t *j, size_t stand, uint8_t *named, uint8_t *b, struct recovery *v)
{
    uint8_t *marked = calloc(1, SEG_BITS); /* kept for a mark, by whichever of its closes said so */
    struct ppc_rj_rec r;
    size_t at;
    int missing = 0;
    int named_now;
    int pass;
    int k;

    for (pass = 0; marked && pass < 2; pass++) {
        for (at = PPC_RJ_HEAD_LEN; missing >= 0 && (k = ppc_rj_get(j + at, stand - at, &r)) > 0; at += (size_t)k) {
            char name[PPC_REC_SEG_NAME];
            struct stat sb;

            if (r.type != PPC_RJ_SEG_CLOSE) {
                continue;
            }
            if (pass == 0) {
                if (r.u.seg.flags & PPC_RJS_PROTECTED) {
                    bit_set(marked, r.u.seg.n, 1);
                }
                continue;
            }
            if (!bit(named, r.u.seg.n)) {
                continue;
            }
            bit_set(named, r.u.seg.n, 0); /* once */
            ppc_rec_seg_name(r.u.seg.n, name, sizeof(name));
            if (fstatat(dirfd, name, &sb, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(sb.st_mode)) {
                continue;
            }
            /* the writer ended between this record and the rename */
            named_now = recover_closed_part(dirfd, &r.u.seg, b);
            if (named_now < 0) {
                missing = -1;
                continue;
            }
            if (named_now > 0) {
                continue;
            }
            r.type = PPC_RJ_SEG_GONE;
            r.u.seg.flags |= bit(marked, r.u.seg.n) ? PPC_RJS_PROTECTED : 0;
            missing = recovery_add(v, &r) == 0 ? missing + 1 : -1;
        }
    }
    if (!marked) {
        return -1;
    }
    free(marked);
    return missing;
}

/* An interrupted recording is closed (rule 68): its files first, then the
 * journal's records of it, so a power cut in the middle leaves one that can
 * be closed again. The records to add are in v. 0 or -1. */
static int recover(int dirfd, const uint8_t *j, size_t stand, size_t size, struct recovery *v)
{
    struct ppc_rj_rec r;
    struct tally *t = v->t;
    uint8_t *b = malloc(WALK_MAX);
    uint8_t *named = calloc(1, SEG_BITS);
    int missing = 0;
    uint32_t n;
    int rc = 0;

    if (!b || !named) {
        free(b);
        free(named);
        return -1;
    }
    journal_read(j, stand, t, named);
    /* The segment that was open, and any after it: the journal may have
     * lost more of its end than the folder did. Each is numbered after the
     * one before, so the first that is not there is the last looked for. */
    for (n = t->open.n ? t->open.n : t->max_n + 1u; n <= 999999u; n++) {
        rc = recover_seg(dirfd, n, b, v);
        if (rc < 0 || (rc == 0 && n > t->max_n)) {
            break;
        }
    }
    missing = rc >= 0 ? recover_gone(dirfd, j, stand, named, b, v) : -1;
    rc = missing < 0 ? -1 : rc;
    if (rc >= 0) {
        memset(&r, 0, sizeof(r));
        r.type = PPC_RJ_RECOVERED;
        r.u.recovered.t_ms = in_session(t, t->last_ms);
        r.u.recovered.salvaged_seg = t->salvaged_n;
        r.u.recovered.salvaged_packets = t->salvaged_packets;
        r.u.recovered.cut_bytes = v->cut;
        r.u.recovered.journal_cut = clip32(size - stand);
        r.u.recovered.missing = (uint32_t)missing;
        rc = recovery_add(v, &r);
        memset(&r, 0, sizeof(r));
        r.type = PPC_RJ_END;
        tally_end(t, PPC_REC_END_INTERRUPTED, &r.u.end);
        rc = rc == 0 ? recovery_add(v, &r) : -1;
    }
    free(b);
    free(named);
    return rc;
}

/* The journal's bytes into memory, with room for what recovery adds. */
static uint8_t *journal_bytes(int fd, uint64_t size, size_t *got)
{
    uint8_t *b = malloc((size_t)size + RECOVERY_MAX);

    *got = 0;
    if (!b || lseek(fd, 0, SEEK_SET) != 0) {
        free(b);
        return NULL;
    }
    while (*got < size) {
        ssize_t k = read(fd, b + *got, (size_t)size - *got);

        if (k < 0 && errno == EINTR) {
            continue;
        }
        if (k < 0) {
            free(b);
            return NULL;
        }
        if (k == 0) {
            break;
        }
        *got += (size_t)k;
    }
    return b;
}

static uint8_t *load_fails(int fd, uint8_t *b, const char **why, const char *code)
{
    if (fd >= 0) {
        close(fd);
    }
    free(b);
    *why = code;
    return NULL;
}

uint8_t *capture_rec_load(int dirfd, size_t *len, const char **why)
{
    struct recovery v;
    struct tally t;
    uint64_t size = 0;
    size_t got = 0;
    size_t stand;
    uint8_t *b;
    int locked;
    int fd = open_plain(dirfd, PPC_REC_JOURNAL_FILE, O_RDWR, &size);
    int may_write = fd >= 0;

    *len = 0;
    if (fd < 0 && (errno == EROFS || errno == EACCES)) {
        fd = open_plain(dirfd, PPC_REC_JOURNAL_FILE, O_RDONLY, &size);
    }
    if (fd < 0) {
        return load_fails(-1, NULL, why, errno == ENOENT ? "nofile" : "badfile");
    }
    /* The writer holds the lock from before the journal's first byte to
     * after its last, so with it in hand nobody is writing. */
    locked = flock(fd, LOCK_EX | LOCK_NB) == 0;
    if (locked) {
        struct stat sb;

        if (fstat(fd, &sb) != 0) {
            return load_fails(fd, NULL, why, "io");
        }
        size = (uint64_t)sb.st_size;
    }
    if (size > PPC_REC_JOURNAL_MAX) {
        return load_fails(fd, NULL, why, "toolarge");
    }
    b = journal_bytes(fd, size, &got);
    if (!b) {
        return load_fails(fd, NULL, why, "io");
    }
    if (ppc_rj_head_ok(b, got) != 0) {
        return load_fails(fd, b, why, "badfile");
    }
    stand = journal_read(b, got, &t, NULL);
    if (t.have_end) {
        close(fd);
        *len = stand;
        return b;
    }
    if (!locked) {
        return load_fails(fd, b, why, "busy");
    }
    if (!t.have_session) {
        return load_fails(fd, b, why, "badfile"); /* it ended before it began: there is nothing to close */
    }
    if (end_behind(b, stand, got)) {
        close(fd); /* damaged, not torn: what stands before the damage, and nothing is changed */
        *len = stand;
        return b;
    }
    memset(&v, 0, sizeof(v));
    v.t = &t;
    v.rec = b + stand; /* where they go in the journal too: the torn bytes are done with */
    if (!may_write || recover(dirfd, b, stand, got, &v) != 0) {
        return load_fails(fd, b, why, "io");
    }
    /* A card too full for these few records still lets the recording be
     * read: the journal is left whole, and the next opening does this again. */
    if ((got > stand && rec_cut(dirfd, PPC_REC_JOURNAL_FILE, fd, stand, "jcut") != 0) || lseek(fd, (off_t)stand, SEEK_SET) < 0) {
        return load_fails(fd, b, why, "io");
    }
    if (rec_write(fd, v.rec, v.n, "jwrite") != 0 || rec_sync(fd, "journal") != 0) {
        rec_cut(dirfd, PPC_REC_JOURNAL_FILE, fd, stand, "jcut");
    }
    close(fd);
    *len = stand + v.n;
    return b;
}
