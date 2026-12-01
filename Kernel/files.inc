global boot_drive, console_file_byte
extern filesystem_command, filesystem_append
extern filesystem_mount, filesystem_unmount, filesystem_open
extern filesystem_read, filesystem_seek, filesystem_close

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

; The command dispatcher passes the argument string in DI.
%macro file_monitor_command 2
%1:
    push di
    call %2
    add sp, 2
    ret
%endmacro

file_monitor_command append_file, filesystem_append
file_monitor_command mount_files, filesystem_mount
file_monitor_command unmount_files, filesystem_unmount
file_monitor_command open_file, filesystem_open
file_monitor_command read_file, filesystem_read
file_monitor_command seek_file, filesystem_seek
file_monitor_command close_file, filesystem_close
