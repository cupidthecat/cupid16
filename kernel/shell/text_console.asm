; @file BIOS text console operations.
cpu 286
bits 16
section .text.clear_text align=1
global clear_text

; Clear the 80x25 console and home its cursor without changing video mode.
clear_text:
    push bp
    mov ax,0x0600
    mov bh,7
    xor cx,cx
    mov dx,0x184f
    int 0x10
    mov ah,2
    xor bx,bx
    xor dx,dx
    int 0x10
    pop bp
    ret

section .text align=1

; number(unsigned long). The caller pops the argument. Preserve BP,
; use up to ten words for digits and clobber AX, BX, CX, DX and flags.
; Divide the high word first so the low quotient always fits in AX.
global number
extern putch
number:
    push bp
    mov bp,sp
    mov cx,[bp+4]
    mov ax,[bp+6]
    mov bx,10
.digit:
    xor dx,dx
    div bx
    xchg ax,cx
    div bx
    add dl,'0'
    push dx
    xchg ax,cx
    mov dx,ax
    or dx,cx
    jnz .digit
.emit:
    call putch
    pop dx
    cmp sp,bp
    jne .emit
    pop bp
    ret
