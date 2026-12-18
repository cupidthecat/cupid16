; @file Near C calls for moving data between real-mode segments.
cpu 286
bits 16
section .text align=1
global segment_copy, data_segment

; Return the tiny model data segment in AX. No local stack.
data_segment:
    mov ax,ds
    ret

; Caller pops five words: destination segment and offset, source segment
; and offset, byte count. Saves ten bytes. Clobbers CX and flags.
; Copy forward only. Callers check both segment bounds before entry.
segment_copy:
    push bp
    mov bp,sp
    push ds
    push es
    push si
    push di
    mov es,[bp+4]
    mov di,[bp+6]
    mov ds,[bp+8]
    mov si,[bp+10]
    mov cx,[bp+12]
    cld
    shr cx,1
    rep movsw
    jnc .done
    movsb
.done:
    pop di
    pop si
    pop es
    pop ds
    pop bp
    ret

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
