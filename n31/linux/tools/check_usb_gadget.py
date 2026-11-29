#!/usr/bin/env python3
"""Check a kernel .config: the only USB function the iPod can offer a
computer is the serial port (ACM). Fails the build on anything that could
expose storage (mass storage, the userspace gadget interfaces through
which a program could, and the legacy all-in-one gadgets) or on any USB
function not in the allowed list. With --test, the host side used only
by the loopback test kernel (dummy_hcd, the cdc-acm host driver) is also
allowed, but still no USB storage of any kind.

usage: check_usb_gadget.py [--test] path/to/.config
"""
import re
import sys

ALLOWED = {
    "USB_SUPPORT", "USB_COMMON", "USB_ARCH_HAS_HCD", "USB_GADGET",
    "USB_DWC2", "USB_DWC2_PERIPHERAL", "USB_CONFIGFS", "USB_CONFIGFS_ACM",
    "USB_F_ACM", "USB_U_SERIAL", "USB_LIBCOMPOSITE", "USB_ROLE_SWITCH",
    "USB_GADGET_VBUS_DRAW", "USB_GADGET_STORAGE_NUM_BUFFERS",
    "USB_DEFAULT_PERSIST", "USB_AUTOSUSPEND_DELAY",
    "USB_OHCI_LITTLE_ENDIAN",  # an architecture hint, no code
}
TEST_ALLOWED = {
    "USB", "USB_PCI", "USB_DUMMY_HCD", "USB_ACM", "USB_ANNOUNCE_NEW_DEVICES",
    "USB_DEFAULT_AUTHORIZATION_MODE",
}
FORBIDDEN = re.compile(
    r"^(USB_F_MASS_STORAGE|USB_CONFIGFS_MASS_STORAGE|USB_MASS_STORAGE|"
    r"USB_F_FS|USB_CONFIGFS_F_FS|USB_FUNCTIONFS.*|USB_GADGETFS|USB_RAW_GADGET|"
    r"USB_G_.*|USB_GADGET_TARGET|USB_F_TCM|USB_CONFIGFS_F_TCM|USB_STORAGE.*|"
    r"USB_UAS|USB_F_FS_.*|USB_CDC_COMPOSITE|USB_ZERO|USB_ETH.*|"
    r"USB_CONFIGFS_(?!ACM$).*|USB_F_(?!ACM$).*)$")


def main():
    args = sys.argv[1:]
    test = "--test" in args
    args = [a for a in args if a != "--test"]
    if len(args) != 1:
        sys.exit(__doc__)
    allowed = ALLOWED | (TEST_ALLOWED if test else set())
    bad = []
    for line in open(args[0]):
        m = re.match(r"^CONFIG_([A-Z0-9_]+)=(.*)$", line.strip())
        if not m or m.group(2) == "n":
            continue
        name = m.group(1)
        if FORBIDDEN.match(name):
            bad.append(name + " (could expose storage or is not the serial port)")
        elif (name.startswith("USB") and not name.startswith("USB_DWC2_")
              and name not in allowed):
            bad.append(name + " (not in the allowed USB list)")
    if bad:
        print("check_usb_gadget: refusing this kernel configuration:")
        for b in bad:
            print("  CONFIG_" + b)
        sys.exit(1)
    print("check_usb_gadget: USB is the serial port (ACM) only%s"
          % (" (plus the test host side)" if test else ""))


if __name__ == "__main__":
    main()
