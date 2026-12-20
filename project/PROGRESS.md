# Cupid16 progress

## 2026-12-20 | Serial mouse, shell help and source layout

Files shows an arrow when it receives input from a Microsoft serial mouse
on COM1. Click a row to select it, or double-click to open it. Edit, New
text and Terminal also take clicks. The interrupt handler queues up to
31 received bytes. The renderer keeps the saved pixels in offscreen VGA
memory and restores the background as the pointer moves.

At the prompt, `help programming` and the other topics now open in text
mode. Use Page Up, Page Down or Space and return with Esc. The pager
reads the installed guide with one sector of buffering and works while
the editor is paused or the hard disk is mounted read-only. Ctrl-C
returns 130 and cancels the rest of the command line.

- `boot/` contains the boot sectors, hard disk loader and startup code.
- `kernel/` groups the desktop, drivers, filesystem, graphics, memory,
  program loader, rescue shell and command shell.
- `lib/` contains shared string, byte and text routines. `include/`
  holds the interfaces used across subsystems.
- `apps/` keeps commands, examples and the native runtime separate.
- `tests/at/` runs the 86Box checks, `tests/qemu/` runs the QEMU
  checks and `tests/fixtures/` holds the test programs.
- `tools/` groups the image builders, instruction audit, Windows build
  launcher and 86Box profile. `docs/guest/` contains the eight shipped
  user guides.

The Windows build of `af27888` produced these SHA-256 hashes.

- `build/cupid16.img` `d7b32e726fd5cb59f4572d5bb3a510024fec783eab6af08a75ba0b42762b873f`
- `build/rescue.img` `be4e848b9fea251faa5d705e154bbe96f3203cdaef96035c676a4827870464a1`

The kernel is 30,312 bytes on disk with 17,688 bytes of zeroed data.
The 286 instruction audit passed on the boot sectors, loader, kernel,
rescue program, four native commands and heap test. The longest
tracked file is `tests/qemu/boot.py` at 1,007 lines.
All nine QEMU suites passed from a clean Windows source archive.

On an AMI 286 at 12.5 MHz with 1 MiB in 86Box 6.0, moving the host
mouse drew the guest arrow and the programming guide paged in text
mode. The BIOS reported 639 KiB conventional and the heap returned to
523,264 bytes in one block after assembling and running the example.
The Windows QEMU serial test injected packets through COM1 and
verified single and double clicks, edge clipping, restored pixels and
the switch to the terminal. The native tests paged through all eight
topics, including after Shift recovery boot and with a paused editor.
The 86Box suite also passed cold launch from Files, read-only recovery,
the 2 KiB heap case and binary redirection.

## 2026-12-20 | Conditional commands and Windows testing

This work follows `2f15fb4`. In the terminal or a saved script,
try `as /usr/src/hello.asm hello.c16 && ./hello.c16`. The shell
checks the complete line before it runs anything. It runs a
following command with `&&` after success, `||` after failure,
or a semicolon after either result. Ctrl-C stops the whole list.
The parser and script reader now live under `kernel/shell`.

- `build/cupid16.img` `6699356c027dcd35da52688cb4d1a2fe1a8e39be0e4635f8b9159e1d792d9126`
- `build/rescue.img` `2b81a78bf92749dc0090965b217667c52130a92a14136294ea60af5ac72251a6`

Windows NASM, IA-16 GCC 6.3.0, IA-16 binutils 2.39, GNU Make and
native Python built these images from a clean archive of `ae36a3b`.
The bytes matched the reference build. The PowerShell launcher uses
`%LOCALAPPDATA%\Cupid16-toolchain\prefix` and GNU Make from MSYS2.
Windows QEMU 9.2 uses a loopback QMP connection. The GNU grep tests
use binary mode to preserve CR bytes on Windows.

The installed toolchain uses `cupidthecat/gcc-ia16` at `5e93651`
and `cupidthecat/binutils-ia16` at `904e46a`. The local Windows GCC
build uses `--without-isl` and protects its `abort` macro around
the `windows.h` include in `gcc/prefix.c`. Setup notes are in
`%LOCALAPPDATA%\Cupid16-toolchain\windows-toolchain.txt`.

```powershell
.\tools\windows\build.ps1 -Target test
```

