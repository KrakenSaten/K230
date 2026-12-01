/*
 * MAP's basemap, without a display: the Web Mercator geometry the markers
 * and the tiles share (a marker lands on its own tile pixel), the tiles a
 * view covers and no others, the latitude limit and the antimeridian; and
 * the client (rift_tiles.h) against the real `pos-browser tiles` on the
 * fake network - tiles taken, an answer for a view that has gone dropped
 * and never shown, a cancel, offline with and without kept tiles, a server
 * error, the memory bound, and the helper's whole life: stopped, killed,
 * restarted, missing. And the same client on ATLAS map packs (ADR-009
 * Amendment 2): which provider MAP uses, the packs found on a card, tiles
 * read from a pack with no tile server named at all, tiles enlarged past a
 * pack's closest zoom, the edge of a pack, and packs that cannot be read.
 *
 * Usage: rift_tiles_test <path to pos-browser>
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "atp_fixture.h"
#include "rift_map.h"
#include "rift_mapsrc.h"
#include "rift_store.h"
#include "rift_tiles.h"

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int checks;
static int failed;
static const char *helper;
static char root[] = "/tmp/rift_tiles_test.XXXXXX";
static char runtime[600];
static char state[600];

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

static int64_t now_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void nap_ms(int ms)
{
    struct timespec d = { ms / 1000, (long)(ms % 1000) * 1000000L };

    nanosleep(&d, NULL);
}

/* ---- geometry -------------------------------------------------------------------- */

static void geometry(void)
{
    static struct rift_model m;
    struct rift_map_view v;
    struct rift_map_tile t[RIFT_MAP_TILES_MAX];
    double x;
    double y;
    double lat;
    double lon;
    int n;
    int i;
    int ok;

    memset(&v, 0, sizeof(v));
    v.w = 500;
    v.h = 400;
    v.cx = 0.5;
    v.cy = 0.5;
    v.zoom = 3;
    rift_map_project(&v, 0, 0, &x, &y);
    check("0,0 is the middle of the world", fabs(x - 250) < 1e-9 && fabs(y - 200) < 1e-9);
    rift_map_project(&v, 85.05112878, 0, &y, &x);
    check("the Mercator limit is the top of the world", fabs(x - (200 - 0.5 * 2048)) < 1e-6);
    rift_map_project(&v, 89.9, 0, &x, &y);
    check("and nothing goes past it", fabs(y - (200 - 0.5 * 2048)) < 1e-6);

    /* Oslo, at zoom 14: the marker on the tile pixel of its position. */
    v.zoom = 14;
    v.w = 760;
    v.h = 330;
    lat = 59.9139;
    lon = 10.7522;
    v.cx = (lon + 180.0) / 360.0;
    v.cy = 0.5 - log((1 + sin(lat * M_PI / 180)) / (1 - sin(lat * M_PI / 180))) / (4 * M_PI);
    rift_map_pan(&v, 37, -21);
    rift_map_project(&v, lat, lon, &x, &y);
    n = rift_map_tiles(&v, t, RIFT_MAP_TILES_MAX);
    {
        double wx = (lon + 180.0) / 360.0 * (1 << 14);
        double wy = v.cy;
        int tx = (int)floor(wx);
        int ty;
        int found = 0;

        wy = (0.5 - log((1 + sin(lat * M_PI / 180)) / (1 - sin(lat * M_PI / 180))) / (4 * M_PI)) * (1 << 14);
        ty = (int)floor(wy);
        for (i = 0; i < n; i++) {
            if (t[i].x == tx && t[i].y == ty) {
                double ex = t[i].sx + (wx - tx) * 256;
                double ey = t[i].sy + (wy - ty) * 256;

                found = fabs(ex - x) <= 1.0 && fabs(ey - y) <= 1.0;
            }
        }
        check("a marker sits on its own tile pixel, within a pixel", found);
        check("that tile is the one OpenStreetMap numbers 14/8681/4765 for Oslo",
              tx == 8681 && ty == 4765);
    }
    rift_map_unproject(&v, x, y, &lat, &lon);
    check("and back again", fabs(lat - 59.9139) < 1e-7 && fabs(lon - 10.7522) < 1e-7);

    /* The tiles a view covers: those that touch it, every pixel of it, no
     * more, nearest the centre first. */
    ok = n > 0;
    for (i = 0; i < n; i++) {
        ok = ok && t[i].sx < v.w && t[i].sy < v.h && t[i].sx + 256 > 0 && t[i].sy + 256 > 0 && t[i].z == 14;
    }
    check("only tiles that intersect the map are named (no margin)", ok && n <= 12);
    {
        int px;
        int py;
        int covered = 1;

        for (py = 0; py < v.h; py += 7) {
            for (px = 0; px < v.w; px += 7) {
                int hit = 0;

                for (i = 0; i < n; i++) {
                    hit = hit || (px >= t[i].sx && px < t[i].sx + 256 && py >= t[i].sy && py < t[i].sy + 256);
                }
                covered = covered && hit;
            }
        }
        check("and together they cover all of it", covered);
    }
    {
        double d0 = pow(t[0].sx + 128 - v.w / 2.0, 2) + pow(t[0].sy + 128 - v.h / 2.0, 2);
        double dl = pow(t[n - 1].sx + 128 - v.w / 2.0, 2) + pow(t[n - 1].sy + 128 - v.h / 2.0, 2);

        check("nearest the centre first", d0 <= dl);
    }
    v.zoom = 2;
    v.w = 512;
    v.h = 512;
    v.cx = 0.5;
    v.cy = 0.5;
    n = rift_map_tiles(&v, t, RIFT_MAP_TILES_MAX);
    check("an area aligned to the grid is exactly its tiles", n == 4);

    /* The antimeridian and the poles. */
    v.zoom = 6;
    v.w = 600;
    v.h = 400;
    lon = 179.95;
    v.cx = (lon + 180.0) / 360.0;
    v.cy = 0.3;
    rift_map_project(&v, 60.0, -179.95, &x, &y);
    check("a node over the date line is drawn beside one this side of it", fabs(x - 300) < 10);
    n = rift_map_tiles(&v, t, RIFT_MAP_TILES_MAX);
    {
        int west = 0;
        int east = 0;

        for (i = 0; i < n; i++) {
            west = west || t[i].x == 0;
            east = east || t[i].x == 63;
        }
        check("and the tiles wrap round it", west && east);
    }
    rift_map_pan(&v, 0, 1e9);
    check("panning north stops at the top of the world", v.cy == 0.0);
    n = rift_map_tiles(&v, t, RIFT_MAP_TILES_MAX);
    ok = 1;
    for (i = 0; i < n; i++) {
        ok = ok && t[i].y >= 0 && t[i].y < 64;
    }
    check("and no tile past the pole is asked for", ok && n > 0);
    rift_map_pan(&v, 1e6 + 0.5, 0);
    check("longitude wraps however far the map is dragged", v.cx >= 0 && v.cx < 1);
    v.zoom = 1;
    v.w = 1192;
    v.h = 300;
    v.cy = 0.5;
    n = rift_map_tiles(&v, t, RIFT_MAP_TILES_MAX);
    check("a world narrower than the map is shown more than once", n > 4 && n <= RIFT_MAP_TILES_MAX);

    /* Fitting and zooming. */
    memset(&m, 0, sizeof(m)); /* only the nodes' places are read */
    check("no node: the whole world", rift_map_fit(&v, &m, 500, 400) == 0 && v.zoom == RIFT_MAP_ZOOM_MIN);
    m.node_count = 2;
    m.nodes[0].have_location = 1;
    m.nodes[0].lat = 59.90;
    m.nodes[0].lon = 10.70;
    m.nodes[1].have_location = 1;
    m.nodes[1].lat = 59.95;
    m.nodes[1].lon = 10.80;
    check("two nodes are fitted", rift_map_fit(&v, &m, 500, 400) == 2);
    rift_map_project(&v, 59.90, 10.70, &x, &y);
    ok = x >= RIFT_MAP_FIT_MARGIN - 1 && y <= 400 - RIFT_MAP_FIT_MARGIN + 1;
    rift_map_project(&v, 59.95, 10.80, &x, &y);
    ok = ok && x <= 500 - RIFT_MAP_FIT_MARGIN + 1 && y >= RIFT_MAP_FIT_MARGIN - 1 && x > 250 && y < 200;
    check("both in, clear of the edge, north up and east right", ok);
    {
        int z = v.zoom;

        rift_map_zoom(&v, 1);
        rift_map_project(&v, 59.95, 10.80, &x, &y);
        check("the closest whole level that holds them",
              z > RIFT_MAP_ZOOM_MIN && (x > 500 - RIFT_MAP_FIT_MARGIN || y < RIFT_MAP_FIT_MARGIN));
    }
    m.node_count = 1;
    rift_map_fit(&v, &m, 500, 400);
    check("one node alone is the closest level, not an infinite zoom", v.zoom == RIFT_MAP_ZOOM_MAX);
    rift_map_zoom(&v, 5);
    check("nor does + go past it", v.zoom == RIFT_MAP_ZOOM_MAX);
    rift_map_zoom(&v, -40);
    check("and - stops at the world", v.zoom == RIFT_MAP_ZOOM_MIN);
    rift_map_fit(&v, &m, 500, 400);
    {
        int32_t px;
        double metres = rift_map_scale(&v, 120, &px);

        /* At zoom 17 and 59.9 N a pixel is 0.6 m. */
        check("the scale bar is true at the centre's latitude",
              px > 0 && px <= 120 && fabs(metres / px - 1.1943 * cos(59.9 * M_PI / 180)) < 0.02);
    }
}

