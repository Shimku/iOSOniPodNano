# nanort: bare-metal runtime for the iPod nano 7G, booted via the xboot handoff.
#   make            -> build/nanort/nanort-demo.bin (test pattern + touch)
#   make run        -> boot it in NanoEmu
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

CORE    := start.S main.c hal.c mem.c gfx.c $(TOUCH)/n31_touch_transport.c

all: $(OUT)/nanort-demo.bin

$(OUT)/%.elf: $(CORE) demo.c nanort.ld nanort.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(CORE) demo.c $(LIBGCC)

$(OUT)/nanort-demo.raw: $(OUT)/nanort-demo.elf
	$(OBJCOPY) -O binary $< $@

$(OUT)/nanort-demo.bin: $(OUT)/nanort-demo.raw pack.py
	python3 pack.py $< $@

run: $(OUT)/nanort-demo.bin
	$(QEMU) -M nano7,entry=0x09e00000,cpsr=0xd3 \
	  -device loader,file=$<,addr=0x09e00000,force-raw=on $(EMU_ARGS)

clean:
	rm -rf $(OUT)

.PHONY: all run clean
