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

/* Remove one entry of the folder by name, when it is a regular file (a link
 * is never followed: unlinkat removes the name alone). 0, or -1. */
static int remove_named(DIR *d, const char *name)
{
    struct stat sb;

    if (fstatat(dirfd(d), name, &sb, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(sb.st_mode)) {
        return -1;
    }
    return unlinkat(dirfd(d), name, 0) == 0 ? 0 : -1;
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
    int fmt = ext_format(name);

    memset(&f, 0, sizeof(f));
    if (fmt < 0) {
        return -1;
    }
    if (ppc_save_name_ok(name)) {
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
        /* The helper's own files alone, as the saved captures' (a regular
         * file of one name, never a link). */
        if (psk_file_of(e->d_name, &f) != 0 || fstatat(dirfd(d), e->d_name, &sb, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(sb.st_mode) || sb.st_nlink != 1) {
            continue;
        }
        if (f.kind == PSK_FILE_CAPTURE) {
            tot.captures++;
        } else {
            tot.exports++;
        }
        tot.bytes += (uint64_t)sb.st_size;
        if ((show == PSK_FILES_CAPTURES && f.kind != PSK_FILE_CAPTURE) ||
            (show == PSK_FILES_EXPORTS && f.kind != PSK_FILE_EXPORT)) {
            continue;
        }
        f.bytes = (uint64_t)sb.st_size;
        f.mtime = (int64_t)sb.st_mtime;
        f.record = f.kind == PSK_FILE_CAPTURE && record_beside(d, f.name);
        /* the newest first, then by name, so the order is the same every time */
        for (i = 0; i < n; i++) {
            if (f.mtime > out[i].mtime || (f.mtime == out[i].mtime && strcmp(f.name, out[i].name) > 0)) {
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
    if (f.kind == PSK_FILE_CAPTURE) {
        return psk_saves_delete(name); /* with its session record */
    }
    d = open_folder();
    if (!d) {
        return -1;
    }
    rc = remove_named(d, name); /* an export has no record */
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
