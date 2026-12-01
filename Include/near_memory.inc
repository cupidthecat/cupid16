global memcpy, memset

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               memcpy
; SYNOPSIS:     Copy bytes between nonoverlapping near buffers.
; CALLED BY:    Freestanding C code using the near cdecl ABI.
; PASS:         DS = data segment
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

; Fill a near buffer and return its original address in AX.
; Stack arguments are destination, fill byte as a word, and byte count.
memset:
    push bp
    mov bp, sp
    push di
    push es
    mov di, [bp + 4]
    mov ax, [bp + 6]
    mov cx, [bp + 8]
    push ds
    pop es
    cld
    rep stosb
    mov ax, [bp + 4]
    pop es
    pop di
    pop bp
    ret
