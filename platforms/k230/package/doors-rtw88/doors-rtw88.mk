################################################################################
#
# doors-rtw88: the kernel's own rtw88 USB driver for RTL8822BU adapters, built
# as external modules against the image's kernel (docs/hardware/
# USB_WIFI_MONITOR_GATE.md §7; PacketShark AIR, docs/apps/packetshark/
# WIFI_MONITOR.md).
#
# The image's kernel (6.6.36, k230_pocketos_defconfig) has mac80211 and
# cfg80211 built in, CONFIG_RTW88 unset and no CONFIG_MODVERSIONS. The rtw88
# sources are already in its tree, with this adapter's USB id; building them
# as modules of that tree adds a driver without a new kernel image. The
# build copies them from $(LINUX_DIR), so the modules are always the code of
# the kernel they load into. A kernel configured otherwise stops the build
# (below) instead of producing modules that would not load.
#
# What it installs:
#   /lib/modules/<release>/updates/rtw88/rtw88_{core,usb,8822b,8822bu}.ko
#   /etc/init.d/S42doors-usbwifi    loads them after the onboard Wi-Fi
#   /etc/default/doors-usbwifi      DOORS_USBWIFI_ENABLE=1
#   /usr/share/licenses/doors-rtw88/LICENCE.rtlwifi_firmware.txt
# The firmware comes from linux-firmware (Config.in selects it). Buildroot's
# linux-firmware hands its licence to legal-info only, not to the image, and
# Realtek's terms ask for the notice to go with the binary: so this package
# installs it, from a copy checked against linux-firmware's own hash
# (doors-rtw88.hash). The modules are the kernel's rtw88, GPL-2.0 OR
# BSD-3-Clause by their SPDX lines, distributed with the kernel under
# GPL-2.0 and its source offer.
#
# Nothing loads them by modalias: the image's mdev has no such rule.
#
################################################################################

# The source is the kernel tree's (copied at build time), so the version
# names that, not a release of its own.
DOORS_RTW88_VERSION = kernel-tree
DOORS_RTW88_SITE = $(realpath $(TOPDIR))/package/doors-rtw88/src
DOORS_RTW88_SITE_METHOD = local
# (No apostrophe in it: legal-info writes the manifest line in single quotes.)
DOORS_RTW88_LICENSE = GPL-2.0 or BSD-3-Clause (rtw88 of the kernel tree, see the linux package), \
	Realtek firmware licence (LICENCE.rtlwifi_firmware.txt)
DOORS_RTW88_LICENSE_FILES = LICENCE.rtlwifi_firmware.txt
DOORS_RTW88_DEPENDENCIES = linux
DOORS_RTW88_MODULE_SUBDIRS = rtw88
DOORS_RTW88_MODULE_MAKE_OPTS = \
	CONFIG_RTW88=m CONFIG_RTW88_CORE=m CONFIG_RTW88_USB=m \
	CONFIG_RTW88_8822B=m CONFIG_RTW88_8822BU=m \
	INSTALL_MOD_DIR=updates/rtw88

define DOORS_RTW88_CHECK_KERNEL
	grep -q '^CONFIG_MAC80211=y' $(LINUX_DIR)/.config || \
		{ echo "doors-rtw88: the kernel has no built-in mac80211" >&2; exit 1; }
	grep -q '^CONFIG_CFG80211=y' $(LINUX_DIR)/.config || \
		{ echo "doors-rtw88: the kernel has no built-in cfg80211" >&2; exit 1; }
	! grep -q '^CONFIG_MODVERSIONS=y' $(LINUX_DIR)/.config || \
		{ echo "doors-rtw88: CONFIG_MODVERSIONS is set; build rtw88 in the kernel instead" >&2; exit 1; }
	! grep -q '^CONFIG_RTW88=[ym]' $(LINUX_DIR)/.config || \
		{ echo "doors-rtw88: the kernel already builds rtw88; this package is not needed" >&2; exit 1; }
	test -f $(LINUX_DIR)/drivers/net/wireless/realtek/rtw88/rtw8822bu.c || \
		{ echo "doors-rtw88: the kernel tree has no rtw8822bu.c" >&2; exit 1; }
	grep -q '0x2357, 0x0138' $(LINUX_DIR)/drivers/net/wireless/realtek/rtw88/rtw8822bu.c || \
		{ echo "doors-rtw88: this kernel's rtw8822bu does not list 2357:0138" >&2; exit 1; }
endef

define DOORS_RTW88_COPY_KERNEL_SOURCE
	rm -rf $(@D)/rtw88
	mkdir -p $(@D)/rtw88
	cp -a $(LINUX_DIR)/drivers/net/wireless/realtek/rtw88/. $(@D)/rtw88/
endef
DOORS_RTW88_PRE_BUILD_HOOKS += DOORS_RTW88_CHECK_KERNEL DOORS_RTW88_COPY_KERNEL_SOURCE

define DOORS_RTW88_INSTALL_LICENCE
	$(INSTALL) -D -m 0644 $(@D)/LICENCE.rtlwifi_firmware.txt \
		$(TARGET_DIR)/usr/share/licenses/doors-rtw88/LICENCE.rtlwifi_firmware.txt
endef
DOORS_RTW88_POST_INSTALL_TARGET_HOOKS += DOORS_RTW88_INSTALL_LICENCE

define DOORS_RTW88_INSTALL_INIT_SYSV
	$(INSTALL) -D -m 0755 $(@D)/S42doors-usbwifi $(TARGET_DIR)/etc/init.d/S42doors-usbwifi
	$(INSTALL) -D -m 0644 $(@D)/doors-usbwifi.default $(TARGET_DIR)/etc/default/doors-usbwifi
endef

$(eval $(kernel-module))
$(eval $(generic-package))
