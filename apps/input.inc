; @file Use standard input for an empty argument or a single dash.
; SI holds the argument. Return the input in BX or branch to .failed.
    xor bx,bx
    cmp byte [si],0
    je .input
    cmp word [si],'-'
    je .input
    mov dx,si
    mov ax,3
    call far [0]
    cmp ax,-1
    je .failed
    mov bx,ax
.input:
