/*
 * What the launcher costs to draw (DS §69.8): a host bench, not a test.
 *
 * Builds the launcher as the shell does - over the home photograph, which
 * the shell keeps behind it - on a display that draws into memory and throws
 * the pixels away, and times whole-screen redraws of each of its pages in
 * both orientations: the launcher's own page, a folder's wall, the favorite
 * picker (the longest wall), and the picker scrolled half a screen, which is
 * what a frame of a scroll costs. It also prints what each page holds: LVGL
 * objects and bytes of art.
 *
 * The numbers are this machine's, for comparing one launcher with another on
 * the same machine (the same file builds against the launcher before DS §69:
 * it uses only home.h); they are not the K230's frame times, and nothing
 * here claims a frame rate on the panel.
 *
 *     launcher_render_bench [frames]        default 200
 *
 * Built by ui/shell/CMakeLists.txt (host only). Run it from the source tree,
 * or with POCKETOS_ART_DIR set, so the art is found.
 *
 * Copyright (c) 2026 Doors authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "art.h"
#include "home.h"
#include "pocketui.h"
#include "pos_input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PANEL_W 568
#define PANEL_H 1232

int pocketos_shell_reduced_motion(void)
{
    return 0;
}

static void on_open(const struct pocketos_app *app)
{
    (void)app;
}

static void on_nothing(void)
{
}

static char kept[3][32] = { "vision", "packetshark", "deskbuddy" };

static const char *fav_get(int slot)
{
    return (slot >= 0 && slot < 3) ? kept[slot] : NULL;
}

static int fav_set(int slot, const char *id)
{
    if (slot >= 0 && slot < 3) {
        snprintf(kept[slot], sizeof(kept[slot]), "%s", id ? id : "");
    }
    return 0;
}

static const struct home_actions actions = { on_open, on_nothing, on_nothing, fav_get, fav_set };

/* The simulator shell's registry (ui/shell/shell.c), by id and name. */
static const char *const ids[][2] = {
    { "radio", "Radio" }, { "system", "System" }, { "fleet", "Fleet" }, { "radar", "Radar" }, { "timber", "Timber" },
    { "notes", "Notes" }, { "clock", "Clock" }, { "calendar", "Calendar" }, { "calculator", "Calculator" },
    { "settings", "Settings" }, { "wave", "Wave" }, { "rift", "RIFT" }, { "files", "Files" }, { "camera", "Camera" },
    { "browser", "Browser" }, { "recorder", "Recorder" }, { "vision", "Vision" }, { "video", "Video" },
    { "solitaire", "Solitaire" }, { "blackjack", "Blackjack" }, { "poker", "Poker" }, { "neon-outpost", "Relay Nine" },
    { "2048", "2048" }, { "mp3", "RetroAmp" }, { "deskbuddy", "DeskBuddy" }, { "terminal", "Terminal" },
    { "photo", "Photo" }, { "rotorterror", "RotorTerror" }, { "zabbix", "Zabbix" }, { "packetshark", "PacketShark" },
};
#define NAPPS (sizeof(ids) / sizeof(ids[0]))
static struct pocketos_app defs[NAPPS];
static const struct pocketos_app *registry[NAPPS];

/* One 40-line strip, as the panel's partial rendering uses. */
static uint8_t draw_buf[PANEL_H * 40 * 2];
static lv_display_t *disp;
static lv_obj_t *backdrop;
static lv_obj_t *content;
static lv_image_dsc_t *bg;
static unsigned long flushed;

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)px;
    flushed += (unsigned long)lv_area_get_size(a);
    lv_display_flush_ready(d);
}

static void pump(int ms)
{
    int t;

    for (t = 0; t < ms; t += 5) {
        lv_tick_inc(5);
        lv_timer_handler();
    }
}

static int objects(lv_obj_t *o)
{
    uint32_t i;
    int n = 1;

    for (i = 0; i < lv_obj_get_child_count(o); i++) {
        n += objects(lv_obj_get_child(o, (int32_t)i));
    }
    return n;
}

static double now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void measure(const char *what, int frames)
{
    double t0;
    int k;

    pump(40);
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(disp); /* warm: fonts, caches */
    flushed = 0;
    t0 = now_ms();
    for (k = 0; k < frames; k++) {
        lv_obj_invalidate(lv_screen_active());
        lv_refr_now(disp);
    }
    printf("%-34s %7.3f ms/frame  %6lu px/frame  %4d objects  %8u bytes of art\n", what, (now_ms() - t0) / frames,
           flushed / (unsigned long)frames, objects(content), (unsigned)art_bytes_held());
}

