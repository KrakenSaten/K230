#!/bin/bash
# verify_image.sh has to look inside an SD-card image and refuse one that
# cannot boot.
#
# This is the gate that was missing for v0.0.9: the image was built, exported,
# checksummed, flashed and read back byte-for-byte, and every one of those
# steps passed on an image whose boot partition had no kernel in it. U-Boot
# found out first, on the bench: `Failed to load '/Image'`.
#
# The cases below build small SD-card images - a real MBR, a real ext4 boot
# partition - and check that a complete one passes and that each way of being
# incomplete fails. The negative controls matter more than the positive one:
# a gate that cannot fail is what we had before.
set -u
cd "$(dirname "$0")/.." || exit 1
VERIFY=platforms/k230/scripts/verify_image.sh
failed=0
check() { if [ "$2" -eq 1 ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }

# This suite needs to build ext4 filesystems. Without those tools it cannot
# say anything about the gate, and saying "0 failure(s)" would be the exact
# failure mode it exists to prevent - so it reports NOT RUN and exits non-zero
# (77, the automake convention), the same shape the other release gates use.
. tests/mkbootimg.sh

missing="$(mkbootimg_missing_tools)"
command -v debugfs >/dev/null 2>&1 || missing="${missing} debugfs"
command -v readelf >/dev/null 2>&1 || missing="${missing} readelf"
if [ -n "${missing}" ]; then
    echo "NOT RUN image_contents_test: missing${missing}, so whether the image gate works cannot be checked."
    echo "        This is a release gate; not running it is not a pass."
    if [ "${POCKETOS_ALLOW_SKIPPED_GATES:-0}" = "1" ]; then
        echo "        POCKETOS_ALLOW_SKIPPED_GATES=1 - continuing, but this gate did NOT pass."
        exit 0
    fi
    exit 77
fi

TMP="$(mktemp -d)"
trap 'rm -rf "${TMP}"' EXIT

LBA="${MKBOOTIMG_LBA}"
make_img() { mkbootimg_make "$1" "$2"; }
populate_complete() { mkbootimg_populate "$1"; }

# The fake rootfs carries a stand-in R0, which no real pin matches; the gate
# is pointed at the stand-in's pin (the real one is checked below too).
mkbootimg_r0_pin "${TMP}/r0.sha256"
run_gate() {  # prints the exit code of the gate over image $1
    POCKETOS_R0_PIN="${R0_PIN_FOR_GATE:-${TMP}/r0.sha256}" bash "${VERIFY}" "$1" >"${TMP}/out.txt" 2>&1
    echo "$?"
}

# ---- positive control --------------------------------------------------------
D="${TMP}/complete"; populate_complete "${D}"
if make_img "${D}" "${TMP}/complete.img"; then
    rc="$(run_gate "${TMP}/complete.img")"
    check "a complete boot partition passes the gate" "$([ "${rc}" = "0" ] && echo 1 || echo 0)"
    check "a passing gate says so" \
        "$(grep -q 'IMAGE GATE: PASS' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "the kernel is reported by name and size" \
        "$(grep -q '/Image (kernel)' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "an image with no root partition says its pass covers the boot partition only" \
        "$(grep -q 'PASS (boot partition only)' "${TMP}/out.txt" && grep -q 'root partition was NOT checked' "${TMP}/out.txt" && echo 1 || echo 0)"
else
    check "could not build a test filesystem (mkfs.ext4 -d unsupported?)" 0
fi

# ---- negative control: exactly the v0.0.9 regression -------------------------
# This is the case that shipped. If it ever passes again, the gate is broken.
D="${TMP}/nokernel"; populate_complete "${D}"; rm -f "${D}/Image"
if make_img "${D}" "${TMP}/nokernel.img"; then
    rc="$(run_gate "${TMP}/nokernel.img")"
    check "NEGATIVE CONTROL: an image with no /Image is refused" \
        "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
    check "NEGATIVE CONTROL: the refusal names the missing kernel" \
        "$(grep -q 'MISSING: /Image' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "NEGATIVE CONTROL: the refusal does not claim the gate passed" \
        "$(grep -q 'IMAGE GATE: PASS' "${TMP}/out.txt" && echo 0 || echo 1)"
    check "NEGATIVE CONTROL: the refusal says the image must not be flashed" \
        "$(grep -q 'must not be released or flashed' "${TMP}/out.txt" && echo 1 || echo 0)"
fi

# ---- a kernel that is present but empty --------------------------------------
# A truncated or zero-length copy is not a bootable kernel either, and "the
# file exists" is the check that would have missed it.
D="${TMP}/emptykernel"; populate_complete "${D}"; : > "${D}/Image"
if make_img "${D}" "${TMP}/emptykernel.img"; then
    rc="$(run_gate "${TMP}/emptykernel.img")"
    check "a zero-length /Image is refused" \
        "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
    check "the refusal says it is present but empty" \
        "$(grep -q 'present but empty' "${TMP}/out.txt" && echo 1 || echo 0)"
fi

# ---- the device tree the selector names is not there -------------------------
# v0.0.9 had this too: lcd_dtb named k230-canmv-rm69a10.dtb and no such file
# was in the partition. U-Boot would have failed on the dtb had it got past
# the kernel, so a gate that only checked the selector would still pass a
# broken image.
D="${TMP}/nodtb"; populate_complete "${D}"; rm -f "${D}/k230-canmv-rm69a10.dtb"
if make_img "${D}" "${TMP}/nodtb.img"; then
    rc="$(run_gate "${TMP}/nodtb.img")"
    check "a selector naming an absent device tree is refused" \
        "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
    check "the refusal names the device tree and its selector" \
        "$(grep -q 'named by lcd_dtb' "${TMP}/out.txt" && echo 1 || echo 0)"
fi

# ---- the selector itself missing ---------------------------------------------
D="${TMP}/nosel"; populate_complete "${D}"; rm -f "${D}/lcd_dtb"
if make_img "${D}" "${TMP}/nosel.img"; then
    rc="$(run_gate "${TMP}/nosel.img")"
    check "a missing lcd_dtb selector is refused" \
        "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
fi

# ---- the firmware payload missing --------------------------------------------
D="${TMP}/nofw"; populate_complete "${D}"; rm -f "${D}/fw_jump_add_uboot_head.bin"
if make_img "${D}" "${TMP}/nofw.img"; then
    rc="$(run_gate "${TMP}/nofw.img")"
    check "a missing firmware payload is refused" \
        "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
fi

# ---- inputs that are not images ----------------------------------------------
head -c 1048576 /dev/urandom > "${TMP}/garbage.img"
rc="$(run_gate "${TMP}/garbage.img")"
check "a file with no MBR is refused" "$([ "${rc}" != "0" ] && echo 1 || echo 0)"

rc="$(run_gate "${TMP}/does-not-exist.img")"
check "a missing image file is refused" "$([ "${rc}" != "0" ] && echo 1 || echo 0)"

bash "${VERIFY}" >/dev/null 2>&1
check "no argument is refused" "$([ "$?" != "0" ] && echo 1 || echo 0)"

# ---- an ext4 partition 1 that is not a filesystem at all ---------------------
D="${TMP}/complete"
if make_img "${D}" "${TMP}/scrambled.img"; then
    dd if=/dev/urandom of="${TMP}/scrambled.img" bs=512 seek="${LBA}" count=64 conv=notrunc status=none
    rc="$(run_gate "${TMP}/scrambled.img")"
    check "an unreadable boot filesystem is refused" \
        "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
fi

# ---- the rootfs identity (ADR-005 Phase 3) -----------------------------------
# An image that boots into two shell services is the same class of fault as one
# with no kernel: it looks complete and it does not work. The gate reads
# partition 2 and says which identity is in it.
rootfs_img() { # <out.img> <populate-fn>
    local out="$1" fn="$2" b r
    b="${TMP}/boot.$$"; r="${TMP}/root.$$"
    rm -rf "${b}" "${r}"; mkdir -p "${b}" "${r}"
    populate_complete "${b}"
    "${fn}" "${r}"
    make_img "${b}" "${out}" || return 1
    mkbootimg_rootfs "${r}" "${out}" || return 1
    rm -rf "${b}" "${r}"
}

if rootfs_img "${TMP}/doors.img" mkbootimg_rootfs_doors; then
    rc="$(run_gate "${TMP}/doors.img")"
    check "a rootfs with the Doors shell service passes" "$([ "${rc}" = "0" ] && echo 1 || echo 0)"
    check "the gate names the service it found" \
        "$(grep -q '/usr/bin/doors-shell (the Doors shell service)' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "and says the PocketOS-era paths are absent" \
        "$(grep -q '/usr/bin/pocketos-shell absent' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "a complete installation names meshcored with its init script" \
        "$(grep -q 'meshcored: /usr/sbin/meshcored and /etc/init.d/S65meshcored, both executable' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "and every binary is the build the release file names" \
        "$(grep -q '/usr/sbin/meshcored is build abc1234' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "and the pass says the services were checked" \
        "$(grep -q 'every service is whole and from one build' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "the pass says the first boot is Doors' (no vendor launcher)" \
        "$(grep -q 'S99zz_k230_phone_ui absent (no vendor launcher' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "and the shell on by default" \
        "$(grep -q 'S90doors-shell on by default' "${TMP}/out.txt" && echo 1 || echo 0)"
    check "the pass names the R0 detector, with the pinned hash" \
        "$(grep -q "det-r0-traffic6-yolox-tiny-416.kmodel (Vision's R0 detector), sha256 $(cut -c1-64 "${TMP}/r0.sha256"), as pinned" "${TMP}/out.txt" && echo 1 || echo 0)"
    check "and the detectors it must not carry absent" \
        "$(grep -q 'yolov8n.kmodel absent (not shipped)' "${TMP}/out.txt" && grep -q 'det-upstream-yolox-tiny-416.kmodel absent (not shipped)' "${TMP}/out.txt" && grep -q 'det-general365-ppyoloe-s-320.kmodel absent (not shipped)' "${TMP}/out.txt" && grep -q 'det-animals7-yolox-tiny-416.kmodel absent (not shipped)' "${TMP}/out.txt" && grep -q 'seg_pp_liteseg_t.kmodel absent (not shipped)' "${TMP}/out.txt" && grep -q 'inst_yolov8n_seg.kmodel absent (not shipped)' "${TMP}/out.txt" && echo 1 || echo 0)"
    # Exactly those six paths, each a full path: a stray word in the list
    # (a literal \n once made the loop visit "n") would show up here.
    check "and no other word is checked as a detector path" \
        "$([ "$(grep -c 'absent (not shipped)' "${TMP}/out.txt")" = "6" ] && ! grep -Eq 'ok  [^/][^ ]* absent \(not shipped\)' "${TMP}/out.txt" && echo 1 || echo 0)"
    R0_PIN_FOR_GATE=tools/vision/r0-model.sha256
    rc="$(run_gate "${TMP}/doors.img")"
    unset R0_PIN_FOR_GATE
    check "NEGATIVE CONTROL: against the real pin the stand-in is not R0, and is refused" \
        "$([ "${rc}" != "0" ] && grep -q 'is not the pinned R0 detector' "${TMP}/out.txt" && echo 1 || echo 0)"
    no_r0() { mkbootimg_rootfs_doors "$1"; rm -f "$1/usr/share/doors/vision/det-r0-traffic6-yolox-tiny-416.kmodel"; }
    if rootfs_img "${TMP}/no-r0.img" no_r0; then
        rc="$(run_gate "${TMP}/no-r0.img")"
        check "NEGATIVE CONTROL: an image without R0 is refused" \
            "$([ "${rc}" != "0" ] && grep -q "(Vision's R0 detector) is not in the root partition" "${TMP}/out.txt" && echo 1 || echo 0)"
    fi
    for refused in yolov8n.kmodel det-upstream-yolox-tiny-416.kmodel det-general365-ppyoloe-s-320.kmodel \
                   det-animals7-yolox-tiny-416.kmodel seg_pp_liteseg_t.kmodel inst_yolov8n_seg.kmodel; do
        with_refused() { mkbootimg_rootfs_doors "$1"; printf 'x' > "$1/usr/share/doors/vision/${refused}"; }
        if rootfs_img "${TMP}/refused.img" with_refused; then
            rc="$(run_gate "${TMP}/refused.img")"
            check "NEGATIVE CONTROL: an image with ${refused} is refused" \
                "$([ "${rc}" != "0" ] && grep -q "${refused}: a model the image must not carry" "${TMP}/out.txt" && echo 1 || echo 0)"
        fi
    done

    # Even switched off, as it shipped up to v0.3.x, the launcher is refused.
    launcher_off() {
        mkbootimg_rootfs_doors "$1"
        printf '#!/bin/sh\nDAEMON=/root/app/k230_phone_ui/k230_phone_ui\nENABLE=0\n' \
            > "$1/etc/init.d/S99zz_k230_phone_ui"
        chmod 0755 "$1/etc/init.d/S99zz_k230_phone_ui"
    }
    if rootfs_img "${TMP}/launcher-off.img" launcher_off; then
        rc="$(run_gate "${TMP}/launcher-off.img")"
        check "NEGATIVE CONTROL: a vendor launcher init script, even off, is refused" \
            "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
        check "NEGATIVE CONTROL: it says the vendor launcher is still in the image" \
            "$(grep -q 'S99zz_k230_phone_ui: the vendor launcher is still in the image' "${TMP}/out.txt" && echo 1 || echo 0)"
    fi
    launcher_media() { mkbootimg_rootfs_doors "$1"; mkdir -p "$1/root/music"; printf 'x' > "$1/root/music/music01.mp3"; }
    if rootfs_img "${TMP}/launcher-media.img" launcher_media; then
        rc="$(run_gate "${TMP}/launcher-media.img")"
        check "NEGATIVE CONTROL: the launcher's sample media is refused" \
            "$([ "${rc}" != "0" ] && grep -q '/root/music: the vendor launcher is still in the image' "${TMP}/out.txt" && echo 1 || echo 0)"
    fi
    shell_off() { mkbootimg_rootfs_doors "$1"; sed -i '/^ENABLE=1$/d' "$1/etc/init.d/S90doors-shell"; }
    if rootfs_img "${TMP}/shell-off.img" shell_off; then
        rc="$(run_gate "${TMP}/shell-off.img")"
        check "NEGATIVE CONTROL: a shell off by default is refused" \
            "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
    fi
    launcher_conf() { mkbootimg_rootfs_doors "$1"; printf 'ENABLE=0\n' > "$1/etc/default/k230_phone_ui"; }
    if rootfs_img "${TMP}/launcher-conf.img" launcher_conf; then
        rc="$(run_gate "${TMP}/launcher-conf.img")"
        check "NEGATIVE CONTROL: a launcher settings file shipped in the image is refused" \
            "$([ "${rc}" != "0" ] && grep -q 'etc/default/k230_phone_ui must not be in the image' "${TMP}/out.txt" && echo 1 || echo 0)"
    fi

    both() { mkbootimg_rootfs_doors "$1"; printf '#!/bin/sh\n' > "$1/etc/init.d/S90pocketos-shell"; }
    if rootfs_img "${TMP}/two-services.img" both; then
        rc="$(run_gate "${TMP}/two-services.img")"
        check "NEGATIVE CONTROL: two shell init scripts are refused" \
            "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
        check "NEGATIVE CONTROL: the refusal names the one that must go" \
            "$(grep -q 'PRESENT: /etc/init.d/S90pocketos-shell' "${TMP}/out.txt" && echo 1 || echo 0)"
    fi

    oldbin() { mkbootimg_rootfs_doors "$1"; printf '#!/bin/sh\n' > "$1/usr/bin/pocketos-shell"; }
    if rootfs_img "${TMP}/old-binary.img" oldbin; then
        rc="$(run_gate "${TMP}/old-binary.img")"
        check "NEGATIVE CONTROL: the PocketOS-era shell binary is refused" \
            "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
    fi

    noshell() { mkdir -p "$1/usr/bin" "$1/etc/init.d"; }
    if rootfs_img "${TMP}/no-shell.img" noshell; then
        rc="$(run_gate "${TMP}/no-shell.img")"
        check "NEGATIVE CONTROL: an image with no shell service at all is refused" \
            "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
        check "NEGATIVE CONTROL: it says which service is missing" \
            "$(grep -q 'MISSING: /usr/bin/doors-shell' "${TMP}/out.txt" && echo 1 || echo 0)"
    fi

    # ---- every service whole, and one build (tools/release/check_rootfs.sh) --
    # Unit A, 2026-09-22: /usr/sbin/meshcored installed, /etc/init.d/S65meshcored
    # not, and a release file naming a build none of the new binaries were. Each
    # half of that, and its mirror image, must stop an image here.

    gate_refuses() { # <label> <image name> <populate-fn> <message the refusal must carry>
        if rootfs_img "${TMP}/$2.img" "$3"; then
            rc="$(run_gate "${TMP}/$2.img")"
            check "NEGATIVE CONTROL: $1 is refused" "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
            check "NEGATIVE CONTROL: $1 - the refusal says why" \
                "$(grep -qF -- "$4" "${TMP}/out.txt" && echo 1 || echo 0)"
            check "NEGATIVE CONTROL: $1 - the gate does not claim a pass" \
                "$(grep -q 'IMAGE GATE: PASS' "${TMP}/out.txt" && echo 0 || echo 1)"
        else
            check "could not build the image for: $1" 0
        fi
    }
    mcd_noinit() { mkbootimg_rootfs_doors "$1"; rm -f "$1/etc/init.d/S65meshcored"; }
    gate_refuses "meshcored installed with no init script (unit A's state)" mcd-noinit mcd_noinit \
        "/usr/sbin/meshcored is installed and /etc/init.d/S65meshcored is not"
    mcd_nobin() { mkbootimg_rootfs_doors "$1"; rm -f "$1/usr/sbin/meshcored"; }
    gate_refuses "an init script for a meshcored that is not installed" mcd-nobin mcd_nobin \
        "/etc/init.d/S65meshcored is installed and /usr/sbin/meshcored is not"
    mcd_mode() { mkbootimg_rootfs_doors "$1"; chmod 0644 "$1/etc/init.d/S65meshcored"; }
    gate_refuses "a meshcored init script that is not executable" mcd-mode mcd_mode \
        "/etc/init.d/S65meshcored is not executable"
    mcd_binmode() { mkbootimg_rootfs_doors "$1"; chmod 0644 "$1/usr/sbin/meshcored"; }
    gate_refuses "a meshcored binary that is not executable" mcd-binmode mcd_binmode \
        "/usr/sbin/meshcored is not executable"
    mcd_mixed() { mkbootimg_rootfs_doors "$1"; mkbootimg_stamped "$1/usr/sbin/meshcored" 3e89c9c; }
    gate_refuses "a meshcored from another build than the release file" mcd-mixed mcd_mixed \
        "/usr/sbin/meshcored is build 3e89c9c, and /etc/doors-release says abc1234"
    mcd_unstamped() { mkbootimg_rootfs_doors "$1"; printf '\177ELF old\000' > "$1/usr/sbin/meshcored"; }
    gate_refuses "a binary with no build stamp" mcd-unstamped mcd_unstamped \
        "/usr/sbin/meshcored carries no build stamp"
    nosup() { mkbootimg_rootfs_doors "$1"; rm -f "$1/usr/bin/pos-supervise"; }
    gate_refuses "an image with no pos-supervise" no-supervise nosup \
        "/usr/bin/pos-supervise is missing or not executable"
    mcd_daemon() { mkbootimg_rootfs_doors "$1"; sed -i 's#^DAEMON=.*#DAEMON=/usr/sbin/radiod#' "$1/etc/init.d/S65meshcored"; }
    gate_refuses "a meshcored init script that starts another binary" mcd-daemon mcd_daemon \
        "/etc/init.d/S65meshcored starts '/usr/sbin/radiod', not /usr/sbin/meshcored"
    mcd_default() { mkbootimg_rootfs_doors "$1"; printf 'MESHCORED_ENABLE=1\n' > "$1/etc/default/meshcored"; }
    gate_refuses "a per-unit meshcored switch shipped in the image" mcd-default mcd_default \
        "/etc/default/meshcored is in the tree; it is per-unit"
    # Companion (ADR-019 amendment 2): gatewayd is a service like the others,
    # its switch is per unit, and the image's SSH lets root in by key only.
    gw_noinit() { mkbootimg_rootfs_doors "$1"; rm -f "$1/etc/init.d/S70gatewayd"; }
    gate_refuses "gatewayd installed with no init script" gw-noinit gw_noinit \
        "/usr/sbin/gatewayd is installed and /etc/init.d/S70gatewayd is not"
    gw_mixed() { mkbootimg_rootfs_doors "$1"; mkbootimg_stamped "$1/usr/sbin/gatewayd" 3e89c9c; }
    gate_refuses "a gatewayd from another build than the release file" gw-mixed gw_mixed \
        "/usr/sbin/gatewayd is build 3e89c9c, and /etc/doors-release says abc1234"
    gw_default() { mkbootimg_rootfs_doors "$1"; printf 'GATEWAYD_ENABLE=1\n' > "$1/etc/default/gatewayd"; }
    gate_refuses "a per-unit gateway switch shipped in the image" gw-default gw_default \
        "/etc/default/gatewayd is in the tree; it is per-unit"
    # Tailscale (ADR-021) is a separate package: not its switch, its program or
    # one unit's node key.
    ts_default() { mkbootimg_rootfs_doors "$1"; printf 'TAILSCALED_ENABLE=1\n' > "$1/etc/default/tailscaled"; }
    gate_refuses "a per-unit Tailscale switch shipped in the image" ts-default ts_default \
        "/etc/default/tailscaled is in the tree; it is per-unit"
    ts_state() { mkbootimg_rootfs_doors "$1"; mkdir -p "$1/var/lib/pocketos/tailscale"; printf '{}\n' > "$1/var/lib/pocketos/tailscale/tailscaled.state"; }
    gate_refuses "an image that ships a unit's Tailscale state" ts-state ts_state \
        "/var/lib/pocketos/tailscale: Tailscale is a separate package and must not be in the image"
    sshd_vendor() {
        mkbootimg_rootfs_doors "$1"; mkdir -p "$1/etc/ssh"; printf '#!/bin/sh\n' > "$1/usr/sbin/sshd"; chmod 0755 "$1/usr/sbin/sshd"
        printf '#PermitRootLogin prohibit-password\nPermitRootLogin yes\nPasswordAuthentication yes\nPermitEmptyPasswords no\n' > "$1/etc/ssh/sshd_config"
    }
    gate_refuses "an sshd that lets root in by password (the vendor file)" sshd-vendor sshd_vendor \
        "/etc/ssh/sshd_config lets root sign in with a password (PermitRootLogin)"
    sshd_include() { sshd_vendor "$1"; printf 'Include /etc/ssh/sshd_config.d/*.conf\nPermitRootLogin no\n' > "$1/etc/ssh/sshd_config"; }
    gate_refuses "an sshd_config that includes files the gate cannot read" sshd-include sshd_include \
        "/etc/ssh/sshd_config cannot be judged"
    sshd_quoted() { sshd_vendor "$1"; printf '"PermitRootLogin" yes\nPermitRootLogin no\n' > "$1/etc/ssh/sshd_config"; }
    gate_refuses "an sshd_config with a quoted keyword (sshd reads it; a simple reader would not)" sshd-quoted sshd_quoted \
        "/etc/ssh/sshd_config cannot be judged"
    sshd_hard() { sshd_vendor "$1"; sed -i 's/^PermitRootLogin yes$/PermitRootLogin prohibit-password/' "$1/etc/ssh/sshd_config"; }
    if rootfs_img "${TMP}/sshd-hard.img" sshd_hard; then
        rc="$(run_gate "${TMP}/sshd-hard.img")"
        check "an image whose sshd lets root in by key only passes" "$([ "${rc}" = "0" ] && echo 1 || echo 0)"
        check "and the gate says so" \
            "$(grep -q 'ok  /etc/ssh/sshd_config: root signs in with a key only' "${TMP}/out.txt" && echo 1 || echo 0)"
        check "a complete installation names gatewayd with its init script" \
            "$(grep -q 'gatewayd: /usr/sbin/gatewayd and /etc/init.d/S70gatewayd, both executable' "${TMP}/out.txt" && echo 1 || echo 0)"
        check "and no per-unit gateway switch" \
            "$(grep -q '/etc/default/gatewayd absent (per-unit)' "${TMP}/out.txt" && echo 1 || echo 0)"
    fi
    # ---- nothing of one unit's Companion, no root password (ADR-019 am. 2) --
    gw_state() { mkbootimg_rootfs_doors "$1"; mkdir -p "$1/var/lib/pocketos/gatewayd"; printf 'key\n' > "$1/var/lib/pocketos/gatewayd/identity.pem"; }
    gate_refuses "an image that ships a unit's gateway key and phones" gw-state gw_state \
        "/var/lib/pocketos/gatewayd: one unit's Companion state must not be in the image"
    gw_marker() { mkbootimg_rootfs_doors "$1"; mkdir -p "$1/var/lib/pocketos/companion"; printf 'b007 42\n' > "$1/var/lib/pocketos/companion/activating"; }
    gate_refuses "an image that ships an activation record" gw-marker gw_marker \
        "/var/lib/pocketos/companion: one unit's Companion state must not be in the image"
    shadow_of() { mkbootimg_rootfs_doors "$1"; printf 'root:%s:19000:0:99999:7:::\ndaemon:*:19000:0:99999:7:::\n' "$2" > "$1/etc/shadow"; }
    root_hash() { shadow_of "$1" '$6$saltsaltsaltsalt$hashhashhash'; }
    gate_refuses "an image that gives root a password" root-hash root_hash \
        "/etc/shadow gives root a password in the image: every unit made from it would share it"
    no_root() { mkbootimg_rootfs_doors "$1"; printf 'daemon:*:19000:0:99999:7:::\n' > "$1/etc/shadow"; }
    gate_refuses "an image whose shadow has no root" no-root no_root "/etc/shadow has no line for root"
    root_empty() { shadow_of "$1" ''; }
    if rootfs_img "${TMP}/root-empty.img" root_empty; then
        rc="$(run_gate "${TMP}/root-empty.img")"
        check "an image whose root has no password passes" "$([ "${rc}" = "0" ] && echo 1 || echo 0)"
        check "and the gate says so, and that no Companion state is in it" \
            "$(grep -q 'ok  /etc/shadow: root has no password in the image' "${TMP}/out.txt" &&
               grep -q 'ok  /var/lib/pocketos/gatewayd absent (made on the unit)' "${TMP}/out.txt" && echo 1 || echo 0)"
    else
        check "could not build the image for: root without a password" 0
    fi

    # ---- the libraries the binaries ask for (ADR-019 amendment 2) ------------
    # sysd now needs libcrypt.so.2, gatewayd libssl, libcrypto and libcjson: a
    # binary whose library is not in the image does not start.
    long_cjson="libcjson.so.1.7.18.a-name-long-enough-that-the-link-needs-a-block-of-its-own"
    with_libs() {
        mkbootimg_rootfs_doors "$1"
        mkbootimg_dynamic "$1/usr/sbin/gatewayd" abc1234 libssl.so.3 libcrypto.so.3 libcjson.so.1 libc.so.6
        mkbootimg_dynamic "$1/usr/sbin/sysd" abc1234 libcrypt.so.2 libc.so.6
        mkdir -p "$1/lib" "$1/usr/lib"
        printf 'libc\n' > "$1/lib/libc.so.6"
        printf 'ssl\n' > "$1/usr/lib/libssl.so.3"
        printf 'crypto\n' > "$1/usr/lib/libcrypto.so.3"
        printf 'crypt\n' > "$1/usr/lib/libcrypt.so.2.0.0"
        ln -s libcrypt.so.2.0.0 "$1/usr/lib/libcrypt.so.2"
        printf 'cjson\n' > "$1/usr/lib/${long_cjson}"
        ln -s "${long_cjson}" "$1/usr/lib/libcjson.so.1"
    }
    if rootfs_img "${TMP}/libs.img" with_libs; then
        rc="$(run_gate "${TMP}/libs.img")"
        check "binaries whose libraries are all in the image pass (through a short and a long link)" \
            "$([ "${rc}" = "0" ] && echo 1 || echo 0)"
        check "the gate says what it read of sysd and gatewayd" \
            "$(grep -q 'ok  /usr/sbin/sysd: its 2 libraries are in the image' "${TMP}/out.txt" &&
               grep -q 'ok  /usr/sbin/gatewayd: its 4 libraries are in the image' "${TMP}/out.txt" && echo 1 || echo 0)"
        check "and of a binary that asks for none" \
            "$(grep -q 'ok  /usr/sbin/netd: asks for no shared library' "${TMP}/out.txt" && echo 1 || echo 0)"
    else
        check "could not build the image for: libraries in the image" 0
    fi
    no_crypt() { with_libs "$1"; rm -f "$1/usr/lib/libcrypt.so.2" "$1/usr/lib/libcrypt.so.2.0.0"; }
    gate_refuses "a sysd that asks for libcrypt.so.2, which the image lacks" no-crypt no_crypt \
        "/usr/sbin/sysd needs libcrypt.so.2, not in the image's /lib or /usr/lib: it would not start"
    dangling() { with_libs "$1"; rm -f "$1/usr/lib/libcrypt.so.2.0.0"; }
    gate_refuses "a library link that leads nowhere" dangling dangling \
        "/usr/sbin/sysd needs libcrypt.so.2, not in the image"
    long_dangling() { with_libs "$1"; rm -f "$1/usr/lib/${long_cjson}"; }
    gate_refuses "a long library link that leads nowhere" long-dangling long_dangling \
        "/usr/sbin/gatewayd needs libcjson.so.1, not in the image"
    two_missing() { with_libs "$1"; rm -f "$1/usr/lib/libssl.so.3"; : > "$1/usr/lib/libcrypto.so.3"; }
    gate_refuses "a missing and an empty library" two-missing two_missing \
        "/usr/sbin/gatewayd needs libssl.so.3 libcrypto.so.3, not in the image"
    unreadable() {
        with_libs "$1"; printf '\177ELF broken\000DOORS_BUILD_ID=abc1234\000' > "$1/usr/sbin/netd"
        chmod 0755 "$1/usr/sbin/netd"
    }
    gate_refuses "a binary readelf cannot read" unreadable-elf unreadable \
        "/usr/sbin/netd: readelf cannot read it, so the libraries it needs are unknown"
    nodoors() { mkbootimg_rootfs_doors "$1"; rm -f "$1/usr/bin/doors"; }
    gate_refuses "an image with no /usr/bin/doors (a stamped binary that is no service)" no-doors nodoors \
        "/usr/bin/doors is missing"
    norel() { mkbootimg_rootfs_doors "$1"; rm -f "$1/etc/doors-release"; }
    gate_refuses "an image with no release file" no-release norel \
        "/etc/doors-release is missing or names no BUILD_ID"

    shipped() { mkbootimg_rootfs_doors "$1"; printf 'ENABLE=1\n' > "$1/etc/default/doors-shell"; }
    if rootfs_img "${TMP}/shipped-settings.img" shipped; then
        rc="$(run_gate "${TMP}/shipped-settings.img")"
        check "NEGATIVE CONTROL: a settings file shipped in the image is refused" \
            "$([ "${rc}" != "0" ] && echo 1 || echo 0)"
        check "NEGATIVE CONTROL: it names the file that must not be there" \
            "$(grep -q 'etc/default/doors-shell must not be in the image' "${TMP}/out.txt" && echo 1 || echo 0)"
    fi
else
    check "could not build a two-partition test image (mkfs.ext4 -d unsupported?)" 0
fi

echo "$failed failure(s)"
[ "$failed" -eq 0 ]
