# Quake (quake/): the engine is quakegeneric (GPL-2.0-or-later, id's
# WinQuake with the software renderer) at a fixed commit; snd_dma.c,
# snd_mix.c and snd_mem.c come from id Software's GPL Quake release (the
# quakegeneric tree has only a silent stub). Game data: LibreQuake
# 0.09-beta "lite" (art, models, sounds BSD-3-Clause; game code GPL-2.0),
# which goes onto the iPod (Apps/Data/Quake/LibreQuake/), not into Linux.
# Included by the Makefile.
QG_COMMIT   := 13052102577c629650cf07a46151a4b6e1b19c3c
QG_URL      := https://github.com/erysdren/quakegeneric/archive/$(QG_COMMIT).tar.gz
QG_SHA256   := dcd0c3a2405ce7ab869faaf97a9cdba4e9c01feb2f098ab7c79b2381418079a6
IDQ_COMMIT  := bf4ac424ce754894ac8f1dae6a3981954bc9852d
IDQ_URL     := https://github.com/id-Software/Quake/archive/$(IDQ_COMMIT).tar.gz
IDQ_SHA256  := fb98e8c99740123f3fac830c1387584ec1f684db8908cbf42b7187d06d399013
LQ_VER      := 0.09-beta
LQ_URL      := https://github.com/lavenderdotpet/LibreQuake/releases/download/v$(LQ_VER)/lite.zip
LQ_SHA256   := 428e736b2f01d953e09a08c60bee975bdc4a0ac2219e97fa095c8af41754da83
# sizes and CRC-32 of the two pak files in that zip (quake checks them on the iPod)
LQ_DEFS     := -DLQ_PAK0_SIZE=43948916u -DLQ_PAK0_CRC=0x8f16707du \
               -DLQ_PAK1_SIZE=5856792u -DLQ_PAK1_CRC=0x21f552e2u
QUAKE_HEAP_MB := 16

QG_DIR  := $(OUT)/quakegeneric-$(QG_COMMIT)/source
QG_SRC  := cd_null chase cl_demo cl_input cl_main cl_parse cl_tent cmd common console crc cvar \
  d_edge d_fill d_init d_modech d_part d_polyse d_scan d_sky d_sprite d_surf d_vars d_zpoint \
  draw host_cmd host in_null keys mathlib menu model net_loop net_main net_none net_vcr \
  nonintel pr_cmds pr_edict pr_exec r_aclip r_alias r_bsp r_draw r_edge r_efrag r_light \
  r_main r_misc r_part r_sky r_sprite r_surf r_vars sbar screen sv_main sv_move sv_phys \
  sv_user view wad world zone
IDQ_SND := snd_dma snd_mix snd_mem
# VFPv4 like the iPod's CPU (soft-float calls stay compatible with musl);
# the 1996 code needs -fcommon and no strict aliasing
# Quake reads its data files into C structs that hold enums (mdl_t synctype,
# frame and skin types): those must be 4 bytes, as on the PC (the bare-metal
# compiler makes them as small as they fit by default).
QUAKE_CFLAGS := -O2 -mfloat-abi=softfp -mfpu=vfpv4-d16 -fcommon -fno-strict-aliasing -fno-short-enums

$(OUT)/.src-quake:
	$(call fetch,$(QG_URL),$(QG_SHA256),quakegeneric-$(QG_COMMIT).tar.gz)
	$(call fetch,$(IDQ_URL),$(IDQ_SHA256),idquake-$(IDQ_COMMIT).tar.gz)
	rm -rf $(OUT)/quakegeneric-$(QG_COMMIT) $(OUT)/Quake-$(IDQ_COMMIT)
	tar -C $(OUT) -xzf $(DL)/quakegeneric-$(QG_COMMIT).tar.gz
	tar -C $(OUT) -xzf $(DL)/idquake-$(IDQ_COMMIT).tar.gz \
	  $(addprefix Quake-$(IDQ_COMMIT)/WinQuake/,$(addsuffix .c,$(IDQ_SND))) Quake-$(IDQ_COMMIT)/gnu.txt
	cp $(addprefix $(OUT)/Quake-$(IDQ_COMMIT)/WinQuake/,$(addsuffix .c,$(IDQ_SND))) $(QG_DIR)/
	cp $(OUT)/Quake-$(IDQ_COMMIT)/gnu.txt $(QG_DIR)/../COPYING-id.txt
	rm -rf $(OUT)/Quake-$(IDQ_COMMIT)
	touch $@

