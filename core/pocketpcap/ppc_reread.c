/*
 * A saved capture's session record, read back (R5). See ppc_reread.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_reread.h"

#include "ppc_report.h"

#include <cjson/cJSON.h>
#include <stdio.h>
#include <string.h>

static const char *const rr_names[PPC_RR_COUNT] = { "none",  "ok",       "bad",      "newer",
                                                    "other", "mismatch", "toolarge", "unreadable" };

const char *ppc_rr_name(unsigned status)
{
    return status < PPC_RR_COUNT ? rr_names[status] : "bad";
}

int ppc_rr_parse(const char *word)
{
    unsigned i;

    for (i = 0; word && i < PPC_RR_COUNT; i++) {
        if (strcmp(word, rr_names[i]) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* An object member that is an object. */
static const cJSON *obj(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);

    return cJSON_IsObject(v) ? v : NULL;
}

/* A whole, non-negative number below 2^53 (the record writes integers
 * only); -1 when the member is missing or not one. */
static int u64(const cJSON *o, const char *k, uint64_t *out)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
    double d;

    if (!cJSON_IsNumber(v)) {
        return -1;
    }
    d = v->valuedouble;
    if (!(d >= 0.0) || d > 9007199254740991.0 || d != (double)(uint64_t)d) {
        return -1;
    }
    *out = (uint64_t)d;
    return 0;
}

static const char *str(const cJSON *o, const char *k)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;

    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

/* An interface name as the helper writes one: letters, digits, '-', '_',
 * '.', at most PPC_IFACE_MAX - 1. Anything else is dropped. */
static void plain_name(const char *s, char *out, size_t n)
{
    size_t i;

    out[0] = '\0';
    if (!s || strlen(s) >= n || strlen(s) >= PPC_IFACE_MAX) {
        return;
    }
    for (i = 0; s[i]; i++) {
        char c = s[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
              c == '_' || c == '.')) {
            return;
        }
    }
    memcpy(out, s, i + 1);
}

/* "YYYY-MM-DDTHH:MM:SSZ" and nothing else. */
static void utc_form(const char *s, char *out, size_t n)
{
    static const char shape[] = "dddd-dd-ddTdd:dd:ddZ";
    size_t i;

    out[0] = '\0';
    if (!s || strlen(s) != sizeof(shape) - 1 || n < sizeof(shape)) {
        return;
    }
    for (i = 0; shape[i]; i++) {
        if (shape[i] == 'd' ? !(s[i] >= '0' && s[i] <= '9') : s[i] != shape[i]) {
            return;
        }
    }
    memcpy(out, s, sizeof(shape));
}

uint64_t ppc_utc_seconds(const char *s)
{
    char f[24];
    unsigned y, mo, d, h, mi, se;
    int64_t yy;
    int64_t era;
    unsigned yoe, doy, doe;
    int64_t days;

    utc_form(s, f, sizeof(f));
    if (!f[0] || sscanf(f, "%4u-%2u-%2uT%2u:%2u:%2uZ", &y, &mo, &d, &h, &mi, &se) != 6 || y < 1970 || mo < 1 || mo > 12 ||
        d < 1 || d > 31 || h > 23 || mi > 59 || se > 60) {
        return 0;
    }
    /* days from civil (H. Hinnant), proleptic Gregorian */
    yy = (int64_t)y - (mo <= 2 ? 1 : 0);
    era = yy / 400;
    yoe = (unsigned)(yy - era * 400);
    doy = (153u * (mo > 2 ? mo - 3u : mo + 9u) + 2u) / 5u + d - 1u;
    doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    days = era * 146097 + (int64_t)doe - 719468;
    return (uint64_t)days * 86400u + h * 3600u + mi * 60u + se;
}

