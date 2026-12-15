/*
 * The Browser's presentation logic. See browser_view.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "browser_view.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HOME_URL "about:home"
#define CRASH_WINDOW_MS 60000

/* ---- small things ------------------------------------------------------------------ */

/* snprintf into dst, cut at a character boundary rather than inside one. */
static void put(char *dst, size_t cap, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void put(char *dst, size_t cap, const char *fmt, ...)
{
    char tmp[1024];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    web_copy(dst, cap, tmp);
}

static int hex_digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                                                                      : -1;
}

/* The Library's search field shows the query of a results page, and nothing
 * on any other page: an entry's address is not something to edit. */
static void library_field(struct browser_view *v, const char *url)
{
    size_t n = strlen(WEB_LIBRARY_SEARCH);
    char q[WEB_URL_MAX];
    size_t o = 0;
    const char *p;

    v->field[0] = '\0';
    if (strncmp(url, WEB_LIBRARY_SEARCH, n) != 0) {
        return;
    }
    for (p = url + n; *p && *p != '#' && o + 1 < sizeof(q); p++) {
        if (*p == '%' && hex_digit(p[1]) >= 0 && hex_digit(p[2]) >= 0) {
            q[o++] = (char)(hex_digit(p[1]) * 16 + hex_digit(p[2]));
            p += 2;
        } else {
            q[o++] = *p == '+' ? ' ' : *p;
        }
    }
    q[o] = '\0';
    v->field[web_utf8_sanitize(q, o, v->field, false)] = '\0';
}

static void set_field(struct browser_view *v, const char *url)
{
    if (v->library) {
        library_field(v, url);
        return;
    }
    /* A page of search results shows what was searched for, as the words
     * were typed: editing them searches again. */
    if (web_search_query(url, v->field, sizeof(v->field))) {
        return;
    }
    web_copy(v->field, sizeof(v->field), strcmp(url, HOME_URL) == 0 ? "" : url);
}

static const char *host_of(const char *url, char *buf, size_t len)
{
    struct web_url u;

    if (web_url_parse(url, &u) == WEB_URL_OK && u.host[0]) {
        web_copy(buf, len, u.host);
    } else {
        web_copy(buf, len, url);
    }
    return buf;
}

static void free_images(struct browser_view *v)
{
    size_t i;

    for (i = 0; i < WEB_DOC_IMAGE_MAX; i++) {
        free(v->img[i].px);
    }
    memset(v->img, 0, sizeof(v->img));
    v->img_bytes = 0;
    v->images_loading = false;
}

static void drop_page(struct browser_view *v)
{
    web_doc_free(&v->doc);
    free_images(v);
    v->doc_url[0] = '\0';
    v->doc_flags = 0;
    v->doc_http = 0;
}

/* Library mode: nothing is ever connected to, and every page is offline. */
static unsigned refresh_library_status(struct browser_view *v)
{
    if (v->loading) {
        put(v->status, sizeof(v->status), "%s",
            strncmp(v->loading_url, WEB_LIBRARY_SEARCH, strlen(WEB_LIBRARY_SEARCH)) == 0 ? "Searching\xe2\x80\xa6"
                                                                                           : "Opening\xe2\x80\xa6");
        v->hint = "LOADING";
    } else if (v->note[0]) {
        web_copy(v->status, sizeof(v->status), v->note);
        v->hint = v->state == BROWSER_ERROR ? "ERROR" : v->state == BROWSER_START ? "" : "OFFLINE";
    } else if (v->state == BROWSER_START) {
        put(v->status, sizeof(v->status), "Start page");
        v->hint = "";
    } else if (v->state == BROWSER_ERROR) {
        web_copy(v->status, sizeof(v->status), v->err.title);
        v->hint = "ERROR";
    } else {
        const char *title = v->doc.title[0] ? v->doc.title : "Library";

        if (v->doc.truncated) {
            put(v->status, sizeof(v->status), "%s (cut: too long to show whole)", title);
        } else if (v->images_loading) {
            put(v->status, sizeof(v->status), "%s \xe2\x80\x94 loading pictures", title);
        } else {
            web_copy(v->status, sizeof(v->status), title);
        }
        v->hint = "OFFLINE";
    }
    return BROWSER_CHANGED_STATUS;
}

static unsigned refresh_status(struct browser_view *v)
{
    char host[WEB_HOST_MAX];

    if (v->library) {
        return refresh_library_status(v);
    }
    if (v->loading) {
        if (v->bytes > 0) {
            put(v->status, sizeof(v->status), "Loading %s \xe2\x80\x94 %ld KB",
                     host_of(v->loading_url, host, sizeof(host)), (v->bytes + 1023) / 1024);
        } else {
            put(v->status, sizeof(v->status), "Connecting to %s\xe2\x80\xa6",
                     host_of(v->loading_url, host, sizeof(host)));
        }
        v->hint = "LOADING";
    } else if (v->note[0]) {
        web_copy(v->status, sizeof(v->status), v->note);
        v->hint = v->state == BROWSER_ERROR ? "ERROR" : v->state == BROWSER_START ? "" :
                  (v->doc_flags & WEB_PAGE_SECURE) ? "SECURE" : "NOT SECURE";
    } else if (v->state == BROWSER_START) {
        put(v->status, sizeof(v->status), "Start page");
        v->hint = "";
    } else if (v->state == BROWSER_ERROR) {
        web_copy(v->status, sizeof(v->status), v->err.title);
        v->hint = "ERROR";
    } else {
        const char *title = v->doc.title[0] ? v->doc.title : host_of(v->doc_url, host, sizeof(host));

        if (v->doc_http >= 400) {
            put(v->status, sizeof(v->status), "HTTP %d \xe2\x80\x94 %s", v->doc_http, title);
        } else if (v->doc.truncated) {
            put(v->status, sizeof(v->status), "%s (page cut: too long)", title);
        } else if (v->images_loading) {
            put(v->status, sizeof(v->status), "%s \xe2\x80\x94 loading pictures", title);
        } else {
            web_copy(v->status, sizeof(v->status), title);
        }
        v->hint = (v->doc_flags & WEB_PAGE_SECURE) ? "SECURE" : "NOT SECURE";
    }
    return BROWSER_CHANGED_STATUS;
}

static void note(struct browser_view *v, const char *text)
{
    web_copy(v->note, sizeof(v->note), text ? text : "");
}

/* ---- life ----------------------------------------------------------------------------- */

void browser_view_init(struct browser_view *v, const char *store_path, char *why, size_t whylen)
{
    memset(v, 0, sizeof(*v));
    web_doc_init(&v->doc);
    web_history_init(&v->hist);
    if (store_path) {
        web_copy(v->store_path, sizeof(v->store_path), store_path);
    }
    /* Nothing the person kept is written over because it was not read: a
     * bad line is skipped and the rest kept, a file that is not a store is
     * set aside before the next save, and one that cannot be read at all is
     * left alone for this run. */
    switch (web_store_load(&v->store, v->store_path[0] ? v->store_path : NULL, why, whylen)) {
    case WEB_STORE_CORRUPT:
        v->store_aside = true;
        break;
    case WEB_STORE_UNREADABLE:
        v->store_unreadable = true;
        break;
    case WEB_STORE_MISSING:
        v->store_fresh = true;
        break;
    default:
        break;
    }
    v->max_width = 528;
    v->images_wanted = true;
    v->next_seq = 1;
    v->ntabs = 1;
    v->active = 0;
    v->tab_id = 1;
    v->next_tab_id = 2;
    v->scroll_block = -1;
    v->restore_scroll = -1;
    /* Beside the store, wherever that is: a test's store keeps a test's
     * history. */
    if (store_path) {
        snprintf(v->visits_path, sizeof(v->visits_path), "%.480s.history", store_path);
        snprintf(v->prefs_path, sizeof(v->prefs_path), "%.480s.prefs", store_path);
    }
    web_visits_init(&v->visits);
    web_visits_load(&v->visits, v->visits_path[0] ? v->visits_path : NULL);
    web_prefs_load(&v->prefs, v->prefs_path[0] ? v->prefs_path : NULL);
    v->images_wanted = v->prefs.images;
    web_history_push(&v->hist, HOME_URL, "Start");
    v->state = BROWSER_START;
    set_field(v, HOME_URL);
    refresh_status(v);
}

void browser_view_set_library(struct browser_view *v)
{
    v->library = true;
    if (v->store_fresh) {
        v->store.nbookmark = 0; /* Browser's web bookmarks mean nothing offline */
    }
    set_field(v, browser_view_current_url(v));
    refresh_status(v);
}

void browser_view_free(struct browser_view *v)
{
    int i;

    drop_page(v);
    web_history_free(&v->hist);
    for (i = 0; i < BROWSER_TABS_MAX; i++) {
        struct browser_tab *t = v->tab[i];
        size_t k;

        if (!t) {
            continue;
        }
        web_doc_free(&t->doc);
        for (k = 0; k < WEB_DOC_IMAGE_MAX; k++) {
            free(t->img[k].px);
        }
        web_history_free(&t->hist);
        free(t);
        v->tab[i] = NULL;
    }
    web_visits_free(&v->visits);
}

int browser_view_save(struct browser_view *v)
{
    const char *path = v->store_path[0] ? v->store_path : NULL;
    int rc = 0;

    if (v->visits.dirty && web_visits_save(&v->visits, v->visits_path[0] ? v->visits_path : NULL) != 0) {
        rc = -1;
    }
    if (v->prefs_dirty) {
        if (web_prefs_save(&v->prefs, v->prefs_path[0] ? v->prefs_path : NULL) != 0) {
            rc = -1;
        } else {
            v->prefs_dirty = false;
        }
    }
    if (!v->store_dirty || v->store_unreadable) {
        return rc;
    }
    if (v->store_aside) {
        if (web_store_set_aside(path) != 0) {
            return -1;
        }
        v->store_aside = false;
    }
    if (web_store_save(&v->store, path) != 0) {
        return -1;
    }
    v->store_dirty = false;
    return rc;
}

