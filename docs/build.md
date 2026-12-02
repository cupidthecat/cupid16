# Build and test Cupid16

Use GNU Make 4.3 or later, NASM 2.16 or later, Python 3.9 or later, GCC-IA16, and IA16 binutils. Add QEMU with `qemu-system-i386` on your path for the automated tests and interactive session.

The test target also uses a host C compiler. Set `HOST_CC=gcc` if your compiler is installed as `gcc` rather than `cc`.

The CI toolchain uses pinned Ubuntu 24.04 x86-64 packages. The same setup works on Ubuntu 24.04 or later, including WSL. Run these commands from the repository.

```sh
sudo apt install curl make gcc nasm python3 python3-venv qemu-system-x86 libgmp10 libmpc3 libmpfr6 dosfstools mtools
toolchain="$HOME/cupid16-ia16"
sh Tools/install-ia16.sh "$toolchain"
export PATH="$toolchain/usr/bin:$PATH"
export LD_LIBRARY_PATH="$toolchain/usr/x86_64-linux-gnu/ia16-elf/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
python3 -m venv out/test-env
out/test-env/bin/pip install -r Tests/requirements.txt
make -j2 test PYTHON=out/test-env/bin/python
```

The installer verifies both archives and extracts them into the specified directory. The kernel links its own code and uses the compiler in freestanding mode. Set `CC16`, `LD16`, and `OBJCOPY16` to use an existing installation.

Run `memtest` from the debug console while the arena is empty. It checks handle ownership, nested locks, relocation around pinned blocks, and the contents of a full 64 KiB segment after an overlapping move.

| Command | Result |
| --- | --- |
| `make`, `make image`, `make release` | Build `out/release/cupid16.img`. |
| `make debug` | Build `out/debug/cupid16.img` with the boot drive diagnostic, `memtest`, and `schedtest`. |
| `make sdk` | Package the native console SDK as `out/sdk/cupid16-sdk.zip` and build its startup object and library. |
| `make apps` | Build the native `cat`, `date`, `ln`, `ls`, `mkdir`, `mv`, `rm`, `rmdir`, `sh`, and `touch` executables in `out/apps`. |
| `make -j2 test` | Build both configurations and boot the regression images in QEMU. |
| `make run` | Boot the diagnostic floppy in QEMU with COM1 connected to the host terminal. |
| `make system` | Build the bootable MINIX system floppy and the two-drive images. |
| `make run-system` | Boot the native shell from a writable copy of the system floppy. |
| `make hard-disk` | Build a bootable raw hard disk image with a MINIX partition. |
| `make run-hard-disk` | Start the shell from a persistent copy of the hard disk image. |

Generate a read-only data floppy for the console and attach it as drive B.

```sh
python3 Tests/minix_image.py out/minix.img
make run DATA_FLOPPY=out/minix.img
```

At the console, `ls` lists the root directory, `ls /etc` lists a subdirectory, and `cat /etc/welcome` reads a file. Use MINIX V1 volumes with 30-byte names and 1 KiB zones.

To write to a data image in QEMU, use `make run DATA_FLOPPY=out/minix.img DATA_FLOPPY_WRITE=1`. At the console, `append /etc/notes hello` creates the file or adds a line to it. To create an empty file, omit the text. Appends can grow files past the first seven blocks. If the volume needs a filesystem check, the console reports that before writing.

Use `mount` to start a read-only session. `open /etc/welcome` prints a descriptor. For descriptor zero, `read 0 7` prints seven raw bytes, and `seek 0 -7 end` moves seven bytes back from the end of the file. The seek origin can be `set`, `cur`, or `end`. Each read takes up to 512 bytes. Close the descriptors and run `umount` before swapping the data floppy or using `append`. The console has eight descriptor slots.

Use `run /program [arguments]` to launch a supported 16-bit a.out file with read-only access to the data floppy. Use `runw /program [arguments]` to permit writes on a writable drive B. Run `umount` first if the monitor has a volume mounted. The console splits arguments on spaces, allows seven arguments after the path, and prints the program's exit status. To try the regression program, run these commands and enter `run /hello Cupid16` in the guest.

