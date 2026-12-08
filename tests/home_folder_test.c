/*
 * The DOORS launcher's folders (app groups, ui/shell/home.h) and favorites
 * in the running launcher: real LVGL, a real pointer and the real key
 * stream, the art read from the source tree. The shell is not linked; the
 * test builds the launcher itself, from registries of its own:
 *
 *   - today's twenty-six apps (DS §47): three empty favorites, Terminal,
 *     RIFT, Browser and Settings, then one Apps cell (DeskBuddy, MP3, Photo,
 *     Radio, Video, Vision, Wave, Zabbix), one Utilities cell (Clock,
 *     Calendar, Calculator, Notes, Files, Recorder and Camera) and one Games
 *     cell (the six games) - and no System; taps and keys open a folder,
 *     open an app from it, go back; the focus comes back to the folder's
 *     cell; the keys stop at the edges; Esc at home does nothing; detached,
 *     the keys reach nothing;
 *   - no game installed (no Games cell), one game (still a folder), a game
 *     not installed (not in it), no app of Apps (no Apps cell);
 *   - thirty-three games (thirty more rows through home_layout.c's test
 *     seam): the folder's page scrolls and the keys bring the focus into
 *     view;
 *   - landscape: the heroes at the left, the folders' and the favorites'
 *     rows at the right, the folders opened again as a rotation restart
 *     does;
 *   - the door tiles (tile.h, DS §69): every place is a 168 x 220 door or a
 *     258 x 220 hero and the whole of it is the touch target, the gap
 *     between two is nobody's; exactly the pictures on the screen are held;
 *     a picture that is missing, damaged or the wrong size is a drawn tile
 *     that still opens its app; a theme or a display-mode change redraws
 *     the wall in place, with no object made or lost and no art read;
 *   - favorites kept from before the apps moved into folders, and one
 *     holding System: each still opens its app directly;
 *   - favorites: a tap on an empty slot or a long press opens the picker,
 *     which offers every installed app once, and none another slot holds;
 *     choosing one sets the slot, which then opens that app; a long press
 *     changes or clears it; the long press's release opens nothing and
 *     chooses nothing, a scroll is not a long press; the keys (Enter on an
 *     empty slot, E on any) do the same; the choice is kept, survives a
 *     rebuild in either orientation, and an app that is not installed or an
 *     id that is none fails safe;
 *   - the Games Hub (hub.h, DS 60): with the hub's nine games installed
 *     Games opens as the poster wall in both orientations - a tap on a
 *     poster plays, the arrows cross the wall, Enter plays, the way back and
 *     Esc leave, the lobby takes no tap and no focus - and as the folder
 *     page above when a game is missing or the hub's art is; every other
 *     case here has six games and so is the folder page;
 *   - fifty open/back rounds, thirty picker rounds and twenty launcher
 *     rebuilds, some with a long press or the picker in flight: the objects
 *     on the screen and the art held come back to where they started.
 *
 * Built by ui/shell/CMakeLists.txt (host only), run by
 * tests/launcher_folder_shell_test.sh.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE /* mkdtemp, setenv */
#include "art.h"
#include "home.h"
#include "home_layout.h"
#include "pocketui.h"
#include "pos_input.h"
#include "pos_styles.h"
#include "pos_theme.h"
#include "tile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PANEL_W 568
#define PANEL_H 1232

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    }
}

/* ---- what the shell would provide ------------------------------------------ */

int pocketos_shell_reduced_motion(void)
{
    return 0;
}

static const struct pocketos_app *opened;
static int opens;
static int locks;
static int controls;

static void on_open(const struct pocketos_app *app)
{
    opened = app;
    opens++;
}

static void on_lock(void)
{
    locks++;
}

static void on_controls(void)
{
    controls++;
}

/* Where the shell keeps the favorites (settings.conf): here, three strings
 * that outlive a launcher rebuild, as the file outlives a shell restart. */
static char kept[HOME_FAVORITES][64];
static int saves;
static int save_fails; /* > 0: the next saves fail, as a full disk would */

static const char *fav_get(int slot)
{
    return (slot >= 0 && slot < HOME_FAVORITES) ? kept[slot] : NULL;
}

static int fav_set(int slot, const char *id)
{
    if (slot < 0 || slot >= HOME_FAVORITES) {
        return -1;
    }
    if (save_fails > 0) {
        save_fails--;
        return -1;
    }
    snprintf(kept[slot], sizeof(kept[slot]), "%s", id ? id : "");
    saves++;
    return 0;
}

static void forget_favorites(void)
{
    memset(kept, 0, sizeof(kept));
    saves = 0;
    save_fails = 0;
}

static const struct home_actions actions = { on_open, on_lock, on_controls, fav_get, fav_set };

/* ---- a display that draws nowhere, and one finger ---------------------- */

static uint8_t draw_buf[PANEL_H * 40 * 2];
static lv_indev_state_t finger_state = LV_INDEV_STATE_RELEASED;
static lv_point_t finger_point;
static lv_display_t *disp;
static lv_obj_t *content;

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)a;
    (void)px;
    lv_display_flush_ready(d);
}

static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->state = finger_state;
    data->point = finger_point;
}

static void pump(int ms)
{
    int t;

    for (t = 0; t < ms; t += 5) {
        lv_tick_inc(5);
        lv_timer_handler();
    }
}

static void finger_at(const lv_area_t *a)
{
    finger_point.x = a->x1 + lv_area_get_width(a) / 2;
    finger_point.y = a->y1 + lv_area_get_height(a) / 2;
}

static void lift(void)
{
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(60);
    finger_point.x = 0;
    finger_point.y = 0;
}

/* A finger held still on a for ms, then lifted: 60 ms is a tap, LVGL's long
 * press is 400. */
static void hold_area(const lv_area_t *a, int ms)
{
    finger_at(a);
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(ms);
    lift();
}

static void tap_area(const lv_area_t *a)
{
    hold_area(a, 60);
}

static void key(pos_key_t k)
{
    int t;

    pos_input_push_key(k);
    for (t = 0; t < 1000 && pos_input_queued() > 0; t += 5) {
        lv_tick_inc(5);
        lv_timer_handler();
    }
    pump(40);
}

static int objects(lv_obj_t *o)
{
    uint32_t i;
    int n = 1;

    for (i = 0; i < lv_obj_get_child_count(o); i++) {
        n += objects(lv_obj_get_child(o, (int32_t)i));
    }
    return n;
}

static const char *focus(void)
{
    const char *id = home_focus_id(NULL);

    return id ? id : "(none)";
}

static int focus_is(const char *id)
{
    return strcmp(focus(), id) == 0;
}

static int shown(void)
{
    bool s = false;

    home_focus_id(&s);
    return s;
}

static int on_page(const char *app_id)
{
    lv_area_t a;

    return home_cell_area(app_id, &a);
}

static int fav_is(int slot, const char *id)
{
    const char *got = home_favorite_id(slot);

    return id ? (got && strcmp(got, id) == 0) : got == NULL;
}

/* ---- the registries -------------------------------------------------------- */

#define MAX_APPS 64
static struct pocketos_app defs[MAX_APPS];
static const struct pocketos_app *registry[MAX_APPS];
static char extra_ids[30][8];

/* The shell's registry (ui/shell/shell.c apps[], Zabbix last). */
static const char *const today[] = { "radio", "system", "fleet", "radar", "timber", "notes",
                                     "clock", "calendar", "calculator", "settings", "wave", "rift",
                                     "files", "camera", "browser", "recorder", "vision", "video",
                                     "solitaire", "blackjack", "2048", "mp3", "deskbuddy", "terminal",
                                     "photo", "zabbix" };
#define NTODAY ((int)(sizeof(today) / sizeof(today[0])))
/* Today's registry less eight apps, for the cases that add thirty games of
 * their own and stay within HOME_MAX_APPS: eighteen apps, three of them games. */
#define EIGHTEEN "terminal photo video mp3 deskbuddy solitaire blackjack 2048"

/* The registry from ids, leaving out those in `skip` (a space-separated
 * list, NULL for none), with `extras` of the test's own games after them. */
static size_t make_registry(const char *skip, int extras)
{
    size_t n = 0;
    int k;

    for (k = 0; k < NTODAY; k++) {
        char pad[32];

        snprintf(pad, sizeof(pad), " %s ", today[k]);
        if (skip) {
            char list[128];

            snprintf(list, sizeof(list), " %s ", skip);
            if (strstr(list, pad)) {
                continue;
            }
        }
        memset(&defs[n], 0, sizeof(defs[n]));
        defs[n].id = today[k];
        defs[n].name = today[k];
        defs[n].icon = LV_SYMBOL_FILE;
        registry[n] = &defs[n];
        n++;
    }
    for (k = 0; k < extras && k < 30; k++) {
        snprintf(extra_ids[k], sizeof(extra_ids[k]), "g%02d", k + 1);
        memset(&defs[n], 0, sizeof(defs[n]));
        defs[n].id = extra_ids[k];
        defs[n].name = extra_ids[k];
        defs[n].icon = LV_SYMBOL_PLAY;
        registry[n] = &defs[n];
        n++;
    }
    return n;
}

/* ---- the launcher, built as the shell builds it ------------------------------ */

