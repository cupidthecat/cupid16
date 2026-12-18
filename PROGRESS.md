# Cupid16 progress

## 2026-12-18 | Text editor and movable memory

This revision builds on `7046ee4`. The tested 8 MiB IDE image uses cupid-fs v1.
Its SHA-256 is `e901cdfff8c3de7c6903aa7a20ab2885dd1be0f621de17805d9da3f03576bb60`.

Build in Ubuntu with IA-16 GCC 6.3.0, binutils 2.39, NASM 2.16.01 and Python 3.
Run these commands in a clean source copy with the IA-16 tools on PATH.

```sh
make -j4 test
sha256sum build/cupid16.img
make run
```

The tests use disposable disks. Interactive runs reuse `build/work.img`. Keep
that disk for saved work. To boot a new build alongside it, copy the new image
to a different name and pass that path to QEMU.

```sh
cp -i build/cupid16.img build/editor.img
qemu-system-i386 -cpu 486 -m 4 -nic none -drive file=build/editor.img,format=raw,if=ide,cache=writethrough -boot c
```

In Files, Enter views a file, F3 edits it and F4 creates one. The shell accepts
`edit path`. Ctrl-S saves, F4 saves a copy and Esc closes. F2 opens a shell
with the draft in memory. Type `desk` to return. The shell can copy the saved
file and can't overwrite the open document.

### Checks

- QEMU 8.2.2 on Linux passed `make -j4 test` with a 486 CPU, 4 MiB of RAM,
  VGA, AT keyboard, IDE write-through and no NIC or sound card. Windows QEMU
  9.2.0 booted the same image and saved an edit on a disposable copy.
- The loader occupies 1,418 bytes on disk. The kernel occupies 17,208 bytes
  plus 12,788 bytes of zero-initialized storage. The linker reserves the top
  8 KiB for the kernel stack. The instruction audit passed for the boot sector,
  loader, kernel and heap test kernel. The linker reports a writable executable
  segment because the tiny model puts code and data together.
- The BIOS reported 639 KiB conventional memory. Free space and the largest
  gap were both 523,264 bytes at startup and 521,216 after the first insertion.
  A separate kernel checked ownership, lock counts, bounds, overlapping moves,
  allocation failure and the 384-range edit limit.
- Keyboard and VGA tests covered navigation, save, save as, discard, cancel,
  terminal switching and reopening after cold boot. With the BIOS memory
  count capped at 130 KiB, the guest edited a 133,104-byte file and replaced
  a byte in a 135,168-byte line. At 128 KiB it refused insertion cleanly.
- A one-byte change succeeded with one free sector. A full disk kept the
  original and the draft. Injected IDE write failures before commit left the
  old version. Failure writing the home inode after commit replayed the new
  version. A damaged commit sector forced read-only recovery.
- The first assembly copy assumed ES held the data segment. GCC used ES for
  a temporary and the loader rejected the kernel. The routine now saves ES,
  loads DS into ES for the copy and restores ES on return.

### Next work

- Add a recovery copy for unsaved text. Test a reset during the write, offer
  the last complete draft at startup and keep the saved file separate.
- The terminal pauses the editor. Scheduling, separate application images and
  concurrent file notifications still need work. A reset loses unsaved text.
- Repeat on a 286 in 86Box when a VM and firmware are available. QEMU timings
  describe this test setup only. Drive cache reordering and arbitrary torn
  writes remain unverified.
