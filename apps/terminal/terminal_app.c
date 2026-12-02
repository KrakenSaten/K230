/*
 * Terminal: a real shell on the device, on a pseudo-terminal.
 *
 * One screen (Terminal 2.0, docs/apps/TERMINAL.md): a monospace grid filling
 * the app's body, a status rail one line tall under it, and under that a
 * deck of the keys a touch keyboard does not have. The grid is the screen
 * of term_screen.c; the shell behind it is the user's login shell (the one
 * /etc/passwd names for the account Doors runs under) on a PTY (term_pty.c),
 * and term_session.c moves bytes between them.
 *
 * The session outlives the screen. The first open starts the shell; leaving
 * the app takes the screen away and nothing else - the shell, what it runs
 * and everything it has written stay, and the next open shows the same
 * screen again. One LVGL timer, owned by the session rather than the
 * screen, keeps taking the program's output while no screen is there, so a
 * long command runs on at full speed and its output lands in the scrollback.
 * The session ends only when it is asked to: CLOSE SESSION (after a
 * confirmation, DS §17.5), the shell exiting and the app being left, or the
 * Doors shell itself stopping or re-executing for a rotation (app.h
 * shutdown) - never by an exec that would leave its processes to nobody.
 *
 * The keys. The grid is the focused object and the input stream's raw key
 * target (pos_input.h), so every key the physical keyboard sends reaches the
 * shell - Tab, Esc and the Ctrl chords included, which anywhere else move
 * focus, cancel or type a letter. Without a keyboard, a tap on the grid
 * brings up the shell's touch keyboard, and the deck gives it what it lacks:
 * Esc, Tab, the arrows, Home/End/PgUp/PgDn/Del, the shell's punctuation, and
 * Ctrl and Alt as sticky keys - one tap holds the modifier for the next key
 * from any source, a quick second tap locks it.
 *
 * The view. A drag moves through the scrollback line by line, a drag on
 * the right edge scrubs through all of it, Shift+Up and Shift+Down move half
 * a screen; while the view is back a pill in the grid's corner returns to
 * the live screen, and so does any key that goes to the shell. A long press
 * selects the word under the finger (a drag extends it) to copy, or to
 * insert at the prompt. Nothing pasted can press Enter: term_clip.c takes
 * every control character out, and text of several lines is joined into one
 * after asking.
 *
 * The look. The grid's cells are a monospace face at a size of the
 * Terminal's own (the system's text size, or one chosen in the menu), in
 * one of four palettes (pos_styles.h); both are kept in settings.conf. When
 * the size changes the grid is measured again and the program is told its
 * new columns and rows (SIGWINCH), as when a desktop terminal changes its
 * font. FOCUS gives the grid the whole display.
 *
 * Time. The timer runs every TERMINAL_TICK_MS, takes a bounded slice of
 * output (TERM_PUMP_BUDGET), invalidates what changed and nothing else, and
 * makes only non-blocking calls. A screen that scrolls as a whole is redrawn
 * at most every FULL_REDRAW_MS however fast the output comes. The one wait
 * on the LVGL thread is ending the session, bounded by TERM_PTY_HUP_GRACE_MS
 * + TERM_PTY_KILL_REAP_MS and normally a few ms (docs/apps/TERMINAL.md).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "terminal_app.h"

#include "app.h"
#include "pocketui.h"
#include "pos_input.h"
#include "settings.h"
#include "term_clip.h"

#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* A whole-screen redraw (output scrolling) at most this often. */
#define FULL_REDRAW_MS 60
/* Space between the grid and the frame's edge. */
#define GRID_PAD 4
/* A press that moved further than this was a drag, not a tap. */
#define TAP_SLOP 12
/* The status rail: one line, its controls 32 px tall with the hit area of a
 * 64 px row (DS §7). */
#define RAIL_H 36
#define RAIL_BTN_H 32
#define RAIL_BTN_W 64
/* The deck's keys: the touch keyboard's own proportions (DS §17.3, DEV-1),
 * a little lower so a row of them costs under three lines of text. */
#define KEY_H 52
#define KEY_GAP 4
#define KEY_MIN_W 55
#define KEY_MAX_ROW 19
#define DECK_PAD_TOP 6
/* The rows of actions (a shell that ended, a selection) and the menu's. */
#define ACTION_H 56
/* The cursor: solid for this long after a key or output, then it blinks. */
#define CURSOR_SOLID_MS 600
#define CURSOR_BLINK_MS 530
/* The right edge of the grid, where a drag scrubs through the scrollback. */
#define SCRUB_W 40
#define SCROLLBAR_W 3
#define THUMB_MIN_H 28
/* The pill that returns to the live screen. */
#define PILL_H 40
#define PILL_MARGIN 14
#define PILL_REACH 12
/* A second tap on Ctrl or Alt within this locks it (the touch keyboard's
 * own Shift, pos_keyboard.h). */
#define STICKY_LOCK_MS 400
/* The shell is asked how things stand (keyboard base, touch keyboard) every
 * this many ticks. */
#define POLL_TICKS 8
/* How long the rail says what was just copied. */
#define FLASH_MS 1600
/* Output taken per tick while no screen is attached: about 130 KB a second,
 * far more than a build or a log writes, while a program that floods is held
 * by the PTY's back-pressure instead of taking CPU from the app in front (on
 * unit A a flood costs doors-shell 13 % with the Terminal open, 4 % closed). */
#define DETACHED_PUMP_BUDGET 4096

/* What the timer is to do with the sheets, outside the event that asked:
 * focus moved inside an LVGL event does not stick (the Doors LVGL notes), so
 * a sheet opens and closes on the next tick. */
enum terminal_want {
    WANT_NOTHING = 0,
    WANT_CONFIRM, /* the confirmation of CLOSE SESSION, focus on Cancel */
    WANT_PASTE,   /* the confirmation of a paste of several lines */
    WANT_PANEL,   /* the menu */
    WANT_GRID,    /* close whichever is up, focus back on the grid */
};

enum terminal_view {
    VIEW_GRID = 0,
    VIEW_PANEL,
    VIEW_DIALOG,
};

enum dialog_kind {
    DIALOG_CLOSE = 0,
    DIALOG_PASTE,
};

/* Where on the grid a press began. */
enum touch_zone {
    ZONE_TEXT = 0,
    ZONE_PILL,
    ZONE_SCRUB,
};

enum mod_state {
    MOD_OFF = 0,
    MOD_ONCE, /* the next key only */
    MOD_LOCK,
};

/* The Terminal's own text size: the system's, or one of four. */
enum term_text {
    TERM_TEXT_AUTO = 0,
    TERM_TEXT_S,
    TERM_TEXT_M,
    TERM_TEXT_L,
    TERM_TEXT_XL,
    TERM_TEXT_COUNT
};

/* Whether the deck shows: by itself it does when no keyboard base is
 * attached, and the rail's KEYS turns it on or off from there. */
enum deck_pref {
    DECK_AUTO = 0,
    DECK_ON,
    DECK_OFF,
};

/* ---- the deck's keys ------------------------------------------------------ */

enum deck_act {
    DA_KEY = 0, /* arg: enum term_key_kind */
    DA_CHAR,    /* arg: the character */
    DA_CTRL,
    DA_ALT,
    DA_MORE,
};

struct deck_def {
    const char *label;
    uint8_t act;
    uint8_t arg;
    uint8_t repeat; /* held down, it repeats */
    uint8_t look;   /* 0 a word, 1 a character, 2 a symbol-font glyph */
};

#define DK_WORD(l, k, rep) { (l), DA_KEY, (uint8_t)(k), (rep), 0 }
#define DK_ARROW(l, k) { (l), DA_KEY, (uint8_t)(k), 1, 2 }
#define DK_CH(c) { (const char[]){ (c), '\0' }, DA_CHAR, (uint8_t)(c), 0, 1 }

/* In reading order. The first row holds as many as fit and ends with the
 * key that shows the rest: in portrait that is everything up to the arrows,
 * in landscape everything up to the first punctuation. What follows is what
 * the touch keyboard's two layers do not have, the commonest first. */
static const struct deck_def deck_defs[] = {
    DK_WORD("ESC", TERM_KEY_ESC, 0),
    DK_WORD("TAB", TERM_KEY_TAB, 0),
    { "CTRL", DA_CTRL, 0, 0, 0 },
    { "ALT", DA_ALT, 0, 0, 0 },
    DK_ARROW(LV_SYMBOL_LEFT, TERM_KEY_LEFT),
    DK_ARROW(LV_SYMBOL_DOWN, TERM_KEY_DOWN),
    DK_ARROW(LV_SYMBOL_UP, TERM_KEY_UP),
    DK_ARROW(LV_SYMBOL_RIGHT, TERM_KEY_RIGHT),
    DK_WORD("HOME", TERM_KEY_HOME, 0),
    DK_WORD("END", TERM_KEY_END, 0),
    DK_WORD("PGUP", TERM_KEY_PAGE_UP, 1),
    DK_WORD("PGDN", TERM_KEY_PAGE_DOWN, 1),
    DK_WORD("DEL", TERM_KEY_DELETE, 1),
    DK_CH('/'), DK_CH('-'), DK_CH('|'), DK_CH('~'),
    DK_CH('_'), DK_CH('='), DK_CH('+'), DK_CH('*'), DK_CH('&'), DK_CH('>'), DK_CH('<'), DK_CH('$'), DK_CH('#'),
    DK_CH('\\'), DK_CH('"'), DK_CH('\''), DK_CH('`'), DK_CH('['), DK_CH(']'), DK_CH('{'), DK_CH('}'), DK_CH('%'),
    /* Last in the table, placed at the end of the first row. */
    { "\xC2\xB7\xC2\xB7\xC2\xB7", DA_MORE, 0, 0, 0 },
};

#define DECK_KEYS ((int)(sizeof(deck_defs) / sizeof(deck_defs[0])))
#define DECK_MORE (DECK_KEYS - 1)
#define DECK_CTRL 2
#define DECK_ALT 3

/* The menu's and the sheets' objects that take the keyboard's focus. */
#define PANEL_FOCUS_MAX 16

struct terminal_app {
    lv_obj_t *frame;
    lv_obj_t *grid;

    lv_obj_t *rail;
    lv_obj_t *rail_dot;
    lv_obj_t *rail_state;
    lv_obj_t *rail_meta;
    lv_obj_t *kb_btn;
    lv_obj_t *keys_btn;
    lv_obj_t *keys_glyph;
    lv_obj_t *menu_btn;

    lv_obj_t *deck;
    lv_obj_t *deck_key[sizeof(deck_defs) / sizeof(deck_defs[0])];
    int deck_n;       /* keys in a row, as last laid out */
    int32_t deck_w;   /* in this width */
    bool deck_more;   /* with the further rows showing */

    lv_obj_t *endbar;
    lv_obj_t *restart_btn;
    lv_obj_t *end_close_btn;

    lv_obj_t *selbar;
    lv_obj_t *sel_btn[4];

    lv_obj_t *scrim;
    lv_obj_t *panel;
    lv_obj_t *panel_info;
    lv_obj_t *panel_cap[2];
    lv_obj_t *size_btn[TERM_TEXT_COUNT];
    lv_obj_t *pal_btn[POS_TERM_PALETTE_COUNT];
    lv_obj_t *paste_btn;
    lv_obj_t *focus_btn;
    lv_obj_t *focus_lbl;
    lv_obj_t *close_btn;
    lv_obj_t *done_btn;
    lv_obj_t *panel_focus[PANEL_FOCUS_MAX];
    int panel_focus_n;

    lv_obj_t *dialog;
    lv_obj_t *dialog_title;
    lv_obj_t *dialog_body;
    lv_obj_t *cancel_btn;
    lv_obj_t *confirm_btn;
    lv_obj_t *confirm_lbl;

    enum terminal_view view;
    enum dialog_kind dialog_kind;
    bool confirming; /* the CLOSE SESSION confirmation is up */
    enum terminal_want want;
    struct pocketui_layout_guard guard;
    bool layout_pending;
    bool metrics_pending;
    bool listening;

    const lv_font_t *font;
    int32_t cell_w, cell_h;

    int view_back; /* lines above the live screen; 0 = live */
    unsigned seen_scrolled;
    int drawn_back;
    int drawn_cx, drawn_cy;
    bool drawn_cursor;
    bool drawn_blink;
    int64_t last_full_ms;
    int64_t activity_ms;       /* the last key or output: the cursor is solid after it */
    unsigned long back_bytes;  /* the session's bytes_in when the view left the live screen */
    bool pill_new;             /* output has come since */
    bool reduced_motion;

    /* the shell's side, as last asked */
    int poll;
    bool base;       /* the keyboard base is attached */
    bool kb_visible; /* the touch keyboard is up */
    bool landscape;
    bool fullscreen; /* as last asked of the shell */

    enum mod_state ctrl, alt;
    uint32_t ctrl_tap, alt_tap;

    /* touch */
    enum touch_zone zone;
    int32_t drag_accum;
    int32_t drag_travel;
    bool swallow_click;

    /* the selection */
    bool sel_on;
    bool sel_drag; /* the finger that made it is still down */
    struct term_clip_pos sel_a, sel_b;
    struct term_clip_pos word_a, word_b; /* where the long press landed */

    /* a paste of several lines, waiting for its confirmation */
    char pending[TERM_CLIP_MAX];
    size_t pending_len;

    /* what the rail last showed */
    int rail_sig;
    int dot_token;
    char flash[40];
    int64_t flash_until;

    const char *hint;
#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
    int test_fd;
    char test_buf[1024];
    size_t test_len;
#endif
};

/* The status cluster's mark while a running shell is kept with no screen
 * over it (app.h pocketos_shell_set_background, DS §51.4), as RIFT's. */
#define TERMINAL_APP_ID "terminal"
#define TERMINAL_BACKGROUND_LABEL ">_"
#define TERMINAL_BACKGROUND_HELP "Terminal session active in background"

/* The session: one per Doors shell run, and not the screen's. `ui` is the
 * screen showing it, or NULL while the app is not open. */
static struct {
    struct term_session session;
    bool live;
    lv_timer_t *timer;
    bool paused; /* the timer, while nothing can come (tick()) */
    struct terminal_app *ui;
    unsigned opened; /* sessions started in this run, for the tests */
} bg;

/* What a person chose, kept past the screen: the look in settings.conf, the
 * rest for this run of the Doors shell. The clipboard is the Terminal's own
 * - Doors has no system clipboard - and holds what COPY last took. */
static struct {
    bool loaded;
    enum term_text text;
    enum pos_term_palette palette;
    enum deck_pref deck;
    bool more;
    bool focus;
    char clip[TERM_CLIP_MAX];
    size_t clip_len;
} prefs;

#define SETTING_TEXT "terminal_text"
#define SETTING_PALETTE "terminal_palette"

static const char *const text_ids[TERM_TEXT_COUNT] = { "auto", "s", "m", "l", "xl" };
static const char *const text_names[TERM_TEXT_COUNT] = { "AUTO", "S", "M", "L", "XL" };

static void prefs_load(void)
{
    const char *v;
    int i;

    if (prefs.loaded) {
        return;
    }
    prefs.loaded = true;
    v = settings_get(SETTING_TEXT, "auto");
    for (i = 0; i < TERM_TEXT_COUNT; i++) {
        if (strcmp(v, text_ids[i]) == 0) {
            prefs.text = (enum term_text)i;
        }
    }
    v = settings_get(SETTING_PALETTE, "doors");
    for (i = 0; i < POS_TERM_PALETTE_COUNT; i++) {
        if (strcmp(v, pos_term_palette_id((enum pos_term_palette)i)) == 0) {
            prefs.palette = (enum pos_term_palette)i;
        }
    }
}

/* ---- colours ------------------------------------------------------------- *
 *
 * The palette's (pos_styles.h). DOORS is no colour of the terminal's own:
 * the 16 ANSI colours are the theme's tokens and the identity accents
 * (DS §37), which are readable on every theme's background in every mode,
 * so a red error or a green directory follows Normal, Outdoor and Night
 * like everything else on the screen. The others are authored. */

static lv_color_t ink(unsigned i)
{
    return pos_term_ink(prefs.palette, i);
}

static const unsigned ansi_identity[8] = {
    0, /* black: not used, see below */
    0, /* red: identity 0, salmon red */
    3, /* green */
    2, /* yellow */
    5, /* blue */
    7, /* magenta */
    4, /* cyan */
    0, /* white: not used */
};

static lv_color_t fg_color(uint8_t c, bool bold)
{
    lv_color_t col;

    if (prefs.palette != POS_TERM_PALETTE_DOORS) {
        if (c == TERM_COLOR_DEFAULT) {
            return ink(bold ? 15 : POS_TERM_INK_FG);
        }
        /* Bold is the bright form: this font has no heavier face. */
        return ink(bold && c < 8 ? c + 8u : c);
    }
    switch (c) {
    case TERM_COLOR_DEFAULT:
    case 15:
        return pos_theme_color(POS_COLOR_TEXT_PRIMARY);
    case 0:
    case 8:
        return pos_theme_color(bold || c == 8 ? POS_COLOR_TEXT_SECONDARY : POS_COLOR_TEXT_MUTED);
    case 7:
        return pos_theme_color(bold ? POS_COLOR_TEXT_PRIMARY : POS_COLOR_TEXT_SECONDARY);
    default:
        col = pos_identity_hue(ansi_identity[c & 7]);
        /* Bright colours, and bold (this font has no heavier face): lighter. */
        return (c >= 8 || bold) ? lv_color_lighten(col, LV_OPA_30) : col;
    }
}

static lv_color_t bg_color(uint8_t c)
{
    if (prefs.palette != POS_TERM_PALETTE_DOORS) {
        switch (c) {
        case TERM_COLOR_DEFAULT:
        case 0:
            return ink(POS_TERM_INK_BG);
        case 8:
            return ink(0);
        case 7:
        case 15:
            return ink(c);
        default:
            return lv_color_mix(ink(c & 7u), ink(POS_TERM_INK_BG), LV_OPA_50);
        }
    }
    switch (c) {
    case TERM_COLOR_DEFAULT:
    case 0:
        return pos_theme_color(POS_COLOR_BG);
    case 8:
        return pos_theme_color(POS_COLOR_SURFACE_RAISED);
    case 7:
        return pos_theme_color(POS_COLOR_TEXT_SECONDARY);
    case 15:
        return pos_theme_color(POS_COLOR_TEXT_PRIMARY);
    default:
        /* Half way to the background, so text in the default colour on it
         * still reads. */
        return lv_color_mix(pos_identity_hue(ansi_identity[c & 7]), pos_theme_color(POS_COLOR_BG),
                            LV_OPA_50);
    }
}

/* ---- the font ------------------------------------------------------------ */

/* The grid's face at each text size: the Design System's monospace face
 * (the caption face, §4), at sizes of the Terminal's own rather than any
 * role's. Small is the 8 x 18 px cell the grid always had; Medium and Large
 * grow it by about a fifth and two fifths, as DS §46 grows reading text, and
 * keep over 40 columns in portrait; XL is the Terminal's alone, for reading
 * at arm's length. AUTO is the system's text size (DS §46, §49). The font's
 * letter spacing is not taken: a grid needs every cell the glyph's own
 * width. */
static const int mono_px[POS_TEXT_SIZE_COUNT] = { 14, 17, 20 };
static const int own_px[TERM_TEXT_COUNT] = { 0, 14, 17, 20, 24 };

static const lv_font_t *mono_at(int px)
{
    struct pos_type_spec spec;

    spec.face = POS_FACE_MONO;
    spec.px = px;
    return pos_type_font(spec);
}

static const lv_font_t *mono_font(void)
{
    enum pos_text_size size = pos_theme_current_text_size();

    if (prefs.text > TERM_TEXT_AUTO && prefs.text < TERM_TEXT_COUNT) {
        return mono_at(own_px[prefs.text]);
    }
    if (size < 0 || size >= POS_TEXT_SIZE_COUNT) {
        size = POS_TEXT_SIZE_SMALL;
    }
    return mono_at(mono_px[size]);
}

/* A role's font, for a draw callback (the roles are objects' otherwise). */
static const lv_font_t *role_font(enum pos_style_role role)
{
    lv_style_value_t v;

    if (lv_style_get_prop(pos_style(role), LV_STYLE_TEXT_FONT, &v) == LV_STYLE_RES_FOUND && v.ptr) {
        return v.ptr;
    }
    return mono_at(14);
}

static void set_font(struct terminal_app *a, const lv_font_t *font)
{
    a->font = font;
    a->cell_h = lv_font_get_line_height(font);
    a->cell_w = lv_font_get_glyph_width(font, 'M', 0);
    if (a->cell_w <= 0) {
        a->cell_w = 8;
    }
    if (a->cell_h <= 0) {
        a->cell_h = 18;
    }
}

/* A character the font cannot draw would be drawn as nothing and move every
 * later character of its run by a cell; it is drawn as '?' instead. */
static uint32_t drawable(const lv_font_t *font, uint32_t c)
{
    lv_font_glyph_dsc_t g;

    if (c < 0x80) {
        return c;
    }
    return lv_font_get_glyph_dsc(font, &g, c, 0) ? c : '?';
}

static size_t utf8_put(char *out, uint32_t c)
{
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        out[0] = (char)(0xC0 | (c >> 6));
        out[1] = (char)(0x80 | (c & 0x3F));
        return 2;
    }
    out[0] = (char)(0xE0 | (c >> 12));
    out[1] = (char)(0x80 | ((c >> 6) & 0x3F));
    out[2] = (char)(0x80 | (c & 0x3F));
    return 3;
}

/* ---- drawing ------------------------------------------------------------- */

static void grid_origin(const struct terminal_app *a, int32_t *x, int32_t *y)
{
    lv_area_t c;

    lv_obj_get_coords(a->grid, &c);
    *x = c.x1 + GRID_PAD;
    *y = c.y1 + GRID_PAD;
}

static bool cursor_shown(const struct terminal_app *a)
{
    return a->view_back == 0 && bg.session.phase == TERM_SESSION_RUNNING && bg.session.screen.cursor_visible;
}

/* Solid just after a key or output, then on and off; solid always under
 * reduced motion (DS §12). */
static bool cursor_lit(const struct terminal_app *a, int64_t now)
{
    int64_t idle = now - a->activity_ms;

    if (a->reduced_motion || idle < CURSOR_SOLID_MS) {
        return true;
    }
    return ((idle - CURSOR_SOLID_MS) / CURSOR_BLINK_MS) % 2 == 1;
}

static void fill(lv_layer_t *layer, const lv_area_t *r, lv_color_t color, int32_t radius, lv_opa_t opa)
{
    lv_draw_rect_dsc_t rect;

    lv_draw_rect_dsc_init(&rect);
    rect.bg_color = color;
    rect.bg_opa = opa;
    rect.radius = radius;
    lv_draw_rect(layer, &rect, r);
}

static void outline(lv_layer_t *layer, const lv_area_t *r, lv_color_t color, int32_t radius, int32_t width,
                    lv_opa_t opa)
{
    lv_draw_rect_dsc_t rect;

    lv_draw_rect_dsc_init(&rect);
    rect.bg_opa = LV_OPA_TRANSP;
    rect.border_color = color;
    rect.border_width = width;
    rect.border_opa = opa;
    rect.radius = radius;
    lv_draw_rect(layer, &rect, r);
}

static void text(lv_layer_t *layer, const lv_font_t *font, lv_color_t color, const char *str, const lv_area_t *r,
                 lv_text_align_t align)
{
    lv_draw_label_dsc_t label;

    lv_draw_label_dsc_init(&label);
    label.font = font;
    label.color = color;
    label.opa = LV_OPA_COVER;
    label.text = str;
    label.text_local = 1;
    label.align = align;
    lv_draw_label(layer, &label, r);
}

/* What a cell of a run is under: nothing, the selection, or the cursor lit
 * or unlit. */
enum run_over {
    OVER_NONE = 0,
    OVER_SELECTION,
    OVER_CURSOR,
    OVER_CURSOR_UNLIT,
};

static void draw_run(struct terminal_app *a, lv_layer_t *layer, const struct term_cell *line, int from,
                     int to, int32_t x0, int32_t y, enum run_over over)
{
    uint8_t fgc = line[from].fg;
    bool bold = (fgc & TERM_ATTR_BOLD) != 0;
    bool reverse = (fgc & TERM_ATTR_REVERSE) != 0;
    lv_color_t fg = fg_color((uint8_t)(fgc & TERM_COLOR_MASK), bold);
    lv_color_t bgc = bg_color(line[from].bg);
    bool filled = line[from].bg != TERM_COLOR_DEFAULT;
    lv_area_t cells = { x0 + from * a->cell_w, y, x0 + to * a->cell_w - 1, y + a->cell_h - 1 };
    int32_t radius = 0;
    char str[TERM_MAX_COLS * 3 + 1];
    size_t len = 0;
    bool inked = false;
    int i;

    if ((line[from].bg == 7 || line[from].bg == 15) && (fgc & TERM_COLOR_MASK) == 0) {
        /* Black on white - a status bar, a menu's selected line: the
         * palette's black is drawn to be seen on the dark ground, and on
         * the light one the ground's own colour is the black that reads. */
        fg = ink(POS_TERM_INK_BG);
    }
    if (reverse) {
        lv_color_t t = fg;

        fg = bgc;
        bgc = t;
        filled = true;
    }
    if (over == OVER_CURSOR) {
        fg = ink(POS_TERM_INK_ON_CURSOR);
        bgc = ink(POS_TERM_INK_CURSOR);
        filled = true;
        radius = 2;
    } else if (over == OVER_SELECTION) {
        bgc = ink(POS_TERM_INK_SELECTION);
        if (reverse) {
            fg = ink(POS_TERM_INK_FG);
        }
        filled = true;
    }
    if (filled) {
        fill(layer, &cells, bgc, radius, LV_OPA_COVER);
    }
    for (i = from; i < to; i++) {
        uint32_t c = drawable(a->font, line[i].ch);

        inked = inked || c != ' ';
        len += utf8_put(str + len, c);
    }
    str[len] = '\0';
    if (inked || (fgc & TERM_ATTR_UNDERLINE)) {
        lv_draw_label_dsc_t label;
        lv_area_t r = { x0 + from * a->cell_w, y, x0 + (to + 1) * a->cell_w, y + a->cell_h - 1 };

        lv_draw_label_dsc_init(&label);
        label.font = a->font;
        label.color = fg;
        label.opa = LV_OPA_COVER;
        label.text = str;
        label.text_local = 1;
        label.flag = LV_TEXT_FLAG_EXPAND;
        if (fgc & TERM_ATTR_UNDERLINE) {
            label.decor = LV_TEXT_DECOR_UNDERLINE;
        }
        lv_draw_label(layer, &label, &r);
    }
    if (over == OVER_CURSOR_UNLIT) {
        /* Between blinks the cursor is its outline: where it is stays in
         * sight, and the character under it reads as itself. */
        outline(layer, &cells, ink(POS_TERM_INK_CURSOR), 2, 1, LV_OPA_COVER);
    }
}

/* The columns of line `up` that are selected, or first > last when none. */
static void selection_span(const struct terminal_app *a, int up, int cols, int *first, int *last)
{
    struct term_clip_pos f;
    struct term_clip_pos l;

    *first = 1;
    *last = 0;
    if (!a->sel_on) {
        return;
    }
    term_clip_order(a->sel_a, a->sel_b, &f, &l);
    if (up > f.up || up < l.up) {
        return;
    }
    *first = up == f.up ? f.col : 0;
    *last = up == l.up ? l.col : cols - 1;
}

/* The scrollbar's track, and its thumb for the view as it is. False when
 * there is no scrollback to show. */
static bool scrollbar_areas(const struct terminal_app *a, lv_area_t *track, lv_area_t *thumb)
{
    const struct term_screen *s = &bg.session.screen;
    int max = term_screen_scrollback(s);
    lv_area_t c;
    int32_t h;
    int32_t th;

    if (max <= 0) {
        return false;
    }
    lv_obj_get_coords(a->grid, &c);
    track->x2 = c.x2 - 1;
    track->x1 = track->x2 - SCROLLBAR_W + 1;
    track->y1 = c.y1 + 8;
    track->y2 = c.y2 - 8;
    h = lv_area_get_height(track);
    th = (int32_t)((int64_t)h * s->rows / (s->rows + max));
    th = th < THUMB_MIN_H ? THUMB_MIN_H : th > h ? h : th;
    *thumb = *track;
    thumb->y1 = track->y1 + (int32_t)((int64_t)(h - th) * (max - a->view_back) / max);
    thumb->y2 = thumb->y1 + th - 1;
    return true;
}

/* The pill that returns to the live screen: in the grid's bottom-right
 * corner while the view is back. */
static bool pill_area(const struct terminal_app *a, lv_area_t *r)
{
    lv_area_t c;

    if (a->view_back <= 0 || !bg.live) {
        return false;
    }
    lv_obj_get_coords(a->grid, &c);
    r->x2 = c.x2 - PILL_MARGIN;
    r->x1 = r->x2 - (a->pill_new ? 156 : 100) + 1;
    r->y2 = c.y2 - PILL_MARGIN;
    r->y1 = r->y2 - PILL_H + 1;
    return true;
}

static void draw_overlays(struct terminal_app *a, lv_layer_t *layer)
{
    lv_area_t track;
    lv_area_t thumb;
    lv_area_t pill;

    if ((a->view_back > 0 || a->zone == ZONE_SCRUB) && scrollbar_areas(a, &track, &thumb)) {
        fill(layer, &track, ink(POS_TERM_INK_DIM), SCROLLBAR_W, LV_OPA_COVER);
        fill(layer, &thumb, ink(POS_TERM_INK_FG), SCROLLBAR_W, LV_OPA_70);
    }
    if (pill_area(a, &pill)) {
        const lv_font_t *glyphs = role_font(POS_STYLE_SYMBOL);
        const lv_font_t *words = mono_at(14);
        lv_color_t fg = a->pill_new ? ink(POS_TERM_INK_ON_CURSOR) : ink(POS_TERM_INK_FG);
        lv_area_t g = pill;
        lv_area_t w = pill;

        if (a->pill_new) {
            fill(layer, &pill, ink(POS_TERM_INK_CURSOR), PILL_H / 2, LV_OPA_COVER);
        } else {
            fill(layer, &pill, ink(POS_TERM_INK_DIM), PILL_H / 2, LV_OPA_COVER);
            outline(layer, &pill, ink(POS_TERM_INK_FG), PILL_H / 2, 1, LV_OPA_40);
        }
        g.x1 += 16;
        g.y1 += (PILL_H - lv_font_get_line_height(glyphs)) / 2;
        text(layer, glyphs, fg, LV_SYMBOL_DOWN, &g, LV_TEXT_ALIGN_LEFT);
        w.x1 += 44;
        w.y1 += (PILL_H - lv_font_get_line_height(words)) / 2;
        text(layer, words, fg, a->pill_new ? "NEW OUTPUT" : "LIVE", &w, LV_TEXT_ALIGN_LEFT);
    }
}

static void grid_draw(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const struct term_screen *s;
    lv_area_t coords;
    int32_t x0;
    int32_t y0;
    bool lit;
    int r;

    if (!a || !layer || !bg.live || bg.session.phase == TERM_SESSION_OFF) {
        return;
    }
    s = &bg.session.screen;
    lv_obj_get_coords(a->grid, &coords);
    /* The ground. A palette of its own is a screen set into the theme's
     * body, with the body's radius; the theme's own is the body itself. */
    fill(layer, &coords, ink(POS_TERM_INK_BG),
         prefs.palette == POS_TERM_PALETTE_DOORS || a->fullscreen ? 0 : POCKETUI_RADIUS, LV_OPA_COVER);
    grid_origin(a, &x0, &y0);
    lit = a->drawn_blink;

    for (r = 0; r < s->rows; r++) {
        const struct term_cell *line = term_screen_view_row(s, a->view_back, r);
        int32_t y = y0 + r * a->cell_h;
        int from = 0;
        int c;
        int cur = (cursor_shown(a) && r == s->cy) ? s->cx : -1;
        int s0;
        int s1;

        /* Only the rows the redraw needs. */
        if (y + a->cell_h <= layer->_clip_area.y1 || y > layer->_clip_area.y2) {
            continue;
        }
        if (!line) {
            continue;
        }
        selection_span(a, a->view_back + s->rows - 1 - r, s->cols, &s0, &s1);
        for (c = 1; c <= s->cols; c++) {
            bool split = c == s->cols || c == cur || c - 1 == cur || c == s0 || c == s1 + 1 ||
                         line[c].fg != line[from].fg || line[c].bg != line[from].bg;

            if (split) {
                enum run_over over = from == cur ? (lit ? OVER_CURSOR : OVER_CURSOR_UNLIT)
                                     : (from >= s0 && from <= s1) ? OVER_SELECTION
                                                                  : OVER_NONE;

                draw_run(a, layer, line, from, c, x0, y, over);
                from = c;
            }
        }
    }
    draw_overlays(a, layer);
}

/* ---- invalidation -------------------------------------------------------- */

static void invalidate_row(struct terminal_app *a, int r)
{
    lv_area_t area;
    int32_t x0;
    int32_t y0;

    if (r < 0 || r >= bg.session.screen.rows) {
        return;
    }
    grid_origin(a, &x0, &y0);
    lv_obj_get_coords(a->grid, &area);
    area.y1 = y0 + r * a->cell_h;
    area.y2 = area.y1 + a->cell_h - 1;
    lv_obj_invalidate_area(a->grid, &area);
}

static void set_hint(struct terminal_app *a)
{
    const char *hint = NULL;

    if (bg.session.phase == TERM_SESSION_ENDED) {
        hint = "ENDED";
    } else if (a->view_back > 0) {
        hint = "SCROLLBACK";
    }
    if (hint != a->hint) {
        pocketos_shell_set_status_hint(hint ? hint : "");
        a->hint = hint;
    }
}

static void selection_clear(struct terminal_app *a);
static void panel_captions_fit(struct terminal_app *a);

static void refresh(struct terminal_app *a, int64_t now)
{
    struct term_screen *s = &bg.session.screen;
    bool cursor = cursor_shown(a);
    bool lit = cursor_lit(a, now);
    int moved = (int)(s->scrolled - a->seen_scrolled);
    int r;

    /* A view looking back stays on the lines it shows while output pushes
     * more into the scrollback, until those lines are dropped. A selection
     * stays on its text the same way. */
    if (a->view_back > 0) {
        a->view_back += moved;
    }
    if (a->sel_on && moved) {
        a->sel_a.up += moved;
        a->sel_b.up += moved;
        if (a->sel_a.up > term_clip_max_up(s) || a->sel_b.up > term_clip_max_up(s)) {
            selection_clear(a);
        }
    }
    a->seen_scrolled = s->scrolled;
    if (a->view_back > term_screen_scrollback(s)) {
        a->view_back = term_screen_scrollback(s);
    }
    if (a->view_back > 0 && !a->pill_new && bg.session.bytes_in != a->back_bytes) {
        a->pill_new = true;
        lv_obj_invalidate(a->grid);
    }

    if (a->view_back != a->drawn_back || (a->view_back > 0 && s->all_dirty)) {
        lv_obj_invalidate(a->grid);
        a->last_full_ms = now;
        term_screen_clear_damage(s);
    } else if (s->all_dirty) {
        if (now - a->last_full_ms < FULL_REDRAW_MS) {
            return; /* the damage waits for the next tick */
        }
        lv_obj_invalidate(a->grid);
        a->last_full_ms = now;
        term_screen_clear_damage(s);
    } else if (a->view_back == 0) {
        for (r = 0; r < s->rows; r++) {
            if (s->dirty[r]) {
                invalidate_row(a, r);
            }
        }
        term_screen_clear_damage(s);
        if (cursor != a->drawn_cursor || s->cx != a->drawn_cx || s->cy != a->drawn_cy) {
            invalidate_row(a, a->drawn_cy);
            invalidate_row(a, s->cy);
        } else if (cursor && lit != a->drawn_blink) {
            invalidate_row(a, s->cy);
        }
    } else {
        term_screen_clear_damage(s);
    }
    a->drawn_back = a->view_back;
    a->drawn_cx = s->cx;
    a->drawn_cy = s->cy;
    a->drawn_cursor = cursor;
    a->drawn_blink = lit;
    set_hint(a);
}

/* ---- the rail -------------------------------------------------------------- */

static bool set_hidden(lv_obj_t *o, bool hidden)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == hidden) {
        return false;
    }
    if (hidden) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
    return true;
}

static void set_text(lv_obj_t *label, const char *str)
{
    if (strcmp(lv_label_get_text(label), str) != 0) {
        lv_label_set_text(label, str);
    }
}

/* The shell's name as a person says it: "sh", not "/bin/sh". */
static const char *shell_name(void)
{
    const char *slash = strrchr(bg.session.path, '/');

    return slash && slash[1] ? slash + 1 : bg.session.path;
}

/* One line that says how the session stands: live, looking back and how
 * far, or ended and how. Only a change is written. */
static void update_rail(struct terminal_app *a, int64_t now)
{
    const struct term_screen *s = &bg.session.screen;
    char state[40];
    char meta[80];
    int token;

    if (bg.session.phase == TERM_SESSION_ENDED) {
        if (bg.session.pty.exit_signal > 0) {
            snprintf(state, sizeof(state), "SIGNAL %d", bg.session.pty.exit_signal);
        } else if (bg.session.pty.exit_code >= 0 && bg.session.err[0] == '\0') {
            snprintf(state, sizeof(state), "EXIT %d", bg.session.pty.exit_code);
        } else {
            snprintf(state, sizeof(state), "ENDED");
        }
        snprintf(meta, sizeof(meta), "%.40s", shell_name());
        token = bg.session.pty.exit_signal > 0 || bg.session.pty.exit_code > 0 ? POS_COLOR_STATUS_ERROR
                                                                                  : POS_COLOR_TEXT_MUTED;
    } else if (a->view_back > 0) {
        snprintf(state, sizeof(state), "BACK %d", a->view_back);
        snprintf(meta, sizeof(meta), "OF %d", term_screen_scrollback(s));
        token = POS_COLOR_STATUS_WARN;
    } else {
        snprintf(state, sizeof(state), "LIVE");
        snprintf(meta, sizeof(meta), "%.40s  %d\xC3\x97%d", shell_name(), s->cols, s->rows);
        token = POS_COLOR_STATUS_OK;
    }
    if (a->flash[0] && now < a->flash_until) {
        snprintf(meta, sizeof(meta), "%s", a->flash);
    } else {
        a->flash[0] = '\0';
    }
    set_text(a->rail_state, state);
    set_text(a->rail_meta, meta);
    if (token != a->dot_token) {
        a->dot_token = token;
        pos_obj_paint(a->rail_dot, POS_PAINT_BG, (enum pos_color_token)token, 0, 0);
    }
}

static void flash(struct terminal_app *a, const char *what)
{
    snprintf(a->flash, sizeof(a->flash), "%s", what);
    a->flash_until = term_pty_now_ms() + FLASH_MS;
}

/* ---- layout -------------------------------------------------------------- */

/* The grid's columns and rows in the current cells, or 0 when it has no
 * size yet. */
static void measure(struct terminal_app *a, int *cols, int *rows)
{
    lv_area_t c;

    lv_obj_get_coords(a->grid, &c);
    *cols = (int)((lv_area_get_width(&c) - 2 * GRID_PAD) / a->cell_w);
    *rows = (int)((lv_area_get_height(&c) - 2 * GRID_PAD) / a->cell_h);
    if (*cols < TERM_MIN_COLS || *rows < TERM_MIN_ROWS) {
        *cols = 0;
        *rows = 0;
    }
}

static void apply_insets(struct terminal_app *a)
{
    struct pos_insets in;

    if (pocketui_layout_begin(&a->guard, a->frame, &in)) {
        if (a->fullscreen && a->landscape && (in.top > 0 || in.bottom > 0)) {
            /* The whole display, lying down: the platform's rule clears a
             * corner by giving up the rows beside it (DS §22.2), which here
             * is a fifth of the height for four corners. A grid has columns
             * to spare and no rows: it steps in from the sides instead, by
             * as much, and is as clear of every corner square. */
            int32_t side = in.top > in.bottom ? in.top : in.bottom;

            in.left = in.left > side ? in.left : side;
            in.right = in.right > side ? in.right : side;
            in.top = 0;
            in.bottom = 0;
        }
        lv_obj_set_style_pad_left(a->frame, in.left, 0);
        lv_obj_set_style_pad_top(a->frame, in.top, 0);
        lv_obj_set_style_pad_right(a->frame, in.right, 0);
        lv_obj_set_style_pad_bottom(a->frame, in.bottom, 0);
        lv_obj_update_layout(a->frame);
    }
}

/* The deck's keys in rows of as many as the width holds. The first row ends
 * with the key that shows the rest; the rest is there only while asked for. */
static void deck_layout(struct terminal_app *a)
{
    int32_t w = lv_obj_get_content_width(a->frame);
    int n = (int)((w + KEY_GAP) / (KEY_MIN_W + KEY_GAP));
    int32_t key_w;
    int32_t spare;
    int shown = 0;
    int i;

    n = n > KEY_MAX_ROW ? KEY_MAX_ROW : n < 4 ? 4 : n;
    if (w <= 0 || (w == a->deck_w && n == a->deck_n && prefs.more == a->deck_more)) {
        return;
    }
    a->deck_w = w;
    a->deck_n = n;
    a->deck_more = prefs.more;
    key_w = (w - (n - 1) * KEY_GAP) / n;
    spare = w - (n - 1) * KEY_GAP - key_w * n;
    /* The keys are the deck's children in the table's order, the last one
     * (the rest's key) moved to the end of the first row. */
    lv_obj_move_to_index(a->deck_key[DECK_MORE], -1);
    for (i = 0; i < DECK_KEYS; i++) {
        if (i != DECK_MORE) {
            set_hidden(a->deck_key[i], i >= n - 1 && !prefs.more);
        }
    }
    lv_obj_move_to_index(a->deck_key[DECK_MORE], n - 1 < DECK_MORE ? n - 1 : DECK_MORE);
    /* The pixels a row has over n equal keys go one each to its first
     * keys, so every row ends where the rail does. */
    for (i = 0; i < DECK_KEYS; i++) {
        lv_obj_t *k = lv_obj_get_child(a->deck, i);

        if (k && !lv_obj_has_flag(k, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_set_size(k, key_w + (shown % n < spare ? 1 : 0), KEY_H);
            shown++;
        }
    }
    lv_obj_remove_style(a->deck_key[DECK_MORE], pos_style(POS_STYLE_KEY_ENGAGED), 0);
    if (prefs.more) {
        pos_style_add(a->deck_key[DECK_MORE], POS_STYLE_KEY_ENGAGED, 0);
    }
}

static bool deck_wanted(const struct terminal_app *a)
{
    return prefs.deck == DECK_ON || (prefs.deck == DECK_AUTO && !a->base);
}

/* What lies under the rail: the deck while a shell runs and the keys are
 * wanted, the way on from a shell that ended, or nothing. */
static void update_bottom(struct terminal_app *a)
{
    bool ended = bg.session.phase == TERM_SESSION_ENDED;
    bool deck = !ended && deck_wanted(a);
    bool changed = set_hidden(a->deck, !deck);

    changed = set_hidden(a->endbar, !ended) || changed;
    /* KEYS has nothing to show or hide once the shell has ended. */
    set_hidden(a->keys_btn, ended);
    if (changed) {
        lv_label_set_text(a->keys_glyph, deck ? LV_SYMBOL_DOWN : LV_SYMBOL_UP);
        a->layout_pending = true;
    }
}

static void layout(struct terminal_app *a)
{
    int cols;
    int rows;

    /* The frame's box as it is now, before anything is chosen from it; and
     * the flag down before the passes below, which may report a size change
     * of their own that must not be lost (it costs one more pass, which
     * finds nothing to do). */
    lv_obj_update_layout(a->frame);
    a->layout_pending = false;
    apply_insets(a);
    deck_layout(a);
    lv_obj_update_layout(a->frame);
    measure(a, &cols, &rows);
    if (!cols) {
        /* Not laid out yet: stay pending, so the next tick measures again
         * whether or not a size change is ever reported. */
        a->layout_pending = true;
        return;
    }
    if (bg.live && (cols != bg.session.screen.cols || rows != bg.session.screen.rows)) {
        term_session_resize(&bg.session, cols, rows);
        a->view_back = 0;
        selection_clear(a);
        lv_obj_invalidate(a->grid);
    }
}

static void on_frame_size(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    /* Not measured here: a size change arrives inside LVGL's layout pass,
     * where the grid's size is not final. The timer does it. */
    a->layout_pending = true;
}

/* The text size (or the theme, or the mode) changed. The cells are not
 * measured here either: the timer takes the new face and lays the grid out
 * again in it. */
static void on_theme(void *user)
{
    struct terminal_app *a = user;

    a->metrics_pending = true;
}

static void apply_metrics(struct terminal_app *a)
{
    const lv_font_t *f = mono_font();

    a->metrics_pending = false;
    /* The rail and the deck are laid out to fit exactly: they keep the type
     * Small draws (DS §46.4). The rail's dot is painted again: a colour set
     * on an object does not follow the theme by itself. */
    pos_style_hold_small(a->rail, NULL);
    pos_style_hold_small(a->deck, NULL);
    a->dot_token = -1;
    panel_captions_fit(a);
    lv_obj_invalidate(a->panel);
    if (f == a->font) {
        return;
    }
    set_font(a, f);
    a->layout_pending = true;
    lv_obj_invalidate(a->grid);
}

/* ---- the view ------------------------------------------------------------ */

static void scroll_to(struct terminal_app *a, int back)
{
    int max = term_screen_scrollback(&bg.session.screen);

    back = back < 0 ? 0 : back > max ? max : back;
    if (back == a->view_back) {
        return;
    }
    if (a->view_back == 0) {
        /* Leaving the live screen: what comes from here on is new. */
        a->back_bytes = bg.session.bytes_in;
        a->pill_new = false;
    }
    a->view_back = back;
    refresh(a, term_pty_now_ms());
}

static void scroll_view(struct terminal_app *a, int lines)
{
    scroll_to(a, a->view_back + lines);
}

/* ---- the selection and the clipboard --------------------------------------- */

static void selection_clear(struct terminal_app *a)
{
    if (!a->sel_on) {
        return;
    }
    a->sel_on = false;
    a->sel_drag = false;
    set_hidden(a->selbar, true);
    lv_obj_invalidate(a->grid);
}

/* The cell under a point of the grid, clamped to the screen. */
static struct term_clip_pos cell_at(const struct terminal_app *a, const lv_point_t *p)
{
    const struct term_screen *s = &bg.session.screen;
    struct term_clip_pos pos;
    int32_t x0;
    int32_t y0;
    int row;

    grid_origin(a, &x0, &y0);
    pos.col = (int)((p->x - x0) / a->cell_w);
    row = (int)((p->y - y0) / a->cell_h);
    pos.col = p->x < x0 ? 0 : pos.col >= s->cols ? s->cols - 1 : pos.col;
    row = p->y < y0 ? 0 : row >= s->rows ? s->rows - 1 : row;
    pos.up = a->view_back + s->rows - 1 - row;
    return pos;
}

/* The selection's actions, laid over the half of the grid the selection is
 * not in: over, so the grid keeps its rows and the text does not move. */
static void selbar_show(struct terminal_app *a)
{
    const struct term_screen *s = &bg.session.screen;
    struct term_clip_pos f;
    struct term_clip_pos l;
    int row;

    term_clip_order(a->sel_a, a->sel_b, &f, &l);
    row = s->rows - 1 - (l.up - a->view_back);
    lv_obj_set_width(a->selbar, lv_obj_get_width(a->grid) - 2 * PILL_MARGIN);
    set_hidden(a->selbar, false);
    lv_obj_align_to(a->selbar, a->grid, row < s->rows / 2 ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_TOP_MID, 0,
                    row < s->rows / 2 ? -PILL_MARGIN : PILL_MARGIN);
}

static size_t selection_text(const struct terminal_app *a, char *out, size_t cap)
{
    return term_clip_text(&bg.session.screen, a->sel_a, a->sel_b, out, cap);
}

/* Text to the prompt, as if typed - and never more than typed: what goes
 * down the PTY holds no control character, so nothing in it presses Enter
 * (term_clip.h). One line goes at once; several are asked about first and
 * then go joined into one. */
static void paste_send(struct terminal_app *a, const char *str, size_t n)
{
    char clean[TERM_CLIP_MAX];
    size_t len = term_clip_sanitize(str, n, true, clean, sizeof(clean), NULL);

    if (!len || bg.session.phase != TERM_SESSION_RUNNING) {
        return;
    }
    selection_clear(a);
    scroll_to(a, 0);
    term_session_text(&bg.session, clean, len);
    a->activity_ms = term_pty_now_ms();
}

static void paste_begin(struct terminal_app *a, const char *str, size_t n)
{
    char clean[TERM_CLIP_MAX];
    int lines = 0;
    size_t len = term_clip_sanitize(str, n, false, clean, sizeof(clean), &lines);

    if (!len || bg.session.phase != TERM_SESSION_RUNNING) {
        a->want = WANT_GRID;
        return;
    }
    if (lines <= 1) {
        paste_send(a, clean, len);
        a->want = WANT_GRID;
        return;
    }
    memcpy(a->pending, clean, len + 1);
    a->pending_len = len;
    a->want = WANT_PASTE;
}

/* ---- keys from a test --------------------------------------------------- *
 *
 * Simulator and gate builds only (POCKETOS_SHELL_TEST_HOOKS, never the image's
 * shell): the keyboard base cannot be pressed over SSH, so a gate or a
 * shell test writes keys to the FIFO named by POCKETOS_TEST_TERMINAL_KEYS and
 * they are pushed into the input stream exactly as the physical keyboard's
 * driver pushes them - key and modifiers - to reach the grid through the raw
 * key path. A byte is a character, a newline is Enter, and {NAME} is a key:
 * TAB ESC BS ENTER UP DOWN LEFT RIGHT LBRACE F1..F12, or a character, each
 * with any of the prefixes C- (Ctrl), M- (Alt) and S- (Shift): {C-c},
 * {S-UP}. A function key is pushed as the keyboard pushes it with Fn held. */
#if defined(POCKETOS_SHELL_TEST_HOOKS) && POCKETOS_SHELL_TEST_HOOKS
#include <fcntl.h>

static void test_keys_open(struct terminal_app *a)
{
    const char *path = getenv("POCKETOS_TEST_TERMINAL_KEYS");

    a->test_fd = -1;
    if (path && *path) {
        /* Read and write, so the FIFO never reports an end between writers. */
        a->test_fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    }
}

static bool test_key_token(const char *name, pos_key_t *key, unsigned *mods)
{
    static const struct {
        const char *name;
        pos_key_t key;
    } named[] = { { "TAB", LV_KEY_NEXT }, { "ESC", LV_KEY_ESC }, { "BS", LV_KEY_BACKSPACE },
                  { "ENTER", LV_KEY_ENTER }, { "UP", LV_KEY_UP }, { "DOWN", LV_KEY_DOWN },
                  { "LEFT", LV_KEY_LEFT }, { "RIGHT", LV_KEY_RIGHT }, { "LBRACE", '{' } };
    size_t i;

    *mods = 0;
    for (;;) {
        if (strncmp(name, "C-", 2) == 0) {
            *mods |= POS_INPUT_MOD_CTRL;
        } else if (strncmp(name, "M-", 2) == 0) {
            *mods |= POS_INPUT_MOD_ALT;
        } else if (strncmp(name, "S-", 2) == 0) {
            *mods |= POS_INPUT_MOD_SHIFT;
        } else {
            break;
        }
        name += 2;
    }
    for (i = 0; i < sizeof(named) / sizeof(named[0]); i++) {
        if (strcmp(name, named[i].name) == 0) {
            *key = named[i].key;
            return true;
        }
    }
    if (name[0] == 'F' && name[1] >= '1' && name[1] <= '9') {
        int n = atoi(name + 1);

        if (n >= 1 && n <= 12) {
            *key = POS_KEY_F(n);
            return true;
        }
    }
    if (name[0] && !name[1]) {
        *key = (unsigned char)name[0];
        return true;
    }
    return false;
}

static void test_keys_poll(struct terminal_app *a)
{
    size_t used = 0;
    int pushed = 0;
    ssize_t n;

    if (a->test_fd < 0) {
        return;
    }
    n = read(a->test_fd, a->test_buf + a->test_len, sizeof(a->test_buf) - 1 - a->test_len);
    if (n > 0) {
        a->test_len += (size_t)n;
    }
    /* A few keys a tick: the stream holds 32, and a test should not be able
     * to overrun what a person could type. */
    while (used < a->test_len && pushed < 16) {
        char c = a->test_buf[used];
        pos_key_t key;
        unsigned mods = 0;

        if (c == '{') {
            char name[24];
            char *end = memchr(a->test_buf + used, '}', a->test_len - used);
            size_t len;

            if (!end) {
                break; /* the rest of the token has not arrived */
            }
            len = (size_t)(end - (a->test_buf + used)) - 1;
            if (len < sizeof(name)) {
                memcpy(name, a->test_buf + used + 1, len);
                name[len] = '\0';
                if (test_key_token(name, &key, &mods)) {
                    pos_input_push_key_mods(key, mods);
                    pushed++;
                }
            }
            used = (size_t)(end - a->test_buf) + 1;
            continue;
        }
        key = c == '\n' ? LV_KEY_ENTER : (pos_key_t)(unsigned char)c;
        pos_input_push_key_mods(key, 0);
        pushed++;
        used++;
    }
    memmove(a->test_buf, a->test_buf + used, a->test_len - used);
    a->test_len -= used;
}

static void test_keys_close(struct terminal_app *a)
{
    if (a->test_fd >= 0) {
        close(a->test_fd);
        a->test_fd = -1;
    }
}
#else
static void test_keys_open(struct terminal_app *a)
{
    (void)a;
}

static void test_keys_poll(struct terminal_app *a)
{
    (void)a;
}

static void test_keys_close(struct terminal_app *a)
{
    (void)a;
}
#endif

/* ---- the session ----------------------------------------------------------- */

/* The account's login shell, as SSH would start it, in its home. An
 * explicit POCKETOS_TERMINAL_SHELL runs that program instead, not as a login
 * shell (the tests, and anyone who wants another shell). */
static void pick_shell(char *path, size_t n, bool *login, char *home, size_t hn)
{
    const char *over = getenv("POCKETOS_TERMINAL_SHELL");
    const char *env_home = getenv("HOME");
    struct passwd *pw = getpwuid(getuid());

    if (env_home && env_home[0] == '/') {
        snprintf(home, hn, "%s", env_home);
    } else if (pw && pw->pw_dir && pw->pw_dir[0] == '/') {
        snprintf(home, hn, "%s", pw->pw_dir);
    } else {
        snprintf(home, hn, "/");
    }
    if (over && *over) {
        snprintf(path, n, "%s", over);
        *login = false;
        return;
    }
    if (pw && pw->pw_shell && pw->pw_shell[0] == '/' && access(pw->pw_shell, X_OK) == 0) {
        snprintf(path, n, "%s", pw->pw_shell);
    } else {
        snprintf(path, n, "/bin/sh");
    }
    *login = true;
}

static void on_tick(lv_timer_t *t);

static void session_start(int cols, int rows)
{
    char path[256];
    char home[256];
    bool login = false;

    pick_shell(path, sizeof(path), &login, home, sizeof(home));
    bg.live = term_session_open(&bg.session, path, login, home, cols, rows) == 0;
    if (bg.live) {
        bg.opened++;
        bg.timer = lv_timer_create(on_tick, TERMINAL_TICK_MS, NULL);
        bg.paused = false;
    }
}

/* The shell and everything in its session end here (term_pty_close's
 * bounds), the screen and its scrollback are freed, and the timer goes: the
 * next open starts from nothing. Safe to call with no session. */
static void session_end(void)
{
    if (bg.timer) {
        lv_timer_delete(bg.timer);
        bg.timer = NULL;
    }
    if (bg.live) {
        term_session_close(&bg.session);
        bg.live = false;
    }
    pocketos_shell_set_background(TERMINAL_APP_ID, NULL, NULL);
}

/* ---- the sheets: the menu and the confirmations (DS §17.5) ---------------- */

static void panel_refresh(struct terminal_app *a)
{
    const struct term_screen *s = &bg.session.screen;
    char info[160];
    int i;

    if (bg.session.phase == TERM_SESSION_RUNNING) {
        snprintf(info, sizeof(info), "%.64s \xC2\xB7 pid %ld \xC2\xB7 %d\xC3\x97%d \xC2\xB7 %d of %d lines kept",
                 bg.session.path, (long)bg.session.pty.pid, s->cols, s->rows, term_screen_scrollback(s),
                 TERM_SCROLLBACK);
    } else {
        snprintf(info, sizeof(info), "%.64s \xC2\xB7 ended", bg.session.path);
    }
    set_text(a->panel_info, info);
    for (i = 0; i < TERM_TEXT_COUNT; i++) {
        lv_obj_remove_style(a->size_btn[i], pos_style(POS_STYLE_KEY_ENGAGED), 0);
        if (i == (int)prefs.text) {
            pos_style_add(a->size_btn[i], POS_STYLE_KEY_ENGAGED, 0);
        }
    }
    for (i = 0; i < POS_TERM_PALETTE_COUNT; i++) {
        lv_obj_invalidate(a->pal_btn[i]);
    }
    if (prefs.clip_len && bg.session.phase == TERM_SESSION_RUNNING) {
        lv_obj_clear_state(a->paste_btn, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(a->paste_btn, LV_STATE_DISABLED);
    }
    set_text(a->focus_lbl, prefs.focus ? "EXIT FOCUS" : "FOCUS");
}

static void dialog_fill(struct terminal_app *a, enum dialog_kind kind)
{
    char body[360];

    a->dialog_kind = kind;
    if (kind == DIALOG_PASTE) {
        char one[TERM_CLIP_MAX];
        int lines = 0;

        term_clip_sanitize(a->pending, a->pending_len, false, one, sizeof(one), &lines);
        term_clip_sanitize(a->pending, a->pending_len, true, one, sizeof(one), NULL);
        snprintf(body, sizeof(body),
                 "Line breaks are never sent, so nothing runs until you press Enter. The %d lines go in as "
                 "one, joined by spaces:\n\n%.120s%s",
                 lines, one, strlen(one) > 120 ? "..." : "");
        lv_label_set_text(a->dialog_title, "Paste as one line?");
        lv_label_set_text(a->dialog_body, body);
        lv_label_set_text(a->confirm_lbl, "PASTE");
    } else {
        lv_label_set_text(a->dialog_title, "Close the session?");
        lv_label_set_text(a->dialog_body,
                          "The shell and everything it is running end now. The next time Terminal opens, "
                          "it starts a new shell.");
        lv_label_set_text(a->confirm_lbl, "CLOSE SESSION");
    }
}

/* One of the three is up. A sheet lies over the grid, which keeps its size
 * (the program is not told of a menu); its buttons are in the focus group
 * only while it is up and the grid only while none is, so Tab inside a
 * sheet visits its own buttons and nothing behind them. */
static void set_view(struct terminal_app *a, enum terminal_view view)
{
    int i;

    lv_group_remove_obj(a->grid);
    lv_group_remove_obj(a->cancel_btn);
    lv_group_remove_obj(a->confirm_btn);
    for (i = 0; i < a->panel_focus_n; i++) {
        lv_group_remove_obj(a->panel_focus[i]);
    }
    a->view = view;
    a->confirming = view == VIEW_DIALOG && a->dialog_kind == DIALOG_CLOSE;
    if (view != VIEW_GRID) {
        /* The scrim dims the whole body, its padding too: it is the
         * frame's child, drawn past the frame's edges. */
        lv_obj_t *body = lv_obj_get_parent(a->frame);
        lv_area_t b;
        lv_area_t f;

        lv_obj_get_coords(body, &b);
        lv_obj_get_content_coords(a->frame, &f);
        lv_obj_set_size(a->scrim, lv_area_get_width(&b), lv_area_get_height(&b));
        lv_obj_set_pos(a->scrim, b.x1 - f.x1, b.y1 - f.y1);
    }
    set_hidden(a->scrim, view == VIEW_GRID);
    set_hidden(a->panel, view != VIEW_PANEL);
    set_hidden(a->dialog, view != VIEW_DIALOG);
    switch (view) {
    case VIEW_PANEL:
        pocketos_shell_keyboard_hide();
        for (i = 0; i < a->panel_focus_n; i++) {
            pos_input_add_obj(a->panel_focus[i]);
        }
        pos_input_focus(a->done_btn);
        break;
    case VIEW_DIALOG:
        pocketos_shell_keyboard_hide();
        pos_input_add_obj(a->cancel_btn);
        pos_input_add_obj(a->confirm_btn);
        /* Cancel takes the focus first (§17.5). */
        pos_input_focus(a->cancel_btn);
        break;
    default:
        pos_input_add_obj(a->grid);
        pos_input_focus(a->grid);
        lv_obj_invalidate(a->grid);
        break;
    }
}

/* On the timer, never in the event that asked (see enum terminal_want). */
static void apply_want(struct terminal_app *a)
{
    enum terminal_want w = a->want;

    a->want = WANT_NOTHING;
    if (!bg.live) {
        return;
    }
    switch (w) {
    case WANT_CONFIRM:
        if (!a->confirming) {
            dialog_fill(a, DIALOG_CLOSE);
            set_view(a, VIEW_DIALOG);
        }
        break;
    case WANT_PASTE:
        dialog_fill(a, DIALOG_PASTE);
        set_view(a, VIEW_DIALOG);
        break;
    case WANT_PANEL:
        if (a->view == VIEW_GRID) {
            selection_clear(a);
            panel_refresh(a);
            set_view(a, VIEW_PANEL);
        }
        break;
    case WANT_GRID:
        if (a->view != VIEW_GRID) {
            set_view(a, VIEW_GRID);
        }
        break;
    default:
        break;
    }
}

static void go_home(void *user)
{
    (void)user;
    pocketos_shell_go_home();
}

/* CLOSE SESSION, confirmed (or with nothing left running to confirm): the
 * session ends now, on this press and at no other moment, and the app is
 * left - the next open starts a fresh shell. Leaving happens after this
 * event, never inside it: going home destroys the screen this button is on. */
static void close_now(void)
{
    session_end();
    lv_async_call(go_home, NULL);
}

static void on_close_clicked(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    if (!bg.live) {
        return;
    }
    if (bg.session.phase != TERM_SESSION_RUNNING) {
        /* The shell has ended: nothing runs that a confirmation would save. */
        close_now();
        return;
    }
    a->want = WANT_CONFIRM;
}

static void on_cancel(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    a->want = WANT_GRID;
}

static void on_confirm(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    if (a->view != VIEW_DIALOG) {
        return;
    }
    if (a->dialog_kind == DIALOG_PASTE) {
        paste_send(a, a->pending, a->pending_len);
        a->pending_len = 0;
        a->want = WANT_GRID;
        return;
    }
    close_now();
}

static void on_menu(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    a->want = a->view == VIEW_GRID ? WANT_PANEL : WANT_GRID;
}

static void on_size_clicked(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_target(e);
    int i;

    for (i = 0; i < TERM_TEXT_COUNT; i++) {
        if (a->size_btn[i] == t && prefs.text != (enum term_text)i) {
            prefs.text = (enum term_text)i;
            /* Kept if it can be; the running choice holds either way. */
            (void)settings_set(SETTING_TEXT, text_ids[i]);
            a->metrics_pending = true;
            panel_refresh(a);
        }
    }
}

static void on_palette_clicked(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_target(e);
    int i;

    for (i = 0; i < POS_TERM_PALETTE_COUNT; i++) {
        if (a->pal_btn[i] == t && prefs.palette != (enum pos_term_palette)i) {
            prefs.palette = (enum pos_term_palette)i;
            (void)settings_set(SETTING_PALETTE, pos_term_palette_id(prefs.palette));
            lv_obj_invalidate(a->grid);
            panel_refresh(a);
        }
    }
}

static void on_paste_clicked(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    if (prefs.clip_len) {
        paste_begin(a, prefs.clip, prefs.clip_len);
    }
}

static void on_focus_clicked(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    prefs.focus = !prefs.focus;
    a->poll = POLL_TICKS; /* asked of the shell on the next tick */
    a->want = WANT_GRID;
}

/* Back (app.h): out of whatever is up first, as its own way out does - a
 * sheet, a selection, then FOCUS. */
static int terminal_back(void *priv)
{
    struct terminal_app *a = priv;

    if (!a) {
        return 0;
    }
    if (a->view != VIEW_GRID) {
        a->want = WANT_GRID;
        return 1;
    }
    if (a->sel_on) {
        selection_clear(a);
        return 1;
    }
    if (prefs.focus) {
        prefs.focus = false;
        a->poll = POLL_TICKS;
        return 1;
    }
    return 0;
}

/* ---- the timer ----------------------------------------------------------- */

/* How things stand on the shell's side: whether the keyboard base is on
 * (the deck is for when it is not), whether the touch keyboard is up, and
 * whether the grid should have the whole display - asked for with FOCUS, and
 * taken by itself in landscape while the touch keyboard is up, where the
 * header would leave the grid a few lines. */
static void poll_shell(struct terminal_app *a)
{
    struct pocketos_orientation o;
    bool full;

    pocketos_shell_orientation(&o);
    a->base = o.keyboard == POCKETOS_KEYBOARD_PRESENT;
    a->landscape = o.landscape;
    a->kb_visible = pocketos_shell_keyboard_visible() != 0;
    set_hidden(a->kb_btn, !a->kb_visible);
    full = prefs.focus || (a->landscape && a->kb_visible);
    if (full != a->fullscreen) {
        a->fullscreen = full;
        pocketos_shell_set_fullscreen(full);
        pocketui_layout_guard_reset(&a->guard);
        a->layout_pending = true;
        lv_obj_invalidate(a->grid);
    }
}

static void tick(void)
{
    struct terminal_app *a = bg.ui;
    int64_t now = term_pty_now_ms();
    size_t taken;

    if (!bg.live) {
        return;
    }
    if (a) {
        test_keys_poll(a);
        if (a->want != WANT_NOTHING) {
            apply_want(a);
        }
        if (++a->poll >= POLL_TICKS) {
            a->poll = 0;
            poll_shell(a);
        }
        if (a->metrics_pending) {
            apply_metrics(a);
        }
        update_bottom(a);
        if (a->layout_pending) {
            layout(a);
        }
    }
    taken = term_session_pump(&bg.session, a ? TERM_PUMP_BUDGET : DETACHED_PUMP_BUDGET, now);
    if (a) {
        if (taken) {
            a->activity_ms = now;
        }
        refresh(a, now);
        update_rail(a, now);
    } else if (bg.session.phase == TERM_SESSION_ENDED && bg.timer) {
        /* No screen, and the shell has ended and been read to the end:
         * nothing more will come until the app is opened again, and nothing
         * runs behind the other screens: the mark goes. */
        lv_timer_pause(bg.timer);
        bg.paused = true;
        pocketos_shell_set_background(TERMINAL_APP_ID, NULL, NULL);
    }
}

static void on_tick(lv_timer_t *t)
{
    (void)t;
    tick();
}

/* ---- keys ---------------------------------------------------------------- */

static unsigned term_mods(unsigned mods)
{
    return (mods & POS_INPUT_MOD_SHIFT ? TERM_MOD_SHIFT : 0u) | (mods & POS_INPUT_MOD_CTRL ? TERM_MOD_CTRL : 0u) |
           (mods & POS_INPUT_MOD_ALT ? TERM_MOD_ALT : 0u);
}

static enum term_key_kind kind_of(pos_key_t key)
{
    switch (key) {
    case LV_KEY_ENTER: return TERM_KEY_ENTER;
    case LV_KEY_BACKSPACE: return TERM_KEY_BACKSPACE;
    case LV_KEY_NEXT: return TERM_KEY_TAB; /* the keyboard's Tab */
    case LV_KEY_PREV: return TERM_KEY_BACKTAB;
    case LV_KEY_ESC: return TERM_KEY_ESC;
    case LV_KEY_UP: return TERM_KEY_UP;
    case LV_KEY_DOWN: return TERM_KEY_DOWN;
    case LV_KEY_RIGHT: return TERM_KEY_RIGHT;
    case LV_KEY_LEFT: return TERM_KEY_LEFT;
    case LV_KEY_HOME: return TERM_KEY_HOME;
    case LV_KEY_END: return TERM_KEY_END;
    case LV_KEY_DEL: return TERM_KEY_DELETE;
    default:
        if (pos_key_function(key)) {
            /* Fn with a function key (shell_kbd.c): the raw F-key. */
            return (enum term_key_kind)(TERM_KEY_F1 + pos_key_function(key) - 1);
        }
        return key >= 0x20 ? TERM_KEY_CHAR : TERM_KEY_NONE;
    }
}

/* The deck's Ctrl and Alt drawn as they stand: engaged is the accent fill,
 * locked adds the underline (the touch keyboard's Shift, DS §17.3). */
static void mods_show(struct terminal_app *a)
{
    const enum mod_state state[2] = { a->ctrl, a->alt };
    lv_obj_t *const key[2] = { a->deck_key[DECK_CTRL], a->deck_key[DECK_ALT] };
    int i;

    for (i = 0; i < 2; i++) {
        lv_obj_remove_style(key[i], pos_style(POS_STYLE_KEY_ENGAGED), 0);
        lv_obj_remove_style(key[i], pos_style(POS_STYLE_KEY_LOCKED), 0);
        if (state[i] != MOD_OFF) {
            pos_style_add(key[i], POS_STYLE_KEY_ENGAGED, 0);
        }
        if (state[i] == MOD_LOCK) {
            pos_style_add(key[i], POS_STYLE_KEY_LOCKED, 0);
        }
    }
}

/* A tap on a sticky modifier: off to once; once to locked when the second
 * tap is quick, else off (a change of mind); locked to off. */
static void mod_tap(enum mod_state *m, uint32_t *last)
{
    if (*m == MOD_OFF) {
        *m = MOD_ONCE;
    } else if (*m == MOD_ONCE) {
        *m = lv_tick_elaps(*last) <= STICKY_LOCK_MS ? MOD_LOCK : MOD_OFF;
    } else {
        *m = MOD_OFF;
    }
    *last = lv_tick_get();
}

/* One key on its way to the shell, from any source: the physical keyboard,
 * the touch keyboard or the deck. The deck's Ctrl and Alt join it, the
 * view's own keys stop here, and anything else brings the view back to the
 * live screen and goes down the PTY. */
static void send_key(struct terminal_app *a, enum term_key_kind kind, uint32_t cp, unsigned mods)
{
    struct term_key k;
    bool sticky = a->ctrl != MOD_OFF || a->alt != MOD_OFF;
    int page = bg.session.screen.rows > 2 ? bg.session.screen.rows - 1 : 1;

    if (kind == TERM_KEY_NONE) {
        return;
    }
    k.kind = kind;
    k.cp = cp;
    k.mods = mods | (a->ctrl != MOD_OFF ? TERM_MOD_CTRL : 0u) | (a->alt != MOD_OFF ? TERM_MOD_ALT : 0u);

    /* The view's own keys: Shift with Up and Down (half a screen) or with
     * the paging keys, and - once the view is back - the paging keys and
     * Home and End by themselves, which then mean the scrollback's. */
    if ((k.mods & TERM_MOD_SHIFT) && (kind == TERM_KEY_UP || kind == TERM_KEY_DOWN)) {
        int half = page / 2 > 0 ? page / 2 : 1;

        scroll_view(a, kind == TERM_KEY_UP ? half : -half);
        return;
    }
    if (((k.mods & TERM_MOD_SHIFT) || (a->view_back > 0 && !k.mods)) &&
        (kind == TERM_KEY_PAGE_UP || kind == TERM_KEY_PAGE_DOWN)) {
        scroll_view(a, kind == TERM_KEY_PAGE_UP ? page : -page);
        return;
    }
    if (a->view_back > 0 && !k.mods && (kind == TERM_KEY_HOME || kind == TERM_KEY_END)) {
        scroll_to(a, kind == TERM_KEY_HOME ? term_screen_scrollback(&bg.session.screen) : 0);
        return;
    }
    /* Ctrl+Shift+V pastes, as in every desktop terminal. */
    if (kind == TERM_KEY_CHAR && (cp == 'V' || cp == 'v') &&
        (k.mods & (TERM_MOD_CTRL | TERM_MOD_SHIFT)) == (TERM_MOD_CTRL | TERM_MOD_SHIFT)) {
        if (prefs.clip_len) {
            paste_begin(a, prefs.clip, prefs.clip_len);
            if (a->want == WANT_GRID) {
                a->want = WANT_NOTHING; /* it went at once: no sheet is up */
            }
        }
        return;
    }
    selection_clear(a);
    if (a->view_back != 0) {
        scroll_to(a, 0);
    }
    term_session_key(&bg.session, &k);
    a->activity_ms = term_pty_now_ms();
    if (sticky) {
        /* A one-shot modifier is used up; a locked one stays. */
        a->ctrl = a->ctrl == MOD_ONCE ? MOD_OFF : a->ctrl;
        a->alt = a->alt == MOD_ONCE ? MOD_OFF : a->alt;
        mods_show(a);
    }
}

static void on_key(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    const uint32_t *param = lv_event_get_param(e);
    pos_key_t key;
    unsigned mods = 0;

    if (!a || !param || !bg.live || a->view != VIEW_GRID) {
        return;
    }
    if (!pos_input_raw_decode(*param, &key, &mods)) {
        /* An ordinary delivery: only while the grid is not the raw target,
         * which it always is. ASCII and the LV_KEY_* constants only. */
        if (*param >= 0x80) {
            return;
        }
        key = *param;
    }
    send_key(a, kind_of(key), key, term_mods(mods));
}

/* ---- the deck -------------------------------------------------------------- */

static void on_deck_key(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_target(e);
    const struct deck_def *d = NULL;
    int i;

    for (i = 0; i < DECK_KEYS; i++) {
        if (a->deck_key[i] == t) {
            d = &deck_defs[i];
            break;
        }
    }
    if (!d || !bg.live || a->view != VIEW_GRID) {
        return;
    }
    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED_REPEAT && !d->repeat) {
        return;
    }
    switch (d->act) {
    case DA_KEY:
        send_key(a, (enum term_key_kind)d->arg, 0, 0);
        break;
    case DA_CHAR:
        send_key(a, TERM_KEY_CHAR, d->arg, 0);
        break;
    case DA_CTRL:
        mod_tap(&a->ctrl, &a->ctrl_tap);
        mods_show(a);
        break;
    case DA_ALT:
        mod_tap(&a->alt, &a->alt_tap);
        mods_show(a);
        break;
    default:
        prefs.more = !prefs.more;
        a->layout_pending = true;
        break;
    }
}

static void on_keys_clicked(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    prefs.deck = deck_wanted(a) ? DECK_OFF : DECK_ON;
}

static void on_kb_clicked(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    pocketos_shell_keyboard_hide();
    a->poll = POLL_TICKS;
}

/* A shell that ended: the same as Enter, for a finger. */
static void on_restart(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    if (bg.live && bg.session.phase == TERM_SESSION_ENDED) {
        send_key(a, TERM_KEY_ENTER, 0, 0);
    }
}

/* ---- the selection's actions ------------------------------------------------ */

enum { SEL_INSERT = 0, SEL_COPY, SEL_LINE, SEL_CANCEL };

static void on_sel_action(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_target(e);
    char buf[TERM_CLIP_MAX];
    size_t len;

    if (!a->sel_on) {
        return;
    }
    if (t == a->sel_btn[SEL_LINE]) {
        struct term_clip_pos f;
        struct term_clip_pos l;

        term_clip_order(a->sel_a, a->sel_b, &f, &l);
        f.col = 0;
        l.col = bg.session.screen.cols - 1;
        a->sel_a = f;
        a->sel_b = l;
        lv_obj_invalidate(a->grid);
        return;
    }
    len = selection_text(a, buf, sizeof(buf));
    if (t == a->sel_btn[SEL_COPY] && len) {
        char said[40];

        memcpy(prefs.clip, buf, len + 1);
        prefs.clip_len = len;
        snprintf(said, sizeof(said), "COPIED %u", (unsigned)len);
        flash(a, said);
    }
    selection_clear(a);
    if (t == a->sel_btn[SEL_INSERT] && len) {
        paste_begin(a, buf, len);
        if (a->want == WANT_GRID) {
            a->want = WANT_NOTHING;
        }
    }
}

/* ---- touch --------------------------------------------------------------- */

static bool press_point(lv_point_t *p)
{
    lv_indev_t *indev = lv_indev_active();

    if (!indev) {
        return false;
    }
    lv_indev_get_point(indev, p);
    return true;
}

static void on_pressed(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    lv_area_t pill;
    lv_area_t c;
    lv_point_t p;

    a->drag_accum = 0;
    a->drag_travel = 0;
    a->swallow_click = false;
    a->zone = ZONE_TEXT;
    if (!bg.live || !press_point(&p)) {
        return;
    }
    lv_obj_get_coords(a->grid, &c);
    if (pill_area(a, &pill)) {
        lv_area_increase(&pill, PILL_REACH, PILL_REACH);
        if (p.x >= pill.x1 && p.x <= pill.x2 && p.y >= pill.y1 && p.y <= pill.y2) {
            a->zone = ZONE_PILL;
            return;
        }
    }
    if (p.x > c.x2 - SCRUB_W && term_screen_scrollback(&bg.session.screen) > 0) {
        a->zone = ZONE_SCRUB;
    }
}

/* A drag on the right edge: the finger's height is the place in the whole
 * scrollback, top to bottom, as on a scrollbar. */
static void scrub(struct terminal_app *a, const lv_point_t *p)
{
    int max = term_screen_scrollback(&bg.session.screen);
    lv_area_t track;
    lv_area_t thumb;
    int32_t room;
    int32_t y;

    if (!scrollbar_areas(a, &track, &thumb)) {
        return;
    }
    room = lv_area_get_height(&track) - lv_area_get_height(&thumb);
    y = p->y - track.y1 - lv_area_get_height(&thumb) / 2;
    y = y < 0 ? 0 : y > room ? room : y;
    scroll_to(a, room > 0 ? max - (int)((int64_t)y * max / room) : 0);
    lv_obj_invalidate(a->grid);
}

static void on_pressing(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t v;
    lv_point_t p;
    int lines = 0;

    if (!indev || !bg.live) {
        return;
    }
    lv_indev_get_vect(indev, &v);
    lv_indev_get_point(indev, &p);
    a->drag_travel += LV_ABS(v.x) + LV_ABS(v.y);
    if (a->sel_drag) {
        /* The selection runs from the word the press landed on to the cell
         * under the finger, whichever side that is. */
        struct term_clip_pos at = cell_at(a, &p);
        struct term_clip_pos f;
        struct term_clip_pos l;

        term_clip_order(at, a->word_a, &f, &l);
        if (term_clip_contains(a->word_a, a->word_b, at.up, at.col)) {
            f = a->word_a;
            l = a->word_b;
        } else if (f.up == at.up && f.col == at.col) {
            l = a->word_b;
        } else {
            f = a->word_a;
            l = at;
        }
        if (f.up != a->sel_a.up || f.col != a->sel_a.col || l.up != a->sel_b.up || l.col != a->sel_b.col) {
            a->sel_a = f;
            a->sel_b = l;
            lv_obj_invalidate(a->grid);
        }
        return;
    }
    if (a->zone == ZONE_PILL) {
        return;
    }
    if (a->zone == ZONE_SCRUB) {
        if (a->drag_travel > TAP_SLOP) {
            scrub(a, &p);
        }
        return;
    }
    a->drag_accum += v.y;
    /* Dragging down shows older lines, as a list moves under a finger. */
    while (a->drag_accum >= a->cell_h) {
        a->drag_accum -= a->cell_h;
        lines++;
    }
    while (a->drag_accum <= -a->cell_h) {
        a->drag_accum += a->cell_h;
        lines--;
    }
    if (lines) {
        scroll_view(a, lines);
    }
}

/* A finger held still on the text: the word under it is selected, and a
 * drag from there extends the selection. */
static void on_long_pressed(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    lv_point_t p;

    if (!bg.live || bg.session.phase == TERM_SESSION_OFF || a->zone != ZONE_TEXT || a->drag_travel > TAP_SLOP ||
        a->sel_drag || !press_point(&p)) {
        return;
    }
    if (!term_clip_word(&bg.session.screen, cell_at(a, &p), &a->word_a, &a->word_b)) {
        return;
    }
    a->sel_a = a->word_a;
    a->sel_b = a->word_b;
    a->sel_on = true;
    a->sel_drag = true;
    set_hidden(a->selbar, true);
    lv_obj_invalidate(a->grid);
}

static void on_released(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);

    if (a->sel_drag) {
        a->sel_drag = false;
        a->swallow_click = true; /* the click that ends this press made it */
        selbar_show(a);
    }
    if (a->zone == ZONE_SCRUB) {
        a->zone = ZONE_TEXT;
        lv_obj_invalidate(a->grid);
    }
}

