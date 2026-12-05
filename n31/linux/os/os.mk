# ---- the OS tiles' linux.bin: Android, Sailfish and Chat, nothing else ----
# What the Home tiles (NanoApps apps/ios, BOOT_TARGET) start. The tile kernel
# (nano7.config + android.config, as android-tile and sailfish-tile) with a
# small initramfs (os/files.list): busybox, PID 1 (android/tile/init),
# Android's stage 1 (android/rootfs/init as /bin/android-boot), the sound
# bridge, Chat (term, llm and its two models), the Linux tile's shell (term
# sh with os/nano-shrc) and the USB serial log. No launcher, games, paint or
# music: /init.linux (os/no-home) only says that nothing could start and
# waits for Home.
#   make os-tiles   -> $(OSOUT)/linux-os.bin     (= the kit's iOS/linux.bin, 62 MB level)
#                      $(OSOUT)/linux-os-bt.bin  (58 MB: the Bluetooth-on level, tests only)
OSOUT   := $(OUT)/os
OSKOUT  := $(OSOUT)/kernel
OSKMAKE := $(MAKE) -C $(AKSRC) O=$(OSKOUT) ARCH=arm CROSS_COMPILE=$(CROSS) -j$(JOBS) \
           KBUILD_BUILD_USER=nano7 KBUILD_BUILD_HOST=linux-os \
           KBUILD_BUILD_VERSION=1 KBUILD_BUILD_TIMESTAMP=$(BUILD_TIME)

OS_FILES := $(BBSRC)/busybox $(OUT)/term $(OUT)/llm $(TLLM_DIR)/model-260K.bin $(OUT)/TINY.BIN \
            $(TOUT)/eacpipe android/tile/init android/rootfs/init os/no-home \
            android/files/iPod_nano_buttons.kl initramfs/usbserial initramfs/usbconsole initramfs/nano-shot os/nano-shrc

$(OSOUT)/initramfs.list: os/files.list $(OS_FILES)
	mkdir -p $(OSOUT)
	sed -e "s#@BUSYBOX@#$(BBSRC)/busybox#; s#@TILEINIT@#$(CURDIR)/android/tile/init#" \
	    -e "s#@NOHOME@#$(CURDIR)/os/no-home#; s#@STAGE1@#$(CURDIR)/android/rootfs/init#" \
	    -e "s#@EACPIPE@#$(TOUT)/eacpipe#; s#@KEYLAYOUT@#$(CURDIR)/android/files/iPod_nano_buttons.kl#" \
	    -e "s#@TERM@#$(OUT)/term#; s#@LLM@#$(OUT)/llm#; s#@MODEL@#$(TLLM_DIR)/model-260K.bin#" \
	    -e "s#@TINY21@#$(OUT)/TINY.BIN#; s#@USBSERIAL@#$(CURDIR)/initramfs/usbserial#" \
	    -e "s#@USBCONSOLE@#$(CURDIR)/initramfs/usbconsole#; s#@NANOSHRC@#$(CURDIR)/os/nano-shrc#; s#@NANOSHOT@#$(CURDIR)/initramfs/nano-shot#" os/files.list > $@.tmp
	! grep -n '@[A-Z0-9]*@' $@.tmp
	mv $@.tmp $@

$(OSKOUT)/.config: $(AOUT)/.src kernel/nano7.config android/kernel/android.config $(OSOUT)/initramfs.list
	mkdir -p $(OSKOUT)
	cat kernel/nano7.config android/kernel/android.config > $(OSKOUT)/tile.fragment
	echo 'CONFIG_INITRAMFS_SOURCE="$(OSOUT)/initramfs.list"' >> $(OSKOUT)/tile.fragment
	echo 'CONFIG_INITRAMFS_COMPRESSION_NONE=y' >> $(OSKOUT)/tile.fragment
	$(OSKMAKE) KCONFIG_ALLCONFIG=$(OSKOUT)/tile.fragment allnoconfig >/dev/null
	python3 android/check_config.py $(OSKOUT)/.config android/kernel/android.config

$(OSKOUT)/arch/arm/boot/zImage: $(OSKOUT)/.config $(wildcard kernel/arch/arm/mach-nano7/* android/kernel/*) $(OSOUT)/initramfs.list $(OS_FILES)
	python3 tools/check_nand_ro.py kernel/arch/arm/mach-nano7/nand.c
	cp -r kernel/arch $(AKSRC)/
	cp $(TOUCH)/n31_touch_transport.c $(TOUCH)/IOS7LeoTouchTransport.h $(AKSRC)/arch/arm/mach-nano7/
	cp android/kernel/ashmem_lite.c android/kernel/logger_lite.c android/kernel/alarm_lite.c android/kernel/tls_mirror.c android/kernel/fb565_lite.c android/kernel/armv5_ldrd.c android/kernel/lowmemorykiller.c $(AKSRC)/drivers/android/
	$(OSKMAKE) zImage
	python3 tools/check_usb_gadget.py $(OSKOUT)/.config

$(OSOUT)/os-%.dtb: nano7.dts $(OSKOUT)/arch/arm/boot/zImage
	sed -e 's#rdinit=/init panic=10 oops=panic#rdinit=/init panic=10 oops=panic $(TILE_ARGS)#' \
	    -e 's#reg = <0x08000000 0x03e00000>#reg = <0x08000000 $(if $(filter bt,$*),0x03a00000,0x03e00000)>#' nano7.dts > $(OSOUT)/os-$*.dts
	grep -q "$(TILE_ARGS)" $(OSOUT)/os-$*.dts
	$(OSKOUT)/scripts/dtc/dtc -I dts -O dtb -o $@ $(OSOUT)/os-$*.dts

$(OSOUT)/linux-os.bin: $(OUT)/shim.bin $(OSKOUT)/arch/arm/boot/zImage $(OSOUT)/os-off.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(OSKOUT)/arch/arm/boot/zImage $(OSOUT)/os-off.dtb $@
$(OSOUT)/linux-os-bt.bin: $(OUT)/shim.bin $(OSKOUT)/arch/arm/boot/zImage $(OSOUT)/os-bt.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(OSKOUT)/arch/arm/boot/zImage $(OSOUT)/os-bt.dtb $@

os-tiles: $(OSOUT)/linux-os.bin $(OSOUT)/linux-os-bt.bin

# Android through the Home tile's boot slot (tests/android_tile_emu.py), at
# both memory levels: make os-tiles-test REL=2.3
os-tiles-test: os-tiles
	python3 tests/android_tile_emu.py $(REL) $(AOUT) $(QEMU) --bundle $(OSOUT)/linux-os.bin
	python3 tests/android_tile_emu.py $(REL) $(AOUT) $(QEMU) --bundle $(OSOUT)/linux-os-bt.bin --level bt

.PHONY: os-tiles os-tiles-test
