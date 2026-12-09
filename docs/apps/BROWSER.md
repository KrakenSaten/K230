# Browser: the web on the unit

**Status: Browser 2.0 - decisions approved, hardware acceptance pending**
(2026-12-08, branch `claude/doors-browser-2-0-5522af`, PR 224). The owner
approved the implementation to go on to hardware acceptance and its
decisions: DuckDuckGo as the one search provider, isolated private sessions,
the shared clipboard and shortcut hook, immersive navigation in both
orientations, 20 px page text (subject to the hardware gate) and WebP with
the image's libwebp. Browser 1 (accepted 2026-09-27, hardware gate
docs/hardware/BROWSER_GATE.md) is what master ran before it. The engine
decision is ADR-009; what 2.0 adds is its Amendment 3 (ACCEPTED 2026-12-08;
the litehtml spike in it is deferred until after hardware acceptance). The
screen is Design System §70 (direction approved, gate open). **2.0 has been
built and run in the simulator, cross-built, and built into a flashable
image. It has not been on a unit**: §11 says exactly what was checked where,
and §13 is the hardware acceptance it still owes.

Browser reads web pages: text with headings, bold and code, lists, quotations,
tables, pictures and simple search forms, over HTTPS and HTTP. It has tabs,
private tabs, bookmarks, a searchable history, a search of the page, four
text sizes, full-screen reading and a physical keyboard's shortcuts, and it
searches at DuckDuckGo. It is still a reader, not a layout engine: there is
no JavaScript and no CSS layout (§2, §12).

The Library (docs/apps/LIBRARY.md, ADR-015) is this screen, view and session
in a Library mode with a helper of its own (`apps/browser/browser_app.h`): it
gets the 2.0 screen, one tab, and none of the network's features.

Contents:

1. What the platform offers
2. The engine: still a reader, and why
3. Architecture
4. What it shows, and what it does not
5. Addresses, search and navigation
6. Tabs, private tabs, and what memory they take
7. Limits and dependencies
8. Security and privacy
9. The screen
10. What it remembers
11. Tests, validation and measurements
12. Known limitations
13. Hardware acceptance still owed

---

## 1. What the platform offers

Evidence classes follow AGENTS.md. Rows not marked otherwise repeat
docs/apps/ZABBIX.md §1, which was checked against the image build.

