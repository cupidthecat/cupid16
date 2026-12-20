; @file BIOS caret placement and page-zero color text cells.
cpu 286
bits 16
section .text align=1
global text_position, text_at, text_char, text_attribute

; Return the BIOS caret as a linear index in the 80x25 grid.
text_position:
    xor bx,bx
    mov ah,3
    int 0x10
    mov al,80
    mul dh
    xor dh,dh
    add ax,dx
    ret

; Move the BIOS caret to a linear cell index.
text_at:
    mov bx,sp
    mov ax,[bx+2]
    mov bl,80
    div bl
    mov dh,al
    mov dl,ah
    xor bx,bx
    mov ah,2
    int 0x10
    ret

; Replace a cell's character byte while retaining its attribute.
text_char:
    mov bx,sp
    mov dx,[bx+4]
    mov bx,[bx+2]
    shl bx,1
    push es
    mov ax,0xb800
    mov es,ax
    mov [es:bx],dl
    pop es
    ret

; Replace a cell's attribute and return its old value for restoration.
text_attribute:
    mov bx,sp
    mov dx,[bx+4]
    mov bx,[bx+2]
    shl bx,1
    push es
    mov ax,0xb800
    mov es,ax
    xor ax,ax
    mov al,[es:bx+1]
    mov [es:bx+1],dl
    pop es
    ret
