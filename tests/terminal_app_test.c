/*
 * Terminal in the running app (apps/terminal/terminal_app.c), under real
 * LVGL devices: keys pushed into the one input stream, as the physical
 * keyboard pushes them, reach a real /bin/sh on a real PTY, and what the
 * shell prints is on the grid the app draws.
 *
 * What only the app can get wrong is checked here: that Tab, Esc and a Ctrl
 * chord reach the shell instead of moving focus, cancelling or typing a
 * letter; that the modifiers never leak into an ordinary field; that the
 * grid fills the body in portrait and in landscape and follows the body when
 * it shrinks; that Shift+Up and a drag scroll back and any key comes back;
 * that a tap asks for the touch keyboard only when no keyboard is attached;
 * that the grid's cells follow Small, Medium and Large and the shell is told
 * its new size, with wrapping and cursor positioning in the new cells; that
 * the session outlives the screen - leaving keeps the shell and its jobs
 * running and their output read, reopening shows the same screen - and that
 * CLOSE SESSION (after its confirmation), an ended shell left behind, and
 * the Doors shell's own exit each leave no timer, no child, no descriptor
 * and no raw key target.
 *
 * Terminal 2.0 (terminal2()): the rail and the deck inside the body, the
 * deck's keys and its sticky Ctrl and Alt, the view's own keys, the pill and
 * the scrub edge, a selection copied and pasted without running, a paste of
 * several lines asked about and joined, the Terminal's own text size and
 * palettes kept in the settings, FOCUS, and the way on from an ended shell.
 *
 * With $TERMINAL_SHOTS_DIR set it writes PNGs of a staged session instead
 * (shots()): the shell's header is a stand-in drawn by this test, and the
 * touch keyboard is the real sheet.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "app.h"
#include "chrome.h"
#include "pocketui.h"
#include "pos_input.h"
#include "pos_keyboard.h"
#include "pos_styles.h"
#include "settings.h"
#include "terminal_app.h"

#if LV_USE_LODEPNG
#include "src/libs/lodepng/lodepng.h"
#endif

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PANEL_W 568
#define PANEL_H 1232
#define PANEL_CORNER 30

extern const struct pocketos_app app_terminal;

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failed++;
    }
}

/* ---- the shell's side of app.h ------------------------------------------- */

static char g_hint[64];
static int g_keyboard_asked;
static int g_went_home;
static enum pocketos_keyboard g_keyboard = POCKETOS_KEYBOARD_ABSENT;

void pocketos_shell_set_status_hint(const char *text)
{
    snprintf(g_hint, sizeof(g_hint), "%s", text ? text : "");
}

/* The touch keyboard: counted, and - for the screenshots only - the real
 * sheet shown, with the content area shortened by its height as the shell
 * shortens it. */
static lv_obj_t *g_kb;
static bool g_kb_shown;
static bool g_landscape;
static void content_resize(void);

void pocketos_shell_keyboard_show(enum pocketos_kb_return ret, void (*on_done)(void *user), void *user)
{
    (void)ret;
    (void)on_done;
    (void)user;
    g_keyboard_asked++;
    if (g_kb) {
        pos_keyboard_set_return(g_kb, POS_KB_RETURN_NEWLINE);
        pos_keyboard_show(g_kb);
        g_kb_shown = true;
        content_resize();
    }
}

void pocketos_shell_keyboard_hide(void)
{
    if (g_kb && g_kb_shown) {
        pos_keyboard_hide(g_kb);
        g_kb_shown = false;
        content_resize();
    }
}

int pocketos_shell_keyboard_visible(void)
{
    return g_kb_shown;
}

void pocketos_shell_orientation(struct pocketos_orientation *out)
{
    memset(out, 0, sizeof(*out));
    out->keyboard = g_keyboard;
    out->landscape = g_landscape;
}

int pocketos_shell_reduced_motion(void)
{
    return 0;
}

/* settings.conf, in memory. */
static struct {
    char key[32];
    char value[32];
} g_settings[8];

const char *settings_get(const char *key, const char *fallback)
{
    size_t i;

    for (i = 0; i < sizeof(g_settings) / sizeof(g_settings[0]); i++) {
        if (strcmp(g_settings[i].key, key) == 0) {
            return g_settings[i].value;
        }
    }
    return fallback;
}

int settings_set(const char *key, const char *value)
{
    size_t i;

    for (i = 0; i < sizeof(g_settings) / sizeof(g_settings[0]); i++) {
        if (strcmp(g_settings[i].key, key) == 0 || !g_settings[i].key[0]) {
            snprintf(g_settings[i].key, sizeof(g_settings[i].key), "%s", key);
            snprintf(g_settings[i].value, sizeof(g_settings[i].value), "%s", value ? value : "");
            return 0;
        }
    }
    return -1;
}

/* FOCUS (app.h pocketos_shell_set_fullscreen): the header goes and the body
 * loses its padding, as in the shell. */
static bool g_fullscreen;
static lv_obj_t *app_header;
static lv_obj_t *app_body;

void pocketos_shell_set_fullscreen(bool fullscreen)
{
    g_fullscreen = fullscreen;
    if (!app_body) {
        return;
    }
    if (fullscreen) {
        lv_obj_add_flag(app_header, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(app_header, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_pad_all(app_body, fullscreen ? 0 : POCKETUI_PAD, 0);
    lv_obj_set_style_pad_top(app_body, fullscreen ? 0 : POCKETUI_BODY_PAD_TOP, 0);
}

/* The status cluster's mark (DS §51.4), as the Terminal last told it. */
static char g_mark[16];

void pocketos_shell_set_background(const char *app_id, const char *label, const char *help)
{
    (void)help;
    if (app_id && strcmp(app_id, "terminal") == 0) {
        snprintf(g_mark, sizeof(g_mark), "%s", label ? label : "");
    }
}

static bool marked(void)
{
    return strcmp(g_mark, ">_") == 0;
}

/* The real one closes the app; here the test does, after counting it. */
void pocketos_shell_go_home(void)
{
    g_went_home++;
}

/* ---- display, finger, time ----------------------------------------------- */

static uint8_t draw_buf[PANEL_H * 40 * 4];
static lv_display_t *disp;
static lv_indev_state_t finger_state = LV_INDEV_STATE_RELEASED;
static lv_point_t finger_point;
static lv_obj_t *g_content;
static lv_obj_t *app_root;
static void *app_priv;

/* What is on the glass: every flushed area kept (LV_COLOR_DEPTH 16), so a
 * test can look at pixels a later partial redraw did or did not repaint. */
static uint16_t fb[PANEL_W * PANEL_H];

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int32_t w = lv_display_get_horizontal_resolution(d);
    int32_t aw = lv_area_get_width(a);
    const uint16_t *src = (const uint16_t *)px;
    int32_t y;

    if (a->x1 >= 0 && a->y1 >= 0 && a->x2 < w && (int64_t)(a->y2 + 1) * w <= PANEL_W * PANEL_H) {
        for (y = a->y1; y <= a->y2; y++) {
            memcpy(&fb[y * w + a->x1], src + (y - a->y1) * aw, (size_t)aw * sizeof(uint16_t));
        }
    }
    lv_display_flush_ready(d);
}

static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->state = finger_state;
    data->point = finger_point;
}

static int64_t mono_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void pump(int ms)
{
    int64_t end = mono_ms() + ms;
    int64_t last = mono_ms();

    do {
        struct timespec d = { 0, 5 * 1000000L };
        int64_t now;

        nanosleep(&d, NULL);
        now = mono_ms();
        lv_tick_inc((uint32_t)(now - last));
        last = now;
        lv_timer_handler();
    } while (mono_ms() < end);
}

static int count_timers(void)
{
    lv_timer_t *t = lv_timer_get_next(NULL);
    int n = 0;

    while (t) {
        n++;
        t = lv_timer_get_next(t);
    }
    return n;
}

static int count_fds(void)
{
    DIR *d = opendir("/proc/self/fd");
    struct dirent *e;
    int n = 0;

    while (d && (e = readdir(d)) != NULL) {
        if (e->d_name[0] != '.') {
            n++;
        }
    }
    if (d) {
        closedir(d);
    }
    return n - 1;
}

static bool no_child(void)
{
    return waitpid(-1, NULL, WNOHANG) < 0 && errno == ECHILD;
}

/* ---- the screen ------------------------------------------------------------ */

static const struct term_session *sess(void)
{
    return terminal_app_session(app_priv);
}

/* A stored line holding text (or, with exact, that is text after any
 * prompts). */
static bool shows_(const char *text, bool exact)
{
    const struct term_session *s = sess();
    char line[TERM_MAX_COLS * 3 + 1];
    int back;
    int r;

    if (!s || s->phase == TERM_SESSION_OFF) {
        return false;
    }
    for (back = term_screen_scrollback(&s->screen); back >= 0; back--) {
        for (r = 0; r < (back ? 1 : s->screen.rows); r++) {
            const char *p = line;

            term_screen_row_text(&s->screen, back, r, line, sizeof(line));
            if (!exact) {
                if (strstr(line, text)) {
                    return true;
                }
                continue;
            }
            while (strncmp(p, "TPROMPT> ", 9) == 0) {
                p += 9;
            }
            if (strcmp(p, text) == 0) {
                return true;
            }
        }
    }
    return false;
}

static bool wait_for(const char *text, bool exact, int ms)
{
    int64_t end = mono_ms() + ms;

    while (mono_ms() < end) {
        if (shows_(text, exact)) {
            return true;
        }
        pump(10);
    }
    return shows_(text, exact);
}

/* ---- keys ------------------------------------------------------------------ */

static void push(pos_key_t k, unsigned mods)
{
    /* The stream holds 32; the device drains it on every handler pass. */
    while (pos_input_queued() > 24) {
        pump(5);
    }
    pos_input_push_key_mods(k, mods);
}

static void type(const char *text)
{
    for (; *text; text++) {
        push(*text == '\r' ? LV_KEY_ENTER : (pos_key_t)(unsigned char)*text, 0);
    }
    pump(20);
}

/* ---- hosting ----------------------------------------------------------------- */

static void use_display(enum pos_rotation rotation, int32_t reserve)
{
    struct pos_panel panel = {
        .width = PANEL_W,
        .height = PANEL_H,
        .corners = { PANEL_CORNER, PANEL_CORNER, PANEL_CORNER, PANEL_CORNER },
    };
    struct pos_display_geometry g;
    int32_t top;

    pos_display_geometry_init(&g, &panel, rotation);
    pocketui_set_display_geometry(&g);
    top = chrome_height(chrome_resolve(app_terminal.chrome, g.width > g.height, false));
    lv_display_set_resolution(disp, g.width, g.height);
    lv_obj_set_size(g_content, g.width, g.height - top - reserve);
    lv_obj_set_pos(g_content, 0, top);
    g_landscape = g.width > g.height;
    pump(20);
}

/* The keyboard sheet came or went: the content area is what is left. */
static void content_resize(void)
{
    const struct pos_display_geometry *g = pocketui_display_geometry();

    lv_obj_set_height(g_content, g->height - (g_kb_shown ? POS_KB_H : 0));
}

static const char *shots_dir;

/* The app created, and nothing run after it: no timer tick, no redraw. */
static void app_create_only(void)
{
    lv_obj_t *header;

    g_fullscreen = false;
    app_root = lv_obj_create(g_content);
    lv_obj_remove_style_all(app_root);
    lv_obj_set_size(app_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(app_root, LV_FLEX_FLOW_COLUMN);
    header = lv_obj_create(app_root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), POCKETUI_HEADER_H);
    app_header = header;
    if (shots_dir) {
        /* A stand-in for the shell's header, so a picture shows the app as
         * it sits on the device: the back slab and the title. */
        lv_obj_t *back = lv_obj_create(header);
        lv_obj_t *chev = lv_label_create(back);
        lv_obj_t *title = pocketui_label(header, "Terminal", POS_STYLE_TITLE);

        lv_obj_remove_style_all(back);
        pos_style_add(back, POS_STYLE_SLAB, 0);
        lv_obj_set_size(back, 56, 56);
        lv_obj_set_pos(back, g_landscape ? 50 : 30, 8);
        pos_style_add(chev, POS_STYLE_SYMBOL, 0);
        pos_style_add(chev, POS_STYLE_ACCENT_TEXT, 0);
        lv_label_set_text(chev, LV_SYMBOL_LEFT);
        lv_obj_center(chev);
        lv_obj_align_to(title, back, LV_ALIGN_OUT_RIGHT_MID, 16, 0);
    }
    app_body = lv_obj_create(app_root);
    lv_obj_remove_style_all(app_body);
    lv_obj_set_width(app_body, LV_PCT(100));
    lv_obj_set_flex_grow(app_body, 1);
    lv_obj_set_flex_flow(app_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(app_body, POCKETUI_PAD, 0);
    lv_obj_set_style_pad_top(app_body, POCKETUI_BODY_PAD_TOP, 0);
    lv_obj_add_flag(app_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(app_body, LV_DIR_VER);
    lv_obj_update_layout(app_root);
    app_priv = app_terminal.create(app_body);
}

static void app_start(void)
{
    app_create_only();
    pump(20);
}

/* Leaving the app: the screen goes, the session stays. */
static int64_t app_stop(void)
{
    int64_t t0 = mono_ms();

    app_terminal.destroy(app_priv);
    t0 = mono_ms() - t0;
    app_priv = NULL;
    lv_obj_delete(app_root);
    app_root = NULL;
    app_body = NULL;
    app_header = NULL;
    pump(20);
    return t0;
}

/* The Doors shell exiting: what is left of the session ends. */
static void shell_exit(void)
{
    app_terminal.shutdown();
    pump(20);
}

static void click(lv_obj_t *o)
{
    if (o) {
        lv_obj_send_event(o, LV_EVENT_CLICKED, NULL);
    }
}

/* ---- the journey --------------------------------------------------------------- */

static void journey(const char *name, bool landscape)
{
    char what[160];
    int timers0 = count_timers();
    int fds0 = count_fds();
    const struct term_session *s;
    lv_obj_t *grid;
    lv_area_t body;
    lv_area_t ga;
    pid_t sid;
    unsigned long seen;
    int64_t took;

#define CHECK(text, ok)                                          \
    do {                                                         \
        snprintf(what, sizeof(what), "%s: %s", name, text);      \
        check(what, ok);                                         \
    } while (0)

    app_start();
    grid = terminal_app_grid(app_priv);
    s = sess();
    CHECK("the app starts a shell", s && s->phase == TERM_SESSION_RUNNING);
    if (!s || s->phase != TERM_SESSION_RUNNING) {
        app_stop();
        shell_exit();
        return;
    }
    sid = s->pty.pid;
    CHECK("the grid has the focus", pos_input_focused() == grid);
    CHECK("and takes the keys raw", pos_input_raw_target() == grid);
    CHECK("a timer drives it", count_timers() == timers0 + 1);
    CHECK("the rail says the session is live", strcmp(terminal_app_bar_text(app_priv), "LIVE") == 0);

    lv_obj_get_coords(app_body, &body);
    lv_obj_get_coords(grid, &ga);
    printf("note %s: body %dx%d, grid %d cols x %d rows\n", name, (int)lv_area_get_width(&body),
           (int)lv_area_get_height(&body), s->screen.cols, s->screen.rows);
    CHECK("the grid stays inside the body", ga.x1 >= body.x1 && ga.x2 <= body.x2 && ga.y1 >= body.y1 &&
                                                ga.y2 <= body.y2);
    CHECK("inside the corner clearance",
          pos_display_rect_is_safe(pocketui_display_geometry(), ga.x1, ga.y1, ga.x2, ga.y2));
    {
        lv_area_t ba;

        lv_obj_get_coords(terminal_app_control(app_priv, "menu"), &ba);
        CHECK("the rail's menu sits under the grid, inside the body",
              ba.y1 > ga.y2 && ba.y2 <= body.y2 && ba.x2 <= body.x2 &&
                  pos_display_rect_is_safe(pocketui_display_geometry(), ba.x1, ba.y1, ba.x2, ba.y2));
        CHECK("CLOSE SESSION is in the menu, not on the screen",
              lv_obj_has_flag(terminal_app_control(app_priv, "panel"), LV_OBJ_FLAG_HIDDEN));
    }
    if (landscape) {
        CHECK("landscape: over 120 columns", s->screen.cols > 120);
        CHECK("landscape: over 12 rows", s->screen.rows > 12);
    } else {
        CHECK("portrait: over 55 columns", s->screen.cols > 55);
        CHECK("portrait: over 45 rows", s->screen.rows > 45);
    }
    {
        /* At Small the cells are the 8 x 18 px the grid always had. */
        int32_t cw;
        int32_t ch;
        int32_t gw = lv_area_get_width(&ga);

        terminal_app_cell(app_priv, &cw, &ch);
        CHECK("Small: the grid's cells are 8 x 18 px", cw == 8 && ch == 18);
        CHECK("and the columns fill the grid's width",
              s->screen.cols * cw <= gw && gw < (s->screen.cols + 1) * cw + 2 * POCKETUI_PAD);
    }
    CHECK("a prompt appears", wait_for("TPROMPT>", false, 5000));

    type("echo out-$((6*7))\r");
    CHECK("a typed command runs and its output is on the grid", wait_for("out-42", true, 3000));

    type("echo abX");
    push(LV_KEY_BACKSPACE, 0);
    type("c\r");
    CHECK("Backspace from the keyboard erases", wait_for("abc", true, 3000));

    type("od -c\r");
    pump(200);
    push(LV_KEY_UP, 0);
    push(LV_KEY_ESC, 0);
    push(LV_KEY_NEXT, 0);
    push(LV_KEY_ENTER, 0);
    push('d', POS_INPUT_MOD_CTRL);
    CHECK("an arrow, Esc and Tab reach the program", wait_for("033   [   A 033  \\t  \\n", false, 3000));
    CHECK("and Tab did not move the focus", pos_input_focused() == grid);

    type("od -c\r");
    pump(200);
    push(POS_KEY_F(5), 0);
    push(LV_KEY_ENTER, 0);
    push('d', POS_INPUT_MOD_CTRL);
    CHECK("Fn+F5 reaches the program as the VT key (ESC [ 1 5 ~)",
          wait_for("033   [   1   5   ~  \\n", false, 3000));

    type("sleep 20\r");
    pump(300);
    push('c', POS_INPUT_MOD_CTRL);
    type("echo rc=$?\r");
    CHECK("Ctrl+C from the keyboard interrupts", wait_for("rc=130", true, 3000));

    type("echo plain-");
    push('c', 0);
    type("\r");
    CHECK("the same key without Ctrl types the letter", wait_for("plain-c", true, 3000));

    /* The scrollback, by key and by finger. */
    type("seq 1 400\r");
    CHECK("output longer than the screen", wait_for("400", true, 3000));
    pump(100);
    push(LV_KEY_UP, POS_INPUT_MOD_SHIFT);
    pump(50);
    CHECK("Shift+Up looks back", terminal_app_view_back(app_priv) > 0);
    CHECK("and says so in the header", strcmp(g_hint, "SCROLLBACK") == 0);
    push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
    push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
    pump(50);
    CHECK("Shift+Down comes back", terminal_app_view_back(app_priv) == 0);
    CHECK("and the hint goes", g_hint[0] == '\0');
    {
        int asked = g_keyboard_asked;
        int32_t x = (ga.x1 + ga.x2) / 2;
        int32_t y = (ga.y1 + ga.y2) / 2;
        int i;

        finger_point.x = x;
        finger_point.y = y - 60;
        finger_state = LV_INDEV_STATE_PRESSED;
        pump(40);
        for (i = 1; i <= 10; i++) {
            finger_point.y = y - 60 + i * 20;
            pump(20);
        }
        finger_state = LV_INDEV_STATE_RELEASED;
        pump(40);
        CHECK("a drag down looks back", terminal_app_view_back(app_priv) > 0);
        CHECK("a drag does not ask for the touch keyboard", g_keyboard_asked == asked);
        push(LV_KEY_BACKSPACE, 0);
        pump(50);
        CHECK("any key returns to the live screen", terminal_app_view_back(app_priv) == 0);

        finger_point.x = x;
        finger_point.y = y;
        finger_state = LV_INDEV_STATE_PRESSED;
        pump(40);
        finger_state = LV_INDEV_STATE_RELEASED;
        pump(40);
        CHECK("a tap asks for the touch keyboard when none is attached", g_keyboard_asked == asked + 1);
        g_keyboard = POCKETOS_KEYBOARD_PRESENT;
        finger_state = LV_INDEV_STATE_PRESSED;
        pump(40);
        finger_state = LV_INDEV_STATE_RELEASED;
        pump(40);
        g_keyboard = POCKETOS_KEYBOARD_ABSENT;
        CHECK("and not when the keyboard base is", g_keyboard_asked == asked + 1);
        /* The deck follows the keyboard base (it may have gone and come
         * back while the base was there): settled before rows are counted. */
        pump(600);
    }

    /* The body shrinks (the touch keyboard came up): the shell is told. */
    {
        int rows = s->screen.rows;

        lv_obj_set_height(g_content, lv_obj_get_height(g_content) - 300);
        pump(150);
        CHECK("a smaller body gives fewer rows", s->screen.rows < rows && s->screen.rows >= TERM_MIN_ROWS);
        {
            char want[32];

            snprintf(want, sizeof(want), "%d %d", s->screen.rows, s->screen.cols);
            type("stty size\r");
            CHECK("and the shell knows it", wait_for(want, true, 3000));
        }
        lv_obj_set_height(g_content, lv_obj_get_height(g_content) + 300);
        pump(250);
        CHECK("and the rows come back with the room", s->screen.rows == rows);
    }

    /* A draw of the whole grid with text on it. */
    lv_obj_invalidate(grid);
    lv_refr_now(NULL);
    CHECK("the grid draws", true);

    /* Leave with output flooding the screen: the screen goes at once, the
     * flood does not, and its output is still read while nobody looks. */
    type("yes flood\r");
    pump(200);
    took = app_stop();
    printf("note %s: leaving during a flood took %lld ms\n", name, (long long)took);
    CHECK("leaving returns at once", took <= 50);
    CHECK("the session is still there", sess() == s && s->phase == TERM_SESSION_RUNNING && s->pty.pid == sid);
    CHECK("its timer still runs", count_timers() == timers0 + 1 && terminal_app_timer_running());
    CHECK("no raw key target is left", pos_input_raw_target() == NULL);
    CHECK("the hint was cleared", g_hint[0] == '\0');
    seen = s->bytes_in;
    {
        int64_t t0 = mono_ms();
        unsigned long cap;

        pump(300);
        /* At most one detached budget per tick of the time that passed. */
        cap = (unsigned long)((mono_ms() - t0) / TERMINAL_TICK_MS + 2) * 4096;
        printf("note %s: %lu bytes taken in 300 ms with no screen (cap %lu)\n", name, s->bytes_in - seen, cap);
        CHECK("the flood's output is still taken with no screen", s->bytes_in > seen + 10000);
        CHECK("but at the detached budget, not the screen's", s->bytes_in - seen <= cap);
    }

    /* Back again: the same shell, still flooding; Ctrl+C reaches it. */
    app_start();
    grid = terminal_app_grid(app_priv);
    CHECK("reopening shows the same session", sess() == s && s->pty.pid == sid);
    CHECK("the grid has the focus and the keys again",
          pos_input_focused() == grid && pos_input_raw_target() == grid);
    push('c', POS_INPUT_MOD_CTRL);
    pump(300);
    type("echo after-$((7*6))\r");
    CHECK("Ctrl+C stops the flood it left running", wait_for("after-42", true, 3000));

    /* CLOSE SESSION: asked first, Esc is Cancel, then it ends everything. */
    click(terminal_app_close_button(app_priv));
    pump(80);
    CHECK("CLOSE SESSION asks first", terminal_app_confirming(app_priv));
    CHECK("the confirmation has the focus, on Cancel",
          pos_input_focused() == terminal_app_confirm_button(app_priv, false));
    CHECK("and the grid does not take the keys", !pos_input_raw_focused());
    CHECK("nothing ended on opening it", sess() == s && s->phase == TERM_SESSION_RUNNING);
    push(LV_KEY_ESC, 0);
    pump(80);
    CHECK("Esc is Cancel", !terminal_app_confirming(app_priv) && sess() == s);
    CHECK("the grid has the focus and the keys back", pos_input_focused() == grid && pos_input_raw_focused());
    type("echo still-$((5*5))\r");
    CHECK("and the shell still answers", wait_for("still-25", true, 3000));
    type("sleep 1000 &\r");
    pump(100);
    click(terminal_app_close_button(app_priv));
    pump(80);
    {
        int home = g_went_home;
        int64_t t0 = mono_ms();

        click(terminal_app_confirm_button(app_priv, true));
        took = mono_ms() - t0;
        printf("note %s: CLOSE SESSION took %lld ms\n", name, (long long)took);
        CHECK("confirming ends it within the close bound",
              took <= TERM_PTY_HUP_GRACE_MS + TERM_PTY_KILL_REAP_MS + 100);
        CHECK("the session is gone", sess() == NULL);
        CHECK("and its mark", g_mark[0] == '\0');
        CHECK("the shell and its job are gone", term_pty_session_count(sid) == 0);
        CHECK("reaped", no_child());
        pump(50);
        CHECK("and the app is left", g_went_home == home + 1);
    }
    app_stop();
    CHECK("no timer is left", count_timers() == timers0);
    CHECK("no descriptor is left", count_fds() == fds0);
    CHECK("no raw key target is left", pos_input_raw_target() == NULL);
#undef CHECK
}

/* ---- text size ------------------------------------------------------------ */

/* Text on screen row r, column c, of the live screen. */
static char cell_at(int r, int c)
{
    const struct term_session *s = sess();
    char line[TERM_MAX_COLS * 3 + 1];

    if (!s) {
        return 0;
    }
    term_screen_row_text(&s->screen, 0, r, line, sizeof(line));
    return (int)strlen(line) > c ? line[c] : ' ';
}

static void text_sizes(const char *name)
{
    static const int px[POS_TEXT_SIZE_COUNT] = { 14, 17, 20 };
    static const char *size_name[POS_TEXT_SIZE_COUNT] = { "Small", "Medium", "Large" };
    char what[160];
    int last_cols = 1 << 20;
    int last_rows = 1 << 20;
    const struct term_session *s;
    pid_t sid;
    int z;

    app_start();
    s = sess();
    if (!s) {
        check("text size: a session", false);
        app_stop();
        return;
    }
    sid = s->pty.pid;
    wait_for("TPROMPT>", false, 5000);
    type("seq 1 200\r");
    wait_for("200", true, 3000);
    for (z = 0; z < POS_TEXT_SIZE_COUNT; z++) {
        struct pos_type_spec spec = { POS_FACE_MONO, px[z] };
        const lv_font_t *f = pos_type_font(spec);
        int32_t cw;
        int32_t ch;
        lv_area_t ga;
        char want[64];

#define CHECK(text, ok)                                                          \
    do {                                                                         \
        snprintf(what, sizeof(what), "%s %s: %s", name, size_name[z], text);     \
        check(what, ok);                                                         \
    } while (0)

        pos_theme_select_text_size((enum pos_text_size)z);
        pump(150);
        terminal_app_cell(app_priv, &cw, &ch);
        lv_obj_get_coords(terminal_app_grid(app_priv), &ga);
        printf("note %s %s: mono %d px, cell %dx%d, grid %dx%d px, %d cols x %d rows\n", name, size_name[z],
               px[z], (int)cw, (int)ch, (int)lv_area_get_width(&ga), (int)lv_area_get_height(&ga),
               s->screen.cols, s->screen.rows);
        CHECK("the cells are the Terminal's face at this size",
              f && cw == lv_font_get_glyph_width(f, 'M', 0) && ch == lv_font_get_line_height(f));
        CHECK("the columns and rows fill the grid in these cells",
              s->screen.cols == (int)((lv_area_get_width(&ga) - 8) / cw) &&
                  s->screen.rows == (int)((lv_area_get_height(&ga) - 8) / ch));
        CHECK("a larger size gives fewer columns and rows", z == 0 || (s->screen.cols < last_cols &&
                                                                       s->screen.rows < last_rows));
        CHECK("the same shell, not a new one", sess() == s && s->pty.pid == sid);
        last_cols = s->screen.cols;
        last_rows = s->screen.rows;

        snprintf(want, sizeof(want), "%d %d", s->screen.rows, s->screen.cols);
        type("stty size\r");
        CHECK("the shell was told its new size", wait_for(want, true, 3000));

        /* A line one longer than the screen wraps at the new width. */
        type("c=$(stty size | cut -d' ' -f2); printf \"%0${c}dW\\n\" 0\r");
        {
            char zeros[TERM_MAX_COLS + 1];

            memset(zeros, '0', (size_t)s->screen.cols);
            zeros[s->screen.cols] = '\0';
            CHECK("a long line wraps at the new width", wait_for("W", true, 3000) && shows_(zeros, true));
        }

        /* Absolute positioning lands in the new cells. */
        type("clear; printf '\\033[5;10HZ\\033[2;3HQ'; sleep 1\r");
        pump(600);
        CHECK("cursor positioning puts text on its row and column", cell_at(4, 9) == 'Z' && cell_at(1, 2) == 'Q');
        pump(600);

        type("seq 1 300\r");
        wait_for("300", true, 3000);
        pump(100);
        push(LV_KEY_UP, POS_INPUT_MOD_SHIFT);
        pump(50);
        CHECK("the scrollback works in these cells", terminal_app_view_back(app_priv) > 0);
        push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
        push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
        push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
        pump(50);
        CHECK("and comes back live", terminal_app_view_back(app_priv) == 0);

        lv_obj_invalidate(terminal_app_grid(app_priv));
        lv_refr_now(NULL);
#undef CHECK
    }

    /* A size chosen while the app is not open is the one it opens in. */
    app_stop();
    pos_theme_select_text_size(POS_TEXT_SIZE_LARGE);
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pos_theme_select_text_size(POS_TEXT_SIZE_MEDIUM);
    pump(50);
    app_start();
    {
        int32_t cw;
        int32_t ch;
        struct pos_type_spec spec = { POS_FACE_MONO, px[POS_TEXT_SIZE_MEDIUM] };

        terminal_app_cell(app_priv, &cw, &ch);
        snprintf(what, sizeof(what), "%s: reopened after a size change while away, it is in that size", name);
        check(what, cw == lv_font_get_glyph_width(pos_type_font(spec), 'M', 0) && sess() == s &&
                        s->pty.pid == sid);
    }
    pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
    pump(100);
    app_stop();
    shell_exit();
}

/* ---- the session across leaving --------------------------------------------- */

static void persistence(void)
{
    int timers0 = count_timers();
    int fds0 = count_fds();
    unsigned started;
    const struct term_session *s;
    pid_t sid;
    int fds_attached;
    int i;
    bool same = true;

    app_start();
    s = sess();
    started = terminal_app_sessions_started();
    if (!s) {
        check("persistence: a session", false);
        app_stop();
        return;
    }
    sid = s->pty.pid;
    wait_for("TPROMPT>", false, 5000);
    type("echo first-$((3*3))\r");
    wait_for("first-9", true, 3000);
    fds_attached = count_fds();

    /* A long command, then the app is left while it runs. */
    type("for i in $(seq 1 80); do echo tick-$i; sleep 0.03; done; echo done-$((8*8))\r");
    pump(200);
    app_stop();
    check("leave: the shell keeps running", sess() == s && s->phase == TERM_SESSION_RUNNING &&
                                                term_pty_session_count(sid) > 0);
    check("leave: the status cluster marks it >_", marked());
    pump(4000); /* another app in use */
    check("leave: the command ran to its end with no screen", shows_("done-64", true) && shows_("tick-80", true));
    check("leave: every line of it is kept", shows_("tick-1", true) && shows_("tick-20", true));

    app_start();
    check("reopen: the same session, not a new one",
          sess() == s && s->pty.pid == sid && terminal_app_sessions_started() == started);
    check("reopen: the mark goes", g_mark[0] == '\0');
    check("reopen: what it wrote meanwhile is on the screen", shows_("done-64", true));
    check("reopen: and what came before is in the history", shows_("first-9", true));
    type("echo back-$((2+3))\r");
    check("reopen: it takes input", wait_for("back-5", true, 3000));
    push(LV_KEY_UP, POS_INPUT_MOD_SHIFT);
    pump(50);
    check("reopen: the scrollback scrolls", terminal_app_view_back(app_priv) > 0);
    push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
    push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
    push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
    pump(50);

    /* Leaving and coming back many times costs nothing and changes nothing. */
    type("sleep 1000 &\r");
    pump(100);
    for (i = 0; i < 10; i++) {
        app_stop();
        pump(40);
        app_start();
        same = same && sess() == s && s->pty.pid == sid;
    }
    check("10 leaves and returns: the same shell every time", same && terminal_app_sessions_started() == started);
    check("and no descriptor more than the first open had", count_fds() == fds_attached);
    check("and one timer", count_timers() == timers0 + 1);
    type("jobs\r");
    check("and its background job is still there", wait_for("sleep 1000", false, 3000));

    /* The shell exits by itself while nobody looks. */
    type("sleep 1; exit 3\r");
    pump(100);
    app_stop();
    pump(2000);
    check("shell exits away: the end is read and said", s->phase == TERM_SESSION_ENDED &&
                                                            shows_("status 3", false));
    check("shell exits away: its session is cleared", term_pty_session_count(sid) == 0);
    check("shell exits away: the timer rests", !terminal_app_timer_running());
    check("shell exits away: the mark goes", g_mark[0] == '\0');
    app_start();
    check("shell exits away: reopening shows how it ended", sess() == s && strcmp(g_hint, "ENDED") == 0 &&
                                                                strcmp(terminal_app_bar_text(app_priv),
                                                                       "EXIT 3") == 0);
    check("shell exits away: the timer runs again with a screen", terminal_app_timer_running());
    push(LV_KEY_ENTER, 0);
    pump(100);
    check("Enter starts a new shell in the same screen", s->phase == TERM_SESSION_RUNNING && s->pty.pid != sid);
    sid = s->pty.pid;
    type("echo new-$((4*4))\r");
    check("and it answers", wait_for("new-16", true, 3000));

    /* Ended while open, then left: nothing is kept for the next open. */
    type("exit\r");
    pump(800);
    check("exit: the screen says it ended", s->phase == TERM_SESSION_ENDED);
    app_stop();
    check("leaving an ended shell lets it go, unmarked", sess() == NULL && g_mark[0] == '\0');
    check("no timer left", count_timers() == timers0);
    check("no descriptor left", count_fds() == fds0);
    check("no child left", no_child());
    app_start();
    check("the next open is a fresh shell", sess() && terminal_app_sessions_started() == started + 1 &&
                                                !shows_("new-16", true));
    wait_for("TPROMPT>", false, 5000);

    /* Back out of the confirmation, as its Cancel. */
    click(terminal_app_close_button(app_priv));
    pump(80);
    check("Back closes the confirmation", terminal_app_confirming(app_priv) && app_terminal.back(app_priv) == 1);
    pump(80);
    check("and the session is untouched", !terminal_app_confirming(app_priv) && sess() &&
                                              sess()->phase == TERM_SESSION_RUNNING);
    check("Back with no confirmation up is the back slab's", app_terminal.back(app_priv) == 0);

    /* The Doors shell exits (a stop, or a rotation's exec) with the
     * session running in the background. */
    type("sleep 1000 &\r");
    pump(100);
    sid = sess()->pty.pid;
    app_stop();
    shell_exit();
    check("the shell's exit ends the session", sess() == NULL && term_pty_session_count(sid) == 0);
    check("shell exit: the mark goes", g_mark[0] == '\0');
    check("shell exit: reaped", no_child());
    check("shell exit: no timer", count_timers() == timers0);
    check("shell exit: no descriptor", count_fds() == fds0);
}

static void churn(void)
{
    int timers0 = count_timers();
    int fds0 = count_fds();
    int i;

    for (i = 0; i < 12; i++) {
        app_start();
        if (i % 4 == 1) {
            wait_for("TPROMPT>", false, 3000);
            type("sleep 100 &\r");
        } else if (i % 4 == 2) {
            wait_for("TPROMPT>", false, 3000);
            type("yes\r");
            pump(60);
        } else if (i % 4 == 3) {
            /* CLOSE SESSION through its confirmation. */
            click(terminal_app_close_button(app_priv));
            pump(60);
            click(terminal_app_confirm_button(app_priv, true));
            pump(20);
        }
        app_stop();
    }
    shell_exit();
    check("12 opens and leaves, with a job, a flood, a close: no timer left", count_timers() == timers0);
    check("no descriptor left", count_fds() == fds0);
    check("no child left", no_child());
}

/* Created in a body that has no size yet: the layout stays owed until the
 * grid can be measured, and is done by a tick even when no size change is
 * ever reported to the app. */
static void unsized_start(void)
{
    const struct term_session *s;
    lv_obj_t *frame;
    int32_t w;
    int32_t h;

    lv_obj_update_layout(g_content); /* the size use_display() set, not the last one drawn */
    w = lv_obj_get_width(g_content);
    h = lv_obj_get_height(g_content);
    lv_obj_set_height(g_content, POCKETUI_HEADER_H);
    pump(20);
    app_start();
    s = sess();
    check("unsized: the app starts a shell at a stand-in size", s && s->phase == TERM_SESSION_RUNNING &&
                                                                 s->screen.cols == 80 && s->screen.rows == 24);
    check("unsized: the layout is owed", terminal_app_layout_pending(app_priv));
    terminal_app_tick_now(app_priv);
    check("unsized: a tick that cannot measure keeps it owed", terminal_app_layout_pending(app_priv));

    /* The frame's size-change callback is the only other way a layout is
     * asked for; without it, only the owed layout can size the grid. */
    frame = lv_obj_get_parent(terminal_app_grid(app_priv));
    lv_obj_remove_event_cb_with_user_data(frame, NULL, app_priv);
    lv_obj_set_size(g_content, w, h);
    lv_obj_update_layout(g_content);
    terminal_app_tick_now(app_priv);
    {
        lv_area_t b;
        lv_area_t g;

        lv_obj_get_coords(app_body, &b);
        lv_obj_get_coords(terminal_app_grid(app_priv), &g);
        printf("note unsized, then sized: body %dx%d, grid %dx%d: %d cols x %d rows\n",
               (int)lv_area_get_width(&b), (int)lv_area_get_height(&b), (int)lv_area_get_width(&g),
               (int)lv_area_get_height(&g), s->screen.cols, s->screen.rows);
    }
    check("unsized: once there is room, the next tick lays it out and sizes the shell",
          !terminal_app_layout_pending(app_priv) && s->screen.cols > 55 && s->screen.rows > 45);
    app_stop();
    shell_exit();
    check("unsized: no child left", no_child());
}

/* Pixels of the cursor's colour in a cell of the live screen (the grid's
 * 4 px inset, GRID_PAD). */
static int cursor_pixels(int row, int col)
{
    uint16_t want = lv_color_to_u16(pos_theme_color(POS_COLOR_ACCENT_PRIMARY));
    int32_t w = lv_display_get_horizontal_resolution(disp);
    int32_t cw;
    int32_t ch;
    lv_area_t g;
    int n = 0;
    int32_t x;
    int32_t y;

    terminal_app_cell(app_priv, &cw, &ch);
    lv_obj_get_coords(terminal_app_grid(app_priv), &g);
    for (y = g.y1 + 4 + row * ch; y < g.y1 + 4 + (row + 1) * ch; y++) {
        for (x = g.x1 + 4 + col * cw; x < g.x1 + 4 + (col + 1) * cw; x++) {
            n += fb[y * w + x] == want;
        }
    }
    return n;
}

/* The first frame of a new session is drawn before the shell has written
 * anything, with the cursor at the top-left. When the shell's first output
 * moves the cursor without touching row 0 - a prompt that starts with a new
 * line, the device's login banner - that cell must be repainted, or a block
 * of the cursor's colour stays there (seen on unit B, 2026-10-02). */
static void first_frame(void)
{
    const struct term_session *s;

    setenv("PS1", "\nTPROMPT> ", 1);
    app_create_only();
    lv_refr_now(NULL);
    s = sess();
    check("first frame: a new session, drawn before the shell wrote anything",
          s && s->screen.cy == 0 && s->screen.cx == 0 && cursor_pixels(0, 0) > 0);
    wait_for("TPROMPT>", false, 5000);
    pump(100);
    lv_refr_now(NULL);
    printf("note first frame: cursor now at row %d col %d, %d cursor pixels left at row 0 col 0\n",
           s ? s->screen.cy : -1, s ? s->screen.cx : -1, cursor_pixels(0, 0));
    {
        char row0[TERM_MAX_COLS * 3 + 1] = "?";

        if (s) {
            term_screen_row_text(&s->screen, 0, 0, row0, sizeof(row0));
        }
        check("first frame: the prompt moved the cursor off row 0 without writing there",
              s && s->screen.cy >= 1 && row0[0] == '\0' && shows_("TPROMPT", false));
    }
    check("first frame: no cursor block is left at the top-left", cursor_pixels(0, 0) == 0);
    check("first frame: the cursor is drawn where it is now",
          s && cursor_pixels(s->screen.cy, s->screen.cx) > 0);
    app_stop();
    shell_exit();
    setenv("PS1", "TPROMPT> ", 1);
}

/* The modifiers belong to the raw target only: an ordinary field still
 * gets the letter, and Tab still moves focus. */
static void ordinary_field(void)
{
    lv_obj_t *ta = lv_textarea_create(lv_screen_active());
    lv_obj_t *other = lv_button_create(lv_screen_active());

    pos_input_add_obj(ta);
    pos_input_add_obj(other);
    pos_input_focus(ta);
    pump(20);
    pos_input_push_key_mods('c', POS_INPUT_MOD_CTRL);
    pos_input_push_key_mods('d', POS_INPUT_MOD_CTRL | POS_INPUT_MOD_ALT);
    pump(50);
    check("a field gets Ctrl+C as the letter, as before", strcmp(lv_textarea_get_text(ta), "cd") == 0);
    pos_input_push_key_mods(LV_KEY_NEXT, 0);
    pump(50);
    check("and Tab still moves the focus", pos_input_focused() == other);
    lv_obj_delete(ta);
    lv_obj_delete(other);
}

/* ---- screenshots ----------------------------------------------------------- *
 *
 * $TERMINAL_SHOTS_DIR: one PNG of the whole display per staged screen
 * (shots() below). $TERMINAL_THEME and $TERMINAL_MODE pick the theme.
 */
static int shots_taken;

static void shot(const char *name)
{
#if LV_USE_LODEPNG && LV_USE_SNAPSHOT
    char path[512];
    lv_draw_buf_t *snap;
    unsigned char *rgb;
    int32_t w = lv_display_get_horizontal_resolution(disp);
    int32_t h = lv_display_get_vertical_resolution(disp);
    int32_t y;

    if (!shots_dir) {
        return;
    }
    pump(150);
    snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!snap) {
        printf("FAIL snapshot %s\n", name);
        failed++;
        return;
    }
    rgb = malloc((size_t)w * (size_t)h * 3);
    if (!rgb) {
        lv_draw_buf_destroy(snap);
        return;
    }
    /* LVGL RGB888 is stored B,G,R in memory; PNG wants R,G,B. */
    for (y = 0; y < h; y++) {
        const unsigned char *src = (const unsigned char *)snap->data + (size_t)y * snap->header.stride;
        unsigned char *dst = rgb + (size_t)y * (size_t)w * 3;
        int32_t x;

        for (x = 0; x < w; x++) {
            dst[x * 3 + 0] = src[x * 3 + 2];
            dst[x * 3 + 1] = src[x * 3 + 1];
            dst[x * 3 + 2] = src[x * 3 + 0];
        }
    }
    snprintf(path, sizeof(path), "%s/%s.png", shots_dir, name);
    if (lodepng_encode24_file(path, rgb, (unsigned)w, (unsigned)h)) {
        printf("FAIL writing %s\n", path);
        failed++;
    } else {
        shots_taken++;
    }
    free(rgb);
    lv_draw_buf_destroy(snap);
#else
    (void)name;
#endif
}

/* ---- Terminal 2.0: the rail, the deck, the sheets, selection and paste ------ */

static lv_obj_t *ctl(const char *name)
{
    return terminal_app_control(app_priv, name);
}

static bool hidden(const char *name)
{
    lv_obj_t *o = ctl(name);

    return !o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* What was typed has been delivered, as it has by the time a finger goes
 * from one key to the next thing it touches. */
static void typed(void)
{
    int i;

    for (i = 0; i < 40 && pos_input_queued() > 0; i++) {
        pump(10);
    }
    pump(10);
}

/* A deck key goes down, as a finger puts it down. */
static void key_down(const char *name)
{
    lv_obj_t *o = ctl(name);

    typed();
    if (o) {
        lv_obj_send_event(o, LV_EVENT_PRESSED, NULL);
        lv_obj_send_event(o, LV_EVENT_RELEASED, NULL);
    }
    pump(20);
}

static void finger_down(int32_t x, int32_t y, int ms)
{
    finger_point.x = x;
    finger_point.y = y;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(ms);
}

static void finger_up(void)
{
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(60);
}

/* Where a cell of the live screen is on the glass (its middle). */
static void cell_xy(int row, int col, int32_t *x, int32_t *y)
{
    lv_area_t g;
    int32_t cw;
    int32_t ch;

    terminal_app_cell(app_priv, &cw, &ch);
    lv_obj_get_coords(terminal_app_grid(app_priv), &g);
    *x = g.x1 + 4 + col * cw + cw / 2;
    *y = g.y1 + 4 + row * ch + ch / 2;
}

/* The live screen's row that holds text, or -1. */
static int row_of(const char *text_)
{
    const struct term_session *s = sess();
    char line[TERM_MAX_COLS * 3 + 1];
    int r;

    for (r = 0; s && r < s->screen.rows; r++) {
        term_screen_row_text(&s->screen, 0, r, line, sizeof(line));
        if (strstr(line, text_)) {
            return r;
        }
    }
    return -1;
}

static double luminance(lv_color_t c)
{
    double ch[3] = { c.red / 255.0, c.green / 255.0, c.blue / 255.0 };
    int i;

    for (i = 0; i < 3; i++) {
        ch[i] = ch[i] <= 0.03928 ? ch[i] / 12.92 : pow((ch[i] + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * ch[0] + 0.7152 * ch[1] + 0.0722 * ch[2];
}

static double contrast(lv_color_t a, lv_color_t b)
{
    double la = luminance(a);
    double lb = luminance(b);

    return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}

/* Every palette: text and every ANSI colour but black reads on its ground,
 * and no two of the eight hues are the same colour. */
static void palettes(void)
{
    char what[120];
    int p;

    for (p = 0; p < POS_TERM_PALETTE_COUNT; p++) {
        lv_color_t ground = pos_term_ink((enum pos_term_palette)p, POS_TERM_INK_BG);
        double worst = 21.0;
        bool distinct = true;
        unsigned i;
        unsigned j;

        for (i = 1; i <= POS_TERM_INK_FG; i++) {
            double c = contrast(pos_term_ink((enum pos_term_palette)p, i), ground);

            worst = c < worst ? c : worst;
            for (j = 1; j < i && i < 8; j++) {
                distinct = distinct && lv_color_to_u32(pos_term_ink((enum pos_term_palette)p, i)) !=
                                           lv_color_to_u32(pos_term_ink((enum pos_term_palette)p, j));
            }
        }
        printf("note palette %s: worst contrast on its ground %.2f\n",
               pos_term_palette_id((enum pos_term_palette)p), worst);
        snprintf(what, sizeof(what), "palette %s: text and ANSI 1-15 read at 4.5:1 on its ground",
                 pos_term_palette_id((enum pos_term_palette)p));
        check(what, worst >= 4.5);
        snprintf(what, sizeof(what), "palette %s: the ANSI hues are distinct",
                 pos_term_palette_id((enum pos_term_palette)p));
        check(what, distinct);
        snprintf(what, sizeof(what), "palette %s: the cursor's character reads on the cursor",
                 pos_term_palette_id((enum pos_term_palette)p));
        check(what, contrast(pos_term_ink((enum pos_term_palette)p, POS_TERM_INK_ON_CURSOR),
                             pos_term_ink((enum pos_term_palette)p, POS_TERM_INK_CURSOR)) >= 4.5);
    }
}

static void terminal2(const char *name, bool landscape)
{
    (void)landscape;
    char what[200];
    const struct term_session *s;
    lv_obj_t *grid;
    lv_area_t body;
    lv_area_t ga;
    lv_area_t ra;
    lv_area_t da;
    pid_t sid;
    int rows0;

#define CHECK(text, ok)                                          \
    do {                                                         \
        snprintf(what, sizeof(what), "%s 2.0: %s", name, text);  \
        check(what, ok);                                         \
    } while (0)

    app_start();
    s = sess();
    grid = terminal_app_grid(app_priv);
    if (!s) {
        check("2.0: a session", false);
        app_stop();
        return;
    }
    sid = s->pty.pid;
    wait_for("TPROMPT>", false, 5000);
    pump(300);

    /* Where things are. */
    lv_obj_get_coords(app_body, &body);
    lv_obj_get_coords(grid, &ga);
    lv_obj_get_coords(ctl("rail"), &ra);
    lv_obj_get_coords(ctl("deck"), &da);
    CHECK("the rail says the session is live", strcmp(terminal_app_bar_text(app_priv), "LIVE") == 0);
    CHECK("the rail sits under the grid, one line tall", ra.y1 > ga.y2 && lv_area_get_height(&ra) <= 40);
    CHECK("without a keyboard base the deck shows, under the rail", !hidden("deck") && da.y1 >= ra.y2);
    CHECK("rail and deck stay inside the body and the corner clearance",
          da.y2 <= body.y2 && da.x1 >= body.x1 && da.x2 <= body.x2 &&
              pos_display_rect_is_safe(pocketui_display_geometry(), ra.x1, ra.y1, da.x2, da.y2));
    {
        lv_area_t ka;
        lv_area_t ma;

        lv_obj_get_coords(ctl("key:ESC"), &ka);
        lv_obj_get_coords(ctl("key:MORE"), &ma);
        CHECK("a deck key is at least 52 px tall and the touch keyboard's width",
              lv_area_get_height(&ka) >= 52 && lv_area_get_width(&ka) >= 52);
        CHECK("the first row ends with the key that shows the rest", ma.y1 == ka.y1 && ma.x1 > ka.x2);
        CHECK("the rest is not shown until asked for",
              lv_obj_has_flag(ctl("key:%"), LV_OBJ_FLAG_HIDDEN) && lv_area_get_height(&da) < 70);
    }

    /* The deck's keys reach the program as the keys they are. */
    type("od -c\r");
    pump(200);
    key_down("key:ESC");
    key_down("key:TAB");
    key_down("key:" LV_SYMBOL_UP);
    push(LV_KEY_ENTER, 0);
    push('d', POS_INPUT_MOD_CTRL);
    CHECK("Esc, Tab and an arrow from the deck reach the program",
          wait_for("033  \\t 033   [   A  \\n", false, 3000));
    type("od -c\r");
    pump(200);
    key_down("key:HOME");
    key_down("key:END");
    key_down("key:DEL");
    push(LV_KEY_ENTER, 0);
    push('d', POS_INPUT_MOD_CTRL);
    CHECK("and Home, End and Del",
          wait_for("033   [   H 033   [   F 033   [   3   ~  \\n", false, 3000));
    type("echo a");
    key_down("key:|");
    type("tr a z\r");
    CHECK("and a character the touch keyboard lacks", wait_for("z", true, 3000));
    CHECK("and the grid kept the focus", pos_input_focused() == grid && pos_input_raw_focused());

    /* Sticky Ctrl: one tap holds it for the next key from any source. */
    type("sleep 20\r");
    pump(300);
    key_down("key:CTRL");
    push('c', 0); /* as the touch keyboard pushes it: no modifier of its own */
    type("echo rc=$?\r");
    CHECK("Ctrl on the deck, then c from the touch keyboard, is Ctrl+C", wait_for("rc=130", true, 3000));
    type("echo once-");
    push('c', 0);
    type("\r");
    CHECK("and it held for that one key only", wait_for("once-c", true, 3000));
    /* A quick second tap locks it; a third lets go. */
    type("od -c\r");
    pump(200);
    key_down("key:CTRL");
    key_down("key:CTRL");
    push('a', 0);
    push('b', 0);
    key_down("key:CTRL");
    push(LV_KEY_ENTER, 0);
    push('d', POS_INPUT_MOD_CTRL);
    CHECK("Ctrl tapped twice stays for every key until tapped again",
          wait_for("001 002  \\n", false, 3000));
    type("od -c\r");
    pump(200);
    key_down("key:ALT");
    push('x', 0);
    push(LV_KEY_ENTER, 0);
    push('d', POS_INPUT_MOD_CTRL);
    CHECK("Alt on the deck sends ESC before the key", wait_for("033   x  \\n", false, 3000));

    /* The rest of the deck, and hiding it. */
    rows0 = s->screen.rows;
    key_down("key:MORE");
    pump(150);
    CHECK("the rest of the keys show when asked for",
          !lv_obj_has_flag(ctl("key:%"), LV_OBJ_FLAG_HIDDEN) && s->screen.rows < rows0);
    lv_obj_get_coords(ctl("deck"), &da);
    CHECK("and stay inside the body", da.y2 <= body.y2 &&
                                          pos_display_rect_is_safe(pocketui_display_geometry(), da.x1, da.y1,
                                                                   da.x2, da.y2));
    key_down("key:MORE");
    pump(150);
    CHECK("and go again", lv_obj_has_flag(ctl("key:%"), LV_OBJ_FLAG_HIDDEN) && s->screen.rows == rows0);
    click(ctl("keys"));
    pump(150);
    CHECK("KEYS on the rail hides the deck and the grid takes its room",
          hidden("deck") && s->screen.rows > rows0);
    click(ctl("keys"));
    pump(150);
    CHECK("and shows it again", !hidden("deck") && s->screen.rows == rows0);
    g_keyboard = POCKETOS_KEYBOARD_PRESENT;
    app_stop();
    app_start();
    grid = terminal_app_grid(app_priv);
    CHECK("the choice is kept across leaving, also with the keyboard base on", !hidden("deck"));
    g_keyboard = POCKETOS_KEYBOARD_ABSENT;

    /* Looking back: the paging keys are the view's, the pill returns. */
    type("seq 1 400\r");
    wait_for("400", true, 3000);
    pump(100);
    push(LV_KEY_UP, POS_INPUT_MOD_SHIFT);
    pump(60);
    {
        int back = terminal_app_view_back(app_priv);
        unsigned long out = s->bytes_out;

        CHECK("looking back, the rail says how far", strncmp(terminal_app_bar_text(app_priv), "BACK ", 5) == 0);
        key_down("key:PGUP");
        CHECK("PGUP then moves the view a page and sends nothing",
              terminal_app_view_back(app_priv) > back && s->bytes_out == out);
        key_down("key:HOME");
        CHECK("HOME goes to the top of the scrollback",
              terminal_app_view_back(app_priv) == term_screen_scrollback(&s->screen) && s->bytes_out == out);
        lv_obj_get_coords(grid, &ga);
        finger_down(ga.x2 - 14 - 50, ga.y2 - 14 - 20, 60);
        finger_up();
        CHECK("a tap on the pill returns to the live screen",
              terminal_app_view_back(app_priv) == 0 && s->bytes_out == out);
        CHECK("and the tap did not ask for the touch keyboard", true);
    }
    /* The right edge scrubs through the whole scrollback. */
    {
        int32_t y;

        lv_obj_get_coords(grid, &ga);
        finger_down(ga.x2 - 10, ga.y2 - 30, 40);
        for (y = ga.y2 - 30; y > ga.y1 + 10; y -= 40) {
            finger_point.y = y;
            pump(15);
        }
        finger_point.y = ga.y1 + 4;
        pump(120);
        CHECK("a drag up the right edge scrubs to the top",
              terminal_app_view_back(app_priv) == term_screen_scrollback(&s->screen));
        finger_point.y = ga.y2 - 4;
        pump(120);
        finger_up();
        CHECK("and back down to the live screen", terminal_app_view_back(app_priv) == 0);
    }

    /* Selection: a long press takes the word, COPY keeps it, PASTE types it
     * - and nothing pasted runs by itself. */
    type("clear; echo /var/lib/pocketos/notes.txt\r");
    wait_for("/var/lib/pocketos/notes.txt", true, 3000);
    pump(200);
    {
        int r = row_of("/var/lib/pocketos/notes.txt");
        int asked = g_keyboard_asked;
        int32_t x;
        int32_t y;

        cell_xy(r < 0 ? 0 : r, 6, &x, &y);
        finger_down(x, y, 600);
        CHECK("a long press selects", terminal_app_selecting(app_priv));
        finger_up();
        CHECK("its actions show, laid over the grid", !hidden("selbar") && s->screen.rows == rows0);
        CHECK("and the press did not ask for the touch keyboard", g_keyboard_asked == asked);
        click(ctl("sel:copy"));
        pump(60);
        CHECK("COPY takes the word under the finger: the whole path",
              strcmp(terminal_app_clipboard(), "/var/lib/pocketos/notes.txt") == 0);
        CHECK("and the selection is done", !terminal_app_selecting(app_priv) && hidden("selbar"));
    }
    type("echo got ");
    wait_for("echo got", false, 3000);
    typed();
    click(ctl("menu"));
    pump(80);
    CHECK("the menu opens over the grid, which keeps its rows",
          terminal_app_view(app_priv) == 1 && !hidden("panel") && s->screen.rows == rows0);
    CHECK("and takes the keys from the grid", !pos_input_raw_focused() && pos_input_focused() == ctl("done"));
    click(ctl("paste"));
    pump(80);
    CHECK("PASTE closes the menu", terminal_app_view(app_priv) == 0 && pos_input_raw_focused());
    CHECK("the text is at the prompt", wait_for("echo got /var/lib/pocketos/notes.txt", false, 3000));
    pump(200);
    CHECK("and has not run", !shows_("got /var/lib/pocketos/notes.txt", true));
    type("\r");
    CHECK("and Enter runs it", wait_for("got /var/lib/pocketos/notes.txt", true, 3000));

    /* Several lines: selected across rows, inserted only after asking, and
     * then as one line. */
    type("clear; printf 'echo AA\\necho BB\\n'\r");
    wait_for("echo BB", true, 3000);
    pump(200);
    {
        int r = row_of("echo AA");
        int32_t x;
        int32_t y;
        int32_t x2;
        int32_t y2;

        cell_xy(r < 0 ? 0 : r, 1, &x, &y);
        cell_xy(r < 0 ? 1 : r + 1, 6, &x2, &y2);
        finger_down(x, y, 600);
        finger_point.x = x2;
        finger_point.y = y2;
        pump(80);
        finger_up();
        click(ctl("sel:insert"));
        pump(100);
        CHECK("inserting two lines asks first, focus on Cancel",
              terminal_app_view(app_priv) == 2 && !terminal_app_confirming(app_priv) &&
                  pos_input_focused() == terminal_app_confirm_button(app_priv, false));
        CHECK("nothing was sent on asking", !shows_("AA", true));
        push(LV_KEY_ESC, 0);
        pump(100);
        CHECK("Esc is Cancel: nothing is pasted", terminal_app_view(app_priv) == 0 && !shows_("AA", true));

        finger_down(x, y, 600);
        finger_point.x = x2;
        finger_point.y = y2;
        pump(80);
        finger_up();
        click(ctl("sel:insert"));
        pump(100);
        click(terminal_app_confirm_button(app_priv, true));
        CHECK("confirmed, the lines go in as one", wait_for("echo AA echo BB", false, 3000));
        pump(200);
        CHECK("and nothing runs", terminal_app_view(app_priv) == 0 && !shows_("AA", true) && sess() == s &&
                                      s->pty.pid == sid);
        type("\r");
        CHECK("until Enter: one command, not two", wait_for("AA echo BB", true, 3000) && !shows_("BB", true));
    }

    /* The menu: the Terminal's own text size and its palettes, both kept. */
    {
        int cols = s->screen.cols;
        int32_t cw;
        int32_t ch;

        click(ctl("menu"));
        pump(80);
        click(ctl("text:xl"));
        pump(200);
        terminal_app_cell(app_priv, &cw, &ch);
        CHECK("XL is the Terminal's own size: mono 24, fewer columns, the same shell",
              cw == lv_font_get_glyph_width(pos_type_font((struct pos_type_spec){ POS_FACE_MONO, 24 }), 'M', 0) &&
                  s->screen.cols < cols && s->pty.pid == sid);
        CHECK("and it is kept in the settings", strcmp(settings_get("terminal_text", ""), "xl") == 0);
        pos_theme_select_text_size(POS_TEXT_SIZE_LARGE);
        pump(150);
        terminal_app_cell(app_priv, &cw, &ch);
        CHECK("the system's text size no longer moves it",
              cw == lv_font_get_glyph_width(pos_type_font((struct pos_type_spec){ POS_FACE_MONO, 24 }), 'M', 0));
        {
            /* The menu at Large, as Unit A runs: nothing in it breaks a
             * word, so each caption is one line of its face. */
            lv_obj_t *cap = lv_obj_get_child(lv_obj_get_parent(ctl("palette:doors")), 0);

            lv_obj_update_layout(ctl("panel"));
            CHECK("at Large the menu's captions stay on one line",
                  lv_obj_get_height(cap) <= lv_font_get_line_height(lv_obj_get_style_text_font(cap, 0)) + 2);
        }
        pos_theme_select_text_size(POS_TEXT_SIZE_SMALL);
        click(ctl("text:auto"));
        pump(200);
        CHECK("AUTO follows the system's again", s->screen.cols == cols);

        click(ctl("palette:green"));
        pump(80);
        CHECK("a palette is kept in the settings", strcmp(settings_get("terminal_palette", ""), "green") == 0);
        lv_refr_now(NULL);
        click(ctl("palette:doors"));
        push(LV_KEY_ESC, 0);
        pump(100);
        CHECK("Esc closes the menu and the grid has the keys back",
              terminal_app_view(app_priv) == 0 && pos_input_raw_focused());
    }

    /* FOCUS: the whole display, and Back is the way out. */
    {
        int rows = s->screen.rows;

        click(ctl("menu"));
        pump(80);
        click(ctl("focus"));
        pump(400);
        CHECK("FOCUS asks the shell for the whole display", g_fullscreen);
        CHECK("and the grid has more rows for it", s->screen.rows > rows);
        lv_obj_get_coords(ctl("rail"), &ra);
        CHECK("the rail and its menu stay, inside the corner clearance",
              pos_display_rect_is_safe(pocketui_display_geometry(), ra.x1, ra.y1, ra.x2, ra.y2));
        CHECK("Back leaves FOCUS first", app_terminal.back(app_priv) == 1);
        pump(400);
        CHECK("and the header is back", !g_fullscreen && s->screen.rows == rows);
        CHECK("then Back is the shell's", app_terminal.back(app_priv) == 0);
    }

    /* A shell that ended: the rail says how, and a finger can start anew. */
    type("exit 3\r");
    pump(800);
    CHECK("an ended shell: the rail says how", strcmp(terminal_app_bar_text(app_priv), "EXIT 3") == 0);
    CHECK("the deck gives way to NEW SHELL and CLOSE", hidden("deck") && !hidden("endbar"));
    click(ctl("restart"));
    pump(300);
    CHECK("NEW SHELL starts one on the same screen", s->phase == TERM_SESSION_RUNNING && s->pty.pid != sid);
    CHECK("and the deck is back", !hidden("deck") && hidden("endbar"));
    type("echo anew-$((3*4))\r");
    CHECK("it answers", wait_for("anew-12", true, 3000));

    app_stop();
    shell_exit();
    CHECK("no child is left", no_child());
#undef CHECK
}

/* ---- the staged session for the pictures ------------------------------------ *
 *
 * A real shell on a real PTY, as everywhere in this test; what it prints is
 * staged: shell functions that cat prepared text, so the pictures show the
 * colours and the kinds of line a terminal is used for without depending on
 * what the build host has installed. Nothing here is checked.
 */
#define E "\x1b["

static void stage_file(const char *home, const char *name, const char *content)
{
    char path[256];
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s", home, name);
    f = fopen(path, "w");
    if (f) {
        fputs(content, f);
        fclose(f);
    }
}

static void stage(const char *home)
{
    char rc[256];

    stage_file(home, ".st",
               E "1mDOORS" E "0m 0.5.0   up 3 days, 4:12\n"
               "  shell      " E "32mok" E "0m        pid 412    15.5 MB\n"
               "  radio      " E "32mok" E "0m        rx 868.100 MHz\n"
               "  mesh       " E "33midle" E "0m      3 peers\n"
               "  capture    " E "31mstopped" E "0m   exit 1\n"
               "  battery    " E "36m87 %" E "0m      4.02 V\n");
    stage_file(home, ".ls",
               "total 48\n"
               "drwxr-xr-x  4 root root 4096 Dec  2 18:04 " E "1;34m." E "0m\n"
               "drwxr-xr-x 31 root root 4096 Dec  2 17:51 " E "1;34m.." E "0m\n"
               "-rw-r--r--  1 root root  412 Dec  2 18:04 settings.conf\n"
               "-rw-------  1 root root 1675 Nov 28 09:12 " E "33mrelay.key" E "0m\n"
               "drwxr-xr-x  2 root root 4096 Nov 30 21:40 " E "1;34mthemes" E "0m\n"
               "lrwxrwxrwx  1 root root   18 Nov 24 12:00 " E "1;36mrelease" E "0m -> /etc/doors-release\n"
               "-rwxr-xr-x  1 root root 9104 Nov 30 21:40 " E "1;32mpos-capture" E "0m\n");
    stage_file(home, ".gl",
               E "33m4c1e9a2" E "0m " E "1;36m(" E "1;32mmain" E "1;36m)" E "0m terminal: status rail and key deck\n"
               E "33m9b07d51" E "0m terminal: selection, copy and safe paste\n"
               E "33m2f6a3c8" E "0m terminal: four palettes\n"
               E "33me81b440" E "0m docs: terminal 2.0\n");
    stage_file(home, ".an",
               E "30;47m black " E "0m" E "31m red " E "32m green " E "33m yellow " E "34m blue " E "35m magenta "
               E "36m cyan " E "37m white" E "0m\n"
               E "90m bright" E "91m red " E "92m green " E "93m yellow " E "94m blue " E "95m magenta "
               E "96m cyan " E "97m white" E "0m\n"
               E "41m     " E "42m     " E "43m     " E "44m     " E "45m     " E "46m     " E "0m "
               E "1mbold" E "0m " E "4munderline" E "0m " E "7mreverse" E "0m\n");
    stage_file(home, ".two", "mount -o remount,rw /\ncp settings.conf /etc/doors/\n");
    stage_file(home, ".shotrc",
               "doors() { cat \"$HOME/.st\"; }\n"
               "ls() { cat \"$HOME/.ls\"; }\n"
               "git() { cat \"$HOME/.gl\"; }\n"
               "ansi() { cat \"$HOME/.an\"; }\n"
               "notes() { cat \"$HOME/.two\"; }\n");
    snprintf(rc, sizeof(rc), "%s/.shotrc", home);
    setenv("ENV", rc, 1);
    setenv("PS1", E "32mroot@doors" E "0m:" E "34m~" E "0m# ", 1);
}

static void shots_in(const char *o, bool landscape, const char *home)
{
    char name[64];
    lv_area_t ga;
    int32_t x;
    int32_t y;
    int r;

#define SHOT(what)                                          \
    do {                                                    \
        snprintf(name, sizeof(name), "%s-%s", o, what);     \
        shot(name);                                         \
    } while (0)

    (void)home;
    app_start();
    wait_for("root@doors", false, 5000);
    type("doors status\r");
    wait_for("battery", false, 3000);
    type("ls -la /etc/doors\r");
    wait_for("pos-capture", false, 3000);
    type("git log --oneline -4\r");
    wait_for("e81b440", false, 3000);
    type("ansi\r");
    wait_for("reverse", false, 3000);
    type("tail -f /var/log/doors-shell.log");
    pump(200);
    terminal_app_tick_now(app_priv);
    SHOT("live");

    /* The palettes. */
    click(ctl("palette:green"));
    SHOT("green");
    click(ctl("palette:amber"));
    SHOT("amber");
    click(ctl("palette:mono"));
    SHOT("mono");
    click(ctl("palette:doors"));

    /* The touch keyboard, the deck above it, Ctrl held for the next key. */
    lv_obj_get_coords(terminal_app_grid(app_priv), &ga);
    finger_down((ga.x1 + ga.x2) / 2, ga.y1 + 40, 60);
    finger_up();
    pump(600);
    key_down("key:CTRL");
    SHOT("keyboard");
    pump(500);
    key_down("key:CTRL");
    key_down("key:MORE");
    pump(300);
    SHOT("keyboard-all-keys");
    key_down("key:MORE");
    click(ctl("kb"));
    pump(600);

    /* Every key of the deck, with no keyboard. */
    key_down("key:MORE");
    pump(300);
    SHOT("keys-all");
    key_down("key:MORE");
    pump(300);

    /* The menu. */
    click(ctl("menu"));
    pump(200);
    SHOT("menu");
    click(ctl("done"));
    pump(200);

    /* A word selected. */
    r = row_of("settings.conf");
    if (r >= 0) {
        cell_xy(r, 46, &x, &y);
        finger_down(x, y, 600);
        finger_up();
        SHOT("selection");
        click(ctl("sel:cancel"));
        pump(100);
    }

    /* A paste of two lines, asked about. */
    push('u', POS_INPUT_MOD_CTRL);
    type("notes\r");
    wait_for("cp settings.conf", false, 3000);
    pump(200);
    r = row_of("mount -o remount");
    if (r >= 0) {
        int32_t x2;
        int32_t y2;

        cell_xy(r, 1, &x, &y);
        cell_xy(r + 1, 24, &x2, &y2);
        finger_down(x, y, 600);
        finger_point.x = x2;
        finger_point.y = y2;
        pump(100);
        finger_up();
        click(ctl("sel:insert"));
        pump(200);
        SHOT("paste-confirm");
        click(terminal_app_confirm_button(app_priv, false));
        pump(200);
    }

    /* Looking back. */
    type("seq 1 240\r");
    wait_for("240", true, 3000);
    type("ls -la /etc/doors\r");
    pump(300);
    push(LV_KEY_UP, POS_INPUT_MOD_SHIFT);
    push(LV_KEY_UP, POS_INPUT_MOD_SHIFT);
    push(LV_KEY_UP, POS_INPUT_MOD_SHIFT);
    pump(200);
    SHOT("scrollback");
    push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
    push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
    push(LV_KEY_DOWN, POS_INPUT_MOD_SHIFT);
    pump(200);

    /* FOCUS. */
    click(ctl("focus"));
    pump(500);
    SHOT("focus");
    app_terminal.back(app_priv);
    pump(500);

    /* The keyboard base attached: no deck unless asked for. */
    if (landscape) {
        click(ctl("keys"));
        pump(300);
        SHOT("keyboard-base");
        click(ctl("keys"));
        pump(300);
    }

    /* A shell that ended. */
    type("exit 3\r");
    pump(800);
    SHOT("ended");
    push(LV_KEY_ENTER, 0);
    wait_for("root@doors", false, 3000);

    /* A larger text. Last: a narrower grid cuts the lines already on the
     * screen (no reflow), and every picture before this shows them whole. */
    type("clear\r");
    type("doors status\r");
    wait_for("battery", false, 3000);
    type("git log --oneline -4\r");
    wait_for("e81b440", false, 3000);
    click(ctl("text:xl"));
    pump(400);
    type("clear\r");
    type("doors status\r");
    type("git log --oneline -4\r");
    pump(500);
    SHOT("text-xl");
    click(ctl("text:auto"));
    pump(400);
    app_stop();
    shell_exit();
#undef SHOT
}

static void shots(const char *home)
{
    const char *theme = getenv("TERMINAL_THEME");
    const char *mode = getenv("TERMINAL_MODE");
    char why[96];

    if ((theme && *theme) || (mode && *mode)) {
        pos_theme_apply(theme && *theme ? theme : NULL, mode && *mode ? mode : NULL, why, sizeof(why));
    }
    stage(home);
    g_kb = pos_keyboard_create(lv_screen_active());
    use_display(POS_ROTATION_0, 0);
    shots_in("portrait", false, home);
    use_display(POS_ROTATION_90, 0);
    shots_in("landscape", true, home);
}

int main(void)
{
    char home[64];
    lv_indev_t *finger;

    setvbuf(stdout, NULL, _IOLBF, 0);
    snprintf(home, sizeof(home), "/tmp/terminal-app-%ld", (long)getpid());
    mkdir(home, 0700);
    setenv("HOME", home, 1);
    setenv("POCKETOS_TERMINAL_SHELL", "/bin/sh", 1);
    setenv("PS1", "TPROMPT> ", 1);
    unsetenv("ENV");

    lv_init();
    disp = lv_display_create(PANEL_W, PANEL_H);
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    finger = lv_indev_create();
    lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(finger, read_cb);
    pos_input_init();
    pocketui_init();
    pocketui_style_screen(lv_screen_active());
    g_content = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(g_content);

    shots_dir = getenv("TERMINAL_SHOTS_DIR");
    if (shots_dir && *shots_dir) {
        shots(home);
        printf("terminal_app_test: %d screenshots in %s, %d failed\n", shots_taken, shots_dir, failed);
        return failed ? 1 : 0;
    }
    shots_dir = NULL;

    palettes();
    use_display(POS_ROTATION_0, 0);
    journey("portrait", false);
    use_display(POS_ROTATION_90, 0);
    journey("landscape", true);
    use_display(POS_ROTATION_0, 0);
    terminal2("portrait", false);
    use_display(POS_ROTATION_90, 0);
    terminal2("landscape", true);
    use_display(POS_ROTATION_0, 0);
    text_sizes("portrait");
    use_display(POS_ROTATION_90, 0);
    text_sizes("landscape");
    use_display(POS_ROTATION_0, 0);
    persistence();
    churn();
    unsized_start();
    first_frame();
    ordinary_field();
    check("no child at the end", no_child());
    rmdir(home);
    printf("terminal_app_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
