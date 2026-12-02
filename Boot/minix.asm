; Boot a MINIX V1 floppy or primary partition. DL identifies the drive.
; The hard disk build receives the MBR partition entry at 0000:SI.
; The second sector of the reserved boot block holds the filesystem walk.

bits 16
cpu 286
org 0x7c00

%include "boot.inc"
%include "disk_chs.inc"

%ifndef HARD_DISK
%define HARD_DISK 0
%endif

%if KERNEL_BYTES < 1 || KERNEL_BYTES > MAX_KERNEL_SECTORS * SECTOR_SIZE
    %error Kernel exceeds its real-mode reservation
%endif
%define KERNEL_BLOCKS ((KERNEL_BYTES + 1023) / 1024)

; Segment-zero buffers sit above the two resident boot sectors.
%define SUPER 0x8000
%define INODES 0x8400
%define INDIRECT 0x8800
%define DIRECTORY 0x8c00
%define DIRECT_ZONES 7
%define INDIRECT_ZONES 512
%define SECOND_STAGE_MAGIC 0x16c2

    jmp 0:start
start:
    cli
    xor ax, ax
    mov ss, ax
    mov sp, 0x7c00
    mov ds, ax
    mov es, ax
    cld
    mov [drive], dl
    sti
%if HARD_DISK
    cmp dl, 0x80
    jb invalid
    cmp word [si + 14], 0
    jne invalid
    mov ax, [si + 12]
    cmp ax, 4
    jb invalid
    mov [BOOT_DISK_INFO + boot_disk.sectors], ax
    mov ax, [si + 8]
    mov dx, [si + 10]
    mov [BOOT_DISK_INFO + boot_disk.start], ax
    mov [BOOT_DISK_INFO + boot_disk.start + 2], dx
    mov dl, [drive]
    mov ah, 8
    push ds
    push es
    stc
    int 0x13
    pop es
    pop ds
    jc invalid
    cld
    record_disk_geometry BOOT_DISK_INFO + boot_disk.track, BOOT_DISK_INFO + boot_disk.cylinder, BOOT_DISK_INFO + boot_disk.last, invalid
%endif
    mov ax, 1
    mov di, second_sector
    call read_sector
    cmp word [second_sector], SECOND_STAGE_MAGIC
    jne .bad_stage
    mov si, second_sector
    mov cx, SECTOR_SIZE / 2
    call sum_words
    test bx, bx
    jz second_stage
.bad_stage:
    mov si, loader_error
    jmp failure

; Sum CX little-endian words at DS:SI modulo 65536. BX holds the sum,
; SI advances by two per word, and AX and CX are scratch. DF must be clear.
sum_words:
    xor bx, bx
    jcxz .done
.next:
    lodsw
    add bx, ax
    loop .next
.done:
    ret

; Read volume-relative sector AX to ES:DI and preserve all registers.
; A bad sector address or three failed read attempts ends the boot.
read_sector:
    pusha
    mov si, ax
    mov bp, 3
.retry:
    mov ax, si
%if HARD_DISK
    cmp ax, [BOOT_DISK_INFO + boot_disk.sectors]
    jae invalid
    xor dx, dx
    add ax, [BOOT_DISK_INFO + boot_disk.start]
    adc dx, [BOOT_DISK_INFO + boot_disk.start + 2]
    jc invalid
    hard_disk_chs BOOT_DISK_INFO + boot_disk.track, BOOT_DISK_INFO + boot_disk.cylinder, BOOT_DISK_INFO + boot_disk.last, invalid
%else
    floppy_chs
%endif
    mov dl, [drive]
    mov bx, di
    mov ax, 0x0201
    call bios_disk
    jnc .done
    xor ax, ax
    mov dl, [drive]
    call bios_disk
    dec bp
    jnz .retry
    mov si, disk_error
    jmp failure
.done:
    popa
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

; Read 1 KiB block AX into the aligned buffer at ES:DI. AX and DI retain
; their original values. An invalid block or failed transfer halts.
read_block:
%if HARD_DISK
    test ax, 0x8000
    jnz invalid
%else
    cmp ax, FLOPPY_SECTORS / 2
    jae invalid
%endif
    push ax
    push di
    shl ax, 1
    call read_sector
    inc ax
    add di, SECTOR_SIZE
    call read_sector
    pop di
    pop ax
    ret

invalid:
    mov si, volume_error
failure:
    cld
.next:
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
    jmp .next
.halt:
    cli
    hlt
    jmp .halt

drive: db 0
inode_table: dw 0
disk_error: db "Cupid16: disk read failed", 0
loader_error: db "Cupid16: boot block checksum failed", 0
volume_error: db "Cupid16: invalid system volume", 0
missing_error: db "Cupid16: /boot/kernel missing", 0
checksum_error: db "Cupid16: kernel checksum failed", 0
boot_name: db "boot", 0
kernel_name: db "kernel", 0

times SECTOR_SIZE - 2 - ($ - $$) db 0
dw 0xaa55

second_sector:
    dw SECOND_STAGE_MAGIC
; Find /boot/kernel on the volume using the drive saved by the first stage.
; Jump to the kernel with the BIOS drive in DL and the boot flags in DH.
second_stage:
    mov di, SUPER
    mov ax, 1
    call read_block
    cmp word [SUPER + 16], 0x138f    ; 30-byte names, V1 inodes
    jne invalid
    cmp word [SUPER + 10], 0        ; One 1 KiB block per zone
    jne invalid
    mov ax, [SUPER + 2]
