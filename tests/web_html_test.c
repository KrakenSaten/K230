/*
 * The Browser's HTML reader (core/web/web_html.h, web_doc.h): what an
 * ordinary page becomes, and that hostile or broken input - unterminated
 * markup, deep nesting, huge attributes, invalid UTF-8, NUL bytes, tag soup,
 * pages past every limit - is read in one bounded pass into a document whose
 * every index is in range. Run under ASan/UBSan by `make web-san-test`.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "web/web_html.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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

/* Every index a consumer follows is in range. */
static int sound(const struct web_doc *d)
{
    size_t i;

    if (d->text_len > WEB_DOC_TEXT_MAX || d->nblocks > WEB_DOC_BLOCK_MAX || d->nruns > WEB_DOC_RUN_MAX ||
        d->nlinks > WEB_DOC_LINK_MAX || d->nimages > WEB_DOC_IMAGE_MAX || d->nforms > WEB_DOC_FORM_MAX ||
        d->nanchors > WEB_DOC_ANCHOR_MAX) {
        return 0;
    }
    for (i = 0; i < d->nforms; i++) {
        const struct web_form *f = &d->forms[i];

        if (f->action < 0 || (size_t)f->action >= d->nlinks || !d->links[f->action].supported ||
            !web_form_encoded_ok(f->name) || !web_form_encoded_ok(f->hidden) || (f->has_field && !f->name[0])) {
            return 0;
        }
    }
    for (i = 0; i < d->nanchors; i++) {
        if (d->anchors[i].off + d->anchors[i].len > d->text_len ||
            (d->nblocks ? d->anchors[i].block >= d->nblocks : d->anchors[i].block != 0)) {
            return 0;
        }
    }
    for (i = 0; i < d->nblocks; i++) {
        const struct web_block *b = &d->blocks[i];

        if (b->type >= WEB_BLOCK_TYPE_COUNT || b->run_first + b->run_count > d->nruns ||
            (b->type == WEB_BLOCK_IMAGE && (b->image < 0 || (size_t)b->image >= d->nimages)) ||
            (b->type == WEB_BLOCK_FORM && (b->image < 0 || (size_t)b->image >= d->nforms)) ||
            (b->type != WEB_BLOCK_IMAGE && b->type != WEB_BLOCK_FORM && b->image != -1) ||
            (b->type == WEB_BLOCK_HEADING ? b->level > 6
             : b->type == WEB_BLOCK_ROW   ? WEB_ROW_COLS(b->level) < 1 || WEB_ROW_COLS(b->level) > WEB_TABLE_COLS_MAX ||
                                            (b->level & ~(WEB_ROW_FIRST | 0x0f))
                                          : b->level > WEB_INDENT_MAX)) {
            return 0;
        }
        if (b->type == WEB_BLOCK_ROW) {
            /* A row has as many cells as it says at most, and starts with one. */
            size_t r;
            int cells = 0;

            for (r = b->run_first; r < b->run_first + b->run_count; r++) {
                cells += (d->runs[r].flags & WEB_RUN_CELL) != 0;
            }
            if (cells > WEB_ROW_COLS(b->level) || (b->run_count && !(d->runs[b->run_first].flags & WEB_RUN_CELL))) {
                return 0;
            }
        }
    }
    for (i = 0; i < d->nruns; i++) {
        const struct web_run *r = &d->runs[i];

        if (r->off + r->len > d->text_len || r->link < -1 || (r->link >= 0 && (size_t)r->link >= d->nlinks) ||
            r->len == 0) {
            return 0;
        }
    }
    for (i = 0; i < d->nlinks; i++) {
        if (d->links[i].off + d->links[i].len > d->text_len) {
            return 0;
        }
    }
    for (i = 0; i < d->nimages; i++) {
        if (d->images[i].src_off + d->images[i].src_len > d->text_len ||
            (d->images[i].link >= 0 && (size_t)d->images[i].link >= d->nlinks)) {
            return 0;
        }
    }
    return 1;
}

/* The document as text: one line per block, "{link text|url}" for links,
 * "<img alt>" for images, "---" for rules. */
static char *flat(const struct web_doc *d)
{
    size_t cap = d->text_len * 3 + 4096;
    char *out = malloc(cap);
    size_t n = 0;
    size_t i;

    for (i = 0; i < d->nblocks; i++) {
        const struct web_block *b = &d->blocks[i];
        size_t r;

        if (b->type == WEB_BLOCK_RULE) {
            n += (size_t)snprintf(out + n, cap - n, "---\n");
            continue;
        }
        if (b->type == WEB_BLOCK_IMAGE) {
            n += (size_t)snprintf(out + n, cap - n, "<img %s>\n", d->images[b->image].alt);
            continue;
        }
        if (b->type == WEB_BLOCK_FORM) {
            const struct web_form *f = &d->forms[b->image];
            size_t ul;
            const char *u = web_doc_link_url(d, f->action, &ul);

            n += (size_t)snprintf(out + n, cap - n, "F:%.*s?%s%s%s[%s]%s%s (%s)\n", (int)ul, u, f->hidden,
                                  f->hidden[0] && f->has_field ? "&" : "", f->has_field ? f->name : "",
                                  f->value, "", f->has_field ? "=" : "", f->label);
            continue;
        }
        n += (size_t)snprintf(out + n, cap - n, "%c%d:", "PHCQIRGNT"[b->type], b->level);
        for (r = b->run_first; r < b->run_first + b->run_count; r++) {
            size_t len;
            const char *t = web_doc_run_text(d, r, &len);

            if (d->runs[r].flags & WEB_RUN_CELL) {
                n += (size_t)snprintf(out + n, cap - n, "|");
            }

            if (d->runs[r].link >= 0) {
                size_t ul;
                const char *u = web_doc_link_url(d, d->runs[r].link, &ul);

                n += (size_t)snprintf(out + n, cap - n, "{%.*s|%.*s%s}", (int)len, t, (int)ul, u,
                                      d->links[d->runs[r].link].supported ? "" : "!");
            } else {
                n += (size_t)snprintf(out + n, cap - n, "%.*s", (int)len, t);
            }
        }
        n += (size_t)snprintf(out + n, cap - n, "\n");
    }
    out[n] = '\0';
    return out;
}

static struct web_url page_url(const char *u)
{
    struct web_url p;

    web_url_parse(u, &p);
    return p;
}

static char *parse(const char *html, const char *charset, struct web_doc *d, struct web_html_info *info)
{
    struct web_url p = page_url("https://example.com/dir/page.html");

    web_doc_init(d);
    web_html_parse(html, strlen(html), &p, charset, d, info);
    return flat(d);
}

static void expect(const char *name, const char *html, const char *want)
{
    struct web_doc d;
    char *got = parse(html, NULL, &d, NULL);
    int ok = strcmp(got, want) == 0 && sound(&d);

    check(name, ok);
    if (!ok) {
        printf("     want: %s     got:  %s", want, got);
    }
    free(got);
    web_doc_free(&d);
}

static void contains(const char *name, const char *html, const char *charset, const char *want)
{
    struct web_doc d;
    char *got = parse(html, charset, &d, NULL);
    int ok = strstr(got, want) != NULL && sound(&d);

    check(name, ok);
    if (!ok) {
        printf("     want within: %s\n     got: %s", want, got);
    }
    free(got);
    web_doc_free(&d);
}

static void survives(const char *name, const char *buf, size_t n)
{
    struct web_doc d;
    struct web_url p = page_url("https://example.com/");

    web_doc_init(&d);
    web_html_parse(buf, n, &p, NULL, &d, NULL);
    check(name, sound(&d));
    web_doc_free(&d);
}

static uint32_t rng = 12345;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static bool img_is(const struct web_doc *d, size_t i, const char *url)
{
    return i < d->nimages && d->images[i].src_len == strlen(url) &&
           memcmp(d->text + d->images[i].src_off, url, d->images[i].src_len) == 0;
}

