; Near cdecl memory primitives shared by the kernel and native libc.

global memcpy, memset

; Copy between disjoint buffers in DS. The near cdecl arguments are
; destination offset, source offset and byte count. AX holds the original
; destination on return. The copy consumes CX and clears DF.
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

; Fill a buffer in DS. The near cdecl arguments are the destination offset,
; the fill byte in the low byte of a word, and the byte count. AX holds the
; original destination on return. CX ends at zero and DF is clear.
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
