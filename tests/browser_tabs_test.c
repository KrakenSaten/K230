/*
 * Browser 2.0's logic (apps/browser/browser_view.h, browser_tabs.c) with the
 * helper's side played through the real protocol: search at the one
 * provider, tabs and what moves between them, tabs asleep, private tabs and
 * what they never leave behind, the tab file, suggestions, forms, anchors,
 * find in page, the settings, and the history.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "browser_view.h"
#include "web/web_html.h"
#include "web/web_proto.h"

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

struct feed {
    struct browser_view *v;
    struct web_rx *rx;
    unsigned changed;
};

static int emit(void *ctx, const char *line, size_t n)
{
    struct feed *f = ctx;
    char buf[WEB_LINE_MAX + 1];
    struct web_rx_msg m;
    enum web_rx_kind k;

    memcpy(buf, line, n);
    buf[n] = '\0';
    k = web_rx_line(f->rx, buf, &m);
    if (k != WEB_RX_NONE && k != WEB_RX_BAD) {
        f->changed |= browser_view_apply(f->v, &m, f->rx, NULL, 0);
    }
    return 0;
}

/* The helper's answer to the load in flight: a page made from html. */
static unsigned page(struct browser_view *v, struct web_rx *rx, const char *url, const char *html)
{
    struct web_doc d;
    struct web_url u;
    struct feed f = { v, rx, 0 };

    web_url_parse(url, &u);
    web_doc_init(&d);
    web_html_parse(html, strlen(html), &u, NULL, &d, NULL);
    web_proto_send_doc(emit, &f, v->seq, u.scheme == WEB_SCHEME_HTTPS ? WEB_PAGE_SECURE : 0, 200, url, &d);
    web_doc_free(&d);
    return f.changed;
}

static void say(struct browser_view *v, struct web_rx *rx, const char *text)
{
    char buf[WEB_LINE_MAX];
    struct web_rx_msg m;
    enum web_rx_kind k;

    snprintf(buf, sizeof(buf), "%s", text);
    k = web_rx_line(rx, buf, &m);
    if (k != WEB_RX_NONE && k != WEB_RX_BAD) {
        browser_view_apply(v, &m, rx, NULL, 0);
    }
}

/* Open url in the tab on screen and answer it with a page titled title. */
static void visit(struct browser_view *v, struct web_rx *rx, const char *url, const char *title)
{
    struct browser_cmd cmd;
    char html[512];

    browser_view_open(v, url, 0, &cmd);
    snprintf(html, sizeof(html), "<title>%s</title><h1 id=top>%s</h1><p>Words about %s, enough of them to be a "
                                 "sentence of the page.</p><p id=end>The end.</p>", title, title, title);
    page(v, rx, url, html);
}

static const char *read_all(const char *path)
{
    static char buf[16384];
    FILE *f = fopen(path, "r");
    size_t n = 0;

    if (f) {
        n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
    }
    buf[n] = '\0';
    return buf;
}

static bool exists(const char *path)
{
    struct stat sb;

    return stat(path, &sb) == 0;
}

