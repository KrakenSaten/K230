/*
 * PocketUI: the shared widgets the shell and in-process apps use, built on
 * the Design System v0.1 role styles (pos_styles.h) and tokens (pos_theme.h).
 * Components never name colours or fonts; they add role styles.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETUI_H
#define POCKETUI_H

#include "lvgl.h"
#include "pos_display.h"
#include "pos_input.h"
#include "pos_styles.h"

#include <stdbool.h>

/* Reference panel: 568x1232 portrait. Layout constants in pixels (DS §7).
 * There is no status bar height: the full-width bar is gone and the status
 * cluster lies over the header row (DS §36, ui/shell/chrome.h). */
#define POCKETUI_HEADER_H 72
#define POCKETUI_TOUCH_MIN 64     /* C1: 64 until glove testing says otherwise */
#define POCKETUI_PAD 20
#define POCKETUI_BODY_PAD_TOP 24  /* DS §7: body top padding */
#define POCKETUI_RADIUS 6
#define POCKETUI_ROW_H 64
#define POCKETUI_TILE_H 150

/* Initialise styles from the current theme. Call once after lv_init(). */
void pocketui_init(void);
/* Apply the screen role to a screen object. */
void pocketui_style_screen(lv_obj_t *screen);

/* ---- Display geometry and safe area (pos_display.h) --------------------- */

/* The shell sets the effective geometry once, before building anything; the
 * default is the 568x1232 reference panel, upright, with no unsafe area. */
void pocketui_set_display_geometry(const struct pos_display_geometry *g);
const struct pos_display_geometry *pocketui_display_geometry(void);
/* For a bar lying along a screen edge (a status bar along the top, a sheet
 * along the bottom): raise its padding to the safe-area insets of that edge
 * where they are larger, so nothing in it enters a rounded corner. Padding
 * that already clears the corners is left as it is. */
void pocketui_apply_bar_insets(lv_obj_t *bar, enum pos_edge edge);

/* ---- The top-left way back (DS §48) ----------------------------------- */

/* How far the corner reaches below the slab: to the foot of the 72 px
 * header row the slab is centred in (8 + 56 + 8). */
#define POCKETUI_BACK_FOOT 8
/* How far it is drawn past the screen's top and left edges, so its own
 * rounded corner is off the screen and the panel's rounded corner is the
 * one seen (more than the slab radius, 6). */
#define POCKETUI_BACK_BLEED 8

/* Make a top-left back slab the corner of the screen: one box, drawn in
 * `look` (`pressed` while held) and taking a tap anywhere in it, from the
 * screen's top and left edges to the slab's right edge and the header row's
 * foot. `left` and `top` are the slab's distance from those edges (its side
 * margin or corner inset, and 8). The slab keeps its place in the row and
 * draws nothing itself, so the title does not move; the slab's chevron
 * label, created before this call, is centred in the box. Its clicks, keys
 * and pressed state are the slab's as before. Returns the box (NULL, and
 * nothing changed, for a slab without a pixel size). */
lv_obj_t *pocketui_back_corner(lv_obj_t *back, int32_t left, int32_t top, enum pos_style_role look,
                               enum pos_style_role pressed);

/* ---- Adaptive navigation (DS §68) -------------------------------------- */

/* What the shell gives the open app besides its body, by the navigation mode
 * in force (ui/shell/chrome.h). The shell sets it before create() and clears
 * it when the app closes; an app only reads it, in create() or a layout pass.
 * All zero under the standard header, on the launcher, and in an app test
 * that builds no shell - so an app that reads it lays out exactly as it
 * always did wherever there is nothing to read.
 *
 *   slot      INTEGRATED: a row inside the header, from the back corner to
 *             the status cluster's reserve, the header's height less its
 *             padding. The app builds its own toolbar or tabs in it instead
 *             of in a row of its body. A flex row, centred, 8 px between
 *             children; the app may restyle it. NULL in every other mode.
 *   corner_w  IMMERSIVE: the box of the shell's back corner, which floats
 *   corner_h  over the body's top-left (0, 0 .. corner_w, corner_h in the
 *             body's own coordinates). Nothing the app needs seen or touched
 *             goes in it. 0 in every other mode. */
struct pocketui_nav {
    lv_obj_t *slot;
    int32_t corner_w;
    int32_t corner_h;
};
void pocketui_set_nav(const struct pocketui_nav *nav); /* the shell's; NULL clears */
const struct pocketui_nav *pocketui_nav(void);

/* The least air an immersive frame keeps to a straight screen edge. */
#define POCKETUI_IMMERSIVE_MARGIN 12
/* What an immersive app keeps between the back corner's box and the nearest
 * thing of its own that is read or touched (the slab's own foot, DS §48). */
#define POCKETUI_NAV_CORNER_GAP 8

