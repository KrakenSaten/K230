/*
 * Vision's state. See vision_model.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "vision_model.h"

#include "pocketvision/vision_labels.h"
#include "pocketvision/vision_swatch.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static void add(char *buf, size_t len, size_t *off, const char *fmt, ...) __attribute__((format(printf, 4, 5)));

#define VISION_STALL_AFTER_MS 2000
#define VISION_OWNER_VIEWS 5   /* the views an enrolment takes (the helper's VISION_OWNER_SAMPLES) */

/* Sheet cell codes (vision_model_sheet_tap). */
#define CODE_MODE 100      /* + enum vision_mode */
#define CODE_LINE 200      /* + enum vision_line_mode */
#define CODE_SPEED 210     /* + enum vision_speed_mode */
#define CODE_DIST_PREV 220
#define CODE_DIST_SHOW 221
#define CODE_DIST_NEXT 222
#define CODE_LABELS 230
#define CODE_SPEEDS 231
#define CODE_TRAILS 232
#define CODE_RANGE 240     /* + enum vision_range */
#define CODE_CLASS_PREV 250
#define CODE_CLASS_NEXT 251
#define CODE_CLASS_DONE 252

static const char *const tol_names[VISION_TOLS] = { "TOL: LOW", "TOL: MED", "TOL: HIGH" };
static const char *const range_names[VISION_RANGES] = { "NEAR", "NORMAL", "FAR" };
static const char *const range_words[VISION_RANGES] = { "near", "normal", "far" };
static const char *const traffic_names[VISION_PROTO_TRAFFIC_CLASSES] = {
    "car", "truck", "bus", "moto", "bike", "person",
};
static const char *const line_names[VISION_LINE_MODES] = { "OFF", "ACROSS", "DOWN" };
static const char *const speed_names[VISION_SPEED_MODES] = { "OFF", "NARROW", "WIDE" };
/* The button names the detector itself: "MODEL: R0 · Beta" does not fit a
 * landscape button. */
static const char *const model_names[VISION_DETECTORS] = { "R0 · Beta", "GENERAL 80", "GENERAL 365", "ANIMALS 7" };
static const char *const loading_names[VISION_DETECTORS] = { "LOADING R0", "LOADING GENERAL", "LOADING 365",
                                                             "LOADING ANIMALS" };
static const char *const opening_names[VISION_DETECTORS] = {
    "Opening the camera and the R0 · Beta detector",
    "Opening the camera and the GENERAL 80 detector",
    "Opening the camera and the GENERAL 365 detector",
    "Opening the camera and the ANIMALS 7 detector",
};

/* GENERAL 365's names on a CLASSES page: 25 pages, none longer than the
 * sheet's body. */
#define VISION_O365_PAGE 15

/* What a helper with a detector runs, when it has not said otherwise. */
#define AVAIL_DETECTOR ((1u << VISION_MODE_DETECT) | (1u << VISION_MODE_TRACK) | (1u << VISION_MODE_TRAFFIC) | \
                        (1u << VISION_MODE_COLOR) | (1u << VISION_MODE_EDGE) | (1u << VISION_MODE_TRACE))

void vision_model_init(struct vision_model *m)
{
    memset(m, 0, sizeof(*m));
    m->state = VISION_INIT;
    vision_settings_defaults(&m->set);
    m->mode = m->set.mode;
    m->avail = AVAIL_DETECTOR;
    m->sample_x = -1;
    m->sample_y = -1;
    m->probe_x = -1;
    m->probe_y = -1;
    m->det_active = -1;
    m->det_loading = -1;
    m->det_fallback = -1;
}

void vision_model_load(struct vision_model *m, const struct vision_settings *s)
{
    m->set = *s;
    vision_settings_sanitize(&m->set);
    m->mode = m->set.mode;
}

/* ---- the detector A/B ---------------------------------------------------------------- */

static bool det_present(const struct vision_model *m, int d)
{
    return d >= 0 && d < VISION_DETECTORS && (m->det_files & (1u << d)) != 0;
}

/* The detector a MODEL tap names when no other is on the unit: R0 and
 * GENERAL 80 each other, GENERAL 365 R0. */
static int det_other(int d)
{
    return d == VISION_DET_R0 ? VISION_DET_UPSTREAM : VISION_DET_R0;
}

/* The detector MODEL goes to from d: the next one in `present` in the order
 * R0, GENERAL 80, GENERAL 365, ANIMALS 7 and round again; -1 when no other is
 * there. */
static int det_next(uint32_t present, int d)
{
    int i;

    for (i = 1; i < VISION_DETECTORS; i++) {
        int n = (d + i) % VISION_DETECTORS;

        if (present & (1u << n)) {
            return n;
        }
    }
    return -1;
}

/* Where a failure to load d goes back to: the first of R0, GENERAL 80,
 * GENERAL 365 and ANIMALS 7 on the unit that is not d, or -1. */
static int det_back(const struct vision_model *m, int d)
{
    int i;

    for (i = 0; i < VISION_DETECTORS; i++) {
        if (i != d && det_present(m, i)) {
            return i;
        }
    }
    return -1;
}

void vision_model_set_labels(struct vision_model *m, const struct vision_labels *l)
{
    if (l) {
        m->labels = *l;
    } else {
        memset(&m->labels, 0, sizeof(m->labels));
    }
    m->labels_gen++;
}

void vision_model_set_detector_files(struct vision_model *m, uint32_t present)
{
    m->det_files = present & ((1u << VISION_DETECTORS) - 1u);
}

int vision_model_detector_to_load(const struct vision_model *m)
{
    return m->det_files ? m->det_loading : -1;
}

/* A helper started again on detector d, going back to `fallback` should d
 * not load: everything the old one showed and counted is gone with it. */
static unsigned load_detector(struct vision_model *m, int d, int fallback)
{
    struct vision_model keep = *m;

    vision_model_init(m);
    m->set = keep.set;
    m->mode = keep.set.mode;
    m->det_files = keep.det_files;
    m->det_loading = d;
    m->det_fallback = fallback;
    memcpy(m->det_fail, keep.det_fail, sizeof(m->det_fail));
    m->det_fail_ms = keep.det_fail_ms;
    return VISION_ACT_OPEN;
}

/* The detector being loaded did not: say so, and go back to the fallback
 * when there is one (only once: the fallback has none). 0 when there is
 * nowhere to go, and the caller fails as it would have. */
static unsigned det_failed(struct vision_model *m, const char *why)
{
    int back = m->det_fallback;
    int was = m->det_loading;

    m->det_fail_ms = 0;
    if (back < 0 || back == was || !det_present(m, back)) {
        snprintf(m->det_fail, sizeof(m->det_fail), "%s could not be loaded: %s",
                 vision_detector_name((enum vision_detector)was), why);
        return 0;
    }
    snprintf(m->det_fail, sizeof(m->det_fail), "%s could not be loaded: %s. Back on %s.",
             vision_detector_name((enum vision_detector)was), why, vision_detector_name((enum vision_detector)back));
    return load_detector(m, back, -1);
}

unsigned vision_model_model_button(struct vision_model *m, uint32_t present)
{
    int to;
    unsigned acts;

    if (!m->det_files || m->state != VISION_LIVE || m->det_active < 0) {
        return 0;
    }
    to = det_next(present, m->det_active);
    if (to < 0) {
        to = det_other(m->det_active);
        snprintf(m->det_fail, sizeof(m->det_fail), "%s is not on this unit",
                 vision_detector_name((enum vision_detector)to));
        m->det_fail_ms = 0;
        return 0;
    }
    acts = load_detector(m, to, m->det_active);
    m->det_fail[0] = '\0';
    m->det_fail_ms = 0;
    return acts;
}

unsigned vision_model_open(struct vision_model *m)
{
    struct vision_model keep = *m;

    vision_model_init(m);
    m->set = keep.set;
    m->mode = keep.set.mode;
    /* A sheet the owner opened stays open while Vision starts (an error
     * closes it). */
    m->sheet = keep.sheet;
    m->det_files = keep.det_files;
    if (m->det_files) {
        /* The detector last confirmed, or another when its file has gone;
         * either way another is where a failure goes back to. */
        int d = vision_detector_pick(m->set.detector, m->det_files);

        if (d != (int)m->set.detector) {
            snprintf(m->det_fail, sizeof(m->det_fail), "%s is not on this unit. Using %s.",
                     vision_detector_name(m->set.detector), vision_detector_name((enum vision_detector)d));
        }
        m->det_loading = d;
        m->det_fallback = det_back(m, d);
    }
    return VISION_ACT_OPEN;
}

static void fail(struct vision_model *m, enum vision_state st, const char *text)
{
    m->state = st;
    m->live = false;
    m->stalled = false;
    m->sheet = VISION_SHEET_NONE;
    snprintf(m->error, sizeof(m->error), "%.*s", (int)sizeof(m->error) - 1, text ? text : "");
}

static void clear_counts(struct vision_model *m)
{
    m->count_a = 0;
    m->count_b = 0;
    m->faces_seen = 0;
    memset(&m->traffic, 0, sizeof(m->traffic));
    memset(&m->recent, 0, sizeof(m->recent));
    m->recent_valid = false;
}

static void clear_pixels(struct vision_model *m)
{
    memset(&m->pixels, 0, sizeof(m->pixels));
    m->color_valid = false;
    m->swatch_valid = false;
    m->edge_valid = false;
    m->trace_valid = false;
}

bool vision_model_pixel_mode(const struct vision_model *m)
{
    return m->mode == VISION_MODE_COLOR || m->mode == VISION_MODE_EDGE || m->mode == VISION_MODE_TRACE;
}

bool vision_model_offered(const struct vision_model *m, enum vision_mode mode)
{
    return (int)mode >= 0 && mode < VISION_MODES && (m->avail & (1u << mode)) != 0;
}

bool vision_model_detector(const struct vision_model *m)
{
    return vision_model_offered(m, VISION_MODE_DETECT);
}

/* The mode in force follows the setting when the helper offers it, and
 * falls back to DETECT when it does not (a unit without the text model),
 * or to the first mode offered when the detector is missing too: the
 * setting itself stays, so the owner's choice comes back with the model. */