static uint8_t reason_of(const char *s)
{
    static const struct {
        const char *w;
        uint8_t r;
    } map[] = {
        { "user", PPC_REASON_USER },   { "limit", PPC_REASON_LIMIT }, { "link", PPC_REASON_LINK },
        { "end", PPC_REASON_END },     { "error", PPC_REASON_ERROR },
        { "receiver", PPC_REASON_RECEIVER },
    };
    size_t i;

    for (i = 0; s && i < sizeof(map) / sizeof(map[0]); i++) {
        if (strcmp(s, map[i].w) == 0) {
            return map[i].r;
        }
    }
    return PPC_REASON_NONE;
}

enum ppc_rr ppc_reread_parse(const char *buf, size_t len, const char *pcap, struct ppc_reread *out)
{
    char want[PPC_SAVE_NAME];
    const cJSON *root;
    const cJSON *session;
    const cJSON *cap;
    const cJSON *cov;
    const cJSON *packets;
    const cJSON *bufo;
    const cJSON *marks;
    const cJSON *v;
    const char *s;
    uint64_t n;
    enum ppc_rr st = PPC_RR_BAD;

    memset(out, 0, sizeof(*out));
    out->keep = PPC_RR_KEEP_UNKNOWN;
    out->status = PPC_RR_BAD;
    if (!buf || len == 0) {
        return PPC_RR_BAD;
    }
    if (len > PPC_REPORT_MAX) {
        out->status = PPC_RR_TOOLARGE;
        return PPC_RR_TOOLARGE;
    }
    root = cJSON_ParseWithLength(buf, len);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete((cJSON *)root);
        return PPC_RR_BAD;
    }
    s = str(root, "schema");
    if (!s || strcmp(s, PPC_REPORT_SCHEMA) != 0 || u64(root, "schema_version", &n) != 0 || n == 0) {
        goto done;
    }
    if (n > PPC_REPORT_VERSION) {
        out->version = n > 255u ? 255u : (uint8_t)n;
        st = PPC_RR_NEWER;
        goto done;
    }
    out->version = (uint8_t)n;
    session = obj(root, "session");
    cap = obj(root, "capture");
    cov = obj(root, "coverage");
    packets = obj(root, "packets");
    bufo = obj(packets, "buffer");
    if (!session || !cap || !cov || !packets || !bufo) {
        goto done;
    }
    /* It must name the capture it is beside, as the helper names them. */
    s = str(session, "capture_file");
    if (!s || !ppc_save_name_ok(s)) {
        goto done;
    }
    snprintf(want, sizeof(want), "%s", pcap ? pcap : "");
    if (strcmp(s, want) != 0) {
        st = PPC_RR_OTHER;
        goto done;
    }
    if (u64(session, "capture_packets", &out->capture_packets) != 0 ||
        u64(session, "capture_bytes", &out->capture_bytes) != 0) {
        goto done;
    }
    /* Version 5 (EVIDENCE OUT) names the file's format; it must be the
     * name's. Versions 1 to 4 have no such key: their files are .pcap. */
    if (out->version >= 5) {
        size_t nl = strlen(want);
        int ng = nl > 7 && strcmp(want + nl - 7, ".pcapng") == 0;

        s = str(cap, "format");
        if (!s || strcmp(s, ng ? "pcapng" : "pcap") != 0) {
            goto done;
        }
    }
    s = str(cap, "medium");
    if (!s || (strcmp(s, "ethernet") != 0 && strcmp(s, "air") != 0)) {
        goto done;
    }
    out->air = strcmp(s, "air") == 0;
    s = str(cap, "keep");
    if (!s || (strcmp(s, "headers") != 0 && strcmp(s, "full") != 0)) {
        goto done;
    }
    out->keep = strcmp(s, "full") == 0 ? PPC_KEEP_FULL : PPC_KEEP_HEADERS;
    plain_name(str(cap, "interface"), out->iface, sizeof(out->iface));
    s = str(cap, "gateway_ipv4");
    if (s && strlen(s) < 16u) {
        unsigned g[4];
        char again[16];

        /* one spelling: read and written again, it is the same */
        if (sscanf(s, "%3u.%3u.%3u.%3u", &g[0], &g[1], &g[2], &g[3]) == 4 && g[0] < 224u && g[0] && g[1] < 256u && g[2] < 256u &&
            g[3] < 256u && snprintf(again, sizeof(again), "%u.%u.%u.%u", g[0], g[1], g[2], g[3]) > 0 && strcmp(again, s) == 0) {
            out->gw[0] = (uint8_t)g[0], out->gw[1] = (uint8_t)g[1], out->gw[2] = (uint8_t)g[2], out->gw[3] = (uint8_t)g[3];
            out->have_gw = 1;
        }
    }
    utc_form(str(cap, "started_utc"), out->started_utc, sizeof(out->started_utc));
    utc_form(str(cap, "stopped_utc"), out->stopped_utc, sizeof(out->stopped_utc));
    out->start_wall_s = ppc_utc_seconds(out->started_utc);
    out->stop_wall_s = ppc_utc_seconds(out->stopped_utc);
    /* How it was made (audit H2): said when the record says it, else not
     * known; none of them makes a record unreadable. */
    s = str(cap, "capture_filter");
    out->cfilter = PPC_RR_UNKNOWN;
    if (s) {
        int f = ppc_cfilter_parse(s);

        out->cfilter = f >= 0 && f < PPC_CFILTER_COUNT ? (uint8_t)f : PPC_RR_UNKNOWN;
    }
    s = str(cap, "source");
    out->live = s && strcmp(s, "interface") == 0 ? 1 : s && strcmp(s, "replay") == 0 ? 0 : PPC_RR_UNKNOWN;
    v = cJSON_GetObjectItemCaseSensitive(cap, "promiscuous");
    out->promisc = cJSON_IsBool(v) ? (uint8_t)(cJSON_IsTrue(v) ? 1 : 0) : PPC_RR_UNKNOWN;
    (void)u64(packets, "kernel_dropped", &out->kernel_dropped);
    (void)u64(packets, "interface_dropped", &out->interface_dropped);
    out->stopped_by = reason_of(str(cap, "stopped_by"));
    if (u64(cap, "duration_ms", &out->duration_ms) != 0) {
        goto done;
    }
    if (u64(cov, "frames_seen", &out->frames_seen) != 0 || u64(cov, "frames_lost", &out->frames_lost) != 0 ||
        u64(cov, "counted_only", &out->counted_only) != 0 || u64(cov, "held", &out->held) != 0) {
        goto done;
    }
    v = cJSON_GetObjectItemCaseSensitive(cov, "losses_known");
    if (!cJSON_IsBool(v)) {
        goto done;
    }
    out->losses_known = cJSON_IsTrue(v) ? 1 : 0;
    if (u64(bufo, "records_expired", &out->records_expired) != 0 ||
        u64(bufo, "bytes_expired", &out->bytes_expired) != 0) {
        goto done;
    }
    marks = cJSON_GetObjectItemCaseSensitive(root, "marks");
    if (cJSON_IsObject(marks)) {
        if (u64(marks, "total", &n) != 0 || n > UINT32_MAX) {
            goto done;
        }
        out->marks = (uint32_t)n;
    } else if (!cJSON_IsNull(marks)) {
        goto done;
    }
    st = PPC_RR_OK;
done:
    cJSON_Delete((cJSON *)root);
    if (st != PPC_RR_OK) {
        /* nothing half-read is kept */
        uint8_t version = out->version;

        memset(out, 0, sizeof(*out));
        out->keep = PPC_RR_KEEP_UNKNOWN;
        out->version = st == PPC_RR_NEWER ? version : 0;
    }
    out->status = (uint8_t)st;
    return st;
}

int ppc_reread_matches(struct ppc_reread *r, uint64_t packets, uint64_t bytes)
{
    if (r->status != PPC_RR_OK) {
        return 0;
    }
    if (r->capture_packets != packets || r->capture_bytes != bytes) {
        struct ppc_reread keep = *r;

        memset(r, 0, sizeof(*r));
        r->keep = PPC_RR_KEEP_UNKNOWN;
        r->version = keep.version;
        r->status = PPC_RR_MISMATCH;
        return 0;
    }
    return 1;
}