```sh
python3 tests/at/at_script.py /path/to/86Box /path/to/roms
```

- `tools/windows/build.ps1 -Target test` passed on the clean native
  Windows build, including the unchanged Bash command list, Ctrl-C,
  scripted build and disk fault injection. The committed files are
  under 2000 lines each. The longest is `tests/qemu/boot.py` at 1004.
- The 1 MiB AMI 286 in 86Box 6.0 at 12.5 MHz ran the valid build
  branch, skipped it after a rejected rebuild, and ran the previous
  program again. The BIOS reported 639 KiB conventional with
  523,264 free heap bytes and a 523,264-byte largest block when
  done. With the BIOS cap at 130 KiB, a 68,133-byte script wrote
  its pipeline counts and the conditional result with a 2 KiB heap.
- The 286 instruction checks passed. The kernel occupies 28,304
  bytes on disk and uses another 17,628 bytes of zeroed data. The
  list evaluator uses a 156-byte local stack frame and has no
  additional heap allocations.
- A benchmark copied a 127-byte string and its NUL 16,384 times
  per trial. On the same AMI 286 configuration, the C loop took
  152 BIOS ticks in both trials. The assembly loop took 94 in
  both. The new routine is 20 bytes against 25 for compiler output
  and saves a stack word. The linked kernel shrank by four bytes.

The shell's 127-byte physical line limit still applies. Next, add
bounded variable expansion and use it in a guest build script.

## 2026-12-20 | Saved shell commands

This work follows `f2ecce2`. The images have these SHA-256 hashes.

- `build/cupid16.img` `21c2eab0c37d7be43b22d6903ebada6e7e639de5ddaea104d0c07b9847214f0a`
- `build/rescue.img` `66f7887e4f894bafb318781a5a59dcc734bb3e2e172c267728562dcf3905c4ab`

Use `edit report.sh` to save a few commands, then run `sh report.sh`.
The shell runs one command or pipeline per line. `cd` lasts for the
script and `status` shows its result. The shell protects the script
file from replacement while it runs. See `docs/guest/cupid-sh.txt` for
examples and the first interpreter's syntax limits.

```sh
source ~/.config/cupid16/toolchain.sh
make -j4 test
python3 tests/at/at_script.py /path/to/86Box /path/to/roms
python3 tests/at/at_pipe.py /path/to/86Box /path/to/roms
python3 tests/at/at_rescue.py /path/to/86Box /path/to/roms /path/to/ami286.nvr
sha256sum build/cupid16.img build/rescue.img
```

- The 286 instruction checks passed. The kernel is 27,816 bytes on
  disk with another 17,628 bytes of zeroed data. The rescue program
  is 9,759 bytes. The C89 reader uses an 820-byte stack frame for
  its buffers and local state, plus saved registers and calls. It
  uses no program heap blocks.
- The full QEMU suite passed on `f2ecce2` and the script build. The
  1 MiB 486 guest ran the same command file as Bash with `pipefail`.
  The files and exit status agreed. The guest assembled and ran a
  program through the new command path. A build from a paused editor
  preserved its draft and cursor. Tests also exercised script
  checksum refusal, self-replacement, line diagnostics, read-only
  recovery and Ctrl-C before later lines could run.
- On 86Box 6.0 build 9001, the 1 MiB AMI 286 at 12.5 MHz reported
  639 KiB conventional and recovered 523,264 free heap bytes with
  a 523,264-byte largest block after a pipeline. With the BIOS
  report capped at 130 KiB, it streamed 68,113 script bytes, saved
  the pipeline's count and returned all 2,048 bytes in one gap.
  An unsupported line returned 2. The separate rescue boot restored
  a damaged kernel and cold booted the repaired disk into Files. It
  also rebuilt a damaged bitmap on a second disk.

The parser limit is 127 bytes per command line. Next, add conditional
command execution so a saved build script can run a program only after
its assembly succeeds.

## 2026-12-20 | Foreground pipelines and grep

This work follows `ce9933c`. The disk images have these SHA-256 hashes.

- `build/cupid16.img` `77eaabc1826b979cbe07f794e67e710fe7892319aeace43e57205268c0f90865`
- `build/rescue.img` `b18ee19ee919f1d9c3f3892ab50c1763ebb0702f3c69860af31f4da575be0c09`

