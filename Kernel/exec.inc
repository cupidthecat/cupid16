global exec_copy_to, exec_copy_from, exec_copy_between, exec_clear, exec_enter, exec_resume, exec_leave
extern exec_syscall
extern process_segment, process_code, process_far_code, process_frame

struc app_frame
    .di: resw 1
    .si: resw 1
    .bp: resw 1
    .sp: resw 1
    .bx: resw 1
    .dx: resw 1
    .cx: resw 1
    .ax: resw 1
    .es: resw 1
    .ds: resw 1
    .ip: resw 1
    .cs: resw 1
    .flags: resw 1
endstruc

; Install the foreground application's INT 80h handler with IRQs disabled.
; DS and ES both hold the kernel segment.
exec_install:
    push es
    xor ax, ax
    mov es, ax
    mov word [es:0x80 * 4], exec_interrupt
    mov [es:0x80 * 4 + 2], cs
    pop es
    ret

; Copy near kernel bytes to a program segment.
exec_copy_to:
    push bp
    mov bp, sp
    push si
    push di
    push es
    mov es, [bp + 4]
    mov di, [bp + 6]
    mov si, [bp + 8]
    mov cx, [bp + 10]
    cld
    rep movsb
    pop es
    pop di
    pop si
    pop bp
    ret

; Copy program bytes to a near kernel buffer.
exec_copy_from:
    push bp
    mov bp, sp
    push si
    push di
    push ds
    push es
    push ds
    pop es
    mov di, [bp + 4]
    mov ds, [bp + 6]
    mov si, [bp + 8]
    mov cx, [bp + 10]
    cld
    rep movsb
    pop es
    pop ds
    pop di
    pop si
    pop bp
    ret

; Copy bytes between disjoint ranges in program memory.
; Stack arguments are destination segment and offset, source segment and
; offset, then the byte count.
exec_copy_between:
    push bp
    mov bp, sp
    push si
    push di
    push ds
    push es
    mov es, [bp + 4]
    mov di, [bp + 6]
    mov ds, [bp + 8]
    mov si, [bp + 10]
    mov cx, [bp + 12]
    cld
    rep movsb
    pop es
    pop ds
    pop di
    pop si
    pop bp
    ret

; Clear the program's data, BSS, heap and stack before loading its image.
exec_clear:
    push bp
    mov bp, sp
    push es
    push di
    mov es, [bp + 4]
    mov cx, [bp + 6]
    xor ax, ax
    xor di, di
    cld
    rep stosb
    pop di
    pop es
    pop bp
    ret

; Save the console frame before entering the first application in the group.
exec_enter:
    push bp
    mov bp, sp
    pushf
    cli
    push ds
    push es
    push bx
    push si
    push di
    mov [exec_kernel_sp], sp

; Restore the selected application frame without changing the console frame.
exec_resume:
    cli
    mov ax, [process_segment]
    mov bx, [process_frame]
    mov ss, ax
    mov sp, bx
    jmp exec_restore

; Save the caller's frame and dispatch system calls on the kernel stack.
exec_interrupt:
    push ds
    push es
    pusha
    mov bx, sp
    mov ax, ss
    test ax, ax
    jz .unsupported
    cmp ax, [cs:process_segment]
    jne .unsupported
    mov ax, [ss:bx + app_frame.cs]
    cmp ax, [cs:process_code]
    je .user_code
    test ax, ax
    jz .unsupported
    cmp ax, [cs:process_far_code]
    jne .unsupported
.user_code:

    mov [cs:exec_user_sp], bx
    mov bp, [ss:bx + app_frame.ax]
    mov dx, [ss:bx + app_frame.ds]
    mov cx, [ss:bx + app_frame.dx]
    mov si, [ss:bx + app_frame.cx]
    mov di, [ss:bx + app_frame.bx]
    mov ax, cs
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, [exec_kernel_sp]
    cld
    push bx                    ; Bottom of the live application interrupt frame
    push dx
    push cx
    push si
    push di
    push bp
    sti
    call exec_syscall
    cli
    mov bx, [exec_user_sp]
    mov dx, [process_segment]
    mov es, dx
    mov [es:bx + app_frame.ax], ax
    mov ss, dx
    mov sp, bx
    jmp exec_restore
.unsupported:
    mov word [ss:bx + app_frame.ax], -38
exec_restore:
    popa
    pop es
    pop ds
    iret

; Return the foreground group's status to the original console call.
exec_leave:
    cli
    mov bp, sp
    mov ax, [bp + 2]
    mov sp, [exec_kernel_sp]
    mov word [process_far_code], 0
    mov word [process_code], 0
    mov word [process_segment], 0
    pop di
    pop si
    pop bx
    pop es
    pop ds
    popf
    pop bp
    ret

section .bss
exec_kernel_sp: resw 1
exec_user_sp: resw 1

section .text
