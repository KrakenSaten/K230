# ADR-009: A browser without a browser engine

Status: Accepted (product owner, 2026-09-27): all decisions below, including
decision 6 as proposed (Browser in CONNECTIONS after Zabbix, with the
first-party globe icon). The acceptance came after:

- the unit A gate (docs/hardware/BROWSER_GATE.md, PASS on `301fadf`, the
  physical keyboard checked by the owner);
- the merge to master (`c7b7a8f`, PR #9).

It was proposed 2026-09-26 on branch `feat/browser-app`.
Date: 2026-09-26 (proposed), 2026-09-27 (accepted)
Deciders: product owner (final), AI engineering partner (author)

## Context

The owner asked for a Browser app: simple websites, links, an address
field, back, forward, reload and stop, HTTPS, readable text-oriented pages
and local admin pages - stable, small and responsive first, compatibility
last. "Not intended to compete with a desktop browser."

Constraints already binding:

- ADR-001: the pinned LILYGO BSP and SDK, Buildroot 2025.02.1, glibc, no
  toolchain or package upgrade without a proposal.
- ADR-002: first-party apps are in-process LVGL screens behind the App API;
  out-of-process apps with DRM master handoff are "a defined path, not a
  v0.1 deliverable", and the handoff is unproven on the Canaan DRM driver.
- ADR-007 (Zabbix) established, for the first app that reads the network,
  that untrusted network input is parsed in an app-scoped helper process and
  never in the shell (option D).
- The shell is one LVGL loop and nothing on it may block (the owner's
  standing rule since Wave and Files).

What the image has (docs/apps/ZABBIX.md §1, re-checked for this ADR in
docs/apps/BROWSER.md §1):

- No web engine of any kind (no WebKit/WPE, Qt WebEngine, Chromium, NetSurf,
  Dillo, Links, Lynx), and no windowing system: LVGL 9.5 on DRM is the only
  graphics stack. CONFIRMED in the build's `.config`.
- libcurl 8.12.1 with OpenSSL 3.4.1 and the Mozilla CA bundle; libjpeg 9;
  libpng 1.6 with headers in the sysroot (for OpenCV); zlib. CONFIRMED.
- 1 GiB RAM (about 930 MB available), a 600 MB rootfs with about 120 MB
  free. CONFIRMED.
- Fonts: IBM Plex bitmaps, Latin-1 and some punctuation; no CJK, no emoji.
  CONFIRMED (`tools/design/gen_fonts.sh` ranges).

## Options

### A. A real engine: WPE WebKit (cog), Chromium/Electron, Qt WebEngine

- Pro: the web as it is, JavaScript included.
- Con: a second graphics stack beside LVGL (EGL/Wayland or a DRM
  backend), tens to hundreds of MB against 120 MB free, a GPU-less C908
  running JavaScript and layout, and DRM master handoff that is unproven.
  Qt WebEngine is Chromium and needs Qt. None is in Buildroot's image today;
  each is a platform change, not an app.
- Rejected: the owner excluded these, and the numbers agree.

### B. A small engine with its own frontend: NetSurf (framebuffer), Links2 -g, Dillo

- Pro: real HTML and CSS layout (NetSurf especially), small by browser
  standards (NetSurf about 3-5 MB with its libraries).
- Con: each draws itself: NetSurf's framebuffer frontend and Links' graphics
  mode need the display (a DRM/fbdev handoff the shell cannot yet do - ADR-002
  point 6), bring their own toolkit, fonts and keyboard handling, and would
  not look or behave like Doors. Dillo needs FLTK and X11. None is in the
  image; each adds packages (NetSurf: libcss, libdom, hubbub, libnsfb,
  libnsgif, libnsbmp, libutf8proc ...) and its own TLS/HTTP stack
  integration to review. Text-mode Links/Lynx need a terminal Doors does not
  have.
- Rejected for v1: it is the out-of-process app path ADR-002 has not built,
  plus new packages, for rendering that the priorities rank below stability
  and memory. It stays the obvious step if CSS layout is ever wanted (see
  Consequences).

### C. A first-party reader: fetch and parse in a helper, draw natively (chosen)

- A helper process, `pos-browser`, owns everything that touches the
  network or untrusted bytes: libcurl (HTTP, HTTPS, redirects under
  Browser's own rules, cookies in memory), a bounded one-pass HTML reader
  that turns a page into a flat document of blocks and text runs, and
  libjpeg/libpng decoding pictures to RGB565 at display size.
- The shell links only the bounded document, the line protocol, the address
  rules, the back/forward list and the remembered state. It draws the
  document with LVGL (labels, span groups for links, images) in the Design
  System, a few milliseconds at a time.
- Pro: no new package and no new graphics stack (libcurl, OpenSSL, libjpeg,
  libpng are already in the image; libpng becomes a build dependency only).
  About 110 KB of helper and 70 KB of shell code on riscv64. Everything
  untrusted is out of the shell; a crash, a hang or a hostile page costs the
  helper, which the app restarts. It looks and behaves like Doors: the
  keyboard rules, both orientations, the theme, the hint. Every limit is
  explicit and tested.
- Con: it is a reader, not a layout engine. No CSS (so no columns, no
  positioning), no JavaScript, no forms, no GIF/WebP/SVG. Pages that need
  JavaScript (single-page apps, bot challenges) show their fallback text or
  nothing useful. That is stated on the start page and in docs/apps/BROWSER.md.

### D. As C, but in the shell (a worker thread)

- Rejected for ADR-007's reasons, which are stronger here: an HTML parser
  and two image decoders on arbitrary internet input inside the panel's
  process.

## Decision

Option C, with these fixed points:

1. **pos-browser is the only program that fetches a page.** It is started
   by the Browser app with the first page (not at open), lives exactly as long
   as the screen, leaves with the shell (`PR_SET_PDEATHSIG`, close-on-exec),
   and is killed by the app's watchdog when it stops answering (no hello in
   3 s; silence past 60 s while loading; a STOP not answered in 4 s). The
   app restarts it for the next page, at most four failures a minute.
2. **Only http and https are fetched**, for the request and every redirect,
   enforced before libcurl (web_url) and in libcurl (`CURLOPT_PROTOCOLS_STR`).
   `file:`, `data:`, `javascript:` and the rest are refused as addresses and
   shown, never followed, as links. An address typed without a scheme becomes
   https; http is used only when written, and after an https connection
   failure (not a certificate failure) only as an offer the person has to take. An https page never
   redirects to http.
3. **TLS verification is always on** (peer and host name, the system CA
   store). There is no switch to turn it off; a failure is an error page that
   says so, and an unset clock is named as the cause when it is one.
4. **Everything is bounded**: 2 MB of page, 256 KB of text, 800 blocks, 500
   links, 16 pictures of at most 560 K pixels each and 1.5 M pixels per page,
   32 back/forward entries, 12 recent pages, 24 bookmarks. Past a limit a page
   is cut and says so.
5. **Persistent state is small and private**: home, last page, recent pages
   and bookmarks in `/var/lib/pocketos/browser/state` (versioned text, 0600
   in a 0700 directory, atomic). No cookies, passwords, form data or page
   content are ever written.
6. **Browser is in the shell by default and on the launcher** in CONNECTIONS
   after Zabbix, with a first-party globe icon (network colour). The owner
   confirmed the place and the icon on 2026-09-27.

## Consequences

Needed now (done on the branch):

- core/web (url, doc, html, proto, history, store, fetch, fake, image),
  tools/browser (pos-browser), apps/browser (session, view, screen).
- Tests: unit, hostile-input and fuzz rounds for the reader and the
  decoders, the protocol, the view, the helper lifecycle against the real
  helper, libcurl against local HTTP/HTTPS servers, the shell in both
  orientations, a lint for the boundaries; all under ASan/UBSan
  (`make browser-san-test`).
- The package passes `BROWSER_CURL=1 BROWSER_IMAGES=1` and depends on
  libpng (already in the image).

Useful soon:

- Hardware gate on unit A (docs/apps/BROWSER.md §11).
- GET forms with one text field (search boxes of sites the owner uses),
  which is cheap on top of this design.
- A text-size setting; "find in page".

Future:

- If CSS layout or JavaScript is ever wanted: NetSurf's core (libcss/libdom)
  behind the same helper, drawing into a buffer the shell shows, or option B
  once ADR-002's out-of-process path exists. Either is a new ADR.

Risks:

- LV_USE_SPAN in the vendor's `lv_conf.h` is ASSUMED on (LVGL's default); the
  device build fails at link time if it is off. Check before the first image.