| Area | Finding | Class | Evidence |
| --- | --- | --- | --- |
| Web engines | **none** in the image: no WebKit/WPE/cog, Qt WebEngine, Chromium, NetSurf, Dillo, Links | CONFIRMED | ZABBIX.md §1 (`.config`); re-checked 2026-12-08 in the 0.6.0 build tree: `BR2_PACKAGE_NETSURF`, `_SDL`, `_SDL2`, `_DIRECTFB` not set |
| Windowing | none: LVGL 9.5 on DRM is the only graphics stack; DRM master handoff to another process is unproven (ADR-002 point 6) | CONFIRMED | ZABBIX.md §1; ADR-002 |
| HTTP/TLS | libcurl 8.12.1 on OpenSSL 3.4.1, Mozilla CA bundle in `/etc/ssl/certs` | CONFIRMED | ZABBIX.md §1 |
| Pictures | libjpeg 9f, libpng 1.6.46, zlib; **libwebp 1.5.0 is in the image** (`BR2_PACKAGE_WEBP=y`, `libwebp.so.7`) and, since 2.0, a dependency of the Doors package; no giflib | CONFIRMED (sysroot of the 0.6.0 build, 2026-12-08) | ADR-009 Amendment 3 |
| LVGL | spans on (`LV_USE_SPAN 1`); **no snapshot** (`LV_USE_SNAPSHOT 0`), so a tab card cannot be a picture of its page; canvas on; image cache off (`LV_CACHE_DEF_SIZE 0`) | CONFIRMED (the sysroot's `lv_conf.h`, 2026-12-08) | |
| Fonts | IBM Plex bitmaps: ASCII, Latin-1, some punctuation and arrows; sans regular 16-28 px, sans semibold 20-48 px, mono 14-28 px. No italic face, no CJK, no emoji | CONFIRMED | tools/design/gen_fonts.sh |
| Panel | 4.1 in AMOLED, 568 x 1232 | DOCUMENTED | docs/hardware/T-DISPLAY-K230.md |
| Network | Ethernet (ifupdown) and Wi-Fi (netd); DNS from udhcpc | CONFIRMED | ZABBIX.md §1 |
| Clock | no RTC: 1970 until NTP answers, so certificates cannot be checked before then | CONFIRMED | T-DISPLAY-K230.md |
| RAM, storage | 1 GiB (about 930 MB available); 600 MB rootfs, about 120 MB free | CONFIRMED | ZABBIX.md §1 |
| Toolchain | glibc, gcc 14 (Xuantie), C11 | DOCUMENTED | BUILD_ENVIRONMENT.md |

## 2. The engine: still a reader, and why

Browser 2.0 was asked to look again at the engine rather than keep it because
it exists. ADR-009 Amendment 3 has the comparison with its sources; in short:

| | WPE WebKit / Chromium | NetSurf | litehtml | **First-party reader (kept)** |
| --- | --- | --- | --- | --- |
| What it is | a full engine | a small browser; its parser, DOM and CSS libraries are separate, its layout is not | an HTML/CSS layout library that calls the host to draw | HTML to a flat document, drawn with LVGL |
| Licence | LGPL / BSD | libraries MIT; **the core with the layout is GPL-2.0-only** | BSD-3 (bundled gumbo Apache-2.0) | Apache-2.0, first-party |
| On the rootfs | `libwpewebkit` alone is **94.7 MB** installed on riscv64 against about 120 MB free, before glib, ICU, libsoup, GStreamer and a GL stack | about 3.6 MB (Debian `netsurf-fb`, riscv64) | about 1 MB (not measured here) plus FreeType text and TrueType fonts | **about 170 KB** of helper |
| Display | EGL/GBM/Wayland | its own frontends: GTK, or a framebuffer one that Buildroot 2025.02.1 builds only on **SDL 1.2**, which the image does not have; no DRM surface | whatever the host draws | LVGL, in the shell, like every app |
| CSS layout | yes | good | CSS2 and much of CSS3 | no |
| JavaScript | yes | Duktape, off by default; its own project rates it "just started" and says it "lacks support for dynamic content" | no | no |
| Looks like Doors, follows theme, text size and both orientations by reflow | no | no | only if text is drawn by the shell, which it is not | **yes** |

What that means:

- **JavaScript is out of reach.** A JavaScript engine alone is small (QuickJS
  about 370 KB), but it has no DOM, no layout and no browser API; running a
  site's scripts needs those, and they are most of a browser engine. NetSurf,
  the one small engine that tried, is where the table says. Pages that are
  built by their scripts will not work in any engine this unit can carry.
- **CSS layout has one candidate, and it is not adopted here.** litehtml in
  the helper, drawing a page to pixels the shell shows, is the only option
  whose licence, size and structure fit. It would also change what Browser is:
  text becomes pixels (no reflow on rotation without drawing again, no
  following the theme, no page text size by a font change, a text layer to
  keep for find and copy), the helper needs FreeType and TrueType fonts the
  image does not ship as files, and a page becomes megabytes of pixels where
  it is kilobytes of text. Whether that trade is wanted is the owner's
  decision; Amendment 3 proposes a measured spike, not an adoption.
- **The reader had room left, and 2.0 takes it**: tables as grids, forms that
  are a link in disguise, bold, anchors, DuckDuckGo's results read as they are
  meant, WebP. §4 lists it.

## 3. Architecture

```text
 Browser screen (apps/browser/browser_app.c, LVGL)           shell process
   │  browser_page.c    a document drawn as LVGL objects
   │  browser_view.c    what is shown and allowed (pure C)
   │  browser_tabs.c    tabs, the tab file, suggestions, forms, find (pure C)
   │  browser_session.c the helper's lifecycle (pure C)
   │  core/web: web_doc, web_proto, web_url, web_history, web_store, web_places
   │
   │ socketpair, line protocol 2 (web_proto.h)    + picture files (RGB565) in
   ▼                                                 /run/pocketos/browser.XXXXXX (0700)
 pos-browser (tools/browser/pos_browser.c)                   helper process
   core/web: web_fetch (redirect rules) → web_fetch_curl (libcurl + OpenSSL)
             web_html (HTML → document), web_image (libjpeg, libpng, libwebp)
             web_fake (the fake network)
```

Unchanged from Browser 1, and still the point of ADR-009:

- **Everything that touches the network or untrusted bytes is in the
  helper**: HTTP, TLS, the HTML reader, the picture decoders. The shell links
  only the bounded document, the line protocol, the address rules and its own
  small files (`tests/browser_lint.sh`).
- **The helper starts with the first page**, lives while the screen is open,
  and goes with it and with the shell (`PR_SET_PDEATHSIG`, close-on-exec).
- **The LVGL thread never waits on the network**: it reads a socket that
  already has data (`MSG_DONTWAIT`) and picture files the helper finished.
- **Watchdog**: no hello in 3 s, silence past 60 s while loading, or a STOP not
  answered in 4 s kills the helper; more than four failures a minute stop the
  restarts and the page says why.
- **The document crosses as data, pictures as pixels**; the shell's reader
  checks every line and drops a damaged page whole.
- **The same helper draws RIFT's basemap** in its `tiles` mode (ADR-009
  Amendments 1 and 2), a separate process started by RIFT. Nothing of 2.0
  changes it or its requests.

New in 2.0:

- **Protocol 2** adds four things to a page - `form` (a form the page may
  send), `anchor` (a place a link can point at), table rows (a block type
  whose runs mark their cells) and bold runs that are now drawn - and two to
  the commands: the `p` flag on `open` (fetch in the private session) and
  `forget` (end it). The reader checks each as strictly as the rest: a form's
  address must be a link the shell would open, its fixed fields must already
  be percent-encoded, an anchor must name a block that exists. A helper that
  says protocol 1 (an older pos-library) is still accepted and is sent none of
  the new commands.
