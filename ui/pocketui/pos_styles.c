/*
 * PocketUI shared styles implementation. See pos_styles.h.
 *
 * This is the only file allowed to turn tokens into lv_color_t and to name
 * font symbols (enforced by tests/style_lint.sh).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pos_styles.h"

#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(pos_font_sans_16)
LV_FONT_DECLARE(pos_font_sans_19)
LV_FONT_DECLARE(pos_font_sans_20)
LV_FONT_DECLARE(pos_font_sans_22)
LV_FONT_DECLARE(pos_font_sans_24)
LV_FONT_DECLARE(pos_font_sans_28)
LV_FONT_DECLARE(pos_font_sans_20_semibold)
LV_FONT_DECLARE(pos_font_sans_24_semibold)
LV_FONT_DECLARE(pos_font_sans_28_semibold)
LV_FONT_DECLARE(pos_font_sans_32_semibold)
LV_FONT_DECLARE(pos_font_sans_40_semibold)
LV_FONT_DECLARE(pos_font_sans_48_semibold)
LV_FONT_DECLARE(pos_font_mono_14)
LV_FONT_DECLARE(pos_font_mono_17)
LV_FONT_DECLARE(pos_font_mono_19)
LV_FONT_DECLARE(pos_font_mono_20)
LV_FONT_DECLARE(pos_font_mono_24)
LV_FONT_DECLARE(pos_font_mono_28)
LV_FONT_DECLARE(pos_font_mono_16_medium)
LV_FONT_DECLARE(pos_font_mono_19_medium)
LV_FONT_DECLARE(pos_font_mono_22_medium)
LV_FONT_DECLARE(pos_font_serif_italic_32)
LV_FONT_DECLARE(pos_font_serif_italic_48)
LV_FONT_DECLARE(pos_font_clock_64)
LV_FONT_DECLARE(pos_font_clock_96)

/* ---- type roles to fonts (DS §3, §46) ------------------------------------ *
 *
 * pos_theme.c says which face and size a semantic role takes at the current
 * text size; this is the one table that turns that into a bitmap font. The
 * fonts are const data in the binary, so the sizes not in use cost flash and
 * nothing else: no font is loaded or copied at run time.
 */
static const struct {
    enum pos_type_face face;
    int px;
    const lv_font_t *font;
} type_fonts[] = {
    { POS_FACE_SANS, 16, &pos_font_sans_16 },
    { POS_FACE_SANS, 19, &pos_font_sans_19 },
    { POS_FACE_SANS, 20, &pos_font_sans_20 },
    { POS_FACE_SANS, 22, &pos_font_sans_22 },
    { POS_FACE_SANS, 24, &pos_font_sans_24 },
    { POS_FACE_SANS, 28, &pos_font_sans_28 },
    { POS_FACE_SANS_SEMIBOLD, 24, &pos_font_sans_24_semibold },
    { POS_FACE_SANS_SEMIBOLD, 28, &pos_font_sans_28_semibold },
    { POS_FACE_SANS_SEMIBOLD, 32, &pos_font_sans_32_semibold },
    { POS_FACE_SANS_SEMIBOLD, 40, &pos_font_sans_40_semibold },
    { POS_FACE_SANS_SEMIBOLD, 48, &pos_font_sans_48_semibold },
    { POS_FACE_MONO, 14, &pos_font_mono_14 },
    { POS_FACE_MONO, 17, &pos_font_mono_17 },
    { POS_FACE_MONO, 19, &pos_font_mono_19 },
    { POS_FACE_MONO, 20, &pos_font_mono_20 },
    { POS_FACE_MONO, 24, &pos_font_mono_24 },
    { POS_FACE_MONO, 28, &pos_font_mono_28 },
    { POS_FACE_MONO_MEDIUM, 16, &pos_font_mono_16_medium },
    { POS_FACE_MONO_MEDIUM, 19, &pos_font_mono_19_medium },
    { POS_FACE_MONO_MEDIUM, 22, &pos_font_mono_22_medium },
    { POS_FACE_SERIF_ITALIC, 32, &pos_font_serif_italic_32 },
    { POS_FACE_SERIF_ITALIC, 48, &pos_font_serif_italic_48 },
};

#define TYPE_FONT_COUNT ((int)(sizeof(type_fonts) / sizeof(type_fonts[0])))

const lv_font_t *pos_type_font(struct pos_type_spec spec)
{
    const lv_font_t *best = NULL;
    int best_px = 0;
    int i;

    /* Exact, or else the largest of the face that is not larger (tests/
     * text_size_test.c proves every role at every size is exact). */
    for (i = 0; i < TYPE_FONT_COUNT; i++) {
        if (type_fonts[i].face != spec.face) {
            continue;
        }
        if (type_fonts[i].px == spec.px) {
            return type_fonts[i].font;
        }
        if (type_fonts[i].px < spec.px && type_fonts[i].px > best_px) {
            best = type_fonts[i].font;
            best_px = type_fonts[i].px;
        }
    }
    return best ? best : &pos_font_sans_16;
}

bool pos_type_font_exact(struct pos_type_spec spec)
{
    int i;

    for (i = 0; i < TYPE_FONT_COUNT; i++) {
        if (type_fonts[i].face == spec.face && type_fonts[i].px == spec.px) {
            return true;
        }
    }
    return false;
}

static const lv_font_t *role_font(enum pos_type_role role)
{
    return pos_type_font(pos_type_current(role));
}

#define POS_RADIUS 6
#define POS_PAD 20
#define POS_CHIP_HEIGHT 36
#define POS_FOCUS_OUTLINE 2
#define POS_FIELD_PAD 16 /* DS §17.1 */
#define POS_CARET_W 2    /* DS §17.1 */

lv_color_t pos_game_color(enum pos_game_ink ink)
{
    static const uint32_t palette[POS_GAME_INK_COUNT]={
        0x173a50,0x365e78,0x52c8e5,0x8edbf2,0x27899f,0x9d8ff0,
        0x58e5d0,0x227e94,0xff5579,0x7d294d,0x030810,0xd8f3ff,
        0x6e9ab3,0x9db7ca,0x0c1a2a,0x244458,0x254b65
    };
    return lv_color_hex(palette[ink>=0&&ink<POS_GAME_INK_COUNT?ink:POS_GAME_TEXT]);
}

lv_color_t pos_fleet_ink(enum pos_fleet_ink ink)
{
    return lv_color_hex(pos_fleet_rgb(ink));
}

lv_color_t pos_radar_ink(enum pos_radar_ink ink)
{
    return lv_color_hex(pos_radar_rgb(ink));
}

uint32_t pos_cards_rgb(enum pos_cards_ink ink)
{
    static const uint32_t palette[POS_CARDS_INK_COUNT] = {
        [POS_CARDS_IVORY] = 0xfaf4e4,       [POS_CARDS_GOLD] = 0xd9b66a,        [POS_CARDS_DIM] = 0xa89f8c,
        [POS_CARDS_DARK] = 0x1a1714,        [POS_CARDS_ROOM] = 0x000000,        [POS_CARDS_SHADE] = 0x000000,
        [POS_CARDS_COURT_BLUE] = 0x2c4370,  [POS_CARDS_COURT_GOLD] = 0xc9a24e,  [POS_CARDS_COURT_FACE] = 0xf3e2c2,
        [POS_CARDS_COURT_FRAME] = 0xe9d9b0, [POS_CARDS_HAIR_KING] = 0xcfc7b6,   [POS_CARDS_HAIR_QUEEN] = 0x8a4a22,
        [POS_CARDS_HAIR_JACK] = 0x3b2a1c,   [POS_CARDS_CLARET] = 0x7d2130,      [POS_CARDS_CLARET_DEEP] = 0x3a0d16,
        [POS_CARDS_INDIGO] = 0x40377c,      [POS_CARDS_INDIGO_DEEP] = 0x1c183c, [POS_CARDS_GREEN] = 0x226347,
        [POS_CARDS_GREEN_DEEP] = 0x0e2f22,  [POS_CARDS_CHIP_500] = 0x6a3fa0,    [POS_CARDS_CHIP_500_RIM] = 0xe9dcf7,
        [POS_CARDS_CHIP_100] = 0x1c1a18,    [POS_CARDS_CHIP_100_RIM] = 0xd9b66a, [POS_CARDS_CHIP_50] = 0x2e7d55,
        [POS_CARDS_CHIP_50_RIM] = 0xeaf3ea, [POS_CARDS_CHIP_10] = 0x3f5f8f,     [POS_CARDS_CHIP_10_RIM] = 0xe6edf7,
    };

    return palette[ink >= 0 && ink < POS_CARDS_INK_COUNT ? ink : POS_CARDS_IVORY];
}

lv_color_t pos_cards_color(enum pos_cards_ink ink)
{
    return lv_color_hex(pos_cards_rgb(ink));
}

/* ---- the Terminal's palettes (pos_styles.h) ------------------------------ */

static const struct {
    const char *id;
    const char *name;
    uint32_t ink[POS_TERM_INK_COUNT];
} term_palettes[POS_TERM_PALETTE_COUNT] = {
    [POS_TERM_PALETTE_DOORS] = { "doors", "DOORS", { 0 } }, /* the theme's: term_doors_ink() */
    /* P1 phosphor: a soft green that is easy to read for hours, not the
     * saturated #33ff66 of a film prop. */
    [POS_TERM_PALETTE_GREEN] = { "green", "GREEN",
        { 0x2a5a3a, 0xff7468, 0x3ddc6e, 0xd7e35a, 0x58b9e0, 0xcf98ee, 0x4fe0c0, 0xa9e8bd,
          0x5c9370, 0xff9a90, 0x8dffae, 0xf0f58a, 0x8cd6f2, 0xe0b8f8, 0x8af5dc, 0xe6ffee,
          0x62f08e, 0x000000, 0x8dffae, 0x001a08, 0x1b5230, 0x0f2417 } },
    /* P3 phosphor: amber. */
    [POS_TERM_PALETTE_AMBER] = { "amber", "AMBER",
        { 0x5e4420, 0xff7663, 0xb9d466, 0xffd24a, 0x7cbbe0, 0xeaa0d4, 0x7fd6c2, 0xf0cf9a,
          0x9a7440, 0xff9a8a, 0xd4ea8a, 0xffe27a, 0xa4d2ee, 0xf4bfe5, 0xa8e8d8, 0xfff1d6,
          0xffb454, 0x000000, 0xffc978, 0x1f1200, 0x5a3b10, 0x261a08 } },
    /* Paper white: greys, with the ANSI colours as quiet tints of
     * themselves - told apart, never loud. */
    [POS_TERM_PALETTE_MONO] = { "mono", "MONO",
        { 0x4a4a4a, 0xe39a94, 0xa9cfae, 0xd8cf9f, 0xa3bbdc, 0xcbacd6, 0x9fcfd0, 0xc4c4c4,
          0x808080, 0xf2b8b3, 0xc6e8ca, 0xefe7ba, 0xc0d1ee, 0xdfc6e8, 0xbfe7e8, 0xffffff,
          0xe8e8e8, 0x000000, 0xffffff, 0x000000, 0x3c3c3c, 0x1c1c1c } },
};

/* DOORS: the mapping the Terminal has always drawn in. */
static lv_color_t term_doors_ink(unsigned ink)
{
    static const unsigned identity[8] = { 0, 0, 3, 2, 5, 7, 4, 0 };

    switch (ink) {
    case 0: return pos_theme_color(POS_COLOR_TEXT_MUTED);
    case 7:
    case 8: return pos_theme_color(POS_COLOR_TEXT_SECONDARY);
    case 15:
    case POS_TERM_INK_FG: return pos_theme_color(POS_COLOR_TEXT_PRIMARY);
    case POS_TERM_INK_BG: return pos_theme_color(POS_COLOR_BG);
    case POS_TERM_INK_CURSOR: return pos_theme_color(POS_COLOR_ACCENT_PRIMARY);
    case POS_TERM_INK_ON_CURSOR: return pos_theme_color(POS_COLOR_TEXT_ON_ACCENT);
    case POS_TERM_INK_SELECTION:
        return lv_color_mix(pos_theme_color(POS_COLOR_ACCENT_PRIMARY), pos_theme_color(POS_COLOR_BG), LV_OPA_30);
    case POS_TERM_INK_DIM: return pos_theme_color(POS_COLOR_SURFACE_RAISED);
    default:
        if (ink < 16) {
            lv_color_t c = pos_identity_hue(identity[ink & 7]);

            return ink >= 8 ? lv_color_lighten(c, LV_OPA_30) : c;
        }
        return pos_theme_color(POS_COLOR_TEXT_PRIMARY);
    }
}

