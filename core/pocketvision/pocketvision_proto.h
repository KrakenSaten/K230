/*
 * The link between the Vision app's session (apps/vision/vision_session.c)
 * and the pos-vision helper (tools/vision/pos_vision.c).
 *
 * TRANSPORT and SHARED MEMORY are Camera's, unchanged
 * (core/pocketcam/pocketcam_proto.h): a socketpair on stdin and stdout, one
 * line per message each way, and a sealed memfd on descriptor 3 laid out as
 * POCKETCAM_SLOTS slots of POCKETCAM_SLOT_BYTES with the same header. The
 * helper writes a preview picture into a slot it owns, announces it with
 * `frame`, and touches it again only after `release`. Slot 3 carries the
 * picture shared with a paired companion (`share`), and nothing else.
 * Lines here may be longer than Camera's: a detection line carries up to
 * VISION_MAX_SHOWN boxes.
 *
 * COMMANDS (session to helper):
 *   view <w> <h> <rotation> [contain]
 *                                 the preview's size and the display's
 *                                 rotation; boxes come in these pixels.
 *                                 The picture is cut to fill w x h; with
 *                                 `contain` the whole frame is letterboxed
 *                                 into it instead, so every track is in
 *                                 view. A view that moves the count or
 *                                 speed lines among the tracks makes them
 *                                 learn their side afresh and drops the
 *                                 speeds in flight; the counts stay
 *   start                         stream, detect, track, count
 *   stop                          stop; answered by `stopped`
 *   release <slot>                the session is done with a slot
 *   mode detect|track|traffic|color|edge|trace|segment|instances
 *                                 what to look for: everything the model
 *                                 knows (detect and track run the same
 *                                 pipeline; track is the screen's ids and
 *                                 line); traffic only (car, truck, bus,
 *                                 motorcycle, bicycle, person), counted per
 *                                 class and timed between the speed lines;
 *                                 or one of the pixel modes, in which the
 *                                 detector idles and the preview picture
 *                                 is worked on before it is shown
 *   seg original|overlay|mask     SEGMENT, INSTANCES: the preview as the
 *                                 camera gives it, with the classes' or
 *                                 objects' colours mixed in, or the
 *                                 colours alone (vision_seg.h)
 *   color <r> <g> <b> | color off the COLOR target (8-bit), or none
 *   sample <x> <y>                COLOR: take the target from the next
 *                                 preview at this view point
 *   probe <x> <y> | probe centre  COLOR: where the colour is read (the
 *                                 square's centre, view pixels); a move
 *                                 starts the reading's filter again
 *   tol <n>                       COLOR: the tolerance, 0..765
 *   edge <threshold>              EDGE: 0 for grey magnitudes, 1..255 for
 *                                 black and white at the threshold
 *   trace dark|light              TRACE: the line to look for
 *   line <x0> <y0> <x1> <y1>      the counting line, in per-mille of the
 *                                 view (0..1000 each), or `line off`
 *   speed <ax0> <ay0> <ax1> <ay1> <bx0> <by0> <bx1> <by1>
 *                                 the two speed lines, A then B, per-mille
 *                                 of the view, or `speed off`
 *   distance <cm>                 the ground distance between the speed
 *                                 lines
 *   range near|normal|far         TRAFFIC's detection range, a pipeline
 *                                 preset (vision_range.h); other modes
 *                                 always detect as normal
 *   reset                         counts and speeds to zero, tracks
 *                                 forgotten
 *   share on [<max_side> [<quality>]] | share off
 *                                 the picture for a paired companion
 *                                 (vision_share.h): allowed or not. On
 *                                 makes nothing by itself
 *   share next                    make one: the next preview picture,
 *                                 reduced so that its longer side is at
 *                                 most max_side, as a baseline JPEG in
 *                                 slot 3; answered by `share` or
 *                                 `sharefail`. Never in FACE, RECOGNIZE or
 *                                 READ, and at most every
 *                                 VISION_SHARE_MIN_INTERVAL_MS
 *   quit                          close the camera and leave; `bye`
 *                                 (SIGTERM, taken between frames, too)
 *
 * EVENTS (helper to session):
 *   hello <version> <backend> <kpu>
 *                                 first line: the camera backend and the
 *                                 detector backend ("nncase" or "fake")
 *   ready <name> <pw> <ph> <simulated 0|1> <model> <in_w> <in_h> <classes>
 *                                 the camera (its preview size) and the
 *                                 model are open; with no detector file on
 *                                 the unit the model is `none` with 0 0 0
 *   caps <mode>...                right after ready: the modes this helper
 *                                 can run, by their `mode` words (a mode
 *                                 whose model is not on the unit is not
 *                                 listed, and the screen never offers it;
 *                                 without the detector: no detect, track
 *                                 or traffic, and `mode` refuses them;
 *                                 traffic only from a detector with a
 *                                 class TRAFFIC counts, by name - not
 *                                 from ANIMALS 7)
 *   sharecap <max_side> <max_bytes>
 *                                 right after caps, from a helper that can
 *                                 make a shared picture: the largest side
 *                                 and file it will ever make
 *   share <seq> <w> <h> <bytes> <ms>
 *                                 the JPEG of preview frame seq is in slot
 *                                 3: w x h pixels, bytes long (at most
 *                                 VISION_SHARE_MAX_BYTES), made in ms. The
 *                                 slot is not written again before the
 *                                 next `share next`
 *   sharefail <seq> <mode|size|toolarge|nojpeg|error>
 *                                 no picture was made for that request
 *   nodevice <text>               there is no camera; the helper leaves
 *   nomodel <text>                a model file there could not be opened,
 *                                 or its classes cannot be named (no
 *                                 .labels sidecar for a count other than
 *                                 80 or 365, or a sidecar that does not
 *                                 match; vision_labels.h); the helper
 *                                 leaves
 *   error <what> <text>           it cannot go on; the helper leaves
 *   frame <slot> <seq> <w> <h>    a preview picture is in slot
 *   det <seq> <n> [<id>:<cls>:<conf>:<x>:<y>:<w>:<h>:<dir>:<kmh10>]...
 *                                 what is tracked after frame seq: id 0 for
 *                                 a track not yet confirmed; conf per-mille;
 *                                 the box in view pixels; dir the way it
 *                                 has gone on the picture (0 unknown, 1
 *                                 left, 2 right, 3 up, 4 down); kmh10 the
 *                                 speed measured on it, x10, 0 for none; n
 *                                 of them, at most VISION_MAX_SHOWN
 *   count <ab> <ba>               the line's crossing counts, when they
 *                                 change and on reset
 *   traffic <ab> <ba> <cur> <last> <max> <mean> <n> <rejected> <c0ab>:<c0ba> ... <c5ab>:<c5ba>
 *                                 in traffic mode, when it changes: the
 *                                 count line's totals (ab is IN), the
 *                                 current, last, highest and mean speed in
 *                                 km/h x10 with the measurements in the
 *                                 mean and the refusals, and the counts per
 *                                 traffic class (car, truck, bus,
 *                                 motorcycle, bicycle, person)
 *   recent <window_s> <crossed> <ab> <ba> <c0> .. <c5> <speeds> <mean_kmh10> <saturated>
 *                                 in traffic mode, after an event and once
 *                                 a second: the last window's crossings
 *                                 each way and per traffic class, the
 *                                 speeds measured and their mean, and 1
 *                                 when more happened than the window
 *                                 holds (vision_window.h)
 *   color <r> <g> <b> <matched_pm> <cx> <cy>
 *                                 COLOR, with every preview: the target,
 *                                 the share of the picture that matched
 *                                 (per-mille) and the matches' centroid in
 *                                 view pixels (-1 -1 with none)
 *   swatch <r> <g> <b> <name> <first> <second> <share_pm> <steady> <x> <y> <half>
 *                                 COLOR, with every preview, read before
 *                                 the matches are painted: the colour in
 *                                 the square (vision_swatch.h, filtered),
 *                                 its name, the largest and next largest
 *                                 category (enum vision_swatch_cat; name
 *                                 12 is mixed, else name is first), the
 *                                 share of the first, the readings
 *                                 since the name last changed, and the
 *                                 square (centre and half side, view
 *                                 pixels)
 *   edge <strong_pm>              EDGE, with every preview: the share of
 *                                 strong edges
 *   trace <found> <offset_pm> <slope_pm> <rows> <x0> <y0> <x1> <y1> <lost_ms> <candidates>
 *                                 TRACE, with every preview: whether the
 *                                 line is in this picture, its bottom's
 *                                 offset from the centre (-1000..1000) and
 *                                 lean (dx per 1000 rows going down), both
 *                                 smoothed while it stays found; the rows
 *                                 on it; the fitted line from its top to
 *                                 its bottom (view pixels, 0 0 0 0 when
 *                                 not found); how long since it was last
 *                                 found (0 found, -1 never since the mode
 *                                 began); and the rows holding any
 *                                 candidate
 *   seginfo <text>                SEGMENT, with every frame: the classes
 *                                 most of the picture is and their share;
 *                                 INSTANCES: how many objects, per class
 *                                 (and their boxes on a det line)
 *   segfail <text>                the mode's model could not be opened or
 *                                 run; the picture goes on without it
 *   stats <fps_x10> <infer_ms> <pre_ms> <post_ms> <cpu_pct> <rss_kb> <bad> <dropped>
 *                                 once a second while streaming: frames
 *                                 inferred per second (previews worked on,
 *                                 in a pixel mode), the last run's
 *                                 timings, the helper's own CPU share and
 *                                 resident set, tensors refused as
 *                                 malformed so far, and detections dropped
 *                                 for lack of a track slot
 *   malformed <n>                 the driver delivered a damaged frame (n in
 *                                 a row); or the model output was not a
 *                                 tensor of the declared shape (see `bad`)
 *   stall <ms>                    streaming, but no frame for ms
 *   stopped
 *   lost <text>                   the camera went away; the helper leaves
 *   loading <what>                a model is about to be opened (READ,
 *                                 FACE, RECOGNIZE, when their mode is
 *                                 first asked for): nothing more is said
 *                                 until it is open, which can take
 *                                 seconds; the session holds its deadlines
 *                                 for it (VISION_LOAD_MS)
 *   bye                           the camera, the nets and the detector
 *                                 are closed and the KPU's pool given
 *                                 back: the helper is about to exit, and
 *                                 there is nothing left to kill
 *
 * Unknown lines are ignored by both sides. A line longer than
 * VISION_LINE_MAX is a protocol error.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETOS_POCKETVISION_PROTO_H
#define POCKETOS_POCKETVISION_PROTO_H

#include "pocketcam/pocketcam_proto.h"

#define VISION_PROTO_VERSION 3
#define VISION_LINE_MAX 2048
/* Boxes on one det line: 24 of at most 52 characters fit VISION_LINE_MAX
 * with the head to spare. */
#define VISION_MAX_SHOWN 24
#define VISION_STATS_INTERVAL_MS 1000

/* The traffic classes a `traffic` line counts, in order: car, truck, bus,
 * motorcycle, bicycle, person (vision_traffic.h agrees). */
#define VISION_PROTO_TRAFFIC_CLASSES 6

/* The direction a track has gone on the picture (det lines). */
#define VISION_DIR_NONE 0
#define VISION_DIR_LEFT 1
#define VISION_DIR_RIGHT 2
#define VISION_DIR_UP 3
#define VISION_DIR_DOWN 4

#endif
