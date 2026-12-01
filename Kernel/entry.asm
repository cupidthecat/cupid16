; The boot sector transfers control here with CS addressing the loaded kernel.

bits 16
cpu 286

section .text.entry progbits alloc exec nowrite align=1

%include "boot.inc"

global entry
extern __bss_start, __bss_size
extern kernel_arena, arena_init, arena_available, arena_largest
extern task_init, task_dispatch, task_finish
%if DEBUG_BUILD
extern arena_test, task_test
%endif

; DL holds the BIOS boot drive and DH holds the boot flags. Mask interrupts
; while setting up the stack, clearing BSS and installing interrupt handlers.
; The console starts after the kernel has initialized the arena.
entry:
    cli
    mov ax, cs
    mov ss, ax
    mov sp, 0xfffe
    mov ds, ax
    mov es, ax
    cld
    xor ax, ax
    mov di, __bss_start
    mov cx, __bss_size
    rep stosb
    mov [boot_drive], dl
    mov [volume_drive], dl
    test dh, BOOT_SYSTEM_VOLUME
    jnz .system_drive
    xor byte [volume_drive], 1
.system_drive:
    and dh, BOOT_SYSTEM_VOLUME
    mov [boot_flags], dh
    call task_init
    call timer_install
    call exec_install
    sti

    push ds
    push es
    int 0x12
    pop es
    pop ds
    mov [conventional_kib], ax
    push ax
    push word kernel_arena
    call arena_init
    add sp, 4
    call screen_clear
    call serial_init
    mov si, banner
    call console_print
%if DEBUG_BUILD
    mov si, debug_banner
    call console_print
    mov al, [boot_drive]
    call console_hex_byte
    call console_newline
%endif
    test byte [boot_flags], BOOT_SYSTEM_VOLUME
    jz monitor
    call filesystem_start
    jmp monitor

section .text

%include "timer.inc"
%include "task.inc"
%include "exec.inc"
%include "console.inc"
%include "floppy.inc"
%include "files.inc"
%include "monitor.inc"
%include "runtime.inc"
%if DEBUG_BUILD
%include "Tests/task_frame.inc"
%endif

section .rodata
banner: db "Cupid16 real-mode console", 13, 10, "Type help for commands.", 13, 10, 0
%if DEBUG_BUILD
debug_banner: db "Debug build. Boot drive 0x", 0
%endif

section .bss
boot_drive: resb 1
volume_drive: resb 1
boot_flags: resb 1
conventional_kib: resw 1

section .note.GNU-stack noalloc
