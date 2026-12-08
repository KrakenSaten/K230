/*
 * The fake network: deterministic pages answered in-process, for the tests
 * and the simulator's demo (pos-browser --fake). Nothing here opens a socket.
 *
 * Only hosts under doors.test exist:
 *
 *   https://doors.test/            a demo page: headings, links, a list,
 *                                  preformatted text, a quote, an image
 *   https://doors.test/about       a short page, linked from the demo
 *   https://doors.test/long        300 paragraphs
 *   https://doors.test/big         3 MB of HTML (cut at the page limit)
 *   https://doors.test/text        text/plain
 *   https://doors.test/latin1      windows-1252, declared in the header
 *   https://doors.test/missing     404 with a page
 *   https://doors.test/redirect    302 to /about
 *   https://doors.test/loop        redirects to itself
 *   https://doors.test/insecure    redirects to http://
 *   https://doors.test/file        redirects to file:///etc/passwd
 *   https://doors.test/zip         application/zip
 *   https://doors.test/garbage     random bytes as text/html
 *   https://doors.test/slow        answers after 5 s, stoppable
 *   https://doors.test/hang        never answers and cannot be stopped
 *                                  (a helper stuck in the kernel)
 *   https://doors.test/crash       the helper crashes
 *   https://doors.test/article     an article: headings, bold, a table, a
 *                                  picture, a contents list of #anchors
 *   https://doors.test/table       data tables, a wide one, a layout table
 *   https://doors.test/forms       a search form (GET), a button form, a
 *                                  login form Browser does not send
 *   https://doors.test/search?q=   what the search form leads to
 *   https://doors.test/img/<w>x<h>.jpg   a picture of that size
 *   https://html.duckduckgo.com/html/?q=<words>
 *                                  a page of search results as DuckDuckGo's
 *                                  HTML interface writes them (its own
 *                                  redirector round each result, a sponsored
 *                                  result, its search form); q=blocked is
 *                                  its check that a person is asking
 *   http://doors.test/...          redirects to https
 *   https://tls.doors.test/        certificate refused
 *   https://clock.doors.test/      certificate refused, clock unset
 *   https://timeout.doors.test/    times out
 *   https://refused.doors.test/    connection refused
 *   https://offline.doors.test/    no network at all
 *
 * and map tiles, /<z>/<x>/<y>.png, for RIFT's basemap (web_tiles.h), each
 * a fake picture of 256 x 256 sent as image/png:
 *
 *   https://tiles.doors.test/          max-age one day, an ETag and a
 *                                      Last-Modified; 304 when either matches
 *   https://tiles-plain.doors.test/    no cache header and no validator
 *   https://tiles-stale.doors.test/    max-age=0: revalidated every time
 *   https://tiles-slow.doors.test/     as tiles., 400 ms a tile, stoppable
 *   https://tiles-busy.doors.test/     503 for every tile
 *   https://tiles-junk.doors.test/     200, but not a picture
 *
 *   anything else                  no such host
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "web/web_fetch.h"
#include "web/web_url.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const char demo[] =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Doors Browser demo</title></head>"
    "<body><h1>Doors Browser</h1>"
    "<p>A <b>lightweight</b> reader for simple web pages on the T-Display K230. It shows text, "
    "headings, lists, links and pictures, and leaves out <code>JavaScript</code> and CSS.</p>"
    "<h2>Try a link</h2><ul><li><a href=\"/about\">About this page</a></li>"
    "<li><a href=\"/long\">A long page</a> to scroll</li>"
    "<li><a href=\"/missing\">A page that is not there</a></li>"
    "<li><a href=\"https://tls.doors.test/\">A certificate that is refused</a></li>"
    "<li><a href=\"mailto:someone@example.com\">An e-mail link</a> (not supported)</li></ul>"
    "<p><img src=\"/img/480x270.jpg\" alt=\"A test picture\" width=\"480\" height=\"270\"></p>"
    "<blockquote>Stability first, then usable rendering, then low memory.</blockquote>"
    "<pre>$ doors browser\n  simple pages, fast</pre>"
    "<form action=\"/search\"><input name=\"q\"></form>"
    "<hr><p>Caf&eacute; &amp; cr&egrave;me &mdash; entities work.</p></body></html>";

static const char about[] =
    "<html><head><title>About</title></head><body><h2>About</h2><p>This page came from the fake "
    "network: nothing left the device.</p><p><a href=\"/\">Back to the demo</a></p></body></html>";

static const char article[] =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>The lighthouse at Lindesnes</title></head><body>"
    "<nav><a href=\"/\">Home</a> <a href=\"/table\">Tables</a> <a href=\"/forms\">Forms</a></nav>"
    "<h1 id=\"top\">The lighthouse at Lindesnes</h1>"
    "<p><b>Lindesnes</b> is the southernmost point of mainland Norway, and its lighthouse the oldest "
    "station in the country: a fire was first lit here in <b>1656</b>. The tower that stands today is "
    "cast iron, from 1915, and still a working light.</p>"
    "<ul><li><a href=\"#history\">History</a></li><li><a href=\"#light\">The light</a></li>"
    "<li><a href=\"#visit\">Visiting</a></li></ul>"
    "<p><img src=\"/img/520x292.jpg\" alt=\"The lighthouse on its headland\" width=\"520\" height=\"292\"></p>"
    "<h2 id=\"history\">History</h2>"
    "<p>The first light was thirty candles behind lead glass, paid for by a toll on ships passing the "
    "cape. It burned for one season. Coal fires in open grates followed in 1725, <em>two</em> of them, so "
    "that the cape could not be mistaken for Skagen across the water.</p>"
    "<blockquote>Two fires for Lindesnes, one for the Skaw: a sailor who counted knew which coast he had "
    "found.</blockquote>"
    "<h2 id=\"light\">The light</h2>"
    "<p>The lens is a first-order Fresnel, turning once every twenty seconds.</p>"
    "<table><tr><th>Year</th><th>Light</th><th>Range</th></tr>"
    "<tr><td>1656</td><td>Candles</td><td>2 nmi</td></tr>"
    "<tr><td>1725</td><td>Coal, two grates</td><td>8 nmi</td></tr>"
    "<tr><td>1854</td><td>Oil lamp, Fresnel lens</td><td>14 nmi</td></tr>"
    "<tr><td>1915</td><td>Incandescent, cast-iron tower</td><td>17 nmi</td></tr></table>"
    "<p>The character is written <code>Fl W 20s</code> on the chart: one white flash every twenty "
    "seconds.</p>"
    "<h2 id=\"visit\">Visiting</h2>"
    "<p>The station is open all year. The <a href=\"/about\">museum</a> is cut into the rock below the "
    "tower; the path to the gallery is steep and has no rail on the seaward side.</p>"
    "<pre>58\xc2\xb0 59' N   7\xc2\xb0 03' E\nFl W 20s 50m 17M</pre>"
    "<hr><p><a href=\"#top\">Back to the top</a></p></body></html>";

static const char tables[] =
    "<html><head><title>Tables</title></head><body><h1>Tables</h1>"
    "<h2>Three columns</h2>"
    "<table><tr><th>Unit</th><th>Address</th><th>State</th></tr>"
    "<tr><td>Unit A</td><td>192.168.1.40</td><td>up</td></tr>"
    "<tr><td>Unit B</td><td>192.168.1.41</td><td>up</td></tr>"
    "<tr><td>Gateway</td><td><a href=\"/about\">192.168.1.1</a></td><td></td></tr></table>"
    "<h2>Wider than the page</h2>"
    "<table><tr><th>Port</th><th>Name</th><th>Speed</th><th>Duplex</th><th>VLAN</th><th>PoE</th><th>RX</th>"
    "<th>TX</th></tr>"
    "<tr><td>1</td><td>uplink</td><td>1000</td><td>full</td><td>1</td><td>off</td><td>81 GB</td><td>12 GB</td></tr>"
    "<tr><td>2</td><td>camera-north</td><td>100</td><td>full</td><td>20</td><td>7.2 W</td><td>3 GB</td>"
    "<td>410 GB</td></tr>"
    "<tr><td>3</td><td>ap-workshop</td><td>1000</td><td>full</td><td>10</td><td>11.0 W</td><td>40 GB</td>"
    "<td>96 GB</td></tr></table>"
    "<h2>A table that only places things</h2>"
    "<table><tr><td><ul><li><a href=\"/\">Home</a></li><li><a href=\"/about\">About</a></li></ul></td>"
    "<td><h3>News</h3><p>The layout table's cells are read one after another.</p></td></tr></table>"
    "</body></html>";

static const char forms[] =
    "<html><head><title>Forms</title></head><body><h1>Forms</h1>"
    "<p>A search form, which Browser sends:</p>"
    "<form action=\"/search\" method=\"get\"><input type=\"hidden\" name=\"lang\" value=\"en\">"
    "<input type=\"search\" name=\"q\" placeholder=\"Search this site\"><input type=\"submit\" value=\"Search\">"
    "</form>"
    "<p>A button alone:</p>"
    "<form action=\"/search\"><input type=\"hidden\" name=\"q\" value=\"lighthouse\">"
    "<input type=\"hidden\" name=\"page\" value=\"2\"><input type=\"submit\" value=\"Next page\"></form>"
    "<p>A login form, which it does not:</p>"
    "<form action=\"/login\" method=\"post\"><input name=\"user\"><input type=\"password\" name=\"pw\">"
    "</form></body></html>";

/* The query of a path ("...?a=1&q=words"), percent-decoded into out. */
static void query_param(const char *path, const char *name, char *out, size_t cap)
{
    const char *q = strchr(path, '?');
    size_t nl = strlen(name);
    size_t o = 0;

    out[0] = '\0';
    while (q && *q) {
        q++;
        if (strncmp(q, name, nl) == 0 && q[nl] == '=') {
            for (q += nl + 1; *q && *q != '&' && o + 1 < cap; q++) {
                unsigned v;

                if (*q == '%' && sscanf(q + 1, "%2x", &v) == 1) {
                    out[o++] = (char)(v == '<' || v == '>' || v == '&' || v < 0x20 ? ' ' : v);
                    q += 2;
                } else {
                    out[o++] = *q == '+' ? ' ' : *q == '<' || *q == '>' ? ' ' : *q;
                }
            }
            out[o] = '\0';
            return;
        }
        q = strchr(q, '&');
    }
}

