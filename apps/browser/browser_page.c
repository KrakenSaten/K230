/*
 * A web page drawn with LVGL. See browser_page.h.
 *
 * THE PAGE is a column of chunks, each a column of CHUNK_BLOCKS blocks, so
 * adding a block lays out its chunk and the chunks, never every block made so
 * far. A block is a label when its text is plain, and a span group when part
 * of it is a link, code or bold: a tap finds the span under it with a
 * finger's tolerance. A table's rows share one frame, which scrolls sideways
 * by itself when the table is wider than the page; the page never does.
 *
 * TYPE (DS §70.6) is pos_style_web_text(): four sizes of the page's own,
 * whatever the system's text size is (DS §46.4).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "browser_page.h"

#include "pocketui.h"
/* Not in lvgl.h: dropping a picture's cache entry before its pixels go. The
 * device's LVGL has no image cache (LV_CACHE_DEF_SIZE 0), but a build that
 * has one must not show the last page's pixels under the same descriptor. */
#include "src/misc/cache/instance/lv_image_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHUNK_BLOCKS 24
#define BLOCK_GAP 16
#define INDENT_PX 24
/* A tap this close to a link still opens it (a fingertip is not a pixel). */
#define LINK_SLOP 12
#define CELL_PAD_X 12
#define CELL_PAD_Y 10
#define CELL_MIN_CH 4
#define CELL_MAX_CH 26
#define FORM_BTN_W 104

struct browser_page {
    lv_obj_t *col;
    struct browser_page_cb cb;
    void *user;
    const struct web_doc *d;
    const struct browser_image *img;
    int size;
    int32_t width;
    bool library;

    lv_obj_t *chunk;
    size_t rendered;
    bool rendering;
    lv_obj_t **obj;             /* one per block, NULL where there is none */
    size_t obj_cap;
    lv_obj_t *marked;

    /* the table being made */
    lv_obj_t *table;            /* the rows' column */
    int table_cols;
    int32_t col_w[WEB_TABLE_COLS_MAX];

    lv_obj_t *img_box[WEB_DOC_IMAGE_MAX];
    lv_obj_t *img_note[WEB_DOC_IMAGE_MAX];
    lv_obj_t *img_obj[WEB_DOC_IMAGE_MAX];
    lv_image_dsc_t img_dsc[WEB_DOC_IMAGE_MAX];
    lv_obj_t *form_field[WEB_DOC_FORM_MAX];
};

/* ---- small things ------------------------------------------------------------------ */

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

/* The font a page style holds, for a span (which keeps a copy of its style). */
static void span_font(lv_span_t *sp, enum pos_web_text kind, int size)
{
    lv_style_value_t f;

    if (lv_style_get_prop(pos_style_web_text(kind, size), LV_STYLE_TEXT_FONT, &f) == LV_STYLE_RES_FOUND) {
        lv_style_set_text_font(lv_span_get_style(sp), f.ptr);
    }
}

