/*
 * A detector's class names (vision_labels.h): the sidecar's path beside the
 * model; its parser takes one protocol-safe name per line and refuses
 * anything else with the line named; a model is named from its own sidecar
 * only when the sidecar names exactly its classes, from COCO or Objects365
 * only without one, and refused otherwise; the names handed out keep
 * vision_label's guarantees (never NULL, at most 20 characters, one word);
 * and ANIMALS 7's own list maps onto no traffic class.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketvision/vision_labels.h"
#include "pocketvision/vision_traffic.h"

#include <stdio.h>
#include <string.h>

static int checks;
static int failed;

static void check(const char *name, int ok)
{
    checks++;
    if (ok) {
        printf("ok   %s\n", name);
    } else {
        printf("FAIL %s\n", name);
        failed++;
    }
}

static int parse(const char *text, struct vision_labels *l, char *err, size_t errlen)
{
    err[0] = '\0';
    return vision_labels_parse(text, strlen(text), l, err, errlen);
}

static bool safe(const char *s)
{
    size_t len = s ? strlen(s) : 0;

    return s && len > 0 && len <= VISION_LABEL_LEN && strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789-?") == len;
}

static void test_path(void)
{
    char out[64];

    check("the sidecar replaces .kmodel",
          vision_labels_path("/usr/share/doors/vision/det-animals7-yolox-tiny-416.kmodel", out, sizeof(out)) == 0 &&
              strcmp(out, "/usr/share/doors/vision/det-animals7-yolox-tiny-416.labels") == 0);
    check("a path without .kmodel gets .labels added",
          vision_labels_path("/tmp/model.bin", out, sizeof(out)) == 0 && strcmp(out, "/tmp/model.bin.labels") == 0);
    check("a bare .kmodel is a name, not an extension", vision_labels_path(".kmodel", out, sizeof(out)) == 0 &&
                                                            strcmp(out, ".kmodel.labels") == 0);
    check("a path that does not fit is refused, the buffer left empty",
          vision_labels_path("/a/b/c.kmodel", out, 9) == -1 && out[0] == '\0');
    check("it just fits", vision_labels_path("/c.kmodel", out, 10) == 0 && strcmp(out, "/c.labels") == 0);
    check("an empty or missing path is refused",
          vision_labels_path("", out, sizeof(out)) == -1 && vision_labels_path(NULL, out, sizeof(out)) == -1);
}

static void test_parse(void)
{
    struct vision_labels l;
    char err[96];
    char big[VISION_LABELS_FILE_MAX + 2];
    char many[VISION_LABELS_MAX * 8 + 16];
    size_t off = 0;
    int i;

    check("ANIMALS 7's list parses in order",
          parse("cat\ndog\ndeer\nhare\nfox\nbird\nsquirrel\n", &l, err, sizeof(err)) == 0 && l.count == 7 &&
              strcmp(l.names[0], "cat") == 0 && strcmp(l.names[3], "hare") == 0 &&
              strcmp(l.names[6], "squirrel") == 0);
    check("CRLF, no final newline, blank lines and comments",
          parse("# animals7 R1\r\ncat\r\n\r\ndog\r\n# end\r\nbird", &l, err, sizeof(err)) == 0 && l.count == 3 &&
              strcmp(l.names[1], "dog") == 0 && strcmp(l.names[2], "bird") == 0);
    check("a name of 20 characters is taken",
          parse("abcdefghijklmnopqrst\n", &l, err, sizeof(err)) == 0 && l.count == 1 &&
              strlen(l.names[0]) == 20);
    check("21 characters are refused, with the line",
          parse("cat\nabcdefghijklmnopqrstu\n", &l, err, sizeof(err)) == -1 && l.count == 0 &&
              strstr(err, "line 2") != NULL);
    check("a space is refused (one protocol word)",
          parse("cat\nred fox\n", &l, err, sizeof(err)) == -1 && strstr(err, "line 2") != NULL);
    check("upper case is refused", parse("Cat\n", &l, err, sizeof(err)) == -1 && strstr(err, "line 1") != NULL);
    check("a colon is refused (det lines split on it)", parse("c:t\n", &l, err, sizeof(err)) == -1);
    check("a tab or leading space is refused", parse("\tcat\n", &l, err, sizeof(err)) == -1 &&
                                                   parse(" cat\n", &l, err, sizeof(err)) == -1);
    check("a name twice is refused", parse("cat\ndog\ncat\n", &l, err, sizeof(err)) == -1 &&
                                         strstr(err, "line 3") != NULL && strstr(err, "twice") != NULL);
    check("a file of no names is refused", parse("# nothing\n\n", &l, err, sizeof(err)) == -1 && l.count == 0 &&
                                               strstr(err, "no names") != NULL);
    check("an empty file is refused", parse("", &l, err, sizeof(err)) == -1);
    for (i = 0; i <= VISION_LABELS_MAX; i++) {
        off += (size_t)snprintf(many + off, sizeof(many) - off, "c%d\n", i);
    }
    check("65 names are refused", parse(many, &l, err, sizeof(err)) == -1 && strstr(err, "64") != NULL);
    many[off - 4] = '\0'; /* drop "c64\n" */
    check("64 names are taken", parse(many, &l, err, sizeof(err)) == 0 && l.count == VISION_LABELS_MAX &&
                                    strcmp(l.names[63], "c63") == 0);
    memset(big, '#', sizeof(big));
    big[sizeof(big) - 1] = '\0';
    check("a file over the bound is refused unread",
          vision_labels_parse(big, sizeof(big) - 1, &l, err, sizeof(err)) == -1 && strstr(err, "4096") != NULL);
    check("a NUL in the file is refused as a character",
          vision_labels_parse("cat\0dog\n", 8, &l, err, sizeof(err)) == -1);
    check("a short error buffer is cut, never overrun",
          (err[0] = 'x', parse("cat\ncat\n", &l, err, 6) == -1) && strlen(err) == 5);
    check("no error buffer at all is fine", vision_labels_parse("A", 1, &l, NULL, 0) == -1);
}

