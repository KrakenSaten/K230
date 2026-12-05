/*
 * Vision's state machine and layout on their own: every state's words,
 * what each event does, the modes and their groups, the picker and a mode's
 * setup, the settings each mode keeps apart, the line modes and their
 * directions, the speed lines and the distance, the traffic report's words,
 * the helper's caps, and both shapes on the reference panel in every mode
 * with every control a usable, safe, non-overlapping target - the sheet too.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "vision_layout.h"
#include "vision_model.h"
#include "vision_trails.h"

#include "pocketvision/vision_swatch.h"

#include <stdio.h>
#include <string.h>

#define TOUCH_MIN 64

static int checks;
static int failed;

static void check(const char *name, int ok)
{
    checks++;
    if (ok) {
        printf("ok   %s\n", name);
    } else {
        printf("FAIL %s\n", name);
        failed++;
    }
}

static struct vision_event ev(enum vision_ev_kind kind)
{
    struct vision_event e;

    memset(&e, 0, sizeof(e));
    e.kind = kind;
    return e;
}

static void go_live(struct vision_model *m)
{
    struct vision_event e = ev(VISION_EV_READY);

    snprintf(e.text, sizeof(e.text), "fake");
    snprintf(e.name, sizeof(e.name), "yolov8n.kmodel");
    e.w = 640;
    e.h = 360;
    e.value = 80;
    e.simulated = true;
    vision_model_event(m, &e, NULL, 1000);
    vision_model_event(m, &(struct vision_event) { .kind = VISION_EV_FRAME }, NULL, 1100);
}

/* The code of the cell whose text is `text` on the sheet, or -1. */
static int code_of(const struct vision_model *m, const char *text, bool *selected)
{
    struct vision_sheet_view v;
    int r;
    int c;

    vision_model_sheet(m, &v);
    for (r = 0; r < v.rows; r++) {
        for (c = 0; c < v.row[r].cells; c++) {
            if (strcmp(v.row[r].cell[c].text, text) == 0) {
                if (selected) {
                    *selected = v.row[r].cell[c].selected;
                }
                return v.row[r].cell[c].code;
            }
        }
    }
    return -1;
}

static void test_states(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_event e;
    char buf[256];

    vision_model_init(&m);
    check("opening starts the helper", vision_model_open(&m) == VISION_ACT_OPEN);
    check("and starts in DETECT", m.mode == VISION_MODE_DETECT && m.set.mode == VISION_MODE_DETECT);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("INIT says it is starting", strcmp(t.title, "Starting") == 0 && !t.show_picture && !t.line_enabled);
    e = ev(VISION_EV_READY);
    snprintf(e.text, sizeof(e.text), "fake");
    snprintf(e.name, sizeof(e.name), "yolov8n.kmodel");
    e.w = 640;
    e.h = 360;
    e.value = 80;
    e.simulated = true;
    check("ready streams and sends the mode, the lines and the distance",
          vision_model_event(&m, &e, NULL, 1000) ==
              (VISION_ACT_STREAM | VISION_ACT_MODE | VISION_ACT_LINE | VISION_ACT_SPEED | VISION_ACT_DISTANCE | VISION_ACT_PIXELS |
               VISION_ACT_RANGE));
    check("and is LIVE with the camera's shape", m.state == VISION_LIVE && m.preview_w == 640 && m.classes == 80);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("LIVE before a picture waits for it, SIMULATED in the hint",
          strcmp(t.title, "Waiting for the picture") == 0 && strcmp(t.hint, "SIMULATED") == 0 &&
              !t.show_picture && t.line_enabled);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_FRAME }, NULL, 1100);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a frame shows the picture", t.show_picture && t.title[0] == '\0');
    check("no stall right after a frame", !vision_model_tick(&m, 1500));
    check("a stall after two silent seconds", vision_model_tick(&m, 3200) && m.stalled);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("which the status says, as a warning", strcmp(t.status, "Waiting for the camera...") == 0 && t.status_warn);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_FRAME }, NULL, 3300);
    check("a frame clears it", !m.stalled);
    {
        struct vision_session s;

        vision_session_init(&s);
        s.stats.fps_x10 = 123;
        s.stats.infer_ms = 31;
        s.stats.cpu_pct = 40;
        s.stats.rss_kb = 20480;
        check("stats without a session change nothing",
              vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_STATS }, NULL, 4000) == 0 && !m.stats_valid);
        vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_STATS }, &s, 4000);
        vision_model_text(&m, &t, buf, sizeof(buf));
        /* DETECT's line is the short one (fps, KPU, CPU); the resident
         * set is in the log, and in TRACK's line. */
        check("stats become the status line", strstr(t.status, "12.3 fps") && strstr(t.status, "KPU 31 ms") &&
                                                  strstr(t.status, "CPU 40%") && !strstr(t.status, "20 MB"));
    }

    e = ev(VISION_EV_LOST);
    vision_model_event(&m, &e, NULL, 5000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a lost camera is an error with a way back",
          m.state == VISION_ERROR && t.show_retry && strcmp(t.detail, "The camera went away") == 0);
    e = ev(VISION_EV_NOMODEL);
    snprintf(e.text, sizeof(e.text), "model file not found");
    vision_model_open(&m);
    vision_model_event(&m, &e, NULL, 6000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("no model is NO_DEVICE with the reason", m.state == VISION_NO_DEVICE && strstr(t.detail, "not found") != NULL);
    vision_model_open(&m);
    e = ev(VISION_EV_EXITED);
    e.reason = VISION_EXIT_HUNG;
    vision_model_event(&m, &e, NULL, 7000);
    check("a hung helper is 'not responding'", m.state == VISION_ERROR && strstr(m.error, "not responding") != NULL);
    vision_model_open(&m);
    e = ev(VISION_EV_ERROR);
    snprintf(e.text, sizeof(e.text), "busy the camera is in use");
    vision_model_event(&m, &e, NULL, 8000);
    check("busy is said in words", strcmp(m.error, "The camera is in use") == 0);
    vision_model_open(&m);
    snprintf(e.text, sizeof(e.text), "infer the detector failed");
    vision_model_event(&m, &e, NULL, 8100);
    check("a failed run too", strcmp(m.error, "The detector failed on a frame") == 0);
}

static void test_picker(void)
{
    struct vision_model m;
    struct vision_sheet_view v;
    struct vision_view_text t;
    char buf[256];
    bool sel = false;
    unsigned acts;
    int r;

    vision_model_init(&m);
    vision_model_open(&m);
    go_live(&m);
    vision_model_sheet(&m, &v);
    check("no sheet until asked", v.kind == VISION_SHEET_NONE && v.rows == 0);
    check("MODE opens the picker and sends nothing", vision_model_mode_button(&m) == 0 && m.sheet == VISION_SHEET_MODES);
    vision_model_sheet(&m, &v);
    check("the picker always has the five groups, in order",
          v.kind == VISION_SHEET_MODES && v.rows == 5 && strcmp(v.row[0].caption, "GENERAL") == 0 &&
              strcmp(v.row[1].caption, "ROAD") == 0 && strcmp(v.row[2].caption, "PEOPLE") == 0 &&
              strcmp(v.row[3].caption, "TEXT") == 0 && strcmp(v.row[4].caption, "TOOLS") == 0);
    check("GENERAL: DETECT (in force), TRACK, and INSTANCES dimmed",
          v.row[0].cells == 3 && strcmp(v.row[0].cell[0].text, "DETECT") == 0 && v.row[0].cell[0].selected &&
              v.row[0].cell[0].enabled && strcmp(v.row[0].cell[1].text, "TRACK") == 0 && !v.row[0].cell[1].selected &&
              v.row[0].cell[1].enabled && strcmp(v.row[0].cell[2].text, "INSTANCES") == 0 &&
              !v.row[0].cell[2].enabled && !v.row[0].cell[2].selected);
    check("ROAD: TRAFFIC, and SEGMENT dimmed", v.row[1].cells == 2 && v.row[1].cell[0].enabled &&
                                                   strcmp(v.row[1].cell[1].text, "SEGMENT") == 0 &&
                                                   !v.row[1].cell[1].enabled);
    check("PEOPLE and TEXT are there, all dimmed, before a helper says it can",
          v.row[2].cells == 2 && !v.row[2].cell[0].enabled && !v.row[2].cell[1].enabled && v.row[3].cells == 1 &&
              strcmp(v.row[3].cell[0].text, "READ") == 0 && !v.row[3].cell[0].enabled);
    check("TOOLS: COLOR, EDGE, LINE TRACE", v.row[4].cells == 3 && strcmp(v.row[4].cell[2].text, "LINE TRACE") == 0 &&
                                                v.row[4].cell[2].enabled);
    check("a dimmed mode has no code: no tap, no key", code_of(&m, "FACE", NULL) < 0 &&
                                                           code_of(&m, "RECOGNIZE", NULL) < 0 &&
                                                           code_of(&m, "READ", NULL) < 0 &&
                                                           code_of(&m, "SEGMENT", NULL) < 0 &&
                                                           code_of(&m, "INSTANCES", NULL) < 0);
    check("and the picker says what dimmed means", strcmp(v.body, VISION_PICKER_DIMMED_TEXT) == 0);
    check("a tap that names a dimmed mode all the same is refused",
          vision_model_sheet_tap(&m, 100 + VISION_MODE_FACE) == 0 && m.mode == VISION_MODE_DETECT &&
              m.sheet == VISION_SHEET_MODES);
    check("MODE again closes it", vision_model_mode_button(&m) == 0 && m.sheet == VISION_SHEET_NONE);

    /* The helper's caps decide what is offered. */
    {
        struct vision_event e = ev(VISION_EV_CAPS);

        e.value = (1 << VISION_MODE_DETECT) | (1 << VISION_MODE_TRACK) | (1 << VISION_MODE_TRAFFIC) |
                  (1 << VISION_MODE_FACE) | (1 << VISION_MODE_READ) | (1 << VISION_MODE_COLOR);
        check("caps that keep the mode in force ask for nothing", vision_model_event(&m, &e, NULL, 2000) == 0);
        vision_model_mode_button(&m);
        vision_model_sheet(&m, &v);
        check("with FACE and READ offered: PEOPLE's FACE can be chosen, RECOGNIZE stays dimmed, TEXT's READ can",
              v.rows == 5 && strcmp(v.row[2].caption, "PEOPLE") == 0 && v.row[2].cells == 2 &&
                  strcmp(v.row[2].cell[0].text, "FACE") == 0 && v.row[2].cell[0].enabled &&
                  v.row[2].cell[0].code >= 0 && !v.row[2].cell[1].enabled && v.row[2].cell[1].code < 0 &&
                  strcmp(v.row[3].caption, "TEXT") == 0 && strcmp(v.row[3].cell[0].text, "READ") == 0 &&
                  v.row[3].cell[0].enabled);
        check("TOOLS: only what is offered can be chosen", v.row[4].cells == 3 && v.row[4].cell[0].enabled &&
                                                               strcmp(v.row[4].cell[0].text, "COLOR") == 0 &&
                                                               !v.row[4].cell[1].enabled && !v.row[4].cell[2].enabled);
        check("EDGE cannot be chosen when not offered", vision_model_set_mode(&m, VISION_MODE_EDGE) == 0 &&
                                                            m.mode == VISION_MODE_DETECT);
    }
    for (r = 0; r < VISION_SHEET_ROWS; r++) {
        check("every picker row has at most three choices", v.row[r].cells <= VISION_SHEET_CELLS);
    }
    check("the picker is still open", m.sheet == VISION_SHEET_MODES);
    acts = vision_model_sheet_tap(&m, code_of(&m, "TRACK", NULL));
    check("TRACK from the picker: the mode, its line, stored; the picker closes",
          m.mode == VISION_MODE_TRACK && m.set.mode == VISION_MODE_TRACK && m.sheet == VISION_SHEET_NONE &&
              (acts & VISION_ACT_MODE) && (acts & VISION_ACT_LINE) && (acts & VISION_ACT_SAVE));
    vision_model_mode_button(&m);
    code_of(&m, "TRACK", &sel);
    check("the picker marks TRACK in force", sel);
    check("choosing the mode in force changes nothing and closes",
          vision_model_sheet_tap(&m, code_of(&m, "TRACK", NULL)) == 0 && m.sheet == VISION_SHEET_NONE);
    check("a picker code with no picker open does nothing", vision_model_sheet_tap(&m, 105) == 0 &&
                                                                m.mode == VISION_MODE_TRACK);
    vision_model_mode_button(&m);
    check("a code nobody made does nothing", vision_model_sheet_tap(&m, 9999) == 0 && m.mode == VISION_MODE_TRACK);
    vision_model_sheet_close(&m);

    /* A stored mode the helper cannot run falls back to DETECT and keeps
     * the wish. */
    {
        struct vision_settings s;
        struct vision_event e = ev(VISION_EV_CAPS);

        vision_settings_defaults(&s);
        s.mode = VISION_MODE_READ;
        vision_model_init(&m);
        vision_model_load(&m, &s);
        vision_model_open(&m);
        go_live(&m);
        e.value = (1 << VISION_MODE_DETECT) | (1 << VISION_MODE_TRACK);
        acts = vision_model_event(&m, &e, NULL, 2000);
        check("a stored READ on a helper without text runs DETECT and says so to the helper",
              m.mode == VISION_MODE_DETECT && m.set.mode == VISION_MODE_READ && (acts & VISION_ACT_MODE) &&
                  !(acts & VISION_ACT_SAVE));
        e.value |= 1 << VISION_MODE_READ;
        acts = vision_model_event(&m, &e, NULL, 2100);
        check("and READ comes back when the helper offers it", m.mode == VISION_MODE_READ && (acts & VISION_ACT_MODE));
        e.value = -1;
        vision_model_event(&m, &e, NULL, 2200);
        check("caps with bits beyond the modes are cut to the modes", m.avail == (1u << VISION_MODES) - 1u);
    }

    /* Each mode's controls and words. */
    vision_model_init(&m);
    vision_model_open(&m);
    go_live(&m);
    {
        enum vision_button order[VISION_BUTTONS];
        struct vision_session s;
        int32_t pm[4];

        vision_model_text(&m, &t, buf, sizeof(buf));
        check("DETECT: MODE and CLASSES, no lines, no ids, two status lines",
              vision_model_buttons(&m, order) == 2 && order[0] == VISION_BTN_MODE && order[1] == VISION_BTN_CLASSES &&
                  !t.lines && !t.ids && vision_model_status_lines(&m) == 2 && strcmp(t.mode_btn, "DETECT") == 0);
        check("DETECT sends no counting line", !vision_model_line_pm(&m, pm));
        vision_session_init(&s);
        s.shown_count = 3;
        s.shown[0].cls = 2;
        s.shown[1].cls = 0;
        s.shown[2].cls = 2;
        s.shown[1].id = 7;
        vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_DET }, &s, 1200);
        vision_model_text(&m, &t, buf, sizeof(buf));
        check("DETECT's counters: the objects and their classes", strcmp(t.count_a, "OBJECTS 3") == 0 &&
                                                                     strcmp(t.count_b, "CLASSES 2") == 0 &&
                                                                     m.active_tracks == 1);
        vision_model_set_mode(&m, VISION_MODE_TRACK);
        vision_model_text(&m, &t, buf, sizeof(buf));
        check("TRACK: MODE, LINE, TRAILS, RESET; ids, trails and the line",
              vision_model_buttons(&m, order) == 4 && order[1] == VISION_BTN_LINE && order[2] == VISION_BTN_TRAILS &&
                  order[3] == VISION_BTN_RESET && t.lines && t.ids && t.trails && !t.speeds &&
                  strcmp(t.trails_btn, "TRAILS: ON") == 0 && strcmp(t.count_a, "DOWN 0") == 0);
        check("TRAILS off: stored, nothing sent", vision_model_trails_next(&m) == VISION_ACT_SAVE && !m.set.track.trails &&
                                                      (vision_model_text(&m, &t, buf, sizeof(buf)), !t.trails) &&
                                                      strcmp(t.trails_btn, "TRAILS: OFF") == 0);
        vision_model_trails_next(&m);
        vision_model_set_mode(&m, VISION_MODE_TRAFFIC);
        vision_model_text(&m, &t, buf, sizeof(buf));
        check("TRAFFIC: MODE, SETUP, RESET; three status lines", vision_model_buttons(&m, order) == 3 &&
                                                                     order[1] == VISION_BTN_SETUP &&
                                                                     order[2] == VISION_BTN_RESET &&
                                                                     vision_model_status_lines(&m) == 3 && t.traffic);
        vision_model_set_mode(&m, VISION_MODE_COLOR);
        check("COLOR: MODE, SAMPLE, TOL", vision_model_buttons(&m, order) == 3 && order[1] == VISION_BTN_SAMPLE &&
                                              order[2] == VISION_BTN_TOL);
        vision_model_set_mode(&m, VISION_MODE_EDGE);
        check("EDGE: MODE, EDGE", vision_model_buttons(&m, order) == 2 && order[1] == VISION_BTN_EDGE);
        vision_model_set_mode(&m, VISION_MODE_TRACE);
        check("TRACE: MODE, TRACE", vision_model_buttons(&m, order) == 2 && order[1] == VISION_BTN_TRACE);
        check("SETUP does nothing outside TRAFFIC", vision_model_setup_button(&m) == 0 && m.sheet == VISION_SHEET_NONE);
    }
}

