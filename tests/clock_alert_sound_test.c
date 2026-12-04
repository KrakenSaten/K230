/*
 * The sound of a Clock alert (apps/clock/clock_alert_sound.c) against the
 * actual effects service, on a host with ALSA's null device
 * (make clock-sound-test): the lifecycle an alarm relies on.
 *
 *   - nothing is started, held or locked until an alert rings;
 *   - a ringing alert starts one service and keeps handing it notes, turn
 *     after turn, for as long as it rings - and only says it is sounding once
 *     the service has answered;
 *   - Stop ends it promptly: the service is gone and the audio lock is free;
 *   - ringing twice is ringing once, and stopping twice is stopping once;
 *   - muted, nothing is started; muted while ringing, the session goes; and
 *     the volume turned while ringing opens a new session at the new volume;
 *   - while another owner has the audio the alert is silent, says so, takes
 *     nothing - and is heard soon after the audio comes free;
 *   - a service killed mid-ring is replaced and the ring goes on;
 *   - with no service on the build it says so and holds nothing;
 *   - a preview is one turn and lets go by itself; an alert replaces it;
 *   - after many alerts no process, descriptor or lock is left.
 *
 * Nothing here listens: the null device makes no sound. What a speaker does
 * with these notes is a hardware check (docs/apps/POCKETCLOCK.md).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "clock_alert_sound.h"
#include "clock_chime.h"
#include "audio_effects/fx_client.h"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static unsigned checks;

#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); abort(); } } while (0)

static int64_t now_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* The shell's side: poll every 20 ms for a while at a volume. */
static void pump(int volume, int ms)
{
    int64_t end = now_ms() + ms;

    while (now_ms() < end) {
        struct timespec t = { 0, 20000000 };

        clock_alert_sound_poll(now_ms(), volume);
        nanosleep(&t, NULL);
    }
}

static int open_fds(void)
{
    DIR *d = opendir("/proc/self/fd");
    int n = 0;

    if (!d) {
        return -1;
    }
    while (readdir(d)) {
        n++;
    }
    closedir(d);
    return n;
}

static int no_children(void)
{
    errno = 0;
    return waitpid(-1, NULL, WNOHANG) == -1 && errno == ECHILD;
}

