#!/usr/bin/env python3
"""A stand-in for pos-library that speaks protocol 1 (tests/library_compat_test.sh).

The Library's real helper needs libzim and an archive. This one needs
neither: it answers the Library's own addresses (core/web/web_library.h) with
small fixed pages, in the line protocol as it was before Browser 2.0 - hello
says 1, and no form, anchor or table row is ever sent. What it holds is that
the 2.0 screen and view still work with a helper that has not moved on.

    fake_library_helper.py session [--images DIR]

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import sys
import urllib.parse

ORIGIN = "https://library.invalid/"


def esc(s):
    return s.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n")


def say(*fields):
    sys.stdout.write("\t".join(str(f) for f in fields) + "\n")
    sys.stdout.flush()


def page(seq, url, title, blocks, links=()):
    """blocks: (type, level, [(flags, link, text)])"""
    say("page", seq, 1, 200, esc(url), esc(title))
    for i, u in enumerate(links):
        say("link", i, 1, esc(u))
    for btype, level, runs in blocks:
        say("block", btype, level, -1)
        for flags, link, text in runs:
            say("run", flags, link, esc(text))
    say("end", seq)
    say("idle", seq)


def answer(seq, url):
    path = url[len(ORIGIN):] if url.startswith(ORIGIN) else None
    if path is None:
        say("fail", seq, "url", 0, esc(url), "not an address of the collection")
        say("idle", seq)
    elif path == "~library/main":
        page(seq, url, "Test collection",
             [(1, 1, [(0, -1, "Test collection")]),
              (0, 0, [(0, -1, "A stand-in collection of two articles: "), (0, 0, "Greenhouse effect"),
                      (0, -1, " and "), (0, 1, "Lighthouse"), (0, -1, ".")])],
             [ORIGIN + "Greenhouse_effect", ORIGIN + "Lighthouse"])
    elif path == "~library/about":
        page(seq, url, "About this collection", [(1, 1, [(0, -1, "About")]), (0, 0, [(0, -1, "Two articles.")])])
    elif path.startswith("~library/search?q="):
        q = urllib.parse.unquote_plus(path.split("=", 1)[1])
        page(seq, url, "Search: " + q,
             [(1, 2, [(0, -1, "Results for " + q)]), (4, 1, [(0, -1, "\u2022 "), (0, 0, "Greenhouse effect")])],
             [ORIGIN + "Greenhouse_effect"])
    elif path == "Greenhouse_effect":
        page(seq, url, "Greenhouse effect",
             [(1, 1, [(0, -1, "Greenhouse effect")]),
              (0, 0, [(0, -1, "The greenhouse effect warms a planet's surface: its atmosphere lets sunlight in and "
                              "holds some of the heat that would leave. "), (2, -1, "Bold words"),
                      (0, -1, " and a link to the "), (0, 0, "lighthouse"), (0, -1, ".")]),
              (3, 1, [(0, -1, "A quotation, for the look of one.")])],
             [ORIGIN + "Lighthouse"])
    elif path == "Lighthouse":
        page(seq, url, "Lighthouse", [(1, 1, [(0, -1, "Lighthouse")]), (0, 0, [(0, -1, "A tower with a light.")])])
    else:
        say("fail", seq, "notfound", 0, esc(url), "no such entry")
        say("idle", seq)


def main():
    if len(sys.argv) < 2 or sys.argv[1] != "session":
        return 2
    say("hello", 1, "library")
    for line in sys.stdin:
        f = line.rstrip("\n").split("\t")
        if f[0] == "quit":
            break
        if f[0] == "open" and len(f) == 5:
            answer(int(f[1]), f[4])
        elif f[0] in ("stop",):
            pass
        else:
            # A protocol-1 helper is never sent anything newer.
            sys.stderr.write("fake-library: unexpected command %r\n" % f[0])
            sys.stderr.flush()
    return 0


if __name__ == "__main__":
    sys.exit(main())
