bits 16
cpu 286

global _start, environ
extern main, exit

section .text.start progbits alloc exec nowrite align=1

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               _start
; SYNOPSIS:     Call the C entry point with the initial argument vectors.
; PASS:         SS:SP points to argc, argv, and the environment on entry.
;               DS and SS address the same segment. The loader has zeroed BSS.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
_start:
    mov bp, sp
    mov cx, [bp]
    lea bx, [bp + 2]
    mov ax, cx
    shl ax, 1
    add ax, bx
    add ax, 2
    mov [environ], ax
    xor bp, bp
    push ax
    push bx
    push cx
    call main
    push ax
    call exit

section .data.null progbits alloc noexec write align=2
    dw 0, 0

section .bss
environ: resw 1
