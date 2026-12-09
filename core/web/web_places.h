/*
 * What Browser 2.0 remembers beside web_store's file (home, bookmarks, the
 * twelve recent pages, which keeps its format so an older Browser and the
 * Library still read it): the browsing history and the reader's settings.
 * Each is a small versioned text file of its own beside it:
 *
 *   $POCKETOS_STATE_DIR/browser/history
 *       doors-browser-history 1
 *       <unix time, 0 when the clock was not set><TAB><url><TAB><title>
 *     newest first, at most WEB_VISITS_MAX. An address is in it once: a page
 *     opened again moves to the front. Pages of a private tab are never in it.
 *
 *   $POCKETOS_STATE_DIR/browser/prefs
 *       doors-browser-prefs 1
 *       text_size<TAB>0..3      the page's text: compact, standard, large, larger
 *       images<TAB>0|1          whether pictures are fetched
 *
 * Both are 0600 in the store's 0700 directory, written whole to a temporary
 * file, synced and renamed, and never read or written through a symbolic
 * link. Every address read back is checked with web_url_parse and must be
 * http or https; a line that is not understood is skipped. A file with
 * another first line is not used and is written over at the next save: a
 * history is not a bookmark. A file that cannot be read is left alone for
 * the run (web_file_read says which).
 *
 * No cookies, no page content, no form data, no searches beyond the address
 * of the results page a person opened - which is a visit like any other and
 * is removed with it.
 *
 * Pure C: tests/web_places_test.c.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETOS_WEB_PLACES_H
#define POCKETOS_WEB_PLACES_H

#include "web/web_doc.h"
#include "web/web_store.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WEB_VISITS_MAX 300
#define WEB_VISITS_FILE_MAX (512u * 1024u)
#define WEB_PREFS_FILE_MAX 4096u

/* The page's text size: an index, drawn by the screen (DS §70.6). */
#define WEB_TEXT_SIZE_COUNT 4
#define WEB_TEXT_SIZE_DEFAULT 1

struct web_visit {
    int64_t when;               /* unix seconds; 0: the clock was not set */
    char *url;                  /* heap, never NULL in a live entry */
    char title[WEB_TITLE_MAX];
};

struct web_visits {
    struct web_visit *v;        /* heap, newest first */
    int n;
    int cap;
    bool dirty;
    bool unreadable;            /* the file could not be read: not written this run */
};

struct web_prefs {
    int text_size;              /* 0 .. WEB_TEXT_SIZE_COUNT - 1 */
    bool images;
};

void web_visits_init(struct web_visits *vs);
void web_visits_free(struct web_visits *vs);
/* A page opened: to the front, once. Addresses longer than the store keeps
 * and anything that is not http(s) are not remembered. */
void web_visits_add(struct web_visits *vs, const char *url, const char *title, int64_t when);
void web_visits_remove(struct web_visits *vs, int index);
void web_visits_clear(struct web_visits *vs);
/* path NULL: $POCKETOS_STATE_DIR/browser/history. 0, or -1 (nothing loaded;
 * unreadable says whether the file must be left alone). */
int web_visits_load(struct web_visits *vs, const char *path);
/* 0, or -1 with errno. Does nothing and returns 0 when not dirty or unreadable. */
int web_visits_save(struct web_visits *vs, const char *path);
const char *web_visits_path(char *buf, size_t len);

void web_prefs_defaults(struct web_prefs *p);
/* path NULL: $POCKETOS_STATE_DIR/browser/prefs. Missing or bad: the defaults. */
void web_prefs_load(struct web_prefs *p, const char *path);
int web_prefs_save(const struct web_prefs *p, const char *path);
const char *web_prefs_path(char *buf, size_t len);

/* Whether needle is in hay, ASCII letters compared without case. An empty
 * needle is in everything. */
bool web_text_has(const char *hay, const char *needle);
/* A place's host without "www.", for a row's second line and a tile's
 * letter; the address itself when it has no host. */
const char *web_place_host(const char *url, char *buf, size_t len);

/* ---- small files, safely (also the tab session's, browser_tabs.c) -------- */

enum web_file_read {
    WEB_FILE_OK = 0,
    WEB_FILE_MISSING,
    WEB_FILE_BAD,               /* a link, not a regular file, too large, a NUL byte */
    WEB_FILE_UNREADABLE         /* there, and not to be written over */
};

/* The whole file, NUL-terminated, in *out (malloc'd). At most max bytes. */
enum web_file_read web_file_read(const char *path, size_t max, char **out, size_t *len);
/* Atomically, 0600, the directory made 0700. 0, or -1 with errno. */
int web_file_write(const char *path, const char *data, size_t len);
/* How many seconds ago the file was last written, by the wall clock; -1 when
 * it is not there (or is not a regular file), 0 when the clock says it is
 * from the future. */
long web_file_age(const char *path);
/* Remove the file (never a directory). Nothing there is not an error. */
void web_file_remove(const char *path);

/* ---- bookmarks: what web_store.h has no call for -------------------------- */

void web_store_remove_bookmark(struct web_store *s, int index);
void web_store_rename_bookmark(struct web_store *s, int index, const char *title);
/* Move one bookmark to another place in the list. */
void web_store_move_bookmark(struct web_store *s, int from, int to);

#endif
