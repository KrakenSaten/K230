# PocketOS first-party build. Called by the Buildroot package (platforms/k230)
# with CC/CXX/CFLAGS/LDFLAGS set for the target, or natively for host tests.
#
# ENABLE_SX1262=1 compiles the real radio backend (C++, RadioLib, libgpiod v2).
# RADIOLIB_DIR points at RadioLib's src/ (vendor/RadioLib/src by default, or
# third_party/RadioLib/src when synced into the Buildroot package).
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
PREFIX  ?= /usr
DESTDIR ?=
CC      ?= cc
CXX     ?= c++
CFLAGS  ?= -O2
CXXFLAGS ?= $(CFLAGS)
LDLIBS  += -lcjson -lm
ENABLE_SX1262 ?= 0
RADIOLIB_DIR ?= $(if $(wildcard third_party/RadioLib/src),third_party/RadioLib/src,vendor/RadioLib/src)
# ggwave (MIT, the acoustic modem compiled into pos-wave): vendor/ggwave at the
# commit in platforms/k230/vendor_ggwave_commit.txt, or third_party/ggwave when
# synced into the Buildroot package. Unlike RadioLib it is always built.
GGWAVE_DIR ?= $(if $(wildcard third_party/ggwave/src/ggwave.cpp),third_party/ggwave,vendor/ggwave)
POCKETOS_VERSION := $(shell cat VERSION)
# Build identity. In the Buildroot package the source tree has no git history,
# so apply_to_sdk.sh writes BUILD_ID beside VERSION when it exports the tree;
# in a working checkout it comes from git. A build that has neither says so.
POCKETOS_BUILD_ID := $(shell cat BUILD_ID 2>/dev/null || git rev-parse --short HEAD 2>/dev/null || echo unknown)
COMMON_FLAGS := -Wall -Wextra -Icore -DPOCKETOS_VERSION=\"$(POCKETOS_VERSION)\" \
                -DPOCKETOS_BUILD_ID=\"$(POCKETOS_BUILD_ID)\"
# The identity as a file, because a -D is invisible to make: an object built
# at one commit kept that commit's identity for as long as its source was
# untouched, and a `make` after a commit produced binaries reporting the
# build before it. The stamp is written here, at parse time, so it exists
# before the first compile, and replaced only when the identity actually
# changes, so an unchanged identity still rebuilds nothing.
POCKETOS_BUILD_STAMP := .build-identity
$(shell printf '%s %s\n' '$(POCKETOS_VERSION)' '$(POCKETOS_BUILD_ID)' > $(POCKETOS_BUILD_STAMP).tmp; \
        cmp -s $(POCKETOS_BUILD_STAMP).tmp $(POCKETOS_BUILD_STAMP) \
          && rm -f $(POCKETOS_BUILD_STAMP).tmp \
          || mv -f $(POCKETOS_BUILD_STAMP).tmp $(POCKETOS_BUILD_STAMP))
# Compiler-generated header dependencies (.d next to each .o) so a changed
# header rebuilds every object that includes it (PocketFleet finding 1).
DEPFLAGS := -MMD -MP
ALL_CFLAGS := $(CFLAGS) -std=gnu11 $(COMMON_FLAGS) $(DEPFLAGS)
ALL_CXXFLAGS := $(CXXFLAGS) -std=gnu++17 $(COMMON_FLAGS) -Iservices/radiod -I$(RADIOLIB_DIR) -DRADIOLIB_LOW_LEVEL=1 $(DEPFLAGS)

PATHS_OBJS  := core/pocketpaths.o
IPC_OBJS    := core/pocketipc/pocketipc.o
LOG_OBJS    := core/pocketlog/pocketlog.o
SYS_OBJS    := core/pocketsys.o core/battery_report.o
POS_OBJS    := tools/pos/pos.o tools/pos/pos_radio.o tools/pos/pos_logs.o tools/pos/pos_app.o tools/pos/pos_system.o \
               tools/pos/pos_wifi.o tools/pos/pos_live.o $(IPC_OBJS) $(PATHS_OBJS)
# The transmit state machine, the lease and the two clocks are their own
# objects so tests/radiod_tx_test.c can link them without main.c.
RADIOD_CORE_OBJS := services/radiod/tx.o services/radiod/lease.o \
                    services/radiod/radio_time.o services/radiod/backend_mock.o \
                    services/radiod/airtime.o
RADIOD_OBJS := services/radiod/main.o services/radiod/rf_state.o $(RADIOD_CORE_OBJS) $(IPC_OBJS) core/pocketipc/server.o $(LOG_OBJS) $(PATHS_OBJS)
# Everything sysd is except the power actions and companion.* (ADR-019
# amendment 2), which exist twice: once as
# shipped and once with the test hook (see tests/sysd-testhooks below).
SYSD_BASE_OBJS := services/sysd/main.o services/sysd/sysd_services.o services/sysd/sysd_logs.o services/sysd/sysd_storage.o services/sysd/sysd_expand.o services/sysd/sysd_radio.o services/sysd/sysd_mesh.o services/gatewayd/gw_gate.o $(SYS_OBJS) $(IPC_OBJS) core/pocketipc/server.o $(LOG_OBJS) $(PATHS_OBJS)
SYSD_OBJS   := $(SYSD_BASE_OBJS) services/sysd/sysd_power.o services/sysd/sysd_companion.o
# companion.set_password hashes with libxcrypt, the library the image's sshd
# already links (ADR-019 amendment 2): a build dependency, not a package.
SYSD_LIBS := -lcrypt
# netd: wifi.* (docs/api/network.md). As with sysd, the one object that touches
# the machine (netd_sys) exists twice: as shipped, and with the test hooks
# tests/netd_test.sh needs to run it against a fake supplicant.
NETD_WIFI_OBJS := services/netd/wifi_parse.o services/netd/wifi_store.o services/netd/wpa_ctrl.o
NETD_BASE_OBJS := services/netd/main.o services/netd/wifi_mgr.o $(NETD_WIFI_OBJS) $(IPC_OBJS) \
                  core/pocketipc/server.o $(LOG_OBJS) $(PATHS_OBJS)
NETD_OBJS   := $(NETD_BASE_OBJS) services/netd/netd_sys.o

