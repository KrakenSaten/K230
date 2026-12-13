/*
 * sysd's mesh engine switch (services/sysd/sysd_mesh.h): what it refuses
 * before it starts, the order it stops, starts and asks in, UMSHNO's
 * quiesce before anything changes, the proof that the new engine holds the
 * radio, and the old engine back on every failure. The init scripts and the
 * services are fakes; the job runs in a real child, so the fakes record what
 * they were asked into a file.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "sysd_mesh.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int checks;
static int failed;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
    }
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

static char dir[] = "/tmp/sysd-mesh-XXXXXX";
static char engine_file[256], mdef[256], minit[256], uinit[256], mbin[256], ubin[256], logp[256], trace[256];

/* What the fakes do. A state of NULL never answers. */
static const char *meshcored_state = "online";
static const char *umshnod_state = "online";
static int lease_held = 1;
static int counters_saved = 1;
static int quiesce_answers = 1;
static int stop_rc;
static const char *stop_fails_for; /* "S65meshcored" or "S66umshnod" */
static const char *job_dies_at;    /* "S66umshnod start": the job is killed there */

static void record(const char *line)
{
    FILE *f = fopen(trace, "a");

    if (f) {
        fprintf(f, "%s\n", line);
        fclose(f);
    }
}

static int fake_run(const char *const argv[], int log_fd, void *user)
{
    char line[300];
    const char *script = strrchr(argv[0], '/') + 1;

    (void)log_fd;
    (void)user;
    snprintf(line, sizeof(line), "run %s %s", script, argv[1]);
    record(line);
    if (job_dies_at && strstr(line, job_dies_at)) {
        raise(SIGKILL);
    }
    if (strcmp(argv[1], "stop") == 0 && stop_fails_for && strcmp(script, stop_fails_for) == 0) {
        return stop_rc;
    }
    return 0;
}

