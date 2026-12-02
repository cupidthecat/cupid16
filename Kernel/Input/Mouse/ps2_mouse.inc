; The BIOS owns the auxiliary controller and IRQ12. Its far callback
; places complete three-byte reports in a queue for foreground input.

%define PS2_SLOT_BYTES 4
%define PS2_LAST_REPORT (15 * PS2_SLOT_BYTES)

global ps2_mouse_open, ps2_mouse_close, ps2_mouse_report

; Initialize three-byte reports and install the callback. Return one on
; success or zero if the BIOS or device declines. Preserve flags and all
; registers except AX.
ps2_mouse_open:
    pushf
    pusha
    push ds
    push es

    xor ax, ax
    mov es, ax
    test byte [es:0x410], 4       ; BIOS equipment word advertises an auxiliary device.
    jz .unavailable

    mov ax, 0xc205
    mov bx, 0x0300
    stc
    int 0x15
    jc .done

    push word __kernel_ds
    pop ds
    xor ax, ax
    mov [ps2_first], ax
    mov [ps2_next], ax
    mov [ps2_overrun], al
    push cs
    pop es
    mov bx, ps2_mouse_callback
    mov ax, 0xc207
    stc
    int 0x15
    jc .done

    mov ax, 0xc200
    mov bx, 0x0100
    stc
    int 0x15
    jnc .done
    call ps2_mouse_remove
.unavailable:
    stc
.done:
    pop es
    pop ds
    popa
    mov ax, 0
    adc ax, 0
    xor ax, 1
    popf
    ret

; Stop reports and clear the BIOS callback before returning to text mode.
; Preserve all registers and flags.
ps2_mouse_close:
    pushf
    pusha
    push ds
    push es
    xor bx, bx
    mov ax, 0xc200
    int 0x15
    call ps2_mouse_remove
    pop es
    pop ds
    popa
    popf
    ret

; Clear the BIOS callback with ES:BX = 0000:0000. The caller saves registers.
ps2_mouse_remove:
    xor bx, bx
    mov es, bx
    mov ax, 0xc207
    int 0x15
    ret

; Copy one report to the caller's three-byte near buffer. Return one for
; a report, zero for an empty queue, or -1 after discarding lost input.
; Preserve flags and callee-saved registers. AX and DX may change.
ps2_mouse_report:
    push bp
    mov bp, sp
    pushf
    cli
    push bx
    mov bx, [ps2_first]
    cmp byte [ps2_overrun], 0
    jne .lost
    xor ax, ax
    cmp bx, [ps2_next]
    je .done
    mov ax, [ps2_queue + bx]
    mov dl, [ps2_queue + bx + 2]
    add bx, PS2_SLOT_BYTES
    and bx, PS2_LAST_REPORT
    mov [ps2_first], bx
    mov bx, [bp + 4]
    mov [bx], ax
    mov [bx + 2], dl
    mov ax, 1
    jmp .done
.lost:
    mov byte [ps2_overrun], 0
    mov bx, [ps2_next]
    mov [ps2_first], bx
    mov ax, -1
.done:
    pop bx
    popf
    pop bp
    ret

; The BIOS pushes status, X, Y and Z words before its far call. Copy the
; first three protocol bytes with interrupts masked. RETF leaves the BIOS
; to remove the arguments and acknowledge its IRQ. Preserve all registers.
ps2_mouse_callback:
    push bp
    mov bp, sp
    pushf
    cli
    push ax
    push bx
    push ds
    push word __kernel_ds
    pop ds
    mov bx, [ps2_next]
    mov ax, bx
    add ax, PS2_SLOT_BYTES
    and ax, PS2_LAST_REPORT
    cmp ax, [ps2_first]
    je .lost
    mov [ps2_next], ax
    mov al, [bp + 12]
    mov ah, [bp + 10]
    mov [ps2_queue + bx], ax
    mov al, [bp + 8]
    mov [ps2_queue + bx + 2], al
    jmp .done
.lost:
    mov byte [ps2_overrun], 1
.done:
    pop ds
    pop bx
    pop ax
    popf
    pop bp
    retf

section .bss
ps2_first: resw 1
ps2_next: resw 1
ps2_overrun: resb 1
ps2_queue: resb PS2_LAST_REPORT + PS2_SLOT_BYTES

section .text
