/*
 * The mesh engine switch. See sysd_mesh.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "sysd_mesh.h"

#include "pocketlog/pocketlog.h"

#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* ---- the choice ------------------------------------------------------------------ */

static bool known_engine(const char *e)
{
    return e && (strcmp(e, SYSD_MESH_MESHCORE) == 0 || strcmp(e, SYSD_MESH_UMSHNO) == 0);
}

const char *sysd_mesh_service(const char *engine)
{
    return engine && strcmp(engine, SYSD_MESH_UMSHNO) == 0 ? "umshnod" : "meshcored";
}

static const char *engine_name(const char *engine)
{
    return engine && strcmp(engine, SYSD_MESH_UMSHNO) == 0 ? "UMSHNO" : "MeshCore";
}

static bool installed(const char *path);

/* What engine.conf says, whether or not that engine can run. */
static const char *chosen_engine(const struct sysd_mesh *m)
{
    bool absent;
    char *t = sysd_file_read(m->paths.engine_file, &absent);
    char v[32];
    const char *e = SYSD_MESH_MESHCORE;

    if (t && sysd_radio_value(t, "engine", v, sizeof(v)) && strcmp(v, SYSD_MESH_UMSHNO) == 0) {
        e = SYSD_MESH_UMSHNO;
    }
    free(t);
    return e;
}

/* The engine in force: UMSHNO only where it is installed, as S65meshcored
 * decides at boot (audit F-7), so the status never names an engine that
 * cannot be running. */
const char *sysd_mesh_engine(const struct sysd_mesh *m)
{
    const char *e = chosen_engine(m);

    if (strcmp(e, SYSD_MESH_UMSHNO) == 0 && !installed(m->paths.umshnod_bin)) {
        return SYSD_MESH_MESHCORE;
    }
    return e;
}

int sysd_mesh_recover(struct sysd_mesh *m)
{
    char err[160];

    if (strcmp(chosen_engine(m), SYSD_MESH_UMSHNO) != 0 || installed(m->paths.umshnod_bin)) {
        return 0;
    }
    if (sysd_mesh_write_engine(m->paths.engine_file, SYSD_MESH_MESHCORE, err, sizeof(err)) != 0) {
        LOG_ERROR("mesh engine: UMSHNO is chosen but %s is not installed, and the choice could "
                  "not be put back to MeshCore: %s",
                  m->paths.umshnod_bin, err);
        return -1;
    }
    LOG_WARN("mesh engine: UMSHNO was chosen but %s is not installed; MeshCore is the engine "
             "again",
             m->paths.umshnod_bin);
    return 1;
}

int sysd_mesh_write_engine(const char *path, const char *engine, char *err, size_t errlen)
{
    char dir[512];
    char text[96];

    if (!known_engine(engine)) {
        snprintf(err, errlen, "unknown engine");
        return -1;
    }
    snprintf(dir, sizeof(dir), "%s", path);
    if (mkdir(dirname(dir), 0755) < 0 && errno != EEXIST) {
        snprintf(err, errlen, "%s could not be made: %s", dir, strerror(errno));
        return -1;
    }
    snprintf(text, sizeof(text), "# The mesh engine RIFT runs on (mesh_engine.switch).\nengine=%s\n", engine);
    return sysd_file_write(path, text, err, errlen);
}

static bool installed(const char *path)
{
    return path && access(path, X_OK) == 0;
}

static bool meshcore_enabled(const struct sysd_mesh *m)
{
    bool absent;
    char *t = sysd_file_read(m->paths.meshcored_default, &absent);
    char v[16];
    bool on = t && sysd_radio_value(t, "MESHCORED_ENABLE", v, sizeof(v)) && strcmp(v, "1") == 0;

    free(t);
    return on;
}

/* ---- the job --------------------------------------------------------------------- */

static int64_t mono_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void nap_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };

    while (nanosleep(&ts, &ts) < 0 && errno == EINTR) {
    }
}

