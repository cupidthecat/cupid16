global console_getc

screen_clear:
    pusha
    push ds
    push es
    mov ax, 0x0003
    int 0x10
    pop es
    pop ds
    popa
    ret

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               serial_init
; SYNOPSIS:     Set up the BIOS-reported COM1 UART for polled I/O.
; PASS:         DS = kernel data segment
; DESTROYED:    AX, DX, flags
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
serial_init:
    push es
    mov ax, 0x0040
    mov es, ax
    mov dx, [es:0]
    pop es
    mov [serial_port], dx
    test dx, dx
    jz .done

    add dx, 3
    mov al, 0x80
    out dx, al                ; Divisor latch
    sub dx, 3
    mov al, 12
    out dx, al                ; 9600 baud
    inc dx
    xor al, al
    out dx, al
    add dx, 2
    mov al, 0x03
    out dx, al                ; 8 data bits, no parity, 1 stop bit
    sub dx, 2
    xor al, al
    out dx, al                ; UART interrupts off
    inc dx
    mov al, 0x07
    out dx, al                ; Enable and clear FIFOs where present
    add dx, 2
    mov al, 0x03
    out dx, al                ; DTR and RTS
.done:
    ret

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               console_putc
; SYNOPSIS:     Display one character and mirror it to COM1 when present.
; PASS:         AL = character, DS = kernel data segment
; DESTROYED:    Flags.
; STRATEGY:     Bound the UART wait so the display remains usable.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
console_putc:
    pusha
    push ds
    push es
    push ax
    mov ah, 0x0e
    mov bx, 0x0007
    int 0x10
    pop ax
    pop es
    pop ds

    mov dx, [serial_port]
    test dx, dx
    jz .done
    mov bl, al
    add dx, 5
    mov cx, 0xffff
.wait_uart:
    in al, dx
    test al, 0x20
    jnz .send
    loop .wait_uart
    jmp .done
.send:
    sub dx, 5
    mov al, bl
    out dx, al
.done:
    popa
    ret

console_print:
    lodsb
    test al, al
    jz .done
    call console_putc
    jmp console_print
.done:
    ret

console_newline:
    mov al, 13
    call console_putc
    mov al, 10
    jmp console_putc

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               console_getc
; SYNOPSIS:     Wait for a character from the BIOS keyboard or COM1.
; PASS:         DS = kernel data segment, interrupts enabled
; RETURN:       AX = input byte. Enter, CR, and LF return LF.
; DESTROYED:    Flags.
; STRATEGY:     Check the keyboard first. Coalesce serial CRLF and sleep
;               between polls when idle.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
console_getc:
    push dx
.poll:
    mov ah, 0x01
    int 0x16
    jnz .keyboard
    mov dx, [serial_port]
    test dx, dx
    jz .sleep
    add dx, 5
    in al, dx
    test al, 1
    jz .sleep
    sub dx, 5
    in al, dx
    cmp al, 13
    je .serial_cr
    cmp al, 10
    jne .serial_other
    cmp byte [serial_saw_cr], 0
    je .done
    mov byte [serial_saw_cr], 0
    jmp .poll
.serial_other:
    mov byte [serial_saw_cr], 0
    jmp .done
.serial_cr:
    mov byte [serial_saw_cr], 1
    mov al, 10
    jmp .done
.keyboard:
    xor ah, ah
    int 0x16
    cmp al, 13
    jne .done
    mov al, 10
    jmp .done
.sleep:
    hlt
    jmp .poll
.done:
    pop dx
    xor ah, ah
    ret

console_hex_word:
    push ax
    mov al, ah
    call console_hex_byte
    pop ax
console_hex_byte:
    push ax
    shr al, 4
    call .digit
    pop ax
    and al, 0x0f
.digit:
    add al, '0'
    cmp al, '9'
    jbe .write
    add al, 'A' - '9' - 1
.write:
    jmp console_putc

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               console_decimal
; SYNOPSIS:     Display an unsigned 16-bit integer in base ten.
; PASS:         AX = integer, DS = kernel data segment
; DESTROYED:    AX, BX, CX, DX, flags
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
console_decimal:
    mov bx, 10
    xor cx, cx
.divide:
    xor dx, dx
    div bx
    push dx
    inc cx
    test ax, ax
    jnz .divide
.write:
    pop ax
    add al, '0'
    call console_putc
    loop .write
    ret

section .bss
serial_port: resw 1
serial_saw_cr: resb 1

section .text
