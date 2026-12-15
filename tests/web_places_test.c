/*
 * Browser 2.0's history and settings files (core/web/web_places.h): what is
 * kept and in what order, the bound, what a damaged, hostile or unreadable
 * file does, permissions, and the bookmark calls web_store.h lacks.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "web/web_places.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");

    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static const char *read_all(const char *path)
{
    static char buf[8192];
    FILE *f = fopen(path, "r");
    size_t n = 0;

    if (f) {
        n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
    }
    buf[n] = '\0';
    return buf;
}

int main(void)
{
    char dir[] = "/tmp/web_places_test.XXXXXX";
    char path[256];
    char link[256];
    char url[64];
    struct web_visits vs;
    struct web_visits back;
    struct web_prefs p;
    struct web_store st;
    struct stat sb;
    char *data;
    size_t len;
    int i;

    if (!mkdtemp(dir)) {
        return 1;
    }
    snprintf(path, sizeof(path), "%s/browser/history", dir);

    /* ---- visits ------------------------------------------------------------------ */
    web_visits_init(&vs);
    web_visits_add(&vs, "https://a.example/", "A", 1800000000);
    web_visits_add(&vs, "https://b.example/x?y=1", "B\tpage\n", 1800000100);
    web_visits_add(&vs, "http://c.example/", "", 0);
    check("pages are kept newest first", vs.n == 3 && strcmp(vs.v[0].url, "http://c.example/") == 0 &&
                                             strcmp(vs.v[2].url, "https://a.example/") == 0 && vs.dirty);
    check("a title is kept on one line", strcmp(vs.v[1].title, "B page") == 0);
    web_visits_add(&vs, "https://a.example/", "A again", 1800000200);
    check("a page opened again moves to the front, once",
          vs.n == 3 && strcmp(vs.v[0].url, "https://a.example/") == 0 && strcmp(vs.v[0].title, "A again") == 0 &&
              vs.v[0].when == 1800000200);
    web_visits_add(&vs, "about:home", "Start", 1);
    web_visits_add(&vs, "file:///etc/passwd", "x", 1);
    web_visits_add(&vs, "javascript:alert(1)", "x", 1);
    web_visits_add(&vs, NULL, "x", 1);
    check("only http and https pages are history", vs.n == 3);
    check("it saves", web_visits_save(&vs, path) == 0 && !vs.dirty);
    check("as a private file in a private directory",
          stat(path, &sb) == 0 && (sb.st_mode & 0777) == 0600 &&
              (snprintf(link, sizeof(link), "%s/browser", dir), stat(link, &sb) == 0) && (sb.st_mode & 0777) == 0700);
    check("in the format the header says",
          strcmp(read_all(path), "doors-browser-history 1\n"
                                 "1800000200\thttps://a.example/\tA again\n"
                                 "0\thttp://c.example/\t\n"
                                 "1800000100\thttps://b.example/x?y=1\tB page\n") == 0);
    web_visits_init(&back);
    check("and loads back the same", web_visits_load(&back, path) == 0 && back.n == 3 && !back.dirty &&
                                         strcmp(back.v[0].title, "A again") == 0 && back.v[1].when == 0 &&
                                         strcmp(back.v[2].url, "https://b.example/x?y=1") == 0);
    web_visits_remove(&back, 1);
    check("one page can be removed", back.n == 2 && strcmp(back.v[1].title, "B page") == 0 && back.dirty);
    web_visits_remove(&back, 7);
    web_visits_remove(&back, -1);
    check("a page that is not there cannot", back.n == 2);
    web_visits_clear(&back);
    check("or all of them", back.n == 0);
    web_visits_free(&back);

    for (i = 0; i < WEB_VISITS_MAX + 50; i++) {
        snprintf(url, sizeof(url), "https://many.example/%d", i);
        web_visits_add(&vs, url, "n", 1800000000 + i);
    }
    snprintf(url, sizeof(url), "https://many.example/%d", WEB_VISITS_MAX + 49);
    check("history is bounded: the oldest go", vs.n == WEB_VISITS_MAX && strcmp(vs.v[0].url, url) == 0);
    check("a full history still saves", web_visits_save(&vs, path) == 0);
    web_visits_init(&back);
    check("and loads whole", web_visits_load(&back, path) == 0 && back.n == WEB_VISITS_MAX &&
                                 strcmp(back.v[0].url, url) == 0);
    web_visits_free(&back);

    write_text(path, "doors-browser-history 1\n"
                     "1800000000\thttps://ok.example/\tOk\n"
                     "junk line\n"
                     "x\thttps://badtime.example/\tT\n"
                     "-5\thttps://neg.example/\tT\n"
                     "1800000001\tfile:///etc/passwd\tPlanted\n"
                     "1800000002\tjavascript:alert(1)\tPlanted\n"
                     "1800000003\tabout:home\tStart\n"
                     "1800000004\thttps://also.example/\n");
    web_visits_init(&back);
    check("a damaged or planted line is skipped, the rest kept",
          web_visits_load(&back, path) == 0 && back.n == 2 && strcmp(back.v[0].url, "https://ok.example/") == 0 &&
              strcmp(back.v[1].url, "https://also.example/") == 0);
    write_text(path, "doors-browser-history 9\n1\thttps://ok.example/\tOk\n");
    check("another version is not used", web_visits_load(&back, path) != 0 && back.n == 0 && !back.unreadable);
    write_text(path, "");
    check("an empty file is not a history", web_visits_load(&back, path) != 0 && back.n == 0);
    unlink(path);
    check("a missing file is an empty history", web_visits_load(&back, path) != 0 && back.n == 0 && !back.unreadable);
    snprintf(link, sizeof(link), "%s/real", dir);
    write_text(link, "doors-browser-history 1\n1\thttps://via-link.example/\tL\n");
    check("a symbolic link is never read", symlink(link, path) == 0 && web_visits_load(&back, path) != 0 &&
                                               back.n == 0);
    web_visits_add(&back, "https://new.example/", "N", 5);
    check("and never written through", web_visits_save(&back, path) == 0 && lstat(path, &sb) == 0 &&
                                           S_ISREG(sb.st_mode) && strstr(read_all(link), "via-link") != NULL);
    web_visits_free(&back);
    if (geteuid() != 0) {
        write_text(path, "doors-browser-history 1\n1\thttps://kept.example/\tK\n");
        chmod(path, 0000);
        web_visits_init(&back);
        check("a file that cannot be read is left alone", web_visits_load(&back, path) != 0 && back.unreadable);
        web_visits_add(&back, "https://new.example/", "N", 5);
        check("nothing is saved over it", web_visits_save(&back, path) == 0);
        chmod(path, 0600);
        check("so what was in it is still there", strstr(read_all(path), "kept.example") != NULL);
        web_visits_free(&back);
    }
    web_visits_free(&vs);

    /* ---- prefs ------------------------------------------------------------------- */
    snprintf(path, sizeof(path), "%s/browser/prefs", dir);
    web_prefs_load(&p, path);
    check("the defaults: standard text, pictures on", p.text_size == WEB_TEXT_SIZE_DEFAULT && p.images);
    p.text_size = 3;
    p.images = false;
    check("settings save", web_prefs_save(&p, path) == 0 && stat(path, &sb) == 0 && (sb.st_mode & 0777) == 0600);
    web_prefs_defaults(&p);
    web_prefs_load(&p, path);
    check("and load", p.text_size == 3 && !p.images);
    write_text(path, "doors-browser-prefs 1\ntext_size\t9\nimages\tyes\nsearch\thttps://evil.example/?q=\n");
    web_prefs_load(&p, path);
    check("values out of range are the defaults; there is no search provider to set",
          p.text_size == WEB_TEXT_SIZE_DEFAULT && p.images);
    write_text(path, "something else\ntext_size\t0\n");
    web_prefs_load(&p, path);
    check("another file is not settings", p.text_size == WEB_TEXT_SIZE_DEFAULT);

    /* ---- files ------------------------------------------------------------------- */
    snprintf(path, sizeof(path), "%s/f", dir);
    write_text(path, "abc");
    check("a small file reads whole", web_file_read(path, 16, &data, &len) == WEB_FILE_OK && len == 3 &&
                                          strcmp(data, "abc") == 0);
    free(data);
    check("a file past its limit is refused", web_file_read(path, 2, &data, &len) == WEB_FILE_BAD && !data);
    check("a directory is not a file", web_file_read(dir, 16, &data, &len) != WEB_FILE_OK);
    {
        FILE *f = fopen(path, "w");

        fwrite("a\0b", 1, 3, f);
        fclose(f);
    }
    check("a NUL byte is refused", web_file_read(path, 16, &data, &len) == WEB_FILE_BAD);
    web_file_remove(path);
    check("a file is removed", web_file_read(path, 16, &data, &len) == WEB_FILE_MISSING);

    /* ---- bookmarks --------------------------------------------------------------- */
    memset(&st, 0, sizeof(st));
    for (i = 0; i < 4; i++) {
        snprintf(st.bookmark[i].url, sizeof(st.bookmark[i].url), "https://%d.example/", i);
        snprintf(st.bookmark[i].title, sizeof(st.bookmark[i].title), "B%d", i);
    }
    st.nbookmark = 4;
    web_store_move_bookmark(&st, 3, 0);
    check("a bookmark moves up", strcmp(st.bookmark[0].title, "B3") == 0 && strcmp(st.bookmark[1].title, "B0") == 0 &&
                                     strcmp(st.bookmark[3].title, "B2") == 0);
    web_store_move_bookmark(&st, 0, 2);
    check("and down", strcmp(st.bookmark[0].title, "B0") == 0 && strcmp(st.bookmark[2].title, "B3") == 0);
    web_store_move_bookmark(&st, 9, 0);
    web_store_move_bookmark(&st, 0, -1);
    check("a move to nowhere changes nothing", st.nbookmark == 4 && strcmp(st.bookmark[0].title, "B0") == 0);
    web_store_rename_bookmark(&st, 1, "New\tname\n");
    check("a bookmark is renamed, on one line", strcmp(st.bookmark[1].title, "New name") == 0);
    web_store_remove_bookmark(&st, 0);
    check("and removed", st.nbookmark == 3 && strcmp(st.bookmark[0].title, "New name") == 0 &&
                             st.bookmark[3].url[0] == '\0');
    web_store_remove_bookmark(&st, 5);
    check("one that is not there is not", st.nbookmark == 3);

    check("words are found without case", web_text_has("The Lighthouse", "light") && web_text_has("x", "") &&
                                              !web_text_has("abc", "abcd") && !web_text_has(NULL, "a"));
    check("a place's host drops www.", strcmp(web_place_host("https://www.example.com/a", url, sizeof(url)),
                                              "example.com") == 0 &&
                                           strcmp(web_place_host("not an address", url, sizeof(url)),
                                                  "not an address") == 0);

    printf("web_places_test: %d check(s), %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
