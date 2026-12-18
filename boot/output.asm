; @file Accumulate redirected output in sectors on the 286.
cpu 286
bits 16
section .text align=1
global write_output
extern pending_output, stage_output, checksum

; The layout checks in save.c cover these offsets and the 132 KiB limit.
%define length pending_output+4
%define sum    pending_output+26
%define tail   pending_output+32
%define state  pending_output+544

; write_output(data, count) returns success in AX. Caller pops both words.
; Save SI, DI and ES (6 bytes). The checksum uses 10 more including the
; saved offset, arguments and return address. Disk calls use the C stack.
; DS = SS. Clobbers AX, BX, CX, DX and flags. A failed write stays failed
; even if the program ignores the error and exits with status zero.
write_output:
    mov bx,sp
    push si
    push di
    push es
    mov si,[bx+2]
    mov di,[bx+4]
    cmp word [state],0
    jl .failed
    or di,di
    jz .ok
    cmp di,512
    ja .failed
    mov ax,[length]
    mov dx,[length+2]
    mov bx,ax
    and bx,511
    add ax,di
    adc dx,0
    cmp dx,2
    jb .fits
    ja .failed
    cmp ax,4096
    jbe .fits
.failed:
    mov word [state],-1
    xor ax,ax
    jmp .done
.ok:
    mov ax,1
.done:
    pop es
    pop di
    pop si
    ret
.fits:
    mov [length],ax
    mov [length+2],dx
    mov word [state],1
    push bx
    push di
    push si
    push word [sum]
    call checksum
    add sp,6
    mov [sum],ax
    pop bx

; Every call can finish at most one sector. Pass a whole sector straight
; to the disk writer. A split write leaves the remainder for the next call.
    mov cx,512
    sub cx,bx
    cmp di,cx
    jb .partial
    sub di,cx
    or bx,bx
    jz .whole
    push di
    mov di,tail
    add di,bx
    call .copy
    pop di
    push word tail
    jmp .stage
.whole:
    push si
.stage:
    call stage_output
    pop cx
    or ax,ax
    jz .failed
    xor bx,bx
    or di,di
    jz .ok
.partial:
    mov cx,di
    mov di,tail
    add di,bx
    call .copy
    jmp .ok
.copy:
    push ds
    pop es
    cld
    shr cx,1
    rep movsw
    jnc .even
    movsb
.even:
    ret
