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

global arena_move_paragraphs

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               arena_move_paragraphs
; SYNOPSIS:     Move a conventional-memory block to a lower segment.
; PASS:         Stack = destination segment, source segment, paragraph count
;               Count is 1 to 4096. Both offsets start at zero.
; DESTROYED:    CX, flags
; STRATEGY:     Copy forward so overlapping ranges are safe. Count words so
;               a full segment fits in CX.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
arena_move_paragraphs:
    push bp
    mov bp, sp
    push ds
    push es
    push si
    push di
    mov es, [bp + 4]
    mov ds, [bp + 6]
    mov cx, [bp + 8]
    shl cx, 3
    xor si, si
    xor di, di
    cld
    rep movsw
    pop di
    pop si
    pop es
    pop ds
    pop bp
    ret

%if DEBUG_BUILD
%include "Tests/arena_probe.inc"
%endif
