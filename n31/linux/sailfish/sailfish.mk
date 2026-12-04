# Sailfish (Nemo) on the nano (sailfish/README.md).
# The Linux with the Android and Sailfish tiles: android-tile's linux.bin
# (Android's kernel parts: squashfs, overlay, zram, binder) with the
# launcher (with -DANDROID_TILE -DSAILFISH_TILE only for OS_ROWS=1, see android.mk) and /bin/sailfish
# (sailfish/tile/sailfish.c). Sailfish uses Android's PID 1 and stage 1
# unchanged (android/tile/init, android/rootfs/init): the Sailfish tile
# writes Sailfish/sailfish.sqfs to /tmp/android.go.
#   make sailfish-tile   -> $(SOUT)/linux-sailfish.bin (= sfos-extra/iPod/iOS/linux.bin, 62 MB level)
#                           $(SOUT)/linux-sailfish-bt.bin (58 MB level, test only)
#   make sailfish-image  -> $(SOUT)/sailfish.sqfs (sailfish/mksfos.py: Debian trixie armhf
#                           packages from debs.lock + nemo-nano.tar.xz, see sailfish/README.md)
#   make sailfish-test   -> tests/sfos_emu.py in NanoEmu, both memory levels
#   make sfos-extra      -> the kit (kit/sfos-README.txt)
SOUT    := $(OUT)/sailfish
SKOUT   := $(SOUT)/kernel
SKMAKE  := $(MAKE) -C $(AKSRC) O=$(SKOUT) ARCH=arm CROSS_COMPILE=$(CROSS) -j$(JOBS) \
           KBUILD_BUILD_USER=nano7 KBUILD_BUILD_HOST=linux-sailfish \
           KBUILD_BUILD_VERSION=1 KBUILD_BUILD_TIMESTAMP=$(BUILD_TIME)

$(SOUT)/launcher: initramfs/launcher.c initramfs/ui.h sound/nanosnd.h $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	mkdir -p $(SOUT)
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra $(if $(filter 1,$(OS_ROWS)),-DANDROID_TILE -DSAILFISH_TILE) -I$(OUT) -Isound -o $@ $<
	$(CROSS)strip $@
$(SOUT)/sailfish: sailfish/tile/sailfish.c initramfs/ui.h $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	mkdir -p $(SOUT)
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra -I$(OUT) -Iinitramfs -o $@ $<
	$(CROSS)strip $@

$(SOUT)/initramfs.list: $(TOUT)/initramfs.list $(SOUT)/launcher $(SOUT)/sailfish
	sed -e "s#^file /bin/launcher .*#file /bin/launcher $(SOUT)/launcher 755 0 0#" $(TOUT)/initramfs.list > $@.tmp
	grep -q "^file /bin/launcher $(SOUT)/launcher " $@.tmp
	echo "file /bin/sailfish $(SOUT)/sailfish 755 0 0" >> $@.tmp
	mv $@.tmp $@

$(SKOUT)/.config: $(AOUT)/.src kernel/nano7.config android/kernel/android.config $(SOUT)/initramfs.list
	mkdir -p $(SKOUT)
	cat kernel/nano7.config android/kernel/android.config > $(SKOUT)/tile.fragment
	echo 'CONFIG_INITRAMFS_SOURCE="$(SOUT)/initramfs.list"' >> $(SKOUT)/tile.fragment
	echo 'CONFIG_INITRAMFS_COMPRESSION_NONE=y' >> $(SKOUT)/tile.fragment
	$(SKMAKE) KCONFIG_ALLCONFIG=$(SKOUT)/tile.fragment allnoconfig >/dev/null
	python3 android/check_config.py $(SKOUT)/.config android/kernel/android.config

$(SKOUT)/arch/arm/boot/zImage: $(SKOUT)/.config $(wildcard kernel/arch/arm/mach-nano7/* android/kernel/*) $(SOUT)/initramfs.list
	python3 tools/check_nand_ro.py kernel/arch/arm/mach-nano7/nand.c
	cp -r kernel/arch $(AKSRC)/
	cp $(TOUCH)/n31_touch_transport.c $(TOUCH)/IOS7LeoTouchTransport.h $(AKSRC)/arch/arm/mach-nano7/
	cp android/kernel/ashmem_lite.c android/kernel/logger_lite.c android/kernel/alarm_lite.c android/kernel/tls_mirror.c android/kernel/fb565_lite.c android/kernel/armv5_ldrd.c android/kernel/lowmemorykiller.c $(AKSRC)/drivers/android/
	$(SKMAKE) zImage
	python3 tools/check_usb_gadget.py $(SKOUT)/.config

$(SOUT)/sailfish-%.dtb: nano7.dts $(SKOUT)/arch/arm/boot/zImage
	sed -e 's#rdinit=/init panic=10 oops=panic#rdinit=/init panic=10 oops=panic $(TILE_ARGS)#' \
	    -e 's#reg = <0x08000000 0x03e00000>#reg = <0x08000000 $(if $(filter bt,$*),0x03a00000,0x03e00000)>#' nano7.dts > $(SOUT)/sailfish-$*.dts
	grep -q "$(TILE_ARGS)" $(SOUT)/sailfish-$*.dts
	$(SKOUT)/scripts/dtc/dtc -I dts -O dtb -o $@ $(SOUT)/sailfish-$*.dts

$(SOUT)/linux-sailfish.bin: $(OUT)/shim.bin $(SKOUT)/arch/arm/boot/zImage $(SOUT)/sailfish-off.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(SKOUT)/arch/arm/boot/zImage $(SOUT)/sailfish-off.dtb $@
$(SOUT)/linux-sailfish-bt.bin: $(OUT)/shim.bin $(SKOUT)/arch/arm/boot/zImage $(SOUT)/sailfish-bt.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(SKOUT)/arch/arm/boot/zImage $(SOUT)/sailfish-bt.dtb $@

sailfish-tile: $(SOUT)/linux-sailfish.bin $(SOUT)/linux-sailfish-bt.bin

# NEMO_TAR: nemo-nano.tar.xz made by sailfish/build-nemo.sh (Debian trixie armhf chroot)
NEMO_TAR ?= $(SOUT)/nemo-nano.tar.xz
sailfish-image:
	python3 sailfish/mksfos.py $(SOUT) --nemo $(NEMO_TAR) --dl $(DL)/sailfish-debs

sailfish-test: sailfish-tile
	python3 tests/sfos_emu.py $(SOUT)/sailfish.sqfs $(SOUT)/linux-sailfish.bin $(QEMU) $(SOUT)/test-off --script tests/sfos_home_test.py
	python3 tests/sfos_emu.py $(SOUT)/sailfish.sqfs $(SOUT)/linux-sailfish-bt.bin $(QEMU) $(SOUT)/test-bt --script tests/sfos_home_test.py

SFOS_EXTRA ?= $(OUT)/sfos-extra
sfos-extra: $(SOUT)/linux-sailfish.bin
	test -n "$(EXTRAS_ALL)" || { echo "EXTRAS_ALL=the extras-all folder"; exit 1; }
	ANDROID_EXTRA=$(ANDROID_EXTRA) GBA_EXTRA=$(GBA_EXTRA) sh kit/make-sfos-extra.sh $(EXTRAS_ALL) $< $(SOUT) $(SFOS_EXTRA)

sfos-copy-test:
	SHELLS="$(or $(SHELLS),sh)" sh tests/sfos_copy_test.sh $(OUT)/sfos-copy-test

.PHONY: sailfish-tile sailfish-image sailfish-test sfos-extra sfos-copy-test