static void body(struct web_hop *h, long status, const char *type, const char *text, size_t n);
static void failure(struct web_hop *h, enum web_fail f, const char *text);

/* https://html.duckduckgo.com/html/?q=...: results in DuckDuckGo's own
 * markup, each link through its redirector, to pages of the fake network. */
static void search_results(struct web_hop *h, const char *path)
{
    static const struct {
        const char *url;    /* percent-encoded, as uddg= carries it */
        const char *shown;
        const char *title;
        const char *snippet;
    } hits[] = {
        { "https%3A%2F%2Fdoors.test%2Farticle", "doors.test/article", "The lighthouse at Lindesnes",
          "is the southernmost point of mainland Norway, and its lighthouse the oldest station in the country." },
        { "https%3A%2F%2Fdoors.test%2Ftable", "doors.test/table", "Tables - the fake network",
          "Data tables, a table wider than the page, and a table that only places things." },
        { "https%3A%2F%2Fdoors.test%2Fforms", "doors.test/forms", "Forms - the fake network",
          "A search form, which Browser sends, and a login form, which it does not." },
        { "https%3A%2F%2Fdoors.test%2Flong", "doors.test/long", "A long page",
          "Three hundred paragraphs, so there is something to scroll." },
        { "https%3A%2F%2Fdoors.test%2Fabout", "doors.test/about", "About the fake network",
          "This page came from the fake network: nothing left the device." },
    };
    char q[256];
    char *b;
    size_t n = 0;
    size_t i;

    if (strncmp(path, "/html/", 6) != 0) {
        body(h, 404, "text/html", "<title>Not Found</title><p>No such page.</p>", 44);
        return;
    }
    query_param(path, "q", q, sizeof(q));
    if (strcmp(q, "blocked") == 0) {
        static const char t[] =
            "<html><head><title>DuckDuckGo</title></head><body><form id=\"challenge-form\" "
            "action=\"//duckduckgo.com/anomaly.js\" method=\"POST\"><div class=\"anomaly-modal__title\">"
            "Unfortunately, bots use DuckDuckGo too.</div></form></body></html>";

        body(h, 202, "text/html; charset=utf-8", t, sizeof(t) - 1);
        return;
    }
    b = malloc(8192);
    if (!b) {
        failure(h, WEB_FAIL_INTERNAL, "out of memory");
        return;
    }
    n += (size_t)snprintf(b + n, 8192 - n,
                          "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>%s at DuckDuckGo</title></head>"
                          "<body><form action=\"/html/\" method=\"post\"><input name=\"q\" value=\"%s\">"
                          "<input type=\"submit\" value=\"S\"></form>"
                          "<div class=\"result results_links results_links_deep result--ad\"><h2>"
                          "<a class=\"result__a\" href=\"//duckduckgo.com/y.js?ad_provider=x\">A sponsored result</a>"
                          "</h2></div>",
                          q, q);
    for (i = 0; i < sizeof(hits) / sizeof(hits[0]); i++) {
        n += (size_t)snprintf(b + n, 8192 - n,
                              "<div class=\"result results_links results_links_deep web-result\">"
                              "<div class=\"links_main links_deep result__body\"><h2 class=\"result__title\">"
                              "<a rel=\"nofollow\" class=\"result__a\" href=\"//duckduckgo.com/l/?uddg=%s&amp;rut=0%zu\">"
                              "%s</a></h2><div class=\"result__extras\"><a class=\"result__url\" "
                              "href=\"//duckduckgo.com/l/?uddg=%s&amp;rut=0%zu\">%s</a></div>"
                              "<a class=\"result__snippet\" href=\"//duckduckgo.com/l/?uddg=%s&amp;rut=0%zu\">"
                              "<b>%s</b> %s</a></div></div>",
                              hits[i].url, i, hits[i].title, hits[i].url, i, hits[i].shown, hits[i].url, i,
                              i == 0 ? "Lindesnes" : "The fake network:", hits[i].snippet);
    }
    n += (size_t)snprintf(b + n, 8192 - n, "</body></html>");
    body(h, 200, "text/html; charset=utf-8", b, n);
    free(b);
}

