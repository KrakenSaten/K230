/*
 * Browser 2.0's tabs, and what goes with them: the tab file, suggestions
 * for the address field, sending a form, finding words in a page, and the
 * settings, bookmark and history calls. See browser_view.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "browser_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HOME_URL "about:home"
#define TABS_HEADER "doors-browser-tabs 1"
#define TABS_FILE_MAX (256u * 1024u)
#define ALL_CHANGED                                                                                           \
    (BROWSER_CHANGED_STATE | BROWSER_CHANGED_DOC | BROWSER_CHANGED_IMAGES | BROWSER_CHANGED_STATUS |          \
     BROWSER_CHANGED_FIELD | BROWSER_CHANGED_START | BROWSER_CHANGED_TABS)

/* ---- parking ------------------------------------------------------------------------ */

static void fail_waiting(struct browser_image *img, size_t n, const char *why)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (img[i].state == BROWSER_IMAGE_WAIT) {
            img[i].state = BROWSER_IMAGE_FAILED;
            web_copy(img[i].why, sizeof(img[i].why), why);
        }
    }
}

/* The tab on screen, set aside. NULL when there is no memory: nothing moved. */
static struct browser_tab *park(struct browser_view *v)
{
    struct browser_tab *t = calloc(1, sizeof(*t));

    if (!t) {
        return NULL;
    }
    if (v->loading) {
        /* Asleep on what it was loading: BACK, FORWARD and RELOAD land on an
         * entry that is already in the list, a new page comes after it. */
        web_copy(v->resume, sizeof(v->resume), v->loading_url);
        v->resume_reload = v->nav != BROWSER_NAV_NEW;
        if ((v->nav == BROWSER_NAV_BACK || v->nav == BROWSER_NAV_FORWARD) && v->nav_target >= 0 &&
            v->nav_target < v->hist.count) {
            v->hist.index = v->nav_target;
        }
        v->loading = false;
    }
    if (v->images_loading) {
        fail_waiting(v->img, v->doc.nimages, "not loaded");
        v->images_loading = false;
    }
    t->hist = v->hist;
    web_history_init(&v->hist);
    t->state = v->state;
    t->doc = v->doc;
    web_doc_init(&v->doc);
    memcpy(t->doc_url, v->doc_url, sizeof(t->doc_url));
    t->doc_flags = v->doc_flags;
    t->doc_http = v->doc_http;
    t->doc_seq = v->doc_seq;
    memcpy(t->img, v->img, sizeof(t->img));
    memset(v->img, 0, sizeof(v->img));
    t->img_bytes = v->img_bytes;
    v->img_bytes = 0;
    t->err = v->err;
    t->nav_auto_https = v->nav_auto_https;
    t->private_tab = v->private_tab;
    memcpy(t->resume, v->resume, sizeof(t->resume));
    t->resume_reload = v->resume_reload;
    t->scroll = v->scroll;
    t->id = v->tab_id;
    t->seen = ++v->seen_counter;
    v->resume[0] = '\0';
    v->doc_url[0] = '\0';
    v->state = BROWSER_START;
    return t;
}

/* t becomes the tab on screen (the view must hold none) and is freed. */
static void unpark(struct browser_view *v, struct browser_tab *t)
{
    v->hist = t->hist;
    v->state = t->state;
    v->doc = t->doc;
    memcpy(v->doc_url, t->doc_url, sizeof(v->doc_url));
    v->doc_flags = t->doc_flags;
    v->doc_http = t->doc_http;
    v->doc_seq = t->doc_seq;
    memcpy(v->img, t->img, sizeof(v->img));
    v->img_bytes = t->img_bytes;
    v->images_loading = false;
    v->err = t->err;
    v->nav_auto_https = t->nav_auto_https;
    v->private_tab = t->private_tab;
    memcpy(v->resume, t->resume, sizeof(v->resume));
    v->resume_reload = t->resume_reload;
    v->scroll = t->scroll;
    v->tab_id = t->id;
    v->loading = false;
    v->frag[0] = '\0';
    v->scroll_block = -1;
    v->restore_scroll = -1;
    free(t);
}