static void test_track_and_traffic(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_session s;
    struct vision_sheet_view v;
    char buf[256];
    int32_t pm[8];
    const char *a;
    const char *b;
    unsigned acts;
    bool sel = false;

    vision_model_init(&m);
    vision_model_open(&m);
    go_live(&m);
    vision_model_set_mode(&m, VISION_MODE_TRACK);
    check("TRACK's line is ACROSS", vision_model_line(&m) == VISION_LINE_ACROSS && vision_model_line_pm(&m, pm) &&
                                        pm[0] == 0 && pm[1] == 500 && pm[2] == 1000 && pm[3] == 500);
    vision_model_count_names(&m, &a, &b);
    check("counting DOWN and UP", strcmp(a, "DOWN") == 0 && strcmp(b, "UP") == 0);
    acts = vision_model_line_next(&m);
    check("LINE cycles to DOWN, sends it and stores it", acts == (VISION_ACT_LINE | VISION_ACT_SPEED | VISION_ACT_SAVE) &&
                                                             m.set.track.line == VISION_LINE_DOWN);
    vision_model_count_names(&m, &a, &b);
    check("counting LEFT and RIGHT", strcmp(a, "LEFT") == 0 && strcmp(b, "RIGHT") == 0 &&
                                         vision_model_line_pm(&m, pm) && pm[0] == 500 && pm[2] == 500);
    vision_model_line_next(&m);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("then OFF: the button says so, the counters count tracks", m.set.track.line == VISION_LINE_OFF &&
                                                                        strcmp(t.line_btn, "LINE: OFF") == 0 &&
                                                                        strcmp(t.count_a, "TRACKS 0") == 0);
    vision_model_line_next(&m);
    vision_session_init(&s);
    s.count_ab = 3;
    s.count_ba = 1;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_COUNT }, &s, 4100);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("counts come from the session", strcmp(t.count_a, "DOWN 3") == 0 && strcmp(t.count_b, "UP 1") == 0);
    check("RESET clears the counts and sends it, storing nothing", vision_model_reset(&m) == VISION_ACT_RESET && m.count_a == 0);
    check("TRACK has no speed lines", !vision_model_speed_pm(&m, pm));

    /* TRAFFIC keeps its own line. */
    vision_model_line_next(&m); /* TRACK: DOWN */
    vision_model_set_mode(&m, VISION_MODE_TRAFFIC);
    check("TRAFFIC's line is its own: still ACROSS while TRACK's is DOWN",
          vision_model_line(&m) == VISION_LINE_ACROSS && m.set.track.line == VISION_LINE_DOWN);
    check("SETUP opens TRAFFIC's setup", vision_model_setup_button(&m) == 0 && m.sheet == VISION_SHEET_SETUP);
    vision_model_sheet(&m, &v);
    check("the setup: DETECTION RANGE, COUNT LINE, SPEED LINES, DISTANCE, SHOW",
          v.kind == VISION_SHEET_SETUP && v.rows == 5 && strcmp(v.row[0].caption, "DETECTION RANGE") == 0 &&
              strcmp(v.row[1].caption, "COUNT LINE") == 0 && strcmp(v.row[2].caption, "SPEED LINES") == 0 &&
              strcmp(v.row[3].caption, "DISTANCE") == 0 && strcmp(v.row[4].caption, "SHOW") == 0);
    check("the range is NEAR NORMAL FAR, NORMAL in force", strcmp(v.row[0].cell[0].text, "NEAR") == 0 &&
                                                               strcmp(v.row[0].cell[2].text, "FAR") == 0 &&
                                                               v.row[0].cell[1].selected && !v.row[0].cell[2].selected);
    check("the choices in force are marked", v.row[1].cell[1].selected && !v.row[1].cell[0].selected &&
                                                 v.row[2].cell[0].selected && strcmp(v.row[3].cell[1].text, "10 m") == 0 &&
                                                 !v.row[3].cell[1].enabled);
    check("SHOW: labels, speeds and trails, all on", strcmp(v.row[4].cell[0].text, "LABELS") == 0 &&
                                                         v.row[4].cell[0].selected && v.row[4].cell[1].selected &&
                                                         v.row[4].cell[2].selected);
    acts = vision_model_sheet_tap(&m, v.row[0].cell[2].code);
    check("FAR: sent and stored", m.set.traffic.range == VISION_RANGE_FAR && acts == (VISION_ACT_RANGE | VISION_ACT_SAVE) &&
                                      strcmp(vision_model_range_word(&m), "far") == 0);
    check("FAR again: nothing", vision_model_sheet_tap(&m, v.row[0].cell[2].code) == 0);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the status leads with the range", strncmp(t.status, "FAR  ", 5) == 0);
    acts = vision_model_sheet_tap(&m, v.row[1].cell[2].code);
    check("COUNT LINE DOWN: sent and stored, TRACK's untouched, the sheet stays open",
          vision_model_line(&m) == VISION_LINE_DOWN && m.set.track.line == VISION_LINE_DOWN &&
              acts == (VISION_ACT_LINE | VISION_ACT_SPEED | VISION_ACT_SAVE) && m.sheet == VISION_SHEET_SETUP);
    acts = vision_model_sheet_tap(&m, v.row[2].cell[1].code);
    check("SPEED LINES NARROW: sent and stored", m.set.traffic.speed == VISION_SPEED_NARROW &&
                                                     acts == (VISION_ACT_SPEED | VISION_ACT_SAVE));
    check("two vertical lines at 40 % and 60 %, top to bottom like the counting line",
          vision_model_speed_pm(&m, pm) && pm[0] == 400 && pm[1] == 0 && pm[2] == 400 && pm[3] == 1000 && pm[4] == 600 &&
              pm[7] == 1000);
    vision_model_sheet_tap(&m, v.row[1].cell[0].code);
    check("the count line OFF keeps the speed lines standing", vision_model_line(&m) == VISION_LINE_OFF &&
                                                                   vision_model_speed_pm(&m, pm) && pm[0] == 400 && pm[3] == 1000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("and the counters show nothing", strcmp(t.count_a, "-") == 0 && strcmp(t.count_b, "-") == 0);
    vision_model_sheet_tap(&m, v.row[1].cell[1].code);
    vision_model_sheet_tap(&m, v.row[2].cell[2].code);
    check("ACROSS and WIDE: horizontal at 25 % and 75 %", vision_model_speed_pm(&m, pm) && pm[0] == 0 && pm[1] == 250 &&
                                                              pm[2] == 1000 && pm[5] == 750);
    acts = vision_model_sheet_tap(&m, v.row[3].cell[2].code);
    check("DISTANCE > sends and stores 15 m", vision_model_distance_cm(&m) == 1500 &&
                                                  acts == (VISION_ACT_DISTANCE | VISION_ACT_SAVE));
    vision_model_sheet_tap(&m, v.row[3].cell[0].code);
    vision_model_sheet_tap(&m, v.row[3].cell[0].code);
    check("< twice: 5 m", vision_model_distance_cm(&m) == 500);
    check("the distance itself is no button", vision_model_sheet_tap(&m, v.row[3].cell[1].code) == 0);
    check("LABELS off: stored only (the screen's own)", vision_model_sheet_tap(&m, v.row[4].cell[0].code) == VISION_ACT_SAVE &&
                                                            !m.set.traffic.labels &&
                                                            (vision_model_text(&m, &t, buf, sizeof(buf)), !t.ids) && t.speeds);
    check("SPEEDS off", vision_model_sheet_tap(&m, v.row[4].cell[1].code) == VISION_ACT_SAVE && !m.set.traffic.speeds &&
                            (vision_model_text(&m, &t, buf, sizeof(buf)), !t.speeds));
    check("TRAILS off: TRAFFIC's own, TRACK's stays", vision_model_sheet_tap(&m, v.row[4].cell[2].code) == VISION_ACT_SAVE &&
                                                          !m.set.traffic.trails && m.set.track.trails &&
                                                          (vision_model_text(&m, &t, buf, sizeof(buf)), !t.trails));
    vision_model_sheet_tap(&m, v.row[4].cell[0].code);
    vision_model_sheet_tap(&m, v.row[4].cell[1].code);
    vision_model_sheet_tap(&m, v.row[4].cell[2].code);
    {
        int i;
        int ok = 1;

        for (i = 0; i < VISION_DISTANCES; i++) {
            ok &= vision_model_distance_cm(&m) >= 100 && vision_model_distance_cm(&m) <= 5000;
            vision_model_distance_prev(&m);
        }
        check("every distance is between 1 m and 50 m, and < comes round", ok && vision_model_distance_cm(&m) == 500);
    }
    vision_model_sheet(&m, &v);
    code_of(&m, "WIDE", &sel);
    check("the sheet shows the new choices", sel && strcmp(v.row[3].cell[1].text, "5 m") == 0);
    check("SETUP again closes it", vision_model_setup_button(&m) == 0 && m.sheet == VISION_SHEET_NONE);
    check("a setup code with the setup closed does nothing", vision_model_sheet_tap(&m, 211) == 0 &&
                                                                 m.set.traffic.speed == VISION_SPEED_WIDE);

    /* The report. */
    s.traffic.total_ab = 4;
    s.traffic.total_ba = 2;
    s.traffic.cur_kmh10 = 432;
    s.traffic.last_kmh10 = 432;
    s.traffic.max_kmh10 = 510;
    s.traffic.mean_kmh10 = 400;
    s.traffic.n = 3;
    s.traffic.cls_ab[0] = 3;
    s.traffic.cls_ba[0] = 1;
    s.traffic.cls_ab[5] = 1;
    s.traffic.cls_ba[5] = 1;
    s.stats.fps_x10 = 123;
    s.stats.infer_ms = 31;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_STATS }, &s, 4900);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_TRAFFIC }, &s, 5000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the totals since RESET are the counters", m.traffic_valid && strcmp(t.count_a, "IN (DOWN) 4") == 0 &&
                                                         strcmp(t.count_b, "OUT (UP) 2") == 0);
    check("before the first recent line the status says so, with the rate",
          strstr(t.status, "FAR  12.3 fps  KPU 31 ms") && strstr(t.status, "5 min: -") &&
              strstr(t.status, "car 0  truck 0  bus 0  moto 0  bike 0  person 0"));
    s.recent.window_s = 300;
    s.recent.crossed = 5;
    s.recent.ab = 3;
    s.recent.ba = 2;
    s.recent.cls[0] = 4;
    s.recent.cls[5] = 1;
    s.recent.speeds = 3;
    s.recent.mean_kmh10 = 432;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_RECENT }, &s, 5100);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the last five minutes: crossings each way, their mean speed and how many, by class",
          m.recent_valid && strstr(t.status, "5 min: 5  IN 3  OUT 2  avg 43.2 km/h (3)") &&
              strstr(t.status, "car 4  truck 0  bus 0  moto 0  bike 0  person 1"));
    s.recent.speeds = 0;
    s.recent.mean_kmh10 = 0;
    s.recent.saturated = true;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_RECENT }, &s, 5200);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("no speed yet, with the distance; a window that overflowed says it holds the latest only",
          strstr(t.status, "5 min: 5  IN 3  OUT 2 (latest only)  no speed yet (5 m)") != NULL);
    vision_model_sheet_tap(&m, (vision_model_setup_button(&m), v.row[2].cell[0].code));
    vision_model_setup_button(&m);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("speed lines off: no speed words at all", strstr(t.status, "speed") == NULL && strstr(t.status, "km/h") == NULL);
    check("RESET in TRAFFIC clears the report and the window", vision_model_reset(&m) == VISION_ACT_RESET &&
                                                                   m.traffic.total_ab == 0 && !m.recent_valid);

    /* An error closes the sheet; Try again keeps every choice. */
    vision_model_setup_button(&m);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_LOST }, NULL, 6000);
    vision_model_sheet(&m, &v);
    check("an error closes the sheet", m.sheet == VISION_SHEET_NONE && v.kind == VISION_SHEET_NONE);
    {
        struct vision_settings before = m.set;

        check("Try again keeps every setting and opens again", vision_model_open(&m) == VISION_ACT_OPEN &&
                                                                   m.state == VISION_INIT &&
                                                                   memcmp(&before, &m.set, sizeof(before)) == 0 &&
                                                                   m.mode == VISION_MODE_TRAFFIC);
    }
    check("a tap while not live changes the choice, stores it and sends nothing",
          vision_model_speed_next(&m) == VISION_ACT_SAVE && vision_model_distance_next(&m) == VISION_ACT_SAVE &&
              vision_model_line_next(&m) == VISION_ACT_SAVE);
}

