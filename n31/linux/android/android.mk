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
REL     ?= 2.3

$(AOUT)/.src: $(OUT)/.src-linux android/kernel/0004-android-binder32-shims.patch \
  android/kernel/ashmem_lite.c android/kernel/logger_lite.c android/kernel/alarm_lite.c android/kernel/tls_mirror.c android/kernel/fb565_lite.c
	mkdir -p $(AOUT)
	rm -rf $(AKSRC) && tar -C $(AOUT) -xf $(DL)/linux-$(LINUX_VER).tar.xz
	cp -r kernel/arch $(AKSRC)/
	cp $(TOUCH)/n31_touch_transport.c $(TOUCH)/IOS7LeoTouchTransport.h $(AKSRC)/arch/arm/mach-nano7/
	patch -s -d $(AKSRC) -p1 < kernel/0001-arm-add-mach-nano7.patch
	patch -s -d $(AKSRC) -p1 < kernel/0002-usb-dwc2-s5l8740-params.patch
	patch -s -d $(AKSRC) -p1 < kernel/0003-bluetooth-btbcm-features-optional.patch
	patch -s -d $(AKSRC) -p1 < android/kernel/0004-android-binder32-shims.patch
	cp android/kernel/ashmem_lite.c android/kernel/logger_lite.c android/kernel/alarm_lite.c android/kernel/tls_mirror.c android/kernel/fb565_lite.c $(AKSRC)/drivers/android/
	touch $@

$(AOUT)/initramfs.list: android/rootfs/files.list android/rootfs/init $(BBSRC)/busybox
	mkdir -p $(AOUT)
	sed "s#@BUSYBOX@#$(BBSRC)/busybox#; s#@INIT@#$(CURDIR)/android/rootfs/init#" android/rootfs/files.list > $@

$(AKOUT)/.config: $(AOUT)/.src kernel/nano7.config android/kernel/android.config $(AOUT)/initramfs.list
	mkdir -p $(AKOUT)
	cat kernel/nano7.config android/kernel/android.config > $(AKOUT)/android.fragment
	echo 'CONFIG_INITRAMFS_SOURCE="$(AOUT)/initramfs.list"' >> $(AKOUT)/android.fragment
	echo 'CONFIG_INITRAMFS_COMPRESSION_NONE=y' >> $(AKOUT)/android.fragment
	$(AKMAKE) KCONFIG_ALLCONFIG=$(AKOUT)/android.fragment allnoconfig >/dev/null
	python3 android/check_config.py $(AKOUT)/.config android/kernel/android.config

$(AKOUT)/arch/arm/boot/zImage: $(AKOUT)/.config $(wildcard kernel/arch/arm/mach-nano7/* android/kernel/*) $(AOUT)/initramfs.list
	python3 tools/check_nand_ro.py kernel/arch/arm/mach-nano7/nand.c
	cp -r kernel/arch $(AKSRC)/
	cp android/kernel/ashmem_lite.c android/kernel/logger_lite.c android/kernel/alarm_lite.c android/kernel/tls_mirror.c android/kernel/fb565_lite.c $(AKSRC)/drivers/android/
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

.PHONY: android android-image android-test