/* ---- going somewhere -------------------------------------------------------------------- */

static unsigned show_start(struct browser_view *v)
{
    drop_page(v);
    v->state = BROWSER_START;
    set_field(v, HOME_URL);
    return BROWSER_CHANGED_STATE | BROWSER_CHANGED_FIELD | BROWSER_CHANGED_START | refresh_status(v);
}

/* Start loading url (already checked) as nav. */
static unsigned start_load(struct browser_view *v, const char *url, enum browser_nav nav, int target,
                           bool auto_https, int64_t now, struct browser_cmd *cmd)
{
    unsigned changed = 0;

    memset(cmd, 0, sizeof(*cmd));
    note(v, NULL);
    /* Going anywhere wakes a tab that was asleep, and forgets where a load
     * that never came was to scroll to. */
    v->resume[0] = '\0';
    v->frag[0] = '\0';
    v->restore_scroll = -1;
    if (v->forget_due) {
        cmd->forget = v->helper_proto >= 2;
        v->forget_due = false;
    }
    if (strncmp(url, "about:", 6) == 0) {
        /* The Browser's own pages never reach the helper. about:blank is the
         * start page too: there is nothing else to show for it. */
        if (v->loading) {
            cmd->kind = BROWSER_CMD_STOP;
            cmd->seq = v->seq;
            v->loading = false;
        }
        if (nav == BROWSER_NAV_NEW) {
            const struct web_history_entry *cur = web_history_current(&v->hist);

            if (!cur || strcmp(cur->url, HOME_URL) != 0) {
                web_history_push(&v->hist, HOME_URL, "Start");
            }
        } else if (nav == BROWSER_NAV_BACK || nav == BROWSER_NAV_FORWARD) {
            v->hist.index = target;
        }
        return show_start(v);
    }
    v->loading = true;
    v->seq = v->next_seq++;
    v->nav = nav;
    v->nav_target = target;
    v->nav_auto_https = auto_https;
    v->bytes = 0;
    v->stage[0] = '\0';
    v->load_started = now;
    web_copy(v->loading_url, sizeof(v->loading_url), url);
    set_field(v, url);
    cmd->kind = BROWSER_CMD_OPEN;
    cmd->seq = v->seq;
    cmd->max_width = v->max_width;
    v->images_wanted = v->prefs.images || v->images_once;
    v->images_once = false;
    cmd->images = v->images_wanted;
    cmd->private_tab = v->private_tab && v->helper_proto != 1;
    web_copy(cmd->url, sizeof(cmd->url), url);
    changed |= BROWSER_CHANGED_FIELD | refresh_status(v);
    return changed;
}

static unsigned url_error(struct browser_view *v, const char *typed, enum web_url_err e)
{
    drop_page(v);
    memset(&v->err, 0, sizeof(v->err));
    v->err.fail = WEB_FAIL_URL;
    web_copy(v->err.title, sizeof(v->err.title), "Not an address");
    web_copy(v->err.text, sizeof(v->err.text), web_url_err_text(e));
    web_copy(v->err.url, sizeof(v->err.url), typed);
    v->state = BROWSER_ERROR;
    note(v, NULL);
    return BROWSER_CHANGED_STATE | refresh_status(v);
}

/* Library mode: the typed words become a search of the collection. */
static unsigned library_go(struct browser_view *v, const char *typed, int64_t now, struct browser_cmd *cmd)
{
    static const char hex[] = "0123456789ABCDEF";
    char url[WEB_URL_MAX];
    size_t o = strlen(WEB_LIBRARY_SEARCH);
    size_t n;
    size_t i;

    typed += strspn(typed, " \t");
    n = strlen(typed);
    while (n > 0 && (typed[n - 1] == ' ' || typed[n - 1] == '\t')) {
        n--;
    }
    if (n == 0) {
        return 0;
    }
    if (n > WEB_LIBRARY_QUERY_MAX) {
        n = WEB_LIBRARY_QUERY_MAX;
        while (n > 0 && ((unsigned char)typed[n] & 0xc0) == 0x80) {
            n--; /* not inside a character */
        }
    }
    memcpy(url, WEB_LIBRARY_SEARCH, o);
    for (i = 0; i < n && o + 4 < sizeof(url); i++) {
        unsigned char c = (unsigned char)typed[i];

        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
            c == '_' || c == '~') {
            url[o++] = (char)c;
        } else {
            url[o++] = '%';
            url[o++] = hex[c >> 4];
            url[o++] = hex[c & 15];
        }
    }
    url[o] = '\0';
    return start_load(v, url, BROWSER_NAV_NEW, -1, false, now, cmd);
}

