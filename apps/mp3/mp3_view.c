/*
 * The RetroAmp screen's view model. See mp3_view.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "mp3_view.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

void mp3_view_time(int64_t ms, char *out, size_t n)
{
    int64_t s = ms < 0 ? 0 : ms / 1000;

    if (s >= 3600) {
        snprintf(out, n, "%" PRId64 ":%02d:%02d", s / 3600, (int)(s / 60 % 60), (int)(s % 60));
    } else {
        snprintf(out, n, "%d:%02d", (int)(s / 60), (int)(s % 60));
    }
}

void mp3_view_size(int64_t bytes, char *out, size_t n)
{
    if (bytes < 0) {
        snprintf(out, n, "?");
    } else if (bytes < 1000) {
        snprintf(out, n, "%d B", (int)bytes);
    } else if (bytes < 1000 * 1000) {
        snprintf(out, n, "%d KB", (int)((bytes + 500) / 1000));
    } else {
        int64_t tenths = (bytes + 50000) / 100000;

        snprintf(out, n, "%" PRId64 ".%d MB", tenths / 10, (int)(tenths % 10));
    }
}

static const char *base_name(const char *path)
{
    const char *s = strrchr(path, '/');

    return s && s[1] ? s + 1 : path;
}

/* A file name without its extension: what a playlist calls the track. */
static void bare_name(char *dst, size_t n, const char *name)
{
    char *dot;

    mp3_copy(dst, n, name);
    dot = strrchr(dst, '.');
    if (dot && dot != dst && mp3_library_is_audio(name)) {
        *dot = '\0';
    }
}

void mp3_view_row(const struct mp3_ctl *c, int index, struct mp3_view_row *row)
{
    const struct mp3_entry *e;

    memset(row, 0, sizeof(*row));
    if (!c->list || index < 0 || index >= c->list->n) {
        return;
    }
    e = &c->list->e[index];
    row->kind = e->kind;
    row->current = mp3_ctl_row_is_current(c, index) != 0;
    switch (e->kind) {
    case MP3_ENTRY_PLACE:
        mp3_copy(row->title, sizeof(row->title), e->name);
        snprintf(row->detail, sizeof(row->detail), "%s", e->place < c->n_places ? c->places[e->place].path : "");
        break;
    case MP3_ENTRY_FOLDER:
        mp3_copy(row->title, sizeof(row->title), e->name);
        break;
    default: {
        int q = index - c->list->folders;

        bare_name(row->title, sizeof(row->title), e->name);
        snprintf(row->number, sizeof(row->number), "%d", q + 1);
        /* The length, for a track of the queue that has told it. */
        if (c->q_ms && q >= 0 && q < c->q_n && c->q_ms[q] > 0 && strcmp(c->list->dir, c->q_dir) == 0 &&
            strcmp(c->queue[q].name, e->name) == 0) {
            mp3_view_time(c->q_ms[q], row->detail, sizeof(row->detail));
        } else if (e->bytes == 0) {
            snprintf(row->detail, sizeof(row->detail), "EMPTY");
        } else {
            mp3_view_size(e->bytes, row->detail, sizeof(row->detail));
        }
        break;
    }
    }
}

static void state(const struct mp3_ctl *c, struct mp3_view *v)
{
    const struct mp3_player *p = &c->player;

    if (!mp3_ctl_active(c)) {
        v->show = c->q_index >= 0 ? MP3_SHOW_STOPPED : MP3_SHOW_READY;
        v->state = c->q_index >= 0 ? "STOPPED" : "READY";
    } else if (p->pending || p->state == MP3_PLAYER_STARTING) {
        v->show = MP3_SHOW_OPENING;
        v->state = "OPENING";
    } else if (p->state == MP3_PLAYER_PAUSED) {
        v->show = MP3_SHOW_PAUSED;
        v->state = "PAUSED";
    } else {
        v->show = MP3_SHOW_PLAYING;
        v->state = "PLAYING";
    }
}

static void upper(char *s)
{
    for (; *s; s++) {
        *s = (char)toupper((unsigned char)*s);
    }
}

static void deck(const struct mp3_ctl *c, struct mp3_view *v)
{
    const struct mp3_player *p = &c->player;
    const char *name = mp3_ctl_current_name(c);
    int facts = mp3_ctl_player_is_current(c);
    int running = mp3_ctl_active(c);
    int64_t pos = running && facts ? p->pos_ms : !running && c->q_index >= 0 ? c->resume_ms : 0;
    int64_t total = facts ? p->total_ms : 0;
    int64_t shown;
    char t[16];

    if (c->q_n > 0 && c->q_index >= 0) {
        snprintf(v->track, sizeof(v->track), "TRACK %d/%d", c->q_index + 1, c->q_n);
    } else {
        snprintf(v->track, sizeof(v->track), "TRACK --/--");
    }
    if (!name[0]) {
        snprintf(v->title, sizeof(v->title), "Nothing playing");
        v->subtitle[0] = '\0';
    } else if (facts && p->title[0]) {
        mp3_copy(v->title, sizeof(v->title), p->title);
        mp3_copy(v->subtitle, sizeof(v->subtitle), p->artist[0] ? p->artist : name);
    } else {
        bare_name(v->title, sizeof(v->title), name);
        mp3_copy(v->subtitle, sizeof(v->subtitle), facts && p->artist[0] ? p->artist : base_name(c->q_dir));
    }
    if (total > 0 && pos > total) {
        pos = total;
    }
    mp3_view_time(pos, v->elapsed, sizeof(v->elapsed));
    if (total > 0) {
        mp3_view_time(total, v->total, sizeof(v->total));
        v->progress = (int)(pos * 1000 / total);
    } else {
        snprintf(v->total, sizeof(v->total), "--:--");
        v->progress = 0;
    }
    v->seek_enabled = running && facts && !p->pending && p->seekable && total > 0 &&
                      (p->state == MP3_PLAYER_PLAYING || p->state == MP3_PLAYER_PAUSED);

    /* The clock: what has played, or what is left when that was asked for
     * and the length is known. Always two digits of minutes, as a deck has. */
    v->clock_lit = name[0] != '\0';
    shown = c->prefs.remaining && total > 0 ? total - pos : pos;
    if (shown >= 3600 * 1000) {
        snprintf(v->clock, sizeof(v->clock), "%s%d:%02d:%02d", c->prefs.remaining && total > 0 ? "-" : "",
                 (int)(shown / 3600000), (int)(shown / 60000 % 60), (int)(shown / 1000 % 60));
    } else {
        snprintf(v->clock, sizeof(v->clock), "%s%02d:%02d", c->prefs.remaining && total > 0 ? "-" : "",
                 (int)(shown / 60000), (int)(shown / 1000 % 60));
    }

    v->format_lit = running && facts && p->rate > 0;
    if (v->format_lit) {
        mp3_copy(v->codec, sizeof(v->codec), p->codec[0] ? p->codec : "audio");
        upper(v->codec);
        if (p->rate % 1000 == 0) {
            snprintf(v->rate, sizeof(v->rate), "%u KHZ", p->rate / 1000);
        } else {
            snprintf(v->rate, sizeof(v->rate), "%u.%u KHZ", p->rate / 1000, p->rate % 1000 / 100);
        }
        v->channels = p->channels >= 2 ? "STEREO" : "MONO";
    } else {
        snprintf(v->codec, sizeof(v->codec), "---");
        snprintf(v->rate, sizeof(v->rate), "--- KHZ");
        v->channels = "STEREO";
    }
    v->shuffle = c->prefs.shuffle != 0;
    v->repeat = c->prefs.repeat;

    v->pause_shown = running && !p->want_paused;
    v->play_enabled = running || c->q_index >= 0 || (c->list && c->list->tracks > 0);
    v->prev_enabled = mp3_ctl_has_prev(c) != 0;
    v->next_enabled = mp3_ctl_has_next(c) != 0;
    v->stop_enabled = running;

    /* The line under the clock. */
    v->marquee_notice = c->message[0] != '\0';
    v->marquee_tone = c->tone;
    if (c->message[0]) {
        snprintf(v->marquee, sizeof(v->marquee), "%s", c->message);
    } else if (!name[0]) {
        snprintf(v->marquee, sizeof(v->marquee), "RETROAMP  -  Choose a track in the list");
        v->marquee_tone = MP3_TONE_MUTED;
    } else {
        if (!running && c->resume_ms > 0) {
            mp3_view_time(c->resume_ms, t, sizeof(t));
            snprintf(v->marquee, sizeof(v->marquee), "%d. %s  -  PLAY carries on from %s", c->q_index + 1, v->title, t);
        } else if (facts && p->title[0] && p->artist[0]) {
            snprintf(v->marquee, sizeof(v->marquee), "%d. %s - %s", c->q_index + 1, p->artist, p->title);
        } else {
            snprintf(v->marquee, sizeof(v->marquee), "%d. %s", c->q_index + 1, v->title);
        }
        if (total > 0 && !(c->resume_ms > 0 && !running)) {
            size_t l = strlen(v->marquee);

            snprintf(v->marquee + l, sizeof(v->marquee) - l, " (%s)", v->total);
        }
    }
}

