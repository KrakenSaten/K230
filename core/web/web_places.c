/*
 * History, settings and small files. See web_places.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "web/web_places.h"

#include "pocketpaths.h"
#include "web/web_url.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define VISITS_HEADER "doors-browser-history 1"
#define PREFS_HEADER "doors-browser-prefs 1"

/* ---- files ------------------------------------------------------------------------ */

enum web_file_read web_file_read(const char *path, size_t max, char **out, size_t *len)
{
    struct stat st;
    char *buf;
    size_t have = 0;
    ssize_t got;
    int fd;

    *out = NULL;
    if (len) {
        *len = 0;
    }
    fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        return errno == ENOENT ? WEB_FILE_MISSING : errno == ELOOP ? WEB_FILE_BAD : WEB_FILE_UNREADABLE;
    }
    if (fstat(fd, &st) != 0) {
        close(fd);
        return WEB_FILE_UNREADABLE;
    }
    if (!S_ISREG(st.st_mode) || st.st_size > (off_t)max) {
        close(fd);
        return WEB_FILE_BAD;
    }
    buf = malloc(max + 1);
    if (!buf) {
        close(fd);
        return WEB_FILE_UNREADABLE;
    }
    while (have < max && (got = read(fd, buf + have, max - have)) != 0) {
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            close(fd);
            free(buf);
            return WEB_FILE_UNREADABLE; /* half a file is not the file */
        }
        have += (size_t)got;
    }
    close(fd);
    buf[have] = '\0';
    if (memchr(buf, '\0', have)) {
        free(buf);
        return WEB_FILE_BAD;
    }
    *out = buf;
    if (len) {
        *len = have;
    }
    return WEB_FILE_OK;
}

int web_file_write(const char *path, const char *data, size_t len)
{
    char dir[POCKETOS_PATH_MAX];
    char tmp[POCKETOS_PATH_MAX + 8];
    char *slash;
    int saved;
    int fd;

    web_copy(dir, sizeof(dir), path);
    slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        if (pocketos_mkdir_p(dir, 0700) != 0) {
            return -1;
        }
        chmod(dir, 0700);
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    unlink(tmp);
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -1;
    }
    if (fchmod(fd, 0600) != 0) {
        goto fail;
    }
    while (len > 0) {
        ssize_t w = write(fd, data, len);

        if (w < 0) {
            if (errno == EINTR) {
                continue;
            }
            goto fail;
        }
        data += w;
        len -= (size_t)w;
    }
    if (fsync(fd) != 0) {
        goto fail;
    }
    if (close(fd) != 0 || rename(tmp, path) != 0) {
        saved = errno;
        unlink(tmp);
        errno = saved;
        return -1;
    }
    return 0;
fail:
    saved = errno;
    close(fd);
    unlink(tmp);
    errno = saved;
    return -1;
}

