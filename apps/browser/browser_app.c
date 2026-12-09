/*
 * Browser 2.0: the screen (docs/apps/BROWSER.md, DS §70; ADR-009).
 *
 * This file is the screen and nothing else. What it shows and allows is
 * browser_view.c and browser_tabs.c; a page is drawn by browser_page.c; the
 * network, TLS, the HTML reader and the picture decoders are not in the
 * shell at all but in a pos-browser helper process (browser_session.c),
 * polled from an LVGL timer that only ever makes non-blocking calls.
 *
 * THE SCREEN. Browser is an immersive app in both orientations (DS §68):
 * the body is the display, and the shell's back corner floats over its
 * top-left. One row lies beside that corner:
 *
 *   portrait   the address pill. The page. At the foot, by the thumb:
 *              BACK, FORWARD, BOOKMARK, TABS and MENU.
 *   landscape  BACK, FORWARD, the address pill, BOOKMARK, TABS and MENU in
 *              the one row; the page has everything below it.
 *
 * A 3 px line under the row is the loading progress. The pill says where
 * the page is from and how it came (a padlock, a warning, a mask for a
 * private tab); a tap on it is the address field, with what the typing
 * could mean listed below it - from this unit's bookmarks and history only.
 * Words are searched for at DuckDuckGo, the one search provider.
 *
 * Over the page, when asked for: the tabs as cards, the menu as a sheet,
 * bookmarks and history as a panel, a bar to find words in the page. FULL
 * SCREEN leaves the page alone on the display with one key to come back.
 *
 * THE KEYBOARD (DS §17.3, §70.9). Where there is a physical keyboard a tap
 * on a field only focuses it; where there is none it brings the touch
 * keyboard up. With the page focused, typing starts an address, the arrows
 * and Space scroll, and Ctrl/Alt chords do what they do in a browser.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "app.h"
#include "browser_app.h"
#include "browser_glyphs.h"
#include "browser_page.h"
#include "browser_session.h"
#include "browser_view.h"
#include "pocketlog/pocketlog.h"
#include "pocketpaths.h"
#include "pocketui.h"
#include "pos_clipboard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BROWSER_POLL_MS 40
/* How long one tick may spend making page objects. */
#define RENDER_BUDGET_MS 8
#define SAVE_EVERY_MS 3000
#define BROWSER_DESTROY_GRACE_MS 300
#define BAR_H 72
#define KEY 64
#define PILL_H 56
#define GAP 8
#define PAGE_PAD 20
#define PROGRESS_H 3
#define STRIP_MAX_H 240
#define TILE_H 116
#define CARD_H 208
#define SHEET_W 460
#define SCROLL_LINE 120
#define SHORTCUT_QUEUE 8

enum key_id {
    K_BACK = 0,
    K_FORWARD,
    K_STAR,
    K_TABS,
    K_MENU,
    K_COUNT
};

enum panel {
    PANEL_NONE = 0,
    PANEL_TABS,
    PANEL_MENU,
    PANEL_PLACES,   /* bookmarks and history */
    PANEL_SHEET     /* what was held; the connection */
};

struct shortcut {
    pos_key_t key;
    unsigned mods;
};

struct browser_app {
    const struct browser_profile *p;
    struct browser_view *v;
    struct browser_session *s;
    struct browser_page *page;
    lv_timer_t *timer;
    struct pocketui_layout_guard guard;
    struct pos_insets in;
    bool relayout;
    bool landscape;
    bool strip;                 /* landscape with the touch keyboard up: the row only */
    bool editing;               /* the address field is open */
    bool setting_field;
    bool fresh;                 /* the field shows the page's address untouched: the first key replaces it */
    int64_t edit_ms;            /* when the field was opened */
    bool fullscreen;
    bool finding;
    int64_t saved_ms;
    const char *hint_shown;
    lv_obj_t *screen;           /* where the theme event is heard */
    char tabs_path[512];
    char live_path[512];

    lv_obj_t *frame;
    lv_obj_t *top;
    lv_obj_t *pill;
    lv_obj_t *state_key;
    lv_obj_t *state_img;
    lv_obj_t *pill_text;
    lv_obj_t *pill_hint;
    lv_obj_t *field;
    lv_obj_t *field_wrap;
    lv_obj_t *pill_key;
    lv_obj_t *pill_key_img;
    lv_obj_t *track;
    lv_obj_t *bar;
    int progress;               /* 0..1000, what the line shows */
    lv_obj_t *body;
    lv_obj_t *viewport;
    lv_obj_t *start;
    lv_obj_t *page_col;
    lv_obj_t *error;
    lv_obj_t *bottom;
    lv_obj_t *key[K_COUNT];
    lv_obj_t *key_img[K_COUNT];
    lv_obj_t *tab_count;
    lv_obj_t *suggest;
    struct browser_suggestion sug[BROWSER_SUGGEST_MAX];
    int nsug;
    lv_obj_t *findbar;
    lv_obj_t *find_field;
    lv_obj_t *find_count;
    struct browser_find *find;
    lv_obj_t *fs_exit;
    lv_obj_t *toast;
    int64_t toast_until;

    enum panel panel;
    lv_obj_t *panel_obj;
    bool places_history;
    char places_filter[64];
    lv_obj_t *places_list;
    lv_obj_t *places_field;
    int rename;                 /* the bookmark being renamed, or -1 */
    size_t held_block;
    char held_url[WEB_URL_MAX];

    int32_t page_w;
    int want_block;             /* a block to scroll to once it is drawn, or -1 */
    uint32_t render_started;
    unsigned render_ticks;
    bool render_logged;
    struct shortcut sc[SHORTCUT_QUEUE];
    int nsc;
#ifdef POCKETOS_SHELL_TEST_HOOKS
    const char *steps;          /* POCKETOS_BROWSER_STEPS / POCKETOS_LIBRARY_STEPS, still to do */
    int step;
    int64_t step_shown;         /* when the last step's result was on screen, or 0 */
#endif
};

static int64_t now_ms(void)
{
    return (int64_t)lv_tick_get();
}

static void repaint(struct browser_app *a, unsigned changed);
static void close_panel(struct browser_app *a);
static void open_tabs(struct browser_app *a);
static void open_menu(struct browser_app *a);
static void open_places(struct browser_app *a, bool history);
static void end_edit(struct browser_app *a);
static void begin_edit(struct browser_app *a, const char *text);
static void set_fullscreen(struct browser_app *a, bool on);
static void open_find(struct browser_app *a);
static void close_find(struct browser_app *a);
#ifdef POCKETOS_SHELL_TEST_HOOKS
static void test_steps(struct browser_app *a);
#endif

/* ---- small helpers ------------------------------------------------------------------ */

static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (obj && hidden != lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        if (hidden) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void label_text(lv_obj_t *lb, const char *text)
{
    if (lb && strcmp(lv_label_get_text(lb), text) != 0) {
        lv_label_set_text(lb, text);
    }
}

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *column(lv_obj_t *parent, int32_t gap)
{
    lv_obj_t *o = box(parent);

    lv_obj_set_width(o, LV_PCT(100));
    lv_obj_set_height(o, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(o, gap, 0);
    return o;
}

static lv_obj_t *row(lv_obj_t *parent, int32_t gap)
{
    lv_obj_t *o = box(parent);

    lv_obj_set_width(o, LV_PCT(100));
    lv_obj_set_height(o, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

static lv_obj_t *wrapping(lv_obj_t *parent, const char *text, enum pos_style_role role)
{
    lv_obj_t *lb = pocketui_label(parent, text, role);

    lv_label_set_long_mode(lb, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lb, LV_PCT(100));
    return lb;
}

static lv_obj_t *one_line(lv_obj_t *parent, const char *text, enum pos_style_role role)
{
    lv_obj_t *lb = pocketui_label(parent, text, role);

    lv_label_set_long_mode(lb, LV_LABEL_LONG_DOT);
    lv_obj_set_width(lb, LV_PCT(100));
    lv_obj_set_height(lb, lv_font_get_line_height(lv_obj_get_style_text_font(lb, LV_PART_MAIN)));
    return lb;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = pocketui_button(parent, text, cb, user);

    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_height(b, POCKETUI_ROW_H);
    pos_style_add(b, POS_STYLE_BUTTON_DISABLED, LV_STATE_DISABLED);
    if (!primary) {
        lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
        lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY_PRESSED), LV_STATE_PRESSED);
        pos_style_add(b, POS_STYLE_BUTTON_SECONDARY, 0);
        pos_style_add(b, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    }
    return b;
}

/* A glyph: an A8 mask drawn in a role's colour. */
static lv_obj_t *glyph(lv_obj_t *parent, const lv_image_dsc_t *dsc, enum pos_style_role role)
{
    lv_obj_t *im = lv_image_create(parent);

    lv_image_set_src(im, dsc);
    pos_style_add(im, role, 0);
    lv_obj_set_user_data(im, (void *)(intptr_t)role);
    return im;
}

static void glyph_set(lv_obj_t *im, const lv_image_dsc_t *dsc, enum pos_style_role role)
{
    enum pos_style_role old = (enum pos_style_role)(intptr_t)lv_obj_get_user_data(im);

    if (lv_image_get_src(im) != dsc) {
        lv_image_set_src(im, dsc);
    }
    if (old != role) {
        lv_obj_remove_style(im, pos_style(old), 0);
        pos_style_add(im, role, 0);
        lv_obj_set_user_data(im, (void *)(intptr_t)role);
    }
}

/* A round key with a glyph: a touch target of KEY, nothing drawn at rest. */
static lv_obj_t *glyph_key(lv_obj_t *parent, const lv_image_dsc_t *dsc, lv_event_cb_t cb, void *user,
                           lv_obj_t **image)
{
    lv_obj_t *k = lv_obj_create(parent);
    lv_obj_t *im;

    lv_obj_remove_style_all(k);
    lv_obj_clear_flag(k, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(k, KEY, KEY);
    pos_style_add(k, POS_STYLE_WEB_KEY, 0);
    pos_style_add(k, POS_STYLE_WEB_KEY_PRESSED, LV_STATE_PRESSED);
    if (cb) {
        lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, user);
    }
    im = glyph(k, dsc, POS_STYLE_WEB_GLYPH);
    lv_obj_center(im);
    if (image) {
        *image = im;
    }
    return k;
}

static void key_enable(lv_obj_t *key, lv_obj_t *img, bool on)
{
    if (on) {
        lv_obj_remove_state(key, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(key, LV_STATE_DISABLED);
    }
    glyph_set(img, lv_image_get_src(img), on ? POS_STYLE_WEB_GLYPH : POS_STYLE_WEB_GLYPH_DIM);
}

static bool hardware_keyboard(void)
{
    struct pocketos_orientation o;

    pocketos_shell_orientation(&o);
    return o.keyboard == POCKETOS_KEYBOARD_PRESENT;
}

/* A field was tapped by a finger: with no physical keyboard, bring the
 * touch one up. */
static void want_keyboard(struct browser_app *a)
{
    if (!hardware_keyboard() && !pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_show(POCKETOS_KB_DONE, NULL, NULL);
        a->relayout = true;
    }
}

static void hide_keyboard(struct browser_app *a)
{
    if (pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_hide();
        a->relayout = true;
    }
}

static void toast(struct browser_app *a, const char *text)
{
    label_text(lv_obj_get_child(a->toast, 0), text);
    set_hidden(a->toast, false);
    lv_obj_move_foreground(a->toast);
    a->toast_until = now_ms() + 1800;
}

/* Copy text. What is copied in a private tab is marked, and goes when the
 * last private tab does (pos_clipboard.h). */
static void copy_text(struct browser_app *a, const char *text)
{
    if (a->v->private_tab) {
        pos_clipboard_set_private(text);
    } else {
        pos_clipboard_set(text);
    }
}

/* ---- the helper --------------------------------------------------------------------- */

static unsigned start_helper(struct browser_app *a)
{
    struct browser_session_config cfg;
    const char *backend = getenv("POCKETOS_BROWSER_BACKEND");
    char err[160];

    memset(&cfg, 0, sizeof(cfg));
    if (a->p->helper_env) {
        /* Another app's helper (the Library's): no fake network, no CA file -
         * it has no network at all. */
        cfg.helper = getenv(a->p->helper_env);
        if (!cfg.helper || !*cfg.helper) {
            cfg.helper = a->p->helper_default;
        }
    } else {
        cfg.fake = backend && strcmp(backend, "fake") == 0;
#ifdef POCKETOS_SHELL_TEST_HOOKS
        /* The simulator only: a CA file for a test server or a proxy. The
         * device always uses the system store. */
        cfg.ca_file = getenv("POCKETOS_BROWSER_CA_FILE");
#endif
    }
    if (!browser_view_may_start_helper(a->v, now_ms())) {
        return browser_view_helper_stopped(a->v, BROWSER_EXIT_CRASHED, now_ms());
    }
    if (browser_session_start(a->s, &cfg, now_ms(), err, sizeof(err)) != 0) {
        LOG_WARN("%s: could not start the helper: %s", a->p->log, err);
        return browser_view_helper_stopped(a->v, BROWSER_EXIT_START, now_ms());
    }
    return 0;
}

/* Carry out what the view asked for, then show what changed. */
static void act(struct browser_app *a, unsigned changed, const struct browser_cmd *cmd)
{
    if (cmd->kind == BROWSER_CMD_OPEN) {
        if (!browser_session_active(a->s)) {
            changed |= start_helper(a);
        }
        if (browser_session_active(a->s) && browser_session_send(a->s, cmd, now_ms()) != 0) {
            /* The helper went between two polls; the next poll reaps it and
             * the view shows why. */
            LOG_WARN("%s: the helper did not take a request", a->p->log);
        }
    } else if ((cmd->kind == BROWSER_CMD_STOP || cmd->forget) && browser_session_active(a->s)) {
        browser_session_send(a->s, cmd, now_ms());
    }
    repaint(a, changed);
}

/* ---- where the page is ---------------------------------------------------------------- */

/* The block at the top of the page as it is scrolled now. */
static int top_block(struct browser_app *a)
{
    lv_area_t va;

    if (a->v->state != BROWSER_PAGE) {
        return 0;
    }
    lv_obj_get_coords(a->viewport, &va);
    return browser_page_block_at(a->page, va.y1 + lv_obj_get_style_pad_top(a->viewport, 0));
}

static void keep_position(struct browser_app *a)
{
    int b = top_block(a);

    a->v->scroll = b > 0 ? b : 0;
}

/* Scroll so that block is at the top; false while it is not drawn yet. */
static bool show_block(struct browser_app *a, int block)
{
    lv_obj_t *o = browser_page_block_obj(a->page, (size_t)block);
    lv_area_t oa;
    lv_area_t va;

    if (block <= 0) {
        lv_obj_scroll_to_y(a->viewport, 0, LV_ANIM_OFF);
        return true;
    }
    if (!o) {
        return !browser_page_rendering(a->page) && (size_t)block >= browser_page_rendered(a->page);
    }
    lv_obj_update_layout(a->viewport);
    lv_obj_get_coords(o, &oa);
    lv_obj_get_coords(a->viewport, &va);
    lv_obj_scroll_to_y(a->viewport, lv_obj_get_scroll_y(a->viewport) + oa.y1 - va.y1 - 12, LV_ANIM_OFF);
    return true;
}

static void draw_page(struct browser_app *a)
{
    browser_page_set(a->page, a->v->state == BROWSER_PAGE ? &a->v->doc : NULL, a->v->img, a->v->prefs.text_size,
                     a->page_w, a->p->library);
    a->render_started = lv_tick_get();
    a->render_ticks = 0;
    a->render_logged = false;
}

/* Make blocks for at most RENDER_BUDGET_MS; the rest on the next tick. */
static void render_some(struct browser_app *a)
{
    const struct web_doc *d = &a->v->doc;

    if (!browser_page_rendering(a->page)) {
        return;
    }
    a->render_ticks++;
    if (!browser_page_render(a->page, RENDER_BUDGET_MS) && !a->render_logged) {
        a->render_logged = true;
        /* For the bench and the hardware gate: how long a page takes to make. */
        LOG_INFO("%s: page made: %zu blocks, %zu links, %zu pictures, %zu KB text, in %u ms over %u tick(s)",
                 a->p->log, d->nblocks, d->nlinks, d->nimages, d->text_len / 1024, lv_tick_elaps(a->render_started),
                 a->render_ticks);
    }
    if (a->want_block >= 0 && show_block(a, a->want_block)) {
        /* For the gate: where a page was taken back to (a block, never an
         * address). */
        LOG_INFO("%s: reading position: block %d", a->p->log, a->want_block);
        a->want_block = -1;
    }
}

/* ---- going places --------------------------------------------------------------------- */

static void do_cmd(struct browser_app *a, unsigned (*fn)(struct browser_view *, int64_t, struct browser_cmd *))
{
    struct browser_cmd cmd;
    unsigned changed;

    keep_position(a);
    changed = fn(a->v, now_ms(), &cmd);
    act(a, changed, &cmd);
}

static void do_open(struct browser_app *a, const char *url)
{
    struct browser_cmd cmd;
    unsigned changed;

    close_panel(a);
    end_edit(a);
    changed = browser_view_open(a->v, url, now_ms(), &cmd);
    act(a, changed, &cmd);
}

static void do_go(struct browser_app *a, const char *text)
{
    struct browser_cmd cmd;
    unsigned changed;
    char typed[WEB_URL_MAX];

    web_copy(typed, sizeof(typed), text);
    close_panel(a);
    end_edit(a);
    changed = browser_view_go(a->v, typed, now_ms(), &cmd);
    act(a, changed | BROWSER_CHANGED_FIELD, &cmd);
}

static void do_stop_or_reload(struct browser_app *a)
{
    struct browser_cmd cmd;
    unsigned changed;

    if (a->v->loading || a->v->images_loading) {
        changed = browser_view_stop(a->v, &cmd);
    } else if (a->v->resume[0]) {
        changed = browser_view_resume(a->v, now_ms(), &cmd);
    } else {
        keep_position(a);
        changed = browser_view_reload(a->v, now_ms(), &cmd);
        if (cmd.kind == BROWSER_CMD_OPEN) {
            a->v->restore_scroll = a->v->scroll;
        }
    }
    act(a, changed, &cmd);
}

static void do_tab_select(struct browser_app *a, int index)
{
    struct browser_cmd cmd;
    unsigned changed;

    keep_position(a);
    changed = browser_view_tab_select(a->v, index, now_ms(), &cmd);
    close_panel(a);
    end_edit(a);
    act(a, changed, &cmd);
}

static void do_tab_new(struct browser_app *a, bool private_tab)
{
    struct browser_cmd cmd;
    unsigned changed;

    keep_position(a);
    changed = browser_view_tab_new(a->v, private_tab, now_ms(), &cmd);
    close_panel(a);
    act(a, changed, &cmd);
}

static void do_tab_close(struct browser_app *a, int index)
{
    struct browser_cmd cmd;
    unsigned changed;

    if (index == a->v->active) {
        keep_position(a);
    }
    changed = browser_view_tab_close(a->v, index, now_ms(), &cmd);
    if (!browser_view_any_private(a->v)) {
        /* The private session is over: so is what was copied in it. */
        pos_clipboard_drop_private();
    }
    act(a, changed, &cmd);
    if (a->panel == PANEL_TABS) {
        open_tabs(a); /* the cards again, without the one that went */
    }
}

static void do_bookmark(struct browser_app *a)
{
    unsigned changed = browser_view_toggle_bookmark(a->v);

    if (changed) {
        toast(a, a->v->note);
    }
    repaint(a, changed);
}

static void do_text_size(struct browser_app *a, int size)
{
    static const char *const names[WEB_TEXT_SIZE_COUNT] = { "Text: compact", "Text: standard", "Text: large",
                                                            "Text: larger" };
    unsigned changed = browser_view_set_text_size(a->v, size);

    if (changed) {
        toast(a, names[a->v->prefs.text_size]);
    }
    repaint(a, changed);
}

/* ---- page callbacks ------------------------------------------------------------------- */

static void page_link(void *user, int link)
{
    struct browser_app *a = user;
    struct browser_cmd cmd;
    unsigned changed;

    if (a->editing) {
        end_edit(a);
    }
    hide_keyboard(a);
    changed = browser_view_follow(a->v, link, now_ms(), &cmd);
    if (a->v->note[0] && cmd.kind == BROWSER_CMD_NONE && !(changed & BROWSER_CHANGED_SCROLL)) {
        toast(a, a->v->note);
    }
    act(a, changed, &cmd);
}

static void page_form(void *user, int form, const char *text)
{
    struct browser_app *a = user;
    struct browser_cmd cmd;
    unsigned changed;

    hide_keyboard(a);
    changed = browser_view_submit(a->v, form, text, now_ms(), &cmd);
    act(a, changed, &cmd);
}

static void page_field(void *user, lv_obj_t *field)
{
    struct browser_app *a = user;

    (void)field;
    want_keyboard(a);
}

static void page_tapped(void *user)
{
    struct browser_app *a = user;

    if (a->editing) {
        end_edit(a);
    }
    hide_keyboard(a);
}

static void open_held(struct browser_app *a);

static void page_held(void *user, size_t block, int link)
{
    struct browser_app *a = user;
    size_t n;
    const char *u = link >= 0 ? web_doc_link_url(&a->v->doc, link, &n) : NULL;

    a->held_block = block;
    a->held_url[0] = '\0';
    if (u && n < sizeof(a->held_url) && a->v->doc.links[link].supported) {
        memcpy(a->held_url, u, n);
        a->held_url[n] = '\0';
    }
    open_held(a);
}

/* ---- the address field ---------------------------------------------------------------- */

static void on_suggestion(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e)) - 1;

    if (i >= 0 && i < a->nsug) {
        char url[WEB_STORE_URL_MAX];

        web_copy(url, sizeof(url), a->sug[i].url);
        do_open(a, url);
    }
}

static void fill_suggestions(struct browser_app *a)
{
    static const char *const kind_words[] = { "Go to", "Search DuckDuckGo", "Bookmark", "History" };
    int i;

    lv_obj_clean(a->suggest);
    a->nsug = a->editing && !a->strip ? browser_view_suggest(a->v, lv_textarea_get_text(a->field), a->sug,
                                                             a->landscape ? 4 : BROWSER_SUGGEST_MAX)
                                      : 0;
    set_hidden(a->suggest, a->nsug == 0);
    for (i = 0; i < a->nsug; i++) {
        const struct browser_suggestion *s = &a->sug[i];
        lv_obj_t *r = row(a->suggest, 12);
        lv_obj_t *text;
        const lv_image_dsc_t *g = s->kind == BROWSER_SUGGEST_SEARCH ? &browser_glyph_search
                                  : s->kind == BROWSER_SUGGEST_BOOKMARK ? &browser_glyph_star_on
                                  : s->kind == BROWSER_SUGGEST_HISTORY ? &browser_glyph_history
                                                                       : &browser_glyph_globe;
        char host[WEB_HOST_MAX];

        lv_obj_set_style_min_height(r, POCKETUI_TOUCH_MIN, 0);
        lv_obj_set_style_pad_hor(r, 16, 0);
        lv_obj_set_style_pad_ver(r, 6, 0);
        if (i > 0) {
            pos_style_add(r, POS_STYLE_WEB_TABLE_ROW, 0);
        }
        pos_style_add(r, POS_STYLE_WEB_CARD_PRESSED, LV_STATE_PRESSED);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(r, (void *)(intptr_t)(i + 1));
        lv_obj_add_event_cb(r, on_suggestion, LV_EVENT_CLICKED, a);
        glyph(r, g, i == 0 ? POS_STYLE_WEB_GLYPH_ACCENT : POS_STYLE_WEB_GLYPH_DIM);
        text = column(r, 0);
        lv_obj_set_width(text, 1);
        lv_obj_set_flex_grow(text, 1);
        one_line(text, s->title, POS_STYLE_ROW_TITLE);
        one_line(text, s->kind == BROWSER_SUGGEST_GO || s->kind == BROWSER_SUGGEST_SEARCH
                           ? kind_words[s->kind] : web_place_host(s->url, host, sizeof(host)),
                 POS_STYLE_CAPTION);
    }
    if (a->nsug) {
        lv_obj_move_foreground(a->suggest);
    }
}

static void paint_pill(struct browser_app *a);

static void begin_edit(struct browser_app *a, const char *text)
{
    if (a->panel != PANEL_NONE) {
        close_panel(a);
    }
    if (a->finding) {
        close_find(a);
    }
    if (a->fullscreen) {
        set_fullscreen(a, false);
    }
    a->editing = true;
    a->setting_field = true;
    lv_textarea_set_text(a->field, text ? text : a->v->loading ? a->v->loading_url : a->v->field);
    a->setting_field = false;
    /* Opened on the page's own address (Ctrl+L, a tap on the address): as in
     * any browser, what is typed first replaces it rather than being added
     * to its end, which made "https://site/" + words an address that is no
     * search (owner's Unit A run, 2026-12-08). */
    a->fresh = !text && lv_textarea_get_text(a->field)[0] != '\0';
    a->edit_ms = now_ms();
    paint_pill(a);
    pos_input_focus(a->field);
    fill_suggestions(a);
}

static void end_edit(struct browser_app *a)
{
    if (!a->editing) {
        return;
    }
    a->editing = false;
    a->fresh = false;
    hide_keyboard(a);
    paint_pill(a);
    fill_suggestions(a);
    pos_input_focus(a->viewport);
}

static void on_pill(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    if (!a->editing) {
        begin_edit(a, NULL);
        want_keyboard(a);
    }
}

static void on_field_clicked(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    lv_indev_t *src = lv_indev_active();

    /* A second tap in the open field places the cursor: edit in place. */
    if (src && lv_indev_get_type(src) == LV_INDEV_TYPE_POINTER && a->editing && now_ms() - a->edit_ms > 400) {
        a->fresh = false;
    }
    /* A finger only: Enter reaches the focused field as a click too, after
     * going put the keyboard away, and must not bring it back (Wave). */
    if (src && lv_indev_get_type(src) == LV_INDEV_TYPE_POINTER) {
        want_keyboard(a);
    }
}

static void on_field_changed(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    if (!a->setting_field && a->editing) {
        fill_suggestions(a);
        paint_pill(a);
    }
}

static void on_field_ready(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    if (a->editing) {
        do_go(a, lv_textarea_get_text(a->field));
    }
}

/* The first key after the field opened on the page's address replaces it:
 * a character starts a new address, Backspace or Delete empties the field. */
static void on_field_insert(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    const char *txt = lv_event_get_param(e);

    if (!a->fresh || a->setting_field || !a->editing) {
        return;
    }
    a->fresh = false;
    a->setting_field = true;
    lv_textarea_set_text(a->field, "");
    a->setting_field = false;
    if (txt && (txt[0] == LV_KEY_BACKSPACE || txt[0] == LV_KEY_DEL) && txt[1] == '\0') {
        lv_textarea_set_insert_replace(a->field, "");
        fill_suggestions(a);
        paint_pill(a);
    }
}

/* Moving the cursor keeps the address to edit it in place. */
static void on_field_key(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    uint32_t k = lv_event_get_key(e);

    if (k == LV_KEY_LEFT || k == LV_KEY_RIGHT || k == LV_KEY_HOME || k == LV_KEY_END) {
        a->fresh = false;
    }
}

static void on_field_cancel(lv_event_t *e)
{
    end_edit(lv_event_get_user_data(e));
}

/* The key at the pill's right end: stop or reload; while typing, clear. */
static void on_pill_key(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    if (a->editing) {
        if (lv_textarea_get_text(a->field)[0]) {
            lv_textarea_set_text(a->field, "");
        } else {
            end_edit(a);
        }
        return;
    }
    do_stop_or_reload(a);
}

static void open_info(struct browser_app *a);

static void on_state_key(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    if (a->editing) {
        return;
    }
    if (a->panel == PANEL_SHEET) {
        close_panel(a);
    } else {
        open_info(a);
    }
}

/* ---- the keys -------------------------------------------------------------------------- */

static void on_key(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    lv_obj_t *k = lv_event_get_current_target(e);

    if (a->editing) {
        end_edit(a);
    }
    if (k == a->key[K_BACK]) {
        close_panel(a);
        do_cmd(a, browser_view_back);
    } else if (k == a->key[K_FORWARD]) {
        close_panel(a);
        do_cmd(a, browser_view_forward);
    } else if (k == a->key[K_STAR]) {
        if (a->v->state == BROWSER_PAGE) {
            do_bookmark(a);
        } else if (a->panel == PANEL_PLACES) {
            close_panel(a);
        } else {
            open_places(a, false);
        }
    } else if (k == a->key[K_TABS]) {
        if (a->panel == PANEL_TABS) {
            close_panel(a);
        } else {
            open_tabs(a);
        }
    } else if (k == a->key[K_MENU]) {
        if (a->panel == PANEL_MENU) {
            close_panel(a);
        } else {
            open_menu(a);
        }
    }
}

/* ---- panels ---------------------------------------------------------------------------- */

static void close_panel(struct browser_app *a)
{
    if (a->panel == PANEL_NONE) {
        return;
    }
    if (a->panel == PANEL_PLACES) {
        hide_keyboard(a);
    }
    if (a->panel_obj) {
        lv_obj_delete(a->panel_obj);
    }
    set_hidden(a->viewport, false);
    a->panel_obj = NULL;
    a->places_list = NULL;
    a->places_field = NULL;
    a->rename = -1;
    a->panel = PANEL_NONE;
    pos_input_focus(a->viewport);
    repaint(a, BROWSER_CHANGED_STATUS);
}

static void on_scrim(lv_event_t *e)
{
    close_panel(lv_event_get_user_data(e));
}

/* A panel that takes the page's place: the tabs, bookmarks and history. */
static lv_obj_t *open_cover(struct browser_app *a, enum panel which)
{
    lv_obj_t *c;

    close_panel(a);
    if (a->finding) {
        close_find(a);
    }
    c = box(a->body);
    lv_obj_add_flag(c, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(c, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(c, 0, 0);
    pos_style_add(c, POS_STYLE_WEB_GROUND, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(c, LV_MAX(PAGE_PAD, a->in.left), 0);
    lv_obj_set_style_pad_top(c, 12, 0);
    lv_obj_set_style_pad_bottom(c, a->landscape ? LV_MAX(12, a->in.bottom) : 12, 0);
    lv_obj_set_style_pad_row(c, 12, 0);
    /* The page is wholly under it: not drawn, and not there to be tapped. */
    set_hidden(a->viewport, true);
    a->panel = which;
    a->panel_obj = c;
    return c;
}

/* A sheet over the page: from the foot in portrait, down the right side in
 * landscape. Returns the column its rows go in. */
static lv_obj_t *open_sheet(struct browser_app *a, enum panel which, const char *title)
{
    lv_obj_t *scrim;
    lv_obj_t *sheet;
    lv_obj_t *col;

    close_panel(a);
    scrim = box(a->body);
    lv_obj_add_flag(scrim, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(scrim, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(scrim, 0, 0);
    pos_style_add(scrim, POS_STYLE_WEB_SCRIM, 0);
    lv_obj_add_event_cb(scrim, on_scrim, LV_EVENT_CLICKED, a);
    sheet = box(scrim);
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(sheet, LV_DIR_VER);
    pos_style_add(sheet, POS_STYLE_WEB_SHEET, 0);
    lv_obj_set_style_pad_all(sheet, 12, 0);
    if (a->landscape) {
        lv_obj_set_size(sheet, SHEET_W, LV_PCT(100));
        lv_obj_align(sheet, LV_ALIGN_TOP_RIGHT, -LV_MAX(8, a->in.right - 12), 0);
        lv_obj_set_style_max_height(sheet, LV_PCT(100), 0);
    } else {
        lv_obj_set_width(sheet, LV_PCT(100));
        lv_obj_set_height(sheet, LV_SIZE_CONTENT);
        lv_obj_set_style_max_height(sheet, LV_PCT(92), 0);
        lv_obj_align(sheet, LV_ALIGN_BOTTOM_MID, 0, 0);
    }
    col = column(sheet, 0);
    if (title && *title) {
        lv_obj_t *t = one_line(col, title, POS_STYLE_CAPTION);

        lv_obj_set_style_pad_hor(t, 12, 0);
        lv_obj_set_style_pad_ver(t, 8, 0);
        lv_obj_set_height(t, LV_SIZE_CONTENT);
    }
    a->panel = which;
    a->panel_obj = scrim;
    return col;
}

/* One row of a sheet: a glyph, words, and at its end a value or nothing. */
static lv_obj_t *sheet_row(lv_obj_t *col, const lv_image_dsc_t *g, const char *words, const char *value,
                           lv_event_cb_t cb, void *user)
{
    lv_obj_t *r = row(col, 16);
    lv_obj_t *lb;

    lv_obj_set_style_min_height(r, POCKETUI_TOUCH_MIN, 0);
    lv_obj_set_style_pad_hor(r, 12, 0);
    lv_obj_set_style_radius(r, 12, 0);
    pos_style_add(r, POS_STYLE_WEB_CARD_PRESSED, LV_STATE_PRESSED);
    if (cb) {
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, user);
    }
    glyph(r, g, POS_STYLE_WEB_GLYPH);
    lb = pocketui_label(r, words, POS_STYLE_ROW_TITLE);
    lv_label_set_long_mode(lb, LV_LABEL_LONG_DOT);
    lv_obj_set_width(lb, 1);
    lv_obj_set_flex_grow(lb, 1);
    lv_obj_set_height(lb, lv_font_get_line_height(lv_obj_get_style_text_font(lb, LV_PART_MAIN)));
    if (value) {
        pocketui_label(r, value, POS_STYLE_CAPTION);
    }
    return r;
}

/* ---- the menu ----------------------------------------------------------------------------- */

static void on_menu_new_tab(lv_event_t *e)
{
    do_tab_new(lv_event_get_user_data(e), false);
}

static void on_menu_private(lv_event_t *e)
{
    do_tab_new(lv_event_get_user_data(e), true);
}

static void on_menu_bookmarks(lv_event_t *e)
{
    open_places(lv_event_get_user_data(e), false);
}

static void on_menu_history(lv_event_t *e)
{
    open_places(lv_event_get_user_data(e), true);
}

static void on_menu_find(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    close_panel(a);
    open_find(a);
    want_keyboard(a);
}

static void on_menu_full(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    close_panel(a);
    set_fullscreen(a, true);
}

static void on_menu_reload(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    close_panel(a);
    do_stop_or_reload(a);
}

static void on_menu_smaller(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    do_text_size(a, a->v->prefs.text_size - 1);
    open_menu(a);
}

static void on_menu_larger(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    do_text_size(a, a->v->prefs.text_size + 1);
    open_menu(a);
}

static void on_menu_pictures(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    repaint(a, browser_view_set_images(a->v, !a->v->prefs.images));
    open_menu(a);
}

static void on_menu_load_pictures(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    struct browser_cmd cmd;
    unsigned changed;

    close_panel(a);
    keep_position(a);
    changed = browser_view_load_images(a->v, now_ms(), &cmd);
    if (cmd.kind == BROWSER_CMD_OPEN) {
        a->v->restore_scroll = a->v->scroll;
    }
    act(a, changed, &cmd);
}

static void on_menu_copy(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    copy_text(a, browser_view_current_url(a->v));
    close_panel(a);
    toast(a, "Address copied");
}

static void on_menu_paste(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    close_panel(a);
    begin_edit(a, pos_clipboard_get());
    want_keyboard(a);
}

static void on_menu_keys(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    close_panel(a);
    if (pocketos_shell_keyboard_visible()) {
        hide_keyboard(a);
    } else {
        begin_edit(a, NULL);
        pocketos_shell_keyboard_show(POCKETOS_KB_DONE, NULL, NULL);
        a->relayout = true;
    }
}

static void open_menu(struct browser_app *a)
{
    static const char *const sizes[WEB_TEXT_SIZE_COUNT] = { "COMPACT", "STANDARD", "LARGE", "LARGER" };
    const struct browser_view *v = a->v;
    bool page = v->state == BROWSER_PAGE;
    lv_obj_t *col = open_sheet(a, PANEL_MENU, NULL);
    lv_obj_t *r;
    lv_obj_t *k;

    if (!a->p->library) {
        sheet_row(col, &browser_glyph_plus, "New tab", NULL, on_menu_new_tab, a);
        sheet_row(col, &browser_glyph_private, "New private tab", NULL, on_menu_private, a);
    }
    sheet_row(col, &browser_glyph_bookmarks, "Bookmarks", NULL, on_menu_bookmarks, a);
    if (!a->p->library) {
        sheet_row(col, &browser_glyph_history, "History", NULL, on_menu_history, a);
    }
    if (page) {
        sheet_row(col, &browser_glyph_search, "Find in page", NULL, on_menu_find, a);
        sheet_row(col, &browser_glyph_fullscreen, "Full screen", NULL, on_menu_full, a);
    }
    if (page || v->loading || v->state == BROWSER_ERROR) {
        sheet_row(col, v->loading || v->images_loading ? &browser_glyph_close : &browser_glyph_reload,
                  v->loading || v->images_loading ? "Stop" : "Reload", NULL, on_menu_reload, a);
    }
    /* Text size: the row's two ends step it. */
    r = sheet_row(col, &browser_glyph_text, "Text size", sizes[v->prefs.text_size], NULL, NULL);
    k = glyph_key(r, &browser_glyph_down, on_menu_smaller, a, NULL);
    lv_obj_set_size(k, KEY, KEY);
    if (v->prefs.text_size == 0) {
        lv_obj_add_state(k, LV_STATE_DISABLED);
    }
    k = glyph_key(r, &browser_glyph_up, on_menu_larger, a, NULL);
    if (v->prefs.text_size == WEB_TEXT_SIZE_COUNT - 1) {
        lv_obj_add_state(k, LV_STATE_DISABLED);
    }
    if (!a->p->library) {
        sheet_row(col, &browser_glyph_image, "Pictures", v->prefs.images ? "ON" : "OFF \xc2\xb7 SAVES DATA",
                  on_menu_pictures, a);
        if (page && !v->prefs.images && v->doc.nimages > 0 && !v->images_loading) {
            sheet_row(col, &browser_glyph_image, "Load this page's pictures", NULL, on_menu_load_pictures, a);
        }
        if (page || v->state == BROWSER_ERROR) {
            sheet_row(col, &browser_glyph_copy, "Copy address", NULL, on_menu_copy, a);
        }
        if (pos_clipboard_has()) {
            sheet_row(col, &browser_glyph_edit, "Paste into the address field", NULL, on_menu_paste, a);
        }
    }
    if (!hardware_keyboard()) {
        sheet_row(col, &browser_glyph_edit, pocketos_shell_keyboard_visible() ? "Hide keyboard" : "Keyboard", NULL,
                  on_menu_keys, a);
    }
    repaint(a, BROWSER_CHANGED_STATUS);
}

/* ---- what was held ------------------------------------------------------------------------ */

static void on_held_tab(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    struct browser_cmd cmd;
    unsigned changed;

    close_panel(a);
    changed = browser_view_open_in_tab(a->v, a->held_url, false, true, now_ms(), &cmd);
    if (a->v->note[0]) {
        toast(a, a->v->note);
    }
    act(a, changed, &cmd);
}

static void on_held_private(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    struct browser_cmd cmd;
    unsigned changed;

    close_panel(a);
    keep_position(a);
    changed = browser_view_open_in_tab(a->v, a->held_url, true, false, now_ms(), &cmd);
    act(a, changed, &cmd);
}

static void on_held_copy_link(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    copy_text(a, a->held_url);
    close_panel(a);
    toast(a, "Link address copied");
}

static void on_held_copy_text(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    char *text = a->v->state == BROWSER_PAGE ? browser_block_text(&a->v->doc, a->held_block) : NULL;

    copy_text(a, text ? text : "");
    free(text);
    close_panel(a);
    toast(a, "Text copied");
}

static void open_held(struct browser_app *a)
{
    lv_obj_t *col;
    char host[WEB_HOST_MAX];

    if (a->v->state != BROWSER_PAGE) {
        return;
    }
    col = open_sheet(a, PANEL_SHEET, a->held_url[0] ? web_place_host(a->held_url, host, sizeof(host)) : NULL);
    if (a->held_url[0] && !a->p->library) {
        sheet_row(col, &browser_glyph_plus, "Open in a new tab", NULL, on_held_tab, a);
        sheet_row(col, &browser_glyph_private, "Open in a private tab", NULL, on_held_private, a);
        sheet_row(col, &browser_glyph_link, "Copy link address", NULL, on_held_copy_link, a);
    }
    sheet_row(col, &browser_glyph_copy, "Copy this text", NULL, on_held_copy_text, a);
}

/* ---- the connection ------------------------------------------------------------------------ */

static void open_info(struct browser_app *a)
{
    const struct browser_view *v = a->v;
    char host[WEB_HOST_MAX];
    lv_obj_t *col;
    lv_obj_t *t;
    const char *title;
    const char *text;

    if (a->p->library) {
        title = "Offline";
        text = "Read from the collection on this unit. Library never uses the network.";
    } else if (v->state == BROWSER_PAGE && (v->doc_flags & WEB_PAGE_SECURE)) {
        title = "Secure connection";
        text = "HTTPS. The site's certificate was checked against this unit's trusted authorities and matches "
               "the site's name, so what you read and send cannot be read or changed on the way. Browser has no "
               "way to skip that check.";
    } else if (v->state == BROWSER_PAGE) {
        title = "Not secure";
        text = "Plain HTTP: anything this page shows or you send can be read or changed on the network between "
               "here and the server. Fine for a device on your own network; not for anything private.";
    } else if (v->state == BROWSER_ERROR) {
        title = v->err.title;
        text = v->err.detail[0] ? v->err.detail : v->err.text;
    } else {
        title = v->private_tab ? "Private tab" : "Browser";
        text = "Addresses open over HTTPS unless you write http://. Words are searched for at DuckDuckGo, over "
               "HTTPS; nothing is sent while you type.";
    }
    web_place_host(v->state == BROWSER_PAGE ? v->doc_url : v->state == BROWSER_ERROR ? v->err.url : "", host,
                   sizeof(host));
    col = open_sheet(a, PANEL_SHEET, host[0] ? host : NULL);
    lv_obj_set_style_pad_row(col, 8, 0);
    t = wrapping(col, title, POS_STYLE_TITLE);
    lv_obj_set_style_pad_hor(t, 12, 0);
    t = wrapping(col, text, POS_STYLE_TEXT_PRIMARY);
    lv_obj_set_style_pad_hor(t, 12, 0);
    if (v->private_tab) {
        t = wrapping(col, "Private tab: this page is kept in no history and no file, and its cookies are separate "
                          "and go when the last private tab closes. The site and the network still see what you "
                          "open.",
                     POS_STYLE_TEXT_SECONDARY);
        lv_obj_set_style_pad_hor(t, 12, 0);
    }
    if (v->state == BROWSER_PAGE && !a->p->library) {
        char facts[160];

        snprintf(facts, sizeof(facts), "%zu LINKS \xc2\xb7 %zu PICTURES%s%s", v->doc.nlinks, v->doc.nimages,
                 v->prefs.images ? "" : " (OFF)", v->doc.truncated ? " \xc2\xb7 PAGE CUT" : "");
        t = wrapping(col, facts, POS_STYLE_CAPTION);
        lv_obj_set_style_pad_all(t, 12, 0);
    }
}

/* ---- the tabs ----------------------------------------------------------------------------- */

static void on_card(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e)) - 1;

    if (i == a->v->active) {
        close_panel(a);
    } else {
        do_tab_select(a, i);
    }
}

static void on_card_close(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    do_tab_close(a, (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e)) - 1);
}

static void on_tabs_new(lv_event_t *e)
{
    do_tab_new(lv_event_get_user_data(e), false);
}

static void on_tabs_private(lv_event_t *e)
{
    do_tab_new(lv_event_get_user_data(e), true);
}

/* The first words of a page, for its card. */
static void excerpt(const struct web_doc *d, char *out, size_t cap)
{
    size_t b;
    size_t o = 0;

    out[0] = '\0';
    for (b = 0; d && b < d->nblocks && o + 8 < cap; b++) {
        const struct web_block *bl = &d->blocks[b];
        size_t r;

        size_t len = 0;

        if (bl->type != WEB_BLOCK_PARA && bl->type != WEB_BLOCK_QUOTE) {
            continue;
        }
        /* A sentence, not a row of menu words. */
        for (r = bl->run_first; r < bl->run_first + bl->run_count; r++) {
            len += d->runs[r].len;
        }
        if (len < 48) {
            continue;
        }
        for (r = bl->run_first; r < bl->run_first + bl->run_count && o + 8 < cap; r++) {
            size_t n = d->runs[r].len;

            if (n > cap - o - 8) {
                n = cap - o - 8;
                while (n > 0 && ((unsigned char)d->text[d->runs[r].off + n] & 0xc0) == 0x80) {
                    n--;
                }
            }
            memcpy(out + o, d->text + d->runs[r].off, n);
            o += n;
        }
        out[o++] = ' ';
    }
    out[o] = '\0';
}

static void open_tabs(struct browser_app *a)
{
    struct browser_view *v = a->v;
    lv_obj_t *c = open_cover(a, PANEL_TABS);
    lv_obj_t *head = row(c, 12);
    lv_obj_t *grid;
    lv_obj_t *foot;
    lv_obj_t *b;
    char count[32];
    int cols = a->landscape ? 4 : 2;
    int32_t avail;
    int32_t w;
    int i;

    snprintf(count, sizeof(count), "%d OF %d TABS", v->ntabs, BROWSER_TABS_MAX);
    b = pocketui_label(head, "Tabs", POS_STYLE_TITLE);
    lv_obj_set_flex_grow(b, 1);
    pocketui_label(head, count, POS_STYLE_CAPTION);
    grid = box(c);
    lv_obj_set_width(grid, LV_PCT(100));
    lv_obj_set_height(grid, 1);
    lv_obj_set_flex_grow(grid, 1);
    lv_obj_add_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(grid, LV_DIR_VER);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 12, 0);
    lv_obj_set_style_pad_row(grid, 12, 0);
    lv_obj_update_layout(c);
    avail = lv_obj_get_content_width(grid);
    w = (avail - (cols - 1) * 12) / cols;
    for (i = 0; i < v->ntabs; i++) {
        struct browser_tab_info info;
        lv_obj_t *card = box(grid);
        lv_obj_t *top;
        lv_obj_t *x;
        lv_obj_t *t;
        char words[360];

        browser_view_tab_info(v, i, &info);
        lv_obj_set_size(card, w, CARD_H);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_left(card, 14, 0);
        lv_obj_set_style_pad_right(card, 4, 0);
        lv_obj_set_style_pad_bottom(card, 12, 0);
        lv_obj_set_style_pad_row(card, 6, 0);
        pos_style_add(card, POS_STYLE_WEB_CARD, 0);
        pos_style_add(card, POS_STYLE_WEB_CARD_PRESSED, LV_STATE_PRESSED);
        if (info.private_tab) {
            pos_style_add(card, POS_STYLE_WEB_CARD_PRIVATE, 0);
        }
        if (info.active) {
            pos_style_add(card, POS_STYLE_WEB_CARD_ACTIVE, 0);
        }
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_user_data(card, (void *)(intptr_t)(i + 1));
        lv_obj_add_event_cb(card, on_card, LV_EVENT_CLICKED, a);
        top = row(card, 8);
        glyph(top, info.private_tab ? &browser_glyph_private
                   : info.asleep    ? &browser_glyph_sleep
                   : info.state == BROWSER_ERROR ? &browser_glyph_alert
                   : info.state == BROWSER_START ? &browser_glyph_search
                   : info.secure                 ? &browser_glyph_lock
                                                 : &browser_glyph_warning,
              info.state == BROWSER_PAGE && info.secure && !info.private_tab ? POS_STYLE_WEB_GLYPH_OK
                                                                             : POS_STYLE_WEB_GLYPH_DIM);
        t = pocketui_label(top, info.host[0] ? info.host : info.private_tab ? "PRIVATE" : "START",
                           POS_STYLE_CAPTION);
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_obj_set_width(t, 1);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_height(t, lv_font_get_line_height(lv_obj_get_style_text_font(t, LV_PART_MAIN)));
        x = glyph_key(top, &browser_glyph_close, on_card_close, a, NULL);
        lv_obj_set_user_data(x, (void *)(intptr_t)(i + 1));
        t = wrapping(card, info.title, POS_STYLE_ROW_TITLE);
        lv_obj_set_style_pad_right(t, 10, 0);
        pocketui_label_fit(t, 2);
        if (info.asleep) {
            snprintf(words, sizeof(words), "Asleep: loads when you open it.");
        } else if (info.state == BROWSER_START) {
            snprintf(words, sizeof(words), "%s", info.private_tab ? "Nothing here is kept." : "Start page");
        } else {
            excerpt(info.doc, words, sizeof(words));
        }
        t = wrapping(card, words, POS_STYLE_TEXT_SECONDARY);
        lv_obj_set_style_pad_right(t, 10, 0);
        lv_obj_add_style(t, pos_style_fixed_size(POS_STYLE_TEXT_SECONDARY), 0);
        pocketui_label_fit(t, 3);
    }
    foot = row(c, 12);
    b = button(foot, "NEW TAB", true, on_tabs_new, a);
    lv_obj_set_width(b, 1);
    lv_obj_set_flex_grow(b, 1);
    b = button(foot, "PRIVATE TAB", false, on_tabs_private, a);
    lv_obj_set_width(b, 1);
    lv_obj_set_flex_grow(b, 1);
    if (v->ntabs >= BROWSER_TABS_MAX) {
        lv_obj_add_state(lv_obj_get_child(foot, 0), LV_STATE_DISABLED);
        lv_obj_add_state(lv_obj_get_child(foot, 1), LV_STATE_DISABLED);
    }
    repaint(a, BROWSER_CHANGED_STATUS);
}

/* ---- bookmarks and history ---------------------------------------------------------------- */

static void fill_places(struct browser_app *a);

static void on_place_open(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    intptr_t tag = (intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    const struct web_store *st = &a->v->store;
    char url[WEB_STORE_URL_MAX] = "";

    /* 1..: bookmarks, -1..: history */
    if (tag > 0 && tag <= st->nbookmark) {
        web_copy(url, sizeof(url), st->bookmark[tag - 1].url);
    } else if (tag < 0 && -tag <= a->v->visits.n) {
        web_copy(url, sizeof(url), a->v->visits.v[-tag - 1].url);
    }
    if (url[0]) {
        do_open(a, url);
    }
}

static void on_place_remove(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    intptr_t tag = (intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    unsigned changed = tag > 0 ? browser_view_bookmark_remove(a->v, (int)tag - 1)
                               : browser_view_history_remove(a->v, (int)-tag - 1);

    a->rename = -1;
    repaint(a, changed);
    fill_places(a);
}

static void on_place_up(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e)) - 1;

    repaint(a, browser_view_bookmark_move(a->v, i, i - 1));
    fill_places(a);
}

static void on_place_rename(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    a->rename = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e)) - 1;
    fill_places(a);
    want_keyboard(a);
}