RADIOLIB_SRCS := $(RADIOLIB_DIR)/Hal.cpp $(RADIOLIB_DIR)/Module.cpp \
                 $(wildcard $(RADIOLIB_DIR)/modules/SX126x/*.cpp) \
                 $(RADIOLIB_DIR)/protocols/PhysicalLayer/PhysicalLayer.cpp \
                 $(wildcard $(RADIOLIB_DIR)/utils/*.cpp)
SX1262_OBJS := services/radiod/hal_linux.o services/radiod/backend_sx1262.o $(RADIOLIB_SRCS:.cpp=.o)

ifeq ($(ENABLE_SX1262),1)
RADIOD_OBJS += $(SX1262_OBJS)
RADIOD_LINK := $(CXX)
RADIOD_LIBS := $(LDLIBS) -lgpiod
ALL_CFLAGS += -DPOCKETOS_HAVE_SX1262
ALL_CXXFLAGS += -DPOCKETOS_HAVE_SX1262
else
RADIOD_LINK := $(CC)
RADIOD_LIBS := $(LDLIBS)
endif

# ---- meshcored: the MeshCore protocol service ----------------------------
#
# ENABLE_MESHCORED=1 builds and installs it, the way ENABLE_SX1262=1 adds the
# real radio backend. The image package turns it on (pocketos.mk), so every
# image carries meshcored and its init script, disabled per unit. An ordinary
# host build - `make all`, `make test` - leaves it off.
#
# The reason is a prerequisite, not a doubt about the service: meshcored
# links protocols/meshcore, which needs two upstream checkouts an ordinary
# Doors build does not have (vendor/RIFT and vendor/Crypto, the same two
# tools/meshcore-frame needs). apply_to_sdk.sh exports them, pin-checked, into
# the package's third_party/, which the two variables below prefer. See
# docs/services/MESHCORED.md for what enabling it means on hardware.
ENABLE_MESHCORED ?= 0
AR ?= ar

MESHCORE_DIR := protocols/meshcore
MESHCORE_LIB := $(MESHCORE_DIR)/libmeshcore.a
MESHCORE_RIFT_DIR ?= $(if $(wildcard third_party/RIFT/src),third_party/RIFT,vendor/RIFT)
MESHCORE_CRYPTO_REPO ?= $(if $(wildcard third_party/Crypto/libraries/Crypto),third_party/Crypto,vendor/Crypto)
# The vendored trees are reached with -isystem, as protocols/meshcore reaches
# them: they are third-party code compiled as their authors wrote it, and
# without it every translation unit here would repeat their warnings.
MESHCORE_INCLUDES := -I$(MESHCORE_DIR)/port -I$(MESHCORE_DIR)/compat \
                     -isystem $(MESHCORE_RIFT_DIR)/src \
                     -isystem $(MESHCORE_RIFT_DIR)/lib/ed25519 \
                     -isystem $(MESHCORE_CRYPTO_REPO)/libraries/Crypto
MESHCORE_DEFINES := -DMESHCORE_RIFT_COMMIT=\"$(shell tr -d ' \t\r\n' < $(MESHCORE_DIR)/vendor_rift_commit.txt 2>/dev/null)\" \
                    -DMESHCORE_CRYPTO_COMMIT=\"$(shell tr -d ' \t\r\n' < $(MESHCORE_DIR)/vendor_crypto_commit.txt 2>/dev/null)\"
# The two trees, named once, as absolute paths, and forwarded to every build
# that touches them. This is not tidiness: meshcored's own objects reach the
# MeshCore headers with -isystem from the variables above, and
# libmeshcore.a is built by a sub-make that had defaults of its own. Left
# unforwarded, `make MESHCORE_RIFT_DIR=<somewhere-else>` compiled our
# translation units against one checkout and linked them against a library
# built from another - one binary, two revisions of the wire format, and
# nothing to say so. The pin check runs in the sub-make, so it would have
# validated the tree that was NOT supplying the headers.
MESHCORE_TREES := RIFT_DIR="$(abspath $(MESHCORE_RIFT_DIR))" \
                  CRYPTO_REPO="$(abspath $(MESHCORE_CRYPTO_REPO))"
# -MD, not -MMD: every vendored MeshCore and Crypto header is a system header
# to this build because -isystem is how they are reached, and -MMD would
# leave them out of the dependency files. Same reason, same fix, as
# protocols/meshcore/Makefile.
MESHCORED_CXXFLAGS := $(CXXFLAGS) -std=gnu++17 $(COMMON_FLAGS) -Iservices/meshcored \
                      -Iservices/radiod $(MESHCORE_INCLUDES) $(MESHCORE_DEFINES) -MD -MP
MESHCORED_C_OBJS := services/meshcored/main.o services/meshcored/api.o \
                    services/meshcored/radio_link.o services/meshcored/tx_map.o \
                    services/meshcored/mcd_util.o services/meshcored/api_remote.o
MESHCORED_CXX_OBJS := services/meshcored/mesh_runtime.o services/meshcored/mesh_store.o \
                      services/meshcored/mesh_remote.o services/meshcored/mesh_rxlog.o
# radiod's airtime formula, linked rather than copied: the time-on-air the
# protocol core budgets with has to be the one the radio will really take.
MESHCORED_OBJS := $(MESHCORED_C_OBJS) $(MESHCORED_CXX_OBJS) services/radiod/airtime.o \
                  $(IPC_OBJS) core/pocketipc/server.o $(LOG_OBJS) $(PATHS_OBJS)

# ---- the shipping gate ----------------------------------------------------
#
# meshcored may be BUILT and TESTED with ENABLE_MESHCORED=1 at any time.
# Installing it puts MeshCore, orlp's ed25519 and rweather's Crypto into
# something distributable, so it may travel only while the notices carry an
# entry for each of the three. They have since 2026-09-22 (docs/LICENSING.md
# item 9), which is what lets the image package install it; the check stays,
# so an entry removed later stops the install again.
#
# The check is on the notices themselves rather than on a flag somebody could
# also set, so it answers the real question - do the notices cover what this
# binary contains - and it stops demanding anything the moment they do. It is
# a prerequisite of `install`, not a line inside it: under `make -j` a
# prerequisite completes before the recipe starts, so nothing is installed
# before the refusal.
MESHCORE_NOTICE_IDS := meshcore ed25519 arduinolibs-crypto
MESHCORE_NOTICES_OK := $(shell ok=1; for i in $(MESHCORE_NOTICE_IDS); do \
        grep -q "^$$i *|" third_party/notices/SOURCES 2>/dev/null || ok=0; done; echo $$ok)

.PHONY: meshcored-shipping-check
meshcored-shipping-check:
ifeq ($(ENABLE_MESHCORED),1)
	@if [ "$(MESHCORE_NOTICES_OK)" != "1" ]; then \
	    echo "ERROR: ENABLE_MESHCORED=1 would install meshcored, and meshcored contains" >&2; \
	    echo "       MeshCore, orlp's ed25519 and rweather's Crypto. The third-party" >&2; \
	    echo "       notices carry no entry for them, so this would distribute other" >&2; \
	    echo "       people's work with nothing said about it." >&2; \
	    echo "       Missing notices entries:" >&2; \
	    for i in $(MESHCORE_NOTICE_IDS); do \
	        grep -q "^$$i *|" third_party/notices/SOURCES 2>/dev/null || echo "         $$i" >&2; \
	    done; \
	    echo "       Building and testing meshcored is unaffected:" >&2; \
	    echo "         make ENABLE_MESHCORED=1 meshcored   and   make meshcored-test" >&2; \
	    echo "       See docs/LICENSING.md open item 9 and docs/services/MESHCORED.md." >&2; \
	    echo "       There is deliberately no override: this is a licensing decision," >&2; \
	    echo "       not a build preference." >&2; \
	    exit 1; \
	fi
	@echo "meshcored: the notices cover what it contains; installing it is allowed"
endif

BINS := tools/audio-effects/pos-audio-effects tools/pos/pos services/radiod/radiod services/sysd/sysd services/netd/netd tools/hwcheck/pos-spixfer \
        tools/wave/pos-wave tools/camera/pos-camera tools/zabbix/pos-zabbix tools/capture/pos-capture tools/browser/pos-browser \
        tools/recorder/pos-record tools/drmtest/pos-drmtest tools/vision/pos-vision tools/mp3/pos-mp3 tools/video/pos-video
ifeq ($(ENABLE_MESHCORED),1)
BINS += services/meshcored/meshcored
endif

all: $(BINS)
# gatewayd with ENABLE_GATEWAYD=1, as the image builds it (ADR-019 amendment
# 2): its own -Werror recipe below, by name, so it is built here too.
ifeq ($(ENABLE_GATEWAYD),1)
all: gatewayd
endif

tools/pos/pos: $(POS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# pos-hwcheck's SPI transport: one CS-framed SPI_IOC_MESSAGE per command,
# the transaction radiod's HAL performs (no libraries).
tools/hwcheck/pos-spixfer: tools/hwcheck/spixfer.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# pos-drmtest: the DRM/KMS diagnostic for display bring-up (HDMI_GATE.md).
# Kernel DRM ioctls only, no libdrm, so the host builds it too; the logic
# (clock quantisation, EDID, mode choice, pattern) is tested natively.
DRMTEST_OBJS := tools/drmtest/drmtest_logic.o
tools/drmtest/pos-drmtest: tools/drmtest/pos_drmtest.o $(DRMTEST_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/drmtest_test.o: tests/drmtest_test.c
	$(CC) $(ALL_CFLAGS) -Itools/drmtest -c -o $@ $<

tests/drmtest_test: tests/drmtest_test.o $(DRMTEST_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

services/radiod/radiod: $(RADIOD_OBJS)
	$(RADIOD_LINK) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(RADIOD_LIBS)

# sysd: system.* from core/pocketsys (docs/api/system.md). C, cJSON, and
# libxcrypt for companion.set_password.
services/sysd/sysd: $(SYSD_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS) $(SYSD_LIBS)

services/netd/netd: $(NETD_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# meshcored: mesh.* over pocketipc on top of radiod's radio.* (docs/api/mesh.md).
# The C half speaks JSON and knows no MeshCore; the two C++ objects are the
# protocol runtime and its persistence and know no JSON. Its own pattern rule,
# so the vendored include paths stay off every other object in the tree.
.PHONY: meshcore-lib
meshcore-lib:
	$(MAKE) -C $(MESHCORE_DIR) CC="$(CC)" CXX="$(CXX)" AR="$(AR)" CXXFLAGS="$(CXXFLAGS)" \
	        $(MESHCORE_TREES)

services/meshcored/%.o: services/meshcored/%.cpp
	$(CXX) $(MESHCORED_CXXFLAGS) -c -o $@ $<

$(MESHCORED_C_OBJS): ALL_CFLAGS += -Iservices/meshcored

services/meshcored/meshcored: meshcore-lib $(MESHCORED_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(MESHCORED_OBJS) $(MESHCORE_LIB) $(LDFLAGS) $(LDLIBS)

# A netd whose paths can be pointed at a test tree and a fake wpa_supplicant
# (services/netd/netd_sys.h). Only this object carries the hooks; the shipped
# services/netd/netd does not contain the variable names, which the test checks.
tests/netd_sys_hooks.o: services/netd/netd_sys.c services/netd/netd_sys.h
	$(CC) $(ALL_CFLAGS) -DNETD_TEST_HOOKS=1 -c -o $@ $<

tests/netd-testhooks: $(NETD_BASE_OBJS) tests/netd_sys_hooks.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# A stand-in for wpa_supplicant's control interface, driven by a scenario
# file (tests/fake_wpa_supplicant.c). Test helper, never installed.
tests/fake_wpa_supplicant: tests/fake_wpa_supplicant.o services/netd/wifi_parse.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/fake_wpa_supplicant.o tests/wifi_parse_test.o tests/wifi_store_test.o: ALL_CFLAGS += -Iservices/netd

tests/wifi_parse_test: tests/wifi_parse_test.o services/netd/wifi_parse.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/wifi_store_test: tests/wifi_store_test.o services/netd/wifi_store.o services/netd/wifi_parse.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The fake root ($POCKETSYS_ROOT) is a test-only build option, so it gets its
# own object: this one honours the variable, the core/pocketsys.o that goes
# into sysd does not and cannot be pointed at a fake /proc by its environment.
tests/pocketsys_hooks.o: core/pocketsys.c
	$(CC) $(ALL_CFLAGS) -DPOCKETSYS_TEST_HOOKS=1 -c -o $@ $<

tests/pocketsys_test: tests/pocketsys_test.o tests/pocketsys_hooks.o core/battery_report.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# The supervised-service table lives in sysd, not in core: it reads
# pos-supervise's state file (docs/api/system.md, services).
tests/sysd_services_test.o: tests/sysd_services_test.c services/sysd/sysd_services.h
	$(CC) $(ALL_CFLAGS) -Iservices/sysd -c -o $@ $<

tests/sysd_services_test: tests/sysd_services_test.o services/sysd/sysd_services.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# system.logs and system.crashes: the bounded log and crash-report reader,
# against a temporary log directory.
tests/sysd_logs_test.o: tests/sysd_logs_test.c services/sysd/sysd_logs.h
	$(CC) $(ALL_CFLAGS) -Iservices/sysd -c -o $@ $<

tests/sysd_logs_test: tests/sysd_logs_test.o services/sysd/sysd_logs.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# storage.status and storage.eject: the USB drive's state machine, against a
# temporary /sys/block, /dev and /proc/mounts, with mount and umount recorded
# rather than done (docs/api/system.md, Storage).
tests/sysd_storage_test.o: tests/sysd_storage_test.c services/sysd/sysd_storage.h
	$(CC) $(ALL_CFLAGS) -Iservices/sysd -c -o $@ $<

tests/sysd_storage_test: tests/sysd_storage_test.o services/sysd/sysd_storage.o $(LOG_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# storage.expand: the microSD card's layout read from a temporary
# /sys/class/block, MBR and superblock, and the job with parted, partprobe
# and resize2fs recorded rather than run (docs/api/system.md, Storage).
tests/sysd_expand_test.o: tests/sysd_expand_test.c services/sysd/sysd_expand.h
	$(CC) $(ALL_CFLAGS) -Iservices/sysd -c -o $@ $<

tests/sysd_expand_test: tests/sysd_expand_test.o services/sysd/sysd_expand.o $(LOG_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# radio_setup: the files, the order, the antenna answer and the restore on
# every failure, with the init scripts and the services faked (0.3.5).
tests/sysd_radio_test.o: tests/sysd_radio_test.c services/sysd/sysd_radio.h
	$(CC) $(ALL_CFLAGS) -Iservices/sysd -c -o $@ $<

tests/sysd_radio_test: tests/sysd_radio_test.o services/sysd/sysd_radio.o $(IPC_OBJS) $(LOG_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# mesh_engine: MeshCore or UMSHNO (ADR-020) - the order, UMSHNO's quiesce
# before anything changes, the proof that the new engine holds the radio,
# and the old engine back on every failure; scripts and services faked.
tests/sysd_mesh_test.o: tests/sysd_mesh_test.c services/sysd/sysd_mesh.h services/sysd/sysd_radio.h
	$(CC) $(ALL_CFLAGS) -Iservices/sysd -c -o $@ $<

tests/sysd_mesh_test: tests/sysd_mesh_test.o services/sysd/sysd_mesh.o services/sysd/sysd_radio.o $(IPC_OBJS) $(LOG_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# A sysd whose power actions can be pointed at a recorder instead of
# /sbin/reboot, so tests/sysd_test.sh can watch an action run without
# restarting the build host. Only this object is compiled with the hook; the
# shipped services/sysd/sysd links the plain one and does not contain the
# variable names at all, which the test checks.
tests/sysd_power_hooks.o: services/sysd/sysd_power.c services/sysd/sysd_power.h
	$(CC) $(ALL_CFLAGS) -Iservices/sysd -DSYSD_TEST_HOOKS=1 -c -o $@ $<

# companion.*: the same, with every path under $SYSD_TEST_COMPANION_ROOT
# when that is set (tests/companion_settings_integration_test.py). The shipped
# sysd does not contain the variable's name (tests/sysd_companion_lint.sh).
tests/sysd_companion_hooks.o: services/sysd/sysd_companion.c services/sysd/sysd_companion.h
	$(CC) $(ALL_CFLAGS) -Iservices/sysd -DSYSD_TEST_HOOKS=1 -c -o $@ $<

tests/sysd-testhooks: $(SYSD_BASE_OBJS) tests/sysd_power_hooks.o tests/sysd_companion_hooks.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS) $(SYSD_LIBS)

# companion.*: SSH judged and hardened, the password checked, hashed and
# written into a shadow file, the gateway's switch, every refusal, with the
# init scripts, sshd and gatewayd faked; the jobs run in real children
# (ADR-019 amendment 2).
tests/sysd_companion_test.o: tests/sysd_companion_test.c services/sysd/sysd_companion.h
	$(CC) $(ALL_CFLAGS) -Iservices/sysd -c -o $@ $<

tests/sysd_companion_test: tests/sysd_companion_test.o services/sysd/sysd_companion.o services/sysd/sysd_radio.o services/gatewayd/gw_gate.o $(IPC_OBJS) $(LOG_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS) $(SYSD_LIBS)

%.o: %.c
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

%.o: %.cpp
	$(CXX) $(ALL_CXXFLAGS) -c -o $@ $<

# The objects that compile the identity in, named so make rebuilds exactly
# those when it changes. VERSION is in the stamp too, so this replaces the
# lone `tools/pos/pos.o: VERSION` that used to cover one of the three.
# tests/build_deps_test.sh fails if a source names the macros and its object
# is missing here.
# pos-zabbix's transport names POCKETOS_VERSION in its User-Agent; it is one
# source built under two names (ZABBIX_CURL), so both are listed.
# pos-browser's fetcher does the same (BROWSER_CURL).
# pocketcam_exif writes POCKETOS_VERSION into each photo's EXIF Software tag
# and PPM comment.
# pos-browser's tile fetcher names POCKETOS_VERSION in its User-Agent too.
# apps/system/system_app.c and tests/system_app_test.c name the macros as
# well, but ui/shell (CMake) builds them, which sets the identity when it
# configures; they are not make's objects and are not listed.
POCKETOS_ID_OBJS := core/pocketlog/pocketlog.o tools/pos/pos.o tests/pocketlog_test.o \
                    core/zabbix/zbx_http_curl.o core/zabbix/zbx_http_none.o \
                    core/web/web_fetch_curl.o core/web/web_fetch_none.o \
                    core/pocketcam/pocketcam_exif.o tools/browser/pos_browser_tiles.o \n                    tools/capture/pos_capture.o
$(POCKETOS_ID_OBJS): $(POCKETOS_BUILD_STAMP)

# Compile-only check of the sx1262 backend on a host without libgpiod v2
# (GPIOD_INCLUDE points at vendor/libgpiod/include).
sx1262-objs: ALL_CXXFLAGS += -DPOCKETOS_HAVE_SX1262 $(if $(GPIOD_INCLUDE),-I$(GPIOD_INCLUDE),)
sx1262-objs: $(SX1262_OBJS)

tests/airtime_test: tests/airtime_test.o services/radiod/airtime.o
	$(CC) $(ALL_CFLAGS) -Iservices/radiod -o $@ $^ $(LDFLAGS) -lm

tests/airtime_test.o: tests/airtime_test.c
	$(CC) $(ALL_CFLAGS) -Iservices/radiod -c -o $@ $<

# The stored radio choice and the backend it belongs to (radiod, 0.3.5).
tests/rf_state_test: tests/rf_state_test.c services/radiod/rf_state.c services/radiod/rf_state.h
	$(CC) $(ALL_CFLAGS) -o $@ tests/rf_state_test.c services/radiod/rf_state.c $(LDFLAGS)

# radiod's transmit state machine and lease against the mock backend, with no
# socket, no daemon and no poll loop around them.
tests/radiod_tx_test: tests/radiod_tx_test.o $(RADIOD_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -Iservices/radiod -o $@ $^ $(LDFLAGS) $(LDLIBS)

tests/radiod_tx_test.o: tests/radiod_tx_test.c
	$(CC) $(ALL_CFLAGS) -Iservices/radiod -c -o $@ $<

tests/pocketlog_test: tests/pocketlog_test.o $(LOG_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/pocketipc_test: tests/pocketipc_test.o $(IPC_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# Theme engine (pure C, no LVGL) and its test against docs/design/themes.json.
THEME_OBJS := ui/pocketui/pos_theme.o

# The generated table is committed; it is only regenerated where the design
# sources exist (they are not synced into the Buildroot package).
ui/pocketui/pos_theme_table.h: $(wildcard docs/design/themes.json) $(wildcard tools/design/gen_theme_table.py)
	$(if $(wildcard docs/design/themes.json),python3 tools/design/gen_theme_table.py docs/design/themes.json $@,@true)

ui/pocketui/pos_theme.o: ui/pocketui/pos_theme.c ui/pocketui/pos_theme.h ui/pocketui/pos_theme_table.h
	$(CC) $(ALL_CFLAGS) -Iui/pocketui -c -o $@ $<

tests/theme_test: tests/theme_test.o $(THEME_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

tests/theme_test.o: tests/theme_test.c ui/pocketui/pos_theme.h
	$(CC) $(ALL_CFLAGS) -Iui/pocketui -c -o $@ $<

# Text size (DS §46): the type scale and the selection, pure C.
tests/text_size_test: tests/text_size_test.o $(THEME_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

tests/text_size_test.o: tests/text_size_test.c ui/pocketui/pos_theme.h
	$(CC) $(ALL_CFLAGS) -Iui/pocketui -c -o $@ $<

# Shell settings store (pure C) and its test.
ui/shell/settings.o: ui/shell/settings.c ui/shell/settings.h core/pocketpaths.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/settings_test: tests/settings_test.o ui/shell/settings.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/settings_test.o: tests/settings_test.c ui/shell/settings.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

# Display brightness over the backlight class (pure C, sysfs root passed in),
# tested against a fake sysfs tree. The shell links the same source (CMake).
ui/shell/brightness.o: ui/shell/brightness.c ui/shell/brightness.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

# DOORS Controls' decisions (pure C): tile texts, the antenna question and
# the layout in both orientations. controls.c (LVGL) draws them.
ui/shell/controls_model.o: ui/shell/controls_model.c ui/shell/controls_model.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/controls_model_test.o: tests/controls_model_test.c ui/shell/controls_model.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/controls_model_test: tests/controls_model_test.o ui/shell/controls_model.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# System volume (pure C): the stored values, mute, the sound-card check and
# the round trip through the settings store.
ui/shell/volume.o: ui/shell/volume.c ui/shell/volume.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/volume_test.o: tests/volume_test.c ui/shell/volume.h ui/shell/settings.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/volume_test: tests/volume_test.o ui/shell/volume.o ui/shell/settings.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/brightness_test.o: tests/brightness_test.c ui/shell/brightness.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/brightness_test: tests/brightness_test.o ui/shell/brightness.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# Display geometry and safe area (pure C, no LVGL): the one mapping between
# panel and logical pixels, the inset transform and the touch calibration
# derived from it. The shell and the widgets link the same source (CMake).
ui/pocketui/pos_display.o: ui/pocketui/pos_display.c ui/pocketui/pos_display.h
	$(CC) $(ALL_CFLAGS) -Iui/pocketui -c -o $@ $<

tests/display_geometry_test.o: tests/display_geometry_test.c ui/pocketui/pos_display.h
	$(CC) $(ALL_CFLAGS) -Iui/pocketui -c -o $@ $<

tests/display_geometry_test: tests/display_geometry_test.o ui/pocketui/pos_display.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The rotation policy and the keyboard-presence state it reads (pure C),
# tested with the settings store they persist through. The shell links the
# same sources (CMake).
ORIENTATION_OBJS := ui/shell/orientation.o ui/shell/kbd_presence.o ui/pocketui/pos_display.o

ui/shell/orientation.o: ui/shell/orientation.c ui/shell/orientation.h ui/shell/kbd_presence.h ui/pocketui/pos_display.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -Iui/pocketui -c -o $@ $<

ui/shell/kbd_presence.o: ui/shell/kbd_presence.c ui/shell/kbd_presence.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/orientation_test.o: tests/orientation_test.c ui/shell/orientation.h ui/shell/kbd_presence.h ui/shell/settings.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -Iui/pocketui -c -o $@ $<

tests/orientation_test: tests/orientation_test.o $(ORIENTATION_OBJS) ui/shell/settings.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# Camera and Vision following the hold while open (header-only, pure C).
tests/hold_follow_test: tests/hold_follow_test.c ui/shell/hold_follow.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -o $@ $< $(LDFLAGS)

# The status chrome policy (pure C, DS §30): what an app's declaration
# resolves to in each orientation and on the launcher, the bar's height under
# it, and the content box below it with and without the keyboard. The shell
# and every app test link the same source (CMake).
ui/shell/chrome.o: ui/shell/chrome.c ui/shell/chrome.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/chrome_test.o: tests/chrome_test.c ui/shell/chrome.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/chrome_test: tests/chrome_test.o ui/shell/chrome.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The DOORS launcher's geometry and groups (pure C, DS §31.2-31.3) and the
# rules for the shell's runtime art files (ui/shell/art_format.h). The shell
# links the same sources (CMake); tests/doors_ui_assets_test.sh checks the
# committed art itself.
ui/shell/home_layout.o: ui/shell/home_layout.c ui/shell/home_layout.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

ui/shell/art_format.o: ui/shell/art_format.c ui/shell/art_format.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/home_layout_test.o: tests/home_layout_test.c ui/shell/home_layout.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/home_layout_test: tests/home_layout_test.o ui/shell/home_layout.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The Games Hub's geometry (pure C, DS §60): the poster wall in both
# orientations, what it refuses, and the keys. hub.c (LVGL) draws it.
ui/shell/hub_layout.o: ui/shell/hub_layout.c ui/shell/hub_layout.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/hub_layout_test.o: tests/hub_layout_test.c ui/shell/hub_layout.h ui/shell/home_layout.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/hub_layout_test: tests/hub_layout_test.o ui/shell/hub_layout.o ui/shell/home_layout.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/art_format_test.o: tests/art_format_test.c ui/shell/art_format.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/art_format_test: tests/art_format_test.o ui/shell/art_format.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The debounce every keyboard-presence provider goes through: what a base
# board being mated, unmated or bouncing does to the published state, and so
# to the orientation. The provider itself (ui/shell/shell_kbd.c) needs LVGL
# and is exercised by tests/shell_kbd_test.c and the shell tests.
tests/kbd_presence_test.o: tests/kbd_presence_test.c ui/shell/kbd_presence.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/kbd_presence_test: tests/kbd_presence_test.o ui/shell/kbd_presence.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The physical keyboard's controller logic (docs/hardware/
# KEYBOARD_DRIVER_DESIGN_2026-09-12.md). It is deliberately free of LVGL,
# /dev/mem and libgpiod so the init sequence, the FIFO drain, overflow
# recovery and the retry throttle are tested here against a fake bus, with
# no keyboard attached. The bus backend and the shell glue need LVGL or the
# board, and are built by ui/shell (CMake).
ui/shell/kbd_tca8418.o: ui/shell/kbd_tca8418.c ui/shell/kbd_tca8418.h ui/shell/kbd_bus.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/kbd_tca8418_test.o: tests/kbd_tca8418_test.c ui/shell/kbd_tca8418.h ui/shell/kbd_bus.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/kbd_tca8418_test: tests/kbd_tca8418_test.o ui/shell/kbd_tca8418.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The keyboard base's own keys and lights (docs/hardware/HARDWARE_CONTROLS.md),
# all pure C: the action mapping and its rules against a fake host, the
# XL9555 indicator LEDs against a register model, the microphone and camera
# activity against a fake /proc and /sys, and the keyboard light's PWM
# against a fake sysfs tree, and the read-only battery probe against a
# BQ27220/BQ25896 register model. The shell links the same sources (CMake).
HWCTL_OBJS := ui/shell/hw_actions.o ui/shell/kbd_leds.o ui/shell/kbd_battery.o core/battery_report.o ui/shell/hw_activity.o ui/shell/kbd_light.o
HWCTL_TESTS := tests/hw_actions_test tests/kbd_leds_test tests/kbd_battery_test tests/battery_report_test tests/hw_activity_test tests/kbd_light_test

ui/shell/hw_actions.o: ui/shell/hw_actions.c ui/shell/hw_actions.h ui/shell/brightness.h ui/shell/volume.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

ui/shell/kbd_leds.o: ui/shell/kbd_leds.c ui/shell/kbd_leds.h ui/shell/kbd_bus.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

ui/shell/hw_activity.o: ui/shell/hw_activity.c ui/shell/hw_activity.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

ui/shell/kbd_light.o: ui/shell/kbd_light.c ui/shell/kbd_light.h ui/shell/hw_actions.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/hw_actions_test.o: tests/hw_actions_test.c ui/shell/hw_actions.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/hw_actions_test: tests/hw_actions_test.o ui/shell/hw_actions.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/kbd_leds_test.o: tests/kbd_leds_test.c ui/shell/kbd_leds.h ui/shell/kbd_bus.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/kbd_leds_test: tests/kbd_leds_test.o ui/shell/kbd_leds.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

ui/shell/kbd_battery.o: ui/shell/kbd_battery.c ui/shell/kbd_battery.h ui/shell/kbd_bus.h core/battery_report.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/kbd_battery_test.o: tests/kbd_battery_test.c ui/shell/kbd_battery.h ui/shell/kbd_bus.h core/battery_report.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/kbd_battery_test: tests/kbd_battery_test.o ui/shell/kbd_battery.o core/battery_report.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/battery_report_test: tests/battery_report_test.o core/battery_report.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/hw_activity_test.o: tests/hw_activity_test.c ui/shell/hw_activity.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/hw_activity_test: tests/hw_activity_test.o ui/shell/hw_activity.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/kbd_light_test.o: tests/kbd_light_test.c ui/shell/kbd_light.h ui/shell/hw_actions.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/kbd_light_test: tests/kbd_light_test.o ui/shell/kbd_light.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The bit-banged I2C one layer below that, against a fake libgpiod so a GPIO
# access that fails can be injected where it actually happens (cold review
# F6). The translation unit is included by the test, so there is no separate
# object for it and no libgpiod on the host.
tests/kbd_bus_k230_test.o: tests/kbd_bus_k230_test.c ui/shell/kbd_bus_k230.c ui/shell/kbd_bus_k230.h ui/shell/kbd_bus.h tests/fake/gpiod.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -Itests/fake -c -o $@ $<

tests/kbd_bus_k230_test: tests/kbd_bus_k230_test.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/paths_test: tests/paths_test.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# System Status presentation (pure C, no LVGL). It lives beside its app in
# apps/system but is built here so the decisions that go wrong in a status
# screen - null read as zero, a dropped poll blanking it, an action fired
# before it was confirmed - are unit-tested; the app itself is built by
# ui/shell (CMake).
apps/system/system_view.o: apps/system/system_view.c apps/system/system_view.h
	$(CC) $(ALL_CFLAGS) -Iapps/system -c -o $@ $<

tests/system_view_test.o: tests/system_view_test.c apps/system/system_view.h
	$(CC) $(ALL_CFLAGS) -Iapps/system -c -o $@ $<

tests/system_view_test: tests/system_view_test.o apps/system/system_view.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# System > Diagnostics (pure C): the summary, crash reports and the log list,
# and the staged refresh; the page itself is apps/system/system_app.c.
apps/system/diag_view.o: apps/system/diag_view.c apps/system/diag_view.h apps/system/system_view.h
	$(CC) $(ALL_CFLAGS) -Iapps/system -c -o $@ $<

tests/diag_view_test.o: tests/diag_view_test.c apps/system/diag_view.h
	$(CC) $(ALL_CFLAGS) -Iapps/system -c -o $@ $<

tests/diag_view_test: tests/diag_view_test.o apps/system/diag_view.o apps/system/system_view.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# Settings presentation (pure C, no LVGL), arranged like System Status: what
# a Wi-Fi state or a tap on a network means is decided here and unit-tested;
# the screen is built by ui/shell (CMake).
apps/settings/settings_view.o: apps/settings/settings_view.c apps/settings/settings_view.h \
                               ui/shell/power_policy.h ui/shell/tz_zones.h
	$(CC) $(ALL_CFLAGS) -Iapps/settings -Iui/shell -c -o $@ $<

tests/settings_view_test.o: tests/settings_view_test.c apps/settings/settings_view.h
	$(CC) $(ALL_CFLAGS) -Iapps/settings -Iui/shell -c -o $@ $<

tests/settings_view_test: tests/settings_view_test.o apps/settings/settings_view.o ui/shell/power_policy.o \
                          ui/shell/tz_zones.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# Power & Sleep, the time zones and the debug overlay's line (pure C, DS §52):
# the decisions the shell acts on, unit-tested here; the shell links the same
# sources (CMake).
ui/shell/power_policy.o: ui/shell/power_policy.c ui/shell/power_policy.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

ui/shell/tz_zones.o: ui/shell/tz_zones.c ui/shell/tz_zones.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

ui/shell/overlay_model.o: ui/shell/overlay_model.c ui/shell/overlay_model.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/power_policy_test.o: tests/power_policy_test.c ui/shell/power_policy.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/power_policy_test: tests/power_policy_test.o ui/shell/power_policy.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

ui/shell/power_key.o: ui/shell/power_key.c ui/shell/power_key.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/power_key_test.o: tests/power_key_test.c ui/shell/power_key.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/power_key_test: tests/power_key_test.o ui/shell/power_key.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/tz_zones_test.o: tests/tz_zones_test.c ui/shell/tz_zones.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/tz_zones_test: tests/tz_zones_test.o ui/shell/tz_zones.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/overlay_model_test.o: tests/overlay_model_test.c ui/shell/overlay_model.h
	$(CC) $(ALL_CFLAGS) -Iui/shell -c -o $@ $<

tests/overlay_model_test: tests/overlay_model_test.o ui/shell/overlay_model.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# PocketFleet game engine (pure C, no LVGL). It lives beside its app in
# apps/fleet/engine but is built here so it is unit-tested with the rest of
# the tree; the app itself is built by ui/shell (CMake).
FLEET_DIR := apps/fleet/engine
FLEET_OBJS := $(FLEET_DIR)/fleet_types.o $(FLEET_DIR)/fleet_rng.o $(FLEET_DIR)/fleet_ai.o \
              $(FLEET_DIR)/fleet_rules.o $(FLEET_DIR)/fleet_save.o $(FLEET_DIR)/fleet_store.o
FLEET_TESTS := tests/fleet_rng_test tests/fleet_rules_test tests/fleet_ai_test \
               tests/fleet_save_test tests/fleet_theme_test

$(FLEET_DIR)/%.o: $(FLEET_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(FLEET_DIR) -c -o $@ $<

tests/fleet_%_test.o: tests/fleet_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(FLEET_DIR) -Iapps/fleet/net -c -o $@ $<

tests/fleet_rng_test: tests/fleet_rng_test.o $(FLEET_DIR)/fleet_rng.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/fleet_rules_test: tests/fleet_rules_test.o $(FLEET_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/fleet_ai_test: tests/fleet_ai_test.o $(FLEET_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/fleet_save_test: tests/fleet_save_test.o $(FLEET_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# PocketFleet multiplayer (docs/apps/FLEET_MULTIPLAYER.md): the protocol, the
# match state machine and its save codec. Pure C like the engine - no LVGL,
# no IPC, no filesystem (tests/fleet_lint.sh) - so thousands of matches run
# natively over a fake network.
FLEET_NET_DIR := apps/fleet/net
FLEET_NET_OBJS := $(FLEET_NET_DIR)/fleet_sha256.o $(FLEET_NET_DIR)/fleet_proto.o \
                  $(FLEET_NET_DIR)/fleet_chat.o \
                  $(FLEET_NET_DIR)/fleet_match.o $(FLEET_NET_DIR)/fleet_match_save.o
FLEET_NET_TESTS := tests/fleet_sha256_test tests/fleet_proto_test tests/fleet_match_test \
                   tests/fleet_mp_sim_test tests/fleet_session_test tests/fleet_view_mp_test
# The session and the virtual opponent (apps/fleet/link) and the multiplayer
# view model, also pure C: the shell builds them into the app, and they are
# tested here natively.
FLEET_LINK_OBJS := apps/fleet/link/fleet_link.o apps/fleet/link/fleet_link_loop.o \
                   apps/fleet/link/fleet_session.o
FLEET_VIEW_MP_OBJS := apps/fleet/ui/fleet_view_mp.o apps/fleet/ui/fleet_view.o
FLEET_TESTS += $(FLEET_NET_TESTS)

$(FLEET_NET_DIR)/%.o: $(FLEET_NET_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(FLEET_NET_DIR) -I$(FLEET_DIR) -c -o $@ $<

tests/fleet_sha256_test: tests/fleet_sha256_test.o $(FLEET_NET_DIR)/fleet_sha256.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/fleet_proto_test: tests/fleet_proto_test.o $(FLEET_NET_DIR)/fleet_proto.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/fleet_match_test: tests/fleet_match_test.o $(FLEET_NET_OBJS) $(FLEET_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/fleet_mp_sim_test: tests/fleet_mp_sim_test.o $(FLEET_NET_OBJS) $(FLEET_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

apps/fleet/link/%.o: apps/fleet/link/%.c
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

apps/fleet/ui/fleet_view_mp.o apps/fleet/ui/fleet_view.o: apps/fleet/ui/%.o: apps/fleet/ui/%.c
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

tests/fleet_session_test.o tests/fleet_view_mp_test.o: ALL_CFLAGS += -Iapps/fleet/link -Iapps/fleet/ui

tests/fleet_session_test: tests/fleet_session_test.o $(FLEET_LINK_OBJS) $(FLEET_NET_OBJS) $(FLEET_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/fleet_view_mp_test: tests/fleet_view_mp_test.o $(FLEET_VIEW_MP_OBJS) $(FLEET_LINK_OBJS) \
                          $(FLEET_NET_OBJS) $(FLEET_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The mesh link: the one part of Fleet that talks to a service, against a real
# socket and the scripted meshcored RIFT's client is tested against.
FLEET_MESH_LINK_OBJS := apps/fleet/link/fleet_link_mesh.o apps/fleet/link/fleet_link.o
tests/fleet_link_test.o: ALL_CFLAGS += -Iapps/fleet/link
tests/fleet_link_test: tests/fleet_link_test.o $(FLEET_MESH_LINK_OBJS) tests/fake_meshcored.o \
                       $(IPC_OBJS) core/pocketipc/server.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)
FLEET_TESTS += tests/fleet_link_test

# The LAN link, the other part of Fleet that talks to a service: against a
# real socket and a scripted peerd (tests/fake_peerd.c). It needs neither
# libsodium nor the real peerd, so it is part of the ordinary build.
FLEET_PEER_LINK_OBJS := apps/fleet/link/fleet_link_peer.o apps/fleet/link/fleet_link.o
tests/fake_peerd.o: tests/fake_peerd.c tests/fake_peerd.h
tests/fleet_link_peer_test.o: ALL_CFLAGS += -Iapps/fleet/link
tests/fleet_link_peer_test: tests/fleet_link_peer_test.o $(FLEET_PEER_LINK_OBJS) tests/fake_peerd.o \
                            $(FLEET_NET_OBJS) $(FLEET_OBJS) $(IPC_OBJS) core/pocketipc/server.o \
                            $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)
FLEET_TESTS += tests/fleet_link_peer_test

# The scripted peerd as a program, for tests/fleet_shell_test.sh: the shell's
# lobby on the local network needs something to answer as peerd.
tests/fake_peerd_main.o: tests/fake_peerd_main.c tests/fake_peerd.h
tests/fake-peerd: tests/fake_peerd_main.o tests/fake_peerd.o $(IPC_OBJS) core/pocketipc/server.o \
                  $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)
FLEET_TESTS += tests/fake-peerd

# A player on the local network without a screen - the real session, LAN link
# and match, with PocketFleet's AI for a finger - for the end-to-end test over
# two real peerd processes (make ENABLE_PEERD=1 ... fleet-lan-e2e). It needs
# neither libsodium nor peerd to build, so it is built here with the rest: a
# change to the session or the link cannot leave it behind unnoticed.
tests/fleet_lan_player.o: ALL_CFLAGS += -Iapps/fleet/link -I$(FLEET_DIR)
tests/fleet_lan_player: tests/fleet_lan_player.o $(FLEET_PEER_LINK_OBJS) apps/fleet/link/fleet_session.o \
                        $(FLEET_NET_OBJS) $(FLEET_OBJS) $(IPC_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)
FLEET_TESTS += tests/fleet_lan_player

# A player without a screen - the real session, mesh link and match, with
# PocketFleet's AI for a finger - for the end-to-end test over two real
# meshcored processes (tests/fleet_mp_e2e_test.sh, make fleet-mp-e2e).
tests/fleet_mp_player.o: ALL_CFLAGS += -Iapps/fleet/link -I$(FLEET_DIR)
tests/fleet_mp_player: tests/fleet_mp_player.o $(FLEET_MESH_LINK_OBJS) apps/fleet/link/fleet_session.o \
                       $(FLEET_NET_OBJS) $(FLEET_OBJS) $(IPC_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)
FLEET_TESTS += tests/fleet_mp_player

# P6: whole matches between two real meshcored processes over a mock air, at
# the real pace and under loss, a crash and a service restart. Needs the
# MeshCore build: make ENABLE_MESHCORED=1 fleet-mp-e2e. Several minutes, so it
# is its own target rather than part of make test.
.PHONY: fleet-mp-e2e
fleet-mp-e2e: tests/fleet_mp_player
	$(MAKE) ENABLE_MESHCORED=1 meshcored
	bash tests/fleet_mp_e2e_test.sh

# The simulator at scale: FLEET_SIM_MATCHES matches per fault profile, each
# checked against the same match on a perfect network. make test runs 300.
FLEET_SOAK_MATCHES ?= 5000
.PHONY: fleet-mp-soak
fleet-mp-soak: tests/fleet_mp_sim_test
	FLEET_SIM_MATCHES=$(FLEET_SOAK_MATCHES) ./tests/fleet_mp_sim_test

# The multiplayer suites again under the address and undefined-behaviour
# sanitizers, in their own build tree so the ordinary objects are untouched.
FLEET_MP_SAN_DIR := out/fleet-mp-san
.PHONY: fleet-mp-san-test
fleet-mp-san-test:
	rm -rf $(FLEET_MP_SAN_DIR) && mkdir -p $(FLEET_MP_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/fleet tests/fleet_* \
	    tests/fake_meshcored.* tests/fake_peerd.* Makefile VERSION \
	    | tar -cf - -T - | tar -xf - -C $(FLEET_MP_SAN_DIR)
	$(MAKE) -C $(FLEET_MP_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(FLEET_NET_TESTS) tests/fleet_link_test \
	    tests/fleet_link_peer_test
	cd $(FLEET_MP_SAN_DIR) && ./tests/fleet_sha256_test && ./tests/fleet_proto_test && \
	    ./tests/fleet_match_test && FLEET_SIM_MATCHES=40 ./tests/fleet_mp_sim_test && \
	    ./tests/fleet_session_test && ./tests/fleet_view_mp_test && ./tests/fleet_link_test && \
	    ./tests/fleet_link_peer_test

# The app's colour contract, checked against the Design System theme tables.
tests/fleet_theme_test: tests/fleet_theme_test.o $(THEME_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/fleet_theme_test.o: tests/fleet_theme_test.c ui/pocketui/pos_theme.h
	$(CC) $(ALL_CFLAGS) -Iui/pocketui -c -o $@ $<

# PocketRadar game engine (pure C, no LVGL and no I/O). Arranged like
# PocketFleet: the engine lives beside its app in apps/radar/engine and is
# built here so it is unit-tested with the rest of the tree; the app itself
# is built by ui/shell (CMake). PocketRadar keeps its store outside the
# engine, so RADAR_OBJS is pure computation (tests/radar_lint.sh).
RADAR_DIR := apps/radar/engine
RADAR_OBJS := $(RADAR_DIR)/radar_types.o $(RADAR_DIR)/radar_rng.o $(RADAR_DIR)/radar_rules.o $(RADAR_DIR)/radar_score.o
RADAR_TESTS := tests/radar_rng_test tests/radar_types_test tests/radar_rules_test tests/radar_score_test tests/radar_store_test tests/radar_theme_test
# The store is the app's only door to the filesystem, so it sits beside the
# app rather than inside the engine (tests/radar_lint.sh).
RADAR_APP_OBJS := apps/radar/radar_store.o

$(RADAR_DIR)/%.o: $(RADAR_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(RADAR_DIR) -c -o $@ $<

apps/radar/radar_store.o: apps/radar/radar_store.c
	$(CC) $(ALL_CFLAGS) -I$(RADAR_DIR) -Iapps/radar -c -o $@ $<

tests/radar_%_test.o: tests/radar_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(RADAR_DIR) -Iapps/radar -c -o $@ $<

# Radar's colour contract: its inks, pair by pair, in the three display modes.
tests/radar_theme_test.o: tests/radar_theme_test.c ui/pocketui/pos_theme.h
	$(CC) $(ALL_CFLAGS) -Iui/pocketui -c -o $@ $<
tests/radar_theme_test: tests/radar_theme_test.o $(THEME_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/radar_rng_test: tests/radar_rng_test.o $(RADAR_DIR)/radar_rng.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/radar_types_test: tests/radar_types_test.o $(RADAR_DIR)/radar_types.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/radar_rules_test: tests/radar_rules_test.o $(RADAR_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/radar_score_test: tests/radar_score_test.o $(RADAR_DIR)/radar_score.o $(RADAR_DIR)/radar_types.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/radar_store_test: tests/radar_store_test.o $(RADAR_APP_OBJS) $(RADAR_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# PocketNotes: the text rules and the store. Both are LVGL-free and do no
# hidden I/O, so they are unit-tested here; the app itself needs a display
# and is built by ui/shell (tests/notes_shell_test.sh).
NOTES_DIR := apps/notes
NOTES_OBJS := $(NOTES_DIR)/notes_view.o $(NOTES_DIR)/notes_store.o
NOTES_TESTS := tests/notes_view_test tests/notes_store_test

$(NOTES_DIR)/%.o: $(NOTES_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(NOTES_DIR) -c -o $@ $<

tests/notes_%_test.o: tests/notes_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(NOTES_DIR) -c -o $@ $<

tests/notes_view_test: tests/notes_view_test.o $(NOTES_DIR)/notes_view.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/notes_store_test: tests/notes_store_test.o $(NOTES_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# Files: the filesystem layer with its write policy, the worker that runs
# copy, move and delete, and the on-screen text. All LVGL-free
# (tests/files_lint.sh), so navigation, the policy and every operation -
# including what each one leaves behind when it fails - are unit-tested here
# against a real temporary tree. The app itself needs a display and is built
# by ui/shell (tests/files_shell_test.sh).
FILES_DIR := apps/files
FILES_OBJS := $(FILES_DIR)/files_fs.o $(FILES_DIR)/files_job.o $(FILES_DIR)/files_view.o $(FILES_DIR)/files_storage.o
FILES_TESTS := tests/files_fs_test tests/files_view_test tests/files_storage_test

$(FILES_DIR)/%.o: $(FILES_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(FILES_DIR) -c -o $@ $<

tests/files_%_test.o: tests/files_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(FILES_DIR) -c -o $@ $<

tests/files_fs_test: tests/files_fs_test.o $(FILES_DIR)/files_fs.o $(FILES_DIR)/files_job.o $(FILES_DIR)/files_view.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -pthread

tests/files_view_test: tests/files_view_test.o $(FILES_DIR)/files_view.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The Storage screen's words, from sysd's storage.status (docs/api/system.md).
tests/files_storage_test: tests/files_storage_test.o $(FILES_DIR)/files_storage.o $(FILES_DIR)/files_view.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# PocketClock: the timekeeping, the alert seam, the clock reader and the
# store. All four are LVGL-free (tests/clock_lint.sh), so the decisions that
# go wrong in a clock - an alarm firing on every poll, a countdown measured
# against a wall clock somebody has just corrected, a board with no RTC
# showing 1970 as though it meant something - are unit-tested here, with both
# clocks injected and nothing sleeping. The app itself needs a display and is
# built by ui/shell (tests/clock_shell_test.sh).
CLOCK_DIR := apps/clock
CLOCK_OBJS := $(CLOCK_DIR)/clock_engine.o $(CLOCK_DIR)/clock_alert.o \
              $(CLOCK_DIR)/clock_time.o $(CLOCK_DIR)/clock_store.o \
              $(CLOCK_DIR)/clock_runtime.o
CLOCK_TESTS := tests/clock_engine_test tests/clock_time_test tests/clock_store_test \
               tests/clock_runtime_test tests/clock_handoff_test \
               tests/clock_restart_test tests/clock_face_test

$(CLOCK_DIR)/%.o: $(CLOCK_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(CLOCK_DIR) -Icore -c -o $@ $<

tests/clock_%_test.o: tests/clock_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(CLOCK_DIR) -Icore -c -o $@ $<

# Clock 2.0: the faces' arithmetic and the alert sounds' patterns are pure
# too, and the store names both in its preferences file.
CLOCK_PURE2 := $(CLOCK_DIR)/clock_face.o $(CLOCK_DIR)/clock_chime.o

tests/clock_face_test: tests/clock_face_test.o $(CLOCK_DIR)/clock_face.o $(CLOCK_DIR)/clock_engine.o $(CLOCK_DIR)/clock_alert.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/clock_engine_test: tests/clock_engine_test.o $(CLOCK_DIR)/clock_engine.o $(CLOCK_DIR)/clock_alert.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/clock_time_test: tests/clock_time_test.o $(CLOCK_DIR)/clock_time.o $(CLOCK_DIR)/clock_engine.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/clock_store_test: tests/clock_store_test.o $(CLOCK_DIR)/clock_store.o $(CLOCK_DIR)/clock_engine.o $(CLOCK_PURE2)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The runtime the shell owns: one engine, loaded, stepped and saved. Its
# clock is injectable, so an alarm can be reached without waiting for it.
tests/clock_runtime_test: tests/clock_runtime_test.o $(CLOCK_OBJS) $(CLOCK_PURE2)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The restart handoff: the codec and the rules, with both clocks injected, so
# a countdown can end in the middle of a restart without one passing.
tests/clock_handoff_test: tests/clock_handoff_test.o $(CLOCK_DIR)/clock_store.o \
                          $(CLOCK_DIR)/clock_engine.o $(CLOCK_PURE2)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# And the seam itself. This one execs itself, so the second half of every
# check below runs in a process image that has never seen the first: the same
# thing restart_in_place() does to the shell, and the only way to prove that
# what survives it is the file and not a static somebody forgot about.
tests/clock_restart_test: tests/clock_restart_test.o $(CLOCK_OBJS) $(CLOCK_PURE2)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# PocketCalendar: the date arithmetic and the view model. Both are LVGL-free,
# do no I/O and read no clock (tests/calendar_lint.sh), so the things that go
# wrong in a calendar - a February that is the wrong length, a month that
# starts in the wrong column, December not becoming January, and a board with
# no RTC marking 1 January 1970 as today - are unit-tested here with the
# system date handed in. The app itself needs a display and is built by
# ui/shell (CMake). There is no store: a calendar with no events has nothing
# to write.
CAL_DIR := apps/calendar
CAL_OBJS := $(CAL_DIR)/cal_date.o $(CAL_DIR)/cal_view.o
CAL_TESTS := tests/cal_date_test tests/cal_view_test

$(CAL_DIR)/%.o: $(CAL_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(CAL_DIR) -c -o $@ $<

# The date test links PocketClock's clock reader as well: it checks that the
# calendar's weekday and PocketClock's agree, and that the fallback month is
# the month of CLOCK_WALL_VALID_FROM.
tests/cal_%_test.o: tests/cal_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(CAL_DIR) -I$(CLOCK_DIR) -c -o $@ $<

tests/cal_date_test: tests/cal_date_test.o $(CAL_DIR)/cal_date.o \
                     $(CLOCK_DIR)/clock_time.o $(CLOCK_DIR)/clock_engine.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/cal_view_test: tests/cal_view_test.o $(CAL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# PocketCalculator: the engine and the view. Both are LVGL-free, do no I/O,
# read no clock and store nothing (tests/calculator_lint.sh), so precedence,
# the entry rules, the error states and the formatting that keeps binary
# floating-point noise off the display are unit-tested here, including a
# fuzz run over hundreds of thousands of keys. The app itself needs a display
# and is built by ui/shell (CMake). The engine test links the view too: what
# it checks is the text a key sequence puts on the glass.
CALC_DIR := apps/calculator
CALC_OBJS := $(CALC_DIR)/calc_engine.o $(CALC_DIR)/calc_view.o $(CALC_DIR)/calc_history.o
CALC_TESTS := tests/calc_engine_test tests/calc_view_test tests/calc_history_test

$(CALC_DIR)/%.o: $(CALC_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(CALC_DIR) -c -o $@ $<

tests/calc_%_test.o: tests/calc_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(CALC_DIR) -c -o $@ $<

tests/calc_engine_test: tests/calc_engine_test.o $(CALC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/calc_view_test: tests/calc_view_test.o $(CALC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/calc_history_test: tests/calc_history_test.o $(CALC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# PG 2048 (docs/apps/PG2048.md). The engine is pure C with no LVGL, no I/O,
# no floating point and no platform entropy; the store beside it is the
# app's only door to the filesystem; the view model is LVGL-free too, so the
# key map, swipes, layout and the colour contract over every theme are tested
# here (tests/g2048_lint.sh). The app and its board widget need a display and
# are built by ui/shell (CMake).
G2048_DIR := apps/2048
G2048_INC := -I$(G2048_DIR) -I$(G2048_DIR)/engine -I$(G2048_DIR)/ui -Iui/pocketui
G2048_OBJS := $(G2048_DIR)/engine/g2048_rng.o $(G2048_DIR)/engine/g2048_rules.o
G2048_APP_OBJS := $(G2048_DIR)/g2048_store.o
G2048_UI_OBJS := $(G2048_DIR)/ui/g2048_view.o
G2048_TESTS := tests/g2048_rules_test tests/g2048_store_test tests/g2048_view_test tests/g2048_theme_test

$(G2048_DIR)/%.o: $(G2048_DIR)/%.c
	$(CC) $(ALL_CFLAGS) $(G2048_INC) -c -o $@ $<

tests/g2048_%_test.o: tests/g2048_%_test.c
	$(CC) $(ALL_CFLAGS) $(G2048_INC) -c -o $@ $<

tests/g2048_rules_test: tests/g2048_rules_test.o $(G2048_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/g2048_store_test: tests/g2048_store_test.o $(G2048_APP_OBJS) $(G2048_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/g2048_view_test: tests/g2048_view_test.o $(G2048_UI_OBJS) $(G2048_OBJS) $(THEME_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/g2048_theme_test: tests/g2048_theme_test.o $(G2048_UI_OBJS) $(G2048_OBJS) $(THEME_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# PG Solitaire (docs/apps/PGSOLITAIRE.md): Klondike, draw one. The cards,
# the shuffle and the rules are pure C with no LVGL, no I/O, no floating
# point and no platform entropy; the view model - layout, hit testing and
# the whole keyboard and touch interaction - is LVGL-free too, so all of it
# is tested here (tests/sol_lint.sh). The save file beside them is the app's
# only door to the filesystem and is tested here as well. The app, the card
# renderer and the table widget need a display and are built by ui/shell
# (CMake).
# Card, RNG and shoe primitives shared by Blackjack, Solitaire and Poker
# (core/cards): pure C, held to the same rules by each game's lint.
CARDS_DIR := core/cards
CARDS_OBJS := $(CARDS_DIR)/cg_rng.o $(CARDS_DIR)/cg_cards.o $(CARDS_DIR)/cg_shoe.o

$(CARDS_DIR)/%.o: $(CARDS_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(CARDS_DIR) -c -o $@ $<

# The table pieces the redesign shares (docs/design/card-games): the cloth
# renderer and the tween are pure C and tested here; the atlas and the
# milestone 0 spike need LVGL and are built by ui/shell (CMake).
CARDS_TABLE_OBJS := $(CARDS_DIR)/cg_cloth.o $(CARDS_DIR)/cg_tween.o
CARDS_TESTS := tests/cg_table_test

tests/cg_table_test.o: tests/cg_table_test.c
	$(CC) $(ALL_CFLAGS) -I$(CARDS_DIR) -c -o $@ $<

tests/cg_table_test: tests/cg_table_test.o $(CARDS_TABLE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

SOL_DIR := apps/solitaire
SOL_INC := -I$(CARDS_DIR) -I$(SOL_DIR) -I$(SOL_DIR)/engine -I$(SOL_DIR)/ui
SOL_OBJS := $(CARDS_OBJS) $(SOL_DIR)/engine/sol_rules.o
SOL_UI_OBJS := $(SOL_DIR)/ui/sol_view.o
SOL_APP_OBJS := $(SOL_DIR)/sol_store.o
SOL_TESTS := tests/sol_rules_test tests/sol_view_test tests/sol_store_test

$(SOL_DIR)/engine/%.o: $(SOL_DIR)/engine/%.c
	$(CC) $(ALL_CFLAGS) $(SOL_INC) -c -o $@ $<

$(SOL_DIR)/ui/sol_view.o: $(SOL_DIR)/ui/sol_view.c
	$(CC) $(ALL_CFLAGS) $(SOL_INC) -c -o $@ $<

$(SOL_DIR)/sol_store.o: $(SOL_DIR)/sol_store.c
	$(CC) $(ALL_CFLAGS) $(SOL_INC) -c -o $@ $<

tests/sol_%_test.o: tests/sol_%_test.c
	$(CC) $(ALL_CFLAGS) $(SOL_INC) -c -o $@ $<

tests/sol_rules_test: tests/sol_rules_test.o $(SOL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/sol_view_test: tests/sol_view_test.o $(SOL_UI_OBJS) $(SOL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/sol_store_test: tests/sol_store_test.o $(SOL_APP_OBJS) $(SOL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# PG Blackjack (docs/apps/PGBLACKJACK.md). Cards, the shoe, the rules and the
# chips are pure C with no LVGL, no I/O, no floating point and no platform
# entropy; the view model - layout, keys, buttons, labels and captions - is
# LVGL-free too, so both are tested here (tests/bj_lint.sh). The app, the
# card renderer and the table widget are built by ui/shell (CMake).
BJ_DIR := apps/blackjack
BJ_INC := -I$(CARDS_DIR) -I$(BJ_DIR) -I$(BJ_DIR)/engine -I$(BJ_DIR)/ui
BJ_OBJS := $(CARDS_OBJS) $(BJ_DIR)/engine/bj_rules.o
BJ_UI_OBJS := $(BJ_DIR)/ui/bj_view.o
BJ_APP_OBJS := $(BJ_DIR)/bj_store.o
BJ_TESTS := tests/bj_rules_test tests/bj_view_test tests/bj_store_test

$(BJ_DIR)/engine/%.o: $(BJ_DIR)/engine/%.c
	$(CC) $(ALL_CFLAGS) $(BJ_INC) -c -o $@ $<

$(BJ_DIR)/ui/bj_view.o: $(BJ_DIR)/ui/bj_view.c
	$(CC) $(ALL_CFLAGS) $(BJ_INC) -c -o $@ $<

$(BJ_DIR)/bj_store.o: $(BJ_DIR)/bj_store.c
	$(CC) $(ALL_CFLAGS) $(BJ_INC) -c -o $@ $<

tests/bj_%_test.o: tests/bj_%_test.c
	$(CC) $(ALL_CFLAGS) $(BJ_INC) -c -o $@ $<

tests/bj_rules_test: tests/bj_rules_test.o $(BJ_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/bj_view_test: tests/bj_view_test.o $(BJ_UI_OBJS) $(BJ_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/bj_store_test: tests/bj_store_test.o $(BJ_APP_OBJS) $(BJ_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# Poker uses the shared card/RNG primitives; no UI or platform I/O here.
POKER_DIR := apps/poker
POKER_INC := -I$(POKER_DIR)/engine -I$(POKER_DIR)/ui -I$(CARDS_DIR)
POKER_OBJS := $(POKER_DIR)/engine/poker.o $(POKER_DIR)/engine/poker_eval.o $(POKER_DIR)/engine/poker_ai.o
POKER_VIEW_OBJS := $(POKER_DIR)/ui/poker_view.o
POKER_TESTS := tests/poker_engine_test tests/poker_view_test

$(POKER_DIR)/engine/%.o: $(POKER_DIR)/engine/%.c
	$(CC) $(ALL_CFLAGS) $(POKER_INC) -c -o $@ $<
$(POKER_DIR)/ui/poker_view.o: $(POKER_DIR)/ui/poker_view.c
	$(CC) $(ALL_CFLAGS) $(POKER_INC) -c -o $@ $<
tests/poker_%_test.o: tests/poker_%_test.c
	$(CC) $(ALL_CFLAGS) $(POKER_INC) -c -o $@ $<
tests/poker_engine_test: tests/poker_engine_test.o $(POKER_OBJS) $(CARDS_DIR)/cg_cards.o $(CARDS_DIR)/cg_rng.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)
tests/poker_view_test: tests/poker_view_test.o $(POKER_VIEW_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)
poker-test: $(POKER_TESTS)
	./tests/poker_engine_test
	./tests/poker_view_test
	bash tests/poker_lint.sh
poker-san-test:
	$(CC) $(POKER_INC) -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer \
	    tests/poker_engine_test.c $(POKER_OBJS:.o=.c) $(CARDS_DIR)/cg_cards.c $(CARDS_DIR)/cg_rng.c \
	    -o tests/poker_engine_test-asan
	./tests/poker_engine_test-asan

GAMES_TESTS := $(G2048_TESTS) $(SOL_TESTS) $(BJ_TESTS) $(POKER_TESTS) $(CARDS_TESTS)
GAMES_OBJS := $(G2048_OBJS) $(G2048_APP_OBJS) $(G2048_UI_OBJS) $(SOL_OBJS) $(SOL_UI_OBJS) $(SOL_APP_OBJS) \
              $(BJ_OBJS) $(BJ_UI_OBJS) $(BJ_APP_OBJS) $(POKER_OBJS) $(POKER_VIEW_OBJS) $(CARDS_TABLE_OBJS)
GAMES_TEST_RUN = ./tests/g2048_rules_test && ./tests/g2048_store_test && ./tests/g2048_view_test && \
                 ./tests/g2048_theme_test && ./tests/sol_rules_test && ./tests/sol_view_test && \
                 ./tests/sol_store_test && ./tests/bj_rules_test && ./tests/bj_view_test && ./tests/bj_store_test && \
                 ./tests/poker_engine_test && ./tests/poker_view_test && ./tests/cg_table_test

# Card and puzzle games on their own, for a focused run.
games-test: $(GAMES_TESTS)
	$(GAMES_TEST_RUN)
	bash tests/g2048_lint.sh
	bash tests/sol_lint.sh
	bash tests/bj_lint.sh
	bash tests/poker_lint.sh

# DeskBuddy (docs/apps/DESKBUDDY.md). The state machine, the face geometry,
# the vision boundary and its scripted provider, the guard log and the
# preferences are pure C with no LVGL, so they are unit-tested here; only
# db_store.c touches files. The screen needs LVGL and is built by ui/shell
# (tests/deskbuddy_shell_test.sh). tests/deskbuddy_lint.sh holds the
# boundary: nothing in DeskBuddy includes the Vision app or the camera.
DB_DIR := apps/deskbuddy
DB_CORE_OBJS := $(DB_DIR)/db_brain.o $(DB_DIR)/db_day.o $(DB_DIR)/db_face.o $(DB_DIR)/db_gesture.o $(DB_DIR)/db_guard.o \
                $(DB_DIR)/db_prefs.o $(DB_DIR)/db_vision.o $(DB_DIR)/db_vision_mock.o
DB_STORE_OBJS := $(DB_DIR)/db_store.o $(PATHS_OBJS)
DESKBUDDY_TESTS := tests/db_brain_test tests/db_personality_test tests/db_vision_test tests/db_guard_test \
                   tests/db_pipeline_test tests/db_sound_test tests/db_day_test
# The bridge to Vision (apps/deskbuddy_vision): the one place DeskBuddy's
# boundary and Vision's helper client meet.
DBV_DIR := apps/deskbuddy_vision

tests/db_%_test.o: tests/db_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(DB_DIR) -c -o $@ $<

$(DBV_DIR)/%.o: $(DBV_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(DB_DIR) -Iapps/vision -c -o $@ $<

tests/db_pipeline_test.o: tests/db_pipeline_test.c
	$(CC) $(ALL_CFLAGS) -I$(DB_DIR) -I$(DBV_DIR) -Iapps/vision -c -o $@ $<

# The provider against the real helper on the fake camera and fake models.
tests/db_pipeline_test: tests/db_pipeline_test.o $(DBV_DIR)/db_vision_pipeline.o $(DB_DIR)/db_vision.o \
                        apps/vision/vision_session.o apps/vision/vision_settings.o apps/vision/vision_store.o \
                        core/pocketvision/vision_labels.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/db_day_test: tests/db_day_test.o $(DB_DIR)/db_day.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/db_brain_test: tests/db_brain_test.o $(DB_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/db_personality_test: tests/db_personality_test.o $(DB_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/db_vision_test: tests/db_vision_test.o $(DB_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/db_guard_test: tests/db_guard_test.o $(DB_CORE_OBJS) $(DB_STORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The visit sound: the seam, the chime, and the pos-record backend against a
# stand-in helper.
tests/db_sound_test: tests/db_sound_test.o $(DB_DIR)/db_sound.o $(DB_DIR)/db_sound_helper.o \
                     core/pocketwav/pocketwav.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

DESKBUDDY_TEST_RUN = ./tests/db_brain_test && ./tests/db_personality_test && ./tests/db_vision_test && \
                     ./tests/db_guard_test && ./tests/db_pipeline_test tools/vision/pos-vision && \
                     ./tests/db_sound_test && ./tests/db_day_test

# DeskBuddy on its own, for a focused run.
deskbuddy-test: $(DESKBUDDY_TESTS) tools/vision/pos-vision
	$(DESKBUDDY_TEST_RUN)
	bash tests/deskbuddy_lint.sh

# RIFT: the three halves of the app that are not LVGL. The model (what is
# known and how sure it is), the formatting (every string the screens print)
# and the meshcored client (the connection, the framing and the reconnect)
# have no display in them, so they are unit-tested here, the client against a
# real socket and a scripted service. The screens themselves need LVGL and
# are built by ui/shell (CMake), run by tests/rift_shell_test.sh.
RIFT_DIR := apps/rift
RIFT_OBJS := $(RIFT_DIR)/rift_model.o $(RIFT_DIR)/rift_clock.o $(RIFT_DIR)/rift_messages.o \
             $(RIFT_DIR)/rift_threads.o $(RIFT_DIR)/rift_reply.o $(RIFT_DIR)/rift_contacts.o \
             $(RIFT_DIR)/rift_arrivals.o \
             $(RIFT_DIR)/rift_channels.o $(RIFT_DIR)/rift_actions.o $(RIFT_DIR)/rift_identity.o $(RIFT_DIR)/rift_keys.o \
             $(RIFT_DIR)/rift_order.o $(RIFT_DIR)/rift_net.o $(RIFT_DIR)/rift_map.o \
             $(RIFT_DIR)/rift_format.o $(RIFT_DIR)/rift_format_msg.o \
             $(RIFT_DIR)/rift_emoji.o $(RIFT_DIR)/rift_emoji_seq.o $(RIFT_DIR)/rift_autocap.o \
             $(RIFT_DIR)/rift_ipc.o $(RIFT_DIR)/rift_ipc_manage.o $(RIFT_DIR)/rift_ipc_resend.o \
             $(RIFT_DIR)/rift_ipc_repeater.o $(RIFT_DIR)/rift_repeater.o \
             $(RIFT_DIR)/rift_route.o $(RIFT_DIR)/rift_ipc_path.o \
             $(RIFT_DIR)/rift_notify.o $(RIFT_DIR)/rift_sound.o $(RIFT_DIR)/rift_sound_helper.o \
             $(RIFT_DIR)/rift_store.o $(RIFT_DIR)/rift_traffic.o $(RIFT_DIR)/rift_air.o core/pocketwav/pocketwav.o \
             $(RIFT_DIR)/rift_rxlog.o $(RIFT_DIR)/rift_rxlog_fmt.o $(RIFT_DIR)/rift_tropo.o $(RIFT_DIR)/rift_comms_group.o \
             $(RIFT_DIR)/rift_umsh.o $(RIFT_DIR)/rift_engine.o
# The model is several translation units over one struct: rift_model.c
# dispatches mesh.message and mesh.channel events into rift_messages.c (and
# rift_arrivals.c, which says which direct messages just arrived) and
# rift_channels.c, and the service going away settles the requests
# rift_actions.c holds, so anything linking one links them all.
RIFT_MODEL_OBJS := $(RIFT_DIR)/rift_model.o $(RIFT_DIR)/rift_clock.o $(RIFT_DIR)/rift_messages.o \
             $(RIFT_DIR)/rift_threads.o $(RIFT_DIR)/rift_reply.o $(RIFT_DIR)/rift_contacts.o \
                   $(RIFT_DIR)/rift_arrivals.o \
                   $(RIFT_DIR)/rift_channels.o $(RIFT_DIR)/rift_actions.o $(RIFT_DIR)/rift_identity.o $(RIFT_DIR)/rift_keys.o \
                   $(RIFT_DIR)/rift_order.o $(RIFT_DIR)/rift_net.o $(RIFT_DIR)/rift_map.o \
                   $(RIFT_DIR)/rift_format.o \
                   $(RIFT_DIR)/rift_format_msg.o $(RIFT_DIR)/rift_traffic.o $(RIFT_DIR)/rift_air.o \
                   $(RIFT_DIR)/rift_rxlog.o $(RIFT_DIR)/rift_rxlog_fmt.o $(RIFT_DIR)/rift_tropo.o $(RIFT_DIR)/rift_comms_group.o \
                   $(RIFT_DIR)/rift_emoji.o $(RIFT_DIR)/rift_emoji_seq.o \
                   $(RIFT_DIR)/rift_repeater.o $(RIFT_DIR)/rift_route.o \
                   $(RIFT_DIR)/rift_scope.o $(RIFT_DIR)/rift_umsh.o
RIFT_TESTS := tests/rift_format_test tests/rift_model_test tests/rift_comms_test tests/rift_reliability_test \
              tests/rift_ipc_test tests/rift_notify_test tests/rift_rxlog_test tests/rift_tiles_test \
              tests/rift_route_test tests/rift_scope_test tests/rift_autocap_test tests/fake-meshcored \
              tests/rift_tropo_test tests/rift_organize_test tests/rift_maplay_test tests/rift_engine_test

$(RIFT_DIR)/%.o: $(RIFT_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(RIFT_DIR) -c -o $@ $<

tests/rift_%_test.o: tests/rift_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(RIFT_DIR) -c -o $@ $<

tests/fake_meshcored.o: tests/fake_meshcored.c tests/fake_meshcored.h
	$(CC) $(ALL_CFLAGS) -I$(RIFT_DIR) -c -o $@ $<

tests/rift_format_test: tests/rift_format_test.o $(RIFT_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

tests/rift_model_test: tests/rift_model_test.o $(RIFT_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

tests/rift_comms_test: tests/rift_comms_test.o $(RIFT_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# The explicit route: the builder's draft, the staged route, the service's
# capabilities and which preview answer may change what (rift_route.h).
tests/rift_route_test: tests/rift_route_test.o $(RIFT_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# MAP's TRAFFIC: path prefixes resolved at the reported width, what is and
# is not a travelled path, the live path and the counts (rift_scope.h).
tests/rift_scope_test: tests/rift_scope_test.o $(RIFT_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# MAP's marker layout: roles and ages, filters, clusters, names (rift_maplay.h).
tests/rift_maplay_test: tests/rift_maplay_test.o $(RIFT_DIR)/rift_maplay.o $(RIFT_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS) -lm

# The automatic capital: where a sentence starts (rift_autocap.h).
tests/rift_autocap_test: tests/rift_autocap_test.o $(RIFT_DIR)/rift_autocap.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# RX LOG's ring, its mesh.rx reader and its words (rift_rxlog.h).
tests/rift_rxlog_test: tests/rift_rxlog_test.o $(RIFT_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# TROPO: deep floods, the window, the hold, repeats and what is not
# evidence, fed through the mesh.rx reader as the app feeds it (rift_tropo.h).
tests/rift_tropo_test: tests/rift_tropo_test.o $(RIFT_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# COMMS' three groups and CONTACTS' favourites, filters and their file
# (rift_comms_group.h, rift_contacts.h, rift_store.h).
tests/rift_organize_test: tests/rift_organize_test.o $(RIFT_MODEL_OBJS) $(RIFT_DIR)/rift_store.o \
                          $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# Delivery states and attempts, the unacknowledged messages kept across a
# restart of meshcored, RESEND, replies as text, and the CONTACTS list.
tests/rift_reliability_test: tests/rift_reliability_test.o $(RIFT_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# The message sounds: which messages are arrivals, when one sounds and which,
# the preferences file their settings and channel mutes live in, the seam the
# sound goes through and its pos-record backend, and the activity measure the
# lists draw.
tests/rift_notify_test: tests/rift_notify_test.o $(RIFT_MODEL_OBJS) $(RIFT_DIR)/rift_notify.o \
                        $(RIFT_DIR)/rift_sound.o $(RIFT_DIR)/rift_sound_helper.o \
                        $(RIFT_DIR)/rift_store.o core/pocketwav/pocketwav.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# MAP's geometry (Web Mercator, the tiles a view covers) and the basemap's
# client against the real tile helper on the fake network.
tests/rift_tiles_test: tests/rift_tiles_test.o $(RIFT_DIR)/rift_tiles.o $(RIFT_DIR)/rift_map.o \
                       $(RIFT_DIR)/rift_tiles_report.o $(RIFT_DIR)/rift_mapsrc.o $(RIFT_DIR)/rift_store.o \
                       core/web/web_url.o core/web/web_doc.o core/web/web_proto.o $(PATHS_OBJS) $(LOG_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS) -lm

tests/rift_ipc_test: tests/rift_ipc_test.o tests/fake_meshcored.o $(RIFT_OBJS) $(IPC_OBJS) \
                     core/pocketipc/server.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# The mesh engine client (rift_engine.h, ADR-020) against a scripted sysd.
tests/rift_engine_test: tests/rift_engine_test.o $(RIFT_DIR)/rift_engine.o $(IPC_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# The same scripted service as a program, so tests/rift_shell_test.sh can run
# one beside the real shell and the app can be photographed with real data
# on the other end of a real socket.
tests/fake_meshcored_main.o: tests/fake_meshcored_main.c tests/fake_meshcored.h
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

tests/fake-meshcored: tests/fake_meshcored_main.o tests/fake_meshcored.o $(IPC_OBJS) \
                      core/pocketipc/server.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# PocketTimber game engine (pure C, no LVGL, no I/O, no floating point).
# Arranged like PocketRadar: the engine lives beside its app in
# apps/timber/engine and is built here so it is unit-tested with the rest
# of the tree; the app itself will be built by ui/shell (CMake) from P7.
TIMBER_DIR := apps/timber/engine
TIMBER_OBJS := $(TIMBER_DIR)/timber_types.o $(TIMBER_DIR)/timber_rng.o $(TIMBER_DIR)/timber_tower.o \
               $(TIMBER_DIR)/timber_pull.o $(TIMBER_DIR)/timber_stability.o $(TIMBER_DIR)/timber_score.o \
               $(TIMBER_DIR)/timber_collapse.o $(TIMBER_DIR)/timber_rules.o $(TIMBER_DIR)/timber_replay.o
TIMBER_TESTS := tests/timber_rng_test tests/timber_types_test tests/timber_tower_test tests/timber_pull_test \
                tests/timber_stability_test tests/timber_score_test tests/timber_collapse_test tests/timber_rules_test \
                tests/timber_replay_test tests/timber_view_test tests/timber_store_test
# The store is the app's only door to the filesystem, so it sits beside the
# app rather than inside the engine (tests/timber_lint.sh).
TIMBER_APP_OBJS := apps/timber/timber_store.o

$(TIMBER_DIR)/%.o: $(TIMBER_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(TIMBER_DIR) -c -o $@ $<

apps/timber/timber_store.o: apps/timber/timber_store.c
	$(CC) $(ALL_CFLAGS) -I$(TIMBER_DIR) -Iapps/timber -c -o $@ $<

tests/timber_%_test.o: tests/timber_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(TIMBER_DIR) -Iapps/timber -Iapps/timber/ui -c -o $@ $<

tests/timber_rng_test: tests/timber_rng_test.o $(TIMBER_DIR)/timber_rng.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/timber_types_test: tests/timber_types_test.o $(TIMBER_DIR)/timber_types.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/timber_tower_test: tests/timber_tower_test.o $(TIMBER_DIR)/timber_tower.o $(TIMBER_DIR)/timber_types.o $(TIMBER_DIR)/timber_rng.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/timber_pull_test: tests/timber_pull_test.o $(TIMBER_DIR)/timber_pull.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/timber_stability_test: tests/timber_stability_test.o $(TIMBER_DIR)/timber_stability.o $(TIMBER_DIR)/timber_tower.o \
                             $(TIMBER_DIR)/timber_types.o $(TIMBER_DIR)/timber_rng.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/timber_score_test: tests/timber_score_test.o $(TIMBER_DIR)/timber_score.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/timber_collapse_test: tests/timber_collapse_test.o $(TIMBER_DIR)/timber_collapse.o $(TIMBER_DIR)/timber_tower.o $(TIMBER_DIR)/timber_types.o $(TIMBER_DIR)/timber_rng.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/timber_rules_test: tests/timber_rules_test.o $(TIMBER_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/timber_replay_test: tests/timber_replay_test.o $(TIMBER_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The view model is LVGL-free (tests/timber_lint.sh), so it is tested here
# too; the widget and screens that use it are built only by ui/shell.
TIMBER_UI_OBJS := apps/timber/ui/timber_view.o

tests/timber_view_test: tests/timber_view_test.o $(TIMBER_UI_OBJS) $(TIMBER_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/timber_store_test: tests/timber_store_test.o $(TIMBER_APP_OBJS) $(TIMBER_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# Audio and Wave (docs/apps/WAVE.md, docs/hardware/AUDIO_HARDWARE_MAP_2026-09-13.md).
#
# core/pocketaudio is the audio layer: its policy (pocketaudio.o) is pure C
# over a backend seam and is tested against a fake; the ALSA and GPIO backend
# (pocketaudio_alsa.o) is linked only into pos-wave. apps/wave holds the view
# model, the helper client and the text rule (pure C, tested here), the ggwave
# wrapper (C++), and the LVGL screen, which is built by ui/shell (CMake).
# pos-wave is the helper: the one program that opens audio for Wave.
#
# ggwave is compiled into our own tree (tools/wave/ggwave.o), never beside its
# sources, so nothing built lands in the vendor checkout; its logging is
# compiled out because it prints every decoded payload to stderr.
AUDIO_OBJS := core/pocketaudio/pocketaudio.o
AUDIO_ALSA_OBJS := core/pocketaudio/pocketaudio_alsa.o
WAVE_DIR := apps/wave
WAVE_MODEL_OBJS := $(WAVE_DIR)/wave_view.o $(WAVE_DIR)/wave_history.o $(WAVE_DIR)/wave_preset.o \
                   $(WAVE_DIR)/wave_text.o
WAVE_OBJS := $(WAVE_MODEL_OBJS) $(WAVE_DIR)/wave_session.o $(WAVE_DIR)/wave_store.o \
             $(WAVE_DIR)/wave_ctl.o $(WAVE_DIR)/wave_layout.o
WAVE_MODEM_OBJS := $(WAVE_DIR)/wave_modem.o tools/wave/ggwave.o
POS_WAVE_OBJS := tools/wave/pos_wave.o tools/wave/wave_wav.o $(WAVE_DIR)/wave_text.o \
                 $(WAVE_DIR)/wave_spectrum.o $(WAVE_MODEM_OBJS) \
                 $(AUDIO_OBJS) $(AUDIO_ALSA_OBJS) $(PATHS_OBJS)
WAVE_TESTS := tests/pocketaudio_test tests/wave_view_test tests/wave_session_test tests/wave_modem_test \
              tests/pos-wave-testhooks tests/wave_model_test tests/wave_store_test tests/wave_layout_test \
              tests/wave_ctl_test tests/wave_sim_test tests/wave_spectrum_test
GGWAVE_CXXFLAGS := $(CXXFLAGS) -std=c++11 -DNDEBUG -DGGWAVE_DISABLE_LOG -fno-exceptions -fno-rtti \
                   -I$(GGWAVE_DIR)/include $(DEPFLAGS)
WAVE_CXXFLAGS := $(CXXFLAGS) -std=gnu++17 $(COMMON_FLAGS) -DGGWAVE_DISABLE_LOG -fno-exceptions -fno-rtti \
                 -I$(GGWAVE_DIR)/include -I$(WAVE_DIR) $(DEPFLAGS)

$(GGWAVE_DIR)/src/ggwave.cpp:
	@echo "ggwave is missing at $(GGWAVE_DIR): clone it into vendor/ggwave at the commit in" >&2
	@echo "platforms/k230/vendor_ggwave_commit.txt (docs/BUILD_ENVIRONMENT.md)." >&2
	@exit 1

tools/wave/ggwave.o: $(GGWAVE_DIR)/src/ggwave.cpp
	$(CXX) $(GGWAVE_CXXFLAGS) -c -o $@ $<

$(WAVE_DIR)/wave_modem.o: $(WAVE_DIR)/wave_modem.cpp $(GGWAVE_DIR)/src/ggwave.cpp
	$(CXX) $(WAVE_CXXFLAGS) -c -o $@ $<

$(WAVE_DIR)/%.o: $(WAVE_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(WAVE_DIR) -c -o $@ $<

tools/wave/pos_wave.o tools/wave/wave_wav.o: ALL_CFLAGS += -I$(WAVE_DIR) -Itools/wave

tools/wave/pos-wave: $(POS_WAVE_OBJS)
	$(CXX) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lasound -lm

tests/pocketaudio_test: tests/pocketaudio_test.o $(AUDIO_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# A pos-wave whose sound card and GPIO can be replaced by files
# (POS_WAVE_FAKE_AUDIO, tests/fake_audio_backend.c), so tests/
# audio_recovery_test.sh can SIGKILL a real one mid-operation and read what it
# left. As with netd and sysd, only this object carries the hook; the shipped
# tools/wave/pos-wave does not contain it, which the test checks.
tests/pos_wave_hooks.o: tools/wave/pos_wave.c
	$(CC) $(ALL_CFLAGS) -I$(WAVE_DIR) -Itools/wave -Itests -DPOS_WAVE_TEST_HOOKS=1 -c -o $@ $<

tests/pos-wave-testhooks: tests/pos_wave_hooks.o tests/fake_audio_backend.o \
                          $(filter-out tools/wave/pos_wave.o,$(POS_WAVE_OBJS))
	$(CXX) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lasound -lm

tests/wave_%_test.o: tests/wave_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(WAVE_DIR) -c -o $@ $<

tests/wave_spectrum_test: tests/wave_spectrum_test.o $(WAVE_DIR)/wave_spectrum.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/wave_view_test: tests/wave_view_test.o $(WAVE_MODEL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/wave_model_test: tests/wave_model_test.o $(WAVE_DIR)/wave_history.o $(WAVE_DIR)/wave_preset.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/wave_store_test: tests/wave_store_test.o $(WAVE_DIR)/wave_store.o $(WAVE_DIR)/wave_history.o \
                       $(WAVE_DIR)/wave_preset.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/wave_layout_test: tests/wave_layout_test.o $(WAVE_DIR)/wave_layout.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The controller against real helper processes (tests/fake_pos_wave.sh).
tests/wave_ctl_test: tests/wave_ctl_test.o $(WAVE_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The host simulator: two Waves and a simulated air path over the real modem
# (ggwave), the real event parser and the real model.
tests/wave_channel.o: tests/wave_channel.c tests/wave_channel.h
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

tests/wave_sim_test.o: ALL_CFLAGS += -Itests

tests/wave_sim_test: tests/wave_sim_test.o tests/wave_channel.o $(WAVE_MODEL_OBJS) \
                     $(WAVE_DIR)/wave_session.o $(WAVE_MODEM_OBJS)
	$(CXX) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/wave_session_test: tests/wave_session_test.o $(WAVE_DIR)/wave_session.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/wave_modem_test: tests/wave_modem_test.o $(WAVE_MODEM_OBJS) $(AUDIO_OBJS) $(PATHS_OBJS)
	$(CXX) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# Camera (docs/apps/CAMERA.md, ADR-006).
#
# core/pocketcam is the camera layer: the backend seam with the fake backend
# and the real V4L2 backend, the pixel conversion, the photo store and the
# still encoder - all pure C. pos-camera is the helper, the only program that
# opens the camera; the app's state machine, layout and helper client in
# apps/camera are LVGL-free and tested here, against the real helper on the
# fake backend. The V4L2 backend compiles here and runs only on the unit
# (docs/hardware/CAMERA_GATE.md). The screen is built by ui/shell
# (tests/camera_shell_test.sh).
#
# POCKETCAM_JPEG=1 encodes photos with libjpeg (in the K230 image and its
# sysroot; the Buildroot package sets it and depends on jpeg). Without it they
# are PPM, because this host has no libjpeg headers.
POCKETCAM_JPEG ?= 0
CAM_DIR := core/pocketcam
CAM_OBJS := $(CAM_DIR)/pocketcam.o $(CAM_DIR)/pocketcam_fake.o $(CAM_DIR)/pocketcam_v4l2.o \
            $(CAM_DIR)/pocketcam_convert.o $(CAM_DIR)/pocketcam_store.o $(CAM_DIR)/pocketcam_codec.o \
            $(CAM_DIR)/pocketcam_exif.o $(CAM_DIR)/pocketcam_image.o
CAM_LIBS :=
ifeq ($(POCKETCAM_JPEG),1)
CAM_LIBS := -ljpeg
$(CAM_DIR)/pocketcam_codec.o: ALL_CFLAGS += -DPOCKETCAM_HAVE_JPEG
$(CAM_DIR)/pocketcam_image.o: ALL_CFLAGS += -DPOCKETCAM_HAVE_JPEG
core/pocketvision/vision_share.o: ALL_CFLAGS += -DPOCKETCAM_HAVE_JPEG
tests/pocketcam_gallery_test.o: ALL_CFLAGS += -DPOCKETCAM_HAVE_JPEG
endif
CAMERA_DIR := apps/camera
CAMERA_OBJS := $(CAMERA_DIR)/camera_state.o $(CAMERA_DIR)/camera_layout.o $(CAMERA_DIR)/camera_session.o \
               $(CAMERA_DIR)/camera_gallery.o
POS_CAMERA_OBJS := tools/camera/pos_camera.o $(CAM_OBJS) $(PATHS_OBJS)
CAMERA_TESTS := tests/pocketcam_test tests/pocketcam_gallery_test tests/camera_state_test \
                tests/camera_layout_test tests/camera_session_test tests/camera_gallery_test \
                tests/pos-camera-testhooks

$(CAMERA_DIR)/%.o: $(CAMERA_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(CAMERA_DIR) -c -o $@ $<

tools/camera/pos-camera: $(POS_CAMERA_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(CAM_LIBS)

# A pos-camera that reads a pretend free space and a pretend full disk from
# its environment (POCKETCAM_TEST_FREE_BYTES, POCKETCAM_TEST_FAIL_AFTER), so
# the session test can fill the store. Only this object carries the hook.
tests/pos_camera_hooks.o: tools/camera/pos_camera.c
	$(CC) $(ALL_CFLAGS) -DPOS_CAMERA_TEST_HOOKS=1 -c -o $@ $<

tests/pos-camera-testhooks: tests/pos_camera_hooks.o $(CAM_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(CAM_LIBS)

tests/camera_%_test.o: tests/camera_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(CAMERA_DIR) -c -o $@ $<

tests/pocketcam_test: tests/pocketcam_test.o $(CAM_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(CAM_LIBS)

tests/pocketcam_gallery_test: tests/pocketcam_gallery_test.o $(CAM_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(CAM_LIBS)

tests/camera_state_test: tests/camera_state_test.o $(CAMERA_DIR)/camera_state.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/camera_layout_test: tests/camera_layout_test.o $(CAMERA_DIR)/camera_layout.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/camera_session_test: tests/camera_session_test.o $(CAMERA_DIR)/camera_session.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/camera_gallery_test: tests/camera_gallery_test.o $(CAMERA_DIR)/camera_gallery.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The camera suites again under the address and undefined-behaviour
# sanitizers, in a separate build tree so the ordinary objects are untouched.
# The helper is built with them too: the session test drives it.
CAMERA_SAN_DIR := out/camera-san
camera-san-test:
	rm -rf $(CAMERA_SAN_DIR) && mkdir -p $(CAMERA_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/camera tools/camera tests/camera_* tests/pocketcam_test.c tests/pocketcam_gallery_test.c Makefile VERSION \
	    | tar -cf - -T - | tar -xf - -C $(CAMERA_SAN_DIR)
	$(MAKE) -C $(CAMERA_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(CAMERA_TESTS)
	cd $(CAMERA_SAN_DIR) && ./tests/pocketcam_test && ./tests/pocketcam_gallery_test && ./tests/camera_state_test && \
	    ./tests/camera_layout_test && ./tests/camera_gallery_test && \
	    ./tests/camera_session_test tests/pos-camera-testhooks

# Photo (docs/apps/PHOTO.md): the library of Camera's photos as an app of its
# own. It hosts Camera's gallery (apps/camera/camera_gallery*.c) standalone
# and has no library code of its own, so its pure-C suite checks the
# standalone model and the library's delete boundary - in the store, and in
# the helper fed raw protocol lines past the app's client. The screen is built
# by ui/shell (tests/photo_shell_test.sh).
PHOTO_TESTS := tests/photo_library_test

tests/photo_library_test.o: tests/photo_library_test.c
	$(CC) $(ALL_CFLAGS) -I$(CAMERA_DIR) -c -o $@ $<

tests/photo_library_test: tests/photo_library_test.o $(CAMERA_DIR)/camera_gallery.o $(CAM_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(CAM_LIBS)

photo-test: $(PHOTO_TESTS) tests/pos-camera-testhooks
	./tests/photo_library_test tests/pos-camera-testhooks
	bash tests/photo_lint.sh

# Photo's suite and the Camera library suites it shares code with, under the
# address and undefined-behaviour sanitizers (the helper built the same way).
PHOTO_SAN_DIR := out/photo-san
photo-san-test:
	rm -rf $(PHOTO_SAN_DIR) && mkdir -p $(PHOTO_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/camera apps/photo tools/camera tests/camera_* \
	    tests/photo_* tests/pocketcam_test.c tests/pocketcam_gallery_test.c Makefile VERSION \
	    | tar -cf - -T - | tar -xf - -C $(PHOTO_SAN_DIR)
	$(MAKE) -C $(PHOTO_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(PHOTO_TESTS) $(CAMERA_TESTS)
	cd $(PHOTO_SAN_DIR) && ASAN_OPTIONS=detect_leaks=1 ./tests/photo_library_test tests/pos-camera-testhooks && \
	    ./tests/camera_gallery_test && ./tests/pocketcam_gallery_test && \
	    ./tests/camera_session_test tests/pos-camera-testhooks

# Vision (docs/apps/VISION.md): the camera's live picture with what the KPU
# finds in it, tracked and counted.
#
# core/pocketvision is the pipeline after the detector: decode, suppression,
# tracks, the counting line and the frame-to-picture geometry - pure C, no
# allocation, tested here. The detector is behind vision_kpu.h:
# vision_kpu_fake.c on a host (a scripted tensor of the detector's shape),
# vision_kpu_nncase.cpp on the K230 (POCKETVISION_KPU=1: the nncase runtime
# and AI2D from the pinned SDK's sysroot, C++, linked into the helper only).
# pos-vision is the helper, the only program that opens the camera (through
# core/pocketcam, Camera's own layer, unchanged but for the planar BGR
# format) or the detector. apps/vision holds the app's state, layout and
# helper client (pure C, tested here); the screen is built by ui/shell.
POCKETVISION_KPU ?= 0
VISION_DIR := core/pocketvision
VISION_CORE_OBJS := $(VISION_DIR)/vision_decode.o $(VISION_DIR)/vision_nms.o $(VISION_DIR)/vision_track.o \
                    $(VISION_DIR)/vision_line.o $(VISION_DIR)/vision_traffic.o $(VISION_DIR)/vision_geom.o \
                    $(VISION_DIR)/vision_labels.o $(VISION_DIR)/vision_pixels.o $(VISION_DIR)/vision_range.o \
                    $(VISION_DIR)/vision_window.o $(VISION_DIR)/vision_text.o $(VISION_DIR)/vision_face.o \
                    $(VISION_DIR)/vision_embed.o $(VISION_DIR)/vision_swatch.o $(VISION_DIR)/vision_seg.o \
                    $(VISION_DIR)/vision_share.o
ifeq ($(POCKETVISION_KPU),1)
VISION_KPU_OBJS := $(VISION_DIR)/vision_kpu_nncase.o
VISION_LINK := $(CXX)
# The runtime's static libraries as the vendor's own programs link them
# (package/yolo/CMakeLists.txt, package/ai2d_kpu/Makefile): the three in a
# group, since they refer to one another; libmmz for the shared pool.
VISION_LIBS := -Wl,--start-group -lNncase.Runtime.Native -lnncase.rt_modules.k230 -lfunctional_k230 \
               -Wl,--end-group -lmmz -lpthread -ldl
else
VISION_KPU_OBJS := $(VISION_DIR)/vision_kpu_fake.o
VISION_LINK := $(CC)
VISION_LIBS :=
endif
VISION_APP_DIR := apps/vision
VISION_APP_OBJS := $(VISION_APP_DIR)/vision_session.o $(VISION_APP_DIR)/vision_model.o \
                   $(VISION_APP_DIR)/vision_layout.o $(VISION_APP_DIR)/vision_settings.o $(VISION_APP_DIR)/vision_trails.o \
                   $(VISION_APP_DIR)/vision_keys.o
POS_VISION_OBJS := tools/vision/pos_vision.o $(VISION_CORE_OBJS) $(VISION_DIR)/vision_share_worker.o $(VISION_KPU_OBJS) $(CAM_OBJS) $(PATHS_OBJS)
VISION_TESTS := tests/vision_decode_test tests/vision_track_test tests/vision_traffic_test tests/vision_pixels_test \
                tests/vision_geom_test tests/vision_model_test tests/vision_session_test tests/vision_settings_test \
                tests/vision_range_test tests/vision_window_test tests/vision_text_test tests/vision_face_test \
                tests/vision_embed_test tests/vision_keys_test tests/vision_swatch_test tests/vision_seg_test \
                tests/vision_remote_test tests/vision_labels_test

# The one C++ file: -Wno-multichar as the vendor builds against these headers
# (a four-character constant in the runtime's own header).
# SEGMENT's upsampling and argmax are loops for the vectoriser (vision_seg.h):
# -O3 everywhere, and on the K230 the flags the unit B measurement was made
# with (150 ms scalar, 9.8 ms vectorised).
ifeq ($(POCKETVISION_KPU),1)
VISION_SEG_CFLAGS ?= -O3 -mcpu=c908v -mtune=c908 -mrvv-v0p10-compatible -mrvv-auto-vectorize -Wno-maybe-uninitialized
else
VISION_SEG_CFLAGS ?= -O3
endif
$(VISION_DIR)/vision_seg.o: $(VISION_DIR)/vision_seg.c
	$(CC) $(ALL_CFLAGS) $(VISION_SEG_CFLAGS) -c -o $@ $<

$(VISION_DIR)/vision_kpu_nncase.o: $(VISION_DIR)/vision_kpu_nncase.cpp
	$(CXX) $(CXXFLAGS) -std=gnu++17 $(COMMON_FLAGS) $(DEPFLAGS) -I$(VISION_DIR) -Wno-multichar -c -o $@ $<

$(VISION_APP_DIR)/%.o: $(VISION_APP_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(VISION_APP_DIR) -c -o $@ $<

tools/vision/pos-vision: $(POS_VISION_OBJS)
	$(VISION_LINK) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(CAM_LIBS) $(VISION_LIBS) -lpthread -lm

tests/vision_%_test.o: tests/vision_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(VISION_APP_DIR) -c -o $@ $<

tests/vision_decode_test: tests/vision_decode_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# A model's own class names: the sidecar's parser and which list names a model.
tests/vision_labels_test: tests/vision_labels_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm
tests/vision_track_test: tests/vision_track_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# The traffic counts and the two-line speed, on a fed clock.
tests/vision_traffic_test: tests/vision_traffic_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# The detection range's presets, zoom window and merge; the recent window.
tests/vision_range_test: tests/vision_range_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/vision_window_test: tests/vision_window_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# The text regions and the line reader on synthetic maps and scores.
tests/vision_text_test: tests/vision_text_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# The face decoder on outputs made as the model says a face.
tests/vision_face_test: tests/vision_face_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# The face alignment, the comparison and the owner's text form.
tests/vision_embed_test: tests/vision_embed_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# The pixel modes on synthetic pictures.
tests/vision_pixels_test: tests/vision_pixels_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# COLOR's reading and its filter on synthetic pictures.
tests/vision_swatch_test: tests/vision_swatch_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/vision_seg_test: tests/vision_seg_test.o $(VISION_CORE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# The geometry against the converter that draws the picture.
tests/vision_geom_test: tests/vision_geom_test.o $(VISION_CORE_OBJS) $(CAM_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(CAM_LIBS) -lm

# The keyboard's moves over the buttons as laid out.
tests/vision_keys_test: tests/vision_keys_test.o $(VISION_APP_DIR)/vision_keys.o $(VISION_APP_DIR)/vision_layout.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/vision_model_test: tests/vision_model_test.o $(VISION_APP_OBJS) $(VISION_DIR)/vision_labels.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The helper client against the real helper on the fake camera and the fake
# detector.
tests/vision_session_test: tests/vision_session_test.o $(VISION_APP_DIR)/vision_session.o \
                           $(VISION_APP_DIR)/vision_settings.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The settings: the file format, refusals, and the store on a scratch state
# directory.
tests/vision_settings_test: tests/vision_settings_test.o $(VISION_APP_DIR)/vision_settings.o \
                            $(VISION_APP_DIR)/vision_store.o $(VISION_DIR)/vision_labels.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# What Vision answers a paired companion's gateway, and the shared picture's
# bounds (apps/vision/vision_remote.h, core/pocketvision/vision_share.h).
tests/vision_remote_test: tests/vision_remote_test.o $(VISION_APP_DIR)/vision_remote.o $(VISION_APP_OBJS) \
                          $(VISION_DIR)/vision_labels.o $(VISION_DIR)/vision_share.o $(VISION_DIR)/vision_share_worker.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(CAM_LIBS) -lcjson -lpthread -lm

VISION_TEST_RUN = ./tests/vision_decode_test && ./tests/vision_labels_test && ./tests/vision_track_test && ./tests/vision_traffic_test && \
                  ./tests/vision_pixels_test && ./tests/vision_swatch_test && ./tests/vision_seg_test && ./tests/vision_geom_test && ./tests/vision_model_test && \
                  ./tests/vision_settings_test && ./tests/vision_range_test && ./tests/vision_window_test && \
                  ./tests/vision_text_test && ./tests/vision_face_test && ./tests/vision_embed_test && \
                  ./tests/vision_keys_test && ./tests/vision_remote_test && ./tests/vision_session_test tools/vision/pos-vision

vision-test: $(VISION_TESTS) tools/vision/pos-vision
	$(VISION_TEST_RUN)
	bash tests/vision_lint.sh

# The Vision suites again under the address and undefined-behaviour
# sanitizers, in a separate tree; the helper is built with them too.
VISION_SAN_DIR := out/vision-san
vision-san-test:
	rm -rf $(VISION_SAN_DIR) && mkdir -p $(VISION_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/vision tools/vision tests/vision_* Makefile VERSION \
	    | tar -cf - -T - | tar -xf - -C $(VISION_SAN_DIR)
	$(MAKE) -C $(VISION_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(VISION_TESTS) tools/vision/pos-vision
	cd $(VISION_SAN_DIR) && ASAN_OPTIONS=detect_leaks=1 $(VISION_TEST_RUN)

# Recorder (docs/apps/RECORDER.md, ADR-010 accepted).
#
# pos-record is the Recorder's helper, the only program that opens audio or
# writes a recording for it. It links core/pocketaudio - the same audio layer
# pos-wave uses, unchanged: its lock, route, start-up discard and bounded
# waits - and core/pocketwav, the WAV container. tools/recorder holds the
# signal processing, the crash-safe recording file and the record/play steps;
# apps/recorder the app's state machine, helper client, folder and view model
# (pure C, tested here) and the screen, which is built by ui/shell (CMake).
# The shell links pocketwav for the list but never pocketaudio or alsa-lib.
WAV_OBJS := core/pocketwav/pocketwav.o
REC_DIR := apps/recorder
REC_TOOL_DIR := tools/recorder
REC_CORE_OBJS := $(REC_TOOL_DIR)/rec_dsp.o $(REC_TOOL_DIR)/rec_file.o $(REC_TOOL_DIR)/rec_engine.o \
                 $(REC_DIR)/rec_names.o $(WAV_OBJS)
POS_RECORD_OBJS := $(REC_TOOL_DIR)/pos_record.o $(REC_CORE_OBJS) $(AUDIO_OBJS) $(AUDIO_ALSA_OBJS) \
                   $(PATHS_OBJS)
REC_APP_OBJS := $(REC_DIR)/rec_state.o $(REC_DIR)/rec_session.o $(REC_DIR)/rec_store.o \
                $(REC_DIR)/rec_view.o $(REC_DIR)/rec_ctl.o $(REC_DIR)/rec_names.o $(WAV_OBJS) $(PATHS_OBJS)
REC_TESTS := tests/rec_wav_test tests/rec_dsp_test tests/rec_names_test tests/rec_file_test \
             tests/rec_engine_test tests/rec_state_test tests/rec_view_test tests/rec_store_test \
             tests/rec_session_test tests/rec_ctl_test tests/pos-record-testhooks

$(REC_DIR)/%.o: $(REC_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(REC_DIR) -c -o $@ $<

$(REC_TOOL_DIR)/%.o: $(REC_TOOL_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(REC_DIR) -I$(REC_TOOL_DIR) -c -o $@ $<

tools/recorder/pos-record: $(POS_RECORD_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lasound -lm

# A pos-record whose sound card is files (POS_RECORD_FAKE_AUDIO, the same
# tests/fake_audio_backend.c pos-wave's tests use), whose free space is read
# from a file (POS_RECORD_FREE_FILE) and whose disk fills up on request
# (POS_RECORD_FAIL_AFTER). Only this object carries the hooks; the shipped
# tools/recorder/pos-record does not, which tests/rec_tool_test.sh checks.
tests/pos_record_hooks.o: tools/recorder/pos_record.c
	$(CC) $(ALL_CFLAGS) -I$(REC_DIR) -I$(REC_TOOL_DIR) -Itests -DPOS_RECORD_TEST_HOOKS=1 -c -o $@ $<

tests/pos-record-testhooks: tests/pos_record_hooks.o tests/fake_audio_backend.o \
                            $(filter-out $(REC_TOOL_DIR)/pos_record.o,$(POS_RECORD_OBJS))
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lasound -lm

tests/rec_%_test.o: tests/rec_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(REC_DIR) -I$(REC_TOOL_DIR) -c -o $@ $<

tests/rec_wav_test: tests/rec_wav_test.o $(WAV_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/rec_dsp_test: tests/rec_dsp_test.o $(REC_TOOL_DIR)/rec_dsp.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/rec_names_test: tests/rec_names_test.o $(REC_DIR)/rec_names.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/rec_file_test: tests/rec_file_test.o $(REC_TOOL_DIR)/rec_file.o $(REC_DIR)/rec_names.o $(WAV_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The record and play steps against the real pocketaudio over a scripted
# backend (short reads, timeouts, overruns, failures, slow reads).
tests/rec_engine_test: tests/rec_engine_test.o $(REC_CORE_OBJS) $(AUDIO_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/rec_state_test: tests/rec_state_test.o $(REC_DIR)/rec_state.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/rec_view_test: tests/rec_view_test.o $(REC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/rec_store_test: tests/rec_store_test.o $(REC_DIR)/rec_store.o $(REC_DIR)/rec_names.o $(WAV_OBJS) \
                      $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The helper client against a scripted fake (tests/fake_pos_record.sh) and
# the real helper over the fake sound card.
tests/rec_session_test: tests/rec_session_test.o $(REC_DIR)/rec_session.o $(REC_DIR)/rec_names.o \
                        $(WAV_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/rec_ctl_test: tests/rec_ctl_test.o $(REC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

REC_TEST_RUN = ./tests/rec_wav_test && ./tests/rec_dsp_test && ./tests/rec_names_test && \
               ./tests/rec_file_test && ./tests/rec_engine_test && ./tests/rec_state_test && \
               TZ=UTC ./tests/rec_view_test && TZ=UTC ./tests/rec_store_test && \
               ./tests/rec_session_test tests/fake_pos_record.sh tests/pos-record-testhooks && \
               TZ=UTC ./tests/rec_ctl_test tests/pos-record-testhooks tests/fake_pos_record.sh

recorder-test: $(REC_TESTS) tools/recorder/pos-record
	$(REC_TEST_RUN)
	bash tests/rec_tool_test.sh
	bash tests/recorder_lint.sh

# The recorder suites again under the address and undefined-behaviour
# sanitizers (leak checking included), in a separate tree so the ordinary
# objects are untouched. The helper is built with them too: the session and
# controller tests drive it.
RECORDER_SAN_DIR := out/recorder-san
recorder-san-test:
	rm -rf $(RECORDER_SAN_DIR) && mkdir -p $(RECORDER_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/recorder tools/recorder tests/rec_* \
	    tests/fake_pos_record.sh tests/fake_audio_backend.* tests/pos-record* Makefile VERSION \
	    | grep -v 'tests/pos-record-testhooks$$' | tar -cf - -T - | tar -xf - -C $(RECORDER_SAN_DIR)
	$(MAKE) -C $(RECORDER_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(REC_TESTS)
	cd $(RECORDER_SAN_DIR) && ASAN_OPTIONS=detect_leaks=1 $(REC_TEST_RUN)

# MP3 (docs/apps/MP3.md). pos-mp3 is the MP3 app's helper, the only program
# that decodes a track or opens audio for it, on the unchanged
# core/pocketaudio - the shape of ADR-010. Its decoder is FFmpeg on the image
# (MP3_FFMPEG=1: libavformat, libavcodec, libswresample and libavutil, which
# the image and its sysroot already carry - Buildroot selects FFmpeg for
# OpenCV; the Buildroot package sets it and depends on ffmpeg). Anywhere else
# it is a WAV-only decoder, because this host has no FFmpeg headers, so the
# real helper still runs end to end on a host over the file-backed sound
# card. apps/mp3 holds the app's helper client, player, controller, library
# and view model, all LVGL-free and tested here; the screen is built by
# ui/shell (tests/mp3_shell_test.sh).
MP3_FFMPEG ?= 0
MP3_FFMPEG_CFLAGS ?=
MP3_FFMPEG_LIBS ?= -lavformat -lavcodec -lswresample -lavutil
MP3_DIR := apps/mp3
MP3_TOOL_DIR := tools/mp3
MP3_DEC_WAV_OBJS := $(MP3_TOOL_DIR)/mp3_decoder_wav.o $(MP3_TOOL_DIR)/mp3_dec_text.o $(WAV_OBJS)
ifeq ($(MP3_FFMPEG),1)
MP3_DEC_OBJS := $(MP3_TOOL_DIR)/mp3_decoder_ffmpeg.o $(MP3_TOOL_DIR)/mp3_dec_text.o
MP3_DEC_LIBS := $(MP3_FFMPEG_LIBS)
else
MP3_DEC_OBJS := $(MP3_DEC_WAV_OBJS)
MP3_DEC_LIBS :=
endif
POS_MP3_OBJS := $(MP3_TOOL_DIR)/pos_mp3.o $(MP3_TOOL_DIR)/mp3_vis.o $(MP3_DEC_OBJS) $(AUDIO_OBJS) \
                $(AUDIO_ALSA_OBJS) $(PATHS_OBJS)
MP3_APP_OBJS := $(MP3_DIR)/mp3_session.o $(MP3_DIR)/mp3_player.o $(MP3_DIR)/mp3_library.o \
                $(MP3_DIR)/mp3_ctl.o $(MP3_DIR)/mp3_view.o $(MP3_DIR)/mp3_prefs.o $(MP3_DIR)/mp3_viz.o \
                $(PATHS_OBJS)
MP3_TESTS := tests/mp3_decoder_test tests/mp3_library_test tests/mp3_session_test tests/mp3_ctl_test \
             tests/pos-mp3-testhooks

$(MP3_DIR)/%.o: $(MP3_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(MP3_DIR) -c -o $@ $<

$(MP3_TOOL_DIR)/%.o: $(MP3_TOOL_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(MP3_DIR) -I$(MP3_TOOL_DIR) \
	    $(if $(filter 1,$(MP3_FFMPEG)),-DMP3_HAVE_FFMPEG $(MP3_FFMPEG_CFLAGS)) -c -o $@ $<

tools/mp3/pos-mp3: $(POS_MP3_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lasound $(MP3_DEC_LIBS) -lm

# A pos-mp3 whose sound card is files (POS_MP3_FAKE_AUDIO, the same
# tests/fake_audio_backend.c pos-wave's and pos-record's tests use), whose
# decoder fails on request (POS_MP3_FAIL_AT_MS, POS_MP3_FAIL_KIND) and opens
# files slowly on request (POS_MP3_OPEN_DELAY_MS). Always the WAV decoder.
# Only this object carries the hooks; tests/mp3_lint.sh checks that
# tools/mp3/pos-mp3 does not.
tests/pos_mp3_hooks.o: tools/mp3/pos_mp3.c
	$(CC) $(ALL_CFLAGS) -I$(MP3_DIR) -I$(MP3_TOOL_DIR) -Itests -DPOS_MP3_TEST_HOOKS=1 -c -o $@ $<

tests/pos-mp3-testhooks: tests/pos_mp3_hooks.o $(MP3_TOOL_DIR)/mp3_vis.o tests/fake_audio_backend.o \
                         $(MP3_DEC_WAV_OBJS) \
                         $(AUDIO_OBJS) $(AUDIO_ALSA_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lasound -lm

tests/mp3_%_test.o: tests/mp3_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(MP3_DIR) -I$(MP3_TOOL_DIR) -c -o $@ $<

tests/mp3_decoder_test: tests/mp3_decoder_test.o $(MP3_DEC_WAV_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/mp3_library_test: tests/mp3_library_test.o $(MP3_DIR)/mp3_library.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -pthread

tests/mp3_session_test: tests/mp3_session_test.o $(MP3_DIR)/mp3_session.o $(WAV_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/mp3_ctl_test: tests/mp3_ctl_test.o $(MP3_APP_OBJS) $(WAV_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -pthread -lm

MP3_TEST_RUN = ./tests/mp3_decoder_test && ./tests/mp3_library_test && \
               ./tests/mp3_session_test tests/fake_pos_mp3.sh tests/pos-mp3-testhooks && \
               ./tests/mp3_ctl_test tests/pos-mp3-testhooks tests/fake_pos_mp3.sh

mp3-test: $(MP3_TESTS) tools/mp3/pos-mp3
	$(MP3_TEST_RUN)
	bash tests/mp3_lint.sh

# The MP3 suites again under the address and undefined-behaviour sanitizers
# (leak checking included), in a separate tree so the ordinary objects are
# untouched. The helper is built with them too: the session and controller
# tests drive it.
MP3_SAN_DIR := out/mp3-san
mp3-san-test:
	rm -rf $(MP3_SAN_DIR) && mkdir -p $(MP3_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/mp3 tools/mp3 tests/mp3_* \
	    tests/fake_pos_mp3.sh tests/fake_audio_backend.* Makefile VERSION \
	    | tar -cf - -T - | tar -xf - -C $(MP3_SAN_DIR)
	$(MAKE) -C $(MP3_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(MP3_TESTS)
	cd $(MP3_SAN_DIR) && ASAN_OPTIONS=detect_leaks=1 $(MP3_TEST_RUN)

# Video (docs/apps/VIDEO.md, ADR-012 proposed).
#
# pos-video is the Video app's helper, the only program that opens a video
# file, the hardware video decoder or - for a video's sound - the sound card
# for it. tools/video holds the player engine (the clock, pacing, the picture
# slots, and a sound thread on the unchanged core/pocketaudio) and its two
# decoding backends: the fake one (a scripted text "video", every host) and
# FFmpeg (POCKETVIDEO_FFMPEG=1: libavformat, libavcodec, libswscale and
# libswresample as the image already ships them, with the K230's hardware
# H.264 decoder; in its sysroot, so the Buildroot package sets it). This host
# has no FFmpeg headers, so a host build has only the fake backend and says
# so. apps/video holds the app's state machine, layout, folder list and
# helper client (pure C, tested here, against the real helper on the fake
# backend); the screen is built by ui/shell. The shell links no FFmpeg, no
# pocketaudio and no alsa-lib.
POCKETVIDEO_FFMPEG ?= 0
VIDEO_DIR := apps/video
VIDEO_TOOL_DIR := tools/video
ifeq ($(POCKETVIDEO_FFMPEG),1)
VIDEO_FFMPEG_OBJS := $(VIDEO_TOOL_DIR)/video_backend_ffmpeg.o
VIDEO_FFMPEG_CFLAGS := -DPOCKETVIDEO_HAVE_FFMPEG=1
VIDEO_FFMPEG_LIBS := -lavformat -lavcodec -lswscale -lswresample -lavutil
else
VIDEO_FFMPEG_OBJS :=
VIDEO_FFMPEG_CFLAGS :=
VIDEO_FFMPEG_LIBS :=
endif
VIDEO_PLAYER_OBJS := $(VIDEO_TOOL_DIR)/video_player.o $(VIDEO_TOOL_DIR)/video_backend_fake.o \
                     $(VIDEO_FFMPEG_OBJS)
POS_VIDEO_OBJS := $(VIDEO_TOOL_DIR)/pos_video.o $(VIDEO_PLAYER_OBJS) $(AUDIO_OBJS) $(AUDIO_ALSA_OBJS) \
                  $(PATHS_OBJS)
VIDEO_APP_OBJS := $(VIDEO_DIR)/video_state.o $(VIDEO_DIR)/video_session.o $(VIDEO_DIR)/video_files.o \
                  $(VIDEO_DIR)/video_layout.o
VIDEO_TESTS := tests/video_files_test tests/video_layout_test tests/video_state_test \
               tests/video_player_test tests/video_session_test tests/pos-video-testhooks

$(VIDEO_DIR)/%.o: $(VIDEO_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(VIDEO_DIR) -c -o $@ $<

$(VIDEO_TOOL_DIR)/%.o: $(VIDEO_TOOL_DIR)/%.c
	$(CC) $(ALL_CFLAGS) $(VIDEO_FFMPEG_CFLAGS) -I$(VIDEO_DIR) -I$(VIDEO_TOOL_DIR) -c -o $@ $<

tools/video/pos-video: $(POS_VIDEO_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(VIDEO_FFMPEG_LIBS) -lasound -lpthread -lm

# A pos-video whose sound card is files that pace like a device
# (POS_VIDEO_FAKE_AUDIO, tests/fake_audio_backend.c) or absent
# (POS_VIDEO_NO_AUDIO). Only this object carries the hooks; the shipped
# tools/video/pos-video does not, which tests/video_lint.sh checks.
tests/pos_video_hooks.o: tools/video/pos_video.c
	$(CC) $(ALL_CFLAGS) $(VIDEO_FFMPEG_CFLAGS) -I$(VIDEO_DIR) -I$(VIDEO_TOOL_DIR) -Itests \
	    -DPOS_VIDEO_TEST_HOOKS=1 -c -o $@ $<

tests/pos-video-testhooks: tests/pos_video_hooks.o tests/fake_audio_backend.o \
                           $(filter-out $(VIDEO_TOOL_DIR)/pos_video.o,$(POS_VIDEO_OBJS))
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(VIDEO_FFMPEG_LIBS) -lasound -lpthread -lm

tests/video_%_test.o: tests/video_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(VIDEO_DIR) -I$(VIDEO_TOOL_DIR) -Itests -c -o $@ $<

tests/video_files_test: tests/video_files_test.o $(VIDEO_DIR)/video_files.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/video_layout_test: tests/video_layout_test.o $(VIDEO_DIR)/video_layout.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/video_state_test: tests/video_state_test.o $(VIDEO_DIR)/video_state.o $(VIDEO_DIR)/video_files.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The engine against the fake backend and the file-backed sound card, in
# process, on its own clock.
tests/video_player_test: tests/video_player_test.o $(VIDEO_PLAYER_OBJS) tests/fake_audio_backend.o \
                         $(AUDIO_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(VIDEO_FFMPEG_LIBS) -lpthread -lm

# The helper client against the real helper (fake backend, fake sound card).
tests/video_session_test: tests/video_session_test.o $(VIDEO_DIR)/video_session.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

VIDEO_TEST_RUN = ./tests/video_files_test && ./tests/video_layout_test && ./tests/video_state_test && \
                 ./tests/video_player_test && ./tests/video_session_test tests/pos-video-testhooks

video-test: $(VIDEO_TESTS) tools/video/pos-video
	$(VIDEO_TEST_RUN)
	bash tests/video_lint.sh

# The video suites again under the address and undefined-behaviour
# sanitizers (leak checking included), in a separate tree so the ordinary
# objects are untouched; the helper is built with them too, since the
# session test drives it. The thread sanitizer run is video-tsan-test.
VIDEO_SAN_DIR := out/video-san
video-san-test:
	rm -rf $(VIDEO_SAN_DIR) && mkdir -p $(VIDEO_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/video tools/video tests/video_* \
	    tests/fake_audio_backend.* tests/pos-video* Makefile VERSION \
	    | grep -v 'tests/pos-video-testhooks$$' | tar -cf - -T - | tar -xf - -C $(VIDEO_SAN_DIR)
	$(MAKE) -C $(VIDEO_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(VIDEO_TESTS)
	cd $(VIDEO_SAN_DIR) && ASAN_OPTIONS=detect_leaks=1 $(VIDEO_TEST_RUN)

# The engine's two threads (the main loop and the sound thread) under the
# thread sanitizer.
VIDEO_TSAN_DIR := out/video-tsan
video-tsan-test:
	rm -rf $(VIDEO_TSAN_DIR) && mkdir -p $(VIDEO_TSAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/video tools/video tests/video_* \
	    tests/fake_audio_backend.* Makefile VERSION | tar -cf - -T - | tar -xf - -C $(VIDEO_TSAN_DIR)
	$(MAKE) -C $(VIDEO_TSAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    CFLAGS="-O1 -g -fsanitize=thread" LDFLAGS="-fsanitize=thread" tests/video_player_test
	cd $(VIDEO_TSAN_DIR) && ./tests/video_player_test

# Terminal (docs/apps/TERMINAL.md). A real shell on a pseudo-terminal, in the
# Doors shell's own process: no helper. apps/terminal holds the VT screen and
# parser (term_screen), the key encoding (term_keys), the PTY and the shell's
# process lifecycle (term_pty) and the two joined (term_session), all
# LVGL-free and tested here - the session test against the real /bin/sh on a
# real PTY. The screen is built by ui/shell (tests/terminal_shell_test.sh).
TERMINAL_DIR := apps/terminal
TERMINAL_OBJS := $(TERMINAL_DIR)/term_screen.o $(TERMINAL_DIR)/term_keys.o \
                 $(TERMINAL_DIR)/term_pty.o $(TERMINAL_DIR)/term_session.o
TERMINAL_TESTS := tests/term_screen_test tests/term_keys_test tests/term_clip_test tests/term_session_test

$(TERMINAL_DIR)/%.o: $(TERMINAL_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(TERMINAL_DIR) -c -o $@ $<

tests/term_%_test.o: tests/term_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(TERMINAL_DIR) -c -o $@ $<

tests/term_screen_test: tests/term_screen_test.o $(TERMINAL_DIR)/term_screen.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/term_keys_test: tests/term_keys_test.o $(TERMINAL_DIR)/term_keys.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/term_clip_test: tests/term_clip_test.o $(TERMINAL_DIR)/term_clip.o $(TERMINAL_DIR)/term_screen.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/term_session_test: tests/term_session_test.o $(TERMINAL_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

TERMINAL_TEST_RUN = ./tests/term_screen_test && ./tests/term_keys_test && ./tests/term_clip_test && \
                    ./tests/term_session_test

terminal-test: $(TERMINAL_TESTS)
	$(TERMINAL_TEST_RUN)
	bash tests/terminal_lint.sh

# The Terminal suites again under the address and undefined-behaviour
# sanitizers (leak checking included), in a separate tree.
TERMINAL_SAN_DIR := out/terminal-san
terminal-san-test:
	rm -rf $(TERMINAL_SAN_DIR) && mkdir -p $(TERMINAL_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/terminal tests/term_* Makefile VERSION \
	    | tar -cf - -T - | tar -xf - -C $(TERMINAL_SAN_DIR)
	$(MAKE) -C $(TERMINAL_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(TERMINAL_TESTS)
	cd $(TERMINAL_SAN_DIR) && ASAN_OPTIONS=detect_leaks=1 $(TERMINAL_TEST_RUN)

# Zabbix (docs/apps/ZABBIX.md, ADR-007 accepted).
#
# core/zabbix is the Zabbix viewer's client layer, all pure C: the bounded
# model and the app/helper line protocol (the only two parts the shell links),
# and, for the helper alone, the JSON-RPC requests and their parsing (cJSON),
# the configuration and its secret, the connection state machine, the
# deterministic fake server and the libcurl transport. pos-zabbix is the
# helper, the only program that opens a connection to a Zabbix server; the
# app's helper client and presentation logic in apps/zabbix are LVGL-free and
# tested here, against the real helper on the fake backend. The screen is
# built by ui/shell (tests/zabbix_shell_test.sh).
#
# ZABBIX_CURL=1 builds the real transport with libcurl (in the K230 image with
# OpenSSL, and in its sysroot; the Buildroot package sets it and depends on
# libcurl). Without it pos-zabbix has only the fake backend and says so,
# because this host has no libcurl headers. ZABBIX_CURL_CFLAGS and
# ZABBIX_CURL_LIBS point a host build at headers and a library of its own
# (tests/zabbix_http_test.sh, docs/apps/ZABBIX.md "Validation").
ZABBIX_CURL ?= 0
ZABBIX_CURL_CFLAGS ?=
ZABBIX_CURL_LIBS ?= -lcurl
# The mock server speaks TLS when this host has the OpenSSL headers.
ZABBIX_MOCK_TLS ?= $(shell printf '\043include <openssl/ssl.h>\n' | $(CC) -E - >/dev/null 2>&1 && echo 1 || echo 0)
ZBX_DIR := core/zabbix
ZBX_APP_OBJS := $(ZBX_DIR)/zbx_model.o $(ZBX_DIR)/zbx_proto.o
ZBX_LIBS := -lcjson -lm
# The transport is one source built two ways, under two object names, so a
# tree that has been built both ways can never link the wrong one.
ifeq ($(ZABBIX_CURL),1)
ZBX_HTTP_OBJ := $(ZBX_DIR)/zbx_http_curl.o
$(ZBX_HTTP_OBJ): ALL_CFLAGS += -DZBX_HAVE_CURL $(ZABBIX_CURL_CFLAGS)
ZBX_LIBS += $(ZABBIX_CURL_LIBS)
else
ZBX_HTTP_OBJ := $(ZBX_DIR)/zbx_http_none.o
endif
ZBX_OBJS := $(ZBX_APP_OBJS) $(ZBX_DIR)/zbx_api.o $(ZBX_DIR)/zbx_fake.o $(ZBX_DIR)/zbx_config.o \
            $(ZBX_DIR)/zbx_client.o $(ZBX_DIR)/zbx_settings.o $(ZBX_HTTP_OBJ)

$(ZBX_DIR)/zbx_http_none.o: $(ZBX_DIR)/zbx_http_curl.c
	$(CC) $(ALL_CFLAGS) -c -o $@ $<
ZBX_MOCK_OBJS := tools/zabbix/pos_zabbix_mock.o $(ZBX_DIR)/zbx_fake.o $(ZBX_DIR)/zbx_api.o \
                 $(ZBX_APP_OBJS)
ZBX_MOCK_LIBS := -lcjson -lm
ifeq ($(ZABBIX_MOCK_TLS),1)
tools/zabbix/pos_zabbix_mock.o: ALL_CFLAGS += -DZBX_MOCK_TLS
ZBX_MOCK_LIBS += -lssl -lcrypto
endif
ZABBIX_DIR := apps/zabbix
ZABBIX_OBJS := $(ZABBIX_DIR)/zabbix_session.o $(ZABBIX_DIR)/zabbix_view.o
POS_ZABBIX_OBJS := tools/zabbix/pos_zabbix.o $(ZBX_OBJS) $(PATHS_OBJS) $(LOG_OBJS)
ZABBIX_TESTS := tests/zbx_model_test tests/zbx_proto_test tests/zbx_api_test tests/zbx_config_test \
                tests/zbx_client_test tests/zbx_settings_test tests/zabbix_view_test \
                tests/zabbix_session_test tools/zabbix/pos-zabbix-mock

$(ZABBIX_DIR)/%.o: $(ZABBIX_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(ZABBIX_DIR) -c -o $@ $<

tools/zabbix/pos-zabbix: $(POS_ZABBIX_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(ZBX_LIBS)

tools/zabbix/pos-zabbix-mock: $(ZBX_MOCK_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(ZBX_MOCK_LIBS)

tests/zbx_%_test.o: tests/zbx_%_test.c
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

tests/zabbix_%_test.o: tests/zabbix_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(ZABBIX_DIR) -c -o $@ $<

tests/zbx_model_test: tests/zbx_model_test.o $(ZBX_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/zbx_proto_test: tests/zbx_proto_test.o $(ZBX_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/zbx_api_test: tests/zbx_api_test.o $(ZBX_APP_OBJS) $(ZBX_DIR)/zbx_api.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lcjson -lm

tests/zbx_config_test: tests/zbx_config_test.o $(ZBX_APP_OBJS) $(ZBX_DIR)/zbx_config.o \
                       $(ZBX_DIR)/zbx_fake.o $(ZBX_DIR)/zbx_api.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lcjson -lm

tests/zbx_client_test: tests/zbx_client_test.o $(ZBX_OBJS) $(PATHS_OBJS) $(LOG_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(ZBX_LIBS)

tests/zbx_settings_test: tests/zbx_settings_test.o $(ZBX_OBJS) $(PATHS_OBJS) $(LOG_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(ZBX_LIBS)

tests/zabbix_view_test: tests/zabbix_view_test.o $(ZABBIX_DIR)/zabbix_view.o $(ZBX_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/zabbix_session_test: tests/zabbix_session_test.o $(ZABBIX_OBJS) $(ZBX_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The Zabbix suites again under the address and undefined-behaviour
# sanitizers, in a separate build tree so the ordinary objects are untouched.
# The helper is built with them too: the session test drives it.
ZABBIX_SAN_DIR := out/zabbix-san
zabbix-san-test:
	rm -rf $(ZABBIX_SAN_DIR) && mkdir -p $(ZABBIX_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/zabbix tools/zabbix tests/zbx_* tests/zabbix_* Makefile VERSION \
	    | tar -cf - -T - | tar -xf - -C $(ZABBIX_SAN_DIR)
	$(MAKE) -C $(ZABBIX_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    ZABBIX_CURL=$(ZABBIX_CURL) ZABBIX_CURL_CFLAGS="$(ZABBIX_CURL_CFLAGS)" ZABBIX_CURL_LIBS="$(ZABBIX_CURL_LIBS)" \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(ZABBIX_TESTS) tools/zabbix/pos-zabbix
	cd $(ZABBIX_SAN_DIR) && ./tests/zbx_model_test && ./tests/zbx_proto_test && ./tests/zbx_api_test && \
	    ./tests/zbx_config_test && ./tests/zbx_client_test && ./tests/zbx_settings_test && \
	    TZ=UTC ./tests/zabbix_view_test && \
	    ./tests/zabbix_session_test tools/zabbix/pos-zabbix

# PacketShark (docs/apps/PACKETSHARK.md, ADR-016 accepted).
#
# core/pocketpcap is PacketShark's capture library, all pure C: the packet
# record and its decoder, the row formatter, the .pcap reader and writer,
# the bounded store, the statistics and time base, the line protocol, and
# the capture sources. pos-capture is the helper, the only program that
# opens a capture socket; the shell links only ppc_proto.c of it (tests/packetshark_lint.sh). The app's helper client and model in
# apps/packetshark are LVGL-free and tested here against the real helper on
# the synthetic source. The screen is built by ui/shell
# (tests/packetshark_shell_test.sh).
#
# PACKETSHARK_PCAP=1 builds the live source with libpcap (the Buildroot
# package sets it; libpcap 1.10.5 is in the image). Without it pos-capture
# replays files and synthesises traffic but cannot open an interface, and
# says so ("pos-capture backend" prints none). PACKETSHARK_PCAP_CFLAGS and
# PACKETSHARK_PCAP_LIBS point a host build at headers and a library of its
# own (docs/apps/PACKETSHARK.md, "Validation").
PACKETSHARK_PCAP ?= 0
PACKETSHARK_PCAP_CFLAGS ?=
PACKETSHARK_PCAP_LIBS ?= -lpcap
PPC_DIR := core/pocketpcap
# PPC_MIRROR=1 is the test kit's build of MIRROR (ADR-016 amendment 12,
# rule 85): the helper takes a promiscuous start. 0 in every shipped build.
# tests/pos-capture-testhooks has it always. A tree built with the other
# value needs its objects removed first (make clean).
PPC_MIRROR ?= 0
ifeq ($(PPC_MIRROR),1)
tools/capture/pos_capture.o: ALL_CFLAGS += -DPPC_MIRROR=1
endif
PPC_APP_OBJS := $(PPC_DIR)/ppc_proto.o
PPC_CORE_OBJS := $(PPC_APP_OBJS) $(PPC_DIR)/ppc_format.o $(PPC_DIR)/ppc_decode.o $(PPC_DIR)/ppc_pcapfile.o \
                 $(PPC_DIR)/ppc_store.o $(PPC_DIR)/ppc_stats.o $(PPC_DIR)/ppc_view.o $(PPC_DIR)/ppc_dissect.o \
                 $(PPC_DIR)/ppc_signals.o $(PPC_DIR)/ppc_dnstcp.o $(PPC_DIR)/ppc_sni.o $(PPC_DIR)/ppc_mirror.o $(PPC_DIR)/ppc_live.o $(PPC_DIR)/ppc_net.o $(PPC_DIR)/ppc_evid.o $(PPC_DIR)/ppc_air.o \
                 $(PPC_DIR)/ppc_l2ctl.o $(PPC_DIR)/ppc_nd6.o $(PPC_DIR)/ppc_port.o $(PPC_DIR)/ppc_flow.o
# EVIDENCE OUT (protocol 13): the display and export filter's expressions.
PPC_CORE_OBJS += $(PPC_DIR)/ppc_expr.o
# EVIDENCE OUT (docs/apps/packetshark/EVIDENCE.md §1): pcapng, which SAVE
# writes by default and every reader of a capture file reads.
PPC_CORE_OBJS += $(PPC_DIR)/ppc_pcapng.o
# EVIDENCE OUT (EVIDENCE.md §3): exports of a stopped or reopened capture,
# written by the helper alone (ppc_export.h).
PPC_CORE_OBJS += $(PPC_DIR)/ppc_export.o
# RECORDER (docs/apps/packetshark/RECORDER.md §2): a recording's journal.
PPC_CORE_OBJS += $(PPC_DIR)/ppc_rjournal.o
# RECORDER (RECORDER.md §5): its history, and the helper's answers from it.
PPC_CORE_OBJS += $(PPC_DIR)/ppc_hist.o $(PPC_DIR)/ppc_hist_answer.o
# RECORDER (RECORDER.md §1, §3): the recorder.
PPC_CORE_OBJS += $(PPC_DIR)/ppc_rec.o
PPC_SRC_OBJS :=$(PPC_DIR)/ppc_source.o $(PPC_DIR)/ppc_source_file.o $(PPC_DIR)/ppc_source_synth.o
ifeq ($(PACKETSHARK_PCAP),1)
PPC_LIVE_OBJ := $(PPC_DIR)/ppc_source_pcap.o
$(PPC_LIVE_OBJ): ALL_CFLAGS += $(PACKETSHARK_PCAP_CFLAGS)
PPC_LIBS := $(PACKETSHARK_PCAP_LIBS)
else
PPC_LIVE_OBJ := $(PPC_DIR)/ppc_source_none.o
PPC_LIBS :=
endif
PPC_OBJS := $(PPC_CORE_OBJS) $(PPC_SRC_OBJS) $(PPC_LIVE_OBJ)
# The intelligence engine (N1.1, frozen in G0.md §8.5), linked into the
# capture helper since N1.2: the comparisons answer protocol 7's `intel`.
# Never into the shell, which reads the protocol only.
PPC_INTEL_OBJS := $(PPC_DIR)/ppc_intel.o
# The session record (R1.0, ppc_report.h): written by the helper beside a
# saved capture. It reads the intelligence engine's comparisons, so it links
# with it, and never into the shell.
PPC_REPORT_OBJS := $(PPC_DIR)/ppc_report.o $(PPC_DIR)/ppc_reread.o
# REFERENCE (ADR-016 amendment 14): it reads its files with cJSON and weighs
# them with the engine, so it links with both, and never into the shell.
PPC_REPORT_OBJS += $(PPC_DIR)/ppc_ref.o
# R5: a reopened capture's record is read back by the helper alone, with
# cJSON (already the shell's): never by the shell.
PPC_REREAD_LIBS := -lcjson
POS_CAPTURE_OBJS := tools/capture/pos_capture.o tools/capture/capture_priv.o tools/capture/capture_tune.o $(PPC_REPORT_OBJS) $(PPC_INTEL_OBJS) $(PPC_OBJS) $(PATHS_OBJS) \
                    $(LOG_OBJS)
# RECORDER: the writer process, the queue to it, and opening a recording.
POS_CAPTURE_OBJS += tools/capture/capture_rec.o
PSK_DIR := apps/packetshark
PSK_OBJS := $(PSK_DIR)/psk_session.o $(PSK_DIR)/psk_model.o $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_saves.o \
            $(PSK_DIR)/psk_ev.o $(PSK_DIR)/psk_in.o $(PSK_DIR)/psk_air.o $(PSK_DIR)/psk_summary.o $(PSK_DIR)/psk_port.o \
            $(PSK_DIR)/psk_flow.o
PACKETSHARK_TESTS := tests/ppc_decode_test tests/ppc_pcapfile_test tests/ppc_store_test \
                     tests/ppc_stats_test tests/ppc_proto_test tests/ppc_fuzz tests/ppc_mkfixtures \
                     tests/ppc_view_test tests/ppc_dissect_test tests/ppc_signals_test tests/ppc_net_test \
                     tests/ppc_l2ctl_test tests/ppc_nd6_test tests/ppc_port_test tests/ppc_flow_test \
                     tests/ppc_air_test tests/ppc_evid_test tests/ppc_evid_mkfixtures tests/pos-capture-testhooks \
                     tests/psk_model_test tests/psk_net_test tests/psk_air_test tests/psk_ev_test tests/psk_in_test tests/psk_session_test \
                     tests/psk_remote_test tests/ppc_intel_test tests/ppc_report_test tests/ppc_reread_test tests/ppc_ref_test tests/psk_summary_test \
                     tests/psk_port_test tests/psk_flow_test tests/capture_priv_test tests/capture_tune_test
PACKETSHARK_TESTS += tests/ppc_pcapng_test tests/ppc_mirror_test tests/ppc_live_test tests/ppc_dnstcp_test tests/ppc_sni_test

tools/capture/pos-capture: $(POS_CAPTURE_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS) $(PPC_REREAD_LIBS) -lm

$(PSK_DIR)/%.o: $(PSK_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(PSK_DIR) -c -o $@ $<

tests/ppc_%.o: tests/ppc_%.c
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

tests/psk_%.o: tests/psk_%.c
	$(CC) $(ALL_CFLAGS) -I$(PSK_DIR) -c -o $@ $<

tests/ppc_decode_test tests/ppc_pcapfile_test tests/ppc_store_test tests/ppc_stats_test \
tests/ppc_proto_test tests/ppc_fuzz tests/ppc_mkfixtures tests/ppc_view_test \
tests/ppc_dissect_test tests/ppc_signals_test tests/ppc_net_test tests/ppc_evid_test tests/ppc_air_test \
tests/ppc_l2ctl_test tests/ppc_nd6_test tests/ppc_port_test tests/ppc_flow_test tests/ppc_flow_bench \
tests/ppc_evid_mkfixtures: tests/%: tests/%.o $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS)

tests/ppc_evid_test.o tests/ppc_evid_mkfixtures.o: tests/ppc_evid_fixtures.h

# EVIDENCE OUT (protocol 13): the filter expressions' tests, and their cost
# over a full store (packetshark-expr-bench).
tests/ppc_expr_test tests/ppc_expr_bench: tests/%: tests/%.o $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS)
tests/ppc_expr_test.o: tests/ppc_testframes.h tests/ppc_portframes.h
PACKETSHARK_TESTS += tests/ppc_expr_test
tests/ppc_mirror_test tests/ppc_live_test tests/ppc_dnstcp_test tests/ppc_sni_test: tests/%: tests/%.o $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS)

tests/ppc_pcapng_test: tests/ppc_pcapng_test.o $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS)
# EVIDENCE OUT (EVIDENCE.md §3): the export engine on a capture in miniature;
# it links the app's words of the events to hold its own titles equal.
tests/ppc_export_test: tests/ppc_export_test.o $(PSK_DIR)/psk_port.o $(PSK_DIR)/psk_summary.o $(PSK_DIR)/psk_model.o \
                       $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PSK_DIR)/psk_flow.o $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS) -lm
tests/ppc_export_test.o: tests/ppc_testframes.h tests/ppc_portframes.h
PACKETSHARK_TESTS += tests/ppc_export_test
# RECORDER (RECORDER.md §2): the journal's bytes.
tests/ppc_rjournal_test: tests/ppc_rjournal_test.o $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS)
PACKETSHARK_TESTS += tests/ppc_rjournal_test
# RECORDER's engine (RECORDER.md §1, §3): the recorder, with a card in memory.
tests/ppc_rec_test.o: tests/ppc_testframes.h tests/ppc_portframes.h
tests/ppc_rec_test: tests/ppc_rec_test.o $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS)
PACKETSHARK_TESTS += tests/ppc_rec_test
# RECORDER (RECORDER.md §5): the history against recordings made second by
# second; it ends with what a day costs on this host.
tests/ppc_hist_test: tests/ppc_hist_test.o $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS)
PACKETSHARK_TESTS += tests/ppc_hist_test

tests/ppc_intel_test: tests/ppc_intel_test.o $(PPC_INTEL_OBJS) $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS) -lm

tests/ppc_intel_test.o: tests/ppc_intel_fixtures.h tests/ppc_evid_fixtures.h

tests/ppc_report_test: tests/ppc_report_test.o $(PPC_REPORT_OBJS) $(PPC_INTEL_OBJS) $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS) $(PPC_REREAD_LIBS) -lm

tests/ppc_reread_test: tests/ppc_reread_test.o $(PPC_REPORT_OBJS) $(PPC_INTEL_OBJS) $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS) $(PPC_REREAD_LIBS) -lm

tests/ppc_ref_test: tests/ppc_ref_test.o $(PPC_REPORT_OBJS) $(PPC_INTEL_OBJS) $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS) $(PPC_REREAD_LIBS) -lm

# A pos-capture that can be told to run without an analyser, as a capture
# whose table could not be allocated does (POS_CAPTURE_TEST_NO_ANALYZER=dns,
# net), for tests/pos_capture_evid_test.sh. Only this object carries the
# hook; the shipped helper has none (tests/packetshark_lint.sh).
tests/pos_capture_hooks.o: tools/capture/pos_capture.c
	$(CC) $(ALL_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -UPPC_MIRROR -DPPC_MIRROR=1 -c -o $@ $<

tests/capture_priv_hooks.o: tools/capture/capture_priv.c tools/capture/capture_priv.h
	$(CC) $(ALL_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -c -o $@ $<

tests/capture_tune_hooks.o: tools/capture/capture_tune.c tools/capture/capture_tune.h
	$(CC) $(ALL_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -c -o $@ $<

tests/capture_rec_hooks.o: tools/capture/capture_rec.c tools/capture/capture_rec.h tools/capture/capture_priv.h
	$(CC) $(ALL_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -c -o $@ $<

tests/pos-capture-testhooks: tests/pos_capture_hooks.o tests/capture_priv_hooks.o tests/capture_tune_hooks.o \
                             tests/capture_rec_hooks.o \
                             $(PPC_REPORT_OBJS) $(PPC_INTEL_OBJS) $(PPC_OBJS) \
                             $(PATHS_OBJS) $(LOG_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS) $(PPC_REREAD_LIBS) -lm

# The helper's least privilege (ADR-016 rule 17, amended): the identity
# switch and its checks, in child processes. Run as root it tests the switch
# itself (`make packetshark-priv-test` under sudo, or `wsl -u root`); without
# root it tests the unprivileged path and says what it skipped.
tests/capture_priv_test.o: tests/capture_priv_test.c tools/capture/capture_priv.h
	$(CC) $(ALL_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -c -o $@ $<

tests/capture_priv_test: tests/capture_priv_test.o tests/capture_priv_hooks.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# RECORDER's store (docs/apps/packetshark/RECORDER.md §2, §4): a real writer
# process on a folder under out/, its steps failing one after the other, and
# recovery. The bench (packetshark-rec-bench) drives the same writer.
tests/capture_rec_test.o tests/capture_rec_bench.o: tests/%.o: tests/%.c tools/capture/capture_rec.h tests/capture_rec_blocks.h
	$(CC) $(ALL_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -c -o $@ $<

tests/capture_rec_test tests/capture_rec_bench: tests/%: tests/%.o tests/capture_rec_hooks.o tests/capture_priv_hooks.o \
                                                $(PPC_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS)
PACKETSHARK_TESTS += tests/capture_rec_test

tests/capture_tune_test.o: tests/capture_tune_test.c tools/capture/capture_tune.h
	$(CC) $(ALL_CFLAGS) -Itools/capture -c -o $@ $<

tests/capture_tune_test: tests/capture_tune_test.o tests/capture_tune_hooks.o $(PPC_OBJS) $(PATHS_OBJS) $(LOG_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS) -lm

tests/psk_model_test tests/psk_net_test: tests/%: tests/%.o $(PSK_DIR)/psk_model.o $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/psk_air_test: tests/psk_air_test.o $(PSK_DIR)/psk_air.o $(PSK_DIR)/psk_model.o $(PSK_DIR)/psk_net.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/psk_ev_test: tests/psk_ev_test.o $(PSK_DIR)/psk_ev.o $(PSK_DIR)/psk_model.o $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/psk_in_test: tests/psk_in_test.o $(PSK_DIR)/psk_in.o $(PSK_DIR)/psk_model.o $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/psk_summary_test: tests/psk_summary_test.o $(PSK_DIR)/psk_summary.o $(PSK_DIR)/psk_port.o $(PSK_DIR)/psk_model.o \
                        $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PSK_DIR)/psk_flow.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# PORT's words (docs/apps/packetshark/PORT.md §7): built model states, no
# helper; the summary's PORT line with them.
tests/psk_port_test: tests/psk_port_test.o $(PSK_DIR)/psk_port.o $(PSK_DIR)/psk_summary.o $(PSK_DIR)/psk_model.o \
                     $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PSK_DIR)/psk_flow.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# FLOW's words (docs/apps/packetshark/FLOW.md §1, §5): built model states, no
# helper; the summary's FLOWS line with them.
tests/psk_flow_test: tests/psk_flow_test.o $(PSK_DIR)/psk_flow.o $(PSK_DIR)/psk_summary.o $(PSK_DIR)/psk_port.o \
                     $(PSK_DIR)/psk_model.o $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

tests/psk_remote_test: tests/psk_remote_test.o $(PSK_DIR)/psk_remote.o $(PSK_DIR)/psk_model.o $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lcjson -lm

tests/psk_session_test: tests/psk_session_test.o $(PSK_OBJS) $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# Every PacketShark suite. The fuzz target runs for PACKETSHARK_FUZZ_S
# seconds here (a short smoke run); packetshark-san-test runs it longer
# under the sanitizers.
PACKETSHARK_FUZZ_S ?= 5
PACKETSHARK_TEST_RUN = ./tests/ppc_decode_test && ./tests/ppc_pcapfile_test && \
    ./tests/ppc_pcapng_test && \
    ./tests/ppc_store_test && ./tests/ppc_stats_test && ./tests/ppc_proto_test && \
    ./tests/ppc_view_test && ./tests/ppc_dissect_test && ./tests/ppc_signals_test && ./tests/ppc_net_test && \
    ./tests/ppc_l2ctl_test && ./tests/ppc_nd6_test && ./tests/ppc_port_test && ./tests/ppc_flow_test && \
    ./tests/ppc_air_test && ./tests/ppc_evid_test && ./tests/ppc_intel_test && ./tests/ppc_report_test && \
    ./tests/ppc_reread_test && ./tests/ppc_ref_test && \
    mkdir -p out/packetshark-fixtures && ./tests/ppc_mkfixtures out/packetshark-fixtures && \
    ./tests/ppc_fuzz -seconds $(PACKETSHARK_FUZZ_S) tests/data/packetshark out/packetshark-fixtures && \
    ./tests/psk_model_test && ./tests/psk_net_test && ./tests/psk_air_test && ./tests/psk_ev_test tests/data/packetshark && \
    ./tests/psk_in_test && ./tests/psk_remote_test && ./tests/psk_summary_test && ./tests/psk_port_test && \
    ./tests/psk_flow_test && \
    ./tests/psk_session_test tools/capture/pos-capture && \
    bash tests/pos_capture_test.sh tools/capture/pos-capture tests/ppc_mkfixtures && \
    bash tests/pos_capture_evid_test.sh tools/capture/pos-capture tests/ppc_evid_mkfixtures tests/pos-capture-testhooks && \
    bash tests/pos_capture_record_test.sh tools/capture/pos-capture tests/ppc_mkfixtures tests/pos-capture-testhooks && \
    bash tests/pos_capture_reopen_test.sh tools/capture/pos-capture tests/ppc_mkfixtures tests/pos-capture-testhooks && \
    bash tests/pos_capture_pcapng_test.sh tools/capture/pos-capture tests/ppc_mkfixtures && \
    bash tests/pos_capture_flow_test.sh tools/capture/pos-capture tests/pos-capture-testhooks && \
    ./tests/capture_priv_test && ./tests/capture_tune_test && \
    bash tests/pos_capture_priv_test.sh tools/capture/pos-capture tests/pos-capture-testhooks && \
    bash tests/packetshark_lint.sh
# EVIDENCE OUT (protocol 13): the expressions, and the view's on the helper.
PACKETSHARK_TEST_RUN += && ./tests/ppc_expr_test && \
    bash tests/pos_capture_vexpr_test.sh tools/capture/pos-capture tests/pos-capture-testhooks
# EVIDENCE OUT (EVIDENCE.md §3): the exports, the engine's and the helper's.
PACKETSHARK_TEST_RUN += && ./tests/ppc_export_test && \
    bash tests/pos_capture_export_test.sh tools/capture/pos-capture tests/pos-capture-testhooks
# EVIDENCE OUT's words (docs/apps/packetshark/EVIDENCE.md §4): the CAPTURES
# workspace, the EXPORT sheet and the filter's words, on built model states
# and a captures folder the test fills; no helper, no screen.
PSK_OBJS += $(PSK_DIR)/psk_xout.o
tests/psk_xout_test: tests/psk_xout_test.o $(PSK_DIR)/psk_xout.o $(PSK_DIR)/psk_saves.o $(PSK_DIR)/psk_model.o \
                     $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm
PACKETSHARK_TESTS += tests/psk_xout_test
# COMPARE's words (ADR-016 amendment 14), the same way.
PSK_OBJS += $(PSK_DIR)/psk_ref.o
tests/psk_ref_test: tests/psk_ref_test.o $(PSK_DIR)/psk_ref.o $(PSK_DIR)/psk_xout.o $(PSK_DIR)/psk_saves.o \
                    $(PSK_DIR)/psk_model.o $(PSK_DIR)/psk_net.o $(PSK_DIR)/psk_air.o $(PPC_APP_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) -lm
PACKETSHARK_TESTS += tests/psk_ref_test
PACKETSHARK_TEST_RUN += && ./tests/psk_xout_test && ./tests/psk_ref_test
PACKETSHARK_TEST_RUN += && python3 tests/pos_capture_ref_test.py tools/capture/pos-capture tests/pos-capture-testhooks
PACKETSHARK_TEST_RUN += && python3 tests/pos_capture_dnstcp_test.py tools/capture/pos-capture tests/pos-capture-testhooks
PACKETSHARK_TEST_RUN += && python3 tests/pos_capture_sni_test.py tools/capture/pos-capture tests/pos-capture-testhooks
PACKETSHARK_TEST_RUN += && python3 tests/pos_capture_air_test.py tests/pos-capture-testhooks
# RECORDER's words (protocol 14; docs/apps/packetshark/RECORDER.md §6): the
# setup, the running recording, the timeline, and recordings in a captures
# folder the test fills; built model states, no helper, no screen. It is held
# against the history and the exports as the helper has them (PPC_OBJS): the
# words they share, and the columns a view asks for.
PSK_OBJS += $(PSK_DIR)/psk_rec.o
PSK_REC_WITH := psk_rec psk_xout psk_saves psk_summary psk_flow psk_port psk_net psk_air psk_model
tests/psk_rec_test: tests/psk_rec_test.o $(PSK_REC_WITH:%=$(PSK_DIR)/%.o) $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS) -lm
PACKETSHARK_TESTS += tests/psk_rec_test
PACKETSHARK_TEST_RUN += && ./tests/psk_rec_test
# RECORDER's store (docs/apps/packetshark/RECORDER.md §2, §4).
PACKETSHARK_TEST_RUN += && ./tests/ppc_rjournal_test && ./tests/capture_rec_test
# RECORDER's history (RECORDER.md §5).
PACKETSHARK_TEST_RUN += && ./tests/ppc_hist_test
# RECORDER's engine (RECORDER.md §1, §3): the recorder, and the helper with it.
PACKETSHARK_TEST_RUN += && ./tests/ppc_rec_test && \
    bash tests/pos_capture_rec_test.sh tools/capture/pos-capture tests/pos-capture-testhooks tests/ppc_mkfixtures && \
    python3 tests/pos_capture_rec_memory.py tools/capture/pos-capture
# MIRROR (ADR-016 amendment 12): copies, what was not seen, and the helper.
PACKETSHARK_TEST_RUN += && ./tests/ppc_dnstcp_test && ./tests/ppc_sni_test && ./tests/ppc_mirror_test && \
    python3 tests/pos_capture_mirror_test.py tools/capture/pos-capture tests/pos-capture-testhooks
# LIVE TO WIRESHARK (ADR-016 amendment 13): the queue, and the helper with a pipe.
PACKETSHARK_TEST_RUN += && ./tests/ppc_live_test && \
    python3 tests/pos_capture_live_test.py tools/capture/pos-capture tests/pos-capture-testhooks
packetshark-test: tools/capture/pos-capture $(PACKETSHARK_TESTS) tests/ppc_join_drv
	$(PACKETSHARK_TEST_RUN)
	# the source's group memberships (audit M20: it was in no run but the
	# privileged one); without root or libpcap it says what it skips
	bash tests/ppc_source_join_test.sh tests/ppc_join_drv tools/capture/pos-capture

# MARK and its evidence alone (N1.0, docs/apps/PACKETSHARK.md §4d): the
# evidence history against its fixtures, the protocol's lines, the words of
# the evidence page, the helper's marks on replays and on the synthetic
# source, and the boundaries. The page itself is the n1 part of
# tests/packetshark_app_test.c: PACKETSHARK_ONLY=n1 tests/packetshark_shell_test.sh.
packetshark-n1-test: tools/capture/pos-capture tests/ppc_evid_test tests/ppc_evid_mkfixtures tests/ppc_proto_test \
                     tests/psk_ev_test tests/pos-capture-testhooks
	./tests/ppc_evid_test && ./tests/ppc_proto_test && ./tests/psk_ev_test tests/data/packetshark && \
	    bash tests/pos_capture_evid_test.sh tools/capture/pos-capture tests/ppc_evid_mkfixtures \
	        tests/pos-capture-testhooks && \
	    bash tests/packetshark_lint.sh

# The same suites built from source under the address and undefined-
# behaviour sanitizers, into out/packetshark-san, with the fuzz target run
# for PACKETSHARK_SAN_FUZZ_S seconds. The helper's deliberate crash
# (synth crash=N) must reach the app as a signal, so ASan leaves SIGSEGV to
# the helper's own handler.
PACKETSHARK_SAN_FUZZ_S ?= 60
PSK_SAN_DIR := out/packetshark-san
PSK_SAN_CFLAGS := -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer \
                  -fno-sanitize-recover=all -Icore -I$(PSK_DIR) -DPOCKETOS_VERSION=\"$(POCKETOS_VERSION)\" \
                  -DPOCKETOS_BUILD_ID=\"$(POCKETOS_BUILD_ID)\"
PPC_SAN_SRCS := $(patsubst %.o,%.c,$(PPC_CORE_OBJS) $(PPC_SRC_OBJS)) $(PPC_DIR)/ppc_source_none.c
packetshark-san-test:
	rm -rf $(PSK_SAN_DIR) && mkdir -p $(PSK_SAN_DIR)/tests/data $(PSK_SAN_DIR)/tools/capture
	cp -r tests/data/packetshark $(PSK_SAN_DIR)/tests/data/
	set -e; for t in ppc_decode_test ppc_pcapfile_test ppc_store_test ppc_stats_test ppc_proto_test ppc_fuzz ppc_mkfixtures \
	    ppc_pcapng_test ppc_mirror_test ppc_live_test ppc_dnstcp_test ppc_sni_test \
	    ppc_view_test ppc_dissect_test ppc_signals_test ppc_net_test ppc_l2ctl_test ppc_nd6_test ppc_port_test \
	    ppc_flow_test ppc_air_test ppc_evid_test ppc_evid_mkfixtures; do \
	    $(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/$$t tests/$$t.c $(PPC_SAN_SRCS); done
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/ppc_intel_test tests/ppc_intel_test.c $(PPC_DIR)/ppc_intel.c \
	    $(PPC_SAN_SRCS) -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/ppc_report_test tests/ppc_report_test.c $(PPC_DIR)/ppc_report.c \
	    $(PPC_DIR)/ppc_reread.c $(PPC_DIR)/ppc_intel.c $(PPC_SAN_SRCS) -lcjson -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/ppc_reread_test tests/ppc_reread_test.c $(PPC_DIR)/ppc_report.c \
	    $(PPC_DIR)/ppc_reread.c $(PPC_DIR)/ppc_intel.c $(PPC_SAN_SRCS) -lcjson -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/ppc_ref_test tests/ppc_ref_test.c $(PPC_DIR)/ppc_ref.c \
	    $(PPC_DIR)/ppc_intel.c $(PPC_SAN_SRCS) -lcjson -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_model_test tests/psk_model_test.c \
	    $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_net_test tests/psk_net_test.c \
	    $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_summary_test tests/psk_summary_test.c \
	    $(PSK_DIR)/psk_summary.c $(PSK_DIR)/psk_port.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PSK_DIR)/psk_flow.c \
	    $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_port_test tests/psk_port_test.c \
	    $(PSK_DIR)/psk_port.c $(PSK_DIR)/psk_summary.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PSK_DIR)/psk_flow.c \
	    $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_flow_test tests/psk_flow_test.c \
	    $(PSK_DIR)/psk_flow.c $(PSK_DIR)/psk_summary.c $(PSK_DIR)/psk_port.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c \
	    $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_ev_test tests/psk_ev_test.c \
	    $(PSK_DIR)/psk_ev.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_remote_test tests/psk_remote_test.c \
	    $(PSK_DIR)/psk_remote.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PPC_DIR)/ppc_proto.c -lcjson -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_session_test tests/psk_session_test.c \
	    $(PSK_DIR)/psk_session.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PSK_DIR)/psk_saves.c \
	    $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tools/capture/pos-capture tools/capture/pos_capture.c \
	    tools/capture/capture_priv.c tools/capture/capture_tune.c tools/capture/capture_rec.c $(PPC_DIR)/ppc_report.c $(PPC_DIR)/ppc_reread.c $(PPC_DIR)/ppc_ref.c $(PPC_DIR)/ppc_intel.c $(PPC_SAN_SRCS) \
	    core/pocketpaths.c core/pocketlog/pocketlog.c -lcjson -lm
	$(CC) $(PSK_SAN_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -DPPC_MIRROR=1 -o $(PSK_SAN_DIR)/tests/pos-capture-testhooks \
	    tools/capture/pos_capture.c tools/capture/capture_priv.c tools/capture/capture_tune.c tools/capture/capture_rec.c $(PPC_DIR)/ppc_report.c $(PPC_DIR)/ppc_reread.c $(PPC_DIR)/ppc_ref.c $(PPC_DIR)/ppc_intel.c $(PPC_SAN_SRCS) \
	    core/pocketpaths.c core/pocketlog/pocketlog.c -lcjson -lm
	cd $(PSK_SAN_DIR) && ./tests/ppc_decode_test && ./tests/ppc_pcapfile_test && \
	    ./tests/ppc_pcapng_test && \
	    ASAN_OPTIONS=allocator_may_return_null=1 ./tests/ppc_store_test && \
	    ./tests/ppc_stats_test && ./tests/ppc_proto_test && ./tests/ppc_view_test && ./tests/ppc_dissect_test && \
	    ./tests/ppc_signals_test && ./tests/ppc_net_test && ./tests/ppc_l2ctl_test && ./tests/ppc_nd6_test && \
	    ./tests/ppc_port_test && ./tests/ppc_flow_test && ./tests/ppc_air_test && ./tests/ppc_evid_test && \
	    ./tests/ppc_intel_test && ./tests/ppc_report_test && ./tests/ppc_reread_test && ./tests/ppc_ref_test && \
	    ./tests/psk_model_test && \
	    ./tests/psk_net_test && ./tests/psk_ev_test tests/data/packetshark && ./tests/psk_remote_test && \
	    ./tests/psk_summary_test && ./tests/psk_port_test && ./tests/psk_flow_test && \
	    mkdir -p fixtures && ./tests/ppc_mkfixtures fixtures && 	    ./tests/ppc_fuzz -seconds $(PACKETSHARK_SAN_FUZZ_S) tests/data/packetshark fixtures
	cd $(PSK_SAN_DIR) && ASAN_OPTIONS=handle_segv=0 ./tests/psk_session_test tools/capture/pos-capture
	ASAN_OPTIONS=handle_segv=0 bash tests/pos_capture_test.sh $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/ppc_mkfixtures
	ASAN_OPTIONS=handle_segv=0 bash tests/pos_capture_evid_test.sh $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/ppc_evid_mkfixtures $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	ASAN_OPTIONS=handle_segv=0 bash tests/pos_capture_record_test.sh $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/ppc_mkfixtures $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	ASAN_OPTIONS=handle_segv=0 bash tests/pos_capture_reopen_test.sh $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/ppc_mkfixtures $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	ASAN_OPTIONS=handle_segv=0 bash tests/pos_capture_pcapng_test.sh $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/ppc_mkfixtures
	ASAN_OPTIONS=handle_segv=0 bash tests/pos_capture_flow_test.sh $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/ppc_expr_test tests/ppc_expr_test.c $(PPC_SAN_SRCS)
	cd $(PSK_SAN_DIR) && ./tests/ppc_expr_test && ./tests/ppc_dnstcp_test && ./tests/ppc_sni_test && ./tests/ppc_mirror_test 5 && ./tests/ppc_live_test
	ASAN_OPTIONS=handle_segv=0 python3 tests/pos_capture_dnstcp_test.py $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	ASAN_OPTIONS=handle_segv=0 python3 tests/pos_capture_sni_test.py $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	ASAN_OPTIONS=handle_segv=0 python3 tests/pos_capture_air_test.py $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	ASAN_OPTIONS=handle_segv=0 python3 tests/pos_capture_ref_test.py $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	ASAN_OPTIONS=handle_segv=0 python3 tests/pos_capture_live_test.py $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	ASAN_OPTIONS=handle_segv=0 python3 tests/pos_capture_mirror_test.py $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	ASAN_OPTIONS=handle_segv=0 bash tests/pos_capture_vexpr_test.sh $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/ppc_export_test tests/ppc_export_test.c $(PSK_DIR)/psk_port.c \
	    $(PSK_DIR)/psk_summary.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PSK_DIR)/psk_flow.c $(PPC_SAN_SRCS) -lm
	cd $(PSK_SAN_DIR) && ./tests/ppc_export_test
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/ppc_rjournal_test tests/ppc_rjournal_test.c $(PPC_SAN_SRCS)
	cd $(PSK_SAN_DIR) && ./tests/ppc_rjournal_test
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/ppc_hist_test tests/ppc_hist_test.c $(PPC_SAN_SRCS)
	cd $(PSK_SAN_DIR) && ./tests/ppc_hist_test
	$(CC) $(PSK_SAN_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -o $(PSK_SAN_DIR)/tests/capture_rec_test tests/capture_rec_test.c \
	    tools/capture/capture_rec.c tools/capture/capture_priv.c $(PPC_SAN_SRCS) core/pocketpaths.c
	cd $(PSK_SAN_DIR) && ./tests/capture_rec_test
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/ppc_rec_test tests/ppc_rec_test.c $(PPC_SAN_SRCS)
	cd $(PSK_SAN_DIR) && ./tests/ppc_rec_test
	ASAN_OPTIONS=handle_segv=0 bash tests/pos_capture_rec_test.sh $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/pos-capture-testhooks $(PSK_SAN_DIR)/tests/ppc_mkfixtures
	ASAN_OPTIONS=handle_segv=0 bash tests/pos_capture_export_test.sh $(PSK_SAN_DIR)/tools/capture/pos-capture \
	    $(PSK_SAN_DIR)/tests/pos-capture-testhooks
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_rec_test tests/psk_rec_test.c $(PSK_REC_WITH:%=$(PSK_DIR)/%.c) \
	    $(PPC_SAN_SRCS) -lm
	cd $(PSK_SAN_DIR) && ./tests/psk_rec_test
	# The suites it left out (audit 2026-12-17, M20): AIR's and the
	# intelligence's words, EVIDENCE OUT's workspace, the least privilege and
	# the socket's tuning.
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_air_test tests/psk_air_test.c \
	    $(PSK_DIR)/psk_air.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_in_test tests/psk_in_test.c \
	    $(PSK_DIR)/psk_in.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_xout_test tests/psk_xout_test.c $(PSK_DIR)/psk_xout.c \
	    $(PSK_DIR)/psk_saves.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -o $(PSK_SAN_DIR)/tests/psk_ref_test tests/psk_ref_test.c $(PSK_DIR)/psk_ref.c $(PSK_DIR)/psk_xout.c \
	    $(PSK_DIR)/psk_saves.c $(PSK_DIR)/psk_model.c $(PSK_DIR)/psk_net.c $(PSK_DIR)/psk_air.c $(PPC_DIR)/ppc_proto.c -lm
	$(CC) $(PSK_SAN_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -o $(PSK_SAN_DIR)/tests/capture_priv_test tests/capture_priv_test.c \
	    tools/capture/capture_priv.c core/pocketpaths.c
	$(CC) $(PSK_SAN_CFLAGS) -DPOS_CAPTURE_TEST_HOOKS=1 -Itools/capture -o $(PSK_SAN_DIR)/tests/capture_tune_test tests/capture_tune_test.c \
	    tools/capture/capture_tune.c $(PPC_SAN_SRCS) core/pocketpaths.c core/pocketlog/pocketlog.c -lm
	cd $(PSK_SAN_DIR) && ./tests/psk_air_test && ./tests/psk_in_test && ./tests/psk_xout_test && ./tests/psk_ref_test && \
	    ./tests/capture_priv_test && ./tests/capture_tune_test

# FLOW's wire alone (protocol 12, docs/apps/packetshark/FLOW.md): its lines, the
# helper's answers on the synthetic source and its MIRROR fixture, the record's
# flows object.
packetshark-flow-wire-test: tools/capture/pos-capture tests/pos-capture-testhooks tests/ppc_proto_test tests/ppc_report_test \
                            tests/ppc_reread_test tests/ppc_ref_test
	./tests/ppc_proto_test && ./tests/ppc_report_test && ./tests/ppc_reread_test && ./tests/ppc_ref_test && \
	    bash tests/pos_capture_flow_test.sh tools/capture/pos-capture tests/pos-capture-testhooks && \
	    bash tests/packetshark_lint.sh

# FLOW's engine (docs/apps/packetshark/FLOW.md §6): its cost per frame over
# 64, 1,024 and 10,000 concurrent flows with churn, a tick and a list of a
# full table, and its tables' bytes. Host figures, never a K230's.
packetshark-flow-bench: tests/ppc_flow_bench
	./tests/ppc_flow_bench

# The filter expressions (EVIDENCE OUT, docs/apps/packetshark/EVIDENCE.md
# §2): a 32-term expression over 65,536 records, alone and as the view's
# one-pass refresh of a full store. Host figures, never a K230's.
packetshark-expr-bench: tests/ppc_expr_bench
	./tests/ppc_expr_bench
.PHONY: packetshark-expr-bench

# RECORDER's queue and writer (docs/apps/packetshark/RECORDER.md §7): what
# they take and what they give the card, at four rates and flat out, on a
# folder under out/. Host figures, never a K230's.
packetshark-rec-bench: tests/capture_rec_bench
	./tests/capture_rec_bench
.PHONY: packetshark-rec-bench

# What a recording costs the helper (RECORDER.md §7): the same capture with
# and without one, both processes' processor time and memory. Host figures.
packetshark-rec-helper-bench: tools/capture/pos-capture
	bash tests/pos_capture_rec_bench.sh tools/capture/pos-capture
.PHONY: packetshark-rec-helper-bench

# The intelligence engine's first slice alone (N1.1): its six replay
# fixtures against their expected ledgers, determinism, replay parity from
# pcap, the statistics, the bounds and its cost on this host.
packetshark-intel-test: tests/ppc_intel_test
	./tests/ppc_intel_test && bash tests/packetshark_lint.sh

# The helper's least privilege alone (F1 hardening, ADR-016 rule 17
# amended). As root it proves the identity switch, what the identity can no
# longer open, SAVE through the prepared folder, the parent-death signal and
# the closed failure; without root it runs what needs none and says so.
packetshark-priv-test: tools/capture/pos-capture tests/pos-capture-testhooks tests/capture_priv_test tests/ppc_join_drv
	./tests/capture_priv_test && \
	    bash tests/pos_capture_priv_test.sh tools/capture/pos-capture tests/pos-capture-testhooks && \
	    bash tests/ppc_source_join_test.sh tests/ppc_join_drv tools/capture/pos-capture && \
	    python3 tests/pos_capture_mirror_test.py tools/capture/pos-capture tests/pos-capture-testhooks && \
	    python3 tests/pos_capture_live_test.py tools/capture/pos-capture tests/pos-capture-testhooks && \
	    bash tests/packetshark_lint.sh

# PORT's receive-side memberships alone (ADR-016 amendment 7, rule 42). As
# root with libpcap (PACKETSHARK_PCAP=1) it opens the source and the helper
# on a dummy interface in a network namespace of its own and reads the
# interface's groups while open, after STOP and after kill -9; otherwise it
# checks that a replay and the generator join nothing and says what it
# skipped.
tests/ppc_join_drv: tests/ppc_join_drv.o $(PPC_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(PPC_LIBS)

packetshark-join-test: tools/capture/pos-capture tests/ppc_join_drv
	bash tests/ppc_source_join_test.sh tests/ppc_join_drv tools/capture/pos-capture

.PHONY: packetshark-test packetshark-n1-test packetshark-san-test packetshark-intel-test packetshark-priv-test \
        packetshark-join-test packetshark-flow-bench packetshark-flow-wire-test

# Browser (docs/apps/BROWSER.md, ADR-009 accepted).
#
# core/web is the Browser's reader, all pure C: addresses, the bounded page
# document, the app/helper line protocol, the back/forward list and the
# remembered state (the parts the shell links), and, for the helper alone,
# the HTML reader, the fetch rules, the fake network, the libcurl fetcher and
# the image decoders. pos-browser is the helper, the only program that
# fetches a page; the app's helper client and presentation logic in
# apps/browser are LVGL-free and tested here against the real helper on the
# fake network. The screen is built by ui/shell (tests/browser_shell_test.sh).
#
# BROWSER_CURL=1 builds the real fetcher with libcurl, and BROWSER_IMAGES=1
# the JPEG and PNG decoders with libjpeg and libpng; all three are in the
# K230 image and its sysroot, and the Buildroot package sets both. Without
# them pos-browser has the fake network only and says so (features).
BROWSER_CURL ?= 0
BROWSER_CURL_CFLAGS ?=
BROWSER_CURL_LIBS ?= -lcurl
BROWSER_IMAGES ?= 0
BROWSER_IMAGE_CFLAGS ?=
BROWSER_IMAGE_LIBS ?= -ljpeg -lpng
WEB_DIR := core/web
WEB_APP_OBJS := $(WEB_DIR)/web_url.o $(WEB_DIR)/web_doc.o $(WEB_DIR)/web_proto.o \
                $(WEB_DIR)/web_history.o $(WEB_DIR)/web_store.o $(WEB_DIR)/web_places.o
WEB_LIBS := -lm
# The fetcher and the decoders are each one source built two ways, under two
# object names, so a tree built both ways can never link the wrong one.
ifeq ($(BROWSER_CURL),1)
WEB_FETCH_OBJ := $(WEB_DIR)/web_fetch_curl.o
$(WEB_FETCH_OBJ): ALL_CFLAGS += -DBROWSER_HAVE_CURL $(BROWSER_CURL_CFLAGS)
WEB_LIBS += $(BROWSER_CURL_LIBS)
else
WEB_FETCH_OBJ := $(WEB_DIR)/web_fetch_none.o
endif
# BROWSER_WEBP=1 (with BROWSER_IMAGES=1) also decodes WebP pictures, with
# libwebp (ADR-009 Amendment 3, accepted): pocketos.mk sets it for the K230
# image, which carries libwebp; a host build without the library leaves it 0.
BROWSER_WEBP ?= 0
BROWSER_WEBP_LIBS ?= -lwebp
BROWSER_WEBP_DEFS :=
ifeq ($(BROWSER_IMAGES),1)
WEB_IMAGE_OBJ := $(WEB_DIR)/web_image_dec.o
WEB_LIBS += $(BROWSER_IMAGE_LIBS)
ifeq ($(BROWSER_WEBP),1)
BROWSER_WEBP_DEFS := -DBROWSER_HAVE_WEBP
WEB_LIBS += $(BROWSER_WEBP_LIBS)
endif
else
WEB_IMAGE_OBJ := $(WEB_DIR)/web_image_none.o
endif
# web_tiles is RIFT's basemap cache (ADR-009 Amendment 1): the helper's,
# like the fetcher and the decoders, and never linked by the shell.
WEB_HELPER_OBJS := $(WEB_APP_OBJS) $(WEB_DIR)/web_html.o $(WEB_DIR)/web_fetch.o $(WEB_DIR)/web_fake.o \
                   $(WEB_DIR)/web_tiles.o $(WEB_DIR)/web_atp.o $(WEB_FETCH_OBJ) $(WEB_IMAGE_OBJ)

$(WEB_DIR)/web_fetch_none.o: $(WEB_DIR)/web_fetch_curl.c
	$(CC) $(ALL_CFLAGS) -c -o $@ $<
$(WEB_DIR)/web_image_none.o: $(WEB_DIR)/web_image.c
	$(CC) $(ALL_CFLAGS) -c -o $@ $<
$(WEB_DIR)/web_image_dec.o: $(WEB_DIR)/web_image.c
	$(CC) $(ALL_CFLAGS) -DBROWSER_HAVE_JPEG -DBROWSER_HAVE_PNG $(BROWSER_WEBP_DEFS) $(BROWSER_IMAGE_CFLAGS) -c -o $@ $<

BROWSER_DIR := apps/browser
BROWSER_OBJS := $(BROWSER_DIR)/browser_session.o $(BROWSER_DIR)/browser_view.o $(BROWSER_DIR)/browser_tabs.o
POS_BROWSER_OBJS := tools/browser/pos_browser.o tools/browser/pos_browser_tiles.o $(WEB_HELPER_OBJS) $(PATHS_OBJS) \
                    $(LOG_OBJS)
BROWSER_TESTS := tests/web_url_test tests/web_html_test tests/web_proto_test tests/web_history_test \
                 tests/web_store_test tests/web_places_test tests/browser_tabs_test tests/pos_clipboard_test tests/web_fetch_test tests/web_image_test tests/web_tiles_test \
                 tests/web_atp_test \
                 tests/browser_view_test \
                 tests/browser_session_test

$(BROWSER_DIR)/%.o: $(BROWSER_DIR)/%.c
	$(CC) $(ALL_CFLAGS) -I$(BROWSER_DIR) -c -o $@ $<

tools/browser/pos-browser: $(POS_BROWSER_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(WEB_LIBS)

tests/web_%_test.o: tests/web_%_test.c
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

tests/browser_%_test.o: tests/browser_%_test.c
	$(CC) $(ALL_CFLAGS) -I$(BROWSER_DIR) -c -o $@ $<

tests/web_url_test: tests/web_url_test.o $(WEB_DIR)/web_url.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/web_html_test: tests/web_html_test.o $(WEB_DIR)/web_url.o $(WEB_DIR)/web_doc.o $(WEB_DIR)/web_html.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/web_proto_test: tests/web_proto_test.o $(WEB_DIR)/web_url.o $(WEB_DIR)/web_doc.o $(WEB_DIR)/web_html.o \
                      $(WEB_DIR)/web_proto.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/web_history_test: tests/web_history_test.o $(WEB_DIR)/web_history.o $(WEB_DIR)/web_url.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/web_store_test: tests/web_store_test.o $(WEB_DIR)/web_store.o $(WEB_DIR)/web_url.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/web_fetch_test: tests/web_fetch_test.o $(WEB_HELPER_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(WEB_LIBS)

# RIFT's basemap cache and its rules for one tile (web_tiles.h), on the fake
# network's tile servers.
tests/web_tiles_test: tests/web_tiles_test.o $(WEB_HELPER_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(WEB_LIBS)

# ATLAS tile packs (web_atp.h, ADR-009 Amendment 2): the reader against
# packs written here, whole and broken every way a card can break one.
tests/web_atp_test: tests/web_atp_test.o $(WEB_DIR)/web_atp.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/web_image_test.o: tests/web_image_test.c
	$(CC) $(ALL_CFLAGS) $(if $(filter 1,$(BROWSER_IMAGES)),-DBROWSER_HAVE_JPEG -DBROWSER_HAVE_PNG $(BROWSER_WEBP_DEFS) $(BROWSER_IMAGE_CFLAGS)) -c -o $@ $<

tests/web_image_test: tests/web_image_test.o $(WEB_IMAGE_OBJ)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(if $(filter 1,$(BROWSER_IMAGES)),$(BROWSER_IMAGE_LIBS)) -lm

tests/browser_view_test: tests/browser_view_test.o $(BROWSER_DIR)/browser_view.o $(BROWSER_DIR)/browser_tabs.o $(WEB_APP_OBJS) $(WEB_DIR)/web_html.o \
                         $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The shell's copied text (ui/pocketui/pos_clipboard.h), pure C.
tests/pos_clipboard_test: tests/pos_clipboard_test.c ui/pocketui/pos_clipboard.c ui/pocketui/pos_clipboard.h
	$(CC) $(ALL_CFLAGS) -Iui/pocketui -o $@ tests/pos_clipboard_test.c ui/pocketui/pos_clipboard.c $(LDFLAGS)

# Browser 2.0: the history and settings files, and the tabs.
tests/web_places_test: tests/web_places_test.o $(WEB_DIR)/web_places.o $(WEB_DIR)/web_store.o $(WEB_DIR)/web_url.o \
                       $(WEB_DIR)/web_doc.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/browser_tabs_test: tests/browser_tabs_test.o $(BROWSER_DIR)/browser_view.o $(BROWSER_DIR)/browser_tabs.o \
                         $(WEB_APP_OBJS) $(WEB_DIR)/web_html.o $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/browser_session_test: tests/browser_session_test.o $(BROWSER_OBJS) $(WEB_APP_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

# The Browser suites again under the address and undefined-behaviour
# sanitizers, in a separate build tree so the ordinary objects are untouched.
# The helper is built with them too: the session test drives it.
BROWSER_SAN_DIR := out/browser-san
browser-san-test:
	rm -rf $(BROWSER_SAN_DIR) && mkdir -p $(BROWSER_SAN_DIR)
	git ls-files --cached --others --exclude-standard core apps/browser tools/browser tests/web_* tests/browser_* \
	    tests/atp_fixture.h tests/pos_clipboard_test.c ui/pocketui/pos_clipboard.c ui/pocketui/pos_clipboard.h \
	    Makefile VERSION | tar -cf - -T - | tar -xf - -C $(BROWSER_SAN_DIR)
	$(MAKE) -C $(BROWSER_SAN_DIR) CC="$(CC)" POCKETOS_BUILD_ID=$(POCKETOS_BUILD_ID) \
	    BROWSER_CURL=$(BROWSER_CURL) BROWSER_CURL_CFLAGS="$(BROWSER_CURL_CFLAGS)" BROWSER_CURL_LIBS="$(BROWSER_CURL_LIBS)" \
	    BROWSER_IMAGES=$(BROWSER_IMAGES) \
	    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
	    LDFLAGS="-fsanitize=address,undefined" $(BROWSER_TESTS) tools/browser/pos-browser
	cd $(BROWSER_SAN_DIR) && ./tests/web_url_test && ./tests/web_html_test && ./tests/web_proto_test && \
	    ./tests/web_history_test && ./tests/web_store_test && ./tests/web_places_test && ./tests/web_fetch_test && \
	    ./tests/web_image_test && ./tests/web_tiles_test && ./tests/web_atp_test && \
	    ./tests/browser_view_test && ./tests/browser_tabs_test && ./tests/pos_clipboard_test && \
	    ./tests/browser_session_test tools/browser/pos-browser

# Library (docs/apps/LIBRARY.md), a feasibility prototype: an offline Kiwix
# .zim collection read through Browser's screen in Library mode. The view's
# Library mode is tested with every `make test` (tests/library_view_test).
# The helper, pos-library, links libzim (C++, GPL-2.0-or-later, not in the
# image and not in Buildroot) and is built only when asked for, with
# LIBZIM_CFLAGS/LIBZIM_LIBS pointing at a libzim built outside this tree
# (tools/library/build_libzim.sh); it is not in $(BINS), not installed and not
# in the image. It decodes pictures with the image's libjpeg, libpng and
# libwebp, and links no HTTP client.
LIBZIM_CFLAGS ?=
LIBZIM_LIBS ?= -lzim
LIBRARY_IMAGE_CFLAGS ?= $(BROWSER_IMAGE_CFLAGS)
LIBRARY_IMAGE_LIBS ?= -ljpeg -lpng -lwebp
POS_LIBRARY_OBJS := tools/library/pos_library.o $(WEB_APP_OBJS) $(WEB_DIR)/web_html.o $(WEB_DIR)/web_image_lib.o \
                    $(PATHS_OBJS) $(LOG_OBJS)
LIBRARY_TESTS := tests/library_view_test

$(WEB_DIR)/web_image_lib.o: $(WEB_DIR)/web_image.c
	$(CC) $(ALL_CFLAGS) -DBROWSER_HAVE_JPEG -DBROWSER_HAVE_PNG -DBROWSER_HAVE_WEBP $(LIBRARY_IMAGE_CFLAGS) -c -o $@ $<

tools/library/pos_library.o: tools/library/pos_library.cpp
	$(CXX) $(CXXFLAGS) -std=gnu++17 $(COMMON_FLAGS) $(DEPFLAGS) $(LIBZIM_CFLAGS) -c -o $@ $<

tools/library/pos-library: $(POS_LIBRARY_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS) $(LIBZIM_LIBS) $(LIBRARY_IMAGE_LIBS) -lm -lpthread

tests/library_view_test.o: tests/library_view_test.c
	$(CC) $(ALL_CFLAGS) -I$(BROWSER_DIR) -c -o $@ $<

tests/library_view_test: tests/library_view_test.o $(BROWSER_DIR)/browser_view.o $(BROWSER_DIR)/browser_tabs.o $(WEB_APP_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

.PHONY: library library-test
library: tools/library/pos-library

# Needs LIBRARY_ARCHIVE, a real .zim; see docs/apps/LIBRARY.md "Validation".
library-test: tools/library/pos-library $(LIBRARY_TESTS)
	./tests/library_view_test
	bash tests/library_helper_test.sh tools/library/pos-library
	bash tests/library_lint.sh

# Every binary `make test` builds on top of $(BINS). Each of them, and each of
# $(BINS), has to be git-ignored: apply_to_sdk.sh calls an image's BUILD_ID
# "<commit>-dirty" when `git status --porcelain` shows anything, so a single
# untracked test binary in the checkout an image is built from would make it
# claim changes it does not contain. tests/build_outputs_test.sh checks this
# list against .gitignore, so a test added here without an entry there fails.
TEST_BINS := tests/sysd-testhooks tests/netd-testhooks tests/fake_wpa_supplicant tests/wifi_parse_test \
             tests/wifi_store_test tests/airtime_test tests/rf_state_test tests/radiod_tx_test \
             tests/pocketlog_test tests/pocketipc_test \
             tests/pocketsys_test tests/sysd_services_test tests/sysd_logs_test tests/sysd_storage_test tests/sysd_expand_test tests/sysd_radio_test tests/sysd_mesh_test tests/sysd_companion_test tests/system_view_test tests/diag_view_test tests/settings_view_test \
             tests/power_policy_test tests/power_key_test tests/tz_zones_test tests/overlay_model_test \
             tests/theme_test tests/text_size_test \
             tests/settings_test tests/brightness_test tests/volume_test tests/controls_model_test tests/display_geometry_test tests/orientation_test tests/hold_follow_test \
             tests/kbd_presence_test tests/chrome_test tests/home_layout_test tests/hub_layout_test tests/art_format_test \
             tests/paths_test $(FLEET_TESTS) $(RADAR_TESTS) $(TIMBER_TESTS) \
             $(NOTES_TESTS) $(FILES_TESTS) $(CLOCK_TESTS) $(CAL_TESTS) $(CALC_TESTS) tests/kbd_tca8418_test tests/kbd_bus_k230_test \
             $(WAVE_TESTS) $(RIFT_TESTS) $(CAMERA_TESTS) $(ZABBIX_TESTS) $(BROWSER_TESTS) $(REC_TESTS) tests/drmtest_test \
             $(VISION_TESTS) $(GAMES_TESTS) $(DESKBUDDY_TESTS) $(MP3_TESTS) $(VIDEO_TESTS) \
             $(TERMINAL_TESTS) $(HWCTL_TESTS) $(PHOTO_TESTS) $(LIBRARY_TESTS) $(PACKETSHARK_TESTS)

# Native tests only (they execute binaries).
test: all $(TEST_BINS)
	./tests/airtime_test
	./tests/rf_state_test
	./tests/radiod_tx_test
	./tests/pocketlog_test 2>/dev/null
	./tests/paths_test
	./tests/pocketipc_test
	./tests/pocketsys_test
	./tests/sysd_services_test
	./tests/sysd_logs_test
	./tests/sysd_storage_test 2>/dev/null
	./tests/sysd_expand_test 2>/dev/null
	./tests/sysd_radio_test 2>/dev/null
	./tests/sysd_mesh_test 2>/dev/null
	./tests/sysd_companion_test 2>/dev/null
	./tests/wifi_parse_test
	./tests/wifi_store_test
	./tests/system_view_test
	./tests/diag_view_test
	./tests/settings_view_test
	./tests/power_policy_test
	./tests/power_key_test
	./tests/tz_zones_test
	./tests/overlay_model_test
	./tests/theme_test docs/design/themes.json
	./tests/text_size_test
	./tests/settings_test
	./tests/brightness_test
	./tests/volume_test
	./tests/controls_model_test
	./tests/display_geometry_test
	./tests/orientation_test
	./tests/hold_follow_test
	./tests/kbd_presence_test
	./tests/chrome_test
	./tests/home_layout_test
	./tests/hub_layout_test
	./tests/art_format_test ui/assets/doors
	./tests/fleet_rng_test
	./tests/fleet_rules_test
	./tests/fleet_ai_test
	./tests/fleet_save_test
	./tests/fleet_theme_test
	./tests/fleet_sha256_test
	./tests/fleet_proto_test
	./tests/fleet_match_test
	./tests/fleet_mp_sim_test
	./tests/fleet_session_test
	./tests/fleet_view_mp_test
	./tests/fleet_link_test
	./tests/fleet_link_peer_test
	./tests/radar_rng_test
	./tests/radar_types_test
	./tests/radar_rules_test
	./tests/radar_score_test
	./tests/radar_store_test
	./tests/radar_theme_test
	./tests/timber_rng_test
	./tests/timber_types_test
	./tests/timber_tower_test
	./tests/timber_pull_test
	./tests/timber_stability_test
	./tests/timber_score_test
	./tests/timber_collapse_test
	./tests/timber_rules_test
	./tests/timber_replay_test
	./tests/timber_view_test
	./tests/timber_store_test
	./tests/notes_view_test
	./tests/notes_store_test
	./tests/files_fs_test
	TZ=UTC ./tests/files_view_test
	./tests/files_storage_test
	./tests/clock_engine_test
	TZ=UTC ./tests/clock_time_test
	./tests/clock_store_test
	TZ=UTC ./tests/cal_date_test
	./tests/cal_view_test
	./tests/calc_engine_test
	./tests/calc_view_test
	./tests/calc_history_test
	$(GAMES_TEST_RUN)
	$(DESKBUDDY_TEST_RUN)
	./tests/clock_runtime_test
	TZ=UTC ./tests/clock_face_test
	./tests/clock_handoff_test
	./tests/clock_restart_test
	./tests/kbd_tca8418_test
	./tests/kbd_bus_k230_test
	./tests/hw_actions_test
	./tests/kbd_leds_test
	./tests/kbd_battery_test
	./tests/battery_report_test
	./tests/hw_activity_test
	./tests/kbd_light_test
	./tests/pocketaudio_test
	TZ=UTC ./tests/wave_view_test
	./tests/wave_model_test
	./tests/wave_store_test
	./tests/wave_layout_test
	./tests/wave_spectrum_test
	./tests/wave_session_test tests/fake_pos_wave.sh tests/pos-wave-testhooks
	./tests/wave_ctl_test tests/fake_pos_wave.sh
	./tests/wave_modem_test
	./tests/wave_sim_test
	./tests/rift_format_test
	./tests/rift_scope_test
	./tests/rift_maplay_test
	./tests/rift_model_test
	./tests/rift_route_test
	./tests/rift_autocap_test
	./tests/rift_comms_test
	./tests/rift_engine_test
	./tests/rift_reliability_test
	./tests/rift_rxlog_test
	./tests/rift_tropo_test
	./tests/rift_organize_test
	./tests/rift_notify_test
	./tests/rift_tiles_test tools/browser/pos-browser
	./tests/rift_ipc_test
	./tests/pocketcam_test
	./tests/pocketcam_gallery_test
	./tests/camera_state_test
	./tests/camera_layout_test
	./tests/camera_session_test tests/pos-camera-testhooks
	./tests/camera_gallery_test
	./tests/photo_library_test tests/pos-camera-testhooks
	$(VISION_TEST_RUN)
	./tests/zbx_model_test
	./tests/zbx_proto_test
	./tests/zbx_api_test
	./tests/zbx_config_test
	./tests/zbx_client_test
	./tests/zbx_settings_test
	TZ=UTC ./tests/zabbix_view_test
	./tests/zabbix_session_test tools/zabbix/pos-zabbix
	bash tests/zabbix_http_test.sh
	$(PACKETSHARK_TEST_RUN)
	./tests/web_url_test
	./tests/web_html_test
	./tests/web_proto_test
	./tests/web_history_test
	./tests/web_store_test
	./tests/web_places_test
	./tests/web_fetch_test
	./tests/web_image_test
	./tests/web_tiles_test
	./tests/web_atp_test
	./tests/browser_view_test
	./tests/browser_tabs_test
	./tests/pos_clipboard_test
	./tests/library_view_test
	./tests/browser_session_test tools/browser/pos-browser
	bash tests/browser_http_test.sh
	$(REC_TEST_RUN)
	bash tests/rec_tool_test.sh
	$(MP3_TEST_RUN)
	$(VIDEO_TEST_RUN)
	$(TERMINAL_TEST_RUN)
	bash tests/wave_tool_test.sh
	bash tests/audio_recovery_test.sh
	bash tests/capture_settle_test.sh
	bash tests/wave_spectrum_tool_test.sh
	bash tests/wave_lint.sh
	bash tests/kbd_lint.sh
	bash tests/radiod_mock_test.sh
	bash tests/radiod_async_test.sh
	bash tests/radiod_power_test.sh
	bash tests/sysd_test.sh
	bash tests/sysd_companion_lint.sh
	bash tests/netd_test.sh
	bash tests/supervise_test.sh
	bash tests/initscript_test.sh
	bash tests/tailscale_test.sh
	bash tests/first_boot_default_test.sh
	bash tests/phase3_migration_test.sh
	bash tests/package_sync_test.sh
	bash tests/notices_test.sh
	bash tests/license_audit_test.sh
	bash tests/boot_splash_test.sh
	bash tests/brand_mark_test.sh
	bash tests/app_icons_test.sh
	bash tests/doors_ui_assets_test.sh
	bash tests/identity_test.sh
	bash tests/style_lint.sh
	bash tests/build_deps_test.sh
	bash tests/build_outputs_test.sh
	bash tests/required_gates_test.sh
	bash tests/build_provenance_test.sh
	bash tests/provenance_state_test.sh
	bash tests/kernel_patches_test.sh
	bash tests/image_contents_test.sh
	bash tests/deploy_staging_test.sh
	bash tests/splash_image_test.sh
	bash tests/hwcheck_test.sh
	./tests/drmtest_test
	bash tests/display_boot_test.sh
	bash tests/fleet_lint.sh
	bash tests/radar_lint.sh
	bash tests/timber_lint.sh
	bash tests/notes_lint.sh
	bash tests/files_lint.sh
	bash tests/clock_lint.sh
	bash tests/calendar_lint.sh
	bash tests/calculator_lint.sh
	bash tests/settings_lint.sh
	bash tests/system_lint.sh
	bash tests/rift_lint.sh
	bash tests/camera_lint.sh
	bash tests/photo_lint.sh
	bash tests/zabbix_lint.sh
	bash tests/browser_lint.sh
	bash tests/library_lint.sh
	bash tests/recorder_lint.sh
	bash tests/mp3_lint.sh
	bash tests/vision_lint.sh
	bash tests/video_lint.sh
	bash tests/g2048_lint.sh
	bash tests/sol_lint.sh
	bash tests/bj_lint.sh
	bash tests/deskbuddy_lint.sh
	bash tests/poker_lint.sh
	bash tests/terminal_lint.sh

install: all meshcored-shipping-check
# The command-line tool is installed as doors, and pos is a symlink to it: one
# binary under two names, pos a permanent alias (ADR-005 decision 5). Invoked
# as pos it prints what pos always printed (tools/pos/pos_cli.h). The build
# output keeps its name, tools/pos/pos, like the pos-* helpers keep theirs.
# ln -f replaces the regular file an earlier install left under the old name.
	install -D -m 0755 tools/pos/pos $(DESTDIR)$(PREFIX)/bin/doors
	ln -sfn doors $(DESTDIR)$(PREFIX)/bin/pos
	install -D -m 0755 tools/hwcheck/hwcheck.sh $(DESTDIR)$(PREFIX)/bin/pos-hwcheck
	install -D -m 0755 tools/hwcheck/pos-spixfer $(DESTDIR)$(PREFIX)/bin/pos-spixfer
	install -D -m 0755 tools/wave/pos-wave $(DESTDIR)$(PREFIX)/bin/pos-wave
	install -D -m 0755 tools/camera/pos-camera $(DESTDIR)$(PREFIX)/bin/pos-camera
	install -D -m 0755 tools/zabbix/pos-zabbix $(DESTDIR)$(PREFIX)/bin/pos-zabbix
	install -D -m 0755 tools/capture/pos-capture $(DESTDIR)$(PREFIX)/bin/pos-capture
	install -D -m 0755 tools/browser/pos-browser $(DESTDIR)$(PREFIX)/bin/pos-browser
	install -D -m 0755 tools/audio-effects/pos-audio-effects $(DESTDIR)$(PREFIX)/bin/pos-audio-effects
	install -D -m 0755 tools/recorder/pos-record $(DESTDIR)$(PREFIX)/bin/pos-record
	install -D -m 0755 tools/mp3/pos-mp3 $(DESTDIR)$(PREFIX)/bin/pos-mp3
	install -D -m 0755 tools/vision/pos-vision $(DESTDIR)$(PREFIX)/bin/pos-vision
	install -D -m 0755 tools/video/pos-video $(DESTDIR)$(PREFIX)/bin/pos-video
	install -D -m 0755 tools/drmtest/pos-drmtest $(DESTDIR)$(PREFIX)/bin/pos-drmtest
	install -D -m 0755 tools/display/pos-display-boot.sh $(DESTDIR)$(PREFIX)/bin/pos-display-boot
	install -D -m 0755 services/radiod/radiod $(DESTDIR)$(PREFIX)/sbin/radiod
	install -D -m 0755 services/sysd/sysd $(DESTDIR)$(PREFIX)/sbin/sysd
	install -D -m 0755 services/netd/netd $(DESTDIR)$(PREFIX)/sbin/netd
	install -D -m 0755 tools/supervise/pos-supervise $(DESTDIR)$(PREFIX)/bin/pos-supervise
# meshcored only when it was built. Installing it does not start it: the init
# script ships disabled and has to be switched on per unit, because starting
# it acquires the radio (docs/services/MESHCORED.md).
ifeq ($(ENABLE_MESHCORED),1)
	install -D -m 0755 services/meshcored/meshcored $(DESTDIR)$(PREFIX)/sbin/meshcored
endif
# peerd likewise only when it was asked for and built (make ENABLE_PEERD=1
# peerd). No init script is installed with it yet: nothing starts it.
ifeq ($(ENABLE_PEERD),1)
	install -D -m 0755 services/peerd/peerd $(DESTDIR)$(PREFIX)/sbin/peerd
endif
# gatewayd with ENABLE_GATEWAYD=1, which the image's package sets (ADR-019
# amendment 2). Installing it starts nothing: its init script, S70gatewayd,
# comes with the rootfs overlay like every other Doors init script and ships
# disabled (GATEWAYD_ENABLE=0) until a unit is switched on in Settings >
# Companion (docs/services/GATEWAYD.md).
ifeq ($(ENABLE_GATEWAYD),1)
	install -D -m 0755 services/gatewayd/gatewayd $(DESTDIR)$(PREFIX)/sbin/gatewayd
endif
# The third-party notices travel with the binaries that need them. Under
# share/doors rather than share/doc, which Buildroot strips from the target.
# share/pocketos, where they were through v0.0.9, stays a directory holding a
# symlink to them (ADR-005 Phase 2): the old path still reads the same file,
# and a bench deploy over a PocketOS-era unit replaces the copy it had there
# rather than leaving it to go stale. The directory itself is not turned into
# a link, which BusyBox tar could not unpack over the existing directory.
	install -D -m 0644 THIRD_PARTY_NOTICES.txt $(DESTDIR)$(PREFIX)/share/doors/THIRD_PARTY_NOTICES.txt
	install -d -m 0755 $(DESTDIR)$(PREFIX)/share/pocketos
	ln -sfn ../doors/THIRD_PARTY_NOTICES.txt $(DESTDIR)$(PREFIX)/share/pocketos/THIRD_PARTY_NOTICES.txt
# Doors' own licence, Apache-2.0 (ADR-013), and its NOTICE file go beside them:
# Apache-2.0 section 4 asks a redistribution to carry both. Only under the new
# directory: nothing ever read them under share/pocketos.
	install -D -m 0644 LICENSE $(DESTDIR)$(PREFIX)/share/doors/LICENSE
	install -D -m 0644 NOTICE $(DESTDIR)$(PREFIX)/share/doors/NOTICE
# The DOORS shell's runtime art (ui/shell/art.h): backgrounds and launcher
# icons, read by the shell from files so only the screen in front is in
# memory. The design sources stay in docs/ and never reach the image.
	install -d -m 0755 $(DESTDIR)$(PREFIX)/share/doors/ui
	install -m 0644 ui/assets/doors/*.bin $(DESTDIR)$(PREFIX)/share/doors/ui/
# /etc/doors-release: line 1 stays the bare version, so every reader that
# takes the first line keeps working, and the build identity follows as a
# key=value line (system.info release_file and release_build, `pos system
# info`). The build id is the same one compiled into the binaries above.
# /etc/pocketos-release, the name every release up to v0.0.9 used, is a
# symlink to it (ADR-005 Phase 2): one file, so the two names cannot disagree.
# Same directory, so the link resolves inside the Buildroot target tree and
# BusyBox tar creates it on the spot during a bench deploy. ln -f replaces the
# regular file an earlier install left there.
	install -d -m 0755 $(DESTDIR)/etc
	printf '%s\nBUILD_ID=%s\n' '$(POCKETOS_VERSION)' '$(POCKETOS_BUILD_ID)' \
		> $(DESTDIR)/etc/doors-release
	chmod 0644 $(DESTDIR)/etc/doors-release
	ln -sfn doors-release $(DESTDIR)/etc/pocketos-release

DEPFILES := $(shell find apps core services tools ui tests $(RADIOLIB_DIR) -name '*.d' 2>/dev/null)
-include $(DEPFILES)

clean:
	rm -f tests/poker_engine_test-asan
	$(MAKE) -C tools/meshcore-frame clean
	rm -f $(DEPFILES) $(BINS) $(POS_OBJS) $(RADIOD_OBJS) $(SYSD_OBJS) $(NETD_OBJS) tests/netd_sys_hooks.o tests/netd-testhooks tests/fake_wpa_supplicant tests/fake_wpa_supplicant.o tests/wifi_parse_test tests/wifi_parse_test.o tests/wifi_store_test tests/wifi_store_test.otests/pocketsys_test tests/pocketsys_test.o tests/pocketsys_hooks.o tests/sysd_services_test tests/sysd_services_test.o tests/sysd_logs_test tests/sysd_logs_test.o tests/sysd_storage_test tests/sysd_storage_test.o tests/sysd_expand_test tests/sysd_expand_test.o tests/sysd-testhooks tests/sysd_power_hooks.o tests/sysd_companion_hooks.o tests/sysd_companion_test tests/sysd_companion_test.o services/gatewayd/gw_gate.o tests/system_view_test tests/system_view_test.o apps/system/system_view.o tests/settings_view_test tests/settings_view_test.o apps/settings/settings_view.o$(SX1262_OBJS) $(THEME_OBJS) $(FLEET_OBJS) $(FLEET_NET_OBJS) $(FLEET_LINK_OBJS) apps/fleet/link/fleet_link_mesh.o apps/fleet/link/fleet_link_peer.o tests/fake_peerd.o tests/fake_peerd_main.o tests/fleet_link_peer_real tests/fleet_link_peer_real.o tests/fleet_lan_player tests/fleet_lan_player.o $(FLEET_VIEW_MP_OBJS) $(FLEET_TESTS) $(FLEET_TESTS:=.o) $(RADAR_OBJS) $(RADAR_APP_OBJS) $(RADAR_TESTS) $(RADAR_TESTS:=.o) tests/airtime_test tests/airtime_test.o tests/pocketlog_test tests/pocketlog_test.o tests/pocketipc_test tests/pocketipc_test.o tests/theme_test tests/theme_test.o tests/text_size_test tests/text_size_test.o tests/settings_test tests/settings_test.o ui/shell/settings.o tests/brightness_test tests/brightness_test.o ui/shell/brightness.o tests/display_geometry_test tests/display_geometry_test.o ui/pocketui/pos_display.o tests/orientation_test tests/orientation_test.o ui/shell/orientation.o ui/shell/kbd_presence.o tests/kbd_presence_test tests/kbd_presence_test.o tests/paths_test tests/paths_test.o $(PATHS_OBJS) tools/hwcheck/spixfer.o $(TIMBER_OBJS) $(TIMBER_TESTS) $(TIMBER_TESTS:=.o) $(NOTES_OBJS) $(NOTES_TESTS) $(NOTES_TESTS:=.o) $(FILES_OBJS) $(FILES_TESTS) $(FILES_TESTS:=.o) $(TIMBER_UI_OBJS) $(CLOCK_OBJS) $(CLOCK_TESTS) $(CLOCK_TESTS:=.o) $(CAL_OBJS) $(CAL_TESTS) $(CAL_TESTS:=.o) $(CALC_OBJS) $(CALC_TESTS) $(CALC_TESTS:=.o) $(POS_WAVE_OBJS) $(WAVE_OBJS) $(WAVE_TESTS) $(WAVE_TESTS:=.o) tests/wave_channel.o tests/pos_wave_hooks.o tests/fake_audio_backend.o $(RIFT_OBJS) $(RIFT_TESTS) $(RIFT_TESTS:=.o) tests/fake_meshcored.o tests/fake_meshcored_main.o $(CAM_OBJS) $(CAMERA_OBJS) $(CAMERA_TESTS) $(CAMERA_TESTS:=.o) $(PHOTO_TESTS) $(PHOTO_TESTS:=.o) tests/pos_camera_hooks.o tools/camera/pos_camera.o tests/volume_test tests/volume_test.o ui/shell/volume.o tests/controls_model_test tests/controls_model_test.o ui/shell/controls_model.o tests/hub_layout_test tests/hub_layout_test.o ui/shell/hub_layout.o apps/system/diag_view.o tests/diag_view_test tests/diag_view_test.o $(ZBX_OBJS) core/zabbix/zbx_http_curl.o core/zabbix/zbx_http_none.o $(ZABBIX_OBJS) $(ZABBIX_TESTS) $(ZABBIX_TESTS:=.o) tools/zabbix/pos_zabbix.o tools/zabbix/pos_zabbix_mock.o $(WEB_HELPER_OBJS) $(WEB_DIR)/web_fetch_curl.o $(WEB_DIR)/web_fetch_none.o $(WEB_DIR)/web_image_dec.o $(WEB_DIR)/web_image_none.o $(BROWSER_OBJS) $(BROWSER_TESTS) $(BROWSER_TESTS:=.o) tools/browser/pos_browser.o $(POS_RECORD_OBJS) $(REC_APP_OBJS) $(REC_TESTS) $(REC_TESTS:=.o) tests/pos_record_hooks.o $(POS_MP3_OBJS) $(MP3_DEC_WAV_OBJS) $(MP3_TOOL_DIR)/mp3_decoder_ffmpeg.o $(MP3_APP_OBJS) $(MP3_TESTS) $(MP3_TESTS:=.o) tests/pos_mp3_hooks.o $(POS_VIDEO_OBJS) $(VIDEO_TOOL_DIR)/video_backend_ffmpeg.o $(VIDEO_APP_OBJS) $(VIDEO_TESTS) $(VIDEO_TESTS:=.o) tests/pos_video_hooks.o $(TERMINAL_OBJS) $(TERMINAL_TESTS) $(TERMINAL_TESTS:=.o) $(POCKETOS_BUILD_STAMP) tests/drmtest_test $(GAMES_OBJS) $(GAMES_TESTS) $(GAMES_TESTS:=.o) $(DB_CORE_OBJS) $(DB_DIR)/db_store.o $(DESKBUDDY_TESTS) $(DESKBUDDY_TESTS:=.o) $(HWCTL_OBJS) $(HWCTL_TESTS) $(HWCTL_TESTS:=.o) $(LIBRARY_TESTS) $(LIBRARY_TESTS:=.o) $(WEB_DIR)/web_image_lib.o tools/library/pos_library.o tools/library/pos-library $(PPC_OBJS) $(PPC_DIR)/ppc_source_pcap.o $(PPC_DIR)/ppc_source_none.o tools/capture/pos_capture.o $(PSK_OBJS) $(PACKETSHARK_TESTS) $(PACKETSHARK_TESTS:=.o) tests/pos_capture_hooks.o

# The files `make all` and `make test` produce, one to a line, for
# tests/build_outputs_test.sh.
print-build-outputs:
	@printf '%s\n' $(BINS) $(TEST_BINS) $(POCKETOS_BUILD_STAMP)

# meshcore-frame (tools/meshcore-frame): a host-side tool that builds and
# parses MeshCore wire frames from the real MeshCore protocol and crypto
# sources, for proving K230-to-MeshCore interoperability over radiod. It has
# its own Makefile and its own prerequisites - two ignored upstream checkouts
# a Doors build does not need - so it is reached by name and stays out of
# all, test and install. Nothing it produces is installed or reaches an
# image, and its build outputs are git-ignored like every other one here.
meshcore-frame:
	$(MAKE) -C tools/meshcore-frame

# The suite plain, then the same suite under the address and
# undefined-behaviour sanitizers.
meshcore-frame-test:
	$(MAKE) -C tools/meshcore-frame test
	$(MAKE) -C tools/meshcore-frame ASAN=1 test

# protocols/meshcore: the portable MeshCore protocol core (P1A). Reached by
# name for the same reasons meshcore-frame is - it needs the same two ignored
# upstream checkouts a Doors build does not - and, additionally, because
# nothing links it yet. There is no MeshCore service; when there is, it will
# depend on this library and this library will join `all`.
#
# It does not touch radiod, does not define a service, and is not installed.
meshcore-core:
	$(MAKE) -C protocols/meshcore $(MESHCORE_TREES)

# The three suites plain, then the same three under the address and
# undefined-behaviour sanitizers. Both runs end with tests/meshcore_lint.sh,
# which is what keeps the portable boundary from quietly widening.
#
# Then the build-integrity check, once rather than twice: it drives its own
# out-of-tree builds against throwaway clones of the two vendored trees, so
# it is a nested make and belongs here rather than inside the library's own
# `test` target. Nothing it does touches vendor/RIFT, vendor/Crypto or
# protocols/meshcore/build.
meshcore-core-test:
	$(MAKE) -C protocols/meshcore $(MESHCORE_TREES) test
	$(MAKE) -C protocols/meshcore $(MESHCORE_TREES) ASAN=1 test
	bash tests/meshcore_build_deps_test.sh

# The cross-compile check. The portable core has to build for the board it is
# eventually going to run on, and riscv64 is where `unsigned long` being
# 64-bit stops being an x86-64 coincidence and starts being the thing the
# protocol clock depends on. Object-only: there is nothing to link yet, and
# the tests cannot run here.
#
#   make meshcore-core-riscv64 CROSS=/opt/toolchain/.../bin/riscv64-unknown-linux-gnu-
CROSS ?= riscv64-unknown-linux-gnu-
meshcore-core-riscv64:
	$(MAKE) -C protocols/meshcore $(MESHCORE_TREES) \
	        CC=$(CROSS)gcc CXX=$(CROSS)g++ AR=$(CROSS)ar \
	        CXXFLAGS="-O2 -mcpu=c908v -mtune=c908" OBJDIR=build-riscv64 \
	        LIB=libmeshcore-riscv64.a

# ---- meshcored's own suite ------------------------------------------------
#
# Reached by name for the same reason the service is built by name: it needs
# the two upstream checkouts. Nothing here is in `make all` or `make test`.
#
#   make meshcored             build the service
#   make meshcored-test        its tests, plain then sanitised, then the lint
#                              and the two host integration suites
#
# The riscv64 check is the ordinary cross-build with the switch on, in a copy
# of the tree (docs/BUILD_ENVIRONMENT.md; objects land beside their sources,
# so a cross-build in the working checkout would clobber the host ones):
#
#   make ENABLE_MESHCORED=1 CC=<cross>gcc CXX=<cross>g++ AR=<cross>ar \
#        CFLAGS="--sysroot=$$SYSROOT -O2 -Wall -Wextra" \
#        CXXFLAGS="--sysroot=$$SYSROOT -O2" LDFLAGS="--sysroot=$$SYSROOT" all
#
# meshcore-lib is a prerequisite of the binary and forwards CC/CXX/AR, so
# that one line builds libmeshcore.a for the target too.
meshcored: meshcore-lib services/meshcored/meshcored

MESHCORED_SAN := -fsanitize=address,undefined -fno-omit-frame-pointer \
                 -fno-sanitize-recover=all -g
MESHCORE_LIB_ASAN := $(MESHCORE_DIR)/libmeshcore-asan.a
MESHCORED_TESTS := tests/meshcored_util_test tests/meshcored_txmap_test \
                   tests/meshcored_store_test tests/meshcored_runtime_test \
                   tests/meshcored_repeater_test tests/meshcored_rxlog_test
MESHCORED_TESTS_ASAN := $(addsuffix -asan,$(MESHCORED_TESTS))

.PHONY: meshcore-lib-asan
meshcore-lib-asan:
	$(MAKE) -C $(MESHCORE_DIR) ASAN=1 CC="$(CC)" CXX="$(CXX)" AR="$(AR)" CXXFLAGS="$(CXXFLAGS)" \
	        $(MESHCORE_TREES)

tests/meshcored_util_test: tests/meshcored_util_test.o services/meshcored/mcd_util.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/meshcored_txmap_test: tests/meshcored_txmap_test.o services/meshcored/tx_map.o
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS)

tests/meshcored_util_test.o tests/meshcored_txmap_test.o: ALL_CFLAGS += -Iservices/meshcored

# The store's own suite links a SECOND build of mesh_store.cpp, the one with
# the directory-fsync hook. A directory flush does not fail on a working
# filesystem, so without it that error path would never be executed and its
# handling would be a guess. The shipped object does not carry the hook and
# tests/meshcored_lint.sh checks that - the same arrangement sysd, netd,
# pos-wave and protocols/meshcore's RNG already use.
tests/meshcored_store_hooks.o: services/meshcored/mesh_store.cpp
	$(CXX) $(MESHCORED_CXXFLAGS) -DMCD_STORE_TEST_HOOKS=1 -c -o $@ $<

tests/meshcored_store_test: meshcore-lib tests/meshcored_store_test.o tests/meshcored_store_hooks.o
	$(CXX) $(CXXFLAGS) -o $@ tests/meshcored_store_test.o tests/meshcored_store_hooks.o \
	       $(MESHCORE_LIB) $(LDFLAGS)

tests/meshcored_runtime_test: meshcore-lib tests/meshcored_runtime_test.o $(MESHCORED_CXX_OBJS) \
                              services/meshcored/mcd_util.o services/radiod/airtime.o
	$(CXX) $(CXXFLAGS) -o $@ tests/meshcored_runtime_test.o $(MESHCORED_CXX_OBJS) \
	       services/meshcored/mcd_util.o services/radiod/airtime.o \
	       $(MESHCORE_LIB) $(LDFLAGS)

# The receive log (mesh_rxlog.h, docs/api/mesh.md "The receive log"): the
# same two-runtimes-and-an-air arrangement as the runtime suite, kept apart
# so the observation hook's cases read on their own.
tests/meshcored_rxlog_test: meshcore-lib tests/meshcored_rxlog_test.o $(MESHCORED_CXX_OBJS) \
                            services/meshcored/mcd_util.o services/radiod/airtime.o
	$(CXX) $(CXXFLAGS) -o $@ tests/meshcored_rxlog_test.o $(MESHCORED_CXX_OBJS) \
	       services/meshcored/mcd_util.o services/radiod/airtime.o \
	       $(MESHCORE_LIB) $(LDFLAGS)

# The repeater session against a test repeater built from upstream's
# simple_repeater handlers (tests/meshcored_repeater_test.cpp).
tests/meshcored_repeater_test: meshcore-lib tests/meshcored_repeater_test.o $(MESHCORED_CXX_OBJS) \
                               services/meshcored/mcd_util.o services/radiod/airtime.o
	$(CXX) $(CXXFLAGS) -o $@ tests/meshcored_repeater_test.o $(MESHCORED_CXX_OBJS) \
	       services/meshcored/mcd_util.o services/radiod/airtime.o \
	       $(MESHCORE_LIB) $(LDFLAGS)

tests/meshcored_repeater_test.o: tests/meshcored_repeater_test.cpp
	$(CXX) $(MESHCORED_CXXFLAGS) -c -o $@ $<

tests/meshcored_store_test.o: tests/meshcored_store_test.cpp
	$(CXX) $(MESHCORED_CXXFLAGS) -DMCD_STORE_TEST_HOOKS=1 -c -o $@ $<

tests/meshcored_runtime_test.o: tests/meshcored_runtime_test.cpp
	$(CXX) $(MESHCORED_CXXFLAGS) -c -o $@ $<

tests/meshcored_rxlog_test.o: tests/meshcored_rxlog_test.cpp
	$(CXX) $(MESHCORED_CXXFLAGS) -c -o $@ $<

# The sanitised builds compile from source into their own binaries rather
# than reusing the objects above, so the two builds can never share a stale
# one. ed25519's signed-limb shifts keep their narrow UBSan exemption inside
# protocols/meshcore, which builds its own sanitised library.
tests/meshcored_util_test-asan: tests/meshcored_util_test.c services/meshcored/mcd_util.c
	$(CC) $(ALL_CFLAGS) $(MESHCORED_SAN) -Iservices/meshcored -o $@ $^ $(LDFLAGS)

tests/meshcored_txmap_test-asan: tests/meshcored_txmap_test.c services/meshcored/tx_map.c
	$(CC) $(ALL_CFLAGS) $(MESHCORED_SAN) -Iservices/meshcored -o $@ $^ $(LDFLAGS)

tests/meshcored_airtime_asan.o: services/radiod/airtime.c
	$(CC) $(ALL_CFLAGS) $(MESHCORED_SAN) -Iservices/radiod -c -o $@ $<

tests/meshcored_util_asan.o: services/meshcored/mcd_util.c
	$(CC) $(ALL_CFLAGS) $(MESHCORED_SAN) -Iservices/meshcored -c -o $@ $<

tests/meshcored_store_test-asan: meshcore-lib-asan tests/meshcored_store_test.cpp \
                                 services/meshcored/mesh_store.cpp
	$(CXX) $(MESHCORED_CXXFLAGS) -DMCD_STORE_TEST_HOOKS=1 $(MESHCORED_SAN) -o $@ \
	       tests/meshcored_store_test.cpp services/meshcored/mesh_store.cpp \
	       $(MESHCORE_LIB_ASAN) $(LDFLAGS)

MESHCORED_CXX_SRCS := $(MESHCORED_CXX_OBJS:.o=.cpp)

tests/meshcored_runtime_test-asan: meshcore-lib-asan tests/meshcored_runtime_test.cpp \
                                   $(MESHCORED_CXX_SRCS) \
                                   tests/meshcored_airtime_asan.o \
                                   tests/meshcored_util_asan.o
	$(CXX) $(MESHCORED_CXXFLAGS) $(MESHCORED_SAN) -o $@ \
	       tests/meshcored_runtime_test.cpp $(MESHCORED_CXX_SRCS) \
	       tests/meshcored_airtime_asan.o \
	       tests/meshcored_util_asan.o $(MESHCORE_LIB_ASAN) $(LDFLAGS)

tests/meshcored_repeater_test-asan: meshcore-lib-asan tests/meshcored_repeater_test.cpp \
                                    $(MESHCORED_CXX_SRCS) \
                                    tests/meshcored_airtime_asan.o \
                                    tests/meshcored_util_asan.o
	$(CXX) $(MESHCORED_CXXFLAGS) $(MESHCORED_SAN) -o $@ \
	       tests/meshcored_repeater_test.cpp $(MESHCORED_CXX_SRCS) \
	       tests/meshcored_airtime_asan.o \
	       tests/meshcored_util_asan.o $(MESHCORE_LIB_ASAN) $(LDFLAGS)

tests/meshcored_rxlog_test-asan: meshcore-lib-asan tests/meshcored_rxlog_test.cpp \
                                 $(MESHCORED_CXX_SRCS) \
                                 tests/meshcored_airtime_asan.o \
                                 tests/meshcored_util_asan.o
	$(CXX) $(MESHCORED_CXXFLAGS) $(MESHCORED_SAN) -o $@ \
	       tests/meshcored_rxlog_test.cpp $(MESHCORED_CXX_SRCS) \
	       tests/meshcored_airtime_asan.o \
	       tests/meshcored_util_asan.o $(MESHCORE_LIB_ASAN) $(LDFLAGS)

# LSAN_OPTIONS points at protocols/meshcore's suppression file, which
# suppresses exactly two vendored constructors: StaticPoolPacketManager and
# PacketQueue allocate with `new` and never free, which is harmless for a
# pool that lives as long as the process and is recorded as upstream debt.
MESHCORED_LSAN := suppressions=$(CURDIR)/$(MESHCORE_DIR)/lsan.supp

meshcored-test: meshcored $(MESHCORED_TESTS) $(MESHCORED_TESTS_ASAN)
	./tests/meshcored_util_test
	./tests/meshcored_txmap_test
	./tests/meshcored_store_test
	./tests/meshcored_runtime_test
	./tests/meshcored_repeater_test
	./tests/meshcored_rxlog_test
	LSAN_OPTIONS=$(MESHCORED_LSAN) ./tests/meshcored_util_test-asan
	LSAN_OPTIONS=$(MESHCORED_LSAN) ./tests/meshcored_txmap_test-asan
	LSAN_OPTIONS=$(MESHCORED_LSAN) ./tests/meshcored_store_test-asan
	LSAN_OPTIONS=$(MESHCORED_LSAN) ./tests/meshcored_runtime_test-asan
	LSAN_OPTIONS=$(MESHCORED_LSAN) ./tests/meshcored_repeater_test-asan
	LSAN_OPTIONS=$(MESHCORED_LSAN) ./tests/meshcored_rxlog_test-asan
	bash tests/meshcored_lint.sh
	bash tests/meshcored_source_identity_test.sh
	bash tests/meshcored_service_test.sh
	bash tests/meshcored_harness_test.sh

# The hardware test's IPC helper: one request with raw JSON params (arrays and
# null, which `pos call` cannot express). Built by name, cross-built the same
# way as meshcored, copied to a unit only for tests/hw/mesh_explicit_path_rf.sh.
tests/hw/pos-ipc-json: tests/hw/pos_ipc_json.o $(IPC_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

meshcored-clean:
	rm -f $(MESHCORED_C_OBJS) $(MESHCORED_CXX_OBJS) services/meshcored/meshcored \
	      $(MESHCORED_TESTS) $(MESHCORED_TESTS_ASAN) $(MESHCORED_TESTS:=.o) \
	      tests/meshcored_airtime_asan.o tests/meshcored_util_asan.o \
	      tests/meshcored_store_hooks.o tests/hw/pos-ipc-json tests/hw/pos_ipc_json.o \
	      services/meshcored/*.d tests/meshcored_*.d

.PHONY: all test install clean poker-test poker-san-test sx1262-objs print-build-outputs browser-san-test \
        meshcore-frame meshcore-frame-test \
        meshcore-core meshcore-core-test meshcore-core-riscv64 \
        meshcored meshcored-test meshcored-clean meshcored-shipping-check \
        recorder-test recorder-san-test vision-test vision-san-test games-test deskbuddy-test mp3-test mp3-san-test \
        terminal-test terminal-san-test photo-test photo-san-test

# Neon Outpost has no engine dependency beyond the C library and libm.
.PHONY: neon-outpost-test neon-outpost-san-test
neon-outpost-test:
	CC=$(CC) bash tests/neon_outpost_test.sh
	bash tests/neon_outpost_lint.sh
neon-outpost-san-test:
	CC=$(CC) NEON_BUILD_DIR=out/neon-outpost-san NEON_SANITIZE=1 bash tests/neon_outpost_test.sh

# Foreground audio.effects service; hardware stays behind pocketaudio.
tools/audio-effects/pos-audio-effects: tools/audio-effects/pos_audio_effects.c core/audio_effects/effects.c core/audio_effects/effects.h $(AUDIO_OBJS) $(AUDIO_ALSA_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -Icore -o $@ $(filter %.c %.o,$^) $(LDFLAGS) -lasound -lm
audio-effects: tools/audio-effects/pos-audio-effects
.PHONY: audio-effects

.PHONY: rotorterror-test rotorterror-san-test
ROTOR_TEST_SOURCES = tests/rotor_engine_test.c apps/rotorterror/rotor.c \
    apps/rotorterror/rotor_render.c apps/rotorterror/rotor_store.c \
    core/pocketpaths.c core/audio_effects/effects.c
rotorterror-test: audio-effects
	mkdir -p out/rotorterror
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Iapps/rotorterror -Icore $(ROTOR_TEST_SOURCES) -lm -o out/rotorterror/engine-test
	out/rotorterror/engine-test
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Iapps/rotorterror -Icore tests/rotor_audio_client_test.c apps/rotorterror/rotor_audio.c -o out/rotorterror/audio-client-test
	out/rotorterror/audio-client-test $(CURDIR)/tools/audio-effects/pos-audio-effects
rotorterror-san-test:
	mkdir -p out/rotorterror
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -Iapps/rotorterror -Icore $(ROTOR_TEST_SOURCES) -lm -o out/rotorterror/engine-test-san
	out/rotorterror/engine-test-san

# Fleet's sound client against the real effects service on ALSA null
# (docs/apps/POCKETFLEET.md, Sound): started for a cue, released when quiet,
# never waited for.
.PHONY: fleet-sound-test
fleet-sound-test: audio-effects
	mkdir -p out/fleet
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Iapps/fleet/ui -Icore tests/fleet_sound_test.c apps/fleet/ui/fleet_sound.c -o out/fleet/sound-test
	out/fleet/sound-test $(CURDIR)/tools/audio-effects/pos-audio-effects

# The shared effects client (Radar's, and any later game's) against the real
# service on ALSA null, with Radar's cues.
.PHONY: fx-client-test
fx-client-test: audio-effects
	mkdir -p out/audio-effects
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Icore/audio_effects tests/fx_client_test.c core/audio_effects/fx_client.c -o out/audio-effects/fx-client-test
	out/audio-effects/fx-client-test $(CURDIR)/tools/audio-effects/pos-audio-effects

# Clock's alert sound (apps/clock/clock_alert_sound.c): the patterns as
# arithmetic, then the managed lifecycle - ring, keep ringing, stop, mute,
# busy, killed, absent - against the real service on ALSA null.
.PHONY: clock-sound-test
clock-sound-test: audio-effects
	mkdir -p out/clock
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Iapps/clock -Icore tests/clock_chime_test.c apps/clock/clock_chime.c -o out/clock/chime-test
	out/clock/chime-test
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Iapps/clock -Icore tests/clock_alert_sound_test.c apps/clock/clock_alert_sound.c apps/clock/clock_chime.c core/audio_effects/fx_client.c -o out/clock/alert-sound-test
	out/clock/alert-sound-test $(CURDIR)/tools/audio-effects/pos-audio-effects

.PHONY: relay-nine-test relay-nine-san-test
relay-nine-test: audio-effects
	mkdir -p out/relay-nine
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Iapps/neon-outpost -Itests -Icore tests/relay_engine_test.c apps/neon-outpost/relay.c apps/neon-outpost/relay_render.c apps/neon-outpost/relay_art.c apps/neon-outpost/relay_scale.c core/audio_effects/effects.c -lm -o out/relay-nine/engine-test
	out/relay-nine/engine-test
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Iapps/neon-outpost tests/relay_visual_test.c apps/neon-outpost/relay.c apps/neon-outpost/relay_render.c apps/neon-outpost/relay_art.c apps/neon-outpost/relay_scale.c -lm -o out/relay-nine/visual-test
	out/relay-nine/visual-test
	python3 tests/relay_audio_test.py tools/audio-effects/pos-audio-effects
relay-nine-san-test:
	mkdir -p out/relay-nine
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -Iapps/neon-outpost -Itests -Icore tests/relay_engine_test.c apps/neon-outpost/relay.c apps/neon-outpost/relay_render.c apps/neon-outpost/relay_art.c apps/neon-outpost/relay_scale.c core/audio_effects/effects.c -lm -o out/relay-nine/engine-test-san
	out/relay-nine/engine-test-san
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -Iapps/neon-outpost tests/relay_visual_test.c apps/neon-outpost/relay.c apps/neon-outpost/relay_render.c apps/neon-outpost/relay_art.c apps/neon-outpost/relay_scale.c -lm -o out/relay-nine/visual-test-san
	out/relay-nine/visual-test-san

# ---- peerd: IP peer datagrams (docs/decisions/ADR-017, docs/api/peer.md) ------
#
# Off unless asked for: it needs libsodium, which no Doors image selects yet
# (make ENABLE_PEERD=1 ...). SODIUM_DIR is a prefix holding include/ and
# lib/libsodium.a - a private build of the pinned 1.0.18, minimal
# configuration - or empty for the toolchain's own -lsodium.
#
#   make ENABLE_PEERD=1 SODIUM_DIR=<prefix> peerd        the service
#   make ENABLE_PEERD=1 SODIUM_DIR=<prefix> peerd-test   its tests: plain, then
#                                                        under ASan and UBSan,
#                                                        the fuzzer, the lint
#                                                        and two real peerds
#
# Built in out/peerd by explicit commands, with -Werror, so nothing here
# joins `make all` or `make test` or changes how any other object is built.
ENABLE_PEERD ?= 0
SODIUM_DIR ?=
PEERD_DIR := services/peerd
PEERD_OUT := out/peerd
PEERD_SODIUM_INC := $(if $(SODIUM_DIR),-I$(SODIUM_DIR)/include)
PEERD_SODIUM_LIB := $(if $(SODIUM_DIR),$(SODIUM_DIR)/lib/libsodium.a,-lsodium)
PEERD_CFLAGS := -std=gnu11 -Wall -Wextra -Werror $(COMMON_FLAGS) -I$(PEERD_DIR) $(PEERD_SODIUM_INC)
PEERD_PURE := $(PEERD_DIR)/peer_wire.c $(PEERD_DIR)/peer_replay.c
PEERD_ENGINE := $(PEERD_PURE) $(PEERD_DIR)/peer_crypto.c $(PEERD_DIR)/peer_store.c $(PEERD_DIR)/peer_core.c
PEERD_SERVICE := $(PEERD_DIR)/main.c $(PEERD_DIR)/peer_net.c $(PEERD_ENGINE) core/pocketipc/pocketipc.c \
                 core/pocketipc/server.c core/pocketlog/pocketlog.c core/pocketpaths.c
PEERD_SAN := -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
PEERD_FUZZ_RUNS ?= 400000

.PHONY: peerd peerd-test peerd-plain-test peerd-san-test peerd-fuzz peerd-service-test peerd-check-enabled
peerd-check-enabled:
	@if [ "$(ENABLE_PEERD)" != 1 ]; then \
	    echo "peerd needs libsodium: make ENABLE_PEERD=1 SODIUM_DIR=<prefix> $(MAKECMDGOALS)" >&2; exit 1; fi

peerd: peerd-check-enabled
	mkdir -p $(PEERD_OUT)
	$(CC) $(CFLAGS) -O2 $(PEERD_CFLAGS) $(PEERD_SERVICE) $(PEERD_SODIUM_LIB) $(LDFLAGS) $(LDLIBS) -o $(PEERD_DIR)/peerd

# Each suite twice: as built, and under the address and undefined-behaviour
# sanitizers. $(1) the flags, $(2) a suffix for the binaries.
define PEERD_SUITES
	$(CC) $(1) $(PEERD_CFLAGS) tests/peer_wire_test.c $(PEERD_PURE) -o $(PEERD_OUT)/wire-test$(2)
	$(PEERD_OUT)/wire-test$(2)
	$(CC) $(1) $(PEERD_CFLAGS) tests/peer_replay_test.c $(PEERD_DIR)/peer_replay.c -o $(PEERD_OUT)/replay-test$(2)
	$(PEERD_OUT)/replay-test$(2)
	$(CC) $(1) $(PEERD_CFLAGS) tests/peer_crypto_test.c $(PEERD_PURE) $(PEERD_DIR)/peer_crypto.c $(PEERD_SODIUM_LIB) -o $(PEERD_OUT)/crypto-test$(2)
	$(PEERD_OUT)/crypto-test$(2)
	$(CC) $(1) $(PEERD_CFLAGS) tests/peer_store_test.c $(PEERD_PURE) $(PEERD_DIR)/peer_crypto.c $(PEERD_DIR)/peer_store.c $(PEERD_SODIUM_LIB) -o $(PEERD_OUT)/store-test$(2)
	$(PEERD_OUT)/store-test$(2)
	$(CC) $(1) $(PEERD_CFLAGS) -DPEER_CORE_TEST=1 tests/peer_core_test.c $(PEERD_ENGINE) $(PEERD_SODIUM_LIB) -o $(PEERD_OUT)/core-test$(2)
	$(PEERD_OUT)/core-test$(2)
endef

peerd-plain-test: peerd-check-enabled
	mkdir -p $(PEERD_OUT)
	$(call PEERD_SUITES,-O2,)

peerd-san-test: peerd-check-enabled
	mkdir -p $(PEERD_OUT)
	$(call PEERD_SUITES,$(PEERD_SAN),-san)

# The fuzzer: the frame parser and the whole receive path, under the
# sanitizers, fed random bytes and mutations of genuine frames. The target is
# LLVMFuzzerTestOneInput, so a libFuzzer build can drive it too; this build
# brings its own driver because the build host has gcc only.
peerd-fuzz: peerd-check-enabled
	mkdir -p $(PEERD_OUT)
	$(CC) $(PEERD_SAN) $(PEERD_CFLAGS) -DPEER_FUZZ_STANDALONE=1 tests/peer_fuzz.c $(PEERD_ENGINE) $(PEERD_SODIUM_LIB) -o $(PEERD_OUT)/fuzz
	$(PEERD_OUT)/fuzz $(PEERD_FUZZ_RUNS)

# Two real peerds on two loopback addresses. The hooks build of peer_net.c
# is the only object that can be bound to one address; the shipped peerd does
# not contain the name, which the test checks.
peerd-service-test: peerd
	$(CC) $(CFLAGS) -O2 $(PEERD_CFLAGS) -DPEERD_TEST_HOOKS=1 $(PEERD_SERVICE) $(PEERD_SODIUM_LIB) $(LDFLAGS) $(LDLIBS) -o $(PEERD_OUT)/peerd-testhooks
	$(MAKE) tools/pos/pos
	bash tests/peerd_test.sh

# PocketFleet's LAN link against two real peerds (tests/fleet_link_peer_test
# holds it to a scripted one, in make test). Needs libsodium like the rest of
# this section: make ENABLE_PEERD=1 SODIUM_DIR=... fleet-link-peer-real.
tests/fleet_link_peer_real.o: ALL_CFLAGS += -Iapps/fleet/link
tests/fleet_link_peer_real: tests/fleet_link_peer_real.o $(FLEET_PEER_LINK_OBJS) $(FLEET_NET_OBJS) \
                            $(FLEET_OBJS) $(IPC_OBJS) $(PATHS_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $^ $(LDFLAGS) $(LDLIBS)

.PHONY: fleet-link-peer-real
fleet-link-peer-real: peerd tests/fleet_link_peer_real
	$(CC) $(CFLAGS) -O2 $(PEERD_CFLAGS) -DPEERD_TEST_HOOKS=1 $(PEERD_SERVICE) $(PEERD_SODIUM_LIB) $(LDFLAGS) $(LDLIBS) -o $(PEERD_OUT)/peerd-testhooks
	bash tests/fleet_link_peer_real_test.sh

# M2 package 6: whole matches between two Fleet players (tests/fleet_lan_player:
# the real session, LAN link and match, the AI for a finger) through two
# shipped peerd processes, each in a network namespace of its own - found by
# announcement, under loss, with the app killed and resumed, peerd killed and
# restarted, an address changed mid-match, and across a router that carries no
# broadcast. Needs libsodium and unprivileged user namespaces; a few minutes,
# so it is its own target rather than part of make test:
#   make ENABLE_PEERD=1 SODIUM_DIR=... fleet-lan-e2e
# (The player itself is built with the other Fleet tests, further up.)
.PHONY: fleet-lan-e2e
fleet-lan-e2e: peerd tests/fleet_lan_player
	bash tests/fleet_lan_e2e_test.sh

peerd-test: peerd-plain-test peerd-san-test peerd-fuzz peerd-service-test
	bash tests/peerd_lint.sh

# ---- gatewayd: the Companion Gateway (docs/decisions/ADR-019, docs/api/gateway.md) ----
#
# Off unless asked for, like peerd: no Doors image carries it yet, and putting
# it into one (the init script in the overlay, deploy.sh, the release checks,
# an explicit OpenSSL dependency of the package) is product integration with
# its own go-ahead. It links the OpenSSL already in the image and its sysroot
# (3.4.1; libcurl's backend) and adds no dependency.
#
#   make gatewayd                      the service, services/gatewayd/gatewayd
#   make gatewayd-test                 unit suites plain and under ASan/UBSan,
#                                      the fuzzer, the lint, and the real
#                                      service against TLS clients
#   make ENABLE_GATEWAYD=1 install     also installs it (S70gatewayd is in the rootfs overlay)
#
# Built by explicit commands with -Werror into out/gatewayd. It joins `make all`
# only with ENABLE_GATEWAYD=1 (the image), and changes how no other object is built.
ENABLE_GATEWAYD ?= 0
GATEWAYD_DIR := services/gatewayd
GATEWAYD_OUT := out/gatewayd
GATEWAYD_CFLAGS := -std=gnu11 -Wall -Wextra -Werror $(COMMON_FLAGS) -I$(GATEWAYD_DIR)
GATEWAYD_PURE := $(GATEWAYD_DIR)/gw_util.c $(GATEWAYD_DIR)/gw_frame.c $(GATEWAYD_DIR)/gw_pair.c \
                 $(GATEWAYD_DIR)/gw_policy.c $(GATEWAYD_DIR)/gw_store.c $(GATEWAYD_DIR)/gw_gate.c \
                 $(GATEWAYD_DIR)/gw_journal.c $(GATEWAYD_DIR)/gw_feed.c $(GATEWAYD_DIR)/gw_send.c \
                 $(GATEWAYD_DIR)/gw_capture.c $(GATEWAYD_DIR)/gw_vision.c
GATEWAYD_SERVICE := $(GATEWAYD_DIR)/main.c $(GATEWAYD_DIR)/gw_tls.c $(GATEWAYD_DIR)/gw_uplink.c $(GATEWAYD_PURE) \
                    core/pocketipc/pocketipc.c core/pocketipc/server.c core/pocketlog/pocketlog.c \
                    core/pocketpaths.c
GATEWAYD_LIBS := -lssl -lcrypto
GATEWAYD_SAN := -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
GATEWAYD_FUZZ_RUNS ?= 200000

.PHONY: gatewayd gatewayd-test gatewayd-unit-test gatewayd-fuzz gatewayd-service-test
gatewayd:
	$(CC) $(CFLAGS) -O2 $(GATEWAYD_CFLAGS) $(GATEWAYD_SERVICE) $(LDFLAGS) $(GATEWAYD_LIBS) $(LDLIBS) -o $(GATEWAYD_DIR)/gatewayd

gatewayd-unit-test:
	mkdir -p $(GATEWAYD_OUT)
	$(CC) -O2 $(GATEWAYD_CFLAGS) tests/gatewayd_unit_test.c $(GATEWAYD_PURE) $(GATEWAYD_DIR)/gw_tls.c $(GATEWAYD_LIBS) -lcjson -lm -o $(GATEWAYD_OUT)/unit-test
	$(GATEWAYD_OUT)/unit-test
	$(CC) $(GATEWAYD_SAN) $(GATEWAYD_CFLAGS) tests/gatewayd_unit_test.c $(GATEWAYD_PURE) $(GATEWAYD_DIR)/gw_tls.c $(GATEWAYD_LIBS) -lcjson -lm -o $(GATEWAYD_OUT)/unit-test-san
	$(GATEWAYD_OUT)/unit-test-san

# The parsers of everything a peer or a damaged file can supply, under the
# sanitizers, fed noise and mutations of genuine input.
gatewayd-fuzz:
	mkdir -p $(GATEWAYD_OUT)
	$(CC) $(GATEWAYD_SAN) $(GATEWAYD_CFLAGS) -DGATEWAYD_FUZZ_STANDALONE=1 tests/gatewayd_fuzz.c $(GATEWAYD_PURE) -lcjson -lm -o $(GATEWAYD_OUT)/fuzz
	$(GATEWAYD_OUT)/fuzz $(GATEWAYD_FUZZ_RUNS)

# The real service between fake pocketipc services and real TLS clients:
# once as built and once under the sanitizers. The hooks build is the only
# one that can be bound to an address that is not an interface's or told
# another shadow file; the shipped gatewayd does not contain the options,
# which the lint checks.
gatewayd-service-test: gatewayd
	mkdir -p $(GATEWAYD_OUT)
	$(CC) $(CFLAGS) -O2 $(GATEWAYD_CFLAGS) -DGATEWAYD_TEST_HOOKS=1 $(GATEWAYD_SERVICE) $(LDFLAGS) $(GATEWAYD_LIBS) $(LDLIBS) -o $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/gatewayd_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/gatewayd_mesh_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/gatewayd_send_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/gatewayd_capture_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/gatewayd_capture_regress_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/gatewayd_vision_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/gatewayd_remote_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks
	$(CC) $(GATEWAYD_SAN) $(GATEWAYD_CFLAGS) -DGATEWAYD_TEST_HOOKS=1 $(GATEWAYD_SERVICE) $(LDFLAGS) $(GATEWAYD_LIBS) $(LDLIBS) -o $(GATEWAYD_OUT)/gatewayd-testhooks-san
	python3 tests/gatewayd_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks-san
	python3 tests/gatewayd_mesh_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks-san
	python3 tests/gatewayd_send_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks-san
	python3 tests/gatewayd_capture_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks-san
	python3 tests/gatewayd_capture_regress_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks-san
	python3 tests/gatewayd_vision_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks-san
	python3 tests/gatewayd_remote_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks-san

# The mesh group alone (M4.1), while working on it: the hooks build and its
# suite, without the M2 suite before it.
.PHONY: gatewayd-mesh-test
gatewayd-mesh-test:
	mkdir -p $(GATEWAYD_OUT)
	$(CC) $(CFLAGS) -O2 $(GATEWAYD_CFLAGS) -DGATEWAYD_TEST_HOOKS=1 $(GATEWAYD_SERVICE) $(LDFLAGS) $(GATEWAYD_LIBS) $(LDLIBS) -o $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/gatewayd_mesh_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks

# Sending alone (M4.2), while working on it.
.PHONY: gatewayd-send-test
gatewayd-send-test:
	mkdir -p $(GATEWAYD_OUT)
	$(CC) $(CFLAGS) -O2 $(GATEWAYD_CFLAGS) -DGATEWAYD_TEST_HOOKS=1 $(GATEWAYD_SERVICE) $(LDFLAGS) $(GATEWAYD_LIBS) $(LDLIBS) -o $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/gatewayd_send_e2e_test.py $(GATEWAYD_OUT)/gatewayd-testhooks

# Companion Settings 2.0 end to end on the host (ADR-019 amendment 2): the real
# sysd (test hooks: every Companion path under the test's own root) switches
# the real gatewayd (test hooks) on and off through an S70gatewayd stand-in,
# sets the device password, hardens a fake sshd's configuration, and a TLS
# phone pairs; then sysd restarts, the unit "reboots" with a new binary, and
# everything a unit holds must be as it was.
.PHONY: companion-integration-test
companion-integration-test: tests/sysd-testhooks
	mkdir -p $(GATEWAYD_OUT)
	$(CC) $(CFLAGS) -O2 $(GATEWAYD_CFLAGS) -DGATEWAYD_TEST_HOOKS=1 $(GATEWAYD_SERVICE) $(LDFLAGS) $(GATEWAYD_LIBS) $(LDLIBS) -o $(GATEWAYD_OUT)/gatewayd-testhooks
	python3 tests/companion_settings_integration_test.py $(GATEWAYD_OUT)/gatewayd-testhooks tests/sysd-testhooks

gatewayd-test: gatewayd-unit-test gatewayd-fuzz gatewayd-service-test
	bash tests/gatewayd_lint.sh
