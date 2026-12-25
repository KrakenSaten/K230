/*
 * DeskBuddy's preferences. See db_prefs.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "db_prefs.h"

#include <stdio.h>
#include <string.h>

#define LINE_MAX_LEN 128

static const char *const keys[DB_PREF_TOGGLE_COUNT] = { "companion",   "camera",            "guard",
                                                        "guard_sound", "night",             "owner_recognition",
                                                        "greeting",    "idle_animation",    "day_alarm",
                                                        "day_mail",    "breaks",            "quiet" };
/* The visit sound is Guard's alone, and its label says so. */
static const char *const labels[DB_PREF_TOGGLE_COUNT] = { "Companion mode",    "Camera",
                                                          "Desk guard",        "Visit sound \xC2\xB7 Guard",
                                                          "Night mode",        "Owner recognition",
                                                          "Greeting",          "Idle animation",
                                                          "Next alarm",        "RIFT mail",
                                                          "Break reminders",   "Quiet 22:00 to 07:00" };
static const char *const modes[DB_MODE_COUNT] = { "companion", "guard", "night" };

static const char *const voices[DB_VOICE_MODE_COUNT] = { "off", "touch", "all" };

#define KEY_ARMED "guard_armed"
#define KEY_MODE "mode"
#define KEY_FOCUS "focus_min"

static const int focus_lengths[] = { 15, 25, 45, 60 };
#define FOCUS_LENGTHS ((int)(sizeof(focus_lengths) / sizeof(focus_lengths[0])))
#define FOCUS_DEFAULT 25

void db_prefs_defaults(struct db_prefs *p)
{
    int k;

    if (!p) {
        return;
    }
    memset(p, 0, sizeof(*p));
    for (k = 0; k < DB_PREF_TOGGLE_COUNT; k++) {
        p->on[k] = true;
    }
    /* What starts off: a device that makes a noise nobody asked for is a
     * surprise, not a guard; one that looks at the room unasked is worse;
     * and a nudge is only kind to who wants one. */
    p->on[DB_PREF_GUARD_SOUND] = false;
    p->on[DB_PREF_CAMERA] = false;
    p->on[DB_PREF_BREAKS] = false;
    p->focus_min = FOCUS_DEFAULT;
    p->guard_armed = false;
    p->mode = DB_MODE_COMPANION;
}

int db_prefs_next_focus(int minutes)
{
    int k;

    for (k = 0; k < FOCUS_LENGTHS; k++) {
        if (focus_lengths[k] > minutes) {
            return focus_lengths[k];
        }
    }
    return focus_lengths[0];
}

const char *db_pref_key(enum db_pref pref)
{
    return ((int)pref >= 0 && pref < DB_PREF_TOGGLE_COUNT) ? keys[pref] : "?";
}

const char *db_pref_label(enum db_pref pref)
{
    return ((int)pref >= 0 && pref < DB_PREF_TOGGLE_COUNT) ? labels[pref] : "?";
}

const char *db_mode_name(enum db_mode mode)
{
    return ((int)mode >= 0 && mode < DB_MODE_COUNT) ? modes[mode] : "?";
}

bool db_prefs_mode_allowed(const struct db_prefs *p, enum db_mode mode)
{
    if (!p) {
        return false;
    }
    switch (mode) {
    case DB_MODE_COMPANION:
        return p->on[DB_PREF_COMPANION];
    case DB_MODE_GUARD:
        return p->on[DB_PREF_GUARD];
    case DB_MODE_NIGHT:
        return p->on[DB_PREF_NIGHT];
    default:
        return false;
    }
}

enum db_mode db_prefs_resolve_mode(const struct db_prefs *p, enum db_mode wish)
{
    int m;

    if (db_prefs_mode_allowed(p, wish)) {
        return wish;
    }
    for (m = 0; m < DB_MODE_COUNT; m++) {
        if (db_prefs_mode_allowed(p, (enum db_mode)m)) {
            return (enum db_mode)m;
        }
    }
    return DB_MODE_COMPANION;
}