lv_color_t pos_term_ink(enum pos_term_palette palette, unsigned ink)
{
    enum pos_mode m = pos_theme_current_mode();
    uint32_t rgb;

    if (ink >= POS_TERM_INK_COUNT) {
        ink = POS_TERM_INK_FG;
    }
    if (palette <= POS_TERM_PALETTE_DOORS || palette >= POS_TERM_PALETTE_COUNT) {
        return term_doors_ink(ink);
    }
    rgb = term_palettes[palette].ink[ink];
    if (m == POS_MODE_NIGHT) {
        rgb = pos_mix(pos_mix(rgb, 0x000000, 0.50), 0xffb060, rgb ? 0.15 : 0.0);
    } else if (m == POS_MODE_OUTDOOR && ink != POS_TERM_INK_BG && ink != POS_TERM_INK_ON_CURSOR) {
        rgb = pos_mix(rgb, 0xffffff, 0.15);
    }
    return lv_color_hex(rgb);
}

const char *pos_term_palette_id(enum pos_term_palette palette)
{
    return term_palettes[palette >= 0 && palette < POS_TERM_PALETTE_COUNT ? palette : 0].id;
}

const char *pos_term_palette_name(enum pos_term_palette palette)
{
    return term_palettes[palette >= 0 && palette < POS_TERM_PALETTE_COUNT ? palette : 0].name;
}

/* ---- RetroAmp's skins (pos_styles.h) ------------------------------------- */

/* The chassis: the family's own colours (RetroAmp for Android,
 * ui/Theme.kt RetroColors), the same in every skin. */
static const uint32_t amp_chassis[POS_AMP_LCD] = {
    [POS_AMP_FRAME] = 0x1b1c23,          [POS_AMP_FRAME_HI] = 0x2e3039,
    [POS_AMP_FRAME_LO] = 0x14151a,       [POS_AMP_GROOVE] = 0x06070a,
    [POS_AMP_EDGE] = 0x50535f,           [POS_AMP_HEADER_LINE] = 0x4a4d5a,
    [POS_AMP_HEADER_TEXT] = 0xb9bccb,    [POS_AMP_TEXT] = 0xd9dbe6,
    [POS_AMP_TEXT_DIM] = 0x8b8e9d,       [POS_AMP_BUTTON_TOP] = 0x4b4e5b,
    [POS_AMP_BUTTON_BOTTOM] = 0x22232b,  [POS_AMP_BUTTON_TOP_PRESSED] = 0x17181d,
    [POS_AMP_BUTTON_BOTTOM_PRESSED] = 0x2b2d37, [POS_AMP_BUTTON_HIGHLIGHT] = 0x7d8192,
    [POS_AMP_TOGGLE_OFF] = 0x7c7f8e,     [POS_AMP_LED_OFF] = 0x12140f,
    [POS_AMP_THUMB_TOP] = 0xe2e4ee,      [POS_AMP_THUMB_BOTTOM] = 0x6e7181,
    [POS_AMP_PEAK] = 0xe9ecf5,           [POS_AMP_BLACK] = 0x000000,
    [POS_AMP_WHITE] = 0xffffff,          [POS_AMP_GAUGE_TOP] = 0xffe7a8,
    [POS_AMP_GAUGE_BOTTOM] = 0xc98a36,   [POS_AMP_GAUGE_INK] = 0x1b1408,
    [POS_AMP_GAUGE_RED] = 0xc0281a,      [POS_AMP_GAUGE_LAMP] = 0xff3b25,
    [POS_AMP_GAUGE_LAMP_OFF] = 0x5a1a10,
};

static const struct {
    const char *id;
    const char *name;
    uint32_t ink[POS_AMP_INK_COUNT - POS_AMP_LCD];
} amp_skins[POS_AMP_SKIN_COUNT] = {
    /* The family's: green phosphor, amber accent. */
    [POS_AMP_SKIN_CLASSIC] = { "classic", "CLASSIC",
        { 0x3df574, 0x22a04c, 0x0b2b15, 0x07130b, 0x030805, 0x050d08, 0x051a0c, 0xffb32e, 0x8fe3a8, 0x060b08,
          0x12b34a, 0x22d95a, 0xf2d43a, 0xffb32e, 0xff4a38, 0x54edca } },
    /* A nixie-warm display with a cool accent. */
    [POS_AMP_SKIN_AMBER] = { "amber", "AMBER",
        { 0xffb648, 0xb07a2c, 0x2e1d08, 0x140d05, 0x080502, 0x0d0905, 0x1c1205, 0x7fe0ff, 0xecc88c, 0x0b0805,
          0xb86c12, 0xe58e1f, 0xffd24a, 0xffe9a0, 0xff4a38, 0xffdc94 } },
    /* A vacuum-fluorescent blue with the family's amber. */
    [POS_AMP_SKIN_ICE] = { "ice", "ICE",
        { 0x62e8ff, 0x2f93ad, 0x0b2530, 0x061016, 0x03080b, 0x050b0f, 0x06171f, 0xffb32e, 0xa4deec, 0x06090b,
          0x1f8fc0, 0x2cb9e8, 0x8af0ff, 0xe0fbff, 0xff6fb0, 0xbcf5ff } },
    /* A red LED display with a gold accent. */
    [POS_AMP_SKIN_RUBY] = { "ruby", "RUBY",
        { 0xff6f80, 0xd25a6e, 0x320b13, 0x15070a, 0x090304, 0x0e0507, 0x1e080d, 0xffc857, 0xf2aab4, 0x0b0607,
          0xb5243c, 0xe2354f, 0xff8a5a, 0xffc857, 0xfff0c0, 0xffb4c0 } },
};

lv_color_t pos_amp_ink(enum pos_amp_skin skin, enum pos_amp_ink ink)
{
    enum pos_mode m = pos_theme_current_mode();
    uint32_t rgb;

    if (ink < 0 || ink >= POS_AMP_INK_COUNT) {
        ink = POS_AMP_TEXT;
    }
    if (skin < 0 || skin >= POS_AMP_SKIN_COUNT) {
        skin = POS_AMP_SKIN_CLASSIC;
    }
    rgb = ink < POS_AMP_LCD ? amp_chassis[ink] : amp_skins[skin].ink[ink - POS_AMP_LCD];
    if (m == POS_MODE_NIGHT) {
        rgb = pos_mix(pos_mix(rgb, 0x000000, 0.50), 0xffb060, rgb ? 0.15 : 0.0);
    } else if (m == POS_MODE_OUTDOOR) {
        /* What is drawn in is lifted; the grounds stay as dark as they are. */
        unsigned luma = (((rgb >> 16) & 255u) * 3u + ((rgb >> 8) & 255u) * 6u + (rgb & 255u)) / 10u;

        if (luma > 72u) {
            rgb = pos_mix(rgb, 0xffffff, 0.15);
        }
    }
    return lv_color_hex(rgb);
}

const char *pos_amp_skin_id(enum pos_amp_skin skin)
{
    return amp_skins[skin >= 0 && skin < POS_AMP_SKIN_COUNT ? skin : 0].id;
}

const char *pos_amp_skin_name(enum pos_amp_skin skin)
{
    return amp_skins[skin >= 0 && skin < POS_AMP_SKIN_COUNT ? skin : 0].name;
}

static void paint(lv_obj_t *obj, enum pos_paint what, lv_color_t c, lv_style_selector_t selector)
{
    if (!obj) {
        return;
    }
    switch (what) {
    case POS_PAINT_BG:
        lv_obj_set_style_bg_color(obj, c, selector);
        break;
    case POS_PAINT_TEXT:
        lv_obj_set_style_text_color(obj, c, selector);
        break;
    case POS_PAINT_BORDER:
        lv_obj_set_style_border_color(obj, c, selector);
        break;
    case POS_PAINT_ARC:
        lv_obj_set_style_arc_color(obj, c, selector);
        break;
    }
}

lv_color_t pos_theme_color_dim(enum pos_color_token token)
{
    return lv_color_mix(pos_theme_color(token), pos_theme_color(POS_COLOR_SURFACE), LV_OPA_50);
}

void pos_obj_paint(lv_obj_t *obj, enum pos_paint what, enum pos_color_token token, int dim,
                   lv_style_selector_t selector)
{
    paint(obj, what, dim ? pos_theme_color_dim(token) : pos_theme_color(token), selector);
}

void pos_cards_obj_paint(lv_obj_t *obj, enum pos_paint what, enum pos_cards_ink ink, lv_style_selector_t selector)
{
    paint(obj, what, pos_cards_color(ink), selector);
}

static lv_style_t styles[POS_STYLE_COUNT];
static int initialised;
static uint32_t theme_event;

#define MAX_WATCHED 32
static lv_obj_t *watched[MAX_WATCHED];

lv_color_t pos_theme_color(enum pos_color_token token)
{
    return lv_color_hex(pos_theme_rgb(token));
}

static lv_color_t tok(enum pos_color_token token)
{
    return pos_theme_color(token);
}

static void reset(lv_style_t *s)
{
    lv_style_reset(s);
}

/* ---- the DOORS environment (DS §31) ------------------------------------ *
 *
 * The colours of the approved visual package (docs/design/brand/
 * doors-visual-pack-v1, b_ui_layout.json and the ui-layer SVGs): warm white
 * text on dark glass over the photographs. They are the art's, not a
 * theme's, so they do not follow the theme; they do follow the display
 * mode, by the same rules the theme engine uses for its own tokens.
 */
#define ENV_TEXT 0xeeeae2
#define ENV_TEXT_2 0xc3c0b9
#define ENV_PANEL 0x161c20
#define ENV_PANEL_LIT 0x2c3439
#define ENV_STROKE 0xa0a8a4
#define ENV_DIVIDER 0x929892
#define ENV_TRACK 0x777b7e

static const uint32_t env_hues[POS_HUE_COUNT] = {
    0xb5cfa5, 0xa6c4da, 0x9fbdd5, 0xdcb387, 0xb9afd4, 0xdfad85, 0xd5d7d5, 0xd7b78a, 0xe5e2d4,
};

/* A package colour as the current mode shows it: Night dims and warms it
 * exactly as it does the theme's text (pos_theme.c, apply_night); Outdoor
 * lifts it toward white like the theme's accents. */
static bool neon_environment(void)
{
    return strcmp(pos_theme_current_def()->id, "neon") == 0;
}

static lv_color_t env(uint32_t rgb)
{
    enum pos_mode m = pos_theme_current_mode();

    /* Owner-approved system-wide Neon. Keep the package palette exact for
     * every existing theme; resolved tokens already include the mode. */
    if (neon_environment()) {
        enum pos_color_token token = POS_COLOR_TEXT_PRIMARY;
        switch (rgb) {
        case ENV_TEXT_2: token = POS_COLOR_TEXT_SECONDARY; break;
        case ENV_PANEL: token = POS_COLOR_SURFACE; break;
        case ENV_PANEL_LIT: token = POS_COLOR_SURFACE_RAISED; break;
        case ENV_STROKE: token = POS_COLOR_ACCENT_PRIMARY; break;
        case ENV_DIVIDER: token = POS_COLOR_LINE; break;
        case ENV_TRACK: token = POS_COLOR_DISABLED_FG; break;
        }
        return tok(token);
    }
    if (m == POS_MODE_NIGHT) {
        rgb = pos_mix(pos_mix(rgb, 0x000000, 0.50), 0xffb060, 0.15);
    } else if (m == POS_MODE_OUTDOOR) {
        rgb = pos_mix(rgb, 0xffffff, 0.15);
    }
    return lv_color_hex(rgb);
}

lv_color_t pos_env_hue(enum pos_env_hue hue)
{
    if (neon_environment()) {
        return tok(POS_COLOR_ACCENT_PRIMARY);
    }
    return env(env_hues[(hue >= 0 && hue < POS_HUE_COUNT) ? hue : POS_HUE_APPS]);
}

/* ---- identity accents (DS §37) ------------------------------------------ *
 *
 * The hues and their mode adjustment are pos_theme.c's, where the contrast
 * audit can reach them without LVGL; this is the lv_color_t and the styles.
 */
static lv_style_t identity_styles[POS_IDENTITY_COUNT];

lv_color_t pos_identity_hue(unsigned index)
{
    return lv_color_hex(pos_identity_rgb_mode(index, pos_theme_current_mode()));
}

lv_color_t pos_packet_hue(enum pos_packet_kind kind)
{
    return lv_color_hex(pos_packet_rgb_mode(kind, pos_theme_current_mode()));
}

lv_style_t *pos_style_identity(unsigned index)
{
    return &identity_styles[index % POS_IDENTITY_COUNT];
}

