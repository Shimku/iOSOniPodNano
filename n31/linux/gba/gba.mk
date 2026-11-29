# Game Boy Advance (gba/): the emulator is gpSP (libretro's gpsp,
# GPL-2.0, with its ARM recompiler and its open-source BIOS, GPL-2.0) at a
# fixed commit, downloaded and checked at build time, with one small patch
# (gpsp-nano7.patch: how much of the game stays in memory, and the
# recompiler's instruction cache flush through Linux). Our front end
# (gba_nano7.c) and cache flush (gba_cache.c) make /bin/gba, the tile.
# Games go onto the iPod (Apps/Data/GBA/), never into Linux or git: our own
# check program (gba/check, built here) and CASCADE7 (MIT, the author's
# v1.0.0 release). Included by the Makefile.
GPSP_COMMIT := 5819380c2ffb0900219d700a382ee68c464ebb99
GPSP_URL    := https://github.com/libretro/gpsp/archive/$(GPSP_COMMIT).tar.gz
GPSP_SHA256 := 1dfc919966cd58ce1d8f2580041d9bffe2e313d9442260c713ed0286a048a733
GPSP_DIR    := $(OUT)/gpsp-$(GPSP_COMMIT)
C7_URL      := https://github.com/mick-schroeder/gba-cascade7/releases/download/v1.0.0/CASCADE7.gba
C7_SHA256   := 24311677e8c24cf1e34f854ec75d706f2f08c0798f4bd8a781a600e439dcf291
C7_COMMIT   := dc117086dfb643a5dd5778628a3832f054e4f406
# the program, the recompiler's caches (2.4 MB), the GBA's own memory and
# sound, in MB; measured peak in NanoEmu less the game, rounded up
# (tests/gba_emu.py prints the peak)
GBA_BASE_MB := 9

GPSP_C := main gba_memory savestate input sound cheats memmap serial gbp rfu serial_proto \
  libretro/libretro gba_cc_lut cpu_threaded \
  $(addprefix libretro/libretro-common/,compat/compat_posix_string compat/compat_strl \
  compat/fopen_utf8 encodings/encoding_utf file/file_path file/file_path_io streams/file_stream \
  string/stdstring time/rtime vfs/vfs_implementation)
GPSP_CC := cpu video
GPSP_S  := bios_data arm/arm_stub
# ARMv7 and VFPv4 like the iPod's CPU (soft-float calls, compatible with
# musl); the ARM recompiler, its caches in mmap'd memory, the small caches
GPSP_DEFS := -DHAVE_DYNAREC -DARM_ARCH -DMMAP_JIT_CACHE -DSMALL_TRANSLATION_CACHE -D__LIBRETRO__ \
  -DINLINE=inline -DHAVE_STRINGS_H -DHAVE_STDINT_H -DHAVE_INTTYPES_H -DFRONTEND_SUPPORTS_RGB565
GBA_CFLAGS := -O2 -mfloat-abi=softfp -mfpu=vfpv4-d16 -fno-short-enums -fno-strict-aliasing
GPSP_INC = -I$(abspath $(GPSP_DIR)) -I$(abspath $(GPSP_DIR))/libretro \
  -I$(abspath $(GPSP_DIR))/libretro/libretro-common/include

$(OUT)/.src-gpsp: gba/gpsp-nano7.patch
	$(call fetch,$(GPSP_URL),$(GPSP_SHA256),gpsp-$(GPSP_COMMIT).tar.gz)
	rm -rf $(GPSP_DIR) && tar -C $(OUT) -xzf $(DL)/gpsp-$(GPSP_COMMIT).tar.gz
	patch -d $(GPSP_DIR) -p1 < gba/gpsp-nano7.patch
	touch $@

# our check program for the GBA (a GBA ROM, built with the bare-metal GCC)
GBA_GAMES := $(OUT)/gba-games
$(GBA_GAMES)/nano7-check.gba: gba/check/check.c gba/check/crt0.S gba/check/check.ld gba/check/gbafix.py
	mkdir -p $(GBA_GAMES) $(OUT)/gba-check
	$(CROSS)gcc -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -ffreestanding -nostdlib -Wall -Wextra \
	  -T gba/check/check.ld -o $(OUT)/gba-check/check.elf gba/check/crt0.S gba/check/check.c -lgcc
	$(CROSS)objcopy -O binary $(OUT)/gba-check/check.elf $@.tmp
	python3 gba/check/gbafix.py $@.tmp && mv $@.tmp $@

