/*
 * PocketUI shared styles: one lv_style_t per token role (DS v0.1 §8).
 *
 * Every colour and font in the shell and in apps comes from these styles.
 * On a theme or mode change the engine rewrites the style properties and
 * calls lv_obj_report_style_change(NULL), so every object that uses the
 * shared styles follows without being touched. Nothing outside this module
 * may set a colour or font on an object directly (tests/style_lint.sh).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POS_STYLES_H
#define POS_STYLES_H

#include "lvgl.h"
#include "pos_theme.h"

enum pos_style_role {
    POS_STYLE_SCREEN = 0,          /* bg fill, text_primary, body font */
    POS_STYLE_STATUS_CLUSTER,      /* the status capsule (DS §36): bg fill, hairline border in line, radius 6 */
    POS_STYLE_PANEL,               /* hairline border in line, radius 6, no fill, pad 20 */
    POS_STYLE_SLAB,                /* surface fill, radius 6 (tiles, back button) */
    POS_STYLE_SLAB_PRESSED,        /* surface_raised fill + 2 px focus outline */
    POS_STYLE_TEXT_PRIMARY,        /* text_primary, body font */
    POS_STYLE_TEXT_SECONDARY,      /* text_secondary, body font */
    POS_STYLE_TEXT_MUTED,          /* text_muted, body font */
    POS_STYLE_CAPTION,             /* mono 14, text_secondary, +1 px tracking */
    POS_STYLE_VALUE,               /* mono 20, text_primary */
    POS_STYLE_TITLE,               /* sans 24 semibold, text_primary */
    POS_STYLE_ROW_TITLE,           /* sans 20, text_primary */
    POS_STYLE_HERO_40,             /* sans 40 semibold, text_primary, DS hero-40 */
    POS_STYLE_HERO_48,             /* sans 48 semibold, text_primary, -1 px tracking, DS hero-48 */
    POS_STYLE_BUTTON_LABEL,        /* mono 16 medium, +2 px tracking */
    POS_STYLE_BUTTON_PRIMARY,      /* accent fill, text_on_accent, radius 6 */
    POS_STYLE_BUTTON_PRIMARY_PRESSED,
    POS_STYLE_BUTTON_SECONDARY,    /* surface fill, hairline border, text_primary */
    POS_STYLE_BUTTON_DISABLED,     /* disabled_bg fill, disabled_fg text, no outline (DS §9) */
    POS_STYLE_CHIP,                /* chip geometry: 36 px tall, pad 12, radius 6, caption font */
    POS_STYLE_CHIP_RX,             /* radio_rx fill, text_on_accent */
    POS_STYLE_CHIP_TX,             /* radio_tx fill, text_on_accent */
    POS_STYLE_CHIP_OFF,            /* surface fill, text_secondary */
    POS_STYLE_CHIP_NA,             /* surface fill, text_muted */
    /* A chip for an active, selected or running thing that is not the radio
     * (DS §4: accent_primary is "active/selected", radio_rx is the RX chip).
     * The same fill as CHIP_RX in the themes where accent and RX coincide. */
    POS_STYLE_CHIP_ACTIVE,         /* accent_primary fill, text_on_accent */
    POS_STYLE_ACCENT_TEXT,         /* accent_primary text (chevrons, tile icons) */
    POS_STYLE_STATUS_OK_TEXT,
    POS_STYLE_STATUS_WARN_TEXT,
    POS_STYLE_STATUS_ERROR_TEXT,
    POS_STYLE_SYMBOL,              /* LV_SYMBOL_* glyph font (temporary, until DS icons) */
    POS_STYLE_SYMBOL_LARGE,        /* 32 px symbol font for launcher tiles */
    POS_STYLE_DIVIDER,             /* 1 px surface_raised bottom border (rows) */
    /* The selected outline of DS §7 - 2 px focus, and only the outline, so
     * a selected thing keeps whatever fill it already had. Separate from
     * POS_STYLE_SLAB_PRESSED, which carries the same outline but also the
     * raised fill of a finger currently on the glass: selection outlives the
     * press, and the two states have to be able to show at once. */
    POS_STYLE_SELECTED,
    /* Text field (DS §17.1). The states are separate roles so a field carries
     * only the ones it needs: error is optional per field. */
    POS_STYLE_FIELD,               /* surface fill, hairline line border, radius 6, pad 16 */
    POS_STYLE_FIELD_FOCUSED,       /* + the 2 px focus outline of DS §9 */
    POS_STYLE_FIELD_DISABLED,      /* disabled_bg fill, disabled_fg text, no border */
    POS_STYLE_FIELD_ERROR,         /* 1.5 px status_error border */
    POS_STYLE_FIELD_PLACEHOLDER,   /* text_secondary (never text_muted: DS §13 Outdoor) */
    POS_STYLE_FIELD_CURSOR,        /* 2 px accent_primary caret */
    /* Touch keyboard (DS §17.3). Key faces are slabs (POS_STYLE_SLAB and
     * POS_STYLE_SLAB_PRESSED); only the sheet and the engaged states need
     * roles of their own. */
    POS_STYLE_KB_SHEET,            /* bg fill, hairline top rule in line */
    POS_STYLE_KEY_ENGAGED,         /* accent_primary fill, text_on_accent (Shift on, Done) */
    POS_STYLE_KEY_LOCKED,          /* 2 px text_on_accent underline (Shift locked) */
    /* The Doors brand mark (DS §19): an A8 image drawn in accent_primary. */
    POS_STYLE_BRAND_MARK,
    /* App icons on launcher tiles (DS §20): A8 masks drawn in accent_primary. */
    POS_STYLE_APP_ICON,
    /* The DOORS environment (DS §31): the shell's own screens - lock,
     * launcher, quick controls - drawn over the photographic backgrounds of
     * the approved visual package. One fixed palette from that package (warm
     * white on dark glass), not the theme's: the art is the same in every
     * theme. The display mode still applies - Night dims and warms it,
     * Outdoor brightens the text and thickens the glass - so these are
     * refreshed with every other style. */
    POS_STYLE_ENV_BG,              /* background image: the mode's scrim as image recolour */
    POS_STYLE_ENV_CLUSTER,         /* the status capsule over the environment: glass, as ENV_PANEL */
    POS_STYLE_ENV_TEXT,            /* sans 20, env text */
    POS_STYLE_ENV_TEXT_SMALL,      /* sans 16, env text */
    POS_STYLE_ENV_TEXT_SECONDARY,  /* sans 20, env secondary text */
    POS_STYLE_ENV_CAPTION,         /* sans 16, env text, +2 px tracking (group names) */
    POS_STYLE_ENV_CLOCK,           /* 64 px clock digits */
    POS_STYLE_ENV_CLOCK_LARGE,     /* 96 px clock digits (lock screen) */
    POS_STYLE_ENV_TITLE,           /* sans 40 semibold, env text */
    POS_STYLE_ENV_PANEL,           /* dark glass: translucent fill, hairline, radius 4 */
    POS_STYLE_ENV_PANEL_PRESSED,   /* the same glass, lit */
    POS_STYLE_ENV_DIVIDER,         /* a 1 px rule: an object filled in the divider colour */
    POS_STYLE_ENV_GLYPH,           /* A8 glyph drawn in env text */
    POS_STYLE_ENV_SLIDER,          /* slider track */
    POS_STYLE_ENV_SLIDER_FILL,     /* slider indicator (LV_PART_INDICATOR) */
    POS_STYLE_ENV_SLIDER_KNOB,     /* slider knob (LV_PART_KNOB) */
    POS_STYLE_ENV_DOT,             /* a small "on" dot: env text fill, round */
    POS_STYLE_ENV_ICON,            /* full-colour portal icons: dimmed with the photograph in Night */
    POS_STYLE_SCREEN_OFF,          /* the screen-off cover (DS §52.4): opaque black in every theme and mode */
    POS_STYLE_SCAN_SURFACE,        /* behind a code a camera reads: opaque pure white in every theme and mode */
    POS_STYLE_GAME_SCENE,          /* behind Relay Nine's scene: its own palette's backdrop in every theme and mode */
    POS_STYLE_GAME_HUD_TEXT,       /* optical instruments: fixed sans 20 */
    POS_STYLE_GAME_HUD_WARNING,
    POS_STYLE_GAME_BRAND,
    POS_STYLE_GAME_BRAND_COMPACT,
    POS_STYLE_GAME_CAPTION,
    POS_STYLE_GAME_SECTOR,
    POS_STYLE_GAME_MESSAGE,
    POS_STYLE_GAME_MESSAGE_COMPACT,
    POS_STYLE_GAME_BUTTON,
    POS_STYLE_GAME_PAD,
    POS_STYLE_GAME_PRESSED,
    POS_STYLE_GAME_BUTTON_LABEL,
    /* RotorTerror's original world palette; fonts still use the shared roles. */
    POS_STYLE_ROTOR_BACKDROP,
    POS_STYLE_ROTOR_PANEL,
    POS_STYLE_ROTOR_TEXT,
    POS_STYLE_ROTOR_INK,
    POS_STYLE_ROTOR_MUTED,
    POS_STYLE_ROTOR_ACCENT,
    POS_STYLE_ROTOR_CORAL,
    POS_STYLE_ROTOR_BUTTON,
    POS_STYLE_ROTOR_SECONDARY,
    POS_STYLE_ROTOR_PRESSED,
    POS_STYLE_ROTOR_SELECTED,
    POS_STYLE_ROTOR_HUD,
    POS_STYLE_ROTOR_METER,
    POS_STYLE_ROTOR_SHIELD_FILL,
    POS_STYLE_ROTOR_HULL_FILL,
    /* Semantic variants: neutral for existing themes, luminous for Neon. */
    POS_STYLE_READING_CONTROL,
    POS_STYLE_BUTTON_GLYPH,
    POS_STYLE_SECTION_HEADING,
    POS_STYLE_NAV_SELECTED,
    POS_STYLE_NAV_LABEL_SELECTED,
    /* Launcher 2.0 (DS §69): the door wall. Unlike the environment and
     * the Games Hub, the launcher's own surfaces are the theme's - ground,
     * text, captions, buttons and the focus frame come from its tokens and
     * follow a live theme or mode change - while a tile's picture is the
     * app's and is the same in every theme (Night dims it, as it dims the
     * hub's posters). Text over a picture is a fixed light ink. */
    POS_STYLE_LAUNCH_BG,           /* the wall's ground: the theme's bg, opaque */
    POS_STYLE_LAUNCH_CLOCK,        /* 64 px clock digits, text_primary */
    POS_STYLE_LAUNCH_CLOCK_COMPACT, /* sans 40 semibold (landscape header) */
    POS_STYLE_LAUNCH_DATE,         /* env-label, text_secondary */
    POS_STYLE_LAUNCH_CAPTION,      /* meta (mono), text_secondary, +2 px tracking: FAVORITES, 9 APPS */
    POS_STYLE_LAUNCH_TITLE,        /* sans 48 semibold: a folder wall's name */
    POS_STYLE_LAUNCH_TITLE_COMPACT, /* sans 28 semibold (landscape) */
    POS_STYLE_LAUNCH_TEXT,         /* env-label, text_primary: Lock, Controls */
    POS_STYLE_LAUNCH_GLYPH,        /* an A8 glyph in the same colour */
    POS_STYLE_LAUNCH_BUTTON,       /* surface, hairline, radius 14 */
    POS_STYLE_LAUNCH_BUTTON_PRESSED, /* surface_raised */
    POS_STYLE_LAUNCH_BACK,         /* the back corner: surface, hairline */
    POS_STYLE_LAUNCH_BACK_PRESSED,
    POS_STYLE_TILE,                /* a door tile's own body: surface, radius 14 (shows when it has no picture) */
    POS_STYLE_TILE_FRAME,          /* held or focused: a 3 px frame inside the tile, drawn over the picture */
    POS_STYLE_TILE_ART,            /* the picture: dimmed in Night */
    POS_STYLE_TILE_ART_PRESSED,    /* the picture, lit, while held */
    POS_STYLE_TILE_NAME_20,        /* sans 20 semibold, ink over the picture */
    POS_STYLE_TILE_NAME_24,        /* sans 24 semibold */
    POS_STYLE_TILE_NAME_28,        /* sans 28 semibold */
    POS_STYLE_TILE_COUNT,          /* mono 16 medium, secondary ink: a folder's size */
    POS_STYLE_TILE_SYMBOL,         /* the drawn stand-in for a missing picture: a mask or symbol, text_secondary */
    /* The Games Hub (DS §60): a shell-owned, art-led screen with one fixed
     * palette of its own, the same in every theme (Neon included), as the
     * environment's is. The display mode still applies: Night dims the art
     * and these with it, Outdoor whitens the text. All type is fixed: the
     * wall is laid out to the pixel and does not follow the text size. */
    POS_STYLE_HUB_BG,              /* the wall's ground: opaque #0b0b0a */
    POS_STYLE_HUB_ART,             /* poster art: dimmed in Night, as the portal icons are */
    POS_STYLE_HUB_TEXT,            /* hub text colour (the back chevron) */
    POS_STYLE_HUB_TITLE,           /* sans 48 semibold, hub text */
    POS_STYLE_HUB_TITLE_COMPACT,   /* sans 28 semibold, hub text (landscape) */
    POS_STYLE_HUB_META,            /* mono 14, hub secondary, +1 px tracking */
    POS_STYLE_HUB_BACK,            /* the back corner: hub surface, hairline */
    POS_STYLE_HUB_BACK_PRESSED,    /* the same, raised */
    POS_STYLE_HUB_FOCUS,           /* the frame round a focused or held poster */
    POS_STYLE_HUB_CHIP,            /* FEATURED: coral pill, ink mono 14 */
    POS_STYLE_HUB_CHIP_AMBER,      /* over HUB_CHIP: amber */
    POS_STYLE_HUB_CHIP_LOBBY,      /* over HUB_CHIP: the lobby's blue */
    POS_STYLE_HUB_PLAY,            /* PLAY: mint slab, ink mono 22 medium */
    POS_STYLE_HUB_PLAY_AMBER,      /* over HUB_PLAY: amber */
    POS_STYLE_HUB_BADGE,           /* PORTRAIT: ink plate, hub text mono 14 */
    POS_STYLE_HUB_LOBBY_TEXT,      /* sans 16, the lobby's pale blue */
    POS_STYLE_HUB_GHOST,           /* a disabled lobby button: dashed line and mono 16 medium, lobby blue */
    POS_STYLE_HUB_GHOST_GLYPH,     /* its padlock: an A8 glyph in the same blue */
    /* Fleet 2.0 (DS §63): the sonar room. Colour only - each is added over
     * the system role that gives the object its type and its geometry. */
    POS_STYLE_FLEET_SCENE,          /* the app's ground: true black */
    POS_STYLE_FLEET_PANEL,          /* a console plate and its hairline */
    POS_STYLE_FLEET_CAPTION,        /* a plate's caption: brass on the ground */
    POS_STYLE_FLEET_TEXT,
    POS_STYLE_FLEET_TEXT_DIM,
    POS_STYLE_FLEET_TEXT_SONAR,     /* yours, ready, selected */
    POS_STYLE_FLEET_TEXT_BRASS,     /* titles and figures */
    POS_STYLE_FLEET_TEXT_EMBER,     /* theirs, refused, lost */
    POS_STYLE_FLEET_TEXT_INK,       /* on brass or fire: the ground's black */
    POS_STYLE_FLEET_BUTTON,         /* a secondary key */
    POS_STYLE_FLEET_BUTTON_PRIMARY, /* the brass key: the one way on */
    POS_STYLE_FLEET_BUTTON_FIRE,    /* FIRE, armed */
    POS_STYLE_FLEET_BUTTON_PRESSED,
    POS_STYLE_FLEET_BUTTON_DISABLED,
    POS_STYLE_FLEET_SELECTED,       /* a chosen segment, row or toggle */
    POS_STYLE_FLEET_DIVIDER,
    /* Radar 2.0 (DS §64): the phosphor tube. Colour only, over the system
     * role that gives an object its type and geometry - as Fleet's are. */
    POS_STYLE_RADAR_SCENE,          /* the app's ground: true black */
    POS_STYLE_RADAR_PANEL,          /* an instrument plate */
    POS_STYLE_RADAR_TEXT,
    POS_STYLE_RADAR_TEXT_DIM,
    POS_STYLE_RADAR_TEXT_HOT,       /* a figure that matters now */
    POS_STYLE_RADAR_TEXT_AMBER,     /* armed, worth, a record */
    POS_STYLE_RADAR_TEXT_MAGENTA,   /* a decoy */
    POS_STYLE_RADAR_TEXT_RED,       /* lost, critical */
    POS_STYLE_RADAR_KEY,            /* a quiet key */
    POS_STYLE_RADAR_KEY_GO,         /* the one way on: phosphor */
    POS_STYLE_RADAR_KEY_ENGAGE,     /* ENGAGE, armed: amber */
    POS_STYLE_RADAR_KEY_HOLD,       /* ENGAGE on a decoy: it will cost */
    POS_STYLE_RADAR_KEY_PRESSED,
    POS_STYLE_RADAR_KEY_DISABLED,
    POS_STYLE_RADAR_CELL_ON,        /* a block of sector integrity, held */
    POS_STYLE_RADAR_CELL_OFF,       /* spent */
    POS_STYLE_RADAR_CELL_CRIT,      /* the last one */
    POS_STYLE_RADAR_DIVIDER,
    /* Browser 2.0 (DS §70): the chrome round a web page. Every one is the
     * theme's tokens - the Browser follows theme and display mode like any
     * app - in shapes the system's own roles do not have: a pill, a round
     * key, a card, a sheet. The page's own type is pos_style_web_text(). */
    POS_STYLE_WEB_GROUND,          /* the app's ground and its bars: bg, opaque */
    POS_STYLE_WEB_PILL,            /* the address pill: surface, hairline, fully round */
    POS_STYLE_WEB_PILL_FOCUSED,    /* while typing: the 2 px focus line in its place */
    POS_STYLE_WEB_KEY,             /* a round glyph key at rest: no fill */
    POS_STYLE_WEB_KEY_PRESSED,     /* held: surface_raised */
    POS_STYLE_WEB_KEY_ON,          /* engaged (find, fullscreen, a filled star): surface */
    POS_STYLE_WEB_GLYPH,           /* an A8 glyph in text_primary */
    POS_STYLE_WEB_GLYPH_DIM,       /* in text_secondary: a quiet mark, a disabled key */
    POS_STYLE_WEB_GLYPH_ACCENT,    /* in accent_primary */
    POS_STYLE_WEB_GLYPH_OK,        /* in status_ok: a verified connection */
    POS_STYLE_WEB_GLYPH_WARN,      /* in status_warn: not secure */
    POS_STYLE_WEB_GLYPH_ERROR,     /* in status_error */
    POS_STYLE_WEB_GLYPH_ON_ACCENT, /* on an accent fill */
    POS_STYLE_WEB_PROGRESS,        /* the loading line: accent_primary */
    POS_STYLE_WEB_PROGRESS_TRACK,  /* what it runs in: surface_raised */
    POS_STYLE_WEB_CARD,            /* a tab card, a start-page tile: surface, hairline, radius 14 */
    POS_STYLE_WEB_CARD_PRESSED,    /* held: surface_raised */
    POS_STYLE_WEB_CARD_ACTIVE,     /* the tab on screen: a 2 px accent_primary frame */
    POS_STYLE_WEB_CARD_PRIVATE,    /* a private tab: a 2 px accent_secondary frame */
    POS_STYLE_WEB_SHEET,           /* the menu and the panels: surface, hairline, radius 20 */
    POS_STYLE_WEB_SCRIM,           /* behind a sheet: the ground at 60 % */
    POS_STYLE_WEB_BADGE,           /* the tab count: mono medium in text_primary */
    POS_STYLE_WEB_MARK,            /* where a search of the page found its words */
    POS_STYLE_WEB_QUOTE,           /* a quotation: a 3 px accent_secondary rule down its left */
    POS_STYLE_WEB_PRE,             /* preformatted text: surface, radius 8 */
    POS_STYLE_WEB_TABLE,           /* a table: hairline frame, radius 8 */
    POS_STYLE_WEB_TABLE_HEAD,      /* its first row: surface */
    POS_STYLE_WEB_TABLE_ROW,       /* the rule between two rows */
    POS_STYLE_WEB_MONOGRAM,        /* a place's letter on its tile: sans 28 semibold */
    POS_STYLE_COUNT
};

