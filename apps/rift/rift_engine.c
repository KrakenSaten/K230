/*
 * Which mesh engine RIFT runs on. See rift_engine.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_engine.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void rift_engine_init(struct rift_engine *e)
{
    if (!e) {
        return;
    }
    memset(e, 0, sizeof(*e));
    e->fd = -1;
    e->next_id = 1;
    e->backoff_ms = 500;
    snprintf(e->engine, sizeof(e->engine), "%s", RIFT_ENGINE_MESHCORE);
    snprintf(e->service, sizeof(e->service), "meshcored");
    pocketipc_reader_init(&e->reader);
}

const char *rift_engine_service(const struct rift_engine *e)
{
    return e && e->service[0] ? e->service : "meshcored";
}

const char *rift_engine_label(const char *engine)
{
    return engine && strcmp(engine, RIFT_ENGINE_UMSHNO) == 0 ? "UMSHNO" : "MeshCore";
}

int rift_engine_busy(const struct rift_engine *e)
{
    return e && (e->job == RIFT_ENGINE_JOB_ASKED || e->job == RIFT_ENGINE_JOB_RUNNING);
}

static void drop(struct rift_engine *e, int64_t now_ms)
{
    if (e->fd >= 0) {
        close(e->fd);
        e->fd = -1;
    }
    pocketipc_reader_free(&e->reader);
    pocketipc_reader_init(&e->reader);
    e->status_id = 0;
    if (e->switch_id) {
        /* Asked, and the answer will never come on this connection: what
         * sysd did is read from its status once it is back. */
        e->switch_id = 0;
        if (e->job == RIFT_ENGINE_JOB_ASKED) {
            e->job = RIFT_ENGINE_JOB_RUNNING;
        }
    }
    e->next_attempt_ms = now_ms + e->backoff_ms;
    if (e->backoff_ms < RIFT_ENGINE_BACKOFF_MAX_MS) {
        e->backoff_ms *= 2;
    }
    e->revision++;
}

static int write_request(struct rift_engine *e, const char *method, cJSON *params, int64_t now_ms)
{
    cJSON *msg = cJSON_CreateObject();
    int id = e->next_id++;
    int rc;

    if (e->next_id <= 0) {
        e->next_id = 1;
    }
    if (!msg) {
        cJSON_Delete(params);
        return -1;
    }
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", method);
    if (params) {
        cJSON_AddItemToObject(msg, "params", params);
    }
    rc = pocketipc_send(e->fd, msg);
    cJSON_Delete(msg);
    if (rc != 0) {
        drop(e, now_ms);
        return -1;
    }
    return id;
}

static void copy_word(char *out, size_t n, const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);

    if (cJSON_IsString(v) && v->valuestring) {
        snprintf(out, n, "%s", v->valuestring);
    }
}

static void apply_status(struct rift_engine *e, const cJSON *r)
{
    const cJSON *avail = cJSON_GetObjectItemCaseSensitive(r, "available");
    const cJSON *state = cJSON_GetObjectItemCaseSensitive(r, "state");
    const cJSON *to = cJSON_GetObjectItemCaseSensitive(r, "to");
    char engine[16] = "";
    char service[32] = "";

    copy_word(engine, sizeof(engine), r, "engine");
    copy_word(service, sizeof(service), r, "service");
    if (strcmp(engine, RIFT_ENGINE_MESHCORE) != 0 && strcmp(engine, RIFT_ENGINE_UMSHNO) != 0) {
        return; /* not a status this build reads */
    }
    if (strcmp(service, "meshcored") != 0 && strcmp(service, "umshnod") != 0) {
        snprintf(service, sizeof(service), "%s",
                 strcmp(engine, RIFT_ENGINE_UMSHNO) == 0 ? "umshnod" : "meshcored");
    }
    e->have_status = 1;
    snprintf(e->engine, sizeof(e->engine), "%s", engine);
    snprintf(e->service, sizeof(e->service), "%s", service);
    e->available_meshcore = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(avail, RIFT_ENGINE_MESHCORE));
    e->available_umshno = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(avail, RIFT_ENGINE_UMSHNO));
    e->meshcore_enabled = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(r, "meshcore_enabled"));
    /* Only a switch this RIFT asked for is followed: another client's
     * switch shows as the engine changing, which is all that is true here. */
    if (e->job == RIFT_ENGINE_JOB_ASKED || e->job == RIFT_ENGINE_JOB_RUNNING) {
        int same = cJSON_IsString(to) && strcmp(to->valuestring, e->job_to) == 0;

        if (cJSON_IsString(state) && strcmp(state->valuestring, "running") == 0) {
            e->job = RIFT_ENGINE_JOB_RUNNING;
        } else if (same && cJSON_IsString(state) && strcmp(state->valuestring, "done") == 0) {
            e->job = RIFT_ENGINE_JOB_DONE;
        } else if (same && cJSON_IsString(state) && strcmp(state->valuestring, "failed") == 0) {
            e->job = RIFT_ENGINE_JOB_FAILED;
            copy_word(e->error, sizeof(e->error), r, "error");
            e->restored = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(r, "restored"));
        }
    }
    e->revision++;
}

