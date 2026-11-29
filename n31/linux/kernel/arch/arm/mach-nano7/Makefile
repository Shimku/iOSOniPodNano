# SPDX-License-Identifier: GPL-2.0-only
obj-y += timer.o console.o lcd.o buttons.o touch.o n31_touch_transport.o
obj-$(CONFIG_BLOCK) += nand.o
obj-$(CONFIG_SND) += audio.o
obj-$(CONFIG_CPU_FREQ) += nano7-cpufreq.o
obj-$(CONFIG_NANO7_USB) += nano7-usb.o
obj-$(CONFIG_NANO7_BT) += nano7-bt.o

# n31_touch_transport.c and IOS7LeoTouchTransport.h are copied in at build
# time, unchanged, from the iOS kernel tree of this repository (MIT); the N31
# board define turns the file on, and compat/ maps its <stdint.h> and
# <string.h> to the kernel's.
CFLAGS_n31_touch_transport.o := -I$(src)/compat -DBOARD_CONFIG_S5L8740_N31 \
	-Wno-declaration-after-statement -Wno-unused-function
CFLAGS_touch.o := -I$(src)/compat
