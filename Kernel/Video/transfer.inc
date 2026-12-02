global vga_transfer_plane, vga_latch_copy, vga_copy_row

; Select write mode one for aligned copies. Each VGA read loads all four
; planes into the latches and the following write stores them. AX and DX change.
vga_latch_copy:
    mov dx, 0x3ce
    mov ax, 0x0105
    out dx, ax
    ret

; Copy one visible span within A000h. The cdecl arguments are source offset,
; destination offset and byte count. DS and ES are preserved and DF stays clear.
vga_copy_row:
    push bp
    mov bp, sp
    push ds
    push es
    push si
    push di
    mov ax, 0xa000
    mov ds, ax
    mov es, ax
    mov si, [bp + 4]
    mov di, [bp + 6]
    mov cx, [bp + 8]
    mov ax, di
    sub ax, si
    jbe .forward
    cmp ax, cx
    jae .forward
    add si, cx
    add di, cx
.backward:
    dec si
    dec di
    mov al, [si]
    mov [es:di], al
    loop .backward
    jmp .done
.forward:
    cld
    rep movsb
.done:
    pop di
    pop si
    pop es
    pop ds
    pop bp
    ret

; Select one read/write plane for byte transfers in mode 12h. Pass 0..3 on
; the cdecl stack, or 4 to restore all planes and the normal fill mode.
; AX, CX, DX and flags may change. Segment registers are preserved.
vga_transfer_plane:
    push bp
    mov bp, sp
    mov cx, [bp + 4]
    mov dx, 0x3c4
    mov ax, 0x0102
    shl ah, cl
    cmp cl, 4
    jb .select
    mov ah, 0x0f
    out dx, ax
    mov dx, 0x3ce
    mov ax, 4
    out dx, ax
    pop bp
    jmp vga_planar_enable
.select:
    out dx, ax
    mov dx, 0x3ce
    mov ah, cl
    mov al, 4                     ; Read map select.
    out dx, ax
    mov ax, 5                     ; Read and write mode zero.
    out dx, ax
    mov ax, 1                     ; Use CPU data on the enabled plane.
    out dx, ax
    mov ax, 0xff08
    out dx, ax
    pop bp
    ret