# CASCADE7 (MIT): the author's release ROM, unchanged, with its licence
$(GBA_GAMES)/CASCADE7.gba:
	mkdir -p $(GBA_GAMES)
	$(call fetch,$(C7_URL),$(C7_SHA256))
	$(call fetch,https://raw.githubusercontent.com/mick-schroeder/gba-cascade7/$(C7_COMMIT)/LICENSE,cd2c36f78aaa2e2d9fb8ae44d46f6b77c6b27a7e9772b5a6715c116dd2b52894,CASCADE7-LICENSE.txt)
	$(call fetch,https://raw.githubusercontent.com/mick-schroeder/gba-cascade7/$(C7_COMMIT)/README.md,319ba0d183bde325dad36a33d8532628b6ffa204c39599357969f9f86943ef9d,CASCADE7-README.md)
	cp $(DL)/CASCADE7-LICENSE.txt $(DL)/CASCADE7-README.md $(GBA_GAMES)/
	cp $(DL)/CASCADE7.gba $@

gba-games: $(GBA_GAMES)/nano7-check.gba $(GBA_GAMES)/CASCADE7.gba

# size and CRC-32 of the two, for the tile's check
GBA_KNOWN = $(shell python3 -c "import sys,zlib;print(''.join('{\"%s\",%du,0x%08xu},' % (n.split('/')[-1], len(d), zlib.crc32(d)) for n in sys.argv[1:] for d in [open(n,'rb').read()]))" $(GBA_GAMES)/CASCADE7.gba $(GBA_GAMES)/nano7-check.gba)

$(OUT)/gba: gba/gba_nano7.c gba/gba_cache.c sound/nanosnd.h $(OUT)/.src-gpsp gba/gba.mk $(OUT)/font8x8.h \
            $(GBA_GAMES)/nano7-check.gba $(GBA_GAMES)/CASCADE7.gba tools/musl-c++ $(SYSROOT)/lib/libc.a
	rm -rf $(OUT)/gba-obj && mkdir -p $(OUT)/gba-obj
	cd $(OUT)/gba-obj && for f in $(GPSP_C); do SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) \
	  $(GBA_CFLAGS) $(GPSP_DEFS) $(GPSP_INC) -w -c $(abspath $(GPSP_DIR))/$$f.c -o $$(echo $$f | tr / _).o || exit 1; done
	cd $(OUT)/gba-obj && for f in $(GPSP_CC); do SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCXX) \
	  $(GBA_CFLAGS) $(GPSP_DEFS) $(GPSP_INC) -fno-exceptions -fno-rtti -w -c $(abspath $(GPSP_DIR))/$$f.cc -o $$f.o || exit 1; done
	cd $(OUT)/gba-obj && for f in $(GPSP_S); do SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) \
	  $(GBA_CFLAGS) $(GPSP_DEFS) $(GPSP_INC) -c $(abspath $(GPSP_DIR))/$$f.S -o $$(echo $$f | tr / _).o || exit 1; done
	cd $(OUT)/gba-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) $(GBA_CFLAGS) -Wall -Wextra \
	  -Wno-unused-parameter -DBASE_MB=$(GBA_BASE_MB) '-DKNOWN_GAMES=$(GBA_KNOWN)' $(GPSP_INC) \
	  -I$(abspath $(OUT)) -I$(CURDIR)/sound -c $(CURDIR)/gba/gba_nano7.c $(CURDIR)/gba/gba_cache.c
	cd $(OUT)/gba-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCXX) $(GBA_CFLAGS) \
	  -Wl,--gc-sections -Wl,--no-enum-size-warning -o $(abspath $@) *.o -lm
	$(CROSS)strip $@
	rm -rf $(OUT)/gba-obj

# NanoEmu test (tests/gba_emu.py): the checks, the pages, both games,
# controls, sound, saves, both memory levels, nothing written to the iPod
gba-test: $(OUT)/linux-nano7.bin gba-games
	rm -rf $(OUT)/gba-test
	python3 tests/gba_emu.py $(OUT)/linux-nano7.bin $(QEMU) $(GBA_GAMES) $(OUT)/gba-test

gba-speed: $(OUT)/linux-nano7.bin gba-games
	rm -rf $(OUT)/gba-speed
	python3 tests/gba_emu.py $(OUT)/linux-nano7.bin $(QEMU) $(GBA_GAMES) $(OUT)/gba-speed --speed

.PHONY: gba-games gba-test gba-speed
