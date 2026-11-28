# Linux for the iPod nano 7G, started by the xboot handoff (see README.md).
#   make         -> build/linux/linux-nano7.bin (XBOT bundle)
#   make run     -> boot it in NanoEmu (console on stdout, input from CTL)
# Sources are downloaded at build time at fixed versions and checked
# against their SHA-256; nothing from them is kept in this repository.
# Set LINUX_DL to a folder that already has the tarballs to skip downloads.
CROSS   ?= arm-none-eabi-
ROOT    := $(abspath ../..)
OUT     ?= $(ROOT)/build/linux
DL      ?= $(if $(LINUX_DL),$(LINUX_DL),$(OUT)/dl)
QEMU    ?= $(ROOT)/third_party/NanoEmu/emulator/build/qemu-system-arm
JOBS    ?= $(shell nproc 2>/dev/null || echo 4)
CTL     ?= $(OUT)/console-in.txt

LINUX_VER     := 6.18.65
LINUX_SHA256  := c92606f956f09dc50b5a0e2af9e86763fce27ada1647de97f8d1ac8cfc95801d
LINUX_URL     := https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-$(LINUX_VER).tar.xz
BUSYBOX_VER   := 1.37.0
BUSYBOX_SHA256:= 3311dff32e746499f4df0d5df04d7eb396382d7e108bb9250e7b519b837043a4
BUSYBOX_URL   := https://busybox.net/downloads/busybox-$(BUSYBOX_VER).tar.bz2
MUSL_VER      := 1.2.5
MUSL_SHA256   := a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4
MUSL_URL      := https://musl.libc.org/releases/musl-$(MUSL_VER).tar.gz

# Tiny LLM (nano7kit, MIT) and the 260K TinyStories model (karpathy/tinyllamas, MIT)
TLLM_URL      := https://raw.githubusercontent.com/Shimku/nano7kit/884abd29bc923047fe6e832db3f90ddca3244670/nanoapps/apps/tinyllm
TLLM_SHA256   := tllm.c:fe93298b1708a884a1a95edc0c44d01ae069aa792bfe29f7d38ea87342bea0e3 \
                 tllm.h:c0bdef94a1ea81b4fb99a02b4c82bd5aaadc23f2eb059f7f7757069429849a30 \
                 mkmodel.py:85c29c32bf20602a8e1862d062377c6fe4e875c1e326555214f71df349090931
TINY_URL      := https://huggingface.co/karpathy/tinyllamas/resolve/0bd21da7698eaf29a0d7de3992de8a46ef624add/stories260K
TINY_SHA256   := stories260K.bin:b0a507e7ad0f626624f17112325e66691f9076d622e1d3274d103d00299f2696 \
                 tok512.bin:037cb335abb25d1fa9e8ecae30ed2a3a8ace9302862ebcdc05d51a6bbb10c312
TLLM_DIR      := $(OUT)/tinyllm

KSRC    := $(OUT)/linux-$(LINUX_VER)
TOUCH   := $(ROOT)/xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform
KOUT    := $(OUT)/kernel
BBSRC   := $(OUT)/busybox-$(BUSYBOX_VER)
MUSLSRC := $(OUT)/musl-$(MUSL_VER)
SYSROOT := $(OUT)/sysroot
KMAKE   := $(MAKE) -C $(KSRC) O=$(KOUT) ARCH=arm CROSS_COMPILE=$(CROSS) -j$(JOBS) \
           KBUILD_BUILD_USER=nano7 KBUILD_BUILD_HOST=linux-handoff
UCC     := $(CURDIR)/tools/musl-cc

all: $(OUT)/linux-nano7.bin

$(shell mkdir -p $(OUT))

# ---- downloads (checked) ----
define fetch
	@mkdir -p $(DL)
	@[ -f $(DL)/$(notdir $(1)) ] || curl -fL --retry 3 -o $(DL)/$(notdir $(1)).part $(1)
	@[ -f $(DL)/$(notdir $(1)) ] || mv $(DL)/$(notdir $(1)).part $(DL)/$(notdir $(1))
	echo "$(2)  $(DL)/$(notdir $(1))" | sha256sum -c -
endef

$(OUT)/.src-linux:
	$(call fetch,$(LINUX_URL),$(LINUX_SHA256))
	rm -rf $(KSRC) && tar -C $(OUT) -xf $(DL)/linux-$(LINUX_VER).tar.xz
	cp -r kernel/arch $(KSRC)/
	cp $(TOUCH)/n31_touch_transport.c $(TOUCH)/IOS7LeoTouchTransport.h $(KSRC)/arch/arm/mach-nano7/
	patch -d $(KSRC) -p1 < kernel/0001-arm-add-mach-nano7.patch
	touch $@

