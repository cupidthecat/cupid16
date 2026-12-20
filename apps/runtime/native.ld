/* @file Map the Cupid16 program payload at offset 0100h, after its 20-byte disk header. */
OUTPUT_FORMAT(elf32-i386)
ENTRY(_start)
PROVIDE(stack_size = 2048);
SECTIONS {
    .header 0 : {
        BYTE(0x43) BYTE(0x31) BYTE(0x36) BYTE(0x58)
        SHORT(1) SHORT(SIZEOF(.text)) SHORT(SIZEOF(.data)) SHORT(SIZEOF(.resources))
        SHORT(__end - __zero) SHORT(stack_size) SHORT(_start) SHORT(0)
    }
    .text 256 : AT(20) { *(.start) *(.text .text.*) } =0x90
    .data . : AT(20 + SIZEOF(.text)) { *(.rodata .rodata.*) *(.data .data.*) }
    .resources . : AT(20 + SIZEOF(.text) + SIZEOF(.data)) { *(.resources) }
    __zero = .;
    .bss (NOLOAD) : { *(.bss .bss.* COMMON) }
    __end = .;
    /DISCARD/ : { *(.comment .note* .eh_frame*) }
    ASSERT(stack_size >= 1024 && __end + stack_size <= 65520, "invalid program or stack size")
}
