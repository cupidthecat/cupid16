; @file BIOS disk, keyboard, text console and reboot calls.
cpu 286
bits 16
section .text align=1
global geometry, transfer, key, shifts, putch, reboot

; Return heads minus one in AH and sectors per track in AL.
geometry:
    push bp
    mov bp,sp
    push si
    push di
    push es
    mov dl,[bp+4]
    mov ah,8
    int 0x13
    mov ax,0
    jc .done
    mov ah,dh
    mov al,cl
    and al,63
.done:
    pop es
    pop di
    pop si
    pop bp
    ret

transfer:
    push bp
    mov bp,sp
    push si
    push di
    push es
    mov si,3
.retry:
    push ds
    pop es
    mov dx,[bp+4]
    mov cx,[bp+6]
    mov bx,[bp+8]
    mov ax,[bp+10]
    int 0x13
    jnc .ok
    mov dx,[bp+4]
    xor ax,ax
    int 0x13
    dec si
    jnz .retry
    xor ax,ax
    jmp .return
.ok:
    mov ax,1
.return:
    pop es
    pop di
    pop si
    pop bp
    ret

key:
    xor ah,ah
    int 0x16
    ret

shifts:
    mov ah,2
    int 0x16
    xor ah,ah
    ret

putch:
    push bp
    mov bp,sp
    mov al,[bp+4]
    out 0xe9,al
    mov ah,0x0e
    mov bx,7
    int 0x10
    pop bp
    ret

reboot:
    int 0x19
    ret