static void resolve_mode(struct vision_model *m)
{
    int i;

    if (vision_model_offered(m, m->set.mode)) {
        m->mode = m->set.mode;
        return;
    }
    m->mode = VISION_MODE_DETECT;
    if (vision_model_offered(m, VISION_MODE_DETECT)) {
        return;
    }
    for (i = 0; i < VISION_MODES; i++) {
        if (vision_model_offered(m, (enum vision_mode)i)) {
            m->mode = (enum vision_mode)i;
            return;
        }
    }
}

/* Everything a new mode leaves behind. */
static void mode_changed(struct vision_model *m)
{
    clear_counts(m);
    clear_pixels(m);
    memset(&m->text, 0, sizeof(m->text));
    m->text_valid = false;
    m->hold = false;
    m->readfail[0] = '\0';
    m->facefail[0] = '\0';
    m->segfail[0] = '\0';
    m->seginfo[0] = '\0';
    m->faces_seen = 0;
    m->face_top_id = 0;
    memset(&m->who, 0, sizeof(m->who));
    m->who_valid = false;
    m->enrolling = false;
    m->enrol_k = 0;
    m->enrolfail[0] = '\0';
    m->recogfail[0] = '\0';
    m->forget_armed = false;
    m->forget_armed_ms = 0;
    m->active_tracks = 0;
    m->shown_objects = 0;
    m->shown_classes = 0;
    m->have_target = false;
    m->sample_x = -1;
    m->sample_y = -1;
    m->probe_x = -1;
    m->probe_y = -1;
    m->in_view[0] = '\0';
    if (m->sheet == VISION_SHEET_CLASSES) {
        m->sheet = VISION_SHEET_NONE;
    }
}

static unsigned when_live(const struct vision_model *m, unsigned acts)
{
    return m->state == VISION_LIVE ? acts : 0;
}

/* The name of a box's class: INSTANCES' own model names COCO's eighty
 * whatever detector is loaded; otherwise the detector's list - its own
 * (vision_labels.h) when it has one, else the compiled one for its count. */
const char *vision_model_class_label(const struct vision_model *m, uint32_t cls)
{
    return m->mode == VISION_MODE_INSTANCES ? vision_label(cls) : vision_labels_name(&m->labels, m->classes, cls);
}

/* The detector's own names are in force: a sidecar that names exactly its
 * classes. */
static bool own_labels(const struct vision_model *m)
{
    return m->labels.count > 0 && m->labels.count == m->classes;
}

/* A class name as the screen says it: "cell-phone" is "cell phone". */
static void label_words(const char *label, char *out, size_t len)
{
    size_t i;

    snprintf(out, len, "%s", label);
    for (i = 0; out[i]; i++) {
        if (out[i] == '-') {
            out[i] = ' ';
        }
    }
}

/* DETECT: the classes on the last det line, the most boxes first, at most
 * four named ("person 2, cup 1, +3 more"). */
static void in_view(struct vision_model *m, const struct vision_shown *t, int n)
{
    uint32_t cls[VISION_MAX_SHOWN];
    int cnt[VISION_MAX_SHOWN];
    int k = 0;
    int i;
    int j;
    size_t off = 0;

    for (i = 0; i < n && i < VISION_MAX_SHOWN; i++) {
        for (j = 0; j < k && cls[j] != t[i].cls; j++) {
        }
        if (j == k) {
            cls[k] = t[i].cls;
            cnt[k++] = 0;
        }
        cnt[j]++;
    }
    /* Most first, then by class index: a stable order between frames. */
    for (i = 1; i < k; i++) {
        for (j = i; j > 0 && (cnt[j] > cnt[j - 1] || (cnt[j] == cnt[j - 1] && cls[j] < cls[j - 1])); j--) {
            uint32_t c = cls[j];
            int v = cnt[j];

            cls[j] = cls[j - 1];
            cnt[j] = cnt[j - 1];
            cls[j - 1] = c;
            cnt[j - 1] = v;
        }
    }
    m->in_view[0] = '\0';
    for (i = 0; i < k && i < 4; i++) {
        char name[24];
        int w;

        label_words(vision_model_class_label(m, cls[i]), name, sizeof(name));
        w = snprintf(m->in_view + off, sizeof(m->in_view) - off, "%s%s %d", i ? ", " : "", name, cnt[i]);
        if (w < 0 || (size_t)w >= sizeof(m->in_view) - off) {
            break;
        }
        off += (size_t)w;
    }
    if (k > 4) {
        snprintf(m->in_view + off, sizeof(m->in_view) - off, ", +%d more", k - 4);
    }
}

/* ---- what the detector in force can name ------------------------------------------- */

bool vision_model_r0_only(const struct vision_model *m)
{
    return m->det_active == VISION_DET_R0;
}

int vision_model_class_pages(const struct vision_model *m)
{
    /* R0's six on one page; COCO's eighty a supercategory a page;
     * Objects365's 365 (no groups) VISION_O365_PAGE a page. */
    if (vision_model_r0_only(m) || own_labels(m)) {
        return 1;
    }
    if (m->classes == VISION_COCO_CLASSES) {
        return VISION_COCO_GROUPS;
    }
    return m->classes == VISION_O365_CLASSES ? (VISION_O365_CLASSES + VISION_O365_PAGE - 1) / VISION_O365_PAGE : 1;
}

unsigned vision_model_classes_button(struct vision_model *m)
{
    if (m->mode != VISION_MODE_DETECT) {
        return 0;
    }
    m->sheet = m->sheet == VISION_SHEET_CLASSES ? VISION_SHEET_NONE : VISION_SHEET_CLASSES;
    m->class_page = 0;
    return 0;
}

/* ---- COLOR's square ----------------------------------------------------------------- */

unsigned vision_model_probe_at(struct vision_model *m, int32_t x, int32_t y)
{
    if (m->mode != VISION_MODE_COLOR || x < 0 || y < 0) {
        return 0;
    }
    m->probe_x = x;
    m->probe_y = y;
    m->swatch_valid = false;
    return when_live(m, VISION_ACT_PROBE);
}

unsigned vision_model_probe_centre(struct vision_model *m)
{
    m->probe_x = -1;
    m->probe_y = -1;
    m->swatch_valid = false;
    return m->mode == VISION_MODE_COLOR ? when_live(m, VISION_ACT_PROBE) : 0;
}

unsigned vision_model_match_button(struct vision_model *m)
{
    if (m->mode != VISION_MODE_COLOR) {
        return 0;
    }
    if (m->have_target) {
        m->have_target = false;
        m->color_valid = false;
        return when_live(m, VISION_ACT_TARGET);
    }
    if (!m->swatch_valid) {
        return 0;
    }
    /* The colour read, as shown on the swatch, is the one to match. */
    m->target[0] = m->pixels.swatch.r;
    m->target[1] = m->pixels.swatch.g;
    m->target[2] = m->pixels.swatch.b;
    m->have_target = true;
    m->color_valid = false;
    return when_live(m, VISION_ACT_TARGET);
}

/* The mode and everything that goes with it, for the helper. */
static unsigned mode_acts(const struct vision_model *m)
{
    return VISION_ACT_MODE |
           when_live(m, VISION_ACT_LINE | VISION_ACT_SPEED | VISION_ACT_DISTANCE | VISION_ACT_PIXELS | VISION_ACT_RANGE);
}

