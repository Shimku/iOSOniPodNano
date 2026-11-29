# Rockbox on the iPod nano 7G as a Linux program (optional extra; not part
# of linux-nano7.bin). Included from ../Makefile.
#
# Rockbox (GPL-2.0-or-later) is fetched at build time at a fixed commit and
# checked; rockbox/nano7-target.patch and rockbox/overlay add the target
# "ipodnano7glinux" (see rockbox/README.md). The result, rockbox-nano7.bin,
# is the same kind of bundle as linux-nano7.bin (shim + kernel + device
# tree) with a different built-in file system: Rockbox, its codecs, musl's
# shared C library and an init script that starts Rockbox read-only.

ROCKBOX_COMMIT := e9d0a216050241911808052d9c6caad5948d8184
ROCKBOX_URL    := https://github.com/Rockbox/rockbox/archive/$(ROCKBOX_COMMIT).tar.gz
ROCKBOX_SHA256 := e7c5259e96110529ad2d4e98a7c7f8cb4b9066905396b1be4cae01f57a10a53e
RBSRC   := $(OUT)/rockbox-$(ROCKBOX_COMMIT)
RBSYS   := $(OUT)/rbsysroot
RBMUSL  := $(OUT)/musl-shared-$(MUSL_VER)
RBTOOLS := $(OUT)/rbtools
RBBUILD := $(OUT)/rockbox-build
RBROOT  := $(OUT)/rockbox-root
RBKOUT  := $(OUT)/kernel-rockbox
RBPFX   := arm-nano7-linux-musleabi-
RBKMAKE := $(MAKE) -C $(KSRC) O=$(RBKOUT) ARCH=arm CROSS_COMPILE=$(CROSS) -j$(JOBS) \
           KBUILD_BUILD_USER=nano7 KBUILD_BUILD_HOST=linux-handoff \
           KBUILD_BUILD_VERSION=1 KBUILD_BUILD_TIMESTAMP=$(BUILD_TIME)
RB_OVERLAY := $(shell find rockbox/overlay -type f)

rockbox: $(OUT)/rockbox-nano7.bin

$(OUT)/.src-rockbox: rockbox/nano7-target.patch $(RB_OVERLAY) sound/nanosnd.h
	$(call fetch,$(ROCKBOX_URL),$(ROCKBOX_SHA256),rockbox-$(ROCKBOX_COMMIT).tar.gz)
	rm -rf $(RBSRC) && tar -C $(OUT) -xzf $(DL)/rockbox-$(ROCKBOX_COMMIT).tar.gz
	patch -d $(RBSRC) -p1 < rockbox/nano7-target.patch
	cp -r rockbox/overlay/. $(RBSRC)/
	cp sound/nanosnd.h $(RBSRC)/firmware/target/hosted/nano7/
	touch $@

# musl again, as a shared library (Rockbox loads its codecs with dlopen)
$(RBSYS)/lib/libc.so: $(OUT)/.src-musl $(SYSROOT)/lib/libc.a
	rm -rf $(RBMUSL) && mkdir -p $(RBMUSL)
	tar -C $(RBMUSL) --strip-components=1 -xf $(DL)/musl-$(MUSL_VER).tar.gz
	cd $(RBMUSL) && CC="$(CROSS)gcc -march=armv7-a -marm -mfloat-abi=soft" \
	  AR=$(CROSS)ar RANLIB=$(CROSS)ranlib ./configure --target=arm-linux-musleabi \
	  --prefix=$(RBSYS) --syslibdir=$(RBSYS)/lib \
	  LIBCC="$$($(CROSS)gcc -march=armv7-a -mfloat-abi=soft -print-libgcc-file-name)" >/dev/null
	$(MAKE) -C $(RBMUSL) -j$(JOBS) >/dev/null && $(MAKE) -C $(RBMUSL) install >/dev/null
	cp -r $(OUT)/hdr/usr/include/. $(RBSYS)/include/