long web_file_age(const char *path)
{
    struct stat st;
    time_t now = time(NULL);

    if (!path || lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    return now > st.st_mtime ? (long)(now - st.st_mtime) : 0;
}

void web_file_remove(const char *path)
{
    if (path && *path) {
        unlink(path);
    }
}

/* ---- text ------------------------------------------------------------------------- */

static int low(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

bool web_text_has(const char *hay, const char *needle)
{
    size_t n = needle ? strlen(needle) : 0;
    size_t i;

    if (n == 0) {
        return true;
    }
    if (!hay) {
        return false;
    }
    for (i = 0; hay[i]; i++) {
        size_t k;

        for (k = 0; k < n && hay[i + k] && low((unsigned char)hay[i + k]) == low((unsigned char)needle[k]); k++) {
        }
        if (k == n) {
            return true;
        }
    }
    return false;
}

const char *web_place_host(const char *url, char *buf, size_t len)
{
    struct web_url u;

    if (web_url_parse(url, &u) == WEB_URL_OK && u.host[0] && u.scheme != WEB_SCHEME_ABOUT) {
        web_copy(buf, len, strncmp(u.host, "www.", 4) == 0 && u.host[4] ? u.host + 4 : u.host);
    } else {
        web_copy(buf, len, url ? url : "");
    }
    return buf;
}

/* A title as a file line keeps it: no separators, whole characters. */
static void set_title(char *dst, size_t cap, const char *s)
{
    char tmp[WEB_TITLE_MAX];
    size_t n = s ? strlen(s) : 0;
    size_t w;
    size_t i;

    if (n >= sizeof(tmp)) {
        n = sizeof(tmp) - 1;
        while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80) {
            n--;
        }
    }
    w = web_utf8_sanitize(s ? s : "", n, tmp, false);
    if (w >= cap) {
        w = cap - 1;
        while (w > 0 && ((unsigned char)tmp[w] & 0xc0) == 0x80) {
            w--;
        }
    }
    for (i = 0; i < w; i++) {
        dst[i] = tmp[i] == '\t' ? ' ' : tmp[i];
    }
    dst[w] = '\0';
}

static bool visit_url_ok(const char *u)
{
    struct web_url parsed;

    return u && strlen(u) < WEB_STORE_URL_MAX && web_url_parse(u, &parsed) == WEB_URL_OK &&
           (parsed.scheme == WEB_SCHEME_HTTP || parsed.scheme == WEB_SCHEME_HTTPS);
}

/* ---- visits ----------------------------------------------------------------------- */

void web_visits_init(struct web_visits *vs)
{
    memset(vs, 0, sizeof(*vs));
}

void web_visits_free(struct web_visits *vs)
{
    int i;

    for (i = 0; i < vs->n; i++) {
        free(vs->v[i].url);
    }
    free(vs->v);
    web_visits_init(vs);
}

void web_visits_remove(struct web_visits *vs, int index)
{
    if (index < 0 || index >= vs->n) {
        return;
    }
    free(vs->v[index].url);
    memmove(&vs->v[index], &vs->v[index + 1], (size_t)(vs->n - index - 1) * sizeof(vs->v[0]));
    vs->n--;
    vs->dirty = true;
}

void web_visits_clear(struct web_visits *vs)
{
    int i;

    for (i = 0; i < vs->n; i++) {
        free(vs->v[i].url);
    }
    vs->n = 0;
    vs->dirty = true;
}

/* Put an entry at index 0. false when there is no memory for it. */
static bool insert_front(struct web_visits *vs, const char *url, const char *title, int64_t when)
{
    char *copy = strdup(url);

    if (!copy) {
        return false;
    }
    if (!vs->v) {
        vs->v = calloc(WEB_VISITS_MAX, sizeof(vs->v[0]));
        if (!vs->v) {
            free(copy);
            return false;
        }
        vs->cap = WEB_VISITS_MAX;
    }
    if (vs->n >= vs->cap) {
        free(vs->v[vs->n - 1].url);
        vs->n--;
    }
    memmove(&vs->v[1], &vs->v[0], (size_t)vs->n * sizeof(vs->v[0]));
    vs->v[0].url = copy;
    vs->v[0].when = when > 0 ? when : 0;
    set_title(vs->v[0].title, sizeof(vs->v[0].title), title);
    vs->n++;
    return true;
}

void web_visits_add(struct web_visits *vs, const char *url, const char *title, int64_t when)
{
    int i;

    if (!visit_url_ok(url)) {
        return;
    }
    for (i = 0; i < vs->n; i++) {
        if (strcmp(vs->v[i].url, url) == 0) {
            free(vs->v[i].url);
            memmove(&vs->v[i], &vs->v[i + 1], (size_t)(vs->n - i - 1) * sizeof(vs->v[0]));
            vs->n--;
            break;
        }
    }
    if (insert_front(vs, url, title, when)) {
        vs->dirty = true;
    }
}

const char *web_visits_path(char *buf, size_t len)
{
    snprintf(buf, len, "%s/browser/history", pocketos_state_dir());
    return buf;
}

int web_visits_load(struct web_visits *vs, const char *path)
{
    char pbuf[POCKETOS_PATH_MAX];
    char *buf;
    char *line;
    char *save = NULL;
    int ln = 0;
    int taken = 0;

    web_visits_clear(vs);
    vs->dirty = false;
    vs->unreadable = false;
    if (!path) {
        path = web_visits_path(pbuf, sizeof(pbuf));
    }
    switch (web_file_read(path, WEB_VISITS_FILE_MAX, &buf, NULL)) {
    case WEB_FILE_OK:
        break;
    case WEB_FILE_UNREADABLE:
        vs->unreadable = true;
        return -1;
    default:
        return -1;
    }
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *url;
        char *title;
        char *end;
        long long when;

        if (++ln == 1) {
            if (strcmp(line, VISITS_HEADER) != 0) {
                free(buf);
                return -1;
            }
            continue;
        }
        url = strchr(line, '\t');
        if (!url) {
            continue;
        }
        *url++ = '\0';
        title = strchr(url, '\t');
        if (title) {
            *title++ = '\0';
        }
        when = strtoll(line, &end, 10);
        if (*end || end == line || when < 0 || !visit_url_ok(url) || taken >= WEB_VISITS_MAX) {
            continue;
        }
        /* The file is newest first: each line goes behind the ones before. */
        if (insert_front(vs, url, title ? title : "", (int64_t)when)) {
            struct web_visit first = vs->v[0];

            memmove(&vs->v[0], &vs->v[1], (size_t)(vs->n - 1) * sizeof(vs->v[0]));
            vs->v[vs->n - 1] = first;
            taken++;
        }
    }
    free(buf);
    return ln > 0 ? 0 : -1; /* not even a first line: not a history */
}

