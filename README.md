# Cupid16

Cupid16 is a standalone 16-bit operating system project for Intel 80286 PCs. The current build boots from a floppy image into a real-mode diagnostic console. Run `help` to list commands, `memory` to see conventional memory reported by the BIOS, and `ticks` to read the IRQ0 counter.

Build with GNU Make, NASM, and Python 3. Add QEMU to run the image and regression tests.

```sh
make
make run
make test
```

The image is `out/release/cupid16.img`. Use `make debug` to build an image with an additional boot diagnostic.

- [Build and test instructions](docs/build.md)
- [Architecture](docs/architecture.md)
- [Hardware and compatibility status](docs/support.md)
- [Roadmap](docs/roadmap.md)