unsigned vision_model_event(struct vision_model *m, const struct vision_event *ev,
                            const struct vision_session *s, int64_t now_ms)
{
    unsigned acts = 0;

    switch (ev->kind) {
    case VISION_EV_READY:
        /* The A/B detector asked for is not there after all (the helper
         * names its model "none"): go back to the one before it. */
        if (m->state == VISION_INIT && m->det_files && m->det_loading >= 0 && strcmp(ev->name, "none") == 0) {
            acts = det_failed(m, "its file is not there");
            if (acts) {
                break;
            }
        }
        if (m->state == VISION_INIT) {
            m->state = VISION_LIVE;
            m->simulated = ev->simulated;
            snprintf(m->camera, sizeof(m->camera), "%.*s", (int)sizeof(m->camera) - 1, ev->text);
            snprintf(m->model_name, sizeof(m->model_name), "%.*s", (int)sizeof(m->model_name) - 1,
                     ev->name);
            m->preview_w = ev->w;
            m->preview_h = ev->h;
            m->classes = (uint32_t)ev->value;
            m->last_frame_ms = now_ms;
            /* A new helper numbers its tracks from the start. */
            m->face_top_id = 0;
            /* The A/B detector is in force only now, and only now kept. */
            if (m->det_files && m->det_loading >= 0 && strcmp(ev->name, "none") != 0) {
                m->det_active = m->det_loading;
                m->det_fallback = -1;
                if (m->set.detector != (enum vision_detector)m->det_active) {
                    m->set.detector = (enum vision_detector)m->det_active;
                    acts |= VISION_ACT_SAVE;
                }
            }
            /* Everything the helper has to know, whatever it defaults to. */
            acts |= VISION_ACT_STREAM | VISION_ACT_MODE | VISION_ACT_LINE | VISION_ACT_SPEED |
                    VISION_ACT_DISTANCE | VISION_ACT_PIXELS | VISION_ACT_RANGE;
        }
        break;
    case VISION_EV_CAPS:
        if (m->state == VISION_INIT || m->state == VISION_LIVE) {
            enum vision_mode was = m->mode;

            m->avail = (uint32_t)ev->value & ((1u << VISION_MODES) - 1u);
            resolve_mode(m);
            if (m->mode != was) {
                mode_changed(m);
                acts |= mode_acts(m);
            }
        }
        break;
    case VISION_EV_FRAME:
        if (m->state == VISION_LIVE) {
            m->live = true;
            m->stalled = false;
            m->last_frame_ms = now_ms;
        }
        break;
    case VISION_EV_DET:
        m->last_frame_ms = now_ms;
        if (s) {
            int n = 0;
            int i;
            int j;
            int active = 0;
            int classes = 0;
            const struct vision_shown *t = vision_session_tracks(s, &n, NULL);

            for (i = 0; i < n; i++) {
                active += t[i].id != 0;
                for (j = 0; j < i && t[j].cls != t[i].cls; j++) {
                }
                classes += j == i;
            }
            m->active_tracks = active;
            m->shown_objects = n;
            m->shown_classes = classes;
            if (m->mode == VISION_MODE_DETECT) {
                in_view(m, t, n);
            }
            if (m->mode == VISION_MODE_FACE) {
                /* A face counts once, when it first gets an id. */
                uint32_t top = m->face_top_id;

                for (i = 0; i < n; i++) {
                    if (t[i].id > m->face_top_id) {
                        m->faces_seen++;
                        top = t[i].id > top ? t[i].id : top;
                    }
                }
                m->face_top_id = top;
            }
        }
        break;
    case VISION_EV_COUNT:
        if (s) {
            vision_session_counts(s, &m->count_a, &m->count_b);
        }
        break;
    case VISION_EV_TRAFFIC:
        if (s) {
            m->traffic = *vision_session_traffic(s);
            m->traffic_valid = true;
        }
        break;
    case VISION_EV_RECENT:
        if (s) {
            m->recent = *vision_session_recent(s);
            m->recent_valid = true;
        }
        break;
    case VISION_EV_TEXT:
        /* A held result stays: the owner is reading it. */
        if (s && m->mode == VISION_MODE_READ && !m->hold) {
            m->text = *vision_session_text(s);
            m->text_valid = true;
            m->readfail[0] = '\0';
        }
        break;
    case VISION_EV_READFAIL:
        snprintf(m->readfail, sizeof(m->readfail), "%s", ev->text[0] ? ev->text : "the text models failed");
        break;
    case VISION_EV_FACEFAIL:
        snprintf(m->facefail, sizeof(m->facefail), "%s", ev->text[0] ? ev->text : "the face model failed");
        break;
    case VISION_EV_SEGINFO:
        snprintf(m->seginfo, sizeof(m->seginfo), "%s", ev->text);
        break;
    case VISION_EV_SEGFAIL:
        snprintf(m->segfail, sizeof(m->segfail), "%s", ev->text[0] ? ev->text : "the model failed");
        break;
    case VISION_EV_RECOGFAIL:
        snprintf(m->recogfail, sizeof(m->recogfail), "%s", ev->text[0] ? ev->text : "the face models failed");
        m->enrolling = false;
        break;
    case VISION_EV_WHO:
        if (s && m->mode == VISION_MODE_RECOGNIZE) {
            m->who = *vision_session_who(s);
            m->who_valid = true;
        }
        break;
    case VISION_EV_OWNER:
        m->owner_known = true;
        m->have_owner = ev->value == 1;
        m->owner_views = ev->w;
        /* An owner said while enrolling is the enrolment's end. */
        m->enrolling = false;
        if (!m->have_owner) {
            memset(&m->who, 0, sizeof(m->who));
        }
        break;
    case VISION_EV_ENROL:
        if (m->mode == VISION_MODE_RECOGNIZE) {
            m->enrolling = ev->w < ev->h;
            m->enrol_k = ev->w;
            m->enrol_n = ev->h;
            m->enrolfail[0] = '\0';
        }
        break;
    case VISION_EV_ENROLFAIL:
        m->enrolling = false;
        snprintf(m->enrolfail, sizeof(m->enrolfail), "%s", ev->text[0] ? ev->text : "enrolment failed");
        break;
    case VISION_EV_COLOR:
        /* A report from before CLEAR, or of an earlier MATCH (still on the
         * way), brings no target back; a sample asked for
         * (vision_model_sample_at) sets one. */
        if (s && (m->sample_x >= 0 ||
                  (m->have_target && vision_session_pixels(s)->color.r == m->target[0] &&
                   vision_session_pixels(s)->color.g == m->target[1] &&
                   vision_session_pixels(s)->color.b == m->target[2]))) {
            m->pixels.color = vision_session_pixels(s)->color;
            m->color_valid = true;
            m->have_target = true;
            /* The helper's target, also when it sampled it itself. */
            m->target[0] = m->pixels.color.r;
            m->target[1] = m->pixels.color.g;
            m->target[2] = m->pixels.color.b;
            m->sample_x = -1;
            m->sample_y = -1;
        }
        break;
    case VISION_EV_SWATCH:
        if (s) {
            m->pixels.swatch = vision_session_pixels(s)->swatch;
            m->swatch_valid = true;
        }
        break;
    case VISION_EV_EDGE:
        if (s) {
            m->pixels.edge_pm = vision_session_pixels(s)->edge_pm;
            m->edge_valid = true;
        }
        break;
    case VISION_EV_TRACE:
        if (s) {
            m->pixels.trace = vision_session_pixels(s)->trace;
            m->trace_valid = true;
        }
        break;
    case VISION_EV_STATS:
        if (s) {
            m->stats = *vision_session_stats(s);
            m->stats_valid = true;
            m->bad_tensors = m->stats.bad;
        }
        break;
    case VISION_EV_STALL:
        if (m->state == VISION_LIVE) {
            m->stalled = true;
        }
        break;
    case VISION_EV_NODEVICE:
        fail(m, VISION_NO_DEVICE, ev->text[0] ? ev->text : "No camera was found");
        break;
    case VISION_EV_NOMODEL:
        if (m->det_files && m->det_loading >= 0) {
            acts = det_failed(m, ev->text[0] ? ev->text : "it does not open");
            if (acts) {
                break;
            }
            fail(m, VISION_NO_DEVICE, m->det_fail);
            break;
        }
        fail(m, VISION_NO_DEVICE, ev->text[0] ? ev->text : "The detector could not be opened");
        break;
    case VISION_EV_ERROR:
        if (strncmp(ev->text, "busy", 4) == 0) {
            fail(m, VISION_ERROR, "The camera is in use");
        } else if (strncmp(ev->text, "exec", 4) == 0) {
            fail(m, VISION_ERROR, "The vision helper is missing");
        } else if (strncmp(ev->text, "model", 5) == 0) {
            fail(m, VISION_ERROR, "The detector stopped making sense");
        } else if (strncmp(ev->text, "infer", 5) == 0) {
            fail(m, VISION_ERROR, "The detector failed on a frame");
        } else {
            fail(m, VISION_ERROR, ev->text);
        }
        break;
    case VISION_EV_LOST:
        fail(m, VISION_ERROR, "The camera went away");
        break;
    case VISION_EV_EXITED:
        /* A helper that went away while it was opening an A/B detector
         * (the runtime crashed on it, or it took too long) is that detector
         * failing to load. */
        if (m->state == VISION_INIT && m->det_files && m->det_loading >= 0 && m->det_fallback >= 0) {
            acts = det_failed(m, ev->reason == VISION_EXIT_CRASHED ? "the helper crashed opening it"
                                                                   : "the helper ended opening it");
            if (acts) {
                break;
            }
        }
        if (m->state == VISION_INIT || m->state == VISION_LIVE) {
            switch (ev->reason) {
            case VISION_EXIT_HUNG: fail(m, VISION_ERROR, "The camera is not responding"); break;
            case VISION_EXIT_CRASHED: fail(m, VISION_ERROR, "The vision helper crashed"); break;
            case VISION_EXIT_PROTOCOL: fail(m, VISION_ERROR, "The vision helper misbehaved"); break;
            default: fail(m, VISION_ERROR, "The vision helper ended"); break;
            }
        }
        break;
    default:
        break;
    }
    return acts;
}

bool vision_model_tick(struct vision_model *m, int64_t now_ms)
{
    /* A detector that could not be loaded: said from its first tick, for
     * VISION_DET_FAIL_SHOW_MS once Vision is live again. */
    if (m->det_fail[0] && m->det_fail_ms == 0) {
        m->det_fail_ms = now_ms;
    } else if (m->det_fail[0] && m->state == VISION_LIVE && now_ms - m->det_fail_ms >= VISION_DET_FAIL_SHOW_MS) {
        m->det_fail[0] = '\0';
        m->det_fail_ms = 0;
        return true;
    }
    /* An armed FORGET: from its first tick, for VISION_FORGET_ARM_MS. */
    if (m->forget_armed && m->forget_armed_ms == 0) {
        m->forget_armed_ms = now_ms;
    } else if (m->forget_armed && now_ms - m->forget_armed_ms >= VISION_FORGET_ARM_MS) {
        m->forget_armed = false;
        m->forget_armed_ms = 0;
        return true;
    }
    if (m->state == VISION_LIVE && m->live && !m->stalled &&
        now_ms - m->last_frame_ms >= VISION_STALL_AFTER_MS) {
        m->stalled = true;
        return true;
    }
    return false;
}

unsigned vision_model_set_mode(struct vision_model *m, enum vision_mode mode)
{
    if (!vision_model_offered(m, mode)) {
        return 0;
    }
    m->sheet = VISION_SHEET_NONE;
    if (mode == m->mode && mode == m->set.mode) {
        return 0;
    }
    m->set.mode = mode;
    m->mode = mode;
    /* A new way of looking is a new count, on the helper too. */
    mode_changed(m);
    return mode_acts(m) | VISION_ACT_SAVE;
}

unsigned vision_model_mode_button(struct vision_model *m)
{
    m->sheet = m->sheet == VISION_SHEET_MODES ? VISION_SHEET_NONE : VISION_SHEET_MODES;
    return 0;
}

unsigned vision_model_setup_button(struct vision_model *m)
{
    if (m->mode != VISION_MODE_TRAFFIC) {
        return 0;
    }
    m->sheet = m->sheet == VISION_SHEET_SETUP ? VISION_SHEET_NONE : VISION_SHEET_SETUP;
    return 0;
}

unsigned vision_model_sheet_close(struct vision_model *m)
{
    m->sheet = VISION_SHEET_NONE;
    return 0;
}

enum vision_line_mode vision_model_line(const struct vision_model *m)
{
    switch (m->mode) {
    case VISION_MODE_TRACK:
        return m->set.track.line;
    case VISION_MODE_TRAFFIC:
        return m->set.traffic.line;
    default:
        return VISION_LINE_OFF;
    }
}

static unsigned set_line(struct vision_model *m, enum vision_line_mode line)
{
    if (m->mode == VISION_MODE_TRACK) {
        m->set.track.line = line;
    } else if (m->mode == VISION_MODE_TRAFFIC) {
        m->set.traffic.line = line;
        if (line != VISION_LINE_OFF) {
            m->set.traffic.orient = line;
        }
    } else {
        return 0;
    }
    clear_counts(m);
    /* The speed lines lie the way the counting line does. */
    return when_live(m, VISION_ACT_LINE | VISION_ACT_SPEED) | VISION_ACT_SAVE;
}

unsigned vision_model_line_next(struct vision_model *m)
{
    return set_line(m, (enum vision_line_mode)((vision_model_line(m) + 1) % VISION_LINE_MODES));
}

unsigned vision_model_trails_next(struct vision_model *m)
{
    if (m->mode == VISION_MODE_TRACK) {
        m->set.track.trails = !m->set.track.trails;
    } else if (m->mode == VISION_MODE_TRAFFIC) {
        m->set.traffic.trails = !m->set.traffic.trails;
    } else {
        return 0;
    }
    /* The screen's alone: nothing to tell the helper. */
    return VISION_ACT_SAVE;
}

unsigned vision_model_enrol_button(struct vision_model *m)
{
    if (m->mode != VISION_MODE_RECOGNIZE || m->state != VISION_LIVE) {
        return 0;
    }
    m->forget_armed = false;
    m->forget_armed_ms = 0;
    m->enrolfail[0] = '\0';
    m->enrolling = !m->enrolling;
    m->enrol_k = 0;
    return VISION_ACT_ENROL;
}

unsigned vision_model_forget_button(struct vision_model *m)
{
    if (m->mode != VISION_MODE_RECOGNIZE || m->state != VISION_LIVE || !m->have_owner) {
        return 0;
    }
    if (!m->forget_armed) {
        m->forget_armed = true;
        m->forget_armed_ms = 0;
        return 0;
    }
    m->forget_armed = false;
    m->forget_armed_ms = 0;
    m->have_owner = false;
    m->owner_views = 0;
    m->enrolling = false;
    memset(&m->who, 0, sizeof(m->who));
    return VISION_ACT_FORGET;
}

void vision_model_who_label(const struct vision_model *m, uint32_t id, char *out, size_t len)
{
    int i;

    if (!out || len == 0) {
        return;
    }
    snprintf(out, len, "face");
    if (!m->who_valid || !m->have_owner || id == 0) {
        return;
    }
    for (i = 0; i < m->who.n; i++) {
        if (m->who.t[i].id == id) {
            snprintf(out, len, "%s %u%%", m->who.t[i].owner ? "OWNER" : "unknown", m->who.t[i].score / 10u);
            return;
        }
    }
}

unsigned vision_model_hold_next(struct vision_model *m)
{
    if (m->mode != VISION_MODE_READ) {
        return 0;
    }
    m->hold = !m->hold;
    return 0;
}

void vision_model_text_ascii(const char *utf8, char *out, size_t len)
{
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)utf8;

    if (!out || len == 0) {
        return;
    }
    while (p && *p && o + 1 < len) {
        if (*p < 0x80) {
            out[o++] = *p >= 0x20 && *p < 0x7f ? (char)*p : '?';
            p++;
            continue;
        }
        /* One character of several bytes: a lead byte and its
         * continuations. */
        out[o++] = '?';
        p++;
        while ((*p & 0xc0) == 0x80) {
            p++;
        }
    }
    out[o] = '\0';
}

unsigned vision_model_set_range(struct vision_model *m, enum vision_range r)
{
    if ((int)r < 0 || r >= VISION_RANGES || r == m->set.traffic.range) {
        return 0;
    }
    m->set.traffic.range = r;
    m->traffic.cur_kmh10 = 0;
    return when_live(m, VISION_ACT_RANGE) | VISION_ACT_SAVE;
}

const char *vision_model_range_word(const struct vision_model *m)
{
    enum vision_range r = m->set.traffic.range;

    return range_words[(int)r >= 0 && r < VISION_RANGES ? r : VISION_RANGE_NORMAL];
}

const char *vision_model_range_name(enum vision_range r)
{
    return range_names[(int)r >= 0 && r < VISION_RANGES ? r : VISION_RANGE_NORMAL];
}

static unsigned set_speed(struct vision_model *m, enum vision_speed_mode speed)
{
    m->set.traffic.speed = speed;
    m->traffic.cur_kmh10 = 0;
    return when_live(m, VISION_ACT_SPEED) | VISION_ACT_SAVE;
}

unsigned vision_model_speed_next(struct vision_model *m)
{
    return set_speed(m, (enum vision_speed_mode)((m->set.traffic.speed + 1) % VISION_SPEED_MODES));
}

static unsigned set_distance(struct vision_model *m, int idx)
{
    m->set.traffic.distance_idx = (idx + VISION_DISTANCES) % VISION_DISTANCES;
    m->traffic.cur_kmh10 = 0;
    return when_live(m, VISION_ACT_DISTANCE) | VISION_ACT_SAVE;
}

unsigned vision_model_distance_next(struct vision_model *m)
{
    return set_distance(m, m->set.traffic.distance_idx + 1);
}

unsigned vision_model_distance_prev(struct vision_model *m)
{
    return set_distance(m, m->set.traffic.distance_idx - 1);
}

unsigned vision_model_reset(struct vision_model *m)
{
    clear_counts(m);
    return when_live(m, VISION_ACT_RESET);
}

unsigned vision_model_sample_at(struct vision_model *m, int32_t x, int32_t y)
{
    if (m->mode != VISION_MODE_COLOR || x < 0 || y < 0) {
        return 0;
    }
    m->sample_x = x;
    m->sample_y = y;
    return when_live(m, VISION_ACT_SAMPLE);
}

unsigned vision_model_sample_middle(struct vision_model *m, uint32_t view_w, uint32_t view_h)
{
    return vision_model_sample_at(m, (int32_t)(view_w / 2), (int32_t)(view_h / 2));
}

unsigned vision_model_tol_next(struct vision_model *m)
{
    m->set.color.tol_idx = (m->set.color.tol_idx + 1) % VISION_TOLS;
    return when_live(m, VISION_ACT_PIXELS) | VISION_ACT_SAVE;
}

unsigned vision_model_edge_next(struct vision_model *m)
{
    m->set.edge.hard = !m->set.edge.hard;
    return when_live(m, VISION_ACT_PIXELS) | VISION_ACT_SAVE;
}

unsigned vision_model_set_view(struct vision_model *m, enum vision_seg_view v)
{
    if ((int)v < 0 || v >= VISION_SEG_VIEWS || v == m->set.seg.view ||
        (m->mode != VISION_MODE_SEGMENT && m->mode != VISION_MODE_INSTANCES)) {
        return 0;
    }
    m->set.seg.view = v;
    return when_live(m, VISION_ACT_PIXELS) | VISION_ACT_SAVE;
}

unsigned vision_model_trace_next(struct vision_model *m)
{
    m->set.trace.dark = !m->set.trace.dark;
    m->trace_valid = false;
    return when_live(m, VISION_ACT_PIXELS) | VISION_ACT_SAVE;
}

/* ---- the sheet -------------------------------------------------------------------- */

static void cell(struct vision_sheet_row *r, const char *text, bool selected, bool enabled, int code)
{
    struct vision_sheet_cell *c;

    if (r->cells >= VISION_SHEET_CELLS) {
        return;
    }
    c = &r->cell[r->cells++];
    snprintf(c->text, sizeof(c->text), "%s", text);
    c->selected = selected;
    c->enabled = enabled;
    c->code = code;
}

static struct vision_sheet_row *row(struct vision_sheet_view *v, const char *caption)
{
    struct vision_sheet_row *r;

    if (v->rows >= VISION_SHEET_ROWS) {
        return NULL;
    }
    r = &v->row[v->rows++];
    memset(r, 0, sizeof(*r));
    r->caption = caption;
    return r;
}

static void sheet_modes(const struct vision_model *m, struct vision_sheet_view *v)
{
    bool dimmed = false;
    int g;

    v->title = "MODE";
    for (g = 0; g < VISION_GROUPS; g++) {
        struct vision_sheet_row *r = NULL;
        int i;

        for (i = 0; i < VISION_MODES; i++) {
            bool offered = vision_model_offered(m, (enum vision_mode)i);

            if (vision_mode_group((enum vision_mode)i) != (enum vision_group)g) {
                continue;
            }
            if (!r) {
                r = row(v, vision_group_name((enum vision_group)g));
                if (!r) {
                    return;
                }
            }
            /* A mode the helper cannot run is listed, dimmed, with no code:
             * it takes no tap and the keyboard passes it by. */
            cell(r, vision_mode_name((enum vision_mode)i), offered && m->mode == (enum vision_mode)i, offered,
                 offered ? CODE_MODE + i : -1);
            dimmed |= !offered;
        }
    }
    if (dimmed) {
        snprintf(v->body, sizeof(v->body), "%s", VISION_PICKER_DIMMED_TEXT);
    }
}

