/*
 * RetroAmp's screen, as far as anything outside it may look: the parts by
 * name and what they show. RetroAmp draws itself (mp3_draw.h), so there are
 * no labels to read; the app test (tests/mp3_app_test.c) finds its targets
 * and checks its words through this.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETMP3_APP_H
#define POCKETMP3_APP_H

#include "mp3_view.h"

#include "lvgl.h"

/* "lcd", "clock", "vis", "seek", "prev", "play", "stop", "next", "volume",
 * "shuffle", "repeat", "vismode", "skin", "list", "up", "fs_vis", "fs_prev",
 * "fs_next", "fs_auto", "fs_play", "fs_close". NULL for any other name. */
lv_obj_t *mp3_app_part(void *priv, const char *name);
/* The row of the list that shows the entry of that file or folder name. */
lv_obj_t *mp3_app_row(void *priv, const char *name);
/* What the screen shows now. */
const struct mp3_view *mp3_app_view(void *priv);
const struct mp3_ctl *mp3_app_ctl(void *priv);
/* The visualisation shown ("spectrum", ...), the skin ("classic", ...), and
 * whether the visualisation has the whole screen. */
const char *mp3_app_vis(void *priv);
const char *mp3_app_skin(void *priv);
int mp3_app_fullscreen(void *priv);
/* The tallest spectrum band on screen now, 0..1: whether the picture moves. */
float mp3_app_vis_level(void *priv);

#endif
