OUTPUT_FORMAT(elf32-i386)
ENTRY(entry)

PHDRS
{
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 0;
    .text : {
        /* Use single-byte NOPs in the gaps between 16-bit code sections. */
        FILL(0x90)
        KEEP(*(.text.entry))
        *(.text .text.*)
    } :code
    .rodata : { *(.rodata .rodata.*) } :code
    .data : { *(.data .data.*) } :data
    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.* COMMON)
    } :data
    __bss_size = SIZEOF(.bss);
    /DISCARD/ : { *(.comment .eh_frame .note.GNU-stack) }

    ASSERT(entry == 0, "The BIOS loader jumps to offset zero")
    ASSERT(. <= 0xC000, "The kernel and BSS exceed their 48 KiB reservation")
}
