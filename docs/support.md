# Hardware and compatibility status

## Hardware

| Area | Status | Evidence or next check |
| --- | --- | --- |
| Intel 80286 instruction selection | Partially verified | `make audit` decodes the BIOS loaders, both kernels, the SDK and native programs. It rejects later CPU instructions, 32-bit prefixes and FPU instructions in the baseline build. Runtime coverage on the target CPU depends on the hardware tests below. |
| QEMU PC, floppy, BIOS text output and keyboard | Verified | Debug and release boots, edited keyboard commands, and a visible checksum failure pass automated tests. |
| AT real-time clock | Partially verified | The 6 MHz 80286 in 86Box read advancing UTC timestamps from the debug hard disk shell. QEMU checks leap day on both boot media. Host tests cover binary and BCD registers, 12-hour and 24-hour modes, and invalid readings. |
| 8253/8254 timer and 8259 IRQ0 path | Partially verified | QEMU shows an advancing counter through the BIOS interrupt chain. Native PIC and PIT initialization are pending. |
| Conventional memory | Partially verified | The console boots with 640 KiB in 86Box and reports the BIOS value and free paragraphs. The complete console operating environment still needs validation at that memory size. |
| COM1 UART | Partially verified | The emulated port accepts commands and sends console output. Physical UARTs remain to be tested. |
| AT-compatible 80286 in 86Box | Verified for the diagnostic, system floppy and hard disk boots | See the configuration below. |
| Physical AT-compatible 80286 | Not started | Repeat the boot and console checks on physical hardware when available. |
| DMA, native floppy, IDE, parallel, mice, speaker, RAM disk | Not started | The initial loader reads through the BIOS. |
| Planar VGA and indexed VGA | Not started | The boot console currently uses BIOS text mode. |
| Protected mode, 80287, extended memory | Not started | Test memory protection and coprocessor fallback as separate functions. |
| Sound Blaster, OPL, and NE2000 | Not started | Validate these after driver and buffer ownership interfaces are in place. |

### 86Box boot configuration

The debug floppy booted in 86Box 6.0 build 9001 with the `ibmatami` machine and AMI BIOS dated 1989-04-30. The machine used a 6 MHz 80286, 640 KiB base memory, an ISA VGA card, and one 1.44 MB drive. No hard disk, coprocessor, or extended memory was configured.

To repeat the boot, select the 80286 CPU family, configure drive A and the BIOS for a 3.5-inch 1.44 MB drive, and attach `out/debug/cupid16.img`. The diagnostic console showed boot drive `0x00`. The BIOS reported 639 KiB of conventional memory, `arena` reported 32,704 free paragraphs, `memtest` passed, and `ticks` advanced between readings.

The same 80286 configuration also booted the debug hard disk image from an ISA IDE controller. Set BIOS hard disk type 2 and attach the image as the first disk with 615 cylinders, four heads and 17 sectors per track. The kernel reported drive `0x80`. The shell created a directory on the MINIX partition and returned to the monitor with exit status 24.

## Software and disk formats