/* ---- the client against the real helper ------------------------------------------------ */

struct evicts {
    int n;
};

static void on_evict(void *ctx, int slot)
{
    (void)slot;
    ((struct evicts *)ctx)->n++;
}

static struct rift_tiles_config config(const char *url)
{
    struct rift_tiles_config c;

    memset(&c, 0, sizeof(c));
    c.helper = helper;
    c.fake = true;
    c.url = url;
    c.runtime = runtime;
    c.state = state;
    return c;
}

/* Poll until nothing is owed (or ms pass). */
static void settle(struct rift_tiles *t, const struct rift_map_tile *tiles, int n, int ms)
{
    int64_t end = now_ms() + ms;

    do {
        rift_tiles_poll(t, now_ms());
        rift_tiles_want(t, tiles, n, now_ms());
        nap_ms(5);
    } while (now_ms() < end && (rift_tiles_status(t, NULL) == RIFT_TILES_LOADING));
}

static int dirs_left(void)
{
    DIR *d = opendir(runtime);
    struct dirent *e;
    int n = 0;

    while (d && (e = readdir(d)) != NULL) {
        n += strncmp(e->d_name, "rift-tiles.", 11) == 0;
    }
    if (d) {
        closedir(d);
    }
    return n;
}

static int files_in(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;

    while (d && (e = readdir(d)) != NULL) {
        n += e->d_name[0] != '.';
    }
    if (d) {
        closedir(d);
    }
    return n;
}

static int gone(pid_t pid)
{
    return pid <= 0 || (kill(pid, 0) != 0 && errno == ESRCH);
}

static void row(struct rift_map_tile *t, int n, int z, int x0, int y)
{
    int i;

    for (i = 0; i < n; i++) {
        t[i].z = z;
        t[i].x = x0 + i;
        t[i].y = y;
        t[i].sx = i * 256;
        t[i].sy = 0;
    }
}

