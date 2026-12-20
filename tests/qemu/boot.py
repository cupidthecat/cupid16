"""@file Boot disposable disks. Send AT keys through QMP and read port E9."""
from contextlib import contextmanager
import json
from pathlib import Path
import socket
from struct import pack, unpack_from
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "images"))
from image import make_image, checksum, SECTOR, START, BLOCKS

ROOT = START * SECTOR
PROMPT = b"cupid-sh$ "
KEYS = {" ": "spc", "/": "slash", ".": "dot", "\n": "ret",
        "\b": "backspace", "-": "minus", "=": "equal", ">": "dot", "<": "comma",
        "'": "apostrophe", '"': "apostrophe", "|": "backslash", "&": "7", ";": "semicolon",
        "$": "4", "{": "bracket_left", "}": "bracket_right", ":": "semicolon"}


class Guest:
    def __init__(self, process, directory, address):
        self.log = directory / "console"
        self.process = process
        self.offset = 0
        self.sock = socket.socket(socket.AF_INET if isinstance(address, tuple) else socket.AF_UNIX)
        self.sock.settimeout(5)
        until = time.monotonic() + 5
        while True:
            try:
                self.sock.connect(address)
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

    def ctrl(self, key):
        self.press("ctrl", True)
        self.tap(key)
        self.press("ctrl", False)

    def screenshot(self):
        time.sleep(.08)
        path = self.log.parent / "screen.ppm"
        self.qmp("screendump", filename=str(path))
        return path.read_bytes().split(b"\n", 3)

    def screen(self):
        magic, dims, depth, pixels = self.screenshot()
        assert (magic, dims, depth) == (b"P6", b"640 480", b"255")
        assert len(pixels) == 640 * 480 * 3
        return pixels

    def terminal(self):
        banner = self.wait(b"cupid-desk /home/me\n")
        self.tap("f2")
        return banner + self.wait()

    def command(self, text, hold_shift=False, marker=PROMPT):
        for char in text + "\n":
            shifted = char.isupper() or char in '<>"|&${}:' or (char == "\n" and hold_shift)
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
def boot(disk, fail_write=None, stop_on_error=False, floppy=None, ram=1, serial="none", rtc=None):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        if sys.platform == "win32":
            # Windows Python has no Unix socket family. Limit QMP to loopback.
            with socket.socket() as listener:
                listener.bind(("127.0.0.1", 0))
                address = listener.getsockname()
            transport = f"tcp:{address[0]}:{address[1]}"
        else:
            address = str(path / "qmp")
            transport = f"unix:{address}"
        if disk is not None:
            disk = Path(disk).resolve()
        if floppy:
            floppy = Path(floppy).resolve()
        if fail_write is not None:
            config = path / "fault.conf"
            config.write_text('[inject-error]\nevent = "write_aio"\niotype = "write"\nerrno = "5"\n'
                              f'sector = "{START + fail_write}"\n')
            # Keep the config name relative so a Windows drive colon cannot
            # be mistaken for the end of the blkdebug config argument.
            disk = f"blkdebug:{config.name}:{disk}"
        errors = "stop" if stop_on_error else "report"
        args = ["qemu-system-i386", "-machine", "pc", "-cpu", "486", "-m", str(ram),
                "-nic", "none", "-display", "none", "-serial", serial, "-boot", "a" if floppy else "c",
                "-debugcon", f"file:{path}/console", "-no-reboot", "-S",
                "-qmp", f"{transport},server=on,wait=off"]
        if disk is not None:
            args += ["-drive", f"file={disk},format=raw,if=ide,cache=writethrough,werror={errors}"]
        if floppy:
            args += ["-drive", f"file={floppy},format=raw,if=floppy,readonly=on"]
        if rtc:
            args += ["-rtc", "base=" + rtc]
        with subprocess.Popen(args, cwd=path) as process:
            try:
                vm = Guest(process, path, address)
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
        assert b"disabled in recovery" in vm.command("edit /home/me/Welcome.txt")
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


