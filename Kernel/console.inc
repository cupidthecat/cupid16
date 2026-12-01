; BIOS text and keyboard services share the console with a polled COM1 port.

global console_getc

; Reset the BIOS display to 80-column color text mode, clearing the screen.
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

; Read the COM1 base from the BIOS data area. With DS addressing kernel data,
; configure the UART for polled 9600-baud 8N1 operation if the port exists.
; AX, DX and flags may change.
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

; Write AL to the BIOS display and, when present, COM1. DS must address kernel
; data. A bounded wait for the UART keeps a stalled port from blocking screen
; output. General and segment registers are preserved.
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

; Print the NUL-terminated string at DS:SI with DF clear. SI ends one byte
; beyond the terminator and AL ends at zero.
console_print:
    lodsb
    test al, al
    jz .done
    call console_putc
    jmp console_print
.done:
    ret

; Print CR and LF with DS addressing kernel data. AL ends at LF.
console_newline:
    mov al, 13
    call console_putc
    mov al, 10
    jmp console_putc

; Read one byte into AX with DS addressing kernel data and interrupts enabled.
; Check the BIOS keyboard before polling COM1, then sleep until an interrupt
; if neither has input. Enter and serial CR, LF or CRLF produce one LF.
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

; Print the four hexadecimal digits in AX from high to low. AX may change.
console_hex_word:
    push ax
    mov al, ah
    call console_hex_byte
    pop ax
; Print the two hexadecimal digits in AL. AL and flags change.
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

; Print the unsigned value in AX in decimal using the kernel data segment.
; Digits are stacked in reverse order. AX, BX, CX, DX and flags may change.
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
