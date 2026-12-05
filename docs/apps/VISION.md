# Vision

The camera's live picture with what the K230's KPU sees in it: a box, a
class and a confidence around every object a YOLOv8n detector finds, a
persistent id on every object as it moves, and one line across the picture
that counts what crosses it, each way.

Current: **Doors 0.4.0**, with R0 · Beta the only model in the image ("The
model"); the dated branch notes below are the history of each step.

Status: **merged and released in v0.2.0 / v0.2.1** (the model in the image
for internal use, docs/LICENSING.md item 10). **TRAFFIC mode on branch
`feat/vision-traffic`** (2026-09-28, from v0.2.1): the tracker and the
counting line hardened against weak detections, and a second mode that
counts traffic per class and measures speed between two lines - see
"Traffic mode" below, and docs/hardware/VISION_TRAFFIC_GATE.md for its
hardware gate. The prototype's own history: host-tested end to end on the
fake camera and a fake detector;
built for riscv64 with the pinned Xuantie toolchain against the nncase 2.11
runtime in the pinned SDK's sysroot, and through the pinned Buildroot flow.
**Hardware gate on unit B, 2026-09-28** (docs/hardware/VISION_GATE.md):
live preview, model load, KPU inference (17-20 ms, 28-29 fps through the
helper, 23-28 fps with the app open), boxes on real people, ids carried
through line crossings, LEFT/RIGHT counting, Camera working afterwards, no
crashes or leaked helpers - all pass. **Caveat accepted by the owner:**
stopping Vision can reach the known camera lock-up (a whole-unit freeze, a
power cycle to recover) far sooner than Camera does (docs/KNOWN_ISSUES.md).
The camera path is Camera's own (ADR-006), reused, not redesigned; the
launcher place and the icon are for the owner to confirm (DS §38,
PROPOSED).

**Branch `feat/vision-next` (2026-09-29/30, from master 8063533):** the
modes in groups behind a picker, per-mode settings kept between opens
("Modes and settings"); Traffic 2.0 with the detection range and recent
statistics; Tracking 2.0; READ (text); FACE; RECOGNIZE (the owner's face,
on the unit only); a replay source for recorded pictures; and DeskBuddy's
provider on this helper (docs/apps/DESKBUDDY.md). READ, FACE and
RECOGNIZE need models that are neither in this repository nor packaged
(docs/LICENSING.md item 11); without them those modes are simply not
offered. LOOK (object identification) is not done: see "LOOK" below.

**Branch `feat/vision-general-colour-line` (2026-10-26, from master
5011fac9):** the 80-class detector made a first-class choice as **GENERAL 80**
(the bench A/B's upstream YOLOX-Tiny, renamed on screen, with reproducible
acquisition and a checked install path), DETECT's **CLASSES** list and "In
view" line, **COLOR** rebuilt around a read square with a named colour, a
swatch and a bounded temporal filter, and **LINE TRACE** rebuilt to follow one
line with an adaptive threshold, candidates told apart from the line followed,
smoothing, and loss said at once. Host-tested only; the camera and K230 checks
are in docs/hardware/VISION_GENERAL_COLOUR_TRACE_HANDOFF.md. The follow-up for
body pose and hand landmarks is docs/vision/BODY_HAND_TRACKING_PLAN.md
(PROPOSED, not built).

**Branch `claude/k230-vision-ui-redesign-ef4926` (2026-11-12, from master
dd9b1f64):** the screen redesigned around the picture - see "The screen"
below. No mode, model, protocol word or stored key changed. Host-tested and
looked at in the simulator in both orientations, then checked on unit B by
screenshots and keys ("To check on a unit"); merged in PR #130, in 0.4.0.

## The screen

The picture comes first; everything else is small and at the edges.

- **On the picture.** What the mode counts lies on the picture's top
  corners as two chips (`DOWN 3` / `UP 1`, `OBJECTS 2` / `CLASSES 2`, ...),
  there only while there is something to say - a mode with no counters has
  none. They were a row of slabs under the picture; that row is the
  picture's now (on the panel held upright DETECT's picture went from 500
  to 528 px wide). SEGMENT's key to its colours lies along the picture's
  foot.
- **The mode switcher.** One button that says `MODE` over the mode's name,
  with a chevron: it opens the picker and is the primary (filled) button
  while the picker is open. It is apart from the mode's own buttons, so a
  mode's row no longer starts with a button that happens to carry its name.
- **The mode's own buttons** beside the switcher at the foot of the screen
  (upright), or at the foot of the column beside the picture (wide), where
  they stay whatever the status says.
