/*
 * RIFT's preferences file: the reader's own choices about this app, and
 * nothing about the mesh.
 *
 * RIFT keeps no messages, nodes, keys or read marks: those are the
 * service's, or this session's, and docs/apps/RIFT.md says why. What it does
 * keep is what a reader chose and would be annoyed to choose again: whether
 * a new direct message makes a sound, whether a new channel message does,
 * which channels are muted, which contacts are favourites, and whether MAP
 * draws its basemap. (The map
 * tiles themselves are the tile helper's cache, rift/tiles beside this
 * file - core/web/web_tiles.h - and RIFT writes none of them.)
 *
 * Location: $POCKETOS_STATE_DIR/rift/prefs.v1, default
 * /var/lib/pocketos/rift/prefs.v1 - app-owned storage, the pattern
 * PocketFleet, PocketRadar and PocketTimber use. The shell's settings.conf is
 * the shell's; no app writes it, and there is no platform API for an app's
 * preference (docs/apps/RIFT.md lists that as a shared requirement). That
 * /var/lib is writable on the K230 is DOCUMENTED from the Buildroot
 * defconfig and ASSUMED until hardware confirms it, as for those apps.
 *
 * The format is settings.conf's: one key=value per line, '#' comments. A
 * value this build could not have written is ignored - the default stands -
 * and the file is left as it is until the reader changes a setting, which
 * rewrites it whole. An unknown key is ignored on read and not carried over,
 * as settings.conf does. Writes are atomic (temp file, fsync, rename), so a
 * power loss leaves the old file or the new one.
 *
 * Persistence never blocks the app: every call reports failure and does
 * nothing else, and RIFT then runs with the default for this session.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef RIFT_STORE_H
#define RIFT_STORE_H

#include <stddef.h>

#define RIFT_STORE_SUBDIR "rift"
#define RIFT_STORE_FILE "prefs.v1"
/* The keys, and what each takes. */
#define RIFT_PREF_DM_SOUND "dm_sound" /* 0|1 */
/* A new direct message makes a sound unless the reader turned it off. */
#define RIFT_PREF_DM_SOUND_DEFAULT 1
/* A new channel message makes its own, different sound unless the reader
 * turned channel sounds off, or muted that one channel. */
#define RIFT_PREF_CH_SOUND "channel_sound" /* 0|1 */
#define RIFT_PREF_CH_SOUND_DEFAULT 1
/* One line per muted channel, its conversation key as COMMS keys it
 * ("#<slot>:<hash>:<name fingerprint>", rift_model.h): that names the
 * channel and not merely its slot, so a different channel later joined into
 * the same slot is not muted by it. At most RIFT_PREF_MUTE_MAX are kept. */
#define RIFT_PREF_CH_MUTE "channel_mute"
#define RIFT_PREF_MUTE_MAX 16
#define RIFT_PREF_MUTE_KEY_MAX 65
/* The emoji the composer's picker offered and this reader picked lately,
 * newest first, separated by spaces (rift_emoji_pick.h owns the list and
 * what may be in it). Kept as text here: no byte below a space, and short. */
#define RIFT_PREF_EMOJI_RECENT "emoji_recent"
#define RIFT_PREF_EMOJI_RECENT_LEN 48
/* MAP's basemap (rift_tiles.h): OpenStreetMap tiles behind the nodes,
 * fetched over the network. Off unless the reader turned it on. */
#define RIFT_PREF_BASEMAP "basemap" /* 0|1 */
#define RIFT_PREF_BASEMAP_DEFAULT 0
/* Which basemap MAP draws, when the reader has said (rift_mapsrc.h): the
 * graticule alone, an ATLAS map pack on the card, or OpenStreetMap over the
 * network. Absent until a choice is made: then MAP shows a pack when one is
 * there, and otherwise does what `basemap` says, as before this key. Choosing
 * OSM also writes basemap=1 and any other choice basemap=0, so a build
 * without this key reads the same answer to "may the network be asked". */
#define RIFT_PREF_MAP_SOURCE "map_source" /* grid|atlas|osm */
enum rift_map_choice {
    RIFT_MAP_CHOICE_AUTO = 0, /* no choice made: not written */
    RIFT_MAP_CHOICE_GRID,
    RIFT_MAP_CHOICE_ATLAS,
    RIFT_MAP_CHOICE_OSM
};
/* CONTACTS' favourites (rift_contacts.h): one line per contact, its whole
 * public key as 64 lowercase hex characters - the one identity a node keeps
 * through a rename, a new route or being forgotten and heard again, where a
 * name or the node hash would not. A favourite whose node the table does not
 * hold now stays one, and is a favourite again when its advert is heard. At
 * most RIFT_PREF_FAV_MAX; nothing about the contact itself is stored, and
 * MeshCore's contact table is not touched. */
#define RIFT_PREF_FAVORITE "favorite"
#define RIFT_PREF_FAV_MAX 64
#define RIFT_PREF_FAV_KEY 65
/* The longest line this build writes, and the whole file: the favourites
 * alone are 64 lines of 74 bytes. */
#define RIFT_STORE_TEXT_MAX 256
#define RIFT_STORE_FILE_MAX 8192

struct rift_prefs {
    int dm_sound; /* 0 or 1 */
    int ch_sound; /* 0 or 1 */
    char mute[RIFT_PREF_MUTE_MAX][RIFT_PREF_MUTE_KEY_MAX];
    int mute_count;
    char emoji_recent[RIFT_PREF_EMOJI_RECENT_LEN]; /* "" when none */
    int basemap;  /* 0 or 1 */
    int map_source; /* enum rift_map_choice */
    char fav[RIFT_PREF_FAV_MAX][RIFT_PREF_FAV_KEY]; /* oldest first */
    int fav_count;
};

void rift_prefs_defaults(struct rift_prefs *p);

/* Read the file's text into p, over whatever p held. Returns a mask of the
 * known keys whose value was unusable (1: dm_sound, 2: channel_sound, 4: a
 * channel_mute line, 8: emoji_recent, 16: basemap, 32: a favorite line, 64:
 * map_source), which
 * keep what p had; 0 when everything present was usable. Pure: no I/O. */
int rift_prefs_parse(struct rift_prefs *p, const char *text);
/* The file's text. Returns the length, or -1 when out is too small. */
int rift_prefs_format(const struct rift_prefs *p, char *out, size_t out_len);

/* prefs.v1's word for a map choice ("" for AUTO, which is not written), and
 * back: -1 for a word this build does not know. */
const char *rift_map_choice_name(enum rift_map_choice c);
int rift_map_choice_parse(const char *word);

/* Whether this channel (a conversation key) is muted, and muting it or not.
 * set returns 0, or -1 when the key is not a channel's or the list is full. */
int rift_prefs_channel_muted(const struct rift_prefs *p, const char *conv_key);
int rift_prefs_set_channel_muted(struct rift_prefs *p, const char *conv_key, int muted);

/* Whether this contact (a whole public key, either case) is a favourite,
 * and making it one or not. set returns 0, or -1 when the key is not 64 hex
 * characters or the list is full; making a favourite of one already is
 * nothing, and so is unmaking one that is not. */
int rift_prefs_favorite(const struct rift_prefs *p, const char *public_key);
int rift_prefs_set_favorite(struct rift_prefs *p, const char *public_key, int on);

const char *rift_store_dir(void);
const char *rift_store_path(void);

/* 0 when read (p filled, defaults for anything absent or unusable), 1 when
 * there is no file (p is the defaults), -1 when there is one that could not
 * be read (p is the defaults). */
int rift_store_load(struct rift_prefs *p);
/* 0, or -1 when it could not be written; the running value is the caller's
 * and is not affected. */
int rift_store_save(const struct rift_prefs *p);

#endif
