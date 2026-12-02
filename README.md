# Cupid16

Cupid16 is a standalone 16-bit operating system project for Intel 80286 PCs. The system floppy and hard disk images start the native shell with a writable root filesystem. The diagnostic floppy opens a monitor with commands for inspecting conventional memory, the paragraph allocator, and IRQ0.

Build with GNU Make, NASM, GCC-IA16, and Python 3. See the [toolchain setup](docs/build.md) for the pinned compiler and linker. Add QEMU to run the image and regression tests.

```sh
make system
make run-system
make test
```

The diagnostic image is `out/release/cupid16.img`. Use `make debug` to build an image with a boot drive diagnostic, `memtest` for the paragraph allocator, and `schedtest` for the kernel scheduler.

The system image is `out/release/system.img`. `make run-system` boots a persistent copy. Enter `exit` to reach the recovery monitor or `runw /bin/sh` from the monitor to start another shell.

Run `desktop` from the shell to open the VGA file browser and clock. Use a PC keyboard or the emulator's keyboard input. [Desktop controls](docs/desktop.md).

Use `make run-hard-disk` to boot the shell from a writable hard disk image. `make hard-disk` builds the base image at `out/release/hard-disk.img`.

Use `fat ls fd1` to list a FAT12 diskette in drive B, or `fat ls hd1:1` to list a FAT16 or FAT32 partition on the second hard disk. `fat get` copies files to MINIX by their long names or short aliases. `fat put` creates files with short or long names on writable FAT12, FAT16 and FAT32 media. See the [FAT data exchange guide](docs/fat.md) for commands and hardware requirements.

- [Build and test instructions](docs/build.md)
- [Console SDK](SDK/README.md)
- [Architecture](docs/architecture.md)
- [Hardware and compatibility status](docs/support.md)
- [Roadmap](docs/roadmap.md)