- **One helper, one page at a time, for all tabs.** Only the tab on screen
  loads (§6).
- **A second fetcher for private tabs** (§6, §8).
- **Drawing** is `browser_page.c`: one LVGL object per block, 8 ms of them per
  tick in chunks of 24, with a table's rows in a frame of their own.
- **Shortcuts** come through `pos_input_set_shortcuts()` (ui/pocketui): a key
  pressed with Ctrl or Alt held is offered to the open app before it is
  delivered, so Ctrl+L does not also type an l. Only chords are offered, and
  none while the Terminal or an alert has the keys.
- **Copied text** is `pos_clipboard` (ui/pocketui): one piece of plain text in
  the shell's memory, never written anywhere.

## 4. What it shows, and what it does not

| Feature | Status | Notes |
| --- | --- | --- |
| HTML | **partial** | a one-pass reader (web_html.h): block elements, h1-h6, ul/ol/li, dl, pre, blockquote, hr, br, a, img, title, base, meta charset, meta refresh (shown as a link, not followed), noscript (shown). No DOM, no layout |
| Text | **supported** | UTF-8; ISO-8859-1, windows-1252 and US-ASCII converted; other charsets read as UTF-8 with a note. Characters outside the Plex bitmaps (CJK, emoji) draw as placeholder boxes |
| Bold, code | **supported** | bold in the semibold face (2.0); code in the monospace face. *Italic* is kept as a flag and drawn plain: the faces have no italic |
| Headings | **supported** | three sizes of semibold (h1, h2, h3-h6) |
| Tables | **supported (2.0)** | a table of short cells is drawn as a grid: columns as wide as their content asks, a header row, a frame that scrolls sideways by itself when the table is wider than the page. A table that only places things (a table inside a table, lists, headings or pictures in its cells, long prose) is read cell by cell; one with `rowspan`, a single row or more than 8 columns is read across, cells joined by " \| ". `colspan` leaves empty cells |
| Forms | **partial (2.0)** | a form is sent when sending it is the same as following a link: GET, to an http(s) address that is not a step down from https, at most one line of text, with its hidden fields and checked boxes. Never a password, a file, a long text, two text fields or anything that posts: those are said once and left alone |
| Anchors | **supported (2.0)** | a `#name` link on its own page scrolls to it without a load; on another page it is where that page opens |
| Pictures | **partial** | JPEG, PNG and **WebP (2.0)**, scaled to the page width, at most 16 per page; an animated WebP, GIF, SVG and AVIF show their words. Trackers (1-2 px) and icons (under 40 x 40) are dropped or shown as their words. `srcset` is used when there is no `src` |
| Pictures off | **supported (2.0)** | a setting: pages load without their pictures (their words show), and one page's can be asked for |
| CSS | **unsupported** | only `hidden`, `aria-hidden="true"` and an inline `display:none`/`visibility:hidden` hide an element |
| JavaScript | **unsupported** | scripts are skipped; noscript content is shown |
| HTTPS | **supported** | libcurl + OpenSSL, peer and host name always verified against the system store; no way to skip |
| HTTP | **supported** | when written as `http://`, or offered when an address Browser made https cannot be reached on https (never silently, never after a certificate failure) |
| Redirects | **supported** | up to 8; never https → http; never to anything but http(s) |
| Cookies | **partial** | kept in the helper's memory while the app is open; private tabs have their own; never written to disk |
| Downloads, saving a page | **unsupported** | anything that is not a page, text or a picture Browser shows is refused with its type and size. Evaluated for 2.0 and left out (§12) |
| Frames | **partial** | an iframe becomes a link to its page |
| Search | **supported (2.0)** | DuckDuckGo, only (§5) |
| Tabs, private tabs | **supported (2.0)** | §6 |
| Bookmarks | **supported** | the star; 24; renamed, reordered and removed in the panel (2.0); tiles on the start page |
| History | **supported (2.0)** | the last 300 pages with their times, searchable, removable one by one or all |
| Find in page | **supported (2.0)** | every place the words are, counted, stepped through; the block with the current one is marked |
| Text size | **supported (2.0)** | four sizes of the page's own, apart from the system's (DS §46.4) |
| Copy | **supported (2.0)** | a block's text, a link's address, the page's address; pasted into the address field |
| Full screen | **supported (2.0)** | the page alone on the display, one key to come back |
| Back / forward / reload / stop | **supported** | per tab |
| HTTP authentication, proxies, favicons | **unsupported** | libcurl honours the shell's `http_proxy`/`https_proxy`, which the image does not set |

## 5. Addresses, search and navigation

- **One field.** What is typed is an address or a search, by a fixed rule
  (`web_input_is_search`): words (a space) are a search; one word is an
  address when it looks like a host - a dot, `localhost`, an IPv6 literal - or
  says where on it (a port, a path), and a search otherwise. Something written
  as an address - `http://x`, `file:///etc/passwd` - is never searched for: it
  is opened, or refused as the address it is. `example.com` becomes
  `https://example.com/`; `http://` is used only when written.
