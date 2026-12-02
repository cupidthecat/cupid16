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
    /* Chained handlers run with the interrupted segment registers restored. */
    .irq_vectors : { *(.irq_vectors) } :code
    /* Pack initialized data after the code on disk. Leave a null near offset. */
    .data 0 : AT(ALIGN(ADDR(.irq_vectors) + SIZEOF(.irq_vectors), 2)) {
        . = 2;
        *(.rodata .rodata.* .data .data.*)
    } :data
    __data_source = LOADADDR(.data);
    __data_start = ADDR(.data);
    __data_size = SIZEOF(.data);
    __image_end = __data_source + __data_size;
    .bss (NOLOAD) : AT(__data_source + ADDR(.bss)) {
        __bss_start = .;
        *(.bss .bss.* COMMON)
    } :data
    __bss_size = SIZEOF(.bss);
    /* Reuse the loader scratch area below the code at physical 0x10000. */
    __kernel_ds = 0x0800;
    __stack_top = 0x10000 - 16 * __kernel_ds - 2;
    __stack_bottom = __stack_top + 2 - 0x3000;
    __stack_words = (__stack_top - __stack_bottom) / 2;
    /DISCARD/ : { *(.comment .eh_frame .note.GNU-stack) }

    ASSERT(entry == 0, "The BIOS loader jumps to offset zero")
    ASSERT(__image_end <= 0xC000, "The kernel payload exceeds the loader's 48 KiB limit")
    ASSERT(. <= __stack_bottom, "Kernel data and BSS overlap the foreground kernel stack")
}