| Area | Status | Evidence or next check |
| --- | --- | --- |
| Raw 1.44 MB floppy layout | Verified | QEMU covers deterministic packing, multi-track reads, and payload corruption. |
| Bootable MINIX system floppy | Verified in QEMU | Both builds load `/boot/kernel`, start the shell and keep its writes across reboot. Tests cover fragmented kernel zones, indirect directory blocks and recovery after a failed shell launch. |
| MINIX V1 with 30-byte names | Partially verified | QEMU verifies file creation, appends past the direct blocks, and persistence after reboot. Host tests cover directory growth and interrupted updates through indirect blocks. |
| VFS and file descriptors | Partially verified | Console mounts and foreground applications have separate descriptor tables. QEMU checks independent positions, file limits, cleanup after exit, and live file sizes across writable and read-only handles. |
| BIOS hard disk boot and MBR | Verified in QEMU | Both builds boot from an active MINIX primary partition and preserve writes across reboot. Tests cover the fourth partition entry, sectors above 65,535, and invalid bounds. |
| Startup configuration and recovery | Verified in QEMU and 86Box | The boot file selects console, desktop, safe mode or recovery. QEMU checks invalid settings, VGA fallback, safe-mode write restrictions and Shift recovery. An emulated IBM AT booted the desktop from floppy and hard disk and entered safe mode after a reboot. |
| Console reboot and shutdown | Verified in QEMU and 86Box | The shell and monitor release the volume before reset or power-off. The 6 MHz 80286 retained its data after reboot and displayed the manual power-off message. |
| FAT12 and FAT16 | Not started | Test fixtures, format limits, malformed metadata, and persistence across reboot. |
| 32-byte split-I/D a.out | Partially verified | QEMU loads versions 0 and 1. The guest tests validate both split-I/D type words, entry offset, zeroed BSS, the initial stack, malformed input, and reclaimed memory. |
| 64-byte split-I/D a.out with near segments | Partially verified | The loader supports backward raw Exomizer compression for text and initialized data. QEMU covers each supported segment combination, malformed streams, and failed image replacement. |
| Relocations and far text | Partially verified | The loader accepts 48- and 64-byte headers with zero bases. Guest tests exercise segment-word relocations, a far call and return, preemption and syscalls from far text, compressed far text, failed loads, and image replacement after fork. Raw and packed far executables also completed on the 6 MHz 80286 in 86Box. |
| Nonzero segment bases | Unsupported | The loader requires zero text and data bases. |
| Kernel C startup and runtime | Partially verified | The real-mode boot initializes BSS, calls freestanding GCC-IA16 code, and exercises a near `memcpy` while shifting allocator entries. |
| Real-mode kernel scheduler | Partially verified | The debug suite passed in QEMU and on the 6 MHz 80286 in 86Box. It checks IRQ0 preemption, register preservation, timed sleep, idle wakeup, and worker slot reuse. |
| Foreground `INT 80h` | Partially verified | Call 1 exits with the low byte of BX. Call 4 writes from DS:CX to descriptor BX, with a byte count in DX. Call 36 acknowledges synchronous disk writes. QEMU checks stdout, stderr, bad descriptors, bad pointers, and unsupported calls. |
| Foreground file syscalls | Partially verified | QEMU checks creation, overwrites, append, truncation, sparse growth, and read-only access. Call 19 reads a signed 32-bit offset from DS:CX and writes the new position back there on success. |
| Working directories and directory streams | Partially verified | QEMU checks relative opens, fork and exec inheritance, full 30-byte names, and stream positioning. Legacy call 64 returns the 26-byte ELKS name field. |
| Directory creation and removal | Partially verified | QEMU checks nested creation, removal of empty directories, open and working directory checks, and persistence. Host tests check dot entries, parent links, inode reuse, and interrupted writes at the indirect-block boundary. |
| File removal | Partially verified | Native `unlink` and `rm` remove names on writable MINIX volumes. Guest tests cover inherited descriptors, name reuse, read-only volumes, and persistence after reboot. Host tests check hard links and interrupted sector writes. |
| Hard links | Partially verified | Native `link` and `ln` give an inode more than one name. Guest tests cover shared writes and persistence. Host tests cover symbolic-link lookup, link limits, full directories, and interrupted writes. |
| Symbolic links | Partially verified | Native `symlink`, `readlink` and `ln -s` store and inspect targets. Host and guest tests cover target resolution, bounded traversal, short buffers, dangling links, and interrupted writes. |
| FAT12 and FAT16 data exchange | Partially verified | The native `fat` command imports files and exports to new short names on external media. Both QEMU profiles exchange files with independently formatted primary partitions. The emulated 6 MHz IBM AT wrote a FAT12 diskette in drive B. Host tests interrupt exports at each sector-write boundary. |
| File and directory moves | Partially verified | Native `rename` and `mv` move names within a MINIX volume. Tests cover open replacements, parent links, working directories, subtree checks, and interrupted writes. |
| File metadata | Partially verified | QEMU checks path and descriptor metadata, stored ownership and time, terminal and pipe types, live sizes after writes and truncation, modification times through open files and links, and timestamp persistence after reboot. The 6 MHz 80286 in 86Box created a timestamped empty file on the debug hard disk. |
| Foreground terminal input | Partially verified | Call 3 reads edited lines from the keyboard and COM1 through descriptor 0. QEMU checks short reads, erase keys, Ctrl+D, and the line limit. |
| VGA display modes and drawing | Partially verified | The native display calls fill clipped rectangles in 640×480 planar and 320×200 indexed modes. QEMU checks framebuffer edges, preemptive process ownership, and restoration of the console page on close, exit and exec. |
| Canvas drawing | Partially verified | The SDK translates and clips rectangles, lines, polygon outlines and fills, and indexed bitmaps in both modes. QEMU checks nested contours under both fill rules. Host tests compare lines and polygon coverage with independent pixel samplers and check transparent and strided image rows. |
| Bitmap text | Partially verified | The SDK includes a fixed-cell ASCII font and draws and measures multiline byte strings. Tests check replacement glyphs, invalid resources, clipped pixels and deterministic compilation. |
| Graphical keyboard input | Partially verified | The display owner can receive printable keys and navigation scan codes. QEMU checks ownership, console handoff, and that a child process can run while the owner waits for physical keyboard input. |
| Serial mouse | Partially verified | COM2 uses IRQ3 and the 1200 baud Microsoft protocol. Host tests cover packet framing and signed motion, and QEMU checks the desktop with reports sent to its UART. |
| PS/2 mouse | Verified in QEMU | The BIOS delivers auxiliary mouse reports to the display owner. QEMU checks movement, clicks, opening a preview, and reopening the desktop. |
| Native desktop | Partially verified | Files, Clock and Preview share one desktop process. The compositor clips damage around overlapping windows. QEMU exercises window and launcher controls, all three file views, folder sorting and paging, and MINIX file preview. An emulated 6 MHz IBM AT switched views and returned to the shell. |
| Desktop UTC clock | Verified in QEMU and 86Box | The analog hands and digital display advanced without input on the 6 MHz 80286. Escape restored the shell. QEMU checks the hand positions and the UTC date against the emulated RTC. |
| Application libc | Partially verified | The static C startup and near file wrappers run under QEMU. The tests check arguments, environment, static storage, `errno`, a seek past 64 KiB, and native `cat` output. |
| Application heap | Partially verified | Calls 17 and 69 manage the program break. QEMU checks the stack limits, `sbrk` writeback, allocation overflow, block reuse, and a 36 KiB allocation in an image with a larger heap. |
| Foreground `execve` | Partially verified | Call 11 takes a packed argument and environment block. QEMU checks failed loads, repeated replacement, and preservation of open descriptors, including when all file slots are in use. |
| Foreground processes and descriptor inheritance | Partially verified | QEMU checks IRQ0 preemption, private data, shared file positions, fork/exec/wait, slot reuse, and a child that outlives the original program. |
| Anonymous pipes and descriptor duplication | Partially verified | QEMU checks blocking, wraparound, atomic small writes, EOF, `EPIPE`, `dup`, `dup2`, and native `cat` reading through a pipe after `execve`. |
| Native shell | Partially verified | QEMU covers interactive input, script files, `sh -c`, `sh -s`, variables, conditional lists, file redirection, and three-stage pipelines. |
| Signals and terminal sessions | Not started | Add signal delivery and independent terminal ownership. |
| Graphical toolkit and native apps | In progress | The desktop has built-in windows and controls. The shared application framework and application suite remain open in the [roadmap](roadmap.md). |
| Networking, packages and game port | Not started | Each phase has its own acceptance criteria in the [roadmap](roadmap.md). |
