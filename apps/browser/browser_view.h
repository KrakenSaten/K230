/*
 * What the Browser shows and allows, decided without LVGL: the page on
 * screen, the back/forward list, what the address field says, the status
 * line and the header hint, the error pages and their words, and what to
 * ask the helper next. browser_app.c draws it; browser_session.c feeds it.
 *
 * NAVIGATION. The back/forward list (web_history) changes only when a page
 * or an error for it actually arrives, so a load that is stopped, or that is
 * replaced by another before it answers, leaves the list as it was. A page
 * that failed is an entry like any other, so BACK leaves it. Redirects
 * replace the address of the entry with where the page really came from.
 *
 * STOP ends the load at once on screen: the page that was there stays (or
 * the start page, when there was none), and anything that arrives for the
 * stopped load later is dropped by its sequence number.
 *
 * PICTURES belong to the page on screen and nothing else: at most
 * BROWSER_IMAGE_BYTES in all, freed with the page.
 *
 * TABS (Browser 2.0, browser_tabs.c). Up to BROWSER_TABS_MAX, each with its
 * own back/forward list, page, pictures and reading position. The tab on
 * screen lives in the view's own fields, as the one page always did; the
 * others are parked (struct browser_tab) and change places with it. There is
 * one helper and it loads one page at a time, so only the tab on screen
 * loads: a tab left while loading, a link opened in a background tab and a
 * tab restored from the last run are ASLEEP - they hold the address to load
 * (resume) and load it when they are next shown. Memory is bounded by the
 * tabs' own limits: a parked tab keeps its document (about 340 KB at worst)
 * and its pictures only while all parked pictures fit BROWSER_PARKED_IMAGE_BYTES;
 * past that the tabs longest unseen give theirs up.
 *
 * A PRIVATE tab leaves nothing behind: its pages are not put in the history
 * or the recent list, it is never written to the tab file, and the helper
 * gives it a session of its own (cookies, connections) that is ended when
 * the last private tab closes.
 *
 * Pure C: tests/browser_view_test.c, tests/browser_tabs_test.c.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef BROWSER_VIEW_H
#define BROWSER_VIEW_H

#include "web/web_doc.h"
#include "web/web_history.h"
#include "web/web_library.h"
#include "web/web_places.h"
#include "web/web_proto.h"
#include "web/web_store.h"
#include "web/web_url.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* All the pictures of one page together, in the shell. */
#define BROWSER_IMAGE_BYTES (3u * 1024u * 1024u)
#define BROWSER_STATUS_MAX 160
#define BROWSER_ERROR_TEXT_MAX 400
#define BROWSER_HINT_MAX 24
/* How many helper failures in a minute before Browser stops restarting it. */
#define BROWSER_CRASH_LIMIT 4

#define BROWSER_CHANGED_STATE 0x01   /* what the viewport shows (start, page, error) */
#define BROWSER_CHANGED_DOC 0x02     /* a new page document */
#define BROWSER_CHANGED_IMAGES 0x04  /* a picture arrived or was given up */
#define BROWSER_CHANGED_STATUS 0x08  /* status line, hint, buttons */
#define BROWSER_CHANGED_FIELD 0x10   /* the address field's text */
#define BROWSER_CHANGED_START 0x20   /* the start page's lists */
/* The helper was ended because it did not answer a STOP while a newer page
 * was already asked for: start a new one and send browser_view_resend(). */
#define BROWSER_CHANGED_RESTART 0x40
#define BROWSER_CHANGED_SCROLL 0x80   /* go to scroll_block (a #fragment on this page) */
#define BROWSER_CHANGED_TABS 0x100    /* the set of tabs, or which one is shown */
#define BROWSER_CHANGED_RENDER 0x200  /* the page is drawn again as it is (text size) */

#define BROWSER_TABS_MAX 8
/* The pictures of all the tabs not on screen together. */
#define BROWSER_PARKED_IMAGE_BYTES (6u * 1024u * 1024u)
#define BROWSER_FIND_MAX 64
#define BROWSER_FIND_HITS_MAX 200
#define BROWSER_SUGGEST_MAX 6
#define BROWSER_FRAG_MAX (WEB_ANCHOR_MAX * 3 + 4)

enum browser_state {
    BROWSER_START = 0,
    BROWSER_PAGE,
    BROWSER_ERROR
};

enum browser_exit {
    BROWSER_EXIT_NORMAL = 0,
    BROWSER_EXIT_START,     /* the helper could not be started */
    BROWSER_EXIT_CRASHED,
    BROWSER_EXIT_HUNG,
    BROWSER_EXIT_PROTOCOL
};

enum browser_image_state {
    BROWSER_IMAGE_NONE = 0, /* not asked for (or no helper directory) */
    BROWSER_IMAGE_WAIT,
    BROWSER_IMAGE_READY,
    BROWSER_IMAGE_FAILED
};

