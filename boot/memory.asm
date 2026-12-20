; @file Kernel memory, document and keyboard helpers for the 286.
cpu 286
bits 16
section .text.copy align=1
global copy

; copy(dest, src). Both strings fit in DS. Include the terminating zero.
; Caller pops the arguments. Save SI (two bytes). Clobber AX, BX and flags.
copy:
    mov bx,sp
    push si
    mov si,[bx+4]
    mov bx,[bx+2]
    cld
.next:
    lodsb
    mov [bx],al
    inc bx
    test al,al
    jnz .next
    pop si
    ret

section .text align=1
global segment_copy, data_segment, clear, idle_key

; clear(dest, count). DS = SS. Save DI and ES (four bytes, six at peak).
; Caller pops arguments. Clobbers AX, BX, CX and flags.
clear:
    mov bx,sp
    push di
    push es
    push ds
    pop es
    mov di,[bx+2]
    mov cx,[bx+4]
    xor ax,ax
    cld
    shr cx,1
    rep stosw
    jnc .done
    stosb
.done:
    pop es
    pop di
    ret

; same_bytes(a, b, count) returns one if all bytes match, including zero bytes.
; DS = SS. Caller pops arguments. Saves six bytes plus two temporarily.
; Clobbers BX, CX and flags. Both ranges must fit in the segment.
global same_bytes
same_bytes:
    mov bx,sp
    push si
    push di
    push es
    push ds
    pop es
    mov si,[bx+2]
    mov di,[bx+4]
    mov cx,[bx+6]
    xor ax,ax
    cld
    shr cx,1
    repe cmpsw
    jne .done
    test byte [bx+6],1
    jz .equal
    cmpsb
    jne .done
.equal:
    inc ax
.done:
    pop es
    pop di
    pop si
    ret

; idle_key() returns the BIOS key in AX, or zero after 36 timer ticks.
; Preserve ES and SI (four bytes). INT 16h uses the BIOS interrupt stack
; frame on our stack. Clobbers AX and flags. Return with interrupts on.
idle_key:
    push es
    push si
    xor ax,ax
    mov es,ax
    mov si,[es:0x046c]
.poll:
    mov ah,1
    int 0x16
    jnz .read
    mov ax,[es:0x046c]
    sub ax,si
    cmp ax,36
    jae .timeout
    sti
    hlt
    jmp .poll
.read:
    xor ah,ah
    int 0x16
    jmp .done
.timeout:
    xor ax,ax
.done:
    pop si
    pop es
    ret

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

; number(unsigned long). The caller pops the argument. Preserve BP,
; use up to ten words for digits and clobber AX, BX, CX, DX and flags.
; Divide the high word first so the low quotient always fits in AX.
global number
extern putch
number:
    push bp
    mov bp,sp
    mov cx,[bp+4]
    mov ax,[bp+6]
    mov bx,10
.digit:
    xor dx,dx
    div bx
    xchg ax,cx
    div bx
    add dl,'0'
    push dx
    xchg ax,cx
    mov dx,ax
    or dx,cx
    jnz .digit
.emit:
    call putch
    pop dx
    cmp sp,bp
    jne .emit
    pop bp
    ret
