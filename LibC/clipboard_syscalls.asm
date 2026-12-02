; Native clipboard snapshot calls. The cdecl wrappers pass the item offset
; in BX, the payload offset in CX and the read capacity in DX.

bits 16
cpu 286

global clipboard_write, clipboard_read
extern __cupid16_syscall_result

section .text

%include "libc_syscall.inc"

native_call clipboard_write, 286, 2
native_call clipboard_read, 287, 3
