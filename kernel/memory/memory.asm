; @file Address and copy bounded ranges between segments.
cpu 286
bits 16
section .text align=1
global data_segment, segment_copy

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