def filled_image(spare=0):
    # Always give the editor both direct and indirect blocks. The size
    # of /bin and the manuals changes how many filler files we need.
    extra = {"Welcome.txt": b"old\n" + bytes(128 * SECTOR)}
    empty = make_image(extra)
    available = BLOCKS - spare - sum(b.bit_count() for b in sector(empty, 1))
    while available:
        size = min(265, available)
        if size == 9:
            size = 8
        extra[str(len(extra) - 1)] = bytes((size - (size > 8)) * SECTOR)
        available -= size
    raw = make_image(extra)
    assert sum(b.bit_count() for b in sector(raw, 1)) == BLOCKS - spare
    return raw


def full_disk(disk):
    # Replacing a byte in the first direct block should leave every
    # other sector in place, including the indirect pointer table.
    raw = filled_image(1)
    old = contents(raw, "home/me/Welcome.txt")
    assert len(old) > 8 * SECTOR
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("f3")
        vm.wait(b"Editing Welcome.txt\n")
        for key in ("delete", "x"):
            vm.tap(key)
            vm.wait(b"Editing Welcome.txt\n")
        vm.ctrl("s")
        vm.wait(b"Saved\n")
        vm.tap("esc")
        vm.wait(HOME)
        vm.tap("f2")
        vm.wait()
        assert b"clean" in vm.command("fsck")
    assert contents(disk.read_bytes(), "home/me/Welcome.txt") == b"x" + old[1:]
    print("One free sector was enough to replace a byte in a direct block")
    raw = filled_image()
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        assert b"clean" in vm.command("fsck")
        vm.command("desk", marker=HOME)
        vm.tap("f3")
        vm.wait(b"Editing Welcome.txt\n")
        vm.tap("x")
        vm.wait(b"Editing Welcome.txt\n")
        dirty = vm.screen()
        vm.tap("esc")
        vm.wait(b"Save changes?")
        vm.tap("y")
        vm.wait(b"Original unchanged.")
        vm.wait(b"Editing Welcome.txt\n")
        vm.tap("esc")
        vm.wait(b"Save changes?")
        vm.tap("esc")
        vm.wait(b"Editing Welcome.txt\n")
        assert dirty == vm.screen()
        vm.tap("esc")
        vm.wait(b"Save changes?")
        vm.tap("n")
        vm.wait(HOME)
        vm.tap("f2")
        vm.wait()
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


HOME = b"cupid-desk /home/me\n"


def editor(disk):
    disk.write_bytes(make_image())
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("f4")
        vm.wait(b"Filename\n")
        vm.command("Welcome.txt", marker=b"Choose a different name.")
        vm.tap("esc")
        vm.wait(HOME)
        vm.tap("f4")
        vm.wait(b"Filename\n")
        title = b"Editing my file\n"
        vm.command("my file", marker=title)
        empty = vm.screen()
        for key in ("a", "c", "left", "b", "right", "ret", "d", "e",
                    "backspace", "x", "left", "delete", "f"):
            vm.tap(key)
            vm.wait(title)
        assert vm.screen() != empty
        vm.tap("esc")
        vm.wait(b"Save changes?")
        vm.tap("esc")
        vm.wait(title)
        vm.ctrl("s")
        vm.wait(b"Saved\n")
        vm.wait(title)
        vm.tap("up")
        vm.wait(title)
        vm.tap("home")
        vm.wait(title)
        vm.tap("z")
        vm.wait(title)
        vm.tap("f4")
        vm.wait(b"Filename\n")
        vm.command("second", marker=b"Saved\n")
        vm.wait(b"Editing second\n")
        vm.tap("x")
        vm.wait(b"Editing second\n")
        vm.tap("esc")
        vm.wait(b"Save changes?")
        vm.tap("n")
        vm.wait(HOME)
        vm.tap("f2")
        vm.wait()
        assert b"clean" in vm.command("fsck")
        assert b"523264 bytes free, 523264 largest block" in vm.command("mem")
    raw = disk.read_bytes()
    assert contents(raw, "home/me/my file") == b"abc\ndf"
    assert contents(raw, "home/me/second") == b"zabc\ndf"
    with boot(disk) as vm:
        vm.terminal()
        assert b"\nzabc\ndf" in vm.command("cat second")
    print("Create, navigation, edit, cancel, save, save as, discard and cold boot passed")


