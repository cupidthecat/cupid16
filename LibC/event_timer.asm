; Event timer calls. The appointment's low and high words go in BX and CX.

bits 16
cpu 286

extern __cupid16_syscall_result
global event_timer_start, event_timer_at, event_timer_cancel, event_timer_read

section .text
%include "libc_syscall.inc"

native_call event_timer_start, 279, 2
native_call event_timer_at, 280, 2
native_call event_timer_cancel, 281, 1
native_call event_timer_read, 282, 2
