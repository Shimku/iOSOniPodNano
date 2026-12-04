# Android test bundle: the same Linux 6.18 for the nano with Android's
# kernel parts (binder protocol 7, ashmem and logger shims, zram, squashfs,
# overlay) and a stage-1 init that starts Android from a read-only image
# file on the iPod (android/README.md).
#   make android               -> $(OUT)/android/linux-android.bin (62 MB, Bluetooth off level)
#                                 $(OUT)/android/linux-android-bt.bin (58 MB, Bluetooth on level)
#   make android-image REL=2.3 -> $(OUT)/android/android-2.3.sqfs (Google SDK image,
#                                 downloaded and checked at build time, never in git)
#   make android-test REL=2.3  -> boots it in NanoEmu (tests/android_emu.py)
AOUT    := $(OUT)/android
AKSRC   := $(AOUT)/linux-$(LINUX_VER)
AKOUT   := $(AOUT)/kernel
AKMAKE  := $(MAKE) -C $(AKSRC) O=$(AKOUT) ARCH=arm CROSS_COMPILE=$(CROSS) -j$(JOBS) \
           KBUILD_BUILD_USER=nano7 KBUILD_BUILD_HOST=linux-android \
           KBUILD_BUILD_VERSION=1 KBUILD_BUILD_TIMESTAMP=$(BUILD_TIME)
ANDROID_ARGS ?= logger_lite.min=4 user_debug=31 androidboot.selinux=permissive
TILE_ARGS ?= logger_lite.min=4
REL     ?= 2.3

$(AOUT)/.src: $(OUT)/.src-linux android/kernel/0004-android-binder32-shims.patch android/kernel/0005-binder-wait-for-context-manager.patch \
  android/kernel/0006-android-armv5-ldrd.patch android/kernel/0007-android-low-memory-killer.patch \
  android/kernel/ashmem_lite.c android/kernel/logger_lite.c android/kernel/alarm_lite.c android/kernel/tls_mirror.c android/kernel/fb565_lite.c android/kernel/armv5_ldrd.c android/kernel/lowmemorykiller.c
	mkdir -p $(AOUT)
	rm -rf $(AKSRC) && tar -C $(AOUT) -xf $(DL)/linux-$(LINUX_VER).tar.xz
	cp -r kernel/arch $(AKSRC)/
	cp $(TOUCH)/n31_touch_transport.c $(TOUCH)/IOS7LeoTouchTransport.h $(AKSRC)/arch/arm/mach-nano7/
	patch -s -d $(AKSRC) -p1 < kernel/0001-arm-add-mach-nano7.patch
	patch -s -d $(AKSRC) -p1 < kernel/0002-usb-dwc2-s5l8740-params.patch
	patch -s -d $(AKSRC) -p1 < kernel/0003-bluetooth-btbcm-features-optional.patch
	patch -s -d $(AKSRC) -p1 < android/kernel/0004-android-binder32-shims.patch
	patch -s -d $(AKSRC) -p1 < android/kernel/0005-binder-wait-for-context-manager.patch
	patch -s -d $(AKSRC) -p1 < android/kernel/0006-android-armv5-ldrd.patch
	patch -s -d $(AKSRC) -p1 < android/kernel/0007-android-low-memory-killer.patch
	cp android/kernel/ashmem_lite.c android/kernel/logger_lite.c android/kernel/alarm_lite.c android/kernel/tls_mirror.c android/kernel/fb565_lite.c android/kernel/armv5_ldrd.c android/kernel/lowmemorykiller.c $(AKSRC)/drivers/android/
	touch $@

$(AOUT)/initramfs.list: android/rootfs/files.list android/rootfs/init $(BBSRC)/busybox
	mkdir -p $(AOUT)
	sed "s#@BUSYBOX@#$(BBSRC)/busybox#; s#@INIT@#$(CURDIR)/android/rootfs/init#" android/rootfs/files.list > $@

$(AKOUT)/.config: $(AOUT)/.src kernel/nano7.config android/kernel/android.config android/kernel/android-selinux.config $(AOUT)/initramfs.list
	mkdir -p $(AKOUT)
	cat kernel/nano7.config android/kernel/android.config android/kernel/android-selinux.config > $(AKOUT)/android.fragment
	echo 'CONFIG_INITRAMFS_SOURCE="$(AOUT)/initramfs.list"' >> $(AKOUT)/android.fragment
	echo 'CONFIG_INITRAMFS_COMPRESSION_NONE=y' >> $(AKOUT)/android.fragment
	$(AKMAKE) KCONFIG_ALLCONFIG=$(AKOUT)/android.fragment allnoconfig >/dev/null
	python3 android/check_config.py $(AKOUT)/.config android/kernel/android.config