static void use_display(bool landscape)
{
    struct pos_display_geometry g;
    struct pos_panel panel;

    memset(&panel, 0, sizeof(panel));
    panel.width = PANEL_W;
    panel.height = PANEL_H;
    panel.corners.top_left = panel.corners.top_right = 30;
    panel.corners.bottom_left = panel.corners.bottom_right = 30;
    pos_display_geometry_init(&g, &panel, landscape ? POS_ROTATION_270 : POS_ROTATION_0);
    pocketui_set_display_geometry(&g);
    lv_display_set_resolution(disp, g.width, g.height);
    lv_obj_set_size(content, g.width, g.height);
    lv_obj_set_pos(content, 0, 0);
    pump(20);
}

static void build(size_t napps, bool landscape)
{
    /* The status cluster's box, as the shell hands it over (DS §36). */
    lv_area_t keepout;

    use_display(landscape);
    keepout.x1 = (landscape ? PANEL_H : PANEL_W) - (landscape ? 50 : 30) - 113;
    keepout.y1 = 14;
    keepout.x2 = keepout.x1 + 113 - 1;
    keepout.y2 = 14 + 44 - 1;
    opened = NULL;
    home_create(content, registry, napps, landscape, &keepout, &actions);
    home_keys_attach();
    pump(60);
}

static void teardown(void)
{
    home_destroy();
    pump(40);
}

static int tap_folder_id(const char *id)
{
    lv_area_t a;

    if (!home_folder_area(id, &a)) {
        return 0;
    }
    tap_area(&a);
    return 1;
}

static int tap_folder(void)
{
    return tap_folder_id("games");
}

static int tap_back(void)
{
    lv_area_t a;

    if (!home_folder_back_area(&a)) {
        return 0;
    }
    tap_area(&a);
    return 1;
}

/* A wall longer than the screen (the picker, a large folder): drag it up
 * with the finger, as a hand would, until id's door is whole on the screen. */
static int bring_up(const char *id)
{
    int32_t h = lv_display_get_vertical_resolution(disp);
    int32_t w = lv_display_get_horizontal_resolution(disp);
    lv_area_t a;
    int tries;
    int k;

    for (tries = 0; tries < 30; tries++) {
        if (!home_cell_area(id, &a)) {
            return 0;
        }
        if (a.y2 < h - 8) {
            return 1;
        }
        /* From the gap between two columns, so no door is pressed. */
        finger_point.x = w / 2 + (TILE_W + TILE_GAP) / 2;
        finger_point.y = h - 60;
        finger_state = LV_INDEV_STATE_PRESSED;
        pump(30);
        for (k = 0; k < 12; k++) {
            finger_point.y -= 20;
            pump(10);
        }
        pump(60); /* still: no throw when it lifts */
        lift();
        pump(200);
    }
    return 0;
}

static int tap_app(const char *id)
{
    lv_area_t a;

    if (!bring_up(id) || !home_cell_area(id, &a)) {
        return 0;
    }
    tap_area(&a);
    return 1;
}

static int hold_fav(int slot, int ms)
{
    lv_area_t a;

    if (!home_favorite_area(slot, &a)) {
        return 0;
    }
    hold_area(&a, ms);
    return 1;
}

static int tap_fav(int slot)
{
    return hold_fav(slot, 60);
}

/* ---- the cases ------------------------------------------------------------------ */

static void test_today(void)
{
    static const char *const apps_folder[] = { "deskbuddy", "mp3", "photo", "radio", "video", "vision", "wave",
                                               "zabbix" };
    static const char *const tools[] = { "clock", "calendar", "calculator", "notes", "files", "recorder", "camera" };
    static const char *const games[] = { "fleet", "radar", "timber", "solitaire", "blackjack", "2048" };
    struct home_info hi;
    lv_area_t a;
    lv_area_t f;
    lv_area_t t;
    int k;
    int ok;

    forget_favorites();
    build(make_registry(NULL, 0), false);
    home_info(&hi);
    check("today: twenty-six apps in seven cells, three of them folders, after three favorites",
          hi.apps == 26 && hi.cells == 7 && hi.folders == 3 && hi.icons_art == 7 && hi.icons_fallback == 0 &&
              hi.favorites == 3 && hi.favorites_set == 0);
    check("today: Terminal, RIFT, Browser and Settings are on the launcher's page",
          on_page("terminal") && on_page("rift") && on_page("browser") && on_page("settings"));
    {
        lv_area_t r;
        lv_area_t b;

        check("today: in that order, two to a row, at the top of the wall",
              home_cell_area("terminal", &t) && home_cell_area("rift", &r) && home_cell_area("browser", &b) &&
                  home_cell_area("settings", &a) && home_favorite_area(0, &f) && t.y1 == r.y1 && t.x2 < r.x1 &&
                  b.y1 == a.y1 && b.x2 < a.x1 && b.y1 > t.y2 && b.x1 == t.x1 && t.y1 < f.y1);
        check("today: each a hero, 258 x 220", lv_area_get_width(&t) == TILE_HERO_W && lv_area_get_height(&t) == TILE_H &&
                                                   lv_area_get_width(&a) == TILE_HERO_W);
        t = a; /* the heroes' last row */
    }
    check("today: the Apps, Utilities and Games doors, in that order, on the row under them",
          home_folder_area("apps", &f) && home_folder_area("games", &a) && f.y1 == a.y1 && f.x2 < a.x1 &&
              f.y1 > t.y2 && lv_area_get_width(&f) == TILE_W && lv_area_get_height(&f) == TILE_H &&
              home_folder_area("utilities", &t) && t.x1 > f.x2 && t.x2 < a.x1);
    ok = !on_page("system");
    for (k = 0; k < (int)(sizeof(apps_folder) / sizeof(apps_folder[0])); k++) {
        ok = ok && !on_page(apps_folder[k]);
    }
    for (k = 0; k < (int)(sizeof(tools) / sizeof(tools[0])); k++) {
        ok = ok && !on_page(tools[k]);
    }
    for (k = 0; k < (int)(sizeof(games) / sizeof(games[0])); k++) {
        ok = ok && !on_page(games[k]);
    }
    check("today: no other app has a cell on the launcher's page, System included", ok);
    check("today: Apps holds eight, Utilities seven, Games six",
          home_folder_size("apps") == 8 && home_folder_size("utilities") == 7 && home_folder_size("games") == 6 &&
              home_folder_size("nope") == -1);
    check("today: the launcher has the keys", pos_input_focused() != NULL);
    check("today: three empty favorites, the last row, under the folders",
          home_favorite_area(0, &f) && home_folder_area("apps", &a) && f.y1 > a.y2 && lv_area_get_width(&f) == TILE_W &&
              fav_is(0, NULL) && fav_is(1, NULL) && fav_is(2, NULL) && !home_favorite_stored(0));

    /* A finger. */
    check("a tap on Games", tap_folder());
    check("opens the folder", home_folder_current() && strcmp(home_folder_current(), "games") == 0);
    ok = 1;
    for (k = 0; k < (int)(sizeof(games) / sizeof(games[0])); k++) {
        ok = ok && on_page(games[k]);
    }
    check("whose page has the six games", ok);
    check("and nothing from the launcher's page", !on_page("rift") && !on_page("terminal"));
    check("and no favorite", !home_favorite_area(0, &a));
    check("and a way back", home_folder_back_area(&a) && lv_area_get_width(&a) >= 64);
    check("a tap on a game", tap_app("radar"));
    check("opens that game", opens == 1 && opened && strcmp(opened->id, "radar") == 0);
    check("and leaves the folder open, to come back to", home_folder_current() != NULL);
    check("a tap on the way back", tap_back());
    check("goes back to the launcher's page", home_folder_current() == NULL && on_page("rift") && !on_page("fleet"));
    check("with the focus on the Games cell, unmarked after a finger", focus_is("games") && !shown());
    check("a tap on Utilities", tap_folder_id("utilities"));
    ok = home_folder_current() && strcmp(home_folder_current(), "utilities") == 0 && !on_page("fleet") &&
         !on_page("zabbix");
    for (k = 0; k < (int)(sizeof(tools) / sizeof(tools[0])); k++) {
        ok = ok && on_page(tools[k]);
    }
    check("opens it, with the seven tools in it", ok);
    check("a tool opens from it", tap_app("calculator") && opens == 2 && strcmp(opened->id, "calculator") == 0);
    tap_back();
    check("and back, the focus on Utilities", home_folder_current() == NULL && focus_is("utilities"));
    check("a tap on Apps", tap_folder_id("apps"));
    ok = home_folder_current() && strcmp(home_folder_current(), "apps") == 0 && !on_page("clock") &&
         !on_page("system") && !on_page("fleet");
    for (k = 0; k < (int)(sizeof(apps_folder) / sizeof(apps_folder[0])); k++) {
        ok = ok && on_page(apps_folder[k]);
    }
    check("opens it, with its eight apps and nothing else", ok);
    {
        lv_area_t first;
        lv_area_t last;

        home_cell_area("deskbuddy", &first);
        home_cell_area("zabbix", &last);
        check("in their order: DeskBuddy first, Zabbix last, three to a row in three rows",
              first.y1 < last.y1 && home_cell_area("photo", &a) && a.y1 == first.y1 && a.x1 > first.x1 &&
                  home_cell_area("radio", &a) && a.y1 > first.y1 && a.x1 == first.x1 && a.y1 < last.y1 &&
                  home_cell_area("wave", &a) && a.y1 == last.y1 && a.x1 == first.x1 &&
                  lv_area_get_width(&first) == TILE_W && lv_area_get_height(&first) == TILE_H);
    }
    check("an app opens from it", tap_app("photo") && opens == 3 && strcmp(opened->id, "photo") == 0);
    tap_back();
    check("and back, the focus on Apps", home_folder_current() == NULL && focus_is("apps"));

    /* Keys. */
    key(LV_KEY_RIGHT);
    check("the first key shows the focus where it is", focus_is("apps") && shown());
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    check("Right, Right: Utilities, then Games", focus_is("games"));
    key(LV_KEY_RIGHT);
    check("Right at the row's end runs on to the row under it: the first favorite", focus_is("favorite-1"));
    key(LV_KEY_DOWN);
    check("Down at the last row stays", focus_is("favorite-1"));
    key(LV_KEY_LEFT);
    check("Left at a row's start runs back to the row above: Games", focus_is("games"));
    key(LV_KEY_ENTER);
    check("Enter on Games opens it", home_folder_current() != NULL);
    check("with the focus on its first game", focus_is("fleet") && shown());
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    check("Right, Right: Timber", focus_is("timber"));
    for (k = 0; k < 4; k++) {
        key(LV_KEY_RIGHT);
    }
    check("Right walks the games in order and stops at the last, 2048", focus_is("2048"));
    key(LV_KEY_UP);
    check("Up: the door above it - Timber", focus_is("timber"));
    key(LV_KEY_LEFT);
    key(LV_KEY_ENTER);
    check("Enter opens the focused game", opens == 4 && opened && strcmp(opened->id, "radar") == 0);
    key(LV_KEY_ESC);
    check("Esc goes back, the focus on Games", home_folder_current() == NULL && focus_is("games") && shown());
    key(LV_KEY_ENTER);
    key(LV_KEY_BACKSPACE);
    check("and so does Backspace", home_folder_current() == NULL && focus_is("games"));
    key(LV_KEY_UP);
    check("Up from Games: the hero over it - Settings", focus_is("settings"));
    key(LV_KEY_DOWN);
    check("Down: Games again, the door most under it", focus_is("games"));
    key(LV_KEY_LEFT);
    key(LV_KEY_LEFT);
    key(LV_KEY_UP);
    check("Up from Apps: Browser; a hero spans two doors", focus_is("browser"));
    key(LV_KEY_DOWN);
    check("Down from Browser: Apps, under its left edge", focus_is("apps"));
    key(LV_KEY_RIGHT);
    key(LV_KEY_UP);
    check("Up from Utilities, between two heroes: the nearer edge - Settings", focus_is("settings"));
    for (k = 0; k < 12; k++) {
        key(LV_KEY_UP);
    }
    check("Up and Up stop at the top row", focus_is("rift"));
    key(LV_KEY_LEFT);
    key(LV_KEY_LEFT);
    key(LV_KEY_LEFT);
    check("Left at the first cell stays", focus_is("terminal"));
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    check("Right: RIFT, then on to Browser on the next row", focus_is("browser"));
    for (k = 0; k < 6; k++) {
        key(LV_KEY_DOWN);
    }
    check("Down, Down: Apps, then the favorite under it, and there it stops", focus_is("favorite-1"));
    key(LV_KEY_ESC);
    check("Esc at the launcher's page does nothing", home_folder_current() == NULL && focus_is("favorite-1") &&
                                                         opens == 4);
    key(LV_KEY_UP);
    key(LV_KEY_UP);
    key(LV_KEY_UP);
    key(LV_KEY_ENTER);
    check("Enter on an app opens it", opens == 5 && opened && strcmp(opened->id, "terminal") == 0);
    check("nothing asked for Lock or Controls", locks == 0 && controls == 0);
    check("and nothing touched the favorites", saves == 0 && home_favorite_picking() < 0);

    /* Opened from outside - shell.folder, a rotation restart - with the keys
     * somewhere else: the way back still lands on the folder's cell. */
    check("the keys are on Terminal", focus_is("terminal"));
    home_folder_open("games");
    key(LV_KEY_ESC);
    check("opened from outside, Esc comes back to the Games cell", home_folder_current() == NULL && focus_is("games"));
    home_folder_open("games");
    check("one folder open at most: opening Utilities closes Games",
          home_folder_open("utilities") && strcmp(home_folder_current(), "utilities") == 0 && on_page("notes") &&
              !on_page("fleet"));
    check("and opening Apps closes Utilities",
          home_folder_open("apps") && strcmp(home_folder_current(), "apps") == 0 && on_page("vision") &&
              !on_page("notes"));
    key(LV_KEY_ESC);
    check("and Esc comes back to the Apps cell", home_folder_current() == NULL && focus_is("apps"));
    key(LV_KEY_RIGHT);

    /* Detached: an app is open over the launcher. */
    home_keys_detach();
    key(LV_KEY_RIGHT);
    key(LV_KEY_ENTER);
    check("detached, the keys reach nothing", opens == 5 && focus_is("utilities"));
    home_keys_attach();
    home_keys_attach();
    key(LV_KEY_RIGHT);
    check("attached (twice is once), they do again", focus_is("games"));
    teardown();
}

static void test_rounds(void)
{
    int before_objects;
    size_t before_art;
    int k;

    forget_favorites();
    build(make_registry(NULL, 0), false);
    before_objects = objects(lv_screen_active());
    before_art = art_bytes_held();
    for (k = 0; k < 50; k++) {
        if (k % 2) {
            tap_folder_id(k % 4 == 1 ? "games" : "utilities");
            tap_back();
        } else {
            key(LV_KEY_DOWN); /* show or move; then back to the folder by its id */
            home_folder_open(k % 4 ? "utilities" : "games");
            pump(20);
            key(LV_KEY_ESC);
        }
    }
    check("fifty open/back rounds end on the launcher's page", home_folder_current() == NULL);
    check("with exactly the objects it started with", objects(lv_screen_active()) == before_objects);
    check("and exactly the art", art_bytes_held() == before_art);
    home_folder_open("games");
    check("opening holds the folder's six pictures, and only those",
          art_bytes_held() == before_art + 6 * (size_t)(TILE_W * TILE_H * 2));
    home_folder_open("games");
    check("opening the open folder again changes nothing", home_folder_current() != NULL);
    home_folder_close();
    home_folder_close();
    check("closing twice is closing once", home_folder_current() == NULL && art_bytes_held() == before_art);
    check("an unknown folder is not opened", !home_folder_open("tools") && !home_folder_open(NULL) &&
                                               home_folder_current() == NULL);
    teardown();
    check("after the rebuild rounds nothing is held", art_bytes_held() == 0);
}

static void test_sets(void)
{
    struct home_info hi;
    lv_area_t a;

    forget_favorites();
    build(make_registry("fleet radar timber solitaire blackjack 2048", 0), false);
    home_info(&hi);
    check("no game installed: no Games cell", !home_folder_area("games", &a) && hi.folders == 2 && hi.cells == 6);
    check("and the folder does not open", !home_folder_open("games") && home_folder_current() == NULL);
    teardown();

    build(make_registry("deskbuddy mp3 photo radio video vision wave zabbix", 0), false);
    home_info(&hi);
    check("no app of Apps installed: no Apps cell, Utilities and Games still there",
          !home_folder_area("apps", &a) && home_folder_area("utilities", &a) && home_folder_area("games", &a) &&
              hi.folders == 2 && hi.cells == 6 && !home_folder_open("apps"));
    teardown();

    build(make_registry("zabbix", 0), false);
    tap_folder_id("apps");
    check("a shell without Zabbix: Apps holds the other seven", home_folder_current() &&
                                                                    home_folder_size("apps") == 7 &&
                                                                    !on_page("zabbix") && on_page("wave"));
    teardown();

    build(make_registry("fleet radar solitaire blackjack 2048", 0), false);
    check("one game: still behind the Games cell", home_folder_area("games", &a) && !on_page("timber"));
    tap_folder();
    check("which holds it alone", home_folder_current() && on_page("timber") && home_folder_size("games") == 1);
    key(LV_KEY_ENTER);
    check("and Enter opens it", opened && strcmp(opened->id, "timber") == 0);
    teardown();

    build(make_registry("radar", 0), false);
    tap_folder();
    check("a game not installed is not in the folder", on_page("fleet") && on_page("timber") && !on_page("radar") &&
                                                           home_folder_size("games") == 5);
    teardown();

    build(make_registry("clock calendar calculator notes files recorder camera", 0), false);
    home_info(&hi);
    check("no tool installed: no Utilities cell, Apps and Games still there",
          !home_folder_area("utilities", &a) && home_folder_area("games", &a) && home_folder_area("apps", &a) &&
              hi.folders == 2 && !home_folder_open("utilities"));
    teardown();

    build(make_registry("camera notes", 0), false);
    tap_folder_id("utilities");
    check("a tool not installed is not in Utilities", home_folder_current() && home_folder_size("utilities") == 5 &&
                                                          !on_page("camera") && !on_page("notes") && on_page("clock"));
    teardown();
}