static void test_tools(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_session s;
    char buf[256];

    vision_model_init(&m);
    vision_model_open(&m);
    go_live(&m);
    vision_session_init(&s);
    check("COLOR from DETECT sends the mode and the pixel settings",
          vision_model_set_mode(&m, VISION_MODE_COLOR) ==
                  (VISION_ACT_MODE | VISION_ACT_LINE | VISION_ACT_SPEED | VISION_ACT_DISTANCE | VISION_ACT_PIXELS |
                   VISION_ACT_RANGE | VISION_ACT_SAVE) &&
              vision_model_pixel_mode(&m) && strcmp(vision_model_mode_word(&m), "color") == 0);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("COLOR: the picture takes taps; no lines; no reading yet",
          strcmp(t.mode_btn, "COLOR") == 0 && t.picture_tap && !t.lines && !t.traffic && strcmp(t.count_a, "-") == 0 &&
              strcmp(t.tol_btn, "TOL: MED") == 0 && vision_model_tol(&m) == 96 && vision_model_status_lines(&m) == 2 &&
              !t.show_probe);
    check("it says it is reading, and how to move the square", strstr(t.status, "Reading the colour in the square") &&
                                                                    strstr(t.status, "Tap moves the square"));
    check("MATCH has nothing to match before a reading", strcmp(t.match_btn, "MATCH") == 0 && !t.match_enabled &&
                                                             vision_model_match_button(&m) == 0 && !m.have_target);
    vision_model_mode_button(&m);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("with the picker open a tap on the picture picks nothing", !t.picture_tap);
    vision_model_sheet_close(&m);
    /* The reading: red, 82 % of the square, steady. */
    s.pixels.swatch.r = 200;
    s.pixels.swatch.g = 30;
    s.pixels.swatch.b = 30;
    s.pixels.swatch.name = VISION_SWATCH_RED;
    s.pixels.swatch.first = VISION_SWATCH_RED;
    s.pixels.swatch.second = VISION_SWATCH_WHITE;
    s.pixels.swatch.share_pm = 820;
    s.pixels.swatch.steady = 5;
    s.pixels.swatch.x = 200;
    s.pixels.swatch.y = 300;
    s.pixels.swatch.half = 22;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_SWATCH }, &s, 5900);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a reading: the name in the counter, colour and share in the status",
          strcmp(t.count_a, "RED") == 0 && strstr(t.status, "red  #C81E1E  82% of the square") &&
              !strstr(t.status, "settling"));
    check("the square and its swatch on the picture", t.show_probe && t.probe_x == 200 && t.probe_y == 300 &&
                                                          t.probe_half == 22 && t.swatch[0] == 200 && t.swatch[1] == 30);
    s.pixels.swatch.steady = 0;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_SWATCH }, &s, 5910);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a name just changed says it is settling", strstr(t.status, "(settling)") != NULL);
    s.pixels.swatch.name = VISION_SWATCH_MIXED;
    s.pixels.swatch.share_pm = 480;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_SWATCH }, &s, 5920);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("mixed names its two largest", strcmp(t.count_a, "MIXED") == 0 &&
                                             strstr(t.status, "mixed: red 48% and white") != NULL);
    s.pixels.swatch.name = VISION_SWATCH_DARK;
    s.pixels.swatch.first = VISION_SWATCH_DARK;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_SWATCH }, &s, 5930);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("dark is not called black for sure", strcmp(t.count_a, "DARK") == 0 &&
                                                   strstr(t.status, "black, or too little light to tell") != NULL);
    s.pixels.swatch.name = VISION_SWATCH_RED;
    s.pixels.swatch.first = VISION_SWATCH_RED;
    s.pixels.swatch.steady = 5;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_SWATCH }, &s, 5940);
    check("a tap moves the square there", vision_model_probe_at(&m, 10, 20) == VISION_ACT_PROBE && m.probe_x == 10 &&
                                              m.probe_y == 20 && !m.swatch_valid);
    check("a point off the picture does not", vision_model_probe_at(&m, -1, 20) == 0);
    check("the centre again", vision_model_probe_centre(&m) == VISION_ACT_PROBE && m.probe_x == -1);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_SWATCH }, &s, 5950);
    check("MATCH takes the colour read as the target", vision_model_match_button(&m) == VISION_ACT_TARGET &&
                                                           m.have_target && m.target[0] == 200 && m.target[1] == 30);
    check("the old SAMPLE request still works for the helper's own sample",
          vision_model_sample_middle(&m, 400, 600) == VISION_ACT_SAMPLE && m.sample_x == 200 && m.sample_y == 300);
    check("TOL cycles, sends and stores", vision_model_tol_next(&m) == (VISION_ACT_PIXELS | VISION_ACT_SAVE) &&
                                              vision_model_tol(&m) == 160);
    vision_model_tol_next(&m);
    check("round to LOW", vision_model_tol(&m) == 48);
    s.pixels.color.r = 200;
    s.pixels.color.g = 30;
    s.pixels.color.b = 30;
    s.pixels.color.matched_pm = 123;
    s.pixels.color.cx = 150;
    s.pixels.color.cy = 80;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_COLOR }, &s, 6000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a match report is the second line, the counter and the mark",
          m.have_target && strstr(t.status, "\nMATCH #C81E1E: 12.3% of the picture") &&
              strcmp(t.count_b, "MATCH 12.3%") == 0 && t.show_mark && t.mark_x == 150 && t.mark_y == 80 &&
              strcmp(t.match_btn, "CLEAR") == 0 && t.match_enabled);
    {
        /* Unit A, 2026-10-26: with the frame rate in front the line wrapped
         * on the panel and lost its end. One panel line is about 45
         * characters at the body size; the stats must not lead it. */
        const char *l2 = strchr(t.status, '\n');

        m.stats = (struct vision_stats) { .fps_x10 = 99, .post_ms = 6 };
        m.stats_valid = true;
        vision_model_text(&m, &t, buf, sizeof(buf));
        l2 = strchr(t.status, '\n');
        check("the MATCH line fits one panel line, with no frame rate in front",
              l2 && strncmp(l2 + 1, "MATCH #", 7) == 0 && strlen(l2 + 1) <= 40);
        m.stats_valid = false;
    }
    check("CLEAR stops matching, and a late report brings nothing back",
          vision_model_match_button(&m) == VISION_ACT_TARGET && !m.have_target &&
              (vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_COLOR }, &s, 6010),
               vision_model_text(&m, &t, buf, sizeof(buf)), !m.have_target && !t.show_mark &&
                                                                strcmp(t.count_b, "-") == 0));
    s.pixels.swatch.r = 10;
    s.pixels.swatch.g = 200;
    s.pixels.swatch.b = 10;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_SWATCH }, &s, 6020);
    vision_model_match_button(&m);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_COLOR }, &s, 6030);
    check("a late report of the earlier target is not taken for the new one",
          m.have_target && m.target[1] == 200 && !m.color_valid);
    vision_model_set_mode(&m, VISION_MODE_EDGE);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("EDGE: soft; no taps, no mark", strcmp(t.edge_btn, "EDGE: SOFT") == 0 && !t.picture_tap && !t.show_mark &&
                                              vision_model_edge_threshold(&m) == 0 && strstr(t.status, "Finding edges") != NULL);
    check("EDGE hard sends the threshold and stores it", vision_model_edge_next(&m) == (VISION_ACT_PIXELS | VISION_ACT_SAVE) &&
                                                             m.set.edge.hard &&
                                                             vision_model_edge_threshold(&m) == VISION_EDGE_HARD_THRESHOLD);
    s.pixels.edge_pm = 81;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_EDGE }, &s, 6100);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the edge share is the status", strstr(t.status, "edges 8.1%") && strstr(t.status, "hard"));
    vision_model_set_mode(&m, VISION_MODE_TRACE);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("TRACE: LINE: DARK", strcmp(t.trace_btn, "LINE: DARK") == 0 && strcmp(t.mode_btn, "LINE TRACE") == 0 &&
                                   strstr(t.status, "Looking for a dark line") != NULL);
    check("TRACE: two status lines, nothing drawn yet", vision_model_status_lines(&m) == 2 && !t.show_trace);
    s.pixels.trace.found = true;
    s.pixels.trace.offset_pm = -120;
    s.pixels.trace.slope_pm = 450;
    s.pixels.trace.rows = 300;
    s.pixels.trace.x0 = 100;
    s.pixels.trace.y0 = 20;
    s.pixels.trace.x1 = 180;
    s.pixels.trace.y1 = 590;
    s.pixels.trace.lost_ms = 0;
    s.pixels.trace.candidates = 320;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_TRACE }, &s, 6200);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a line is said as followed, with its rows", strstr(t.status, "Following a dark line, 300 rows") != NULL &&
                                                           !t.status_warn);
    check("and in the counters", strcmp(t.count_a, "LEFT 12%") == 0 && strcmp(t.count_b, "LEAN R 45%") == 0);
    check("and drawn from end to end", t.show_trace && t.trace[0] == 100 && t.trace[1] == 20 && t.trace[2] == 180 &&
                                           t.trace[3] == 590);
    s.pixels.trace.offset_pm = 20;
    s.pixels.trace.slope_pm = -10;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_TRACE }, &s, 6210);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("near the middle is CENTRE and STRAIGHT", strcmp(t.count_a, "CENTRE") == 0 &&
                                                        strcmp(t.count_b, "STRAIGHT") == 0);
    s.pixels.trace.found = false;
    s.pixels.trace.lost_ms = 1450;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_TRACE }, &s, 6250);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a line lost is said lost, as a warning, and nothing stale is drawn",
          !t.show_trace && t.status_warn && strstr(t.status, "Line lost 1.4 s ago") &&
              strcmp(t.count_a, "LOST") == 0 && strcmp(t.count_b, "1.4 s") == 0);
    check("LINE: LIGHT sends, stores, and forgets the last answer",
          vision_model_trace_next(&m) == (VISION_ACT_PIXELS | VISION_ACT_SAVE) && !m.set.trace.dark && !m.trace_valid);
    s.pixels.trace.found = false;
    s.pixels.trace.rows = 3;
    s.pixels.trace.lost_ms = -1;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_TRACE }, &s, 6300);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("no line yet is said too, without a warning", strstr(t.status, "No light line found yet") != NULL &&
                                                            !t.status_warn && strcmp(t.count_a, "NO LINE") == 0);
    check("the class names", strcmp(vision_model_traffic_name(3), "moto") == 0 && strcmp(vision_model_traffic_name(6), "?") == 0);
}

static int inside(const struct vision_rect *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    return r->x >= x0 && r->y >= y0 && r->x + r->w <= x1 && r->y + r->h <= y1;
}

static int overlap(const struct vision_rect *a, const struct vision_rect *b)
{
    return a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h;
}

/* The sheet on the picture of a shape: every row, inside the panel,
 * usable, apart. */
static void sheet_on(const char *what, const struct vision_rect *pic, int rows, const int cells[])
{
    struct vision_sheet_layout sl;
    const struct vision_rect *all[1 + VISION_SHEET_ROWS_MAX * (1 + VISION_SHEET_CELLS_MAX)];
    int n = 0;
    int ok = 1;
    int r;
    int c;
    int i;
    int j;
    char name[160];

    snprintf(name, sizeof(name), "%s: a sheet of %d rows fits the picture", what, rows);
    check(name, vision_layout_sheet(&sl, pic->w, pic->h, rows, cells) == 0);
    all[n++] = &sl.title;
    for (r = 0; r < rows; r++) {
        all[n++] = &sl.caption[r];
        for (c = 0; c < cells[r]; c++) {
            all[n++] = &sl.cell[r][c];
            ok &= sl.cell[r][c].h >= TOUCH_MIN && sl.cell[r][c].w >= 100;
        }
    }
    snprintf(name, sizeof(name), "%s: the sheet's choices are usable targets", what);
    check(name, ok);
    ok = 1;
    for (i = 0; i < n; i++) {
        ok &= inside(all[i], 0, 0, pic->w, pic->h);
        for (j = i + 1; j < n; j++) {
            ok &= !overlap(all[i], all[j]);
        }
    }
    snprintf(name, sizeof(name), "%s: the sheet stays on the picture and nothing overlaps", what);
    check(name, ok);
}