static void fill_identity_styles(void)
{
    int i;

    for (i = 0; i < POS_IDENTITY_COUNT; i++) {
        reset(&identity_styles[i]);
        lv_style_set_text_color(&identity_styles[i], pos_identity_hue((unsigned)i));
    }
}

/* ---- Neon (Arcade) role colours ----------------------------------------- *
 *
 * The owner's chosen Neon direction (Arcade, 2026-10-20): yellow clocks,
 * titles and selection, magenta headings (accent_secondary), cyan labels,
 * orange captions, and launcher tiles coloured by app family. Not tokens:
 * they live beside the roles that use them and only Neon fills them. Like
 * the accents, they lift toward white in Outdoor and dim in Night.
 */
#define NEON_SIGN 0xffe100    /* clocks, titles, selection */
#define NEON_LABEL 0x4de8ff   /* menu entries, row titles, launcher labels, glyphs */
#define NEON_CAPTION 0xff9e1f /* captions and secondary lines */
static const uint32_t neon_family[POS_HUE_COUNT] = {
    0xff9e1f, /* radio */
    0x39ff6a, /* mesh */
    0x00c8ff, /* network */
    0xffe100, /* tools */
    0xb066ff, /* ai */
    0xff3d6e, /* games */
    0x00ffc8, /* settings */
    0xffb000, /* files */
    0xff2bd6, /* apps */
};
static lv_style_t family_styles[POS_HUE_COUNT];

static uint32_t neon_mode_rgb(uint32_t rgb)
{
    enum pos_mode m = pos_theme_current_mode();

    return m == POS_MODE_OUTDOOR ? pos_mix(rgb, 0xffffff, .12)
         : m == POS_MODE_NIGHT   ? pos_mix(rgb, 0x000000, .12)
                                 : rgb;
}

static lv_color_t neon_role(uint32_t rgb)
{
    return lv_color_hex(neon_mode_rgb(rgb));
}

/* A door tile's rim by app family, added over POS_STYLE_TILE. Empty in
 * every theme but Neon; the held/focused frame is state-specific and so
 * still wins over it. */
lv_style_t *pos_style_tile_family(enum pos_env_hue hue)
{
    return &family_styles[(hue >= 0 && hue < POS_HUE_COUNT) ? hue : POS_HUE_APPS];
}

static void fill_family_styles(void)
{
    int i;

    for (i = 0; i < POS_HUE_COUNT; i++) {
        lv_style_t *s = &family_styles[i];
        uint32_t rgb = neon_mode_rgb(neon_family[i]);

        reset(s);
        if (!neon_environment()) {
            continue;
        }
        /* Inside the tile and after its picture, as the focus frame is. */
        lv_style_set_border_color(s, lv_color_hex(rgb));
        lv_style_set_border_width(s, 2);
        lv_style_set_border_opa(s, LV_OPA_COVER);
        lv_style_set_border_post(s, true);
    }
}

/* ---- scan colours ------------------------------------------------------- *
 *
 * Fixed, like the screen-off black: what a code reader needs, not a theme
 * colour, so no token and no display-mode adjustment applies to them.
 */
lv_color_t pos_scan_dark(void)
{
    return lv_color_hex(0x000000);
}

lv_color_t pos_scan_light(void)
{
    return lv_color_hex(0xffffff);
}

void pos_style_set_sample_fill(lv_obj_t *obj, uint8_t r, uint8_t g, uint8_t b)
{
    lv_obj_set_style_bg_color(obj, lv_color_make(r, g, b), 0);
}

/* ---- fixed sizes (DS §46.4) --------------------------------------------- */

/* The type role each style role draws in; -1 for a style with no font. The
 * same pairs fill_styles() and fill_env_styles() use. */
static int style_type(enum pos_style_role role)
{
    switch (role) {
    case POS_STYLE_SCREEN:
    case POS_STYLE_TEXT_PRIMARY:
    case POS_STYLE_TEXT_SECONDARY:
    case POS_STYLE_TEXT_MUTED:
    case POS_STYLE_FIELD:
    case POS_STYLE_FIELD_PLACEHOLDER:
        return POS_TYPE_BODY;
    case POS_STYLE_SECTION_HEADING:
    case POS_STYLE_CAPTION:
    case POS_STYLE_CHIP:
        return POS_TYPE_META;
    case POS_STYLE_VALUE:
        return POS_TYPE_VALUE;
    case POS_STYLE_TITLE:
        return POS_TYPE_TITLE;
    case POS_STYLE_ROW_TITLE:
        return POS_TYPE_LABEL;
    case POS_STYLE_BUTTON_LABEL:
        return POS_TYPE_BUTTON;
    case POS_STYLE_HERO_40:
        return POS_TYPE_DISPLAY_40;
    case POS_STYLE_HERO_48:
        return POS_TYPE_DISPLAY_48;
    case POS_STYLE_ENV_TEXT:
    case POS_STYLE_ENV_TEXT_SECONDARY:
    case POS_STYLE_LAUNCH_DATE:
    case POS_STYLE_LAUNCH_TEXT:
        return POS_TYPE_ENV_LABEL;
    case POS_STYLE_LAUNCH_CAPTION:
        return POS_TYPE_META;
    case POS_STYLE_ENV_TEXT_SMALL:
        return POS_TYPE_ENV_SMALL;
    case POS_STYLE_ENV_CAPTION:
        return POS_TYPE_ENV_CAPTION;
    case POS_STYLE_ENV_TITLE:
        return POS_TYPE_ENV_TITLE;
    default:
        return -1;
    }
}

static lv_style_t fixed_styles[POS_STYLE_COUNT];
static lv_style_t medium_styles[POS_STYLE_COUNT];

lv_style_t *pos_style_fixed_size(enum pos_style_role role)
{
    return &fixed_styles[(role >= 0 && role < POS_STYLE_COUNT) ? role : POS_STYLE_SCREEN];
}

lv_style_t *pos_style_least_medium(enum pos_style_role role)
{
    return &medium_styles[(role >= 0 && role < POS_STYLE_COUNT) ? role : POS_STYLE_SCREEN];
}

static void fill_medium_styles(void)
{
    enum pos_text_size size = pos_theme_current_text_size() == POS_TEXT_SIZE_LARGE ? POS_TEXT_SIZE_LARGE : POS_TEXT_SIZE_MEDIUM;
    int i;

    for (i = 0; i < POS_STYLE_COUNT; i++) {
        int t = style_type((enum pos_style_role)i);

        reset(&medium_styles[i]);
        if (t >= 0) {
            lv_style_set_text_font(&medium_styles[i],
                                   pos_type_font(pos_type_resolve((enum pos_type_role)t, size, pos_theme_current_mode())));
        }
    }
}

static void fill_fixed_styles(void)
{
    int i;

    for (i = 0; i < POS_STYLE_COUNT; i++) {
        int t = style_type((enum pos_style_role)i);

        reset(&fixed_styles[i]);
        if (t >= 0) {
            lv_style_set_text_font(&fixed_styles[i], pos_type_font(pos_type_resolve(
                                                         (enum pos_type_role)t, POS_TEXT_SIZE_SMALL,
                                                         pos_theme_current_mode())));
        }
    }
}

/* ---- holding a screen at Small (DS §46.4) ------------------------------ *
 *
 * For an app whose screens are laid out to fit exactly - a game board and
 * its controls on one screen - and which keeps the type Small draws at every
 * text size. The role an object draws in is recovered from the font it
 * resolves to now (every role at the current size has a font of its own
 * size, and the roles that share one share their Small size too), and a
 * font-only style holding that role's Small font is put in front of it.
 */
static lv_style_t held_styles[POS_TYPE_COUNT];

static void fill_held_styles(void)
{
    int r;

    for (r = 0; r < POS_TYPE_COUNT; r++) {
        reset(&held_styles[r]);
        lv_style_set_text_font(&held_styles[r], pos_type_font(pos_type_resolve(
                                                     (enum pos_type_role)r, POS_TEXT_SIZE_SMALL,
                                                     pos_theme_current_mode())));
    }
}

static void hold_part(lv_obj_t *obj, lv_part_t part)
{
    const lv_font_t *f = lv_obj_get_style_text_font(obj, part);
    int r;

    for (r = 0; r < POS_TYPE_COUNT; r++) {
        if (pos_type_font(pos_type_current((enum pos_type_role)r)) == f) {
            break;
        }
    }
    if (r == POS_TYPE_COUNT) {
        return; /* not a type role's font: a symbol font, a clock */
    }
    if (pos_type_font(pos_type_resolve((enum pos_type_role)r, POS_TEXT_SIZE_SMALL, pos_theme_current_mode())) ==
        f) {
        return; /* already Small's: at Small, nothing to do at all */
    }
    lv_obj_add_style(obj, &held_styles[r], part);
}

void pos_style_hold_small(lv_obj_t *root, lv_obj_t *except)
{
    uint32_t i;
    uint32_t n;

    if (!root || root == except) {
        return;
    }
    hold_part(root, LV_PART_MAIN);
    if (lv_obj_check_type(root, &lv_textarea_class)) {
        hold_part(root, LV_PART_TEXTAREA_PLACEHOLDER);
    }
    n = lv_obj_get_child_count(root);
    for (i = 0; i < n; i++) {
        pos_style_hold_small(lv_obj_get_child(root, (int32_t)i), except);
    }
}

/* ---- the text-size samples (DS §46) ------------------------------------- */

static lv_style_t size_samples[POS_TEXT_SIZE_COUNT];

lv_style_t *pos_style_text_size_sample(enum pos_text_size size)
{
    return &size_samples[(size >= 0 && size < POS_TEXT_SIZE_COUNT) ? size : POS_TEXT_SIZE_SMALL];
}

static void fill_size_samples(void)
{
    int i;

    for (i = 0; i < POS_TEXT_SIZE_COUNT; i++) {
        reset(&size_samples[i]);
        lv_style_set_text_font(&size_samples[i], pos_type_font(pos_type_resolve(
                                                     POS_TYPE_BUTTON, (enum pos_text_size)i,
                                                     pos_theme_current_mode())));
    }
}

/* ---- Browser 2.0 (DS §70) ------------------------------------------------ */

static lv_style_t web_text_styles[POS_WEB_TEXT_COUNT][POS_WEB_SIZE_COUNT];

/* Each kind's face and pixel size at the four page sizes. Every one is a
 * font the binary already carries (tests/browser_style_test.c holds that). */
static const struct {
    const lv_font_t *font;
    int px;
} web_fonts[POS_WEB_TEXT_COUNT][POS_WEB_SIZE_COUNT] = {
    [POS_WEB_BODY] = { { &pos_font_sans_16, 16 }, { &pos_font_sans_20, 20 }, { &pos_font_sans_24, 24 },
                       { &pos_font_sans_28, 28 } },
    [POS_WEB_STRONG] = { { &pos_font_sans_16, 16 }, { &pos_font_sans_20_semibold, 20 },
                         { &pos_font_sans_24_semibold, 24 }, { &pos_font_sans_28_semibold, 28 } },
    [POS_WEB_H1] = { { &pos_font_sans_28_semibold, 28 }, { &pos_font_sans_32_semibold, 32 },
                     { &pos_font_sans_40_semibold, 40 }, { &pos_font_sans_48_semibold, 48 } },
    [POS_WEB_H2] = { { &pos_font_sans_24_semibold, 24 }, { &pos_font_sans_28_semibold, 28 },
                     { &pos_font_sans_32_semibold, 32 }, { &pos_font_sans_40_semibold, 40 } },
    [POS_WEB_H3] = { { &pos_font_sans_20_semibold, 20 }, { &pos_font_sans_24_semibold, 24 },
                     { &pos_font_sans_28_semibold, 28 }, { &pos_font_sans_32_semibold, 32 } },
    [POS_WEB_MONO] = { { &pos_font_mono_14, 14 }, { &pos_font_mono_17, 17 }, { &pos_font_mono_20, 20 },
                       { &pos_font_mono_24, 24 } },
    [POS_WEB_SMALL] = { { &pos_font_mono_14, 14 }, { &pos_font_sans_16, 16 }, { &pos_font_sans_19, 19 },
                        { &pos_font_sans_22, 22 } },
};

static int web_size(int size)
{
    if (size < 0) {
        size = 0;
    }
    if (size >= POS_WEB_SIZE_COUNT) {
        size = POS_WEB_SIZE_COUNT - 1;
    }
    /* Outdoor (DS §6): no body text under 20 px. */
    if (size == 0 && pos_theme_current_mode() == POS_MODE_OUTDOOR) {
        size = 1;
    }
    return size;
}

lv_style_t *pos_style_web_text(enum pos_web_text kind, int size)
{
    if (kind < 0 || kind >= POS_WEB_TEXT_COUNT) {
        kind = POS_WEB_BODY;
    }
    if (size < 0) {
        size = 0;
    }
    if (size >= POS_WEB_SIZE_COUNT) {
        size = POS_WEB_SIZE_COUNT - 1;
    }
    return &web_text_styles[kind][size];
}