unsigned browser_view_go(struct browser_view *v, const char *typed, int64_t now, struct browser_cmd *cmd)
{
    struct web_url u;
    enum web_url_err e;
    char url[WEB_URL_MAX];
    size_t sl;

    memset(cmd, 0, sizeof(*cmd));
    if (v->library) {
        return library_go(v, typed, now, cmd);
    }
    /* Nothing typed asks for nothing: Enter on an empty field is not an
     * error to be told about. */
    if (typed[strspn(typed, " \t\r\n")] == 0) {
        return 0;
    }
    /* Words, or one word that is no host: a search, at the one provider. */
    if (web_input_is_search(typed)) {
        if (web_search_url(typed, url, sizeof(url)) < 0) {
            return 0;
        }
        return start_load(v, url, BROWSER_NAV_NEW, -1, false, now, cmd);
    }
    e = web_url_from_input(typed, &u);
    if (e != WEB_URL_OK || web_url_format(&u, url, sizeof(url)) < 0) {
        if (v->loading) {
            cmd->kind = BROWSER_CMD_STOP;
            cmd->seq = v->seq;
            v->loading = false;
        }
        return url_error(v, typed, e != WEB_URL_OK ? e : WEB_URL_TOO_LONG);
    }
    /* Did the person write the scheme? Only then is https not our choice. */
    sl = strspn(typed, " \t");
    return start_load(v, url, BROWSER_NAV_NEW, -1,
                      strncmp(typed + sl, "https://", 8) != 0 && strncmp(typed + sl, "HTTPS://", 8) != 0 &&
                          u.scheme == WEB_SCHEME_HTTPS,
                      now, cmd);
}

unsigned browser_view_open(struct browser_view *v, const char *url, int64_t now, struct browser_cmd *cmd)
{
    struct web_url u;
    char abs[WEB_URL_MAX];

    memset(cmd, 0, sizeof(*cmd));
    if (!url || web_url_parse(url, &u) != WEB_URL_OK || web_url_format(&u, abs, sizeof(abs)) < 0) {
        return url_error(v, url ? url : "", WEB_URL_HOST);
    }
    return start_load(v, abs, BROWSER_NAV_NEW, -1, false, now, cmd);
}

unsigned browser_view_follow(struct browser_view *v, int link, int64_t now, struct browser_cmd *cmd)
{
    size_t n;
    const char *u;
    char url[WEB_URL_MAX];

    memset(cmd, 0, sizeof(*cmd));
    if (v->state != BROWSER_PAGE || !(u = web_doc_link_url(&v->doc, link, &n)) || n >= sizeof(url)) {
        return 0;
    }
    memcpy(url, u, n);
    url[n] = '\0';
    if (!v->doc.links[link].supported) {
        char words[BROWSER_STATUS_MAX];

        if (v->library) {
            put(words, sizeof(words), "Not opened: %s is outside this collection, and Library works offline",
                url[0] ? url : "this link");
        } else {
            put(words, sizeof(words), "%s links cannot be opened in Browser", url[0] ? url : "These");
        }
        note(v, words);
        return refresh_status(v);
    }
    {
        /* "#name": a place in a page. On this page it is a scroll and no
         * load at all; on another it is where to go once that page is here. */
        char *hash = strchr(url, '#');
        char frag[BROWSER_FRAG_MAX] = "";
        unsigned changed;

        if (hash) {
            web_copy(frag, sizeof(frag), hash + 1);
            *hash = '\0';
            if (frag[0] && strcmp(url, v->doc_url) == 0) {
                int block = browser_view_anchor_block(&v->doc, frag);

                if (block >= 0) {
                    v->scroll_block = block;
                    note(v, NULL);
                    return BROWSER_CHANGED_SCROLL | refresh_status(v);
                }
            }
        }
        changed = browser_view_open(v, url, now, cmd);
        if (cmd->kind == BROWSER_CMD_OPEN) {
            web_copy(v->frag, sizeof(v->frag), frag);
        }
        return changed;
    }
}

int browser_view_anchor_block(const struct web_doc *d, const char *frag)
{
    char name[WEB_ANCHOR_MAX];
    size_t o = 0;
    const char *p;

    /* A link keeps its fragment percent-encoded; an anchor is named as the
     * page wrote it. */
    for (p = frag; *p && o + 1 < sizeof(name); p++) {
        if (*p == '%' && hex_digit(p[1]) >= 0 && hex_digit(p[2]) >= 0) {
            name[o++] = (char)(hex_digit(p[1]) * 16 + hex_digit(p[2]));
            p += 2;
        } else {
            name[o++] = *p;
        }
    }
    name[o] = '\0';
    return *p ? -1 : web_doc_find_anchor(d, name);
}

/* The index BACK and FORWARD start from: where a BACK or FORWARD in flight
 * is going, or where the list is. */
static int base_index(const struct browser_view *v)
{
    if (v->loading && (v->nav == BROWSER_NAV_BACK || v->nav == BROWSER_NAV_FORWARD)) {
        return v->nav_target;
    }
    return v->hist.index;
}

bool browser_view_can_back(const struct browser_view *v)
{
    return base_index(v) > 0;
}

bool browser_view_can_forward(const struct browser_view *v)
{
    int b = base_index(v);

    return b >= 0 && b + 1 < v->hist.count;
}

unsigned browser_view_back(struct browser_view *v, int64_t now, struct browser_cmd *cmd)
{
    int t = base_index(v) - 1;

    memset(cmd, 0, sizeof(*cmd));
    if (t < 0 || t >= v->hist.count) {
        return 0;
    }
    /* Any saved reading position was for the page being left. */
    return start_load(v, v->hist.e[t].url, BROWSER_NAV_BACK, t, false, now, cmd);
}

