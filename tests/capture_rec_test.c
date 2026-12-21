/*
 * The recording's store (tools/capture/capture_rec.h;
 * docs/apps/packetshark/RECORDER.md §2, §4): a real writer process, on a
 * folder under out/ (a captures folder under /tmp is refused), and recovery.
 *
 * A "helper" here is a child process that starts a writer and gives it a
 * small recording through the sink, as ppc_rec.c does (tests/
 * capture_rec_blocks.h): segments of packets that are a function of their
 * number, the journal's records, two segments removed. What is in the folder
 * afterwards is judged by examine(), which reads the journal and walks every
 * file with the pcapng reader: every file that has its name is whole, its
 * record says what it holds, every packet is the one its number makes, none
 * twice, none out of order, none made up.
 *
 *   - normal life: the bytes on the card are the bytes given; names, modes,
 *     the sync cadence, the room reported, "busy" while it runs;
 *   - what the writer does not keep: the session's socket, the capture's
 *     lock, the tuner's pipe, a shared mapping (a capture ring); its filter,
 *     capabilities and identity;
 *   - the queue full: data refused, the journal and a close never, one gap;
 *   - START refused (no folder, no room, no privilege): nothing left;
 *   - the helper gone without an end, at every step of a recording;
 *   - a segment's close said again for a mark: not counted again, by the
 *     writer's end or by recovery's;
 *   - the writer ended at every durable step, also with a write half done,
 *     and killed at any moment: recovery, then recovery again;
 *   - every durable step failing, with ENOSPC and EIO, once and for good;
 *   - a part file and a journal torn at every byte, or ending in zeros;
 *   - recovery ended at each of its steps and run again, and in a helper
 *     that is confined; files that are not there said to be gone;
 *   - links, hard links, other files and folders: never touched, as are
 *     another recording and a saved capture beside this one.
 *
 * A power cut itself is not tested: what one leaves is laid out by hand.
 *
 *   capture_rec_test [part]     one part alone (CAPTURE_REC_TEST_TIMES=1: timed)
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "../tools/capture/capture_rec.h"

#include "../tools/capture/capture_priv.h"
#include "capture_rec_blocks.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int failures;
static int checks;
static char work[400];
static char why_not[320]; /* what was found wrong first */

static void check(const char *what, int ok)
{
    checks++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failures++;
        if (why_not[0]) {
            printf("     %s\n", why_not);
        }
    }
    why_not[0] = '\0';
}

static int bad(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int bad(const char *fmt, ...)
{
    va_list ap;

    if (!why_not[0]) {
        va_start(ap, fmt);
        vsnprintf(why_not, sizeof(why_not), fmt, ap);
        va_end(ap);
    }
    return 0;
}

/* Where it was found, before what was found. */
static int bad_at(const char *where)
{
    char first[sizeof(why_not)];

    snprintf(first, sizeof(first), "%s", why_not);
    why_not[0] = '\0';
    return bad("%.90s: %.200s", where, first);
}

static uint64_t now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void nap(unsigned ms)
{
    struct timespec ts = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };

    nanosleep(&ts, NULL);
}

static void reap(void)
{
    while (waitpid(-1, NULL, WNOHANG) > 0) {
    }
}

static uint64_t rng = 0x9e3779b97f4a7c15ull;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (uint32_t)(rng >> 16);
}

/* ---- folders ------------------------------------------------------------------------------- */

#define ONE "recording-20261216-080000"   /* a recording laid out by hand */
#define OTHER "recording-20261215-080000" /* another, beside the one under test */

static void path_of(char *out, size_t n, const char *name)
{
    snprintf(out, n, "%s/%s", work, name);
}

/* Whatever is at name in dirfd, and below it; never through a link. */
static void remove_at(int dirfd, const char *name)
{
    int fd;
    DIR *d;
    struct dirent *e;

    if (unlinkat(dirfd, name, 0) == 0) {
        return;
    }
    fd = openat(dirfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    d = fd >= 0 ? fdopendir(fd) : NULL;
    while (d && (e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0) {
            remove_at(fd, e->d_name);
        }
    }
    if (d) {
        closedir(d);
    }
    unlinkat(dirfd, name, AT_REMOVEDIR);
}

static void wipe(const char *name)
{
    char p[512];

    path_of(p, sizeof(p), name);
    remove_at(AT_FDCWD, p);
}

/* A fresh captures folder. */
static int captures(const char *name)
{
    char p[512];

    wipe(name);
    path_of(p, sizeof(p), name);
    return capture_captures_dir(p);
}

static int is_there(int dirfd, const char *name, struct stat *sb)
{
    struct stat mine;

    return fstatat(dirfd, name, sb ? sb : &mine, AT_SYMLINK_NOFOLLOW) == 0;
}

static uint8_t *slurp(int dirfd, const char *name, size_t *n)
{
    struct stat sb;
    uint8_t *b;
    int fd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);

    *n = 0;
    if (fd < 0 || fstat(fd, &sb) != 0) {
        if (fd >= 0) {
            close(fd);
        }
        return NULL;
    }
    b = malloc((size_t)sb.st_size + 1u);
    while (b && *n < (size_t)sb.st_size) {
        ssize_t k = read(fd, b + *n, (size_t)sb.st_size - *n);

        if (k <= 0) {
            break;
        }
        *n += (size_t)k;
    }
    close(fd);
    return b;
}

static int spill(int dirfd, const char *name, const void *b, size_t n)
{
    int fd = openat(dirfd, name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    int ok = fd >= 0 && (n == 0 || write(fd, b, n) == (ssize_t)n);

    if (fd >= 0) {
        close(fd);
    }
    return ok;
}

/* Everything in a folder and below it, as one figure: names, kinds, modes,
 * links, sizes, when each file was last written, and what is in it. */
static uint64_t picture(int dirfd, const char *skip)
{
    int fd = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *d = fd >= 0 ? fdopendir(fd) : NULL;
    struct dirent *e;
    uint64_t sum = 1;

    while (d && (e = readdir(d)) != NULL) {
        struct stat sb;
        char line[512];
        uint64_t h = 0xcbf29ce484222325ull;
        size_t i;
        int dir;
        int n;

        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0 || (skip && strcmp(e->d_name, skip) == 0) ||
            !is_there(dirfd, e->d_name, &sb)) {
            continue;
        }
        dir = S_ISDIR(sb.st_mode);
        n = snprintf(line, sizeof(line), "%s %o %lu %lld %lld.%ld", e->d_name, (unsigned)sb.st_mode,
                     dir ? 0ul : (unsigned long)sb.st_nlink, dir ? 0ll : (long long)sb.st_size,
                     dir ? 0ll : (long long)sb.st_mtim.tv_sec, dir ? 0l : (long)sb.st_mtim.tv_nsec);
        for (i = 0; i < (size_t)n; i++) {
            h = (h ^ (uint8_t)line[i]) * 0x100000001b3ull;
        }
        if (S_ISREG(sb.st_mode)) {
            uint8_t *b = slurp(dirfd, e->d_name, &i);

            h ^= (uint64_t)(b ? ppc_rj_crc32(0, b, i) : 0) << 16;
            free(b);
        } else if (dir) {
            int sub = openat(dirfd, e->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);

            if (sub >= 0) {
                h ^= picture(sub, NULL) * 31u;
                close(sub);
            }
        }
        sum += h;
    }
    if (d) {
        closedir(d);
    }
    return sum;
}

/* ---- judging a recording ------------------------------------------------------------------------ */

static struct ppc_pcapng_reader rd;

/* The number a packet's block carries (epb_packetid), read here by itself. */
static uint32_t packetid(const struct ppc_frame *f)
{
    const uint8_t *b = rd.buf;
    uint32_t len = (uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16);
    uint32_t at = 28u + ((f->cap_len + 3u) & ~3u);

    while (at + 4u < len - 4u) {
        uint32_t code = (uint32_t)b[at] | ((uint32_t)b[at + 1] << 8);
        uint32_t vl = (uint32_t)b[at + 2] | ((uint32_t)b[at + 3] << 8);

        if (code == 5u && vl == 8u) {
            return (uint32_t)b[at + 4] | ((uint32_t)b[at + 5] << 8) | ((uint32_t)b[at + 6] << 16) |
                   ((uint32_t)b[at + 7] << 24);
        }
        if (code == 0) {
            break;
        }
        at += 4u + ((vl + 3u) & ~3u);
    }
    return 0;
}

struct found {
    uint32_t first, last, packets;
    uint64_t bytes;
};

/* Segment n's file from its first byte to its last: whole, and every packet
 * the one its number makes, after the one before it. */
static int whole_segment(int dirfd, uint32_t n, uint32_t after, struct found *o)
{
    char name[PPC_REC_SEG_NAME];
    struct ppc_frame f;
    int rc;
    int fd = capture_rec_seg_fd(dirfd, n, &o->bytes);

    o->first = o->last = o->packets = 0;
    ppc_rec_seg_name(n, name, sizeof(name));
    if (fd < 0) {
        return bad("%s cannot be opened", name);
    }
    if (ppc_pcapng_open(&rd, fd) != 0) {
        close(fd);
        return bad("%s: %s", name, rd.why);
    }
    while ((rc = ppc_pcapng_next(&rd, &f)) == 1) {
        uint32_t id = packetid(&f);
        uint32_t i;

        if (id == 0 || id <= after || f.cap_len != pkt_len(id) || f.ts_ns != PKT_NS(id)) {
            close(fd);
            return bad("%s: packet %u after %u is not one that was given", name, (unsigned)id, (unsigned)after);
        }
        for (i = 0; i < f.cap_len; i++) {
            if (f.data[i] != pkt_byte(id, i)) {
                close(fd);
                return bad("%s: packet %u is not what was given", name, (unsigned)id);
            }
        }
        o->first = o->packets++ ? o->first : id;
        o->last = after = id;
    }
    if (rc != 0 || lseek(fd, 0, SEEK_CUR) != (off_t)o->bytes) {
        close(fd);
        return bad("%s is not whole: %s", name, rd.why);
    }
    close(fd);
    return 1;
}

struct verdict {
    struct ppc_rj_end end;
    struct ppc_rj_recovered rec;
    uint32_t kept, salvaged, recovered, ends;
    uint32_t packets;   /* in the kept files */
    uint32_t repeats;   /* closes said again */
    uint32_t gone;      /* segments removed, or found to be */
    uint32_t gone_marked; /* of them, as kept for a mark */
    uint64_t bytes;     /* the kept files' */
    uint32_t last;      /* the highest packet kept */
};

#define SEGS 256u

/* The journal's records in their order: what each segment went through. */
static int read_journal(int dirfd, struct verdict *v, struct ppc_rj_seg *segs, uint8_t *state)
{
    struct ppc_rj_rec r;
    size_t n = 0;
    size_t at = PPC_RJ_HEAD_LEN;
    uint8_t *j = slurp(dirfd, PPC_REC_JOURNAL_FILE, &n);
    int ok = 1;
    int k = 0;

    if (!j || ppc_rj_head_ok(j, n) != 0) {
        free(j);
        return bad("no journal");
    }
    while (ok && (k = ppc_rj_get(j + at, n - at, &r)) > 0) {
        at += (size_t)k;
        if (v->ends) {
            ok = bad("a record after the end");
        } else if (r.type == PPC_RJ_SEG_OPEN || r.type == PPC_RJ_SEG_CLOSE || r.type == PPC_RJ_SEG_GONE) {
            uint32_t s = r.u.seg.n;
            unsigned want = r.type == PPC_RJ_SEG_OPEN ? 0u : r.type == PPC_RJ_SEG_CLOSE ? 1u : 2u;

            if (s < SEGS && state[s] == 2u && r.type == PPC_RJ_SEG_CLOSE) {
                /* said again: the flag, and nothing else */
                struct ppc_rj_seg was = segs[s];

                was.flags = r.u.seg.flags;
                v->repeats++;
                ok = (memcmp(&was, &r.u.seg, sizeof(was)) == 0 && (was.flags & PPC_RJS_PROTECTED)) ||
                     bad("segment %u: its close said again says something else", (unsigned)s);
                continue;
            }
            if (s >= SEGS || state[s] != want) {
                ok = bad("segment %u: a record of type %u out of its order", (unsigned)s, (unsigned)r.type);
                break;
            }
            state[s] = (uint8_t)(want + 1u);
            if (r.type == PPC_RJ_SEG_GONE) {
                struct ppc_rj_seg as = r.u.seg;

                as.flags = segs[s].flags;
                ok = memcmp(&as, &segs[s], sizeof(as)) == 0 || bad("segment %u goes as something it was not", (unsigned)s);
                v->gone++;
                v->gone_marked += (r.u.seg.flags & PPC_RJS_PROTECTED) != 0;
            }
            if (r.type == PPC_RJ_SEG_CLOSE) {
                segs[s] = r.u.seg;
                v->salvaged += (r.u.seg.flags & PPC_RJS_SALVAGED) != 0;
            }
        } else if (r.type == PPC_RJ_RECOVERED) {
            v->recovered++;
            v->rec = r.u.recovered;
        } else if (r.type == PPC_RJ_END) {
            v->ends++;
            v->end = r.u.end;
        }
    }
    free(j);
    if (ok && (k != 0 || at != n || v->ends != 1)) {
        ok = bad("the journal does not end with its end (%u ends, %zu of %zu bytes)", (unsigned)v->ends, at, n);
    }
    return ok;
}

