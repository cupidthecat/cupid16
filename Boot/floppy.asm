bits 16
cpu 286
org 0x7c00

%include "boot.inc"

%if KERNEL_SECTORS < 1 || KERNEL_SECTORS > MAX_KERNEL_SECTORS
    %error Kernel does not fit the boot layout
%endif

    jmp 0x0000:start

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               start
; SYNOPSIS:     Load and check the contiguous real-mode kernel.
; CALLED BY:    BIOS boot entry.
; PASS:         DL = boot drive
; RETURN:       Far jump to the kernel with the boot drive in DL.
; STRATEGY:     Read one sector at a time to stay within BIOS DMA boundaries.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
start:
    cli
    xor ax, ax
    mov ss, ax
    mov sp, 0x7c00
    mov ds, ax
    mov [boot_drive], dl
    sti

    mov word [lba], 1
    mov word [destination], 0
.next_sector:
    mov byte [attempts], 3
.read:
    ; Convert the image sector to the geometry of a 1.44 MB floppy.
    mov ax, [lba]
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
    mov dl, [boot_drive]

    mov ax, KERNEL_SEGMENT
    mov es, ax
    mov bx, [destination]
    mov ax, 0x0201
    push ds
    stc
    int 0x13
    pop ds
    jnc .loaded

    mov dl, [boot_drive]
    xor ax, ax
    push ds
    int 0x13
    pop ds
    dec byte [attempts]
    jnz .read
    mov si, disk_error
    jmp failure

.loaded:
    add word [destination], SECTOR_SIZE
    inc word [lba]
    cmp word [lba], KERNEL_SECTORS + 1
    jb .next_sector

    ; Sum the entire padded payload before letting it execute.
    push ds
    mov ax, KERNEL_SEGMENT
    mov ds, ax
    xor si, si
    xor bx, bx
    mov cx, KERNEL_SECTORS * SECTOR_SIZE / 2
    cld
.checksum:
    lodsw
    add bx, ax
    loop .checksum
    pop ds
    cmp bx, KERNEL_CHECKSUM
    jne .bad_checksum

    mov dl, [boot_drive]
    jmp KERNEL_SEGMENT:0
.bad_checksum:
    mov si, checksum_error

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               failure
; SYNOPSIS:     Display a fatal boot error and halt.
; PASS:         DS:SI = zero-terminated error message
; RETURN:       Never.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
failure:
    push ds
    push si
    mov ax, 0x0003
    int 0x10
    pop si
    pop ds
    cld
.print:
    lodsb
    or al, al
    jz .halt
    mov ah, 0x0e
    mov bx, 0x0007
    push ds
    push si
    int 0x10
    pop si
    pop ds
    jmp .print
.halt:
    cli
    hlt
    jmp .halt

disk_error: db "Cupid16: disk read failed", 0
checksum_error: db "Cupid16: kernel checksum failed", 0
boot_drive: db 0
attempts: db 0
lba: dw 0
destination: dw 0

times SECTOR_SIZE - 2 - ($ - $$) db 0
dw 0xaa55
