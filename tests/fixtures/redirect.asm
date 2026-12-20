; @file Exercise inherited handles, a shared seek and a save between output writes.
cpu 286
bits 16
org 256

    ; A replacement through service 8 must respect an open handle 0.
    mov ax,8
    mov bx,source
    mov cx,1
    mov dx,source
    call far [0]
    cmp ax,-1
    jne bad
    xor bx,bx
    mov ax,6
    call far [0]
    cmp ax,3
    jne bad
    mov ax,5
    mov cx,1
    xor dx,dx
    call far [0]
    or ax,ax
    jnz bad
    mov ax,4
    call far [0]
    or ax,ax
    jnz bad
    mov bx,3
    mov ax,2
    mov cx,512
    mov dx,buffer
    call far [0]
    cmp ax,cx
    jne bad
    mov bx,1
    mov ax,6
    call far [0]
    cmp ax,4
    jne bad
    mov ax,4
    call far [0]
    or ax,ax
    jnz bad
    mov ax,1
    mov bx,4
    call far [0]
    cmp ax,cx
    je staged
bad:
    mov ax,91
    retf
staged:
    cmp byte [si],'a'
    je abort
    cmp byte [si],'i'
    je invalid
    mov ax,7
    mov bx,side
    mov cx,21
    call far [0]
    or ax,ax
    jnz bad
    mov bx,4
    mov ax,1
    call far [0]
    cmp ax,cx
    jne bad
    mov bx,2
    mov ax,1
    mov dx,message
    mov cx,side-message
    call far [0]
    xor ax,ax
    retf
abort:
    mov ax,9
    retf
invalid:
    ; Ignore the failed write. The kernel must still discard the earlier bytes.
    mov ax,1
    inc cx
    call far [0]
    xor ax,ax
    retf
message db 'diagnostic',10
side db 'side',0
source db 'source',0
buffer:
