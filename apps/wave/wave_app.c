/*
 * Wave: short text messages sent and received as sound (ggwave), and a look
 * at the sound itself.
 *
 * THREE TABS, ONE LINK. Wave listens from the moment it opens and for as long
 * as it is open; a message is sent at any time. There is no send mode and no
 * receive mode:
 *
 *   WAVE      the link card (LISTENING, RECEIVING, SENDING, what the
 *             microphone hears as a live strip, the MIC toggle), the
 *             conversation - everything sent and heard, oldest at the top,
 *             kept across restarts - quick messages that send with one tap,
 *             and the composer.
 *   SPECTRUM  the acoustic analyser: live spectrum with peak hold, waterfall,
 *             waveform, the strongest tone and the level, FREEZE.
 *   SETUP     the speed, the microphone, the history.
 *
 * Underneath it is still half duplex (the K230 needs opposite audio routes
 * for the microphone and the speaker): a send pauses the listen, plays, and
 * the listen resumes by itself. The screen says so as it happens and asks
 * nothing of the person.
 *
 * This file is the screen and nothing else. What it shows and allows is
 * wave_view.c; the loop that starts and stops helpers, keeps the history and
 * writes the files is wave_ctl.c; which shape the screen takes and when the
 * touch keyboard comes up is wave_layout.c. The audio is not here at all:
 * each send and listen is one pos-wave helper process, polled from an LVGL
 * timer that only ever makes non-blocking calls. The analyser's numbers come
 * from the listening helper too (wave_spectrum.h) - the same capture the
 * decoder has - so the SPECTRUM tab never competes with reception. The only
 * wait on the LVGL thread is destroy() giving a running helper
 * WAVE_DESTROY_GRACE_MS to put the device back before it is killed.
 *
 * PRIVACY. The microphone is on while Wave is open and its MIC toggle is on:
 * the link card says LISTENING, the toggle reads MIC ON, and the header hint
 * reads MIC ON. MIC OFF closes it at once; leaving the app closes it; the
 * toggle is never stored, and nothing listens in the background. The history
 * holds what was sent and heard (wave_store.h) and CLEAR removes it; audio is
 * never stored.
 *
 * INPUT. The message is an ordinary single-line text field in the shell's one
 * focus group (DS 17.4). Enter - the physical key or the touch keyboard's
 * Done - sends. In portrait a tap on the field brings the touch keyboard up;
 * in landscape it does not, and KEYS does (wave_layout.h says why). No button
 * takes focus from the field. A tap on a bubble copies its text into the
 * field, to answer or resend it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "wave_ctl.h"
#include "wave_layout.h"
#include "wave_view.h"

#include "app.h"
#include "pocketui.h"
#include "src/misc/cache/instance/lv_image_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WAVE_BTN_H 64
#define WAVE_POLL_MS 50
#define WAVE_GAP 12
/* Bubbles on screen: the newest. The rest stay in the file. */
#define WAVE_ROWS 20
#define WAVE_NAV_W 148        /* landscape: the tabs are a rail on the left */
#define WAVE_MIC_W 124
#define WAVE_STRIP_H 56       /* the signal strip in the link card */
#define WAVE_STRIP_WIDE_H 36  /* landscape, where height is short */
#define WAVE_CAPTION_BAND 28  /* a picture's name, above the picture */
#define WAVE_SETUP_BTN_W 180
#define WAVE_FALL_ROW_PX 4    /* one analyser frame's height in the waterfall */
#define WAVE_FALL_MAX_H 480
/* The level bytes the pictures stretch over: about -86 to -10 dBFS. */
#define WAVE_SHOW_LO 26
#define WAVE_SHOW_HI 228

enum wave_tab { TAB_WAVE = 0, TAB_SPECTRUM, TAB_SETUP, TAB_COUNT };

static const char *const tab_names[TAB_COUNT] = { "WAVE", "SPECTRUM", "SETUP" };

/* One tap sends one of these. */
static const char *const quick_texts[] = {
    "OK", "YES", "NO", "HELLO", "WHERE ARE YOU?", "ON MY WAY", "WAIT", "CALL ME", "SOS",
};
#define WAVE_QUICK (sizeof(quick_texts) / sizeof(quick_texts[0]))

struct wave_app {
    struct wave_ctl ctl;
    lv_timer_t *timer;
    struct pocketui_layout_guard guard;
    struct wave_layout layout;
    int landscape;
    enum wave_tab tab;
    uint32_t theme_sig;

    lv_obj_t *frame;
    lv_obj_t *nav;
    lv_obj_t *tab_btn[TAB_COUNT];
    lv_obj_t *pages;
    lv_obj_t *page[TAB_COUNT];

    /* WAVE */
    lv_obj_t *top;          /* everything above the composer */
    lv_obj_t *side;         /* landscape: the link card and the quick messages */
    lv_obj_t *card;
    lv_obj_t *beacon;
    lv_obj_t *title;
    lv_obj_t *detail;
    lv_obj_t *mic_btn;
    lv_obj_t *strip;
    lv_obj_t *chat;
    lv_obj_t *empty_note;
    lv_obj_t *row[WAVE_ROWS + 1];       /* the last one is the send in progress */
    lv_obj_t *bubble[WAVE_ROWS + 1];
    lv_obj_t *row_text[WAVE_ROWS + 1];
    lv_obj_t *row_meta[WAVE_ROWS + 1];
    unsigned painted_changes;
    int painted_once;
    int painted_pending;
    lv_obj_t *quick;
    lv_obj_t *quick_btn[WAVE_QUICK];
    lv_obj_t *composer;
    lv_obj_t *counter;
    lv_obj_t *field;
    lv_obj_t *send_btn;
    lv_obj_t *keys_btn;
    int64_t seen_rx_at;
    int unseen;

    /* SPECTRUM */
    lv_obj_t *peak_value;
    lv_obj_t *peak_caption;
    lv_obj_t *level_value;
    lv_obj_t *freeze_btn;
    lv_obj_t *viz;
    lv_obj_t *viz_a;
    lv_obj_t *bars;
    lv_obj_t *scope;
    lv_obj_t *fall;
    lv_obj_t *fall_image;
    lv_obj_t *spec_note;
    lv_image_dsc_t fall_dsc;
    uint16_t *fall_px;
    int fall_w;
    int fall_h;
    int fall_pitch;
    uint16_t fall_lut[256];
    struct wave_spectrum_frame shown;   /* what the SPECTRUM tab draws: frozen or live */
    uint8_t hold[WAVE_SPECTRUM_BINS];   /* peak hold, falling */
    unsigned shown_seq;
    unsigned strip_seq;
    int shown_any;
    int frozen;
    int held_back;                      /* the listen paused while Wave is not in front */

    /* SETUP */
    lv_obj_t *preset_btn[8];
    lv_obj_t *summary;
    lv_obj_t *setup_mic_btn;
    lv_obj_t *clear_btn;
    lv_obj_t *history_note;

    const char *hint_shown;
};

static int64_t now_ms(void)
{
    return (int64_t)lv_tick_get();
}

/* Wall-clock seconds for history entries, or 0 while the board's clock is not
 * set: the shell's rule for whether it is (app.h), so a history entry is
 * never dated 1970. */
static int64_t wall_s(void)
{
    return pocketos_shell_system_day() >= 0 ? (int64_t)time(NULL) : 0;
}

/* ---- small builders ---------------------------------------------------- */

