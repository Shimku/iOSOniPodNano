ENTRY(runner_main)
SECTIONS {
    .text : {
        *(.text.entry)
        *(.text*)
        *(.rodata*)
    }
    .data : {
        *(.data*)
    }
    .bss : {
        *(.bss*)
        *(COMMON)
    }
}