/* ---- a web page's type (DS §70.6) ---------------------------------------- *
 *
 * A page's text is the page's (DS §46.4): it does not follow the system's
 * text size, and Browser gives it four of its own. These are font-only
 * styles to add over a colour role, one per kind of text and size. Size 1 is
 * the default: sans 20 with a semibold for <b>, which is why it and not the
 * Design System's 16 px body is the reading size - at 16 the faces have no
 * bold. In Outdoor the smallest size draws as size 1 (§6: no body text under
 * 20 px there). */
enum pos_web_text {
    POS_WEB_BODY = 0,
    POS_WEB_STRONG,     /* bold; the body face again at the one size that has none */
    POS_WEB_H1,
    POS_WEB_H2,
    POS_WEB_H3,         /* and h4 to h6 */
    POS_WEB_MONO,       /* code and preformatted text */
    POS_WEB_SMALL,      /* a picture's words, a note */
    POS_WEB_TEXT_COUNT
};
#define POS_WEB_SIZE_COUNT 4
lv_style_t *pos_style_web_text(enum pos_web_text kind, int size);
/* The pixel size that draws in, for a layout that needs a line's height. */
int pos_web_text_px(enum pos_web_text kind, int size);

/* The DOORS package's hues (b_ui_layout.json "colors"), each app's colour on
 * the launcher. For icons' focus marks and other custom drawing; adjusted
 * for the display mode like the rest of the environment. */