def large_edit(disk):
    # Keep only one insertion block available, even with a 130 KiB document.
    data = b"0123456789\n" * 12100 + b"tail"
    raw = make_image({"story": data})
    cap_ram(raw, 130)
    disk.write_bytes(raw)
    with boot(disk) as vm:
        assert b"2048 bytes free, 2048 largest block" in vm.wait(HOME)
        vm.tap("down")
        vm.tap("ret")
        vm.wait(b"Viewing story\n")
        vm.tap("f3")
        title = b"Editing story\n"
        vm.wait(title)
        first = vm.screen()
        vm.ctrl("end")
        vm.wait(title)
        assert first != vm.screen()
        for key in ("left", "backspace", "z"):
            vm.tap(key)
            vm.wait(title)
        vm.ctrl("home")
        vm.wait(title)
        vm.tap("a")
        vm.wait(title)
        vm.tap("esc")
        vm.wait(b"Save changes?")
        vm.tap("y")
        vm.wait(HOME)
        vm.tap("f2")
        vm.wait()
        assert b"2048 bytes free, 2048 largest block" in vm.command("mem")
        assert b"clean" in vm.command("fsck")
    assert contents(disk.read_bytes(), "home/me/story") == b"a" + data[:-2] + b"zl"
    raw = make_image()
    cap_ram(raw, 128)
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("f3")
        vm.wait(b"Editing Welcome.txt\n")
        vm.tap("a")
        vm.wait(b"Need 2048 free bytes")
        vm.tap("esc")
        vm.wait(HOME)
    assert disk.read_bytes() == raw
    print("133,104-byte edit with 2 KiB free and refusal with no heap passed")


def edit_and_copy(disk):
    data = b"0123456789\n" * 6100 + b"tail"
    raw = make_image({"story": data})
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("down")
        vm.tap("f3")
        title = b"Editing story\n"
        vm.wait(title)
        vm.ctrl("end")
        vm.wait(title)
        vm.tap("x")
        vm.wait(title)
        draft = vm.screen()
        vm.tap("f2")
        vm.wait()
        assert b"521216 bytes free, 521216 largest block" in vm.command("mem")
        assert b"open in editor" in vm.command("echo lost > ../me/story")
        assert b"Close the document" in vm.command("reboot")
        vm.command("cp story backup")
        vm.command("cd /tmp")
        vm.command("desk", marker=title)
        assert draft == vm.screen()
        vm.tap("y")
        vm.wait(title)
        vm.ctrl("s")
        vm.wait(b"Saved\n")
        vm.wait(title)
        vm.tap("esc")
        vm.wait(HOME)
        vm.tap("f2")
        vm.wait()
        assert b"/home/me\n" in vm.command("pwd")
        assert b"backup\n" in vm.command("ls")
        assert b"clean" in vm.command("fsck")
    after = disk.read_bytes()
    assert contents(after, "home/me/backup") == data
    assert contents(after, "home/me/story") == data + b"xy"
    # Read the real inode and compare physical block numbers across the save.
    def blocks(image):
        entries = contents(image, "home/me")
        ino = next(unpack_from("<H", entries, i)[0] for i in range(0, SECTOR, 32)
                   if entries[i+2:i+8] == b"story\0")
        pos = ROOT + 3 * SECTOR + ino * 32
        direct = unpack_from("<9H", image, pos + 8)
        rest = unpack_from("<256H", sector(image, direct[-1]))
        return list(direct[:-1]) + [block for block in rest if block]

    old, new = blocks(raw), blocks(after)
    assert old[:-1] == new[:-1] and old[-1] != new[-1]
    print(f"Terminal preserved draft and cursor, copied saved file and reused {len(old)-1} sectors")


