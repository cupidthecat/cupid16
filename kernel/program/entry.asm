; @file Run a native task until it exits, calls a service or uses one tick.
cpu 286
bits 16
section .bss align=2
kernel_sp resw 1
active resw 1
user_cs resw 1
old_timer resd 1

section .text align=1
global enter_program, timer_start, timer_stop, break_pending, key_ready, sleep_tick

%define timer_vector (8 * 4)

; timer_start() and timer_stop() bracket the foreground job. Preserve ES
; (two bytes). Only touch the vector with interrupts off. Clobber AX.
timer_start:
    push es
    xor ax,ax
    mov es,ax
    cli
    mov ax,[es:timer_vector]
    mov [old_timer],ax
    mov ax,[es:timer_vector+2]
    mov [old_timer+2],ax
    mov word [es:timer_vector],timer_tick
    mov [es:timer_vector+2],cs
    sti
    pop es
    ret

timer_stop:
    push es
    xor ax,ax
    mov es,ax
    cli
    mov ax,[old_timer]
    mov [es:timer_vector],ax
    mov ax,[old_timer+2]
    mov [es:timer_vector+2],ax
    sti
    pop es
    ret

; enter_program(Context *). Caller pops the argument. Save ten bytes on
; the kernel stack. Context holds SP, segment, AX, BX, CX and DX in order.
; A new task has SP=0 and supplies entry, stack top and BSS start in AX,
; BX and CX. A suspended task left its return path on its own stack.
enter_program:
    mov bx,sp
    push bp
    push si
    push di
    push ds
    push es
    mov [kernel_sp],sp
    mov bx,[bx+2]
    mov [active],bx
    mov ax,[bx+2]
    mov [user_cs],ax
    cmp word [bx],0
    je .new
    cli
    mov ss,ax
    mov sp,[bx]
    mov ax,[bx+4]
    ret
.new:
    mov dx,[bx+4]
    mov cx,[bx+6]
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
    push word exited
    push ax
    push dx
    mov si,16
    sti
    retf

exited:
    cli
    mov bx,[cs:active]
    mov [cs:bx+4],ax
    xor ax,ax
    jmp kernel

; A service leaves 22 bytes including the far call on the child stack.
; The scheduler may hold this request until a pipe or key is ready.
service:
    cli
    push ds
    push es
    push bp
    push si
    push di
    push bx
    push cx
    push dx
    push word .resume
    mov si,[cs:active]
    mov [cs:si+4],ax
    mov [cs:si+6],bx
    mov [cs:si+8],cx
    mov [cs:si+10],dx
    mov ax,1
    jmp suspend
.resume:
    pop dx
    pop cx
    pop bx
    pop di
    pop si
    pop bp
    pop es
    pop ds
    sti
    retf

; Chain IRQ0 for BIOS timekeeping and PIC acknowledgement. Only interrupt
; a task in its own code. Never suspend firmware or a kernel service.
; The task keeps 28 bytes including the CPU frame while suspended.
timer_tick:
    push bp
    mov bp,sp
    push ax
    mov ax,[cs:user_cs]
    cmp [bp+4],ax
    pop ax
    pop bp
    je .slice
    jmp far [cs:old_timer]
.slice:
    cld
    pushf
    call far [cs:old_timer]
    cli
    pusha
    push ds
    push es
    push word .resume
    mov ax,2
    jmp suspend
.resume:
    pop es
    pop ds
    popa
    iret

suspend:
    mov bx,[cs:active]
    mov [cs:bx],sp
kernel:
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

; break_pending() returns one in AX after dropping typeahead through
; Ctrl-C. Preserve later keys. Save DS (two bytes), clobber BX,CX,DX.
; A full AT keyboard queue holds 15 keys. Bound the scan even if damaged.
break_pending:
    push ds
    mov bx,0x40
    mov ds,bx
    xor ax,ax
    cli
    mov bx,[0x1a]
    mov cx,16
.next:
    cmp bx,[0x1c]
    je .done
    mov dl,[bx]
    add bx,2
    cmp bx,[0x82]
    jb .check
    mov bx,[0x80]
.check:
    cmp dl,3
    je .found
    loop .next
    jmp .done
.found:
    mov [0x1a],bx
    inc ax
.done:
    sti
    pop ds
    ret

; key_ready() returns a boolean in AX. Only the BIOS interrupt uses stack.
key_ready:
    mov ah,1
    int 0x16
    mov ax,0
    jz .none
    inc ax
.none:
    ret

; sleep_tick() needs no locals. A keyboard interrupt can wake us early.
sleep_tick:
    sti
    hlt
    ret