enum pos_env_hue {
    POS_HUE_RADIO = 0,
    POS_HUE_MESH,
    POS_HUE_NETWORK,
    POS_HUE_TOOLS,
    POS_HUE_AI,
    POS_HUE_GAMES,
    POS_HUE_SETTINGS,
    POS_HUE_FILES,
    POS_HUE_APPS,
    POS_HUE_COUNT
};

lv_color_t pos_env_hue(enum pos_env_hue hue);

/* Identity accents (DS §37): eight hues at one lightness, for what is
 * somebody - a channel, a contact, a room - so the same one keeps the same
 * colour wherever it is shown. They are accents beside a name, never a
 * fill behind it, and never the only thing that says who: the name stays.
 * Every hue reads at 4.5:1 or better on every theme's bg, surface and
 * surface_raised in Normal and Outdoor (tests/theme_test.c), and follows
 * the display mode the way the package hues do. An index past the count
 * (POS_IDENTITY_COUNT, pos_theme.h) wraps, so a hash may be passed
 * straight in. The values are pos_theme.c's, so the audit needs no LVGL. */
lv_color_t pos_identity_hue(unsigned index);
/* A packet type's colour (pos_theme.h, CoreScope's palette) as the display
 * mode shows it, for a draw callback. */
lv_color_t pos_packet_hue(enum pos_packet_kind kind);
/* A colour-only text style in that hue, to add over a role that brings the
 * font (a caption, a row title). */
