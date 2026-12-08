/*
 * The DOORS launcher. See home.h; the geometry is home_layout.c.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "home.h"

#include "art.h"
#include "home_layout.h"
#include "hub.h"
#include "hub_layout.h"
#include "pocketlog/pocketlog.h"
#include "pocketui.h"
#include "pos_glyphs.h"
#include "pos_input.h"
#include "tile.h"

#include <ctype.h>
#include <string.h>

_Static_assert((int)HOME_HUE_RADIO == (int)POS_HUE_RADIO && (int)HOME_HUE_MESH == (int)POS_HUE_MESH &&
                   (int)HOME_HUE_NETWORK == (int)POS_HUE_NETWORK && (int)HOME_HUE_TOOLS == (int)POS_HUE_TOOLS &&
                   (int)HOME_HUE_AI == (int)POS_HUE_AI && (int)HOME_HUE_GAMES == (int)POS_HUE_GAMES &&
                   (int)HOME_HUE_SETTINGS == (int)POS_HUE_SETTINGS &&
                   (int)HOME_HUE_FILES == (int)POS_HUE_FILES && (int)HOME_HUE_APPS == (int)POS_HUE_APPS,
               "home_layout.h hues are pos_styles.h's");

_Static_assert(HOME_TILE_W == TILE_W && HOME_TILE_H == TILE_H && HOME_HERO_W == TILE_HERO_W && HOME_GAP == TILE_GAP,
               "home_layout.h lays out tile.h's tiles");

/* A folder's tile with no picture: a symbol on the drawn tile, as an app
 * without a mask gets its text icon. */
static const char *const folder_symbol[HOME_FOLDER_COUNT] = {
    [HOME_FOLDER_GAMES] = LV_SYMBOL_PLAY,
    [HOME_FOLDER_UTILITIES] = LV_SYMBOL_SETTINGS,
    [HOME_FOLDER_APPS] = LV_SYMBOL_LIST,
};

struct cell {
    const struct pocketos_app *app; /* NULL: a folder's cell, an empty favorite, the picker's Clear */
    enum home_folder folder;        /* the folder the cell opens, or NONE */
    int fav;                        /* the favorite slot this cell is, or -1 */
    bool pick;                      /* the picker's: choosing it gives the slot app (NULL: clears it) */
    enum pos_env_hue hue;
    lv_obj_t *obj;
    lv_obj_t *label;
    lv_image_dsc_t *icon; /* its picture, owned; NULL for a drawn tile */
};

/* One page of cells: the launcher's own, or the open folder's (or the
 * favorite picker's, which is built the same way). */
struct page {
    lv_obj_t *root;
    /* What scrolls when the page is longer than the screen: the launcher's
     * own page as a whole; on a folder's wall the doors only, under a header
     * that stays - the way back is always there, and no door passes under
     * it or under the status cluster. */
    lv_obj_t *scroller;
    struct cell cells[HOME_MAX_APPS];
    int ncells;
    int focus; /* the cell the keys act on, or -1 */
};

enum pending {
    PENDING_NONE = 0,
    PENDING_OPEN_FOLDER,
    PENDING_CLOSE_FOLDER,
    PENDING_OPEN_APP,
    PENDING_PICK,   /* open the picker for pending_slot */
    PENDING_ASSIGN, /* give pending_slot pending_app, or clear it */
};

static struct {
    lv_obj_t *container; /* the shell's handle: both pages */
    struct page root;    /* the launcher's own page */
    struct page folder;  /* the open folder's (or picker's) page; its root is NULL when none is open */
    lv_obj_t *back;      /* its way back */
    enum home_folder open;
    /* The Games Hub (hub.h): the Games folder's page when its art is here.
     * Its posters are folder.cells, each holding its own art; the lobby's
     * art is held here. */
    bool hub;
    struct hub_layout hub_lay;
    lv_image_dsc_t *hub_lobby_art;
    lv_obj_t *hub_lobby; /* the lobby widget, for home_hub_lobby_area */
    int picking;         /* the slot the page is the picker for, or -1 */
    /* The favorites: what each slot holds ("" = empty), and where its cell is. */
    char fav[HOME_FAVORITES][HOME_FAVORITE_ID_MAX];
    struct home_rect fav_rect[HOME_FAVORITES];
    lv_obj_t *clock;
    lv_obj_t *date;
    int date_lines; /* 2: the date is shown as the day over the date */
    struct home_actions actions;
    struct home_info info;
    /* What building a folder's page needs later. */
    const struct pocketos_app *const *apps;
    size_t napps;
    bool landscape;
    struct home_rect keepout;
    int32_t inset_bottom;
    int32_t width; /* the content area the launcher was built for */
    int32_t height;
    /* Keys. */
    bool keys_shown; /* a key has been used since the last touch: the mark follows the focus */
    enum pending pending;
    enum home_folder pending_folder;
    const struct pocketos_app *pending_app;
    int pending_slot;
} home = { .picking = -1 };

static struct home_rect rect_of(const lv_area_t *a)
{
    struct home_rect r = { a->x1, a->y1, lv_area_get_width(a), lv_area_get_height(a) };

    return r;
}

