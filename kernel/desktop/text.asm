; @file Locate line breaks and count wrapped rows in documents.
cpu 286
bits 16
section .text align=1

; previous_line(buf, count) returns the offset after the last LF or zero.
; DS = SS. No locals. Caller pops arguments. Clobbers BX, CX and flags.
global previous_line, wrap_count
previous_line:
    mov bx,sp
    mov cx,[bx+4]
    mov bx,[bx+2]
    add bx,cx
    jcxz .done
.find:
    dec bx
    cmp byte [bx],10
    je .done
    loop .find
.done:
    mov ax,cx
    ret

; wrap_count(distance, width). DIV takes DX:AX on a 286. At most
; 135168 / 60 rows fit in the current format, so AX holds the quotient.
; No locals. Caller pops arguments. Clobbers BX, DX and flags.
wrap_count:
    mov bx,sp
    mov ax,[bx+2]
    mov dx,[bx+4]
    div word [bx+6]
    ret
