OUTPUT_FORMAT(elf32-i386)
ENTRY(_start)

PHDRS
{
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    .text 0 : {
        FILL(0x90)
        KEEP(*(.text.start))
        *(.text .text.*)
    } :code

    .data 0 : AT(ALIGN(SIZEOF(.text), 2)) {
        KEEP(*(.data.null))
        *(.rodata .rodata.* .data .data.*)
    } :data

    .bss (NOLOAD) : { *(.bss .bss.* COMMON) } :data
    /DISCARD/ : { *(.comment .eh_frame .note.GNU-stack) }

    ASSERT(_start == 0, "The C startup must begin at offset zero")
}
