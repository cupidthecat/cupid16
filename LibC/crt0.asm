; Startup for native C programs with separate code and data segments.

bits 16
cpu 286

global _start, environ
extern main, exit

section .text.start progbits alloc exec nowrite align=1

; SS:SP addresses argc followed by the near argument and environment vectors.
; DS and SS address the same segment. The loader has cleared BSS.
; Publish environ, call main, and use its result as the exit status.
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
