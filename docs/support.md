# Hardware and compatibility status

## Hardware

| Area | Status | Evidence or next check |
| --- | --- | --- |
| Intel 80286 instruction selection | Partially verified | NASM uses `cpu 286` and GCC-IA16 uses `-march=i286`. Both configurations run in QEMU. |
| QEMU PC, floppy, BIOS text output and keyboard | Verified | Debug and release boots, edited keyboard commands, and a visible checksum failure pass automated tests. |
| 8253/8254 timer and 8259 IRQ0 path | Partially verified | QEMU shows an advancing counter through the BIOS interrupt chain. Native PIC and PIT initialization are pending. |
| Conventional memory | Partially verified | The console reports the BIOS value and free paragraphs. Target tests cover fixed allocation, fragmentation, reclamation, and ownership. Real-hardware and 640 KiB operating targets remain open. |
| COM1 UART | Partially verified | The emulated port accepts commands and sends console output. Physical UARTs remain to be tested. |
| AT-compatible 80286 hardware | Not started | Validate floppy boot and console on 86Box with an 80286 configuration, then on physical hardware when available. |
| DMA, RTC, native floppy, IDE, parallel, mice, speaker, RAM disk | Not started | The initial loader reads through the BIOS. |
| Planar VGA and indexed VGA | Not started | The boot console currently uses BIOS text mode. |
| Protected mode, 80287, extended memory | Not started | Test memory protection and coprocessor fallback as separate functions. |
| Sound Blaster, OPL, and NE2000 | Not started | Validate these after driver and buffer ownership interfaces are in place. |

## Software and disk formats

| Area | Status | Evidence or next check |
| --- | --- | --- |
| Raw 1.44 MB floppy layout | Verified | QEMU covers deterministic packing, multi-track reads, and payload corruption. |
| MBR, MINIX, FAT12 and FAT16 | Not started | Test fixtures, format limits, malformed metadata, and persistence across reboot. |
| a.out, split I/D, far text, relocations, compression | Not started | Verify header layouts and run independent unmodified binaries. |
| Kernel C startup and runtime | Partially verified | The real-mode boot initializes BSS, calls freestanding GCC-IA16 code, and exercises a near `memcpy` while shifting allocator entries. |
| Syscall ABI and application libc | Not started | Verify numbers, registers, layouts, errors, startup, and process semantics. |
| Processes, descriptors, signals, pipes, terminal sessions | Not started | Add scheduler and VFS integration tests as these interfaces land. |
| Graphical toolkit, desktop, apps, networking, packages and game port | Not started | Each phase has its own acceptance criteria in the [roadmap](roadmap.md). |
