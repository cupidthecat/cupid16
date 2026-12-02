; BIOS sector transfers for the mounted volume and external media.

global disk_read, disk_write, bios_media_size, bios_media_transfer, bios_media_unchanged

; disk_read fills the 512-byte buffer and disk_write writes from it. Both
; take a volume-relative sector, a near buffer offset and a guard flag in
; cdecl order. DS must address kernel data and interrupts must be enabled.
; Return one on success, minus one on a guarded diskette change, or zero on
; another failure. CX, DX and flags may change, and DF is clear.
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
    push ds
    pop es
    mov bx, [bp + 6]
    mov ax, [bp - 2]
    call disk_bios_transfer
    jnc .loaded
    cmp word [bp + 8], 0
    je .retry
    cmp ah, 6
    je .changed
.retry:
    dec si
    jz .failed
    mov dl, [volume_drive]
    xor ax, ax
    call disk_bios_transfer
    jmp .transfer
.failed:
    xor ax, ax
    jmp .done
.loaded:
    mov ax, 1
    jmp .done
.changed:
    mov ax, -1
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
; Keep retry state and segment registers intact. Return BIOS AX and carry.
disk_bios_transfer:
    pusha
    push ds
    push es
    stc
    int 0x13
    pop es
    pop ds
    mov bp, sp
    mov [bp + 14], ax
    popa
    cld
    ret

; Return the sector count in DX:AX for a cdecl BIOS drive argument. Drive B
; uses the standard 1.44 MiB geometry. For a hard disk, probe and save its
; CHS limits for bios_media_transfer. Return zero if the BIOS lacks them.
; DS addresses kernel data and interrupts are enabled. CX and flags change.
bios_media_size:
    push bp
    mov bp, sp
    mov dx, [bp + 4]
    test dl, 0x80
    jnz .hard_disk
    mov ax, FLOPPY_SECTORS
    xor dx, dx
    pop bp
    ret
.hard_disk:
    pusha
    push ds
    push es
    xor ax, ax
    mov es, ax
    xor di, di
    mov ah, 8
    stc
    int 0x13
    pop es
    pop ds
    mov bp, sp
    lea bp, [bp + 16]
    jc .failed
    record_disk_geometry media_track, media_cylinder, media_last, .failed
    mov ax, [media_last]
    inc ax
    mul word [media_cylinder]
    jmp .result
.failed:
    xor ax, ax
    xor dx, dx
.result:
    mov [bp - 2], ax
    mov [bp - 6], dx
    popa
    cld
    pop bp
    ret

; Transfer one sector after probing the same drive. The near cdecl arguments
; are the BIOS drive, a 32-bit absolute LBA, a 512-byte buffer and a write flag.
; DS addresses kernel data and interrupts are enabled. Return one in AX on
; success, minus one on a media change or zero on another transfer failure.
; CX, DX and flags may change.
bios_media_transfer:
    push bp
    mov bp, sp
    push bx
    push es
    mov ax, [bp + 6]
    mov dx, [bp + 8]
    test byte [bp + 4], 0x80
    jnz .hard_disk
    test dx, dx
    jnz .failed
    cmp ax, FLOPPY_SECTORS
    jae .failed
    floppy_chs
    jmp .addressed
.hard_disk:
    hard_disk_chs media_track, media_cylinder, media_last, .failed
.addressed:
    mov dl, [bp + 4]
    push ds
    pop es
    mov bx, [bp + 10]
    mov ax, 0x0201
    cmp word [bp + 12], 0
    je .transfer
    mov ah, 3
.transfer:
    push ds
    pusha
    stc
    int 0x13
    mov bp, sp
    mov [bp + 14], ax
    popa
    pop ds
    cld
    jnc .success
    cmp ah, 6
    jne .failed
    mov ax, -1
    jmp .done
.success:
    mov ax, 1
    jmp .done
.failed:
    xor ax, ax
.done:
    pop es
    pop bx
    pop bp
    ret

; Check the diskette change line for the cdecl BIOS unit. Return one in AX
; if the BIOS reports the same diskette, or zero if it changed or the BIOS
; cannot check. DS addresses kernel data and interrupts are enabled.
bios_media_unchanged:
    push bp
    mov bp, sp
    mov dx, [bp + 4]
    mov ax, 0x1600
    call disk_bios_transfer
    sbb ax, ax
    inc ax
    pop bp
    ret

section .bss
media_track: resw 1
media_cylinder: resw 1
media_last: resw 1

section .text