- **DuckDuckGo is the one search provider.** A search opens
  `https://html.duckduckgo.com/html/?q=<words>`, DuckDuckGo's HTML interface,
  which needs no JavaScript. There is no other provider, no setting to choose
  one (a line in the settings file naming one is ignored, and tested), no
  suggestion fetched while typing and nothing sent in the background: a
  request goes to DuckDuckGo when a person asks for a search and at no other
  time. The HTML interface was chosen over Lite because its results are
  headings with excerpts, which the reader draws as that; Lite's are a layout
  table.
- **A result opens the site itself.** DuckDuckGo wraps each result in its own
  redirector (`//duckduckgo.com/l/?uddg=<address>`); on a DuckDuckGo page the
  reader takes the address out, so a tap goes to the site and to nothing else.
  Only an http(s) address is taken; the same link on any other site is left as
  it is. Sponsored results, which go through an advertiser's tracker, are left
  out. The address line and the excerpt under a title are read as text: the
  title is the link.
- **When DuckDuckGo asks for a check.** It sometimes answers a search with a
  puzzle that checks a person is asking (seen on the build host on 2026-12-08
  with a command-line client; the helper's own two searches that day were
  answered with results). Browser cannot show or answer the puzzle and does not
  try to get round it: the answer is recognised (its challenge form, or HTTP
  202, on a DuckDuckGo host) and shown as an error page that says so.
- **Suggestions are local.** While typing, the field lists what Enter will do
  (go to the address, or search for the words) and then bookmarks and history
  that match. Nothing is asked of any server. A private tab's pages are never
  in them.
- **https first, http only by choice**: when an address Browser made https
  cannot be reached on https, the error page offers **OPEN WITH HTTP:// (NOT
  SECURE)**. It never switches on its own, never offers it after a
  certificate failure, and never follows an https page's redirect to http.
- **The back/forward list** (32 entries, one per tab) changes only when a
  page or an error for it arrives, so a load that is stopped or replaced
  leaves it as it was.
- **STOP** ends a load at once on screen; anything that arrives for it later
  is dropped by its sequence number.
- Links to `mailto:`, `tel:`, `javascript:` and the like are drawn muted and
  say they cannot be opened when tapped.

Error pages name the failure in words with the technical detail below: no
network, server not found, could not connect, no answer in time, not a
trusted connection, clock not set, too many redirects, insecure redirect,
cannot show this, unreadable answer, DuckDuckGo asked for a check, and the
helper itself failing.

## 6. Tabs, private tabs, and what memory they take

- **Up to 8 tabs**, each with its own back/forward list, page, pictures and
  reading position.
- **Only the tab on screen loads.** There is one helper and it fetches one
  page at a time, so a tab left while loading, a link opened "in a new tab",
  and every tab restored from the last run are **asleep**: they hold the
  address and load it when they are next shown. Their card says so. This is
  what keeps eight tabs from being eight downloads, and it is why a tab opened
  in the background has not started when it is first looked at.
- **A tab not on screen keeps its page** (the document, at most about 340 KB),
  so coming back to it is instant and needs no network. It keeps its pictures
  while all such tabs' pictures together fit 6 MB; past that the tabs longest
  unseen give theirs up and say so where the pictures were. The worst case in
  the shell is therefore 8 x 340 KB of documents, 3 MB of pictures on screen
  and 6 MB behind it: under 12 MB. Measured in the simulator: eight tabs, six
  of them a 301-block page, cost the shell about 0.9 MB over one tab.
- **The tabs come back.** Their lists and positions are kept in a file (§10)
  and are there, asleep, the next time Browser opens; nothing is fetched for
  them until one is chosen. The tab that was on screen shows the start page
  with a **CONTINUE** card.
- **Rotation keeps everything.** Turning the display restarts the shell in
  place: it closes the open app and comes back on the launcher, as for every
  app. Browser writes its tabs - private ones too - to a file of its own in
  the runtime directory (memory) as it closes for that restart, and when it
  is opened again it has them all, loads the tab that was on screen and takes
  it back to the block it was read to. The reading position is a block, not a
  pixel, so it holds across the two widths. The file is for that one
  restart: it is removed as it is read, and it is not read at all once it is
  more than fifteen minutes old (`BROWSER_RESTART_KEEP_S`) - the ordinary
  tabs then come back from the state directory, asleep, and the private ones
  do not come back.
- **A private tab leaves nothing behind.** Its pages are in no history, no
  recent list and no suggestion; it is never written to the tab file; the
  helper fetches its pages with a second fetcher - its own cookies, its own
  connections and TLS sessions, sharing nothing with the other tabs' - and its
  host is not logged; when the last private tab closes the app sends `forget`
  and that fetcher is destroyed. The start page of a private tab says what
  this does and does not do: sites and the network still see what is opened.

## 7. Limits and dependencies

