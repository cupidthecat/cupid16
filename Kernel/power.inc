; Reset or power off after the console has released the mounted volume.

global power_reboot, power_shutdown, power_halt
extern filesystem_release

; With the console stack active, DS pointing at kernel data and interrupts
; enabled, release the volume and mark a BIOS warm restart. Request a reset
; from the AT keyboard controller, with the BIOS reset vector as fallback.
power_reboot:
    call filesystem_release
    mov si, reboot_message
    call console_print
    cli
    mov ax, 0x40
    mov es, ax
    mov word [es:0x72], 0x1234
    xor cx, cx
.wait_controller:
    in al, 0x64
    test al, 2
    jz .reset
    loop .wait_controller
    jmp .bios
.reset:
    mov al, 0xfe
    out 0x64, al
    xor cx, cx
.wait_reset:
    loop .wait_reset
.bios:
    jmp 0xf000:0xfff0

; Release the volume on the console stack, then request power-off through
; real-mode APM. If the BIOS returns, print the manual power-off message
; and halt. Enter with DS pointing at kernel data and interrupts enabled.
power_shutdown:
    call power_quiesce
    xor bx, bx
    mov ax, 0x5300
    call power_apm
    jc power_stopped
    cmp bx, 0x504d
    jne power_stopped
    xor bx, bx
    mov ax, 0x5301
    call power_apm
    jc power_stopped
    mov ax, 0x5307
    mov bx, 1
    mov cx, 3
    call power_apm
    jmp power_stopped

; Release the volume with BIOS interrupts still available. Print the manual
; power-off message and halt with interrupts disabled.
power_halt:
    call power_quiesce
power_stopped:
    mov si, power_off_message
    call console_print
    cli
.stopped:
    hlt
    jmp .stopped

; Release console resources while BIOS disk interrupts are available.
power_quiesce:
    call filesystem_release
    mov si, shutdown_message
    jmp console_print

; Invoke INT 15h with the APM function in AX and its arguments in registers.
; Preserve DS and ES, clear DF and leave carry as reported by the BIOS.
power_apm:
    push ds
    push es
    stc
    int 0x15
    pop es
    pop ds
    cld
    ret

section .rodata
reboot_message: db "Rebooting Cupid16.", 13, 10, 0
shutdown_message: db "Shutting down Cupid16.", 13, 10, 0
power_off_message: db "It is safe to switch off the computer.", 13, 10, 0

section .text
