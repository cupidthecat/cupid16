; Native libc wrappers for the real-mode INT 80h interface.

bits 16
cpu 286

global open, read, write, close, _execve, brk, _sbrk, _lseek, sync, exit, _exit, errno
global fork, wait4, _getpid
global dup, dup2, pipe
global chdir, _getcwd, _read_directory
global mkdir, rmdir, unlink
global stat, lstat, fstat, reboot

section .text

; Define a near cdecl wrapper named by the first macro argument. The second
; supplies the syscall number and the third the number of word arguments to
; load into BX, CX and DX. INT 80h returns its result in AX. A negative result
; sets errno and becomes -1. BX and BP survive the call.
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
file_call unlink, 10, 1
file_call _execve, 11, 3
file_call chdir, 12, 1
file_call brk, 17, 1
file_call stat, 18, 2
file_call _lseek, 19, 3
file_call _getpid, 20, 1
file_call fstat, 28, 2
file_call sync, 36, 0
file_call mkdir, 39, 2
file_call rmdir, 40, 1
file_call dup, 41, 1
file_call pipe, 42, 1
file_call dup2, 45, 2
file_call reboot, 55, 3
file_call lstat, 57, 2
file_call _sbrk, 69, 2
file_call _getcwd, 256, 2
file_call _read_directory, 257, 2

; The mode argument is present only when O_CREAT is set.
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

; Terminate the program with the status from the caller's stack.
exit:
_exit:
    mov bp, sp
    mov bx, [bp + 2]
    mov ax, 1
    int 0x80
    jmp $

section .bss
errno: resw 1
