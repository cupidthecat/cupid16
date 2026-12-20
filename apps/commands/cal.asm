; @file Print a Gregorian calendar for a month or year.
cpu 286
bits 16
section .start progbits alloc exec nowrite align=1
global _start
extern rtc_read_date

_start:
    cld
    call spaces
    cmp byte [si],0
    je .current
    call decimal
    mov bp,ax
    cmp byte [si],0
    je .whole_year
    call decimal
    cmp byte [si],0
    jne .usage
    cmp bp,1
    jb .usage
    cmp bp,12
    ja .usage
    mov bx,bp
    mov [last],bl
    jmp .set_month
.whole_year:
    mov bx,1
    mov byte [last],12
    jmp .set_month
.current:
    call rtc_read_date
    jnc .decode
    call rtc_read_date
    jc .bad_clock
.decode:
    mov bx,dx
    mov al,bl
    call bcd
    jc .bad_clock
    test al,al
    jz .bad_clock
    mov [today],al
    mov al,ch
    call bcd
    jc .bad_clock
    imul di,ax,100
    mov al,cl
    call bcd
    jc .bad_clock
    add di,ax
    jz .bad_clock
    mov al,bh
    call bcd
    jc .bad_clock
    dec ax
    cmp ax,11
    ja .bad_clock
    inc ax
    mov bx,ax
    mov [last],al
    mov ax,di
.set_month:
    mov [month],bl
    test ax,ax
    jz .usage
    mov [year],ax
    call leap_year
    mov si,bx
    call month_days
    cmp [today],al
    ja .bad_clock
    call first_weekday
.next_month:
    call print_month
    jne .output_error
    mov al,[month]
    cmp al,[last]
    je .ok
    inc byte [month]
    mov di,buffer
    call line_out
    je .next_month
.output_error:
    mov ax,1
    retf
.bad_clock:
    mov dx,no_date
    mov cx,no_date_len
    call diagnostic
    jmp .output_error
.usage:
    mov dx,usage
    mov cx,usage_len
    call diagnostic
    mov ax,2
    retf
.ok:
    xor ax,ax
    retf

section .text align=1
; SI points to the argument. Return 0..9999 in AX, and advance SI past
; the digits and following spaces. Leave an oversized number unfinished.
decimal:
    xor ax,ax
.digit:
    mov dl,[si]
    sub dl,'0'
    cmp dl,9
    ja spaces
    cmp ax,1000
    jae spaces
    imul ax,ax,10
    xor dh,dh
    add ax,dx
    inc si
    jmp .digit
.blank:
    inc si
spaces:
    cmp byte [si],' '
    je decimal.blank
    cmp byte [si],9
    je decimal.blank
    ret

; Convert AL to a word. CF reports an invalid digit. Preserve BX, CX and DI.
bcd:
    mov dh,al
    and dh,15
    shr al,4
    cmp dh,10
    jae .bad
    cmp al,10
    jae .bad
    mov dl,10
    mul dl
    add al,dh
    ret
.bad:
    stc
    ret

leap_year:
    test al,3
    jnz .done
    xor dx,dx
    mov cx,100
    div cx
    test dx,dx
    jnz .leap
    test al,3
    jnz .done
.leap:
    inc byte [leap]
.done:
    ret

; SI is the month number. Return its length in AX.
month_days:
    xor ax,ax
    mov al,[lengths+si-1]
    cmp si,2
    jne .done
    add al,[leap]
.done:
    ret

; January 1 of year 1 is Monday. Reduce elapsed days modulo seven
; without multiplying by 365, so all arithmetic fits in a word.
first_weekday:
    mov si,[year]
    dec si
    mov ax,si
    mov bx,si
    shr ax,2
    add bx,ax
    mov ax,si
    xor dx,dx
    mov cx,100
    div cx
    sub bx,ax
    shr ax,2
    add bx,ax
    inc bx
    mov si,1
.month:
    xor ax,ax
    mov al,[month]
    cmp si,ax
    jae .ready
    call month_days
    add bx,ax
    inc si
    jmp .month
.ready:
    mov ax,bx
    xor dx,dx
    mov cx,7
    div cx
    mov [weekday],dl
    ret

print_month:
    xor ax,ax
    mov al,[month]
    imul si,ax,3
    add si,names-3
    mov di,buffer
    movsw
    movsb
    mov al,' '
    stosb
    mov ax,[year]
    xor cx,cx
    mov bx,10
.convert:
    xor dx,dx
    div bx
    push dx
    inc cx
    test ax,ax
    jnz .convert
.number:
    pop ax
    add al,'0'
    stosb
    loop .number
    call line_out
    jne .done
    mov cx,week_len
    mov dx,week
    call stdout
    jne .done
    xor ax,ax
    mov al,[weekday]
    imul cx,ax,3
    mov di,buffer
    mov al,' '
    rep stosb
    xor ax,ax
    mov al,[month]
    mov si,ax
    call month_days
    mov bp,ax
    mov si,1
.day:
    mov ax,si
    mov bl,10
    div bl
    add ax,0x3030
    cmp al,'0'
    jne .digits
    mov al,' '
.digits:
    stosw
    inc byte [weekday]
    cmp byte [weekday],7
    jne .column
    mov byte [weekday],0
    call line_out
    jne .done
    mov di,buffer
    jmp .advance
.column:
    cmp si,bp
    je line_out
    mov al,' '
    stosb
.advance:
    inc si
    cmp bp,si
    jae .day
    xor ax,ax
.done:
    ret

line_out:
    mov al,10
    stosb
    mov dx,buffer
    mov cx,di
    sub cx,dx
stdout:
    mov bx,1
    jmp write
diagnostic:
    mov bx,2
write:
    mov ax,1
    push cx
    call far [0]
    pop cx
    cmp ax,cx
    ret

section .rodata align=1
names: db 'JanFebMarAprMayJunJulAugSepOctNovDec'
lengths: db 31,28,31,30,31,30,31,31,30,31,30,31
week: db 'Su Mo Tu We Th Fr Sa',10
week_len equ $-week
usage: db 'Usage: cal [year | month year]',10
usage_len equ $-usage
no_date: db 'cal: Cannot read the VM date.',10
no_date_len equ $-no_date

section .bss
year: resw 1
month: resb 1
last: resb 1
today: resb 1
leap: resb 1
weekday: resb 1
buffer: resb 21