static void test_many(void)
{
    lv_area_t first;
    lv_area_t a;
    int32_t top;
    int k;

    forget_favorites();
    build(make_registry(EIGHTEEN, 30), false);
    check("thirty-three games: one Games cell still", home_folder_area("games", &a) && !on_page("g01"));
    check("which holds them all", home_folder_size("games") == 33);
    tap_folder();
    check("the folder opens", home_folder_current() != NULL && on_page("g30"));
    home_cell_area("g30", &a);
    check("the last row starts below the screen", a.y2 > PANEL_H);
    home_cell_area("fleet", &first);
    top = first.y1;
    key(LV_KEY_DOWN);
    for (k = 0; k < 12; k++) {
        key(LV_KEY_DOWN);
    }
    check("Down, Down: the last row", focus_is("g30") || focus_is("g29") || focus_is("g28") || focus_is("g27"));
    home_cell_area(focus(), &a);
    home_cell_area("fleet", &first);
    check("brought into view: the page scrolled and the focused cell is on the screen",
          a.y1 >= 0 && a.y2 <= PANEL_H && first.y1 < top);
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    check("Right stops at the last game", focus_is("g30"));
    for (k = 0; k < 12; k++) {
        key(LV_KEY_UP);
    }
    home_cell_area("fleet", &first);
    check("Up, Up: back at the top, in view", first.y1 == top);
    key(LV_KEY_ESC);
    check("Esc: the launcher's page, on Games", home_folder_current() == NULL && focus_is("games"));

    /* Forty-eight apps: the picker offers them all, and scrolls. */
    tap_fav(0);
    check("the picker for forty-eight apps opens", home_favorite_picking() == 0 && on_page("g30") && on_page("rift") &&
                                                       !on_page("system"));
    home_cell_area("g30", &a);
    check("and runs past the screen", a.y2 > PANEL_H);
    tap_back();
    teardown();
}

static void test_landscape(void)
{
    lv_area_t a;
    lv_area_t b;
    lv_area_t c;

    forget_favorites();
    build(make_registry(NULL, 0), true);
    check("landscape: the Games cell", home_folder_area("games", &a));
    {
        /* DS §69.2: the four heroes two across at the left; beside them the
         * folders' row over the favorites' row; nothing scrolls. */
        struct home_info hi;
        lv_area_t f;
        lv_area_t t;
        lv_area_t r;
        lv_area_t b;
        lv_area_t s;
        lv_area_t p;

        home_info(&hi);
        home_favorite_area(0, &f);
        home_cell_area("terminal", &t);
        home_cell_area("rift", &r);
        home_cell_area("browser", &b);
        home_cell_area("settings", &s);
        home_folder_area("apps", &p);
        check("landscape: the heroes two across at the left, the folders' row beside them, the favorites' under it",
              t.y1 == r.y1 && t.x2 < r.x1 && b.y1 == s.y1 && b.y1 > t.y2 && b.x1 == t.x1 && p.y1 == t.y1 &&
                  p.x1 > r.x2 && a.y1 == p.y1 && a.x1 > p.x2 && f.y1 == b.y1 && f.x1 == p.x1 && a.x2 < PANEL_H &&
                  s.y2 < PANEL_W && !hi.wrapped && !hi.scrolls);
        check("landscape: the same tiles as portrait - 258 x 220 heroes, 168 x 220 doors",
              lv_area_get_width(&t) == TILE_HERO_W && lv_area_get_height(&t) == TILE_H &&
                  lv_area_get_width(&p) == TILE_W && lv_area_get_height(&f) == TILE_H);
        key(LV_KEY_DOWN);
        check("landscape: the first key shows the focus on Terminal, where the wall is read from", focus_is("terminal"));
        key(LV_KEY_RIGHT);
        key(LV_KEY_RIGHT);
        check("landscape: Right crosses from the heroes to the folders - RIFT, Apps", focus_is("apps"));
        key(LV_KEY_DOWN);
        check("landscape: Down from Apps is the first favorite", focus_is("favorite-1"));
        key(LV_KEY_LEFT);
        check("landscape: Left from it is Settings, the hero beside it", focus_is("settings"));
        home_folder_area("games", &a);
    }
    /* What a rotation restart does: the shell comes back and opens the
     * folder that was open (shell.c, DOORS_LAUNCHER_FOLDER). */
    check("landscape: the folder opens again by its id", home_folder_open("games"));
    /* Measured at once, before any refresh: opening places the page. */
    home_cell_area("fleet", &a);
    home_cell_area("radar", &b);
    home_cell_area("timber", &c);
    check("landscape: the first three games on one row, left to right, placed at once",
          a.y1 == b.y1 && b.y1 == c.y1 && a.y1 > 60 && a.x2 < b.x1 && b.x2 < c.x1 && lv_area_get_width(&a) >= 64);
    check("landscape: inside the screen", a.x1 >= 0 && c.x2 < PANEL_H && c.y2 < PANEL_W);
    check("landscape: the way back, at the top left, clear of the corner",
          home_folder_back_area(&a) && a.x1 >= 30 && a.y1 >= 0 && a.y2 < 80 && lv_area_get_width(&a) == HOME_BACK_W);
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    check("landscape: the keys walk the row - Radar, Timber, Solitaire", focus_is("solitaire"));
    tap_back();
    check("landscape: back on the launcher's page", home_folder_current() == NULL && home_folder_area("games", &a));
    check("landscape: Utilities opens, its seven tools four and three, on one screen",
          home_folder_open("utilities") && home_cell_area("clock", &a) && home_cell_area("notes", &b) &&
              home_cell_area("files", &c) && a.y1 == b.y1 && a.x2 < b.x1 && c.y1 > a.y2 && c.x1 == a.x1 &&
              home_cell_area("camera", &b) && b.y1 == c.y1 && b.y2 < PANEL_W);
    check("landscape: Apps opens, its eight apps four and four",
          home_folder_open("apps") && home_cell_area("deskbuddy", &a) && home_cell_area("radio", &b) &&
              home_cell_area("video", &c) && a.y1 == b.y1 && a.x2 < b.x1 && c.y1 > a.y2 && c.x1 == a.x1 &&
              home_cell_area("zabbix", &b) && b.y1 == c.y1 && b.x2 < PANEL_H && b.y2 < PANEL_W);
    check("landscape: and Games, its six", home_folder_open("games") && home_cell_area("fleet", &a) &&
                                               home_cell_area("2048", &b) && a.y1 == b.y1 && b.x2 < PANEL_H);
    home_folder_close();
    teardown();
}

/* ---- favorites ------------------------------------------------------------------- */

/* Favorites kept before DS §47 hold app ids, not places: one holding an app
 * that has since moved into a folder, and one holding System, which has no
 * cell any more, still show their app and open it directly - not its folder,
 * not Settings - in both orientations. */
static void test_favorites_moved(void)
{
    struct home_info hi;
    int o;

    for (o = 0; o < 2; o++) {
        char what[120];

        forget_favorites();
        snprintf(kept[0], sizeof(kept[0]), "%s", "photo");
        snprintf(kept[1], sizeof(kept[1]), "%s", "system");
        snprintf(kept[2], sizeof(kept[2]), "%s", "2048");
        build(make_registry(NULL, 0), o == 1);
        home_info(&hi);
        snprintf(what, sizeof(what), "%s: Photo, System and 2048 kept as favorites are all shown set",
                 o ? "landscape" : "portrait");
        check(what, fav_is(0, "photo") && fav_is(1, "system") && fav_is(2, "2048") && hi.favorites_set == 3);
        snprintf(what, sizeof(what), "%s: none of them has a cell of its own on the launcher's page",
                 o ? "landscape" : "portrait");
        check(what, !on_page("photo") && !on_page("system") && !on_page("2048"));
        opens = 0;
        snprintf(what, sizeof(what), "%s: a tap on each opens that app directly, no folder in between",
                 o ? "landscape" : "portrait");
        check(what, tap_fav(0) && opens == 1 && strcmp(opened->id, "photo") == 0 && tap_fav(1) && opens == 2 &&
                        strcmp(opened->id, "system") == 0 && tap_fav(2) && opens == 3 &&
                        strcmp(opened->id, "2048") == 0 && home_folder_current() == NULL);
        snprintf(what, sizeof(what), "%s: and nothing was written back", o ? "landscape" : "portrait");
        check(what, saves == 0 && strcmp(kept[1], "system") == 0);
        teardown();
    }

    /* The picker of a slot holding System: it offers the apps, never System,
     * and leaving it keeps System. */
    build(make_registry(NULL, 0), false);
    check("the picker for the slot holding System opens", hold_fav(1, 600) && home_favorite_picking() == 1);
    check("it offers the apps of every folder, not System, nor what the other slots hold",
          on_page("vision") && on_page("clock") && on_page("solitaire") && on_page("terminal") &&
              !on_page("system") && !on_page("photo") && !on_page("2048"));
    key(LV_KEY_ESC);
    check("Esc keeps System in the slot", home_favorite_picking() < 0 && fav_is(1, "system") && saves == 0);
    check("the folders' ids are no app", home_favorite_set(0, "apps") == -1 && home_favorite_set(0, "games") == -1);
    check("an app in a folder may be made a favorite", home_favorite_set(0, "vision") == 0 && fav_is(0, "vision") &&
                                                           strcmp(kept[0], "vision") == 0);
    teardown();
    forget_favorites();
}