/* The folder after everything: a journal with one end, the last thing in
 * it; each segment it says is kept is there, whole, and as its record says;
 * each one there is one it names; nothing is called a part. */
static int examine(int dirfd, struct verdict *v)
{
    static struct ppc_rj_seg segs[SEGS];
    static uint8_t state[SEGS]; /* 1 opened, 2 closed, 3 gone */
    uint32_t after = 0;
    unsigned i;
    int ok;
    int fd;
    DIR *d;
    struct dirent *e;

    memset(v, 0, sizeof(*v));
    memset(segs, 0, sizeof(segs));
    memset(state, 0, sizeof(state));
    if (!read_journal(dirfd, v, segs, state)) {
        return 0;
    }
    for (i = 1; i < SEGS; i++) {
        struct found f;
        char name[PPC_REC_SEG_NAME];

        if (state[i] != 2) {
            continue;
        }
        ppc_rec_seg_name(i, name, sizeof(name));
        if (!is_there(dirfd, name, NULL)) {
            return bad("%s is not there, and the journal says it is", name);
        }
        if (!whole_segment(dirfd, i, after, &f)) {
            return 0;
        }
        if (f.bytes != segs[i].bytes || f.packets != segs[i].packets || f.first != segs[i].first_seq ||
            f.last != segs[i].last_seq || segs[i].t0_ms != PKT_MS(f.first) || segs[i].t1_ms != PKT_MS(f.last)) {
            return bad("segment %u holds %u packets %u-%u in %llu B, its record says %u, %u-%u, %llu B, %u-%u ms", i,
                       (unsigned)f.packets, (unsigned)f.first, (unsigned)f.last, (unsigned long long)f.bytes,
                       (unsigned)segs[i].packets, (unsigned)segs[i].first_seq, (unsigned)segs[i].last_seq,
                       (unsigned long long)segs[i].bytes, (unsigned)segs[i].t0_ms, (unsigned)segs[i].t1_ms);
        }
        after = f.last;
        v->kept++;
        v->packets += f.packets;
        v->bytes += f.bytes;
        v->last = f.last;
    }
    fd = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    d = fd >= 0 ? fdopendir(fd) : NULL;
    ok = d != NULL;
    while (ok && (e = readdir(d)) != NULL) {
        int part = 0;
        uint32_t s = ppc_rec_seg_of(e->d_name, &part);

        /* a file the journal says is gone may be there: that is written
         * first, and the writer ended between the two */
        if (s && (part || s >= SEGS || state[s] < 2)) {
            ok = bad("%.60s is there, and the journal does not say so", e->d_name);
        }
    }
    if (d) {
        closedir(d);
    }
    /* an end nobody but the files could write */
    if (ok && (v->end.why == PPC_REC_END_HELPER || v->end.why == PPC_REC_END_INTERRUPTED) &&
        (v->end.seen != v->end.stored + v->end.shed + v->end.held || v->end.stored != v->end.written + v->end.unwritten ||
         v->end.segments != v->kept || v->end.losses_known || v->end.removed > v->end.written ||
         v->end.bytes_kept != v->bytes || v->end.bytes_kept > v->end.bytes_written ||
         v->end.segments_gone != v->gone || v->end.written - v->end.removed != v->packets)) {
        ok = bad("the end's sums are not the files': %u files of %llu B, %llu packets written and %llu removed, against "
                 "%u files of %llu B, %u packets",
                 (unsigned)v->end.segments, (unsigned long long)v->end.bytes_kept, (unsigned long long)v->end.written,
                 (unsigned long long)v->end.removed, (unsigned)v->kept, (unsigned long long)v->bytes, (unsigned)v->packets);
    }
    return ok;
}

/* The writer holds the journal's lock as long as it lives. */
static int wait_unlocked(int dirfd)
{
    uint64_t until = now_ms() + 20000u;
    int fd = openat(dirfd, PPC_REC_JOURNAL_FILE, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);

    if (fd < 0) {
        return errno == ENOENT;
    }
    while (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (now_ms() >= until) {
            close(fd);
            return bad("a writer still holds the journal");
        }
        nap(1);
    }
    close(fd);
    return 1;
}

/* The recordings in a captures folder but OTHER, and the last one's name. */
static int the_recording(int cap, char name[PPC_REC_NAME])
{
    int fd = openat(cap, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *d = fd >= 0 ? fdopendir(fd) : NULL;
    struct dirent *e;
    int n = 0;

    name[0] = '\0';
    while (d && (e = readdir(d)) != NULL) {
        if (ppc_rec_name_ok(e->d_name) && strcmp(e->d_name, OTHER) != 0) {
            snprintf(name, PPC_REC_NAME, "%.39s", e->d_name);
            n++;
        }
    }
    if (d) {
        closedir(d);
    }
    return n;
}

/* The folder of the one recording there, its writer gone. -1 without. */
static int open_one(int cap)
{
    char name[PPC_REC_NAME];
    const char *why = "";
    int dir = the_recording(cap, name) == 1 ? capture_rec_open_dir(cap, name, &why) : -1;

    if (dir >= 0 && !wait_unlocked(dir)) {
        close(dir);
        return -1;
    }
    return dir;
}

/* Open a recording as the helper does, twice: the second time changes
 * nothing. Then judge it. 1 when all is well; -1 when there is nothing to
 * open (code says why). */
static int open_twice(int dirfd, struct verdict *v, const char **code)
{
    size_t n1 = 0;
    size_t n2 = 0;
    size_t jn = 0;
    const char *w2 = "";
    uint8_t *a = capture_rec_load(dirfd, &n1, code);
    uint8_t *b;
    uint8_t *j;
    uint64_t pic;
    int ok;

    memset(v, 0, sizeof(*v));
    if (!a) {
        return -1;
    }
    pic = picture(dirfd, NULL);
    b = capture_rec_load(dirfd, &n2, &w2);
    ok = b && n1 == n2 && memcmp(a, b, n1) == 0 ? 1 : bad("a second opening gives another journal (%s)", w2);
    if (ok && picture(dirfd, NULL) != pic) {
        ok = bad("a second opening changed the folder");
    }
    j = slurp(dirfd, PPC_REC_JOURNAL_FILE, &jn);
    if (ok && (!j || jn != n1 || memcmp(j, a, jn) != 0)) {
        ok = bad("what was loaded is not what is on the card");
    }
    free(a);
    free(b);
    free(j);
    return ok && examine(dirfd, v);
}

/* ---- a helper ------------------------------------------------------------------------------------- */

/* Pump until the writer has everything, or (finished) until it has ended. */
static int pump_until(struct capture_rec *cr, int finished, unsigned ms)
{
    uint64_t until = now_ms() + ms;

    for (;;) {
        struct pollfd p[2];
        int out;
        int want;
        uint32_t left;

        capture_rec_pump(cr);
        capture_rec_queue(cr, &left, NULL, NULL);
        p[0].fd = capture_rec_fd(cr, &out, &want);
        p[0].events = POLLIN;
        p[0].revents = 0;
        p[1].fd = want ? out : -1;
        p[1].events = POLLOUT;
        p[1].revents = 0;
        if (finished ? capture_rec_done(cr) != 0 : left == 0) {
            return 1;
        }
        if (now_ms() >= until) {
            return 0;
        }
        poll(p, 2, 20);
    }
}

static void pump_for(struct capture_rec *cr, unsigned ms)
{
    uint64_t t0 = now_ms();

    while (now_ms() - t0 < ms) {
        capture_rec_pump(cr);
        nap(20);
    }
}

/* The small recording, a step at a time, so a helper can end after any:
 * four segments of 24 packets, the second of 12; the first two are removed;
 * the last is open from step 16 to 20. */
#define STORY_STEPS 22
#define DOZEN 12u

static int dozen(struct tape *t, uint32_t from)
{
    uint32_t seq;

    for (seq = from; seq < from + DOZEN; seq++) {
        tape_packet(t, seq);
    }
    return 0;
}

static int story(struct tape *t, int step)
{
    switch (step) {
    case 0:
        return tape_session(t);
    case 1:
        return tape_open(t, 1);
    case 2:
        return dozen(t, 1);
    case 3:
        return dozen(t, 20);
    case 4:
        return tape_close(t);
    case 5:
        return tape_open(t, 101);
    case 6:
        return dozen(t, 101);
    case 7:
        return tape_bucket(t, 0, DOZEN * 3u, 0);
    case 8:
        return tape_close(t);
    case 9:
        return tape_drop(t, 1);
    case 10:
        return tape_open(t, 201);
    case 11:
        return dozen(t, 201);
    case 12:
        return dozen(t, 240);
    case 13:
        return tape_close(t);
    case 14:
        return tape_bucket(t, 1, DOZEN * 2u, 3);
    case 15:
        return tape_drop(t, 2);
    case 16:
        return tape_open(t, 301);
    case 17:
        return dozen(t, 301);
    case 18:
        return dozen(t, 320);
    case 19:
        return tape_bucket(t, 2, DOZEN * 2u, 0);
    case 20:
        return tape_close(t);
    default:
        return tape_end(t, PPC_REC_END_USER, PKT_MS(400));
    }
}

#define H_OK 0
#define H_NOSTART 10 /* START failed */
#define H_STUCK 11
#define H_BAD 12     /* it finished, and says that it ended badly */

/* Run the story in this process up to `steps` of its steps, then finish
 * (all of them) or end without a word. The writer has what came before
 * steps 5 and 10 before they come. */
static int helper(int cap, int steps, const struct capture_rec_fault *f)
{
    struct capture_rec *cr;
    struct tape t;
    char name[PPC_REC_NAME];
    char text[128];
    const char *why = "";
    int i;

    capture_rec_test_fault(f);
    capture_rec_test_quick(1, 0);
    cr = capture_rec_start(cap, name, &why, text, sizeof(text));
    if (!cr) {
        return H_NOSTART;
    }
    memset(&t, 0, sizeof(t));
    capture_rec_sink(cr, &t.k);
    for (i = 0; i < steps; i++) {
        story(&t, i); /* a sink whose writer is gone refuses: the recorder's to count */
        if (i == 4 || i == 9) {
            pump_until(cr, 0, 5000);
        }
    }
    if (steps < STORY_STEPS) {
        pump_until(cr, 0, 5000);
        _exit(H_OK);
    }
    capture_rec_finish(cr);
    if (!pump_until(cr, 1, 20000)) {
        return H_STUCK;
    }
    i = capture_rec_done(cr) == 1 ? H_OK : H_BAD;
    capture_rec_free(cr);
    return i;
}

static int run_helper(int cap, int steps, const struct capture_rec_fault *f)
{
    int status = 0;
    pid_t pid;

    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        _exit(helper(cap, steps, f));
    }
    if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) {
        return 0xff;
    }
    return WEXITSTATUS(status);
}

/* ---- normal life ------------------------------------------------------------------------------------- */

/* The bytes given, kept beside what the card got. */
struct given {
    struct ppc_rec_sink to;
    uint8_t journal[65536];
    size_t jn;
    uint8_t seg[8][65536];
    size_t sn[8];
    uint32_t cur;
};

static int g_open(void *c, uint32_t n)
{
    struct given *g = c;

    g->cur = n;
    return g->to.open(g->to.ctx, n);
}

static int g_data(void *c, const uint8_t *p, uint32_t len)
{
    struct given *g = c;

    memcpy(g->seg[g->cur] + g->sn[g->cur], p, len);
    g->sn[g->cur] += len;
    return g->to.data(g->to.ctx, p, len);
}

static int g_close(void *c, uint32_t n, const uint8_t *p, uint32_t len)
{
    struct given *g = c;

    memcpy(g->seg[n] + g->sn[n], p, len);
    g->sn[n] += len;
    return g->to.close(g->to.ctx, n, p, len);
}

static int g_drop(void *c, uint32_t n)
{
    struct given *g = c;

    return g->to.drop(g->to.ctx, n);
}

static int g_journal(void *c, const uint8_t *p, uint32_t len)
{
    struct given *g = c;

    memcpy(g->journal + g->jn, p, len);
    g->jn += len;
    return g->to.journal(g->to.ctx, p, len);
}

static int proc_line(pid_t pid, const char *key, char *out, size_t n)
{
    char path[64];
    char line[256];
    FILE *f;
    size_t k = strlen(key);

    out[0] = '\0';
    snprintf(path, sizeof(path), "/proc/%ld/status", (long)pid);
    f = fopen(path, "re");
    while (f && fgets(line, sizeof(line), f)) {
        if (strncmp(line, key, k) == 0) {
            snprintf(out, n, "%s", line + k + strspn(line + k, "\t "));
            out[strcspn(out, "\n")] = '\0';
            break;
        }
    }
    if (f) {
        fclose(f);
    }
    return out[0] != '\0';
}

static uid_t identity(void)
{
    return geteuid() ? geteuid() : (uid_t)POS_CAPTURE_ID;
}

static void normal_life(void)
{
    static struct given g;
    struct capture_rec *cr;
    struct ppc_rec_card card;
    struct tape t;
    struct verdict v;
    struct found f;
    struct stat sb;
    const char *why = "";
    char name[PPC_REC_NAME];
    char line[128];
    char text[128] = "";
    uint8_t *b;
    size_t n;
    uint32_t waiting;
    uint32_t high;
    uint64_t refused;
    uint64_t pic;
    int cap = captures("life");
    int dir;
    int out;
    int want;
    int ok;
    int i;

    cr = capture_rec_start(cap, name, &why, text, sizeof(text));
    if (!cr) {
        bad("%s: %s", why, text);
    }
    check("a writer starts", cr != NULL);
    if (!cr) {
        return;
    }
    capture_rec_card(cr, &card);
    ok = ppc_rec_name_ok(name) && strncmp(name, "recording-20", 12) == 0 && is_there(cap, name, &sb) &&
         S_ISDIR(sb.st_mode) && (sb.st_mode & 07777) == 0700 && sb.st_uid == identity();
    dir = capture_rec_open_dir(cap, name, &why);
    ok &= dir >= 0 && is_there(dir, PPC_REC_JOURNAL_FILE, &sb) && S_ISREG(sb.st_mode) &&
          (sb.st_mode & 07777) == 0600 && sb.st_size == PPC_RJ_HEAD_LEN && sb.st_uid == identity();
    check("its folder is new, named by the UTC time, 0700 and the capture identity's, its journal 0600 with its head", ok);
    check("how much room the card has is known at once", card.free_bytes > 0 && card.closed == 0 && card.failed == 0);
    ok = proc_line(capture_rec_test_pid(cr), "Seccomp:", line, sizeof(line)) && strcmp(line, "2") == 0;
    ok &= proc_line(capture_rec_test_pid(cr), "NoNewPrivs:", line, sizeof(line)) && strcmp(line, "1") == 0;
    ok &= proc_line(capture_rec_test_pid(cr), "CapEff:", line, sizeof(line)) && strtoull(line, NULL, 16) == 0;
    ok &= proc_line(capture_rec_test_pid(cr), "CapPrm:", line, sizeof(line)) && strtoull(line, NULL, 16) == 0;
    ok &= proc_line(capture_rec_test_pid(cr), "Uid:", line, sizeof(line)) && strtoul(line, NULL, 10) == identity();
    check("the writer is filtered (Seccomp 2), holds no capability, can gain none, and is not root", ok);

    memset(&g, 0, sizeof(g));
    capture_rec_sink(cr, &g.to);
    g.jn = (size_t)ppc_rj_head(g.journal, sizeof(g.journal));
    memset(&t, 0, sizeof(t));
    t.k.ctx = &g;
    t.k.open = g_open;
    t.k.data = g_data;
    t.k.close = g_close;
    t.k.drop = g_drop;
    t.k.journal = g_journal;
    ok = 1;
    for (i = 0; i < 9; i++) {
        ok &= story(&t, i) == 0;
    }
    for (i = 0; i < 100 && card.closed != 2; i++) {
        capture_rec_pump(cr);
        capture_rec_card(cr, &card);
        nap(20);
    }
    check("it says which segment is whole on the card", ok && card.closed == 2 && card.failed == 0);
    check("a recording that runs cannot be opened: busy",
          capture_rec_load(dir, &n, &why) == NULL && strcmp(why, "busy") == 0);
    check("its closed files can be read while it runs", whole_segment(dir, 1, 0, &f) && whole_segment(dir, 2, 0, &f));
    ok = 1;
    for (i = 9; i < STORY_STEPS; i++) {
        ok &= story(&t, i) == 0;
    }
    capture_rec_finish(cr);
    ok &= pump_until(cr, 1, 20000) && capture_rec_done(cr) == 1;
    check("it finishes, with everything synced and named", ok);
    i = -1;
    check("and leaves of itself: its process ends, and well",
          waitpid(capture_rec_test_pid(cr), &i, 0) == capture_rec_test_pid(cr) && WIFEXITED(i) && WEXITSTATUS(i) == 0);
    ok = t.k.data(t.k.ctx, (const uint8_t *)"", 0) != 0 && t.k.journal(t.k.ctx, (const uint8_t *)"", 0) != 0;
    capture_rec_fd(cr, &out, &want);
    capture_rec_queue(cr, &waiting, &high, &refused);
    check("then the queue is empty, its high-water mark kept, and nothing more is taken",
          ok && out == -1 && want == 0 && waiting == 0 && high > 0 && high < CAPTURE_REC_QUEUE && refused == 1);
    capture_rec_free(cr);
    ok = wait_unlocked(dir);
    b = slurp(dir, PPC_REC_JOURNAL_FILE, &n);
    ok &= b && n == g.jn && memcmp(b, g.journal, n) == 0;
    free(b);
    check("the journal is the bytes the recorder gave, in their order, after its head", ok);
    ok = 1;
    for (i = 1; i <= 4; i++) {
        char seg[PPC_REC_SEG_NAME];

        ppc_rec_seg_name((uint32_t)i, seg, sizeof(seg));
        b = slurp(dir, seg, &n);
        ok &= i <= 2 ? b == NULL : b && n == g.sn[i] && memcmp(b, g.seg[i], n) == 0;
        ok &= i <= 2 || (is_there(dir, seg, &sb) && (sb.st_mode & 07777) == 0600 && sb.st_uid == identity());
        free(b);
    }
    check("each file kept is the bytes given, 0600; the two removed are gone", ok);
    pic = picture(dir, NULL);
    ok = open_twice(dir, &v, &why) == 1 && picture(dir, NULL) == pic && v.kept == 2 && v.packets == DOZEN * 4u &&
         v.recovered == 0 && v.salvaged == 0 && v.end.why == PPC_REC_END_USER;
    check("opening it changes nothing and gives the journal", ok);
    close(dir);
    close(cap);
    reap();
}

/* The cadence, on the clock: a packet now and then is synced within five
 * seconds, and 4 MiB at once. */
static void cadence(void)
{
    struct capture_rec *cr;
    struct capture_rec_counts a;
    struct capture_rec_counts b;
    struct tape t;
    const char *why = "";
    char name[PPC_REC_NAME];
    char text[128];
    int cap = captures("cadence");
    uint32_t seq = 1;
    uint64_t t0;
    uint64_t when = 0;

    cr = capture_rec_start(cap, name, &why, text, sizeof(text));
    if (!cr) {
        check("a writer for the cadence", 0);
        return;
    }
    memset(&t, 0, sizeof(t));
    capture_rec_sink(cr, &t.k);
    tape_session(&t);
    tape_open(&t, 1);
    t0 = now_ms();
    tape_packet(&t, seq++);
    pump_for(cr, 1500); /* what the file's making took is counted by now */
    capture_rec_test_counts(cr, &a);
    while (now_ms() - t0 < 7500 && !when) {
        capture_rec_pump(cr);
        capture_rec_test_counts(cr, &b);
        if (b.syncs > a.syncs) {
            when = now_ms() - t0;
        }
        nap(20);
    }
    snprintf(text, sizeof(text), "one packet is synced within 5 s, and is said to be within one more (%llu ms)",
             (unsigned long long)when);
    check(text, when > 4000 && when < 6700);
    capture_rec_test_counts(cr, &a);
    t0 = now_ms();
    while (t.bytes < 6u * 1024u * 1024u && now_ms() - t0 < 3000) {
        if (tape_packet(&t, seq) == 0) {
            seq++;
        }
        capture_rec_pump(cr);
    }
    pump_until(cr, 0, 1000);
    pump_for(cr, 1300);
    capture_rec_test_counts(cr, &b);
    check("4 MiB are synced without waiting for the clock",
          t.bytes >= 6u * 1024u * 1024u && b.syncs > a.syncs && now_ms() - t0 < 4900);
    tape_close(&t);
    tape_end(&t, PPC_REC_END_LIMIT, PKT_MS(seq));
    capture_rec_finish(cr);
    check("and the recording ends well", pump_until(cr, 1, 20000) && capture_rec_done(cr) == 1);
    capture_rec_free(cr);
    close(cap);
    reap();
}

/* ---- what the writer lets go of ------------------------------------------------------------------------- */

#define L_START 1
#define L_SOCKET 2
#define L_LOCK 4
#define L_PIPE 8
#define L_MAP 16
#define L_SIGNAL 32
#define L_END 64

/* A helper with what pos-capture has when it starts a recording: the
 * shell's socket on 0 and 1, the capture's lock, a pipe of the tuner's, a
 * mapping shared with the kernel. It lets go of each and looks whether
 * anybody still has it. */
static int letting_go(int cap)
{
    struct capture_rec *cr;
    struct tape t;
    char name[PPC_REC_NAME];
    char path[512];
    char text[128];
    const char *why = "";
    char c;
    int sv[2];
    int pp[2];
    int lock;
    int again;
    int mem;
    void *m;
    int bits = 0;

    path_of(path, sizeof(path), "lock");
    lock = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    mem = memfd_create("ring", MFD_ALLOW_SEALING); /* not even close-on-exec */
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0 || mem < 0 || ftruncate(mem, 65536) != 0 || pipe(pp) != 0 ||
        socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
        return L_START;
    }
    m = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_SHARED, mem, 0);
    if (m == MAP_FAILED || dup2(sv[1], 0) < 0 || dup2(sv[1], 1) < 0) {
        return L_START;
    }
    close(sv[1]);
    cr = capture_rec_start(cap, name, &why, text, sizeof(text));
    if (!cr) {
        return L_START;
    }
    memset(&t, 0, sizeof(t));
    capture_rec_sink(cr, &t.k);
    tape_session(&t);
    tape_open(&t, 1);
    tape_packet(&t, 1);
    pump_until(cr, 0, 5000);
    /* the shell's end reads an end once the helper's two copies are gone */
    close(0);
    close(1);
    if (recv(sv[0], &c, 1, MSG_DONTWAIT) != 0) {
        bits |= L_SOCKET;
    }
    close(lock);
    again = open(path, O_RDWR | O_CLOEXEC);
    if (again < 0 || flock(again, LOCK_EX | LOCK_NB) != 0) {
        bits |= L_LOCK;
    }
    close(pp[1]);
    fcntl(pp[0], F_SETFL, O_NONBLOCK);
    if (read(pp[0], &c, 1) != 0) {
        bits |= L_PIPE;
    }
    /* a file can be sealed against writing only while nobody has it mapped
     * for writing */
    munmap(m, 65536);
    if (fcntl(mem, F_ADD_SEALS, F_SEAL_WRITE) != 0) {
        bits |= L_MAP;
    }
    /* a signal does not end it: what the helper leaves is still written */
    kill(capture_rec_test_pid(cr), SIGTERM);
    kill(capture_rec_test_pid(cr), SIGHUP);
    kill(capture_rec_test_pid(cr), SIGINT);
    nap(50);
    tape_packet(&t, 2);
    if (tape_close(&t) != 0 || tape_end(&t, PPC_REC_END_LEFT, PKT_MS(2)) != 0) {
        bits |= L_SIGNAL;
    }
    capture_rec_finish(cr);
    if (!pump_until(cr, 1, 10000) || capture_rec_done(cr) != 1) {
        bits |= L_END;
    }
    return bits;
}