/* A navigation overlay, said to the layout audit (pocketui_audit.h, DS
 * §68.4) so that it is neither blind to one nor wrong about one.
 *
 * NAV_OVERLAY is the shell's: the control that floats over an immersive
 * body - the back corner. It lies over the app on purpose.
 *
 * UNDER_NAV is an app's, on a control that is a surface larger than what it
 * draws - a scope's square round its circle, the ground a character stands
 * on - and whose own box runs under the overlay with nothing of it there to
 * see or to press. Only that pair is not an overlap: a control an app marks
 * and the overlay the shell marks. A label under the overlay is still
 * reported, so is a control the app did not mark, so are that control's own
 * children, and so is anything it does to any other control. An app marks a
 * surface only when it has made sure what the surface draws is clear of the
 * corner (pocketui_nav_circle_shift for a circle).
 *
 * LVGL leaves an application two flags and DeskBuddy's buttons have the
 * first, so both marks are the second: on an object that floats (the shell's
 * overlay is out of its parent's layout by construction) it is NAV_OVERLAY,
 * on one that does not it is UNDER_NAV. pocketui_nav_overlay() and
 * pocketui_under_nav() are how anything asks. */
#define POCKETUI_FLAG_NAV LV_OBJ_FLAG_USER_2
#define POCKETUI_FLAG_NAV_OVERLAY POCKETUI_FLAG_NAV /* with LV_OBJ_FLAG_FLOATING */
#define POCKETUI_FLAG_UNDER_NAV POCKETUI_FLAG_NAV   /* without it */
static inline bool pocketui_nav_overlay(const lv_obj_t *obj)
{
    return obj && lv_obj_has_flag(obj, POCKETUI_FLAG_NAV) && lv_obj_has_flag(obj, LV_OBJ_FLAG_FLOATING);
}
static inline bool pocketui_under_nav(const lv_obj_t *obj)
{
    return obj && lv_obj_has_flag(obj, POCKETUI_FLAG_NAV) && !lv_obj_has_flag(obj, LV_OBJ_FLAG_FLOATING);
}

/* How far right a circle must move to keep POCKETUI_NAV_CORNER_GAP clear of
 * the back corner's box: the circle is `d` across and the square round it
 * has its top-left at (x, y) in the body's coordinates. 0 when it is clear
 * already, and always 0 when no corner floats. A circle's square can run
 * under the corner while the circle itself does not; this is the exact
 * answer, so an app moves by what is needed and not by the box's width. */
int32_t pocketui_nav_circle_shift(int32_t x, int32_t y, int32_t d);

/* The padding a frame that fills the whole display needs so that everything
 * in it is visible, spending the display's long axis and never its short
 * one. In landscape the sides step in to the corner squares (and at least
 * the side margin) and the top and foot keep only the margin, so content
 * runs the full height between the corners; in portrait the top and foot
 * step in and the sides keep the side margin. pos_display_rect_insets() is
 * the rule for a box in a column (DS §22.2: it insets the top or foot); this
 * is the rule for the one box that is the screen, and what
 * pocketui_layout_begin() hands an immersive app whose frame is the display,
 * so an app with a layout guard needs no call of its own. */
void pocketui_immersive_insets(struct pos_insets *out);

/* ---- Responsive layout guard (DS §21.3, §22.2) ------------------------ */

/* What a responsive app's layout was last chosen from: the frame's box, and
 * how far the panel's unsafe area reaches into it. Both, because the same box
 * on a panel with different corners leaves a different amount of room, so a
 * box alone is not enough to say the answer is unchanged.
 *
 * This is PocketUI layout state, not display geometry: pos_display.h stays
 * pure C and knows nothing of LVGL or of who last laid anything out. The
 * guard owns change detection and nothing else - which shape an app takes
 * from the room it is given, and what it does with the insets, stays in the
 * app. */
struct pocketui_layout_guard {
    lv_area_t area;
    struct pos_insets insets;
    bool valid;
};

/* Open a layout pass on frame. Returns false, and the caller lays nothing
 * out, when there is nothing to do:
 *
 *   - no guard, no frame or nowhere to write the insets;
 *   - the frame has no area yet (a fresh object, or one the parent has not
 *     sized), which is nothing to lay out in and nothing worth remembering:
 *     the guard is left as it was, so the next pass is still the first one;
 *   - the box and the insets are both exactly what the last pass was chosen
 *     from, so a pass that ran anyway would repeat the whole cost of the
 *     app's layout for no change at all.
 *
 * Otherwise it records the box and the insets as what this pass is chosen
 * from, writes the insets to *insets, and returns true. The insets are
 * pos_display_rect_insets() over the current display geometry (or, for an
 * immersive app's frame that is the whole display,
 * pocketui_immersive_insets()), so every app
 * takes the corner clearance from the one platform rule rather than working
 * it out for itself. The box the pass was chosen from is guard->area.
 *
 * A guard must be zeroed before its first use: an app struct cleared when the
 * app starts, or pocketui_layout_guard_reset(). */
