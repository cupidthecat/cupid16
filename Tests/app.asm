; Guest fixture for split-I/D startup, argument strings and system call
; results.

bits 16
cpu 286

section .header start=0 align=1
    dd 0x04300301
    db 32, 0
    dw 0
    dd code_end - code_start, data_end - data_start, 16, start - code_start
    dw 0, 0
    dd 0

section .text start=32 vstart=0 align=1
code_start:
    jmp $                       ; The header must start execution at start.
start:
    mov bp, sp
    cmp word [bp], 2
    jne fail
    cmp word [bp + 6], 0
    jne fail
    cmp word [bp + 8], 0
    jne fail
    mov ax, cs
    mov bx, ds
    cmp ax, bx
    je fail
    mov ax, ss
    cmp ax, bx
    jne fail
    mov ax, es
    cmp ax, bx
    jne fail
    cmp dx, 4096
    jne fail
    cmp word [data_end], 0
    jne fail
    mov word [data_end], 0xafb5

    mov ax, 32767
    int 0x80
    cmp ax, -38
    jne fail
    mov ax, 36
    int 0x80
    test ax, ax
    jnz fail
    mov ax, 4
    mov bx, 3
    mov cx, greeting
    mov dx, greeting_size
    int 0x80
    cmp ax, -9
    jne fail
    mov ax, 4
    mov bx, 1
    mov cx, 0xfffe
    mov dx, 4
    int 0x80
    cmp ax, -14
    jne fail
    push ds
    mov ax, cs
    mov ds, ax
    mov ax, 4
    mov cx, greeting
    mov dx, 1
    int 0x80
    pop ds
    cmp ax, -14
    jne fail

    mov cx, greeting
    mov dx, greeting_size
    call write_stdout
    cmp ax, greeting_size
    jne fail
    mov si, [bp + 4]
    mov cx, si
    xor dx, dx
find_end:
    cmp byte [si], 0
    je print_argument
    inc si
    inc dx
    jmp find_end

; Write the argument at DS:CX using the length counted in DX.
print_argument:
    call write_stdout
    cmp ax, dx
    jne fail
    mov ax, 4
    mov bx, 2
    mov cx, newline
    mov dx, 1
    int 0x80
    cmp ax, 1
    jne fail
    mov bx, 37
    jmp exit

fail:
    mov cx, failure
    mov dx, failure_size
    call write_stdout
    mov bx, 99
exit:
    mov ax, 1
    int 0x80
    jmp $

write_stdout:
    mov ax, 4
    mov bx, 1
    int 0x80
    ret
code_end:

section .data follows=.text vstart=0 align=1
data_start:
    dw 0, 0
greeting: db "Hello, "
greeting_size equ $ - greeting
newline: db 10
failure: db "Application startup failed", 10
failure_size equ $ - failure
data_end:
