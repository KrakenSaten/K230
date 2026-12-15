# Browser 2.0: real-world compatibility and the rendering engine (2026-12-08)

Owner feedback after the Unit A run of build `d48b8758`: NRK and VG look poor,
DuckDuckGo search does not work, hardware acceptance not granted. This is the
diagnosis on Unit A, what was fixed, and a measured feasibility study of a real
layout engine. Evidence classes follow AGENTS.md.

Working files (scripts, logs, screenshots, the prototype): `C:\K230-artifacts\browser2-compat\`.
Comparison sheets: `C:\K230-artifacts\browser2-compat\compare\` (`portrait-nrk.png`,
`portrait-vg.png`, `landscape-nrk.png`, `landscape-vg.png`; single frames in `cells/`).

## 1. Confirmed causes

All reproduced on Unit A (COM5, wlan0 88:3b:dc:b7:9e:c7) with the installed
build, through the production shell (raw keys and `shell.action screenshot`)
and `pos-browser dump` on the unit. VERIFIED unless marked.

| Report | Cause | Class |
| --- | --- | --- |
| NRK looks poor | The reader hid every element with `aria-hidden="true"`. NRK writes each headline as `<h2 aria-label="…"><span aria-hidden="true">…</span></h2>`, so all ~45 front-page headlines were empty and dropped: a 497 KB page became menus plus two headlines (147 blocks). `aria-hidden` hides from screen readers only; browsers draw it. | VERIFIED (dump, HTML) |
| NRK looks poor | Without CSS the reader cannot collapse navigation: the page opens on 40+ menu links (2 screens in portrait, ~4.5 in landscape) before any news. | VERIFIED (screens) |
| NRK pictures | Each teaser has a lazy `<img>` and a `<noscript>` copy: two pictures per teaser, the 16-picture budget spent half-way. | VERIFIED (dump) |
| VG looks poor | Same `aria-hidden` headline pattern on every big teaser. | VERIFIED |
| VG pictures | `<img src>` is a 40 px thumbnail; the real sizes are only in `srcSet`. The reader used `srcset` only when there was no `src`, took the 40 px one and dropped it as an icon. | VERIFIED |
| VG looks poor | Without CSS the closed Schibsted login dialog, its "cannot send" form notice and account menus are drawn at the top. | VERIFIED |
| VG content | VG's HTML already holds 25 of the 33 articles Chrome shows after scripts run (28 of 37 headings, 6 of 14 pictures): most of VG works without JavaScript. | VERIFIED (Chrome DOM vs raw HTML) |
| DuckDuckGo does not work | DuckDuckGo answers **HTTP 202 with its "anomaly" challenge** to every request from Browser, on both `html.` and `lite.duckduckgo.com`, GET and POST, from Unit A and from the build PC on the same network. Chrome on the same public IP gets normal results from the same GET URL. The block is a classification of the client, not of the network. The challenge is a script-free HTML form: 9 pictures with checkboxes ("select all squares containing a duck"), a hidden token and a POST to `duckduckgo.com/anomaly.js`. | VERIFIED |
| DuckDuckGo does not work | Ctrl+L or a tap on the address opened the field on the page's address with the cursor at its end and nothing selected, so typed words were appended: `https://www.vg.no/doors k230`. That contains `://`, so it was no search, and it failed with Browser 1's text "There is no built-in search". | VERIFIED (screens, code) |

What was not done, deliberately: no attempt to make Browser look like another
browser to DuckDuckGo (user agent, TLS or header imitation). That would be
bypassing its bot protection. A probe in that direction was stopped before it ran.

## 2. Fixed (commit 7e60dfa0 on `claude/browser2-compat`, from PR 224 head eb782e6c)

| Fix | Where |
| --- | --- |
| `aria-hidden` no longer hides text; the common screen-reader-only classes (`sr-only`, `visually-hidden`, `visuallyhidden`, `screen-reader-text`, `screen-reader-only`, `a11y-hidden`, `kur-sr`) do | `core/web/web_html.c` |
| A `srcset` with width descriptors wins over `src`: the smallest candidate of at least 640 px, else the widest; a candidate cut by the attribute limit is never taken | `core/web/web_html.c` |
| A lazy picture and its `<noscript>` copy (or a second picture straight after one in the same link) count once | `core/web/web_html.c` |
| The address field opened on the page's address: the first key replaces it (Backspace empties it); moving the cursor or a second tap edits in place | `apps/browser/browser_app.c` |
| The space-in-address message no longer says there is no search | `core/web/web_url.c` |

Validation:

- Host suites: `web_html_test` 86/0 (new checks for every rule above), `web_url_test` 88/0,
  `web_proto_test` 60/0, `browser_view_test` 64/0, `browser_tabs_test` 95/0,
  `web_places_test` 41/0, `browser_session_test` 33/0 (real helper), `browser_lint` 0 failures.
- Cross-build: doors-shell + pos-browser 7e60dfa0, 0.6.0 SDK sysroot, no new warnings.
- **On Unit A** (installed as a test build, rollback `/root/rollback-b2c-7e60dfa0/RESTORE.sh` back to d48b8758):
  - NRK: 147 → 214 blocks, 70 headings, a picture per teaser; portrait shows news and photos from the fourth screen on.
  - VG: front teasers with sharp photos.
  - `vg.no` typed right after Ctrl+L opens VG.
  - `doors k230` reaches DuckDuckGo; DuckDuckGo still answers with its check.
- Not tested: the full `make test`, the shell simulator suites, Unit B.

## 3. DuckDuckGo: what remains, and the proposed correction

DuckDuckGo stays the only search provider. Browser cannot make DuckDuckGo
accept it without either imitating another client (refused) or the person
answering the check. Proposed for an owner decision (ADR-009 Amendment 4):

1. On a recognised challenge (HTTP 202 with `id="challenge-form"` on a
   `*.duckduckgo.com` host), the helper sends the shell the instruction text, the
   nine pictures (decoded like any picture) and the checkbox names. It does not
   send the form itself.
2. The shell shows a 3 × 3 grid of toggles with **VERIFY**. The person chooses;
   Browser never chooses.
3. The helper POSTs the checked names, the hidden token and the submit value to
   the form's action. The action must be `https://duckduckgo.com/anomaly.js`,
   in the same session's cookie jar. It then repeats the search once.
4. This is the one POST Browser would make. It goes only to that address and
   only from that form, so the rule "Browser never posts" gains a single,
   tested exception. That is why it needs the owner's decision.

Not known (ASSUMED until tried): whether DuckDuckGo then answers this client's
searches for a while, or challenges each one. Only a person answering a real
challenge on the unit can show that, and the AI partner may not solve one.

## 4. Engines

Sources and dates are in the research notes (Debian riscv64 package sizes,
Buildroot 2025.02 package files, project documentation, RDK measurements).