$(OUT)/quake: quake/quake_nano7.c quake/quake_sound.c sound/nanosnd.h $(OUT)/.src-quake quake/quake.mk \
              $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	rm -rf $(OUT)/quake-obj && mkdir -p $(OUT)/quake-obj
	cd $(OUT)/quake-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) $(QUAKE_CFLAGS) -w \
	  -I$(abspath $(QG_DIR)) -c $(addprefix $(abspath $(QG_DIR))/,$(addsuffix .c,$(QG_SRC) $(IDQ_SND)))
	cd $(OUT)/quake-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) $(QUAKE_CFLAGS) -Wall \
	  -Wno-unused-parameter $(LQ_DEFS) -DHEAP_MB=$(QUAKE_HEAP_MB) -I$(abspath $(QG_DIR)) \
	  -I$(abspath $(OUT)) -I$(CURDIR)/sound -c $(CURDIR)/quake/quake_nano7.c $(CURDIR)/quake/quake_sound.c
	cd $(OUT)/quake-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) $(QUAKE_CFLAGS) \
	  -Wl,--gc-sections -Wl,--no-enum-size-warning -o $(abspath $@) *.o -lm
	$(CROSS)strip $@
	rm -rf $(OUT)/quake-obj

# LibreQuake for the iPod (Apps/Data/Quake/LibreQuake/) and the tests
$(OUT)/librequake/pak0.pak:
	$(call fetch,$(LQ_URL),$(LQ_SHA256),librequake-$(LQ_VER)-lite.zip)
	rm -rf $(OUT)/librequake && mkdir -p $(OUT)/librequake
	cd $(OUT)/librequake && unzip -q $(DL)/librequake-$(LQ_VER)-lite.zip lite/id1/pak0.pak \
	  lite/id1/pak1.pak lite/id1/docs/COPYING lite/id1/docs/CREDITS \
	  lite/id1/docs/README-IMPORTANT-LICENCE-INFO lite/id1/docs/misc-docs/COPYING && \
	  mv lite/id1/pak0.pak lite/id1/pak1.pak . && \
	  mv lite/id1/docs/COPYING LibreQuake-COPYING.txt && \
	  mv lite/id1/docs/misc-docs/COPYING LibreQuake-progs-COPYING.txt && \
	  mv lite/id1/docs/CREDITS LibreQuake-CREDITS.txt && \
	  mv lite/id1/docs/README-IMPORTANT-LICENCE-INFO LibreQuake-LICENCE-INFO.txt && rm -rf lite
	python3 tools/check_paks.py $(OUT)/librequake $(LQ_DEFS)

librequake: $(OUT)/librequake/pak0.pak

# NanoEmu test (tests/quake_emu.py): data checks, low memory, the game at
# both memory levels (Bluetooth off and on), controls, sound, frames/s
quake-test: $(OUT)/linux-nano7.bin $(OUT)/librequake/pak0.pak
	rm -rf $(OUT)/quake-test
	python3 tests/quake_emu.py $(OUT)/linux-nano7.bin $(QEMU) $(OUT)/librequake $(OUT)/quake-test

quake-speed: $(OUT)/linux-nano7.bin $(OUT)/librequake/pak0.pak
	rm -rf $(OUT)/quake-speed
	python3 tests/quake_emu.py $(OUT)/linux-nano7.bin $(QEMU) $(OUT)/librequake $(OUT)/quake-speed --speed

.PHONY: librequake quake-test quake-speed
