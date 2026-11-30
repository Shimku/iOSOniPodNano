# Unified build & deploy Makefile for iOS on iPod nano (7th generation)
# All build artifacts go into ../build/ (gitignored).

REPO       := $(abspath ..)
BUILD      := $(REPO)/build
N31        := $(abspath .)
LD_WRAPPER ?= $(N31)/tools/ld_wrapper.sh
LD64_BIN   := $(BUILD)/ld64/bin/arm-apple-darwin11-ld
MBEDTLS_DIR := $(BUILD)/mbedtls-3.6.2
CLANG_RES  := $(shell clang -print-resource-dir)
CLANG_RT   ?= $(firstword $(wildcard $(CLANG_RES)/lib/darwin/libclang_rt.cc_kext_ios.a $(CLANG_RES)/lib/darwin/libclang_rt.cc_kext.a))
NCPU       := $(shell sysctl -n hw.ncpu)

KERNEL_BIN := $(BUILD)/xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel
BUNDLE_BIN := $(BUILD)/xnu_ios.bin
BOOTARGS   ?= rd=disk0 serial=3 debug=0x144 ios4=0 ios_ver=6 fips_mode=0 n31_nand_rw=1 n31_native=1 n31_primary_565=1

.PHONY: all ld64 mbedtls kernel tools bundle nanoboot boot boot-scaled rootfs release-zips clean-tools

all: kernel tools bundle

ld64: $(LD64_BIN)

$(LD64_BIN): $(N31)/tools/build_ld64.sh
	@bash $(N31)/tools/build_ld64.sh

mbedtls: $(BUILD)/libmbedtls_n31.a $(BUILD)/libmbedtls_n31_ios2.a

$(BUILD)/libmbedtls_n31.a $(BUILD)/libmbedtls_n31_ios2.a: $(N31)/tools/build_mbedtls.sh $(N31)/tools/n31_mbedtls_config.h $(N31)/tools/n31_psa_crypto_config.h
	@bash $(N31)/tools/build_mbedtls.sh

# The TARGET_OS_* values that clang 18 and newer predefine for an
# armv7-apple-ios target. Older clang (Apple clang 14 on macOS 13) does not
# define them, which drops the jetsam types from kern_memorystatus.h and
# flips the other TARGET_OS_EMBEDDED checks (spawn_internal.h, kperf,
# IONetworkInterface). Spelling them out builds the same code on both.
TARGET_OS_DEFS := -DTARGET_OS_MAC=1 -DTARGET_OS_IPHONE=1 -DTARGET_OS_IOS=1 -DTARGET_OS_EMBEDDED=1 \
  -DTARGET_OS_OSX=0 -DTARGET_OS_SIMULATOR=0 -DTARGET_OS_MACCATALYST=0 -DTARGET_OS_UIKITFORMAC=0 -DTARGET_OS_TV=0 \
  -DTARGET_OS_WATCH=0 -DTARGET_OS_NANO=0 -DTARGET_OS_DRIVERKIT=0 -DTARGET_OS_VISION=0 -DTARGET_OS_UNIX=0 \
  -DTARGET_OS_LINUX=0 -DTARGET_OS_WIN32=0 -DTARGET_OS_WINDOWS=0

kernel: $(LD64_BIN)
	@mkdir -p $(BUILD)/xnu-obj $(BUILD)/xnu-sym $(BUILD)/xnu-dst
	$(MAKE) -C $(REPO)/xnu -j$(NCPU) \
	  OBJROOT=$(BUILD)/xnu-obj \
	  SYMROOT=$(BUILD)/xnu-sym \
	  DSTROOT=$(BUILD)/xnu-dst \
	  SDKROOT=/ SDKROOT_RESOLVED=/ PLATFORM=MacOSX SDKVERSION=14.0 TAR=/usr/bin/tar NO_DTRACE_SYMS=YES \
	  HOST_CC="cc -std=gnu89 -Wno-implicit-function-declaration -Wno-implicit-int -Wno-int-conversion -Wno-incompatible-function-pointer-types -Wno-deprecated-non-prototype -Wno-return-type" \
	  DEPLOYMENT_TARGET_FLAGS="-miphoneos-version-min=6.0" \
	  RC_LDFLAGS="-fuse-ld=$(LD_WRAPPER)" \
	  LD_KERNEL_LIBS="$(CLANG_RT)" \
	  OTHER_CFLAGS="$(TARGET_OS_DEFS) -Wno-error -Wno-ignored-optimization-argument -Wno-deprecated-non-prototype -Wno-int-conversion -Wno-implicit-function-declaration -Wno-incompatible-function-pointer-types" \
	  OTHER_CXXFLAGS="$(TARGET_OS_DEFS) -std=gnu++98 -Wno-error -Wno-ignored-optimization-argument -Wno-register -Wno-c++11-narrowing" \
	  TARGET_CONFIGS="DEVELOPMENT ARM S5L8740_N31" all