unsigned browser_view_forward(struct browser_view *v, int64_t now, struct browser_cmd *cmd)
{
    int t = base_index(v) + 1;

    memset(cmd, 0, sizeof(*cmd));
    if (t < 1 || t >= v->hist.count) {
        return 0;
    }
    return start_load(v, v->hist.e[t].url, BROWSER_NAV_FORWARD, t, false, now, cmd);
}

const char *browser_view_current_url(const struct browser_view *v)
{
    const struct web_history_entry *e = web_history_current(&v->hist);

    return e ? e->url : HOME_URL;
}

unsigned browser_view_reload(struct browser_view *v, int64_t now, struct browser_cmd *cmd)
{
    memset(cmd, 0, sizeof(*cmd));
    if (v->state == BROWSER_ERROR && v->err.fail == WEB_FAIL_URL) {
        return 0; /* nothing to load again */
    }
    if (v->state == BROWSER_START) {
        return show_start(v);
    }
    return start_load(v, v->state == BROWSER_ERROR && v->err.url[0] ? v->err.url : browser_view_current_url(v),
                      BROWSER_NAV_RELOAD, v->hist.index, v->state == BROWSER_ERROR && v->nav_auto_https, now,
                      cmd);
}

unsigned browser_view_stop(struct browser_view *v, struct browser_cmd *cmd)
{
    memset(cmd, 0, sizeof(*cmd));
    if (v->loading) {
        cmd->kind = BROWSER_CMD_STOP;
        cmd->seq = v->seq;
        v->loading = false;
        set_field(v, browser_view_current_url(v));
        note(v, "Stopped");
        return BROWSER_CHANGED_FIELD | refresh_status(v);
    }
    if (v->images_loading) {
        cmd->kind = BROWSER_CMD_STOP;
        cmd->seq = v->doc_seq;
        v->images_loading = false;
        return BROWSER_CHANGED_IMAGES | refresh_status(v);
    }
    return 0;
}

unsigned browser_view_home(struct browser_view *v, int64_t now, struct browser_cmd *cmd)
{
    return browser_view_open(v, v->store.home[0] ? v->store.home : HOME_URL, now, cmd);
}

unsigned browser_view_try_insecure(struct browser_view *v, int64_t now, struct browser_cmd *cmd)
{
    char url[WEB_URL_MAX];

    memset(cmd, 0, sizeof(*cmd));
    if (v->state != BROWSER_ERROR || !v->err.alt_url[0]) {
        return 0;
    }
    web_copy(url, sizeof(url), v->err.alt_url);
    return browser_view_open(v, url, now, cmd);
}

bool browser_view_is_bookmark(const struct browser_view *v)
{
    return v->state == BROWSER_PAGE && web_store_is_bookmark(&v->store, v->doc_url);
}

unsigned browser_view_toggle_bookmark(struct browser_view *v)
{
    bool on;

    if (v->state != BROWSER_PAGE) {
        return 0;
    }
    if (!web_store_is_bookmark(&v->store, v->doc_url) && v->store.nbookmark >= WEB_STORE_BOOKMARK_MAX) {
        note(v, "Bookmarks are full: remove one first");
        return refresh_status(v);
    }
    on = web_store_toggle_bookmark(&v->store, v->doc_url, v->doc.title);
    v->store_dirty = true;
    note(v, on ? "Bookmarked" : "Bookmark removed");
    return BROWSER_CHANGED_START | refresh_status(v);
}

unsigned browser_view_clear_recent(struct browser_view *v)
{
    web_store_clear_recent(&v->store);
    v->store_dirty = true;
    return BROWSER_CHANGED_START;
}

/* ---- what arrives ------------------------------------------------------------------------- */

/* The load in flight has an answer: record it in the list. */
static void commit(struct browser_view *v, const char *url, const char *title)
{
    switch (v->nav) {
    case BROWSER_NAV_NEW:
        web_history_push(&v->hist, url, title);
        break;
    case BROWSER_NAV_BACK:
    case BROWSER_NAV_FORWARD:
        if (v->nav_target >= 0 && v->nav_target < v->hist.count) {
            v->hist.index = v->nav_target;
        }
        web_history_replace(&v->hist, url, title);
        break;
    case BROWSER_NAV_RELOAD:
        web_history_replace(&v->hist, url, title);
        break;
    }
    v->loading = false;
}

