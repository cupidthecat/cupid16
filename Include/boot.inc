; The boot sector and kernel use the same 1.44 MB geometry and kernel load
; limits.

%define KERNEL_SEGMENT 0x1000
%define BOOT_SYSTEM_VOLUME 1
%define SECTOR_SIZE 512
%define SECTORS_PER_TRACK 18
%define HEADS_PER_CYLINDER 2
%define FLOPPY_SECTORS 2880
%define MAX_KERNEL_SECTORS 96

; Convert the zero-based sector in AX to BIOS coordinates. CH holds the
; cylinder, CL the one-based sector and DH the head. The calculation also
; overwrites AX, BX and DL.
%macro floppy_chs 0
    xor dx, dx
    mov bx, SECTORS_PER_TRACK
    div bx
    mov cx, dx
    inc cx
    xor dx, dx
    mov bx, HEADS_PER_CYLINDER
    div bx
    mov ch, al
    mov dh, dl
%endmacro
