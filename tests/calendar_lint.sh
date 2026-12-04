#!/bin/bash
# PocketCalendar layering, and the two rules this app exists to keep: it reads
# no clock of its own, and it is a calendar rather than a scheduler.
#
# The scope rules are the mirror image of the ones in clock_lint.sh. That file
# keeps calendars out of the clock; this one keeps appointments out of the
# calendar, which is the direction a month view drifts if nobody is watching.
set -u
cd "$(dirname "$0")/.." || exit 1
failed=0
check() { if [ "$2" -eq 1 ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }

PURE="apps/calendar/cal_date.c apps/calendar/cal_date.h \
      apps/calendar/cal_view.c apps/calendar/cal_view.h"
ALL="apps/calendar/cal_date.c apps/calendar/cal_date.h \
     apps/calendar/cal_view.c apps/calendar/cal_view.h \
     apps/calendar/cal_app.c apps/calendar/cal_app.h"

# Prose is not code. Comment lines are dropped before any of the bans below
# are looked for, because these files explain at length what they deliberately
# do not call - a comment saying "a module that called strftime would be
# reading a clock" must not read as one calling it. LVGL's own event
# vocabulary goes too, or every lv_obj_add_event_cb would read as a calendar
# event; what is left of the word "event" is the app's own.
strip_prose() {
    grep -vE '^[[:space:]]*(/\*|\*|//)' |
        sed -E 's/lv_event[a-z_]*//g; s/LV_EVENT_[A-Z_]*//g; s/(add|remove)_event_cb[a-z_]*//g; s/pos_event_[a-z_]*//g'
}
code() { cat $ALL 2>/dev/null | strip_prose; }

check "the app exists" "$([ -f apps/calendar/cal_app.c ] && echo 1 || echo 0)"

hits=$(grep -lE 'lvgl|lv_obj|lv_label|lv_timer' $PURE 2>/dev/null)
check "the date arithmetic and the model are free of LVGL" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits"

# Nothing is stored. There are no events to keep and a selection is not worth
# a file, so there is no store to get wrong and no file to corrupt.
hits=$(grep -lE 'fopen|\bopen\(|unlink|mkdir|rename|opendir|fsync' $ALL 2>/dev/null)
check "nothing in the app touches the filesystem" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits"

# The rule the whole design rests on: the date is handed in. One reader of the
# wall clock means one answer to what day it is, and one place that decides
# whether the board knows - PocketClock's, through the shell.
hits=$(code | grep -nE 'clock_gettime|\btime\(|localtime|gmtime|mktime|strftime|CLOCK_REALTIME|CLOCK_MONOTONIC')
check "nothing in the app reads a clock" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "it asks the shell for the date instead" \
    "$(grep -q 'pocketos_shell_system_day' apps/calendar/cal_app.c && echo 1 || echo 0)"
# And does not reach into PocketClock to get it either.
hits=$(grep -nE '#include[[:space:]]*"clock_' $ALL 2>/dev/null)
check "and does not include PocketClock's headers" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits"

# An unset clock is the ordinary state on a board with no RTC. The epoch must
# never be drawn as a date, and no cell may be marked today while the date is
# not set.
check "the model refuses a date it was not given" \
    "$(grep -q 'yyyymmdd < 0' apps/calendar/cal_date.c && echo 1 || echo 0)"
check "and the shell says so with -1 rather than the epoch" \
    "$(grep -q 'w->valid ? w->day : -1' ui/shell/shell.c && echo 1 || echo 0)"
check "today is marked only when the date is set" \
    "$(grep -q 'v->have_today && cal_date_equal' apps/calendar/cal_view.c && echo 1 || echo 0)"
check "and the app has a state for a date it does not know" \
    "$(grep -q '"Date not set"' apps/calendar/cal_app.c && echo 1 || echo 0)"

# Today and the selection are different things and are drawn differently, so
# neither relies on colour alone (DS 2) and a day can be both at once:
# Calendar 2.0 (DS 65) draws today as a filled disc and the selection as a
# ring outside it, both from the one record the numerals are painted from.
draw() { sed -n '/^static void on_month_draw/,/^}/p' apps/calendar/cal_app.c | strip_prose; }
check "today is a filled disc and the selection a ring, drawn by the month" \
    "$(draw | grep -q 'draw_mark(layer, &box, d - 2 \* DISC_INSET, true, opa)' &&
       draw | grep -q 'draw_mark(layer, &box, d, false, opa)' && echo 1 || echo 0)"
check "both from what was last painted, not from a second reading of the date" \
    "$(draw | grep -q 'a->drawn\[i\]' && [ -z "$(draw | grep -E 'have_today|pocketos_shell_system_day')" ] &&
       echo 1 || echo 0)"
check "today is said in words too" \
    "$(grep -q 'TODAY_SUFFIX' apps/calendar/cal_view.c &&
       grep -q 'snprintf(out, out_len, "Today")' apps/calendar/cal_view.c && echo 1 || echo 0)"
check "the colours come from the theme's tokens, by name" \
    "$(grep -q 'pos_theme_color(POS_COLOR_ACCENT_PRIMARY)' apps/calendar/cal_app.c &&
       grep -q 'pos_theme_watch(block)' apps/calendar/cal_app.c && echo 1 || echo 0)"
check "and what is put on single objects is put again when the theme changes" \
    "$(grep -q 'lv_obj_add_event_cb(a->screen, on_theme, (lv_event_code_t)pos_event_theme_changed(), a);' \
       apps/calendar/cal_app.c && echo 1 || echo 0)"

# ISO 8601 weeks are arithmetic on the date handed in, like everything else.
check "the week is counted from its Thursday" \
    "$(grep -q 'cal_date_add_days(d, 3 - cal_weekday(d), &thursday)' apps/calendar/cal_date.c && echo 1 || echo 0)"

# Monday-first is the column order, and it is the arithmetic that decides it,
# not a table somebody can reorder.
check "the weekday is Monday-first" \
    "$(grep -q '0 = Monday' apps/calendar/cal_date.h && echo 1 || echo 0)"
check "the grid's leading blanks are the first's weekday" \
    "$(grep -q 'lead = cal_weekday(&first)' apps/calendar/cal_date.c && echo 1 || echo 0)"

# Every cell is a date and keeps its place in the row: a neighbouring month's
# day is drawn muted, never hidden. LV_OBJ_FLAG_HIDDEN would take a cell out of
# the flex layout, close the gap and shift the week left.
hits=$(sed -n '/^static void paint_cell/,/^}/p' apps/calendar/cal_app.c | strip_prose |
       grep -nE 'set_hidden\(|LV_OBJ_FLAG_HIDDEN')
check "a neighbouring month's cell is muted rather than hidden" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits"

# One motion, the page turn (DS 65.4), and it decides nothing: the dates are
# the new ones before it starts, reduced motion (DS 12) skips it, it is
# stopped before the app is freed, and there is still no timer of its own.
turn=$(sed -n '/^static void turn_page/,/^}/p' apps/calendar/cal_app.c | strip_prose)
check "the page turn gives way to reduced motion" \
    "$(printf '%s\n' "$turn" | grep -q 'if (dir == 0 || pocketos_shell_reduced_motion())' && echo 1 || echo 0)"
check "it is the only animation, and only moves and fades the month" \
    "$([ "$(code | grep -c 'lv_anim_start')" = "1" ] &&
       [ "$(code | grep -c 'lv_anim_set_exec_cb(&anim, slide_exec)')" = "1" ] && echo 1 || echo 0)"
hits=$(sed -n '/^static void slide_exec/,/^}/p' apps/calendar/cal_app.c | strip_prose |
       grep -nE 'cal_view_|refresh|a->view')
check "and touches no date" "$([ -z "$hits" ] && echo 1 || echo 0)"
check "the month is changed before the page turns" \
    "$(sed -n '/^static void step_month/,/^}/p' apps/calendar/cal_app.c | tr -d '\n' |
       grep -q 'refresh(a);    turn_page(a' && echo 1 || echo 0)"
check "it is stopped before the app is freed" \
    "$(sed -n '/^static void calendar_destroy/,/^}/p' apps/calendar/cal_app.c |
       grep -q 'lv_anim_delete(a->month, slide_exec);' && echo 1 || echo 0)"
hits=$(grep -nE 'lv_timer_create' $ALL 2>/dev/null)
check "there is no timer of its own" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits"

# DS 17.4: the app asks the shell for a keyboard or does without. This one has
# no text to enter and must not grow a keyboard, a text field or a key handler.
hits=$(grep -nE 'pos_keyboard|lv_keyboard|pocketui_text_field|pos_input|LV_KEY_|pocketos_shell_keyboard' \
    $ALL 2>/dev/null)
check "it needs no keyboard and names none" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5

# Scope: a calendar, not a scheduler.
for banned in appointment event reminder alarm notification recurrence rrule ical \
              agenda sync exchange gcal attendee invite timezone ntp cron; do
    hits=$(code | grep -niE "[a-z_]*${banned}[a-z_]*[[:space:]]*[(=]|${banned}_[a-z_]*")
    check "no $banned machinery in the app" "$([ -z "$hits" ] && echo 1 || echo 0)"
    [ -n "$hits" ] && echo "$hits" | head -3
done

# Nothing persists, which is also a scope rule: a store is where events would
# arrive first.
hits=$(code | grep -niE 'cal_store|store_save|store_load|POCKETOS_DATA|pocketpaths')
check "there is no store" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -3

# Registered once, in the one launcher table.
check "the app is registered in the launcher" \
    "$(grep -q '&app_calendar' ui/shell/shell.c && echo 1 || echo 0)"
check "and declared there" \
    "$(grep -q 'extern const struct pocketos_app app_calendar;' ui/shell/shell.c && echo 1 || echo 0)"
check "exactly once" \
    "$([ "$(grep -c '&app_calendar' ui/shell/shell.c)" -eq 1 ] && echo 1 || echo 0)"
check "and built into the shell" \
    "$(grep -q 'apps/calendar/cal_app.c' ui/shell/CMakeLists.txt && echo 1 || echo 0)"

# DS 21.2, 22.3: the layout is chosen from the body the app is given, not from
# the orientation; the corner clearance comes from the platform's description
# of the panel rather than a number of the app's own; and a change of shape
# moves the one set of objects rather than building another.
APP=apps/calendar/cal_app.c
layout() { sed -n '/^\/\* ---- the layout/,/^\/\* ---- the app/p' "$APP" | strip_prose; }
hits=$(layout | grep -nE 'orientation|rotation|POS_ROTATION_|POCKETOS_ROTATION_|landscape|portrait')
check "the layout never asks which way the display is turned" \
    "$([ -n "$(layout)" ] && [ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(layout | grep -nE 'build_[a-z]+\(|lv_obj_clean|lv_obj_delete|_create\(' |
       grep -vE 'lv_obj_create\(root\)|static void build_frame\(')
check "and builds nothing there: it only shapes what exists" \
    "$([ -n "$(layout)" ] && [ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
create=$(sed -n '/^static void \*calendar_create/,/^}/p' "$APP")
check "the month, its row, the panel and the picker are built once, when the app is created" \
    "$([ "$(printf '%s\n' "$create" | grep -cE '^    build_(frame|nav|grid|panel|picker)\(a, ')" = 5 ] &&
       [ "$(grep -cE '^    build_(frame|nav|grid|panel|picker)\(a, ' "$APP")" = 5 ] && echo 1 || echo 0)"
check "they sit in one frame that is the body's content box" \
    "$(grep -q 'lv_obj_set_size(frame, LV_PCT(100), LV_PCT(100));' "$APP" && echo 1 || echo 0)"
check "they are shaped again when the body changes size" \
    "$(printf '%s\n' "$create" |
       grep -q 'lv_obj_add_event_cb(a->frame, on_frame_size, LV_EVENT_SIZE_CHANGED, a);' && echo 1 || echo 0)"
check "nothing calls back into the app once it is freed" \
    "$(sed -n '/^static void calendar_destroy/,/^}/p' "$APP" |
       grep -q 'lv_obj_remove_event_cb_with_user_data(a->frame, on_frame_size, a);' && echo 1 || echo 0)"
hits=$(code | grep -nE 'corners|top_left|top_right|bottom_left|bottom_right|pos_display_rect_insets')
check "the corner clearance is PocketUI's one rule, taken through the shared layout guard" \
    "$(grep -q 'pocketui_layout_begin(&a->layout_guard, a->frame' "$APP" && [ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "the wide shape keeps the side column, seven 64 px columns and weeks a paired button tall" \
    "$(grep -q 'w > h && w >= CAL_SIDE_W + POCKETUI_PAD + WIDE_MONTH_MIN_W && h >= WIDE_MONTH_MIN_H' "$APP" &&
       grep -q '^#define WIDE_CELL_MIN_H 56$' "$APP" &&
       grep -q 'CAL_COLS \* POCKETUI_TOUCH_MIN' "$APP" && echo 1 || echo 0)"

# The swipe is the arrows' own step, and the press that began it selects
# nothing.
swipe=$(sed -n '/^static void on_swipe/,/^}/p' "$APP" | strip_prose)
check "a swipe steps the month as the arrows do, and swallows its own press" \
    "$(printf '%s\n' "$swipe" | grep -q 'lv_indev_wait_release(indev);' &&
       printf '%s\n' "$swipe" | grep -q 'step_month(a, dir == LV_DIR_LEFT ? 1 : -1);' && echo 1 || echo 0)"

echo "calendar_lint: $failed failure(s)"
exit $((failed > 0))
