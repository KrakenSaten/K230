/*
 * What RetroAmp remembers. See mp3_prefs.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "mp3_prefs.h"

#include "pocketpaths.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int state_path(char *out, size_t n, const char *name, int tmp)
{
    int w = snprintf(out, n, "%s/mp3/%s%s", pocketos_state_dir(), name, tmp ? ".tmp" : "");

    return w < 0 || (size_t)w >= n ? -1 : 0;
}

static void chomp(char *s)
{
    size_t l = strlen(s);

    while (l > 0 && (s[l - 1] == '\n' || s[l - 1] == '\r')) {
        s[--l] = '\0';
    }
}

/* An id is a short lower-case word; anything else reads as the default. */
static void take_id(char *dst, const char *src)
{
    size_t i;

    dst[0] = '\0';
    for (i = 0; src[i]; i++) {
        if (i + 1 >= MP3_PREF_ID_MAX || !((src[i] >= 'a' && src[i] <= 'z') || (src[i] >= '0' && src[i] <= '9') ||
                                          src[i] == '_' || src[i] == '-')) {
            dst[0] = '\0';
            return;
        }
        dst[i] = src[i];
        dst[i + 1] = '\0';
    }
}

static FILE *open_tmp(const char *name, char *tmp, size_t n)
{
    char folder[MP3_PATH_MAX + 32];

    if (state_path(tmp, n, name, 1) != 0) {
        return NULL;
    }
    snprintf(folder, sizeof(folder), "%s/mp3", pocketos_state_dir());
    if (pocketos_mkdir_p(folder, 0700) != 0) {
        return NULL;
    }
    return fopen(tmp, "w");
}

static int commit(FILE *f, int ok, const char *name, const char *tmp)
{
    char path[MP3_PATH_MAX + 32];

    ok = fclose(f) == 0 && ok;
    if (!ok || state_path(path, sizeof(path), name, 0) != 0 || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

void mp3_prefs_load(struct mp3_prefs *p)
{
    char path[MP3_PATH_MAX + 32];
    char line[96];
    FILE *f;

    memset(p, 0, sizeof(*p));
    p->vis_auto = 1;
    if (state_path(path, sizeof(path), "prefs", 0) != 0 || !(f = fopen(path, "r"))) {
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        char *v = strchr(line, ' ');

        chomp(line);
        if (!v) {
            continue;
        }
        *v++ = '\0';
        if (strcmp(line, "skin") == 0) {
            take_id(p->skin, v);
        } else if (strcmp(line, "vis") == 0) {
            take_id(p->vis, v);
        } else if (strcmp(line, "shuffle") == 0) {
            p->shuffle = strcmp(v, "1") == 0;
        } else if (strcmp(line, "repeat") == 0) {
            p->repeat = strcmp(v, "all") == 0 ? MP3_REPEAT_ALL : strcmp(v, "one") == 0 ? MP3_REPEAT_ONE
                                                                                      : MP3_REPEAT_OFF;
        } else if (strcmp(line, "remaining") == 0) {
            p->remaining = strcmp(v, "1") == 0;
        } else if (strcmp(line, "vis_auto") == 0) {
            p->vis_auto = strcmp(v, "0") != 0;
        }
    }
    fclose(f);
}

int mp3_prefs_save(const struct mp3_prefs *p)
{
    static const char *const repeat[MP3_REPEAT_COUNT] = { "off", "all", "one" };
    char tmp[MP3_PATH_MAX + 32];
    FILE *f = open_tmp("prefs", tmp, sizeof(tmp));
    int ok;

    if (!f) {
        return -1;
    }
    ok = fprintf(f, "skin %s\nvis %s\nshuffle %d\nrepeat %s\nremaining %d\nvis_auto %d\n", p->skin, p->vis,
                 p->shuffle ? 1 : 0, repeat[p->repeat < MP3_REPEAT_COUNT ? p->repeat : 0], p->remaining ? 1 : 0,
                 p->vis_auto ? 1 : 0) > 0;
    return commit(f, ok, "prefs", tmp);
}

int mp3_resume_load(struct mp3_resume *r)
{
    char path[MP3_PATH_MAX + 32];
    char num[32];
    FILE *f;
    int ok;

    memset(r, 0, sizeof(*r));
    if (state_path(path, sizeof(path), "resume", 0) != 0 || !(f = fopen(path, "r"))) {
        return -1;
    }
    ok = fgets(r->dir, sizeof(r->dir), f) != NULL && fgets(r->name, sizeof(r->name), f) != NULL &&
         fgets(num, sizeof(num), f) != NULL;
    fclose(f);
    if (!ok) {
        return -1;
    }
    chomp(r->dir);
    chomp(r->name);
    r->pos_ms = strtoll(num, NULL, 10);
    if (r->pos_ms < 0 || r->pos_ms > 1000LL * 3600 * 48) {
        r->pos_ms = 0;
    }
    return r->dir[0] == '/' && r->name[0] && !strchr(r->name, '/') ? 0 : -1;
}

int mp3_resume_save(const char *dir, const char *name, int64_t pos_ms)
{
    char tmp[MP3_PATH_MAX + 32];
    FILE *f;
    int ok;

    if (strchr(dir, '\n') || strchr(name, '\n')) {
        return -1;
    }
    f = open_tmp("resume", tmp, sizeof(tmp));
    if (!f) {
        return -1;
    }
    ok = fprintf(f, "%s\n%s\n%" PRId64 "\n", dir, name, pos_ms < 0 ? 0 : pos_ms) > 0;
    return commit(f, ok, "resume", tmp);
}