static void test_favorites(void)
{
    struct home_info hi;
    lv_area_t a;
    lv_area_t b;
    int opens_before;
    int k;

    forget_favorites();
    build(make_registry(NULL, 0), false);
    opens = 0;

    /* Empty: a tap opens the picker. */
    check("three empty slots, each at least the touch minimum",
          home_favorite_area(0, &a) && lv_area_get_width(&a) >= 64 && lv_area_get_height(&a) >= 64 &&
              home_favorite_area(2, &b) && a.y1 == b.y1 && a.x2 < b.x1 && fav_is(0, NULL) && fav_is(1, NULL) &&
              fav_is(2, NULL));
    check("a tap on an empty slot", tap_fav(0));
    check("opens its picker, not a folder, not an app",
          home_favorite_picking() == 0 && home_folder_current() == NULL && opens == 0);
    check("which offers every app installed, those in folders too",
          on_page("rift") && on_page("calculator") && on_page("fleet") && on_page("zabbix") && on_page("camera"));
    check("with the keys starting on the first, and no Clear for an empty slot", !focus_is("clear"));
    check("and a way back", home_folder_back_area(&a));
    tap_back();
    check("back: the slot as it was, the picker gone", home_favorite_picking() < 0 && fav_is(0, NULL) && saves == 0);

    /* Assign. */
    tap_fav(0);
    check("a tap on RIFT in the picker", tap_app("rift"));
    check("gives the slot RIFT and closes the picker, opening nothing",
          fav_is(0, "rift") && home_favorite_picking() < 0 && opens == 0 && on_page("terminal"));
    check("and keeps it", saves == 1 && strcmp(kept[0], "rift") == 0);
    check("RIFT keeps its own cell too: the hero at the top, the favorite a door in the last row",
          on_page("rift") && home_favorite_area(0, &a) && home_cell_area("rift", &b) && a.y1 > b.y2 &&
              lv_area_get_width(&a) == TILE_W && lv_area_get_width(&b) == TILE_HERO_W);
    home_info(&hi);
    check("shell.info's count: one set", hi.favorites_set == 1 && hi.icons_art == 7);
    check("a tap on the slot opens RIFT", tap_fav(0) && opens == 1 && opened && strcmp(opened->id, "rift") == 0);

    /* Long press: change. */
    opens_before = opens;
    check("a long press on the slot", hold_fav(0, 600));
    check("opens its picker, and its release opens nothing",
          home_favorite_picking() == 0 && opens == opens_before && fav_is(0, "rift"));
    check("with a Clear, and the keys on what the slot holds", on_page("rift") && home_folder_back_area(&a));
    tap_app("calculator");
    check("choosing Calculator changes the slot", fav_is(0, "calculator") && strcmp(kept[0], "calculator") == 0);
    check("and the keys' place is back on the slot", focus_is("favorite-1"));

    /* The long press's finger stays down well after the picker has opened
     * under it, then lifts where a picker cell now is: nothing is chosen. */
    opens_before = opens;
    home_favorite_area(0, &a);
    finger_at(&a);
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(1500);
    check("held on: the picker is up", home_favorite_picking() == 0);
    lift();
    check("lifted: still up, nothing chosen, nothing opened",
          home_favorite_picking() == 0 && fav_is(0, "calculator") && opens == opens_before);
    tap_back();

    /* Duplicates. */
    hold_fav(1, 600);
    check("slot 2's picker leaves out Calculator, which slot 1 holds",
          home_favorite_picking() == 1 && !on_page("calculator") && on_page("rift") && on_page("clock"));
    tap_app("clock");
    check("slot 2 is Clock", fav_is(1, "clock") && strcmp(kept[1], "clock") == 0);
    check("an app is a favorite once: Clock for slot 3 is refused",
          home_favorite_set(2, "clock") == -2 && fav_is(2, NULL) && kept[2][0] == '\0');
    check("and an app that is not installed, or a slot that is not there",
          home_favorite_set(2, "ghost") == -1 && home_favorite_set(3, "rift") == -1 &&
              home_favorite_set(-1, "rift") == -1 && fav_is(2, NULL));
    check("giving a slot what it holds is fine", home_favorite_set(1, "clock") == 0 && fav_is(1, "clock"));

    /* Clear, by the keys. */
    key(LV_KEY_LEFT);
    key(LV_KEY_LEFT);
    check("the keys on the first slot", focus_is("favorite-1") && shown());
    key('e');
    check("E opens its picker, the keys on Calculator, what it holds",
          home_favorite_picking() == 0 && focus_is("calculator"));
    for (k = 0; k < 30; k++) {
        key(LV_KEY_LEFT);
    }
    check("Left, Left: the Clear cell first", focus_is("clear"));
    saves = 0;
    key(LV_KEY_ENTER);
    check("Enter on Clear empties the slot and keeps that",
          fav_is(0, NULL) && home_favorite_picking() < 0 && saves == 1 && kept[0][0] == '\0' &&
              !home_favorite_stored(0));
    check("back on the slot", focus_is("favorite-1"));
    key(LV_KEY_ENTER);
    check("Enter on an empty slot opens its picker", home_favorite_picking() == 0);
    key(LV_KEY_ESC);
    check("Esc leaves it as it was", home_favorite_picking() < 0 && fav_is(0, NULL) && focus_is("favorite-1"));
    key(LV_KEY_RIGHT);
    opens_before = opens;
    key(LV_KEY_ENTER);
    check("Enter on a set slot opens its app", opens == opens_before + 1 && strcmp(opened->id, "clock") == 0);
    key('E');
    check("E on a set slot opens its picker", home_favorite_picking() == 1 && focus_is("clock"));
    key(LV_KEY_BACKSPACE);
    check("Backspace leaves it", home_favorite_picking() < 0 && fav_is(1, "clock"));
    key(LV_KEY_UP);
    key('e');
    check("E on a folder's cell does nothing", focus_is("utilities") && home_favorite_picking() < 0);
    key(LV_KEY_UP);
    key('e');
    check("nor on an app's", focus_is("settings") && home_favorite_picking() < 0);
    home_folder_open("games");
    key('e');
    check("nor in a folder", home_favorite_picking() < 0 && home_folder_current() != NULL);
    home_folder_close();

    /* A scroll is not a long press: the finger starts on a slot and moves
     * the page before 400 ms, then stays down. Today's page fits the screen
     * (DS §47) and has nothing to scroll, so the launcher is built again in
     * a content area too short for it - as a page with more places would
     * be - where the drag does scroll it. */
    teardown();
    use_display(false);
    lv_obj_set_height(content, 1100); /* the favorites' row still on it, the buttons under the edge */
    home_create(content, registry, make_registry(NULL, 0), false, NULL, &actions);
    home_keys_attach();
    pump(60);
    home_favorite_area(1, &a);
    finger_at(&a);
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(40);
    for (k = 0; k < 10; k++) {
        finger_point.y -= 20;
        pump(10);
    }
    pump(700);
    lift();
    check("a scroll that starts on a slot opens no picker and nothing else",
          home_favorite_picking() < 0 && fav_is(1, "clock") && opens == opens_before + 1);
    teardown();

    /* Kept: a rebuild (a shell restart) in either orientation has them. */
    build(make_registry(NULL, 0), true);
    check("rebuilt in landscape, the favorites are as they were", fav_is(0, NULL) && fav_is(1, "clock") &&
                                                                  fav_is(2, NULL));
    home_favorite_area(0, &a);
    home_favorite_area(2, &b);
    {
        lv_area_t r;
        lv_area_t s;

        home_cell_area("rift", &r);
        home_cell_area("settings", &s);
        check("landscape: the three slots are the row beside the second row of heroes, left to right",
              a.y1 == b.y1 && a.x2 < b.x1 && a.x1 > s.x2 && s.y1 == a.y1 && r.y2 < a.y1 && s.x1 == r.x1 &&
                  lv_area_get_width(&a) == TILE_W && b.x2 < PANEL_H && b.y2 < PANEL_W);
    }
    check("landscape: a long press opens the picker, whose release chooses nothing",
          hold_fav(2, 600) && home_favorite_picking() == 2 && fav_is(2, NULL));
    tap_app("vision");
    check("landscape: and the choice is made", fav_is(2, "vision") && strcmp(kept[2], "vision") == 0);
    teardown();
    build(make_registry(NULL, 0), false);
    check("and back in portrait, the same three", fav_is(0, NULL) && fav_is(1, "clock") && fav_is(2, "vision"));
    teardown();

    /* Fails safe: an app this build does not have, an id that is none, a
     * store that cannot be written. */
    snprintf(kept[0], sizeof(kept[0]), "%s", "radar");
    snprintf(kept[1], sizeof(kept[1]), "%s", "../../etc/passwd");
    snprintf(kept[2], sizeof(kept[2]), "%s", "deskbuddy");
    build(make_registry("radar deskbuddy", 0), false);
    home_info(&hi);
    check("an app not installed is an empty slot, kept as stored",
          fav_is(0, NULL) && home_favorite_stored(0) && strcmp(home_favorite_stored(0), "radar") == 0 &&
              fav_is(2, NULL) && strcmp(home_favorite_stored(2), "deskbuddy") == 0 && hi.favorites_set == 0);
    check("an id that is none is an empty slot, not stored", fav_is(1, NULL) && !home_favorite_stored(1));
    opens_before = opens;
    tap_fav(0);
    check("a tap on it opens nothing but the picker", opens == opens_before && home_favorite_picking() == 0);
    check("which does not offer the missing app, and offers a Clear", !on_page("radar") && on_page("fleet"));
    key(LV_KEY_LEFT);
    for (k = 0; k < 30; k++) {
        key(LV_KEY_LEFT);
    }
    check("Clear first", focus_is("clear"));
    key(LV_KEY_ENTER);
    check("clearing it forgets it", !home_favorite_stored(0) && kept[0][0] == '\0');
    save_fails = 1;
    check("a store that cannot be written: the choice still shows",
          home_favorite_set(0, "rift") == 0 && fav_is(0, "rift") && kept[0][0] == '\0');
    teardown();
    check("and lasts only until the launcher goes", kept[0][0] == '\0');
    forget_favorites();
    check("forgotten: nothing held", art_bytes_held() == 0);
}

static void test_restarts(void)
{
    int before;
    size_t art_before;
    int k;

    before = objects(lv_screen_active());
    forget_favorites();
    for (k = 0; k < 20; k++) {
        build(make_registry(NULL, 0), k % 2);
        if (k % 3 == 0) {
            home_folder_open(k % 2 ? "utilities" : "games");
        }
        if (k % 4 == 1) {
            home_favorite_set(k % 3, "rift");
            home_favorite_pick(k % 3);
        }
        teardown();
    }
    check("twenty launcher rebuilds, some with a folder or the picker open, leave the screen as it was",
          objects(lv_screen_active()) == before && art_bytes_held() == 0);
    check("and no focus behind", pos_input_focused() == NULL);

    /* A launcher torn down with a long press in flight - the picker asked
     * for and not yet built, or built under a finger still down - and one
     * with the keys' E in flight: nothing is left behind, and the next
     * launcher neither opens a picker nor ignores the next finger. */
    forget_favorites();
    for (k = 0; k < 12; k++) {
        lv_area_t a;
        int step;

        build(make_registry(NULL, 0), false);
        if (k % 2) {
            key(LV_KEY_RIGHT);
            pos_input_push_key('e');
            for (step = 0; step < k / 2; step++) {
                lv_tick_inc(5);
                lv_timer_handler();
            }
        } else {
            home_favorite_area(0, &a);
            finger_at(&a);
            finger_state = LV_INDEV_STATE_PRESSED;
            pump(400 + 10 * k);
        }
        teardown();
        finger_state = LV_INDEV_STATE_RELEASED;
        pump(60);
    }
    check("twelve launchers torn down mid long press leave the screen as it was",
          objects(lv_screen_active()) == before && art_bytes_held() == 0);
    build(make_registry(NULL, 0), false);
    pump(200);
    check("the next launcher has no picker up of its own accord", home_favorite_picking() < 0);
    check("and answers the next tap", tap_fav(1) && home_favorite_picking() == 1);
    art_before = art_bytes_held();
    for (k = 0; k < 30; k++) {
        tap_fav(1);
        pump(20);
        if (k % 3 == 0) {
            tap_app("rift");
        } else if (k % 3 == 1) {
            key(LV_KEY_ESC);
        } else {
            home_favorite_set(1, NULL);
        }
    }
    home_favorite_set(1, NULL);
    home_folder_close();
    check("thirty picker rounds end on the launcher's page with the art it had before the first",
          home_favorite_picking() < 0 && art_bytes_held() < art_before);
    teardown();
    check("and nothing held after", objects(lv_screen_active()) == before && art_bytes_held() == 0);
}

/* ---- the Games Hub ----------------------------------------------------------- */

/* Today's registry and the three games it lacks: the hub's nine. */
static size_t make_hub_registry(const char *skip)
{
    static const char *const more[] = { "poker", "neon-outpost", "rotorterror" };
    size_t n = make_registry(skip, 0);
    size_t k;

    for (k = 0; k < sizeof(more) / sizeof(more[0]); k++) {
        char pad[32];
        char list[128];

        snprintf(pad, sizeof(pad), " %s ", more[k]);
        snprintf(list, sizeof(list), " %s ", skip ? skip : "");
        if (strstr(list, pad)) {
            continue;
        }
        memset(&defs[n], 0, sizeof(defs[n]));
        defs[n].id = more[k];
        defs[n].name = more[k];
        defs[n].icon = LV_SYMBOL_PLAY;
        registry[n] = &defs[n];
        n++;
    }
    return n;
}

static const char *const hub_ids[] = { "rotorterror", "neon-outpost", "fleet", "radar", "timber",
                                       "solitaire", "blackjack", "poker", "2048" };

static int nine_on_page(void)
{
    size_t k;
    int n = 0;

    for (k = 0; k < sizeof(hub_ids) / sizeof(hub_ids[0]); k++) {
        n += on_page(hub_ids[k]);
    }
    return n;
}

static int opened_is(const char *id)
{
    return opened && strcmp(opened->id, id) == 0;
}

static void test_hub(void)
{
    lv_area_t lobby;
    lv_area_t a;
    lv_area_t b;
    int before_objects;
    size_t before_art;
    int before_opens;
    int k;

    /* Portrait, by finger. */
    forget_favorites();
    build(make_hub_registry(NULL), false);
    before_objects = objects(lv_screen_active());
    before_art = art_bytes_held();
    check("hub: nothing is open and no hub shows at home", !home_hub_showing() && !home_hub_lobby_area(&lobby));
    check("hub: the Games cell holds nine", home_folder_size("games") == 9);
    check("hub: a tap on Games opens it", tap_folder() && home_folder_current() &&
                                              strcmp(home_folder_current(), "games") == 0);
    check("hub: as the poster wall", home_hub_showing());
    check("hub: with a poster for each of the nine games", nine_on_page() == 9);
    check("hub: and no other app on it", !on_page("notes") && !on_page("terminal") && !on_page("rift"));
    check("hub: its art is held while it shows", art_bytes_held() > before_art + 900000);
    check("hub: the way back is the folder page's slab", home_folder_back_area(&a) && a.x1 == 28 && a.y1 == 8 &&
                                                             lv_area_get_width(&a) == 72);
    check("hub: the lobby is on the wall", home_hub_lobby_area(&lobby) && lv_area_get_width(&lobby) == 528 &&
                                               lv_area_get_height(&lobby) == 200);
    check("hub: RotorTerror is the large poster at the top, Relay Nine under it",
          home_cell_area("rotorterror", &a) && home_cell_area("neon-outpost", &b) && lv_area_get_width(&a) == 528 &&
              lv_area_get_height(&a) == 300 && b.y1 > a.y2 && lv_area_get_width(&b) == 258);
    before_opens = opens;
    tap_area(&lobby);
    check("hub: a tap on the lobby opens nothing and leaves the hub up", opens == before_opens && home_hub_showing());
    {
        /* HOST GAME's place in the lobby (hub_layout.c): nothing there either. */
        lv_area_t host = { lobby.x1 + 22, lobby.y2 - 59, lobby.x1 + 171, lobby.y2 - 16 };

        tap_area(&host);
        check("hub: nor a tap on HOST GAME", opens == before_opens && home_hub_showing());
    }
    check("hub: a tap on a poster plays that game", tap_app("fleet") && opens == before_opens + 1 && opened_is("fleet"));
    check("hub: the featured poster too, anywhere on it", tap_app("rotorterror") && opened_is("rotorterror"));
    check("hub: and Timber", tap_app("timber") && opened_is("timber"));
    check("hub: a finger shows no key focus", !shown());
    check("hub: the way back closes it", tap_back() && home_folder_current() == NULL && !home_hub_showing());
    check("hub: and gives its art back", art_bytes_held() == before_art);
    check("hub: and every object", objects(lv_screen_active()) == before_objects);

    /* Portrait, by the keys. */
    home_folder_open("games");
    pump(20);
    key(LV_KEY_DOWN);
    check("hub keys: the first arrow shows the focus on RotorTerror", home_hub_showing() && shown() &&
                                                                          focus_is("rotorterror"));
    key(LV_KEY_UP);
    check("hub keys: Up at the top stays", focus_is("rotorterror"));
    key(LV_KEY_DOWN);
    check("hub keys: Down is Relay Nine", focus_is("neon-outpost"));
    key(LV_KEY_RIGHT);
    check("hub keys: Right is Fleet", focus_is("fleet"));
    key(LV_KEY_RIGHT);
    check("hub keys: then Radar", focus_is("radar"));
    key(LV_KEY_RIGHT);
    check("hub keys: and the wall's edge", focus_is("radar"));
    key(LV_KEY_DOWN);
    check("hub keys: Down is 2048", focus_is("2048"));
    key(LV_KEY_DOWN);
    check("hub keys: Down is Poker", focus_is("poker"));
    key(LV_KEY_DOWN);
    check("hub keys: the lobby under it takes no focus", focus_is("poker"));
    key(LV_KEY_LEFT);
    key(LV_KEY_LEFT);
    check("hub keys: Left twice is Solitaire", focus_is("solitaire"));
    before_opens = opens;
    key(LV_KEY_ENTER);
    check("hub keys: Enter plays the focused game", opens == before_opens + 1 && opened_is("solitaire"));
    key(LV_KEY_ESC);
    check("hub keys: Esc goes back to the Games cell", home_folder_current() == NULL && focus_is("games") &&
                                                           art_bytes_held() == before_art);
    key(LV_KEY_ENTER);
    check("hub keys: Enter on it opens the hub again", home_hub_showing() && focus_is("rotorterror"));
    key(LV_KEY_BACKSPACE);
    check("hub keys: Backspace leaves it too", home_folder_current() == NULL);

    for (k = 0; k < 50; k++) {
        if (k % 2) {
            tap_folder();
            tap_back();
        } else {
            home_folder_open("games");
            pump(20);
            key(LV_KEY_RIGHT);
            key(LV_KEY_ESC);
        }
    }
    check("hub: fifty open/back rounds end on the launcher's page", home_folder_current() == NULL);
    check("hub: with exactly the objects and the art it started with",
          objects(lv_screen_active()) == before_objects && art_bytes_held() == before_art);
    home_folder_open("games");
    home_folder_open("utilities");
    check("hub: another folder opened over it replaces it", !home_hub_showing() && on_page("clock") &&
                                                               !on_page("fleet"));
    home_folder_open("games");
    check("hub: and it comes back", home_hub_showing() && nine_on_page() == 9);
    teardown();
    check("hub: a launcher destroyed with the hub up holds nothing", art_bytes_held() == 0);

    /* Landscape: the wide wall, the keys along the top row. */
    build(make_hub_registry(NULL), true);
    check("hub landscape: opens as the wall", home_folder_open("games") && home_hub_showing() && nine_on_page() == 9);
    check("hub landscape: the two featured posters stand side by side, full height",
          home_cell_area("rotorterror", &a) && home_cell_area("neon-outpost", &b) && a.y1 == b.y1 && a.y2 == b.y2 &&
              b.x1 > a.x2 && lv_area_get_height(&a) == 468);
    check("hub landscape: the lobby is the narrow one at the bottom right",
          home_hub_lobby_area(&lobby) && lv_area_get_width(&lobby) == 319 && lobby.x2 == 1232 - 30 - 1);
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    key(LV_KEY_RIGHT);
    check("hub landscape keys: Right walks RotorTerror, Relay Nine, Fleet, Radar to Timber", focus_is("timber"));
    key(LV_KEY_DOWN);
    key(LV_KEY_DOWN);
    check("hub landscape keys: Down stops at Poker, above the lobby", focus_is("poker"));
    before_opens = opens;
    tap_area(&lobby);
    check("hub landscape: the lobby takes no tap", opens == before_opens && home_hub_showing());
    check("hub landscape: Timber plays from its poster (the shell turns the display, DS 53)",
          tap_app("timber") && opened_is("timber"));
    teardown();

    /* What the hub does not stand for is the folder page. */
    build(make_hub_registry("poker"), false);
    check("hub: with a game missing Games is the folder page, holding the other eight",
          home_folder_open("games") && !home_hub_showing() && home_folder_size("games") == 8 && on_page("fleet") &&
              on_page("rotorterror") && !home_hub_lobby_area(&lobby));
    check("hub: a game still opens from that page", tap_app("radar") && opened_is("radar"));
    teardown();
    {
        /* An art directory with the launcher's icons but one poster short. */
        char dir[] = "/tmp/hub-art-XXXXXX";
        char cmd[512];

        if (mkdtemp(dir)) {
            snprintf(cmd, sizeof(cmd), "cp %s/*.bin %s/ && rm %s/hub-poker-portrait.bin", art_dir(), dir, dir);
            check("hub: (a copy of the art, one poster short)", system(cmd) == 0);
            setenv("POCKETOS_ART_DIR", dir, 1);
            build(make_hub_registry(NULL), false);
            before_art = art_bytes_held();
            check("hub: with a poster missing Games is the folder page, all nine in it",
                  tap_folder() && !home_hub_showing() && home_folder_current() && nine_on_page() == 9);
            check("hub: holding only the page's nine doors, none of the wall's art",
                  art_bytes_held() == before_art + 9 * (size_t)(TILE_W * TILE_H * 2));
            check("hub: and a game opens from it", tap_app("poker") && opened_is("poker"));
            check("hub: the last of the nine too", tap_app("2048") && opened_is("2048"));
            teardown();
            build(make_hub_registry(NULL), true);
            check("hub: landscape still has its wall (its ten posters are there)",
                  home_folder_open("games") && home_hub_showing());
            teardown();
            unsetenv("POCKETOS_ART_DIR");
            snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
            check("hub: (the copy removed)", system(cmd) == 0);
        } else {
            check("hub: a temporary art directory", 0);
        }
    }
    check("hub: nothing is held at the end", art_bytes_held() == 0);
}

/* ---- the door tiles (tile.h, DS §69) ----------------------------------------- */

#define TILE_BYTES ((size_t)(TILE_W * TILE_H * 2))
#define HERO_BYTES ((size_t)(TILE_HERO_W * TILE_H * 2))

static int tap_at(int32_t x, int32_t y)
{
    lv_area_t a = { x, y, x, y };
    int before = opens;

    tap_area(&a);
    return opens - before;
}

static void test_tiles(void)
{
    static const char *const heroes[] = { "terminal", "rift", "browser", "settings" };
    struct home_info hi;
    lv_area_t a;
    lv_area_t b;
    char why[96];
    int before_objects;
    size_t before_art;
    unsigned before_loads;
    int o;
    int k;

    for (o = 0; o < 2; o++) {
        const char *where = o ? "landscape" : "portrait";
        char what[160];
        int ok = 1;

        forget_favorites();
        snprintf(kept[0], sizeof(kept[0]), "%s", "terminal");
        build(make_registry(NULL, 0), o == 1);
        home_info(&hi);
        for (k = 0; k < 4; k++) {
            ok = ok && home_cell_area(heroes[k], &a) && lv_area_get_width(&a) == TILE_HERO_W &&
                 lv_area_get_height(&a) == TILE_H;
        }
        snprintf(what, sizeof(what), "tiles, %s: the four essentials are heroes, 258 x 220", where);
        check(what, ok);
        ok = home_folder_area("apps", &a) && lv_area_get_width(&a) == TILE_W && lv_area_get_height(&a) == TILE_H;
        for (k = 0; k < HOME_FAVORITES; k++) {
            ok = ok && home_favorite_area(k, &a) && lv_area_get_width(&a) == TILE_W && lv_area_get_height(&a) == TILE_H;
        }
        snprintf(what, sizeof(what), "tiles, %s: the folders and the favorites are doors, 168 x 220", where);
        check(what, ok);
        snprintf(what, sizeof(what), "tiles, %s: every place has its picture, none is drawn", where);
        check(what, hi.icons_art == 7 && hi.icons_fallback == 0 && hi.cell_w == TILE_W && !hi.scrolls);
        /* Four heroes, three folders, the favorite's Terminal as a door and
         * two empty slots: exactly these are in memory. */
        snprintf(what, sizeof(what), "tiles, %s: the wall holds its ten pictures and nothing else (%u bytes)", where,
                 (unsigned)art_bytes_held());
        check(what, art_bytes_held() == 4 * HERO_BYTES + 6 * TILE_BYTES);
        snprintf(what, sizeof(what), "tiles, %s: an essential kept as a favorite is a door there, a hero in its place",
                 where);
        check(what, fav_is(0, "terminal") && home_favorite_area(0, &a) && home_cell_area("terminal", &b) &&
                        lv_area_get_width(&a) == TILE_W && lv_area_get_width(&b) == TILE_HERO_W);

        /* The whole tile is the target; the gap between two is not. */
        home_cell_area("rift", &a);
        opens = 0;
        snprintf(what, sizeof(what), "tiles, %s: a hero opens from each of its corners", where);
        check(what, tap_at(a.x1 + 3, a.y1 + 3) == 1 && tap_at(a.x2 - 3, a.y1 + 3) == 1 && tap_at(a.x1 + 3, a.y2 - 3) == 1 &&
                        tap_at(a.x2 - 3, a.y2 - 3) == 1 && opened && strcmp(opened->id, "rift") == 0);
        home_cell_area("terminal", &b);
        snprintf(what, sizeof(what), "tiles, %s: the %d px between two tiles opens neither", where, TILE_GAP);
        check(what, a.x1 - b.x2 - 1 == TILE_GAP && tap_at(b.x2 + 1 + TILE_GAP / 2, a.y1 + 40) == 0 &&
                        tap_at(a.x1 + 40, a.y2 + 1 + TILE_GAP / 2) == 0 && home_folder_current() == NULL);
        /* The frame is drawn for the focused or pressed state: a tile that
         * was tapped must be in neither once the finger is up (its app
         * closes onto this page), and the keys' tile in the first. */
        {
            lv_point_t at;
            lv_obj_t *tile;

            home_cell_area("rift", &a);
            at.x = a.x1 + 30;
            at.y = a.y1 + 30;
            tile = lv_indev_search_obj(lv_screen_active(), &at);
            snprintf(what, sizeof(what), "tiles, %s: a tapped tile keeps no frame: neither focused nor pressed after the tap",
                     where);
            check(what, tile && lv_obj_get_width(tile) == TILE_HERO_W && !lv_obj_has_state(tile, LV_STATE_FOCUSED) &&
                            !lv_obj_has_state(tile, LV_STATE_PRESSED));
            finger_at(&a);
            finger_state = LV_INDEV_STATE_PRESSED;
            pump(60);
            snprintf(what, sizeof(what), "tiles, %s: while the finger is down it is pressed", where);
            check(what, tile && lv_obj_has_state(tile, LV_STATE_PRESSED));
            lift();
            key(LV_KEY_UP);
            snprintf(what, sizeof(what), "tiles, %s: a key gives the frame to the keys' tile, and only while keys are in use",
                     where);
            check(what, tile && shown() && focus_is("rift") && lv_obj_has_state(tile, LV_STATE_FOCUSED));
            home_cell_area("browser", &b);
            tap_area(&b);
            snprintf(what, sizeof(what), "tiles, %s: a finger takes it away again, from every tile", where);
            at.x = b.x1 + 30;
            at.y = b.y1 + 30;
            check(what, !shown() && !lv_obj_has_state(tile, LV_STATE_FOCUSED) &&
                            !lv_obj_has_state(lv_indev_search_obj(lv_screen_active(), &at), LV_STATE_FOCUSED));
            home_cell_area("terminal", &b);
        }
        home_folder_area("utilities", &a);
        snprintf(what, sizeof(what), "tiles, %s: a door's foot, where its name is, opens it like its picture", where);
        check(what, tap_at(a.x1 + 20, a.y2 - 12) == 0 && home_folder_current() &&
                        strcmp(home_folder_current(), "utilities") == 0);
        home_folder_close();
        snprintf(what, sizeof(what), "tiles, %s: Lock and Controls answer, once each", where);
        locks = controls = 0;
        /* Their places are the layout's (home_layout_test); here, that they are wired. */
        {
            struct home_layout_in in;
            static struct home_layout l;
            uint8_t count[HOME_GROUP_COUNT] = { 4, 3, 0 };

            memset(&in, 0, sizeof(in));
            in.width = o ? PANEL_H : PANEL_W;
            in.height = o ? PANEL_W : PANEL_H;
            in.landscape = o == 1;
            in.inset_bottom = 30;
            in.keepout.x = in.width - (o ? 50 : 30) - 113;
            in.keepout.y = 14;
            in.keepout.w = 113;
            in.keepout.h = 44;
            home_layout_groups(&in, count);
            home_layout_compute(&in, &l);
            tap_at(l.lock_button.x + l.lock_button.w / 2, l.lock_button.y + l.lock_button.h / 2);
            tap_at(l.controls_button.x + 4, l.controls_button.y + 4);
            check(what, locks == 1 && controls == 1);
            /* And the model's rectangles are where the tiles are. */
            home_cell_area("terminal", &a);
            home_favorite_area(2, &b);
            snprintf(what, sizeof(what), "tiles, %s: the tiles are where home_layout puts them", where);
            check(what, a.x1 == l.cell[3].x && a.y1 == l.cell[3].y && b.x1 == l.cell[2].x && b.y1 == l.cell[2].y);
        }
        teardown();
        snprintf(what, sizeof(what), "tiles, %s: torn down, nothing is held", where);
        check(what, art_bytes_held() == 0);
    }

    /* A theme or a display-mode change (DS §8): the styles change under the
     * wall; nothing is rebuilt, nothing is read, and the ground the corners
     * are rounded against is the new theme's. */
    forget_favorites();
    build(make_registry(NULL, 0), false);
    before_objects = objects(lv_screen_active());
    before_art = art_bytes_held();
    before_loads = art_loads();
    {
        static const char *const themes[] = { "ice", "brass", "olive", "slate", "carbon", "neon", "doors" };
        static const char *const modes[] = { "normal", "night", "outdoor" };
        int ok = 1;
        int ground = 1;
        size_t t;
        size_t m;

        for (t = 0; t < sizeof(themes) / sizeof(themes[0]); t++) {
            for (m = 0; m < sizeof(modes) / sizeof(modes[0]); m++) {
                if (pos_theme_select(themes[t], modes[m], why, sizeof(why)) != 0) {
                    printf("     %s/%s: %s\n", themes[t], modes[m], why);
                    ok = 0;
                    continue;
                }
                pump(40);
                ok = ok && objects(lv_screen_active()) == before_objects && art_bytes_held() == before_art &&
                     art_loads() == before_loads && on_page("terminal") && home_folder_current() == NULL;
                ground = ground && lv_color_to_u32(pos_launch_ground()) ==
                                       lv_color_to_u32(lv_color_hex(pos_theme_rgb(POS_COLOR_BG)));
                if (m > 0) {
                    /* Night and Outdoor: true black, in every theme. */
                    ground = ground && pos_theme_rgb(POS_COLOR_BG) == 0x000000;
                }
            }
        }
        check("themes: all seven, in Normal, Night and Outdoor, restyle the wall in place - no object, no art read", ok);
        check("themes: the wall's ground is the theme's bg, true black in Night and Outdoor", ground);
        pos_theme_select("doors", "normal", why, sizeof(why));
        pump(40);
        check("themes: a tile still opens after twenty-one changes", tap_app("browser") && opened &&
                                                                         strcmp(opened->id, "browser") == 0);
    }
    teardown();

    /* Missing and unusable pictures (tile.h): a drawn tile, never an error. */
    {
        char dir[] = "/tmp/tile-art-XXXXXX";
        char cmd[768];

        if (mkdtemp(dir)) {
            /* No hero for RIFT, no door for Apps or Clock, no empty slot; a
             * hero where Calendar's door should be (the wrong size); Notes'
             * cut short (damaged). */
            snprintf(cmd, sizeof(cmd),
                     "cp %s/*.bin %s/ && rm %s/hero-rift.bin %s/tile-apps.bin %s/tile-clock.bin %s/tile-slot.bin && "
                     "cp %s/hero-terminal.bin %s/tile-calendar.bin && head -c 5000 %s/tile-files.bin > %s/tile-notes.bin",
                     art_dir(), dir, dir, dir, dir, dir, dir, dir, dir, dir);
            check("tiles: (a copy of the art with pictures missing, one the wrong size, one cut short)", system(cmd) == 0);
            setenv("POCKETOS_ART_DIR", dir, 1);
            forget_favorites();
            build(make_registry(NULL, 0), false);
            home_info(&hi);
            check("tiles: the launcher is built all the same, two of its seven places drawn",
                  hi.cells == 7 && hi.icons_art == 5 && hi.icons_fallback == 2);
            check("tiles: only the pictures that were read are held", art_bytes_held() == 3 * HERO_BYTES + 2 * TILE_BYTES);
            check("tiles: a drawn hero is where and as large as its picture would be",
                  home_cell_area("rift", &a) && lv_area_get_width(&a) == TILE_HERO_W && lv_area_get_height(&a) == TILE_H);
            opens = 0;
            check("tiles: and opens its app", tap_app("rift") && opens == 1 && strcmp(opened->id, "rift") == 0);
            check("tiles: a drawn folder opens too", tap_folder_id("apps") && home_folder_current() &&
                                                         strcmp(home_folder_current(), "apps") == 0);
            tap_back();
            check("tiles: an empty favorite with no picture still opens its picker", tap_fav(1) &&
                                                                                         home_favorite_picking() == 1);
            tap_back();
            before_art = art_bytes_held();
            home_folder_open("utilities");
            check("tiles: Utilities with three of seven pictures unusable holds the other four",
                  home_folder_current() && on_page("clock") && on_page("calendar") && on_page("notes") &&
                      art_bytes_held() == before_art + 4 * TILE_BYTES);
            check("tiles: the missing one opens", tap_app("clock") && strcmp(opened->id, "clock") == 0);
            check("tiles: the wrong-sized one opens", tap_app("calendar") && strcmp(opened->id, "calendar") == 0);
            check("tiles: the damaged one opens", tap_app("notes") && strcmp(opened->id, "notes") == 0);
            home_folder_close();
            teardown();
            check("tiles: and nothing is held after", art_bytes_held() == 0);

            /* No art at all: every tile drawn, the launcher whole. */
            snprintf(cmd, sizeof(cmd), "rm -f %s/*.bin", dir);
            check("tiles: (the art removed)", system(cmd) == 0);
            for (o = 0; o < 2; o++) {
                build(make_registry(NULL, 0), o == 1);
                home_info(&hi);
                check(o ? "tiles: landscape with no art at all - seven drawn places, nothing held"
                        : "tiles: portrait with no art at all - seven drawn places, nothing held",
                      hi.cells == 7 && hi.icons_art == 0 && hi.icons_fallback == 7 && art_bytes_held() == 0);
                opens = 0;
                check(o ? "tiles: landscape with no art: an app, a folder and its app still open"
                        : "tiles: portrait with no art: an app, a folder and its app still open",
                      tap_app("settings") && opens == 1 && tap_folder_id("utilities") && tap_app("recorder") &&
                          opens == 2 && strcmp(opened->id, "recorder") == 0);
                teardown();
            }
            unsetenv("POCKETOS_ART_DIR");
            snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
            check("tiles: (the copy removed)", system(cmd) == 0);
        } else {
            check("tiles: a temporary art directory", 0);
        }
    }

    /* Every app this registry holds has a picture of its own. */
    {
        char name[48];
        int ok = 1;

        for (k = 0; k < NTODAY; k++) {
            lv_image_dsc_t *img;

            if (tile_art_name(today[k], false, name, sizeof(name)) != 0) {
                ok = 0;
                continue;
            }
            img = art_load(name);
            if (!img || img->header.w != TILE_W || img->header.h != TILE_H || img->header.cf != LV_COLOR_FORMAT_RGB565) {
                printf("     %s has no %d x %d RGB565 picture\n", today[k], TILE_W, TILE_H);
                ok = 0;
            }
            art_free(img);
        }
        check("tiles: every app of the registry has its own 168 x 220 picture", ok);
        check("tiles: an art name is tile-<id> or hero-<id>, and none for no id",
              tile_art_name("rift", true, name, sizeof(name)) == 0 && strcmp(name, "hero-rift") == 0 &&
                  tile_art_name("2048", false, name, sizeof(name)) == 0 && strcmp(name, "tile-2048") == 0 &&
                  tile_art_name("", false, name, sizeof(name)) < 0 && tile_art_name(NULL, false, name, sizeof(name)) < 0 &&
                  tile_art_name("rift", false, name, 6) < 0);
    }
    check("tiles: nothing is held at the end", art_bytes_held() == 0);
}

int main(void)
{
    lv_indev_t *pointer;

    setvbuf(stdout, NULL, _IOLBF, 0);
    lv_init();
    disp = lv_display_create(PANEL_W, PANEL_H);
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, read_cb);
    pos_input_init();
    pocketui_init();
    content = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(content);

    test_today();
    test_rounds();
    test_sets();
    test_many();
    test_landscape();
    test_favorites();
    test_favorites_moved();
    test_restarts();
    test_hub();
    test_tiles();

    printf("home_folder_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
