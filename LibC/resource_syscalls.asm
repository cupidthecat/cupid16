; Resource cache calls and a copy from a borrowed conventional-memory segment.

bits 16
cpu 286

extern __cupid16_syscall_result
global __resource_bind, __resource_control, __resource_copy

section .text
%include "libc_syscall.inc"

native_call __resource_bind, 283, 2
native_call __resource_control, 284, 3

; Near cdecl arguments are source segment, source offset, near destination
; and byte count. The caller bounds both spans. Preserve DS, ES, SI, DI
; and BP. AX, CX and flags may change.
__resource_copy:
    push bp
    mov bp, sp
    push ds
    push es
    push si
    push di
    push ds
    pop es
    mov ds, [bp + 4]
    mov si, [bp + 6]
    mov di, [bp + 8]
    mov cx, [bp + 10]
    cld
    rep movsb
    pop di
    pop si
    pop es
    pop ds
    pop bp
    ret
