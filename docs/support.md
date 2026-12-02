# Hardware and compatibility status

The release and debug builds boot in real mode. The results below identify the guest, workload and observed result. A QEMU run uses the PC machine with 4 MiB. The 86Box runs use an emulated 6 MHz 80286 with 640 KiB. Physical hardware testing is still open.

| Status | Reading the tables |
| --- | --- |
| Verified | The named workload passed on the listed configuration. |
| Partially verified | A run covers part of the interface. The row identifies the next operation to check. |
| Implemented but unverified | The implementation exists and the stated workload still needs a run. |
| In progress | Part of the subsystem is implemented. |
| Not started | The named capability still needs an implementation or, for a hardware profile, a first run. |
| Blocked | The named test requires hardware or another dependency that is currently unavailable. |
| Unsupported | The current interface rejects this format or operation. |

## Hardware

| Device or configuration | Status | Observed result and limits |
| --- | --- | --- |
| Intel 80286 instruction set | Partially verified | `make audit` decodes the loaders, debug and release kernels, SDK and installed executables. It rejects later instructions, 32-bit prefixes and FPU instructions in the baseline. Run the boot and application tests on a physical AT next. |
| AT floppy and fixed disk through BIOS | Verified | Both QEMU profiles load the kernel from floppy and from an active MINIX primary partition. The 86Box AT booted both media. All these reads go through BIOS disk services. |
| Native floppy, DMA and IDE controllers | Not started | Direct commands to the controllers and DMA transfers need drivers and a separate hardware run. |
| Conventional memory and IRQ0 | Partially verified | The 640 KiB AT boot reports 639 KiB through the BIOS. The debug monitor's allocator and scheduler probes passed and `ticks` advanced through the BIOS timer chain. Test allocator exhaustion during repeated process creation on the same machine. Native PIC and PIT initialization is pending. |
| AT real-time clock | Partially verified | The debug 86Box hard disk shell read advancing UTC timestamps. The QEMU tests cover leap day and the host tests cover binary and BCD registers, both hour formats and invalid readings. Check rollover on a physical RTC. |
| Console keyboard, text display and COM1 | Verified | Both QEMU diagnostic builds accept edited keyboard commands and print replies on COM1. The release corruption test produced a visible checksum failure. The 86Box AT keyboard operates the shell and desktop. |
| VGA in modes 12h and 13h | Partially verified | The BIOS selects the mode. Cupid16 writes the planar or packed display memory. Both QEMU builds pass framebuffer checks in 640×480 and 320×200 and restore the text page. The emulated AT displayed both modes. Repeat the mode switch and console restore on a physical ISA VGA card. |
| COM2 serial mouse | Partially verified | The native IRQ3 driver decodes 1200 baud Microsoft packets. The release 86Box system floppy opened a file, dragged its preview and closed it using COM2 at 2F8h. Both QEMU builds reopened the desktop and received input again. Repeat with a physical UART and mouse. |
| BIOS PS/2 mouse | Verified | Both QEMU builds move the cursor, open a preview and accept clicks after restarting the desktop through the BIOS auxiliary-device interface. |
| Physical AT boot | Not started | Boot the diagnostic floppy and record drive number, memory and ticks. |
| Parallel port, speaker, RAM disk, Sound Blaster, OPL and NE2000 | Not started | Each device needs its own driver and transfer or playback test. |
| Protected mode, 80287 and extended memory | Not started | Boot a protected-mode kernel, exercise segment protection and check the no-coprocessor path separately. |

### Repeating the AT boot

In 86Box 6.0 build 9001, select the `ibmatami` machine, AMI BIOS dated 1989-04-30, a 6 MHz 80286, 640 KiB and ISA VGA. Configure a 3.5-inch 1.44 MB drive A in the machine and BIOS. Boot `out/debug/cupid16.img` with no hard disk, coprocessor or extended memory. The recorded run showed drive `0x00`, 32,704 free paragraphs, a passing `memtest` and advancing `ticks`.

