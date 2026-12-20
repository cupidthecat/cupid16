; @file Test timer dispatch, short pipe reads and duplicate endpoints.
cpu 286
bits 16
org 256

    cmp byte [si],'s'
    jne awake
    ; No services or voluntary yields. Another task must get a turn.
    jmp short $
awake:
    cmp byte [si],'r'
    jne copy
    mov ax,1
    mov bx,2
    mov cx,end_message-message
    mov dx,message
    call far [0]
    xor ax,ax
    retf
copy:
    ; Keep the pipe alive after both standard handles close.
    xor bx,bx
    call duplicate
    inc bx
    call duplicate
    mov bx,3
    xor cx,cx
    xor dx,dx
    mov ax,5
    call far [0]
    cmp ax,-1
    jne bad
    ; Sleep across several hardware interrupts. Verify the saved flags
    ; and registers, including the direction flag after a kernel switch.
    mov cx,3
    mov di,0x5678
    std
again:
    stc
    hlt
    jnc bad
    loop again
    pushf
    pop ax
    cld
    test ax,0x400
    jz bad
    cmp di,0x5678
    jne bad
    mov dx,buffer
read:
    mov bx,3
    mov cx,73
    mov ax,2
    call far [0]
    test ax,ax
    jz done
    js bad
    mov cx,ax
    inc bx
    mov ax,1
    call far [0]
    cmp ax,cx
    je read
bad:
    mov ax,93
done:
    retf
duplicate:
    mov ax,6
    call far [0]
    sub ax,bx
    cmp ax,3
    jne .failed
    mov ax,4
    call far [0]
    test ax,ax
    jnz .failed
    ret
.failed:
    pop ax
    jmp bad
message db 'Second task awake',10
end_message:
buffer:
