; Kernel task startup and idle routines for the IRQ0 scheduler.

global task_build_frame, task_idle, task_park

; Build the initial IRQ0 frame on a new kernel stack with interrupts disabled
; and SS addressing the kernel. The near cdecl arguments are the stack top and
; the entry offset. AX returns the saved SP. CX and flags may change.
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

; The first IRET enters here with BX holding the task routine. A routine
; that returns is collected by task_finish.
task_start:
    call bx
    call task_finish

; The scheduler enters this loop with interrupts enabled when no task is ready.
task_idle:
    hlt
    jmp task_idle

; Enter with interrupts disabled. STI immediately before HLT lets an interrupt
; wake the task even if it is already pending. Interrupts are disabled again
; before returning.
task_park:
    sti
    hlt
    cli
    ret
