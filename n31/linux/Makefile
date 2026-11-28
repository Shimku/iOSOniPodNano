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

KSRC    := $(OUT)/linux-$(LINUX_VER)
TOUCH   := $(ROOT)/xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform
KOUT    := $(OUT)/kernel
BBSRC   := $(OUT)/busybox-$(BUSYBOX_VER)
MUSLSRC := $(OUT)/musl-$(MUSL_VER)
SYSROOT := $(OUT)/sysroot
KMAKE   := $(MAKE) -C $(KSRC) O=$(KOUT) ARCH=arm CROSS_COMPILE=$(CROSS) -j$(JOBS)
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

# the kernel's 8x8 font (GPL-2.0), for term
$(OUT)/font8x8.h: $(OUT)/.src-linux
	python3 tools/font2h.py $(KSRC)/lib/fonts/font_8x8.c > $@

$(OUT)/term: initramfs/term.c $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -I$(OUT) -o $@ $<

$(OUT)/initramfs.list: initramfs/files.list initramfs/init $(BBSRC)/busybox $(OUT)/paint $(OUT)/term
	sed "s#@BUSYBOX@#$(BBSRC)/busybox#; s#@INIT@#$(CURDIR)/initramfs/init#; s#@PAINT@#$(OUT)/paint#; s#@TERM@#$(OUT)/term#" initramfs/files.list > $@

# ---- kernel (initramfs built in) ----
$(KOUT)/.config: $(OUT)/.src-linux kernel/nano7.config $(OUT)/initramfs.list
	mkdir -p $(KOUT)
	cp kernel/nano7.config $(KOUT)/nano7.fragment
	echo 'CONFIG_INITRAMFS_SOURCE="$(OUT)/initramfs.list"' >> $(KOUT)/nano7.fragment
	echo 'CONFIG_INITRAMFS_COMPRESSION_NONE=y' >> $(KOUT)/nano7.fragment
	$(KMAKE) KCONFIG_ALLCONFIG=$(KOUT)/nano7.fragment allnoconfig >/dev/null

$(KOUT)/arch/arm/boot/zImage: $(KOUT)/.config $(wildcard kernel/arch/arm/mach-nano7/* kernel/arch/arm/mach-nano7/*/*) $(OUT)/initramfs.list FORCE_KCHECK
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

run: $(OUT)/linux-nano7.bin
	touch $(CTL)
	NANO7_CTL_FILE=$(CTL) $(QEMU) -M nano7,entry=0x0a000000,cpsr=0xd3 \
	  -device loader,file=$<,addr=0x0a000000,force-raw=on $(EMU_ARGS)

clean:
	rm -rf $(OUT)

.PHONY: all run clean dirty test FORCE_KCHECK
FORCE_KCHECK:
