# Build and test Cupid16

Use GNU Make 4, NASM 2.16 or later, and Python 3.9 or later. Add QEMU with `qemu-system-i386` on your path for the automated tests and interactive session. Ubuntu hosts can install the tools with `apt install make nasm python3 qemu-system-x86`. On Windows, the same targets work with GNU Make and native executables. Set `PYTHON=python3` if that is the name of your Python command.

| Command | Result |
| --- | --- |
| `make`, `make image`, `make release` | Build `out/release/cupid16.img`. |
| `make debug` | Build `out/debug/cupid16.img` and print the BIOS boot drive at startup. |
| `make -j2 test` | Build both configurations and boot the regression images in QEMU. |
| `make run` | Boot the release image in QEMU with COM1 connected to the host terminal. |

Each configuration produces a raw 1.44 MB image, flat kernel binary, and NASM listing. Make tracks NASM includes and rebuilds dependent outputs. The image builder pads unused sectors with zeroes and writes the final image after validating the boot sector. The inputs contain no build timestamps.

In QEMU, type commands in the guest window or through COM1. For a serial connection use 9600 baud, eight data bits, no parity, and one stop bit. Send carriage return to submit a command.

The regression test checks the boot signature, deterministic image packing, reads across floppy heads and cylinders, keyboard editing, serial input, BIOS memory reporting, advancing IRQ0 interrupts, unknown commands, and the error displayed for a damaged kernel. NASM assembles the guest with `cpu 286`. QEMU tests behavior on its emulated PC and serves as the CI test runner. See the [hardware matrix](support.md) for 80286 evidence.
