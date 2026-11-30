bits 16
cpu 286
org 0

%include "boot.inc"

entry:
    cli
    mov ax, cs
    mov ss, ax
    mov sp, 0xfffe
    mov ds, ax
    mov es, ax
    cld
    mov [boot_drive], dl
    call timer_install
    sti

    int 0x12
    mov [conventional_kib], ax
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
    jmp monitor

%include "timer.inc"
%include "console.inc"
%include "monitor.inc"

banner: db "Cupid16 real-mode console", 13, 10, "Type help for commands.", 13, 10, 0
%if DEBUG_BUILD
debug_banner: db "Debug build. Boot drive 0x", 0
%endif
boot_drive: db 0
conventional_kib: dw 0
