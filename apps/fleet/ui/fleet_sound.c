/*
 * Fleet's sound effects. See fleet_sound.h.
 *
 * The client side of ADR-014, as RotorTerror's is (apps/rotorterror/
 * rotor_audio.c): a SOCK_SEQPACKET pair to pos-audio-effects, eight bytes a
 * cue, everything non-blocking. What differs is the lifetime - started for a
 * cue and released when the board falls quiet - and that a cue may be held a
 * few hundred milliseconds so it lands with the picture.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "fleet_sound.h"

#include "audio_effects/effects.h"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

_Static_assert(AUDIO_EFFECT_FLEET_KEY + FLEET_CUE_COUNT <= AUDIO_EFFECT_KINDS,
               "the bank holds every Fleet cue");
_Static_assert(FLEET_CUE_COUNT == AUDIO_EFFECT_FLEET_COUNT, "client and bank agree");
_Static_assert(AUDIO_EFFECT_FLEET_KEY + FLEET_CUE_LOST == AUDIO_EFFECT_FLEET_LOST,
               "stable effects wire IDs");

#define HELPER_DEFAULT "/usr/bin/pos-audio-effects"
/* How long the service may take to say READY before the start is given up. */
#define START_TIMEOUT_MS 1500
/* A cue older than this was for a picture that has gone: it is dropped. */
#define CUE_STALE_MS 700
/* Quiet for this long and the session - and with it the audio lock - is let
 * go. Longer than an exchange of fire, shorter than thinking about a move. */
#define IDLE_RELEASE_MS 2500
/* After a start that failed: the audio is somebody else's, or there is no
 * service. Fleet does not fork one process per cue to find that out again. */
#define RETRY_BUSY_MS 8000
#define RETRY_ABSENT_MS 60000

static uint64_t now_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

static const char *helper(void)
{
    const char *path = getenv("DOORS_AUDIO_EFFECTS_HELPER");

    return path && *path ? path : HELPER_DEFAULT;
}

static pid_t spawn(int fd, const char *arg)
{
    const char *path = helper();
    pid_t parent = getpid();
    pid_t pid = fork();
    long max;
    int null;
    int i;

    if (pid) {
        return pid;
    }
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent) {
        _exit(127);
    }
    if (fd >= 0) {
        dup2(fd, STDIN_FILENO);
        dup2(fd, STDOUT_FILENO);
    } else {
        null = open("/dev/null", O_RDWR);
        if (null >= 0) {
            dup2(null, STDIN_FILENO);
            dup2(null, STDOUT_FILENO);
        }
    }
    null = open("/dev/null", O_WRONLY);
    if (null >= 0) {
        dup2(null, STDERR_FILENO);
    }
    max = sysconf(_SC_OPEN_MAX);
    if (max < 0 || max > 65536) {
        max = 65536;
    }
    for (i = 3; i < max; i++) {
        close(i);
    }
    execl(path, path, arg, (char *)NULL);
    _exit(127);
}

void fleet_sound_init(struct fleet_sound *s)
{
    memset(s, 0, sizeof(*s));
    s->pid = -1;
    s->recovery = -1;
    s->fd = -1;
    s->enabled = 1;
    s->status = "SOUND ON";
}

static void stop_session(struct fleet_sound *s)
{
    if (s->fd >= 0) {
        close(s->fd);
        s->fd = -1;
    }
    s->ready = 0;
    if (s->pid > 0 && !s->stopping) {
        kill(s->pid, SIGTERM);
        s->stopping = 1;
        s->deadline = now_ms() + 300;
    }
}

void fleet_sound_release(struct fleet_sound *s)
{
    if (!s) {
        return;
    }
    s->queued = 0;
    stop_session(s);
}

void fleet_sound_set_enabled(struct fleet_sound *s, int on)
{
    if (!s) {
        return;
    }
    s->enabled = on != 0;
    if (!s->enabled) {
        fleet_sound_release(s);
    } else {
        s->retry_after = 0;
    }
}

