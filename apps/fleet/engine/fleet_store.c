/*
 * PocketFleet save file. See fleet_store.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "fleet_store.h"

#include "fleet_save.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define STORE_PATH_MAX 512

static char dir_buf[STORE_PATH_MAX];
static char path_buf[STORE_PATH_MAX + 32];

const char *fleet_store_dir(void)
{
    const char *base = getenv("POCKETOS_STATE_DIR");

    snprintf(dir_buf, sizeof(dir_buf), "%s/%s",
             (base && *base) ? base : FLEET_STORE_DEFAULT_DIR, FLEET_STORE_SUBDIR);
    return dir_buf;
}

const char *fleet_store_path(void)
{
    snprintf(path_buf, sizeof(path_buf), "%s/%s", fleet_store_dir(), FLEET_STORE_FILE);
    return path_buf;
}

/* Create every missing component of the save directory. Best effort: a
 * failure here surfaces as a failed write, which the caller already
 * tolerates. */
static void make_dirs(const char *dir)
{
    char work[STORE_PATH_MAX];
    size_t i;

    snprintf(work, sizeof(work), "%s", dir);
    for (i = 1; work[i]; i++) {
        if (work[i] != '/') {
            continue;
        }
        work[i] = '\0';
        mkdir(work, 0755);
        work[i] = '/';
    }
    mkdir(work, 0755);
}

int fleet_store_save(const struct fleet_game *game)
{
    uint8_t blob[FLEET_SAVE_SIZE];
    char tmp[sizeof(path_buf) + 8];
    const char *path;
    FILE *f;
    int written;

    if (!game) {
        return -1;
    }
    written = fleet_save_encode(game, blob, sizeof(blob));
    if (written < 0) {
        return -1;
    }
    make_dirs(fleet_store_dir());
    path = fleet_store_path();
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = fopen(tmp, "wb");
    if (!f) {
        return -1;
    }
    if (fwrite(blob, 1, (size_t)written, f) != (size_t)written ||
        fflush(f) != 0 || fsync(fileno(f)) != 0) {
        fclose(f);
        unlink(tmp);
        return -1;
    }
    fclose(f);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int fleet_store_load(struct fleet_game *game)
{
    uint8_t blob[FLEET_SAVE_SIZE + 1];
    FILE *f;
    size_t got;

    if (!game) {
        return -1;
    }
    f = fopen(fleet_store_path(), "rb");
    if (!f) {
        return errno == ENOENT ? 1 : -1;
    }
    got = fread(blob, 1, sizeof(blob), f);
    fclose(f);
    /* A save is exactly FLEET_SAVE_SIZE bytes; anything else is truncated,
     * padded or from another version. */
    if (got != FLEET_SAVE_SIZE) {
        return -1;
    }
    return fleet_save_decode(game, blob, got);
}

int fleet_store_clear(void)
{
    if (unlink(fleet_store_path()) == 0 || errno == ENOENT) {
        return 0;
    }
    return -1;
}

int fleet_store_has_save(void)
{
    struct fleet_game probe;

    return fleet_store_load(&probe) == 0;
}

/* ---- multiplayer --------------------------------------------------------- */

static char match_buf[FLEET_STORE_TRANSPORT_COUNT][STORE_PATH_MAX + 32];

/* The one place a transport becomes a file name (ADR-018, point 3). */
static const char *match_file(enum fleet_store_transport t)
{
    switch (t) {
    case FLEET_STORE_MESH:
        return FLEET_STORE_MATCH_FILE;
    case FLEET_STORE_LAN:
        return FLEET_STORE_MATCH_LAN_FILE;
    default:
        return NULL;
    }
}

const char *fleet_store_match_path_for(enum fleet_store_transport t)
{
    const char *file = match_file(t);

    if (!file) {
        return NULL;
    }
    snprintf(match_buf[t], sizeof(match_buf[t]), "%s/%s", fleet_store_dir(), file);
    return match_buf[t];
}

const char *fleet_store_match_path(void)
{
    return fleet_store_match_path_for(FLEET_STORE_MESH);
}

static int stale_path(enum fleet_store_transport t, char *out, size_t n)
{
    const char *file = match_file(t);

    return file && snprintf(out, n, "%s/%s.stale", fleet_store_dir(), file) < (int)n ? 0 : -1;
}

/* Where a match save names the identity it was written under: after its
 * magic and version (apps/fleet/net/fleet_match_save.c). The store reads
 * these bytes to tell one save from another and for nothing else. */
#define SAVE_KEY_AT 6
#define SAVE_KEY_LEN 32

static int save_key(enum fleet_store_transport t, uint8_t key[SAVE_KEY_LEN])
{
    const char *target = fleet_store_match_path_for(t);
    uint8_t head[SAVE_KEY_AT + SAVE_KEY_LEN];
    FILE *f = target ? fopen(target, "rb") : NULL;
    size_t got;

    if (!f) {
        return -1;
    }
    got = fread(head, 1, sizeof(head), f);
    fclose(f);
    if (got != sizeof(head)) {
        return -1;
    }
    memcpy(key, head + SAVE_KEY_AT, SAVE_KEY_LEN);
    return 0;
}

int fleet_store_match_stale(enum fleet_store_transport t)
{
    char path[sizeof(match_buf[0]) + 8];
    uint8_t marked[SAVE_KEY_LEN + 1];
    uint8_t key[SAVE_KEY_LEN];
    FILE *f;
    size_t got;

    if (stale_path(t, path, sizeof(path)) != 0) {
        return 0;
    }
    f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    got = fread(marked, 1, sizeof(marked), f);
    fclose(f);
    return got == SAVE_KEY_LEN && save_key(t, key) == 0 && memcmp(marked, key, SAVE_KEY_LEN) == 0;
}

int fleet_store_match_set_stale(enum fleet_store_transport t, int stale)
{
    char path[sizeof(match_buf[0]) + 8];
    uint8_t key[SAVE_KEY_LEN];
    FILE *f;
    int ok;

    if (stale_path(t, path, sizeof(path)) != 0) {
        return -1;
    }
    if (!stale) {
        return unlink(path) == 0 || errno == ENOENT ? 0 : -1;
    }
    if (save_key(t, key) != 0) {
        return -1;
    }
    f = fopen(path, "wb");
    if (!f) {
        return -1;
    }
    ok = fwrite(key, 1, sizeof(key), f) == sizeof(key);
    if (fclose(f) != 0 || !ok) {
        unlink(path);
        return -1;
    }
    return 0;
}

int fleet_store_match_save(const uint8_t *blob, size_t n)
{
    return fleet_store_match_save_for(FLEET_STORE_MESH, blob, n);
}

int fleet_store_match_load(uint8_t *buf, size_t max)
{
    return fleet_store_match_load_for(FLEET_STORE_MESH, buf, max);
}

int fleet_store_match_save_for(enum fleet_store_transport t, const uint8_t *blob, size_t n)
{
    const char *target = fleet_store_match_path_for(t);
    char path[sizeof(match_buf[0])];
    char tmp[sizeof(match_buf[0]) + 8];
    FILE *f;
    int fd;
    int dir;
    int rc;

    if (!target || !blob || n == 0) {
        return -1;
    }
    make_dirs(fleet_store_dir());
    snprintf(path, sizeof(path), "%s", target);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    /* Private whatever the umask: the match holds our own fleet and its salt,
     * which the opponent must not learn before the reveal. fchmod also covers
     * a temporary file left behind with another mode, which O_TRUNC keeps. */
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -1;
    }
    if (fchmod(fd, 0600) != 0 || !(f = fdopen(fd, "wb"))) {
        close(fd);
        unlink(tmp);
        return -1;
    }
    if (fwrite(blob, 1, n, f) != n || fflush(f) != 0 || fsync(fileno(f)) != 0) {
        fclose(f);
        unlink(tmp);
        return -1;
    }
    fclose(f);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    /* The rename is only durable once the directory entry is. */
    dir = open(fleet_store_dir(), O_RDONLY | O_DIRECTORY);
    if (dir < 0) {
        return -1;
    }
    rc = fsync(dir);
    close(dir);
    return rc == 0 ? 0 : -1;
}

