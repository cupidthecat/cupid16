; Debug-only word access for checking movable memory across compaction.

global arena_probe_read, arena_probe_write

; Read a word from a locked block. The near cdecl arguments give its segment
; and byte offset. AX holds the word on return.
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

; Store a word in a locked block. The near cdecl arguments are segment, byte
; offset and value. AX holds the value on return.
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
