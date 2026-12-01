; Near cdecl adapters between the monitor command table and the filesystem.

global boot_drive, console_file_byte, console_file_number
extern filesystem_command, filesystem_append
extern filesystem_mount, filesystem_unmount, filesystem_open
extern filesystem_read, filesystem_seek, filesystem_close
extern filesystem_run

; Write the low byte of the stack argument to the console. DS is the kernel
; data segment. Clobbers AX and flags.
console_file_byte:
    push bp
    mov bp, sp
    mov ax, [bp + 4]
    pop bp
    jmp console_putc

; Print a cdecl word argument in decimal while preserving BX.
console_file_number:
    push bp
    mov bp, sp
    push bx
    mov ax, [bp + 4]
    call console_decimal
    pop bx
    pop bp
    ret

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

; Define the monitor entry named by the first macro argument. DS:DI points
; to the argument string passed to the near C routine named by the second.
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

; Open a temporary mount with the access selected by run or runw.
run_file:
    xor ax, ax
    jmp launch_file
run_writable_file:
    mov ax, 1
launch_file:
    push ax
    push di
    call filesystem_run
    add sp, 4
    ret
