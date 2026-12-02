# Cupid16 architecture

## Boot and the real-mode kernel

The BIOS loads one sector at physical address `0x7C00`. Both loaders normalize the segment registers and save the BIOS boot drive from `DL`. The diagnostic loader reads a contiguous payload beginning at disk sector 1. On a hard disk, the MBR relocates itself, selects one active MINIX primary partition and loads its boot sector. The MBR and partition loader convert absolute sector addresses using the geometry returned by INT 13h. The second sector of the reserved MINIX boot block contains the directory walk on either medium. It finds `/boot/kernel` and follows the inode's direct and singly indirect zone pointers. Both loaders retry failed reads and display a video diagnostic if they cannot load or verify the kernel.

The loader jumps to `1000:0000` with the BIOS drive in `DL` and boot flags in `DH`. The system-volume flag tells the kernel to use the boot drive for its MINIX root and launch `/bin/sh`. The hard disk loader supplies the partition start, sector count and BIOS geometry in a low-memory record. The kernel copies it before installing interrupt handlers and bounds each disk access to the partition. The diagnostic floppy uses the other drive for MINIX files. The loader can fill the 64 KiB from physical `0x10000` through `0x1FFFF` with one BIOS read per sector. The floppy loaders use 18 sectors per track and two heads.

Kernel code runs at `1000:0000`. Once the loader has finished with its disk buffers, startup copies the initialized data to `0800:0000` and clears BSS in the same segment. The first two bytes keep near offset zero available for null pointers. Kernel C uses near calls within CS and a common DS and SS for near pointers to globals and stack locals. The foreground stack grows down from `0800:7FFE` through a 12 KiB reservation ending at physical `0x10000`. The debug monitor's `stack` command reports its untouched bytes.

Kernel interrupt entry points select kernel data explicitly. The saved IRQ0 and COM2 vectors occupy eight bytes in the code segment so the handlers can chain with the interrupted registers restored. System calls switch to the saved kernel stack before entering C.

The linker checks two limits. Code and initialized data must fit the 64 KiB load segment. Initialized data and BSS must fit below stack offset `0x5000`. The ELF program headers and linker maps in each distribution report the current sizes. The builds that introduced the split measured as follows, in bytes.

| Build | Packed image | Code and IRQ vectors, with padding | Initialized data | BSS | Data space below the stack still free |
| --- | ---: | ---: | ---: | ---: | ---: |
| Release | 40,988 | 38,284 | 2,704 | 9,046 | 8,730 |
| Debug | 43,990 | 40,962 | 3,028 | 9,064 | 8,388 |

Including the reserved foreground stack, the live code, data and stacks occupy 62,322 bytes in release and 65,342 bytes in debug. The allocator still starts at physical `0x20000`. A 640 KiB AT starts with 32,768 free paragraphs.

The kernel installs an IRQ0 handler through the real-mode interrupt vector table. It increments a 32-bit counter and calls the BIOS handler for clock maintenance and the PIC acknowledgment. After the BIOS returns, the handler dispatches a saved kernel frame or a saved application frame according to the interrupted code and stack segments. The diagnostic console uses BIOS keyboard and text video services and a polled COM1 UART if the BIOS reports a serial base address.

Startup checks the BIOS Shift state before mounting the system volume. A held Shift key opens the recovery monitor. Startup then reads `/etc/boot.conf` through a temporary read-only mount and starts the selected session. Desktop startup runs a foreground process group, then starts a new shell group when the desktop exits or fails to load. Safe startup provides a read-only system volume and disables native graphics and external disk writes until that shell group exits. Invalid configuration and shell exit return control to the monitor.

A native power request must come from the foreground session leader after its peers exit. The accepted request exits the leader through the usual process cleanup. Control returns to the console, which closes its executable and descriptors before invoking the BIOS or reset controller. The monitor uses the same shutdown path with the console stack already active.

## Kernel and drivers

