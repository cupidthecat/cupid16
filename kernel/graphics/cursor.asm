; @file Paint the outlined white and cyan arrow in VGA write mode 3.
cpu 286
bits 16
section .text align=1
global cursor_draw

; cursor_draw(offset, shift, width, height). Width is clipped to 1..3 bytes.
; Preserve BP, SI, DI and ES. The deepest point uses 12 bytes beyond arguments.
cursor_draw:
    push bp
    mov bp,sp
    push si
    push di
    push es
    mov ax,0xa000
    mov es,ax
    mov dx,0x3ce
    xor ax,ax
    out dx,ax
    mov si,outline
    call .layer
    mov dx,0x3ce
    mov ax,0x0f00
    out dx,ax
    mov si,face
    call .layer
    mov dx,0x3ce
    mov ax,0x0b00
    out dx,ax
    mov si,edge
    call .layer
    pop es
    pop di
    pop si
    pop bp
    ret

.layer:
    mov di,[bp+4]
    mov bx,[bp+10]
.row:
    mov cl,[bp+6]
    lodsw
    mov dl,al
    shr ax,cl
    neg cl
    add cl,8
    shl dl,cl
    mov ch,[es:di]
    mov [es:di],ah
    cmp word [bp+8],1
    je .next
    mov ch,[es:di+1]
    mov [es:di+1],al
    cmp word [bp+8],2
    je .next
    mov ch,[es:di+2]
    mov [es:di+2],dl
.next:
    add di,80
    dec bx
    jnz .row
    ret

section .rodata align=2
; The top left pixel is the hotspot. Each row starts at bit 15.
outline:
    dw 0x8000
    dw 0xc000
    dw 0xe000
    dw 0xf000
    dw 0xf800
    dw 0xfc00
    dw 0xfe00
    dw 0xff00
    dw 0xff80
    dw 0xffc0
    dw 0xffe0
    dw 0xfff0
    dw 0xfff8
    dw 0xff00
    dw 0xef80
    dw 0xc7c0
    dw 0x83e0
    dw 0x01e0
    dw 0x00e0
    dw 0x0040
face:
    dw 0x0000
    dw 0x0000
    dw 0x4000
    dw 0x6000
    dw 0x7000
    dw 0x7800
    dw 0x7c00
    dw 0x7e00
    dw 0x7f00
    dw 0x7f80
    dw 0x7fc0
    dw 0x7f00
    dw 0x7000
    dw 0x6c00
    dw 0x4600
    dw 0x0300
    dw 0x0180
    dw 0x0080
    dw 0x0000
    dw 0x0000
edge:
    dw 0x0000
    dw 0x0000
    dw 0x0000
    dw 0x0000
    dw 0x0000
    dw 0x0000
    dw 0x0000
    dw 0x0000
    dw 0x0000
    dw 0x0000
    dw 0x0000
    dw 0x00e0
    dw 0x0800
    dw 0x0200
    dw 0x0100
    dw 0x0080
    dw 0x0040
    dw 0x0040
    dw 0x0040
    dw 0x0000