int web_visits_save(struct web_visits *vs, const char *path)
{
    char pbuf[POCKETOS_PATH_MAX];
    char *out;
    size_t cap = WEB_VISITS_FILE_MAX;
    size_t n;
    int i;
    int rc;

    if (!vs->dirty || vs->unreadable) {
        return 0;
    }
    if (!path) {
        path = web_visits_path(pbuf, sizeof(pbuf));
    }
    out = malloc(cap);
    if (!out) {
        errno = ENOMEM;
        return -1;
    }
    n = (size_t)snprintf(out, cap, "%s\n", VISITS_HEADER);
    for (i = 0; i < vs->n; i++) {
        int w = snprintf(out + n, cap - n, "%lld\t%s\t%s\n", (long long)vs->v[i].when, vs->v[i].url,
                         vs->v[i].title);

        if (w < 0 || (size_t)w >= cap - n) {
            break; /* the oldest do not fit: they go */
        }
        n += (size_t)w;
    }
    rc = web_file_write(path, out, n);
    free(out);
    if (rc == 0) {
        vs->dirty = false;
    }
    return rc;
}

/* ---- prefs ------------------------------------------------------------------------ */

void web_prefs_defaults(struct web_prefs *p)
{
    p->text_size = WEB_TEXT_SIZE_DEFAULT;
    p->images = true;
}

const char *web_prefs_path(char *buf, size_t len)
{
    snprintf(buf, len, "%s/browser/prefs", pocketos_state_dir());
    return buf;
}

void web_prefs_load(struct web_prefs *p, const char *path)
{
    char pbuf[POCKETOS_PATH_MAX];
    char *buf;
    char *line;
    char *save = NULL;
    int ln = 0;

    web_prefs_defaults(p);
    if (!path) {
        path = web_prefs_path(pbuf, sizeof(pbuf));
    }
    if (web_file_read(path, WEB_PREFS_FILE_MAX, &buf, NULL) != WEB_FILE_OK) {
        return;
    }
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *v = strchr(line, '\t');

        if (++ln == 1) {
            if (strcmp(line, PREFS_HEADER) != 0) {
                break;
            }
            continue;
        }
        if (!v) {
            continue;
        }
        *v++ = '\0';
        if (strcmp(line, "text_size") == 0 && v[0] >= '0' && v[0] < '0' + WEB_TEXT_SIZE_COUNT && !v[1]) {
            p->text_size = v[0] - '0';
        } else if (strcmp(line, "images") == 0 && (v[0] == '0' || v[0] == '1') && !v[1]) {
            p->images = v[0] == '1';
        }
    }
    free(buf);
}

int web_prefs_save(const struct web_prefs *p, const char *path)
{
    char pbuf[POCKETOS_PATH_MAX];
    char out[128];
    int n;

    if (!path) {
        path = web_prefs_path(pbuf, sizeof(pbuf));
    }
    n = snprintf(out, sizeof(out), "%s\ntext_size\t%d\nimages\t%d\n", PREFS_HEADER,
                 p->text_size >= 0 && p->text_size < WEB_TEXT_SIZE_COUNT ? p->text_size : WEB_TEXT_SIZE_DEFAULT,
                 p->images ? 1 : 0);
    return web_file_write(path, out, (size_t)n);
}

/* ---- bookmarks -------------------------------------------------------------------- */

void web_store_remove_bookmark(struct web_store *s, int index)
{
    if (index < 0 || index >= s->nbookmark) {
        return;
    }
    memmove(&s->bookmark[index], &s->bookmark[index + 1],
            (size_t)(s->nbookmark - index - 1) * sizeof(s->bookmark[0]));
    s->nbookmark--;
    memset(&s->bookmark[s->nbookmark], 0, sizeof(s->bookmark[0]));
}

void web_store_rename_bookmark(struct web_store *s, int index, const char *title)
{
    if (index < 0 || index >= s->nbookmark) {
        return;
    }
    set_title(s->bookmark[index].title, sizeof(s->bookmark[index].title), title);
}

void web_store_move_bookmark(struct web_store *s, int from, int to)
{
    struct web_place tmp;

    if (from < 0 || from >= s->nbookmark || to < 0 || to >= s->nbookmark || from == to) {
        return;
    }
    tmp = s->bookmark[from];
    if (from < to) {
        memmove(&s->bookmark[from], &s->bookmark[from + 1], (size_t)(to - from) * sizeof(tmp));
    } else {
        memmove(&s->bookmark[to + 1], &s->bookmark[to], (size_t)(from - to) * sizeof(tmp));
    }
    s->bookmark[to] = tmp;
}
