/*
 * PocketCalculator's history. See calc_history.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "calc_history.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define ELLIPSIS "\xE2\x80\xA6" /* U+2026 */
#define ELLIPSIS_LEN 3

void calc_history_init(struct calc_history *h)
{
    if (h) {
        memset(h, 0, sizeof(*h));
    }
}

/* The expression, or its end behind an ellipsis when it is longer than an
 * item holds. The cut is made at a space, and never inside a UTF-8 sequence:
 * the operators are multi-byte. */
static void keep_expression(char *out, const char *expression)
{
    size_t len = strlen(expression);
    size_t room = CALC_HISTORY_EXPRESSION_MAX - 1 - ELLIPSIS_LEN;
    const char *tail;
    const char *space;

    if (len < CALC_HISTORY_EXPRESSION_MAX) {
        memcpy(out, expression, len + 1);
        return;
    }
    tail = expression + (len - room);
    while ((*(const unsigned char *)tail & 0xC0) == 0x80) {
        tail++;
    }
    space = strchr(tail, ' ');
    if (space && space[1] != '\0') {
        tail = space;
    }
    snprintf(out, CALC_HISTORY_EXPRESSION_MAX, "%s%s", ELLIPSIS, tail);
}

bool calc_history_add(struct calc_history *h, const char *expression, const char *result, double value)
{
    struct calc_history_item *item;
    int slot;

    if (!h || !result || result[0] == '\0' || strlen(result) >= CALC_NUMBER_MAX || !isfinite(value)) {
        return false;
    }
    if (h->count < CALC_HISTORY_ITEMS) {
        slot = (h->first + h->count) % CALC_HISTORY_ITEMS;
        h->count++;
    } else {
        /* Full: the oldest gives way. */
        slot = h->first;
        h->first = (h->first + 1) % CALC_HISTORY_ITEMS;
    }
    item = &h->items[slot];
    keep_expression(item->expression, expression ? expression : "");
    snprintf(item->result, sizeof(item->result), "%s", result);
    item->value = value;
    return true;
}

int calc_history_count(const struct calc_history *h)
{
    return h ? h->count : 0;
}

const struct calc_history_item *calc_history_at(const struct calc_history *h, int i)
{
    if (!h || i < 0 || i >= h->count) {
        return NULL;
    }
    return &h->items[(h->first + i) % CALC_HISTORY_ITEMS];
}

bool calc_history_clear(struct calc_history *h)
{
    bool had;

    if (!h) {
        return false;
    }
    had = h->count > 0;
    calc_history_init(h);
    return had;
}
