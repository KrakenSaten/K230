/*
 * The shared effects client (core/audio_effects/fx_client.c) against the
 * actual effects service, on a host with ALSA's null device (make
 * fx-client-test), asking for Radar's cues: the lifetime a game relies on.
 *
 *   - nothing is started until a cue is asked for, and then one service is;
 *   - a cue held for the picture goes out when it is due, not before;
 *   - while another owner has the audio, a cue is dropped at once - no wait,
 *     no queue, and no process forked per cue to find out again;
 *   - quiet for a few seconds and the session is let go by itself, and the
 *     audio lock with it;
 *   - muted, covered or switched off, nothing is started and nothing kept;
 *   - a service killed with the route set has its recovery run;
 *   - closing leaves no child behind;
 *   - an id past the end of the bank is refused, not sent.
 *
 * The same checks tests/fleet_sound_test.c makes of Fleet's own client, which
 * this one was made from.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "fx_client.h"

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

static void pump(struct fx_client *s, int volume, int in_front, int ms)
{
    int i;

    for (i = 0; i < ms; i += 5) {
        struct timespec t = { 0, 5000000 };

        fx_client_poll(s, volume, in_front);
        nanosleep(&t, NULL);
    }
}

int main(int argc, char **argv)
{
    char dir[] = "/tmp/fx-client-XXXXXX";
    char cfg[200];
    char path[200];
    struct fx_client a;
    struct fx_client b;
    struct timespec t0;
    struct timespec t1;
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

    /* Asked for, started, sent, counted once. */
    fx_client_init(&a);
    pump(&a, 45, 1, 60);
    CHECK(a.pid < 0 && a.fd < 0);
    fx_client_play(&a, AUDIO_EFFECT_RADAR_START);
    CHECK(a.pid < 0 && a.queued == 1 && a.asked[AUDIO_EFFECT_RADAR_START] == 1);
    pump(&a, 45, 1, 400);
    CHECK(a.pid > 0 && a.ready && a.sent == 1 && a.queued == 0 && a.dropped == 0);
    CHECK(!strcmp(fx_client_status(&a, 45), "SOUND ON"));

    /* Held for the picture: not before it is due. */
    fx_client_play_after(&a, AUDIO_EFFECT_RADAR_HIT, 240);
    pump(&a, 45, 1, 120);
    CHECK(a.sent == 1 && a.queued == 1);
    pump(&a, 45, 1, 220);
    CHECK(a.sent == 2 && a.queued == 0);

    /* The audio is somebody else's: dropped at once, and not asked again. */
    fx_client_init(&b);
    fx_client_play(&b, AUDIO_EFFECT_RADAR_SELECT);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    fx_client_poll(&b, 45, 1);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    CHECK((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000 < 50);
    pump(&b, 45, 1, 400);
    CHECK(b.pid < 0 && b.fd < 0 && b.sent == 0 && b.queued == 0);
    CHECK(!strcmp(fx_client_status(&b, 45), "AUDIO IN USE"));
    fx_client_play(&b, AUDIO_EFFECT_RADAR_SELECT);
    pump(&b, 45, 1, 100);
    CHECK(b.pid < 0 && b.queued == 0 && b.sent == 0);
    CHECK(a.pid > 0);

    /* Quiet: the session, and the lock, are let go without being told to. */
    pump(&a, 45, 1, 3300);
    CHECK(a.pid < 0 && a.fd < 0 && !a.ready);
    b.retry_after = 0;
    fx_client_play(&b, AUDIO_EFFECT_RADAR_LOCK);
    pump(&b, 45, 1, 400);
    CHECK(b.ready && b.sent == 1);
    fx_client_destroy(&b);
    CHECK(b.pid < 0 && b.fd < 0);

    /* Muted, covered, switched off: nothing started, nothing kept. */
    fx_client_play(&a, AUDIO_EFFECT_RADAR_SELECT);
    pump(&a, 0, 1, 100);
    CHECK(a.pid < 0 && a.queued == 0);
    CHECK(!strcmp(fx_client_status(&a, 0), "SYSTEM MUTED"));
    fx_client_play(&a, AUDIO_EFFECT_RADAR_SELECT);
    pump(&a, 45, 0, 100);
    CHECK(a.pid < 0 && a.queued == 0);
    fx_client_set_enabled(&a, 0);
    fx_client_play(&a, AUDIO_EFFECT_RADAR_SELECT);
    pump(&a, 45, 1, 100);
    CHECK(a.pid < 0 && a.queued == 0 && a.asked[AUDIO_EFFECT_RADAR_SELECT] == 3 && a.sent == 2);
    CHECK(!strcmp(fx_client_status(&a, 45), "SOUND OFF"));
    fx_client_set_enabled(&a, 1);

    /* Switched off mid-session: the session goes with the switch. */
    fx_client_play(&a, AUDIO_EFFECT_RADAR_LEVEL);
    pump(&a, 45, 1, 400);
    CHECK(a.pid > 0 && a.sent == 3);
    fx_client_set_enabled(&a, 0);
    pump(&a, 45, 1, 400);
    CHECK(a.pid < 0 && a.fd < 0);
    fx_client_set_enabled(&a, 1);

    /* Killed with the route set: recovery runs, and sound comes back. */
    fx_client_play(&a, AUDIO_EFFECT_RADAR_CRITICAL);
    pump(&a, 45, 1, 400);
    CHECK(a.pid > 0 && a.ready);
    CHECK(!kill(a.pid, SIGKILL));
    pump(&a, 45, 1, 400);
    CHECK(a.pid < 0 && a.recovery < 0);
    a.retry_after = 0;
    fx_client_play(&a, AUDIO_EFFECT_RADAR_RECORD);
    pump(&a, 45, 1, 400);
    CHECK(a.ready && a.pid > 0);

    /* Past the end of the bank: not asked, not queued, not sent. */
    {
        unsigned sent = a.sent;

        fx_client_play(&a, AUDIO_EFFECT_KINDS);
        fx_client_play(&a, 250);
        pump(&a, 45, 1, 60);
        CHECK(a.queued == 0 && a.sent == sent);
    }

    fx_client_destroy(&a);
    CHECK(a.pid < 0 && a.recovery < 0 && a.fd < 0);
    errno = 0;
    CHECK(waitpid(-1, NULL, WNOHANG) == -1 && errno == ECHILD);
    snprintf(path, sizeof(path), "%s/audio.lock", dir);
    unlink(path);
    snprintf(path, sizeof(path), "%s/audio.recovery", dir);
    unlink(path);
    unlink(cfg);
    rmdir(dir);
    printf("fx_client_test: %u checks passed; real service, ALSA null, no device\n", checks);
    return 0;
}