static void free_tab(struct browser_tab *t)
{
    size_t i;

    if (!t) {
        return;
    }
    web_doc_free(&t->doc);
    for (i = 0; i < WEB_DOC_IMAGE_MAX; i++) {
        free(t->img[i].px);
    }
    web_history_free(&t->hist);
    free(t);
}

/* The parked tabs' pictures together stay under their limit: the tabs
 * longest unseen give theirs up, and say so where the pictures were. */
static void trim_parked_pictures(struct browser_view *v)
{
    for (;;) {
        size_t total = 0;
        struct browser_tab *oldest = NULL;
        size_t k;
        int i;

        for (i = 0; i < v->ntabs; i++) {
            struct browser_tab *t = v->tab[i];

            if (t && t->img_bytes > 0) {
                total += t->img_bytes;
                if (!oldest || t->seen < oldest->seen) {
                    oldest = t;
                }
            }
        }
        if (total <= BROWSER_PARKED_IMAGE_BYTES || !oldest) {
            return;
        }
        for (k = 0; k < WEB_DOC_IMAGE_MAX; k++) {
            if (oldest->img[k].px) {
                free(oldest->img[k].px);
                oldest->img[k].px = NULL;
                oldest->img[k].state = BROWSER_IMAGE_FAILED;
                web_copy(oldest->img[k].why, sizeof(oldest->img[k].why), "not kept: load the page again");
            }
        }
        oldest->img_bytes = 0;
    }
}

static void stop_cmd(struct browser_cmd *cmd, int seq)
{
    cmd->kind = BROWSER_CMD_STOP;
    cmd->seq = seq;
}

bool browser_view_any_private(const struct browser_view *v)
{
    int i;

    if (v->private_tab) {
        return true;
    }
    for (i = 0; i < v->ntabs; i++) {
        if (v->tab[i] && v->tab[i]->private_tab) {
            return true;
        }
    }
    return false;
}

int browser_view_tab_count(const struct browser_view *v)
{
    return v->ntabs;
}

/* ---- what a tab says of itself -------------------------------------------------------- */

void browser_view_tab_info(const struct browser_view *v, int index, struct browser_tab_info *out)
{
    const struct browser_tab *t = index >= 0 && index < v->ntabs ? v->tab[index] : NULL;
    bool active = index == v->active;
    enum browser_state state = active ? v->state : t ? t->state : BROWSER_START;
    const struct web_doc *doc = active ? &v->doc : t ? &t->doc : NULL;
    const char *doc_url = active ? v->doc_url : t ? t->doc_url : "";
    const char *resume = active ? (v->loading ? v->loading_url : v->resume) : t ? t->resume : "";
    const struct web_history *h = active ? &v->hist : t ? &t->hist : NULL;
    const struct browser_error *err = active ? &v->err : t ? &t->err : NULL;
    const struct web_history_entry *cur = h ? web_history_current(h) : NULL;
    bool priv = active ? v->private_tab : t ? t->private_tab : false;

    memset(out, 0, sizeof(*out));
    if (index < 0 || index >= v->ntabs || (!active && !t)) {
        return;
    }
    out->active = active;
    out->private_tab = priv;
    out->loading = active && v->loading;
    out->asleep = resume[0] != '\0' && !out->loading;
    out->state = state;
    if (resume[0]) {
        /* What it will be: the entry's own title when the list has one. */
        if (cur && strcmp(cur->url, resume) == 0 && cur->title[0] && strcmp(cur->title, resume) != 0 &&
            strcmp(cur->title, "Error") != 0) {
            web_copy(out->title, sizeof(out->title), cur->title);
        } else if (!web_search_query(resume, out->title, sizeof(out->title))) {
            web_place_host(resume, out->title, sizeof(out->title));
        }
        web_place_host(resume, out->host, sizeof(out->host));
        out->state = BROWSER_START;
    } else if (state == BROWSER_PAGE && doc) {
        web_place_host(doc_url, out->host, sizeof(out->host));
        web_copy(out->title, sizeof(out->title), doc->title[0] ? doc->title : out->host);
        out->secure = ((active ? v->doc_flags : t->doc_flags) & WEB_PAGE_SECURE) != 0;
        out->doc = doc;
    } else if (state == BROWSER_ERROR && err) {
        web_copy(out->title, sizeof(out->title), err->title);
        web_place_host(err->url, out->host, sizeof(out->host));
    } else {
        web_copy(out->title, sizeof(out->title), priv ? "Private tab" : "New tab");
    }
}

