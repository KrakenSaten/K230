/*
 * mesh_engine.status and mesh_engine.switch: which mesh protocol service
 * runs, MeshCore (meshcored) or UMSHNO (umshnod), chosen from RIFT's SYSTEM
 * without a shell or a reboot (docs/api/system.md, "Mesh engine";
 * ADR-020).
 *
 * The choice is one line in $POCKETOS_STATE_DIR/mesh/engine.conf
 * (engine=meshcore|umshno; absent means meshcore), which S65meshcored and
 * S66umshnod read: each starts only when it is the engine chosen, so a boot
 * starts one and never both. A switch is a job in a child, as the radio
 * setup's is, so sysd keeps answering:
 *
 *   1. the engine asked for is installed (and MeshCore enabled on the
 *      unit, MESHCORED_ENABLE=1, which the radio setup makes);
 *   2. leaving UMSHNO: umshnod's mesh.quiesce - nothing more transmitted,
 *      its frame counters on disk, the radio lease handed back. Counters
 *      that were not saved stop the switch here, with UMSHNO resumed and
 *      nothing changed: a counter reused after the next start would be a
 *      replay to every peer;
 *   3. engine.conf written (atomically);
 *   4. the old service stopped (its init script; meshcored writes its node
 *      table on SIGTERM), which ends its radiod connection and so its lease;
 *   5. the new service started, and proven by its answer: mesh.status
 *      within the bound, holding the radio lease or not waiting for it.
 *      A service still waiting for the lease at the bound means another
 *      client holds the radio, and that is a failure, not a success;
 *   6. any step after 2 that fails stops the new service, puts engine.conf
 *      back and starts the old one again, proven the same way. The status
 *      says which step failed, and whether the old engine is back.
 *
 * Exclusive ownership of the radio is radiod's lease: it holds even if two
 * engines ever ran. This only makes sure two never do on purpose.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef SYSD_MESH_H
#define SYSD_MESH_H

#include "sysd_radio.h"

#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#define SYSD_MESH_MESHCORE "meshcore"
#define SYSD_MESH_UMSHNO "umshno"

/* How long a started engine has to answer and hold the radio. umshnod reads
 * its 2 MB chat store and takes the lease within a second or two on the
 * host; the bound is for the K230 under load. */
#define SYSD_MESH_ANSWER_MS 20000
/* How long umshnod's mesh.quiesce may take: it waits for the transmit on
 * the air and the counters' sync, each bounded at 10 s in umshnod. */
#define SYSD_MESH_QUIESCE_MS 25000

struct sysd_mesh_paths {
    const char *engine_file;       /* $POCKETOS_STATE_DIR/mesh/engine.conf */
    const char *meshcored_default; /* /etc/default/meshcored */
    const char *meshcored_init;    /* /etc/init.d/S65meshcored */
    const char *umshnod_init;      /* /etc/init.d/S66umshnod */
    const char *meshcored_bin;     /* /usr/sbin/meshcored */
    const char *umshnod_bin;       /* /usr/sbin/umshnod */
    const char *log;               /* <log dir>/mesh-engine.log */
};

/* Exit codes of the job child, also used by tests. */
enum {
    SYSD_MESH_EXIT_DONE = 0,
    SYSD_MESH_EXIT_QUIESCE = 10, /* UMSHNO did not save its counters; nothing changed */
    SYSD_MESH_EXIT_WRITE = 11,   /* engine.conf could not be written; nothing changed */
    SYSD_MESH_EXIT_STOP = 20,    /* the old engine did not stop; restored */
    SYSD_MESH_EXIT_START = 30,   /* the new engine did not come up; restored */
    SYSD_MESH_EXIT_RESTORE = 50  /* one of the above, and the old engine is not back */
};

#define SYSD_MESH_ERROR_MAX 400

struct sysd_mesh {
    struct sysd_mesh_paths paths;
    struct sysd_radio_ops ops; /* the radio setup's run and call */
    int answer_ms;
    int quiesce_ms;
    pid_t pid;
    bool done;
    bool failed;
    int exit_code;
    char from[16];
    char to[16];
    char error[SYSD_MESH_ERROR_MAX];
};

void sysd_mesh_init(struct sysd_mesh *m, const struct sysd_mesh_paths *paths, const struct sysd_radio_ops *ops);

/* The engine chosen now: SYSD_MESH_UMSHNO when engine.conf says so,
 * SYSD_MESH_MESHCORE otherwise (absent, unreadable or anything else - the
 * engine every unit ran before this existed). */
const char *sysd_mesh_engine(const struct sysd_mesh *m);

/* At sysd's start: a selection of UMSHNO on a unit without umshnod is put
 * back to MeshCore, so engine.conf, the status and what S65meshcored started
 * agree. Returns 1 when it was put back, 0 when nothing was needed, -1 when
 * the file could not be written. */
int sysd_mesh_recover(struct sysd_mesh *m);

/* engine.conf's line for engine, as the job writes it. Exposed for tests. */
int sysd_mesh_write_engine(const char *path, const char *engine, char *err, size_t errlen);

/* Starts a switch to engine. 0 when the job started; -1 refused (unknown or
 * same engine, not installed, MeshCore not enabled), -2 a switch or the
 * radio setup is already running, -3 the job could not start. msg says why. */
int sysd_mesh_switch(struct sysd_mesh *m, const char *engine, bool radio_setup_busy, char *msg, size_t msg_len);

void sysd_mesh_reap(struct sysd_mesh *m);
bool sysd_mesh_busy(const struct sysd_mesh *m);
cJSON *sysd_mesh_status(struct sysd_mesh *m);

/* The service name (pocketipc socket) of an engine. */
const char *sysd_mesh_service(const char *engine);

#endif