bool pocketui_layout_begin(struct pocketui_layout_guard *guard, lv_obj_t *frame,
                           struct pos_insets *insets);

/* Forget what was laid out, so the next pocketui_layout_begin() behaves as
 * the first one on a fresh guard. */
void pocketui_layout_guard_reset(struct pocketui_layout_guard *guard);

/* Panel: hairline-bordered container with 20 px padding, vertical flex. */
lv_obj_t *pocketui_card(lv_obj_t *parent);
/* Launcher tile (C7): slab, symbol icon top-left, row-title label bottom-left. */
lv_obj_t *pocketui_tile(lv_obj_t *parent, const char *icon, const char *label,
                        lv_event_cb_t on_click, void *user_data);
/* The same tile with an icon mask (DS §20): an A8 image in the icon's place,
 * drawn in accent_primary through POS_STYLE_APP_ICON, so it follows theme
 * and display mode. Tile, label and click area are pocketui_tile()'s. A NULL
 * mask gives exactly pocketui_tile() with the text icon. */
lv_obj_t *pocketui_tile_mask(lv_obj_t *parent, const lv_image_dsc_t *mask, const char *icon,
                             const char *label, lv_event_cb_t on_click, void *user_data);
/* Key/value row: secondary label left, value right; returns the value label. */
lv_obj_t *pocketui_kv_row(lv_obj_t *parent, const char *key, const char *value);
/* Primary button, full width of parent, 64 px tall. */
lv_obj_t *pocketui_button(lv_obj_t *parent, const char *text, lv_event_cb_t on_click,
                          void *user_data);
/* Plain label with a role style (text, caption, value, status colours). */
lv_obj_t *pocketui_label(lv_obj_t *parent, const char *text, enum pos_style_role role);

/* ---- Text metrics (DS §46) ---------------------------------------------- *
 *
 * For a layout that sizes something to its text - a column as wide as its
 * widest value, a row as tall as one line - so it follows the text size
 * instead of a number measured at Small. Measured, never cached: the answer
 * changes when the text size or the display mode does. */

/* The width text takes on one line in label's font and letter spacing. */
int32_t pocketui_text_width(lv_obj_t *label, const char *text);
/* One line of a role's font, and text's one-line width in it, without an
 * object: for constants that used to be one line of a fixed size. */
int32_t pocketui_role_line_height(enum pos_style_role role);
int32_t pocketui_role_text_width(enum pos_style_role role, const char *text);
/* Cut label with "..." at the end of its lines-th line. LVGL's dots mode
 * alone does not: a dotted label of automatic height wraps instead, which at
 * a larger text size runs it out of its row. This caps the height at lines
 * lines of the label's font (as styled when called); a text that fits in
 * fewer is as tall as it always was. */
void pocketui_label_fit(lv_obj_t *label, int lines);
/* A value at the end of a row (a key on the left, this on the right): it
 * takes the row's remaining width, right-aligned, on one line with dots,
 * so a longer key at a larger text size shortens the value instead of
 * running into it. Where both fit, the text is drawn where it was. */
void pocketui_label_rest_of_row(lv_obj_t *label);

/* ---- Text field (DS §17.1) --------------------------------------------- */

/* The text-entry primitive. Single-line is POCKETUI_ROW_H tall and never
 * wraps; multi-line wraps, scrolls vertically and starts at three body lines.
 * A multi-line field grows into its wrapper, so one that should fill a body
 * grows the wrapper (lv_obj_set_flex_grow on the returned object's parent);
 * an error caption then takes its room from the field, not from the body.
 * placeholder may be NULL.
 *
 * Returns the LVGL text area, which is what an app reads and writes. It is
 * wrapped in a transparent full-width container so an error caption has
 * somewhere to go (pocketui_text_field_set_error); the container is the
 * returned object's parent, so a field drops into a column flex like any
 * other component.
 *
 * The field joins the focus group of pos_input.h, so a tap and a key focus it
 * the same way (DS §17.2), and it takes its characters from that one stream
 * whatever produced them (DS §17.4). It never talks to a keyboard. */
lv_obj_t *pocketui_text_field(lv_obj_t *parent, const char *placeholder, bool single_line);

/* Show or clear the error state; message NULL clears it. A message is
 * required when showing, because DS §2 forbids colour from carrying meaning
 * alone: the caption below the field is not optional. */
void pocketui_text_field_set_error(lv_obj_t *field, const char *message);

/* A disabled field takes no focus, shows no caret and cannot be edited. */
void pocketui_text_field_set_enabled(lv_obj_t *field, bool enabled);

/* Reduced motion (DS §12): the caret is drawn solid instead of blinking.
 * The shell sets this from the "reduced_motion" setting before it builds
 * anything; fields created afterwards follow it. */
void pocketui_set_reduced_motion(bool on);

#endif
