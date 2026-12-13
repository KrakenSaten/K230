/*
 * RIFT's mesh engine client (apps/rift/rift_engine.h) against a scripted
 * sysd in a child process, over a real socket: MeshCore until sysd says
 * otherwise, the service it names followed, an older sysd's refusal read as
 * MeshCore, a switch asked once and followed to its end, a refusal said in
 * sysd's words, and sysd going away and coming back. No LVGL.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "rift_engine.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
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

static int64_t now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static char run_dir[] = "/tmp/rift-engine-XXXXXX";
static char sock_path[100];
static char log_path[256];

/* ---- the scripted sysd ---------------------------------------------------- */

static int read_all(int fd, void *buf, size_t n)
{
    size_t got = 0;

    while (got < n) {
        ssize_t r = read(fd, (char *)buf + got, n - got);

        if (r <= 0) {
            return -1;
        }
        got += (size_t)r;
    }
    return 0;
}

static void send_obj(int fd, cJSON *o)
{
    char *text = cJSON_PrintUnformatted(o);
    uint32_t len = (uint32_t)strlen(text);
    unsigned char h[4] = { (unsigned char)(len >> 24), (unsigned char)(len >> 16), (unsigned char)(len >> 8),
                           (unsigned char)len };

    if (write(fd, h, 4) != 4 || write(fd, text, len) != (ssize_t)len) {
        /* the client went */
    }
    free(text);
}

/* mode: "old" refuses mesh_engine.* as an older sysd; "umshno" says UMSHNO is
 * chosen; "switch" says MeshCore, then runs a switch to UMSHNO when asked;
 * "refuse" refuses the switch. */
static void sysd_child(const char *mode)
{
    int srv = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a;
    const char *engine = strcmp(mode, "umshno") == 0 ? "umshno" : "meshcore";
    const char *state = "idle";
    int polls_after_switch = -1;

    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof(a.sun_path), "%s", sock_path);
    unlink(sock_path);
    if (bind(srv, (struct sockaddr *)&a, sizeof(a)) < 0 || listen(srv, 4) < 0) {
        _exit(2);
    }
    for (;;) {
        int c = accept(srv, NULL, NULL);

        if (c < 0) {
            _exit(0);
        }
        for (;;) {
            unsigned char h[4];
            uint32_t len;
            char *body;
            cJSON *msg;
            cJSON *reply;
            const cJSON *method;
            FILE *log;

            if (read_all(c, h, 4) != 0) {
                break;
            }
            len = ((uint32_t)h[0] << 24) | ((uint32_t)h[1] << 16) | ((uint32_t)h[2] << 8) | h[3];
            body = malloc(len + 1);
            if (!body || read_all(c, body, len) != 0) {
                free(body);
                break;
            }
            body[len] = '\0';
            msg = cJSON_Parse(body);
            free(body);
            method = cJSON_GetObjectItemCaseSensitive(msg, "method");
            log = fopen(log_path, "a");
            if (log) {
                fprintf(log, "%s\n", cJSON_IsString(method) ? method->valuestring : "?");
                fclose(log);
            }
            reply = cJSON_CreateObject();
            cJSON_AddItemToObject(reply, "id", cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(msg, "id"), 1));
            if (strcmp(mode, "old") == 0 ||
                (strcmp(mode, "refuse") == 0 && strcmp(method->valuestring, "mesh_engine.switch") == 0)) {
                cJSON *err = cJSON_AddObjectToObject(reply, "error");

                cJSON_AddNumberToObject(err, "code", strcmp(mode, "old") == 0 ? 1 : 3);
                cJSON_AddStringToObject(err, "message", strcmp(mode, "old") == 0
                                                            ? "unknown method"
                                                            : "MeshCore is not enabled on this unit");
            } else {
                cJSON *r = cJSON_AddObjectToObject(reply, "result");
                cJSON *avail;

                if (strcmp(method->valuestring, "mesh_engine.switch") == 0) {
                    state = "running";
                    polls_after_switch = 0;
                } else if (polls_after_switch >= 0 && ++polls_after_switch >= 2) {
                    engine = "umshno";
                    state = "done";
                }
                cJSON_AddStringToObject(r, "engine", engine);
                cJSON_AddStringToObject(r, "service", strcmp(engine, "umshno") == 0 ? "umshnod" : "meshcored");
                avail = cJSON_AddObjectToObject(r, "available");
                cJSON_AddBoolToObject(avail, "meshcore", 1);
                cJSON_AddBoolToObject(avail, "umshno", 1);
                cJSON_AddBoolToObject(r, "meshcore_enabled", 1);
                cJSON_AddStringToObject(r, "state", state);
                if (polls_after_switch >= 0) {
                    cJSON_AddStringToObject(r, "from", "meshcore");
                    cJSON_AddStringToObject(r, "to", "umshno");
                }
            }
            send_obj(c, reply);
            cJSON_Delete(reply);
            cJSON_Delete(msg);
        }
        close(c);
    }
}

static pid_t start_sysd(const char *mode)
{
    struct stat st;
    pid_t pid = fork();
    int i;

    if (pid == 0) {
        sysd_child(mode);
        _exit(0);
    }
    for (i = 0; i < 200 && stat(sock_path, &st) != 0; i++) {
        usleep(10000);
    }
    return pid;
}

static void stop_sysd(pid_t pid)
{
    if (pid > 0) {
        kill(pid, SIGTERM);
        waitpid(pid, NULL, 0);
    }
    unlink(sock_path);
}

/* Poll e for up to ms, until cond holds. */
static int poll_until(struct rift_engine *e, int (*cond)(const struct rift_engine *), int ms)
{
    int64_t end = now_ms() + ms;

    while (now_ms() < end) {
        rift_engine_poll(e, now_ms());
        if (cond(e)) {
            return 1;
        }
        usleep(10000);
    }
    return cond(e);
}

static int has_status(const struct rift_engine *e)
{
    return e->have_status;
}

static int switched(const struct rift_engine *e)
{
    return e->job == RIFT_ENGINE_JOB_DONE;
}

static int refused(const struct rift_engine *e)
{
    return e->job == RIFT_ENGINE_JOB_FAILED;
}

static int count_in_log(const char *method)
{
    FILE *f = fopen(log_path, "r");
    char line[128];
    int n = 0;

    if (!f) {
        return 0;
    }
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = '\0';
        n += strcmp(line, method) == 0;
    }
    fclose(f);
    return n;
}

int main(void)
{
    struct rift_engine e;
    pid_t pid;

    signal(SIGPIPE, SIG_IGN);
    if (!mkdtemp(run_dir)) {
        return 1;
    }
    setenv("POCKETOS_RUNTIME_DIR", run_dir, 1);
    snprintf(sock_path, sizeof(sock_path), "%s/sysd.sock", run_dir);
    snprintf(log_path, sizeof(log_path), "%s/methods", run_dir);

    /* ---- no sysd: MeshCore, as before there was a choice ---- */
    rift_engine_init(&e);
    rift_engine_poll(&e, now_ms());
    check("with no sysd, RIFT reads meshcored", strcmp(rift_engine_service(&e), "meshcored") == 0 && !e.have_status);
    check("and no switch can be asked", rift_engine_switch(&e, "umshno") != 0);
    rift_engine_close(&e);

    /* ---- an older sysd that has no mesh_engine ---- */
    pid = start_sysd("old");
    rift_engine_init(&e);
    poll_until(&e, has_status, 400);
    check("an older sysd's refusal leaves MeshCore", strcmp(rift_engine_service(&e), "meshcored") == 0 &&
                                                         !e.have_status);
    rift_engine_close(&e);
    stop_sysd(pid);

    /* ---- UMSHNO chosen ---- */
    unlink(log_path);
    pid = start_sysd("umshno");
    rift_engine_init(&e);
    check("sysd's word is read", poll_until(&e, has_status, 3000));
    check("UMSHNO chosen: RIFT reads umshnod", strcmp(rift_engine_service(&e), "umshnod") == 0 &&
                                                  strcmp(e.engine, "umshno") == 0);
    check("switching to the engine in force is not asked", rift_engine_switch(&e, "umshno") != 0);
    check("only the status was asked", count_in_log("mesh_engine.switch") == 0);
    /* sysd away and back: the last word stands meanwhile. */
    stop_sysd(pid);
    rift_engine_poll(&e, now_ms());
    check("with sysd gone, the engine last said stands", strcmp(rift_engine_service(&e), "umshnod") == 0);
    rift_engine_close(&e);

    /* ---- a switch asked and followed ---- */
    unlink(log_path);
    pid = start_sysd("switch");
    rift_engine_init(&e);
    poll_until(&e, has_status, 3000);
    check("MeshCore first", strcmp(rift_engine_service(&e), "meshcored") == 0);
    check("a switch to UMSHNO is asked", rift_engine_switch(&e, "umshno") == 0 && rift_engine_busy(&e));
    check("a second one is not, while the first runs", rift_engine_switch(&e, "umshno") != 0);
    check("the switch is followed to its end", poll_until(&e, switched, 15000));
    check("and RIFT then reads umshnod", strcmp(rift_engine_service(&e), "umshnod") == 0);
    check("exactly one mesh_engine.switch was written", count_in_log("mesh_engine.switch") == 1);
    rift_engine_close(&e);
    stop_sysd(pid);

    /* ---- a refusal, in sysd's words ---- */
    pid = start_sysd("refuse");
    rift_engine_init(&e);
    poll_until(&e, has_status, 3000);
    rift_engine_switch(&e, "umshno");
    check("a refused switch is said as failed", poll_until(&e, refused, 3000));
    check("in sysd's words", strstr(e.error, "not enabled") != NULL);
    check("with nothing changed", e.restored && strcmp(rift_engine_service(&e), "meshcored") == 0);
    rift_engine_close(&e);
    stop_sysd(pid);

    rmdir(run_dir);
    printf("rift_engine_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
