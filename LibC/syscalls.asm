; Native libc wrappers for the real-mode INT 80h interface.

bits 16
cpu 286

global open, read, write, close, _execve, brk, _sbrk, _lseek, sync, exit, _exit, errno
global fork, wait4, _getpid
global terminate_child
global utime, gettimeofday
global dup, dup2, pipe, fcntl
global chdir, _getcwd, _read_directory, _open_directory_at, _lstat_directory_at
global _read_directory_long
global mkdir, rmdir, rename, rename_noreplace, rename_if_current, link, unlink, symlink, readlink
global stat, lstat, fstat, reboot
global __cupid16_syscall_result
global media_read, media_lock, media_write
global mount, umount, get_mount

section .text

%include "libc_syscall.inc"

native_call read, 3, 3
native_call fork, 2, 0
native_call write, 4, 3
native_call close, 6, 1
native_call wait4, 7, 3
native_call link, 9, 2
native_call unlink, 10, 1
native_call _execve, 11, 3
native_call chdir, 12, 1
native_call brk, 17, 1
native_call stat, 18, 2
native_call _lseek, 19, 3
native_call _getpid, 20, 1
native_call fstat, 28, 2
native_call utime, 30, 2
native_call sync, 36, 0
native_call rename, 38, 2
native_call mkdir, 39, 2
native_call rmdir, 40, 1
native_call dup, 41, 1
native_call pipe, 42, 1
native_call dup2, 45, 2
native_call reboot, 55, 3
native_call lstat, 57, 2
native_call symlink, 58, 2
native_call readlink, 59, 3
native_call gettimeofday, 62, 2
native_call _sbrk, 69, 2
native_call _getcwd, 256, 2
native_call _read_directory, 257, 2
native_call media_read, 258, 3
native_call media_lock, 259, 2
native_call media_write, 260, 3
native_call rename_noreplace, 266, 2
native_call _open_directory_at, 273, 2
native_call _lstat_directory_at, 274, 3
native_call mount, 275, 3
native_call umount, 276, 1
native_call _read_directory_long, 277, 2
native_call get_mount, 278, 2
native_call rename_if_current, 285, 3
native_call terminate_child, 288, 1

; F_DUPFD, F_SETFD and F_SETFL take a third word from the cdecl stack.
fcntl:
    push bp
    mov bp, sp
    push bx
    mov bx, [bp + 4]
    mov cx, [bp + 6]
    xor dx, dx
    test cx, cx
    jz .argument
    cmp cx, 2
    je .argument
    cmp cx, 4
    jne .invoke
.argument:
    mov dx, [bp + 8]
.invoke:
    mov ax, 50
    int 0x80
    jmp __cupid16_syscall_result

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
__cupid16_syscall_result:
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
