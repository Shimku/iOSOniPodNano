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
# Tiny 2.1 (WollyMonjac/Tiny-2.1, MIT). The weight file is not in git: it is
# downloaded at build time from a fixed commit and checked, like the other
# models; TINY21_BIN can point at a local copy whose SHA-256 matches.
TINY21_URL    := https://raw.githubusercontent.com/WollyMonjac/Tiny-2.1/49348445661ffc9106f243afb4eafe499a51e286/dos/TINY.BIN
TINY21_BIN    ?= $(DL)/tiny21/TINY.BIN
TINY21_SHA256 := 4b603237070ad9084433537bf8d6c7470d0fc583e6a4f1f03c00cd17264e7095

# Doom: doomgeneric (GPL-2.0) at a fixed commit, and the Freedoom 0.13.0
# release (BSD-3-Clause; the WAD goes onto the iPod, not into Linux)
DOOMGEN_COMMIT := e257a09527062bfb986b6e5e0780839b6cbd5b71
DOOMGEN_URL    := https://github.com/ozkl/doomgeneric/archive/$(DOOMGEN_COMMIT).tar.gz
DOOMGEN_SHA256 := 26f8f60daa6c6e4d3c01e5eac9fb700d592dede803d13ac848154ff356b2a2e7
FREEDOOM_VER   := 0.13.0
FREEDOOM_URL   := https://github.com/freedoom/freedoom/releases/download/v$(FREEDOOM_VER)/freedoom-$(FREEDOOM_VER).zip
FREEDOOM_SHA256 := 3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59
# sizes and CRC-32 of the two WADs in that zip (doom checks the file on the iPod)
FREEDOOM_DEFS  := -DFREEDOOM1_SIZE=28795076u -DFREEDOOM1_CRC=0x5b55e156u \
                  -DFREEDOOM2_SIZE=28787748u -DFREEDOOM2_CRC=0x68a76eb5u
# Sound: minimp3 (CC0) for play, and from Chocolate Doom 3.1.1 (GPL-2.0) the
# OPL music player, MIDI reader and the Nuked OPL3 emulator for Doom's music
MINIMP3_COMMIT := 48e3a085f0e1a99446b34614e1e7f17f09dc2e82
MINIMP3_URL    := https://raw.githubusercontent.com/lieff/minimp3/$(MINIMP3_COMMIT)/minimp3.h
MINIMP3_SHA256 := eb4b44812cfe77a358aa1820462cc877473a8d97206009ebecd18b60a123875a
# Music: AAC in M4A files. minimp4 (CC0) reads the MP4 container, FAAD2
# (GPL-2.0-or-later) decodes the AAC; zlib (zlib licence) unpacks the iPod's
# compressed iTunesCDB. fdk-aac is not used (its licence is not a free one).
MINIMP4_COMMIT := 741a704744895416258daef4a789965c528130c2
MINIMP4_URL    := https://raw.githubusercontent.com/lieff/minimp4/$(MINIMP4_COMMIT)/minimp4.h
MINIMP4_SHA256 := 3af7a268623aa1ba87a3e78d596aaf05bbdbec5cd5fe37c5ef67e2629691e494
FAAD2_VER      := 2.11.4
FAAD2_URL      := https://github.com/knik0/faad2/archive/refs/tags/$(FAAD2_VER).tar.gz
FAAD2_SHA256   := ee479ccbae4a8387ab696e6f21a481bd83fe3881471cafa81b4ae59d7d3aed43
ZLIB_VER       := 1.3.1
ZLIB_URL       := https://github.com/madler/zlib/releases/download/v$(ZLIB_VER)/zlib-$(ZLIB_VER).tar.gz
ZLIB_SHA256    := 9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23
CHOCO_VER      := 3.1.1
CHOCO_URL      := https://github.com/chocolate-doom/chocolate-doom/archive/refs/tags/chocolate-doom-$(CHOCO_VER).tar.gz
CHOCO_SHA256   := 1edcc41254bdc194beb0d33e267fae306556c4d24110a1d3d3f865717f25da23
CHOCO_DIR      := $(OUT)/chocolate-doom-chocolate-doom-$(CHOCO_VER)
DOOMGEN_DIR    := $(OUT)/doomgeneric-$(DOOMGEN_COMMIT)/doomgeneric
DOOMGEN_SRC    := dummy am_map doomdef doomstat dstrings d_event d_items d_iwad d_loop \
  d_main d_mode d_net f_finale f_wipe g_game hu_lib hu_stuff info i_cdmus i_endoom \
  i_joystick i_scale i_sound i_system i_timer memio m_argv m_bbox m_cheat m_config \
  m_controls m_fixed m_menu m_misc m_random p_ceilng p_doors p_enemy p_floor p_inter \
  p_lights p_map p_maputl p_mobj p_plats p_pspr p_saveg p_setup p_sight p_spec \
  p_switch p_telept p_tick p_user r_bsp r_data r_draw r_main r_plane r_segs r_sky \
  r_things sha1 sounds statdump st_lib st_stuff s_sound tables v_video wi_stuff \
  w_checksum w_file w_main w_wad z_zone w_file_stdc i_input i_video doomgeneric mus2mid

