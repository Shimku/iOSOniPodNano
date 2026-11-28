# nanort: bare-metal runtime for the iPod nano 7G, booted via the xboot handoff.
#   make            -> build/nanort/nanort-demo.bin (test pattern + touch)
#   make run        -> boot it in NanoEmu
#   make tinyllm MODEL=15M|42M|260K -> Tiny LLM in full-memory mode (see README)
CROSS   ?= arm-none-eabi-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
ROOT    := $(abspath ../..)
OUT     ?= $(ROOT)/build/nanort
TOUCH   := $(ROOT)/xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform
QEMU    ?= $(ROOT)/third_party/NanoEmu/emulator/build/qemu-system-arm

CFLAGS  := -mcpu=cortex-a5 -marm -mfpu=vfpv4-d16 -mfloat-abi=hard -O2 -g \
           -ffreestanding -fno-builtin -nostdlib -fno-common -Wall -Wextra \
           -ffunction-sections -fdata-sections -I. -I$(TOUCH) \
           -DBOARD_CONFIG_S5L8740_N31
LDFLAGS := -T nanort.ld -nostdlib -Wl,--gc-sections -Wl,-z,max-page-size=4096
LIBGCC  := $(shell $(CC) $(CFLAGS) -print-libgcc-file-name)

CORE    := start.S main.c hal.c mem.c gfx.c buttons.c sys.c $(TOUCH)/n31_touch_transport.c

all: $(OUT)/nanort-demo.bin

$(OUT)/%.elf: $(CORE) demo.c nanort.ld nanort.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(CORE) demo.c $(LIBGCC)

$(OUT)/nanort-demo.raw: $(OUT)/nanort-demo.elf
	$(OBJCOPY) -O binary $< $@

$(OUT)/nanort-demo.bin: $(OUT)/nanort-demo.raw pack.py
	python3 pack.py $< $@ --elf $(OUT)/nanort-demo.elf

run: $(OUT)/nanort-demo.bin
	$(QEMU) -M nano7,entry=0x09e00000,cpsr=0xd3 \
	  -device loader,file=$<,addr=0x09e00000,force-raw=on $(EMU_ARGS)

# ---- Tiny LLM (nano7kit, MIT) in full-memory mode ----
# Sources are fetched at build time from github.com/Shimku/nano7kit at a
# pinned commit; the model is made from karpathy/tinyllamas by its mkmodel.py.
TLLM_REPO   ?= https://raw.githubusercontent.com/Shimku/nano7kit
TLLM_COMMIT ?= 884abd29bc923047fe6e832db3f90ddca3244670
TLLM_DIR    := $(OUT)/tinyllm
MODEL       ?= 15M
TLLM_SRCS   := $(TLLM_DIR)/src/tinyllm.c $(TLLM_DIR)/src/tllm.c
HB          := hb/hb_compat.c

$(TLLM_DIR)/src/%:
	@mkdir -p $(dir $@)
	curl -fsSL $(TLLM_REPO)/$(TLLM_COMMIT)/nanoapps/apps/tinyllm/$* -o $@

$(TLLM_DIR)/nanort-tinyllm.elf: $(CORE) $(HB) $(TLLM_SRCS) $(TLLM_DIR)/src/tllm.h $(TLLM_DIR)/src/mkmodel.py nanort.ld
	$(CC) $(CFLAGS) -Ihb -I$(TLLM_DIR)/src -DHB_FS_MAP -Wno-unused-parameter $(LDFLAGS) \
	  -o $@ $(CORE) $(HB) $(TLLM_SRCS) $(LIBGCC)

$(TLLM_DIR)/nanort-tinyllm.raw: $(TLLM_DIR)/nanort-tinyllm.elf
	$(OBJCOPY) -O binary $< $@

$(TLLM_DIR)/model-$(MODEL).bin: $(TLLM_DIR)/src/mkmodel.py
	sh tinyllm-model.sh $(MODEL) $(TLLM_DIR) $@

$(TLLM_DIR)/nanort-tinyllm-$(MODEL).bin: $(TLLM_DIR)/nanort-tinyllm.raw $(TLLM_DIR)/model-$(MODEL).bin pack.py
	python3 pack.py $< $@ --elf $(TLLM_DIR)/nanort-tinyllm.elf --base 0x08200000 --file /Apps/Data/TinyLLM/model.bin=$(TLLM_DIR)/model-$(MODEL).bin

tinyllm: $(TLLM_DIR)/nanort-tinyllm-$(MODEL).bin

run-tinyllm: tinyllm
	$(QEMU) -M nano7,entry=0x08200000,cpsr=0xd3 \
	  -device loader,file=$(TLLM_DIR)/nanort-tinyllm-$(MODEL).bin,addr=0x08200000,force-raw=on $(EMU_ARGS)

clean:
	rm -rf $(OUT)

.PHONY: all run clean tinyllm run-tinyllm