int main(int argc, char **argv)
{
    char dir[] = "/tmp/clock-sound-XXXXXX";
    char cfg[200];
    char path[200];
    struct fx_client other;
    unsigned sent;
    int fds;
    int pid;
    int i;
    FILE *f;

    CHECK(argc == 2);
    setenv("DOORS_AUDIO_EFFECTS_HELPER", argv[1], 1);
    CHECK(mkdtemp(dir));
    setenv("POCKETOS_RUNTIME_DIR", dir, 1);
    setenv("POCKETOS_AUDIO_BOARD", "generic", 1);
    setenv("POCKETOS_AUDIO_PCM", "null", 1);
    snprintf(cfg, sizeof(cfg), "%s/alsa.conf", dir);
    f = fopen(cfg, "w");
    CHECK(f);
    fputs("pcm.null { type null }\n", f);
    fclose(f);
    setenv("ALSA_CONFIG_PATH", cfg, 1);
    fds = open_fds();

    /* Nothing rings: nothing is held, and there is nothing to poll for. */
    CHECK(!clock_alert_sound_busy());
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_IDLE);
    CHECK(clock_alert_sound_outlook(45) == CLOCK_SOUND_IDLE);
    CHECK(clock_alert_sound_outlook(0) == CLOCK_SOUND_MUTED);
    clock_alert_sound_poll(now_ms(), 45);
    clock_alert_sound_end();
    CHECK(clock_alert_sound_pid() < 0 && no_children());

    /* An alarm rings: one service, and it is only called sounding once the
     * service has said so. */
    clock_alert_sound_begin(CLOCK_ALERT_ALARM, 0, now_ms());
    CHECK(clock_alert_sound_busy());
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_STARTING);
    pump(45, 600);
    CHECK(clock_alert_sound_pid() > 0);
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_PLAYING);
    pid = clock_alert_sound_pid();

    /* It keeps ringing: turn after turn of notes, on the one session. Chime
     * is two notes every two seconds. */
    sent = clock_alert_sound_sent();
    pump(45, 4200);
    CHECK(clock_alert_sound_sent() >= sent + 4);
    CHECK(clock_alert_sound_pid() == pid);
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_PLAYING);

    /* Ringing twice is ringing once. */
    clock_alert_sound_begin(CLOCK_ALERT_TIMER, 2, now_ms());
    pump(45, 100);
    CHECK(clock_alert_sound_pid() == pid);

    /* Stop: prompt. Within half a second the service is gone, and with it
     * the lock - another owner can open the audio at once. */
    clock_alert_sound_end();
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_IDLE);
    pump(45, 500);
    CHECK(clock_alert_sound_pid() < 0);
    CHECK(!clock_alert_sound_busy());
    CHECK(no_children());
    sent = clock_alert_sound_sent();
    pump(45, 2500);
    CHECK(clock_alert_sound_sent() == sent); /* and nothing plays on */
    fx_client_init(&other);
    fx_client_play(&other, AUDIO_EFFECT_RADAR_SELECT);
    for (i = 0; i < 80; i++) {
        struct timespec t = { 0, 5000000 };

        fx_client_poll(&other, 45, 1);
        nanosleep(&t, NULL);
    }
    CHECK(other.ready && other.sent == 1);
    /* Stopping twice is stopping once. */
    clock_alert_sound_end();

    /* The audio is somebody else's - `other` holds it now. The alert is
     * silent, says so, and does not take it. */
    clock_alert_sound_begin(CLOCK_ALERT_ALARM, 1, now_ms());
    for (i = 0; i < 60; i++) {
        struct timespec t = { 0, 20000000 };

        clock_alert_sound_poll(now_ms(), 45);
        fx_client_play(&other, AUDIO_EFFECT_RADAR_SELECT); /* keeps its session in use */
        fx_client_poll(&other, 45, 1);
        nanosleep(&t, NULL);
    }
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_BUSY);
    CHECK(clock_alert_sound_busy());         /* still ringing, on the screen */
    CHECK(other.pid > 0 && other.ready);     /* and the other owner undisturbed */
    sent = clock_alert_sound_sent();
    /* The audio comes free: heard within a few seconds, without being told. */
    fx_client_destroy(&other);
    pump(45, 3500);
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_PLAYING);
    CHECK(clock_alert_sound_sent() > sent);

    /* Muted while it rings: the session goes; unmuted, it comes back. */
    pump(0, 500);
    CHECK(clock_alert_sound_pid() < 0);
    CHECK(clock_alert_sound_state(0) == CLOCK_SOUND_MUTED);
    CHECK(clock_alert_sound_busy());
    sent = clock_alert_sound_sent();
    pump(0, 1500);
    CHECK(clock_alert_sound_sent() == sent && clock_alert_sound_pid() < 0);
    pump(45, 3000);
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_PLAYING);

    /* The volume turned while it rings: a new session, at the new volume. */
    pid = clock_alert_sound_pid();
    pump(70, 3000);
    CHECK(clock_alert_sound_pid() > 0 && clock_alert_sound_pid() != pid);
    CHECK(clock_alert_sound_state(70) == CLOCK_SOUND_PLAYING);

    /* The service killed mid-ring: replaced, and the ring goes on. */
    pid = clock_alert_sound_pid();
    CHECK(!kill(pid, SIGKILL));
    pump(70, 4500);
    CHECK(clock_alert_sound_pid() > 0 && clock_alert_sound_pid() != pid);
    CHECK(clock_alert_sound_state(70) == CLOCK_SOUND_PLAYING);
    clock_alert_sound_end();
    pump(70, 500);
    CHECK(!clock_alert_sound_busy() && no_children());

    /* Muted before it rings: nothing is started at all. */
    clock_alert_sound_begin(CLOCK_ALERT_TIMER, 0, now_ms());
    pump(0, 600);
    CHECK(clock_alert_sound_pid() < 0 && clock_alert_sound_state(0) == CLOCK_SOUND_MUTED);
    clock_alert_sound_end();
    pump(0, 100);
    CHECK(!clock_alert_sound_busy());

    /* A preview: one turn, then it lets go by itself. */
    clock_alert_sound_preview(2, now_ms());
    pump(45, 800);
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_PLAYING);
    sent = clock_alert_sound_sent();
    pump(45, 6000);
    CHECK(clock_alert_sound_pid() < 0 && !clock_alert_sound_busy());
    CHECK(clock_alert_sound_sent() - sent <= (unsigned)clock_chime_alarm(2)->notes);
    /* An alert that begins replaces a preview; a preview does nothing to an
     * alert. */
    clock_alert_sound_preview(3, now_ms());
    pump(45, 300);
    clock_alert_sound_begin(CLOCK_ALERT_ALARM, 0, now_ms());
    pump(45, 800);
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_PLAYING);
    clock_alert_sound_preview(1, now_ms());
    pump(45, 4500);
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_PLAYING); /* still the alert, past a preview's turn */
    clock_alert_sound_end();
    pump(45, 500);
    CHECK(!clock_alert_sound_busy() && no_children());

    /* Again and again: nothing accumulates. */
    for (i = 0; i < 6; i++) {
        clock_alert_sound_begin(i % 2 ? CLOCK_ALERT_TIMER : CLOCK_ALERT_ALARM, (unsigned)i, now_ms());
        pump(45, 500);
        CHECK(clock_alert_sound_pid() > 0);
        clock_alert_sound_end();
        pump(45, 450);
        CHECK(clock_alert_sound_pid() < 0);
    }
    CHECK(no_children());
    CHECK(open_fds() == fds);
    snprintf(path, sizeof(path), "%s/audio.lock", dir);
    {
        /* Nobody holds the lock: a fresh client opens the audio at once. */
        fx_client_init(&other);
        fx_client_play(&other, AUDIO_EFFECT_RADAR_SELECT);
        for (i = 0; i < 80; i++) {
            struct timespec t = { 0, 5000000 };

            fx_client_poll(&other, 45, 1);
            nanosleep(&t, NULL);
        }
        CHECK(other.ready);
        fx_client_destroy(&other);
    }

    /* No service on this build: said, and nothing held. */
    clock_alert_sound_shutdown();
    setenv("DOORS_AUDIO_EFFECTS_HELPER", "/nonexistent/pos-audio-effects", 1);
    CHECK(clock_alert_sound_outlook(45) == CLOCK_SOUND_UNAVAILABLE);
    clock_alert_sound_begin(CLOCK_ALERT_ALARM, 0, now_ms());
    pump(45, 600);
    CHECK(clock_alert_sound_state(45) == CLOCK_SOUND_UNAVAILABLE);
    CHECK(clock_alert_sound_pid() < 0);
    CHECK(clock_alert_sound_busy()); /* the alert is still an alert */
    clock_alert_sound_end();
    pump(45, 100);
    CHECK(!clock_alert_sound_busy());

    /* The words. */
    CHECK(!strcmp(clock_alert_sound_text(CLOCK_SOUND_PLAYING), "Sounding"));
    CHECK(strstr(clock_alert_sound_text(CLOCK_SOUND_MUTED), "no sound"));
    CHECK(strstr(clock_alert_sound_text(CLOCK_SOUND_BUSY), "no sound"));
    CHECK(strstr(clock_alert_sound_text(CLOCK_SOUND_UNAVAILABLE), "screen only"));
    CHECK(!strcmp(clock_alert_sound_text(CLOCK_SOUND_IDLE), ""));

    clock_alert_sound_shutdown();
    CHECK(no_children());
    CHECK(open_fds() == fds);
    unlink(path);
    snprintf(path, sizeof(path), "%s/audio.recovery", dir);
    unlink(path);
    unlink(cfg);
    rmdir(dir);
    printf("clock_alert_sound_test: %u checks passed; real service, ALSA null, no device\n", checks);
    return 0;
}