The planned kernel is modular and monolithic. Keep interrupt entry, context switching, port I/O, and segment manipulation in architecture code. Use freestanding C for subsystem policy where the toolchain and memory model permit it. Compile every baseline component for the 80286. Treat bus addresses, segment values, near pointers, and far pointers as distinct values, and use explicit byte layouts for disk and ABI structures.

As native drivers come online, give each one explicit ownership of ports, IRQs, DMA channels, and in-flight I/O. Move time-consuming work out of interrupt handlers. Keep BIOS calls confined to startup and the facilities that still depend on firmware. Additional startup modes remain pending.

## Memory and processes

The conventional-memory arena starts at physical `0x20000` and ends at the lower of the BIOS conventional-memory limit and `0xA0000`. A paragraph is 16 bytes. The arena keeps up to 32 fixed or movable allocations in segment order. It allocates from the first gap that fits and limits each block to 64 KiB. The `arena` command reports total free paragraphs and the largest gap. Callers serialize operations on each arena.

Fixed blocks use a base segment and an owner. Movable blocks use a 32-bit handle and an owner. A lock returns the current base segment and pins it until the caller drops the matching lock. A caller can release a movable block after all its locks are gone. An arena issues each handle once during its lifetime.

If a movable request fits in the total free space but has no contiguous gap, the allocator compacts and tries once more. Compaction slides unlocked blocks down within each run between fixed or locked blocks. It copies the block before updating the handle's address. Reloadable resources and memory beyond conventional RAM remain future work.

The kernel scheduler saves the 16-bit general and segment registers on each task's stack. IRQ0 picks a runnable task in round-robin order and restores its frame with `iret`. The boot task keeps its initial stack. Three worker slots and the idle task each have a 1 KiB stack in the kernel data segment. A worker can sleep until a tick deadline or return to release its slot. When no task is ready, the idle task halts until an interrupt. The console owns firmware calls. Worker entry routines use the kernel's near C calling convention.

Each foreground group has four application process slots. `fork` shares executable code and copies the caller's data, heap, stack, and saved registers. It copies the descriptor table while retaining references to shared file positions. IRQ0 schedules runnable applications in round-robin order. A blocked `wait` keeps only the caller's application frame, so a child can run and deliver its exit status. Exited children release their memory and files immediately, and their slots remain until they are reaped. The console resumes when the last application in the group exits.

Application syscalls currently use one kernel stack and serialize firmware access. An input read waiting on the BIOS keyboard or COM1 holds that stack. Signals, credentials, and independent terminal sessions are pending.

Real-mode permissions are enforced by system software. The later protected-mode configuration will use descriptor tables, privilege transitions, segment limits, and separate kernel and user contexts. Preserve the real-mode boot path for existing binaries. Account for the processor's mode-transition constraints when defining reboot and recovery.

## Filesystems and applications

The console opens a MINIX V1 volume on the floppy drive opposite the boot drive. The filesystem takes sector callbacks. The current PC build uses BIOS transfers on 1.44 MB media. The reader checks the superblock, allocation maps, inode references, and zone bounds. It uses one 1 KiB block buffer and resolves a path from either the volume root or the process's working directory inode. A relative symbolic-link target starts at the directory containing the link. The resolver follows up to six links per pathname. Operations such as `lstat` and `unlink` select the final link itself.

The console can create and append to regular files through direct, single-indirect, and double-indirect block pointers. Directory growth uses the same block mapping. The filesystem clears the clean flag before writing, builds replacement data and indirect blocks before saving the inode, and publishes new directory entries after the file inode. Replaced blocks stay allocated until their new references are saved. A failed update can leave space for a filesystem checker to reclaim. A volume marked unclean can still be read and requires a check before another write. New files use mode `0644` with owner and group zero. File timestamps are pending a clock interface.

The VFS keeps a volume driver separate from the descriptor table. Each open description owns a 32-bit position. Directory iteration advances that position by entries, and `ls` reads entries through libc. The process record holds its working directory, which survives `execve` and is copied by `fork`. To recover the path, the MINIX driver walks up through parent entries and finds each child's name in its parent. Console mounts are read-only and can be released after all descriptors are closed.