static void body(struct web_hop *h, long status, const char *type, const char *text, size_t n)
{
    h->status = status;
    web_copy(h->content_type, sizeof(h->content_type), type);
    h->body = malloc(n + 1);
    if (!h->body) {
        h->failed = true;
        h->fail = WEB_FAIL_INTERNAL;
        return;
    }
    memcpy(h->body, text, n);
    h->body[n] = '\0';
    h->len = n;
}

static void redirect(struct web_hop *h, const char *to)
{
    h->status = 302;
    web_copy(h->location, sizeof(h->location), to);
}

static void failure(struct web_hop *h, enum web_fail f, const char *text)
{
    h->failed = true;
    h->fail = f;
    web_copy(h->text, sizeof(h->text), text);
}

/* Sleep ms in steps, asking abort() between them. Returns true when stopped. */
static bool wait_stoppable(const struct web_fetch_req *req, int ms)
{
    while (ms > 0) {
        struct timespec d = { 0, 20 * 1000000L };

        if (req->abort_cb && req->abort_cb(req->ctx)) {
            return true;
        }
        nanosleep(&d, NULL);
        ms -= 20;
    }
    return false;
}

static void page(struct web_hop *h, const struct web_fetch_req *req, const char *path)
{
    size_t max = req->max_bytes ? req->max_bytes : WEB_PAGE_BYTES_MAX;

    if (strcmp(path, "/") == 0) {
        body(h, 200, "text/html; charset=utf-8", demo, sizeof(demo) - 1);
    } else if (strcmp(path, "/about") == 0) {
        body(h, 200, "text/html", about, sizeof(about) - 1);
    } else if (strcmp(path, "/article") == 0) {
        body(h, 200, "text/html; charset=utf-8", article, sizeof(article) - 1);
    } else if (strcmp(path, "/table") == 0) {
        body(h, 200, "text/html", tables, sizeof(tables) - 1);
    } else if (strcmp(path, "/forms") == 0) {
        body(h, 200, "text/html", forms, sizeof(forms) - 1);
    } else if (strncmp(path, "/search?", 8) == 0) {
        char q[128];
        char pg[16];
        char b[512];
        int n;

        query_param(path, "q", q, sizeof(q));
        query_param(path, "page", pg, sizeof(pg));
        n = snprintf(b, sizeof(b), "<title>Search: %s</title><h1>Results for \xe2\x80\x9c%s\xe2\x80\x9d</h1>"
                                   "<p>Page %s. The form sent: <code>%s</code></p><p><a href=\"/forms\">Back</a></p>",
                     q, q, pg[0] ? pg : "1", path + 8);
        body(h, 200, "text/html; charset=utf-8", b, (size_t)(n < (int)sizeof(b) ? n : (int)sizeof(b) - 1));
    } else if (strcmp(path, "/long") == 0 || strcmp(path, "/big") == 0) {
        bool big = strcmp(path, "/big") == 0;
        size_t cap = big ? 3u * 1024u * 1024u : 64u * 1024u;
        char *b = malloc(cap + 256);
        size_t n = 0;
        int i;

        if (!b) {
            failure(h, WEB_FAIL_INTERNAL, "out of memory");
            return;
        }
        n += (size_t)sprintf(b, "<title>%s</title><h1>%s</h1>", big ? "Big" : "Long", big ? "Big" : "Long");
        for (i = 1; n + 200 < cap && (big || i <= 300); i++) {
            n += (size_t)sprintf(b + n, "<p>Paragraph %d. The quick brown fox jumps over the lazy dog, "
                                        "again and again, so there is something to scroll.</p>", i);
        }
        if (n > max && req->keep_cut) {
            n = max;
            h->cut = true;
        }
        body(h, 200, "text/html", b, n);
        free(b);
    } else if (strcmp(path, "/text") == 0) {
        static const char t[] = "Plain text.\n\nIt keeps  its spacing\nand its lines.\n";

        body(h, 200, "text/plain; charset=utf-8", t, sizeof(t) - 1);
    } else if (strcmp(path, "/latin1") == 0) {
        static const char t[] = "<title>Latin-1</title><p>Caf\xe9 \x93quoted\x94</p>";

        body(h, 200, "text/html; charset=windows-1252", t, sizeof(t) - 1);
    } else if (strcmp(path, "/missing") == 0) {
        static const char t[] = "<title>Not Found</title><h1>404</h1><p>No such page.</p>";

        body(h, 404, "text/html", t, sizeof(t) - 1);
    } else if (strcmp(path, "/redirect") == 0) {
        redirect(h, "https://doors.test/about");
    } else if (strcmp(path, "/loop") == 0) {
        redirect(h, "https://doors.test/loop");
    } else if (strcmp(path, "/insecure") == 0) {
        redirect(h, "http://doors.test/about");
    } else if (strcmp(path, "/file") == 0) {
        redirect(h, "file:///etc/passwd");
    } else if (strcmp(path, "/zip") == 0) {
        body(h, 200, "application/zip", "PK\x03\x04", 4);
    } else if (strcmp(path, "/garbage") == 0) {
        char b[8192];
        unsigned x = 7;
        size_t i;

        for (i = 0; i < sizeof(b); i++) {
            x = x * 1103515245u + 12345u;
            b[i] = (char)(x >> 16);
        }
        body(h, 200, "text/html", b, sizeof(b));
    } else if (strcmp(path, "/slow") == 0) {
        if (wait_stoppable(req, 5000)) {
            failure(h, WEB_FAIL_STOPPED, "stopped");
            return;
        }
        body(h, 200, "text/html", "<title>Slow</title><p>Finally.</p>", 34);
    } else if (strcmp(path, "/hang") == 0) {
        sleep(3600);
        failure(h, WEB_FAIL_TIMEOUT, "hung");
    } else if (strcmp(path, "/crash") == 0) {
        raise(SIGSEGV);
    } else if (strncmp(path, "/img/", 5) == 0) {
        int w;
        int hh;
        char b[64];

        if (sscanf(path + 5, "%dx%d.jpg", &w, &hh) == 2 && w > 0 && hh > 0) {
            int n = snprintf(b, sizeof(b), "DOORS-FAKE-IMAGE %d %d\n", w, hh);

            body(h, 200, "image/jpeg", b, (size_t)n);
        } else {
            body(h, 404, "text/plain", "no", 2);
        }
    } else {
        static const char t[] = "<title>Not Found</title><p>The fake network has no such page.</p>";

        body(h, 404, "text/html", t, sizeof(t) - 1);
    }
}

/* A map tile of the fake tile servers (see the top of this file). */
static void tile(struct web_hop *h, const struct web_fetch_req *req, const char *host, const char *path)
{
    static const char modified[] = "Wed, 01 Oct 2026 12:00:00 GMT";
    const char *kind = host + strlen("tiles");
    char etag[64];
    char b[64];
    int z;
    int x;
    int y;
    int n;
    char end;

    if (sscanf(path, "/%d/%d/%d.pn%c", &z, &x, &y, &end) != 4 || end != 'g' || z < 0 || z > 30 || x < 0 ||
        y < 0) {
        body(h, 404, "text/plain", "no", 2);
        return;
    }
    if (strcmp(kind, "-busy.doors.test") == 0) {
        body(h, 503, "text/plain", "busy", 4);
        return;
    }
    if (strcmp(kind, "-junk.doors.test") == 0) {
        body(h, 200, "image/png", "not a picture at all", 20);
        return;
    }
    if (strcmp(kind, "-slow.doors.test") == 0 && wait_stoppable(req, 400)) {
        failure(h, WEB_FAIL_STOPPED, "stopped");
        return;
    }
    snprintf(etag, sizeof(etag), "\"t-%d-%d-%d\"", z, x, y);
    if (strcmp(kind, "-plain.doors.test") != 0) {
        web_copy(h->cache.etag, sizeof(h->cache.etag), etag);
        web_copy(h->cache.last_modified, sizeof(h->cache.last_modified), modified);
        web_copy(h->cache.cache_control, sizeof(h->cache.cache_control),
                 strcmp(kind, "-stale.doors.test") == 0 ? "max-age=0" : "max-age=86400");
        if ((req->if_none_match && strcmp(req->if_none_match, etag) == 0) ||
            (req->if_modified_since && strcmp(req->if_modified_since, modified) == 0)) {
            h->status = 304;
            return;
        }
    }
    n = snprintf(b, sizeof(b), "DOORS-FAKE-IMAGE 256 256\n");
    body(h, 200, "image/png", b, (size_t)n);
}

