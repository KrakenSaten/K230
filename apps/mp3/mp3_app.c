/*
 * RetroAmp: local music, played from the device's own storage - the Doors
 * edition of the RetroAmp players for Windows and Android, and recognisably
 * one of them (docs/apps/RETROAMP.md).
 *
 * One screen, drawn as a piece of hi-fi: the display (a record turning, the
 * seven-segment clock, what the file is, the title passing by), the
 * visualiser, the seek bar, the transport, the volume and the four toggles
 * (SHUF, REP, VIS, SKIN), and the playlist - one folder: the places first,
 * then folders and audio files. Stacked in portrait; in landscape three
 * columns, deck, visualiser and playlist. A tap on the visualiser gives it
 * the whole screen, with a bar to change it and to leave.
 *
 * This file is the screen's objects, its layout and its events; what is
 * drawn is mp3_draw.c, what it says is mp3_view.c, what happens is
 * mp3_ctl.c, a track is mp3_player.c over one pos-mp3 helper process
 * (mp3_session.c), and a folder is read on a thread (mp3_library.c).
 *
 * Two LVGL timers, both making only non-blocking calls: the poll (50 ms)
 * takes what the helper said and repaints what changed; the animation
 * (40 ms, slower by itself when the unit cannot keep up) moves the
 * visualiser, the record and the title, and does nothing at all while
 * nothing moves. The visualiser draws the helper's frames of the decoded
 * music (mp3_viz.h): it cannot touch the audio, which is another process.
 * The one wait on the LVGL thread is destroy() giving a playing helper
 * MP3_DESTROY_GRACE_MS to close the device.
 *
 * Leaving the app stops the music: nothing plays without its screen (the
 * audio ownership rule of ADR-010, which pos-mp3 follows). No text is typed
 * anywhere in the app, so the touch keyboard never comes up.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "mp3_app.h"
#include "mp3_ctl.h"
#include "mp3_draw.h"
#include "mp3_view.h"
#include "mp3_viz.h"

#include "app.h"
#include "pocketui.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MP3_POLL_MS 50
#define ANIM_MS 40
#define ANIM_MS_MAX 120
/* Three columns from this body width up (a landscape body is 1192 wide). */
#define MP3_WIDE_MIN_W 900
#define ROW_H 64
#define BAR_H 72
/* A held PREV or NEXT winds this far for every repeat. */
#define WIND_MS 5000
/* The fullscreen visualiser moves on by itself this often. */
#define AUTO_MS 20000
#define MARQUEE_HOLD_MS 1500
#define MARQUEE_PX_PER_S 48.0f
#define VINYL_DEG_PER_S 200.0f

enum part {
    P_STRIP,
    P_LCD,
    P_CLOCK,
    P_MARQUEE,
    P_VIS,
    P_SEEK,
    P_PREV,
    P_PLAY,
    P_STOP,
    P_NEXT,
    P_VOLUME,
    P_SHUFFLE,
    P_REPEAT,
    P_VISMODE,
    P_SKIN,
    P_LIST,
    P_UP,
    P_ROWS,
    P_NOTE,
    P_FS_VIS,
    P_FS_PREV,
    P_FS_NAME,
    P_FS_NEXT,
    P_FS_AUTO,
    P_FS_PLAY,
    P_FS_CLOSE,
    P_COUNT
};

static const char *const part_names[P_COUNT] = {
    "strip",  "lcd",     "clock",   "marquee", "vis",  "seek", "prev", "play",   "stop",
    "next",   "volume",  "shuffle", "repeat",  "vismode", "skin", "list", "up",  "rows",
    "note",   "fs_vis",  "fs_prev", "fs_name", "fs_next", "fs_auto", "fs_play", "fs_close",
};

struct mp3_app {
    struct mp3_ctl ctl;
    struct mp3_view view;
    lv_timer_t *timer;
    lv_timer_t *anim;
    struct pocketui_layout_guard guard;
    int wide;
    int fullscreen;

    lv_obj_t *frame;
    lv_obj_t *p[P_COUNT];
    lv_obj_t *row[MP3_LIST_MAX];
    int rows;                        /* rows built so far */

    enum pos_amp_skin skin;
    enum amp_vis_mode vis;

    int seeking;                     /* a finger is on the seek bar */
    int seek_permille;
    int voluming;                    /* ... or on the volume */

    /* What moves. */
    struct mp3_viz viz;
    struct amp_field_view field;
    uint32_t anim_last;
    int anim_period;
    int settle;                      /* frames the picture still fades after the music */
    float vinyl_deg;
    int vinyl_drawn;
    float marquee_px;
    int marquee_drawn;
    int32_t marquee_loop;            /* the scrolling text's length; 0 when it fits */
    uint32_t marquee_since;          /* when this text came up */
    uint32_t auto_ms;

    /* What was painted, so only what changed is painted again. */
    char sig_lcd[224];
    char sig_marquee[sizeof(((struct mp3_view *)0)->marquee) + 8];
    char sig_head[MP3_PATH_MAX + 48];
    int sig[P_COUNT];
    unsigned painted_changes;
    const struct mp3_list *painted_list;
    int painted_once;
    int painted_q;
    const char *hint_shown;
};

static int64_t now_ms(void)
{
    return (int64_t)lv_tick_get();
}

/* ---- small things ---------------------------------------------------------- */