$(OUT)/.src-busybox:
	$(call fetch,$(BUSYBOX_URL),$(BUSYBOX_SHA256))
	rm -rf $(BBSRC) && tar -C $(OUT) -xf $(DL)/busybox-$(BUSYBOX_VER).tar.bz2
	touch $@

$(OUT)/.src-musl:
	$(call fetch,$(MUSL_URL),$(MUSL_SHA256))
	rm -rf $(MUSLSRC) && tar -C $(OUT) -xf $(DL)/musl-$(MUSL_VER).tar.gz
	touch $@

# ---- userland: musl (static) + busybox ----
$(SYSROOT)/lib/libc.a: $(OUT)/.src-musl $(OUT)/.src-linux
	cd $(MUSLSRC) && CC="$(CROSS)gcc -march=armv7-a -marm -mfloat-abi=soft" \
	  AR=$(CROSS)ar RANLIB=$(CROSS)ranlib ./configure --target=arm-linux-musleabi \
	  --prefix=$(SYSROOT) --disable-shared \
	  LIBCC="$$($(CROSS)gcc -march=armv7-a -mfloat-abi=soft -print-libgcc-file-name)" >/dev/null
	$(MAKE) -C $(MUSLSRC) -j$(JOBS) >/dev/null && $(MAKE) -C $(MUSLSRC) install >/dev/null
	$(MAKE) -C $(KSRC) O=$(OUT)/hdr ARCH=arm headers >/dev/null
	cp -r $(OUT)/hdr/usr/include/. $(SYSROOT)/include/