static void on_clicked(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    struct pocketos_orientation o;

    if (a->swallow_click) {
        a->swallow_click = false;
        return;
    }
    if (a->drag_travel > TAP_SLOP) {
        return;
    }
    if (a->zone == ZONE_PILL) {
        scroll_to(a, 0);
        return;
    }
    if (a->sel_on) {
        selection_clear(a);
        return;
    }
    /* With the keyboard base attached, the keys are there already. */
    pocketos_shell_orientation(&o);
    if (o.keyboard != POCKETOS_KEYBOARD_PRESENT && !pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_show(POCKETOS_KB_NEWLINE, NULL, a);
        a->poll = POLL_TICKS;
    }
}

/* ---- the screen ------------------------------------------------------------ */

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *row(lv_obj_t *parent, int32_t h, int32_t gap)
{
    lv_obj_t *o = box(parent);

    lv_obj_set_size(o, LV_PCT(100), h);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

/* A button that never takes the focus by a tap: the grid keeps the keys. */
static lv_obj_t *button(lv_obj_t *parent, const char *label, lv_event_cb_t cb, void *user, bool primary)
{
    lv_obj_t *b = pocketui_button(parent, label, cb, user);

    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    if (!primary) {
        lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
        lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY_PRESSED), LV_STATE_PRESSED);
        pos_style_add(b, POS_STYLE_BUTTON_SECONDARY, 0);
        pos_style_add(b, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    }
    /* Where the keyboard's focus is, for a sheet walked with Tab. */
    pos_style_add(b, POS_STYLE_SELECTED, LV_STATE_FOCUS_KEY);
    pos_style_add(b, POS_STYLE_BUTTON_DISABLED, LV_STATE_DISABLED);
    return b;
}