static void shape(const char *what, int32_t w, int32_t h, int32_t il, int32_t it, int32_t ir,
                  int32_t ib, uint32_t fw, uint32_t fh, bool wide, int buttons, bool one_row, int status_lines)
{
    struct vision_layout l;
    const struct vision_rect *all[3 + VISION_LAYOUT_BUTTONS];
    int count = 3 + buttons;
    char name[160];
    int ok = 1;
    int i;
    int j;
    int64_t err;

    snprintf(name, sizeof(name), "%s: lays out", what);
    check(name, vision_layout_compute(&l, w, h, il, it, ir, ib, fw, fh, buttons, one_row, status_lines) == 0);
    snprintf(name, sizeof(name), "%s: the shape is %s", what, wide ? "wide" : "tall");
    check(name, l.wide == wide && l.buttons == buttons);
    all[0] = &l.picture;
    all[1] = &l.status;
    all[2] = &l.mode;
    for (i = 0; i < buttons; i++) {
        all[3 + i] = &l.btn[i];
    }
    for (i = 0; i < count; i++) {
        ok &= inside(all[i], il, it, w - ir, h - ib);
    }
    snprintf(name, sizeof(name), "%s: everything inside the safe box", what);
    check(name, ok);
    ok = l.mode.h >= TOUCH_MIN && l.mode.w >= VISION_MODE_W;
    for (i = 0; i < buttons; i++) {
        ok &= l.btn[i].h >= TOUCH_MIN && l.btn[i].w >= 100;
    }
    snprintf(name, sizeof(name), "%s: the mode switcher and the buttons are usable targets", what);
    check(name, ok);
    ok = 1;
    for (i = 0; i < count; i++) {
        for (j = i + 1; j < count; j++) {
            ok &= !overlap(all[i], all[j]);
        }
    }
    snprintf(name, sizeof(name), "%s: nothing overlaps", what);
    check(name, ok);
    snprintf(name, sizeof(name), "%s: the status holds its lines", what);
    check(name, l.status.h >= status_lines * VISION_STATUS_H);
    if (one_row && buttons > 1 && l.btn[buttons - 1].y == l.btn[0].y) {
        ok = 1;
        for (i = 1; i < buttons; i++) {
            ok &= l.btn[i].y == l.btn[0].y && l.btn[i].w == l.btn[0].w && l.btn[i].x > l.btn[i - 1].x;
        }
        snprintf(name, sizeof(name), "%s: a selector's parts are one row of equal parts", what);
        check(name, ok);
    }
    if (!wide) {
        /* The controls are at the foot, under the status, the switcher first. */
        snprintf(name, sizeof(name), "%s: picture, status, then the switcher and the buttons", what);
        check(name, l.status.y >= l.picture.y + l.picture.h && l.mode.y >= l.status.y + l.status.h &&
                        l.btn[0].y >= l.mode.y && l.mode.x <= l.btn[0].x);
    } else {
        ok = l.mode.x >= l.picture.x + l.picture.w && l.status.y >= l.mode.y + l.mode.h;
        for (i = 0; i < buttons; i++) {
            ok &= l.btn[i].y >= l.status.y + l.status.h && l.btn[i].x >= l.picture.x + l.picture.w;
        }
        snprintf(name, sizeof(name), "%s: a column beside the picture: the switcher, the status, the buttons", what);
        check(name, ok);
        snprintf(name, sizeof(name), "%s: the buttons stand at the column's foot", what);
        check(name, l.btn[buttons - 1].y + l.btn[buttons - 1].h == h - ib);
    }
    err = (int64_t)l.picture.w * fh - (int64_t)l.picture.h * fw;
    snprintf(name, sizeof(name), "%s: the picture has the frame's shape (%dx%d)", what, (int)l.picture.w,
             (int)l.picture.h);
    check(name, (err < 0 ? -err : err) <= (int64_t)(fw > fh ? fw : fh) && l.picture.w <= VISION_PICTURE_MAX &&
                    l.picture.h <= VISION_PICTURE_MAX);
    snprintf(name, sizeof(name), "%s: the picture takes most of the body", what);
    check(name, (int64_t)l.picture.w * l.picture.h * 2 > (int64_t)w * h);
    {
        /* The largest sheets there are: the full picker, and five rows of
         * three. */
        const int picker[5] = { 3, 2, 2, 1, 3 };
        const int full[5] = { 3, 3, 3, 3, 3 };

        sheet_on(what, &l.picture, 5, picker);
        sheet_on(what, &l.picture, 5, full);
    }
    {
        /* CLASSES: one row of < > DONE, and room under it for a page of
         * names (four lines of the secondary text at least). */
        const int nav[1] = { 3 };
        struct vision_sheet_layout sl;

        sheet_on(what, &l.picture, 1, nav);
        vision_layout_sheet(&sl, l.picture.w, l.picture.h, 1, nav);
        snprintf(name, sizeof(name), "%s: the CLASSES page has room under its row (%d px)", what, (int)sl.body.h);
        check(name, sl.body.h >= 4 * VISION_SHEET_CAPTION_H && sl.body.y >= sl.cell[0][0].y + sl.cell[0][0].h &&
                        inside(&sl.body, 0, 0, l.picture.w, l.picture.h));
    }
}

static void test_layout(void)
{
    struct vision_layout l;
    struct vision_sheet_layout sl;
    const int one[1] = { 1 };
    const int bad[2] = { 1, 4 };

    /* The reference panel's bodies under the NONE chrome (as Camera: 528 x
     * 1116 portrait, 1192 x 452 landscape), with the corner clearance, in
     * every mode's count of its own buttons (the mode switcher is not one)
     * and status lines; SEGMENT's are a selector. */
    shape("portrait DETECT", 528, 1116, 0, 0, 0, 30, 360, 640, false, 1, false, 2);
    shape("landscape DETECT", 1192, 452, 30, 0, 30, 0, 640, 360, true, 1, false, 2);
    shape("portrait TRACK", 528, 1116, 0, 0, 0, 30, 360, 640, false, 3, false, 1);
    shape("landscape TRACK", 1192, 452, 30, 0, 30, 0, 640, 360, true, 3, false, 1);
    shape("portrait TRAFFIC", 528, 1116, 0, 0, 0, 30, 360, 640, false, 2, false, 3);
    shape("landscape TRAFFIC", 1192, 452, 30, 0, 30, 0, 640, 360, true, 2, false, 3);
    shape("portrait DETECT A/B", 528, 1116, 0, 0, 0, 30, 360, 640, false, 2, false, 2);
    shape("landscape DETECT A/B", 1192, 452, 30, 0, 30, 0, 640, 360, true, 2, false, 2);
    shape("portrait TRACK A/B", 528, 1116, 0, 0, 0, 30, 360, 640, false, 4, false, 1);
    shape("landscape TRACK A/B", 1192, 452, 30, 0, 30, 0, 640, 360, true, 4, false, 1);
    shape("portrait TRAFFIC A/B", 528, 1116, 0, 0, 0, 30, 360, 640, false, 3, false, 3);
    shape("landscape TRAFFIC A/B", 1192, 452, 30, 0, 30, 0, 640, 360, true, 3, false, 3);
    shape("portrait EDGE", 528, 1116, 0, 0, 0, 30, 360, 640, false, 1, false, 1);
    shape("landscape EDGE", 1192, 452, 30, 0, 30, 0, 640, 360, true, 1, false, 1);
    shape("portrait COLOR", 528, 1116, 0, 0, 0, 30, 360, 640, false, 2, false, 2);
    shape("landscape COLOR", 1192, 452, 30, 0, 30, 0, 640, 360, true, 2, false, 2);
    shape("portrait TRACE", 528, 1116, 0, 0, 0, 30, 360, 640, false, 1, false, 2);
    shape("landscape TRACE", 1192, 452, 30, 0, 30, 0, 640, 360, true, 1, false, 2);
    shape("portrait SEGMENT", 528, 1116, 0, 0, 0, 30, 360, 640, false, 3, true, 2);
    shape("landscape SEGMENT", 1192, 452, 30, 0, 30, 0, 640, 360, true, 3, true, 2);
    shape("portrait SEGMENT, no detector", 528, 1116, 0, 0, 0, 30, 360, 640, false, 3, true, 3);
    shape("landscape SEGMENT, no detector", 1192, 452, 30, 0, 30, 0, 640, 360, true, 3, true, 3);
    shape("portrait RECOGNIZE", 528, 1116, 0, 0, 0, 30, 360, 640, false, 2, false, 2);
    shape("landscape RECOGNIZE", 1192, 452, 30, 0, 30, 0, 640, 360, true, 2, false, 2);
    shape("portrait READ", 528, 1116, 0, 0, 0, 30, 360, 640, false, 1, false, 3);
    shape("landscape READ", 1192, 452, 30, 0, 30, 0, 640, 360, true, 1, false, 3);
    shape("portrait COLOR, no detector", 528, 1116, 0, 0, 0, 30, 360, 640, false, 2, false, 3);
    shape("landscape COLOR, no detector", 1192, 452, 30, 0, 30, 0, 640, 360, true, 2, false, 3);
    shape("portrait TRAFFIC A/B, no detector", 528, 1116, 0, 0, 0, 30, 360, 640, false, 3, false, 4);
    shape("landscape TRAFFIC A/B, no detector", 1192, 452, 30, 0, 30, 0, 640, 360, true, 3, false, 4);
    /* The picture got the room the counters' row had: on the panel DETECT's
     * is at least 520 px wide held upright (it was 500). */
    vision_layout_compute(&l, 528, 1116, 0, 0, 0, 30, 360, 640, 1, false, 2);
    check("portrait DETECT: the picture is at least 520 px wide", l.picture.w >= 520);
    check("one or two buttons stand beside the switcher", l.btn[0].y == l.mode.y && l.mode.w == VISION_MODE_W);
    vision_layout_compute(&l, 528, 1116, 0, 0, 0, 30, 360, 640, 3, true, 2);
    check("so do a selector's three parts", l.btn[2].y == l.mode.y && l.mode.w == VISION_MODE_W);
    /* Wide, the selector keeps one row where the column gives each part
     * VISION_BTN_MIN_W (the panel's body without the corner clearance, as the
     * shell lays Vision out), and falls back to the grid where it does not. */
    vision_layout_compute(&l, 1192, 452, 0, 0, 0, 0, 640, 360, 3, true, 2);
    check("landscape: a selector's three parts share the column's foot",
          l.btn[0].y == l.btn[2].y && l.btn[0].w >= VISION_BTN_MIN_W && l.btn[2].x + l.btn[2].w <= 1192);
    vision_layout_compute(&l, 1192, 452, 30, 0, 30, 0, 640, 360, 3, true, 2);
    check("in a column too narrow for three they are two and one, never narrower than a button",
          l.btn[0].y == l.btn[1].y && l.btn[2].y > l.btn[0].y && l.btn[0].w >= VISION_BTN_MIN_W);
    vision_layout_compute(&l, 528, 1116, 0, 0, 0, 30, 360, 640, 3, false, 1);
    check("three buttons with names of their own get a row under a full-width switcher",
          l.btn[0].y > l.mode.y && l.mode.w == 528 && l.btn[2].y == l.btn[0].y);
    vision_layout_compute(&l, 528, 1116, 0, 0, 0, 30, 360, 640, 4, false, 1);
    check("four make two rows of two", l.btn[1].y == l.btn[0].y && l.btn[2].y > l.btn[0].y && l.btn[3].y == l.btn[2].y);
    check("a body too small is refused", vision_layout_compute(&l, 200, 150, 0, 0, 0, 0, 640, 360, 3, false, 1) == -1);
    check("a frame with no size is refused",
          vision_layout_compute(&l, 528, 1116, 0, 0, 0, 0, 0, 360, 3, false, 1) == -1);
    check("too many buttons or status lines are refused",
          vision_layout_compute(&l, 528, 1116, 0, 0, 0, 0, 360, 640, 5, false, 1) == -1 &&
              vision_layout_compute(&l, 528, 1116, 0, 0, 0, 0, 360, 640, 3, false, 5) == -1 &&
              vision_layout_compute(&l, 528, 1116, 0, 0, 0, 0, 360, 640, 0, false, 1) == -1);
    vision_layout_compute(&l, 1192, 452, 30, 0, 30, 0, 640, 360, 3, false, 3);
    check("on the landscape picture captions stand beside the choices",
          vision_layout_sheet(&sl, l.picture.w, l.picture.h, 1, one) == 0 && sl.side_by_side);
    vision_layout_compute(&l, 528, 1116, 0, 0, 0, 30, 360, 640, 3, false, 3);
    check("on the portrait picture above them", vision_layout_sheet(&sl, l.picture.w, l.picture.h, 1, one) == 0 &&
                                                   !sl.side_by_side && sl.cell[0][0].y > sl.caption[0].y);
    check("a sheet that cannot fit is refused", vision_layout_sheet(&sl, 400, 200, 5, (int[]) { 1, 1, 1, 1, 1 }) == -1);
    check("a row of four is refused", vision_layout_sheet(&sl, 800, 450, 2, bad) == -1);
    check("no rows, or six, are refused", vision_layout_sheet(&sl, 800, 450, 0, one) == -1 &&
                                              vision_layout_sheet(&sl, 800, 450, 6, (int[]) { 1, 1, 1, 1, 1, 1 }) == -1);
}

static void test_read(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_session s;
    struct vision_event e = ev(VISION_EV_CAPS);
    enum vision_button order[VISION_BUTTONS];
    char buf[256];
    char a[32];

    vision_model_init(&m);
    vision_model_open(&m);
    go_live(&m);
    e.value = (1 << VISION_MODE_DETECT) | (1 << VISION_MODE_READ);
    vision_model_event(&m, &e, NULL, 1200);
    check("READ is chosen from TEXT when offered", (vision_model_set_mode(&m, VISION_MODE_READ) & VISION_ACT_MODE) &&
                                                        m.mode == VISION_MODE_READ &&
                                                        strcmp(vision_model_mode_word(&m), "read") == 0);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("READ: MODE and HOLD; three status lines; text boxes, no ids, no lines",
          vision_model_buttons(&m, order) == 2 && order[1] == VISION_BTN_HOLD && vision_model_status_lines(&m) == 3 &&
              t.read && !t.ids && !t.lines && strcmp(t.hold_btn, "HOLD") == 0 && strstr(t.status, "Reading") != NULL);
    vision_session_init(&s);
    s.text.n = 2;
    s.text.line[0].conf = 990;
    snprintf(s.text.line[0].text, sizeof(s.text.line[0].text), "EXIT12");
    s.text.line[1].conf = 950;
    snprintf(s.text.line[1].text, sizeof(s.text.line[1].text), "\xe5\x85\xb6" "AB");
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_TEXT }, &s, 1300);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("what was read is the status, line after line, other scripts as ?", strstr(t.status, "EXIT12  |  ?AB") != NULL);
    check("the counters: the lines and how sure", strcmp(t.count_a, "LINES 2") == 0 && strcmp(t.count_b, "SURE 97%") == 0);
    check("HOLD holds, and is the primary button", vision_model_hold_next(&m) == 0 && m.hold &&
                                                       (vision_model_text(&m, &t, buf, sizeof(buf)), t.hold) &&
                                                       strcmp(t.hold_btn, "HELD") == 0);
    snprintf(s.text.line[0].text, sizeof(s.text.line[0].text), "OTHER");
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_TEXT }, &s, 1400);
    check("a new read does not replace a held one", strcmp(m.text.line[0].text, "EXIT12") == 0);
    vision_model_hold_next(&m);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_TEXT }, &s, 1500);
    check("let go, it follows the picture again", !m.hold && strcmp(m.text.line[0].text, "OTHER") == 0);
    s.text.n = 0;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_TEXT }, &s, 1600);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("nothing read says where to point", strstr(t.status, "No text found") != NULL && strcmp(t.count_a, "LINES 0") == 0);
    e = ev(VISION_EV_READFAIL);
    snprintf(e.text, sizeof(e.text), "the text models and the dictionary do not fit together");
    vision_model_event(&m, &e, NULL, 1700);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a read that cannot be done is a warning with why", t.status_warn && strstr(t.status, "Cannot read") &&
                                                                  strstr(t.status, "do not fit"));
    vision_model_set_mode(&m, VISION_MODE_DETECT);
    check("leaving READ forgets its read and its trouble; HOLD then does nothing",
          vision_model_hold_next(&m) == 0 && !m.hold && !m.text_valid && m.readfail[0] == '\0');
    vision_model_text_ascii("a\x01" "b\xc3\xa6" "c\xe2\x82\xac" "d\xf0\x9f\x98\x80", a, sizeof(a));
    check("the ASCII view: controls and every multi-byte character as one ?", strcmp(a, "a?b?c?d?") == 0);
    vision_model_text_ascii("ABCDEFGH", a, 5);
    check("and cut to the room", strcmp(a, "ABCD") == 0);
}

