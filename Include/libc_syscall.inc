; The macro takes the exported name, syscall number and number of argument
; words. Copy up to three words from the near cdecl stack to BX, CX and DX
; with DS addressing application data. INT 80h returns its result in AX.
; Convert negative results to errno and -1. Preserve BX and BP.
%macro native_call 3
%1:
    push bp
    mov bp, sp
    push bx
%if %3 > 0
    mov bx, [bp + 4]
%endif
%if %3 > 1
    mov cx, [bp + 6]
%endif
%if %3 > 2
    mov dx, [bp + 8]
%endif
    mov ax, %2
    int 0x80
    jmp __cupid16_syscall_result
%endmacro
