; Native libc wrappers for the real-mode INT 80h interface.

bits 16
cpu 286

global open, read, write, close, _execve, brk, _sbrk, _lseek, sync, exit, _exit, errno
global fork, wait4, _getpid
global utime, gettimeofday
global dup, dup2, pipe, fcntl
global chdir, _getcwd, _read_directory
global mkdir, rmdir, rename, rename_noreplace, link, unlink, symlink, readlink
global stat, lstat, fstat, reboot
global media_read, media_lock, media_write
global video_wait_event, video_transfer, video_get_palette, video_set_palette, video_read_row
global video_mode, video_fill, video_write_row, video_read_key, video_read_event

section .text

; The macro takes the exported name, syscall number and number of argument
; words. Copy up to three words from the near cdecl stack to BX, CX and DX
; with DS addressing application data. INT 80h returns its result in AX.
; Convert negative results to errno and -1. Preserve BX and BP.
%macro file_call 3
%1:
    push bp
    mov bp, sp
    push bx
%if %3 > 0
    mov bx, [bp + 4]
%endif
%if %3 > 1
    mov cx, [bp + 6]
%endif
%if %3 > 2
    mov dx, [bp + 8]
%endif
    mov ax, %2
    int 0x80
    jmp syscall_result
%endmacro

file_call read, 3, 3
file_call fork, 2, 0
file_call write, 4, 3
file_call close, 6, 1
file_call wait4, 7, 3
file_call link, 9, 2
file_call unlink, 10, 1
file_call _execve, 11, 3
file_call chdir, 12, 1
file_call brk, 17, 1
file_call stat, 18, 2
file_call _lseek, 19, 3
file_call _getpid, 20, 1
file_call fstat, 28, 2
file_call utime, 30, 2
file_call sync, 36, 0
file_call rename, 38, 2
file_call mkdir, 39, 2
file_call rmdir, 40, 1
file_call dup, 41, 1
file_call pipe, 42, 1
file_call dup2, 45, 2
file_call reboot, 55, 3
file_call lstat, 57, 2
file_call symlink, 58, 2
file_call readlink, 59, 3
file_call gettimeofday, 62, 2
file_call _sbrk, 69, 2
file_call _getcwd, 256, 2
file_call _read_directory, 257, 2
file_call media_read, 258, 3
file_call media_lock, 259, 2
file_call media_write, 260, 3
file_call video_mode, 261, 1
file_call video_fill, 262, 2
file_call video_write_row, 263, 2
file_call video_read_key, 264, 1
file_call video_read_event, 265, 1
file_call video_wait_event, 267, 2
file_call video_transfer, 268, 2
file_call video_get_palette, 269, 2
file_call video_set_palette, 270, 2
file_call video_read_row, 271, 2
file_call rename_noreplace, 266, 2

; F_DUPFD and F_SETFD take a third word. F_GETFD accepts just fd and command.
fcntl:
    push bp
    mov bp, sp
    push bx
    mov bx, [bp + 4]
    mov cx, [bp + 6]
    xor dx, dx
    cmp cx, 2
    ja .invoke
    cmp cx, 1
    je .invoke
    mov dx, [bp + 8]
.invoke:
    mov ax, 50
    int 0x80
    jmp syscall_result

; Open the path at the near offset in the first cdecl argument. The second
; word holds the flags. Read the third word for the creation mode only if
; O_CREAT is set. AX holds the descriptor or -1 with errno set.
open:
    push bp
    mov bp, sp
    push bx
    mov bx, [bp + 4]
    mov cx, [bp + 6]
    xor dx, dx
    test cx, 0o100
    jz .invoke
    mov dx, [bp + 8]
.invoke:
    mov ax, 5
    int 0x80

; Translate the signed AX result and restore the wrapper frame.
syscall_result:
    test ax, ax
    jns .done
    neg ax
    mov [errno], ax
    mov ax, -1
.done:
    pop bx
    pop bp
    ret

; End the program with the status word from the near cdecl stack. A valid
; exit syscall never returns to the caller.
exit:
_exit:
    mov bp, sp
    mov bx, [bp + 2]
    mov ax, 1
    int 0x80
    jmp $

section .bss
; Writable process-wide error code used by libc.
errno: resw 1
