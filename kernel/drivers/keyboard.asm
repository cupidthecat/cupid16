; @file Wait for a BIOS key with an editor checkpoint timeout.
cpu 286
bits 16
section .text align=1
global idle_key

; idle_key() returns the BIOS key in AX, or zero after 36 timer ticks.
; Preserve ES and SI (four bytes). INT 16h uses the BIOS interrupt stack
; frame on our stack. Clobbers AX and flags. Return with interrupts on.
idle_key:
    push es
    push si
    xor ax,ax
    mov es,ax
    mov si,[es:0x046c]
.poll:
    mov ah,1
    int 0x16
    jnz .read
    mov ax,[es:0x046c]
    sub ax,si
    cmp ax,36
    jae .timeout
    sti
    hlt
    jmp .poll
.read:
    xor ah,ah
    int 0x16
    jmp .done
.timeout:
    xor ax,ax
.done:
    pop si
    pop es
    ret