int main(void)
{
    char dir[] = "/tmp/browser_tabs_test.XXXXXX";
    char path[256];
    char tabs[300];
    char hist[300];
    char why[128];
    struct browser_view *v = malloc(sizeof(*v));
    struct browser_view *w = malloc(sizeof(*w));
    struct browser_find *find = malloc(sizeof(*find));
    struct browser_suggestion sug[BROWSER_SUGGEST_MAX];
    struct browser_tab_info info;
    struct web_rx rx;
    struct browser_cmd cmd;
    unsigned ch;
    int n;
    int i;

    if (!mkdtemp(dir) || !v || !w || !find) {
        return 1;
    }
    snprintf(path, sizeof(path), "%s/state", dir);
    snprintf(tabs, sizeof(tabs), "%s/tabs", dir);
    snprintf(hist, sizeof(hist), "%s.history", path);
    web_rx_init(&rx);
    browser_view_init(v, path, why, sizeof(why));
    v->wall = 1800000000;
    say(v, &rx, "hello\t2\tfake");

    /* ---- search ------------------------------------------------------------------ */
    ch = browser_view_go(v, "lighthouse norway", 0, &cmd);
    check("words are searched for at DuckDuckGo, over https",
          cmd.kind == BROWSER_CMD_OPEN && strcmp(cmd.url, "https://html.duckduckgo.com/html/?q=lighthouse+norway") == 0 &&
              v->loading && (ch & BROWSER_CHANGED_FIELD));
    check("the field shows the words, not the address", strcmp(v->field, "lighthouse norway") == 0);
    page(v, &rx, cmd.url, "<title>lighthouse norway at DuckDuckGo</title><div class=\"result\"><h2>"
                          "<a class=\"result__a\" href=\"//duckduckgo.com/l/?uddg=https%3A%2F%2Fdoors.test%2Farticle"
                          "&amp;rut=1\">Lindesnes</a></h2><a class=\"result__snippet\" href=\"//duckduckgo.com/l/?uddg="
                          "https%3A%2F%2Fdoors.test%2Farticle\">the oldest lighthouse</a></div>");
    check("the results arrive as a page", v->state == BROWSER_PAGE && v->doc.nlinks == 1 &&
                                              strcmp(v->field, "lighthouse norway") == 0);
    ch = browser_view_follow(v, 0, 0, &cmd);
    check("a result opens the site itself: nothing goes back through DuckDuckGo",
          cmd.kind == BROWSER_CMD_OPEN && strcmp(cmd.url, "https://doors.test/article") == 0);
    page(v, &rx, "https://doors.test/article", "<title>Lindesnes</title><h1 id=top>Lindesnes</h1><p>x</p>"
                                               "<h2 id=\"the light\">skipped</h2><h2 id=light>Light</h2>"
                                               "<p><a href=\"#light\">down</a> <a href=\"/other#end\">far</a> "
                                               "<a href=\"#nowhere\">lost</a></p>");
    browser_view_go(v, "k230", 0, &cmd);
    check("one word that is no host is searched for too",
          cmd.kind == BROWSER_CMD_OPEN && strcmp(cmd.url, "https://html.duckduckgo.com/html/?q=k230") == 0);
    browser_view_stop(v, &cmd);
    browser_view_go(v, "example.com", 0, &cmd);
    check("a host is opened, not searched for", cmd.kind == BROWSER_CMD_OPEN &&
                                                    strcmp(cmd.url, "https://example.com/") == 0);
    browser_view_stop(v, &cmd);
    browser_view_go(v, "   ", 0, &cmd);
    check("nothing typed asks for nothing", cmd.kind == BROWSER_CMD_NONE);
    for (i = 0; i < v->visits.n; i++) {
        if (strstr(v->visits.v[i].url, "k230") || strstr(v->visits.v[i].url, "example.com")) {
            break;
        }
    }
    check("a search that was stopped left no visit", i == v->visits.n && v->visits.n == 2);

    /* ---- anchors ----------------------------------------------------------------- */
    ch = browser_view_follow(v, 0, 0, &cmd);
    check("a #fragment of this page is a scroll, not a load",
          cmd.kind == BROWSER_CMD_NONE && (ch & BROWSER_CHANGED_SCROLL) && v->scroll_block == 3 && !v->loading);
    ch = browser_view_follow(v, 2, 0, &cmd);
    check("a fragment that names nothing loads the page again", cmd.kind == BROWSER_CMD_OPEN &&
                                                                    strcmp(cmd.url, "https://doors.test/article") == 0);
    browser_view_stop(v, &cmd);
    ch = browser_view_follow(v, 1, 0, &cmd);
    check("a fragment of another page goes with the load", cmd.kind == BROWSER_CMD_OPEN &&
                                                               strcmp(cmd.url, "https://doors.test/other") == 0 &&
                                                               strcmp(v->frag, "end") == 0);
    ch = page(v, &rx, "https://doors.test/other", "<title>Other</title><p>a</p><p>b</p><p id=end>c</p>");
    check("and is where the page opens", (ch & BROWSER_CHANGED_SCROLL) && v->scroll_block == 2 && !v->frag[0]);
    check("an encoded fragment finds its anchor", browser_view_anchor_block(&v->doc, "end") == 2 &&
                                                      browser_view_anchor_block(&v->doc, "%65nd") == 2 &&
                                                      browser_view_anchor_block(&v->doc, "nope") < 0);

    /* ---- forms ------------------------------------------------------------------- */
    browser_view_open(v, "https://doors.test/forms", 0, &cmd);
    page(v, &rx, "https://doors.test/forms",
         "<title>Forms</title><form action=\"/search?old=1\"><input type=hidden name=lang value=en>"
         "<input name=q></form><form action=/next><input type=hidden name=p value=2><input type=submit value=Next>"
         "</form><form method=post action=/login><input name=u></form>");
    check("a page's sendable forms arrive", v->doc.nforms == 2);
    browser_view_submit(v, 0, "northern lights & caf\xc3\xa9", 0, &cmd);
    check("a form is sent as its address: fixed fields, then the text, encoded",
          cmd.kind == BROWSER_CMD_OPEN &&
              strcmp(cmd.url, "https://doors.test/search?lang=en&q=northern+lights+%26+caf%C3%A9") == 0);
    browser_view_stop(v, &cmd);
    browser_view_submit(v, 1, NULL, 0, &cmd);
    check("a button alone sends its fixed fields", cmd.kind == BROWSER_CMD_OPEN &&
                                                       strcmp(cmd.url, "https://doors.test/next?p=2") == 0);
    browser_view_stop(v, &cmd);
    browser_view_submit(v, 2, "x", 0, &cmd);
    browser_view_submit(v, -1, "x", 0, &cmd);
    check("a form that is not there sends nothing", cmd.kind == BROWSER_CMD_NONE);

    /* ---- find -------------------------------------------------------------------- */
    visit(v, &rx, "https://doors.test/a", "Alpha");
    browser_find_run(find, &v->doc, "  alpha ");
    check("words are found without case, in every block", find->count == 2 && find->current == -1 &&
                                                              find->hit[0].block == 0 && find->hit[1].block == 1);
    check("stepping goes round", browser_find_step(find, 1) == &find->hit[0] &&
                                     browser_find_step(find, 1) == &find->hit[1] &&
                                     browser_find_step(find, 1) == &find->hit[0] &&
                                     browser_find_step(find, -1) == &find->hit[1]);
    browser_find_run(find, &v->doc, "zebra");
    check("what is not there is not found", find->count == 0 && browser_find_step(find, 1) == NULL);
    browser_find_run(find, &v->doc, "");
    check("nothing asked finds nothing", find->count == 0);
    {
        char *text = browser_block_text(&v->doc, 1);

        check("a block's text is what a copy takes", text && strncmp(text, "Words about Alpha", 17) == 0);
        free(text);
        check("a block that is not there has none", browser_block_text(&v->doc, 99) == NULL);
    }

    /* ---- tabs -------------------------------------------------------------------- */
    check("one tab to begin with", browser_view_tab_count(v) == 1 && v->active == 0);
    v->scroll = 2;
    ch = browser_view_tab_new(v, false, 0, &cmd);
    check("a new tab opens on the start page, and is the one shown",
          browser_view_tab_count(v) == 2 && v->active == 1 && v->state == BROWSER_START && !browser_view_can_back(v) &&
              (ch & BROWSER_CHANGED_TABS) && cmd.kind == BROWSER_CMD_NONE);
    browser_view_tab_info(v, 0, &info);
    check("the tab left keeps its page", !info.active && info.state == BROWSER_PAGE && info.doc &&
                                             strcmp(info.title, "Alpha") == 0 && strcmp(info.host, "doors.test") == 0 &&
                                             info.secure && !info.asleep);
    visit(v, &rx, "http://b.example/", "Beta");
    browser_view_tab_info(v, 1, &info);
    check("a tab has its own page, and says how it came", info.active && strcmp(info.title, "Beta") == 0 &&
                                                              !info.secure);
    check("and its own way back", v->hist.count == 2 && browser_view_can_back(v));
    ch = browser_view_tab_select(v, 0, 0, &cmd);
    check("going back to a tab shows its page again without loading it",
          v->active == 0 && v->state == BROWSER_PAGE && strcmp(v->doc.title, "Alpha") == 0 &&
              cmd.kind == BROWSER_CMD_NONE && (ch & BROWSER_CHANGED_DOC) && v->restore_scroll == 2);
    check("with its own list of pages", v->hist.count > 2);
    browser_view_tab_select(v, 0, 0, &cmd);
    browser_view_tab_select(v, 9, 0, &cmd);
    check("the tab on screen, or none, is no change", v->active == 0 && cmd.kind == BROWSER_CMD_NONE);

    /* a tab left while loading sleeps on what it was loading */
    browser_view_open(v, "https://slow.example/", 0, &cmd);
    i = cmd.seq;
    ch = browser_view_tab_select(v, 1, 0, &cmd);
    check("leaving a tab that is loading stops the load", cmd.kind == BROWSER_CMD_STOP && cmd.seq == i && !v->loading);
    browser_view_tab_info(v, 0, &info);
    check("and the tab sleeps on that address", info.asleep && strcmp(info.host, "slow.example") == 0);
    ch = browser_view_tab_select(v, 0, 0, &cmd);
    check("shown again, it loads it", cmd.kind == BROWSER_CMD_OPEN && strcmp(cmd.url, "https://slow.example/") == 0 &&
                                          v->loading);
    page(v, &rx, "https://slow.example/", "<title>Slow</title><p>at last</p>");
    check("and the page comes after the one it was on", v->state == BROWSER_PAGE && browser_view_can_back(v) &&
                                                            strcmp(v->doc.title, "Slow") == 0);

    /* a link in a background tab */
    ch = browser_view_open_in_tab(v, "https://bg.example/page", false, true, 0, &cmd);
    check("a link opened in a new tab waits behind this one, asleep, fetching nothing",
          browser_view_tab_count(v) == 3 && v->active == 0 && cmd.kind == BROWSER_CMD_NONE &&
              (ch & BROWSER_CHANGED_TABS));
    browser_view_tab_info(v, 2, &info);
    check("its card says where it will go", info.asleep && strcmp(info.host, "bg.example") == 0);
    browser_view_open_in_tab(v, "file:///etc/passwd", false, true, 0, &cmd);
    browser_view_open_in_tab(v, "javascript:x", false, false, 0, &cmd);
    check("only an address Browser opens gets a tab", browser_view_tab_count(v) == 3);

    /* ---- private tabs ------------------------------------------------------------- */
    n = v->visits.n;
    i = v->store.nrecent;
    ch = browser_view_tab_new(v, true, 0, &cmd);
    check("a private tab opens", browser_view_tab_count(v) == 4 && v->private_tab && browser_view_any_private(v));
    browser_view_open(v, "https://secret.example/", 0, &cmd);
    check("its pages are asked for in the private session", cmd.kind == BROWSER_CMD_OPEN && cmd.private_tab);
    page(v, &rx, "https://secret.example/", "<title>Secret</title><p>shh</p>");
    check("and kept in no history and no recent list", v->visits.n == n && v->store.nrecent == i &&
                                                           v->state == BROWSER_PAGE);
    browser_view_tab_info(v, 3, &info);
    check("its card says it is private", info.private_tab);
    check("the tab file never holds a private tab", browser_view_session_save(v, tabs, false) == 0 &&
                                                        strstr(read_all(tabs), "secret") == NULL &&
                                                        strstr(read_all(tabs), "slow.example") != NULL);
    browser_view_save(v);
    check("nor does the history file", exists(hist) && strstr(read_all(hist), "secret") == NULL &&
                                           strstr(read_all(hist), "b.example") != NULL);
    check("nor the store", strstr(read_all(path), "secret") == NULL);
    browser_view_tab_select(v, 0, 0, &cmd);
    browser_view_open(v, "https://plain.example/", 0, &cmd);
    check("another tab's pages are not private", cmd.kind == BROWSER_CMD_OPEN && !cmd.private_tab && !cmd.forget);
    browser_view_stop(v, &cmd);
    ch = browser_view_tab_close(v, 3, 0, &cmd);
    check("closing the last private tab ends the private session",
          browser_view_tab_count(v) == 3 && cmd.forget && !browser_view_any_private(v));
    browser_view_tab_new(v, true, 0, &cmd);
    browser_view_tab_new(v, true, 0, &cmd);
    browser_view_tab_close(v, v->active, 0, &cmd);
    check("closing one of two does not", !cmd.forget && browser_view_any_private(v));
    browser_view_tab_close(v, v->active, 0, &cmd);
    check("closing the other does", cmd.forget && browser_view_tab_count(v) == 3);
    /* The tab that came to the front was the one asleep, and woke. */
    check("the neighbour shown was asleep, so it loads", cmd.kind == BROWSER_CMD_OPEN && v->active == 2 &&
                                                             strcmp(cmd.url, "https://bg.example/page") == 0);
    browser_view_stop(v, &cmd);
    browser_view_tab_select(v, 1, 0, &cmd);

    /* ---- closing ------------------------------------------------------------------ */
    i = v->active;
    browser_view_tab_close(v, 2, 0, &cmd);
    check("a tab behind closes without a change of page", browser_view_tab_count(v) == 2 && v->active == i &&
                                                              cmd.kind == BROWSER_CMD_NONE);
    browser_view_tab_select(v, 0, 0, &cmd);
    ch = browser_view_tab_close(v, 0, 0, &cmd);
    check("closing the tab on screen shows its neighbour", browser_view_tab_count(v) == 1 && v->active == 0 &&
                                                               strcmp(v->doc.title, "Beta") == 0);
    ch = browser_view_tab_close(v, 0, 0, &cmd);
    check("closing the last tab leaves one new tab", browser_view_tab_count(v) == 1 && v->state == BROWSER_START &&
                                                         !browser_view_can_back(v) && v->hist.count == 1);
    for (i = 0; i < BROWSER_TABS_MAX + 3; i++) {
        browser_view_tab_new(v, false, 0, &cmd);
    }
    check("tabs are bounded, and it says so", browser_view_tab_count(v) == BROWSER_TABS_MAX &&
                                                  strstr(v->status, "tabs") != NULL);
    browser_view_open_in_tab(v, "https://one.more/", false, true, 0, &cmd);
    check("also for a link in a new tab", browser_view_tab_count(v) == BROWSER_TABS_MAX);
    while (browser_view_tab_count(v) > 1) {
        browser_view_tab_close(v, 0, 0, &cmd);
    }

    /* ---- the tab file -------------------------------------------------------------- */
    visit(v, &rx, "https://one.example/", "One");
    visit(v, &rx, "https://one.example/two", "Two");
    browser_view_back(v, 0, &cmd);
    page(v, &rx, "https://one.example/", "<title>One</title><p>one</p>");
    v->scroll = 7;
    browser_view_tab_new(v, false, 0, &cmd);
    visit(v, &rx, "https://second.example/", "Second");
    browser_view_open_in_tab(v, "https://third.example/", false, true, 0, &cmd);
    browser_view_tab_new(v, true, 0, &cmd);
    visit(v, &rx, "https://private.example/", "Private");
    browser_view_tab_select(v, 1, 0, &cmd);
    check("the tabs save", browser_view_session_save(v, tabs, false) == 0 && exists(tabs));
    {
        struct stat sb;

        check("as a private file", stat(tabs, &sb) == 0 && (sb.st_mode & 0777) == 0600);
    }
    snprintf(why, sizeof(why), "%s/other", dir);
    browser_view_init(w, why, why, sizeof(why));
    n = browser_view_session_load(w, tabs, false);
    check("and come back: three, the private one gone", n == 3 && browser_view_tab_count(w) == 3 && w->active == 1 &&
                                                            !browser_view_any_private(w));
    check("nothing is loaded for them: the one shown is asleep on the start page",
          w->state == BROWSER_START && !w->loading && strcmp(w->resume, "https://second.example/") == 0);
    browser_view_tab_info(w, 1, &info);
    check("its card names the page it will be", info.asleep && strcmp(info.title, "Second") == 0);
    browser_view_tab_info(w, 0, &info);
    check("a tab comes back where it was in its list", info.asleep && strcmp(info.title, "One") == 0 &&
                                                           w->tab[0]->hist.count == 3 && w->tab[0]->hist.index == 1 &&
                                                           w->tab[0]->scroll == 7);
    browser_view_tab_info(w, 2, &info);
    check("a tab that never loaded comes back asleep on its address",
          info.asleep && strcmp(info.host, "third.example") == 0);
    ch = browser_view_resume(w, 0, &cmd);
    check("waking the tab on screen loads its page", cmd.kind == BROWSER_CMD_OPEN &&
                                                         strcmp(cmd.url, "https://second.example/") == 0);
    page(w, &rx, "https://second.example/", "<title>Second</title><p>again</p>");
    check("in place of its entry, not after it", w->hist.count == 2 && w->hist.index == 1 && !w->resume[0]);
    browser_view_tab_select(w, 0, 0, &cmd);
    check("choosing a sleeping tab wakes it, and it remembers how far it was read",
          cmd.kind == BROWSER_CMD_OPEN && strcmp(cmd.url, "https://one.example/") == 0 && w->restore_scroll == 7);
    browser_view_stop(w, &cmd);
    browser_view_free(w);
    check("with private tabs when the shell restarts in place (the runtime directory, memory only)",
          browser_view_session_save(v, tabs, true) == 0 && strstr(read_all(tabs), "private.example") != NULL);
    browser_view_init(w, why, why, sizeof(why));
    check("which come back private, once: the file is consumed",
          browser_view_session_load(w, tabs, true) == 4 && browser_view_any_private(w) && !exists(tabs));
    browser_view_free(w);
    {
        FILE *f = fopen(tabs, "w");

        fputs("doors-browser-tabs 1\ntab\t1\t0\t0\t0\nentry\tfile:///etc/passwd\tPlanted\n"
              "entry\tjavascript:alert(1)\tPlanted\nentry\thttps://ok.example/\tOk\njunk\n"
              "entry\thttps://orphan.example/\n", f);
        fclose(f);
    }
    browser_view_init(w, why, why, sizeof(why));
    n = browser_view_session_load(w, tabs, false);
    check("a planted address in the tab file never becomes a page", n == 1 && w->hist.count == 2 &&
                                                                        strcmp(w->resume, "https://ok.example/") == 0 &&
                                                                        strcmp(w->hist.e[1].url, "https://orphan.example/") == 0);
    browser_view_free(w);
    {
        FILE *f = fopen(tabs, "w");

        fputs("something else\ntab\t1\t0\t0\t0\nentry\thttps://x.example/\tX\n", f);
        fclose(f);
    }
    browser_view_init(w, why, why, sizeof(why));
    check("another file is not tabs", browser_view_session_load(w, tabs, false) == 0 && browser_view_tab_count(w) == 1);
    {
        FILE *f = fopen(tabs, "w");

        fputs("doors-browser-tabs 1\n", f);
        for (i = 0; i < 20; i++) {
            fprintf(f, "tab\t0\t0\t0\t0\nentry\thttps://t%d.example/\tT\n", i);
        }
        fclose(f);
    }
    check("tabs from a file are bounded too", browser_view_session_load(w, tabs, false) == BROWSER_TABS_MAX &&
                                                  browser_view_tab_count(w) == BROWSER_TABS_MAX);
    browser_view_free(w);

    /* ---- suggestions -------------------------------------------------------------- */
    n = browser_view_suggest(v, "second", sug, BROWSER_SUGGEST_MAX);
    check("typing words offers the search first, then history that matches",
          n == 2 && sug[0].kind == BROWSER_SUGGEST_SEARCH && strcmp(sug[0].title, "second") == 0 &&
              strcmp(sug[0].url, "https://html.duckduckgo.com/html/?q=second") == 0 &&
              sug[1].kind == BROWSER_SUGGEST_HISTORY && strcmp(sug[1].url, "https://second.example/") == 0);
    n = browser_view_suggest(v, "one.example", sug, BROWSER_SUGGEST_MAX);
    check("typing a host offers going there first", n >= 2 && sug[0].kind == BROWSER_SUGGEST_GO &&
                                                        strcmp(sug[0].url, "https://one.example/") == 0);
    check("and the same page only once", n == 2 && sug[1].kind == BROWSER_SUGGEST_HISTORY &&
                                             strcmp(sug[1].url, "https://one.example/two") == 0);
    n = browser_view_suggest(v, "WIKI", sug, BROWSER_SUGGEST_MAX);
    check("a bookmark matches by its name", n == 2 && sug[1].kind == BROWSER_SUGGEST_BOOKMARK);
    check("nothing typed offers nothing", browser_view_suggest(v, "  ", sug, BROWSER_SUGGEST_MAX) == 0);
    check("a private tab's page is never offered", browser_view_suggest(v, "private", sug, BROWSER_SUGGEST_MAX) == 1);
    n = browser_view_suggest(v, "example", sug, 3);
    check("no more than asked for", n == 3);

    /* ---- settings, bookmarks, history ---------------------------------------------- */
    check("the text size starts at standard, pictures on", v->prefs.text_size == WEB_TEXT_SIZE_DEFAULT &&
                                                               v->prefs.images);
    ch = browser_view_set_text_size(v, 3);
    check("a new text size draws the page again", (ch & BROWSER_CHANGED_RENDER) && v->prefs.text_size == 3);
    check("the same size does nothing, and it is bounded", browser_view_set_text_size(v, 3) == 0 &&
                                                               browser_view_set_text_size(v, 99) == 0 &&
                                                               browser_view_set_text_size(v, -4) != 0 &&
                                                               v->prefs.text_size == 0);
    browser_view_set_images(v, false);
    browser_view_tab_select(v, 0, 0, &cmd);
    browser_view_open(v, "https://one.example/", 0, &cmd);
    check("with pictures off none are asked for", cmd.kind == BROWSER_CMD_OPEN && !cmd.images);
    page(v, &rx, "https://one.example/", "<title>One</title><p>one</p><img src=a.jpg alt=A width=300>");
    browser_view_load_images(v, 0, &cmd);
    check("this page's pictures can be asked for once", cmd.kind == BROWSER_CMD_OPEN && cmd.images);
    page(v, &rx, "https://one.example/", "<title>One</title><p>one</p>");
    browser_view_open(v, "https://one.example/two", 0, &cmd);
    check("and the next page is without them again", !cmd.images);
    browser_view_stop(v, &cmd);
    browser_view_save(v);
    snprintf(tabs, sizeof(tabs), "%s.prefs", path);
    check("the settings are saved beside the store", strstr(read_all(tabs), "text_size\t0") != NULL &&
                                                         strstr(read_all(tabs), "images\t0") != NULL);
    browser_view_init(w, path, why, sizeof(why));
    check("and are there the next time", w->prefs.text_size == 0 && !w->prefs.images && w->visits.n == v->visits.n);
    browser_view_free(w);

    n = v->store.nbookmark;
    ch = browser_view_bookmark_rename(v, 0, "Renamed");
    check("a bookmark is renamed", (ch & BROWSER_CHANGED_START) && strcmp(v->store.bookmark[0].title, "Renamed") == 0 &&
                                       v->store_dirty);
    check("not to nothing", browser_view_bookmark_rename(v, 0, "") == 0);
    browser_view_bookmark_move(v, 1, 0);
    check("moved", strcmp(v->store.bookmark[1].title, "Renamed") == 0);
    browser_view_bookmark_remove(v, 0);
    check("and removed", v->store.nbookmark == n - 1 && strcmp(v->store.bookmark[0].title, "Renamed") == 0);
    n = v->visits.n;
    browser_view_history_remove(v, 0);
    check("one page leaves the history", v->visits.n == n - 1);
    browser_view_history_clear(v);
    check("or all of it, the recent list too", v->visits.n == 0 && v->store.nrecent == 0);
    browser_view_save(v);
    check("and the file says so", strcmp(read_all(hist), "doors-browser-history 1\n") == 0);

    /* ---- a helper from before 2.0 --------------------------------------------------- */
    browser_view_init(w, why, why, sizeof(why));
    say(w, &rx, "hello\t1\tnet");
    browser_view_tab_new(w, true, 0, &cmd);
    browser_view_open(w, "https://old.example/", 0, &cmd);
    check("a helper that speaks protocol 1 is not sent the private flag", cmd.kind == BROWSER_CMD_OPEN &&
                                                                              !cmd.private_tab);
    browser_view_stop(w, &cmd);
    browser_view_tab_close(w, w->active, 0, &cmd);
    check("nor asked to forget", !cmd.forget);
    browser_view_free(w);

    /* ---- the search provider's check ------------------------------------------------ */
    browser_view_go(v, "blocked", 0, &cmd);
    snprintf(why, sizeof(why), "fail\t%d\tsearchblocked\t202\thttps://html.duckduckgo.com/html/?q=blocked\tcheck", cmd.seq);
    say(v, &rx, why);
    check("a search DuckDuckGo answers with its check is said as that, with no way round offered",
          v->state == BROWSER_ERROR && v->err.fail == WEB_FAIL_SEARCH_BLOCKED && strstr(v->err.title, "DuckDuckGo") &&
              !v->err.alt_url[0]);

    browser_view_free(v);
    web_rx_free(&rx);
    free(v);
    free(w);
    free(find);
    printf("browser_tabs_test: %d check(s), %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