static lv_obj_t *part(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void set_enabled(lv_obj_t *obj, int on)
{
    if (on == (int)lv_obj_has_state(obj, LV_STATE_DISABLED)) {
        if (on) {
            lv_obj_remove_state(obj, LV_STATE_DISABLED);
        } else {
            lv_obj_add_state(obj, LV_STATE_DISABLED);
        }
        lv_obj_invalidate(obj);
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

static void place(lv_obj_t *o, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
}

/* Paint part again when what it shows (as one number) has changed. */
static void mark(struct mp3_app *a, enum part which, int value)
{
    if (a->sig[which] != value) {
        a->sig[which] = value;
        lv_obj_invalidate(a->p[which]);
    }
}

static lv_obj_t *vis_obj(struct mp3_app *a)
{
    return a->p[a->fullscreen ? P_FS_VIS : P_VIS];
}

/* Where the picture is drawn in the visualiser's object: the glass of the
 * panel, or all of it when it has the screen. */
static void vis_area(struct mp3_app *a, lv_area_t *out)
{
    lv_obj_get_coords(vis_obj(a), out);
    if (!a->fullscreen) {
        out->x1 += 5;
        out->y1 += 5;
        out->x2 -= 5;
        out->y2 -= 5;
    }
}

static void lcd_layout(struct mp3_app *a, struct amp_lcd_layout *l)
{
    lv_area_t c;

    lv_obj_get_coords(a->p[P_LCD], &c);
    amp_lcd_layout(&c, l);
}

/* ---- drawing --------------------------------------------------------------- */

static void on_draw(lv_event_t *e)
{
    struct mp3_app *a = lv_event_get_user_data(e);
    lv_obj_t *o = lv_event_get_current_target(e);
    const struct mp3_view *v = &a->view;
    struct amp_gfx g;
    lv_area_t c;
    bool pressed = lv_obj_has_state(o, LV_STATE_PRESSED);
    bool enabled = !lv_obj_has_state(o, LV_STATE_DISABLED);
    int i;

    g.layer = lv_event_get_layer(e);
    g.skin = a->skin;
    lv_obj_get_coords(o, &c);
    if (o == a->frame) {
        if (!a->fullscreen) {
            amp_draw_chassis(&g, &c);
        }
    } else if (o == a->p[P_STRIP]) {
        amp_draw_title_strip(&g, &c, v->show == MP3_SHOW_PLAYING);
    } else if (o == a->p[P_LCD]) {
        struct amp_lcd_state s;

        s.view = v;
        s.blink_off = v->show == MP3_SHOW_PAUSED && (lv_tick_get() / 500) % 2 == 0;
        s.vinyl_deg = (int32_t)a->vinyl_deg;
        amp_draw_lcd(&g, &c, &s);
    } else if (o == a->p[P_MARQUEE]) {
        a->marquee_loop = amp_draw_marquee(&g, &c, v, (int32_t)a->marquee_px);
    } else if (o == a->p[P_VIS]) {
        lv_area_t glass;

        amp_draw_panel(&g, &c, false, &glass);
        amp_draw_vis(&g, &glass, a->vis, &a->viz, &a->field, lv_tick_get(), true);
    } else if (o == a->p[P_FS_VIS]) {
        amp_draw_vis(&g, &c, a->vis, &a->viz, &a->field, lv_tick_get(), false);
    } else if (o == a->p[P_SEEK]) {
        amp_draw_slider(&g, &c, a->seeking ? a->seek_permille : v->progress, POS_AMP_ACCENT, v->seek_enabled,
                        a->seeking != 0);
    } else if (o == a->p[P_PREV] || o == a->p[P_FS_PREV]) {
        amp_draw_icon_button(&g, &c, o == a->p[P_PREV] ? AMP_ICON_PREV : AMP_ICON_LEFT, pressed, enabled,
                             POS_AMP_TEXT, false);
    } else if (o == a->p[P_NEXT] || o == a->p[P_FS_NEXT]) {
        amp_draw_icon_button(&g, &c, o == a->p[P_NEXT] ? AMP_ICON_NEXT : AMP_ICON_RIGHT, pressed, enabled,
                             POS_AMP_TEXT, false);
    } else if (o == a->p[P_PLAY] || o == a->p[P_FS_PLAY]) {
        /* Green while it plays, amber while it waits, plain when stopped. */
        amp_draw_icon_button(&g, &c, v->pause_shown ? AMP_ICON_PAUSE : AMP_ICON_PLAY, pressed, enabled,
                             v->show == MP3_SHOW_PAUSED ? POS_AMP_ACCENT : v->pause_shown ? POS_AMP_LCD : POS_AMP_TEXT,
                             v->pause_shown || v->show == MP3_SHOW_PAUSED);
    } else if (o == a->p[P_STOP]) {
        amp_draw_icon_button(&g, &c, AMP_ICON_STOP, pressed, enabled, POS_AMP_TEXT, false);
    } else if (o == a->p[P_FS_CLOSE]) {
        amp_draw_icon_button(&g, &c, AMP_ICON_CLOSE, pressed, true, POS_AMP_TEXT, false);
    } else if (o == a->p[P_VOLUME]) {
        amp_draw_volume(&g, &c, v->volume_level, v->volume_enabled, a->voluming != 0);
    } else if (o == a->p[P_SHUFFLE]) {
        amp_draw_toggle(&g, &c, "SHUF", v->shuffle ? 1 : 0, NULL, pressed);
    } else if (o == a->p[P_REPEAT]) {
        amp_draw_toggle(&g, &c, v->repeat == MP3_REPEAT_ONE ? "REP 1" : "REP", v->repeat != MP3_REPEAT_OFF, NULL,
                        pressed);
    } else if (o == a->p[P_VISMODE]) {
        amp_draw_toggle(&g, &c, "VIS", -1, amp_vis_name(a->vis), pressed);
    } else if (o == a->p[P_SKIN]) {
        amp_draw_toggle(&g, &c, "SKIN", -1, pos_amp_skin_name(a->skin), pressed);
    } else if (o == a->p[P_FS_AUTO]) {
        amp_draw_toggle(&g, &c, "AUTO", a->ctl.prefs.vis_auto ? 1 : 0, NULL, pressed);
    } else if (o == a->p[P_FS_NAME]) {
        amp_draw_name_field(&g, &c, amp_vis_name(a->vis));
    } else if (o == a->p[P_LIST]) {
        amp_draw_panel(&g, &c, false, NULL);
    } else if (o == a->p[P_UP]) {
        amp_draw_list_head(&g, &c, v, pressed);
    } else if (o == a->p[P_NOTE]) {
        amp_draw_note(&g, &c, v->note);
    } else {
        for (i = 0; i < a->rows; i++) {
            if (o == a->row[i]) {
                struct mp3_view_row row;

                mp3_view_row(&a->ctl, i, &row);
                amp_draw_row(&g, &c, &row, i, pressed);
                break;
            }
        }
    }
}

/* A press shows at once: these objects have no styles to change, so LVGL
 * would not redraw them by itself. */
static void on_press_paint(lv_event_t *e)
{
    lv_obj_invalidate(lv_event_get_current_target(e));
}

static lv_obj_t *drawn(struct mp3_app *a, lv_obj_t *parent)
{
    lv_obj_t *o = part(parent);

    lv_obj_add_event_cb(o, on_draw, LV_EVENT_DRAW_MAIN, a);
    return o;
}

static lv_obj_t *control(struct mp3_app *a, lv_obj_t *parent, lv_event_cb_t cb, lv_event_code_t code)
{
    lv_obj_t *o = drawn(a, parent);

    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, on_press_paint, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(o, on_press_paint, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(o, on_press_paint, LV_EVENT_PRESS_LOST, a);
    if (cb) {
        lv_obj_add_event_cb(o, cb, code, a);
    }
    return o;
}

/* ---- the list -------------------------------------------------------------- */

static void on_row(lv_event_t *e);

static void add_row(struct mp3_app *a)
{
    lv_obj_t *row = control(a, a->p[P_ROWS], on_row, LV_EVENT_CLICKED);

    lv_obj_set_size(row, LV_PCT(100), ROW_H);
    a->row[a->rows++] = row;
}

static void paint_list(struct mp3_app *a)
{
    const struct mp3_list *l = a->ctl.list;
    int n = l ? l->n : 0;
    int i;

    set_hidden(a->p[P_NOTE], !a->view.note[0]);
    if (a->painted_once && a->painted_changes == a->ctl.changes) {
        return;
    }
    while (a->rows < n) {
        add_row(a);
    }
    for (i = 0; i < a->rows; i++) {
        set_hidden(a->row[i], i >= n);
    }
    lv_obj_invalidate(a->p[P_ROWS]);
    lv_obj_invalidate(a->p[P_NOTE]);
    if (l != a->painted_list) {
        /* A new folder starts at its top. */
        lv_obj_scroll_to_y(a->p[P_ROWS], 0, LV_ANIM_OFF);
        a->painted_list = l;
        a->painted_q = -2;
    }
    if (a->painted_q != a->ctl.q_index) {
        /* The track that plays is kept in sight. */
        a->painted_q = a->ctl.q_index;
        for (i = 0; i < n; i++) {
            if (mp3_ctl_row_is_current(&a->ctl, i)) {
                lv_obj_update_layout(a->p[P_ROWS]);
                lv_obj_scroll_to_view(a->row[i], LV_ANIM_OFF);
                break;
            }
        }
    }
    a->painted_once = 1;
    a->painted_changes = a->ctl.changes;
}

/* ---- painting -------------------------------------------------------------- */

static void repaint(struct mp3_app *a)
{
    struct mp3_view *v = &a->view;
    char sig[sizeof(a->sig_lcd)];
    char head[sizeof(a->sig_head)];
    char mq[sizeof(a->sig_marquee)];
    int blink;

    mp3_view_refresh(&a->ctl, v);
    if (a->seeking && !v->seek_enabled) {
        a->seeking = 0;
    }
    blink = v->show == MP3_SHOW_PAUSED && (lv_tick_get() / 500) % 2 == 0;
    snprintf(sig, sizeof(sig), "%d|%s|%d|%s|%s|%s|%s|%s|%d|%d|%d|%d", (int)v->show, v->clock, (int)v->clock_lit,
             v->track, v->volume, v->codec, v->rate, v->channels, (int)v->format_lit, (int)v->shuffle, (int)v->repeat,
             blink);
    if (strcmp(sig, a->sig_lcd) != 0) {
        snprintf(a->sig_lcd, sizeof(a->sig_lcd), "%s", sig);
        lv_obj_invalidate(a->p[P_LCD]);
    }
    snprintf(mq, sizeof(mq), "%d%d|%s", (int)v->marquee_notice, (int)v->marquee_tone, v->marquee);
    if (strcmp(mq, a->sig_marquee) != 0) {
        snprintf(a->sig_marquee, sizeof(a->sig_marquee), "%s", mq);
        /* A new line starts at its beginning and waits a moment. */
        a->marquee_px = 0.0f;
        a->marquee_drawn = 0;
        a->marquee_since = lv_tick_get();
        lv_obj_invalidate(a->p[P_MARQUEE]);
    }
    snprintf(head, sizeof(head), "%d|%s|%s", (int)v->up_enabled, v->count, v->caption);
    if (strcmp(head, a->sig_head) != 0) {
        snprintf(a->sig_head, sizeof(a->sig_head), "%s", head);
        lv_obj_invalidate(a->p[P_UP]);
    }
    mark(a, P_STRIP, v->show == MP3_SHOW_PLAYING);
    mark(a, P_SEEK, (a->seeking ? a->seek_permille : v->progress) + (v->seek_enabled ? 2000 : 0) +
                        (a->seeking ? 4000 : 0));
    mark(a, P_PLAY, (int)v->pause_shown + 2 * (int)v->show);
    mark(a, P_FS_PLAY, (int)v->pause_shown + 2 * (int)v->show);
    mark(a, P_VOLUME, v->volume_level + (v->volume_enabled ? 1000 : 0) + (a->voluming ? 2000 : 0));
    mark(a, P_SHUFFLE, (int)v->shuffle);
    mark(a, P_REPEAT, (int)v->repeat);
    mark(a, P_VISMODE, (int)a->vis);
    mark(a, P_FS_NAME, (int)a->vis);
    mark(a, P_FS_AUTO, a->ctl.prefs.vis_auto);
    mark(a, P_SKIN, (int)a->skin);
    set_enabled(a->p[P_PLAY], v->play_enabled);
    set_enabled(a->p[P_FS_PLAY], v->play_enabled);
    set_enabled(a->p[P_PREV], v->prev_enabled);
    set_enabled(a->p[P_NEXT], v->next_enabled);
    set_enabled(a->p[P_STOP], v->stop_enabled);

    paint_list(a);

    if (a->hint_shown != v->hint) {
        pocketos_shell_set_status_hint(v->hint ? v->hint : "");
        a->hint_shown = v->hint;
    }
}

/* ---- layout ---------------------------------------------------------------- */

/* The transport and the row under it, x..x+w from y. Returns the y below. */
static int32_t place_controls(struct mp3_app *a, int32_t x, int32_t y, int32_t w)
{
    int32_t gap = 4;
    /* PLAY is the wide one: 1 : 1.35 : 1 : 1. */
    int32_t unit = (w - 3 * gap) * 100 / 435;
    int32_t play_w = w - 3 * gap - 3 * unit;
    int32_t tog_w = w >= 500 ? 78 : 76;
    int32_t vol_w = w - 4 * (tog_w + gap);
    int32_t tx;

    place(a->p[P_PREV], x, y, unit, 76);
    place(a->p[P_PLAY], x + unit + gap, y, play_w, 76);
    place(a->p[P_STOP], x + unit + play_w + 2 * gap, y, unit, 76);
    place(a->p[P_NEXT], x + 2 * unit + play_w + 3 * gap, y, unit, 76);
    y += 76 + 2;
    place(a->p[P_VOLUME], x, y, vol_w, 66);
    tx = x + vol_w + gap;
    place(a->p[P_SHUFFLE], tx, y, tog_w, 66);
    place(a->p[P_REPEAT], tx + tog_w + gap, y, tog_w, 66);
    place(a->p[P_VISMODE], tx + 2 * (tog_w + gap), y, tog_w, 66);
    place(a->p[P_SKIN], tx + 3 * (tog_w + gap), y, tog_w, 66);
    return y + 66;
}

static void place_lcd(struct mp3_app *a, int32_t x, int32_t y, int32_t w, int32_t h)
{
    struct amp_lcd_layout l;
    lv_area_t c;

    place(a->p[P_LCD], x, y, w, h);
    c.x1 = 0;
    c.y1 = 0;
    c.x2 = w - 1;
    c.y2 = h - 1;
    amp_lcd_layout(&c, &l);
    place(a->p[P_CLOCK], l.clock.x1, l.clock.y1, lv_area_get_width(&l.clock), lv_area_get_height(&l.clock));
    place(a->p[P_MARQUEE], l.marquee.x1, l.marquee.y1, lv_area_get_width(&l.marquee), lv_area_get_height(&l.marquee));
}

static void place_list(struct mp3_app *a, int32_t x, int32_t y, int32_t w, int32_t h)
{
    place(a->p[P_LIST], x, y, w, h);
    place(a->p[P_UP], 5, 5, w - 10, AMP_LIST_HEAD_H);
    place(a->p[P_ROWS], 5, 5 + AMP_LIST_HEAD_H, w - 10, h - 10 - AMP_LIST_HEAD_H);
}

static void arrange(struct mp3_app *a, int32_t w, int32_t h, const struct pos_insets *in)
{
    static const enum part deck[] = { P_STRIP, P_LCD, P_VIS,     P_SEEK,    P_PREV, P_PLAY, P_STOP,
                                      P_NEXT,  P_VOLUME, P_SHUFFLE, P_REPEAT, P_VISMODE, P_SKIN, P_LIST };
    static const enum part full[] = { P_FS_VIS, P_FS_PREV, P_FS_NAME, P_FS_NEXT, P_FS_AUTO, P_FS_PLAY, P_FS_CLOSE };
    int32_t m = 10;
    size_t i;

    for (i = 0; i < sizeof(deck) / sizeof(deck[0]); i++) {
        set_hidden(a->p[deck[i]], a->fullscreen);
    }
    for (i = 0; i < sizeof(full) / sizeof(full[0]); i++) {
        set_hidden(a->p[full[i]], !a->fullscreen);
    }
    if (a->fullscreen) {
        /* The picture, and a bar under it: other pictures, AUTO, pause, out. */
        int32_t y = h - BAR_H;
        int32_t x = 0;
        int32_t name_w = w - 4 * 76 - 96;

        /* The picture runs to the glass's edge, corners and all; only
         * the bar keeps to the safe area. */
        place(a->p[P_FS_VIS], -in->left, -in->top, w + in->left + in->right, y - 2 + in->top);
        place(a->p[P_FS_PREV], x, y, 76, BAR_H);
        x += 76;
        place(a->p[P_FS_NAME], x, y, name_w, BAR_H);
        x += name_w;
        place(a->p[P_FS_NEXT], x, y, 76, BAR_H);
        x += 76;
        place(a->p[P_FS_AUTO], x, y, 96, BAR_H);
        x += 96;
        place(a->p[P_FS_PLAY], x, y, 76, BAR_H);
        x += 76;
        place(a->p[P_FS_CLOSE], x, y, 76, BAR_H);
    } else if (a->wide) {
        /* Deck, visualiser, playlist. */
        int32_t deck_w = 480;
        int32_t vis_w = 290;
        int32_t list_w = w - 2 * m - deck_w - vis_w - 16;
        int32_t lcd_h = h - 6 - 22 - 4 - 64 - 76 - 2 - 66 - 8;
        int32_t y = 6;

        /* Immersive (DS §68.4): the shell's back corner lies over the
         * frame's top-left. The name strip starts beside it and the display
         * under it; the deck has the height to spare. */
        int32_t strip_x = m;
        const struct pocketui_nav *nav = pocketui_nav();

        if (nav->corner_w > 0) {
            strip_x = LV_MAX(m, nav->corner_w - in->left + 8);
        }
        place(a->p[P_STRIP], strip_x, y, deck_w - (strip_x - m), 22);
        y += 22 + 4;
        if (nav->corner_h > 0) {
            int32_t under = nav->corner_h - in->top + 4;
            int32_t room = h - 8 - 66 - 2 - 76 - 64 - 4;

            y = LV_MAX(y, under);
            lcd_h = LV_MIN(lcd_h, room - y);
        }
        place_lcd(a, m, y, deck_w, lcd_h > 200 ? 200 : lcd_h);
        y = h - 8 - 66 - 2 - 76 - 64;
        place(a->p[P_SEEK], m, y, deck_w, 64);
        place_controls(a, m, y + 64, deck_w);
        place(a->p[P_VIS], m + deck_w + 8, 8, vis_w, h - 16);
        place_list(a, m + deck_w + 8 + vis_w + 8, 8, list_w, h - 16);
    } else {
        int32_t cw = w - 2 * m;
        int32_t fixed = 6 + 24 + 4 + 164 + 6 + 64 + 76 + 2 + 66 + 6 + 8;
        int32_t rest = h - fixed;
        /* The list: its head and whole rows, a little over half of what is
         * left; the visualiser has the rest. */
        int32_t n = (rest * 64 / 100 - 10 - AMP_LIST_HEAD_H) / ROW_H;
        int32_t list_h;
        int32_t vis_h;
        int32_t y = 6;

        n = n < 2 ? 2 : n > 6 ? 6 : n;
        list_h = 10 + AMP_LIST_HEAD_H + n * ROW_H;
        vis_h = rest - list_h - 6;
        place(a->p[P_STRIP], m, y, cw, 24);
        y += 24 + 4;
        place_lcd(a, m, y, cw, 164);
        y += 164 + 6;
        place(a->p[P_VIS], m, y, cw, vis_h);
        y += vis_h;
        place(a->p[P_SEEK], m, y, cw, 64);
        y += 64;
        y = place_controls(a, m, y, cw);
        place_list(a, m, y + 6, cw, list_h);
    }
    lv_obj_invalidate(a->frame);
}

static void layout(struct mp3_app *a)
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
    /* The room decides the shape, never the orientation itself. */
    a->wide = w > h && w >= MP3_WIDE_MIN_W;
    arrange(a, w, h, &in);
}

static void on_frame_size(lv_event_t *e)
{
    layout(lv_event_get_user_data(e));
}

static void set_fullscreen(struct mp3_app *a, int on)
{
    if (a->fullscreen == on) {
        return;
    }
    a->fullscreen = on;
    a->auto_ms = 0;
    /* The shell gives (or takes back) the header and the body's padding;
     * the frame is laid out again in what results. */
    pocketos_shell_set_fullscreen(on != 0);
    pocketui_layout_guard_reset(&a->guard);
    lv_obj_update_layout(a->frame);
    layout(a);
    lv_obj_update_layout(a->frame);
}

/* ---- what moves ------------------------------------------------------------ */

/* remember: the owner chose it. A picture AUTO moved on to is not written
 * down - that would be a file every twenty seconds. */
static void set_vis(struct mp3_app *a, int mode, int remember)
{
    a->vis = (enum amp_vis_mode)((mode % AMP_VIS_COUNT + AMP_VIS_COUNT) % AMP_VIS_COUNT);
    a->auto_ms = 0;
    a->settle = 0;
    if (remember) {
        mp3_ctl_set_vis(&a->ctl, amp_vis_id(a->vis), a->ctl.prefs.vis_auto);
    }
    lv_obj_invalidate(vis_obj(a));
}

static void on_anim(lv_timer_t *t)
{
    struct mp3_app *a = lv_timer_get_user_data(t);
    uint32_t now = lv_tick_get();
    uint32_t gone = now - a->anim_last;
    float dt = (float)gone / 1000.0f;
    const struct mp3_vis_data *frame;
    unsigned seq = 0;
    int playing = a->view.show == MP3_SHOW_PLAYING;
    int still = pocketos_shell_reduced_motion();
    int was_silent = a->viz.silent;

    a->anim_last = now;
    /* A unit that cannot draw this often is asked less often, down to a
     * third of the pace: the screen stays answerable. */
    if ((int)gone > a->anim_period * 8 / 5 && a->anim_period < ANIM_MS_MAX) {
        a->anim_period += 10;
        lv_timer_set_period(t, (uint32_t)a->anim_period);
    } else if ((int)gone < a->anim_period * 23 / 20 && a->anim_period > ANIM_MS) {
        a->anim_period -= 2;
        lv_timer_set_period(t, (uint32_t)a->anim_period);
    }

    frame = mp3_ctl_vis(&a->ctl, &seq);
    mp3_viz_update(&a->viz, frame, seq, dt);
    if (!a->viz.silent) {
        a->settle = 90;
    }
    if (!a->viz.silent || !was_silent || a->settle > 0) {
        lv_area_t va;

        if (a->settle > 0) {
            a->settle--;
        }
        vis_area(a, &va);
        amp_field_step(&a->field, &va, a->vis, a->skin, &a->viz, dt, a->fullscreen ? 3 : 2);
        if (a->vis >= AMP_VIS_NEBULA || !a->viz.silent || !was_silent) {
            lv_obj_invalidate(vis_obj(a));
        }
    }
    if (playing && !still && !a->fullscreen) {
        /* The record turns. */
        a->vinyl_deg += dt * VINYL_DEG_PER_S;
        if (a->vinyl_deg >= 360.0f) {
            a->vinyl_deg -= 360.0f;
        }
        if (abs((int)a->vinyl_deg - a->vinyl_drawn) >= 12) {
            struct amp_lcd_layout l;

            a->vinyl_drawn = (int)a->vinyl_deg;
            lcd_layout(a, &l);
            lv_obj_invalidate_area(a->p[P_LCD], &l.vinyl);
        }
    }
    /* A line too long for its window passes by, once it has been read. */
    if (!still && !a->fullscreen && a->marquee_loop > 0 && now - a->marquee_since > MARQUEE_HOLD_MS) {
        a->marquee_px += dt * MARQUEE_PX_PER_S;
        if (a->marquee_px >= (float)a->marquee_loop) {
            a->marquee_px -= (float)a->marquee_loop;
        }
        if ((int)a->marquee_px != a->marquee_drawn) {
            a->marquee_drawn = (int)a->marquee_px;
            lv_obj_invalidate(a->p[P_MARQUEE]);
        }
    }
    if (a->fullscreen && playing && !still && a->ctl.prefs.vis_auto) {
        a->auto_ms += gone;
        if (a->auto_ms >= AUTO_MS) {
            set_vis(a, (int)a->vis + 1, 0);
        }
    }
}

/* ---- events ---------------------------------------------------------------- */

static void on_poll(lv_timer_t *t)
{
    struct mp3_app *a = lv_timer_get_user_data(t);
    /* Busy before the poll: the poll that delivers the exit must paint. */
    int busy = mp3_player_running(&a->ctl.player) || a->ctl.loading;
    int changed = mp3_ctl_poll(&a->ctl, now_ms());

    if (busy || changed) {
        repaint(a);
    }
}

static void on_play(lv_event_t *e)
{
    struct mp3_app *a = lv_event_get_user_data(e);

    mp3_ctl_play_pause(&a->ctl, now_ms());
    repaint(a);
}

static void on_stop(lv_event_t *e)
{
    struct mp3_app *a = lv_event_get_user_data(e);

    mp3_ctl_stop(&a->ctl, now_ms());
    repaint(a);
}

/* PREV and NEXT: a tap steps, holding winds. */
static void on_step(lv_event_t *e)
{
    struct mp3_app *a = lv_event_get_user_data(e);
    int dir = lv_event_get_current_target(e) == a->p[P_NEXT] ? 1 : -1;

    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED_REPEAT) {
        mp3_ctl_seek_relative(&a->ctl, dir * WIND_MS);
    } else if (dir > 0) {
        mp3_ctl_next(&a->ctl, now_ms());
    } else {
        mp3_ctl_prev(&a->ctl, now_ms());
    }
    repaint(a);
}

static void on_toggle(lv_event_t *e)
{
    struct mp3_app *a = lv_event_get_user_data(e);
    lv_obj_t *o = lv_event_get_current_target(e);

    if (o == a->p[P_SHUFFLE]) {
        mp3_ctl_toggle_shuffle(&a->ctl, now_ms());
    } else if (o == a->p[P_REPEAT]) {
        mp3_ctl_cycle_repeat(&a->ctl);
    } else if (o == a->p[P_CLOCK]) {
        mp3_ctl_toggle_remaining(&a->ctl);
    } else if (o == a->p[P_VISMODE] || o == a->p[P_FS_NEXT]) {
        set_vis(a, (int)a->vis + 1, 1);
    } else if (o == a->p[P_FS_PREV]) {
        set_vis(a, (int)a->vis - 1, 1);
    } else if (o == a->p[P_FS_AUTO]) {
        mp3_ctl_set_vis(&a->ctl, amp_vis_id(a->vis), !a->ctl.prefs.vis_auto);
        a->auto_ms = 0;
    } else if (o == a->p[P_SKIN]) {
        a->skin = (enum pos_amp_skin)((a->skin + 1) % POS_AMP_SKIN_COUNT);
        mp3_ctl_set_skin(&a->ctl, pos_amp_skin_id(a->skin));
        lv_obj_invalidate(a->frame);
    } else if (o == a->p[P_VIS]) {
        set_fullscreen(a, 1);
    } else if (o == a->p[P_FS_VIS] || o == a->p[P_FS_CLOSE]) {
        set_fullscreen(a, 0);
    }
    repaint(a);
}

static void on_up(lv_event_t *e)
{
    struct mp3_app *a = lv_event_get_user_data(e);

    mp3_ctl_up(&a->ctl);
    repaint(a);
}

static void on_row(lv_event_t *e)
{
    struct mp3_app *a = lv_event_get_user_data(e);
    lv_obj_t *row = lv_event_get_current_target(e);
    int i;

    for (i = 0; i < a->rows; i++) {
        if (row == a->row[i]) {
            mp3_ctl_open_entry(&a->ctl, i, now_ms());
            break;
        }
    }
    repaint(a);
}

/* Where on a slider the finger is, 0..1000; -1 without a finger. */
static int finger_permille(int32_t x0, int32_t x1)
{
    lv_indev_t *indev = lv_indev_active();
    lv_point_t p;
    int v;

    if (!indev || x1 <= x0) {
        return -1;
    }
    lv_indev_get_point(indev, &p);
    v = (int)((int64_t)(p.x - x0) * 1000 / (x1 - x0));
    return v < 0 ? 0 : v > 1000 ? 1000 : v;
}

/* The seek bar: a finger on it previews the place, lifting it seeks there.
 * The bar's own area was laid out before the touch; nothing is measured
 * that a layout pass could still move. */
static void on_seek(lv_event_t *e)
{
    struct mp3_app *a = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESS_LOST) {
        a->seeking = 0;
        repaint(a);
        return;
    }
    if (!a->view.seek_enabled) {
        return;
    }
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        lv_area_t c;
        int32_t x0;
        int32_t x1;
        int v;

        lv_obj_get_coords(a->p[P_SEEK], &c);
        amp_slider_span(&c, &x0, &x1);
        v = finger_permille(x0, x1);
        if (v < 0) {
            return;
        }
        a->seek_permille = v;
        a->seeking = 1;
        repaint(a);
    } else if (code == LV_EVENT_RELEASED && a->seeking) {
        a->seeking = 0;
        mp3_ctl_seek_permille(&a->ctl, a->seek_permille);
        repaint(a);
    }
}