static void place(lv_obj_t *obj, const struct home_rect *r)
{
    lv_obj_set_pos(obj, r->x, r->y);
    lv_obj_set_size(obj, r->w, r->h);
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static struct page *showing(void)
{
    return home.folder.root ? &home.folder : &home.root;
}

/* ---- deferred navigation ------------------------------------------------ *
 *
 * A tap or a key arrives inside an LVGL event, and what it asks for - a page
 * built, a page deleted with the button that was tapped on it, an app opened
 * and the focus given to it - must not happen there: LVGL does not keep a
 * focus changed inside an event, and an object must not be deleted inside
 * its own. The request is recorded and carried out on the next timer pass.
 * One at a time: a second before the first is done is the same finger or key
 * again, and is dropped. */

static void page_close(void);
static void show_focus(struct page *p, int k);

static void run_pending(void *unused)
{
    enum pending p = home.pending;
    enum home_folder f = home.pending_folder;
    const struct pocketos_app *app = home.pending_app;
    int slot = home.pending_slot;

    (void)unused;
    home.pending = PENDING_NONE;
    home.pending_app = NULL;
    switch (p) {
    case PENDING_PICK:
        home_favorite_pick(slot);
        break;
    case PENDING_ASSIGN:
        /* The picker goes first, with the cell that was chosen on it; then
         * the slot's own cell is rebuilt, and the keys come back to it. */
        page_close();
        if (home_favorite_set(slot, app ? app->id : NULL) == 0) {
            home.root.focus = slot;
            if (home.keys_shown) {
                show_focus(&home.root, slot);
            }
        }
        break;
    case PENDING_OPEN_FOLDER: {
        const struct home_folder_def *def = home_folder_get(f);

        if (def) {
            home_folder_open(def->id);
        }
        break;
    }
    case PENDING_CLOSE_FOLDER:
        home_folder_close();
        break;
    case PENDING_OPEN_APP:
        if (app && home.actions.open) {
            home.actions.open(app);
        }
        break;
    default:
        break;
    }
}

static bool request_slot(enum pending p, enum home_folder f, const struct pocketos_app *app, int slot)
{
    if (home.pending != PENDING_NONE) {
        return false;
    }
    home.pending = p;
    home.pending_folder = f;
    home.pending_app = app;
    home.pending_slot = slot;
    lv_async_call(run_pending, NULL);
    return true;
}

static void request(enum pending p, enum home_folder f, const struct pocketos_app *app)
{
    request_slot(p, f, app, -1);
}

/* ---- cells ------------------------------------------------------------- */

static void activate(const struct cell *c)
{
    if (c->pick) {
        request_slot(PENDING_ASSIGN, HOME_FOLDER_NONE, c->app, home.picking);
    } else if (c->fav >= 0 && !c->app) {
        request_slot(PENDING_PICK, HOME_FOLDER_NONE, NULL, c->fav);
    } else if (c->folder != HOME_FOLDER_NONE) {
        request(PENDING_OPEN_FOLDER, c->folder, NULL);
    } else if (c->app) {
        request(PENDING_OPEN_APP, HOME_FOLDER_NONE, c->app);
    }
}

static int index_of(const struct page *p, const struct cell *c)
{
    return (c >= p->cells && c < p->cells + p->ncells) ? (int)(c - p->cells) : -1;
}

static void on_cell_pressed(lv_event_t *e)
{
    struct cell *c = lv_event_get_user_data(e);
    struct page *p = showing();
    int k = index_of(p, c);

    /* A finger takes over from the keys: the mark goes, and the focus is
     * where the finger was, so a key after it starts from there. */
    if (home.keys_shown && p->focus >= 0 && p->focus < p->ncells) {
        lv_obj_clear_state(p->cells[p->focus].obj, LV_STATE_FOCUSED);
        lv_obj_invalidate(p->cells[p->focus].obj);
    }
    home.keys_shown = false;
    if (k >= 0) {
        p->focus = k;
    }
}

static void on_cell_clicked(lv_event_t *e)
{
    activate(lv_event_get_user_data(e));
}

/* A finger held on a favorite's slot (LVGL's long press: never sent once
 * the page has started to scroll under it). The picker opens on the next
 * timer pass, and the finger is ignored until it lifts: its release must
 * neither open the slot's app (LVGL sends CLICKED after a long press) nor
 * land on the picker, which is now under it. */
static void on_cell_long_pressed(lv_event_t *e)
{
    struct cell *c = lv_event_get_user_data(e);

    if (c->fav < 0 || home.folder.root) {
        return;
    }
    if (request_slot(PENDING_PICK, HOME_FOLDER_NONE, NULL, c->fav)) {
        lv_indev_wait_release(lv_event_get_indev(e));
    }
}

static const char *cell_id(const struct cell *c)
{
    const struct home_folder_def *def = home_folder_get(c->folder);

    return c->app ? c->app->id : def ? def->id : "";
}

/* What home_focus_id says for a cell: its app or folder, or the place. */
static const char *cell_name(const struct cell *c)
{
    static const char *const slots[HOME_FAVORITES] = { "favorite-1", "favorite-2", "favorite-3" };

    if (c->fav >= 0 && c->fav < HOME_FAVORITES) {
        return slots[c->fav];
    }
    return (c->pick && !c->app) ? "clear" : cell_id(c);
}

/* One place as a door tile (tile.h): an app's or a folder's picture with
 * its name on the foot; a folder's also says how many apps it holds. A hero
 * is the same tile at the hero's width, with the hero's picture. */
static void cell_create(lv_obj_t *parent, struct cell *c, const struct home_rect *r, struct home_info *count)
{
    const struct home_folder_def *def = home_folder_get(c->folder);
    bool place = !c->app && !def; /* an empty favorite, the picker's Clear */
    bool hero = r->w >= HOME_HERO_W;
    struct tile_spec spec;
    struct tile t;
    char art[48];
    char n[8];

    memset(&spec, 0, sizeof(spec));
    spec.x = r->x;
    spec.y = r->y;
    spec.w = r->w;
    spec.h = r->h;
    spec.hue = c->hue;
    spec.dim = place;
    spec.open_ground = parent == home.root.root && pos_launch_scene() != POS_LAUNCH_WALL;
    if (place) {
        /* The empty door for a favorite to be put in; Clear is drawn. */
        spec.art = c->pick ? NULL : "tile-slot";
        spec.symbol = c->pick ? LV_SYMBOL_CLOSE : LV_SYMBOL_PLUS;
        spec.name = c->pick ? "Clear" : "Add";
    } else {
        if (tile_art_name(cell_id(c), hero, art, sizeof(art)) == 0) {
            spec.art = art;
        }
        spec.name = c->app ? c->app->name : def->name;
        if (c->app) {
            spec.mask = c->app->icon_mask;
            spec.symbol = c->app->icon;
        } else {
            spec.symbol = folder_symbol[c->folder];
            lv_snprintf(n, sizeof(n), "%d", home_folder_size(def->id));
            spec.count = n;
        }
    }
    tile_create(parent, &spec, &t);
    c->obj = t.obj;
    c->label = t.label;
    c->icon = t.art;
    if (count) {
        if (t.art) {
            count->icons_art++;
        } else {
            count->icons_fallback++;
        }
    }
    lv_obj_add_event_cb(c->obj, on_cell_pressed, LV_EVENT_PRESSED, c);
    lv_obj_add_event_cb(c->obj, on_cell_clicked, LV_EVENT_CLICKED, c);
    if (c->fav >= 0) {
        lv_obj_add_event_cb(c->obj, on_cell_long_pressed, LV_EVENT_LONG_PRESSED, c);
    }
}

/* The art a page's cells hold. Called after the objects that drew it are
 * gone: nothing may point at an image that has been released. */
static void cells_release(struct page *p)
{
    int k;

    for (k = 0; k < p->ncells; k++) {
        art_free(p->cells[k].icon);
        p->cells[k].icon = NULL;
    }
    p->ncells = 0;
    p->focus = -1;
}

/* ---- captions, header, buttons ------------------------------------------- */

/* A group's name over its doors, or a wall's count line. */
static lv_obj_t *caption_create(lv_obj_t *parent, const struct home_rect *r, const char *text, lv_text_align_t align)
{
    lv_obj_t *o = lv_label_create(parent);
    int32_t lh;

    pos_style_add(o, POS_STYLE_LAUNCH_CAPTION, 0);
    lv_label_set_text(o, text);
    lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_DOTS);
    lh = lv_font_get_line_height(lv_obj_get_style_text_font(o, LV_PART_MAIN));
    lv_obj_set_size(o, r->w, lh);
    lv_obj_set_style_text_align(o, align, 0);
    lv_obj_set_pos(o, r->x, r->y + (r->h - lh) / 2);
    return o;
}