KSRC    := $(OUT)/linux-$(LINUX_VER)
TOUCH   := $(ROOT)/xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform
KOUT    := $(OUT)/kernel
# A fixed build time and number, so the same sources give the same
# linux.bin byte for byte (it is in `uname -v` and the initramfs dates).
BUILD_TIME ?= 2026-11-29T00:00:00Z
BBSRC   := $(OUT)/busybox-$(BUSYBOX_VER)
MUSLSRC := $(OUT)/musl-$(MUSL_VER)
SYSROOT := $(OUT)/sysroot
KMAKE   := $(MAKE) -C $(KSRC) O=$(KOUT) ARCH=arm CROSS_COMPILE=$(CROSS) -j$(JOBS) \
           KBUILD_BUILD_USER=nano7 KBUILD_BUILD_HOST=linux-handoff \
           KBUILD_BUILD_VERSION=1 KBUILD_BUILD_TIMESTAMP=$(BUILD_TIME)
UCC     := $(CURDIR)/tools/musl-cc

# ---- building on macOS ----
# The kernel's host programs need Linux headers macOS lacks: <elf.h> (musl's
# own copy, MIT, from the musl source this build downloads anyway),
# <byteswap.h> and two Linux-only names (tools/macos), and macOS's uuid_t
# kept out of modpost's way. Also needed there (Homebrew): GNU make 4 (gmake)
# and GNU sed and install first on PATH (gnu-sed, coreutils), and meson for
# the Bluetooth userland's glib. On Linux none of this applies.
ifeq ($(shell uname -s),Darwin)
HOSTINC := $(OUT)/hostinc
HOST_PREREQ := $(HOSTINC)/elf.h
export HOSTCFLAGS := -I$(HOSTINC) -I$(CURDIR)/tools/macos -include $(CURDIR)/tools/macos/darwin-host.h \
                     -D_UUID_T -D__GETHOSTUUID_H
$(HOSTINC)/elf.h: $(OUT)/.src-musl
	mkdir -p $(HOSTINC)
	cp $(MUSLSRC)/include/elf.h $@
endif

all: $(OUT)/linux-nano7.bin

$(shell mkdir -p $(OUT))

# ---- downloads (checked) ----
# $(call fetch,URL,SHA256[,local name])
define fetch
	@mkdir -p $(DL)
	@[ -f $(DL)/$(or $(3),$(notdir $(1))) ] || curl -fL --retry 3 -o $(DL)/$(or $(3),$(notdir $(1))).part $(1)
	@[ -f $(DL)/$(or $(3),$(notdir $(1))) ] || mv $(DL)/$(or $(3),$(notdir $(1))).part $(DL)/$(or $(3),$(notdir $(1)))
	echo "$(2)  $(DL)/$(or $(3),$(notdir $(1)))" | sha256sum -c -
endef

$(OUT)/.src-linux: kernel/0001-arm-add-mach-nano7.patch kernel/0002-usb-dwc2-s5l8740-params.patch \
  kernel/0003-bluetooth-btbcm-features-optional.patch $(HOST_PREREQ)
	$(call fetch,$(LINUX_URL),$(LINUX_SHA256))
	rm -rf $(KSRC) && tar -C $(OUT) -xf $(DL)/linux-$(LINUX_VER).tar.xz
	cp -r kernel/arch $(KSRC)/
	cp $(TOUCH)/n31_touch_transport.c $(TOUCH)/IOS7LeoTouchTransport.h $(KSRC)/arch/arm/mach-nano7/
	patch -d $(KSRC) -p1 < kernel/0001-arm-add-mach-nano7.patch
	patch -d $(KSRC) -p1 < kernel/0002-usb-dwc2-s5l8740-params.patch
	patch -d $(KSRC) -p1 < kernel/0003-bluetooth-btbcm-features-optional.patch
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

# llm: Tiny LLM with a prompt (the Chat tile). Its engine is nano7kit's
# tllm.c with initramfs/tllm-emb4.patch, which adds model files whose
# embedding table is in 4 bits (tools/emb4.py makes them).
# initramfs/tllm-q4stream.patch adds up to 12 layers, model files with
# every matrix in 4 bits (tools/q4all.py) and layers streamed from flash.
$(OUT)/tinyllm-emb4/tllm.c: $(OUT)/.src-tinyllm initramfs/tllm-emb4.patch initramfs/tllm-fast.patch initramfs/tllm-q4stream.patch
	rm -rf $(OUT)/tinyllm-emb4 && mkdir -p $(OUT)/tinyllm-emb4
	cp $(TLLM_DIR)/tllm.c $(TLLM_DIR)/tllm.h $(OUT)/tinyllm-emb4/
	patch -s -p1 -d $(OUT)/tinyllm-emb4 < initramfs/tllm-emb4.patch
	patch -s -p1 -d $(OUT)/tinyllm-emb4 < initramfs/tllm-fast.patch
	patch -s -p1 -d $(OUT)/tinyllm-emb4 < initramfs/tllm-q4stream.patch