static void client(void)
{
    struct rift_tiles t;
    struct rift_tiles_config c = config(RIFT_TILE_URL_FAKE);
    struct rift_map_tile a[8];
    struct rift_map_tile b[8];
    struct evicts ev = { 0 };
    char cache[700];
    const char *why;
    bool stale;
    int slot;
    int gen;
    pid_t pid;
    int i;
    int ok;

    snprintf(cache, sizeof(cache), "%s/rift/tiles", state);
    rift_tiles_init(&t);
    t.evict = on_evict;
    t.evict_ctx = &ev;
    check("off until started", rift_tiles_status(&t, NULL) == RIFT_TILES_OFF && !rift_tiles_running(&t));
    check("the helper starts", rift_tiles_start(&t, &c, now_ms()) == 0 && rift_tiles_running(&t));
    row(a, 4, 12, 2170, 1190);
    settle(&t, a, 4, 3000);
    ok = 1;
    for (i = 0; i < 4; i++) {
        ok = ok && rift_tiles_pixels(&t, 12, 2170 + i, 1190, &slot, &stale) && !stale;
    }
    check("the tiles in view arrive, decoded", ok && rift_tiles_held(&t) == 4 && t.taken == 4);
    check("and the basemap says they are shown", rift_tiles_status(&t, NULL) == RIFT_TILES_SHOWN);
    check("the pictures do not pile up in the session's directory", files_in(t.out_dir) == 0);
    check("and they were kept in the cache, 0700", files_in(cache) == 8);
    {
        struct stat st;

        check("which only its owner reaches", stat(cache, &st) == 0 && (st.st_mode & 077) == 0);
    }
    gen = t.gen;
    rift_tiles_want(&t, a, 4, now_ms());
    check("the same view again asks for nothing", t.gen == gen);
    {
        /* An idle spell longer than the silence deadline, then a pan: the
         * helper is not silent, it was not asked anything. */
        int64_t later = now_ms() + 2 * RIFT_TILES_SILENCE_MS;
        int64_t end = now_ms() + 3000;

        pid = t.pid;
        row(b, 2, 12, 2180, 1190);
        rift_tiles_want(&t, b, 2, later);
        rift_tiles_poll(&t, later + 100);
        check("after an idle spell the next request does not count as silence",
              rift_tiles_running(&t) && !t.killed && t.pid == pid);
        while (now_ms() < end && t.pending > 0) {
            rift_tiles_poll(&t, later + 200);
            nap_ms(5);
        }
        check("and it is answered by the same helper", t.pending == 0 && t.pid == pid &&
                                                         rift_tiles_pixels(&t, 12, 2181, 1190, NULL, NULL));
    }

    /* A view left before its tiles came: on the slow server, ask for one
     * row, then at once for another. */
    rift_tiles_stop(&t);
    c = config("https://tiles-slow.doors.test/{z}/{x}/{y}.png");
    rift_tiles_start(&t, &c, now_ms());
    row(a, 4, 13, 100, 50);
    row(b, 4, 13, 200, 50);
    settle(&t, a, 0, 2000); /* hello */
    rift_tiles_want(&t, a, 4, now_ms());
    nap_ms(450); /* the first of a is being fetched, or done */
    rift_tiles_poll(&t, now_ms());
    rift_tiles_want(&t, b, 4, now_ms());
    settle(&t, b, 4, 6000);
    ok = rift_tiles_held(&t) >= 4;
    for (i = 0; i < 4; i++) {
        ok = ok && rift_tiles_pixels(&t, 13, 200 + i, 50, NULL, NULL);
    }
    check("the new view's tiles all arrive", ok);
    ok = 1;
    for (i = 1; i < 4; i++) {
        ok = ok && !rift_tiles_pixels(&t, 13, 100 + i, 50, NULL, NULL);
    }
    check("the old view's were stopped, not fetched", ok);
    check("and nothing asked for under the old view was taken after it",
          t.taken == (unsigned)rift_tiles_held(&t));
    {
        unsigned answers;
        int64_t end;

        row(a, 6, 13, 300, 60);
        rift_tiles_want(&t, a, 6, now_ms());
        nap_ms(50);
        rift_tiles_poll(&t, now_ms());
        answers = t.answers;
        rift_tiles_want(&t, a, 0, now_ms());
        check("leaving the view cancels what it asked for", t.pending == 0);
        end = now_ms() + 1500;
        while (now_ms() < end) {
            rift_tiles_poll(&t, now_ms());
            nap_ms(10);
        }
        check("and the transfer in flight is stopped: nothing of it comes (six take 2.4 s)",
              t.answers == answers && !rift_tiles_pixels(&t, 13, 300, 60, NULL, NULL));
    }

    /* Offline: tiles never seen are not there; tiles seen before are. */
    rift_tiles_stop(&t);
    c = config("https://tiles-stale.doors.test/{z}/{x}/{y}.png");
    rift_tiles_start(&t, &c, now_ms());
    row(a, 2, 14, 500, 500);
    settle(&t, a, 2, 3000);
    rift_tiles_stop(&t);
    c = config("https://offline.doors.test/{z}/{x}/{y}.png");
    rift_tiles_start(&t, &c, now_ms());
    row(a, 3, 14, 500, 500);
    settle(&t, a, 3, 3000);
    check("offline, the tiles seen before are shown, stale",
          rift_tiles_pixels(&t, 14, 500, 500, NULL, &stale) && stale &&
              rift_tiles_pixels(&t, 14, 501, 500, NULL, NULL));
    check("the one never seen is not", !rift_tiles_pixels(&t, 14, 502, 500, NULL, NULL));
    check("and the basemap says offline",
          rift_tiles_status(&t, &why) == RIFT_TILES_OFFLINE && strcmp(why, "offline") == 0);
    gen = t.gen;
    rift_tiles_want(&t, a, 3, now_ms());
    check("a tile that could not be had is not asked for again at once", t.gen == gen);

    /* Fresh tiles need no network at all. */
    rift_tiles_stop(&t);
    row(a, 4, 12, 2170, 1190);
    rift_tiles_start(&t, &c, now_ms());
    settle(&t, a, 4, 3000);
    check("tiles still fresh in the cache are shown with no network",
          rift_tiles_held(&t) == 4 && rift_tiles_status(&t, NULL) == RIFT_TILES_SHOWN);

    /* A server that refuses. */
    rift_tiles_stop(&t);
    c = config("https://tiles-busy.doors.test/{z}/{x}/{y}.png");
    rift_tiles_start(&t, &c, now_ms());
    row(a, 2, 15, 7, 7);
    settle(&t, a, 2, 3000);
    check("a server error is said as one",
          rift_tiles_status(&t, &why) == RIFT_TILES_ERROR && strcmp(why, "http-503") == 0 &&
              rift_tiles_held(&t) == 0);

    /* The memory bound: more tiles in view than are held. */
    rift_tiles_stop(&t);
    c = config(RIFT_TILE_URL_FAKE);
    rift_tiles_start(&t, &c, now_ms());
    {
        struct rift_map_tile many[40];

        row(many, 40, 16, 1000, 1000);
        settle(&t, many, 40, 8000);
        check("never more than RIFT_TILES_MEM_MAX tiles in memory", rift_tiles_held(&t) == RIFT_TILES_MEM_MAX);
        row(a, 8, 16, 2000, 1000);
        settle(&t, a, 8, 4000);
        check("a new view takes the places of those out of view",
              rift_tiles_held(&t) == RIFT_TILES_MEM_MAX && rift_tiles_pixels(&t, 16, 2007, 1000, NULL, NULL) &&
                  ev.n >= 8);
    }

    /* The helper's life. */
    ev.n = 0;
    pid = t.pid;
    rift_tiles_stop(&t);
    check("stop ends the helper", gone(pid) && !rift_tiles_running(&t));
    check("removes its directory", dirs_left() == 0);
    check("and lets go of every tile, saying so first", rift_tiles_held(&t) == 0 && ev.n == RIFT_TILES_MEM_MAX);
    check("and is OFF again", rift_tiles_status(&t, NULL) == RIFT_TILES_OFF);
    ok = 1;
    for (i = 0; i < 20; i++) {
        rift_tiles_start(&t, &c, now_ms());
        if (i % 2) {
            settle(&t, a, 2, 2000);
        }
        pid = t.pid;
        rift_tiles_stop(&t);
        ok = ok && gone(pid);
    }
    check("20 starts and stops leave no helper", ok && waitpid(-1, NULL, WNOHANG) <= 0);
    check("and no directory", dirs_left() == 0);

    rift_tiles_start(&t, &c, now_ms());
    settle(&t, a, 2, 3000);
    pid = t.pid;
    kill(pid, SIGKILL);
    {
        int64_t at = now_ms();
        int seen = 0;

        while (now_ms() - at < 2000 && !seen) {
            rift_tiles_poll(&t, now_ms());
            seen = !rift_tiles_running(&t);
            nap_ms(5);
        }
        check("a helper that dies is noticed", seen && gone(pid) && dirs_left() == 0);
        check("and not started again at once", rift_tiles_status(&t, NULL) == RIFT_TILES_LOADING);
        rift_tiles_poll(&t, now_ms() + RIFT_TILES_RESTART_MS + 10);
        check("but after RIFT_TILES_RESTART_MS", rift_tiles_running(&t) && t.pid != pid);
    }
    rift_tiles_stop(&t);

    memset(&c, 0, sizeof(c));
    c = config(RIFT_TILE_URL_FAKE);
    c.helper = "/nonexistent/pos-browser";
    rift_tiles_start(&t, &c, now_ms());
    {
        int64_t at = now_ms();

        while (now_ms() - at < 2000 && rift_tiles_running(&t)) {
            rift_tiles_poll(&t, now_ms());
            nap_ms(5);
        }
    }
    check("no helper at all: the basemap is unavailable, and says why",
          rift_tiles_status(&t, &why) == RIFT_TILES_UNAVAILABLE && strstr(why, "no tile helper") != NULL);
    rift_tiles_poll(&t, now_ms() + 10 * RIFT_TILES_RESTART_MS);
    check("and it is not tried again until turned off and on", !rift_tiles_running(&t));
    rift_tiles_stop(&t);
    check("off clears it", rift_tiles_status(&t, NULL) == RIFT_TILES_OFF && dirs_left() == 0);
}