| Limit | Value | Where |
| --- | --- | --- |
| Page body | 2 MB (kept up to the cap, marked cut) | WEB_PAGE_BYTES_MAX |
| Text in a page | 256 KB | WEB_DOC_TEXT_MAX |
| Blocks / runs / links | 800 / 4000 / 500 | web_doc.h |
| Forms / anchors / table columns | 6 / 240 / 8 | web_doc.h |
| A form's fixed fields, its text | 767 bytes encoded; 400 bytes typed | web_doc.h, browser_tabs.c |
| Pictures | 16 per page; each at most 560 K pixels, 1600 px a side, 1.5 MB fetched; 1.5 M pixels per page in the helper, 3 MB per page on screen, 6 MB behind it | web_doc.h, web_proto.h, pos_browser.c, browser_view.h |
| Redirects | 8 | WEB_FETCH_REDIRECTS |
| Timeouts | connect 15 s, whole request 45 s, below 1 byte/s for 20 s | web_fetch.h |
| Address / search | 2047 bytes / 400 bytes of words | WEB_URL_MAX, WEB_SEARCH_QUERY_MAX |
| Tabs / back-forward | 8 / 32 entries each | BROWSER_TABS_MAX, WEB_HISTORY_MAX |
| Remembered | 24 bookmarks, 12 recent, 300 visits; files of 64 KB, 512 KB, 4 KB, 256 KB | web_store.h, web_places.h, browser_tabs.c |
| Find | 63 bytes of words, 200 places | browser_view.h |
| Copied text | 4096 bytes | pos_clipboard.h |

**Dependencies.** No package is added to the image. libcurl (OpenSSL),
libjpeg and libpng are as before; **libwebp**, which the image already
carried, is now a build dependency of the Doors package (`pocketos.mk`
builds with `BROWSER_WEBP=1`; `Config.in` selects it), as approved in
Amendment 3. A host build without libwebp leaves `BROWSER_WEBP` at 0.