static void trim(char **s)
{
    char *end;

    while (**s == ' ' || **s == '\t') {
        (*s)++;
    }
    for (end = *s + strlen(*s); end > *s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'); end--) {
        end[-1] = '\0';
    }
}

static int parse_bool(const char *value, bool *out)
{
    if (strcmp(value, "0") == 0 || strcmp(value, "1") == 0) {
        *out = value[0] == '1';
        return 0;
    }
    return 1;
}

static int parse_line(struct db_prefs *p, char *line)
{
    char *eq = strchr(line, '=');
    char *key = line;
    char *value;
    int k;

    while (*key == ' ' || *key == '\t') {
        key++;
    }
    if (!eq || *key == '#' || *key == '\0') {
        return 0;
    }
    *eq = '\0';
    value = eq + 1;
    trim(&key);
    trim(&value);
    for (k = 0; k < DB_PREF_TOGGLE_COUNT; k++) {
        if (strcmp(key, keys[k]) == 0) {
            return parse_bool(value, &p->on[k]);
        }
    }
    if (strcmp(key, "sound") == 0) {
        for (k = 0; k < DB_VOICE_MODE_COUNT; k++) {
            if (strcmp(value, voices[k]) == 0) {
                p->voice = (enum db_voice_mode)k;
                return 0;
            }
        }
        return 1;
    }
    if (strcmp(key, KEY_FOCUS) == 0) {
        for (k = 0; k < FOCUS_LENGTHS; k++) {
            char want[8];

            snprintf(want, sizeof(want), "%d", focus_lengths[k]);
            if (strcmp(value, want) == 0) {
                p->focus_min = focus_lengths[k];
                return 0;
            }
        }
        return 1;
    }
    if (strcmp(key, KEY_ARMED) == 0) {
        return parse_bool(value, &p->guard_armed);
    }
    if (strcmp(key, KEY_MODE) == 0) {
        for (k = 0; k < DB_MODE_COUNT; k++) {
            if (strcmp(value, modes[k]) == 0) {
                p->mode = (enum db_mode)k;
                return 0;
            }
        }
        return 1;
    }
    return 0;
}

int db_prefs_parse(struct db_prefs *p, const char *text)
{
    int bad = 0;

    while (p && text && *text) {
        char line[LINE_MAX_LEN];
        size_t n = strcspn(text, "\n");

        if (n < sizeof(line)) {
            memcpy(line, text, n);
            line[n] = '\0';
            bad += parse_line(p, line);
        }
        text += n;
        if (*text == '\n') {
            text++;
        }
    }
    return bad;
}

int db_prefs_format(const struct db_prefs *p, char *out, size_t out_len)
{
    size_t used;
    int n;
    int k;

    if (!p || !out || (unsigned)p->voice >= DB_VOICE_MODE_COUNT) {
        return -1;
    }
    n = snprintf(out, out_len, "# DeskBuddy preferences. Written by DeskBuddy; see docs/apps/DESKBUDDY.md.\n");
    if (n < 0 || (size_t)n >= out_len) {
        return -1;
    }
    used = (size_t)n;
    for (k = 0; k < DB_PREF_TOGGLE_COUNT; k++) {
        n = snprintf(out + used, out_len - used, "%s=%d\n", keys[k], p->on[k] ? 1 : 0);
        if (n < 0 || (size_t)n >= out_len - used) {
            return -1;
        }
        used += (size_t)n;
    }
    n = snprintf(out + used, out_len - used, "sound=%s\n%s=%d\n%s=%d\n%s=%s\n", voices[p->voice], KEY_FOCUS,
                 p->focus_min, KEY_ARMED, p->guard_armed ? 1 : 0, KEY_MODE,
                 db_mode_name(p->mode));
    if (n < 0 || (size_t)n >= out_len - used) {
        return -1;
    }
    return (int)(used + (size_t)n);
}
