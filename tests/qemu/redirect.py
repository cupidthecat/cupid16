"""@file Check native streams, atomic output and the shell against disposable files."""
from pathlib import Path
import subprocess
import tempfile

from boot import (HOME, PROMPT, TITLE, boot, cap_ram, contents, filled_image,
                  make_image, sector)
from native import FREE, executable, status


def compare(folder, disk):
    binary = bytes(range(256)) * 300 + b"end"
    inputs = {"story": binary, "start": b"x" * 4090, "blank": b"",
              "text": b"one two\n" * 9500 + b"last"}
    raw = make_image(inputs)
    cap_ram(raw, 130)
    disk.write_bytes(raw)
    for name, data in inputs.items():
        (folder / name).write_bytes(data)
    commands = (
        'cat <story >"my copy"',
        "cat 'my copy' >> start",
        'echo "one > two" >> start',
        'cat >empty <blank',
        'cat <blank >>story',
        'cat <"my copy" >>new',
        'wc <text >counts',
    )
    with boot(disk) as vm:
        vm.terminal()
        for command in commands:
            reference = subprocess.run(["bash", "--noprofile", "--norc", "-c", command],
                                       cwd=folder, capture_output=True, check=True)
            assert not reference.stderr
            assert vm.command(command) == command.encode() + b"\n" + reference.stdout + PROMPT
            status(vm, reference.returncode)
        assert b"2048 bytes free, 2048 largest block" in vm.command("mem")
        assert b"clean" in vm.command("fsck")
    after = disk.read_bytes()
    for name in ("my copy", "start", "empty", "story", "new", "counts"):
        host = (folder / name).read_bytes()
        guest = contents(after, "home/me/" + name)
        if name == "counts":  # GNU wc pads columns to a common width.
            assert guest.split() == host.split(), (guest, host)
        else:
            assert guest == host
    with boot(disk) as vm:
        vm.terminal()
        assert b"9500 19001 76004\n" in vm.command("cat counts")
        assert b"300 601 76803\n" in vm.command("wc - <new")
        assert b"clean" in vm.command("fsck")
        assert b"Original unchanged" in vm.command("cat <new >>start")
        status(vm, 1)
        assert contents(disk.read_bytes(), "home/me/start") == (folder / "start").read_bytes()
    print("Bash comparison, binary copy, direct to indirect append, cold boot and 2 KiB heap passed")


def handles(folder, disk):
    probe = folder / "probe.bin"
    subprocess.run(["nasm", "-f", "bin", "tests/fixtures/redirect.asm", "-o", probe], check=True)
    source = bytes(65536) + bytes(range(256)) * 2
    disk.write_bytes(make_image({"probe": executable(probe.read_bytes(), zero=512),
                                 "source": source, "saved": b"keep\n"}))
    with boot(disk) as vm:
        vm.terminal()
        for arg, code in (("abort", 9), ("invalid", 1)):
            vm.command(f"./probe {arg} <source >saved")
            status(vm, code)
            assert contents(disk.read_bytes(), "home/me/saved") == b"keep\n"
        assert b"\ndiagnostic\n" in vm.command("./probe <source >saved")
        status(vm, 0)
        raw = disk.read_bytes()
        assert contents(raw, "home/me/source") == source
        assert contents(raw, "home/me/side") == source[-512:][:21]
        assert contents(raw, "home/me/saved") == source[-512:] + source[-512:][:21]
        assert b"Created" not in vm.command("as /usr/src/hello.asm hi.c16 >log")
        status(vm, 0)
        assert b"Cannot create" in vm.command("as /usr/src/hello.asm hi.c16 >log")
        status(vm, 1)
        assert b"Created hi.c16\n" in vm.command("cat log")
        assert b"Hello, Cupid16" in vm.command("./hi.c16")
        status(vm, 7)
        assert b"File in use" in vm.command("as /usr/src/hello.asm bad.c16 >./bad.c16")
        assert b"Path not found" in vm.command("cat bad.c16")
        assert FREE in vm.command("mem")
        assert b"clean" in vm.command("fsck")
    print("Duplicate input and output, 32-bit seek, nested saves, standard error and failed exits passed")


def guard(disk):
    raw = make_image({"note": b"keep\n", "max": b"m" * 135168})
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        for bad in ("wc <", "wc <>note", "wc <<note", "wc missing >note >x",
                    'cat <"note', "wc <note <note", "cat note 2>note", "cat ||| wc >note",
                    "echo x >&note", "echo >note;; echo >note", "wc <missing >note",
                    "wc note >/boot/kernel", "wc note >/var/draft.info", "wc note >/bin/wc.c16",
                    "cat missing >note", "wc note >../me", "echo lost >>max"):
            vm.command(bad)
            status(vm, 1)
        assert disk.read_bytes() == raw
        vm.command("cat - >typed", marker=b"cat - >typed\r\n")
        for key in ("h", "i", "ret"):
            vm.tap(key)
        vm.ctrl("d")
        vm.wait()
        assert b"\nhi\n" in vm.command("cat typed")
        vm.command("cat <max >copy")
        assert contents(disk.read_bytes(), "home/me/copy") == b"m" * 135168
        vm.command("cat <note >note")
        assert contents(disk.read_bytes(), "home/me/note") == b"keep\n"
        assert b"clean" in vm.command("fsck")
    disk.write_bytes(make_image())
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("f3")
        vm.wait(TITLE)
        vm.tap("x")
        vm.wait(TITLE)
        vm.tap("f2")
        vm.wait()
        assert b"open in editor" in vm.command("wc <Welcome.txt >../me/Welcome.txt")
        vm.command("wc <Welcome.txt >counts")
        assert b"1 7 44" in vm.command("cat counts")
        assert b"521216 bytes free, 521216 largest block" in vm.command("mem")
        vm.command("desk", marker=TITLE)
        vm.tap("y")
        vm.wait(TITLE)
        vm.ctrl("s")
        vm.wait(b"Saved")
    assert contents(disk.read_bytes(), "home/me/Welcome.txt").startswith(b"xyWelcome")
    print("Parser errors, reserved paths, keyboard EOF, 132 KiB and paused document passed")


def faults(disk):
    for spare in (0, 1):
        raw = filled_image(spare)
        disk.write_bytes(raw)
        with boot(disk) as vm:
            vm.terminal()
            assert b"Original unchanged" in vm.command("cat <Welcome.txt >Welcome.txt")
            status(vm, 1)
            assert b"clean" in vm.command("fsck")
        assert contents(disk.read_bytes(), "home/me/Welcome.txt") == contents(raw, "home/me/Welcome.txt")
    raw = make_image({"target": b"old\n", "src": b"binary\0\n" * 9173})
    first = sum(b.bit_count() for b in sector(raw, 1))
    for block in (first + 3, first + 144, 7, 2, 3):
        disk.write_bytes(raw)
        with boot(disk, fail_write=block) as vm:
            vm.terminal()
            output = vm.command("cat <src >target")
            assert (b"Original unchanged" if block >= first else b"Disk error") in output
            status(vm, 1)
        with boot(disk) as vm:
            assert (b"Replayed" in vm.terminal()) == (block == 3)
            assert b"clean" in vm.command("fsck")
        expected = "src" if block == 3 else "target"
        assert contents(disk.read_bytes(), "home/me/target") == contents(raw, "home/me/" + expected)
    print("Full disk and failed data, indirect table, log, commit and home writes passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        target = directory / "test.img"
        compare(directory, target)
        handles(directory, target)
        guard(target)
        faults(target)