**WebP is bounded where libwebp is not.** libwebp scales as it decodes, so
only the shown size comes back, but what it holds meanwhile is the source's:
a lossless picture is decoded whole (4 bytes a pixel) and a lossy one's
transparency plane is too. So the source is refused before anything is
allocated for it past 4 megapixels when it is lossless or has transparency
(the PNG's bound) and past 16 when it is plain lossy, and past 16384 px a
side either way; the 1.5 MB fetch cap and the per-page pixel budget apply as
to every picture. An animated WebP is refused as a format.

**Binary size (riscv64, measured on the cross build, §11):** pos-browser
168 KB (it was 110 KB); doors-shell 5.78 MB in all, of which the Browser's
glyphs are 33 KB of masks.

## 8. Security and privacy

- **Web content is untrusted, and stays out of the shell** (§3).
  tests/browser_lint.sh holds the layering, 38 checks.
- **No shell, no files, no IPC from a page**: nothing in core/web, the helper
  or the app runs a shell; `file:` and every other scheme are refused before
  libcurl, and libcurl is held to http and https for requests and redirects.
- **TLS**: verification always on, no switch; an unset clock is said as such.
  The CA file option exists for the bench tool and the simulator's test hooks
  only.
- **What the pill says is what is known**: a padlock when the page came over
  HTTPS with the certificate verified (it could not have come otherwise), a
  warning for plain HTTP, and the words behind a tap on it say exactly that
  and no more. Browser does not show certificate details: the helper does not
  hand them over.
- **A form never sends what an address should not carry**: no password field
  is ever sent, no form posts, and a form on an https page is not sent to http.
- **Search**: one provider, over HTTPS, only on request (§5). The words of a
  search are in the address of the results page, which is a visit like any
  other: it is in the history until removed, and never if the tab was private.
- **No telemetry, nothing in the background**: Browser makes a request when a
  person opens a page, and for that page's pictures; nothing else, ever. Tabs
  asleep fetch nothing.
- **Logs** carry a page's scheme and host, never its path or query, and never
  cookies; a private tab's page is not logged at all.
- **Stored state** is 0600 in a 0700 directory, written atomically without
  following links; every address read back is checked, so a planted
  `javascript:` or `file:` address cannot come back as a bookmark, a visit or
  a tab. No passwords, cookies, form data or page content are stored.
- **Copied text** (`pos_clipboard`) stays in the shell's memory: never
  written to a file, never logged, not readable over any socket, gone when
  the shell restarts. It is only ever put into a field a person sees; nothing
  is opened or sent because it was pasted. A new copy leaves no byte of the
  old one. Text copied **in a private tab** is marked, and is dropped when the
  last private tab closes and when Browser closes - unless something else was
  copied over it first.
- **The restart file** (§6) is the one place a private tab's address is ever
  written: in the runtime directory, which is memory, 0600 in a 0700
  directory of its own, only when the shell is about to restart in place,
  removed when read and ignored after fifteen minutes. It is never in the
  state directory and never in a log (`tests/browser_rotation_shell_test.sh`).
- **Third-party pictures** are fetched like a desktop browser does (they can
  track a visit); the pictures setting turns all of them off.

## 9. The screen

Design System §70 has the rules; screenshots from the simulator are in
`docs/apps/browser/` (2.0) and `docs/apps/browser/before/` (Browser 1, the
same pages).

| | Portrait | Landscape |
| --- | --- | --- |
| Start page | ![](browser/start-portrait.png) | ![](browser/start-landscape.png) |
| A page | ![](browser/article-portrait.png) | ![](browser/article-landscape.png) |
| DuckDuckGo results | ![](browser/search-portrait.png) | ![](browser/search-landscape.png) |
| Tabs | ![](browser/tabs-portrait.png) | ![](browser/tabs-landscape.png) |
| Bookmarks | ![](browser/bookmarks-portrait.png) | ![](browser/bookmarks-landscape.png) |
| History | ![](browser/history-portrait.png) | ![](browser/history-landscape.png) |
| Full screen | ![](browser/full-portrait.png) | ![](browser/full-landscape.png) |

Also there: `suggest-*` (the address field), `menu-*`, `find-*`, `table-*`,
`forms-*`, `error-*`, `tls-*`, `blocked-*`, `offline-*`, `private-*`,
`large-*` (the largest text size).

- **Immersive in both orientations** (DS §68): the body is the display and the
  shell's back corner floats over the top-left. One row lies beside it.
- **Portrait**: the address pill in the row; the page; BACK, FORWARD, the
  star, TABS and MENU at the foot, by the thumb. 72 px above the page and 72
  below it, where Browser 1 had about 240 px of header, address row, status
  line and buttons.
- **Landscape**: BACK, FORWARD, the pill, the star, TABS and MENU in the one
  row; the page has everything below it (493 of 568 px).
- **The pill** shows the host (and in landscape the title) or the words of a
  search, with a mark for how the page came; a tap opens it as the field, with
  suggestions below. Its right end stops or reloads, and clears while typing.
- **A 3 px line** under the row is the loading progress.
- **The keyboard**: where there is a physical keyboard a tap on a field only
  focuses it; where there is none it brings the touch keyboard up, and MENU has
  a Keyboard row. With the page focused: typing starts an address, the arrows
  scroll by a line (Up/Down) or a page (Left/Right, Space), Backspace goes
  back, Esc steps out of whatever is open. Chords: Ctrl+L address, Ctrl+T new
  tab, Ctrl+P private tab, Ctrl+W close tab, Ctrl+Tab next tab, Ctrl+1..8 a
  tab, Ctrl+R reload or stop, Ctrl+F find, Ctrl+G next, Ctrl+D bookmark,
  Ctrl+B bookmarks, Ctrl+H history, Ctrl+E full screen, Ctrl+M menu, Ctrl+I
  pictures, Ctrl+C copy the address, Ctrl+V paste into the field, Ctrl+Up /
  Ctrl+Down top and bottom, Alt+Left / Alt+Right back and forward, Alt+Up /
  Alt+Down text size.
- **Back** (the shell's Back action) steps out of what is open, then back
  through the tab's pages; the back corner leaves Browser, as it leaves any
  app.

## 10. What it remembers

In `$POCKETOS_STATE_DIR/browser/` (`/var/lib/pocketos/browser/`):

| File | Holds | Format |
| --- | --- | --- |
| `state` | home, the last page, 12 recent pages, 24 bookmarks | `doors-browser-state 1`, **unchanged**: Browser 1 and the Library read and write it as before |
| `history` | 300 visits, newest first, each once | `doors-browser-history 1`; `<unix time>` TAB `<url>` TAB `<title>` |
| `prefs` | the page text size, pictures on or off | `doors-browser-prefs 1`; `text_size` TAB `0..3`, `images` TAB `0\|1` |
| `tabs` | the tabs: their lists, which was shown, how far each was read | `doors-browser-tabs 1`; a `tab` line, then its `entry` lines |

and, for one restart in place only, `$POCKETOS_RUNTIME_DIR/browser.restart/tabs`
(the tabs with private ones, in memory, removed when read, ignored after
fifteen minutes).

- Read at open, saved at most every 3 s after a change and when the app
  closes. All are 0600 in the 0700 directory, written whole to a temporary
  file, synced and renamed, never through a symbolic link.
- An existing `state` file is used as it is: bookmarks and recent pages from
  Browser 1 are there in 2.0. The three new files start empty.
- A line that is not understood, or holds an address Browser would not open,
  is skipped. A `state` that is not a store at all is set aside as
  `state.bad`, and one that cannot be read is left alone for the run, as
  before; a `history` that cannot be read is left alone too.
- The Library keeps its own `state` (and now `prefs`) under `library/`.

## 11. Tests, validation and measurements

`pos-browser dump [--fake] [--ca-file FILE] URL` prints a page as text with
its links numbered, table rows as `| a | b`, forms as what they would send.

The fake network (`--fake`, web_fake.c) gained an article with a table, a
picture and a contents list (`/article`), tables (`/table`), forms (`/forms`,
`/search`), and `https://html.duckduckgo.com/html/?q=` answering in
DuckDuckGo's own markup - redirector links, a sponsored result, its search
form - with `q=blocked` answering as its check does.

| Suite | What it holds | Checks |
| --- | --- | --- |
| tests/web_url_test.c | addresses; **what is a search and what is not, the search address, the query back out of it** | 88 |
| tests/web_html_test.c | the reader; **tables three ways, forms sent and refused, anchors and fragments, DuckDuckGo's links and sponsored results, srcset**; 3000 rounds of tag soup and 2000 of random bytes, every document checked sound | 81 |
| tests/web_proto_test.c | round trip, pieces, every kind of damaged or lying line; **a form, a table and anchors across whole, and seventeen ways of lying about them refused** | 60 |
| tests/web_history_test.c | back/forward, bounds | 16 |
| tests/web_store_test.c | the store | 36 |
| **tests/web_places_test.c** | history and settings files: order, the bound, damaged, planted and unreadable files, links, permissions; the bookmark calls | 41 |
| tests/web_fetch_test.c | redirect rules, cut pages, STOP, Content-Type | 21 |
| tests/web_image_test.c | fitting; decoders when built with them; **WebP: scaling, the pixel budget, transparency, truncated and header-only files, a header claiming 16384 x 16384, the lossless and transparency bounds, animation refused, 6000 mutated files** | 12 with no decoder, 29 with WebP |
| **tests/pos_clipboard_test.c** | copied text: its bound, what it drops, no byte of an old copy left, private text dropped and only that | 14 |
| tests/browser_view_test.c | one tab's logic, as Browser 1 | 64 |
| **tests/browser_tabs_test.c** | search end to end, anchors, forms, find, tabs and what moves between them, tabs asleep, private tabs and every file they must not be in, the tab file and what a planted one cannot do, suggestions, settings, history, an older helper, DuckDuckGo's check | 95 |
| tests/browser_session_test.c | the real helper: page and picture, STOP, replace, failures, crash, stuck helper, 50 open/close cycles | 33 |
| tests/browser_shell_test.sh | the simulator: start page, a page in both orientations with its picture on screen, an error page, a theme change, 30 open/close cycles, the shell killed | 23 |
| **tests/browser_rotation_shell_test.sh** | the simulator turned both ways with three tabs, one private, a page read part-way: tabs and reading block back, the restart file's place, mode, single use and expiry, the private address in no file and no log | 30 |
| **tests/library_compat_test.sh** | the Library on the 2.0 screen, both orientations, against a stand-in helper that still speaks protocol 1: a reading journey, its own store, no history or tab file, no 2.0 command sent | 19 |
| tests/browser_lint.sh | layering, schemes, TLS, redirects, cookies, logs, permissions, lifetimes, packaging; **the clipboard, private tabs and the restart file** | 45 |
| tests/browser_http_test.sh | libcurl against local HTTP and HTTPS servers: redirects, certificates, gzip, cut answers, cookies, pictures, STOP, logs; **WebP over HTTP, a table and a form, and a private session against a real server - cookies apart, gone on `forget`, pages not logged** | 50 |

**VERIFIED on the host (x86-64, WSL, 2026-12-08):**

- every suite above, with warning-free builds. The libcurl suite ran against
  a helper linked with the host's libcurl, libpng and libwebp (headers
  borrowed from the SDK, this host having none): 50 of 50. JPEG could not be
  linked that way (the host's libjpeg is not the SDK's), so JPEG decoding was
  not re-run on the host;
- the WebP decoder suite also under ASan and UBSan: 0 reports;
- the unit, protocol, view, tabs and session suites and the helper under
  ASan and UBSan: 0 reports, including `dump` of the fake network's pages, its
  3 MB page and its random bytes;
- the simulator in both orientations: every screen in §9 was captured from it;
  the layout audit (`shell.audit`) reported nothing on a page with the find
  bar open;
- the shared pieces 2.0 touches: `pos_input_test` 88 checks (8 of them the
  shortcut hook: a chord offered, a taken one typing nothing, plain keys never
  offered), `pos_keyboard_test` 73, `text_size_ui_test` 209,
  `pocketui_layout_test` 95, `adaptive_nav_shell_test` 337 - all passing;
  `chrome_shell_test`, `display_geometry_shell_test`, `app_icons_test` and
  `terminal_lint` fail the same checks on this branch as on master on this
  host (11, 2, 2 and 1), none of them Browser's;
- a pass driven by taps in the simulator: MENU, New tab, TABS, a card chosen,
  a card closed, the pill opened with the touch keyboard up;
- **DuckDuckGo, live, through the real fetcher** (a helper linked against the
  host's libcurl, the Browser's own User-Agent): one search of
  `html.duckduckgo.com` returned ten results as headings with excerpts and
  one of `lite.duckduckgo.com` returned its table; a command-line `curl` with
  the same User-Agent got the challenge page the same day. No more than these
  were made: the provider is not a test fixture.

**VERIFIED by cross-build (riscv64, the pinned Xuantie gcc 14 and the 0.6.0
SDK sysroot, 2026-12-08):** doors-shell (DRM, sysroot LVGL) and pos-browser
as `pocketos.mk` builds it (`BROWSER_CURL=1 BROWSER_IMAGES=1`), with no
first-party warning in the Browser's files. One loop needed
`#pragma GCC novector`, as web_image.c's did.

**Measurements (host, x86-64, simulator, fake network):**

| What | Browser 1 (master) | Browser 2.0 |
| --- | --- | --- |
| Start page, from open to drawn | 3 ms | 5 ms |
| A 301-block page made | 31 ms over 2 ticks | 27 ms over 2 ticks |
| Shell RSS: launcher → start page → that page | 14.1 → 14.4 → 14.4 MB | 14.0 → 14.6 → 14.9 MB |
| Shell RSS with 8 tabs (six of them that page) | - | 15.8 MB |

**Unit A (2026-09-27, Browser 1, build `301fadf`): PASS**, and still the only
hardware evidence: docs/hardware/BROWSER_GATE.md. On the C908 then: start
page 19-23 ms, Wikipedia's 623-block Main Page made in 204-357 ms over 6-9
ticks, doors-shell 15-16 MB RSS, pos-browser 7-8 MB.

**The Library** (2026-12-08): the shell builds with
`-DPOCKETOS_WITH_LIBRARY=ON` with no warning; `tests/library_lint.sh` 15 of
15, `tests/library_view_test.c` 26 of 26, `tests/library_compat_test.sh` 19
of 19.

**Not verified:** anything of 2.0 on a unit; a real site other than
DuckDuckGo through 2.0's reader; JPEG on the host for 2.0 (unchanged code;
it is in the image build); the Library with its real helper and a real
archive (`tests/library_shell_test.sh`: this host has neither libzim nor a
.zim file - pos-library itself was not rebuilt against the changed headers).