static void dispatch(struct rift_engine *e, const cJSON *msg)
{
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(msg, "id");
    const cJSON *result = cJSON_GetObjectItemCaseSensitive(msg, "result");
    const cJSON *error = cJSON_GetObjectItemCaseSensitive(msg, "error");
    int n;

    if (!cJSON_IsNumber(id)) {
        return; /* sysd sends this client no events */
    }
    n = (int)id->valuedouble;
    if (n == e->status_id) {
        e->status_id = 0;
        if (cJSON_IsObject(result)) {
            apply_status(e, result);
        }
        /* An error: an older sysd with no mesh_engine. MeshCore it is. */
        return;
    }
    if (n == e->switch_id) {
        e->switch_id = 0;
        if (cJSON_IsObject(result)) {
            e->job = RIFT_ENGINE_JOB_RUNNING;
            apply_status(e, result);
        } else {
            const cJSON *m = cJSON_IsObject(error) ? cJSON_GetObjectItemCaseSensitive(error, "message") : NULL;

            e->job = RIFT_ENGINE_JOB_FAILED;
            e->restored = 1; /* refused before anything changed */
            snprintf(e->error, sizeof(e->error), "%s",
                     cJSON_IsString(m) ? m->valuestring : "sysd refused the switch");
        }
        e->next_status_ms = 0;
        e->revision++;
    }
}

static void read_all(struct rift_engine *e, int64_t now_ms)
{
    uint8_t buf[2048];
    int frames = 0;

    while (frames < 16) {
        ssize_t r;
        int bad = 0;
        cJSON *msg;

        while ((msg = pocketipc_reader_next(&e->reader, &bad)) != NULL) {
            frames++;
            dispatch(e, msg);
            cJSON_Delete(msg);
        }
        if (bad) {
            drop(e, now_ms);
            return;
        }
        r = read(e->fd, buf, sizeof(buf));
        if (r > 0) {
            if (pocketipc_reader_feed(&e->reader, buf, (size_t)r) != 0) {
                drop(e, now_ms);
                return;
            }
            continue;
        }
        if (r < 0 && errno == EINTR) {
            continue;
        }
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        }
        drop(e, now_ms);
        return;
    }
}

void rift_engine_poll(struct rift_engine *e, int64_t now_ms)
{
    if (!e) {
        return;
    }
    if (e->fd < 0) {
        if (now_ms < e->next_attempt_ms) {
            return;
        }
        e->fd = pocketipc_connect_timeout(RIFT_ENGINE_SERVICE, RIFT_ENGINE_CONNECT_MS);
        if (e->fd < 0) {
            e->next_attempt_ms = now_ms + e->backoff_ms;
            if (e->backoff_ms < RIFT_ENGINE_BACKOFF_MAX_MS) {
                e->backoff_ms *= 2;
            }
            return;
        }
        e->backoff_ms = 500;
        e->next_status_ms = 0;
    }
    read_all(e, now_ms);
    if (e->fd < 0) {
        return;
    }
    if (!e->status_id && now_ms >= e->next_status_ms) {
        int id = write_request(e, "mesh_engine.status", NULL, now_ms);

        if (id > 0) {
            e->status_id = id;
            e->next_status_ms = now_ms + (rift_engine_busy(e) ? RIFT_ENGINE_FAST_MS : RIFT_ENGINE_PERIOD_MS);
        }
    }
}

int rift_engine_switch(struct rift_engine *e, const char *engine)
{
    cJSON *params;
    int id;

    if (!e || e->fd < 0 || rift_engine_busy(e) || !engine ||
        (strcmp(engine, RIFT_ENGINE_MESHCORE) != 0 && strcmp(engine, RIFT_ENGINE_UMSHNO) != 0) ||
        (e->have_status && strcmp(engine, e->engine) == 0)) {
        return -1;
    }
    params = cJSON_CreateObject();
    if (!params) {
        return -1;
    }
    cJSON_AddStringToObject(params, "engine", engine);
    id = write_request(e, "mesh_engine.switch", params, 0);
    if (id <= 0) {
        return -1;
    }
    e->switch_id = id;
    e->job = RIFT_ENGINE_JOB_ASKED;
    snprintf(e->job_to, sizeof(e->job_to), "%s", engine);
    e->error[0] = '\0';
    e->restored = 0;
    e->revision++;
    return 0;
}

void rift_engine_close(struct rift_engine *e)
{
    if (!e) {
        return;
    }
    if (e->fd >= 0) {
        close(e->fd);
        e->fd = -1;
    }
    pocketipc_reader_free(&e->reader);
    pocketipc_reader_init(&e->reader);
}
