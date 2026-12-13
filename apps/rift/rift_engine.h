/*
 * Which mesh engine RIFT runs on: MeshCore (meshcored) or UMSHNO (umshnod),
 * as sysd says (mesh_engine.status, docs/api/system.md "Mesh engine",
 * ADR-020), and the one request that changes it (mesh_engine.switch).
 *
 * RIFT reads one service at a time. This client says which: the engine
 * sysd reports, or MeshCore while sysd has not said (an older sysd, the
 * host tests, a unit with no sysd running) - exactly what RIFT read before
 * there was a choice.
 *
 * Asynchronous, as rift_ipc is: a request is written and its reply matched
 * by id when it turns up, the socket is read non-blocking from the session's
 * timer, and the only wait is the bounded connect. The status is asked every
 * RIFT_ENGINE_PERIOD_MS, and every RIFT_ENGINE_FAST_MS while a switch runs,
 * so its progress and its outcome reach the screen within a moment. No
 * LVGL; tests/rift_engine_test.c holds it to a scripted sysd.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef RIFT_ENGINE_H
#define RIFT_ENGINE_H

#include "pocketipc/pocketipc.h"

#include <stdint.h>

#define RIFT_ENGINE_SERVICE "sysd"
#define RIFT_ENGINE_PERIOD_MS 5000
#define RIFT_ENGINE_FAST_MS 500
#define RIFT_ENGINE_CONNECT_MS 120
#define RIFT_ENGINE_BACKOFF_MAX_MS 10000

#define RIFT_ENGINE_MESHCORE "meshcore"
#define RIFT_ENGINE_UMSHNO "umshno"

enum rift_engine_job {
    RIFT_ENGINE_JOB_IDLE = 0,
    RIFT_ENGINE_JOB_ASKED,   /* mesh_engine.switch written, not answered */
    RIFT_ENGINE_JOB_RUNNING, /* sysd is switching */
    RIFT_ENGINE_JOB_DONE,
    RIFT_ENGINE_JOB_FAILED,  /* sysd refused, or the switch failed */
};

struct rift_engine {
    /* What sysd said, and whether it has. */
    int have_status;
    char engine[16];  /* "meshcore" or "umshno" */
    char service[32]; /* the service RIFT reads: "meshcored" or "umshnod" */
    int available_meshcore;
    int available_umshno;
    int meshcore_enabled;

    /* The switch this RIFT asked for, and what became of it. */
    enum rift_engine_job job;
    char job_to[16];
    char error[400];
    int restored; /* with FAILED: the previous engine is back */

    int fd;
    struct pocketipc_reader reader;
    int next_id;
    int status_id; /* the mesh_engine.status in flight, 0 when none */
    int switch_id; /* the mesh_engine.switch in flight, 0 when none */
    int64_t next_status_ms;
    int64_t next_attempt_ms;
    int backoff_ms;
    /* Bumped whenever anything a screen draws changed. */
    unsigned revision;
};

void rift_engine_init(struct rift_engine *e);
/* One pass: connect when it is time, read what is waiting, ask again for
 * the status when it is due. now_ms is CLOCK_MONOTONIC. */
void rift_engine_poll(struct rift_engine *e, int64_t now_ms);
/* The service RIFT reads now: sysd's word, else meshcored. */
const char *rift_engine_service(const struct rift_engine *e);
/* The engine as a word for a screen: "MeshCore" or "UMSHNO". */
const char *rift_engine_label(const char *engine);
/* Ask sysd to switch to engine. Reached only from SYSTEM's MESH PROTOCOL
 * confirmation, which a reader pressed. 0 when the request went out; -1
 * when there is no connection, a switch is already on its way, or engine is
 * the one running. */
int rift_engine_switch(struct rift_engine *e, const char *engine);
/* A switch on its way or running. */
int rift_engine_busy(const struct rift_engine *e);
void rift_engine_close(struct rift_engine *e);

#endif
