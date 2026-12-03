/*
 * The MP3 app's controller. See mp3_ctl.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "mp3_ctl.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- small things ------------------------------------------------------------ */

static void say(struct mp3_ctl *c, enum mp3_tone tone, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

static void say(struct mp3_ctl *c, enum mp3_tone tone, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(c->message, sizeof(c->message), fmt, ap);
    va_end(ap);
    c->tone = tone;
}

static int queue_from_list(struct mp3_ctl *c, const char *name);
static void order_reset(struct mp3_ctl *c, int first);

static void quiet(struct mp3_ctl *c)
{
    c->message[0] = '\0';
    c->tone = MP3_TONE_MUTED;
}

static const char *base_name(const char *path)
{
    const char *s = strrchr(path, '/');

    return s && s[1] ? s + 1 : path;
}

int mp3_ctl_volume_available(const struct mp3_ctl *c)
{
    return c->vol.available ? c->vol.available() != 0 : 1;
}

int mp3_ctl_volume_muted(const struct mp3_ctl *c)
{
    return c->vol.muted ? c->vol.muted() != 0 : 0;
}

int mp3_ctl_volume_level(const struct mp3_ctl *c)
{
    int v = c->vol.get ? c->vol.get() : MP3_VOLUME_MAX;

    return v < 1 ? 1 : v > 100 ? 100 : v;
}

int mp3_ctl_volume_effective(const struct mp3_ctl *c)
{
    return mp3_ctl_volume_muted(c) ? 0 : mp3_ctl_volume_level(c);
}

int mp3_ctl_active(const struct mp3_ctl *c)
{
    const struct mp3_player *p = &c->player;

    return p->state != MP3_PLAYER_IDLE && !(p->state == MP3_PLAYER_STOPPING && !p->pending);
}

const char *mp3_ctl_current_name(const struct mp3_ctl *c)
{
    return c->q_index >= 0 && c->q_index < c->q_n ? c->queue[c->q_index].name : "";
}

int mp3_ctl_player_is_current(const struct mp3_ctl *c)
{
    char path[MP3_PATH_MAX];

    if (c->q_index < 0 || c->player.generation == 0 || c->player.pending ||
        mp3_library_join(path, c->q_dir, mp3_ctl_current_name(c)) != 0) {
        return 0;
    }
    return strcmp(path, c->player.path) == 0;
}

int mp3_ctl_row_is_current(const struct mp3_ctl *c, int index)
{
    return c->list && index >= 0 && index < c->list->n && c->q_index >= 0 &&
           c->list->e[index].kind == MP3_ENTRY_TRACK && strcmp(c->list->dir, c->q_dir) == 0 &&
           strcmp(c->list->e[index].name, mp3_ctl_current_name(c)) == 0;
}

const char *mp3_ctl_place_label(const struct mp3_ctl *c, const char *root)
{
    int k;

    for (k = 0; k < c->n_places; k++) {
        if (strcmp(c->places[k].path, root) == 0) {
            return c->places[k].label;
        }
    }
    return NULL;
}

/* ---- folders ------------------------------------------------------------------ */

static void navigate(struct mp3_ctl *c, const char *root, const char *dir, int restoring)
{
    snprintf(c->want_root, sizeof(c->want_root), "%s", root);
    snprintf(c->want_dir, sizeof(c->want_dir), "%s", dir);
    c->restoring = restoring;
    if (mp3_scanner_start(&c->scanner, dir) != 0) {
        c->loading = 0;
        say(c, MP3_TONE_ERROR, "The storage is not responding. Try again later.");
        return;
    }
    c->loading = 1;
}

static void took_list(struct mp3_ctl *c, struct mp3_list *l)
{
    c->loading = 0;
    if (l->err != 0 && l->dir[0]) {
        int restoring = c->restoring;
        char name[MP3_NAME_MAX];

        mp3_copy(name, sizeof(name), base_name(l->dir));
        free(l);
        if (restoring) {
            /* The remembered folder is gone: start from the places, quietly. */
            navigate(c, "", "", 0);
            return;
        }
        say(c, MP3_TONE_WARN, "%s cannot be opened. Was the storage removed?", name);
        if (!c->list) {
            navigate(c, "", "", 0);
        }
        return;
    }
    free(c->list);
    c->list = l;
    snprintf(c->root, sizeof(c->root), "%s", c->want_root);
    c->restoring = 0;
    c->changes++;
    mp3_library_save_last(c->root, l->dir);
    if (c->resume_pending) {
        /* The folder the last visit was playing from: its track is chosen
         * again, and PLAY carries on where it was left. */
        c->resume_pending = 0;
        if (c->q_index < 0 && c->queue && strcmp(l->dir, c->resume.dir) == 0) {
            int at = queue_from_list(c, c->resume.name);

            if (at >= 0) {
                order_reset(c, at);
                c->q_index = at;
                c->resume_ms = c->resume.pos_ms;
            } else {
                c->q_n = 0;
            }
        }
    }
}

void mp3_ctl_up(struct mp3_ctl *c)
{
    char parent[MP3_PATH_MAX];

    if (!c->list || !c->list->dir[0]) {
        return;
    }
    if (mp3_library_parent(parent, c->root, c->list->dir)) {
        navigate(c, c->root, parent, 0);
    } else {
        navigate(c, "", "", 0);
    }
}

/* ---- playing ------------------------------------------------------------------- */

static int volume_or_say(struct mp3_ctl *c)
{
    int v = mp3_ctl_volume_effective(c);

    if (v == 0) {
        say(c, MP3_TONE_WARN, "Sound is muted. Touch the volume to turn it on.");
    }
    return v;
}

/* ---- the order, and what is remembered ------------------------------------------ */

static uint32_t rnd(struct mp3_ctl *c)
{
    /* xorshift32: an order to play in, nothing more. */
    c->rng ^= c->rng << 13;
    c->rng ^= c->rng >> 17;
    c->rng ^= c->rng << 5;
    return c->rng;
}

/* Lay the order out again: the queue as it is, or drawn when shuffle is on,
 * with `first` (a queue index, or -1) where playing starts. */
static void order_reset(struct mp3_ctl *c, int first)
{
    int k;

    for (k = 0; k < c->q_n; k++) {
        c->order[k] = (uint8_t)k;
    }
    c->o_pos = 0;
    if (!c->prefs.shuffle) {
        c->o_pos = first >= 0 && first < c->q_n ? first : 0;
        return;
    }
    for (k = c->q_n - 1; k > 0; k--) {
        int j = (int)(rnd(c) % (uint32_t)(k + 1));
        uint8_t t = c->order[k];

        c->order[k] = c->order[j];
        c->order[j] = t;
    }
    for (k = 0; first >= 0 && k < c->q_n; k++) {
        if (c->order[k] == first) {
            c->order[k] = c->order[0];
            c->order[0] = (uint8_t)first;
            break;
        }
    }
}

/* The place in the order after (dir 1) or before (dir -1) the current one,
 * or -1 when the queue ends there. `wrap` draws the next round's order. */
static int order_step(struct mp3_ctl *c, int dir, int wrap)
{
    int pos = c->o_pos + dir;

    if (c->q_n == 0) {
        return -1;
    }
    if (pos >= 0 && pos < c->q_n) {
        return pos;
    }
    if (c->prefs.repeat != MP3_REPEAT_ALL) {
        return -1;
    }
    if (dir < 0) {
        return c->q_n - 1;
    }
    if (wrap && c->prefs.shuffle && c->q_n > 1) {
        int last = c->q_index;

        order_reset(c, -1);
        if (c->order[0] == last) { /* not the same track twice running */
            c->order[0] = c->order[c->q_n - 1];
            c->order[c->q_n - 1] = (uint8_t)last;
        }
    }
    return 0;
}

int mp3_ctl_has_next(const struct mp3_ctl *c)
{
    return c->q_n > 0 && c->q_index >= 0 && (c->o_pos + 1 < c->q_n || c->prefs.repeat == MP3_REPEAT_ALL);
}

int mp3_ctl_has_prev(const struct mp3_ctl *c)
{
    return c->q_n > 0 && c->q_index >= 0;
}

const struct mp3_vis_data *mp3_ctl_vis(const struct mp3_ctl *c, unsigned *seq)
{
    if (c->player.state != MP3_PLAYER_PLAYING || c->player.pending) {
        return NULL;
    }
    if (seq) {
        *seq = c->player.session.vis_seq;
    }
    return &c->player.session.vis;
}

/* The track the app would carry on with, and where in it. */
static void remember(struct mp3_ctl *c)
{
    int64_t pos = c->resume_ms;

    if (c->q_index < 0 || c->q_index >= c->q_n) {
        return;
    }
    if (mp3_ctl_active(c) && mp3_ctl_player_is_current(c)) {
        pos = c->player.pos_ms;
        /* The last seconds are the end: the next visit starts the track. */
        if (c->player.total_ms > 0 && pos + MP3_PREV_RESTART_MS >= c->player.total_ms) {
            pos = 0;
        }
    }
    mp3_resume_save(c->q_dir, c->queue[c->q_index].name, pos < MP3_PREV_RESTART_MS ? 0 : pos);
}

static void play_index(struct mp3_ctl *c, int i, int advancing, int64_t start_ms, int64_t now_ms)
{
    char path[MP3_PATH_MAX];
    int v;

    if (i < 0 || i >= c->q_n) {
        return;
    }
    c->q_index = i;
    c->resume_ms = 0;
    c->changes++;
    v = volume_or_say(c);
    if (v == 0) {
        mp3_player_stop(&c->player, now_ms);
        return;
    }
    if (mp3_library_join(path, c->q_dir, c->queue[i].name) != 0) {
        say(c, MP3_TONE_ERROR, "%s cannot be played: the path is too long.", c->queue[i].name);
        return;
    }
    c->advancing = advancing;
    if (!advancing) {
        c->skipped = 0;
    }
    if (!advancing || !c->message[0]) {
        quiet(c);
    }
    c->vol_sent = v;
    mp3_player_play(&c->player, path, start_ms, v, now_ms);
    c->notices_seen = c->player.notices;
    mp3_resume_save(c->q_dir, c->queue[i].name, start_ms);
}

/* Play the track at a place in the order. */
static void play_pos(struct mp3_ctl *c, int pos, int advancing, int64_t now_ms)
{
    if (pos < 0 || pos >= c->q_n) {
        return;
    }
    c->o_pos = pos;
    play_index(c, c->order[pos], advancing, 0, now_ms);
}

/* Make the list's tracks the queue. The index of name in it, or -1. */
static int queue_from_list(struct mp3_ctl *c, const char *name)
{
    int k;
    int at = -1;

    c->q_n = 0;
    if (c->q_ms && strcmp(c->q_dir, c->list->dir) != 0) {
        memset(c->q_ms, 0, MP3_LIST_MAX * sizeof(*c->q_ms));
    }
    snprintf(c->q_dir, sizeof(c->q_dir), "%s", c->list->dir);
    for (k = 0; k < c->list->n && c->q_n < MP3_LIST_MAX; k++) {
        if (c->list->e[k].kind != MP3_ENTRY_TRACK) {
            continue;
        }
        if (name && strcmp(c->list->e[k].name, name) == 0) {
            at = c->q_n;
        }
        snprintf(c->queue[c->q_n].name, sizeof(c->queue[c->q_n].name), "%s", c->list->e[k].name);
        c->q_n++;
    }
    c->q_index = -1;
    return at;
}

void mp3_ctl_open_entry(struct mp3_ctl *c, int index, int64_t now_ms)
{
    const struct mp3_entry *e;
    char path[MP3_PATH_MAX];

    if (!c->list || index < 0 || index >= c->list->n || !c->queue) {
        return;
    }
    e = &c->list->e[index];
    if (e->kind == MP3_ENTRY_PLACE) {
        if (e->place < c->n_places) {
            navigate(c, c->places[e->place].path, c->places[e->place].path, 0);
        }
        return;
    }
    if (mp3_library_join(path, c->list->dir, e->name) != 0) {
        say(c, MP3_TONE_ERROR, "%s: the path is too long.", e->name);
        return;
    }
    if (e->kind == MP3_ENTRY_FOLDER) {
        navigate(c, c->root, path, 0);
        return;
    }
    {
        int at = queue_from_list(c, e->name);

        order_reset(c, at);
        play_index(c, at, 0, 0, now_ms);
    }
}

void mp3_ctl_play_pause(struct mp3_ctl *c, int64_t now_ms)
{
    struct mp3_player *p = &c->player;

    if (mp3_ctl_active(c)) {
        if (p->want_paused) {
            if (volume_or_say(c) == 0) {
                return;
            }
            quiet(c);
            c->vol_sent = mp3_ctl_volume_effective(c);
            mp3_player_set_volume(p, c->vol_sent);
            mp3_player_resume(p);
        } else {
            mp3_player_pause(p);
            remember(c);
        }
        return;
    }
    if (c->q_index >= 0) {
        play_index(c, c->q_index, 0, c->resume_ms, now_ms);
        return;
    }
    if (c->list && c->list->tracks > 0 && c->queue) {
        queue_from_list(c, NULL);
        order_reset(c, -1);
        play_pos(c, 0, 0, now_ms);
        return;
    }
    say(c, MP3_TONE_MUTED, "Choose a track in the list.");
}

void mp3_ctl_stop(struct mp3_ctl *c, int64_t now_ms)
{
    c->advancing = 0;
    c->resume_ms = 0;
    if (c->q_index >= 0 && c->q_index < c->q_n) {
        mp3_resume_save(c->q_dir, c->queue[c->q_index].name, 0);
    }
    mp3_player_stop(&c->player, now_ms);
    quiet(c);
}

static void step(struct mp3_ctl *c, int pos, int64_t now_ms)
{
    if (mp3_ctl_active(c)) {
        play_pos(c, pos, 0, now_ms);
    } else {
        /* Stopped: choose it, play nothing. */
        c->o_pos = pos;
        c->q_index = c->order[pos];
        c->resume_ms = 0;
        c->changes++;
        quiet(c);
    }
}

void mp3_ctl_next(struct mp3_ctl *c, int64_t now_ms)
{
    int pos;

    if (c->q_n == 0) {
        return;
    }
    if (c->q_index < 0) {
        step(c, 0, now_ms);
        return;
    }
    pos = order_step(c, 1, 1);
    if (pos < 0) {
        say(c, MP3_TONE_MUTED, "This is the last track.");
        return;
    }
    step(c, pos, now_ms);
}

void mp3_ctl_prev(struct mp3_ctl *c, int64_t now_ms)
{
    struct mp3_player *p = &c->player;

    if (c->q_n == 0) {
        return;
    }
    if (mp3_ctl_active(c) && mp3_ctl_player_is_current(c) && p->pos_ms > MP3_PREV_RESTART_MS) {
        if (p->seekable && (p->state == MP3_PLAYER_PLAYING || p->state == MP3_PLAYER_PAUSED)) {
            mp3_player_seek(p, 0);
        } else {
            play_index(c, c->q_index, 0, 0, now_ms);
        }
        return;
    }
    if (c->q_index < 0) {
        step(c, 0, now_ms);
    } else {
        int pos = order_step(c, -1, 0);

        step(c, pos < 0 ? c->o_pos : pos, now_ms);
    }
}

void mp3_ctl_seek_relative(struct mp3_ctl *c, int64_t delta_ms)
{
    struct mp3_player *p = &c->player;
    int64_t to;

    if (!mp3_ctl_active(c) || !mp3_ctl_player_is_current(c) || p->total_ms <= 0) {
        return;
    }
    to = p->pos_ms + delta_ms;
    /* Never onto the very end: a held NEXT must not skip the track. */
    to = to < 0 ? 0 : to > p->total_ms - 1000 ? p->total_ms - 1000 : to;
    mp3_player_seek(p, to < 0 ? 0 : to);
}

/* ---- the owner's choices --------------------------------------------------------- */

void mp3_ctl_toggle_shuffle(struct mp3_ctl *c, int64_t now_ms)
{
    c->prefs.shuffle = !c->prefs.shuffle;
    c->rng ^= (uint32_t)now_ms * 2654435761u;
    if (!c->rng) {
        c->rng = 0x9e3779b9u;
    }
    /* From here on: the current track stays the current track. */
    order_reset(c, c->q_index);
    c->changes++;
    mp3_prefs_save(&c->prefs);
}

void mp3_ctl_cycle_repeat(struct mp3_ctl *c)
{
    c->prefs.repeat = (enum mp3_repeat)((c->prefs.repeat + 1) % MP3_REPEAT_COUNT);
    c->changes++;
    mp3_prefs_save(&c->prefs);
}

void mp3_ctl_toggle_remaining(struct mp3_ctl *c)
{
    c->prefs.remaining = !c->prefs.remaining;
    mp3_prefs_save(&c->prefs);
}

void mp3_ctl_set_skin(struct mp3_ctl *c, const char *id)
{
    snprintf(c->prefs.skin, sizeof(c->prefs.skin), "%s", id);
    mp3_prefs_save(&c->prefs);
}

void mp3_ctl_set_vis(struct mp3_ctl *c, const char *id, int automatic)
{
    snprintf(c->prefs.vis, sizeof(c->prefs.vis), "%s", id);
    c->prefs.vis_auto = automatic != 0;
    mp3_prefs_save(&c->prefs);
}

void mp3_ctl_seek_permille(struct mp3_ctl *c, int permille)
{
    struct mp3_player *p = &c->player;

    if (!mp3_ctl_player_is_current(c) || p->total_ms <= 0) {
        return;
    }
    if (permille < 0) {
        permille = 0;
    } else if (permille > 1000) {
        permille = 1000;
    }
    mp3_player_seek(p, p->total_ms * permille / 1000);
}

void mp3_ctl_volume_step(struct mp3_ctl *c, int dir, int64_t now_ms)
{
    int v;

    (void)now_ms;
    if (!mp3_ctl_volume_available(c)) {
        say(c, MP3_TONE_WARN, "There is no audio device.");
        return;
    }
    if (mp3_ctl_volume_muted(c)) {
        if (dir > 0 && c->vol.set_muted) {
            c->vol.set_muted(0);
            quiet(c);
        }
        return;
    }
    v = mp3_ctl_volume_level(c) + dir * MP3_VOLUME_STEP;
    v = v < MP3_VOLUME_MIN ? MP3_VOLUME_MIN : v > MP3_VOLUME_MAX ? MP3_VOLUME_MAX : v;
    /* The control takes multiples of its step only. */
    v = v / MP3_VOLUME_STEP * MP3_VOLUME_STEP;
    if (c->vol.set && v != mp3_ctl_volume_level(c)) {
        c->vol.set(v);
    }
    if (c->player.state != MP3_PLAYER_IDLE && mp3_ctl_volume_effective(c) > 0) {
        c->vol_sent = mp3_ctl_volume_effective(c);
        mp3_player_set_volume(&c->player, c->vol_sent);
    }
}

void mp3_ctl_volume_set(struct mp3_ctl *c, int percent, int64_t now_ms)
{
    int v = (percent + MP3_VOLUME_STEP / 2) / MP3_VOLUME_STEP * MP3_VOLUME_STEP;

    (void)now_ms;
    if (!mp3_ctl_volume_available(c)) {
        say(c, MP3_TONE_WARN, "There is no audio device.");
        return;
    }
    v = v < MP3_VOLUME_MIN ? MP3_VOLUME_MIN : v > MP3_VOLUME_MAX ? MP3_VOLUME_MAX : v;
    if (mp3_ctl_volume_muted(c) && c->vol.set_muted) {
        c->vol.set_muted(0);
        quiet(c);
    }
    if (c->vol.set && v != mp3_ctl_volume_level(c)) {
        c->vol.set(v);
    }
    if (c->player.state != MP3_PLAYER_IDLE && mp3_ctl_volume_effective(c) > 0) {
        c->vol_sent = mp3_ctl_volume_effective(c);
        mp3_player_set_volume(&c->player, c->vol_sent);
    }
}

/* ---- how a track ended ----------------------------------------------------------- */

static int file_fault(const char *code)
{
    return strcmp(code, MP3_ERR_MISSING) == 0 || strcmp(code, MP3_ERR_STORAGE) == 0 ||
           strcmp(code, MP3_ERR_FORMAT) == 0 || strcmp(code, MP3_ERR_DECODE) == 0;
}

static void describe(struct mp3_ctl *c, const char *name, const char *prefix)
{
    const struct mp3_player *p = &c->player;
    char what[320];

    if (strcmp(p->err_code, MP3_ERR_AUDIO_BUSY) == 0) {
        snprintf(what, sizeof(what), "The audio device is in use (Wave or Recorder).");
    } else if (strcmp(p->err_code, MP3_ERR_AUDIO_NODEV) == 0) {
        snprintf(what, sizeof(what), "There is no audio device.");
    } else if (strcmp(p->err_code, MP3_ERR_AUDIO_DISABLED) == 0) {
        snprintf(what, sizeof(what), "Audio playback is not enabled on this device.");
    } else if (strcmp(p->err_code, MP3_ERR_MISSING) == 0) {
        snprintf(what, sizeof(what), "%s%s is not there any more.", prefix, name);
    } else if (strcmp(p->err_code, MP3_ERR_STORAGE) == 0) {
        snprintf(what, sizeof(what), "%s%s could not be read. Was the storage removed?", prefix, name);
    } else if (strcmp(p->err_code, MP3_ERR_FORMAT) == 0) {
        snprintf(what, sizeof(what), "%s%s cannot be played: %s.", prefix, name,
                 p->err_text[0] ? p->err_text : "not a supported audio file");
    } else if (strcmp(p->err_code, MP3_ERR_DECODE) == 0) {
        snprintf(what, sizeof(what), "%s%s stopped playing: the file is damaged.", prefix, name);
    } else {
        snprintf(what, sizeof(what), "Playback failed: %s.", p->err_text[0] ? p->err_text : "unknown error");
    }
    snprintf(c->message, sizeof(c->message), "%s", what);
    c->tone = MP3_TONE_ERROR;
}

static void ended(struct mp3_ctl *c, enum mp3_player_end end, int64_t now_ms)
{
    char name[MP3_NAME_MAX];

    mp3_copy(name, sizeof(name), base_name(c->player.path));
    switch (end) {
    case MP3_END_PLAYED: {
        int pos = c->prefs.repeat == MP3_REPEAT_ONE ? c->o_pos : order_step(c, 1, 1);

        c->skipped = 0;
        if (pos >= 0) {
            play_pos(c, pos, 1, now_ms);
        } else {
            c->advancing = 0;
            say(c, MP3_TONE_MUTED, "End of %s.", c->q_dir[0] ? base_name(c->q_dir) : "the queue");
        }
        break;
    }
    case MP3_END_FAILED:
        /* A file that will not play is stepped over, REPEAT ONE or not - it
         * would only fail again - and at most once round the queue. */
        if (c->advancing && file_fault(c->player.err_code) && c->skipped + 1 < c->q_n &&
            order_step(c, 1, 0) >= 0) {
            c->skipped++;
            describe(c, name, "Skipped: ");
            play_pos(c, order_step(c, 1, 1), 1, now_ms);
        } else {
            c->advancing = 0;
            describe(c, name, "");
        }
        break;
    case MP3_END_STOPPED:
        c->advancing = 0;
        break;
    default:
        break;
    }
    c->changes++;
}

/* ---- the poll -------------------------------------------------------------------- */

int mp3_ctl_poll(struct mp3_ctl *c, int64_t now_ms)
{
    struct mp3_list *l;
    enum mp3_player_end end;
    int n = 0;

    if (mp3_scanner_poll(&c->scanner, &l)) {
        took_list(c, l);
        n++;
    }
    n += mp3_player_poll(&c->player, now_ms);
    /* A length the helper has told is kept for the list. */
    if (c->q_ms && c->player.total_ms > 0 && c->q_index >= 0 && c->q_index < c->q_n &&
        c->q_ms[c->q_index] != (int32_t)c->player.total_ms && mp3_ctl_player_is_current(c)) {
        c->q_ms[c->q_index] = (int32_t)c->player.total_ms;
        c->changes++;
        n++;
    }
    end = mp3_player_take_end(&c->player);
    if (end != MP3_END_NONE) {
        ended(c, end, now_ms);
        n++;
    }
    /* A notice from a helper that carries on: a refused resume. */
    if (c->player.notices != c->notices_seen) {
        c->notices_seen = c->player.notices;
        if (mp3_ctl_active(c)) {
            describe(c, base_name(c->player.path), "");
            n++;
        }
    }
    /* Follow the system volume (Controls may change it while we play). */
    if (mp3_ctl_active(c)) {
        int v = mp3_ctl_volume_effective(c);

        if (v != c->vol_sent) {
            if (v == 0) {
                mp3_player_pause(&c->player);
                say(c, MP3_TONE_WARN, "Sound is muted. Touch the volume to turn it on.");
            } else {
                mp3_player_set_volume(&c->player, v);
            }
            c->vol_sent = v;
            n++;
        }
    }
    return n;
}

/* ---- open and close ------------------------------------------------------------ */

void mp3_ctl_open(struct mp3_ctl *c, const struct mp3_volume_ops *vol, const char *helper)
{
    char root[MP3_PATH_MAX];
    char dir[MP3_PATH_MAX];

    memset(c, 0, sizeof(*c));
    mp3_player_init(&c->player, helper);
    mp3_scanner_init(&c->scanner);
    if (vol) {
        c->vol = *vol;
    }
    c->q_index = -1;
    c->tone = MP3_TONE_MUTED;
    c->queue = calloc(MP3_LIST_MAX, sizeof(*c->queue));
    c->q_ms = calloc(MP3_LIST_MAX, sizeof(*c->q_ms));
    c->n_places = mp3_library_places(c->places);
    c->vol_sent = -1;
    c->rng = 0x9e3779b9u;
    mp3_prefs_load(&c->prefs);
    c->resume_pending = mp3_resume_load(&c->resume) == 0;
    if (c->resume_pending) {
        int k;

        /* Back to the folder that was playing, when a place still holds it. */
        for (k = 0; k < c->n_places; k++) {
            if (mp3_library_within(c->places[k].path, c->resume.dir)) {
                navigate(c, c->places[k].path, c->resume.dir, 1);
                return;
            }
        }
        c->resume_pending = 0;
    }
    if (mp3_library_load_last(root, dir) == 0 && mp3_ctl_place_label(c, root)) {
        navigate(c, root, dir, 1);
    } else {
        navigate(c, "", "", 0);
    }
}

void mp3_ctl_close(struct mp3_ctl *c)
{
    remember(c);
    mp3_player_close(&c->player, MP3_DESTROY_GRACE_MS);
    mp3_scanner_close(&c->scanner);
    free(c->list);
    c->list = NULL;
    free(c->queue);
    c->queue = NULL;
    free(c->q_ms);
    c->q_ms = NULL;
    c->q_n = 0;
    c->q_index = -1;
}
