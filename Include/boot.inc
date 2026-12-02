; Boot drive flags, disk handoff and real-mode kernel placement.

%define KERNEL_SEGMENT 0x1000
%define BOOT_SYSTEM_VOLUME 1
%define BOOT_HARD_DISK 2
; The partition boot sector fills this record at physical 0500h, between
; the BIOS data area and the relocated MBR. The kernel copies it before
; transferring sectors.
%define BOOT_DISK_INFO 0x0500
struc boot_disk
    .start:     resd 1  ; First partition sector as a BIOS disk LBA.
    .sectors:   resw 1  ; Number of sectors in the partition.
    .track:     resw 1  ; Sectors per track.
    .cylinder:  resw 1  ; Sectors per cylinder.
    .last:      resw 1  ; Highest cylinder number reported by the BIOS.
endstruc

%define SECTOR_SIZE 512
%define SECTORS_PER_TRACK 18
%define HEADS_PER_CYLINDER 2
%define FLOPPY_SECTORS 2880
; The load starts at physical 10000h. Each BIOS read must fit below 20000h,
; where the kernel begins allocating application segments.
%define MAX_KERNEL_SECTORS 128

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