```sh
make out/host/app.aout
python3 Tests/minix_image.py --app out/host/app.aout out/minix-app.img
make run DATA_FLOPPY=out/minix-app.img
```

Programs can open regular files and use `read`, `write`, `lseek`, and `close`. The volume root is the initial working directory. Programs start with descriptors 0 through 2 reserved for standard streams and can open eight files or directories. Standard output and error go to the console until the program redirects them.

Run `date` in the native shell to print the hardware clock in UTC. Set the AT clock to UTC in firmware. Native programs can read it with `gettimeofday` or `time`, and use `gmtime` to split a timestamp into calendar fields. The RTC supplies whole seconds. The signed seconds field in `gettimeofday` reaches its limit on January 19, 2038 at 03:14:07 UTC.

### Mount an external volume

In the native shell, create a mount point and attach an external filesystem.

```sh
mkdir /mnt/data
mount -r hd1:1 /mnt/data
ls /mnt/data
umount /mnt/data
```

Use `fd1` for a 1.44 MiB diskette in drive B or `hd0:N` or `hd1:N` for a primary partition. The boot and root drives are reserved. MINIX V1 volumes with 30-byte names support read-write access by default. Use `-r` to mount them read-only. FAT12, FAT16 and FAT32 all require `-r`. Files can browse the same mount path.

The mount hides the original contents of its directory until it is unmounted. Leave any working directory on the volume and close its open files and nested mounts before running `umount`. You can also unmount by device name, such as `umount fd1`. MINIX commits changes synchronously. Rename and hard links require both paths to be on one volume.

Diskette mounts require a working BIOS media-change signal. On an AMI AT BIOS, unmount the diskette before swapping it. Removing it while mounted makes the old mount inaccessible, including cached files. Unmount the old volume before mounting its replacement. Stock SeaBIOS supports mounting external MINIX hard-disk partitions.

## Compare full builds

Run `make -j2 distribution` to build the diagnostic, console and desktop images for debug and release, the shared root volume, native programs and the SDK. Each configuration has a `manifest.json` under `out/debug` or `out/release`. File names are relative to `out`. Each entry records the byte length and SHA-256 digest.

The linker writes a map beside each kernel and installed program ELF. Each configuration's `segments.txt` lists the ELF program headers. For a LOAD segment, `FileSiz` counts bytes in the executable and `MemSiz` includes zero-filled storage. The loader reserves application stack and heap space separately. Set `READELF16` to use another compatible readelf executable.

With the build tools on your path, run `python3 Tests/reproducible.py` to build the committed revision in two temporary directories with two and four make jobs. The test verifies both sets of manifests, compares the files byte for byte, and checks which objects recompile after two component headers change. Pass a Git revision to compare another version that supports the distribution target. CI also builds an application outside the source tree using the extracted SDK and runs it in both guests.

## Check the instruction set

With the test environment above, `make audit PYTHON=out/test-env/bin/python` runs the instruction checks without starting an emulator.

The audit decodes executable ELF sections in both kernels and the SDK, the text in each packed native program, and the installed instruction ranges in the floppy, MBR and partition loaders. A failure names the input and gives the offset and instruction bytes. Boot and device tests still run separately from the decoder in `make test`.

## Build and run a C program

Run `make sdk`, extract `out/sdk/cupid16-sdk.zip`, then run `make -C examples/hello` from the extracted `cupid16-sdk` directory. The kit includes the public headers, startup object, libc, linker script, image packer and a template Makefile. Its README covers building an application outside the source tree and generating the offline API reference.

Compile for an 80286 using the small memory model and near cdecl calls. The SDK supplies `open`, `read`, `write`, `lseek`, `close`, `sync`, `exit`, `_exit`, and `errno`. `main` receives arguments and an empty environment from a monitor launch.

