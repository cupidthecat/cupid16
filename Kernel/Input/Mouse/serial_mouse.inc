; COM2 reception on the AT's IRQ3. Only the display event service owns
; this port while it has an active serial pointer.

%define MOUSE_DATA 0x2f8
%define MOUSE_IER (MOUSE_DATA + 1)
%define MOUSE_IIR (MOUSE_DATA + 2)
%define MOUSE_LCR (MOUSE_DATA + 3)
%define MOUSE_MCR (MOUSE_DATA + 4)
%define MOUSE_LSR (MOUSE_DATA + 5)
%define MOUSE_IRQ_MASK 8
%define MOUSE_VECTOR (0x0b * 4)
%define MOUSE_QUEUE_MASK 63

global serial_mouse_open, serial_mouse_close, serial_mouse_power, serial_mouse_byte

; Claim standard COM2 and leave DTR/RTS low until serial_mouse_power.
; Return one if the UART is present, zero otherwise. Preserve IF, BX and ES.
serial_mouse_open:
    pushf
    cli
    push bx
    push es
    xor ax, ax
    mov es, ax
    cmp word [es:0x402], MOUSE_DATA
    jne .absent
    mov dx, MOUSE_LSR
    in al, dx
    cmp al, 0xff
    je .absent

    in al, 0x21
    mov [mouse_saved_mask], al
    or al, MOUSE_IRQ_MASK
    out 0x21, al
    mov ax, [es:MOUSE_VECTOR]
    mov [cs:mouse_saved_irq], ax
    mov ax, [es:MOUSE_VECTOR + 2]
    mov [cs:mouse_saved_irq + 2], ax
    mov word [es:MOUSE_VECTOR], serial_mouse_irq
    mov [es:MOUSE_VECTOR + 2], cs

    mov dx, MOUSE_LCR
    in al, dx
    mov [mouse_saved_lcr], al
    and al, 0x7f
    out dx, al
    mov dx, MOUSE_IER
    in al, dx
    mov [mouse_saved_ier], al
    xor al, al
    out dx, al

    mov dx, MOUSE_MCR
    in al, dx
    mov [mouse_saved_mcr], al
    mov al, 8
    out dx, al

    mov dx, MOUSE_LCR
    mov al, 0x80
    out dx, al
    mov dx, MOUSE_DATA
    in al, dx
    mov [mouse_saved_divisor], al
    mov al, 96                   ; 115200 / 1200.
    out dx, al
    inc dx
    in al, dx
    mov [mouse_saved_divisor + 1], al
    xor al, al
    out dx, al
    mov dx, MOUSE_LCR
    mov al, 2                    ; 7N1.
    out dx, al

    xor ax, ax
    mov [mouse_first], ax
    mov [mouse_next], ax
    mov [mouse_overrun], al
    mov dx, MOUSE_IER
    mov al, 1
    out dx, al
    mov al, [mouse_saved_mask]
    and al, ~MOUSE_IRQ_MASK
    out 0x21, al
    mov ax, 1
    jmp .done
.absent:
    xor ax, ax
.done:
    pop es
    pop bx
    popf
    ret

; Assert the serial mouse's modem lines. COM2 must have been claimed.
serial_mouse_power:
    mov dx, MOUSE_MCR
    mov al, 0x0b
    out dx, al
    ret

; Release COM2 and restore the previous UART and IRQ configuration.
; Preserve IF and ES. AX and DX may change.
serial_mouse_close:
    pushf
    cli
    push es
    in al, 0x21
    or al, MOUSE_IRQ_MASK
    out 0x21, al

    mov dx, MOUSE_IER
    xor al, al
    out dx, al
    mov dx, MOUSE_LCR
    mov al, 0x80
    out dx, al
    mov dx, MOUSE_DATA
    mov al, [mouse_saved_divisor]
    out dx, al
    inc dx
    mov al, [mouse_saved_divisor + 1]
    out dx, al
    mov dx, MOUSE_LCR
    mov al, [mouse_saved_lcr]
    and al, 0x7f
    out dx, al
    mov dx, MOUSE_MCR
    mov al, [mouse_saved_mcr]
    out dx, al
    mov dx, MOUSE_IER
    mov al, [mouse_saved_ier]
    out dx, al
    mov dx, MOUSE_LCR
    mov al, [mouse_saved_lcr]
    out dx, al

    xor ax, ax
    mov es, ax
    mov ax, [cs:mouse_saved_irq]
    mov [es:MOUSE_VECTOR], ax
    mov ax, [cs:mouse_saved_irq + 2]
    mov [es:MOUSE_VECTOR + 2], ax
    in al, 0x21
    and al, ~MOUSE_IRQ_MASK
    mov ah, [mouse_saved_mask]
    and ah, MOUSE_IRQ_MASK
    or al, ah
    out 0x21, al
    pop es
    popf
    ret

; Return a queued byte, -1 for an empty queue, or -2 after losing input.
; A line error or full queue invalidates the pending byte stream.
serial_mouse_byte:
    pushf
    cli
    push bx
    mov bx, [mouse_first]
    mov ax, -1
    cmp byte [mouse_overrun], 0
    je .queued
    mov byte [mouse_overrun], 0
    mov bx, [mouse_next]
    mov [mouse_first], bx
    dec ax
    jmp .done
.queued:
    cmp bx, [mouse_next]
    je .done
    xor ax, ax
    mov al, [mouse_queue + bx]
    inc bx
    and bx, MOUSE_QUEUE_MASK
    mov [mouse_first], bx
.done:
    pop bx
    popf
    ret

; Drain the UART on IRQ3. Keep the interrupted stack use small and
; leave packet decoding to the foreground scheduler.
serial_mouse_irq:
    push ax
    push bx
    push cx
    push dx
    push ds
    push word __kernel_ds
    pop ds
    mov dx, MOUSE_IIR
    in al, dx
    test al, 1
    jnz .chain
    mov cx, MOUSE_QUEUE_MASK + 1
.read:
    mov dx, MOUSE_LSR
    in al, dx
    mov ah, al
    test al, 0x1e
    jz .ready
    mov byte [mouse_overrun], 1
.ready:
    test ah, 1
    jz .ack
    mov dx, MOUSE_DATA
    in al, dx
    mov bx, [mouse_next]
    mov [mouse_queue + bx], al
    inc bx
    and bx, MOUSE_QUEUE_MASK
    cmp bx, [mouse_first]
    je .full
    mov [mouse_next], bx
    loop .read
    jmp .ack
.full:
    mov byte [mouse_overrun], 1
    loop .read
.ack:
    mov al, 0x20
    out 0x20, al
    pop ds
    pop dx
    pop cx
    pop bx
    pop ax
    iret
.chain:
    pop ds
    pop dx
    pop cx
    pop bx
    pop ax
    jmp far [cs:mouse_saved_irq]

section .irq_vectors progbits alloc noexec align=2
mouse_saved_irq: dd 0

section .bss
mouse_saved_mask: resb 1
mouse_saved_lcr: resb 1
mouse_saved_mcr: resb 1
mouse_saved_ier: resb 1
mouse_saved_divisor: resw 1
mouse_overrun: resb 1
mouse_first: resw 1
mouse_next: resw 1
mouse_queue: resb MOUSE_QUEUE_MASK + 1

section .text
