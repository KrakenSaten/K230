/*
 * PocketCalculator: a display and a keypad. Simple, not scientific - the
 * four operations with ordinary precedence, percent, a decimal point, +/-,
 * backspace and clear - and nothing kept: closing the app forgets the
 * calculation and its history, and tests/calculator_lint.sh fails the build
 * if a store, a clock or a socket ever appears here.
 *
 * This file is the screen and nothing else. Every decision about what a key
 * does belongs to calc_engine.c, every decision about what the display says
 * to calc_view.c, what is remembered to calc_history.c, and all three are
 * pure and tested on the host; what is here is the display, twenty keys, the
 * tape and the one place keys arrive.
 *
 * CALCULATOR 2.0 (DS section 66). The number is drawn in the display
 * numerals at the largest of two sizes that fits, its thousands set apart,
 * and falls back to the type it always had when it is too long for either or
 * is not a plain number. Above it is the expression, and above that the
 * tape: the calculations of this opening of the app, newest nearest the
 * number, each a key that brings its result back.
 *
 * INPUT. The keypad is the input, so no touch keyboard is shown or asked
 * for. The display panel is the single object in the shell's focus group
 * (DS v0.1 section 17.2), and whatever key the stream delivers to it - from
 * the simulator's keyboard, a physical keyboard or anything else that pushes
 * into pos_input - goes through calc_view_action_for_key() into the same
 * calc_apply() a tap on the keypad reaches. Nothing here knows or asks where
 * a key came from (section 17.4). Neither the keypad's keys nor the tape's
 * rows take focus when tapped, so typing and tapping can be mixed freely and
 * the sink never loses the keys.
 *
 * No focus ring is drawn on the sink. It is the only focusable object and is
 * focused for as long as the app is open, so a ring would be permanent and
 * would say nothing.
 *
 * MOTION. A key press is the pressed role style while a finger is down and a
 * redrawn display when it lifts, both immediate. One thing moves: when =
 * gives a result, the two lines come up from 40 % to full in 140 ms, so the
 * eye is told the answer has arrived. The result is already the result when
 * it starts, and with reduced motion on (DS section 12) there is none.
 *
 * LAYOUT. One screen in two shapes, chosen from the box the app is given and
 * chosen again whenever that box changes size (see "the layout" below): the
 * display above the keypad when the box is tall, beside it when the box is
 * wide. The orientation is the system's (DS section 21.2); nothing here asks
 * what it is, only how much room there is.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "calc_app.h"
#include "calc_history.h"
#include "calc_view.h"

#include "app.h"
#include "pocketui.h"

#include <string.h>

/* The view names LVGL's three non-printing keys by number so that it can be
 * tested without LVGL. If LVGL ever renumbers them, this stops the build
 * rather than the Enter key. */
_Static_assert(CALC_KEY_ENTER == LV_KEY_ENTER, "calc_view.h Enter is not LVGL's");
_Static_assert(CALC_KEY_ESC == LV_KEY_ESC, "calc_view.h Esc is not LVGL's");
_Static_assert(CALC_KEY_BACKSPACE == LV_KEY_BACKSPACE, "calc_view.h Backspace is not LVGL's");

/* The keypad when the box is tall: four columns across the 528 px body (568
 * less the 20 px side padding of DS section 7), 8 px apart - the paired-button
 * gap of the same section - so each key is (528 - 3 * 8) / 4 = 126 px wide.
 * Five rows of 128 px with the same gap make the keypad 5 * 128 + 4 * 8 = 672
 * px tall: keys twice the 64 px minimum in height and nearly so in width, on
 * a keypad a thumb works from the foot of the panel. */
#define KEY_H 128
#define KEY_GAP 8
#define KEY_RADIUS 18
#define PAD_H (CALC_PAD_ROWS * KEY_H + (CALC_PAD_ROWS - 1) * KEY_GAP)
_Static_assert(KEY_H >= POCKETUI_TOUCH_MIN, "a key must meet the DS 64 px touch minimum");

/* Five rows at the touch minimum and their gaps. A wide box gets the display
 * beside the keypad only when it is at least this tall, so that no key there
 * can come out under 64 px (see "the layout" for what a shorter box gets). */
#define PAD_MIN_H (CALC_PAD_ROWS * POCKETUI_TOUCH_MIN + (CALC_PAD_ROWS - 1) * KEY_GAP)

/* The display. The number's line is as tall as the larger display numerals
 * need, whatever is drawn in it, so nothing moves when the number changes
 * size. */
#define NUMBER_H 112
#define DISPLAY_LINE_GAP 6
#define DISPLAY_PAD_X 8
/* A row of the tape: a key, so a finger's height. */
#define TAPE_ROW_H POCKETUI_TOUCH_MIN

/* Room left beside the fitted expression. Its glyph widths are summed the
 * way LVGL lays them out, but kerning is not, and a line two pixels too wide
 * would be clipped instead of ellipsised. */
