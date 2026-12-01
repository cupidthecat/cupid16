global task_build_frame, task_idle, task_park

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               task_build_frame
; SYNOPSIS:     Build the frame that IRQ0 will restore for a new task.
; PASS:         Stack = top of new near stack, near entry routine
;               SS = kernel segment, interrupts disabled
; RETURN:       AX = saved SP
; DESTROYED:    CX, flags
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
task_build_frame:
    push bp
    mov bp, sp
    mov ax, [bp + 4]
    mov cx, [bp + 6]
    mov sp, ax
    xor ax, ax
    push word 0x0202           ; Enable interrupts on the first IRET
    push cs
    push word task_start
    push cs                   ; DS
    push cs                   ; ES
    push ax                   ; AX
    push ax                   ; CX
    push ax                   ; DX
    push cx                   ; BX = entry routine
    push ax                   ; PUSHA's SP slot
    push ax                   ; BP
    push ax                   ; SI
    push ax                   ; DI
    mov ax, sp
    mov sp, bp
    pop bp
    ret

task_start:
    call bx
    call task_finish

task_idle:
    hlt
    jmp task_idle

;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
;                               task_park
; SYNOPSIS:     Wait for an interrupt without opening a window before HLT.
; PASS:         Interrupts disabled.
; RETURN:       Interrupts disabled.
;%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
task_park:
    sti
    hlt
    cli
    ret
