# Bluetooth headphones: the userland (bt/build-userland.sh: D-Bus, BlueZ,
# bluez-alsa and their libraries, downloaded and checked at build time) and
# the two small helpers. Included by the Makefile.
BT_ROOT := $(OUT)/btroot
BT_DEPS := $(OUT)/bt.tar.xz bt/files.list bt/bt bt/dbus.conf \
           bt/main.conf bt/passwd bt/group

$(OUT)/bt-built: bt/build-userland.sh bt/sources.txt $(SYSROOT)/lib/libc.a
	bt/build-userland.sh $(OUT) $(DL) $(SYSROOT) $(CROSS)

$(OUT)/btpcm: bt/btpcm.c sound/nanosnd.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra -Isound -o $@ $< -lm
	$(CROSS)strip $@

$(OUT)/btaddr: bt/btaddr.c $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra -o $@ $<
	$(CROSS)strip $@

# with libdbus, built like the rest of the userland (int-sized enums)
$(OUT)/btscan: bt/btscan.c $(OUT)/bt-built
	$(OUT)/bttools/arm-linux-musleabi-gcc -O2 -Wall -Wextra -I$(BT_ROOT)/usr/include/dbus-1.0 \
	  -I$(BT_ROOT)/usr/lib/dbus-1.0/include -o $@ $< -ldbus-1
	$(CROSS)strip $@

# the programs, packed (bt unpacks them into RAM only while Bluetooth is
# on); a 4 MiB xz dictionary keeps unpacking light on the iPod's memory
BT_PROGS := $(BT_ROOT)/usr/bin/dbus-daemon $(BT_ROOT)/usr/bin/dbus-send \
            $(BT_ROOT)/usr/libexec/bluetooth/bluetoothd $(BT_ROOT)/usr/bin/bluealsa \
            $(BT_ROOT)/usr/bin/bluealsa-cli $(OUT)/btpcm $(OUT)/btaddr $(OUT)/btscan
$(OUT)/bt.tar.xz: $(OUT)/bt-built $(OUT)/btpcm $(OUT)/btaddr $(OUT)/btscan
	rm -rf $(OUT)/btpack && mkdir -p $(OUT)/btpack
	cp $(BT_PROGS) $(OUT)/btpack/
	tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -C $(OUT)/btpack -cf - . | \
	  xz --check=crc32 --lzma2=preset=9e,dict=4MiB > $@.tmp && mv $@.tmp $@

# the lines for initramfs.list
BT_LIST = sed "s|@BT@|$(CURDIR)/bt|g; s|@OUT@|$(OUT)|g; s|@ROOT@|$(BT_ROOT)|g" bt/files.list

# NanoEmu test (tests/bt_emu.py): Settings, scan, pair, sound and its
# ceiling, wired fallback, off, a stand-in patch file, and Rockbox playing to
# the headphones. Screenshots in $(OUT)/bt-test/shots.
bt-test: $(OUT)/linux-nano7.bin $(OUT)/rockbox-nano7.bin
	rm -rf $(OUT)/bt-test
	python3 tests/bt_emu.py $(OUT)/linux-nano7.bin $(QEMU) $(OUT)/bt-test $(OUT)/rockbox-nano7.bin

.PHONY: bt-test
