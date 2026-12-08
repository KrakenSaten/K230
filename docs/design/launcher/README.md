# Launcher 2.0 - the door wall

The design study behind DS §69 (Amendment AZ; direction approved 2026-12-08, hardware gate open): what the launcher
was, the three directions that were drawn, why one was chosen, how it was
refined, and where everything is. The Design System section is the
contract; this is the reasoning and the pictures.

| | |
| --- | --- |
| Contract | [../POCKETOS-DS-v0.1.md](../POCKETOS-DS-v0.1.md) §69 |
| What is built | [captures/](captures/) - the simulator shell, native resolution, not mock-ups |
| The icon family | [art/contact-sheet.png](art/contact-sheet.png), one PNG per tile in [art/](art/), the vector sheet [art/sheet.svg](art/sheet.svg) |
| Provenance and licence | [ASSETS.md](ASSETS.md) |
| The three studies | [mockups/](mockups/), drawn by [tools/mock_directions.py](tools/mock_directions.py) |
| Art pipeline | `tools/design/gen_launcher_art.py`, then `tools/design/gen_doors_ui.py` |
| Identity study (closed) | [IDENTITY.md](IDENTITY.md): the home photograph back on the launcher, three directions compared in [identity/](identity/), DS §69.13. The owner chose this launcher as it is (2026-12-08) |

## 1. What was there

![before and after, portrait](captures/before-after-portrait.png)

The launcher of DS §47 (left): ten places in three glass panels over the
home photograph. Each place is a 96 px picture of a door frame with a thin
glyph in a 64 x 83 px window, the same frame for every app, over a 124 x 128
px cell. What it did well is structural and is kept: ten places, no scroll,
the essentials one tap away, three folders, three favorites.

What it did not do:

- **The apps had no faces.** Thirty apps were told apart by a 1.5 px glyph
  and a word. RetroAmp's amp, Pip the owl, the radar scope, the shark - none
  of what the apps had become was visible from the door that leads to them.
- **Small targets on a large panel.** The ten places covered 22 % of the
  screen; a third of the portrait screen, under the panels, was an empty
  photograph. In landscape a cell was 108 px wide.
- **A busy ground.** Translucent glass over a photograph, behind thin light
  glyphs: three layers competing, and the most expensive thing on the page
  to draw.
- **It did not pass its own audit.** `shell.audit` reports clipped or
  overlapping objects on the launcher's page at every text size in both
  orientations on master (`tests/launcher_groups_shell_test.sh`, six
  failures on `39d37076`).
- **The Games Hub next door** (DS §60) showed what a shell page could be,
  which made the page that leads to it look like a settings list.

## 2. What makes the Games Hub work

Studied before drawing anything, because it is the bar:

1. **The picture is the control.** A poster is its own touch target; there
   is no icon beside a label beside a frame.
2. **Each game looks like itself** - its own palette, its own subject - and
   the wall still reads as one thing, because the recipe is shared: dark
   ground, flat shapes, a scrim at the foot, one name.
3. **Laid out to the pixel, never scaled.** Art is made at the size it is
   shown; nothing is blended or resized at run time. That is also why it is
   cheap: opaque RGB565 copied to the panel.
4. **True dark.** A near-black ground lets saturated colour sit on the
   AMOLED without glass, borders or glow.
5. **Hierarchy by size.** Two posters are large; the rest are tiles.

Launcher 2.0 takes all five. It does not take the hub's fixed palette (the
launcher's own surfaces follow the theme, 69.6), its baked lettering (a
tile's name is live text, so it follows the text size and the registry) or
its bespoke per-orientation art (one picture per app serves everything).

## 3. Three directions

Drawn at native resolution from the same first-pass art, so the comparison
is about layout and not about drawing. These are studies; the launcher that
was built is in [captures/](captures/).

