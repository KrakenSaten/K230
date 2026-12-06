/*
 * The class names the detector was trained on: COCO's eighty, in the order
 * the vendor's coco_labels.txt lists them (which is the order the kmodel's
 * scores come in). Compiled in, so a missing file is never a missing name.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETOS_VISION_LABELS_H
#define POCKETOS_VISION_LABELS_H

#include <stddef.h>
#include <stdint.h>

#define VISION_COCO_CLASSES 80

/* The name of class `cls`, or "?" for one the list does not have. Never
 * NULL, never longer than 20 characters, no spaces (protocol-safe). */
const char *vision_label(uint32_t cls);

/* COCO's twelve supercategories, which hold the eighty classes in runs of
 * consecutive indices: group g is classes vision_label_group_first(g) up to
 * vision_label_group_first(g + 1) - 1. */
#define VISION_COCO_GROUPS 12
uint32_t vision_label_group_first(int g);
/* The group's name on the screen ("VEHICLES"), or "?". */
const char *vision_label_group_name(int g);

/* GENERAL 365's classes (PP-YOLOE+ Objects365, docs/apps/VISION.md): the
 * name of class `cls`, or "?", under the same rules as vision_label. */
#define VISION_O365_CLASSES 365
const char *vision_label_o365(uint32_t cls);

/* The name of class `cls` of a detector that reports `classes` classes:
 * Objects365's list for 365, COCO's for anything else (R0 and GENERAL 80
 * report COCO's 80). */
const char *vision_label_for(uint32_t classes, uint32_t cls);

/* The six classes R0 was trained on, by COCO index (docs/apps/VISION.md). */
#define VISION_R0_CLASSES 6
uint32_t vision_label_r0_class(int i);

/* ---- a model's own class names: the labels sidecar ----------------------------
 *
 * A detector trained on classes of its own (ANIMALS 7: cat, dog, deer, ...)
 * scores them in an order no compiled list knows. Its names come with it, in
 * a text file beside the model: the model's path with ".kmodel" replaced by
 * ".labels" (or ".labels" added to a path without it). One name per line, in
 * the order of the model's scores; blank lines and lines starting with '#'
 * are not names. A name is 1 to VISION_LABEL_LEN characters of a-z, 0-9 and
 * '-' (one protocol word, as the compiled lists), no name twice.
 *
 * Which list a detector's boxes are named from (vision_labels_check):
 *   - its sidecar, when there is one: the sidecar must name exactly the
 *     model's classes, or the model is refused;
 *   - with no sidecar, the compiled list for 80 classes (COCO) or 365
 *     (Objects365);
 *   - with no sidecar and any other class count: refused, never named from
 *     a list it was not trained on.
 *
 * The parser is pure (no I/O, nothing allocated); reading the file is the
 * caller's (the helper's, and the app's store). */
#define VISION_LABELS_MAX 64           /* names a sidecar may hold */
#define VISION_LABEL_LEN 20            /* the longest name, as vision_label */
#define VISION_LABELS_FILE_MAX 4096    /* the largest sidecar read */

struct vision_labels {
    uint32_t count;                    /* 0: none */
    char names[VISION_LABELS_MAX][VISION_LABEL_LEN + 1];
};

/* The sidecar's path for a model at `model` into out. 0, or -1 when it does
 * not fit or the path is empty. */
int vision_labels_path(const char *model, char *out, size_t len);

/* Parse a sidecar's `len` bytes into l. 0, or -1 with the reason (the line
 * and what is wrong with it) in err; l is then empty. */
int vision_labels_parse(const char *text, size_t len, struct vision_labels *l, char *err, size_t errlen);

/* Whether a detector of `classes` classes can be named: `l` is its sidecar,
 * NULL (or count 0) for none. 0, or -1 with the reason in err. */
int vision_labels_check(const struct vision_labels *l, uint32_t classes, char *err, size_t errlen);

/* The name of class `cls` of a detector of `classes` classes: the sidecar's
 * when it names exactly those classes, else vision_label_for. Never NULL,
 * never longer than VISION_LABEL_LEN, no spaces. */
const char *vision_labels_name(const struct vision_labels *l, uint32_t classes, uint32_t cls);

#endif