static void volume(const struct mp3_ctl *c, struct mp3_view *v)
{
    int available = mp3_ctl_volume_available(c);
    int muted = mp3_ctl_volume_muted(c);
    int level = mp3_ctl_volume_level(c);

    if (!available) {
        snprintf(v->volume, sizeof(v->volume), "NO AUDIO");
    } else if (muted) {
        snprintf(v->volume, sizeof(v->volume), "MUTED");
    } else {
        snprintf(v->volume, sizeof(v->volume), "VOL %d%%", level);
    }
    v->volume_level = available && !muted ? level : 0;
    v->volume_enabled = available != 0;
}

static void side(const struct mp3_ctl *c, struct mp3_view *v)
{
    const struct mp3_list *l = c->list;

    v->up_enabled = l && l->dir[0];
    v->note[0] = '\0';
    v->count[0] = '\0';
    if (!l || !l->dir[0]) {
        snprintf(v->caption, sizeof(v->caption), "LIBRARY");
    } else {
        const char *label = mp3_ctl_place_label(c, c->root);
        size_t rn = strlen(c->root);
        const char *rest = strlen(l->dir) > rn ? l->dir + rn : "";

        snprintf(v->caption, sizeof(v->caption), "%s%s", label ? label : c->root, rest);
        if (l->tracks > 0) {
            snprintf(v->count, sizeof(v->count), "%d TRACK%s", l->tracks, l->tracks == 1 ? "" : "S");
        } else if (l->folders > 0) {
            snprintf(v->count, sizeof(v->count), "%d FOLDER%s", l->folders, l->folders == 1 ? "" : "S");
        }
    }
    if (c->loading) {
        snprintf(v->note, sizeof(v->note), "Reading the folder...");
    } else if (l && l->n == 0) {
        snprintf(v->note, sizeof(v->note), "%s",
                 l->dir[0] ? "No audio files or folders here. Copy music into Music with Files or over "
                             "the network."
                           : "No storage to show.");
    } else if (l && l->truncated) {
        snprintf(v->note, sizeof(v->note), "Showing the first %d entries of this folder.", MP3_LIST_MAX);
    }
}

void mp3_view_refresh(const struct mp3_ctl *c, struct mp3_view *v)
{
    state(c, v);
    deck(c, v);
    volume(c, v);
    side(c, v);
    v->hint = v->show == MP3_SHOW_PLAYING ? "PLAYING" : NULL;
}