/* ---- freshness of the tiles held in memory ----------------------------------------- */

/* The shell's clock is a parameter (rift_tiles.h), so a test can move it on
 * by a day; the helper's waits are real. Poll at base + the real time spent,
 * until nothing is owed or ms pass. */
static void vsettle(struct rift_tiles *t, const struct rift_map_tile *tiles, int n, int64_t base, int ms)
{
    int64_t start = now_ms();

    do {
        int64_t v = base + (now_ms() - start);

        rift_tiles_poll(t, v);
        rift_tiles_want(t, tiles, n, v);
        nap_ms(5);
    } while (now_ms() - start < ms && rift_tiles_status(t, NULL) == RIFT_TILES_LOADING);
}

/* The inode of a tile's file in the disk cache, or 0. Every write is a new
 * file renamed into place, so a changed inode is a file written again. */
static ino_t cache_inode(int z, int x, int y, const char *ext)
{
    char path[800];
    struct stat st;

    snprintf(path, sizeof(path), "%s/rift/tiles/%d-%d-%d.%s", state, z, x, y, ext);
    return stat(path, &st) == 0 ? st.st_ino : 0;
}

/* A tile decoded and held is a copy of the disk cache's, and lives by the
 * same expiry (web_tiles.h): asked for again once it expires - the helper
 * answers from the cache, or revalidates it, and never on every redraw -
 * and, when that fails, kept and shown stale. */
static void freshness(void)
{
    struct rift_tiles t;
    struct rift_tiles_config c = config("https://tiles-stale.doors.test/{z}/{x}/{y}.png");
    struct rift_map_tile a[2];
    int64_t base;
    ino_t png;
    ino_t meta;
    bool stale;
    int gen;
    int i;
    int ok;

    rift_tiles_init(&t);

    /* max-age=0: expired as soon as it is had. */
    rift_tiles_start(&t, &c, now_ms());
    row(a, 2, 17, 3000, 3000);
    settle(&t, a, 2, 3000);
    check("freshness: two tiles held", rift_tiles_pixels(&t, 17, 3000, 3000, NULL, &stale) && !stale &&
                                           rift_tiles_held(&t) == 2);
    png = cache_inode(17, 3000, 3000, "png");
    meta = cache_inode(17, 3000, 3000, "meta");
    base = now_ms();
    gen = t.gen;
    ok = 1;
    for (i = 0; i < 100; i++) {
        rift_tiles_want(&t, a, 2, base + i * (RIFT_TILES_RETRY_MS / 100));
        ok = ok && t.gen == gen;
    }
    check("freshness: an expired tile is not asked for on every redraw", ok);
    base += RIFT_TILES_RETRY_MS + 1;
    rift_tiles_want(&t, a, 2, base);
    check("freshness: but is asked for again, now and then", t.gen != gen && t.pending == 2);
    vsettle(&t, a, 2, base, 3000);
    check("freshness: and revalidated: its validators renewed, its picture not fetched again",
          t.pending == 0 && png && cache_inode(17, 3000, 3000, "png") == png &&
              cache_inode(17, 3000, 3000, "meta") != meta);
    check("freshness: still held, and not stale",
          rift_tiles_pixels(&t, 17, 3000, 3000, NULL, &stale) && !stale);

    /* Offline, the held copies expired again: one still on the disk, one
     * not. Both stay on the map, marked stale; neither is asked for on
     * every redraw. The helper is restarted under the same client - the
     * held tiles stay - with no network. */
    {
        char path[800];
        pid_t pid = t.pid;
        int64_t end = now_ms() + 2000;

        snprintf(t.cfg_url, sizeof(t.cfg_url), "%s", "https://offline.doors.test/{z}/{x}/{y}.png");
        kill(pid, SIGKILL);
        while (now_ms() < end && rift_tiles_running(&t)) {
            rift_tiles_poll(&t, base);
            nap_ms(5);
        }
        base += RIFT_TILES_RESTART_MS + 10;
        rift_tiles_poll(&t, base);
        vsettle(&t, a, 0, base, 2000); /* hello */
        check("freshness: the helper is back, with the tiles still held",
              rift_tiles_running(&t) && t.hello && t.pid != pid && rift_tiles_held(&t) == 2);
        snprintf(path, sizeof(path), "%s/rift/tiles/17-3001-3000.png", state);
        unlink(path);
        snprintf(path, sizeof(path), "%s/rift/tiles/17-3001-3000.meta", state);
        unlink(path);
        base += RIFT_TILES_RETRY_MS + 1000;
        vsettle(&t, a, 2, base, 3000);
        base += 3000;
    }
    check("freshness: offline, an expired tile kept on disk is shown stale",
          rift_tiles_pixels(&t, 17, 3000, 3000, NULL, &stale) && stale);
    check("freshness: and one the disk no longer has is kept in memory, stale",
          rift_tiles_pixels(&t, 17, 3001, 3000, NULL, &stale) && stale);
    gen = t.gen;
    rift_tiles_want(&t, a, 2, base);
    check("freshness: neither is asked for again at once", t.gen == gen);
    rift_tiles_want(&t, a, 2, base + RIFT_TILES_RETRY_MS + 1);
    check("freshness: both are, now and then: the network may be back", t.gen != gen && t.pending == 2);
    rift_tiles_stop(&t);

    /* max-age one day: not asked for until the day is over, and then
     * answered from the cache, with nothing asked of the server. The
     * helper's clock is the real one, so its copy is still fresh. */
    c = config(RIFT_TILE_URL_FAKE);
    rift_tiles_start(&t, &c, now_ms());
    row(a, 2, 17, 3010, 3000);
    settle(&t, a, 2, 3000);
    png = cache_inode(17, 3010, 3000, "png");
    meta = cache_inode(17, 3010, 3000, "meta");
    base = now_ms();
    gen = t.gen;
    rift_tiles_want(&t, a, 2, base + 3600 * 1000);
    check("freshness: a tile still fresh is not asked for again", t.gen == gen);
    base += 24 * 3600 * 1000 + 1000;
    rift_tiles_want(&t, a, 2, base);
    check("freshness: once its max-age is over it is", t.gen != gen);
    vsettle(&t, a, 2, base, 3000);
    check("freshness: and answered by the helper from its cache, as fresh",
          t.pending == 0 && cache_inode(17, 3010, 3000, "png") == png &&
              cache_inode(17, 3010, 3000, "meta") == meta &&
              rift_tiles_pixels(&t, 17, 3010, 3000, NULL, &stale) && !stale);
    rift_tiles_stop(&t);
}

/* ---- ATLAS map packs (ADR-009 Amendment 2) ------------------------------------------ */

static void make_pack(const char *atlas, const char *id, const struct atp_fixture *f, char *path, size_t len)
{
    char dir[700];

    snprintf(dir, sizeof(dir), "%s/%s", atlas, id);
    mkdir(atlas, 0755);
    mkdir(dir, 0755);
    snprintf(path, len, "%s/%s", dir, RIFT_ATLAS_PACK_FILE);
    if (f) {
        atp_fixture_write(path, f);
    }
}

/* The helper's command line, its NULs as spaces. */
static void cmdline_of(pid_t pid, char *out, size_t len)
{
    char path[64];
    FILE *f;
    size_t n = 0;
    size_t i;

    out[0] = '\0';
    snprintf(path, sizeof(path), "/proc/%d/cmdline", (int)pid);
    f = fopen(path, "rb");
    if (!f) {
        return;
    }
    n = fread(out, 1, len - 1, f);
    fclose(f);
    for (i = 0; i < n; i++) {
        out[i] = out[i] ? out[i] : ' ';
    }
    out[n] = '\0';
}

