; @file Near strings and byte buffers for the 286.
cpu 286
bits 16
section .text.copy align=1
global copy

; copy(dest, src). Both strings fit in DS. Include the terminating zero.
; Caller pops the arguments. Save SI (two bytes). Clobber AX, BX and flags.
copy:
    mov bx,sp
    push si
    mov si,[bx+4]
    mov bx,[bx+2]
    cld
.next:
    lodsb
    mov [bx],al
    inc bx
    test al,al
    jnz .next
    pop si
    ret

section .text align=1
global clear

; clear(dest, count). DS = SS. Save DI and ES (four bytes, six at peak).
; Caller pops arguments. Clobbers AX, BX, CX and flags.
clear:
    mov bx,sp
    push di
    push es
    push ds
    pop es
    mov di,[bx+2]
    mov cx,[bx+4]
    xor ax,ax
    cld
    shr cx,1
    rep stosw
    jnc .done
    stosb
.done:
    pop es
    pop di
    ret

; same_bytes(a, b, count) returns one if all bytes match, including zero bytes.
; DS = SS. Caller pops arguments. Saves six bytes plus two temporarily.
; Clobbers BX, CX and flags. Both ranges must fit in the segment.
global same_bytes
same_bytes:
    mov bx,sp
    push si
    push di
    push es
    push ds
    pop es
    mov si,[bx+2]
    mov di,[bx+4]
    mov cx,[bx+6]
    xor ax,ax
    cld
    shr cx,1
    repe cmpsw
    jne .done
    test byte [bx+6],1
    jz .equal
    cmpsb
    jne .done
.equal:
    inc ax
.done:
    pop es
    pop di
    pop si
    ret