static void sheet_traffic(const struct vision_model *m, struct vision_sheet_view *v)
{
    struct vision_sheet_row *r;
    char dist[VISION_SHEET_TEXT];
    int i;

    v->title = "TRAFFIC SETUP";
    r = row(v, "DETECTION RANGE");
    for (i = 0; i < VISION_RANGES; i++) {
        cell(r, range_names[i], m->set.traffic.range == (enum vision_range)i, true, CODE_RANGE + i);
    }
    r = row(v, "COUNT LINE");
    for (i = 0; i < VISION_LINE_MODES; i++) {
        cell(r, line_names[i], m->set.traffic.line == (enum vision_line_mode)i, true, CODE_LINE + i);
    }
    r = row(v, "SPEED LINES");
    for (i = 0; i < VISION_SPEED_MODES; i++) {
        cell(r, speed_names[i], m->set.traffic.speed == (enum vision_speed_mode)i, true, CODE_SPEED + i);
    }
    r = row(v, "DISTANCE");
    snprintf(dist, sizeof(dist), "%u m", vision_model_distance_cm(m) / 100);
    cell(r, "<", false, true, CODE_DIST_PREV);
    cell(r, dist, true, false, CODE_DIST_SHOW);
    cell(r, ">", false, true, CODE_DIST_NEXT);
    /* Toggles: the choice is on when it is the primary button. */
    r = row(v, "SHOW");
    cell(r, "LABELS", m->set.traffic.labels, true, CODE_LABELS);
    cell(r, "SPEEDS", m->set.traffic.speeds, true, CODE_SPEEDS);
    cell(r, "TRAILS", m->set.traffic.trails, true, CODE_TRAILS);
}

/* CLASSES: a page of what the detector in force names, and only that. R0
 * knows six; a COCO detector eighty, a supercategory a page; GENERAL 365
 * fifteen a page. */
static void sheet_classes(const struct vision_model *m, struct vision_sheet_view *v)
{
    int pages = vision_model_class_pages(m);
    int page = m->class_page >= 0 && m->class_page < pages ? m->class_page : 0;
    const char *det = m->det_active >= 0 ? vision_detector_name((enum vision_detector)m->det_active) : "DETECTOR";
    char caption[VISION_SHEET_TEXT];
    struct vision_sheet_row *r;
    size_t off = 0;
    uint32_t first;
    uint32_t last;
    uint32_t c;
    int i;

    v->title = v->title_buf;
    if (vision_model_r0_only(m)) {
        snprintf(v->title_buf, sizeof(v->title_buf), "%s: %d CLASSES", det, VISION_R0_CLASSES);
        for (i = 0; i < VISION_R0_CLASSES; i++) {
            char name[24];

            label_words(vision_label(vision_label_r0_class(i)), name, sizeof(name));
            add(v->body, sizeof(v->body), &off, "%s%s", i ? ", " : "", name);
        }
        add(v->body, sizeof(v->body), &off, ".\nNothing else is boxed: R0 was trained on these only.");
        if (det_present(m, VISION_DET_UPSTREAM)) {
            add(v->body, sizeof(v->body), &off, " MODEL switches to GENERAL 80 for 80 classes.");
        } else if (det_present(m, VISION_DET_GENERAL365)) {
            add(v->body, sizeof(v->body), &off, " MODEL switches to GENERAL 365 for 365 classes.");
        } else {
            add(v->body, sizeof(v->body), &off, " This unit has no 80-class detector file.");
        }
        snprintf(caption, sizeof(caption), "R0 IS A BETA");
    } else if (own_labels(m)) {
        /* A detector of its own classes (ANIMALS 7): all of them, one page
         * (a sidecar holds at most VISION_LABELS_MAX). */
        snprintf(v->title_buf, sizeof(v->title_buf), "%s: %u CLASSES", det, m->classes);
        for (c = 0; c < m->classes; c++) {
            char name[24];

            label_words(m->labels.names[c], name, sizeof(name));
            add(v->body, sizeof(v->body), &off, "%s%s", c ? ", " : "", name);
        }
        add(v->body, sizeof(v->body), &off, ".\nNothing else is boxed: %s was trained on these only.", det);
        snprintf(caption, sizeof(caption), "ITS OWN LIST");
    } else if (m->classes == VISION_O365_CLASSES) {
        first = (uint32_t)page * VISION_O365_PAGE;
        last = first + VISION_O365_PAGE < VISION_O365_CLASSES ? first + VISION_O365_PAGE : VISION_O365_CLASSES;
        snprintf(v->title_buf, sizeof(v->title_buf), "CLASSES %u-%u OF %u", first + 1, last,
                 (unsigned)VISION_O365_CLASSES);
        for (c = first; c < last; c++) {
            char name[24];

            label_words(vision_label_o365(c), name, sizeof(name));
            add(v->body, sizeof(v->body), &off, "%s%s", c > first ? ", " : "", name);
        }
        add(v->body, sizeof(v->body), &off, ".\n%s boxes these 365 Objects365 classes.", det);
        snprintf(caption, sizeof(caption), "PAGE %d OF %d", page + 1, pages);
    } else if (m->classes != VISION_COCO_CLASSES) {
        snprintf(v->title_buf, sizeof(v->title_buf), "%s: %u CLASSES", det, m->classes);
        add(v->body, sizeof(v->body), &off, "This detector reports %u classes; Vision names only the 80 COCO classes.",
            m->classes);
        snprintf(caption, sizeof(caption), "UNKNOWN LIST");
    } else {
        first = vision_label_group_first(page);
        last = vision_label_group_first(page + 1);
        snprintf(v->title_buf, sizeof(v->title_buf), "%s (%u)", vision_label_group_name(page), last - first);
        for (c = first; c < last; c++) {
            char name[24];

            label_words(vision_label(c), name, sizeof(name));
            add(v->body, sizeof(v->body), &off, "%s%s", c > first ? ", " : "", name);
        }
        add(v->body, sizeof(v->body), &off, ".\n%s boxes these 80 COCO classes and nothing else.", det);
        snprintf(caption, sizeof(caption), "PAGE %d OF %d", page + 1, pages);
    }
    /* The caption is kept in the view, which outlives this. */
    snprintf(v->caption_buf, sizeof(v->caption_buf), "%s", caption);
    r = row(v, v->caption_buf);
    if (!r) {
        return;
    }
    if (pages > 1) {
        cell(r, "<", false, true, CODE_CLASS_PREV);
        cell(r, ">", false, true, CODE_CLASS_NEXT);
    }
    cell(r, "DONE", true, true, CODE_CLASS_DONE);
}

void vision_model_sheet(const struct vision_model *m, struct vision_sheet_view *out)
{
    memset(out, 0, sizeof(*out));
    out->kind = m->state == VISION_LIVE || m->state == VISION_INIT ? m->sheet : VISION_SHEET_NONE;
    out->title = "";
    if (out->kind == VISION_SHEET_MODES) {
        sheet_modes(m, out);
    } else if (out->kind == VISION_SHEET_SETUP && m->mode == VISION_MODE_TRAFFIC) {
        sheet_traffic(m, out);
    } else if (out->kind == VISION_SHEET_CLASSES && m->mode == VISION_MODE_DETECT) {
        sheet_classes(m, out);
    } else {
        out->kind = VISION_SHEET_NONE;
    }
}

unsigned vision_model_sheet_tap(struct vision_model *m, int code)
{
    if (code >= CODE_MODE && code < CODE_MODE + VISION_MODES && m->sheet == VISION_SHEET_MODES) {
        return vision_model_set_mode(m, (enum vision_mode)(code - CODE_MODE));
    }
    if (m->sheet == VISION_SHEET_CLASSES) {
        int pages = vision_model_class_pages(m);

        if (code == CODE_CLASS_PREV) {
            m->class_page = (m->class_page + pages - 1) % pages;
        } else if (code == CODE_CLASS_NEXT) {
            m->class_page = (m->class_page + 1) % pages;
        } else if (code == CODE_CLASS_DONE) {
            m->sheet = VISION_SHEET_NONE;
        }
        return 0;
    }
    if (m->sheet != VISION_SHEET_SETUP || m->mode != VISION_MODE_TRAFFIC) {
        return 0;
    }
    if (code >= CODE_LINE && code < CODE_LINE + VISION_LINE_MODES) {
        return set_line(m, (enum vision_line_mode)(code - CODE_LINE));
    }
    if (code >= CODE_SPEED && code < CODE_SPEED + VISION_SPEED_MODES) {
        return set_speed(m, (enum vision_speed_mode)(code - CODE_SPEED));
    }
    if (code == CODE_DIST_PREV) {
        return vision_model_distance_prev(m);
    }
    if (code == CODE_DIST_NEXT) {
        return vision_model_distance_next(m);
    }
    if (code >= CODE_RANGE && code < CODE_RANGE + VISION_RANGES) {
        return vision_model_set_range(m, (enum vision_range)(code - CODE_RANGE));
    }
    if (code == CODE_LABELS) {
        m->set.traffic.labels = !m->set.traffic.labels;
        return VISION_ACT_SAVE;
    }
    if (code == CODE_SPEEDS) {
        m->set.traffic.speeds = !m->set.traffic.speeds;
        return VISION_ACT_SAVE;
    }
    if (code == CODE_TRAILS) {
        return vision_model_trails_next(m);
    }
    return 0;
}

/* ---- what the helper is sent ----------------------------------------------------------- */

bool vision_model_line_pm(const struct vision_model *m, int32_t pm[4])
{
    switch (vision_model_line(m)) {
    case VISION_LINE_ACROSS:
        /* Left to right at mid-height: side B (positive) is below, so
         * ab = DOWN, ba = UP. */
        pm[0] = 0;
        pm[1] = 500;
        pm[2] = 1000;
        pm[3] = 500;
        return true;
    case VISION_LINE_DOWN:
        /* Top to bottom at mid-width: side B is to the left, so ab = LEFT,
         * ba = RIGHT. */
        pm[0] = 500;
        pm[1] = 0;
        pm[2] = 500;
        pm[3] = 1000;
        return true;
    default:
        return false;
    }
}

bool vision_model_speed_pm(const struct vision_model *m, int32_t pm[8])
{
    int32_t a;
    int32_t b;

    if (m->mode != VISION_MODE_TRAFFIC) {
        return false;
    }
    switch (m->set.traffic.speed) {
    case VISION_SPEED_NARROW:
        a = 400;
        b = 600;
        break;
    case VISION_SPEED_WIDE:
        a = 250;
        b = 750;
        break;
    default:
        return false;
    }
    if (m->set.traffic.orient == VISION_LINE_DOWN) {
        /* Two vertical lines, each top to bottom like the counting line. */
        pm[0] = a;
        pm[1] = 0;
        pm[2] = a;
        pm[3] = 1000;
        pm[4] = b;
        pm[5] = 0;
        pm[6] = b;
        pm[7] = 1000;
    } else {
        pm[0] = 0;
        pm[1] = a;
        pm[2] = 1000;
        pm[3] = a;
        pm[4] = 0;
        pm[5] = b;
        pm[6] = 1000;
        pm[7] = b;
    }
    return true;
}

