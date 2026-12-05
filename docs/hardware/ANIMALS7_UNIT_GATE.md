# ANIMALS 7 on a unit: gate procedure and window test protocol

Branch `claude/animals7-r1-vision-app` (docs/apps/VISION.md, "ANIMALS 7").
Status: **NOT RUN.** Nothing below has been executed on a T-Display K230
yet; every result cell is empty until the owner runs it. Evidence classes as
AGENTS.md: VERIFIED (measured here, on the unit), DOCUMENTED, ASSUMED;
"observed" = seen on the screen by the owner, not measured.

What is already VERIFIED on the build host (2026-12-05), not on a unit:

| Check | Result |
|---|---|
| Release file | `model.kmodel` sha256 `8cc8a3a9…187a5a` = the release notes' and `tools/vision/animals7-model.sha256` |
| Host suites | `make vision-test`: every suite passes, `vision_lint.sh` 0 failures (decode, labels, session against the real helper with a fake 7-class model, model, settings) |
| Builds | host shell (SDL), and for the unit: `doors-shell` (DRM, sysroot LVGL) and `pos-vision` with the nncase runtime (`POCKETVISION_KPU=1`), 0 warnings in Vision files |
| DOORS' decoder on the release's outputs | ONNX and nncase-simulator tensors of 10 COCO128 pictures: all `[1, 11, 3549]`, accepted, 0 bad rows, same boxes in both (decoder_check, branch claude/animals7-decoder-check) |

## Part A: the unit gate (task 5)

### A0. The kit

Built from the branch head (`git archive`), cross-compiled against the Doors
0.5.0 SDK sysroot, production flags, stripped. In
`C:\K230-artifacts\animals7-r1\unit-kit` (not in git):

| File | Goes to | Why |
|---|---|---|
| `bin/doors-shell` | `/usr/bin/doors-shell` | MODEL knows ANIMALS 7; names from `.labels` |
| `bin/pos-vision` | `/usr/bin/pos-vision` | reads `.labels`, refuses a model it cannot name, bench median/p95/RSS, `--conf` |
| `model/det-animals7-yolox-tiny-416.kmodel` | `/usr/share/doors/vision/` | the release file (pinned) |
| `model/det-animals7-yolox-tiny-416.labels` | `/usr/share/doors/vision/` | `tools/vision/animals7.labels` |
| `pictures/*.ppm` | `/root/animals7/pictures/` | the 10 COCO128 pictures of the host check, for device-vs-simulator |
| `backup.sh`, `install.sh`, `RESTORE.sh`, `gate.sh`, `FILES.sha256` | `/root/animals7/` | |

The shell and the helper go together (same protocol version as master; a
new shell with the old helper would start ANIMALS 7 without the helper's
name check). Nothing else changes: R0, GENERAL 80/365 files, settings and
other helpers stay.

### A1. Install (owner, on the unit)

```sh
# fetch the kit over the LAN (serial upload is unreliable), then:
cd /root/animals7 && sha256sum -c FILES.sha256 && sh backup.sh && sh install.sh
```

`backup.sh` keeps exact copies of `/usr/bin/doors-shell` and
`/usr/bin/pos-vision` in `/root/rollback-animals7` with `RESTORE.sh`;
`install.sh` stops `doors-shell`, replaces both binaries, copies the model
and its names, starts the shell again. To go back:
`sh /root/rollback-animals7/RESTORE.sh` (also removes the two model files).

### A2. Helper level (Vision closed: one camera opener)

`sh /root/animals7/gate.sh` runs, and writes to `/root/animals7/out/`:

1. `probe.txt`: `pos-vision probe --model /usr/share/doors/vision/det-animals7-yolox-tiny-416.kmodel`.
   Expect `model det-animals7-yolox-tiny-416.kmodel backend nncase input 416x416 classes 7 rows 3549`
   and `labels /usr/share/doors/vision/det-animals7-yolox-tiny-416.labels: cat dog deer hare fox bird squirrel`.
2. `refuse.txt`: the same probe with the `.labels` file moved aside, then put
   back. Expect exit 5 and `no class names for a model of 7 classes (no .labels file)`.
3. `bench-live.txt`: `pos-vision bench 240 --model ... --turn 180` on the live
   camera (unit held landscape, screen up; use `--turn 90` in portrait).
   The summary lines give the KPU time (`infer ms: median, p95, min, max`),
   preprocessing, the whole frame end to end, the frame rate and the peak
   RSS; `meminfo-before.txt` / `meminfo-after.txt` the CMA pool and free
   memory around it.
4. `bench-pictures.txt`: each of the 10 pictures through `bench 3 --image`
   (the same letterbox as the camera). Compare names and confidences with
   the simulator's (`C:\K230-artifacts\animals7-r1\decoder-check\decoder_check_release.json`):
   device == simulator within a few per cent is the expected result
   (DOCUMENTED for R0 and the rebuilt models; ASSUMED here until seen).

### A3. App level (owner, by hand)

1. Open Vision. With R0 and ANIMALS 7 on the unit, MODEL takes taps; tap it
   until it reads `ANIMALS 7` (`LOADING ANIMALS` while it opens).
2. CLASSES: one page, `ANIMALS 7: 7 CLASSES`, `cat, dog, deer, hare, fox,
   bird, squirrel`.
3. Mode chips: DETECT and TRACK offered, **TRAFFIC not** (no traffic class).
4. Point at pictures of cats, dogs and birds on a phone or monitor, and at a
   real one if there is one. Note per object: shown name, confidence, steady
   or flickering. "In view" names them.
