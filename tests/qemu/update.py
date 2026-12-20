"""@file Check offline kernel updates and interrupted rollback on 1 MiB guests."""
from pathlib import Path
from struct import pack_into
import tempfile

from boot import BLOCKS, ROOT, SECTOR, boot, checksum, contents, file_location, filled_image
from boot import make_image, sector

CURRENT = "boot/kernel"
PREVIOUS = "boot/kernel.old"
RESCUE = b"rescue$ "
FLOPPY = Path("build/rescue.img")
HEADER = 4 * 2 * 18 * SECTOR


def update_floppy(path):
    kernel = Path("build/kernel.bin").read_bytes()
    # Keep the whole desktop bootable while giving each build a visible banner.
    newer = kernel.replace(b"Cupid16 real mode", b"Cupid16 test mode", 1)
    newer = newer.replace(b"Type desk to return to Files.", b"Type desk to return to Tests.", 1)
    assert b"Cupid16 test mode" in newer and b"return to Tests." in newer
    raw = bytearray(FLOPPY.read_bytes())
    pack_into("<HH", raw, HEADER + 8, len(newer), checksum(newer))
    raw[HEADER + SECTOR:HEADER + SECTOR + len(newer)] = newer
    path.write_bytes(raw)
    return kernel, newer


def rescue_command(disk, command, floppy=FLOPPY, **kwargs):
    with boot(disk, floppy=floppy, ram=1, **kwargs) as vm:
        vm.wait(RESCUE)
        return vm.command(command, marker=RESCUE)


def check_boot(disk, mode, *messages):
    with boot(disk, ram=1) as vm:
        banner = vm.terminal()
        assert b"Cupid16 " + mode + b" mode" in banner, banner
        for message in messages:
            assert message in banner, banner
        assert b"639 KiB conventional" in banner, banner
        assert b"523264 bytes free, 523264 largest block" in banner, banner


def exercise(folder):
    disk = folder / "cupid16.img"
    floppy = folder / "update.img"
    original, newer = update_floppy(floppy)
    note = b"Personal files stay on the disk.\n"
    base = make_image({"note": note})
    disk.write_bytes(base)
    assert b"already installed" in rescue_command(disk, "install")
    assert b"No usable previous" in rescue_command(disk, "rollback")
    assert disk.read_bytes() == base

    assert b"Kernel installed" in rescue_command(disk, "install", floppy)
    installed = disk.read_bytes()
    assert contents(installed, CURRENT) == newer
    assert contents(installed, PREVIOUS) == original
    assert contents(installed, "home/me/note") == note
    assert b"already installed" in rescue_command(disk, "install", floppy)
    assert disk.read_bytes() == installed
    check_boot(disk, b"test")
    print("Installed and booted a different kernel. Retrying preserved the rollback copy.")

    assert b"Kernel installed" in rescue_command(disk, "install")
    replaced = disk.read_bytes()
    assert contents(replaced, CURRENT) == original
    assert contents(replaced, PREVIOUS) == newer
    assert contents(replaced, "home/me/note") == note
    check_boot(disk, b"real")

    damaged = bytearray(installed)
    _, pos = file_location(damaged, CURRENT)
    damaged[pos] ^= 1
    disk.write_bytes(damaged)
    check_boot(disk, b"real", b"Kernel checksum error", b"Booting previous kernel")
    assert disk.read_bytes() == damaged
    assert b"Rolled back kernel" in rescue_command(disk, "rollback")
    rolled_back = disk.read_bytes()
    assert contents(rolled_back, CURRENT) == original
    assert contents(rolled_back, PREVIOUS) == b""
    assert b"No usable previous" in rescue_command(disk, "rollback")
    check_boot(disk, b"real")
    assert disk.read_bytes() == rolled_back

    # After commit, the home inode still names the damaged kernel. The
    # loader must read the logged rollback before the kernel can replay it.
    disk.write_bytes(damaged)
    assert b"Disk error" in rescue_command(disk, "rollback", fail_write=3)
    pending = disk.read_bytes()
    assert pending[pos] == damaged[pos] and any(sector(pending, 2))
    check_boot(disk, b"real", b"Replayed cupid-fs journal")
    assert disk.read_bytes() == rolled_back
    print("Checksum fallback, permanent rollback and cold replay of interrupted rollback passed.")

    first_free = next(n for n in range(BLOCKS) if not sector(base, 1)[n // 8] & (1 << (n % 8)))
    for fail in (first_free + 1, 7, 2, 3):
        disk.write_bytes(base)
        result = rescue_command(disk, "install", floppy, fail_write=fail)
        assert (b"Cannot stage kernel" if fail == first_free + 1 else b"Disk error") in result
        interrupted = disk.read_bytes()
        assert bool(any(sector(interrupted, 2))) == (fail == 3)
        if fail == 3:
            bad_log = bytearray(interrupted)
            bad_log[ROOT + SECTOR * 2 + 6] ^= 1
            disk.write_bytes(bad_log)
            with boot(disk, ram=1) as vm:
                banner = vm.wait()
                assert b"Cupid16 real mode" in banner and b"Journal error" in banner, banner
            assert disk.read_bytes() == bad_log
            disk.write_bytes(interrupted)
            check_boot(disk, b"test", b"Replayed cupid-fs journal")
            assert disk.read_bytes() == installed
        else:
            check_boot(disk, b"real")
            assert contents(interrupted, CURRENT) == original
            assert disk.read_bytes() == interrupted
    print("Interrupted data, log, commit and home writes booted the expected kernel.")

    bad_floppy = folder / "bad.img"
    for offset, message in ((HEADER + 12, b"Unsupported kernel backup version"),
                            (HEADER + SECTOR, b"Damaged kernel backup")):
        raw = bytearray(floppy.read_bytes())
        raw[offset] ^= 2
        bad_floppy.write_bytes(raw)
        disk.write_bytes(base)
        assert message in rescue_command(disk, "install", bad_floppy)
        assert disk.read_bytes() == base
    full = filled_image()
    disk.write_bytes(full)
    assert b"Insufficient space" in rescue_command(disk, "install", floppy)
    assert disk.read_bytes() == full
    bad_previous = bytearray(damaged)
    _, pos = file_location(installed, PREVIOUS)
    bad_previous[pos] ^= 1
    disk.write_bytes(bad_previous)
    with boot(disk, ram=1) as vm:
        banner = vm.wait(b"Boot the rescue floppy")
        assert b"/boot/kernel\n" in banner and b"/boot/kernel.old\n" in banner
    assert b"No usable previous" in rescue_command(disk, "rollback")
    assert disk.read_bytes() == bad_previous
    print("Bad packages, a full disk and two damaged kernels left the disk unchanged.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(tmp))
