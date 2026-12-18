# Cupid16 progress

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
python3 tests/at.py /path/to/86Box /path/to/roms
```

For interactive use, copy `tools/86box.cfg` and `build/cupid16.img` into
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

### Next work

- Add a rescue floppy that can start the shell and check the hard disk
  with a damaged root or missing kernel. Test both emulators.
- Only one document can be open. F2 pauses the editor. Window and shell
  session restore, scheduling and DOS handoff still need work.
- The journal assumes ordered sector writes. Drive cache reordering,
  arbitrary torn writes and checksum collisions remain unverified.