int pos_web_text_px(enum pos_web_text kind, int size)
{
    if (kind < 0 || kind >= POS_WEB_TEXT_COUNT) {
        kind = POS_WEB_BODY;
    }
    return web_fonts[kind][web_size(size)].px;
}

static void web_glyph(enum pos_style_role role, enum pos_color_token token)
{
    lv_style_t *s = &styles[role];

    reset(s);
    lv_style_set_image_recolor(s, tok(token));
    lv_style_set_image_recolor_opa(s, LV_OPA_COVER);
}

static void web_fill(enum pos_style_role role, enum pos_color_token token, int32_t radius)
{
    lv_style_t *s = &styles[role];

    reset(s);
    lv_style_set_bg_color(s, tok(token));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, radius);
}

static void web_frame(enum pos_style_role role, enum pos_color_token token, int32_t width)
{
    lv_style_t *s = &styles[role];

    reset(s);
    lv_style_set_border_color(s, tok(token));
    lv_style_set_border_width(s, width);
    lv_style_set_border_opa(s, LV_OPA_COVER);
    lv_style_set_border_post(s, true);
}

static void fill_web_styles(void)
{
    int hair = pos_theme_current()->hairline_px;
    lv_style_t *s;
    int k;
    int z;

    for (k = 0; k < POS_WEB_TEXT_COUNT; k++) {
        for (z = 0; z < POS_WEB_SIZE_COUNT; z++) {
            int px = web_fonts[k][web_size(z)].px;

            s = &web_text_styles[k][z];
            reset(s);
            lv_style_set_text_font(s, web_fonts[k][web_size(z)].font);
            /* Reading text gets air between its lines; a heading sits tight. */
            lv_style_set_text_line_space(s, k == POS_WEB_BODY || k == POS_WEB_STRONG ? px * 3 / 10
                                            : k == POS_WEB_MONO || k == POS_WEB_SMALL ? px / 5 : px / 10);
        }
    }

    web_fill(POS_STYLE_WEB_GROUND, POS_COLOR_BG, 0);

    s = &styles[POS_STYLE_WEB_PILL];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, hair);
    lv_style_set_radius(s, LV_RADIUS_CIRCLE);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, role_font(POS_TYPE_LABEL));
    s = &styles[POS_STYLE_WEB_PILL_FOCUSED];
    reset(s);
    lv_style_set_border_color(s, tok(POS_COLOR_FOCUS));
    lv_style_set_border_width(s, POS_FOCUS_OUTLINE);

    s = &styles[POS_STYLE_WEB_KEY];
    reset(s);
    lv_style_set_bg_opa(s, LV_OPA_TRANSP);
    lv_style_set_radius(s, LV_RADIUS_CIRCLE);
    lv_style_set_border_width(s, 0);
    lv_style_set_pad_all(s, 0);
    web_fill(POS_STYLE_WEB_KEY_PRESSED, POS_COLOR_SURFACE_RAISED, LV_RADIUS_CIRCLE);
    web_fill(POS_STYLE_WEB_KEY_ON, POS_COLOR_SURFACE, LV_RADIUS_CIRCLE);

    web_glyph(POS_STYLE_WEB_GLYPH, POS_COLOR_TEXT_PRIMARY);
    web_glyph(POS_STYLE_WEB_GLYPH_DIM, POS_COLOR_TEXT_SECONDARY);
    web_glyph(POS_STYLE_WEB_GLYPH_ACCENT, POS_COLOR_ACCENT_PRIMARY);
    web_glyph(POS_STYLE_WEB_GLYPH_OK, POS_COLOR_STATUS_OK);
    web_glyph(POS_STYLE_WEB_GLYPH_WARN, POS_COLOR_STATUS_WARN);
    web_glyph(POS_STYLE_WEB_GLYPH_ERROR, POS_COLOR_STATUS_ERROR);
    web_glyph(POS_STYLE_WEB_GLYPH_ON_ACCENT, POS_COLOR_TEXT_ON_ACCENT);

    web_fill(POS_STYLE_WEB_PROGRESS, POS_COLOR_ACCENT_PRIMARY, 2);
    web_fill(POS_STYLE_WEB_PROGRESS_TRACK, POS_COLOR_SURFACE_RAISED, 2);

    s = &styles[POS_STYLE_WEB_CARD];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, hair);
    lv_style_set_radius(s, POS_TILE_RADIUS);
    web_fill(POS_STYLE_WEB_CARD_PRESSED, POS_COLOR_SURFACE_RAISED, POS_TILE_RADIUS);
    web_frame(POS_STYLE_WEB_CARD_ACTIVE, POS_COLOR_ACCENT_PRIMARY, 2);
    web_frame(POS_STYLE_WEB_CARD_PRIVATE, POS_COLOR_ACCENT_SECONDARY, 2);

    s = &styles[POS_STYLE_WEB_SHEET];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, hair);
    lv_style_set_radius(s, 20);
    s = &styles[POS_STYLE_WEB_SCRIM];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_BG));
    lv_style_set_bg_opa(s, 153);

    s = &styles[POS_STYLE_WEB_BADGE];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, &pos_font_mono_16_medium);

    s = &styles[POS_STYLE_WEB_MARK];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_ACCENT_PRIMARY));
    lv_style_set_bg_opa(s, 56);
    lv_style_set_radius(s, 4);
    lv_style_set_outline_color(s, tok(POS_COLOR_ACCENT_PRIMARY));
    lv_style_set_outline_width(s, 2);
    lv_style_set_outline_pad(s, 4);

    s = &styles[POS_STYLE_WEB_QUOTE];
    reset(s);
    lv_style_set_border_color(s, tok(POS_COLOR_ACCENT_SECONDARY));
    lv_style_set_border_width(s, 3);
    lv_style_set_border_side(s, LV_BORDER_SIDE_LEFT);
    lv_style_set_pad_left(s, 16);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_SECONDARY));

    s = &styles[POS_STYLE_WEB_PRE];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, 8);
    lv_style_set_pad_all(s, 12);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));

    s = &styles[POS_STYLE_WEB_TABLE];
    reset(s);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, hair);
    lv_style_set_radius(s, 8);
    lv_style_set_clip_corner(s, true);
    web_fill(POS_STYLE_WEB_TABLE_HEAD, POS_COLOR_SURFACE, 0);
    s = &styles[POS_STYLE_WEB_TABLE_ROW];
    reset(s);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, hair);
    lv_style_set_border_side(s, LV_BORDER_SIDE_TOP);

    s = &styles[POS_STYLE_WEB_MONOGRAM];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, &pos_font_sans_28_semibold);
}

static void env_text(lv_style_t *s, uint32_t rgb, const lv_font_t *font)
{
    reset(s);
    lv_style_set_text_color(s, env(rgb));
    lv_style_set_text_font(s, font);
}

static void fill_env_styles(void)
{
    enum pos_mode m = pos_theme_current_mode();
    /* Glass: the package's 56 % fill and 42 % hairline; Outdoor makes both
     * denser so text on them survives sunlight. */
    lv_opa_t panel_opa = neon_environment() ? LV_OPA_COVER : m == POS_MODE_OUTDOOR ? 204 : 143;
    lv_opa_t stroke_opa = neon_environment() ? LV_OPA_COVER : m == POS_MODE_OUTDOOR ? 178 : 107;
    lv_style_t *s;

    /* The scrims are baked into the backgrounds for Normal (tools/design/
     * gen_doors_ui.py); the other modes darken the photograph further at
     * draw time rather than shipping three copies of it. */
    s = &styles[POS_STYLE_ENV_BG];
    reset(s);
    lv_style_set_image_recolor(s, lv_color_hex(0x000000));
    lv_style_set_image_recolor_opa(s, neon_environment() ? 210 : m == POS_MODE_NIGHT ? 150 : m == POS_MODE_OUTDOOR ? 90 : LV_OPA_TRANSP);

    /* The status capsule on the photograph (DS §36.1): the launcher's glass,
     * colour only - its geometry is the app capsule's, which it overrides. */
    s = &styles[POS_STYLE_ENV_CLUSTER];
    reset(s);
    lv_style_set_bg_color(s, env(ENV_PANEL));
    lv_style_set_bg_opa(s, panel_opa);
    lv_style_set_border_color(s, env(ENV_STROKE));
    lv_style_set_border_opa(s, stroke_opa);
    lv_style_set_border_width(s, 1);

    env_text(&styles[POS_STYLE_ENV_TEXT], m == POS_MODE_OUTDOOR ? 0xffffff : ENV_TEXT,
             role_font(POS_TYPE_ENV_LABEL));
    env_text(&styles[POS_STYLE_ENV_TEXT_SMALL], m == POS_MODE_OUTDOOR ? 0xffffff : ENV_TEXT,
             role_font(POS_TYPE_ENV_SMALL));
    env_text(&styles[POS_STYLE_ENV_TEXT_SECONDARY], ENV_TEXT_2, role_font(POS_TYPE_ENV_LABEL));
    env_text(&styles[POS_STYLE_ENV_CAPTION], ENV_TEXT, role_font(POS_TYPE_ENV_CAPTION));
    lv_style_set_text_letter_space(&styles[POS_STYLE_ENV_CAPTION], 2);
    /* The clock digits are display type, the same at every text size. */
    env_text(&styles[POS_STYLE_ENV_CLOCK], m == POS_MODE_OUTDOOR ? 0xffffff : ENV_TEXT, &pos_font_clock_64);
    env_text(&styles[POS_STYLE_ENV_CLOCK_LARGE], m == POS_MODE_OUTDOOR ? 0xffffff : ENV_TEXT,
             &pos_font_clock_96);
    env_text(&styles[POS_STYLE_ENV_TITLE], m == POS_MODE_OUTDOOR ? 0xffffff : ENV_TEXT,
             role_font(POS_TYPE_ENV_TITLE));

    s = &styles[POS_STYLE_ENV_PANEL];
    reset(s);
    lv_style_set_bg_color(s, env(ENV_PANEL));
    lv_style_set_bg_opa(s, panel_opa);
    lv_style_set_border_color(s, env(ENV_STROKE));
    lv_style_set_border_opa(s, stroke_opa);
    lv_style_set_border_width(s, 1);
    lv_style_set_radius(s, 4);
    lv_style_set_pad_all(s, 0);

    s = &styles[POS_STYLE_ENV_PANEL_PRESSED];
    reset(s);
    lv_style_set_bg_color(s, env(ENV_PANEL_LIT));
    lv_style_set_bg_opa(s, 220);

    s = &styles[POS_STYLE_ENV_DIVIDER];
    reset(s);
    lv_style_set_bg_color(s, env(ENV_DIVIDER));
    lv_style_set_bg_opa(s, 102);
    lv_style_set_border_width(s, 0);
    lv_style_set_radius(s, 0);

    s = &styles[POS_STYLE_ENV_GLYPH];
    reset(s);
    lv_style_set_image_recolor(s, env(m == POS_MODE_OUTDOOR ? 0xffffff : ENV_TEXT));
    lv_style_set_image_recolor_opa(s, LV_OPA_COVER);

    s = &styles[POS_STYLE_ENV_SLIDER];
    reset(s);
    lv_style_set_bg_color(s, env(ENV_TRACK));
    lv_style_set_bg_opa(s, 140);
    lv_style_set_radius(s, 2);

    s = &styles[POS_STYLE_ENV_SLIDER_FILL];
    reset(s);
    lv_style_set_bg_color(s, env(ENV_TEXT));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, 2);

    s = &styles[POS_STYLE_ENV_SLIDER_KNOB];
    reset(s);
    lv_style_set_bg_color(s, env(ENV_TEXT));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, LV_RADIUS_CIRCLE);
    lv_style_set_pad_all(s, 8);

    /* The portal icons carry their own colours (they are art, not masks),
     * so Night has to dim them the way it dims the photograph under them,
     * or they would be the brightest thing on a dark screen. */
    s = &styles[POS_STYLE_ENV_ICON];
    reset(s);
    lv_style_set_image_recolor(s, lv_color_hex(0x000000));
    lv_style_set_image_recolor_opa(s, m == POS_MODE_NIGHT ? 110 : LV_OPA_TRANSP);

    s = &styles[POS_STYLE_ENV_DOT];
    reset(s);
    lv_style_set_bg_color(s, env(ENV_TEXT));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, LV_RADIUS_CIRCLE);
    lv_style_set_border_width(s, 0);
}

/* ---- the Games Hub (DS §60) ---------------------------------------------- *
 *
 * The hub's own colours: the `doors` theme's ground and text (themes.json,
 * Normal) and the accents its posters are drawn in (tools/design/
 * gen_games_hub.py). They are the art's, so no theme changes them - not
 * Neon either, which is why this is not env(). The display mode does: Night
 * dims text as it dims the environment's, and the fills as it dims the art
 * (HUB_ART's recolour), so a chip is never brighter than its poster.
 */
#define HUB_GROUND 0x0b0b0a
#define HUB_SURFACE 0x161513
#define HUB_RAISED 0x211f1c
#define HUB_LINE 0x36332e
#define HUB_INK_TEXT 0xeeeae2
#define HUB_INK_SECONDARY 0xa8a399
#define HUB_CORAL 0xff8a6a
#define HUB_AMBER 0xe0a83a
#define HUB_PLAY_GOLD 0xf0b23a
#define HUB_MINT 0xa5f0d2
#define HUB_LOBBY 0x8c9aff
#define HUB_LOBBY_PALE 0xc5ccff
#define HUB_NIGHT_ART_OPA 110

static lv_color_t hub_text(uint32_t rgb)
{
    enum pos_mode m = pos_theme_current_mode();

    if (m == POS_MODE_NIGHT) {
        rgb = pos_mix(pos_mix(rgb, 0x000000, 0.50), 0xffb060, 0.15);
    } else if (m == POS_MODE_OUTDOOR && rgb == HUB_INK_TEXT) {
        rgb = 0xffffff;
    }
    return lv_color_hex(rgb);
}

static lv_color_t hub_fill(uint32_t rgb)
{
    if (pos_theme_current_mode() == POS_MODE_NIGHT) {
        rgb = pos_mix(rgb, 0x000000, HUB_NIGHT_ART_OPA / 255.0);
    }
    return lv_color_hex(rgb);
}

static void hub_fill_style(lv_style_t *s, uint32_t rgb)
{
    reset(s);
    lv_style_set_bg_color(s, hub_fill(rgb));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
}

static void fill_hub_styles(void)
{
    lv_style_t *s;

    hub_fill_style(&styles[POS_STYLE_HUB_BG], HUB_GROUND);
    lv_style_set_border_width(&styles[POS_STYLE_HUB_BG], 0);
    lv_style_set_radius(&styles[POS_STYLE_HUB_BG], 0);

    s = &styles[POS_STYLE_HUB_ART];
    reset(s);
    lv_style_set_image_recolor(s, lv_color_hex(0x000000));
    lv_style_set_image_recolor_opa(s, pos_theme_current_mode() == POS_MODE_NIGHT ? HUB_NIGHT_ART_OPA
                                                                                 : LV_OPA_TRANSP);

    s = &styles[POS_STYLE_HUB_TEXT];
    reset(s);
    lv_style_set_text_color(s, hub_text(HUB_INK_TEXT));

    s = &styles[POS_STYLE_HUB_TITLE];
    reset(s);
    lv_style_set_text_color(s, hub_text(HUB_INK_TEXT));
    lv_style_set_text_font(s, &pos_font_sans_48_semibold);

    s = &styles[POS_STYLE_HUB_TITLE_COMPACT];
    reset(s);
    lv_style_set_text_color(s, hub_text(HUB_INK_TEXT));
    lv_style_set_text_font(s, &pos_font_sans_28_semibold);

    s = &styles[POS_STYLE_HUB_META];
    reset(s);
    lv_style_set_text_color(s, hub_text(HUB_INK_SECONDARY));
    lv_style_set_text_font(s, &pos_font_mono_14);
    lv_style_set_text_letter_space(s, 1);

    hub_fill_style(&styles[POS_STYLE_HUB_BACK], HUB_SURFACE);
    s = &styles[POS_STYLE_HUB_BACK];
    lv_style_set_border_color(s, hub_fill(HUB_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_radius(s, 6);
    hub_fill_style(&styles[POS_STYLE_HUB_BACK_PRESSED], HUB_RAISED);

    s = &styles[POS_STYLE_HUB_FOCUS];
    reset(s);
    lv_style_set_outline_color(s, hub_text(HUB_INK_TEXT));
    lv_style_set_outline_width(s, 3);
    lv_style_set_outline_pad(s, 2);
    lv_style_set_outline_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, 16);

    hub_fill_style(&styles[POS_STYLE_HUB_CHIP], HUB_CORAL);
    s = &styles[POS_STYLE_HUB_CHIP];
    lv_style_set_radius(s, 13);
    lv_style_set_text_color(s, hub_fill(HUB_GROUND));
    lv_style_set_text_font(s, &pos_font_mono_14);
    lv_style_set_text_letter_space(s, 1);
    hub_fill_style(&styles[POS_STYLE_HUB_CHIP_AMBER], HUB_AMBER);
    hub_fill_style(&styles[POS_STYLE_HUB_CHIP_LOBBY], HUB_LOBBY);

    hub_fill_style(&styles[POS_STYLE_HUB_PLAY], HUB_MINT);
    s = &styles[POS_STYLE_HUB_PLAY];
    lv_style_set_radius(s, 10);
    lv_style_set_text_color(s, hub_fill(HUB_GROUND));
    lv_style_set_text_font(s, &pos_font_mono_22_medium);
    lv_style_set_text_letter_space(s, 3);
    hub_fill_style(&styles[POS_STYLE_HUB_PLAY_AMBER], HUB_PLAY_GOLD);

    hub_fill_style(&styles[POS_STYLE_HUB_BADGE], HUB_GROUND);
    s = &styles[POS_STYLE_HUB_BADGE];
    lv_style_set_bg_opa(s, 217);
    lv_style_set_radius(s, 4);
    lv_style_set_text_color(s, hub_text(HUB_INK_TEXT));
    lv_style_set_text_font(s, &pos_font_mono_14);

    s = &styles[POS_STYLE_HUB_LOBBY_TEXT];
    reset(s);
    lv_style_set_text_color(s, hub_fill(HUB_LOBBY_PALE));
    lv_style_set_text_font(s, &pos_font_sans_16);

    s = &styles[POS_STYLE_HUB_GHOST];
    reset(s);
    lv_style_set_line_color(s, hub_fill(HUB_LOBBY));
    lv_style_set_line_width(s, 2);
    lv_style_set_line_dash_width(s, 6);
    lv_style_set_line_dash_gap(s, 5);
    lv_style_set_text_color(s, hub_fill(HUB_LOBBY));
    lv_style_set_text_font(s, &pos_font_mono_16_medium);
    lv_style_set_text_letter_space(s, 1);

    s = &styles[POS_STYLE_HUB_GHOST_GLYPH];
    reset(s);
    lv_style_set_image_recolor(s, hub_fill(HUB_LOBBY));
    lv_style_set_image_recolor_opa(s, LV_OPA_COVER);
}

/* ---- Launcher 2.0 (DS §69) ---------------------------------------------- *
 *
 * The door wall's own surfaces, from the theme's tokens: they change with
 * the theme and the display mode like any app's. The ink over a tile's
 * picture is fixed, as the hub's is over its posters, and follows the mode
 * by the hub's rule.
 */
#define TILE_INK 0xf6f3ec
#define TILE_INK_SECONDARY 0xcfcbc1
#define TILE_PRESSED_OPA 34 /* the picture lifts toward white while held */

lv_color_t pos_launch_ground(void)
{
    return tok(POS_COLOR_BG);
}

static void launch_text(lv_style_t *s, lv_color_t colour, const lv_font_t *font)
{
    reset(s);
    lv_style_set_text_color(s, colour);
    lv_style_set_text_font(s, font);
}

static void fill_launch_styles(void)
{
    bool neon = neon_environment();
    bool night = pos_theme_current_mode() == POS_MODE_NIGHT;
    lv_color_t sign = neon ? neon_role(NEON_SIGN) : tok(POS_COLOR_TEXT_PRIMARY);
    lv_color_t label = neon ? neon_role(NEON_LABEL) : tok(POS_COLOR_TEXT_PRIMARY);
    lv_style_t *s;

    s = &styles[POS_STYLE_LAUNCH_BG];
    reset(s);
    lv_style_set_bg_color(s, pos_launch_ground());
    lv_style_set_bg_opa(s, LV_OPA_COVER);

    launch_text(&styles[POS_STYLE_LAUNCH_CLOCK], sign, &pos_font_clock_64);
    launch_text(&styles[POS_STYLE_LAUNCH_CLOCK_COMPACT], sign, &pos_font_sans_40_semibold);
    launch_text(&styles[POS_STYLE_LAUNCH_DATE], neon ? neon_role(NEON_CAPTION) : tok(POS_COLOR_TEXT_SECONDARY),
                role_font(POS_TYPE_ENV_LABEL));
    launch_text(&styles[POS_STYLE_LAUNCH_CAPTION], neon ? tok(POS_COLOR_ACCENT_SECONDARY) : tok(POS_COLOR_TEXT_SECONDARY),
                role_font(POS_TYPE_META));
    lv_style_set_text_letter_space(&styles[POS_STYLE_LAUNCH_CAPTION], 2);
    launch_text(&styles[POS_STYLE_LAUNCH_TITLE], neon ? tok(POS_COLOR_ACCENT_SECONDARY) : tok(POS_COLOR_TEXT_PRIMARY),
                &pos_font_sans_48_semibold);
    launch_text(&styles[POS_STYLE_LAUNCH_TITLE_COMPACT],
                neon ? tok(POS_COLOR_ACCENT_SECONDARY) : tok(POS_COLOR_TEXT_PRIMARY), &pos_font_sans_28_semibold);
    launch_text(&styles[POS_STYLE_LAUNCH_TEXT], label, role_font(POS_TYPE_ENV_LABEL));

    s = &styles[POS_STYLE_LAUNCH_GLYPH];
    reset(s);
    lv_style_set_image_recolor(s, label);
    lv_style_set_image_recolor_opa(s, LV_OPA_COVER);

    s = &styles[POS_STYLE_LAUNCH_BUTTON];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_radius(s, POS_TILE_RADIUS);
    s = &styles[POS_STYLE_LAUNCH_BUTTON_PRESSED];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE_RAISED));
    lv_style_set_border_color(s, tok(POS_COLOR_FOCUS));

    s = &styles[POS_STYLE_LAUNCH_BACK];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_radius(s, 6);
    s = &styles[POS_STYLE_LAUNCH_BACK_PRESSED];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE_RAISED));
    lv_style_set_bg_opa(s, LV_OPA_COVER);

    s = &styles[POS_STYLE_TILE];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, POS_TILE_RADIUS);

    /* The frame: a border, drawn after the picture (border_post), so the
     * tile needs no object for it. Neon keeps its light ring (DS §58). */
    s = &styles[POS_STYLE_TILE_FRAME];
    reset(s);
    lv_style_set_border_color(s, neon ? tok(POS_COLOR_TEXT_PRIMARY) : tok(POS_COLOR_FOCUS));
    lv_style_set_border_width(s, 3);
    lv_style_set_border_opa(s, LV_OPA_COVER);
    lv_style_set_border_post(s, true);

    s = &styles[POS_STYLE_TILE_ART];
    reset(s);
    lv_style_set_image_recolor(s, lv_color_hex(0x000000));
    lv_style_set_image_recolor_opa(s, night ? HUB_NIGHT_ART_OPA : LV_OPA_TRANSP);
    s = &styles[POS_STYLE_TILE_ART_PRESSED];
    reset(s);
    if (!night) {
        lv_style_set_image_recolor(s, lv_color_hex(0xffffff));
        lv_style_set_image_recolor_opa(s, TILE_PRESSED_OPA);
    } else {
        lv_style_set_image_recolor_opa(s, HUB_NIGHT_ART_OPA / 2);
    }

    launch_text(&styles[POS_STYLE_TILE_NAME_20], hub_text(TILE_INK), &pos_font_sans_20_semibold);
    launch_text(&styles[POS_STYLE_TILE_NAME_24], hub_text(TILE_INK), &pos_font_sans_24_semibold);
    launch_text(&styles[POS_STYLE_TILE_NAME_28], hub_text(TILE_INK), &pos_font_sans_28_semibold);
    launch_text(&styles[POS_STYLE_TILE_COUNT], hub_text(TILE_INK_SECONDARY), &pos_font_mono_16_medium);

    s = &styles[POS_STYLE_TILE_SYMBOL];
    reset(s);
    lv_style_set_image_recolor(s, tok(POS_COLOR_TEXT_SECONDARY));
    lv_style_set_image_recolor_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_SECONDARY));
}

/* A static tube edge: a crisp core and a flat darker outer band. The
 * one-pixel LVGL shadow kernel is deliberately not a soft/animated glow;
 * spread is bounded to 3 px. Reading panels and text never use it. */
