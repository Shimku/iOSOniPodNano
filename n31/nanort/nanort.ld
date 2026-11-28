/* nanort: runs from DRAM base. 0x0bd00000..0x0be00000 holds the file table,
 * boot args, the second frame buffer (0x0bd20000), stacks and page table; 0x0be00000.. is the frame buffer and the log (see pack.py). */
ENTRY(_start)
NANORT_TTB = 0x0bdfc000;
MEMORY { DRAM (rwx) : ORIGIN = 0x08000000, LENGTH = 0x01e00000 }
SECTIONS
{
    .text : { KEEP(*(.text.entry)) *(.text*) *(.rodata*) } > DRAM
    .ARM.exidx : { *(.ARM.exidx*) } > DRAM
    .data : { *(.data*) } > DRAM
    . = ALIGN(16);
    __image_end = .;
    .bss (NOLOAD) : { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end = .; } > DRAM
    . = ALIGN(4096);
    __heap_start = .;
    __stack_top = 0x0bdf0000;
    __exc_stack_top = 0x0bdf8000;
    /DISCARD/ : { *(.comment) *(.note*) }
}
