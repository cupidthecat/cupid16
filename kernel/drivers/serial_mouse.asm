; @file 8250 receive queue for a Microsoft-compatible mouse on COM1.
cpu 286
bits 16
section .text align=1
global mouse_uart_open, serial_mouse_close, mouse_uart_read, mouse_ticks

COM1 equ 0x3f8
UART_IER equ COM1+1
UART_LCR equ COM1+3
UART_MCR equ COM1+4
UART_LSR equ COM1+5
PIC_MASK equ 0x21
IRQ_MASK equ 0x10
IRQ_VECTOR equ 0x0c*4
QUEUE_MASK equ 31

mouse_uart_open:
    push es
    pushf
    cli
    xor ax,ax
    mov es,ax
    cmp word [es:0x400],COM1
    jne .done
    mov ax,[es:IRQ_VECTOR]
    mov [old_vector],ax
    mov ax,[es:IRQ_VECTOR+2]
    mov [old_vector+2],ax
    mov word [es:IRQ_VECTOR],mouse_irq
    mov [es:IRQ_VECTOR+2],cs
    mov word [head],0
    mov byte [overflow],0

    mov dx,UART_LCR
    in al,dx
    mov [old_lcr],al
    mov al,0x82
    out dx,al
    mov dx,COM1
    in al,dx
    mov [old_divisor],al
    mov al,96
    out dx,al
    inc dx
    in al,dx
    mov [old_divisor+1],al
    xor al,al
    out dx,al
    mov dx,UART_LCR
    mov al,2
    out dx,al
    mov dx,UART_IER
    in al,dx
    mov [old_ier],al
    xor al,al
    out dx,al
    mov dx,UART_MCR
    in al,dx
    mov [old_mcr],al
    xor al,al
    out dx,al
    ; Drop any bytes from a previous owner before powering the mouse.
    mov cx,16
.flush:
    mov dx,UART_LSR
    in al,dx
    test al,1
    jz .enable
    mov dx,COM1
    in al,dx
    loop .flush
.enable:
    mov dx,UART_MCR
    mov al,0x0b
    out dx,al
    mov dx,UART_IER
    mov al,1
    out dx,al
    in al,PIC_MASK
    mov ah,al
    and ah,IRQ_MASK
    mov [old_mask],ah
    and al,~IRQ_MASK
    out PIC_MASK,al
    mov byte [active],1
.done:
    popf
    pop es
    ret

serial_mouse_close:
    cmp byte [active],0
    je .done
    push es
    pushf
    cli
    mov dx,UART_IER
    xor al,al
    out dx,al
    xor ax,ax
    mov es,ax
    mov ax,[old_vector]
    mov [es:IRQ_VECTOR],ax
    mov ax,[old_vector+2]
    mov [es:IRQ_VECTOR+2],ax
    mov dx,UART_LCR
    mov al,0x82
    out dx,al
    mov dx,COM1
    mov al,[old_divisor]
    out dx,al
    inc dx
    mov al,[old_divisor+1]
    out dx,al
    mov dx,UART_LCR
    mov al,[old_lcr]
    and al,0x7f
    out dx,al
    mov dx,UART_MCR
    mov al,[old_mcr]
    out dx,al
    mov dx,UART_IER
    mov al,[old_ier]
    out dx,al
    mov dx,UART_LCR
    mov al,[old_lcr]
    out dx,al
    in al,PIC_MASK
    and al,~IRQ_MASK
    or al,[old_mask]
    out PIC_MASK,al
    mov byte [active],0
    mov word [head],0
    mov byte [overflow],0
    popf
    pop es
.done:
    ret

; A discontinuity discards the queue and resets the foreground packet parser.
; Return -2 on discontinuity, -1 on empty, or the next byte.
mouse_uart_read:
    pushf
    cli
    mov ax,-1
    mov bl,[tail]
    cmp byte [overflow],0
    jne .lost
    cmp bl,[head]
    je .done
    xor bh,bh
    xor ax,ax
    mov al,[queue+bx]
    inc bl
    and bl,QUEUE_MASK
    mov [tail],bl
    jmp .done
.lost:
    mov bl,[head]
    mov [tail],bl
    mov byte [overflow],0
    dec ax
.done:
    popf
    ret

mouse_irq:
    push ax
    push bx
    push dx
    push ds
    push cs
    pop ds
.next:
    mov dx,UART_LSR
    in al,dx
    test al,0x1e
    jz .ready
    mov byte [overflow],1
.ready:
    test al,1
    jz .ack
    mov dx,COM1
    in al,dx
    xor bh,bh
    mov bl,[head]
    mov ah,bl
    inc ah
    and ah,QUEUE_MASK
    cmp ah,[tail]
    je .full
    mov [queue+bx],al
    mov [head],ah
    jmp .next
.full:
    mov byte [overflow],1
    jmp .next
.ack:
    mov al,0x20
    out 0x20,al
    pop ds
    pop dx
    pop bx
    pop ax
    iret

mouse_ticks:
    push es
    xor ax,ax
    mov es,ax
    mov ax,[es:0x46c]
    pop es
    ret

section .bss
old_vector resw 2
old_divisor resw 1
old_lcr resb 1
old_ier resb 1
old_mcr resb 1
old_mask resb 1
active resb 1
overflow resb 1
head resb 1
tail resb 1
queue resb QUEUE_MASK+1
