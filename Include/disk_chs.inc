; Common 80286 conversions for the INT 13h CHS interface.

%ifndef CUPID16_DISK_CHS
%define CUPID16_DISK_CHS

; Decode the BIOS geometry in CX and DH into the track and cylinder sizes
; and maximum cylinder at the three supplied word addresses. Jump to the
; fourth argument if the reported track size is zero. Changes AX, CX and DX.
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

; Convert the absolute sector in DX:AX to the CH, CL and DH used by INT 13h.
; The supplied words hold sectors per track, sectors per cylinder and the
; last BIOS cylinder. Jump to the fourth argument on an out-of-range sector.
; The calculation also overwrites AX, BX and DL.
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
