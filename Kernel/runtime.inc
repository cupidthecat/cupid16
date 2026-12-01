; Kernel memory primitives for near buffers and paragraph-aligned arena
; blocks.

%include "near_memory.inc"

global arena_move_paragraphs

; Move 1 to 4096 paragraphs down in conventional memory. The near cdecl
; arguments are destination segment, source segment and paragraph count. Both
; ranges start at offset zero. Copy forward to allow overlap. Counting words
; lets CX cover a full segment. The copy consumes CX and clears DF.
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
