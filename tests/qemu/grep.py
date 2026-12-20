"""@file Compare Cupid16's fixed-string filter with GNU grep on disposable disks."""
from pathlib import Path
import subprocess
import tempfile

from boot import boot, cap_ram, contents, make_image
from native import FREE, status


def input_text():
    # An overlapping candidate crosses a sector boundary. The last line has no LF.
    return (b"x" * 510 + b"aaab\r\n" + b"skip this line\n" * 5000 +
            b"x" * 4093 + b"aab\n" + b"aa\nb\nAAB\n\n" + b"a | b\n" + b"aab\0tail aab")


def match(pattern, text):
    # Keep CR bytes on Windows, where GNU grep defaults to text mode.
    return subprocess.run(["grep", "-aFU", "--", pattern], input=text,
                          capture_output=True, check=True).stdout


def exercise(disk):
    text = input_text()
    disk.write_bytes(make_image({"story": text, "too-long": b"aab\n" + b"a" * 4097,
                                 "empty": b"", "keep": b"original\n"}))
    with boot(disk) as vm:
        vm.terminal()
        for command, pattern, name in (("grep -F aab <story >hits", "aab", "hits"),
                                        ("cat story | grep -F 'a | b' >literal", "a | b", "literal"),
                                        ("cat <story | grep -F b | cat >single", "b", "single")):
            vm.command(command)
            status(vm, 0)
            assert contents(disk.read_bytes(), "home/me/" + name) == match(pattern, text)
        for command, code, message in (
                ("grep -F absent <story >keep", 1, b"Output discarded"),
                ("grep -F aab <empty >keep", 1, b"Output discarded"),
                ("grep -F aab <too-long >keep", 2, b"line exceeds 4096 bytes"),
                ("grep -F >keep", 2, b"Usage: grep"),
                ("grep aab >keep", 2, b"Usage: grep")):
            assert message in vm.command(command)
            status(vm, code)
            assert contents(disk.read_bytes(), "home/me/keep") == b"original\n"
        assert FREE in vm.command("mem")
        assert b"clean" in vm.command("fsck")
    with boot(disk) as vm:
        vm.terminal()
        assert b"\na | b\n" in vm.command("cat literal")
        assert b"clean" in vm.command("fsck")
    print("grep matched GNU output across sectors, a 4 KiB line and a cold boot.")


def low_memory(disk):
    raw = make_image({"keep": b"original\n"})
    cap_ram(raw, 130)
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        assert b"free bytes for this program" in vm.command("grep -F Cupid <Welcome.txt >keep")
        status(vm, 126)
        assert b"2048 bytes free, 2048 largest block" in vm.command("mem")
    assert disk.read_bytes() == raw
    print("grep left the disk unchanged when only 2 KiB of heap was available.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        disk = Path(tmp) / "grep.img"
        exercise(disk)
        low_memory(disk)
