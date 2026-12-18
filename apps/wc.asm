; @file Count newlines, words and bytes in one saved Cupid16 file.
cpu 286
bits 16
section .text align=1
global _start

; SI points at the entire file name, including any spaces.
_start:
    cmp byte [si],0
    je .usage
    mov dx,si
    mov ax,3
    call far [0]
    cmp ax,-1
    je .failed
    mov bx,ax
    xor di,di
.read:
    mov ax,2
    mov cx,512
    mov dx,buffer
    call far [0]
    cmp ax,-1
    je .failed
    or ax,ax
    jz .show
    add [bytes],ax
    adc word [bytes+2],0
    mov cx,ax
    mov si,buffer
; DI stays nonzero across reads until the next ASCII whitespace byte.
.next:
    lodsb
    cmp al,10
    jne .space
    add word [lines],1
    adc word [lines+2],0
.space:
    cmp al,32
    je .break
    sub al,9
    cmp al,4
    jbe .break
    or di,di
    jnz .more
    inc di
    add word [words],1
    adc word [words+2],0
    jmp .more
.break:
    xor di,di
.more:
    loop .next
    jmp .read
.usage:
    mov dx,usage
    mov cx,usage_end-usage
    jmp .error
.failed:
    mov dx,failed
    mov cx,failed_end-failed
.error:
    mov ax,1
    mov bx,2
    call far [0]
    mov ax,1
    retf
.show:
    mov si,lines
    mov di,result
    mov bx,10
.field:
    mov ax,[si]
    mov cx,[si+2]
    add si,4
; Divide the high word first. At most six digits fit on this disk.
    mov bp,sp
.digit:
    xor dx,dx
    xchg ax,cx
    div bx
    xchg ax,cx
    div bx
    add dl,'0'
    push dx
    mov dx,ax
    or dx,cx
    jnz .digit
.emit:
    pop ax
    stosb
    cmp sp,bp
    jne .emit
    mov al,' '
    stosb
    cmp si,bytes+4
    jne .field
    mov byte [di-1],10
    mov dx,result
    mov cx,di
    sub cx,dx
    mov ax,1
    mov bx,1
    call far [0]
    xor ax,ax
    retf

section .rodata align=1
usage db 'Usage: wc file',10
usage_end:
failed db 'Cannot read file',10
failed_end:

section .bss align=2
lines resd 1
words resd 1
bytes resd 1
; The input is exhausted before the first decimal digit is written.
result:
buffer resb 512