lv_style_t *pos_style_identity(unsigned index);
/* A door tile's edge by app family (enum pos_env_hue), to add over
 * POS_STYLE_TILE: Neon's 2 px family-coloured rim inside the tile (DS §58.4,
 * §69.6). Empty in every other theme. */
lv_style_t *pos_style_tile_family(enum pos_env_hue hue);
/* The launcher's ground as the theme and display mode give it now, for the
 * draw callback that rounds a tile's corners against it. */
lv_color_t pos_launch_ground(void);
/* The radius of a door tile's corners. */
#define POS_TILE_RADIUS 14

/* Scan colours: a QR code (or any code a phone camera reads) is pure black
 * modules on pure white, whatever the theme or display mode - a dark theme's
 * light-on-dark code is one many readers refuse. Not tokens: they stand for
 * what the reader needs, not for the look. The white also fills
 * POS_STYLE_SCAN_SURFACE, the quiet zone around the code. */
lv_color_t pos_scan_dark(void);
lv_color_t pos_scan_light(void);

/* A measured colour shown as itself (Vision COLOR's swatch: the mean of what
 * the camera read). Not a token either: it stands for the data, not the look,
 * so no theme or display mode changes it. Sets obj's background colour only. */
void pos_style_set_sample_fill(lv_obj_t *obj, uint8_t r, uint8_t g, uint8_t b);