On a writable mount, `open` accepts `O_WRONLY` or `O_RDWR` with `O_CREAT`, `O_EXCL`, `O_TRUNC`, and `O_APPEND`. Pass a mode argument with `O_CREAT`. Writes after a seek can overwrite a range or extend the file through a zero-filled gap. Append mode takes the current length on each write, including writes through inherited or duplicated descriptors. The driver completes floppy writes synchronously. An overwrite may need free zones for replacement blocks before it can release the old ones.

Use `malloc`, `calloc`, `realloc`, and `free` for dynamic memory in the program's data segment. A standard SDK build reserves about 4 KiB for the heap. `free` makes memory available for reuse in the same program, and exit reclaims the entire segment. Programs that manage their own heap can call `brk` and `sbrk` directly. Keep the break under one allocator's control while its allocations are live.

Use `execve(path, argv, envp)` to replace the current program with another split-I/D executable. `execv(path, argv)` carries forward the current environment. Both calls keep the working directory and the positions of inherited descriptors. To release a descriptor when the new image starts, use `fcntl(fd, F_SETFD, FD_CLOEXEC)`. A failed exec keeps every descriptor open and returns `-1` with `errno` set.

Use `chdir` and `getcwd` to change and read the working directory. Children inherit that directory when forked. Pass a buffer of `CUPID16_PATH_MAX + 1` bytes to hold the longest path, including its terminator. For directory traversal, use `opendir`, `readdir`, and `closedir` from `<dirent.h>`. Set `errno` to zero before reading if you need to distinguish end of directory from an error. Native streams return up to 30 bytes per name.

On a writable volume, use `mkdir(path, mode)` from `<sys/stat.h>` and `rmdir(path)` from `<unistd.h>`. Removal requires an empty directory and fails with `EBUSY` while any foreground process has the directory open or uses it as its working directory.

Use `link(source, destination)` from `<unistd.h>` to add a name for an existing file on the same volume. The two names share the same data and metadata. The call follows symbolic links in the source path and requires an unused name at the destination.

Use `symlink(target, path)` to store a symbolic link, even if the target is absent. Relative targets start in the directory containing the link. `stat` follows the final link and `lstat` inspects it directly. `readlink` returns the target bytes without adding a NUL terminator.

Use `rename(source, destination)` from `<stdio.h>` to move a name on the same volume. A compatible destination can be replaced. An empty destination directory can be replaced as long as no process has it open or uses it as a working directory. Existing descriptors for replaced files keep their original inode.

Use `rename_noreplace(source, destination)` to require an unused destination. It returns `-1` with `errno` set to `EEXIST` if another entry already has that name. The filesystem checks the name as part of the move.

Use `unlink(path)` from `<unistd.h>` to remove a file name. Open descriptors remain usable until they close, and the filesystem reclaims storage after the last name and open description are gone.

Use `touch path` to create an empty file or update an existing timestamp. `touch -c path` skips a missing name. `touch -r reference path` copies the reference timestamp. Programs can call `utime` from `<utime.h>`. A null timestamp pointer requests the current UTC time. MINIX V1 stores the modification time for all three fields returned by stat.

Use `stat`, `lstat`, or `fstat` from `<sys/stat.h>` to read file metadata. `fstat` reports the current size through any open descriptor for the file. MINIX V1 provides one on-disk timestamp, which Cupid16 returns in the three time fields. `lstat` can report a link stored on disk.

Use `fork` to start a child, then use `waitpid` from `<sys/wait.h>` to collect its exit status. The child receives its own copy of writable memory and inherits open descriptors with shared file positions. The foreground group has four process slots, including the original program and any unreaped children. `getpid` and `getppid` return the current and parent IDs.

Use `pipe` to create read and write descriptors, and `dup2` to connect an endpoint to standard input or output before `execve`. Close unused copies in the parent and child. EOF reaches the reader after the last writer closes and the buffer drains. The foreground group can hold four pipes at once. Writes of up to 80 bytes enter the pipe together. A write with no readers returns `EPIPE` when it has transferred no bytes.