Press F2 in Files and try `grep -F Cupid16 < Welcome.txt | wc`.
The shell runs up to four foreground commands together. Each pipe
holds up to 512 bytes. The IRQ0 handler gives native stages turns,
and Ctrl-C returns 130 and discards staged output. See
`docs/guest/cupid-sh.txt` for examples.

```sh
source ~/.config/cupid16/toolchain.sh
make -j4 test
python3 tests/at/at_pipe.py /path/to/86Box /path/to/roms
python3 tests/at/at_update.py /path/to/86Box /path/to/roms /path/to/ami286.nvr
sha256sum build/cupid16.img build/rescue.img
```

- The linked 286 instruction checks passed. The loader, kernel and
  rescue program take 1,807, 26,110 and 9,731 bytes on disk. The
  kernel uses another 17,624 bytes of zeroed data and reserves an
  8 KiB stack.
- The 1 MiB QEMU 486 suite passed on `ce9933c` and on the pipeline
  and grep build. It covered cold boot, draft recovery, disk write
  failures, pipe waits, Ctrl-C and a failed low-memory launch.
  GNU grep matched the saved search output across sector boundaries,
  including a 4 KiB line and a final line without a newline.
- 86Box 6.0 build 9001 ran an AMI 286 at 12.5 MHz with ET4000AX
  VGA, XTIDE AT and 1 MiB installed. The BIOS reported 639 KiB
  conventional. Both heap figures returned to 523,264 bytes after
  the jobs. The 286 copied 76,803 bytes through four stages, ran a
  second task during a spin loop and returned to the shell with
  Ctrl-C. Its grep output matched GNU grep byte for byte. A 4097-byte
  line returned 2 and left the previous output file intact.
- The 286 also booted the rescue floppy, installed a test kernel,
  booted the old copy with Alt, fell back after checksum damage and
  cold booted after permanent rollback.
- Capping the BIOS report at 130 KiB left a 2 KiB heap in one gap.
  The 286 refused a second program and kept the disk unchanged.
  A separate run of `echo a | wc >small` on that boot saved `1 1 2`.
- The assembly grep uses 416 bytes on disk and a 6,304-byte heap
  block. A C89 implementation built with IA-16 GCC `-Os` used 504
  and 6,384 bytes with the same 1 KiB stack reservation. Both wrote
  the same matches in QEMU. Timing and stack high-water were
  unmeasured.

The filter takes one literal phrase and caps lines at 4096 bytes.
The shell still shares the current folder across foreground stages.
Next, stream commands from a saved script and report syntax errors
with the source path and line number.

## 2026-12-18 | Native programs, guest assembly and help

Source revision `1af5d62` follows `d496de1`. The clean images have these
SHA-256 hashes.

- `build/cupid16.img` (8 MiB) `dcbf654936397cfe5eff80e3c68dd996e9f8f2c81a477fdd960c2834f25e567e`
- `build/rescue.img` (1.44 MiB) `3c71663f78aae732114f18b46182248c0b9a6b81ec69ed94e8332f317af96abe`

Use a new hard disk copy to get the programs and guides. The rescue
floppy updates just the kernel. In Files press F2 and try `help programming`.
Press Esc, then run `as /usr/src/hello.asm hello.c16`, `./hello.c16`
and `status`. The example prints a greeting and returns 7. The native
format and services are in `docs/guest/native.txt`.

In a clean Ubuntu source copy, use the IA-16 tools and the 86Box 6.0
setup described below. The floppy tests need a saved AMI configuration
with drive A set to 1.44 MB.

```sh
source ~/.config/cupid16/toolchain.sh
make -j4 test
sha256sum build/cupid16.img build/rescue.img
python3 tests/at/at_native.py /path/to/86Box /path/to/roms
python3 tests/at/at_document.py /path/to/86Box /path/to/roms
python3 tests/at/at.py /path/to/86Box /path/to/roms
python3 tests/at/at_rescue.py /path/to/86Box /path/to/roms /path/to/ami286.nvr
python3 tests/at/at_update.py /path/to/86Box /path/to/roms /path/to/ami286.nvr
```

