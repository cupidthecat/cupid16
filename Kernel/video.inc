; VGA mode changes through firmware and rectangle writes through the
; A000h graphics aperture. Callers serialize display access.

global vga_available, vga_get_mode, vga_set_mode, vga_planar_enable, vga_planar_fill, vga_indexed_fill
global vga_text_copy, vga_text_cursor
global vga_write_row

; Return one in AX for an active VGA adapter, zero otherwise. The BIOS
; must acknowledge the display combination query. Preserve DS and ES.
vga_available:
    pusha
    push ds
    push es
    mov ax, 0x1a00
    xor bx, bx
    int 0x10
    cmp al, 0x1a
    jne .absent
    sub bl, 7                     ; VGA monochrome and color have codes 7 and 8.
    cmp bl, 1
    ja .absent
    mov ax, 1
    jmp .done
.absent:
    xor ax, ax
.done:
    pop es
    pop ds
    mov bp, sp
    mov [bp + 14], ax
    popa
    cld
    ret

; Return the current BIOS mode in AX, or 7Fh if the BIOS left AL unchanged.
; DS and ES are preserved.
vga_get_mode:
    pusha
    push ds
    push es
    mov ax, 0x0f7f
    int 0x10
    pop es
    pop ds
    mov bp, sp
    and ax, 0x007f
    mov [bp + 14], ax
    popa
    cld
    ret

; Select the BIOS mode from the cdecl stack. Registers are preserved.
vga_set_mode:
    push bp
    mov bp, sp
    mov ax, [bp + 4]
    pusha
    push ds
    push es
    int 0x10
    pop es
    pop ds
    popa
    cld
    pop bp
    ret

; Select planar write mode 2 and replace raster operations after BIOS
; mode 12h has enabled all four planes. AX and DX change.
vga_planar_enable:
    mov dx, 0x3ce
    mov ax, 0x0003
    out dx, ax
    mov ax, 0x0205
    out dx, ax
    ret

%include "Video/palette.inc"
%include "Video/transfer.inc"

; Fill an unmasked or bit-masked stripe. The cdecl arguments are video
; offset, bytes per row, row count, bit mask and palette index. A masked
; stripe is one byte wide. The row stride is 80 bytes. ES is preserved.
vga_planar_fill:
    push bp
    mov bp, sp
    push di
    push si
    push bx
    push es
    mov ax, 0xa000
    mov es, ax
    mov di, [bp + 4]
    mov bx, [bp + 6]
    mov si, [bp + 8]
    mov ah, [bp + 10]
    mov al, 8
    mov dx, 0x3ce
    out dx, ax
    mov al, [bp + 12]
    cmp byte [bp + 10], 0xff
    je .whole
.partial_row:
    mov ah, [es:di]               ; Load the four plane latches before masking.
    mov [es:di], al
    add di, 80
    dec si
    jnz .partial_row
    jmp .done
.whole:
    mov dx, 80
    sub dx, bx
.whole_row:
    mov cx, bx
    cld
    rep stosb
    add di, dx
    dec si
    jnz .whole_row
.done:
    pop es
    pop bx
    pop si
    pop di
    pop bp
    ret

; Fill a mode 13h rectangle. Stack arguments are video offset, pixels
; per row, row count and palette index. The row stride is 320 bytes.
; ES is preserved. CX and DX may change, and DF is clear.
vga_indexed_fill:
    push bp
    mov bp, sp
    push di
    push si
    push bx
    push es
    mov ax, 0xa000
    mov es, ax
    mov di, [bp + 4]
    mov bx, [bp + 6]
    mov si, [bp + 8]
    mov al, [bp + 10]
    mov dx, 320
    sub dx, bx
    cld
.row:
    mov cx, bx
    rep stosb
    add di, dx
    dec si
    jnz .row
    pop es
    pop bx
    pop si
    pop di
    pop bp
    ret

; Save the mode 3 text page into the cdecl segment. A nonzero second
; argument reverses the copy. Both buffers start at offset zero. DS and ES
; are preserved. AX, CX, DX and flags can change, and DF is clear.
vga_text_copy:
    push bp
    mov bp, sp
    push ds
    push es
    push si
    push di
    mov ax, 0xb800
    mov dx, [bp + 4]
    cmp word [bp + 6], 0
    je .save
    xchg ax, dx
.save:
    mov ds, ax
    mov es, dx
    xor si, si
    xor di, di
    mov cx, 2000
    cld
    rep movsw
    pop di
    pop si
    pop es
    pop ds
    pop bp
    ret

; Read the page-zero text cursor into AX. A nonzero first argument instead
; sets the cursor to the row and column packed in the second argument.
; Segment registers and cdecl callee-saved registers are preserved.
vga_text_cursor:
    push bp
    mov bp, sp
    pusha
    push ds
    push es
    xor bx, bx
    mov ah, 3
    cmp word [bp + 4], 0
    je .bios
    mov ah, 2
    mov dx, [bp + 6]
.bios:
    int 0x10
    pop es
    pop ds
    mov bp, sp
    mov [bp + 14], dx
    popa
    cld
    pop bp
    ret

; Copy one validated packed scanline span to A000h. The near cdecl
; arguments are the video offset, user segment, user offset and byte count.
; DS and ES are preserved. CX and AX may change, and DF is clear.
vga_write_row:
    push bp
    mov bp, sp
    push ds
    push es
    push si
    push di
    mov di, [bp + 4]
    mov ds, [bp + 6]
    mov si, [bp + 8]
    mov cx, [bp + 10]
    mov ax, 0xa000
    mov es, ax
    cld
    rep movsb
    pop di
    pop si
    pop es
    pop ds
    pop bp
    ret
