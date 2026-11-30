;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               timer_install
; SYNOPSIS:     Install the kernel tick counter on the BIOS IRQ0 vector.
; PASS:         DS = kernel data segment, interrupts disabled
; RETURN:       ES = kernel data segment
; DESTROYED:    AX, flags
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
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

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               timer_irq
; SYNOPSIS:     Advance the kernel tick counter and chain to firmware.
; CALLED BY:    IRQ0.
; RETURN:       Through the BIOS interrupt handler.
; DESTROYED:    Nothing.
; STRATEGY:     Leave the PIC acknowledgment and BIOS clock to firmware.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
timer_irq:
    pushf
    inc word [cs:tick_count]
    jnz .chain
    inc word [cs:tick_count + 2]
.chain:
    popf
    jmp far [cs:bios_irq0]

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               timer_read
; SYNOPSIS:     Snapshot the counter without a torn read.
; PASS:         DS = kernel data segment
; RETURN:       DX:AX = tick count
; DESTROYED:    Nothing else.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
timer_read:
    pushf
    cli
    mov ax, [tick_count]
    mov dx, [tick_count + 2]
    popf
    ret

section .bss
bios_irq0: resw 2
tick_count: resw 2

section .text