static size_t block_of_run(const struct web_doc *d, size_t run)
{
    size_t lo = 0;
    size_t hi = d->nblocks;

    while (lo + 1 < hi) {
        size_t mid = (lo + hi) / 2;

        if (d->blocks[mid].run_first <= run) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static void drop_image_objects(struct browser_page *p)
{
    int i;

    for (i = 0; i < WEB_DOC_IMAGE_MAX; i++) {
        if (p->img_obj[i]) {
            lv_image_cache_drop(&p->img_dsc[i]);
        }
        p->img_box[i] = NULL;
        p->img_note[i] = NULL;
        p->img_obj[i] = NULL;
    }
    memset(p->img_dsc, 0, sizeof(p->img_dsc));
}

/* ---- taps ---------------------------------------------------------------------------- */

/* The link under point in a span group, looking a finger's width around it.
 * The group's spans are the runs from first on, one each. */
static int link_at(const struct browser_page *p, lv_obj_t *sg, size_t first, const lv_point_t *pt)
{
    static const int8_t dx[] = { 0, 0, 0, -1, 1, -1, 1 };
    static const int8_t dy[] = { 0, -1, 1, 0, 0, -1, 1 };
    uint32_t count = lv_spangroup_get_span_count(sg);
    size_t k;

    for (k = 0; k < sizeof(dx); k++) {
        lv_point_t at = { pt->x + dx[k] * LINK_SLOP, pt->y + dy[k] * LINK_SLOP };
        lv_span_t *sp = lv_spangroup_get_span_by_point(sg, &at);
        uint32_t i;

        if (!sp) {
            continue;
        }
        for (i = 0; i < count && first + i < p->d->nruns; i++) {
            if (lv_spangroup_get_child(sg, (int32_t)i) == sp) {
                int link = p->d->runs[first + i].link;

                if (link >= 0) {
                    return link;
                }
                break;
            }
        }
    }
    return -1;
}

/* What a text object was tapped on: its first run, and the link under the
 * finger when it is a span group. False when the object is not the page's. */
static bool tap_target(struct browser_page *p, lv_event_t *e, size_t *first, int *link)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    size_t tag = (size_t)(uintptr_t)lv_obj_get_user_data(o);
    lv_indev_t *in = lv_indev_active();
    lv_point_t pt;

    *link = -1;
    if (!p->d || tag == 0 || tag > p->d->nruns) {
        return false;
    }
    *first = tag - 1;
    if (in && lv_obj_check_type(o, &lv_spangroup_class)) {
        lv_indev_get_point(in, &pt);
        *link = link_at(p, o, *first, &pt);
    }
    return true;
}

static void on_text_click(lv_event_t *e)
{
    struct browser_page *p = lv_event_get_user_data(e);
    size_t first;
    int link;

    if (!tap_target(p, e, &first, &link)) {
        return;
    }
    if (link >= 0 && p->cb.link) {
        p->cb.link(p->user, link);
    } else if (p->cb.tapped) {
        p->cb.tapped(p->user);
    }
}

static void on_text_held(lv_event_t *e)
{
    struct browser_page *p = lv_event_get_user_data(e);
    size_t first;
    int link;

    if (tap_target(p, e, &first, &link) && p->cb.held) {
        p->cb.held(p->user, block_of_run(p->d, first), link);
    }
}

static void on_image_click(lv_event_t *e)
{
    struct browser_page *p = lv_event_get_user_data(e);
    int im = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e)) - 1;

    if (p->d && im >= 0 && (size_t)im < p->d->nimages && p->d->images[im].link >= 0 && p->cb.link) {
        p->cb.link(p->user, p->d->images[im].link);
    }
}

static void tappable(struct browser_page *p, lv_obj_t *o, size_t first_run)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(o, (void *)(uintptr_t)(first_run + 1));
    lv_obj_add_event_cb(o, on_text_click, LV_EVENT_SHORT_CLICKED, p);
    lv_obj_add_event_cb(o, on_text_held, LV_EVENT_LONG_PRESSED, p);
}

/* ---- text ---------------------------------------------------------------------------- */

/* Runs first..first+count as one object in parent: a label, or a span group
 * when a run is a link, code, or bold among plain text. */
static lv_obj_t *make_text(struct browser_page *p, lv_obj_t *parent, size_t first, size_t count,
                           enum pos_style_role colour, enum pos_web_text kind, size_t skip)
{
    const struct web_doc *d = p->d;
    bool spans = false;
    bool all_strong = count > 0;
    lv_obj_t *o;
    size_t r;

    for (r = first; r < first + count; r++) {
        const struct web_run *run = &d->runs[r];

        if (run->link >= 0 || (run->flags & WEB_RUN_CODE)) {
            spans = true;
        }
        if (!(run->flags & WEB_RUN_STRONG)) {
            all_strong = false;
        }
    }
    if (!all_strong && kind == POS_WEB_BODY) {
        for (r = first; r < first + count; r++) {
            if (d->runs[r].flags & WEB_RUN_STRONG) {
                spans = true;
            }
        }
    }
    if (all_strong && kind == POS_WEB_BODY) {
        kind = POS_WEB_STRONG;
    }
    if (!spans) {
        size_t total = 0;
        char *text;

        for (r = first; r < first + count; r++) {
            total += d->runs[r].len;
        }
        text = malloc(total + 1);
        if (!text) {
            return NULL;
        }
        total = 0;
        for (r = first; r < first + count; r++) {
            memcpy(text + total, d->text + d->runs[r].off, d->runs[r].len);
            total += d->runs[r].len;
        }
        text[total] = '\0';
        o = pocketui_label(parent, "", colour);
        lv_obj_add_style(o, pos_style_web_text(kind, p->size), 0);
        lv_label_set_long_mode(o, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(o, LV_PCT(100));
        lv_label_set_text(o, text + (skip < total ? skip : 0));
        free(text);
    } else {
        o = lv_spangroup_create(parent);
        lv_obj_set_width(o, LV_PCT(100));
        lv_obj_set_height(o, LV_SIZE_CONTENT);
        pos_style_add(o, colour, 0);
        lv_obj_add_style(o, pos_style_web_text(kind, p->size), 0);
        for (r = first; r < first + count; r++) {
            const struct web_run *run = &d->runs[r];
            lv_span_t *sp = lv_spangroup_add_span(o);
            char *t = malloc(run->len + 1);

            if (!sp || !t) {
                free(t);
                break;
            }
            memcpy(t, d->text + run->off, run->len);
            t[run->len] = '\0';
            lv_span_set_text(sp, t);
            free(t);
            if (run->link >= 0) {
                lv_spangroup_set_span_style(o, sp, pos_style(d->links[run->link].supported ? POS_STYLE_ACCENT_TEXT
                                                                                           : POS_STYLE_TEXT_MUTED));
                lv_style_set_text_decor(lv_span_get_style(sp), LV_TEXT_DECOR_UNDERLINE);
                span_font(sp, (run->flags & WEB_RUN_STRONG) ? POS_WEB_STRONG : kind, p->size);
            } else if (run->flags & WEB_RUN_CODE) {
                lv_spangroup_set_span_style(o, sp, pos_style(POS_STYLE_VALUE));
                span_font(sp, POS_WEB_MONO, p->size);
            } else if ((run->flags & WEB_RUN_STRONG) && kind == POS_WEB_BODY) {
                span_font(sp, POS_WEB_STRONG, p->size);
            }
        }
        lv_spangroup_refresh(o);
    }
    tappable(p, o, first);
    return o;
}

/* ---- pictures ------------------------------------------------------------------------ */

static void image_note_text(struct browser_page *p, int i)
{
    const struct web_image *im = &p->d->images[i];
    const struct browser_image *st = &p->img[i];
    const char *alt = im->alt[0] ? im->alt : "Picture";
    char text[WEB_ALT_MAX + 96];

    switch (st->state) {
    case BROWSER_IMAGE_WAIT:
        snprintf(text, sizeof(text), "%s \xe2\x80\x94 loading", alt);
        break;
    case BROWSER_IMAGE_FAILED:
        snprintf(text, sizeof(text), "%s \xe2\x80\x94 %s", alt, st->why[0] ? st->why : "not shown");
        break;
    default:
        snprintf(text, sizeof(text), "%s \xe2\x80\x94 not loaded", alt);
        break;
    }
    if (p->img_note[i] && strcmp(lv_label_get_text(p->img_note[i]), text) != 0) {
        lv_label_set_text(p->img_note[i], text);
    }
}

static void show_image(struct browser_page *p, int i)
{
    const struct browser_image *st = &p->img[i];
    lv_image_dsc_t *dsc = &p->img_dsc[i];

    if (!p->img_box[i]) {
        return; /* its block is not made yet; it is shown when it is */
    }
    if (st->state == BROWSER_IMAGE_READY && st->px && !p->img_obj[i]) {
        memset(dsc, 0, sizeof(*dsc));
        dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
        dsc->header.cf = LV_COLOR_FORMAT_RGB565;
        dsc->header.w = (uint32_t)st->w;
        dsc->header.h = (uint32_t)st->h;
        dsc->header.stride = (uint32_t)st->w * 2;
        dsc->data = (const uint8_t *)st->px;
        dsc->data_size = (uint32_t)st->w * (uint32_t)st->h * 2;
        p->img_obj[i] = lv_image_create(p->img_box[i]);
        lv_image_set_src(p->img_obj[i], dsc);
        lv_obj_move_to_index(p->img_obj[i], 0);
        /* The picture says it; its words stay as a caption only when the
         * page gave some. */
        if (p->d->images[i].alt[0]) {
            lv_label_set_text(p->img_note[i], p->d->images[i].alt);
        } else {
            lv_obj_add_flag(p->img_note[i], LV_OBJ_FLAG_HIDDEN);
        }
    } else if (st->state != BROWSER_IMAGE_READY) {
        image_note_text(p, i);
    }
}

void browser_page_images(struct browser_page *p)
{
    size_t i;

    if (!p->d) {
        return;
    }
    for (i = 0; i < p->d->nimages; i++) {
        show_image(p, (int)i);
    }
}

/* ---- tables --------------------------------------------------------------------------- */

/* The cells of a row: where each starts among the block's runs. Returns how
 * many (at most max). */
static int row_cells(const struct web_doc *d, const struct web_block *b, size_t *start, int max)
{
    size_t r;
    int n = 0;

    for (r = b->run_first; r < b->run_first + b->run_count; r++) {
        if (((d->runs[r].flags & WEB_RUN_CELL) || r == b->run_first) && n < max) {
            start[n++] = r;
        }
    }
    return n;
}

/* A table's columns, from every row of it: each as wide as its longest
 * cell asks, within limits, and together at least the page. */
static void table_columns(struct browser_page *p, size_t first)
{
    const struct web_doc *d = p->d;
    int cols = WEB_ROW_COLS(d->blocks[first].level);
    int chars[WEB_TABLE_COLS_MAX] = { 0 };
    /* A character's width in the bold face, near enough: a column must hold
     * its longest word, and a heading's are bold. */
    int32_t ch = pos_web_text_px(POS_WEB_BODY, p->size) * 13 / 20;
    int32_t total = 0;
    size_t b;
    int c;

    for (b = first; b < d->nblocks && d->blocks[b].type == WEB_BLOCK_ROW &&
                    (b == first || !(d->blocks[b].level & WEB_ROW_FIRST));
         b++) {
        size_t start[WEB_TABLE_COLS_MAX + 1];
        int n = row_cells(d, &d->blocks[b], start, WEB_TABLE_COLS_MAX);

        for (c = 0; c < n && c < cols; c++) {
            size_t end = c + 1 < n ? start[c + 1] : d->blocks[b].run_first + d->blocks[b].run_count;
            size_t r;
            int len = 0;

            for (r = start[c]; r < end; r++) {
                len += (int)d->runs[r].len;
            }
            if (len > chars[c]) {
                chars[c] = len;
            }
        }
    }
    for (c = 0; c < cols; c++) {
        int n = chars[c] < CELL_MIN_CH ? CELL_MIN_CH : chars[c] > CELL_MAX_CH ? CELL_MAX_CH : chars[c];

        p->col_w[c] = n * ch + 2 * CELL_PAD_X;
        total += p->col_w[c];
    }
    if (total < p->width && total > 0) {
        /* Room to spare: the columns share it in proportion. */
        int32_t given = 0;

        /* The pinned Xuantie gcc 14 vectorizes this loop for RVV with a masked
         * division whose inactive lanes it then reports as "may be used
         * uninitialized" (as in web_image.c). Eight columns need no vectors. */
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 14
#pragma GCC novector
#endif
        for (c = 0; c < cols; c++) {
            p->col_w[c] = c + 1 < cols ? p->col_w[c] * p->width / total : p->width - given;
            given += p->col_w[c];
        }
    }
    p->table_cols = cols;
}

static lv_obj_t *make_row(struct browser_page *p, size_t bi)
{
    const struct web_doc *d = p->d;
    const struct web_block *b = &d->blocks[bi];
    size_t start[WEB_TABLE_COLS_MAX + 1];
    lv_obj_t *row;
    bool head = b->run_count > 0;
    int n;
    int c;
    size_t r;

    if ((b->level & WEB_ROW_FIRST) || !p->table) {
        lv_obj_t *frame = box(p->chunk);
        int32_t total = 0;

        table_columns(p, bi);
        for (c = 0; c < p->table_cols; c++) {
            total += p->col_w[c];
        }
        /* The frame is the page's width and scrolls sideways when its rows
         * are wider: the page itself never does. */
        lv_obj_set_width(frame, LV_PCT(100));
        lv_obj_set_height(frame, LV_SIZE_CONTENT);
        pos_style_add(frame, POS_STYLE_WEB_TABLE, 0);
        lv_obj_add_flag(frame, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(frame, LV_DIR_HOR);
        lv_obj_set_scrollbar_mode(frame, LV_SCROLLBAR_MODE_AUTO);
        p->table = box(frame);
        lv_obj_set_width(p->table, total);
        lv_obj_set_height(p->table, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(p->table, LV_FLEX_FLOW_COLUMN);
    }
    for (r = b->run_first; r < b->run_first + b->run_count; r++) {
        if (!(d->runs[r].flags & WEB_RUN_STRONG)) {
            head = false;
        }
    }
    row = box(p->table);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    if (head) {
        pos_style_add(row, POS_STYLE_WEB_TABLE_HEAD, 0);
    }
    if (lv_obj_get_index(row) > 0) {
        pos_style_add(row, POS_STYLE_WEB_TABLE_ROW, 0);
    }
    n = row_cells(d, b, start, WEB_TABLE_COLS_MAX);
    for (c = 0; c < n && c < p->table_cols; c++) {
        size_t end = c + 1 < n ? start[c + 1] : b->run_first + b->run_count;
        lv_obj_t *cell = box(row);
        lv_obj_t *t;

        lv_obj_set_width(cell, p->col_w[c]);
        lv_obj_set_height(cell, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(cell, CELL_PAD_X, 0);
        lv_obj_set_style_pad_ver(cell, CELL_PAD_Y, 0);
        t = make_text(p, cell, start[c], end - start[c], head ? POS_STYLE_TEXT_SECONDARY : POS_STYLE_TEXT_PRIMARY,
                      POS_WEB_BODY, 0);
        (void)t;
    }
    return row;
}

/* ---- forms ---------------------------------------------------------------------------- */

static int form_of(struct browser_page *p, lv_obj_t *o)
{
    int f = (int)(intptr_t)lv_obj_get_user_data(o) - 1;

    return p->d && f >= 0 && (size_t)f < p->d->nforms ? f : -1;
}

static void send_form(struct browser_page *p, int f)
{
    if (f < 0 || !p->cb.form) {
        return;
    }
    p->cb.form(p->user, f, p->form_field[f] ? lv_textarea_get_text(p->form_field[f]) : NULL);
}

static void on_form_button(lv_event_t *e)
{
    struct browser_page *p = lv_event_get_user_data(e);

    send_form(p, form_of(p, lv_event_get_current_target(e)));
}

static void on_form_ready(lv_event_t *e)
{
    struct browser_page *p = lv_event_get_user_data(e);

    send_form(p, form_of(p, lv_event_get_current_target(e)));
}

static void on_form_field_clicked(lv_event_t *e)
{
    struct browser_page *p = lv_event_get_user_data(e);
    lv_indev_t *src = lv_indev_active();

    /* A finger only: Enter reaches the focused field as a click too. */
    if (src && lv_indev_get_type(src) == LV_INDEV_TYPE_POINTER && p->cb.field) {
        p->cb.field(p->user, lv_event_get_current_target(e));
    }
}

static lv_obj_t *make_form(struct browser_page *p, const struct web_block *b)
{
    int fi = b->image;
    const struct web_form *f = &p->d->forms[fi];
    lv_obj_t *row = box(p->chunk);
    lv_obj_t *btn;
    const char *words = f->has_field ? "GO" : f->label[0] ? f->label : "CONTINUE";

    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(row, 8, 0);
    if (f->has_field) {
        lv_obj_t *field = pocketui_text_field(row, f->label[0] ? f->label : "Search", true);
        lv_obj_t *wrap = lv_obj_get_parent(field);

        lv_obj_set_width(wrap, 1);
        lv_obj_set_flex_grow(wrap, 1);
        lv_textarea_set_max_length(field, WEB_FORM_VALUE_MAX * 2);
        lv_textarea_set_text(field, f->value);
        lv_obj_set_user_data(field, (void *)(intptr_t)(fi + 1));
        lv_obj_add_event_cb(field, on_form_ready, LV_EVENT_READY, p);
        lv_obj_add_event_cb(field, on_form_field_clicked, LV_EVENT_CLICKED, p);
        p->form_field[fi] = field;
    }
    btn = pocketui_button(row, words, on_form_button, p);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_user_data(btn, (void *)(intptr_t)(fi + 1));
    lv_obj_set_height(btn, POCKETUI_ROW_H);
    if (f->has_field) {
        lv_obj_set_width(btn, FORM_BTN_W);
    } else {
        /* A button alone is a quiet one: it is the page's, not Browser's. */
        lv_obj_set_width(btn, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(btn, 24, 0);
        lv_obj_remove_style(btn, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
        lv_obj_remove_style(btn, pos_style(POS_STYLE_BUTTON_PRIMARY_PRESSED), LV_STATE_PRESSED);
        pos_style_add(btn, POS_STYLE_BUTTON_SECONDARY, 0);
        pos_style_add(btn, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    }
    return row;
}

/* ---- blocks --------------------------------------------------------------------------- */

static lv_obj_t *make_block(struct browser_page *p, size_t bi)
{
    const struct web_doc *d = p->d;
    const struct web_block *b = &d->blocks[bi];
    int indent = b->level * INDENT_PX;
    lv_obj_t *o;

    if (!p->chunk || bi % CHUNK_BLOCKS == 0) {
        p->chunk = column(p->col, BLOCK_GAP);
        p->table = NULL; /* a table goes on in a frame of its own in the new chunk */
    }
    if (b->type != WEB_BLOCK_ROW) {
        p->table = NULL;
    }
    switch (b->type) {
    case WEB_BLOCK_RULE:
        o = box(p->chunk);
        lv_obj_set_size(o, LV_PCT(100), 1);
        pos_style_add(o, POS_STYLE_DIVIDER, 0);
        return o;
    case WEB_BLOCK_IMAGE: {
        int im = b->image;

        o = column(p->chunk, 6);
        lv_obj_set_user_data(o, (void *)(intptr_t)(im + 1));
        if (d->images[im].link >= 0) {
            lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICK_FOCUSABLE);
            lv_obj_add_event_cb(o, on_image_click, LV_EVENT_CLICKED, p);
        }
        p->img_box[im] = o;
        p->img_note[im] = pocketui_label(o, "", POS_STYLE_TEXT_SECONDARY);
        lv_obj_add_style(p->img_note[im], pos_style_web_text(POS_WEB_SMALL, p->size), 0);
        lv_label_set_long_mode(p->img_note[im], LV_LABEL_LONG_WRAP);
        lv_obj_set_width(p->img_note[im], LV_PCT(100));
        image_note_text(p, im);
        show_image(p, im);
        return o;
    }
    case WEB_BLOCK_ROW:
        return make_row(p, bi);
    case WEB_BLOCK_FORM:
        return make_form(p, b);
    case WEB_BLOCK_HEADING:
        o = make_text(p, p->chunk, b->run_first, b->run_count, POS_STYLE_TEXT_PRIMARY,
                      b->level <= 1 ? POS_WEB_H1 : b->level == 2 ? POS_WEB_H2 : POS_WEB_H3, 0);
        if (o && bi > 0) {
            lv_obj_set_style_margin_top(o, b->level <= 2 ? 14 : 8, 0);
        }
        return o;
    case WEB_BLOCK_PRE: {
        lv_obj_t *plate = box(p->chunk);

        lv_obj_set_width(plate, LV_PCT(100));
        lv_obj_set_height(plate, LV_SIZE_CONTENT);
        pos_style_add(plate, POS_STYLE_WEB_PRE, 0);
        if (indent) {
            lv_obj_set_style_margin_left(plate, indent, 0);
        }
        make_text(p, plate, b->run_first, b->run_count, POS_STYLE_TEXT_PRIMARY, POS_WEB_MONO, 0);
        return plate;
    }
    case WEB_BLOCK_QUOTE:
        o = make_text(p, p->chunk, b->run_first, b->run_count, POS_STYLE_TEXT_SECONDARY, POS_WEB_BODY, 0);
        if (o) {
            pos_style_add(o, POS_STYLE_WEB_QUOTE, 0);
            if (b->level > 1) {
                lv_obj_set_style_margin_left(o, (b->level - 1) * INDENT_PX, 0);
            }
        }
        return o;
    case WEB_BLOCK_NOTE:
        o = make_text(p, p->chunk, b->run_first, b->run_count, POS_STYLE_TEXT_SECONDARY, POS_WEB_SMALL, 0);
        if (o) {
            pos_style_add(o, POS_STYLE_WEB_PRE, 0);
        }
        return o;
    default:
        o = make_text(p, p->chunk, b->run_first, b->run_count, POS_STYLE_TEXT_PRIMARY, POS_WEB_BODY, 0);
        if (o && indent) {
            lv_obj_set_style_pad_left(o, b->type == WEB_BLOCK_ITEM ? indent - INDENT_PX / 2 : indent, 0);
        }
        return o;
    }
}

/* ---- life ----------------------------------------------------------------------------- */

struct browser_page *browser_page_create(lv_obj_t *parent, const struct browser_page_cb *cb, void *user)
{
    struct browser_page *p = calloc(1, sizeof(*p));

    if (!p) {
        return NULL;
    }
    p->col = parent;
    if (cb) {
        p->cb = *cb;
    }
    p->user = user;
    return p;
}

void browser_page_clear(struct browser_page *p)
{
    if (!p) {
        return;
    }
    drop_image_objects(p);
    lv_obj_clean(p->col);
    memset(p->form_field, 0, sizeof(p->form_field));
    if (p->obj) {
        memset(p->obj, 0, p->obj_cap * sizeof(p->obj[0]));
    }
    p->chunk = NULL;
    p->table = NULL;
    p->marked = NULL;
    p->rendered = 0;
    p->rendering = false;
    p->d = NULL;
    p->img = NULL;
}

void browser_page_destroy(struct browser_page *p)
{
    if (!p) {
        return;
    }
    drop_image_objects(p);
    free(p->obj);
    free(p);
}

void browser_page_set(struct browser_page *p, const struct web_doc *d, const struct browser_image *img, int size,
                      int32_t width, bool library)
{
    browser_page_clear(p);
    if (!d) {
        return;
    }
    if (d->nblocks > p->obj_cap) {
        lv_obj_t **n = realloc(p->obj, d->nblocks * sizeof(n[0]));

        if (n) {
            p->obj = n;
            p->obj_cap = d->nblocks;
            memset(p->obj, 0, p->obj_cap * sizeof(p->obj[0]));
        }
    }
    p->d = d;
    p->img = img;
    p->size = size;
    p->width = width > 120 ? width : 120;
    p->library = library;
    p->rendering = true;
}

bool browser_page_render(struct browser_page *p, uint32_t budget_ms)
{
    uint32_t start = lv_tick_get();

    if (!p->rendering || !p->d) {
        return false;
    }
    while (p->rendered < p->d->nblocks) {
        lv_obj_t *o = make_block(p, p->rendered);

        if (p->rendered < p->obj_cap) {
            p->obj[p->rendered] = o;
        }
        p->rendered++;
        if (lv_tick_elaps(start) >= budget_ms) {
            return true;
        }
    }
    p->rendering = false;
    if (p->d->truncated) {
        lv_obj_t *cut = pocketui_label(p->col, p->library ? "This article is longer than Library shows: it was cut here."
                                                          : "This page is longer than Browser shows: it was cut here.",
                                       POS_STYLE_TEXT_SECONDARY);

        lv_label_set_long_mode(cut, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(cut, LV_PCT(100));
        pos_style_add(cut, POS_STYLE_WEB_PRE, 0);
    }
    if (p->d->nblocks == 0 && !p->d->truncated) {
        lv_obj_t *none = pocketui_label(p->col, p->library ? "This page has no text Library can show."
                                                           : "This page has no text Browser can show.",
                                        POS_STYLE_TEXT_SECONDARY);

        lv_label_set_long_mode(none, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(none, LV_PCT(100));
    }
    return false;
}

bool browser_page_rendering(const struct browser_page *p)
{
    return p && p->rendering;
}

size_t browser_page_rendered(const struct browser_page *p)
{
    return p ? p->rendered : 0;
}

lv_obj_t *browser_page_block_obj(const struct browser_page *p, size_t block)
{
    return p && p->obj && block < p->obj_cap && block < p->rendered ? p->obj[block] : NULL;
}

int browser_page_block_at(const struct browser_page *p, int32_t y)
{
    size_t i;

    if (!p || !p->obj) {
        return -1;
    }
    for (i = 0; i < p->rendered && i < p->obj_cap; i++) {
        lv_area_t a;

        if (!p->obj[i]) {
            continue;
        }
        lv_obj_get_coords(p->obj[i], &a);
        if (a.y2 > y) {
            return (int)i;
        }
    }
    return -1;
}

void browser_page_mark(struct browser_page *p, int block)
{
    lv_obj_t *o = block >= 0 ? browser_page_block_obj(p, (size_t)block) : NULL;

    if (p->marked == o) {
        return;
    }
    if (p->marked) {
        lv_obj_remove_style(p->marked, pos_style(POS_STYLE_WEB_MARK), 0);
    }
    p->marked = o;
    if (o) {
        pos_style_add(o, POS_STYLE_WEB_MARK, 0);
    }
}