/* ---- type (DS §3, §46) ---------------------------------------------------- *
 *
 * The font a semantic type role (pos_theme.h) draws in: exact when the
 * face carries that size, else the largest of the face below it. Every
 * role at every text size and display mode is exact (tests/text_size_test.c);
 * the fallback only keeps a future table edit from drawing nothing. */
const lv_font_t *pos_type_font(struct pos_type_spec spec);
bool pos_type_font_exact(struct pos_type_spec spec);
/* A font-only style showing what button labels look like at one text size,
 * whatever the current one is: Settings draws each of its text-size choices
 * in its own size. Add it over the button label's role. */
lv_style_t *pos_style_text_size_sample(enum pos_text_size size);
/* A font-only style: role's font as Small draws it (in the current display
 * mode), whatever the text size. Added over role on what keeps its size
 * when the rest of the screen follows the setting (DS §46.4): text lying on
 * a live picture, a web page's text, a file's contents. A role with no font
 * gives an empty style. */
lv_style_t *pos_style_fixed_size(enum pos_style_role role);
/* A font-only style: role's font as Medium draws it at Small and Medium, and
 * as Large draws it at Large. Added over role on a control read and hit at
 * the display's edge, where Small's own size is too small to find
 * (PacketShark's wide top row, DS §59.18). */