tools: $(LD64_BIN) $(BUILD)/vfdecrypt $(BUILD)/nano_scsi $(BUILD)/n31_bluetool $(BUILD)/n31_bluetool_xpc $(BUILD)/libn31bt_sk.dylib $(BUILD)/libn31ui.dylib $(BUILD)/libn31tls.dylib $(BUILD)/libn31gles2.dylib $(BUILD)/libn31gles2_ios6.dylib $(BUILD)/libn31ui_ios2.dylib $(BUILD)/libn31tls_ios2.dylib $(BUILD)/n31_mac_bt_hotspot $(BUILD)/bootstrap.bin

$(BUILD)/dylib1_ios2.o: $(N31)/sdk/dylib1_ios2.S
	@mkdir -p $(BUILD)
	clang -target armv6-apple-ios2.0 -c $< -o $@

$(BUILD)/libn31ui_ios2.dylib: $(N31)/tools/n31_ui_tweak.c $(BUILD)/dylib1_ios2.o $(LD64_BIN)
	@mkdir -p $(BUILD)
	@test -f $(N31)/sdk/armv6/libSystem.B.dylib || sh $(N31)/sdk/build_stubs.sh
	clang -target armv6-apple-ios2.0 -ffixed-r9 -O2 -fno-stack-protector -Wall -Wno-cast-function-type-mismatch -c $(N31)/tools/n31_ui_tweak.c -o $(BUILD)/n31_ui_tweak_ios2.o
	$(LD_WRAPPER) -arch armv6 -dylib -iphoneos_version_min 2.0 -bind_at_load \
	  -install_name /usr/lib/libn31ui.dylib \
	  $(BUILD)/dylib1_ios2.o $(BUILD)/n31_ui_tweak_ios2.o \
	  $(N31)/sdk/armv6/libSystem.B.dylib $(N31)/sdk/armv6/libobjc.A.dylib -o $@

$(BUILD)/libn31tls_ios2.dylib: $(N31)/tools/n31_tlsfix.c $(N31)/tools/n31_mbedtls_config.h $(N31)/tools/n31_psa_crypto_config.h $(BUILD)/dylib1_ios2.o $(BUILD)/libmbedtls_n31_ios2.a $(LD64_BIN)
	@mkdir -p $(BUILD)
	@test -f $(N31)/sdk/armv6/Security || sh $(N31)/sdk/build_stubs.sh
	clang -target armv6-apple-ios2.0 -ffixed-r9 -O2 -fno-stack-protector -D_FORTIFY_SOURCE=0 -DN31_IOS2=1 -I$(MBEDTLS_DIR)/include -I$(N31)/tools \
	  -DMBEDTLS_CONFIG_FILE=\"n31_mbedtls_config.h\" -DMBEDTLS_PSA_CRYPTO_CONFIG_FILE=\"n31_psa_crypto_config.h\" -c $(N31)/tools/n31_tlsfix.c -o $(BUILD)/n31_tlsfix_ios2.o
	$(LD_WRAPPER) -arch armv6 -dylib -iphoneos_version_min 2.0 -bind_at_load \
	  -install_name /usr/lib/libn31tls.dylib \
	  $(BUILD)/dylib1_ios2.o $(BUILD)/n31_tlsfix_ios2.o $(BUILD)/libmbedtls_n31_ios2.a \
	  $(N31)/sdk/armv6/Security $(N31)/sdk/armv6/CoreFoundation $(N31)/sdk/armv6/libSystem.B.dylib -o $@
	strip -x $@

