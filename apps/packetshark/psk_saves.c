/*
 * PacketShark's saved captures: listing and deleting. See psk_saves.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "psk_saves.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define CLOCK_SET_FROM 1735689600 /* 2025-01-01: the clock counts as set from here */

static DIR *open_folder(void)
{
    char buf[512];
    const char *dir = ppc_captures_dir(buf, sizeof(buf));

    return dir ? opendir(dir) : NULL;
}

int psk_saves_list(struct psk_saved *out, int max, uint32_t *count, uint64_t *bytes)
{
    DIR *d = open_folder();
    struct dirent *e;
    uint32_t total = 0;
    uint64_t sum = 0;
    int n = 0;
    int scanned = 0;

    if (count) {
        *count = 0;
    }
    if (bytes) {
        *bytes = 0;
    }
    if (!d) {
        return 0;
    }
    while ((e = readdir(d)) != NULL && scanned < PSK_SAVES_SCAN) {
        struct stat sb;
        struct psk_saved s;
        int i;

        scanned++;
        /* Only the helper's own files: a regular file, not a link to one, and
         * not a second name of a file elsewhere (st_nlink 1). The capture
         * identity owns the folder and could plant either (ADR-016 rule 9). */
        if (!ppc_save_name_ok(e->d_name) || fstatat(dirfd(d), e->d_name, &sb, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(sb.st_mode) || sb.st_nlink != 1) {
            continue;
        }
        total++;
        sum += (uint64_t)sb.st_size;
        memset(&s, 0, sizeof(s));
        snprintf(s.name, sizeof(s.name), "%.*s", (int)sizeof(s.name) - 1, e->d_name);
        s.bytes = (uint64_t)sb.st_size;
        s.mtime = (int64_t)sb.st_mtime;
        /* Insert by date, the newest first, then by name so the order is
         * the same every time. */
        for (i = 0; i < n; i++) {
            if (s.mtime > out[i].mtime || (s.mtime == out[i].mtime && strcmp(s.name, out[i].name) > 0)) {
                break;
            }
        }
        if (i >= max) {
            continue;
        }
        if (n < max) {
            n++;
        }
        memmove(&out[i + 1], &out[i], (size_t)(n - 1 - i) * sizeof(out[0]));
        out[i] = s;
    }
    closedir(d);
    if (count) {
        *count = total;
    }
    if (bytes) {
        *bytes = sum;
    }
    return n;
}

/* Remove one entry of the folder by name, when it is a regular file, or for
 * folder a real and empty folder (a link is never followed: unlinkat removes
 * the name alone). 0, or -1. */
static int remove_entry(DIR *d, const char *name, bool folder)
{
    struct stat sb;

    if (fstatat(dirfd(d), name, &sb, AT_SYMLINK_NOFOLLOW) != 0 ||
        !(folder ? S_ISDIR(sb.st_mode) : S_ISREG(sb.st_mode))) {
        return -1;
    }
    return unlinkat(dirfd(d), name, folder ? AT_REMOVEDIR : 0) == 0 ? 0 : -1;
}

static int remove_named(DIR *d, const char *name)
{
    return remove_entry(d, name, false);
}

int psk_saves_delete(const char *name)
{
    char rec[PPC_SAVE_NAME];
    DIR *d;
    int rc;

    if (!ppc_save_name_ok(name)) {
        return -1;
    }
    d = open_folder();
    if (!d) {
        return -1;
    }
    rc = remove_named(d, name);
    /* Its session record goes with it (R1.0): the same name, .json. */
    if (rc == 0 && ppc_record_name_of(name, rec, sizeof(rec)) == 0 && ppc_record_name_ok(rec)) {
        remove_named(d, rec);
    }
    closedir(d);
    return rc;
}

/* ---- CAPTURES: captures and exports (EVIDENCE OUT) ------------------------------------------ */

static const struct {
    const char *ext;
    uint8_t format;
} file_exts[] = {
    { ".pcapng", PPC_XF_PCAPNG },
    { ".pcap", PPC_XF_PCAP },
    { ".csv", PPC_XF_CSV },
    { ".html", PPC_XF_REPORT },
};

static int ext_format(const char *name)
{
    const char *dot = name ? strrchr(name, '.') : NULL;
    size_t i;

    for (i = 0; dot && i < sizeof(file_exts) / sizeof(file_exts[0]); i++) {
        if (strcmp(dot, file_exts[i].ext) == 0) {
            return file_exts[i].format;
        }
    }
    return -1;
}

int psk_file_of(const char *name, struct psk_file *out)
{
    struct psk_file f;
    char place[PPC_REF_PLACE];
    int fmt = ext_format(name);

    memset(&f, 0, sizeof(f));
    if (name && ppc_rec_name_ok(name)) {
        /* a recording: a folder of packet files (RECORDER) */
        f.kind = PSK_FILE_RECORDING;
        f.scope = PPC_XS_ALL;
        fmt = PPC_XF_PCAPNG;
    } else if (name && ppc_ref_place_of(name, place, sizeof(place)) == 0) {
        /* a place's reference (ADR-016 amendment 14): the helper's own JSON */
        f.kind = PSK_FILE_REFERENCE;
        f.scope = PPC_XS_ALL;
        fmt = PPC_XF_REPORT;
    } else if (fmt < 0) {
        return -1;
    } else if (ppc_save_name_ok(name)) {
        /* a capture: pcapng or pcap (SAVE writes no table or report) */
        if (fmt != PPC_XF_PCAPNG && fmt != PPC_XF_PCAP) {
            return -1;
        }
        f.kind = PSK_FILE_CAPTURE;
        f.scope = PPC_XS_ALL;
    } else if (ppc_export_name_ok(name)) {
        /* an export: its scope is the word between its stamp and its extension */
        const char *dot = strrchr(name, '.');
        const char *dash = dot;
        unsigned s;

        while (dash > name && *dash != '-') {
            dash--;
        }
        f.kind = PSK_FILE_EXPORT;
        f.scope = PPC_XS_ALL;
        for (s = 0; s < PPC_XS_COUNT; s++) {
            const char *w = ppc_export_scope_word(s);
            size_t n = strlen(w);

            if ((size_t)(dot - dash - 1) == n && strncasecmp(dash + 1, w, n) == 0) {
                f.scope = (uint8_t)s;
            }
        }
    } else {
        return -1;
    }
    snprintf(f.name, sizeof(f.name), "%s", name);
    f.format = (uint8_t)fmt;
    if (out) {
        *out = f;
    }
    return 0;
}

/* Whether a capture's session record lies beside it: a regular file, never
 * followed through a link. */
static bool record_beside(DIR *d, const char *name)
{
    char rec[PPC_SAVE_NAME];
    struct stat sb;

    return ppc_record_name_of(name, rec, sizeof(rec)) == 0 && ppc_record_name_ok(rec) &&
           fstatat(dirfd(d), rec, &sb, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(sb.st_mode);
}

/* ---- recordings (RECORDER) ------------------------------------------------------------------ */

int64_t psk_rec_name_start(const char *name)
{
    int v[6];
    int n = 0;
    int64_t y;
    int64_t era;
    int64_t days;
    unsigned yoe;
    unsigned doy;

    if (!name || !ppc_rec_name_ok(name) ||
        sscanf(name + 10, "%4d%2d%2d-%2d%2d%2d%n", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &n) != 6 || n != 15 ||
        (name[25] != '\0' && name[25] != '-') || v[0] < 2025 || v[1] < 1 || v[1] > 12 || v[2] < 1 || v[2] > 31 ||
        v[3] > 23 || v[4] > 59 || v[5] > 60) {
        return 0;
    }
    /* the civil date as days since 1970 (UTC; no time zone is asked) */
    y = v[1] <= 2 ? v[0] - 1 : v[0];
    era = y / 400;
    yoe = (unsigned)(y - era * 400);
    doy = (153u * (unsigned)(v[1] + (v[1] > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)v[2] - 1u;
    days = era * 146097 + (int64_t)(yoe * 365u + yoe / 4u - yoe / 100u + doy) - 719468;
    return days * 86400 + v[3] * 3600 + v[4] * 60 + v[5];
}

/* A recording's folder, when the name is a real folder here: opened by its
 * path and then held against what the name is in the captures folder itself,
 * so a link, or a name changed meanwhile, opens nothing. NULL otherwise. */
static DIR *open_recording(DIR *captures, const char *name)
{
    char buf[512];
    char path[512 + PPC_REC_NAME + 2];
    const char *dir = ppc_captures_dir(buf, sizeof(buf));
    struct stat as_named;
    struct stat opened;
    DIR *d;

    if (!dir || !ppc_rec_name_ok(name) || fstatat(dirfd(captures), name, &as_named, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISDIR(as_named.st_mode)) {
        return NULL;
    }
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    d = opendir(path);
    if (d && (fstat(dirfd(d), &opened) != 0 || opened.st_dev != as_named.st_dev || opened.st_ino != as_named.st_ino)) {
        closedir(d);
        d = NULL;
    }
    return d;
}

/* What an entry of a recording's folder is: a packet file (whole, or with
 * *part still open), its journal, or not the recorder's. */
enum rec_entry { REC_FOREIGN = 0, REC_SEG, REC_JOURNAL };

static enum rec_entry rec_entry_of(DIR *d, const char *name, struct stat *sb, int *part)
{
    *part = 0;
    if (fstatat(dirfd(d), name, sb, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(sb->st_mode) || sb->st_nlink != 1) {
        return REC_FOREIGN;
    }
    if (strcmp(name, PPC_REC_JOURNAL_FILE) == 0) {
        return REC_JOURNAL;
    }
    return ppc_rec_seg_of(name, part) ? REC_SEG : REC_FOREIGN;
}

/* What names, sizes and dates tell of a recording: its size, its files, its
 * start and about how long it is. newest (may be NULL): when anything in it
 * was last written. false when nothing in it is the recorder's: no recording
 * (what a delete left that was not ours to remove). */
static bool rec_measure(DIR *d, struct psk_file *f, int64_t *newest)
{
    struct dirent *e;
    int64_t start = psk_rec_name_start(f->name);
    int64_t last = 0;    /* the newest packet file's date, and the one before it */
    int64_t prev = 0;
    int64_t any = 0;
    int scanned = 0;
    bool ours = false;

    while ((e = readdir(d)) != NULL && scanned++ < PSK_REC_SCAN) {
        struct stat sb;
        int part;
        enum rec_entry k = rec_entry_of(d, e->d_name, &sb, &part);
        int64_t at = (int64_t)sb.st_mtime;

        if (k == REC_FOREIGN) {
            continue;
        }
        ours = true;
        f->bytes += (uint64_t)sb.st_size;
        any = at > any ? at : any;
        if (k != REC_SEG) {
            continue;
        }
        f->segs++;
        f->unclosed |= part != 0;
        if (at > last) {
            prev = last;
            last = at;
        } else if (at > prev) {
            prev = at;
        }
    }
    if (start && last > start && last - start <= (int64_t)PPC_REC_LIMIT_MAX_S + PSK_REC_SEG_S &&
        last - (prev > start ? prev : start) <= PSK_REC_SEG_S + 60) {
        f->dur_s = (uint32_t)(last - start);
    }
    f->mtime = start ? start : any;
    if (newest) {
        *newest = any;
    }
    return ours;
}

unsigned psk_rec_delete(const char *name, const char *writing, int64_t now, char *foreign, size_t foreignlen)
{
    DIR *captures;
    DIR *d;
    struct dirent *e;
    struct psk_file f;
    int64_t newest = 0;
    unsigned out = PSK_RDEL_GONE;
    int pass;

    if (foreign && foreignlen) {
        foreign[0] = '\0';
    }
    if (!name || !ppc_rec_name_ok(name)) {
        return PSK_RDEL_FAILED;
    }
    if (writing && strcmp(writing, name) == 0) {
        return PSK_RDEL_WRITING;
    }
    captures = open_folder();
    d = captures ? open_recording(captures, name) : NULL;
    if (!d) {
        if (captures) {
            closedir(captures);
        }
        return PSK_RDEL_FAILED;
    }
    memset(&f, 0, sizeof(f));
    snprintf(f.name, sizeof(f.name), "%s", name);
    rec_measure(d, &f, &newest);
    if (f.unclosed && newest - now < PSK_REC_WRITING_S && now - newest < PSK_REC_WRITING_S) {
        /* a writer outlives its helper by the time it takes to close the
         * open file (rule 65): not this app's any more, and still at work */
        out = PSK_RDEL_WRITING;
    }
    /* The packet files first and the journal last, so one cut short is a
     * recording with fewer files and not files without a recording. */
    for (pass = 0; pass < 2 && out != PSK_RDEL_WRITING; pass++) {
        rewinddir(d);
        while ((e = readdir(d)) != NULL) {
            struct stat sb;
            int part;
            enum rec_entry k;

            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
                continue;
            }
            k = rec_entry_of(d, e->d_name, &sb, &part);
            if (k == REC_FOREIGN) {
                if (out == PSK_RDEL_GONE && foreign && foreignlen) {
                    size_t i;

                    for (i = 0; i + 1 < foreignlen && e->d_name[i]; i++) {
                        foreign[i] = e->d_name[i] >= ' ' && e->d_name[i] < 0x7f ? e->d_name[i] : '?';
                    }
                    foreign[i] = '\0';
                }
                out = out == PSK_RDEL_GONE ? PSK_RDEL_LEFT : out;
            } else if ((k == REC_SEG) == (pass == 0) && remove_entry(d, e->d_name, false) != 0) {
                out = PSK_RDEL_FAILED;
            }
        }
    }
    closedir(d);
    if (out == PSK_RDEL_GONE && remove_entry(captures, name, true) != 0) {
        out = PSK_RDEL_FAILED;
    }
    closedir(captures);
    return out;
}

bool psk_saves_free(uint64_t *bytes)
{
    char buf[512];
    const char *dir = ppc_captures_dir(buf, sizeof(buf));
    struct statvfs vs;
    char *slash;

    if (!dir) {
        return false;
    }
    /* the folder, or the nearest one above it that is there */
    while (statvfs(buf, &vs) != 0) {
        slash = strrchr(buf, '/');
        if (!slash || slash == buf) {
            return false;
        }
        *slash = '\0';
    }
    *bytes = (uint64_t)vs.f_bavail * (uint64_t)vs.f_frsize;
    return true;
}

static bool shows(unsigned show, unsigned kind)
{
    return show == PSK_FILES_ALL || (show == PSK_FILES_CAPTURES && kind == PSK_FILE_CAPTURE) ||
           (show == PSK_FILES_EXPORTS && kind == PSK_FILE_EXPORT) ||
           (show == PSK_FILES_RECORDINGS && kind == PSK_FILE_RECORDING) ||
           (show == PSK_FILES_REFERENCES && kind == PSK_FILE_REFERENCE);
}

#define PSK_DATED_FROM 1735689600 /* 2025-01-01T00:00:00Z: a clock that reads less was not set (docs/api/system.md) */

static bool files_before(const struct psk_file *a, const struct psk_file *b)
{
    bool ua = a->mtime < PSK_DATED_FROM;
    bool ub = b->mtime < PSK_DATED_FROM;

    if (ua != ub) {
        return ua; /* undated first */
    }
    return a->mtime > b->mtime || (a->mtime == b->mtime && strcmp(a->name, b->name) > 0);
}

int psk_files_list(struct psk_file *out, int max, unsigned show, struct psk_files_totals *t)
{
    DIR *d = open_folder();
    struct dirent *e;
    struct psk_files_totals tot;
    int n = 0;
    int scanned = 0;

    memset(&tot, 0, sizeof(tot));
    if (t) {
        *t = tot;
    }
    if (!d) {
        return 0;
    }
    {
        struct statvfs vs;

        if (fstatvfs(dirfd(d), &vs) == 0) {
            tot.free_known = true;
            tot.free_bytes = (uint64_t)vs.f_bavail * (uint64_t)vs.f_frsize;
        }
    }
    while ((e = readdir(d)) != NULL && scanned < PSK_SAVES_SCAN) {
        struct stat sb;
        struct psk_file f;
        int i;

        scanned++;
        if (psk_file_of(e->d_name, &f) != 0) {
            continue;
        }
        if (f.kind == PSK_FILE_RECORDING) {
            /* a recording: a real folder, measured by what is in it */
            DIR *rd = open_recording(d, f.name);
            bool ours = rd && rec_measure(rd, &f, NULL);

            if (rd) {
                closedir(rd);
            }
            if (!ours) {
                continue;
            }
            tot.recordings++;
            tot.rec_bytes += f.bytes;
        } else {
            /* The helper's own files alone, as the saved captures' (a
             * regular file of one name, never a link). */
            if (fstatat(dirfd(d), e->d_name, &sb, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(sb.st_mode) ||
                sb.st_nlink != 1) {
                continue;
            }
            if (f.kind == PSK_FILE_CAPTURE) {
                tot.captures++;
            } else if (f.kind == PSK_FILE_REFERENCE) {
                tot.references++;
            } else {
                tot.exports++;
            }
            f.bytes = (uint64_t)sb.st_size;
            f.mtime = (int64_t)sb.st_mtime;
            f.record = f.kind == PSK_FILE_CAPTURE && record_beside(d, f.name);
        }
        tot.bytes += f.bytes;
        if (!shows(show, f.kind)) {
            continue;
        }
        /* the newest first, then by name, so the order is the same every
         * time. A file dated before the clock can have been set (2025) was
         * written while it was not: its age is not known, and it may be the
         * newest of all, so it comes first rather than falling off the end
         * of a list that says it holds the newest (audit M4). */
        for (i = 0; i < n; i++) {
            if (files_before(&f, &out[i])) {
                break;
            }
        }
        if (i >= max) {
            continue;
        }
        if (n < max) {
            n++;
        }
        memmove(&out[i + 1], &out[i], (size_t)(n - 1 - i) * sizeof(out[0]));
        out[i] = f;
    }
    closedir(d);
    if (t) {
        *t = tot;
    }
    return n;
}

int psk_files_delete(const char *name)
{
    struct psk_file f;
    DIR *d;
    int rc;

    if (!name || psk_file_of(name, &f) != 0) {
        return -1;
    }
    if (f.kind == PSK_FILE_RECORDING) {
        return -1; /* whole, or not at all: psk_rec_delete() */
    }
    if (f.kind == PSK_FILE_CAPTURE) {
        return psk_saves_delete(name); /* with its session record */
    }
    d = open_folder();
    if (!d) {
        return -1;
    }
    rc = remove_named(d, name); /* an export and a reference have no record */
    closedir(d);
    return rc;
}

const char *psk_saves_age(int64_t mtime, int64_t now, char *buf, size_t buflen)
{
    int64_t s = now - mtime;

    if (mtime < CLOCK_SET_FROM || now < CLOCK_SET_FROM || s < 0) {
        snprintf(buf, buflen, "%s", "");
    } else if (s < 60) {
        snprintf(buf, buflen, "JUST NOW");
    } else if (s < 3600) {
        snprintf(buf, buflen, "%lld MIN AGO", (long long)(s / 60));
    } else if (s < 86400) {
        snprintf(buf, buflen, "%lld H AGO", (long long)(s / 3600));
    } else {
        snprintf(buf, buflen, "%lld D AGO", (long long)(s / 86400));
    }
    return buf;
}