/* A key: a slab, as the touch keyboard's are, that never moves the focus. */
static lv_obj_t *slab(lv_obj_t *parent, const char *label, enum pos_style_role role, lv_obj_t **label_out)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_t *lb = lv_label_create(b);

    lv_obj_remove_style_all(b);
    pos_style_add(b, POS_STYLE_SLAB, 0);
    pos_style_add(b, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_label_set_text(lb, label);
    pos_style_add(lb, role, 0);
    lv_obj_center(lb);
    if (label_out) {
        *label_out = lb;
    }
    return b;
}

static void panel_focusable(struct terminal_app *a, lv_obj_t *o)
{
    if (a->panel_focus_n < PANEL_FOCUS_MAX) {
        a->panel_focus[a->panel_focus_n++] = o;
    }
    /* Esc and any other way out close the sheet (§17.5). */
    lv_obj_add_event_cb(o, on_cancel, LV_EVENT_CANCEL, a);
}

static void build_rail(struct terminal_app *a)
{
    lv_obj_t *lb;

    a->rail = row(a->frame, RAIL_H, 10);
    lv_obj_set_style_pad_left(a->rail, GRID_PAD + 2, 0);

    a->rail_dot = box(a->rail);
    lv_obj_set_size(a->rail_dot, 8, 8);
    lv_obj_set_style_radius(a->rail_dot, 4, 0);
    lv_obj_set_style_bg_opa(a->rail_dot, LV_OPA_COVER, 0);
    a->dot_token = -1;

    a->rail_state = pocketui_label(a->rail, "", POS_STYLE_CAPTION);
    pos_obj_paint(a->rail_state, POS_PAINT_TEXT, POS_COLOR_TEXT_PRIMARY, 0, 0);
    a->rail_meta = pocketui_label(a->rail, "", POS_STYLE_CAPTION);
    lv_obj_set_width(a->rail_meta, 1);
    lv_obj_set_flex_grow(a->rail_meta, 1);
    lv_label_set_long_mode(a->rail_meta, LV_LABEL_LONG_CLIP);

    /* Hides the touch keyboard: there only while it is up. */
    a->kb_btn = slab(a->rail, LV_SYMBOL_KEYBOARD "  " LV_SYMBOL_DOWN, POS_STYLE_SYMBOL, NULL);
    lv_obj_set_size(a->kb_btn, RAIL_BTN_W + 32, RAIL_BTN_H);
    lv_obj_set_ext_click_area(a->kb_btn, (POCKETUI_TOUCH_MIN - RAIL_BTN_H) / 2);
    lv_obj_add_event_cb(a->kb_btn, on_kb_clicked, LV_EVENT_CLICKED, a);
    lv_obj_add_flag(a->kb_btn, LV_OBJ_FLAG_HIDDEN);

    /* Shows and hides the deck. */
    a->keys_btn = slab(a->rail, "KEYS", POS_STYLE_CAPTION, &lb);
    lv_obj_set_size(a->keys_btn, RAIL_BTN_W + 32, RAIL_BTN_H);
    lv_obj_set_ext_click_area(a->keys_btn, (POCKETUI_TOUCH_MIN - RAIL_BTN_H) / 2);
    lv_obj_align(lb, LV_ALIGN_LEFT_MID, 12, 0);
    a->keys_glyph = lv_label_create(a->keys_btn);
    pos_style_add(a->keys_glyph, POS_STYLE_SYMBOL, 0);
    lv_label_set_text(a->keys_glyph, LV_SYMBOL_UP);
    lv_obj_align(a->keys_glyph, LV_ALIGN_RIGHT_MID, -10, 0);
    lv_obj_add_event_cb(a->keys_btn, on_keys_clicked, LV_EVENT_CLICKED, a);

    a->menu_btn = slab(a->rail, LV_SYMBOL_BARS, POS_STYLE_SYMBOL, NULL);
    lv_obj_set_size(a->menu_btn, RAIL_BTN_W, RAIL_BTN_H);
    lv_obj_set_ext_click_area(a->menu_btn, (POCKETUI_TOUCH_MIN - RAIL_BTN_H) / 2);
    lv_obj_add_event_cb(a->menu_btn, on_menu, LV_EVENT_CLICKED, a);
}

