; @file Read the PC/AT calendar through the BIOS.
cpu 286
bits 16
section .text align=1
global rtc_read_date

; Return packed BCD century/year in CX and month/day in DX. CF signals
; failure. Preserve BX, SI, DI, BP and segments. Clobber AX and flags.
rtc_read_date:
    push bx
    push si
    push di
    push bp
    push ds
    push es
    xor cx,cx
    xor dx,dx
    mov ax,0x0400
    int 0x1a
    pop es
    pop ds
    pop bp
    pop di
    pop si
    pop bx
    ret