static void note(int fd, const char *fmt, const char *a)
{
    char line[400];
    int n;

    if (fd < 0) {
        return;
    }
    n = snprintf(line, sizeof(line), fmt, a ? a : "");
    if (n > 0) {
        ssize_t w = write(fd, line, (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1);

        (void)w;
    }
}

/* The engine's service answers mesh.status within the bound and is not
 * kept from the radio: it holds the lease, or it is in a state that says
 * the radio is not the issue (radiod away, the owner's switch off). A
 * service still waiting for the lease at the bound, or one radiod refused
 * the profile of, is not up. */
static bool up(const struct sysd_mesh *m, const char *engine, char *err, size_t errlen)
{
    const char *service = sysd_mesh_service(engine);
    int64_t end = mono_ms() + m->answer_ms;
    char last[64] = "no answer";

    for (;;) {
        cJSON *res = m->ops.call(service, "mesh.status", NULL, 1000, err, errlen, m->ops.user);

        if (res) {
            const cJSON *state = cJSON_GetObjectItemCaseSensitive(res, "state");
            const cJSON *radio = cJSON_GetObjectItemCaseSensitive(res, "radio");
            const cJSON *lease = cJSON_IsObject(radio) ? cJSON_GetObjectItemCaseSensitive(radio, "lease_held") : NULL;
            const char *s = cJSON_IsString(state) ? state->valuestring : "";
            bool ok = cJSON_IsTrue(lease) || strcmp(s, "waiting_for_radiod") == 0;

            snprintf(last, sizeof(last), "%s", s[0] ? s : "no state");
            if (strcmp(s, "error") == 0) {
                const cJSON *reason = cJSON_GetObjectItemCaseSensitive(res, "reason");

                snprintf(err, errlen, "%s: %s", service,
                         cJSON_IsString(reason) ? reason->valuestring : "error");
                cJSON_Delete(res);
                return false;
            }
            cJSON_Delete(res);
            if (ok) {
                return true;
            }
        }
        if (mono_ms() >= end) {
            if (strcmp(last, "waiting_for_lease") == 0) {
                snprintf(err, errlen, "%s is waiting for the radio, which another client holds", service);
            } else if (strcmp(last, "no answer") == 0 || !last[0]) {
                if (!err[0]) {
                    snprintf(err, errlen, "%s did not answer", service);
                }
            } else {
                snprintf(err, errlen, "%s did not come up (%s)", service, last);
            }
            return false;
        }
        nap_ms(250);
    }
}

static const char *init_of(const struct sysd_mesh *m, const char *engine)
{
    return strcmp(engine, SYSD_MESH_UMSHNO) == 0 ? m->paths.umshnod_init : m->paths.meshcored_init;
}

/* UMSHNO left as it was: told to carry on, if it was quiesced. */
static void resume_umshno(const struct sysd_mesh *m, int log_fd)
{
    char err[200] = "";
    cJSON *res = m->ops.call("umshnod", "mesh.resume", NULL, 3000, err, sizeof(err), m->ops.user);

    note(log_fd, "== umshnod mesh.resume: %s\n", res ? "answered" : err);
    cJSON_Delete(res);
}

/* The old engine back: the new one stopped, the file put back, the old one
 * started and answering. True only when all of that is known to have
 * happened; fail says what did not. */
static bool restore(const struct sysd_mesh *m, int log_fd, const char *from, const char *to, bool to_started,
                    char *fail, size_t n)
{
    const char *stop_new[] = { init_of(m, to), "stop", NULL };
    const char *start_old[] = { init_of(m, from), "start", NULL };
    char err[200] = "";
    int rc;

    fail[0] = '\0';
    note(log_fd, "== restoring %s\n", engine_name(from));
    if (to_started) {
        rc = m->ops.run(stop_new, log_fd, m->ops.user);
        if (rc != 0) {
            snprintf(fail, n, "%s did not stop (exit %d)", sysd_mesh_service(to), rc);
            return false;
        }
    }
    if (sysd_mesh_write_engine(m->paths.engine_file, from, err, sizeof(err)) < 0) {
        snprintf(fail, n, "%s", err);
        return false;
    }
    rc = m->ops.run(start_old, log_fd, m->ops.user);
    err[0] = '\0';
    if (rc != 0) {
        snprintf(fail, n, "%s did not start again (exit %d)", sysd_mesh_service(from), rc);
        return false;
    }
    if (!up(m, from, err, sizeof(err))) {
        snprintf(fail, n, "%s", err);
        return false;
    }
    if (strcmp(from, SYSD_MESH_UMSHNO) == 0) {
        /* A fresh start, so nothing is quiesced; asked anyway in case the
         * stop above was "not running" and the old process carried on. */
        resume_umshno(m, log_fd);
    }
    return true;
}

static void job(const struct sysd_mesh *m, const char *from, const char *to, int report_fd)
{
    int log_fd = open(m->paths.log, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    const char *stop_old[] = { init_of(m, from), "stop", NULL };
    const char *start_new[] = { init_of(m, to), "start", NULL };
    char err[200] = "";
    char why[SYSD_MESH_ERROR_MAX] = "";
    char fail[SYSD_MESH_ERROR_MAX];
    bool quiesced = false;
    bool started = false;
    int code = SYSD_MESH_EXIT_DONE;
    int rc;

    note(log_fd, "== switching to %s\n", engine_name(to));
    /* 2: UMSHNO's counters on disk before anything changes. */
    if (strcmp(from, SYSD_MESH_UMSHNO) == 0) {
        cJSON *res = m->ops.call("umshnod", "mesh.quiesce", NULL, m->quiesce_ms, err, sizeof(err), m->ops.user);

        if (res) {
            const cJSON *saved = cJSON_GetObjectItemCaseSensitive(res, "counters_persisted");

            quiesced = true;
            if (!cJSON_IsTrue(saved)) {
                cJSON_Delete(res);
                snprintf(why, sizeof(why), "UMSHNO could not save its frame counters, so it stays on");
                resume_umshno(m, log_fd);
                code = SYSD_MESH_EXIT_QUIESCE;
                goto out;
            }
            cJSON_Delete(res);
            note(log_fd, "== umshnod quiesced: counters saved, the radio handed back%s\n", NULL);
        } else {
            /* Not running, or not answering: whatever it last reserved is on
             * disk already (UMSH reserves counters ahead of use), and its
             * stop below ends it either way. */
            note(log_fd, "== umshnod did not answer mesh.quiesce (%s); its stop goes on\n", err);
        }
    }
    /* 3. */
    err[0] = '\0';
    if (sysd_mesh_write_engine(m->paths.engine_file, to, err, sizeof(err)) < 0) {
        snprintf(why, sizeof(why), "the choice could not be kept: %s", err);
        if (quiesced) {
            resume_umshno(m, log_fd);
        }
        code = SYSD_MESH_EXIT_WRITE;
        goto out;
    }
    /* 4. */
    rc = m->ops.run(stop_old, log_fd, m->ops.user);
    if (rc != 0) {
        snprintf(why, sizeof(why), "%s did not stop (exit %d)", sysd_mesh_service(from), rc);
        code = SYSD_MESH_EXIT_STOP;
        goto restore;
    }
    /* 5. */
    rc = m->ops.run(start_new, log_fd, m->ops.user);
    started = true;
    err[0] = '\0';
    if (rc != 0) {
        snprintf(why, sizeof(why), "%s did not start (exit %d)", sysd_mesh_service(to), rc);
        code = SYSD_MESH_EXIT_START;
        goto restore;
    }
    if (!up(m, to, err, sizeof(err))) {
        snprintf(why, sizeof(why), "%s", err);
        code = SYSD_MESH_EXIT_START;
        goto restore;
    }
    note(log_fd, "== done: %s\n", engine_name(to));
    goto out;
restore:
    if (!restore(m, log_fd, from, to, started, fail, sizeof(fail))) {
        size_t len = strlen(why);

        snprintf(why + len, sizeof(why) - len, "; %s is not back: %s", engine_name(from), fail);
        code = SYSD_MESH_EXIT_RESTORE;
    }
out:
    if (code != SYSD_MESH_EXIT_DONE) {
        ssize_t w;

        note(log_fd, "== failed: %s\n", why);
        w = write(report_fd, why, strlen(why));
        (void)w;
    }
    if (log_fd >= 0) {
        close(log_fd);
    }
    _exit(code);
}

/* ---- the state ------------------------------------------------------------------- */

static int report_fd = -1;

void sysd_mesh_init(struct sysd_mesh *m, const struct sysd_mesh_paths *paths, const struct sysd_radio_ops *ops)
{
    memset(m, 0, sizeof(*m));
    m->paths = *paths;
    m->ops = *ops;
    m->answer_ms = SYSD_MESH_ANSWER_MS;
    m->quiesce_ms = SYSD_MESH_QUIESCE_MS;
}

int sysd_mesh_switch(struct sysd_mesh *m, const char *engine, bool radio_setup_busy, char *msg, size_t msg_len)
{
    const char *from;
    int fds[2];
    pid_t pid;

    sysd_mesh_reap(m);
    if (m->pid > 0) {
        snprintf(msg, msg_len, "a switch of mesh engine is already running");
        return -2;
    }
    if (radio_setup_busy) {
        snprintf(msg, msg_len, "the radio setup is running; switch when it has finished");
        return -2;
    }
    if (!known_engine(engine)) {
        snprintf(msg, msg_len, "engine is \"meshcore\" or \"umshno\"");
        return -1;
    }
    from = sysd_mesh_engine(m);
    if (strcmp(from, engine) == 0) {
        snprintf(msg, msg_len, "%s is already the mesh engine", engine_name(engine));
        return -1;
    }
    if (!installed(strcmp(engine, SYSD_MESH_UMSHNO) == 0 ? m->paths.umshnod_bin : m->paths.meshcored_bin)) {
        snprintf(msg, msg_len, "the %s engine is not installed on this unit", engine_name(engine));
        return -1;
    }
    if (strcmp(engine, SYSD_MESH_MESHCORE) == 0 && !meshcore_enabled(m)) {
        snprintf(msg, msg_len, "MeshCore is not enabled on this unit: set the radio up in Controls first");
        return -1;
    }
    if (pipe2(fds, O_CLOEXEC) < 0) {
        snprintf(msg, msg_len, "the switch could not start: %s", strerror(errno));
        return -3;
    }
    snprintf(m->from, sizeof(m->from), "%s", from);
    snprintf(m->to, sizeof(m->to), "%s", engine);
    pid = fork();
    if (pid < 0) {
        snprintf(msg, msg_len, "the switch could not start: %s", strerror(errno));
        close(fds[0]);
        close(fds[1]);
        return -3;
    }
    if (pid == 0) {
        close(fds[0]);
        job(m, m->from, m->to, fds[1]);
    }
    close(fds[1]);
    if (report_fd >= 0) {
        close(report_fd);
    }
    report_fd = fds[0];
    m->pid = pid;
    m->done = false;
    m->failed = false;
    m->exit_code = 0;
    m->error[0] = '\0';
    LOG_INFO("mesh engine: switching from %s to %s", m->from, m->to);
    return 0;
}

void sysd_mesh_reap(struct sysd_mesh *m)
{
    int status = 0;
    pid_t w;
    int code;
    char why[sizeof(m->error)] = "";

    if (m->pid <= 0) {
        return;
    }
    w = waitpid(m->pid, &status, WNOHANG);
    if (w == 0 || (w < 0 && errno == EINTR)) {
        return;
    }
    m->pid = 0;
    code = w > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    m->exit_code = code;
    if (report_fd >= 0) {
        ssize_t n = read(report_fd, why, sizeof(why) - 1);

        why[n > 0 ? n : 0] = '\0';
        close(report_fd);
        report_fd = -1;
    }
    if (code == SYSD_MESH_EXIT_DONE) {
        m->done = true;
        LOG_INFO("mesh engine: %s is the engine now", m->to);
        return;
    }
    m->failed = true;
    if (!why[0]) {
        snprintf(why, sizeof(why), "the switch did not finish (exit %d)", code);
    }
    /* Only the job's own exits say what became of the engines. A job that
     * died any other way (a signal, an exit code it never uses) may have
     * stopped one engine and not started the other: nothing is claimed
     * (audit F-8). */
    snprintf(m->error, sizeof(m->error), "%s%s", why,
             code == SYSD_MESH_EXIT_QUIESCE || code == SYSD_MESH_EXIT_WRITE ? "; nothing was changed"
             : code == SYSD_MESH_EXIT_STOP || code == SYSD_MESH_EXIT_START  ? "; the previous engine is back"
             : code == SYSD_MESH_EXIT_RESTORE                               ? ""
                                                                            : "; which engine is running is not known: "
                                                                              "check mesh status");
    LOG_ERROR("mesh engine: %s. See %s.", m->error, m->paths.log);
}

/* Whether a failed switch left the engine it started from running: only
 * for the exits that say so. */
static bool restored(int code)
{
    return code == SYSD_MESH_EXIT_QUIESCE || code == SYSD_MESH_EXIT_WRITE ||
           code == SYSD_MESH_EXIT_STOP || code == SYSD_MESH_EXIT_START;
}

bool sysd_mesh_busy(const struct sysd_mesh *m)
{
    return m->pid > 0;
}

cJSON *sysd_mesh_status(struct sysd_mesh *m)
{
    cJSON *o = cJSON_CreateObject();
    cJSON *avail = cJSON_CreateObject();

    sysd_mesh_reap(m);
    cJSON_AddStringToObject(o, "engine", sysd_mesh_engine(m));
    cJSON_AddStringToObject(o, "service", sysd_mesh_service(sysd_mesh_engine(m)));
    cJSON_AddBoolToObject(avail, SYSD_MESH_MESHCORE, installed(m->paths.meshcored_bin) && meshcore_enabled(m));
    cJSON_AddBoolToObject(avail, SYSD_MESH_UMSHNO, installed(m->paths.umshnod_bin));
    cJSON_AddItemToObject(o, "available", avail);
    cJSON_AddBoolToObject(o, "meshcore_installed", installed(m->paths.meshcored_bin));
    cJSON_AddBoolToObject(o, "meshcore_enabled", meshcore_enabled(m));
    cJSON_AddStringToObject(o, "state", m->pid > 0 ? "running" : m->failed ? "failed" : m->done ? "done" : "idle");
    if (m->pid > 0 || m->failed || m->done) {
        cJSON_AddStringToObject(o, "from", m->from);
        cJSON_AddStringToObject(o, "to", m->to);
    }
    if (m->failed) {
        cJSON_AddStringToObject(o, "error", m->error);
        cJSON_AddBoolToObject(o, "restored", restored(m->exit_code));
    }
    return o;
}
