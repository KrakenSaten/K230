/*
 * SYSTEM's MESH PROTOCOL and UMSHNO RADIO panels (ADR-020).
 *
 *   MESH PROTOCOL  which engine RIFT runs on - MeshCore or UMSHNO - with the
 *                  other offered behind a confirmation whose default is to
 *                  stay; the switch's progress and how it ended, in sysd's
 *                  words (mesh_engine, rift_engine.h). Switching restarts no
 *                  part of Doors but the two mesh services, and transmits
 *                  nothing.
 *   UMSHNO RADIO   on UMSHNO only: the radio profile in force, and the
 *                  vetted profiles radiod's region allows, one chosen
 *                  behind a confirmation (mesh.set_radio). MeshCore's radio
 *                  is not changed here, as before.
 *
 * Nothing here is shown on an engine it does not belong to, and nothing is
 * approximated for it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef RIFT_ENGINE_VIEW_H
#define RIFT_ENGINE_VIEW_H

#include "rift_app.h"

void rift_engine_view_build(struct rift_app *app, lv_obj_t *parent);
void rift_engine_view_refresh(struct rift_app *app);
/* Cancel any confirmation. Touches no widget. */
void rift_engine_view_cancel(struct rift_app *app);
void rift_engine_view_destroy(struct rift_app *app);

#endif
