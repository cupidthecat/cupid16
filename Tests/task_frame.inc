; Check a kernel task frame through an IRQ0 switch to a peer and back.

global task_frame_probe, task_probe_active, task_probe_peer

; Check the register frame across IRQ0 preemption with interrupts enabled. The
; peer waits for task_probe_active before setting task_probe_peer. CS
; overrides keep kernel state accessible while DS and ES hold test values. AX
; returns one on success or zero on a changed frame or timeout.
task_frame_probe:
    push ds
    push es
    pusha
    mov ax, [cs:tick_count]
    mov [cs:probe_tick], ax
    mov [cs:probe_sp], sp
    mov ax, 0x0040
    mov ds, ax
    mov ax, 0xb800
    mov es, ax
    mov ax, 0xa1a1
    mov bx, 0xb2b2
    mov cx, 0xc3c3
    mov dx, 0xd4d4
    mov si, 0x5151
    mov di, 0xd1d1
    mov bp, 0xb5b5
    std
    mov word [cs:task_probe_active], 1
.wait:
    cmp word [cs:task_probe_peer], 0
    jne .check
    push ax
    mov ax, [cs:tick_count]
    sub ax, [cs:probe_tick]
    cmp ax, 20
    pop ax
    jb .wait
    jmp .fail
.check:
    cmp ax, 0xa1a1
    jne .fail
    cmp bx, 0xb2b2
    jne .fail
    cmp cx, 0xc3c3
    jne .fail
    cmp dx, 0xd4d4
    jne .fail
    cmp si, 0x5151
    jne .fail
    cmp di, 0xd1d1
    jne .fail
    cmp bp, 0xb5b5
    jne .fail
    cmp sp, [cs:probe_sp]
    jne .fail
    mov ax, ds
    cmp ax, 0x0040
    jne .fail
    mov ax, es
    cmp ax, 0xb800
    jne .fail
    pushf
    pop ax
    and ax, 0x0600
    cmp ax, 0x0600           ; DF and IF
    jne .fail
    mov ax, 1
    jmp .done
.fail:
    xor ax, ax
.done:
    mov [cs:probe_result], ax
    cld
    popa
    pop es
    pop ds
    mov ax, [cs:probe_result]
    ret

section .bss
task_probe_active: resw 1
task_probe_peer: resw 1
probe_tick: resw 1
probe_sp: resw 1
probe_result: resw 1

section .text