static void lets_go(void)
{
    struct verdict v;
    const char *why = "";
    int cap = captures("letgo");
    int status = 0;
    int bits = 0xff;
    int dir;
    pid_t pid;

    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        _exit(letting_go(cap));
    }
    if (pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status)) {
        bits = WEXITSTATUS(status);
    }
    check("the writer does not keep the shell's socket", !(bits & (L_START | L_SOCKET)));
    check("nor the capture's lock", !(bits & (L_START | L_LOCK)));
    check("nor a pipe of the tuner's", !(bits & (L_START | L_PIPE)));
    check("nor memory shared with another, as a capture socket's ring is", !(bits & (L_START | L_MAP)));
    check("a signal that ends the helper does not end it", !(bits & (L_START | L_SIGNAL | L_END)));
    dir = open_one(cap);
    check("and its recording is whole", dir >= 0 && open_twice(dir, &v, &why) == 1 && v.packets == 2);
    close(dir);
    close(cap);
}

/* ---- the queue full ---------------------------------------------------------------------------------------- */

static void queue_full(void)
{
    static uint8_t big[CAPTURE_REC_ROOM + 1];
    struct capture_rec *cr;
    struct tape t;
    struct verdict v;
    const char *why = "";
    char name[PPC_REC_NAME];
    char text[128];
    uint32_t waiting;
    uint32_t at_refusal;
    uint32_t seq = 1;
    uint32_t gap_from;
    uint64_t refused;
    uint64_t t0;
    int cap = captures("full");
    int dir;
    int ok;
    int i;

    cr = capture_rec_start(cap, name, &why, text, sizeof(text));
    if (!cr) {
        check("a writer for the full queue", 0);
        return;
    }
    memset(&t, 0, sizeof(t));
    capture_rec_sink(cr, &t.k);
    tape_session(&t);
    tape_open(&t, 1);
    pump_until(cr, 0, 5000);
    nap(50);
    kill(capture_rec_test_pid(cr), SIGSTOP); /* a card that takes nothing */
    nap(20);
    while (seq < 100000u && tape_packet(&t, seq) == 0) {
        seq++;
        if (seq % 64u == 0) {
            capture_rec_pump(cr);
        }
    }
    gap_from = seq;
    capture_rec_queue(cr, &waiting, NULL, &refused);
    at_refusal = waiting;
    check("packets are taken until the queue has only the room kept for the journal and a close, then refused",
          refused == 1 && waiting <= CAPTURE_REC_QUEUE - CAPTURE_REC_ROOM &&
              waiting > CAPTURE_REC_QUEUE - CAPTURE_REC_ROOM - 512u);
    for (i = 0; i < 1000; i++) {
        tape_packet(&t, ++seq);
        capture_rec_pump(cr);
    }
    capture_rec_queue(cr, &waiting, NULL, &refused);
    check("a packet refused leaves nothing of itself in the queue, and each is counted",
          refused == 1001 && waiting == at_refusal && t.refused == 1001);
    ok = 1;
    for (i = 0; i < 1100; i++) {
        ok &= tape_bucket(&t, (uint32_t)i, 1, 1) == 0; /* three hours of them */
    }
    ok &= tape_close(&t) == 0;
    capture_rec_queue(cr, &waiting, NULL, NULL);
    check("the journal's records and the segment's close are taken all the same", ok && waiting > at_refusal + 100000u);
    ok = tape_open(&t, ++seq) == 0 && tape_packet(&t, seq) == -1 && tape_packet(&t, seq) == -1;
    check("so is what a new file begins with, and not a packet more", ok);
    check("a piece longer than the room that is kept is refused whole",
          t.k.journal(t.k.ctx, big, sizeof(big)) == -1 && t.k.close(t.k.ctx, 2, big, sizeof(big)) == -1);
    kill(capture_rec_test_pid(cr), SIGCONT);
    ok = 1;
    for (t0 = now_ms(); now_ms() - t0 < 10000;) {
        uint32_t before;
        int took;

        capture_rec_queue(cr, &before, NULL, NULL);
        took = t.k.data(t.k.ctx, big, 0) == 0;
        ok &= took == (before <= CAPTURE_REC_QUEUE / 2u);
        if (took) {
            break;
        }
        capture_rec_pump(cr);
    }
    check("once the card takes them again, packets are taken when half the queue is empty: one gap, not a thousand", ok);
    tape_packet(&t, seq);
    tape_close(&t);
    tape_end(&t, PPC_REC_END_USER, PKT_MS(seq));
    capture_rec_finish(cr);
    ok = pump_until(cr, 1, 20000) && capture_rec_done(cr) == 1;
    capture_rec_free(cr);
    dir = capture_rec_open_dir(cap, name, &why);
    ok &= dir >= 0 && wait_unlocked(dir) && examine(dir, &v) && v.kept == 2 && v.packets == gap_from && v.last == seq;
    check("what was taken is on the card, all of it, and what was refused is not", ok);
    close(dir);
    close(cap);
    reap();
}

/* ---- START refused ------------------------------------------------------------------------------------------ */

static void start_refused(void)
{
    static const struct {
        const char *what;
        const char *kind;
        uint32_t nth;
        int err;
        uint8_t half;
        int priv;
        const char *code;
    } cases[] = {
        { "no room for the journal", "journal-make", 1, ENOSPC, 0, 0, "nospace" },
        { "no room for its head, half of it written", "jwrite", 1, ENOSPC, 1, 0, "nospace" },
        { "the head cannot be synced", "journal", 1, EIO, 0, 0, "io" },
        { "the folder cannot be synced", "folder", 1, EIO, 0, 0, "io" },
        { "the captures folder cannot be synced", "folder", 2, EIO, 0, 0, "io" },
        { "the writer cannot drop its privileges", NULL, 0, 0, 0, 1, "privilege" },
        { "the writer cannot confine itself", NULL, 0, 0, 0, 3, "privilege" },
    };
    struct capture_rec *cr;
    const char *why = "";
    char name[PPC_REC_NAME];
    char names[3][PPC_REC_NAME];
    char text[128];
    char what[300];
    int cap = captures("refused");
    uint64_t pic;
    unsigned i;
    int ok;

    spill(cap, "capture-20261216-070000.pcapng", "not ours to touch", 17);
    pic = picture(cap, NULL);
    cr = capture_rec_start(-1, name, &why, text, sizeof(text));
    check("no captures folder: nodir, and a sentence", !cr && strcmp(why, "nodir") == 0 && text[0] && !name[0]);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        struct capture_rec_fault f = { cases[i].kind, cases[i].nth, cases[i].err, cases[i].half, 1 };

        capture_rec_test_fault(&f);
        capture_priv_test_fail(cases[i].priv);
        why = "";
        text[0] = '\0';
        cr = capture_rec_start(cap, name, &why, text, sizeof(text));
        snprintf(what, sizeof(what), "%s: %s (\"%s\"), and nothing is left", cases[i].what, cases[i].code, text);
        check(what, !cr && strcmp(why, cases[i].code) == 0 && text[0] && !name[0] && picture(cap, NULL) == pic &&
                        waitpid(-1, NULL, WNOHANG) == -1);
    }
    capture_rec_test_fault(NULL);
    capture_priv_test_fail(0);
    cr = capture_rec_start(cap, name, &why, text, sizeof(text));
    ok = cr && is_there(cap, name, NULL);
    capture_rec_free(cr);
    check("a START that failed after it: freed before anything was recorded, its folder is gone again",
          ok && picture(cap, NULL) == pic);
    while (waitpid(-1, NULL, 0) > 0) {
    }
    ok = 1;
    for (i = 0; i < 3; i++) {
        struct capture_rec *x = capture_rec_start(cap, names[i], &why, text, sizeof(text));
        struct tape t;

        ok &= x != NULL && ppc_rec_name_ok(names[i]);
        if (x) {
            memset(&t, 0, sizeof(t));
            capture_rec_sink(x, &t.k);
            tape_session(&t);
            tape_end(&t, PPC_REC_END_USER, 0);
            capture_rec_finish(x);
            ok &= pump_until(x, 1, 10000) && capture_rec_done(x) == 1;
            capture_rec_free(x);
        }
    }
    snprintf(what, sizeof(what), "three one after the other each get a folder of their own (%s, %s, %s)", names[0], names[1],
             names[2]);
    check(what, ok && strcmp(names[0], names[1]) && strcmp(names[1], names[2]) && strcmp(names[0], names[2]) &&
                    the_recording(cap, name) == 3);
    close(cap);
    while (waitpid(-1, NULL, 0) > 0) {
    }
}

/* ---- the helper gone, the writer gone, the card failing --------------------------------------------------------- */

static void helper_gone(void)
{
    char what[200];
    int steps;
    int ok = 1;

    for (steps = 0; steps < STORY_STEPS && ok; steps++) {
        struct verdict v;
        const char *why = "";
        char where[40];
        int cap = captures("gone");
        int dir = -1;

        snprintf(where, sizeof(where), "after %d steps", steps);
        if (run_helper(cap, steps, NULL) != H_OK || (dir = open_one(cap)) < 0) {
            ok = bad("no recording") || bad_at(where);
        } else {
            uint64_t pic = picture(dir, NULL);

            /* it needs no recovery: opening it changes nothing */
            ok = examine(dir, &v) &&
                 (v.end.why == PPC_REC_END_HELPER || bad("the end says %s", ppc_rec_end_name(v.end.why))) &&
                 open_twice(dir, &v, &why) == 1 && (picture(dir, NULL) == pic || bad("opening it changed it"));
            if (!ok) {
                bad_at(where);
            }
            /* every packet that was given, and the open file closed */
            if (ok && steps == 19 && (v.packets != DOZEN * 4u || v.salvaged != 1 || v.end.written != DOZEN * 7u)) {
                ok = bad("%u packets kept, %llu written", (unsigned)v.packets, (unsigned long long)v.end.written);
            }
        }
        close(dir);
        close(cap);
    }
    snprintf(what, sizeof(what),
             "the helper gone without an end after each of %d steps: the writer closed the file it had, said so and left", steps);
    check(what, ok && steps == STORY_STEPS);
}

/* Marks come to keep files that are closed already: each close is said
 * again, some twice, one of a file that is removed all the same. Then the
 * helper goes without an end (the writer writes it), or the writer is
 * killed (recovery does). */
static void close_repeated(void)
{
    char what[240];
    int killed;

    for (killed = 0; killed < 2; killed++) {
        struct capture_rec *cr;
        struct verdict v;
        struct tape t;
        const char *why = "";
        char name[PPC_REC_NAME];
        char text[128];
        uint32_t left;
        uint64_t t0;
        int cap = captures("repeat");
        int dir;
        int ok;

        capture_rec_test_quick(1, 0);
        cr = capture_rec_start(cap, name, &why, text, sizeof(text));
        if (!cr) {
            check("a writer for closes said again", 0);
            return;
        }
        memset(&v, 0, sizeof(v));
        memset(&t, 0, sizeof(t));
        capture_rec_sink(cr, &t.k);
        ok = tape_session(&t) == 0 && tape_open(&t, 1) == 0 && dozen(&t, 1) == 0 && tape_close(&t) == 0;
        ok &= tape_open(&t, 101) == 0 && dozen(&t, 101) == 0 && dozen(&t, 120) == 0 && tape_close(&t) == 0;
        ok &= tape_protect(&t, 1) == 0 && tape_protect(&t, 2) == 0; /* with no file open */
        ok &= tape_open(&t, 201) == 0 && dozen(&t, 201) == 0 && tape_close(&t) == 0;
        ok &= tape_open(&t, 301) == 0 && dozen(&t, 301) == 0;
        ok &= tape_protect(&t, 1) == 0 && tape_protect(&t, 3) == 0; /* while the fourth is */
        ok &= tape_drop(&t, 2) == 0;
        ok &= tape_bucket(&t, 0, DOZEN * 5u, 0) == 0;
        /* the writer has all of it, and has put it in its files */
        ok &= pump_until(cr, 0, 5000);
        dir = capture_rec_open_dir(cap, name, &why);
        for (t0 = now_ms(); dir >= 0 && now_ms() - t0 < 10000; nap(2)) {
            struct stat sb;

            if (is_there(dir, PPC_REC_JOURNAL_FILE, &sb) && (uint64_t)sb.st_size == PPC_RJ_HEAD_LEN + t.journal) {
                break; /* the bucket was the last thing given */
            }
        }
        if (killed) {
            kill(capture_rec_test_pid(cr), SIGKILL);
        }
        capture_rec_queue(cr, &left, NULL, NULL);
        capture_rec_free(cr); /* its pipe ends, as when the helper goes */
        ok = ok && left == 0 && dir >= 0 && wait_unlocked(dir) && (killed || examine(dir, &v)) && open_twice(dir, &v, &why) == 1;
        ok = ok && (v.end.why == (killed ? PPC_REC_END_INTERRUPTED : PPC_REC_END_HELPER) ||
                    bad("the end says %s", ppc_rec_end_name(v.end.why)));
        ok = ok && ((v.repeats == 4 && v.kept == 3 && v.packets == DOZEN * 3u && v.end.written == DOZEN * 5u &&
                     v.end.removed == DOZEN * 2u && v.end.segments_gone == 1 && v.end.unwritten == 0) ||
                    bad("%u said again, %u files, %u packets; %llu written, %llu removed", (unsigned)v.repeats,
                        (unsigned)v.kept, (unsigned)v.packets, (unsigned long long)v.end.written,
                        (unsigned long long)v.end.removed));
        snprintf(what, sizeof(what),
                 "closes said again for a mark, %s: the end counts each file once (%u files, %llu packets written, %llu removed)",
                 killed ? "then the writer killed and the recording recovered" : "then the helper gone and the writer ending it",
                 (unsigned)v.end.segments, (unsigned long long)v.end.written, (unsigned long long)v.end.removed);
        check(what, ok);
        close(dir);
        close(cap);
        reap();
    }
}