int main(void)
{
    struct web_doc d;
    struct web_html_info info;
    char *got;
    size_t i;

    /* ---- an ordinary page ------------------------------------------------------- */
    expect("paragraphs, headings and whitespace",
           "<html><head><title> The  Title </title></head><body>\n<h1>Head</h1>\n<p>One\n  two"
           "</p><p>three</p></body></html>",
           "H1:Head\nP0:One two\nP0:three\n");
    got = parse("<title> The \n Title </title><p>x", NULL, &d, NULL);
    check("the title is collapsed and trimmed", strcmp(d.title, "The Title") == 0);
    free(got);
    web_doc_free(&d);
    expect("links resolve against the page",
           "<p>See <a href=\"other.html\">the other</a> and <a href='/root'>root</a>.</p>",
           "P0:See {the other|https://example.com/dir/other.html} and {root|https://example.com/root}.\n");
    expect("unsupported links are kept as words, never as addresses",
           "<p><a href=\"javascript:alert(1)\">run</a> <a href=\"mailto:a@b.c\">mail</a></p>",
           "P0:{run|javascript:!} {mail|mailto:!}\n");
    expect("lists with markers and depth",
           "<ul><li>a</li><li>b<ol><li>c</li><li>d</li></ol></li></ul>",
           "I1:\xe2\x80\xa2 a\nI1:\xe2\x80\xa2 b\nI2:1. c\nI2:2. d\n");
    expect("pre keeps its lines", "<pre>a  b\n  c</pre><p>x  y</p>", "C0:a  b\n  c\nP0:x y\n");
    expect("blockquote, rule, table",
           "<blockquote>q</blockquote><hr><table><tr><td>1</td><td>2</td></tr><tr><th>3</th></tr></table>",
           "Q1:q\n---\nT18:|1|2\nT2:|3\n");
    /* ---- tables ----------------------------------------------------------------- */
    expect("a data table is a grid: rows, cells, an empty cell, a spanning cell",
           "<table><tr><th>Name</th><th>Size</th><th>Date</th></tr><tr><td>a.txt</td><td></td><td>today</td></tr>"
           "<tr><td colspan=2>both</td><td><a href=/x>x</a></td></tr></table><p>after</p>",
           "T19:|Name|Size|Date\nT3:|a.txt| |today\nT3:|both| |{x|https://example.com/x}\nP0:after\n");
    got = parse("<table><tr><th>h</th><td>d</td></tr><tr><td>1</td><td>2</td></tr></table>", NULL, &d, NULL);
    check("a header cell is strong", d.nruns == 4 && (d.runs[0].flags & WEB_RUN_STRONG) &&
                                         !(d.runs[1].flags & WEB_RUN_STRONG));
    free(got);
    web_doc_free(&d);
    expect("paragraphs inside a cell stay in the cell",
           "<table><tr><td><p>a</p><p>b</p></td><td><div>c</div></td></tr><tr><td>1</td><td>2</td></tr></table>",
           "T18:|a b|c\nT2:|1|2\n");
    expect("two tables in a row are two tables",
           "<table><tr><td>1</td><td>2</td></tr><tr><td>3</td><td>4</td></tr></table>"
           "<table><tr><td>5</td><td>6</td></tr><tr><td>7</td><td>8</td></tr></table>",
           "T18:|1|2\nT2:|3|4\nT18:|5|6\nT2:|7|8\n");
    expect("a table that places things is not a grid: each cell is its own block",
           "<table><tr><td><ul><li>menu</li></ul></td><td><h2>Title</h2><p>Text</p></td></tr></table>",
           "I1:\xe2\x80\xa2 menu\nH2:Title\nP0:Text\n");
    expect("a table in a table is layout, inside and out",
           "<table><tr><td><table><tr><td>a</td><td>b</td></tr><tr><td>c</td><td>d</td></tr></table></td>"
           "<td>e</td></tr></table>",
           "P0:a\nP0:b\nP0:c\nP0:d\nP0:e\n");
    expect("a table with a rowspan, or one row, is read across",
           "<table><tr><td rowspan=2>a</td><td>b</td></tr><tr><td>c</td></tr></table>"
           "<table><tr><td>x</td><td>y</td></tr></table>",
           "P0:a | b\nP0:c\nP0:x | y\n");
    expect("a one-column table is its cells",
           "<table><tr><td>a</td></tr><tr><td>b</td></tr></table>", "P0:a\nP0:b\n");
    expect("a table never closed is not a grid", "<table><tr><td>a</td><td>b</td></tr><tr><td>c</td><td>d</td></tr>",
           "P0:a\nP0:b\nP0:c\nP0:d\n");
    {
        char cell[1200];

        memset(cell, 'x', 400);
        snprintf(cell + 400, sizeof(cell) - 400, "</td><td>b</td></tr><tr><td>c</td><td>d</td></tr></table>");
        got = malloc(2000);
        snprintf(got, 2000, "<table><tr><td>%s", cell);
        contains("prose in a table is prose", got, NULL, "P0:b\nP0:c\n");
        free(got);
    }
    expect("more cells than the table said join the last",
           "<table><tr><td>1</td><td>2</td></tr><!-- <td> --><tr><td>3</td><td>4</td></tr></table>",
           "T18:|1|2\nT2:|3|4\n");

    /* ---- anchors and fragments -------------------------------------------------- */
    got = parse("<h1 id=top>Top</h1><p>x <a name=mid></a>y</p><h2 id=\"S 1\">bad</h2><h2 id=end>End</h2>"
                "<p><a href=\"#end\">go</a> <a href=\"other.html#a b\">far</a></p>",
                NULL, &d, NULL);
    check("ids and named anchors name their blocks",
          d.nanchors == 3 && web_doc_find_anchor(&d, "top") == 0 && web_doc_find_anchor(&d, "mid") == 1 &&
              web_doc_find_anchor(&d, "end") == 3 && web_doc_find_anchor(&d, "S 1") < 0 && sound(&d));
    check("a link keeps its fragment, made safe",
          strstr(got, "{go|https://example.com/dir/page.html#end}") &&
              strstr(got, "{far|https://example.com/dir/other.html#a%20b}"));
    free(got);
    web_doc_free(&d);
    got = parse("<p>x</p><a id=last></a>", NULL, &d, NULL);
    check("an anchor after the last block names the last block", d.nanchors == 1 &&
                                                                     web_doc_find_anchor(&d, "last") == 0 && sound(&d));
    free(got);
    web_doc_free(&d);
    {
        char *many = malloc(64 * 400);
        size_t o = 0;
        int k;

        for (k = 0; k < 400; k++) {
            o += (size_t)sprintf(many + o, "<p id=a%d>x</p>", k);
        }
        got = parse(many, NULL, &d, NULL);
        check("anchors are bounded", d.nanchors == WEB_DOC_ANCHOR_MAX && sound(&d));
        free(got);
        free(many);
        web_doc_free(&d);
    }
    expect("br is a line break", "<p>a<br>b<br/>c</p>", "P0:a\nb\nc\n");
    expect("images: kept with alt, trackers and icons dropped",
           "<p>x<img src=\"a.jpg\" alt=\"A cat\" width=300>y</p><img src=t.gif width=1 height=1>"
           "<img src=i.png width=16 height=16 alt=\"icon\"><img src=pic.svg alt=vector>",
           "P0:x\n<img A cat>\nP0:y\nP0:[icon][vector]\n");
    got = parse("<img src=\"//cdn.example.org/p.png?x=1\" alt=a width=200>", NULL, &d, NULL);
    check("an image keeps its resolved address for the helper",
          d.nimages == 1 && strncmp(d.text + d.images[0].src_off, "https://cdn.example.org/p.png?x=1",
                                    d.images[0].src_len) == 0);
    free(got);
    web_doc_free(&d);
    expect("inline flags", "<p>a <code>b</code> <b>c</b> <em>d</em></p>", "P0:a b c d\n");
    got = parse("<p>a <code>b</code> <b>c</b> <em>d</em></p>", NULL, &d, NULL);
    check("code, strong and em are run flags",
          d.nruns == 6 && d.runs[1].flags == WEB_RUN_CODE && d.runs[3].flags == WEB_RUN_STRONG &&
              d.runs[5].flags == WEB_RUN_EM);
    free(got);
    web_doc_free(&d);

    /* ---- what is not shown ------------------------------------------------------ */
    expect("script and style are skipped, noscript is shown",
           "<script>document.write('<p>no</p>')</script><style>p{color:red}</style>"
           "<noscript><p>shown</p></noscript><p>ok</p>",
           "P0:shown\nP0:ok\n");
    expect("a script cannot end itself early with a string",
           "<script>var s = \"<p>no</p>\";</script><p>ok</p>", "P0:ok\n");
    expect("hidden, a screen-reader-only class, display:none",
           "<div hidden><p>a</p></div><span class=\"x sr-only\">b</span><span class=visually-hidden>b2</span>"
           "<div style=\"color: red; display : none\"><div>c</div></div><p>d</p>",
           "P0:d\n");
    expect("aria-hidden is drawn: it hides from screen readers only (NRK, VG headlines)",
           "<h2 aria-label=\"Viking reddet\"><span aria-hidden=\"true\">Viking reddet</span></h2>"
           "<p class=\"not-sr-only\">e</p>",
           "H2:Viking reddet\nP0:e\n");
    expect("svg, video, select, button are skipped",
           "<svg><text>s</text><svg>t</svg></svg><video>v</video><select><option>o</select>"
           "<button>b</button><p>ok</p>",
           "P0:ok\n");
    expect("head text is not the page", "<head><meta charset=utf-8><link rel=x>junk</head><p>ok</p>",
           "P0:ok\n");
    /* ---- forms ------------------------------------------------------------------ */
    expect("a search form is one Browser can send",
           "<form action=/s?old=1><input type=hidden name=\"a b\" value=\"1&2\"><input name=q value=hi "
           "placeholder=Find><input type=submit value=Go><button>Go</button></form><p>after</p>",
           "F:https://example.com/s?a+b=1%262&q[hi]= (Find)\nP0:after\n");
    expect("a form with no action goes to its own page; a checked box is sent, an unchecked one is not",
           "<form><input type=search name=q><input type=checkbox name=x checked><input type=radio name=y value=2>"
           "</form>",
           "F:https://example.com/dir/page.html?x=on&q[]= ()\n");
    expect("a button alone is a form too",
           "<form action=/next><input type=hidden name=s value=10><input type=submit value=Next></form>",
           "F:https://example.com/next?s=10[] (Next)\n");
#define CANNOT "N0:This page has a form Browser cannot send: Browser sends simple search forms only, never a " \
               "password or a form that posts data.\n"
    expect("a form that posts is not sent, and is said once",
           "<form method=post action=/s><input name=q></form><p>after</p><form method=POST><input name=r></form>",
           CANNOT "P0:after\n");
    expect("a password is never put in an address",
           "<form action=/login><input name=user><input type=password name=pw></form>", CANNOT);
    expect("two text fields, a long text, a file: not sent",
           "<form action=/a><input name=a><input name=b></form><form action=/b><textarea name=t>x</textarea>"
           "<input name=q></form><form action=/c><input type=file name=f></form>",
           CANNOT);
    expect("a form to somewhere Browser does not go is not sent",
           "<form action=\"javascript:x()\"><input name=q></form><form action=\"http://example.com/s\">"
           "<input name=q></form>",
           CANNOT);
    expect("a field with no name sends nothing", "<form action=/s><input></form>", CANNOT);
    {
        char *many = malloc(20000);
        size_t o = 0;
        int k;

        o += (size_t)sprintf(many, "<form action=/s><input name=q>");
        for (k = 0; k < 200; k++) {
            o += (size_t)sprintf(many + o, "<input type=hidden name=field%d value=valuevaluevalue>", k);
        }
        sprintf(many + o, "</form>");
        expect("a form with more fixed fields than fit is not sent", many, CANNOT);
        o = 0;
        for (k = 0; k < 12; k++) {
            o += (size_t)sprintf(many + o, "<form action=/s%d><input name=q></form>", k);
        }
        got = parse(many, NULL, &d, NULL);
        check("forms are bounded", d.nforms == WEB_DOC_FORM_MAX && sound(&d));
        free(got);
        free(many);
        web_doc_free(&d);
    }
    expect("a form never closed still ends with the page", "<form action=/s><input name=q><p>text",
           "P0:text\nF:https://example.com/s?q[]= ()\n");
    expect("meta refresh is shown as a link, not followed",
           "<meta http-equiv=\"refresh\" content=\"0; URL='/next'\"><p>x</p>",
           "N0:This page sends you on to: {https://example.com/next|https://example.com/next}\nP0:x\n");
    expect("an iframe becomes a link", "<iframe src=\"/frame\">fallback</iframe><p>x</p>",
           "N0:Embedded page: {https://example.com/frame|https://example.com/frame}\nP0:x\n");
    expect("base href moves where links point",
           "<base href=\"https://other.example/x/\"><a href=y>y</a>",
           "P0:{y|https://other.example/x/y}\n");
    expect("comments, doctype and processing instructions", "<!DOCTYPE html><!-- c <p>no</p> --><?xml x?><p>ok</p>",
           "P0:ok\n");

    /* ---- characters ------------------------------------------------------------- */
    expect("entities", "<p>&amp;&lt;&gt;&quot;&#65;&#x42;&eacute;&copy;&hellip;&amp x &bogus; &#0; &#x110000;</p>",
           "P0:&<>\"AB\xc3\xa9\xc2\xa9\xe2\x80\xa6& x &bogus; ? ?\n");
    expect("a split reference is not a reference", "<p>AT&T &#</p>", "P0:AT&T &#\n");
    contains("windows-1252 declared in a meta", "<meta charset=windows-1252><p>caf\xe9 \x93q\x94</p>", NULL,
             "caf\xc3\xa9 \xe2\x80\x9cq\xe2\x80\x9d");
    contains("the header charset wins", "<meta charset=utf-8><p>\xe9</p>", "ISO-8859-1", "P0:\xc3\xa9");
    contains("undeclared invalid UTF-8 is read as windows-1252", "<p>M\xf8te</p>", NULL, "M\xc3\xb8te");
    contains("undeclared valid UTF-8 stays UTF-8", "<p>M\xc3\xb8te</p>", NULL, "M\xc3\xb8te");
    got = parse("<meta charset=shift_jis><p>x</p>", NULL, &d, &info);
    check("an unsupported charset is said, in a note",
          info.charset == WEB_CHARSET_UNSUPPORTED && strstr(got, "shift_jis") != NULL);
    free(got);
    web_doc_free(&d);
    contains("broken UTF-8 in a declared UTF-8 page becomes '?'", "<meta charset=utf-8><p>a\xc3(b\xed\xa0\x80</p>",
             NULL, "a?(b???");
    contains("control characters and zero-width spaces are dropped", "<p>a\x01\x1b" "b\xe2\x80\x8b" "c</p>",
             NULL, "P0:abc");

    /* ---- hostile and broken input -------------------------------------------------- */
#define SURVIVES(name, lit) survives(name, lit, sizeof(lit) - 1)
    SURVIVES("an empty page", "");
    SURVIVES("a lone <", "<");
    SURVIVES("an unterminated comment", "<p>a<!-- never");
    SURVIVES("an unterminated tag", "<p>a<a href='x");
    SURVIVES("an unterminated attribute", "<a href=\"https://example.com/");
    SURVIVES("an unterminated script", "<script>for(;;){}");
    SURVIVES("an unterminated title", "<title>abc");
    SURVIVES("an end tag at the very end", "<p>a</");
    SURVIVES("a reference at the very end", "<p>a&#x");
    SURVIVES("NUL bytes", "<p>a\0b<\0a href=\0>c</a>");
    {
        size_t n = 3u * 1024u * 1024u;
        char *big = malloc(n + 1);

        for (i = 0; i < n; i += 4) {
            memcpy(big + i, "<p>x", 4);
        }
        big[n] = '\0';
        web_doc_init(&d);
        {
            struct web_url p = page_url("https://example.com/");

            web_html_parse(big, n, &p, NULL, &d, NULL);
        }
        check("3 MB of paragraphs: cut at the block limit and marked truncated",
              d.truncated && d.nblocks == WEB_DOC_BLOCK_MAX && sound(&d));
        web_doc_free(&d);

        for (i = 0; i + 5 <= n; i += 5) {
            memcpy(big + i, "<div>", 5);
        }
        survives("a million nested divs", big, n - (n % 5));

        memset(big, 'x', n);
        memcpy(big, "<a href=\"", 9);
        survives("a 3 MB attribute value", big, n);

        memset(big, 'y', n);
        memcpy(big, "<p>", 3);
        web_doc_init(&d);
        {
            struct web_url p = page_url("https://example.com/");

            web_html_parse(big, n, &p, NULL, &d, NULL);
        }
        check("3 MB of text: cut at the text limit", d.truncated && d.text_len < WEB_DOC_TEXT_MAX && sound(&d));
        web_doc_free(&d);

        n = 0;
        for (i = 0; i < 2000; i++) {
            n += (size_t)sprintf(big + n, "<a href=\"/l%zu\">l%zu</a> ", i, i);
        }
        web_doc_init(&d);
        {
            struct web_url p = page_url("https://example.com/");

            web_html_parse(big, n, &p, NULL, &d, NULL);
        }
        check("2000 links: 500 addresses kept, the text of the rest stays", d.nlinks == WEB_DOC_LINK_MAX &&
                                                                              strstr(d.text, "l1999") && sound(&d));
        web_doc_free(&d);

        n = 0;
        for (i = 0; i < 100; i++) {
            n += (size_t)sprintf(big + n, "<img src=\"/i%zu.jpg\" alt=\"i%zu\" width=100 height=100>", i, i);
        }
        web_doc_init(&d);
        {
            struct web_url p = page_url("https://example.com/");

            web_html_parse(big, n, &p, NULL, &d, NULL);
        }
        check("100 images: 16 kept, the rest as their words", d.nimages == WEB_DOC_IMAGE_MAX &&
                                                                strstr(d.text, "[i99]") && sound(&d));
        web_doc_free(&d);

        /* Tag soup: random pieces of markup, many times over. */
        {
            static const char *const pieces[] = {
                "<p>", "</p>", "<a href=\"x\">", "</a>", "<li>", "<ul>", "</ul>", "<ol>", "</ol>",
                "<pre>", "</pre>", "<h2>", "</h2>", "<img src=a.png width=100>", "<br>", "<hr>",
                "<blockquote>", "</blockquote>", "<table><tr><td>", "</td><td>", "<script>", "</script>",
                "<style>", "<!--", "-->", "<", ">", "&", "&amp;", "&#", "&#x1F600;", "\xc3", "\xa9",
                "\xf0\x9f\x98\x80", "\"", "'", "=", " ", "\n", "text", "<title>", "</title>", "<svg>",
                "</svg>", "<div hidden>", "</div>", "<form>", "<meta charset=latin1>", "<base href=/b/>",
                "<code>", "</code>", "<b>", "<textarea>", "<iframe src=f>", "</iframe>", "\0",
            };
            size_t np = sizeof(pieces) / sizeof(pieces[0]);
            int round;
            int bad = 0;

            for (round = 0; round < 3000; round++) {
                size_t len = 0;
                size_t want = rnd() % 4000;
                struct web_url p = page_url("https://example.com/a/b");

                while (len < want && len + 64 < n) {
                    const char *pc = pieces[rnd() % np];
                    size_t pl = pc[0] ? strlen(pc) : 1;

                    memcpy(big + len, pc, pl);
                    len += pl;
                }
                web_doc_init(&d);
                web_html_parse(big, len, &p, NULL, &d, NULL);
                bad += !sound(&d);
                web_doc_free(&d);
            }
            check("3000 rounds of tag soup: every document sound", bad == 0);
            bad = 0;
            for (round = 0; round < 2000; round++) {
                size_t len = rnd() % 3000;
                struct web_url p = page_url("https://example.com/");

                for (i = 0; i < len; i++) {
                    big[i] = (char)(rnd() & 0xff);
                }
                web_doc_init(&d);
                web_html_parse(big, len, &p, NULL, &d, NULL);
                bad += !sound(&d);
                web_doc_free(&d);
            }
            check("2000 rounds of random bytes: every document sound", bad == 0);
        }
        free(big);
    }

    /* ---- text/plain -------------------------------------------------------------------- */
    web_doc_init(&d);
    web_text_parse("line one\nline  two\n\n\npara <b>two</b>\r\n", 37, NULL, &d);
    got = flat(&d);
    check("plain text: preformatted paragraphs, markup left alone",
          strcmp(got, "C0:line one\nline  two\nC0:para <b>two</b>\n") == 0 && sound(&d));
    free(got);
    web_doc_free(&d);

    check("charset names", web_charset_from_name("UTF-8", 5) == WEB_CHARSET_UTF8 &&
                               web_charset_from_name("Windows-1252", 12) == WEB_CHARSET_LATIN1 &&
                               web_charset_from_name("koi8-r", 6) == WEB_CHARSET_UNSUPPORTED);

    /* ---- DuckDuckGo's pages ------------------------------------------------------------- */
    {
        struct web_url ddg = page_url("https://html.duckduckgo.com/html/?q=x");
        static const char results[] =
            "<form action=\"/html/\" method=\"post\"><input name=q></form>"
            "<div class=\"result results_links result--ad\"><a href=\"//duckduckgo.com/y.js?ad=1\">Buy</a></div>"
            "<div class=\"result web-result\"><h2><a class=\"result__a\" "
            "href=\"//duckduckgo.com/l/?uddg=https%3A%2F%2Fexample.org%2Fa%3Fb%3D1%26c%3D2&amp;rut=abc\">One</a></h2>"
            "<a href=\"//duckduckgo.com/l/?rut=1&amp;uddg=javascript%3Aalert(1)\">Two</a>"
            "<a href=\"/l/?uddg=file%3A%2F%2F%2Fetc%2Fpasswd\">Three</a></div>";

        web_doc_init(&d);
        web_html_parse(results, sizeof(results) - 1, &ddg, NULL, &d, NULL);
        got = flat(&d);
        check("a DuckDuckGo result opens the site itself, not the redirector",
              strstr(got, "{One|https://example.org/a?b=1&c=2}") != NULL);
        check("only an http(s) address is taken out of the redirector",
              strstr(got, "{Two|https://duckduckgo.com/l/?rut=1&uddg=javascript%3Aalert(1)}") != NULL &&
                  strstr(got, "{Three|https://html.duckduckgo.com/l/?uddg=file%3A%2F%2F%2Fetc%2Fpasswd}") != NULL);
        check("sponsored results are left out, and its own search box is not remarked on",
              strstr(got, "Buy") == NULL && strstr(got, "cannot send") == NULL && sound(&d));
        free(got);
        web_doc_free(&d);
    }
    contains("the same link on any other page is left as it is",
             "<a href=\"https://duckduckgo.com/l/?uddg=https%3A%2F%2Fexample.org%2F\">x</a>", NULL,
             "{x|https://duckduckgo.com/l/?uddg=https%3A%2F%2Fexample.org%2F}");
    expect("a lazy picture and its noscript copy in one link are one picture; two links keep two",
           "<a href=/a><img src=/1.jpg alt=A><noscript><img src=/1b.jpg alt=A></noscript></a>"
           "<a href=/b><img src=/2.jpg alt=B></a><a href=/c><img src=/3.jpg alt=C></a>"
           "<figure><img src=/4.jpg alt=D><noscript><img src=/4b.jpg alt=D></noscript></figure>"
           "<p>x</p><noscript><img src=/5.jpg alt=E></noscript>",
           "<img A>\n<img B>\n<img C>\n<img D>\nP0:x\n<img E>\n");
    expect("a picture with only a srcset takes its first candidate",
           "<img srcset=\"/a.jpg 1x, /b.jpg 2x\" alt=A width=200>", "<img A>\n");
    {
        struct web_doc d;
        struct web_url page;

        web_url_parse("https://example.org/", &page);
        web_doc_init(&d);
        web_html_parse("<img src=\"/thumb?w=40\" alt=A srcset=\"/i?w=40 40w, /i?w=480 480w, /i?w=720 720w, "
                       "/i?w=1440 1440w\"><img src=\"/s.jpg\" alt=B srcset=\"/b?w=200 200w, /b?w=320 320w\">"
                       "<img src=\"/c.jpg\" alt=C srcset=\"/c?w=900 900w, /c?w=1600 16\">",
                       strlen("<img src=\"/thumb?w=40\" alt=A srcset=\"/i?w=40 40w, /i?w=480 480w, /i?w=720 720w, "
                              "/i?w=1440 1440w\"><img src=\"/s.jpg\" alt=B srcset=\"/b?w=200 200w, /b?w=320 320w\">"
                              "<img src=\"/c.jpg\" alt=C srcset=\"/c?w=900 900w, /c?w=1600 16\">"),
                       &page, NULL, &d, NULL);
        check("a srcset with widths wins over src: the smallest of at least 640 px",
              d.nimages == 3 && img_is(&d, 0, "https://example.org/i?w=720"));
        check("a srcset of small candidates gives its widest",
              d.nimages == 3 && img_is(&d, 1, "https://example.org/b?w=320"));
        check("a candidate cut short (no whole w descriptor) is never taken",
              d.nimages == 3 && img_is(&d, 2, "https://example.org/c?w=900"));
        web_doc_free(&d);
    }

    printf("web_html_test: %d check(s), %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
