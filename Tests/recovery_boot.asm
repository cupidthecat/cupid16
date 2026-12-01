; Wait for a real BIOS Shift key event, then chain to the test volume.
; TARGET_DRIVE selects the second floppy or the first hard disk.

bits 16
cpu 286
org 0x0600

%define LOAD_ADDRESS 0x7c00
%define SECTOR_BYTES 512

    cli
    xor ax, ax
    mov ss, ax
    mov sp, LOAD_ADDRESS
    mov ds, ax
    mov es, ax
    cld
    ; Free 0000:7C00h for the next boot sector.
    mov si, LOAD_ADDRESS
    mov di, $$
    mov cx, SECTOR_BYTES / 2
    rep movsw
    jmp 0:relocated

relocated:
    sti
    mov ax, 0xb800
    mov es, ax
    xor di, di
    mov si, ready
    mov ah, 7
.marker:
    lodsb
    test al, al
    jz .wait
    stosw
    jmp .marker
.wait:
    ; Read the Shift flags without consuming a keystroke.
    mov ah, 2
    int 0x16
    test al, 3
    jnz .load
    hlt
    jmp .wait
.load:
    xor ax, ax
    mov es, ax
    mov ax, 0x0201
    mov bx, LOAD_ADDRESS
    mov cx, 1
    mov dx, TARGET_DRIVE
    stc
    int 0x13
    jc .failed
    mov dl, TARGET_DRIVE
    jmp 0:LOAD_ADDRESS
.failed:
    cli
    hlt
    jmp .failed

ready: db "Waiting for Shift", 0

times SECTOR_BYTES - 2 - ($ - $$) db 0
dw 0xaa55
