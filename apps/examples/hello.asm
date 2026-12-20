; @file Print a message and send a number back to the shell.
mov ax, 1
mov bx, 1
mov cx, 15
mov dx, message
call far [0]
mov ax, 7
retf
message: db "Hello, Cupid16", 10
