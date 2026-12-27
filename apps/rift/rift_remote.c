/*
 * What RIFT serves on the shell's socket (app.h ipc_*).
 *
 * Copyright (c) 2026 Doors authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_app.h"

#include "pocketipc/pocketipc.h"

#include <string.h>

/* rift.open, for a phone with Remote start (ADR-019 amendment 4): the shell
 * has opened the app before it asks, so there is nothing left to do. */
const char *const rift_ipc_opens[] = { "rift.open", NULL };

int rift_ipc_request(void *priv, const char *method, const cJSON *params, cJSON **result, const char **message)
{
    (void)params;
    if (strcmp(method, "rift.open") != 0) {
        *message = "unknown method";
        return POCKETIPC_ERR_UNKNOWN_METHOD;
    }
    if (!priv) {
        *message = "RIFT could not be opened";
        return POCKETIPC_ERR_BACKEND;
    }
    *result = cJSON_CreateObject();
    return 0;
}