/* One run with a fault, beside a saved capture and another recording, and
 * what is left: judged. *was gets how the helper ended. */
static int fault_run(const struct capture_rec_fault *f, int *was)
{
    struct verdict v;
    const char *why = "";
    char name[PPC_REC_NAME];
    char label[96];
    int cap = captures("fault");
    uint64_t pic;
    int rc;
    int dir;
    int n;
    int ok;

    spill(cap, "capture-20261216-070000.pcapng", "a saved capture", 15);
    mkdirat(cap, OTHER, 0700);
    dir = openat(cap, OTHER, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    spill(dir, PPC_REC_JOURNAL_FILE, "another recording", 17);
    spill(dir, ".seg-000001.pcapng.part", "its open file", 13);
    spill(dir, "seg-000002.pcapng", "its other file", 14);
    close(dir);
    pic = picture(cap, NULL);
    rc = run_helper(cap, STORY_STEPS, f);
    *was = rc;
    snprintf(label, sizeof(label), "%s %u, err %d%s%s (helper %d)", f->what ? f->what : "step", (unsigned)f->nth, f->err,
             f->half ? ", half" : "", f->stays ? ", stays" : "", rc);
    n = the_recording(cap, name);
    if (n == 0 && (rc == H_NOSTART || rc == CAPTURE_REC_TEST_DIED)) {
        ok = picture(cap, NULL) == pic || bad("something beside the recording changed") || bad_at(label);
        close(cap);
        return ok;
    }
    if (n != 1 || rc == H_NOSTART) {
        close(cap);
        return bad("%s: %d recordings", label, n);
    }
    dir = open_one(cap);
    ok = dir >= 0 || bad("its folder cannot be opened");
    if (ok) {
        int got = open_twice(dir, &v, &why);

        if (got == -1) {
            /* only before the first records are on the card is there nothing
             * to open, and then there is no file either */
            ok = (strcmp(why, "nofile") == 0 || strcmp(why, "badfile") == 0) &&
                 !is_there(dir, "seg-000001.pcapng", NULL) && !is_there(dir, ".seg-000001.pcapng.part", NULL);
            ok = ok || bad("cannot be opened: %s", why);
        } else {
            ok = got == 1 && ((rc != H_OK || (!v.recovered && !v.salvaged && v.end.why == PPC_REC_END_USER)) ||
                              bad("it ended well and was closed again"));
        }
    }
    if (ok && picture(cap, name) != pic) {
        ok = bad("something beside the recording changed");
    }
    if (!ok) {
        bad_at(label);
    }
    if (dir >= 0) {
        close(dir);
    }
    close(cap);
    return ok;
}

static void ended_at_every_step(void)
{
    char what[240];
    unsigned half;

    for (half = 0; half < 2; half++) {
        uint32_t k;
        int ok = 1;
        int was = -1;

        for (k = 1; k < 400 && ok && was != H_OK; k++) {
            struct capture_rec_fault f = { NULL, k, 0, (uint8_t)half, 0 };

            ok = fault_run(&f, &was);
        }
        snprintf(what, sizeof(what),
                 "the helper at START, then the writer, ended at each of %u durable steps%s: opened, every file whole, and "
                 "nothing to do the second time",
                 (unsigned)(k > 2 ? k - 2u : 0), half ? ", a write half done" : "");
        check(what, ok && was == H_OK && k > 30);
    }
}

static void every_step_fails(void)
{
    static const char *const kinds[] = { "make", "write", "segment", "name", "folder", "remove", "jwrite", "journal" };
    char what[240];
    unsigned i;
    unsigned e;

    for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        int writes = strstr(kinds[i], "write") != NULL;

        for (e = 0; e < 2; e++) {
            unsigned places = 0;
            unsigned said = 0;
            unsigned mode;
            int ok = 1;

            /* once or for good; a write whole or half of it */
            for (mode = 0; mode < (writes ? 4u : 2u) && ok; mode++) {
                uint32_t k;
                int was = -1;

                for (k = 1; k < 100 && ok; k++) {
                    struct capture_rec_fault f = { kinds[i], k, e ? EIO : ENOSPC, (uint8_t)(mode >> 1), (uint8_t)(mode & 1u) };

                    ok = fault_run(&f, &was);
                    if (was == H_OK && mode != 2u) {
                        break; /* there is no kth */
                    }
                    if (mode == 2u && k >= 16u) {
                        break; /* half a write, once, is a short write: no failure */
                    }
                    said += was == H_BAD;
                    places++;
                }
            }
            snprintf(what, sizeof(what),
                     "\"%s\" fails with %s, once or for good, %u times (%u said at the end): what stands is whole, and is closed",
                     kinds[i], e ? "EIO" : "ENOSPC", places, said);
            check(what, ok && places > 3 && said > 0);
        }
    }
}

/* What the recorder is told when the card fails. */
static void failure_said(void)
{
    static const struct {
        const char *what;
        struct capture_rec_fault f;
        uint8_t failed;
        uint8_t end;        /* what the journal then says: the recorder's own end, or a recovery's */
        uint32_t packets;
    } cases[] = {
        /* the third write of packets half done: the file closed short, where it was */
        { "a full card", { "write", 3, ENOSPC, 1, 1 }, PPC_REC_END_NOSPACE, PPC_REC_END_NOSPACE, 0 },
        { "a card that cannot be synced", { "segment", 2, EIO, 0, 1 }, PPC_REC_END_IO, PPC_REC_END_INTERRUPTED, 0 },
        { "a full card, found by the journal", { "jwrite", 4, ENOSPC, 1, 1 }, PPC_REC_END_NOSPACE, PPC_REC_END_INTERRUPTED, 0 },
    };
    unsigned i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        struct capture_rec *cr;
        struct ppc_rec_card card;
        struct verdict v;
        struct tape t;
        const char *why = "";
        char name[PPC_REC_NAME];
        char text[128];
        char what[240];
        int cap = captures("said");
        int dir;
        int ok;
        int s;

        capture_rec_test_fault(&cases[i].f);
        capture_rec_test_quick(1, 0);
        cr = capture_rec_start(cap, name, &why, text, sizeof(text));
        capture_rec_test_fault(NULL);
        if (!cr) {
            check("a writer whose card fails", 0);
            return;
        }
        memset(&t, 0, sizeof(t));
        capture_rec_sink(cr, &t.k);
        capture_rec_card(cr, &card);
        for (s = 0; s < STORY_STEPS - 1 && !card.failed; s++) {
            story(&t, s);
            pump_until(cr, 0, 2000);
            nap(10);
            capture_rec_pump(cr);
            capture_rec_card(cr, &card);
        }
        /* pump_until() returns once the queue is handed over, not once the
         * writer has synced: on a slow host (the sanitizers, CI on
         * 336f6d51) its report of a failed sync can come after the last
         * step. It is waited for, at most 5 s, and must still come. */
        {
            uint64_t until = now_ms() + 5000u;

            while (!card.failed && now_ms() < until) {
                nap(10);
                capture_rec_pump(cr);
                capture_rec_card(cr, &card);
            }
        }
        /* the recorder ends then, as ppc_rec_tick() tells the helper to */
        ok = card.failed == cases[i].failed;
        ok = ok || bad("after %d steps: %s", s, ppc_rec_end_name(card.failed));
        if (t.n) {
            tape_close(&t);
        }
        tape_end(&t, card.failed, PKT_MS(400));
        memset(&v, 0, sizeof(v));
        capture_rec_finish(cr);
        ok &= pump_until(cr, 1, 10000) && (capture_rec_done(cr) == -1 || bad("it says that it ended well"));
        capture_rec_card(cr, &card);
        ok &= card.failed == cases[i].failed && card.free_bytes > 0;
        capture_rec_free(cr);
        dir = open_one(cap);
        ok = ok && dir >= 0 && open_twice(dir, &v, &why) == 1 &&
             (v.end.why == cases[i].end || bad("the journal says %s", ppc_rec_end_name(v.end.why)));
        snprintf(what, sizeof(what), "%s, at step %d: said as %s; %u files and %u packets stand, and the journal ends as %s",
                 cases[i].what, s, ppc_rec_end_name(cases[i].failed), (unsigned)v.kept, (unsigned)v.packets,
                 ppc_rec_end_name(v.end.why));
        check(what, ok);
        close(dir);
        close(cap);
        reap();
    }
}

/* A journal is never longer than one that can be opened. */
static void journal_long(void)
{
    struct capture_rec *cr;
    struct ppc_rec_card card;
    struct verdict v;
    struct ppc_rj_rec r;
    struct tape t;
    struct stat sb;
    const char *why = "";
    char name[PPC_REC_NAME];
    char text[128];
    int cap = captures("long");
    int dir;
    int ok;
    uint64_t t0 = now_ms();

    cr = capture_rec_start(cap, name, &why, text, sizeof(text));
    if (!cr) {
        check("a writer for a long journal", 0);
        return;
    }
    memset(&t, 0, sizeof(t));
    capture_rec_sink(cr, &t.k);
    tape_session(&t);
    tape_open(&t, 1);
    tape_packet(&t, 1);
    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_EVENT;
    r.u.event.src = PPC_RJ_SRC_PORT;
    r.u.event.kind = PPC_PK_NBR_MANY;
    memset(r.u.event.a, 'a', sizeof(r.u.event.a) - 1u);
    memset(r.u.event.b, 'b', sizeof(r.u.event.b) - 1u);
    capture_rec_card(cr, &card);
    while (!card.failed && now_ms() - t0 < 20000) {
        unsigned i;

        for (i = 0; i < 400; i++) {
            tape_rec(&t, &r);
        }
        pump_until(cr, 0, 1000);
        capture_rec_card(cr, &card);
    }
    tape_close(&t);
    tape_end(&t, card.failed, PKT_MS(1));
    capture_rec_finish(cr);
    ok = card.failed == PPC_REC_END_NOSPACE && pump_until(cr, 1, 10000);
    capture_rec_free(cr);
    dir = open_one(cap);
    memset(&sb, 0, sizeof(sb));
    memset(&v, 0, sizeof(v));
    ok = ok && dir >= 0 && is_there(dir, PPC_REC_JOURNAL_FILE, &sb) && open_twice(dir, &v, &why) == 1;
    ok = ok && ((v.packets == 1 && v.end.why == PPC_REC_END_NOSPACE && !v.recovered) ||
                bad("%u packets, the end says %s", (unsigned)v.packets, ppc_rec_end_name(v.end.why)));
    ok = ok || bad("the card: %s; the recording: %s; %lld B", ppc_rec_end_name(card.failed), why, (long long)sb.st_size);
    snprintf(text, sizeof(text), "a journal that grows past what can be opened ends the recording in time (%lld B of %u)",
             ok ? (long long)sb.st_size : 0ll, (unsigned)PPC_REC_JOURNAL_MAX);
    check(text, ok && sb.st_size < (off_t)PPC_REC_JOURNAL_MAX && sb.st_size > (off_t)PPC_REC_JOURNAL_MAX - 1024 * 1024);
    close(dir);
    close(cap);
    reap();
}