The native mount table covers directories by inode. A pathname enters the attached filesystem when it reaches a mount point. `..` at a mounted root leads to the parent of that mount point. Absolute symbolic links start at the boot volume, while relative links start in the directory containing the link. Open descriptions and working directories retain their volume identities. An unmount requires all descriptions, working directories and nested mounts to be released first. External MINIX volumes each keep one cached block and one bitmap sector, and commit writes before returning to the caller.

A writable system diskette can cache up to 16 sectors in 8 KiB of conventional memory. The cache is optional and requires a working BIOS diskette change check. Writes finish through BIOS and invalidate the corresponding cached sector so a subsequent read can check the on-disk bytes. A detected diskette change makes the mount unavailable until it is closed.

Each FAT mount shares the volume parser used by the `fat` utility. It keeps one allocation sector and one directory or payload sector, plus positions for the last directory and file traversed. A directory is identified by its starting cluster and a regular file by its short directory record. The VFS keeps 32-bit inode identifiers. `readdir_long` returns longer names while the existing directory calls retain their record layouts.

Each foreground application starts with its own descriptor table. Its file handles share the mounted volume and keep their own positions. A launch with `runw` can open writable handles when the volume is clean. Exit closes the application's handles. Filesystem repair requires a separate checker.

`dup` and `dup2` create another reference to the same terminal, open-file position, or pipe endpoint. Each pipe has an 80-byte circular buffer. A blocked read or write parks the caller's frame and saves its transfer progress. Reads, writes, and closes service waiting operations before returning. Closing the last writer lets readers drain the buffer and then see EOF.

The foreground loader accepts 32-, 48- and 64-byte split-I/D a.out headers. It stages near text, optional far text, and private data in separate conventional-memory allocations. Each segment can be raw or, with a 64-byte header, compressed. The loader expands compressed bytes backward through a 512-byte window and checks the input bounds, match distances and final size.

Relocation tables follow the initialized sections in near text, far text and data order. Each eight-byte record identifies a word in its section and the segment address to store there. Both bytes must fit in the initialized section. The loader releases every staged allocation if a read or relocation fails. IRQ0 and INT 80h accept calls from either code segment on the active process's stack. Fork shares both text segments and copies data. A stored real-mode segment address keeps its original value in the copy. Programs that need the child's private data address must use its current DS.

The loader zeros BSS and places arguments and an empty environment on the application stack. The application starts with interrupts enabled. Its `INT 80h` calls run on the kernel stack. The last process to exit returns control to the console and releases the remaining allocations. Sync returns success because floppy writes complete synchronously and the kernel has no pending writeback.

Foreground applications share real-mode memory access with the kernel. Recovery from application faults is pending. The native libc starts with static linking.

The foreground terminal collects an edited line from the BIOS keyboard and COM1 on the kernel stack. A short read leaves the rest of that line queued for the same program. Each launch starts with an empty terminal buffer. Echo and application output use the same newline handling. The current terminal uses a fixed line discipline.

The small-model C startup calls `main` with the loader's argument and environment vectors and returns its status through `exit`. The linker gives code and data separate offsets starting at zero. Read-only constants live in the data segment so near C pointers can reach them. The static library supplies file syscall wrappers, and the native `cat` executable uses those wrappers to copy files to standard output.

The program break starts at an even offset after data and BSS. The kernel keeps it below the reserved stack area and the live interrupt frame. The C allocator takes blocks from that near heap, splits oversized free blocks, and merges adjacent ones on release. Program exit returns the entire data segment to the arena.

`execve` stages a second image while the foreground program is suspended. It loads code and data through a temporary file handle, checks the packed startup block, and rebases its argument and environment pointers in the new data segment. A failed load releases the staged image and resumes the caller. A successful load closes descriptors marked with `FD_CLOEXEC` and replaces the segments and heap. Other descriptors retain their positions. The process keeps its terminal state and return point to the console.

