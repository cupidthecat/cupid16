; BIOS sector transfers for the MINIX volume mounted by the kernel.

global disk_read, disk_write

; disk_read fills the 512-byte buffer and disk_write writes from it. Both
; take a volume-relative sector and a near buffer offset in cdecl order.
; DS must address kernel data and interrupts must be enabled. AX is one on
; success or zero on failure. CX, DX and flags may change, and DF is clear.
disk_read:
    mov ax, 0x0201
    jmp disk_transfer
disk_write:
    mov ax, 0x0301
disk_transfer:
    push bp
    mov bp, sp
    push ax
    push bx
    push si
    push di
    push ds
    push es
    mov ax, [bp + 4]
    cmp ax, [volume_sectors]
    jae .failed
    mov bx, [bp + 6]
    test bx, bx
    jz .failed
    cmp bx, 0x10000 - SECTOR_SIZE
    ja .failed
    mov si, 3
.transfer:
    mov ax, [bp + 4]
    test byte [boot_flags], BOOT_HARD_DISK
    jz .floppy
    xor dx, dx
    add ax, [volume_disk + boot_disk.start]
    adc dx, [volume_disk + boot_disk.start + 2]
    jc .failed
    hard_disk_chs volume_disk + boot_disk.track, volume_disk + boot_disk.cylinder, volume_disk + boot_disk.last, .failed
    jmp .addressed
.floppy:
    floppy_chs
.addressed:
    mov dl, [volume_drive]
    push cs
    pop es
    mov bx, [bp + 6]
    mov ax, [bp - 2]
    call .bios
    jnc .loaded
    dec si
    jz .failed
    mov dl, [volume_drive]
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
; Keep retry state and segment registers intact across the BIOS call.
.bios:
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
