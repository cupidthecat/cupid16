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
    __image_end = .;
    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.* COMMON)
    } :data
    __bss_size = SIZEOF(.bss);
    __stack_bottom = 0xD000;
    __stack_top = 0xFFFE;
    __stack_words = (__stack_top - __stack_bottom) / 2;
    /DISCARD/ : { *(.comment .eh_frame .note.GNU-stack) }

    ASSERT(entry == 0, "The BIOS loader jumps to offset zero")
    ASSERT(__image_end <= 0xC000, "The kernel payload exceeds the loader's 48 KiB limit")
    ASSERT(. <= __stack_bottom, "The kernel and BSS overlap the foreground kernel stack")
}