struct browser_image {
    enum browser_image_state state;
    uint16_t *px;           /* w * h RGB565, owned */
    int w;
    int h;
    char why[48];
};

enum browser_nav {
    BROWSER_NAV_NEW = 0,
    BROWSER_NAV_BACK,
    BROWSER_NAV_FORWARD,
    BROWSER_NAV_RELOAD
};

enum browser_cmd_kind {
    BROWSER_CMD_NONE = 0,
    BROWSER_CMD_OPEN,
    BROWSER_CMD_STOP
};

/* What the app must tell the helper. */
struct browser_cmd {
    enum browser_cmd_kind kind;
    int seq;
    int max_width;
    bool images;
    bool private_tab;               /* OPEN: fetch in the private session */
    bool forget;                    /* with any kind, NONE too: end the private session */
    char url[WEB_URL_MAX];
};

struct browser_error {
    enum web_fail fail;
    bool helper;                    /* the helper failed, not the page */
    char title[64];
    char text[BROWSER_ERROR_TEXT_MAX];
    char detail[WEB_FAIL_TEXT_MAX];
    char url[WEB_URL_MAX];
    char alt_url[WEB_URL_MAX];      /* "try http:// (not secure)", only when asked for by the person */
};

/* A tab that is not the one on screen: what the view holds for the one that
 * is, set aside. */
struct browser_tab {
    struct web_history hist;
    enum browser_state state;
    struct web_doc doc;
    char doc_url[WEB_URL_MAX];
    unsigned doc_flags;
    int doc_http;
    int doc_seq;
    struct browser_image img[WEB_DOC_IMAGE_MAX];
    size_t img_bytes;
    bool images_loading;
    struct browser_error err;
    bool nav_auto_https;
    bool private_tab;
    char resume[WEB_URL_MAX];       /* asleep: the address to load when shown */
    bool resume_reload;             /* ... in place of the current entry, not after it */
    int scroll;                     /* how far down the page was read */
    unsigned id;                    /* stable while the app is open */
    unsigned seen;                  /* a counter: larger is more recently shown */
};

/* One place a search of the page found its words. */
struct browser_find_hit {
    uint32_t block;
    uint32_t off;                   /* bytes into the block's text */
};

struct browser_find {
    char q[BROWSER_FIND_MAX];
    struct browser_find_hit hit[BROWSER_FIND_HITS_MAX];
    int count;
    int current;                    /* -1 when there is none */
};

enum browser_suggest_kind {
    BROWSER_SUGGEST_GO = 0,         /* what was typed, as an address */
    BROWSER_SUGGEST_SEARCH,         /* what was typed, as a search */
    BROWSER_SUGGEST_BOOKMARK,
    BROWSER_SUGGEST_HISTORY
};

struct browser_suggestion {
    enum browser_suggest_kind kind;
    char title[WEB_TITLE_MAX];
    char url[WEB_STORE_URL_MAX];
};

/* What the tab strip and the tab cards say of one tab. */
struct browser_tab_info {
    char title[WEB_TITLE_MAX];
    char host[WEB_HOST_MAX];
    enum browser_state state;
    bool active;
    bool private_tab;
    bool asleep;
    bool loading;
    bool secure;
    const struct web_doc *doc;      /* its page, or NULL */
};

struct browser_view {
    /* LIBRARY MODE (docs/apps/LIBRARY.md): the same screen reading an offline
     * collection through pos-library. The field is a search box, pages are
     * entries of the collection (core/web/web_library.h), the words say
     * "offline" where Browser's say "secure", and the default bookmarks are
     * not Browser's. Set by browser_view_set_library() after init. */
    bool library;
    struct web_store store;
    char store_path[512];           /* "" : web_store_path() */
    bool store_fresh;               /* no file yet: the defaults are in the store */
    bool store_dirty;
    bool store_aside;               /* the file was not understood: kept as <file>.bad at the next save */
    bool store_unreadable;          /* the file could not be read: never written over this run */
    struct web_history hist;

    enum browser_state state;
    struct web_doc doc;             /* valid in BROWSER_PAGE */
    char doc_url[WEB_URL_MAX];
    unsigned doc_flags;
    int doc_http;
    int doc_seq;
    struct browser_image img[WEB_DOC_IMAGE_MAX];
    size_t img_bytes;
    bool images_loading;
    struct browser_error err;       /* valid in BROWSER_ERROR */

    bool loading;
    int seq;                        /* the load in flight, or the last one */
    int next_seq;
    enum browser_nav nav;
    int nav_target;                 /* the history index BACK/FORWARD will land on */
    bool nav_auto_https;            /* the address was typed without a scheme */
    char loading_url[WEB_URL_MAX];
    long bytes;
    char stage[16];
    int64_t load_started;

