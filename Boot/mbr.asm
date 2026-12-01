; Load the active MINIX partition's boot sector, then hand it the partition
; record at DS:SI and the BIOS drive number in DL.

bits 16
cpu 286
org 0x0600

%include "disk_chs.inc"

%define BIOS_BOOT_ADDRESS 0x7c00
%define SECTOR_BYTES 512
%define PARTITION_BYTES 16
%define PARTITION_COUNT 4
%define MINIX_PARTITION 0x81

    ; Relocate the whole MBR so the partition boot sector can reuse 0000:7C00h.
    cli
    xor ax, ax
    mov ss, ax
    mov sp, BIOS_BOOT_ADDRESS
    mov ds, ax
    mov es, ax
    cld
    mov si, BIOS_BOOT_ADDRESS
    mov di, $$
    mov cx, SECTOR_BYTES / 2
    rep movsw
    jmp 0:relocated

relocated:
    mov [drive], dl
    sti
    mov si, partition_table
    xor di, di
    mov cx, PARTITION_COUNT
.scan:
    mov al, [si]
    test al, al
    jz .next
    cmp al, 0x80
    jne invalid
    test di, di
    jnz invalid
    mov di, si
.next:
    add si, PARTITION_BYTES
    loop .scan
    test di, di
    jz missing
    cmp byte [di + 4], MINIX_PARTITION
    jne invalid
    mov ax, [di + 8]
    or ax, [di + 10]
    jz invalid
    cmp word [di + 14], 0
    jne invalid
    cmp word [di + 12], 4
    jb invalid

    ; Convert the partition's LBA using the current BIOS geometry.
    mov dl, [drive]
    mov ah, 8
    push di
    push ds
    push es
    stc
    int 0x13
    pop es
    pop ds
    pop di
    jc invalid
    cld
    record_disk_geometry track_sectors, cylinder_sectors, last_cylinder, invalid
    ; Check that the last partition sector also fits the BIOS geometry.
    mov ax, [di + 12]
    dec ax
    xor dx, dx
    add ax, [di + 8]
    adc dx, [di + 10]
    jc invalid
    call sector_chs
    mov bp, 3
.retry:
    mov ax, [di + 8]
    mov dx, [di + 10]
    call sector_chs
    mov dl, [drive]
    mov bx, BIOS_BOOT_ADDRESS
    mov ax, 0x0201
    call bios_disk
    jnc .loaded
    xor ax, ax
    call bios_disk
    dec bp
    jnz .retry
    mov si, read_error
    jmp failure
.loaded:
    cmp word [BIOS_BOOT_ADDRESS + SECTOR_BYTES - 2], 0xaa55
    jne invalid
    mov si, di
    mov dl, [drive]
    jmp 0:BIOS_BOOT_ADDRESS

; Convert the disk LBA in DX:AX to the BIOS coordinates in CH, CL and DH.
; Jump to the partition diagnostic if the sector is out of range.
sector_chs:
    hard_disk_chs track_sectors, cylinder_sectors, last_cylinder, invalid
    ret

; Invoke INT 13h with registers preserved. Carry reports BIOS failure
; and DF is clear.
bios_disk:
    pusha
    push ds
    push es
    stc
    int 0x13
    pop es
    pop ds
    popa
    cld
    ret

missing:
    mov si, missing_error
    jmp failure
invalid:
    mov si, partition_error
failure:
    lodsb
    test al, al
    jz .halt
    mov ah, 0x0e
    mov bx, 7
    push ds
    push si
    int 0x10
    pop si
    pop ds
    cld
    jmp failure
.halt:
    cli
    hlt
    jmp .halt

drive: db 0
track_sectors: dw 0
cylinder_sectors: dw 0
last_cylinder: dw 0
missing_error: db "Cupid16: no active partition", 0
partition_error: db "Cupid16: invalid boot partition", 0
read_error: db "Cupid16: partition read failed", 0

times 446 - ($ - $$) db 0
; Reserve four partition entries starting at byte offset 446.
partition_table: times PARTITION_COUNT * PARTITION_BYTES db 0
dw 0xaa55