For the debug hard disk run, attach the first ISA IDE disk with 615 cylinders, four heads and 17 sectors per track and select BIOS disk type 2. The kernel reported drive `0x80`. The shell created a directory and returned to the monitor with status 24.

## Boot, storage and files

| Area | Status | Observed result and limits |
| --- | --- | --- |
| Diagnostic, system floppy and MBR images | Verified | The QEMU release suite checks deterministic packing, multi-track reads, fragmented kernel zones, indirect directory blocks, the fourth MBR slot, LBAs above 65,535 and invalid partition bounds. Both system builds boot the shell and preserve writes on floppy and hard disk across reboot. |
| Startup and recovery | Verified | Release QEMU floppy and IDE runs cover invalid settings, VGA fallback, Shift recovery and safe-mode write restrictions. The 86Box release AT booted to the desktop from both devices and switched to a safe shell after reboot. |
| Reboot and power-off | Verified | The shell and monitor release the volume before reset or shutdown. The QEMU release floppy and debug hard disk preserved data across reboot. The emulated AT retained its files after reset and showed the manual power-off message. |
| MINIX V1, 30-byte names | Partially verified | The QEMU release guest created, appended and reopened files across direct and indirect blocks. Host tests cover directory growth, interrupted sector writes and the clean flag. Next, recover an interrupted volume with an in-guest filesystem checker. |
| VFS, file I/O and metadata | Partially verified | The QEMU release file probes open independent descriptors, seek past 64 KiB, overwrite, append, truncate, fill seek gaps with zeroes and observe live sizes through other descriptors. The directory probes cover stored modes, owners, link counts, times and terminal and pipe types. The debug AT shell created a timestamped empty file. Next, check access as a second user once credentials are available. |
| Directory and link operations | Partially verified | The debug and release guests check nested directories, busy and nonempty removal, unlink while open, hard links, symbolic links and same-volume rename. Host tests exercise link limits, subtree checks, dangling links and failures during sector writes. |
| Files across mounted volumes | Verified in emulation | Both QEMU builds browse mounted drives by keyboard and mouse and move a marked tree and file between writable MINIX volumes. Checks cover duplicates, read-only and full media, cancellation, nested mounts, a changed original after publication, and persistence after reboot. On the emulated 6 MHz AT with 640 KiB, the same nested move from the boot diskette to IDE dropped from 3 minutes 55 seconds to 24 seconds. Boot-disk reads dropped from 1,367 to 95, and the saved disk images confirmed the destination contents and source removal. [Diskette benchmark](https://github.com/cupidthecat/cupid16/issues/213). |
| Mounted MINIX volumes | Partially verified | The debug and release QEMU guests attach independent partitions, follow nested mounts and copy a file from a read-only mount in Files. Checks cover busy unmounts, full volumes, damaged metadata and persistence after reboot. The emulated 6 MHz AT wrote to a mounted diskette, refused a cached file after ejection and released the mount by device name. |
| FAT12 and FAT16 short-name exchange | Partially verified | Both QEMU builds imported and exported files through BIOS sectors on independently formatted primary partitions. Host tests interrupted each export write. The 86Box AT listed FAT16 on a fixed disk and exported to FAT12 drive B. Repeat a FAT16 export on the emulated AT. See the transfer check below. |
| FAT16 export on the 6 MHz AT | Implemented but unverified | The fixed-disk export passed in QEMU. Boot the AT from floppy, export to its first fixed disk and read the saved partition back on the host. |
| Second fixed disk on the AMI AT profile | Blocked | This BIOS setup offers no secondary fixed disk type. QEMU tested access to a second fixed disk. Repeating that topology in 86Box needs a BIOS or controller configuration that exposes it. |
| FAT32 and VFAT reads | Partially verified | Debug and release QEMU guests mount FAT12, FAT16 and FAT32 read-only. Tests cover clusters above 65,535, seeks across sectors, damaged long-name records, UTF-8 and legacy short aliases, and previewing a long-name file in Files. The emulated 6 MHz AT previewed a VFAT file from a mounted diskette, refused to reopen it after ejection and released the mount. |
| FAT32 and VFAT exports | Partially verified | Debug and release QEMU guests create long names on FAT12, FAT16 and FAT32. They read the new files through mounted paths, and host tools check the saved volumes and compare the bytes. On the emulated 6 MHz AT, the release floppy exported a long-name file to cluster 66,047 of a FAT32 hard disk. The host checker accepted that volume and the payload matched. Host fault tests cover full directories, media removal, and interrupted writes. Writable mounts are pending. |

## Executable formats and process ABI

| Area | Status | Observed result and limits |
| --- | --- | --- |
| Split-I/D a.out, 32-byte header | Partially verified | Cupid16 loader fixtures exercise both type words, versions 0 and 1, the entry offset, BSS, initial stack, malformed images and reclamation. An unchanged release `sync` exited zero on the debug 86Box AT. Check startup and error returns in further external programs. |
| Compressed near text and data | Partially verified | Debug and release QEMU guests expand backward raw Exomizer segments, reject malformed streams and preserve the caller on a failed replacement. Test an independent executable with compressed initialized data next. |
| Relocations and far text | Partially verified | The loader accepts 48- and 64-byte headers with zero bases. Raw and packed Cupid16 probes made far calls, returned and exited on the 6 MHz AT. QEMU also checks preemption, syscalls and replacement after fork. For seven external graphical binaries, a debugger compared relocated sections before the first instruction. The next check is execution through the first application call. |
| Nonzero text or data base | Unsupported | The loader requires both bases to be zero. |
| External user programs | Partially verified | Eleven unchanged binaries ran in both QEMU builds. The shell read a script, exported a variable, ran a pipeline, redirected output and returned status 17. Signal delivery returned ENOSYS. Check signal handling in an interactive shell when the kernel supports it. [Cases and disk-image results](compatibility.md). |
| Kernel and native C startup | Verified | The real-mode kernel clears BSS and runs freestanding C, including a near memory move in the allocator. The QEMU release libc probe checks startup arguments, environment, static storage, `errno` and native `cat` output. A separately built SDK greeting ran on the debug AT hard disk. |
| Foreground syscalls, heap and descriptors | Partially verified | The QEMU release probes exercise `INT 80h` exit, console writes, sync, invalid pointers and descriptors, seek writeback, break and stack limits, allocation reuse and a 36 KiB heap allocation. Test a second compiler's calling convention next. |
| Working directories and terminal input | Partially verified | The QEMU release guest checked relative opens, inherited directories, 30-byte names and stream positions. Legacy call 64 returns a 26-byte name field. Keyboard and COM1 line input handle short reads, erase and Ctrl+D. Next, deliver an interrupt to a foreground terminal group. |
| Scheduling, fork, exec and wait | Partially verified | The debug AT passed IRQ0 preemption, register preservation, timed sleep, wakeup and slot reuse. QEMU's release process probes check private child data, shared descriptor offsets, failed and repeated image replacement, orphan completion and waiting for exit. Next, cancel a blocked child with a signal. |
| Pipes and descriptor duplication | Verified | QEMU release checks blocking, wraparound, atomic small writes, EOF, `EPIPE`, `dup`, `dup2` and piping through native `cat` after exec. The debug 86Box pipe probe passed data to `cat` and exited zero. |
| Shell and terminal sessions | In progress | The release QEMU guest runs interactive commands, script files, `sh -c`, `sh -s`, variable expansion, conditional lists, redirection and three-stage pipelines. Signals, terminal groups and job control remain open. |

## Graphics and applications

| Area | Status | Observed result and limits |
| --- | --- | --- |
| Drawing and bitmap text | Verified in emulation | Both QEMU profiles check clipped lines, curves, filled polygons, bitmaps and glyphs in both modes. Framebuffer tests cover overlapping copy, AND, OR and XOR, saved tiles and palette changes to visible pixels. The emulated AT ran the redraw benchmark below. |
| Keyboard and display ownership | Verified | In both QEMU builds a child runs while the owner waits for a key. The owner receives navigation and printable keys. Close, exit and exec restore the text page and the monitor accepts keyboard input again. |
| Desktop, Files and Clock | Partially verified | The release AT changed file views, sorted entries, previewed text and returned to the shell. The UTC clock advanced without input. Both QEMU builds check clock hands, focus, paging, window movement and overlapping repaints. Files, Clock and Preview share one process. Next, switch focus between independently running graphical applications. |
| Graphical toolkit and native apps | In progress | Files opens installed document handlers, including Text Editor and Hex Viewer. Shared controls and general application installation are tracked in the [roadmap](roadmap.md). |
| Networking, packages and game port | Not started | The [roadmap](roadmap.md) lists the acceptance workloads for each phase. |

## VGA redraws on the 6 MHz AT

The release kernel ran 32 updates per workload in 86Box 6.0 build 9001 on an IBM AT with 640 KiB and ISA VGA. The selection workload fills a 160×12 row and draws the nine-character label `Documents`. The scroll workload also moves a 160×72 pane up by 12 pixels before drawing the exposed row. The program reads the guest timer at tick boundaries and excludes the final wait tick.

| Workload | Planar 640×480 | Indexed 320×200 |
| --- | ---: | ---: |
| 32 selection redraws | 16 ticks | 17 ticks |
| 32 scrolls and row redraws | 20 ticks | 42 ticks |

One tick is about 55 ms. The aligned planar copy moves all four planes together using the VGA latches. Packed copies and aligned planar copies use no row buffer. Other planar transfers stage 162 bytes of pixel data, and indexed bitwise transfers stage up to 640 bytes. The GCC-IA16 stack report gives the curve routine a 414-byte frame including its bounded subdivision stack. A captured tile occupies one byte per pixel plus caller-selected row padding. Neither benchmark allocates a screen-sized bitmap.

To repeat the measurement, build `out/host/video-redraw.aout` and install it as `/bin/redraw` on a test volume. Run it from the native shell. The four tick counts appear after text mode returns.

## Repeating three compatibility checks

**VGA.** Build the two diagnostic images and the drawing probe, then run the framebuffer test. It samples clipped shapes and nested polygons in each mode, checks the saved text page after release and sends a key to the monitor.

```sh
make -j2 release debug out/host/video-app.aout
python3 Tests/video.py --program out/host/video-app.aout out/release/cupid16.img out/debug/cupid16.img
```

**FAT transfer.** In the AT configuration above, boot the release system shell and attach a writable FAT12 diskette in drive B with space for a new file called `AT.TXT`. Run `fat put fd1 /etc/motd /AT.TXT`, then `fat cat fd1 /AT.TXT`. The recorded readback was `Welcome to Cupid16.`. After shutdown, `fsck.fat -n` accepted the saved volume and `mcopy` returned the original bytes. For the QEMU fixed-disk case, `make test` runs `Tests/fat_media.py` with independently formatted FAT12, FAT16 and FAT32 partitions. The guest exports into a full subdirectory and the host extracts and compares the payload. [FAT media and BIOS requirements](fat.md).

**Unchanged executable.** Extract the original `/bin/date` from the ELKS v0.9.2 `fd1440-minix.img` as `date.aout`. Its SHA-256 is `565a6a5a9357d7d66054f7162a771e75f50520cb07a6c3c20347b2bf7d03d1cd`. Put those bytes on drive B and boot the diagnostic floppy with the test clock. At the monitor, enter `run /bin/date`. In both builds it printed `Tue Feb 29 12:34:00 2000`, then `Exit 0`. [Fixture release](https://github.com/ghaerr/elks/releases/tag/v0.9.2).

```sh
python3 Tools/build_minix.py --program date.aout /bin/date out/date-test.img
qemu-system-i386 -m 4 -boot order=a -serial stdio -rtc base=2000-02-29T12:34:00,clock=vm \
  -drive file=out/release/cupid16.img,if=floppy,index=0,format=raw,readonly=on \
  -drive file=out/date-test.img,if=floppy,index=1,format=raw,readonly=on
```

For the debug run, select `out/debug/cupid16.img` for drive A. An interactive run advances from the specified time while you type the command.