static lv_obj_t *box(lv_obj_t *parent, lv_flex_flow_t flow, int gap)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_set_flex_flow(o, flow);
    lv_obj_set_style_pad_row(o, gap, 0);
    lv_obj_set_style_pad_column(o, gap, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *hrow(lv_obj_t *parent)
{
    lv_obj_t *r = box(parent, LV_FLEX_FLOW_ROW, 8);

    lv_obj_set_size(r, LV_PCT(100), WAVE_BTN_H);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return r;
}

/* Role styles and painted colours are swapped only when they change: the
 * screen is repainted every poll while a helper runs - which, in an app that
 * always listens, is always - and re-adding a style makes LVGL recompute and
 * redraw the object even when nothing is different. The look last applied is
 * kept in the object's user data (none of these objects uses it for anything
 * else), offset by one so that 0 means "not yet". */
static int look_unchanged(lv_obj_t *obj, int look)
{
    if ((intptr_t)lv_obj_get_user_data(obj) == look + 1) {
        return 1;
    }
    lv_obj_set_user_data(obj, (void *)(intptr_t)(look + 1));
    return 0;
}

static void set_primary(lv_obj_t *b, int primary)
{
    if (look_unchanged(b, primary ? 1 : 0)) {
        return;
    }
    lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
    lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_PRIMARY_PRESSED), LV_STATE_PRESSED);
    lv_obj_remove_style(b, pos_style(POS_STYLE_BUTTON_SECONDARY), 0);
    lv_obj_remove_style(b, pos_style(POS_STYLE_SLAB_PRESSED), LV_STATE_PRESSED);
    if (primary) {
        pos_style_add(b, POS_STYLE_BUTTON_PRIMARY, 0);
        pos_style_add(b, POS_STYLE_BUTTON_PRIMARY_PRESSED, LV_STATE_PRESSED);
    } else {
        pos_style_add(b, POS_STYLE_BUTTON_SECONDARY, 0);
        pos_style_add(b, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    }
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = pocketui_button(parent, text, cb, user);

    pos_style_add(b, POS_STYLE_BUTTON_DISABLED, LV_STATE_DISABLED);
    /* A tap must not take focus from the message field (DS 17.2). */
    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_height(b, WAVE_BTN_H);
    return b;
}

static lv_obj_t *label_of(lv_obj_t *btn)
{
    return lv_obj_get_child(btn, 0);
}

static void set_enabled(lv_obj_t *obj, int on)
{
    if (on == (int)lv_obj_has_state(obj, LV_STATE_DISABLED)) {
        if (on) {
            lv_obj_remove_state(obj, LV_STATE_DISABLED);
        } else {
            lv_obj_add_state(obj, LV_STATE_DISABLED);
        }
    }
}

static void set_hidden(lv_obj_t *obj, int hidden)
{
    if (hidden != (int)lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        if (hidden) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

static void set_tone(lv_obj_t *lb, enum wave_tone tone)
{
    static const enum pos_style_role roles[] = {
        POS_STYLE_TEXT_PRIMARY, POS_STYLE_TEXT_MUTED, POS_STYLE_STATUS_OK_TEXT,
        POS_STYLE_STATUS_WARN_TEXT, POS_STYLE_STATUS_ERROR_TEXT,
    };
    size_t i;

    if (look_unchanged(lb, (int)tone)) {
        return;
    }
    for (i = 0; i < sizeof(roles) / sizeof(roles[0]); i++) {
        lv_obj_remove_style(lb, pos_style(roles[i]), 0);
    }
    pos_style_add(lb, roles[tone], 0);
}

/* A colour that is what the object says (DS 61.2): the link's beacon and
 * title, an outgoing bubble. */
static void paint(lv_obj_t *obj, enum pos_paint what, enum pos_color_token token)
{
    if (!look_unchanged(obj, 64 + (int)what * 64 + (int)token)) {
        pos_obj_paint(obj, what, token, 0, 0);
    }
}

static lv_obj_t *wrap_label(lv_obj_t *parent, const char *text, enum pos_style_role role)
{
    lv_obj_t *lb = pocketui_label(parent, text, role);

    lv_label_set_long_mode(lb, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lb, LV_PCT(100));
    return lb;
}

static const lv_font_t *role_font(enum pos_style_role role)
{
    lv_style_value_t v;

    if (lv_style_get_prop(pos_style(role), LV_STYLE_TEXT_FONT, &v) == LV_STYLE_RES_FOUND) {
        return v.ptr;
    }
    return NULL;
}

/* ---- the pictures ------------------------------------------------------ */

/* A level byte on the pictures' own scale, 0..255. */
static int shown_level(uint8_t level)
{
    int v = ((int)level - WAVE_SHOW_LO) * 255 / (WAVE_SHOW_HI - WAVE_SHOW_LO);

    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static void fill(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, lv_color_t c,
                 int radius)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { x1, y1, x2, y2 };

    if (x2 < x1 || y2 < y1) {
        return;
    }
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_COVER;
    d.bg_color = c;
    d.radius = radius;
    lv_draw_rect(layer, &d, &a);
}

/* The spectrum as bars inside box: the Wave band shaded behind them and its
 * bars in the accent, the rest quiet; live decides whether it reads as now. */
static void draw_bars(lv_layer_t *layer, const lv_area_t *box, const uint8_t *bins,
                      const uint8_t *hold, int live)
{
    int32_t w = lv_area_get_width(box);
    int32_t h = lv_area_get_height(box);
    int32_t pitch = w / WAVE_SPECTRUM_BINS;
    int32_t x0;
    int lo = wave_spectrum_bin_of(WAVE_BAND_LO_HZ);
    int hi = wave_spectrum_bin_of(WAVE_BAND_HI_HZ);
    lv_color_t surface = pos_theme_color(POS_COLOR_SURFACE);
    lv_color_t accent = pos_theme_color(POS_COLOR_ACCENT_PRIMARY);
    lv_color_t quiet = lv_color_mix(pos_theme_color(POS_COLOR_TEXT_SECONDARY), surface, 150);
    int i;

    if (pitch < 1 || h < 8) {
        return;
    }
    x0 = box->x1 + (w - pitch * WAVE_SPECTRUM_BINS) / 2;
    fill(layer, x0 + lo * pitch, box->y1, x0 + (hi + 1) * pitch - 1, box->y2,
         lv_color_mix(accent, surface, 26), 2);
    for (i = 0; i < WAVE_SPECTRUM_BINS; i++) {
        int in_band = i >= lo && i <= hi;
        int32_t bar = 2 + shown_level(bins[i]) * (h - 2) / 255;
        int32_t x = x0 + i * pitch;
        int32_t gap = pitch >= 3 ? 1 : 0;
        lv_color_t c = !live ? quiet : in_band ? accent : lv_color_mix(accent, quiet, 60);

        fill(layer, x, box->y2 - bar + 1, x + pitch - 1 - gap, box->y2, c, 0);
        if (hold && hold[i] > bins[i]) {
            int32_t y = box->y2 - (2 + shown_level(hold[i]) * (h - 2) / 255) + 1;

            fill(layer, x, y, x + pitch - 1 - gap, y + 1, pos_theme_color(POS_COLOR_TEXT_PRIMARY), 0);
        }
    }
}

/* The link card's strip: what the microphone hears, or a send's progress. */
static void strip_draw(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);
    const struct wave_view *v = &a->ctl.view;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box;

    lv_obj_get_content_coords(lv_event_get_target(e), &box);
    if (v->progress_permille >= 0) {
        int32_t w = lv_area_get_width(&box);
        int32_t mid = (box.y1 + box.y2) / 2;
        lv_color_t tx = pos_theme_color(POS_COLOR_RADIO_TX);

        fill(layer, box.x1, mid - 6, box.x2, mid + 5,
             lv_color_mix(tx, pos_theme_color(POS_COLOR_SURFACE), 50), 6);
        fill(layer, box.x1, mid - 6, box.x1 + w * v->progress_permille / 1000 - 1, mid + 5, tx, 6);
        return;
    }
    if (!v->scope_live) {
        /* No microphone, no picture: a rule where the bars would stand. */
        fill(layer, box.x1, box.y2, box.x2, box.y2, pos_theme_color(POS_COLOR_LINE), 0);
        return;
    }
    draw_bars(layer, &box, v->scope.bins, NULL, 1);
}

static void bars_draw(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);
    static const char *const ticks[] = { "0", "3k", "6k", "9k", "12k" };
    const lv_font_t *font = role_font(POS_STYLE_CAPTION);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box;
    int32_t axis = font ? lv_font_get_line_height(font) + 4 : 0;
    int32_t pitch;
    int32_t x0;
    int i;

    lv_obj_get_content_coords(lv_event_get_target(e), &box);
    pitch = lv_area_get_width(&box) / WAVE_SPECTRUM_BINS;
    x0 = box.x1 + (lv_area_get_width(&box) - pitch * WAVE_SPECTRUM_BINS) / 2;
    box.y2 -= axis;
    /* Level lines every quarter, so the eye has something to read against. */
    for (i = 1; i < 4; i++) {
        int32_t y = box.y1 + lv_area_get_height(&box) * i / 4;

        fill(layer, box.x1, y, box.x2, y, pos_theme_color(POS_COLOR_LINE), 0);
    }
    draw_bars(layer, &box, a->shown.bins, a->hold, a->ctl.view.scope_live && !a->frozen);
    if (!font || pitch < 1) {
        return;
    }
    for (i = 0; i < 5; i++) {
        lv_draw_label_dsc_t d;
        int32_t x = x0 + pitch * WAVE_SPECTRUM_BINS * i / 4;
        lv_area_t t = { x - 40, box.y2 + 5, x + 40, box.y2 + axis };

        lv_draw_label_dsc_init(&d);
        d.font = font;
        d.color = pos_theme_color(POS_COLOR_TEXT_SECONDARY);
        d.text = ticks[i];
        d.align = i == 0 ? LV_TEXT_ALIGN_LEFT : i == 4 ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_CENTER;
        if (i == 0) {
            t.x1 = x;
        } else if (i == 4) {
            t.x2 = x;
        }
        lv_draw_label(layer, &d, &t);
    }
}

