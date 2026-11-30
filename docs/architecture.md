# Cupid16 architecture

## Boot and the real-mode kernel

The BIOS loads one sector at physical address `0x7C00`. The loader normalizes the segment registers, saves the boot drive from `DL`, and reads a contiguous payload starting at disk sector 1, counting from zero. The boot sector records the number of payload sectors and their 16-bit additive checksum. The loader retries failed reads and halts with a video diagnostic after a read or checksum failure.

The loader transfers control to `1000:0000` with the BIOS drive in `DL`. The current layout reserves a 64 KiB segment at physical `0x10000`. The kernel takes the first 32 KiB at most, and its initial stack starts at offset `0xFFFE` and grows down. The boot disk uses 18 sectors per track and two heads. The layout can load at most 64 payload sectors, with one BIOS read per sector.

The kernel installs an IRQ0 handler through the real-mode interrupt vector table. The handler increments a 32-bit counter and chains to the BIOS interrupt handler, which still owns the hardware acknowledgment and clock maintenance. The diagnostic console uses BIOS keyboard and text video services and a polled COM1 UART if the BIOS reports a serial base address.

## Kernel and drivers

The planned kernel is modular and monolithic. Keep interrupt entry, context switching, port I/O, and segment manipulation in architecture code. Use freestanding C for subsystem policy where the toolchain and memory model permit it. Compile every baseline component for the 80286. Treat bus addresses, segment values, near pointers, and far pointers as distinct values, and use explicit byte layouts for disk and ABI structures.

As native drivers come online, give each one explicit ownership of ports, IRQs, DMA channels, and in-flight I/O. Move time-consuming work out of interrupt handlers. Keep BIOS calls confined to startup and the facilities that still depend on firmware. Replace temporary raw floppy loading with filesystem-aware loading and add hard disk partition handling, boot modes, and recovery.

## Memory and processes

Build the conventional-memory allocator around paragraph ranges and segment boundaries. Associate each allocation with its owner. A fixed block may have a stable segment, while callers lock a movable block before resolving its handle to an address. Compaction and eviction operate only on unlocked blocks. Reloadable read-only resources can be shared and reclaimed under pressure.

Save a complete interrupt context for each runnable process. Use the timer to preempt work, make blocking and wakeup explicit, and reclaim process-owned memory and descriptors on exit. Give the console process model PIDs, parent-child relationships, wait statuses, signals, inherited descriptors, credentials, process groups, sessions, and terminal ownership. Add pipes and queued messages beyond the kernel scheduler.

Real-mode permissions are enforced by system software. The later protected-mode configuration will use descriptor tables, privilege transitions, segment limits, and separate kernel and user contexts. Preserve the real-mode boot path for existing binaries. Account for the processor's mode-transition constraints when defining reboot and recovery.

## Filesystems and applications

Put a VFS between path resolution and on-disk formats. Implement a writable MINIX root filesystem before FAT exchange volumes. Validate superblocks, directory entries, allocation maps, and block references before use. Exercise full disks, unsupported formats, interrupted writes, and reboot persistence with independent fixtures.

The executable loader accepts verified 16-bit a.out variants in stages. Implement bounds-checked segment placement, startup arguments and environment, relocations, syscall dispatch, and explicit error returns. Record every verified executable variant and syscall. Cupid16 applications use its own startup code, libc, and SDK. The native libc starts with static linking.

Keep shell features and utilities outside the kernel. The installed hierarchy uses `/boot`, `/bin`, `/sbin`, `/dev`, `/etc`, `/home`, `/lib`, `/mnt`, `/root`, `/tmp`, `/usr`, `/var`, and `/opt`. Add `/proc` when process reporting has a filesystem interface.

## Graphics and the desktop

Split VGA access, drawing, window management, controls, and desktop applications. Use clipped graphics regions and invalidate exposed areas on window changes. Draw incremental updates so ordinary desktop operation can fit without a full-screen back buffer. Start with 640×480 planar graphics for the desktop and add 320×200 indexed graphics for applications.

Route input through event queues and give windows explicit focus and capture. Use class metadata and message dispatch for controls. Let several programs share read-only fonts and load their interface and bitmap resources on demand. Test keyboard navigation and overlapping windows before integrating the launcher, file manager, settings, editor, and other desktop applications.

## Networking, packages, and games

Give the network stack bounded packet and connection storage. Keep protocol implementation independent of Ethernet adapter drivers. Build package installation around staged writes and a manifest so incomplete installations can be detected and recovered. Use the same package interface from the console and desktop.

Keep the approved game port and content separate from first-party OS components. Give it native input, video, sound, timing, and file interfaces. Validate the segmented renderer and working set on the target CPU before making performance claims.

## Source layout

`Boot/` holds BIOS entry and disk loading. `Kernel/` owns the current timer and diagnostic console. `Include/` contains shared assembly constants, `Tools/` contains host build tools, and `Tests/` contains the emulator regression runner. Generated images and listings go under `out/`.

Introduce `Drivers/`, `FileSystems/`, `Libraries/`, `Graphics/`, `UI/`, `Desktop/`, `Applications/`, `Utilities/`, `Network/`, `Games/`, `SDK/`, `Resources/`, `Build/`, and `Installed/` as the corresponding components acquire their first maintained code or build inputs.