/* The writer killed by a signal, at no step in particular, while packets
 * pour in. */
static void killed_any_time(void)
{
    char what[240];
    unsigned i;
    unsigned none = 0;
    uint32_t packets = 0;
    uint32_t files = 0;
    int ok = 1;

    for (i = 0; i < 30 && ok; i++) {
        struct capture_rec *cr;
        struct ppc_rec_card card;
        struct verdict v;
        struct tape t;
        const char *why = "";
        char name[PPC_REC_NAME];
        char text[128];
        int cap = captures("killed");
        uint32_t seq = 1;
        uint64_t end;
        int dir;
        int got;

        cr = capture_rec_start(cap, name, &why, text, sizeof(text));
        if (!cr) {
            ok = bad("no writer: %s", text);
            break;
        }
        memset(&t, 0, sizeof(t));
        capture_rec_sink(cr, &t.k);
        tape_session(&t);
        tape_open(&t, 1);
        for (end = now_ms() + 3u + rnd() % 150u; now_ms() < end;) {
            unsigned k;

            for (k = 0; k < 200; k++) {
                seq += tape_packet(&t, seq) == 0 || k % 50u == 0; /* a gap now and then */
            }
            capture_rec_pump(cr);
            if (t.packets > 3000u && t.n < 60u) {
                tape_close(&t);
                tape_bucket(&t, t.next - 2u, 1, 0);
                seq += tape_open_with(&t, seq) == 0;
                if (t.n > 4u) {
                    tape_drop(&t, t.n - 4u);
                }
            }
        }
        kill(capture_rec_test_pid(cr), SIGKILL);
        waitpid(capture_rec_test_pid(cr), NULL, 0);
        capture_rec_pump(cr);
        capture_rec_card(cr, &card);
        if (capture_rec_done(cr) != -1 || card.failed != PPC_REC_END_IO || tape_packet(&t, seq) == 0 ||
            tape_bucket(&t, 400, 0, 0) == 0) {
            ok = bad("a writer that was killed is not said to be gone");
        }
        capture_rec_free(cr);
        dir = capture_rec_open_dir(cap, name, &why);
        got = ok && dir >= 0 ? open_twice(dir, &v, &why) : 0;
        if (got == -1) {
            ok = strcmp(why, "badfile") == 0 || bad("cannot be opened: %s", why);
            none++;
        } else if (ok) {
            ok = got == 1 && (v.recovered == 1 || bad("it was not closed"));
            packets += v.packets;
            files += v.kept;
        }
        close(dir);
        close(cap);
    }
    snprintf(what, sizeof(what),
             "the writer killed outright %u times while packets pour in: %u files of %u packets, every one whole (%u times "
             "before there was one)",
             i, (unsigned)files, (unsigned)packets, none);
    check(what, ok && files > 10);
}

/* ---- torn ends ------------------------------------------------------------------------------------------------ */

/* A recording's bytes, to be laid out again as a power cut may leave them. */
struct bytes {
    uint8_t *j;
    size_t jn;
    uint8_t *seg[8];
    size_t sn[8];
    uint8_t *part;
    size_t pn;
    uint32_t part_n;
};

static void part_name(char *out, size_t n, uint32_t seg)
{
    snprintf(out, n, ".seg-%06u.pcapng.part", (unsigned)seg);
}

static void take_bytes(int dir, struct bytes *o, uint32_t part_n)
{
    char part[40];
    uint32_t i;

    memset(o, 0, sizeof(*o));
    o->j = slurp(dir, PPC_REC_JOURNAL_FILE, &o->jn);
    for (i = 1; i < 8; i++) {
        char seg[PPC_REC_SEG_NAME];

        ppc_rec_seg_name(i, seg, sizeof(seg));
        o->seg[i] = slurp(dir, seg, &o->sn[i]);
    }
    part_name(part, sizeof(part), part_n);
    o->part = slurp(dir, part, &o->pn);
    o->part_n = part_n;
}

static void free_bytes(struct bytes *o)
{
    int i;

    free(o->j);
    free(o->part);
    for (i = 1; i < 8; i++) {
        free(o->seg[i]);
    }
}

/* Where the last record of a type ends in a journal. */
static size_t after_type(const struct bytes *o, unsigned type)
{
    struct ppc_rj_rec r;
    size_t at = PPC_RJ_HEAD_LEN;
    size_t last = 0;
    int k;

    while ((k = ppc_rj_get(o->j + at, o->jn - at, &r)) > 0) {
        at += (size_t)k;
        last = r.type == type ? at : last;
    }
    return last;
}

/* A recording that stopped as its writer was about to sync the fourth
 * segment at its close: the first two removed, the third closed, the fourth
 * a part file with all its packets. */
static int interrupted(const char *where, struct bytes *o)
{
    struct capture_rec_fault f = { "segment", 4, 0, 0, 0 };
    int cap = captures(where);
    int dir;
    int ok;

    run_helper(cap, STORY_STEPS, &f);
    dir = open_one(cap);
    take_bytes(dir, o, 4);
    ok = dir >= 0 && o->j && o->part && o->seg[3] && !o->seg[1] && !o->seg[2] && !o->seg[4];
    close(dir);
    close(cap);
    if (ok) {
        /* what was written after the last sync, whether it got there or not */
        struct ppc_rj_rec r;
        uint8_t *j = calloc(1, o->jn + 4u * PPC_RJ_REC_MAX);
        size_t at = after_type(o, PPC_RJ_SEG_OPEN);
        int i;

        memcpy(j, o->j, at);
        free(o->j);
        o->j = j;
        for (i = 0; i < 3; i++) {
            memset(&r, 0, sizeof(r));
            if (i == 0) {
                r.type = PPC_RJ_BUCKET;
                r.u.bucket.frames = r.u.bucket.written = DOZEN * 2u;
            } else if (i == 1) {
                r.type = PPC_RJ_EVENT;
                r.u.event.src = PPC_RJ_SRC_NET;
                r.u.event.kind = PPC_NK_ARP_MOVED;
                r.u.event.t_ms = PKT_MS(325);
                memcpy(r.u.event.a, "192.0.2.10", 11);
            } else {
                r.type = PPC_RJ_MARK;
                r.u.mark.id = 1;
                r.u.mark.at_ms = PKT_MS(326);
            }
            at += (size_t)ppc_rj_put(o->j + at, PPC_RJ_REC_MAX, &r);
        }
        o->jn = at;
    }
    return ok;
}

/* ONE in cap, its journal and its part file cut to jn and pn bytes, with
 * zeros behind them, as a card may leave what was not synced. */