The native shell parses console and script input in user space. It runs external commands through `fork`, `execve`, and `waitpid`, and connects pipeline stages through ordinary file descriptors. A builtin that changes shell state runs in the shell process when used as a standalone command. Pipeline stages run in separate processes and close unused descriptors before executing.

The file table holds access flags and positions on open descriptions. Duplicated descriptors share a position, and independent opens share the current on-disk file length. MINIX writes publish replacement zones through the inode before freeing the old zones. Truncation publishes the empty inode before freeing its direct and indirect zones. Link creation writes the increased inode link count before publishing the new directory entry. Unlink clears the directory entry before lowering the link count. A rename to an unused name in the same directory rewrites one directory record. Other moves write the destination before clearing the source. When a directory changes parents, the driver also updates its dot-dot record and the parent link counts. A volume-wide reference count keeps an unlinked inode alive until the last independent open description closes. The superblock stays dirty while any zero-link inode is open, so a restart can identify volumes that need checking. An incomplete update blocks further writes on that mount. A volume already dirty at mount time requires a filesystem check before writes can resume.

Directory creation initializes the new inode and its `.` and `..` entries before adding its name to the parent. It adds a link to the parent for the child's `..` entry. Removal checks that the directory is empty and that no process holds it open or uses it as its working directory. The driver clears the parent's entry before freeing the child's inode and zones.

The installed hierarchy uses `/boot`, `/bin`, `/sbin`, `/dev`, `/etc`, `/home`, `/lib`, `/mnt`, `/root`, `/tmp`, `/usr`, `/var`, and `/opt`. Add `/proc` when process reporting has a filesystem interface.

## Graphics and the desktop

Split VGA access, drawing, window management, controls, and desktop applications. Use clipped graphics regions and invalidate exposed areas on window changes. Draw incremental updates so ordinary desktop operation can fit without a full-screen back buffer. Start with 640×480 planar graphics for the desktop and add 320×200 indexed graphics for applications.

Route input through event queues and give windows explicit focus and capture. Use class metadata and message dispatch for controls. Let several programs share read-only fonts and load their interface and bitmap resources on demand. Test keyboard navigation and overlapping windows before integrating the launcher, file manager, settings, editor, and other desktop applications.

## Networking, packages, and games

Give the network stack bounded packet and connection storage. Keep protocol implementation independent of Ethernet adapter drivers. Build package installation around staged writes and a manifest so incomplete installations can be detected and recovered. Use the same package interface from the console and desktop.

Keep the approved game port and content separate from first-party OS components. Give it native input, video, sound, timing, and file interfaces. Validate the segmented renderer and working set on the target CPU before making performance claims.

## Source layout

`Boot/` holds BIOS entry and disk loading. `Kernel/` owns the timer, scheduler, diagnostic console, and paragraph allocator. `Include/` contains shared assembly constants, `Build/` contains the kernel linker script, `Tools/` contains host build tools, and `Tests/` contains emulator regressions. Generated images, maps, and listings go under `out/`.

`Kernel/Input/Mouse/` holds the pointer service, packet decoders, and the BIOS PS/2 and COM2 serial adapters. The scheduler and display syscalls call the pointer service through its header.

`Apps/Desktop/Files/` owns folder listings and filesystem operations. `Apps/Desktop/Controls/` owns text editing state. The desktop routes input and paints the dialog while Files validates names and submits directory changes to the kernel.

Introduce `Drivers/`, `FileSystems/`, `Libraries/`, `Graphics/`, `UI/`, `Desktop/`, `Applications/`, `Utilities/`, `Network/`, `Games/`, `SDK/`, `Resources/`, and `Installed/` as the corresponding components acquire their first maintained code or build inputs.

Document assembly routines with plain semicolon comments. Describe register inputs, stack arguments, and results where the caller needs them. Use Javadoc/Doxygen blocks for C interfaces.