static void build_deck(struct terminal_app *a)
{
    static const enum pos_style_role look[3] = { POS_STYLE_BUTTON_LABEL, POS_STYLE_VALUE, POS_STYLE_SYMBOL };
    int i;

    a->deck = box(a->frame);
    lv_obj_set_size(a->deck, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->deck, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_top(a->deck, DECK_PAD_TOP, 0);
    lv_obj_set_style_pad_row(a->deck, KEY_GAP, 0);
    lv_obj_set_style_pad_column(a->deck, KEY_GAP, 0);
    for (i = 0; i < DECK_KEYS; i++) {
        lv_obj_t *k = slab(a->deck, deck_defs[i].label, look[deck_defs[i].look], NULL);

        lv_obj_set_size(k, KEY_MIN_W, KEY_H);
        /* Pressed, not clicked: a key acts as it goes down, as a real one
         * does, and an arrow held down repeats. */
        lv_obj_add_event_cb(k, on_deck_key, LV_EVENT_PRESSED, a);
        lv_obj_add_event_cb(k, on_deck_key, LV_EVENT_LONG_PRESSED_REPEAT, a);
        a->deck_key[i] = k;
    }
    lv_obj_add_flag(a->deck, LV_OBJ_FLAG_HIDDEN);

    /* In the deck's place once the shell has ended. */
    a->endbar = row(a->frame, ACTION_H + DECK_PAD_TOP, 8);
    lv_obj_set_style_pad_top(a->endbar, DECK_PAD_TOP, 0);
    a->restart_btn = button(a->endbar, "NEW SHELL", on_restart, a, true);
    lv_obj_set_height(a->restart_btn, ACTION_H);
    lv_obj_set_flex_grow(a->restart_btn, 2);
    a->end_close_btn = button(a->endbar, "CLOSE", on_close_clicked, a, false);
    lv_obj_set_height(a->end_close_btn, ACTION_H);
    lv_obj_set_flex_grow(a->end_close_btn, 1);
    lv_obj_add_flag(a->endbar, LV_OBJ_FLAG_HIDDEN);
}

static void build_selbar(struct terminal_app *a)
{
    static const char *const names[4] = { "INSERT", "COPY", "LINE", LV_SYMBOL_CLOSE };
    int i;

    a->selbar = box(a->frame);
    pos_style_add(a->selbar, POS_STYLE_SLAB, 0);
    pos_style_add(a->selbar, POS_STYLE_PANEL, 0);
    lv_obj_set_style_bg_opa(a->selbar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(a->selbar, 6, 0);
    lv_obj_set_size(a->selbar, LV_PCT(100), ACTION_H + 12);
    lv_obj_set_flex_flow(a->selbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(a->selbar, 6, 0);
    lv_obj_add_flag(a->selbar, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_HIDDEN);
    for (i = 0; i < 4; i++) {
        a->sel_btn[i] = button(a->selbar, names[i], on_sel_action, a, i == SEL_INSERT);
        lv_obj_set_height(a->sel_btn[i], LV_PCT(100));
        lv_obj_set_flex_grow(a->sel_btn[i], i == SEL_CANCEL ? 1 : 2);
    }
    pos_style_add(lv_obj_get_child(a->sel_btn[SEL_CANCEL], 0), POS_STYLE_SYMBOL, 0);
}

/* A palette, drawn in itself: its ground, its name in its text colour, and
 * the six ANSI hues as it shows them. */
static void swatch_draw(lv_event_t *e)
{
    struct terminal_app *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_font_t *font = mono_at(14);
    enum pos_term_palette p = POS_TERM_PALETTE_DOORS;
    lv_area_t c;
    lv_area_t r;
    int i;

    for (i = 0; i < POS_TERM_PALETTE_COUNT; i++) {
        if (a->pal_btn[i] == t) {
            p = (enum pos_term_palette)i;
        }
    }
    lv_obj_get_coords(t, &c);
    fill(layer, &c, pos_term_ink(p, POS_TERM_INK_BG), POCKETUI_RADIUS, LV_OPA_COVER);
    if (p == prefs.palette) {
        outline(layer, &c, pos_theme_color(POS_COLOR_ACCENT_PRIMARY), POCKETUI_RADIUS, 2, LV_OPA_COVER);
    } else {
        outline(layer, &c, pos_theme_color(POS_COLOR_LINE), POCKETUI_RADIUS, 1, LV_OPA_COVER);
    }
    r = c;
    r.x1 += 12;
    r.y1 += 10;
    text(layer, font, pos_term_ink(p, POS_TERM_INK_FG), pos_term_palette_name(p), &r, LV_TEXT_ALIGN_LEFT);
    for (i = 0; i < 6; i++) {
        lv_area_t dot = { c.x1 + 12 + i * 12, c.y2 - 20, c.x1 + 12 + i * 12 + 7, c.y2 - 13 };

        if (dot.x2 < c.x2 - 8) {
            fill(layer, &dot, pos_term_ink(p, (unsigned)i + 1u), 2, LV_OPA_COVER);
        }
    }
}

/* The menu's two captions share one column, as wide as the wider word in
 * the caption face as it is now: at Large a fixed width broke COLOUR in two
 * (seen on Unit A, 2026-12-02). */
static void panel_captions_fit(struct terminal_app *a)
{
    int32_t w = 0;
    int i;

    for (i = 0; i < 2; i++) {
        int32_t t = pocketui_text_width(a->panel_cap[i], lv_label_get_text(a->panel_cap[i]));

        w = t > w ? t : w;
    }
    for (i = 0; i < 2; i++) {
        lv_obj_set_width(a->panel_cap[i], w + 10);
    }
}

static lv_obj_t *panel_row(lv_obj_t *panel, const char *caption, int32_t h, lv_obj_t **cap)
{
    lv_obj_t *r = row(panel, h, 6);

    *cap = pocketui_label(r, caption, POS_STYLE_CAPTION);
    return r;
}

static void build_panel(struct terminal_app *a)
{
    lv_obj_t *r;
    int i;

    /* What a sheet lies on: the grid dimmed, and a tap on it closes. */
    a->scrim = box(a->frame);
    pos_style_add(a->scrim, POS_STYLE_SCREEN_OFF, 0);
    lv_obj_set_style_bg_opa(a->scrim, LV_OPA_50, 0);
    lv_obj_set_size(a->scrim, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(a->scrim, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->scrim, on_cancel, LV_EVENT_CLICKED, a);

    a->panel = box(a->frame);
    pos_style_add(a->panel, POS_STYLE_KB_SHEET, 0);
    lv_obj_set_size(a->panel, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(a->panel, 14, 0);
    lv_obj_set_style_pad_bottom(a->panel, 2, 0);
    lv_obj_set_style_pad_row(a->panel, 10, 0);
    lv_obj_add_flag(a->panel, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(a->panel, LV_ALIGN_BOTTOM_MID, 0, 0);

    a->panel_info = pocketui_label(a->panel, "", POS_STYLE_CAPTION);
    lv_obj_set_width(a->panel_info, LV_PCT(100));
    lv_label_set_long_mode(a->panel_info, LV_LABEL_LONG_DOT);
    pocketui_label_fit(a->panel_info, 1);

    r = panel_row(a->panel, "TEXT", KEY_H, &a->panel_cap[0]);
    for (i = 0; i < TERM_TEXT_COUNT; i++) {
        a->size_btn[i] = slab(r, text_names[i], POS_STYLE_BUTTON_LABEL, NULL);
        lv_obj_set_height(a->size_btn[i], KEY_H);
        lv_obj_set_flex_grow(a->size_btn[i], i == TERM_TEXT_AUTO ? 3 : 2);
        pos_style_add(a->size_btn[i], POS_STYLE_SELECTED, LV_STATE_FOCUS_KEY);
        lv_obj_add_event_cb(a->size_btn[i], on_size_clicked, LV_EVENT_CLICKED, a);
        panel_focusable(a, a->size_btn[i]);
    }

    r = panel_row(a->panel, "COLOUR", 64, &a->panel_cap[1]);
    for (i = 0; i < POS_TERM_PALETTE_COUNT; i++) {
        a->pal_btn[i] = lv_button_create(r);
        lv_obj_remove_style_all(a->pal_btn[i]);
        lv_obj_clear_flag(a->pal_btn[i], LV_OBJ_FLAG_CLICK_FOCUSABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_height(a->pal_btn[i], 64);
        lv_obj_set_flex_grow(a->pal_btn[i], 1);
        pos_style_add(a->pal_btn[i], POS_STYLE_SELECTED, LV_STATE_FOCUS_KEY);
        pos_style_add(a->pal_btn[i], POS_STYLE_SELECTED, LV_STATE_PRESSED);
        lv_obj_add_event_cb(a->pal_btn[i], swatch_draw, LV_EVENT_DRAW_MAIN, a);
        lv_obj_add_event_cb(a->pal_btn[i], on_palette_clicked, LV_EVENT_CLICKED, a);
        panel_focusable(a, a->pal_btn[i]);
    }

    r = row(a->panel, ACTION_H, 8);
    a->paste_btn = button(r, "PASTE", on_paste_clicked, a, false);
    lv_obj_set_height(a->paste_btn, ACTION_H);
    lv_obj_set_flex_grow(a->paste_btn, 1);
    panel_focusable(a, a->paste_btn);
    a->focus_btn = button(r, "FOCUS", on_focus_clicked, a, false);
    lv_obj_set_height(a->focus_btn, ACTION_H);
    lv_obj_set_flex_grow(a->focus_btn, 1);
    a->focus_lbl = lv_obj_get_child(a->focus_btn, 0);
    panel_focusable(a, a->focus_btn);

    r = row(a->panel, ACTION_H, 8);
    a->close_btn = button(r, "CLOSE SESSION", on_close_clicked, a, false);
    lv_obj_set_height(a->close_btn, ACTION_H);
    lv_obj_set_flex_grow(a->close_btn, 1);
    panel_focusable(a, a->close_btn);
    a->done_btn = button(r, "DONE", on_cancel, a, true);
    lv_obj_set_height(a->done_btn, ACTION_H);
    lv_obj_set_flex_grow(a->done_btn, 1);
    panel_focusable(a, a->done_btn);
    panel_captions_fit(a);
}

static void build_dialog(struct terminal_app *a)
{
    lv_obj_t *buttons;

    a->dialog = box(a->frame);
    pos_style_add(a->dialog, POS_STYLE_SLAB, 0);
    pos_style_add(a->dialog, POS_STYLE_PANEL, 0);
    lv_obj_set_style_bg_opa(a->dialog, LV_OPA_COVER, 0);
    lv_obj_set_size(a->dialog, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(a->dialog, 520, 0);
    lv_obj_set_flex_flow(a->dialog, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(a->dialog, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(a->dialog, LV_ALIGN_CENTER, 0, 0);

    a->dialog_title = pocketui_label(a->dialog, "", POS_STYLE_TITLE);
    lv_label_set_long_mode(a->dialog_title, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(a->dialog_title, LV_PCT(100));
    a->dialog_body = pocketui_label(a->dialog, "", POS_STYLE_TEXT_SECONDARY);
    lv_label_set_long_mode(a->dialog_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(a->dialog_body, LV_PCT(100));
    lv_obj_set_style_pad_top(a->dialog_body, 12, 0);
    lv_obj_set_style_pad_bottom(a->dialog_body, 20, 0);

    buttons = box(a->dialog);
    lv_obj_set_size(buttons, LV_PCT(100), ACTION_H);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(buttons, 8, 0);
    /* Cancel first and accented: closing ends programs, which cannot be
     * undone (§17.5, the power-off case), and a paste cannot be taken back
     * either. */
    a->cancel_btn = button(buttons, "CANCEL", on_cancel, a, true);
    lv_obj_set_height(a->cancel_btn, LV_PCT(100));
    lv_obj_set_flex_grow(a->cancel_btn, 1);
    a->confirm_btn = button(buttons, "CLOSE SESSION", on_confirm, a, false);
    lv_obj_set_height(a->confirm_btn, LV_PCT(100));
    lv_obj_set_flex_grow(a->confirm_btn, 1);
    a->confirm_lbl = lv_obj_get_child(a->confirm_btn, 0);
    /* Esc and any other way out are Cancel (§17.5). */
    lv_obj_add_event_cb(a->cancel_btn, on_cancel, LV_EVENT_CANCEL, a);
    lv_obj_add_event_cb(a->confirm_btn, on_cancel, LV_EVENT_CANCEL, a);
}

static void *terminal_create(lv_obj_t *root)
{
    struct terminal_app *a = calloc(1, sizeof(*a));
    int cols;
    int rows;

    if (!a) {
        return NULL;
    }
    prefs_load();
    set_font(a, mono_font());
    a->reduced_motion = pocketos_shell_reduced_motion() != 0;
    a->activity_ms = term_pty_now_ms();
    a->poll = POLL_TICKS;
    {
        /* Known before the first frame, so the deck is there or not from
         * the start rather than arriving a tick later. */
        struct pocketos_orientation o;

        pocketos_shell_orientation(&o);
        a->base = o.keyboard == POCKETOS_KEYBOARD_PRESENT;
    }

    a->frame = box(root);
    lv_obj_set_size(a->frame, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(a->frame, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(a->frame, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    a->grid = box(a->frame);
    lv_obj_set_width(a->grid, LV_PCT(100));
    lv_obj_set_flex_grow(a->grid, 1);
    lv_obj_clear_flag(a->grid, LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER |
                                   LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_add_flag(a->grid, LV_OBJ_FLAG_CLICKABLE);
    pos_theme_watch(a->grid);
    build_rail(a);
    build_deck(a);
    build_selbar(a);
    build_panel(a);
    build_dialog(a);
    pos_style_hold_small(a->rail, NULL);
    pos_style_hold_small(a->deck, NULL);
    set_hidden(a->deck, !deck_wanted(a));
    lv_label_set_text(a->keys_glyph, deck_wanted(a) ? LV_SYMBOL_DOWN : LV_SYMBOL_UP);

    lv_obj_update_layout(a->frame);
    apply_insets(a);
    deck_layout(a);
    lv_obj_update_layout(a->frame);
    measure(a, &cols, &rows);

    if (!bg.live) {
        if (!cols) {
            /* Not sized yet; the first tick lays it out and resizes. */
            cols = 80;
            rows = 24;
            a->layout_pending = true;
        }
        session_start(cols, rows);
    } else {
        /* The session that was left running: the same screen, in this
         * screen's cells (the text size may have changed meanwhile), live. */
        if (!cols) {
            a->layout_pending = true;
        } else if (cols != bg.session.screen.cols || rows != bg.session.screen.rows) {
            term_session_resize(&bg.session, cols, rows);
        }
        if (bg.timer) {
            lv_timer_resume(bg.timer);
            bg.paused = false;
        }
    }
    bg.ui = a;
    /* On screen: not in the background any more. */
    pocketos_shell_set_background(TERMINAL_APP_ID, NULL, NULL);
    if (bg.live) {
        a->seen_scrolled = bg.session.screen.scrolled;
        term_screen_clear_damage(&bg.session.screen);
    }

    lv_obj_add_event_cb(a->grid, grid_draw, LV_EVENT_DRAW_MAIN, a);
    lv_obj_add_event_cb(a->grid, on_key, LV_EVENT_KEY, a);
    lv_obj_add_event_cb(a->grid, on_pressed, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->grid, on_pressing, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->grid, on_long_pressed, LV_EVENT_LONG_PRESSED, a);
    lv_obj_add_event_cb(a->grid, on_released, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->grid, on_released, LV_EVENT_PRESS_LOST, a);
    lv_obj_add_event_cb(a->grid, on_clicked, LV_EVENT_CLICKED, a);
    lv_obj_add_event_cb(a->frame, on_frame_size, LV_EVENT_SIZE_CHANGED, a);
    a->listening = pos_theme_add_listener(on_theme, a) == 0;

    pos_input_add_obj(a->grid);
    pos_input_focus(a->grid);
    pos_input_set_raw_target(a->grid);

    test_keys_open(a);
    /* The whole grid is drawn next, cursor included, where the cursor is
     * now: that is what refresh() must repaint when it moves. Not "nowhere"
     * (-1): a new session's first frame draws the cursor at the top-left
     * before the shell writes anything, and output that moves it without
     * touching row 0 (a login banner, a prompt starting with a new line)
     * would leave that block behind. */
    a->drawn_cy = bg.live ? bg.session.screen.cy : -1;
    a->drawn_cx = bg.live ? bg.session.screen.cx : 0;
    a->drawn_cursor = bg.live && cursor_shown(a);
    a->drawn_blink = true;
    lv_obj_invalidate(a->grid);
    if (bg.live) {
        update_bottom(a);
        update_rail(a, a->activity_ms);
        set_hint(a);
    }
    return a;
}

/* Leaving the app takes the screen away and leaves the session running. An
 * ended shell is not kept: there is nothing in it to come back to but its
 * last words, and the next open should be a working shell. A kept one is
 * marked; the next open, session_end() and tick() clear the mark. */
static void terminal_destroy(void *priv)
{
    struct terminal_app *a = priv;

    if (!a) {
        return;
    }
    lv_obj_remove_event_cb_with_user_data(a->grid, NULL, a);
    lv_obj_remove_event_cb_with_user_data(a->frame, NULL, a);
    if (a->listening) {
        pos_theme_remove_listener(on_theme, a);
    }
    if (pos_input_raw_target() == a->grid) {
        pos_input_set_raw_target(NULL);
    }
    test_keys_close(a);
    if (bg.ui == a) {
        bg.ui = NULL;
    }
    if (bg.live && bg.session.phase != TERM_SESSION_RUNNING) {
        session_end();
    } else if (bg.live) {
        pocketos_shell_set_background(TERMINAL_APP_ID, TERMINAL_BACKGROUND_LABEL, TERMINAL_BACKGROUND_HELP);
    }
    if (a->hint) {
        pocketos_shell_set_status_hint("");
    }
    free(a);
}

/* The Doors shell is stopping or re-executing itself (app.h): the session
 * ends now, cleanly, rather than by an exec closing its PTY. */
static void terminal_shutdown(void)
{
    session_end();
}

/* ---- for the tests (terminal_app.h) --------------------------------------- */

const struct term_session *terminal_app_session(void *priv)
{
    (void)priv;
    return bg.live ? &bg.session : NULL;
}

bool terminal_app_layout_pending(void *priv)
{
    return priv ? ((struct terminal_app *)priv)->layout_pending : false;
}

int terminal_app_view_back(void *priv)
{
    return priv ? ((struct terminal_app *)priv)->view_back : 0;
}

lv_obj_t *terminal_app_grid(void *priv)
{
    return priv ? ((struct terminal_app *)priv)->grid : NULL;
}

lv_obj_t *terminal_app_close_button(void *priv)
{
    return priv ? ((struct terminal_app *)priv)->close_btn : NULL;
}

lv_obj_t *terminal_app_confirm_button(void *priv, bool close)
{
    struct terminal_app *a = priv;

    return a ? (close ? a->confirm_btn : a->cancel_btn) : NULL;
}

bool terminal_app_confirming(void *priv)
{
    return priv ? ((struct terminal_app *)priv)->confirming : false;
}

const char *terminal_app_bar_text(void *priv)
{
    return priv ? lv_label_get_text(((struct terminal_app *)priv)->rail_state) : NULL;
}

lv_obj_t *terminal_app_control(void *priv, const char *name)
{
    struct terminal_app *a = priv;
    int i;

    if (!a || !name) {
        return NULL;
    }
    if (strncmp(name, "key:", 4) == 0) {
        for (i = 0; i < DECK_KEYS; i++) {
            if (strcmp(deck_defs[i].label, name + 4) == 0) {
                return a->deck_key[i];
            }
        }
        return strcmp(name + 4, "MORE") == 0 ? a->deck_key[DECK_MORE] : NULL;
    }
    if (strncmp(name, "text:", 5) == 0) {
        for (i = 0; i < TERM_TEXT_COUNT; i++) {
            if (strcmp(text_ids[i], name + 5) == 0) {
                return a->size_btn[i];
            }
        }
        return NULL;
    }
    if (strncmp(name, "palette:", 8) == 0) {
        for (i = 0; i < POS_TERM_PALETTE_COUNT; i++) {
            if (strcmp(pos_term_palette_id((enum pos_term_palette)i), name + 8) == 0) {
                return a->pal_btn[i];
            }
        }
        return NULL;
    }
    {
        const struct {
            const char *name;
            lv_obj_t *obj;
        } named[] = {
            { "rail", a->rail },           { "deck", a->deck },           { "menu", a->menu_btn },
            { "keys", a->keys_btn },       { "kb", a->kb_btn },           { "panel", a->panel },
            { "dialog", a->dialog },       { "done", a->done_btn },       { "paste", a->paste_btn },
            { "focus", a->focus_btn },     { "restart", a->restart_btn }, { "end-close", a->end_close_btn },
            { "selbar", a->selbar },       { "sel:insert", a->sel_btn[SEL_INSERT] },
            { "sel:copy", a->sel_btn[SEL_COPY] }, { "sel:line", a->sel_btn[SEL_LINE] },
            { "sel:cancel", a->sel_btn[SEL_CANCEL] }, { "endbar", a->endbar },
        };

        for (i = 0; i < (int)(sizeof(named) / sizeof(named[0])); i++) {
            if (strcmp(named[i].name, name) == 0) {
                return named[i].obj;
            }
        }
    }
    return NULL;
}

int terminal_app_view(void *priv)
{
    return priv ? (int)((struct terminal_app *)priv)->view : 0;
}

const char *terminal_app_clipboard(void)
{
    return prefs.clip;
}

bool terminal_app_selecting(void *priv)
{
    return priv ? ((struct terminal_app *)priv)->sel_on : false;
}

void terminal_app_cell(void *priv, int32_t *w, int32_t *h)
{
    struct terminal_app *a = priv;

    *w = a ? a->cell_w : 0;
    *h = a ? a->cell_h : 0;
}

unsigned terminal_app_sessions_started(void)
{
    return bg.opened;
}

bool terminal_app_timer_running(void)
{
    return bg.timer && !bg.paused;
}

void terminal_app_tick_now(void *priv)
{
    (void)priv;
    tick();
}

LV_IMAGE_DECLARE(pos_app_icon_terminal);

const struct pocketos_app app_terminal = {
    .id = "terminal",
    .name = "Terminal",
    /* The launcher draws the Doors icon (DS section 20); the glyph is the
     * text fallback. */
    .icon = LV_SYMBOL_KEYBOARD,
    .icon_mask = &pos_app_icon_terminal,
    .create = terminal_create,
    .tick = NULL,
    .destroy = terminal_destroy,
    /* No chrome or header declared: the shell's header and status cluster,
     * as every tool has, and the grid takes the whole body under them. */
    .back = terminal_back,
    .shutdown = terminal_shutdown,
};