| | A - Door Wall | B - Corridor | C - Index |
| --- | --- | --- | --- |
| | ![A](mockups/a-door-wall-portrait.png) | ![B](mockups/b-corridor-portrait.png) | ![C](mockups/c-index-portrait.png) |
| Idea | The ten places as a wall: four heroes, six doors | Every app on one page: a shelf per group, each scrolling sideways | A calm list: an 88 px picture, a name, a line of description |
| Largest target | 258 x 220 | 168 x 220 | 258 x 88 (the row) |
| On screen at once | all ten places | 12 of 30 apps, the rest two swipes away in two directions | all ten places |
| Scrolling | none | both axes | none |
| Uses the art | fully | fully | a 88 px crop: most of each picture is thrown away |
| Structure kept (§47) | yes | no: folders dissolve, the Games Hub has no way in | yes |
| Themes | ground and type from the theme | the same | the same |
| Memory at home | ten pictures, 0.9 MB | up to thirty, 2.2 MB | ten small crops |
| Cost | the launcher's layout and one widget | that, plus nested scrolling, lazy art and a new place for the hub | the least |
| Verdict | **chosen** | rich, but slower to use and heavier | safe; a settings list with nicer icons |

Landscape: [A](mockups/a-door-wall-landscape.png),
[B](mockups/b-corridor-landscape.png), [C](mockups/c-index-landscape.png).

**Why A.** It is the only one of the three that is both a visual change of
kind and no change of structure: everything the owner accepted in §47 is
where it was, every test of what the launcher *holds* still means what it
meant, and what changed is what the user sees and touches. B was the most
tempting to look at and the worst to use - two scroll axes, apps cut off at
the screen's edge by design, favorites duplicated beside their own apps -
and it would have taken the Games Hub's door away. C wastes the art.

Taken from the others: B's rule that a folder is a *wall* of the same doors
(69.5), and C's count on a collection.

**DOORS, not a phone.** The tile is a door: taller than wide, opening on a
lit room with one thing in it. It is not an icon on a rounded square, there
is no dock, no pages of grid, no badge, no widget. The heroes are the same
door, wider.

## 4. The tile and the family

See DS §69.3 and §69.4 for the rules. In short: a dark room in the app's
colour, one subject lit from the top left, a pool of its light on the
floor, a foot that fades to black for the name. No lettering, no frames.

![the family](art/contact-sheet.png)

Each subject is taken from what its app actually shows: Terminal's amber
prompt, RIFT's mesh with its coral node, RetroAmp's LCD spectrum and five
keys, PacketShark's fin over a waterline of packets, DeskBuddy's Pip under
the moon, Vision's detection box, Wave's spoken waveform. The nine games
are their own Games Hub pictures, so a game looks the same wherever it is
met.

## 5. Refinement

The first build already ran in the simulator shell; what follows is what
changed after looking at real captures, not at mock-ups.

**Pass 1 - the art, on the wall.**
- The game tiles showed a seam where the hub's square picture met the
  tile's ground; the picture now melts into it over 40 px.
- The foot scrim started half way up and killed the lower half of every
  picture; it now starts at 60 % and stops at 74 % black, and the subject
  moved from 40 % to 43 % down.
- Terminal's window sat dark on dark; it has a lit edge and an outer line.
- The heroes were doors with empty sides; each now has its app's world
  faintly behind the subject (69.4).
- The empty favorite was the brightest grey thing on the page; it recedes
  into the ground and is drawn at 70 %.
- Calculator's display read "!28"; it reads 42, and its signs are tidied.

**Pass 2 - the page, in the shell.**
- A long wall (the picker) scrolled its doors under the status cluster and
  took the way back off the screen with it. The header now stays and the
  doors scroll in a window of their own under it. The shell's layout audit
  found this, not the eye.
- A tile that had been tapped kept its frame after its app closed: LVGL
  leaves a clicked object focused. Tiles are no longer click-focusable; the
  frame is the keys' and a held finger's only.
- The gap between the heroes and the next group had collapsed in portrait;
  the pixel test of the reference panel caught it.
- Down from a hero went to the door that merely reached under it. The
  arrows now prefer the tile most beside the focused one.
- The landscape buttons were 56 px tall; they are 64, the touch minimum.
- A landscape folder wall scrolled by 6 px for no reason: the bottom corner
  clearance is now only asked of a wall that starts inside the corner.
- A folder's count was too faint to read at arm's length; mono 16 medium.
- In portrait the time started 20 px from the edge, inside the 30 px square
  the panel's top-left corner may cut (DS §21.1, learned on unit A). The
  full shell regression run found it; the time and the date start 30 px in.

![the launcher, landscape](captures/home-landscape.png)

More: [captures/](captures/README.md).

## 6. What is not known

Everything in [captures/](captures/) is the simulator. Nothing here has been
on the panel: the colours on the AMOLED, banding in dithered gradients, the
feel under a finger, the time to read the pictures from the card. DS §69.11
lists the gate.