void fleet_sound_play_after(struct fleet_sound *s, enum fleet_cue cue, unsigned delay_ms)
{
    uint64_t now;

    if (!s || (unsigned)cue >= FLEET_CUE_COUNT) {
        return;
    }
    s->asked[cue]++;
    if (!s->enabled) {
        return;
    }
    now = now_ms();
    if (s->queued >= FLEET_SOUND_QUEUE) {
        /* Full: the oldest gives way. Six cues behind is not a sound track. */
        memmove(&s->queue[0], &s->queue[1], sizeof(s->queue[0]) * (FLEET_SOUND_QUEUE - 1));
        s->queued = FLEET_SOUND_QUEUE - 1;
        s->dropped++;
    }
    s->queue[s->queued].cue = (uint8_t)cue;
    s->queue[s->queued].due = now + delay_ms;
    s->queued++;
    s->last_use = now;
}

void fleet_sound_play(struct fleet_sound *s, enum fleet_cue cue)
{
    fleet_sound_play_after(s, cue, 0);
}

static void start_session(struct fleet_sound *s, int volume)
{
    char arg[8];
    int sv[2];

    if (access(helper(), X_OK) != 0) {
        /* A build without the service (the simulator): say so once in a
         * while, not once a cue. */
        s->status = "NO SOUND HERE";
        s->retry_after = now_ms() + RETRY_ABSENT_MS;
        s->queued = 0;
        return;
    }
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv)) {
        s->retry_after = now_ms() + RETRY_BUSY_MS;
        s->queued = 0;
        return;
    }
    if (volume > 100) {
        volume = 100;
    }
    snprintf(arg, sizeof(arg), "%d", volume);
    s->stopping = 0;
    s->ready = 0;
    s->pid = spawn(sv[1], arg);
    close(sv[1]);
    if (s->pid < 0) {
        close(sv[0]);
        s->retry_after = now_ms() + RETRY_BUSY_MS;
        s->queued = 0;
        return;
    }
    s->fd = sv[0];
    fcntl(s->fd, F_SETFL, O_NONBLOCK);
    s->started = now_ms();
}

static void read_status(struct fleet_sound *s)
{
    char text[80];
    ssize_t n;

    if (s->fd < 0) {
        return;
    }
    n = recv(s->fd, text, sizeof(text) - 1, MSG_DONTWAIT);
    if (n <= 0) {
        return;
    }
    text[n] = '\0';
    if (strstr(text, "READY")) {
        s->ready = 1;
        s->status = "SOUND ON";
    } else if (strstr(text, "MUTED")) {
        s->status = "SYSTEM MUTED";
    } else if (strstr(text, "UNAVAILABLE -2")) {
        s->status = "AUDIO IN USE";
    } else {
        s->status = "NO SOUND HERE";
    }
}

/* Send what is due. A cue that waited too long is dropped rather than played
 * late; the service drops a stale stamp too, so each goes out freshly dated. */
static void send_due(struct fleet_sound *s, uint64_t now)
{
    unsigned char commands[FLEET_SOUND_QUEUE * 8];
    size_t count = 0;
    uint32_t stamp = (uint32_t)now;
    int kept = 0;
    int i;

    for (i = 0; i < s->queued; i++) {
        if (now < s->queue[i].due) {
            s->queue[kept++] = s->queue[i];
            continue;
        }
        if (now - s->queue[i].due > CUE_STALE_MS) {
            s->dropped++;
            continue;
        }
        commands[count++] = (unsigned char)(AUDIO_EFFECT_FLEET_KEY + s->queue[i].cue);
        commands[count++] = 0;
        commands[count++] = 0;
        commands[count++] = 0;
        commands[count++] = (unsigned char)(stamp);
        commands[count++] = (unsigned char)(stamp >> 8);
        commands[count++] = (unsigned char)(stamp >> 16);
        commands[count++] = (unsigned char)(stamp >> 24);
    }
    s->queued = kept;
    if (count) {
        /* Address-free local IPC: the connected child is the sole peer. */
        struct iovec io = { commands, count };
        struct msghdr message = { .msg_iov = &io, .msg_iovlen = 1 };

        if (sendmsg(s->fd, &message, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)count) {
            s->sent += (unsigned)(count / 8);
        } else {
            s->dropped += (unsigned)(count / 8);
        }
        s->last_use = now;
    }
}

