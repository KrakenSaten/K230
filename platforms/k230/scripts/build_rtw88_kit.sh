#!/bin/bash
# Build a runtime-only test kit for a USB RTL8822BU Wi-Fi adapter (rtw88) on
# a Doors unit, without touching the kernel image, /lib/modules or
# /lib/firmware. Evidence and results: docs/hardware/USB_WIFI_MONITOR_GATE.md.
#
# What it makes, in $OUT (default ~/work/rtw88-k230/kit):
#   rtw88_core.ko rtw88_usb.ko rtw88_8822b.ko rtw88_8822bu.ko
#       the in-tree rtw88 driver of the pinned Doors kernel (6.6.36), built as
#       external modules against the configured k230_pocketos_defconfig tree.
#       The unit's kernel has CONFIG_MAC80211=y, CONFIG_CFG80211=y and no
#       CONFIG_MODVERSIONS, so these load into it as long as the tree's
#       .config matches the unit's /proc/config.gz (checked by the gate).
#   fw/rtw88/rtw8822b_fw.bin
#       from upstream linux-firmware at the tag Buildroot 2025.02.1 pins
#       (20250211), fetched by git from git.kernel.org (objects hash-checked by
#       git) and checked here against its known sha256.
#   iw  (optional, IW_SYSROOT set)
#       iw 6.9, the version Buildroot pins, from kernel.org, checked against
#       Buildroot's sha256, linked against the image's libnl-genl-3.
#   INSTALL.sh REMOVE.sh SHA256SUMS
#       INSTALL.sh points the firmware loader at the kit (a runtime module
#       parameter), loads the four modules, and replaces the adapter's
#       managed interface by a monitor-only one, psk-mon0. REMOVE.sh undoes
#       all of it. Nothing survives a reboot.
#
# Run inside WSL. Environment:
#   POCKETOS_VENDOR_DIR  vendor checkout holding k230_linux_sdk (required)
#   TOOLCHAIN            Xuantie toolchain bin directory
#                        (default /opt/toolchain/Xuantie-900-gcc-linux-6.6.0-glibc-x86_64-V3.0.2/bin)
#   IW_SYSROOT           a target sysroot with libnl3 headers and libnl-genl-3
#   IW_CC                target C compiler for iw (default $TOOLCHAIN/riscv64-unknown-linux-gnu-gcc)
#   OUT                  output kit directory
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${POCKETOS_VENDOR_DIR:?set POCKETOS_VENDOR_DIR to the vendor checkout}"
TOOLCHAIN="${TOOLCHAIN:-/opt/toolchain/Xuantie-900-gcc-linux-6.6.0-glibc-x86_64-V3.0.2/bin}"
OUT="${OUT:-$HOME/work/rtw88-k230/kit}"
WORK="$(dirname "$OUT")"

KERNEL_COMMIT=7d4e1f444f461dbe3833bd99a4640e7b6c2cd529
KTREE="$POCKETOS_VENDOR_DIR/k230_linux_sdk/output/k230_pocketos_defconfig/build/linux-$KERNEL_COMMIT"
FW_TAG=20250211
FW_BLOB=0934ffcc77a327285569d135f55b58e8902511b1
FW_SHA256=378ff7b43ae7da18a0311175abc351a1758d25ce553b44f3c5694758efbea84c
IW_VERSION=6.9
IW_SHA256=3f2db22ad41c675242b98ae3942dbf3112548c60a42ff739210f2de4e98e4894

for f in .config Module.symvers include/config/kernel.release; do
	[ -f "$KTREE/$f" ] || { echo "no built kernel tree at $KTREE ($f missing): build k230_pocketos_defconfig's linux first" >&2; exit 1; }
done
[ "$(cat "$KTREE/include/config/kernel.release")" = 6.6.36 ] || { echo "kernel release is not 6.6.36" >&2; exit 1; }
grep -q '^CONFIG_MAC80211=y' "$KTREE/.config" || { echo "the kernel has no built-in mac80211" >&2; exit 1; }
grep -q '^CONFIG_MODVERSIONS=y' "$KTREE/.config" && { echo "CONFIG_MODVERSIONS is set: the external build is not valid for this kernel" >&2; exit 1; }

rm -rf "$OUT" "$WORK/rtw88-src"
mkdir -p "$OUT/fw/rtw88" "$WORK/rtw88-src"

echo "== rtw88 modules from $KTREE"
cp -a "$KTREE/drivers/net/wireless/realtek/rtw88/." "$WORK/rtw88-src/"
make -C "$KTREE" M="$WORK/rtw88-src" ARCH=riscv CROSS_COMPILE="$TOOLCHAIN/riscv64-unknown-linux-gnu-" \
	CONFIG_RTW88=m CONFIG_RTW88_CORE=m CONFIG_RTW88_USB=m CONFIG_RTW88_8822B=m CONFIG_RTW88_8822BU=m \
	-j"$(nproc)" modules
for m in rtw88_core rtw88_usb rtw88_8822b rtw88_8822bu; do
	cp "$WORK/rtw88-src/$m.ko" "$OUT/"
	modinfo -F vermagic "$OUT/$m.ko" | grep -q '^6.6.36 SMP mod_unload riscv' || { echo "$m: unexpected vermagic" >&2; exit 1; }
done

echo "== rtw8822b firmware, linux-firmware $FW_TAG"
if [ ! -d "$WORK/linux-firmware/.git" ]; then
	git clone -q --depth 1 --branch "$FW_TAG" --sparse \
		https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git "$WORK/linux-firmware"
	git -C "$WORK/linux-firmware" sparse-checkout set --no-cone /rtw88/rtw8822b_fw.bin /LICENCE.rtlwifi_firmware.txt /WHENCE
