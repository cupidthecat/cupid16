; Console I/O uses the BIOS keyboard and display and, when present, COM1.

global console_getc, bios_keyboard_poll
extern graphics_active

; Reset the display to 80-column color text mode and clear the screen.
; General and segment registers are preserved.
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

; With DS addressing kernel data, set COM1 for polled 9600-baud 8N1.
; A zero BIOS port address disables serial I/O. AX, DX and flags may change.
serial_init:
    push es
    mov ax, 0x0040
    mov es, ax
    mov dx, [es:0]
    pop es
    mov [serial_port], dx
    test dx, dx
    jz .done

    ; The divisor latch exposes the baud divisor at the first two UART
    ; addresses until the next line control write.
    add dx, 3
    mov al, 0x80
    out dx, al
    sub dx, 3
    mov al, 12
    out dx, al
    inc dx
    xor al, al
    out dx, al
    add dx, 2
    mov al, 0x03
    out dx, al

    ; Disable UART interrupts for polling, reset any FIFOs, and assert DTR
    ; and RTS.
    sub dx, 2
    xor al, al
    out dx, al
    inc dx
    mov al, 0x07
    out dx, al
    add dx, 2
    mov al, 0x03
    out dx, al
.done:
    ret

; Write AL to COM1 and to the BIOS display while text mode owns the screen.
; DS must address kernel data.
; A stalled UART times out. General and segment registers are preserved.
console_putc:
    pusha
    cmp word [graphics_active], 0
    jne .serial
    push ds
    push es
    push ax
    mov ah, 0x0e
    mov bx, 0x0007
    int 0x10
    pop ax
    pop es
    pop ds

.serial:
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

; Print the NUL-terminated string at DS:SI with DF clear. SI advances past
; the terminator and AL ends at zero. DS must address kernel data.
console_print:
    lodsb
    test al, al
    jz .done
    call console_putc
    jmp console_print
.done:
    ret

; Write CR and LF with DS addressing kernel data. AL ends at LF.
console_newline:
    mov al, 13
    call console_putc
    mov al, 10
    jmp console_putc

; Read the BIOS keyboard or COM1 into AX, with AH clear. DS must address
; kernel data and interrupts must be enabled. Enter and serial CR, LF or
; CRLF return a single LF.
console_getc:
    push dx
.poll:
    cmp word [graphics_active], 0
    jne .serial
    mov ah, 0x01
    int 0x16
    jnz .keyboard
.serial:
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

; Remove one BIOS keyboard word if available. The cdecl near pointer
; receives AL as the character and AH as the scan code. Return one in
; AX for a key or zero when the queue is empty. Preserve DS, ES and IF.
bios_keyboard_poll:
    push bp
    mov bp, sp
    push word [bp + 4]
    pushf
    cli
    pusha
    push ds
    push es
    mov ah, 1
    int 0x16
    jz .empty
    xor ax, ax
    int 0x16
    mov cx, ax
    mov ax, 1
    jmp .result
.empty:
    xor ax, ax
.result:
    pop es
    pop ds
    mov bp, sp
    test ax, ax
    jz .save
    mov bx, [bp + 18]
    mov [bx], cx
.save:
    mov [bp + 14], ax
    popa
    popf
    add sp, 2
    pop bp
    cld
    ret

; Print AX as four hexadecimal digits. DS addresses kernel data. AL and
; flags may change.
console_hex_word:
    push ax
    mov al, ah
    call console_hex_byte
    pop ax
; Print AL as two hexadecimal digits using the kernel data segment. AL and
; flags may change.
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

; Print AX in decimal using the kernel data segment. AX, BX, CX, DX and
; flags may change.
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
