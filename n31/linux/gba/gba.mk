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

# the licences that come with CASCADE7's ROM: Butano's folder of licences
# (Butano and the libraries it builds in) at the commit the game's v1.0.0
# uses, and devkitARM's gba_crt0.s (MPL-2.0: its source goes along)
BUTANO_COMMIT := de469011518b37d49596eba9f82b9e266e2af34f
BUTANO_LICS := aas:109d43edf5d0d9509551cd868a6fcf14f4d5b2c82b30fdc66e6eb5b103cb0337 \
  agbabi:69af4357386e65323ddf6bb4ff86ba168de4d5ce93d5f394907e3d3c6b730571 \
  butano:778e09f3efa10c25037a5cd3e50db24a0f795239dce439266d0234cedf9225d9 \
  ctti:72015954904033feb7328880526a9867540ed51d48a7ad62fa945937bb3ead14 \
  cult-of-gba-bios:761675b95595be4c2e452876a9c414479da22089f7ccf5a6613ca40a1c80675d \
  devkitarm-crt0:31c0667e652780dc0074a195609002673f0b7916de9ea967fbe96e6538d9f0ea \
  etl:f5d8677a49bf7e19e3569e54069483a85e9c5e87439f128e4663f871547c1481 \
  gba-link-connection:2166bd46abc219d18cd53e308734e25ca97e88744baf4e168e5be68472b8aa32 \
  gba-modern:4a1060a6bdc81e7aa4691e611ca7f6420f3cd6048185c828863b3f941f41c5f9 \
  gbt-player:3706132fade367731aac3e2cf195bfc5bffcb1ef07a8599f717bbf561bad45d6 \
  libtonc:225e35cf24750edda27c5dcbb06db4d8aa119c99e1972e5c3a51b128c3515fcf \
  lineclipping-julia:adb4a7d04bd00dde6fcdfa4c377920b69560eef8d1dd6997eb46074f7a88b256 \
  maxmod:b3c68af737a0bfc1cafd13b617323c0212e8def5b86ff2c02d07c07f4cbfc2a4 \
  posprintf:c5001f7d7af935ab64e20c4cd2b54e8560d4c72c7f571104fc25739fdcc37ef2 \
  ugba:0f73dc158b31e268e6bb3024547ec50a072dbf7a2c30fbf5cc96187ab3e42e4b \
  wonderful-toolchain-crt0:d9a543857f9db6d426f4b93d28ce40c49b0fb6d99528380c5e3d8b8f296cf8ed
CRTLS_COMMIT := 1c0c10257c44bbb5a433453bb6bba91582825492
GBA_LICS := $(OUT)/gba-licences
$(GBA_LICS)/.done: gba/gba.mk
	rm -rf $(GBA_LICS) && mkdir -p $(GBA_LICS)/butano
	mkdir -p $(DL)
	for l in $(BUTANO_LICS); do n=$${l%%:*}; h=$${l#*:}; f=$(DL)/butano-$$n.txt; \
	  [ -f $$f ] || curl -fL --retry 3 -o $$f.part https://raw.githubusercontent.com/GValiente/butano/$(BUTANO_COMMIT)/licenses/$$n.txt && \
	  { [ -f $$f ] || mv $$f.part $$f; } && echo "$$h  $$f" | sha256sum -c - && cp $$f $(GBA_LICS)/butano/$$n.txt || exit 1; done
	$(call fetch,https://raw.githubusercontent.com/devkitPro/devkitarm-crtls/$(CRTLS_COMMIT)/gba_crt0.s,cb913c24f8e2e183bae7e953ba6e0cedae1337de2b8775b7ff9ab213455fd8cd,devkitarm-gba_crt0.s)
	$(call fetch,https://www.mozilla.org/media/MPL/2.0/index.txt,3f3d9e0024b1921b067d6f7f88deb4a60cbe7a78e76c64e3f1d7fc3b779b9d04,MPL-2.0.txt)
	cp $(DL)/devkitarm-gba_crt0.s $(GBA_LICS)/gba_crt0.s
	cp $(DL)/MPL-2.0.txt $(GBA_LICS)/MPL-2.0.txt
	cp $(GPSP_DIR)/COPYING $(GBA_LICS)/gpSP-COPYING-GPL-2.0.txt
	cp $(GPSP_DIR)/bios/README.md $(GBA_LICS)/gpSP-open-BIOS-README.md
	touch $@
$(GBA_LICS)/.done: $(OUT)/.src-gpsp

# The GBA as one optional extra folder (kit/gba-README.txt): this
# linux.bin, the two games and every licence. EXTRAS_ALL is the extras-all
# folder (its licences come along).
GBA_EXTRA ?= $(OUT)/gba-extra
gba-extra: $(OUT)/linux-nano7.bin gba-games $(GBA_LICS)/.done
	test -n "$(EXTRAS_ALL)" || { echo "EXTRAS_ALL=the extras-all folder"; exit 1; }
	sh kit/make-gba-extra.sh $(EXTRAS_ALL) $< $(GBA_GAMES) $(GBA_LICS) $(GBA_EXTRA)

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

.PHONY: gba-games gba-test gba-speed gba-extra
