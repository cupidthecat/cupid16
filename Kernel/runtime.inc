global memcpy

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               memcpy
; SYNOPSIS:     Copy bytes between nonoverlapping near buffers.
; CALLED BY:    Freestanding C code using the near cdecl ABI.
; PASS:         DS = kernel data segment
;               stack = destination, source, byte count
; RETURN:       AX = destination offset
; DESTROYED:    CX, flags
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
memcpy:
    push bp
    mov bp, sp
    push si
    push di
    push es
    mov di, [bp + 4]
    mov si, [bp + 6]
    mov cx, [bp + 8]
    mov ax, di
    push ds
    pop es
    cld
    rep movsb
    pop es
    pop di
    pop si
    pop bp
    ret