lv_style_t *pos_style_least_medium(enum pos_style_role role);
/* Hold everything under root (root too) at the type Small draws it in,
 * whatever the text size: for screens laid out to fit exactly, which must
 * not grow past their one screen (DS §46.4: Fleet). except and what is under
 * it follow the text size as usual (NULL: nothing does). Cheap and safe to
 * repeat - call it again after anything re-adds a role style, or adds
 * objects; at Small it changes nothing. */
void pos_style_hold_small(lv_obj_t *root, lv_obj_t *except);

/* Initialise all styles from the current theme and hook the theme engine so
 * later selections refresh them. Call once after lv_init(). */
void pos_styles_init(void);
lv_style_t *pos_style(enum pos_style_role role);
/* Convenience: add a role style to an object for a state selector. */
void pos_style_add(lv_obj_t *obj, enum pos_style_role role, lv_style_selector_t selector);
/* Relay Nine's authored artwork palette, independent of shell theme. Like
 * GAME_SCENE and the Rotor cockpit, these are game inks, not system tokens. */
enum pos_game_ink {
    POS_GAME_FRAME, POS_GAME_FRAME_LIT, POS_GAME_CURRENT, POS_GAME_OPTIC,
    POS_GAME_OPTIC_DIM, POS_GAME_VIOLET, POS_GAME_SUCCESS, POS_GAME_SUCCESS_DIM,
    POS_GAME_DANGER, POS_GAME_DANGER_DIM, POS_GAME_BACKDROP, POS_GAME_TEXT,
    POS_GAME_MUTED, POS_GAME_SECONDARY, POS_GAME_SURFACE, POS_GAME_OUTLINE,
    POS_GAME_PRESSED, POS_GAME_INK_COUNT
};
lv_color_t pos_game_color(enum pos_game_ink ink);

/* Fleet's inks as LVGL colours (enum pos_fleet_ink, pos_theme.h). */
lv_color_t pos_fleet_ink(enum pos_fleet_ink ink);
/* Radar's inks as LVGL colours (enum pos_radar_ink, pos_theme.h). */
lv_color_t pos_radar_ink(enum pos_radar_ink ink);

/* The Lamplight card table's authored palette (ui/cards: Blackjack, Hold'em,
 * Klondike; DS §61.1). Like Relay Nine's inks above, these are a game's art and not
 * system tokens: the same in every theme and mode. The cards' own paper and
 * suit inks stay each game's art file (apps/<game>/art/cards_palette.txt). */
