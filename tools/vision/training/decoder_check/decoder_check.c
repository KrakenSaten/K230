/*
 * Feed a kmodel's output tensor to DOORS' own decoder, unchanged.
 *
 * Links core/pocketvision/vision_decode.c, vision_nms.c, vision_labels.c and
 * vision_traffic.c from the tree as they are and runs the same steps
 * pos-vision runs on a KPU output: vision_decode, vision_nms, then the label
 * and Traffic class of each box. Proves a trained kmodel is accepted (no
 * -EPROTO, no bad rows) and that its classes land on the names it was
 * trained on (and, for a traffic model, on the names Traffic counts).
 *
 * Usage: decoder_check TENSOR.f32 IN_SIZE FRAME_W FRAME_H [CONF_PERMILLE [LABELS]]
 *   TENSOR.f32: raw little-endian float32 [1][4 + classes][rows] (simulator
 *               or ONNX output); the class count is the file's size over the
 *               rows of IN_SIZE, less the four box features
 *   LABELS:     the model's .labels sidecar (vision_labels.h), as pos-vision
 *               reads it beside the kmodel. Without it the class count must
 *               be one DOORS names from a compiled list (80 or 365), as in
 *               pos-vision; any other count is refused (exit 1), never named
 *               from COCO.
 * Exit 0 when the decoder accepted the tensor with no bad rows and every
 * class has a name.
 *
 * The sidecar needs a tree with vision_labels.h's sidecar API (DOORS_ROOT:
 * claude/animals7-r1-vision-app and later). Against an older tree only
 * COCO's 80 classes can be named, as before.
 *
 * Copyright (c) 2026 PocketOS authors. License: see LICENSE (TBD).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vision_decode.h"
#include "vision_labels.h"
#include "vision_nms.h"
#include "vision_traffic.h"

#define MAX_CAND 256
#define MAX_DET 32

#ifdef VISION_LABELS_MAX
static struct vision_labels labels;
#endif
static uint32_t classes;

static const char *name_of(uint32_t cls)
{
#ifdef VISION_LABELS_MAX
    return vision_labels_name(&labels, classes, cls);
#else
    return vision_label(cls);
#endif
}

/* The model's names: its sidecar, or a compiled list for its count. 0, or 1
 * with the reason printed as JSON. */
static int load_names(const char *path)
{
#ifdef VISION_LABELS_MAX
    char text[VISION_LABELS_FILE_MAX + 1];
    char err[128] = "";
    size_t n = 0;

    if (path) {
        FILE *f = fopen(path, "rb");

        if (!f) {
            printf("{\"accepted\": false, \"names\": \"cannot read the labels file\"}\n");
            return 1;
        }
        n = fread(text, 1, sizeof(text), f);
        fclose(f);
        if (vision_labels_parse(text, n, &labels, err, sizeof(err)) != 0) {
            printf("{\"accepted\": false, \"names\": \"%s\"}\n", err);
            return 1;
        }
    }
    if (vision_labels_check(&labels, classes, err, sizeof(err)) != 0) {
        printf("{\"accepted\": false, \"names\": \"%s\"}\n", err);
        return 1;
    }
    return 0;
#else
    if (path || classes != 80) {
        printf("{\"accepted\": false, \"names\": \"this tree names COCO's 80 classes only (no .labels support)\"}\n");
        return 1;
    }
    return 0;
#endif
}

int main(int argc, char **argv)
{
    if (argc < 5) {
        fprintf(stderr, "usage: %s TENSOR.f32 IN_SIZE FRAME_W FRAME_H [CONF_PERMILLE [LABELS]]\n", argv[0]);
        return 2;
    }
    uint32_t in = (uint32_t)atoi(argv[2]);
    uint32_t rows = vision_decode_rows(in, in);
    FILE *f = fopen(argv[1], "rb");
    long bytes = -1;

    if (f && fseek(f, 0, SEEK_END) == 0) {
        bytes = ftell(f);
        rewind(f);
    }
    if (!f || rows == 0 || bytes <= 0 || bytes % (long)(sizeof(float) * rows) != 0 ||
        bytes / (long)(sizeof(float) * rows) < 5) {
        fprintf(stderr, "%s: not a [1][4 + classes][%u] float tensor\n", argv[1], rows);
        return 2;
    }
    uint32_t features = (uint32_t)(bytes / (long)(sizeof(float) * rows));
    size_t count = (size_t)features * rows;
    float *t = malloc(count * sizeof(float));

    classes = features - 4;
    if (!t || fread(t, sizeof(float), count, f) != count || fgetc(f) != EOF) {
        fprintf(stderr, "cannot read %zu floats from %s\n", count, argv[1]);
        return 2;
    }
    fclose(f);
    if (load_names(argc > 6 ? argv[6] : NULL) != 0) {
        free(t);
        return 1;
    }

    struct vision_decode_params p = {
        .in_w = in, .in_h = in, .classes = classes,
        .frame_w = (uint32_t)atoi(argv[3]), .frame_h = (uint32_t)atoi(argv[4]),
        .conf_min = (uint16_t)(argc > 5 ? atoi(argv[5]) : 350),
    };
    uint32_t dims[3] = {1, features, rows};
    struct vision_det cand[MAX_CAND], det[MAX_DET];
    uint32_t bad = 0;
    int n = vision_decode(t, count, dims, &p, cand, MAX_CAND, &bad);
    if (n < 0) {
        printf("{\"decode\": %d, \"accepted\": false}\n", n);
        free(t);
        return 1;
    }
    int k = vision_nms(cand, n, 650, det, MAX_DET);
    printf("{\"accepted\": true, \"classes\": %u, \"rows\": %u, \"bad_rows\": %u, \"candidates\": %d, \"dets\": [",
           classes, rows, bad, n);
    for (int i = 0; i < k; i++) {
        const char *name = name_of(det[i].cls);
        printf("%s{\"cls\": %u, \"label\": \"%s\", \"traffic\": \"%s\", \"conf\": %u, \"box\": [%d, %d, %d, %d]}",
               i ? ", " : "", det[i].cls, name, vision_traffic_name(vision_traffic_class_of(name)),
               det[i].conf, det[i].box.x, det[i].box.y, det[i].box.w, det[i].box.h);
    }
    printf("]}\n");
    free(t);
    return bad == 0 ? 0 : 1;
}
