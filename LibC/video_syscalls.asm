; Drawing and input calls for applications that use the display.

bits 16
cpu 286

extern __cupid16_syscall_result
global video_wait_event, video_transfer, video_get_palette, video_set_palette, video_read_row
global video_poll_key
global video_mode, video_fill, video_write_row, video_read_key, video_read_event

section .text
%include "libc_syscall.inc"

native_call video_mode, 261, 1
native_call video_fill, 262, 2
native_call video_write_row, 263, 2
native_call video_read_key, 264, 1
native_call video_read_event, 265, 1
native_call video_wait_event, 267, 2
native_call video_transfer, 268, 2
native_call video_get_palette, 269, 2
native_call video_set_palette, 270, 2
native_call video_read_row, 271, 2
native_call video_poll_key, 272, 1