/* ---- new, select, close ---------------------------------------------------------------- */

static unsigned full_note(struct browser_view *v)
{
    browser_view_priv_note(v, "Eight tabs are open: close one to open another");
    return browser_view_priv_status(v);
}

/* A tab that shows the start page and has been nowhere. */
static void fresh(struct browser_view *v, bool private_tab)
{
    web_history_free(&v->hist);
    web_history_init(&v->hist);
    web_history_push(&v->hist, HOME_URL, "Start");
    v->private_tab = private_tab;
    v->resume[0] = '\0';
    v->resume_reload = false;
    v->scroll = 0;
    v->tab_id = v->next_tab_id++;
    v->nav_auto_https = false;
}

unsigned browser_view_tab_new(struct browser_view *v, bool private_tab, int64_t now, struct browser_cmd *cmd)
{
    bool busy = v->loading || v->images_loading;
    int seq = v->loading ? v->seq : v->doc_seq;
    struct browser_tab *t;

    (void)now;
    memset(cmd, 0, sizeof(*cmd));
    if (v->library) {
        return 0;
    }
    if (v->ntabs >= BROWSER_TABS_MAX) {
        return full_note(v);
    }
    t = park(v);
    if (!t) {
        return 0;
    }
    if (busy) {
        stop_cmd(cmd, seq);
    }
    v->tab[v->active] = t;
    v->active = v->ntabs++;
    v->tab[v->active] = NULL;
    fresh(v, private_tab);
    trim_parked_pictures(v);
    browser_view_priv_note(v, NULL);
    return ALL_CHANGED | browser_view_priv_show_start(v);
}

unsigned browser_view_resume(struct browser_view *v, int64_t now, struct browser_cmd *cmd)
{
    char url[WEB_URL_MAX];
    int scroll = v->scroll;
    unsigned changed;

    memset(cmd, 0, sizeof(*cmd));
    if (!v->resume[0] || v->loading) {
        return 0;
    }
    web_copy(url, sizeof(url), v->resume);
    changed = browser_view_priv_start(v, url, v->resume_reload, now, cmd);
    if (cmd->kind == BROWSER_CMD_OPEN) {
        v->restore_scroll = scroll;
    }
    return changed;
}

unsigned browser_view_tab_select(struct browser_view *v, int index, int64_t now, struct browser_cmd *cmd)
{
    bool busy = v->loading || v->images_loading;
    int seq = v->loading ? v->seq : v->doc_seq;
    struct browser_tab *old;
    unsigned changed = ALL_CHANGED;

    memset(cmd, 0, sizeof(*cmd));
    if (index < 0 || index >= v->ntabs || index == v->active || !v->tab[index]) {
        return 0;
    }
    old = park(v);
    if (!old) {
        return 0;
    }
    v->tab[v->active] = old;
    unpark(v, v->tab[index]);
    v->tab[index] = NULL;
    v->active = index;
    trim_parked_pictures(v);
    browser_view_priv_note(v, NULL);
    if (v->resume[0]) {
        changed |= browser_view_resume(v, now, cmd);
    } else {
        /* Its page is here already: drawn again, and read on from where it
         * was left. */
        v->restore_scroll = v->scroll;
    }
    if (cmd->kind == BROWSER_CMD_NONE && busy) {
        stop_cmd(cmd, seq);
    }
    browser_view_priv_field(v);
    return changed | browser_view_priv_status(v);
}

unsigned browser_view_tab_close(struct browser_view *v, int index, int64_t now, struct browser_cmd *cmd)
{
    bool was_private;
    unsigned changed = BROWSER_CHANGED_TABS;
    int i;

    memset(cmd, 0, sizeof(*cmd));
    if (index < 0 || index >= v->ntabs) {
        return 0;
    }
    was_private = index == v->active ? v->private_tab : v->tab[index] && v->tab[index]->private_tab;
    if (v->ntabs == 1) {
        /* The last tab: one new tab takes its place. */
        if (v->loading || v->images_loading) {
            stop_cmd(cmd, v->loading ? v->seq : v->doc_seq);
            v->loading = false;
        }
        browser_view_priv_drop_page(v);
        fresh(v, false);
        browser_view_priv_note(v, NULL);
        changed |= ALL_CHANGED | browser_view_priv_show_start(v);
    } else {
        if (index == v->active) {
            int next = index + 1 < v->ntabs ? index + 1 : index - 1;

            changed |= browser_view_tab_select(v, next, now, cmd);
            if (v->active != next) {
                return 0; /* no memory to move a tab: nothing closed */
            }
        }
        free_tab(v->tab[index]);
        for (i = index; i + 1 < v->ntabs; i++) {
            v->tab[i] = v->tab[i + 1];
        }
        v->tab[v->ntabs - 1] = NULL;
        v->ntabs--;
        if (v->active > index) {
            v->active--;
        }
    }
    /* The last private tab takes the private session with it. */
    if (was_private && !browser_view_any_private(v) && v->helper_proto >= 2) {
        cmd->forget = true;
    }
    return changed | browser_view_priv_status(v);
}

unsigned browser_view_open_in_tab(struct browser_view *v, const char *url, bool private_tab, bool background,
                                  int64_t now, struct browser_cmd *cmd)
{
    struct web_url u;
    char abs[WEB_URL_MAX];
    struct browser_tab *t;
    unsigned changed;

    memset(cmd, 0, sizeof(*cmd));
    if (v->library || !url || web_url_parse(url, &u) != WEB_URL_OK ||
        (u.scheme != WEB_SCHEME_HTTP && u.scheme != WEB_SCHEME_HTTPS) || web_url_format(&u, abs, sizeof(abs)) < 0) {
        return 0;
    }
    if (v->ntabs >= BROWSER_TABS_MAX) {
        return full_note(v);
    }
    if (!background) {
        struct browser_cmd open;

        changed = browser_view_tab_new(v, private_tab, now, cmd);
        if (!changed) {
            return 0;
        }
        changed |= browser_view_open(v, abs, now, &open);
        if (open.kind == BROWSER_CMD_OPEN) {
            open.forget = open.forget || cmd->forget;
            *cmd = open; /* an open replaces whatever the helper was loading */
        }
        return changed;
    }
    t = calloc(1, sizeof(*t));
    if (!t) {
        return 0;
    }
    web_history_init(&t->hist);
    web_history_push(&t->hist, HOME_URL, "Start");
    web_doc_init(&t->doc);
    t->state = BROWSER_START;
    t->private_tab = private_tab;
    web_copy(t->resume, sizeof(t->resume), abs);
    t->id = v->next_tab_id++;
    t->seen = 0;
    v->tab[v->ntabs++] = t;
    browser_view_priv_note(v, private_tab ? "Opened in a private tab" : "Opened in a new tab");
    return BROWSER_CHANGED_TABS | browser_view_priv_status(v);
}

/* ---- the tab file ----------------------------------------------------------------------- */

struct out {
    char *buf;
    size_t n;
    size_t cap;
    bool over;
};

static void put(struct out *o, const char *s)
{
    size_t n = strlen(s);

    if (o->over || o->n + n + 1 > o->cap) {
        o->over = true;
        return;
    }
    memcpy(o->buf + o->n, s, n);
    o->n += n;
    o->buf[o->n] = '\0';
}

/* A title on a line of the file: no separators. */
static void put_title(struct out *o, const char *s)
{
    char t[WEB_TITLE_MAX];
    size_t i;

    web_copy(t, sizeof(t), s);
    for (i = 0; t[i]; i++) {
        if (t[i] == '\t' || t[i] == '\n' || t[i] == '\r') {
            t[i] = ' ';
        }
    }
    put(o, t);
}

static void put_tab(struct out *o, const struct web_history *h, const char *resume, bool active, bool private_tab,
                    int scroll)
{
    const struct web_history_entry *cur = web_history_current(h);
    bool extra = resume[0] && !(cur && strcmp(cur->url, resume) == 0);
    int last = extra ? h->index : h->count - 1;
    int index = extra ? h->index + 1 : h->index;
    char line[96];
    int i;

    snprintf(line, sizeof(line), "tab\t%d\t%d\t%d\t%d\n", active ? 1 : 0, private_tab ? 1 : 0, index < 0 ? 0 : index,
             scroll < 0 ? 0 : scroll);
    put(o, line);
    for (i = 0; i <= last && i < h->count; i++) {
        if (strlen(h->e[i].url) >= WEB_STORE_URL_MAX) {
            /* Too long to keep: the list is cut here rather than left with a
             * hole, and the tab wakes on what is before it. */
            break;
        }
        put(o, "entry\t");
        put(o, h->e[i].url);
        put(o, "\t");
        put_title(o, h->e[i].title);
        put(o, "\n");
    }
    if (extra && strlen(resume) < WEB_STORE_URL_MAX) {
        put(o, "entry\t");
        put(o, resume);
        put(o, "\t\n");
    }
}

int browser_view_session_save(const struct browser_view *v, const char *path, bool with_private)
{
    struct out o = { malloc(TABS_FILE_MAX), 0, TABS_FILE_MAX, false };
    int rc;
    int i;

    if (!o.buf) {
        return -1;
    }
    put(&o, TABS_HEADER "\n");
    for (i = 0; i < v->ntabs; i++) {
        if (i == v->active) {
            if (with_private || !v->private_tab) {
                put_tab(&o, &v->hist, v->loading ? v->loading_url : v->resume, true, v->private_tab, v->scroll);
            }
        } else if (v->tab[i] && (with_private || !v->tab[i]->private_tab)) {
            put_tab(&o, &v->tab[i]->hist, v->tab[i]->resume, false, v->tab[i]->private_tab, v->tab[i]->scroll);
        }
    }
    rc = o.over ? -1 : web_file_write(path, o.buf, o.n);
    free(o.buf);
    return rc;
}

static int session_load(struct browser_view *v, const char *path);

static bool entry_url_ok(const char *u)
{
    struct web_url parsed;

    return strlen(u) < WEB_STORE_URL_MAX && web_url_parse(u, &parsed) == WEB_URL_OK;
}

/* A tab read from the file is whole: wake it on its current entry, unless
 * that is the start page. */
static void settle(struct browser_tab *t, int index)
{
    const struct web_history_entry *cur;

    if (t->hist.count == 0) {
        web_history_push(&t->hist, HOME_URL, "Start");
    }
    t->hist.index = index >= 0 && index < t->hist.count ? index : t->hist.count - 1;
    cur = web_history_current(&t->hist);
    if (cur && strcmp(cur->url, HOME_URL) != 0) {
        web_copy(t->resume, sizeof(t->resume), cur->url);
        t->resume_reload = true;
    }
}

int browser_view_session_load(struct browser_view *v, const char *path, bool once)
{
    int n = 0;

    if (!once || (web_file_age(path) >= 0 && web_file_age(path) <= BROWSER_RESTART_KEEP_S)) {
        n = session_load(v, path);
    }
    if (once) {
        web_file_remove(path);
    }
    return n;
}

