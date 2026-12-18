/** @file Keep code, data and stack in a single real-mode segment. */
OUTPUT_FORMAT(elf32-i386)
ENTRY(_start)
SECTIONS {
    . = 0;
    .text : { *(.start) *(.text .text.*) } =0x90
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    __bss = .;
    .bss (NOLOAD) : { *(.bss .bss.* COMMON) }
    __end = .;
    /DISCARD/ : { *(.comment .note* .eh_frame*) }
    ASSERT(__end <= limit, "16-bit image overlaps the reserved stack")
}