#define FIT_SLACK 4

/* The result arriving. */
#define ARRIVE_MS 140

struct calc_app {
    struct calc_engine engine;
    struct calc_history history;
    lv_obj_t *screen;
    lv_obj_t *frame;      /* the app's own box in the body: display and keypad */
    lv_obj_t *display;    /* the panel: the tape, both lines, and the key sink */
    lv_obj_t *keypad;
    /* What the layout in force was chosen from, and the one place that
     * decides whether a pass is needed at all (pocketui.h). */
    struct pocketui_layout_guard layout_guard;
    lv_obj_t *expression; /* the line above */
    lv_obj_t *number;     /* the main line */
    lv_obj_t *hint;       /* under an error: how to leave it */
    lv_obj_t *tape;       /* the history, scrolling */
    lv_obj_t *tape_clear;
    lv_obj_t *tape_row[CALC_HISTORY_ITEMS];
    lv_obj_t *key[CALC_PAD_KEYS];
    /* The whole expression, before it is fitted to the line. Kept so a
     * theme or mode change, which can change the line's font, can fit it
     * again without asking the engine. */
    char expression_text[CALC_EXPRESSION_MAX];
    /* How the number was last drawn: enum calc_app_numerals. */
    int numerals;
};

static void set_text(lv_obj_t *label, const char *text)
{
    if (label && strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---- the number, drawn ------------------------------------------------- *
 *
 * The display numerals are the environment's clock digits: two sizes of one
 * face that hold the digits and the minus and nothing else. So a plain number
 * is set here glyph by glyph - the point as a dot, the thousands a sliver
 * apart, a % in the accent - and anything else (an exponent, the words of an
 * error, a number too long for either size) is left to the label's own type,
 * which is the 48 px the calculator always had.
 *
 * The label still holds the text, whatever draws it: it is what the tests
 * read, and what the layout audit measures. */

static const lv_font_t *role_font(enum pos_style_role role)
{
    lv_style_value_t v;

    if (lv_style_get_prop(pos_style(role), LV_STYLE_TEXT_FONT, &v) == LV_STYLE_RES_FOUND) {
        return v.ptr;
    }
    return NULL;
}

struct numerals {
    const lv_font_t *font;   /* digits and minus */
    const lv_font_t *suffix; /* the % */
    int32_t dot;             /* the point's diameter */
    int32_t dot_side;        /* and the room either side of it */
    int32_t group_gap;       /* between thousands */
    int32_t suffix_gap;
};

static bool numerals_for(int which, struct numerals *n)
{
    memset(n, 0, sizeof(*n));
    if (which == CALC_NUMERALS_LARGE) {
        n->font = role_font(POS_STYLE_ENV_CLOCK_LARGE);
        n->suffix = role_font(POS_STYLE_HERO_48);
        n->dot = 12;
        n->dot_side = 7;
        n->group_gap = 14;
        n->suffix_gap = 8;
    } else {
        n->font = role_font(POS_STYLE_ENV_CLOCK);
        n->suffix = role_font(POS_STYLE_HERO_40);
        n->dot = 8;
        n->dot_side = 5;
        n->group_gap = 9;
        n->suffix_gap = 6;
    }
    return n->font && n->suffix;
}

static void draw_glyph(lv_layer_t *layer, const lv_font_t *font, char ch, lv_color_t color, lv_opa_t opa,
                       int32_t x, int32_t w, int32_t top)
{
    char text[2] = { ch, 0 };
    lv_draw_label_dsc_t dsc;
    lv_area_t a;

    lv_draw_label_dsc_init(&dsc);
    dsc.text = text;
    dsc.text_local = 1;
    dsc.font = font;
    dsc.color = color;
    dsc.opa = opa;
    a.x1 = x;
    a.x2 = x + w + 4;
    a.y1 = top;
    a.y2 = top + lv_font_get_line_height(font) - 1;
    lv_draw_label(layer, &dsc, &a);
}

/* Lay a number's glyphs out from x, drawing them when layer is not NULL.
 * Returns the width. Which glyph is what is the view's to say
 * (calc_view_number_glyphs); this only places them. */
static int32_t set_number(lv_layer_t *layer, const struct numerals *n, const struct calc_glyph *g, int count,
                          int32_t x, int32_t bottom, lv_opa_t opa)
{
    int32_t line = lv_font_get_line_height(n->font);
    int32_t top = bottom - line + 1;
    int32_t baseline = top + line - n->font->base_line;
    int32_t x0 = x;
    int i;

    for (i = 0; i < count; i++) {
        int32_t w;

        switch (g[i].kind) {
        case CALC_GLYPH_POINT:
            if (layer) {
                lv_draw_rect_dsc_t dot;
                lv_area_t a;

                lv_draw_rect_dsc_init(&dot);
                dot.radius = LV_RADIUS_CIRCLE;
                dot.bg_color = pos_theme_color(POS_COLOR_TEXT_PRIMARY);
                dot.bg_opa = opa;
                a.x1 = x + n->dot_side;
                a.x2 = a.x1 + n->dot - 1;
                a.y2 = baseline - 1;
                a.y1 = a.y2 - n->dot + 1;
                lv_draw_rect(layer, &dot, &a);
            }
            x += n->dot + 2 * n->dot_side;
            break;
        case CALC_GLYPH_PERCENT:
            w = lv_font_get_glyph_width(n->suffix, (uint32_t)(unsigned char)g[i].ch, 0);
            x += n->suffix_gap;
            if (layer) {
                /* In the accent, on the numerals' baseline. */
                draw_glyph(layer, n->suffix, g[i].ch, pos_theme_color(POS_COLOR_ACCENT_PRIMARY), opa, x, w,
                           baseline - (lv_font_get_line_height(n->suffix) - n->suffix->base_line));
            }
            x += w;
            break;
        case CALC_GLYPH_DIGIT:
        case CALC_GLYPH_MINUS:
            if (g[i].group_before) {
                x += n->group_gap;
            }
            w = lv_font_get_glyph_width(n->font, (uint32_t)(unsigned char)g[i].ch, 0);
            if (layer) {
                draw_glyph(layer, n->font, g[i].ch, pos_theme_color(POS_COLOR_TEXT_PRIMARY), opa, x, w, top);
            }
            x += w;
            break;
        }
    }
    return x - x0;
}

/* Which numerals set this text in this width: the large ones, the small
 * ones, or the label's own type. */
static int choose_numerals(const char *text, int32_t room)
{
    struct calc_glyph g[CALC_GLYPHS_MAX];
    struct numerals n;
    int count = calc_view_number_glyphs(text, g);
    int which;

    if (count == 0) {
        return CALC_NUMERALS_TEXT;
    }
    for (which = CALC_NUMERALS_LARGE; which <= CALC_NUMERALS_SMALL; which++) {
        if (numerals_for(which, &n) && set_number(NULL, &n, g, count, 0, 0, LV_OPA_COVER) <= room) {
            return which;
        }
    }
    return CALC_NUMERALS_TEXT;
}

static void on_number_draw(lv_event_t *e)
{
    struct calc_app *a = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    struct calc_glyph g[CALC_GLYPHS_MAX];
    struct numerals n;
    lv_area_t box;
    int32_t w;
    int count;

    if (!layer || a->numerals == CALC_NUMERALS_TEXT || !numerals_for(a->numerals, &n)) {
        return;
    }
    count = calc_view_number_glyphs(lv_label_get_text(a->number), g);
    if (count == 0) {
        return;
    }
    lv_obj_get_content_coords(a->number, &box);
    w = set_number(NULL, &n, g, count, 0, 0, LV_OPA_COVER);
    set_number(layer, &n, g, count, box.x2 - w + 1, box.y2, lv_obj_get_style_opa_recursive(a->number, LV_PART_MAIN));
}

/* ---- painting ---------------------------------------------------------- */

static int32_t glyph_width(uint32_t codepoint, void *user)
{
    lv_obj_t *label = user;
    const lv_font_t *font = lv_obj_get_style_text_font(label, LV_PART_MAIN);

    if (!font) {
        return 0;
    }
    return (int32_t)lv_font_get_glyph_width(font, codepoint, 0) +
           lv_obj_get_style_text_letter_space(label, LV_PART_MAIN);
}

/* The expression line, cut from the left with an ellipsis when it is wider
 * than the panel (calc_view_fit_left). */
static void fit_expression(struct calc_app *a)
{
    char fitted[CALC_EXPRESSION_MAX];
    int32_t room = lv_obj_get_content_width(a->expression);

    if (room <= 0 && a->expression_text[0]) {
        lv_obj_update_layout(a->display);
        room = lv_obj_get_content_width(a->expression);
    }
    calc_view_fit_left(a->expression_text, room - FIT_SLACK, glyph_width, a->expression,
                       fitted, sizeof(fitted));
    set_text(a->expression, fitted);
}

/* How the number is to be drawn, from what it says and the room it has. */
static void fit_number(struct calc_app *a)
{
    const lv_font_t *own = role_font(POS_STYLE_HERO_48);
    int32_t room = lv_obj_get_content_width(a->number);
    bool error = a->engine.state == CALC_STATE_ERROR;
    int which = room > 0 ? choose_numerals(lv_label_get_text(a->number), room) : CALC_NUMERALS_TEXT;

    a->numerals = which;
    /* Drawn here, the label's own text is not; drawn by the label, it sits
     * at the foot of the line like the numerals do. */
    lv_obj_set_style_text_opa(a->number, which == CALC_NUMERALS_TEXT ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_top(a->number, own ? LV_MAX(0, NUMBER_H - lv_font_get_line_height(own) - 6) : 0, 0);
    /* An error is said in the error role's colour as well as in words. */
    pos_obj_paint(a->number, POS_PAINT_TEXT, error ? POS_COLOR_STATUS_ERROR : POS_COLOR_TEXT_PRIMARY, 0, 0);
    set_hidden(a->hint, !error);
    lv_obj_invalidate(a->number);
}

/* The tape shows what the two lines below it do not. While a result and
 * the expression that gave it are still on those lines, the newest item is
 * that same calculation, and saying it twice would only push an older one
 * out of view. */
static void paint_tape(struct calc_app *a)
{
    bool live = a->engine.state == CALC_STATE_RESULT && a->engine.count > 0;
    int count = calc_history_count(&a->history) - (live ? 1 : 0);
    int i;

    set_hidden(a->tape, count <= 0);
    for (i = 0; i < CALC_HISTORY_ITEMS; i++) {
        const struct calc_history_item *item = i < count ? calc_history_at(&a->history, i) : NULL;

        set_hidden(a->tape_row[i], item == NULL);
        if (item) {
            set_text(lv_obj_get_child(a->tape_row[i], 0), item->expression);
            set_text(lv_obj_get_child(a->tape_row[i], 1), item->result);
        }
    }
    if (count > 0) {
        /* As tall as its rows, up to the room above the two lines: so a
         * short tape sits on the expression rather than hanging from the top
         * of the display, and a long one scrolls. The newest is the one
         * nearest the number, and the one in view. */
        lv_obj_update_layout(a->display);
        lv_obj_set_style_max_height(a->tape, LV_MAX(0, lv_obj_get_y(a->expression) - DISPLAY_LINE_GAP), 0);
        lv_obj_update_layout(a->tape);
        lv_obj_scroll_to_view(a->tape_row[count - 1], LV_ANIM_OFF);
    }
}

static void refresh(struct calc_app *a)
{
    char text[CALC_DISPLAY_MAX];

    calc_view_display(&a->engine, text, sizeof(text));
    set_text(a->number, text);
    calc_view_expression(&a->engine, a->expression_text, sizeof(a->expression_text));
    fit_expression(a);
    fit_number(a);
    paint_tape(a);
}

/* ---- motion ------------------------------------------------------------ */

static void arrive_exec(void *var, int32_t v)
{
    struct calc_app *a = var;

    lv_obj_set_style_opa(a->number, (lv_opa_t)v, 0);
    lv_obj_set_style_opa(a->expression, (lv_opa_t)v, 0);
}

static void arrive(struct calc_app *a)
{
    lv_anim_t anim;

    lv_anim_delete(a, arrive_exec);
    arrive_exec(a, LV_OPA_COVER);
    if (pocketos_shell_reduced_motion()) {
        return;
    }
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, a);
    lv_anim_set_exec_cb(&anim, arrive_exec);
    lv_anim_set_values(&anim, LV_OPA_40, LV_OPA_COVER);
    lv_anim_set_duration(&anim, ARRIVE_MS);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
    lv_anim_start(&anim);
}

/* ---- events ------------------------------------------------------------ */

/* One key, from the keypad or the stream: the same path for both. A
 * calculation that has just come to a number goes on the tape. */
static void apply(struct calc_app *a, enum calc_action action)
{
    enum calc_state before = a->engine.state;

    if (action == CALC_ACT_NONE || !calc_apply(&a->engine, action)) {
        return;
    }
    if (before != CALC_STATE_RESULT && a->engine.state == CALC_STATE_RESULT) {
        calc_view_expression(&a->engine, a->expression_text, sizeof(a->expression_text));
        calc_history_add(&a->history, a->expression_text, a->engine.result_text, a->engine.result);
        refresh(a);
        arrive(a);
        return;
    }
    refresh(a);
}

/* A key from the stream. Unmapped keys are CALC_ACT_NONE and do nothing. */
static void on_key(lv_event_t *e)
{
    apply(lv_event_get_user_data(e), calc_view_action_for_key(lv_event_get_key(e)));
}

/* A finger on the keypad. The key carries its action. */
static void on_pad(lv_event_t *e)
{
    lv_obj_t *key = lv_event_get_current_target(e);

    apply(lv_event_get_user_data(e), (enum calc_action)(intptr_t)lv_obj_get_user_data(key));
}

/* A finger on a row of the tape: its result comes back as the number being
 * entered. */
static void on_tape_row(lv_event_t *e)
{
    struct calc_app *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    const struct calc_history_item *item = calc_history_at(&a->history, i);

    if (item && calc_recall(&a->engine, item->value, item->result)) {
        refresh(a);
    }
}

static void on_tape_clear(lv_event_t *e)
{
    struct calc_app *a = lv_event_get_user_data(e);

    if (calc_history_clear(&a->history)) {
        paint_tape(a);
    }
    /* The calculation on the two lines is not history yet, and stays. */
}

/* The theme engine rewrote the shared styles. In Outdoor the body font is
 * 20 px instead of 16, so an expression fitted for one no longer fits the
 * other. */
static void on_expression_style(lv_event_t *e)
{
    struct calc_app *a = lv_event_get_user_data(e);

    if (a->expression_text[0]) {
        fit_expression(a);
    }
}

/* The number's line changed width - the layout changed shape - so both lines
 * have a different room to fit. */
static void on_number_size(lv_event_t *e)
{
    struct calc_app *a = lv_event_get_user_data(e);

    if (a->expression_text[0]) {
        fit_expression(a);
    }
    fit_number(a);
    paint_tape(a);
}

static bool is_operator(enum calc_action action)
{
    return action == CALC_ACT_ADD || action == CALC_ACT_SUB || action == CALC_ACT_MUL ||
           action == CALC_ACT_DIV;
}

static bool is_function(enum calc_action action)
{
    return action == CALC_ACT_CLEAR || action == CALC_ACT_BACKSPACE || action == CALC_ACT_NEGATE ||
           action == CALC_ACT_PERCENT;
}

/* What is put on single objects by name is theirs and does not follow a
 * theme by itself (pos_styles.h): the operators' raised fill, and the
 * number's colour. */
static void paint_named(struct calc_app *a)
{
    int i;

    for (i = 0; i < CALC_PAD_KEYS; i++) {
        if (is_operator(calc_view_pad[i].action)) {
            pos_obj_paint(a->key[i], POS_PAINT_BG, POS_COLOR_SURFACE_RAISED, 0, 0);
        }
    }
    pos_obj_paint(a->expression, POS_PAINT_TEXT, POS_COLOR_TEXT_SECONDARY, 0, 0);
}

static void on_theme(lv_event_t *e)
{
    struct calc_app *a = lv_event_get_user_data(e);

    paint_named(a);
    fit_number(a);
}

/* ---- building ---------------------------------------------------------- */

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);

    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

/* A row of the tape: the expression small over its result, both set to the
 * right as the display's own lines are. */
static lv_obj_t *build_tape_row(struct calc_app *a, int i)
{
    lv_obj_t *row = lv_button_create(a->tape);
    lv_obj_t *label;

    lv_obj_remove_style_all(row);
    pos_style_add(row, POS_STYLE_DIVIDER, 0);
    pos_style_add(row, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_size(row, LV_PCT(100), TAPE_ROW_H);
    lv_obj_set_style_pad_hor(row, DISPLAY_PAD_X, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_row(row, 2, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(row, (void *)(intptr_t)i);
    lv_obj_add_event_cb(row, on_tape_row, LV_EVENT_CLICKED, a);
    label = pocketui_label(row, "", POS_STYLE_CAPTION);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(label, LV_PCT(100));
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
    label = pocketui_label(row, "", POS_STYLE_VALUE);
    return row;
}

/* The tape: Clear at its head, then the calculations oldest first, so the
 * newest ends beside the number. Twenty rows, built once and shown as they
 * are filled. */
static void build_tape(struct calc_app *a, lv_obj_t *panel)
{
    lv_obj_t *label;
    int i;

    a->tape = plain(panel);
    lv_obj_set_flex_flow(a->tape, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_height(a->tape, LV_SIZE_CONTENT);
    lv_obj_add_flag(a->tape, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(a->tape, LV_DIR_VER);

    a->tape_clear = lv_button_create(a->tape);
    lv_obj_remove_style_all(a->tape_clear);
    pos_style_add(a->tape_clear, POS_STYLE_DIVIDER, 0);
    pos_style_add(a->tape_clear, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_size(a->tape_clear, LV_PCT(100), TAPE_ROW_H);
    lv_obj_set_style_pad_hor(a->tape_clear, DISPLAY_PAD_X, 0);
    lv_obj_add_flag(a->tape_clear, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(a->tape_clear, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(a->tape_clear, on_tape_clear, LV_EVENT_CLICKED, a);
    label = pocketui_label(a->tape_clear, "History", POS_STYLE_CAPTION);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
    label = pocketui_label(a->tape_clear, "Clear history", POS_STYLE_BUTTON_LABEL);
    pos_style_add(label, POS_STYLE_ACCENT_TEXT, 0);
    lv_obj_align(label, LV_ALIGN_RIGHT_MID, 0, 0);

    for (i = 0; i < CALC_HISTORY_ITEMS; i++) {
        a->tape_row[i] = build_tape_row(a, i);
    }
}

/* The panel's rows: the tape taking what is left, then the expression, the
 * number and - only under an error - the hint. */
static const int32_t display_cols[] = { LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
static const int32_t display_rows[] = { LV_GRID_FR(1), LV_GRID_CONTENT, NUMBER_H, LV_GRID_CONTENT,
                                        LV_GRID_TEMPLATE_LAST };

/* The panel, taking whatever room the keypad leaves (the layout below says
 * which way), with the two lines at its foot, right-aligned as a
 * calculator's are, and the tape above them. */
static void build_display(struct calc_app *a, lv_obj_t *root)
{
    lv_obj_t *panel = plain(root);

    lv_obj_set_width(panel, LV_PCT(100));
    lv_obj_set_flex_grow(panel, 1);
    lv_obj_set_grid_dsc_array(panel, display_cols, display_rows);
    lv_obj_set_style_pad_row(panel, DISPLAY_LINE_GAP, 0);
    a->display = panel;

    /* What was asked, in the secondary colour; a label's type, so it follows
     * the text size and Outdoor like every other line. */
    a->expression = pocketui_label(panel, "", POS_STYLE_ROW_TITLE);
    lv_label_set_long_mode(a->expression, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(a->expression, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_pad_hor(a->expression, DISPLAY_PAD_X, 0);
    lv_obj_set_grid_cell(a->expression, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_END, 1, 1);
    lv_obj_add_event_cb(a->expression, on_expression_style, LV_EVENT_STYLE_CHANGED, a);

    /* The number. The label keeps hero-48 as its own type - what it falls
     * back to - and a line as tall as the display numerals, which
     * on_number_draw sets in it when the number is a plain one that fits. */
    a->number = pocketui_label(panel, "0", POS_STYLE_HERO_48);
    lv_label_set_long_mode(a->number, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(a->number, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_pad_hor(a->number, DISPLAY_PAD_X, 0);
    lv_obj_set_height(a->number, NUMBER_H);
    lv_obj_set_grid_cell(a->number, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_STRETCH, 2, 1);
    lv_obj_add_event_cb(a->number, on_number_draw, LV_EVENT_DRAW_MAIN, a);
    lv_obj_add_event_cb(a->number, on_number_size, LV_EVENT_SIZE_CHANGED, a);
    pos_theme_watch(a->number);

    a->hint = pocketui_label(panel, "Any key starts again", POS_STYLE_CAPTION);
    lv_obj_set_style_pad_hor(a->hint, DISPLAY_PAD_X, 0);
    lv_obj_set_grid_cell(a->hint, LV_GRID_ALIGN_END, 0, 1, LV_GRID_ALIGN_START, 3, 1);
    set_hidden(a->hint, true);

    build_tape(a, panel);
    lv_obj_set_grid_cell(a->tape, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_END, 0, 1);

    /* The key sink. */
    lv_obj_add_event_cb(panel, on_key, LV_EVENT_KEY, a);
    pos_input_add_obj(panel);
    pos_input_focus(panel);
}

static void build_key(struct calc_app *a, lv_obj_t *pad, int index)
{
    const struct calc_pad_key *k = &calc_view_pad[index];
    lv_obj_t *key = lv_button_create(pad);
    lv_obj_t *face;
    const char *label = calc_view_key_label(k->action);

    lv_obj_remove_style_all(key);
    /* The type role goes on the key before the fill role, and the label
     * inherits both. The fill role sets the text colour for its fill -
     * text_on_accent on =, text_primary on a slab - and, added later, wins
     * over the type role's; the type role's font is left alone. DS section 3
     * has no keycap size: row-title's 20 px suits the 52 px keys of the
     * touch keyboard and would be lost on a 126 x 128 one, so the keys use
     * hero-40.
     *
     * Four kinds, told apart by more than colour: a digit is a filled slab;
     * an operator a raised one with its sign in the accent; an editing key
     * (C, backspace, %, +/-) an outline with no fill; and = the one accent
     * fill on the screen. */
    pos_style_add(key, POS_STYLE_HERO_40, 0);
    if (k->action == CALC_ACT_EQUALS) {
        /* The primary button (DS 1). */
        pos_style_add(key, POS_STYLE_BUTTON_PRIMARY, 0);
        pos_style_add(key, POS_STYLE_BUTTON_PRIMARY_PRESSED, LV_STATE_PRESSED);
    } else if (is_function(k->action)) {
        pos_style_add(key, POS_STYLE_BUTTON_SECONDARY, 0);
        lv_obj_set_style_bg_opa(key, LV_OPA_TRANSP, 0);
        pos_style_add(key, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(key, LV_OPA_COVER, LV_STATE_PRESSED);
    } else {
        pos_style_add(key, POS_STYLE_SLAB, 0);
        if (is_operator(k->action)) {
            pos_style_add(key, POS_STYLE_ACCENT_TEXT, 0);
        }
        pos_style_add(key, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    }
    lv_obj_set_style_radius(key, KEY_RADIUS, 0);
    lv_obj_set_style_radius(key, KEY_RADIUS, LV_STATE_PRESSED);
    lv_obj_set_grid_cell(key, LV_GRID_ALIGN_STRETCH, k->col, k->span, LV_GRID_ALIGN_STRETCH,
                         k->row, 1);
    lv_obj_add_flag(key, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(key, LV_OBJ_FLAG_SCROLLABLE);
    /* A tap must not move focus off the display, or the next typed key
     * would go nowhere (DS 17.2). */
    lv_obj_clear_flag(key, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(key, (void *)(intptr_t)k->action);
    lv_obj_add_event_cb(key, on_pad, LV_EVENT_CLICKED, a);

    face = lv_label_create(key);
    if (label) {
        lv_label_set_text(face, label);
    } else {
        lv_label_set_text(face, LV_SYMBOL_BACKSPACE);
        pos_style_add(face, POS_STYLE_SYMBOL_LARGE, 0);
    }
    lv_obj_center(face);
    a->key[index] = key;
}

/* The keypad's grid: four equal columns, and five rows that are either the
 * fixed KEY_H of the tall layout or equal shares of the height in the wide
 * one (see the layout below). */
static const int32_t pad_cols[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                                    LV_GRID_TEMPLATE_LAST };
static const int32_t pad_rows_tall[] = { KEY_H, KEY_H, KEY_H, KEY_H, KEY_H, LV_GRID_TEMPLATE_LAST };
static const int32_t pad_rows_wide[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                                         LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };

/* Built tall; the layout turns it when the box is wide. */
static void build_keypad(struct calc_app *a, lv_obj_t *root)
{
    lv_obj_t *pad = lv_obj_create(root);
    int i;

    lv_obj_remove_style_all(pad);
    lv_obj_set_size(pad, LV_PCT(100), PAD_H);
    lv_obj_set_style_pad_column(pad, KEY_GAP, 0);
    lv_obj_set_style_pad_row(pad, KEY_GAP, 0);
    lv_obj_set_grid_dsc_array(pad, pad_cols, pad_rows_tall);
    lv_obj_clear_flag(pad, LV_OBJ_FLAG_SCROLLABLE);
    /* The keys in the outer columns and the bottom row sit on the keypad's
     * edge, and the 2 px pressed outline is drawn outside a key. Clipped to
     * the keypad, a pressed 7 or 0 would lose one side of it; the body's own
     * 20 px padding is where it lands instead. */
    lv_obj_add_flag(pad, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    for (i = 0; i < CALC_PAD_KEYS; i++) {
        build_key(a, pad, i);
    }
    a->keypad = pad;
}

/* ---- the layout -------------------------------------------------------- *
 *
 * The frame is the whole of the body the shell gives the app, and the layout
 * is chosen from its size alone:
 *
 *   TALL (portrait: 528 x 1106 on the reference panel). The display above the
 *   keypad, the keypad the five 128 px rows of KEY_H, the display taking the
 *   rest: the two lines at its foot, the tape in what is left above them.
 *
 *   WIDE (landscape: 1192 x 442). Five 128 px rows cannot fit, and a keypad
 *   squeezed under a display would leave rows of 40 px. So the display sits
 *   beside the keypad instead, the two sharing the width equally with the
 *   DS section 7 20 px gutter between them, and the five rows share the full
 *   height: about 80 px each, the same 20 keys in the same places, each wider
 *   than its portrait self. Half the width is still wider than the portrait
 *   display, so the number fits it as it fits there. Chosen only when every
 *   row still gets the 64 px touch minimum (PAD_MIN_H).
 *
 *   SHORT (no panel here gives one; a body with the keyboard sheet's height
 *   taken off would). Neither of the two fits, so the tall layout is kept
 *   whole, the display at the height of its two lines, and the frame scrolls
 *   rather than a key shrinking below the minimum or disappearing. The tape
 *   has no room there and is not shown; what it holds is kept.
 *
 * Whatever the shape, the keypad clears the panel's unsafe area (DS 21.1).
 * The body's own padding clears the straight edges, but a rounded corner
 * square is 30 px on the reference panel and the body's padding at the foot
 * is 20, so the keys in the bottom row would reach 10 px into the corner
 * squares at both ends. The frame therefore pads its foot by however far a
 * corner square reaches into it, measured from the platform's description
 * (pos_display_rect_insets), not assumed: on a panel with square corners the
 * pad is 0. The foot, rather than the sides, gives way because the sides line
 * up with the header's Back button and the DS 7 body edges, and a few pixels
 * of height cost less than breaking that line. */

static void layout(struct calc_app *a)
{
    struct pos_insets in;
    const lv_area_t *box;
    int32_t w;
    int32_t h;
    bool wide;
    bool fits;

    /* Nothing to lay out in, or nothing the layout is chosen from has
     * changed: PocketUI owns that decision for every responsive app, and
     * hands back the corner clearance the platform rule gives this box. */
    if (!pocketui_layout_begin(&a->layout_guard, a->frame, &in)) {
        return;
    }
    box = &a->layout_guard.area;
    lv_obj_set_style_pad_left(a->frame, in.left, 0);
    lv_obj_set_style_pad_top(a->frame, in.top, 0);
    lv_obj_set_style_pad_right(a->frame, in.right, 0);
    lv_obj_set_style_pad_bottom(a->frame, in.bottom, 0);
    w = lv_area_get_width(box) - in.left - in.right;
    h = lv_area_get_height(box) - in.top - in.bottom;
    wide = w > h && h >= PAD_MIN_H;
    fits = wide || h >= PAD_H + POCKETUI_PAD;

    lv_obj_set_flex_flow(a->frame, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(a->display, fits ? 1 : 0);
    lv_obj_set_size(a->display, LV_PCT(100), wide ? LV_PCT(100) : LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(a->keypad, wide ? 1 : 0);
    lv_obj_set_size(a->keypad, LV_PCT(100), wide ? LV_PCT(100) : PAD_H);
    lv_obj_set_grid_dsc_array(a->keypad, pad_cols, wide ? pad_rows_wide : pad_rows_tall);
    if (fits) {
        /* Everything is in view: nothing to scroll, and the keypad's pressed
         * outlines may draw past the frame into the body's padding. */
        lv_obj_scroll_to_y(a->frame, 0, LV_ANIM_OFF);
        lv_obj_clear_flag(a->frame, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(a->frame, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    } else {
        /* Scrolled keys must not draw over the header. */
        lv_obj_add_flag(a->frame, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(a->frame, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    }
}

/* The frame is the body's content box, so this is the body changing size:
 * the shell's content area was resized, or this is the first layout pass
 * after the app was built. */
static void on_frame_size(lv_event_t *e)
{
    layout(lv_event_get_user_data(e));
}

static void build_frame(struct calc_app *a, lv_obj_t *root)
{
    lv_obj_t *frame = lv_obj_create(root);

    lv_obj_remove_style_all(frame);
    /* Exactly the body's content box, whatever is in it, so the layout is
     * always chosen from the room the shell gives and never from the size of
     * what the layout itself put there. */
    lv_obj_set_size(frame, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_gap(frame, POCKETUI_PAD, 0);
    lv_obj_set_scroll_dir(frame, LV_DIR_VER);
    lv_obj_add_event_cb(frame, on_frame_size, LV_EVENT_SIZE_CHANGED, a);
    a->frame = frame;
}

/* ---- the app ----------------------------------------------------------- */

static void *calculator_create(lv_obj_t *root)
{
    struct calc_app *a = lv_malloc_zeroed(sizeof(*a));

    if (!a) {
        return NULL;
    }
    calc_init(&a->engine);
    calc_history_init(&a->history);
    build_frame(a, root);
    build_display(a, a->frame);
    build_keypad(a, a->frame);
    paint_named(a);
    a->screen = lv_obj_get_screen(root);
    lv_obj_add_event_cb(a->screen, on_theme, (lv_event_code_t)pos_event_theme_changed(), a);
    lv_obj_update_layout(a->frame);
    layout(a);
    refresh(a);
    return a;
}

static void calculator_destroy(void *priv)
{
    struct calc_app *a = priv;

    if (!a) {
        return;
    }
    /* The shell deletes the objects under root, which also takes the sink
     * out of the focus group. There is no timer, and nothing to save: a
     * calculation is not kept, and the tape goes with it. What outlives this
     * by a moment must not call back into a freed app. */
    lv_anim_delete(a, arrive_exec);
    lv_obj_remove_event_cb_with_user_data(a->frame, on_frame_size, a);
    lv_obj_remove_event_cb_with_user_data(a->number, on_number_draw, a);
    lv_obj_remove_event_cb_with_user_data(a->number, on_number_size, a);
    lv_obj_remove_event_cb_with_user_data(a->expression, on_expression_style, a);
    lv_obj_remove_event_cb_with_user_data(a->screen, on_theme, a);
    lv_free(a);
}

/* ---- for the tests ----------------------------------------------------- */

int calc_app_numerals(const void *priv)
{
    const struct calc_app *a = priv;

    return a ? a->numerals : CALC_NUMERALS_TEXT;
}

int calc_app_history_count(const void *priv)
{
    const struct calc_app *a = priv;

    return a ? calc_history_count(&a->history) : 0;
}

LV_IMAGE_DECLARE(pos_app_icon_calculator);

const struct pocketos_app app_calculator = {
    .id = "calculator",
    .name = "Calculator",
    /* The launcher draws the Doors icon (DS section 20). The glyph stays as
     * the app's text icon. LVGL's symbol font has no calculator; the plus
     * sign is the nearest arithmetic glyph in it. The keyboard glyph was the
     * other candidate and was passed over because PocketOS has a touch
     * keyboard and a physical one, and a keyboard would read as either. */
    .icon = LV_SYMBOL_PLUS,
    .icon_mask = &pos_app_icon_calculator,
    .create = calculator_create,
    .tick = NULL,
    .destroy = calculator_destroy,
};