static void on_action(lv_event_t *e)
{
    void (*fn)(void) = (void (*)(void))lv_event_get_user_data(e);

    if (fn) {
        fn();
    }
}

static lv_obj_t *action_button(const struct home_rect *r, const lv_image_dsc_t *glyph, const char *text,
                               void (*fn)(void))
{
    lv_obj_t *b = plain(home.root.root);
    lv_obj_t *o;

    pos_style_add(b, POS_STYLE_LAUNCH_BUTTON, 0);
    pos_style_add(b, POS_STYLE_LAUNCH_BUTTON_PRESSED, LV_STATE_PRESSED);
    place(b, r);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 10, 0);
    lv_obj_add_event_cb(b, on_action, LV_EVENT_CLICKED, (void *)fn);
    o = lv_image_create(b);
    lv_obj_remove_style_all(o);
    pos_style_add(o, POS_STYLE_LAUNCH_GLYPH, 0);
    lv_image_set_src(o, glyph);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    o = lv_label_create(b);
    pos_style_add(o, POS_STYLE_LAUNCH_TEXT, 0);
    lv_label_set_text(o, text);
    return b;
}

/* The time at the wall's left edge, clear of the status cluster (DS §36),
 * and the date: on its own line under the time, or - in the one-row header
 * of landscape - beside it, on the time's centre line. */