%if HARD_DISK
    mov cx, [BOOT_DISK_INFO + boot_disk.sectors]
    shr cx, 1
    cmp ax, cx
%else
    cmp ax, FLOPPY_SECTORS / 2
%endif
    ja invalid
    cmp ax, [SUPER + 8]
    jbe invalid
    mov ax, [SUPER + 4]
    test ax, ax
    jz invalid
    mov cx, [SUPER + 6]
    test cx, cx
    jz invalid
    add ax, cx
    jc .bad
    add ax, 2
    jc .bad
    mov [inode_table], ax
    mov ax, [SUPER]
    test ax, ax
    jz invalid
    dec ax
    shr ax, 5
    inc ax
    add ax, [inode_table]
    jc .bad
    cmp ax, [SUPER + 8]
    ja .bad

    mov ax, 1
    mov si, boot_name
    call lookup
    mov si, kernel_name
    call lookup
    call get_inode
    mov ax, [bp]
    and ax, 0xf000
    cmp ax, 0x8000
    jne .bad
    cmp word [bp + 4], KERNEL_BYTES & 0xffff
    jne .bad
    cmp word [bp + 6], KERNEL_BYTES >> 16
    jne .bad
    mov ax, KERNEL_SEGMENT
    mov es, ax
    xor di, di
    xor bx, bx
.load:
    call map_zone
    call read_block
    add di, 1024
    inc bx
    ; DI wraps after the last block of a full segment. Count blocks to stop.
    cmp bx, KERNEL_BLOCKS
    jb .load

    ; Sum the file's bytes as little-endian words, excluding zone padding.
    push es
    pop ds
    xor si, si
    mov cx, KERNEL_BYTES / 2
    call sum_words
%if KERNEL_BYTES & 1
    xor ax, ax
    lodsb
    add bx, ax
%endif
    xor ax, ax
    mov ds, ax
    cmp bx, KERNEL_CHECKSUM
    jne .checksum
    mov dl, [drive]
%if HARD_DISK
    mov dh, BOOT_SYSTEM_VOLUME | BOOT_HARD_DISK
%else
    mov dh, BOOT_SYSTEM_VOLUME
%endif
    jmp KERNEL_SEGMENT:0
.checksum:
    mov si, checksum_error
    jmp failure
.bad:
    jmp invalid

; Search directory inode AX for the name at DS:SI, up to the inode's byte
; length. The name is NUL-terminated and ES must address segment zero.
; AX holds the matching inode. A missing entry or invalid directory halts.
lookup:
    call get_inode
    mov cx, [bp]
    and cx, 0xf000
    cmp cx, 0x4000
    jne invalid
    mov cx, [bp + 4]
    mov dx, [bp + 6]
    test cx, 31
    jnz invalid
    cmp dx, ((DIRECT_ZONES + INDIRECT_ZONES) * 1024) >> 16
    ja invalid
    shr cx, 5
    shl dx, 11
    or cx, dx                      ; Convert byte length to directory entries.
    cmp cx, (DIRECT_ZONES + INDIRECT_ZONES) * 32
    ja invalid
    xor bx, bx
.block:
    jcxz .missing
    mov di, DIRECTORY
    call map_zone
    call read_block
.entry:
    cmp word [di], 0
    je .advance
    push di
    push si
    add di, 2
.compare:
    lodsb
    scasb
    jne .different
    test al, al
    jnz .compare
    pop si
    pop di
    mov ax, [di]
    ret
.different:
    pop si
    pop di
.advance:
    dec cx
    jz .missing
    add di, 32
    cmp di, DIRECTORY + 1024
    jb .entry
    inc bx
    jmp .block
.missing:
    mov si, missing_error
    jmp failure

; Read inode number AX into segment-zero scratch space. SS:BP points to its
; 32-byte record until the next inode read. AX and DI are scratch, and an
; invalid inode halts the boot.
get_inode:
    test ax, ax
    jz invalid
    cmp ax, [SUPER]
    ja invalid
    dec ax
    mov bp, ax
    and bp, 31
    shl bp, 5
    add bp, INODES
    shr ax, 5
    add ax, [inode_table]
    jc invalid
    cmp ax, [SUPER + 8]
    jae invalid
    mov di, INODES
    call read_block
    cmp byte [bp + 13], 0
    je invalid
    ret

; Map logical block BX in inode DS:BP. Return its on-disk zone in AX.
; DS and SS are zero. Leave ES and the caller's destination intact.
map_zone:
    cmp bx, DIRECT_ZONES + INDIRECT_ZONES
    jae invalid
    push bx
    shl bx, 1
    cmp bx, DIRECT_ZONES * 2
    jb .direct
    sub bx, DIRECT_ZONES * 2
    mov ax, [bp + 28]
    call check_zone
    push es
    push di
    push ds
    pop es
    mov di, INDIRECT
    call read_block
    pop di
    pop es
    mov ax, [INDIRECT + bx]
    jmp .check
.direct:
    push si
    mov si, bx
    mov ax, [bp + si + 14]
    pop si
.check:
    pop bx
check_zone:
    cmp ax, [SUPER + 8]
    jb invalid
    cmp ax, [SUPER + 2]
    jae invalid
    ret

second_stage_end:
times 2 * SECTOR_SIZE - 2 - ($ - $$) db 0
dw 0                              ; The image builder balances the second-sector sum.
