# Cupid16

Cupid16 is a standalone 16-bit operating system project for Intel 80286 PCs. The current build boots from a floppy image into a real-mode diagnostic console. Run `help` to list commands, `memory` to see conventional memory reported by the BIOS, `arena` to inspect the paragraph allocator, or `ticks` to read the IRQ0 counter.

Build with GNU Make, NASM, GCC-IA16, and Python 3. See the [toolchain setup](docs/build.md) for the pinned compiler and linker. Add QEMU to run the image and regression tests.

```sh
make
make run
make test
```

The image is `out/release/cupid16.img`. Use `make debug` to build an image with a boot drive diagnostic, `memtest` for the paragraph allocator, and `schedtest` for the kernel scheduler.

Use `make run-system` to attach the writable root floppy. Enter `runw /bin/sh` at the Cupid16 prompt to start the native shell.

- [Build and test instructions](docs/build.md)
- [Architecture](docs/architecture.md)
- [Hardware and compatibility status](docs/support.md)
- [Roadmap](docs/roadmap.md)
