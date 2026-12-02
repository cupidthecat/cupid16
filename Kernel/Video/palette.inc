global vga_palette

; Read or write one six-bit DAC color. Near cdecl arguments are the pixel
; index, an RGB triple in DS, write flag and planar flag. Preserve segments
; and callee-saved registers. AX, CX, DX and flags may change.
vga_palette:
    push bp
    mov bp, sp
    push bx
    push si
    mov ax, [bp + 4]
    cmp word [bp + 10], 0
    je .dac
    call .attribute
    and al, 0x3f
    mov bl, al
    mov al, 0x10
    call .attribute
    mov bh, al
    mov al, 0x14
    call .attribute
    shl al, 4
    test bh, 0x80                 ; Select the source for DAC address bits 4 and 5.
    jnz .four_bits
    and al, 0xc0
    jmp .page
.four_bits:
    and bl, 0x0f
.page:
    or bl, al
    mov dx, 0x3da
    in al, dx
    mov dx, 0x3c0
    mov al, 0x20
    out dx, al                    ; Return attribute palette access to the display.
    mov al, bl
.dac:
    mov si, [bp + 6]
    mov dx, 0x3c7
    cmp word [bp + 8], 0
    jne .write
    out dx, al
    add dx, 2
    in al, dx
    mov [si], al
    in al, dx
    mov [si + 1], al
    in al, dx
    mov [si + 2], al
    jmp .done
.write:
    inc dx
    out dx, al
    inc dx
    mov al, [si]
    out dx, al
    mov al, [si + 1]
    out dx, al
    mov al, [si + 2]
    out dx, al
.done:
    pop si
    pop bx
    pop bp
    ret

.attribute:
    mov ah, al
    mov dx, 0x3da
    in al, dx
    mov dx, 0x3c0
    mov al, ah
    out dx, al
    inc dx
    in al, dx
    ret
