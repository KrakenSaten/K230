/*
 * A web page drawn with LVGL (Browser 2.0, DS §70.6): one object per block
 * of the document - text, a heading, a list item, a quotation, preformatted
 * text, a picture, a table's rows as a grid, a form's field and button -
 * made a few milliseconds' worth at a time so a long page never holds a
 * frame.
 *
 * It draws and reports; it decides nothing. What a tap on a link or a form's
 * button leads to is browser_view.c's, through the callbacks the screen
 * gives it. It holds pointers into the document and the pictures it was
 * given: browser_page_clear() before either goes.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef BROWSER_PAGE_H
#define BROWSER_PAGE_H

#include "browser_view.h"
#include "lvgl.h"

#include <stdbool.h>
#include <stddef.h>

struct browser_page;

struct browser_page_cb {
    /* A link was tapped. */
    void (*link)(void *user, int link);
    /* A block was held: block, and the link under the finger or -1. */
    void (*held)(void *user, size_t block, int link);
    /* A form was sent with this text (NULL for a button alone). */
    void (*form)(void *user, int form, const char *text);
    /* A form's field was tapped by a finger: the touch keyboard may be wanted. */
    void (*field)(void *user, lv_obj_t *field);
    /* The page was tapped where nothing is. */
    void (*tapped)(void *user);
};

/* The page goes into parent, a column the caller scrolls. */
struct browser_page *browser_page_create(lv_obj_t *parent, const struct browser_page_cb *cb, void *user);
void browser_page_destroy(struct browser_page *p);

/* Start drawing d (NULL: nothing) at text size `size`, width px wide. What
 * was drawn before goes at once. */
void browser_page_set(struct browser_page *p, const struct web_doc *d, const struct browser_image *img, int size,
                      int32_t width, bool library);
/* Remove every object and forget the document. */
void browser_page_clear(struct browser_page *p);
/* Make blocks for at most budget_ms. True while there is more to make. */
bool browser_page_render(struct browser_page *p, uint32_t budget_ms);
bool browser_page_rendering(const struct browser_page *p);
size_t browser_page_rendered(const struct browser_page *p);
/* A picture arrived or was given up: show what the pictures are now. */
void browser_page_images(struct browser_page *p);

/* The object block was drawn as, or NULL (not made yet, or never one). */
lv_obj_t *browser_page_block_obj(const struct browser_page *p, size_t block);
/* The first block that reaches below y (a screen coordinate), or -1. */
int browser_page_block_at(const struct browser_page *p, int32_t y);
/* Mark one block as where a search found its words; -1 removes the mark. */
void browser_page_mark(struct browser_page *p, int block);

#endif