static void scope_draw(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box;
    int32_t w;
    int32_t h;
    int32_t mid;
    lv_color_t ink = a->ctl.view.scope_live && !a->frozen
                         ? pos_theme_color(POS_COLOR_RADIO_RX)
                         : lv_color_mix(pos_theme_color(POS_COLOR_TEXT_SECONDARY),
                                        pos_theme_color(POS_COLOR_SURFACE), 150);
    int peak = 4;
    int32_t last = 0;
    int i;

    lv_obj_get_content_coords(lv_event_get_target(e), &box);
    w = lv_area_get_width(&box);
    h = lv_area_get_height(&box);
    mid = box.y1 + h / 2;
    fill(layer, box.x1, mid, box.x2, mid, pos_theme_color(POS_COLOR_LINE), 0);
    if (!a->shown_any) {
        return;
    }
    /* A quiet room would be a flat line at full scale: the trace is scaled to
     * its own peak, within reason, so a waveform is always a waveform. */
    for (i = 0; i < WAVE_SCOPE_BYTES; i++) {
        int d = abs((int)a->shown.scope[i] - 128);

        if (d > peak) {
            peak = d;
        }
    }
    for (i = 0; i < WAVE_SCOPE_COLUMNS; i++) {
        int32_t x1 = box.x1 + w * i / WAVE_SCOPE_COLUMNS;
        int32_t x2 = box.x1 + w * (i + 1) / WAVE_SCOPE_COLUMNS - 1;
        int lo = (int)a->shown.scope[2 * i] - 128;
        int hi = (int)a->shown.scope[2 * i + 1] - 128;
        int32_t y1 = mid - hi * (h / 2 - 2) / peak;
        int32_t y2 = mid - lo * (h / 2 - 2) / peak;

        /* Joined to the column before, so the trace is one line and not a
         * row of marks. */
        if (i > 0 && last < y1) {
            y1 = last;
        } else if (i > 0 && last > y2) {
            y2 = last;
        }
        last = (mid - hi * (h / 2 - 2) / peak + mid - lo * (h / 2 - 2) / peak) / 2;
        fill(layer, x1, y1 < box.y1 ? box.y1 : y1, x2, (y2 > box.y2 ? box.y2 : y2) + 1, ink, 0);
    }
}

/* The waterfall's colours: nothing, through the quiet accent and the accent,
 * to the text colour for the loudest. Rebuilt when the theme changes. */
static void fall_palette(struct wave_app *a)
{
    lv_color_t stops[4] = {
        pos_theme_color(POS_COLOR_SURFACE),
        lv_color_mix(pos_theme_color(POS_COLOR_ACCENT_SECONDARY), pos_theme_color(POS_COLOR_SURFACE),
                     110),
        pos_theme_color(POS_COLOR_ACCENT_PRIMARY),
        pos_theme_color(POS_COLOR_TEXT_PRIMARY),
    };
    static const int at[4] = { 0, 96, 200, 255 };
    int i;
    int s = 0;

    for (i = 0; i < 256; i++) {
        while (s < 2 && i > at[s + 1]) {
            s++;
        }
        a->fall_lut[i] = lv_color_to_u16(lv_color_mix(
            stops[s + 1], stops[s], (uint8_t)((i - at[s]) * 255 / (at[s + 1] - at[s]))));
    }
}

static void fall_clear(struct wave_app *a)
{
    int i;

    for (i = 0; a->fall_px && i < a->fall_w * a->fall_h; i++) {
        a->fall_px[i] = a->fall_lut[0];
    }
    if (a->fall_px) {
        lv_image_cache_drop(&a->fall_dsc);
        lv_obj_invalidate(a->fall_image);
    }
}

/* The waterfall is its own pixels, exactly as large as its panel: a new frame
 * is one memmove and a few rows written, and LVGL only copies the result. */
static void fall_resize(struct wave_app *a)
{
    int32_t cw = lv_obj_get_content_width(a->fall);
    int32_t ch = lv_obj_get_content_height(a->fall);
    int pitch = (int)(cw / WAVE_SPECTRUM_BINS);
    int w = pitch * WAVE_SPECTRUM_BINS;
    int h = (int)(ch > WAVE_FALL_MAX_H ? WAVE_FALL_MAX_H : ch);

    h -= h % WAVE_FALL_ROW_PX;
    if (pitch < 1 || h < WAVE_FALL_ROW_PX || (w == a->fall_w && h == a->fall_h)) {
        return;
    }
    if (a->fall_px) {
        lv_image_cache_drop(&a->fall_dsc);
    }
    free(a->fall_px);
    a->fall_px = malloc((size_t)w * (size_t)h * sizeof(uint16_t));
    a->fall_w = a->fall_px ? w : 0;
    a->fall_h = a->fall_px ? h : 0;
    a->fall_pitch = pitch;
    if (!a->fall_px) {
        set_hidden(a->fall_image, 1);
        return;
    }
    a->fall_dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                    .w = (uint32_t)w, .h = (uint32_t)h, .stride = (uint32_t)w * 2 },
        .data = (const uint8_t *)a->fall_px,
        .data_size = (uint32_t)((size_t)w * (size_t)h * 2),
    };
    lv_image_set_src(a->fall_image, &a->fall_dsc);
    set_hidden(a->fall_image, 0);
    lv_obj_center(a->fall_image);
    fall_clear(a);
}

static void fall_push(struct wave_app *a, const uint8_t *bins)
{
    size_t stride = (size_t)a->fall_w;
    int x;
    int y;

    if (!a->fall_px) {
        return;
    }
    lv_image_cache_drop(&a->fall_dsc);
    memmove(a->fall_px + stride * WAVE_FALL_ROW_PX, a->fall_px,
            stride * (size_t)(a->fall_h - WAVE_FALL_ROW_PX) * sizeof(uint16_t));
    for (x = 0; x < WAVE_SPECTRUM_BINS; x++) {
        uint16_t c = a->fall_lut[shown_level(bins[x])];
        int k;

        for (k = 0; k < a->fall_pitch; k++) {
            a->fall_px[x * a->fall_pitch + k] = c;
        }
    }
    for (y = 1; y < WAVE_FALL_ROW_PX; y++) {
        memcpy(a->fall_px + stride * (size_t)y, a->fall_px, stride * sizeof(uint16_t));
    }
    lv_obj_invalidate(a->fall_image);
}

static void on_fall_size(lv_event_t *e)
{
    fall_resize(lv_event_get_user_data(e));
}

/* ---- painting ---------------------------------------------------------- */

static const char *message(const struct wave_app *a)
{
    return a->field ? lv_textarea_get_text(a->field) : "";
}