void fleet_sound_poll(struct fleet_sound *s, int volume, int in_front)
{
    uint64_t now;

    if (!s) {
        return;
    }
    now = now_ms();
    if (s->recovery > 0 && waitpid(s->recovery, NULL, WNOHANG) == s->recovery) {
        s->recovery = -1;
    }
    read_status(s);
    if (s->pid > 0) {
        int status = 0;
        pid_t done = waitpid(s->pid, &status, WNOHANG);

        if (done == s->pid) {
            /* A refusal can exit between recv and waitpid: read its last
             * word before closing, so busy is not lost in the race. */
            read_status(s);
            if (s->fd >= 0) {
                close(s->fd);
            }
            s->fd = -1;
            s->pid = -1;
            s->ready = 0;
            if (!s->stopping) {
                /* It went by itself: in use, or not there. Not asked again
                 * for a while, and what was waiting is not worth keeping. */
                s->queued = 0;
                s->retry_after = now + RETRY_BUSY_MS;
            }
            s->stopping = 0;
            if (WIFSIGNALED(status)) {
                /* Killed with the route set: have it put back (ADR-014). */
                s->recovery = spawn(-1, "recover");
            }
        } else if (s->stopping && now > s->deadline) {
            kill(s->pid, SIGKILL);
        } else if (!s->stopping && !s->ready && now - s->started > START_TIMEOUT_MS) {
            stop_session(s);
            s->queued = 0;
            s->retry_after = now + RETRY_BUSY_MS;
        }
    }
    if (!s->enabled || volume <= 0 || !in_front) {
        /* Nothing is to sound: nothing is kept for when it may again. */
        if (s->queued || (s->pid > 0 && !s->stopping)) {
            fleet_sound_release(s);
        }
        return;
    }
    if (s->queued && s->pid <= 0 && s->recovery <= 0 && now >= s->retry_after) {
        start_session(s, volume);
    } else if (s->queued && s->pid <= 0 && now < s->retry_after) {
        s->queued = 0;
    }
    if (s->ready && s->fd >= 0 && s->queued) {
        send_due(s, now);
    }
    if (s->pid > 0 && !s->stopping && !s->queued && now - s->last_use > IDLE_RELEASE_MS) {
        stop_session(s);
    }
}

void fleet_sound_destroy(struct fleet_sound *s)
{
    uint64_t end;

    if (!s) {
        return;
    }
    fleet_sound_release(s);
    end = now_ms() + 700;
    while ((s->pid > 0 || s->recovery > 0) && now_ms() < end) {
        struct timespec t = { 0, 2000000 };

        fleet_sound_poll(s, 0, 0);
        nanosleep(&t, NULL);
    }
    if (s->pid > 0) {
        kill(s->pid, SIGKILL);
        waitpid(s->pid, NULL, 0);
        s->pid = -1;
    }
    if (s->recovery > 0) {
        kill(s->recovery, SIGKILL);
        waitpid(s->recovery, NULL, 0);
        s->recovery = -1;
    }
}

const char *fleet_sound_status(const struct fleet_sound *s, int volume)
{
    if (!s || !s->enabled) {
        return "SOUND OFF";
    }
    if (volume <= 0) {
        return "SYSTEM MUTED";
    }
    return s->status ? s->status : "SOUND ON";
}
