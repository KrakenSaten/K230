/*
 * RetroAmp's drawing: the chassis, the display, the controls and the
 * visualisations, painted from LVGL draw callbacks. Part of the screen
 * (mp3_app.c lays out and listens; this draws), and like it holds no state
 * of the player's.
 *
 * The look is the RetroAmp family's (docs/apps/RETROAMP.md): every colour is
 * a skin ink of the theme engine (pos_amp_ink, pos_styles.h), every measure
 * is in pixels of the K230's panel.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETMP3_DRAW_H
#define POCKETMP3_DRAW_H

#include "mp3_view.h"
#include "mp3_viz.h"

#include "pocketui.h"

struct amp_gfx {
    lv_layer_t *layer;
    enum pos_amp_skin skin;
};

enum amp_icon {
    AMP_ICON_PREV,
    AMP_ICON_PLAY,
    AMP_ICON_PAUSE,
    AMP_ICON_STOP,
    AMP_ICON_NEXT,
    AMP_ICON_LEFT,
    AMP_ICON_RIGHT,
    AMP_ICON_CLOSE,
    AMP_ICON_UP,
    AMP_ICON_FOLDER,
    AMP_ICON_SPEAKER
};

enum amp_vis_mode {
    AMP_VIS_SPECTRUM,
    AMP_VIS_SCOPE,
    AMP_VIS_IRIS,
    AMP_VIS_METERS,
    AMP_VIS_NEBULA,
    AMP_VIS_TUNNEL,
    AMP_VIS_KALEIDO,
    AMP_VIS_COUNT
};

/* The stored id ("spectrum") and the name on the glass ("SPECTRUM"). */
const char *amp_vis_id(enum amp_vis_mode mode);
const char *amp_vis_name(enum amp_vis_mode mode);

/* The field modes' picture: the warp (mp3_viz.h), coloured and scaled up. */
struct amp_field_view {
    struct mp3_field field;
    uint16_t *px;
    lv_image_dsc_t img;
    int scale;
    int ready;
    enum amp_vis_mode mode;
    enum pos_amp_skin skin;
    enum pos_mode display_mode;
    uint16_t lut[256];
};

/* ---- the chassis ----------------------------------------------------------- */

void amp_draw_chassis(struct amp_gfx *g, const lv_area_t *a);
void amp_draw_title_strip(struct amp_gfx *g, const lv_area_t *a, bool powered);
/* A sunken frame with glass in it; *inner is the glass. */
void amp_draw_panel(struct amp_gfx *g, const lv_area_t *a, bool scanlines, lv_area_t *inner);

/* ---- the display ----------------------------------------------------------- */

struct amp_lcd_state {
    const struct mp3_view *view;
    bool blink_off;      /* a paused clock in its dark half-second */
    int32_t vinyl_deg;   /* how far the record has turned */
};

/* Where the LCD's parts are, for a panel at a. */
struct amp_lcd_layout {
    lv_area_t glass;
    lv_area_t vinyl;
    lv_area_t clock;     /* the status mark and the digits: the tap target */
    lv_area_t marquee;
};
void amp_lcd_layout(const lv_area_t *a, struct amp_lcd_layout *l);
void amp_draw_lcd(struct amp_gfx *g, const lv_area_t *a, const struct amp_lcd_state *s);
void amp_draw_vinyl(struct amp_gfx *g, const lv_area_t *a, int32_t deg);
/* The line under the clock, scrolled by offset pixels when it does not fit.
 * Returns the text's width (0 when it fits and nothing scrolls). */
int32_t amp_draw_marquee(struct amp_gfx *g, const lv_area_t *a, const struct mp3_view *v, int32_t offset);

/* ---- the controls ---------------------------------------------------------- */

void amp_draw_button(struct amp_gfx *g, const lv_area_t *a, bool pressed, lv_area_t *cap);
void amp_draw_icon_button(struct amp_gfx *g, const lv_area_t *a, enum amp_icon icon, bool pressed, bool enabled,
                          enum pos_amp_ink ink, bool glow);
/* A toggle: a word, with an LED pill (led >= 0: 0 off, 1 on) or a value
 * under it (value != NULL). */
void amp_draw_toggle(struct amp_gfx *g, const lv_area_t *a, const char *label, int led, const char *value,
                     bool pressed);
/* A slider in its groove. permille 0..1000. */
void amp_draw_slider(struct amp_gfx *g, const lv_area_t *a, int permille, enum pos_amp_ink fill, bool enabled,
                     bool dragging);
/* The groove's ends, for a touch to be turned into a place: x of 0 and of 1000. */
void amp_slider_span(const lv_area_t *a, int32_t *x0, int32_t *x1);
void amp_draw_volume(struct amp_gfx *g, const lv_area_t *a, int percent, bool enabled, bool dragging);
void amp_volume_span(const lv_area_t *a, int32_t *x0, int32_t *x1);

/* ---- the list -------------------------------------------------------------- */

#define AMP_LIST_HEAD_H 64
void amp_draw_list_head(struct amp_gfx *g, const lv_area_t *a, const struct mp3_view *v, bool pressed);
void amp_draw_row(struct amp_gfx *g, const lv_area_t *a, const struct mp3_view_row *row, int index, bool pressed);
void amp_draw_note(struct amp_gfx *g, const lv_area_t *a, const char *text);
/* The fullscreen bar's name field. */
void amp_draw_name_field(struct amp_gfx *g, const lv_area_t *a, const char *text);

/* ---- the visualisations ---------------------------------------------------- */

/* Draw mode into a (the glass of a panel, or the whole screen). fv is the
 * field's picture, stepped by amp_field_step(). t_ms is the screen's clock. */
void amp_draw_vis(struct amp_gfx *g, const lv_area_t *a, enum amp_vis_mode mode, const struct mp3_viz *z,
                  struct amp_field_view *fv, uint32_t t_ms, bool label);
/* Make fv fit a and mode (allocating when either changed), and move it one
 * frame on. Harmless for a mode that is not a field. */
void amp_field_step(struct amp_field_view *fv, const lv_area_t *a, enum amp_vis_mode mode, enum pos_amp_skin skin,
                    const struct mp3_viz *z, float dt, int scale);
void amp_field_free(struct amp_field_view *fv);

#endif