static void tube(lv_style_t *s, enum pos_color_token hue)
{
    uint32_t rgb = pos_theme_rgb(hue);
    lv_style_set_outline_color(s, lv_color_hex(pos_mix(rgb, pos_theme_rgb(POS_COLOR_TEXT_PRIMARY), .65)));
    lv_style_set_outline_width(s, 2);
    lv_style_set_outline_opa(s, LV_OPA_COVER);
    lv_style_set_outline_pad(s, -2);
    lv_style_set_shadow_width(s, 1);
    lv_style_set_shadow_spread(s, 3);
    lv_style_set_shadow_opa(s, LV_OPA_COVER);
    lv_style_set_shadow_color(s, lv_color_hex(pos_mix(rgb, pos_theme_rgb(POS_COLOR_BG), .62)));
}

static void fill_neon_styles(void)
{
    lv_style_t *s;
    const enum pos_style_role panels[] = { POS_STYLE_PANEL, POS_STYLE_STATUS_CLUSTER,
        POS_STYLE_ENV_PANEL, POS_STYLE_ENV_CLUSTER };
    for (size_t i = 0; i < sizeof(panels) / sizeof(panels[0]); i++) {
        s = &styles[panels[i]];
        lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
        lv_style_set_bg_opa(s, LV_OPA_COVER);
        lv_style_set_outline_width(s, 0);
        lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    }
    const enum pos_style_role cyan[] = { POS_STYLE_BUTTON_PRIMARY, POS_STYLE_CHIP_ACTIVE,
                                        POS_STYLE_KEY_ENGAGED, POS_STYLE_NAV_SELECTED };
    for (size_t i = 0; i < sizeof(cyan) / sizeof(cyan[0]); i++) {
        s = &styles[cyan[i]];
        lv_style_set_bg_color(s, tok(POS_COLOR_ACCENT_PRIMARY));
        lv_style_set_bg_opa(s, LV_OPA_COVER);
        lv_style_set_text_color(s, tok(POS_COLOR_TEXT_ON_ACCENT));
        tube(s, POS_COLOR_ACCENT_PRIMARY);
    }
    s = &styles[POS_STYLE_BUTTON_SECONDARY];
    lv_style_set_bg_color(s, tok(POS_COLOR_ACCENT_SECONDARY));
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_ON_ACCENT));
    tube(s, POS_COLOR_ACCENT_SECONDARY);
    lv_style_set_text_color(&styles[POS_STYLE_NAV_LABEL_SELECTED], tok(POS_COLOR_TEXT_ON_ACCENT));
    lv_style_set_text_color(&styles[POS_STYLE_BUTTON_GLYPH], tok(POS_COLOR_TEXT_ON_ACCENT));
    s = &styles[POS_STYLE_READING_CONTROL];
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    /* Arcade text: yellow clocks and titles, magenta folder, Favorites and
     * Controls headings, cyan menu entries, labels and glyphs, orange
     * captions and secondary lines. Values, body text and user content stay
     * reading text. These roles sit on dark surfaces or the scrimmed
     * photograph, never on a coloured fill, whose labels keep
     * text_on_accent. No halo or blur on any text style. */
    const enum pos_style_role signs[] = { POS_STYLE_ENV_CLOCK, POS_STYLE_ENV_CLOCK_LARGE, POS_STYLE_TITLE };
    for (size_t i = 0; i < sizeof(signs) / sizeof(signs[0]); i++) {
        lv_style_set_text_color(&styles[signs[i]], neon_role(NEON_SIGN));
    }
    lv_style_set_text_color(&styles[POS_STYLE_ENV_TITLE], tok(POS_COLOR_ACCENT_SECONDARY));
    const enum pos_style_role labels[] = { POS_STYLE_ROW_TITLE, POS_STYLE_ENV_TEXT, POS_STYLE_ENV_TEXT_SMALL };
    for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); i++) {
        lv_style_set_text_color(&styles[labels[i]], neon_role(NEON_LABEL));
    }
    lv_style_set_image_recolor(&styles[POS_STYLE_ENV_GLYPH], neon_role(NEON_LABEL));
    lv_style_set_text_color(&styles[POS_STYLE_CAPTION], neon_role(NEON_CAPTION));
    lv_style_set_text_color(&styles[POS_STYLE_ENV_TEXT_SECONDARY], neon_role(NEON_CAPTION));
    s = &styles[POS_STYLE_SECTION_HEADING];
    lv_style_set_bg_color(s, tok(POS_COLOR_ACCENT_SECONDARY));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_ON_ACCENT));
    lv_style_set_radius(s, 2);
    lv_style_set_outline_width(s, 2);
    lv_style_set_outline_pad(s, -2);
    lv_style_set_outline_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    /* Flat coloured band, not a blurred text shadow. */
    lv_style_set_shadow_width(s, 1);
    lv_style_set_shadow_spread(s, 2);
    lv_style_set_shadow_color(s, lv_color_hex(pos_mix(pos_theme_rgb(POS_COLOR_ACCENT_SECONDARY),
                                                   pos_theme_rgb(POS_COLOR_BG), .60)));
    lv_style_set_shadow_opa(s, LV_OPA_COVER);
    s = &styles[POS_STYLE_ENV_CAPTION];
    lv_style_set_text_color(s, tok(POS_COLOR_ACCENT_SECONDARY));
    lv_style_set_text_font(s, role_font(POS_TYPE_ENV_CAPTION));
    lv_style_set_bg_opa(s, LV_OPA_TRANSP);

    /* Selection is yellow; actual keyboard focus stays a distinct light ring
     * with a dark gap, independent of the decorative tube edges. */
    s = &styles[POS_STYLE_SELECTED];
    lv_style_set_outline_width(s, 3);
    lv_style_set_outline_pad(s, 2);
    lv_style_set_outline_color(s, neon_role(NEON_SIGN));
    const enum pos_style_role focused[] = { POS_STYLE_FIELD_FOCUSED,
        POS_STYLE_SLAB_PRESSED, POS_STYLE_BUTTON_PRIMARY_PRESSED };
    for (size_t i = 0; i < sizeof(focused) / sizeof(focused[0]); i++) {
        s = &styles[focused[i]];
        lv_style_set_outline_width(s, 4);
        lv_style_set_outline_color(s, tok(POS_COLOR_TEXT_PRIMARY));
        lv_style_set_outline_opa(s, LV_OPA_COVER);
        lv_style_set_outline_pad(s, 2);
    }
    /* Keep the underlying action/reading fill during touch press. Replacing
     * it with a dark slab would leave explicit dark glyphs/selected tab
     * labels unreadable. The light ring still communicates the press. */
    lv_style_remove_prop(&styles[POS_STYLE_SLAB_PRESSED], LV_STYLE_BG_COLOR);
    lv_style_set_outline_width(&styles[POS_STYLE_FIELD_DISABLED], 0);
}