    int max_width;                  /* what pictures are scaled to, from the app */
    bool images_wanted;
    char features[32];              /* what the helper said it can do */
    bool helper_up;
    int crashes;                    /* helper failures in the current minute */
    int64_t crash_window;

    char field[WEB_URL_MAX];        /* what the address field shows */
    char status[BROWSER_STATUS_MAX];
    const char *hint;               /* the header hint: a literal */
    char note[BROWSER_STATUS_MAX];  /* a one-off word in the status line ("mailto: links ...") */

    /* ---- Browser 2.0 ---- */
    struct browser_tab *tab[BROWSER_TABS_MAX];  /* parked tabs; NULL at `active` */
    int ntabs;                      /* at least 1 */
    int active;
    bool private_tab;               /* the tab on screen */
    char resume[WEB_URL_MAX];       /* the tab on screen is asleep on this address */
    bool resume_reload;
    int scroll;                     /* the app's: how far down the page is read */
    unsigned tab_id;
    unsigned next_tab_id;
    unsigned seen_counter;
    int helper_proto;               /* what the helper's hello said */
    bool forget_due;                /* the private session is to be ended with the next command */
    struct web_visits visits;
    char visits_path[512];          /* "" : web_visits_path() */
    struct web_prefs prefs;
    char prefs_path[512];           /* "" : web_prefs_path() */
    bool prefs_dirty;
    bool images_once;               /* the next load fetches pictures whatever the setting */
    int64_t wall;                   /* unix seconds from the app, 0 when the clock is not set */
    char frag[BROWSER_FRAG_MAX];    /* the #name the load in flight was asked with */
    int scroll_block;               /* BROWSER_CHANGED_SCROLL: the block to show */
    int restore_scroll;             /* a reading position to return to when the page in flight is drawn, or -1 */
};

/* Load the remembered state (store_path NULL: the default file) and show the
 * start page. why gets a reason when the file was not usable. */
void browser_view_init(struct browser_view *v, const char *store_path, char *why, size_t whylen);
void browser_view_free(struct browser_view *v);
/* Library mode, right after init: a store that did not exist yet starts
 * with no bookmarks rather than Browser's two. */
void browser_view_set_library(struct browser_view *v);

/* The address field's text, from the person. On success cmd says what to
 * do; on a malformed address the view shows an error page and cmd is NONE.
 * In Library mode the text is a search: an empty one does nothing. */
unsigned browser_view_go(struct browser_view *v, const char *typed, int64_t now, struct browser_cmd *cmd);
/* A link of the page on screen, by index. */
unsigned browser_view_follow(struct browser_view *v, int link, int64_t now, struct browser_cmd *cmd);
/* An address from the start page (a bookmark or a recent page). */
unsigned browser_view_open(struct browser_view *v, const char *url, int64_t now, struct browser_cmd *cmd);
unsigned browser_view_back(struct browser_view *v, int64_t now, struct browser_cmd *cmd);
unsigned browser_view_forward(struct browser_view *v, int64_t now, struct browser_cmd *cmd);
unsigned browser_view_reload(struct browser_view *v, int64_t now, struct browser_cmd *cmd);
unsigned browser_view_stop(struct browser_view *v, struct browser_cmd *cmd);
unsigned browser_view_home(struct browser_view *v, int64_t now, struct browser_cmd *cmd);
/* The error page's second button: the http:// address, asked for by the person. */
unsigned browser_view_try_insecure(struct browser_view *v, int64_t now, struct browser_cmd *cmd);
unsigned browser_view_toggle_bookmark(struct browser_view *v);
unsigned browser_view_clear_recent(struct browser_view *v);

bool browser_view_can_back(const struct browser_view *v);
bool browser_view_can_forward(const struct browser_view *v);
bool browser_view_is_bookmark(const struct browser_view *v);
/* The address of what is on screen ("about:home" on the start page). */
const char *browser_view_current_url(const struct browser_view *v);

/* From the session. A page arriving is taken from rx. px (owned, may be
 * NULL) comes with WEB_RX_PIXELS. */
unsigned browser_view_apply(struct browser_view *v, const struct web_rx_msg *m, struct web_rx *rx, uint16_t *px,
                            int64_t now);
/* The helper has gone; why and when. */
unsigned browser_view_helper_stopped(struct browser_view *v, enum browser_exit why, int64_t now);
/* The load in flight, again, for a fresh helper. */
void browser_view_resend(const struct browser_view *v, struct browser_cmd *cmd);
/* Whether the helper may be (re)started for the next page. */
bool browser_view_may_start_helper(const struct browser_view *v, int64_t now);

/* ---- tabs (browser_tabs.c) ------------------------------------------------------- */

