; @file Set up a tiny model segment and enter the loader or kernel.
cpu 286
bits 16
section .start progbits alloc exec nowrite align=1
global _start
extern __bss, __end, main16
_start:
    cli
    mov ax,cs
    mov ss,ax
%ifdef LOADER
    mov sp,0x7000
%else
    mov sp,0xfffe
%endif
    mov ds,ax
    mov es,ax
    cld
    push si
    push cx
    push bx
    xor dh,dh
    push dx
    xor ax,ax
    mov di,__bss
    mov cx,__end
    sub cx,di
    rep stosb
    sti
    call main16
.stop:
    cli
    hlt
    jmp .stop

%ifdef LOADER
section .text align=1
global ram_kb, load_sector, enter_kernel
ram_kb:
    int 0x12
    ret

load_sector:
    push bp
    mov bp,sp
    push si
    push di
    push es
    mov ax,0x1000
    mov es,ax
    mov di,[bp+4]
    mov si,[bp+6]
    mov cx,256
    rep movsw
    pop es
    pop di
    pop si
    pop bp
    ret

enter_kernel:
    mov bp,sp
    mov dx,[bp+2]
    mov bx,[bp+4]
    mov cx,[bp+6]
    mov si,[bp+8]
    jmp 0x1000:0
%endif