/* Fill every style from the current tokens. Called at init and on change. */
static void fill_styles(void)
{
    const struct pos_theme_tokens *t = pos_theme_current();
    /* Body text: Outdoor's 20 px floor (§6) is part of the role (pos_theme.c). */
    const lv_font_t *body = role_font(POS_TYPE_BODY);
    const lv_font_t *meta = role_font(POS_TYPE_META);
    lv_style_t *s;

    s = &styles[POS_STYLE_SCREEN];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_BG));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, body);
    lv_style_set_pad_all(s, 0);

    /* The status capsule (DS §36.1): what the §7 status bar was - bg fill,
     * a hairline in line, caption text - shrunk to its content, so the
     * hairline runs round it instead of under the whole screen. Its
     * padding is the shell's (chrome.h), not a style's. */
    s = &styles[POS_STYLE_STATUS_CLUSTER];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_BG));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_opa(s, LV_OPA_COVER);
    lv_style_set_border_width(s, t->hairline_px);
    lv_style_set_radius(s, POS_RADIUS);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_SECONDARY));

    s = &styles[POS_STYLE_PANEL];
    reset(s);
    lv_style_set_bg_opa(s, LV_OPA_TRANSP);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, t->hairline_px);
    lv_style_set_border_side(s, LV_BORDER_SIDE_FULL);
    lv_style_set_radius(s, POS_RADIUS);
    lv_style_set_pad_all(s, POS_PAD);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));

    s = &styles[POS_STYLE_SLAB];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_width(s, 0);
    lv_style_set_radius(s, POS_RADIUS);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));

    s = &styles[POS_STYLE_SLAB_PRESSED];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE_RAISED));
    lv_style_set_outline_width(s, POS_FOCUS_OUTLINE);
    lv_style_set_outline_color(s, tok(POS_COLOR_FOCUS));
    lv_style_set_outline_pad(s, 0);

    s = &styles[POS_STYLE_TEXT_PRIMARY];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, body);

    s = &styles[POS_STYLE_TEXT_SECONDARY];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_SECONDARY));
    lv_style_set_text_font(s, body);

    s = &styles[POS_STYLE_TEXT_MUTED];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_MUTED));
    lv_style_set_text_font(s, body);

    s = &styles[POS_STYLE_CAPTION];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_SECONDARY));
    lv_style_set_text_font(s, meta);
    lv_style_set_text_letter_space(s, 1);

    s = &styles[POS_STYLE_VALUE];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, role_font(POS_TYPE_VALUE));

    s = &styles[POS_STYLE_TITLE];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, role_font(POS_TYPE_TITLE));

    s = &styles[POS_STYLE_ROW_TITLE];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, role_font(POS_TYPE_LABEL));

    s = &styles[POS_STYLE_BUTTON_LABEL];
    reset(s);
    lv_style_set_text_font(s, role_font(POS_TYPE_BUTTON));
    lv_style_set_text_letter_space(s, 2);

    s = &styles[POS_STYLE_BUTTON_PRIMARY];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_ACCENT_PRIMARY));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_ON_ACCENT));
    lv_style_set_border_width(s, 0);
    lv_style_set_radius(s, POS_RADIUS);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_height(s, 64);

    s = &styles[POS_STYLE_BUTTON_PRIMARY_PRESSED];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(pos_mix(t->color[POS_COLOR_ACCENT_PRIMARY],
                                                  t->color[POS_COLOR_TEXT_ON_ACCENT], 0.15)));
    lv_style_set_outline_width(s, POS_FOCUS_OUTLINE);
    lv_style_set_outline_color(s, tok(POS_COLOR_FOCUS));
    lv_style_set_outline_pad(s, 0);

    s = &styles[POS_STYLE_BUTTON_SECONDARY];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, t->hairline_px);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_radius(s, POS_RADIUS);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_height(s, 64);

    /* Neon secondary controls use magenta consistently, retaining the
     * shared geometry and the normal disabled/pressed/focus precedence. */
    if (neon_environment()) {
        lv_style_set_border_color(s, tok(POS_COLOR_ACCENT_SECONDARY));
        lv_style_set_text_color(s, tok(POS_COLOR_ACCENT_SECONDARY));
    }

    s = &styles[POS_STYLE_BUTTON_DISABLED];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_DISABLED_BG));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, tok(POS_COLOR_DISABLED_FG));
    lv_style_set_border_width(s, 0);
    lv_style_set_outline_width(s, 0);
    lv_style_set_radius(s, POS_RADIUS);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_height(s, 64);

    s = &styles[POS_STYLE_HERO_40];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, role_font(POS_TYPE_DISPLAY_40));
    lv_style_set_text_letter_space(s, 0); /* -1 % of 40 px rounds to 0 */

    s = &styles[POS_STYLE_HERO_48];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, role_font(POS_TYPE_DISPLAY_48));
    lv_style_set_text_letter_space(s, -1); /* -2 % of 48 px */

    s = &styles[POS_STYLE_CHIP];
    reset(s);
    lv_style_set_height(s, POS_CHIP_HEIGHT);
    lv_style_set_pad_hor(s, 12);
    {
        /* A label draws from the top of its content box, so the caption is
         * centred by the padding its own line leaves (DS §7). A chip drawn
         * in another font sets its own (the shell's radio chip, chrome.h). */
        int32_t spare = POS_CHIP_HEIGHT - lv_font_get_line_height(meta);

        lv_style_set_pad_top(s, spare > 0 ? spare / 2 : 0);
        lv_style_set_pad_bottom(s, spare > 0 ? spare - spare / 2 : 0);
    }
    lv_style_set_radius(s, POS_RADIUS);
    lv_style_set_border_width(s, 0);
    lv_style_set_text_font(s, meta);
    lv_style_set_text_letter_space(s, 1);
    lv_style_set_bg_opa(s, LV_OPA_COVER);

    s = &styles[POS_STYLE_CHIP_RX];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_RADIO_RX));
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_ON_ACCENT));

    s = &styles[POS_STYLE_CHIP_TX];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_RADIO_TX));
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_ON_ACCENT));

    s = &styles[POS_STYLE_CHIP_OFF];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_SECONDARY));

    s = &styles[POS_STYLE_CHIP_NA];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_MUTED));

    s = &styles[POS_STYLE_CHIP_ACTIVE];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_ACCENT_PRIMARY));
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_ON_ACCENT));

    s = &styles[POS_STYLE_ACCENT_TEXT];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_ACCENT_PRIMARY));

    s = &styles[POS_STYLE_STATUS_OK_TEXT];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_STATUS_OK));

    s = &styles[POS_STYLE_STATUS_WARN_TEXT];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_STATUS_WARN));

    s = &styles[POS_STYLE_STATUS_ERROR_TEXT];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_STATUS_ERROR));

    /* LV_SYMBOL_* glyphs come from the Montserrat symbol fonts until the DS
     * stroke icon set exists (implementation step 5+). */
    s = &styles[POS_STYLE_SYMBOL];
    reset(s);
    lv_style_set_text_font(s, &lv_font_montserrat_20);

    s = &styles[POS_STYLE_SYMBOL_LARGE];
    reset(s);
    lv_style_set_text_font(s, &lv_font_montserrat_32);

    s = &styles[POS_STYLE_DIVIDER];
    reset(s);
    lv_style_set_border_color(s, tok(POS_COLOR_SURFACE_RAISED));
    lv_style_set_border_width(s, 1); /* D3: dividers stay 1 px in every mode */
    lv_style_set_border_side(s, LV_BORDER_SIDE_BOTTOM);

    /* Selected, DS §7: the 2 px focus outline and nothing else, so it can be
     * added to a slab that keeps its own fill and can be pressed while it is
     * selected (PocketCalendar's day cells). */
    s = &styles[POS_STYLE_SELECTED];
    reset(s);
    lv_style_set_outline_width(s, POS_FOCUS_OUTLINE);
    lv_style_set_outline_color(s, tok(POS_COLOR_FOCUS));
    lv_style_set_outline_pad(s, 0);

    /* Text field, DS §17.1. Body font, so Outdoor's 20 px follows the theme
     * like every other body text. */
    s = &styles[POS_STYLE_FIELD];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_SURFACE));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, t->hairline_px);
    lv_style_set_radius(s, POS_RADIUS);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_PRIMARY));
    lv_style_set_text_font(s, body);
    lv_style_set_pad_left(s, POS_FIELD_PAD);
    lv_style_set_pad_right(s, POS_FIELD_PAD);
    lv_style_set_shadow_width(s, 0);

    /* The focused treatment is the global outline of DS §9 and nothing else:
     * a field must not grow a second, keyboard-only visual (§17.1). */
    s = &styles[POS_STYLE_FIELD_FOCUSED];
    reset(s);
    lv_style_set_outline_color(s, tok(POS_COLOR_FOCUS));
    lv_style_set_outline_width(s, POS_FOCUS_OUTLINE);
    lv_style_set_outline_opa(s, LV_OPA_COVER);
    lv_style_set_outline_pad(s, 0);

    s = &styles[POS_STYLE_FIELD_DISABLED];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_DISABLED_BG));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_width(s, 0);
    lv_style_set_text_color(s, tok(POS_COLOR_DISABLED_FG));

    /* DS §9 draws error outlines at 1.5 px; LVGL border widths are integers
     * and the document's other 1.5 px rules round up the same way. */
    s = &styles[POS_STYLE_FIELD_ERROR];
    reset(s);
    lv_style_set_border_color(s, tok(POS_COLOR_STATUS_ERROR));
    lv_style_set_border_width(s, 2);

    s = &styles[POS_STYLE_FIELD_PLACEHOLDER];
    reset(s);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_SECONDARY));
    lv_style_set_text_font(s, body);

    s = &styles[POS_STYLE_FIELD_CURSOR];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_ACCENT_PRIMARY));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_width(s, 0);
    lv_style_set_width(s, POS_CARET_W);

    /* Touch keyboard, DS §17.3. */
    s = &styles[POS_STYLE_KB_SHEET];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_BG));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, tok(POS_COLOR_LINE));
    lv_style_set_border_width(s, t->hairline_px);
    lv_style_set_border_side(s, LV_BORDER_SIDE_TOP);
    lv_style_set_radius(s, 0);
    lv_style_set_shadow_width(s, 0);

    /* Shift engaged, and the Done key. §1's list of permitted bright fills
     * was extended for exactly these two by Amendment A. */
    s = &styles[POS_STYLE_KEY_ENGAGED];
    reset(s);
    lv_style_set_bg_color(s, tok(POS_COLOR_ACCENT_PRIMARY));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, tok(POS_COLOR_TEXT_ON_ACCENT));

    /* Shift locked: the underline is what separates locked from one-shot
     * without asking the eye to compare two fills (DS §17.3). */
    s = &styles[POS_STYLE_KEY_LOCKED];
    reset(s);
    lv_style_set_border_color(s, tok(POS_COLOR_TEXT_ON_ACCENT));
    lv_style_set_border_width(s, 2);
    lv_style_set_border_side(s, LV_BORDER_SIDE_BOTTOM);

    /* Brand mark, DS §19. The mark is an A8 mask with no colour of its own:
     * LVGL draws an A8 image in its recolour, so the token lives here like
     * any text colour and a theme or mode change repaints it. */
    s = &styles[POS_STYLE_BRAND_MARK];
    reset(s);
    lv_style_set_image_recolor(s, tok(POS_COLOR_ACCENT_PRIMARY));
    lv_style_set_image_recolor_opa(s, LV_OPA_COVER);

    /* App icons, DS §20: the same treatment as the mark, in their own role so
     * the two rules can change apart. Same accent the text icons had
     * (POS_STYLE_ACCENT_TEXT), so a tile's icon keeps its colour. */
    s = &styles[POS_STYLE_APP_ICON];
    reset(s);
    lv_style_set_image_recolor(s, tok(POS_COLOR_ACCENT_PRIMARY));
    lv_style_set_image_recolor_opa(s, LV_OPA_COVER);

    /* Screen off, DS §52.4: the screen goes black over everything. Black is
     * the panel's "off", not a theme colour, so no token applies to it. */
    s = &styles[POS_STYLE_SCREEN_OFF];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(0x000000));
    lv_style_set_bg_opa(s, LV_OPA_COVER);

    /* Scan surface: the quiet zone behind a code a camera reads, white in
     * every theme and mode (pos_scan_light()). */
    s = &styles[POS_STYLE_SCAN_SURFACE];
    reset(s);
    lv_style_set_bg_color(s, pos_scan_light());
    lv_style_set_bg_opa(s, LV_OPA_COVER);

    /* Authored optical instruments; menu prose keeps the shared text size.
     * World art and cockpit inks are independent of the shell's theme. */
    s = &styles[POS_STYLE_GAME_SCENE];
    reset(s);lv_style_set_bg_color(s,pos_game_color(POS_GAME_BACKDROP));
    lv_style_set_bg_opa(s,LV_OPA_COVER);
    s = &styles[POS_STYLE_GAME_HUD_TEXT];
    reset(s);lv_style_set_text_color(s,pos_game_color(POS_GAME_TEXT));
    lv_style_set_text_font(s,&pos_font_sans_20);
    s = &styles[POS_STYLE_GAME_HUD_WARNING];
    reset(s);lv_style_set_text_color(s,pos_game_color(POS_GAME_DANGER));
    s = &styles[POS_STYLE_GAME_BRAND];
    reset(s);lv_style_set_text_color(s,pos_game_color(POS_GAME_TEXT));
    lv_style_set_text_font(s,&pos_font_sans_32_semibold);lv_style_set_text_letter_space(s,3);
    s = &styles[POS_STYLE_GAME_BRAND_COMPACT];
    reset(s);lv_style_set_text_font(s,&pos_font_sans_24_semibold);
    s = &styles[POS_STYLE_GAME_CAPTION];
    reset(s);lv_style_set_text_color(s,pos_game_color(POS_GAME_MUTED));
    lv_style_set_text_font(s,&pos_font_mono_16_medium);lv_style_set_text_letter_space(s,0);
    s = &styles[POS_STYLE_GAME_SECTOR];
    reset(s);lv_style_set_text_color(s,pos_game_color(POS_GAME_CURRENT));
    lv_style_set_text_font(s,&pos_font_mono_16_medium);lv_style_set_text_letter_space(s,0);
    s = &styles[POS_STYLE_GAME_MESSAGE];
    reset(s);lv_style_set_text_color(s,pos_game_color(POS_GAME_SECONDARY));
    s = &styles[POS_STYLE_GAME_MESSAGE_COMPACT];
    reset(s);lv_style_set_text_font(s,&pos_font_sans_20);
    s = &styles[POS_STYLE_GAME_BUTTON];
    reset(s);lv_style_set_bg_color(s,pos_game_color(POS_GAME_SURFACE));
    lv_style_set_bg_opa(s,LV_OPA_COVER);lv_style_set_radius(s,12);
    lv_style_set_border_width(s,1);lv_style_set_border_color(s,pos_game_color(POS_GAME_OUTLINE));
    s = &styles[POS_STYLE_GAME_PAD];
    reset(s);lv_style_set_bg_opa(s,LV_OPA_TRANSP);lv_style_set_radius(s,0);lv_style_set_border_width(s,0);
    s = &styles[POS_STYLE_GAME_PRESSED];
    reset(s);lv_style_set_bg_color(s,pos_game_color(POS_GAME_PRESSED));
    lv_style_set_bg_opa(s,LV_OPA_COVER);lv_style_set_border_color(s,pos_game_color(POS_GAME_CURRENT));
    s = &styles[POS_STYLE_GAME_BUTTON_LABEL];
    reset(s);lv_style_set_text_color(s,pos_game_color(POS_GAME_TEXT));

    /* The Kestrel's cockpit palette belongs to the game's artwork, as Relay
     * Nine's does. All interface type retains the shared size preferences. */
    /* Fleet's sonar room (DS §63): colour over the system roles' geometry. */
    s = &styles[POS_STYLE_FLEET_SCENE];
    reset(s);
    lv_style_set_bg_color(s, pos_fleet_ink(POS_FLEET_ABYSS));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_TEXT));
    s = &styles[POS_STYLE_FLEET_PANEL];
    reset(s);
    lv_style_set_bg_color(s, pos_fleet_ink(POS_FLEET_PANEL));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_fleet_ink(POS_FLEET_PANEL_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_radius(s, 10);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_TEXT));
    s = &styles[POS_STYLE_FLEET_CAPTION];
    reset(s);
    lv_style_set_bg_color(s, pos_fleet_ink(POS_FLEET_ABYSS));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_BRASS));
    s = &styles[POS_STYLE_FLEET_TEXT];
    reset(s);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_TEXT));
    s = &styles[POS_STYLE_FLEET_TEXT_DIM];
    reset(s);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_TEXT_DIM));
    s = &styles[POS_STYLE_FLEET_TEXT_SONAR];
    reset(s);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_SONAR));
    s = &styles[POS_STYLE_FLEET_TEXT_BRASS];
    reset(s);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_BRASS));
    s = &styles[POS_STYLE_FLEET_TEXT_EMBER];
    reset(s);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_FIRE));
    s = &styles[POS_STYLE_FLEET_TEXT_INK];
    reset(s);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_ABYSS));
    s = &styles[POS_STYLE_FLEET_BUTTON];
    reset(s);
    lv_style_set_bg_color(s, pos_fleet_ink(POS_FLEET_PANEL_HI));
    /* Flat, said outright: this role is also laid over the brass key to step
     * it down (the start screen's QUICK PLAY under RESUME), and must not
     * inherit that key's gradient. */
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_fleet_ink(POS_FLEET_SEA_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 10);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_TEXT));
    s = &styles[POS_STYLE_FLEET_BUTTON_PRIMARY];
    reset(s);
    lv_style_set_bg_color(s, pos_fleet_ink(POS_FLEET_BRASS));
    lv_style_set_bg_grad_color(s, pos_fleet_ink(POS_FLEET_BRASS_LO));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_VER);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_fleet_ink(POS_FLEET_FLAME));
    lv_style_set_border_width(s, 1);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 10);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_ABYSS));
    s = &styles[POS_STYLE_FLEET_BUTTON_FIRE];
    reset(s);
    lv_style_set_bg_color(s, pos_fleet_ink(POS_FLEET_FIRE));
    lv_style_set_bg_grad_color(s, pos_fleet_ink(POS_FLEET_EMBER));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_VER);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_fleet_ink(POS_FLEET_FLAME));
    lv_style_set_border_width(s, 1);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 10);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_ABYSS));
    s = &styles[POS_STYLE_FLEET_BUTTON_PRESSED];
    reset(s);
    lv_style_set_bg_color(s, pos_fleet_ink(POS_FLEET_SEA_LIT));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_fleet_ink(POS_FLEET_SONAR));
    lv_style_set_border_width(s, 1);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_TEXT));
    s = &styles[POS_STYLE_FLEET_BUTTON_DISABLED];
    reset(s);
    lv_style_set_bg_color(s, pos_fleet_ink(POS_FLEET_PANEL));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_fleet_ink(POS_FLEET_PANEL_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 10);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_STEEL_LO));
    s = &styles[POS_STYLE_FLEET_SELECTED];
    reset(s);
    lv_style_set_bg_color(s, pos_fleet_ink(POS_FLEET_SONAR_DIM));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_fleet_ink(POS_FLEET_SONAR));
    lv_style_set_border_width(s, 1);
    lv_style_set_text_color(s, pos_fleet_ink(POS_FLEET_TEXT));
    s = &styles[POS_STYLE_FLEET_DIVIDER];
    reset(s);
    lv_style_set_border_color(s, pos_fleet_ink(POS_FLEET_PANEL_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_border_side(s, LV_BORDER_SIDE_BOTTOM);

    /* Radar's phosphor tube (DS §64): colour over the system roles' geometry. */
    s = &styles[POS_STYLE_RADAR_SCENE];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_BLACK));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_TEXT));
    s = &styles[POS_STYLE_RADAR_PANEL];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_PANEL));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_radar_ink(POS_RADAR_PANEL_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_radius(s, 8);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_TEXT));
    s = &styles[POS_STYLE_RADAR_TEXT];
    reset(s);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_TEXT));
    s = &styles[POS_STYLE_RADAR_TEXT_DIM];
    reset(s);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_TEXT_DIM));
    s = &styles[POS_STYLE_RADAR_TEXT_HOT];
    reset(s);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_PHOS_HOT));
    s = &styles[POS_STYLE_RADAR_TEXT_AMBER];
    reset(s);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_AMBER));
    s = &styles[POS_STYLE_RADAR_TEXT_MAGENTA];
    reset(s);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_MAGENTA));
    s = &styles[POS_STYLE_RADAR_TEXT_RED];
    reset(s);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_RED));
    s = &styles[POS_STYLE_RADAR_KEY];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_KEY));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_radar_ink(POS_RADAR_PANEL_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 8);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_TEXT));
    /* The way on is drawn, not filled: a dark key with a phosphor edge and
     * hot type. A slab of lit green this size would be the brightest thing
     * on the panel; only ENGAGE, armed, is allowed that. */
    s = &styles[POS_STYLE_RADAR_KEY_GO];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_KEY));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_radar_ink(POS_RADAR_PHOS));
    lv_style_set_border_width(s, 2);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 8);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_PHOS_HOT));
    s = &styles[POS_STYLE_RADAR_KEY_ENGAGE];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_AMBER));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_radar_ink(POS_RADAR_PHOS_HOT));
    lv_style_set_border_width(s, 1);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 8);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_BLACK));
    s = &styles[POS_STYLE_RADAR_KEY_HOLD];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_MAGENTA_DIM));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_radar_ink(POS_RADAR_MAGENTA));
    lv_style_set_border_width(s, 2);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 8);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_PHOS_HOT));
    s = &styles[POS_STYLE_RADAR_KEY_PRESSED];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_GRID_HI));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_radar_ink(POS_RADAR_PHOS_HOT));
    lv_style_set_border_width(s, 1);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 8);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_PHOS_HOT));
    s = &styles[POS_STYLE_RADAR_KEY_DISABLED];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_PANEL));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_NONE);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_radar_ink(POS_RADAR_PANEL_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_radius(s, 8);
    lv_style_set_text_color(s, pos_radar_ink(POS_RADAR_PHOS_DIM));
    s = &styles[POS_STYLE_RADAR_CELL_ON];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_PHOS));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_width(s, 0);
    lv_style_set_radius(s, 2);
    s = &styles[POS_STYLE_RADAR_CELL_OFF];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_PANEL));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_color(s, pos_radar_ink(POS_RADAR_PANEL_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_radius(s, 2);
    s = &styles[POS_STYLE_RADAR_CELL_CRIT];
    reset(s);
    lv_style_set_bg_color(s, pos_radar_ink(POS_RADAR_RED));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_border_width(s, 0);
    lv_style_set_radius(s, 2);
    s = &styles[POS_STYLE_RADAR_DIVIDER];
    reset(s);
    lv_style_set_border_color(s, pos_radar_ink(POS_RADAR_PANEL_LINE));
    lv_style_set_border_width(s, 1);
    lv_style_set_border_side(s, LV_BORDER_SIDE_BOTTOM);

    s = &styles[POS_STYLE_ROTOR_BACKDROP];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(0x111b35));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    s = &styles[POS_STYLE_ROTOR_PANEL];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(0x101e33));
    lv_style_set_bg_opa(s, 238);
    s = &styles[POS_STYLE_ROTOR_TEXT];
    reset(s);
    lv_style_set_text_color(s, lv_color_hex(0xffedce));
    s = &styles[POS_STYLE_ROTOR_INK];
    reset(s);
    lv_style_set_text_color(s, lv_color_hex(0x132f40));
    s = &styles[POS_STYLE_ROTOR_MUTED];
    reset(s);
    lv_style_set_text_color(s, lv_color_hex(0xb9c4c9));
    s = &styles[POS_STYLE_ROTOR_ACCENT];
    reset(s);
    lv_style_set_text_color(s, lv_color_hex(0xa2ffe0));
    s = &styles[POS_STYLE_ROTOR_CORAL];
    reset(s);
    lv_style_set_text_color(s, lv_color_hex(0xffa08c));
    s = &styles[POS_STYLE_ROTOR_BUTTON];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(0xa2f0d3));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, lv_color_hex(0x132f40));
    lv_style_set_radius(s, 6);
    s = &styles[POS_STYLE_ROTOR_SECONDARY];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(0x1b3045));
    lv_style_set_bg_opa(s, 225);
    lv_style_set_border_color(s, lv_color_hex(0x486473));
    lv_style_set_border_width(s, 1);
    lv_style_set_radius(s, 6);
    lv_style_set_text_color(s, lv_color_hex(0xffedce));
    s = &styles[POS_STYLE_ROTOR_PRESSED];
    reset(s);
    lv_style_set_outline_color(s, lv_color_hex(0xc9ffe7));
    lv_style_set_outline_width(s, 2);
    s = &styles[POS_STYLE_ROTOR_SELECTED];
    reset(s);
    lv_style_set_border_color(s, lv_color_hex(0xa2ffe0));
    lv_style_set_border_width(s, 2);
    lv_style_set_bg_color(s, lv_color_hex(0x254950));

    s = &styles[POS_STYLE_ROTOR_HUD];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(0x0b1a2b));
    lv_style_set_bg_opa(s, 245);
    lv_style_set_border_color(s, lv_color_hex(0x365469));
    lv_style_set_border_width(s, 1);
    lv_style_set_radius(s, 8);
    s = &styles[POS_STYLE_ROTOR_METER];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(0x294051));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, 2);
    s = &styles[POS_STYLE_ROTOR_SHIELD_FILL];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(0x83e8cf));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, 2);
    s = &styles[POS_STYLE_ROTOR_HULL_FILL];
    reset(s);
    lv_style_set_bg_color(s, lv_color_hex(0xffa184));
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_radius(s, 2);

    /* Variants share all existing role properties unless the theme refills
     * them below. Always reset, including when switching back live. */
    lv_style_copy(&styles[POS_STYLE_READING_CONTROL], &styles[POS_STYLE_BUTTON_SECONDARY]);
    reset(&styles[POS_STYLE_BUTTON_GLYPH]);
    lv_style_set_text_color(&styles[POS_STYLE_BUTTON_GLYPH], tok(POS_COLOR_ACCENT_PRIMARY));
    lv_style_copy(&styles[POS_STYLE_SECTION_HEADING], &styles[POS_STYLE_CAPTION]);
    reset(&styles[POS_STYLE_NAV_SELECTED]);
    reset(&styles[POS_STYLE_NAV_LABEL_SELECTED]);
    lv_style_set_text_color(&styles[POS_STYLE_NAV_LABEL_SELECTED], tok(POS_COLOR_ACCENT_PRIMARY));
    fill_env_styles();
    if (neon_environment()) {
        lv_style_set_image_recolor(&styles[POS_STYLE_ENV_GLYPH], tok(POS_COLOR_ACCENT_PRIMARY));
        lv_style_set_bg_color(&styles[POS_STYLE_ENV_SLIDER_FILL], tok(POS_COLOR_ACCENT_PRIMARY));
        lv_style_set_bg_color(&styles[POS_STYLE_ENV_SLIDER_KNOB], tok(POS_COLOR_ACCENT_PRIMARY));
        lv_style_set_bg_color(&styles[POS_STYLE_ENV_DOT], tok(POS_COLOR_ACCENT_PRIMARY));
        /* Portal images are RGB artwork, not masks: recolouring them at
         * full opacity would erase their symbols. Keep the package art. */
    }
    if (neon_environment()) {
        fill_neon_styles();
    }
    fill_hub_styles();
    fill_launch_styles();
    fill_identity_styles();
    fill_family_styles();
    fill_size_samples();
    fill_fixed_styles();
    fill_medium_styles();
    fill_web_styles();
    fill_held_styles();
}