static struct vision_shown shown(uint32_t id, int32_t x, int32_t y);

static void test_recognize(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_session s;
    struct vision_event e = ev(VISION_EV_CAPS);
    enum vision_button order[VISION_BUTTONS];
    char buf[256];
    char label[32];

    vision_model_init(&m);
    vision_model_open(&m);
    go_live(&m);
    e.value = (1 << VISION_MODE_DETECT) | (1 << VISION_MODE_FACE) | (1 << VISION_MODE_RECOGNIZE);
    vision_model_event(&m, &e, NULL, 1200);
    check("RECOGNIZE is chosen from PEOPLE when offered",
          (vision_model_set_mode(&m, VISION_MODE_RECOGNIZE) & VISION_ACT_MODE) && m.mode == VISION_MODE_RECOGNIZE &&
              strcmp(vision_model_mode_word(&m), "recognize") == 0);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("RECOGNIZE: MODE, ENROL and FORGET; two status lines; faces with ids",
          vision_model_buttons(&m, order) == 3 && order[1] == VISION_BTN_ENROL && order[2] == VISION_BTN_FORGET &&
              vision_model_status_lines(&m) == 2 && t.recog && t.faces && t.ids && !t.lines);
    e = ev(VISION_EV_OWNER);
    e.value = 0;
    vision_model_event(&m, &e, NULL, 1250);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("no owner: the status says how to enrol, FORGET has nothing to forget",
          strstr(t.status, "No owner yet") && strcmp(t.count_b, "NO OWNER") == 0 && !t.forget_enabled &&
              vision_model_forget_button(&m) == 0);
    check("ENROL asks the helper to enrol", vision_model_enrol_button(&m) == VISION_ACT_ENROL && m.enrolling);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("and becomes STOP", strcmp(t.enrol_btn, "STOP") == 0);
    e = ev(VISION_EV_ENROL);
    e.w = 2;
    e.h = 5;
    vision_model_event(&m, &e, NULL, 1300);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the views taken", strstr(t.status, "view 2 of 5") && strcmp(t.count_b, "VIEW 2/5") == 0);
    e = ev(VISION_EV_OWNER);
    e.value = 1;
    e.w = 5;
    vision_model_event(&m, &e, NULL, 1400);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the owner said: enrolment over, the owner kept", !m.enrolling && strstr(t.status, "Owner enrolled (5") &&
                                                               strcmp(t.enrol_btn, "ENROL") == 0 && t.forget_enabled);
    vision_session_init(&s);
    s.shown[0] = shown(3, 10, 10);
    s.shown[1] = shown(4, 60, 10);
    s.shown_count = 2;
    s.who.faces = 2;
    s.who.n = 2;
    s.who.t[0].id = 3;
    s.who.t[0].score = 912;
    s.who.t[0].owner = true;
    s.who.t[1].id = 4;
    s.who.t[1].score = 534;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_DET }, &s, 1500);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_WHO }, &s, 1500);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the owner here", strcmp(t.count_a, "FACES 2") == 0 && strcmp(t.count_b, "OWNER: HERE") == 0);
    vision_model_who_label(&m, 3, label, sizeof(label));
    check("the owner's box says OWNER and the score", strcmp(label, "OWNER 91%") == 0);
    vision_model_who_label(&m, 4, label, sizeof(label));
    check("the other's says unknown", strcmp(label, "unknown 53%") == 0);
    vision_model_who_label(&m, 9, label, sizeof(label));
    check("one not yet compared says face", strcmp(label, "face") == 0);
    s.who.n = 1;
    s.who.t[0] = s.who.t[1];
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_WHO }, &s, 1600);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the owner gone: OWNER -", strcmp(t.count_b, "OWNER: -") == 0);

    check("FORGET asks first", vision_model_forget_button(&m) == 0 && m.forget_armed && m.have_owner &&
                                   (vision_model_text(&m, &t, buf, sizeof(buf)), strcmp(t.forget_btn, "SURE?") == 0) &&
                                   strstr(t.status, "forget the owner") != NULL);
    vision_model_tick(&m, 2000);
    vision_model_tick(&m, 2000 + VISION_FORGET_ARM_MS);
    check("and lets go after a while", !m.forget_armed);
    vision_model_forget_button(&m);
    check("SURE? forgets", vision_model_forget_button(&m) == VISION_ACT_FORGET && !m.have_owner && !m.forget_armed);
    vision_model_who_label(&m, 3, label, sizeof(label));
    check("and no box says OWNER any more", strcmp(label, "face") == 0);
    e = ev(VISION_EV_ENROLFAIL);
    snprintf(e.text, sizeof(e.text), "no single face held still long enough");
    vision_model_event(&m, &e, NULL, 1700);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a failed enrolment is a warning with why", t.status_warn && strstr(t.status, "Could not enrol"));
    e = ev(VISION_EV_RECOGFAIL);
    snprintf(e.text, sizeof(e.text), "the face embedding model is not there");
    vision_model_event(&m, &e, NULL, 1800);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("models that cannot run are a warning with why", t.status_warn && strstr(t.status, "Cannot recognise"));
    vision_model_set_mode(&m, VISION_MODE_FACE);
    check("leaving RECOGNIZE forgets its scores and trouble; ENROL then does nothing",
          !m.who_valid && m.recogfail[0] == '\0' && vision_model_enrol_button(&m) == 0);
}

static void test_face(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_session s;
    struct vision_event e = ev(VISION_EV_CAPS);
    enum vision_button order[VISION_BUTTONS];
    char buf[256];

    vision_model_init(&m);
    vision_model_open(&m);
    go_live(&m);
    e.value = (1 << VISION_MODE_DETECT) | (1 << VISION_MODE_READ);
    vision_model_event(&m, &e, NULL, 1200);
    check("without the face model FACE cannot be chosen",
          vision_model_set_mode(&m, VISION_MODE_FACE) == 0 || m.mode != VISION_MODE_FACE);
    e.value |= 1 << VISION_MODE_FACE;
    vision_model_event(&m, &e, NULL, 1250);
    check("FACE is chosen from PEOPLE when offered", (vision_model_set_mode(&m, VISION_MODE_FACE) & VISION_ACT_MODE) &&
                                                         m.mode == VISION_MODE_FACE &&
                                                         strcmp(vision_model_mode_word(&m), "face") == 0);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("FACE: MODE and RESET; one status line; boxes are faces with ids; no lines, no trails",
          vision_model_buttons(&m, order) == 2 && order[1] == VISION_BTN_RESET && vision_model_status_lines(&m) == 1 &&
              t.faces && t.ids && !t.lines && !t.trails && !t.read);
    check("the counters start at nothing", strcmp(t.count_a, "FACES 0") == 0 && strcmp(t.count_b, "SEEN 0") == 0);
    vision_session_init(&s);
    s.shown[0] = shown(0, 10, 10);   /* not confirmed yet: no id */
    s.shown_count = 1;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_DET }, &s, 1300);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a face not yet confirmed is shown, not yet seen", strcmp(t.count_a, "FACES 1") == 0 &&
                                                                 strcmp(t.count_b, "SEEN 0") == 0);
    s.shown[0] = shown(3, 10, 10);
    s.shown[1] = shown(4, 60, 10);
    s.shown_count = 2;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_DET }, &s, 1400);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_DET }, &s, 1500);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("two faces with ids: seen once each, however many frames", strcmp(t.count_a, "FACES 2") == 0 &&
                                                                         strcmp(t.count_b, "SEEN 2") == 0);
    s.shown[0] = shown(5, 10, 10);
    s.shown_count = 1;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_DET }, &s, 1600);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a new id is a new face", strcmp(t.count_a, "FACES 1") == 0 && strcmp(t.count_b, "SEEN 3") == 0);
    vision_model_reset(&m);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_DET }, &s, 1700);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("RESET: seen from now on; the face still there is not new", strcmp(t.count_b, "SEEN 0") == 0);
    e = ev(VISION_EV_FACEFAIL);
    snprintf(e.text, sizeof(e.text), "model file not found");
    vision_model_event(&m, &e, NULL, 1800);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a face model that cannot run is a warning with why", t.status_warn && strstr(t.status, "Cannot find faces") &&
                                                                    strstr(t.status, "not found"));
    vision_model_set_mode(&m, VISION_MODE_DETECT);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("leaving FACE forgets its trouble and its count; boxes are objects again",
          m.facefail[0] == '\0' && m.faces_seen == 0 && !t.faces);
}

static struct vision_shown shown(uint32_t id, int32_t x, int32_t y)
{
    struct vision_shown s;

    memset(&s, 0, sizeof(s));
    s.id = id;
    s.x = x;
    s.y = y;
    s.w = 20;
    s.h = 10;
    return s;
}

static void test_trails(void)
{
    static struct vision_trails tr;
    struct vision_shown s[VISION_MAX_SHOWN + 1];
    int32_t xs[VISION_TRAIL_POINTS];
    int32_t ys[VISION_TRAIL_POINTS];
    int i;
    int n;

    vision_trails_clear(&tr);
    s[0] = shown(7, 0, 0);
    s[1] = shown(0, 50, 50);
    vision_trails_update(&tr, s, 2);
    check("a confirmed box starts a trail at its centre; an unconfirmed one none",
          vision_trails_points(&tr, 0, xs, ys, VISION_TRAIL_POINTS) == 1 && xs[0] == 10 && ys[0] == 5 &&
              vision_trails_points(&tr, 1, xs, ys, VISION_TRAIL_POINTS) == 0);
    s[0] = shown(7, 3, 0);
    vision_trails_update(&tr, s, 1);
    check("a move under the step adds nothing: a parked car leaves no smear",
          vision_trails_points(&tr, 0, xs, ys, VISION_TRAIL_POINTS) == 1);
    for (i = 1; i <= 20; i++) {
        s[0] = shown(7, 10 * i, 0);
        vision_trails_update(&tr, s, 1);
    }
    n = vision_trails_points(&tr, 0, xs, ys, VISION_TRAIL_POINTS);
    check("the trail keeps its newest points, oldest first", n == VISION_TRAIL_POINTS && xs[0] == 10 * 13 + 10 &&
                                                                 xs[n - 1] == 10 * 20 + 10);
    check("fewer asked for, fewer given", vision_trails_points(&tr, 0, xs, ys, 3) == 3);
    for (i = 0; i < VISION_TRAIL_KEEP - 1; i++) {
        vision_trails_update(&tr, s, 0);
    }
    check("a track missing from a few det lines keeps its trail", vision_trails_points(&tr, 0, xs, ys, VISION_TRAIL_POINTS) > 0);
    vision_trails_update(&tr, s, 0);
    check("then it is let go", vision_trails_points(&tr, 0, xs, ys, VISION_TRAIL_POINTS) == 0);
    s[0] = shown(8, 500, 500);
    vision_trails_update(&tr, s, 1);
    n = vision_trails_points(&tr, 0, xs, ys, VISION_TRAIL_POINTS);
    check("a new id never inherits an old trail", n == 1 && xs[0] == 510);
    for (i = 0; i <= VISION_MAX_SHOWN; i++) {
        s[i] = shown(100 + (uint32_t)i, i * 30, 0);
    }
    vision_trails_update(&tr, s, VISION_MAX_SHOWN + 1);
    n = 0;
    for (i = 0; i < VISION_TRAIL_TRACKS; i++) {
        n += vision_trails_points(&tr, i, xs, ys, VISION_TRAIL_POINTS) > 0;
    }
    check("more tracks than slots: every slot used, none overwritten, the rest wait", n == VISION_TRAIL_TRACKS);
    check("slots out of range are empty", vision_trails_points(&tr, -1, xs, ys, 8) == 0 &&
                                              vision_trails_points(&tr, VISION_TRAIL_TRACKS, xs, ys, 8) == 0);
}

/* A unit without the detector model: the helper offers the pixel modes
 * only. The app runs the first of them, says why the detector's modes are
 * gone under it, keeps the owner's DETECT setting for when the model comes
 * back, and refuses the detector's modes. */
static void test_no_detector(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_event e;
    char buf[384];
    unsigned acts;

    vision_model_init(&m);
    vision_model_open(&m);
    e = ev(VISION_EV_READY);
    snprintf(e.text, sizeof(e.text), "fake");
    snprintf(e.name, sizeof(e.name), "none");
    e.w = 640;
    e.h = 360;
    e.value = 0;
    vision_model_event(&m, &e, NULL, 1000);
    check("ready without a detector is LIVE", m.state == VISION_LIVE && m.classes == 0);
    e = ev(VISION_EV_CAPS);
    e.value = (1 << VISION_MODE_COLOR) | (1 << VISION_MODE_EDGE) | (1 << VISION_MODE_TRACE);
    acts = vision_model_event(&m, &e, NULL, 1010);
    check("caps without the detector moves to the first mode offered, COLOR, and tells the helper",
          m.mode == VISION_MODE_COLOR && (acts & VISION_ACT_MODE));
    check("the owner's setting stays DETECT", m.set.mode == VISION_MODE_DETECT);
    check("the detector's modes are not offered",
          !vision_model_detector(&m) && !vision_model_offered(&m, VISION_MODE_DETECT) &&
              !vision_model_offered(&m, VISION_MODE_TRACK) && !vision_model_offered(&m, VISION_MODE_TRAFFIC));
    check("and cannot be chosen", vision_model_set_mode(&m, VISION_MODE_TRAFFIC) == 0 && m.mode == VISION_MODE_COLOR);
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_FRAME }, NULL, 1100);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the status keeps the mode's line and says why under it",
          t.show_picture && strncmp(t.status, "Reading the colour", 18) == 0 &&
              strstr(t.status, "\n" VISION_NO_DETECTOR_TEXT) != NULL);
    check("with a status line more for it", vision_model_status_lines(&m) == 3);

    vision_model_init(&m);
    vision_model_open(&m);
    e = ev(VISION_EV_CAPS);
    e.value = (1 << VISION_MODE_DETECT) | (1 << VISION_MODE_TRACK) | (1 << VISION_MODE_TRAFFIC) | (1 << VISION_MODE_COLOR) |
              (1 << VISION_MODE_EDGE) | (1 << VISION_MODE_TRACE);
    vision_model_event(&m, &e, NULL, 1000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("with the detector nothing of this is said",
          vision_model_detector(&m) && strstr(t.status, VISION_NO_DETECTOR_TEXT) == NULL && vision_model_status_lines(&m) == 2);
}

/* THE DETECTOR A/B (vision_model.h). */
#define DET_BOTH ((1u << VISION_DET_R0) | (1u << VISION_DET_UPSTREAM))

