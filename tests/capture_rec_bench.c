/*
 * What a recording's queue and writer take, and what they give the card
 * (docs/apps/packetshark/RECORDER.md §7, "What it writes"): the real writer
 * process on a folder under out/, fed as ppc_rec.c feeds it, with packets of
 * the size HEADERS keeps (tests/capture_rec_blocks.h).
 *
 *   - at 100, 1,000, 8,000 and 50,000 packets a second, on the clock: what
 *     was refused, how full the queue got, the writes and syncs, the bytes
 *     given to write() against the bytes of the recording, both processes'
 *     CPU time and the writer's wake-ups;
 *   - flat out: how much they take when nothing paces them, files closed and
 *     the oldest removed as it goes, the last sync included.
 *
 * Figures of the host it runs on: its disk, its page cache, its CPU. They
 * say nothing of a K230 or its card, and nothing of a card's life.
 *
 *   capture_rec_bench [seconds at each rate, 10]
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "../tools/capture/capture_rec.h"

#include "../tools/capture/capture_priv.h"
#include "capture_rec_blocks.h"

#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define KEEP 4u /* files kept, flat out */

static double now_s(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static double cpu_s(const struct rusage *r)
{
    return (double)r->ru_utime.tv_sec + (double)r->ru_utime.tv_usec / 1e6 + (double)r->ru_stime.tv_sec +
           (double)r->ru_stime.tv_usec / 1e6;
}

/* What the kernel counted of the writer's write() calls. A process that has
 * dropped its privileges is not dumpable, so only root may read it. */
static unsigned long long proc_wchar(pid_t pid)
{
    char path[64];
    char line[64];
    unsigned long long v = 0;
    FILE *f;

    snprintf(path, sizeof(path), "/proc/%ld/io", (long)pid);
    f = fopen(path, "re");
    while (f && fgets(line, sizeof(line), f)) {
        if (sscanf(line, "wchar: %llu", &v) == 1) {
            break;
        }
    }
    if (f) {
        fclose(f);
    }
    return v;
}

struct load {
    struct tape t;
    struct ppc_rec_sink to;
    uint64_t payload; /* bytes the sink took */
    uint32_t seq;
    uint32_t bucket;
};

/* The sink's own, counting what it took. */
static int l_open(void *c, uint32_t n)
{
    struct load *l = c;

    return l->to.open(l->to.ctx, n);
}

static int l_data(void *c, const uint8_t *p, uint32_t len)
{
    struct load *l = c;
    int rc = l->to.data(l->to.ctx, p, len);

    l->payload += rc == 0 ? len : 0;
    return rc;
}

static int l_close(void *c, uint32_t n, const uint8_t *p, uint32_t len)
{
    struct load *l = c;

    l->payload += len;
    return l->to.close(l->to.ctx, n, p, len);
}

static int l_drop(void *c, uint32_t n)
{
    struct load *l = c;

    return l->to.drop(l->to.ctx, n);
}

static int l_journal(void *c, const uint8_t *p, uint32_t len)
{
    struct load *l = c;

    l->payload += len;
    return l->to.journal(l->to.ctx, p, len);
}

/* One packet, and what the recorder does around it: a file closed when it
 * is full, the next opened, the oldest removed. 0, or -1 when refused. */
static int one(struct load *l, int roll)
{
    if (tape_packet(&l->t, l->seq + 1u) != 0) {
        return -1;
    }
    l->seq++;
    if (l->t.packets >= PPC_REC_SEG_PACKETS || l->t.bytes >= PPC_REC_SEG_BYTES - 4096u) {
        uint32_t n = l->t.n;

        tape_close(&l->t);
        if (roll && n > KEEP) {
            struct ppc_rj_rec r;

            memset(&r, 0, sizeof(r));
            r.type = PPC_RJ_SEG_GONE;
            r.u.seg.n = n - KEEP;
            tape_rec(&l->t, &r);
            l->t.k.drop(l->t.k.ctx, n - KEEP);
        }
        tape_open(&l->t, l->seq + 1u);
    }
    return 0;
}

static void wait_pipes(struct capture_rec *cr, int ms)
{
    struct pollfd p[2];
    int out;
    int want;

    p[0].fd = capture_rec_fd(cr, &out, &want);
    p[0].events = POLLIN;
    p[1].fd = want ? out : -1;
    p[1].events = POLLOUT;
    poll(p, 2, ms);
}

static void clear_out(const char *dir)
{
    char cmd[600];

    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0) {
        fprintf(stderr, "could not remove %s\n", dir);
    }
}

/* One recording: `rate` packets a second for `seconds`, or (0) as many as
 * are taken. */