# The engine three times, picked at run time from the CPU's features (the
# kernel's HWCAP): plain (soft float, ARMv6 SIMD), vfp (VFPv4 for the float
# parts) and neon (NEON for the integer dot products). The float code is
# built with -ffp-contract=off (no fused multiply-add), so all three give
# the same results bit for bit (llm -k checks this).
TLLM_RENAME = -Dtllm_open_split=tllm_$(1)_open_split -Dtllm_begin=tllm_$(1)_begin \
  -Dtllm_step=tllm_$(1)_step -Dtllm_open=tllm_$(1)_open -Dtllm_check=tllm_$(1)_check \
  -Dtllm_arena_bytes=tllm_$(1)_arena_bytes -Dtllm_crc32=tllm_$(1)_crc32 \
  -Dtllm_open_stream=tllm_$(1)_open_stream -Dtllm_layer_span=tllm_$(1)_layer_span
TLLM_FLAGS_plain :=
TLLM_FLAGS_vfp   := -mfloat-abi=softfp -mfpu=vfpv4-d16
TLLM_FLAGS_neon  := -mfloat-abi=softfp -mfpu=neon-vfpv4
$(OUT)/tllm-%.o: $(OUT)/tinyllm-emb4/tllm.c $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -c -O2 -ffp-contract=off -Wall -Wextra $(TLLM_FLAGS_$*) \
	  $(if $(filter plain,$*),,$(call TLLM_RENAME,$*)) -I$(OUT)/tinyllm-emb4 -o $@ $<

$(DL)/tiny21/TINY.BIN:
	mkdir -p $(DL)/tiny21
	curl -fsSL --retry 3 -o $@.part $(TINY21_URL) && mv $@.part $@

$(OUT)/TINY.BIN: $(TINY21_BIN)
	echo "$(TINY21_SHA256)  $(TINY21_BIN)" | sha256sum -c -
	cp -f $(TINY21_BIN) $@

# TinyTalk 2 with the CPU's VFP for its float parts (as tllm-vfp.o; same
# results, -ffp-contract=off). Built soft float, every multiply-add of its
# 8-bit weights by float inputs was a library call: on the iPod (2 Dec) a
# short reply took 75 s, its first letter 33 s. llm only opens TinyTalk 2
# when the kernel reports VFPv4 (HWCAP), so a CPU without it never runs this.
$(OUT)/tinytalk-vfp.o: initramfs/tinytalk.c initramfs/tinytalk.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -c -O2 -ffp-contract=off -Wall -Wextra $(TLLM_FLAGS_vfp) -Iinitramfs -o $@ $<

$(OUT)/llm: initramfs/llm.c initramfs/tiny21.c initramfs/tiny21.h initramfs/tinytalk.h initramfs/ui.h $(OUT)/tinytalk-vfp.o $(OUT)/tllm-plain.o $(OUT)/tllm-vfp.o $(OUT)/tllm-neon.o $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra -I$(OUT)/tinyllm-emb4 -I$(OUT) -Iinitramfs -o $@ $< initramfs/tiny21.c \
	  $(OUT)/tinytalk-vfp.o $(OUT)/tllm-plain.o $(OUT)/tllm-vfp.o $(OUT)/tllm-neon.o -lm
	$(CROSS)strip $@

# ---- Doom (doomgeneric + doom/doom_nano7.c) ----
$(OUT)/.src-doomgeneric:
	$(call fetch,$(DOOMGEN_URL),$(DOOMGEN_SHA256))
	rm -rf $(OUT)/doomgeneric-$(DOOMGEN_COMMIT)
	tar -C $(OUT) -xzf $(DL)/$(DOOMGEN_COMMIT).tar.gz
	touch $@

# Doom's music: the OPL player, MIDI reader and Nuked OPL3 from Chocolate Doom
CHOCO_FILES := src/i_oplmusic.c src/midifile.c src/midifile.h opl/opl.h opl/opl3.c \
               opl/opl3.h opl/opl_queue.c opl/opl_queue.h COPYING.md
$(OUT)/.src-choco:
	$(call fetch,$(CHOCO_URL),$(CHOCO_SHA256))
	rm -rf $(OUT)/choco $(CHOCO_DIR) && mkdir -p $(OUT)/choco
	tar -C $(OUT) -xzf $(DL)/chocolate-doom-$(CHOCO_VER).tar.gz \
	  $(addprefix chocolate-doom-chocolate-doom-$(CHOCO_VER)/,$(CHOCO_FILES))
	cp $(addprefix $(CHOCO_DIR)/,$(CHOCO_FILES)) $(OUT)/choco/
	rm -rf $(CHOCO_DIR)
	touch $@

