; @file Tiny model C89 startup and native call wrapper.
cpu 286
bits 16
section .start progbits alloc exec nowrite align=1
global _start
extern main
; DS = ES = SS = CS. SI points at the argument string. The loader
; cleared BSS. Use four bytes for the argument and near return.
_start:
    push si
    call main
    pop cx
    retf

section .text align=1
global native
; native(op, handle, count, offset). C pops four words. The service
; uses 20 bytes on this stack. Clobbers AX, BX, CX, DX and flags.
native:
    mov bx,sp
    mov ax,[bx+2]
    mov cx,[bx+6]
    mov dx,[bx+8]
    mov bx,[bx+4]
    call far [0]
    ret