static void test_check(void)
{
    struct vision_labels l;
    struct vision_labels none = { 0 };
    char err[96];

    parse("cat\ndog\ndeer\nhare\nfox\nbird\nsquirrel\n", &l, err, sizeof(err));
    err[0] = '\0';
    check("a sidecar that names the model's classes is taken", vision_labels_check(&l, 7, err, sizeof(err)) == 0);
    check("a sidecar of 7 for a model of 80 is refused, saying both",
          vision_labels_check(&l, 80, err, sizeof(err)) == -1 && strstr(err, "7 names") != NULL &&
              strstr(err, "80 classes") != NULL);
    check("no sidecar: 80 classes are COCO's", vision_labels_check(NULL, 80, err, sizeof(err)) == 0 &&
                                                   vision_labels_check(&none, 80, err, sizeof(err)) == 0);
    check("no sidecar: 365 classes are Objects365's", vision_labels_check(NULL, 365, err, sizeof(err)) == 0);
    check("no sidecar and 7 classes: refused, never named from COCO",
          vision_labels_check(NULL, 7, err, sizeof(err)) == -1 && strstr(err, "7 classes") != NULL &&
              strstr(err, ".labels") != NULL);
}

static void test_names(void)
{
    struct vision_labels l;
    char err[96];
    bool ok = true;
    uint32_t c;

    parse("cat\ndog\ndeer\nhare\nfox\nbird\nsquirrel\n", &l, err, sizeof(err));
    check("ANIMALS 7 is named from its sidecar", strcmp(vision_labels_name(&l, 7, 0), "cat") == 0 &&
                                                     strcmp(vision_labels_name(&l, 7, 5), "bird") == 0 &&
                                                     strcmp(vision_labels_name(&l, 7, 6), "squirrel") == 0);
    check("past its classes: ?", strcmp(vision_labels_name(&l, 7, 7), "?") == 0 &&
                                     strcmp(vision_labels_name(&l, 7, 0xffffffffu), "?") == 0);
    check("a sidecar that does not match the classes is not used",
          strcmp(vision_labels_name(&l, 80, 0), "person") == 0);
    check("no sidecar: COCO for 80, Objects365 for 365",
          strcmp(vision_labels_name(NULL, 80, 15), "cat") == 0 &&
              strcmp(vision_labels_name(NULL, 365, 2), "chair") == 0);
    for (c = 0; c < 400; c++) {
        ok = ok && safe(vision_labels_name(&l, 7, c)) && safe(vision_labels_name(NULL, 80, c)) &&
             safe(vision_labels_name(NULL, 365, c)) && safe(vision_labels_name(NULL, 7, c));
    }
    check("every name handed out is one word of at most 20, never NULL", ok);
}

static const struct vision_labels *traffic_labels;

static const char *traffic_name(uint32_t cls)
{
    return vision_labels_name(traffic_labels, traffic_labels->count, cls);
}

static void test_traffic(void)
{
    struct vision_labels l;
    struct vision_traffic tf;
    char err[96];
    bool none = true;
    uint32_t c;

    parse("cat\ndog\ndeer\nhare\nfox\nbird\nsquirrel\n", &l, err, sizeof(err));
    traffic_labels = &l;
    vision_traffic_init(&tf);
    vision_traffic_map_names(&tf, l.count, traffic_name);
    for (c = 0; c < l.count; c++) {
        none = none && !vision_traffic_wanted(&tf, c);
    }
    check("ANIMALS 7's classes map onto no traffic class", none && tf.classes == 7);
    parse("bird\ncar\n", &l, err, sizeof(err));
    vision_traffic_init(&tf);
    vision_traffic_map_names(&tf, l.count, traffic_name);
    check("a sidecar's car is traffic, by name",
          !vision_traffic_wanted(&tf, 0) && vision_traffic_class(&tf, 1) == VISION_TRAFFIC_CAR);
}

/* The list install-model.sh --animals7 puts beside the model: the release's
 * seven classes in the order of its scores (model.onnx.json). Read from the
 * tree, as the helper reads the installed copy. */
static void test_animals7_file(void)
{
    static const char *const order[] = { "cat", "dog", "deer", "hare", "fox", "bird", "squirrel" };
    char text[VISION_LABELS_FILE_MAX + 1];
    struct vision_labels l;
    char err[96] = "";
    size_t n = 0;
    bool same = true;
    FILE *f = fopen("tools/vision/animals7.labels", "rb");
    int i;

    if (f) {
        n = fread(text, 1, sizeof(text), f);
        fclose(f);
    }
    check("tools/vision/animals7.labels is there", f != NULL && n > 0);
    check("and parses", vision_labels_parse(text, n, &l, err, sizeof(err)) == 0 && l.count == 7 &&
                            vision_labels_check(&l, 7, err, sizeof(err)) == 0);
    for (i = 0; i < 7; i++) {
        same = same && strcmp(l.names[i], order[i]) == 0;
    }
    check("in the release's order: cat dog deer hare fox bird squirrel", same);
}

int main(void)
{
    test_path();
    test_parse();
    test_check();
    test_names();
    test_traffic();
    test_animals7_file();
    printf("vision_labels_test: %d checks, %d failure(s)\n", checks, failed);
    return failed > 0;
}
