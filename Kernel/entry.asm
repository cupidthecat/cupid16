; The boot sector transfers control here with CS addressing the loaded kernel.

bits 16
cpu 286

section .text.entry progbits alloc exec nowrite align=1

%include "boot.inc"
%include "disk_chs.inc"

global entry, boot_drive
extern __kernel_ds, __data_source, __data_start, __data_size
extern __bss_start, __bss_size, __stack_top
extern kernel_arena, arena_init, arena_available, arena_largest
extern task_init, task_dispatch, task_finish
%if DEBUG_BUILD
extern arena_test, task_test
extern __stack_bottom, __stack_words
%define STACK_PATTERN 0xa55a
%endif

; DL holds the BIOS boot drive and DH holds the boot flags. The hard disk
; loader also filled the disk record at 0000:0500. Mask interrupts while
; setting up the data segment and stack and installing the interrupt handlers.
; The console starts after the kernel has initialized the arena.
entry:
    cli
    mov ax, __kernel_ds
    mov ss, ax
    mov sp, __stack_top
    mov es, ax
    push cs
    pop ds
    cld
    ; The initialized bytes follow the code in the loader's packed image.
    mov si, __data_source
    mov di, __data_start
    mov cx, __data_size
    rep movsb
    push es
    pop ds
    xor ax, ax
    mov di, __bss_start
    mov cx, __bss_size
    rep stosb
%if DEBUG_BUILD
    mov di, __stack_bottom
    mov cx, __stack_words
    mov ax, STACK_PATTERN
    rep stosw
%endif
    mov [boot_drive], dl
    mov [volume_drive], dl
    test dh, BOOT_SYSTEM_VOLUME
    jnz .system_drive
    xor byte [volume_drive], 1
.system_drive:
    mov [boot_flags], dh
    mov word [volume_sectors], FLOPPY_SECTORS
    test dh, BOOT_HARD_DISK
    jz .disk_ready
    push ds
    xor ax, ax
    mov ds, ax
    mov si, BOOT_DISK_INFO
    mov di, volume_disk
    mov cx, boot_disk_size / 2
    rep movsw
    pop ds
.disk_ready:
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

    ; A held Shift key opens the monitor without reading the startup file.
    mov ah, 2
    push ds
    push es
    int 0x16
    pop es
    pop ds
    test al, 3                     ; Bits 0 and 1 indicate right and left Shift.
    jz .configured_start
    mov si, recovery_override
    call console_print
    jmp monitor
.configured_start:
    call filesystem_start
    jmp monitor

section .text

%include "timer.inc"
%include "rtc.inc"
%include "task.inc"
%include "exec.inc"
%include "console.inc"
%include "Input/Mouse/serial_mouse.inc"
%include "Input/Mouse/ps2_mouse.inc"
%include "disk.inc"
%include "video.inc"
%include "files.inc"
%include "monitor.inc"
%include "power.inc"
%include "runtime.inc"
%if DEBUG_BUILD
%include "Tests/task_frame.inc"
%endif

section .rodata
banner: db "Cupid16 real-mode console", 13, 10, "Type help for commands.", 13, 10, 0
recovery_override: db "Recovery selected at the keyboard.", 13, 10, 0
%if DEBUG_BUILD
debug_banner: db "Debug build. Boot drive 0x", 0
%endif

section .bss
boot_drive: resb 1
volume_drive: resb 1
; Floppy mounts use only the sector count. Hard disk mounts use the full record.
volume_disk: resb boot_disk_size
volume_sectors equ volume_disk + boot_disk.sectors
boot_flags: resb 1
conventional_kib: resw 1

section .note.GNU-stack noalloc
