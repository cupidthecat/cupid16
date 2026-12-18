; @file Read the loader and pass the first partition to it.
cpu 286
bits 16
org 0x7c00

    cli
    xor ax,ax
    mov ds,ax
    mov ss,ax
    mov sp,0x7c00
    sti
    cld
    mov [drive],dl
    ; Sectors 2 through 16 fit on the first track of the AT disk.
    mov di,3
.retry:
    xor ax,ax
    mov es,ax
    mov bx,0x8000
    mov cx,2
    xor dh,dh
    mov dl,[drive]
    mov ax,0x020f
    int 0x13
    jnc .loaded
    xor ax,ax
    mov dl,[drive]
    int 0x13
    dec di
    jnz .retry
    mov si,error
.print:
    lodsb
    test al,al
    jz .halt
    out 0xe9,al
    mov ah,0x0e
    mov bx,7
    int 0x10
    jmp .print
.halt:
    cli
    hlt
    jmp .halt
.loaded:
    mov dl,[drive]
    mov bx,[part+8]
    mov cx,[part+12]
    mov ax,[part+10]
    or ax,[part+14]
    jnz .halt
    jmp 0x0800:0
drive db 0
error db 'Cannot read Cupid16 loader',0

times 446-($-$$) db 0
part:
    db 0x80,0,33,0,0x7f,1,33,4
    dd 32,4096
times 510-($-$$) db 0
dw 0xaa55
