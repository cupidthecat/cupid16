; The diagnostic console accepts commands from the BIOS keyboard and COM1.

%define LINE_CAPACITY 79

; Read and dispatch console commands with DS addressing kernel data.
monitor:
    mov si, prompt
    call console_print
    xor bx, bx
.read:
    call console_getc
    cmp al, 10
    je .submit
    cmp al, 8
    je .erase
    cmp al, 127
    je .erase
    cmp al, ' '
    jb .read
    cmp al, '~'
    ja .read
    cmp bx, LINE_CAPACITY
    jae .read
    mov [line + bx], al
    inc bx
    call console_putc
    jmp .read
.erase:
    test bx, bx
    jz .read
    dec bx
    mov si, erase_character
    call console_print
    jmp .read
.submit:
    mov byte [line + bx], 0
    call console_newline
    test bx, bx
    jz monitor

    mov bx, commands
.dispatch:
    mov si, [bx]
    test si, si
    jz .unknown
    mov di, line
.compare:
    lodsb
    test al, al
    jz .name_end
    cmp al, [di]
    jne .next
    inc di
    jmp .compare
.name_end:
    cmp byte [di], 0
    je .invoke
    cmp bx, path_commands
    jb .next
    cmp byte [di], ' '
    jne .next
.skip_spaces:
    inc di
    cmp byte [di], ' '
    je .skip_spaces
.invoke:
    call word [bx + 2]
    jmp monitor
.next:
    add bx, 4
    jmp .dispatch
.unknown:
    mov si, unknown_command
    call console_print
    jmp monitor

show_help:
    mov si, help_text
    jmp console_print

show_memory:
    mov si, memory_text
    call console_print
    mov ax, [conventional_kib]
    call console_decimal
    mov si, kib_text
    jmp console_print

show_ticks:
    mov si, ticks_text
    call console_print
    call timer_read
    push ax
    mov ax, dx
    call console_hex_word
    pop ax
    call console_hex_word
    jmp console_newline

show_arena:
    mov si, arena_text
    call console_print
    push word kernel_arena
    call arena_available
    add sp, 2
    call console_decimal
    mov si, arena_gap_text
    call console_print
    push word kernel_arena
    call arena_largest
    add sp, 2
    call console_decimal
    jmp console_newline

%if DEBUG_BUILD
; Print bytes still marked beneath the foreground stack's deepest use.
show_stack:
    push es
    push ds
    pop es
    mov di, __stack_bottom
    mov cx, __stack_words
    mov ax, STACK_PATTERN
    cld
    repe scasw
    pop es
    mov ax, di
    sub ax, __stack_bottom + 2
    push ax
    mov si, stack_text
    call console_print
    pop ax
    call console_decimal
    jmp console_newline

show_arena_test:
    call arena_test
    test ax, ax
    jz .passed
    mov si, arena_test_error
    call console_print
    call console_decimal
    jmp console_newline
.passed:
    mov si, arena_test_pass
    jmp console_print

show_task_test:
    call task_test
    test ax, ax
    jz .passed
    mov si, task_test_error
    call console_print
    call console_decimal
    jmp console_newline
.passed:
    mov si, task_test_pass
    jmp console_print
%endif

section .rodata
commands:
    dw help_command, show_help
    dw memory_command, show_memory
    dw ticks_command, show_ticks
    dw arena_command, show_arena
    dw clear_command, screen_clear
    dw mount_command, mount_files
    dw unmount_command, unmount_files
    dw reboot_command, power_reboot
    dw shutdown_command, power_shutdown
%if DEBUG_BUILD
    dw arena_test_command, show_arena_test
    dw task_test_command, show_task_test
    dw stack_command, show_stack
%endif
path_commands:
    dw list_command, show_files
    dw file_command, show_file
    dw append_command, append_file
    dw open_command, open_file
    dw read_command, read_file
    dw seek_command, seek_file
    dw close_command, close_file
    dw run_command, run_file
    dw run_writable_command, run_writable_file
    dw 0

help_command: db "help", 0
memory_command: db "memory", 0
ticks_command: db "ticks", 0
arena_command: db "arena", 0
clear_command: db "clear", 0
list_command: db "ls", 0
file_command: db "cat", 0
append_command: db "append", 0
mount_command: db "mount", 0
unmount_command: db "umount", 0
reboot_command: db "reboot", 0
shutdown_command: db "shutdown", 0
open_command: db "open", 0
read_command: db "read", 0
seek_command: db "seek", 0
close_command: db "close", 0
run_command: db "run", 0
run_writable_command: db "runw", 0
prompt: db "cupid16> ", 0
help_text: db "help    List commands", 13, 10
           db "memory  Show BIOS conventional memory", 13, 10
           db "ticks   Show timer interrupts since startup", 13, 10
           db "arena   Show free and contiguous paragraphs", 13, 10
           db "clear   Clear the PC display", 13, 10
           db "ls      List a directory on the selected volume", 13, 10
           db "cat     Read a file on the selected volume", 13, 10
           db "append  Create a file or append a line on the selected volume", 13, 10
           db "mount   Open the selected volume for read-only access", 13, 10
           db "umount  Release the mounted volume", 13, 10
           db "reboot Restart the computer", 13, 10
           db "shutdown Stop the computer", 13, 10
           db "open    Open a file and get a descriptor", 13, 10
           db "read    Read bytes from a descriptor", 13, 10
           db "seek    Set a descriptor position", 13, 10
           db "close   Release a descriptor", 13, 10
           db "run     Run an a.out program from the selected volume", 13, 10
           db "runw    Run a program with writable volume access", 13, 10
%if DEBUG_BUILD
           db "memtest Run the paragraph allocator tests", 13, 10
           db "schedtest Run the scheduler tests", 13, 10
           db "stack   Show untouched kernel stack bytes", 13, 10
%endif
           db 0
unknown_command: db "Unknown command. Type help for commands.", 13, 10, 0
memory_text: db "Conventional memory: ", 0
kib_text: db " KiB", 13, 10, 0
ticks_text: db "Timer interrupts: 0x", 0
arena_text: db "Free paragraphs: ", 0
arena_gap_text: db ", largest gap: ", 0
%if DEBUG_BUILD
stack_command: db "stack", 0
stack_text: db "Untouched kernel stack bytes: ", 0
arena_test_command: db "memtest", 0
arena_test_error: db "Arena test failed at check ", 0
arena_test_pass: db "Arena tests passed.", 13, 10, 0
task_test_command: db "schedtest", 0
task_test_error: db "Scheduler test failed at check ", 0
task_test_pass: db "Scheduler tests passed.", 13, 10, 0
%endif
erase_character: db 8, ' ', 8, 0

section .bss
line: resb LINE_CAPACITY + 1

section .text