static void sources(void)
{
    struct rift_prefs p;
    char text[RIFT_STORE_FILE_MAX];

    check("source: no choice, no pack, basemap never turned on: the graticule",
          rift_map_source_for(RIFT_MAP_CHOICE_AUTO, 0, 0) == RIFT_MAP_GRID);
    check("source: no choice and a pack on the card: the pack (nothing is fetched)",
          rift_map_source_for(RIFT_MAP_CHOICE_AUTO, 0, 1) == RIFT_MAP_ATLAS);
    check("source: a pack is preferred over the network a reader allowed before",
          rift_map_source_for(RIFT_MAP_CHOICE_AUTO, 1, 2) == RIFT_MAP_ATLAS);
    check("source: basemap=1 from before this build, and no pack: OpenStreetMap, as it was",
          rift_map_source_for(RIFT_MAP_CHOICE_AUTO, 1, 0) == RIFT_MAP_OSM);
    check("source: the graticule chosen stays the graticule, pack or not",
          rift_map_source_for(RIFT_MAP_CHOICE_GRID, 1, 3) == RIFT_MAP_GRID);
    check("source: OpenStreetMap chosen stays OpenStreetMap, pack or not",
          rift_map_source_for(RIFT_MAP_CHOICE_OSM, 1, 3) == RIFT_MAP_OSM);
    check("source: ATLAS chosen and the pack gone: the graticule, never the network",
          rift_map_source_for(RIFT_MAP_CHOICE_ATLAS, 1, 0) == RIFT_MAP_GRID &&
              rift_map_source_for(RIFT_MAP_CHOICE_ATLAS, 0, 1) == RIFT_MAP_ATLAS);

    rift_prefs_defaults(&p);
    check("source: no choice by default, and none written",
          p.map_source == RIFT_MAP_CHOICE_AUTO && rift_prefs_format(&p, text, sizeof(text)) > 0 &&
              strstr(text, RIFT_PREF_MAP_SOURCE) == NULL);
    check("source: a choice is read", rift_prefs_parse(&p, "map_source=atlas\n") == 0 &&
                                          p.map_source == RIFT_MAP_CHOICE_ATLAS);
    check("source: and written", rift_prefs_format(&p, text, sizeof(text)) > 0 && strstr(text, "map_source=atlas\n"));
    check("source: a word this build could not have written is refused, and the choice kept",
          rift_prefs_parse(&p, "map_source=mapbox\n") == 64 && p.map_source == RIFT_MAP_CHOICE_ATLAS);
    check("source: every choice goes round", rift_map_choice_parse(rift_map_choice_name(RIFT_MAP_CHOICE_GRID)) ==
                                                     RIFT_MAP_CHOICE_GRID &&
                                                 rift_map_choice_parse(rift_map_choice_name(RIFT_MAP_CHOICE_OSM)) ==
                                                     RIFT_MAP_CHOICE_OSM &&
                                                 rift_map_choice_parse("") == -1);
}

