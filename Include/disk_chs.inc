; Common 80286 conversions for the INT 13h CHS interface.

%ifndef CUPID16_DISK_CHS
%define CUPID16_DISK_CHS

; Decode INT 13h geometry from CX and DH. Store sectors per track,
; sectors per cylinder and the highest cylinder at the first three word
; addresses. Jump to the fourth argument if the track size is zero.
; AX, CX, DX and flags change.
%macro record_disk_geometry 4
    mov ax, cx
    xchg al, ah
    shr ah, 6
    mov [%3], ax
    and cx, 63
    jz %4
    mov [%1], cx
    xor ax, ax
    mov al, dh
    inc ax
    mul cx
    mov [%2], ax
%endmacro

; Convert the zero-based disk LBA in DX:AX to the INT 13h coordinates.
; CH and the high bits of CL hold the cylinder, DH holds the head, and the
; low bits of CL hold the one-based sector. The first three word addresses
; supply sectors per track, sectors per cylinder and the highest cylinder.
; Jump to the fourth argument if the LBA is out of range. AX, BX, DL and flags
; change.
%macro hard_disk_chs 4
    cmp dx, [%2]
    jae %4
    div word [%2]
    cmp ax, [%3]
    ja %4
    mov bx, ax
    mov ax, dx
    xor dx, dx
    div word [%1]
    mov dh, al
    mov cl, dl
    inc cl
    mov ch, bl
    ror bh, 1
    ror bh, 1
    or cl, bh
%endmacro

%endif