$(BBSRC)/busybox: $(SYSROOT)/lib/libc.a $(OUT)/.src-busybox busybox.config
	$(MAKE) -C $(BBSRC) defconfig >/dev/null
	cd $(BBSRC) && while read -r l; do k=$${l%%=*}; k=$${k#\# }; k=$${k%% *}; \
	  sed -i "/^$$k=/d; /^# $$k is not set/d" .config; echo "$$l" >> .config; done < $(CURDIR)/busybox.config
	$(MAKE) -C $(BBSRC) oldconfig </dev/null >/dev/null
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(MAKE) -C $(BBSRC) CROSS_COMPILE=$(CROSS) CC=$(UCC) -j$(JOBS) >/dev/null

$(OUT)/paint: initramfs/paint.c $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -o $@ $<

# ---- Tiny LLM as a Linux program: story ----
$(OUT)/.src-tinyllm:
	mkdir -p $(TLLM_DIR) $(DL)/tinyllm
	for e in $(TLLM_SHA256); do f=$${e%%:*}; \
	  [ -f $(DL)/tinyllm/$$f ] || curl -fsSL $(TLLM_URL)/$$f -o $(DL)/tinyllm/$$f; \
	  echo "$${e#*:}  $(DL)/tinyllm/$$f" | sha256sum -c - && cp $(DL)/tinyllm/$$f $(TLLM_DIR)/; done
	for e in $(TINY_SHA256); do f=$${e%%:*}; \
	  [ -f $(DL)/tinyllm/$$f ] || curl -fsSL $(TINY_URL)/$$f -o $(DL)/tinyllm/$$f; \
	  echo "$${e#*:}  $(DL)/tinyllm/$$f" | sha256sum -c -; done
	touch $@

$(TLLM_DIR)/model-260K.bin: $(OUT)/.src-tinyllm
	python3 $(TLLM_DIR)/mkmodel.py $(DL)/tinyllm/stories260K.bin $(DL)/tinyllm/tok512.bin $@ --seq 256

$(OUT)/story: initramfs/story.c $(OUT)/.src-tinyllm $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -I$(TLLM_DIR) -o $@ $< $(TLLM_DIR)/tllm.c

# the kernel's 8x8 font (GPL-2.0), for term
$(OUT)/font8x8.h: $(OUT)/.src-linux
	python3 tools/font2h.py $(KSRC)/lib/fonts/font_8x8.c > $@

$(OUT)/term: initramfs/term.c $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -I$(OUT) -o $@ $<

$(OUT)/initramfs.list: initramfs/files.list initramfs/init $(BBSRC)/busybox $(OUT)/paint $(OUT)/term $(OUT)/story $(TLLM_DIR)/model-260K.bin
	sed "s#@BUSYBOX@#$(BBSRC)/busybox#; s#@INIT@#$(CURDIR)/initramfs/init#; s#@PAINT@#$(OUT)/paint#; s#@TERM@#$(OUT)/term#; s#@STORY@#$(OUT)/story#; s#@MODEL@#$(TLLM_DIR)/model-260K.bin#" initramfs/files.list > $@

# ---- kernel (initramfs built in) ----
$(KOUT)/.config: $(OUT)/.src-linux kernel/nano7.config $(OUT)/initramfs.list
	mkdir -p $(KOUT)
	cp kernel/nano7.config $(KOUT)/nano7.fragment
	echo 'CONFIG_INITRAMFS_SOURCE="$(OUT)/initramfs.list"' >> $(KOUT)/nano7.fragment
	echo 'CONFIG_INITRAMFS_COMPRESSION_NONE=y' >> $(KOUT)/nano7.fragment
	$(KMAKE) KCONFIG_ALLCONFIG=$(KOUT)/nano7.fragment allnoconfig >/dev/null

$(KOUT)/arch/arm/boot/zImage: $(KOUT)/.config $(wildcard kernel/arch/arm/mach-nano7/* kernel/arch/arm/mach-nano7/*/*) $(OUT)/initramfs.list FORCE_KCHECK
	python3 tools/check_nand_ro.py kernel/arch/arm/mach-nano7/nand.c
	cp -r kernel/arch $(KSRC)/
	cp $(TOUCH)/n31_touch_transport.c $(TOUCH)/IOS7LeoTouchTransport.h $(KSRC)/arch/arm/mach-nano7/
	$(KMAKE) zImage

$(OUT)/nano7.dtb: nano7.dts $(KOUT)/arch/arm/boot/zImage
	$(KOUT)/scripts/dtc/dtc -I dts -O dtb -o $@ nano7.dts

$(OUT)/shim.bin: shim.S shim.c shim.ld pack_linux.py
	$(CROSS)gcc -mcpu=cortex-a5 -marm -mfloat-abi=soft -Os -ffreestanding -nostdlib -Wall \
	  -DDTB_PA=0x09f00000 -DZIMAGE_PA=0x09001000 -DSHIM_STACK=0x0bdfc000 \
	  -T shim.ld -o $(OUT)/shim.elf shim.S shim.c $$($(CROSS)gcc -mcpu=cortex-a5 -mfloat-abi=soft -print-libgcc-file-name)
	$(CROSS)objcopy -O binary $(OUT)/shim.elf $@

$(OUT)/linux-nano7.bin: $(OUT)/shim.bin $(KOUT)/arch/arm/boot/zImage $(OUT)/nano7.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(KOUT)/arch/arm/boot/zImage $(OUT)/nano7.dtb $@

# Test only: a shim that leaves timers, interrupts and the DSI bridge dirty
# before Linux starts (see SHIM_TEST_DIRTY in shim.c). Never for the iPod.
dirty: $(OUT)/linux-nano7.bin
	$(CROSS)gcc -mcpu=cortex-a5 -marm -mfloat-abi=soft -Os -ffreestanding -nostdlib -Wall \
	  -DDTB_PA=0x09f00000 -DZIMAGE_PA=0x09001000 -DSHIM_STACK=0x0bdfc000 -DSHIM_TEST_DIRTY \
	  -T shim.ld -o $(OUT)/shim-dirty.elf shim.S shim.c $$($(CROSS)gcc -mcpu=cortex-a5 -mfloat-abi=soft -print-libgcc-file-name)
	$(CROSS)objcopy -O binary $(OUT)/shim-dirty.elf $(OUT)/shim-dirty.bin
	python3 pack_linux.py $(OUT)/shim-dirty.bin $(KOUT)/arch/arm/boot/zImage $(OUT)/nano7.dtb $(OUT)/linux-nano7-dirty-TEST.bin

test: $(OUT)/linux-nano7.bin
	sh tests/run.sh $<
	sh tests/nand_ro_build.sh $(KSRC) $(KOUT) $(CROSS)

# NanoEmu test of the read-only flash driver (needs mkfs.fat and mtools)
# NANOAPPS_IOS_C=/path/to/NanoApps/apps/ios/ios.c adds the test of the iOS
# app's own map code (NanoApps branch cursor/linux-nand-map).
NANOAPPS_IOS_C ?=
nand-test: $(OUT)/linux-nano7.bin $(TLLM_DIR)/model-260K.bin
	rm -rf $(OUT)/nand-test
	sh tests/nand_emu.sh $< $(QEMU) $(OUT)/nand-test $(TLLM_DIR)/model-260K.bin $(NANOAPPS_IOS_C)

run: $(OUT)/linux-nano7.bin
	touch $(CTL)
	NANO7_CTL_FILE=$(CTL) $(QEMU) -M nano7,entry=0x0a000000,cpsr=0xd3 \
	  -device loader,file=$<,addr=0x0a000000,force-raw=on $(EMU_ARGS)

clean:
	rm -rf $(OUT)

.PHONY: all run clean dirty test nand-test FORCE_KCHECK
FORCE_KCHECK:
