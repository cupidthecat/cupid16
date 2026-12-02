; IRQ0 chaining, register-frame dispatch and a 32-bit tick counter.

global timer_read
extern process_tick

; The CPU's interrupt frame follows the segment registers and PUSHA words.
struc irq_frame
    .regs: resw 8
    .es: resw 1
    .ds: resw 1
    .ip: resw 1
    .cs: resw 1
    .flags: resw 1
endstruc

; Install the IRQ0 vector with interrupts disabled and DS addressing kernel
; data. Save the BIOS vector for chaining. Leave ES equal to DS. AX and flags
; may change.
timer_install:
    xor ax, ax
    mov es, ax
    mov ax, [es:0x08 * 4]
    mov [cs:bios_irq0], ax
    mov ax, [es:0x08 * 4 + 2]
    mov [cs:bios_irq0 + 2], ax
    mov word [es:0x08 * 4], timer_irq
    mov [es:0x08 * 4 + 2], cs
    push ds
    pop es
    ret

; Save the interrupted registers on its stack and chain to the BIOS for clock
; maintenance and PIC acknowledgment. Dispatch only the outermost eligible
; frame. IRET resumes the selected kernel task or application.
timer_irq:
    push ds
    push es
    pusha
    push ds
    push word __kernel_ds
    pop ds
    inc word [tick_count]
    jnz .bios
    inc word [tick_count + 2]
.bios:
    inc byte [bios_timer_depth]
    pop ds
    cld
    pushf
    call far [cs:bios_irq0]
    cli
    push word __kernel_ds
    pop ds
    dec byte [bios_timer_depth]
    jnz .restore

    mov bx, sp
    mov ax, cs
    cmp [ss:bx + irq_frame.cs], ax
    jne .application
    mov dx, ss
    cmp dx, __kernel_ds
    jne .restore
    push ds
    pop es
    cld
    push bx
    call task_dispatch
    mov sp, ax
    jmp .restore
.application:
    mov dx, ss
    test dx, dx
    jz .restore
    cmp dx, [process_segment]
    jne .restore
    mov dx, [ss:bx + irq_frame.cs]
    cmp dx, [process_code]
    je .user_code
    test dx, dx
    jz .restore
    cmp dx, [process_far_code]
    jne .restore
.user_code:
    mov ax, ds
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

; Read the tick count into DX:AX with DS addressing kernel data. Mask IRQ0
; across the two loads and restore the caller's flags.
timer_read:
    pushf
    cli
    mov ax, [tick_count]
    mov dx, [tick_count + 2]
    popf
    ret

section .irq_vectors progbits alloc noexec align=2
bios_irq0: dd 0

section .bss
tick_count: resw 2
; Nesting depth while the chained BIOS IRQ0 routine runs.
bios_timer_depth: resb 1

section .text