5. The shell log line every 10 s:
   `vision: detect, detector ANIMALS 7 loaded: F fps, KPU K ms, pre P ms, post Q ms, CPU C%, RSS R KB, bad B`
   (`grep 'detector ANIMALS 7' /var/lib/pocketos/log/shell.log`).
6. MODEL back to R0: R0's names again (a car is `car`); leave Vision; no
   `pos-vision` left (`pidof pos-vision`); `CmaFree` back to its value before.
7. Screenshot of DETECT with a box and of CLASSES (`doors call shell
   shell.action action=screenshot`).

### A4. Results (to fill in)

| Fact | Value | Class |
|---|---|---|
| Unit, build installed, rollback dir | | |
| probe: classes / rows / labels line | | |
| No `.labels`: refused (exit, text) | | |
| KPU per frame, live camera, >= 200 frames: median / p95 / min / max (ms) | | |
| Preprocessing median / p95 (ms) | | |
| Frame end to end median / p95 (ms); bench fps | | |
| App: fps, KPU, post, CPU from the log (range over a minute) | | |
| Helper peak RSS (bench); helper RSS in the app (log) | | |
| CmaFree before / with ANIMALS 7 open / after leaving (kB) | | |
| Device vs simulator on the 10 pictures (names; largest confidence difference) | | |
| Names on pictures on a screen (object -> shown name, %) | | |
| Real animal, if any | | |
| TRAFFIC hidden; MODEL round trip; no helper left | | |
| New ERROR/WARN lines in shell.log | | |

## Part B: window test protocol (task 6)

Goal: how ANIMALS 7 does pointed out of a window, and which score threshold
Vision should use for it. Vision's threshold today is 35 % (350 per mille)
for every detector. Alerting is out of scope.

### B1. Set-up (keep it the same for every session)

- The unit on a stand, inside, close to the glass (lens within ~5 cm, to cut
  reflections), landscape, screen up, on power. Note the window, the floor,
  the direction and what is in view (lawn, hedge, feeder, road) with a photo.
- Mark 3-4 landmarks at known distances (e.g. 5, 10, 20 m) for "how far".
- Same position for all sessions; note anything moved.
- Clock: note the unit's time at the start (`date`), so bench frames and the
  log line up with the notes.

### B2. Sessions

| Session | When | Length | Extra |
|---|---|---|---|
| D daylight | midday, overcast if possible, then sun | 2 x 20 min | include wind (moving branches) if the day gives it |
| K dusk | from sunset to ~30 min after | 30 min | the camera's exposure changing |
| N night | dark outside, room light off | 20 min | outside light as it is; note any lamp |
| R reflections | dark outside, **room light on**, and a screen or person behind the unit | 15 min | the worst case for glass |
| P props | daylight, a printed or on-screen cat, dog and bird held 3, 6 and 10 m away outside (or a helper walking a real dog) | 10 min | gives true positives on demand |

In each session run, with Vision closed (bench owns the camera):

```sh
cd /root/animals7 && mkdir -p win && \
  pos-vision bench 6000 --model /usr/share/doors/vision/det-animals7-yolox-tiny-416.kmodel \
    --turn 180 --conf 200 --tracks --save win/S.ppm --save-every 150 > win/S-bench.txt 2>&1
```

(`S` the session letter; 6000 frames is ~10 min at ~10 fps, repeat or raise
for longer sessions; `--conf 200` lists every box from 20 %, so the count at
25-65 % comes out afterwards; `--save-every 150` keeps a picture with the
boxes drawn about every 15 s for checking what a box was.) Copy `win/` off
the unit after each session (PPMs are 690 kB each at 640 x 360).

Then 5 minutes in the Vision app, DETECT, same position: note what the
screen says and how often.

### B3. The log sheet (one row per event, by the owner)

| Time | Session | What really happened (animal and kind, person, car, branch, reflection, nothing) | Distance (m) | Shown in Vision (name, %) or "nothing" | Notes |
|---|---|---|---|---|---|

Mark every real animal you saw, found or not (misses count), and every box
that was not an animal (false positives), with what it really was.

### B4. What to report per session

- True positives: real animals boxed with the right name, by class and
  distance; wrong name (which for which: cat <-> hare, bird <-> squirrel are
  the expected confusions from the test split).
- Misses: real animals never boxed, with distance and light.
- False positives per hour by cause: moving branches/leaves, reflections
  (room lamps, screen, the operator), people (persons are background in the
  training, so a person may come out as dog or deer), cars, rain/snow,
  insects on the glass, the dark.
- The KPU time and fps from the bench summary (does the night change them?
  It should not.)

### B5. Choosing the threshold

From the bench logs (every box from 20 %, with its track) and the log sheet:

1. For each candidate threshold t = 25, 30, 35, 45, 55, 65 %: count the
   confirmed tracks whose best box is >= t, split into true (on the sheet as
   that animal) and false (anything else), per session.
2. Recommend the **lowest t at which false tracks are at most about one an
   hour in daylight and dusk** (D, K) while it keeps the props (P) at 10 m.
   Night and reflections (N, R) are reported separately: if they need a much
   higher t than D/K, the recommendation is a day threshold plus a note that
   night is not usable yet, not a single high threshold that also kills the
   day.
3. If no t meets that, say so: the next step is training (more window and
   camera-trap negatives, persons as a class), not a threshold.

Starting point (ASSUMED, from the test split only: precision 0.84 and recall
0.82 at 35 %, camera traps 0.67 / 0.70): keep Vision's 35 % until B5 says
otherwise; expect to need 45-55 % at night and with reflections.

Results go into a "Results" section added to this file, the logs and
pictures to `C:\K230-artifacts\animals7-r1\window\`.
