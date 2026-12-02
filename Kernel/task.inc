; Initial task stacks and idle waits for the IRQ0 scheduler.

global task_build_frame, task_idle, task_park

; Build an IRQ0 frame with interrupts disabled and SS addressing the kernel.
; The near cdecl arguments are the exclusive stack top and the task entry
; offset. AX returns the saved SP. CX and flags may change.
task_build_frame:
    push bp
    mov bp, sp
    mov ax, [bp + 4]
    mov cx, [bp + 6]
    mov sp, ax
    xor ax, ax
    ; Match timer_irq's frame. The first IRET enables interrupts and starts
    ; task_start with kernel data in DS and ES and the entry offset in BX.
    push word 0x0202
    push cs
    push word task_start
    push ds
    push ds
    push ax
    push ax
    push ax
    push cx
    push ax
    push ax
    push ax
    push ax
    mov ax, sp
    mov sp, bp
    pop bp
    ret

; IRET enters here with the near task routine in BX. Retire the task if
; its routine returns.
task_start:
    call bx
    call task_finish

; Wait here with interrupts enabled until the scheduler has a ready task.
task_idle:
    hlt
    jmp task_idle

; Wait for an interrupt with interrupts disabled on entry and return. STI
; before HLT lets a pending IRQ wake the task. General registers survive.
task_park:
    sti
    hlt
    cli
    ret
