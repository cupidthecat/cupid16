; @file Copy a file or standard input to standard output, one sector at a time.
cpu 286
bits 16
section .text align=1
global _start

_start:
%include "apps/runtime/input.inc"
    mov si,bx
    mov dx,buffer
.read:
    mov bx,si
    mov ax,2
    mov cx,512
    call far [0]
    or ax,ax
    jz .done
    js .failed
    mov cx,ax
    mov ax,1
    mov bx,ax
    call far [0]
    cmp ax,cx
    je .read
    mov ax,1
.done:
    retf
.failed:
    mov dx,failed
    mov cx,failed_end-failed
    mov ax,1
    mov bx,2
    call far [0]
    mov ax,1
    retf

section .rodata align=1
failed db 'Cannot read file',10
failed_end:

section .bss align=2
buffer resb 512