static void error_words(struct browser_error *e, const char *host)
{
    static const struct {
        const char *title;
        const char *text;
    } words[WEB_FAIL_COUNT] = {
        [WEB_FAIL_URL] = { "Not an address", "Browser cannot open that address." },
        [WEB_FAIL_OFFLINE] = { "No network",
                               "This unit has no network connection. Connect to Wi-Fi in Settings, or plug in "
                               "Ethernet, then try again." },
        [WEB_FAIL_DNS] = { "Server not found",
                           "Browser could not find %s. Check the address. If every address fails, the network "
                           "may be down or have no name server." },
        [WEB_FAIL_CONNECT] = { "Could not connect",
                               "%s did not accept the connection. The server may be down, or not reachable from "
                               "this network." },
        [WEB_FAIL_TIMEOUT] = { "No answer in time",
                               "%s did not answer in time. The network may be slow or the connection lost." },
        [WEB_FAIL_TLS] = { "Not a trusted connection",
                           "The certificate of %s could not be verified, so Browser did not open the page. "
                           "Browser has no way to skip this check." },
        [WEB_FAIL_CLOCK] = { "Clock not set",
                             "The device clock is not set yet, so no certificate can be checked. Once the "
                             "network has set the clock, try again." },
        [WEB_FAIL_REDIRECTS] = { "Too many redirects", "%s kept sending Browser somewhere else." },
        [WEB_FAIL_INSECURE_REDIRECT] = { "Insecure redirect not followed",
                                         "This secure page sent Browser to an insecure http:// address. Browser "
                                         "does not leave https for http on its own." },
        [WEB_FAIL_BAD_REDIRECT] = { "Redirect not followed",
                                    "%s sent Browser to an address it does not open." },
        [WEB_FAIL_TYPE] = { "Cannot show this", "This is not a web page or a picture Browser can show." },
        [WEB_FAIL_RESPONSE] = { "Unreadable answer", "%s sent an answer Browser could not read." },
        [WEB_FAIL_STOPPED] = { "Stopped", "Loading was stopped." },
        [WEB_FAIL_NO_NETWORK_BUILD] = { "No web access in this build",
                                        "This build of Browser was made without its HTTP client." },
        [WEB_FAIL_INTERNAL] = { "Something went wrong", "Browser could not load this page." },
        [WEB_FAIL_NOT_FOUND] = { "Not found", "There is nothing at this address." },
        [WEB_FAIL_ARCHIVE] = { "Something went wrong", "Browser could not load this page." },
        [WEB_FAIL_SEARCH_BLOCKED] = { "DuckDuckGo asked for a check",
                                      "DuckDuckGo answered this search with a puzzle that checks a person is "
                                      "asking. Browser cannot show or answer it, and does not try to get round "
                                      "it. It usually passes by itself: try the search again in a while, or open "
                                      "a site by its address." },
    };
    int f = e->fail >= 0 && e->fail < WEB_FAIL_COUNT ? e->fail : WEB_FAIL_INTERNAL;

    web_copy(e->title, sizeof(e->title), words[f].title);
    put(e->text, sizeof(e->text), words[f].text, host && *host ? host : "The server");
}

/* What pos-library can answer (docs/apps/LIBRARY.md); anything else it
 * could only send by mistake, and gets the generic words. */
static void library_error_words(struct browser_error *e)
{
    const char *title = "Something went wrong";
    const char *text = "Library could not open this page of the collection.";

    switch (e->fail) {
    case WEB_FAIL_NOT_FOUND:
        title = "Not in this collection";
        text = "The collection has no page at this address. The link may point to an article the collection's "
               "makers left out.";
        break;
    case WEB_FAIL_ARCHIVE:
        title = "Collection not available";
        text = "Library could not open its collection. Copy a .zim archive into the Library folder, or check the "
               "one there: the detail below says what was wrong.";
        break;
    case WEB_FAIL_TYPE:
        title = "Cannot show this";
        text = "This entry of the collection is not an article or a picture Library can show.";
        break;
    case WEB_FAIL_URL:
        title = "Not an address in the collection";
        text = "Library opens only pages of its own collection.";
        break;
    default:
        break;
    }
    web_copy(e->title, sizeof(e->title), title);
    web_copy(e->text, sizeof(e->text), text);
}

static unsigned show_error(struct browser_view *v, enum web_fail f, const char *url, const char *detail,
                           bool helper)
{
    char host[WEB_HOST_MAX];

    drop_page(v);
    memset(&v->err, 0, sizeof(v->err));
    v->err.fail = f;
    v->err.helper = helper;
    web_copy(v->err.url, sizeof(v->err.url), url);
    web_copy(v->err.detail, sizeof(v->err.detail), detail ? detail : "");
    if (v->library) {
        library_error_words(&v->err);
        v->state = BROWSER_ERROR;
        return BROWSER_CHANGED_STATE | BROWSER_CHANGED_DOC;
    }
    error_words(&v->err, host_of(url, host, sizeof(host)));
    /* An address typed without a scheme was made https by Browser, not by the
     * person; when the server is not there on https, offer - never take -
     * the http:// one. */
    /* Never after a certificate failure: that would invite going round the
     * check, not past a server that has no https. */
    if (v->nav_auto_https && (f == WEB_FAIL_CONNECT || f == WEB_FAIL_TIMEOUT || f == WEB_FAIL_RESPONSE)) {
        struct web_url u;

        if (web_url_parse(url, &u) == WEB_URL_OK && u.scheme == WEB_SCHEME_HTTPS) {
            u.scheme = WEB_SCHEME_HTTP;
            if (web_url_format(&u, v->err.alt_url, sizeof(v->err.alt_url)) < 0) {
                v->err.alt_url[0] = '\0';
            }
        }
    }
    v->state = BROWSER_ERROR;
    return BROWSER_CHANGED_STATE | BROWSER_CHANGED_DOC;
}

static unsigned page_arrived(struct browser_view *v, const struct web_rx_msg *m, struct web_rx *rx)
{
    unsigned changed = 0;
    size_t i;

    drop_page(v);
    web_rx_take(rx, &v->doc);
    web_copy(v->doc_url, sizeof(v->doc_url), m->url);
    v->doc_flags = m->flags;
    v->doc_http = m->http;
    v->doc_seq = m->seq;
    v->images_loading = (m->flags & WEB_PAGE_IMAGES) != 0;
    for (i = 0; i < v->doc.nimages; i++) {
        v->img[i].state = v->images_loading ? BROWSER_IMAGE_WAIT : BROWSER_IMAGE_NONE;
    }
    commit(v, v->doc_url, v->doc.title[0] ? v->doc.title : v->doc_url);
    /* A private tab's pages are remembered nowhere. */
    if (m->http < 400 && !v->private_tab) {
        web_store_visit(&v->store, v->doc_url, v->doc.title);
        v->store_dirty = true;
        if (!v->library) {
            web_visits_add(&v->visits, v->doc_url, v->doc.title, v->wall);
        }
    }
    v->state = BROWSER_PAGE;
    set_field(v, v->doc_url);
    note(v, NULL);
    v->scroll = 0;
    if (v->frag[0]) {
        int block = browser_view_anchor_block(&v->doc, v->frag);

        v->frag[0] = '\0';
        if (block > 0) {
            v->scroll_block = block;
            changed |= BROWSER_CHANGED_SCROLL;
        }
    }
    return changed | BROWSER_CHANGED_STATE | BROWSER_CHANGED_DOC | BROWSER_CHANGED_FIELD | BROWSER_CHANGED_START |
           BROWSER_CHANGED_TABS | refresh_status(v);
}

unsigned browser_view_apply(struct browser_view *v, const struct web_rx_msg *m, struct web_rx *rx, uint16_t *px,
                            int64_t now)
{
    unsigned changed = 0;

    (void)now;
    switch (m->kind) {
    case WEB_RX_HELLO:
        web_copy(v->features, sizeof(v->features), m->features);
        v->helper_up = true;
        v->helper_proto = m->proto;
        break;
    case WEB_RX_PROGRESS:
        if (v->loading && m->seq == v->seq && strcmp(m->stage, "images") != 0) {
            v->bytes = m->bytes;
            web_copy(v->stage, sizeof(v->stage), m->stage);
            changed |= refresh_status(v);
        }
        break;
    case WEB_RX_PAGE:
        if (v->loading && m->seq == v->seq) {
            changed |= page_arrived(v, m, rx);
        } else {
            struct web_doc stale;

            web_doc_init(&stale);
            web_rx_take(rx, &stale); /* a page for a load that was stopped: dropped */
            web_doc_free(&stale);
        }
        break;
    case WEB_RX_FAIL:
        if (v->loading && m->seq == v->seq && m->fail != WEB_FAIL_STOPPED) {
            const char *url = m->url[0] ? m->url : v->loading_url;
            char keep[WEB_URL_MAX];

            web_copy(keep, sizeof(keep), url);
            commit(v, keep, "Error");
            changed |= show_error(v, m->fail, keep, m->text, false);
            set_field(v, keep);
            note(v, NULL);
            changed |= BROWSER_CHANGED_FIELD | refresh_status(v);
        }
        break;
    case WEB_RX_PIXELS:
        if (v->state == BROWSER_PAGE && m->seq == v->doc_seq && m->image >= 0 &&
            (size_t)m->image < v->doc.nimages && v->img[m->image].state == BROWSER_IMAGE_WAIT && px) {
            size_t bytes = (size_t)m->w * (size_t)m->h * sizeof(uint16_t);
            struct browser_image *im = &v->img[m->image];

            if (v->img_bytes + bytes > BROWSER_IMAGE_BYTES) {
                im->state = BROWSER_IMAGE_FAILED;
                web_copy(im->why, sizeof(im->why), "not shown: the page's pictures are too large");
            } else {
                im->px = px;
                px = NULL;
                im->w = m->w;
                im->h = m->h;
                im->state = BROWSER_IMAGE_READY;
                v->img_bytes += bytes;
            }
            changed |= BROWSER_CHANGED_IMAGES;
        }
        break;
    case WEB_RX_NOPIXELS:
        if (v->state == BROWSER_PAGE && m->seq == v->doc_seq && m->image >= 0 &&
            (size_t)m->image < v->doc.nimages && v->img[m->image].state == BROWSER_IMAGE_WAIT) {
            v->img[m->image].state = BROWSER_IMAGE_FAILED;
            web_copy(v->img[m->image].why, sizeof(v->img[m->image].why), m->text);
            changed |= BROWSER_CHANGED_IMAGES;
        }
        break;
    case WEB_RX_IDLE:
        if (v->images_loading && m->seq == v->doc_seq) {
            size_t i;

            v->images_loading = false;
            for (i = 0; i < v->doc.nimages; i++) {
                if (v->img[i].state == BROWSER_IMAGE_WAIT) {
                    v->img[i].state = BROWSER_IMAGE_FAILED;
                    web_copy(v->img[i].why, sizeof(v->img[i].why), "not loaded");
                }
            }
            changed |= BROWSER_CHANGED_IMAGES | refresh_status(v);
        }
        break;
    default:
        break;
    }
    free(px);
    return changed;
}

