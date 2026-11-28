/* Linux shim: runs at 0x09000000, before zImage at 0x09001000. */
ENTRY(_start)
SECTIONS
{
    . = 0x09000000;
    .text : { *(.text.entry) *(.text*) *(.rodata*) }
    .data : { *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
    ASSERT(. <= 0x09001000, "shim too big")
}