static int fake_hop(struct web_fetcher *f, const struct web_fetch_req *req, const char *url, struct web_hop *h)
{
    struct web_url u;

    (void)f;
    memset(h, 0, sizeof(*h));
    if (web_url_parse(url, &u) != WEB_URL_OK) {
        failure(h, WEB_FAIL_URL, "not an address");
        return -1;
    }
    if (strncmp(u.host, "tiles", 5) == 0 && strstr(u.host, ".doors.test") && u.scheme == WEB_SCHEME_HTTPS) {
        if (req->progress_cb) {
            req->progress_cb(req->ctx, 0);
        }
        tile(h, req, u.host, u.path);
    } else if (strcmp(u.host, "tls.doors.test") == 0) {
        failure(h, WEB_FAIL_TLS, "SSL certificate problem: self-signed certificate");
    } else if (strcmp(u.host, "clock.doors.test") == 0) {
        failure(h, WEB_FAIL_CLOCK, "the device clock is not set, so no certificate can be checked");
    } else if (strcmp(u.host, "timeout.doors.test") == 0) {
        failure(h, WEB_FAIL_TIMEOUT, "Connection timed out after 15000 milliseconds");
    } else if (strcmp(u.host, "refused.doors.test") == 0) {
        failure(h, WEB_FAIL_CONNECT, "Failed to connect to refused.doors.test port 443: Connection refused");
    } else if (strcmp(u.host, "offline.doors.test") == 0) {
        failure(h, WEB_FAIL_OFFLINE, "no network");
    } else if (strcmp(u.host, "html.duckduckgo.com") == 0 && u.scheme == WEB_SCHEME_HTTPS) {
        if (req->progress_cb) {
            req->progress_cb(req->ctx, 0);
        }
        search_results(h, u.path);
    } else if (strcmp(u.host, "doors.test") != 0) {
        char t[WEB_HOST_MAX + 40];

        snprintf(t, sizeof(t), "Could not resolve host: %s", u.host);
        failure(h, WEB_FAIL_DNS, t);
    } else if (u.scheme == WEB_SCHEME_HTTP) {
        char to[WEB_URL_MAX + 32];

        snprintf(to, sizeof(to), "https://doors.test%s", u.path);
        redirect(h, to);
    } else {
        if (req->progress_cb) {
            req->progress_cb(req->ctx, 0);
        }
        page(h, req, u.path);
        if (!h->failed && h->body && h->len > (req->max_bytes ? req->max_bytes : WEB_PAGE_BYTES_MAX)) {
            if (req->keep_cut) {
                h->len = req->max_bytes;
                h->body[h->len] = '\0';
                h->cut = true;
            } else {
                free(h->body);
                h->body = NULL;
                failure(h, WEB_FAIL_TYPE, "too large");
            }
        }
    }
    return h->failed ? -1 : 0;
}

static void fake_close(struct web_fetcher *f)
{
    (void)f;
}

int web_fetcher_fake(struct web_fetcher *f)
{
    memset(f, 0, sizeof(*f));
    f->hop = fake_hop;
    f->close = fake_close;
    f->name = "fake";
    return 0;
}
