global boot_drive, console_file_byte
extern filesystem_command, filesystem_append

; Write the low byte of the stack argument to the console. DS is the kernel
; data segment. Clobbers AX and flags.
console_file_byte:
    push bp
    mov bp, sp
    mov ax, [bp + 4]
    pop bp
    jmp console_putc

show_file:
    xor ax, ax
    jmp run_file_command
show_files:
    mov ax, 1
run_file_command:
    push ax
    push di
    call filesystem_command
    add sp, 4
    ret

append_file:
    push di
    call filesystem_append
    add sp, 2
    ret
