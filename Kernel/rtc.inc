; Read one CMOS byte selected by the near cdecl argument. Return it in AX.
; Keep the index and data transfers together if an IRQ arrives between them.
global rtc_register
rtc_register:
    push bp
    mov bp, sp
    mov al, [bp + 4]
    pushf
    cli
    out 0x70, al
    in al, 0x71
    popf
    xor ah, ah
    pop bp
    ret