Build the native programs and put them under `/bin` on a data floppy. Enter `run /bin/cat /etc/welcome` in the guest. Give `cat` file paths, or omit them to read from standard input. A `-` operand reads from standard input at that point in the argument list.

```sh
make apps PYTHON=python3
python3 Tests/minix_image.py --cat out/apps/cat --ls out/apps/ls --sh out/apps/sh \
  --mkdir out/apps/mkdir --rmdir out/apps/rmdir out/native.img
make run PYTHON=python3 DATA_FLOPPY=out/native.img
```

For terminal input, press Enter to submit a line and use Backspace or Delete to erase the last character. Press Ctrl+D to submit pending text without a newline, or press it on an empty line to end input. Each line holds up to 127 input bytes plus its newline. COM1 accepts CR, LF, or CRLF.

## Boot from a hard disk

`make hard-disk` builds `out/release/hard-disk.img`, a raw disk of about 20 MiB with an active 16 MiB MINIX primary partition. `make out/debug/hard-disk.img` builds the debug image. `make run-hard-disk` boots a copy at `out/system/hard-disk-session.img` and reuses that copy on later runs. Enter `exit` in the shell to open the recovery monitor.

For another emulator, attach the image as the first BIOS hard disk. Configure 615 cylinders, four heads and 17 sectors per track for the supplied image. The loader uses the geometry reported by the BIOS and requires the active MINIX primary partition to fit within 65,535 sectors.

## Use the native shell

Build the bootable MINIX floppy with `make system`. The image at `out/release/system.img` contains the bootloader, `/boot/kernel`, the native programs in `/bin`, and `/etc/motd`. `make out/debug/system.img` builds the debug version.

`make run-system` boots the writable copy at `out/system/boot-session.img` and starts the shell. Subsequent launches reuse that copy. The recovery monitor opens when the shell exits or fails to start. Enter `runw /bin/sh` there to start a new shell on the same floppy.

For the two-drive setup, use `make run-system-legacy` and enter `runw /bin/sh` at the monitor. This target still uses `out/system/session.img` and can open an existing session created before the system floppy was introduced. To start either setup from its current base image, move that setup's copy aside before launching QEMU.

The bootable floppy and hard disk read `/etc/boot.conf` and use its single line to select a startup session.

| Setting | Session |
| --- | --- |
| `mode=console` | Start the writable native shell. Cupid16 also uses this mode when the file is missing. |
| `mode=desktop` | Open the VGA desktop. Escape or a desktop launch failure starts the native shell. |
| `mode=safe` | Start a text shell with a read-only system volume. Native graphics and external disk writes are disabled during this shell session. |
| `mode=recovery` | Open the kernel monitor. An unreadable or invalid configuration also opens the monitor with a diagnostic. |

Build desktop-first images with `make desktop-system`. This creates `out/release/desktop-system.img` and `out/release/desktop-hard-disk.img`. They use the same floppy and IDE geometry as the console images.

From a writable shell, run `echo mode=desktop > /etc/boot.conf` and `reboot` to start in the desktop. Use `mode=safe` in the same command to select safe mode.

Hold either Shift key while Cupid16 loads to reach the recovery monitor directly. From the monitor, enter `runw /bin/sh`, then run `echo mode=console > /etc/boot.conf` to restore the automatic shell at the next boot.

To pack files and programs into another root image, pass each host file and absolute guest path to the image builder.

```sh
python3 Tools/build_minix.py --file Installed/etc/motd /etc/motd \
  --program out/apps/sh /bin/sh out/custom-root.img
```

Enter `run /bin/sh` at the monitor to start an interactive shell. Enter `run /bin/sh /etc/demo` to run the script included on the sample floppy. From within the shell, `sh -c 'echo hello | cat'` runs an inline command, and `echo 'echo hello' | sh -s` supplies a command on standard input.

Type `help` for the shell's built-in commands. Use `ls /bin` to see the programs installed on the system volume.

Use `;`, `&&`, and `||` to combine commands on a line. The shell supports simple assignments, `export`, `unset`, single and double quotes, backslash escapes, `$name`, `${name}`, `$?`, `$$`, and positional arguments `$0` through `$9`. A bare command is looked up in `PATH`, which defaults to `/bin`. Use `exit` to return to the monitor, optionally passing a status from 0 to 255.

Use `cd /etc` to change the working directory, `pwd` to print it, and `ls` to list entries in disk order. `ls -a` includes dot entries and hidden names, and `ls -d` prints directory operands. Relative paths work in arguments, scripts, redirects, and `PATH` entries. `cd` by itself uses `HOME` and `cd -` returns to `OLDPWD`. The shell updates `PWD` and `OLDPWD` after changing directories.

In a shell launched with `runw`, use `mkdir -p work/cache` to create missing directories and `mkdir -m 0750 work/private` to set a directory's access mode. `rmdir work/cache` removes an empty directory. With `-p`, it also removes its named parents as long as they are empty. Use `rm work/note` to remove a file. `rm -f` ignores missing operands, and `rm -- -note` treats a leading dash as part of the name. Use `ln work/note work/keep` to give a file another name, or `ln work/note work/log backup/` to add both names in an existing directory. Use `ln -s target alias` to create a symbolic link. Use `mv work/note work/new-name` to rename a file or `mv work/note work/log backup/` to move both into an existing directory.

Use `<` to read from a file and `|` to connect up to three commands, subject to the available process slots. A pipeline returns the status of its last command. Start with `make run DATA_FLOPPY=out/native.img DATA_FLOPPY_WRITE=1` and enter `runw /bin/sh` to use `>` and `>>`. For example, `cat /etc/welcome > /etc/notes` creates or replaces the destination and `echo done >> /etc/notes` adds a line. Redirections on the same command run in the order they appear.

The parser handles one line at a time. Field splitting, globbing, command substitution, control structures, and job control are pending.

## Reboot or shut down

Enter `reboot` or `shutdown` in the native shell or recovery monitor. Each command closes the active files and releases the boot volume. `shutdown` requests BIOS power-off. If the machine uses a manual power switch, wait for the halt message before turning it off.

Run shell power commands as standalone commands in the foreground session. If another process is still running, the shell reports that the request is busy.

## Link another C program

For a separate program with `main` in `app.c`, compile and link as follows. `Build/app.ld` places code and near data in separate segments. The packer uses the linked segment sizes to write the a.out header and omits zero-filled BSS from the executable.

```sh
make sdk PYTHON=python3
ia16-elf-gcc -march=i286 -mcmodel=small -mcdecl -std=c11 -Os -ffreestanding \
  -fno-pic -fno-stack-protector -I LibC/include -c app.c -o app.o
ia16-elf-ld -m elf_i386 -z noexecstack -T Build/app.ld \
  -o app.elf out/sdk/crt0.o app.o out/sdk/libc.a
python3 Tools/build_aout.py app.elf app
```

The build accepts `AR16` to select the archive command.

## Images and regression tests

Each configuration produces a raw 1.44 MB image, flat kernel binary, ELF symbols, linker map, and NASM listing. Make tracks assembly and C includes and rebuilds dependent outputs. The image builder pads unused sectors with zeroes and writes the final image after validating the boot sector. The inputs contain no build timestamps.

In QEMU, type commands in the guest window or through COM1. For a serial connection use 9600 baud, eight data bits, no parity, and one stop bit. Send carriage return to submit a command.

The regression test checks image packing, reads across floppy heads and cylinders, keyboard editing, serial input, BIOS memory reporting, advancing IRQ0 interrupts, and the error displayed for a damaged kernel. The debug suite exercises allocation and fragmentation, register preservation across preemption, timed sleep, and reuse of exited task slots. NASM and GCC-IA16 target the 80286. QEMU runs the automated suite. See the [hardware matrix](support.md) for target hardware evidence.
