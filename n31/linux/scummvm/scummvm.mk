# ScummVM (scummvm/): ScummVM 2026.4.0 (GPL-3.0-or-later), downloaded and
# checked at build time, built with only four engines (sky, queen, lure,
# drascula) and none of the optional libraries; our backend
# (nano7_backend.cpp) replaces its "null" backend. The program is kept
# packed (xz) in the RAM disk and unpacked into /tmp only while a game runs;
# "scummvm" (scummvm_start.c) is the tile: choosing, checks, memory.
# The games are the freeware ones scummvm.org distributes; they go onto the
# iPod (Apps/Data/ScummVM/), never into Linux or git. Included by the Makefile.
SVM_VER    := 2026.4.0
comma := ,
empty :=
space := $(empty) $(empty)
SVM_URL    := https://downloads.scummvm.org/frs/scummvm/$(SVM_VER)/scummvm-$(SVM_VER).tar.xz
SVM_SHA256 := cd660b34104da7f85ed0a11b7c6c2320c629bb87ee297935711ebc1e09731f12
SVM_DIR    := $(OUT)/scummvm-$(SVM_VER)
SVM_ENGINES := sky queen lure drascula
SVM_EDATA  := sky.cpt queen.tbl lure.dat drascula.dat
# the games' own memory (MB): ScummVM's peak in NanoEmu less its code
# (tests/scummvm_emu.py prints both): Sky 4.2, Queen 2.8, Lure 3.2,
# Drascula 9.6 MB; about 1 MB added. The tile adds the program and BASE_MB.
SVM_MEM    := -DSKY_MB=5 -DQUEEN_MB=4 -DLURE_MB=4 -DDRASCULA_MB=11

# everything off but what the four games need (AdLib music is built in)
SVM_CONFIGURE := --host=arm-linux-gnueabi --backend=null --disable-all-engines \
  --enable-engine=$(subst $(space),$(comma),$(SVM_ENGINES)) --enable-static --disable-debug \
  --enable-release --enable-optimizations --disable-detection-full --disable-mt32emu \
  --disable-nuked-opl --disable-seq-midi --disable-timidity --disable-lua --disable-16bit \
  --disable-highres --disable-scalers --disable-aspect --disable-translation --disable-taskbar \
  --disable-cloud --disable-system-dialogs --disable-eventrecorder --disable-tts --disable-bink \
  --disable-tinygl --disable-alsa --disable-ogg --disable-vorbis --disable-tremor --disable-mad \
  --disable-fribidi --disable-flac --disable-zlib --disable-jpeg --disable-png --disable-gif \
  --disable-theoradec --disable-vpx --disable-faad --disable-fluidsynth --disable-fluidlite \
  --disable-sonivox --disable-opengl-game
UCXX := $(CURDIR)/tools/musl-c++

# only what the build needs: no other engines, documents or tools
$(OUT)/.src-scummvm:
	$(call fetch,$(SVM_URL),$(SVM_SHA256))
	rm -rf $(SVM_DIR)
	tar -C $(OUT) -xJf $(DL)/scummvm-$(SVM_VER).tar.xz --exclude='scummvm-$(SVM_VER)/engines/*/*' \
	  --exclude='scummvm-$(SVM_VER)/devtools' --exclude='scummvm-$(SVM_VER)/doc' \
	  --exclude='scummvm-$(SVM_VER)/test' --exclude='scummvm-$(SVM_VER)/backends/platform/[a-mo-z]*' \
	  --exclude='scummvm-$(SVM_VER)/dists/*' --exclude='scummvm-$(SVM_VER)/po'
	tar -C $(OUT) -xJf $(DL)/scummvm-$(SVM_VER).tar.xz $(addprefix scummvm-$(SVM_VER)/engines/,$(SVM_ENGINES)) \
	  $(addprefix scummvm-$(SVM_VER)/dists/engine-data/,$(SVM_EDATA))
	# every engine's configure.engine: configure expects to know them all
	tar -C $(OUT) -xJf $(DL)/scummvm-$(SVM_VER).tar.xz --wildcards 'scummvm-$(SVM_VER)/engines/*/configure.engine'
	touch $@

$(OUT)/scummvm-sound.o: scummvm/nano7_sound.c sound/nanosnd.h $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -mfloat-abi=softfp -mfpu=vfpv4-d16 -fno-short-enums \
	  -Wall -Wextra -Isound -c -o $@ $<

$(OUT)/scummvm-bin: $(OUT)/.src-scummvm scummvm/nano7_backend.cpp $(OUT)/scummvm-sound.o scummvm/scummvm.mk \
                    tools/musl-c++ tools/musl-cxxrt.c $(SYSROOT)/lib/libc.a
	cp scummvm/nano7_backend.cpp $(SVM_DIR)/backends/platform/null/null.cpp
	cd $(SVM_DIR) && rm -f config.mk config.h && SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) \
	  CXX=$(UCXX) AR=$(CROSS)ar RANLIB=$(CROSS)ranlib STRIP=$(CROSS)strip \
	  CXXFLAGS="-fno-short-enums -fno-exceptions -ffunction-sections -fdata-sections" \
	  LDFLAGS="-Wl,--gc-sections" ./configure $(SVM_CONFIGURE) > $(OUT)/scummvm-configure.log
	sed -i 's/^AR := .*/AR := $(CROSS)ar cr/' $(SVM_DIR)/config.mk
	echo 'LIBS += $(abspath $(OUT))/scummvm-sound.o -lm' >> $(SVM_DIR)/config.mk
	SYSROOT=$(abspath $(SYSROOT)) CROSS=$(CROSS) $(MAKE) -C $(SVM_DIR) -j$(shell nproc) scummvm > $(OUT)/scummvm-build.log
	$(CROSS)strip -o $@ $(SVM_DIR)/scummvm

