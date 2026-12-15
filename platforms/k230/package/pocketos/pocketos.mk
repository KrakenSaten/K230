################################################################################
#
# pocketos (Doors first-party userspace, synced from the Doors repository; the
# package keeps its PocketOS-era name, ADR-005 Phase 4)
#
# Two build steps: the GNU make tree (doors with its pos alias, radiod with the
# sx1262 backend, meshcored, pos-hwcheck, pos-supervise) and the CMake shell
# against the vendor LVGL package in staging.
#
# gatewayd, the Companion gateway, is built and installed here
# (ENABLE_GATEWAYD=1) since ADR-019 amendment 2. Installing it starts nothing:
# S70gatewayd ships disabled and Settings > Companion switches it on per unit.
#
# meshcored is built and installed here (ENABLE_MESHCORED=1) since its
# third-party notices landed (docs/LICENSING.md item 9). The MeshCore and
# Crypto sources it compiles are exported by apply_to_sdk.sh into
# third_party/, pin-checked. Installing it starts nothing: S65meshcored ships
# disabled and each unit switches it on in /etc/default/meshcored.
#
################################################################################

POCKETOS_VERSION = $(shell cat $(realpath $(TOPDIR))/package/pocketos/src/VERSION 2>/dev/null || echo unknown)
POCKETOS_SITE = $(realpath $(TOPDIR))/package/pocketos/src
POCKETOS_SITE_METHOD = local
# Doors' own code (PocketOS through v0.0.9) is Apache-2.0 (ADR-013): LICENSE
# and NOTICE. What the package contains from others is listed, and reproduced
# in full, in THIRD_PARTY_NOTICES.txt. legal-info collects all three (checked
# against pocketos.hash) and the image installs them in /usr/share/doors, with
# a link to the notices at the old /usr/share/pocketos path.
# REDISTRIBUTE stays NO, so legal-info does not export this package's source,
# until docs/licensing/APACHE_2_READINESS.md clears the source repository for
# publication: the owner has chosen the licence, not yet published anything.
POCKETOS_LICENSE = Apache-2.0 (Doors), MIT (RadioLib, ggwave, Reed-Solomon, MeshCore, Arduino Cryptography Library), Zlib (Ed25519, in MeshCore), BSD-2-Clause (Canaan K230 SDK code in pos-vision), Ooura FFT licence (ggwave FFT), OFL-1.1 (IBM Plex font bitmaps), Apache-2.0 (Vision R0 model weights)
POCKETOS_LICENSE_FILES = LICENSE NOTICE THIRD_PARTY_NOTICES.txt
POCKETOS_REDISTRIBUTE = NO
POCKETOS_INSTALL_TARGET = YES
# host-python3: the shell's CMake converts the PocketTimber sprites to LVGL
# image arrays at configure time (docs/design/timber-art/tools/png2lvgl.py,
# exported into the package by apply_to_sdk.sh). Buildroot's own python3 in
# $(HOST_DIR)/bin, first on the PATH of every package build, is the one it
# finds, so the image does not depend on the build host's python.
# alsa-lib: pos-wave, Wave's audio helper (docs/apps/WAVE.md), and pos-record,
# the Recorder's (docs/apps/RECORDER.md). It was already in the image
# (alsa-utils), so this adds a build dependency, not a package.
# jpeg: pos-camera, Camera's helper, writes photos as JPEG with libjpeg
# (docs/apps/CAMERA.md). Like alsa-lib it was already in the image (the vendor
# camera tools use it), so this adds a build dependency, not a package.
# libcurl: pos-zabbix, the Zabbix viewer's helper (docs/apps/ZABBIX.md, ADR-007
# ACCEPTED; the shell includes the app by default), reaches the server with libcurl and its OpenSSL backend. Like
# alsa-lib and jpeg it was already in the image (BR2_PACKAGE_LIBCURL, with the
# curl tool and ca-certificates), so this adds a build dependency, not a
# package.
# libpng: pos-browser, the Browser's helper (docs/apps/BROWSER.md, ADR-009
# accepted), decodes a page's PNG pictures with it, and its JPEG ones with the
# jpeg above; it fetches with the libcurl above. libpng was already in the
# image and its sysroot (with headers, for OpenCV; docs/hardware/
# CAMERA_PLATFORM_RESEARCH.md), so this adds a build dependency, not a
# package.
# libnncase, libmmz: pos-vision, the Vision app's helper (docs/apps/VISION.md),
# runs its detector on the KPU through the nncase 2.11 runtime and the AI2D
# engine (POCKETVISION_KPU=1), and the runtime's shared pool through libmmz.
# The pocketos package selects them (Config.in); up to 0.3.0 the vendor
# face_detect demo did. gsl-lite, which the nncase headers include, has no
# menu entry in the SDK and is built through the dependency list below. The
# runtime's Python wheel, which libnncase also unpacks into the target, is
# not used by anything and is removed (below). The detector model is not
# installed (below).
# ffmpeg: pos-mp3, the MP3 app's helper (docs/apps/MP3.md), decodes with
# libavformat, libavcodec, libswresample and libavutil (MP3_FFMPEG=1), and
# pos-video, the Video app's helper (docs/apps/VIDEO.md, ADR-012
# proposed), reads MP4 with libavformat, decodes H.264 on the K230's video
# processing unit through libavcodec's h264_v4l2m2m (the vendor's patched
# FFmpeg 4.4, package/ffmpeg in the SDK overlay), converts with libswscale
# and resamples the sound with libswresample (POCKETVIDEO_FFMPEG=1). FFmpeg
# 4.4.4 was already in the image and its sysroot, with every decoder
# (BR2_PACKAGE_OPENCV4_WITH_FFMPEG selects it; LGPL-2.1+, the build has
# --disable-gpl), so this adds a build
# dependency, not a package.
# pos-capture leaves root for this unprivileged identity once its capture is
# open and before it reads a frame (ADR-016 rule 17, amendment 2). The id is
# fixed because the helper uses it numerically and reads no account database.
define POCKETOS_USERS
	pos-capture 65532 pos-capture 65532 * - - - Doors packet capture helper
endef

# libpcap: pos-capture, PacketShark's capture helper (docs/apps/PACKETSHARK.md,
# ADR-016 accepted), captures live interfaces with it (PACKETSHARK_PCAP=1);
# the dependency was approved by the owner on 2026-11-16.
# libpcap 1.10.5 was already in the image and its sysroot (the toolbox's
# tcpdump selects it; BSD-3-Clause, docs/LICENSING.md), so this adds a build
# dependency, not a package. Dynamically linked; nothing compiled into Doors.
# openssl: gatewayd, the Companion gateway (docs/services/GATEWAYD.md, ADR-019
# accepted; in the image since ADR-019 amendment 2, installed with
# ENABLE_GATEWAYD=1 and disabled until a unit is switched on), terminates TLS
# 1.3 with libssl. OpenSSL 3.4.1 was already in the image (libcurl, sshd), so
# this adds a build dependency, not a package.
# libxcrypt: sysd's companion.set_password hashes the device password with it
# (SHA-512 crypt; ADR-019 amendment 2). libxcrypt 4.4.38 was already in the
# image - the image's sshd links it to check passwords - so this adds a build
# dependency, not a package.
# webp: pos-browser decodes WebP pictures with libwebp (ADR-009 Amendment 3,
# accepted 2026-12-08). libwebp 1.5.0 was already in the image
# (BR2_PACKAGE_WEBP=y), so this adds a build dependency, not a package.
POCKETOS_DEPENDENCIES = cjson libgpiod2 lvgl libdrm libevdev alsa-lib jpeg libcurl libpng webp libnncase libmmz gsl-lite ffmpeg libpcap openssl libxcrypt host-cmake host-python3

POCKETOS_SHELL_BUILD_DIR = $(@D)/ui/shell/build-k230

define POCKETOS_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) $(TARGET_CONFIGURE_OPTS) ENABLE_SX1262=1 POCKETCAM_JPEG=1 ZABBIX_CURL=1 BROWSER_CURL=1 BROWSER_IMAGES=1 BROWSER_WEBP=1 POCKETVISION_KPU=1 MP3_FFMPEG=1 POCKETVIDEO_FFMPEG=1 PACKETSHARK_PCAP=1 ENABLE_GATEWAYD=1 ENABLE_MESHCORED=1 -C $(@D) all
	mkdir -p $(POCKETOS_SHELL_BUILD_DIR)
	cd $(POCKETOS_SHELL_BUILD_DIR) && $(TARGET_MAKE_ENV) $(BR2_CMAKE) $(@D)/ui/shell \
		-DCMAKE_TOOLCHAIN_FILE=$(HOST_DIR)/share/buildroot/toolchainfile.cmake \
		-DCMAKE_BUILD_TYPE=Release \
		-DPOCKETOS_DISPLAY=drm -DPOCKETOS_LVGL_MODE=sysroot
	$(TARGET_MAKE_ENV) $(MAKE) -C $(POCKETOS_SHELL_BUILD_DIR)
endef

