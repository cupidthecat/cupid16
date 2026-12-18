; @file Enter a foreground program and switch stacks for native services.
cpu 286
bits 16
section .bss align=2
kernel_sp resw 1
user_sp resw 1
user_ss resw 1

section .text align=1
global enter_program
extern native_call

; enter_program(segment, top, entry, zero_start). C pops arguments, gets AX.
; Save BP, SI, DI, DS and ES on the kernel stack (10 bytes). The program
; owns SS:SP until a far call or return. Only one child runs at a time.
enter_program:
    mov bx,sp
    push bp
    push si
    push di
    push ds
    push es
    mov [kernel_sp],sp
    mov ax,[bx+2]
    mov cx,[bx+4]
    mov dx,[bx+6]
    mov di,[bx+8]
    mov ds,ax
    mov es,ax
    mov word [0],service
    mov [2],cs
    mov [8],cx
    sub cx,di
    xor ax,ax
    cld
    shr cx,1
    rep stosw
    jnc .ready
    stosb
.ready:
    cli
    mov ax,ds
    mov ss,ax
    mov sp,[8]
    push cs
    push word .resume
    push ax
    push dx
    mov si,16
    cld
    sti
    retf
.resume:
    cli
    mov dx,cs
    mov ss,dx
    mov sp,[cs:kernel_sp]
    pop es
    pop ds
    pop di
    pop si
    pop bp
    cld
    sti
    ret

; Call far [0] with AX, BX, CX, DX. Preserve all but AX and flags.
; The child uses 20 bytes including the return address. The four C
; arguments and near return address take 10 bytes on the kernel stack.
service:
    push bx
    push cx
    push dx
    push ds
    push es
    push bp
    push si
    push di
    cli
    mov [cs:user_ss],ss
    mov [cs:user_sp],sp
    mov si,cs
    mov ss,si
    mov sp,[cs:kernel_sp]
    mov ds,si
    mov es,si
    cld
    sti
    push dx
    push cx
    push bx
    push ax
    call native_call
    add sp,8
    cli
    mov ss,[user_ss]
    mov sp,[user_sp]
    pop di
    pop si
    pop bp
    pop es
    pop ds
    pop dx
    pop cx
    pop bx
    sti
    retf
