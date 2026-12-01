; BIOS sector transfers for the two 1.44 MB floppy drives.

global floppy_read, floppy_write

; Read or write one sector on a 1.44 MB floppy. The stack arguments are the drive
; (0 or 1), zero-based sector, and offset of a 512-byte kernel buffer.
; Enter with interrupts enabled. Reset the drive before retrying.
; Returns one in AX on success or zero on failure. Clobbers CX, DX, and flags.
floppy_read:
    mov ax, 0x0201
    jmp floppy_transfer
floppy_write:
    mov ax, 0x0301
floppy_transfer:
    push bp
    mov bp, sp
    push ax
    push bx
    push si
    push di
    push ds
    push es
    cmp word [bp + 4], 1
    ja .failed
    cmp word [bp + 6], FLOPPY_SECTORS
    jae .failed
    mov bx, [bp + 8]
    test bx, bx
    jz .failed
    cmp bx, 0x10000 - SECTOR_SIZE
    ja .failed
    mov si, 3
.transfer:
    mov ax, [bp + 6]
    floppy_chs
    mov dl, [bp + 4]
    push cs
    pop es
    mov bx, [bp + 8]
    mov ax, [bp - 2]
    call .bios
    jnc .loaded
    dec si
    jz .failed
    mov dl, [bp + 4]
    xor ax, ax
    call .bios
    jmp .transfer
.failed:
    xor ax, ax
    jmp .done
.loaded:
    mov ax, 1
.done:
    cld
    pop es
    pop ds
    pop di
    pop si
    pop bx
    add sp, 2
    pop bp
    ret
.bios:
    push bp
    push si
    push cs
    pop ds
    stc
    int 0x13
    pop si
    pop bp
    ret
