# Third-party licences

Doors' own code is licensed under the Apache License 2.0 (LICENSE, ADR-013).
**Everything listed here keeps its own licence**; none of it is relicensed by
Doors. This file is the inventory: what each component is, where it is, how
it reaches a user, and how its licence sits with distributing Doors under
Apache-2.0. The licence texts the image ships are in THIRD_PARTY_NOTICES.txt
(generated from third_party/notices/SOURCES); machine learning models are in
MODEL_LICENSES.md; the full audit, with evidence and blockers, is
docs/licensing/APACHE_2_READINESS.md. Audited 2026-10-01 at origin/master
`426b1d8`.

`id` is the entry in third_party/notices/SOURCES, where there is one.

## Compatibility classes

| Class | Meaning |
| --- | --- |
| OK | Permissive; nothing to do beyond keeping the upstream files as they are. |
| OK WITH ATTRIBUTION | Permissive; a distribution must carry its notice (done by THIRD_PARTY_NOTICES.txt where it ships). |
| SEPARATE LICENSE | Distributed beside Doors under its own, different terms (copyleft or font licence), with that licence's obligations (source offer, licence text, naming rules). It does not become Apache-2.0, and Doors does not become it. |
| REVIEW REQUIRED | Terms missing, unclear or not yet met; must be settled before the distribution it concerns. |
| UNKNOWN - DO NOT REDISTRIBUTE | Author, licence or provenance not established from a primary source. Not relicensed, not guessed; kept out of public distributions until settled. |
| DO NOT REDISTRIBUTE | Terms are known and do not allow it, or are reserved; keep it out of public distributions. |

## 1. Compiled into Doors binaries

Source is fetched at the pinned commit when the package is assembled
(`vendor/` is git-ignored); nothing of it is committed here except its licence
text.