static int session_load(struct browser_view *v, const char *path)
{
    struct browser_tab *got[BROWSER_TABS_MAX];
    int index_of[BROWSER_TABS_MAX];
    struct browser_tab *t = NULL;
    char *buf;
    char *line;
    char *save = NULL;
    int n = 0;
    int active = 0;
    int ln = 0;
    int i;

    /* Only into a Browser that has just opened. */
    if (v->library || v->ntabs != 1 || v->state != BROWSER_START || v->loading || v->hist.count > 1 ||
        web_file_read(path, TABS_FILE_MAX, &buf, NULL) != WEB_FILE_OK) {
        return 0;
    }
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *f[5];
        int nf = 0;
        char *p = line;

        if (++ln == 1) {
            if (strcmp(line, TABS_HEADER) != 0) {
                break;
            }
            continue;
        }
        while (nf < 5) {
            char *tab = strchr(p, '\t');

            f[nf++] = p;
            if (!tab) {
                break;
            }
            *tab = '\0';
            p = tab + 1;
        }
        if (strcmp(f[0], "tab") == 0 && nf == 5) {
            if (n >= BROWSER_TABS_MAX) {
                t = NULL;
                continue;
            }
            t = calloc(1, sizeof(*t));
            if (!t) {
                break;
            }
            web_history_init(&t->hist);
            web_doc_init(&t->doc);
            t->state = BROWSER_START;
            t->private_tab = strcmp(f[2], "1") == 0;
            t->scroll = atoi(f[4]) > 0 && atoi(f[4]) < 10000000 ? atoi(f[4]) : 0;
            t->id = v->next_tab_id++;
            if (strcmp(f[1], "1") == 0) {
                active = n;
            }
            index_of[n] = atoi(f[3]);
            got[n++] = t;
        } else if (strcmp(f[0], "entry") == 0 && nf >= 2 && t && t->hist.count < WEB_HISTORY_MAX &&
                   entry_url_ok(f[1])) {
            char title[WEB_TITLE_MAX];

            web_copy(title, sizeof(title), nf >= 3 ? f[2] : "");
            title[web_utf8_sanitize(title, strlen(title), title, false)] = '\0';
            web_history_push(&t->hist, f[1], title);
        }
    }
    free(buf);
    if (n == 0) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        settle(got[i], index_of[i]);
    }
    /* The one empty tab the view opened with gives way to these. */
    web_history_free(&v->hist);
    for (i = 0; i < n; i++) {
        v->tab[i] = got[i];
    }
    v->ntabs = n;
    v->active = active;
    unpark(v, v->tab[active]);
    v->tab[active] = NULL;
    v->state = BROWSER_START;
    browser_view_priv_field(v);
    browser_view_priv_status(v);
    return n;
}

/* ---- suggestions ------------------------------------------------------------------------- */

static bool suggested(const struct browser_suggestion *out, int n, const char *url)
{
    int i;

    for (i = 0; i < n; i++) {
        if (strcmp(out[i].url, url) == 0) {
            return true;
        }
    }
    return false;
}