$(BUILD)/libn31tls.dylib: $(N31)/tools/n31_tlsfix.c $(N31)/tools/n31_mbedtls_config.h $(N31)/tools/n31_psa_crypto_config.h $(BUILD)/libmbedtls_n31.a $(LD64_BIN)
	@mkdir -p $(BUILD)
	@test -f $(N31)/sdk/armv6/Security || sh $(N31)/sdk/build_stubs.sh
	clang -target armv6-apple-ios4.0 -O2 -fno-stack-protector -D_FORTIFY_SOURCE=0 -I$(MBEDTLS_DIR)/include -I$(N31)/tools \
	  -DMBEDTLS_CONFIG_FILE=\"n31_mbedtls_config.h\" -DMBEDTLS_PSA_CRYPTO_CONFIG_FILE=\"n31_psa_crypto_config.h\" -c $(N31)/tools/n31_tlsfix.c -o $(BUILD)/n31_tlsfix.o
	$(LD_WRAPPER) -arch armv6 -dylib -iphoneos_version_min 3.1 \
	  -install_name /usr/lib/libn31tls.dylib \
	  $(BUILD)/n31_tlsfix.o $(BUILD)/libmbedtls_n31.a \
	  $(N31)/sdk/armv6/Security $(N31)/sdk/armv6/CoreFoundation $(N31)/sdk/armv6/libSystem.B.dylib -o $@
	strip -x $@

$(BUILD)/n31_mac_bt_hotspot: $(N31)/tools/n31_mac_bt_hotspot.m $(N31)/tools/n31_mac_bt_hotspot_Info.plist
	@mkdir -p $(BUILD)
	clang -O2 -fobjc-arc -framework Foundation -framework IOBluetooth \
	  -Wl,-sectcreate,__TEXT,__info_plist,$(N31)/tools/n31_mac_bt_hotspot_Info.plist $< -o $@

$(BUILD)/vfdecrypt: $(N31)/tools/vfdecrypt.c
	@mkdir -p $(BUILD)
	cc -O2 $< -o $@

$(BUILD)/nano_scsi: $(N31)/tools/nano_scsi.c
	@mkdir -p $(BUILD)
	cc -O2 -framework IOKit -framework CoreFoundation $< -o $@

$(BUILD)/n31_bluetool: $(N31)/tools/n31_bluetool.c
	@mkdir -p $(BUILD)
	clang -target armv6-apple-ios4.0 -O2 -fno-builtin -fno-stack-protector -c $< -o $(BUILD)/n31_bluetool.o
	clang -target armv6-apple-ios4.0 -nostdlib -e __start \
	  -fuse-ld=$(LD_WRAPPER) -Wl,-ios_version_min,2.0 $(BUILD)/n31_bluetool.o -o $@

$(BUILD)/n31_bluetool_xpc: $(N31)/tools/n31_bluetool_xpc.c
	@mkdir -p $(BUILD)
	@test -f $(N31)/sdk/armv6/libSystem.B.dylib || sh $(N31)/sdk/build_stubs.sh
	clang -target armv6-apple-ios4.0 -O2 -fno-stack-protector -Wall -c $< -o $(BUILD)/n31_bluetool_xpc.o
	$(LD_WRAPPER) -arch armv6 -iphoneos_version_min 4.0 -e __start \
	  $(BUILD)/n31_bluetool_xpc.o $(N31)/sdk/armv6/libSystem.B.dylib -o $@

$(BUILD)/libn31bt_sk.dylib: $(N31)/tools/n31_bt_sk_shim.c $(LD64_BIN)
	@mkdir -p $(BUILD)
	@test -f $(N31)/sdk/armv6/libSystem.B.dylib || sh $(N31)/sdk/build_stubs.sh
	clang -target armv6-apple-ios4.0 -O2 -fno-builtin -fno-stack-protector -Wall -c $< -o $(BUILD)/n31_bt_sk_shim.o
	$(LD_WRAPPER) -arch armv6 -dylib -iphoneos_version_min 4.0 \
	  -install_name /usr/lib/libn31bt_sk.dylib \
	  $(BUILD)/n31_bt_sk_shim.o $(N31)/sdk/armv6/libSystem.B.dylib -o $@

