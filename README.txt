Cupid16

Cupid16 is a personal operating system for an emulated 80286 PC with
1 MiB of installed RAM. It starts on a desktop with your home folder
open. The idea is to have one place to write, work with files and make
programs, with the terminal close at hand.

PC/GEOS is the model for the desktop. Its shared controls and use of
disk-backed documents show how much a small machine can do. MS-DOS
guides the work on the PC and the planned DOS program support. Unix
informs the directory tree, and Bash informs the shell and its scripts.
Cupid16 is written in C89 and 16-bit x86 assembly and boots on its own.

The 286 and the memory budget shape how it works. The editor keeps
unchanged text on disk so you can work on a file larger than a 64 KiB
segment. You can pause an edit, use the terminal and return to the
same draft. If the VM resets, you can reopen the draft at its last
completed checkpoint.

Today you can browse and edit files, pipe commands together and write,
assemble and run small programs inside Cupid16. The longer-term plan
includes desktop office apps and a full-screen DOS session that returns
you to your work when you exit. The aim for the development tools is to
build Cupid16 itself and write a bootable disk from inside the guest.

Try Cupid16

In Files, browse with the keyboard or a COM1 serial mouse. Press F2
or click Terminal for a command prompt.

Try these commands on a new disk. The last one should show 1 7 44.

    cat < Welcome.txt > copy
    grep -F Cupid16 < copy | wc > counts
    cat counts

Type cal for the current month, or cal 2 2028 for February 2028.

At the prompt, type help programming to write and run your first program.
Read in the text console with Page Up and Page Down, then press Esc to
return to the prompt. Type help for other topics. You can also browse
/usr/share/doc in Files or read these guides on your host computer.

    docs/guest/getting-started.txt  Boot the disk in 86Box or QEMU and try it out.
    docs/guest/cupid-desk.txt       Browse, edit, save and recover documents.
    docs/guest/cupid-sh.txt         Use the terminal, pipelines and saved scripts.
    docs/guest/cupid-fs.txt         Find files, work with folders and check the disk.
    docs/guest/memory.txt           Read mem and free memory when a task needs it.
    docs/guest/boot.txt             Start in recovery, repair the disk or update it.
    docs/guest/programming.txt      Write and assemble programs inside Cupid16.
    docs/guest/native.txt           Use system calls and read the .c16 file format.
