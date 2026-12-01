global timer_read
extern process_tick

struc irq_frame
    .regs: resw 8
    .es: resw 1
    .ds: resw 1
    .ip: resw 1
    .cs: resw 1
    .flags: resw 1
endstruc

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
; SYNOPSIS:     Advance the clock and dispatch on return from IRQ0.
; CALLED BY:    IRQ0.
; RETURN:       By IRET on the selected kernel stack.
; STRATEGY:     Let the BIOS update its clock and acknowledge the PIC first.
;               Keep firmware and nested IRQ0 frames on the interrupted stack.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
timer_irq:
    push ds
    push es
    pusha
    inc word [cs:tick_count]
    jnz .bios
    inc word [cs:tick_count + 2]
.bios:
    inc byte [cs:bios_timer_depth]
    cld
    pushf
    call far [cs:bios_irq0]
    cli
    dec byte [cs:bios_timer_depth]
    jnz .restore

    mov bx, sp
    mov ax, cs
    cmp [ss:bx + irq_frame.cs], ax
    jne .application
    mov dx, ss
    cmp dx, ax
    jne .restore
    mov ds, ax
    mov es, ax
    cld
    push bx
    call task_dispatch
    mov sp, ax
    jmp .restore
.application:
    mov dx, ss
    test dx, dx
    jz .restore
    cmp dx, [cs:process_segment]
    jne .restore
    mov dx, [ss:bx + irq_frame.cs]
    cmp dx, [cs:process_code]
    je .user_code
    test dx, dx
    jz .restore
    cmp dx, [cs:process_far_code]
    jne .restore
.user_code:
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, [exec_kernel_sp]
    cld
    push bx
    call process_tick
    jmp exec_resume
.restore:
    popa
    pop es
    pop ds
    iret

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
bios_timer_depth: resb 1

section .text
