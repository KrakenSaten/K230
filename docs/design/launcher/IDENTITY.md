# Launcher 2.0 - identity study

Status: **closed 2026-12-08. The owner chose A, Modern AMOLED** - Launcher
2.0 as [README.md](README.md) and DS §69.1-§69.12 describe it. On the
photograph the launcher read as cluttered; the wall on its own ground is the
cleaner and more cohesive of the three. The home photograph stays the lock's
and Controls' ground.

This file is kept as the record of the study. Sections 1-8 are as they were
written for the owner's review, before the choice: they describe a build
that drew all three directions behind a study-only switch, and they
recommend C. That build is commit `223aef69` in the history of PR 222. The
switch and the code of B and C were removed after the choice; nothing of
them is in the launcher. Section 9 is the outcome.

The concern this answers: Launcher 2.0 took the home photograph off the
launcher and with it much of what made the screen DOORS. The pictures, the
tile sizes and the engineering are to stay; the identity is to come back.

## 1. What the heritage is

Looked at again on master's launcher and in the owner's package
(`docs/design/brand/doors-visual-pack-v1`):

- **The photograph.** One doorway, seen from inside: concrete walls, two
  dark door leaves, and through them a lake under mountains. `open` is that
  view in daylight, `launcher` the same view at dusk. It is the only picture
  of a place in the whole system.
- **The time in the doorway's axis**, centred, large.
- **Rectilinear framed spaces.** The package's direction was called "Framed
  spaces": square glass panels with a hairline, and every app in a small
  square steel frame - a portal.
- **Glass over the view**, never a solid sheet: the old launcher covered
  the top of the photograph with glass and left the lake open.

Launcher 2.0 kept one of these (a tile is a door in proportion) and dropped
the other three.

## 2. The constraint

Ten tiles of 220 px and their gaps are 64 % of the panel, in both
orientations. With the time, the date, Lock, Controls and the status
cluster, Launcher 2.0 leaves no part of the screen free: it is a wall.
Putting the photograph behind that wall shows it only in the 12 px seams
(`identity/b0-overlay-portrait.png`) - it "merely exists behind opaque
tiles". Shrinking tiles was ruled out by the brief, and whole-tile
transparency turns pictures to mud over a photograph.

So the photograph can only be seen if the *composition* gives it a place.
The free pixels are the same in every arrangement (about a third of the
screen); what differs is whether they are scattered in seams or gathered
into one opening.

## 3. The three directions

All three are the real shell in the SDL simulator at 568 x 1232 and
1232 x 568, with three favorites set. Native captures are in `identity/`.

| | A. Modern AMOLED | B. Heritage Hybrid | C. Heritage Reimagined |
| --- | --- | --- | --- |
| Ground | the theme's `bg` | the home photograph (`bg-home-*`, unchanged) | the home photograph (unchanged) |
| Composition | the wall whole | the wall parted round an opening | the same opening |
| Time and date | top left | centred in the opening | centred in the opening |
| Tiles | rounded 14 px | rounded 14 px, cut out of their own picture | square, in a hairline frame with a dark line outside it: a door |
| Lock, Controls | solid, at the foot (portrait) | glass, rounded, top row | glass, square, top row |
| Captions | FOLDERS, FAVORITES | none | none |
| Captures | `a-modern-*.png` | `b-hybrid-*.png` | `c-reimagined-*.png` |

**The opening.** In portrait the heroes stay at the top, the two rows of
doors go to the foot, and the 216 px between them is left open across the
whole width: on the panel that is where the photograph has its mountains
and the top of the lake. In landscape the heroes go to the left edge and
the doors to the right, and a 152 px opening runs from top to bottom where
the photograph's doorway is - the wall stands like two door leaves, ajar.
The time stands in the opening in both, so the opening is not empty space
and the header row above the wall can be given to Lock and Controls.

Every tile is the size and the picture it is in Launcher 2.0, and the order
of the groups is the same. Nothing scrolls.

What was tried and dropped on the way:

- *The wall unchanged on the photograph* (`b0-overlay-portrait.png`): the
  photograph is there and is not seen. Kept in the study build as
  `overlay`, as the reference for why the composition had to move.
- *The opening under the folders instead of under the heroes*: it shows the
  photograph's dark trees instead of its mountains and water, and the time
  is harder to read over them.
- *The photograph without its baked scrim*: no visible gain in the opening,
  and it would change what Controls stands on. The asset is untouched.
- *Tiles made translucent*: not built; a picture at 85 % over a photograph
  is neither.

## 4. Evaluation

Judged on the captures, by eye, on a calibrated desktop monitor - not on the
AMOLED. Scores are 1-5 and are a judgement, not a measurement; the rows
marked *measured* are.

| | A | B | C |
| --- | --- | --- | --- |
| DOORS identity | 2 - door proportions only | 4 - the doorway is back | 5 - the doorway, the framed doors, the glass |
| Premium craft | 5 - the calmest | 3 - soft tiles against a rectilinear room; two languages | 4 - one language; depends on a dark photograph looking good on the panel |
| Background visible, largest unbroken opening (*measured*) | none | 17.5 % of the screen portrait, 12.3 % landscape | the same |
| Application artwork | 5 | 5 - the same pictures | 5 - the same pictures; the frame takes 1 px of their edge |
| Touch | 5 | 4 - tiles identical; Lock and Controls are 150 x 64 at the top in portrait instead of 258 x 64 at the foot | 4 - the same |
| Readability | 5 | 4 - the time is over mountains, light on dark | 4 - the same |
| Cohesion | 5 | 3 | 4 |
| Redraw of the launcher's page, host, portrait / landscape (*measured*) | 0.94 / 1.14 ms | 1.35 / 1.49 ms | 1.18 / 1.27 ms |
| Art held, objects (*measured*) | 2,297,152 B, 47 / 45 | the same, 45 / 45 | the same, 45 / 45 |

The redraw figures are `launcher_render_bench` on the build host, 300 whole
frames a page; they order the directions and say nothing absolute about the
K230. For scale, master's launcher is 2.26 / 2.10 ms on the same host. B
costs more than C because a rounded tile on a photograph has to be clipped
out of its picture; a square one is a plain copy. Folder walls and the
picker are unchanged in all three (they keep the solid ground).

## 5. Recommendation

**C, Heritage Reimagined**, with A kept as the pure-black presentation in
the Carbon theme.

- It is the only one of the three in which the photograph, the tiles and
  the chrome speak one language: the room is rectilinear, and so are the
  doors standing in it. B puts 2.0's soft tiles into that room and reads as
  two designs.
- The opening is the same as B's, and it is cheaper to draw.
- It brings back each heritage element of section 1 - the photograph, the
  time in the doorway's axis, framed spaces, glass - while keeping every
  picture and every tile's touch target of Launcher 2.0.

**Themes.** The theme engine takes this without a new setting. One
function, `pos_launch_photograph()`, decides whether the launcher's ground
is the photograph or the theme's `bg`; every launcher style already follows
the theme and the mode and switches live:

- Doors, Ice, Brass, Olive, Slate: the photograph, with the environment's
  fixed ink and glass on it (as DS §31 had it) - `c-themes-portrait.png`.
- **Carbon: pure black.** The same composition on `#050505` (`#000000` in
  Night), the theme's own line for the door frames. This is the AMOLED
  presentation, chosen by choosing the theme.
- Neon: its own night and rims, as DS §58.
- Night dims the photograph and the pictures as before; Outdoor lifts the
  ink and thickens the glass.

The composition is the same in every theme, so switching themes rebuilds
nothing.

**Refinement done on C** (two passes, each from captures):

1. The opening moved to sit over the mountains and the lake; the landscape
   leaves moved out to 12 px from the edges, which widened the opening from
   136 to 152 px; the date in the narrow opening became the day over the
   date.
2. The frame: a hairline alone vanished where a door and the concrete are
   of one tone, so a 1 px dark line was added outside it. The baked scrim
   was tried off and left on (section 3).

## 6. For the owner to decide

1. **The direction**: A, B or C.
2. **Which theme is pure black.** Proposed: Carbon. The alternative is
   Night mode in every theme (its `bg` is already `#000000`), which would
   lose the dimmed doorway the old launcher had at night.
3. **Lock and Controls at the top in portrait.** The opening is paid for
   with the footer row. They are smaller and further from the thumb than in
   2.0; Controls still has its own Lock.
4. **No captions on the launcher's page** in B and C. The folder tiles say
   what they are; FAVORITES is no longer written.
5. **Folder walls and the picker keep the solid ground**: a folder is a
   room behind a door. They could stand on the photograph too; they were
   left alone here.

## 7. How it is built, and how 2.0 is kept

One launcher. Three small seams, all on this branch:

- `ui/pocketui/pos_styles.[ch]`: `pos_launch_scene()` (the composition and
  the cut of the tiles), `pos_launch_photograph()` (the ground), and the
  launcher's existing style roles filled accordingly; one new role,
  `POS_STYLE_LAUNCH_ROOM`, for a folder wall's always-solid ground.
- `ui/shell/home_layout.[ch]`: `doorway` in the layout's input; the opening
  in its output. Where an opening of at least 180 px (132 px wide in
  landscape) cannot be had, the layout is the whole wall as before.
- `ui/shell/tile.[ch]`, `home.c`: a tile on a picture cuts its own corners;
  the time centred in the opening.

**Study only:** the scene is read from the environment variable
`DOORS_LAUNCHER_STUDY` (`overlay`, `hybrid`, `doorway`); unset, the launcher
is Launcher 2.0, pixel for pixel, and every existing test runs against
that. When the direction is chosen the variable and the scenes not chosen
are removed, and DS §69.2-§69.6 are rewritten to the choice. Launcher 2.0
as reviewed is commit `50fb0d01`.

No asset was added or changed: the photograph is `bg-home-*`, which the
shell already loads for Controls.

## 8. What is not known

- **Nothing was seen on the panel.** How much of the dusk photograph an
  AMOLED at ordinary brightness actually shows in the opening is the
  question the whole direction rests on, and a desktop monitor cannot
  answer it.
- The K230's cost of drawing the photograph under the launcher. The old
  launcher drew the same photograph under more glass; it is not expected to
  be a problem, and it is not measured.
- The LVGL-level launcher test (`home_folder_test`) and the shell suites
  describe Launcher 2.0. The doorway has layout tests and captures; its
  full regression coverage is work for after the choice.
- Five launcher suites were also run against C as they stand, to see what
  they would catch. Most of their failures are the suites describing 2.0
  (the tiles' places, the ground's colour). Two were real and are fixed:
  the landscape buttons moved with the panel's corners, and the line
  outside a door's frame touched the bottom corner's square (the foot went
  from 30 to 32 px). One is open: `display_geometry_shell_test` still finds
  the landscape launcher different between a rounded and a rectangular
  panel in C; the layout is the same (`home_layout_test`), so the
  difference is in what is drawn, and it is not found yet.
- The bench figures move by about 0.05 ms from run to run.

## 9. Outcome

- **Chosen: A.** The recommendation of section 5 (C) was not taken. The
  questions of section 6 fall away with it: Lock and Controls stay at the
  foot in portrait, the captions stay, and no theme needs to stand for pure
  black because every theme's launcher is on its own ground.
- **Removed:** `DOORS_LAUNCHER_STUDY`, `pos_launch_scene()`,
  `pos_launch_photograph()`, `pos_tile_radius()`, the
  `POS_STYLE_LAUNCH_ROOM` role, the `doorway` layout and its tests, and the
  tile's `open_ground`. The launcher's sources are byte for byte those of
  `50fb0d01`, the launcher the owner reviewed.
- **Kept:** this file and the captures in `identity/`, as the record.
- **Unchanged throughout:** `bg-home-*` and the lock's photographs, and the
  shell's use of them for the lock and Controls.
- The open finding of section 8 (`display_geometry_shell_test` against C in
  landscape) concerned only C's drawing and went with it.
