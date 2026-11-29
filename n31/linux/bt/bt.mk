# Bluetooth headphones: the userland (bt/build-userland.sh: D-Bus, BlueZ,
# bluez-alsa and their libraries, downloaded and checked at build time) and
# the two small helpers. Included by the Makefile.
BT_ROOT := $(OUT)/btroot
BT_DEPS := $(OUT)/bt-built $(OUT)/btpcm $(OUT)/btaddr $(OUT)/btscan bt/files.list bt/bt bt/dbus.conf \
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

# the lines for initramfs.list
BT_LIST = sed "s|@BT@|$(CURDIR)/bt|g; s|@OUT@|$(OUT)|g; s|@ROOT@|$(BT_ROOT)|g" bt/files.list