int browser_view_suggest(const struct browser_view *v, const char *typed, struct browser_suggestion *out, int max)
{
    char q[WEB_SEARCH_QUERY_MAX + 1];
    const char *s = typed ? typed : "";
    size_t len;
    int n = 0;
    int i;

    if (max > BROWSER_SUGGEST_MAX) {
        max = BROWSER_SUGGEST_MAX;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    web_copy(q, sizeof(q), s);
    len = strlen(q);
    while (len > 0 && (q[len - 1] == ' ' || q[len - 1] == '\t')) {
        q[--len] = '\0';
    }
    if (len == 0 || max <= 0 || v->library) {
        return 0;
    }
    memset(out, 0, sizeof(*out) * (size_t)max);
    /* What Enter does comes first, said as what it is. */
    if (web_input_is_search(q)) {
        char url[WEB_URL_MAX];

        if (web_search_url(q, url, sizeof(url)) > 0 && strlen(url) < sizeof(out[0].url)) {
            out[n].kind = BROWSER_SUGGEST_SEARCH;
            web_copy(out[n].title, sizeof(out[n].title), q);
            web_copy(out[n].url, sizeof(out[n].url), url);
            n++;
        }
    } else {
        struct web_url u;
        char url[WEB_URL_MAX];

        if (web_url_from_input(q, &u) == WEB_URL_OK && web_url_format(&u, url, sizeof(url)) > 0 &&
            strlen(url) < sizeof(out[0].url)) {
            out[n].kind = BROWSER_SUGGEST_GO;
            web_copy(out[n].title, sizeof(out[n].title), url);
            web_copy(out[n].url, sizeof(out[n].url), url);
            n++;
        }
    }
    for (i = 0; i < v->store.nbookmark && n < max; i++) {
        const struct web_place *b = &v->store.bookmark[i];

        if ((web_text_has(b->title, q) || web_text_has(b->url, q)) && !suggested(out, n, b->url)) {
            out[n].kind = BROWSER_SUGGEST_BOOKMARK;
            web_copy(out[n].title, sizeof(out[n].title), b->title[0] ? b->title : b->url);
            web_copy(out[n].url, sizeof(out[n].url), b->url);
            n++;
        }
    }
    for (i = 0; i < v->visits.n && n < max; i++) {
        const struct web_visit *h = &v->visits.v[i];

        if ((web_text_has(h->title, q) || web_text_has(h->url, q)) && !suggested(out, n, h->url)) {
            out[n].kind = BROWSER_SUGGEST_HISTORY;
            web_copy(out[n].title, sizeof(out[n].title), h->title[0] ? h->title : h->url);
            web_copy(out[n].url, sizeof(out[n].url), h->url);
            n++;
        }
    }
    return n;
}

/* ---- forms ------------------------------------------------------------------------------- */

unsigned browser_view_submit(struct browser_view *v, int index, const char *text, int64_t now,
                             struct browser_cmd *cmd)
{
    static const char hex[] = "0123456789ABCDEF";
    const struct web_form *f;
    char url[WEB_URL_MAX];
    const char *action;
    size_t an;
    size_t o;
    size_t i;

    memset(cmd, 0, sizeof(*cmd));
    if (v->state != BROWSER_PAGE || index < 0 || (size_t)index >= v->doc.nforms) {
        return 0;
    }
    f = &v->doc.forms[index];
    action = web_doc_link_url(&v->doc, f->action, &an);
    if (!action || an + strlen(f->hidden) + strlen(f->name) + 8 >= sizeof(url)) {
        return 0;
    }
    memcpy(url, action, an);
    o = an;
    /* A GET form's fields are the whole query. */
    for (i = 0; i < o; i++) {
        if (url[i] == '?' || url[i] == '#') {
            o = i;
            break;
        }
    }
    url[o++] = '?';
    memcpy(url + o, f->hidden, strlen(f->hidden));
    o += strlen(f->hidden);
    if (f->has_field) {
        const char *t = text ? text : "";
        size_t n = strlen(t);

        if (n > WEB_SEARCH_QUERY_MAX) {
            n = WEB_SEARCH_QUERY_MAX;
            while (n > 0 && ((unsigned char)t[n] & 0xc0) == 0x80) {
                n--;
            }
        }
        if (f->hidden[0]) {
            url[o++] = '&';
        }
        memcpy(url + o, f->name, strlen(f->name));
        o += strlen(f->name);
        url[o++] = '=';
        for (i = 0; i < n; i++) {
            unsigned char c = (unsigned char)t[i];

            if (o + 4 >= sizeof(url)) {
                return 0;
            }
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
                c == '_' || c == '~' || c == '*') {
                url[o++] = (char)c;
            } else if (c == ' ') {
                url[o++] = '+';
            } else {
                url[o++] = '%';
                url[o++] = hex[c >> 4];
                url[o++] = hex[c & 15];
            }
        }
    }
    url[o] = '\0';
    return browser_view_open(v, url, now, cmd);
}

/* ---- find in page ------------------------------------------------------------------------ */

char *browser_block_text(const struct web_doc *d, size_t block)
{
    const struct web_block *b;
    size_t total = 0;
    size_t r;
    size_t o = 0;
    char *text;

    if (block >= d->nblocks) {
        return NULL;
    }
    b = &d->blocks[block];
    if (b->type == WEB_BLOCK_IMAGE) {
        const char *alt = b->image >= 0 && (size_t)b->image < d->nimages ? d->images[b->image].alt : "";

        return alt[0] ? strdup(alt) : NULL;
    }
    if (b->type == WEB_BLOCK_RULE || b->type == WEB_BLOCK_FORM) {
        return NULL;
    }
    for (r = b->run_first; r < b->run_first + b->run_count; r++) {
        total += d->runs[r].len + 3;
    }
    if (total == 0) {
        return NULL;
    }
    text = malloc(total + 1);
    if (!text) {
        return NULL;
    }
    for (r = b->run_first; r < b->run_first + b->run_count; r++) {
        /* A row's cells are told apart in the copy, as on the screen. */
        if ((d->runs[r].flags & WEB_RUN_CELL) && r != b->run_first) {
            memcpy(text + o, " | ", 3);
            o += 3;
        }
        memcpy(text + o, d->text + d->runs[r].off, d->runs[r].len);
        o += d->runs[r].len;
    }
    text[o] = '\0';
    return text;
}

static int low(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

void browser_find_run(struct browser_find *f, const struct web_doc *d, const char *q)
{
    size_t qn;
    size_t b;

    memset(f, 0, sizeof(*f));
    f->current = -1;
    while (q && (*q == ' ' || *q == '\t')) {
        q++;
    }
    web_copy(f->q, sizeof(f->q), q ? q : "");
    qn = strlen(f->q);
    while (qn > 0 && f->q[qn - 1] == ' ') {
        f->q[--qn] = '\0';
    }
    if (qn == 0 || !d) {
        return;
    }
    for (b = 0; b < d->nblocks && f->count < BROWSER_FIND_HITS_MAX; b++) {
        char *text = browser_block_text(d, b);
        size_t i;

        if (!text) {
            continue;
        }
        for (i = 0; text[i] && f->count < BROWSER_FIND_HITS_MAX; i++) {
            size_t k;

            for (k = 0; k < qn && text[i + k] && low((unsigned char)text[i + k]) == low((unsigned char)f->q[k]);
                 k++) {
            }
            if (k == qn) {
                f->hit[f->count].block = (uint32_t)b;
                f->hit[f->count].off = (uint32_t)i;
                f->count++;
                i += qn - 1;
            }
        }
        free(text);
    }
}

const struct browser_find_hit *browser_find_step(struct browser_find *f, int dir)
{
    if (f->count <= 0) {
        f->current = -1;
        return NULL;
    }
    if (f->current < 0) {
        f->current = dir >= 0 ? 0 : f->count - 1;
    } else {
        f->current = (f->current + (dir >= 0 ? 1 : f->count - 1)) % f->count;
    }
    return &f->hit[f->current];
}

/* ---- settings, bookmarks, history --------------------------------------------------------- */

unsigned browser_view_set_text_size(struct browser_view *v, int size)
{
    if (size < 0) {
        size = 0;
    }
    if (size >= WEB_TEXT_SIZE_COUNT) {
        size = WEB_TEXT_SIZE_COUNT - 1;
    }
    if (size == v->prefs.text_size) {
        return 0;
    }
    v->prefs.text_size = size;
    v->prefs_dirty = true;
    return BROWSER_CHANGED_RENDER;
}

unsigned browser_view_set_images(struct browser_view *v, bool on)
{
    if (on == v->prefs.images) {
        return 0;
    }
    v->prefs.images = on;
    v->prefs_dirty = true;
    browser_view_priv_note(v, on ? "Pictures on: they load with the next page"
                                 : "Pictures off: pages load without them");
    return browser_view_priv_status(v);
}

unsigned browser_view_load_images(struct browser_view *v, int64_t now, struct browser_cmd *cmd)
{
    memset(cmd, 0, sizeof(*cmd));
    if (v->state != BROWSER_PAGE) {
        return 0;
    }
    v->images_once = true;
    return browser_view_reload(v, now, cmd);
}

unsigned browser_view_bookmark_remove(struct browser_view *v, int index)
{
    if (index < 0 || index >= v->store.nbookmark) {
        return 0;
    }
    web_store_remove_bookmark(&v->store, index);
    v->store_dirty = true;
    return BROWSER_CHANGED_START | BROWSER_CHANGED_STATUS;
}

unsigned browser_view_bookmark_rename(struct browser_view *v, int index, const char *title)
{
    if (index < 0 || index >= v->store.nbookmark || !title || !title[0]) {
        return 0;
    }
    web_store_rename_bookmark(&v->store, index, title);
    v->store_dirty = true;
    return BROWSER_CHANGED_START;
}

unsigned browser_view_bookmark_move(struct browser_view *v, int from, int to)
{
    if (from < 0 || from >= v->store.nbookmark || to < 0 || to >= v->store.nbookmark || from == to) {
        return 0;
    }
    web_store_move_bookmark(&v->store, from, to);
    v->store_dirty = true;
    return BROWSER_CHANGED_START;
}

unsigned browser_view_history_remove(struct browser_view *v, int index)
{
    if (index < 0 || index >= v->visits.n) {
        return 0;
    }
    web_visits_remove(&v->visits, index);
    return BROWSER_CHANGED_START;
}

unsigned browser_view_history_clear(struct browser_view *v)
{
    web_visits_clear(&v->visits);
    web_store_clear_recent(&v->store);
    v->store_dirty = true;
    return BROWSER_CHANGED_START;
}
