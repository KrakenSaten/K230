/*
 * PocketCalculator's history: bounded, in order, forgotten on request.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "calc_history.h"

#include <stdio.h>
#include <string.h>

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    }
}

static void eq_str(const char *what, const char *got, const char *want)
{
    checks++;
    if (!got || strcmp(got, want) != 0) {
        failed++;
        printf("FAIL %s: got \"%s\", want \"%s\"\n", what, got ? got : "(null)", want);
    }
}

int main(void)
{
    struct calc_history h;
    char text[32];
    char expr[32];
    int i;

    calc_history_init(&h);
    check("it starts empty", calc_history_count(&h) == 0);
    check("with nothing at 0", calc_history_at(&h, 0) == NULL);
    check("and nothing to clear", !calc_history_clear(&h));

    check("a calculation is kept", calc_history_add(&h, "6 x 7 =", "42", 42.0));
    check("that is one", calc_history_count(&h) == 1);
    eq_str("its expression", calc_history_at(&h, 0)->expression, "6 x 7 =");
    eq_str("its result as shown", calc_history_at(&h, 0)->result, "42");
    check("and its value", calc_history_at(&h, 0)->value == 42.0);
    check("a second goes after it", calc_history_add(&h, "1 + 1 =", "2", 2.0) && calc_history_count(&h) == 2);
    eq_str("the oldest is first", calc_history_at(&h, 0)->result, "42");
    eq_str("the newest last", calc_history_at(&h, 1)->result, "2");
    check("nothing past the newest", calc_history_at(&h, 2) == NULL);
    check("nothing before the oldest", calc_history_at(&h, -1) == NULL);

    /* What is not kept. */
    check("no result, nothing kept", !calc_history_add(&h, "8 / 0 =", "", 0.0));
    check("nor a NULL one", !calc_history_add(&h, "8 / 0 =", NULL, 0.0));
    check("nor a value that is not finite", !calc_history_add(&h, "x", "1", 1.0 / 0.0));
    check("nor not-a-number", !calc_history_add(&h, "x", "1", 0.0 / 0.0));
    check("nor a result longer than a number can be", !calc_history_add(&h, "x", "12345678901234567", 1.0));
    check("still two", calc_history_count(&h) == 2);
    check("an expression may be missing", calc_history_add(&h, NULL, "3", 3.0));
    eq_str("and is then empty", calc_history_at(&h, 2)->expression, "");

    /* Bounded: the oldest gives way, the order holds. */
    calc_history_clear(&h);
    for (i = 1; i <= CALC_HISTORY_ITEMS + 7; i++) {
        snprintf(expr, sizeof(expr), "%d + 0 =", i);
        snprintf(text, sizeof(text), "%d", i);
        calc_history_add(&h, expr, text, (double)i);
    }
    check("it never holds more than its bound", calc_history_count(&h) == CALC_HISTORY_ITEMS);
    eq_str("the oldest kept is the eighth", calc_history_at(&h, 0)->result, "8");
    eq_str("the newest is the last added", calc_history_at(&h, CALC_HISTORY_ITEMS - 1)->result, "27");
    {
        int wrong = 0;

        for (i = 0; i < CALC_HISTORY_ITEMS; i++) {
            wrong += calc_history_at(&h, i)->value != (double)(i + 8);
        }
        check("and every one between is in order", wrong == 0);
    }
    /* Round the ring several times. */
    for (i = 28; i <= 28 + 3 * CALC_HISTORY_ITEMS; i++) {
        snprintf(text, sizeof(text), "%d", i);
        calc_history_add(&h, "", text, (double)i);
    }
    check("round the ring three times: still bounded", calc_history_count(&h) == CALC_HISTORY_ITEMS);
    check("still ending on the last added",
          calc_history_at(&h, CALC_HISTORY_ITEMS - 1)->value == (double)(28 + 3 * CALC_HISTORY_ITEMS));
    check("and starting twenty back",
          calc_history_at(&h, 0)->value == (double)(28 + 3 * CALC_HISTORY_ITEMS - CALC_HISTORY_ITEMS + 1));

    /* An expression longer than an item holds keeps its end. */
    {
        char longer[400];
        const struct calc_history_item *item;
        size_t pos = 0;

        for (i = 0; i < 30; i++) {
            pos += (size_t)snprintf(longer + pos, sizeof(longer) - pos, "%s123456 \xC3\x97", i ? " " : "");
        }
        snprintf(longer + pos, sizeof(longer) - pos, " 99 =");
        calc_history_clear(&h);
        calc_history_add(&h, longer, "1", 1.0);
        item = calc_history_at(&h, 0);
        check("a long expression fits its item", strlen(item->expression) < CALC_HISTORY_EXPRESSION_MAX);
        check("starts with the ellipsis", strncmp(item->expression, "\xE2\x80\xA6", 3) == 0);
        check("and then a space: never half a number", item->expression[3] == ' ');
        check("and keeps its end, the part nearest the result",
              strcmp(item->expression + strlen(item->expression) - 6, " 99 =") == 0 ||
                  strcmp(item->expression + strlen(item->expression) - 5, " 99 =") == 0);
        check("without cutting a multi-byte operator",
              ((unsigned char)item->expression[3] & 0xC0) != 0x80);
    }

    check("clear forgets everything", calc_history_clear(&h) && calc_history_count(&h) == 0);
    check("and can be asked again", !calc_history_clear(&h));
    check("and it can be used again", calc_history_add(&h, "2 + 2 =", "4", 4.0) && calc_history_count(&h) == 1);

    /* The callers that pass nothing. */
    calc_history_init(NULL);
    check("NULL holds nothing", calc_history_count(NULL) == 0 && calc_history_at(NULL, 0) == NULL);
    check("keeps nothing", !calc_history_add(NULL, "", "1", 1.0));
    check("and clears nothing", !calc_history_clear(NULL));

    printf("calc_history_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
