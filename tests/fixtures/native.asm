; @file Check the native calling convention, relocation, resources and handles.
cpu 286
bits 16
org 256
    hlt                         ; the header requests the next byte
    mov ax,ds
    cmp ax,[segment_word]
    jne .bad
    mov bx,ss
    cmp ax,bx
    jne .bad
    mov bx,es
    cmp ax,bx
    jne .bad
    cmp si,16
    jne .bad
    cmp word [4],resource
    jne .bad
    cmp word [6],3
    jne .bad
    cmp byte [resource+2],10
    jne .bad
    cmp word [resource+3],0
    jne .bad
    mov bp,sp
    add bp,4
    cmp bp,[8]
    jne .bad
    mov ax,3
    mov dx,si
    call far [0]
    cmp ax,3
    jne .bad
    mov bx,ax
    mov ax,6
    call far [0]
    cmp ax,4
    jne .bad
    mov ax,5
    mov cx,1
    mov dx,511
    call far [0]
    or ax,ax
    jz .read
.bad:
    mov ax,91
    retf
.read:
    mov ax,2
    mov cx,2
    mov dx,resource+3
    call far [0]
    cmp ax,1
    jne .bad
    cmp byte [resource+3],'A'
    jne .bad
    mov ax,4
    call far [0]
    or ax,ax
    jne .bad
    mov ax,2
    call far [0]
    cmp ax,-1
    jne .bad
    inc bx
    mov ax,2
    call far [0]
    cmp ax,2
    jne .bad
    cmp word [resource+3],'BC'
    jne .bad
    mov ax,2
    call far [0]
    or ax,ax
    jnz .bad
    mov ax,5
    mov cx,0xffff
    call far [0]
    cmp ax,-1
    jne .bad
    mov ax,5
    mov bx,1
    xor cx,cx
    xor dx,dx
    call far [0]
    cmp ax,-1
    jne .bad
    mov ax,1
    mov dx,0xfffe
    mov cx,4
    call far [0]
    cmp ax,-1
    je .emit
    mov ax,92
    retf
.emit:
    mov ax,1
    mov dx,[4]
    mov cx,[6]
    call far [0]
    mov ax,65534
    retf
segment_word dw 0
resource db 'OK',10
