; Split-I/D program with a second code segment and segment-word relocations.
; The parent and child meet in far text so IRQ0 must recognize its CS.
bits 16
cpu 286

section .header start=0 align=1
    dd 0x04300301
    db 64, 0
    dw 1
    dd near_end - near_start, data_end - data_start, 0, 0
    dw 512, 512
    dd 0
    dd 8, 16, 0, 0
    dd far_end - far_start, 8
    dw 0, 0, 0, 0

section .text follows=.header vstart=0 align=1
near_start:
    mov ax, ds
    cmp ax, [initial_ds]
    jne fail
    mov ax, cs
    cmp ax, [near_cs]
    jne fail
    call far [cs:far_pointer]
    ; A successful far return must also restore the original CS.
    mov bx, ax
    mov ax, 1
    int 0x80
fail:
    mov bx, 99
    mov ax, 1
    int 0x80
far_pointer:
    dw far_entry, 0
near_end:

section .far follows=.text vstart=0 align=1
far_start:
far_entry:
    mov ax, cs
    cmp ax, [cs:far_cs]
    jne .fail
    cmp ax, [near_cs]
    je .fail
    mov ax, 2
    int 0x80
    test ax, ax
    js .fail
    jz .child
    mov bx, ax
.wait_tick:
    cmp byte [cs:child_ran], 1
    je .wait_exit
    hlt
    jmp .wait_tick
.wait_exit:
    mov cx, child_status
    xor dx, dx
    mov ax, 7
    int 0x80
    cmp ax, bx
    jne .fail
    cmp word [child_status], 24 << 8
    jne .fail
    mov ax, 42
    retf
.child:
    mov byte [cs:child_ran], 1
    ; A failed replacement must return to this far instruction stream.
    mov bx, bad_path
    mov cx, startup
    mov dx, startup_end - startup
    mov ax, 11
    int 0x80
    cmp ax, -8
    jne .fail
    mov bx, next_path
    mov cx, startup
    mov dx, startup_end - startup
    mov ax, 11
    int 0x80
.fail:
    mov ax, 99
    retf
child_ran: db 0
far_cs: dw 0
far_end:

section .data follows=.far vstart=0 align=1
data_start:
    dw 0
near_cs: dw 0
initial_ds: dw 0
child_status: dw 0
bad_path: db "/bin/bad-rel", 0
next_path: db "/bin/near-rel", 0
startup: dw 0, 0, 0
startup_end:
data_end:

section .rel follows=.data align=1
    dd far_pointer + 2 - near_start
    dw 0xfffb, 80
    dd far_cs - far_start
    dw 0xfffb, 80
    dd near_cs - data_start
    dw 0xfffe, 80
    dd initial_ds - data_start
    dw 0xfffd, 80
