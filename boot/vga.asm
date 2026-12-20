; @file Draw filled rectangles and BIOS font glyphs in VGA mode 12h.
cpu 286
bits 16
section .text align=1
global video, span, glyph, trace, clear_text, cursor_backing

; Clear the 80x25 console and home its cursor without changing video mode.
clear_text:
    push bp
    mov ax,0x0600
    mov bh,7
    xor cx,cx
    mov dx,0x184f
    int 0x10
    mov ah,2
    xor bx,bx
    xor dx,dx
    int 0x10
    pop bp
    ret

; Copy the arrow's bounding bytes to or from offscreen VRAM. VGA write mode
; 1 copies all four planes from the latches loaded by the preceding read.
cursor_backing:
    push bp
    mov bp,sp
    push si
    push di
    push ds
    push es
    mov dx,0x3ce
    mov ax,0x0105
    out dx,ax
    mov ax,0xa000
    mov ds,ax
    mov es,ax
    mov si,[bp+4]
    mov di,38400
    mov ax,[bp+8]
    mov bx,80
    sub bx,[bp+6]
    xor dx,dx
    cmp word [bp+10],0
    je .line
    xchg si,di
    xchg bx,dx
.line:
    mov cx,[bp+6]
    rep movsb
    add si,bx
    add di,dx
    dec ax
    jnz .line
    mov dx,0x3ce
    mov ax,0x0305
    out dx,ax
    pop es
    pop ds
    pop di
    pop si
    pop bp
    ret

; Mode 12h exposes 80 bytes per scanline in each VGA plane.
video:
    push bp
    mov bp,sp
    push si
    push di
    push es
    mov ax,[bp+4]
    int 0x10
    mov ah,0x0f
    int 0x10
    and ax,0x7f
    cmp ax,0x12
    jne .done
    mov ax,0x1130
    mov bh,6
    push bp
    int 0x10
    mov [font],bp
    mov [font+2],es
    pop bp
    mov dx,0x3ce
    mov ax,0x0305
    out dx,ax
    mov ax,0xff08
    out dx,ax
    mov ax,0x0f01
    out dx,ax
    mov ax,0x12
.done:
    pop es
    pop di
    pop si
    pop bp
    ret

; In write mode 3 each set bit paints a pixel in the set/reset color.
; Read the edge bytes first so the latches preserve the other pixels.
span:
    push bp
    mov bp,sp
    push di
    push si
    push es
    mov dx,0x3ce
    mov ah,[bp+12]
    xor al,al
    out dx,ax
    mov ax,0xa000
    mov es,ax
    mov di,[bp+4]
    mov si,[bp+8]
    mov dx,[bp+10]
.row:
    mov cx,[bp+6]
    mov al,[es:di]
    mov al,dl
    dec cx
    jnz .multi
    and al,dh
    stosb
    jmp .next
.multi:
    stosb
    dec cx
    mov al,0xff
    rep stosb
    mov al,[es:di]
    mov al,dh
    stosb
.next:
    add di,80
    sub di,[bp+6]
    dec si
    jnz .row
    pop es
    pop si
    pop di
    pop bp
    ret

glyph:
    push bp
    mov bp,sp
    push di
    push si
    push es
    push ds
    mov dx,0x3ce
    mov ah,[bp+8]
    xor al,al
    out dx,ax
    mov ax,0xa000
    mov es,ax
    mov di,[bp+4]
    mov ax,[bp+6]
    shl ax,4
    lds si,[font]
    add si,ax
    mov cx,16
.line:
    mov al,[es:di]
    lodsb
    stosb
    add di,79
    loop .line
    pop ds
    pop es
    pop si
    pop di
    pop bp
    ret

trace:
    push bp
    mov bp,sp
    push si
    mov si,[bp+4]
.next:
    lodsb
    test al,al
    jz .done
    out 0xe9,al
    jmp .next
.done:
    pop si
    pop bp
    ret

section .bss
font resw 2
