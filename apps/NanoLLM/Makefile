# NanoLLM for iOS on iPod nano. Builds on Linux or macOS with clang and the
# open-source ld64 from cctools-port (see README). No iPhone SDK needed.
CCT      ?= /workspace/ios-nano-tools/cct/bin
CLANG    ?= clang
TARGET   := armv6-apple-ios3.1
BUILD    ?= out
APP      := $(BUILD)/NanoLLM.app
RES      := $(shell $(CLANG) -print-resource-dir)/include
CFLAGS   := -target $(TARGET) -O2 -ffreestanding -nostdinc -isystem $(RES) \
            -fno-stack-protector -fno-builtin-printf -DNANOLLM_IOS=1 -Wall -Wno-unused-parameter
export NM := $(CCT)/arm-apple-darwin11-nm
export LD64 := $(CCT)/arm-apple-darwin11-ld
export INSTALL_NAME_TOOL := $(CCT)/arm-apple-darwin11-install_name_tool
MODELS   ?= models
OBJS     := $(BUILD)/crt1.o $(BUILD)/app.o $(BUILD)/llm.o $(BUILD)/rt.o

.PHONY: all app clean host-test
all: app

$(BUILD)/%.o: src/%.c src/*.h
	@mkdir -p $(BUILD)
	$(CLANG) $(CFLAGS) -c $< -o $@
$(BUILD)/crt1.o: src/crt1.S
	@mkdir -p $(BUILD)
	$(CLANG) -target $(TARGET) -c $< -o $@

$(BUILD)/stubs/libSystem.dylib: $(OBJS) tools/mkstubs.py
	python3 tools/mkstubs.py $(BUILD)/stubs $(OBJS)

$(BUILD)/NanoLLM: $(OBJS) $(BUILD)/stubs/libSystem.dylib
	$(LD64) -arch armv6 -iphoneos_version_min 3.1 -e start -o $@ $(OBJS) \
	  $(BUILD)/stubs/libSystem.dylib $(BUILD)/stubs/libobjc.dylib $(BUILD)/stubs/Foundation.dylib \
	  $(BUILD)/stubs/UIKit.dylib $(BUILD)/stubs/CoreGraphics.dylib
	$(CCT)/arm-apple-darwin11-strip -x $@

app: $(BUILD)/NanoLLM resources/Info.plist
	rm -rf $(APP) && mkdir -p $(APP)
	cp $(BUILD)/NanoLLM resources/Info.plist $(APP)/
	printf 'APPL????' > $(APP)/PkgInfo
	cp resources/Icon.png $(APP)/Icon.png
	for f in stories15M stories42M stories260K tokenizer tok512; do \
	  if [ -f $(MODELS)/$$f.bin ]; then cp $(MODELS)/$$f.bin $(APP)/; fi; done
	@ls -la $(APP)

host-test:
	cc -O2 -Wall -o $(BUILD)/host_run tests/host_run.c src/llm.c -lm

clean:
	rm -rf $(BUILD)