- The loader, kernel and rescue program use 1,807, 22,468 and 9,807
  bytes on disk. The kernel also needs 13,720 bytes of zeroed data
  and reserves 8 KiB for its stack. The linked instruction checks
  include the native programs. The assembler uses 3,386 bytes on
  disk and a 25,232-byte heap block while running.
- On the 1 MiB AMI 286 at 12.5 MHz with ET4000AX and XTIDE AT, the
  BIOS reported 639 KiB conventional. Free heap and largest block both
  measured 523,264 bytes at startup and after the programs returned.
  The 67,104-byte editor test measured 521,216 bytes for each figure
  during editing and 523,264 after closing. Cold draft recovery passed.
- The 286 paged through the guide, counted 73,384 bytes, assembled and
  rebuilt hello.c16, ran it, then started the saved program from Files
  on a cold boot. The result was 7 and Files reopened. The same profile
  booted the rescue floppy, restored a damaged kernel, booted the fixed
  disk and repaired a separate bad bitmap. Install, Alt boot,
  checksum fallback and permanent rollback passed on the 286.
- The QEMU 486 suite now defaults to 1 MiB throughout. The older boot
  tests also passed with 4 MiB. The suite exercised every guide, keyboard
  input, a 68,000-byte source prefix, 32-bit seek and counts, duplicate
  handles, invalid images, full disks and a paused editor. A 2 KiB heap
  admitted wc and refused the assembler. Editing and rebuilding in the
  guest changed a return value from 12 to 18. Failed log and home writes
  left the old or new executable runnable after a cold boot.
- Shift boot on the 286 refused to start a program in read-only recovery.
  With the BIOS report capped at 130 KiB on a disposable disk, the 286
  refused the assembler and ran wc with a 2 KiB heap. Normal boot, Shift
  and the low-memory run left the disk unchanged. The guest assembler
  produced the same instruction and data bytes as NASM for hello.asm.
- The first full-disk test relied on the unused tail of the disk to
  make Welcome.txt large. Packing the guides exposed the assumption.
  The fixture now gives it indirect blocks before filling the disk.
  The one-sector save and the full-disk refusal both passed.
- In a separate timing build, assembly wc and an IA-16 GCC -Os C89
  comparison both counted 9,173 lines, 18,346 words and 73,384 bytes.
  The 286 clocked 41, 45, 45 and 41 BIOS ticks in assembly, C, C and
  assembly order, measured around program entry and return. Assembly
  took 263 bytes on disk and 2,048 in RAM. C took 576 and 2,368. Both
  reserved a 1 KiB stack. The deepest nonzero stack bytes after return
  were 24 and 58 bytes below the top. Those are lower bounds.

One program runs at a time. The assembler emits at most 16 KiB and
supports a subset of the 286. A bad program can still damage the running
system. Next, allow a child to inherit redirected input and output.
Test a file larger than a segment and keep the previous output intact
after a failed command or a full disk.

## 2026-12-18 | Kernel install, rollback and user guides

The images have these SHA-256 hashes.

- `build/cupid16.img` (8 MiB) `060c00188677d33e0cd46da1c7c93b868aa2f856c1563ab19606b88314e7671d`
- `build/rescue.img` (1.44 MiB) `37b374317d381def3e10b0dd812830668f6b8293e53c73a260522377fde052fc`

Boot the new rescue floppy and run `install` to keep a verified previous
kernel at `/boot/kernel.old`. Eject the floppy to test the new kernel.
Hold Alt while the current loader starts to try the old copy for one
boot. The loader also tries it after a read or checksum failure. The
floppy's `rollback` command makes the previous copy permanent. Repeating
an install of identical bytes preserves the rollback copy.

The loader can read boot entries from verified journal metadata before
the kernel replays it. The `C16KERN` floppy header holds the file length,
checksum and format version at byte offsets 8, 10 and 12. Install accepts
version 1. A QEMU test installed, started and rolled back the actual new
kernel on a copy of `014b3bc` with a personal file and its original loader.
The old loader needs the floppy for rollback. It predates Alt and fallback.

```sh
make -j4 test
sha256sum build/cupid16.img build/rescue.img
python3 tests/at/at_update.py /path/to/86Box /path/to/roms /path/to/ami286.nvr
```