fi
[ "$(git -C "$WORK/linux-firmware" rev-parse HEAD:rtw88/rtw8822b_fw.bin)" = "$FW_BLOB" ] || { echo "firmware blob id differs" >&2; exit 1; }
cp "$WORK/linux-firmware/rtw88/rtw8822b_fw.bin" "$OUT/fw/rtw88/"
cp "$WORK/linux-firmware/LICENCE.rtlwifi_firmware.txt" "$OUT/fw/"
echo "$FW_SHA256  $OUT/fw/rtw88/rtw8822b_fw.bin" | sha256sum -c -

if [ -n "${IW_SYSROOT:-}" ]; then
	echo "== iw $IW_VERSION against $IW_SYSROOT"
	IW_CC="${IW_CC:-$TOOLCHAIN/riscv64-unknown-linux-gnu-gcc}"
	mkdir -p "$WORK/iw-dl" "$WORK/iw-bin"
	[ -f "$WORK/iw-dl/iw-$IW_VERSION.tar.xz" ] ||
		curl -sSfL -o "$WORK/iw-dl/iw-$IW_VERSION.tar.xz" "https://www.kernel.org/pub/software/network/iw/iw-$IW_VERSION.tar.xz"
	echo "$IW_SHA256  $WORK/iw-dl/iw-$IW_VERSION.tar.xz" | sha256sum -c -
	rm -rf "$WORK/iw-$IW_VERSION"; tar -C "$WORK" -xf "$WORK/iw-dl/iw-$IW_VERSION.tar.xz"
	# iw finds libnl through pkg-config only; answer for the target's libnl 3.
	cat > "$WORK/iw-bin/pkg-config" <<EOF
#!/bin/sh
case "\$*" in
  *--cflags*) echo "-I$IW_SYSROOT/usr/include/libnl3" ;;
  *--libs*) echo "-lnl-genl-3 -lnl-3" ;;
  *libnl-3.0*) exit 0 ;;
  *) exit 1 ;;
esac
EOF
	chmod +x "$WORK/iw-bin/pkg-config"
	PATH="$WORK/iw-bin:$PATH" make -C "$WORK/iw-$IW_VERSION" CC="$IW_CC --sysroot=$IW_SYSROOT" -j"$(nproc)"
	cp "$WORK/iw-$IW_VERSION/iw" "$OUT/iw"
fi

cat > "$OUT/INSTALL.sh" <<'EOF'
#!/bin/sh
# Runtime-only: load the rtw88 kit and make the adapter a monitor-only phy.
# Nothing is written outside this folder; REMOVE.sh or a reboot undoes it.
set -e
K="$(cd "$(dirname "$0")" && pwd)"
[ "$(uname -r)" = 6.6.36 ] || { echo "kernel is not 6.6.36" >&2; exit 1; }
(cd "$K" && sha256sum -c SHA256SUMS >/dev/null) || { echo "kit checksums differ" >&2; exit 1; }
[ -f "$K/.fw_path_before" ] || cat /sys/module/firmware_class/parameters/path > "$K/.fw_path_before"
echo -n "$K/fw" > /sys/module/firmware_class/parameters/path
for m in rtw88_core rtw88_usb rtw88_8822b rtw88_8822bu; do
	grep -q "^$m " /proc/modules || insmod "$K/$m.ko"
done
i=0; phy=""
while [ $i -lt 50 ] && [ -z "$phy" ]; do
	for p in /sys/class/ieee80211/*; do
		[ "$(basename "$(readlink "$p/device/driver")")" = rtw_8822bu ] && phy=$(basename "$p")
	done
	[ -z "$phy" ] && { usleep 100000; i=$((i+1)); }
done
[ -n "$phy" ] || { echo "no rtw_8822bu phy appeared (adapter not on USB, or firmware failed: see dmesg)" >&2; exit 1; }
for n in /sys/class/ieee80211/"$phy"/device/net/*; do
	[ -e "$n" ] && "$K/iw" dev "$(basename "$n")" del
done
"$K/iw" phy "$phy" interface add psk-mon0 type monitor
ip link set psk-mon0 up
"$K/iw" dev psk-mon0 set channel "${1:-1}" HT20
echo "psk-mon0 up on $phy, channel ${1:-1} HT20"
EOF

cat > "$OUT/REMOVE.sh" <<'EOF'
#!/bin/sh
# Undo INSTALL.sh: unload the rtw88 modules (their interfaces go with them)
# and restore the firmware loader's search path.
K="$(cd "$(dirname "$0")" && pwd)"
for m in rtw88_8822bu rtw88_8822b rtw88_usb rtw88_core; do
	grep -q "^$m " /proc/modules && rmmod "$m"
done
# sysfs cannot store an empty string (a zero-length write never reaches the
# kernel), and the loader skips the custom path only when it is empty. When
# it was unset before, /lib/firmware is written instead: the loader's own last
# default directory, so lookups behave as unset. A reboot clears it.
before=""
[ -f "$K/.fw_path_before" ] && before="$(cat "$K/.fw_path_before")"
echo -n "${before:-/lib/firmware}" > /sys/module/firmware_class/parameters/path
rm -f "$K/.fw_path_before"
grep -q '^rtw88' /proc/modules && { echo "rtw88 still loaded" >&2; exit 1; }
echo "rtw88 unloaded; firmware path '$(cat /sys/module/firmware_class/parameters/path)'"
EOF
chmod +x "$OUT/INSTALL.sh" "$OUT/REMOVE.sh"

(cd "$OUT" && find . -type f ! -name SHA256SUMS ! -name '.*' | sed 's#^\./##' | sort | xargs sha256sum > SHA256SUMS)
echo "== kit"
cat "$OUT/SHA256SUMS"