DOOM_SND := i_oplmusic midifile opl3 opl_queue
$(OUT)/doom: doom/doom_nano7.c doom/doom_sound.c doom/choc_compat.h sound/nanosnd.h \
             $(OUT)/.src-doomgeneric $(OUT)/.src-choco $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	rm -rf $(OUT)/doom-obj && mkdir -p $(OUT)/doom-obj/stub
	: > $(OUT)/doom-obj/stub/SDL_mixer.h   # i_sound.c includes it when sound is on
	cd $(OUT)/doom-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) -O2 -w \
	  -DNORMALUNIX -DLINUX -D_DEFAULT_SOURCE -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 \
	  -DFEATURE_SOUND -Istub \
	  -ffunction-sections -fdata-sections -c $(addprefix $(abspath $(DOOMGEN_DIR))/,$(addsuffix .c,$(DOOMGEN_SRC)))
	cd $(OUT)/doom-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) -O2 -w \
	  -DFEATURE_SOUND -include $(CURDIR)/doom/choc_compat.h -I$(abspath $(DOOMGEN_DIR)) \
	  -ffunction-sections -fdata-sections -c $(addprefix $(abspath $(OUT))/choco/,$(addsuffix .c,$(DOOM_SND)))
	cd $(OUT)/doom-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra \
	  -Wno-unused-parameter -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 $(FREEDOOM_DEFS) \
	  -I$(abspath $(DOOMGEN_DIR)) -I$(abspath $(OUT)) -c $(CURDIR)/doom/doom_nano7.c
	cd $(OUT)/doom-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra \
	  -Wno-unused-parameter -Wno-unused-function -DFEATURE_SOUND -I$(abspath $(DOOMGEN_DIR)) \
	  -I$(abspath $(OUT))/choco -I$(CURDIR)/sound -c $(CURDIR)/doom/doom_sound.c
	cd $(OUT)/doom-obj && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(UCC) -Wl,--gc-sections \
	  -o $(abspath $@) $(addsuffix .o,$(DOOMGEN_SRC) $(DOOM_SND)) doom_nano7.o doom_sound.o -lm
	$(CROSS)strip $@
	rm -rf $(OUT)/doom-obj

# ---- sound: play (and vol) ----
$(OUT)/.src-minimp3:
	$(call fetch,$(MINIMP3_URL),$(MINIMP3_SHA256))
	mkdir -p $(OUT)/minimp3 && cp $(DL)/minimp3.h $(OUT)/minimp3/
	touch $@

$(OUT)/.src-minimp4:
	$(call fetch,$(MINIMP4_URL),$(MINIMP4_SHA256))
	mkdir -p $(OUT)/minimp4 && cp $(DL)/minimp4.h $(OUT)/minimp4/
	touch $@

# FAAD2: only the library (libfaad) is built, fixed point, as one archive
FAAD2_DEFS := -DHAVE_INTTYPES_H=1 -DHAVE_MEMCPY=1 -DHAVE_STRING_H=1 -DHAVE_STRINGS_H=1 \
  -DHAVE_SYS_STAT_H=1 -DHAVE_SYS_TYPES_H=1 -DHAVE_LRINTF=1 -DPACKAGE_VERSION='"$(FAAD2_VER)"' -DFIXED_POINT
