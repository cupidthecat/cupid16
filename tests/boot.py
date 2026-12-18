"""Boot disposable IDE disks. Send AT keys through QMP and read port E9."""
from contextlib import contextmanager
import json
from pathlib import Path
import socket
from struct import pack, unpack_from
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from image import make_image, checksum, SECTOR, START, BLOCKS

ROOT = START * SECTOR
PROMPT = b"cupid-sh$ "
KEYS = {" ": "spc", "/": "slash", ".": "dot", "\n": "ret",
        "\b": "backspace", "-": "minus", "=": "equal", ">": "dot"}


class Guest:
    def __init__(self, process, directory):
        self.log = directory / "console"
        self.process = process
        self.offset = 0
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.settimeout(5)
        until = time.monotonic() + 5
        while True:
            try:
                self.sock.connect(str(directory / "qmp"))
                break
            except (FileNotFoundError, ConnectionRefusedError):
                assert time.monotonic() < until and process.poll() is None
                time.sleep(.01)
        self.stream = self.sock.makefile("rb")
        assert "QMP" in json.loads(self.stream.readline())
        self.qmp("qmp_capabilities")
        self.qmp("cont")

    def qmp(self, name, **args):
        self.sock.sendall(json.dumps({"execute": name, "arguments": args}).encode() + b"\n")
        while True:
            reply = json.loads(self.stream.readline())
            if "event" not in reply:
                assert "return" in reply, reply
                return reply["return"]

    def wait(self, marker=PROMPT, timeout=6):
        until = time.monotonic() + timeout
        while True:
            data = self.log.read_bytes()[self.offset:]
            if marker in data:
                self.offset += data.index(marker) + len(marker)
                return data[:data.index(marker) + len(marker)].replace(b"\r", b"")
            if time.monotonic() > until or self.process.poll() is not None:
                raise AssertionError((marker, data[-400:]))
            time.sleep(.01)

    def press(self, key, down):
        self.qmp("input-send-event", events=[{"type": "key", "data": {
            "down": down, "key": {"type": "qcode", "data": key}}}])

    def tap(self, key):
        self.press(key, True)
        self.press(key, False)

    def screen(self):
        time.sleep(.08)
        path = self.log.parent / "screen.ppm"
        self.qmp("screendump", filename=str(path))
        magic, dims, depth, pixels = path.read_bytes().split(b"\n", 3)
        assert (magic, dims, depth) == (b"P6", b"640 480", b"255")
        assert len(pixels) == 640 * 480 * 3
        return pixels

    def terminal(self):
        banner = self.wait(b"cupid-desk /home/me\n")
        self.tap("f2")
        return banner + self.wait()

    def command(self, text, hold_shift=False, marker=PROMPT):
        for char in text + "\n":
            shifted = char.isupper() or char == ">" or (char == "\n" and hold_shift)
            if shifted:
                self.press("shift", True)
            key = KEYS.get(char, char.lower())
            self.press(key, True)
            self.press(key, False)
            if shifted and char != "\n":
                self.press("shift", False)
            time.sleep(.006)
        return self.wait(marker)


@contextmanager
def boot(disk):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        args = ["qemu-system-i386", "-machine", "pc", "-cpu", "486", "-m", "4",
                "-nic", "none", "-display", "none", "-serial", "none", "-boot", "c",
                "-drive", f"file={disk},format=raw,if=ide,cache=writethrough",
                "-debugcon", f"file:{path}/console", "-no-reboot", "-S",
                "-qmp", f"unix:{path}/qmp,server=on,wait=off"]
        with subprocess.Popen(args) as process:
            try:
                vm = Guest(process, path)
                try:
                    yield vm
                finally:
                    vm.stream.close()
                    vm.sock.close()
            finally:
                if process.poll() is None:
                    process.terminate()
                process.wait(timeout=5)


def cap_ram(raw, kb):
    # Only the test MBR changes the BIOS conventional memory count.
    jump = b"\xea\0\0\0\x08"
    pos = raw.index(jump, 0, 446)
    raw[pos:pos+5] = b"\xe9" + pack("<H", 400 - pos - 3) + b"\x90\x90"
    raw[400:411] = b"\xc7\x06\x13\x04" + pack("<H", kb) + jump


def run(disk):
    base = make_image()
    assert base == Path("build/cupid16.img").read_bytes()
    disk.write_bytes(base)
    with boot(disk) as vm:
        banner = vm.terminal()
        print(banner.decode())
        assert b"Cupid16 real mode" in banner
        assert b"/home/me\n" in vm.command("pwd")
        assert b"Welcome.txt\n" in vm.command("ls")
        assert b"Welcome to Cupid16." in vm.command("cat Welcome.txt")
        assert b"Path not found" in vm.command("cat welcome.txt")
        assert b"test\n" in vm.command("echo tesx\bt")
        assert b"Unknown command" in vm.command("unknown")
        vm.command("cd ../..")
        assert b"\n/\n" in vm.command("pwd")
        assert b"boot.conf\n" in vm.command("ls etc")
        assert b"bytes free" in vm.command("mem")
        banner = vm.command("reboot", hold_shift=True)
        vm.press("shift", False)
        assert b"Recovery (read-only)" in banner, banner
        assert b"\n/\n" in vm.command("pwd")
        assert b"Read-only" in vm.command("echo lost > /home/me/Welcome.txt")
    assert disk.read_bytes() == base
    print("Keyboard, directories, case and file reads passed")
    for kb in (128, 127):
        raw = base.copy()
        cap_ram(raw, kb)
        disk.write_bytes(raw)
        with boot(disk) as vm:
            if kb == 128:
                assert b"0 bytes free, 0 largest block" in vm.terminal()
                assert b"Welcome to Cupid16." in vm.command("cat Welcome.txt")
            else:
                vm.wait(b"Need 128 KiB")
    print("BIOS memory limits passed")
    inode = ROOT + 3 * SECTOR + 3 * 32
    block = unpack_from("<H", base, inode + 8)[0]
    for pos, change, expected in [
            (ROOT + 8, b"\2", b"Cannot mount cupid-fs"),
            (inode + 4, pack("<I", 65536), b"Invalid /boot/kernel"),
            (inode + 8, pack("<H", BLOCKS), b"Kernel block error"),
            (ROOT + block * SECTOR, b"\0", b"Kernel checksum error")]:
        raw = base.copy()
        raw[pos:pos+len(change)] = change
        disk.write_bytes(raw)
        with boot(disk) as vm:
            vm.wait(expected)
        assert disk.read_bytes() == raw
    print("Invalid volume, oversized kernel, invalid block and bad checksum passed")


def sector(raw, block):
    pos = ROOT + block * SECTOR
    return raw[pos:pos + SECTOR]


def contents(raw, path):
    def read(ino):
        pos = ROOT + 3 * SECTOR + ino * 32
        size, *direct, indirect, expected = unpack_from("<I8H2H", raw, pos + 4)
        if indirect:
            direct.extend(unpack_from("<256H", sector(raw, indirect)))
        data = b"".join(sector(raw, n) for n in direct if n)[:size]
        assert len(data) == size and checksum(data) == expected
        return data

    data = read(1)
    for name in path.split("/"):
        for i in range(0, SECTOR, 32):
            ino, key = unpack_from("<H30s", data, i)
            if ino and key.rstrip(b"\0") == name.encode():
                data = read(ino)
                break
        else:
            raise AssertionError(name)
    return data


def persistence(disk):
    binary = bytes(range(256)) * 300 + b"end"
    disk.write_bytes(make_image({"large": binary}))
    with boot(disk) as vm:
        vm.terminal()
        vm.command("echo old > my note")
        vm.command("cp large other")
        assert b"clean" in vm.command("fsck")
        assert b"Original unchanged" in vm.command("echo bad > /boot/kernel")
    before = disk.read_bytes()
    assert contents(before, "home/me/other") == binary
    with boot(disk) as vm:
        vm.terminal()
        assert b"\nold\n" in vm.command("cat my note")
        vm.command("echo new > my note")
        assert b"\nnew\n" in vm.command("cat my note")
    after = disk.read_bytes()
    assert contents(after, "home/me/my note") == b"new\n"
    print("Cold boot, replace, protected kernel and 76,803-byte binary copy passed")

    # Use the guest's actual journal payload. Reconstruct a power cut after
    # data writes, then after the commit record and one metadata sector.
    staged = bytearray(after)
    for n in (1, 3, 4, 5, 6):
        pos = ROOT + n * SECTOR
        staged[pos:pos+SECTOR] = sector(before, n)
    disk.write_bytes(staged)
    with boot(disk) as vm:
        vm.terminal()
        assert b"\nold\n" in vm.command("cat my note")
    pos = ROOT + 2 * SECTOR
    value = checksum(staged[ROOT+7*SECTOR:ROOT+12*SECTOR])
    staged[pos:pos+6] = pack("<3H", 0xc016, value, value ^ 65535)
    staged[pos-SECTOR:pos] = sector(after, 1)
    disk.write_bytes(staged)
    with boot(disk) as vm:
        assert b"Replayed" in vm.terminal()
        assert b"\nnew\n" in vm.command("cat my note")
        assert b"clean" in vm.command("fsck")
    assert disk.read_bytes() == after
    staged[ROOT+7*SECTOR] ^= 1
    disk.write_bytes(staged)
    with boot(disk) as vm:
        banner = vm.wait()
        assert b"Journal error" in banner and b"read-only" in banner
        assert b"Read-only" in vm.command("echo x > /home/me/unsafe")
    assert disk.read_bytes() == staged
    print("Uncommitted data, partial metadata replay and corrupt journal passed")


def full_disk(disk):
    empty = make_image()
    available = BLOCKS - sum(b.bit_count() for b in sector(empty, 1))
    extra = {}
    while available:
        size = min(265, available)
        if size == 9:
            size = 8
        extra[str(len(extra))] = bytes((size - (size > 8)) * SECTOR)
        available -= size
    # Keep room for one more directory entry by filling the last sectors
    # in a file already present on the volume.
    if len(extra) > 15:
        tail = extra.pop("15")
        extra["Welcome.txt"] = b"old\n" + tail
    raw = make_image(extra)
    assert sector(raw, 1) == b"\xff" * SECTOR
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        assert b"clean" in vm.command("fsck")
        assert b"Original unchanged" in vm.command("echo lost > Welcome.txt")
        assert b"clean" in vm.command("fsck")
    assert disk.read_bytes() == raw
    print("Full disk preserved original file")


def graphical(disk):
    disk.write_bytes(make_image({"pages": b"a" * 1020 + b"b" * 1020}))
    home = b"cupid-desk /home/me\n"
    with boot(disk) as vm:
        vm.wait(home)
        initial = vm.screen()
        assert len(set(initial)) >= 3
        vm.tap("ret")
        vm.wait(b"Viewing Welcome.txt\n")
        assert vm.screen() != initial
        vm.tap("esc")
        vm.wait(home)
        assert vm.screen() == initial
        vm.tap("down")
        vm.tap("ret")
        vm.wait(b"Viewing pages\n")
        page = vm.screen()
        vm.tap("pgdn")
        vm.wait(b"Viewing pages\n")
        assert vm.screen() != page
        vm.tap("pgup")
        vm.wait(b"Viewing pages\n")
        assert vm.screen() == page
        vm.tap("esc")
        vm.wait(home)
        vm.tap("backspace")
        vm.wait(b"cupid-desk /home\n")
        vm.tap("ret")
        vm.wait(home)
        vm.tap("f2")
        vm.wait()
        vm.command("echo first > new")
        vm.command("desk", marker=home)
        assert vm.screen() != initial
        vm.tap("f2")
        vm.wait()
        vm.command("echo shell > /etc/boot.conf")
        banner = vm.command("reboot")
        assert b"Cupid16 real mode" in banner and b"cupid-desk" not in banner
        vm.command("echo invalid > /etc/boot.conf")
        assert b"Invalid /etc/boot.conf" in vm.command("reboot")
        assert b"Read-only" in vm.command("echo desk > /etc/boot.conf")
    print("VGA folders, viewer paging, terminal, new file and boot settings passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        disk = Path(tmp) / "test.img"
        run(disk)
        persistence(disk)
        full_disk(disk)
        graphical(disk)