/* The volume: the system's, in its ten steps, heard as the finger moves. */
static void on_volume(lv_event_t *e)
{
    struct mp3_app *a = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        lv_area_t c;
        int32_t x0;
        int32_t x1;
        int v;

        lv_obj_get_coords(a->p[P_VOLUME], &c);
        amp_volume_span(&c, &x0, &x1);
        v = finger_permille(x0, x1);
        if (v < 0) {
            return;
        }
        a->voluming = 1;
        mp3_ctl_volume_set(&a->ctl, v / 10, now_ms());
    } else {
        a->voluming = 0;
    }
    repaint(a);
}

/* ---- building -------------------------------------------------------------- */

static void build(struct mp3_app *a, lv_obj_t *root)
{
    lv_obj_t *f = drawn(a, root);
    int i;

    a->frame = f;
    lv_obj_set_size(f, LV_PCT(100), LV_PCT(100));

    a->p[P_STRIP] = drawn(a, f);
    a->p[P_LCD] = drawn(a, f);
    /* The clock is its own target (elapsed or remaining); the display draws it. */
    a->p[P_CLOCK] = part(a->p[P_LCD]);
    lv_obj_add_flag(a->p[P_CLOCK], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->p[P_CLOCK], on_toggle, LV_EVENT_CLICKED, a);
    a->p[P_MARQUEE] = drawn(a, a->p[P_LCD]);
    a->p[P_VIS] = control(a, f, on_toggle, LV_EVENT_CLICKED);

    a->p[P_SEEK] = drawn(a, f);
    lv_obj_add_flag(a->p[P_SEEK], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->p[P_SEEK], on_seek, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->p[P_SEEK], on_seek, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->p[P_SEEK], on_seek, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->p[P_SEEK], on_seek, LV_EVENT_PRESS_LOST, a);

    a->p[P_PREV] = control(a, f, on_step, LV_EVENT_SHORT_CLICKED);
    lv_obj_add_event_cb(a->p[P_PREV], on_step, LV_EVENT_LONG_PRESSED_REPEAT, a);
    a->p[P_PLAY] = control(a, f, on_play, LV_EVENT_CLICKED);
    a->p[P_STOP] = control(a, f, on_stop, LV_EVENT_CLICKED);
    a->p[P_NEXT] = control(a, f, on_step, LV_EVENT_SHORT_CLICKED);
    lv_obj_add_event_cb(a->p[P_NEXT], on_step, LV_EVENT_LONG_PRESSED_REPEAT, a);

    a->p[P_VOLUME] = drawn(a, f);
    lv_obj_add_flag(a->p[P_VOLUME], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->p[P_VOLUME], on_volume, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->p[P_VOLUME], on_volume, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->p[P_VOLUME], on_volume, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->p[P_VOLUME], on_volume, LV_EVENT_PRESS_LOST, a);
    a->p[P_SHUFFLE] = control(a, f, on_toggle, LV_EVENT_CLICKED);
    a->p[P_REPEAT] = control(a, f, on_toggle, LV_EVENT_CLICKED);
    a->p[P_VISMODE] = control(a, f, on_toggle, LV_EVENT_CLICKED);
    a->p[P_SKIN] = control(a, f, on_toggle, LV_EVENT_CLICKED);

    a->p[P_LIST] = drawn(a, f);
    a->p[P_UP] = control(a, a->p[P_LIST], on_up, LV_EVENT_CLICKED);
    a->p[P_ROWS] = part(a->p[P_LIST]);
    lv_obj_set_flex_flow(a->p[P_ROWS], LV_FLEX_FLOW_COLUMN);
    /* The one part whose length is unbounded scrolls inside itself (DS 17.1). */
    lv_obj_add_flag(a->p[P_ROWS], LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(a->p[P_ROWS], LV_DIR_VER);
    lv_obj_set_scrollbar_mode(a->p[P_ROWS], LV_SCROLLBAR_MODE_OFF);
    a->p[P_NOTE] = drawn(a, a->p[P_ROWS]);
    lv_obj_set_size(a->p[P_NOTE], LV_PCT(100), 120);
    lv_obj_add_flag(a->p[P_NOTE], LV_OBJ_FLAG_HIDDEN);

    a->p[P_FS_VIS] = control(a, f, on_toggle, LV_EVENT_CLICKED);
    a->p[P_FS_PREV] = control(a, f, on_toggle, LV_EVENT_CLICKED);
    a->p[P_FS_NAME] = drawn(a, f);
    a->p[P_FS_NEXT] = control(a, f, on_toggle, LV_EVENT_CLICKED);
    a->p[P_FS_AUTO] = control(a, f, on_toggle, LV_EVENT_CLICKED);
    a->p[P_FS_PLAY] = control(a, f, on_play, LV_EVENT_CLICKED);
    a->p[P_FS_CLOSE] = control(a, f, on_toggle, LV_EVENT_CLICKED);
    for (i = 0; i < P_COUNT; i++) {
        a->sig[i] = -1;
    }
}

/* ---- the app --------------------------------------------------------------- */

static void *mp3_create(lv_obj_t *root)
{
    static const struct mp3_volume_ops vol = {
        .get = pocketos_shell_volume_get,
        .muted = pocketos_shell_volume_muted,
        .available = pocketos_shell_volume_available,
        .set = pocketos_shell_volume_set,
        .set_muted = pocketos_shell_volume_set_muted,
    };
    struct mp3_app *a = calloc(1, sizeof(*a));
    int i;

    if (!a) {
        return NULL;
    }
    mp3_ctl_open(&a->ctl, &vol, NULL);
    for (i = 0; i < POS_AMP_SKIN_COUNT; i++) {
        if (strcmp(a->ctl.prefs.skin, pos_amp_skin_id((enum pos_amp_skin)i)) == 0) {
            a->skin = (enum pos_amp_skin)i;
        }
    }
    for (i = 0; i < AMP_VIS_COUNT; i++) {
        if (strcmp(a->ctl.prefs.vis, amp_vis_id((enum amp_vis_mode)i)) == 0) {
            a->vis = (enum amp_vis_mode)i;
        }
    }
    mp3_viz_init(&a->viz);
    mp3_view_refresh(&a->ctl, &a->view);
    /* The hint is only written on a change of the app's own. */
    a->hint_shown = a->view.hint;
    a->painted_q = -2;
    build(a, root);
    lv_obj_add_event_cb(a->frame, on_frame_size, LV_EVENT_SIZE_CHANGED, a);
    lv_obj_update_layout(a->frame);
    layout(a);
    a->timer = lv_timer_create(on_poll, MP3_POLL_MS, a);
    a->anim_period = ANIM_MS;
    a->anim_last = lv_tick_get();
    a->anim = lv_timer_create(on_anim, ANIM_MS, a);
    repaint(a);
    return a;
}

/* Every callback under obj that was given the app, removed: the shell deletes
 * the objects after destroy() has freed the app, and an event on the way
 * out (a press lost, a size change, a last draw) must not reach it. */
static void detach(lv_obj_t *obj, void *app)
{
    uint32_t i;

    lv_obj_remove_event_cb_with_user_data(obj, NULL, app);
    for (i = 0; i < lv_obj_get_child_count(obj); i++) {
        detach(lv_obj_get_child(obj, i), app);
    }
}

static void mp3_destroy(void *priv)
{
    struct mp3_app *a = priv;

    if (!a) {
        return;
    }
    detach(a->frame, a);
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    if (a->anim) {
        lv_timer_delete(a->anim);
    }
    /* Leaving the app stops the music; no helper outlives the screen. */
    mp3_ctl_close(&a->ctl);
    amp_field_free(&a->field);
    if (a->hint_shown) {
        pocketos_shell_set_status_hint("");
    }
    free(a);
}

/* Back: out of the fullscreen visualiser first. */
static int mp3_back(void *priv)
{
    struct mp3_app *a = priv;

    if (a && a->fullscreen) {
        set_fullscreen(a, 0);
        repaint(a);
        return 1;
    }
    return 0;
}

/* ---- for the test (mp3_app.h) ---------------------------------------------- */

lv_obj_t *mp3_app_part(void *priv, const char *name)
{
    struct mp3_app *a = priv;
    int i;

    for (i = 0; a && i < P_COUNT; i++) {
        if (strcmp(part_names[i], name) == 0) {
            return a->p[i];
        }
    }
    return NULL;
}

lv_obj_t *mp3_app_row(void *priv, const char *name)
{
    struct mp3_app *a = priv;
    int i;

    for (i = 0; a && a->ctl.list && i < a->ctl.list->n && i < a->rows; i++) {
        if (strcmp(a->ctl.list->e[i].name, name) == 0) {
            return a->row[i];
        }
    }
    return NULL;
}

const struct mp3_view *mp3_app_view(void *priv)
{
    return &((struct mp3_app *)priv)->view;
}

const struct mp3_ctl *mp3_app_ctl(void *priv)
{
    return &((struct mp3_app *)priv)->ctl;
}

const char *mp3_app_vis(void *priv)
{
    return amp_vis_id(((struct mp3_app *)priv)->vis);
}

const char *mp3_app_skin(void *priv)
{
    return pos_amp_skin_id(((struct mp3_app *)priv)->skin);
}

int mp3_app_fullscreen(void *priv)
{
    return ((struct mp3_app *)priv)->fullscreen;
}

float mp3_app_vis_level(void *priv)
{
    const struct mp3_app *a = priv;
    float top = 0.0f;
    int i;

    for (i = 0; i < MP3_VIS_BANDS; i++) {
        top = a->viz.bands[i] > top ? a->viz.bands[i] : top;
    }
    return top;
}

LV_IMAGE_DECLARE(pos_app_icon_mp3);

const struct pocketos_app app_mp3 = {
    /* The id, the settings and the helper keep their names: RetroAmp is the
     * MP3 app, grown up. */
    .id = "mp3",
    .name = "RetroAmp",
    /* The launcher draws the Doors icon (DS section 20); the glyph is the
     * text fallback. */
    .icon = LV_SYMBOL_AUDIO,
    .icon_mask = &pos_app_icon_mp3,
    .create = mp3_create,
    .tick = NULL,
    .destroy = mp3_destroy,
    /* Fullscreen like Wave and Recorder, the other audio apps: the body from
     * the header down, and the PLAYING hint in the header. */
    .chrome = POCKETOS_CHROME_NONE,
    /* The player is the screen in landscape (DS §68.6). */
    .header = POCKETOS_HEADER_IMMERSIVE_LANDSCAPE,
    .back = mp3_back,
};