static void on_theme_changed(void *user)
{
    (void)user;
    if (!initialised) {
        return;
    }
    fill_styles();
    lv_obj_report_style_change(NULL);
    for (int i = 0; i < MAX_WATCHED; i++) {
        if (watched[i]) {
            lv_obj_invalidate(watched[i]);
        }
    }
    if (lv_screen_active()) {
        lv_obj_send_event(lv_screen_active(), (lv_event_code_t)theme_event, NULL);
    }
}

void pos_styles_init(void)
{
    int i;

    if (initialised) {
        return;
    }
    for (i = 0; i < POS_STYLE_COUNT; i++) {
        lv_style_init(&styles[i]);
    }
    for (i = 0; i < POS_IDENTITY_COUNT; i++) {
        lv_style_init(&identity_styles[i]);
    }
    for (i = 0; i < POS_HUE_COUNT; i++) {
        lv_style_init(&family_styles[i]);
    }
    for (i = 0; i < POS_TEXT_SIZE_COUNT; i++) {
        lv_style_init(&size_samples[i]);
    }
    for (i = 0; i < POS_STYLE_COUNT; i++) {
        lv_style_init(&fixed_styles[i]);
    }
    for (i = 0; i < POS_TYPE_COUNT; i++) {
        lv_style_init(&held_styles[i]);
    }
    theme_event = lv_event_register_id();
#if defined(POCKETUI_TEST_HOOKS) && POCKETUI_TEST_HOOKS
    {
        /* Host tests only (ui/shell/CMakeLists.txt): run a test written at
         * Small at another text size, unchanged (DS §46.6). */
        const char *ts = getenv("POCKETUI_TEST_TEXT_SIZE");
        enum pos_text_size size;

        if (ts && pos_text_size_parse(ts, &size) == 0) {
            pos_theme_select_text_size(size);
        }
    }
#endif
    fill_styles();
    initialised = 1;
    pos_theme_add_listener(on_theme_changed, NULL);
}

lv_style_t *pos_style(enum pos_style_role role)
{
    return (role >= 0 && role < POS_STYLE_COUNT) ? &styles[role] : &styles[POS_STYLE_SCREEN];
}

void pos_style_add(lv_obj_t *obj, enum pos_style_role role, lv_style_selector_t selector)
{
    lv_obj_add_style(obj, pos_style(role), selector);
}

int pos_theme_apply(const char *theme_id, const char *mode_name, char *why, size_t why_len)
{
    return pos_theme_select(theme_id, mode_name, why, why_len);
}

uint32_t pos_event_theme_changed(void)
{
    return theme_event;
}

static void on_watched_deleted(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    int i;

    for (i = 0; i < MAX_WATCHED; i++) {
        if (watched[i] == obj) {
            watched[i] = NULL;
        }
    }
}

int pos_theme_watch(lv_obj_t *obj)
{
    int i;

    for (i = 0; i < MAX_WATCHED; i++) {
        if (watched[i] == obj) {
            return 0;
        }
    }
    for (i = 0; i < MAX_WATCHED; i++) {
        if (!watched[i]) {
            watched[i] = obj;
            lv_obj_add_event_cb(obj, on_watched_deleted, LV_EVENT_DELETE, NULL);
            return 0;
        }
    }
    return -1;
}