int fleet_store_match_load_for(enum fleet_store_transport t, uint8_t *buf, size_t max)
{
    const char *target = fleet_store_match_path_for(t);
    FILE *f;
    size_t got;

    if (!target || !buf || max == 0) {
        return -1;
    }
    f = fopen(target, "rb");
    if (!f) {
        return errno == ENOENT ? 0 : -1;
    }
    got = fread(buf, 1, max, f);
    if (ferror(f) || (got == max && fgetc(f) != EOF)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return (int)got;
}

/* ---- preferences -------------------------------------------------------- */

void fleet_store_prefs_defaults(struct fleet_prefs *p)
{
    if (p) {
        p->sound = 1;
        p->auto_deploy = 1;
    }
}

int fleet_store_prefs_load(struct fleet_prefs *p)
{
    char path[sizeof(path_buf)];
    char line[64];
    FILE *f;

    if (!p) {
        return -1;
    }
    fleet_store_prefs_defaults(p);
    snprintf(path, sizeof(path), "%s/%s", fleet_store_dir(), FLEET_STORE_PREFS_FILE);
    f = fopen(path, "r");
    if (!f) {
        return errno == ENOENT ? 1 : -1;
    }
    /* key=0|1 lines. A line this build does not know is another build's and
     * is skipped; a value that is neither is the default. */
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "sound=", 6) == 0 && (line[6] == '0' || line[6] == '1')) {
            p->sound = (uint8_t)(line[6] == '1');
        } else if (strncmp(line, "auto_deploy=", 12) == 0 && (line[12] == '0' || line[12] == '1')) {
            p->auto_deploy = (uint8_t)(line[12] == '1');
        }
    }
    fclose(f);
    return 0;
}

int fleet_store_prefs_save(const struct fleet_prefs *p)
{
    char path[sizeof(path_buf)];
    char tmp[sizeof(path_buf) + 8];
    FILE *f;

    if (!p) {
        return -1;
    }
    make_dirs(fleet_store_dir());
    snprintf(path, sizeof(path), "%s/%s", fleet_store_dir(), FLEET_STORE_PREFS_FILE);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = fopen(tmp, "w");
    if (!f) {
        return -1;
    }
    if (fprintf(f, "sound=%d\nauto_deploy=%d\n", p->sound ? 1 : 0, p->auto_deploy ? 1 : 0) < 0 ||
        fflush(f) != 0) {
        fclose(f);
        unlink(tmp);
        return -1;
    }
    fclose(f);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}