static void header_create(const struct home_rect *band, const struct home_rect *date_row, bool compact,
                          bool centred, int date_lines)
{
    lv_obj_t *h = plain(home.root.root);
    int32_t lh;

    place(h, band);
    home.clock = lv_label_create(h);
    pos_style_add(home.clock, compact ? POS_STYLE_LAUNCH_CLOCK_COMPACT : POS_STYLE_LAUNCH_CLOCK, 0);
    lv_label_set_text(home.clock, "--:--");
    lv_obj_align(home.clock, centred ? LV_ALIGN_CENTER : compact ? LV_ALIGN_LEFT_MID : LV_ALIGN_TOP_LEFT, 0, 0);
    home.date = lv_label_create(home.root.root);
    pos_style_add(home.date, POS_STYLE_LAUNCH_DATE, 0);
    lv_label_set_text(home.date, "");
    home.date_lines = date_lines;
    if (centred) {
        /* In the doorway's opening (DS §69.13): centred on it, the date on
         * two lines when the opening is the narrow one. */
        lv_obj_set_style_text_align(home.date, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(home.date, date_lines > 1 ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(home.date, date_row->x, date_row->y);
        lv_obj_set_size(home.date, date_row->w, date_row->h);
        return;
    }
    lv_label_set_long_mode(home.date, LV_LABEL_LONG_MODE_DOTS);
    lh = lv_font_get_line_height(lv_obj_get_style_text_font(home.date, LV_PART_MAIN));
    lv_obj_set_pos(home.date, date_row->x, compact ? date_row->y + (date_row->h - lh) / 2 + 2 : date_row->y);
    lv_obj_set_size(home.date, date_row->w, lh);
}

/* The one call that changes the label only when the text does: a clock that
 * rewrites itself every second invalidates the photograph under it every
 * second, and on the panel that is a redraw nobody can see. */
static void set_if_changed(lv_obj_t *label, const char *text)
{
    if (label && strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

void home_set_time(const char *hm, const char *date)
{
    char two[64];

    set_if_changed(home.clock, hm ? hm : "--:--");
    if (home.date_lines > 1 && date && date[0]) {
        /* "Tuesday 8 December" as the day over the date. */
        char *sp;

        lv_snprintf(two, sizeof(two), "%s", date);
        sp = strchr(two, ' ');
        if (sp) {
            *sp = '\n';
        }
        date = two;
    }
    set_if_changed(home.date, (date && date[0]) ? date : "Time not set");
}

/* ---- keys ----------------------------------------------------------------- */

/* Move the keys' focus to cell k of page p and bring it into view. Moving
 * the mark is redrawing two cells; no LVGL focus changes hands. */
/* Whether b comes after a as the page is read: row by row from the top,
 * left to right. */
static bool reads_after(const lv_area_t *a, const lv_area_t *b)
{
    return b->y1 > a->y1 || (b->y1 == a->y1 && b->x1 > a->x1);
}

/* The cell the page is read from: its top row's leftmost. */
static int first_cell(const struct page *p)
{
    int best = 0;
    int k;

    for (k = 1; k < p->ncells; k++) {
        lv_area_t a;
        lv_area_t b;

        lv_obj_get_coords(p->cells[best].obj, &a);
        lv_obj_get_coords(p->cells[k].obj, &b);
        if (reads_after(&b, &a)) {
            best = k;
        }
    }
    return best;
}

static void show_focus(struct page *p, int k)
{
    if (p->focus >= 0 && p->focus < p->ncells) {
        lv_obj_clear_state(p->cells[p->focus].obj, LV_STATE_FOCUSED);
        lv_obj_invalidate(p->cells[p->focus].obj);
    }
    p->focus = k;
    if (k >= 0 && k < p->ncells) {
        lv_obj_add_state(p->cells[k].obj, LV_STATE_FOCUSED);
        lv_obj_invalidate(p->cells[k].obj);
        /* In the first row, the whole top of the page - the time, or the
         * way back and the name - comes back into view with it. */
        if (lv_obj_get_y(p->cells[k].obj) <= lv_obj_get_y(p->cells[first_cell(p)].obj)) {
            lv_obj_scroll_to_y(p->scroller ? p->scroller : p->root, 0, LV_ANIM_OFF);
        } else {
            lv_obj_scroll_to_view(p->cells[k].obj, LV_ANIM_OFF);
        }
    }
}

/* The next cell from `from` for key, by where the tiles are (the wall is
 * not a list: the favorites are its first cells and its last row). An arrow
 * goes to the nearest tile in its direction that lies beside the focused
 * one; of several equally near, to the one most beside it (Down from a hero
 * is the door wholly under it, not the one that only reaches under), and of
 * those the one whose edge starts closest. Where no tile lies beside:
 * Up and Down take the nearest row and, in it, the tile nearest in x; Left
 * and Right step to the tile read before or after this one, so they run on
 * from the end of a row to the start of the next. Nothing moves past the
 * wall's edge: the focus stays where it is. */
static int neighbour(const struct page *p, int from, uint32_t key)
{
    bool horizontal = key == LV_KEY_LEFT || key == LV_KEY_RIGHT;
    bool forward = key == LV_KEY_RIGHT || key == LV_KEY_DOWN;
    lv_area_t f;
    int best = -1;
    int32_t best_d = 0;
    int32_t best_shared = 0;
    int32_t best_o = 0;
    int k;

    lv_obj_get_coords(p->cells[from].obj, &f);
    for (k = 0; k < p->ncells; k++) {
        lv_area_t a;
        int32_t d;
        int32_t shared;
        int32_t o;
        bool beside;

        if (k == from) {
            continue;
        }
        lv_obj_get_coords(p->cells[k].obj, &a);
        if (horizontal) {
            d = forward ? a.x1 - f.x2 : f.x1 - a.x2;
            beside = a.y1 <= f.y2 && f.y1 <= a.y2;
            shared = LV_MIN(a.y2, f.y2) - LV_MAX(a.y1, f.y1);
            o = a.y1 > f.y1 ? a.y1 - f.y1 : f.y1 - a.y1;
        } else {
            d = forward ? a.y1 - f.y2 : f.y1 - a.y2;
            beside = a.x1 <= f.x2 && f.x1 <= a.x2;
            shared = LV_MIN(a.x2, f.x2) - LV_MAX(a.x1, f.x1);
            o = a.x1 > f.x1 ? a.x1 - f.x1 : f.x1 - a.x1;
        }
        if (d < 0 || !beside) {
            continue;
        }
        if (best < 0 || d < best_d || (d == best_d && (shared > best_shared || (shared == best_shared && o < best_o)))) {
            best = k;
            best_d = d;
            best_shared = shared;
            best_o = o;
        }
    }
    if (best >= 0) {
        return best;
    }
    for (k = 0; k < p->ncells; k++) {
        lv_area_t a;
        lv_area_t b;

        if (k == from) {
            continue;
        }
        lv_obj_get_coords(p->cells[k].obj, &a);
        if (horizontal) {
            /* The tile read next (or before): the nearest in reading order. */
            if (forward ? !reads_after(&f, &a) : !reads_after(&a, &f)) {
                continue;
            }
            if (best >= 0) {
                lv_obj_get_coords(p->cells[best].obj, &b);
                if (forward ? !reads_after(&a, &b) : !reads_after(&b, &a)) {
                    continue;
                }
            }
            best = k;
        } else {
            int32_t d = forward ? a.y1 - f.y2 : f.y1 - a.y2;
            int32_t o = (a.x1 + a.x2) / 2 - (f.x1 + f.x2) / 2;

            o = o < 0 ? -o : o;
            if (d < 0) {
                continue;
            }
            if (best < 0 || d < best_d || (d == best_d && o < best_o)) {
                best = k;
                best_d = d;
                best_o = o;
            }
        }
    }
    return best >= 0 ? best : from;
}

static void on_key(lv_event_t *e)
{
    uint32_t key = lv_event_get_key(e);
    struct page *p = showing();

    if (home.pending != PENDING_NONE) {
        return;
    }
    switch (key) {
    case LV_KEY_LEFT:
    case LV_KEY_RIGHT:
    case LV_KEY_UP:
    case LV_KEY_DOWN:
        if (p->ncells == 0) {
            break;
        }
        if (!home.keys_shown || p->focus < 0 || p->focus >= p->ncells) {
            /* The first key shows where the focus is rather than moving it. */
            home.keys_shown = true;
            show_focus(p, p->focus >= 0 && p->focus < p->ncells ? p->focus : first_cell(p));
            break;
        }
        if (home.hub && p == &home.folder) {
            show_focus(p, hub_neighbour(&home.hub_lay, p->focus,
                                        key == LV_KEY_LEFT    ? HUB_DIR_LEFT
                                        : key == LV_KEY_RIGHT ? HUB_DIR_RIGHT
                                        : key == LV_KEY_UP    ? HUB_DIR_UP
                                                              : HUB_DIR_DOWN));
            break;
        }
        show_focus(p, neighbour(p, p->focus, key));
        break;
    case LV_KEY_ENTER:
    case ' ':
        if (p->focus >= 0 && p->focus < p->ncells) {
            home.keys_shown = true;
            activate(&p->cells[p->focus]);
        }
        break;
    case 'e':
    case 'E':
        /* The keys' long press: the picker for the focused favorite. */
        if (p == &home.root && p->focus >= 0 && p->focus < p->ncells && p->cells[p->focus].fav >= 0) {
            home.keys_shown = true;
            request_slot(PENDING_PICK, HOME_FOLDER_NONE, NULL, p->cells[p->focus].fav);
        }
        break;
    case LV_KEY_ESC:
    case LV_KEY_BACKSPACE:
        if (home.folder.root) {
            home.keys_shown = true;
            request(PENDING_CLOSE_FOLDER, HOME_FOLDER_NONE, NULL);
        }
        break;
    default:
        break;
    }
}

void home_keys_attach(void)
{
    lv_group_t *g = pos_input_group();

    if (!g || !home.container) {
        return;
    }
    /* Not re-added when it is in already: adding moves an object to the
     * group's end and takes the focus off it. */
    if (lv_obj_get_group(home.container) != g) {
        pos_input_add_obj(home.container);
    }
    pos_input_focus(home.container);
}

void home_keys_detach(void)
{
    if (home.container && lv_obj_get_group(home.container)) {
        lv_group_remove_obj(home.container);
    }
}

/* ---- folders ---------------------------------------------------------------- */

static void on_folder_back(lv_event_t *e)
{
    (void)e;
    request(PENDING_CLOSE_FOLDER, HOME_FOLDER_NONE, NULL);
}

static void ids_of(const char *ids[HOME_MAX_APPS])
{
    size_t k;

    for (k = 0; k < home.napps; k++) {
        ids[k] = home.apps[k]->id;
    }
}

int home_folder_size(const char *folder_id)
{
    const char *ids[HOME_MAX_APPS];
    uint8_t order[HOME_MAX_APPS];
    enum home_folder f = home_folder_find(folder_id);

    if (f == HOME_FOLDER_NONE) {
        return -1;
    }
    ids_of(ids);
    return home_folder_order(ids, (int)home.napps, f, order);
}

/* A wall's top row: the way back, the app header's slab (DS §7) on the
 * launcher's surface, the name beside it, and the line that says what the
 * wall holds. */
static void folder_header(const struct home_folder_layout *lay, const char *name, const char *meta)
{
    lv_obj_t *back = plain(home.folder.root);
    lv_obj_t *o;

    home.back = back;
    place(back, &lay->back);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(back, on_folder_back, LV_EVENT_CLICKED, NULL);
    o = lv_label_create(back);
    lv_label_set_text(o, LV_SYMBOL_LEFT);
    pos_style_add(o, POS_STYLE_LAUNCH_TEXT, 0);
    pos_style_add(o, POS_STYLE_SYMBOL, 0);
    lv_obj_center(o);
    /* The screen's top-left corner, as the app header's (DS §48); the page
     * starts at the top edge. */
    pocketui_back_corner(back, lay->back.x, lay->back.y, POS_STYLE_LAUNCH_BACK, POS_STYLE_LAUNCH_BACK_PRESSED);
    o = lv_label_create(home.folder.root);
    pos_style_add(o, home.landscape ? POS_STYLE_LAUNCH_TITLE_COMPACT : POS_STYLE_LAUNCH_TITLE, 0);
    lv_label_set_text(o, name);
    lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(o, lay->title.w);
    lv_obj_set_pos(o, lay->title.x,
                   lay->title.y + (lay->title.h - lv_font_get_line_height(lv_obj_get_style_text_font(o, 0))) / 2);
    if (lay->meta.w > 0 && meta && meta[0]) {
        caption_create(home.folder.root, &lay->meta, meta, LV_TEXT_ALIGN_RIGHT);
    }
}

static enum pos_env_hue hue_of(const char *id)
{
    const struct home_entry *en = home_entry_find(id);

    return en ? (enum pos_env_hue)en->hue : POS_HUE_APPS;
}

/* The second page - a folder's, or the favorite picker's - over the
 * launcher's: the way back, the name, the line `caption`, and a wall of
 * home.folder.cells[0..n-1], which the caller has filled in. Nothing may be
 * open (page_close first). False when it cannot be laid out. */
static bool page_build(const char *what, const char *name, const char *caption, int n)
{
    struct home_folder_layout_in in;
    static struct home_folder_layout lay;
    lv_obj_t *wall;
    int32_t top;
    int k;

    memset(&in, 0, sizeof(in));
    in.width = home.width;
    in.height = home.height;
    in.landscape = home.landscape;
    in.inset_bottom = home.inset_bottom;
    in.keepout = home.keepout;
    in.n = n;
    if (home_folder_layout_compute(&in, &lay) < 0) {
        LOG_ERROR("launcher: no layout for %s (%d app(s)) in %dx%d", what, n, (int)in.width, (int)in.height);
        return false;
    }
    home.folder.root = plain(home.container);
    lv_obj_set_size(home.folder.root, LV_PCT(100), LV_PCT(100));
    pos_style_add(home.folder.root, POS_STYLE_LAUNCH_ROOM, 0);
    /* Opaque and whole: a touch between two doors is the wall's. */
    lv_obj_add_flag(home.folder.root, LV_OBJ_FLAG_CLICKABLE);
    folder_header(&lay, name, caption);
    /* The doors' own window, from just over the first row to the foot: a
     * wall longer than the screen scrolls inside it, under the header. */
    top = lay.panel.y - HOME_GAP;
    wall = plain(home.folder.root);
    lv_obj_set_pos(wall, 0, top);
    lv_obj_set_size(wall, in.width, in.height - top);
    if (lay.content_h > in.height) {
        lv_obj_add_flag(wall, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(wall, LV_DIR_VER);
        /* What the layout leaves under the last row. */
        lv_obj_set_style_pad_bottom(wall, lay.content_h - (lay.panel.y + lay.panel.h), 0);
    }
    home.folder.scroller = wall;
    home.folder.ncells = n;
    for (k = 0; k < n; k++) {
        struct home_rect r = lay.cell[k];

        r.y -= top;
        cell_create(wall, &home.folder.cells[k], &r, NULL);
    }
    home.folder.focus = 0;
    lv_obj_add_flag(home.root.root, LV_OBJ_FLAG_HIDDEN);
    /* Placed now, not at the next refresh: whoever opened it - a key, a
     * tap, shell.folder, a restart - may ask where things are at once. This
     * never runs inside a layout pass (see "deferred navigation"). */
    lv_obj_update_layout(home.folder.root);
    if (home.keys_shown) {
        show_focus(&home.folder, 0);
    }
    LOG_INFO("launcher: %s open, %d door(s) in %d column(s)%s, art %u bytes held", what, n, lay.cols,
             lay.content_h > in.height ? ", scrolls" : "", (unsigned)art_bytes_held());
    return true;
}

/* Back to the launcher's page from whichever second page is up. */
static void page_close(void)
{
    if (!home.folder.root) {
        return;
    }
    lv_obj_delete(home.folder.root);
    home.folder.root = NULL;
    home.folder.scroller = NULL;
    home.back = NULL;
    cells_release(&home.folder);
    art_free(home.hub_lobby_art);
    home.hub_lobby_art = NULL;
    home.hub_lobby = NULL;
    home.hub = false;
    home.open = HOME_FOLDER_NONE;
    home.picking = -1;
    lv_obj_remove_flag(home.root.root, LV_OBJ_FLAG_HIDDEN);
    if (home.keys_shown && home.root.focus >= 0 && home.root.focus < home.root.ncells) {
        show_focus(&home.root, home.root.focus);
    }
}

/* The Games Hub over the launcher's page, in place of the Games folder's
 * page: the same second page to everything else here - its posters are
 * home.folder.cells, so a tap, the keys, the focus and home_cell_area work
 * on them as on a folder's cells, and page_close takes it down. order[0..n-1]
 * are the folder's installed apps. False, with nothing built and nothing
 * held, when the hub cannot stand for this folder here: the apps are not
 * exactly its nine games, the content area cannot hold the wall, or its art
 * is missing or damaged. The caller then builds the folder page. */
static bool hub_page_build(const uint8_t *order, int n)
{
    const struct pos_display_geometry *g = pocketui_display_geometry();
    const char *ids[HOME_MAX_APPS];
    lv_image_dsc_t *art[HUB_TILE_COUNT];
    struct hub_frame fr;
    struct hub_view view;
    int k;
    int t;

    for (k = 0; k < n; k++) {
        ids[k] = home.apps[order[k]]->id;
    }
    if (!hub_games_match(ids, n)) {
        LOG_INFO("launcher: the Games Hub has no wall for these %d game(s); the folder page instead", n);
        return false;
    }
    memset(&fr, 0, sizeof(fr));
    fr.landscape = home.landscape;
    fr.width = home.width;
    fr.height = home.height;
    fr.corner_top_left = g->corners.top_left;
    fr.corner_top_right = g->corners.top_right;
    fr.corner_bottom_left = g->corners.bottom_left;
    fr.corner_bottom_right = g->corners.bottom_right;
    fr.keepout.x = home.keepout.x;
    fr.keepout.y = home.keepout.y;
    fr.keepout.w = home.keepout.w;
    fr.keepout.h = home.keepout.h;
    if (hub_layout(&fr, &home.hub_lay) < 0) {
        LOG_INFO("launcher: the Games Hub does not fit %dx%d %s; the folder page instead", (int)fr.width,
                 (int)fr.height, fr.landscape ? "landscape" : "portrait");
        return false;
    }
    if (!hub_art_load(&home.hub_lay, art)) {
        LOG_WARN("launcher: the Games Hub's art is not all here; the folder page instead");
        return false;
    }
    hub_build(home.container, &home.hub_lay, art, &view);
    home.folder.root = view.root;
    home.folder.scroller = NULL; /* the hub's wall never scrolls */
    home.back = view.back;
    lv_obj_add_event_cb(view.back, on_folder_back, LV_EVENT_CLICKED, NULL);
    for (t = 0; t < HUB_GAMES; t++) {
        struct cell *c = &home.folder.cells[t];

        memset(c, 0, sizeof(*c));
        for (k = 0; k < n; k++) {
            if (strcmp(ids[k], hub_game(t)->id) == 0) {
                c->app = home.apps[order[k]];
            }
        }
        c->folder = HOME_FOLDER_NONE;
        c->fav = -1;
        c->hue = hue_of(c->app->id);
        c->obj = view.poster[t];
        c->icon = art[t]; /* the cell's from here on: cells_release frees it */
        lv_obj_add_event_cb(c->obj, on_cell_pressed, LV_EVENT_PRESSED, c);
        lv_obj_add_event_cb(c->obj, on_cell_clicked, LV_EVENT_CLICKED, c);
    }
    home.hub_lobby_art = art[HUB_TILE_LOBBY];
    home.hub_lobby = view.lobby;
    home.folder.ncells = HUB_GAMES;
    home.folder.focus = 0;
    home.hub = true;
    lv_obj_add_flag(home.root.root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(home.folder.root);
    if (home.keys_shown) {
        show_focus(&home.folder, 0);
    }
    LOG_INFO("launcher: folder games open as the Games Hub, %d poster(s), %s, art %u bytes held", HUB_GAMES,
             fr.landscape ? "landscape" : "portrait", (unsigned)art_bytes_held());
    return true;
}

bool home_folder_open(const char *id)
{
    const char *ids[HOME_MAX_APPS];
    uint8_t order[HOME_MAX_APPS];
    enum home_folder f = home_folder_find(id);
    const struct home_folder_def *def = home_folder_get(f);
    char caption[32];
    char what[48];
    int n;
    int k;
    int i;

    if (!def || !home.container) {
        return false;
    }
    if (home.open == f && home.folder.root) {
        return true;
    }
    ids_of(ids);
    n = home_folder_order(ids, (int)home.napps, f, order);
    if (n == 0) {
        LOG_WARN("launcher: folder %s has no app installed; not opened", def->id);
        return false;
    }
    home_folder_close();
    /* Coming back will be to the folder's cell. */
    for (k = 0; k < home.root.ncells; k++) {
        if (home.root.cells[k].folder == f) {
            home.root.focus = k;
        }
    }
    if (f == HOME_FOLDER_GAMES && hub_page_build(order, n)) {
        home.open = f;
        return true;
    }
    for (k = 0; k < n; k++) {
        struct cell *c = &home.folder.cells[k];

        memset(c, 0, sizeof(*c));
        c->app = home.apps[order[k]];
        c->folder = HOME_FOLDER_NONE;
        c->fav = -1;
        c->hue = hue_of(c->app->id);
    }
    /* The count line, in capitals as a group's caption is: "9 APPS". */
    lv_snprintf(caption, sizeof(caption), "%d ", n);
    for (k = (int)strlen(caption), i = 0; def->name[i] && k < (int)sizeof(caption) - 1; k++, i++) {
        caption[k] = (char)toupper((unsigned char)def->name[i]);
    }
    caption[k] = '\0';
    lv_snprintf(what, sizeof(what), "folder %s", def->id);
    if (!page_build(what, def->name, caption, n)) {
        cells_release(&home.folder);
        return false;
    }
    home.open = f;
    return true;
}

void home_folder_close(void)
{
    const struct home_folder_def *def = home_folder_get(home.open);
    int slot = home.picking;

    if (!home.folder.root) {
        return;
    }
    page_close();
    if (slot >= 0) {
        LOG_INFO("launcher: favorite %d picker closed, art %u bytes held", slot + 1, (unsigned)art_bytes_held());
    } else {
        LOG_INFO("launcher: folder %s closed, art %u bytes held", def ? def->id : "?", (unsigned)art_bytes_held());
    }
}

const char *home_folder_current(void)
{
    const struct home_folder_def *def = home.folder.root ? home_folder_get(home.open) : NULL;

    return def ? def->id : NULL;
}

bool home_hub_showing(void)
{
    return home.folder.root && home.hub;
}

bool home_hub_lobby_area(lv_area_t *out)
{
    if (!home_hub_showing() || !home.hub_lobby) {
        return false;
    }
    lv_obj_get_coords(home.hub_lobby, out);
    return true;
}

/* ---- favorites ---------------------------------------------------------------- */

static void stored_of(const char *stored[HOME_FAVORITES])
{
    int s;

    for (s = 0; s < HOME_FAVORITES; s++) {
        stored[s] = home.fav[s][0] ? home.fav[s] : NULL;
    }
}

/* The installed app a slot holds, or NULL. */
static const struct pocketos_app *fav_app(int slot)
{
    const char *ids[HOME_MAX_APPS];
    int i;

    if (slot < 0 || slot >= HOME_FAVORITES || !home.fav[slot][0]) {
        return NULL;
    }
    ids_of(ids);
    i = home_favorite_resolve(ids, (int)home.napps, home.fav[slot]);
    return i >= 0 ? home.apps[i] : NULL;
}

/* How many slots hold an installed app now. */
static int favorites_set(void)
{
    int s;
    int n = 0;

    for (s = 0; s < HOME_FAVORITES; s++) {
        n += fav_app(s) != NULL;
    }
    return n;
}

/* The slot's cell on the launcher's page, (re)built from what it holds. */
static void fav_cell_build(int slot)
{
    struct cell *c = &home.root.cells[slot];

    if (c->obj) {
        lv_obj_delete(c->obj);
    }
    art_free(c->icon);
    memset(c, 0, sizeof(*c));
    c->fav = slot;
    c->folder = HOME_FOLDER_NONE;
    c->app = fav_app(slot);
    c->hue = c->app ? hue_of(c->app->id) : POS_HUE_APPS;
    cell_create(home.root.root, c, &home.fav_rect[slot], NULL);
}

int home_favorite_set(int slot, const char *id)
{
    const char *ids[HOME_MAX_APPS];
    const char *stored[HOME_FAVORITES];
    bool clear = !id || !id[0];

    if (!home.container || slot < 0 || slot >= HOME_FAVORITES) {
        return -1;
    }
    if (!clear) {
        int r;

        ids_of(ids);
        stored_of(stored);
        r = home_favorite_check(ids, (int)home.napps, stored, slot, id);
        if (r < 0) {
            LOG_WARN("launcher: favorite %d not set to %s: %s", slot + 1, id,
                     r == -2 ? "another favorite holds it" : "no such app");
            return r;
        }
    }
    /* A picker that is open offers what the slots held before. */
    if (home.picking >= 0) {
        home_folder_close();
    }
    lv_snprintf(home.fav[slot], sizeof(home.fav[slot]), "%s", clear ? "" : id);
    if (home.actions.favorite_set && home.actions.favorite_set(slot, clear ? NULL : home.fav[slot]) < 0) {
        LOG_WARN("launcher: favorite %d set but not kept; it lasts until the shell stops", slot + 1);
    }
    fav_cell_build(slot);
    LOG_INFO("launcher: favorite %d %s%s", slot + 1, clear ? "cleared" : "is ", clear ? "" : home.fav[slot]);
    return 0;
}

const char *home_favorite_id(int slot)
{
    const struct pocketos_app *app = home.container ? fav_app(slot) : NULL;

    return app ? app->id : NULL;
}

const char *home_favorite_stored(int slot)
{
    return (home.container && slot >= 0 && slot < HOME_FAVORITES && home.fav[slot][0]) ? home.fav[slot] : NULL;
}

int home_favorite_picking(void)
{
    return home.folder.root ? home.picking : -1;
}

bool home_favorite_pick(int slot)
{
    const char *ids[HOME_MAX_APPS];
    const char *stored[HOME_FAVORITES];
    uint8_t order[HOME_MAX_APPS];
    const struct pocketos_app *current;
    char name[32];
    char what[40];
    int clear;
    int n;
    int k;
    int at = 0;

    if (!home.container || slot < 0 || slot >= HOME_FAVORITES) {
        return false;
    }
    if (home.picking == slot && home.folder.root) {
        return true;
    }
    ids_of(ids);
    stored_of(stored);
    n = home_favorite_candidates(ids, (int)home.napps, stored, slot, order);
    clear = home.fav[slot][0] ? 1 : 0;
    if (n + clear == 0) {
        LOG_WARN("launcher: favorite %d: no app to offer; picker not opened", slot + 1);
        return false;
    }
    if (n + clear > HOME_MAX_APPS) {
        n = HOME_MAX_APPS - clear;
    }
    home_folder_close();
    current = fav_app(slot);
    if (clear) {
        struct cell *c = &home.folder.cells[0];

        memset(c, 0, sizeof(*c));
        c->fav = -1;
        c->pick = true;
        c->hue = POS_HUE_APPS;
    }
    for (k = 0; k < n; k++) {
        struct cell *c = &home.folder.cells[clear + k];

        memset(c, 0, sizeof(*c));
        c->app = home.apps[order[k]];
        c->fav = -1;
        c->pick = true;
        c->hue = hue_of(c->app->id);
        if (c->app == current) {
            at = clear + k;
        }
    }
    /* Coming back will be to the slot. */
    home.root.focus = slot;
    lv_snprintf(name, sizeof(name), "Favorite %d", slot + 1);
    lv_snprintf(what, sizeof(what), "favorite %d picker", slot + 1);
    if (!page_build(what, name, "CHOOSE AN APP", clear + n)) {
        cells_release(&home.folder);
        return false;
    }
    home.picking = slot;
    /* The keys start on what the slot holds, so Enter changes nothing. */
    if (home.keys_shown) {
        show_focus(&home.folder, at);
    } else {
        home.folder.focus = at;
    }
    return true;
}

bool home_favorite_area(int slot, lv_area_t *out)
{
    if (!home.container || home.folder.root || slot < 0 || slot >= HOME_FAVORITES || slot >= home.root.ncells ||
        !home.root.cells[slot].obj) {
        return false;
    }
    lv_obj_get_coords(home.root.cells[slot].obj, out);
    return true;
}

/* ---- building ------------------------------------------------------------ */

lv_obj_t *home_create(lv_obj_t *parent, const struct pocketos_app *const *apps, size_t napps,
                      bool landscape, const lv_area_t *keepout, const struct home_actions *actions)
{
    const char *ids[HOME_MAX_APPS];
    struct home_item items[HOME_MAX_APPS];
    uint8_t count[HOME_GROUP_COUNT];
    struct home_layout_in in;
    static struct home_layout lay;
    const struct pos_display_geometry *g = pocketui_display_geometry();
    struct pocketui_layout_guard guard;
    struct pos_insets ins;
    int placed;
    int k;
    int grp;

    memset(&home.info, 0, sizeof(home.info));
    home.actions = *actions;
    if (napps > HOME_MAX_APPS) {
        napps = HOME_MAX_APPS;
    }
    home.apps = apps;
    home.napps = napps;
    home.landscape = landscape;
    home.open = HOME_FOLDER_NONE;
    home.picking = -1;
    home.pending = PENDING_NONE;
    home.keys_shown = false;
    home.root.focus = -1;
    home.folder.focus = -1;
    for (k = 0; k < (int)napps; k++) {
        ids[k] = apps[k]->id;
    }
    placed = home_root_order(ids, (int)napps, items, count);
    /* The favorites, as they were kept. Something that cannot be an app id
     * is dropped here (and stays in the file until the slot is set); an id
     * of an app this build does not have is kept, and shown empty. */
    for (k = 0; k < HOME_FAVORITES; k++) {
        const char *v = actions->favorite_get ? actions->favorite_get(k) : NULL;

        home.fav[k][0] = '\0';
        if (v && v[0] && !home_favorite_id_ok(v)) {
            LOG_WARN("launcher: favorite %d holds \"%.40s\", which is no app id; shown empty", k + 1, v);
        } else if (v && v[0]) {
            lv_snprintf(home.fav[k], sizeof(home.fav[k]), "%s", v);
            if (home_favorite_resolve(ids, (int)napps, v) < 0) {
                LOG_WARN("launcher: favorite %d holds %s, which is not installed; shown empty", k + 1, v);
            }
        }
    }

    memset(&in, 0, sizeof(in));
    /* The corner clearance of the content area, from the one platform rule
     * (pocketui.h); the launcher is built once, so the guard is only a way
     * to ask. */
    lv_obj_update_layout(parent);
    pocketui_layout_guard_reset(&guard);
    pocketui_layout_begin(&guard, parent, &ins);
    in.width = g->width;
    in.height = lv_obj_get_height(parent);
    in.landscape = landscape;
    in.inset_left = ins.left;
    in.inset_right = ins.right;
    in.inset_bottom = ins.bottom;
    in.inset_top = g->corners.top_left;
    in.doorway = pos_launch_scene() == POS_LAUNCH_HYBRID || pos_launch_scene() == POS_LAUNCH_DOORWAY;
    if (keepout) {
        in.keepout = rect_of(keepout);
    }
    home.keepout = in.keepout;
    home.inset_bottom = in.inset_bottom;
    home.width = in.width;
    home.height = in.height;
    /* The favorites' panel first, then the groups (home_layout_groups). */
    home_layout_groups(&in, count);
    if (home_layout_compute(&in, &lay) < 0) {
        LOG_ERROR("launcher: no layout for %d place(s) in %dx%d", HOME_FAVORITES + placed, (int)in.width,
                  (int)in.height);
        return NULL;
    }

    /* The shell's handle, the object the keys arrive on, and the parent of
     * both pages: showing and hiding it shows and hides whichever page is
     * up. */
    home.container = plain(parent);
    lv_obj_set_size(home.container, LV_PCT(100), LV_PCT(100));
    lv_obj_add_event_cb(home.container, on_key, LV_EVENT_KEY, NULL);
    home.root.root = plain(home.container);
    lv_obj_set_size(home.root.root, LV_PCT(100), LV_PCT(100));
    /* The page's ground, over the shell's photograph: the theme's, opaque -
     * or nothing, where the scene stands on the photograph (pos_styles.h).
     * Either way a touch between two doors is the page's. */
    pos_style_add(home.root.root, POS_STYLE_LAUNCH_BG, 0);
    lv_obj_add_flag(home.root.root, LV_OBJ_FLAG_CLICKABLE);
    if (lay.content_h > in.height) {
        lv_obj_add_flag(home.root.root, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(home.root.root, LV_DIR_VER);
    }
    home.root.scroller = home.root.root;
    header_create(&lay.header, &lay.date, lay.compact, lay.centred, lay.date_lines);
    if (lay.caption[0].w > 0) {
        caption_create(home.root.root, &lay.caption[0], "FAVORITES", LV_TEXT_ALIGN_LEFT);
    }
    for (grp = 0; grp < HOME_GROUP_COUNT; grp++) {
        if (count[grp]) {
            if (lay.caption[grp + 1].w > 0) {
                caption_create(home.root.root, &lay.caption[grp + 1], home_group_name((enum home_group)grp),
                               LV_TEXT_ALIGN_LEFT);
            }
            home.info.groups++;
        }
    }
    /* Cells 0 .. HOME_FAVORITES-1 are the favorites; the apps and folders
     * follow, as home_root_order placed them. */
    for (k = 0; k < HOME_FAVORITES; k++) {
        home.fav_rect[k] = lay.cell[k];
        home.root.cells[k].obj = NULL;
        home.root.cells[k].icon = NULL;
        fav_cell_build(k);
    }
    home.root.ncells = HOME_FAVORITES + placed;
    for (k = 0; k < placed; k++) {
        struct cell *c = &home.root.cells[HOME_FAVORITES + k];

        memset(c, 0, sizeof(*c));
        c->fav = -1;
        if (items[k].folder != HOME_FOLDER_NONE) {
            c->folder = (enum home_folder)items[k].folder;
            c->hue = (enum pos_env_hue)home_folder_get(c->folder)->hue;
            home.info.folders++;
        } else {
            c->app = apps[items[k].index];
            c->hue = hue_of(c->app->id);
        }
        cell_create(home.root.root, c, &lay.cell[HOME_FAVORITES + k], &home.info);
    }
    action_button(&lay.lock_button, &pos_glyph_lock, "Lock", actions->lock);
    action_button(&lay.controls_button, &pos_glyph_settings, "Controls", actions->controls);
    home.info.apps = (int)napps;
    home.info.cells = placed;
    home.info.favorites = HOME_FAVORITES;
    home.info.scrolls = lay.content_h > in.height;
    home.info.wrapped = false;
    home.info.cell_w = lay.cell_w;
    LOG_INFO("launcher: %d group(s), %d app(s), %s, %d px doors, tiles %d pictured + %d drawn%s; %d cell(s), "
             "%d of them folder(s); %d favorite(s), %d set",
             home.info.groups, (int)napps, landscape ? "landscape" : "portrait", (int)lay.cell_w,
             home.info.icons_art, home.info.icons_fallback,
             home.info.scrolls ? ", scrolls" : "", placed, home.info.folders, HOME_FAVORITES, favorites_set());
    return home.container;
}

void home_destroy(void)
{
    if (!home.container) {
        return;
    }
    if (home.pending != PENDING_NONE) {
        lv_async_call_cancel(run_pending, NULL);
        home.pending = PENDING_NONE;
    }
    lv_obj_delete(home.container);
    home.container = NULL;
    home.folder.root = NULL;
    home.folder.scroller = NULL;
    home.back = NULL;
    home.root.root = NULL;
    home.root.scroller = NULL;
    cells_release(&home.folder);
    art_free(home.hub_lobby_art);
    home.hub_lobby_art = NULL;
    home.hub_lobby = NULL;
    home.hub = false;
    cells_release(&home.root);
    memset(home.root.cells, 0, sizeof(home.root.cells));
    home.clock = NULL;
    home.date = NULL;
    home.open = HOME_FOLDER_NONE;
    home.picking = -1;
}

void home_info(struct home_info *out)
{
    *out = home.info;
    out->favorites_set = home.container ? favorites_set() : 0;
}

bool home_header_area(lv_area_t *time, lv_area_t *date)
{
    if (!home.clock || !home.date) {
        return false;
    }
    lv_obj_get_coords(home.clock, time);
    lv_obj_get_coords(home.date, date);
    return true;
}

bool home_cell_area(const char *app_id, lv_area_t *out)
{
    const struct page *p = showing();
    int k;

    /* An app's own cell, not a favorite's: that one is home_favorite_area's. */
    for (k = 0; app_id && k < p->ncells; k++) {
        if (p->cells[k].app && p->cells[k].fav < 0 && strcmp(p->cells[k].app->id, app_id) == 0) {
            lv_obj_get_coords(p->cells[k].obj, out);
            return true;
        }
    }
    return false;
}

bool home_folder_area(const char *folder_id, lv_area_t *out)
{
    enum home_folder f = home_folder_find(folder_id);
    int k;

    for (k = 0; f != HOME_FOLDER_NONE && !home.folder.root && k < home.root.ncells; k++) {
        if (home.root.cells[k].folder == f) {
            lv_obj_get_coords(home.root.cells[k].obj, out);
            return true;
        }
    }
    return false;
}

bool home_folder_back_area(lv_area_t *out)
{
    if (!home.folder.root || !home.back) {
        return false;
    }
    lv_obj_get_coords(home.back, out);
    return true;
}

const char *home_focus_id(bool *shown)
{
    const struct page *p = showing();

    if (shown) {
        *shown = home.keys_shown;
    }
    if (!home.container || p->focus < 0 || p->focus >= p->ncells) {
        return NULL;
    }
    return cell_name(&p->cells[p->focus]);
}
