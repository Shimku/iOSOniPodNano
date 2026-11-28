#ifndef _ARM_IOS7_COMPAT_H_
#define _ARM_IOS7_COMPAT_H_

/* Selected software ABI adapters only. This never changes board identity. */
#define IOS7_COMPAT_PLATFORM (BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_QSD8250_LEO || BOARD_CONFIG_S5L8740_N31)

#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_S5L8740_N31
#include <pexpert/pexpert.h>
#endif

static inline int ios7_compat_vmabi_enabled(void)
{
#if BOARD_CONFIG_S5L8740_N31
    static int cached = -1;
    if (cached < 0) {
        int ios4 = 0;
        cached = (PE_parse_boot_argn("ios4", &ios4, sizeof(ios4)) && ios4 != 0) ? 0 : 1;
    }
    return cached;
#elif BOARD_CONFIG_QSD8250_LEO
    return 1;
#elif BOARD_CONFIG_ARMPBA8
    int enabled = 0;
    return PE_parse_boot_argn("ios7lab_vmabi", &enabled, sizeof(enabled)) && enabled == 1;
#else
    return 0;
#endif
}

static inline int ios7_compat_ios_ver(void)
{
#if BOARD_CONFIG_S5L8740_N31
    static int cached = -1;
    if (cached < 0) {
        int ver = 0;
        if (PE_parse_boot_argn("ios_ver", &ver, sizeof(ver))) {
            /* Normalize minor-coded bootargs like ios_ver=435 (iOS 4.3.5) -> 4
             * so `ios7_compat_ios_ver() >= 5/8/...` never misfires on iOS 4.3.5! */
            if (ver == 435 || ver == 43)
                ver = 4;
            cached = ver;
        } else {
            cached = 0;
        }
    }
    return cached;
#else
    return 0;
#endif
}

/* iOS 5.x (Darwin 11) differs from iOS 6/7 (Darwin 13/14) in IOKit MIG IDs
 * (2872/2873), 32-bit mach_port_get_context (3228/3229), and trap -15. */
static inline int ios7_compat_is_ios5(void)
{
    if (!ios7_compat_vmabi_enabled())
        return 0;
    return ios7_compat_ios_ver() == 5;
}

/* iOS 7 moved dyld below 0x2c000000 and expanded the shared region to
 * 0x2c000000..0x40000000; iOS 8+ moved dyld to 0x1fe00000 and expanded the
 * shared region to 0x20000000..0x40000000; iOS 5/6 keep 0x30000000..0x40000000. */
static inline int ios7_compat_low_shared_region(void)
{
    if (!ios7_compat_vmabi_enabled())
        return 0;
#if BOARD_CONFIG_S5L8740_N31
    int ver = ios7_compat_ios_ver();
    return (ver == 5 || ver == 6) ? 0 : 1;
#else
    return 1;
#endif
}
#endif
