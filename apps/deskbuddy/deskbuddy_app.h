/*
 * DeskBuddy: what tests/deskbuddy_app_test.c may look at and do. The app
 * itself is registered with the shell as app_deskbuddy (deskbuddy_app.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DESKBUDDY_APP_H
#define DESKBUDDY_APP_H

#include "db_brain.h"
#include "db_card.h"
#include "db_day.h"
#include "lvgl.h"

const struct db_brain *deskbuddy_app_brain(void *priv);
/* The app's one timer, NULL once destroyed; for lifetime checks. */
lv_timer_t *deskbuddy_app_timer(void *priv);
/* Hand the app a vision event as a provider would, and let it act on it. */
void deskbuddy_app_inject(void *priv, enum db_vision_kind kind);
/* Run the app's timer body now (what LVGL would do when it falls due). */
void deskbuddy_app_pump(void *priv);

lv_obj_t *deskbuddy_app_mode_button(void *priv, enum db_mode mode);
lv_obj_t *deskbuddy_app_action_button(void *priv);   /* ARM / DISARM / SEEN IT */
lv_obj_t *deskbuddy_app_settings_button(void *priv);
lv_obj_t *deskbuddy_app_settings_panel(void *priv);
lv_obj_t *deskbuddy_app_toggle(void *priv, enum db_pref pref);
lv_obj_t *deskbuddy_app_settings_done(void *priv);
lv_obj_t *deskbuddy_app_face(void *priv);
lv_obj_t *deskbuddy_app_caption(void *priv);
lv_obj_t *deskbuddy_app_clock(void *priv);
/* 0 or 1: the eye as drawn now (its accent "white"). */
lv_obj_t *deskbuddy_app_eye(void *priv, int index);
/* How many times the eyes were restyled: a face that did not change must
 * not repaint. */
unsigned deskbuddy_app_face_paints(void *priv);
/* How many times the timer has run: the wake-up budget. */
unsigned deskbuddy_app_steps(void *priv);
/* Visit sounds started this open (db_sound.h). */
unsigned deskbuddy_app_sound_starts(void *priv);

/* Personality (Companion): FEED / GIVE, REST / WAKE, the snack, the mouth
 * and the group that holds the eyes and the mouth. */
lv_obj_t *deskbuddy_app_feed_button(void *priv);
lv_obj_t *deskbuddy_app_rest_button(void *priv);
lv_obj_t *deskbuddy_app_snack(void *priv);
lv_obj_t *deskbuddy_app_mouth(void *priv);
lv_obj_t *deskbuddy_app_character(void *priv);
/* The vision provider in use ("none", "pipeline", "mock"...), and how many
 * times one was started: touch and play must never start one. */
const char *deskbuddy_app_provider(void *priv);
unsigned deskbuddy_app_provider_starts(void *priv);
/* The provider is started now: the camera, only while the owner has it on. */
bool deskbuddy_app_provider_running(void *priv);
lv_obj_t *deskbuddy_app_note(void *priv);
/* The day: the card on screen, its widgets, the rules' own state (a test moves
 * the end of a session), the corner that names the camera, the two rows. */
enum db_day_card deskbuddy_app_card(void *priv);
struct db_card *deskbuddy_app_card_ui(void *priv);
struct db_day *deskbuddy_app_day(void *priv);
lv_obj_t *deskbuddy_app_corner(void *priv);
lv_obj_t *deskbuddy_app_day_row(void *priv, int index);
lv_obj_t *deskbuddy_app_focus_button(void *priv);
lv_obj_t *deskbuddy_app_watch_button(void *priv);
lv_obj_t *deskbuddy_app_length_button(void *priv);
lv_obj_t *deskbuddy_app_title(void *priv);
/* The hold the Vision pipeline is given (its cfg), in degrees. */
int deskbuddy_app_camera_hold(void *priv);

#endif