/* One bubble's look: 0 heard, 1 sent, 2 a send that did not go out. */
static void bubble_look(struct wave_app *a, int i, int look)
{
    lv_obj_set_flex_align(a->row[i], look ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    if (look == 1) {
        paint(a->bubble[i], POS_PAINT_BG, POS_COLOR_ACCENT_PRIMARY);
        paint(a->row_text[i], POS_PAINT_TEXT, POS_COLOR_TEXT_ON_ACCENT);
        paint(a->row_meta[i], POS_PAINT_TEXT, POS_COLOR_TEXT_ON_ACCENT);
    } else {
        paint(a->bubble[i], POS_PAINT_BG, look ? POS_COLOR_SURFACE_RAISED : POS_COLOR_SURFACE);
        paint(a->row_text[i], POS_PAINT_TEXT, look ? POS_COLOR_TEXT_SECONDARY : POS_COLOR_TEXT_PRIMARY);
        paint(a->row_meta[i], POS_PAINT_TEXT, look ? POS_COLOR_STATUS_ERROR : POS_COLOR_TEXT_SECONDARY);
    }
}

static void paint_chat(struct wave_app *a)
{
    const struct wave_view *v = &a->ctl.view;
    const struct wave_history *h = &v->history;
    int64_t today = wall_s();
    int n = wave_history_count(h);
    int shown = n > WAVE_ROWS ? WAVE_ROWS : n;
    int pending = v->send_pending;
    int i;

    if (a->painted_once && a->painted_changes == h->changes && a->painted_pending == pending) {
        return;
    }
    a->painted_once = 1;
    a->painted_changes = h->changes;
    a->painted_pending = pending;
    /* Oldest at the top, as a conversation reads; the history is newest first. */
    for (i = 0; i < WAVE_ROWS; i++) {
        const struct wave_history_entry *e = i < shown ? wave_history_at(h, shown - 1 - i) : NULL;

        if (e) {
            char meta[64];
            char text[2 * WAVE_HISTORY_DATA_MAX + 16];

            wave_view_format_bubble(e, today, meta, sizeof(meta), text, sizeof(text));
            set_text(a->row_text[i], text);
            set_text(a->row_meta[i], meta);
            set_hidden(a->row_meta[i], meta[0] == '\0');
            bubble_look(a, i, e->dir != WAVE_DIR_TX ? 0 : e->result == WAVE_RESULT_OK ? 1 : 2);
        }
        set_hidden(a->row[i], e == NULL);
    }
    if (pending) {
        set_text(a->row_text[WAVE_ROWS], v->tx_text);
        set_text(a->row_meta[WAVE_ROWS], "SENDING");
        bubble_look(a, WAVE_ROWS, 1);
    }
    set_hidden(a->row[WAVE_ROWS], !pending);
    set_hidden(a->empty_note, n > 0 || pending);
    /* The newest is at the bottom: show it. */
    lv_obj_update_layout(a->chat);
    lv_obj_scroll_to_y(a->chat, LV_COORD_MAX, LV_ANIM_OFF);
}

static void paint_link(struct wave_app *a)
{
    static const enum pos_color_token inks[] = {
        [WAVE_LINK_OFF] = POS_COLOR_TEXT_SECONDARY,   [WAVE_LINK_STARTING] = POS_COLOR_TEXT_SECONDARY,
        [WAVE_LINK_LISTENING] = POS_COLOR_RADIO_RX,   [WAVE_LINK_RECEIVING] = POS_COLOR_STATUS_WARN,
        [WAVE_LINK_RECEIVED] = POS_COLOR_STATUS_OK,   [WAVE_LINK_SENDING] = POS_COLOR_RADIO_TX,
        [WAVE_LINK_SENT] = POS_COLOR_STATUS_OK,       [WAVE_LINK_BUSY] = POS_COLOR_ACCENT_PRIMARY,
        [WAVE_LINK_ERROR] = POS_COLOR_STATUS_ERROR,
    };
    struct wave_view *v = &a->ctl.view;

    set_text(a->title, v->link_title);
    set_text(a->detail, v->link_detail);
    set_tone(a->detail, v->link == WAVE_LINK_ERROR ? WAVE_TONE_ERROR : WAVE_TONE_MUTED);
    paint(a->beacon, POS_PAINT_BG, inks[v->link]);
    paint(a->title, POS_PAINT_TEXT,
          v->link == WAVE_LINK_LISTENING || v->link == WAVE_LINK_STARTING ? POS_COLOR_TEXT_PRIMARY
                                                                          : inks[v->link]);
    /* Listening is the resting state and reads quietly; MIC OFF is the one
     * that asks to be noticed. */
    set_text(label_of(a->mic_btn), v->mic_label);
    set_primary(a->mic_btn, !v->listen_on);
    /* The strip moves with the analyser, and with a send's progress. */
    if (a->strip_seq != v->scope_seq + (unsigned)(v->progress_permille + 1) * 7919u +
                            (unsigned)v->scope_live) {
        a->strip_seq = v->scope_seq + (unsigned)(v->progress_permille + 1) * 7919u +
                       (unsigned)v->scope_live;
        if (a->tab == TAB_WAVE) {
            lv_obj_invalidate(a->strip);
        }
    }
}

static void paint_spectrum(struct wave_app *a)
{
    struct wave_view *v = &a->ctl.view;
    const char *note = "";
    char buf[48];
    int moved = 0;
    int i;

    if (v->scope_live && !a->frozen && a->shown_seq != v->scope_seq) {
        a->shown_seq = v->scope_seq;
        a->shown = v->scope;
        a->shown_any = 1;
        for (i = 0; i < WAVE_SPECTRUM_BINS; i++) {
            int fallen = a->hold[i] > 3 ? a->hold[i] - 3 : 0;

            a->hold[i] = (uint8_t)(a->shown.bins[i] > fallen ? a->shown.bins[i] : fallen);
        }
        moved = 1;
    }
    if (a->tab != TAB_SPECTRUM) {
        return;
    }
    if (moved) {
        fall_push(a, a->shown.bins);
        lv_obj_invalidate(a->bars);
        lv_obj_invalidate(a->scope);
    }

    if (!a->shown_any || a->shown.peak_db >= WAVE_SPECTRUM_FLOOR_DB - 6) {
        snprintf(buf, sizeof(buf), "-- Hz");
    } else {
        snprintf(buf, sizeof(buf), "%d Hz", a->shown.peak_hz);
    }
    set_text(a->peak_value, buf);
    set_text(a->peak_caption,
             a->shown_any && a->shown.peak_db < 60 && a->shown.peak_hz >= WAVE_BAND_LO_HZ &&
                     a->shown.peak_hz <= WAVE_BAND_HI_HZ
                 ? "PEAK  IN WAVE BAND"
                 : "PEAK");
    if (a->shown_any) {
        snprintf(buf, sizeof(buf), "-%d dB", a->shown.rms_db);
    } else {
        snprintf(buf, sizeof(buf), "-- dB");
    }
    set_text(a->level_value, buf);

    if (!v->listen_on) {
        note = "MICROPHONE OFF";
        set_text(label_of(a->freeze_btn), "MIC ON");
        set_primary(a->freeze_btn, 1);
    } else {
        set_text(label_of(a->freeze_btn), a->frozen ? "RESUME" : "FREEZE");
        set_primary(a->freeze_btn, a->frozen);
        if (a->frozen) {
            note = "FROZEN";
        } else if (v->link == WAVE_LINK_SENDING) {
            note = "SENDING - BACK IN A MOMENT";
        } else if (v->link == WAVE_LINK_ERROR) {
            note = "NO MICROPHONE";
        } else if (!v->scope_live) {
            note = "STARTING";
        }
    }
    set_text(a->spec_note, note);
    set_hidden(a->spec_note, note[0] == '\0');
}

static void paint_setup(struct wave_app *a)
{
    struct wave_view *v = &a->ctl.view;
    int n = wave_history_count(&v->history);
    char buf[64];
    int i;

    for (i = 0; i < wave_preset_count() && i < 8; i++) {
        set_primary(a->preset_btn[i], i == v->preset);
        set_enabled(a->preset_btn[i], v->can_pick_preset || i == v->preset);
    }
    set_text(a->summary, v->preset_summary);
    set_text(label_of(a->setup_mic_btn), v->mic_label);
    set_primary(a->setup_mic_btn, !v->listen_on);
    set_text(label_of(a->clear_btn), v->clear_label);
    set_enabled(a->clear_btn, v->clear_enabled);
    if (n == 0) {
        snprintf(buf, sizeof(buf), "No messages kept");
    } else {
        snprintf(buf, sizeof(buf), "%d message%s kept on this device", n, n == 1 ? "" : "s");
    }
    set_text(a->history_note, buf);
}

static void repaint(struct wave_app *a)
{
    struct wave_view *v = &a->ctl.view;
    int kb = pocketos_shell_keyboard_visible();
    uint32_t sig = pos_theme_rgb(POS_COLOR_SURFACE) ^ (pos_theme_rgb(POS_COLOR_ACCENT_PRIMARY) << 1);
    char buf[32];
    size_t i;

    wave_view_refresh(v, message(a), now_ms());

    if (sig != a->theme_sig) {
        /* A new theme or display mode: every colour this screen put on an
         * object by name is put on again, and the waterfall starts over. */
        a->theme_sig = sig;
        for (i = 0; i <= WAVE_ROWS; i++) {
            lv_obj_set_user_data(a->bubble[i], NULL);
            lv_obj_set_user_data(a->row_text[i], NULL);
            lv_obj_set_user_data(a->row_meta[i], NULL);
        }
        lv_obj_set_user_data(a->beacon, NULL);
        lv_obj_set_user_data(a->title, NULL);
        a->painted_once = 0;
        fall_palette(a);
        fall_clear(a);
    }

    /* A message that arrives while another tab is open is counted on the
     * WAVE tab until it is looked at. */
    if (v->rx_at_ms != a->seen_rx_at) {
        a->seen_rx_at = v->rx_at_ms;
        if (a->tab != TAB_WAVE) {
            a->unseen++;
        }
    }
    if (a->unseen > 0) {
        snprintf(buf, sizeof(buf), "WAVE +%d", a->unseen);
    } else {
        snprintf(buf, sizeof(buf), "%s", tab_names[TAB_WAVE]);
    }
    set_text(label_of(a->tab_btn[TAB_WAVE]), buf);
    for (i = 0; i < TAB_COUNT; i++) {
        set_primary(a->tab_btn[i], (int)i == (int)a->tab);
    }

    paint_link(a);
    paint_chat(a);
    for (i = 0; i < WAVE_QUICK; i++) {
        set_enabled(a->quick_btn[i], v->can_pick_preset);
    }
    set_text(a->counter, v->counter);
    set_tone(a->counter, v->counter_tone);
    set_hidden(a->counter, message(a)[0] == '\0');
    set_text(label_of(a->send_btn), v->send_label);
    set_primary(a->send_btn, v->send_primary);
    set_enabled(a->send_btn, v->send_enabled);
    set_text(label_of(a->keys_btn), kb ? "HIDE" : "KEYS");

    paint_spectrum(a);
    paint_setup(a);

    if (a->hint_shown != v->status_hint) {
        pocketos_shell_set_status_hint(v->status_hint);
        a->hint_shown = v->status_hint;
    }
}

/* ---- layout ------------------------------------------------------------ */

static void show_tab(struct wave_app *a)
{
    int strip = a->layout.shape == WAVE_SHAPE_STRIP;
    int i;

    for (i = 0; i < TAB_COUNT; i++) {
        set_hidden(a->page[i], i != (int)(strip ? TAB_WAVE : a->tab));
    }
}

static void shape(struct wave_app *a)
{
    const struct wave_layout *l = &a->layout;
    int wide = l->shape == WAVE_SHAPE_WIDE;
    int strip = l->shape == WAVE_SHAPE_STRIP;
    int32_t chat_w;
    int i;

    /* The tabs: a bar across the top in portrait, a rail on the left in
     * landscape, where height is what is short. */
    set_hidden(a->nav, strip);
    lv_obj_set_flex_flow(a->frame, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_flow(a->nav, wide ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
    lv_obj_set_size(a->nav, wide ? WAVE_NAV_W : LV_PCT(100), wide ? LV_PCT(100) : WAVE_BTN_H);
    for (i = 0; i < TAB_COUNT; i++) {
        lv_obj_set_size(a->tab_btn[i], wide ? LV_PCT(100) : 0, wide ? 0 : WAVE_BTN_H);
    }
    if (wide) {
        lv_obj_set_size(a->pages, 0, LV_PCT(100));
    } else {
        lv_obj_set_size(a->pages, LV_PCT(100), 0);
    }
    lv_obj_set_flex_grow(a->pages, 1);

    /* WAVE: the card over the conversation in portrait; beside it, with the
     * quick messages, in landscape. */
    set_hidden(a->top, strip);
    set_hidden(a->keys_btn, !l->show_keys);
    set_hidden(a->side, !wide);
    lv_obj_set_height(a->strip, wide ? WAVE_STRIP_WIDE_H : WAVE_STRIP_H);
    lv_obj_set_flex_flow(a->top, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    if (wide) {
        lv_obj_set_parent(a->card, a->side);
        lv_obj_set_parent(a->quick, a->side);
        lv_obj_set_size(a->chat, 0, LV_PCT(100));
        lv_obj_set_flex_flow(a->quick, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_size(a->quick, LV_PCT(100), 0);
        lv_obj_set_flex_grow(a->quick, 1);
        lv_obj_set_scroll_dir(a->quick, LV_DIR_VER);
    } else {
        lv_obj_set_parent(a->card, a->top);
        lv_obj_move_to_index(a->card, 0);
        lv_obj_set_parent(a->quick, a->top);
        lv_obj_set_size(a->chat, LV_PCT(100), 0);
        lv_obj_set_flex_flow(a->quick, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_grow(a->quick, 0);
        lv_obj_set_size(a->quick, LV_PCT(100), WAVE_BTN_H);
        lv_obj_set_scroll_dir(a->quick, LV_DIR_HOR);
    }
    lv_obj_set_flex_grow(a->chat, 1);

    /* SPECTRUM: stacked in portrait; the waterfall beside the bars in
     * landscape. */
    lv_obj_set_flex_flow(a->viz, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    if (wide) {
        lv_obj_set_size(a->viz_a, 0, LV_PCT(100));
        lv_obj_set_size(a->fall, 0, LV_PCT(100));
    } else {
        lv_obj_set_size(a->viz_a, LV_PCT(100), 0);
        lv_obj_set_size(a->fall, LV_PCT(100), 0);
    }
    lv_obj_set_flex_grow(a->viz_a, 1);
    lv_obj_set_flex_grow(a->fall, 1);

    show_tab(a);
    lv_obj_update_layout(a->frame);
    /* A bubble is as wide as its text, up to most of the conversation. */
    chat_w = lv_obj_get_content_width(a->chat);
    for (i = 0; i <= WAVE_ROWS && chat_w > 0; i++) {
        lv_obj_set_style_max_width(a->row_text[i], chat_w * 4 / 5 - 28, 0);
        lv_obj_set_style_max_width(a->row_meta[i], chat_w * 4 / 5 - 28, 0);
    }
    fall_resize(a);
}

static void layout(struct wave_app *a)
{
    struct pos_insets in;
    const lv_area_t *area;
    int32_t w;
    int32_t h;

    if (!pocketui_layout_begin(&a->guard, a->frame, &in)) {
        return;
    }
    area = &a->guard.area;
    lv_obj_set_style_pad_left(a->frame, in.left, 0);
    lv_obj_set_style_pad_top(a->frame, in.top, 0);
    lv_obj_set_style_pad_right(a->frame, in.right, 0);
    lv_obj_set_style_pad_bottom(a->frame, in.bottom, 0);
    w = lv_area_get_width(area) - in.left - in.right;
    h = lv_area_get_height(area) - in.top - in.bottom;
    wave_layout_choose(&a->layout, (int)w, (int)h, a->landscape,
                       pocketos_shell_keyboard_visible());
    shape(a);
    a->painted_once = 0;
}

/* The frame is the body's content box, so this is the body changing size:
 * the keyboard came up or went down, or this is the first layout pass. */
static void on_frame_size(lv_event_t *e)
{
    layout(lv_event_get_user_data(e));
}

/* ---- doing ------------------------------------------------------------- */

static void send_now(struct wave_app *a)
{
    if (wave_ctl_send(&a->ctl, message(a), now_ms(), wall_s()) == 0) {
        /* The text is in the send (and the conversation); the field is free
         * for the next one, and the keyboard goes so the answer can be seen. */
        lv_textarea_set_text(a->field, "");
        pocketos_shell_keyboard_hide();
    }
    repaint(a);
}

static void on_poll(lv_timer_t *t)
{
    struct wave_app *a = lv_timer_get_user_data(t);
    int front = pocketos_shell_app_in_front();
    int busy;
    int events;

    /* The microphone listens only while Wave is in front: never behind the
     * lock, and not under a ringing alarm, which needs the audio device. The
     * toggle comes back by itself when Wave is in front again. */
    if (!front && a->ctl.view.listen_on) {
        a->held_back = 1;
        wave_ctl_listen(&a->ctl, now_ms(), wall_s());
    } else if (front && a->held_back) {
        a->held_back = 0;
        if (!a->ctl.view.listen_on) {
            wave_ctl_listen(&a->ctl, now_ms(), wall_s());
        }
    }
    /* Busy before this poll, not after it: the poll that delivers the exit is
     * the one whose result has to reach the screen. */
    busy = wave_session_active(&a->ctl.session) || a->ctl.view.phase != WAVE_PHASE_IDLE;
    events = wave_ctl_poll(&a->ctl, now_ms(), wall_s());

    /* SENT stays for a moment after its helper has gone. */
    if (busy || events || a->ctl.view.clear_armed_ms || a->ctl.view.link == WAVE_LINK_SENT) {
        repaint(a);
    }
}

/* ---- events ------------------------------------------------------------ */

static void on_tab(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);
    lv_obj_t *b = lv_event_get_current_target(e);
    int i;

    for (i = 0; i < TAB_COUNT; i++) {
        if (b == a->tab_btn[i]) {
            a->tab = (enum wave_tab)i;
        }
    }
    if (a->tab == TAB_WAVE) {
        a->unseen = 0;
    } else {
        pocketos_shell_keyboard_hide();
    }
    show_tab(a);
    lv_obj_update_layout(a->frame);
    fall_resize(a);
    a->painted_once = 0;
    repaint(a);
}

static void on_send(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);

    /* The button reads STOP (wave_view_refresh): end the send. */
    if ((a->ctl.view.op == WAVE_OP_SEND || a->ctl.view.op == WAVE_OP_CAPTURE) &&
        a->ctl.view.phase == WAVE_PHASE_RUNNING) {
        wave_ctl_stop(&a->ctl, now_ms(), wall_s());
        repaint(a);
        return;
    }
    send_now(a);
}

static void on_quick(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);
    lv_obj_t *b = lv_event_get_current_target(e);
    size_t i;

    for (i = 0; i < WAVE_QUICK; i++) {
        if (b == a->quick_btn[i]) {
            wave_ctl_send(&a->ctl, quick_texts[i], now_ms(), wall_s());
        }
    }
    repaint(a);
}

/* MIC ON / MIC OFF, wherever it is shown. */
static void on_listen(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);

    wave_ctl_listen(&a->ctl, now_ms(), wall_s());
    repaint(a);
}

static void on_freeze(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);

    if (!a->ctl.view.listen_on) {
        /* The button reads MIC ON here: nothing to freeze without it. */
        a->frozen = 0;
        wave_ctl_listen(&a->ctl, now_ms(), wall_s());
    } else {
        a->frozen = !a->frozen;
    }
    lv_obj_invalidate(a->bars);
    lv_obj_invalidate(a->scope);
    repaint(a);
}

static void on_clear(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);

    wave_ctl_clear(&a->ctl, now_ms());
    repaint(a);
}

static void on_preset(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);
    lv_obj_t *b = lv_event_get_current_target(e);
    int i;

    for (i = 0; i < wave_preset_count() && i < 8; i++) {
        if (b == a->preset_btn[i]) {
            wave_ctl_set_preset(&a->ctl, i);
        }
    }
    repaint(a);
}

static void on_keys(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);

    if (wave_layout_keys_shows(&a->layout, pocketos_shell_keyboard_visible())) {
        pos_input_focus(a->field);
        pocketos_shell_keyboard_show(POCKETOS_KB_DONE, NULL, NULL);
    } else {
        pocketos_shell_keyboard_hide();
    }
    repaint(a);
}

/* A bubble: its text into the field, to answer or send it again. */
static void on_bubble(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);
    lv_obj_t *b = lv_event_get_current_target(e);
    int n = wave_history_count(&a->ctl.view.history);
    int shown = n > WAVE_ROWS ? WAVE_ROWS : n;
    int i;

    for (i = 0; i < shown; i++) {
        const struct wave_history_entry *h;

        if (b != a->bubble[i]) {
            continue;
        }
        h = wave_history_at(&a->ctl.view.history, shown - 1 - i);
        if (h && h->len > 0 && wave_view_check_message(h->data, NULL, (char[8]){ 0 }, 8) == 0) {
            lv_textarea_set_text(a->field, h->data);
            pos_input_focus(a->field);
        }
        break;
    }
    repaint(a);
}

static void on_field_clicked(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);
    lv_indev_t *src = lv_indev_active();

    /* A finger only. Enter - the touch keyboard's Done included - reaches
     * the focused field as a click too, after on_field_ready has sent and
     * put the keyboard away; that click must not bring it back. */
    if (!src || lv_indev_get_type(src) != LV_INDEV_TYPE_POINTER) {
        return;
    }
    /* Portrait only: in landscape the physical keyboard types here, and KEYS
     * brings the touch keyboard up when there is none (wave_layout.h). */
    if (a->layout.field_tap_shows_keyboard) {
        pocketos_shell_keyboard_show(POCKETOS_KB_DONE, NULL, NULL);
    }
}

