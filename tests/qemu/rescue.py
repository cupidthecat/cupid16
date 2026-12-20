"""@file Boot the rescue floppy against disposable damaged disks."""
from pathlib import Path
from struct import pack
import tempfile

from boot import ROOT, SECTOR, boot, contents, file_location, filled_image, make_image, sector
from image import Volume

PROMPT = b"rescue$ "


def boot_rescue(disk, **kwargs):
    return boot(disk, floppy="build/rescue.img", ram=1, **kwargs)


def cmd(vm, text):
    return vm.command(text, marker=PROMPT)


with tempfile.TemporaryDirectory() as tmp:
    disk = Path(tmp) / "disk.img"
    base = make_image()
    cases = []
    broken_kernel = base.copy()
    _, pos = file_location(broken_kernel, "boot/kernel")
    broken_kernel[pos] ^= 0xff
    cases.append((broken_kernel, b"Hard disk mounted read-only", b"Check failed"))
    broken_root = base.copy()
    broken_root[ROOT + 8] = 2
    cases.append((broken_root, b"Cannot mount hard disk", b"Hard disk not mounted"))
    bad_partition = base.copy()
    bad_partition[456] = 1
    cases.append((bad_partition, b"Cannot mount hard disk", b"Hard disk not mounted"))
    bad_tree = base.copy()
    bad_tree[ROOT + 3 * SECTOR + 32] = 0
    cases.append((bad_tree, b"Hard disk mounted read-only", b"Check failed at inode 1."))
    pending = base.copy()
    pending[ROOT + 2 * SECTOR:ROOT + 2 * SECTOR + 2] = pack("<H", 0xc016)
    cases.append((pending, b"Hard disk mounted read-only", b"Invalid journal"))
    cases.append((base, b"Hard disk mounted read-only", b"cupid-fs clean"))
    for image, message, result in cases:
        disk.write_bytes(image)
        with boot_rescue(disk) as vm:
            assert message in vm.wait(PROMPT)
            assert result in cmd(vm, "fsck")
            assert result in cmd(vm, "repair")
            if image is base:
                assert b"already intact" in cmd(vm, "restore")
                assert b"Welcome.txt" in cmd(vm, "ls /home/me")
                assert b"Welcome to Cupid16" in cmd(vm, "cat /home/me/Welcome.txt")
                assert b"Unknown command" in cmd(vm, "echo lost")
        assert disk.read_bytes() == image
    with boot_rescue(None) as vm:
        assert b"Cannot mount hard disk" in vm.wait(PROMPT)
        assert b"Hard disk not mounted" in cmd(vm, "fsck")
        assert b"help mount fsck" in cmd(vm, "help")
    print("Rescue handled a missing disk, bad volume, damaged kernel and invalid journal")

    # A valid filesystem with no boot file can still hold personal files.
    volume = Volume()
    volume.insert({"boot": {}, "home": {"note": b"keep this\n"}})
    missing = base.copy()
    missing[ROOT:ROOT + len(volume.raw)] = volume.finish()
    disk.write_bytes(missing)
    with boot(disk, ram=1) as vm:
        vm.wait(b"Invalid /boot/kernel")
    with boot_rescue(disk) as vm:
        vm.wait(PROMPT)
        assert b"clean" in cmd(vm, "fsck")
        assert b"keep this" in cmd(vm, "cat /home/note")
        assert b"does not match" in cmd(vm, "restore")
    assert disk.read_bytes() == missing

    floppy = bytearray(Path("build/rescue.img").read_bytes())
    floppy[SECTOR + 19] ^= 1
    bad = Path(tmp) / "bad.img"
    bad.write_bytes(floppy)
    with boot(None, floppy=bad, ram=1) as vm:
        vm.wait(b"Cannot load rescue")

    # Two files with the same bytes must still have distinct blocks.
    crossed = make_image({"twin": b"Welcome to Cupid16. Type help for commands.\n"})
    one, _ = file_location(crossed, "home/me/Welcome.txt")
    two, _ = file_location(crossed, "home/me/twin")
    crossed[two+8:two+10] = crossed[one+8:one+10]
    disk.write_bytes(crossed)
    with boot_rescue(disk) as vm:
        vm.wait(PROMPT)
        assert b"Check failed" in cmd(vm, "repair")
    assert disk.read_bytes() == crossed

    # The bitmap loses a live sector and claims a free one.
    damaged = base.copy()
    damaged[ROOT + SECTOR + 2] ^= 1
    damaged[ROOT + 2 * SECTOR - 1] ^= 128
    disk.write_bytes(damaged)
    with boot_rescue(disk) as vm:
        banner = vm.wait(PROMPT)
        assert b"523264 bytes free, 523264 largest block" in banner, banner
        assert b"bitmap mismatch" in cmd(vm, "fsck")
        assert b"without arguments" in cmd(vm, "repair now")
        assert disk.read_bytes() == damaged
        assert b"Bitmap rebuilt" in cmd(vm, "repair")
        assert b"clean" in cmd(vm, "fsck")
    fixed = disk.read_bytes()
    log = ROOT + 7 * SECTOR
    data = ROOT + 12 * SECTOR
    assert fixed[:log] == base[:log] and fixed[data:] == base[data:]
    with boot(disk, ram=1) as vm:
        vm.terminal()
        assert b"clean" in vm.command("fsck")
        vm.command("echo recovered > note")
        assert b"\nrecovered\n" in vm.command("cat note")
    print("Floppy checksum, crosslinks, bitmap repair, cold boot and writes passed")

    for block in (7, 2, 1):
        disk.write_bytes(damaged)
        with boot_rescue(disk, fail_write=block) as vm:
            vm.wait(PROMPT)
            assert b"Repair failed" in cmd(vm, "repair")
        interrupted = disk.read_bytes()
        assert bool(any(sector(interrupted, 2))) == (block == 1)
        with boot_rescue(disk) as vm:
            vm.wait(PROMPT)
            expected = b"journal pending" if block == 1 else b"bitmap mismatch"
            assert expected in cmd(vm, "fsck")
            assert disk.read_bytes() == interrupted
            assert b"clean" in cmd(vm, "repair")
        assert disk.read_bytes() == fixed
    print("Repair resumed after failed log, commit and bitmap sector writes")

    # Restore only the matching kernel. A bad backup, another damaged
    # file or insufficient space must leave even unused sectors alone.
    disk.write_bytes(broken_kernel)
    floppy = bytearray(Path("build/rescue.img").read_bytes())
    floppy[145 * SECTOR] ^= 1
    bad.write_bytes(floppy)
    with boot(disk, floppy=bad, ram=1) as vm:
        vm.wait(PROMPT)
        assert b"Damaged kernel backup" in cmd(vm, "restore")
    assert disk.read_bytes() == broken_kernel
    full = filled_image()
    _, pos = file_location(full, "boot/kernel")
    full[pos] ^= 1
    extra = broken_kernel.copy()
    _, pos = file_location(extra, "home/me/Welcome.txt")
    extra[pos] ^= 1
    for image, error in [(full, b"Insufficient space"), (extra, b"Another file"),
                         (pending, b"Check the disk"), (damaged, b"Check the disk"),
                         (make_image(kernel_name="heap-test"), b"does not match")]:
        disk.write_bytes(image)
        with boot_rescue(disk) as vm:
            vm.wait(PROMPT)
            assert error in cmd(vm, "restore")
        assert disk.read_bytes() == image

    for block in (None, 2, 3):
        disk.write_bytes(broken_kernel)
        with boot(disk, ram=1) as vm:
            vm.wait(b"Kernel checksum error")
        with boot_rescue(disk, fail_write=block) as vm:
            vm.wait(PROMPT)
            reply = cmd(vm, "restore")
            assert (b"Disk error" if block else b"Kernel restored") in reply, reply
        if block:
            with boot_rescue(disk) as vm:
                vm.wait(PROMPT)
                if block == 2:
                    assert b"Check failed" in cmd(vm, "fsck")
                    assert b"Kernel restored" in cmd(vm, "restore")
                else:
                    assert b"journal pending" in cmd(vm, "fsck")
                    assert b"Journal replayed" in cmd(vm, "repair")
        raw = disk.read_bytes()
        assert contents(raw, "boot/kernel") == Path("build/kernel.bin").read_bytes()
        assert contents(raw, "home/me/Welcome.txt") == contents(base, "home/me/Welcome.txt")
        with boot(disk, ram=1) as vm:
            vm.terminal()
            assert b"clean" in vm.command("fsck")
    print("Kernel restore, refusal cases, interrupted installs and IDE cold boots passed")