static int lay_out(int cap, const struct bytes *o, size_t jn, size_t pn, size_t zeros)
{
    static uint8_t buf[256 * 1024];
    int dir;
    uint32_t i;

    mkdirat(cap, ONE, 0700);
    dir = openat(cap, ONE, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    for (i = 1; i < 8; i++) {
        char seg[PPC_REC_SEG_NAME];

        if (o->seg[i]) {
            ppc_rec_seg_name(i, seg, sizeof(seg));
            spill(dir, seg, o->seg[i], o->sn[i]);
        }
    }
    memset(buf, 0, sizeof(buf));
    memcpy(buf, o->j, jn);
    spill(dir, PPC_REC_JOURNAL_FILE, buf, jn + zeros);
    if (o->part) {
        char part[40];

        part_name(part, sizeof(part), o->part_n);
        memset(buf, 0, sizeof(buf));
        memcpy(buf, o->part, pn);
        spill(dir, part, buf, pn + zeros);
    }
    return dir;
}

static void torn(void)
{
    static const size_t behind[3] = { 0, 7, 4096 };
    struct bytes o;
    struct verdict v;
    const char *why = "";
    char what[240];
    char where[60];
    size_t from;
    size_t k;
    uint32_t most = 0;
    uint32_t least = UINT32_MAX;
    unsigned n = 0;
    int cap;
    int ok = interrupted("torn", &o);

    check("setup: a recording with a file open, and what a power cut may leave of it", ok);
    if (!ok) {
        return;
    }
    cap = captures("torn");
    capture_rec_test_quick(1, 1);
    for (k = 0; k <= o.pn && ok; k++, n++) {
        int dir = lay_out(cap, &o, o.jn, k, behind[k % 3u]);
        uint32_t in4;

        ok = open_twice(dir, &v, &why) == 1 && v.recovered == 1 && v.end.why == PPC_REC_END_INTERRUPTED &&
             v.packets >= DOZEN * 2u;
        in4 = v.packets - DOZEN * 2u;
        ok = ok && (v.rec.salvaged_seg == (in4 ? 4u : 0u)) && v.rec.salvaged_packets == in4;
        most = in4 > most ? in4 : most;
        least = in4 < least ? in4 : least;
        if (!ok) {
            snprintf(where, sizeof(where), "the part cut at %zu, %zu zeros behind", k, behind[k % 3u]);
            bad("%u packets", (unsigned)v.packets);
            bad_at(where);
        }
        close(dir);
        wipe("torn/" ONE);
    }
    snprintf(what, sizeof(what),
             "a part file cut at each of its %u bytes, some with zeros behind: %u to %u whole packets kept, none made up", n,
             (unsigned)least, (unsigned)most);
    check(what, ok && least == 0 && most == DOZEN * 2u);
    /* the journal, at every byte after what is always on the card before
     * the last file is made */
    from = after_type(&o, PPC_RJ_SEG_OPEN);
    for (k = from, n = 0; k <= o.jn && ok; k++, n++) {
        int dir = lay_out(cap, &o, k, o.pn, behind[k % 3u]);

        ok = open_twice(dir, &v, &why) == 1 && v.recovered == 1 && v.packets == DOZEN * 4u && v.rec.salvaged_seg == 4 &&
             v.rec.salvaged_packets == DOZEN * 2u;
        if (!ok) {
            snprintf(where, sizeof(where), "the journal cut at %zu, %zu zeros behind", k, behind[k % 3u]);
            bad("%u packets", (unsigned)v.packets);
            bad_at(where);
        }
        close(dir);
        wipe("torn/" ONE);
    }
    snprintf(what, sizeof(what), "its journal cut at each of the %u bytes after the last file's opening: the same packets", n);
    check(what, ok && n > 50);
    free_bytes(&o);
    close(cap);
    wipe("torn");
}

/* Worse than a power cut should do: the journal lost everything after its
 * session, the files are there. Each is found by its name, its times from
 * the wall clock at START. */
static void journal_lost(void)
{
    struct bytes o;
    struct verdict v;
    const char *why = "";
    char what[200];
    char where[40];
    size_t end;
    size_t k;
    unsigned n = 0;
    int cap = captures("lost");
    int dir;
    int ok;

    ok = run_helper(cap, 9, NULL) == H_OK && (dir = open_one(cap)) >= 0; /* two files closed, none removed */
    if (ok) {
        take_bytes(dir, &o, 3);
        close(dir);
        ok = o.j && o.seg[1] && o.seg[2];
    }
    close(cap);
    if (!ok) {
        check("setup: a recording of two files", 0);
        return;
    }
    cap = captures("lost");
    capture_rec_test_quick(1, 1);
    end = after_type(&o, PPC_RJ_END);
    for (k = after_type(&o, PPC_RJ_SESSION); ok && k < end; k++, n++) {
        dir = lay_out(cap, &o, k, 0, 0);
        ok = open_twice(dir, &v, &why) == 1 && v.recovered == 1 && v.kept == 2 && v.packets == DOZEN * 3u;
        if (!ok) {
            snprintf(where, sizeof(where), "cut at %zu", k);
            bad("%u files, %u packets (%s)", (unsigned)v.kept, (unsigned)v.packets, why);
            bad_at(where);
        }
        close(dir);
        wipe("lost/" ONE);
    }
    snprintf(what, sizeof(what),
             "a journal cut at each of the %u bytes after its session, its files whole: each is found and recorded again", n);
    check(what, ok && n > 200);
    free_bytes(&o);
    close(cap);
    wipe("lost");
}

/* A finished journal with a wrong byte in it is damaged, not torn. */
static void damaged(void)
{
    struct bytes o;
    const char *why = "";
    size_t at;
    size_t n = 0;
    uint64_t pic;
    uint8_t *b;
    int cap = captures("damaged");
    int dir;
    int ok = run_helper(cap, STORY_STEPS, NULL) == H_OK && (dir = open_one(cap)) >= 0;

    if (!ok) {
        check("setup: a finished recording", 0);
        return;
    }
    take_bytes(dir, &o, 9);
    close(dir);
    close(cap);
    cap = captures("damaged");
    at = after_type(&o, PPC_RJ_SESSION);
    o.j[at + 12u] ^= 0x10u; /* in the record after the session's */
    dir = lay_out(cap, &o, o.jn, 0, 0);
    pic = picture(dir, NULL);
    b = capture_rec_load(dir, &n, &why);
    check("a wrong byte in the middle of a finished journal: what stands before it is returned, and nothing is cut",
          b && n == at && memcmp(b, o.j, n) == 0 && picture(dir, NULL) == pic);
    free(b);
    free_bytes(&o);
    close(dir);
    close(cap);
}

/* ---- recovery itself ---------------------------------------------------------------------------------------------- */

/* Opened by a process that ends at one of recovery's steps, or that is
 * confined as the helper is. */
static int load_in_child(int dir, const struct capture_rec_fault *f, int confined)
{
    int status = 0;
    pid_t pid;

    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        struct capture_priv p;
        const char *why = "";
        size_t n = 0;
        uint8_t *b;

        if (confined && (capture_drop(&p) != 0 || capture_confine(-1, 1, &p) != 0)) {
            _exit(50);
        }
        capture_rec_test_fault(f);
        b = capture_rec_load(dir, &n, &why);
        _exit(b ? 0 : 51);
    }
    if (pid < 0 || waitpid(pid, &status, 0) != pid) {
        return 0xff;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 0x80 | WTERMSIG(status);
}

/* A file of bytes, new; its descriptor for writing. */
static int cut_file(int dir, const char *name, const char *bytes)
{
    int fd = openat(dir, name, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);

    return fd >= 0 && write(fd, bytes, strlen(bytes)) == (ssize_t)strlen(bytes) ? fd : -1;
}

static int cut_refused(int dir, const char *name, int fd, uint64_t len)
{
    struct stat was;
    struct stat is;
    int rc;

    if (fd < 0 || fstat(fd, &was) != 0) {
        return 0;
    }
    errno = 0;
    rc = capture_rec_test_cut(dir, name, fd, len);
    return rc == -1 && errno != 0 && fstat(fd, &is) == 0 && is.st_size == was.st_size;
}

/* Rule 68: what may be made shorter, and nothing else. */
static void cut_confined(void)
{
    int cap = captures("cut");
    int dir;
    int other;
    int part;
    int journal;
    int named;
    int save;
    int moved;
    struct stat sb;
    char got[16] = "";

    mkdirat(cap, "recording-1", 0700);
    mkdirat(cap, "recording-2", 0700);
    dir = openat(cap, "recording-1", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    other = openat(cap, "recording-2", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    part = cut_file(dir, ".seg-000002.pcapng.part", "0123456789");
    journal = cut_file(dir, PPC_REC_JOURNAL_FILE, "0123456789");
    named = cut_file(dir, "seg-000001.pcapng", "0123456789");
    save = cut_file(cap, "capture-20261216-100000.pcapng", "0123456789");
    check("a part file and the journal of the recording are made shorter, and what is left is what was there",
          capture_rec_test_cut(dir, ".seg-000002.pcapng.part", part, 7) == 0 && fstat(part, &sb) == 0 && sb.st_size == 7 &&
              pread(part, got, 10, 0) == 7 && strcmp(got, "0123456") == 0 &&
              capture_rec_test_cut(dir, PPC_REC_JOURNAL_FILE, journal, 4) == 0 && fstat(journal, &sb) == 0 && sb.st_size == 4 &&
              capture_rec_test_cut(dir, PPC_REC_JOURNAL_FILE, journal, 4) == 0);
    check("never longer: nothing is filled in", cut_refused(dir, ".seg-000002.pcapng.part", part, 8) &&
                                                    cut_refused(dir, PPC_REC_JOURNAL_FILE, journal, 5));
    check("not a segment that has its name, not a saved capture, not a name that is no recording's",
          cut_refused(dir, "seg-000001.pcapng", named, 3) && cut_refused(cap, "capture-20261216-100000.pcapng", save, 3) &&
              cut_refused(dir, "notes.txt", part, 3) && cut_refused(dir, "../recording-2/journal.psj", journal, 3));
    check("not another file under a right name: the descriptor has to be the file that has the name there",
          cut_refused(dir, ".seg-000002.pcapng.part", save, 3) && cut_refused(dir, PPC_REC_JOURNAL_FILE, part, 3) &&
              cut_refused(other, PPC_REC_JOURNAL_FILE, journal, 3));
    moved = renameat(dir, PPC_REC_JOURNAL_FILE, dir, "elsewhere") == 0 && symlinkat("elsewhere", dir, PPC_REC_JOURNAL_FILE) == 0;
    check("not through a link", moved && cut_refused(dir, PPC_REC_JOURNAL_FILE, journal, 3));
    unlinkat(dir, PPC_REC_JOURNAL_FILE, 0);
    moved = linkat(cap, "capture-20261216-100000.pcapng", dir, PPC_REC_JOURNAL_FILE, 0) == 0;
    check("not a file that has a second name", moved && cut_refused(dir, PPC_REC_JOURNAL_FILE, save, 3));
    close(part);
    close(journal);
    close(named);
    close(save);
    close(other);
    close(dir);
    close(cap);
}

static void recovery_itself(void)
{
    struct bytes o;
    struct verdict v;
    const char *why = "";
    char what[200];
    char where[40];
    uint32_t k;
    int cap;
    int dir;
    int rc = -1;
    int ok = interrupted("again", &o);

    if (!ok) {
        check("setup: an interrupted recording", 0);
        return;
    }
    cap = captures("again");
    for (k = 1; k < 60 && ok && rc != 0; k++) {
        struct capture_rec_fault f = { NULL, k, 0, (uint8_t)(k & 1u), 0 };

        dir = lay_out(cap, &o, o.jn - 3u, o.pn - 5u, 0);
        rc = load_in_child(dir, &f, 0);
        ok = (rc == 0 || rc == CAPTURE_REC_TEST_DIED || bad("the child ended with %d", rc)) &&
             open_twice(dir, &v, &why) == 1 && (v.packets == DOZEN * 4u || bad("%u packets", (unsigned)v.packets));
        if (!ok) {
            snprintf(where, sizeof(where), "ended at step %u", (unsigned)k);
            bad_at(where);
        }
        close(dir);
        wipe("again/" ONE);
    }
    snprintf(what, sizeof(what), "recovery ended at each of its %u steps and run again: closed all the same, no packet lost or twice",
             (unsigned)(k > 2 ? k - 2u : 0));
    check(what, ok && rc == 0 && k > 7);

    dir = lay_out(cap, &o, o.jn - 3u, o.pn - 5u, 0);
    if (geteuid() == 0) {
        /* the writer left its files to the identity; so does this */
        char part[40];

        part_name(part, sizeof(part), 4);
        ok = fchown(dir, POS_CAPTURE_ID, POS_CAPTURE_ID) == 0 &&
             fchownat(dir, PPC_REC_JOURNAL_FILE, POS_CAPTURE_ID, POS_CAPTURE_ID, 0) == 0 &&
             fchownat(dir, part, POS_CAPTURE_ID, POS_CAPTURE_ID, 0) == 0 &&
             fchownat(dir, "seg-000003.pcapng", POS_CAPTURE_ID, POS_CAPTURE_ID, 0) == 0;
    }
    rc = load_in_child(dir, NULL, 1);
    snprintf(what, sizeof(what), "recovery runs in a helper that has dropped its privileges and confined itself (%d)", rc);
    check(what, rc == 0 && open_twice(dir, &v, &why) == 1 && v.recovered == 1 && v.rec.cut_bytes > 0 && v.rec.journal_cut > 0);
    close(dir);
    wipe("again/" ONE);

    /* a full card: what is there can be looked at, and is closed later */
    {
        struct capture_rec_fault full = { "jwrite", 1, ENOSPC, 1, 1 };
        size_t n = 0;
        size_t jn = 0;
        uint8_t *b;
        uint8_t *j;

        dir = lay_out(cap, &o, o.jn, o.pn, 0);
        capture_rec_test_fault(&full);
        b = capture_rec_load(dir, &n, &why);
        capture_rec_test_fault(NULL);
        j = slurp(dir, PPC_REC_JOURNAL_FILE, &jn);
        ok = b && j && jn == o.jn && n > jn && memcmp(b, j, jn) == 0 && memcmp(o.j, j, jn) == 0;
        free(b);
        free(j);
        check("on a full card an interrupted recording can be read, its journal is left whole, and it is closed the next time",
              ok && open_twice(dir, &v, &why) == 1 && v.packets == DOZEN * 4u);
        close(dir);
        wipe("again/" ONE);
    }
    free_bytes(&o);
    close(cap);
}

/* Files that are not there although the journal closed them: it says that
 * they are gone, once, and nothing claims them after that. */
static void files_missing(void)
{
    struct bytes o;
    struct verdict v;
    const char *why = "";
    uint8_t *j;
    size_t at = PPC_RJ_HEAD_LEN;
    struct ppc_rj_rec r;
    uint8_t again[PPC_RJ_REC_MAX];
    uint64_t pic;
    size_t n = 0;
    int cap;
    int dir;
    int k;
    int len = 0;
    int ok = interrupted("missing", &o);

    /* the third file was kept for a mark after it was closed */
    while (ok && (k = ppc_rj_get(o.j + at, o.jn - at, &r)) > 0) {
        at += (size_t)k;
        if (r.type == PPC_RJ_SEG_CLOSE && r.u.seg.n == 3) {
            r.u.seg.flags |= PPC_RJS_PROTECTED;
            len = ppc_rj_put(again, sizeof(again), &r);
        }
    }
    if (!ok || len <= 0) {
        check("setup: an interrupted recording with a file kept for a mark", 0);
        return;
    }
    j = realloc(o.j, o.jn + (size_t)len);
    memcpy(j + o.jn, again, (size_t)len);
    o.j = j;
    o.jn += (size_t)len;
    free(o.seg[3]);
    o.seg[3] = NULL;
    cap = captures("missing");
    dir = lay_out(cap, &o, o.jn, o.pn, 0);
    ok = open_twice(dir, &v, &why) == 1 &&
         ((v.rec.missing == 1 && v.gone == 3 && v.gone_marked == 1 && v.kept == 1 && v.packets == DOZEN * 2u &&
           v.end.written == DOZEN * 7u && v.end.removed == DOZEN * 5u) ||
          bad("%u missing, %u gone (%u kept for a mark), %u files; %llu written, %llu removed", (unsigned)v.rec.missing,
              (unsigned)v.gone, (unsigned)v.gone_marked, (unsigned)v.kept, (unsigned long long)v.end.written,
              (unsigned long long)v.end.removed));
    check("a closed file that is not there is said to be gone, as its close had it, and the end counts only what is there", ok);
    close(dir);
    wipe("missing/" ONE);

    /* the open one is not there either: nothing closed it, nothing says it is kept */
    free(o.part);
    o.part = NULL;
    dir = lay_out(cap, &o, o.jn, 0, 0);
    ok = open_twice(dir, &v, &why) == 1 &&
         ((v.rec.missing == 1 && v.rec.salvaged_seg == 0 && v.gone == 3 && v.kept == 0 && v.end.segments == 0 &&
           v.end.bytes_kept == 0 && v.end.written == DOZEN * 5u && v.end.removed == DOZEN * 5u) ||
          bad("%u missing, %u gone, %u files; %llu written, %llu removed", (unsigned)v.rec.missing, (unsigned)v.gone,
              (unsigned)v.kept, (unsigned long long)v.end.written, (unsigned long long)v.end.removed));
    check("with no file left at all, the end says so: none kept, every packet written was removed", ok);
    pic = picture(dir, NULL);
    j = capture_rec_load(dir, &n, &why);
    check("and a third opening still finds nothing to do", j && picture(dir, NULL) == pic);
    free(j);
    close(dir);
    free_bytes(&o);
    close(cap);
}

static int truncate_at(int dirfd, const char *name, off_t len)
{
    int fd = openat(dirfd, name, O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
    int rc = fd >= 0 && len >= 0 ? ftruncate(fd, len) : -1;

    if (fd >= 0) {
        close(fd);
    }
    return rc;
}

/* The writer ended between the journal's record of a close and the rename
 * (do_close): the journal says the file is kept, and it still has its part
 * name. Found by CI on 2026-12-17 and 2026-12-20 as `.seg-000060.pcapng.part
 * is there, and the journal does not say so` in killed_any_time. A whole part
 * is named on opening and nothing is lost; one that is not whole is removed
 * and said to be gone, as a file that is not there. */
static void closed_part(void)
{
    struct bytes o;
    struct verdict base;
    struct verdict v;
    const char *why = "";
    char seg[PPC_REC_SEG_NAME];
    char part[40];
    uint8_t *back;
    size_t bn = 0;
    int cap;
    int dir;
    int ok = interrupted("closedpart", &o);

    if (!ok || !o.seg[3] || o.sn[3] < 64) {
        check("setup: an interrupted recording with a third file closed", 0);
        free_bytes(&o);
        return;
    }
    cap = captures("closedpart");
    dir = lay_out(cap, &o, o.jn, o.pn, 0);
    ok = open_twice(dir, &base, &why) == 1 || bad("the recording as laid out: %s", why);
    close(dir);
    wipe("closedpart/" ONE);
    check("setup: the recording opens as laid out", ok);
    if (!ok) {
        free_bytes(&o);
        close(cap);
        return;
    }

    /* the third file with its part name, whole */
    ppc_rec_seg_name(3, seg, sizeof(seg));
    part_name(part, sizeof(part), 3);
    dir = lay_out(cap, &o, o.jn, o.pn, 0);
    ok = renameat(dir, seg, dir, part) == 0 || bad("renaming the third file: %s", strerror(errno));
    ok = ok && (open_twice(dir, &v, &why) == 1 || bad("cannot be opened: %s", why));
    back = ok ? slurp(dir, seg, &bn) : NULL;
    ok = ok && ((back && bn == o.sn[3] && memcmp(back, o.seg[3], bn) == 0 && !is_there(dir, part, NULL)) ||
                bad("the third file is %s", back ? "not as it was" : "not there under its name"));
    ok = ok && ((v.kept == base.kept && v.packets == base.packets && v.gone == base.gone && v.bytes == base.bytes &&
                 v.rec.missing == base.rec.missing) ||
                bad("%u files, %u packets, %u gone, %u missing; laid out whole: %u, %u, %u, %u", (unsigned)v.kept,
                    (unsigned)v.packets, (unsigned)v.gone, (unsigned)v.rec.missing, (unsigned)base.kept,
                    (unsigned)base.packets, (unsigned)base.gone, (unsigned)base.rec.missing));
    check("a closed file left with its part name is named on opening, every packet of it kept", ok);
    free(back);
    close(dir);
    wipe("closedpart/" ONE);

    /* the same, its last block never written: removed, and said to be gone */
    dir = lay_out(cap, &o, o.jn, o.pn, 0);
    ok = renameat(dir, seg, dir, part) == 0 && truncate_at(dir, part, (off_t)o.sn[3] - 7) == 0;
    ok = ok || bad("setup: %s", strerror(errno));
    ok = ok && (open_twice(dir, &v, &why) == 1 || bad("cannot be opened: %s", why));
    ok = ok && ((!is_there(dir, part, NULL) && !is_there(dir, seg, NULL)) || bad("the short part file is still there"));
    ok = ok && ((v.kept + 1u == base.kept && v.gone == base.gone + 1u && v.rec.missing == base.rec.missing + 1u) ||
                bad("%u files, %u gone, %u missing; laid out whole: %u, %u, %u", (unsigned)v.kept, (unsigned)v.gone,
                    (unsigned)v.rec.missing, (unsigned)base.kept, (unsigned)base.gone, (unsigned)base.rec.missing));
    check("one left short with its part name is removed on opening, and said to be gone as a missing file is", ok);
    close(dir);
    wipe("closedpart/" ONE);
    free_bytes(&o);
    close(cap);
}

/* ---- what is not the recorder's ------------------------------------------------------------------------------------- */

static int same_text(int dir, const char *name, const char *text)
{
    size_t n = 0;
    uint8_t *b = slurp(dir, name, &n);
    int ok = b && n == strlen(text) && memcmp(b, text, n) == 0;

    free(b);
    return ok;
}

static void not_ours(void)
{
    static const char saved[] = "capture-20261216-070000.pcapng";
    struct bytes o;
    const char *why = "";
    char part[40];
    uint64_t pic;
    uint64_t size = 0;
    size_t n = 0;
    uint8_t *b;
    int cap;
    int dir;
    int fd;
    int ok = interrupted("foreign", &o);

    if (!ok) {
        check("setup: a recording among others", 0);
        return;
    }
    cap = captures("foreign");
    part_name(part, sizeof(part), 4);

    /* the open file is another name of a saved capture: cutting it would
     * cut that */
    dir = lay_out(cap, &o, o.jn, o.pn, 0);
    spill(cap, saved, o.part, o.pn - 7u);
    unlinkat(dir, part, 0);
    ok = linkat(cap, saved, dir, part, 0) == 0;
    pic = picture(cap, ONE);
    b = capture_rec_load(dir, &n, &why);
    check("a part file that is a second name of a saved capture is not cut, named or removed",
          ok && b && picture(cap, ONE) == pic && is_there(dir, part, NULL) && !is_there(dir, "seg-000004.pcapng", NULL));
    free(b);
    close(dir);
    wipe("foreign/" ONE);

    dir = lay_out(cap, &o, o.jn, o.pn, 0);
    unlinkat(dir, part, 0);
    ok = symlinkat("../capture-20261216-070000.pcapng", dir, part) == 0;
    spill(dir, "notes.txt", "a person's", 10);
    spill(dir, "seg-000009.pcapng", "a person's too", 14); /* past a hole in the numbers */
    spill(dir, "seg-12.pcapng", "no name of ours", 15);
    mkdirat(dir, "seg-000008.pcapng", 0700);
    pic = picture(cap, ONE);
    b = capture_rec_load(dir, &n, &why);
    check("a part file that is a link is not followed; files and folders that are not the recorder's stay as they are",
          ok && b && picture(cap, ONE) == pic && same_text(dir, "notes.txt", "a person's") &&
              same_text(dir, "seg-000009.pcapng", "a person's too") && same_text(dir, "seg-12.pcapng", "no name of ours") &&
              is_there(dir, "seg-000008.pcapng", NULL) && is_there(dir, part, NULL));
    free(b);
    close(dir);

    /* folders */
    ok = symlinkat(ONE, cap, "recording-20261216-090000") == 0;
    check("a recording that is a link is refused: unsafe",
          ok && capture_rec_open_dir(cap, "recording-20261216-090000", &why) == -1 && strcmp(why, "unsafe") == 0);
    mkdirat(cap, "recording-20261216-100000", 0700);
    ok = fchmodat(cap, "recording-20261216-100000", 0755, 0) == 0;
    check("a folder others may read is refused: unsafe",
          ok && capture_rec_open_dir(cap, "recording-20261216-100000", &why) == -1 && strcmp(why, "unsafe") == 0);
    spill(cap, "recording-20261216-110000", "a file", 6);
    check("a file is refused: unsafe",
          capture_rec_open_dir(cap, "recording-20261216-110000", &why) == -1 && strcmp(why, "unsafe") == 0);
    if (geteuid() == 0) {
        mkdirat(cap, "recording-20261216-120000", 0700);
        ok = fchownat(cap, "recording-20261216-120000", 1234, 1234, 0) == 0;
        check("as root: a folder of someone else's is refused: notours",
              ok && capture_rec_open_dir(cap, "recording-20261216-120000", &why) == -1 && strcmp(why, "notours") == 0);
    } else {
        printf("skip a folder of someone else's: run as root (sudo, or wsl -u root)\n");
    }
    ok = capture_rec_open_dir(cap, "recording-20261216-130000", &why) == -1 && strcmp(why, "nofile") == 0;
    ok &= capture_rec_open_dir(cap, "../foreign/" ONE, &why) == -1 && strcmp(why, "nofile") == 0;
    ok &= capture_rec_open_dir(cap, "..", &why) == -1 && capture_rec_open_dir(cap, "", &why) == -1;
    check("a name that is none of a recording's, or of none there, opens nothing", ok);

    /* journals */
    dir = openat(cap, "recording-20261216-100000", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    ok = capture_rec_load(dir, &n, &why) == NULL && strcmp(why, "nofile") == 0;
    spill(dir, PPC_REC_JOURNAL_FILE, "", 0);
    ok &= capture_rec_load(dir, &n, &why) == NULL && strcmp(why, "badfile") == 0;
    spill(dir, PPC_REC_JOURNAL_FILE, "PSJRNL2\n\1\0\0\0\0\0\0\0", 16);
    ok &= capture_rec_load(dir, &n, &why) == NULL && strcmp(why, "badfile") == 0;
    spill(dir, PPC_REC_JOURNAL_FILE, o.j, PPC_RJ_HEAD_LEN);
    ok &= capture_rec_load(dir, &n, &why) == NULL && strcmp(why, "badfile") == 0;
    fd = openat(dir, PPC_REC_JOURNAL_FILE, O_WRONLY | O_CLOEXEC);
    ok &= ftruncate(fd, (off_t)PPC_REC_JOURNAL_MAX + 1) == 0;
    close(fd);
    ok &= capture_rec_load(dir, &n, &why) == NULL && strcmp(why, "toolarge") == 0;
    unlinkat(dir, PPC_REC_JOURNAL_FILE, 0);
    ok &= symlinkat("../" ONE "/" PPC_REC_JOURNAL_FILE, dir, PPC_REC_JOURNAL_FILE) == 0 &&
          capture_rec_load(dir, &n, &why) == NULL && strcmp(why, "badfile") == 0;
    check("no journal, an empty one, another version's, a head alone, one too large, a link: refused, each with its word", ok);
    close(dir);

    /* segments */
    wipe("foreign/" ONE);
    dir = lay_out(cap, &o, o.jn, o.pn, 0);
    ok = capture_rec_seg_fd(dir, 0, &size) == -1 && capture_rec_seg_fd(dir, 1000000u, &size) == -1 &&
         capture_rec_seg_fd(dir, 1, &size) == -1;
    fd = capture_rec_seg_fd(dir, 3, &size);
    ok &= fd >= 0 && size == o.sn[3] && (fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDONLY;
    close(fd);
    ok &= linkat(dir, "seg-000003.pcapng", dir, "seg-000005.pcapng", 0) == 0;
    ok &= capture_rec_seg_fd(dir, 5, &size) == -1 && capture_rec_seg_fd(dir, 3, &size) == -1;
    check("a segment is opened by its number, to be read, and only a plain file of one name", ok);
    close(dir);
    free_bytes(&o);
    close(cap);
}

int main(int argc, char **argv)
{
    static const struct {
        const char *name;
        void (*fn)(void);
    } parts[] = {
        { "life", normal_life },     { "letgo", lets_go },
        { "full", queue_full },      { "refused", start_refused },
        { "gone", helper_gone },     { "repeat", close_repeated },
        { "steps", ended_at_every_step },
        { "fails", every_step_fails }, { "said", failure_said },
        { "killed", killed_any_time }, { "torn", torn },
        { "lost", journal_lost },    { "damaged", damaged },
        { "recovery", recovery_itself }, { "missing", files_missing },
        { "closedpart", closed_part },
        { "foreign", not_ours },     { "cut", cut_confined },
        { "long", journal_long },    { "cadence", cadence },
    };
    const char *only = argc > 1 ? argv[1] : NULL;
    char cwd[256];
    unsigned i;

    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN); /* as the helper has it */
    snprintf(work, sizeof(work), "%s/out/capture-rec-%ld", getcwd(cwd, sizeof(cwd)) ? cwd : ".", (long)getpid());
    mkdir("out", 0755);
    if (mkdir(work, 0755) != 0) {
        perror(work);
        return 2;
    }
    for (i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        uint64_t t0 = now_ms();

        if (only && strcmp(only, parts[i].name) != 0) {
            continue;
        }
        capture_rec_test_fault(NULL);
        capture_rec_test_quick(0, 0);
        parts[i].fn();
        if (getenv("CAPTURE_REC_TEST_TIMES")) {
            printf("     (%s: %llu ms)\n", parts[i].name, (unsigned long long)(now_ms() - t0));
        }
    }
    remove_at(AT_FDCWD, work);
    printf("capture_rec_test: %d checks, %d failure(s)\n", checks, failures);
    return failures ? 1 : 0;
}