# arm-nano7-linux-musleabi-* for Rockbox's configure: rockbox/rb-gcc and
# the arm-none-eabi binutils; zip is rockbox/zip.py
$(RBTOOLS)/.stamp: rockbox/rb-gcc rockbox/zip.py
	rm -rf $(RBTOOLS) && mkdir -p $(RBTOOLS)
	printf '#!/bin/sh\nRBSYS=%s CROSS=%s exec %s "$$@"\n' $(RBSYS) $(CROSS) $(CURDIR)/rockbox/rb-gcc \
	  > $(RBTOOLS)/$(RBPFX)gcc
	printf '#!/bin/sh\nexec %s %s -nostdinc -isystem %s -isystem %s "$$@"\n' $(CROSS)cpp \
	  "-march=armv7-a -marm -mfloat-abi=soft -D__linux__ -D__linux -D__unix__ -D__unix" \
	  $(RBSYS)/include "$$($(CROSS)gcc -print-file-name=include)" > $(RBTOOLS)/$(RBPFX)cpp
	chmod +x $(RBTOOLS)/$(RBPFX)gcc $(RBTOOLS)/$(RBPFX)cpp
	for t in ld as objcopy objdump ar ranlib strip nm readelf gcc-ar gcc-ranlib; do \
	  ln -s "$$(command -v $(CROSS)$$t)" $(RBTOOLS)/$(RBPFX)$$t || exit 1; done
	ln -s $(CURDIR)/rockbox/zip.py $(RBTOOLS)/zip
	touch $@

$(RBBUILD)/Makefile: $(OUT)/.src-rockbox $(RBTOOLS)/.stamp $(RBSYS)/lib/libc.so
	rm -rf $(RBBUILD) && mkdir -p $(RBBUILD)
	cd $(RBBUILD) && PATH=$(RBTOOLS):$$PATH $(RBSRC)/tools/configure \
	  --target=ipodnano7glinux --type=N --no-ccache >configure.log

# Rockbox, its codecs and its files (rockbox.zip, fonts), then the
# build-time read-only check on exactly the program that goes in the bundle
RB_FONTS := 08-Rockfont 12-Adobe-Helvetica 15-Adobe-Helvetica 18-Adobe-Helvetica
$(RBBUILD)/.built: $(RBBUILD)/Makefile rockbox/check_rockbox_ro.py
	PATH=$(RBTOOLS):$$PATH $(MAKE) -C $(RBBUILD) -j$(JOBS) >$(RBBUILD)/build.log 2>&1 || \
	  { tail -40 $(RBBUILD)/build.log; exit 1; }
	PATH=$(RBTOOLS):$$PATH $(MAKE) -C $(RBBUILD) zip >$(RBBUILD)/zip.log 2>&1 || \
	  { tail -40 $(RBBUILD)/zip.log; exit 1; }
	PATH=$(RBTOOLS):$$PATH $(MAKE) -C $(RBBUILD) fontzip >>$(RBBUILD)/zip.log 2>&1 || \
	  { tail -40 $(RBBUILD)/zip.log; exit 1; }
	python3 rockbox/check_rockbox_ro.py $(RBBUILD) $(RBSRC)/firmware/target/hosted/nano7 $(CROSS)nm
	touch $@

# what goes in the bundle: .rockbox without plugins, debug files and docs
$(RBROOT)/.stamp: $(RBBUILD)/.built
	rm -rf $(RBROOT) && mkdir -p $(RBROOT)
	unzip -q $(RBBUILD)/rockbox.zip -d $(RBROOT)
	unzip -q $(RBBUILD)/rockbox-fonts.zip $(foreach f,$(RB_FONTS),.rockbox/fonts/$(f).fnt) -d $(RBROOT)
	cmp $(RBROOT)/.rockbox/rockbox $(RBBUILD)/rockbox
	mv $(RBROOT)/.rockbox/rockbox $(RBROOT)/rockbox
	rm -rf $(RBROOT)/.rockbox/rocks $(RBROOT)/.rockbox/debug $(RBROOT)/.rockbox/docs
	touch $@