/* The helper said ready with `name` and the detector's caps. */
static unsigned det_ready(struct vision_model *m, const char *name, int64_t now)
{
    struct vision_event e = ev(VISION_EV_READY);
    unsigned acts;

    snprintf(e.text, sizeof(e.text), "fake");
    snprintf(e.name, sizeof(e.name), "%s", name);
    e.w = 640;
    e.h = 360;
    e.value = strcmp(name, "none") == 0 ? 0 : strstr(name, "general365") ? 365 : strstr(name, "animals7") ? 7 : 80;
    acts = vision_model_event(m, &e, NULL, now);
    e = ev(VISION_EV_CAPS);
    e.value = strcmp(name, "none") == 0
                  ? (1 << VISION_MODE_COLOR) | (1 << VISION_MODE_EDGE) | (1 << VISION_MODE_TRACE)
                  : (1 << VISION_MODE_DETECT) | (1 << VISION_MODE_TRACK) |
                        (strstr(name, "animals7") ? 0 : (1 << VISION_MODE_TRAFFIC)) |
                        (1 << VISION_MODE_COLOR) | (1 << VISION_MODE_EDGE) | (1 << VISION_MODE_TRACE);
    acts |= vision_model_event(m, &e, NULL, now);
    vision_model_event(m, &(struct vision_event) { .kind = VISION_EV_FRAME }, NULL, now + 10);
    return acts;
}

static void test_detector_ab(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_event e;
    enum vision_button order[VISION_BUTTONS];
    char buf[384];
    unsigned acts;
    int n;

    /* Without either file: nothing changes. */
    vision_model_init(&m);
    vision_model_set_detector_files(&m, 0);
    vision_model_open(&m);
    check("A/B: without the files the helper opens its own default", vision_model_detector_to_load(&m) == -1);
    det_ready(&m, "yolov8n.kmodel", 1000);
    n = vision_model_buttons(&m, order);
    check("A/B: without the files DETECT has MODE and CLASSES, no MODEL", n == 2 && order[0] == VISION_BTN_MODE &&
                                                                         order[1] == VISION_BTN_CLASSES);
    check("A/B: without the files MODEL does nothing", vision_model_model_button(&m, DET_BOTH) == 0);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("A/B: without the files the status is as before", strncmp(t.status, "Detecting", 9) == 0);

    /* Both files, UPSTREAM last confirmed. */
    vision_model_init(&m);
    m.set.detector = VISION_DET_UPSTREAM;
    vision_model_set_detector_files(&m, DET_BOTH);
    check("A/B: opens to start the helper", vision_model_open(&m) == VISION_ACT_OPEN);
    check("A/B: on the detector last confirmed", vision_model_detector_to_load(&m) == VISION_DET_UPSTREAM &&
                                                     m.det_active == -1);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("A/B: while it loads MODEL says so and takes no taps",
          strcmp(t.model_btn, "LOADING GENERAL") == 0 && !t.model_enabled &&
              strstr(t.detail, "GENERAL 80 detector") != NULL);
    check("A/B: no tap before it is in force", vision_model_model_button(&m, DET_BOTH) == 0);
    acts = det_ready(&m, "det-upstream-yolox-tiny-416.kmodel", 1000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("A/B: in force once ready names it", m.det_active == VISION_DET_UPSTREAM && m.state == VISION_LIVE &&
                                                   strcmp(t.model_btn, "GENERAL 80") == 0 && t.model_enabled);
    check("A/B: the same detector is not stored again", (acts & VISION_ACT_SAVE) == 0);
    n = vision_model_buttons(&m, order);
    check("A/B: DETECT ends with MODEL, after CLASSES", n == 3 && order[1] == VISION_BTN_CLASSES &&
                                                            order[2] == VISION_BTN_MODEL);
    vision_model_set_mode(&m, VISION_MODE_TRACK);
    n = vision_model_buttons(&m, order);
    check("A/B: TRACK ends with MODEL (five buttons)", n == 5 && order[4] == VISION_BTN_MODEL);
    vision_model_set_mode(&m, VISION_MODE_TRAFFIC);
    n = vision_model_buttons(&m, order);
    check("A/B: TRAFFIC ends with MODEL", n == 4 && order[3] == VISION_BTN_MODEL);
    vision_model_set_mode(&m, VISION_MODE_EDGE);
    n = vision_model_buttons(&m, order);
    check("A/B: the pixel modes keep their buttons", n == 2 && order[1] == VISION_BTN_EDGE);
    vision_model_set_mode(&m, VISION_MODE_TRAFFIC);
    m.stats = (struct vision_stats) { .fps_x10 = 150, .infer_ms = 53 };
    m.stats_valid = true;
    vision_model_set_mode(&m, VISION_MODE_DETECT);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("A/B: DETECT's numbers say whose they are", strncmp(t.status, "GENERAL 80  15.0 fps  KPU 53 ms", 31) == 0);

    /* To R0: a new helper, nothing counted kept, nothing stored yet. */
    vision_model_set_mode(&m, VISION_MODE_TRAFFIC);
    m.count_a = 4;
    m.traffic.total_ab = 4;
    m.recent_valid = true;
    m.active_tracks = 2;
    acts = vision_model_model_button(&m, DET_BOTH);
    check("A/B: MODEL starts the helper again on R0", acts == VISION_ACT_OPEN && m.state == VISION_INIT &&
                                                          vision_model_detector_to_load(&m) == VISION_DET_R0);
    check("A/B: nothing is in force while R0 loads", m.det_active == -1 && m.det_fallback == VISION_DET_UPSTREAM);
    check("A/B: the counts and the tracks are gone", m.count_a == 0 && m.traffic.total_ab == 0 && !m.recent_valid &&
                                                         m.active_tracks == 0 && !m.stats_valid);
    check("A/B: the mode stays", m.mode == VISION_MODE_TRAFFIC && m.set.mode == VISION_MODE_TRAFFIC);
    check("A/B: R0 is not stored before it loads", m.set.detector == VISION_DET_UPSTREAM);
    acts = det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 2000);
    check("A/B: R0 in force and stored once ready", m.det_active == VISION_DET_R0 &&
                                                        m.set.detector == VISION_DET_R0 && (acts & VISION_ACT_SAVE));
    check("A/B: and the helper is told the mode again", (acts & VISION_ACT_MODE) && m.mode == VISION_MODE_TRAFFIC);

    /* And back to UPSTREAM. */
    acts = vision_model_model_button(&m, DET_BOTH);
    check("A/B: MODEL again asks for UPSTREAM", acts == VISION_ACT_OPEN &&
                                                    vision_model_detector_to_load(&m) == VISION_DET_UPSTREAM);
    det_ready(&m, "det-upstream-yolox-tiny-416.kmodel", 3000);
    check("A/B: back on UPSTREAM, stored", m.det_active == VISION_DET_UPSTREAM && m.set.detector == VISION_DET_UPSTREAM);

    /* R0 gone from the unit: the tap says so and changes nothing. */
    acts = vision_model_model_button(&m, 1u << VISION_DET_UPSTREAM);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("A/B: a missing file is refused before the helper is touched",
          acts == 0 && m.state == VISION_LIVE && m.det_active == VISION_DET_UPSTREAM &&
              strcmp(m.det_fail, "R0 · Beta is not on this unit") == 0);
    check("A/B: and said under the picture", t.status_warn && strstr(t.status, "R0 · Beta is not on this unit") != NULL);
    vision_model_tick(&m, 4000);
    check("A/B: for a while", vision_model_tick(&m, 4000 + VISION_DET_FAIL_SHOW_MS) && m.det_fail[0] == '\0');

    /* R0 that does not load: back on UPSTREAM, and why. */
    vision_model_model_button(&m, DET_BOTH);
    e = ev(VISION_EV_NOMODEL);
    snprintf(e.text, sizeof(e.text), "not a kmodel this runtime can load");
    acts = vision_model_event(&m, &e, NULL, 5000);
    check("A/B: a model that does not load starts the helper on the one before",
          acts == VISION_ACT_OPEN && m.state == VISION_INIT &&
              vision_model_detector_to_load(&m) == VISION_DET_UPSTREAM && m.det_fallback == -1);
    check("A/B: saying what failed and why",
          strcmp(m.det_fail, "R0 · Beta could not be loaded: not a kmodel this runtime can load. Back on GENERAL 80.") == 0);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("A/B: while going back too", strcmp(t.detail, m.det_fail) == 0);
    acts = det_ready(&m, "det-upstream-yolox-tiny-416.kmodel", 5500);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("A/B: UPSTREAM in force again, R0 never stored",
          m.det_active == VISION_DET_UPSTREAM && m.set.detector == VISION_DET_UPSTREAM && (acts & VISION_ACT_SAVE) == 0);
    check("A/B: the failure stays under the picture", t.status_warn && strstr(t.status, "R0 · Beta could not be loaded") != NULL);

    /* R0's file gone between the tap and the helper (ready with none). */
    vision_model_model_button(&m, DET_BOTH);
    acts = det_ready(&m, "none", 6000);
    check("A/B: ready without the detector asked for goes back",
          (acts & VISION_ACT_OPEN) && vision_model_detector_to_load(&m) == VISION_DET_UPSTREAM &&
              strstr(m.det_fail, "R0 · Beta could not be loaded: its file is not there") != NULL);
    det_ready(&m, "det-upstream-yolox-tiny-416.kmodel", 6500);
    check("A/B: and lands on UPSTREAM", m.det_active == VISION_DET_UPSTREAM && m.state == VISION_LIVE);

    /* The helper dies opening R0. */
    vision_model_model_button(&m, DET_BOTH);
    e = ev(VISION_EV_EXITED);
    e.reason = VISION_EXIT_CRASHED;
    acts = vision_model_event(&m, &e, NULL, 7000);
    check("A/B: a helper that crashes opening R0 goes back too",
          acts == VISION_ACT_OPEN && vision_model_detector_to_load(&m) == VISION_DET_UPSTREAM &&
              strstr(m.det_fail, "crashed") != NULL);
    det_ready(&m, "det-upstream-yolox-tiny-416.kmodel", 7500);

    /* Only R0 on the unit, and it does not load: nowhere to go back to. */
    vision_model_init(&m);
    m.set.detector = VISION_DET_R0;
    vision_model_set_detector_files(&m, 1u << VISION_DET_R0);
    vision_model_open(&m);
    check("A/B: R0 alone, no fallback", vision_model_detector_to_load(&m) == VISION_DET_R0 && m.det_fallback == -1);
    e = ev(VISION_EV_NOMODEL);
    snprintf(e.text, sizeof(e.text), "not a kmodel this runtime can load");
    acts = vision_model_event(&m, &e, NULL, 1000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("A/B: with no fallback Vision stops and says which and why",
          acts == 0 && m.state == VISION_NO_DEVICE && t.show_retry &&
              strncmp(t.detail, "R0 · Beta could not be loaded: not a kmodel", strlen("R0 · Beta could not be loaded: not a kmodel")) == 0);
    check("A/B: TRY AGAIN loads it again", vision_model_open(&m) == VISION_ACT_OPEN &&
                                               vision_model_detector_to_load(&m) == VISION_DET_R0);

    /* The stored one's file gone at opening: the other, said. */
    vision_model_init(&m);
    m.set.detector = VISION_DET_R0;
    vision_model_set_detector_files(&m, 1u << VISION_DET_UPSTREAM);
    vision_model_open(&m);
    check("A/B: a stored detector whose file has gone opens the other",
          vision_model_detector_to_load(&m) == VISION_DET_UPSTREAM && m.det_fallback == -1 &&
              strcmp(m.det_fail, "R0 · Beta is not on this unit. Using GENERAL 80.") == 0);
    acts = det_ready(&m, "det-upstream-yolox-tiny-416.kmodel", 1000);
    check("A/B: and keeps that once it is in force", m.set.detector == VISION_DET_UPSTREAM && (acts & VISION_ACT_SAVE));

    /* A fresh card (0.3.6): R0 is the image's only detector file and nothing
     * is stored. R0 is selected, named as the beta it is, and MODEL offers
     * no detector that is not there. */
    vision_model_init(&m);
    check("fresh: the default detector is R0", m.set.detector == VISION_DET_R0);
    vision_model_set_detector_files(&m, 1u << VISION_DET_R0);
    check("fresh: opens on R0", vision_model_open(&m) == VISION_ACT_OPEN &&
                                    vision_model_detector_to_load(&m) == VISION_DET_R0 && m.det_fallback == -1 &&
                                    m.det_fail[0] == '\0');
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("fresh: while it loads it is named R0 · Beta",
          strcmp(t.model_btn, "LOADING R0") == 0 && strcmp(t.detail, "Opening the camera and the R0 · Beta detector") == 0);
    acts = det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 1000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("fresh: R0 · Beta in force, nothing new to store",
          m.det_active == VISION_DET_R0 && m.state == VISION_LIVE && strcmp(t.model_btn, "R0 · Beta") == 0 &&
              (acts & VISION_ACT_SAVE) == 0);
    check("fresh: MODEL names it but is no choice: there is no other detector", !t.model_enabled);
    n = vision_model_buttons(&m, order);
    check("fresh: DETECT still shows which detector runs", n == 3 && order[2] == VISION_BTN_MODEL);
    check("fresh: a tap anyway loads nothing", vision_model_model_button(&m, 1u << VISION_DET_R0) == 0 &&
                                                   m.state == VISION_LIVE && m.det_active == VISION_DET_R0);
    m.det_fail[0] = '\0';
    m.stats = (struct vision_stats) { .fps_x10 = 125, .infer_ms = 60 };
    m.stats_valid = true;
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("fresh: DETECT's numbers are R0 · Beta's", strncmp(t.status, "R0 · Beta  12.5 fps  KPU 60 ms",
                                                              strlen("R0 · Beta  12.5 fps  KPU 60 ms")) == 0);
    /* The same unit given UPSTREAM by hand: MODEL becomes a choice. */
    vision_model_set_detector_files(&m, DET_BOTH);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("fresh + UPSTREAM installed: MODEL is a choice", t.model_enabled);

    /* A stale choice: UPSTREAM stored on a unit that has only R0 now. */
    vision_model_init(&m);
    m.set.detector = VISION_DET_UPSTREAM;
    vision_model_set_detector_files(&m, 1u << VISION_DET_R0);
    vision_model_open(&m);
    check("stale: UPSTREAM stored, only R0 here: R0, said",
          vision_model_detector_to_load(&m) == VISION_DET_R0 && m.det_fallback == -1 &&
              strcmp(m.det_fail, "GENERAL 80 is not on this unit. Using R0 · Beta.") == 0);
    acts = det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 1000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("stale: R0 stored once in force, UPSTREAM not offered",
          m.set.detector == VISION_DET_R0 && (acts & VISION_ACT_SAVE) && !t.model_enabled);
}

#define DET_ALL ((1u << VISION_DET_R0) | (1u << VISION_DET_UPSTREAM) | (1u << VISION_DET_GENERAL365))

/* GENERAL 365: a third choice. MODEL goes round the files on the unit in the
 * order R0, GENERAL 80, GENERAL 365; the choice is kept; a missing or broken
 * file goes back as before; the classes and their names are Objects365's. */
static void test_detector_365(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_sheet_view v;
    struct vision_event e;
    char buf[384];
    unsigned acts;

    vision_model_init(&m);
    vision_model_set_detector_files(&m, DET_ALL);
    vision_model_open(&m);
    det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 1000);
    acts = vision_model_model_button(&m, DET_ALL);
    check("365: from R0, MODEL goes to GENERAL 80 first", acts == VISION_ACT_OPEN &&
                                                             vision_model_detector_to_load(&m) == VISION_DET_UPSTREAM);
    det_ready(&m, "det-upstream-yolox-tiny-416.kmodel", 2000);
    acts = vision_model_model_button(&m, DET_ALL);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("365: then to GENERAL 365, saying so while it loads",
          acts == VISION_ACT_OPEN && vision_model_detector_to_load(&m) == VISION_DET_GENERAL365 &&
              m.det_fallback == VISION_DET_UPSTREAM && strcmp(t.model_btn, "LOADING 365") == 0 &&
              strstr(t.detail, "GENERAL 365 detector") != NULL);
    det_ready(&m, "det-general365-ppyoloe-s-320.kmodel", 3000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("365: in force, named, and stored", m.det_active == VISION_DET_GENERAL365 &&
                                                  m.set.detector == VISION_DET_GENERAL365 &&
                                                  strcmp(t.model_btn, "GENERAL 365") == 0 && t.model_enabled);
    check("365: boxes are named from Objects365", strcmp(vision_model_class_label(&m, 2), "chair") == 0 &&
                                                      strcmp(vision_model_class_label(&m, 364), "table-tennis") == 0);
    m.mode = VISION_MODE_INSTANCES; /* this helper does not offer it; the naming is what is tested */
    check("365: but INSTANCES' own model still names COCO's", strcmp(vision_model_class_label(&m, 2), "car") == 0);
    m.mode = VISION_MODE_DETECT;
    vision_model_classes_button(&m);
    vision_model_sheet(&m, &v);
    check("365: CLASSES pages through all 365, fifteen a page",
          vision_model_class_pages(&m) == 25 && strcmp(v.title, "CLASSES 1-15 OF 365") == 0 &&
              strncmp(v.body, "person, sneakers, chair, other shoes,", 37) == 0 &&
              strstr(v.body, "GENERAL 365 boxes these 365 Objects365 classes.") != NULL);
    m.class_page = 24;
    vision_model_sheet(&m, &v);
    check("365: the last page holds the last five, whole",
          strcmp(v.title, "CLASSES 361-365 OF 365") == 0 && strstr(v.body, "table tennis.\n") != NULL);
    vision_model_sheet_close(&m);
    acts = vision_model_model_button(&m, DET_ALL);
    check("365: and round again to R0", acts == VISION_ACT_OPEN && vision_model_detector_to_load(&m) == VISION_DET_R0);
    det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 4000);
    check("365: R0 back, 80 COCO names again", m.det_active == VISION_DET_R0 && m.set.detector == VISION_DET_R0 &&
                                                   strcmp(vision_model_class_label(&m, 2), "car") == 0);

    /* R0 and GENERAL 365 only: MODEL goes between the two. */
    vision_model_init(&m);
    vision_model_set_detector_files(&m, (1u << VISION_DET_R0) | (1u << VISION_DET_GENERAL365));
    vision_model_open(&m);
    check("365: R0 opens with GENERAL 365 to go back to", vision_model_detector_to_load(&m) == VISION_DET_R0 &&
                                                              m.det_fallback == VISION_DET_GENERAL365);
    det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 1000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("365: MODEL takes taps with GENERAL 365 as the other file", t.model_enabled);
    vision_model_classes_button(&m);
    vision_model_sheet(&m, &v);
    check("365: R0's CLASSES points at GENERAL 365", strstr(v.body, "MODEL switches to GENERAL 365") != NULL);
    vision_model_sheet_close(&m);
    acts = vision_model_model_button(&m, (1u << VISION_DET_R0) | (1u << VISION_DET_GENERAL365));
    check("365: MODEL skips the GENERAL 80 that is not here",
          acts == VISION_ACT_OPEN && vision_model_detector_to_load(&m) == VISION_DET_GENERAL365);

    /* GENERAL 365 that does not load: back on R0, and why. */
    e = ev(VISION_EV_NOMODEL);
    snprintf(e.text, sizeof(e.text), "the model outputs are not PP-YOLOE+ boxes and scores for its input");
    acts = vision_model_event(&m, &e, NULL, 2000);
    check("365: a file that does not load goes back to R0",
          acts == VISION_ACT_OPEN && vision_model_detector_to_load(&m) == VISION_DET_R0 &&
              strncmp(m.det_fail, "GENERAL 365 could not be loaded: the model outputs", 50) == 0 &&
              strstr(m.det_fail, "Back on R0 · Beta.") != NULL);
    det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 2500);
    check("365: R0 in force, GENERAL 365 never stored", m.det_active == VISION_DET_R0 && m.set.detector == VISION_DET_R0);

    /* GENERAL 365 last confirmed but its file gone: R0, said. */
    vision_model_init(&m);
    m.set.detector = VISION_DET_GENERAL365;
    vision_model_set_detector_files(&m, DET_BOTH);
    vision_model_open(&m);
    check("365: a confirmed GENERAL 365 whose file has gone opens R0 and says so",
          vision_model_detector_to_load(&m) == VISION_DET_R0 &&
              strcmp(m.det_fail, "GENERAL 365 is not on this unit. Using R0 · Beta.") == 0);
    check("365: and the choice stays stored until another loads", m.set.detector == VISION_DET_GENERAL365);
    /* Kept when its file is there. */
    vision_model_init(&m);
    m.set.detector = VISION_DET_GENERAL365;
    vision_model_set_detector_files(&m, DET_ALL);
    vision_model_open(&m);
    check("365: a confirmed GENERAL 365 is opened again, R0 behind it",
          vision_model_detector_to_load(&m) == VISION_DET_GENERAL365 && m.det_fallback == VISION_DET_R0 &&
              m.det_fail[0] == '\0');
}