$(BUILD)/libn31ui.dylib: $(N31)/tools/n31_ui_tweak.c
	@mkdir -p $(BUILD)
	@test -f $(N31)/sdk/armv6/libSystem.B.dylib || sh $(N31)/sdk/build_stubs.sh
	clang -target armv6-apple-ios4.0 -O2 -fno-stack-protector -Wall -Wno-cast-function-type-mismatch -c $< -o $(BUILD)/n31_ui_tweak.o
	$(LD_WRAPPER) -arch armv6 -dylib -iphoneos_version_min 3.1 \
	  -install_name /usr/lib/libn31ui.dylib \
	  $(BUILD)/n31_ui_tweak.o $(N31)/sdk/armv6/libSystem.B.dylib $(N31)/sdk/armv6/libobjc.A.dylib -o $@

$(BUILD)/libn31gles2.dylib: $(N31)/tools/n31_gles2_mbx.c
	@mkdir -p $(BUILD)
	@test -f $(N31)/sdk/armv6/libSystem.B.dylib || sh $(N31)/sdk/build_stubs.sh
	clang -target armv6-apple-ios4.0 -O2 -fno-stack-protector -fno-builtin-printf -Wall -Wno-cast-function-type-mismatch -c $< -o $(BUILD)/n31_gles2_mbx.o
	$(LD_WRAPPER) -arch armv6 -dylib -iphoneos_version_min 4.0 \
	  -install_name /System/Library/Frameworks/OpenGLES.framework/MBXGLEngine.bundle/MBXGLEngine_gl2 \
	  $(BUILD)/n31_gles2_mbx.o $(N31)/sdk/armv6/libSystem.B.dylib -o $@

$(BUILD)/libn31gles2_ios6.dylib: $(BUILD)/libn31gles2.dylib
	$(LD_WRAPPER) -arch armv6 -dylib -iphoneos_version_min 4.0 \
	  -install_name /System/Library/Frameworks/OpenGLES.framework/MBXGLEngine.bundle/MBXGL \
	  $(BUILD)/n31_gles2_mbx.o $(N31)/sdk/armv6/libSystem.B.dylib -o $@

$(BUILD)/bootstrap.bin: $(N31)/chainloader/bootstrap.S
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc -mcpu=cortex-a5 -mthumb -nostdlib -Wl,--build-id=none,-Ttext=0x086c9d04 $< -o $(BUILD)/bootstrap.elf
	arm-none-eabi-objcopy -O binary $(BUILD)/bootstrap.elf $@

bundle: kernel
	python3 $(N31)/xboot/pack_bundle.py \
	  --kernel $(KERNEL_BIN) \
	  --bootargs "$(BOOTARGS)" \
	  --out $(BUNDLE_BIN)

nanoboot:
	python3 $(N31)/tools/test_nanoboot.py --build

boot: kernel tools
	python3 $(N31)/tools/boot_ios_nand.py --rw-mode on

boot-scaled: kernel tools
	python3 $(N31)/tools/boot_ios_nand.py --rw-mode on --scaled

rootfs:
	@test -n "$(IPSW)" || (echo "Usage: make rootfs IPSW=/path/to/iPod2,1_4.2.1_8C148_Restore.ipsw" && exit 1)
	python3 $(N31)/tools/build_ios4_rootfs.py --ipsw "$(IPSW)" --out $(BUILD)/n31_ios4_root.hfs

release-zips:
	python3 $(N31)/tools/build_release_zips.py $(if $(OS),--os $(OS),) $(if $(SIZE_MB),--size-mb $(SIZE_MB),) $(if $(OUT_DIR),--out-dir "$(OUT_DIR)",)

uboot: $(BUILD)/uboot/u-boot.bin

$(BUILD)/uboot/u-boot.bin: $(N31)/uboot/build_uboot.py
	python3 $(N31)/uboot/build_uboot.py