static void packs(void)
{
    /* Oslo: 2 x 2 tiles at zoom 10 from 541/297, and the same ground at 11 and 12. */
    struct atp_fixture oslo = { WEB_ATP_RGB565, 10, 12, 541, 297, 2, { 105200000, 598600000, 109800000, 601200000 } };
    struct atp_fixture fake = { WEB_ATP_PNG, 8, 9, 100, 60, 1, { 0, 0, 0, 0 } };
    struct rift_tiles_config c;
    struct rift_tiles t;
    struct rift_atlas found;
    struct rift_map_tile a[RIFT_MAP_TILES_MAX];
    const struct rift_pack_info *k;
    const uint16_t *px;
    const char *why = "";
    char atlas[640];
    char empty[640];
    char good[700];
    char bad[700];
    char png[700];
    char other[700];
    char line[2048];
    char cache[700];
    bool stale = true;
    pid_t pid;
    int kept;
    int i;

    snprintf(atlas, sizeof(atlas), "%s/atlas", root);
    snprintf(empty, sizeof(empty), "%s/no-atlas", root);
    snprintf(cache, sizeof(cache), "%s/rift/tiles", state);
    make_pack(atlas, "oslo-nordmarka-night-z10-12", &oslo, good, sizeof(good));
    make_pack(atlas, "broken-outdoor-z1-2", NULL, bad, sizeof(bad));
    {
        FILE *f = fopen(bad, "wb");

        fputs("ATLASTP1 and then nothing a pack has", f);
        fclose(f);
    }
    make_pack(atlas, ".hidden", &oslo, other, sizeof(other));
    make_pack(atlas, "has space", &oslo, other, sizeof(other));
    make_pack(atlas, "no-pack-here", NULL, other, sizeof(other));
    make_pack(atlas, "linked", NULL, other, sizeof(other));
    check("packs: (a link made for the test)", symlink(good, other) == 0);

    /* ---- what is found on the card ---- */
    setenv(RIFT_ATLAS_ENV, empty, 1);
    check("packs: a card with no atlas folder has none", rift_atlas_scan(&found, state) == 0 && found.count == 0);
    setenv(RIFT_ATLAS_ENV, atlas, 1);
    check("packs: <root>/<id>/tiles.atp is a pack; a hidden folder, a name with a space, a folder without the "
          "file and a tiles.atp that is a link are not",
          rift_atlas_scan(&found, state) == 2 && found.more == 0);
    check("packs: found by name, each with its file", strcmp(found.pack[0].id, "broken-outdoor-z1-2") == 0 &&
                                                          strcmp(found.pack[1].id, "oslo-nordmarka-night-z10-12") == 0 &&
                                                          strcmp(found.pack[1].path, good) == 0);
    check("packs: a pack named for ATLAS's night style is a dark map, another is not",
          rift_atlas_id_dark(found.pack[1].id) && !rift_atlas_id_dark(found.pack[0].id));
    check("packs: an id is letters, digits, dot, dash and underscore",
          rift_atlas_id_ok("oslo_1.2-night") && !rift_atlas_id_ok("") && !rift_atlas_id_ok("..") &&
              !rift_atlas_id_ok("a/b") && !rift_atlas_id_ok("a b"));
    for (i = 0; i < 6; i++) {
        char id[32];

        snprintf(id, sizeof(id), "zz-extra-%d", i);
        make_pack(atlas, id, &oslo, other, sizeof(other));
    }
    check("packs: no more than RIFT_TILES_PACKS_MAX are used, the first by name, and the rest counted",
          rift_atlas_scan(&found, state) == RIFT_TILES_PACKS_MAX && found.more == 4 &&
              strcmp(found.pack[0].id, "broken-outdoor-z1-2") == 0 &&
              strcmp(found.pack[2].id, "zz-extra-0") == 0);
    unsetenv(RIFT_ATLAS_ENV);
    {
        char own[700];
        char mine[700];

        snprintf(own, sizeof(own), "%s/rift", state);
        mkdir(own, 0755);
        snprintf(own, sizeof(own), "%s/rift/atlas", state);
        make_pack(own, "home-night-z10-12", &oslo, mine, sizeof(mine));
        check("packs: with no override RIFT's own state directory is looked in",
              rift_atlas_scan(&found, state) >= 1 && strcmp(found.pack[0].path, mine) == 0);
        unlink(mine);
    }

    /* ---- tiles from a pack ---- */
    memset(&c, 0, sizeof(c));
    c.helper = helper;
    c.runtime = runtime;
    c.state = state;
    c.pack[0] = good;
    c.npack = 1;
    rift_tiles_init(&t);
    check("packs: the helper starts on a pack", rift_tiles_start(&t, &c, now_ms()) == 0 && rift_tiles_running(&t) &&
                                                    rift_tiles_packs(&t) == 1);
    pid = t.pid;
    kept = files_in(cache);
    row(a, 4, 11, 1082, 594);
    settle(&t, a, 4, 3000);
    cmdline_of(pid, line, sizeof(line)); /* after its hello: the helper itself, not the fork */
    check("packs: it is given the pack and no tile server, no cache and no certificates",
          strstr(line, " tiles ") && strstr(line, "--pack ") && strstr(line, good) && !strstr(line, "--url") &&
              !strstr(line, "https:") && !strstr(line, "--cache") && !strstr(line, "--fake") &&
              !strstr(line, "--ca-file"));
    check("packs: the tiles in view come from the pack", rift_tiles_held(&t) == 4 && t.taken == 4 &&
                                                             rift_tiles_status(&t, NULL) == RIFT_TILES_SHOWN);
    px = rift_tiles_pixels(&t, 11, 1083, 594, NULL, &stale);
    check("packs: each its own picture, pixel for pixel",
          px && px[255 * 256 + 255] == atp_fixture_colour(11, 1083, 594) && px[0] == atp_fixture_colour(12, 1083, 594));
    check("packs: and never stale: a pack does not expire", px && !stale);
    k = rift_tiles_pack(&t, 0);
    check("packs: the helper said what the pack is: its zooms, its tiles",
          k && k->said == 1 && k->format == WEB_ATP_RGB565 && k->min_zoom == 10 && k->max_zoom == 12 && k->count == 84);
    check("packs: and the box it covers", k && k->have_bounds && fabs(k->west - 10.52) < 1e-6 &&
                                              fabs(k->south - 59.86) < 1e-6 && fabs(k->east - 10.98) < 1e-6 &&
                                              fabs(k->north - 60.12) < 1e-6);
    check("packs: nothing was kept in the tile cache", files_in(cache) == kept);
    check("packs: nor left in the session's directory", files_in(t.out_dir) == 0);
    {
        int gen = t.gen;

        rift_tiles_want(&t, a, 4, now_ms() + 30LL * 24 * 3600 * 1000);
        check("packs: a month on, a tile held is not asked for again", t.gen == gen);
    }

    /* ---- past the pack's closest zoom: enlarged from it ---- */
    a[0].z = 13;
    a[0].x = 4332; /* the top-left quarter of 12/2166/1190 */
    a[0].y = 2380;
    a[1].z = 13;
    a[1].x = 4333; /* its top-right */
    a[1].y = 2380;
    a[2].z = 15;
    a[2].x = 17335; /* three levels in: the last */
    a[2].y = 9527;
    settle(&t, a, 3, 3000);
    px = rift_tiles_pixels(&t, 13, 4332, 2380, NULL, &stale);
    check("packs: one level past the pack a tile is its parent's quarter, enlarged",
          rift_tiles_status(&t, NULL) == RIFT_TILES_SHOWN && px &&
              px[128 * 256 + 128] == atp_fixture_colour(13, 2166, 1190) && !stale);
    px = rift_tiles_pixels(&t, 13, 4333, 2380, NULL, NULL);
    check("packs: the quarter beside it the parent's other colour", px &&
                                                                         px[128 * 256 + 128] == atp_fixture_colour(12, 2166, 1190));
    check("packs: three levels past it still a picture", rift_tiles_pixels(&t, 15, 17335, 9527, NULL, NULL) != NULL);
    a[0].z = 16;
    a[0].x = 34670;
    a[0].y = 19054;
    settle(&t, a, 1, 3000);
    check("packs: four levels past it there is no map, and that is said as a zoom the pack has not",
          !rift_tiles_pixels(&t, 16, 34670, 19054, NULL, NULL) &&
              rift_tiles_status(&t, &why) == RIFT_TILES_OUTSIDE && strcmp(why, "zoom") == 0);
    a[0].z = 9;
    a[0].x = 270;
    a[0].y = 148;
    settle(&t, a, 1, 3000);
    check("packs: nor further out than the pack goes", rift_tiles_status(&t, &why) == RIFT_TILES_OUTSIDE &&
                                                           strcmp(why, "zoom") == 0);

    /* ---- the pack's edge ---- */
    row(a, 3, 11, 1085, 594); /* 1085 is its last column; 1086 and 1087 are east of it */
    settle(&t, a, 3, 3000);
    check("packs: at its edge the tiles it has are shown and the rest left to the graticule",
          rift_tiles_pixels(&t, 11, 1085, 594, NULL, NULL) && !rift_tiles_pixels(&t, 11, 1086, 594, NULL, NULL) &&
              !rift_tiles_pixels(&t, 11, 1087, 594, NULL, NULL));
    check("packs: said as outside the pack, not as an error or as offline",
          rift_tiles_status(&t, &why) == RIFT_TILES_OUTSIDE && strcmp(why, "outside") == 0);
    check("packs: all of it with the one helper", t.pid == pid && t.starts == 1);
    rift_tiles_stop(&t);
    check("packs: stop ends the helper and removes its directory", gone(pid) && dirs_left() == 0 &&
                                                                       rift_tiles_packs(&t) == 0);

    /* ---- a pack that cannot be read ---- */
    c.pack[0] = bad;
    rift_tiles_start(&t, &c, now_ms());
    row(a, 2, 11, 1082, 594);
    settle(&t, a, 2, 3000);
    k = rift_tiles_pack(&t, 0);
    check("packs: a file that is not a pack is refused by the helper, which says why",
          k && k->said == -1 && strcmp(k->why, "format") == 0);
    check("packs: the map says the pack cannot be read; nothing is shown and nothing crashes",
          rift_tiles_running(&t) && rift_tiles_held(&t) == 0 &&
              rift_tiles_status(&t, &why) == RIFT_TILES_BAD_PACK && strcmp(why, "format") == 0);
    rift_tiles_stop(&t);

    c.pack[0] = "/nonexistent/atlas/x/tiles.atp";
    rift_tiles_start(&t, &c, now_ms());
    settle(&t, a, 2, 3000);
    check("packs: a pack that has gone from the card likewise",
          rift_tiles_status(&t, &why) == RIFT_TILES_BAD_PACK && strcmp(why, "open") == 0);
    rift_tiles_stop(&t);

    /* ---- several packs: a bad one beside a good one, and encoded pictures ---- */
    make_pack(atlas, "fake-png-z8-9", &fake, png, sizeof(png));
    c.pack[0] = bad;
    c.pack[1] = good;
    c.pack[2] = png;
    c.npack = 3;
    rift_tiles_start(&t, &c, now_ms());
    row(a, 2, 11, 1082, 594);
    a[2].z = 9;
    a[2].x = 200;
    a[2].y = 120;
    settle(&t, a, 3, 3000);
    check("packs: a bad pack beside good ones costs only itself",
          rift_tiles_pack(&t, 0)->said == -1 && rift_tiles_pack(&t, 1)->said == 1 &&
              rift_tiles_pack(&t, 2)->said == 1 && rift_tiles_status(&t, NULL) == RIFT_TILES_SHOWN);
    check("packs: each tile from the pack that holds it, and a pack of encoded pictures is decoded by the helper",
          rift_tiles_pixels(&t, 11, 1082, 594, NULL, NULL) && rift_tiles_pixels(&t, 9, 200, 120, NULL, NULL) &&
              rift_tiles_pack(&t, 2)->format == WEB_ATP_PNG && !rift_tiles_pack(&t, 2)->have_bounds);
    rift_tiles_stop(&t);

    /* ---- a wide pack and a closer one together, the wide one listed first ---- */
    {
        /* The same ground two levels out: one tile at zoom 8 (135/74), four at 9. */
        struct atp_fixture wide_f = { WEB_ATP_RGB565, 8, 9, 135, 74, 1, { 0, 0, 0, 0 } };
        char wide[700];

        make_pack(atlas, "country-night-z8-9", &wide_f, wide, sizeof(wide));
        c.pack[0] = wide;
        c.pack[1] = good;
        c.npack = 2;
        rift_tiles_start(&t, &c, now_ms());
        a[0].z = 11;
        a[0].x = 1083; /* the closer pack has it */
        a[0].y = 594;
        a[1].z = 10;
        a[1].x = 540; /* beside the closer pack; under the wide one's 9/270/148 */
        a[1].y = 296;
        a[2].z = 9;
        a[2].x = 271; /* the wide pack's own */
        a[2].y = 149;
        settle(&t, a, 3, 3000);
        px = rift_tiles_pixels(&t, 11, 1083, 594, NULL, NULL);
        check("packs: where a closer pack has the tile it is that pack's own, not the wide pack's enlarged over it",
              px && px[255 * 256 + 255] == atp_fixture_colour(11, 1083, 594));
        px = rift_tiles_pixels(&t, 10, 540, 296, NULL, NULL);
        check("packs: beside the closer pack the wide one is enlarged, so the map does not end at the closer pack's edge",
              px && px[128 * 256 + 128] == atp_fixture_colour(10, 270, 148));
        px = rift_tiles_pixels(&t, 9, 271, 149, NULL, NULL);
        check("packs: and further out the wide pack's own tiles are shown",
              px && px[255 * 256 + 255] == atp_fixture_colour(9, 271, 149));
        rift_tiles_stop(&t);
        unlink(wide);
    }

    /* ---- a pack that changes under the helper ---- */
    c.pack[0] = good;
    c.npack = 1;
    rift_tiles_start(&t, &c, now_ms());
    row(a, 2, 11, 1082, 594);
    settle(&t, a, 2, 3000);
    check("packs: (the pack is read)", rift_tiles_held(&t) == 2);
    check("packs: (and then cut short on the card)", truncate(good, WEB_ATP_HEADER_BYTES + 200) == 0);
    row(a, 2, 12, 2166, 1190);
    settle(&t, a, 2, 3000);
    check("packs: a pack cut short under the helper gives no tile, and the helper lives",
          rift_tiles_running(&t) && !rift_tiles_pixels(&t, 12, 2166, 1190, NULL, NULL) &&
              rift_tiles_status(&t, NULL) == RIFT_TILES_OUTSIDE);
    rift_tiles_stop(&t);

    /* ---- a helper that does not know packs is never used for them ---- */
    {
        char old[700];
        FILE *f;

        snprintf(old, sizeof(old), "%s/old-helper", root);
        f = fopen(old, "w");
        fputs("#!/bin/sh\nprintf 'hello\\t2\\tnet,img:png\\n'\nexec sleep 30\n", f);
        fclose(f);
        chmod(old, 0755);
        c.helper = old;
        atp_fixture_write(good, &oslo);
        rift_tiles_start(&t, &c, now_ms());
        pid = t.pid;
        settle(&t, a, 2, 1500);
        rift_tiles_poll(&t, now_ms());
        check("packs: a helper that does not say it reads packs is stopped, not asked for tiles",
              t.gen == 0 && (gone(pid) || !rift_tiles_running(&t) || t.killed));
        rift_tiles_stop(&t);
    }
    check("packs: nothing is left behind", dirs_left() == 0);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: rift_tiles_test <pos-browser>\n");
        return 2;
    }
    helper = argv[1];
    if (helper[0] != '/') {
        static char abs[700];
        char cwd[512];

        if (getcwd(cwd, sizeof(cwd))) {
            snprintf(abs, sizeof(abs), "%s/%s", cwd, helper);
            helper = abs;
        }
    }
    if (!mkdtemp(root)) {
        printf("FAIL a temporary directory\n");
        return 1;
    }
    snprintf(runtime, sizeof(runtime), "%s/run", root);
    snprintf(state, sizeof(state), "%s/state", root);
    mkdir(runtime, 0755);
    mkdir(state, 0755);
    setenv("POCKETOS_LOG_STDERR", "0", 1);
    geometry();
    client();
    freshness();
    sources();
    packs();
    {
        char cmd[700];

        snprintf(cmd, sizeof(cmd), "rm -rf '%s'", root);
        if (system(cmd) != 0) {
            printf("note: %s was not removed\n", root);
        }
    }
    printf("rift_tiles_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
