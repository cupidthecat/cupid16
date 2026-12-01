global exec_copy_to, exec_copy_from, exec_copy_between, exec_clear, exec_enter, exec_restart
extern exec_syscall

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

; Copy bytes between two disjoint program segments.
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

; Arguments are CS, DS, entry IP, initial SP, and the stack hint in DX.
; The program's exit syscall resumes this call and returns its status in AX.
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
    jmp enter_image

; Enter a replacement from the kernel stack. Keep the original console frame
; so the replacement's eventual exit returns to the same caller.
exec_restart:
    cli
    push bp
    mov bp, sp
enter_image:
    mov bx, [bp + 4]
    mov ax, [bp + 6]
    mov si, [bp + 8]
    mov cx, [bp + 10]
    mov dx, [bp + 12]
    mov [exec_user_cs], bx
    mov [exec_user_ss], ax
    mov ss, ax
    mov sp, cx
    mov ds, ax
    mov es, ax
    push word 0x0202
    push bx
    push si
    xor ax, ax
    xor bx, bx
    xor cx, cx
    xor si, si
    xor di, di
    xor bp, bp
    iret

; Save the caller's frame and dispatch system calls on the kernel stack.
exec_interrupt:
    push ds
    push es
    pusha
    mov bx, sp
    mov ax, ss
    cmp ax, [cs:exec_user_ss]
    jne .unsupported
    mov ax, [ss:bx + app_frame.cs]
    cmp ax, [cs:exec_user_cs]
    jne .unsupported
    cmp word [ss:bx + app_frame.ax], 1
    je .exit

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
    mov dx, [exec_user_ss]
    mov es, dx
    mov [es:bx + app_frame.ax], ax
    mov ss, dx
    mov sp, bx
    jmp .restore
.unsupported:
    mov word [ss:bx + app_frame.ax], -38
.restore:
    popa
    pop es
    pop ds
    iret
.exit:
    mov dx, [ss:bx + app_frame.bx]
    mov ax, cs
    mov ds, ax
    mov ss, ax
    mov sp, [exec_kernel_sp]
    mov word [exec_user_cs], 0
    mov word [exec_user_ss], 0
    mov ax, dx
    and ax, 0xff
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
exec_user_cs: resw 1
exec_user_ss: resw 1

section .text