## 12. Known limitations

- No JavaScript and no CSS layout (§2): sites built by their scripts, bot
  challenges and most web mail do not work. Documentation, text sites,
  Wikipedia's mobile pages, search results and simple local admin pages do.
- Italic is drawn plain. At the smallest text size bold is too (no 16 px
  semibold face).
- GIF, SVG and animated WebP pictures show their words.
- Characters outside the Plex bitmaps are placeholder boxes; right-to-left
  text is not reordered.
- Forms: GET with one text field. No login, no POST - so DuckDuckGo's own
  "next page" (a POST form) is not offered: a search shows its first page.
- A table's column widths are estimated from its text, not measured; `rowspan`
  falls back to reading across.
- One page loads at a time, so background tabs sleep until shown (§6).
- Find marks the block the words are in, not the words.
- A tab card shows the page's first words, not a picture of it
  (`LV_USE_SNAPSHOT` is off in the image).
- Copy takes a whole block; there is no selection within it.
- **Evaluated for 2.0 and left out**, because each needs a decision or a
  design of its own rather than a corner of this one: downloads (where to, how
  much, what may be opened afterwards - Files' business as much as
  Browser's); saving a page for offline reading (the document could be kept as
  protocol lines, bounded like the tab file; left until wanted); GIF (a
  first-party decoder to fuzz, or giflib, which the image does not have).

## 13. Hardware acceptance still owed

The owner's first Unit A run (build d48b8758, 2026-12-08) did not accept it:
NRK and VG looked poor and DuckDuckGo search did not work. The causes, the
fixes (test build 7e60dfa0) and a measured layout-engine study are in
[browser/COMPATIBILITY_AND_ENGINE_2026-12-08.md](browser/COMPATIBILITY_AND_ENGINE_2026-12-08.md).
Before it is accepted, on a unit with the
keyboard base and without:

1. Both orientations: the row beside the back corner clear of the panel's
   rounded corners; the foot row clear of the bottom ones; every key under a
   finger (the pill is 56 px high in a 72 px row).
2. A real search at DuckDuckGo over Wi-Fi: results, a tap through to a site,
   BACK to the results. What the challenge looks like from the unit's address,
   if it comes.
3. Real pages: Wikipedia's mobile site (tables, anchors from the contents
   list), a documentation site, a local admin page over http://.
4. Time to make a page with tables on the C908, and scrolling a long one:
   frame rate with the page at 20 px type (more pixels of text than Browser 1
   drew at 16).
5. Eight tabs: shell RSS, and coming back to each.
6. Rotation with tabs open, one private, part-way down a page: back on the
   launcher, and Browser opened again has them all, the page at the same
   place - by attaching and detaching the keyboard base, both ways. Left on
   the launcher for more than fifteen minutes first: the ordinary tabs asleep,
   the private one gone.
7. Private tab: a site that sets a cookie is not logged in from an ordinary
   tab, and the reverse; after the last private tab closes, a new one is not
   logged in either.
8. The physical keyboard: typing to start an address, the arrows, every chord
   in §9; that Ctrl+L types no l.
9. The touch keyboard in portrait with the suggestions above it.
10. Certificate failures still refused (the Browser 1 gate's four cases), and
    the clock-not-set page before NTP.
11. Pictures off, then one page's pictures. A page with WebP pictures (most
    of Wikipedia's are): shown, and the helper's RSS while it decodes them.
12a. Copy a link in a private tab, close the tab: Paste is no longer offered.
12. 20 open/close cycles with tabs: no helper, no directory left, shell RSS
    flat.