static void on_field_changed(lv_event_t *e)
{
    repaint(lv_event_get_user_data(e));
}

/* Enter from any source (DS 17.4). */
static void on_field_ready(lv_event_t *e)
{
    struct wave_app *a = lv_event_get_user_data(e);

    wave_view_refresh(&a->ctl.view, message(a), now_ms());
    if (a->ctl.view.send_enabled && strcmp(a->ctl.view.send_label, "SEND") == 0) {
        send_now(a);
    } else {
        pocketos_shell_keyboard_hide();
    }
}

/* ---- building ---------------------------------------------------------- */

static lv_obj_t *panel(lv_obj_t *parent, lv_event_cb_t draw, struct wave_app *a)
{
    lv_obj_t *p = lv_obj_create(parent);

    lv_obj_remove_style_all(p);
    pos_style_add(p, POS_STYLE_SLAB, 0);
    lv_obj_set_style_pad_all(p, 10, 0);
    lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    if (draw) {
        lv_obj_add_event_cb(p, draw, LV_EVENT_DRAW_MAIN, a);
        /* It draws in theme colours of its own choosing. */
        pos_theme_watch(p);
    }
    return p;
}

static void build_nav(struct wave_app *a)
{
    int i;

    a->nav = box(a->frame, LV_FLEX_FLOW_ROW, 8);
    for (i = 0; i < TAB_COUNT; i++) {
        a->tab_btn[i] = button(a->nav, tab_names[i], on_tab, a);
        lv_obj_set_flex_grow(a->tab_btn[i], 1);
    }
}