# packed for the RAM disk; a 4 MiB xz dictionary keeps unpacking light
$(OUT)/scummvm.xz: $(OUT)/scummvm-bin
	xz --check=crc32 --lzma2=preset=9e,dict=4MiB -c $< > $@.tmp && mv $@.tmp $@

$(OUT)/scummvm: scummvm/scummvm_start.c $(OUT)/scummvm-bin $(OUT)/font8x8.h scummvm/scummvm.mk $(SYSROOT)/lib/libc.a
	SYSROOT=$(SYSROOT) CROSS=$(CROSS) $(UCC) -O2 -Wall -Wextra -I$(OUT) $(SVM_MEM) \
	  -DPROG_KB=$$(( ($$(stat -c %s $(OUT)/scummvm-bin) + 1023) / 1024 )) -o $@ $<
	$(CROSS)strip $@

SVM_LIST = printf 'dir /usr/share/scummvm 755 0 0\nfile /usr/share/scummvm/scummvm.xz %s 644 0 0\nfile /bin/scummvm %s 755 0 0\n' \
  $(OUT)/scummvm.xz $(OUT)/scummvm
SVM_DEPS := $(OUT)/scummvm $(OUT)/scummvm.xz

# the freeware games for the iPod (Apps/Data/ScummVM/) and the tests: the
# zips scummvm.org distributes (SHA-256 from scummvm.org's checksum files),
# unpacked unchanged with their readme / licence files, plus ScummVM's
# engine-data files for them
SVM_GAMES_URL := https://downloads.scummvm.org/frs/extras
SVM_GAMES := $(OUT)/scummvm-games
$(SVM_GAMES)/.done: $(OUT)/.src-scummvm scummvm/scummvm.mk
	mkdir -p $(DL)/scummvm-games
	$(call fetch,$(SVM_GAMES_URL)/Beneath%20a%20Steel%20Sky/BASS-Floppy-1.3.zip,d0bac1bd61747a67e885fa44b78c78887bf2b15d3dfa2790c483fad651078818,scummvm-games/BASS-Floppy-1.3.zip)
	$(call fetch,$(SVM_GAMES_URL)/Flight%20of%20the%20Amazon%20Queen/FOTAQ_Floppy.zip,2e59de85f708cdb32bf85c85b394ac091c05f7647e856b71f5b3ae73fde761e0,scummvm-games/FOTAQ_Floppy.zip)
	$(call fetch,$(SVM_GAMES_URL)/Lure%20of%20the%20Temptress/lure-1.1.zip,f3178245a1483da1168c3a11e70b65d33c389f1f5df63d4f3a356886c1890108,scummvm-games/lure-1.1.zip)
	$(call fetch,$(SVM_GAMES_URL)/Drascula/drascula-1.0.zip,b731f6cb5a22ba8b4c3b3362f570b9a10a67b6cb0b395394b19a94b36e4e42de,scummvm-games/drascula-1.0.zip)
	rm -rf $(SVM_GAMES) && mkdir -p $(SVM_GAMES)/sky $(SVM_GAMES)/queen $(SVM_GAMES)/lure \
	  $(SVM_GAMES)/drascula $(SVM_GAMES)/engine-data
	unzip -q -d $(SVM_GAMES)/sky $(DL)/scummvm-games/BASS-Floppy-1.3.zip
	unzip -q -j -d $(SVM_GAMES)/queen $(DL)/scummvm-games/FOTAQ_Floppy.zip
	unzip -q -j -d $(SVM_GAMES)/lure $(DL)/scummvm-games/lure-1.1.zip
	unzip -q -d $(SVM_GAMES)/drascula $(DL)/scummvm-games/drascula-1.0.zip
	cp $(addprefix $(SVM_DIR)/dists/engine-data/,$(SVM_EDATA)) $(SVM_GAMES)/engine-data/
	cp $(SVM_DIR)/COPYING $(SVM_GAMES)/engine-data/ScummVM-COPYING.txt
	touch $@

scummvm-games: $(SVM_GAMES)/.done

# NanoEmu test (tests/scummvm_emu.py): checks, low memory, each game with
# touch and buttons at both memory levels, sound (wired and Bluetooth),
# saving in RAM, nothing written to the iPod
scummvm-test: $(OUT)/linux-nano7.bin $(SVM_GAMES)/.done
	rm -rf $(OUT)/scummvm-test
	python3 tests/scummvm_emu.py $(OUT)/linux-nano7.bin $(QEMU) $(SVM_GAMES) $(OUT)/scummvm-test

scummvm-speed: $(OUT)/linux-nano7.bin $(SVM_GAMES)/.done
	rm -rf $(OUT)/scummvm-speed
	python3 tests/scummvm_emu.py $(OUT)/linux-nano7.bin $(QEMU) $(SVM_GAMES) $(OUT)/scummvm-speed --speed

.PHONY: scummvm-games scummvm-test scummvm-speed