| | litehtml | Blitz (Dioxus) | NetSurf | WPE WebKit | Servo, Ladybird, Ultralight, Sciter |
| --- | --- | --- | --- | --- | --- |
| Licence | BSD-3 (gumbo Apache-2.0) | Apache/MIT (+MPL stylo_taffy) | layout core **GPL-2.0-only**, libraries MIT | LGPL/BSD | MPL / BSD / proprietary / proprietary |
| CSS | flexbox, grid (partial), calc/min/max/clamp, `var()` (partial), media queries, `@supports`, `@layer`, multicol, gradients, form controls; **no** `object-fit`, `aspect-ratio`, container queries, `sticky` | Stylo (Firefox's style system) + Taffy: flexbox, grid | flexbox (3.11); no grid or `var()` found | full | full / alpha / full / good |
| JavaScript | none | none | Duktape, minimal DOM | JavaScriptCore (RISC-V JIT incomplete) | yes |
| Draws with | host callbacks: our FreeType + pixel buffer | CPU raster (vello_cpu) | own frontends; Buildroot's needs SDL 1.2 | EGL/GLES + Wayland in Buildroot, Skia CPU raster since 2.46 but still EGL at build time | GL (software GL) / own / CPU bitmap / own |
| On riscv64 | **built and run on Unit A today** | Rust Tier 2, not tried | Debian package 3.58 MB | `libwpewebkit` alone 94.7 MB installed (SOURCED); ~150-250 MB with deps (ESTIMATED) | not viable today |
| RAM per page | measured below | not measured | not measured | 107-187 MB WebProcess + ~130 MB UI process on Raspberry Pi 4 class (SOURCED) | - |

Conclusion: the CSS engine that fits this unit, its licence and its
architecture is **litehtml**. It is also further along than ADR-009 Amendment 3
assumed: v0.10 was released 2026-06-13 and the project is active daily, with
flexbox, grid, gradients, multi-column and form controls. Blitz is the
fallback if litehtml's CSS proves too thin, at the cost of Rust in the build
and 15-40 MB (ESTIMATED). JavaScript is reachable only with WPE. That means a
second graphics stack and Mesa, a larger root partition, 300+ MB of RAM per page
and multi-second page loads on the C908: not recommended now. A JavaScript
engine alone (QuickJS ~370 KB) is cheap, but without a live DOM, events and
re-layout it runs no site's scripts.

## 5. The prototype (isolated, not in the image)

`doors-render` (`C:\K230-artifacts\browser2-compat\proto\doors_render.cpp`):

- litehtml at commit 7f73efeb (v0.10-207).
- A ~750-line container: FreeType text, an RGBA buffer, rounded fills and
  borders, linear and radial gradients, images by stb_image and libwebp,
  decoded only when drawn and reduced to the drawn size.
- libcurl with TLS verification, images 8 in parallel, a `srcset` pre-pass.
- A user stylesheet with the browser defaults litehtml lacks (closed `<dialog>`, `[hidden]`).

It lays out at a CSS viewport of device px / 1.5, so a phone-like layout:
**379 × 821 CSS px in portrait, 821 × 379 in landscape**. Fonts are DejaVu for
the prototype only; production would ship IBM Plex TTF (OFL).

It runs as an ordinary process in `/root/b2c/proto` on Unit A. It needs only
libraries already in the image: FreeType, libcurl, libwebp, libstdc++.

### Measured on Unit A (VERIFIED, live pages over Wi-Fi, 2026-12-08 22:04 UTC)

| | NRK portrait | NRK landscape | VG portrait | VG landscape |
| --- | --- | --- | --- | --- |
| HTML / CSS | 493 KB / 224 KB | same | 497 KB / 158 KB | same |
| Parse + style | **3.80 s** | 3.66 s | 1.97 s | 1.96 s |
| Layout | 0.12 s | 0.13 s | 0.09 s | 0.43 s |
| Pictures fetched (8 parallel) | 114 in 1.63 s | 114 | 5 in 0.51 s | 5 |
| Draw one screen (incl. decoding its pictures) | 0.20 s avg, 0.24 s max | 0.35 / 0.47 s | 0.16 / 0.21 s | 0.25 / 0.39 s |
| Page length | 25 screens | 42 screens | 22 screens | 59 screens |
| Peak RSS | 123 MB | 143 MB | 57 MB | 73 MB |
| Binary | 2.3 MB stripped (litehtml + gumbo + container) | | | |

The unit had 892 MB available. The device renders are identical to the build
host's for the same page. The host is 20-25× faster at parse and style (0.16 s).

### What it shows (sheets in `compare/`)

- NRK, both orientations: NRK's own mobile/tablet layout. Its cards, the breaking-news
  strip, large headlines, photos and section colours, where the reader shows menus.
  Missing: NRK's logo in the blue bar (an inline SVG the container does not draw),
  skeleton bars where NRK fills content with scripts, and NRK's webfont (DejaVu instead).
- VG: the red header, sharp photos, VG's latest-news column in landscape. Broken:
  photos overflow their cards and headlines are far too large. VG sizes them with
  container queries and `cqw` units, and fits photos with `object-fit: cover` and
  `aspect-ratio`. litehtml has none of these three. They are the first engine work.

## 6. Recommended architecture

```text
 shell (LVGL)                                      pos-browser (helper, untrusted input)
   Browser 2.0 screen: address, tabs, bookmarks,     fetch (libcurl, existing rules, TLS always on)
   history, private tabs, keys, immersive  ◀──────▶  litehtml document + layout (CSS viewport = px / 1.5)
   page viewport = an LVGL image per tile             container: FreeType + RGB565 tile raster
   taps → helper hit test → link / form              tiles 568×1232 (portrait) or 1232×568, in
   reader view = today's document (kept)             /run/pocketos/browser.XXXXXX (0700), as pictures are today
```

- **Untrusted content stays in the helper**, exactly as ADR-009 option C. The
  shell only shows finished pixel tiles and a list of link rectangles, and sends
  taps and keys. The protocol gains `tiles` and `hit` messages (protocol 3).
- **Scrolling** moves tiles the shell already has. The helper draws ahead and
  behind (3 screens each way at ~0.2-0.35 s a screen), so a finger never waits on layout.
- **Text size** changes the CSS scale and lays out again (0.1-0.4 s); the document is not parsed again.
- **Rotation** changes the viewport and lays out again; no parse.
- **Both orientations** use the site's own responsive layout.
- **Reader view** (today's document) stays as a button: for long articles, for the
  Doors look and text size, and as the fallback when a page is too large or layout fails.
- **Find, copy, forms**: the helper keeps the text runs with their boxes; find
  returns rectangles; litehtml's form controls map onto the existing GET-only
  form rules, with the shell's field for typing.
- **Kept unchanged**: tabs, bookmarks, history, private browsing (a separate
  fetcher and document), shortcuts, WebP, immersive navigation, strict HTTPS,
  DuckDuckGo only.

### Resource estimates

| | Estimate | Basis |
| --- | --- | --- |
| Storage | +2.5 MB helper (litehtml + container) + ~1.5-3 MB IBM Plex Sans/Serif/Mono TTF with bold and italic | measured binary; font files (ESTIMATED) |
| Helper RAM | 60-150 MB per open page today; target ≤ 100 MB with a 32 MB decoded-picture budget and compressed pictures dropped outside ±5 screens | measured peak 57-143 MB |
| Shell RAM | 6 tiles RGB565: 568×1232×2×6 = 8.4 MB | computed |
| Time to first screen | parse + style 2-4 s on the C908 today; the reader document (fast) is shown first and the laid-out page replaces it | measured |
| Scroll | free inside drawn tiles; a new screen 0.16-0.47 s ahead of the finger | measured |

## 7. Expected improvement and remaining limits

Expected:

- News front pages and articles in the site's own layout, pictures, colours and columns.
- In landscape, the tablet layout instead of a stretched text column.
- Menus collapsed the way the site collapses them.

Remaining:

- No JavaScript: sites built by scripts (single-page apps, consent walls, infinite scroll, video players) show their server HTML or nothing.
- No webfonts until `@font-face` is wired to the container.
- Container queries, `object-fit`, `aspect-ratio` and `position: sticky` until implemented in litehtml (VG needs the first three).
- Parse + style of 2-4 s on big front pages until optimised.
- Bot checks like DuckDuckGo's still need a person (section 3).

## 8. Implementation plan (each step needs the owner's go)

1. **Now, in PR 224**: the fixes of section 2. Installed on Unit A as 7e60dfa0 for your retest.
2. **DuckDuckGo check** (ADR-009 Amendment 4, section 3): helper parsing, a 3×3
   toggle sheet, the one POST, tests against a fake challenge. About 1-2 days.
   Hardware: a person answers a real check on Unit A.
3. **ADR-009 Amendment 5, "a layout engine in the helper"**:
   - Pin litehtml (BSD-3) as a Buildroot package or a vendored, read-only source with its licence in the notices.
   - IBM Plex TTF in the image.
   - The container from the prototype, rewritten to Doors standards: RGB565 tiles,
     a picture budget, limits, fuzzing with the existing hostile-input corpus.
4. **Protocol 3 and the viewer**:
   - tiles, hit tests, link rectangles;
   - the shell's tiled viewport in the existing Browser 2.0 screen;
   - Reader view as a toggle;
   - find, copy and forms on the new path;
   - both orientations, text size, private tabs.
5. **CSS gaps found on NRK and VG**: `object-fit`, `aspect-ratio`, container
   queries with `cq*` units, `srcset` and `<picture>`, `@font-face` to Plex,
   inline SVG logos, `sticky`. Upstream to litehtml where accepted.
6. **Speed and memory on the C908**:
   - profile parse + style (selector matching on 224 KB of CSS);
   - `-O3`, rv64gcv;
   - show the reader document first;
   - picture budget;
   - targets: first screen ≤ 2 s and helper ≤ 100 MB on NRK and VG, in both orientations.
7. **Hardware gate** on Unit A: NRK, VG, a long article, a form, private tab,
   rotation, memory over a 30-minute session.

No new production engine, dependency, or font is adopted by this document.