uint32_t vision_model_distance_cm(const struct vision_model *m)
{
    return vision_distance_cm(m->set.traffic.distance_idx);
}

uint32_t vision_model_tol(const struct vision_model *m)
{
    return vision_tol_value(m->set.color.tol_idx);
}

uint32_t vision_model_edge_threshold(const struct vision_model *m)
{
    return m->set.edge.hard ? VISION_EDGE_HARD_THRESHOLD : 0;
}

const char *vision_model_mode_word(const struct vision_model *m)
{
    return vision_mode_word(m->mode);
}

void vision_model_count_names(const struct vision_model *m, const char **a, const char **b)
{
    if (vision_model_line(m) == VISION_LINE_DOWN) {
        *a = "LEFT";
        *b = "RIGHT";
    } else {
        *a = "DOWN";
        *b = "UP";
    }
}

int vision_model_buttons(const struct vision_model *m, enum vision_button out[VISION_BUTTONS])
{
    /* The detector's modes end with MODEL on a unit with the A/B. */
    int ab = m->det_files ? 1 : 0;

    out[0] = VISION_BTN_MODE;
    switch (m->mode) {
    case VISION_MODE_DETECT:
        /* CLASSES says what the detector can name; MODEL which one it is. */
        out[1] = VISION_BTN_CLASSES;
        out[2] = VISION_BTN_MODEL;
        return 2 + ab;
    case VISION_MODE_TRACK:
        out[1] = VISION_BTN_LINE;
        out[2] = VISION_BTN_TRAILS;
        out[3] = VISION_BTN_RESET;
        out[4] = VISION_BTN_MODEL;
        return 4 + ab;
    case VISION_MODE_TRAFFIC:
        out[1] = VISION_BTN_SETUP;
        out[2] = VISION_BTN_RESET;
        out[3] = VISION_BTN_MODEL;
        return 3 + ab;
    case VISION_MODE_COLOR:
        out[1] = VISION_BTN_SAMPLE;
        out[2] = VISION_BTN_TOL;
        return 3;
    case VISION_MODE_EDGE:
        out[1] = VISION_BTN_EDGE;
        return 2;
    case VISION_MODE_SEGMENT:
    case VISION_MODE_INSTANCES:
        /* The view, as a selector: every choice on show, one tap each. */
        out[1] = VISION_BTN_VIEW_ORIGINAL;
        out[2] = VISION_BTN_VIEW_OVERLAY;
        out[3] = VISION_BTN_VIEW_MASK;
        return 4;
    case VISION_MODE_TRACE:
        out[1] = VISION_BTN_TRACE;
        return 2;
    case VISION_MODE_READ:
        out[1] = VISION_BTN_HOLD;
        return 2;
    case VISION_MODE_FACE:
        out[1] = VISION_BTN_RESET;
        return 2;
    case VISION_MODE_RECOGNIZE:
        out[1] = VISION_BTN_ENROL;
        out[2] = VISION_BTN_FORGET;
        return 3;
    default:
        return 1;
    }
}

bool vision_model_buttons_one_row(const struct vision_model *m)
{
    return m->mode == VISION_MODE_SEGMENT || m->mode == VISION_MODE_INSTANCES;
}

int vision_model_status_lines(const struct vision_model *m)
{
    int n;

    if (m->mode == VISION_MODE_RECOGNIZE || m->mode == VISION_MODE_DETECT || m->mode == VISION_MODE_COLOR ||
        m->mode == VISION_MODE_TRACE || m->mode == VISION_MODE_SEGMENT || m->mode == VISION_MODE_INSTANCES) {
        /* DETECT: the numbers, then what is in view. COLOR, TRACE: the
         * reading, then what it means or what to do. */
        n = 2;
    } else {
        n = m->mode == VISION_MODE_TRAFFIC || m->mode == VISION_MODE_READ ? 3 : 1;
    }
    /* A unit without the detector says so under every mode it still has. */
    return vision_model_detector(m) ? n : n + 1;
}

/* RECOGNIZE's words: what it can do, what enrolment asks for, or why it
 * cannot. */
static void recog_status(const struct vision_model *m, char *buf, size_t len, bool *warn)
{
    *warn = false;
    if (m->recogfail[0] || m->facefail[0]) {
        snprintf(buf, len, "Cannot recognise: %s", m->recogfail[0] ? m->recogfail : m->facefail);
        *warn = true;
    } else if (m->enrolling) {
        snprintf(buf, len, "Enrolling: view %u of %u. Only your face in view, looking at the camera.", m->enrol_k,
                 m->enrol_n ? m->enrol_n : VISION_OWNER_VIEWS);
    } else if (m->enrolfail[0]) {
        snprintf(buf, len, "Could not enrol: %s", m->enrolfail);
        *warn = true;
    } else if (m->forget_armed) {
        snprintf(buf, len, "Tap SURE? to forget the owner. It is removed from this unit.");
    } else if (!m->have_owner) {
        snprintf(buf, len, "No owner yet. ENROL with only your face in view. Faces stay on this unit.");
    } else {
        snprintf(buf, len, "Owner enrolled (%u views). Compared on this unit only.", m->owner_views);
    }
}

/* READ's words: what was read, line after line, or why nothing is. */
static void read_status(const struct vision_model *m, char *buf, size_t len)
{
    size_t off = 0;
    int i;

    buf[0] = '\0';
    if (m->readfail[0]) {
        snprintf(buf, len, "Cannot read: %s", m->readfail);
        return;
    }
    if (!m->text_valid) {
        snprintf(buf, len, "%s", m->live ? "Reading..." : "Starting the stream");
        return;
    }
    if (m->text.n == 0) {
        snprintf(buf, len, "No text found. Point at printed text, a sign or a label.");
        return;
    }
    for (i = 0; i < m->text.n && off + 4 < len; i++) {
        char a[VISION_TEXT_BYTES];
        int n;

        vision_model_text_ascii(m->text.line[i].text, a, sizeof(a));
        n = snprintf(buf + off, len - off, "%s%s", i ? "  |  " : "", a);
        if (n < 0) {
            break;
        }
        off += (size_t)n < len - off ? (size_t)n : len - off - 1;
    }
}

const char *vision_model_traffic_name(int i)
{
    return i >= 0 && i < VISION_PROTO_TRAFFIC_CLASSES ? traffic_names[i] : "?";
}

/* ---- the words ---------------------------------------------------------------------- */

static void kmh(char *buf, size_t len, uint32_t kmh10)
{
    snprintf(buf, len, "%u.%u", kmh10 / 10, kmh10 % 10);
}

/* Append to buf at *off, never past len. */
static void add(char *buf, size_t len, size_t *off, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void add(char *buf, size_t len, size_t *off, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (*off >= len) {
        return;
    }
    va_start(ap, fmt);
    n = vsnprintf(buf + *off, len - *off, fmt, ap);
    va_end(ap);
    if (n > 0) {
        *off += (size_t)n < len - *off ? (size_t)n : len - *off - 1;
    }
}

/* TRAFFIC's three lines: the range, the rate and the tracks; the last five
 * minutes' crossings by direction, and their mean speed when the speed lines
 * are on; the same minutes by class. The counters under it are the totals
 * since RESET. */
static void traffic_status(const struct vision_model *m, char *buf, size_t len)
{
    const struct vision_recent_report *r = &m->recent;
    size_t off = 0;
    int i;

    buf[0] = '\0';
    add(buf, len, &off, "%s  ", range_names[m->set.traffic.range < VISION_RANGES ? m->set.traffic.range : 1]);
    if (m->stats_valid) {
        add(buf, len, &off, "%u.%u fps  KPU %d ms  ", m->stats.fps_x10 / 10, m->stats.fps_x10 % 10,
            m->stats.infer_ms);
    } else {
        add(buf, len, &off, "%s  ", m->live ? "Detecting" : "Starting the stream");
    }
    add(buf, len, &off, "%d tracks\n", m->active_tracks);
    if (!m->recent_valid) {
        add(buf, len, &off, "5 min: -\n");
    } else {
        add(buf, len, &off, "%u min: %u  IN %u  OUT %u", r->window_s / 60, r->crossed, r->ab, r->ba);
        if (r->saturated) {
            /* More crossed than the window keeps: it says so. */
            add(buf, len, &off, " (latest only)");
        }
        if (m->set.traffic.speed != VISION_SPEED_OFF) {
            if (r->speeds > 0) {
                char mean[16];

                kmh(mean, sizeof(mean), r->mean_kmh10);
                add(buf, len, &off, "  avg %s km/h (%u)", mean, r->speeds);
            } else {
                add(buf, len, &off, "  no speed yet (%u m)", vision_model_distance_cm(m) / 100);
            }
        }
        add(buf, len, &off, "\n");
    }
    for (i = 0; i < VISION_PROTO_TRAFFIC_CLASSES; i++) {
        add(buf, len, &off, "%s%s %u", i ? "  " : "", traffic_names[i], m->recent_valid ? r->cls[i] : 0u);
    }
}

static void fps_prefix(const struct vision_model *m, char *buf, size_t len)
{
    if (m->stats_valid) {
        snprintf(buf, len, "%u.%u fps  %d ms  ", m->stats.fps_x10 / 10, m->stats.fps_x10 % 10, m->stats.post_ms);
    } else {
        buf[0] = '\0';
    }
}

static void pixel_status(const struct vision_model *m, char *buf, size_t len)
{
    char fps[32];

    fps_prefix(m, fps, sizeof(fps));
    switch (m->mode) {
    case VISION_MODE_COLOR: {
        /* The reading, then what MATCH is doing or how to use it. */
        const struct vision_pixel_report *p = &m->pixels;
        size_t off = 0;

        buf[0] = '\0';
        if (!m->swatch_valid) {
            add(buf, len, &off, "Reading the colour in the square");
        } else if (p->swatch.name == VISION_SWATCH_MIXED) {
            /* No colour holds enough of the square to name it: the two
             * largest, and the share of the first. */
            add(buf, len, &off, "mixed: %s %u%% and %s", vision_swatch_name(p->swatch.first), p->swatch.share_pm / 10,
                vision_swatch_name(p->swatch.second));
        } else if (p->swatch.name == VISION_SWATCH_DARK) {
            add(buf, len, &off, "dark: black, or too little light to tell");
        } else if (p->swatch.name == VISION_SWATCH_GREY || p->swatch.name == VISION_SWATCH_WHITE) {
            add(buf, len, &off, "%s, no clear hue  #%02X%02X%02X", vision_swatch_name(p->swatch.name), p->swatch.r, p->swatch.g, p->swatch.b);
        } else {
            add(buf, len, &off, "%s  #%02X%02X%02X  %u%% of the square", vision_swatch_name(p->swatch.name), p->swatch.r, p->swatch.g,
                p->swatch.b, p->swatch.share_pm / 10);
        }
        if (m->swatch_valid && p->swatch.steady + 1 < VISION_SWATCH_CONFIRM) {
            add(buf, len, &off, "  (settling)");
        }
        if (m->have_target && m->color_valid) {
            /* No frame rate here: on the panel the line would wrap and lose
             * its end (unit A, 2026-10-26). */
            add(buf, len, &off, "\nMATCH #%02X%02X%02X: %u.%u%% of the picture", m->pixels.color.r,
                m->pixels.color.g, m->pixels.color.b, m->pixels.color.matched_pm / 10,
                m->pixels.color.matched_pm % 10);
        } else {
            add(buf, len, &off, "\nTap moves the square. As the camera sees it.");
        }
        break;
    }
    case VISION_MODE_EDGE:
        if (m->edge_valid) {
            snprintf(buf, len, "%sedges %u.%u%%  %s", fps, m->pixels.edge_pm / 10, m->pixels.edge_pm % 10,
                     m->set.edge.hard ? "hard" : "soft");
        } else {
            snprintf(buf, len, "%sFinding edges", fps);
        }
        break;
    default: {
        /* The line in this picture, or that there is none: a line lost is
         * said as lost, never shown as it was. */
        const char *kind = m->set.trace.dark ? "dark" : "light";
        const struct vision_pixel_report *p = &m->pixels;

        /* Short lines: the wide layout's column is narrow, and where the
         * line is and how it leans are the counters' already. */
        if (!m->trace_valid) {
            snprintf(buf, len, "%sLooking for a %s line\nYellow: the line. Cyan: %s runs.", fps, kind, kind);
        } else if (p->trace.found) {
            snprintf(buf, len, "%sFollowing a %s line, %u rows\nYellow: the line. Cyan: %s runs.", fps, kind,
                     p->trace.rows, kind);
        } else if (p->trace.lost_ms > 0) {
            snprintf(buf, len, "Line lost %d.%d s ago\nNo %s line now; looking where it was.",
                     p->trace.lost_ms / 1000, (p->trace.lost_ms % 1000) / 100, kind);
        } else {
            snprintf(buf, len, "%sNo %s line found yet\nIt starts in the lower half.", fps, kind);
        }
        break;
    }
    }
}

static void counters(const struct vision_model *m, struct vision_view_text *out)
{
    const char *na;
    const char *nb;

    vision_model_count_names(m, &na, &nb);
    snprintf(out->count_a, sizeof(out->count_a), "-");
    snprintf(out->count_b, sizeof(out->count_b), "-");
    switch (m->mode) {
    case VISION_MODE_DETECT:
        snprintf(out->count_a, sizeof(out->count_a), "OBJECTS %d", m->shown_objects);
        snprintf(out->count_b, sizeof(out->count_b), "CLASSES %d", m->shown_classes);
        break;
    case VISION_MODE_TRACK:
        if (vision_model_line(m) != VISION_LINE_OFF) {
            snprintf(out->count_a, sizeof(out->count_a), "%s %u", na, m->count_a);
            snprintf(out->count_b, sizeof(out->count_b), "%s %u", nb, m->count_b);
        } else {
            snprintf(out->count_a, sizeof(out->count_a), "TRACKS %d", m->active_tracks);
        }
        break;
    case VISION_MODE_TRAFFIC:
        if (vision_model_line(m) != VISION_LINE_OFF) {
            snprintf(out->count_a, sizeof(out->count_a), "IN (%s) %u", na, m->traffic.total_ab);
            snprintf(out->count_b, sizeof(out->count_b), "OUT (%s) %u", nb, m->traffic.total_ba);
        }
        break;
    case VISION_MODE_COLOR:
        if (m->swatch_valid) {
            const char *name = vision_swatch_name(m->pixels.swatch.name);
            size_t i;

            for (i = 0; name[i] && i + 1 < sizeof(out->count_a); i++) {
                out->count_a[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]);
            }
            out->count_a[i] = '\0';
        }
        if (m->have_target && m->color_valid) {
            snprintf(out->count_b, sizeof(out->count_b), "MATCH %u.%u%%", m->pixels.color.matched_pm / 10,
                     m->pixels.color.matched_pm % 10);
        }
        break;
    case VISION_MODE_TRACE:
        if (m->trace_valid && m->pixels.trace.found) {
            int32_t o = m->pixels.trace.offset_pm;
            int32_t sl = m->pixels.trace.slope_pm;

            if (o > -50 && o < 50) {
                snprintf(out->count_a, sizeof(out->count_a), "CENTRE");
            } else {
                snprintf(out->count_a, sizeof(out->count_a), "%s %d%%", o < 0 ? "LEFT" : "RIGHT", (o < 0 ? -o : o) / 10);
            }
            if (sl > -50 && sl < 50) {
                snprintf(out->count_b, sizeof(out->count_b), "STRAIGHT");
            } else {
                snprintf(out->count_b, sizeof(out->count_b), "LEAN %s %d%%", sl < 0 ? "L" : "R",
                         (sl < 0 ? -sl : sl) / 10);
            }
        } else if (m->trace_valid && m->pixels.trace.lost_ms > 0) {
            snprintf(out->count_a, sizeof(out->count_a), "LOST");
            snprintf(out->count_b, sizeof(out->count_b), "%d.%d s", m->pixels.trace.lost_ms / 1000,
                     (m->pixels.trace.lost_ms % 1000) / 100);
        } else if (m->trace_valid) {
            snprintf(out->count_a, sizeof(out->count_a), "NO LINE");
        }
        break;
    case VISION_MODE_READ:
        if (m->text_valid) {
            uint32_t sum = 0;
            int i;

            for (i = 0; i < m->text.n; i++) {
                sum += m->text.line[i].conf;
            }
            snprintf(out->count_a, sizeof(out->count_a), "LINES %d", m->text.n);
            if (m->text.n > 0) {
                snprintf(out->count_b, sizeof(out->count_b), "SURE %u%%", (sum / (uint32_t)m->text.n) / 10);
            }
        }
        break;
    case VISION_MODE_FACE:
        snprintf(out->count_a, sizeof(out->count_a), "FACES %d", m->shown_objects);
        snprintf(out->count_b, sizeof(out->count_b), "SEEN %u", m->faces_seen);
        break;
    case VISION_MODE_RECOGNIZE: {
        bool owner_here = false;
        int i;

        for (i = 0; m->who_valid && i < m->who.n; i++) {
            owner_here |= m->who.t[i].owner;
        }
        snprintf(out->count_a, sizeof(out->count_a), "FACES %d", m->shown_objects);
        if (m->enrolling) {
            snprintf(out->count_b, sizeof(out->count_b), "VIEW %u/%u", m->enrol_k,
                     m->enrol_n ? m->enrol_n : VISION_OWNER_VIEWS);
        } else if (!m->have_owner) {
            snprintf(out->count_b, sizeof(out->count_b), "NO OWNER");
        } else {
            snprintf(out->count_b, sizeof(out->count_b), "OWNER: %s", owner_here ? "HERE" : "-");
        }
        break;
    }
    default:
        break;
    }
}

/* SEGMENT's key: the helper's "road 41%  sky 20%" as up to three entries,
 * each a class name and its share. Anything of another shape ends it. */
static void legend(const char *info, struct vision_view_text *out)
{
    const char *p = info;

    while (out->legend_n < VISION_LEGEND_MAX) {
        const char *name;
        const char *pct;
        size_t nlen;
        size_t plen;

        while (*p == ' ') {
            p++;
        }
        name = p;
        while (*p && *p != ' ') {
            p++;
        }
        nlen = (size_t)(p - name);
        while (*p == ' ') {
            p++;
        }
        pct = p;
        while (*p >= '0' && *p <= '9') {
            p++;
        }
        plen = (size_t)(p - pct);
        if (nlen == 0 || plen == 0 || plen > 3 || *p != '%' || nlen + plen + 3 > VISION_LEGEND_TEXT) {
            return;
        }
        p++;
        snprintf(out->legend[out->legend_n].name, VISION_LEGEND_TEXT, "%.*s", (int)nlen, name);
        snprintf(out->legend[out->legend_n].text, VISION_LEGEND_TEXT, "%.*s %.*s%%", (int)nlen, name, (int)plen, pct);
        out->legend_n++;
    }
}