# The shell ships as doors-shell (ADR-005 Phase 3). The build artefact keeps
# its CMake name - that is internal - and the identity is the installed path,
# the init script and the supervisor's name. The two removals are what keeps a
# rebuilt target tree from carrying both services at once: Buildroot never
# deletes from $(TARGET_DIR) on its own, so a tree that once held the
# PocketOS-era shell would otherwise still hold it, and the rootfs gate in
# build_image.sh would refuse the image (correctly, but late).
#
# The UMSHNO mesh engine (ADR-020), when apply_to_sdk.sh was given a
# cross-built umshnod (POCKETOS_UMSHNOD_BIN): the binary and its init script
# go in together or not at all, and a target tree from an earlier build loses
# both first, so an image never carries one without the other
# (tools/release/check_rootfs.sh).
#
# Vision's detector (docs/apps/VISION.md "The model", MODEL_LICENSES.md).
# From 0.3.6 the image carries DOORS' own R0 detector, an experimental beta
# trained by the project (YOLOX-Tiny 416, six classes), as
# /usr/share/doors/vision/det-r0-traffic6-yolox-tiny-416.kmodel. The file is
# not in git: apply_to_sdk.sh stages it into models/vision/ after checking it
# against tools/vision/r0-model.sha256, and the install checks it again.
# Vision selects it on a fresh installation. pos-vision's own default,
# yolov8n.kmodel, is still not shipped: images up to 0.3.0 carried the pinned
# SDK's copy, a compiled Ultralytics YOLOv8n (AGPL-3.0), for internal use, so
# DeskBuddy and `pos-vision` without --model find no detector unless one is
# installed by hand. Buildroot never deletes from $(TARGET_DIR), so the
# install removes the copies an earlier build put there, and a final check
# over the whole target refuses any of the SDK's Ultralytics YOLO kmodels - by
# name, and by the hashes in tools/vision/refused-models.sha256 whatever the
# file is called, which also name the upstream YOLOX-Tiny the bench A/B used -
# and the vendor yolo demo package, which would install them.
ifeq ($(BR2_PACKAGE_YOLO),y)
$(error pocketos: BR2_PACKAGE_YOLO installs Ultralytics YOLO models (AGPL-3.0), which no Doors image ships (docs/apps/VISION.md, "The model"))
endif

define POCKETOS_INSTALL_TARGET_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) $(TARGET_CONFIGURE_OPTS) ENABLE_SX1262=1 POCKETCAM_JPEG=1 ZABBIX_CURL=1 BROWSER_CURL=1 BROWSER_IMAGES=1 BROWSER_WEBP=1 POCKETVISION_KPU=1 MP3_FFMPEG=1 POCKETVIDEO_FFMPEG=1 PACKETSHARK_PCAP=1 ENABLE_GATEWAYD=1 ENABLE_MESHCORED=1 -C $(@D) DESTDIR=$(TARGET_DIR) PREFIX=/usr install
	$(INSTALL) -D -m 0755 $(POCKETOS_SHELL_BUILD_DIR)/pocketos-shell $(TARGET_DIR)/usr/bin/doors-shell
	rm -f $(TARGET_DIR)/usr/bin/pocketos-shell
	rm -f $(TARGET_DIR)/etc/init.d/S90pocketos-shell
	rm -f $(TARGET_DIR)/usr/share/doors/vision/yolov8n.kmodel
	rm -f $(TARGET_DIR)/usr/share/doors/vision/det-r0-traffic6-yolox-tiny-416.kmodel
	if [ -f $(@D)/models/vision/det-r0-traffic6-yolox-tiny-416.kmodel ]; then \
		(cd $(@D)/models/vision && sha256sum -c --strict --quiet $(@D)/tools/vision/r0-model.sha256) && \
		$(INSTALL) -D -m 0644 $(@D)/models/vision/det-r0-traffic6-yolox-tiny-416.kmodel \
			$(TARGET_DIR)/usr/share/doors/vision/det-r0-traffic6-yolox-tiny-416.kmodel; \
	fi
	rmdir $(TARGET_DIR)/usr/share/doors/vision 2>/dev/null || true
	rm -f $(TARGET_DIR)/usr/sbin/umshnod $(TARGET_DIR)/etc/init.d/S66umshnod
	if [ -x $(@D)/prebuilt/umshnod/umshnod ]; then \
		$(INSTALL) -D -m 0755 $(@D)/prebuilt/umshnod/umshnod $(TARGET_DIR)/usr/sbin/umshnod && \
		$(INSTALL) -D -m 0755 $(@D)/services/umshnod/S66umshnod $(TARGET_DIR)/etc/init.d/S66umshnod; \
	fi
