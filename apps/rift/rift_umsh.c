/*
 * What RIFT knows that only the UMSHNO engine says: which engine answers,
 * and UMSHNO's radio profiles (mesh.radio, docs/services/UMSHNOD.md). The
 * model's third translation unit, over the same struct (rift_model.h). No
 * LVGL.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_model.h"

#include "rift_format.h"
#include "rift_json.h"

#include <stdio.h>
#include <string.h>

const char *rift_model_service(const struct rift_model *m)
{
    return m && m->service[0] ? m->service : "meshcored";
}

int rift_model_is_umsh(const struct rift_model *m)
{
    return m && strcmp(m->protocol, "umsh") == 0;
}

static int int_of(const cJSON *o, const char *key, int fallback)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);

    return cJSON_IsNumber(v) ? (int)v->valuedouble : fallback;
}

int rift_model_apply_umsh_radio(struct rift_model *m, const cJSON *result)
{
    const cJSON *settings;
    const cJSON *profiles;
    const cJSON *p;
    struct rift_umsh_radio r;

    if (!m || !cJSON_IsObject(result)) {
        return -1;
    }
    settings = cJSON_GetObjectItemCaseSensitive(result, "settings");
    profiles = cJSON_GetObjectItemCaseSensitive(result, "profiles");
    if (!cJSON_IsObject(settings) || !cJSON_IsArray(profiles)) {
        return -1;
    }
    memset(&r, 0, sizeof(r));
    r.have = 1;
    r.enabled = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(settings, "enabled"));
    r.current = int_of(settings, "profile", -1);
    r.freq_khz = (unsigned)int_of(settings, "frequency_khz", 0);
    r.bw_hz = (unsigned)int_of(settings, "bandwidth_hz", 0);
    r.sf = int_of(settings, "spreading_factor", 0);
    r.cr = int_of(settings, "coding_rate", 0);
    r.tx_power_dbm = int_of(settings, "tx_power_dbm", 0);
    cJSON_ArrayForEach (p, profiles) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(p, "id");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(p, "name");
        struct rift_umsh_profile *q;

        if (r.count >= RIFT_UMSH_PROFILES_MAX) {
            break;
        }
        if (!cJSON_IsString(id) || !cJSON_IsString(name)) {
            return -1;
        }
        q = &r.profiles[r.count++];
        snprintf(q->id, sizeof(q->id), "%s", id->valuestring);
        rift_utf8_copy(q->name, sizeof(q->name), name->valuestring);
        q->freq_khz = (unsigned)int_of(p, "frequency_khz", 0);
        q->bw_hz = (unsigned)int_of(p, "bandwidth_hz", 0);
        q->sf = int_of(p, "spreading_factor", 0);
        q->allowed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(p, "allowed"));
    }
    if (r.current >= r.count) {
        r.current = -1;
    }
    m->umsh_radio = r;
    return 0;
}
