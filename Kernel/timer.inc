; Keep the BIOS clock and keyboard services working while counting IRQ0.
timer_install:
    xor ax, ax
    mov es, ax
    mov ax, [es:0x08 * 4]
    mov [bios_irq0], ax
    mov ax, [es:0x08 * 4 + 2]
    mov [bios_irq0 + 2], ax
    mov word [es:0x08 * 4], timer_irq
    mov [es:0x08 * 4 + 2], cs
    push ds
    pop es
    ret

timer_irq:
    pushf
    inc word [cs:tick_count]
    jnz .chain
    inc word [cs:tick_count + 2]
.chain:
    popf
    jmp far [cs:bios_irq0]

; Return a consistent snapshot in DX:AX.
timer_read:
    pushf
    cli
    mov ax, [tick_count]
    mov dx, [tick_count + 2]
    popf
    ret

bios_irq0: dw 0, 0
tick_count: dw 0, 0
