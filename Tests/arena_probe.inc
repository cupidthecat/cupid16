global arena_probe_read, arena_probe_write

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               arena_probe_read
; SYNOPSIS:     Read a word through the address returned by an arena lock.
; PASS:         Stack = segment, byte offset
; RETURN:       AX = word at that address
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
arena_probe_read:
    push bp
    mov bp, sp
    push es
    push bx
    mov es, [bp + 4]
    mov bx, [bp + 6]
    mov ax, [es:bx]
    pop bx
    pop es
    pop bp
    ret

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               arena_probe_write
; SYNOPSIS:     Store a word in a test block.
; PASS:         Stack = segment, byte offset, value
; DESTROYED:    AX
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
arena_probe_write:
    push bp
    mov bp, sp
    push es
    push bx
    mov es, [bp + 4]
    mov bx, [bp + 6]
    mov ax, [bp + 8]
    mov [es:bx], ax
    pop bx
    pop es
    pop bp
    ret