int browser_view_tab_count(const struct browser_view *v);
void browser_view_tab_info(const struct browser_view *v, int index, struct browser_tab_info *out);
/* A new tab on the start page, shown at once. 0 when there are
 * BROWSER_TABS_MAX already (a note says so). Library mode has one tab. */
unsigned browser_view_tab_new(struct browser_view *v, bool private_tab, int64_t now, struct browser_cmd *cmd);
/* Show tab index; a tab that is asleep starts loading. */
unsigned browser_view_tab_select(struct browser_view *v, int index, int64_t now, struct browser_cmd *cmd);
/* Close tab index. The last tab closed leaves one new tab on the start page. */
unsigned browser_view_tab_close(struct browser_view *v, int index, int64_t now, struct browser_cmd *cmd);
/* A link (of the page on screen) or an address in a tab of its own: shown at
 * once, or - background - left asleep behind this one. */
unsigned browser_view_open_in_tab(struct browser_view *v, const char *url, bool private_tab, bool background,
                                  int64_t now, struct browser_cmd *cmd);
/* The tab on screen is asleep (restored from the last run): load its page. */
unsigned browser_view_resume(struct browser_view *v, int64_t now, struct browser_cmd *cmd);
bool browser_view_any_private(const struct browser_view *v);

/* The tabs as a file: their back/forward lists, which is shown, how far each
 * was read. with_private also writes private tabs: only ever to the runtime
 * directory (memory), for a restart in place. 0, or -1 with errno. */
int browser_view_session_save(const struct browser_view *v, const char *path, bool with_private);
/* Replace the tabs by those of the file, every one asleep. Returns how many
 * came (0: nothing changed). once: the file is removed, read or not - the
 * runtime directory's, which is for one restart only - and is not read at
 * all when it is older than BROWSER_RESTART_KEEP_S: a restart in place takes
 * seconds, and what was kept for it is not kept for a later day. */
#define BROWSER_RESTART_KEEP_S 900
int browser_view_session_load(struct browser_view *v, const char *path, bool once);

/* ---- the address field ------------------------------------------------------------ */

/* What typing `typed` could mean: first what Enter does (go or search), then
 * bookmarks and history that match. Local only: nothing is asked of any
 * server. Returns how many, at most max and BROWSER_SUGGEST_MAX. */
int browser_view_suggest(const struct browser_view *v, const char *typed, struct browser_suggestion *out, int max);

/* ---- the page --------------------------------------------------------------------- */

/* Send form `index` of the page on screen with `text` in its field. */
unsigned browser_view_submit(struct browser_view *v, int index, const char *text, int64_t now,
                             struct browser_cmd *cmd);
/* Every place q is in the page's text (letters without case). */
void browser_find_run(struct browser_find *f, const struct web_doc *d, const char *q);
/* Step to the next (dir > 0) or previous hit, round the ends. Returns the
 * hit, or NULL when there is none. */
const struct browser_find_hit *browser_find_step(struct browser_find *f, int dir);
/* The block a link's "#fragment" (without the '#', as the link keeps it)
 * names in d, or -1. */
int browser_view_anchor_block(const struct web_doc *d, const char *frag);
/* A block's text as one string (malloc'd), for copying. NULL when empty. */
char *browser_block_text(const struct web_doc *d, size_t block);

/* ---- settings, bookmarks, history ------------------------------------------------- */

unsigned browser_view_set_text_size(struct browser_view *v, int size);
unsigned browser_view_set_images(struct browser_view *v, bool on);
/* Load this page again with its pictures, whatever the setting. */
unsigned browser_view_load_images(struct browser_view *v, int64_t now, struct browser_cmd *cmd);
unsigned browser_view_bookmark_remove(struct browser_view *v, int index);
unsigned browser_view_bookmark_rename(struct browser_view *v, int index, const char *title);
unsigned browser_view_bookmark_move(struct browser_view *v, int from, int to);
unsigned browser_view_history_remove(struct browser_view *v, int index);
unsigned browser_view_history_clear(struct browser_view *v);

/* ---- shared with browser_tabs.c --------------------------------------------------- */

unsigned browser_view_priv_start(struct browser_view *v, const char *url, bool reload, int64_t now,
                                 struct browser_cmd *cmd);
unsigned browser_view_priv_show_start(struct browser_view *v);
void browser_view_priv_drop_page(struct browser_view *v);
unsigned browser_view_priv_status(struct browser_view *v);
void browser_view_priv_note(struct browser_view *v, const char *text);
void browser_view_priv_field(struct browser_view *v);

/* Save the remembered state if it changed. 0, or -1 (logged by the caller).
 * A file that could not be read at init is never written over: the changes
 * stay in memory (store_dirty stays set) and 0 is returned. A file that was
 * not understood is renamed to <file>.bad before the first save. */
int browser_view_save(struct browser_view *v);

/* The words for an exit reason and for a failure. */
const char *browser_exit_text(enum browser_exit e);

#endif