enum pos_cards_ink {
    POS_CARDS_IVORY = 0,   /* text and outlines on the cloth */
    POS_CARDS_GOLD,        /* print, amounts, the winning side */
    POS_CARDS_DIM,         /* secondary text */
    POS_CARDS_DARK,        /* text on ivory */
    POS_CARDS_ROOM,        /* the dark room round the table */
    POS_CARDS_SHADE,       /* shadows, the night's dimming, a canvas cleared */
    POS_CARDS_COURT_BLUE,  /* the court cards: robe or panel opposite the suit's red */
    POS_CARDS_COURT_GOLD,
    POS_CARDS_COURT_FACE,
    POS_CARDS_COURT_FRAME,
    POS_CARDS_HAIR_KING,
    POS_CARDS_HAIR_QUEEN,
    POS_CARDS_HAIR_JACK,
    /* The cloths, lit under the lamp and deep away from it: in the order of
     * the table's cloth kinds, two each. */
    POS_CARDS_CLARET,
    POS_CARDS_CLARET_DEEP,
    POS_CARDS_INDIGO,
    POS_CARDS_INDIGO_DEEP,
    POS_CARDS_GREEN,
    POS_CARDS_GREEN_DEEP,
    /* The chips, body and rim: in the order the table stacks them, two each. */
    POS_CARDS_CHIP_500,
    POS_CARDS_CHIP_500_RIM,
    POS_CARDS_CHIP_100,
    POS_CARDS_CHIP_100_RIM,
    POS_CARDS_CHIP_50,
    POS_CARDS_CHIP_50_RIM,
    POS_CARDS_CHIP_10,
    POS_CARDS_CHIP_10_RIM,
    POS_CARDS_INK_COUNT
};
lv_color_t pos_cards_color(enum pos_cards_ink ink);
/* The same as 0xRRGGBB, for a renderer that works in pixels of its own. */
uint32_t pos_cards_rgb(enum pos_cards_ink ink);

/* The Terminal's palettes (docs/apps/TERMINAL.md). A terminal is the one
 * screen whose colours a person chooses for themself, as on every desktop:
 * DOORS is the theme's own tokens and identity accents and follows theme
 * and display mode; the others are authored phosphor palettes on a true
 * black ground, the same in every theme, dimmed and warmed in Night and
 * lifted in Outdoor as the package hues are. Each has the sixteen ANSI
 * colours at distinct hues - a red error stays red on a green screen - and
 * every one but ANSI black reads at 4.5:1 or better on its ground
 * (tests/terminal_app_test.c). For the grid's draw callback only. */
enum pos_term_palette {
    POS_TERM_PALETTE_DOORS = 0,
    POS_TERM_PALETTE_GREEN,
    POS_TERM_PALETTE_AMBER,
    POS_TERM_PALETTE_MONO,
    POS_TERM_PALETTE_COUNT
};
/* 0-15 are the ANSI colours and their bright forms; then: */
enum pos_term_ink {
    POS_TERM_INK_FG = 16,    /* text in the default colour */
    POS_TERM_INK_BG,         /* the ground */
    POS_TERM_INK_CURSOR,     /* the cursor's block */
    POS_TERM_INK_ON_CURSOR,  /* the character under it */
    POS_TERM_INK_SELECTION,  /* behind selected text */
    POS_TERM_INK_DIM,        /* the scrollbar's track, rules: just off the ground */
    POS_TERM_INK_COUNT
};
lv_color_t pos_term_ink(enum pos_term_palette palette, unsigned ink);
/* "doors", "green", "amber", "mono": the stored id; and the name shown. */
const char *pos_term_palette_id(enum pos_term_palette palette);
const char *pos_term_palette_name(enum pos_term_palette palette);

/* RetroAmp's skins (docs/apps/RETROAMP.md, DS §62). RetroAmp is one of a
 * family - the Windows and Android players of the same name - and it is
 * recognised by that family's look, not by the Doors theme: a gun-metal
 * chassis with a phosphor display in it, the same in every theme, as the
 * Terminal's authored palettes and the card table's cloth are. The chassis
 * inks are the same in every skin; a skin changes the phosphor, the glass
 * behind it and the one counter-accent. CLASSIC is the family's own green
 * and amber. Dimmed and warmed in Night and lifted in Outdoor, as the
 * Terminal's palettes are. For RetroAmp's draw callbacks only. */
enum pos_amp_skin {
    POS_AMP_SKIN_CLASSIC = 0,
    POS_AMP_SKIN_AMBER,
    POS_AMP_SKIN_ICE,
    POS_AMP_SKIN_RUBY,
    POS_AMP_SKIN_COUNT
};
enum pos_amp_ink {
    /* The chassis: the same in every skin. */
    POS_AMP_FRAME = 0,
    POS_AMP_FRAME_HI,
    POS_AMP_FRAME_LO,
    POS_AMP_GROOVE,
    POS_AMP_EDGE,
    POS_AMP_HEADER_LINE,
    POS_AMP_HEADER_TEXT,
    POS_AMP_TEXT,
    POS_AMP_TEXT_DIM,
    POS_AMP_BUTTON_TOP,
    POS_AMP_BUTTON_BOTTOM,
    POS_AMP_BUTTON_TOP_PRESSED,
    POS_AMP_BUTTON_BOTTOM_PRESSED,
    POS_AMP_BUTTON_HIGHLIGHT,
    POS_AMP_TOGGLE_OFF,
    POS_AMP_LED_OFF,
    POS_AMP_THUMB_TOP,
    POS_AMP_THUMB_BOTTOM,
    POS_AMP_PEAK,          /* the peak-hold caps */
    POS_AMP_BLACK,
    POS_AMP_WHITE,
    /* The VU meter's lit dial. */
    POS_AMP_GAUGE_TOP,
    POS_AMP_GAUGE_BOTTOM,
    POS_AMP_GAUGE_INK,
    POS_AMP_GAUGE_RED,
    POS_AMP_GAUGE_LAMP,
    POS_AMP_GAUGE_LAMP_OFF,
    /* The skin. */
    POS_AMP_LCD,           /* lit phosphor */
    POS_AMP_LCD_HINT,      /* captions on the glass */
    POS_AMP_LCD_DIM,       /* unlit segments */
    POS_AMP_GLASS_TOP,
    POS_AMP_GLASS_BOTTOM,
    POS_AMP_GLASS,         /* the visualiser's ground, and the gaps between LEDs */
    POS_AMP_MARQUEE_BG,
    POS_AMP_ACCENT,        /* the seek fill, the current track's marker, a lit toggle */
    POS_AMP_LIST_TEXT,
    POS_AMP_ROW_ALT,
    POS_AMP_SPEC_BASE,     /* the spectrum's LEDs, bottom to top */
    POS_AMP_SPEC_LOW,
    POS_AMP_SPEC_MID,
    POS_AMP_SPEC_HOT,
    POS_AMP_SPEC_TOP,
    POS_AMP_TRACE,         /* the oscilloscope's beam */
    POS_AMP_INK_COUNT
};
lv_color_t pos_amp_ink(enum pos_amp_skin skin, enum pos_amp_ink ink);
/* "classic", "amber", "ice", "ruby": the stored id; and the name shown. */
const char *pos_amp_skin_id(enum pos_amp_skin skin);
const char *pos_amp_skin_name(enum pos_amp_skin skin);

/* Colour put on one object, by name (DS §61.2). For the few objects whose colour is
 * what they say - a severity's stripe, a state's dot, a gauge's arc - and so
 * cannot be a role: the app names a token (or a card ink) and the engine
 * sets it, so no app writes a colour. `dim` is the token half way to the
 * surface it sits on: a quieter shade of the same meaning. A colour set this
 * way is the object's own and does not follow a theme change by itself: an
 * app that uses it sets it again on pos_event_theme_changed(). */
enum pos_paint {
    POS_PAINT_BG = 0,
    POS_PAINT_TEXT,
    POS_PAINT_BORDER,
    POS_PAINT_ARC
};
lv_color_t pos_theme_color_dim(enum pos_color_token token);
void pos_obj_paint(lv_obj_t *obj, enum pos_paint what, enum pos_color_token token, int dim,
                   lv_style_selector_t selector);
void pos_cards_obj_paint(lv_obj_t *obj, enum pos_paint what, enum pos_cards_ink ink, lv_style_selector_t selector);

/* Token colour as lv_color_t, for the rare draw-callback use. */
lv_color_t pos_theme_color(enum pos_color_token token);

/* Select theme and/or mode (either may be NULL), refresh every style, notify.
 * Returns 0, or -1 when the fallback was applied (why explains). */
int pos_theme_apply(const char *theme_id, const char *mode_name, char *why, size_t why_len);
/* Custom LVGL event sent to the active screen after a theme change. */
uint32_t pos_event_theme_changed(void);

/* Custom-draw widgets: objects that read pos_theme_color() inside a draw
 * event are NOT repainted by lv_obj_report_style_change (it only knows
 * shared styles). Register such an object here and the engine invalidates
 * it on every theme or mode change; the registration is removed when the
 * object is deleted. Returns 0, or -1 when the table (32) is full, in which
 * case the caller must subscribe to pos_event_theme_changed() itself. */
int pos_theme_watch(lv_obj_t *obj);

/* Sanctioned foreground/background pairs (all >= 4.5 in Normal and Outdoor,
 * checked by tests/theme_test.c): text_primary and text_secondary on bg,
 * surface and surface_raised; status_* and accent_primary on bg and
 * surface; text_on_accent on accent_primary, radio_rx and radio_tx. Chip
 * and button fills take text_on_accent, never text_primary. disabled_fg on
 * disabled_bg is intentionally low contrast and exempt. */

#endif
