; Real-mode application entry, register frames and transfers across kernel and
; user segments.

global exec_copy_to, exec_copy_from, exec_copy_between, exec_clear, exec_enter, exec_resume, exec_leave
extern exec_syscall
extern process_segment, process_code, process_far_code, process_frame

; Stack layout after the CPU saves FLAGS, CS and IP and the handler pushes DS,
; ES and the general registers. Keep this in step with process.c.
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

; Install the INT 80h vector with interrupts disabled. CS supplies the handler
; segment. ES is preserved. AX and flags may change.
exec_install:
    push es
    xor ax, ax
    mov es, ax
    mov word [es:0x80 * 4], exec_interrupt
    mov [es:0x80 * 4 + 2], cs
    pop es
    ret

; Copy from the kernel data segment to user memory. Near cdecl arguments are
; destination segment, destination offset, source offset and byte count.
; CX ends at zero and DF is clear.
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

; Copy from user memory to the kernel data segment. Near cdecl arguments are
; destination offset, source segment, source offset and byte count.
; CX ends at zero and DF is clear.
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

; Copy bytes between disjoint ranges in program memory. Near cdecl arguments
; are destination segment and offset, source segment and offset, then the
; byte count. CX ends at zero and DF is clear.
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

; Zero the byte count given by the second near cdecl argument, starting at
; offset zero in the segment named by the first. AX and CX are cleared.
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

; Save the console stack pointer, cdecl-preserved registers, DS, ES and
; flags before entering the foreground group through IRET. DS must address
; kernel data. The near call returns when exec_leave restores the frame.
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

; Resume the selected application from its saved SS:SP. DS must address
; kernel data. Mask interrupts until IRET restores the application's flags.
exec_resume:
    cli
    mov ax, [process_segment]
    mov bx, [process_frame]
    mov ss, ax
    mov sp, bx
    jmp exec_restore

; INT 80h supplies the syscall number in AX and up to three words in BX,
; CX and DX. DS addresses the caller's data. The handler checks the caller's
; code and stack segments before switching to the console's kernel stack.
; On an ordinary return, IRET restores the caller with the result in AX.
exec_interrupt:
    push ds
    push es
    pusha
    push word __kernel_ds
    pop ds
    mov bx, sp
    mov ax, ss
    test ax, ax
    jz .unsupported
    cmp ax, [process_segment]
    jne .unsupported
    mov ax, [ss:bx + app_frame.cs]
    cmp ax, [process_code]
    je .user_code
    test ax, ax
    jz .unsupported
    cmp ax, [process_far_code]
    jne .unsupported
.user_code:

    mov [exec_user_sp], bx
    mov bp, [ss:bx + app_frame.ax]
    mov dx, [ss:bx + app_frame.ds]
    mov cx, [ss:bx + app_frame.dx]
    mov si, [ss:bx + app_frame.cx]
    mov di, [ss:bx + app_frame.bx]
    mov ax, ds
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

; End the foreground group. Take the status as a near cdecl word and resume
; the original exec_enter call with that status in AX. Restore the console's
; saved registers, stack pointer and flags.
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
; Stack offset of the saved console frame.
exec_kernel_sp: resw 1
; Stack offset of the syscall caller's interrupted frame.
exec_user_sp: resw 1

section .text