$(OUT)/rockbox-initramfs.list: rockbox/files.list rockbox/init rockbox/mklist.sh $(RBROOT)/.stamp \
		$(BBSRC)/busybox $(RBSYS)/lib/libc.so $(BT_DEPS)
	sed "s#@BUSYBOX@#$(BBSRC)/busybox#; s#@INIT@#$(CURDIR)/rockbox/init#; \
	  s#@LIBC@#$(RBSYS)/lib/libc.so#; s#@ROCKBOX@#$(RBROOT)/rockbox#" rockbox/files.list > $@.tmp
	sh rockbox/mklist.sh $(RBROOT)/.rockbox /usr/share/rockbox/.rockbox > $@.rb
	echo "dir /usr/share/rockbox/.rockbox 755 0 0" >> $@.tmp
	cat $@.rb >> $@.tmp && rm $@.rb
	$(BT_LIST) >> $@.tmp && mv $@.tmp $@

# the same kernel and settings as linux-nano7.bin, with this file system
$(RBKOUT)/.config: $(OUT)/.src-linux kernel/nano7.config $(OUT)/rockbox-initramfs.list
	mkdir -p $(RBKOUT)
	cp kernel/nano7.config $(RBKOUT)/nano7.fragment
	echo 'CONFIG_INITRAMFS_SOURCE="$(OUT)/rockbox-initramfs.list"' >> $(RBKOUT)/nano7.fragment
	echo 'CONFIG_INITRAMFS_COMPRESSION_NONE=y' >> $(RBKOUT)/nano7.fragment
	$(RBKMAKE) KCONFIG_ALLCONFIG=$(RBKOUT)/nano7.fragment allnoconfig >/dev/null

$(RBKOUT)/arch/arm/boot/zImage: $(RBKOUT)/.config $(wildcard kernel/arch/arm/mach-nano7/* kernel/arch/arm/mach-nano7/*/*) $(OUT)/rockbox-initramfs.list FORCE_KCHECK
	python3 tools/check_nand_ro.py kernel/arch/arm/mach-nano7/nand.c
	cp -r kernel/arch $(KSRC)/
	cp $(TOUCH)/n31_touch_transport.c $(TOUCH)/IOS7LeoTouchTransport.h $(KSRC)/arch/arm/mach-nano7/
	$(RBKMAKE) zImage

$(OUT)/rockbox-nano7.dtb: nano7.dts $(RBKOUT)/arch/arm/boot/zImage
	$(RBKOUT)/scripts/dtc/dtc -I dts -O dtb -o $@ nano7.dts

$(OUT)/rockbox-nano7.bin: $(OUT)/shim.bin $(RBKOUT)/arch/arm/boot/zImage $(OUT)/rockbox-nano7.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(RBKOUT)/arch/arm/boot/zImage $(OUT)/rockbox-nano7.dtb $@

# NanoEmu test (tests/rockbox_emu.py, a few minutes; needs ffmpeg with
# libmp3lame, numpy and Pillow). Screenshots in $(OUT)/rockbox-test/shots.
# First: the read-only check must fail when a wrapped function is missing.
rockbox-test: $(OUT)/rockbox-nano7.bin
	rm -rf $(OUT)/rockbox-test && mkdir -p $(OUT)/rockbox-test/neg
	cp $(RBSRC)/firmware/target/hosted/nano7/ro-guard.c $(OUT)/rockbox-test/neg/
	grep -v -x -e open -e __utime64 $(RBSRC)/firmware/target/hosted/nano7/ro-wrap.list \
	  > $(OUT)/rockbox-test/neg/ro-wrap.list
	! python3 rockbox/check_rockbox_ro.py $(RBBUILD) $(OUT)/rockbox-test/neg $(CROSS)nm 2>&1
	@echo "check_rockbox_ro fails without the open and __utime64 guards: PASS"
	rm -rf $(OUT)/rockbox-test/neg
	python3 tests/rockbox_emu.py $< $(QEMU) $(OUT)/rockbox-test
