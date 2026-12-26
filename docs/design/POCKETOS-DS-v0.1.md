# PocketOS Design System v0.1

**STATUS: APPROVED FOR IMPLEMENTATION** — 2026-09-04

**Amendment A (§17) — text input, keyboard and dialogs — approved
2026-09-10.** It closes caveat C8 and is normative on the same terms as the
rest of this document. It is an amendment, not a separate deviation
document: §1, §14 and §16 are updated in place to point at it, and nothing
is renumbered.

**Amendment B (§18) — system alerts — approved 2026-09-11.** The
shell-owned, full-panel alert that interrupts whatever is on screen, first
used by PocketClock's alarms and countdown. Normative on the same terms;
nothing is renumbered.

Final design handoff. Supersedes `uploads/POCKETUI.md` (v0) and
`POCKETUI-v1.md` (draft). Target: LILYGO T-Display K230, 568 × 1232 portrait
AMOLED, LVGL shell in `ui/pocketui` and `ui/shell`.

Files in this handoff:

| File | Role |
| --- | --- |
| `POCKETOS-DS-v0.1.md` | this document — the contract |
| `themes.json` | machine-readable token tables: 6 themes × 3 modes (the sixth, `doors`, is §32), derived tokens, contrast audit. Generated from §4–§6 rules; if they ever disagree, this document wins and the JSON is regenerated |
| `PocketOS Design System.dc.html` | reference screens (visual reference only, §12) |
| `PocketOS Visual Directions.dc.html` | exploration history; not normative |

Wording: **MUST** / **MUST NOT** = normative. **SHOULD** = recommendation.
Sections tagged [REFERENCE] are illustrative and never override normative
text.

---

## 1. Canvas and hardware [NORMATIVE]

- Panel 568 × 1232 px, ~330 ppi. Design at 1:1.
- Dark base is the system, not a variant. `bg` MUST be ≤ #0b0a08 in Normal
  and #000000 in Outdoor and Night.
- Large filled bright areas MUST be limited to: back slab, status chips,
  primary button, secondary button, list icon wells, theme-row miniatures,
  and — added by Amendment A (§17.3) — the touch keyboard's Done key and an
  engaged Shift. Panels, status bar and screen background are outlines on
  `bg`.

## 2. Visual language [NORMATIVE]

Approved combination of direction 1a (Instrument) and 1b (Slab).

- Structure is drawn with hairlines. Panels: `hairline` border in `line`,
  radius 6, transparent fill, 20 px padding (or `0 20px` for list panels).
  Panel title: mono caption (see §3) in `text_secondary`, positioned in the
  top border, 16 px from the panel's left edge, with 6 px horizontal padding
  and `bg` behind it so it breaks the rule. A panel MAY have no title.
- Tappable elements are slabs: filled `surface` (or accent) rectangles,
  radius 6, no border unless stated.
- One accent hue per screen region. Brightness carries importance.
- `status_error` is used only for error state. Colour never carries meaning
  alone: every status has a label or glyph too.
- No shadows, gradients (except the spectrum grid ruled lines), blur or
  translucency.

## 3. Typography [NORMATIVE]

Families: **IBM Plex Sans** (body) and **IBM Plex Mono** (captions, values,
button labels). Both are bitmap in LVGL; enable exactly the sizes below in
`ui/shell/lv_conf.defaults`.

| Style | Family | Size | Weight | Use |
| --- | --- | --- | --- | --- |
| body | Sans | 16 | 400 | body text, row labels (`text_secondary`), descriptions |
| row-title | Sans | 20 | 400 | notification titles, theme name (600) |
| app-title | Sans | 24 | 600 | header title, crash notice title |
| hero-40 | Sans | 40 | 600 | first-boot heading, letter-spacing −1 % |
| hero-48 | Sans | 48 | 600 | hero numeral (RSSI), letter-spacing −2 %, line-height 1.05 |
| caption | Mono | 14 | 400 | panel titles, status bar cells, labels above values, footers, timestamps. UPPERCASE, letter-spacing 0.1 em (0.08 em in the status bar) |
| button | Mono | 16 | 500 | button labels, UPPERCASE, 0.1 em |
| value | Mono | 20 | 400 | key/value values, unit suffix at 14 `text_secondary` |
| value-24 | Mono | 24 | 400 | countdowns |
| value-32 | Mono | 32 | 400 | secondary hero (SNR) |
| mini | Mono | 10 | 400 | theme-row miniature labels only (§10.5) |

Outdoor mode raises `type_default` 16 → 20 (§6); layouts MUST tolerate the
20 px body without truncating row labels. This table is the **Small** text size; Medium
and Large (§46) give each role its own larger size, and the table above is
what Small keeps exactly. Timestamps and status-bar text stay
at 14 (caption) in all modes. Body line-height 1.5, titles 1.2.

## 4. Semantic colour tokens [NORMATIVE]

Components MUST reference tokens only. C naming `POS_COLOR_<TOKEN>` (upper
case), resolved via `pos_theme_color(token)`. Theme tables supply the 13
base tokens; the engine derives the rest.

| Token | Use | Value |
| --- | --- | --- |
| `bg` | screen, status bar, caption backing, toast fill | theme |
| `surface` | slabs: back button, OFF/NA chips, secondary button, list icon wells, notification meta block, segmented-control idle segments, theme-row right pane | theme |
| `surface_raised` | meter off-blocks, toggle track (off), dividers between rows inside a panel, spectrum grid lines | theme |
| `line` | panel borders, status-bar cell rules, slider tracks, idle spectrum bars, storage track | theme |
| `text_primary` | titles, values, body | theme |
| `text_secondary` | labels, captions, hints, timestamps, unit suffixes | theme |
| `text_muted` | non-essential hints ("TAP TO PREVIEW"), NA chip | mix(text_secondary, bg, 0.20) (0.35 until §46.7) |
| `text_on_accent` | text/glyphs on any filled accent, RX, TX or `text_primary` slab | = bg |
| `accent_primary` | active/selected: segment, meter on-blocks, active spectrum bars, primary button fill, back chevron, link-style header action, progress dots | theme |
| `accent_secondary` | second series in charts, secondary chips; not used on the five reference screens except as a swatch | theme |
| `status_ok` | success text and dot | theme |
| `status_warn` | limits, guard caption, limit ticks, "not running" | theme |
| `status_error` | error toast outline + label, crash-loop panel outline + caption | theme |
| `radio_rx` | RX chip fill, RX row glyph/text | theme |
| `radio_tx` | TX chip fill | theme |
| `net_connected` | connected dot beside AP name | = status_ok |
| `focus` | 2 px outline on pressed / focused / selected element | = accent_primary |
| `disabled_fg` | disabled labels, values, glyphs | mix(text_secondary, bg, 0.50) |
| `disabled_bg` | disabled slab fill | = surface |

`mix(a, b, t)`: per-channel linear sRGB interpolation, `t` toward `b`,
rounded to integer.

Invariants the engine MUST check when loading a theme (else fallback, §8):
`radio_rx` ≠ `radio_tx`; `status_ok`, `status_warn`, `status_error` pairwise
different; contrast(`text_primary`, `bg`) ≥ 7; contrast(`text_on_accent`,
each of `accent_primary`, `radio_rx`, `radio_tx`) ≥ 4.5 in Normal mode.

Non-colour theme tokens: `hairline_px` (1 Normal/Night, 2 Outdoor),
`type_default_px` (16 Normal/Night, 20 Outdoor). Radii are constants (§5).

## 5. Theme values — Normal mode [NORMATIVE]

Theme ids are stable strings used in persistence and shown in the Theme
screen. Order below is display order. Derived tokens per theme are in
`themes.json`.

| token | `ice` Ice & Ember | `brass` Brass & Verdigris | `olive` Olive & Chalk | `slate` Slate & Lavender | `carbon` Carbon & Signal Orange |
| --- | --- | --- | --- | --- | --- |
| bg | #06080b | #0b0a08 | #070a08 | #080810 | #050505 |
| surface | #10151b | #16140f | #10160f | #12131f | #121212 |
| surface_raised | #19212a | #201d16 | #18211a | #1b1d2c | #1c1c1c |
| line | #273139 | #33301f | #28352b | #2c2f44 | #2e2e2e |
| text_primary | #e9eef3 | #f2ece0 | #edf2ea | #ecebf5 | #f5f5f5 |
| text_secondary | #8d99a6 | #a0967f | #8fa08f | #9494ad | #9a9a9a |
| accent_primary | #8ccfff | #63c1ad | #e6e2d6 | #b7a6ff | #ff7a1a |
| accent_secondary | #b8c4d0 | #d6b26a | #9bb89a | #6ee7d8 | #9ec5ff |
| status_ok | #57c785 | #84c46c | #5fcf8a | #4ade80 | #3ddc84 |
| status_warn | #e3b341 | #ff8e3c | #e9c46a | #f5b942 | #ffd23f |
| status_error | #e5534b | #e8564f | #e76f51 | #f0625f | #f24d4d |
| radio_rx | #8ccfff | #63c1ad | #9fd4e8 | #6ee7d8 | #9ec5ff |
| radio_tx | #ff9f5a | #d6b26a | #f4a261 | #b7a6ff | #ff7a1a |
| text_muted (derived, §46.7) | #727c87 | #827a67 | #748274 | #78788e | #7c7c7c |
| disabled_fg (derived) | #4a5159 | #565044 | #4b554c | #4e4e5f | #505050 |

Rationale [REFERENCE]: ice — cool neutral, ice-blue active, ember TX.
brass — warm charcoal, verdigris active/RX, brass TX, warning moved to orange.
olive — green-black, chalk-white accent (brightness marks activity), sky RX,
clay TX. slate — blue-slate, lavender active/TX, mint RX. carbon — neutral
greys, signal-orange active/TX, pale-blue RX, warning moved to yellow.

## 6. Display modes [NORMATIVE]

Theme and display mode are independent settings. The engine MUST compute
the 3 mode tables from the Normal table by rule at (theme, mode) change
time and MUST NOT store 15 hand-edited tables. Derived tokens (§4) are
recomputed from the transformed base tokens.

Outdoor:

| token | rule |
| --- | --- |
| bg | #000000 |
| surface | mix(surface, #000000, 0.50) |
| surface_raised | unchanged |
| line | mix(line, text_secondary, 0.45) |
| text_primary | #ffffff |
| text_secondary | mix(text_secondary, #ffffff, 0.40) |
| accent_*, status_*, radio_* | mix(v, #ffffff, 0.15) |
| hairline_px | 2 |
| type_default_px | 20 |

Night:

| token | rule |
| --- | --- |
| bg | #000000 |
| surface | mix(surface, #000000, 0.50) |
| surface_raised | mix(surface_raised, #000000, 0.40) |
| line | mix(line, #000000, 0.35) |
| text_primary, text_secondary, accent_*, status_*, radio_* | mix(mix(v, #000000, 0.50), #ffb060, 0.15) |
| hairline_px | 1 |
| type_default_px | 16 |

Worked example, `ice` (matches reference 3f and `themes.json`):

| token | Normal | Outdoor | Night |
| --- | --- | --- | --- |
| bg | #06080b | #000000 | #000000 |
| surface | #10151b | #080b0e | #080b0e |
| surface_raised | #19212a | #19212a | #0f1419 |
| line | #273139 | #55606a | #192025 |
| text_primary | #e9eef3 | #ffffff | #8a8076 |
| text_secondary | #8d99a6 | #bbc2ca | #635c55 |
| accent_primary | #8ccfff | #9dd6ff | #62737b |
| accent_secondary | #b8c4d0 | #c3cdd7 | #746e67 |
| status_ok | #57c785 | #70cf97 | #4c6f47 |
| status_warn | #e3b341 | #e7be5e | #87672a |
| status_error | #e5534b | #e96d66 | #883e2f |
| radio_rx | #8ccfff | #9dd6ff | #62737b |
| radio_tx | #ff9f5a | #ffad73 | #935e35 |

Mode switching uses the same live path as theme switching (§8). Layouts do
not change between modes except the `type_default` and `hairline` tokens.

## 7. Spacing, radii, borders [NORMATIVE]

| Constant | Value |
| --- | --- |
| status bar height | none: the full-width bar is retired (§36, accepted); was 56 (FULL chrome), 32 (COMPACT), 0 (NONE) under §30 |
| status cluster | 44 tall, 14 from the top edge (centred on the 72 px header row), right edge at the header's side margin (§21.1 insets); as wide as its content (§36.1) |
| app header height | 72 (STANDARD and INTEGRATED navigation; none under IMMERSIVE, §68) |
| screen horizontal padding | 20 |
| body top padding | 24 (first-boot: 40) |
| gap between panels | 22 (Theme screen rows: 12) |
| panel padding | 20; list panels `0 20` |
| list row height | 64 (Brightness/Storage rows with inline meters: 72) |
| notification item | min 80, padding 18 vertical |
| back slab | 72 × 56 |
| primary / secondary button | full width × 64 |
| paired buttons inside a panel | 56, gap 8 |
| status chip | 36 tall, 12 horizontal padding, 8 gap glyph→label |
| inline row action (e.g. "Check now") | 44 tall, 16 horizontal padding; the whole 64 px row is the hit area |
| toggle | 64 × 36, 4 px inset, 28 px square knob |
| segmented control | 56 tall, 4 px gap between segments |
| meter block gap | 4 |
| radius: panels, slabs, buttons, chips, toggle | 6 |
| radius: meter blocks, swatches, toggle knob (4), glyph squares (3) | 2 / 4 / 3 |
| hairline | `hairline_px` (1 / 2 outdoor) |
| focus / selected outline | 2 px `focus` |
| error outline (toast, crash panel) | 1.5 px `status_error` |
| toast outline (neutral) | 1.5 px `text_primary` |
| minimum touch target | 64 × 64 (see caveat C1) |

## 8. Theme engine behaviour [NORMATIVE]

- **Selection = preview.** Tapping a theme row repaints the entire shell in
  that theme immediately and marks the row ACTIVE. No confirm step; the last
  tapped theme is the setting. Back keeps it.
- **Persistence.** `theme=<id>` and `display_mode=normal|outdoor|night` are
  written to the settings store on each change and read before the first
  frame at shell start.
- **Fallback.** Unknown id, missing key, unparsable value, or a table failing
  the §4 invariants → use `ice` + `normal`, log a warning, leave the stored
  value untouched until the user changes it. Appearance MUST never prevent
  boot. (§32, accepted 2026-09-23: the fallback, and so the default, is `doors`.)
- **Live switch, no restart.** Token lookups go through `pos_theme_color()`
  at style-apply time. The engine keeps one shared LVGL style per token role;
  on switch it rewrites the properties and calls
  `lv_obj_report_style_change(NULL)`. Apps using the shared styles inherit
  automatically. Apps MUST NOT cache colour values; if unavoidable they
  subscribe to `POS_EVENT_THEME_CHANGED` and re-read. Icons are recoloured
  (`currentColor` semantics) so they follow.
- **Transition.** Theme and mode changes are instant (no cross-fade).
- **Apps** receive tokens only; an app MUST NOT define its own colour
  constants except through a token alias declared in its manifest.

## 9. Components and states [NORMATIVE]

Colours are tokens; geometry from §7; type from §3.

**Status bar** — retired by §36 (accepted 2026-09-26): there is no
full-width bar, no wordmark cell and no hint cell; the radio chip and the
clock are in the status cluster (§36.1) and the hint is in the app header.
What follows is the bar as it was. 56 px on `bg`, bottom `hairline` in `line` (this is the
FULL chrome of §30; the COMPACT chrome is the same bar at 32 px, and NONE is
its absence — which one a screen gets is decided there, by the shell). Four
cells left
→ right, separated by `hairline` rules in `line`, all caption style
(0.08 em): (1) wordmark "PocketOS" weight 500, padding 0 20 (the product name
is Doors since ADR-005: the wordmark text is "Doors", everything else in this
cell is unchanged); (2) hint cell,
`text_secondary`, flex 1, padding 0 16 — shows AP dot (`net_connected`, 8 px)
+ SSID when connected, else context text ("3 unread", "First boot"); (3)
radio cell, padding 0 10, containing the radio chip; (4) clock, padding 0 20.
The bar's outer ends also clear the panel's rounded corners: §21.1 (proposed).
Radio chip states: RX → `radio_rx` fill, `text_on_accent` glyph+label; TX →
`radio_tx` fill; OFF → `surface` fill, `text_secondary` glyph+label; NA
(service absent) → `surface` fill, `text_muted` dashed-ring glyph, label "—".

**App header** — 72 px, bottom `hairline`. Back slab 72 × 56 `surface`,
radius 6, chevron glyph in `accent_primary`. Title app-title style. Optional
right caption in `text_secondary` (context) or `accent_primary` (action,
e.g. "Clear all"). First-boot has no header; the wizard body starts under
the status bar.

**Panel** — §2. Titled variants carry the caption; the caption colour is
`text_secondary`, or `status_warn` for guard panels, or `status_error` for
error panels (with a 1.5 px `status_error` border).

**Key/value row** — 64 px, label body `text_secondary` left, value style
right, `surface_raised` 1 px divider between rows, none after the last.
Values truncate with ellipsis. Value colour may be `status_warn` for
warning states ("not running").

**Toggle** — off: `surface_raised` track, `text_secondary` knob left. On:
`accent_primary` track, `text_on_accent` knob right.

**Segmented control** — segments `surface` + `text_secondary` caption; the
selected segment `accent_primary` + `text_on_accent`, weight 500.

**Segmented meter** — 10 blocks (7 + 3 in the TX-power guard), 12 px tall
(20 in guard). On: `accent_primary` (or `text_primary` for non-radio
quantities such as brightness). Off: `surface_raised`. Over-limit blocks:
1.5 px `status_warn` outline, transparent fill.

**Spectrum** — 96 px tall, 24 bars, 4 px gap, ruled every 24 px in
`surface_raised`, baseline 1 px `line`. Idle bars `line`, bars above 60 %
`accent_primary`. Axis captions below in `text_secondary`.

**Track slider** — 2 px `line` track, filled portion `text_primary`, limit
tick 2 × 14 px `status_warn`.

**Primary button** — `accent_primary` fill, `text_on_accent` button label.
Pressed: 2 px `focus` outline plus fill mixed 15 % toward `text_on_accent`.
Disabled: `disabled_bg` fill, `disabled_fg` label.

**Secondary button** — `surface` fill, `hairline` `line` border,
`text_primary` label. Pressed: `surface_raised` + 2 px `focus` outline.

**Emphasis button** (crash notice "Restart now") — `text_primary` fill,
`text_on_accent` label.

**Inline action** — 44 px, 1.5 px `accent_primary` outline, `accent_primary`
button label.

**Notification item** — 44 px `surface` icon well, radius 6, glyph in
`accent_primary` (unread) or `text_secondary` (read); title row-title,
timestamp caption, body text `text_secondary`. Read items render the title
in `text_secondary`.

**Toast** — 64 px, `bg` fill, 1.5 px outline (`text_primary` neutral,
`status_error` error), 20 px inset from screen edges, 24 px from the
bottom (104 px when a primary button occupies the bottom), value/caption
text, action word right in `accent_primary`. Auto-dismiss 4 s; tap
dismisses.

**Empty state** — dashed `hairline` panel in `line`, centred 80 px `surface`
disc with a 1.5 px stroked glyph in `text_secondary`, caption below.

**Progress dots** (wizard) — 3 blocks 6 px tall, gap 4: done/current
`accent_primary`, upcoming `surface_raised`.

**Global pressed rule** — every tappable element shows the 2 px `focus`
outline while pressed, plus the fill change stated above. Focus (hardware
keys, future) reuses the same outline.

## 10. Screen specifications [NORMATIVE]

All screens: status bar (in the chrome §30 gives the screen: FULL in
portrait and on the launcher, COMPACT under an app in landscape), then
(except 10.4) header, then body with §7 spacing. Content strings shown are
sample data.

### 10.1 Settings
Header "Settings". Panels: **Network** (Wi-Fi with connected dot; Mesh;
Hotspot toggle), **Display** (Mode segmented control Normal/Outdoor/Night in
a 20/0/16 padded block with divider; Brightness 10-block meter in
`text_primary` + value), **Appearance** (row "Theme": three 10 × 20 px
swatch bars — `accent_primary`, `radio_tx`, `surface` with `line` border —
then theme name, then `accent_primary` chevron; navigates to 10.5),
**System** (Storage 2 px track + value; Battery; Firmware; Update with
inline action "Check now"), **About** (Device; Serial). Body scrolls if
needed.

### 10.2 Radio detail
Header "Radio", right caption "EU868 · LONG RANGE". Panels: **Link** (RSSI
hero-48 with 20 px unit; SNR value-32 right-aligned; 10-block meter;
spectrum; axis captions; RX row: 12 px top padding, `surface_raised` top
divider, RX glyph + "RX" in `radio_rx`, then details in `text_secondary`),
**Profile** (Frequency, Bandwidth, Spreading factor, Coding rate),
**Region guard · EU868** (caption in `status_warn`; TX power value with
" · limit 14" suffix in `status_warn`; 7 + 3 guard meter; Duty cycle value;
track slider with limit tick), validation line (ok dot, "VALID" in
`status_ok`, description), primary button "Apply profile" pinned to the
bottom. The reference shows an error toast above the button.

### 10.3 Notifications
Status bar hint "3 unread", radio OFF. Header "Notifications", right action
"Clear all". Error panel titled "POS-SUPERVISE · CRASH LOOP": title
app-title + timestamp; body text; meta block (`surface`, caption "NEXT
ATTEMPT" + value-24 countdown); paired buttons "Restart now" (emphasis) and
"View log" (secondary), 56 px. Panel **Today** with notification items.
Neutral toast at the bottom in the reference.

### 10.4 First boot / no service
Status bar hint "First boot", radio NA, clock "--:--" acceptable. No header.
Body top padding 40, gap 28: progress dots (2 of 3 done); caption "STEP 2
OF 3 · RADIO CHECK"; hero-40 title "Radio service not available"; body
text; empty-state panel 240 px "NO SIGNAL DATA"; panel **Service** (Unit;
State in `status_warn`; Last exit); bottom: primary "Retry" and secondary
"Continue without radio", gap 8.

### 10.5 Settings → Appearance → Theme
Header "Theme", right caption "SETTINGS · APPEARANCE". Body gap 12. Five
theme rows in §5 order, each 176 px, **drawn entirely in its own theme's
Normal-mode tokens** (not the current theme), so the list is a live
comparison:

- Left pane 232 px on that theme's `bg`, right `line` rule. Contents:
  28 px mini status bar (wordmark; RX and TX chips 16 px tall) with bottom
  rule; 12/10 padded column: mini panel (RSSI caption + 14 px value, 10-block
  meter 5 px tall), legend "● OK ● WARN ● ERR" in the three status colours,
  bottom-pinned 20 px `accent_primary` slab labelled "APPLY". Mini text uses
  the `mini` style (§3).
- Right pane on that theme's `surface`, padding 16/18: theme name
  (row-title 600), theme id (caption, not uppercase), 11-swatch strip (bg,
  surface, line, text_primary, accent_primary, accent_secondary, status_ok,
  status_warn, status_error, radio_rx, radio_tx; 14 px tall, gap 4, `line`
  border), footer: "● ACTIVE" in `accent_primary` when selected, else
  "TAP TO PREVIEW" in `text_muted`.
- Selected row: 2 px `focus` outline. Others: `hairline` `line` border.
- Bottom-pinned footer captions: "DISPLAY MODE · <mode>" left
  (`text_secondary`), "APPEARANCE › DISPLAY MODE" right (`accent_primary`,
  navigates to the Display mode setting). Display mode is not changed here.

## 11. Icons [NORMATIVE]

- Stroke icons, 1.5 px, geometric, square ends, no fills except the 4 px
  centre dot of the radio glyph. Drawn in the container's current colour.
- Sizes: 14 px inside chips and captions; 24 px grid for app icons; 28–32 px
  inside empty-state discs.
- Glyph set used on the reference screens: radio (ring + centre dot), radio
  NA (dashed ring), radio off (ring + diagonal), square (generic item),
  chevron left (back), chevron right (navigate), status dot (8 px filled).
- Back chevron in the reference is a text glyph; implement as an icon at
  24 px in `accent_primary`.
- The Doors brand mark is not an icon and these rules do not cover it: §19.
- The launcher's app icons, and their 32 px size on a tile, are §20
  (Amendment D).

## 12. Motion [NORMATIVE]

| Event | Motion | Timing |
| --- | --- | --- |
| LoRa TX | 1.5 px ring on the radio chip glyph expands 8 px and fades | 300 ms, linear |
| LoRa RX | same ring contracts into the glyph | 300 ms, linear |
| Connecting | radio chip fill alternates `surface` ↔ `surface_raised` | 1.5 s period, stepped |
| Error | 2 px horizontal shake of the toast/panel | 200 ms, once |
| App open / close | fade + 8 px slide | 150 ms, ease-out, no bounce |
| Press | outline appears | instant |
| Theme / mode change | none | instant |
| Meter / value change | none (stepped) | instant |

Motion never blocks input. Reduced-motion setting → all rows become instant
state changes.

## 13. Accessibility and contrast [NORMATIVE]

Targets against `bg` (WCAG 2 ratios), evaluated by the engine at build or
test time from `themes.json`:

- Normal and Outdoor: `text_primary` ≥ 7; `text_secondary` ≥ 4.5; every
  accent/status/radio colour ≥ 4.5; `text_on_accent` on filled slabs ≥ 4.5.
  All six themes pass (Normal minima: text 16.4, text_secondary 6.7,
  status_error 5.3, accent 7.8, on-accent 7.8; Outdoor minima: text 21,
  text_secondary 11.6, all others ≥ 6.8; the sixth theme, `doors`, is §32).
- Night: intentionally below AA for dark adaptation; `text_primary` ≥ 5,
  `text_secondary` ≥ 3, status/radio ≥ 2.8 (lowest: `status_error` 2.8–3.1,
  always paired with an outline and an "ERROR" label). `text_muted` ≈ 2.4
  (≈ 1.9 before §46.7) is permitted only for non-essential hints.
- `text_muted` ≥ 4.5 on `bg` in Normal in every theme (§46.7): it is read,
  even when what it says is not essential.
- Status differentiation: ok is green, warn is amber/orange/yellow, error is
  red, RX and TX are two distinct hues neither of which is green or red, in
  every theme and mode.
- Outdoor: no hairline under 2 px, no information in `text_muted`, body
  type 20 px.
- Touch: all controls ≥ 64 px in their primary dimension; row hit areas span
  the full row.

Per-token, per-mode numbers: `themes.json → themes.<id>.contrast`.

## 14. Caveats and open questions

- **C1 — touch target 72 → 64.** v0 stated a 72 px minimum. The approved
  screens use 64 px rows and buttons (and 56 px paired buttons inside
  panels). This document codifies 64. Confirm with field testing in gloves;
  if 72 is required, row height changes, layout otherwise identical.
- **C2 — mini font.** Theme-row miniatures are drawn at 9 px in the
  reference; implement with the 10 px mono size (§3) or omit the mini labels
  if 10 px is unavailable. The miniature is illustrative; its geometry may
  be approximated with primitives.
- **C3 — Night `status_error`.** 2.8–3.1 contrast. If night-time error
  visibility proves insufficient, raise the Night dim factor for `status_*`
  from 0.50 to 0.35 (a one-line rule change; regenerate `themes.json`).
- **C4 — Outdoor 20 px body.** The reference screens are drawn at 16 px
  body in all modes; Outdoor's 20 px default has not been laid out. Long
  row labels ("Spreading factor", "Continue without radio") must be checked.
- **C5 — Fonts.** IBM Plex Sans/Mono replace Montserrat; licence (OFL) and
  flash budget for 11 bitmap sizes to be confirmed.
- **C6 — `accent_secondary`** is defined and themed but unused on the five
  reference screens; keep it for two-series charts, do not invent uses.
- **C7 — Launcher tiles** (v0 component) were not re-drawn in the 1a + 1b
  language. Apply §2: hairline panel, `accent_primary` 24 px icon top-left,
  row-title label bottom-left, pressed = `surface_raised` + focus outline.
  Tile size 150 px, 2 columns, 20 px gutter unchanged. The icon's size and
  source: §20 (Amendment D; 32 px on a tile). Landscape columns: §21.3
  (proposed).
- **C8 — Text input / keyboard, dialog.** **CLOSED 2026-09-10 by Amendment
  A (§17)**, which specifies the text field, the focus model, the touch
  keyboard with its approved deviation DEV-1, and the dialog. Was: undesigned
  (v0 "missing" list), out of scope for v0.1.
- **C9 — Norwegian and other Latin-1 letters.** **CLOSED 2026-09-10 by the
  product owner.** For v0.0.8: æ, ø and å MUST be reachable from the symbol
  layer (§17.3); they MUST NOT be added to the primary QWERTY alpha layout;
  the alpha keys MUST NOT shrink below the DEV-1 geometry to make room; and
  long-press character or accent popups stay out of scope (§17.7). The
  fonts already carry `0xA0–0xFF`, so no glyph work follows from this. A
  future layout that wants them on the alpha layer needs a new deviation:
  twelve columns would mean about 43 px keys, which DEV-1 does not cover.

## 15. Reference material [REFERENCE]

`PocketOS Design System.dc.html`: sections 3a–3e = one theme each with
Settings, Radio detail, Notifications, First boot, Theme screen; 3f = `ice`
in Normal / Outdoor / Night using §6 rules. Every colour in the file is a
CSS variable bound to a token; the columns differ only in token values. The
DC's `--text2` is `text_secondary`, `--raised` is `surface_raised`, `--acc`
is `accent_primary`, `--inv` is `text_on_accent`.

Known deviations from normative text (intentional; text wins): back chevron
is a text character (§11); mini labels 9 px (C2); body stays 16 px in the
Outdoor column (C4).

## 16. Implementation checklist

1. Add IBM Plex Sans (16, 20, 24, 40, 48) and IBM Plex Mono (10, 14, 16,
   20, 24, 32) to `lv_conf.defaults`; remove Montserrat sizes no longer used.
2. Implement `pos_theme.c`: base token struct, `derive()` (§4), `outdoor()`
   and `night()` (§6), invariant check, `pos_theme_color()`.
3. Load the five Normal tables from `themes.json` (or a generated C table)
   and unit-test the derived/mode outputs against the JSON.
4. Shared LVGL styles per token role; `lv_obj_report_style_change` on
   switch; `POS_EVENT_THEME_CHANGED`.
5. Persistence: `theme`, `display_mode` keys; read before first frame;
   fallback `ice` + `normal` on any failure (`doors` + `normal` under §32).
6. Update components to §9: panel (hairline, radius 6, caption-in-rule),
   slab back button, status bar with four cells and chip states, key/value
   row 64, toggle, segmented control, segmented meter, spectrum, track
   slider, primary/secondary/emphasis/inline buttons, notification item,
   toast, empty state, progress dots, pressed outline.
7. Build screens 10.1–10.5; Theme rows rendered in their own theme's tokens.
8. Motion table §12 with reduced-motion switch.
9. Simulator screenshots of all five themes × Radio detail, plus `ice` ×
   three modes, compared against 3a–3f.
10. Contrast test over `themes.json` in CI per §13 thresholds.
11. Resolve caveats C1–C5 with hardware in hand.
12. Amendment A (§17): logical key layer and focus group, text field, touch
    keyboard, dialog. Approved for implementation 2026-09-10.
13. Amendment B (§18): the shell-owned system alert. Approved for
    implementation 2026-09-11.

---

## 17. Amendment A — text input, keyboard and dialogs [NORMATIVE]

**Approved 2026-09-10.** Closes C8, which left text input, the keyboard and
dialogs undesigned and out of scope for v0.1. Everything here is normative
and uses the same MUST / MUST NOT wording as the rest of the document.
Nothing in §1–§16 is renumbered; where this amendment extends an earlier
section it says so.

Scope: the primitives PocketNotes needs, and nothing more. §17.7 lists what
is deliberately still out of scope.

### 17.1 Text field

The single text-entry primitive, built on LVGL's text area. No custom text
engine.

**Geometry.** Single-line 64 tall, matching the list row and button height
of §7. Multi-line: minimum 3 body lines plus padding, growing into the space
its parent gives it. Both: full width of the parent, radius 6, 16 horizontal
padding, single-line text vertically centred.

**States.** Colours are §4 tokens; no literals.

| State | Fill | Border | Text |
| --- | --- | --- | --- |
| Normal | `surface` | `hairline` in `line` | `text_primary` |
| Focused | `surface` | `hairline` in `line`, plus the 2 px `focus` outline of §9 | `text_primary` |
| Disabled | `disabled_bg` | none | `disabled_fg`, no caret |
| Error | `surface` | 1.5 px `status_error` | `text_primary` |

The focused treatment is the global focus outline of §9 and MUST NOT be a
second, keyboard-only visual. The error state is optional per field; a field
with no invalid condition MUST NOT show it. When shown it MUST carry a
caption below the field in `status_error`, because §2 forbids colour from
carrying meaning alone.

**Placeholder.** `text_secondary`, body style, shown only while the field is
empty. It MUST NOT use `text_muted`: Outdoor forbids information in
`text_muted` (§13), and a placeholder says what the field is for. It
disappears on the first character, not on focus.

**Caret.** 2 px wide, `accent_primary`, full line height, blinking 500 ms on
/ 500 ms off. Under reduced motion (§12) it is solid and does not blink.
Drawn only in the focused state.

**Scrolling.** The field MUST keep the caret visible. Single-line scrolls
horizontally and never wraps. Multi-line wraps at the field width, scrolls
vertically, and never scrolls horizontally. A field's scrolling MUST NOT
propagate to the screen body: a body that overflows steals taps and drags
that roll more than 10 px, which is the defect PocketTimber's table screen
found on hardware and fixed by fitting exactly.

**Selection.** Whatever LVGL already provides, and nothing else. v0.0.8 adds
no selection gestures, no handles and no clipboard.

**Typography.** Body (16; 20 in Outdoor per §6). Screens hosting fields MUST
tolerate the 20 px body without truncation, as §3 already requires.

### 17.2 Focus

One focus model for every input source.

- The shell MUST own exactly one focus group. Every focusable element joins
  it: text fields, buttons, dialog actions.
- Exactly one element is focused at a time.
- The focus ring is the 2 px `focus` outline of §9. §9 already reserves that
  outline for "hardware keys, future"; this makes it concrete and adds no
  new treatment.
- A tap focuses the element tapped. A logical Next / Prev key moves focus in
  the order elements joined the group. Touch and keys MUST converge here:
  there MUST NOT be one focus notion for touch and another for keys.
- Opening the keyboard MUST NOT change focus. The focused field is the sink
  for the key stream; the keyboard is only a source.

### 17.3 Touch keyboard

A shell-owned sheet docked to the bottom of the screen, 568 wide. One
instance serves every app.

**Geometry.** 6 outer padding, so each row is 556 wide. Keys 52 × 64, gap 4
between keys, 8 between rows. Wide keys (Shift, Backspace, `?123`, Enter /
Done) are 80. Space fills the remainder of its row. Four rows plus padding
give a sheet **296 tall**, under a `hairline` top rule in `line`. On the
1232 panel that leaves 808 for the editor above it (1232 − 56 status bar −
72 header − 296).

| Row | Contents | Arithmetic |
| --- | --- | --- |
| 1 | 10 keys | 10×52 + 9×4 = 556 |
| 2 | 9 keys, centred | 9×52 + 8×4 = 500, inset 28 each side |
| 3 | Shift, 7 keys, Backspace | 80 + 7×52 + 80 + 8×4 = 556 |
| 4 | `?123`, Space, Enter / Done | 80 + 388 + 80 + 2×4 = 556 |

**Layers.** Two, and only two. **Alpha**: QWERTY, with Shift for capitals.
**Symbols** (`?123`): digits 1–0 on row 1, common punctuation and **æ ø å**
on rows 2–3, `ABC` to return.

The three Norwegian letters live on the symbol layer by the owner's ruling
of 2026-09-10 closing C9. They MUST NOT be added to the alpha layer, and the
alpha keys MUST NOT shrink below the DEV-1 geometry to make room for them: a
twelve-column row would mean about 43 px keys, which DEV-1 does not cover.
Shift applies to them as it does to any letter.

**Keys.**

- **Shift** has three states. Tap → next-character; tap again within the
  double-tap window → locked; tap again → off. Off is a normal key face.
  Next-character is `accent_primary` fill with a `text_on_accent` glyph.
  Locked is that fill plus a 2 px `text_on_accent` underline, so the two are
  distinguishable without relying on colour.
- **Backspace** MUST always be present and MUST never be disabled, including
  on an empty field, where it is simply inert. It repeats: after a 400 ms
  hold, every 60 ms. The repeat applies under reduced motion too — it is
  function, not decoration.
- **Space** inserts one space. No double-space-to-period.
- **Enter / Done** is the right key of row 4 and depends on the field. On a
  single-line field it is **Done**: it commits and dismisses the keyboard,
  and carries `accent_primary` fill with a `text_on_accent` label. On a
  multi-line field it is **Enter**, inserts a newline, and is drawn as a
  normal key; those screens dismiss from the app header instead (§17.6).
- No hide key. A single-line field has Done, a multi-line editor has the
  header action, and a third route to dismissal would be a third thing to
  explain.

**States.** Key face `surface`, label `text_primary`. Letter keys use the
row-title style (Sans 20); word keys (SHIFT, SPACE, DONE, `?123`, `ABC`) use
the button style (Mono 16, 500, uppercase, 0.1 em). Pressed follows the
global rule of §9 — the 2 px `focus` outline plus a fill change to
`surface_raised`. A disabled key is `disabled_bg` with a `disabled_fg`
label.

**Extension to §1.** §1 limits large filled bright areas to a named list.
That list gains exactly two items: the keyboard's Done key and an engaged
Shift. Both are at most 80 × 64, comparable to a status chip. Nothing else
on the keyboard is filled.

**DEV-1 — keyboard key width (approved deviation, 2026-09-10)**

§7 and §13 require a 64 px minimum touch target. Ten QWERTY columns cannot
meet it in 568 px: 64 px keys would need 676. Keys are therefore **52 wide
× 64 tall** — the minimum is met in height and missed in width only.

Approved on the reasoning that carried PocketFleet's deviation D1, and on
these conditions, all of which MUST hold:

- a mis-key is immediately visible in the field and immediately correctable;
- **Backspace is always available** and never disabled;
- no irreversible action is ever bound to a reduced-size key — every
  irreversible action stays a full-size control: a 64 px button, or a dialog
  action under §17.5;
- the deviation covers **keyboard keys only**. It MUST NOT be cited to
  shrink any other control. The global 64 px rule of §7 and §13 is otherwise
  unchanged.

This is the first DS-level deviation, distinct from app-level deviations
such as PocketFleet D1, which bind only their own app.

### 17.4 One logical input path

Normative, and the reason this amendment exists before any code.

- There MUST be exactly one logical key stream into the focused element. The
  touch keyboard of §17.3, the simulator's SDL keyboard and a future
  physical keyboard are **sources** feeding it, not alternative paths.
- Key identity is LVGL's: a printable character is its Unicode code point,
  everything else is an `LV_KEY_*` constant. No parallel vocabulary.
- That promise is about the **logical** stream. LVGL's device layer is not
  the same: `lv_indev_data_t.key` carries a printable character as its UTF-8
  *bytes* packed into the word, which agrees with the code point for ASCII
  and diverges above U+007F. Converting between the two is the input layer's
  job, at its boundary, so that nothing above it sees the packing. Anything
  that skips the layer and writes an LVGL key directly will be wrong for
  every character C9 put on the symbol layer.
- Apps MUST NOT bind to a touch-keyboard-specific API, MUST NOT read the
  keyboard widget, and MUST NOT branch on where a key came from. An app that
  behaves differently depending on the source is in breach of this section.
- The shell owns the keyboard, the group and the stream. An app sees a
  focused field and the characters that arrive in it.

The consequence is deliberate: adding the physical keyboard becomes a driver
pushing into an existing stream, not a second input design.

### 17.5 Dialogs

This codifies the pattern already shipped and validated on unit A in the
System app's restart and power-off confirmations (v0.0.7). It is not new.

A dialog asks about something the owner has just done. Something that
happens **to** them and cannot wait is a system alert (§18), which is a
different surface with different rules.

**Structure.** A panel (§9) holding a title in app-title style, body text in
`text_secondary` wrapped to the panel width with 12 above and 20 below, and
one row of exactly two buttons: 56 tall, gap 8, each taking half the width —
the paired-buttons geometry of §7.

**Cancel is first**, on the left, and is the safe action.

**Emphasis.** The accented button is the safe one whenever confirming is
irreversible or expensive to undo; otherwise the confirm carries the accent.
The other takes the secondary treatment. The shipped precedent is normative:
a restart undoes itself in about thirty-five seconds and the accent sits on
Restart; a power-off costs a walk to the bench and the accent sits on
Cancel. **A destructive delete follows the power-off case — Cancel is
accented.**

**No action before confirm.** Nothing is deleted, sent or destroyed when the
dialog opens. The action happens on the confirm press and at no other
moment. Dismissal by any other route MUST be equivalent to Cancel.

**Interaction with text entry.** When a dialog opens over a field:

1. the keyboard is dismissed;
2. focus moves into the dialog and lands on **Cancel**;
3. on Cancel, focus returns to the field it came from, and the keyboard is
   restored only if it was open;
4. on a destructive confirm, focus does not return — the field is gone.

### 17.6 PocketNotes implications

The primitives above are normative; how Notes arranges them is the app's.
This is the design guidance the MVP needs and no more.

- **Note list.** Rows at 64 (§7), full-row hit area. Title is the note's
  first line in row-title style, truncated with an ellipsis; timestamp in
  caption style, `text_secondary`. `surface_raised` dividers between rows,
  none after the last (§9).
- **Empty state.** The §9 empty state exactly: dashed `hairline` panel in
  `line`, centred 80 px `surface` disc with a 1.5 px stroked glyph in
  `text_secondary`, caption below.
- **Editor.** One multi-line text field (§17.1) filling the body above the
  keyboard. No formatting controls.
- **Keyboard presentation.** The editor opens with the field focused and the
  keyboard shown. **Done** is the app header's right action — §9 already
  allows a right caption in `accent_primary` for an action — and it
  dismisses the keyboard and saves. Leaving the app saves too: the v0.1
  lifecycle has no pause, so an app wanting continuity persists on change
  (ADR-002).
- **Delete.** A dialog under §17.5, destructive, Cancel accented.
- **Landscape.** §23.

### 17.7 Out of scope

Not designed here and not to be inferred from anything above: accented and
non-ASCII characters beyond what the two layers carry — which as of C9's
closure means æ ø å on the symbol layer and nothing further — a third
symbol page, word prediction, autocorrect, key preview popups, text
selection gestures, cut / copy / paste, undo and redo inside a field,
right-to-left text, CJK or any IME, landscape layout, haptics, a physical
keyboard driver, and — in Notes — search, folders, tags, formatting and
sync.

---

## 18. Amendment B — system alerts [NORMATIVE]

**Approved 2026-09-11.** Codifies the shell-level alert PocketClock's alarms
and countdown now use, so that the next thing with something urgent to say
uses it too rather than inventing a second one. Normative on the same terms
as the rest of this document. Nothing in §1–§17 is renumbered.

### 18.1 What a system alert is

A **system alert** is a single full-panel surface, owned by the shell, that
appears over whatever is on screen when a time-sensitive event happens.

- The shell MUST own it. It is built once, hidden, on the screen rather than
  inside any app — the same ownership as the touch keyboard (§17.4) — and is
  never rebuilt.
- An app or service MUST NOT build its own full-panel alert, and MUST NOT
  duplicate one the shell already shows. It raises an event; the shell draws
  it.
- It covers the whole panel, including the status bar, and it MUST swallow
  taps that land on it so nothing reaches what is underneath.
- It is neither a dialog (§17.5) nor a status-bar hint (§9). A dialog asks
  about something the owner just did; an alert reports something that
  happened to them.

### 18.2 When one may be raised

System alerts are for events that are **time-sensitive or high-priority**:
the owner needs to know now, and knowing later is worth less or worth
nothing.

- Anything that can wait for the owner to open the app MUST NOT raise one.
  It belongs in the app, or in the status-bar hint cell (§9).
- Anything that is merely a result, a completion or a piece of news MUST NOT
  raise one either. Interrupting is the cost of an alert, and it is only
  paid where the alternative is the owner missing the moment.

### 18.3 Content

An alert MUST say, in words, **what is alerting and why**.

- A title in hero-40 (§3) naming the event — what is happening, not the
  component that noticed it.
- A line below it identifying **which** one: the specific alarm, the
  duration that ran out, the condition that tripped. An alert that only
  names its category leaves the owner guessing which of several it was.
- Where the device cannot deliver the alert as expected, the alert MUST say
  so in caption style rather than let the owner infer it from silence.
- Colour MUST NOT carry any of this alone (§2). The words carry the meaning
  and the colours only reinforce it.
- As long as PocketOS has one source of alerts, the event name is enough to
  identify the source. The first alert from a **second** source MUST make
  the source unambiguous in the title.

### 18.4 Actions

- Exactly **one dominant acknowledgement action**. It carries the accent, it
  is the widest control in the row, and it is the last one — under the
  thumb. It is what the owner reached for the device to do.
- **At most one secondary action**, and only where it means something for
  that event. Snooze on an alarm means something; there is nothing to snooze
  on a countdown that has already finished, and the alert MUST NOT show a
  control that does nothing. It takes the secondary treatment (§9).
- Every action is a full 64 × 64 touch target (§7). DEV-1 relaxed that for
  keyboard keys only; an alert MUST NOT borrow it.
- **Nothing destructive or irreversible on the alert.** An alert is answered
  in a hurry, sometimes half awake. An action that deletes, sends or cannot
  be undone MUST go through a confirmation under §17.5 with its emphasis
  rules, and MUST NOT be reachable in one tap from the alert.

### 18.5 Interrupting, and coming back

- The keyboard MUST be dismissed when the alert takes the panel, as a dialog
  dismisses it (§17.5). Unlike a dialog it is **not** restored on
  acknowledgement: the alert is not a step in the task the owner was in the
  middle of, and putting the sheet back would imply it was.
- The app underneath MUST be left exactly as it was. An alert MUST NOT
  close, pause, destroy or navigate away from it, and MUST NOT change what
  it has on screen, in its fields or in its storage.
- Acknowledging MUST return to the interrupted context and nothing else: the
  alert goes away and reveals precisely what it covered. It MUST NOT
  navigate anywhere, not to the launcher and not to the app that raised it.
- Anything the alert changed that must survive a power cut MUST be written
  at the moment of acknowledgement, not left for the app to notice later.
- A view that was already on screen showing state the alert has changed MUST
  notice and redraw. The owner has just watched something happen; a list
  still showing the old answer is worse than one that was never open.

### 18.6 One at a time

- **One active system alert.** v0.0.8 has no stacking, no queue and no
  priority order between alerts, and MUST NOT gain one by accident: a second
  raiser while an alert is showing waits, and is shown only once the first
  is acknowledged.
- **Repeated polling MUST NOT produce duplicate alerts.** Whatever raises an
  alert is stepped on a tick, and every one of those ticks sees the same
  condition. The raiser MUST signal the **transition** into and out of the
  alerting state, never the state itself, and showing an alert that is
  already shown MUST do nothing.
- Acknowledgement MUST be final for that occurrence. The same condition,
  still true on the next tick, MUST NOT bring the alert back.

### 18.7 Motion and accessibility

- An alert MUST NOT depend on motion to be noticed. It has to work at a
  glance, standing still, for someone who has turned motion off.
- Any motion it does use MUST honour reduced motion (§12) and apply its end
  state immediately when reduced motion is on.
- Contrast, type and touch targets are §13, §3 and §7 as everywhere else. An
  alert has no licence to shrink a control because it is urgent.

### 18.8 v0.0.8 limits, and the first implementation

**First implementation:** `ui/shell/shell_alarm.c`, raised by the clock
runtime (`apps/clock/clock_runtime.c`) for PocketClock's alarms and
countdown. The pattern above is the contract; PocketClock is one client of
it and has no alert of its own.

Limits of this version, to be designed rather than inferred:

- **The alert was touch-only, and is not any more.** Its actions did not
  join the one focus group of §17.2 — a named exception to that section,
  taken because the sheet lives for the whole life of the shell and a hidden
  control in the group would be key-reachable from every screen in PocketOS.
  The consequence was that keys still reached whatever is behind the alert,
  which this section made a gate before a physical keyboard ships.

  **RESOLVED 2026-09-12**, commit `2afe7fe`. The requirement is met, and by a
  **different mechanism than the one prescribed above**, which is recorded
  here rather than quietly substituted. The actions still never join the one
  group: the §17.2 exception stands, for the reason it was taken. Instead the
  alert keeps a **private** focus group holding its own actions, and the key
  stream is redirected into that group for exactly as long as the alert is
  shown. Redirecting rather than filtering is deliberate — filtering would
  mean deciding, key by key, what an app may still see, and one wrong answer
  is a leak; a group that is not delivered to cannot receive anything.

  What the gate asked for is satisfied: focus starts on the dominant action
  (§18.4), Snooze joins and leaves the private group with its visibility so a
  timer alert cannot focus a control that is not on screen, acknowledgement
  restores the app's previous focus, and the touch keyboard is suppressed for
  as long as the alert holds the panel and is **not** restored afterwards
  (§18.5). Verified on hardware: `docs/hardware/KEYBOARD_BRINGUP_2026-09-10.md`
  §5.4.
- No stacking, queue or priority (§18.6), no alert history, no per-alert
  sound or haptics, no auto-dismiss after a timeout, and no alerts raised
  from outside the shell process.

## 19. Amendment C — the Doors brand mark [NORMATIVE]

**Accepted 2026-09-15** by the product owner, after the unit A hardware gate
(`docs/hardware/DOORS_GRAPHICS_GATE.md`). Brings the compact mark from the
Doors graphics package (ADR-005, `docs/design/brand/README.md`) into the UI in
one place. Normative on the same terms as the rest of this document. Nothing in
§1–§18 is renumbered.

### 19.1 What it is

- The **Doors mark** is the Threshold compact mark: one rectilinear
  silhouette, 20 × 24, 4 px stems, a 6 px threshold gap at the lower left.
  It is a brand mark, not an icon: §11's stroke rule does not apply, and it
  MUST NOT be redrawn as a stroke icon or used as an app icon.
- Its only source is the package's `brand/doors-mark.png`, converted without
  scaling into an A8 mask (`ui/pocketui/pos_brand_mark.c`, generated by
  `tools/design/gen_brand_mark.py`).
- It lights 264 px. It is not a large filled bright area under §1.

### 19.2 Colour

- It MUST be drawn in `accent_primary`, through the `POS_STYLE_BRAND_MARK`
  role, and never in a colour of its own. It follows theme and display-mode
  changes like text does (§8), Night dimming included.
- It carries no meaning of its own: the name "Doors" is always beside it
  (§2).

### 19.3 Size and place

- One size: 20 × 24, drawn 1:1.
- One place: the System app's identity row, before the name "Doors", with the
  §7 glyph-to-label gap of 8 px, centred in the 64 px row and starting at the
  panel's content edge. The row keeps the key/value row's geometry (§9); only
  the name moves right, by 28 px.
- Not in the status bar (the wordmark stays the `DOORS` caption, §9), the
  launcher or an app header. Any other placement, the 10 × 12 small mark, the
  primary lockup and the app icons each need an amendment of their own.
- Clear space: at least one stem width (4 px) on every side.

### 19.4 Motion

- None. The mark is static in every state, so reduced motion (§12) changes
  nothing about it.

### 19.5 Outside this document

- The boot splash U-Boot shows before Linux
  (`platforms/k230/rootfs_overlay/logo.xrgb`) is fixed artwork in the Ice &
  Ember colours on black. It is not themed and no token applies to it.

## 20. Amendment D — Doors app icons on the launcher [NORMATIVE]

**Accepted 2026-09-15** by the product owner, after the unit A visual gate
(`docs/hardware/DOORS_APP_ICONS_GATE.md`). Brings the app icons of the Doors
graphics packages (ADR-005, `docs/design/brand/README.md`) onto the launcher
tiles, the amendment §19.3 asks for. Normative on the same terms as the rest
of this document. Nothing in §1–§19 is renumbered.

### 20.1 What they are

- One icon for each of the launcher's eleven apps, named by app id: `radio`,
  `system`, `fleet`, `radar`, `timber`, `notes`, `clock`, `calendar`,
  `calculator`, `settings` and `wave`. Stroke icons drawn on a 24-unit grid,
  1.5-unit stroke, square caps, miter joins, one colour, no fill, no tile
  background; §11 describes them.
- Their only sources are the owner's packages: the ten first icons from the
  Threshold package (`doors-threshold/icons/png-32/<id>.png`), Wave from the
  icon extension (`doors-icon-extension/png-32/wave.png`). Each is converted
  without scaling into an A8 mask, the whole 32 × 32 canvas with its
  antialiasing (`ui/pocketui/pos_app_icons.c`, generated by
  `tools/design/gen_app_icons.py`).
- An icon comes only from the owner, in a package. None is drawn, adapted or
  approximated in code. The extension's icons for apps that do not exist yet
  are not launcher icons until those apps are.

### 20.2 Size

- On a launcher tile an app icon is drawn **32 × 32, 1:1**: the 24-unit master
  at 4/3, a 2 px stroke. For the launcher this replaces C7's "24 px icon";
  §11's 24 px grid stays the grid the icons are drawn on.
- Why 32: both packages supply `png-32` as the launcher size (the Threshold
  launcher mockup uses it; the extension's notes give the 2 px stroke at
  32 px); at 24 px the 1.5 px strokes cover almost no whole pixel (none in six
  of the eleven icons, at most 23 in the rest), so they would be soft on the
  panel; and 32 px is the cell the launcher's glyph icons occupied before, so
  the tile does not change.
- Icons in chips, captions or lists are not covered here.

### 20.3 Colour

- Drawn in `accent_primary`, through `POS_STYLE_APP_ICON`, never in a colour of
  its own: the accent the launcher's glyph icons already used. Theme and
  display-mode changes repaint the icons like text (§8), Night dimming
  included. No per-app colour.

### 20.4 Place

- C7's tile, unchanged: 150 px slab, 12 px inset, the icon at the inset's top
  left, the row-title label bottom-left, 2 columns, 20 px gutter; pressed =
  `surface_raised` + focus outline.
- The icon is not a touch target of its own and takes no focus: a tap anywhere
  on the tile, the icon included, opens the app.
- Launcher tiles only: not the status bar, an app header or a list.

### 20.5 A complete set

- Every launcher app has its icon; no launcher tile shows a glyph. A new app
  comes to the launcher with its icon from an owner package.

### 20.6 Motion

- None. The icons are static in every state, so reduced motion (§12) changes
  nothing about them.

## 21. Amendment E — safe area and orientation [ACCEPTED]

**ACCEPTED 2026-09-16** by the product owner after the unit A gate
(`docs/hardware/DOORS_DISPLAY_GEOMETRY_GATE.md`: PASS). Found on unit A: the
panel's rounded top corners cut the left of the status bar wordmark and the
last clock digit. Nothing in §1–§20 is renumbered.

The orientation Doors opens with is verified on the panel for every case of
§21.2's policy. A keyboard base attached or removed *while the board is
powered* changes the orientation by the same rule, and that path is verified in
the simulator and on the unit's own bus, but mating the connector live is not a
verified hardware operation and nothing in this amendment asks for it.

### 21.1 Safe area

- The platform describes the physical panel: native size, straight-edge
  strips that are not visible, and a square at each rounded corner that the
  corner may cut (`ui/pocketui/pos_display.h`). Layout uses the logical
  geometry derived from it for the orientation in force, never the screen's
  rectangle alone.
- A bar that lies along a screen edge from corner to corner - the status bar
  (§9) - keeps its own padding where that clears the corner squares and takes
  the corner inset where it does not. On the T-Display K230 the status bar's
  side padding becomes the corner square's side instead of 20 px; nothing
  else in it changes.
- Content that starts below the corner band keeps its geometry: the launcher
  (C7), app headers and bodies are unchanged in portrait.
- The corner squares are **30 px at every corner in portrait**, the vendor
  launcher's own status-bar side inset on this panel, with which every
  portrait layout since v0.0.10 was accepted on unit A. **In landscape the two
  TOP corners are 50 px** (the native left corners, §21.2) and the two bottom
  corners 30 px - owner decision 2026-09-23. The 50 comes from unit A's
  calibration with `POCKETOS_SAFE_CORNERS` on 2026-09-21: 45 px still cut the
  landscape status bar, 50 px was the smallest that passed, and §31 was
  accepted on the unit with it. That calibration is the device evidence; the
  built-in default (`platform.h`, applied by `shell_display_resolve` once the
  orientation is known) is confirmed on the device by the v0.0.11 release
  gate, not before. Until then it was one PROVISIONAL 30 px square at every
  corner in both orientations.

### 21.2 Orientation

- Orientation belongs to the system. Settings > Display > Rotation offers
  **Automatic**, **Portrait** and **Landscape**; apps never choose or change
  it and lay out in the body they are given. (An app may declare that it runs
  in portrait only, and the system then holds portrait while it is open:
  §53.)
- Portrait and Landscape are forced whatever the keyboard. Automatic is
  Landscape only when a keyboard is known to be present; absent or unknown is
  Portrait. A keyboard attached or removed while Doors runs changes the
  orientation in Automatic, and changes nothing in a forced mode.
- Landscape is one direction: the device turned a quarter turn clockwise from
  portrait (the portrait left edge at the top), the rotation the vendor
  launcher uses on this board with its keyboard.
- A change is applied by the system, not asked of the owner: the display is
  rotated when it is opened, so Doors opens it again - it restarts itself in
  place, in the same process, and comes back on the launcher. The screen is
  dark for that moment, Settings says so before it happens (§2), and the
  device itself is never restarted for it. A change settles first (about a
  second), so a mode tapped twice, or a base board finding its contacts, costs
  nothing. No animation: reduced motion (§12) changes nothing.
  (Accepted by the owner on 2026-12-15: an app whose work is only
  in memory - a PacketShark capture - may hold a change off while that work
  lasts, and says so on its own screen. The change is settled as above and
  waits; when the app lets go or closes it is applied once, and Doors comes
  back in the app open then, or on the launcher after Home. A change put
  back meanwhile is dropped. `ui/shell/app.h` `pocketos_shell_hold_turn`,
  `docs/apps/PACKETSHARK.md` §7.)
- Display and touch always turn together; the safe area turns with them
  (the portrait corners are the same physical corners in landscape).

### 21.3 Landscape layout

- Status bar: the same bar along the long edge, with the §21.1 insets - 56 px
  on the launcher, and under an app the chrome §30 resolves for it, which in
  landscape is COMPACT (32 px) unless the app declares otherwise.
- Launcher: the same tiles - 150 px high, 20 px gutters and padding, the §20
  icon, the row-title label - in as few columns as let every row fit without
  scrolling: six columns and two rows for eleven apps on 1232x512. Only the
  column count and so the tile width (182 px) differ from portrait.
- How an app is navigated in landscape - the header, the app's own row in
  the header, or no row at all - is §68 (accepted 2026-12-08).
- App bodies are not re-laid out: fixed-width content stays at its portrait
  width and the body scrolls vertically. An app that needs a landscape layout
  gets one in its own amendment. Calculator: §22. Notes: §23. Settings: §24.
  System: §25. Clock: §26. Calendar: §27. Fleet: §28. Radar: §29.

## 22. Amendment F — Calculator in landscape [ACCEPTED]

> **Amended by §66 (Amendment AW, Calculator 2.0, ACCEPTED 2026-12-04),** in §66
> below: this section stands; percent, the session history, the drawn number
> and the key styles are added there.

**ACCEPTED 2026-09-16** by the product owner, after the unit A gate
(`docs/hardware/CALCULATOR_LANDSCAPE_GATE.md`: PASS). Proposed the same day.
The acceptance rests on: the host validation (make test and every shell and
UI test in both orientations, the layout mutations caught); the remote
validation on unit A (the build installed with only the shell service
restarted, every key tapped through the touch device in portrait, landscape
and back, the panel captured and matching the simulator, rotation applied in
place, no fault); the owner's physical check of portrait, landscape and touch
in both; the owner's approval of the 10 px portrait keypad lift (§22.2); and
the unit's clean recovery from an unplanned, unclean reset during that check.
Normative on the same terms as the rest of this document. The first app given
its own landscape layout under §21.3. Nothing in §1–§21 is renumbered, and
nothing outside Calculator changes.

### 22.1 Two shapes, chosen from the body

- Calculator lays out in the body it is given (§21.2) and picks its shape
  from that body's size alone, never from the orientation: **tall** when the
  body is at least as tall as it is wide, **wide** otherwise - and wide only
  when the body is tall enough for five rows of 64 px keys (§7), so no key
  can ever come out under the touch minimum. The shape is chosen again
  whenever the body changes size; the calculation in progress is kept.
- **Tall** (portrait, 528 x 1060 on the reference panel) is the existing
  layout: the display above, the keypad at the foot, five rows of 128 px,
  keys 126 px wide, the display taking the rest.
- **Wide** (landscape, 1192 x 396): the display on the left and the keypad on
  the right, **sharing the width equally** with the §7 20 px gutter between
  them (586 px each), both the full height. The keypad keeps its 4 x 5 grid,
  the same nineteen keys in the same places, and its 8 px gaps; the five rows
  share the height (70 px each, keys 140 px wide). The display keeps its two
  right-aligned lines at its foot, and at 586 px is wider than in portrait, so
  every number that fits there fits here.
- Same styles, same glyphs, same `=` as the one primary button, no motion.
  Keys stay taller than the §7 minimum; they are no longer the 128 px of
  portrait, because the landscape body is only 396 px tall.

### 22.2 The foot clears the rounded corners

- The body's 20 px padding clears the straight edges but not the 30 px
  corner squares of §21.1 at the foot of the panel, into which the bottom row
  of keys (and, in wide, the display) would reach by 10 px. Calculator pads
  its own foot by however far a corner square reaches into its body, measured
  from the platform description (`pos_display.h`), so on a panel with square
  corners the pad is 0.
- The foot gives way rather than the sides, so the display and keypad stay in
  line with the header's Back button and the §7 body edges in both shapes.
- Consequence for portrait: the keypad sits 10 px higher and the display is
  10 px shorter (358 px); every key keeps its 126 x 128. With square corners
  the tall layout is the previous one to the pixel.

### 22.3 The pattern for the next app

What this amendment establishes for any app given a landscape layout later,
one app at a time. It is a way of working before it is shared code: nothing is
extracted until several apps demonstrably need the same thing. Twice now
something has been (§22.4), and both times as an implementation refactor that
changed no rule and no pixel.

- Choose the layout from the size of the body, not from the orientation; add
  the size limit below which the wide layout would break §7, and fall back to
  the portrait layout (which scrolls) under it.
- Build the objects once; one layout step sets flow, sizes and grid tracks,
  and runs again on the body's size change. No second set of widgets, no
  rebuild, no state lost.
- Keep portrait as it is; test that it is, pixel for pixel, on a panel with
  square corners.
- Anything that reaches the foot of the body takes the corner squares from
  the platform geometry, never a hard-coded inset (`pos_display_rect_insets()`,
  §23.4, reached through `pocketui_layout_begin()` since §22.4).
- Test both orientations on the laid-out objects: every control inside the
  body and the safe area, no overlaps, the touch minimum, text drawn whole in
  every display mode, and the body changing shape with the app open.

Notes (§23) is the second app under this pattern and adds to it in §23.4.

### 22.4 What the pattern has left behind in PocketUI

A record of what the eight responsive apps have turned out to share, and
where it now lives. Neither entry changes a rule of this document: both were
mechanical extractions of code that eight apps had already written the same
way, made after the eighth, and each was held to producing identical geometry
and pixel-identical simulator captures before and after.

- **The corner clearance of a box** — `pos_display_rect_insets()` in
  `pos_display.h`, extracted 2026-09-17 after Calculator and Notes had both
  written it. It is a pure function of a box and the platform geometry: no
  LVGL, no state, no memory of who asked. That is what lets the shell, the
  display backends, the widgets and the host tests share one definition of the
  safe area, and it is why it may not grow into anything else.
- **Whether a layout pass is needed at all** — `pocketui_layout_begin()` and
  `struct pocketui_layout_guard` in `pocketui.h`, extracted 2026-09-18 after
  all eight apps had written it. This is *PocketUI layout state*, not display
  geometry, and that is the whole reason it is in `pocketui.[ch]` and not in
  `pos_display.[ch]`: it holds LVGL types and it remembers the last pass.
  `pos_display` stays pure C and LVGL-free.

  The guard owns change detection and nothing else. It reads the frame's box,
  refuses a frame with no area yet, asks `pos_display_rect_insets()` what the
  panel leaves of it, and answers one question: is this box, with these
  insets, the one the last pass was chosen from? Everything an app does with
  the answer — the wide-or-tall decision and its size limits, padding, child
  sizing, scroll rules, widget creation, Settings' async reveal, System's
  rebuild, Fleet's and Radar's layout counters — stays in the app, where the
  amendments put it. It is a guard, not a layout framework, and it is not to
  become one.

  The eight now share one behaviour where six had a weaker one: the six older
  apps compared the box alone, and Fleet and Radar compared the box *and* the
  insets. The stricter form is the shared one. On this hardware that changes
  nothing that can be observed — the panel's corner geometry is fixed for the
  whole life of an app, because a change of orientation restarts the shell in
  place (§21.2) and every app is built again afterwards — so with the box
  unchanged the insets cannot have moved. It is stricter on paper and
  identical on the glass, which is why it needed no physical retest.

## 23. Amendment G — Notes in landscape [ACCEPTED]

**ACCEPTED 2026-09-17** by the product owner, after the unit A gate
(`docs/hardware/NOTES_LANDSCAPE_GATE.md`: PASS). Proposed 2026-09-16. The
acceptance rests on: the responsive-layout pattern of §22.3 reused - the shape
chosen from the body's size, the objects built once, the corner clearance
read from the platform; the owner's physical check of Notes in portrait and in
landscape, touch and typing included; the owner's approval of the 20 px
taller portrait editor field (§23.3); the rebase onto the shared multi-line
error-caption fix of `pocketui_text_field` and the Notes changes it needed,
with the error captions verified on the panel in portrait and landscape; the
state, persistence and rotation checks (a note open while the display turns
keeps its edit); and clean host validation (make test, every shell and UI
test, the layout mutations caught), riscv64 and DRM builds, and remote
regression on unit A. Normative on the same terms as the rest of this
document. The second app given its own landscape layout under §21.3, on the pattern of
§22.3, which it follows and extends (§23.4); it is not a second layout
system. Nothing in §1–§22 is renumbered, and nothing outside Notes changes:
not the shell, its keyboard, the rotation policy or any other app.

### 23.1 Two shapes, chosen from the body

- Notes lays its three screens - list, editor, delete confirmation - out in
  one frame that is exactly the body's content box, and shapes each from that
  box's size alone, never from the orientation: **wide** when the box is wider
  than tall and at least 836 px across, **tall** otherwise. The shape is
  chosen again whenever the box changes size, which in practice is the
  keyboard coming up or going down. The objects are built once; a change of
  shape moves only flow and sizes, so the open note, its caret, the focus and
  the keyboard are untouched.
- **Tall** (portrait: 528 x 1060, and 528 x 764 with the keyboard up) is the
  existing layout: rows over New note, Done and Delete over the field, the
  confirmation across the top.
- **Wide** (landscape: 1192 x 396, and 1192 x 100 with the keyboard up): the
  actions move into a **288 px rail on the right** and the content takes the
  rest of the width and the full height. New note sits at the top of the rail
  beside the rows (six rows in view instead of five); Done and Delete, side by
  side at 140 x 56, at the top of the rail beside the field; the confirmation
  keeps its **portrait width (528 px), centred**. Every control keeps its own
  height, so no body can bring one under the §7 minimum.
- The 836 px floor is the portrait body's 528 px, the §7 20 px gutter and the
  rail: in the wide shape a note is never narrower than in portrait.

### 23.2 Above the keyboard

- The shell takes the §17.3 sheet's 296 px off the content area across its
  full width (the shell's behaviour since v0.0.8, unchanged here), so in landscape the app has
  a 1192 x 100 px body while the keyboard is up. Under a row of Done and
  Delete that left the field 4 px; beside the rail it has all 100 px: four
  lines of body type in Normal, three in Outdoor.
- The field grows into its wrapper and an error caption takes its room from
  the field (§17.1, `pocketui_text_field`). The field's floor of three body
  lines, as `pocketui` computes it (the font's line height times 1.5: 94 px
  Normal, 117 px Outdoor), does not fit 100 px in Outdoor, nor in Normal
  together with a caption, and a floor the wrapper cannot hold pushes the
  caption out of sight and scrolls the caret into the part that is cut off.
  In the wide shape only, the field has no floor of its own: the whole
  wrapper, or all of it but the caption's room while an error is shown. The
  caption is always read; a failed save above the landscape keyboard shows
  three lines of the note in Normal and two and a half in Outdoor.
- The editor is shown, keyboard and caption in place, before the note goes
  into the field, so the field scrolls to the caret for the size it is seen
  at; and when an error caption first appears, the field is scrolled again for
  the size it has once the caption has its own, so the note is never left
  scrolled out of sight above it.

### 23.3 Consequences for portrait

- **The editor's field is 20 px taller** (228..915 above the keyboard, and it
  stops 20 px above the sheet as §7 intends, not 40). In the body's own flex
  flow LVGL 9.5 took a row gap from the editor screen for the hidden list
  screen before it; inside the gapless frame it has the full height.
- **The foot clears the rounded corners** exactly as §22.2: with 30 px corner
  squares a long list's New note sits 10 px higher (1138..1201), and the
  caption of a note shown read-only, with the keyboard down, ends at 1201. Above the
  keyboard, in the empty or short list and in the confirmation nothing reaches
  the foot and nothing moves.
- With square corners the list and the confirmation are the previous layout
  to the pixel; the editor differs only by the 20 px of field.

### 23.4 What Notes adds to the pattern

To §22.3, for the next app:

- **Height is what landscape lacks.** Where content and actions stack, put
  the actions beside the content in a rail rather than sharing the height out:
  controls keep their sizes, and the width guard (content never narrower than
  in portrait) replaces a height guard.
- **Design the keyboard-up body.** In landscape it is 100 px tall. Any
  per-control floor must be checked against it, with the error caption shown,
  and give way where it would cut off what it protects.
- **Lay a screen out before filling a scrolling control.** A text area
  scrolls to its caret for the size it has when the text is set.
- **Screens shown one at a time go in one gapless frame**, not straight into
  the body's flow, or LVGL takes a gap for every hidden one before the one on
  show.
- **Dialogs keep their portrait width** in the wide shape, centred.
- **Test with the keyboard up and with a screen hidden and shown again**, as
  well as with the display turned under the open app.
- **Shared code.** Notes needed Calculator's rule for how far the unsafe area
  reaches into a box, unchanged, and carries a copy of it. That rule - one
  pure function of a box and the platform geometry - is the one piece two apps
  now demonstrably share, and is proposed for PocketUI beside
  `pocketui_display_geometry()`. The shapes themselves are each app's own and
  are not candidates. The extraction is a separate, owner-approved change.
  *Done 2026-09-17, as an implementation refactor that changes no rule and no
  pixel:* the rule is `pos_display_rect_insets()` in `pos_display.h`, and
  Calculator and Notes call it with `pocketui_display_geometry()` instead of
  carrying copies. *And again 2026-09-18, on the same terms:* the guard that
  decides whether a layout pass is needed at all is
  `pocketui_layout_begin()`, and all eight responsive apps open with it
  (§22.4). The shapes themselves are still each app's own.

**Open for the shell, not decided here.** With a keyboard base attached,
Automatic is landscape (§21.2) and the touch sheet still comes up over half
the panel. Whether the sheet should stay down while a physical keyboard is
present, or reserve only its own 568 px footprint in landscape, is a shell
and §17.3 question for its own amendment.

## 24. Amendment H — Settings in landscape [ACCEPTED]

**ACCEPTED 2026-09-17** by the product owner, after the unit A gate
(`docs/hardware/SETTINGS_LANDSCAPE_GATE.md`: PASS). Proposed the same day.
The acceptance rests on: the responsive-layout pattern of §22.3 and §23.4
reused - the shape chosen from the body's size, a screen shaped when it is
built and again when the body changes size, the corner clearance read from the
platform; clean host validation (make test, every shell and UI test, portrait
pixel-identical to the previous layout with square corners, the layout
mutations caught) and riscv64 and DRM builds; the remote validation on unit A
(the build installed with only the shell service restarted, the panel matching
the simulator in both orientations, taps and drags injected through the Wi-Fi
switch, the independent columns, the passphrase sheet above the landscape
keyboard with its error caption, and the rotation modes); and the owner's
physical check of both orientations, touch, scrolling, typing and the error
caption on the panel. Normative on the same terms as the rest of this
document. The third app given its own landscape layout under §21.3, on the
pattern of §22.3 and §23.4, which it follows and extends (§24.4); it is not a
second layout system. Nothing in §1–§23 is renumbered, and nothing outside
Settings changes: not the shell, its keyboard, the rotation policy, PocketUI
or any other app.

### 24.1 Two shapes, chosen from the body

- Settings lays its two screens - the main screen and the network sheet - out
  in one frame that is exactly the body's content box, and shapes each from
  that box's size alone, never from the orientation: **wide** when the box is
  wider than tall and at least 1078 px across, **tall** otherwise. A screen is
  built when it is shown, as before, and shaped when it is built; a change of
  the box's size only shapes it again - flow, sizes and which box scrolls - so
  the values on show, the typed passphrase, the focus and the keyboard are
  untouched.
- **Tall** (portrait: 528 x 1060, and 528 x 764 with the keyboard up) is the
  existing layout: the Wi-Fi, Display and Appearance panels in one column with
  the §7 22 px panel gap, the body scrolling; the network sheet's text above
  its field and buttons.
- **Wide, main screen** (landscape: 1192 x 396): the panels in **two columns
  that share the width**, with the same 22 px gap between them (585 px each):
  Wi-Fi on the left, Display and Appearance on the right. **Each column
  scrolls on its own**, so the network list is scrolled without moving the
  display controls, and neither column is ever narrower than the portrait
  body.
- **Wide, network sheet** (1192 x 396, and 1192 x 100 with the keyboard up):
  one panel across the body in **two halves** with the §7 20 px gutter between
  them: the network described on the left (name, security, what joining
  means) and the field, SHOW and the buttons on the right, from the top of the
  panel. It is a form, not a §17.5 dialog, so §23.4's dialog rule (portrait
  width, centred) does not apply to it; §23.4's rail rule does - the actions go
  beside the content because height is what landscape lacks.
- The 1078 px floor is two portrait bodies and the panel gap: in the wide
  shape no panel, row, button row or field is narrower than in portrait. No
  control takes its size from the height, so no body can bring one under the
  §7 minimum.

### 24.2 Above the keyboard

- In landscape the shell leaves the app a 1192 x 100 px body while the
  keyboard is up (§23.2). Under the network's text, as in the tall shape, the
  field would open out of sight. Beside it, the field is at the top of the
  panel: it opens in view with the network's name beside it.
- **A field and its error caption are kept in view.** When an error caption
  appears under the field, or the body changes size while the sheet is open,
  the sheet scrolls just far enough for the field and its caption to be seen;
  where they already are, nothing moves. Every message the sheet shows today,
  netd's longest refusal included, fits one line across the landscape field in
  Normal and in Outdoor, so field and caption are seen together; a caption
  that ever took more room than is left would still be read whole, the field
  partly above it. SHOW and the buttons are one short scroll away; the
  keyboard's Done joins, as before.

### 24.3 Consequences for portrait

- **The foot clears the rounded corners** exactly as §22.2: the body scrolls,
  so panels pass its foot, and with 30 px corner squares the box they scroll in
  ends 10 px higher (1201). Unscrolled, the only pixels that change are that
  10 px strip; scrolled to the end, everything sits 10 px higher.
- With square corners every screen - the main screen, each network sheet,
  the error captions, Normal and Outdoor - is the previous layout to the
  pixel.

### 24.4 What Settings adds to the pattern

To §22.3 and §23.4, for the next app:

- **A scrolling screen of panels goes into columns in the wide shape, each
  column scrolling itself**, rather than one scroller holding a two-column
  grid: the columns are unequal in length, and a long list should scroll
  without taking the other column with it. Keep the portrait reading order
  down the first column, then the second.
- **Forms are not dialogs.** A screen with a field and actions follows the
  rail rule; only a §17.5 confirmation keeps its portrait width.
- **Keep the focused field and its caption in view**, when a caption appears
  and after the body changes size. The size change is learned in the middle
  of the layout pass, so the scroll waits until the pass has finished.
- **A screen that is rebuilt when shown is shaped when built**, as well as on
  a size change; nothing else about rebuilding needs to change.
- **Shared code.** Settings needed the corner clearance and called
  `pos_display_rect_insets()` unchanged. The shapes are its own. No new
  helper is proposed: the frame, the shape choice and the size handler are a
  few lines each app writes against its own objects. *Revised 2026-09-18:*
  one of those few lines turned out to be the same in all eight apps and is
  now `pocketui_layout_begin()` (§22.4); the frame, the shape choice, the
  size handler and the async reveal are still Settings' own.

## 25. Amendment I — System in landscape [ACCEPTED]

**ACCEPTED 2026-09-17** by the product owner, after the unit A gate
(`docs/hardware/SYSTEM_LANDSCAPE_GATE.md`: PASS). Proposed the same day, host
and simulator only, and rebased onto the accepted §24 before the gate. The
acceptance rests on: the responsive-layout pattern of §22.3, §23.4 and §24.4
reused - the arrangement chosen from the body's size, the screen arranged when
it is built and again when the body changes size, columns that each scroll
themselves, a confirmation at its portrait width, the corner clearance read
from the platform; clean host validation before and after the rebase (make
test, every shell and UI test, portrait pixel-identical to the previous layout
with square corners, the layout mutations caught) and riscv64 and DRM builds;
the rebased build installed on unit A with only the shell service restarted,
healthy, and System and Settings rendering on the panel; and the owner's
physical check of both orientations - the landscape screen designed rather
than stretched, the freshness line belonging to the whole screen, each column
scrolling naturally under a thumb, a drag started between two panels
included, both confirmations centred and cancelled, and portrait correct
before and after. Neither power action was confirmed on the unit. Normative on
the same terms as the rest of this document. The fourth app given its own
landscape layout under §21.3, after Settings (§24), on the pattern of §22.3,
§23.4 and §24.4, which it follows and extends (§25.3); it is not a second
layout system. Nothing in §1–§24 is renumbered, and nothing outside System
changes: not the shell, the rotation policy, PocketUI, sysd or any other app.

### 25.1 Two shapes, chosen from the body

- System lays its three screens - the live status screen, a confirmation
  (§17.5), and the panel a power action leaves - out in one frame that is
  exactly the body's content box, and arranges each from that box's size
  alone, never from the orientation: **wide** when the box is wider than tall
  and at least 1078 px across, **tall** otherwise. The 1078 px floor is two
  portrait bodies (528 px) and the §7 22 px panel gap, so no panel, row or
  button is narrower in the wide shape than in portrait. The screen is built
  as before - again whenever what it holds changes shape: a service appears
  or goes, the card row starts or stops disagreeing, a confirmation opens -
  and arranged when it is built; a change of the box's size only arranges it
  again (flow, sizes and which box scrolls), so the values on show, a
  confirmation that is open and a refused action's reason are untouched.
- **Tall** (portrait: 528 x 1060 on the reference panel) is the existing
  layout: the freshness line, then the vitals, storage, network, services,
  radio and identity panels and the Restart and Power off pair, one column
  with the §7 22 px panel gap, the body scrolling; a confirmation or the
  power-action panel across the top.
- **Wide, live** (landscape: 1192 x 396): the freshness line, and a refused
  action's reason while one is shown, **across the top**; below them the
  panels in **two columns that share the width**, 585 px each with the 22 px
  gap, **each scrolling on its own**, in portrait order down the first and
  then the second: the machine on the left (vitals, storage, network), and on
  the right what runs on it, what it is and what can be done (services,
  radio, identity, and Restart and Power off). The actions stay last, so they
  are still never under the thumb on arrival. The split keeps the two columns
  of similar length with unit A's content and with every row the screen can
  hold (six mounts, eight interfaces, twelve services).
- **Wide, a confirmation or the power-action panel**: the portrait width
  (528 px), **centred**, with the freshness line over it at the same width
  (§23.4). All of it is in view without scrolling in Normal and Outdoor, the
  power-off recovery sentence included; the body would scroll if it were not.
- Every control keeps its portrait size or grows: the paired buttons stay
  56 px tall (§7) and are 267-268 px wide in the wide shape (239 in portrait).
  No control takes its size from the height, so no body can bring one under
  the §7 minimum. Long values keep their portrait rule: cut short with an
  ellipsis inside their row, never onto a neighbour.
- There is no text field and no keyboard in System, so §23.2's keyboard-up
  body does not arise.

### 25.2 Consequences for portrait

- **The foot clears the rounded corners** exactly as §22.2: the body scrolls,
  so panels pass its foot, and with 30 px corner squares the box they scroll
  in ends 10 px higher (1201). Unscrolled, the only pixels that change are
  that 10 px strip; scrolled to the end, everything sits exactly 10 px higher.
  A confirmation and the power-action panel do not reach the foot and do not
  change. (Even with sysd not answering, the live screen is taller than the
  body and reaches it.)
- With square corners every screen - live, both confirmations, a refusal, both
  power-action panels, Normal and Outdoor, unscrolled and scrolled to the end
  - is the previous layout to the pixel.

### 25.3 What System adds to the pattern

To §22.3, §23.4 and §24.4, for the next app. The columns themselves are
§24.4's rule, which System follows.

- **What qualifies every value stays across the columns.** A line that says
  how far everything on the screen can be trusted - System's freshness line,
  and the reason an action was refused - goes above both columns in the wide
  shape and does not scroll with either, rather than into the first column
  where the second column's values would lose it.
- **A column that scrolls must be something a finger can press.** LVGL scrolls
  what the pressed object, or a parent of it, can scroll, and only a clickable
  object is found under a finger; a finger that lands in the 22 px gap between
  two panels has to land on the column, or the drag does nothing. Test a drag
  that starts in that gap.
- **Centre a fixed-width dialog by its track as well as its items.** In a
  column flow the one track is as wide as its widest item, so centring the
  items alone leaves the dialog at the left.
- **Test the width floor on both sides of it** - a body one pixel narrower
  than the wide shape needs, and one exactly as wide - not only the reference
  panel's two orientations.
- **Shared code.** System needed the corner clearance and calls
  `pos_display_rect_insets()` unchanged. The arrangement is its own. No new
  helper is proposed. *Revised 2026-09-18:* the corner clearance now reaches
  System through `pocketui_layout_begin()`, the guard all eight responsive
  apps share (§22.4); the rebuild and the arrangement are still its own.

## 26. Amendment J — Clock in landscape [ACCEPTED]

> **Amended by §67 (Amendment AX, Clock 2.0, ACCEPTED 2026-12-04),** in §67
> below: this section's rules stand; the faces, the alarm list, the alert's
> look and its sound are added there.

**ACCEPTED 2026-09-17** by the product owner, after the unit A gate
(`docs/hardware/CLOCK_LANDSCAPE_GATE.md`: PASS). Proposed the same day, host
and simulator only, written against §23 and rebased onto the accepted §24 and
§25 before the gate. The acceptance rests on: the responsive-layout pattern of
§22.3, §23.4, §24.4 and §25.3 reused - the shape chosen from the body's size,
the objects built once and shaped again when the body changes size, halves
that each scroll themselves, a confirmation at its portrait width, the corner
clearance read from the platform; clean host validation before and after the
rebase (make test, every shell and UI test, portrait identical to the previous
layout with square corners, the layout mutations caught, the display turned
under the open app with nothing lost or made twice) and riscv64 and DRM
builds; the rebased build installed on unit A with only the shell service
restarted, healthy, and Clock and Settings rendering on the panel; and the
owner's physical check of both orientations - portrait as before, an alarm
added and deleted through its confirmation; landscape designed rather than
stretched, nothing cut by the rounded corners, the face large and readable,
the alarm list dragged, the stopwatch and the countdown run, the label field,
Cancel and Add in view above the keyboard, an alarm added and deleted through
the centred confirmation; and portrait correct again in Automatic. Normative
on the same terms as the rest of this document. The fifth app given its own
landscape layout under §21.3, after Settings (§24) and System (§25), on the
pattern of §22.3, §23.4, §24.4 and §25.3, which it follows and extends
(§26.4); it is not a second layout system. Nothing in §1–§25 is renumbered,
and nothing outside Clock changes: not the shell, its keyboard, the alarm
alert (§18), the rotation policy, PocketUI or any other app.

### 26.1 Two shapes, chosen from the body

- Clock lays its three screens - the tabbed main screen, the new-alarm form
  and the delete confirmation (§17.5) - out in one frame that is exactly the
  body's content box, and shapes each from that box's size alone, never from
  the orientation: **wide** when the box, less the corner clearance of
  §22.2, is wider than tall and at least **1076 px** across, **tall**
  otherwise. 1076 px is two portrait bodies (528 px) and the §7 20 px
  gutter, so nothing is narrower in the wide shape than in portrait. The
  shape is chosen again whenever the box changes size. The objects are built
  once; a change of shape moves only flow, sizes and which box scrolls, so
  the time on show, a running stopwatch and its laps, a running countdown, a
  half-made alarm, its typed label, caret and focus, the keyboard and an
  open confirmation are untouched, and nothing is written.
- **Tall** (portrait: 528 x 1060, and 528 x 764 with the keyboard up) is the
  existing layout: the four tabs over one pane; the form's time, Hour,
  Minute, Repeat, label field and Cancel | Add down the body; the
  confirmation across its top.
- **Wide, main screen** (landscape: 1192 x 396): the tabs stay **across the
  top**. Under them the pane's content goes into **two halves of the width**
  with the 20 px gutter (586 px each), both the full height, **each scrolling
  on its own**:
  - Clock: with a time to show, the face takes **both halves** and the full
    height. Without one, the face and the
    "Time not set" explanation share the width, each as tall as it needs.
  - Alarm: the time-not-set notice when shown, then the alarms, on the left;
    Add alarm or the eight-alarms notice, then what an alarm can and cannot
    do, on the right.
  - Watch: the running time **fills the left half**; Start | Lap and the laps
    on the right, the laps growing to the foot and scrolling themselves.
  - Timer: the countdown **fills the left half**; the minute and second
    steppers, then Start | Cancel, on the right.
- **Wide, new alarm** (1192 x 396, and 1192 x 100 with the keyboard up): the
  **label field across the top**, with **Cancel and Add beside it in a
  288 px rail** at 140 x 56 each (§23.1's rail); under them the time **in the
  left half, as tall as Hour, Minute and Repeat** stacked in the right half
  (232 px). The form scrolls. This departs from the portrait order on
  purpose (§26.2).
- **Wide, confirmation**: the portrait width (528 px), **centred** (§23.4).
- Every control keeps its portrait size: tabs and steppers 64 px tall,
  paired buttons 56 px, rows 64 px. No control takes its size from the
  height, so no body can bring one under the §7 minimum. A long label keeps
  its portrait rule: cut short with an ellipsis inside its row.

### 26.2 Above the keyboard

- In landscape the shell leaves the app a 1192 x 100 px body while the
  keyboard is up (§23.2). Portrait's order - the time first, the label and
  the actions last - would put the field, the reason a label was refused
  and Add out of sight under a 100 px window onto the time. In the wide shape
  the form therefore begins with them: the field at the top of the body,
  Cancel and Add beside it, and the refusal's one line of caption under the
  field - 64 + 8 + 21 px in Normal, 64 + 8 + 26 px in Outdoor, inside 100.
  The time is a drag away.
- A label refused with the form part-way scrolled brings the form back to
  its top, so the reason is read. A new form opens at its top.
- The keyboard's Done still does nothing in Clock (KNOWN_ISSUES); with Add
  beside the field it is no further away in landscape than in portrait.

### 26.3 Consequences for portrait

- **The foot clears the rounded corners** exactly as §22.2. With 30 px corner
  squares the clock face, which grows to the foot when it has a time to show,
  and the laps, which grow to it, end 10 px higher (1201). Every other
  portrait screen - the tabs, the alarm list, the form with the keyboard down
  and up, the refusal, the confirmation, the running countdown - does not
  reach the foot and does not move.
- With square corners every screen is the previous layout to the pixel; the
  objects that group items for the wide shape draw nothing, take no finger
  and never scroll in the tall shape.

### 26.4 What Clock adds to the pattern

To §22.3, §23.4, §24.4 and §25.3, for the next app.

- **Tabs stay where they are; the pane under them is what goes side by
  side.** A tabbed screen keeps its tab row across the top in the wide shape.
- **A big number fills its half.** Where a pane is one large value and what
  acts on it, the value takes the first half at the full height and the
  controls go beside it; when there is nothing to act on beside it (the clock
  face with a time), the value takes both halves.
- **In the wide shape, a form begins with what the keyboard is up for.** When
  a screen's field is typed into, the field, its caption and the actions that
  finish the form go at the top - the actions in §23.1's rail beside the
  field - even where that departs from the portrait reading order, because
  the landscape keyboard leaves 100 px. The rest of the form follows and
  scrolls.
- **Grouping boxes are invisible in the tall shape.** A box that exists only
  so that items can go side by side draws nothing, is not pressed and does
  not scroll in the tall shape, so portrait keeps its pixels and its touch
  behaviour; in the wide shape it scrolls and can be pressed (§25.3), so a
  drag that starts between two items scrolls it. Test that it is reset - not
  scrollable, scrolled to its top - after the display turns back.
- **Test a wide body that is taller than it is wide**, as well as the width
  floor on both sides (§25.3).
- **Shared code.** Clock needed the corner clearance and calls
  `pos_display_rect_insets()` unchanged. The shapes are its own. No new helper
  is proposed. *Revised 2026-09-18:* the corner clearance now reaches Clock
  through `pocketui_layout_begin()`, the guard all eight responsive apps share
  (§22.4); the shapes are still its own.

**Open, not decided here.** On the unit a change of orientation restarts the
shell in place (§21.2). The one clock runtime is the shell's, so a running
stopwatch, a running countdown and any snooze - none of which is stored, by
design - end with it, while alarms, which are stored, do not. With Automatic
that includes attaching or removing a keyboard base. Whether an orientation
change should carry the runtime's running state across is a shell question;
this amendment changes nothing about it.

## 27. Amendment K — Calendar in landscape [ACCEPTED]

> **Amended by §65 (Amendment AV, Calendar 2.0, ACCEPTED 2026-12-04),** in §65
> below: this section's rules stand, its measures (27.2) are superseded there.

**ACCEPTED 2026-09-17** by the product owner, after the unit A gate
(`docs/hardware/CALENDAR_LANDSCAPE_GATE.md`: PASS). Proposed the same day,
host and simulator only, written against §23 and rebased onto the accepted
§24, §25 and §26 before the gate. The acceptance rests on: the
responsive-layout pattern of §22.3, §23.4, §24.4, §25.3 and §26.4 reused - the
shape chosen from the body's size, the objects built once and shaped again
when the body changes size, the corner clearance read from the platform; clean
host validation before and after the rebase (make test, every shell and UI
test, portrait identical to the previous layout in every simulator capture,
the layout mutations caught, the display turned under the open app with
nothing lost or made twice) and riscv64 and DRM builds; the rebased build
installed on unit A with only the shell service restarted, healthy, writing
nothing, and Calendar rendering on the panel in both orientations; and the
owner's physical check, which he ruled PASS twice, **including the landscape
day cells of §27.2, the question the gate was for**. Not everything the batch
asked was exercised on the unit: Outdoor in landscape was not entered, and
portrait was on screen for five seconds, so both rest on the host and
simulator evidence and on the owner's ruling (the gate sheet records this).
Normative on the same terms as the rest of this document. The sixth app given
its own landscape layout under §21.3, after
Clock (§26), on the pattern of §22.3, §23.4, §24.4, §25.3 and §26.4, which it
follows and extends (§27.4); it is not a second layout system. Nothing in
§1–§26 is renumbered, and nothing outside Calendar changes: not the shell,
PocketUI, the rotation policy or any other app.

### 27.1 Two shapes, chosen from the body

- Calendar lays its one screen out in a frame that is exactly the body's
  content box and shapes it from that box's size alone, never from the
  orientation: **wide** when the box, less the corner clearance of §22.2, is
  wider than tall, at least **1076 px** across and at least **384 px** tall;
  **tall** otherwise. 1076 px is two portrait bodies (528 px) and the §7 20 px
  gutter, so neither half is narrower than portrait; 384 px is six weeks of
  56 px cells (§27.2) under 24 px weekday headings, 4 px apart. The shape is
  chosen again whenever the box changes size. The objects are built once; a
  change of shape moves only tracks, sizes and which box scrolls, so the month
  on screen, the selected day, today's mark, the "Date not set" notice and
  whether Today can be pressed are untouched, and nothing is written.
- **Tall** (portrait: 528 x 1060) is the existing layout: previous, the month
  and next in a 64 px row; the weekday headings (32 px) and six weeks of 72 px
  cells, 4 px apart across and 8 px down; the panel with the notice and the
  date in words; Today (64 px); 20 px apart. Under either wide floor the tall
  layout is kept whole and scrolls.
- **Wide** (landscape: 1192 x 396, 1192 x 386 above the reference panel's
  corners): **the month in the first half of the width** (586 px) at the full
  height - 24 px headings over the six weeks, which share the height, cells
  4 px apart both ways. **The second half** (586 px, past the 20 px gutter) is
  the portrait column without the month, in portrait order: the row of
  previous, the month and next at the top (72 x 64 slabs); **Today at the
  foot**, full width of the half, level with the last week; and the **panel
  between them**, as tall as that leaves (218 px above the reference panel's
  corners). The panel's tallest content - the notice and a picked day in
  Outdoor type - measures 201 px; should it ever say more, the panel scrolls
  itself. Every day of every month is on screen at once, and nothing else
  scrolls.
- Same styles, the same today mark (accent number, dot beneath), the same
  selected outline, the same disabled Today, no motion.

### 27.2 Day cells in the wide shape

- The landscape body is too short for the portrait cells: six weeks of 64 px
  cells and their 5 gaps need 404 px before any heading, in a 386 px body.
  The choice is between cells under 64 px tall and a month that is never
  wholly on screen. This amendment proposes the first: **in the wide shape a
  day is at least 64 px wide and at least 56 px tall** - wider than tall
  (about 80 x 56 on the reference panel, and 80 x 58 with square corners),
  the height §7 gives paired buttons and segmented controls, larger in area
  than 64 x 64.
- It rests on what a day is: tapping one only selects it, the selection is
  shown at once in the grid and in words, and another tap corrects it. No
  irreversible action is on a day. The arrows and Today keep 72 x 64 and
  64 px.
- It is **not** DEV-1 (§17.3) and does not cite it: DEV-1 is keyboard keys
  only and narrower than 64 px; this is a day cell, at least 64 px across, in
  the wide shape only. Portrait keeps its 72 px squares.
- **The owner's physical check accepted it** on unit A, 2026-09-17: thumb
  taps across the month in landscape select the day meant. Had they missed,
  the alternative was 64 px weeks in a month that scrolls in its half, which
  no other rule here depends on.

### 27.3 Consequences for portrait

- None visible. Nothing in portrait reaches the foot of the body, so the
  corner clearance moves nothing: with square corners and with the reference
  panel's 30 px corners every portrait screen is the previous layout to the
  pixel (56 of 56 simulator captures, Normal and Outdoor).
- The body no longer scrolls in the fallback: the frame does, when a box too
  short for the tall layout is given, as the body did.

### 27.4 What Calendar adds to the pattern

To §22.3, §23.4, §24.4, §25.3 and §26.4, for the next app.

- **A fixed grid of targets that loses height shares it.** Where a screen's
  content is a grid whose count cannot change (a month is always six weeks),
  and landscape is too short for it at portrait size, let its rows share the
  height and its cells go wide rather than cut or scroll it - down to a
  stated floor that is itself a proposed touch size, with the shape falling
  back to tall below it. Test both sides of that floor, as §25.3 asks of the
  width floor.
- **Move the tallest item beside the rest, and keep the rest in portrait
  order.** When one item is most of a portrait column, it takes the first
  half; the others stay in their order in the second half, the stretchy one
  taking the room between the fixed ones.
- **Measure the tallest text before rearranging.** The panel's worst case
  wraps differently at the half's width than in portrait; size a stretched
  panel against its tallest content in Outdoor type as laid out, not as
  estimated.
- **One grid can hold both shapes.** A frame laid out as one LVGL grid - one
  column in the tall shape, two in the wide, with the tall item spanning the
  rows beside it - needs no grouping boxes and no second tree; the tall
  shape's tracks give the portrait positions to the pixel.
- **Shared code.** Calendar needed the corner clearance and calls
  `pos_display_rect_insets()` unchanged. The shapes are its own. No new helper
  is proposed. *Revised 2026-09-18:* the corner clearance now reaches Calendar
  through `pocketui_layout_begin()`, the guard all eight responsive apps share
  (§22.4); the shapes are still its own.

**Open, not decided here.** The selected outline is drawn outside its cell
(§7) and the week's row clips it, so a selected day shows the outline on its
sides only, and a selected Monday on its right only; the same in portrait since
v0.0.9. On the unit a change of orientation restarts the shell in place
(§21.2) and comes back on the launcher; Calendar, opened again, lands on today,
so a picked day does not survive the turn - nothing is stored, by design.
Neither is changed here.

## 28. Amendment L — Fleet in landscape [ACCEPTED]

**ACCEPTED 2026-09-18** by the product owner, after the unit A gate
(`docs/hardware/FLEET_LANDSCAPE_GATE.md`: PASS). Proposed the same day and
reworked twice before he passed it, each time on his ruling: first the
arrangement, because normal play required scrolling, which §28.6 now forbids
outright; then the board itself, because a 34 x 34 cell was too small under a
thumb. Both rulings were right and neither was a matter a test could have
settled. The acceptance rests on: the
responsive-layout pattern of §22.3, §23.4, §24.4, §25.3, §26.4 and §27.4
reused — the shape chosen from the body's size, the objects built once and
shaped again when the body changes size, the corner clearance read from the
platform; clean host validation (make test, every shell and UI test, Deploy,
Battle and Result in portrait pixel-identical to v0.0.10 below the status bar,
every cell of the board hit at its centre and its four corners at three board
sizes, the layout mutations caught) and riscv64 and DRM builds; and the build
installed on unit A with only the shell service restarted, healthy, playing
matches out in portrait and in landscape with taps, drags and button presses
injected into the touch device; and **the owner's physical check, which he
ruled PASS** — on the two questions the gate was for, the 51 x 34 cell with
the two ways of aiming (§28.2) and whether the whole no-scroll screen reads at
a glance. Normative on the same terms as the rest of this document. The
seventh app given its own landscape layout under §21.3, after Calendar
(§27); it is not a second layout system. Nothing in §1–§27 is renumbered, and
nothing outside Fleet changes: not the shell, PocketUI, the rotation policy or
any other app.

**The rule this amendment is built round** is §28.6: *normal landscape Battle
gameplay fits in one viewport and requires no scrolling.* That is not a
consequence of the layout — it is the constraint the layout is derived from, it
is what the body's scarce height is spent on in §28.3, and it is held by a test
that plays whole matches out across the page and measures the screen after
every turn, in both type sizes and with both corner shapes.

**What the owner was asked to decide** was §28.2: a landscape board cell of
**51 x 34 px**, and with it the two ways of aiming that mean no square has to
be hit exactly. A 34 px row was tried first and rejected as too small for a
thumb; the answer is not a bigger row - §28.2 shows that ten rows in this body
can never exceed 38 px - but a cell that grows on the axis with room, and an
aim that does not depend on landing on it. **He has had a thumb on it and
ruled PASS**, so §28.2 is settled and no longer provisional.

### 28.1 Two shapes, chosen from the body

- Fleet lays its four screens out in a frame that is exactly the body's content
  box and shapes them from that box's size alone, never from the orientation:
  **wide** when the box is wider than tall, when a labelled board fits it at no
  finer than **32 px** a cell, and when what is left across it after the board
  and a §7 gutter is at least **two 280 px columns** — a column that can hold a
  64 px action and a wrapped line of text; **tall** otherwise. The shape is
  chosen again whenever the box changes size, and only then.
- The board is square and its side is what the box's height can hold: ten
  cells, nine 2 px gaps and the 24 px gutter the A–J and 1–10 captions take. A
  taller box does not grow the board past the tall shape's 48 px; it gives the
  room to what is said about the board instead.
- **Tall** (portrait: 528 x 1060) is the v0.0.10 layout unchanged: each screen
  a single column, the boards at 48 px cells, the frame scrolling what does not
  fit. **Wide** (landscape: 1192 x 386 once the foot has cleared the rounded
  corners) puts the board at the left and everything said about it beside it.
- The objects are built once. A change of shape turns boxes, moves sizes and
  changes the boards' cell size; it creates and deletes nothing, so a match in
  progress — the crosshair, the turn, both boards, the fleet as placed, and an
  opponent's reply still being paced out — is untouched by it.
- Whatever the shape, the frame pads its foot by however far the panel's
  rounded corner squares reach into it, measured with the one platform rule
  (§22.2, §23.4), never worked out in the app.

### 28.2 The board across the page, and the cell it draws

**A row can never be more than 38 px in this shape, so the design does not ask
for a precise touch.** That is the whole of §28.2 in one line; the rest is why,
and what is done instead.

#### The arithmetic, which is not negotiable

The board is ten rows of square-cornered cells with a caption gutter, so its
height is `24 + 10h + 9×2`. The body across the page is 386 px once the foot
has cleared the rounded corners, which gives `h ≤ 34.4`. Spending the gutter
and the gaps as well - losing the A–J and 1–10 labels the readout's "F6" is
read against - would buy 38. **The 48 px of deviation D1 would need a 522 px
body**, which the wide shape does not have and cannot be given: the shell's
status bar, the app header and the body's own padding are not the app's to
take, and nothing may be scrolled (§28.6). No arrangement of anything else on
the screen changes this by a pixel.

#### What is done about it

- **The cell grows on the axis that has room.** The board takes a third of the
  width and 810 px are left over, so once the wide shape is taken the board
  spreads into whatever the two columns beside it can spare, up to **half as
  wide again as it is tall** and never less than square. On this panel that is
  **51 x 34** - half as much again in area as the square 34, and wider than
  the 48 px the tall shape draws. Past 3:2 a board of ten by ten stops reading
  as a board, so that is the cap.
- **Aiming does not depend on hitting a cell.** A press reports the square
  under it, and so does every moment of a drag, so the player lands anywhere on
  the 552 x 382 board and slides, reading the square's name off the readout
  beside it. The aim is corrected by watching, not by hitting.
- **And it can be done without touching the board at all.** Four one-square
  nudges stand in the readout panel, each a full 64 px target. With no
  crosshair the first press starts in the middle, so every square is within
  five presses. This is what makes deviation D1's premise true at this size:
  D1 permits a small target because a mis-aim is *correctable*, and a
  correction that is as hard as the original aim is not a correction.
- **Nothing about this commits a shot.** FIRE is still the only thing that
  fires, still the full §7 size, and still armed only on a square that has not
  been fired at.

#### What is unchanged

- **The mapping is exact on both axes.** One stored width and one stored
  height drive the drawing and the hit test alike, so a cell can never be drawn
  at one size and hit at another; a point maps to exactly one cell; the 2 px
  gap after a cell belongs to that cell; and the caption gutter and everything
  outside the board aim at nothing. This is tested at 48 x 48, 52 x 35 and
  51 x 34, at the centre and at all four corners of all 100 cells.
- **Deploy draws the same board, cell for cell.** A fleet is placed on the
  squares the shots are later aimed at; the two screens may not disagree about
  where a square is.
- Below 32 px a row the wide shape is refused and the tall stack is kept whole
  and scrolled, as the body did before this layout existed.

### 28.3 What stands beside the board

- **Battle.** The board at the left, taking the body's whole height. Beside it,
  in the order a turn is played: **TARGET**, the readout — the square aimed at,
  the enemy fleet, what firing would do, and what the last exchange did — then
  **YOUR WATERS**, your own board at the same 20 px cells it has down the page,
  and then **FIRE across the foot of both of them**, 790 x 95, its foot level
  with the board's.
  - The two panels are each **exactly as tall as what they hold**, and are
    given the same height as each other so that they close on the same line.
    Your own board is the taller content and sets that height; the readout,
    which has the fewer pixels of content and the more words, takes the width.
  - **Nothing is stretched to the foot of the body.** A panel that ends where
    its neighbour ends reads as a panel; one that ends at the edge of the body
    reads as a view that has been cut off, whether or not it can be scrolled.
    The room the panels leave is spent on FIRE rather than left as a gap.
  - The board is the largest object on the screen by area and your own waters
    the smallest of the three; the readout is the widest because it is the only
    one holding lines of text. Weight follows priority, not symmetry.
  - Two objects move between the shapes rather than being built twice: FIRE,
    which is at the foot of the readout column down the page and across the
    whole region over here; and the log line, which reports the exchange just
    played and so belongs beside the readout, where there is room for it.
  - The readout panel also carries **the four one-square nudges** (§28.2), at
    its foot, nearest FIRE: what is aimed at, what firing would do, what the
    last exchange did, and then the controls. The panel's slack goes to the
    log line, so the nudges come to rest on the panel's content edge whatever
    the text above them does - a control a thumb can learn the position of,
    rather than one that moves when a line wraps. They are shown only in the
    wide shape; a hidden child takes no room in a flex layout, so portrait is
    untouched by them.
- **Deploy.** The board at the left, YOUR FLEET beside it, and the placement
  controls beyond: TURN, AUTO and CLEAR across the top of that column, the
  refusal line taking the slack, and CONFIRM DEPLOYMENT at its foot.
- **Command.** The four panels in three columns — the choice, the fleet, the
  terms — with a foot row under them carrying the ways on: RESUME, when there
  is a match to resume, and DEPLOY FLEET, each a third of the body wide and at
  the end of the row. A column that cannot show all of its panels scrolls
  (§24.1, §25.1, §26.1); the ways on are never in a column, so neither can be
  the thing that has been scrolled out of sight.
- **Result.** The outcome over everything, the two accounts of it side by side
  in halves, and the two ways on side by side under them.

### 28.4 Consequences for portrait

- Deploy, Battle and Result are pixel-identical to v0.0.10 below the status
  bar, in Normal and in Outdoor, with 30 px and with square corners — with one
  measured exception: in **Outdoor**, Battle's bottom panel border comes to
  rest **6 px higher**, which is the foot clearance below doing its work, seen
  at the one type size where the stack happens to end within those rows.
- Command's stack starts **9 px lower**. A panel's caption straddles its top
  border and so is drawn above the panel; the frame now clips at the body's
  content box, where before the shell's body clipped at its own outer edge and
  the caption of the first panel was drawn into the body's padding. The nine
  pixels are that caption's rise, given to it inside the frame.
- The foot of a scrolled stack stops **10 px higher**, which is the corner
  clearance doing its work: where the last panel used to come to rest in the
  bottom corner squares, it now clears them. While a stack is being scrolled,
  content still passes through that band, as scrolled content does.
- Nothing else in portrait moves, and no portrait cell, button or behaviour
  changes. Portrait Battle still scrolls, as it has since v0.0.10: 528 px of
  width cannot hold a 48 px board and everything said about it on one screen,
  and the tall shape is the one deviation D1 was approved for.

### 28.5 What Fleet adds to the pattern

To §22.3, §23.4, §24.4, §25.3, §26.4 and §27.4, for the next app.

- **A custom-drawn viewport should own its geometry and be resizable in
  place.** Where a screen is built round one custom-drawn object, give that
  object the smallest possible setter for its size and let the drawing and the
  hit test read the one size it stores. Then a change of shape is a resize, not
  a rebuild, and there is no way for the picture and the touch target to
  disagree. Put the arithmetic that turns a size into that geometry in the
  object's own module, so a layout asks it for a size rather than working one
  out from the gutters and the gaps itself.
- **When a target cannot be made big enough, stop asking for a precise
  touch.** Some shapes simply have less room than a finger needs, and no
  arrangement of the rest of the screen changes it - work the limit out and
  write it down rather than shaving pixels towards it. Then grow the target on
  whichever axis does have room, and add a way to reach the thing that asks no
  precision at all: a drag that reports what is under the finger the whole
  way, and a set of one-step controls at full size. A small target is only
  acceptable while a mis-aim is genuinely correctable, and a correction that
  is as hard as the original aim is not one.
- **A deviation follows its interaction, not its number.** Where a landscape
  layout makes an already-deviating target smaller, say plainly what the
  deviation rested on and show that it still holds. A number alone decides
  nothing; the interaction — here, that a tap is reversible and a separate
  64 px action commits — is what was approved.
- **Test the whole target, not its centre.** A dense grid is worth hitting at
  all four corners of every cell, in the gaps between cells, in the caption
  gutter and just outside the board, at every size the layout can produce. That
  is what turns "the mapping is right" from a claim into a test.
- **A transparent container clips too.** LVGL clips a child to its parent's box
  grown by the parent's own extra draw size, so a caption that straddles a
  panel's top border is cut by every grouping box it is nested in, not only by
  the one that paints. A box that paints nothing should say so; where something
  must clip — the frame, or a column made to scroll — the layout gives the
  caption its room instead.
- **An action must not live in a column that scrolls.** Put the ways on a foot
  row of their own. Moving one button between a panel and that row across a
  change of shape is a move, not a rebuild, and is preferable to leaving the
  button below a fold.
- **A panel stretched to the edge of the body reads as a view that has been cut
  off.** Filling a column with a panel is the obvious thing to do with room
  left over, and it is the wrong thing: the eye takes a border that coincides
  with the edge of the body as the edge of a viewport, and the screen reads as
  though it continues past it. Size a panel to what it holds, line its foot up
  with its neighbour's, and spend what is left on the action instead. See
  §28.6.
- **Shared code.** Fleet needed the corner clearance and calls
  `pos_display_rect_insets()` unchanged. The shapes, the boxes and the board's
  resize are its own. No new platform helper is proposed here — but see the
  note below. *Revised 2026-09-18:* Fleet's stricter guard — box *and* insets,
  behind an explicit valid flag — is the one all eight responsive apps now
  share, as `pocketui_layout_begin()` (§22.4). Fleet's layout counter stays in
  Fleet and still counts exactly the passes that were needed; the shapes, the
  boxes and the board's resize are still its own.

### 28.6 Normal landscape Battle gameplay fits in one viewport and requires no scrolling

This is the rule. It is written as a sentence because it is a promise to the
player, not a property of one arrangement of boxes.

- **What "normal gameplay" means here**, exactly: seeing the whole target
  board, every square of it; seeing the square currently aimed at and what
  firing on it would do; seeing what the last exchange did; seeing your own
  waters and how much of your fleet is left; knowing whose turn it is and what
  state the game is in; and reaching FIRE. None of these may require the player
  to change a scroll offset, in either direction. Whose turn it is is the one
  of those that is not on the screen at all: it is in the status bar, above the
  body and unscrollable by construction (§9), and the test holds the app to
  keeping it current for exactly that reason.
- **The screen is laid out to fit, not scrolled to fit.** Across the page the
  Battle root is not a scroller, nothing under it is a scroller, and nothing it
  holds has been scrolled. Where content would not fit, the layout is what
  gives — a smaller own board, a shorter panel — never a scrollbar.
  `tests/fleet_lint.sh` refuses a Battle screen that turns scrolling on or
  scrolls anything into view.
- **It is held through whole matches, not at the moment of building.** The two
  things on this screen whose height depends on what they say — the note under
  the readout and the line reporting the exchange — only grow once a game is
  under way, which is exactly when the player cannot afford a fold.
  `tests/fleet_app_test.c` plays a match out across the page and, after every
  single turn, checks that nothing can be scrolled, that nothing has been
  scrolled, and that no object on the screen lies outside the body: four times
  over, in Normal and in Outdoor type, with the unit's corners and with square
  ones.
- **Deploy may scroll; Battle may not.** Setting a fleet out is a workflow with
  an end, done once, and its roster genuinely wants the room. A turn of Battle
  is the thing the game is, taken sixty times a match.
- **For the next app.** Where a screen is a loop the player repeats, fitting it
  on the display is a requirement to derive the layout from, not a result to
  check afterwards — and it is worth a named test and a lint rule, because
  nothing else stops the fold coming back the next time something is added.

**Settled by the owner's hand, not by a test.** Whether a 51 x 34 cell, a drag
that reports what is under the finger, and four one-square nudges together
make aiming comfortable under a thumb - and whether the whole no-scroll Battle
screen reads naturally at a glance - were the two things only the panel and a
hand could answer. Both were ruled **PASS** on 2026-09-18, on build `0dd9ee1`.
A 34 x 34 cell was tried first and rejected as too small, which is what §28.2
is written around. §28.6 is not one of them: that a turn fits and is
never scrolled is measured, on the host after every turn of four played-out
matches and on unit A by drags that move nothing. On the unit a change of orientation restarts the shell in place
(§21.2) and comes back on the launcher, so Fleet is never open while the
display turns; the match survives because it is stored after every resolved
turn and offered again, which is verified on unit A, while the relayout under
an open app stays host evidence. Seven apps now carry the same size-change
guard and two now carry a custom-drawn viewport with a resize setter; whether
either is worth a shared helper is worth asking once Radar has landed, and is
not proposed here.
## 29. Amendment M — Radar in landscape [ACCEPTED]

**ACCEPTED 2026-09-18** by the product owner, after the unit A gate
(`docs/hardware/RADAR_LANDSCAPE_GATE.md`: PASS on all three questions).
Proposed the same day, developed independently of Fleet's §28 and numbered so
the two would not collide, then rebased onto the master Fleet made and
revalidated whole. The acceptance rests on: the
responsive-layout pattern of §22.3 through §28.5 reused — the shape chosen
from the body's size, the objects built once and shaped again when the body
changes size, the corner clearance read from the platform; clean host
validation (make test, every shell and UI test, **both screens in portrait
pixel-identical to v0.0.10 below the status bar in all 24 simulator
captures**, the scope's pixel round trip run at both sizes, the layout
mutations caught) and riscv64 and DRM builds; and the build installed on
unit A with only the shell service restarted, healthy, with a run played in
both orientations through taps injected into the touch device; and **the
owner's physical check, which he ruled PASS** on all three of the questions
the gate was for - the scope's readability, targeting with a thumb, and the
balance of scope-left against information-right. Normative on the same terms
as the rest of this document. The eighth app given its own landscape layout
under §21.3, after Fleet (§28); it is not a second layout system. Nothing in
§1–§28 is renumbered, and nothing outside Radar changes.

**What is different about this app** is that it costs something per frame.
PocketRadar repaints a custom-drawn scope twenty times a second while a run is
on, and that is the whole of its frame cost (`docs/KNOWN_ISSUES.md`, hardware
verification H1, still unmeasured on the K230). A landscape layout therefore
has to be shown not to have made it worse. §29.2 is how.

### 29.1 Two shapes, chosen from the body

- Radar lays its two screens out in a frame that is exactly the body's content
  box and shapes them from that box's size alone, never from the orientation:
  **wide** when the box is wider than tall, when the scope would be at least
  **240 px**, and when what is left across it after the scope and a §7 gutter
  is at least **360 px** — a region that can hold two cards abreast and a
  64 px action under them; **tall** otherwise. The shape is chosen again
  whenever the box changes size, and only then.
- The scope is square and its side is what the box's height can hold, **never
  more than the 520 px it has down the page** (§29.2).
- **Tall** (portrait: 528 x 1060) is the v0.0.10 layout unchanged: the numbers
  that persist, the scope, the contact being worked, the action. **Wide**
  (landscape: 1192 x 386 once the foot has cleared the rounded corners) puts
  the scope at the left, the two cards abreast beside it, and ENGAGE across
  the whole foot of that region — it is hit often and in a hurry, and a wide
  target is what the room is for.
- The objects are built once. A change of shape turns boxes, moves sizes and
  resizes the scope; it creates and deletes nothing, so a run in progress —
  its contacts, its score, its level, its selection — is untouched by it. The
  scope object itself is **moved** between the card column and the screen,
  because down the page it belongs between the numbers and the contact card
  and across the page it belongs before both; moving is not rebuilding, and
  the pattern is §28.5's.
- Whatever the shape, the frame pads its foot by however far the panel's
  rounded corner squares reach into it, measured with the one platform rule
  (§22.2, §23.4).

### 29.2 The wide shape may not cost more per tick

This is normative, and it is the reason the scope is capped rather than simply
fitted:

- **The scope across the page is never larger than the scope down it.** On the
  reference panel it is 386 px against 520, which is 55 % of the pixels; a
  taller body does not grow it past 520. So a tick invalidates fewer pixels in
  the wide shape than in the tall one, never more, whatever body it is given.
- **The layout runs only when the body's box or its safe-area insets change.**
  It never runs on a tick. The run's clock steps the engine, drains its events
  and invalidates the scope; it sizes, moves and reshapes nothing.
- **The numbers are still written only when the value behind them changes.**
  The `seen_*` comparison of v0.0.9 is untouched by this layout.

All three are measured rather than asserted: over a hundred ticks of a running
scan the scope is drawn 200 times, the numbers 10 and the contact card 0, and
the layout is not worked out once.

### 29.3 The figures on the Result screen

Five Design System rows are taller than a landscape body. Across the page the
figures therefore stand in **two columns inside their own card** — three and
two — with the divider under the third dropped, because in a column it would
be a line into the gutter beside it. Down the page they are the one column
they have always been, divider and all. A results screen is the last place
anything should have to be scrolled to.

### 29.4 Consequences for portrait

**None.** Both screens are pixel-identical to v0.0.10 below the status bar, in
Normal and in Outdoor, with 30 px and with square corners, in all 24 simulator
captures. Radar's cards carry no caption on their top border, and its stack
already fits the body, so neither the caption headroom nor the foot clearance
of §28.4 moves anything here.

### 29.5 What Radar adds to the pattern

To §22.3 through §28.5, for whoever comes next.

- **Where a layout costs something per frame, cap it rather than fit it.** A
  viewport that is repainted continuously should be given a ceiling equal to
  what it costs in the shape that already exists, so that no body can make it
  dearer. A floor keeps it usable; the ceiling is what keeps it affordable.
  Then say so in a test that measures, not one that asserts.
- **Count the draws.** A draw-event counter on each thing on the screen, over
  a hundred ticks, turns "only the scope is repainted" from a design intention
  into a number. It costs a few lines and it is the only way to catch a
  layout that quietly starts invalidating a parent.
- **A fixed list that will not fit goes into columns inside its own card**,
  not into a scroll, when the screen exists to report it. Drop the divider
  that a column turns into a line to nowhere.
- **A tolerance derived from a geometry must be derived in the test too.** The
  scope's round trip carries range in pixels of radius, so the same absolute
  error is a larger share of the range on a smaller scope; a fixed tolerance
  passed at one size and failed at the other for no reason but arithmetic.
- **Shared code.** Radar needed the corner clearance and calls
  `pos_display_rect_insets()` unchanged. The shapes, the boxes and the scope's
  resize are its own. *Revised 2026-09-18:* Radar's guard — box *and* insets,
  behind an explicit valid flag — is, with Fleet's, the one all eight
  responsive apps now share, as `pocketui_layout_begin()` (§22.4). Radar's
  layout counter stays in Radar, so §29.2's "never on a tick" is still checked
  against the app's own number; the shapes, the boxes and the scope's resize
  are still its own.

**Open, not decided here.** Whether the landscape scope is comfortably
readable, whether selecting and engaging contacts is comfortable with a real
thumb, and whether the scope and the right-hand region are in the right
balance are the three things only the panel and a hand can answer. H1 — the
frame cost on the K230 — remains unmeasured; this amendment does not close it,
it only makes the wide shape cheaper than the shape H1 was written about. On
the unit a change of orientation restarts the shell in place (§21.2) and comes
back on the launcher, so Radar is never open while the display turns, and
PocketRadar has no resume: a run is abandoned by a turn, as it is by leaving
the app, which is v0.1 behaviour and not changed here.

## 30. Amendment N — Status chrome policy [ACCEPTED]

> §36 (accepted 2026-09-26) retires the FULL and COMPACT bars described
> here: the policy stays (a screen shows status unless its app declares
> NONE, §30.2, §30.8), the bars do not. This section is what v0.1.0
> shipped.

**ACCEPTED 2026-09-23** by the owner, on the v0.0.11 RC1 unit A gate
(`docs/hardware/V0.0.11_RELEASE_SMOKE.md`), which is what §30.7 below asked of the device
only in part: see that sheet for the items it covered and the ones it did
not. Stage 1 only; stages 2 and later are not part of the acceptance.
**Proposed 2026-09-21**, and implemented on master the same day as stage 1
(§30.4) for validation on unit A. It becomes normative on the same terms as
the rest of this document when the owner accepts it after that gate; until
then the implementation is what is described here and nothing else. Nothing
in §1–§29 is renumbered. §7, §9, §10 and §21.3 point here where they said
the status bar is 56 px.

**Why.** The 56 px status bar is 4.5 % of the height in portrait and 10 % in
landscape, where it sits above a 72 px header and 44 px of body padding and
leaves 396 px of body on a 568 px panel - 100 px with the keyboard up.
Landscape is what §21–§29 were written to make usable, and this is the
cheapest pixel in it.

### 30.1 The three chromes

- **FULL** — the status bar of §7 and §9: 56 px, four cells, the bottom
  hairline, the §21.1 insets. Unchanged.
- **COMPACT** — the same bar at 32 px: the same four cells in the same order,
  the same caption type, the same insets and hairline. Nothing is dropped and
  nothing moves horizontally. Only the height changes, and with it the radio
  chip: 24 px tall (36 in FULL), the 14 px caption centred in it by 5 px of
  vertical padding; the §7 chip style itself is not changed. (§32.4,
  accepted: 26 px, and in FULL too its text centred by the line height of
  the font it is drawn in - the 24 px chip clipped `RX`.) 32 was more than
  the 30 px corner squares of §21.1 when this was written. Since the
  landscape top corners became 50 px (§21.1, 2026-09-23) it is not: the
  first 18 px of what sits under a COMPACT bar lie in the corner band, and
  the headers do not inset for it. Unit A showed nothing of an app header cut
  under COMPACT with 50 px corners (the §31 gate ran with them as a bench
  override, the v0.0.11 RC1 gate with them as the default); a header that
  reached further into the corner would need the §21.1 inset.
- **NONE** — no bar. The bar's objects exist and keep being written (clock,
  chip, hint), so the §9 hint API and the radio poll are unchanged, but
  nothing of it is drawn and the content area starts at the top edge. An app
  header directly under the top edge then runs corner to corner and takes the
  §21.1 bar insets exactly as the bar does: on the T-Display K230 its side
  padding becomes 30 px. Defined here; the fullscreen apps of §30.8 use it.

### 30.2 Who decides

- **The shell owns the chrome**: its lifecycle, its height, and everything
  that follows from the height - the content area, the launcher's column
  count, the keyboard reserve. All of it is derived from the chrome in force,
  in one place (`ui/shell/chrome.h`), never from a constant.
- **An app declares; it does not manipulate.** `struct pocketos_app` carries
  one field, `chrome`: DEFAULT (the shell's choice for the orientation),
  FULL, COMPACT or NONE. The shell resolves it against the orientation
  *before* the app is created, so the body an app is created in is its final
  one and its first layout pass is its only one. An app never reads the
  bar's height and never sets it; it lays out in the body it is given, as
  §21.3 already requires. Changing a screen's chrome must never require an
  app to know a pixel of it.
- **The launcher is FULL in every orientation.** Home is where the wordmark,
  the clock and the radio chip belong, and the §21.3 grid was chosen for the
  height below a 56 px bar. Coming home from any app restores it.
- **The chrome is invisible to an app.** The hint, the clock and the radio
  poll continue under every chrome. An app that writes a hint under NONE is
  not wrong, it is merely not seen - which is why an app that relies on the
  hint (Fleet's turn, Radar's run state, Timber's play state, Wave's MIC ON)
  must not declare NONE until that text has a place of its own in its body.

### 30.3 Resolution

| Screen | Portrait | Landscape |
| --- | --- | --- |
| Launcher | FULL | FULL |
| App declaring DEFAULT | FULL | COMPACT |
| App declaring FULL | FULL | FULL |
| App declaring COMPACT | FULL (stage 1, §30.4) | COMPACT |
| App declaring NONE | NONE (stage 2, §30.8; FULL in stage 1) | NONE |

### 30.4 Staged rollout

The portrait column above is a rollout stage, not an architectural rule: it
is the state of the implementation, and each stage is lifted by its own
change and its own gate.

- **Stage 1 (this amendment).** Portrait is FULL for every screen whatever an
  app declares, so every portrait screen is pixel-identical to v0.0.10.
  Landscape is COMPACT by default. One app declares: **Fleet declares FULL**,
  because the wide shape of §28 was constructed for the 386 px body under the
  56 px bar and does not hold at the 410 px under a 32 px one - the cell
  grows to 36, the board widens to 54 across, the readout column loses 30 px,
  the four one-square nudges fall to 60 px (under the 64 px minimum of §7),
  and in Outdoor the log line overflows the column by 10 px at turn 37 of a
  match, which §28.6 forbids. All of it measured in `tests/fleet_app_test.c`
  before this stage shipped. Fleet's stage 2 change re-derives §28 for the
  taller body at the same time as it moves the COMMAND hint into its own
  body; until then Fleet keeps the bar it was validated under. No app is NONE.
  The infrastructure for NONE is complete and exercised in the simulator,
  and no screen on the panel uses it.
- **Stage 2.** After unit A has validated stage 1 (§30.7): apps opt into NONE
  in landscape, one per change, each first moving whatever it wrote to the
  hint into its own body. Notes, Fleet, Radar, Timber, in that order of need.
  (As built, §30.8: six apps at once, in both orientations, with the hint
  carried by the header rather than by each body.)
- **Stage 3.** COMPACT and NONE in portrait are evaluated on the panel. The
  stage 1 portrait rule is one line in `chrome_resolve()` and one group of
  checks in `tests/chrome_test.c`.
- The 72 px app header is not part of this amendment. It is the larger cost
  in landscape - RIFT spends 240 px of chrome before its first message - and
  is the next thing to bring under the same policy.

### 30.5 What it buys

Body frame below all chrome and padding, landscape 1232x568:

| Chrome | Frame | Above the keyboard |
| --- | --- | --- |
| FULL | 396 | 100 |
| COMPACT | 420 | 124 |
| NONE | 452 | 156 |

Portrait is unchanged: 1060 and 764.

### 30.6 Validation on the host

`tests/chrome_test` (make test): the resolver in both orientations and on the
launcher, the three heights, the content box under each chrome with and
without the keyboard, and that hiding the keyboard gives the box back to
exactly the foot under every chrome - no dead strip. `tests/chrome_shell_test.sh`:
the running simulator in both orientations - FULL at home and under every
app in portrait, COMPACT under every app in landscape and drawn so, FULL
again on coming home, open/close/reopen over IPC, the radio poll seeing a
radiod that starts under COMPACT, a hint drawn in the compact bar, and NONE
through the simulator's test hook with the header's back slab moved clear of
the corner. Every app test builds its frame from the same resolver, so an
app is tested under the bar the shell gives it.

### 30.7 Unit A gate (before stage 2)

The build's identity stated first. Both orientations: the launcher unchanged
in both; every app but Fleet in landscape under the 32 px bar with the
wordmark, the chip and the clock readable and clear of the corners, and the
app's header straight under the hairline; Fleet in landscape under the 56 px
bar it declares, its Battle screen exactly as §28 left it; the keyboard up in
Notes, Settings and Clock in landscape with the field and its caption in view
above it, and no dead strip after it hides; Radar's SCANNING, Timber's
STANDBY and Wave's MIC ON visible in the compact hint cell, Fleet's COMMAND
in its full one; coming home from each app restoring the 56 px bar; a
rotation change through Settings landing on the launcher with the right bar.
Portrait: any screen, pixel for pixel what v0.0.10 showed.

### 30.8 Stage 2: the fullscreen apps [ACCEPTED]

**ACCEPTED 2026-09-24** on the unit A gate of `a30678e`
(docs/hardware/FULLSCREEN_APPS_GATE.md, PASS), as the owner asked for when
the implementation matched this proposal. Proposed the same day on branch
`feat/fullscreen-apps`, at the owner's request. Six apps are fullscreen: **RIFT, Notes,
Wave, Fleet, Radar and Timber** declare NONE, and have no status bar in
either orientation. Every other screen - the launcher, Controls, the lock
and the other seven apps - keeps exactly the chrome §30.3 gave it.

- **Resolution.** The stage 1 portrait rule is narrowed, not lifted: in
  portrait an app that declares NONE gets NONE, and DEFAULT and COMPACT are
  still FULL. It is still one line in `chrome_resolve()`.
- **The header carries the hint.** Under NONE the shell's app header shows
  whatever the app writes with `pocketos_shell_set_status_hint()` at its
  right end, in the bar's caption type - Fleet's turn, Radar's and Timber's
  run state, Wave's `MIC ON`, a Notes storage error. It is the same call and
  the same text; an app does not know which of the two shows it. This
  replaces the per-app move of §30.2 and §30.4 for these six.
- **The lock.** The lock lies under the bar and shows its wordmark and chip.
  While it is engaged over a fullscreen app the bar comes back at the height
  an ordinary app has in that orientation (FULL in portrait, COMPACT in
  landscape), so the lock looks as it does over any other app; the content
  area underneath keeps the NONE box. The bar goes again the moment the
  opening lock starts to show the app through it (the open door beginning
  to fade), so the app is never seen with a bar over its header.
  `shell.info` reports the bar as drawn in `chrome.shown_height` beside the
  policy's `status_bar_height`.
- **What it buys.** The body frame is 1116 in portrait (1060 under FULL) and
  452 in landscape (420 under COMPACT, 396 under FULL); above the keyboard,
  820 and 156.

Per app, the smallest change that uses the height:

| App | Portrait | Landscape |
| --- | --- | --- |
| RIFT | flex layout, unchanged: the thread and the lists take the height | the same |
| Notes | the list and the editor field take the height; the field still ends 20 px above the keyboard | the field above the keyboard is 156 px (124 under COMPACT) |
| Wave | unchanged; more of the page before any scroll | unchanged; TRANSMIT is still below the fold, as before |
| Fleet | the tall shape, unchanged | §28 re-derived for the taller body: the cell down the board grows to 40 (34 under FULL), the cell across is held at 51 (`FLEET_CELL_ACROSS_MAX`), so the readout column, its nudges and the log line keep the width §28 measured |
| Radar | §29 unchanged; the page is 56 px shorter than the body | §29's rule, unchanged: the scope grows with the body |
| Timber | the viewport takes whatever the body has beyond the 1060 px it was measured in: 728 px (672), the controls on the foot as before | unchanged: the 672 px viewport, and the page scrolls as it did |

Validation on the host: `tests/chrome_test` (the resolver in both
orientations), `tests/chrome_shell_test.sh` (every app under the chrome it
declares in both orientations, the hint in the header, open/close/reopen of
all six over IPC, the lock over fullscreen Notes), and the app tests of the
six, which build their frames from the resolver. Unit A: PASS on `a30678e`
(docs/hardware/FULLSCREEN_APPS_GATE.md).

---

PocketOS Design System v0.1 — **STATUS: APPROVED FOR IMPLEMENTATION**
Amendment A (§17) approved 2026-09-10; C8 closed.
Amendment B (§18) approved 2026-09-11.
Amendment C (§19) accepted 2026-09-15.
Amendment D (§20) accepted 2026-09-15.
Amendment E (§21) accepted 2026-09-16.
Amendment F (§22) accepted 2026-09-16.
Amendment G (§23) accepted 2026-09-17.
Amendment H (§24) accepted 2026-09-17.
Amendment I (§25) accepted 2026-09-17.
Amendment J (§26) accepted 2026-09-17.
Amendment K (§27) accepted 2026-09-17.
Amendment L (§28) accepted 2026-09-18.
Amendment M (§29) accepted 2026-09-18.
Amendment N (§30) accepted 2026-09-23 (stage 1; v0.0.11 RC1 unit A gate, docs/hardware/V0.0.11_RELEASE_SMOKE.md).
Amendment N §30.8 (stage 2, the fullscreen apps) accepted 2026-09-24 (unit A gate, docs/hardware/FULLSCREEN_APPS_GATE.md).

## 31. Amendment O — The DOORS environment [ACCEPTED]

**ACCEPTED 2026-09-23 by the product owner** as the production design
direction of Doors, and normative from that date. Proposed 2026-09-22 on
branch `feat/doors-visual-refresh`; **hardware-validated on unit A on
2026-09-23 in both portrait and landscape** (build `3c3d2b5`: lock screen,
unlock gesture and door sequence, launcher, Controls, apps opened and closed
by touch, keyboard input while locked, the 50 px landscape corners, rotation
both ways, memory returning after unlock; docs/hardware/DOORS_VISUAL_REFRESH_GATE.md);
merged to master `36d216f`. It supersedes §14 C7 and §20's tile launcher;
§20's masks stay (they are the launcher's fallback, §31.3). Nothing in
§1–§30 is renumbered, and §30 is unchanged.

**What.** The shell's own screens - lock, launcher, Controls - are drawn in
the approved visual package (`docs/design/brand/doors-visual-pack-v1`,
direction B "Framed spaces"): its photographs, its dark glass panels, its
portal icons and glyphs, its warm white. Apps keep their theme and look
exactly as before; the environment is the threshold, the apps are the
spaces behind it.

### 31.1 Environment

- One fixed palette from the package (`pos_styles.c`, ENV_* roles): text
  `#eeeae2`, secondary `#c3c0b9`, glass `#161c20` at 56 % with a `#a0a8a4`
  hairline at 42 %, the nine package hues for per-app colour. Not the
  theme's: the art is the same in every theme. The display mode applies -
  Night dims and warms it by §8's night rule and darkens the photograph;
  Outdoor whitens the text and thickens the glass.
- On the environment the status bar keeps its height and cells (FULL,
  §30) but has no fill and no hairline, and no clock: every environment
  screen shows the time large. In an app the bar is §7's, unchanged.
- The wordmark is live text (the package has no standalone mark; §19's mark
  stays on System).

### 31.2 Groups

Shell-owned, by app id (`ui/shell/home_layout.c`); no app declares or knows
its group. CONNECTIONS: RIFT, Radio, Wave. WORKSPACE: Notes, Calendar,
Clock, Calculator. PLAY: Fleet, Radar, Timber. DEVICE: Settings, System. An
app the table does not name is shown under MORE; an empty group is not
drawn. The package's own nine categories (Mesh, Network, Tools, AI, Files,
Apps …) are not apps and are not shown; their glyphs and hues are reused.

### 31.3 Launcher

Header (time 64 px, date), one glass panel per group, a footer with Lock and
Controls (64 px). Portrait: panels stacked, four 124 px cells across.
Landscape: the panels side by side in one row, each exactly as wide as its
apps (87 px cells, 16 px labels), the row centred; with more apps than fit
at 84 px a cell, the panels wrap and the launcher scrolls - nothing is
shortened. A cell is the app's 96 px portal icon over its name; held, it
shows the package's focus mark (a bracket over the frame, a rule under the
name) in the app's hue. An app with no portal icon is drawn on the empty
portal with its §20 mask (or its text icon) in the environment's text
colour. No page, folder or second level: every app is one tap from home.

### 31.4 Lock screen

Engaged at every cold start, from Lock (launcher or Controls) and
`shell.lock`, and not when `lock_screen=0` is in settings.conf. A rotation
restart is the same session and keeps the lock exactly as it was: locked
stays locked (a door still opening counts as locked), open stays open. The
restart carries the state across explicitly (`DOORS_SHELL_RESUMED=locked|open`),
so the keyboard base mated or removed in a pocket cannot open the device. It shows the lock photograph, the time
(96 px) and date, and "Swipe up to open". It is **not security**: no code,
services keep running, `shell.open`/`shell.home` open it. It sits above apps,
launcher and keyboard and below the status bar and the alarm alert, so an
alarm can be stopped while locked. It takes the keys (focused, group
frozen). A swipe up of 140 px (100 landscape) opens it - the content follows
the finger, a short drag springs back, a tap only lifts the hint - as do
Enter, Space and Up. Opening: the closed door fades to the open door (0.3
s), which holds (0.22 s) with the package tagline, then fades to what is
underneath (0.32 s); reduced motion opens at once. Only image opacity is
animated: no layer, no blur.

### 31.5 Controls

The package's system menu, limited to real providers: Radio (radiod state,
opens Radio), Wi-Fi (netd `wifi.status`, opens Settings), Rotation (cycles
the stored mode), Display (cycles Normal/Night/Outdoor), Brightness (the
shell's backlight control; "Not available" without one), rows to Settings,
RIFT ("Mesh messages") and System ("About DOORS"), and Lock / Power (Power
opens System, whose power actions confirm). Bluetooth and Sound are in the
mock-up and not here: nothing provides them.

**Accepted 2026-09-25** by the product owner as it is, after the unit A gate
(docs/hardware/DEVICE_CONTROLS_GATE.md, build `09be665`); it replaces the
tiles of the paragraph above (feat/device-controls-diagnostics). Six tiles in
three rows - Wi-Fi and Bluetooth, LoRa radio and Battery, Rotation and
Display - then Brightness and Volume as two slider panels, then the rows and
Lock / Power. The LoRa radio tile replaces the Radio tile: a tap switches the
radio (`radio.set_enabled`) instead of opening the Radio app, and off to on
first asks "Connect an antenna before enabling the radio. / Transmitting
without an antenna may damage the RF output stage." with Cancel and Enable
radio (a glass dialog over a glass scrim). Bluetooth (sysd's controller list)
and Battery (sysd's power supply) are read-only tiles and say "Not
available" / "External power" on unit A. Volume is the system volume (the
speaker glyph mutes). They borrow the network and power glyphs until the DS
draws Bluetooth and battery glyphs. Landscape has no room at the foot for
three tile rows plus Lock / Power, so there Lock and Power move to the right
of the header row, the slider panels are 88 px and the rows 56 px. The
geometry is `ui/shell/controls_model.c`, host-tested for overlap and fit in
both orientations, and drawn on unit A's panel in both (VERIFIED 2026-09-25).
The owner accepted the antenna question as drawn, including the glass panel
letting the tiles behind show through its text.

### 31.6 Runtime art

`ui/assets/doors/*.bin`, installed to `/usr/share/doors/ui` and read by
`ui/shell/art.c` when a screen needs them (never compiled in): six
backgrounds (lock, open, home × portrait, landscape; RGB565, the panel's
own format, 1,399,564 bytes each, the package's static scrims baked in,
Floyd–Steinberg dithered) and thirteen 96 px RGB565A8 portal icons (27,660
bytes each). 8.76 MB in all. The B system glyphs (32 px A8) are compiled
in (`pos_glyphs.c`). Everything is generated by `tools/design/gen_doors_ui.py`
from the package (icons redrawn from its SVG, within 0.2/255 of its own
128 px export) and recorded in `MANIFEST.txt`; `tests/doors_ui_assets_test.sh`
holds art and sources together. Memory: the home photograph and the icons
stay loaded (1.73 MB); the lock and open photographs only while shown. A
missing or damaged file is logged and drawn around (plain background,
empty frame), never fatal.

### 31.7 Validation on the host

`tests/home_layout_test.c`, `tests/art_format_test.c` (make test),
`tests/shell_lock_test.c` and `tests/doors_shell_test.sh` (simulator:
lock/open lifecycle, twenty rounds with no art leaked, every app opens and
comes home, every icon pixel-exact where `shell.info` places it in both
orientations, no-art and frame-only fallbacks, a rotation restart keeps the
lock as it was - open or locked, through repeated restarts - a fresh start
locks; `tests/auto_rotation_shell_test.sh` the same across keyboard-presence
restarts).

### 31.8 Follow-ups (not part of the acceptance)

Recorded at acceptance; none of them blocks §31, and none is decided here.
Items 1-4 and 7 are answered by §32 (Amendment P, accepted 2026-09-23).

1. A DOORS-aligned default app theme, derived from the launcher and lock
   visual language (apps still default to Ice & Ember, §8).
2. Whether to keep the launcher's "Open a space" hint (§31.3).
3. Landscape launcher labels at 16 px against 20 px in portrait (§31.3).
4. Distinct glyphs for Display mode and Brightness in Controls; both use
   the package's sun today (§31.5).
5. Keyboard navigation on the launcher (there is none, as before §31).
6. The boot splash stays a separate task (§19; the package's boot image
   carries no wordmark, and U-Boot cannot draw live text).
7. The COMPACT landscape bar clipping the `RX` radio chip is unrelated to
   §31 and stays with §30's stage 1 follow-ups.

Amendment O (§31) accepted 2026-09-23; unit A visual gate PASS 2026-09-23 on `3c3d2b5`, portrait and landscape.

## 32. Amendment P — DOORS app theme and UI polish [ACCEPTED]

**ACCEPTED 2026-09-23** by the owner, on the v0.0.11 RC1 unit A gate
(`docs/hardware/V0.0.11_RELEASE_SMOKE.md`), which covered §32.8 in part: see that sheet.
**Proposed 2026-09-23** on branch `feat/doors-app-theme-polish`, validated in
the simulator and on the host before the device (§32.8). It answers §31.8
items 1-4 and 7 and changes nothing in §31's environment. Nothing in §1-§31
is renumbered.

**Why.** After §31 the launcher, lock and Controls are charcoal, warm white
and dark glass, and every app behind them was still Ice & Ember: blue-black
surfaces, an ice-blue accent on every primary button, selected segment and
focus outline. The threshold and the spaces behind it looked like two
products.

### 32.1 The `doors` theme

A sixth theme in `themes.json`, with the same 13 base tokens as the other
five and every derived and mode value by §4 and §6:

| token | `doors` Doors | reason |
| --- | --- | --- |
| bg | #0b0b0a | near-black with a warm cast, not Ice's blue-black |
| surface | #161513 | charcoal |
| surface_raised | #211f1c | one step up, for rows and pressed slabs |
| line | #36332e | a warm hairline |
| text_primary | #eeeae2 | the package's warm white (§31.1): app text and launcher text are one colour |
| text_secondary | #a8a399 | warm grey |
| accent_primary | #d8bf94 | pale sand, between the package's Files and Apps hues: the one warm fill in an app |
| accent_secondary | #b9b3a6 | stone |
| status_ok | #57c785 | Ice's, unchanged: status means the same in every theme |
| status_warn | #e3b341 | Ice's |
| status_error | #e5534b | Ice's |
| radio_rx | #8fc1e8 | a softened sky blue |
| radio_tx | #ee9960 | a softened ember |

Contrast (`themes.json → themes.doors.contrast`): Normal - text 16.4,
text_secondary 7.8, lowest accent/status/radio status_error 5.3,
text_on_accent at least 8.8; Outdoor - text 21, text_secondary 12.6, all
others at least 6.8; Night - text_primary 5.3, text_secondary 3.5,
status/radio at least 2.8. Every §4 invariant and §13 target holds, and
`tests/theme_test.c` holds the engine to every value. RX and TX stay the two
distinct hues §13 asks for in every mode, apart from the accent's sand and
from status_warn's amber.

There is deliberately no gradient, glow or shadow: the depth is the three
tonal steps bg, surface, surface_raised and the hairline, as in every theme.
No new style mechanism exists for this theme; it is a table row.

### 32.2 Default and fallback

`doors` is first in the theme order and is the §8 fallback, and so the
default of a device that stores no theme; the image's `settings.conf` ships
`theme=doors`. Ice & Ember and the other four are unchanged and stay
selectable in Settings. A stored `theme=ice` is honoured: a device keeps Ice
until someone chooses otherwise.

### 32.3 Where it reaches, and where it does not

Every app screen, the dialogs apps build from the shared roles (§17.5),
the system alert (§18), the status bar inside apps and the keyboard follow
the theme, as they always have. The environment (§31.1) does not: its
palette is the art's.

Fleet, Radar and Timber keep their own identity. Their gameplay drawing is
unchanged: Timber's felt and pieces are art in every theme, and Fleet and
Radar draw their game signals in `radio_rx` and `radio_tx`, which Doors
keeps as a blue and an ember, so their signal language survives on the
charcoal. What reaches them is only what reaches every app: background,
status bar, cards, buttons and focus.

### 32.4 Chips

- **Active chip.** `POS_STYLE_CHIP_ACTIVE`, an `accent_primary` fill with
  `text_on_accent`, for a chip that means selected, on, running or up and is
  not the radio: Settings' SELECTED theme and connected network, System's
  running services and interfaces that are up. Those used the RX chip, which
  §4 gives to the radio alone; the misuse was invisible because in Ice (and
  Brass) `accent_primary` equals `radio_rx` - which also means those chips are
  pixel-identical in both. The radio's own chips keep their roles, and the
  games' chips their colours.
- **Centred text.** A chip is a label, and a label draws from the top of its
  content box: the §7 chip showed its caption at the top of 36 px. Its
  padding now comes from the line of its caption font, so the text is
  centred - in every chip that uses the §7 style, Radar's and Timber's state
  chips included (their captions move down to the middle; nothing else of
  them changes).
- **The status bar's radio chip** draws in the symbol font (a 22 px line),
  not the caption font. Its height and padding are derived from that line
  under each chrome (`chrome_chip_box`, `ui/shell/chrome.h`): FULL 36 px with
  the text centred by 7 px; COMPACT **26 px** (was 24) centred by 2 px. The
  §31.8 item 7 defect was 24 px less 2 × 5 px of padding: 14 px of content
  for a 22 px line, so the label clipped the top of `RX` - the simulator
  never showed it because without radiod the chip says `--`, which sits
  mid-line. The chip is never taller than its bar less a 2 px hairline.

### 32.5 Launcher

- **"Open a space" is removed** (§31.3, §31.8 item 2). In the simulator it
  sat alone in portrait, in the band between DEVICE and the footer, naming
  nothing on the screen - "space" is not a word the launcher uses anywhere
  else, and every cell already carries its app's name - and in landscape it
  sat in the footer row between Lock and Controls at the height of their
  labels, where it read as a third action that does nothing. The layout
  already dropped it whenever apps filled its band. The lock screen's "Swipe
  up to open" stays: that one is an instruction.
- **Landscape labels stay 16 px** (§31.8 item 3). Measured from the font: at
  20 px "Calculator" is 92 px wide and "Calendar" 81 px, against the 87 px
  landscape cell that twelve apps in four panels leave on a 1160 px line.
  20 px would shorten "Calculator", which §31.3 forbids, and crowd
  "Calendar" to 3 px of its cell edges; the cell cannot widen without
  wrapping the row. Portrait keeps 20 px in its 124 px cells.

### 32.6 Controls

Display (Normal / Night / Outdoor) has its own glyph, a disc half filled -
the usual display-mode sign - drawn first-party in the package's line
language (`docs/design/doors-glyphs/mode.svg`, 48-unit canvas, 2-unit round
strokes) and rasterised to 32 px by the renderer that reproduces the
package's own 32 px glyphs to within 3/255 mean alpha
(`gen_doors_ui.py --compare`). Brightness keeps the package's sun. Nothing
else in Controls changes, and no behaviour does.

### 32.7 Validation on the host

`tests/theme_test.c` (Doors against `themes.json` in all three modes, the
§13 thresholds and the sanctioned pairs), `tests/fleet_theme_test.c`,
`tests/chrome_test.c` (the radio chip for every line height from 10 to 26 px
under every chrome), `tests/chrome_shell_test.sh` (the RX chip drawn from a
real radiod poll has as many rows of ink under COMPACT as under FULL; RX, TX,
OFF and `--` at home, in System and in Fleet, in both orientations, each
with a whole line in a chip inside its bar), `tests/home_layout_test.c`,
`tests/doors_ui_assets_test.sh` (the glyph regenerates byte for byte), and
every app and shell suite. Contact sheets of every screen in both
orientations: `docs/design/doors-app-theme/`.

### 32.8 Unit A gate (before acceptance)

The build's identity first. If the device stores `theme=ice`, select Doors
in Settings (or `pos shell theme doors normal`). Both orientations: the
launcher without the hint; Controls with the new Display glyph beside the
Brightness sun; System, Notes, Clock, Calculator, Settings and RIFT under
Doors; a landscape app with the radio in RX and the compact chip's `RX` whole;
Fleet, Radar and Timber recognisably themselves. Outdoor and Night once
each; Ice selected and back.

Amendment P (§32) accepted 2026-09-23 (v0.0.11 RC1 unit A gate, docs/hardware/V0.0.11_RELEASE_SMOKE.md).

## 33. Amendment Q — Files [ACCEPTED]

**ACCEPTED 2026-09-23** by the owner, on the unit A gate of build `2bccc5b`
(`docs/hardware/FILES_GATE.md`), together with §33.4's landscape launcher:
DEVICE wraps to a second line and the launcher scrolls to Lock and Controls.
Step 8 of the gate (Enter on the keyboard base) was not run.
**Proposed 2026-09-23** on branch `feat/files-app`, validated on the host
(§33.5); not yet run on unit A and not accepted. It adds one app and changes
no existing screen; its only effect outside the app is on the launcher
(§33.4). Nothing in §1-§32 is renumbered. The app itself is described in
`docs/apps/FILES.md`.

### 33.1 Components

Only existing PocketUI parts and roles: `pocketui_card` panels, 64 px list
rows with the whole row as the hit area and `POS_STYLE_SELECTED` for the
selection, 56 px primary and secondary buttons with the §9 disabled
treatment, the Up slab (72 x 56, `POS_STYLE_SLAB`, the back slab's size),
the single-line text field and the shell's keyboard (§17), and the §17.5
confirmation (Cancel accented). A row is a symbol glyph (folder in
`accent_primary`, file in `text_secondary`), the name in the row-title role
with an ellipsis, and a caption line (size or type, and the time). No new
role, token or colour.

### 33.2 Tall (portrait)

One column in the body: the path bar (Up, then the path shortened from the
front so its end stays visible), Sort and New folder side by side, the list
(the only thing that scrolls), a caption status line (what just happened, or
why this place is read-only), and Open, Rename, Copy, Move, Delete across the
foot in one row. While a file is carried the foot shows what is carried,
Paste here and Cancel instead. Nothing reaches into the corner squares
(§21.1, via `pocketui_layout_begin`).

### 33.3 Wide (landscape)

Chosen when the list keeps at least the portrait body width (528 px) beside
a 420 px details pane. Sort and New folder move up into the path bar; the
pane shows the selected entry's name (two lines, then an ellipsis), type and
size, modification time and access, with Open across the pane and the other
four actions in pairs under it (or the carry bar). The name entry puts the
field, Cancel and Create in one row, which is what fits above the keyboard;
the confirmation keeps the portrait width, centred.

### 33.4 Launcher

Files joins **DEVICE** (Settings, System, Files) in the files hue, with the B
package's `files` glyph in its portal (`icon-files.bin`, §31.6) and the icon
extension's `files` mask as its §20 fallback. That makes thirteen apps. In
portrait DEVICE still fits one row of four. In landscape thirteen cells in one
row would be 81 px, under `HOME_CELL_MIN_W` (84), so by §31.3's own rule the
panels wrap: CONNECTIONS, WORKSPACE and PLAY on the first line, DEVICE on a
second, and the launcher scrolls (about 100 px) to Lock and Controls. §31's
"neither orientation scrolls" held for twelve apps. **Accepted by the owner
2026-09-23**: with thirteen apps the landscape launcher wraps and scrolls, by
§31.3's own rule; no smaller minimum cell and no other group for Files.

### 33.5 Validation on the host

`tests/files_fs_test.c`, `tests/files_view_test.c`, `tests/files_lint.sh`,
`tests/files_shell_test.sh` (with `tests/files_app_test.c`: every screen in
both orientations, touch targets and the corner safe area checked), and the
launcher and shell suites with thirteen apps (`tests/home_layout_test.c`,
`tests/doors_shell_test.sh`, `tests/chrome_shell_test.sh`,
`tests/display_geometry_shell_test.sh`, `tests/app_icons_test.sh`,
`tests/doors_ui_assets_test.sh`).

### 33.6 Unit A gate (before acceptance)

The build's identity first. Both orientations: the launcher with Files in
DEVICE (and, in landscape, the second line and the scroll to the footer);
Files opened, browsed from `/root` to `/` and back; a folder made, renamed,
a file copied, moved and deleted on the SD card; `/etc` and
`/var/lib/pocketos` shown read-only; a text file opened.

Amendment Q (§33) accepted 2026-09-23 (Files unit A gate, docs/hardware/FILES_GATE.md), with the landscape launcher wrap of §33.4.

### 33.7 Storage [PROPOSED]

**Proposed 2026-10-03** on branch `feat/usb-storage`; not accepted. A fifth
Files screen, reached from a second slab in the path bar (72 x 56, beside Up,
`LV_SYMBOL_DRIVE` in `accent_primary`). One column in either shape: a row with
Close (primary), the title "Storage" and Eject (secondary, §9 disabled
treatment unless a drive is mounted); a `pocketui_card` with two 64 px place
rows drawn like §33.1's list rows (symbol, row title, caption) - Internal
Storage (`LV_SYMBOL_SD_CARD`, free of total) and USB Drive (`LV_SYMBOL_USB`,
the drive's state); and a caption line for what just happened. No new role,
token or colour; the browser's own layout (§33.2, §33.3) is unchanged except
that the path is shortened for one more slab. Validation:
`tests/files_app_test.c` in both shapes, touch targets and the corner safe
area included.

## 34. Amendment R — Camera [ACCEPTED]

**ACCEPTED 2026-09-25** by the owner, after the unit A gate
(`docs/hardware/CAMERA_GATE.md`, PASS: both orientations, the picture upright
and not mirrored, capture, review, keep and delete, the keyboard base
alongside). **Proposed 2026-09-24** on branch `feat/camera-app-design`,
validated on the host (§34.5). It adds one app and
changes no existing screen; outside the app it adds a fourth cell to DEVICE
on the launcher (§34.4). Nothing in §1-§33 is renumbered. The app is described
in `docs/apps/CAMERA.md`, its architecture in ADR-006 (accepted 2026-09-25).

### 34.1 Components

Only existing parts and roles. The picture sits on a `POS_STYLE_SLAB` box
(the surface fill shows while there is no picture); in its place, a panel of
`POS_STYLE_TITLE` and centred `POS_STYLE_TEXT_SECONDARY` says what is
happening. TAKE PHOTO is a primary button, 240 x 96: the one control that
matters is the largest. DELETE/KEEP, CANCEL/DELETE and TRY AGAIN (CHECK AGAIN
with no camera) are the §7 secondary and primary buttons at 64 px, with the §9
disabled treatment. The last photo is a 72 x 72 slab (pressed:
`POS_STYLE_SLAB_PRESSED`) holding a 64 x 64 thumbnail. One status line under
the picture in `POS_STYLE_TEXT_SECONDARY`, switched to
`POS_STYLE_STATUS_WARN_TEXT` for a stall, a capture in progress and a note.
No new role, token or colour.

Fullscreen (§30.8): the app declares NONE. The shell's header carries the
back slab and, at its right end, the hint: `SIMULATED` whenever the pictures
come from the fake backend, so a test pattern is never mistaken for a camera.

### 34.2 Tall (portrait, 528 x 1116)

The picture across the full width, in the photo's own shape (9:16, 528 x
938): what the preview shows is what is saved. Under it the status line, then
the shutter centred, the last photo to its left. In review the two buttons
share the shutter's row, each half the width. When the body is shorter the
picture gives way and the controls keep their 156 px.

### 34.3 Wide (landscape, 1192 x 452)

The picture at the full height, 16:9 (802 x 452), on the left. A column on
the right: the status line at the top, the last photo, the shutter in the
middle; in review the two buttons stacked where the shutter was; TRY AGAIN
in the upper button's place.

The shape is chosen from the body (§21.2); the picture's shape follows the
way the unit is held, because the sensor is fixed to it. Every control is
inside the box PocketUI's corner rule leaves (§21.3, `pocketui_layout_begin`).

### 34.4 Launcher

Camera is the fourteenth app: DEVICE, after Files, in the `tools` hue, with
the Doors icon-extension camera glyph (mask and portal art generated like
Wave's and Files'). In landscape DEVICE already sits on its own second line
(§33.4); it gains a fourth cell there. Portrait is unchanged but for the cell.

### 34.5 Validation on the host

`tests/camera_layout_test.c` (both shapes, corners, touch targets),
`tests/camera_state_test.c`, `tests/camera_shell_test.sh` with
`tests/camera_app_test.c` (every state in both orientations, touch targets
and the corner safe area checked, the real shell with the live test pattern
on screen), `tests/camera_lint.sh`, and the launcher and shell suites with
fourteen apps.

### 34.6 Unit A gate (before acceptance)

Only once a real camera backend exists (CAMERA_PLATFORM_RESEARCH.md §9). The
build's identity first. Both orientations: Camera in DEVICE; the preview
upright and not mirrored (U4) at a steady rate; a photo taken, kept,
reviewed, deleted; the file on the card exactly when the screen says so; no
camera (with the ISP daemon stopped) and back; leaving mid-capture; the
header without SIMULATED.

Amendment R (§34) accepted 2026-09-25 (Camera unit A gate, docs/hardware/CAMERA_GATE.md).

## 35. Amendment S — Zabbix [ACCEPTED]

**ACCEPTED 2026-09-26** by the owner, with the app in the shell by default,
after the unit A gate (`docs/hardware/ZABBIX_UNIT_A_GATE.md`, PASS on
`7c725ba`: both orientations, the demo, the real transport, a real Zabbix
7.4.15 server, a network cut, the soak). **Proposed 2026-09-25** on branch
`experiment/zabbix-dashboard` and validated on the host (§35.5). It adds one
app and changes no existing screen. Nothing in
§1-§34 is renumbered. The app is described in `docs/apps/ZABBIX.md`, its
architecture in ADR-007 (ACCEPTED).

### 35.1 Components

Only existing parts and roles:

- **Tabs:** OVERVIEW, PROBLEMS, HOSTS and STATUS in RIFT's section-strip
  form (docs/apps/RIFT.md): `POS_STYLE_CAPTION` labels and the accent 2 px
  underline. Each tab takes an equal share of the width and is 64 px tall,
  a full §7 target; a tab only as wide as HOSTS would not be.
- **Cards:** `pocketui_card` panels. The worst open severity is a
  `POS_STYLE_HERO_40` word, and the per-severity counts use
  `POS_STYLE_VALUE` over `POS_STYLE_CAPTION`.
- **Lists:** rows are at least 64 px and carry the `POS_STYLE_DIVIDER` rule,
  pressed as `POS_STYLE_SLAB_PRESSED`. Every line is a one-line label cut
  with dots, so a row never grows.
- **Banner:** a `POS_STYLE_SLAB` box over every tab, shown only when the
  data is not simply fresh.
- **Buttons:** the §7 primary and secondary buttons.

**Severity, availability and connection** are the colour-only status text
roles (`POS_STYLE_STATUS_ERROR_TEXT`, `_WARN_TEXT`, `_OK_TEXT`) laid over the
label's own font role. They always go with a word (§2):

- DISASTER and HIGH: error.
- AVERAGE and WARNING: warning.
- INFO and N/C: secondary.
- DOWN: error; UP: OK; UNKNOWN: secondary.

No new role, token or colour is added.

**Fullscreen (§30.8):** the app declares NONE. The header carries BACK and,
while the data is made up, the hint `SIMULATED`.

### 35.2 Tall (portrait, 528 x 1116)

- **OVERVIEW** is a column of three cards, top to bottom:
  - the headline;
  - the severities, three by two;
  - the counts, the server and the update time.

  The three most severe problems follow as rows.
- **Lists** take the full height under the strip and their heading line (the
  count and how fresh it is).
- **A host's detail** replaces its list, with BACK in its first row.

### 35.3 Wide (landscape, 1192 x 452)

- **OVERVIEW:**
  - the headline and the severities (six in a line) share the first line of
    cards;
  - the counts span the width below;
  - the page scrolls to the top problems.
- **Lists** keep the two-line rows at full width.

Every control is inside the box PocketUI's corner rule leaves (§21.3,
`pocketui_layout_begin`).

### 35.4 Launcher

**Zabbix is in the shell by default** (`POCKETOS_WITH_ZABBIX`, ON; the
Buildroot package passes no option, and `-DPOCKETOS_WITH_ZABBIX=OFF` leaves
it out).

**Its place (owner, 2026-09-26): CONNECTIONS, fourth.** It sits after RIFT,
Radio and Wave, in the tools colour. Under MORE, a fifth group, the portrait
launcher no longer fit: it scrolled and drew into the bottom corners, which
§21 and §31 forbid. In CONNECTIONS it takes that group's free fourth cell, so
the portrait launcher keeps its height. Landscape still wraps to two lines,
now two panels on each (CONNECTIONS and WORKSPACE, then PLAY and DEVICE).

**Its icon (owner's choice of motif): a screen with a heartbeat trace and a
stand.** It is drawn first-party in the icon extension's line language, since
no package has one (`docs/design/doors-app-icons/`), and goes through the
same pipeline as Camera's:

- the A8 mask in `pos_app_icons.c`;
- the portal icon `ui/assets/doors/icon-zabbix.bin`.

`tests/app_icons_test.sh` keeps it apart from the owner-supplied artwork.

### 35.5 Validation on the host

- **App test:** `zabbix_app_test` (69 checks). It covers both shapes, every
  tab, touch targets and the corner safe area, the offline banner with the
  data kept, auth, unconfigured and demo, a crashed helper, a large estate
  bounded, long names on one line, and a page scrolled by a finger drag that
  starts on text (landscape STATUS).
- **Shell test:** `tests/zabbix_shell_test.sh`, where the real shell draws
  the disaster in the error colour in both orientations.
- **Lint:** `tests/zabbix_lint.sh`.
- **Screenshots:** `ZABBIX_SHOTS=<dir>` on the app test gives every screen
  in both shapes.
- **Unit A:** docs/hardware/ZABBIX_UNIT_A_GATE.md, PASS on `7c725ba`
  (2026-09-25), both orientations, with a real Zabbix 7.4.15 server. Every
  page is clickable, with nothing to click, so that a drag on text scrolls
  it; the gate found this in landscape STATUS.

## 36. Amendment T — Compact status cluster [ACCEPTED]

**ACCEPTED 2026-09-26** by the owner, on the unit A chrome/layout smoke of
`64416ab` (docs/hardware/COMPACT_STATUS_CLUSTER_GATE.md, PASS), and merged to
master after a conflict-free rebase onto `f345859`.
**Proposed 2026-09-26** on branch `feat/compact-status-cluster`, at the
owner's request, after v0.1.0. It becomes normative on the same terms as
the rest of this document when the owner accepts it after its unit A gate
(§36.7); until then the implementation is what is described here and
nothing else. Nothing in §1–§35 is renumbered; §7, §9 and §30 point here.

**Why.** The full-width status bar of §7, §9 and §30 took a whole row of
the panel for four small things - a wordmark, a hint, the radio chip and the
clock: 56 px above every app in portrait and on the launcher in both
orientations, 32 px above every app in landscape. With the header of §7
under it, a standard app's body did not start until row 152 (portrait) or
128 (landscape).

### 36.1 The cluster

- **One capsule in the top-right corner**: the radio chip, then the clock.
  Its width is its content's - 6 px, the chip, 10 px, the clock, 12 px, plus
  the hairline - and never the screen's: 175 × 44 px in an app, 115 × 44 on
  the shell's own screens, where it holds no clock (§31.1: they show the time
  large). A wider chip state or a hidden clock changes where it starts, never
  where it ends.
- **Where.** 14 px from the top edge, so it is centred on the 72 px app
  header row (§7) like the header's 56 px back slab; its right edge keeps the
  header's side margin - 20 px, raised to the top edge's §21.1 corner inset
  (30 px in portrait, 50 px at the top in landscape on the T-Display K230).
  Inside the display and clear of the corner squares in both orientations,
  however wide it asks to be.
- **Look.** In an app it is what the bar was, shrunk to its content: `bg`
  fill and a `hairline` in `line` all round, radius 6. On the launcher,
  Controls and the lock it is the environment's glass (§31.1), as the
  launcher's panels are. The chip is §9's in every state (RX, TX, OFF, NA),
  32 px tall with its text centred by the line height of the font it is drawn
  in (§32.4); the clock is §9's caption, with PocketClock's validity rule
  (`--:--` when the wall clock is not set).
- **What went.** The wordmark (DOORS appears on System and in the boot
  splash, §19, not in the chrome) and the hint cell. The hint - what an app
  writes with `pocketos_shell_set_status_hint()` - is carried by the app
  header at its right end for every app, as §30.8 already did for the
  fullscreen apps; a hint longer than the room left wraps onto a second
  line inside the header.
- **Behaviour kept.** The same once-a-second poll drives the chip and the
  clock; the cluster takes no touch (the bar never did) and has no detail
  view (the bar had none). Wi-Fi, Bluetooth and Ethernet were never in the
  bar and are not added: they stay in Controls and System, where their
  providers are (§31.5).

### 36.2 Who decides

§30.2 stands, with the bars replaced by the cluster:

| Screen | Portrait | Landscape |
| --- | --- | --- |
| Launcher, Controls, lock | cluster (no clock) | cluster (no clock) |
| App declaring DEFAULT | cluster | cluster |
| App declaring NONE (§30.8) | nothing | nothing |
| Lock over a NONE app | cluster, while the lock shows | the same |

`FULL` and `COMPACT` are gone from `enum pocketos_chrome`; an app declares
DEFAULT or NONE. The resolver is one line in `chrome_resolve()`.

### 36.3 The viewport

- **No policy reserves a row.** The content area starts at the top edge
  under every chrome (`chrome_height()` is 0 for all), so there is no bar
  and no empty padding where one was.
- **The app header is the top row of every app**: 72 px from row 0, with
  the top edge's corner insets at both ends (§21.1), and, under the cluster,
  a right padding that stops its title and hint 16 px short of the widest box
  the cluster can take (`chrome_row_reserve()`), so nothing in the header
  runs under the cluster or moves when the chip changes state. The body
  starts straight under it, at row 72.
- **The launcher** lays its time out in a band kept clear of the cluster and
  centred on the panels' centre line, level with the cluster's top (row 14);
  the date, lower than the cluster, keeps the whole row.
- **Controls** raises its side margin to the top corners (36 px, 50 in
  landscape), centres its header row's buttons on row 36 like the app
  header's back slab, and in landscape puts Lock and Power left of the
  cluster.
- Everything is derived in one place (`ui/shell/chrome.[ch]`,
  `home_layout.c`, `controls_model.c`); no app has an offset of its own.

### 36.4 What it gives back

| Screen | Before | Now | Gained |
| --- | --- | --- | --- |
| Standard app body frame, portrait | 1060 (row 152) | 1116 (row 96) | 56 |
| Standard app body frame, landscape | 420 (row 128) | 452 (row 96) | 32 |
| The same above the keyboard, portrait / landscape | 764 / 124 | 820 / 156 | 56 / 32 |
| Launcher, portrait | first panel at row 192 | row 142 | 50 |
| Launcher, landscape | scrolls 120 px to its footer | scrolls 70 | 50 |
| Controls | from row 56 | from row 0 | 56 |
| Fullscreen apps (NONE) | 0 | 0 | unchanged |

The standard apps now get the frame the fullscreen apps have had since
§30.8. Every app test builds its frame from the resolver, so each app is
tested in the frame the shell gives it; apps whose layout follows the body
(Calculator's display, Calendar's month in landscape, Clock's face, System
and Settings) take the height, and nothing else moves.

### 36.5 Validation on the host

`tests/chrome_test` (the resolver, no reserved row, the content box with
and without the keyboard, the cluster's box - top-right, content-width,
inside the display and its corner margin in both orientations - the row
reserve and the chip), `tests/home_layout_test` and
`tests/controls_model_test` (nothing under the cluster, nothing in a
rounded top corner, the launcher's time centred), the app tests,
`tests/chrome_shell_test.sh` (every app in both orientations measured from
`shell.info`: the content from the top edge, the header at row 0 and the
body at row 72, the title and hint clear of the cluster, the cluster inside
the screen and hidden under NONE; the lock over a fullscreen app; RX, TX,
OFF and `--` each drawn whole) and `tests/display_geometry_shell_test.sh`
(no wordmark and no bar in any theme or mode, the cluster drawn whole and
moved, not cut, by the corners).

### 36.6 Not in this amendment

A Wi-Fi, Bluetooth or Ethernet indicator in the cluster, and any detail
view on it: the bar had neither, and both would be new status semantics.

### 36.7 Unit A gate (before acceptance)

The build's identity stated first. Portrait and landscape, and a rotation
each way: the cluster in the top-right corner, clear of the rounded
corners, with the clock in apps and without it on the launcher, Controls
and the lock; the chip following the radio (RX, and OFF through Controls);
the launcher, Controls, System, Settings, Clock and Calendar with their
content from the top row and nothing under the cluster; RIFT, Wave,
Camera, Fleet and Zabbix fullscreen as before; lock and unlock over an app
and over a fullscreen app; touch unchanged; no crash reports and no
service restarts.

**Chrome/layout smoke PASS on unit A, build `64416ab`, 2026-09-26**
(docs/hardware/COMPACT_STATUS_CLUSTER_GATE.md): both orientations and a
rotation each way, every screen measured from `shell.info`, touch injected.
The owner's look on the panel, and the chip in TX and OFF on hardware, are
what it leaves for acceptance.

Amendment T (§36) accepted 2026-09-26; unit A chrome/layout smoke PASS on `64416ab`.

## 37. Amendment U — RIFT density, identity accents and the traffic graph [ACCEPTED]

**ACCEPTED 2026-09-28** by the owner, on the unit B hardware gate of
`7c9e26b` (docs/hardware/RIFT_UI_DENSITY_GATE.md, PASS; unit A was
unreachable), on the terms recorded there.
**Proposed 2026-09-27** on branch `feat/rift-ui-density`, at the owner's
request, after v0.1.0. It becomes normative on the same terms as the rest of
this document when the owner accepts it after its unit A gate (§37.7); until
then the implementation is what is described here and nothing else. Nothing
in §1–§36 is renumbered. RIFT-DEV-1 (docs/design/rift/HANDOFF.md §4) and
§5 of that handoff - RIFT owns no colour - stand; §37.3 adds a palette to the
theme engine, not to the app.

**Why.** Landscape COMMS had 354 px under the strip for the thread and spent
a 36 px data-row header and 6 px between messages on a pane nobody taps in:
11 one-line messages whole on screen. A busy channel read as one grey column
with the sender's claimed name in the caption and nothing to tell one voice
from another across lines or screens. ACTIVITY said how many frames the
service heard in the last five minutes and nothing about when. And the node
cache was sized to the service's table of 256 while the list had long since
stopped building a row per node.

### 37.1 Scope

RIFT only, and one declaration in the shell (§37.2, the app header). The
status chrome (§30, §36), the 36 px data row, every other RIFT screen's
layout, and the radio and MeshCore protocol logic are unchanged. Portrait is
unchanged in what it shows and how many messages fit (27 whole in the
200-message fixture, before and after); the shell's header, the 56 px strip
and the 56 px composer stay there.

### 37.2 Landscape COMMS: a console

The owner's brief, on a marked-up screenshot: the thread must dominate; the
empty top band, the summary strip, the permanent route pane and the 56 px
composer are dead space. So in landscape COMMS is a radio console - a narrow
list, the thread, a one-line header, a short composer - and nothing is on
screen all the time that is not messages or the way to them.

- **No shell header in landscape.** `struct pocketos_app` gains `header`
  (`POCKETOS_HEADER_NONE_LANDSCAPE`, appended and zero by default): the shell
  builds no 72 px app header for an app that declares it, in landscape only,
  and the app draws its own top row with its own way back. RIFT declares it;
  no other app does, and portrait keeps the shell's header everywhere.
  `shell.info` reports the header with `present: false` then (`h` 0, the
  body at the top edge), and tests/chrome_shell_test.sh holds that.
- **The strip is the app's top row**: data-row height (36) in landscape, a
  back slab (56 × 32, the shell's glyph, `pocketos_shell_go_home`) at its
  left, the four tabs, the counts caption at its right. The tabs are 36 px
  targets there, against RIFT-DEV-1's 56 for navigation: the owner's call,
  in the brief, for the shape where a keyboard base is attached and the
  tabs are also Esc and the arrows. Portrait keeps the 56 px strip.
- **The list is narrow**: 260 px (`LIST_W_WIDE`; was 372), showing the
  identity mark, the glyph, the name, the unread pill and the age; the
  preview and the route are the thread's header's. The list is virtual
  (§37.5).
- **A message is set to be read** *[PROPOSED, feat/rift-comms-usability]*:
  the body, and on a channel the claimed sender before it, in the label
  type (sans 20 / 24 / 28; the body was body type 16 / 19 / 22 and the
  sender a caption 14 / 17 / 19). The caption after them stays a caption.
  Messages are 8 px apart in portrait (were 6) and still 2 px in landscape.
  One-line messages on screen at Small: 21 in portrait (were 27), 14 in
  landscape (were 17).
- **The thread's header is one line**, 28 px (handoff §4 "row header"):
  glyph, name, state, the route compressed as the hop strip compresses it
  (`K230-A › OSLO-01 › … +5 › HYTTA`), `N EARLIER`, and `DETAILS ›`.
- **The details pane is closed until asked for.** A tap on the thread's
  header opens the 300 px pane the handoff kept permanently - the route
  whole, the signal, the delivery tally, the history note - and a second
  tap closes it; `DETAILS ‹` says which. It closes on a change of shape.
  Nothing in it is needed to read or write: the header has the route and
  every message its own state.
- **The command line is a data row**: 36 px, its field 32 px with 4 px of
  padding around the line of type (the single-line field's 64 px and DS
  §17.1's 16 px padding stay in portrait, where a finger types into it).
- **2 px between messages** (`MSG_GAP_WIDE`), 6 px in portrait. A message
  stays a body and one caption line - `age · state · evidence` - sharing
  the body's line when both fit.
- Measured in `tests/rift_app_test.c` on the 200-message fixture, in the
  same pane counted the same way before and after (§37.6): the thread's
  scrolling area was 23.6 % of the display and is 54.3 %; **17 whole
  one-line messages above the composer where there were 11**;
  portrait 27 both times. `docs/apps/rift/landscape-comms-long.png` and
  `landscape-comms.png` are the frames, `landscape-comms-details.png` the
  pane open.
- Not taken: the body type stays sans 16 and the tabs stay in a row of
  their own rather than in the thread's header; each is a further row and a
  decision the owner has not made.

### 37.3 Identity accents

A small palette in the theme engine for what is *somebody*, so the same one
keeps the same colour wherever it is shown.

- **Eight hues** (`pos_identity_rgb`, `ui/pocketui/pos_theme.c`; `POS_IDENTITY_COUNT`):
  coral `#f2917f`, orange `#e8ac6a`, gold `#d9cb6e`, green `#9fd08a`, teal
  `#74d1c4`, sky `#86bff0`, violet `#b7a8f2`, pink `#e89dd2`. They are the
  package's, not a theme's: a contact is the same contact whatever theme the
  reader chose. They follow the display mode as the package hues of §31 do
  (Night dims and warms, Outdoor lifts toward white).
- **Contrast**: every hue ≥ 4.5:1 on `bg`, `surface` and `surface_raised` of
  every theme in Normal and Outdoor; in Night at least as far from black as
  that theme's `text_secondary` (`tests/theme_test.c`, 6 themes × 3 modes).
- **Keyed by a hash** (FNV-1a, `rift_ident_hash`) of what identifies them,
  reduced modulo the palette - never allotted in order, so two Doors holding
  the same key show the same colour, and a list re-ordering changes nothing.
- **Who gets one, and where** (docs/apps/RIFT.md, "Who is who"):

  | | keyed on | shown as |
  | --- | --- | --- |
  | a channel | its on-air hash (the name until known) | a 3 px mark at the left of its conversation row |
  | a contact (chat node) | its public key | the mark on its node row and its conversation row |
  | a room | its public key | the same |
  | a channel sender | the name it claims | the name beside its message, and the message's 2 px rule |
  | a repeater, a sensor | — | none: infrastructure stays neutral |
  | a node of unreported type | — | none on NODES; its conversation still has a mark |

- **Rules**: an accent, never a fill; the name is always printed and the
  colour never carries a state (handoff §5 - own messages keep the
  `accent_primary` rule, a direct peer heard direct keeps `radio_rx`, the
  warn word keeps `status_warn`). The mark is a `rift_vrule` in an identity
  hue (`rift_vrule_set_identity`), 3 px wide, full row height; a row with
  none keeps the object and draws nothing, so columns line up. The sender
  label is a colour-only style (`pos_style_identity`) over the caption role.

### 37.4 The traffic graph

Redesigned 2026-11-16 at the owner's request: a live instrument where there
were twenty plain bars. On ACTIVITY, the first panel (MESH ACTIVITY), in both
orientations (`ui/rift_graph.c`, `rift_air.c`; docs/apps/RIFT.md, "Heard on
air, live"):

- **Two tiers in one custom-drawn object of a fixed height** (172 px): a
  56 px **scope** of the last sixty seconds - a mark per frame, across by
  time, up by measured RSSI, sized by bytes - over a 92 px band of **sixty
  bars** covering twenty minutes or five, with a time axis under them.
- **A mark counts or measures what the service reported**: every
  `mesh.activity` of `kind: "rx"` with a `mono_ms`. Nothing sent by this
  device is in a bar (a transmit is an upright mark on the scope, in
  `radio_tx`); nothing is inferred.
- **Colour is the packet type's**, from the packet palette
  (`pos_packet_rgb`, pos_theme.h): CoreScope's type colours, value for value.
  This is the one place RIFT draws a colour that is not a theme token, and
  it is the theme engine's to hold, not RIFT's: like the identity accents
  (§37) the palette is the package's, the same in every theme, and follows
  the display mode. The legend names every type in words with its count; the
  swatch only agrees with the word.
- **Motion says something or is not there**: bars scroll with the clock and
  grow to a new count; a frame arrives with a ripple; a sweep crosses the
  scope only while the radio is listening. Reduced motion (§12) removes all
  of it.
- **The scale moves in steps** (4, 8, 12, 20, 40, ...), printed on the band,
  so a bar's height is steady between them; any frame at all is at least a
  3 px tick.
- **Two things can be pressed**: the graph (or its action) turns the span
  between twenty minutes and five; a name in the legend shows that type
  alone. Neither changes anything but the drawing.
- **Cost**: about 15 frames a second while on screen, from an LVGL animation
  on the object; a frame repaints the scope tier only, and the bars only
  when they moved by a pixel. 3.4 KB of slots in the model.
- Its captions are the caption role at Small at every text size (§46.4).

### 37.5 Capacity

| | was | is | why this and not more |
| --- | --- | --- | --- |
| nodes (`RIFT_MAX_NODES`) | 256 | **1000** | 832 B a node, 832 KB; a repaint 0.53 ms and the order 0.16 ms on the host (§37.6). The service holds 256 (KNOWN_ISSUES). |
| conversations (`RIFT_MAX_CONVERSATIONS`) | 64 | **256** | a read mark each (about 100 B) and a 200 B copy in the list; the list is virtual now (`ui/rift_conv_list.c`, a pool of at most 40 rows over a spacer, like NODES), so 256 costs no objects and no repaint - the same 27 rows are built for 5 or 256 in portrait |
| messages (`RIFT_MAX_MESSAGES`) | 256 | **512** | 608 B a message, 311 KB; the thread window (`RIFT_THREAD_ROWS` 64) is unchanged |

The list stays virtual (31 rows in portrait, 35 in landscape, whatever the
count), selection stays a key, a re-ordering rebinds and rebuilds nothing.
What changed underneath: the order is a merge sort (the insertion sort was
quadratic against a cache the service lists oldest first - half a million
comparisons a second at a thousand), and a snapshot's membership test is a
binary search over its sorted keys rather than a walk of it per held node.

### 37.6 Measured (host, `tests/rift_app_test.c`, 2026-09-27)

| | before (256 / 64 / 256) | after (1000 / 128 / 512) |
| --- | --- | --- |
| landscape thread, whole one-line messages | 11 | **17** (14 with the first round's spacing alone) |
| landscape thread area, share of the display | 23.6 % (520 × 318) | **54.3 %** (932 × 408) |
| portrait thread, the same | 27, 56.5 % | 27, 56.5 % |
| NODES repaint, every node held | 0.29 ms | 0.5–0.9 ms (31 rows built both times) |
| ordering every node | — | 0.16 ms |
| `struct rift_model` | ~365 KB | 1142 KB |
| test process max RSS | 11.5 MB | 12.0 MB |
| conversation rows built for 256 conversations, portrait | one each (would be 256) | 27 |
| COMMS repaint, 200-message thread open | 2.8 ms | 9.9 ms (the header's route chain and 27 pooled rows rebound each pass) |

The C908 is slower by a factor nobody has measured; nothing in §37 has run
on a board.

### 37.7 Acceptance

Unit A: landscape COMMS with a real channel open and a dozen messages,
counted against the same thread on `v0.1.0`; the identity marks on NODES,
COMMS and a channel thread, and that a repeater has none; the graph with a
real mesh over twenty minutes, the peak against the feed; a 256-node table;
both orientations; the owner's eyes. Then the owner's word.

The gate ran on unit B instead of unit A, which was unreachable
(docs/hardware/RIFT_UI_DENSITY_GATE.md, PASS on `7c9e26b`): the scale load
came from a non-transmitting stand-in on meshcored's socket, and the real
meshcored was restored afterwards. On the board the landscape thread holds
17 whole messages in about 52 % of the display.

Amendment U (§37) ACCEPTED 2026-09-28 on the unit B gate of `7c9e26b`, with two recorded limits: conversation names truncate in the narrow landscape list, and the 256-conversation bound can omit older conversations and channels.

## 38. Amendment V — Vision [PROPOSED]

**PROPOSED 2026-09-28** on branch `feat/vision-app`, validated on the host
(§38.5), **not yet gated on unit A** (the unit was off the bench). It adds
one app and changes no existing screen; outside the app it adds a sixth
cell to DEVICE on the launcher (§38.4). Nothing in §1-§37 is renumbered.
The app is described in `docs/apps/VISION.md`; the camera ownership is
Camera's own (ADR-006), reused.

### 38.1 Components

Only existing parts and roles. The picture sits on a `POS_STYLE_SLAB` box;
in its place, a panel of `POS_STYLE_TITLE` and centred
`POS_STYLE_TEXT_SECONDARY` says what is happening. Over the picture: at
most 24 box outlines, each the §9 focus ring (`POS_STYLE_SELECTED`, the 2 px
accent outline) on an empty object, with a `POS_STYLE_CAPTION` tag on a
slab at its top edge (`#7 person 83%`); and the counting line, a 2 px
object filled like a primary button (accent). Under the picture one status
line in `POS_STYLE_TEXT_SECONDARY` (`POS_STYLE_STATUS_WARN_TEXT` for a
stall or a malformed tensor); two counter slabs in `POS_STYLE_VALUE`
(`DOWN 3`, `UP 1`); LINE and RESET as §7 secondary buttons at 64 px, TRY
AGAIN (CHECK AGAIN with no camera or model) primary in LINE's place, the
§9 disabled treatment while nothing can be counted. No new role, token or
colour.

Fullscreen (§30.8): the app declares NONE. The shell's header carries the
back slab and, at its right end, `SIMULATED` whenever the pictures come
from the fake backend.

### 38.2 Tall (portrait, 528 x 1116)

The picture across the full width in the turned preview's shape (9:16,
528 x 938 at most; it gives way to the controls' 220 px). Under it the
status line, then the two counters side by side, then LINE and RESET side
by side, each half the width.

### 38.3 Wide (landscape, 1192 x 452)

The picture at the full height, 16:9 (802 x 452), on the left. A column
on the right (at least 240 px): the status on two lines, the two counters
stacked, LINE, RESET.

The shape is chosen from the body (§21.2); the picture's shape follows the
way the unit is held. Every control is inside the box PocketUI's corner
rule leaves (§21.3).

### 38.4 Launcher

Vision is the eighteenth app: DEVICE, after Recorder, in the `ai` hue
(the first app in it besides Clock), with a first-party icon - an eye,
drawn in the repository in the extension's line language
(`docs/design/doors-app-icons/svg/vision.svg`) through Zabbix's and
Browser's pipeline. DEVICE takes a sixth cell; in portrait that is a second
row of two, in landscape the second line it already has. Place and icon
are for the owner to confirm.

### 38.5 Validation on the host

`tests/vision_model_test.c` (both shapes, corners, touch targets, every
state's words), `tests/vision_session_test.c` (the screen's data path
against the real helper), `tests/vision_lint.sh`, and the launcher, icon,
chrome and art suites with eighteen apps.

### 38.6 Unit A gate (before acceptance)

The build's identity first. Both orientations: Vision in DEVICE; the
picture upright with boxes on real objects that follow them and keep their
ids; a crossing counted in the right direction on ACROSS and on DOWN;
RESET; the stalled and the no-model states; repeated open and close, and
Camera afterwards; the frame rate, the KPU time and the helper's CPU and
memory in the status line, against `top`.

### 38.7 Traffic mode [PROPOSED]

**PROPOSED 2026-09-28** on branch `feat/vision-traffic` (from v0.2.1).
The same screen gains a second mode and its controls; no new role, token
or colour, nothing outside the app changes (`docs/apps/VISION.md`,
"Traffic mode").

- **Buttons.** A MODE button, first, that reads the current mode (`DETECT`
  or `TRAFFIC`) and cycles it. DETECT keeps LINE and RESET after it (three
  buttons); TRAFFIC has LINE, SPEED (`SPEED: OFF / NARROW / WIDE`), DIST
  (`DIST: 10 m`) and RESET (five). All §7 secondary buttons at 64 px, TRY
  AGAIN in LINE's place as before. Tall: rows of three across the width
  (165 px each on the reference panel); wide: rows of two in the 374 px
  column. The layout is computed for the mode's button count and status
  lines, so a mode change is a layout change.
- **Status.** One line in DETECT as before. Three in TRAFFIC (four in the
  wide column), `POS_STYLE_TEXT_SECONDARY`, centred: `24.1 fps  KPU 20 ms
  3 tracks  12 total`; `car 5  truck 1  bus 0  moto 0  bike 2  person 4`;
  `SPEED 43.2 km/h  last 40.1  max 51.0  (10 m)` (or `SPEED --` with the
  last and the highest, or `SPEED off  (10 m)`).
- **Counters.** In TRAFFIC the two `POS_STYLE_VALUE` slabs read
  `IN (DOWN) 4` and `OUT (UP) 2` (`LEFT`/`RIGHT` on the DOWN line). In
  the wide column they now sit side by side (179 px each) in both modes,
  which gives the column the room the three button rows need.
- **Over the picture.** The two speed lines are 2 px objects filled like
  the TX chip (`POS_STYLE_CHIP_TX`), parallel to the counting line at 40 %
  and 60 % or 25 % and 75 %; the counting line stays accent. A box tag in
  TRAFFIC reads `#7 car > 43%` - an ASCII `<` `>` `^` `v` for the way it
  has gone - and `#7 car > 43.2 km/h` once measured.
- **Picture share on the reference panel.** Portrait TRAFFIC: 436 x 776
  of 528 x 1116 (57 %); landscape: 802 x 452 as before. Both shapes in
  both modes are held by `tests/vision_model_test.c` (inside the safe box,
  touch minimum, no overlap, the frame's shape, most of the body).
- **Gate:** docs/hardware/VISION_TRAFFIC_GATE.md on unit B, then the
  owner's word.

### 38.8 Pixel modes: COLOR, EDGE, TRACE [PROPOSED]

**PROPOSED 2026-09-28** on the same branch, after TRAFFIC. MODE cycles on
from TRAFFIC through COLOR, EDGE and TRACE and back to DETECT. In these
the detector idles and the helper works on the preview picture itself
(`docs/apps/VISION.md`, "Optional modes"); the counting and speed lines
and the counters are hidden (the counter slabs read `-`).

- **COLOR:** MODE, SAMPLE, TOL (`TOL: LOW / MED / HIGH`). SAMPLE takes the
  colour at the picture's middle; a tap on the picture takes it there
  (the picture box is clickable in this mode only). Matches are painted
  green on the picture (magenta for a greenish target) by the helper; a
  12 px accent square marks their centroid. Status:
  `10.0 fps  12 ms  #C81E1E  match 12.3%  at 150,80`, or `Tap the
  picture or SAMPLE to pick a colour`.
- **EDGE:** MODE, EDGE (`EDGE: SOFT / HARD`): the picture is its edge
  magnitude in grey, or black and white. Status: `10.0 fps  14 ms  edges
  8.1%  soft`.
- **TRACE:** MODE, LINE (`LINE: DARK / LIGHT`): the dominant dark or
  light line, its centroids marked in yellow on the picture. Status:
  `line left 12%  leans right 45%  300 rows`, or `no dark line`.
- The two-button and three-button layouts are the existing grid with one
  status line (`tests/vision_model_test.c`, portrait and landscape).
- Pictures reach the screen at the preview rate (at most 10 a second) as
  in every mode; the helper's pass costs are in the status's ms.

### 38.9 Mode groups, the sheet, stored settings [PROPOSED]

**PROPOSED 2026-09-29** on branch `feat/vision-next`. MODE no longer
cycles: it opens the **mode picker**, and TRAFFIC's own choices move from
the button row into its **setup**. Both are one new arrangement of
existing parts, **the sheet**; no new role, token or colour.

- **The sheet** is a panel exactly over the picture: a `POS_STYLE_SLAB`
  object, opaque, square-cornered, that takes the taps it covers. Inside,
  16 px in: a `POS_STYLE_TITLE` line (`MODE`, `TRAFFIC SETUP`), then up to
  five rows, each a `POS_STYLE_CAPTION` caption and up to three §7 buttons
  at 64 px. The choice in force is the primary button; the others
  secondary; a value on show that is not a choice (the distance) is a
  primary button that takes no tap. On a picture 640 px wide or more (the
  landscape picture) the caption stands in a 200 px column left of its
  row; narrower (portrait) it stands above it. Three places per row
  whatever the row holds, so every row's choices line up in columns.
- **The picker** has a row per group that has something to offer:
  GENERAL (DETECT, TRACK), ROAD (TRAFFIC), PEOPLE (FACE, RECOGNIZE), TEXT
  (READ), TOOLS (COLOR, EDGE, LINE TRACE). A mode is listed only when the
  helper says it can run it (its `caps` line): a mode whose model is not on
  the unit never appears, and a group with nothing left is not shown.
  Choosing closes the picker; MODE, primary while the picker is open,
  closes it too.
- **Buttons per mode.** DETECT: MODE (one, the full width or the column).
  TRACK: MODE, LINE, TRAILS (`TRAILS: ON / OFF`), RESET. TRAFFIC: MODE,
  SETUP (`DONE`, primary, while the setup is open), RESET. COLOR: MODE,
  SAMPLE, TOL. EDGE: MODE, EDGE. LINE TRACE: MODE, LINE. When Vision has
  stopped, TRY AGAIN (CHECK AGAIN) is the one button, in the first place.
- **TRAFFIC's setup:** DETECTION RANGE (`NEAR / NORMAL / FAR`), COUNT LINE
  (`OFF / ACROSS / DOWN`), SPEED LINES (`OFF / NARROW / WIDE`), DISTANCE
  (`<`, the distance, `>`), SHOW (`LABELS`, `SPEEDS`, `TRAILS`: toggles,
  primary when on). Five rows: the sheet's most.
- **Trails** are dots, 4 px squares filled like the counting line (the
  accent) at 60 % opacity, up to 8 per track behind its box: no role or
  colour of their own. TRAFFIC's status's three lines become the range and
  the rate, the last five minutes each way with their mean speed, and the
  same minutes by class (docs/apps/VISION.md, "Recent statistics").
- **Counters.** DETECT: `OBJECTS 3`, `CLASSES 2`. TRACK: `DOWN 3`, `UP 1`
  (`TRACKS 4` with the line off). TRAFFIC as §38.7. DETECT's box tags carry
  no id (`car 80%`); TRACK's and TRAFFIC's do.
- **READ, FACE, RECOGNIZE** (added 2026-09-30, same branch, same parts).
  READ: MODE, HOLD (`HELD`, primary, while held); its boxes carry the words
  read, its status up to three lines of text (`?` for what the fonts cannot
  draw); counters `LINES 3`, `SURE 97%`. FACE: MODE, RESET; tags `#3 face
  95%`; counters `FACES 2`, `SEEN 5`. RECOGNIZE: MODE, ENROL (`STOP`,
  primary, while enrolling), FORGET (`SURE?`, primary, for four seconds
  after a first tap; disabled with no owner); tags `#3 OWNER 91%` / `#4
  unknown 48%` / `#5 face` (not yet compared); counters `FACES 2` and
  `OWNER: HERE` / `OWNER: -` / `NO OWNER` / `VIEW 2/5`; a two-line status
  that says what enrolment wants and that faces stay on the unit.
- **Stored.** The mode and each mode's choices are kept between opens
  (`$POCKETOS_STATE_DIR/vision/settings.v1`, docs/apps/VISION.md), per
  mode: TRACK's line and TRAFFIC's line are two settings.
- **Validation:** `tests/vision_model_test.c` (the sheet in both shapes
  for the largest picker and five rows of three: inside the picture, touch
  minimum, no overlap), `tests/vision_settings_test.c`,
  `tests/vision_shell_test.sh` (the real shell, both orientations: the
  picture, the picker and the setup covering it, a stored mode obeyed).

### 38.10 Keys and the external display [PROPOSED]

**PROPOSED 2026-10-10** on branch `feat/vision-hdmi`. Vision on an HDMI
monitor (docs/hardware/HDMI_OUTPUT.md §10), where the board has no touch
and the keyboard base is the way in. No new role, token or colour.

- **Keys.** Every control is already a button, so the keyboard reaches
  all of Vision through them. The arrows move a **focus ring** - the 2 px
  `focus` outline of §9 (`POS_STYLE_SELECTED`) on the button - to the
  nearest button that way: over the open sheet's choices while a sheet is
  open, else over the mode's buttons (or TRY AGAIN alone). Enter presses
  the button with the ring as a tap would; a button that takes no tap
  takes no Enter. Esc, or Back (the BOOT key), closes an open sheet; at
  the top, Back is the shell's. The ring appears with the first key and
  not before, so a touch-only screen never shows it; it stays on its
  button while the screen repaints, and goes to the first choice when a
  sheet opens or closes.
- **The external display.** The monitor shows the shell at rotation 0 in
  its own mode (1920 x 1080 proven), landscape, with no corner insets: the
  wide shape of §38.3 on a larger body. The picture keeps the preview's
  bound of 1024 px a side. The picture is turned upright by how the **unit**
  is held, not by the monitor - the rotation the panel would be given by
  the orientation mode and the keyboard (`hold_rotation`, app.h) - so a
  unit standing on its keyboard base shows the scene as it does on its own
  panel in landscape. Camera follows the same rule. The monitor is never
  turned, so a change of hold (the keyboard attached or removed, the mode
  changed) is followed by the open Vision or Camera screen itself: the
  picture takes the new shape and the helper the new turn, with no
  restart. Settings says what the mode does there: it sets the hold, not
  the screen.
- **Portrait-only apps on the monitor** (Timber, Poker): a column the
  panel's width (568 px), centred, the body's height - the shape they are
  laid out for. The body is shorter than the panel's (1008 against 1160 at
  1080p): Poker's cards shrink together until the hand clears the board
  (the panel's sizes unchanged); Timber keeps its 672 px viewport and
  scrolls, its rule for a short body, and has no key control.
- **Validation:** `tests/vision_keys_test.c` (the moves over both shapes'
  buttons and a sheet's rows), the shell suites with an external display
  stood in by `POCKETOS_EXTERNAL_DISPLAY=1920x1080`, then the unit B gate
  (docs/hardware/VISION_HDMI_GATE.md).

## 39. Amendment W — Launcher folders (app groups) [PROPOSED]

**PROPOSED 2026-09-28** on branch `feat/launcher-app-groups`, validated on
the host (§39.6), **not yet gated on a unit**. It changes the launcher of
§31.3: an app may be shown behind a folder's cell instead of its own. One
folder exists, GAMES. Nothing in §1-§38 is renumbered, and no app outside
GAMES moves.

### 39.1 What a folder is

A folder is one cell on the launcher standing for several apps. Opening it
shows the folder's page; its apps are not on the launcher's own page. It
is the launcher's decision, like the group and the colour (§31.2): a
column in the launcher's table keyed by app id (`ui/shell/home_layout.c`),
so no app declares or knows where it is shown. Only GAMES exists: Fleet,
Radar and Timber, and PG Solitaire, Blackjack and 2048 when that branch
joins (feat/games-solitaire-blackjack-2048, one row each). UTILITIES,
RADIO, SYSTEM or MEDIA would each be one more enum value, one more row of
the folder table, a portal icon, and the column set for its apps - nothing
in the launcher itself changes.

- The folder's cell sits where its first installed app would have been:
  GAMES is PLAY's only cell.
- A folder none of whose apps is installed has no cell. One with a single
  app is still a folder, so an app is always found in the same place.
- An app not in this build (Zabbix with `-DPOCKETOS_WITH_ZABBIX=OFF`, a
  game not merged) is simply not in its folder.

### 39.2 The cell

A launcher cell like an app's (§31.3): the portal icon, here a first-party
gamepad in the games colour (`docs/design/doors-app-icons/svg/games.svg`,
drawn by `gen_doors_ui.py` as `icon-games`), and the folder's name,
"Games". Without the art: the empty portal with `LV_SYMBOL_PLAY`, as an app
without a mask gets its text icon. The press mark is the app cells'.

### 39.3 The folder's page

The launcher's glass on the home photograph (`ENV_*` roles only, no new
role, token or colour):

- the top row: the way back, the app header's 72 x 56 slab (§7) in
  `ENV_PANEL`, with `LV_SYMBOL_LEFT`; the folder's name beside it in
  `ENV_TITLE`, stopping short of the status cluster (§36);
- one panel captioned in the package's capitals ("GAMES"), holding the
  apps' cells in the table's order: four across in portrait, the panel the
  launcher's width; in landscape as many as fit a row (up to nine), the
  panel exactly as wide as its cells and centred;
- a folder with more apps than the screen holds grows past it and the
  page scrolls, as the launcher does (§31.3). Nothing is shortened.

The page is built when the folder opens and deleted when it closes, with
the art its cells loaded; one folder is open at most. No object of a
closed folder exists.

### 39.4 Going in and out

- Opening an app from the folder's page, then coming home (the app
  header's back slab, `shell.home`) comes back to the folder's page.
- The folder's back slab, Esc or Backspace go back to the launcher's page,
  the focus on the folder's cell.
- A rotation restart (§21.4) comes back in the folder that was open
  (`DOORS_LAUNCHER_FOLDER`, beside the lock's own mark); a cold start is on
  the launcher's page.
- Lock and Controls cover the folder's page as they cover the launcher and
  leave it as it was.

### 39.5 Keys (§17.4)

At home the launcher is the focused object: the shell gives it the keys
when home shows and takes them away while an app or Controls covers it.
The first arrow shows where the focus is - the press mark, drawn on the
focused cell - without moving it; then Left and Right step through the
page's cells in order and stop at the ends, Up and Down go to the nearest
row above or below and the cell nearest in x there (crossing panels as the
eye does), and stop at the top and bottom rows. The focused cell is
brought into view; on the first row the page scrolls to its top. Enter (or
Space) opens the focused app or folder. A tap moves the focus to the cell
tapped and hides the mark until the next key. Nothing opens, closes or
moves the LVGL focus inside the event that asked for it: the launcher does
it on the next timer pass (the lesson of RIFT's COMMS work).

### 39.6 Validation on the host

`tests/home_layout_test.c` (the table's folder column; the launcher's page
with and without games, one game, a game not installed; the folder's page
for 0 to 48 apps in both orientations: inside its panel, no overlap, touch
minimum, clear of the cluster, scrolling exactly when it runs past the
foot), `tests/home_folder_test.c` (the running launcher under a pointer
and the key stream: taps, keys and their edges, focus coming back,
thirty-three games scrolling into view, landscape, fifty open/back rounds
and twenty rebuilds holding no more objects or art; four mutants of
`home.c` each caught), `tests/launcher_folder_shell_test.sh`
(shell.folder, a game opened from the folder coming home to it, Controls
and the lock over it, forty rounds, the restart in both orientations,
screenshots), and the launcher, art and chrome suites with sixteen cells.

### 39.7 Gate (before acceptance)

On a unit, the build's identity first. Both orientations: one Games cell
in PLAY and no game cell on the launcher; Games opens by touch and by the
keyboard base; every game there; open two games and come home to Games
each time; back to the launcher with the focus on Games; rotate inside
Games; repeated open and close without a crash, and the shell's RSS and
`art.bytes_held` flat.

## 40. Amendment X — MP3 [PROPOSED]

> The screen of this section is replaced by §62 (RetroAmp, ACCEPTED
> 2026-12-02). §40.4 stands.

**PROPOSED 2026-09-29** on branch `feat/audio-player`, validated on the
host (§40.5). It adds one app and changes no existing screen; outside the
app it adds a cell to DEVICE on the launcher (§40.4). Nothing in §1-§39 is
renumbered. The app is described in `docs/apps/MP3.md`; its audio follows
Recorder's ownership (ADR-010), reused.

### 40.1 Components

Only existing parts and roles. A deck and a list, as Recorder's:

- **Deck.** A `POS_STYLE_CHIP` (`READY`, `OPENING`, `PLAYING` - the
  CHIP_ACTIVE fill - `PAUSED`, `STOPPED`) with the place in the folder at
  the right in `POS_STYLE_CAPTION` (`3 / 9`). The title in
  `POS_STYLE_TITLE` and under it the artist in `POS_STYLE_TEXT_SECONDARY`,
  one line each, cut with dots: the file's own tags, else the file name and
  its folder. The progress: a 16 px `POS_STYLE_SLAB` bar filled like the
  active chip, inside a 64 px touch target the width of the deck; a tap or a
  drag previews the place under the finger (the elapsed time follows it)
  and lifting seeks there. Elapsed and length in `POS_STYLE_VALUE` at its
  ends (`--:--` when the length is not known). PREV, PLAY/PAUSE (§7
  primary) and NEXT in one row; STOP, `VOL -`, the level in
  `POS_STYLE_VALUE` (`70 %`, `MUTED`, `NO AUDIO`) and `VOL +` in the next;
  all 64 px, the §9 disabled treatment when a control can do nothing. One
  status line in `POS_STYLE_TEXT_MUTED`, the warn and error text roles for
  a muted sound or a file that cannot be played.
- **List.** UP (§7 secondary, 64 px) and the place and folder in
  `POS_STYLE_CAPTION` (`LIBRARY` at the places); under it the one part that
  scrolls (§17.1): rows on `POS_STYLE_SLAB`, at least 64 px, the name in
  `POS_STYLE_TEXT_PRIMARY` and a `POS_STYLE_CAPTION` line - a place's
  folder, `Folder`, or a file's size (`NOW` before it on the current track,
  whose row also carries the §9 focus ring, `POS_STYLE_SELECTED`).

No new role, token or colour. Fullscreen (§30.8): the app declares NONE;
the shell's header carries the back slab and, at its right end, `PLAYING`
while music plays.

### 40.2 Tall (portrait, 528 x 1116)

The deck across the full width at its content height (about 430 px),
then UP and the caption, then the list to the foot.

### 40.3 Wide (landscape, 1192 x 452)

The deck, 560 px wide, at the left with 8 px between its rows (12 px in
portrait) so that it fits the height; UP, the caption and the list in the
rest. The shape is chosen from the body (§21.2), never from the
orientation itself; every control is inside the box PocketUI's corner rule
leaves (§21.3).

### 40.4 Launcher

MP3 is the twenty-third app: DEVICE, after Vision, in the `apps` hue, with
a first-party icon - two beamed eighth notes, drawn in the repository in
the extension's line language (`docs/design/doors-app-icons/svg/mp3.svg`)
through the Zabbix, Browser and Vision pipeline. DEVICE takes a seventh
cell. Place and icon are for the owner to confirm.

### 40.5 Validation on the host

`tests/mp3_app_test.c` (both shapes, idle and playing, corners, touch
targets, overlap, the screen fitting its body; the places, a folder and
UP; play, pause, next, previous, stop, a tap and a drag on the progress,
the volume steps, a folder to its end, rotating while playing, twenty
opens and closes and the heap), `tests/mp3_shell_test.sh` (the real shell
in both orientations), `tests/mp3_ctl_test.c` (every state's words),
`tests/mp3_lint.sh`, and the launcher, icon, chrome and art suites with
twenty-two apps.

### 40.6 Gate (before acceptance)

On a unit, the build's identity first: MP3 in DEVICE; a local MP3 heard;
pause and resume; next and previous; the volume steps heard; the screen
responsive while playing; leaving the app while playing silences it;
reopening; another app afterwards; no shell or service restart
(`docs/hardware/MP3_GATE.md`).

## 41. Amendment Y — Video [PROPOSED]

**PROPOSED 2026-09-29** on branch `feat/video-player`, validated on the
host and gated on unit B in landscape (docs/hardware/VIDEO_GATE.md). A new
app; nothing in §1-§40 changes or is renumbered. Behaviour and architecture:
docs/apps/VIDEO.md; ownership: ADR-012 (PROPOSED).

### 41.1 Place and chrome

DEVICE, after Vision and MP3, in the tools colour; its icon is first-party, a
screen with a play triangle in the extension's line language
(`docs/design/doors-app-icons/svg/video.svg`; for the owner to confirm).
Chrome NONE (§30.8) and header NONE_LANDSCAPE (§37.2): in landscape the
app has no shell header, so the list draws its own back slab and
fullscreen is the whole panel; portrait keeps the shell's header. The app
zeroes the body's padding and puts the 20 px back itself, as RIFT does.

### 41.2 The list

A title row (landscape: back slab, "Video - N videos"; portrait: "N
videos") with RESCAN at its right, then one 64 px slab row per file: the
name (dotted when long) and its size. An empty folder says "No videos yet"
and where to copy MP4 files.

### 41.3 The player

The picture's frame is a slab; the picture is fitted and centred in it,
never enlarged, and the slab shows around it. Until the first picture, and
on an error, a title and a line of detail stand in the frame.

- Landscape: the frame at the left, full height less the bar; a 208 px
  column at the right with BACK, PLAY/PAUSE, STOP, FULLSCREEN (64 px each)
  and under them the file name and the status (Playing, Paused, Stopped,
  Ended, the sound's word when there is one: No sound, Muted, Sound busy).
- Portrait: the frame across the width, under it the name and status, the
  bar, the times, and one row of four buttons: BACK, STOP, PLAY/PAUSE,
  FULL.
- The bar: a 10 px track (slab), the played part and a 26 px round knob in
  the primary accent, a 40 px touch rect; elapsed at its left, the length
  at its right (`m:ss`, `h:mm:ss` from an hour; `--:--` when unknown).
  Pressing or dragging shows the target; release seeks.
- PLAY/PAUSE is the primary button; the others are secondary. PLAY and STOP
  are disabled while opening and in an error.
- A tap on the picture plays or pauses.

### 41.4 Fullscreen

FULLSCREEN (landscape) or FULL (portrait) gives the frame the whole body;
no control is shown; a tap on the picture comes back. The controls do not
hide by themselves in v0.1.

### 41.5 Keys

None in v0.1 (Space for play and pause is the first candidate).

## 42. Amendment Z — Launcher favorites and Utilities [PROPOSED]

**PROPOSED 2026-09-29** on branch `feat/launcher-favorites-utilities`,
validated on the host (§42.6), gated on unit B only as §42.7 records. It
changes the launcher of §31.3 and §39 in two ways and adds no role, token
or colour: the first three places are the owner's favorites, and a second
folder, UTILITIES, holds seven everyday tools. GAMES (§39) is unchanged.

### 42.1 The launcher's page

In order: the header (§31.3), a FAVORITES panel with three cells, then the
groups as before. With today's twenty-four apps:

| Panel | Cells |
| --- | --- |
| FAVORITES | three slots |
| CONNECTIONS | RIFT, Radio, Wave, Zabbix, Browser |
| WORKSPACE | Utilities (folder), DeskBuddy |
| PLAY | Games (folder) |
| DEVICE | Settings, System, Vision, MP3, Video |

Sixteen cells in all, three of them favorites and two of them folders. The
same order in both orientations: in portrait the favorites are the first
row and the page scrolls (DEVICE is below the fold); in landscape the
panels wrap as before (§31.3) and FAVORITES leads the first line, with
CONNECTIONS and WORKSPACE, then PLAY and DEVICE; it scrolls 70 px to its
footer, as it did.

### 42.2 UTILITIES

A folder like GAMES (§39.1-39.5): one more enum value, one more row of the
folder table, a portal icon (a first-party toolbox,
`docs/design/doors-app-icons/svg/utilities.svg`, drawn as `icon-utilities`
in the tools colour; `LV_SYMBOL_SETTINGS` on the empty portal without the
art) and the folder column set for its apps. It holds, in this order,
Clock, Calendar, Calculator and Notes (WORKSPACE) and Files, Recorder and
Camera (DEVICE); its cell is WORKSPACE's first, where Clock was. The table
rows of those seven were reordered to give that order; no other app moved.
Zabbix, Vision, RIFT, DeskBuddy, MP3 and Video stay on the launcher's page.

### 42.3 Favorites

- A slot is a launcher cell like an app's. An empty one is the empty
  portal and a plus, and the label "Add", all at 60 % opacity. A set one
  is the app's own cell (its portal icon, its name, its press mark).
- A favorite is a second way to an app, not a move: the app keeps its own
  cell, or its folder's. An app is a favorite once.
- Tap a set slot: the app opens. Tap an empty slot, or long-press any
  slot: the picker.
- The picker is a page like a folder's (§39.3): the back slab, "Favorite
  N", one panel captioned "CHOOSE AN APP" holding - when the slot holds
  something - a Clear cell (the empty portal with `LV_SYMBOL_CLOSE`,
  "Clear", dimmed) and then every installed app the other slots do not
  hold, each once, apps in folders included, in launcher order. Choosing
  one sets the slot (Clear empties it) and comes back to the launcher's
  page with the focus on the slot; the back slab, Esc or Backspace leave
  the slot as it was.
- Kept in settings.conf (`launcher_favorite_1` .. `_3`, the app's id; an
  empty slot has no key), read when the launcher is built: a shell restart,
  a rotation restart and a reboot keep them, and both orientations show the
  same three.
- Fails safe: a stored id of an app this build does not have is an empty
  slot that opens only the picker (the value is kept until the slot is set
  or cleared; the picker offers Clear for it); a stored value that is no
  app id is an empty slot. Both are logged. A settings file that cannot be
  written leaves the change on the screen until the shell stops, with a
  warning.

### 42.4 The long press

LVGL's own: `LV_EVENT_LONG_PRESSED` on the slot's cell after 400 ms
(`LV_INDEV_DEF_LONG_PRESS_TIME`), which LVGL never sends once the finger
has started to scroll the page. The picker opens on the next timer pass
(§39.5: nothing opens inside the event that asked for it), and the finger
is ignored until it lifts (`lv_indev_wait_release`): LVGL sends CLICKED
after a long press, and without that the release would open the slot's app
or land on the picker now under the finger. No timer of the launcher's own,
nothing global; only the favorites' cells listen for it.

### 42.5 Keys (§17.4, §39.5)

The first row is the favorites, so the keys reach them as any cell: Up from
CONNECTIONS, Left from RIFT. Enter on a set slot opens its app; on an empty
slot, the picker. E (the keys' long press, since Enter acts on key-down)
opens the picker of the focused slot, and does nothing on any other cell.
In the picker the keys start on what the slot holds (Enter changes
nothing), Clear is the first cell, Esc or Backspace go back.

### 42.6 Validation on the host

`tests/home_layout_test.c` (the folder column with UTILITIES; its contents
and order; what stays on the page; GAMES unchanged; the favorites' settings
keys, the ids a slot takes, an app a favorite once, the picker's list; the
favorites' panel as the first row in both orientations),
`tests/home_folder_test.c` (the running launcher under a pointer and the
keys: taps and long presses on empty and set slots, assign, change,
duplicate refused, clear, the long press's release choosing and opening
nothing even held for 1.5 s, a scroll not a long press, Enter and E,
landscape, kept through rebuilds, missing and malformed ids, an unwritable
store, launchers torn down mid long press, thirty picker rounds with the
art falling back), `tests/launcher_favorites_shell_test.sh` (shell.favorite,
settings.conf, restarts in both orientations and by rotation, fail-safe
values, forty rounds), `tests/launcher_folder_shell_test.sh` (Utilities
over shell.folder) and the launcher, art and asset suites with thirteen
app and folder cells and twenty-seven icons.

### 42.7 Gate (before acceptance)

On a unit, the build's identity first. The favorites' row with three empty
slots; a long press sets one, a tap opens it, a long press changes and
clears it; a shell restart keeps it; Utilities opens with its seven tools;
Zabbix outside it; Games unchanged; both orientations usable; repeated use
without a restart of the shell, and its RSS and `art.bytes_held` flat.

## 43. Amendment AA — Terminal [PROPOSED]

**PROPOSED 2026-09-30** on branch `feat/terminal`. A new app; nothing in
§1-§42 changes or is renumbered. Behaviour and architecture:
docs/apps/TERMINAL.md; gate: docs/hardware/TERMINAL_GATE.md.

### 43.1 Place and chrome

A launcher app of its own, not in a folder (not in UTILITIES): DEVICE,
after System, in the tools colour. Its icon is first-party, a screen with a
prompt `>_` in the extension's line language
(`docs/design/doors-app-icons/svg/terminal.svg`; for the owner to confirm).
Chrome DEFAULT and header DEFAULT: the shell's header with its back slab and
the status cluster, as every tool has. The terminal is the body.

### 43.2 The grid

One custom-drawn object filling the body inside the corner clearance
(§21), 4 px in from its edge: cells of the monospace face of the caption
role (§4) without its letter spacing, 8 x 18 px (at Small; §49.1 gives
the other sizes, ACCEPTED). The default colours are
`bg` and `text_primary`; a program's eight colours are the identity accents
(§37: red 0, green 3, yellow 2, blue 5, magenta 7, cyan 4), black
`text_muted`, white `text_secondary`, bright forms and bold lighter by 30 %,
backgrounds half way to `bg`. The cursor is a block in `accent_primary`
with its character in `text_on_accent`; it does not blink. No colour of its
own (`tests/style_lint.sh`).

### 43.3 Keys and touch

The grid holds the focus and takes every key raw (pos_input's raw key
target): Tab, Esc and Ctrl chords go to the shell, not to focus, cancel or
the letter. Shift+Up and Shift+Down scroll half a screen; any other key goes
to the shell and returns the view to the live screen. A drag scrolls line by
line; a tap asks for the touch keyboard (Return inserts a line break) when
the keyboard base is not attached.

### 43.4 Hints

The header's hint says SCROLLBACK while the view is not live and ENDED
after the shell ended; the screen itself says how it ended, in reverse
video, and that Enter starts a new shell. The session row under the grid
and CLOSE SESSION: §49.2-§49.3 (ACCEPTED).

## 44. Amendment AB — The keyboard base's own keys and lights [PROPOSED; §44.1 ACCEPTED]

**PROPOSED 2026-09-30** on branch `feat/hardware-controls`. Nothing in
§1-§43 changes or is renumbered. Mechanism, evidence and the gate:
docs/hardware/HARDWARE_CONTROLS.md. §44.1 is ACCEPTED (below); §44.2 onward
remain PROPOSED.

### 44.1 What the keys mean [ACCEPTED]

**ACCEPTED 2026-10-03** by the owner: the keys' actions after the owner's
physical test of 2026-10-01 (docs/hardware/HARDWARE_CONTROLS.md: F1-F11,
microphone, LILYGO, light and Fn with a function key all OK), and the
long-press letters after the unit B hardware check of `doors-shell`
`582328c` and the merge to master (`1d2e26d`, PR #35).

The function row, the orange microphone key and the LILYGO key type
nothing; each carries one Doors action (`ui/shell/hw_actions.h`): F1 Home,
F2 Settings, F3/F4 keyboard light down/up, F5/F6 volume down/up, F7
screenshot, F8 Terminal, F9 RIFT, F10/F11 display brightness down/up,
microphone Wave, LILYGO Terminal. An app a key names opens through the
launcher's own path and is never opened a second time: the key on its own
app does nothing. Levels stop at their bounds and never wrap. While the lock
screen or an alert (§18.8) is up, keys that would open or leave an app do
nothing; the levels still work. With Fn held, a function key goes to the
Terminal (§43.3) as the key itself; everywhere else Fn changes nothing.

**Long-press letters (proposed 2026-10-03 on branch
`fix/rift-norwegian-input`, accepted with §44.1).** No keycap carries them, so in a text field A
and O held for the touch keyboard's hold time (400 ms, §17.3) open a small
row beside the field: å Å ä Ä æ Æ for A, ø Ø ö Ö for O, both cases always,
the first selected. Left and Right move, Enter types the selection, Esc or a
tap outside cancels, a tap on a letter types it, and any other key closes
the row and then does what it always does. A quick tap types a or o on its
release, never a letter and then the row. The field keeps the focus
throughout, and the letter reaches it as UTF-8 through the one stream
(§17.4). Anywhere but a text field, in the Terminal, and with Ctrl or Alt
held, A and O are plain keys. Mechanism: `ui/shell/kbd_picker.h`.

### 44.2 Back

Back is the header's back slab (§7), with one step before it: an app that
offers its own way out of a sub-page on screen (Settings' sheets, System's
Diagnostics, Zabbix's host detail, RIFT's node detail and sections,
DeskBuddy's panel) takes that way first. At the launcher it closes Controls,
a folder or the favorites' picker, as Esc does (§39, §42), and on the
launcher's own page it does nothing. No key of the base carries Back yet:
the top control it was meant for is unidentified
(docs/hardware/HARDWARE_CONTROLS.md §3), so Back is reachable through
`shell.action` only.

### 44.3 The confirmation flash

A level changed from the keyboard, and F7's result, are confirmed by one
line in the button label type on a slab (`POS_STYLE_SLAB`,
`POS_STYLE_BUTTON_LABEL`) centred under the header row, on the top layer,
for 1.2 s: `VOLUME 70%`, `BRIGHTNESS 40%`, `KEYBOARD LIGHT 60%` or `OFF`,
`SCREENSHOT SAVED`/`FAILED`. At a bound the flash still shows the level, so
a key that changed nothing says why. It takes no touch and no focus.

### 44.4 The indicator LEDs

Three LEDs on the base: Caps Lock, microphone in use, camera in use. The two
privacy LEDs follow the devices, not the apps: lit while any process holds
a capture stream or a camera capture node open, out within half a second of
the last one letting go, however it let go.

## 45. Amendment AC — Photo [PROPOSED]

**PROPOSED 2026-09-30** on branch `feat/photo-app`. A new app; nothing in
§1-§44 changes or is renumbered. Behaviour and architecture:
docs/apps/PHOTO.md; gate: docs/hardware/PHOTO_GATE.md.

### 45.1 Place and chrome

A launcher app of its own, not in a folder: DEVICE, after Video, in the
files colour (a library of files, as Notes and Timber). Its icon is the icon
extension's Gallery, a framed picture with a sun and hills
(`docs/design/brand/doors-icon-extension/svg/gallery.svg`), supplied with
the package and deferred until an app used it; the generator names its mask
`pos_app_icon_photo` (for the owner to confirm the place and the colour).
Chrome NONE and header DEFAULT, as Camera (§30.8, §34): no status cluster,
the shell's header with its back slab; the pictures take the height.

### 45.2 The screen

Exactly Camera's gallery (§34, docs/apps/CAMERA.md "The gallery"): the same
grid, photo view, three lines, buttons, slideshow and panels, from the same
code. Standalone, the gallery has no CAMERA button: on the grid the left
place of the button row is empty, on the empty library and the failure
screen there is no left button at all, and the shell's back slab is the only
way out. Nothing else differs.

## 46. Amendment AD — Text size and readability [ACCEPTED]

**ACCEPTED 2026-10-01** by the owner, on the unit B manual visual gate of
`doors-shell` and `pos-camera` 89297c0 (`docs/hardware/TEXT_SIZE_GATE.md`),
together with Fleet's compact exception (§46.4) and the limits of §46.8.
Steps T17-T20 were not logged as separate results.
**Proposed 2026-10-01** on branch `feat/text-size-accessibility`. A
system-wide text size, and three readability changes that hold at every
size. §3's table stays exactly as it is - it is now the Small column - and
§4's `text_muted` derivation changes (§46.7); nothing is renumbered.

### 46.1 The setting

**Text size: Small, Medium, Large.** Small is the default and is the Design
System as it was (§46.3). Medium makes reading text about a fifth larger,
Large about two fifths. It is one choice for the whole device: no app has a
size of its own, and there is no slider.

- Settings → Appearance, under Display mode: three buttons, SMALL, MEDIUM,
  LARGE, each label drawn in the button type of its own size, so the
  difference is seen before it is chosen; the current one is accented, as
  the display mode is (`pos_style_text_size_sample`).
- Stored as `text_size=small|medium|large` in settings.conf, through the
  shell (`pocketos_shell_set_text_size`, `shell.text_size`), so it survives
  a restart and a reboot. A stored value that is not one of the three
  starts the shell at Small, says so once in the log, and is left in the
  file until somebody chooses (the §8 rule, for type).
- It applies **live** (§46.6).

### 46.2 Semantic type roles

Every text style draws in one of these roles (`enum pos_type_role`,
`ui/pocketui/pos_theme.[ch]`); which role a style is, is pos_styles.c's
business, and no app names a size. Same faces as §3, no new family: the
Medium and Large sizes are the same IBM Plex Sans, Sans SemiBold, Mono and
Mono Medium, generated by `tools/design/gen_fonts.sh` like the others.

| Role | Face | Small | Medium | Large | Styles |
| --- | --- | --- | --- | --- | --- |
| body | Sans | 16 | 19 | 22 | `SCREEN`, `TEXT_PRIMARY/SECONDARY/MUTED`, `FIELD`, `FIELD_PLACEHOLDER` |
| label | Sans | 20 | 24 | 28 | `ROW_TITLE` |
| title | Sans SemiBold | 24 | 28 | 32 | `TITLE` |
| meta | Mono | 14 | 17 | 19 | `CAPTION`, `CHIP`; the status cluster's clock |
| button | Mono Medium | 16 | 19 | 22 | `BUTTON_LABEL` |
| value | Mono | 20 | 24 | 28 | `VALUE` |
| display-40, -48 | Sans SemiBold | 40, 48 | = | = | `HERO_40`, `HERO_48` |
| env-label | Sans | 20 | 22 | 24 | `ENV_TEXT`, `ENV_TEXT_SECONDARY` (launcher names, Controls, the date) |
| env-small | Sans | 16 | 19 | 22 | `ENV_TEXT_SMALL` (narrow launcher cells, Controls' values) |
| env-caption | Sans | 16 | 19 | 22 | `ENV_CAPTION` (group names) |
| env-title | Sans SemiBold | 40 | = | = | `ENV_TITLE` |

- Outdoor's 20 px body (§6) is a floor, not a size: body is never under 20
  in Outdoor, so Small Outdoor is exactly what Outdoor always was, and Large
  Outdoor is Large's 22.
- What does not scale: display numerals and the environment's clock digits
  (already large; larger would only push what is under them off the
  screen), the symbol glyphs (they are icons, §11), letter spacing, the
  36 px chip (its caption is re-centred in it at every size), and the
  layout constants of §7 - row heights and touch targets are what they
  were, and grow only where a row's text needs it (§46.5).
- No weight is added. Hierarchy is size and the semibold the titles
  already had; body, values and captions keep their weights.
- The launcher's names (env-label) grow less than reading text: a portrait
  cell is a fixed 124 px.

### 46.3 Small is the compatibility mode

At Small every shared style draws in exactly the font it did before this
amendment (checked font by font in `tests/text_size_ui_test.c`), and every
screen is laid out exactly as on master: the launcher, its two folders, the
favorites' picker, Controls and every app's first screen, in both
orientations - 62 screens - are pixel-identical to master's (b1691e3) with
everything of this amendment but §46.7 (the games at their fixed debug
seeds, Video and MP3 on one state path, as they differ run to run on master
too). Where Small differs from master it is §46.7's, and those are the same
at every size.

### 46.4 What keeps its size

The setting is for the system's own words. Some text is not the system's
to resize, or is better at one size:

- **Terminal**: the grid is the caption face at Small at every text size
  (`apps/terminal/terminal_app.c`). Its columns and rows are what the shell
  inside was told, and a grid that changed with an unrelated setting would
  reflow a running program. Terminal's own chrome follows. A terminal font
  size is a separate setting for later. *Replaced by §49.1 (ACCEPTED
  2026-10-02): the grid follows the text size in a face of its own, and
  the program is told its new size.*
- **Text on a live picture**: Vision's detection tags stay at Small
  (`pos_style_fixed_size`), so a larger size never covers what the picture
  shows. Camera and Photo draw no text over the picture.
- **A web page and a file's contents**: Browser's page text (and its
  picture notes) and Files' text viewer keep the size Small draws them at.
  A page is the page's; Browser has no page zoom yet, and when it has one it
  will be the app's own. Their bars, lists, buttons and messages follow.
- **Notes** is not in that list: the note's text is the user's own writing
  in a text field, the body role, and follows the size like every field -
  otherwise Notes would be the one place where what is typed does not get
  larger.
- **Fleet** (§28) keeps Small's type on all its screens - Command,
  Deploy, the Lobby, the battle, the Result, the chat - so each stays the
  one screen it is at Small: the board keeps its size and every control
  that plays the game, MULTIPLAYER included, is in view with nothing to
  scroll. At Medium the left column across the page ran MULTIPLAYER below
  its fold, so the game's own type does not follow the setting (a game
  board and its controls are laid out to fit exactly). What follows the
  size: the app header - the shell's, with the turn, WAITING, CONNECTING
  and the like in it - and the chat's history, a list that scrolls by
  nature. `fleet_app_hold_type()` holds the rest after each screen is
  built and after every refresh (`pos_style_hold_small()`, which recovers
  each object's role from its font and puts that role's Small font in
  front of it). At Medium and Large Fleet's body is pixel-identical to
  Small's; `tests/fleet_app_test.c` runs at all three sizes and checks each
  screen's controls are in view with nothing scrolled.
- **Launcher names** are one line; a name wider than its cell ends in "…"
  (the launcher's rule before this amendment). In landscape at Large
  "DeskBuddy" is the one that does.

`pos_style_fixed_size(role)` is the way to say "this keeps Small's size"
for one object: a font-only style added over the role;
`pos_style_hold_small()` says it for a whole screen.

### 46.5 Layout at the larger sizes

In order: let it grow, use the scrolling there is, wrap, make the row
taller, take away spacing that is not needed, and shorten with "…" only
where the screen already did. Never shrink the text back down. What the
sizes found, and the shared fixes (`ui/pocketui/pocketui.h`):

- A label in LVGL's dots mode with an automatic height does not shorten: it
  wraps, and a second line runs out of its row. `pocketui_label_fit(label,
  lines)` caps it at N lines of its own font, so it shortens on the last
  one; where the text fits it is as tall as it was. Used for RIFT's command
  line, System's values, Zabbix's list heading, Clock's alarm rows, Notes'
  list and Settings' Wi-Fi list (each as many whole lines as its row
  leaves); the launcher's names are one line. Files' status takes two
  lines: a message is a name and then the reason, and the reason must not
  be the part cut.
- A value given a fixed share of a row next to a key that grows ran into
  it. `pocketui_label_rest_of_row()` gives the value what the key leaves;
  System's network and service rows instead let the value take a line of
  its own when it does not fit, and the row grows from its 64 px.
- Widths measured once at Small are measured from the font now
  (`pocketui_text_width`, `pocketui_role_line_height`): MP3's volume,
  RIFT's panel captions (their height and their rise onto the rule),
  Zabbix's six-severities row (it goes three by two when "DISASTER" does
  not fit), Timber's tower view (it gives up what the rows above and below
  it took). Fleet's chat button and difficulty bar measure the same way,
  though with Fleet's type held at Small (§46.4) they keep Small's shape.

### 46.6 Live change, and the audit

A size change refills the shared styles at once - every label redraws in
its new font. On the shell's next pass, outside the event that asked, the
shell lays out again what it placed from font metrics: the status cluster's
reserve, the app header's room, the launcher (the page it showed, the
folder it had open) and Controls. An app open when the size changes over
IPC is opened again at the new size. Settings, where the size is chosen on
the glass, is not reopened: its panels are flex and lay themselves out
again, and what it shows is exactly what a Settings opened at that size
shows (`tests/text_size_shell_test.sh`, pixel for pixel).

`pocketui_audit()` measures a screen as LVGL laid it out and reports text
cut off, text shortened with "…", controls clipped where nothing scrolls to
them, things drawn over each other, and things with no size. The shell
runs it on request (`shell.audit`; `--audit` in the simulator).
`tests/text_size_layout_shell_test.sh` runs it on every registered app in
both orientations at every size, and holds Medium and Large to having
nothing clipped, overlapping or sizeless that Small did not have.

### 46.7 Readability at every size

Independent of the text size, and so visible at Small:

- **`text_muted`** is `mix(text_secondary, bg, 0.20)`, was 0.35. Muted text
  is still read - "This display has no brightness control", an empty list's
  note - and at 0.35 it was 3.4-3.9 : 1 on `bg`, under the 4.5 : 1 body text
  needs. Now 4.6-5.4 : 1 in Normal in every theme, still well below
  `text_secondary` (6.7-7.8), so it still reads as quieter. Night stays
  dim (about 2.4, was 1.9). `themes.json` and §5's table carry the values;
  `tests/theme_test.c` holds the floor.
- **Portal icons**: the app glyph is drawn 1.35 times as heavy (about 2 px
  at 96 px, was 1.5) and the app's colour stripe down the portal's left at
  60 % (was 40 %), so each portal reads as its app at a glance on the dark
  glass. Same package geometry, glyphs and colours; regenerated by
  `tools/design/gen_doors_ui.py` (`GLYPH_WEIGHT`, `ACCENT_OPA`).
- **The launcher's press and focus mark** is 3 px (was 2) and its underline
  2 px (was 1).

There is no high-contrast mode. One could be added the way the display
modes are: a rule in `pos_theme_resolve()` over the same tokens, selected
beside the theme and the text size, with nothing in an app to change.

### 46.8 Evidence and limits

What only the panel can show is listed in docs/hardware/TEXT_SIZE_GATE.md.
Known limits at Medium and Large:

- Photo and Camera's gallery, landscape at Large: the three lines about a
  photo are one line each in the 344 px side column, so a 28-character
  file name loses its extension to "…", and an undated photo's "Date
  unknown: the clock was not set" its last words. Portrait, Medium and
  Small show them whole.
- RIFT keeps its density (§37): its own fitting shortens names and
  details with "…" sooner at the larger sizes.
- The key/value rows of `pocketui_kv_row` shorten a value with "…" past 60 %
  of the row, as at Small; a long value (Radio's error text) is cut sooner.

## 47. Amendment AE — Launcher app groups, System in Settings [ACCEPTED]

**ACCEPTED 2026-10-01** by the owner, on the unit B gate of `doors-shell`
`11ab0d9` (`docs/hardware/LAUNCHER_APP_GROUPS_GATE.md`, seventeen steps
PASS), with Radio in Apps and the ESSENTIALS / FOLDERS captions (§47.1,
§47.2) as confirmed.
**Proposed 2026-10-01** on branch `feat/launcher-app-groups`, validated on
the host (§47.6) and **gated on unit B on 2026-10-01: PASS** (§47.7). It changes the
launcher's page of §31.3, §39 and §42 and where System is entered; it adds
no role, token, colour, folder mechanism or navigation stack. Nothing in
§1-§46 is renumbered.

### 47.1 The launcher's page

The page had grown to fifteen places in four groups and scrolled in both
orientations. It is now, in both orientations:

| Panel | Cells |
| --- | --- |
| FAVORITES | three slots (§42.3, unchanged) |
| ESSENTIALS | Terminal, RIFT, Browser, Settings |
| FOLDERS | Apps, Utilities, Games (folder cells) |

Ten cells; neither orientation scrolls. Portrait: three panels of one row
each, 124 px cells and 20 px labels as before. Landscape: the three panels
side by side on one line, 108 px cells (16 px labels, the narrow-cell rule
of §31.3), centred - no wrap. MORE (§31.2) stays for an app the table does
not name and is not drawn while empty.

The two group captions are new words for the two panels the requested
structure makes, chosen to say what each holds (one string table,
`home_group_name`); **the owner kept them on 2026-10-01**. CONNECTIONS,
WORKSPACE, PLAY and DEVICE are retired.

### 47.2 The folders

The existing folder mechanism (§39), one more folder - nothing else in the
launcher changed:

- **Apps** (new): DeskBuddy, MP3, Photo, Radio, Video, Vision, Wave, Zabbix -
  alphabetical by name. Its cell is the package's own Apps category glyph in
  the Apps colour (§31.2 reuses the package's category glyphs and hues),
  drawn by `gen_doors_ui.py` as `icon-apps`; `LV_SYMBOL_LIST` on the empty
  portal without the art. Radio was not named in the brief; it is the one
  app that would otherwise have had no place, and it joins Apps (**the owner
  confirmed this on 2026-10-01**). A build without Zabbix has seven apps in
  Apps.
- **Utilities** (§42.2): unchanged - Clock, Calendar, Calculator, Notes,
  Files, Recorder, Camera, in that order.
- **Games** (§39): unchanged - Fleet, Radar, Timber, Solitaire, Blackjack,
  2048, in that order.

Every app is in exactly one place - its own cell or one folder - except
System (§47.3). The folder cells come in the order of their first apps in
the table: Apps, Utilities, Games. Opening, going back, the keys, a rotation
restart in an open folder (`DOORS_LAUNCHER_FOLDER=apps`) and Lock and
Controls over a folder are §39.4-§39.5's.

### 47.3 System is Settings' page

System has no launcher cell. Settings' last panel, SYSTEM (under
Appearance, in the same column), holds one row: "System" over "About this
device, status, diagnostics, restart and power", with a chevron; a tap opens
System.

System stays an app of the shell's registry, unchanged, and the shell
presents it as Settings' page through one table (`app_pages` in
`ui/shell/shell.c`: `system` is a page of `settings`):

- no cell, no folder, not offered by the favorites' picker
  (`HOME_GROUP_NONE` in the launcher's table);
- its header is System's own (title "System"), and its way out is Settings:
  the header's back slab and Back (§44.2) open Settings; Back first closes
  Diagnostics, as before; Back in Settings goes home, as before; Home goes to
  the launcher's own page from anywhere;
- every other way in is kept and leads to the same place: Controls' "About
  DOORS" row and Power (§31.5), a favorite that already holds System,
  `shell.open`, `--open system`. Back from System is Settings whichever way
  it was opened;
- one level, from the table; no stack is kept. Settings opens System with
  `pocketos_shell_open_app()` (app.h), which the shell runs on its next timer
  pass, never inside the tap's event; the back slab of a page defers the
  same way. Settings is built afresh when it comes back, at the top of its
  page (it keeps nothing; §24).

Why an app and not a panel inside Settings' own screen: System's screen,
its Diagnostics page, its power confirmations and its polling stay exactly
as accepted (§25), every existing way in keeps working, and the header names
the page the reader is on.

### 47.4 Favorites

Unchanged in form and in storage (§42.3): a slot holds an app id in
settings.conf, never a place. A favorite that holds an app now in a folder
shows that app and opens it directly; coming home from it is the launcher's
page, not the folder. A favorite that holds System is still shown and opens
System, whose way back is Settings; the picker does not offer System for a
new choice. Folder ids (`apps`, `utilities`, `games`) are no app and are
refused.

### 47.5 Keys (§17.4, §39.5, §42.5)

Unchanged rules; the rows are now the favorites, ESSENTIALS and FOLDERS. In
portrait, Up from a folder cell is the essential above it (Games -> Browser),
and the top row is the favorite nearest in x. In landscape everything is one
row: Left and Right walk it, Up and Down stay.

### 47.6 Validation on the host

`tests/home_layout_test.c` (the table: what is placed and where, System
nowhere, each folder exactly and in order, no app in two places, favorites
by id, the picker without System; the page's geometry in both orientations,
also above the keyboard), `tests/home_folder_test.c` (the running launcher
under a pointer and the keys: the ten cells, Apps, Utilities and Games by
finger and keys, a build without Zabbix, without any app of a folder,
landscape on one row, favorites kept from before opening their apps
directly), `tests/settings_app_test.c` (the SYSTEM row in every
orientation, mode and corner set: reached by a finger, a whole touch target,
asks the shell for System once), `tests/launcher_groups_shell_test.sh`
(the running shell, both orientations, Small, Medium and Large: the
structure from `shell.info`, every folder, the picker, the layout audit on
each; Settings -> System -> back by real taps and by Back; Diagnostics;
Home; Controls' About DOORS; the Settings, Terminal and RIFT actions;
favorites holding Photo, System and Clock; thirty rounds),
`tests/launcher_folder_shell_test.sh`, `tests/launcher_favorites_shell_test.sh`
and the launcher, art and asset suites. `shell.tap` (simulator only) gives
the suites a finger.

### 47.7 Gate (before acceptance)

Run on unit B on `11ab0d9`, 2026-10-01: all seventeen steps PASS
(docs/hardware/LAUNCHER_APP_GROUPS_GATE.md), both orientations, Small,
Medium and Large, by injected touch and the base's key path. Left for the
owner's eyes: the Apps icon's look and the feel of the new page.

## 48. Amendment AF — The back corner [PROPOSED]

**Proposed 2026-10-02** on branch `feat/back-button-hit-area`. The top-left
way back becomes the screen's corner, drawn and touched as one box. It
changes the back slab's drawing and touch target (§7 "back slab" and the App
header component) and, for that box only, the corner rule of §21.1; no token, colour,
header height, title position or navigation rule changes, and nothing in
§1-§47 is renumbered.

### 48.1 Why

The back slab is 72 × 56 (§7) at the header's side margin or the top
corner's inset, 8 px below the top edge. On the glass it reads as a small
square floating inside the panel's rounded corner, and a thumb aimed at the
corner lands in the strip left of it (30 px in portrait, 50 px on unit A's
landscape corners) or the row above it, where nothing happens. The slab is
also below the 64 px minimum touch target (§7, C1) in height.

### 48.2 The corner

One box, drawn and touched alike, from the screen's top and left edges to
**the slab's right edge** and **the foot of the 72 px header row**: 102 × 72
in portrait, 122 × 72 with unit A's 50 px landscape corners (the side margin
or corner inset + 72, by 72).

- **Top-left: the panel's own corner.** The box is drawn 8 px past the top
  and left edges, so its own rounded corner is off the screen and what is
  seen there is the fill running into the glass's rounded corner, whatever
  its radius. The fill under the curve is the one thing §21.1's corner
  square may hold (a surface, never text, a glyph or a control's edge).
  Captures of the frame buffer show that corner square; the glass rounds it.
- **Right and bottom: clean edges.** The only edges seen; they carry the
  hairline and the slab radius (6) at the bottom-right corner.
- **Look.** App header: `surface` fill with a `line` hairline (the secondary
  button's style), pressed as the slab was (`surface_raised` and the 2 px
  `focus` outline, which shows on the right and bottom edges). Folder and
  picker pages and Controls: the launcher's glass and lit glass, as their
  slabs were.
- **Chevron.** The same glyph and colour, centred in what is seen of the
  box (but never nearer the screen's edge than 14 px inside the slab's
  place, so it stays clear of any inset).
- **Title.** Unmoved: the slab keeps its 72 × 56 place in the header row
  and draws nothing itself, so the title still starts 16 px after it, which
  is now 16 px after the box. The header's height is unchanged.
- **Touch.** A tap anywhere in the box goes back exactly as the slab did
  (§47.3 for pages of an app); a drag that becomes a scroll does not; Enter
  and the base's Back key are unchanged. Pressed while a finger holds it,
  or while a key presses the slab.

It applies to the three shell-owned top-left slabs: the app header's, a
launcher folder's or the favorite picker's page (§39, §42), and Controls'
(§31). Back slabs an app draws in its own top row (RIFT and Video in
landscape, §37.2, §41) are the app's and are unchanged.

### 48.3 Implementation

`pocketui_back_corner(back, left, top, look, pressed)`
(`ui/pocketui/pocketui.[ch]`): the box is a floating child of the slab, drawn
under the chevron and positioned relative to it, so a relayout moves it with
the slab; its events bubble to the slab, whose own handler runs; the slab's
states trickle down to it and a scroll's release is mirrored up. LVGL has
one radius for all four corners, hence the bleed past the edges. Its
extended click area is not used (it grows all four sides alike, over the
title), nor its hit-test hook (its struct is in a private header the
device's sysroot does not carry). The layout audit (§46.6) does not count
the box: it is a surface with no handler of its own; the chevron and the
title are checked as before.

### 48.4 Validation on the host

`tests/pocketui_back_test.c` (a real LVGL pointer; app header, folder page
and Controls placement; left margins 20, 30, 50 and 72; portrait and
landscape): the slab's place and the title unmoved; the box from past the
edges to the slab's right edge and the row's foot, drawn, under the
chevron, its own radius off the screen; the chevron centred and clear of the
inset; the screen's top-left pixel, the strip left of the slab, the row
above it, the header's foot and the box's last column go back once; one
pixel further right or down, the title, the far end of the row and the
body's first row do not; pressed while held and while a key presses the
slab; a slide onto the title as from the slab; a drag that scrolls the page
lets it go and does not go back; Enter on the focused slab.
`tests/back_corner_shell_test.sh` (the running shell, portrait, landscape and
landscape with 50 px corners, by `shell.tap`): every app with the shell's
header, Settings -> System -> Settings -> home, three folders and Controls,
thirty rounds; Small, Medium and Large in both orientations with the layout
audit clean on Settings and System. `tests/chrome_shell_test.sh` measures the
box in the pixels (from the top edge to row 70 and to the inset + 70).

### 48.5 Gate (before acceptance)

The touch target alone (a transparent target around the old 72 x 56 slab) was
gated on unit A on `doors-shell` `8e2fac5`, 2026-10-02: landscape and portrait
18/18 each against 7/18 for master `3a1303b` (docs/hardware/BACK_CORNER_GATE.md).
The drawn corner of §48.2 on `doors-shell` `1df9438`, the same day and sheet:
landscape and portrait 18/18 each, the layout audit clean at Small, Medium
and Large in both, pressed lit on the whole corner, no fault. Left for the
owner: the look under the glass's curve and the feel under a real finger.

## 49. Amendment AG — Terminal: the text size and a kept session [ACCEPTED]

**ACCEPTED 2026-10-02** by the owner, after the unit A gate
(`docs/hardware/TERMINAL_POWER_USER_GATE.md`), both units running the
production build of `0330d93` for the owner's own testing, and the merge to
master (`affb97d`, PR #25).
**Proposed 2026-10-02** on branch `feat/terminal-power-user`. Changes the
Terminal's grid size (§43.2), adds a session row and a confirmation to its
screen (§43.4), and replaces the Terminal bullet of §46.4: the grid no
longer keeps Small's size. No token, colour or other app changes, and
nothing in §1-§48 is renumbered. Behaviour and architecture:
docs/apps/TERMINAL.md; gate: docs/hardware/TERMINAL_POWER_USER_GATE.md.

### 49.1 The grid follows the text size

The owner asked for it, and it is what a terminal does when its font
changes. The cells are the monospace face of §4 at sizes of the Terminal's
own - not a role's (the caption role is 14/17/19) - so a cell is a whole
number of pixels and Large is clearly larger again:

| Text size | Face | Cell | Portrait | Landscape |
| --- | --- | --- | --- | --- |
| Small | mono 14 px | 8 x 18 (§43.2 as it was) | 65 x 57 | 148 x 20 |
| Medium | mono 17 px | 10 x 21 | 52 x 49 | 118 x 17 |
| Large | mono 20 px | 12 x 26 | 43 x 39 | 98 x 14 |

(Columns x rows on the panel, `stty size` on unit A.) The face's letter
spacing is still not taken. A change applies at once, the app open or not:
the grid is measured again and the program is told its new size (SIGWINCH);
text already on the screen is not reflowed, and new output wraps at the new
width. §46.4's concern - a grid that changes with an unrelated setting
reflows a running program - is answered by the program being told, as on any
desktop terminal; a Terminal font setting of its own is not added.

### 49.2 The session row

> Superseded by §49.6 (Terminal 2.0, accepted 2026-12-02): the rail
> replaces this row. Kept as the record of Terminal 0.2.

One row of 64 px under the grid, inside the corner clearance (§21), the
grid's 4 px inset on its left: a caption (`text_secondary`, the caption
style) saying what leaving does - **KEPT WHEN YOU LEAVE** while the shell
runs, **SHELL ENDED** after it ended - and at its right end an inline row
action (§7: 44 tall, 16 px horizontal padding, the secondary treatment, the
row's 64 px height its hit area): **CLOSE SESSION**. A tap on it never takes
the keys from the grid. The row costs the grid four rows at Small in either
orientation.

### 49.3 Close Session

> Placement superseded by §49.6: CLOSE SESSION is in the menu and its
> confirmation is a card over the dimmed grid. The rest stands.

CLOSE SESSION opens a dialog (§17.5) in the body, in place of the grid and
the row: title **Close the session?**, body *The shell and everything it is
running end now. The next time Terminal opens, it starts a new shell.*,
then **CANCEL** (accented: ending programs cannot be undone - the power-off
case) and **CLOSE SESSION** (secondary). The focus lands on Cancel; Esc and
Back are Cancel. Nothing ends until the confirm press; then the session
ends and the app is left for the launcher. With the shell already ended,
CLOSE SESSION ends at once: nothing runs that a confirmation would save.

### 49.4 Leaving keeps the session

Leaving the app by any way - the back slab, Back, a function key, another
app - keeps the shell, its jobs and its screen; the next open shows them,
live. An ended shell is not kept once the app is left. The hints of §43.4
are unchanged (SCROLLBACK, ENDED).

### 49.5 Validation

Host: `tests/terminal_app_test.c` (S/M/L x portrait/landscape, the session
across leaving, the confirmation) and `tests/terminal_shell_test.sh` (the
real shell keeping a job running while the launcher is up); the layout audit
of the screen and of the dialog is clean at Small, Medium and Large in both
orientations. Hardware: docs/hardware/TERMINAL_POWER_USER_GATE.md (unit A).

### 49.6 Terminal 2.0 [ACCEPTED]

**ACCEPTED 2026-12-02** by the owner, on the proposal and its screenshots
(PR #208); the hardware pass on Unit A and the owner's manual validation
there followed the same day and passed (`docs/apps/TERMINAL.md`, "On Unit
A"). Every point below, and with
them a paste that is always one line, sticky Ctrl and Alt, the palettes and
FOCUS. **Proposed 2026-12-02** on branch
`claude/terminal-2-redesign-bdef55`. It **supersedes §49.2** (the session
row) and **the placement in §49.3** (CLOSE SESSION as the row's action, the
dialog in the grid's place); §49.3's words, order, accent and focus, and
§49.1 and §49.4, stand. Behaviour: `docs/apps/TERMINAL.md`,
"Terminal 2.0".

- **The rail replaces the session row** (§49.2): 36 px instead of 64, one
  line in the caption style - a status dot with LIVE, BACK n OF m, EXIT n
  or SIGNAL n, then the shell's name and the grid's size - and at its right
  end slab controls 32 px tall whose hit area is the 64 px of a row (§7):
  the touch keyboard's way down (only while it is up), KEYS, the menu.
  KEPT WHEN YOU LEAVE is gone: the status cluster's `>_` mark (§51.4) says
  it where it matters, on the other screens.
- **The deck**: keys in the touch keyboard's slab style and proportions
  (§17.3, DEV-1: at least 52 wide), 52 px tall against the keyboard's 64 -
  a deviation of the same kind as DEV-1, taken so that a row of keys costs
  under three lines of text. Engaged and locked modifiers are the
  keyboard's Shift (§17.3): accent fill, and the underline.
- **CLOSE SESSION moves into the menu** (§49.3); its confirmation is
  unchanged in words, order, accent and focus (§17.5), and is drawn as a
  card over the dimmed grid instead of in the grid's place. The same card
  asks before a paste of several lines, Cancel accented and focused.
- **Palettes**: the Terminal's ground and ANSI colours may be one of three
  authored palettes instead of the theme's tokens (§43). They are the
  package's, like the identity accents (§37), live in `pos_styles.c` and
  follow the display mode; everything outside the grid stays in tokens.
- **A text size of its own**: §49.1's rule (the grid follows the system's
  text size) becomes the default, AUTO; S, M, L and XL (mono 14, 17, 20,
  24) hold the grid at one size whatever the system's.
- **FOCUS** uses §30.8's fullscreen (no header, no cluster); the rail is
  the visible way out that §30.8 asks for, and Back leaves it. In
  landscape the grid clears the corners from the sides, not by rows: a
  departure from §22.2's rule for this one screen.
- **A paste is one line.** No control character and no line break is ever
  sent; several lines are asked about (Cancel accented and focused, §17.5)
  and go in joined by spaces.

## 50. Amendment AH — Zabbix connection settings [ACCEPTED]

**ACCEPTED 2026-10-02** by the owner, after the unit B hardware check
(docs/hardware/ZABBIX_CONNECTION_SETTINGS_GATE.md, PASS).
**Proposed 2026-10-02** on branch `feat/zabbix-connection-settings`, at the
owner's request: the Zabbix connection set up on the unit itself, not only
over SSH. It adds one screen to the Zabbix app (§35) and changes nothing
else in it. Nothing in §1-§49 is renumbered. The behaviour, storage and
security are in docs/apps/ZABBIX.md (§7, §8, §10).

### 50.1 Where it opens

- **STATUS:** a secondary button **CONNECTION SETTINGS** under REFRESH NOW.
- **The set-up panel** (OVERVIEW, nothing configured): a primary
  **SET UP THE CONNECTION** above TRY THE DEMO, which becomes secondary.

### 50.2 The screen

**CONNECTION** has the body to itself: the tab strip and the banner are
hidden while it is open, so that with the keyboard up in landscape (a 100 px
body) the field being typed in can be seen. One column scrolls, in both
shapes; the field that was tapped is scrolled into view when the keyboard
comes or goes. From the top:

- **‹ BACK** (secondary, as the host detail's), then the title
  **Connection** and one line of secondary text.
- **SERVER:** a single-line field (§17.1), placeholder
  `https://zabbix.example.com/`.
- **SIGN IN WITH:** two equal secondary buttons, **API TOKEN** and
  **PASSWORD**. The chosen one takes the primary fill *and* a leading `•`
  in its words (§2: never colour alone).
- **USER:** a field, shown for PASSWORD only.
- **API TOKEN** or **PASSWORD:** a field in password mode. Every character
  is a bullet from the moment it is typed (no last-character reveal). It is
  never filled from the store: the caption under it says whether one is
  stored ("A token is stored and never shown. Leave this empty to keep
  it."), or, while typing, only how many characters are typed.
- **RESULT:** a card with the outcome as a `POS_STYLE_TITLE` word in a
  status tone - **CONNECTED** (OK; warning when a save connected but could
  not be stored), **AUTH FAILED**, **UNREACHABLE**, **INVALID CONFIG**
  (error) - and the server's or the check's sentence under it. A save says
  whether it stored: "Saved and in use." or "Not saved: the previous
  settings stay in use."
- **TEST CONNECTION** (secondary) and **SAVE** (primary), full width, one
  above the other, so that their words fit at every text size (§46). While
  the helper works they read TESTING... and SAVING... and do nothing.
- A caption: SAVE tests first, and stores only what connects.
- When the files themselves are not usable, a warning-tone caption says why.

**Back** (the hardware's, or ‹ BACK) closes the screen and returns to the
tab it was opened from, as a host's detail does (app.h `back`). The
header's back slab leaves the app, as it does from every screen of every
app (§30.8), and so does Home. Either way the typed secret is wiped.

A result belongs to the settings it was for: changing a field or the
sign-in takes it off the card.

Only existing parts and roles are used: `pocketui_text_field`,
`pocketui_card`, the §7 buttons, `POS_STYLE_CAPTION`, `POS_STYLE_TITLE` and
the status text roles. No new role, token or colour is added.

### 50.3 Validation on the host

`zabbix_app_test` drives the screen in both shapes on the fake server:
settings loaded from the files, the targets, the keyboard on a tap, the
mask, AUTH FAILED, CONNECTED, INVALID CONFIG, UNREACHABLE, a save and its
files, a refused save that keeps the files, Back, and the saved settings
after the app is opened again. Screenshots with `ZABBIX_SHOTS=<dir>`:
`connection`, `connection-typed`, `connection-authfail`,
`connection-saved`.

## 51. Amendment AI — RIFT kept in the background, its mark, and the navigation row [ACCEPTED]

**ACCEPTED 2026-10-02** by the owner, after the unit B checks
(docs/hardware/RIFT_BACKGROUND_SMOKE.md: the kept session, the RIFT mark,
CLOSE RIFT, the visible navigation faces and the top row without a band) and
the merge to master (`80f31ed`, PR #29).
**Proposed 2026-10-02** on branch `feat/rift-background-lifecycle`, at the
owner's request: leaving RIFT should not end it, the status cluster should
say when it runs behind another screen, there should be an explicit way to
end it, and its Back and section tabs should be visibly larger controls of
one size. It
changes RIFT (§37) and adds one mark to the status cluster (§36.1); it
amends §37.2's landscape strip. Nothing in §1-§50 is renumbered. Behaviour:
docs/apps/RIFT.md, "Kept while left".

### 51.1 Leaving keeps RIFT

Leaving RIFT by any way - the back slab, Back at ACTIVITY, Home, another
app - takes its screen away and keeps its session: the one meshcored
connection, what it has gathered, and where the reader was. The next open
shows the same section, conversation and selection. A direct message that
arrives meanwhile is filed unread (the COMMS pill) and is not sounded; the
sound stays for a reader looking at RIFT (RIFT.md, "The DM sound"). This is
the Terminal's rule (§49.4), for the same reason.

### 51.2 Close RIFT

ACTIVITY gains a last panel in its left column, **SESSION**: a 56 px row
*Runs when left* with an inline secondary action **CLOSE RIFT**, and a
caption saying what leaving does and that meshcored and the radio keep
running. CLOSE RIFT opens a confirmation in place (§17.5, as THIS DEVICE's
path hash size does): title **Close RIFT?**, body *RIFT stops listening and
lets go of meshcored. What it gathered since it opened - activity, the
traffic graph, messages the radio service no longer holds - goes with it.
meshcored and the radio keep running.*, then **CANCEL** (accented) and
**CLOSE RIFT** (secondary). Leaving ACTIVITY or turning the panel is
Cancel. Confirmed, the session ends and the launcher is shown.

### 51.3 The navigation row: five visible controls of one size

The strip's five controls - the back slab and the four section tabs - are
navigation (RIFT-DEV-1) and are drawn as controls, one look and one size, in
both orientations. Before, the tabs were bare caption words with an accent
underline, and in landscape §37.2 had made the row a 36 px data row with a
56 × 32 back slab: too small to read as controls or to hit at the panel's top
edge. (A first pass on this branch enlarged only the row and the targets - a
56 px row, a 64 × 52 slab - and the owner found it looked the same.)

| | Before (master) | Now |
| --- | --- | --- |
| Row | 36 px landscape (under a 50 px empty band), 56 px portrait | **72 px** landscape at the top edge, **64 px** portrait |
| Back (landscape) | 56 × 32 slab | **72 × 56** face (the shell header's slab size, §7) |
| Tab | caption word, no face; target 36 (landscape) / 56 (portrait) px tall | **56 px face**, 20 px each side of its word, 8 px between faces |
| Tab word | caption type (`POS_STYLE_CAPTION`) | RIFT's button type (`POS_STYLE_BUTTON_LABEL`, mono 16 medium at Small) |
| Look | slab (back), none (tabs) | all five `POS_STYLE_BUTTON_SECONDARY` + `POS_STYLE_SLAB_PRESSED` - the face of RIFT's secondary actions and of the shell's portrait back corner (§48) |

- The active tab keeps its accent word and its 2 px accent underline, now
  6 px above the face's foot; the underline is out of the layout, so every
  word sits at the same height.
- Each face is centred in the row (4 px of air above, 3 px and the 1 px rule
  below) and takes that air and half of each 8 px gap as extra target
  (4 px extended click area): no tap on the row lands on nothing.
- The first face is 20 px in, as the first word was. The landscape caption
  (keys and counts) keeps the rest of the row and drops counts first.
- Portrait's way back is the shell's header slab (72 × 56, §48), as before;
  the tabs under it are the same faces.
- **Landscape: the strip is the screen's top row**, as the shell's header is
  in every other app: it starts at the top edge, is the header's 72 px tall,
  and keeps clear of the rounded top corners sideways with the top bar's
  insets - so its faces sit at y 8-63 and Back at x 50, exactly where every
  app's back slab is, and Back is touched from the screen's top edge. RIFT's
  frame used to clear those corners with a 50 px top padding instead, which
  left an empty band above the row that no other app has.

Fits at Small, Medium and Large in both orientations (portrait at Large: NET
ends inside the row's 20 px margin; `tests/rift_app_test.c`
`navigation_session`). With the band gone the landscape thread keeps its
17 whole messages (53.5 % of the display, §37.2 had 54.3 %; a 200-message
thread at Small).

### 51.4 The mark in the status cluster

While an app's work runs with no screen of its own over it, the cluster
shows a second chip after the radio chip: the app's word - **RIFT** - in the
chip's geometry and the receiving state's look (`POS_STYLE_CHIP` +
`POS_STYLE_CHIP_RX`). More than one would read `RIFT +1`. The app sets and
clears it itself (app.h `pocketos_shell_set_background`), so it is the app's
own state; for RIFT it is not whether meshcored runs. The cluster takes no
touch (§36.1), so the mark has no tooltip; its words (*RIFT active in
background*) are `shell.info`'s `background`. The cluster grows to the left
by the mark while it is up, and the rows under it keep clear of it from the
next screen laid out (the reserve of §36.1 counts the mark while it is
shown, and only then).

The mark's word is in the chip's type at Small whatever the text size (as
the radio chip's glyph font ignores it), with 6 px each side. The reason is
the launcher's and the lock's large clock, which is centred and does not
move: in portrait the cluster with the mark is 152 px (98 without) at every
text size and ends its left edge 16 px from the clock, the clearance the
launcher's header band keeps from the cluster (`HEADER_CLEAR`, home_layout.c). A mark that grew with the text size ran under the clock at Medium
and Large (measured in the simulator, then fixed). App headers keep their
title clear of it (tests/chrome_shell_test.sh, which now meets the mark
because it walks RIFT before the other apps: the cluster may then take up
to half the screen's width, not a third).

### 51.5 Validation on the host

`tests/rift_app_test.c` (`background_session`, `navigation_session`,
`background_live_session`): left, the session and its timer remain and the
screen's half is empty; a message arriving while left is filed, unread and
unsounded; reopened, the same session in the same place, no second timer,
the mark gone; Back and Home; twenty leaves and reopens with one timer and
less than one screen's memory kept; CLOSE RIFT through its confirmation,
Cancel, leaving as Cancel; a new session after it; the strip's targets in
both orientations, taps between words and at the strip's edges; and, against
the scripted meshcored, one connection and one subscription for six opens,
a message taken in while left, the subscription given back on CLOSE RIFT
and meshcored still running after it. `tests/rift_shell_test.sh`: the real
shell's `shell.info` mark across home, another app and RIFT again.

## 52. Amendment AJ — Settings in categories, System in tabs, Power & Sleep, the debug overlay [PROPOSED]

**Proposed 2026-10-02** on branch `feat/settings-system-cleanup`, at the
owner's request: Settings and System had grown into long pages with more
than one scrolling region, settings mixed with status, and inconsistent
grouping. This amends §24 (Settings landscape) and §25 (System landscape) and
the Settings half of §47; it adds Power & Sleep, a time zone choice and a
developer overlay. Nothing in §1-§51 is renumbered. Behaviour:
docs/apps/SETTINGS.md; API: docs/api/shell.md (`shell.power`,
`shell.timezone`, `shell.debug_overlay`), docs/api/system.md (`rx_bytes`,
`tx_bytes`).

### 52.1 Settings is a list of categories

Settings opens on two panels of category rows - Display, Appearance, Sound,
Keyboard, Power & Sleep; Time & Region, Network, Companion (§52.8), System,
Developer - one above the other when tall, side by side when wide. Each row is the category's name
over one caption line saying what is set, with a chevron; the whole row is
the target, never under 64 px, growing with its words at larger text sizes.
A tap opens the category's page; System opens the System app (§47). The
header's title names the page on show.

**Navigation.** One level: the list, a page, and from two pages one page
further (Network > a network, Time & Region > the zone list). The header's
back slab and Back each go one level back - a page to the list - and from the
list out of Settings (app.h `back_slab_in_app`; the slab used to leave the
app from anywhere). Home goes home. Settings opens on the list every time.

### 52.2 One box scrolls

On every Settings and System page the page itself is the only box that
scrolls, and only when what it holds is taller than the room. Columns,
panels and rows never scroll on their own (§24's and §25's separately
scrolling landscape columns are withdrawn). A page has at most two columns:
side by side in the wide shape (each half the width, 22 px apart, each at
least 528 px - the §24 rule), one above the other when tall; a page of one
column keeps it across the body, and its list rows go two to a line when
wide. On the reference panel every page but the two lists fits without
scrolling at Small, Medium and Large in both orientations (System's NETWORK
and SERVICES may take a short scroll at Large in landscape).

### 52.3 What is on each Settings page

Display: brightness (stepper), rotation (three modes), text size (three
sizes). Appearance: the themes as rows with SELECTED, the display modes as
three buttons. Sound: volume (stepper, steps of 10) and Mute (switch).
Keyboard: the base's state (chip) and its key light (stepper, Off to 100 %).
Power & Sleep: §52.4. Time & Region: the zone in force, the local time,
CHANGE TIME ZONE, and whether the clock is set. Network: the Wi-Fi panel and
its sheet, unchanged (§24.2's sheet halves included). Developer: §52.6.
Every value is the shell's or netd's; Settings stores nothing.

A **switch** is a 120 x 64 secondary button reading ON (accented) or OFF; a
**stepper** is the row's title, a 96 px `-`, the value in a 112 px slot and a
96 px `+`, the ends disabled.

### 52.4 Power & Sleep

Three things, never one, and the page says which is which in words:

- **Screen off after** 30 s, 1, 2, 5, 10 min or Never (default Never). The
  screen goes black over everything (the shell's system layer); the first
  touch or key only wakes it and does nothing else. Everything keeps running.
  The backlight level is not touched (its level 0 is UNKNOWN on this panel).
  The black is its own role, `POS_STYLE_SCREEN_OFF`: opaque black in every
  theme and mode, not a token, since it stands for the panel being off.
- **Lock after** 1, 2, 5, 10, 30 min or Never (default Never): the §31.4 lock
  comes down. **Lock when Doors starts** is the existing `lock_screen` key.
- **Sleep is not offered.** The kernel has `freeze` and `mem`, but the wake
  sources are unverified and there is no RTC for a timed wake; until both are
  established on hardware, Doors does not suspend. The page says so.

Neither timer runs while an alarm rings or while Video, Camera, Vision or
DeskBuddy is in front. Stored in seconds: `screen_off_s`, `auto_lock_s`.

### 52.5 System in tabs

System is four pages under a row of four tabs (56 px, the page on show
accented; two to a line when the text size makes a word wider than its
quarter): **OVERVIEW** (the six vitals; storage; Restart and Power off, last),
**NETWORK** (each interface with its state, address and traffic - the rate
between two answers and the totals; Wi-Fi; the LoRa radio's chip, region,
packets received and sent, CRC errors and last signal; the mesh),
**SERVICES** (the services; Diagnostics) and **ABOUT** (Doors, the card when
it differs, model, kernel, platform, vendor SDK, CPUs). The freshness line
sits under the tabs when tall and at the end of their row when wide; ABOUT,
which shows nothing live, has none and polls nothing. NETWORK adds one bounded
call a second, in turn, to radiod, netd and meshcored. Diagnostics (§31.5)
opens from SERVICES and its Back returns there; from a tab, Back is Settings.

**52.5.1 Expand storage [PROPOSED 2026-10-03, branch `feat/storage-expand`].**
Under OVERVIEW's storage meters, while sysd reports unused card space, one
secondary-text line ("13.9 GB of the card is not used yet") and a restrained
56 px **Expand storage** button. It opens the §17.5-style confirmation
("Expand storage?", what it adds, that it cannot be undone without reflashing
the card); the accent is on Cancel, as for Power off. Accepted, the screen
stays live and the line follows sysd: "Expanding storage... keep the device
powered", "Restart to finish expanding storage" (the Restart button below is
the way), "Storage expanded to use the whole card"; a failure is the line in
the error role, with the button still there. Nothing is shown when there is
nothing to expand. OVERVIEW adds one bounded `storage.status` call to its poll.

### 52.6 The debug overlay

Settings > Developer > **Debug overlay**, off by default and stored
(`debug_overlay`). One line, caption type held at Small, on a slab at 80 %
centred at the foot of the content area (above the touch keyboard when it is
up, clear of the rounded corners and of the status cluster):
`CPU 18% · RAM 42% · 51°C · NET ↓12 ↑2 KB/s · LORA ↓848 ↑1`. It takes no
touch and carries no address, name or identifier. While it is off it does not
exist: no object, no timer, no request. While on it asks sysd for
`system.status` and, when the status bar's poll says radiod answers, radiod
for `radio.stats`, every 2 seconds.

### 52.7 The time zone

The zone is chosen from a list of 32 (UTC first, then west to east, each row
its places and its standard offset with "summer time" where it has one). The
shell applies it at once - TZ and `tzset()`, the C library's own mechanism; the
image has no zone database, so each zone is a POSIX rule - and stores its IANA
name (`timezone`). Services keep UTC, which their logs say they use.

### 52.8 Companion (proposed, PR #174)

A category between Network and System: the Companion gateway's state and the
paired phones (docs/apps/SETTINGS.md "Companion"). Two panels. COMPANION
GATEWAY: one value line in the tone of its state (ok while it listens, muted
when off or not running, error for a fault) over one line of secondary text.
SHOW VISION ON: secondary text saying what the switch means, then one row per
paired phone - the phone's name as the row's title, whole, on two lines if it
needs them; under it a caption with the start of its key and `connected`; at
the right a §52.3 switch (120 x 64, ON accented). Rows are divided as list
rows are and are as tall as their words, never under 64 px. With no phone,
or no gateway, one muted line stands in place of the rows. A refusal from
the gateway is one line of error text under the rows. Nothing on the page
scrolls on its own (§52.2); with eight phones the page scrolls.

The category's line on the list: `2 phones · Vision shown to 1`, `1 phone ·
Vision not shown to any`, `No phone paired`, `Not running`.

## 53. Amendment AK — Portrait-only apps: Timber [PROPOSED]

**Proposed 2026-10-03** on branch `feat/timber-portrait-only`, at the owner's
request: Timber gains nothing from landscape and needed a scroll there. This
amends §21.2 (apps never choose the orientation) with one declaration; the
mode, its setting and its three choices are unchanged. Nothing in §1-§52 is
renumbered. API: `ui/shell/app.h` (`orientation`), docs/api/shell.md
(`portrait_app`).

### 53.1 The declaration

An app declares the orientations it runs in: **any** (the default, every app
before this) or **portrait only**. It is a declaration like the chrome (§30):
the app never rotates anything, never reads or writes the mode, and lays out
in the body it is given. Timber is the one app that declares portrait only.

### 53.2 What the system does with it

- While a portrait-only app is open the display is held in portrait, whatever
  the mode and the keyboard say. A keyboard attached or removed, or a mode
  chosen over IPC, is stored and noted, and turns nothing until the app
  closes.
- Opened while the display is in landscape, the app is not created sideways:
  the system turns the display first - the same restart in place as §21.2,
  in the same process, no settle window since the tap is the whole change -
  and the app opens in the run that comes back, once.
- Every way out of it - the back slab, Back, Home, another app opened over
  it - gives the mode its say back. If that is not portrait, the system turns
  the display again the same way and comes back where the owner was going:
  the launcher (on the folder the app was opened from), or the other app.
- The stored mode is never written by any of this. A turn for an app is never
  repeated in the run it produced, so a display that cannot come back in
  portrait opens the app as it is instead of looping; the bench's
  `POCKETOS_DRM_ROTATION` override wins over the hold.
- The lock, the screen going off and a text size change do not close the app
  and so do not turn anything.

### 53.3 What it costs

Each turn is the dark moment of §21.2 (the display opened again), so opening
Timber from landscape and leaving it costs two. In Portrait, or in Automatic
with no keyboard, it costs nothing: there is nothing to turn.

## 54. Amendment AL — RIFT RX LOG: a dense diagnostic list [ACCEPTED]

**ACCEPTED 2026-10-05** by the owner, after the unit B smoke (real duplicates as
separate rows, full paths, both ACTIVITY entries) and the merge to master
(`3c1ff76`, PR #59).
**Proposed 2026-10-05** on branch `feat/rift-rx-log`, at the owner's request:
a packet inspector behind RIFT's ACTIVITY that lists every reception,
duplicates included (docs/apps/RIFT.md, "RX LOG"). It amends §37 (identity
accents are for who somebody is) and §46 (text follows the reader's size) for
this one screen, and adds nothing to the shared styles. Nothing in §1-§53 is
renumbered.

### 54.1 Small and fixed type

RX LOG is read for its fields, like a terminal, and a reception's first line
- time to the millisecond, state, type, channel hash, packet hash, size,
RSSI, SNR - only fits a portrait row at Mono 14. So the whole list is drawn in
the caption role's **Small** font at every text size, through the existing
fixed-size style (§46.4, `pos_style_fixed_size`), with the caption's 1 px
tracking taken off its fixed-width columns. The controls above it (PAUSE,
CLEAR, FILTER) are ordinary 56 px actions and follow the text size like any
other.

### 54.2 Class colours from the identity palette

The list needs more distinct, legible hues than the theme's status tokens
give, on the dark theme, without filling rows. It borrows the eight identity
hues (§37) - already checked at 4.5:1 or better on every theme's bg, surface
and raised surface - as a fixed class palette, on text and on a 3 px bar only:

| Class | Hue |
| --- | --- |
| first reception (`RX`) | teal |
| repeat (`DUP #n`) | violet |
| own packet repeated back (`ECHO`) | pink |
| advert (`ADV`, its name) | gold |
| the mesh at work (`ACK`, `REQ`, `RESP`, `PATH`, `TRACE`, `CTRL`, `DISC`, `ANON`, `MULTI`) | sky |
| route with no hop between | green |
| route through one hop or more | orange |
| rejected frame (bar) | coral |

Rejected and lost frames and weak signal use `status_error`, fair signal
`status_warn`, good signal `status_ok`; message types and decoded text
`text_primary`; metadata `text_secondary` and `text_muted`. A **sender** keeps
its identity accent exactly as §37.3 gives it in a thread. Every class is
also a word in the row (§2): the colour only agrees with it.

### 54.3 A window, not a scroll

The list is a fixed pool of rows filled from a position in a bounded ring
(1000 entries), not a scrolling container of every entry: a drag moves the
position a row per 36 px, and PAUSE holds the top row while the ring goes on
filling. The rows are 2-3 lines; the path is never shortened and wraps.

### 54.4 Validation on the host

`tests/rift_app_test.c` (RX LOG session): the rows, their words and colours,
a 30-hop path wrapping whole, the fixed face at Large, PAUSE, CLEAR, the
filters, the detail, keys, drag, landscape, a refused event, the bound, and
no heap left behind across opening and closing. Screenshots
`portrait-rxlog`, `portrait-rxlog-detail`, `landscape-rxlog`.

## 55. Amendment AM — RIFT: message actions, replies and CONTACTS [PROPOSED]

**Proposed 2026-10-05** on branch `feat/rift-comms-reliability`, after §54
(RX LOG). Nothing in §1-§54 is renumbered. Behaviour: docs/apps/RIFT.md, "Delivery,
RESEND and REPLY" and "CONTACTS".

### 55.1 The actions on one message

- **Holding a message** in a thread (the long press, as the launcher's cells
  have it) selects it - the §7 selected outline on its row - and opens a bar
  between the messages and the note: a caption line naming the message (its
  preview, and its state when it can be resent), then one row of 56 px
  actions in both shapes (they are touched), only the ones that message has,
  in this order: REPLY, COPY, RESEND (primary), CLOSE.
- **By key**: LEFT on an empty composer opens the bar on the newest message;
  UP and DOWN move the selection, LEFT and RIGHT the outlined action, ENTER
  does it, ESC closes the bar. The composer gets the keys back afterwards.
- A tap does nothing; a drag still scrolls the thread.

### 55.2 A reply

A reply's quotation is a **caption** line of its own above the sender and
the body - `↳ Name?: quotation`, cut with an ellipsis to one line, in the
quoted name's identity accent (§37.3) - and the body is the answer. The "?"
marks a claimed name as it does everywhere on a channel. Nothing else of the
message changes.

### 55.3 A channel message's caption

An outgoing channel message is never DELIVERED and never NO ACK: there is no
ACK to have or miss. Its caption says what is known instead, in the caption
type, in this order of precedence: `NOT TRANSMITTED` (warn colour),
`HEARD BACK ×N · M HOP(S)`, `TRANSMITTED · NOT HEARD BACK` (not a warning:
silence proves nothing), and before the radio has said
`SENT · FLOOD · NO ACK ON CHANNELS`. The landscape route pane's tally for a
channel adds `N HEARD BACK`.

### 55.4 CONTACTS

A screen under COMMS, as NET is under NODES: its header row is `‹ COMMS`
(accent, tappable), `CONTACTS`, and the count shown of the count stored; then
a find bar - the search field, ALL (primary while it is the filter in force)
and RECENT; then a virtual list of 36 px rows: the name (row title, fitted
with an ellipsis), the kind in words (`CHAT`, `REPEATER`, `ROOM`, `SENSOR`),
the key's first eight hex characters and the age it was heard (captions);
then one caption line for a refusal or a state. Entry: in portrait the COMMS
list header's first word, `CONTACTS ›` in the accent, with the header row as
the tap target; in landscape, whose 260 px list header has no room, a
`CONTACTS` button under the list; `C` on the list's keys in both.

## 56. Amendment AN — the power key [PROPOSED]

**Proposed 2026-10-06** on branch `feat/k230-power-key`. Nothing in §1-§55
is renumbered. Hardware: docs/hardware/K230_BUTTONS.md (SW2 "0", PMU INT0,
`KEY_POWER`, one press and one release per push, no repeat).

### 56.1 Short press

- Screen on: it goes off, the same black cover as **Screen off after**
  (§52.4). The lock is not engaged by the key: **Lock after** keeps counting
  under the cover and brings the lock down when its time comes, as it would
  have anyway. A lock that is up stays up.
- Screen off: it wakes. Nothing under it changes; the lock stays as it was.
- The power menu open: it closes, as Cancel.
- An alarm ringing: nothing. The alarm is stopped on its own panel (§18).
- A screen put out with the key while Video, Camera, Vision or DeskBuddy is
  in front stays out; a hold that starts afterwards, or an alarm, wakes it.
- An app whose work must not go on unseen may keep the screen on and say why
  (2026-12-16, `app.h` `screen_off`): PacketShark does while an ordinary
  capture runs or is on hold (ADR-016 rule 14, §59.17). The shell says it as
  a notice, `The screen stays on`, once however often the key is pressed. The
  hold, and the kernel's own 5 s hold, are not the app's to refuse.

### 56.2 Hold (about one second)

The power menu opens while the key is still held, once per hold; letting go
afterwards does nothing. Held while dark, the screen wakes first. The menu
is a §17.5 panel, centred on the top layer over whatever is on screen - an
app, the launcher, the lock - on a 70 % scrim of the screen colour: the
title **Power**, the line "Holding the power key for 5 seconds powers off."
in `text_secondary`, then three 56 px buttons in one column, 8 apart:
**Cancel** (accented, first), **Restart** and **Power off** (secondary).
Restart and Power off call sysd's `system.reboot` and `system.poweroff`, the
methods System's OVERVIEW uses; a refusal is shown under the buttons in the
error colour and the menu stays. A tap outside the panel, a short press or
the screen going dark is Cancel. The menu neither opens nor needs the lock:
the lock is no security (§31.4), and the kernel powers off from under it.

### 56.3 What the shell does not do

The kernel's own 5 s hold (`orderly_poweroff`) is untouched. The shell does
not see it coming, cannot cancel it and does not say it can. RESET is not
read; the BOOT0 button is §57's.

## 57. Amendment AO — the BOOT key: Back and Home [PROPOSED]

**Proposed 2026-10-07** on branch `feat/k230-boot-navigation`. Nothing in
§1-§56 is renumbered. Hardware: docs/hardware/K230_BUTTONS.md (SW3 "boot",
the BOOT0 strap on IO0, exposed by Doors kernel patch 0074 as a gpio-keys
`KEY_BACK`; one press and one release per push, no repeat).

### 57.1 Short press: Back

The same Back as the header's back slab and `shell.action back` (§48,
`HW_ACTION_BACK`): an app's own sub-page first (Settings' page to its list),
then the app is left; at the launcher it closes Controls, a folder or the
picker, and on the launcher's page it does nothing.

### 57.2 Hold (about one second): Home

The launcher's page, as `shell.home` and `HW_ACTION_HOME`, while the key is
still held, once per hold. Letting go afterwards does nothing - in
particular it is not Back as well. A release just under the second is still
a short press. The threshold is the power key's (§56.2).

### 57.3 The screen, the lock, the menu

- Screen off: the press wakes it, at the press, and that press is spent -
  neither its release nor its hold navigates. Nothing under it changes.
- The lock screen up, or an alarm ringing: neither press navigates; the lock
  stays as it was (the rule every hardware action keeps, §18.8, §31.4).
- The power menu open: either press closes it, as Cancel, and does nothing
  else.

### 57.4 What the shell does not do

The button is still the BOOT0 strap. **Holding it while pressing RESET or
while powering on selects the eMMC boot medium, which this board does not
have;** the boot ROM samples it before any software runs, so no setting can
change that. User-facing text that teaches the hold must say to let go
before a reset or power-on. RESET and the power key are unchanged.

## 58. Optional system-wide Neon theme [ACCEPTED]

**Accepted by the product owner, 2026-10-19 (PR #98 implementation request).**
Neon is a selectable theme for all of DOORS, through Settings → Appearance →
Neon. `doors` remains the default and fallback. The existing themes, layouts,
text-size scale, touch targets, navigation and mode transforms stay unchanged.

The seventh registry entry, `neon`, uses the existing §4 tokens and §8
selection, persistence and notification path. Its palette and simulator
validation are in [neon/README.md](neon/README.md); `themes.json` is the
machine-readable table, including all derived colours and contrast ratios.
Cyan marks actions, focus and selection; magenta distinguishes secondary
controls; lime, yellow and red retain success, warning and error semantics.
Words, symbols and selection marks continue to communicate state.

For Neon only, §31's fixed environment palette maps to the shared semantic
roles: neutral text, opaque dark surfaces, cyan borders, glyphs, focus marks
and slider fills, with a darker photographic backdrop. Portal illustrations
retain their symbols and colours because they are RGB artwork, not masks.
The existing environment palette is exact for every other theme. Content
colours (suits, map tiles, photographs, preview pixels, detection overlays,
identity colours and diagnostics) keep their existing meanings.

No glow on body text, blur, flashing, animation or rendering dependency is
introduced. The original RIFT concept is historical inspiration, not a RIFT
layout or routing contract. Owner visual review of actual simulator renders
is still required before merge; target rendering remains a hardware check.

### 58.1 Visual revision after owner feedback — approval pending

The system-wide theme direction is approved. The initial implementation
`ddf9791` is **not visually approved**: the owner found it too subdued,
thin and difficult to read. The revised proposal uses opaque teal panels,
3 px inset structural/control edges, plum secondary surfaces, cyan primary
fills and heading badges, brighter neutral reading text, and 4 px light focus
rings separated from filled controls by a dark gap. Existing font faces and
Small/Medium/Large sizes are retained; environment headings use Mono Medium
at the same pixel size. Geometry and interaction are unchanged. Normal is
the strong Neon proposal; Night and Outdoor retain the existing transforms.

These are proposed implementation refinements for owner visual review,
not a claim of approval. Matched simulator evidence and focused checks are
in [neon/revision/README.md](neon/revision/README.md). Existing themes and
content colours remain unchanged; code/quiet-zone scan colours stay black
and white. Inset outlines add thickness without consuming content space.

### 58.2 Neon-sign / arcade proposal — visual approval pending

The owner's updated direction supersedes the blanket glow prohibition for
Neon: small static coloured bands on selected decorative edges, controls
and launcher elements are allowed. The current proposal uses solid cyan and
magenta action surfaces, lime selection and separate light keyboard focus.
An existing 1 px LVGL shadow kernel with only 2–3 px spread supplies a flat
darker outer band around a crisp core; text itself stays unblurred. Reading
panels stay near-black with neutral text and selective section signs.

Shared semantic variants distinguish section headings, navigation selection,
button glyphs and compound reading controls. Launcher roles switch between
preserved legacy artwork and existing symbol masks on illuminated tiles,
without a theme-specific app framework or new callbacks. Existing themes
retain the exact original presentation and mode rules.

For Neon only, Night dims normal reading colours 22% and accents/status fills
12%, retaining readable information and dark labels on solid actions. This
replaces the earlier Neon Night transform; Outdoor is unchanged. QR colours,
user imagery and content-specific colours are unchanged. See
[arcade/README.md](neon/arcade/README.md) for rendered proof and costs.
Approval of the optional system-wide direction does not constitute visual
approval of this implementation; PR #98 remains draft.

### 58.3 Neon text roles after hardware review — approval pending

After extensive testing on unit B (2026-10-20) the owner found the overall
appearance good but too much of the interface white. Neutral body text does
not extend to clocks, headings, menu entries or labels. For Neon only:
clocks and app titles use `accent_primary`; folder, Favorites and Controls
titles use `accent_secondary`; menu entries, row titles, launcher labels and
row chevrons use a label cyan (`accent_primary` 30 % toward `text_primary`);
captions and secondary lines a deeper cyan (`accent_primary` 22 % toward
`bg`). Values, body text and user content stay neutral; fills keep
`text_on_accent`; selection, focus and status colours are unchanged. In
Outdoor, Neon's `line` is its normal line mixed 55 % toward the Outdoor
`accent_primary` instead of toward grey secondary text, so frames stay
chromatic (7.2:1 on bg). Other themes and modes are unchanged. Evidence and
contrast: [neon/text/README.md](neon/text/README.md).

### 58.4 Arcade — the owner's selected direction

On 2026-10-20 the owner chose **Arcade** from four rendered Neon directions,
approving its visual direction; it supersedes §58.1–58.3 for Neon's colours.
Neon stays one optional theme. Palette: indigo `bg`/`surface`, violet `line`,
green `accent_primary` for primary actions, magenta `accent_secondary` for
secondary actions and headings. Roles: yellow clocks, titles and selection;
magenta folder, Favorites, Controls and section headings; cyan menu entries,
row titles, labels and glyphs; orange captions and secondary lines; launcher
tiles coloured per app family through shared styles that are empty in every
other theme. Outdoor lifts Neon's colours toward white on black rather than
whitening them; Night keeps status at 94 % so warnings and errors stay
readable. Values, body text and user content stay reading text; fills keep
`text_on_accent`; focus stays a light ring; warnings and errors keep words
and symbols. Other themes, layout, sizes and touch targets are unchanged.
See [neon/arcade-selected/README.md](neon/arcade-selected/README.md). The owner approved
the Arcade appearance on unit B's panel on 2026-10-20.

## 59. Amendment AP — PacketShark [ACCEPTED]

**Accepted by the product owner, 2026-11-16, as the visual baseline for
PacketShark,** after reviewing all eight mockups (LIVE, PACKETS, INSPECT, the
capture states and the landscape layout). Accepted: the protocol colour palette
(59.2), 56 px packet rows and 36 px inspector field rows (59.6), the navigation
(59.1, 59.7), the launcher place and the current icon concept (59.8). The
established design language is kept in implementation; minor adjustments are
permitted where readability, touch accuracy or the actual LVGL rendering on
Unit A need them, and every meaningful deviation is recorded in 59.11.
PacketShark, the packet analyzer
(docs/apps/PACKETSHARK.md, ADR-016 accepted 2026-11-16), uses only existing parts,
roles and tokens. It asks this amendment for three things the Design System
does not yet say: the identity hues as protocol colours, rows denser than
§7's 64 px, and a launcher place and icon. The decisions the owner has to make
in accepting it are listed in 59.10. The design reference is the eight
mockups in [packetshark/](packetshark/) (drawn by `make_mockups.py` with the
repository's own bitmap fonts; not LVGL output), replaced as the reference by
the app test's screenshots (`PACKETSHARK_SHOTS`) milestone by milestone.

### 59.1 Components

Only existing parts and roles: panels (§9) with a caption title; chips (36 px,
the chip looks of §9); key/value rows with chevrons; buttons (§9) with at most
one primary per screen, the action that moves the session forward; captions,
values, `HERO_48`; the empty state. Tabs are three 56 px faces in
`POS_STYLE_BUTTON_SECONDARY` with the active word in the accent and a 2 px
underline (the navigation-row form of §51.3). The error panel is the one place
`status_error` frames a panel (§2), drawn with the existing field-error border
role. No new role, token, font or size.

### 59.2 Protocol classes from the identity palette

| Class | Identity hue (index) | Words drawn in it |
| --- | --- | --- |
| TCP | violet (6) | `TCP` |
| UDP | sky (5) | `UDP`, `NTP`, `SSDP`, `NBNS` |
| DNS | teal (4) | `DNS`, `mDNS`, `LLMNR` |
| DHCP | orange (1) | `DHCP`, `DHCPv6` |
| ARP | gold (2) | `ARP` |
| ICMP | pink (7) | `ICMP` |
| IPv6 | green (3) | `ICMPv6`, `NDP`, `MLD` |
| Other | `text_secondary` | `IGMP`, `RRCP`, `LLDP`, an ethertype |

Coral (0) is not used: it sits too close to `status_error`. A class colour
appears only on the 4 px row and layer bar, the protocol word, graph marks, the
10 px legend swatch and the 3 px share bar; never on a button, panel, chip or
background. `status_warn` is reserved for findings, always with `!` and a word.
This amends §37.3 for this app as §54.2 did for RIFT's RX LOG. (No class colour
is drawn yet: the list, graph and legend are milestones M4 to M6.)

### 59.3 Small and fixed type

The packet list, the hex dump and the graph captions are `POS_STYLE_CAPTION`
held at Small with its tracking removed (§54.1's rule): 8 px per character, 63
characters in a portrait row. Controls, headings and field values follow the
text size (§46).

### 59.4 A window, not a scroll

The packet list is a fixed pool of row objects bound to the helper's window
(§54.3's rule), with a rail of finding marks. The shell holds at most 48 rows
(DESIGN_DECISIONS D1, accepted by the owner 2026-11-15). Milestone M5, built
(16 rows in the pool, 15 shown in portrait; a drag moves a row per 56 px).

### 59.5 The traffic graph

One column per elapsed second, the last 60; height `round(4 + 50·log10(n))`
px on a fixed ladder (1, 10, 100, 1k, 10k), never rescaled; stacked by class in
59.2's order; held seconds drawn as a 3 × 2 px muted mark; a tap selects a
column. Milestone M4.

### 59.6 Dense rows

Packet rows of two Mono 14 lines in 56 px; inspector field rows of 36 px.
Every control that triggers something stays at 56 px or more (the tabs 72 px
since 2026-12-16, §59.11) and 64 px
(buttons, interface rows of 72 px); a field row only selects. Below §7's
64 px minimum, hence an amendment.

### 59.7 Shapes

Tall: 528 × 1116 under the shell's header, the capture bar at the foot of every
tab, 30 px clear of the bottom corners. Wide: a top row of its own and list and
inspector side by side (milestone M9, built: the top row at the display's
top edge with a back slab, LIVE and PACKETS, the state and the capture's
buttons, all 56 px as mockup 08 draws them, 72 px since 2026-12-16, §59.11, and 92 since 2026-12-25, §59.18; list rows of one 40 px line;
docs/apps/PACKETSHARK.md §7a).

### 59.8 Launcher place and icon

The APPS folder, alphabetical (after MP3, before Photo), in the network hue
(`HOME_HUE_NETWORK`, as Wave and Browser). The icon is first-party, in the icon
extension's line language: a dorsal fin rising from a baseline that runs on as
three stepped bars (`docs/design/doors-app-icons/svg/packetshark.svg`). The
concept was accepted by the owner on 2026-11-16 (it had been drawn as a
placeholder, as Zabbix's was before §35.4).

### 59.9 Validation

Host: `tests/packetshark_app_test.c` (every M3 state in both orientations,
targets and the safe area, the confirmations, faults, twenty opens and
closes) and `tests/packetshark_shell_test.sh` (the real shell). Unit A: the
hardware check of M3 (docs/apps/PACKETSHARK.md, "Validation"); the full gate is
the line-rate gate.

### 59.10 For the owner

Accept, change or reject: (1) the hue of each protocol class (59.2); (2) 56 px
packet rows and 36 px field rows (59.6); (3) the launcher place and the icon
motif (59.8).

Owner, 2026-11-16, after a first reading: the mockups to be reviewed before
approval. Owner, 2026-11-16, after that review: **all three accepted**, with
the navigation; §59 is the visual baseline (see the status line above).

### 59.11 Implementation deviations

Meaningful differences between what is built and the mockups, each with its
reason. A deviation made later for readability, touch accuracy or the LVGL
rendering on Unit A is added here when it is made.

| Where | Mockup | Built (M3 to M9) | Reason |
| --- | --- | --- | --- |
| Panel titles | caption set into the hairline border | as the mockup since M4: a floating caption on the screen fill, centred on the top line | resolved in M4. M3 had the caption on the first line inside the panel. In this LVGL, OVERFLOW_VISIBLE only reaches the extended draw size, so the panel and its holder report the title's reach |
| Setup, Wi-Fi row (M10) | `wlan0` dimmed, `WI-FI · NOT AVAILABLE IN THIS VERSION` | a row like Ethernet's: `CONNECTED` and `WI-FI · network · address` while associated and selectable; `NO LINK` or `DOWN` and `WI-FI · NOT CONNECTED` otherwise | M10 offers Wi-Fi in managed mode (the owner's brief, 2026-11-18); the driver reports `down`, not `dormant`, when it is not associated, so not connected cannot be told from off |
| Setup, interface row | `ETHERNET · 100 MB/S · address` | `ETHERNET · address`; the speed appears once capturing (`ETH0 · 100 MBIT/S · HEADERS`) | sysd's `network[]` carries no link speed; the helper reads it from sysfs after START. Unit written as MBIT/S, not MB/S |
| Setup, empty traffic panel | dashed hairline, 56 px disc and glyph | solid panel with the caption `NO CAPTURE YET` | no dashed or disc empty-state part exists in pocketui yet; the graph replaces this panel in M4 |
| Promiscuous mode row | value with a chevron, opens a confirmation | `OFF`, no chevron, takes no tap | ADR-016 rule 3: not offered until its reversion is verified on the hardware |
| Error panel border | 2 px `status_error` | the field-error border role (1.5 px `status_error`) | the existing role; no new style |
| LIVE while capturing | graph, protocols, signals | M4: rate, throughput, graph, readout, protocols, session counters, a line saying what is not built yet; no signals panel | the signals panel is M7 and stays hidden until then (owner, 2026-11-16) |
| Session panel | four cells with hairline separators between them | four cells, no separators | no divider-between-cells part in pocketui; the cells keep the mockup's places |
| FLOWS: the map's addresses, and EXPAND (2026-12-16) | §59.15: one line, cut with dots past 160 px | an address is never cut at its end. In the panel a label has up to 200 px (240 on the map's axis), so every IPv4 address is whole; a longer IPv6 address loses its front, from a whole group on (`...def0:5678`). The side nodes' labels lie over their circles, so the centre's has its row alone. `EXPAND` (64 px, beside the totals) puts the same map over the whole body, as a sheet: eight addresses in both shapes, larger circles (16 to 44 px) and lines (to 18 px), every address whole, an IPv6 address on up to three lines broken after a colon; `Traffic map`, the capture's state and the headline over it (ADR-016 rule 13), the caption, the protocols and CLOSE under it. Back closes it; a node closes it and holds the list to its address | the owner on Unit A: the end of an address is the part that matters, and the map should be larger, behind a button. Accepted by the owner on 2026-12-16, after trying it on Unit A |
| Graph readout during HOLD | `HOLD 9 S · 9 204 COUNTED, NOT STORED` | `mm:ss · HELD · n PASSED` for the selected or newest second; the HOLD banner above the panel keeps the running total | the readout always names one second, as it does when capturing |
| Protocol rates during HOLD | per-class rates continue | `0/s` per class; the shares keep the session's stored packets | held packets are counted, not classified (the `bin` line carries one held total); per-class held counts would change the protocol, left for later |
| Throughput unit | `9.6 Mb/s` | `9.6 MBIT/S` | the unit spelling of the rest of PacketShark (caption case, BIT not b) |
| Graph and scale in landscape | (no landscape LIVE mockup) | the 418 px graph and its scale keep their portrait size and stay together at the panel's left | DS §59.5 fixes the column width; a wider landscape graph is M9 |
| Stopped bar | SAVE primary | as the mockup since M8; `SAVING`, then `SAVED`, disabled once the file is written | resolved in M8 |
| Landscape | own top row, list and inspector side by side | as mockup 08 since M9 (§59.7). The top row also carries the first bar button (FILTER, LIVE, FILTER BY, SAVE), which the mockup leaves out, and the list keeps its filter bar above the rows | resolved in M9; the controls have no other place in the wide shape |
| Wide top row, buttons | (mockup 08: 56 px) | 56 px, not §59.6's 64; 72 px since the top row grew (next line) | as mockup 08 draws them; the row is one height |
| Top row, both shapes (2026-12-16) | (mockups 01, 08: 56 px) | 72 px (`PSK_TOP_H`), the shell's header's height: the tabs, and wide also the back slab (its target 88 × 80 px), MARK and the capture's buttons. Each answers 4 px beside itself, so a gap is no dead strip. Tall, the 16 px come from the room above the tabs and nothing below moves; wide, the pages are 16 px lower. Small buttons inside a page keep 56 px | the owner's fingers on Unit A found the top row a little small and hard to hit. Accepted by the owner on 2026-12-16, after trying it on Unit A |
| Wide top row, back slab (H6, 2026-11-26) | (mockup 08: a 56 px slab at the row's left end) | drawn as before, 72 × 56; it answers taps 8 px around it (`PSK_TOP_REACH`, its extended click area): into the gap before LIVE, toward the side, and down over the page's top padding, a target of 88 × 64 px that stops short of LIVE and of what the pages show. Nothing new is drawn: every page and panel title looks as before. Tall shape unchanged | touch accuracy on Unit A: the owner's finger missed the slab against the top edge beside the rounded corner and used the BOOT key (finding H6). §7's 64 px each way for the target, §7's 72 × 56 slab kept. LVGL looks for a tapped object inside its parent's area only, so the slab lies in an invisible holder of the app's frame, over the pages and under the sheets, with a spacer in its place in the row; taking the 8 px from the pages' padding instead cut LIVE's panel titles on Unit A (`5920f5a4`, docs/apps/PACKETSHARK.md §7a, §9.15) |
| Wide list rows | (mockup 08: one line) | 40 px, one line, the gap left out | as mockup 08; below §59.6's 56 px, in the wide shape only |
| SIGNALS | four cells in a line: DNS FAIL, TCP RST, RETRANS, UNREACH | six since M11.1: DNS FAIL, NO DNS REPLY, UNREACH over TCP RST, RETRANS, NO ANSWER (the unanswered SYN, `NO REPLY` until M11.1), three to a row in portrait; where a word does not fit its cell at the text size in force (`NO DNS REPLY` at Large), every word may wrap to two lines and all six cells take the tallest word's height; in the wide column six in a line without chevrons, each as wide as its word and spread over the line (larger text sizes wrap to a second line) | M7 had five findings, M11.1 six; equal cells would cut `NO DNS REPLY` in the wide column, and on Unit B at Large it read `NO DNS ...` in portrait (§46.5: wrap or grow, never cut a word) |
| SIGNALS: DNS and TCP diagnosis (M11.1) | (not drawn) | under the cells, a 56 px slab each: the protocol in its hue and a severity word (`OK` status_ok, `NOTE` plain, `! CHECK` status_warn), then a one-line summary, problems first; a tap opens the diagnosis sheet. Wide: the two slabs side by side under TRAFFIC, where the left column has room | the brief asks SIGNALS to carry the diagnosis rather than a new app; only existing parts (slab, caption, chevron) |
| Diagnosis sheet (M11.1) | (not drawn) | a sheet like the saved captures': a title, how far the diagnosis can be trusted, then up to ten lines (statement in the value role toned by severity, `!` on a warning; an explanation in the caption role; `LIST` or `OPEN` in the accent), CLOSE | only existing parts; severity in words as well as colour |
| SIGNALS: the NETWORK line (M12.1) | (not drawn) | a third slab under DNS and TCP, the same part: `NETWORK`, the severity word, a one-line summary (`2 TO CHECK · 14 DEVICES · 1 DHCP SERVER`); a tap opens the network overview. Wide: it stays in SIGNALS, full width under the six cells, while DNS and TCP move under TRAFFIC, so LIVE still fits the body at Small | the brief asks for a network overview on the existing design system; LIVE keeps its tabs and its mockup's boxes (signals excepted, as since M7) |
| Network overview (M12.1) | (not drawn) | LIVE's second face, a page in LIVE's place and not a tab or a sheet: the three tabs, the state and the capture bar stay (§59.7, ADR-016 rule 13). A title and BACK (56 px); a note in text_secondary; panels as LIVE's: four figures two by two and the classes' shares; FINDINGS and DEVICES as 56 px slabs of two lines with a chevron (a warning in status_warn with `!`; a device's share as a 3 px accent rule under it); DIAGNOSIS as the DNS and TCP slabs. Wide: two columns | three tabs are the accepted navigation; a fourth would have changed mockup 01's boxes. Only existing parts and roles. **R4 (accepted by the owner 2026-12-02):** NETWORK, a tab of its own in INSPECT's place, still three tabs in mockup 01's boxes (LIVE, NETWORK, PACKETS); INSPECT is PACKETS' second page; FINDINGS rows of three lines (observation, evidence, limits and doubt); a device opens a sheet of what names it (docs/apps/packetshark/R4_NAVIGATION.md) |
| MARK (N1.0) | (not drawn) | a strip of its own between the page and the capture bar, on LIVE while a capture is on the screen: one secondary button 56 px high, `MARK THIS MOMENT`, as wide as the bar; once the capture has a mark it is as wide as the bar's first two buttons and a slab as wide as the third stands beside it with the count and a chevron (`2 MARKS ›`). Wide: both in the top row before the capture's buttons, `MARK` and the count; once the capture has stopped or is being saved MARK leaves the row (owner, 2026-11-25) and the state's line has its room back, while the count stays as the way to the marks and their evidence. Secondary, not primary: RESUME and SAVE keep the one primary (§9) | the bar's three buttons and LIVE's panels are pinned to mockup 01, so MARK takes room from the scrolling page instead (68 px in the tall shape); the same thumb reaches it. Only existing parts and roles |
| A mark's evidence (N1.0) | (not drawn) | LIVE's third face, a page in LIVE's place as the network overview is: the tabs, the state, MARK and the capture bar stay. A title, two 64 px arrow slabs and BACK (56 px); when it was set in the caption role; panels as LIVE's: the two windows side by side (length in the value role, the reason and what was seen in the caption role; `NO LOSS COUNTED` status_ok (R3, accepted by the owner 2026-12-02; `EVERY FRAME SEEN` before), lost frames and `LOSSES UNKNOWN` status_warn with `!`), and under them, always, the capture filter in the caption role (`CAPTURE FILTER · EVERYTHING`); a table of counts with each protocol's name in its class hue (§59.2), a protocol the capture could not see as one line `NOT CAPTURED` or `NOT ANALYZED` in the caption role with `-` for its figures; the observations as slabs of three or four lines with a chevron (protocol in its hue, time from the mark and packet number in the caption role, the observation in the value role, a sentence in text_secondary; a packet that left the buffer in status_warn with `!`, no chevron, no tap); the mark's own line in the accent between the two sides; the limits in text_secondary. Wide: two columns. The page is kept off the active screen while it is not shown, so its objects cost LIVE and PACKETS no layout time | the brief asks for labelled windows, the observations and the visibility limits on the existing design system; a page rather than a sheet because the capture's own buttons must stay in reach. Only existing parts and roles |
| Diagnosis sheet: DHCP, ARP, a finding (M12.1) | (not drawn) | the M11.1 sheet with up to fourteen lines; a finding's sheet has four: the finding, `WHAT IT MAY MEAN`, `EVIDENCE · PACKET #n` (OPEN) and the packets around it (LIST) | what was seen is kept apart from what it may mean |
| INSPECT: diagnosis under a layer (M11.1) | (not drawn) | under the layer's findings, in text_secondary: what the DNS or TCP table made of the packet (`ANSWER TO #88 · 84.8 MS AFTER IT`, `CONNECTION REFUSED …`, `NOT A NETWORK FAULT`) | a diagnosis is not a finding, so it is not status_warn |
| INSPECT: a finding under its layer | `! RETRANSMISSION OF #48195 · 187.6 MS EARLIER` | the same when the repeated packet is within the last 8,192 of the buffer, else `! RETRANSMISSION · THIS SEQUENCE WAS SEEN BEFORE`; a layer with a finding opens with the packet | the helper looks back a bounded distance |
| Filter sheet: Findings | (not drawn) | a row that cycles any packet, any finding, each finding | only existing parts; a finding's cell on LIVE is the direct way |
| Save sheet, saved captures | (not drawn) | SAVE's confirmation as the other confirmations; a SAVED CAPTURES panel on setup and a sheet of the newest six, a tap asks before deleting | ADR-016 rules 10 and 16; only existing parts |
| PACKETS: FOLLOW on | (held state shown: FOLLOW secondary) | FOLLOW's word in the accent, as the active tab's; no outline | the selected outline is drawn outside the button and the page's edge clips it |
| PACKETS: the filter in words at Medium and Large | beside FILTER, at Small | beside the buttons where the widest expected words fit (Small); on a line of their own under the buttons where they do not, the sort button taking the room | §46.5: words shortened to `ALL PROTO...` read as nothing; decided from the widest expected words, so the shape does not change as the count grows |
| PACKETS: sort words | `TIME ↓` | `TIME ↓` (oldest first), `TIME ↑` (newest first), `LEN ↑` (largest first): the arrow points where the key grows | the mockup shows one state only |
| PACKETS: finding marks on the rail, `!` sentences | marks and warn sentences | as the mockup since M7: a 6 × 2 px `status_warn` mark for each of at most 64 parts of the view that holds a finding | resolved in M7 |
| PACKETS in landscape | own wide layout (mockup 08) | as the mockup since M9 | resolved in M9 |
| INSPECT: PIN | (no pin control in the mockup) | a 68 × 56 PIN face before the arrows; pinned: the selected outline and its word in the accent, `· PINNED` on the meta line, `PIN` on the row | M6 asks for pins; no new part |
| INSPECT: the selected field's bytes | raised cell and accent-coloured bytes | raised cell and a 2 px accent rule under each byte; the byte text keeps its colour | the hex is one label in the fixed face; per-byte colours would take a label per byte |
| INSPECT: long values | one line | a value wider than 62 % of the row wraps in its right part and the row grows | §46.5 (DNS names, sentences at Large) |
| Filter sheet | (not drawn) | a sheet over the app as the confirmations: PROTOCOL as nine 56 px choices, Host, Port (cleared, not typed), Pinned only, CANCEL, CLEAR ALL, SHOW | only existing parts |
| Figures at Medium and Large (DS §46) | Small only: four session figures in a line, each class's rate beside its word | where the widest expected figure (`8 888 888`, `88.8 GB`, `88 888/s` beside `100.0%`) does not fit, SESSION and LAST SESSION go two by two and every class's rate takes a line of its own under its word; Small keeps the mockup's shape. Portrait at Medium and Large; landscape's wider panels keep the Small shape | seen on Unit B at Large in portrait: dots-mode labels with an automatic height wrap, so `2 961/s` read as `2` over `961/s` and `492 000` as `492` over `000` (§46.5: wrap or grow the row, never break a figure). Decided from the widest expected figure, so the shape does not change in the middle of a capture; a figure wider still gets the same room once seen |

### 59.12 INSIGHT and WHEN (N1.2) [PROPOSED]

**Proposed 2026-11-28** on pull request #196 (draft). The design basis is
the seven INSIGHT and WHEN mockups of N1.1
(`docs/design/packetshark/insight/`, [N1.1.md](../apps/packetshark/neural/N1.1.md) §6),
which the owner approved as drawn on 2026-11-27 (NEURAL decision D8), with the
comparison vocabulary WORSE, BETTER, NO CHANGE, SMALL CHANGE and CAN'T TELL.
N1.2 builds the first, **observation-only** slice of that design: what the
capture saw in the minute before a mark and the minute after, how well it saw
it, and why a comparison cannot be made when it cannot. Automatic problem
verdicts are off (`PSK_IN_VERDICTS 0` in `apps/packetshark/psk_in.h`): no
SLOWER, FEWER, MORE, NO CHANGE or SMALL CHANGE is shown, although the helper
computes them. The verdict words return only with a later decision of the
owner, on field evidence (NEURAL gates G3 and G6). Only existing parts, roles
and tokens are used.

**Where.** WHEN is a panel at the top of a mark's evidence page (N1.0,
59.11), above the windows and the observations; in the wide shape it heads
the left column. The page is reached as before, from the count of marks
beside MARK (`1 MARK ›`). A page that shows a mark's comparisons is the
mark's own page, so a comparison always stands next to the observations and
packets it rests on.

**What the panel says**, top to bottom, every line in words:

- its caption, `WHEN · BEFORE AND AFTER THE MARK`;
- a summary in the caption role: `5 OBSERVED · 2 WITH LIMITS`, or `WINDOW
  STILL FILLING · …` while the minute after the mark is still open, and then
  `OBSERVATIONS ONLY, NO VERDICTS YET`;
- SEEING, in the caption role, status_warn when anything limited the view:
  each window's watched seconds, seconds on HOLD, seconds counted only, seconds
  the capture no longer holds, frames lost (exact or `UP TO n`), `LOSSES NOT
  KNOWN`, and `NOTHING ADDRESSED TO THIS DEVICE SEEN …` when the device sent
  and nothing came back (one-sided visibility);
- five comparisons, each a group of up to four lines: the metric's name in the
  value role (DNS ANSWER TIME, DNS ANSWERS SEEN, DNS FAILURES, DHCP
  DISCOVERS, ARP REQUESTS); the figures before and after in the text role
  (`MEDIAN 31 MS → 120 MS · 60 → 25 ANSWERS`, `60 OF 60 → 40 OF 50 QUESTIONS`,
  `0 OF 66 → 24 OF 50 ANSWERS FAILED`, `158 → 790 A MINUTE · 158 → 790 SEEN`);
  the evidence line in the caption role (`WATCHED · NO LOSS COUNTED`, R3; `WATCHED WITH
  LIMITS` and which; `NOT ENOUGH EVIDENCE` and the engine's reason in words,
  then what was lost or left out), status_warn unless both windows were
  watched whole. A DNS answer is never called missing: where fewer answers
  were seen than before, the line adds `AN ANSWER BY ANOTHER PATH IS NOT SEEN
  HERE` (the N1.2 bench found answers returning by another path read as fewer
  answers); the packets the comparison rests on with their
  state (`PACKETS #812 WHOLE · #830 GONE (EXPIRED) · #901 SUMMARY ONLY`),
  status_warn when one has expired;
- pair A on one line: `BEFORE THE MARK, AGAINST THE TWO MINUTES BEFORE IT ·`
  and its summary.

Insufficient evidence, the limits of visibility and expired references are
said where the figures are, in the warning colour, never only in a summary.

### 59.13 INSIGHT and WHEN: implementation deviations (N1.2)

| Where | Mockup (D8) | Built (N1.2) | Reason |
| --- | --- | --- | --- |
| Verdicts | a card per change with a verdict word in its colour; CAN'T TELL cards | no verdict words; every comparison is listed with its figures and its evidence line; CAN'T TELL appears as `NOT ENOUGH EVIDENCE` and the reason | the N1.2 brief: observation-only, automatic problem verdicts disabled. G0 passed on synthetic data only, and the real-traffic bench (N1.2 record) is not field validation |
| LIVE entry | an INSIGHT row under NETWORK: `MARK 1 · 1 CHANGE AFTER IT`, `SEEING …` | no new row; the count of marks (`1 MARK ›`) leads to the mark's page, where WHEN is | without verdicts the row has no change to name; a suffix on the count (`1 MARK · WHEN`) was cut at Medium and Large in the tall shape and was removed |
| INSIGHT face and lens chips | LIVE's third face; chips WHEN, WHO (LATER), WHY (LATER) | WHEN only, as a panel of the mark's page; no chips | WHO and WHY are deferred by the brief; a chip row of one lens says nothing |
| SEEING strip | a drawn strip: two minutes of reference, the minute before, the minute after, loss ticks and unread spans | the same facts in words on one wrapping line, each window by name | no strip or tick part in pocketui; words carry the numbers the strip only suggests, and they are read at Large |
| Unchanged comparisons | folded into one line | every comparison has its own group | without verdicts nothing is known to be unchanged, so nothing can be folded |
| Pair A | one line | one line, its summary only | as the mockup |
| Wide shape | the list on the left, the selected comparison's sheet on the right | the panel heads the left column, the observations stay on the right | the evidence page's two columns are N1.0's (59.11); a comparison sheet needs a verdict to open on |
| A comparison opened (mockup i6) | a sheet with the verdict, what it rests on, SEEING and the packet references | the packet references are on the panel itself with their state; no sheet | the sheet's head is the verdict; the references, the reason and the limits are all on the panel |

### 59.14 PORT [ACCEPTED]

**Accepted by the owner on 2026-12-15** (proposed 2026-12-14) with PacketShark PORT (protocol 11,
[../apps/packetshark/PORT.md](../apps/packetshark/PORT.md) §7; ADR-016
amendment 7, accepted 2026-12-15). No mockup was
drawn: the app test's screenshots (`PACKETSHARK_SHOTS`, part `port`) are the
reference. Only existing parts, roles and tokens; no new colour, font, size or
role.

**Who it is for.** A technician at a wired jack who wants, in this order:
where the cable goes (switch and port), what the port is (VLAN, voice VLAN,
power, link), what guards it (802.1X, spanning tree), what serves it
(routers, prefixes) and what disagrees. The tab answers the first question
before the person scrolls, and never presents what a switch *says* as what
the device *measured*.

**Navigation.** PORT is a tab of its own, second: `LIVE · PORT · NETWORK ·
PACKETS`, keys 1 to 4 and Tab in that order. AIR captures have no PORT tab
(and no PORT line on LIVE or in the summary): AIR shows LIVE, NEARBY's
NETWORK and PACKETS exactly as before, keys 1 to 3. Tall: four equal tabs
in mockup 01's tab row (126 px each, 56 px high, as §59.1's tabs). Wide:
each tab as wide as its word, as R4 made them; the state's line keeps the
room that is left. Why a tab and not a face of LIVE or NETWORK: the port is
the first thing asked at a jack, and NETWORK is about the network beyond it
(R4 rejected a fourth tab for findings because findings belong with the
devices they name; the port is not a finding, it is a place).

**Layout, tall (528 px).** Top to bottom:

| Part | What | Roles |
| --- | --- | --- |
| CONNECTED TO (a panel, §9) | the port id as advertised, large; the switch's name; its port description; where it came from (`ADVERTISED BY LLDP · 12 S AGO · PACKET 1 204 ›`); a note when there is more to say (two neighbours, a station, quiet for three announcements) | port id `HERO_48`, else `HERO_40`, else `TITLE` wrapping, whichever fits the panel on one line at the text size in force; name `TITLE`; description `TEXT_SECONDARY`; where-from a slab in `CAPTION` with a chevron; note `CAPTION` |
| chips | VLAN, VOICE, POWER, 802.1X, only those with something to say | §9's 36 px chip in `CHIP_OFF`, each in a holder that is its target |
| tiles | LINK, VLAN, POWER, ACCESS, SPANNING TREE, ROUTERS, two by two | slabs; title and kind in `CAPTION` on the first line, the value in `ROW_TITLE` with a chevron, one supporting line in `CAPTION` |
| TO CHECK | PORT's events in the findings' three lines (R4): `! CHECK` or `NOTE` and what was observed, its evidence, its limits and what else it could be | as NETWORK's findings |
| NEIGHBOURS | only when there is more than one, or the one there is advertises as a station | slabs of two lines |
| IPV6 | routers (each a slab), prefixes and DHCPv6 servers (a caption line each) | |
| WHAT THIS CAN AND CANNOT TELL | listening time, the groups joined, the capture filter by name, Wi-Fi, HOLD, the buffer, the three kinds, absence is ordinary | `TEXT_SECONDARY` |

The headline, its chips and the tiles sit 12 px apart (they are one thing);
panels below keep §59's 22 px.

**Hierarchy.** One thing is large: the port id, the answer to "where am I
plugged in". The switch's name is the title under it; every other value is
`ROW_TITLE` or smaller. A long port id (`GigabitEthernet1/0/14`) steps down
to `HERO_40`, then to `TITLE` wrapping, rather than being cut (§46.5). Text
from a frame keeps its case (`Gi1/0/14`): it is evidence, and the technician
matches it to the switch's configuration; PacketShark's own words stay upper
case.

**The three kinds** (PORT.md §1). Every statement says what kind it is, in
words, never in colour:

- ADVERTISED (what a device says of itself; it may be wrong or stale), SEEN
  (what arrived here, and the interface's own state) and INFERRED (a
  correlation, always worded with "may") are a `CAPTION` word: at a tile's
  top right corner (it wraps under the title where both do not fit, at
  Large), and over each line of a sheet.
- The statement itself keeps the role of its line; an INFERRED line is
  never a tile's value and never the first line of a sheet.
- Colour stays what §59.2 made it: `status_warn` only for a warning, with
  `!` and a word (`! CHECK`, `! IPV6 AND 2 IPV6` on a tile a warning event
  concerns); `status_ok` only for LIVE's line when nothing is to check, as
  NETWORK's; the accent only on what leads somewhere (chevrons, the lit
  tab, OPEN and LIST).
- Why words and not hues: the kinds must read in every theme and display
  mode and at a glance where colour already means severity; a hue per kind
  would be a new token.

**Absence** (amendment 7, rule 45) is said as what was not heard and what
that may mean: `NO BPDU SEEN · ORDINARY FOR AN ACCESS PORT`, `NO 802.1X SEEN
· NO EAPOL FRAME IN 01:35 OF LISTENING`, `NONE ADVERTISED · … NOT MEASURED
HERE`, `NO ROUTER ADVERTISEMENT · A NETWORK WITHOUT IPV6 IS ORDINARY`. Before
anything is heard the headline is `LISTENING FOR THE SWITCH` with the time
listened and `SWITCHES USUALLY ANNOUNCE EVERY 30 S`; after three
announcements' worth of quiet it adds that the switch may not send LLDP or
CDP, which is ordinary. POWER is always "as advertised" and "not measured".
Wi-Fi says `SWITCH PROTOCOLS DO NOT CROSS WI-FI` and keeps LINK and ROUTERS;
a capture filter that passes no layer 2 control frame (`IP AND ARP`, `DNS
AND DHCP`) is named.

**Targets.** Every tappable part of PORT is at least `POCKETUI_TOUCH_MIN`
(64 px) each way: the where-from slab, each chip's holder (the 36 px chip
stays the chip §9 draws), the rows of TO CHECK, NEIGHBOURS and IPV6, LIVE's
PORT line (64 px, where DNS and TCP keep their 56), and the tiles (88 px and
more). The tabs stay §59.1's 56 px navigation rows; the summary's PORT line
is the summary's 40 px line (R4). Everything inside the body and clear of the
rounded corners (the app test's `target_ok`).

**Where things lead.** The where-from slab opens its packet in INSPECT; a
chip or a tile opens its sheet; an event, a neighbour or a router opens its
own. Sheets are the diagnosis sheet (§59.11) with the kind over each line:
the observation, the evidence - each with its packet (OPEN, INSPECT) and
the related packets (LIST: PACKETS with FILTER BY on the sender's MAC or
the router's IPv6 address) - and the limits. Back from INSPECT or PACKETS
returns to PORT as it was: the sheet open, the page where it was scrolled,
the person's own list filter back (R4's way back).

**Wide (1232 × 568).** The headline, the chips and the tiles in the left
column at LIVE's 528 px; TO CHECK, NEIGHBOURS, IPV6 and the limits in the
right column, as LIVE and NETWORK do. The page starts 8 px under the top
row.

**The wide top row** holds four tabs now, and PORT's took 72 px from the
state's line, which the owner's decision of 2026-11-25 gave its room back
once a capture has stopped (where, why and how long). Most of it is given
back: the tabs' horizontal padding 8 → 4 px, the state's own left padding
8 → 0, and the capture's buttons in the row 14 → 10 px padding and 104 → 88
px least width; every target stays at least 64 px wide and 56 high, as
§59.7 and R4 have them. Where the line still has no room (Large, beside
MARK and its count) it is shortened by its own rule, and when nothing of it
fits it is left out rather than cut to dots: the chip states the capture
(ADR-016 rule 13), and a companion's mark (rule 20) stays, alone if need be.

**LIVE and the summary.** LIVE's first diagnosis line is PORT's (`PORT ·
SW-ACCESS-12 · Gi1/0/14 · VLAN 20`, `PORT · LISTENING FOR THE SWITCH ·
00:42`, `PORT · WI-FI · ROUTERS ONLY`), from the identity and the totals the
helper sends by itself; a tap opens PORT. It sits above DNS and TCP in
SIGNALS (wide: full width above them under TRAFFIC, which moves DNS and TCP
72 px down and under the fold of the 568 px display; LIVE scrolls there, as
its right column already did), so mockup 01's boxes other than SIGNALS do
not move. The summary after STOP has a PORT line after SEEN, leading to
PORT.

**Cost.** The page is some 190 objects. It waits on a screen that is never
loaded while it does not show, as a mark's evidence does (§59.11), so a
capture that never opens PORT pays no layout for it; its lists are asked
for once a second while it or one of its sheets shows, and the page is
repainted once a capture second, labels written only when their text
changes.

**For the owner.** Accept, change or reject: (1) PORT as the second of four
tabs, and none for AIR; (2) the port id as the one large thing; (3) the
three kinds as caption words, not colours; (4) the 64 px targets of the
chips' holders and LIVE's PORT line beside DNS and TCP's 56 px; (5) the
wide top row's tighter padding for the fourth tab, and the state's line
left out where nothing of it fits; (6) LIVE's PORT line above DNS and TCP in
the wide shape too, which puts them under the fold.

### 59.15 FLOWS [ACCEPTED]

**Accepted by the owner on 2026-12-15** (proposed the same day), with question 8 below, with PacketShark FLOW (protocol 12,
[../apps/packetshark/FLOW.md](../apps/packetshark/FLOW.md) §5). No mockup
was drawn: the app test's screenshots (`PACKETSHARK_SHOTS`, part `flows`:
`flows-map`, `flows-conversations`, `flows-talkers`, `flows-services`,
`flows-sheet`, `flows-wide`, `flows-wide-sheet` and their `-large` faces)
are the reference. Only existing parts, roles and tokens; no new colour,
font, size or role. It follows §59.14's approach throughout: one large
thing, the kinds in words, every target a finger's, the page parked while
hidden.

**Who it is for.** The technician who knows the port (PORT) and now asks:
who talks to whom, how much, how fast; over what; since when, and is it
still going; which packets prove it. The tab answers the first question
in one look (the map) and the rest in one tap (a row, its sheet).

**Navigation.** FLOWS is a tab of its own, fourth: `LIVE · PORT · NETWORK ·
FLOWS · PACKETS`, keys 1 to 5 and Tab in that order (the enum's value is
appended; the screen order is psk_screen_tabs'). AIR has neither PORT nor
FLOWS: its three tabs, its keys 1 to 3, LIVE and its summary are exactly as
before.

- *Tall* (the one rule FLOW adds to the tab row): five equal fifths of
  528 px are 99 px, narrower than NETWORK and PACKETS at Large (104 px of
  §46's button label), so **five tabs share the row in proportion to their
  words** (LIVE and PORT 73 px, NETWORK and PACKETS 129, FLOWS 92 at every
  text size); four or fewer keep §59.1's equal shares (AIR's three). Every
  tab stays 56 px high and wider than `POCKETUI_TOUCH_MIN`, its word whole.
- *Wide:* each tab as wide as its word, as R4 and §59.14 made them. The
  fifth takes 76 px of the top row; the state's line keeps what room is
  left and is shortened from its end, then left out, by §59.14's rule (a
  stopped capture beside the marks' count keeps where and why, `SYNTH0 ·
  BY YOU`, and loses how long, which LIVE's summary still says; at Large
  beside MARK and its count the line has no room and is left out rather
  than drawn as dots). The chip is never cut (ADR-016 rule 13): where the
  row leaves it less than its width (Large, MARK and its count, on Unit
  A's landscape panel with its wider inset) the row **closes up**: its
  gaps, the tabs' and the buttons' 4 px instead of 8, and the tabs' own
  padding none, measured each time the state is painted and opened again
  where the chip would still fit (the one rule FLOW adds to the wide row).
  The app test measures it (`top_row_fits`: nothing past the row's end, no
  two parts overlapping, no word cut or dotted, at Small, Medium and
  Large, on setup, capturing, with a mark and stopped; H6's check on both
  panels: no label cut by a box around it).

**Layout, tall (528 px).** Top to bottom:

| Part | What | Roles |
| --- | --- | --- |
| TRAFFIC MAP (a panel) | the active flows large, the rate now beside it, a line of totals (flows seen, hosts, bytes, peak); the map; what it shows in words; the protocols its lines are drawn in | count `HERO_40` with `ACTIVE FLOWS` in `CAPTION`; rate `TITLE` with `NOW`; totals `CAPTION`; legend: the protocol words in their hues (§59.2) |
| segments | CONVERSATIONS, TALKERS, SERVICES, sharing the row by their words, 56 px | secondary button faces; the chosen one `SELECTED` with its word in the accent |
| CONVERSATIONS | SORT chips (BYTES, RATE, RECENT, LONGEST) and SHOW chips (ALL, TCP, UDP, MINE, ENDED), the address the list is held to (a slab that lets it go), a row per flow, pages of 24 | §9's 36 px chips in holders that are their targets, the chosen one `CHIP_ACTIVE`; rows: a 4 px bar in the flow's protocol hue, `a ⇄ b · SERVICE` in `ROW_TITLE`, its figures in `CAPTION`, a chevron |
| TALKERS (a panel) | addresses ranked by bytes, THIS DEVICE and BROADCAST OR MULTICAST said, out and in as two 3 px bars, flows, peers, rate | `ROW_TITLE` and `CAPTION`; OUT in the accent, IN in `text_secondary`, as NETWORK's share bars |
| SERVICES (a panel) | a row per service with its kind beside its name (INFERRED from a port; SEEN for ICMP, ICMPv6 and another IP protocol) and a 3 px share bar | `ROW_TITLE`, `CAPTION` |
| WHAT THIS CAN AND CANNOT TELL | the port's visibility sentence first, then what bounds the figures | `TEXT_SECONDARY` |

**Hierarchy.** One thing is large: how many conversations are going on
now. The map is the page's picture; the rate is the title beside the
count; every other figure is `ROW_TITLE` or smaller. A row reads as a
sentence (`192.0.2.10 ⇄ 198.51.100.7 · HTTPS`) over its figures (`1.2 MB ·
840 PKT · 96 KBIT/S · 4 MIN 13 S · OPEN`, `PARTIAL` last when frames passed
unseen).

**The map's encoding.** A custom-draw object (as the traffic graph): marks
only, never text.
- *Nodes:* this device at the centre (or the busiest address, said in the
  caption, when this device is not in the busiest flows); the busiest
  others around it from the top, clockwise: eight on an octagon (tall,
  360 px), six on a hexagon (wide, 306 px, where a side slot's label would
  meet its diagonal neighbours). A circle on `surface_raised`, ringed in
  `text_secondary`; this device's ringed in `text_primary`, 3 px; a
  broadcast or multicast address hollow (many may hear it); the address the
  list is held to with the focus ring. The centre is the largest (28 px);
  the others 12 to 24 px by the square root of their share of the busiest
  of them, so a circle's area follows its bytes.
- *Lines:* one per pair with flows, 2 to 12 px by the pair's bytes (the
  same rule), in the protocol hue (§59.2) of the pair's busiest flow, the
  heaviest drawn last; dashed to a broadcast or multicast address.
- *Labels:* each node's address in `CAPTION` on the screen's own fill (as
  a panel's title on its hairline), on the node's outer side - over a
  circle in the upper half, under the others - so no label lies on its own
  lines; one line, cut with dots past 160 px (an IPv6 address).
- *Targets:* each node a 64 px circle laid over the map, slots at least
  66 px apart each way, so no two overlap; a tap holds the list to that
  address, a second tap (or the slab under the chips) lets it go. What a
  tap opens is what was under the finger when it went down: the map, the
  conversations and the talkers are ordered again each second, and a new
  order before the finger lifts does not change it (NETWORK's findings
  likewise).
- *Words:* under it, what was drawn (`THIS DEVICE AT THE CENTRE · 18 OF 24
  FLOWS DRAWN · LINES BY BYTES`) and the protocols in their hues. On AMOLED
  black the hues and the raised circles carry; nothing fills an area.

**The kinds** (FLOW.md §1), in words as PORT's (§59.14), never in colour:
a flow's sheet says over each statement `BEGAN IT · SEEN` (its SYN was
seen) or `BEGAN IT · INFERRED` (the first packet seen, or the ephemeral
port), `SERVICE · INFERRED` (from its port: "a port says what usually runs
there"), `NAME · INFERRED` (from a DNS answer this capture saw: another
name may map to it), `ENDED · SEEN` (FIN each way, a reset) or `ENDED ·
INFERRED` (silent for 120 s). SERVICES says INFERRED beside every service taken from a port (ICMP, ICMPv6 and another IP protocol are SEEN). Counts
are never claimed complete: PARTIAL is said as `FRAMES PASSED UNSEEN:
COUNTS ARE LOW`. The visibility sentence of a switch port is always on the
page and the sheet: `THIS PORT SEES THIS DEVICE'S CONVERSATIONS AND OTHERS'
BROADCAST AND MULTICAST · OTHERS' UNICAST NEEDS A MIRROR PORT` (Wi-Fi's own
words on Wi-Fi; "this port may be a mirror port or a hub's" once others'
unicast was seen). No verdict word: nothing missing, failed or broken,
nothing scored, no percentage (the lint).

**Lines that wrap.** This LVGL breaks a line at a dot or a colon, so a
wrapping `1.2 MBIT/S` could read `1.` over `2 MBIT/S`. FLOWS' figure lines
come in parts (a figure with its unit, an address, a phrase) and the view
starts a new line where the next part does not fit, never inside one;
counts keep their groups with no-break spaces (`1 251`). §46.5's rule,
held on wrapping lines too.

**A flow's sheet.** The two ends side by side, each with its role and kind
and why (one above the other where an address and its port would not fit
its half on one line: an address is never broken at a dot); the service and the name, each with its kind; EACH WAY: the
direction, its bytes and packets, a 6 px bar of its bytes (in the flow's
hue) and a 3 px bar of its packets; THE LAST MINUTE: each direction's last
60 s as columns in the flow's hue (custom draw), while the helper follows
the flow, else why not; TCP TIMELINE: SYN, SYN-ACK, the handshake's time,
FIN or RESET, each a slab to its packet while the buffer holds it; ended
or still active with its kind; PARTIAL; retransmissions and resets
marked; EVIDENCE: FIRST PACKET ›, LAST PACKET › (INSPECT) and ALL ITS
PACKETS › (PACKETS with the view's ninth word, the flow's packets both
ways, named over the list and in the filter sheet, where a row lets it
go); WHAT THIS CAN AND CANNOT TELL; CLOSE. Tall it lies over the page it was
opened from, as the diagnosis sheet; wide over FLOWS' right column, the map
still beside it. Its flow is asked for once a second while it shows; a flow
that has left the helper's table is said so, as it was last.

**Links between tabs.** LIVE's FLOWS line (64 px, after PORT's: `42 ACTIVE ·
1.2 MBIT/S`, a stopped capture's flows seen and peak) and the summary's
FLOWS line (after PORT) open FLOWS; both from the totals alone. A device's
sheet on NETWORK ends with `ITS FLOWS`, PORT's ROUTERS tile (and a router's
sheet) with `FLOWS OF THE ROUTER`: FLOWS held to that address, a SEEN line
with `FLOWS` as its way. INSPECT has `ITS FLOW ›` (64 px) for every packet
but ARP: the helper is asked which flow holds it (`flowof`) and its sheet
opens over INSPECT. Back: from the sheet to the page under it; from
INSPECT or PACKETS reached from a sheet, back to the sheet as it was (R4's
way back, the flow's id kept with it); from FLOWS reached from a device or
a router, back to that sheet, FLOWS' own list as it was.

**Wide (1232 × 568).** The TRAFFIC MAP and the segments in the left column
at LIVE's 528 px; the segment's list, or a flow's sheet, in the right
column. The page starts 8 px under the top row and scrolls; the map's
hexagon keeps it 306 px.

**Targets.** Every tappable part at least `POCKETUI_TOUCH_MIN` (64 px) each
way, inside the body and clear of the corners: the map's nodes, each chip's
holder, the held-to slab, every row (64 px), the pager's buttons, a talker,
LIVE's FLOWS line, ITS FLOW, the sheet's slabs and CLOSE; the segments 56
px as navigation rows; the summary's line 40 px (R4). The app test checks
each, and that no two node targets overlap.

**Cost.** Some 470 objects, parked on a screen that is never loaded while
FLOWS does not show (as PORT and a mark's evidence), so a capture that
never opens FLOWS pays nothing for them. While it shows, the list's page,
the map's page (only when the list asks another question), the talkers
and, on SERVICES, the services are asked for once a second; a label is
written only when its text changes; the map redraws only when what it
shows changed. Host, the app's poll at 8,000 pps with FLOWS showing and
the helper's engine answering: worst 1.0 to 3.5 ms over the app test's
runs (a flow's sheet 1.1 to 2.6 ms), against 4 ms; LIVE, PACKETS and PORT
within the host's noise of the build before FLOW's UI (five runs of
`PACKETSHARK_ONLY=cost` each: LIVE 1.0 to 1.8 ms before, 1.2 to 1.5
after; PACKETS 3.5 to 4.5 before, 3.9 to 4.9 after; PORT 0.4 to 0.5 both).
Not a K230 figure (FLOW.md §6: the C908's decode and store at about 5 to
8 times the host's cost; a device figure waits for H-ETH).

**Decided by the owner on 2026-12-15: (1) to (8) accepted as written,** question 8 included. The questions were: (1) FLOWS as the fourth of
five tabs, none for AIR; (2) the tall tab row shared by the words' lengths
when five tabs show; (3) the active flows as the one large thing, the map
as the page's picture; (4) the map's encoding: circles by bytes, lines by
bytes in the busiest flow's protocol hue, dashed and hollow for broadcast
and multicast, labels on the outer side, eight around (six in the wide
shape); (5) the kinds as caption words over each statement of a flow's
sheet; (6) wrapping figure lines broken only between figures; (7) the
sheet over the right column in the wide shape; (8) in the wide top row,
the state's line losing how long after STOP beside the marks' count (N1's
"room back" now means where and why), and the row closing up so the chip
stays whole on Unit A's panel at Large.

### 59.16 EVIDENCE OUT [ACCEPTED]

**Accepted by the owner on 2026-12-16** (proposed 2026-12-15), question 5 with
the owner's adjustment (below), with PacketShark EVIDENCE OUT (protocol 13,
[../apps/packetshark/EVIDENCE.md](../apps/packetshark/EVIDENCE.md) §4;
ADR-016 amendment 9, accepted). No mockup was drawn: the app test's
screenshots (`PACKETSHARK_SHOTS`, part `evidence`: `evidence-captures`,
`evidence-capture-sheet`, `evidence-export-file-sheet`, `evidence-export-all`,
`evidence-export-full`, `evidence-export-shown`, `evidence-export-flow`,
`evidence-export-device`, `evidence-export-csv`, `evidence-done`,
`evidence-summary`, `evidence-export-chips`, `evidence-export-view-changed`,
`evidence-filter-good`, `evidence-filter-bad`,
`evidence-filter-filters`, `evidence-save`, `evidence-save-pcap` and their
`-large` faces, both orientations) are the reference. None shows an export
being written: on the synthetic source the helper finishes it before the
test's poll sees it run. Only existing parts,
roles and tokens; no new colour, font, size or role. It follows §59.14 and
§59.15: words, not colours; every target a finger's; what is not shown is
parked off the active screen.

**Who it is for.** The technician who has found something and must take it
away: a file Wireshark opens, the part that matters and no more, a report
for someone who was not there, and the truth about what the file leaves
out. And whoever tidies the card afterwards.

**Navigation.** No tab: five tabs stay five.
- *CAPTURES* is the captures folder's name and the page's (not EVIDENCE,
  which already means the packet a statement rests on, and a mark's page).
  It is a face of LIVE, as a mark's evidence is (§59.11): the tabs, the
  state and the capture bar stay, LIVE's tab is lit, BACK, Back and the LIVE
  tab return to LIVE. It opens from setup's CAPTURES panel (M8's SAVED
  CAPTURES renamed, its row the count and size of the folder's files), from
  the summary after STOP (`CAPTURES ›`, and the RECORD line once saved) and
  from an export's outcome (`OPEN CAPTURES ›`). It is not offered while a
  capture runs, and a capture started from under it returns LIVE to LIVE.
- *The EXPORT sheet* is a sheet over the app, as the diagnosis sheet
  (§59.11): it holds a choice and an action, and closes to the page it was
  opened from.
- *Availability.* Only a stopped or reopened capture (once read) exports
  (amendment 9, rule 53). While a capture runs no way to the sheet is
  offered, as SAVE is not: the ways appear when it stops. Chosen over a
  dimmed `EXPORT… · STOP FIRST` because a disabled control on every page
  while capturing is noise where the person's attention is on the capture,
  and STOP is one tap away; the summary after STOP, which every capture
  reaches, carries `EXPORT… ›` first.

**The ways in**, one control each where the page already has its actions,
each opening the sheet with its scope set:

| Page | Control | Scope |
| --- | --- | --- |
| LIVE, the summary after STOP | `EXPORT… ›` beside `CAPTURES ›`, two secondary slabs under its lines (64 px) | the whole capture |
| PACKETS of a stopped capture | the capture bar's first button, the tab's own (`EXPORT…`; FILTER stays in the list's row; FILTER BY keeps its place when a field is selected) | the packets shown: the list itself, by the filter it is made with, every chip and the expression; PINNED beside it when pins exist |
| A flow's sheet | a slab under EVIDENCE, after ALL ITS PACKETS | the flow, both ways |
| A NETWORK device's sheet | its last line, `EXPORT` in the accent | the device, by its address (its MAC without one) |
| A finding's sheet; a TO CHECK item's (PORT) | its last line | the finding (`net:<kind>:<seq>`, `port:<kind>:<seq>`) |
| PORT | the page's last slab, after its limits | a REPORT of the whole capture (CSV: PORT's table) |
| A mark's page | a button under the observations' `DHCP, ARP AND DNS IN PACKETS` | the two minutes around the mark |
| CAPTURES, a capture's sheet | EXPORT… beside OPEN | the whole of it, once reopened |

**Layout, CAPTURES (tall, 528 px).** The title `Captures` and BACK (56 px,
as a mark's page); the folder in `VALUE` (`2 CAPTURES · 3 EXPORTS · 41.2
MB`) and the free space in `CAPTION`; the switch, §9's 36 px chips in 64 px
holders, `CHIP_ACTIVE` the chosen one, only where both kinds are there; who
can read the folder in `TEXT_SECONDARY`; a slab per file, 64 px at least,
the newest first, at most 16: when in `ROW_TITLE` (`TODAY · 15:30`), what in
`CAPTION` (`CAPTURE · PCAPNG · 1.2 MB · WITH ITS RECORD`, `EXPORT · FLOW ·
CSV · 12 KB`), a chevron. *Wide:* what the folder holds at LIVE's 528 px
beside its files. *A file's sheet:* the file's kind as its title, its name
in `ROW_TITLE` (a proportional face, so a long name stays on its line at
Large), when, what, where it opens and how it leaves in `TEXT_SECONDARY`;
a capture's OPEN (the one primary), EXPORT…, DELETE, CLOSE, two by two; an
export's DELETE and CLOSE (the primary, the safe one). Why a row says when
and not the name: the name is the helper's stamp in UTC, and the person
asks "the one from this morning"; the name is on the sheet, for SSH.

**Layout, the EXPORT sheet.** Its title, then four headings in `CAPTION`
with their lines:
- *WHAT* the scope's head in `VALUE` (`PACKETS SHOWN`, `FLOW 9`, `DEVICE
  192.0.2.7`, `2 MINUTES AROUND MARK 2`, `THE WHOLE CAPTURE`), its detail in
  `TEXT_SECONDARY` (`tcp and host 192.0.2.7`, `192.0.2.7:51514 ⇄
  198.51.100.4:443 · TCP`, and for the packets shown the words PACKETS
  shows them under), why a scope cannot be asked for in `CAPTION`
  `status_warn` with `!`, and the switch's chips (the entry's scope, PINNED,
  WHOLE CAPTURE);
- *AS* PCAPNG, PCAP, CSV, REPORT as chips, what the chosen one is and where
  it opens in `CAPTION`; for a CSV, *TABLE* and the tables the scope makes
  sense for, with what a row is;
- *WHAT IT HOLDS* the helper's count in `TEXT_SECONDARY`, a line each: in
  scope; keeping their bytes and in the file; summary only, not in the
  file; expired, gone; an estimated size. A line in `status_warn` with `!`
  only where something is left out;
- *PRIVACY* and *WHERE* in `TEXT_SECONDARY`; FULL's line in `status_warn`
  with `!`.
Then the export's outcome (its file's name in `ROW_TITLE`, its figures in
`CAPTION`, a slab `OPEN CAPTURES ›`), scrolled into view when it changes,
and CLOSE beside EXPORT, the sheet's one primary (`EXPORTING` while the
helper writes). *Wide:* the sheet spans the body, as the diagnosis sheet.

**Hierarchy.** One thing is said first and largest: WHAT the file will
hold. Then the format, then the facts the person must know before the
file exists: how much of the scope is really in it. The size is last of
those, an estimate and said to be (`ABOUT`).

**Words, not colours, and nothing claimed.**
- *Summary only* (its bytes left the buffer: counted, not in a packet file)
  and *expired* (gone from the store) are said by name with their counts,
  in `status_warn` with `!` when not zero; nothing missing is reconstructed
  (amendment 9, rule 56).
- *CSV and REPORT are session summaries.* The sheet asks for the whole
  capture whatever was chosen, says `THE WHOLE CAPTURE · A SESSION SUMMARY`,
  and from a narrower entry `A CSV TABLE DESCRIBES THE WHOLE CAPTURE, NOT
  ONLY FLOW 9`. Their privacy line is the record's (amendment 5): no DNS
  name, no identity; neighbours named only for infrastructure unless FULL.
- *SHOWN means shown.* The export is the list on the screen, packet for
  packet: the sheet names the list, and the helper keeps the packets by the
  filter that list is made with, whatever is chosen there (a protocol, an
  address or a MAC, a port, PINNED, findings, a diagnosis, a flow, an
  expression). It is never retold in other words, so it is never broader.
  If the list is another by the time the helper is asked, the export is
  refused and the sheet says why: `THE PACKET LIST HAS CHANGED SINCE · CLOSE
  THIS AND EXPORT THE LIST AS IT IS NOW`, with EXPORT dimmed. What the count
  says is in scope is the count PACKETS shows.
- *Refusals* are export.fail's codes in words (no space, the card, nothing
  in scope, too large, not now, a scope the helper does not take, a list
  that has changed).
- Every sentence is `psk_xout.c`'s and is tested there; no verdict word.

**The display filter in words.** The filter sheet gains, under its title,
the EXPRESSION: pocketui's single-line text field (§17.1) that the system
touch keyboard types into in the tall shape (the keyboard base in the wide
one, as RIFT's search), APPLY and CLEAR (64 px). The helper compiles; the
shell sends `vexpr`. A bad expression is the text field's own error (§17.1:
its error border and the caption under it, `UNKNOWN WORD AT CHARACTER 9 ·
hots`), and the caret is put at that character; this is the one place
PacketShark shows `status_error` outside the error panel, and it is the
field primitive's, not a panel's. A good one puts its canonical text in the
field and after the chips' words in PACKETS' filter bar. Quick terms from
the context (INSPECT's packet, the flow) are chips that append `and
<term>`; a help line names the words. A block (a slab, its title in
`CAPTION`, three keyed lines) tells the three filters apart: CAPTURE
FILTER (the preset in force, chosen at START), DISPLAY FILTER (what PACKETS
shows), `EXPORT · PACKETS SHOWN` (uses the display filter). SHOW applies the
chips and closes when the helper takes the expression. A way to packets
lets the expression go and Back puts it back (R4's way back).

**SAVE's format.** SAVE's sheet holds two chips, PCAPNG (the default) and
PCAP, and a line of what each keeps (`PACKETSHARK'S FINDINGS AND MARKS AS
PACKET COMMENTS`; `CLASSIC, FOR OLD TOOLS · NO COMMENTS, NO STATISTICS`);
its sentence names the format (`written as one PCAPNG file`).

**Lines that wrap.** This LVGL breaks lines at a dot, a colon and a dash,
so an address, a time or a file's name could be cut. Every line of these
screens that may wrap is fitted between its words (`psk_fit_words`): a
line breaks only at a space, never inside a count's groups (`48 417`), and
a break at ` · ` leaves the dot out, as §59.15's parts do. Chips never
wrap their word.

**Targets.** Every tappable part at least `POCKETUI_TOUCH_MIN` (64 px) each
way, inside the body and clear of the corners: CAPTURES' rows, its switch's
holders, a file sheet's buttons, the summary's two slabs, the sheet's chips
in their holders, `OPEN CAPTURES ›`, CLOSE and EXPORT, the ways in (PORT's
slab, a flow's slab, the sheets' lines, the mark's button), the field's
APPLY and CLEAR and its quick terms, SAVE's two chips; BACK 56 px as a mark
page's; the bar's button as the bar's. The app test checks each.

**Cost.** CAPTURES (about 110 objects), a file's sheet (about 20), the
EXPORT sheet (about 75) and now the filter sheet (about 90 with its
EXPRESSION) wait on screens that are never loaded while they do not show,
as a mark's evidence and PORT do, so a capture that never opens them pays
no layout for them. Nothing is asked of the helper but on a person's tap:
one `xcount` when the sheet opens and one each time a choice changes the
question. The folder is read when CAPTURES opens and after a save, a delete
or an export, never on a timer. Not measured on the host or a unit.

**Validation.** Host only: `tests/psk_xout_test.c` and the app test's part
`evidence`, both shapes, Small to Large, nothing cut or dotted, against the
real helper: its counts on the sheet, a real export (`export.done`, 1,540
packets), the file listed in CAPTURES, and its `badscope` and `empty`
refusals in their words. The progress line is checked only when the poll
sees an export run; on the synthetic source the export finishes first, so
it was never seen. No unit.

**Decided by the owner on 2026-12-16: (1) to (4) and (6) to (9) accepted as
written; (5) with an adjustment:** SHOWN must never export a broader packet
set than the displayed selection; exact support is preferred, and a
condition that cannot be represented exactly refuses the export and says
why. Every condition is now exact (*SHOWN means shown*, above), and the one
refusal left is a list that has changed. The questions were:
1. CAPTURES as the page's name, and as a face of LIVE rather than a tab or
   a sheet (five tabs stay five);
2. no EXPORT… while a capture runs (absent, as SAVE), rather than a dimmed
   `STOP FIRST` on every page;
3. PACKETS' EXPORT… in the capture bar's first slot on a stopped capture
   (FILTER stays in the list's own row), and the other ways in as listed;
4. CSV and REPORT always asked for the whole capture and said to be, with
   the tables offered by the entry's scope;
5. SHOWN translating only the chips an expression says exactly, and naming
   the rest in the warning tone (**not accepted as proposed**: the export
   then held more than was shown);
6. the expression's error as the text field's own (§17.1), the one
   `status_error` outside PacketShark's error panel, with the caret at the
   character;
7. CAPTURES' rows saying when (local date and time) and what, the file's
   name only on its sheet;
8. a way to packets letting the display filter's expression go, and Back
   putting it back;
9. SAVE's PCAPNG and PCAP as two chips on its sheet, PCAPNG first.

### 59.17 RECORDER [ACCEPTED]

**Accepted by the owner on 2026-12-16** (proposed the same day), all thirteen
questions, with PacketShark RECORDER (protocol 14,
[../apps/packetshark/RECORDER.md](../apps/packetshark/RECORDER.md) §6; ADR-016
amendment 10, accepted). No mockup was drawn: the app test's screenshots
(`PACKETSHARK_SHOTS`, part `recorder`: `recorder-setup-sheet`,
`recorder-setup-stop`, `recorder-setup-no-room`, `recorder-setup-on`,
`recorder-live`, `recorder-leave`, `recorder-ended`, `recorder-card-failed`,
`recorder-helper-went`, `recorder-timeline`, `recorder-timeline-running`,
`recorder-timeline-now`, `recorder-timeline-finger`,
`recorder-timeline-then`, `recorder-timeline-minutes`,
`recorder-timeline-summary-only`, `recorder-timeline-flows`,
`recorder-timeline-missing`, `recorder-timeline-interrupted`,
`recorder-timeline-clock`, `recorder-window-packets`, `recorder-window-live`,
`recorder-event-packet`, `recorder-export-history`, `recorder-captures`,
`recorder-file-sheet`, `recorder-delete`, `recorder-delete-left` and the
`-large` faces of most, both orientations) are the reference. Their recordings
are the helper's own, of the synthetic source: a night of eight hours passed
in seconds on that source's clock (a test build's switch). Only existing
parts, roles and tokens; no new colour, font, size or role. It follows §59.14
to §59.16: words, not colours; every target a finger's; what is not shown is
parked off the active screen; lines that wrap are fitted between their words.

**Who it is for.** The technician with a fault that comes once a night. They
start a recording in three taps, know before START what it takes and does,
leave PacketShark open for hours, read it from across the room, and
afterwards find the minute that mattered, see what happened then and open its
packets.

**The word.** A *recording*, always of something (`Record to the card`,
`RECORDING · ETH0`): Doors has an app called Recorder (sound) and PacketShark
a *record* (the JSON beside a capture). In a sentence about what is on the
screen, *recorded* is a stretch that was opened from one.

**Navigation.** No tab: five tabs stay five.
- *Setup's row,* `Record to the card`, the third of CAPTURE OPTIONS, after
  `Stop after`, which then shows the recording's duration. OFF until chosen,
  for the next START alone. A tap opens its sheet; `TURN ON` closes it; START
  says `START RECORDING`. Row, TURN ON, START: three taps.
- *The RECORDING panel,* first on LIVE while a recording runs and after it has
  ended, with the one way to the timeline.
- *The timeline* is a face of LIVE, as a mark's evidence and CAPTURES are: the
  tabs, the state and the capture bar stay, LIVE's tab is lit. It opens from
  the panel, from the bar's `TIMELINE` once a recording has ended, and from
  CAPTURES for a stored one.
- *A stretch* opens as a reopened capture (R5): PACKETS with every packet of
  it, or an event's own packet in INSPECT. Back returns to the timeline as it
  was: the zoom, the moment, the page's scroll. From the timeline Back leads
  to LIVE (this session's recording) or to CAPTURES (a stored one, which is
  then closed). LIVE's tab tapped on the timeline is LIVE's first face: the
  stretch's own summary, with the way back to the timeline on it.

**Against the other options.** FULL and a recording exclude each other, and
each says so where it is chosen: FULL's question adds that Record to the card
is turned off; the recording's sheet says that turning it on sets stored bytes
back to HEADERS. With AIR chosen the row reads `NOT FOR AIR` and takes no tap;
a recording that was on is turned off and the banner says so. A companion's
request starts a capture and never a recording, and no companion holds or
stops one.

**Layout, the sheet.** Its title, then seven headings in `CAPTION`:
*DURATION* (1 H, 4 H, **8 H**, 24 H as §9's chips in 64 px holders; under them
when it ends by the clock: `ENDS AT 06:15 TOMORROW, OR WHEN YOU STOP IT`);
*STORAGE* (100 MB to 4 GB, **1 GB**: the five largest that fit the card beside
the reserve; under them what is free, what is always left free, and what
recordings already take. Where none fits, none is offered, and the line says
how much is free and how much it needs); *WHEN FULL* (**KEEP THE NEWEST**,
STOP, and what the chosen one does: with the first, that the minute either side
of a mark goes last, for up to half the storage); *HOW LONG IT LASTS* (three packet rates, each with its
answer in `ROW_TITLE`, against the duration: `ALL 8 H FIT`, `THE NEWEST 2 H
6 MIN`, `FULL AFTER 15 MIN`; `AN ESTIMATE · 130 BYTES A PACKET, HEADERS ONLY`);
*WHAT IT HOLDS*; *WHERE*; *WHILE IT RUNS* (leave PacketShark open; leaving it
or a link that goes ends it). `KEEP OFF` beside `TURN ON`, the one primary;
`TURN OFF` and `DONE` once it is on. Everything ADR-016's rule 58 asks for is
on this sheet, and again in sentences in setup's PRIVACY panel while it is on,
so START RECORDING is never tapped past it. *Wide:* what is chosen at the
left, what that means at the right, the two buttons beside the title: all of
it on the display at once at Small.

**Layout, the RECORDING panel.** As TRAFFIC's head: how long it has run in
`HERO_48` with `OF 8 H`, and what it has kept in `VALUE` with `OF 1 GB`; a
6 px bar of the accent for how far into its duration it is; then in `CAPTION`
since when packets are kept (`ALL 2 177 501 PACKETS KEPT`; `PACKETS KEPT SINCE
01:05, THE NEWEST 3 H 10 MIN · SUMMARY ONLY BEFORE THAT`), whether the card
keeps up (`THE CARD KEEPS UP`, `THE CARD IS BEHIND · NOTHING IS LOST YET`, `!
1 204 PACKETS NOT WRITTEN: THE CARD WAS BEHIND`), and what happens when it is
full, with how many files are kept for marks; `TIMELINE ›`, a 64 px slab. Once
it has ended the same panel says why (a line for each of ten reasons, in the
warning tone with `!` where it ended before it was asked to), what is kept and
the folder's name. Nothing moves: the same figures in the same places. After a
card that failed every figure is of what the card has, which can be less than
the second before said, and the summary and the timeline are read again.

**The state, on every tab** (rule 13): the chip and the header say
`RECORDING`; HOLD keeps its own chip and the header says both. After it has
ended the bar's first step on LIVE is `TIMELINE`, not SAVE - the packets are on
the card already, and SAVE would write only what memory still holds - and the
last is `CLOSE`, not DISCARD. CLOSE, NEW CAPTURE, Back and a turn of the
display ask first, and say what ends or goes (the recording, what is only in
memory) and what stays. A stretch that was opened has the chip `RECORDED` and
its minutes beside it, in the header and in LIVE's banner with the recording
it is from.

**The screen put out over it** (§56.1; ADR-016 rules 14 and 64). The owner may
put the screen out with the power key while a recording runs, and it goes on.
The first thing on the screen when it wakes is a shell notice: `Recording ·
3:12:05 OF 8 H`, with the sentence that it went on while the screen was off
and that leaving PacketShark ends it; on hold, `Recording on hold`; ended
meanwhile, `The recording has ended` and why. It stays six seconds. A tap puts
it away and opens nothing: opening PacketShark anew would end the recording.
The header and the chip say RECORDING under it, as on every tab. Over an
ordinary capture the key leaves the screen on, and a notice says `The screen
stays on` and `A capture is running. Stop it to turn the screen off.` A press
while it is said does not say it again.

**Layout, the timeline (tall, 528 px).** The title `Timeline` and BACK
(56 px); which recording, how long, and whether it still runs or how it ended,
in `CAPTION`; what a person should know first, only when there is something:
an interruption and what it cost, files somebody removed (their time is SUMMARY
ONLY), packets not written, losses, and events that are not on it for want of
room, so that a gap among them is not read as quiet. Then:

| Part | What | Roles |
| --- | --- | --- |
| TRAFFIC · BIT/S (a panel) | the zooms WHOLE, 2 H, 20 MIN, only those that show less than the whole; the chart; its axis at the clock's round times; the protocols in view in their hues; what each mark of the chart is, only those in view | chips in 64 px holders; the axis and the ladder's words at the fixed Small size (§59.3) |
| the cursor's row | a step either side (72 × 64 px) and between them the chosen stretch by the clock, the day, and how far into the recording | `VALUE`, `CAPTION` |
| WHAT HAPPENED THEN (a panel) | the state by word and what it means; packets, bytes, the busiest second; losses by what they are; OPEN THESE PACKETS, or why not | `VALUE`, `CAPTION`, `TEXT_SECONDARY`; the page's one primary |
| EVENTS AND MARKS (a panel) | eight at a time, paged: when, `! CHECK`, `NOTE`, `MARK` or `THE RECORDING`, and whether its packet is kept; the event by the title its own page gives it; its addresses and how often. None in the stretch: a slab to the nearest | slabs; `CAPTION`, `ROW_TITLE` |
| BUSIEST FLOWS THEN (a panel) | `THE EIGHT BUSIEST OF EACH MINUTE, ADDED UP · A QUIETER FLOW IS NOT HERE`, then six, with the minutes each was among them; no tap: a flow of the stretch is found once it is open | as §59.15's rows |
| WHAT THIS CAN AND CANNOT TELL | | `TEXT_SECONDARY` |

*Wide (1232 × 568):* the chart runs the width of the display, where a time
axis belongs (120 columns of 9 px under a finger instead of 4); the title, the
recording and the zooms share one row over it; the moment is one row under it -
the steps, what happened then, OPEN THESE PACKETS - so the finger and what it
chose are seen at once; the events and the flows lie side by side below.

**The chart.** One custom-draw object, marks only, never text. A column is a
whole number of the history's ten seconds: up to 120 of them for the whole
length, a minute each in 2 H, ten seconds in 20 MIN. Top to bottom:
- *marks and events*: a mark points down with a line through the traffic, a
  warning points up and goes on as a line for as long as there is one in each
  column, any other event is a stroke. Where something is told every minute of
  a night, a triangle a column would be a band that says nothing; a triangle
  with its line says where it began and that it did not stop;
- *traffic*: stacked by protocol in §59.2's hues as LIVE's graph is, on a
  fixed logarithmic ladder that is never rescaled, here 1 KBIT/S to 1 GBIT/S;
  the busiest second of each column as a tick over its average;
- *where frames were not stored or not written*: a short bar in `status_warn`;
- *what is kept*: KEPT a full band, PARTLY half of one, SUMMARY ONLY a
  line; where nothing was recorded nothing is drawn, the baseline included;
- *now*, while a recording runs: a dashed line over the column that is being
  counted. The history counts ten seconds at a time, so the newest have no
  figures yet; they are drawn as now, never as silence, and the words say
  `ITS NEWEST SECONDS ARE BEING COUNTED`.

Every mark has a shape of its own, so the chart reads without its colours; the
legend names those in view, and the chosen stretch says its state by word.

**The cursor.** A 2 px `focus` outline over every lane with a head a finger
finds, on a lighter ground. A finger anywhere on the chart puts it there and
moves it; the figures follow at once, from what is already here; events and
flows are asked for when the finger lifts. A finger that turns out to scroll
the page puts it back. It chooses its column, or the minute around it where a
column is shorter. Zooming in goes to what happened in the chosen stretch (its
first warning, else its first mark, else its first event), else stays where it
was. The timeline opens at the newest mark, else the newest warning, else the
end.

**Words, not colours, and nothing claimed.**
- KEPT, PARTLY, SUMMARY ONLY and NOT RECORDED are always words (rule 66), the
  same as in the CSV tables. Summary only never offers packets; what is gone
  is not rebuilt. Packets that are on the card and were never counted (the
  last seconds before an interruption) are said to be, and open.
- The flows are said to be the eight busiest of each minute, or `IN THIS
  MINUTE` of one, and that the minute being counted has none yet; how long storage
  lasts is said to be an estimate, with what it rests on.
- A reason is given for every control that is there and cannot be used (`THE
  RECORDING RUNS · ITS PACKETS OPEN ONCE IT HAS ENDED`).
- While a recording runs its stored packets cannot be opened: memory is the
  capture's. An event whose packet memory still holds opens at once.
- A stretch with more packets than memory holds opens from its beginning, and
  says before and after where it ends.
- Every sentence is `psk_rec.c`'s and is tested there; no verdict word.

**EXPORT** (§59.16) has two tables more where a recording is open, HISTORY and
EVENTS, after the capture's own. They are the whole recording's, whatever is
in memory, and the sheet says so in place of `THE WHOLE CAPTURE`.

**CAPTURES** lists recordings beside captures and exports: when one began,
`RECORDING · ABOUT 6 H 12 MIN · 812 MB · 84 FILES` (the length only where the
names and dates in its folder tell it), and a chip for each kind that is there:
ALL, CAPTURES, RECORDINGS, EXPORTS. Its sheet: OPEN TIMELINE (the primary),
DELETE, CLOSE. DELETE's question says how long and how large it is; a folder
that holds anything else keeps that, and CAPTURES says so with its name.

**Targets.** Every tappable part at least `POCKETUI_TOUCH_MIN` (64 px) each
way, inside the body and clear of the corners: setup's row, the sheet's chips
in their holders and its buttons, TIMELINE, the zooms, the chart (185 px
high, 149 when wide), the steps, OPEN THESE PACKETS, the events' lines, the nearest's slab
and the pager; BACK 56 px as a mark page's. The app test checks each.

**Cost.** The timeline is 196 objects and the sheet 67; both wait on
screens that are never loaded while they do not show, as CAPTURES does. A
capture that does not record pays for one hidden panel on LIVE (21 objects)
and setup's row. Nothing is asked but: the `rec` line the helper sends once a
second; the columns when the timeline opens, when the stretch on the screen
changes and at most every ten seconds while a recording runs and the timeline
shows; the events and the flows of a chosen stretch once the finger has
lifted. Each second of a running recording writes the panel's figures, or the
timeline's one head line. Host, the app's poll at 8,000 pps with a recording
running (the app test's figures): LIVE 0.8 to 2.0 ms at worst, the timeline
with its refresh 1.2 to 2.8 ms (eight runs). Not a K230 figure.

**Validation.** Host only: `tests/psk_rec_test.c` (every word and figure, both
kinds of listing and deleting on a folder the test fills; the words shared
with the CSV tables, and every view against the history that answers it) and
the app test's part `recorder`, through the helper that records, both shapes,
Small to Large, nothing cut, dotted or overlapping: a recording on the wall's
clock; a night of eight hours with its oldest files gone, a mark's kept, a
hold, and minutes the card took nothing of; a stretch opened, inspected and
exported; the same night from CAPTURES; files removed, a damaged journal, both
processes killed, storage full, a card that fails, a clock set an hour on, the
helper gone, left by Back and by Home, more packets than memory holds. No unit:
hours in the foreground, a finger's precision on the chart, reading the panel
from across a room, a live interface and a real card are not known.

**Decided by the owner on 2026-12-16: all thirteen accepted as written.** The
130 bytes a packet (12) stay a host's round figure until a unit has written
recordings. The questions were:
1. `Record to the card` as a row of CAPTURE OPTIONS with a sheet of its own
   behind it, on for one START alone, and START RECORDING on the bar;
2. the first choices: 8 H, 1 GB, KEEP THE NEWEST (amendment 10's question 2);
3. the elapsed time as the one large thing of the RECORDING panel, over the
   traffic's rate, for a glance from across the room;
4. after a recording has ended, TIMELINE in SAVE's place on the bar, and CLOSE
   in DISCARD's;
5. the timeline as a face of LIVE, and its chart across the whole width in the
   wide shape;
6. the fixed ladder 1 KBIT/S to 1 GBIT/S in bits a second (LIVE's counts
   packets), with the busiest second as a tick;
7. what is kept drawn in the accent: it is what can be opened;
8. zooming in going to what happened in the chosen stretch rather than to its
   middle;
9. opening a stretch over the recording's own session asking first, though its
   packets are on the card: what goes is the tables of the whole session;
10. MARK from the timeline staying on it, instead of opening the mark's page;
11. a companion's HOLD and STOP refused while a recording runs (amendment 10's
    question 5; `docs/api/shell.md` says so);
12. the 130 bytes a packet that the sheet's estimate rests on: a round figure
    over the 124 and 112 of two host measurements (RECORDER.md §7), to be
    looked at again with what a unit writes;
13. a warning that goes on drawn as a line from where it began.

### 59.18 The wide top row's targets, and LIVE in the wide shape [ACCEPTED]

The owner chose this part of the visual refresh
([packetshark/refresh/README.md](packetshark/refresh/README.md)) for 0.7.0 on
2026-12-25, and **accepted it the same day** as built, on Unit A: the row's
buttons after a finger test, and LIVE as seen there
(docs/hardware/PACKETSHARK_ACCEPTANCE.md 10.5, which also says what was not
run). The rest of the refresh's mockups come after 0.7.0. The tall
shape is not changed. Only existing colours, roles and tokens.

**The row** is 92 px (`PSK_TOP_H_WIDE`, 10.5 mm; 72 before), along the
display's top edge. A tab is a word over a 4 px accent rule at the row's foot,
as wide as the tab, at least 84 px (64 where the row closes up); it has no box
until it is pressed, and its word is the page's text colour, not the
button's (Neon's button ink is dark). Where the state does not fit, the row
closes up in three steps, each only when the one before was not enough:
narrower tabs and gaps; the state's line under its chip; the tabs' words close
together. That a companion is reading, and which minutes of a recording are
shown, are always whole. The row's words are `POS_STYLE_BUTTON_LABEL` at Medium at
the least (`pos_style_least_medium`): at Small they are Medium's, at Medium
and Large the text size's own. `NEW CAPTURE` is on two lines.

**Its targets** (`apps/packetshark/ui/psk_edge.c`) are not what is drawn. They
share the row's strip from glass to glass: Back has the left corner, the last
button the right one, neighbours meet in the middle of their gap, and each
reaches 12 px (`PSK_TOP_REACH`) below the row. None is over the state. The
reach lies over the pages' top padding, so no page starts higher than 12 px
under the row (LIVE, NETWORK, FLOWS, PORT, CAPTURES and a mark's evidence had
8, the timeline 4). A finger on a target presses its control and lights an
accent bar under the row, past the finger; one that slides off lets it go,
and nothing happens, not even on the neighbour it slides onto. What a press
means is decided when the finger lands, from the row as it is then. Under a
sheet there are no targets.

**FILTER** is in the wide row on PACKETS alone. On the other tabs it took the
room of the tabs and of MARK; the key `F` works on all of them, as before.

**LIVE.** On the left, 640 px: the rate, the throughput over what the capture
has counted (`48 417 PKT · 9.9 MB`), and the graph 256 px high, its columns
7 px and 3 apart, on the same fixed ladder (59.5). No frame, no titles, no
time axis: the readout under the graph names a column's second. On the right:

- *The classes* as one strip of their shares of the session's stored packets,
  in 59.2's order, 2 px between two; a class that is there has at least 3 px.
  Under it the largest, at most four, in words and percent, each a tap to its
  packets, and `+N ›` for the rest, a tap to NETWORK. The names do not change
  places under a finger.
- *The buffer* as one line: `BUFFER 41%`, a bar, and `0 DROPPED` in the OK
  tone or the count in the warning's.
- *NEEDS A LOOK*: a row for each of the six findings that was counted, the
  count first, 64 px, in the order they had; `3 SIGNALS AT 0` says how many
  have none. With none counted the heading is `SIGNALS` and says `6 SIGNALS AT
  0`. Then PORT's, FLOWS', the DNS, TCP and NETWORK lines as before.

**What moves is the capture's own data.** The newest second has a halo while
capturing, redrawn when the second is; an amber diamond stands over a second
in which findings were counted; a second that dropped packets, or was on
HOLD, is hatched. A finding's row lights once (350 ms) when it is counted
again after five quiet seconds. A stats line that comes more than 1.5 s after
the one before marks no second: which one it was is not known.

**What this gives up.** The line of the state has less room. After STOP, with
the count of marks beside the buttons, it says why (`BY YOU`) and no longer
where; with a companion reading there may be room for neither, and SESSION
SUMMARY says it. Three of the findings' rows fit above the lines under them;
with more, the column scrolls. The per-second rate of each class is not on
LIVE in the wide shape (the readout and NETWORK have the shares).

### 59.19 A capture behind another screen [PROPOSED]

Behaviour is ADR-016 amendment 11 (accepted 2026-12-25); how it looks is for the
owner to accept on a unit (H-BG-2).

- **The mark**: a 32 px pill, 4 px under the middle of the top edge, on the top
  layer: a 12 px shape and one caption (`CAPTURE`, `CAPTURE FULL`, `RECORDING`,
  `CAPTURE HELD`, `CAPTURE STOPPED`). Running is a disc, held a ring, stopped a
  square; `status_error`, `status_warn` for FULL and HOLD, `text_secondary` when
  stopped. Its target is the mark and 4 px around it: from the panel's edge to 40 px
  down, since an app's tabs begin there (owner, 2026-12-26).
  A notice goes under it.
- **Its sheet**: the power menu's panel and buttons (§17.5). Open, Stop, Close;
  once stopped Open, Discard (a second tap), Close; under the lock Stop and Close.
- **Setup and LIVE**: the row *Keep running when I leave*, ON or OFF.
- **Controls**: a glass row in the subtitle's place. In portrait the title goes
  while it shows, since the mark lies there.

### 59.20 MIRROR, a mirror port's capture [PROPOSED]

Behaviour is ADR-016 amendment 12 (accepted 2026-12-25), switched off in every
shipped build. How it looks is for the owner to accept on a unit.

- **Setup**: the row *Promiscuous mode* becomes *Port mode*, `PORT VIEW` or
  `MIRROR` in `status_warn`, on a wired interface of a build that offers it.
- **Its sheet**: the confirmation sheet, three numbered sentences, CANCEL first
  and START MIRROR.
- **While it runs**: the state's chip reads `MIRROR` or `MIRROR REC` in place of
  `CAPTURING` and `RECORDING`, and `MIRROR` stands before the interface's name.
  The mark (§59.19) reads `MIRROR`, `MIRROR FULL`, `MIRROR REC` or `MIRROR HELD`.
- **A second copy** ends its row's text with `[COPY]`.

### 59.21 A capture sent live [PROPOSED]

Behaviour is ADR-016 amendment 13 (accepted 2026-12-25). How it looks is for the
owner to accept on a unit.

- **Its sheet**: the request's sheet (§59), REFUSE first, START or START FULL.
- **While it runs**: the state's chip reads `SENDING`; the line beside it ends with
  `n NOT SENT`. LIVE has a row *Sent to a computer*, `status_warn` once any is
  missing. The mark (§59.19) reads `SENDING`, `SENDING FULL` or `SENDING HELD`.
- **Receiver gone**: `STOPPED` with `RECEIVER GONE`.

### 59.22 COMPARE [PROPOSED]

Behaviour is ADR-016 amendment 14 (accepted 2026-12-26). How it looks is for the
owner to accept on a unit.

- **Its way in**: a slab `COMPARE…` under EXPORT… and CAPTURES in the summary.
- **The places**: a full sheet, a row each, `SAME GATEWAY` over the name in the
  accent. Under them the field, KEEP AS REFERENCE (REPLACE when the place has one)
  and what is kept.
- **The comparison**: a row for each kind, its word over it: `DIFFERS` in the accent,
  `SAME` and `CAN'T TELL` plain. Rows that differ come first, then the addresses
  they name. `status_ok` and `status_warn` are not used: a difference is no verdict.
- **In CAPTURES**: `REFERENCE`, with DELETE alone.

## 60. Amendment AQ — The Games Hub [ACCEPTED]

**Accepted by the product owner, 2026-11-17,** after reviewing the visual
results: Concept C, "Poster Wall", and the final visual design as built
(the captures in [games-hub/captures/](games-hub/captures/)), with the
merge of PR 143 and PR 144 authorised. The acceptance rests on the Unit A
gate of the same day (60.8), whose steps 1-5 passed by injected taps and
keys. It does not record a check that was not made: a physical finger on
the panel, the physical keyboard base, the production (non-hooks) binary,
the art read from the SD card on a cold start, and direct inspection on
the AMOLED under the glass are not validated (60.8).

**Proposed 2026-11-17** on branch `feature/games-hub`. The Games folder of
§39 and §47.2 opens as a dedicated, art-led screen - the Games Hub - instead
of a folder page. The direction is Concept C, "Poster Wall", of the design
exploration in [games-hub/](games-hub/README.md), which the owner chose on
2026-11-16; its reference is the two Concept C mockups
([portrait](games-hub/mockups/c-poster-wall-portrait.png),
[landscape](games-hub/mockups/c-poster-wall-landscape.png)), and what is
built is shown by the captures in [games-hub/captures/](games-hub/captures/).
The owner settled the package's open decisions 2-6 on 2026-11-16: a fixed
palette and art in every theme (60.2), the order RotorTerror, Relay Nine,
then Fleet, Radar, Timber, Solitaire, Blackjack, Poker, 2048 (60.1), the
lobby's wording as mocked and no player count (60.4), art generated in the
repository (60.6), and the poster names baked into the art (60.6).

It amends §1-§2 for this one screen (gradients and large bright fills, as
§31 did for the environment), §39.3 and §47.2 (what the Games folder's page
is), and adds eighteen fixed style roles (`POS_STYLE_HUB_*`). It adds no
token and changes no theme, no other folder, no navigation rule and nothing
in an app. Nothing in §1-§59 is renumbered. **Gated on Unit A on
2026-11-17** with a non-persistent kit of `fa7a45ea`: steps 1-5 of 60.8
PASS by injected taps and keys, step 6 in captures only, step 7 open for the
owner (docs/hardware/GAMES_HUB_GATE.md).

### 60.1 The wall

Every game is a poster on one wall; the wall does not scroll and has no
hidden state. RotorTerror and Relay Nine are large posters, each with a
FEATURED chip and a PLAY slab; the other seven are colour tiles with their
names in condensed poster lettering (2048's tiles are its name); the
Multiplayer Lobby is a poster of its own (60.4).

| | Portrait (568 x 1232) | Landscape (1232 x 568) |
| --- | --- | --- |
| RotorTerror | 528 x 300, across the top | 378 x 468, at the left |
| Relay Nine | 258 x 310, under it at the left | 290 x 468, beside it |
| Fleet, Radar, Timber | 125 x 150 (a 2 x 2 block with 2048) | 155 x 146, the top row of a 3 x 2 block |
| Solitaire, Blackjack, Poker | 169 x 160, a row of three | 155 x 146, its second row |
| 2048 | 125 x 150, in the block | 155 x 156, under Solitaire |
| Multiplayer Lobby | 528 x 200, across the foot | 319 x 156, beside 2048 |
| Wall | x 20..548, y 116..1116 | x 30..1202, y 76..544 |

10 px between posters. The geometry is `ui/shell/hub_layout.c`, pure C and
host-tested (60.7). The wall is made for the panel and never scaled: a wider
content area centres it, and one that cannot hold it - above a keyboard, or
where a corner square or the status cluster would cover a poster - gets no
hub (60.5).

Header: the way back is the screen's top-left corner exactly as on a folder
page (§48: the same slab at the same place, in the hub's surface colour),
"Games" beside it (sans 48 semibold in portrait, 28 semibold in landscape),
and "9 GAMES · 2 FEATURED" in mono 14 - under the header row in portrait,
in it in landscape, clear of the status cluster (§36). Portrait ends with
one hint line, "TAP A POSTER TO PLAY".

Safe area (§21.1): no poster lies in a corner square in either orientation.
Landscape therefore keeps 30 px side margins, where the mockup drew 24, and
starts the wall under a 72 px header row, where the mockup had none; its
posters are 468 px tall for 482 and its tiles 146 for 152 (60.9).

### 60.2 One palette, in every theme

Like the environment (§31.1), the hub has a fixed palette and its own art
and looks the same in `doors`, Neon and every other theme: ground `#0b0b0a`,
text `#eeeae2`, secondary `#a8a399`, surface `#161513` with a `#36332e`
hairline (the `doors` theme's Normal values, §32.1), and the accents its
posters are drawn in - coral `#ff8a6a` and mint `#a5f0d2` (RotorTerror),
amber `#e0a83a` and `#f0b23a` (Relay Nine), the lobby's blue `#8c9aff` and
`#c5ccff`. They are roles in `pos_styles.c` (`POS_STYLE_HUB_*`), not tokens,
and Neon does not replace them.

The display mode applies (§6, §8): **Night** dims the art by the rule the
portal icons use (black at 110/255) and the chips and PLAY with it, so no
fill is brighter than its poster, and dims and warms the text by §8's night
rule; **Outdoor** draws the text white and leaves the art as it is. The
status cluster over the hub is the launcher's, unchanged.

### 60.3 Type and the text size

Live text uses existing bitmap faces only: sans 48 and 28 semibold, sans 16,
mono 14, mono 16 medium and mono 22 medium. The game logos and the poster
names are part of the artwork (60.6), not fonts.

The hub keeps its type at every text size (§46.4): the wall is laid out to
the pixel, as Fleet's board is, and its names are pictures. Nothing on it is
a sentence to be read at length, and no role on it follows the setting.

### 60.4 Touch, keys and the lobby

- **A tap on a poster plays that game** - anywhere on it; PLAY is drawn on
  the featured posters and is not a separate target. The smallest poster is
  125 x 150 (the package's floor is 96 x 118), PLAY 134 x 52 at its smallest.
  A held poster shows the focus frame. There is no long press (60.9).
- **Keys** (§17.4, §39.5): the first arrow shows the focus, on RotorTerror;
  the arrows then move a 3 px frame in the hub's text colour across the wall
  by its geometry - to the nearest poster in that direction that lies beside
  the focused one, and of several equally near the one whose edge starts
  closest (Down from RotorTerror is Relay Nine; Right from Relay Nine is
  Fleet). At the wall's edge the focus stays. Enter or Space plays. Esc,
  Backspace, Back and the back corner return to the launcher's page with the
  focus on the Games cell; Home, Lock and Controls are §39.4's.
- **Timber** is portrait-only (§53). On the landscape wall its poster
  carries a PORTRAIT badge, and playing it turns the display as §53.2 says;
  the hub adds nothing to that.
- **The Multiplayer Lobby is a preview only.** It says MULTIPLAYER LOBBY and
  COMING SOON, "Not available yet. Reserved for linked play." (portrait),
  and shows HOST GAME and JOIN GAME disabled - a dashed outline and a
  padlock. It takes no tap and no key focus, and no networking, discovery or
  session code is part of this amendment. The two device marks are
  illustrative; no player count is shown. It is one widget inside one tile,
  so a later amendment can make it live without the wall being laid out
  again.

Everything else about the Games folder is unchanged: its cell on the
launcher, `shell.folder {"id":"games"}`, coming home from a game to the
folder, a rotation restart in it (`DOORS_LAUNCHER_FOLDER=games`), Lock and
Controls over it.

### 60.5 When there is no hub

The hub stands for exactly its nine games. Games opens as the ordinary
folder page of §39.3 - as before this amendment - when the Games folder
holds any other set of apps (a build without one of the nine, or with a
tenth), when the content area cannot hold the wall, or when any of the ten
art files of the orientation is missing, damaged or not its tile's size.
The reason is logged; nothing is fatal, as §31.6 says of all runtime art.

### 60.6 Art

Twenty RGB565 files, `ui/assets/doors/hub-<game>-<orientation>.bin`, one per
tile and orientation at exactly the tile's size, 2,045,136 bytes in all;
read when the hub opens and released when it closes (`ui/shell/art.c`), so
the hub holds about 1.0 MB while open (1,000,200 bytes of pixels in portrait,
1,044,696 in landscape) and nothing afterwards. Rounded corners, scrims,
scanlines, logos and names are baked in against the hub's ground: nothing
is blended, scaled or animated at run time.

The posters are drawn in the repository by `tools/design/gen_games_hub.py`
- each game in its own palette, the two featured ones after their own title
screens - rendered once per orientation by a headless browser and cut at
the model's rectangles into `docs/design/games-hub/art/*.png` (committed,
with the two wall SVGs). `tools/design/gen_doors_ui.py` (standard library
only) turns each PNG into its `.bin`, Floyd-Steinberg dithered like the
backgrounds, and records it in `MANIFEST.txt`. The lettering is IBM Plex
Sans Condensed and IBM Plex Sans (OFL 1.1); card suits and marks are drawn
as paths; no system typeface is in the art.

The runtime art budget of `tests/doors_ui_assets_test.sh` rises from 9 MiB
to 11 MiB for it (all runtime art is now 11,355,300 bytes; it was 9,310,164).

### 60.7 Validation on the host

`tests/hub_layout_test.c` (make test; both orientations with and without the
status cluster, square corners, 1920 x 1080: no two tiles overlap, all fit
the content area and the wall's box, none under the cluster or in a corner
square, launch targets and PLAY at least their minimums, the lobby's parts
inside it and apart, the header clear of the back corner and the cluster;
the sizes of 60.1 to the pixel; the frames that are refused; the hub's
games against the launcher's table; every arrow from every poster, the
lobby never reached), `tests/home_folder_test.c` (the running launcher under
a real pointer and the key stream: the wall in both orientations, a tap on
a poster, on the lobby and on HOST GAME, the keys, Enter, Esc, Backspace and
the way back, fifty open/back rounds with every object and all art given
back, a missing game and a missing art file falling back to the folder
page), `tests/launcher_folder_shell_test.sh` and
`tests/launcher_groups_shell_test.sh` (the running shell: `shell.folder`,
`shell.info` `hub` and `hub_lobby`, a tap on a poster and on the lobby by
`shell.tap`, home from a game, forty open/close rounds, the wall pixel for
pixel the same in the Ice and Neon themes, the fallback without art, a
rotation restart into the hub in both orientations, the layout audit at
Small, Medium and Large) and `tests/doors_ui_assets_test.sh` (every poster
is what the generator makes from its PNG, exists for every tile of the
model in both orientations at its tile's size, and is in the manifest).

### 60.8 Gate

The owner accepted §60 on 2026-11-17 with the gate in the state described
here; the open items below stay open and are to be checked on a unit with
the installed production build.

Run on Unit A on 2026-11-17 (docs/hardware/GAMES_HUB_GATE.md): steps 1-5
PASS - the wall built 10 ms after its first file was read, memory back to
its level after twenty open/close rounds, every poster launching, the lobby
inert, the keys, rotation in the open hub and Timber from the landscape
wall. Taps and keys were injected (`shell.tap`, `shell.key`) into a
test-hooks build; a physical finger, the keyboard base, the production
binary, the art read from the SD card on a cold start and the look on the
glass (step 6, and step 7 on the unit) are still open. The gate,
on unit A or B, both orientations, by touch and by the keyboard base:

1. Open time: from the tap on Games to the wall drawn (the art log lines
   give the read time of each file), against the folder page's.
2. Memory: RssAnon before opening, while open and after closing, and after
   twenty open/close rounds (the art is mapped and unmapped, §31.6).
3. Every poster launches its game by finger; the lobby and its two buttons
   do nothing; the back corner, Back and Home behave as on a folder page.
4. The keys cross the wall as 60.4 says; Enter plays; Esc returns.
5. Rotation in the open hub (the restart of §21.2) comes back to the hub in
   the other orientation; Timber from the landscape wall turns the display
   and comes back to the hub (§53).
6. Normal, Night and Outdoor; `doors` and Neon: the wall reads on the AMOLED,
   the 30 px landscape margins keep every poster out of the glass's corners,
   and dithering shows no banding in the dark gradients.
7. For the owner's eyes: the posters themselves.

### 60.9 Implementation deviations

Meaningful differences between what is built and the Concept C mockups.

| Where | Mockup | Built | Reason |
| --- | --- | --- | --- |
| Portrait header | back chevron and "Games" in a second row under a status line; wall from y 140 | the back corner and "Games" in the top row; the count on a line under it; wall from y 116, hint at y 1142 | §48: the way back is the screen's corner on every shell page; the status line of the mockup is the status cluster (§36) |
| Landscape header | none; "DOORS / GAMES" in a status line; wall y 62..544 | a 72 px header row with the back corner, "Games" and the count; wall y 76..544 | the hub needs a way back a finger can reach, and §48 fixes where it is |
| Landscape sizes | featured 390 and 290 x 482; tiles 155 x 152; 24 px side margins | featured 378 and 290 x 468; tiles 155 x 146 (2048 and the lobby 156); 30 px side margins | the header row above; §21.1: 24 px put the RotorTerror poster and the lobby in the bottom corner squares |
| Count | "9 GAMES" over "2 FEATURED", two lines | one line, "9 GAMES · 2 FEATURED" | one line fits beside the cluster in landscape; the same words in both |
| Hint | "TAP A POSTER TO PLAY · HOLD FOR DETAILS" | "TAP A POSTER TO PLAY" | hold-for-details is not built: there is no details surface to open yet |
| Landscape "ARCADE ACTION" on RotorTerror | a genre line beside PLAY | left out | portrait has none; one treatment for both |
| Lettering | Bahnschrift and Impact (system faces) | IBM Plex Sans Condensed bold, italic and sheared for ROTOR / TERROR | only OFL-licensed faces in shipped art |
| Card suits | glyphs of a system symbol font | drawn as paths | the same |
| Lobby | four player-slot rings | left out | owner decision 4: no player count |
| Lobby buttons | rounded dashed outline | square-cornered dashed outline | LVGL dashes straight horizontal and vertical lines only; drawn live so the widget can become real |
| Focus frame | drawn on Fleet in the landscape mockup | shown once a key is used, starting on RotorTerror; also while a finger holds a poster | the launcher's rule for the key focus (§39.5) |

## 61. Amendment AR — Game inks and colour by name [ACCEPTED]

**Accepted by the product owner, 2026-12-01,** with PR 202 (`fix/style-lint-cards-zabbix`): both decisions below, as built.
The acceptance rests on host evidence only (61.4); nothing here was
checked on a unit.

**Why.** §4 and §8 let colours be written only in the theme engine
(`ui/pocketui/pos_theme.c`, `pos_styles.c`), and `tests/style_lint.sh`
holds it. Two things landed that broke the rule without a decision: the
Lamplight card table wrote its palette in `ui/cards`, and both it and the
Zabbix console set colours straight on objects. The lint had failed on
master since, and with it the RIFT workflow that runs it. This amendment
says where such colours belong; it changes no colour.

### 61.1 A game's inks are the theme engine's

A game with authored art keeps its palette in the theme engine as a named
set of inks, the same in every theme and mode: Relay Nine's
(`pos_game_color`), the Kestrel's cockpit, and now **Lamplight's**
(`pos_cards_color`, `pos_cards_rgb`; `enum pos_cards_ink`): the table's
five (ivory, gold, dim, dark, room), a shade for shadows and the night's
dimming, the court cards' seven, the three cloths lit and deep, the four
chips body and rim. The game's sources name an ink and never a colour.

The cards' own paper and suit inks stay what they were: each game's art
file (`apps/<game>/art/cards_palette.txt`), generated into the build. A
second generated file for the table was the alternative and was not taken:
one mechanism for a game's interface inks, the one Relay Nine set.

Game inks are not tokens. They carry no meaning outside their game, are not
offered to any other screen, and do not follow a theme; Night dims the card
table's scene by its own rule (the Lamplight table's, not §8's).

### 61.2 Colour on one object, by name

Some objects are coloured by what they say: the stripe of a problem by its
severity, a dot by a host's state, the arc of a gauge. A role style (§8)
cannot carry a colour that is data. For these alone the engine offers

- `pos_obj_paint(obj, what, token, dim, selector)` and
- `pos_cards_obj_paint(obj, what, ink, selector)`,

where `what` is the background, the text, the border or the arc. The app
names a **token** - whole, or `dim`: half way to `surface`, a quieter shade
of the same meaning (an acknowledged problem; the lower of two severities
that share a tone) - or, in a card game, an **ink**. The engine sets the
colour. No app writes one, and `tests/style_lint.sh` forbids every raw
colour as before; `pos_theme_color_dim` gives the dim shade for a draw
callback.

Rules:

- Not a way round roles. Where a role exists or a new one would do - a
  panel, a button, a caption - it is a role. `pos_obj_paint` is for a
  colour that changes with the data shown.
- A colour set this way is the object's own and **does not follow a theme
  change by itself**. The app sets it again when the theme changes
  (`pos_event_theme_changed`, or by reading the tokens on its next paint, as
  Zabbix does). A game ink needs no such care: it is the same in every theme.
- Tokens only for system screens. Inks only inside their game.

### 61.3 What uses it

| | |
| --- | --- |
| `ui/cards` (Blackjack, Hold'em, Klondike) | every colour an ink; the room, the labels, the buttons and the back mark painted with `pos_cards_obj_paint` |
| `apps/zabbix` | stripes, dots, severity bars and the availability ring painted with `pos_obj_paint` from a token and a dim flag |

### 61.4 Evidence

- `tests/style_lint.sh`: 0 failures (2 on master before).
- Simulator, against master: 19 screens of the three card games (both
  orientations, Night) byte-identical; `zabbix_app_test`'s 27 screens
  byte-identical but for two, which differ only in the last digits of the
  age column (30s / 31s: the wall clock; every differing pixel is in that
  column).
- A theme changed while the app is open, against the same screen started
  fresh in that theme (Neon, Outdoor, Night): the card games pixel-identical;
  Zabbix OVERVIEW and HOSTS identical but for one digit of "3s ago".
- `zabbix_app_test` 137, `bj_app_test` 211, `sol_app_test` 261,
  `poker_app_test` 57562 checks, no failure; the games' and Zabbix's lints
  clean.
- Not validated: anything on a unit; the cross build; Zabbix's PROBLEMS and
  STATUS tabs across a live theme change (their rows are painted by the
  code OVERVIEW's and HOSTS' are); motion frames.

## 62. Amendment AS — RetroAmp [ACCEPTED]

**Accepted by the product owner, 2026-12-02,** with PR 209
(`claude/retroamp-doors-a9fcfb`): all four decisions of §62.7, as built.
The acceptance was given on host evidence (§62.6); an automated pass on
Unit A followed the same day and was accepted by the owner on 2026-12-03
(§62.6). It replaces the MP3 screen of §40 (§40.1-§40.3 and
§40.5; §40.4, the launcher place and icon, stands, with the label now
`RetroAmp`). Nothing else is renumbered. The app is described in
`docs/apps/RETROAMP.md`.

**Why.** MP3 becomes the Doors edition of an existing product, the RetroAmp
players for Windows and Android, and is to be recognised as one of them.
That family's identity is a drawn piece of hi-fi - a chassis, a phosphor
display, LED meters - which no Doors theme can be: the decisions below are
what that costs the system, for the owner to accept or refuse.

### 62.1 An app with a look of its own

RetroAmp does not take its colours from the Doors theme. Its chassis and
display are the same in Carbon, Ice, Olive, Slate, Brass and Neon, as a
record player on a desk is the same in any room. Precedents: the Terminal's
authored palettes (§49.6) and the card table (§61). The shell's header
above it, and everything outside the app's body, stay the theme's.

Display modes are still honoured: every ink is dimmed and warmed in Night
and what is drawn in is lifted in Outdoor, by the same rule as the
Terminal's palettes.

### 62.2 Skin inks are the theme engine's

The colours live in `ui/pocketui/pos_styles.c` as `pos_amp_ink(skin, ink)`
(§61.1's rule: an app writes no colour). The chassis inks are RetroAmp for
Android's `RetroColors`, unchanged, and the same in every skin. A skin
changes the phosphor, the glass, the spectrum's LEDs and one counter-accent:

| Skin | Phosphor | Accent | Note |
| --- | --- | --- | --- |
| CLASSIC | `#3df574` green | `#ffb32e` amber | the family's own; the default |
| AMBER | `#ffb648` | `#7fe0ff` | new here |
| ICE | `#62e8ff` | `#ffb32e` | new here |
| RUBY | `#ff6f80` | `#ffc857` | new here |

The app's choice is remembered in its own state folder, not in Settings.
Text on the glass is the phosphor on its skin's glass: computed contrast
is 13.1:1 (CLASSIC), 11.0 (AMBER), 13.3 (ICE) and 7.3 (RUBY); the captions
(`LCD_HINT`) are 5.6, 5.2, 5.4 and 5.1; list titles are over 10:1 in all.

### 62.3 Drawn parts, not components

The display, the buttons, the sliders, the toggles and the list rows are
painted in draw callbacks (`apps/mp3/mp3_draw.c`) rather than built from
`POS_STYLE_*` roles: bevelled caps, LED pills, a seven-segment clock and a
milled slider thumb are not in the component set and are not proposed for
it. They are RetroAmp's alone. What they keep of the system:

- **C1 targets.** Every control is at least 64 px in both directions,
  inside the safe area, none overlapping (`tests/mp3_app_test.c`). The
  visible cap may be smaller than its target, as in the family.
- **Faces.** Only the system's faces, through `pos_type_font()`: mono for
  the display, sans for titles and button words.
- **States.** Pressed (the cap sinks), disabled (dimmed glyph), on (amber
  LED, amber word and edge): each said by shape or word as well as colour.

### 62.4 Fixed type

The screen is laid out to fit exactly and does not follow the text-size
setting (§46.4's exception, as Fleet): the clock, the display's words and
the rows keep their size. The smallest text is 14 px mono (the value under
VIS and SKIN, the visualiser's name); row titles are 22 px.

### 62.5 Motion

The visualiser, the turning record and the passing title are the app's
content, not decoration. With reduced motion (§12) the record stands still,
the title does not pass, and the fullscreen picture does not change by
itself; the visualiser, being a meter of what plays, still moves. Nothing
moves when nothing plays: the animation timer redraws nothing once the
meters have come to rest.

The fullscreen visualiser uses `pocketos_shell_set_fullscreen()`: its
picture runs under the panel's corners on purpose; its bar - which holds
pause and the way out - keeps to the safe area. Back leaves it first.

### 62.6 Validation

- `mp3_app_test` 86 checks, `make mp3-test` (decoder 59, library 64,
  session 55, controller 82, lint), `style_lint` clean; the shell and
  `pos-mp3` (with FFmpeg) cross-built for the K230.
- Pictures of both orientations, the seven visualisations, fullscreen and
  the four skins: `docs/apps/RETROAMP.md`, Tests.
- On Unit A, 2026-12-02 (build `1c6f545c`, landscape, taps injected over
  serial; accepted by the owner 2026-12-03): the screen draws as on the
  host; MP3, FLAC and AAC play in real time under every visualisation;
  the load of each is in `docs/apps/RETROAMP.md`, "On Unit A". Two defects
  were found there and fixed.
- Not validated: how it sounds and how smooth each picture is, whether
  picture and sound are in step, real-finger targets, portrait on a unit,
  Night and Outdoor (not pictured either), the skins beyond one picture of
  AMBER; contrast figures are computed, not measured. Left to normal use.

### 62.7 Decided by the owner (2026-12-02: all four accepted)

1. An app with its own look, outside the theme (62.1).
2. The three new skins, or CLASSIC only (62.2).
3. The visible name `RetroAmp` on the launcher (the id stays `mp3`).
4. Resume: the folder of the track last played comes back before the
   folder last shown (`docs/apps/RETROAMP.md`, Remembered).

## 63. Amendment AT — Fleet 2.0 [ACCEPTED]

**Accepted by the product owner, 2026-12-03,** with PR 210: all five
decisions of §63.7, as built. The first acceptance was given on host
evidence, with the motion timings of §63.4 provisional. The same day the
build was installed on Unit A (`e5c192dc`), the owner played a round of
Fleet 2.0 on it and accepted the result; with that the timings stand as
built and this amendment is final. What that round covered beyond the
owner's word that it was played and accepted is not recorded, and §63.6
keeps what was checked apart from what was not.

It adds to §28 (Fleet in landscape) and §46.4 (Fleet's held type), both of
which stand: the two shapes, the cell rule, the board's geometry,
aim-then-confirm, the four nudges and the no-scroll rule of §28.6 are
exactly as accepted, and are still held by `tests/fleet_app_test.c` and
`tests/fleet_lint.sh`. Nothing is renumbered. The app is described in
`docs/apps/POCKETFLEET.md`, "Fleet 2.0".

**Why.** Fleet is the one game with working multiplayer and looked like the
settings page it was built from: panels of text round a grid of squares, a
form to fill in before a first shot, and no sound. This amendment says what
making it a game costs the system.

### 63.1 A start screen, and one action to a battle

- Fleet opens on a **start screen**: a picture, then RESUME BATTLE (only
  with an unfinished single-player match), QUICK PLAY, MULTIPLAYER, CUSTOM
  GAME and SETTINGS (two keys: sound; who sets out a multiplayer fleet). The
  whole screen is on the display in both shapes; nothing on it scrolls.
- **QUICK PLAY is one press to a playable board** on fixed terms (Classic,
  Officer, the fleet set out at random). It reads no earlier setting.
- **CUSTOM GAME** is the Command screen of §28.3, unchanged in what it
  offers: the level, the roster, manual deployment, both transports.
- **Never replaced by one press.** A key that would replace an unfinished
  match arms first - it turns to FIRE's colour, names what would be lost -
  and acts on the second press; any other key disarms. RESUME stands above
  it. This is the two-press rule the power actions and FORFEIT already use.
- **Back is one level**: from a board, the lobby, Custom Game or
  a result to the start screen; from the start screen, home. Fleet declares
  `back` and `back_slab_in_app`.

### 63.2 An authored look: Fleet's inks

Fleet no longer takes its colours from the Doors theme. Its boards, plates
and keys are drawn from **24 game inks** (`enum pos_fleet_ink`,
`pos_fleet_ink()`; §61.1), the same in every theme, Neon included:

| | |
| --- | --- |
| ground | `ABYSS` - true black: on this panel, pixels switched off (§1) |
| water | `DEEP`, `SEA`, `SEA_LIT`, `SEA_LINE` |
| yours | `SONAR`, `SONAR_DIM` - the sweep, the reticle, ready, chosen |
| theirs | `FIRE`, `FLAME`, `EMBER`, `EMBER_DIM` - a hit, incoming fire, a ship lost |
| steel | `STEEL`, `STEEL_HI`, `STEEL_LO`, `DECK`, `SMOKE`, `FOAM` |
| the one way on | `BRASS`, `BRASS_LO` - titles, and the primary key |
| plates and type | `PANEL`, `PANEL_HI`, `PANEL_LINE`, `TEXT`, `TEXT_DIM` |

- Outdoor lifts what is lit and leaves the grounds; Night dims everything
  to 55 % and warms what is lit. The grounds are not warmed: a near-black
  warmed is a grey.
- Sixteen roles, `POS_STYLE_FLEET_*`, carry the inks onto LVGL objects.
  Each is **colour only** and is added over the system role that gives the
  object its type and geometry (a Fleet key is still §9's 64 px button), so
  §46.4's held type and every measured size are untouched.
- §2 holds: no state is a colour alone. A miss is a ring and a point, a hit
  a four-pointed burst, a ship sunk a cross (and her wreck), the aimed
  square brackets and hairlines, whose turn it is a caption in words and a
  lit frame.
- The contrast floor for every pair drawn is held by
  `tests/fleet_theme_test.c` in the three modes.
- The shell's header over Fleet stays the theme's. Under a light or a
  coloured theme the app's body is black below it, as RetroAmp's is (§62.1).

### 63.3 Drawn, not stored

The hulls, the marks, the effects and the scope are drawn at run time from
rectangles, triangles and lines (`apps/fleet/ui/fleet_art.c`): no image
asset was added and the image does not grow by art. A hull is described
once along its length and across its beam and drawn into whatever box its
squares make, so it is correct at 48 x 48, 51 x 40 and 20 x 20.

### 63.4 Motion

As §12: never blocking, and absent under reduced motion. One timer a board
on show (66 ms), none on a board that is not. A shot is a 240 ms flight and
a 620 ms impact; the opponent's reply is paced 900 ms after it; the last
shot of a match is seen to land (1250 ms) before Result. Under reduced
motion every one of these is an instant change of state. These are the
values as built, accepted by the owner after a round played on Unit A
(63.7, 5). They were judged by eye in play; no frame rate or load was
measured.

### 63.5 Sound

- Ten cues, through the foreground effects service of ADR-014: ten entries
  (ids 17-26) appended to its bank. Fleet opens no device and adds no
  service; volume, mute, the peak ceiling and route recovery are the
  platform's.
- **Fleet does not hold the audio.** The service is started for a cue and
  released 2.5 s after the last, so the audio lock is free between turns.
  Busy, muted, covered or absent, a cue is dropped at once and nothing
  waits.
- A switch of its own (SETTINGS, on by default). No music. No microphone.
- Cues follow the match, not the network: once an invitation, once a ply,
  once a turn.

### 63.6 Validation

**On the host** (counts in PR 210):

- `fleet_app_test` at Small, Medium and Large; `fleet_theme_test`; the
  native engine, protocol, match, session, simulator and view tests;
  `fleet_lint`; `style_lint`; `fleet_shell_test.sh`; `make
  fleet-sound-test` against the real effects service on ALSA null; the
  riscv64 cross-build of the shell and `pos-audio-effects`.
- Pictures of every screen in both orientations: `docs/design/shots/fleet2`.
- Against an unchanged master peer, over two real `peerd` processes in
  network namespaces (`tests/fleet_compat_e2e.py`, 2026-12-03, master
  `f2343cd9`): the Fleet 2.0 app, pressing its own keys, invited master's
  headless player, deployed and committed automatically, played a whole
  match, pressed REMATCH and played a second; then was invited by master,
  accepted and played a third. 29 checks, no failure: every match ended on
  both sides with one win and one loss, both fleets verified, no violation,
  no resync, the same number of plies (145, 109, 150). No defect was found
  and nothing was changed for it.

**On Unit A, 2026-12-03** (build `e5c192dc`: the shell and the matching
`pos-audio-effects`; nothing else on the unit changed):

- A startup check over the serial console: the shell reported its build,
  the services were running, Fleet opened to its start screen and the
  unit's own screen capture showed it drawn, a single-player save already
  on the unit was byte-identical afterwards and was offered as RESUME, no
  error was logged. That first start found one defect - with a save
  waiting, QUICK PLAY under RESUME kept the brass key's gradient and the
  SETTINGS caption was cut in landscape - which was fixed (`e5c192dc`) and
  reinstalled.
- **The owner played one round of Fleet 2.0 on the unit and accepted the
  result.** This is the practical acceptance of the look, the start, the
  motion and the sound as the owner met them in that round. It is the
  owner's judgement; no item-by-item record of it exists.

**Not performed** - none of these is to be read as passed:

- two units playing each other, over LoRa or the local network: the
  invitation, automatic deployment on both sides, a match, REMATCH, a link
  lost and found, and a Fleet 2.0 unit against one still on an earlier
  Fleet (the host check above is the local network's path with a headless
  master player; LoRa, with meshcored and the airtime governor's real
  waits, was in none of it);
- measurements: frame rate and CPU load of the boards' timers, and how long
  the effects service takes to start (a cue is dropped past 0.7 s);
- sound beside another audio owner (RetroAmp, Recorder, Wave, Video) on the
  unit - verified only against a second effects client on the host;
- portrait, Night, Outdoor and reduced motion on a unit, unless the owner's
  round happened to include them;
- the kit's rollback script, which has not been run.

### 63.7 Decided by the owner (2026-12-03: all five accepted)

1. **Accepted.** Fleet has a look of its own, outside the theme (63.2) - as
   the card table, the Terminal's palettes and RetroAmp have.
2. **Accepted.** The app opens on the start screen, with QUICK PLAY, and
   Command is CUSTOM GAME (63.1).
3. **Accepted.** Automatic deployment is the multiplayer default, with the
   choice on the lobby (63.1; `docs/apps/FLEET_MULTIPLAYER.md`, "Fleet
   2.0").
4. **Accepted.** All ten sound effects, on by default and under the
   system's volume and mute, through the effects service and released
   between turns (63.5) - ten more entries in the bank that Relay Nine and
   RotorTerror share.
5. **Accepted.** The animations and the timings of 63.4, as built -
   provisionally on host evidence, and finally after the owner's round on
   Unit A the same day.

## 64. Amendment AU — Radar 2.0 [ACCEPTED]

**Proposed 2026-12-03** with the Radar 2.0 pull request and **accepted
2026-12-03** by the product owner: all four decisions of 64.6. Two points
were first accepted provisionally (the real-time clock of 64.3 and the timing
of the visual effects) and became **final the same day**, when the owner had
played Radar 2.0 on Unit A and accepted it. It adds to §29
(Radar in landscape), which stands: the two shapes, the scope's size rule and
its cap, one stored geometry for the picture and the tap, and the tick that
lays nothing out are exactly as accepted, and are still held by
`tests/radar_app_test.c`, `tests/radar_scope_test.c` and
`tests/radar_lint.sh`. Nothing is renumbered. The app is described in
`docs/apps/POCKETRADAR.md`, "Radar 2.0". What was validated, on the host and
on the unit, and what was not, is 64.5.

**Why.** Radar played well and looked like a diagram of itself: grey rings,
three numbers in a card, a button. It was also silent, and its speed followed
the frame rate. This amendment says what making it an arcade game costs the
system.

### 64.1 One action, and a key that cannot be misread

- In standby the scope carries the name, the prompt and the score to beat. A
  tap on the scope, or START SCAN, starts a run; PLAY AGAIN is one press.
- ENGAGE has four looks - start, unarmed, armed on a target, armed on a decoy
  (`ENGAGE DECOY?`) - and is taller than §9's button: 148 px down the page,
  and across it everything the two plates leave. The engine's safeguards are
  untouched: nothing merely selected can be engaged, and a second tap on the
  selected contact changes nothing.
- A contact's class is hidden until its lock completes, as before. Nothing
  drawn before that depends on it.

### 64.2 An authored look: Radar's inks

Radar no longer takes its colours from the Doors theme. Its scope, plates and
keys are drawn from **18 game inks** (`enum pos_radar_ink`,
`pos_radar_ink()`; §61.1), the same in every theme:

| | |
| --- | --- |
| ground | `BLACK` - true black; `GLASS`, `PANEL`, `KEY` just off it |
| the tube | `PHOS`, `PHOS_DIM`, `PHOS_HOT`; `GRID`, `GRID_HI`, `PANEL_LINE` |
| armed, worth, a record | `AMBER`, `AMBER_DIM` |
| a decoy, a foul | `MAGENTA`, `MAGENTA_DIM` |
| lost, critical | `RED`, `RED_DIM` |
| type | `TEXT`, `TEXT_DIM` |

- Outdoor lifts what is lit; Night dims everything and warms what is lit,
  the rule Fleet's inks use (§63.2).
- Eighteen roles, `POS_STYLE_RADAR_*`, carry the inks onto LVGL objects, each
  colour only and added over the system role that gives the object its type
  and geometry.
- It is deliberately not Fleet's palette: a different hue family, no brass,
  no gradient, and one large lit surface at most (ENGAGE, armed).
- §2 holds: every state keeps the shape it had, and gains none that is a
  colour alone. The contrast floor for every pair drawn is held by
  `tests/radar_theme_test.c` in the three modes.

### 64.3 Motion, cost and time

As §12: never blocking, and absent under reduced motion except for contact
movement, which is the game. The scope is still the only thing a tick
repaints.

- **The clock keeps real time.** A late turn of the 50 ms timer steps the
  ticks owed, three at most. A run is still its seed and its actions at
  their ticks; only when a tick happens can differ, never what one does.
- **Decoration gives way to time.** Late turns take decoration off the scope
  in two steps and a clean window puts it back. No marker, lock, effect or
  word is ever among what is taken.
- Effects are drawn from timestamps (220 to 1500 ms); nothing is an
  animation object and nothing is stored about a contact for its trail.

### 64.4 Sound

- Ten cues appended to the ADR-014 bank (ids 27-36); every earlier id is
  where it was. No device opened by the app, no service added.
- `core/audio_effects/fx_client.c`: Fleet's client with the game taken out,
  so a third game needs no copy. Fleet keeps its own file, unchanged.
- Radar does not hold the audio: started for a cue, released 2.5 s after the
  last, and a cue dropped at once when it cannot sound.
- Selective: the events that are decisions or consequences sound; arrivals do
  not; each cue keeps a least gap from its own kind.
- A switch of its own, on by default, kept in `radar/prefs.v1`.

### 64.5 Validation

**On the host:** `radar_app_test` (the v0.1 sections unchanged in what they
check, and a new section 9), `radar_scope_test`, the five native engine and
store tests with their sources unchanged, `radar_theme_test`, `radar_lint`,
`style_lint`, `radar_shell_test.sh`, `make fx-client-test` against the real
effects service on ALSA null, the Fleet, RotorTerror and Relay Nine audio
tests against the enlarged bank, and one riscv64 cross-build. Counts are in
the pull request. Pictures: `docs/design/shots/radar2`.

**On Unit A** (2026-12-03, test build `889665cb`: the shell and the matching
`pos-audio-effects`, with a rollback kept on the unit):

- A startup check over the serial console: the shell reported its build, the
  services were running, Radar opened in standby and the unit's own screen
  capture matched the host picture, the effects service started and stopped
  cleanly when muted, Fleet still opened, no error was logged. No run was
  started and no cue was played by that check.
- **The owner played Radar 2.0 on the unit and accepted the practical
  gameplay experience.** This is the acceptance of the look, the start, the
  play, the motion and the sound as the owner met them, and it is what makes
  the clock (64.3) and the effect timings final. It is the owner's
  judgement; no item-by-item record of it exists.

**Not performed** - none of these is to be read as passed:

- measurements: frame rate, CPU load, how often a turn of the clock comes
  late and whether the scope ever sheds decoration on the unit, and how long
  the effects service takes to start with a bank now 37 entries long;
- sound beside another audio owner (RetroAmp, Recorder, Wave, Video) on the
  unit;
- portrait, Night, Outdoor, reduced motion, Medium and Large text on a unit,
  unless the owner's play happened to include them (Night and Outdoor are
  otherwise computed contrast only; the text sizes were not run on the host
  either);
- leaving Radar mid-run, sleep and wake during a run, and a record read back
  after a restart, as separate checks;
- Unit B, which was not given this build;
- the kit's rollback script, which has not been run;
- the full `make test`.

### 64.6 Decided by the owner (2026-12-03: all four accepted)

1. Radar with a look of its own, outside the theme (64.2). **Accepted.**
2. The scope as the start key, and the four looks of ENGAGE at its new size
   (64.1). **Accepted.**
3. The clock keeping real time, with decoration giving way when frames are
   late (64.3) - a change in how the game behaves on a slow frame.
   **Accepted**: provisionally at first, final after the owner's play on
   Unit A.
4. Sound on by default through the shared effects service, with ten Radar
   entries in the bank, and the shared client in `core/` (64.4).
   **Accepted.**

The timing of the visual effects (64.3: 220 to 1500 ms) was accepted
provisionally with decision 3, since it can only be judged on the panel, and
is **final** with it. The graphical design, the gameplay, the scoring, the
cues and the record format stand as they are in this amendment.

## 65. Amendment AV — Calendar 2.0 [ACCEPTED]


**Accepted 2026-12-04, and final the same day.** The product owner accepted every decision in this section, first with visual quality, motion timing provisional pending Unit A. The combined build 62eb9531 (this section's pull request with its two companions, on master d85e058f) was installed on Unit A, and the owner then accepted the practical evaluation of Calendar, Calculator and Clock, which makes the provisional points final. What that evaluation did and did not cover is 65.9.

Kept in `docs/design/DS-65-CALENDAR-2.md` while it and §66 and §67 were open as three pull requests that had to merge in any order, and folded in here, unchanged, once all three had merged (2026-12-04).

**Proposed 2026-12-04** with the Calendar 2.0 pull request. It amends §27
(Amendment K, Calendar in landscape): §27's rules stand - the shape chosen
from the body's size and never from the orientation, one set of objects built
once and shaped again when the body changes size, the corner clearance read
from the platform, nothing stored - and its measures are superseded by 65.2.
Nothing is renumbered. The app is described in `docs/apps/POCKETCALENDAR.md`.
What was validated, and what was not, is 65.6.

**Why.** Calendar was correct and looked administrative: forty-two grey
boxes, a line of text in a card, a button. Most of a 568 x 1232 AMOLED panel
was unused, and the things a month view is asked for most - which week is
this, how far off is that day, take me to March - were not there. This
amendment makes it a page, and says what that costs the system. Unlike Fleet
(§63) and Radar (§64) it has no palette of its own: it is a system utility
and wears the active theme.

### 65.1 The month as a page

- **No boxes.** Day numerals sit on the theme's ground; a cell is a touch
  target, not a slab. The pressed state is the system's (`SLAB_PRESSED`).
- **Today is a filled disc, the selected day a ring**, both circles in
  `accent_primary` centred in the cell, the ring outside the disc so one day
  can carry both. Today's numeral is `text_on_accent`. Shape, not only
  colour (§2): a disc and a ring differ in every theme and mode.
- **Every cell is a date.** Days of the neighbouring months fill the cells a
  month does not, in `text_muted`; a tap on one selects it and brings its
  month. Muted text carries no information that is not also in the numbers
  themselves (a 30 before a 1, a 1 after a 31).
- **The weekend is a band**, one `surface` rectangle behind Saturday and
  Sunday from the headings to the last week - not a colour on the numerals.
- **ISO 8601 week numbers** in a 32 px gutter down the left, in the META
  role at the current text size; the current week's in the accent.
- **The title** is the month in HERO_40 and the year in HERO_40 in the
  accent. It is a key (65.3).
- **The selected day, large**: its number in the 96 px display numerals
  (the environment's clock digits, in the theme's ink) beside its weekday
  (TITLE), month and year, "Week n - Day n" (CAPTION), a 4 px meter of the
  year, and its distance from today in the accent. Display numerals do not
  follow the text size (§46.4); everything else does.
- **Today** has three looks: disabled without a date (§9); at rest - the
  secondary key - while the screen is on today with today selected; and the
  one primary key on the screen when it is the way back.

Drawing: the disc, ring, band and week numbers are drawn by the month object
in its own draw callback, in theme tokens by name (`pos_theme_color`,
`pos_theme_watch`), from the record the numerals were painted from. Colours
put on single labels by name (`pos_obj_paint`, §61.2) are put again on
`pos_event_theme_changed`. No colour or font is named in the app
(`tests/style_lint.sh`). No new style role, token, font or shared code.

### 65.2 Measures

These supersede §27.2's.

| | Tall | Wide |
| --- | --- | --- |
| chosen when | otherwise | wider than tall, >= 1008 px across, >= 384 px tall |
| title row | 64 px; round keys 64 px | the same, in a 480 px side column |
| headings | 36 px | 24 px |
| weeks | 92 px, 4 px apart | sharing the height, >= 56 px, 4 px apart |
| cells | share the width behind the 32 px gutter: 66-67 px on the reference panel, never under 64 | about 90 px |
| panel | takes what is left; Today (64 px) at the foot | between the title and Today in the side column |
| too small | under 1000 px tall: the column at its own height, the frame scrolls | under either floor: tall |

A cell narrower than §27's 72 px is the cost of the week gutter. The floor is
§7's 64 px minimum target; the cell is 92 px tall instead of 72, so its area
is larger than before. Whether that holds under a thumb is a unit question
(65.6).

### 65.3 The month and year picker

A tap on the title covers the app's frame (never the shell's chrome) with a
year stepped by two round keys - 1900 to 2199, which is also where browsing
by any other means stops - twelve month keys and Close. A month goes there
and closes; the selection is untouched. Keys are slabs; the month on screen
is the primary fill. Three columns tall, four wide. Built once, hidden; not a
shell overlay and not a modal sheet of the system's.

### 65.4 Motion

One animation: on a month change the month object slides 28 px in from the
side the new month lies on and fades from 30 % to full, 160 ms, ease-out. The
content is already the new month's. Reduced motion (§12): none, the change is
immediate. This lifts §27's "no motion" for this one case; Calendar still has
no timer of its own.

### 65.5 The swipe

A horizontal swipe on the month is previous or next - LVGL's gesture, the
arrows' own step. It selects nothing. It is an addition to the arrows, never
the only way: every month is reachable by tap.

### 65.6 Validation

Host and simulator only.

- `cal_date_test` 197, `cal_view_test` 150, `calendar_lint.sh`, `cal_app_test`
  1,441, `calendar_shell_test.sh`, `style_lint.sh`: pass.
- Layout audit (§46.6) at Small, Medium and Large, both orientations: clean.
- Simulator captures in Normal, Night and Outdoor, in Ice, Brass and Slate,
  at Small and Large: `docs/design/shots/calendar2/`.
- Not run: the full `make test`; a riscv64 build; anything on a unit.

Open on hardware: the smaller-but-taller cells under a thumb; the swipe
threshold on the real touch controller; the page turn's frame rate and cost;
legibility of the muted days, the band and the mono-14 week numbers on the
AMOLED panel in all three modes.

### 65.7 Decided by the owner (2026-12-04: all accepted)

1. **Week numbers cost 6 px of cell width** (72 -> 66-67 px in portrait, in
   exchange for 92 px of height). Accept, or drop the gutter in portrait.
2. **A tap on a neighbouring month's day goes to it.** Before, those cells
   were blank and took no taps.
3. **One animation in an app that had none**, with reduced motion honoured.
4. **Amendments in files of their own** for this batch of three (above), to
   be folded into the main document after merge.

### 65.9 Unit A (2026-12-04)

Installed on Unit A as part of the combined build 62eb9531 (doors-shell
9fd2cd11..., pos-audio-effects a461d264..., Doors 0.5.0 SDK sysroot), replacing
889665cb, with a rollback in /root/rollback-utilities2 (not run). Unit B was not
changed.

- **Done by this project, recorded:** installation with checksums verified;
  a startup smoke test in which Calendar, Calculator and Clock - and Radar,
  Fleet, RetroAmp, WAVE, Terminal, RIFT and PacketShark - opened with no new
  shell errors and no helper left running; the effects service starting;
  captures of the three apps on the panel matching the simulator.
- **Done by the owner:** a practical evaluation of Calendar, Calculator and
  Clock on the unit, accepted. Its individual checks were not recorded item by
  item, so none of the hardware checks listed in the app document is claimed
  here as passed on its own.
- **Not done:** the full `make test`; frame rate, CPU and redraw-cost
  measurements; Unit B.

## 66. Amendment AW — Calculator 2.0 [ACCEPTED]


**Accepted 2026-12-04, and final the same day.** The product owner accepted every decision in this section, first with visual quality, motion timing provisional pending Unit A. The combined build 62eb9531 (this section's pull request with its two companions, on master d85e058f) was installed on Unit A, and the owner then accepted the practical evaluation of Calendar, Calculator and Clock, which makes the provisional points final. What that evaluation did and did not cover is 66.9.

Kept in `docs/design/DS-66-CALCULATOR-2.md` while it and §65 and §67 were open as three pull requests that had to merge in any order, and folded in here, unchanged, once all three had merged (2026-12-04).

**Proposed 2026-12-04** with the Calculator 2.0 pull request. It amends §22
(Amendment F, Calculator in landscape), which stands: the shape chosen from
the body's size, the two shapes and the short one, the keypad's rectangles,
the corner clearance from the platform, the objects built once. Nothing is
renumbered. The app is described in `docs/apps/POCKETCALCULATOR.md`. What was
validated, and what was not, is 66.7.

**Why.** The calculator was correct and plain: a bordered panel that was
mostly empty, a number at 48 px on a 1232 px screen, and nothing to do with a
result but read it. And two things people reach for on a pocket calculator -
percent, and the last few results - had been left out on purpose. This
amendment brings those two in, says exactly what percent means, and draws the
number the way an instrument would. It has no palette of its own: it wears
the active theme.

### 66.1 Scope: two additions, and where the line now is

The v0.0.10 scope excluded percent and any history. **Both exclusions are
lifted, and nothing else is.** Still out: memory keys, parentheses,
functions, anything scientific, graphing, unit and currency conversion,
settings, and any storage - `tests/calculator_lint.sh` holds each. No new
expression parser: percent is a property of an operand, resolved when the
operand is committed, and evaluation is the pass it always was.

**No copy.** Doors has no platform clipboard, so there is nothing to copy a
result to, and an app-private one would be a second, hidden store. Reuse is
the tape (66.3).

### 66.2 Percent

Normative; the doc's "Percent" section has the examples and
`tests/calc_engine_test.c` the cases.

1. `%` applies to the number being typed. Alone, or when the pending
   operator is × or ÷, the operand is the number over a hundred.
2. When the pending operator is + or −, the operand is that many hundredths
   of the value of the expression to the left of that operator, evaluated
   with `=`'s precedence.
3. The typed number keeps its `%` in the expression. It is complete: no
   further digit, point or `%`. Backspace removes the `%`.
4. On a result, and on a number recalled from the tape, there is no typed
   number to mark: `%` is applied at once (rules 1 and 2) and the number
   shown is the converted one.
5. `%` with no number typed does nothing. In the error state it clears the
   error and is not applied.
6. The hundred is removed as decimal places of the typed digits, so a typed
   percent is exact wherever a typed number is.

### 66.3 The tape

- Up to twenty results of this opening of the app, in memory only. Never
  written; gone when the app closes. Errors are not kept.
- Rows are keys of the touch minimum (64 px) across the display: the
  expression in the META role over the result in VALUE. A tap recalls the
  result at full precision as the number being entered.
- The calculation still shown on the two live lines is not repeated on the
  tape.
- Clear history is the tape's first row. No confirmation: nothing but this
  session's tape is lost, and nothing is stored.
- In the short shape (§22) the tape has no room and is not shown.

### 66.4 The number

- Drawn in the display numerals (the environment's clock digits) at 96 px
  when it fits, else 64 px, else the label's own HERO_48 - which also draws
  exponents and the words of an error. One line of 112 px in every case.
- The whole part is grouped in threes by a gap (14 px at 96, 9 px at 64). No
  separator character is drawn, so no locale is implied; the fraction is
  never grouped. Grouping is presentation only.
- The point is a drawn dot on the baseline; a `%` is HERO type in the accent.
- An error is words in `status_error` with a one-line hint. Colour is not
  alone: the words say it.
- Display numerals do not follow the text size (§46.4).

### 66.5 Keys and motion

- Twenty keys; `%` joins C and ⌫ in the top row, ± moves to the bottom left,
  and `0` is one column wide. `=` stays bottom right.
- Four kinds, each a different shape of key and not only a colour: digit
  (slab), operator (raised slab, accent sign), editing (outline), equals
  (primary). Keycap radius 18 px - a calculator's keys, where §7's 6 px is
  for controls in a form.
- Pressed is immediate. One animation: a result's two lines come up from
  40 % in 140 ms; none with reduced motion (§12).

### 66.6 Shared code

None changed. No new style role, token or font. Colours read by name in the
draw callback (`pos_theme_color`, `pos_theme_watch`) and put on single
objects (`pos_obj_paint`, §61.2), repainted on `pos_event_theme_changed`.

### 66.7 Validation

Host and simulator only.

- `calc_engine_test` 444 (every pre-existing case unchanged and passing),
  `calc_view_test` 237, `calc_history_test` 39, `calculator_lint.sh` 76,
  `calc_app_test` 522, `style_lint.sh`: pass.
- `calculator_shell_test.sh`: passes but for three launcher-count checks
  that fail identically on master.
- Layout audit (§46.6) at Small, Medium and Large, both orientations: clean.
- Simulator captures in Normal, Night and Outdoor, three themes, Large text:
  `docs/design/shots/calculator2/`.
- Not run: the full `make test`; anything on a unit.

Open on hardware: see the doc's Hardware section - the numerals and the
drawn point on the panel, the tape row under a thumb, the narrower `0`, the
key styles in Night and Outdoor, `%` on the physical keyboard.

### 66.8 Decided by the owner (2026-12-04: all accepted)

1. **Percent's meaning after + and −** is "of everything to its left"
   (66.2 rule 2) - the pocket-calculator convention, made exact about
   precedence. The alternative (always the number over a hundred) makes
   `200 + 15 %` come to 200.15.
2. **The history ends when the app is closed.** It could instead last until
   the shell restarts; that would keep results on screen for whoever opens
   the app next, and was not chosen.
3. **`0` is one column wide**, so that ± keeps a key of its own.
4. **No copy**, because there is no clipboard (66.1).
5. **Thousands grouped by a gap** in the main number only.

### 66.9 Unit A (2026-12-04)

Installed on Unit A as part of the combined build 62eb9531 (doors-shell
9fd2cd11..., pos-audio-effects a461d264..., Doors 0.5.0 SDK sysroot), replacing
889665cb, with a rollback in /root/rollback-utilities2 (not run). Unit B was not
changed.

- **Done by this project, recorded:** installation with checksums verified;
  a startup smoke test in which Calendar, Calculator and Clock - and Radar,
  Fleet, RetroAmp, WAVE, Terminal, RIFT and PacketShark - opened with no new
  shell errors and no helper left running; the effects service starting;
  captures of the three apps on the panel matching the simulator.
- **Done by the owner:** a practical evaluation of Calendar, Calculator and
  Clock on the unit, accepted. Its individual checks were not recorded item by
  item, so none of the hardware checks listed in the app document is claimed
  here as passed on its own.
- **Not done:** the full `make test`; frame rate, CPU and redraw-cost
  measurements; Unit B.

## 67. Amendment AX — Clock 2.0 [ACCEPTED]


**Accepted 2026-12-04, and final the same day.** The product owner accepted every decision in this section, first with visual quality, motion timing and audible alarm behaviour provisional pending Unit A. The combined build 62eb9531 (this section's pull request with its two companions, on master d85e058f) was installed on Unit A, and the owner then accepted the practical evaluation of Calendar, Calculator and Clock, which makes the provisional points final. What that evaluation did and did not cover is 67.9.

Kept in `docs/design/DS-67-CLOCK-2.md` while it and §65 and §66 were open as three pull requests that had to merge in any order, and folded in here, unchanged, once all three had merged (2026-12-04).

**Proposed 2026-12-04** with the Clock 2.0 pull request. It amends §26
(Clock in landscape) and §18 (the alert): their rules stand - the shape from
the body, one set of objects, the shell's one alert and its focus group. The
app is described in `docs/apps/POCKETCLOCK.md`, "Clock 2.0". Validation is
67.7.

**Why.** Clock's four tabs were cards with a number in each, and its alert
could not make a sound on a device whose audio service plays the games'
cues. This makes the time an instrument and the alert audible, without
moving any rule about when an alarm rings.

### 67.1 Faces

Six faces (Minimal, Precision, Chrono, Retro, Instrument, Bedside), each its
own composition, drawn procedurally by one object in theme tokens by name.
Chosen by a tap (next) or a swipe; kept. Every face shows the same dashes
and no hand while the time is not set. Display numerals do not follow the
text size (§46.4). No change to sleep, screen-off or always-on behaviour.

### 67.2 Alarms

Rows of 88 px: the time in HERO_40, repeat and label in CAPTION, a switch
(shape) beside On/Off (word), a 64 px pencil. Editing reuses the form, with
Delete behind §17.5's confirmation. A "Next" line from the engine's rules,
absent while the time is unset. A sound key cycles four sounds and plays the
choice once.

### 67.3 The alert

Unchanged in ownership (§18). New look: a pulse of rings (a still picture
under reduced motion, §12), what rang in the 96 px numerals, a one-line sound
status, Stop (primary, twice Snooze's width) and Snooze at 96 px; in a short
body the rings are hidden and the keys are 72 px.

### 67.4 Sound

- Through `pos-audio-effects` and `fx_client` only (ADR-014). Six notes
  appended to the bank (37-42); 0-36 unchanged; `AUDIO_EFFECT_KINDS` 43. A
  unit needs the matching `pos-audio-effects` with the shell.
- `fx_client` gains `retry_busy_ms` (0 = the 8 s default) and
  `fx_client_available()`; existing clients are unchanged.
- A managed lifecycle owned by the shell: begin on show, end on Stop, Snooze
  or switch-off; repeats until acknowledged on one session; nothing while
  muted; no preemption; reports "Sounding" only after READY.
- Audible alarms are **ASSUMED** on a unit until heard (67.7).

### 67.5 Stopwatch and timer

A chronograph dial with lap marks over the digits; laps with split and total,
quickest and slowest emphasised beside their numbers. A countdown ring,
presets of 1-30 minutes, Resume after Pause. Both from the engine's
monotonic times; nothing is derived from animation.

### 67.6 Storage and shared code

`prefs.conf` beside `clock.conf` for the face and the sound; `clock.conf`,
the handoff and their tests unchanged. `clock_alarm_update()` added to the
engine. Shared changes: the effects bank (appended), `fx_client` (two
additive fields), `clock_alert` (preview and status hooks). No style role,
token or font.

### 67.7 Validation

Host and simulator: `clock_engine_test` 210, `clock_time_test` 39,
`clock_store_test` 76, `clock_runtime_test` 103, `clock_handoff_test` 212,
`clock_restart_test` 98 (all unchanged); `clock_face_test` 87;
`clock_chime_test` 57; `clock_alert_sound_test` 73 against the real service
on ALSA null; `clock_app_test` 778; `shell_alarm_test` 61;
`clock_shell_test.sh`, `alert_shell_test.sh`, `clock_lint.sh` 58,
`style_lint.sh`; the existing `fx-client`, `fleet-sound`, `rotorterror` and
`relay-nine` audio tests with the larger bank; the layout audit at three
text sizes in both orientations. Not run: the full `make test`; anything on a
unit; any speaker.

### 67.8 Decided by the owner (2026-12-04: all accepted)

1. Audible alerts on by default, following the system volume and mute.
2. The six faces, and Minimal as the default.
3. Deleting moved from the row into the edit form (still confirmed).
4. Busy audio is not preempted: an alarm is silent while another app plays.
5. The sounds are new notes in the shared bank (a kit needs both binaries).

### 67.9 Unit A (2026-12-04)

Installed on Unit A as part of the combined build 62eb9531 (doors-shell
9fd2cd11..., pos-audio-effects a461d264..., Doors 0.5.0 SDK sysroot), replacing
889665cb, with a rollback in /root/rollback-utilities2 (not run). Unit B was not
changed.

- **Done by this project, recorded:** installation with checksums verified;
  a startup smoke test in which Calendar, Calculator and Clock - and Radar,
  Fleet, RetroAmp, WAVE, Terminal, RIFT and PacketShark - opened with no new
  shell errors and no helper left running; the effects service starting;
  captures of the three apps on the panel matching the simulator.
- **Done by the owner:** a practical evaluation of Calendar, Calculator and
  Clock on the unit, accepted. Its individual checks were not recorded item by
  item, so none of the hardware checks listed in the app document is claimed
  here as passed on its own.

**Audible alarms are a separate matter, and are not verified.** The sound
design and its lifecycle are accepted as decisions (67.4), but there is no
record that an alarm or a countdown was rung on Unit A, or that any of its
notes was heard from the speaker. Until that is done and recorded, that a
Clock alert is audible on the hardware stays ASSUMED (docs/apps/POCKETCLOCK.md,
The alert hardware), and the alert says only what it can observe
("Sounding" once the service has answered, or why there is no sound).
- **Not done:** the full `make test`; frame rate, CPU and redraw-cost
  measurements; Unit B.

## 68. Amendment AY — Adaptive navigation [ACCEPTED]

**Accepted 2026-12-08.** The product owner tested the combined hardware
acceptance image e67f20ca (this section's pull request together with
Launcher 2.0, §69, on master 39d37076) on Unit A, reported that everything
looks good, and approved it for merge. What that covered, and what it did
not, is 68.9.

**Proposed 2026-12-07** on branch `claude/doors-adaptive-nav-landscape-3af009`.
How an app is navigated becomes a declaration with three answers instead of
one, chosen per app and per orientation. It adds two modes to the two that
existed, moves nothing in portrait, and changes no token, colour, type or
component. It amends §7 (the header is one of three ways to the same back
corner), §21.3 (landscape), §30.2 (where the hint is shown) and §37.2 (the
app-drawn top row is kept for the apps that have one, and is no longer the
way a new app does it); §48's back corner is unchanged and becomes the one
way back in every mode. Nothing in §1-§67 is renumbered. It was proposed from
the simulator; the unit acceptance is §68.9.

### 68.1 Why

In landscape the panel is 1232 × 568. A standard app spends 72 px of that
height on the header row, 24 px on the padding under it and 20 px on the
padding at the foot: 116 px of 568, a fifth of the height, before it draws
anything. The header row holds a back slab, the app's name - which the
person opened a moment ago - and a hint that most apps leave empty. Width is
what landscape has to spare; height is what every board, scope, face and
page in it is short of.

The parts of an answer existed already, each built once and by hand: RIFT,
PacketShark and Video draw their own top row in landscape with their own
back slab (§37.2); the card tables and Rotor Terror ask for the whole body
(`pocketos_shell_set_fullscreen`) and draw their own way out. Five apps, five
back controls, and no way for the sixth app to have what they have without
writing a sixth.

### 68.2 The three modes

| Mode | The top row | The body | The way back |
| --- | --- | --- | --- |
| **STANDARD** | the shell's 72 px header: back corner, the app's name or page title, the hint | below the header, padded 20 / 24 top / 20 (§7) | the shell's back corner (§48) |
| **INTEGRATED** | the same 72 px row, holding the back corner and **the app's own toolbar or tabs** in place of the name; the hint keeps the row's right end when an app writes one | below the row, padded 20 / 16 top / 20 | the same corner |
| **IMMERSIVE** | none | the whole display, no padding | the same corner, floating over the body's top-left, drawn as its chevron alone (§68.4) |

- **One way back.** In all three the way back is §48's corner: the same
  box (102 × 72 in portrait, 122 × 72 in landscape on the T-Display K230),
  the same chevron, the same place, the same tap and the same destination -
  one level back inside the app first where the app says so (§47.3), then
  home. It is never a gesture, never hidden, never moved by an app. A
  person who has left one Doors app knows how to leave every one.
- **An app declares, the shell resolves.** `struct pocketos_app.header`:
  `DEFAULT` (STANDARD in both orientations), `INTEGRATED_LANDSCAPE`,
  `IMMERSIVE_LANDSCAPE`, `IMMERSIVE`, and the older `NONE_LANDSCAPE` (§68.7).
  Resolved before the app is created (`chrome_nav_resolve`), like its status
  chrome, so the app is built once in its final body.
- **Portrait is STANDARD** for every declaration but `IMMERSIVE`. The header
  is 6 % of the height there and every portrait layout was accepted with it.
- **The integrated top padding is derived, not chosen:** a 64 px control
  centred in the 72 px row ends 4 px above its foot, and the body's first row
  is one side margin (20) below that control: 20 − 4 = 16.

### 68.3 When each is right

**STANDARD** when the header says something the body does not: the title of
the page a person is on (Settings, System), or a state that must be in view
on every screen of the app (Wave's MIC ON, a recorder running); and for any
app whose content already fits its landscape body with full-size targets and
has nothing to gain. A list that scrolls is not short of height.

**INTEGRATED** when the app has a row of its own at the top of its body - a
tab strip, an address bar, a toolbar. Two full-width rows, one for the way
back and one for the app, become one. The app builds that row in the slot the
shell gives it (`pocketui_nav()->slot`) instead of in its body, and the body
gets the row back. An app with no such row has nothing to integrate and is
not INTEGRATED.

**IMMERSIVE** when the content is the screen: a game board, a scope, a
character, a player, a clock face. It is the default to try first for a new
game, visualiser or media app. Not for an app whose first row of text or
controls starts in the top-left, unless it can start beside or under the
corner without losing what it gained.

An app-drawn fullscreen state (`pocketos_shell_set_fullscreen`) remains for
a *state* of an app - a run in play, FOCUS, a picture - where the app shows
its own pause or close. An app that is always the screen declares IMMERSIVE
and keeps the shell's corner.

### 68.4 The floating corner, and rules for an immersive app

- **The floating corner is its chevron.** In the header the corner is a
  slab: `surface` with a hairline, part of a row of chrome. Over an app that
  is the screen the same slab is a lit grey rectangle on someone else's
  picture, and on this panel a rectangle of pixels switched on for nothing.
  So at rest the floating corner draws **the chevron and nothing else** - the
  same glyph, in the same role and colour, in the same place - and the app's
  own picture runs into the glass's corner under it. **Pressed, it is the
  whole slab**: `surface_raised` and the 2 px `focus` outline over the full
  box, exactly as the header's corner lights (§48.2), which is when a person
  needs to see how large it is. The box, the touch target, the place and
  what a tap does are unchanged. Opacity is all that differs: every colour is
  still the role's, so it follows the theme and the display mode. One
  implementation (`back_slab_create` in `ui/shell/shell.c`); no app draws or
  styles it. It is how the card tables have always drawn their own way out,
  now shared.
- **Nothing read or touched under the corner.** The corner's box is
  `pocketui_nav()->corner_w × corner_h` at the body's top-left. An app's
  labels and touch targets do not intersect it; the layout audit (§46.6)
  reports one that does as an overlap, and `tests/adaptive_nav_shell_test.sh`
  holds every immersive app to an audit with none. Start beside it (8 px,
  `POCKETUI_NAV_CORNER_GAP`) when width can be spared, under it when it
  cannot.
- **A surface may run under it, and says so.** A control that is larger than
  what it draws - a scope's square round its circle, the ground a character
  stands on - may have its empty corner under the overlay. The audit is told,
  not blinded: the shell marks its floating corner as a navigation overlay
  (`POCKETUI_FLAG_NAV_OVERLAY`), the app marks that one control
  (`POCKETUI_FLAG_UNDER_NAV`), and only that pair is not an overlap. Text
  under the overlay is still reported; so is a control the app did not mark,
  a marked control's own children, and anything a marked control does to any
  other control (`tests/text_size_ui_test.c`). An app marks a surface only
  when what the surface draws is clear of the corner, and for a circle that
  is arithmetic, not judgement: `pocketui_nav_circle_shift()` gives how far
  the circle must move to keep 8 px from the box - 0 for Radar's 520 px scope
  and for Pip's 544 px scene on this panel, so neither is displaced.
- **Spend the long axis on the corners.** A frame that is the whole display
  steps in at the *sides* to the corner squares in landscape (50 px on this
  panel) and keeps 12 px at the top and foot, so content runs the full
  height between the corners: 1132 × 544 clear of every corner square. §22.2's
  rule for a box in a column - take the corner off the top or the foot - is
  still the rule for every other box. `pocketui_layout_begin()` hands an
  immersive app's full-display frame the right insets; an app with a layout
  guard writes nothing for it.
- **The app shows its own state.** There is no header and so no hint. What
  the header's hint said is said in the app (Fleet: one caption line in the
  band beside the corner).
- **No reserved band.** An immersive app does not draw a toolbar where the
  header was. If it needs a row there, it is INTEGRATED.
- **Touch targets stay 64 px** (§7, C1). Recovered height goes to content,
  not to shrinking controls.

### 68.5 Shared layout and viewport

The viewport is one function of the mode (`chrome_nav_viewport`,
`ui/shell/chrome.h`), and the header's height, the body's padding and the
viewport account for every row of the display - no mode can leave a strip
that is none of the three (`tests/chrome_test.c`).

| Landscape, 1232 × 568 | Header | Body content box | Height an app lays out in |
| --- | --- | --- | --- |
| STANDARD | 72 | 1192 × 452 at (20, 96) | 452 |
| INTEGRATED | 72, shared with the app's row | 1192 × 460 at (20, 88) | 460, plus the 84 px row and gap it no longer spends: 544 |
| IMMERSIVE | none | 1232 × 568 at (0, 0) | 544 between the corners (1132 wide) |

Portrait, 568 × 1232: STANDARD is 528 × 1116 at (20, 96), as before.

### 68.6 The apps

Landscape; every app is STANDARD in portrait, unchanged to the pixel.

| App | Landscape mode | What it gained |
| --- | --- | --- |
| Radar | IMMERSIVE | scope 442 → 520 px (its H1 frame-cost cap, §29), +38 % area; not displaced: the scope's circle clears the corner where it stands |
| Fleet | IMMERSIVE | board rows 40 → 44 px; status in the band beside the corner |
| 2048 | IMMERSIVE | tiles 100 → 121 px, board +46 % area |
| DeskBuddy | IMMERSIVE | Pip's scene 452 → 544 px, +45 % area; centred as before |
| RetroAmp | IMMERSIVE | the skin is the screen: 1232 × 568 from 1192 × 452; visualiser and playlist 436 → 528 px tall |
| Clock | INTEGRATED | tabs in the header row; face and panes 368 → 460 px tall |
| Browser | INTEGRATED | address bar in the header row; page 353 → 433 px tall |
| Zabbix | INTEGRATED | tab strip in the header row; pages +72 px |
| Library (optional build) | INTEGRATED | Browser's screen and so Browser's row: page +80 px |
| Video | app's own row (§37.2) | its list's title row is a bar along the top edge (§21.1) and no longer starts under the corner squares: list +50 px. The player, and so the picture's size, is untouched |
| RIFT, PacketShark | app's own row (§37.2) | unchanged |
| Solitaire, Blackjack, Rotor Terror, Relay Nine in play | fullscreen state | unchanged |
| every other app | STANDARD | unchanged; reasons in docs/design/ADAPTIVE_NAVIGATION_AUDIT.md |

**Clock is INTEGRATED, not IMMERSIVE**, and that was checked rather than
assumed. Clock's main screen is four tabs, and a person must be able to
reach them. Without the header an immersive Clock would have to draw its tab
row in its own body: 544 px between the corners less the 64 px row and its
20 px gap is 460 px for the face - the height INTEGRATED already gives it -
in a frame 60 px narrower, and without the status cluster. The only way
IMMERSIVE gives the face more is to hide the tabs until the screen is
touched, which is a way of navigating that nothing on the screen says is
there (§68.2: never hidden) and a feature Clock does not have. A full-screen
desk-clock state is a decision of its own (§68.10).

### 68.7 The older ways

`NONE_LANDSCAPE` (RIFT's section strip, PacketShark, Video) is kept: those
rows were accepted on the unit with their own back slab. A new app does not
use it; INTEGRATED gives the same result with the shell's corner and no code
for a back control. One thing in it was wrong and is put right: a top row in
a body that is the whole display is a *bar along the top edge* (§21.1, it
steps in at its ends), not a box (§22.2, it loses its top to the corners).
RIFT and PacketShark always laid theirs out as a bar; Video's list did not,
and started 50 px down.

### 68.8 Implementation and validation on the host

`ui/shell/chrome.[ch]` (the resolver, the padding, the viewport, the corner's
box: pure C), `ui/shell/shell.c` (`app_open` builds from the resolved mode;
one `back_slab_create` for the header and the floating corner; shell.info
reports the mode, the corner and the slot), `ui/pocketui/pocketui.[ch]`
(`pocketui_nav()`, `pocketui_immersive_insets()`, the guard's hand-off).

- `tests/chrome_test.c`: the resolver for every declaration in both
  orientations, portrait preserved, the padding, the viewport to the pixel,
  the corner's box and its clearance from the status cluster.
- `tests/pocketui_layout_test.c`: the immersive insets in both orientations
  and with square corners, the guard handing them over only to an immersive
  app's full-display frame, and clearing when the app closes; the circle
  rule - no move where a circle is clear, exactly enough where it is not.
- `tests/text_size_ui_test.c`: the audit's navigation pair - excused only
  when both are marked, never for text, never for a marked control's
  children, never between two controls of the app.
- `tests/video_layout_test.c`: the landscape list's title row as a bar; the
  player's rectangles byte for byte what they were.
- `tests/adaptive_nav_shell_test.sh` (the running simulator): every
  registered app in both orientations is in the mode of §68.6 and its body is
  that mode's viewport to the pixel; the corner's first, middle and last
  pixel go back and the pixels just outside do not, in every mode; the
  integrated row lies between the corner and the cluster's reserve; the
  layout audit is clean on every moved app at Small, Medium and Large.
- Before-and-after captures of every app in both orientations, compared
  pixel by pixel: no app that kept STANDARD changed outside the cluster's
  clock digits, and no portrait screen changed at all.

### 68.9 Gate, and Unit A (2026-12-08)

The gate as proposed, to be checked on unit A in landscape with the keyboard
base and in forced landscape without it:

1. The floating corner under the glass's rounded corner on each immersive
   app: its chevron seen at rest in Normal, Night and Outdoor - over
   RetroAmp's skin and over black - reached by a thumb, 18 of 18 as §48.5,
   and the slab seen to light under the finger.
2. No accidental exit in play: Radar's ENGAGE, Fleet's grid and nudges, 2048
   swipes that start near the top-left, strokes on Pip.
3. Content at the full height between the corners: nothing of Radar's scope,
   2048's board, Pip or RetroAmp's skin cut by the glass at 12 px from the
   top and foot edges (the §21.1 squares were calibrated for a bar's text,
   not for a circle's edge).
4. Radar's frame rate and CPU at a 520 px scope (it is the tall shape's
   size, so H1's bound holds by construction; measure it all the same).
5. RetroAmp's visualiser at 290 × 528 while playing: frame rate, no audio
   underrun.
6. Clock, Browser, Zabbix: the tabs and the address bar under a finger in
   the header row; the status cluster beside them; a Clock storage error
   hint shown at the row's end.
7. Night and Outdoor modes, Medium and Large text, on the eight moved apps.
8. Rotation while one of the eight is open: it comes back in the other
   orientation's mode with its state.

**Unit A, 2026-12-08.** The combined image e67f20ca (`integ/221-222`: master
39d37076, this amendment at 016f159d and Launcher 2.0 at e8d81d5e; raw image
sha256 13360c50...c1c0, built with the Doors 0.6.0 SDK, image gate PASS) was
written to a spare card, read back identical, and run on Unit A.

- **Done by the owner:** a hands-on evaluation on Unit A, reported as
  "everything looks good", and approval for merge. Its individual checks
  were not reported item by item, so none of the eight items above is
  claimed here as passed on its own.
- **Not measured:** Radar's frame rate and CPU (item 4) and RetroAmp's
  visualiser frame rate and underruns (item 5). No figure for either is
  recorded.

### 68.10 Decided by the owner (2026-12-08: approved as implemented)

1. **The floating corner's look at rest**: the chevron alone (§68.4), as
   implemented. The alternative is the header's slab, which is more visible
   and heavier; it is one argument in `back_slab_create`. Whether the chevron
   alone is found readily enough on the glass is item 1 of the gate.
2. **Camera, Vision, Photo and Video's player** stay as they are: a larger
   preview is a larger picture from the helper, and that cost is not
   measurable in the simulator. They are the next candidates once a unit can
   measure it. (Video's *list* is not a picture and is fixed here.)
3. **Terminal** keeps its header and its FOCUS; **Wave** keeps its header
   for MIC ON.
4. **A full-screen desk-clock state** for Clock - the face alone, the tabs
   back on a tap - is not built: it is a new feature and a hidden control,
   and Clock's INTEGRATED face is already 460 px tall. It stays unbuilt unless
   the owner asks for it.

## 69. Amendment AZ — Launcher 2.0: the door wall [ACCEPTED]

**Accepted 2026-12-08.** The product owner tested the combined hardware
acceptance image e67f20ca (this section's pull request together with
Adaptive navigation, §68, on master 39d37076) on Unit A, reported that
everything looks good, and approved it for merge. The launcher accepted is
Modern AMOLED: the wall of §69.2-§69.6 on its own ground (§69.13). What the
unit evaluation covered, and what it did not, is 69.11.

**Proposed 2026-12-07** on branch `claude/doors-launcher-redesign-2c4120`.
It was proposed from the simulator; the unit acceptance is 69.11. The
adaptive-navigation amendment of PR 221 is §68, before this one; the two do
not depend on each other.

**Creative direction approved by the owner 2026-12-08.** After a study of
two alternatives that brought the home photograph back onto the launcher
(§69.13), the owner chose the launcher of §69.2-§69.6 as it stands: the wall
on its own ground. The visual direction is closed. The engineering review
and the Unit A evaluation of §69.11 followed, and the amendment was
accepted on 2026-12-08.

The launcher of §31.3, §39, §42 and §47 - 96 px portal icons in glass panels
over the home photograph - is redrawn as a wall of **door tiles**: every
place is a picture 220 px tall with the app's name on its foot. The direction
is "Door Wall", the first of the three studied in
[launcher/README.md](launcher/README.md); what is built is shown by the
captures in [launcher/captures/](launcher/captures/).

It changes how the launcher is drawn and laid out, and nothing about what it
holds:

- **Unchanged:** the ten places and what they are (§47.1: three favorites,
  Terminal, RIFT, Browser, Settings, the Apps, Utilities and Games folders);
  what each folder holds and in what order (§47.2); System as Settings' page
  (§47.3); favorites as app ids in settings.conf, the picker, long press and
  E (§42); the keys' meaning (§17.4, §39.5); the Games Hub and when it stands
  for the Games folder (§60); Controls, the lock and its photographs (§31.4,
  §31.5); the status cluster (§36); the back corner (§48); the registry,
  every app id, `shell.info`, `shell.folder`, `shell.favorite`, the rotation
  restart into an open folder; every app.
- **Superseded, for the launcher only:** §31.3's panels, cells and portal
  icons and §47.1's sizes (69.2, 69.3); §31.1's fixed palette, which stays
  Controls' and the lock's (69.6); §20.5 and §31.6's portal icons, whose
  files are no longer shipped - the §20 masks stay, as the drawn tile's
  subject (69.3); §39.3's folder page (69.5); §42.3's place for the
  favorites, now the wall's last row (69.2); §58.4's per-family tile fills
  in Neon, now a per-family rim round the app's picture (69.6).

It adds twenty-two style roles (`POS_STYLE_LAUNCH_*`, `POS_STYLE_TILE_*`),
removes five (`POS_STYLE_ENV_LEGACY_ICON`, `POS_STYLE_ENV_TILE*`), and adds
no token and no type role. Nothing in §1-§67 is renumbered.

### 69.1 Why

The apps were redrawn one after another (§49, §59-§67) and the Games Hub
(§60) showed what a shell page can look like; the launcher still showed
thirty apps as 64 x 83 px outlines of a door with a thin glyph inside, the
same for every app. Measured on the reference panel:

| | Before (§47) | Launcher 2.0 |
| --- | --- | --- |
| A place's touch target, portrait | 124 x 128 | 168 x 220 (a hero: 258 x 220) |
| The same, landscape | 108 x 128 | 168 x 220 (a hero: 258 x 220) |
| Its picture | 96 x 96, of which the frame is 64 x 83 | the whole tile |
| Target area, portrait / landscape | 15,872 / 13,824 px² | 36,960 px² (x2.3 / x2.7); a hero 56,760 (x3.6 / x4.1) |
| Picture area | 5,312 px² of frame | 36,960 px² (x7.0); a hero 56,760 |
| Of the screen, the ten places | 22 % of 568 x 1232 | 64 % |
| Gap between two targets | 0 (cells touch) | 12 px |
| Layout audit on the launcher's page (`shell.audit`) | fails at every size in both orientations on master `39d37076` | clean |

### 69.2 The wall

The same tiles in both orientations, never scaled, arranged for each. The
geometry is `ui/shell/home_layout.c`, pure C and host-tested (69.10).

| | Portrait (568 x 1232) | Landscape (1232 x 568) |
| --- | --- | --- |
| Time | the 64 px digits at 30,14, up to the status cluster | sans 40 semibold at 76,6, in a 64 px header row |
| Date | its own line under the time, 30,82 | beside the time, on its centre line |
| Terminal, RIFT, Browser, Settings | heroes 258 x 220, two across: x 20, 290; y 124, 356 | the same, x 76, 346; y 80, 312 |
| Apps, Utilities, Games | doors 168 x 220 at x 20, 200, 380; y 616, under the caption FOLDERS (y 590) | x 628, 808, 988; y 80, beside the heroes |
| The favorites | y 876, under the caption FAVORITES (y 850): the last row, nearest the thumb | y 312, under the folders |
| Lock, Controls | 258 x 64 each at the foot, y 1126 | 150 x 64 each in the header row, ending 16 px left of the status cluster |
| Wall | x 20..548, y 124..1096 | x 76..1156, y 80..532 |

12 px between tiles, 14 px between a group and the next caption, 26 px for a
caption. The time and the date start 30 px in, not at the wall's 20: the
top-left corner's square (§21.1) cut text 20 px from the edge on unit A. It
is 30 px on a rectangular panel too, so the launcher does not move with the
corners; a larger corner pushes it further. The essentials lead because they are what the launcher is for; the
favorites come last because in the hand the foot of the screen is where the
thumb is, and because a new device has three empty ones. Landscape has no
captions: its two rows leave no line for them, and a folder says what it is
by its count and an empty favorite by its plus. The captions keep §47.1's
words; ESSENTIALS is not written, the heroes need no label.

The cells keep their numbers - the favorites are cells 0-2, the essentials
3-6, the folders 7-9 - so `shell.info`, the settings keys and everything
that names a cell are as before; only where they are drawn changed.

Nothing is shortened to fit, as §31.3 said. A content area too short for the
wall (the on-screen keyboard up) scrolls; a landscape too narrow for the two
blocks side by side stacks them under the one-row header; a wider one
(1920 x 1080) centres the same wall; MORE (§31.2), when it holds anything,
is a group of doors under its caption between the folders and the favorites.

**Adaptive navigation.** The landscape header is §68's INTEGRATED mode
applied to the shell's own page: the two actions that had a 64 px footer of
their own share one row with the time, so the wall has 452 of the 568 px.
This amendment uses none of §68's code and touches none of its files.

### 69.3 The door tile

One widget, `ui/shell/tile.[ch]`, for every place: an app, a folder, an
empty favorite, the picker's Clear.

- **Sizes.** A door is 168 x 220; a hero is 258 x 220 (two heroes and a gap
  are three doors and two gaps: 528 px). No other size exists, so one picture
  per app serves the launcher, every folder wall and the picker in both
  orientations.
- **Picture.** `ui/assets/doors/tile-<id>.bin` (or `hero-<id>.bin`), RGB565,
  exactly the tile's size, drawn 1:1 with no blending, scaling or decoding.
  Read when the tile is made and unmapped when its page goes (§31.6's
  loader).
- **Corners.** 14 px, rounded in the shell: the picture is square in its
  file, and after it the tile paints the wall's ground over the four corner
  ears (one rounded-border draw, clipped to the tile). One file therefore
  serves every theme, and the ground can change live.
- **Name.** Live text over the picture's dark foot, 12 px from the left and
  10 from the bottom (a hero: 14 and 12), in a fixed light ink `#f6f3ec` that
  follows the display mode by §60.2's rule. Sans semibold, by the text size
  (§46): a door's name 20, 24, 24 px and a hero's 24, 28, 28 px at Small,
  Medium, Large - stepping down one size when the name would not fit its
  tile, and ending in "..." only when it does not fit at 20 px. No name in
  today's registry is cut at any size.
- **A folder** also shows how many apps it holds, mono 16 medium at the
  foot's right.
- **Held or focused:** a 3 px frame inside the tile, over the picture, in the
  theme's `focus`; while held the picture also lifts 13 % toward white.
  Instant (§12: press is instant); nothing on the wall animates. The frame
  is the keys' and a held finger's only: a tile that was tapped has none
  when its app closes (a tile is not click-focusable).
- **Touch.** The whole tile, name and corners included, is one target: a tap
  opens, a long press on a favorite opens its picker (§42.4). The 12 px
  between two tiles belongs to neither.
- **No picture.** A tile whose file is missing, damaged, in another format
  or another size is a drawn tile: the theme's `surface`, the app's §20 mask
  at twice its size (or its symbol) where the subject would be, the same
  name, the same target. It is logged and never an error: a unit with no art
  at all has a whole launcher (69.10).

### 69.4 The icon family

Thirty-nine pictures, all drawn in the repository by
`tools/design/gen_launcher_art.py` as vector art - nothing traced, bought or
taken from a stock set - on one recipe, so they read as one family:

1. **A room.** A dark ground in the app's own colour, lighter at the top,
   lit from above; never a flat tile, never a frame.
2. **A subject.** One object from the app, in flat shapes of two or three
   tones with one accent, lit from the top left, 150 px across in a door
   (172 in a hero), its middle 43 % of the way down. Outlines only where the
   object has them (a screen, a lens); no glyph strokes.
3. **A floor.** A soft pool of the subject's own light under it and a faint
   glow behind it. No drop shadows.
4. **A foot.** From 60 % down the picture fades to 74 % black, where the
   shell writes the name. Nothing of the subject stands in the last 50 px.
5. **No lettering.** The name is the shell's. Digits and signs a subject
   needs (a display, a key) are drawn as shapes.

| App | Room | Subject |
| --- | --- | --- |
| Terminal | amber-black | a shell window: prompt, cursor, three lines |
| RIFT | deep sea blue | a mesh of six nodes round a coral one, with its rings |
| Browser | ultramarine | a globe with meridians and a pointer |
| Settings | graphite | a machined dial with lit ticks and a slider |
| DeskBuddy | night violet | Pip the owl on a branch under the moon |
| RetroAmp | bottle green | the amp's face: LCD spectrum, seek bar, five keys |
| PacketShark | ocean teal | a fin over a waterline made of packets |
| Photo | plum | two prints, a sunset in the front one |
| Radio | forest green | a lattice mast, waves leaving its tip |
| Video | wine red | a screen with film perforations and a play disc |
| Vision | indigo | an eye inside a detection box with its label |
| Wave | violet | a spoken waveform, magenta to cyan, between two wavefronts |
| Zabbix | oxblood | a monitor with a pulse and three status lamps |
| Clock | midnight blue | an alarm clock |
| Calendar | umber | a wall calendar with one day ringed |
| Calculator | slate | a calculator, its operator keys in sand |
| Notes | olive gold | a ruled pad and a pencil |
| Files | amber brown | a folder with two sheets in it |
| Recorder | dark red | a studio microphone and a record lamp |
| Camera | petrol | a camera, its lens in teal glass |
| System | steel | a chip whose die carries a door ajar |
| Library | walnut | five books on a shelf |
| Apps, Utilities, Games | charcoal, khaki, plum | four of the folder's own apps, each in its room |
| An empty favorite | the ground | a dashed door and a plus |

The nine games keep the pictures of their Games Hub posters (§60.6): the
same drawing functions, set into the tall tile - a square picture whole
across the top, melting into its own ground; RotorTerror's and Relay Nine's
large pictures cut to the tile - with the hub's baked names left out, since
a tile's name is live. A game therefore looks the same on a favorite, in the
picker and on its poster.

The four heroes are their apps' doors with ninety more pixels of room: the
subject a size larger and, faint behind it, more of the app's own world -
scrolled lines, the mesh running on, stars and an orbit, more sliders.

The contact sheet is [launcher/art/contact-sheet.png](launcher/art/contact-sheet.png).

### 69.5 Folder walls and the picker

A folder that is not the Games Hub, and the favorites' picker, open as a
wall of doors on the launcher's ground:

- the way back is the screen's corner (§48), unchanged in place and size;
- the name beside it, sans 48 semibold in portrait, 28 in landscape;
- a count line in the caption style - "9 APPS", "7 UTILITIES", "CHOOSE AN
  APP" - right-aligned under the header row in portrait, in it in landscape;
- the doors from y 116 in portrait, three across; from y 80 in landscape, up
  to six across in rows as even as the count allows - nine are five and
  four, seven are four and three - the wall centred.

Apps (nine) and Utilities (seven) fit one screen in both orientations. The
picker (up to thirty doors) scrolls, as it may (§42.4); it fitted one
screen in portrait before, with cells a third the size.

A wall longer than the screen scrolls its doors only, in a window that
starts 12 px over the first row: the header - the way back, the name, the
count - stays where it is, and no door passes under it or under the status
cluster. The launcher's own page, when a short content area makes it scroll,
scrolls whole, as before.

### 69.6 Themes and modes

The launcher's own surfaces are now the theme's (§4, §8), not §31.1's fixed
palette: the ground is `bg`; the time `text_primary`; the date and the
captions `text_secondary`; Lock, Controls and the back corner `surface`
with a `line` hairline, `surface_raised` held; the focus frame `focus`; a
drawn tile `surface`. They change with a live theme or mode switch like any
app's, with no object rebuilt and no art read (69.10).

A tile's picture is the app's and is the same in every theme. The display
mode applies as it does to the hub (§60.2): **Night** dims every picture
(black at 110/255) and the ink over it, and the ground is true black;
**Outdoor** leaves the pictures and the ground is true black. Normal is
each theme's own `bg` (`#0b0b0a` in `doors`).

**Neon** (§58.4) keeps its signs: the time yellow, the captions and wall
titles magenta, the date orange, Lock and Controls cyan, and each tile a
2 px rim in its app family's colour, inside the tile; the focus frame is
Neon's light ring. The family fills of §58.4 are gone: the picture is the
tile.

The home photograph stays loaded behind the launcher, covered by its
ground: Controls, which the shell shows in the launcher's place, still lies
on it (§31.5), as the lock lies on its own.

### 69.7 Keys

Unchanged in meaning (§17.4, §39.5, §42.5): the first arrow shows the focus,
arrows move it, Enter or Space opens, E opens a favorite's picker, Esc and
Backspace go back. The wall is no longer a list, so the arrows go by where
the tiles are:

- to the nearest tile in the arrow's direction that lies beside the focused
  one; of several equally near, the one most beside it, then the one whose
  edge starts closest (Down from Browser is Apps; Up from Games is Settings);
- where none lies beside: Up and Down take the nearest row and the tile
  nearest in x; Left and Right run on to the tile read before or after, so a
  row's end leads to the next row's start;
- at the wall's edge the focus stays.

The focus is first shown on the tile the wall is read from - Terminal - not
on the first favorite, which is now the last row.

### 69.8 Art, storage, memory and cost

**Pipeline** (reproducible, standard-library Python plus a headless
Chromium-family browser for the one render, as §60.6):

1. `tools/design/gen_launcher_art.py` draws all thirty-nine tiles on one SVG
   sheet (`docs/design/launcher/art/sheet.svg`, committed), renders it once
   and cuts each tile to `docs/design/launcher/art/<name>.png` (committed).
   `--sizes` prints what it draws; `--svg` needs no browser.
2. `tools/design/gen_doors_ui.py --only tiles` turns each PNG into its
   `.bin`, RGB565, Floyd-Steinberg dithered, and records both hashes in
   `MANIFEST.txt`; `--check` (run by `make test`) refuses a `.bin` that is
   not what its PNG makes.

Licence: the art is first-party, Apache-2.0 like the code that draws it.
The games' pictures set a few characters (card ranks, 21, 2048) in IBM Plex
Sans (SIL OFL 1.1), as the hub's posters do; nothing else uses a typeface.
The inventory is [launcher/ASSETS.md](launcher/ASSETS.md).

**Storage.** 35 doors x 73,932 bytes and 4 heroes x 113,532: 3,041,748
bytes. The 33 portal icon files (912,780 bytes) are removed. All runtime art
is 13,484,268 bytes (it was 11,355,300); the budget of
`tests/doors_ui_assets_test.sh` rises from 11 to 14 MiB.

**Memory** (bytes of pixels held, `shell.info` `art.bytes_held`; the home
photograph, 1,399,552, is in every figure):

| | Before | Launcher 2.0 |
| --- | --- | --- |
| The launcher's page, three favorites set | 1,676,032 | 2,297,152 (+621,120) |
| Apps open (nine) | 1,924,864 | 2,962,432 |
| The Games Hub open, portrait | 2,676,232 | 3,297,352 |
| The picker open (27 apps) | 2,422,528 | 4,292,992 |

A page's pictures are unmapped when it closes, as before: after any number
of open/close rounds the launcher holds what it held (69.10). The picker is
the peak, 1.9 MB over the launcher's page, for as long as it is up.

**Cost of drawing**, on the build host (x86-64, the shell's own software
renderer, whole-screen redraws in 40-line strips; `tests/launcher_render_bench.c`,
the same file against master `39d37076` and this branch, 400 frames each).
These compare the two launchers; they are not the K230's frame times:

| Whole-screen redraw | Before | Launcher 2.0 |
| --- | --- | --- |
| The launcher's page, portrait / landscape | 2.26 / 2.10 ms | 0.95 / 1.14 ms |
| Apps open | 1.71 / 1.80 ms | 0.70 / 0.91 ms |
| The picker | 3.77 / 4.20 ms | 1.07 / 1.26 ms |
| The picker, scrolled | 3.95 / 4.51 ms | 1.11 / 1.15 ms |
| Objects: the launcher's page | 91 | 47 |
| Objects: the picker | 297 | 137 |
| Time to build the launcher | 1.6 - 2.0 ms | 1.2 - 1.7 ms |

It is cheaper because it does less per pixel: an opaque ground instead of a
photograph under translucent glass, opaque RGB565 pictures instead of
alpha-blended icons, and half the objects.

**Not measured:** anything on the K230 - the time to read ten pictures from
the card at start, frame times, scrolling the picker under a finger, memory
by RssAnon. The hub's gate (§60.8) read and built a wall of the same weight
(1.0 MB of RGB565) in about 10 ms on Unit A; that is an indication for this
wall, not a measurement of it.

**Motion.** None was added. §12 makes a press instant, and the app
open/close fade it lists is not implemented anywhere in the shell; adding a
whole-screen fade to the software renderer for this page alone was judged
not worth its cost.

### 69.9 A new app

An app joins the launcher complete when it brings:

1. its row in the launcher's table (`ui/shell/home_layout.c`), as before;
2. a door: a subject function and a row in `FAMILY` in
   `tools/design/gen_launcher_art.py`, drawn to 69.4's recipe - a room in a
   colour no neighbour in its folder uses, one subject, the foot left clear -
   then both generators run and the PNG, the `.bin` and `MANIFEST.txt`
   committed;
3. a hero as well only if it becomes an essential.

`tests/doors_ui_assets_test.sh` fails a registered app with no door, a door
for an app that does not exist, and a tile of the wrong size. Until its
picture exists an app is not hidden: it is a drawn tile (69.3). Its §20 mask
is still what the drawn tile shows.

A new shell page that shows apps uses `tile_create()`; it does not draw its
own cells.

### 69.10 Validation on the host

`tests/home_layout_test.c` (make test: the table and the folders as before;
the wall to the pixel in both orientations; every tile one of the two
sizes, inside its group and the content area, 12 px from its neighbours,
clear of the time, the date, the buttons and the status cluster; captions
on their own doors; a short area, 1920 x 1080, a narrow landscape, more
groups, fewer, none; folder walls of 0 to 48 doors),
`tests/home_folder_test.c` (the running launcher under a real pointer and
the key stream: the wall in both orientations, the arrows across it, folders
by finger and keys, the hub and its fallback; the tiles - each a whole door
or hero, every corner a target and the gap not, exactly the wall's ten
pictures in memory, an essential kept as a favorite; all seven themes in
three modes switched live with no object or art changed; pictures missing,
cut short or the wrong size, and no art at all, in both orientations; every
registry app's own picture; fifty and thirty rounds with everything given
back), `tests/art_format_test.c` and `tests/doors_ui_assets_test.sh` (every
tile is what the generators make, exists for every registered app, folder
and essential at `tile.h`'s sizes, and nothing else is shipped),
`tests/launcher_groups_shell_test.sh`, `tests/launcher_folder_shell_test.sh`,
`tests/launcher_favorites_shell_test.sh` and `tests/doors_shell_test.sh`
(the running shell: the wall from `shell.info` at Small, Medium and Large in
both orientations with the layout audit clean on the launcher, every folder
and the picker; every picture pixel for pixel where `shell.info` puts it;
the launcher on its own ground and Controls on the photograph; no art, and
one picture alone; favorites, the picker, rotation restarts).

Compared against untouched master `39d37076` on the same host: see the pull
request for the suite-by-suite results.

### 69.11 Gate, and Unit A (2026-12-08)

The gate as proposed, on unit A or B, both orientations, by finger and by
the keyboard base, with the installed production build:

1. The look on the AMOLED: the pictures' colours and dark grounds, banding
   in the dithered gradients, the corner ears against the ground, the names
   at arm's length at Small and Large.
2. Start: from the lock opening to the wall drawn (the art log lines give
   each file's read time), against the launcher before.
3. Memory: RssAnon at home, with Apps open, with the picker open, and after
   twenty open/close rounds of each.
4. Every tile opens its app or folder by finger, at its edges as well as its
   middle; the gap opens nothing; a long press on a favorite opens the
   picker and its release chooses nothing.
5. The picker scrolls under a finger without a visible stutter; a drag that
   starts on a door opens nothing.
6. The keys cross the wall as 69.7 says, on the keyboard base.
7. A theme and a display-mode change with the launcher up; Neon's rims.
8. Rotation with a folder and with the picker open.
9. Controls from both orientations, and back.

**Unit A, 2026-12-08.** The combined image e67f20ca (`integ/221-222`: master
39d37076, §68's pull request at 016f159d and this amendment at e8d81d5e; raw
image sha256 13360c50...c1c0, built with the Doors 0.6.0 SDK, image gate
PASS) was written to a spare card, read back identical, and run on Unit A.
Unit B was not used.

- **Done by the owner:** a hands-on evaluation on Unit A, reported as
  "everything looks good", and approval for merge. Its individual checks
  were not reported item by item, so none of the nine items above is
  claimed here as passed on its own.
- **Not measured:** start time (item 2) and memory by RssAnon (item 3). No
  figure for either is recorded on the K230; the figures in 69.10 are the
  build host's.

### 69.12 Decided by the owner (2026-12-08: all kept)

Meaningful departures from what was accepted before, each kept by the owner
with Launcher 2.0 as it stands:

| Was | Is | Why |
| --- | --- | --- |
| The launcher over the home photograph, in glass (§31) | on its own ground in the theme's `bg`; the photograph is the lock's and Controls' | pictures on a photograph are noise; black is what the AMOLED does best |
| One fixed look in every theme but Neon (§31.1) | the launcher's surfaces follow the theme | the brief asked for it; the pictures stay fixed |
| Favorites first (§42.3) | favorites last | the thumb; and three empty slots do not lead a new device's first screen |
| Captions FAVORITES, ESSENTIALS, FOLDERS in both orientations (§47.1) | FOLDERS and FAVORITES in portrait, none in landscape; ESSENTIALS never written | no line for them beside two rows of tiles |
| The first key shows the first favorite | it shows Terminal | the top left of the wall |
| Portal icons from the owner's packages (§20, §31.6) | first-party pictures; the packages' icons are no longer on the launcher, their masks remain the fallback | the brief: a new family for every app |
| Neon: tiles filled in their family's colour with a symbol (§58.4) | the app's picture with a 2 px family rim | the picture is the tile in every theme |
| The picker on one screen in portrait | it scrolls | doors three times the size |
| A folder cell says nothing of its size | it shows its count | there is room, and it is true |

### 69.13 Identity study: the photograph on the launcher [CLOSED — the wall of §69.2 chosen]

A record, not a contract. Owner review of §69 on 2026-12-08 asked whether
taking the home photograph off the launcher had taken DOORS' identity with
it. Three directions were rendered by one build in the simulator, in both
orientations, and compared:

| | A. Modern AMOLED | B. Heritage Hybrid | C. Heritage Reimagined |
| --- | --- | --- | --- |
| Ground | the theme's `bg` (§69.2) | the home photograph | the home photograph |
| Composition | the wall whole | parted round one opening, the time in it | the same opening |
| Tiles | radius 14 | radius 14, cut out of the picture | square, in a hairline frame |
| Lock, Controls | theme surface, at the foot in portrait | glass, in the top row | square glass, in the top row |

**The owner chose A** (2026-12-08): on the photograph the launcher read as
cluttered; the wall on its own ground is the cleaner and more cohesive of
the three. §69.2-§69.6 and §69.12 therefore stand as written, and the
departure in §69.12's first row - the launcher off the photograph - is
confirmed.

What the study established, for whoever asks the question again:

- Ten 220 px tiles and their gaps are 64 % of the panel. Behind the whole
  wall the photograph shows in the 12 px seams only; it is seen only if the
  wall is parted round one opening (216 px across in portrait, 152 px from
  top to bottom in landscape), which costs the portrait footer row and the
  captions.
- On the build host the launcher's page drew in 0.94 / 1.14 ms (A), 1.35 /
  1.49 ms (B) and 1.18 / 1.27 ms (C), portrait / landscape; none of this was
  measured on the K230 and nothing was seen on the panel.

**The photograph stays DOORS'.** It is the lock's and Controls' ground, as
§31.4 and §31.5 have it and as §69 never changed: `bg-home-*` and the lock's
photographs are shipped and loaded as before, and no asset was added,
changed or removed by the study.

**Nothing of B or C is in the build.** The study's code - a scene switch
read from an environment variable, the parted layout, the photograph ground
and its style role, the square and clipped tiles - was removed when the
choice was made; the launcher's sources are those of the launcher the owner
reviewed. The study itself is kept as a record in
[launcher/IDENTITY.md](launcher/IDENTITY.md) with its captures in
[launcher/identity/](launcher/identity/); the code that drew B and C is
commit `223aef69` in the pull request's history.

## 70. Amendment BA — Browser 2.0 [PROPOSED — direction approved, gate open]

**Direction approved by the owner 2026-12-08.** The owner approved Browser
2.0 to go on to hardware acceptance, and with it this section's decisions:
immersive navigation in both orientations, and 20 px as the default page
text **subject to hardware acceptance** (70.12). No redesign is open: what
is left is the gate of 70.11, which no one has yet run.

**Proposed 2026-12-08** on branch `claude/doors-browser-2-0-5522af`, from
the simulator. Nothing in this section has been seen on a panel or pressed
with a finger: 70.11 is what the hardware gate owes. The app is
docs/apps/BROWSER.md; the engine and the dependencies are ADR-009
Amendment 3 (ACCEPTED 2026-12-08). The Library (docs/apps/LIBRARY.md) is the
same screen and takes this section with it.

It replaces Browser's rows in §68.6's table (INTEGRATED in landscape) and
supersedes "Browser has no page zoom yet" in §46.4. It changes no token, no
theme and no other app. The launcher's door for Browser (§69) is untouched.

### 70.1 Why, and what it is

Browser 1 was a document viewer with an address row: in portrait the shell's
header, an address field and GO, a status line, the page in a frame, and
five buttons - about 240 px of the 1232 round a page set in 16 px type.
Browser 2.0 is a browser: the page is the screen, and what is round it is
one row and, in portrait, one more at the foot.

- **Immersive in both orientations** (`POCKETOS_HEADER_IMMERSIVE`, §68.2).
  The body is the display; the shell's back corner floats over its top-left
  and leaves the app, as on every screen. Browser builds its row beside that
  corner and keeps everything of its own out of the corner's box.
- **The page takes the width.** No frame round it, no status line above it:
  20 px at each side (more where the panel's corners ask) and the page.
- **AMOLED first.** The ground is the theme's `bg` and stays it; the pill,
  the cards and the sheets are `surface` with a hairline. Nothing is a
  photograph, nothing glows. Night, Outdoor and every theme apply as they do
  to any app.

### 70.2 The row and the foot

| | Portrait 568 x 1232 | Landscape 1232 x 568 |
| --- | --- | --- |
| The row, 72 px, from the back corner's right edge | the address pill | BACK, FORWARD, the pill, the star, TABS, MENU |
| The loading line, 3 px | full width, under the row | the same |
| The page | 1085 px (it was 946) | 493 px (it was 433 integrated, 353 before §68) |
| The foot, 72 px | BACK, FORWARD, the star, TABS, MENU, spaced evenly | none |

- A key is a 64 x 64 target with a 32 px glyph and nothing drawn at rest;
  held, a round `surface_raised` plate. A key that can do nothing is drawn in
  `text_secondary` and takes no press.
- **Neither orientation is the other's leftover.** Portrait puts the keys
  where a thumb is, under the page; landscape, where the keyboard base is
  attached and height is what there is least of, puts them all in the one row
  and gives the page everything else. The same five keys, the same order.
- The foot gives way to the touch keyboard, to full screen and to the find
  bar, which takes its place.
- In landscape with the touch keyboard up only the row is left (§17.3, as
  before).

### 70.3 Glyphs

Thirty-two first-party glyphs, 32 px A8 masks, drawn in the DOORS glyph line
language (docs/design/doors-glyphs/README.md: a 48-unit canvas, round caps
and joins) by `tools/design/gen_browser_glyphs.py`, which is also their
source; SVG copies are in `docs/design/browser/glyphs/`. Their stroke is 3
units - 2 px - where the system glyphs' is 2: they are pressed, not read
beside a word (§46.7 makes the same choice for the launcher's).

- BACK and FORWARD are **arrows**. The shell's way back, a few pixels to
  their left in landscape, is a chevron and leaves the app; these go through
  a tab's pages. Two different things are not drawn alike.
- The star is an outline on a page not kept and filled, in `accent_primary`,
  on one that is. Off a page it is the bookmarks glyph and opens the list.
- TABS is a rounded square with the count in it (`POS_STYLE_WEB_BADGE`).
- No glyph is the only thing that says something that matters: the pill's
  mark has words behind a tap (70.4), a card's mark has its host beside it.

### 70.4 The pill

56 px high in the 72 px row, fully round, `surface` with a hairline
(`POS_STYLE_WEB_PILL`); its touch target is the row's 64.

- **At rest** it says where the page is from: the host without `www.`, in
  landscape with the title after it; on a page of search results, the words
  that were searched for. Not the address: that is one tap away, and most of
  it is noise.
- **Its left end is how the page came**: a padlock in `status_ok` (HTTPS,
  certificate verified), a warning triangle in `status_warn` (plain HTTP),
  an alert in `status_error`, a mask in `accent_primary` in a private tab, a
  globe while loading, a magnifier on the start page. A tap on it opens a
  sheet that says the same in words, and no more than is known (§2: colour
  never carries meaning alone).
- **Its right end** reloads, and stops while a page or its pictures load.
- **A tap on it** is the address field: the pill takes the 2 px focus line
  (`POS_STYLE_WEB_PILL_FOCUSED`), shows the whole address in the row-title
  face, and its right end clears. Under it, over the page, a sheet lists what
  the typing could mean: first what Enter will do - "Go to" an address or
  "Search DuckDuckGo" for words, its glyph in the accent - then bookmarks and
  history that match, each with its host. Six rows in portrait, four in
  landscape. They come from this unit only.
- A private tab's pill carries a 2 px `accent_secondary` line all the time.

### 70.5 The start page

`Where to?` in hero-40, one line under it saying the pill takes a search or
an address, then:

- **CONTINUE** - only when the tab on screen is asleep from the last run: a
  card with the page's title and host. Nothing is fetched until it is tapped.
- **BOOKMARKS** as tiles: `surface`, radius 14, 116 px high; the place's
  first letter in sans 28 semibold in an identity accent chosen by its host
  (§37: the same place keeps the same colour), its name under it. Four across
  in portrait (two rows), five in landscape (one); ALL opens the list when
  there are more.
- **RECENT** as rows: title and host, 64 px.
- one muted line saying what a search and a certificate are here.

In landscape the tiles are the left three fifths and RECENT the right two,
so neither is below the fold. There is no second search box on the page: the
pill is the search box, and one is enough.

A private tab's start page is its own: the mask and `Private tab`, and two
sentences on what it keeps from whom.

### 70.6 The page's type

A page's text is the page's (§46.4): it does not follow the system's text
size. Browser gives it four sizes of its own, chosen in MENU and kept:

| Size | Body | Bold | h1 / h2 / h3 | Code | Small |
| --- | --- | --- | --- | --- | --- |
| Compact | sans 16 | (drawn plain) | 28 / 24 / 20 semibold | mono 14 | mono 14 |
| **Standard** | **sans 20** | sans 20 semibold | 32 / 28 / 24 | mono 17 | sans 16 |
| Large | sans 24 | sans 24 semibold | 40 / 32 / 28 | mono 20 | sans 19 |
| Larger | sans 28 | sans 28 semibold | 48 / 40 / 32 | mono 24 | sans 22 |

- Standard is 20 px, not the Design System's 16 px body: this is the one
  screen made of paragraphs, 20 is where the faces have a bold, and on a
  4.1 in panel of 568 px it is the size of a printed paperback's text. Every
  font is one the binary already carries (`pos_style_web_text`); none is
  added.
- Body text has 0.3 em between its lines; a heading sits tight.
- In Outdoor, Compact draws as Standard (§6: no body text under 20 px).
- Links are `accent_primary`, underlined; a link Browser does not open is
  `text_muted`, underlined. Code is the value role in the mono face.
- A quotation has a 3 px `accent_secondary` rule down its left and is
  `text_secondary`. Preformatted text and Browser's own notes sit on a
  `surface` plate, radius 8.
- **A table** is a frame with a hairline, radius 8: a header row on
  `surface` in `text_secondary`, a hairline between rows, cells padded
  12 x 10. Wider than the page, the frame scrolls sideways by itself and the
  page does not.
- **A form** is the system's text field (§17.1) and a GO button; a form with
  no field is one secondary button with the page's own words.
- A picture is as wide as the page allows, with its words under it in Small.

### 70.7 Cards, sheets and panels

- **TABS** takes the page's place: `Tabs`, the count of eight, and a card for
  each - two across in portrait, four in landscape, 208 px high. A card is
  `surface`, radius 14: its mark and host, a close key, the title in two
  lines, and the page's first words in three. The tab on screen has a 2 px
  `accent_primary` frame; a private tab an `accent_secondary` one and the
  mask; a tab asleep a crescent and "loads when you open it". NEW TAB
  (primary) and PRIVATE TAB at the foot. A card is words, not a picture of the
  page: the image's LVGL has no snapshot, and the words are what is searched
  for anyway.
- **MENU** is a sheet (`POS_STYLE_WEB_SHEET`: `surface`, hairline, radius
  20) over the page behind a 60 % scrim of the ground: from the foot in
  portrait, down the right side, 460 px wide, in landscape. Rows of 64 px, a
  glyph and words: New tab, New private tab, Bookmarks, History, Find in
  page, Full screen, Reload or Stop, Text size (its value and a key at each
  end), Pictures (its value), Copy address, Paste, and Keyboard where there is
  no physical one. A row that cannot apply is not there.
- **Bookmarks and History** are one panel in the page's place: two segments,
  a field that searches the list as it is typed in, rows of title and host
  (and the time, in History) with a key to remove each; a bookmark also has
  keys to rename it and to move it up. In landscape the segments and the
  field share one row.
- **Holding a paragraph or a link** opens a small sheet: open in a new tab,
  in a private tab, copy the link's address, copy the text.
- **Find** is a row in the foot's place: the field, "3 OF 12", previous,
  next, close. The block with the current place is marked
  (`POS_STYLE_WEB_MARK`: the accent at 22 % with a 2 px line) and brought
  into view.
- A sheet and the suggestions lie over the page on purpose; the layout audit
  reports them as overlaps of the page beneath and they are the only ones. A
  panel that takes the page's place hides the page.

### 70.8 Loading, errors, full screen

- **Loading** is the 3 px line in `accent_primary`, moving a quarter of the
  way to its mark each tick so that it neither jumps nor stalls: connected,
  then by the bytes that have come, then by the blocks drawn, then full for
  one tick and gone. With reduced motion it is the same line: it shows where
  a load is, it does not perform.
- **An error page** is the failure's glyph on a 96 px round plate, a title,
  one sentence, the technical line in the caption face, and TRY AGAIN; beside
  it, only where §5's rule allows it, OPEN WITH HTTP:// (NOT SECURE). In
  landscape the plate is at the left and the words run beside it.
- **Full screen** leaves the page alone on the display - no row, no foot, no
  back corner (`pocketos_shell_set_fullscreen`) - with one round key at the
  bottom right to come back, 64 px, `surface` with a hairline. Esc and the
  Back action leave it too.
- A short word of confirmation ("Bookmarked", "Address copied") is a pill at
  the foot of the page for 1.8 s.

### 70.9 The keyboard

§17.2-§17.4 hold. In addition:

- With the page focused, a printable key starts an address with that
  character; Up and Down scroll 120 px, Left, Right and Space four fifths of
  the page; Backspace goes back; Esc steps out of whatever is open, innermost
  first, and then stops a load.
- Chords (Ctrl or Alt held) are offered to the open app before they are
  delivered (`pos_input_set_shortcuts`), so a shortcut types nothing. The set
  is docs/apps/BROWSER.md §9. The function row stays the shell's.
- Where the keyboard base is attached a tap on a field focuses it and shows
  no touch keyboard; where it is not, the tap shows one.
- **Attaching or detaching the base turns the display**, which restarts the
  shell in place and puts it on the launcher (§21, for every app). Browser,
  opened again, is where it was: its tabs, the page that was on screen and
  the block it was read to, in the other orientation's layout. That is the
  whole of what a rotation costs a reader - one tap on Browser's door.

### 70.10 Validation on the host

The simulator, 2026-12-08, both orientations, the fake network: every screen
of docs/apps/BROWSER.md §9 captured (`docs/apps/browser/`); the layout audit
clean on the start page, a page, a page of tables, of forms, an error, the
find bar, bookmarks and history; with a sheet or the suggestions open, or the
full-screen key over a page, it reports the overlaps of 70.7 and nothing
else; on the tab cards, the excerpt that is cut at three lines on purpose;
`tests/style_lint.sh` clean (Browser names no colour and no font);
`tests/browser_shell_test.sh` 23 of 23; `tests/browser_rotation_shell_test.sh`
30 of 30 (portrait to landscape and back with three tabs, one private, a
page read part-way: the tabs and the reading block back each time);
`tests/library_compat_test.sh` 19 of 19 (the Library on this screen in both
orientations). Not checked: any contrast by eye, any size under a finger,
any motion.

### 70.11 Gate (open)

On a unit, in both orientations, with and without the keyboard base:

1. The row beside the back corner: nothing under the panel's top-left
   corner, the pill's right end clear of the top-right one; the foot clear of
   the bottom corners.
2. Every key and the pill under a finger; the 56 px pill in particular.
3. A page at Standard read at arm's length; Compact and Larger; a table wider
   than the page scrolled sideways with the page still.
4. The padlock, the warning and the private line told apart at a glance, in
   Night and in Outdoor.
5. The suggestions above the touch keyboard in portrait.
6. The loading line seen on a real load over Wi-Fi.
7. Full screen and its one key; the sheet over a dimmed page.
8. Scrolling a long page at 20 px type: no dropped frames that Browser 1 did
   not have.
9. 20 px as the default page text, judged on the panel at reading distance
   in both orientations: the approval of 70.12 is subject to this.
10. Attaching and detaching the keyboard base with tabs open and a page read
    part-way: Browser, opened again, at the same place in the other layout.

### 70.12 Decided by the owner (2026-12-08)

| Decision | Outcome |
| --- | --- |
| Immersive in both orientations, replacing §68.6's INTEGRATED for Browser and the Library | **approved** |
| Standard page text at 20 px | **approved, subject to hardware acceptance** (70.11 item 9) |
| The shared clipboard and shortcut hook in ui/pocketui | **approved** (ADR-009 Amendment 3) |
| Page-back as arrows, distinct from the shell's chevron | kept as designed: the design is to be preserved, and no redesign is open |
| The star doubling as the bookmarks key off a page | kept as designed |
| Tab cards as words, not page pictures | kept as designed (the image's LVGL has no snapshot) |
| The hardware gate of 70.11 | **open**: not run |