$(OUT)/faad2/libfaad.a: $(SYSROOT)/lib/libc.a
	$(call fetch,$(FAAD2_URL),$(FAAD2_SHA256),faad2-$(FAAD2_VER).tar.gz)
	rm -rf $(OUT)/faad2 $(OUT)/faad2-$(FAAD2_VER) && mkdir -p $(OUT)/faad2/obj
	tar -C $(OUT) -xzf $(DL)/faad2-$(FAAD2_VER).tar.gz faad2-$(FAAD2_VER)/libfaad \
	  faad2-$(FAAD2_VER)/include faad2-$(FAAD2_VER)/COPYING faad2-$(FAAD2_VER)/README
	mv $(OUT)/faad2-$(FAAD2_VER) $(OUT)/faad2/src
	for c in $(OUT)/faad2/src/libfaad/*.c; do \
	  SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -w $(FAAD2_DEFS) -I$(OUT)/faad2/src/include \
	    -I$(OUT)/faad2/src/libfaad -c $$c -o $(OUT)/faad2/obj/$$(basename $$c .c).o || exit 1; done
	$(CROSS)ar rcs $@ $(OUT)/faad2/obj/*.o

# zlib: only what inflate needs
ZLIB_FILES := adler32.c crc32.c crc32.h inffast.c inffast.h inffixed.h inflate.c inflate.h \
  inftrees.c inftrees.h zutil.c zutil.h gzguts.h zlib.h zconf.h LICENSE
$(OUT)/zlib/libz.a: $(SYSROOT)/lib/libc.a
	$(call fetch,$(ZLIB_URL),$(ZLIB_SHA256))
	rm -rf $(OUT)/zlib $(OUT)/zlib-$(ZLIB_VER) && mkdir -p $(OUT)/zlib
	tar -C $(OUT) -xzf $(DL)/zlib-$(ZLIB_VER).tar.gz $(addprefix zlib-$(ZLIB_VER)/,$(ZLIB_FILES))
	mv $(OUT)/zlib-$(ZLIB_VER) $(OUT)/zlib/src
	cd $(OUT)/zlib && for c in src/*.c; do \
	  SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -w -c $$c -o $$(basename $$c .c).o || exit 1; done
	$(CROSS)ar rcs $@ $(OUT)/zlib/*.o

DEC_DEPS := sound/decode.c sound/decode.h sound/mp4.c $(OUT)/.src-minimp3 $(OUT)/.src-minimp4 $(OUT)/faad2/libfaad.a
DEC_INC  := -I$(OUT)/minimp3 -I$(OUT)/minimp4 -I$(OUT)/faad2/src/include -Isound

$(OUT)/play: sound/play.c sound/nanosnd.h $(DEC_DEPS) $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra $(DEC_INC) -o $@ $< sound/decode.c sound/mp4.c $(OUT)/faad2/libfaad.a -lm
	$(CROSS)strip $@

# the Music app: the iPod's own library (read-only) and playback
$(OUT)/music: sound/music.c sound/itdb.c sound/itdb.h initramfs/ui.h sound/nanosnd.h $(DEC_DEPS) \
              $(OUT)/zlib/libz.a $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra $(DEC_INC) -I$(OUT)/zlib/src -I$(OUT) -Iinitramfs \
	  -o $@ $< sound/itdb.c sound/decode.c sound/mp4.c $(OUT)/faad2/libfaad.a $(OUT)/zlib/libz.a -lm
	$(CROSS)strip $@

# the Freedoom WADs, for the iPod (Apps/Data/Doom/) and the tests
$(OUT)/freedoom/freedoom1.wad:
	$(call fetch,$(FREEDOOM_URL),$(FREEDOOM_SHA256))
	rm -rf $(OUT)/freedoom && mkdir -p $(OUT)/freedoom
	cd $(OUT)/freedoom && unzip -qj $(DL)/freedoom-$(FREEDOOM_VER).zip \
	  freedoom-$(FREEDOOM_VER)/freedoom1.wad freedoom-$(FREEDOOM_VER)/freedoom2.wad \
	  freedoom-$(FREEDOOM_VER)/COPYING.txt freedoom-$(FREEDOOM_VER)/CREDITS.txt
	python3 tools/check_freedoom.py $(OUT)/freedoom

freedoom: $(OUT)/freedoom/freedoom1.wad

# the kernel's 8x8 font (GPL-2.0), for term
$(OUT)/font8x8.h: $(OUT)/.src-linux
	python3 tools/font2h.py $(KSRC)/lib/fonts/font_8x8.c > $@

$(OUT)/term: initramfs/term.c $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -I$(OUT) -o $@ $<

# the Settings tile (the USB serial console switch)
$(OUT)/settings: initramfs/settings.c initramfs/ui.h $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra -I$(OUT) -o $@ $<

# the home screen
$(OUT)/launcher: initramfs/launcher.c initramfs/ui.h sound/nanosnd.h $(OUT)/font8x8.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra -I$(OUT) -Isound -o $@ $<
	$(CROSS)strip $@

include bt/bt.mk
include quake/quake.mk
include scummvm/scummvm.mk
include gba/gba.mk
include android/android.mk
include sailfish/sailfish.mk
include os/os.mk

$(OUT)/initramfs.list: initramfs/files.list initramfs/init $(BBSRC)/busybox $(OUT)/paint $(OUT)/term $(OUT)/story $(OUT)/doom $(OUT)/quake $(OUT)/play $(OUT)/launcher $(OUT)/music $(OUT)/llm $(TLLM_DIR)/model-260K.bin $(OUT)/TINY.BIN \
  $(OUT)/settings initramfs/usbserial initramfs/usbconsole initramfs/nano-shot $(BT_DEPS) $(SVM_DEPS) $(OUT)/gba.xz $(OUT)/quake.xz initramfs/xzrun
	sed "s#@SETTINGS@#$(OUT)/settings#; s#@USBSERIAL@#$(CURDIR)/initramfs/usbserial#; s#@USBCONSOLE@#$(CURDIR)/initramfs/usbconsole#; s#@NANOSHOT@#$(CURDIR)/initramfs/nano-shot#; s#@LLM@#$(OUT)/llm#; s#@LAUNCHER@#$(OUT)/launcher#; s#@MUSIC@#$(OUT)/music#; s#@PLAY@#$(OUT)/play#; s#@BUSYBOX@#$(BBSRC)/busybox#; s#@INIT@#$(CURDIR)/initramfs/init#; s#@PAINT@#$(OUT)/paint#; s#@TERM@#$(OUT)/term#; s#@STORY@#$(OUT)/story#; s#@DOOM@#$(OUT)/doom#; s#@XZRUN@#$(CURDIR)/initramfs/xzrun#; s#@QUAKEXZ@#$(OUT)/quake.xz#; s#@GBAXZ@#$(OUT)/gba.xz#; s#@MODEL@#$(TLLM_DIR)/model-260K.bin#; s#@TINY21@#$(OUT)/TINY.BIN#" initramfs/files.list > $@
	$(BT_LIST) >> $@
	$(SVM_LIST) >> $@

# Quake and the GBA are kept packed in the RAM disk and unpacked into RAM
# only while they run (initramfs/xzrun), so they leave Chat's memory alone
$(OUT)/%.xz: $(OUT)/%
	xz --check=crc32 --lzma2=preset=9e,dict=1MiB -c $< > $@.tmp && mv $@.tmp $@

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
	python3 tools/check_usb_gadget.py $(KOUT)/.config

$(OUT)/nano7.dtb: nano7.dts $(KOUT)/arch/arm/boot/zImage
	$(KOUT)/scripts/dtc/dtc -I dts -O dtb -o $@ nano7.dts

$(OUT)/shim.bin: shim.S shim.c shim.ld pack_linux.py
	$(CROSS)gcc -mcpu=cortex-a5 -marm -mfloat-abi=soft -Os -ffreestanding -nostdlib -Wall \
	  -DDTB_PA=0x09f00000 -DZIMAGE_PA=0x09001000 -DSHIM_STACK=0x0bdfc000 \
	  -T shim.ld -o $(OUT)/shim.elf shim.S shim.c $$($(CROSS)gcc -mcpu=cortex-a5 -mfloat-abi=soft -print-libgcc-file-name)
	$(CROSS)objcopy -O binary $(OUT)/shim.elf $@

$(OUT)/linux-nano7.bin: $(OUT)/shim.bin $(KOUT)/arch/arm/boot/zImage $(OUT)/nano7.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(KOUT)/arch/arm/boot/zImage $(OUT)/nano7.dtb $@

# 58 MB level (Bluetooth on: 4 MB less memory). Test only; the kit ships the 62 MB bundle.
$(OUT)/nano7-bt.dts: nano7.dts
	sed 's#reg = <0x08000000 0x03e00000>#reg = <0x08000000 0x03a00000>#' nano7.dts > $@
$(OUT)/nano7-bt.dtb: $(OUT)/nano7-bt.dts $(KOUT)/arch/arm/boot/zImage
	$(KOUT)/scripts/dtc/dtc -I dts -O dtb -o $@ $(OUT)/nano7-bt.dts
$(OUT)/linux-nano7-bt.bin: $(OUT)/shim.bin $(KOUT)/arch/arm/boot/zImage $(OUT)/nano7-bt.dtb pack_linux.py
	python3 pack_linux.py $(OUT)/shim.bin $(KOUT)/arch/arm/boot/zImage $(OUT)/nano7-bt.dtb $@

# Tiny 2.1 Chat (tests/tiny21_emu.py). --speed: -icount instructions per letter.
tiny21-test: $(OUT)/linux-nano7.bin $(OUT)/linux-nano7-bt.bin
	rm -rf $(OUT)/tiny21-test
	python3 tests/tiny21_emu.py $(OUT)/linux-nano7.bin $(OUT)/linux-nano7-bt.bin $(QEMU) $(OUT)/tiny21-test $(TLLM_MODELS)

tiny21-speed: $(OUT)/linux-nano7.bin
	rm -rf $(OUT)/tiny21-speed
	python3 tests/tiny21_emu.py $(OUT)/linux-nano7.bin $(OUT)/linux-nano7.bin $(QEMU) $(OUT)/tiny21-speed $(TLLM_MODELS) --speed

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

# Doom in NanoEmu with the Freedoom WAD on the emulated iPod (a few minutes;
# screenshots in $(OUT)/doom-test/shots)
doom-test: $(OUT)/linux-nano7.bin $(OUT)/freedoom/freedoom1.wad
	rm -rf $(OUT)/doom-test
	python3 tests/doom_emu.py $< $(QEMU) $(OUT)/freedoom $(OUT)/doom-test

# headphone output, play/vol and Doom's sound in NanoEmu (needs ffmpeg with
# libmp3lame for the MP3 test file, and numpy; a few minutes). The capture
# of everything sent to I2S0 is kept in $(OUT)/sound-test/audio.wav
sound-test: $(OUT)/linux-nano7.bin $(OUT)/freedoom/freedoom1.wad
	rm -rf $(OUT)/sound-test
	python3 tests/sound_emu.py $< $(QEMU) $(OUT)/freedoom $(OUT)/sound-test

# the home screen and the Music app in NanoEmu, with a test music library
# made by the test (tones as MP3, M4A and WAV; needs ffmpeg with libmp3lame,
# numpy and Pillow). Screenshots in $(OUT)/launcher-test/shots
launcher-test: $(OUT)/linux-nano7.bin
	rm -rf $(OUT)/launcher-test
	python3 tests/launcher_emu.py $< $(QEMU) $(OUT)/launcher-test

# NanoEmu tests of the USB serial console (about 2 min): tests/usb_emu.py
# on the real build (NanoEmu has no USB controller: off by default, and a
# clean failure when turned on), then a test-only kernel with a software
# USB host and controller (dummy_hcd, cdc-acm) in which the serial console
# is used end to end (tests/usb_loop_emu.py), and the Mac helper against a
# pseudo terminal (tests/nano_usb_log_test.py). That kernel is never for
# the iPod. Screenshots in $(OUT)/usb-test/shots.
USBLOOP := $(OUT)/usb-loop-kernel
KMAKE_LOOP = $(MAKE) -C $(KSRC) O=$(USBLOOP) ARCH=arm CROSS_COMPILE=$(CROSS) -j$(JOBS) \
           KBUILD_BUILD_USER=nano7 KBUILD_BUILD_HOST=linux-handoff \
           KBUILD_BUILD_VERSION=1 KBUILD_BUILD_TIMESTAMP=$(BUILD_TIME)
usb-test: $(OUT)/linux-nano7.bin
	rm -rf $(OUT)/usb-test
	python3 tests/usb_emu.py $< $(QEMU) $(OUT)/usb-test
	mkdir -p $(USBLOOP)
	cat $(KOUT)/nano7.fragment tests/usb_loopback.config > $(USBLOOP)/nano7.fragment
	$(KMAKE_LOOP) KCONFIG_ALLCONFIG=$(USBLOOP)/nano7.fragment allnoconfig >/dev/null
	$(KMAKE_LOOP) zImage >/dev/null
	python3 tools/check_usb_gadget.py --test $(USBLOOP)/.config
	python3 pack_linux.py $(OUT)/shim.bin $(USBLOOP)/arch/arm/boot/zImage $(OUT)/nano7.dtb \
	  $(OUT)/usb-test/linux-nano7-usbloop-TEST.bin
	python3 tests/usb_loop_emu.py $(OUT)/usb-test/linux-nano7-usbloop-TEST.bin $(QEMU) $(OUT)/usb-test/loop
	python3 tests/nano_usb_log_test.py $(OUT)/usb-test/helper

# NanoEmu test of the CPU clock driver (tests/cpufreq_emu.py, about 30 s)
cpufreq-test: $(OUT)/linux-nano7.bin
	rm -rf $(OUT)/cpufreq-test
	python3 tests/cpufreq_emu.py $< $(QEMU) $(OUT)/cpufreq-test

# NanoEmu test of the Chat tile (tests/chat_emu.py). TLLM_MODELS is a
# folder with the kit's tllm42M.bin and tllm15M.bin (never in this
# repository). Screenshots in $(OUT)/chat-test/shots. chat-speed runs the
# two models with -icount for the instructions per token.
TLLM_MODELS ?= tllm-models
chat-test: $(OUT)/linux-nano7.bin
	rm -rf $(OUT)/chat-test
	python3 tests/chat_emu.py $< $(QEMU) $(OUT)/chat-test $(TLLM_MODELS)

chat-speed: $(OUT)/linux-nano7.bin
	rm -rf $(OUT)/chat-speed
	python3 tests/chat_emu.py $< $(QEMU) $(OUT)/chat-speed $(TLLM_MODELS) --speed

# NanoEmu test of the 110M streamed from flash (tests/llm110_emu.py, both
# memory levels); TLLM_MODELS also needs tllm110M.bin (mkmodel.py --seq 256
# of tinyllamas stories110M.bin). llm110-speed: instructions per word with
# -icount. llm110-ppl: perplexity of the model files on the computer
# (tools/tllm_ppl.c, the same engine; TINYSTORIES is TinyStories-valid.txt).
llm110-test: $(OUT)/linux-nano7.bin
	rm -rf $(OUT)/llm110-test
	python3 tests/llm110_emu.py $< $(QEMU) $(OUT)/llm110-test $(TLLM_MODELS)

llm110-speed: $(OUT)/linux-nano7.bin
	rm -rf $(OUT)/llm110-speed
	python3 tests/llm110_emu.py $< $(QEMU) $(OUT)/llm110-speed $(TLLM_MODELS) --speed

TINYSTORIES ?= TinyStories-valid.txt
PPL_STORIES ?= 200
llm110-ppl: $(OUT)/tinyllm-emb4/tllm.c
	rm -rf $(OUT)/llm110-ppl && mkdir -p $(OUT)/llm110-ppl
	cc -O2 -Wall -Wextra -DTLLM_MAX_PROMPT=1024 -I$(OUT)/tinyllm-emb4 -o $(OUT)/llm110-ppl/tllm_ppl \
	  tools/tllm_ppl.c $(OUT)/tinyllm-emb4/tllm.c -lm
	python3 tools/q4all.py $(TLLM_MODELS)/tllm110M.bin $(OUT)/llm110-ppl/tllm110M-q4.bin
	python3 tools/emb4.py $(TLLM_MODELS)/tllm110M.bin $(OUT)/llm110-ppl/tllm110M-4bit.bin
	python3 tools/q4all.py $(TLLM_MODELS)/tllm42M.bin $(OUT)/llm110-ppl/tllm42M-q4.bin
	python3 tools/emb4.py $(TLLM_MODELS)/tllm42M.bin $(OUT)/llm110-ppl/tllm42M-4bit.bin
	for f in $(OUT)/llm110-ppl/tllm110M-q4.bin $(OUT)/llm110-ppl/tllm42M-q4.bin; do \
	  $(OUT)/llm110-ppl/tllm_ppl same $$f || exit 1; done
	for f in $(TLLM_MODELS)/tllm110M.bin $(OUT)/llm110-ppl/tllm110M-4bit.bin $(OUT)/llm110-ppl/tllm110M-q4.bin \
	  $(TLLM_MODELS)/tllm42M.bin $(OUT)/llm110-ppl/tllm42M-4bit.bin $(OUT)/llm110-ppl/tllm42M-q4.bin \
	  $(TLLM_MODELS)/tllm15M.bin; do \
	  $(OUT)/llm110-ppl/tllm_ppl ppl $$f $(TINYSTORIES) $(PPL_STORIES) & done; wait
	rm -f $(OUT)/llm110-ppl/*.bin

# The Linux part of the Sunday kit (kit/README.md): linux.bin, the Doom WAD
# (Freedoom, BSD) and the 4-bit 42M Tiny LLM model (tinyllamas, MIT) in the
# iPod's folder layout under $(KIT)/iPod, their licence texts, and the copy
# script. The iOS app and nanort.bin come from their own branches. Models
# and the WAD are never kept in this repository.
KIT ?= $(OUT)/sunday-kit
kit: $(OUT)/linux-nano7.bin $(OUT)/freedoom/freedoom1.wad
	test -f $(TLLM_MODELS)/tllm42M.bin || { echo "TLLM_MODELS needs tllm42M.bin"; exit 1; }
	mkdir -p $(KIT)/iPod/iOS $(KIT)/iPod/Apps/Data/Doom $(KIT)/iPod/Apps/Data/TinyLLM $(KIT)/LICENSES
	cp $(OUT)/linux-nano7.bin $(KIT)/iPod/iOS/linux.bin
	cp $(OUT)/freedoom/freedoom1.wad $(KIT)/iPod/Apps/Data/Doom/
	cp $(OUT)/freedoom/COPYING.txt $(KIT)/LICENSES/Freedoom-COPYING.txt
	cp $(OUT)/freedoom/CREDITS.txt $(KIT)/LICENSES/Freedoom-CREDITS.txt
	python3 tools/emb4.py $(TLLM_MODELS)/tllm42M.bin $(KIT)/iPod/Apps/Data/TinyLLM/tllm42M-4bit.bin
	cp kit/LICENSE-models.txt kit/SOURCES.txt $(KIT)/LICENSES/
	cp kit/copy-to-ipod.sh $(KIT)/

# Test of kit/copy-to-ipod.sh on a stand-in iPod folder (seconds)
kit-test:
	sh tests/kit_copy_test.sh kit/copy-to-ipod.sh $(OUT)/kit-test

# The optional extras in one folder with one copy step (kit/copy-extras.sh):
# EXTRAS_FROM holds sunday-all and the separate extra folders made before
# (usb-serial-extra, rockbox-extra, bt-extra, quake-extra, scummvm-extra).
EXTRAS ?= $(OUT)/extras-all
extras:
	test -n "$(EXTRAS_FROM)" || { echo "EXTRAS_FROM=folder with sunday-all and the extra folders"; exit 1; }
	sh kit/make-extras-all.sh $(EXTRAS_FROM) $(EXTRAS)

# The 110M Chat model streamed from flash as one optional extra folder
# (kit/llm110-README.txt): this linux.bin and the all-4-bit 110M file.
# EXTRAS_ALL is the extras-all folder (its licences come along).
LLM110_EXTRA ?= $(OUT)/llm110-extra
llm110-extra: $(OUT)/linux-nano7.bin
	test -n "$(EXTRAS_ALL)" || { echo "EXTRAS_ALL=the extras-all folder"; exit 1; }
	sh kit/make-llm110-extra.sh $(EXTRAS_ALL) $< $(TLLM_MODELS) $(LLM110_EXTRA)

# Test of kit/copy-extras.sh with kit/copy-to-ipod.sh on a stand-in iPod
# folder: Sunday kit, extras, undo both, byte for byte (seconds). With
# EXTRAS_FROM, the real sunday-all and $(EXTRAS) are used.
extras-test:
	SHELLS="$(or $(SHELLS),sh)" sh tests/extras_copy_test.sh $(OUT)/extras-test \
	  $(if $(EXTRAS_FROM),$(EXTRAS_FROM)/sunday-all $(EXTRAS))

run: $(OUT)/linux-nano7.bin
	touch $(CTL)
	NANO7_CTL_FILE=$(CTL) $(QEMU) -M nano7,entry=0x0a000000,cpsr=0xd3 \
	  -device loader,file=$<,addr=0x0a000000,force-raw=on $(EMU_ARGS)

clean:
	rm -rf $(OUT)

# Rockbox (optional extra): make rockbox, make rockbox-test
include rockbox/rockbox.mk

.PHONY: rockbox rockbox-test kit kit-test extras extras-test usb-test cpufreq-test chat-test chat-speed llm110-test llm110-speed llm110-ppl llm110-extra all run clean dirty test nand-test doom-test sound-test launcher-test freedoom FORCE_KCHECK
FORCE_KCHECK:
