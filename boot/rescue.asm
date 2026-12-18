; @file Load the independent rescue program from a 1.44 MiB floppy.
cpu 286
bits 16
org 0x7c00

    cli
    xor ax,ax
    mov ds,ax
    mov ss,ax
    mov sp,0x7c00
    sti
    cld
    mov [drive],dl
    int 0x12
    cmp ax,128
    jb failed
    mov word [load_segment],0x1000
    mov ax,[length]
    dec ax
    cmp ax,0xe000
    jae failed
    shr ax,9
    inc ax
    mov [remaining],ax
.next:
    mov byte [tries],3
.retry:
    mov ax,[load_segment]
    mov es,ax
    xor bx,bx
    mov ch,[cylinder]
    mov cl,[sector]
    mov dh,[head]
    mov dl,[drive]
    mov ax,0x0201
    int 0x13
    jnc .read
    xor ax,ax
    mov dl,[drive]
    int 0x13
    dec byte [tries]
    jnz .retry
    jmp failed
.read:
    add word [load_segment],0x20
    inc byte [sector]
    cmp byte [sector],19
    jb .advance
    mov byte [sector],1
    xor byte [head],1
    jnz .advance
    inc byte [cylinder]
.advance:
    dec word [remaining]
    jnz .next
    ; Check the bytes in their final segment before executing them.
    mov cx,[length]
    mov ax,0x1000
    mov es,ax
    xor si,si
    xor ax,ax
    xor bx,bx
.sum:
    rol ax,5
    mov bl,[es:si]
    add ax,bx
    inc si
    loop .sum
    cmp ax,[expected]
    jne failed
    ; Pass the BIOS memory count in SI as the IDE loader does.
    int 0x12
    mov si,ax
    mov dl,[drive]
    xor bx,bx
    xor cx,cx
    jmp 0x1000:0
failed:
    mov si,error
.print:
    lodsb
    test al,al
    jz .halt
    out 0xe9,al
    mov ah,0x0e
    mov bx,7
    int 0x10
    jmp .print
.halt:
    cli
    hlt
    jmp .halt
drive db 0
tries db 0
sector db 2
head db 0
cylinder db 0
load_segment dw 0
remaining dw 0
error db 'Cannot load rescue',0
; The image builder fills these words from the linked program.
times 506-($-$$) db 0
length dw 0
expected dw 0
dw 0xaa55