void vision_model_text(const struct vision_model *m, struct vision_view_text *out, char *status_buf,
                       size_t status_len)
{
    enum vision_line_mode line = vision_model_line(m);

    memset(out, 0, sizeof(*out));
    out->hint = m->simulated ? "SIMULATED" : "";
    out->traffic = m->mode == VISION_MODE_TRAFFIC;
    out->lines = m->mode == VISION_MODE_TRACK || m->mode == VISION_MODE_TRAFFIC;
    out->ids = m->mode == VISION_MODE_TRACK || m->mode == VISION_MODE_FACE || m->mode == VISION_MODE_RECOGNIZE ||
               m->mode == VISION_MODE_INSTANCES || (m->mode == VISION_MODE_TRAFFIC && m->set.traffic.labels);
    out->faces = m->mode == VISION_MODE_FACE || m->mode == VISION_MODE_RECOGNIZE;
    out->recog = m->mode == VISION_MODE_RECOGNIZE;
    out->enrol_btn = m->enrolling ? "STOP" : "ENROL";
    out->forget_btn = m->forget_armed ? "SURE?" : "FORGET";
    out->forget_enabled = m->have_owner;
    if (m->state == VISION_INIT && m->det_loading >= 0 && m->det_loading < VISION_DETECTORS) {
        out->model_btn = loading_names[m->det_loading];
    } else if (m->det_active >= 0 && m->det_active < VISION_DETECTORS) {
        out->model_btn = model_names[m->det_active];
    } else {
        out->model_btn = "NO MODEL";
    }
    /* MODEL is a choice only when there is another detector to choose: with
     * R0 alone (a fresh card) it names the detector and takes no tap. */
    out->model_enabled = m->state == VISION_LIVE && m->det_active >= 0 && det_next(m->det_files, m->det_active) >= 0;
    out->speeds = m->mode == VISION_MODE_TRAFFIC && m->set.traffic.speeds;
    out->trails = (m->mode == VISION_MODE_TRACK && m->set.track.trails) ||
                  (m->mode == VISION_MODE_TRAFFIC && m->set.traffic.trails);
    out->trails_btn = m->set.track.trails ? "TRAILS: ON" : "TRAILS: OFF";
    out->read = m->mode == VISION_MODE_READ;
    out->hold = out->read && m->hold;
    out->hold_btn = out->hold ? "HELD" : "HOLD";
    out->picture_tap = m->mode == VISION_MODE_COLOR && m->state == VISION_LIVE && m->sheet == VISION_SHEET_NONE;
    out->mode_btn = vision_mode_name(m->mode);
    out->line_btn = line == VISION_LINE_OFF ? "LINE: OFF" : line == VISION_LINE_ACROSS ? "LINE: ACROSS" : "LINE: DOWN";
    out->tol_btn = tol_names[m->set.color.tol_idx >= 0 && m->set.color.tol_idx < VISION_TOLS ? m->set.color.tol_idx
                                                                                             : VISION_TOL_DEFAULT];
    out->edge_btn = m->set.edge.hard ? "EDGE: HARD" : "EDGE: SOFT";
    out->seg = m->mode == VISION_MODE_SEGMENT || m->mode == VISION_MODE_INSTANCES;
    out->seg_view = (int)m->set.seg.view >= 0 && m->set.seg.view < VISION_SEG_VIEWS ? m->set.seg.view
                                                                                     : VISION_SEG_OVERLAY;
    if (m->mode == VISION_MODE_SEGMENT && m->state == VISION_LIVE && m->live && !m->stalled && !m->segfail[0] &&
        out->seg_view != VISION_SEG_ORIGINAL) {
        legend(m->seginfo, out);
    }
    out->trace_btn = m->set.trace.dark ? "LINE: DARK" : "LINE: LIGHT";
    counters(m, out);
    if (m->mode == VISION_MODE_COLOR && m->have_target && m->color_valid && m->pixels.color.matched_pm > 0 &&
        m->pixels.color.cx >= 0 && m->pixels.color.cy >= 0) {
        out->show_mark = true;
        out->mark_x = m->pixels.color.cx;
        out->mark_y = m->pixels.color.cy;
    }
    out->match_btn = m->have_target ? "CLEAR" : "MATCH";
    out->match_enabled = m->state == VISION_LIVE && m->live && (m->have_target || m->swatch_valid);
    if (m->mode == VISION_MODE_COLOR && m->swatch_valid) {
        out->show_probe = true;
        out->probe_x = m->pixels.swatch.x;
        out->probe_y = m->pixels.swatch.y;
        out->probe_half = m->pixels.swatch.half;
        out->swatch[0] = m->pixels.swatch.r;
        out->swatch[1] = m->pixels.swatch.g;
        out->swatch[2] = m->pixels.swatch.b;
    }
    if (m->mode == VISION_MODE_TRACE && m->trace_valid && m->pixels.trace.found) {
        out->show_trace = true;
        out->trace[0] = m->pixels.trace.x0;
        out->trace[1] = m->pixels.trace.y0;
        out->trace[2] = m->pixels.trace.x1;
        out->trace[3] = m->pixels.trace.y1;
    }
    out->title = "";
    out->detail = "";
    out->status = "";
    switch (m->state) {
    case VISION_INIT:
        out->title = "Starting";
        out->detail = "Opening the camera and the detector";
        if (m->det_files && m->det_loading >= 0 && m->det_loading < VISION_DETECTORS) {
            out->detail = m->det_fail[0] ? m->det_fail : opening_names[m->det_loading];
        }
        break;
    case VISION_LIVE:
        out->show_picture = m->live;
        out->line_enabled = true;
        if (!m->live) {
            out->title = "Waiting for the picture";
        }
        if (m->stalled) {
            out->status = "Waiting for the camera...";
            out->status_warn = true;
        } else if (out->traffic) {
            traffic_status(m, status_buf, status_len);
            out->status = status_buf;
            out->status_warn = m->stats_valid && m->stats.bad > 0;
        } else if (vision_model_pixel_mode(m)) {
            pixel_status(m, status_buf, status_len);
            out->status = status_buf;
            out->status_warn = m->mode == VISION_MODE_TRACE && m->trace_valid && !m->pixels.trace.found &&
                               m->pixels.trace.lost_ms > 0;
        } else if (out->read) {
            read_status(m, status_buf, status_len);
            out->status = status_buf;
            out->status_warn = m->readfail[0] != '\0';
        } else if (out->recog && (m->recogfail[0] || m->facefail[0] || m->enrolling || m->enrolfail[0] ||
                                  m->owner_known)) {
            recog_status(m, status_buf, status_len, &out->status_warn);
            out->status = status_buf;
        } else if ((m->mode == VISION_MODE_SEGMENT || m->mode == VISION_MODE_INSTANCES) && m->segfail[0]) {
            snprintf(status_buf, status_len, "Cannot segment: %s", m->segfail);
            out->status = status_buf;
            out->status_warn = true;
        } else if (m->mode == VISION_MODE_SEGMENT || m->mode == VISION_MODE_INSTANCES) {
            /* The numbers, then what the picture is made of. */
            if (m->stats_valid && m->seginfo[0]) {
                snprintf(status_buf, status_len, "%u.%u fps  KPU %d ms  post %d  CPU %d%%\n%s", m->stats.fps_x10 / 10,
                         m->stats.fps_x10 % 10, m->stats.infer_ms, m->stats.post_ms, m->stats.cpu_pct, m->seginfo);
            } else {
                snprintf(status_buf, status_len, "Opening the segmentation model");
            }
            out->status = status_buf;
        } else if (out->faces && m->facefail[0]) {
            snprintf(status_buf, status_len, "Cannot find faces: %s", m->facefail);
            out->status = status_buf;
            out->status_warn = true;
        } else if (m->stats_valid && m->mode == VISION_MODE_DETECT) {
            /* DETECT's first line is short enough for one line on the panel,
             * so "In view" under it stays on screen (unit A, 2026-10-26: the
             * full line wrapped and pushed it out). Pre, post and the
             * resident set are in the log every ten seconds. */
            snprintf(status_buf, status_len, "%s%s%u.%u fps  KPU %d ms  CPU %d%%",
                     m->det_active >= 0 ? vision_detector_name((enum vision_detector)m->det_active) : "",
                     m->det_active >= 0 ? "  " : "", m->stats.fps_x10 / 10, m->stats.fps_x10 % 10, m->stats.infer_ms,
                     m->stats.cpu_pct);
            out->status = status_buf;
            out->status_warn = m->stats.bad > 0;
        } else if (m->stats_valid) {
            /* With the A/B, the detector these numbers are from leads. */
            snprintf(status_buf, status_len, "%s%s%u.%u fps  KPU %d ms  pre %d  post %d  CPU %d%%  %ld MB",
                     m->det_active >= 0 ? vision_detector_name((enum vision_detector)m->det_active) : "",
                     m->det_active >= 0 ? "  " : "", m->stats.fps_x10 / 10, m->stats.fps_x10 % 10, m->stats.infer_ms,
                     m->stats.pre_ms, m->stats.post_ms, m->stats.cpu_pct,
                     (m->stats.rss_kb + 512) / 1024);
            out->status = status_buf;
            out->status_warn = m->stats.bad > 0;
        } else {
            out->status = m->live ? "Detecting" : "Starting the stream";
        }
        if (m->mode == VISION_MODE_DETECT && !m->stalled && m->live) {
            /* The second line: what is in view, by class, or that nothing
             * the detector knows is. */
            char said[384];

            snprintf(said, sizeof(said), "%s", out->status);
            if (m->in_view[0]) {
                snprintf(status_buf, status_len, "%s\nIn view: %s", said, m->in_view);
            } else {
                snprintf(status_buf, status_len, "%s\nNothing it knows in view (%s)", said,
                         vision_model_r0_only(m) ? "6 classes" : own_labels(m) ? "its own classes" : "see CLASSES");
            }
            out->status = status_buf;
        }
        if (m->det_fail[0]) {
            /* An A/B detector that could not be loaded, for a while. */
            snprintf(status_buf, status_len, "%s", m->det_fail);
            out->status = status_buf;
            out->status_warn = true;
        }
        if (!vision_model_detector(m)) {
            /* The modes that need the detector are left out of the picker;
             * this says why, under whatever runs instead. */
            char said[384];

            snprintf(said, sizeof(said), "%s", out->status);
            snprintf(status_buf, status_len, "%s%s%s", said, said[0] ? "\n" : "", VISION_NO_DETECTOR_TEXT);
            out->status = status_buf;
        }
        break;
    case VISION_ERROR:
        out->title = "Vision stopped";
        out->detail = m->error;
        out->show_retry = true;
        break;
    case VISION_NO_DEVICE:
        out->title = "No camera or detector";
        out->detail = m->error;
        out->show_retry = true;
        break;
    }
}