static void build(bool landscape)
{
    struct pos_display_geometry g;
    struct pos_panel panel;
    lv_area_t keepout;
    double t0;

    memset(&panel, 0, sizeof(panel));
    panel.width = PANEL_W;
    panel.height = PANEL_H;
    panel.corners.top_left = panel.corners.top_right = 30;
    panel.corners.bottom_left = panel.corners.bottom_right = 30;
    pos_display_geometry_init(&g, &panel, landscape ? POS_ROTATION_270 : POS_ROTATION_0);
    pocketui_set_display_geometry(&g);
    lv_display_set_resolution(disp, g.width, g.height);
    lv_obj_set_size(content, g.width, g.height);
    lv_obj_set_pos(content, 0, 0);
    bg = art_load_background("home", landscape);
    if (bg) {
        lv_image_set_src(backdrop, bg);
        lv_obj_align(backdrop, LV_ALIGN_CENTER, 0, 0);
    }
    pump(20);
    keepout.x1 = g.width - (landscape ? 50 : 30) - 113;
    keepout.y1 = 14;
    keepout.x2 = keepout.x1 + 113 - 1;
    keepout.y2 = 14 + 44 - 1;
    t0 = now_ms();
    home_create(content, registry, NAPPS, landscape, &keepout, &actions);
    lv_obj_update_layout(content);
    printf("%-34s %7.3f ms to build\n", landscape ? "landscape launcher" : "portrait launcher", now_ms() - t0);
    home_set_time("13:49", "Wednesday 25 November");
    home_keys_attach();
}

static void teardown(void)
{
    home_destroy();
    lv_image_set_src(backdrop, NULL);
    art_free(bg);
    bg = NULL;
    pump(40);
}

/* Drag the wall up by dy with the finger's own path through LVGL. */
static lv_indev_state_t finger_state = LV_INDEV_STATE_RELEASED;
static lv_point_t finger_point;

static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->state = finger_state;
    data->point = finger_point;
}

static void drag_up(int32_t dy)
{
    int32_t h = lv_display_get_vertical_resolution(disp);
    int32_t w = lv_display_get_horizontal_resolution(disp);
    int k;

    finger_point.x = w / 2 + 90;
    finger_point.y = h - 40;
    finger_state = LV_INDEV_STATE_PRESSED;
    pump(30);
    for (k = 0; k < dy / 10; k++) {
        finger_point.y -= 10;
        pump(10);
    }
    pump(80);
    finger_state = LV_INDEV_STATE_RELEASED;
    pump(300);
    finger_point.x = 0;
    finger_point.y = 0;
    pump(20);
}

int main(int argc, char **argv)
{
    int frames = argc > 1 ? atoi(argv[1]) : 200;
    lv_indev_t *pointer;
    size_t k;
    int o;

    setvbuf(stdout, NULL, _IOLBF, 0);
    for (k = 0; k < NAPPS; k++) {
        defs[k].id = ids[k][0];
        defs[k].name = ids[k][1];
        defs[k].icon = LV_SYMBOL_FILE;
        registry[k] = &defs[k];
    }
    lv_init();
    disp = lv_display_create(PANEL_W, PANEL_H);
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, read_cb);
    pos_input_init();
    pocketui_init();
    backdrop = lv_image_create(lv_screen_active());
    pos_style_add(backdrop, POS_STYLE_ENV_BG, 0);
    content = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(content);

    printf("launcher_render_bench: %d frames a page, 40-line strips, RGB565\n", frames > 0 ? frames : 200);
    if (frames <= 0) {
        frames = 200;
    }
    for (o = 0; o < 2; o++) {
        const char *w = o ? "landscape" : "portrait";
        char what[64];

        build(o == 1);
        snprintf(what, sizeof(what), "%s: the launcher's page", w);
        measure(what, frames);
        home_folder_open("apps");
        snprintf(what, sizeof(what), "%s: Apps", w);
        measure(what, frames);
        home_folder_open("utilities");
        snprintf(what, sizeof(what), "%s: Utilities", w);
        measure(what, frames);
        home_folder_open("games");
        snprintf(what, sizeof(what), "%s: Games (the hub)", w);
        measure(what, frames);
        home_folder_close();
        home_favorite_pick(2);
        snprintf(what, sizeof(what), "%s: the picker", w);
        measure(what, frames);
        drag_up(o ? 280 : 600);
        snprintf(what, sizeof(what), "%s: the picker, scrolled", w);
        measure(what, frames);
        home_folder_close();
        teardown();
    }
    printf("after: %u bytes of art held\n", (unsigned)art_bytes_held());
    return 0;
}