static void build_card(struct wave_app *a)
{
    lv_obj_t *head;
    lv_obj_t *words;

    a->card = panel(a->top, NULL, a);
    lv_obj_set_flex_flow(a->card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(a->card, 14, 0);
    lv_obj_set_style_pad_row(a->card, 10, 0);
    lv_obj_set_size(a->card, LV_PCT(100), LV_SIZE_CONTENT);

    head = box(a->card, LV_FLEX_FLOW_ROW, 12);
    lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(head, WAVE_BTN_H, 0);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    /* Words first; the beacon only repeats them in colour (DS 2). */
    a->beacon = lv_obj_create(head);
    lv_obj_remove_style_all(a->beacon);
    lv_obj_set_size(a->beacon, 14, 14);
    lv_obj_set_style_radius(a->beacon, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(a->beacon, LV_OPA_COVER, 0);
    lv_obj_clear_flag(a->beacon, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    words = box(head, LV_FLEX_FLOW_COLUMN, 2);
    lv_obj_set_size(words, 0, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(words, 1);
    a->title = pocketui_label(words, "", POS_STYLE_TITLE);
    a->detail = wrap_label(words, "", POS_STYLE_TEXT_MUTED);

    a->mic_btn = button(head, "MIC ON", on_listen, a);
    lv_obj_set_width(a->mic_btn, WAVE_MIC_W);

    a->strip = lv_obj_create(a->card);
    lv_obj_remove_style_all(a->strip);
    lv_obj_set_size(a->strip, LV_PCT(100), WAVE_STRIP_H);
    lv_obj_clear_flag(a->strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->strip, strip_draw, LV_EVENT_DRAW_MAIN, a);
    pos_theme_watch(a->strip);
}

static void build_chat(struct wave_app *a)
{
    int i;

    a->chat = box(a->top, LV_FLEX_FLOW_COLUMN, 8);
    /* The one part whose length is unbounded scrolls inside itself; the body
     * never does (DS 17.1). */
    lv_obj_add_flag(a->chat, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(a->chat, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(a->chat, LV_SCROLLBAR_MODE_AUTO);

    a->empty_note = wrap_label(a->chat,
                               "No messages yet. Whatever Wave hears appears here. Type below, "
                               "or tap a quick message, to send.",
                               POS_STYLE_TEXT_MUTED);
    for (i = 0; i <= WAVE_ROWS; i++) {
        lv_obj_t *row = box(a->chat, LV_FLEX_FLOW_ROW, 0);
        lv_obj_t *b = box(row, LV_FLEX_FLOW_COLUMN, 4);

        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_size(b, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(b, WAVE_BTN_H, 0);
        lv_obj_set_style_min_width(b, WAVE_BTN_H, 0);
        lv_obj_set_style_pad_hor(b, 14, 0);
        lv_obj_set_style_pad_ver(b, 10, 0);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        pos_style_add(b, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        if (i < WAVE_ROWS) {
            lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE);
            lv_obj_add_event_cb(b, on_bubble, LV_EVENT_CLICKED, a);
        }
        a->row_text[i] = pocketui_label(b, "", POS_STYLE_ROW_TITLE);
        lv_label_set_long_mode(a->row_text[i], LV_LABEL_LONG_WRAP);
        a->row_meta[i] = pocketui_label(b, "", POS_STYLE_CAPTION);
        a->row[i] = row;
        a->bubble[i] = b;
        set_hidden(row, 1);
    }
}

static void build_quick(struct wave_app *a)
{
    size_t i;

    a->quick = box(a->top, LV_FLEX_FLOW_ROW, 8);
    lv_obj_add_flag(a->quick, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(a->quick, LV_SCROLLBAR_MODE_OFF);
    for (i = 0; i < WAVE_QUICK; i++) {
        a->quick_btn[i] = button(a->quick, quick_texts[i], on_quick, a);
        lv_obj_set_width(a->quick_btn[i], LV_SIZE_CONTENT);
        lv_obj_set_style_min_width(a->quick_btn[i], 84, 0);
        lv_obj_set_style_pad_hor(a->quick_btn[i], 18, 0);
        set_primary(a->quick_btn[i], 0);
    }
}

static void build_composer(struct wave_app *a)
{
    lv_obj_t *wrap;
    lv_obj_t *row;

    a->composer = box(a->page[TAB_WAVE], LV_FLEX_FLOW_COLUMN, 4);
    lv_obj_set_size(a->composer, LV_PCT(100), LV_SIZE_CONTENT);
    a->counter = pocketui_label(a->composer, "", POS_STYLE_TEXT_MUTED);
    lv_obj_set_width(a->counter, LV_PCT(100));
    lv_obj_set_style_text_align(a->counter, LV_TEXT_ALIGN_RIGHT, 0);

    row = hrow(a->composer);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    a->field = pocketui_text_field(row, "Type a short message", true);
    wrap = lv_obj_get_parent(a->field);
    lv_obj_set_width(wrap, 0);
    lv_obj_set_flex_grow(wrap, 1);
    lv_textarea_set_max_length(a->field, WAVE_MAX_MESSAGE_BYTES);
    lv_obj_add_event_cb(a->field, on_field_clicked, LV_EVENT_CLICKED, a);
    lv_obj_add_event_cb(a->field, on_field_changed, LV_EVENT_VALUE_CHANGED, a);
    lv_obj_add_event_cb(a->field, on_field_ready, LV_EVENT_READY, a);

    a->send_btn = button(row, "SEND", on_send, a);
    lv_obj_set_width(a->send_btn, WAVE_SEND_W);
    a->keys_btn = button(row, "KEYS", on_keys, a);
    lv_obj_set_width(a->keys_btn, WAVE_KEYS_W);
    set_primary(a->keys_btn, 0);
}

static void build_wave(struct wave_app *a)
{
    lv_obj_t *p = a->page[TAB_WAVE];

    a->top = box(p, LV_FLEX_FLOW_COLUMN, WAVE_GAP);
    lv_obj_set_width(a->top, LV_PCT(100));
    lv_obj_set_height(a->top, 0);
    lv_obj_set_flex_grow(a->top, 1);
    build_card(a);
    build_chat(a);
    build_quick(a);
    a->side = box(a->top, LV_FLEX_FLOW_COLUMN, WAVE_GAP);
    lv_obj_set_size(a->side, WAVE_RAIL_W, LV_PCT(100));
    build_composer(a);
}

static lv_obj_t *readout(lv_obj_t *parent, const char *caption, lv_obj_t **caption_out,
                         lv_obj_t **value_out)
{
    lv_obj_t *t = panel(parent, NULL, NULL);
    lv_obj_t *c;

    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(t, 2, 0);
    lv_obj_set_style_pad_hor(t, 14, 0);
    lv_obj_set_size(t, 0, LV_PCT(100));
    lv_obj_set_flex_grow(t, 1);
    c = pocketui_label(t, caption, POS_STYLE_CAPTION);
    *value_out = pocketui_label(t, "", POS_STYLE_TITLE);
    if (caption_out) {
        *caption_out = c;
    }
    return t;
}

/* What a picture is, in its top left corner. */
static void corner_caption(lv_obj_t *parent, const char *text)
{
    lv_obj_t *c = pocketui_label(parent, text, POS_STYLE_CAPTION);

    /* In a band of the panel's own padding, above what it draws. */
    lv_obj_set_style_pad_top(parent, WAVE_CAPTION_BAND, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_FLOATING);
    lv_obj_align(c, LV_ALIGN_TOP_LEFT, 2, 4 - WAVE_CAPTION_BAND);
}

static void build_spectrum(struct wave_app *a)
{
    lv_obj_t *p = a->page[TAB_SPECTRUM];
    lv_obj_t *stats = box(p, LV_FLEX_FLOW_ROW, 8);
    lv_obj_t *t;

    lv_obj_set_size(stats, LV_PCT(100), 76);
    lv_obj_set_flex_align(stats, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    t = readout(stats, "PEAK", &a->peak_caption, &a->peak_value);
    lv_obj_set_flex_grow(t, 3);
    t = readout(stats, "LEVEL", NULL, &a->level_value);
    lv_obj_set_flex_grow(t, 2);
    a->freeze_btn = button(stats, "FREEZE", on_freeze, a);
    lv_obj_set_size(a->freeze_btn, WAVE_MIC_W, 76);
    set_primary(a->freeze_btn, 0);

    a->viz = box(p, LV_FLEX_FLOW_COLUMN, 8);
    lv_obj_set_size(a->viz, LV_PCT(100), 0);
    lv_obj_set_flex_grow(a->viz, 1);
    a->viz_a = box(a->viz, LV_FLEX_FLOW_COLUMN, 8);
    a->bars = panel(a->viz_a, bars_draw, a);
    lv_obj_set_size(a->bars, LV_PCT(100), 0);
    lv_obj_set_flex_grow(a->bars, 1);
    a->scope = panel(a->viz_a, scope_draw, a);
    lv_obj_set_size(a->scope, LV_PCT(100), 108);
    corner_caption(a->bars, "SPECTRUM");
    corner_caption(a->scope, "WAVEFORM  20 MS");

    a->fall = panel(a->viz, NULL, a);
    a->fall_image = lv_image_create(a->fall);
    lv_obj_remove_flag(a->fall_image, LV_OBJ_FLAG_CLICKABLE);
    set_hidden(a->fall_image, 1);
    lv_obj_add_event_cb(a->fall, on_fall_size, LV_EVENT_SIZE_CHANGED, a);
    corner_caption(a->fall, "WATERFALL  NEWEST ON TOP");

    /* Why the picture is not moving, in words, over the picture. */
    a->spec_note = pocketui_label(a->bars, "", POS_STYLE_CHIP);
    pos_style_add(a->spec_note, POS_STYLE_CHIP_OFF, 0);
    lv_obj_add_flag(a->spec_note, LV_OBJ_FLAG_FLOATING);
    lv_obj_align(a->spec_note, LV_ALIGN_TOP_MID, 0, 8);
}

static lv_obj_t *setup_row(lv_obj_t *parent, const char *text, lv_event_cb_t cb,
                           struct wave_app *a, lv_obj_t **note_out, const char *note)
{
    lv_obj_t *r = hrow(parent);
    lv_obj_t *b = button(r, text, cb, a);
    lv_obj_t *n = pocketui_label(r, note, POS_STYLE_TEXT_MUTED);

    lv_obj_set_height(r, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(r, WAVE_BTN_H, 0);
    lv_obj_set_style_pad_column(r, 14, 0);
    lv_obj_set_width(b, WAVE_SETUP_BTN_W);
    lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(n, 0);
    lv_obj_set_flex_grow(n, 1);
    if (note_out) {
        *note_out = n;
    }
    return b;
}

static void build_setup(struct wave_app *a)
{
    lv_obj_t *p = a->page[TAB_SETUP];
    lv_obj_t *r;
    int i;

    lv_obj_set_style_pad_row(p, 10, 0);
    pocketui_label(p, "SPEED", POS_STYLE_SECTION_HEADING);
    r = hrow(p);
    for (i = 0; i < wave_preset_count() && i < 8; i++) {
        const struct wave_preset *pr = wave_preset_get(i);

        a->preset_btn[i] = button(r, pr->label, on_preset, a);
        lv_obj_set_width(a->preset_btn[i], 0);
        lv_obj_set_flex_grow(a->preset_btn[i], 1);
    }
    a->summary = wrap_label(p, "", POS_STYLE_TEXT_MUTED);
    lv_obj_set_style_pad_bottom(a->summary, 10, 0);

    pocketui_label(p, "MICROPHONE", POS_STYLE_SECTION_HEADING);
    a->setup_mic_btn = setup_row(p, "MIC ON", on_listen, a, NULL,
                                 "Wave listens while it is open. Leaving Wave closes the "
                                 "microphone. Audio is never stored.");
    lv_obj_set_style_pad_bottom(lv_obj_get_parent(a->setup_mic_btn), 10, 0);

    pocketui_label(p, "HISTORY", POS_STYLE_SECTION_HEADING);
    a->clear_btn = setup_row(p, "CLEAR", on_clear, a, &a->history_note, "");
    set_primary(a->clear_btn, 0);
}

static void build(struct wave_app *a, lv_obj_t *root)
{
    int i;

    a->frame = box(root, LV_FLEX_FLOW_COLUMN, WAVE_GAP);
    /* Exactly the body's content box, whatever is in it, so the shape is
     * always chosen from the room the shell gives. */
    lv_obj_set_size(a->frame, LV_PCT(100), LV_PCT(100));

    build_nav(a);
    a->pages = box(a->frame, LV_FLEX_FLOW_COLUMN, 0);
    for (i = 0; i < TAB_COUNT; i++) {
        a->page[i] = box(a->pages, LV_FLEX_FLOW_COLUMN, WAVE_GAP);
        lv_obj_set_size(a->page[i], LV_PCT(100), LV_PCT(100));
    }
    build_wave(a);
    build_spectrum(a);
    build_setup(a);
}

/* ---- the app ----------------------------------------------------------- */

static void *wave_create(lv_obj_t *root)
{
    struct wave_app *a = calloc(1, sizeof(*a));
    struct pocketos_orientation o;

    if (!a) {
        return NULL;
    }
    pocketos_shell_orientation(&o);
    a->landscape = o.landscape;
    wave_ctl_open(&a->ctl, pocketos_shell_volume_effective);
    /* The hint is only ever written on a change of the app's own, so opening
     * Wave does not wipe whatever the header was showing. */
    wave_view_refresh(&a->ctl.view, "", now_ms());
    a->hint_shown = a->ctl.view.status_hint;
    build(a, root);
    /* Only now: building lays objects out as it goes, and the layout step
     * shapes objects that must all exist. */
    lv_obj_add_event_cb(a->frame, on_frame_size, LV_EVENT_SIZE_CHANGED, a);
    lv_obj_update_layout(a->frame);
    wave_layout_choose(&a->layout, 0, 0, a->landscape, pocketos_shell_keyboard_visible());
    shape(a);
    layout(a);
    a->timer = lv_timer_create(on_poll, WAVE_POLL_MS, a);
    /* Wave listens while it is open: the microphone starts with the screen
     * that says so, and each bounded listen is followed by the next. */
    a->ctl.view.listen_auto = 1;
    wave_ctl_listen(&a->ctl, now_ms(), wall_s());
    repaint(a);
    return a;
}

static void wave_destroy(void *priv)
{
    struct wave_app *a = priv;

    if (!a) {
        return;
    }
    /* The frame and the waterfall outlive this by a moment, until the shell
     * deletes the app's objects; nothing may call back into a freed app, or
     * draw from freed pixels, in between. */
    lv_obj_remove_event_cb_with_user_data(a->frame, on_frame_size, a);
    lv_obj_remove_event_cb_with_user_data(a->fall, on_fall_size, a);
    lv_obj_remove_event_cb_with_user_data(a->strip, strip_draw, a);
    lv_obj_remove_event_cb_with_user_data(a->bars, bars_draw, a);
    lv_obj_remove_event_cb_with_user_data(a->scope, scope_draw, a);
    if (a->fall_px) {
        lv_image_cache_drop(&a->fall_dsc);
        lv_obj_delete(a->fall_image);
        free(a->fall_px);
    }
    /* The timer is ours; the helper is ours. Leaving the app ends whatever
     * it was doing: the microphone does not outlive the screen that says it
     * is on. */
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    wave_ctl_close(&a->ctl, wall_s());
    pocketos_shell_keyboard_hide();
    free(a);
}

LV_IMAGE_DECLARE(pos_app_icon_wave);

const struct pocketos_app app_wave = {
    .id = "wave",
    .name = "Wave",
    /* The launcher draws the Doors icon (DS section 20). The glyph stays as
     * the app's text icon: LVGL's symbol font has no microphone or waveform,
     * and the volume glyph is the nearest thing to "sound goes out". */
    .icon = LV_SYMBOL_VOLUME_MAX,
    .icon_mask = &pos_app_icon_wave,
    .create = wave_create,
    .tick = NULL,
    .destroy = wave_destroy,
    /* Fullscreen (DS §30.4 stage 2): no status bar in either orientation,
     * the body from the header down. Whatever this app writes to the hint
     * the shell shows in its header instead. */
    .chrome = POCKETOS_CHROME_NONE,
};
