; Exit 24 when a 48-byte header relocates a word to the process's DS.
bits 16
cpu 286

section .header start=0 align=1
    dd 0x04300301
    db 48, 0
    dw 1
    dd code_end - start, 2, 0, 0
    dw 512, 512
    dd 0
    dd 0, 8, 0, 0

section .text follows=.header vstart=0 align=1
start:
    mov ax, ds
    cmp ax, [data_segment]
    mov bx, 24
    je .exit
    inc bx
.exit:
    mov ax, 1
    int 0x80
code_end:

section .data follows=.text vstart=0 align=1
data_segment: dw 0

section .rel follows=.data align=1
    ; Relocate the word at data offset zero to the program's data segment.
    dd 0
    dw 0xfffd, 80