- **The picker** lists every mode in its group. A mode whose model is not
  on the unit is dimmed (DS §9's disabled look), takes no tap and no key,
  and a line under the groups says what dimmed means. It is never the mode
  in force: what the helper's `caps` line offers is unchanged.
- **SEGMENT and INSTANCES.** The view is a selector - `ORIGINAL`, `OVERLAY`,
  `MASK` side by side, the one in force filled - one tap to any view
  instead of a button that cycled. SEGMENT's key names the (up to three)
  classes most of the picture is, each with the colour it is painted in
  and its share; ORIGINAL has no colours and no key.
- **Boxes.** A tag is moved left where it would run off the picture's
  right edge (the picture clips it there). With more than six boxes a tag
  says what the box is and which (`#7 car`), and no longer how sure: a
  crowded picture is read by its boxes. A measured speed and RECOGNIZE's
  score are always shown.

Not done, on purpose:

- **Overlay opacity.** OVERLAY's half-and-half mix is made in the helper
  with the mask; making it a setting means a new protocol word and a change
  to the helper's painting, which this branch does not touch. MASK and
  ORIGINAL are one tap away for the two ends.
- **A key for INSTANCES.** Its colours follow the class number, not a fixed
  list, and its boxes already name each object. (Since then they follow the
  object's track id; see SEGMENT and INSTANCES.)

Cost: nothing new per frame but the two chips and the key, which are
redrawn with the picture they lie on like the tags; the picture itself is
about 11 % more pixels upright (528 x 938, was 500 x 890) and unchanged
held wide. On unit B DETECT ran at 10.8-11.5 fps upright (KPU 56-68 ms);
there is no figure from before the redesign on that unit to set it against.

With a larger text size (Settings) a selector's parts or the mode's name
may not fit beside the switcher; the shell measures them, and where they
do not fit the switcher gets its own row upright and the parts the full
width under it, as for a mode with three buttons of its own.

Screenshots, before and after, from the simulator (fake camera, fake
detector): `docs/design/vision-ui-redesign/`.

### To check on a unit

Checked on unit B (DSI panel, text size large, Neon theme) on 2026-11-12
by remote screenshots and injected keys: items 1, 3 (by keys), 4 (by the
stored view) and 5 (the unit's key path, no external display). Not
checked there: touch (the device build has no `shell.tap`), BOOT, a
before-and-after frame rate, and the counters with traffic in view. With
the shell and the helper built from this branch installed on a bench unit
by hand (the helper differs only in which file two tables are compiled
in):

1. Upright and wide: the picture, the chips, the status, the switcher and
   the buttons are all on screen, nothing clipped or overlapping, in
   DETECT, TRACK, TRAFFIC, COLOR, SEGMENT and INSTANCES.
2. DETECT's frame rate against the figure before (the picture is larger
   upright).
3. The picker: every group, the dimmed modes do nothing when tapped, a
   mode with its model on the unit switches; BOOT closes the picker.
4. SEGMENT and INSTANCES: each of ORIGINAL, OVERLAY and MASK in one tap,
   the view kept after leaving and opening Vision again; SEGMENT's key
   names what the picture shows, in the colours on the picture.
5. A keyboard on an external display: the arrows reach the switcher and
   every button, pass the dimmed modes by, Enter presses, Esc closes.
6. Counters: TRACK and TRAFFIC count in the chips as they did in the slabs.

## Modes and settings

MODE opens a picker over the picture (DS §38.9) with the modes in groups:

| Group | Modes |
| --- | --- |
| GENERAL | DETECT (every object the detector knows, boxed; CLASSES lists what that is), TRACK (the same with ids and a counting line), INSTANCES (objects with their masks, each in its track's colour, with ids) |
| ROAD | TRAFFIC, SEGMENT (a class for every pixel of a street scene) |
| PEOPLE | FACE, RECOGNIZE |
| TEXT | READ |
| TOOLS | COLOR, EDGE, LINE TRACE |

A mode can be chosen only when the helper can run it: right after `ready`
it says so in a `caps` line (the modes by their protocol words). A mode
whose model is not on the unit is listed dimmed and cannot be chosen ("The
screen"). A stored mode the helper cannot run falls back to
DETECT for this open and stays the stored wish, so it comes back with the
model.

DETECT and TRACK run the same pipeline in the helper (`mode detect` and
`mode track`); DETECT shows class and confidence, TRACK adds the ids, the
counting line and its counters. TRAFFIC's choices - its count line, its
speed lines and the distance between them - are its own, in TRAFFIC's
SETUP sheet; TRACK's line is a separate setting.

**Stored settings.** `$POCKETOS_STATE_DIR/vision/settings.v1` (default
`/var/lib/pocketos/vision/`), settings.conf's `key=value` format, written
by `apps/vision/vision_store.c` (the only file of the app that touches the
filesystem) whenever a choice changes, atomically (temporary file, fsync,
rename), 0600 in a 0700 directory. Merely opening Vision writes nothing.

| Key | Values |
| --- | --- |
| `mode` | `detect` `track` `traffic` `face` `recognize` `read` `color` `edge` `trace` `segment` `instances` |
| `track.line` | `off` `across` `down` |
| `traffic.line` | `off` `across` `down` |
| `traffic.orient` | `across` `down` - the way the speed lines lie |
| `traffic.speed` | `off` `narrow` `wide` |
| `traffic.distance_cm` | 100 200 500 1000 1500 2000 3000 5000 |
| `color.tol` | `low` `med` `high` |
| `edge.hard`, `trace.dark` | `0` `1` |
| `seg.view` | `original` `overlay` `mask` - what SEGMENT and INSTANCES show |

A value this build could not have written leaves that setting at its
default (the rest still read); an unknown key is ignored; a file larger
than any this build writes is not read at all. `apps/vision/vision_settings.c`
is the format (pure C, `tests/vision_settings_test.c`).

For screenshots, `POCKETOS_VISION_SHEET=modes|setup` opens the screen with
the picker or the setup showing (`tests/vision_shell_test.sh`).

## Traffic 2.0 (feat/vision-next)

TRAFFIC's SETUP sheet has five rows: DETECTION RANGE (NEAR, NORMAL, FAR),
COUNT LINE, SPEED LINES, DISTANCE (between the speed lines) and SHOW
(LABELS, SPEEDS, TRAILS, each on or off). Every choice is stored
(`traffic.range`, `traffic.labels`, `traffic.speeds`, `traffic.trails`).

### Detection range

A pipeline preset, never a distance in metres: nothing is calibrated for
how far an object is (`core/pocketvision/vision_range.c`).

| Range | Confidence | Smallest box | Zoom pass | Confirm after | Kept unseen |
| --- | --- | --- | --- | --- | --- |
| NEAR | 0.35 | 1/8 of the picture's smaller side (45 px of 360) | no | 2 | 10 frames |
| NORMAL (default) | 0.35 | - | no | 2 | 15 frames |
| FAR | 0.35 | - | the centre, at the model's own resolution | 3 | 20 frames |

- **What limits the distance** is pixels: the 640 x 360 picture goes into the
  320 x 320 model at half size. FAR runs the model a second time on a window
  at the picture's centre of the model's own size (320 x 320: twice the
  pixels per object), with the AI2D engine cropping the frame already in its
  memory (`vision_kpu_infer_window`), and merges what it finds: a box cut by
  the window's edge is dropped (the full pass sees that object whole); a box
  that is the same object as a full-pass box (IoU 0.5, or 85 % inside, same
  class or class group) keeps the surer of the two; the rest are added.
- **FAR does not lower the threshold.** A lower threshold finds more of
  everything, the false boxes included. It confirms a track one sighting
  later instead, and keeps a far object (few pixels, flickering) longer.
- **NEAR** drops what is small. Its threshold was 0.45 at first; on the
  road picture below unit B's KPU scored the nearest white car at 0.44 and
  NEAR lost it, so NEAR keeps NORMAL's threshold and filters by size only.
- **The evidence** (unit B, 2026-09-29 night, the KPU through
  `pos-vision bench --image`, 20 frames each; the scenes are the vendor
  SDK's own test pictures, cover-fitted to the camera's 640 x 360 and
  never committed; the unit's own camera faced a dark room):

  | Picture | NEAR | NORMAL | FAR | Notes |
  | --- | --- | --- | --- | --- |
  | road (highway, cars to the horizon) | 1 | 4 | 5 | FAR found a 15 x 12 px car NORMAL scored 0.11, and raised two 25 x 15 px cars from 0.44 / 0.40 to 0.76 / 0.69 |
  | traffic (city street) | 2 | 10 | 12 | 3 traffic lights in every range but NEAR |
  | bus, car, person, empty street | same | same | same | the zoom pass's boxes all merged: no extra box, no false positive |

  FAR costs one more KPU run: inference 34.6 ms a frame instead of 17.6
  (decode 7-8 ms more), so about half the frame rate through the detector.
  The horizon's smallest cars (under ~10 px) stay invisible in any range:
  YOLOv8n at 320 does not see them.
- In TRACK and the other modes the pipeline is NORMAL's; the range is
  TRAFFIC's setting. Changing it drops the tracks (a track keeps the side
  of the line it was on, so nothing counted counts again) and any speed in
  progress; the counts stay.

### Recent statistics

The helper keeps the last five minutes of crossings (by direction and
traffic class) and speed measurements in a ring of 512 events
(`core/pocketvision/vision_window.c`): nothing grows with time or traffic.
It says them in a `recent` line after each event and once a second. When
more than 512 events happen inside five minutes, the oldest go and the
line says so; the screen then says `(latest only)` rather than a number
that is not the five minutes. The status in TRAFFIC:

    NORMAL  24.1 fps  KPU 18 ms  3 tracks
    5 min: 12  IN 7  OUT 5  avg 43.2 km/h (6)
    car 8  truck 1  bus 0  moto 1  bike 2  person 0

The two counters stay the totals since RESET (`IN (DOWN) 42`).

### Display

LABELS puts the id, class and direction on each box (`#7 car > 43%`),
SPEEDS the measured speed (`43.2 km/h`), TRAILS a dotted trail of where
each track has been (8 points, one every 6 px it moves, let go 8 det lines
after its track; `apps/vision/vision_trails.c`, fed from the det lines the
screen already gets). TRACK has its own TRAILS button.

### Tracking (Tracking 2.0)

Three changes to the tracker (`core/pocketvision/vision_track.c`), each
from a defect seen on a real sequence, and nothing more:

1. **No second track for one object.** A box left over after matching that
   is the same object as a track matched in this frame (IoU at least 0.5,
   or either 85 % inside the other, compatible class) is not made a track:
   the detector's partial box beside its whole one, or two boxes of one
   person just under suppression's 0.65. Counted in `dup_births`. Two
   people side by side below that overlap still get a track each.
2. **Found where it was last seen.** A third matching pass compares a
   still-unfound track with where it was last *seen* rather than predicted:
   an object that stopped or turned while hidden is found where it was
   instead of being lost to a prediction that drifted on. Its size gate is
   the track's own (2x from the last frame, 3x only once it has coasted), so
   the walker's box that flipped to one pinned at the picture's edge
   (2.4x, unit B 2026-09-29) still does not take the walker's id.
3. **A reach that grows while hidden.** The distance pass's radius grows by
   5 % of the box's larger side per frame unseen, from 75 % up to 150 % at
   most.

**Evidence** (unit B's KPU, `pos-vision bench --images ... --tracks`, the
vendor SDK's 278-frame street sequence of cyclists and cars, every second
frame: 139 frames at ~12 frames a second of the scene; analysed with the
gate's `trackstats.py`: confirmed ids, re-identifications - an id ending
and a new one of the same class group born nearby within 12 frames - and
same-frame duplicates, two confirmed tracks of one group at IoU > 0.5):

| Tracker | Range | Confirmed ids | Duplicate frames | Re-identifications | Short tracks | Median life |
| --- | --- | --- | --- | --- | --- | --- |
| before | NORMAL | 29 | 40 | 8 | 6 | 25 frames |
| after | NORMAL | 24 | 15 | 7 | 4 | 30 frames |
| before | FAR | 30 | 41 | 8 | 10 | 30 frames |
| after | FAR | 26 | 21 | 6 | 6 | 45 frames |

The duplicates left are, on inspection, two distant cars whose boxes
converge (both tracks 30 sightings old) and a car leaving at the picture's
edge; no ground truth exists for the sequence, so these figures compare
the tracker with itself, not with truth. `tests/vision_track_test.c` holds
each rule (a mutant of each is caught) and every earlier one.

### Speed

Unchanged in substance, now in SETUP: the speed is the distance between
the two speed lines over the time between a track's two crossings; only
the two timestamps and the configured distance make a speed, never how
fast a box moves on the picture. The distance must be measured on the
ground by the owner; the screen shows it with every speed.

## READ (text, feat/vision-next)

READ finds lines of printed text in the picture and reads them, on the
unit, with nothing sent anywhere. Each line gets a box and its words on
the picture; the words of every line, in reading order, stand under or
beside the picture; LINES and SURE (the mean confidence) are the counters.
HOLD keeps the last read on the screen while the camera moves on (READ
again goes back to live reading).

**Pipeline** (helper, `read_text()` in `tools/vision/pos_vision.c`): at
most one read every 600 ms, the preview going on between reads. The
upright picture goes to a DB-style text detector (a probability map), the
map is grouped into regions (`core/pocketvision/vision_text.c`: a grid of
at most 256 cells a side, 4-connected, threshold 0.3, box score 0.5, each
box grown by the DB unclip rule, reading order), and each of the six
surest regions, grown by a margin of a third of its height at each end
(less cut off the first and last characters), is cropped by AI2D straight
into a CTC recogniser; greedy CTC decoding with the dictionary's last
class as the blank. The line's text is sent percent-encoded; the app
shows characters outside ASCII as `?` because the UI font carries no
others. No word breaks: the recogniser's dictionary has no space, and a
gap heuristic was tried and dropped as unreliable.

**Models: not in the image and not in this repository.** READ is offered
only when all three files exist:

| File (default path, override) | Tried with | Shape (VERIFIED on unit B) | Size, time |
| --- | --- | --- | --- |
| `/usr/share/doors/vision/text_det.kmodel` (`POCKETOS_VISION_TEXT_DET`) | the canmv SDK's `ai_poc/kmodel/ocr_det.kmodel`, sha256 `b8a71660…7b79fc` | u8 `[1,3,512,512]` -> f32 `[1,512,512,2]` | 2,958,504 B, 84-109 ms |
| `/usr/share/doors/vision/text_rec.kmodel` (`POCKETOS_VISION_TEXT_REC`) | `ai_poc/kmodel/ocr_rec_int16.kmodel`, sha256 `7a307f86…aa8648c` | u8 `[1,3,32,512]` -> f32 `[128,1,6549]` | 13,008,216 B, ~67 ms a line |
| `/usr/share/doors/vision/text_dict.txt` (`POCKETOS_VISION_TEXT_DICT`) | `ai_poc/utils/dict_ocr.txt`, sha256 `8288453b…a74c8fb` | 6549 entries, one a line; the blank is the class after the last | 32,521 B |

The pairing matters: the SDK's other recogniser, `ocr_rec.kmodel`
(`[1,152,6625]`), does not match this dictionary and reads garbage. The
architecture is ASSUMED to be PaddleOCR's (DB detector, CRNN/SVTR-style
recogniser with CTC; Apache-2.0 upstream), from the shapes and the
dictionary; the SDK states neither the source weights nor the conversion
settings, and carries **no licence statement** for these files. They are
therefore not embedded or packaged (docs/LICENSING.md item 11); for the
gate they were linked into place on unit B from `/tmp`.

**Measured on unit B** (2026-09-29, KPU): a five-line read of a printed
sign picture 480-540 ms end to end (detector ~100 ms, ~67 ms per line);
through the app, helper 20-33 % CPU (one core of two), shell unchanged,
CMA back to its idle level after close (the text nets release the KPU
memory pool when the last net closes - an earlier build leaked it, fixed
before this gate). Results: `EXIT12`, `SERIALNO4711-AB`, `DOORS`, `K230`,
`Parking08-18` from the sign picture (SURE 98 %); the vendor's Chinese test
photo read exactly (shown as `?`); the live camera in a dark room reads
nothing and says so. Missing models: READ is not in the picker. A model
that fails to load: `readfail`, and the screen says "Cannot read:" with the reason.

### Replay (recorded pictures)

For checking a mode on the real display and KPU with a known scene, the
helper can play PPM pictures (P6, 8-bit) instead of the camera:
`POCKETOS_CAMERA_BACKEND=image` and `POCKETOS_VISION_CAMERA_CONFIG=` a
comma-separated list of files, each shown for `POCKETOS_VISION_REPLAY_MS`
(default 100). The picture is shown as it is (never turned), labelled
SIMULATED, and every mode runs on it. A list that does not load is
`nodevice`. The shell passes its environment through, so on a unit the
two lines go in `/etc/default/doors-shell` for as long as the check runs.

## FACE (feat/vision-next)

FACE boxes every face in the picture with an id and a confidence
("#3 face 97%"); FACES counts the faces on screen, SEEN the faces that got
an id since FACE began or since RESET (a face counts once, when the
tracker confirms it). It finds faces; it does not say whose they are
(RECOGNIZE would).

**Pipeline** (helper, `detect_faces()` in `tools/vision/pos_vision.c`,
every frame, instead of the object detector): the upright picture is
letterboxed into the model's 320 x 320 input, padded right and below (the
vendor's `padding_resize_one_side`; one pad value, 117, where the vendor
pads 104/117/123 per channel), and the nine outputs are decoded by
`core/pocketvision/vision_face.c`: RetinaFace's anchors (strides 8/16/32,
sizes 16/32, 64/128, 256/512, computed, checked against the vendor's own
table), variances 0.1/0.2, the face score the softmax of two logits,
threshold 0.6 and overlap 0.2 as the vendor demo runs it, at most 128
candidates and 16 faces, five points per face (kept for RECOGNIZE's
alignment). The faces go through the same tracker as TRACK (ids, the same
parameters as NORMAL) and to the app on the ordinary `det` line with
class 0; the app labels FACE's boxes "face". A model that does not load
or has the wrong outputs: `facefail`, and the screen says "Cannot find
faces:" with the reason. Nothing runs on the LVGL thread.

**Model: not packaged by Doors, and from 0.3.5 not in the image.** Up to
0.3.0 the vendor's `face_detect` package installed
`/root/app/face_detect/face_detection_320.kmodel`
(584,576 bytes, md5 `3dc05ac1…04bb`; the demo's README: RetinaFace on a
0.25 MobileNet). FACE reads `/usr/share/doors/vision/face_det.kmodel`
(override `POCKETOS_VISION_FACE_DET`) and is offered only when it is
there; for the gate it was a link to the vendor's file. The SDK states no
licence for the kmodel (docs/LICENSING.md item 11).

| | Shape (VERIFIED on unit B) |
| --- | --- |
| input | u8 `[1,3,320,320]` |
| outputs 0-2 | f32 `[1,8,40,40]` `[1,8,20,20]` `[1,8,10,10]` (boxes) |
| outputs 3-5 | f32 `[1,4,40,40]` `[1,4,20,20]` `[1,4,10,10]` (scores) |
| outputs 6-8 | f32 `[1,20,40,40]` `[1,20,20,20]` `[1,20,10,10]` (points) |

**Measured on unit B** (2026-09-29): KPU 3-16 ms a frame (the first runs
slower), decode under 1 ms; live camera 29.9 fps (the camera's rate),
helper 15-22 % CPU, 6 MB; shell unchanged; CMA back to its level after
close. A crowd photo (vendor test picture, cover-cropped to 640 x 360):
16 faces, 73-99 %, the bound reached (the decoder keeps the surest 16;
the picture holds about twenty). A portrait: one face,
99 %. The live camera in a dark room: FACES 0. Not yet measured: live
faces in front of the unit (the gate ran at night in a dark room).

## RECOGNIZE (owner recognition, feat/vision-next)

RECOGNIZE is FACE plus one question per face: is this the owner? ENROL
takes five views of the one face in view (it waits while there are two)
and keeps them, averaged, as the owner; after that each face's box says
"OWNER 91%" or "unknown 48%" (the figure is the similarity, not the
detector's confidence), OWNER: HERE / - says whether the owner is in view,
and FORGET - tapped twice within four seconds, the first tap turning it
into SURE? - removes the owner from the unit. Everything happens in the
helper, on the unit: no picture, face or number leaves it, and the LVGL
thread only draws the words the helper sends.

**Pipeline** (helper, `recognise()` in `tools/vision/pos_vision.c`): the
FACE pipeline every frame; at most every 250 ms a recognition round
embeds up to three faces - those never scored first, then those scored
longest ago, larger first among equals, so every face of a group is
looked at in turn - skipping faces under 32 picture pixels (too small to
say anything). Each face's five points are aligned onto the 112 x 112
template (`core/pocketvision/vision_embed.c`: the least-squares similarity
to the vendor demo's ArcFace reference points, tested against known
transforms) and warped by the AI2D engine's affine
(`vision_net_run_affine`); the 512 values come back made unit length and
are compared with the owner by the vendor's score, 50 + 50 x cosine, the
owner from 75 up (the vendor demo's threshold). A score belongs to its
track; the table follows the tracker.

**The owner on the unit:** `$POCKETOS_STATE_DIR/vision/owner.v1` (default
`/var/lib/pocketos/vision/`), 0600 in a 0700 directory, written atomically
by the helper: the model's file name and size, the vector's length, the
number of views and the averaged unit vector (512 numbers, about 6 KB).
It is a biometric template of the owner's face; it stays on the unit and
FORGET deletes it. A profile made with another model (other name or size)
is not used. Protocol: `mode recognize`, `enrol`, `enrol off`, `forget`;
the helper says `owner HAVE VIEWS`, `enrol K N`, `enrolfail WHY`,
`recogfail WHY` and `who SEQ FACES N ID:SCORE:OWNER...`.

**Model: not in the image and not in this repository.** RECOGNIZE is
offered only when FACE's detector and
`/usr/share/doors/vision/face_embed.kmodel` (override
`POCKETOS_VISION_FACE_EMBED`) are both there. Tried with the canmv SDK's
`ai_poc/kmodel/face_recognition.kmodel` (46,333,280 bytes, sha256
`2409a30f…78218472`; u8 `[1,3,112,112]` -> f32 `[1,512]`, VERIFIED on
unit B), the model the vendor's `ai_demo/face_verification` pairs with the
same face detector, whose pre- and post-processing this follows. The SDK
states neither its source weights nor its licence (docs/LICENSING.md item
11); it was linked from `/tmp` for the gate. The SDK's other face model,
`door_lock/mbface.kmodel`, has no code in the SDK saying how it is fed,
and was not used.

**Judged on pictures before use** (unit B, `pos-vision embed`, KPU): the
vendor's own verification pair - an ID-card photo and a selfie of the same
man, years and glasses apart - 82; a portrait and its mirror image 96 and
98; three different women 46-56; 16 different people of a crowd photo, 120
pairs, 46-68, none over 75. So on this (small) set the threshold separates
the same person from others with a margin of 7 on each side; it is not a
benchmark, and no live face was tried.

**Through the app on unit B** (recorded pictures, backend `image`,
2026-09-30): ENROL by touch on the selfie (five views, a round every 250 ms; the
file 0600 in 0700), the selfie then "OWNER 100%" (the same picture), the
ID photo "OWNER 81%", a different woman "unknown 53%", the crowd 12 faces
"unknown" 46-56 % and four under 32 px left as "face"; FORGET by two taps
removed the file. Embedding 37-39 ms a face; with the 46 MB model loaded
the helper takes about 40 MB more CMA and memory while RECOGNIZE is open,
all of it back after close; helper 6-7 % CPU on a replay at 10 frames a
second. Not measured: enrolment and recognition of a live face through the
camera (the gate ran at night with nobody at the unit), and how the score
behaves with light, distance and angle.

## SEGMENT and INSTANCES (claude/k230-vision-segmentation-4ee508; PR #129, in 0.4.0)

Two modes that colour the picture instead of boxing it. Both run a model of
their own in the helper, which paints the result into the preview it
already draws; the screen gains the two modes and one button.

- **SEGMENT** (ROAD): semantic segmentation, a class for every pixel, with
  PP-LiteSeg-T (STDC1) trained on Cityscapes - nineteen street classes
  (road, sidewalk, building, ... car, bus, bicycle). It is a street-scene
  model: indoors its classes mean little.
- **INSTANCES** (GENERAL): instance segmentation with YOLOv8n-seg at 320 -
  the eighty COCO classes, each object with a mask and a box. Each object
  is coloured by its track id and keeps the colour while it keeps the id
  (below); a white outline still parts two objects that touch.

**The view** is a selector of three: ORIGINAL (the camera's picture),
OVERLAY (the colours mixed half and half into it) and MASK (the colours
alone on black); it is stored as `seg.view` and is the same setting for
both modes. All three use one
geometry: the mask is laid over the picture through the preview's own
mapping (`vision_unmap_point`, then the upright turn), so it follows the
display's rotation, the camera's mount and the cover or contain fit.

Under the picture: the frame rate and timings, then what the helper says is
there - the three classes that take most of the picture and their share
(SEGMENT, which also shows them on the picture as a key with their
colours), or how many objects and of which classes (INSTANCES). A model
that cannot be opened or run is said ("Cannot segment: ..."); the picture
goes on without it.

**The models.** Neither is in the repository or in an image, and the
package installs neither: their licences are not settled (weights trained
on Cityscapes, whose terms are non-commercial; YOLOv8-seg, derived from
AGPL-3.0 work). A mode is offered only when its file is on the unit, put
there by hand on a bench unit:

| Mode | File the helper looks for | Override |
| --- | --- | --- |
| SEGMENT | `/usr/share/doors/vision/seg_pp_liteseg_t.kmodel` | `POCKETOS_VISION_SEG` |
| INSTANCES | `/usr/share/doors/vision/inst_yolov8n_seg.kmodel` | `POCKETOS_VISION_INST` |

The model is opened when its mode is chosen (`loading` first, as for the
other nets) and closed when the mode is left, so the other modes keep the
memory they had.

**SEGMENT's pipeline.** The upright picture is letterboxed into the
model's 512 x 256 input (scaled to fit with its shape kept, top-left, padded
right and below - the net's existing path). The kmodel gives logits at one
eighth of the input (19 x 32 x 64): nncase 2.11's quantized Resize computes
`asymmetric` where the graph asks for `half_pixel`, so the model was
converted without its last upsampling and that step is done on the CPU
(`vision_seg_upsample`), followed by an argmax per pixel
(`vision_seg_argmax`). Both loops are written for the vectoriser;
`core/pocketvision/vision_seg.c` is built `-O3`, on the K230 with the RVV
auto-vectorising flags (Makefile, `VISION_SEG_CFLAGS`).

**INSTANCES' pipeline.** The picture letterboxed as the detector's; the
head `[1][4 + 80 + 32][rows]` decoded and suppressed per class
(`vision_inst_decode`, at most 16 objects); each object's mask is its 32
coefficients times the prototypes `[1][32][80][80]`, positive inside its
box, written into one map at twice the prototypes' resolution
(`vision_inst_map`), the surer object keeping a cell two claim. The boxes
go out on an ordinary `det` line (not in ORIGINAL).

**INSTANCES' ids and colours** (claude/k230-instances-tracking-e9b8cb). The
boxes go through the tracker TRACK uses (`vision_track.c`, its matching
unchanged) by `vision_tracker_update_ids`, which also says for each of the
frame's detections the id of the track it went to: the one it matched, the
one it started, or the one it is a second box of; 0 when the tracker had no
room (or past its 32 detections). The mask map keeps the frame's own
indices, 0 to 15; beside it each index gets its object's colour,
`vision_inst_track_color(id, class)`: the class palette's twenty colours
taken seven apart by id, so ids handed out one after another (two cups) are
far apart on it and any twenty ids in a row are twenty colours. Id 0 is the
class's colour, as before. So:

- two objects of one class are two colours, and each keeps its colour while
  the tracker keeps its id, whatever order the detector lists them in;
- an object found again after a dropout (within the tracker's 15 frames)
  has its old id and colour; one gone longer comes back with a new id and
  its new colour. The limit is in frames, not seconds: about 0.6 s at 25 fps,
  about 1 s at the 13-17 fps INSTANCES ran at on unit B
  (`tests/vision_track_test.c` checks both sides of it);
- a new object is coloured from its first frame, by the id it will keep; its
  box says its id once the tracker confirms it (two sightings), as in TRACK
  (`#4 person 87%`, `#4 person` when crowded);
- a mask is drawn only for an object detected in that frame: a track
  coasting unseen keeps its box on screen for a moment, as in TRACK, but no
  colour.

Nothing else changed: the model, its decoding, suppression, the letterbox,
the map, the view's geometry and the outline are as they were; no buffer
and no allocation is added (a 16-entry id array on the stack). Host-tested
(`vision_track_test`, `vision_seg_test`, `vision_model_test`); not yet seen
on unit B.

**Unit B, 2026-11-11 and 12** (VERIFIED, by screenshots of the panel; camera
mounted at 90 degrees, 640 x 360 frames):

- SEGMENT runs at 7 to 8 frames a second (KPU 83-102 ms, CPU after it
  23-39 ms).
- The mask covers the whole picture in landscape and in portrait, and its
  boundaries follow the picture's.
- INSTANCES was tried by the owner on the unit and found good.

Limits, as built:

- **Portrait is coarse in SEGMENT.** A 360 x 640 upright picture fills only
  144 x 256 of the model's input; a landscape one 455 x 256. (A centred 2:1
  window, tried first, covered 28 % of a portrait picture; stretching the
  whole picture in squeezed it 3.5 to 1.)
- Not measured: the accuracy of either mode on real scenes, INSTANCES'
  frame rate, long runs.
- On a host the fake KPU emulates neither model, so the tests cover the
  pure code and the edges (offered or not, a model that fails) and nothing
  of what a model sees.

## LOOK (object identification): not done

Asked for last, and only on top of stable earlier work. It was not built,
for want of a model rather than of time: the pinned SDKs carry no
general-purpose classifier (nothing ImageNet-like) with a known source.
What they have is narrow - `flower_rec` (102 flowers), `veg_cls` (6
vegetables), and `recognition.kmodel` / `embedding.kmodel`, the feature
extractors of the canmv "self-learning" demo, which learns objects it is
shown and matches them later (a centre crop to 224 x 224, 512 values,
cosine against stored views, threshold 0.5). DETECT already names the 80
COCO classes. A "teach it an object, then it knows it" mode could be built
on RECOGNIZE's parts (the nets, unit vectors, a stored profile) with
`recognition.kmodel`, but it is a different feature from "what is this?",
it needs a decision on how taught objects are named on a unit without a
keyboard, and the model's licence is as open as the others' (item 11); it
is left for the owner to ask for.

## What it does

- **DETECT.** Opening the app starts the camera and loads the model. The
  live picture fills the width in portrait and the height in landscape, in
  the preview's own shape (640 x 360, turned upright as the unit is held).
  Every object the detector finds gets an outline, its class name and its
  confidence; the status line says the frame rate through the detector,
  the KPU's time per frame, the preprocessing and post-processing times,
  and the helper's CPU share and resident set. A second line says what is
  in view by class, the most boxes first (`In view: person 2, cup 1, chair
  1, laptop 1, +1 more`), or `Nothing it knows in view`.
- **CLASSES** (DETECT's button) opens a sheet over the picture with what the
  detector in force can name, and nothing else: R0's six on one page (with
  why there are no more, and whether GENERAL 80 is on the unit), or COCO's
  80 a supercategory a page (PEOPLE, VEHICLES, OUTDOOR, ANIMALS,
  ACCESSORIES, SPORTS, KITCHEN, FOOD, FURNITURE, ELECTRONICS, APPLIANCES,
  INDOOR; `<` `>` page round, DONE or Back closes). A detector with another
  class count is said as such. Vision never claims to recognise an arbitrary
  object, product or person: a box is one of these classes or nothing.
- **TRACK.** An object seen frame after frame keeps one id (`#7 person
  83%`). An id appears once the object has been seen twice, survives up to
  fifteen missed frames (about 0.6 s) coasting on the object's smoothed
  motion, and is never reused. A detection the overlap cannot match is
  still the same object when it is of the same size and within three
  quarters of a box-side of where the track expected it (a dropout, or a
  jump); a spurious single box never grabs one that way. At most 32
  objects are tracked at once; more are dropped, never queued.
- **COUNT.** LINE cycles the counting line through ACROSS (horizontal, at
  mid-height: counts DOWN and UP), DOWN (vertical, at mid-width: counts
  LEFT and RIGHT) and OFF. A confirmed track counts once when its centre
  has settled clearly on the other side - clearly is a dead band of a
  quarter of the box's smaller side (at least 4 px, at most a sixteenth
  of the frame's smaller side, so a person filling the picture can still
  cross), settled is two
  sightings in a row, so neither a wobble on the line nor a one-frame jump
  across it counts - in the direction it went, and counts again only when
  it really comes back. RESET zeroes the counts and forgets the tracks.
- **TRAFFIC.** MODE switches to a second mode that looks for traffic only
  - car, truck, bus, motorcycle, bicycle, person - counts it per class and
  in total (IN and OUT across the counting line), says on every box which
  way it has gone, and measures a speed for every track that crosses two
  speed lines a known distance apart. See "Traffic mode".
- **States said in words.** "Starting" while the camera and the model open;
  "Waiting for the picture"; "Waiting for the camera..." for a stalled
  stream; "Vision stopped" with the reason and TRY AGAIN; "No camera or
  detector" with the reason and CHECK AGAIN. Under the fake backend the
  header says SIMULATED.

## What it is not

No pose, recording, network or cloud. The lines are in a few
fixed places and the distance from a short list. The choices are stored
(above); the counts and speeds are not: they live as long as the screen
is open. No speed is ever inferred from how fast a box moves on the
picture.

## Traffic mode

MODE: TRAFFIC. What changes, all of it in the helper and the app's words:

- **Only traffic is tracked.** After suppression, detections whose class
  name is not one of `car`, `truck`, `bus`, `motorcycle`, `bicycle`,
  `person` are dropped before the tracker sees them, so a chair never
  takes a track slot or a count. The mapping is by the detector's class
  names (`vision_traffic_map_names`), not by COCO indices: another
  detector with the same names drops in.
- **A vehicle keeps its track when the detector changes its mind.** The
  tracker matches across a class group - car, truck and bus are one group,
  motorcycle and bicycle another, a person is only a person - and the
  track changes class only after three sightings of the other class in a
  row, so the label does not flicker.
- **Counts per class.** Every crossing of the counting line is counted for
  its traffic class and in total, in the direction it went: A to B (DOWN
  on ACROSS, LEFT on DOWN) is IN, the other way OUT. The counters show
  `IN (DOWN) 4` and `OUT (UP) 2`; the status shows `car 3  truck 1  bus 0
  moto 0  bike 0  person 2`.
- **Direction on the box.** Each confirmed box carries the way it has
  gone since it was first seen (`#7 car > 43%`: `<` `>` `^` `v` on the
  picture as the owner holds it), once the displacement is clearly more
  than jitter (half the box's smaller side, at least 16 px).
- **Speed between two lines.** SPEED cycles OFF, NARROW (two lines at 40 %
  and 60 % of the picture) and WIDE (25 % and 75 %), parallel to the
  counting line; DIST cycles the ground distance between them through 1,
  2, 5, 10, 15, 20, 30 and 50 m. A track that crosses line A and then
  line B (or B then A) in the same direction gets a speed: the distance
  over the time between the two crossings, from the helper's monotonic
  clock, `km/h = distance / seconds x 3.6` (kept as km/h x10, integer).
  The box then says `#7 car > 43.2 km/h`; the status says the current
  speed (while that track lives), the last, the highest and the mean.
- **What is refused, and counted as refused:** the same line crossed
  again before the other (it turned round), the two crossings in opposite
  directions, less than 100 ms between them (two boxes that swapped ids),
  more than 30 s (it stopped, or the id was replaced by a new track's), a
  track gone before the second line, a result above 300 km/h. A new id
  starts from nothing: it can never inherit the first crossing of the
  track it replaced.
- **Controls:** MODE, LINE, SPEED, DIST, RESET. RESET zeroes the counts
  and the speeds and forgets the tracks. Changing LINE, SPEED or DIST
  drops any measurement in progress and (for LINE) the counts.

Where it lives: `core/pocketvision/vision_traffic.c` (the class map, the
per-class counts, the speed slots - one per track, bounded by
`VISION_MAX_TRACKS` - and every refusal; pure C, integer, the clock fed
in, tested in `tests/vision_traffic_test.c`), used by the helper; the app
only carries the choices and the words (`vision_model.c`).

## Optional modes: COLOR, EDGE, TRACE

MODE cycles on past TRAFFIC. In these three the detector idles (the model
stays loaded; the KPU is not run) and the helper works on the preview
picture it has already drawn for the screen - in place, in the shared
memory slot, at the preview's own rate (at most ten a second) - before
saying `frame`. The core is `core/pocketvision/vision_pixels.c` and
`vision_swatch.c`: integer only, no allocation (static working rows bounded
by the widest and tallest picture a slot holds), tested on synthetic
pictures in `tests/vision_pixels_test.c` and `tests/vision_swatch_test.c`.

- **COLOR.** A square on the picture - an outline, its half side a
  sixteenth of the picture's smaller side (6 to 24 px; 22 px on the 360 px
  portrait picture) - is read with every preview, before anything is painted
  (`vision_swatch.c`). Each pixel is put in one category by integer HSV:
  **dark** (value under 48: black, or too little light to tell - never
  called black for sure), **grey** and **white** (saturation under 48;
  white from value 200), or red, orange, brown (a dark orange), yellow,
  green, cyan, blue, purple, pink. The category most of the square shares is
  the reading; under 55 % of the square it is **mixed**, and the two
  largest are named (`mixed: red 48% and white`). The swatch beside the
  square shows the mean of the winning category's pixels only, so a red
  patch in a white margin shows red, not pink; the name stands in the first
  counter (`RED`). A **bounded temporal filter** keeps it steady: a new name
  is taken only after 3 readings in a row agree (one odd frame never flips
  it), and the swatch is the mean of at most the last 8 readings of the name
  shown, started again when the name changes (red to blue never shows
  purple); `(settling)` says a name has just changed. A tap on the picture
  moves the square there (the filter starts again); a new picture size or
  another mode puts it back in the centre. **MATCH** takes the colour read
  as the target: every pixel within the tolerance (TOL: LOW 48, MED 96, HIGH
  160 - the sum of the three 8-bit channel differences) is painted green
  (magenta when the target is greenish), the share of the picture is the
  second line and counter (`MATCH 12.3%`), and the matches' centroid gets a
  small accent square; **CLEAR** stops it. The names are the camera's view
  under the light there is: no calibration, white balance or lighting
  correction of its own, and no claim of a colour measurement.
- **EDGE.** Sobel on the luma: the picture becomes its edge magnitude in
  grey (SOFT) or black and white above a threshold of 40 (HARD); the
  status says the share of strong edges. No contours: a picture of edges
  is what the mode is for.
- **TRACE (LINE TRACE).** One dark (LINE: DARK) or light line, followed up
  the picture from its bottom, as a line follower sees a tape on the floor
  in front of the unit. What changed from the first version, each for a
  weakness it had:
  - *A threshold that follows the light.* A pixel belongs to a line when it
    is clearly darker (lighter) than its own row's mean - by a quarter of
    the mean, at least 28 - instead of below a fixed grey of 64, which a
    grey tape on a grey floor or a dim room never reached.
  - *Candidates, not a centroid of everything.* Per row the runs of such
    pixels of a plausible width (from 1/80 to 60 % of the width, joined
    across gaps of two pixels) are candidates; a row with more than 8 is
    texture and holds none. The old centroid of every dark pixel in a row
    put the "line" between a tape and a shadow.
  - *One line followed.* A chain starts at any candidate of the lower half
    that no chain has passed through yet, from the bottom up (at first only
    the 3, then 32, lowest rows holding any: on unit A specks in the dark
    corners below the paper filled 50 such rows and a line in plain view was
    said lost; a run already on a chain starts none, so a line is followed
    once). A short fragment at a chain's bottom cut off by a gap - a speck it
    bridged from - is dropped. It climbs row by row to the
    candidate nearest where it was heading, across gaps of up to a
    sixteenth of the height. The longest chain wins; while a line was seen
    in the last 20 pictures, a chain starting where it was is kept if at
    least half as long, so a parallel decoy does not take over. It needs an
    eighth of the rows, and must be longer than twice its mean width: a
    squarish shadow or mat is a candidate, never the line (the first
    simulator captures of this branch showed a shadow taken for the line
    once the tape left the picture; this rule is the fix).
  - *Shown apart.* The candidates' edges are marked cyan on the picture, the
    line followed yellow along its centre, and the screen draws the fitted
    line over it as a row of accent dots from its top to its bottom row. The
    dots are a straight fit: on a curved line they show its overall lean,
    not its shape (the yellow marks do).
  - *Steady, and honest when gone.* The offset of the line's bottom from
    the middle - where the line itself is on its lowest eighth of rows, not
    the straight fit carried down (unit A: an S-shaped line read `LEFT 99%`
    from the fit at first) - (first counter `LEFT 12%` or `CENTRE`) and its lean (second
    counter `LEAN R 45%` or `STRAIGHT`; the status says `Following a dark
    line, 300 rows`) are averaged with the previous picture while the line
    stays (a jump of more than a sixth of the width is another line, taken
    as it is). A picture without the line says so at once: nothing is drawn
    as the line, the counters say `LOST` and how long (`1.4 s`), and the
    status warns `Line lost 1.4 s ago`. Before a line has been seen it says
    `No dark line found yet`, without a warning. LINE: DARK / LIGHT starts
    the following again.
  It reports a line on the picture, nothing more: no steering, no motor
  output and no claim about distance on the ground.
- **SHAPE is not implemented.** Circle, rectangle and triangle detection
  needs contours and polygon fitting, which is more than a pass over the
  picture; it is left for its own change.

The choices (mode, tolerance, soft/hard, dark/light) survive Try again
like the others; nothing is stored.

## The model

### R0 · Beta: the detector in the image (0.3.6)

From Doors 0.3.6 the image carries **R0**, the Doors project's own detector,
as an **experimental beta**:
`/usr/share/doors/vision/det-r0-traffic6-yolox-tiny-416.kmodel` (5,894,104
bytes, sha256 `94a20ac01692d9a7b6dfc7f1497c1024141fcef997ff055c219a03e105ded268`,
pinned in `tools/vision/r0-model.sha256`). It is a YOLOX-Tiny 416 trained by
the project from no pretrained weights on licence-filtered COCO 2017 and Open
Images V7 pictures (research branch `research/yolox-traffic-training`,
docs/vision/R0_TRAFFIC6_RESULTS.md there), and exported to the same
`[1, 84, 3549]` layout as the upstream YOLOX-Tiny below, so the decoder,
tracker and TRAFFIC's class map are unchanged.

- **Six classes:** car, truck, bus, motorcycle, bicycle and person. The
  other 74 COCO rows score about zero, so DETECT and TRACK box only these
  six, and TRAFFIC counts them (as car, truck, bus, moto, bike, person).
- **It is a beta, and it misses things.** R0 can miss vehicles, including
  cars in ordinary street scenes; small and distant vehicles are mostly not
  found, and cars and trucks are confused. It is not claimed to do better
  than the detectors Vision used before. Counts from TRACK and TRAFFIC are
  indications, not measurements.
- **Selected on a fresh installation.** With no settings file, or one
  without a `detector=` line, Vision starts the helper on R0. The MODEL
  button names it: **R0 · Beta** (U+00B7, in the product fonts), and
  DETECT's numbers start with the same name. With R0 the only detector on
  the unit, the button takes no tap: there is nothing else to choose.
- **On unit A** (bench A/B, docs/hardware/VISION_MODEL_AB_GATE.md, VERIFIED):
  KPU 55-68 ms per frame, about 12.5 fps, helper RSS about 7.3 MB.
- **Licence.** R0 is not covered by Doors' Apache-2.0 licence. Its status is
  in MODEL_LICENSES.md (OWNER-LICENSED - THIRD-PARTY QUESTIONS OPEN), and what it was
  trained with is credited in THIRD_PARTY_NOTICES.txt (`yolox`,
  `r0-training-data`).
- **How it gets into the image.** The kmodel is not in git.
  `apply_to_sdk.sh` takes it from `$POCKETOS_VISION_R0_KMODEL` and refuses
  any file whose sha256 is not the pinned one; the package checks the pin
  again when it installs it, and the image gate (`verify_image.sh`) refuses
  an image without exactly that file. `POCKETOS_VISION_R0_KMODEL=none` is
  for a userspace-only rebuild to deploy, never for an image.

**Models installed by hand are still used** as before: the upstream
YOLOX-Tiny file of the bench A/B (below) makes MODEL a choice again; READ,
FACE and RECOGNIZE appear when their files are there; and `yolov8n.kmodel`
stays the helper's own default. A stored choice whose file has gone opens the
one that is there and says so under the picture ("GENERAL 80 is not on this
unit. Using R0 · Beta.").

**DeskBuddy uses the same detector.** Its provider (`apps/deskbuddy_vision`)
names to `pos-vision` the detector Vision would open, by the same table and
pick (`vision_store_detector_path()`, `vision_store_detector_files()`,
`vision_detector_pick()` - R0 on every image from 0.3.6), and counts a box
as a person by its class name (docs/apps/DESKBUDDY.md, "Camera presence").
Before `feat/deskbuddy-camera-presence` it started the helper without
`--model`, which looked for `yolov8n.kmodel`, so a card without face models
could not see. `pos-vision probe` and `bench` still need `--model` to run R0.

### YOLOv8n, the helper's default (not shipped since 0.3.5)

**YOLOv8n, 320 x 320, quantized, as `yolov8n.kmodel` from the pinned
vendor SDK** (`vendor/T-Display-K230/k230_linux_sdk/buildroot-overlay/package/yolo/utils/yolov8n.kmodel`,
3,495,296 bytes, sha256 in the gate sheet once measured). Why this one and
not another:

- the SDK ships it compiled for exactly this runtime (nncase 2.11.0, the
  `libnncase` package the image already builds) and a Linux program that
  runs it on the KPU with AI2D preprocessing (`package/yolo`), so every step
  of the pipeline has a vendor reference on this platform;
- its input is `[1, 3, 320, 320]` uint8 and its output `[1, 84, 2100]`
  float - the YOLOv8 detection head for 320 x 320 (40² + 20² + 10² rows,
  4 box values and 80 COCO scores each), which is what `vision_decode.c`
  reads; the helper refuses a model of any other shape;
- the SDK also carries `yolov5n`, `yolo11n` and `yolo26n`; YOLOv8n is the
  one asked for, and the one whose head the decoder is written for.

**From Doors 0.3.5 neither the image nor this repository carries this
model.** Images 0.2.1 to 0.3.0 did, for internal use; from 0.3.6 Vision runs
R0 (above) instead. The helper reads it from
`/usr/share/doors/vision/yolov8n.kmodel` (override with
`$POCKETOS_VISION_MODEL` or `--model`). **When that file does not exist**
(and nothing names another with `--model`, as Vision does for R0) the
helper still opens the camera, says `ready` with the model `none` and no
classes, and offers only the modes that need no detector in its `caps`:
COLOR, EDGE and LINE TRACE, plus READ, FACE and RECOGNIZE when their own
models are there. It refuses `mode detect|track|traffic`. On a unit without R0 or the A/B file, the app starts in
the first mode offered (the owner's DETECT setting is kept for when the
model returns), leaves DETECT, TRACK and TRAFFIC out of the picker, and says
under the picture: "No detector model on this unit: DETECT, TRACK and
TRAFFIC are off". DeskBuddy, with neither the detector nor a face model,
reports that it cannot see ("NO VISION YET" in GUARD, "CAMERA UNAVAILABLE"
in BUDDY) instead of an empty desk. A
file that exists and does not open is still an error ("No camera or
detector", with the reason). `pos-vision probe` and `bench` still need the
file and exit 5 without it.

The `pocketos` package installs R0 and no other model, and refuses, after
every package has installed, any of the SDK's Ultralytics YOLO kmodels in the
target, by name or by the hashes in `tools/vision/refused-models.sha256`
(which also lists the bench A/B's upstream YOLOX-Tiny); it also refuses the
vendor `yolo` demo package. Up to 0.3.0 it copied the pinned
SDK's own file into the image. The pinned file's sha256 is in
`tools/vision/yolov8n.kmodel.sha256` (`0b4bcdd3…2004a09`). The model is
licensed differently from Doors: the vendor's `package/yolo` sources carry
Canaan's BSD-style header, but the kmodel is compiled from Ultralytics'
YOLOv8n weights, whose licence is AGPL-3.0, and the SDK names no terms for
the file (docs/LICENSING.md, item 10; MODEL_LICENSES.md).
Doors' own code (the decoder, tracker, counter, helper and app) contains
nothing of the model. `tools/vision/install-model.sh <unit ip>` copies a
model onto one bench unit by hand (`POCKETOS_VISION_MODEL_FILE` for another
one to try); it never touches an image, and a unit given the AGPL-labelled
file that way is an internal test unit (item 10).

The COCO class names are compiled in (`core/pocketvision/vision_labels.c`),
in the order the vendor's `coco_labels.txt` lists them, with COCO 2017's
twelve supercategories (which hold the 80 in runs of consecutive indices)
for CLASSES, and R0's six by index.

### GENERAL 80: the broad detector (feat/vision-general-colour-line)

R0 boxes six traffic classes. For everyday objects Vision already had a
better-supported answer than a new model framework: the bench A/B's upstream
YOLOX-Tiny 416 file (below), the same decoder, export layout and AI2D input
as R0, gated on unit A (VISION_MODEL_AB_GATE.md, PASS), scoring all 80 COCO
classes. This branch makes it the named general detector rather than adding
another: the MODEL button and the logs call it **GENERAL 80** (the settings
word stays `upstream`, so stored choices carry over), CLASSES lists its 80
classes, and `install-model.sh --general` puts exactly the gated file on a
bench unit. Nothing about its licence changed: weight licensing and
redistribution permission remain unresolved, so it is still **not packaged,
not committed, and refused in an image** (MODEL_LICENSES.md). The install by
hand is a test arrangement; it does not resolve the licensing question.

| | |
| --- | --- |
| Model | YOLOX-Tiny (depth 0.33, width 0.375), Megvii-BaseDetection/YOLOX, release `0.1.1rc0`, `yolox_tiny.pth` (the non-legacy Tiny; `yolox_tiny_32dot8.pth` is the legacy one) |
| Checkpoint | https://github.com/Megvii-BaseDetection/YOLOX/releases/download/0.1.1rc0/yolox_tiny.pth - 40,755,013 bytes, sha256 `9de513de589ac98bb92d3bca53b5af7b9acfa9b0bacb831f7999d0f7afaee8f0` (downloaded and checked 2026-10-26 against the 2026-10-04 record; VERIFIED). GitHub states no digest for the asset |
| Licences | **code**: Apache-2.0 (the repository's LICENSE, VERIFIED via the GitHub API). **weights**: no statement in the release notes, the release assets, the README, `docs/model_zoo.md` or `LICENSE`. Issue #1865 asks; on 2026-10-27 it still had only user comments and no maintainer answer (VERIFIED; MODEL_LICENSES.md, "GENERAL 80: the weight terms"). Weight licensing and redistribution permission remain unresolved; a question to the maintainers was posted on #1865 on 2026-10-27 (https://github.com/Megvii-BaseDetection/YOLOX/issues/1865#issuecomment-6433795915). Status meanwhile, as a precaution: UNKNOWN - DO NOT REDISTRIBUTE; EXTERNAL ONLY |
| Conversion | the 2026-10-04 detector evaluation (DOCUMENTED: its ONNX hash, calibration list and log are in that evaluation's archive, which is not in git and not on the current build host; the checkpoint-to-kmodel step was not re-verified). The same settings are in `tools/vision/training/convert.sh` and `export_onnx.py` on `research/yolox-traffic-training` (YOLOX at `6ddff48`, torch 2.1.2+cpu export, opset 11, decode in the graph) and nncase 2.11.0 with the `nncase-kpu` 2.11.0 plug-in: int16 activations, uint8 weights, NoClip calibration on 100 images |
| kmodel | `det-upstream-yolox-tiny-416.kmodel`, sha256 `8c304651b4c9115f112680f1abb8c604592902f92147368a716a0fb9390ee354` (pinned in `tools/vision/general-80-model.sha256` and listed in `refused-models.sha256`), 5,894,104 bytes as recorded by the evaluation |
| Input | u8 NCHW RGB `[1, 3, 416, 416]`, letterboxed top-left, pad 114 (AI2D), swapRB, mean 0, std 1 - ValTransform(legacy=False), as R0 |
| Output | f32 `[1, 84, 3549]` (52² + 26² + 13² rows): decoded `cx, cy, w, h` in input pixels, then `obj x cls` for 80 classes; `vision_decode.c` unchanged, threshold 0.35, class-aware NMS 0.65 |
| Labels | COCO 2017's 80, in `vision_labels.c`'s order (VERIFIED against R0's export record, which places its six at the same rows) |
| Compatibility evidence | not the file extension: the unit A A/B gate (2026-10-09, PASS: loaded and ran on the nncase 2.11 runtime, KPU 57-65 ms a frame on unit A, about 12.5 fps, the unchanged decoder, 0 bad tensors), and the evaluation's simulator-vs-float check |

**Reproducing it** (needs the research branch's conversion environment -
PyTorch, YOLOX at `6ddff48` and nncase 2.11.0 - which is not installed on
this branch's build host and was not run for it): fetch the checkpoint above
and check its sha256; export and compile with `convert.sh` as R0's section 9
describes; compare the kmodel's sha256 with the pin (the compile is
deterministic for a fixed calibration list; a different list gives a
different file, which `install-model.sh --general` refuses); then
`tools/vision/install-model.sh --general <file> <unit ip>`. Without the file
on the unit, nothing changes: MODEL names R0 and takes no tap, and CLASSES
says the unit has no 80-class detector.

**Not run here**: no real inference of either kmodel on a picture. The host
has neither the KPU nor the nncase simulator, and installing it was out of
scope; every detector check on this branch is the fake detector
(`vision_kpu_fake.c`) or the decoder on built tensors. The camera and KPU
checks are in docs/hardware/VISION_GENERAL_COLOUR_TRACE_HANDOFF.md.

### GENERAL 365: Objects365 detector (claude/general-365-vision-detector; PR #132, in 0.4.0)

A third, optional detector beside R0 and GENERAL 80: PP-YOLOE+ s trained on
Objects365 (365 classes), compiled at 320 x 320, a8w8. It names much of what
GENERAL 80 cannot (helmets, hats, bags, street lights, traffic signs) but finds
fewer small, distant cars, so it is **not a replacement** for GENERAL 80 or for
R0 in TRAFFIC. Research and unit B validation (2026-11-13, outside git):
`C:\K230-artifacts\vision-model-research\REPORT.md` and `hw/HW_VALIDATION.md`.
Its licence is no better settled than GENERAL 80's (weights: no statement;
Objects365: no licence stated; the backbone was ImageNet-initialised), so it is
**not packaged, not committed, and refused in an image** by name and by hash.

| | |
| --- | --- |
| kmodel | `det-general365-ppyoloe-s-320.kmodel`, the research's `det320_a8w8.kmodel`, sha256 `0346b40c550684745de0e4b4f638af88ee28affdefc19493e6cb39c0ad5396fd`, 10,237,024 bytes (pinned in `tools/vision/general-365-model.sha256`, listed in `refused-models.sha256`) |
| Install | `tools/vision/install-model.sh --general365 <file> <unit ip>` (refuses any other bytes); override `$POCKETOS_VISION_MODEL_GENERAL365` |
| Input | u8 NCHW RGB `[1, 3, 320, 320]`, compiled with swapRB off and the 0..1 scaling folded in (REPORT.md); the ISP's BG3P planes are R, G, B (pocketcam.h, VERIFIED), so the frame goes in as for R0 with no swap. Trained on stretched input; Doors' existing letterbox (top-left, pad 114) was compared on unit B and kept: 117 vs 118 of 147 reference boxes, fewer false boxes (HW_VALIDATION.md, MEASURED) |
| Output | two f32 tensors, the graph cut before its last Concat: `boxes_xyxy [1, 2100, 4]` (corners in input pixels) and `scores [1, 365, 2100]` (sigmoid). The nncase backend transposes the boxes into the usual `[1, 4 + 365, 2100]` layout and flags them as corners (`vision_kpu_info.xyxy`); `vision_decode.c` turns corners into a box and applies the same checks, threshold, NMS and tracking as for the other detectors |
| Labels | Objects365's 365 in PaddleDetection's order, `vision_label_o365()` in `vision_labels.c`: lower case, hyphen-joined, slash pairs cut to one word, the list's misspellings corrected. A detector reporting 365 classes is named from this list (`vision_label_for`), anything else from COCO's; INSTANCES keeps COCO's |
| TRAFFIC | by name as before: car, truck, bus, motorcycle, bicycle and person are found. Objects365's `suv`, `van`, `pickup-truck`, `sports-car` and the like are **not** counted (not mapped on purpose; R0 stays TRAFFIC's default) |
| Measured on unit B | Harness (research): KPU 30.5 ms, ~24 fps in a loop, device == simulator on 16 images. In Vision (2026-11-13, PR #132, live camera): DETECT 15-18 fps, TRACK 17 fps, TRAFFIC 19 fps, KPU 30-35 ms, post 9-11 ms, 0 bad tensors; CMA back to idle (about 401-410 MB free) after closing and after MODEL switches |

MODEL now goes round the detector files on the unit in the order R0,
GENERAL 80, GENERAL 365, skipping missing ones; it takes taps when any other
file is there. A failure to load goes back to the first other file present
(R0 first). The choice is stored as `detector=general365` in `settings.v1`
(an older shell reading it keeps its default, R0). CLASSES lists the 365 in
25 pages of 15. `LOADING 365` while it opens.

### ANIMALS 7: DOORS' own animal detector (claude/animals7-r1-vision-app)

A fourth, optional detector: DOORS' own YOLOX-Tiny 416 trained from scratch on
seven animals, for pointing a unit out of a window - **cat, dog, deer, hare,
fox, bird, squirrel**, in that order. Persons are background, not a class.
Training, data and results: docs/vision/ANIMALS7_R1_RESULTS.md (branch
research/animals7-mac); the files are the GitHub pre-release `animals7-r1`
(`gh release download animals7-r1 --repo KrakenSaten/K230 -p 'model.*'`).
Its licence is not decided and its Open Images pictures need per-image
attribution, so it is **not packaged, not committed, and refused in an
image** by name and by hash, as GENERAL 80 and 365 are (MODEL_LICENSES.md).

| | |
| --- | --- |
| kmodel | `det-animals7-yolox-tiny-416.kmodel`, the release's `model.kmodel`, sha256 `8cc8a3a99c3382506beafb7c476c26525a6fc970eacac2136d3eaae892187a5a`, 5,862,928 bytes (pinned in `tools/vision/animals7-model.sha256`, listed in `refused-models.sha256`) |
| Class names | `det-animals7-yolox-tiny-416.labels` beside it, from `tools/vision/animals7.labels` (the order of `model.onnx.json` "classes"). Without it the helper refuses the model (below) |
| Install | `tools/vision/install-model.sh --animals7 <model.kmodel> <unit ip>` (refuses any other bytes; copies the model and its names, nothing else is touched); override `$POCKETOS_VISION_MODEL_ANIMALS7` (the names are then read beside the override) |
| Input | u8 NCHW RGB `[1, 3, 416, 416]`, letterboxed top-left, pad 114, swapRB, mean 0, std 1 - R0's compile options (`model.kmodel.json`), so Vision's existing letterbox and the ISP's R, G, B planes feed it as they feed R0 (code read; the planes' order is VERIFIED on unit B, pocketcam.h) |
| Output | one f32 tensor `[1, 11, 3549]`: `cx, cy, w, h` in input pixels, then 7 scores (`obj * cls`, 0..1). The nncase backend takes any class count up to `VISION_MAX_CLASSES` (384) from the shape (`classes = shape[1] - 4`, `rows` checked against `vision_decode_rows(416, 416)` = 3549), and `vision_decode.c` reads `4 + classes` features of any count |
| TRAFFIC | not offered: none of its classes is a traffic class, so the helper leaves `traffic` out of `caps` (and refuses `mode traffic`) |
| Simulator (nncase 2.11.0) | box cosine >= 0.9998, max score error <= 0.023 vs float on 5 pictures (ANIMALS7_R1_RESULTS.md). DOORS' own decoder and names on the release's outputs (2026-12-05, host, `tools/vision/training/decoder_check/check_release.py` on branch claude/animals7-decoder-check): 10 COCO128 pictures, every ONNX and simulator tensor `[1, 11, 3549]` accepted with 0 bad rows, float and simulator boxes the same; cats, dogs and birds named as such, one cat called `hare` (62 %), and in a picture of people and a dog no dog but a `bird` (52 %); the largest simulator-vs-float score error 0.154 (a flock of birds). COCO128 is COCO train2017, possibly in the model's training data: a decoder check, not an accuracy figure |
| On unit A (2026-12-05, docs/hardware/ANIMALS7_UNIT_GATE.md) | loads (`classes 7 rows 3549`, names from its `.labels`); KPU 46 ms median, 49 ms p95 over 240 live frames; bench 19.4 fps, the app 16.9-17.0 fps; helper RSS about 5.6 MB; the same names as the simulator on 10 pictures. A dark object in the room was called `dog` at 40-50 %: the window test (not run) decides the threshold |

MODEL goes round the files on the unit in the order R0, GENERAL 80,
GENERAL 365, ANIMALS 7; the choice is stored as `detector=animals7` (an older
shell reading it keeps its default, R0). `LOADING ANIMALS` while it opens.
CLASSES lists its seven on one page ("ITS OWN LIST"); "In view" names them.

#### A model's own class names (`.labels`)

`vision_label_for()` knows two compiled lists, COCO's 80 and Objects365's
365, and used to name any other count from COCO's - a 7-class model's
class 0 would have been called `person`. A detector of its own classes now
brings its names in a text file beside it (`vision_labels.h`):

- the path is the model's with `.kmodel` replaced by `.labels`
  (`/usr/share/doors/vision/det-animals7-yolox-tiny-416.labels`);
- one name per line in the order of the model's scores; blank lines and
  lines starting with `#` are not names; a name is 1-20 characters of
  `a-z`, `0-9` and `-` (one protocol word: never NULL, never longer than
  20, no spaces, as `vision_label()`); no name twice; at most 64 names and
  4096 bytes;
- the helper (`open_model`) reads it for every detector it opens -
  session, `probe` and `bench`. A sidecar must name exactly the model's
  classes; without one, a model of 80 classes is named from COCO and one
  of 365 from Objects365; **any other model is refused** (`nomodel no class
  names for a model of 7 classes (no .labels file)`, `nomodel labels: 2
  names for a model of 7 classes`, `nomodel labels: line 2: only a-z, 0-9
  and - in a name`), so a box is never named from a list it was not
  trained on;
- the app reads the same file for the A/B detector it starts
  (`vision_store_detector_labels`, the app's one file reader) and names
  boxes, CLASSES and "In view" from it when it names exactly the classes
  `ready` says. INSTANCES keeps COCO's names (its own model). The
  companion's label array is rebuilt when the names change;
- TRAFFIC maps the detector's classes by name as before
  (`vision_traffic_map_names`), from the same list.

R0, GENERAL 80, GENERAL 365 and yolov8n have no sidecar and behave exactly
as before.

#### Trying a detector by hand (the helper alone)

`pos-vision` opens `--model FILE`, else `$POCKETOS_VISION_MODEL`, else
`/usr/share/doors/vision/yolov8n.kmodel`; the app instead starts it with
`--model` on the A/B file it chose. To try a model without touching any file
Vision or the image uses:

```sh
tools/vision/install-model.sh --as my-detector /path/to/my-detector.kmodel <unit ip>
#   copies it as /usr/share/doors/vision/my-detector.kmodel and, when
#   /path/to/my-detector.labels exists, that as my-detector.labels; refuses
#   yolov8n, det-* and the other names Vision uses
# on the unit (stop Vision first: one camera opener):
pos-vision probe --model /usr/share/doors/vision/my-detector.kmodel
pos-vision bench 200 --model /usr/share/doors/vision/my-detector.kmodel --turn 180
```

`probe` prints `model ... input 416x416 classes 7 rows 3549` and where the
names come from (`labels /usr/share/doors/vision/....labels: cat dog ...`).
`bench` prints per-frame boxes by name and, at the end, the median, p95,
minimum and maximum of the KPU run (`infer`), the preprocessing (`pre`)
and the whole frame end to end, the frame rate and the peak RSS.
`--conf PM` (50-950) replaces Vision's threshold (350 per mille) for that
run only, to list what a lower one would add (the window test protocol,
docs/hardware/ANIMALS7_UNIT_GATE.md).

### Detector A/B on a bench unit (feat/vision-model-switch)

A practical comparison on hardware. From 0.3.6 the image carries the R0 file
(above); the upstream file is never in an image (it is on the refused-hash
list) and is given to a bench unit by hand. Neither is in this repository.
When a unit has either of

| File in `/usr/share/doors/vision/` | Override | What it is | sha256 (VERIFIED) |
|---|---|---|---|
| `det-r0-traffic6-yolox-tiny-416.kmodel` | `$POCKETOS_VISION_MODEL_R0` | DOORS' R0 YOLOX-Tiny 416 (traffic6), research branch `research/yolox-traffic-training`, docs/vision/R0_TRAFFIC6_RESULTS.md section 9 | `94a20ac01692d9a7b6dfc7f1497c1024141fcef997ff055c219a03e105ded268` |
| `det-upstream-yolox-tiny-416.kmodel` | `$POCKETOS_VISION_MODEL_UPSTREAM` | upstream YOLOX-Tiny 416, the 2026-10-04 detector evaluation's `yolox_tiny_416_a16` | `8c304651b4c9115f112680f1abb8c604592902f92147368a716a0fb9390ee354` |
| `det-general365-ppyoloe-s-320.kmodel` | `$POCKETOS_VISION_MODEL_GENERAL365` | PP-YOLOE+ s Objects365 320 a8w8 (GENERAL 365, above) | `0346b40c550684745de0e4b4f638af88ee28affdefc19493e6cb39c0ad5396fd` |
| `det-animals7-yolox-tiny-416.kmodel` (+ `.labels`) | `$POCKETOS_VISION_MODEL_ANIMALS7` | DOORS' animals7 R1 YOLOX-Tiny 416, 7 classes (ANIMALS 7, above) | `8cc8a3a99c3382506beafb7c476c26525a6fc970eacac2136d3eaae892187a5a` |

DETECT, TRACK and TRAFFIC get a last button, MODEL, naming the detector in
force (`R0 · Beta`, `GENERAL 80` - `UPSTREAM` before this branch; `LOADING R0` or `LOADING GENERAL` while one
opens; up to the 0.3.6 work it read `MODEL: R0`, which did not fit a
landscape button once R0 was named a beta), and DETECT's numbers start with
its name. The button takes a tap only when the other file is on the unit
too. A tap asks for the other one: Vision
ends the helper (the old detector and the KPU pool go with it) and starts it
again with `--model` on the other file, so only one detector is ever loaded
and the tracks and counts start again. The new detector is in force, and
stored (`detector=r0|upstream` in `settings.v1`; a file without the key is
R0 from 0.3.6, UPSTREAM before), only once the helper says `ready` with it. A file that is missing,
or that the helper cannot open (`nomodel`), or a helper that dies opening it,
brings the previous detector back and says under the picture why, for ten
seconds; with no other file to go back to, Vision stops with the reason and
TRY AGAIN. Without either file (a 0.3.5 card, or an image built without R0)
there is no MODEL button, and the helper opens its own default as before. The helper itself is unchanged.

Both files are drop-ins for the decoder, checked against their export
records rather than assumed from the family name: the same YOLOX-to-YOLOv8
export wrapper (decoded `cx, cy, w, h` in input pixels, then `obj * cls`
scores, `[1, 84, 3549]` = 52² + 26² + 13² rows), the same compile options
(nncase 2.11.0, u8 NCHW RGB 416 x 416 letterboxed top-left with 114, swapRB,
mean 0, std 1, int16 activations, uint8 weights), and the 80 COCO rows in
`vision_labels.c`'s order. Upstream scores all 80; R0's six trained classes
sit at COCO rows 2, 7, 5, 3, 1, 0 (car, truck, bus, motorcycle, bicycle,
person) and the other 74 rows score about 1e-13, so TRAFFIC's by-name class
map is the same for both.

Unit A gate, 2026-10-09: PASS (docs/hardware/VISION_MODEL_AB_GATE.md).

## The camera and KPU pipeline

Everything below runs in the helper process, `pos-vision`, once per frame,
synchronously, in this order:

| Step | Where | What |
| --- | --- | --- |
| Capture | `core/pocketcam/pocketcam_v4l2.c` (Camera's backend, one new config key) | `/dev/video2`, the ISP's self path, 640 x 360, **planar `BG3P`** (`fmt=bg3p`): the format the vendor's KPU demos read, three 8-bit planes AI2D takes as they are - R, G, B in memory despite the driver's name (VERIFIED on unit B). Camera itself keeps NV16. |
| Upright | `vision_geom.c` (`vision_turn_planes`, `vision_box_unturn`), `pos_vision.c` | the camera is mounted turned (90 degrees), so the sensor frame shows the scene sideways (portrait) or upside down (landscape, screen up). The frame is turned clockwise by the preview's own turn (`pocketcam_view_rotation` of the mount and the display's rotation from `view`) into a buffer, so the detector sees the scene upright as the screen shows it, and the decoded boxes are turned back into frame pixels before suppression, so tracks, lines, counts and `det` boxes are unchanged. Measured on unit A's window scene (2026-09-29): the same frame found 0 of 7 parked cars as taken (upside down) and 7 of 7 at 59-73 % upright; the turn costs 2.4 ms in landscape and 4.6 ms in portrait, inference and frame rate unchanged. |
| Into AI2D memory | `vision_kpu_nncase.cpp` | the (upright) frame is copied (691 KB) into a tensor from the runtime's shared pool and written back from the cache. A V4L2 buffer cannot be handed to AI2D directly: the runtime needs a physical address it does not have for an MMAP buffer. With the turn this is the second copy of a frame in the pipeline (the vendor's demo makes one, of a 2.7 MB frame). |
| Preprocess | AI2D, hardware | resize into the top-left of 320 x 320 keeping the aspect (0.5 x: 320 x 180), pad the rest with 114 - the vendor's `padding_resize_one_side_set`. |
| Infer | KPU, through the nncase interpreter | one run; the first output mapped and its 2100 x 84 floats copied out. |
| Decode | `vision_decode.c` | per row: the best class score, the threshold (0.35), the box centre and size back through the letterbox ratio, clipped to the frame; NaN, infinities, empty and absurd boxes skipped and counted; a tensor of the wrong shape refused before a value is read. At most 256 candidates, the best kept. |
| Suppress | `vision_nms.c` | class-aware greedy NMS at IoU 0.65 (the vendor's default), at most 32 detections. |
| Nested | `vision_nms.c` | a box at least 85 % inside a larger box of its class is the same object seen twice (a partial box beside the whole one) and is dropped; unit B counted a walker twice without this. |
| Filter | `vision_traffic.c` | in TRAFFIC mode only: detections of a class with no traffic name are dropped here. |
| Track | `vision_track.c` | greedy IoU matching (0.2) against each track's prediction (last box + smoothed motion), same class or same group, and an area within 2x of the track's (3x after a dropout: a box that suddenly spans half the picture is another object, or a merge); then a distance pass for confirmed tracks the overlap lost (same size, within 3/4 of a box side); new ids for the unmatched; coasting with decaying motion, expiry after 15 misses; confirmation after 2 sightings; 32 tracks at most. Frame pixels throughout. |
| Count | `vision_line.c` | the lines, chosen on the picture, unmapped into frame pixels (`vision_geom.c`) and checked against every seen track's centre, with the dead band and the two-sighting settle; crossings reported by id. |
| Traffic | `vision_traffic.c` | the count line's crossings per class; the speed lines' crossings timed per track. |
| Say | `pocketvision_proto.h` | one `det` line per frame with every shown track mapped into picture pixels (`vision_geom.c`, the same turn, mirror and cover-fit the converter draws with), its direction and speed; `count` and `traffic` when they change; `stats` once a second. |
| Preview | `core/pocketcam/pocketcam_convert.c` | at most every 100 ms, the frame turned and scaled to RGB565 at the picture's size into shared memory, as Camera does. |

Frames that arrive while a frame is being processed wait in the driver's
four buffers or are dropped by it; the helper never queues them, so it
never falls behind. The frame rate through the detector is therefore
1 / (copy + AI2D + KPU + decode + track), whatever the sensor does.

The stream is Camera's: opened the same way, closed and reopened rather
than restarted (the lock-up of CAMERA_GATE.md), never touched by the app.
Whether the ISP's self path delivers `BG3P` at 640 x 360 - the vendor asks
it for 1280 x 720 - is UNKNOWN until unit A; `--config` (or
`$POCKETOS_VISION_CAMERA_CONFIG`) can name another node, size or format
without a rebuild, and `pos-vision probe` says what it got.

## Architecture

One helper per screen, as Camera (ADR-006): the app never opens the camera
or the detector; `pos-vision` does, for exactly as long as the Vision
screen is open, and leaves with the shell (PR_SET_PDEATHSIG). Camera's
helper and Vision's are never alive together - each lives only while its
own screen is - so the sensor has one owner at a time, and the driver
refuses a second opener anyway (EBUSY at REQBUFS, CAMERA_PLATFORM_RESEARCH.md
U8). Vision is the "second user" ADR-006 names as a trigger to revisit
`camerad`, but not a concurrent one; the decision stands as written.

| Part | Where | Role |
| --- | --- | --- |
| `vision_app.c` | apps/vision | the screen (LVGL): the picture, 24 outline objects made once and moved, the line, the counters, LINE / RESET / TRY AGAIN; polls the session every 33 ms |
| `vision_model.c` | apps/vision | the state machine and every word on the screen; pure C |
| `vision_layout.c` | apps/vision | the two shapes; pure arithmetic |
| `vision_session.c` | apps/vision | starts `pos-vision`, the shared memory, the line protocol, the watchdog (hello 3 s, open 15 s, silence 4 s, reply 3 s, 15 s from a `loading`), the leave (3 s grace, longer while a model loads); pure C |
| `pocketvision.h` | core/pocketvision | the types and every bound |
| `vision_decode.c`, `vision_nms.c`, `vision_track.c`, `vision_line.c`, `vision_geom.c`, `vision_labels.c` | core/pocketvision | the pipeline after the detector: plain C, no allocation, no clock, no I/O, integer but for the tensor's floats |
| `vision_kpu.h` | core/pocketvision | the detector's C interface |
| `vision_kpu_nncase.cpp` | core/pocketvision | the KPU through nncase and AI2D: the only C++ in the Vision path and the only file in Doors that includes an nncase header |
| `vision_kpu_fake.c` | core/pocketvision | the host stand-in: a tensor of the detector's shape from a script of boxes |
| `pocketvision_proto.h` | core/pocketvision | the helper protocol (Camera's transport and shared memory, Vision's lines) |
| `pos_vision.c` | tools/vision | `pos-vision session`, `probe` and `bench` |

`pos-vision bench` also lists every vehicle candidate from 0.10 with its
size in frame and model pixels and whether the threshold takes it, and
ends with a tally. `--turn R` turns the frame upright as the session does
(bench has no screen to take the rotation from: landscape with the screen
up is 180, portrait 90); `--save FILE.ppm` writes frame 60 - once the auto
exposure has settled - with that frame's vehicle boxes drawn in (green at
the threshold, red below), `--save-every N` one more every N frames;
`--image FILE.ppm` feeds a saved picture to the detector instead of the
camera, so one scene can be compared as taken and changed.

Pictures travel as Camera's do: a sealed memfd of four 1024 x 1024 RGB565
slots, the helper writing a slot it owns, the app copying the newest one
out and releasing it in the same timer tick. Boxes travel as text, in
picture pixels, so the app draws them with no geometry of its own.

### The protocol

`core/pocketvision/pocketvision_proto.h` is the reference (version 3 from
feat/vision-general-colour-line: `swatch` and `probe` are new, `trace` carries
six more fields; the app and the helper ship together and the session refuses
another version). Commands: `view w h rotation [contain]`, `start`, `stop`, `release slot`,
`mode detect|track|traffic|color|edge|trace|segment|instances`,
`seg original|overlay|mask`, `line x0 y0 x1 y1` (per-mille of
the view) or `line off`, `speed ax0 ay0 ax1 ay1 bx0 by0 bx1 by1` or
`speed off`, `distance cm`, `range near|normal|far`, `color r g b` or `color off`, `sample x y`,
`probe x y` or `probe centre`, `tol n`, `edge threshold`, `trace dark|light`, `reset`, `quit`. Events:
`swatch r g b name first second share_pm steady x y half`,
`color r g b matched_pm cx cy`, `edge strong_pm`,
`trace found offset_pm slope_pm rows x0 y0 x1 y1 lost_ms candidates` (the
pixel modes, with every preview), `hello`,
`ready camera pw ph simulated model in_w in_h classes`, `caps mode...`, `nodevice`,
`nomodel`, `error what text`, `frame slot seq w h`,
`det seq n id:cls:conf:x:y:w:h:dir:kmh10...` (seq is the camera buffer's
sequence, which stays 0 on the K230: a client tells reports apart by its own
count of parsed lines, as `vision_session` does; dir 0 none, 1 left, 2
right, 3 up, 4 down on the picture; kmh10 the speed measured on that
track or 0), `count ab ba`,
`traffic ab ba cur last max mean n rejected c0ab:c0ba ... c5ab:c5ba`,
`recent window_s crossed ab ba c0 .. c5 speeds mean_kmh10 saturated`,
`stats fps_x10 infer_ms pre_ms post_ms cpu_pct rss_kb bad dropped`,
`seginfo text`, `segfail text` (SEGMENT and INSTANCES: what is in the
picture, or why the model cannot run), `malformed n`, `stall ms`,
`stopped`, `lost`, `loading what`, `bye`. The segmentation words came
without a new version: a peer that does not know them ignores them.

`loading` comes before each model the helper opens while it runs (READ's
two nets, FACE's, RECOGNIZE's embedding - seconds for a large kmodel,
with nothing said meanwhile): the session moves its silence and reply
deadlines to `VISION_LOAD_MS` (15 s) from it, so a slow load is not taken
for a hung helper. `bye` comes last, after the camera, the nets and the
detector are closed and the KPU's CMA pool is given back. A leave
(`vision_session_abandon`: `quit` and SIGTERM, which the helper takes
between frames) waits `VISION_LEAVE_GRACE_MS` (3 s) for the helper to go,
and while a model is loading until that load's deadline and the grace
after it; only then is it SIGKILLed - a helper killed mid-load or
mid-close can leave the pool allocated until a reboot. The wait ends as
soon as the helper has gone, so an ordinary close costs what the helper
takes (reported as `bye`, `exited` or `killed`).

A `view` that moves the count or speed lines among the tracks - a turn of
the display, another picture size - makes every track learn its side of
the moved lines afresh and drops the speeds being timed: a car parked on
one side of the line and shown on the other after a turn is not a
crossing. The counts so far stay.

### Malformed model output

A tensor that is not `[1, 4 + classes, rows]` for the model's declared
input is refused before a value is read; one whose values are not numbers
is read row by row, each bad row skipped and counted. A frame where more
than half the rows are bad is said as `malformed` and otherwise ignored;
ten such frames in a row end the session with `error model ...` and exit
5, which the screen shows as "The detector stopped making sense" with TRY
AGAIN. A model of the wrong shape never opens (`nomodel`).

## Bounds

| What | Bound |
| --- | --- |
| Candidates after decode | 256, the best kept |
| Detections after NMS | 32 |
| Tracks | 32; extra detections dropped and counted |
| Line states per track | 3 (the count line, speed lines A and B) |
| Speed measurements in flight | 32 slots, one per track; a crossing with no slot is refused |
| Boxes on one `det` line, and outline objects on screen | 24 |
| Protocol line | 2048 bytes (24 boxes of at most 52 characters) |
| Preview slots | 3 + 1 unused, 2 MiB each (Camera's) |
| Model input | 4096 px a side (a corrupt tensor cannot make a larger box) |
| A model's own class names (`.labels`) | 64 names of at most 20 characters, 4096 bytes read |

Nothing is allocated per frame anywhere in the helper or the app after
open; the fake detector allocates its tensor once.

## The fake detector

`--kpu SCRIPT` (or `POCKETOS_VISION_KPU_SCRIPT`), comma-separated, on the
host build only (the device build links nncase and has no fake):

| Key | Effect |
| --- | --- |
| `in=WxH`, `classes=N` | the pretend model (default 320 x 320, 80) |
| `box=CLS:CONF:X:Y:W:H[:DX:DY]` | a detection in frame pixels, per-mille confidence, moved by (DX, DY) a frame; up to 16 |
| `dup=N` | every box N more times, shifted a pixel (suppression's work) |
| `until=N` | an empty scene after frame N |
| `malformed_at=N`, `bad_from=N` | NaN on frame N, or on every frame from N |
| `shape_at=N` | frame N claims the wrong shape |
| `fail_at=N` | frame N's run fails |
| `delay=MS` | pretend inference time |

The camera fake is Camera's (`docs/apps/CAMERA.md`), with one new key,
`format=bg3p`.

## Layout

DS §38 (Amendment V, PROPOSED). Fullscreen (NONE chrome).
`apps/vision/vision_layout.c`, pure arithmetic on the body.

Tall: the picture across the width in the turned preview's shape (9:16),
then the status, then at the foot the mode switcher (160 px) with the
mode's buttons beside it. One or two buttons, or SEGMENT's three-part
selector, share the switcher's row; three or four buttons with names of
their own (TRACK) get rows under a switcher as wide as the screen.

Wide: the picture at the full height (16:9) on the left; on the right a
column of at least 240 px with the mode switcher at its head, the status
under it (a line more than upright: the column is narrow) and the mode's
buttons at its foot, two across, the selector's three in one row where
each still gets 100 px.

The counters are chips on the picture's top corners and SEGMENT's key a
strip along its foot (`vision_app.c`), so they take no room of their own.
TRY AGAIN takes the first button's place, alone. Only existing roles: a
slab behind the picture, the §9 focus ring as the box outline, captions on
slabs as the box tags and the key, `POS_STYLE_VALUE` on slabs for the
chips, §7 buttons (the disabled one for a mode that cannot be chosen).

## Tests

Host only; none needs unit A. `make vision-test` runs them all,
`make vision-san-test` again under ASan and UBSan.

- `tests/vision_labels_test.c` (38 checks): a model's own class names -
  the sidecar's path; one safe name per line, CRLF, comments and blank
  lines; too long, a space, upper case, a colon, a tab, a NUL, a name
  twice, no names, 65 names and an oversized file refused with the line
  named; which list names a model (its sidecar of the same count, COCO
  for 80 and Objects365 for 365 without one, refused otherwise); every
  name handed out one word of at most 20; ANIMALS 7 maps onto no traffic
  class; the committed `tools/vision/animals7.labels` parses in the
  release's order.
- `tests/vision_decode_test.c` (31 checks): the head's row count; a
  tensor built the way the head lays it out decodes to the boxes put in,
  letterbox undone, clipped at the edges; the wrong shape, the wrong size,
  NaN, infinities, empty and absurd boxes, impossible scores; a tensor of
  NaN; the candidate bound keeping the best; NMS merging, ordering, class
  separation and bounds; IoU.
- `tests/vision_track_test.c` (67 checks): one id across frames and across
  motion, a jump across the frame is a new object, another class is a new
  object, expiry after exactly `VISION_TRACK_MAX_MISSES`, ids never
  reused, the list bounded with drops counted; a five-frame dropout and
  an object that stopped while unseen keep their id; reacquisition by
  distance and its limits (size, radius, confirmed only); a new object
  after an expired track; the class groups and the three-sighting vote;
  the line's sides and the box-scaled dead band; a crossing counted once
  in its direction, the way back counted the other way, a touch, a wobble
  and a one-frame jitter never counted, an unconfirmed or newborn track
  never counted, two objects opposite ways and three the same way, a
  prediction across the line not a crossing and the object found again
  beyond it counted once, an expired track and a newcomer beyond the
  line one count, left/right and up/down on both line orientations, two
  lines with independent states, forgetting, a disabled line.
- `tests/vision_pixels_test.c` (26 checks): RGB565 both ways and the
  luma; a colour sampled, its matches painted and located under a tight
  and a wide tolerance, a green target painted magenta, no match, the
  tolerance's ceiling; a vertical and a horizontal step edge found on
  their rows and columns alone, grey and thresholded, a flat picture
  edgeless; pictures too small or too wide refused. LINE TRACE (51 checks
  in all, feat/vision-general-colour-line): a leaning dark line followed on
  every row with its lean, its bottom's offset and its fitted ends, the
  line yellow and its edges cyan; a straight light one; a grey line on a
  grey floor found by its contrast; a blank and an all-dark picture, a short
  dash at the bottom (a candidate, not a line), a line in the upper half
  only, stripes (texture); a gap crossed; the line chosen over a shorter
  blob beside it. Over pictures with a state: a small move smoothed and
  settling, a jump taken as another line, the line gone said at once with
  nothing painted and the loss counted, reacquired where it was last seen
  rather than a decoy nearer the centre (which a stateless pass takes), and
  looked for afresh after a long loss.
- `tests/vision_seg_test.c` (20 checks): the upsampling's corners,
  half-pixel weights and planes kept apart; the argmax across a tile
  boundary with a tie to the first plane; the class names and colours; a
  YOLOv8-seg head decoded with its coefficients, a duplicate suppressed,
  another class kept, a box cut to the input, bad arguments refused; masks
  cut by their boxes and the surer object keeping a shared cell. The model,
  settings and session tests hold the rest: the two modes offered only by a
  helper that names them, VIEW's cycle and its stored key, `seginfo` and
  `segfail`, and against the real helper that a mode is offered exactly
  when its file is there and that a file which is no model is said while
  the pictures go on.
- `tests/vision_swatch_test.c` (38 checks): every colour category from a
  plain colour, dark whatever the hue, pale as grey or white; a red picture
  read red; a red patch in a white margin read red with white second and
  shown red; a square split between blue and yellow mixed, naming both; a
  square asked for at a corner moved inside; refusals. The filter: the first
  reading at once, one odd frame never flipping the name or leaking into
  the colour, a change taken on exactly the third reading in a row, the
  colour restarting with the name (no red-blue blend), a red-blue flicker
  keeping the name, the mean bounded to the last eight, mixed carrying its
  largest and second, reset. Synthetic pictures only.
- `tests/vision_traffic_test.c` (39 checks): the class names and the
  groups, filtering, per-class and total counts by direction, reset; a
  speed from A then B and from B then A, the current speed retired with
  its track, last/max/mean; every refusal (the same line twice, opposite
  directions, too short, stale, gone between the lines, a replaced id, an
  impossible result, the distance's bounds, a changed distance); 32
  tracks at once with a slot each and the 33rd refused; the mean's count
  saturating.
- `tests/vision_geom_test.c` (24 checks): every mapping held against
  `pocketcam_to_rgb565()` by painting one pixel and finding it, for all
  four turns, mirrored and not, scaled and cut on either axis; boxes
  clamped or reported outside; the way back for the line.
- `tests/vision_model_test.c` (88 checks): every state's words, the line
  modes and direction names, stats and counts from the session, the two
  modes and their buttons, the speed lines in both orientations, the
  distances, the traffic report's words, every failure's sentence, the
  choices kept across Try again; both layouts in both modes on the
  reference panel with every control inside the safe box, at least the
  touch minimum, not overlapping, the picture in the frame's shape. From
  feat/vision-general-colour-line (640 checks): COLOR's reading, its words
  for a colour, mixed, dark and settling, the square and swatch, MATCH from
  the reading and CLEAR (a late report brings no target back); TRACE's
  counters, its line drawn only while found, lost said as a warning with
  its time, never-found without one; CLASSES' pages for GENERAL 80 (all 80
  once, every page within its buffers), R0's one page with and without the
  80-class file, the helper's own default, closing by DONE and by another
  mode; DETECT's "In view" line; the new button rows (DETECT + CLASSES,
  COLOR, TRACE, COLOR without a detector) laid out on both reference
  pictures, and the CLASSES page's room under its row.
- `tests/vision_session_test.c` (78 checks) against the real helper on
  the fake camera and the fake detector: every event line parsed and the
  malformed ones refused (the nine-field box, the traffic report); a
  picture through the shared memory; two objects tracked with ids that
  persist across thirty frames; the person walking down the picture
  counted once, downward; in TRAFFIC a car through both speed lines and
  the count line on one id with its direction, counted IN as a car and
  measured against the helper's own clock, the chair never tracked,
  reset, and the chair back in DETECT; the pixel modes on the fake
  camera's picture: EDGE empties the boxes and says its edges, soft and
  hard, pictures keep coming, COLOR matches nothing without a target but
  reads its square at the centre, a probe at a corner moved inside and its
  filter restarted, back to the centre, a report once the middle is
  sampled, TRACE answers found with no loss or not found with one, DETECT
  tracks the box again; the `swatch` and the ten-field `trace` lines parsed
  and their impossible forms refused (a name that is not its first, found
  yet lost, the old four-field trace); stats; reset; stop; two
  malformed tensors said and survived; a detector giving nonsense ended
  with exit 5; a failed run; no camera, a busy camera, a bad detector
  script, a missing helper, a camera that goes away, a hung helper killed
  by the watchdog, a crashing one; a display turned half way round while
  a parked car is tracked counting nothing; thirty opens and closes with no
  descriptor or child left behind, each ending with `bye`; a face model
  slower to open than the silence watchdog waited for, a close in the
  middle of that load waiting for it and ending with `bye`, and a load that
  never ends killed at its deadline, by the watchdog and by a close.
- `tests/vision_settings_test.c`: the defaults; every key written and
  read back; TRACK's and TRAFFIC's lines apart; every refusal (an unknown
  mode, a distance off the list or with junk after it, bools that are not
  0/1, an orientation of off, an overlong line) leaving its default with
  the rest read; fields out of range put back; the store on a scratch
  state directory (0600 file, 0700 directory, no temporary left, a damaged
  value, an oversized file).
- `tests/vision_model_test.c` also holds the picker (the five groups
  always, what caps let be chosen, the dimmed modes with no code, choosing,
  a stored mode the helper cannot run), the view selector (any view in one
  tap, a view that is not refused), SEGMENT's key (the classes named, three
  at most, none in ORIGINAL or with a model that failed), the layout with
  the mode switcher (beside the buttons, over them, at the column's head)
  in every mode's button count, TRAFFIC's setup
  (every cell, the distance both ways, the sheet closing on an error), the
  settings each tap stores, and the sheet on both reference pictures.
- `tests/vision_shell_test.sh` (needs `SHELL_BIN`): the real shell opening
  Vision in both orientations on the fake camera and detector, the picker
  and the setup covering the picture, a stored mode obeyed, a damaged one
  falling back, and nothing written by merely opening; GENERAL 80 in force
  from a stored `detector=upstream` with CLASSES covering the picture
  (`POCKETOS_VISION_SHEET=classes`), and COLOR and LINE TRACE opened from
  their stored modes.
- `tests/pocketcam_test.c` gains the planar BGR format (three checks).
- `tests/vision_keys_test.c` moves the focus over the switcher and the
  buttons at the layout's own places, in a row, in rows and in the column.
- `tests/vision_lint.sh` holds the boundaries: no LVGL below the screen,
  no camera or detector in the app, nncase in one file behind a C
  interface, the core pure and bounded, the screen blocking on nothing,
  the shell linking none of it, Camera untouched.
- The launcher, icon, chrome and art suites now expect eighteen apps.

## On unit A (to do)

The gate sheet, `docs/hardware/VISION_GATE.md`, has to show, with the
build's identity first: `pos-vision probe` opening `/dev/video2` in BG3P
and the model; `pos-vision bench 100` with its frame rate and the three
timings; the app in both orientations with boxes on real objects (a person,
a cup, a phone) that follow them and keep their ids; a crossing counted in
the right direction on both lines; repeated open and close (mindful of the
pre-existing camera lock-up in KNOWN_ISSUES: a bounded count, the console
logged); Camera working after Vision; no helper left; the helper's CPU
share and resident set from `stats`, and the shell's from `top`.

## Shown to a paired companion (PR #174; ADR-006 amendment 1, ADR-019 amendment 1)

A paired phone that was given the `vision` permission on the unit is shown
the picture this screen shows, reduced, for as long as Vision stays in front
and the phone has its own Vision screen open. Design, bounds and the
gateway's side: `docs/design/companion/VISION_PREVIEW.md` and
`docs/api/gateway.md`. What is in this app and its helper:

- **The helper** makes the shared picture from the RGB565 preview it has
  just made for the screen (so it is turned, mirrored and painted exactly as
  the screen's is): each `div x div` block averaged into one pixel, the
  divisor the smallest that brings the longer side to 480 or under (the
  reference panel's 528 x 938 picture becomes 264 x 469), then a baseline
  JPEG at quality 50 with libjpeg's fast integer transform
  (`core/pocketvision/vision_share.[ch]`). It writes into slot 3 of the
  shared memory, which no preview uses, and into no more than 65536 bytes of
  it: a picture that does not fit is tried once at quality 25 and then given
  up (`sharefail ... toolarge`), never grown into. One picture per
  `share next`, at most every 200 ms, after the screen's own `frame` has been
  said, and never in FACE, RECOGNIZE or READ (the helper turns sharing off
  itself if asked there). Commands `share on|off|next`, events `sharecap`,
  `share`, `sharefail`: `core/pocketvision/pocketvision_proto.h`. A helper
  built without libjpeg (this host's default build) says no `sharecap` and
  shares nothing.
- **The session** copies the JPEG out of slot 3 in the tick it is announced
  (at most 65536 bytes, into its own buffer), checks the copy begins and ends
  as a JPEG does, numbers it (the camera's own sequence number stays 0 on the
  K230), and keeps the tracks the helper said for the same frame, scaled into
  the shared picture's pixels. A picture nobody asked for is dropped.
- **The app** serves `vision.status`, `vision.share`, `vision.pull`,
  `vision.mode`, `vision.set` and `vision.reset` on the shell's socket while
  it is in front (`apps/vision/vision_remote.[ch]`, `vision_app.c`). One
  viewer; a second is refused as busy. Each `vision.pull` hands out the
  newest picture the viewer has not had and asks the helper for the next, so
  the viewer's pace is the encoder's pace and nothing queues.
- **Who may be shown it** is decided on the unit: Settings > Companion has
  one switch per paired phone, off unless switched on there
  (`docs/apps/SETTINGS.md` "Companion"). Nothing in this app grants anything.
- **The mark and STOP.** While a phone is shown the picture a bar on every
  Vision screen says `SHOWN ON <phone's name>` with a STOP button. On the
  picture it lies under the top chips, as wide as the picture and no wider,
  72 px tall with STOP a full 64 px target. While a sheet covers the picture
  it moves into the sheet's title band, beside the title and above the first
  row, so that no choice of a sheet is ever under it (the first version lay
  over the first row of the mode sheet in both orientations, and over the
  side column's text when wide); STOP is as tall as that band there, 52 px
  on the reference panel, which is under the 64 px of a full target and all
  the band has. STOP ends the sharing in the same tap and holds: the bar
  then says `SHARING STOPPED` with ALLOW, and no phone is shown anything
  until ALLOW is tapped or Vision is opened again.
- **STOP outlives the app's own memory.** The shell creates the app in front
  again by itself when the text size is changed over IPC, or when an open
  request names the app already open. That is not Vision being opened again:
  the app asks the shell (`pocketos_shell_app_reopening`, `app.h`) and keeps
  STOP across it. Opened from the launcher or from another app, Vision is
  opened anew and STOP's word ends, as accepted; STOP is kept in the shell's
  memory and does not outlive the shell process.
- **Ends by itself** when the mode becomes FACE, RECOGNIZE or READ, when the
  picture stops (the helper left, an error), when Vision is left, and when
  the viewer has asked for no picture for 8 s (its gateway died or lost it).
- **Modes and settings from the phone** go through the same steps a tap
  takes (`vision_model_set_mode`, the sheet's own setters), so the helper and
  the stored settings follow as they do there. The three private modes
  cannot be chosen; a setting is changed only while its mode is in force.
  The model changes inside the answer; the word to the helper, the layout and
  the settings file (a write and an fsync) are done on the app's next poll,
  at most 33 ms later, because a handler answers from memory and touches no
  file (`app.h`). On Unit A the first version's `vision.mode` took 4.6 ms.
- **The class names** of a status are one array made once per detector and
  referred to by every answer, not 365 strings made anew each second.

Tests: `tests/vision_remote_test.c` (93 checks with libjpeg, 88 without),
`tests/vision_remote_shell_test.sh` (the real shell and helper on the fake
camera; with a libjpeg helper a real JPEG travels the whole way to the
socket), and `tests/companion_vision_integration_test.py` (96 checks: the
real gatewayd, the real shell with this app and Settings, the real helper
with libjpeg and TLS clients; the switch, STOP and ALLOW by the simulator's
finger, STOP across the shell creating the app again, FACE, RECOGNIZE and
READ tapped while a phone is shown the picture, and the viewer
disconnecting, losing the scope and being revoked). `tests/vision_lint.sh`
holds that Vision has one thread, the shared picture's encoder in the helper,
and no other.
