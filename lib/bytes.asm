; @file Tiny model byte operations shared by the loader and kernel.
cpu 286
bits 16
section .text align=1
global memcpy, checksum

; memcpy(dest, src, count). DS = SS. GCC can keep a value in ES. Return dest in AX.
; Caller pops arguments. Saves six bytes plus two temporarily. Clobbers BX, CX and flags.
memcpy:
    mov bx,sp
    push si
    push di
    push es
    push ds
    pop es
    mov ax,[bx+2]
    mov di,ax
    mov si,[bx+4]
    mov cx,[bx+6]
    cld
    shr cx,1
    rep movsw
    jnc .done
    movsb
.done:
    pop es
    pop di
    pop si
    ret

; checksum(seed, bytes, count). Return AX, including for an empty buffer.
; Caller pops arguments. No local stack. Clobbers BX, CX, DX and flags.
checksum:
    mov bx,sp
    mov ax,[bx+2]
    mov cx,[bx+6]
    mov bx,[bx+4]
    jcxz .done
    xor dx,dx
.next:
    rol ax,5
    mov dl,[bx]
    add ax,dx
    inc bx
    loop .next
.done:
    ret