| Component | `id` | Purpose | Upstream | Licence | In repo | In image | Obligations | Class |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| RadioLib 7.7.1 (`034126e`) | `radiolib` | SX1262 driver in radiod | github.com/jgromes/RadioLib | MIT | licence text only | `/usr/sbin/radiod` | keep notice | OK WITH ATTRIBUTION |
| ggwave v0.4.3 (`a38e38b`) | `ggwave` | Wave's data-over-sound codec in pos-wave | github.com/ggerganov/ggwave | MIT | licence text only | `/usr/bin/pos-wave` | keep notice | OK WITH ATTRIBUTION |
| Reed-Solomon (Mike Lubinets), in ggwave | `reed-solomon` | error correction in ggwave | via ggwave | MIT | licence text only | `/usr/bin/pos-wave` | keep notice | OK WITH ATTRIBUTION |
| Ooura FFT, in ggwave | `ooura-fft` | FFT in ggwave | kurims.kyoto-u.ac.jp/~ooura/fft.html | author's permissive terms (docs/legal/third-party/ooura-fft.txt) | terms only | `/usr/bin/pos-wave` | keep the header's package reference | OK WITH ATTRIBUTION |
| MeshCore (`3ca7e3f`, RIFT tree) | `meshcore` | MeshCore protocol in meshcored, meshcore-frame, libmeshcore | github.com/KrakenSaten/RIFT (MeshCore fork) | MIT | licence text only | `/usr/sbin/meshcored` | keep notice | OK WITH ATTRIBUTION |
| Ed25519 (Orson Peters), in MeshCore | `ed25519` | signatures | via MeshCore | Zlib | licence text only | `/usr/sbin/meshcored` | keep notice | OK WITH ATTRIBUTION |
| Arduino Cryptography Library (`37a76b8`) | `arduinolibs-crypto` | AES/SHA for MeshCore | github.com/rweather/arduinolibs | MIT | licence text only | `/usr/sbin/meshcored` | keep notice | OK WITH ATTRIBUTION |
| K230 Linux SDK code (Canaan): `libmmz`, and the AI2D set-up adapted from its `yolo` and `ai_demo` samples | `canaan-k230-sdk` | KPU shared memory and preprocessing in pos-vision | github.com/kendryte/k230_linux_sdk at `22d02c6` | BSD-2-Clause (the SDK's root LICENSE; `libmmz` has no file header) | licence text (docs/legal/third-party/canaan-k230-linux-sdk-LICENSE.txt) | `/usr/bin/pos-vision` | keep notice | OK WITH ATTRIBUTION |
| nncase generic runtime 2.11.0 (`libNncase.Runtime.Native`, static), from the release archive `nncase_k230_v2.11.0_runtime_linux.tgz` (sha256 `28680932…fb91f`) | `nncase-runtime` | KPU inference in pos-vision | github.com/kendryte/nncase, tag `v2.11.0` (its `src/Native/src/runtime` matches the archive's objects) | Apache-2.0 (the repository's LICENSE at the tag; 64 of the archive's 74 headers say so) | licence text | `/usr/bin/pos-vision` (static) | Apache-2.0 §4: licence text and notices (shipped, 0.3.5) | OK WITH ATTRIBUTION |
| nncase K230 modules 2.11.0 (`libnncase.rt_modules.k230`, `libfunctional_k230`, static), same archive | - | KPU back end in pos-vision | built from `nncase-k80/modules/k230` (paths in the binaries); **not in the public repository**: its v2.11.0 README says the K230 sources are not open source | **none found for these binaries**: the release page and the archive state no terms. Supporting evidence only: Canaan's `nncase-kpu` 2.11.0 compiler plug-in on PyPI, from the same closed tree, is Apache-2.0 (https://pypi.org/project/nncase-kpu/2.11.0/). The runtime's Python wheel left the image in 0.3.5 | no | `/usr/bin/pos-vision` (static) | needs Canaan's terms | **UNKNOWN - DO NOT REDISTRIBUTE** (B5) |
| itlib-small-vector v1.00, in the nncase runtime | `itlib-small-vector` | container in the nncase runtime | via nncase 2.11.0 (`small_vector.hpp`) | MIT (the header's comment) | licence text | `/usr/bin/pos-vision` (static) | keep notice | OK WITH ATTRIBUTION |
| gsl-lite v0.41.0, used by the nncase headers | `gsl-lite` | `gsl::span` in the nncase API | github.com/gsl-lite/gsl-lite, the SDK's package archive | MIT (its LICENSE) | licence text | `/usr/bin/pos-vision` (header-only) | keep notice | OK WITH ATTRIBUTION |

## 2. Fonts and generated assets built into Doors

| Component | `id` | Purpose | Upstream | Licence | In repo | In image | Obligations | Class |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Fraunces SemiBold Italic (72pt cut), converted to LVGL bitmaps (`ui/pocketui/fonts/pos_font_serif_italic_{32,48}.c`, 2 files, lv_font_conv 1.5.3, ASCII and U+2019) | `fraunces` | the card games' headline phrases | github.com/undercasetype/Fraunces at 7ccdec31 | OFL-1.1, no Reserved Font Name (docs/legal/fonts/Fraunces-OFL-1.1.txt) | generated C files | compiled into `/usr/bin/doors-shell` | ship the OFL text and copyright; the bitmaps stay OFL, not Apache-2.0 | SEPARATE LICENSE |
| IBM Plex Sans / Mono, converted to LVGL bitmaps (`ui/pocketui/fonts/pos_font_*.c`, 24 files, lv_font_conv 1.5.3) | `ibm-plex` | the UI's type | github.com/IBM/plex | OFL-1.1, Reserved Font Name "Plex" (docs/legal/fonts/IBMPlex-OFL-1.1.txt) | generated C files | compiled into `/usr/bin/doors-shell` | ship the OFL text and copyright; never present the bitmaps as "IBM Plex" or "Plex" (they are Modified Versions, named `pos_font_*`); the bitmaps stay OFL, not Apache-2.0 | SEPARATE LICENSE |
| LVGL (`59dc7e4`, liblvgl 9.5.0; vendor SDK package) | `lvgl` | UI toolkit | github.com/lvgl/lvgl | MIT | no (vendor clone) | `/usr/lib/liblvgl*.so` | keep notice | OK WITH ATTRIBUTION |
| lv_port_linux (`b492d73`) | `lv-port-linux` | LVGL Linux port | github.com/lvgl/lv_port_linux | MIT | no | `/usr/lib/liblvgl_linux.so` | keep notice | OK WITH ATTRIBUTION |
| LodePNG, in LVGL | `lodepng` | PNG decoding | via LVGL | Zlib | no | liblvgl | keep notice | OK WITH ATTRIBUTION |
| TJpgDec, in LVGL | `tjpgd` | JPEG decoding | via LVGL | TJpgDec licence (BSD-style) | no | liblvgl | keep notice | OK WITH ATTRIBUTION |
| ThorVG, in LVGL | `thorvg` | vector graphics | via LVGL | MIT | no | liblvgl_thorvg | keep notice | OK WITH ATTRIBUTION |
| QR Code generator (Project Nayuki), in LVGL | `qrcodegen` | Help & Feedback QR code (`LV_USE_QRCODE`) | via LVGL | MIT | no | liblvgl | keep notice | OK WITH ATTRIBUTION |
| Montserrat (LVGL built-in font) | `montserrat` | LVGL default font | via LVGL | OFL-1.1 | no | liblvgl | ship OFL text | SEPARATE LICENSE |
| Font Awesome 5 glyphs (`LV_SYMBOL_*`) | `font-awesome-5` | symbols | via LVGL | OFL-1.1 for the font glyphs | no | liblvgl | ship licence text | SEPARATE LICENSE |
| DejaVu Sans subset (LVGL) | `dejavu-sans` | Persian/Hebrew font | via LVGL | Bitstream Vera / Arev; DejaVu changes public domain | no | liblvgl | ship licence text | OK WITH ATTRIBUTION |
| Source Han Sans SC subset (LVGL) | `source-han-sans-sc` | CJK font | via LVGL | OFL-1.1 | no | liblvgl | ship OFL text | SEPARATE LICENSE |
| unscii-8 (LVGL) | `unscii-8` | bitmap font | via LVGL | public domain | no | liblvgl | none | OK |
| Noto Color Emoji artwork (Google), 2D/png/72 at `e20cbc2`, 1683 images converted to RGB565A8 (`apps/rift/ui/rift_emoji_px.bin`, with the generated index `rift_emoji_img.c` and `rift_emoji_seq.c`) | `noto-color-emoji` | RIFT's colour emoji | github.com/googlefonts/noto-emoji | Apache-2.0 (docs/legal/third-party/noto-color-emoji.txt) | converted images | compiled into `/usr/bin/doors-shell` | keep notice; the converted images stay under Google's Apache-2.0 grant, not Doors' | OK WITH ATTRIBUTION |
| Region flags (googlei18n/region-flags `743e1f4`, bundled in noto-emoji), 262 flags converted with the emoji | `region-flags` | RIFT's flag emoji | github.com/googlefonts/region-flags | public domain or otherwise exempt (docs/legal/third-party/region-flags.txt) | converted images | compiled into `/usr/bin/doors-shell` | none; the text ships anyway | OK |

## 2a. Code and data a shipped model was trained with (from 0.3.6)

Vision's R0 detector is the Doors project's own training (MODEL_LICENSES.md,
which also records what is still open about distributing it). Nothing below is
in the image or in this repository; it is credited in THIRD_PARTY_NOTICES.txt
as its terms ask. Provenance: docs/vision/DATASET_PROVENANCE.md and
docs/vision/DATASET_TRAFFIC6_R0.md on `research/yolox-traffic-training`.

| Component | `id` | Purpose | Upstream | Licence | In repo | In image | Obligations | Class |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| YOLOX at `6ddff48` (Megvii Inc.) | `yolox` | R0's architecture, training loop and ONNX export; no pretrained YOLOX weights were used | github.com/Megvii-BaseDetection/YOLOX | Apache-2.0 (docs/legal/third-party/yolox-LICENSE.txt) | licence text only | no code; R0 was trained and exported with it | keep notice | OK WITH ATTRIBUTION |
| COCO 2017 annotations, Open Images V7 annotations, and the Flickr images they list (traffic6_r0: CC BY 2.0 or "No known copyright restrictions" only) | `r0-training-data` | R0's training, validation and test data | cocodataset.org; storage.googleapis.com/openimages | annotations CC BY 4.0; images CC BY 2.0 or no known copyright restrictions, per image, uploader-asserted | no | no (the model was trained on it) | credit the annotations' licensors; publish the per-image attribution list (ATTRIBUTION.tsv, sha256 `2bc99bc8…4c3e`) beside each release that carries R0 | OK WITH ATTRIBUTION, with open questions (MODEL_LICENSES.md, "R0: the licence decision": U1, and no photographer names for the COCO rows) |

## 2b. The separate doors-tailscale package (ADR-021)

Not in the image and not in a deploy: built by
`platforms/k230/scripts/build_tailscale_pkg.sh` and installed by hand. Its
texts travel in the package as `services/tailscale/THIRD_PARTY_NOTICES.txt`
(generated by `tools/legal/gen_tailscale_notices.sh`), not in
THIRD_PARTY_NOTICES.txt.

| Component | Purpose | Upstream | Licence | In repo | Obligations | Class |
| --- | --- | --- | --- | --- | --- | --- |
| Tailscale 1.106.6, official static riscv64 build (sha256 `7412ded7…`) | SSH to a unit over a tailnet, for developers | github.com/tailscale/tailscale | BSD-3-Clause, and a patent grant (PATENTS) | licence texts only | keep notices; no endorsement | OK WITH ATTRIBUTION |
| The 89 Go modules in it, and the Go 1.27.4 runtime | as above | named one by one in the package's notices | Apache-2.0, BSD-2-Clause, BSD-3-Clause, ISC, MIT; golang/freetype: FTL chosen over GPL-2.0-or-later | licence texts only | keep notices | OK WITH ATTRIBUTION |

## 3. Third-party code adapted inside first-party files

Each of these files says so in its header with a compound SPDX expression
and is listed in docs/licensing/spdx-exempt.txt.

| File(s) | Adapted from | Licence | Ships | Class |
| --- | --- | --- | --- | --- |
| `services/meshcored/mesh_runtime.cpp` (packetScore) | MeshCore `RadioLibWrappers.cpp` | MIT (`meshcore` notice) | meshcored | OK WITH ATTRIBUTION |
| `tools/meshcore-frame/mcf_frame.cpp`, `mcf_report.cpp` | MeshCore `Mesh.cpp`, `BaseChatMesh.cpp` | MIT | host tool only | OK WITH ATTRIBUTION |
| `tests/meshcore_core_test.cpp`, `tests/meshcore_frame_test.cpp` | MeshCore's own test suites, its test key pair and vectors | MIT | tests only | OK WITH ATTRIBUTION |
| `core/pocketvision/vision_kpu_nncase.cpp` | K230 SDK `yolo/src/utils.cc`, `ai_demo` `Utils::affine` | BSD-2-Clause (`canaan-k230-sdk` notice) | pos-vision | OK WITH ATTRIBUTION |
| `ui/pocketui/pos_keymap.c` (key-name and shifted-symbol tables) | LILYGO launcher `k230_phone_ui/src/ui_hardware.c` | **none stated** by LILYGO | doors-shell | **UNKNOWN - DO NOT REDISTRIBUTE** (B3; header says NOT CLEARED) |
| `platforms/k230/configs/k230_pocketos_defconfig` (removed 2026-10-02) | LILYGO `k230_canmv_t_display_rm69a10_defconfig`, copied with one line added | none stated by LILYGO | build configuration | **RESOLVED**: no copy kept; `apply_to_sdk.sh` composes it from the vendor file at the pinned BSP commit plus the Doors fragment `platforms/k230/configs/k230_pocketos.fragment` |
| `apps/calendar/cal_date.c` (days_from_civil) | Howard Hinnant's date algorithms | public domain ("Consider these donated to the public domain", howardhinnant.github.io/date_algorithms.html) | doors-shell | OK |
| `tests/display_geometry_test.c` (one calibration formula) | LVGL `lv_evdev.c` | MIT | tests only | OK |

Facts and constants taken from documentation or vendor code - pin numbers,
register addresses, the TCA8418 map, YOLO/RetinaFace/ArcFace tensor layouts
and anchor rules, COCO's class names, PP-OCR post-processing constants,
BT.601 coefficients, FIPS/RFC test vectors, HTML entity names - are not
treated as copied code. The audit lists them (APACHE_2_READINESS.md §3).

## 4. Libraries Doors loads at run time (Buildroot packages)

Linked dynamically, nothing of them compiled into Doors. Their licences and
sources are collected by Buildroot's `make legal-info` (docs/legal/ holds the
first run, 2026-09-04; open item 3 is to archive it per release).

| Component | Used by | Licence (Buildroot metadata) | Class |
| --- | --- | --- | --- |
| cJSON 1.7.18 | pocketipc, pos, services | MIT | OK WITH ATTRIBUTION |
| libgpiod 2.2 | radiod | LGPL-2.1-or-later | SEPARATE LICENSE (dynamic; offer source) |
| alsa-lib 1.2.13 | pos-wave, pos-record, pos-mp3, pos-video | LGPL-2.1-or-later | SEPARATE LICENSE (dynamic; offer source) |
| libdrm 2.4.124, libevdev 1.13.1 | doors-shell (via LVGL) | MIT | OK WITH ATTRIBUTION |
| libcurl 8.12.1 | pos-zabbix, pos-browser | curl | OK WITH ATTRIBUTION |
| OpenSSL 3.4.1 | via libcurl; directly by gatewayd (TLS 1.3, ADR-019) | Apache-2.0 | OK WITH ATTRIBUTION |
| libxcrypt 4.4.38 | sysd (the device password's hash, ADR-019 amendment 2); also the image's sshd | LGPL-2.1-or-later | SEPARATE LICENSE (dynamic; offer source) |
| libjpeg 9f | pos-camera, pos-browser | IJG | OK WITH ATTRIBUTION |
| libpng 1.6.46 | pos-browser | Libpng-2.0 | OK WITH ATTRIBUTION |
| libpcap 1.10.5 | pos-capture (PacketShark); also the toolbox's tcpdump | BSD-3-Clause | OK WITH ATTRIBUTION |
| FreeType 2.13.3 | via FFmpeg (`--enable-libfreetype`) | FTL or GPL-2.0+ (dual; the FTL is the permissive choice) | OK WITH ATTRIBUTION |
| FFmpeg 4.4.4 (vendor-patched; libavformat, libavcodec, libavutil, libswscale, libswresample) | pos-mp3, pos-video | LGPL-2.1-or-later, plus the libjpeg licence. **Built `--disable-gpl --disable-nonfree --disable-version3`; `CONFIG_GPL 0`, `CONFIG_NONFREE 0`, `CONFIG_VERSION3 0`; no x264/x265/fdk-aac** (VERIFIED in the built `config.h`, 2026-10-01) | SEPARATE LICENSE (dynamic; offer source and the vendor's patches) |

## 5. The platform the image is built on (not Doors code)

| Component | Licence | In image | Class |
| --- | --- | --- | --- |
| Linux kernel (`ruyisdk/linux-xuantie-kernel` `7d4e1f4`) with the LILYGO BSP patches | GPL-2.0 | yes | SEPARATE LICENSE (source offer) |
| Doors kernel patches `platforms/k230/patches/linux/0070-0073` (author "Doors"; 0071 carries two tables from the kernel's `kmb_dsi.c`) | GPL-2.0, as modifications of GPL-2.0 files; **not Apache-2.0** | yes, in the kernel | SEPARATE LICENSE |
| U-Boot 2022.10 with the LILYGO overlay | GPL-2.0+ | yes | SEPARATE LICENSE |
| OpenSBI 1.4 | BSD-2-Clause | yes | OK WITH ATTRIBUTION |
| BusyBox, util-linux, e2fsprogs, bluez, dbus, wpa_supplicant, hostapd and the other Buildroot packages (docs/legal/manifest.csv, 96 rows) | various; GPL-3.0+: readline, dosfstools, parted, umtprd; LGPL-3.0+: live555; EPL-2.0: paho-mqtt; no AGPL | yes | SEPARATE LICENSE (legal-info) |
| K230 Linux SDK (`kendryte/k230_linux_sdk` `22d02c6`) | BSD-2-Clause (Canaan, root LICENSE) | build system and vendor packages | OK WITH ATTRIBUTION |
| SDK vendor packages without licence metadata (B6; APACHE_2_READINESS.md §14.2) | by file: `gsl-lite` MIT (its LICENSE); `libmmz`, `display` no headers, the SDK's BSD-2-Clause by location; `nonai2d` and `vvcam`'s kernel modules GPL-2.0 (VeriSilicon/Vivante MIT/GPL dual), source in the SDK; **`vvcam`'s prebuilt `isp_media_server` V6.5.0: no source, no terms found, and Camera needs it at run time** (S31canaan_isp starts it; `core/pocketcam/pocketcam_v4l2.c`, ADR-006). `face_detect` and `ai2d_kpu` left the image in 0.3.5 | yes | code: resolvable with notices and the GPL source offer (legal-info); `isp_media_server`: **UNKNOWN - DO NOT REDISTRIBUTE** until Canaan states terms |
| LILYGO T-Display-K230 (`bb831ab`): BSP overlay, boot scripts, rootfs overlay | **no licence** in the repository (files that modify GPL code are GPL by derivation) | yes | **UNKNOWN - DO NOT REDISTRIBUTE** (B7; item 2) |
| LILYGO launcher `k230_phone_ui` (with bundled nofrendo GPL-2.0, RadioLib MIT, quirc ISC, libtmt and qrcodegen MIT, and two kmodels) | **no licence** for LILYGO's own code | **no**: purged from the image by apply_to_sdk.sh (PR #47) | was B7; resolved by removal |
| Realtek `rtl8723ds-bt` firmware and `rtk_hciattach` | PROPRIETARY (Buildroot metadata); `rtk_hciattach` GPL-2.0+ | **no**, from 0.3.5 (hardware absent; owner 2026-10-07) | was B8; resolved by removal |
| `rtl8189fs` driver (the board's Wi-Fi) | GPL-2.0 | yes | SEPARATE LICENSE (GPL-2.0, source offer) |
| `rtw88` driver modules (`rtw88_core`, `rtw88_usb`, `rtw88_8822b`, `rtw88_8822bu`), built by the `doors-rtw88` package as external modules from the kernel tree's own `drivers/net/wireless/realtek/rtw88` (PacketShark AIR, ADR-016 amendment 4, accepted 2026-12-01) | GPL-2.0 OR BSD-3-Clause (their SPDX lines); distributed with the kernel under GPL-2.0 | with `BR2_PACKAGE_DOORS_RTW88` (in the image from Doors 0.6.0; on Unit B by the W1 validation kit before it) | SEPARATE LICENSE (GPL-2.0, source offer with the kernel's) |
| Realtek `rtw88` firmware `rtw8822b_fw.bin` from linux-firmware 20250211 (Buildroot's `BR2_PACKAGE_LINUX_FIRMWARE_RTL_RTW88`, which installs the other rtw88 blobs too) | `LICENCE.rtlwifi_firmware.txt`: binary redistribution permitted without modification, its notice and disclaimer reproduced in the documentation | as the driver | OK WITH ATTRIBUTION: the notice ships in the image at `/usr/share/licenses/doors-rtw88/LICENCE.rtlwifi_firmware.txt`, installed by `doors-rtw88` (Buildroot's linux-firmware gives it to legal-info only), from `platforms/k230/package/doors-rtw88/src/`, a copy that `doors-rtw88.hash` and `tests/package_sync_test.sh` hold to the hash Buildroot 2025.02.1 pins; also in `doors-rtw88`'s legal-info. The W1 kit copies it beside the blob |
| `rtl8723ds`, `aic8800` drivers and `aic8800*` firmware | GPL-2.0 drivers; firmware terms not stated | **no**, from 0.3.5 (hardware absent) | was B8; resolved by removal |
| Xuantie-900 toolchain V3.0.2 (B-20250410) runtime: glibc 2.33 (`glibc`, `glibc-licenses`; `ldd` is LGPL-2.1+ by its header) and the GCC 14.1.1 libgcc_s, libstdc++ (+ its GPL-3.0+ GDB helper script), libatomic, libgomp (`gcc-runtime`, `gcc-runtime-exception`). libgfortran and libasan are no longer in the image (0.3.5) | LGPL-2.1-or-later; GPL-3.0-or-later WITH GCC-exception-3.1 | yes | texts shipped (0.3.5); **corresponding source: not established** - XuanTie publishes binaries only for V3.0.2 (the release notes need a sign-in), and the public fork commits the texts come from are not proven to be this build's source. No written offer is made (B9) |
| YOLOv8n model `yolov8n.kmodel`, installed by the Doors package for Vision up to 0.3.0 | Ultralytics weights AGPL-3.0; the SDK states no terms for the file | **no**, from 0.3.5 (refused by `pocketos.mk`, with the SDK's other YOLO kmodels) | **DO NOT REDISTRIBUTE** (MODEL_LICENSES.md; docs/LICENSING.md item 10) |
| Vendor demo models `face_detection_320.kmodel` (`face_detect`) and `test.kmodel` (`ai2d_kpu`) | none stated | **no**, from 0.3.5 (unused demos dropped, owner 2026-10-07) | see MODEL_LICENSES.md |

## 6. Build and host-only tools (not distributed)

| Component | Licence | Class |
| --- | --- | --- |
| Buildroot 2025.02.1 | GPL-2.0 | OK (build tool; not shipped beyond legal-info) |
| lv_font_conv 1.5.3 (generated `pos_font_*.c`) | MIT | OK |
| SDL2 (simulator only) | Zlib | OK |
| Python 3, Node 20 (host) | PSF, MIT | OK |

## 7. Third-party material in the repository's documents (not shipped)

| Path | What | Licence | Class |
| --- | --- | --- | --- |
| `docs/legal/licenses/**`, `docs/legal/*.csv` | Buildroot legal-info output | each package's own | OK (licence texts) |
| `docs/legal/fonts/IBMPlex-OFL-1.1.txt`, `docs/legal/fonts/Fraunces-OFL-1.1.txt`, `docs/legal/third-party/*` | licence texts | as named | OK |
| `docs/design/brand/doors-visual-pack-v1/originals/*/fonts/NimbusSans-Regular.otf` (2 copies, with `LICENSE.txt`) | URW base35 font, preview only | AGPL-3.0 with font exception (its LICENSE.txt) | SEPARATE LICENSE; excluded from the public-source candidate with the rest of `originals/` |
| `docs/design/PocketOS Design System.html` | bundled design page embedding React and IBM Plex WOFF2 subsets and a design-tool runtime | React MIT, Plex OFL-1.1; runtime unknown | **UNKNOWN - DO NOT REDISTRIBUTE** (B2); excluded from the public-source candidate |
| `docs/design/rift/support.js` | the design tool's runtime ("GENERATED from dc-runtime"), which the RIFT design document loads | none stated | **UNKNOWN - DO NOT REDISTRIBUTE** (B2); excluded from the public-source candidate. The rest of the RIFT package is the owner's (made with Claude) and Apache-2.0 |
| `docs/design/Repository connection and design directions.zip` (the identical `apps/fleet/` copy was removed 2026-10-02) | design-canvas export: React, the same runtime, AI-generated (OpenAI) reference images | React MIT; rest none stated | **UNKNOWN - DO NOT REDISTRIBUTE** (B2); excluded from the public-source candidate |
| `docs/design/brand/doors-threshold/**`, `doors-icon-extension/**`, `doors-visual-pack-v1/**` | the owner's artwork packages, made with ChatGPT (part AI-generated) | not third-party: Apache-2.0, except the brand assets, reserved (docs/licensing/BRAND.md) | **RESOLVED** (B1, docs/licensing/B1_ARTWORK.md); per-file classes in docs/licensing/asset-inventory.txt; the reference-only parts stay excluded |

## 8. Test data

All fixtures are synthesised by the tests (no binary fixture is tracked).
MeshCore's test key pair and vectors are MIT (§3); FIPS 180, RFC 4648 and RFC
6234 vectors are published test data. `docs/hardware/hwcheck-unitA/` holds
radio captures from unit A that include other people's over-the-air packets
(encrypted payloads, node names in some screenshots under
`docs/hardware/shots/`): not a licence question, but reviewed before the
repository is public (readiness audit §9).