static int run(const char *dir, uint32_t rate, double seconds)
{
    struct capture_rec *cr;
    struct capture_rec_counts c;
    struct ppc_rec_card card;
    struct rusage mine0;
    struct rusage mine1;
    struct rusage its;
    struct load l;
    const char *why = "";
    char name[PPC_REC_NAME];
    char text[128];
    uint32_t high;
    uint64_t refused;
    uint64_t lost = 0;
    unsigned long long wchar = 0;
    double t0;
    double t;
    double fed;
    int cap = capture_captures_dir(dir);
    int status = 0;
    pid_t pid;

    cr = capture_rec_start(cap, name, &why, text, sizeof(text));
    if (!cr) {
        printf("no writer: %s (%s)\n", why, text);
        return 1;
    }
    pid = capture_rec_test_pid(cr);
    memset(&l, 0, sizeof(l));
    capture_rec_sink(cr, &l.to);
    l.t.k.ctx = &l;
    l.t.k.open = l_open;
    l.t.k.data = l_data;
    l.t.k.close = l_close;
    l.t.k.drop = l_drop;
    l.t.k.journal = l_journal;
    tape_session(&l.t);
    tape_open(&l.t, 1);
    getrusage(RUSAGE_SELF, &mine0);
    t0 = now_s();
    while ((t = now_s() - t0) < seconds) {
        if (rate) {
            uint64_t due = (uint64_t)(t * rate);

            while (l.seq + lost < due) {
                lost += one(&l, 0) != 0;
            }
            while (l.bucket < (uint32_t)(t / 10.0)) {
                tape_bucket(&l.t, l.bucket++, rate * 10u, 0);
            }
            capture_rec_pump(cr);
            wait_pipes(cr, 10); /* a turn of the helper's loop */
        } else {
            unsigned k;

            for (k = 0; k < 256u && one(&l, 1) == 0; k++) {
            }
            capture_rec_pump(cr);
            if (k < 256u) {
                wait_pipes(cr, 5);
            }
        }
    }
    fed = now_s() - t0;
    tape_close(&l.t);
    tape_end(&l.t, PPC_REC_END_USER, 0);
    capture_rec_finish(cr);
    while (capture_rec_done(cr) == 0) {
        unsigned long long w = proc_wchar(pid);

        wchar = w > wchar ? w : wchar;
        wait_pipes(cr, 5);
        capture_rec_pump(cr);
    }
    t = now_s() - t0;
    getrusage(RUSAGE_SELF, &mine1);
    if (wait4(pid, &status, 0, &its) != pid) {
        memset(&its, 0, sizeof(its));
    }
    capture_rec_card(cr, &card);
    capture_rec_queue(cr, NULL, &high, &refused);
    capture_rec_test_counts(cr, &c);
    if (capture_rec_done(cr) != 1 || card.failed) {
        printf("the recording did not end well (%s)\n", ppc_rec_end_name(card.failed));
        status = 1;
    }
    if (rate) {
        printf("%8u | %9u | %7llu | %7.1f KiB | %7llu | %5llu | %9.0f | %6.3f | %8.2f | %8.2f | %7.1f\n", (unsigned)rate,
               (unsigned)l.seq, (unsigned long long)lost, (double)high / 1024.0, (unsigned long long)c.writes,
               (unsigned long long)c.syncs, (double)l.payload / fed, (double)c.bytes / (double)l.payload,
               100.0 * cpu_s(&its) / t, 100.0 * (cpu_s(&mine1) - cpu_s(&mine0)) / t, (double)its.ru_nvcsw / t);
    } else {
        printf("flat out: %u packets, %.1f MB in %.2f s, %.2f s with the last sync: %.0f packets a second, %.1f MB/s\n",
               (unsigned)l.seq, (double)l.payload / 1e6, fed, t, (double)l.seq / t, (double)l.payload / 1e6 / t);
        printf("          %llu writes, %llu syncs, %.3f bytes written for a byte of the recording, the queue at most %.0f%% full,\n"
               "          the writer %.0f%% of a CPU, at most %ld KiB of memory\n",
               (unsigned long long)c.writes, (unsigned long long)c.syncs, (double)c.bytes / (double)l.payload,
               100.0 * high / CAPTURE_REC_QUEUE, 100.0 * cpu_s(&its) / t, its.ru_maxrss);
    }
    if (wchar) {
        printf("          (/proc: the writer's write() calls took %llu bytes in all, what it tells the helper included)\n", wchar);
    }
    capture_rec_free(cr);
    close(cap);
    clear_out(dir);
    return status != 0;
}

int main(int argc, char **argv)
{
    static const uint32_t rates[] = { 100, 1000, 8000, 50000 };
    double seconds = argc > 1 ? atof(argv[1]) : 10.0;
    char cwd[256];
    char dir[400];
    unsigned i;
    int rc = 0;

    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);
    mkdir("out", 0755);
    snprintf(dir, sizeof(dir), "%s/out/capture-rec-bench-%ld", getcwd(cwd, sizeof(cwd)) ? cwd : ".", (long)getpid());
    printf("capture_rec_bench: figures of this host, never a K230's; %.0f s at each rate, packets of 42 to 94 stored bytes\n",
           seconds);
    printf("%8s | %9s | %7s | %11s | %7s | %5s | %9s | %6s | %8s | %8s | %7s\n", "pkt/s", "written", "refused",
           "queue most", "writes", "syncs", "B/s", "B/B", "writer %", "helper %", "wakes/s");
    for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        rc |= run(dir, rates[i], seconds);
    }
    rc |= run(dir, 0, seconds);
    return rc;
}