endef

# After every package has installed: no refused model anywhere in the target.
define POCKETOS_REFUSE_DETECTOR_MODELS
	refused=$$(find $(TARGET_DIR) -type f -iname 'yolo*.kmodel' 2>/dev/null); \
	for f in $$(find $(TARGET_DIR) -type f -iname '*.kmodel' 2>/dev/null); do \
		h=$$(sha256sum "$$f" | cut -c1-64); \
		grep -q "^$$h " $(POCKETOS_DIR)/tools/vision/refused-models.sha256 && refused="$$refused $$f"; \
	done; \
	if [ -n "$$refused" ]; then \
		echo "pocketos: refused Vision model(s) in the target:$$refused (docs/apps/VISION.md, The model)" >&2; \
		exit 1; \
	fi
endef
POCKETOS_TARGET_FINALIZE_HOOKS += POCKETOS_REFUSE_DETECTOR_MODELS

# Packages the Doors fragment turns off (configs/k230_pocketos.fragment): a
# target tree that once had them keeps their files, as Buildroot never
# deletes from $(TARGET_DIR). Buildroot's own record of what each package
# installed (packages-file-list.txt) names them; the shared module indexes
# (modules.*) are left alone, and the kernel's depmod hook, which runs after
# this one (linux/linux.mk is included after the packages), rebuilds them
# without the removed modules. A fresh build has nothing to remove.
POCKETOS_DROPPED_PACKAGES = rtl8723ds:$(BR2_PACKAGE_RTL8723DS) rtl8723ds-bt:$(BR2_PACKAGE_RTL8723DS_BT) aic8800:$(BR2_PACKAGE_AIC8800) \
	face_detect:$(BR2_PACKAGE_FACE_DETECT) ai2d_kpu:$(BR2_PACKAGE_AI2D_KPU)
define POCKETOS_REMOVE_DROPPED_PACKAGES
	for e in $(POCKETOS_DROPPED_PACKAGES); do \
		p=$${e%%:*}; [ "$${e#*:}" = y ] && continue; \
		grep "^$$p,\./" $(BUILD_DIR)/packages-file-list.txt 2>/dev/null | cut -d, -f2- | \
			grep -v -E '/lib/modules/[^/]+/modules\.[a-z.]+$$' | \
			while IFS= read -r f; do rm -f "$(TARGET_DIR)/$$f"; done; \
	done; \
	for d in lib/firmware/aic8800 lib/firmware/aic8800D80 lib/firmware/aic8800D80X2 lib/firmware/aic8800DC \
		lib/firmware/rtlbt lib/firmware/rtl_bt root/app/face_detect root/app/ai2d_kpu; do \
		rmdir "$(TARGET_DIR)/$$d" 2>/dev/null || true; done; \
	find $(TARGET_DIR)/lib/modules -type d -empty -delete 2>/dev/null || true
endef
POCKETOS_TARGET_FINALIZE_HOOKS += POCKETOS_REMOVE_DROPPED_PACKAGES

# libnncase (kept: pos-vision links its runtime statically) also unpacks the
# runtime's Python wheel, nncaseruntime_k230, into site-packages whenever
# Python is in the image. Nothing in the image imports it, and its K230
# modules state no licence (docs/licensing/APACHE_2_READINESS.md B5), so it
# is removed after every build; nothing installs it again later.
define POCKETOS_REMOVE_NNCASE_WHEEL
	rm -rf $(TARGET_DIR)/usr/lib/python$(PYTHON3_VERSION_MAJOR)/site-packages/nncaseruntime \
		$(TARGET_DIR)/usr/lib/python$(PYTHON3_VERSION_MAJOR)/site-packages/nncaseruntime_k230-*.dist-info
endef
POCKETOS_TARGET_FINALIZE_HOOKS += POCKETOS_REMOVE_NNCASE_WHEEL

# The toolchain's Fortran runtime. Fortran has to stay selected, because the
# external toolchain ships it and Buildroot refuses one that has a language
# the configuration does not select (k230_pocketos.fragment), so
# toolchain-external copies libgfortran into the target. Nothing in the image
# links it (owner's decision, 2026-10-07), so it is removed after every build.
define POCKETOS_REMOVE_TOOLCHAIN_FORTRAN
	rm -f $(TARGET_DIR)/lib/libgfortran.so* $(TARGET_DIR)/usr/lib/libgfortran.so*
endef
POCKETOS_TARGET_FINALIZE_HOOKS += POCKETOS_REMOVE_TOOLCHAIN_FORTRAN

$(eval $(generic-package))