$(AKOUT)/arch/arm/boot/zImage: $(AKOUT)/.config $(wildcard kernel/arch/arm/mach-nano7/* android/kernel/*) $(AOUT)/initramfs.list
	python3 tools/check_nand_ro.py kernel/arch/arm/mach-nano7/nand.c
	cp -r kernel/arch $(AKSRC)/
	cp android/kernel/ashmem_lite.c android/kernel/logger_lite.c android/kernel/alarm_lite.c android/kernel/tls_mirror.c android/kernel/fb565_lite.c android/kernel/armv5_ldrd.c android/kernel/lowmemorykiller.c $(AKSRC)/drivers/android/
	$(AKMAKE) zImage

# 62 MB for Linux = the Bluetooth-off level; 58 MB = Bluetooth on (3.9 MB less, rounded to 4)
$(AOUT)/android-%.dtb: nano7.dts $(AKOUT)/arch/arm/boot/zImage
	sed -e 's#rdinit=/init panic=10 oops=panic#rdinit=/init panic=10 oops=panic $(ANDROID_ARGS)#' \
	    -e 's#reg = <0x08000000 0x03e00000>#reg = <0x08000000 $(if $(filter bt,$*),0x03a00000,0x03e00000)>#' nano7.dts > $(AOUT)/android-$*.dts
	$(AKOUT)/scripts/dtc/dtc -I dts -O dtb -o $@ $(AOUT)/android-$*.dts

$(AOUT)/linux-android.bin: $(OUT)/shim.bin $(AKOUT)/arch/arm/boot/zImage $(AOUT)/android-off.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(AKOUT)/arch/arm/boot/zImage $(AOUT)/android-off.dtb $@
$(AOUT)/linux-android-bt.bin: $(OUT)/shim.bin $(AKOUT)/arch/arm/boot/zImage $(AOUT)/android-bt.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(AKOUT)/arch/arm/boot/zImage $(AOUT)/android-bt.dtb $@

android: $(AOUT)/linux-android.bin $(AOUT)/linux-android-bt.bin

android-image:
	python3 android/mkandroid.py $(REL) $(AOUT) --dl $(DL)

android-test: android
	python3 tests/android_emu.py $(REL) $(AOUT) $(QEMU)

# ---- the Linux with the Android tile: android-extra's iOS/linux.bin ----
# Everything of the normal linux.bin ($(OUT)/initramfs.list: launcher,
# Doom, Chat, GBA, ...) plus the Android tile (launcher built with
# -DANDROID_TILE, android/tile/android.c), stage 1 as /bin/android-boot,
# the sound bridge (android/tile/eacpipe.c) and Android's kernel parts
# (android.config, no SELinux). PID 1 is android/tile/init, which runs the
# normal initramfs/init as /init.linux.
#   make android-tile        -> $(AOUT)/linux-tile.bin (= android-extra/iPod/iOS/linux.bin)
#                               $(AOUT)/linux-tile-bt.bin (58 MB, test only: Bluetooth-on level)
#   make android-tile-test REL=2.3 -> tests/android_tile_emu.py
TOUT    := $(AOUT)/tile
TKOUT   := $(TOUT)/kernel
TKMAKE  := $(MAKE) -C $(AKSRC) O=$(TKOUT) ARCH=arm CROSS_COMPILE=$(CROSS) -j$(JOBS) \
           KBUILD_BUILD_USER=nano7 KBUILD_BUILD_HOST=linux-android \
           KBUILD_BUILD_VERSION=1 KBUILD_BUILD_TIMESTAMP=$(BUILD_TIME)

# The Linux home has no Android or Sailfish row: the Android and Sailfish
# Home tiles (NanoApps apps/ios) start them directly through the boot slot
# (pack_linux.py, shim.c, android/tile/init). OS_ROWS=1 puts the rows back
# (tests/android_tile_emu.py --rows).
OS_ROWS ?= 0

$(TOUT)/launcher: initramfs/launcher.c initramfs/ui.h sound/nanosnd.h $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	mkdir -p $(TOUT)
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra $(if $(filter 1,$(OS_ROWS)),-DANDROID_TILE) -I$(OUT) -Isound -o $@ $<
	$(CROSS)strip $@
$(TOUT)/android: android/tile/android.c initramfs/ui.h $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	mkdir -p $(TOUT)
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra -I$(OUT) -Iinitramfs -o $@ $<
	$(CROSS)strip $@
$(TOUT)/eacpipe: android/tile/eacpipe.c sound/nanosnd.h $(SYSROOT)/lib/libc.a
	mkdir -p $(TOUT)
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra -Isound -o $@ $<
	$(CROSS)strip $@

$(TOUT)/initramfs.list: $(OUT)/initramfs.list $(TOUT)/launcher $(TOUT)/android $(TOUT)/eacpipe \
  android/tile/init android/rootfs/init android/files/iPod_nano_buttons.kl
	sed -e "s#^file /bin/launcher .*#file /bin/launcher $(TOUT)/launcher 755 0 0#" \
	    -e "s#^file /init .*#file /init $(CURDIR)/android/tile/init 755 0 0#" $(OUT)/initramfs.list > $@.tmp
	grep -q "^file /bin/launcher $(TOUT)/launcher " $@.tmp && grep -q "^file /init $(CURDIR)/android/tile/init " $@.tmp
	printf '%s\n' "file /init.linux $(CURDIR)/initramfs/init 755 0 0" \
	  "file /bin/android $(TOUT)/android 755 0 0" "file /bin/eacpipe $(TOUT)/eacpipe 755 0 0" \
	  "file /bin/android-boot $(CURDIR)/android/rootfs/init 755 0 0" "dir /usr/share/android 755 0 0" \
	  "file /usr/share/android/iPod_nano_buttons.kl $(CURDIR)/android/files/iPod_nano_buttons.kl 644 0 0" >> $@.tmp
	mv $@.tmp $@

$(TKOUT)/.config: $(AOUT)/.src kernel/nano7.config android/kernel/android.config $(TOUT)/initramfs.list
	mkdir -p $(TKOUT)
	cat kernel/nano7.config android/kernel/android.config > $(TKOUT)/tile.fragment
	echo 'CONFIG_INITRAMFS_SOURCE="$(TOUT)/initramfs.list"' >> $(TKOUT)/tile.fragment
	echo 'CONFIG_INITRAMFS_COMPRESSION_NONE=y' >> $(TKOUT)/tile.fragment
	$(TKMAKE) KCONFIG_ALLCONFIG=$(TKOUT)/tile.fragment allnoconfig >/dev/null
	python3 android/check_config.py $(TKOUT)/.config android/kernel/android.config

$(TKOUT)/arch/arm/boot/zImage: $(TKOUT)/.config $(wildcard kernel/arch/arm/mach-nano7/* android/kernel/*) $(TOUT)/initramfs.list
	python3 tools/check_nand_ro.py kernel/arch/arm/mach-nano7/nand.c
	cp -r kernel/arch $(AKSRC)/
	cp $(TOUCH)/n31_touch_transport.c $(TOUCH)/IOS7LeoTouchTransport.h $(AKSRC)/arch/arm/mach-nano7/
	cp android/kernel/ashmem_lite.c android/kernel/logger_lite.c android/kernel/alarm_lite.c android/kernel/tls_mirror.c android/kernel/fb565_lite.c android/kernel/armv5_ldrd.c android/kernel/lowmemorykiller.c $(AKSRC)/drivers/android/
	$(TKMAKE) zImage
	python3 tools/check_usb_gadget.py $(TKOUT)/.config

$(AOUT)/tile-%.dtb: nano7.dts $(TKOUT)/arch/arm/boot/zImage
	sed -e 's#rdinit=/init panic=10 oops=panic#rdinit=/init panic=10 oops=panic $(TILE_ARGS)#' \
	    -e 's#reg = <0x08000000 0x03e00000>#reg = <0x08000000 $(if $(filter bt,$*),0x03a00000,0x03e00000)>#' nano7.dts > $(AOUT)/tile-$*.dts
	grep -q "$(TILE_ARGS)" $(AOUT)/tile-$*.dts
	$(TKOUT)/scripts/dtc/dtc -I dts -O dtb -o $@ $(AOUT)/tile-$*.dts

$(AOUT)/linux-tile.bin: $(OUT)/shim.bin $(TKOUT)/arch/arm/boot/zImage $(AOUT)/tile-off.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(TKOUT)/arch/arm/boot/zImage $(AOUT)/tile-off.dtb $@
$(AOUT)/linux-tile-bt.bin: $(OUT)/shim.bin $(TKOUT)/arch/arm/boot/zImage $(AOUT)/tile-bt.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(TKOUT)/arch/arm/boot/zImage $(AOUT)/tile-bt.dtb $@

android-tile: $(AOUT)/linux-tile.bin $(AOUT)/linux-tile-bt.bin

# the kit (kit/android-README.txt): this linux.bin and the Mac-side image
# tools; ANDROID_IMAGES_SUMS = sha256 of the images made by mkandroid.py here
ANDROID_EXTRA ?= $(OUT)/android-extra
# GBA_EXTRA: the gba-extra folder (gpSP licence and sources)
android-extra: $(AOUT)/linux-tile.bin
	test -n "$(EXTRAS_ALL)" || { echo "EXTRAS_ALL=the extras-all folder"; exit 1; }
	test -n "$(ANDROID_IMAGES_SUMS)" || { echo "ANDROID_IMAGES_SUMS=sha256 list of iPod/Android/android-*.sqfs"; exit 1; }
	GBA_EXTRA=$(GBA_EXTRA) sh kit/make-android-extra.sh $(EXTRAS_ALL) $< $(ANDROID_IMAGES_SUMS) $(ANDROID_EXTRA)

# Test of kit/copy-android.sh on a stand-in iPod folder with stand-in
# kits (seconds): refusals, copy, undo back to the extras byte for byte
android-copy-test:
	SHELLS="$(or $(SHELLS),sh)" sh tests/android_copy_test.sh $(OUT)/android-copy-test

android-tile-test: android-tile
	python3 tests/android_tile_emu.py $(REL) $(AOUT) $(QEMU)

.PHONY: android android-image android-test android-tile android-tile-test android-extra android-copy-test
