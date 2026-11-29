/* SPDX-License-Identifier: GPL-2.0-only */
/* The PMU on I2C1, shared by the buttons poll (buttons.c) and Bluetooth power. */
#ifndef NANO7_PMU_H
#define NANO7_PMU_H
#include <linux/types.h>

/* Write a PMU register and read it back, up to 8 tries 2 ms apart (as the
 * iOS kernel's pmu_set_verify). Sleeps. false if the buttons driver is not
 * there or the value never reads back. */
bool nano7_pmu_set_verify(u8 reg, u8 val);

#endif