#define DET_FOUR (DET_ALL | (1u << VISION_DET_ANIMALS7))

static void animals7_labels(struct vision_labels *l)
{
    static const char *const names[] = { "cat", "dog", "deer", "hare", "fox", "bird", "squirrel" };
    uint32_t i;

    memset(l, 0, sizeof(*l));
    for (i = 0; i < 7; i++) {
        snprintf(l->names[i], sizeof(l->names[i]), "%s", names[i]);
    }
    l->count = 7;
}

/* ANIMALS 7: a fourth choice, after GENERAL 365. Its boxes are named from
 * its own list (the .labels file the app reads for it), its CLASSES is that
 * list on one page, "In view" names its animals; a list that does not match
 * the classes ready says is not used; the detector after it is R0 again,
 * whose names are COCO's. */
static void test_detector_animals7(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_sheet_view v;
    struct vision_labels l;
    struct vision_event e;
    char buf[384];
    unsigned acts;
    uint32_t gen;

    animals7_labels(&l);
    vision_model_init(&m);
    vision_model_set_detector_files(&m, DET_FOUR);
    vision_model_open(&m);
    det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 500);
    vision_model_model_button(&m, DET_FOUR);
    det_ready(&m, "det-upstream-yolox-tiny-416.kmodel", 600);
    vision_model_model_button(&m, DET_FOUR);
    det_ready(&m, "det-general365-ppyoloe-s-320.kmodel", 1000);
    acts = vision_model_model_button(&m, DET_FOUR);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("ANIMALS 7: after GENERAL 365, MODEL goes to ANIMALS 7, saying so while it loads",
          acts == VISION_ACT_OPEN && vision_model_detector_to_load(&m) == VISION_DET_ANIMALS7 &&
              strcmp(t.model_btn, "LOADING ANIMALS") == 0 && strstr(t.detail, "ANIMALS 7 detector") != NULL);
    gen = m.labels_gen;
    vision_model_set_labels(&m, &l);
    check("ANIMALS 7: its names are set with it, and the change is counted", m.labels_gen != gen);
    det_ready(&m, "det-animals7-yolox-tiny-416.kmodel", 2000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("ANIMALS 7: in force, named, and stored", m.det_active == VISION_DET_ANIMALS7 &&
                                                        m.set.detector == VISION_DET_ANIMALS7 && m.classes == 7 &&
                                                        strcmp(t.model_btn, "ANIMALS 7") == 0 && t.model_enabled);
    check("ANIMALS 7: boxes are named from its own list", strcmp(vision_model_class_label(&m, 0), "cat") == 0 &&
                                                              strcmp(vision_model_class_label(&m, 5), "bird") == 0 &&
                                                              strcmp(vision_model_class_label(&m, 6), "squirrel") == 0 &&
                                                              strcmp(vision_model_class_label(&m, 7), "?") == 0);
    m.mode = VISION_MODE_DETECT;
    vision_model_classes_button(&m);
    vision_model_sheet(&m, &v);
    check("ANIMALS 7: CLASSES is its own seven, on one page",
          vision_model_class_pages(&m) == 1 && strcmp(v.title, "ANIMALS 7: 7 CLASSES") == 0 &&
              strncmp(v.body, "cat, dog, deer, hare, fox, bird, squirrel.\n", 43) == 0 &&
              strstr(v.body, "ANIMALS 7 was trained on these only") != NULL);
    vision_model_sheet_close(&m);
    e = ev(VISION_EV_DET);
    e.value = 1;
    {
        struct vision_session s;

        vision_session_init(&s);
        s.shown_count = 2;
        s.shown[0].cls = 5;
        s.shown[0].conf = 900;
        s.shown[1].cls = 5;
        s.shown[1].conf = 800;
        vision_model_event(&m, &e, &s, 2100);
        vision_model_text(&m, &t, buf, sizeof(buf));
        check("ANIMALS 7: In view names its animals", strstr(t.status, "In view: bird 2") != NULL);
    }
    /* A list that does not match what ready says is not used. */
    l.count = 6;
    vision_model_set_labels(&m, &l);
    check("ANIMALS 7: a list of another count is not used", strcmp(vision_model_class_label(&m, 0), "?") != 0 &&
                                                                strcmp(vision_model_class_label(&m, 0), "cat") != 0);
    acts = vision_model_model_button(&m, DET_FOUR);
    check("ANIMALS 7: and round again to R0", acts == VISION_ACT_OPEN &&
                                                  vision_model_detector_to_load(&m) == VISION_DET_R0);
    vision_model_set_labels(&m, NULL);
    det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 3000);
    check("ANIMALS 7: R0 back, COCO names again", m.det_active == VISION_DET_R0 &&
                                                      strcmp(vision_model_class_label(&m, 2), "car") == 0);

    /* ANIMALS 7 that does not load (no names for it): back, and why. */
    vision_model_init(&m);
    m.set.detector = VISION_DET_ANIMALS7;
    vision_model_set_detector_files(&m, (1u << VISION_DET_R0) | (1u << VISION_DET_ANIMALS7));
    vision_model_open(&m);
    check("ANIMALS 7: a confirmed one is opened again, R0 behind it",
          vision_model_detector_to_load(&m) == VISION_DET_ANIMALS7 && m.det_fallback == VISION_DET_R0);
    e = ev(VISION_EV_NOMODEL);
    snprintf(e.text, sizeof(e.text), "no class names for a model of 7 classes (no .labels file)");
    acts = vision_model_event(&m, &e, NULL, 2000);
    check("ANIMALS 7: a model without its names goes back to R0, saying why",
          acts == VISION_ACT_OPEN && vision_model_detector_to_load(&m) == VISION_DET_R0 &&
              strstr(m.det_fail, "ANIMALS 7 could not be loaded: no class names") != NULL);
}

/* DETECT's CLASSES and its "In view" line: what the detector in force can
 * name, and only that. */
static void test_classes(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_sheet_view v;
    struct vision_session s;
    char buf[384];
    int i;
    int ok;
    int total;

    /* GENERAL 80 (the upstream file) in force: COCO's 80, a group a page. */
    vision_model_init(&m);
    m.set.detector = VISION_DET_UPSTREAM;
    vision_model_set_detector_files(&m, DET_BOTH);
    vision_model_open(&m);
    det_ready(&m, "det-upstream-yolox-tiny-416.kmodel", 1000);
    check("CLASSES: 80 classes in 12 pages", vision_model_class_pages(&m) == 12 && !vision_model_r0_only(&m));
    check("CLASSES opens the list", vision_model_classes_button(&m) == 0 && m.sheet == VISION_SHEET_CLASSES);
    vision_model_sheet(&m, &v);
    check("the first page: PEOPLE, one class, page 1 of 12, < > DONE",
          v.kind == VISION_SHEET_CLASSES && strcmp(v.title, "PEOPLE (1)") == 0 && strncmp(v.body, "person.", 7) == 0 &&
              strstr(v.body, "GENERAL 80 boxes these 80 COCO classes and nothing else") &&
              v.rows == 1 && v.row[0].cells == 3 && strcmp(v.row[0].caption, "PAGE 1 OF 12") == 0 &&
              strcmp(v.row[0].cell[2].text, "DONE") == 0);
    vision_model_sheet_tap(&m, v.row[0].cell[1].code);
    vision_model_sheet(&m, &v);
    check("> turns to VEHICLES, names spelled out",
          strcmp(v.title, "VEHICLES (8)") == 0 &&
              strncmp(v.body, "bicycle, car, motorcycle, airplane, bus, train, truck, boat.", 60) == 0);
    for (i = 0; i < 4; i++) {
        vision_model_sheet_tap(&m, v.row[0].cell[1].code);
    }
    vision_model_sheet(&m, &v);
    check("multi-word names lose their hyphens", strcmp(v.title, "SPORTS (10)") == 0 &&
                                                     strstr(v.body, "sports ball") && strstr(v.body, "tennis racket"));
    vision_model_classes_button(&m);
    vision_model_classes_button(&m);
    vision_model_sheet(&m, &v);
    vision_model_sheet_tap(&m, v.row[0].cell[0].code);
    vision_model_sheet(&m, &v);
    check("CLASSES again starts at the first page; < from it goes round to the last",
          strcmp(v.title, "INDOOR (7)") == 0 && strstr(v.body, "toothbrush") != NULL);
    /* Every page fits its buffers and the pages hold the 80 once each. */
    ok = 1;
    total = 0;
    for (i = 0; i < 12; i++) {
        const char *p;

        m.class_page = i;
        vision_model_sheet(&m, &v);
        ok &= strlen(v.body) < sizeof(v.body) - 1 && strlen(v.title) < VISION_SHEET_TEXT;
        total++;
        for (p = v.body; *p && *p != '.'; p++) {
            total += *p == ',';
        }
    }
    check("the twelve pages fit and hold 80 names", ok && total == 80);
    vision_model_sheet_tap(&m, v.row[0].cell[2].code);
    check("DONE closes it", m.sheet == VISION_SHEET_NONE);
    vision_model_classes_button(&m);
    vision_model_set_mode(&m, VISION_MODE_TRACK);
    check("another mode closes it", m.sheet == VISION_SHEET_NONE);
    check("CLASSES is DETECT's only", vision_model_classes_button(&m) == 0 && m.sheet == VISION_SHEET_NONE);
    vision_model_set_mode(&m, VISION_MODE_DETECT);

    /* In view: the classes on the det line, most first. */
    vision_session_init(&s);
    s.shown_count = 6;
    s.shown[0].cls = 41; /* cup */
    s.shown[1].cls = 0;
    s.shown[2].cls = 0;
    s.shown[3].cls = 67; /* cell-phone */
    s.shown[4].cls = 56; /* chair */
    s.shown[5].cls = 63; /* laptop */
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_DET }, &s, 2000);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("In view: the most first, then by class, four named and the rest counted",
          strstr(t.status, "\nIn view: person 2, cup 1, chair 1, laptop 1, +1 more") != NULL);
    s.shown_count = 0;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_DET }, &s, 2100);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("nothing in view says so, and where the list is", strstr(t.status, "Nothing it knows in view (see CLASSES)") != NULL);
    {
        /* Unit A, 2026-10-26: the full numbers wrapped on the panel and
         * pushed "In view" off it. DETECT's first line stays within one
         * panel line (about 45 characters at the body size). */
        const char *nl;

        m.stats = (struct vision_stats) { .fps_x10 = 117, .infer_ms = 60, .pre_ms = 6, .post_ms = 12, .cpu_pct = 32,
                                          .rss_kb = 7552 };
        m.stats_valid = true;
        vision_model_text(&m, &t, buf, sizeof(buf));
        nl = strchr(t.status, '\n');
        check("DETECT's numbers fit one panel line and keep In view under them",
              nl && (size_t)(nl - t.status) <= 40 && strncmp(t.status, "GENERAL 80  11.7 fps  KPU 60 ms  CPU 32%", 40) == 0 &&
                  strstr(t.status, " pre ") == NULL && strstr(nl, "Nothing it knows in view") != NULL);
        vision_model_set_mode(&m, VISION_MODE_TRACK);
        m.stats_valid = true;
        vision_model_text(&m, &t, buf, sizeof(buf));
        check("TRACK keeps its full numbers on its one line", strstr(t.status, " pre 6  post 12  CPU 32%") != NULL);
        vision_model_set_mode(&m, VISION_MODE_DETECT);
    }

    /* R0 in force: six classes, said as such; GENERAL 80 named only when
     * its file is here. */
    vision_model_init(&m);
    vision_model_set_detector_files(&m, 1u << VISION_DET_R0);
    vision_model_open(&m);
    det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 1000);
    vision_model_classes_button(&m);
    vision_model_sheet(&m, &v);
    check("R0: one page of six, no paging", vision_model_r0_only(&m) && vision_model_class_pages(&m) == 1 &&
                                                strcmp(v.title, "R0 · Beta: 6 CLASSES") == 0 &&
                                                strncmp(v.body, "car, truck, bus, motorcycle, bicycle, person.", 45) == 0 &&
                                                v.row[0].cells == 1 && strcmp(v.row[0].cell[0].text, "DONE") == 0);
    check("R0 alone: the unit has no 80-class file, said", strstr(v.body, "no 80-class detector file") != NULL);
    vision_model_sheet_close(&m);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("R0: nothing in view names its six", strstr(t.status, "Nothing it knows in view (6 classes)") != NULL);
    vision_model_init(&m);
    vision_model_set_detector_files(&m, DET_BOTH);
    vision_model_open(&m);
    det_ready(&m, "det-r0-traffic6-yolox-tiny-416.kmodel", 1000);
    vision_model_classes_button(&m);
    vision_model_sheet(&m, &v);
    check("R0 with GENERAL 80 here: MODEL is the way to the 80", strstr(v.body, "MODEL switches to GENERAL 80") != NULL);
    /* The helper's own default (no A/B files): 80 classes, unnamed. */
    vision_model_init(&m);
    vision_model_open(&m);
    go_live(&m);
    vision_model_classes_button(&m);
    vision_model_sheet(&m, &v);
    check("without the A/B the 80 are listed under the helper's own detector",
          vision_model_class_pages(&m) == 12 && strstr(v.body, "DETECTOR boxes these 80") != NULL);
}

/* SEGMENT and INSTANCES: offered only by a helper that has their models,
 * one VIEW button, the helper's own words under the numbers, a model that
 * cannot run said as a warning, nothing left behind on the way out. */
static void test_segment(void)
{
    struct vision_model m;
    struct vision_view_text t;
    struct vision_session s;
    struct vision_event e = ev(VISION_EV_CAPS);
    enum vision_button order[VISION_BUTTONS];
    char buf[256];
    unsigned acts;

    vision_model_init(&m);
    vision_model_open(&m);
    go_live(&m);
    check("without their models neither segmentation mode can be chosen",
          vision_model_set_mode(&m, VISION_MODE_SEGMENT) == 0 && vision_model_set_mode(&m, VISION_MODE_INSTANCES) == 0 &&
              m.mode == VISION_MODE_DETECT);
    vision_model_mode_button(&m);
    check("and the picker has them dimmed, with no code", code_of(&m, "SEGMENT", NULL) < 0 &&
                                                              code_of(&m, "INSTANCES", NULL) < 0);
    vision_model_mode_button(&m);
    e.value = (1 << VISION_MODE_DETECT) | (1 << VISION_MODE_TRACK) | (1 << VISION_MODE_TRAFFIC) |
              (1 << VISION_MODE_SEGMENT) | (1 << VISION_MODE_INSTANCES);
    vision_model_event(&m, &e, NULL, 1200);
    vision_model_mode_button(&m);
    check("a helper that has them: both can be chosen", code_of(&m, "SEGMENT", NULL) >= 0 &&
                                                               code_of(&m, "INSTANCES", NULL) >= 0);
    acts = vision_model_sheet_tap(&m, code_of(&m, "SEGMENT", NULL));
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("SEGMENT: MODE and the view selector's three parts in one row, two status lines, the overlay first, "
          "no lines or ids",
          (acts & VISION_ACT_MODE) && m.mode == VISION_MODE_SEGMENT && vision_model_buttons(&m, order) == 4 &&
              order[0] == VISION_BTN_MODE && order[1] == VISION_BTN_VIEW_ORIGINAL &&
              order[2] == VISION_BTN_VIEW_OVERLAY && order[3] == VISION_BTN_VIEW_MASK &&
              vision_model_buttons_one_row(&m) && vision_model_status_lines(&m) == 2 &&
              strcmp(t.mode_btn, "SEGMENT") == 0 && t.seg && t.seg_view == VISION_SEG_OVERLAY && !t.lines && !t.ids);
    check("no key to the colours before the helper has named any", t.legend_n == 0);
    check("until the helper has spoken it says the model is opening", strstr(t.status, "Opening") != NULL &&
                                                                          !t.status_warn);
    check("the view in force again asks for nothing", vision_model_set_view(&m, VISION_SEG_OVERLAY) == 0 &&
                                                          m.set.seg.view == VISION_SEG_OVERLAY);
    acts = vision_model_set_view(&m, VISION_SEG_MASK);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("MASK in one tap: in force, sent and stored", m.set.seg.view == VISION_SEG_MASK &&
                                                            t.seg_view == VISION_SEG_MASK &&
                                                            (acts & VISION_ACT_PIXELS) && (acts & VISION_ACT_SAVE));
    acts = vision_model_set_view(&m, VISION_SEG_ORIGINAL);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("ORIGINAL from MASK, without passing OVERLAY", m.set.seg.view == VISION_SEG_ORIGINAL &&
                                                             t.seg_view == VISION_SEG_ORIGINAL &&
                                                             (acts & VISION_ACT_PIXELS));
    check("a view there is not is refused", vision_model_set_view(&m, VISION_SEG_VIEWS) == 0 &&
                                                vision_model_set_view(&m, (enum vision_seg_view)-1) == 0 &&
                                                m.set.seg.view == VISION_SEG_ORIGINAL);
    acts = vision_model_set_view(&m, VISION_SEG_OVERLAY);
    check("and back to OVERLAY", m.set.seg.view == VISION_SEG_OVERLAY && (acts & VISION_ACT_SAVE));

    vision_session_init(&s);
    s.stats.fps_x10 = 74;
    s.stats.infer_ms = 85;
    s.stats.post_ms = 25;
    s.stats.cpu_pct = 55;
    vision_model_event(&m, &(struct vision_event) { .kind = VISION_EV_STATS }, &s, 2000);
    e = ev(VISION_EV_SEGINFO);
    snprintf(e.text, sizeof(e.text), "road 41%%  sky 20%%");
    vision_model_event(&m, &e, NULL, 2100);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the numbers, then what the helper says the picture is", strstr(t.status, "7.4 fps") != NULL &&
                                                                       strstr(t.status, "KPU 85 ms") != NULL &&
                                                                       strstr(t.status, "\nroad 41%  sky 20%") != NULL &&
                                                                       !t.status_warn);
    check("and the key to the colours: each class the helper named, with its share",
          t.legend_n == 2 && strcmp(t.legend[0].name, "road") == 0 && strcmp(t.legend[0].text, "road 41%") == 0 &&
              strcmp(t.legend[1].name, "sky") == 0 && strcmp(t.legend[1].text, "sky 20%") == 0);
    vision_model_set_view(&m, VISION_SEG_ORIGINAL);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("ORIGINAL has no colours and so no key", t.legend_n == 0);
    vision_model_set_view(&m, VISION_SEG_MASK);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("MASK has it again", t.legend_n == 2);
    vision_model_set_view(&m, VISION_SEG_OVERLAY);
    e = ev(VISION_EV_SEGINFO);
    snprintf(e.text, sizeof(e.text), "road 41%%  sky 20%%  building 12%%  car 3%%");
    vision_model_event(&m, &e, NULL, 2110);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("the key holds three at most", t.legend_n == VISION_LEGEND_MAX && strcmp(t.legend[2].text, "building 12%") == 0);
    e = ev(VISION_EV_SEGINFO);
    snprintf(e.text, sizeof(e.text), "-");
    vision_model_event(&m, &e, NULL, 2120);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("nothing named: no key", t.legend_n == 0);
    e = ev(VISION_EV_SEGINFO);
    snprintf(e.text, sizeof(e.text), "road 41%%  something else");
    vision_model_event(&m, &e, NULL, 2130);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("words of another shape end the key where they start", t.legend_n == 1 &&
                                                                    strcmp(t.legend[0].name, "road") == 0);
    e = ev(VISION_EV_SEGINFO);
    snprintf(e.text, sizeof(e.text), "road 41%%  sky 20%%");
    vision_model_event(&m, &e, NULL, 2140);
    e = ev(VISION_EV_SEGFAIL);
    snprintf(e.text, sizeof(e.text), "model file not found");
    vision_model_event(&m, &e, NULL, 2200);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("a model that cannot run is a warning with why, and no key", t.status_warn &&
                                                                           strstr(t.status, "Cannot segment") != NULL &&
                                                                           strstr(t.status, "not found") != NULL &&
                                                                           t.legend_n == 0);
    e = ev(VISION_EV_SEGFAIL);
    vision_model_event(&m, &e, NULL, 2250);
    check("a failure with no reason still has words", m.segfail[0] != '\0');

    acts = vision_model_set_mode(&m, VISION_MODE_INSTANCES);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("INSTANCES: the same VIEW, the other mode's trouble and words gone",
          (acts & VISION_ACT_MODE) && vision_model_buttons(&m, order) == 4 && order[1] == VISION_BTN_VIEW_ORIGINAL &&
              order[3] == VISION_BTN_VIEW_MASK && vision_model_buttons_one_row(&m) && t.seg &&
              strcmp(t.mode_btn, "INSTANCES") == 0 && m.segfail[0] == '\0' && m.seginfo[0] == '\0' &&
              !t.status_warn && m.set.seg.view == VISION_SEG_OVERLAY);
    e = ev(VISION_EV_SEGINFO);
    snprintf(e.text, sizeof(e.text), "2 objects  person 2");
    vision_model_event(&m, &e, NULL, 2300);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("INSTANCES' words are a count, not a key", t.legend_n == 0);
    check("INSTANCES' boxes carry their track ids and class, with no line", t.ids && !t.lines && !t.traffic);
    vision_model_set_mode(&m, VISION_MODE_DETECT);
    vision_model_text(&m, &t, buf, sizeof(buf));
    check("leaving them leaves nothing behind", m.seginfo[0] == '\0' && m.segfail[0] == '\0' && !t.seg &&
                                                    !vision_model_buttons_one_row(&m));
    check("and the view is theirs alone", vision_model_set_view(&m, VISION_SEG_MASK) == 0);

    /* A stored SEGMENT on a helper without the model. */
    {
        struct vision_settings set;

        vision_settings_defaults(&set);
        set.mode = VISION_MODE_SEGMENT;
        vision_model_init(&m);
        vision_model_load(&m, &set);
        vision_model_open(&m);
        go_live(&m);
        e = ev(VISION_EV_CAPS);
        e.value = (1 << VISION_MODE_DETECT) | (1 << VISION_MODE_TRACK);
        vision_model_event(&m, &e, NULL, 3000);
        check("a stored SEGMENT without its model runs DETECT and stays the wish",
              m.mode == VISION_MODE_DETECT && m.set.mode == VISION_MODE_SEGMENT);
        e.value |= 1 << VISION_MODE_SEGMENT;
        vision_model_event(&m, &e, NULL, 3100);
        check("and comes back with the model", m.mode == VISION_MODE_SEGMENT);
    }
}

int main(void)
{
    test_states();
    test_classes();
    test_detector_ab();
    test_detector_365();
    test_detector_animals7();
    test_no_detector();
    test_picker();
    test_track_and_traffic();
    test_tools();
    test_read();
    test_face();
    test_recognize();
    test_segment();
    test_trails();
    test_layout();
    printf("vision_model_test: %d checks, %d failure(s)\n", checks, failed);
    return failed > 0;
}