def max_document(disk):
    data = b"a" * (264 * SECTOR)
    raw = make_image({"huge": data})
    cap_ram(raw, 130)
    disk.write_bytes(raw)
    title = b"Editing huge\n"
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("down")
        vm.tap("f3")
        vm.wait(title)
        vm.tap("x")
        vm.wait(b"File full (132 KiB)")
        vm.wait(title)
        vm.ctrl("end")
        vm.wait(title)
        for key in ("home", "up", "delete", "z"):
            vm.tap(key)
            vm.wait(title)
        vm.ctrl("s")
        vm.wait(b"Saved\n")
        vm.wait(title)
        vm.tap("esc")
        vm.wait(HOME)
    pos = (len(data) // 60 - 1) * 60
    assert contents(disk.read_bytes(), "home/me/huge") == data[:pos] + b"z" + data[pos+1:]
    print("Maximum file, long line navigation and same-size replacement passed")


def shell_editor(disk):
    disk.write_bytes(make_image())
    with boot(disk) as vm:
        vm.terminal()
        assert b"Cannot read directory" in vm.command("edit /missing/f")
        assert b"Cannot open file" in vm.command("edit /usr/src")
        name = b"Editing first file\n"
        vm.command("edit /usr/src/first file", marker=name)
        vm.tap("a")
        vm.wait(name)
        vm.tap("f2")
        vm.wait()
        assert b"/usr/src\n" in vm.command("pwd")
        assert b"Close the document" in vm.command("edit more")
        vm.command("desk", marker=name)
        vm.tap("esc")
        vm.wait(b"Save changes?")
        vm.tap("y")
        vm.wait()
        assert b"/home/me\n" in vm.command("pwd")
        vm.command("edit /usr/src/first file", marker=name)
        vm.tap("end")
        vm.wait(name)
        vm.tap("b")
        vm.wait(name)
        vm.ctrl("s")
        vm.wait(b"Saved\n")
        vm.tap("esc")
        vm.wait()
        assert b"clean" in vm.command("fsck")
    assert contents(disk.read_bytes(), "usr/src/first file") == b"ab"
    print("Shell launch, working folder, nested edit guard and reopen passed")


RECOVER = b"R  Recover     D  Discard"
TITLE = b"Editing Welcome.txt\n"


def check_empty(raw):
    assert contents(raw, "var/draft") == contents(raw, "var/draft.info") == b""


def make_draft(disk):
    raw = make_image()
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("f3")
        vm.wait(TITLE)
        for key in ("x", "y", "left"):
            vm.tap(key)
            vm.wait(TITLE)
        vm.wait(b"Recovery copy updated.")
        vm.wait(TITLE)
        # Stop the VM with the editor still open.
    saved = disk.read_bytes()
    original = contents(raw, "home/me/Welcome.txt")
    assert contents(saved, "home/me/Welcome.txt") == original
    assert contents(saved, "var/draft") == b"xy" + original
    assert unpack_from("<HHI", contents(saved, "var/draft.info")) == (1, 0, 1)
    return saved


def recover(disk):
    saved = make_draft(disk)
    original = contents(saved, "home/me/Welcome.txt")
    with boot(disk) as vm:
        assert b"/home/me/Welcome.txt\n" in vm.wait(RECOVER)
        vm.tap("r")
        assert b"Draft recovered" in vm.wait(TITLE)
        vm.tap("z")
        vm.wait(TITLE)
        vm.tap("f2")
        vm.wait()
        assert b"Reserved" in vm.command("echo gone > /var/draft")
        assert b"Reserved" in vm.command("cp Welcome.txt /var/draft.info")
        vm.command("cp Welcome.txt copy")
        vm.command("desk", marker=TITLE)
        vm.tap("a")
        vm.wait(TITLE)
        vm.ctrl("s")
        vm.wait(b"Saved\n")
    after = disk.read_bytes()
    assert contents(after, "home/me/Welcome.txt") == b"xzay" + original
    assert contents(after, "home/me/copy") == original
    check_empty(after)
    with boot(disk) as vm:
        vm.terminal()
        assert b"clean" in vm.command("fsck")
    disk.write_bytes(saved)
    with boot(disk) as vm:
        vm.wait(RECOVER)
        vm.tap("d")
        vm.wait(HOME)
    check_empty(disk.read_bytes())
    assert contents(disk.read_bytes(), "home/me/Welcome.txt") == original
    print("Idle checkpoint, cold restore, cursor, reserved names, save and discard passed")
    return saved


def power_cut(disk, saved):
    # Pause on the failing IDE command, before the BIOS can retry the
    # write or return an error. Boot the partially installed disk cold.
    for block in (2, 3):
        disk.write_bytes(saved)
        with boot(disk, fail_write=block, stop_on_error=True) as vm:
            vm.wait(RECOVER)
            vm.tap("r")
            vm.wait(TITLE)
            vm.tap("m")
            vm.wait(TITLE)
            vm.tap("f2")
            until = time.monotonic() + 6
            while vm.qmp("query-status")["status"] != "io-error":
                assert time.monotonic() < until, vm.log.read_bytes()[-250:]
                time.sleep(.02)
            assert b"Disk error" not in vm.log.read_bytes()
            vm.process.kill()
            vm.process.wait(timeout=5)
        pending = disk.read_bytes()
        assert bool(any(sector(pending, 2))) == (block == 3)
        with boot(disk) as vm:
            assert (b"Replayed" in vm.wait(RECOVER)) == (block == 3)
        raw = disk.read_bytes()
        original = contents(saved, "home/me/Welcome.txt")
        assert contents(raw, "home/me/Welcome.txt") == original
        assert contents(raw, "var/draft") == (b"xmy" if block == 3 else b"xy") + original
        assert unpack_from("<I", contents(raw, "var/draft.info"), 4)[0] == (2 if block == 3 else 1)
    print("Power cuts before commit and during home writes retained matching text and cursor")


def draft_faults(disk, saved):
    # Stop after all BIOS retries fail. The journal marker must cover both
    # files, including an update that changes only the cursor and one byte.
    original = contents(saved, "home/me/Welcome.txt")
    for block in (7, 2, 3):
        disk.write_bytes(saved)
        with boot(disk, fail_write=block) as vm:
            vm.wait(RECOVER)
            vm.tap("r")
            vm.wait(TITLE)
            vm.tap("z")
            vm.wait(TITLE)
            vm.tap("f2")
            vm.wait(b"Disk error")
        with boot(disk) as vm:
            assert (b"Replayed" in vm.wait(RECOVER)) == (block == 3)
            vm.tap("r")
            vm.wait(TITLE)
            vm.tap("a")
            vm.wait(TITLE)
            vm.ctrl("s")
            vm.wait(b"Saved\n")
        after = disk.read_bytes()
        prefix = b"xzay" if block == 3 else b"xay"
        assert contents(after, "home/me/Welcome.txt") == prefix + original
        check_empty(after)

    # An interrupted Save must never pair a new original with a stale draft.
    for block in (2, 3):
        disk.write_bytes(saved)
        with boot(disk, fail_write=block) as vm:
            vm.wait(RECOVER)
            vm.tap("r")
            vm.wait(TITLE)
            vm.ctrl("s")
            vm.wait(b"Disk error")
        with boot(disk) as vm:
            vm.wait(RECOVER if block == 2 else HOME)
        after = disk.read_bytes()
        if block == 2:
            assert contents(after, "var/draft") == b"xy" + original
            assert contents(after, "home/me/Welcome.txt") == original
        else:
            check_empty(after)
            assert contents(after, "home/me/Welcome.txt") == b"xy" + original
    print("Failed draft updates and interrupted Save recovered consistent versions")


def file_location(raw, path):
    directory, name = path.rsplit("/", 1)
    entries = contents(raw, directory)
    for i in range(0, SECTOR, 32):
        ino, key = unpack_from("<H30s", entries, i)
        if ino and key.rstrip(b"\0") == name.encode():
            pos = ROOT + 3 * SECTOR + ino * 32
            block = unpack_from("<H", raw, pos + 8)[0]
            return pos, ROOT + block * SECTOR
    raise AssertionError(path)


def damaged_draft(disk, saved):
    for path in ("var/draft", "var/draft.info"):
        raw = bytearray(saved)
        _, pos = file_location(raw, path)
        raw[pos] ^= 1
        disk.write_bytes(raw)
        with boot(disk) as vm:
            assert b"Cannot recover draft" in vm.wait()
            assert b"Read-only" in vm.command("echo no > /tmp/test")
        assert disk.read_bytes() == raw
    raw = bytearray(saved)
    ino, pos = file_location(raw, "home/me/Welcome.txt")
    original = contents(raw, "home/me/Welcome.txt")
    edited = b"!" + original[1:]
    raw[pos:pos+len(edited)] = edited
    raw[ino+26:ino+28] = pack("<H", checksum(edited))
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.wait(RECOVER)
        vm.tap("r")
        assert b"File changed" in vm.wait(TITLE)
        vm.ctrl("s")
        assert b"File changed" in vm.wait(TITLE)
        vm.tap("f4")
        vm.wait(b"Filename\n")
        vm.command("separate", marker=b"Saved\n")
    raw = disk.read_bytes()
    check_empty(raw)
    assert contents(raw, "home/me/Welcome.txt") == edited
    assert contents(raw, "home/me/separate") == b"xy" + original
    print("Damaged draft and metadata opened read-only. Changed original required Save As")


def tight_draft(disk):
    title = b"Editing 0\n"
    # A maximum file takes 264 data sectors, one indirect table and one
    # sector for the draft record. Leave three more for one tail update.
    for spare in (266, 269):
        raw = filled_image(spare)
        disk.write_bytes(raw)
        original = contents(raw, "home/me/0")
        assert len(original) == 264 * SECTOR
        with boot(disk) as vm:
            vm.wait(HOME)
            vm.tap("down")
            vm.tap("f3")
            vm.wait(title)
            vm.ctrl("end")
            vm.wait(title)
            for key in ("backspace", "x"):
                vm.tap(key)
                vm.wait(title)
            vm.tap("f2")
            vm.wait(timeout=15)
            vm.command("desk", marker=title)
            for key in ("backspace", "y"):
                vm.tap(key)
                vm.wait(title)
            vm.tap("f2")
            assert (b"Draft update failed" in vm.wait(timeout=15)) == (spare == 266)
        after = disk.read_bytes()
        expected = original[:-1] + (b"x" if spare == 266 else b"y")
        assert contents(after, "home/me/0") == original
        assert contents(after, "var/draft") == expected
        location = file_location(after, "var/draft")[1]
        with boot(disk) as vm:
            vm.wait(RECOVER)
            vm.tap("r")
            vm.wait(title)
            vm.ctrl("s")
            vm.wait(b"Saved\n", timeout=15)
        after = disk.read_bytes()
        check_empty(after)
        assert file_location(after, "home/me/0")[1] == location
        assert contents(after, "home/me/0") == expected
    print("Zero free sectors preserved and saved the last draft. Three updated its tail")


def new_draft(disk):
    disk.write_bytes(make_image())
    name = b"Editing blank page\n"
    with boot(disk) as vm:
        vm.terminal()
        vm.command("edit /usr/src/blank page", marker=name)
        for key in ("q", "backspace"):
            vm.tap(key)
            vm.wait(name)
        vm.tap("f2")
        vm.wait()
    raw = disk.read_bytes()
    assert contents(raw, "var/draft") == b"" and contents(raw, "var/draft.info")
    assert b"blank page" not in contents(raw, "usr/src")
    with boot(disk) as vm:
        assert b"/usr/src/blank page" in vm.wait(RECOVER)
        vm.tap("r")
        vm.wait(name)
        vm.tap("f2")
        vm.wait()
        assert b"/usr/src\n" in vm.command("pwd")
        vm.command("desk", marker=name)
        vm.tap("q")
        vm.wait(name)
        vm.ctrl("s")
        vm.wait(b"Saved\n")
        vm.tap("esc")
        vm.wait(HOME)
    raw = disk.read_bytes()
    assert contents(raw, "usr/src/blank page") == b"q"
    check_empty(raw)
    print("Empty draft, new unsaved filename and working folder recovered")


def large_draft(disk):
    data = bytes(range(256)) * 528
    raw = make_image({"max": data})
    cap_ram(raw, 130)
    disk.write_bytes(raw)
    title = b"Editing max\n"
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("down")
        vm.tap("f3")
        vm.wait(title)
        vm.ctrl("end")
        vm.wait(title)
        for k in ("backspace", "z"):
            vm.tap(k)
            vm.wait(title)
        vm.tap("f2")
        vm.wait()
    raw = disk.read_bytes()
    assert contents(raw, "home/me/max") == data
    assert contents(raw, "var/draft") == data[:-1] + b"z"
    with boot(disk) as vm:
        vm.wait(RECOVER)
        vm.tap("r")
        vm.wait(title)
        vm.tap("backspace")
        vm.wait(title)
        vm.tap("b")
        vm.wait(title)
        vm.tap("f4")
        vm.wait(b"Filename\n")
        vm.command("copy", marker=b"Saved\n")
    raw = disk.read_bytes()
    assert contents(raw, "home/me/max") == data
    assert contents(raw, "home/me/copy") == data[:-1] + b"b"
    check_empty(raw)
    print("Recovered all 135,168 bytes and the 32-bit cursor with a 2 KiB heap")


def write_faults(disk):
    # Fail each BIOS retry. The journal payload, commit marker and home
    # inode writes must produce different results after a cold boot.
    for sector_no in (7, 2, 3):
        raw = make_image()
        disk.write_bytes(raw)
        with boot(disk, fail_write=sector_no) as vm:
            vm.wait(HOME)
            vm.tap("f3")
            vm.wait(b"Editing Welcome.txt\n")
            vm.tap("x")
            vm.wait(b"Editing Welcome.txt\n")
            vm.ctrl("s")
            vm.wait(b"Disk error. Reboot to check the journal.")
            vm.tap("esc")
            vm.wait(b"Save changes?")
            vm.tap("n")
            vm.wait(HOME)
            vm.tap("f2")
            vm.wait()
            assert b"Read-only" in vm.command("echo unsafe > x")
        pending = disk.read_bytes()
        committed = sector_no == 3
        assert bool(any(sector(pending, 2))) == committed
        if committed:
            # A torn or damaged commit sector must never authorize replay.
            broken = bytearray(pending)
            broken[ROOT + 3 * SECTOR - 1] ^= 1
            disk.write_bytes(broken)
            with boot(disk) as vm:
                assert b"Journal error" in vm.wait()
            assert disk.read_bytes() == broken
            disk.write_bytes(pending)
        with boot(disk) as vm:
            assert (b"Replayed" in vm.terminal()) == committed
            assert b"clean" in vm.command("fsck")
        prefix = b"x" if committed else b""
        expected = prefix + contents(raw, "home/me/Welcome.txt")
        assert contents(disk.read_bytes(), "home/me/Welcome.txt") == expected
    print("IDE errors during journal, commit and inode writes recovered on cold boot")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        disk = Path(tmp) / "test.img"
        disk.write_bytes(make_image(kernel_name="heap-test"))
        with boot(disk) as vm:
            vm.wait(b"Heap passed")
            vm.wait(b"Document passed")
        assert contents(disk.read_bytes(), "home/me/bytes") == bytes(range(256)) * 32
        print("Heap locks, bounds, compaction, 8 KiB insertions and range limit passed")
        run(disk)
        persistence(disk)
        full_disk(disk)
        graphical(disk)
        editor(disk)
        large_edit(disk)
        edit_and_copy(disk)
        max_document(disk)
        shell_editor(disk)
        write_faults(disk)
        saved = recover(disk)
        power_cut(disk, saved)
        draft_faults(disk, saved)
        damaged_draft(disk, saved)
        tight_draft(disk)
        new_draft(disk)
        large_draft(disk)