- Page building cost on the C908 is measured on a PC only (125 ms for 800
  blocks on x86-64 including chunked layout); the gate must measure it.
- Many sites need JavaScript; Browser is useful for text pages, documentation
  and local admin pages, and says what it cannot do.

## Evidence

- VERIFIED (host, 2026-09-26): all first-party code builds and the Browser
  suites pass with `-Werror`, and under ASan/UBSan; libcurl against local
  HTTP/HTTPS servers including refused certificates, redirects and cut
  answers.
- VERIFIED (cross, 2026-09-26): `make all` for riscv64 (Ubuntu's
  riscv64-linux-gnu-gcc 13 against Ubuntu noble riscv64 libraries, not the
  Xuantie toolchain and SDK sysroot), and the DRM shell with LVGL at the
  pinned commit; the riscv64 helper passes its lifecycle and HTTP suites under
  qemu-user.
- DOCUMENTED: libraries in the image (ZABBIX.md §1, CAMERA_PLATFORM_RESEARCH.md).
- ASSUMED: vendor `lv_conf.h` has LV_USE_SPAN 1; performance on the C908.
- Not verified: anything on unit A.

## Amendment 1 (ACCEPTED 2026-10-10): RIFT's basemap through pos-browser

Status: Accepted (product owner, 2026-10-10) for the implemented,
user-enabled OpenStreetMap basemap, after the unit B check below. Proposed the
same day on branch `feat/rift-basemap` (PR #82), with the direction approved
beforehand: RIFT MAP's "fetches nothing" rule replaced by isolated,
user-enabled basemap fetching, OpenStreetMap's standard tiles under its usage
policy, off by default.

Context: RIFT's MAP placed the nodes on a bare graticule and fetched nothing
(docs/apps/RIFT.md, "MAP"; `tests/rift_lint.sh` held it). The owner asked for
a real geographic basemap behind the nodes, with online tiles, a bounded
cache, offline use of tiles already seen and visible attribution - and
nothing untrusted in the shell.

Decision: the tiles come through **this ADR's helper, in a mode of its own**:

- `pos-browser tiles --cache DIR --out DIR --url TEMPLATE`
  (tools/browser/pos_browser_tiles.c, core/web/web_tiles.h): the same binary,
  the same fetcher (libcurl, https only, TLS always verified, the same
  timeouts and byte caps) and the same PNG/JPEG decoder; the shell gets only
  256 x 256 RGB565 pixels in files of names it checks, and links none of the
  fetching, caching or decoding (`tests/browser_lint.sh`).
- **OpenStreetMap's standard tile layer** (`tile.openstreetmap.org`), under
  the OSMF tile usage policy as read on 2026-10-10: a User-Agent of the app's
  own (`DOORS-RIFT/<version> (...; +repository URL)`), never a browser's;
  the server's Cache-Control / Expires honoured, expired tiles revalidated
  with If-None-Match / If-Modified-Since, seven days kept when an answer says
  nothing; **no bulk download, prefetch or offline pack**: only the tiles
  that intersect the map area on screen, nearest the centre first, one at a
  time, and none at all while the basemap is off or MAP is not shown;
  "(c) OpenStreetMap contributors" on the map whenever the basemap is on.
- **Bounded**: a 32 MB / 2048-tile disk cache under
  `/var/lib/pocketos/rift/tiles` (0700, least recently shown pruned first,
  nothing written with less than 64 MB free), at most 32 decoded tiles (4 MB)
  in the shell, 256 KB a tile fetched; after a network failure nothing is
  asked for 30 s, after a refusal by the server (403, 429, 5xx) or a TLS
  failure for 60 s.
- **Lifetime**: the helper runs only while MAP is shown with BASEMAP on; off,
  another section, leaving RIFT and CLOSE RIFT stop it (quit, SIGTERM,
  SIGKILL, bounded) and remove its directory; it leaves with the shell
  (`PR_SET_PDEATHSIG`) and on an exec. A view left before its tiles came
  cancels them; an answer is taken only under the generation in force.
- **Offline**: tiles seen before are shown from the cache with no network
  (marked stale once expired), the graticule where there is no tile, and the
  map says which: off, loading, offline, clock not set, a server error,
  unavailable.

Why this and not another helper: everything the tiles need - a hardened
fetcher, a bounded decoder, the pixel hand-over and its checks - is already
here and already reviewed; a second binary would duplicate it. Why not in the
shell: this ADR's reasons, unchanged.

Not decided here: another tile provider (Kartverket was examined; its terms
for caching are not stated and need its confirmation), offline packs, vector
maps. Each would be a new amendment.

Evidence:

- VERIFIED (host, 2026-10-10): the helper's cache and freshness rules
  (tests/web_tiles_test.c), the shell-side client against the real helper on
  the fake network (tests/rift_tiles_test.c), the Browser suites unchanged,
  all with `-Werror` and under ASan/UBSan; MAP in both orientations in the
  simulator with fake tiles (tests/rift_app_test.c).
- VERIFIED (cross, 2026-10-10): pos-browser and the DRM shell with the pinned
  Xuantie toolchain and SDK sysroot (see the PR).
- VERIFIED (unit B, 2026-10-10, shell e9469ab + pos-browser 3f7e3f2 over the
  v0.3.6 card with the af80d7b DeskBuddy shell's tree): BASEMAP off starts no
  helper and fetches nothing; on, real OpenStreetMap tiles load under the 102
  located nodes, the attribution shows, and the owner confirmed node
  positions, pan, zoom and FIT; leaving MAP stops the helper and coming back
  serves seen tiles from the cache (logged "12 shown, 0 asked of the
  server"); with the tile server blackholed the map says OFFLINE · SAVED
  TILES ONLY and shows seen tiles and the graticule; CLOSE RIFT leaves no
  helper, directory or picture file; a Browser page with pictures loads.
  One defect was found and fixed (e9469ab): the shell's watchdog counted an
  idle helper as silent and killed it at the first pan after more than
  45 s idle; the fix was rechecked on unit B (a pan after about 3 min idle,
  tiles at once, no kill) and has a regression check in
  tests/rift_tiles_test.c (a request after an idle spell is answered by the
  same helper; fails without the fix).
- Not tested on hardware: Wi-Fi fully off (the "offline" check blackholed
  only the tile server's addresses, so the helper saw timeouts, not "no
  route"); an unset clock ("CLOCK NOT SET", no request made). Both are
  covered on the host only (tests/web_tiles_test.c, tests/rift_tiles_test.c).

## Amendment 2 (ACCEPTED 2026-12-06): ATLAS offline map packs as RIFT's preferred basemap

Status: Proposed 2026-12-01 on branch `feature/atlas-map-provider` (merged
in PRs #200 and #201). Accepted 2026-12-06 for Doors 0.6.0, on the product
owner's instruction to accept it if the implementation meets the decision.
The release review found that it does: the pack reader is in the helper,
pack mode has no network, packs are checked whole, the bounds and provider
order are as written, and the attribution and scrim are as written. The
limitations still open are listed under Evidence.

Context: Amendment 1 left "offline packs" undecided, and OpenStreetMap's tile
policy forbids building one from its servers. ATLAS (KrakenSaten/ATLAS) has
since gained an exporter that renders its own styles - among them **Night**,
a dark, low-glare cartography - from ODbL data into 256 px Web Mercator XYZ
tiles and packs them in one indexed file, `tiles.atp` (ATLAS docs/K230.md).
Such tiles are a Produced Work: they may be carried on a card and shown
offline with attribution. The owner asked for ATLAS Night to replace the
standard OpenStreetMap basemap in RIFT's MAP, offline, with the graticule
kept as the fallback and the isolation of Amendment 1 preserved.

Decision:

- **A pack is read by this ADR's helper, in pack mode**:
  `pos-browser tiles --out DIR --pack FILE [--pack FILE ...]`
  (tools/browser/pos_browser_tiles.c, core/web/web_atp.h). A pack is a file
  from a card or a drive - as untrusted as a tile server's answer - so it is
  opened, checked and decoded where pictures already are, and the shell
  still receives only 256 x 256 RGB565 pixels by the protocol of Amendment 1
  (core/web/web_tiles.h), unchanged but for two lines that say what each
  pack is. The shell links neither the pack reader nor a decoder
  (`tests/rift_lint.sh`).
- **Pack mode has no network.** It is given no URL, no cache directory and
  no certificate store; it starts no fetcher and calls nothing that could
  open a socket; `--pack` together with `--url`, `--cache`, `--fake` or
  `--ca-file` is refused. Nothing is written but the decoded pictures.
- **A pack is checked whole before any tile is read**: magic, version 1,
  256 px tiles, a known payload format (PNG, JPEG, raw RGB565), at most
  2^20 tiles, the index inside the file and before the data, its CRC-32,
  strictly ascending (z, x, y) order, every entry inside its zoom's grid and
  inside the file, no payload over 1 MiB. A pack that fails is not used at
  all and MAP says so; it is never opened through a link. A tile is then
  found by binary search of the index on disk (20 bytes a probe, no index in
  memory) and checked again as it is read, since the file may change under
  the reader.
- **Bounded as before**: at most 32 decoded tiles (4 MB) in the shell; in
  the helper one payload, one decoded tile and at most four decoded
  ancestors (512 KB) at a time. Up to four packs a session.
- **Past a pack's closest zoom** a tile is cut from its ancestor and
  enlarged, for three levels (a z10-14 pack is drawn to z17, RIFT's
  closest); further out than its widest zoom, and past its edge, the
  graticule shows and MAP says which ("NO MAP AT THIS ZOOM", "PAST THE MAP
  PACK'S EDGE") - neither is an error and neither is "offline".
- **Providers, in the order MAP prefers them** (apps/rift/rift_mapsrc.h):
  an **ATLAS pack** when one is on the device; **OpenStreetMap online**
  (Amendment 1, unchanged) only by the reader's own choice; the
  **graticule** always, under either and alone when there is no map. With no
  choice made, a pack found is shown by itself - it fetches nothing, so the
  reason BASEMAP was off by default does not apply to it - and otherwise the
  older `basemap` setting is honoured as before. A reader who chose ATLAS
  and whose pack has gone gets the graticule, never the network. The choice
  is `map_source` in prefs.v1; choosing OSM also writes `basemap=1` and any
  other choice `basemap=0`.
- **OpenStreetMap online stays, optional.** It is the only map for a place
  no pack covers, it was accepted and hardware-checked in Amendment 1, and
  removing it would take a working feature from readers without a pack. It
  is never the default again.
- **Where packs are looked for** (`<root>/<pack-id>/tiles.atp`, the layout
  of ATLAS's ZIP): RIFT's state directory (`<state>/rift/atlas`),
  `/data/pocketos/maps/atlas`, `/media/usb/atlas`, or `$POCKETOS_ATLAS_DIR`
  alone when set (tests, the simulator). The shell reads directory names
  only and refuses a `tiles.atp` that is a link. `manifest.json` and
  `overlays.json` are not read.
- **Attribution**: "(c) OpenStreetMap contributors · ATLAS" on the map
  whenever a pack is the basemap, tiles drawn yet or not, as for OSM.
- **Scrim**: a pack whose id names ATLAS's dark style ("night") is drawn as
  it is; any other gets the theme's 40 % scrim, as OSM's tiles do.

Why the helper and not the shell: a PNG or JPEG from a card is exactly the
input this ADR keeps out of the shell, and the header and index of a pack
are attacker-controlled offsets into a file. Why not a new helper: pack mode
is 300 lines beside a decoder, a pixel hand-over and a client that are
already reviewed. Why not raw RGB565 only (no decoder at all): a z10-14
region is 100 MB raw and 8 MB as JPEG; raw packs are read too.

Not decided here: reading `overlays.json` (ATLAS waypoints and tracks) onto
the map; choosing among packs or managing them on the device; getting a
pack onto a unit other than by copying it; vector maps; any other online
provider. MapLibre, WebGL and the ATLAS application are not ported and are
not proposed.

Evidence:

- VERIFIED (host, 2026-12-01): the pack reader against whole packs and 28
  ways of breaking one, a pack cut short under the reader and 3000 scrambled
  headers and indexes (tests/web_atp_test.c, 51 checks); the shell-side
  client against the real helper in pack mode - tiles, enlargement, the
  edge, unreadable and vanished packs, several packs, a helper without pack
  mode refused, no tile server on its command line
  (tests/rift_tiles_test.c, 121 checks); MAP on a pack in both orientations
  in the simulator (tests/rift_app_test.c, `RIFT_APP_TEST_ONLY=atlas`,
  57 checks); a pack ATLAS exported (Oslo & Nordmarka, Night, z10-14, JPEG,
  760 tiles, 8.4 MiB) decoded and drawn by a helper built with libjpeg 9f
  and libpng 1.6.46 from the SDK's own sources.
- DOCUMENTED: `/data/pocketos/maps` (docs/STORAGE_PLAN_v0.0.3.md, a
  proposal) and `/media/usb` (the Files app's root for a USB drive).
- VERIFIED (Unit A, 2026-12-01, a kit build of PR #201 with packs in
  `<state>/rift/atlas`): the pack was shown by itself without BASEMAP being
  touched. The helper ran in pack mode with no URL, and a zoom step to a
  screen of new tiles took about 200 ms (about 5 ms a JPEG tile on the
  C908). Enlargement to Z17, "NO MAP AT THIS ZOOM", an unreadable pack, a
  pack removed (after a fix that was checked again on the unit), the stored
  GRID/ATLAS choice, and the helper stopping when MAP is left all passed. A
  wide pack and a regional pack were drawn together (Z5-Z9 and Z10-Z13). The
  owner's results file is kept outside the repository.
- ASSUMED: that a unit's card has room for a pack where one of these
  directories is.
- Not verified on a unit, and open at acceptance:
  - the past-the-edge message;
  - Wi-Fi fully off during a pack session (Wi-Fi was on, and the no-network
    guarantee rests on the host tests);
  - the `/data/pocketos/maps/atlas` and `/media/usb/atlas` roots (no drive);
  - OpenStreetMap ONLINE beside a pack;
  - anything judged by finger or eye on the panel, and portrait.

  See docs/apps/RIFT.md, "What needs hardware".

## Amendment 3 (ACCEPTED 2026-12-08): Browser 2.0 - the engine looked at again, and what 2.0 adds

Status: **Accepted** (product owner, 2026-12-08) for parts A and B, with the
Browser 2.0 pull request (PR 224, branch `claude/doors-browser-2-0-5522af`):
the owner approved the implementation to go on to hardware acceptance and
approved DuckDuckGo as the exclusive integrated search provider, isolated
private browsing sessions, the shared clipboard and keyboard-shortcut
infrastructure, and WebP using the libwebp the SDK image already carries.
Part C stays a finding: the litehtml spike is **deferred until after Browser
2.0's hardware acceptance**, and nothing of it is built. Hardware acceptance
itself is pending (docs/apps/BROWSER.md §13); this acceptance is of the
decisions, not of a unit run. It was proposed the same day on the same
branch.

Context: the owner asked for Browser to be modernised into "a genuinely
useful, premium handheld web browser rather than a basic HTML document
viewer", for the existing renderer to be evaluated against lightweight
alternatives "including NetSurf core, CSS support and JavaScript
feasibility" without keeping the present architecture merely because it
exists and without bringing in a heavyweight engine on no evidence, and for
DuckDuckGo to be the one integrated search provider. Major architectural
changes and dependencies were to be proposed, not made.

### A. Within the accepted architecture (built)

None of this changes a decision above: the helper is still the only program
that fetches a page, http and https are still the only schemes, TLS
verification is still always on, everything is still bounded, and the shell
still links nothing that reads a byte a server sent.

- **The reader reads more** (core/web/web_html.c): tables as grids, GET forms
  that are a link in disguise, anchors, bold, `srcset`. The document gains
  rows, forms and anchors (web_doc.h) and the protocol carries them
  (protocol 2, web_proto.h), each checked by the shell's reader as strictly
  as what was there. Limits: 6 forms, 240 anchors, 8 columns, a form's fixed
  fields 767 bytes.
- **Tabs** (apps/browser/browser_tabs.c): eight, one helper, one load at a
  time; tabs not on screen keep their document and sleep (docs/apps/
  BROWSER.md §6). Decision 4's bounds become: 32 back/forward entries *per
  tab*, 24 bookmarks, 12 recent pages, 300 visits.
- **Decision 5 grows by three files** beside `state`, which keeps its format:
  `history`, `prefs`, `tabs` (core/web/web_places.h, browser_tabs.c) - the
  same permissions, the same atomic write, the same checking of every address
  read back. Still no cookies, passwords, form data or page content.
- **The screen** is Design System §70 (PROPOSED; direction approved 2026-12-08, hardware gate open).

### B. Decisions that were the owner's (built; accepted 2026-12-08)

1. **DuckDuckGo as the one built-in search.** Browser 1 had none "on purpose"
   (docs/apps/BROWSER.md §5 as it was). 2.0 sends words typed in the address
   field to `https://html.duckduckgo.com/html/?q=`, and nowhere else. There
   is no provider setting, no suggestion fetched while typing, nothing in the
   background. On DuckDuckGo's own pages the reader takes a result's address
   out of DuckDuckGo's redirector (`/l/?uddg=`), so a tap opens the site and
   nothing else, and leaves sponsored results out. The address is fixed in
   `core/web/web_url.h`.
   - *The HTML interface, not Lite*: both were fetched through the real
     fetcher on 2026-12-08 and both answered; HTML's results are headings
     with excerpts, Lite's a layout table.
   - *It is not an API and may refuse.* DuckDuckGo documents both as its
     "non-JavaScript versions" and says nothing of automated use; it answers
     some clients with a puzzle (HTTP 202, a `challenge-form`). A
     command-line client got that on 2026-12-08 from the same address the
     helper got results from. Browser recognises the answer and says so; it
     does not, and must not, try to answer or avoid it.
   - *The User-Agent is unchanged*: `Mozilla/5.0 (Linux; riscv64)
     DoorsBrowser/<version> (text; no JavaScript)`. It says what Browser is.
     Imitating a desktop browser to be let in more often is not proposed.
2. **Private tabs get a second fetcher in the helper.** `open` with the `p`
   flag is fetched by a fetcher of its own (cookies, connections, TLS
   sessions); `forget`, sent when the last private tab closes, destroys it.
   The host of a private page is not logged. Nothing of a private tab is
   written to the state directory; across a restart in place its address is
   in the runtime directory (memory) and nowhere else: one file, 0600 in a
   0700 directory of its own, written only when the shell is about to
   restart, removed when Browser next reads it, and not read at all after
   fifteen minutes. (The shell comes back on the launcher after a restart in
   place, for every app, so "next" is when the person opens Browser again;
   the limit is what keeps a private tab from waiting there for a later day.)
   Text copied in a private tab is dropped from the clipboard when the last
   private tab closes.
3. **Two small shared pieces in ui/pocketui.** `pos_input_set_shortcuts()`:
   a key pressed with Ctrl or Alt is offered to the open app before delivery
   (never a plain key; never while the Terminal's raw target or an alert has
   the keys). `pos_clipboard`: one piece of plain text, 4 KB, in the shell's
   memory - never written, logged or readable over a socket, a new copy
   leaving no byte of the old one, and with a mark for text copied where
   nothing is to be left behind (`pos_clipboard_set_private`,
   `pos_clipboard_drop_private`). Both are general; Browser is their first
   user. The Terminal's own clipboard is untouched.
4. **WebP, with the image's libwebp.** `pocketos.mk` builds the helper with
   `BROWSER_WEBP=1`; `webp` is a dependency of the Doors package and
   `Config.in` selects it. No package is added: libwebp 1.5.0 was in the
   image already (`BR2_PACKAGE_WEBP=y`). The decoder is the one the Library's
   helper had, with one thing added before it was given the web's pictures: a
   bound on the *source*. libwebp scales as it decodes, so the result was
   always bounded, but a lossless picture is held whole while it is decoded
   (4 bytes a pixel) and a lossy one's transparency plane is too - 16384 x
   16384 of either is a gigabyte. Such a source is refused past 4 megapixels,
   as a PNG is; a plain lossy one, decoded a row of blocks at a time, past
   16. An animated WebP is refused as a format. Held by
   `tests/web_image_test.c` (29 checks with WebP in, 6000 mutated files, also
   under ASan/UBSan) and, over a real connection, by
   `tests/browser_http_test.sh`.

### C. The engine, looked at again (not built)

Sources are given; a claim marked *recalled* was not re-read for this
amendment and should be confirmed before it is relied on.

| | What it would bring | What it costs here | Verdict |
| --- | --- | --- | --- |
| **WPE WebKit / cog** (Buildroot has 2.44.4 / 0.18.4) | the web as it is, JavaScript included | `libwpewebkit-2.0-1` on riscv64 is 94.7 MB installed, the library alone ([Debian](https://packages.debian.org/sid/libwpewebkit-2.0-1)), against about 120 MB free; then glib, ICU, libsoup3, GStreamer, harfbuzz, fontconfig, and EGL/GBM or software GL; a second graphics stack beside LVGL on DRM | does not fit; as option A above |
| **NetSurf** | real CSS 2 layout in about 3.6 MB ([Debian netsurf-fb, riscv64](https://packages.debian.org/sid/netsurf-fb)) | its parser, DOM and CSS libraries are MIT and separate, but the box model, layout and redraw are in the core, which is **GPL version 2 only** ([licence](https://www.netsurf-browser.org/about/licence)) and is reached only through a NetSurf frontend. Buildroot 2025.02.1 packages **3.10** (the current release is 3.11, December 2023) and offers GTK or a framebuffer frontend on **SDL 1.2**; the image has neither, and libnsfb has no DRM surface ([sources](https://github.com/netsurf-browser/libnsfb/tree/master/src/surface)). Used as a helper it would be a separate GPL program (aggregation; its source and build to be offered), drawing pixels through libnsfb's memory surface with its own fonts | not proposed: a GPL-2.0-only core carried for layout alone, an old packaged version, and the same pixels-not-text trade as below with less control |
| **NetSurf's JavaScript** | - | Duktape, off by default (`enable_javascript false`); the project's own page rates JavaScript and the DOM "Just started" and says NetSurf "currently lacks support for dynamic content" ([progress](https://www.netsurf-browser.org/documentation/progress.html)) | not a way to run sites |
| **litehtml** | HTML and CSS 2 with much of CSS 3 laid out by a library that calls the host to draw text, borders and pictures; BSD-3, bundled gumbo Apache-2.0 ([repository](https://github.com/litehtml/litehtml)) | C++; about 1 MB (*recalled*, not measured); no tagged releases, not in Buildroot, and its authors do not recommend it as a full browser engine. Text must be measured and drawn in the helper: FreeType (in the image) and TrueType fonts as files (not in the image: the faces are compiled-in bitmaps). The page reaches the shell as pixels | the only candidate; see below |
| **Dillo, Links2** (Buildroot has 3.0.5 / 2.30) | a small browser | applications with their own toolkits (FLTK and X11; fbdev or DirectFB), GPL-3 and GPL-2+ | as option B above |
| **lexbor, gumbo** | a conforming HTML5 parser (lexbor also CSS parsing); Apache-2.0 | a dependency to replace a one-pass reader that survives its fuzz rounds; no layout | no gain for a reader |
| **QuickJS, Duktape, MuJS** | a JavaScript engine in 200-400 KB, MIT/ISC ([QuickJS](https://bellard.org/quickjs/)) | none has a DOM, events, timers, fetch, or a layout to re-run when a script changes the page. Those are most of a browser engine | JavaScript is not feasible here |

What follows from it:

- **Keep the reader as the engine.** It is the only option in which a page is
  text: reflowed for either orientation at no cost, drawn in the theme, at
  the page's four sizes, searchable and copyable, eight tabs of it in under a
  megabyte. Its compatibility has a ceiling - no CSS layout, no scripts - and
  2.0 has moved it close to that ceiling.
- **JavaScript: no.** Not with any engine this unit can carry, and not by
  bolting a script engine onto the reader.
- **CSS layout: one honest route, litehtml in the helper, and it is a
  different browser.** Proposed as a *spike to be measured*, behind the same
  helper and the same protocol's picture path, before anyone decides for it:
  1. build litehtml and a FreeType text backend for riscv64; measure the
     helper's size and RSS;
  2. lay out and draw ten real pages (Wikipedia mobile, a news front page, a
     documentation site, a router's admin page) at 568 and 1232 px wide on a
     unit; measure time to first pixels and memory for a 568 x 8000 page in
     RGB565 (9 MB if held whole);
  3. decide what becomes of text size, theme, find, copy and rotation when a
     page is pixels.
  Only numbers from a unit can answer whether pages that look like their
  authors meant are worth pages that are slower, heavier and no longer
  text. Until then nothing is added. **Deferred by the owner (2026-12-08)
  until after Browser 2.0's hardware acceptance.**

### Decided by the owner (2026-12-08)

| Decision | Outcome |
| --- | --- |
| DuckDuckGo's HTML interface as the one built-in search, with its results' links unwrapped and its check reported, never worked round | **accepted** (B.1): the exclusive integrated provider |
| The Browser's own User-Agent kept, even where it means a refused search | kept as built; not raised by the owner |
| Private tabs with a second fetcher, and their addresses in the runtime directory across a restart in place | **accepted** (B.2): isolated private sessions |
| `pos_input_set_shortcuts` and `pos_clipboard` in ui/pocketui | **accepted** (B.3) |
| libwebp as a dependency of the Doors package, `BROWSER_WEBP=1` in `pocketos.mk` | **accepted** (B.4), and done |
| A litehtml spike on a unit | **deferred** until after Browser 2.0's hardware acceptance (C); nothing built |
| NetSurf, WebKit, any JavaScript engine | not proposed |
| Hardware acceptance of Browser 2.0 | **pending** (docs/apps/BROWSER.md §13, DS §70.11) |

### Evidence

- VERIFIED (host, 2026-12-08): the suites of docs/apps/BROWSER.md §11 - 14
  unit suites, 0 failures - `-Werror`-clean and under
  ASan/UBSan; the lint (38 checks) holding the layering, with `web_places`
  the one file added to what the shell links; the simulator in both
  orientations.
- VERIFIED (cross, 2026-12-08): doors-shell and pos-browser for riscv64 with
  the pinned Xuantie gcc 14 against the 0.6.0 SDK sysroot. pos-browser was
  168 KB (110 KB in Browser 1) before WebP was linked in; in the image
  below it is 150 KB stripped and asks for libwebp.so.7.
- VERIFIED (host, 2026-12-08, after the acceptance): the real fetcher against
  local HTTP and HTTPS servers, 50 checks - redirects and their rules,
  certificates, WebP over HTTP, and a private session whose cookies a real
  server never saw from an ordinary tab and no longer saw after `forget`;
  the WebP decoder, 29 checks; the clipboard, 14; a rotation both ways in the
  simulator with three tabs, one private, 30; the Library on the new screen
  against a protocol-1 helper, 19. The helper for the first of these was
  linked with the host's own libcurl, libpng and libwebp.
- VERIFIED (image, 2026-12-08): a complete T-Display K230 image built from
  the branch with the release sequence (`apply_to_sdk.sh`, `build_image.sh`,
  `verify_image.sh`); its identity, size and checksum are in the pull
  request. Not flashed and not run.
- VERIFIED (host, live, 2026-12-08): one search each of
  `html.duckduckgo.com` and `lite.duckduckgo.com` through the helper's own
  fetcher, answered with results; the challenge page from a command-line
  client the same day.
- CONFIRMED (the 0.6.0 build tree, 2026-12-08): `BR2_PACKAGE_NETSURF`,
  `BR2_PACKAGE_SDL`, `BR2_PACKAGE_SDL2` and `BR2_PACKAGE_DIRECTFB` not set;
  `package/netsurf` at 3.10 with gtk2, gtk3 and sdl frontends; no libcss,
  libdom, hubbub or litehtml package; `BR2_PACKAGE_WEBP=y` with
  `libwebp.so.7.1.10` in the sysroot; no giflib; `LV_USE_SNAPSHOT 0`,
  `LV_USE_SPAN 1`, `LV_USE_FREETYPE 1` in the sysroot's `lv_conf.h`.
- DOCUMENTED: the sizes, licences and project statements linked in the table.
- Not verified: anything of 2.0 on a unit (docs/apps/BROWSER.md §13);
  litehtml's size and behaviour (not built); the Library's real helper and a
  real archive (no libzim and no .zim file on the build host).