- QEMU passed the full build and tests. At 1 MiB the update tests covered
  a failed data write, failed log and commit writes, an interrupted home
  inode write, a damaged commit record and a cold boot after interrupted
  rollback. Bad packages and a full disk left the disk unchanged.
- 86Box 6.0 with the AMI 286 at 12.5 MHz and 1 MiB installed booted the
  updated kernel, booted the previous one with Alt, fell back after a
  damaged checksum and cold booted after permanent rollback. The draft
  recovery and editing tests also passed on the 286, including resuming
  a document beyond 64 KiB after a copy in the terminal.
- The loader, kernel and rescue program occupy 1,807, 19,414 and 9,807
  bytes on disk. The linked instruction checks passed. Conventional
  memory on the 1 MiB 286 was 639 KiB. The free heap and largest gap were
  both 523,264 bytes at boot.
- Cupid-fs compares matching allocation maps and duplicate kernel data
  using 286 `repe cmpsw` plus an odd-byte check. In two trials on the
  12.5 MHz AMI 286, 4,096 comparisons of matching 512-byte buffers took
  181 BIOS ticks in C and 18 in assembly. Both routines occupy 39 bytes.
  The rescue program is 28 bytes smaller than the C update build. The
  kernel grew from 19,386 bytes at `014b3bc` to 19,414 bytes with this work.
- `README.txt` indexes the user guides for startup, Files and editing,
  the terminal, cupid-fs, memory and recovery. The shell and boot settings
  examples were exercised through a cold QEMU boot.

The loader checks data before starting a kernel. Use Alt or the rescue
floppy if a kernel hangs after it starts. Torn sectors and drive cache
reordering remain unverified. The next kernel task is a native executable
header and a shared shell and desktop launch path with an exit status.

## 2026-12-18 | Rescue floppy and offline repairs

The images from `667eb67` have these SHA-256 hashes.

- `build/cupid16.img` (8 MiB) `fc0f73281b52350ef8a3b6e2371a139ef939da9a68506d23101d57acf3fe0044`
- `build/rescue.img` (1.44 MiB) `46558e913cdb6da39624e7520c1fb076a0d4ae88f719fabbdace48f87020bfd6`

Use the Ubuntu tools and AMI settings below. The rescue and large document
tests also use Tesseract with English data to read the VGA console. The
rescue test copies an AMI CMOS file with a 1.44 MB drive A. Fresh CMOS
reported a 720 KB drive and XTIDE booted C on the first attempt.

```sh
make -j4 test
sha256sum build/cupid16.img build/rescue.img
python3 tests/at/at.py /path/to/86Box /path/to/roms
python3 tests/at/at_document.py /path/to/86Box /path/to/roms
python3 tests/at/at_rescue.py /path/to/86Box /path/to/roms /path/to/ami286.nvr
```

To boot the floppy, insert `rescue.img` in drive A and press A during XTIDE
startup. Use `fsck` to inspect the first hard disk. Use `repair` to rebuild a
bad bitmap or replay a verified transaction. Use `restore` for damaged
kernel data. The floppy checks the existing inode's size and checksum
against its backup. This build needs 39 free sectors to restore the kernel.
Eject the floppy and reboot after a successful restore.

- On the 12.5 MHz AMI 286 in 86Box 6.0, the rescue shell found a damaged
  kernel without changing the IDE disk. Restore produced the exact kernel
  bytes. A cold boot from IDE reached Files and the terminal. A separate
  run repaired a bitmap and preserved the files and inodes.
- With 1 MiB installed, the BIOS reported 639 KiB conventional memory.
  Free heap and largest gap both measured 523,264 bytes before editing,
  521,216 while editing and 523,264 after closing. The shell copied all
  67,104 original bytes while the editor waited. The editor resumed at
  the end and saved both insertions. Cold recovery of an unsaved draft passed.
- The QEMU 486 rescue tests used 1 MiB. They covered absent media, a missing
  kernel, corrupt metadata, crosslinks, a full disk, bad backups and failed
  IDE writes during repair and restore. The 4 MiB suite also passed, including
  the BIOS memory caps and the 2 KiB heap tests.
- The loader, kernel and rescue program occupy 1,418, 19,386 and 7,983
  bytes on disk. Both boot sectors and all linked programs passed the
  instruction checks. The console number printer went from 98 bytes of
  code and a 40-byte table to 40 bytes of assembly. It saves BP and up
  to 20 bytes of digits on the stack. The C version used 10 bytes before
  pushing a character. This was a size comparison. Timing was unmeasured.

Restore cannot recreate a missing kernel entry or fix a damaged directory.
A 16-bit checksum can miss corruption. The next boot task is to install
a new kernel beside the working copy and support rollback.

## 2026-12-18 | Recover an unsaved document

This revision builds on `c4965c4`. The clean 8 MiB IDE image has SHA-256
`2d7f2ad93720c64b267b2c830f8abcd298c02b63d0fd54d45f38944c6901c4f3`.
It contains two empty recovery files in /var. Keep older work disks intact.

### Build and run

Use Ubuntu with IA-16 GCC 6.3.0, binutils 2.39, NASM 2.16.01 and Python 3.
Run in a clean source copy. The 86Box check needs 86Box 6.0, its matching
ROM set, Xvfb, xauth, xdotool and Pillow. Give it the executable and ROM
directory. It uses its own display and two boots of one temporary disk.

```sh
make -j4 test
sha256sum build/cupid16.img
python3 tests/at/at.py /path/to/86Box /path/to/roms
```

For interactive use, copy `tools/86box/86box.cfg` and `build/cupid16.img` into
a new folder and run `86Box -P /path/to/folder`. With fresh CMOS press
Enter at EXIT FOR BOOT. For automatic startup, save CMOS with VGA or EGA,
keyboard installed, drive A set to 1.44 MB and both hard disks set to
Not Installed. XTIDE detects the disk. For QEMU, `make run` reuses
`build/work.img` and creates it only if absent.

In Files, F3 edits and F4 creates a document. The shell accepts `edit path`.
After a change, wait for the recovery message or press F2 for the terminal.
Type `desk` to return. After a reset, R restores the draft and D discards it.
Ctrl-S saves. F4 saves under a new name. Hold Shift at boot for read-only
recovery. A reset can lose edits made after the last successful checkpoint.

### Results

- 86Box 6.0 build 9001 ran an AMI 80286 at 12.5 MHz with 1 MiB of RAM,
  ET4000AX VGA, AT keyboard, XTIDE AT and a 128-cylinder, 4-head,
  32-sector IDE disk with RAM disk timing. Files, terminal input, a reboot,
  a hard reset and cold restart worked across the development builds.
  The automated check verified a saved insertion at the recovered cursor.
- The 286 and QEMU reported 639 KiB conventional memory. The heap had
  523,264 free bytes in one block. One insertion block uses 2,048 bytes.
  The loader occupies 1,418 bytes and the kernel 19,432 bytes on disk.
  The kernel uses 12,976 more bytes for zeroed data and reserves 8 KiB
  for the stack. The instruction audit passed. The tiny model combines
  code and data, so the linker warns about a writable executable segment.
- A separate timing kernel called each clear routine 4,096 times on a
  512-byte sector. Two rounds on the same 286 took 107 BIOS ticks each
  for C and 8 each for assembly. The assembly routine takes 25 bytes of
  code and up to 6 bytes of local stack. C takes 24 and 2. Alignment
  leaves the linked disk and RAM sizes identical.
- QEMU 8.2.2 used a 486, 4 MiB, VGA, AT keyboard, IDE write-through and
  no NIC or sound card. The suite covered boot errors, heap compaction,
  editing, shell switching, binary copies, full disks and journal replay.
  It restored a 135,168-byte file with a 2 KiB heap. One tail replacement
  needed three free sectors. An existing file could take over a complete
  draft with no free sectors.
- QEMU stopped on failed IDE writes before commit and during installation.
  Killing it before the BIOS could retry left matching text and cursor on
  cold boot. Separate tests let retries fail. Bad draft checksums opened
  read-only recovery. A changed original required Save As.

### Remaining limits

- Only one document can be open. F2 pauses the editor. Window and shell
  session restore, scheduling and DOS handoff still need work.
- The journal assumes ordered sector writes. Drive cache reordering,
  arbitrary torn writes and checksum collisions remain unverified.
