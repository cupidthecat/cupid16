; @file Filter LF-delimited input for a literal string, one line at a time.
cpu 286
bits 16
section .text align=1
global _start

%define chunk 512
%define line_limit 4096

_start:
    cmp word [si],'-F'
    jne .usage
    cmp byte [si+2],' '
    jne .usage
    add si,3
    mov [pattern],si
    mov di,si
    xor ax,ax
    mov cx,128
    repne scasb
    jne .usage
    sub di,si
    dec di
    jz .usage
    mov [pattern_length],di
    mov di,line
.read:
    mov ax,2
    xor bx,bx
    mov cx,chunk
    mov dx,buffer
    call far [0]
    or ax,ax
    js .read_error
    jz .eof
    mov si,buffer
    mov bp,si
    add bp,ax
.scan:
    mov cx,bp
    sub cx,si
    jz .read
    push di
    mov di,si
    mov al,10
    repne scasb
    mov bx,di
    pop di
    jne .copy
    dec bx
.copy:
    mov cx,bx
    sub cx,si
    mov ax,di
    add ax,cx
    cmp ax,line+line_limit
    ja .long_line
    rep movsb
    cmp si,bp
    je .read
    inc si
    push si
    call emit_line
    pop si
    jc .write_error
    mov di,line
    jmp .scan
.eof:
    cmp di,line
    je .done
    call emit_line
    jc .write_error
.done:
    mov ax,[result]
    retf
.usage:
    mov dx,usage
    mov cx,usage_end-usage
    jmp .error
.long_line:
    mov dx,long_line
    mov cx,long_line_end-long_line
    jmp .error
.read_error:
    mov dx,read_error
    mov cx,read_error_end-read_error
    jmp .error
.write_error:
    mov dx,write_error
    mov cx,write_error_end-write_error
.error:
    mov ax,1
    mov bx,2
    call far [0]
    mov ax,2
    retf

; DI points past the last byte of the line. Preserve BP. Use carry to
; report a failed write. A partial match can overlap the next candidate.
emit_line:
    push di
    mov cx,di
    sub cx,line
    sub cx,[pattern_length]
    jb .skip
    inc cx
    mov di,line
    mov bx,[pattern]
    mov al,[bx]
.search:
    repne scasb
    jne .skip
    mov dx,di
    lea si,[bx+1]
    push cx
    mov cx,[pattern_length]
    dec cx
    jz .first_byte
    repe cmpsb
.first_byte:
    pop cx
    je .match
    mov di,dx
    jcxz .skip
    jmp .search
.skip:
    pop di
    clc
    ret
.match:
    pop di
    mov byte [di],10
    inc di
    mov dx,line
.write:
    mov cx,di
    sub cx,dx
    cmp cx,chunk
    jbe .send
    mov cx,chunk
.send:
    mov ax,1
    mov bx,ax
    call far [0]
    cmp ax,cx
    jne .failed
    add dx,cx
    cmp dx,di
    jb .write
    mov word [result],0
    clc
    ret
.failed:
    stc
    ret

section .rodata align=1
usage db 'Usage: grep -F text < file',10
usage_end:
long_line db 'grep: line exceeds 4096 bytes',10
long_line_end:
read_error db 'grep: cannot read input',10
read_error_end:
write_error db 'grep: cannot write output',10
write_error_end:

section .data align=2
result dw 1

section .bss align=2
pattern resw 1
pattern_length resw 1
buffer resb chunk
line resb line_limit+1