static cJSON *fake_call(const char *service, const char *method, cJSON *params, int timeout_ms, char *err,
                        size_t errlen, void *user)
{
    char line[300];
    const char *state = strcmp(service, "umshnod") == 0 ? umshnod_state : meshcored_state;
    cJSON *o;

    (void)timeout_ms;
    (void)user;
    cJSON_Delete(params);
    snprintf(line, sizeof(line), "call %s %s", service, method);
    record(line);
    if (strcmp(method, "mesh.quiesce") == 0) {
        if (!quiesce_answers) {
            snprintf(err, errlen, "not answering");
            return NULL;
        }
        o = cJSON_CreateObject();
        cJSON_AddBoolToObject(o, "quiesced", 1);
        cJSON_AddBoolToObject(o, "counters_persisted", counters_saved);
        return o;
    }
    if (strcmp(method, "mesh.resume") == 0) {
        o = cJSON_CreateObject();
        cJSON_AddBoolToObject(o, "resumed", 1);
        return o;
    }
    if (!state) {
        snprintf(err, errlen, "%s is not answering", service);
        return NULL;
    }
    o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "state", state);
    cJSON_AddStringToObject(o, "reason", "fake");
    {
        cJSON *radio = cJSON_AddObjectToObject(o, "radio");

        cJSON_AddBoolToObject(radio, "lease_held", lease_held && strcmp(state, "waiting_for_lease") != 0);
    }
    return o;
}

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");

    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static char *read_text(const char *path)
{
    static char buf[4096];
    FILE *f = fopen(path, "r");
    size_t n;

    buf[0] = '\0';
    if (!f) {
        return buf;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

static void reset(void)
{
    char sub[300];

    unlink(trace);
    unlink(engine_file);
    snprintf(sub, sizeof(sub), "%s/mesh", dir);
    rmdir(sub);
    write_text(mdef, "MESHCORED_ENABLE=1\n");
    write_text(mbin, "#!/bin/sh\n");
    write_text(ubin, "#!/bin/sh\n");
    chmod(mbin, 0755);
    chmod(ubin, 0755);
    meshcored_state = "online";
    umshnod_state = "online";
    lease_held = 1;
    counters_saved = 1;
    quiesce_answers = 1;
    stop_rc = 0;
    stop_fails_for = NULL;
    job_dies_at = NULL;
}

static void wait_job(struct sysd_mesh *m)
{
    int i;

    for (i = 0; i < 500 && sysd_mesh_busy(m); i++) {
        struct timespec ts = { 0, 20 * 1000000L };

        nanosleep(&ts, NULL);
        sysd_mesh_reap(m);
    }
}

static const char *status_word(struct sysd_mesh *m, const char *key)
{
    static char out[512];
    cJSON *s = sysd_mesh_status(m);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(s, key);

    snprintf(out, sizeof(out), "%s", cJSON_IsString(v) ? v->valuestring : cJSON_IsTrue(v) ? "true" : "false");
    cJSON_Delete(s);
    return out;
}

/* Where needle first appears in the trace, or -1. */
static long at(const char *needle)
{
    const char *t = read_text(trace);
    const char *p = strstr(t, needle);

    return p ? (long)(p - t) : -1;
}

int main(void)
{
    static const struct sysd_radio_ops ops = { fake_run, fake_call, NULL };
    struct sysd_mesh_paths paths;
    struct sysd_mesh m;
    char msg[400];
    int r;

    if (!mkdtemp(dir)) {
        perror("mkdtemp");
        return 1;
    }
    snprintf(engine_file, sizeof(engine_file), "%s/mesh/engine.conf", dir);
    snprintf(mdef, sizeof(mdef), "%s/meshcored.default", dir);
    snprintf(minit, sizeof(minit), "%s/S65meshcored", dir);
    snprintf(uinit, sizeof(uinit), "%s/S66umshnod", dir);
    snprintf(mbin, sizeof(mbin), "%s/meshcored", dir);
    snprintf(ubin, sizeof(ubin), "%s/umshnod", dir);
    snprintf(logp, sizeof(logp), "%s/mesh-engine.log", dir);
    snprintf(trace, sizeof(trace), "%s/trace", dir);
    paths = (struct sysd_mesh_paths){ engine_file, mdef, minit, uinit, mbin, ubin, logp };

    /* ---- the choice and the refusals ---- */
    reset();
    sysd_mesh_init(&m, &paths, &ops);
    m.answer_ms = 600;
    check("no engine.conf is MeshCore, the engine every unit ran before",
          strcmp(sysd_mesh_engine(&m), SYSD_MESH_MESHCORE) == 0);
    check("the status names the engine and its service",
          strcmp(status_word(&m, "engine"), "meshcore") == 0 && strcmp(status_word(&m, "service"), "meshcored") == 0);
    r = sysd_mesh_switch(&m, "meshcore", false, msg, sizeof(msg));
    check("switching to the engine that runs is refused", r == -1 && strstr(msg, "already"));
    r = sysd_mesh_switch(&m, "lora", false, msg, sizeof(msg));
    check("an unknown engine is refused", r == -1);
    r = sysd_mesh_switch(&m, "umshno", true, msg, sizeof(msg));
    check("no switch while the radio setup runs", r == -2);
    unlink(ubin);
    r = sysd_mesh_switch(&m, "umshno", false, msg, sizeof(msg));
    check("an engine that is not installed is refused", r == -1 && strstr(msg, "not installed"));
    check("and nothing was run or asked", at("run ") < 0 && at("call ") < 0);

    /* ---- MeshCore to UMSHNO ---- */
    reset();
    sysd_mesh_init(&m, &paths, &ops);
    m.answer_ms = 600;
    r = sysd_mesh_switch(&m, "umshno", false, msg, sizeof(msg));
    check("a switch to UMSHNO starts", r == 0 && sysd_mesh_busy(&m));
    wait_job(&m);
    check("it is done", strcmp(status_word(&m, "state"), "done") == 0);
    check("UMSHNO is the engine, in engine.conf", strstr(read_text(engine_file), "engine=umshno") != NULL &&
                                                    strcmp(sysd_mesh_engine(&m), "umshno") == 0);
    check("MeshCore is stopped before UMSHNO starts",
          at("run S65meshcored stop") >= 0 && at("run S65meshcored stop") < at("run S66umshnod start"));
    check("UMSHNO is proven by its answer", at("call umshnod mesh.status") > at("run S66umshnod start"));
    check("nothing asked MeshCore to quiesce (it has no counters to keep)", at("call meshcored mesh.quiesce") < 0);

    /* ---- UMSHNO back to MeshCore ---- */
    unlink(trace);
    r = sysd_mesh_switch(&m, "meshcore", false, msg, sizeof(msg));
    wait_job(&m);
    check("back to MeshCore", r == 0 && strcmp(status_word(&m, "state"), "done") == 0 &&
                                  strcmp(sysd_mesh_engine(&m), "meshcore") == 0);
    check("UMSHNO is quiesced before anything else",
          at("call umshnod mesh.quiesce") == 0 && at("run S66umshnod stop") > 0);
    check("then stopped, then MeshCore started and asked",
          at("run S66umshnod stop") < at("run S65meshcored start") &&
              at("call meshcored mesh.status") > at("run S65meshcored start"));

    /* ---- counters not saved: nothing changes ---- */
    reset();
    sysd_mesh_write_engine(engine_file, "umshno", msg, sizeof(msg));
    sysd_mesh_init(&m, &paths, &ops);
    m.answer_ms = 600;
    counters_saved = 0;
    r = sysd_mesh_switch(&m, "meshcore", false, msg, sizeof(msg));
    wait_job(&m);
    check("counters not saved fails the switch", strcmp(status_word(&m, "state"), "failed") == 0 &&
                                                     strstr(status_word(&m, "error"), "frame counters"));
    check("and says nothing was changed", strstr(status_word(&m, "error"), "nothing was changed") != NULL);
    check("UMSHNO stays the engine", strcmp(sysd_mesh_engine(&m), "umshno") == 0);
    check("no service was stopped or started", at("run ") < 0);
    check("UMSHNO was told to carry on", at("call umshnod mesh.resume") > 0);

    /* ---- MeshCore not enabled ---- */
    reset();
    sysd_mesh_write_engine(engine_file, "umshno", msg, sizeof(msg));
    write_text(mdef, "MESHCORED_ENABLE=0\n");
    sysd_mesh_init(&m, &paths, &ops);
    r = sysd_mesh_switch(&m, "meshcore", false, msg, sizeof(msg));
    check("MeshCore not enabled on the unit is refused, saying where to enable it",
          r == -1 && strstr(msg, "Controls") && at("call ") < 0);
    check("and the status says MeshCore is not available",
          strstr(read_text(engine_file), "umshno") && strcmp(status_word(&m, "meshcore_enabled"), "false") == 0);

    /* ---- the radio held by someone else ---- */
    reset();
    sysd_mesh_init(&m, &paths, &ops);
    m.answer_ms = 600;
    umshnod_state = "waiting_for_lease";
    r = sysd_mesh_switch(&m, "umshno", false, msg, sizeof(msg));
    wait_job(&m);
    check("a new engine that cannot get the radio fails the switch",
          strcmp(status_word(&m, "state"), "failed") == 0 && strstr(status_word(&m, "error"), "another client"));
    check("UMSHNO is stopped again, and MeshCore started again",
          at("run S66umshnod stop") > at("run S66umshnod start") &&
              at("run S65meshcored start") > at("run S66umshnod stop"));
    check("MeshCore is the engine again", strcmp(sysd_mesh_engine(&m), "meshcore") == 0);
    check("the status says the previous engine is back",
          strstr(status_word(&m, "error"), "previous engine is back") && strcmp(status_word(&m, "restored"), "true") == 0);

    /* ---- a radiod refusal of the profile ---- */
    reset();
    sysd_mesh_init(&m, &paths, &ops);
    m.answer_ms = 600;
    umshnod_state = "error";
    r = sysd_mesh_switch(&m, "umshno", false, msg, sizeof(msg));
    wait_job(&m);
    check("an engine in error fails at once and is rolled back",
          strcmp(status_word(&m, "state"), "failed") == 0 && strcmp(sysd_mesh_engine(&m), "meshcore") == 0);

    /* ---- the restore fails too ---- */
    reset();
    sysd_mesh_init(&m, &paths, &ops);
    m.answer_ms = 400;
    umshnod_state = NULL;
    meshcored_state = NULL;
    r = sysd_mesh_switch(&m, "umshno", false, msg, sizeof(msg));
    wait_job(&m);
    check("when the old engine does not come back either, the status says so",
          strcmp(status_word(&m, "restored"), "false") == 0 && strstr(status_word(&m, "error"), "MeshCore is not back"));

    /* ---- the old engine will not stop ---- */
    reset();
    sysd_mesh_init(&m, &paths, &ops);
    m.answer_ms = 600;
    stop_fails_for = "S65meshcored";
    stop_rc = 1;
    r = sysd_mesh_switch(&m, "umshno", false, msg, sizeof(msg));
    wait_job(&m);
    check("an old engine that does not stop fails the switch before UMSHNO starts",
          strcmp(status_word(&m, "state"), "failed") == 0 && at("run S66umshnod start") < 0);
    check("and the choice is put back", strcmp(sysd_mesh_engine(&m), "meshcore") == 0);

    /* ---- the job dies half way (audit F-8) ---- */
    reset();
    sysd_mesh_init(&m, &paths, &ops);
    m.answer_ms = 600;
    job_dies_at = "run S66umshnod start";
    r = sysd_mesh_switch(&m, "umshno", false, msg, sizeof(msg));
    wait_job(&m);
    check("a job killed between the engines fails the switch",
          strcmp(status_word(&m, "state"), "failed") == 0);
    check("and claims no engine is back: restored is false, the error says it is not known",
          strcmp(status_word(&m, "restored"), "false") == 0 &&
              !strstr(status_word(&m, "error"), "previous engine is back") &&
              strstr(status_word(&m, "error"), "not known"));

    /* ---- UMSHNO chosen, and not installed (audit F-7) ---- */
    reset();
    sysd_mesh_init(&m, &paths, &ops);
    sysd_mesh_write_engine(engine_file, "umshno", msg, sizeof(msg));
    unlink(ubin);
    check("UMSHNO chosen without umshnod: the engine in force is MeshCore",
          strcmp(sysd_mesh_engine(&m), "meshcore") == 0 &&
              strcmp(status_word(&m, "engine"), "meshcore") == 0 &&
              strcmp(status_word(&m, "service"), "meshcored") == 0);
    check("sysd's start puts the choice back to MeshCore",
          sysd_mesh_recover(&m) == 1 && strstr(read_text(engine_file), "engine=meshcore"));
    check("and has nothing to do the next time", sysd_mesh_recover(&m) == 0);
    reset();
    sysd_mesh_write_engine(engine_file, "umshno", msg, sizeof(msg));
    check("with umshnod installed the choice of UMSHNO stands",
          sysd_mesh_recover(&m) == 0 && strcmp(sysd_mesh_engine(&m), "umshno") == 0);

    /* ---- the file ---- */
    {
        struct stat st;

        reset();
        check("engine.conf is written with its directory",
              sysd_mesh_write_engine(engine_file, "umshno", msg, sizeof(msg)) == 0 && stat(engine_file, &st) == 0 &&
                  (st.st_mode & 0777) == 0644);
        check("an unknown engine is never written", sysd_mesh_write_engine(engine_file, "x", msg, sizeof(msg)) < 0 &&
                                                       strstr(read_text(engine_file), "engine=umshno"));
    }

    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
