; @file Nonblocking BIOS keyboard check and interrupt sleep.
cpu 286
bits 16
section .text align=1
global key_ready, sleep_tick

; Return a boolean in AX. Only the BIOS interrupt uses stack.
key_ready:
    mov ah,1
    int 0x16
    mov ax,0
    jz .none
    inc ax
.none:
    ret

; A keyboard, timer or UART interrupt can wake us.
sleep_tick:
    sti
    hlt
    ret
