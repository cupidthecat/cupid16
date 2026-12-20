Cupid16

Cupid16 is a 16-bit operating system for an emulated 286 PC. It opens
in Files, where you can use the keyboard or a COM1 serial mouse to
browse folders. Press F2 or click Terminal for a command prompt.
The VM runs with 1 MiB of installed RAM.

Try these commands on a new disk. The last one should show 1 7 44.

    cat < Welcome.txt > copy
    grep -F Cupid16 < copy | wc > counts
    cat counts

At the prompt, type help programming to write and run your first program.
Read in the text console with Page Up and Page Down, then press Esc to
return to the prompt. Type help
for other topics. You can also browse /usr/share/doc in Files or read
these guides in a text editor on your host computer.

    docs/getting-started.txt  Boot the disk in 86Box or QEMU and try it out.
    docs/cupid-desk.txt       Browse, edit, save and recover documents.
    docs/cupid-sh.txt         Use the terminal, pipelines and saved scripts.
    docs/cupid-fs.txt         Find files, work with folders and check the disk.
    docs/memory.txt           Read mem and free memory when a task needs it.
    docs/boot.txt             Start in recovery, repair the disk or update it.
    docs/programming.txt      Write and assemble programs inside Cupid16.
    docs/native.txt           Use system calls and read the .c16 file format.