static void on_rename_ready(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    unsigned changed = browser_view_bookmark_rename(a->v, a->rename, lv_textarea_get_text(lv_event_get_target(e)));

    a->rename = -1;
    hide_keyboard(a);
    repaint(a, changed);
    fill_places(a);
}

static void on_places_filter(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    web_copy(a->places_filter, sizeof(a->places_filter), lv_textarea_get_text(lv_event_get_target(e)));
    fill_places(a);
}

static void on_places_field_clicked(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    lv_indev_t *src = lv_indev_active();

    if (src && lv_indev_get_type(src) == LV_INDEV_TYPE_POINTER) {
        want_keyboard(a);
    }
}

static void on_places_seg(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    open_places(a, lv_obj_get_user_data(lv_event_get_current_target(e)) != NULL);
}

static void on_places_clear(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    repaint(a, browser_view_history_clear(a->v));
    fill_places(a);
    toast(a, "History cleared");
}

static void when_words(int64_t when, char *out, size_t cap)
{
    time_t t = (time_t)when;
    struct tm tm;

    out[0] = '\0';
    if (when > 0 && localtime_r(&t, &tm)) {
        char rest[24];

        strftime(rest, sizeof(rest), "%b %H:%M", &tm);
        snprintf(out, cap, "%d %s", tm.tm_mday, rest);
    }
}

static void place_row(struct browser_app *a, const char *title, const char *url, int64_t when, intptr_t tag,
                      bool first)
{
    lv_obj_t *r = row(a->places_list, 4);
    lv_obj_t *text;
    lv_obj_t *k;
    char host[WEB_HOST_MAX];
    char sub[WEB_HOST_MAX + 48];
    char date[32];

    lv_obj_set_style_min_height(r, POCKETUI_TOUCH_MIN, 0);
    lv_obj_set_style_pad_left(r, 12, 0);
    if (!first) {
        pos_style_add(r, POS_STYLE_WEB_TABLE_ROW, 0);
    }
    pos_style_add(r, POS_STYLE_WEB_CARD_PRESSED, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(r, (void *)tag);
    lv_obj_add_event_cb(r, on_place_open, LV_EVENT_CLICKED, a);
    text = column(r, 0);
    lv_obj_set_width(text, 1);
    lv_obj_set_flex_grow(text, 1);
    lv_obj_set_style_pad_ver(text, 8, 0);
    if (tag > 0 && a->rename == tag - 1) {
        lv_obj_t *f = pocketui_text_field(text, "Name", true);

        lv_textarea_set_max_length(f, WEB_TITLE_MAX - 1);
        lv_textarea_set_text(f, title);
        lv_obj_add_event_cb(f, on_rename_ready, LV_EVENT_READY, a);
        pos_input_focus(f);
    } else {
        one_line(text, title[0] ? title : url, POS_STYLE_ROW_TITLE);
        when_words(when, date, sizeof(date));
        snprintf(sub, sizeof(sub), "%s%s%s", web_place_host(url, host, sizeof(host)), date[0] ? " \xc2\xb7 " : "",
                 date);
        one_line(text, sub, POS_STYLE_CAPTION);
    }
    if (tag > 0) {
        if (tag > 1 && !a->places_filter[0]) {
            k = glyph_key(r, &browser_glyph_up, on_place_up, a, NULL);
            lv_obj_set_user_data(k, (void *)tag);
        }
        k = glyph_key(r, &browser_glyph_edit, on_place_rename, a, NULL);
        lv_obj_set_user_data(k, (void *)tag);
    }
    k = glyph_key(r, &browser_glyph_trash, on_place_remove, a, NULL);
    lv_obj_set_user_data(k, (void *)tag);
}

static void fill_places(struct browser_app *a)
{
    const struct browser_view *v = a->v;
    const char *q = a->places_filter;
    int shown = 0;
    int i;

    if (!a->places_list) {
        return;
    }
    lv_obj_clean(a->places_list);
    if (!a->places_history) {
        for (i = 0; i < v->store.nbookmark; i++) {
            const struct web_place *b = &v->store.bookmark[i];

            if (web_text_has(b->title, q) || web_text_has(b->url, q)) {
                place_row(a, b->title, b->url, 0, i + 1, shown++ == 0);
            }
        }
    } else {
        for (i = 0; i < v->visits.n; i++) {
            const struct web_visit *h = &v->visits.v[i];

            if (web_text_has(h->title, q) || web_text_has(h->url, q)) {
                place_row(a, h->title, h->url, h->when, -(i + 1), shown++ == 0);
            }
        }
    }
    if (shown == 0) {
        lv_obj_t *t = wrapping(a->places_list,
                               q[0] ? "Nothing matches."
                               : a->places_history ? "No history yet. Pages you open are listed here; pages opened in "
                                                     "a private tab never are."
                               : a->p->library     ? "No bookmarks yet. Open an article and tap the star to keep it "
                                                     "here."
                                                   : "No bookmarks yet. Open a page and tap the star to keep it here.",
                               POS_STYLE_TEXT_SECONDARY);

        lv_obj_set_style_pad_all(t, 12, 0);
    }
    if (a->places_history && v->visits.n > 0 && !q[0]) {
        lv_obj_t *b = button(a->places_list, "CLEAR HISTORY", false, on_places_clear, a);

        lv_obj_set_width(b, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(b, 24, 0);
        lv_obj_set_style_margin_top(b, 16, 0);
        lv_obj_set_style_margin_left(b, 12, 0);
    }
}

static void open_places(struct browser_app *a, bool history)
{
    lv_obj_t *c = open_cover(a, PANEL_PLACES);
    lv_obj_t *head = row(c, 8);
    lv_obj_t *b;

    a->places_history = history && !a->p->library;
    a->places_filter[0] = '\0';
    a->rename = -1;
    b = button(head, "BOOKMARKS", !a->places_history, on_places_seg, a);
    lv_obj_set_width(b, 1);
    lv_obj_set_flex_grow(b, 1);
    if (!a->p->library) {
        b = button(head, "HISTORY", a->places_history, on_places_seg, a);
        lv_obj_set_user_data(b, a);
        lv_obj_set_width(b, 1);
        lv_obj_set_flex_grow(b, 1);
    }
    a->places_field = pocketui_text_field(a->landscape ? head : c,
                                          a->places_history ? "Search history" : "Search bookmarks", true);
    if (a->landscape) {
        /* One row in landscape, where height is what there is least of. */
        lv_obj_set_width(lv_obj_get_parent(a->places_field), 1);
        lv_obj_set_flex_grow(lv_obj_get_parent(a->places_field), 2);
    }
    lv_textarea_set_max_length(a->places_field, sizeof(a->places_filter) - 1);
    lv_obj_add_event_cb(a->places_field, on_places_filter, LV_EVENT_VALUE_CHANGED, a);
    lv_obj_add_event_cb(a->places_field, on_places_field_clicked, LV_EVENT_CLICKED, a);
    a->places_list = column(c, 0);
    lv_obj_set_height(a->places_list, 1);
    lv_obj_set_flex_grow(a->places_list, 1);
    lv_obj_add_flag(a->places_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(a->places_list, LV_DIR_VER);
    fill_places(a);
    if (hardware_keyboard()) {
        pos_input_focus(a->places_field);
    }
    repaint(a, BROWSER_CHANGED_STATUS);
}

/* ---- find in page --------------------------------------------------------------------------- */

static void find_show(struct browser_app *a, const struct browser_find_hit *hit)
{
    char words[48];

    if (!a->find->q[0]) {
        words[0] = '\0';
    } else if (a->find->count == 0) {
        snprintf(words, sizeof(words), "NOT FOUND");
    } else {
        snprintf(words, sizeof(words), "%d OF %d%s", a->find->current + 1, a->find->count,
                 a->find->count >= BROWSER_FIND_HITS_MAX ? "+" : "");
    }
    label_text(a->find_count, words);
    browser_page_mark(a->page, hit ? (int)hit->block : -1);
    if (hit) {
        if (!show_block(a, (int)hit->block)) {
            a->want_block = (int)hit->block;
        }
    }
}

static void find_again(struct browser_app *a, int dir)
{
    find_show(a, browser_find_step(a->find, dir));
}

static void on_find_changed(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    browser_find_run(a->find, a->v->state == BROWSER_PAGE ? &a->v->doc : NULL, lv_textarea_get_text(a->find_field));
    find_again(a, 1);
}

static void on_find_ready(lv_event_t *e)
{
    find_again(lv_event_get_user_data(e), 1);
}

static void on_find_next(lv_event_t *e)
{
    find_again(lv_event_get_user_data(e), 1);
}

static void on_find_prev(lv_event_t *e)
{
    find_again(lv_event_get_user_data(e), -1);
}

static void on_find_close(lv_event_t *e)
{
    close_find(lv_event_get_user_data(e));
}

static void on_find_field_clicked(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    lv_indev_t *src = lv_indev_active();

    if (src && lv_indev_get_type(src) == LV_INDEV_TYPE_POINTER) {
        want_keyboard(a);
    }
}

static void open_find(struct browser_app *a)
{
    if (a->v->state != BROWSER_PAGE) {
        return;
    }
    if (a->editing) {
        end_edit(a);
    }
    a->finding = true;
    a->relayout = true;
    set_hidden(a->findbar, false);
    pos_input_focus(a->find_field);
    if (lv_textarea_get_text(a->find_field)[0]) {
        browser_find_run(a->find, &a->v->doc, lv_textarea_get_text(a->find_field));
        find_again(a, 1);
    }
}

static void close_find(struct browser_app *a)
{
    if (!a->finding) {
        return;
    }
    a->finding = false;
    a->relayout = true;
    set_hidden(a->findbar, true);
    browser_page_mark(a->page, -1);
    hide_keyboard(a);
    pos_input_focus(a->viewport);
}

/* ---- full screen ---------------------------------------------------------------------------- */

static void set_fullscreen(struct browser_app *a, bool on)
{
    if (a->fullscreen == on) {
        return;
    }
    keep_position(a);
    a->fullscreen = on;
    pocketos_shell_set_fullscreen(on);
    set_hidden(a->fs_exit, !on);
    a->want_block = a->v->scroll;
    a->relayout = true;
    pocketui_layout_guard_reset(&a->guard);
    if (on) {
        lv_obj_move_foreground(a->fs_exit);
    }
}

static void on_fs_exit(lv_event_t *e)
{
    set_fullscreen(lv_event_get_user_data(e), false);
}

/* ---- the start page -------------------------------------------------------------------------- */

static void on_start_place(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    intptr_t tag = (intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    const struct web_store *st = &a->v->store;
    char url[WEB_STORE_URL_MAX] = "";

    /* 1..: bookmarks, -1..: recent pages */
    if (tag > 0 && tag <= st->nbookmark) {
        web_copy(url, sizeof(url), st->bookmark[tag - 1].url);
    } else if (tag < 0 && -tag <= st->nrecent) {
        web_copy(url, sizeof(url), st->recent[-tag - 1].url);
    }
    if (url[0]) {
        do_open(a, url);
    }
}

static void on_start_search(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    begin_edit(a, "");
    want_keyboard(a);
}

static void on_start_resume(lv_event_t *e)
{
    do_cmd(lv_event_get_user_data(e), browser_view_resume);
}

static void on_start_all(lv_event_t *e)
{
    open_places(lv_event_get_user_data(e), false);
}

static void on_library_page(lv_event_t *e)
{
    do_open(lv_event_get_user_data(e), lv_obj_get_user_data(lv_event_get_current_target(e)));
}

static unsigned hash_of(const char *s)
{
    unsigned h = 2166136261u;

    for (; *s; s++) {
        h = (h ^ (unsigned char)*s) * 16777619u;
    }
    return h;
}

/* A bookmark as a tile: its letter in its own colour, its name under it. */
static void place_tile(struct browser_app *a, lv_obj_t *grid, const struct web_place *p, intptr_t tag, int32_t w)
{
    lv_obj_t *t = box(grid);
    lv_obj_t *letter;
    lv_obj_t *name;
    char host[WEB_HOST_MAX];
    char one[8] = "";
    const char *from;
    size_t n = 1;

    web_place_host(p->url, host, sizeof(host));
    from = p->title[0] ? p->title : host;
    while (((unsigned char)from[n] & 0xc0) == 0x80) {
        n++;
    }
    if (from[0] && n < sizeof(one)) {
        memcpy(one, from, n);
        one[n] = '\0';
        if (one[0] >= 'a' && one[0] <= 'z') {
            one[0] = (char)(one[0] - 32);
        }
    }
    lv_obj_set_size(t, w, TILE_H);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(t, 8, 0);
    lv_obj_set_style_pad_row(t, 4, 0);
    pos_style_add(t, POS_STYLE_WEB_CARD, 0);
    pos_style_add(t, POS_STYLE_WEB_CARD_PRESSED, LV_STATE_PRESSED);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(t, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(t, (void *)tag);
    lv_obj_add_event_cb(t, on_start_place, LV_EVENT_CLICKED, a);
    letter = pocketui_label(t, one, POS_STYLE_WEB_MONOGRAM);
    lv_obj_add_style(letter, pos_style_identity(hash_of(host)), 0);
    name = wrapping(t, from, POS_STYLE_CAPTION);
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    pocketui_label_fit(name, 2);
}

static void recent_row(struct browser_app *a, lv_obj_t *list, const struct web_place *p, intptr_t tag, bool first)
{
    lv_obj_t *r = column(list, 2);
    char host[WEB_HOST_MAX];

    lv_obj_set_style_pad_ver(r, 10, 0);
    lv_obj_set_style_pad_hor(r, 4, 0);
    lv_obj_set_style_min_height(r, POCKETUI_TOUCH_MIN, 0);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    if (!first) {
        pos_style_add(r, POS_STYLE_WEB_TABLE_ROW, 0);
    }
    pos_style_add(r, POS_STYLE_WEB_CARD_PRESSED, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(r, (void *)tag);
    lv_obj_add_event_cb(r, on_start_place, LV_EVENT_CLICKED, a);
    one_line(r, p->title[0] ? p->title : p->url, POS_STYLE_ROW_TITLE);
    one_line(r, web_place_host(p->url, host, sizeof(host)), POS_STYLE_CAPTION);
}

static void fill_library_start(struct browser_app *a, lv_obj_t *s)
{
    lv_obj_t *b;

    pocketui_label(s, "Library", POS_STYLE_HERO_40);
    wrapping(s, "Search the collection above, or open its main page.", POS_STYLE_TEXT_SECONDARY);
    b = button(s, "OPEN THE COLLECTION", true, on_library_page, a);
    lv_obj_set_user_data(b, (void *)WEB_LIBRARY_MAIN);
    b = button(s, "ABOUT THIS COLLECTION", false, on_library_page, a);
    lv_obj_set_user_data(b, (void *)WEB_LIBRARY_ABOUT);
}

static void fill_start(struct browser_app *a)
{
    const struct browser_view *v = a->v;
    const struct web_store *st = &v->store;
    lv_obj_t *s = a->start;
    lv_obj_t *left;
    lv_obj_t *right;
    lv_obj_t *o;
    lv_obj_t *t;
    int cols;
    int32_t w;
    int i;
    int tiles;

    lv_obj_clean(s);
    lv_obj_set_flex_flow(s, a->landscape ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_column(s, 32, 0);
    lv_obj_set_style_pad_row(s, 28, 0);
    left = column(s, 16);
    if (a->landscape) {
        lv_obj_set_width(left, 1);
        lv_obj_set_flex_grow(left, 3);
    }
    if (v->private_tab) {
        o = row(left, 12);
        glyph(o, &browser_glyph_private, POS_STYLE_WEB_GLYPH_ACCENT);
        pocketui_label(o, "Private tab", POS_STYLE_HERO_40);
        wrapping(left, "Pages opened in this tab are kept in no history and no file, and the tab itself is never "
                       "saved. Its cookies are apart from the other tabs' and go when the last private tab closes.",
                 POS_STYLE_TEXT_PRIMARY);
        wrapping(left, "The sites you open and the network you are on still see what you open.",
                 POS_STYLE_TEXT_SECONDARY);
    } else if (a->p->library) {
        fill_library_start(a, left);
    } else {
        pocketui_label(left, "Where to?", POS_STYLE_HERO_40);
    }
    if (!a->p->library && !v->private_tab) {
        /* One line under the title says what the pill above takes; the pill
         * is the search box, and there is no second one. */
        t = wrapping(left, "Search DuckDuckGo or type an address above, or just start typing.",
                     POS_STYLE_TEXT_SECONDARY);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(t, 12);
        lv_obj_add_event_cb(t, on_start_search, LV_EVENT_CLICKED, a);
    }
    if (v->resume[0]) {
        /* A tab from the last run: nothing is fetched until it is asked for. */
        struct browser_tab_info info;

        browser_view_tab_info(v, v->active, &info);
        pocketui_label(left, "CONTINUE", POS_STYLE_CAPTION);
        o = row(left, 16);
        lv_obj_set_style_pad_all(o, 16, 0);
        lv_obj_set_style_min_height(o, POCKETUI_TOUCH_MIN + 16, 0);
        pos_style_add(o, POS_STYLE_WEB_CARD, 0);
        pos_style_add(o, POS_STYLE_WEB_CARD_ACTIVE, 0);
        pos_style_add(o, POS_STYLE_WEB_CARD_PRESSED, LV_STATE_PRESSED);
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_add_event_cb(o, on_start_resume, LV_EVENT_CLICKED, a);
        glyph(o, &browser_glyph_sleep, POS_STYLE_WEB_GLYPH_ACCENT);
        t = column(o, 2);
        lv_obj_set_width(t, 1);
        lv_obj_set_flex_grow(t, 1);
        one_line(t, info.title, POS_STYLE_ROW_TITLE);
        one_line(t, info.host, POS_STYLE_CAPTION);
    }
    if (!v->private_tab) {
        o = row(left, 8);
        t = pocketui_label(o, "BOOKMARKS", POS_STYLE_CAPTION);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_update_layout(s);
        cols = a->landscape ? 5 : 4;
        w = (lv_obj_get_content_width(left) - (cols - 1) * 12) / cols;
        tiles = a->landscape ? cols : cols * 2;
        if (st->nbookmark > tiles) {
            t = pocketui_label(o, "ALL", POS_STYLE_CAPTION);
            pos_style_add(t, POS_STYLE_ACCENT_TEXT, 0);
            lv_obj_set_ext_click_area(t, 24);
            lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(t, on_start_all, LV_EVENT_CLICKED, a);
        }
        if (st->nbookmark == 0) {
            wrapping(left, a->p->library ? "No bookmarks yet. Open an article and tap the star to keep it here."
                                         : "No bookmarks yet. Open a page and tap the star to keep it here.",
                     POS_STYLE_TEXT_SECONDARY);
        } else {
            o = box(left);
            lv_obj_set_width(o, LV_PCT(100));
            lv_obj_set_height(o, LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW_WRAP);
            lv_obj_set_style_pad_column(o, 12, 0);
            lv_obj_set_style_pad_row(o, 12, 0);
            for (i = 0; i < st->nbookmark && i < tiles; i++) {
                place_tile(a, o, &st->bookmark[i], i + 1, w);
            }
        }
    }
    right = column(s, 0);
    if (a->landscape) {
        lv_obj_set_width(right, 1);
        lv_obj_set_flex_grow(right, 2);
    }
    if (!v->private_tab && st->nrecent > 0) {
        t = pocketui_label(right, "RECENT", POS_STYLE_CAPTION);
        lv_obj_set_style_pad_bottom(t, 4, 0);
        for (i = 0; i < st->nrecent && i < (a->landscape ? 5 : 6); i++) {
            recent_row(a, right, &st->recent[i], -(i + 1), i == 0);
        }
    }
    t = wrapping(right, a->p->library
                            ? "Offline: Library reads a Kiwix .zim archive on this unit and never uses the network. "
                              "Links that leave the collection are shown, not opened."
                            : "Searches go to DuckDuckGo over HTTPS, and only when you ask. Certificates are always "
                              "checked. Pages are read without their scripts.",
                 POS_STYLE_TEXT_MUTED);
    lv_obj_set_style_margin_top(t, 20, 0);
}

/* ---- the error page --------------------------------------------------------------------------- */

static void on_retry(lv_event_t *e)
{
    do_cmd(lv_event_get_user_data(e), browser_view_reload);
}

static void on_insecure(lv_event_t *e)
{
    do_cmd(lv_event_get_user_data(e), browser_view_try_insecure);
}

static void fill_error(struct browser_app *a)
{
    const struct browser_error *er = &a->v->err;
    lv_obj_t *e = a->error;
    lv_obj_t *words;
    lv_obj_t *mark;
    lv_obj_t *keys;
    const lv_image_dsc_t *g = er->fail == WEB_FAIL_OFFLINE || er->fail == WEB_FAIL_DNS ||
                              er->fail == WEB_FAIL_CONNECT || er->fail == WEB_FAIL_TIMEOUT ? &browser_glyph_offline
                              : er->fail == WEB_FAIL_TLS || er->fail == WEB_FAIL_INSECURE_REDIRECT
                                    ? &browser_glyph_warning
                              : er->fail == WEB_FAIL_CLOCK ? &browser_glyph_history
                              : er->fail == WEB_FAIL_URL   ? &browser_glyph_search
                                                           : &browser_glyph_alert;

    lv_obj_clean(e);
    lv_obj_set_flex_flow(e, a->landscape ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_column(e, 28, 0);
    lv_obj_set_style_pad_row(e, 20, 0);
    lv_obj_set_style_pad_top(e, a->landscape ? 24 : 48, 0);
    /* The mark: the failure's glyph on a round plate. */
    mark = box(e);
    lv_obj_set_size(mark, 96, 96);
    pos_style_add(mark, POS_STYLE_WEB_KEY_ON, 0);
    lv_obj_center(glyph(mark, g, er->fail == WEB_FAIL_TLS || er->fail == WEB_FAIL_INSECURE_REDIRECT
                                     ? POS_STYLE_WEB_GLYPH_WARN : POS_STYLE_WEB_GLYPH_ACCENT));
    words = column(e, 12);
    if (a->landscape) {
        lv_obj_set_width(words, 1);
        lv_obj_set_flex_grow(words, 1);
    }
    wrapping(words, er->title, POS_STYLE_TITLE);
    wrapping(words, er->text, POS_STYLE_TEXT_PRIMARY);
    if (er->detail[0]) {
        wrapping(words, er->detail, POS_STYLE_CAPTION);
    }
    keys = a->landscape ? row(words, GAP) : column(words, GAP);
    lv_obj_set_style_margin_top(keys, 12, 0);
    if (er->fail != WEB_FAIL_URL) {
        lv_obj_t *b = button(keys, "TRY AGAIN", true, on_retry, a);

        if (a->landscape) {
            lv_obj_set_width(b, 240);
        }
    }
    if (er->alt_url[0]) {
        lv_obj_t *b = button(keys, "OPEN WITH HTTP:// (NOT SECURE)", false, on_insecure, a);

        if (a->landscape) {
            lv_obj_set_width(b, LV_SIZE_CONTENT);
            lv_obj_set_style_pad_hor(b, 24, 0);
        }
    }
}

/* ---- painting ---------------------------------------------------------------------------- */

static void paint_pill(struct browser_app *a)
{
    const struct browser_view *v = a->v;
    bool busy = v->loading || v->images_loading;
    const lv_image_dsc_t *g;
    enum pos_style_role gr = POS_STYLE_WEB_GLYPH_DIM;
    char text[WEB_HOST_MAX + WEB_TITLE_MAX + 8] = "";
    char host[WEB_HOST_MAX];
    bool was_private = lv_obj_get_user_data(a->pill) != NULL;

    if (a->p->library) {
        g = v->state == BROWSER_ERROR ? &browser_glyph_alert : &browser_glyph_bookmarks;
    } else if (v->private_tab) {
        g = &browser_glyph_private;
        gr = POS_STYLE_WEB_GLYPH_ACCENT;
    } else if (v->loading) {
        g = &browser_glyph_globe;
    } else if (v->state == BROWSER_PAGE && (v->doc_flags & WEB_PAGE_SECURE)) {
        g = &browser_glyph_lock;
        gr = POS_STYLE_WEB_GLYPH_OK;
    } else if (v->state == BROWSER_PAGE) {
        g = &browser_glyph_warning;
        gr = POS_STYLE_WEB_GLYPH_WARN;
    } else if (v->state == BROWSER_ERROR) {
        g = &browser_glyph_alert;
        gr = POS_STYLE_WEB_GLYPH_ERROR;
    } else {
        g = &browser_glyph_search;
    }
    if (a->editing) {
        g = &browser_glyph_search;
        gr = POS_STYLE_WEB_GLYPH_ACCENT;
    }
    glyph_set(a->state_img, g, gr);
    if (v->private_tab != was_private) {
        if (v->private_tab) {
            pos_style_add(a->pill, POS_STYLE_WEB_CARD_PRIVATE, 0);
        } else {
            lv_obj_remove_style(a->pill, pos_style(POS_STYLE_WEB_CARD_PRIVATE), 0);
        }
        lv_obj_set_user_data(a->pill, v->private_tab ? a : NULL);
    }
    /* What the pill says when it is not being typed in: the query of a
     * search, or the host - and beside it, where there is room, the title. */
    if (v->loading) {
        if (!web_search_query(v->loading_url, text, sizeof(text))) {
            web_place_host(v->loading_url, text, sizeof(text));
        }
    } else if (v->state == BROWSER_PAGE && a->p->library) {
        web_copy(text, sizeof(text), v->doc.title[0] ? v->doc.title : "Library");
    } else if (v->state == BROWSER_PAGE) {
        if (!web_search_query(v->doc_url, text, sizeof(text))) {
            web_place_host(v->doc_url, host, sizeof(host));
            if (a->landscape && v->doc.title[0]) {
                snprintf(text, sizeof(text), "%s  \xc2\xb7  %s", host, v->doc.title);
            } else {
                web_copy(text, sizeof(text), host);
            }
        }
    } else if (v->state == BROWSER_ERROR) {
        web_place_host(v->err.url, text, sizeof(text));
    }
    label_text(a->pill_text, text);
    set_hidden(a->pill_text, a->editing || !text[0]);
    set_hidden(a->pill_hint, a->editing || text[0]);
    set_hidden(a->field_wrap, !a->editing);
    if (a->editing) {
        pos_style_add(a->pill, POS_STYLE_WEB_PILL_FOCUSED, 0);
    } else {
        lv_obj_remove_style(a->pill, pos_style(POS_STYLE_WEB_PILL_FOCUSED), 0);
    }
    glyph_set(a->pill_key_img, a->editing || busy ? &browser_glyph_close : &browser_glyph_reload, POS_STYLE_WEB_GLYPH);
    set_hidden(a->pill_key, !a->editing && !busy && v->state == BROWSER_START && !v->resume[0]);
}

static void paint_keys(struct browser_app *a)
{
    const struct browser_view *v = a->v;
    char n[8];

    key_enable(a->key[K_BACK], a->key_img[K_BACK], browser_view_can_back(v));
    key_enable(a->key[K_FORWARD], a->key_img[K_FORWARD], browser_view_can_forward(v));
    /* The star: on a page, keep or drop it; anywhere else, the list. */
    glyph_set(a->key_img[K_STAR], v->state != BROWSER_PAGE ? &browser_glyph_bookmarks
                                  : browser_view_is_bookmark(v) ? &browser_glyph_star_on : &browser_glyph_star,
              browser_view_is_bookmark(v) ? POS_STYLE_WEB_GLYPH_ACCENT : POS_STYLE_WEB_GLYPH);
    snprintf(n, sizeof(n), "%d", v->ntabs);
    label_text(a->tab_count, n);
    glyph_set(a->key_img[K_TABS], &browser_glyph_tabs,
              a->panel == PANEL_TABS ? POS_STYLE_WEB_GLYPH_ACCENT : POS_STYLE_WEB_GLYPH);
    glyph_set(a->key_img[K_MENU], a->panel == PANEL_MENU ? &browser_glyph_close : &browser_glyph_menu,
              POS_STYLE_WEB_GLYPH);
}

/* The line under the row: how far the page is. It moves toward its mark a
 * quarter of the way each tick, so it never jumps and never stalls. */
static void paint_progress(struct browser_app *a)
{
    const struct browser_view *v = a->v;
    int target = 0;
    int32_t w = lv_obj_get_width(a->track);

    if (v->loading) {
        long kb = v->bytes / 1024;

        target = v->bytes > 0 ? 250 + (int)(600 * kb / (kb + 60)) : 120;
    } else if (browser_page_rendering(a->page) && v->doc.nblocks) {
        target = 850 + (int)(150 * browser_page_rendered(a->page) / v->doc.nblocks);
    } else if (v->images_loading) {
        target = 940;
    }
    if (target == 0) {
        if (a->progress > 0 && a->progress < 1000) {
            a->progress = 1000; /* done: one tick of a full line, then gone */
        } else {
            a->progress = 0;
        }
    } else if (target < a->progress) {
        a->progress = target;
    } else {
        a->progress += (target - a->progress + 3) / 4;
    }
    set_hidden(a->bar, a->progress == 0);
    lv_obj_set_width(a->bar, w * a->progress / 1000);
}

static void repaint(struct browser_app *a, unsigned changed)
{
    struct browser_view *v = a->v;

    if (changed & (BROWSER_CHANGED_STATE | BROWSER_CHANGED_DOC)) {
        set_hidden(a->start, v->state != BROWSER_START);
        set_hidden(a->page_col, v->state != BROWSER_PAGE);
        set_hidden(a->error, v->state != BROWSER_ERROR);
        if (changed & BROWSER_CHANGED_DOC) {
            a->want_block = -1;
            if (a->finding) {
                close_find(a);
            }
            draw_page(a);
            lv_obj_scroll_to_y(a->viewport, 0, LV_ANIM_OFF);
            if (v->state == BROWSER_PAGE && v->restore_scroll > 0) {
                a->want_block = v->restore_scroll;
            }
            v->restore_scroll = -1;
            render_some(a);
        }
        if (v->state == BROWSER_ERROR) {
            fill_error(a);
            lv_obj_scroll_to_y(a->viewport, 0, LV_ANIM_OFF);
        }
        if (v->state == BROWSER_START) {
            changed |= BROWSER_CHANGED_START;
            lv_obj_scroll_to_y(a->viewport, 0, LV_ANIM_OFF);
        }
    }
    if ((changed & BROWSER_CHANGED_RENDER) && v->state == BROWSER_PAGE) {
        int at = top_block(a);

        draw_page(a);
        a->want_block = at > 0 ? at : -1;
        render_some(a);
    }
    if ((changed & BROWSER_CHANGED_SCROLL) && v->scroll_block >= 0) {
        if (!show_block(a, v->scroll_block)) {
            a->want_block = v->scroll_block;
        }
        v->scroll_block = -1;
    }
    if ((changed & BROWSER_CHANGED_IMAGES) && v->state == BROWSER_PAGE) {
        browser_page_images(a->page);
    }
    if ((changed & BROWSER_CHANGED_START) && v->state == BROWSER_START) {
        fill_start(a);
    }
    if ((changed & BROWSER_CHANGED_FIELD) && !a->editing) {
        a->setting_field = true;
        lv_textarea_set_text(a->field, v->field);
        a->setting_field = false;
    }
    if (v->hint != a->hint_shown) {
        pocketos_shell_set_status_hint(v->hint ? v->hint : "");
        a->hint_shown = v->hint;
    }
    paint_pill(a);
    paint_keys(a);
}

/* ---- layout ------------------------------------------------------------------------------ */

static void layout(struct browser_app *a)
{
    const struct pocketui_nav *nav = pocketui_nav();
    struct pos_insets in;
    int32_t w;
    int32_t h;
    bool kb = pocketos_shell_keyboard_visible() != 0;
    bool was_landscape = a->landscape;
    int32_t side;
    int32_t page_w;
    int i;

    lv_obj_update_layout(a->frame);
    w = lv_obj_get_width(a->frame);
    h = lv_obj_get_height(a->frame);
    /* The guard writes the insets only when something changed: a pass asked
     * for by anything else lays out in the ones it last gave. */
    if (pocketui_layout_begin(&a->guard, a->frame, &in)) {
        a->in = in;
    } else if (!a->relayout) {
        return;
    }
    in = a->in;
    a->relayout = false;
    a->landscape = w > h || (a->landscape && kb && h < STRIP_MAX_H);
    a->strip = a->landscape && h < STRIP_MAX_H;
    side = LV_MAX(PAGE_PAD, in.left);

    /* The row beside the shell's back corner. */
    lv_obj_set_style_pad_left(a->top, nav->corner_w ? nav->corner_w + GAP : in.left, 0);
    lv_obj_set_style_pad_right(a->top, LV_MAX(12, in.right - 8), 0);
    lv_obj_set_height(a->top, LV_MAX(BAR_H, nav->corner_h));
    set_hidden(a->top, a->fullscreen);
    set_hidden(a->track, a->fullscreen);

    /* The keys: at the foot in portrait, round the pill in landscape. */
    for (i = 0; i < K_COUNT; i++) {
        lv_obj_t *want = a->landscape ? a->top : a->bottom;

        if (lv_obj_get_parent(a->key[i]) != want) {
            lv_obj_set_parent(a->key[i], want);
        }
    }
    if (a->landscape) {
        lv_obj_move_to_index(a->key[K_BACK], 0);
        lv_obj_move_to_index(a->key[K_FORWARD], 1);
        lv_obj_move_to_index(a->pill, 2);
        lv_obj_move_to_index(a->key[K_STAR], 3);
        lv_obj_move_to_index(a->key[K_TABS], 4);
        lv_obj_move_to_index(a->key[K_MENU], 5);
    } else {
        for (i = 0; i < K_COUNT; i++) {
            lv_obj_move_to_index(a->key[i], i);
        }
    }
    set_hidden(a->key[K_TABS], a->p->library);
    lv_obj_set_style_pad_bottom(a->bottom, a->landscape ? 0 : in.bottom > 12 ? in.bottom - 8 : 0, 0);
    lv_obj_set_style_pad_hor(a->bottom, in.left, 0);
    /* The foot row gives way to the touch keyboard, to full screen and to
     * the find bar, which takes its place. */
    set_hidden(a->bottom, a->landscape || a->fullscreen || kb || a->finding);
    set_hidden(a->findbar, !a->finding || a->fullscreen);
    lv_obj_set_style_pad_hor(a->findbar, LV_MAX(8, in.left - 8), 0);
    lv_obj_set_style_pad_bottom(a->findbar, a->landscape || kb ? 4 : LV_MAX(4, in.bottom - 8), 0);
    set_hidden(a->body, a->strip);

    lv_obj_set_style_pad_hor(a->viewport, side, 0);
    lv_obj_set_style_pad_top(a->viewport, a->fullscreen ? LV_MAX(16, in.top) : 16, 0);
    lv_obj_set_style_pad_bottom(a->viewport, a->landscape || a->fullscreen ? LV_MAX(32, in.bottom + 16) : 32, 0);
    lv_obj_set_style_pad_hor(a->suggest, 0, 0);
    lv_obj_set_width(a->suggest, w - 2 * LV_MAX(12, in.left - 8));
    lv_obj_align(a->suggest, LV_ALIGN_TOP_MID, 0, 4);
    lv_obj_align(a->fs_exit, LV_ALIGN_BOTTOM_RIGHT, -LV_MAX(16, in.right), -LV_MAX(16, in.bottom));
    lv_obj_align(a->toast, LV_ALIGN_BOTTOM_MID, 0, -24);
    lv_obj_update_layout(a->frame);
    page_w = lv_obj_get_content_width(a->viewport);
    a->v->max_width = page_w;
    if (a->v->max_width < 120 || a->v->max_width > WEB_IMAGE_SIDE_MAX) {
        a->v->max_width = a->landscape ? 800 : 528;
    }
    if (page_w != a->page_w || was_landscape != a->landscape) {
        /* Another width: tables and the start page are laid out for it. */
        a->page_w = page_w;
        if (a->v->state == BROWSER_PAGE && !a->strip) {
            int at = a->want_block >= 0 ? a->want_block : top_block(a);

            draw_page(a);
            a->want_block = at > 0 ? at : -1;
        }
        if (a->v->state == BROWSER_START) {
            fill_start(a);
        } else if (a->v->state == BROWSER_ERROR) {
            fill_error(a);
        }
        if (a->panel == PANEL_TABS) {
            open_tabs(a);
        } else if (a->panel != PANEL_NONE && a->panel != PANEL_PLACES) {
            close_panel(a);
        }
    }
    paint_pill(a);
    paint_keys(a);
    fill_suggestions(a);
}

static void on_frame_size(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    a->relayout = true; /* laid out from the timer, never inside an event */
}

/* A theme or mode change: the span groups hold copies of the role styles,
 * so the page is made again. */
static void on_theme(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    if (a->v->state == BROWSER_PAGE) {
        int at = top_block(a);

        draw_page(a);
        a->want_block = at > 0 ? at : -1;
    }
}

/* ---- keys from a keyboard ----------------------------------------------------------------- */

static void scroll_by(struct browser_app *a, int32_t dy)
{
    lv_obj_scroll_by_bounded(a->viewport, 0, -dy, LV_ANIM_OFF);
}

/* Esc, wherever it lands: out of what is open, innermost first. Returns
 * whether there was anything. */
static bool step_out(struct browser_app *a)
{
    if (a->editing) {
        end_edit(a);
    } else if (a->panel != PANEL_NONE) {
        close_panel(a);
    } else if (a->finding) {
        close_find(a);
    } else if (a->fullscreen) {
        set_fullscreen(a, false);
    } else if (a->v->loading || a->v->images_loading) {
        do_stop_or_reload(a);
    } else {
        return false;
    }
    return true;
}

/* The page has the keys: the arrows and Space scroll, anything printable
 * starts an address. */
static void on_viewport_key(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);
    uint32_t key = lv_event_get_key(e);
    int32_t page = lv_obj_get_height(a->viewport) * 4 / 5;

    if (a->panel != PANEL_NONE && key != LV_KEY_ESC) {
        return;
    }
    switch (key) {
    case LV_KEY_UP:
        scroll_by(a, -SCROLL_LINE);
        break;
    case LV_KEY_DOWN:
        scroll_by(a, SCROLL_LINE);
        break;
    case LV_KEY_LEFT:
        scroll_by(a, -page);
        break;
    case LV_KEY_RIGHT:
    case ' ':
        scroll_by(a, page);
        break;
    case LV_KEY_HOME:
        lv_obj_scroll_to_y(a->viewport, 0, LV_ANIM_OFF);
        break;
    case LV_KEY_END:
        lv_obj_scroll_to_y(a->viewport, LV_COORD_MAX, LV_ANIM_OFF);
        break;
    case LV_KEY_ESC:
        step_out(a);
        break;
    case LV_KEY_BACKSPACE:
        do_cmd(a, browser_view_back);
        break;
    case LV_KEY_ENTER:
        break;
    default:
        if (key >= 0x21 && key != 0x7f && key < 0x110000 && !a->fullscreen) {
            char one[8] = "";
            uint32_t k = key;

            /* What LVGL hands over is the character's UTF-8 bytes packed in
             * a word, lowest first. */
            memcpy(one, &k, 4);
            begin_edit(a, one);
        }
        break;
    }
}

/* A chord, from the key device's read: kept for the timer. */
static bool on_shortcut(void *user, pos_key_t key, unsigned mods)
{
    struct browser_app *a = user;

    if (a->nsc >= SHORTCUT_QUEUE) {
        return true;
    }
    a->sc[a->nsc].key = key;
    a->sc[a->nsc].mods = mods;
    a->nsc++;
    return true;
}

static void run_shortcut(struct browser_app *a, pos_key_t key, unsigned mods)
{
    bool ctrl = (mods & POS_INPUT_MOD_CTRL) != 0;
    bool alt = (mods & POS_INPUT_MOD_ALT) != 0;
    int c = key >= 'A' && key <= 'Z' ? (int)key + 32 : (int)key;

    if (alt && !ctrl) {
        if (key == LV_KEY_LEFT) {
            do_cmd(a, browser_view_back);
        } else if (key == LV_KEY_RIGHT) {
            do_cmd(a, browser_view_forward);
        } else if (key == LV_KEY_UP) {
            do_text_size(a, a->v->prefs.text_size + 1);
        } else if (key == LV_KEY_DOWN) {
            do_text_size(a, a->v->prefs.text_size - 1);
        }
        return;
    }
    if (!ctrl) {
        return;
    }
    if (c >= '1' && c <= '8' && !a->p->library) {
        if (c - '1' < a->v->ntabs) {
            do_tab_select(a, c - '1');
        }
        return;
    }
    switch (c) {
    case 'l':
        begin_edit(a, NULL);
        break;
    case 't':
        do_tab_new(a, false);
        begin_edit(a, "");
        break;
    case 'p':
        do_tab_new(a, true);
        begin_edit(a, "");
        break;
    case 'w':
        do_tab_close(a, a->v->active);
        break;
    case LV_KEY_NEXT:
    case LV_KEY_PREV:
        if (a->v->ntabs > 1) {
            do_tab_select(a, (a->v->active + (c == LV_KEY_NEXT && !(mods & POS_INPUT_MOD_SHIFT) ? 1 : a->v->ntabs - 1)) %
                                 a->v->ntabs);
        }
        break;
    case 'r':
        do_stop_or_reload(a);
        break;
    case 'f':
        close_panel(a);
        open_find(a);
        break;
    case 'g':
        if (a->finding) {
            find_again(a, (mods & POS_INPUT_MOD_SHIFT) ? -1 : 1);
        }
        break;
    case 'd':
        if (a->v->state == BROWSER_PAGE) {
            do_bookmark(a);
        }
        break;
    case 'b':
        open_places(a, false);
        break;
    case 'h':
        open_places(a, true);
        break;
    case 'e':
        if (a->v->state == BROWSER_PAGE) {
            set_fullscreen(a, !a->fullscreen);
        }
        break;
    case 'm':
        if (a->panel == PANEL_MENU) {
            close_panel(a);
        } else {
            open_menu(a);
        }
        break;
    case 'i':
        repaint(a, browser_view_set_images(a->v, !a->v->prefs.images));
        toast(a, a->v->note);
        break;
    case 'c':
        if (!a->editing && a->v->state != BROWSER_START) {
            copy_text(a, browser_view_current_url(a->v));
            toast(a, "Address copied");
        }
        break;
    case 'v':
        if (pos_clipboard_has()) {
            if (a->editing) {
                lv_textarea_add_text(a->field, pos_clipboard_get());
            } else {
                begin_edit(a, pos_clipboard_get());
            }
        }
        break;
    default:
        if (key == LV_KEY_UP) {
            lv_obj_scroll_to_y(a->viewport, 0, LV_ANIM_OFF);
        } else if (key == LV_KEY_DOWN) {
            lv_obj_scroll_to_y(a->viewport, LV_COORD_MAX, LV_ANIM_OFF);
        }
        break;
    }
}

static void on_viewport_pressed(lv_event_t *e)
{
    struct browser_app *a = lv_event_get_user_data(e);

    if (a->editing) {
        end_edit(a);
    }
    hide_keyboard(a);
}

/* ---- the timer -------------------------------------------------------------------------- */

static void on_poll(lv_timer_t *t)
{
    struct browser_app *a = lv_timer_get_user_data(t);
    unsigned changed = 0;
    time_t wall = time(NULL);
    int i;

    /* A clock that was never set is not a time to file a visit under. */
    a->v->wall = wall > 1700000000 ? (int64_t)wall : 0;
    if (browser_session_active(a->s)) {
        changed = browser_session_poll(a->s, a->v, now_ms());
        if (changed & BROWSER_CHANGED_RESTART) {
            struct browser_cmd cmd;

            browser_view_resend(a->v, &cmd);
            changed &= ~(unsigned)BROWSER_CHANGED_RESTART;
            act(a, changed, &cmd);
            changed = 0;
        }
    }
    if (changed) {
        repaint(a, changed);
    }
    for (i = 0; i < a->nsc; i++) {
        run_shortcut(a, a->sc[i].key, a->sc[i].mods);
    }
    a->nsc = 0;
    render_some(a);
    if (a->relayout) {
        layout(a);
    }
    paint_progress(a);
    if (a->toast_until && now_ms() >= a->toast_until) {
        a->toast_until = 0;
        set_hidden(a->toast, true);
    }
    if ((a->v->store_dirty || a->v->visits.dirty || a->v->prefs_dirty) && now_ms() - a->saved_ms >= SAVE_EVERY_MS) {
        a->saved_ms = now_ms();
        if (browser_view_save(a->v) != 0) {
            LOG_WARN("%s: could not save its state", a->p->log);
        }
    }
#ifdef POCKETOS_SHELL_TEST_HOOKS
    test_steps(a);
#endif
}

/* ---- building ------------------------------------------------------------------------------ */

#ifdef POCKETOS_SHELL_TEST_HOOKS
/* The simulator only (tests/browser_shell_test.sh, tests/library_shell_test.sh):
 * POCKETOS_BROWSER_STEPS (POCKETOS_LIBRARY_STEPS for the Library) plays a
 * journey the way a finger would, one step each time the screen is settled,
 * so a headless run can show and capture each result:
 *
 *   go:<text>      type into the address field and press Enter
 *   edit:<text>    type it and stop: the suggestions show
 *   find:<words>   the Library: search; Browser: find in the page
 *   open:<address> an address, as from the start page
 *   link:<text>    follow the first link whose words are exactly <text>
 *   submit:<text>  send the page's first form with <text>
 *   newtab  private  tab:<n>  closetab  tabs  menu  bookmarks  history
 *   full  unfull  size:<n>  scroll:<block>  pictures  resume  close (the panel)
 *   back  forward  mark  home  reload
 *
 * separated by '|'. Each result is logged "<log>: step <n> shown" and held for
 * POCKETOS_BROWSER_STEP_MS / POCKETOS_LIBRARY_STEP_MS (default 2500) before
 * the next step. */
static int link_by_text(const struct web_doc *d, const char *text, size_t n)
{
    size_t r;

    for (r = 0; r < d->nruns; r++) {
        if (d->runs[r].link >= 0 && d->runs[r].len == n && memcmp(d->text + d->runs[r].off, text, n) == 0 &&
            d->links[d->runs[r].link].supported) {
            return d->runs[r].link;
        }
    }
    return -1;
}

static void test_steps(struct browser_app *a)
{
    const char *hold = getenv(a->p->library ? "POCKETOS_LIBRARY_STEP_MS" : "POCKETOS_BROWSER_STEP_MS");
    struct browser_cmd cmd;
    unsigned changed = 0;
    char step[WEB_URL_MAX];
    size_t n;

    if (!a->steps || a->v->loading || a->v->images_loading || browser_page_rendering(a->page)) {
        return;
    }
    if (a->step > 0 && a->step_shown == 0) {
        a->step_shown = now_ms();
        LOG_INFO("%s: step %d shown", a->p->log, a->step);
        return;
    }
    if (a->step > 0 && now_ms() - a->step_shown < (hold ? atoi(hold) : 2500)) {
        return;
    }
    if (!*a->steps) {
        a->steps = NULL;
        LOG_INFO("%s: steps done", a->p->log);
        return;
    }
    n = strcspn(a->steps, "|");
    snprintf(step, sizeof(step), "%.*s", (int)n, a->steps);
    a->steps += n + (a->steps[n] == '|');
    a->step++;
    a->step_shown = 0;
    memset(&cmd, 0, sizeof(cmd));
    if (strncmp(step, "go:", 3) == 0 || (a->p->library && strncmp(step, "find:", 5) == 0)) {
        do_go(a, strchr(step, ':') + 1);
        return;
    }
    if (strncmp(step, "edit:", 5) == 0) {
        begin_edit(a, step + 5);
        return;
    }
    if (strncmp(step, "find:", 5) == 0) {
        open_find(a);
        lv_textarea_set_text(a->find_field, step + 5);
        return;
    }
    if (strncmp(step, "open:", 5) == 0) {
        do_open(a, step + 5);
        return;
    }
    if (strncmp(step, "tab:", 4) == 0) {
        do_tab_select(a, atoi(step + 4));
        return;
    }
    if (strncmp(step, "scroll:", 7) == 0) {
        show_block(a, atoi(step + 7));
        return;
    }
    if (strncmp(step, "size:", 5) == 0) {
        do_text_size(a, atoi(step + 5));
        return;
    }
    if (strncmp(step, "link:", 5) == 0) {
        int link = link_by_text(&a->v->doc, step + 5, strlen(step + 5));

        if (link < 0) {
            LOG_WARN("%s: step %d: no link with those words", a->p->log, a->step);
        }
        changed = browser_view_follow(a->v, link, now_ms(), &cmd);
    } else if (strncmp(step, "submit:", 7) == 0) {
        changed = browser_view_submit(a->v, 0, step + 7, now_ms(), &cmd);
    } else if (strcmp(step, "back") == 0) {
        changed = browser_view_back(a->v, now_ms(), &cmd);
    } else if (strcmp(step, "forward") == 0) {
        changed = browser_view_forward(a->v, now_ms(), &cmd);
    } else if (strcmp(step, "reload") == 0) {
        changed = browser_view_reload(a->v, now_ms(), &cmd);
    } else if (strcmp(step, "resume") == 0) {
        changed = browser_view_resume(a->v, now_ms(), &cmd);
    } else if (strcmp(step, "mark") == 0) {
        changed = browser_view_toggle_bookmark(a->v);
        if (browser_view_save(a->v) != 0) {
            LOG_WARN("%s: could not save its state", a->p->log);
        }
    } else if (strcmp(step, "home") == 0) {
        changed = browser_view_home(a->v, now_ms(), &cmd);
    } else if (strcmp(step, "newtab") == 0) {
        do_tab_new(a, false);
        return;
    } else if (strcmp(step, "private") == 0) {
        do_tab_new(a, true);
        return;
    } else if (strcmp(step, "closetab") == 0) {
        do_tab_close(a, a->v->active);
        return;
    } else if (strcmp(step, "tabs") == 0) {
        open_tabs(a);
        return;
    } else if (strcmp(step, "menu") == 0) {
        open_menu(a);
        return;
    } else if (strcmp(step, "bookmarks") == 0) {
        open_places(a, false);
        return;
    } else if (strcmp(step, "history") == 0) {
        open_places(a, true);
        return;
    } else if (strcmp(step, "close") == 0) {
        close_panel(a);
        close_find(a);
        end_edit(a);
        return;
    } else if (strcmp(step, "full") == 0) {
        set_fullscreen(a, true);
        return;
    } else if (strcmp(step, "unfull") == 0) {
        set_fullscreen(a, false);
        return;
    } else if (strcmp(step, "pictures") == 0) {
        changed = browser_view_set_images(a->v, !a->v->prefs.images);
    }
    act(a, changed, &cmd);
}
#endif

static void build(struct browser_app *a, lv_obj_t *root)
{
    static const lv_image_dsc_t *const glyphs[K_COUNT] = { &browser_glyph_back, &browser_glyph_forward,
                                                           &browser_glyph_star, &browser_glyph_tabs,
                                                           &browser_glyph_menu };
    static const struct browser_page_cb page_cb = { page_link, page_held, page_form, page_field, page_tapped };
    lv_obj_t *k;
    lv_obj_t *lb;
    int i;

    a->frame = box(root);
    lv_obj_set_size(a->frame, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(a->frame, LV_FLEX_FLOW_COLUMN);
    pos_style_add(a->frame, POS_STYLE_WEB_GROUND, 0);

    /* The row: the pill, and in landscape the keys round it. */
    a->top = box(a->frame);
    lv_obj_set_width(a->top, LV_PCT(100));
    lv_obj_set_height(a->top, BAR_H);
    lv_obj_set_flex_flow(a->top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(a->top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(a->top, 4, 0);

    a->pill = box(a->top);
    lv_obj_set_height(a->pill, PILL_H);
    lv_obj_set_width(a->pill, 1);
    lv_obj_set_flex_grow(a->pill, 1);
    lv_obj_set_flex_flow(a->pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(a->pill, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(a->pill, 2, 0);
    lv_obj_set_ext_click_area(a->pill, (KEY - PILL_H) / 2);
    pos_style_add(a->pill, POS_STYLE_WEB_PILL, 0);
    lv_obj_add_flag(a->pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(a->pill, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(a->pill, on_pill, LV_EVENT_CLICKED, a);
    a->state_key = glyph_key(a->pill, &browser_glyph_search, on_state_key, a, &a->state_img);
    lv_obj_set_size(a->state_key, PILL_H, PILL_H);
    lv_obj_set_ext_click_area(a->state_key, (KEY - PILL_H) / 2);
    a->pill_text = pocketui_label(a->pill, "", POS_STYLE_ROW_TITLE);
    lv_label_set_long_mode(a->pill_text, LV_LABEL_LONG_DOT);
    lv_obj_set_width(a->pill_text, 1);
    lv_obj_set_flex_grow(a->pill_text, 1);
    lv_obj_set_height(a->pill_text, lv_font_get_line_height(lv_obj_get_style_text_font(a->pill_text, LV_PART_MAIN)));
    a->pill_hint = pocketui_label(a->pill, a->p->field_hint ? a->p->field_hint : "Search or type an address",
                                  POS_STYLE_TEXT_SECONDARY);
    lv_label_set_long_mode(a->pill_hint, LV_LABEL_LONG_DOT);
    lv_obj_set_width(a->pill_hint, 1);
    lv_obj_set_flex_grow(a->pill_hint, 1);
    lv_obj_set_height(a->pill_hint, lv_font_get_line_height(lv_obj_get_style_text_font(a->pill_hint, LV_PART_MAIN)));
    /* The field is the pill's own: no plate of its own inside it. */
    a->field = pocketui_text_field(a->pill, a->p->field_hint ? a->p->field_hint : "Search or type an address", true);
    a->field_wrap = lv_obj_get_parent(a->field);
    lv_obj_set_width(a->field_wrap, 1);
    lv_obj_set_flex_grow(a->field_wrap, 1);
    lv_obj_set_height(a->field, PILL_H - 8);
    lv_obj_set_style_bg_opa(a->field, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(a->field, 0, 0);
    lv_obj_set_style_outline_width(a->field, 0, 0);
    lv_obj_set_style_outline_width(a->field, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_pad_hor(a->field, 4, 0);
    pos_style_add(a->field, POS_STYLE_ROW_TITLE, 0);
    lv_obj_set_style_pad_ver(a->field, (PILL_H - 8 - pocketui_role_line_height(POS_STYLE_ROW_TITLE)) / 2, 0);
    lv_textarea_set_max_length(a->field, WEB_URL_MAX - 1);
    lv_obj_add_event_cb(a->field, on_field_clicked, LV_EVENT_CLICKED, a);
    lv_obj_add_event_cb(a->field, on_field_changed, LV_EVENT_VALUE_CHANGED, a);
    lv_obj_add_event_cb(a->field, on_field_insert, LV_EVENT_INSERT, a);
    lv_obj_add_event_cb(a->field, on_field_key, LV_EVENT_KEY, a);
    lv_obj_add_event_cb(a->field, on_field_ready, LV_EVENT_READY, a);
    lv_obj_add_event_cb(a->field, on_field_cancel, LV_EVENT_CANCEL, a);
    a->pill_key = glyph_key(a->pill, &browser_glyph_reload, on_pill_key, a, &a->pill_key_img);
    lv_obj_set_size(a->pill_key, PILL_H, PILL_H);
    lv_obj_set_ext_click_area(a->pill_key, (KEY - PILL_H) / 2);

    /* The loading line. */
    a->track = box(a->frame);
    lv_obj_set_size(a->track, LV_PCT(100), PROGRESS_H);
    a->bar = box(a->track);
    lv_obj_set_size(a->bar, 0, PROGRESS_H);
    pos_style_add(a->bar, POS_STYLE_WEB_PROGRESS, 0);
    set_hidden(a->bar, true);

    /* The page, and what lies over it. */
    a->body = box(a->frame);
    lv_obj_set_width(a->body, LV_PCT(100));
    lv_obj_set_height(a->body, 1);
    lv_obj_set_flex_grow(a->body, 1);
    a->viewport = box(a->body);
    lv_obj_set_size(a->viewport, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(a->viewport, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(a->viewport, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_scroll_dir(a->viewport, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(a->viewport, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_add_event_cb(a->viewport, on_viewport_pressed, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->viewport, on_viewport_key, LV_EVENT_KEY, a);
    pos_input_add_obj(a->viewport);
    a->start = column(a->viewport, 16);
    a->page_col = column(a->viewport, 16);
    set_hidden(a->page_col, true);
    a->error = column(a->viewport, 12);
    set_hidden(a->error, true);
    a->page = browser_page_create(a->page_col, &page_cb, a);

    a->suggest = box(a->body);
    lv_obj_add_flag(a->suggest, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_height(a->suggest, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->suggest, LV_FLEX_FLOW_COLUMN);
    pos_style_add(a->suggest, POS_STYLE_WEB_SHEET, 0);
    lv_obj_set_style_clip_corner(a->suggest, true, 0);
    set_hidden(a->suggest, true);

    a->fs_exit = glyph_key(a->body, &browser_glyph_fullscreen_exit, on_fs_exit, a, NULL);
    lv_obj_add_flag(a->fs_exit, LV_OBJ_FLAG_FLOATING);
    pos_style_add(a->fs_exit, POS_STYLE_WEB_CARD, 0);
    lv_obj_set_style_radius(a->fs_exit, LV_RADIUS_CIRCLE, 0);
    set_hidden(a->fs_exit, true);

    a->toast = box(a->body);
    lv_obj_add_flag(a->toast, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_size(a->toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(a->toast, 20, 0);
    lv_obj_set_style_pad_ver(a->toast, 12, 0);
    lv_obj_set_style_max_width(a->toast, LV_PCT(90), 0);
    pos_style_add(a->toast, POS_STYLE_WEB_SHEET, 0);
    lv_obj_set_style_radius(a->toast, LV_RADIUS_CIRCLE, 0);
    lb = pocketui_label(a->toast, "", POS_STYLE_TEXT_PRIMARY);
    lv_label_set_long_mode(lb, LV_LABEL_LONG_DOT);
    lv_obj_set_style_max_width(lb, 480, 0);
    set_hidden(a->toast, true);

    /* Find in page: a row of its own in the foot row's place. */
    a->findbar = row(a->frame, 4);
    lv_obj_set_style_pad_top(a->findbar, 4, 0);
    a->find_field = pocketui_text_field(a->findbar, "Find in page", true);
    lv_obj_set_width(lv_obj_get_parent(a->find_field), 1);
    lv_obj_set_flex_grow(lv_obj_get_parent(a->find_field), 1);
    lv_textarea_set_max_length(a->find_field, BROWSER_FIND_MAX - 1);
    lv_obj_add_event_cb(a->find_field, on_find_changed, LV_EVENT_VALUE_CHANGED, a);
    lv_obj_add_event_cb(a->find_field, on_find_ready, LV_EVENT_READY, a);
    lv_obj_add_event_cb(a->find_field, on_find_close, LV_EVENT_CANCEL, a);
    lv_obj_add_event_cb(a->find_field, on_find_field_clicked, LV_EVENT_CLICKED, a);
    a->find_count = pocketui_label(a->findbar, "", POS_STYLE_CAPTION);
    lv_obj_set_style_pad_hor(a->find_count, 8, 0);
    glyph_key(a->findbar, &browser_glyph_up, on_find_prev, a, NULL);
    glyph_key(a->findbar, &browser_glyph_down, on_find_next, a, NULL);
    glyph_key(a->findbar, &browser_glyph_close, on_find_close, a, NULL);
    set_hidden(a->findbar, true);

    /* The foot row (portrait). */
    a->bottom = box(a->frame);
    lv_obj_set_width(a->bottom, LV_PCT(100));
    lv_obj_set_height(a->bottom, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->bottom, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(a->bottom, LV_FLEX_ALIGN_SPACE_AROUND, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(a->bottom, 4, 0);
    for (i = 0; i < K_COUNT; i++) {
        a->key[i] = glyph_key(a->bottom, glyphs[i], on_key, a, &a->key_img[i]);
    }
    k = a->key[K_TABS];
    a->tab_count = pocketui_label(k, "1", POS_STYLE_WEB_BADGE);
    lv_obj_center(a->tab_count);
}

/* ---- the app ------------------------------------------------------------------------------ */

static const struct browser_profile browser_profile = {
    .log = "browser",
};

void *browser_app_create(lv_obj_t *root, const struct browser_profile *p, const char *store_path)
{
    struct browser_app *a = calloc(1, sizeof(*a));
    uint32_t t0 = lv_tick_get();
    char why[128];
    int restored = 0;
    bool live = false;

    if (!a) {
        return NULL;
    }
    a->p = p;
    a->v = malloc(sizeof(*a->v));
    a->s = malloc(sizeof(*a->s));
    a->find = calloc(1, sizeof(*a->find));
    if (!a->v || !a->s || !a->find) {
        free(a->v);
        free(a->s);
        free(a->find);
        free(a);
        return NULL;
    }
    a->rename = -1;
    a->want_block = -1;
    browser_view_init(a->v, store_path, why, sizeof(why));
    if (p->library) {
        browser_view_set_library(a->v);
    }
    if (why[0]) {
        LOG_WARN("%s: remembered state %s (%s)", p->log,
                 a->v->store_unreadable ? "cannot be read: nothing is saved over it this time"
                 : a->v->store_aside    ? "not used: kept as state.bad at the next save"
                                        : "partly used: bad lines skipped",
                 why);
    }
    if (!p->library) {
        /* The tabs of the last run, asleep: nothing is fetched for them
         * until one is asked for. After a restart in place (a rotation) the
         * file in the runtime directory is the one, private tabs and all,
         * and the tab that was on screen loads again at once. */
        if (store_path) {
            snprintf(a->tabs_path, sizeof(a->tabs_path), "%.480s.tabs", store_path);
        } else {
            snprintf(a->tabs_path, sizeof(a->tabs_path), "%.400s/browser/tabs", pocketos_state_dir());
        }
        /* In a directory of its own: the file's directory is made private,
         * and the runtime directory itself is everyone's. */
        snprintf(a->live_path, sizeof(a->live_path), "%.400s/browser.restart/tabs", pocketos_runtime_dir());
        restored = browser_view_session_load(a->v, a->live_path, true);
        if (restored > 0) {
            live = true;
        } else {
            restored = browser_view_session_load(a->v, a->tabs_path, false);
        }
    }
    browser_session_init(a->s);
    build(a, root);
    a->hint_shown = NULL;
    a->saved_ms = now_ms();
    a->timer = lv_timer_create(on_poll, BROWSER_POLL_MS, a);
    /* Only now: building lays objects out as it goes. */
    lv_obj_add_event_cb(a->frame, on_frame_size, LV_EVENT_SIZE_CHANGED, a);
    a->screen = lv_screen_active();
    lv_obj_add_event_cb(a->screen, on_theme, (lv_event_code_t)pos_event_theme_changed(), a);
    pos_input_set_shortcuts(on_shortcut, a);
    pos_input_focus(a->viewport);
    a->relayout = true;
    layout(a);
    /* No helper yet: it starts with the first page, so the start page costs
     * nothing but itself. */
    repaint(a, BROWSER_CHANGED_STATE | BROWSER_CHANGED_START | BROWSER_CHANGED_FIELD | BROWSER_CHANGED_STATUS);
    LOG_INFO("%s: start page in %u ms, %d bookmark(s), %d recent, %d tab(s)%s", p->log, lv_tick_elaps(t0),
             a->v->store.nbookmark, a->v->store.nrecent, a->v->ntabs, live ? " (restart in place)" : "");
    if (live && a->v->resume[0]) {
        struct browser_cmd cmd;
        unsigned changed = browser_view_resume(a->v, now_ms(), &cmd);

        act(a, changed, &cmd);
    }
#ifdef POCKETOS_SHELL_TEST_HOOKS
    if (!p->library) {
        /* The simulator only (tests/browser_shell_test.sh): open a page at
         * once, as if typed, so a headless run can show one. */
        const char *first = getenv("POCKETOS_BROWSER_OPEN");

        /* Once: after a restart in place the tabs are what the journey
         * left, and it is not played again over them. */
        if (first && *first && !live) {
            do_go(a, first);
        }
        /* A journey is played once, in the Browser it was first opened in:
         * not again each time Browser is opened, and not after a restart in
         * place, which keeps the environment. The copy lives as long as the
         * simulator does. */
        {
            const char *journey = getenv("POCKETOS_BROWSER_STEPS");

            a->steps = journey && !live ? strdup(journey) : NULL;
            unsetenv("POCKETOS_BROWSER_STEPS");
        }
    } else {
        a->steps = getenv("POCKETOS_LIBRARY_STEPS");
    }
#endif
    (void)restored;
    return a;
}

static void *browser_create(lv_obj_t *root)
{
    return browser_app_create(root, &browser_profile, NULL);
}

void browser_app_destroy(void *priv)
{
    struct browser_app *a = priv;
    struct pocketos_orientation o;

    if (!a) {
        return;
    }
    /* The frame outlives this by a moment, until the shell deletes the app's
     * objects; nothing may call back into a freed app in between. */
    pos_input_set_shortcuts(NULL, NULL);
    lv_obj_remove_event_cb_with_user_data(a->frame, on_frame_size, a);
    lv_obj_remove_event_cb_with_user_data(a->screen, on_theme, a);
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    if (a->fullscreen) {
        pocketos_shell_set_fullscreen(false);
    }
    /* The tabs, for the next run - and, when the shell is about to restart
     * in place to turn the display, everything needed to be here again
     * after it, in the runtime directory, which is memory. */
    if (!a->p->library) {
        keep_position(a);
        if (browser_view_session_save(a->v, a->tabs_path, false) != 0) {
            LOG_WARN("%s: could not save its tabs", a->p->log);
        }
        pocketos_shell_orientation(&o);
        if (o.applying && browser_view_session_save(a->v, a->live_path, true) != 0) { /* memory only */
            LOG_WARN("%s: could not keep its tabs across the restart", a->p->log);
        }
    }
    /* Private tabs end with the app; what was copied in one goes with them. */
    pos_clipboard_drop_private();
    /* The page's pictures point into the view's memory: their objects go
     * first. */
    browser_page_clear(a->page);
    browser_page_destroy(a->page);
    /* Leaving the app ends every connection and the helper with it. */
    browser_session_abandon(a->s, BROWSER_DESTROY_GRACE_MS);
    if (browser_view_save(a->v) != 0) {
        LOG_WARN("%s: could not save its state", a->p->log);
    }
    browser_view_free(a->v);
    pocketos_shell_keyboard_hide();
    free(a->find);
    free(a->s);
    free(a->v);
    free(a);
}

/* One level back inside Browser (the Back action): out of what is open, and
 * then back through the tab's pages. */
static int browser_back(void *priv)
{
    struct browser_app *a = priv;

    if (!a) {
        return 0;
    }
    if (step_out(a)) {
        return 1;
    }
    if (browser_view_can_back(a->v)) {
        do_cmd(a, browser_view_back);
        return 1;
    }
    return 0;
}

LV_IMAGE_DECLARE(pos_app_icon_browser);

const struct pocketos_app app_browser = {
    .id = "browser",
    .name = "Browser",
    /* The launcher draws the Doors icon (DS 20); the glyph is the text icon. */
    .icon = LV_SYMBOL_DIRECTORY,
    /* A first-party icon in the extension's line language: a globe
     * (docs/design/doors-app-icons/README.md). */
    .icon_mask = &pos_app_icon_browser,
    .create = browser_create,
    .tick = NULL,
    .destroy = browser_app_destroy,
    /* The page is the screen (DS 30.4, §70.1): no status cluster. */
    .chrome = POCKETOS_CHROME_NONE,
    /* Immersive in both orientations (DS §68, §70.1): the shell's back
     * corner floats over the top-left, and the address row lies beside it. */
    .header = POCKETOS_HEADER_IMMERSIVE,
    .back = browser_back,
};