void browser_view_resend(const struct browser_view *v, struct browser_cmd *cmd)
{
    memset(cmd, 0, sizeof(*cmd));
    if (!v->loading) {
        return;
    }
    cmd->kind = BROWSER_CMD_OPEN;
    cmd->seq = v->seq;
    cmd->max_width = v->max_width;
    cmd->images = v->images_wanted;
    web_copy(cmd->url, sizeof(cmd->url), v->loading_url);
}

bool browser_view_may_start_helper(const struct browser_view *v, int64_t now)
{
    return v->crashes < BROWSER_CRASH_LIMIT || now - v->crash_window >= CRASH_WINDOW_MS;
}

const char *browser_exit_text(enum browser_exit e)
{
    switch (e) {
    case BROWSER_EXIT_NORMAL:
        return "the page loader stopped";
    case BROWSER_EXIT_START:
        return "the page loader (pos-browser) could not be started";
    case BROWSER_EXIT_CRASHED:
        return "the page loader crashed";
    case BROWSER_EXIT_HUNG:
        return "the page loader stopped answering and was ended";
    case BROWSER_EXIT_PROTOCOL:
        return "the page loader sent something Browser does not understand";
    }
    return "the page loader stopped";
}

unsigned browser_view_helper_stopped(struct browser_view *v, enum browser_exit why, int64_t now)
{
    unsigned changed = 0;

    v->helper_up = false;
    /* Its private session went with it. */
    v->forget_due = false;
    if (why != BROWSER_EXIT_NORMAL) {
        if (now - v->crash_window >= CRASH_WINDOW_MS) {
            v->crash_window = now;
            v->crashes = 0;
        }
        v->crashes++;
    }
    if (v->loading) {
        char keep[WEB_URL_MAX];

        web_copy(keep, sizeof(keep), v->loading_url);
        commit(v, keep, "Error");
        changed |= show_error(v, WEB_FAIL_INTERNAL, keep, browser_exit_text(why), true);
        web_copy(v->err.title, sizeof(v->err.title), "The page could not be loaded");
        if (v->library) {
            static const char *const why_text[] = {
                [BROWSER_EXIT_NORMAL] = "it stopped",
                [BROWSER_EXIT_START] = "pos-library could not be started: is it installed?",
                [BROWSER_EXIT_CRASHED] = "it crashed",
                [BROWSER_EXIT_HUNG] = "it stopped answering and was ended",
                [BROWSER_EXIT_PROTOCOL] = "it sent something Library does not understand",
            };

            put(v->err.text, sizeof(v->err.text), "Library's collection reader stopped while opening this page "
                     "(%s). Try again; it starts afresh.", why_text[why]);
            web_copy(v->err.detail, sizeof(v->err.detail), why_text[why]);
        } else {
            put(v->err.text, sizeof(v->err.text), "Browser's page loader stopped while loading this page (%s). "
                     "Try again; it starts afresh.", browser_exit_text(why));
        }
        set_field(v, keep);
        changed |= BROWSER_CHANGED_FIELD;
    }
    if (v->images_loading) {
        size_t i;

        v->images_loading = false;
        for (i = 0; i < v->doc.nimages; i++) {
            if (v->img[i].state == BROWSER_IMAGE_WAIT) {
                v->img[i].state = BROWSER_IMAGE_FAILED;
                web_copy(v->img[i].why, sizeof(v->img[i].why), "not loaded");
            }
        }
        changed |= BROWSER_CHANGED_IMAGES;
    }
    return changed | refresh_status(v);
}

/* ---- for browser_tabs.c ------------------------------------------------------------------ */

unsigned browser_view_priv_start(struct browser_view *v, const char *url, bool reload, int64_t now,
                                 struct browser_cmd *cmd)
{
    return start_load(v, url, reload ? BROWSER_NAV_RELOAD : BROWSER_NAV_NEW, reload ? v->hist.index : -1, false, now,
                      cmd);
}

unsigned browser_view_priv_show_start(struct browser_view *v)
{
    return show_start(v);
}

void browser_view_priv_drop_page(struct browser_view *v)
{
    drop_page(v);
}

unsigned browser_view_priv_status(struct browser_view *v)
{
    return refresh_status(v);
}

void browser_view_priv_note(struct browser_view *v, const char *text)
{
    note(v, text);
}

void browser_view_priv_field(struct browser_view *v)
{
    set_field(v, v->loading ? v->loading_url : v->state == BROWSER_START ? HOME_URL : browser_view_current_url(v));
}
