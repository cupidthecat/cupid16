; Guest fixture for opening, reading, seeking and closing files through INT
; 80h.

bits 16
cpu 286

section .header start=0 align=1
    dd 0x04300301
    db 32, 0
    dw 1
    dd code_end - start, data_end - data_start, 42, 0
    dw 0, 0
    dd 0

section .text start=32 vstart=0 align=1
start:
    ; Reject invalid paths, pointers, and open modes before assigning a handle.
    mov bx, missing_path
    call open_path
    cmp ax, -2
    jne fail
    mov bx, directory_path
    call open_path
    cmp ax, 3
    jne fail
    ; Legacy call 64 returns one directory entry with a 26-byte name field.
    mov bx, ax
    mov ax, 64
    mov cx, buffer
    mov dx, 1
    int 0x80
    cmp ax, 1
    jne fail
    cmp word [buffer], 2
    jne fail
    cmp word [buffer + 8], 1
    jne fail
    cmp word [buffer + 10], '.'
    jne fail
    mov ax, 3
    mov cx, buffer
    mov dx, 1
    int 0x80
    cmp ax, -21
    jne fail
    mov ax, 6
    int 0x80
    test ax, ax
    jne fail
    mov bx, 0xffff
    call open_path
    cmp ax, -14
    jne fail
    mov ax, 5
    mov bx, welcome_path
    mov cx, 1
    int 0x80
    cmp ax, -30
    jne fail

    ; Two opens of the same file start with separate positions.
    mov bx, welcome_path
    call open_path
    cmp ax, 3
    jne fail
    mov bx, absolute_path
    call open_path
    cmp ax, 4
    jne fail
    mov bx, 3
    mov dx, 4
    call read_buffer
    cmp ax, 4
    jne fail
    cmp word [buffer], 'We'
    jne fail
    cmp word [buffer + 2], 'lc'
    jne fail

    mov bx, 4
    mov dx, 2
    call read_buffer
    cmp ax, 2
    jne fail
    cmp word [buffer], 'We'
    jne fail
    mov ax, 3
    mov bx, 4
    mov cx, 0xfffe
    mov dx, 4
    int 0x80
    cmp ax, -14
    jne fail

    mov bx, 3
    mov dx, 2
    call seek_offset
    test ax, ax
    jnz fail
    cmp word [offset], 29
    jne fail
    cmp word [offset + 2], 0
    jne fail
    mov dx, 12
    call read_buffer
    cmp ax, 7
    jne fail
    cmp word [buffer], 'lo'
    jne fail
    cmp byte [buffer + 6], 10
    jne fail
    mov dx, 1
    call read_buffer
    test ax, ax
    jnz fail

    ; A failed seek must preserve both the file position and the input offset.
    mov word [offset], 0xffff
    mov word [offset + 2], 0x7fff
    xor dx, dx
    call seek_offset
    test ax, ax
    jnz fail
    mov word [offset], 1
    mov word [offset + 2], 0
    mov dx, 1
    call seek_offset
    cmp ax, -22
    jne fail
    cmp word [offset], 1
    jne fail
    mov word [offset], 0
    call seek_offset
    test ax, ax
    jnz fail
    cmp word [offset], 0xffff
    jne fail
    cmp word [offset + 2], 0x7fff
    jne fail
    mov bx, 1
    mov dx, 2
    call seek_offset
    cmp ax, -29
    jne fail

    ; Read from a double-indirect block beyond the 16-bit offset range.
    mov bx, sparse_path
    call open_path
    cmp ax, 5
    jne fail
    mov bx, ax
    mov word [offset], 531456 & 0xffff
    mov word [offset + 2], 531456 >> 16
    xor dx, dx
    call seek_offset
    test ax, ax
    jnz fail
    mov dx, 6
    call read_buffer
    cmp ax, 6
    jne fail
    cmp word [buffer], 'do'
    jne fail
    cmp word [buffer + 2], 'ub'
    jne fail
    cmp word [buffer + 4], 'le'
    jne fail

    ; Exhaust the table, reuse a closed descriptor, and leave cleanup to exit.
    mov si, 6
fill_table:
    mov bx, welcome_path
    call open_path
    cmp ax, si
    jne fail
    inc si
    cmp si, 11
    jb fill_table
    mov bx, welcome_path
    call open_path
    cmp ax, -24
    jne fail
    mov bx, 3
    call close_file
    test ax, ax
    jnz fail
    call close_file
    cmp ax, -9
    jne fail
    mov bx, 0
    call close_file
    test ax, ax
    jnz fail
    mov bx, welcome_path
    call open_path
    test ax, ax
    jnz fail

    mov cx, success
    mov dx, success_size
    mov ax, 4
    mov bx, 1
    int 0x80
    xor bx, bx
    jmp exit

fail:
    mov cx, failure
    mov dx, failure_size
    mov ax, 4
    mov bx, 2
    int 0x80
    mov bx, 99
exit:
    mov ax, 1
    int 0x80
    jmp $

open_path:
    mov ax, 5
    xor cx, cx
    xor dx, dx
    int 0x80
    ret

read_buffer:
    mov ax, 3
    mov cx, buffer
    int 0x80
    ret

seek_offset:
    mov ax, 19
    mov cx, offset
    int 0x80
    ret

close_file:
    mov ax, 6
    int 0x80
    ret
code_end:

section .data follows=.text vstart=0 align=1
data_start:
    dw 0, 0
offset: dd -7
missing_path: db "/missing", 0
directory_path: db "/etc", 0
welcome_path: db "etc/welcome", 0
absolute_path: db "/etc/welcome", 0
sparse_path: db "/etc/sparse", 0
success: db "File syscalls passed", 10
success_size equ $ - success
failure: db "File syscall test failed", 10
failure_size equ $ - failure
data_end:
buffer equ data_end
