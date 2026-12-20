"""@file Exercise programs and the guest assembler on disposable 1 MiB disks."""
from pathlib import Path
from struct import pack
import subprocess
import tempfile

from boot import HOME, PROMPT, TITLE, boot, cap_ram, contents, file_location, filled_image, make_image
from image import GUIDES

FREE = b"523264 bytes free, 523264 largest block"
HELLO = b"Hello, Cupid16\n"


def executable(code=b"\xb8\x4d\0\xcb", *, magic=b"C16X", version=1, data=0, resource=0,
               zero=0, stack=1024, entry=256, fix=()):
    return (pack("<4s8H", magic, version, len(code) - data - resource, data, resource,
                 zero, stack, entry, len(fix)) + b"".join(pack("<H", n) for n in fix) + code)


def status(vm, code):
    assert vm.command("status").endswith(f"\n{code}\n".encode() + PROMPT)


def exercise(folder, disk):
    probe = folder / "probe.bin"
    subprocess.run(["nasm", "-f", "bin", "tests/fixtures/native.asm", "-o", probe], check=True)
    code = probe.read_bytes()
    app = executable(code, data=2, resource=3, zero=2, entry=257, fix=[256 + len(code) - 5])
    # Put the first payload byte exactly at the second sector.
    edge = executable(b"\xb8\x4d\0\xcb" + bytes(492), fix=range(260, 752, 2))
    raw = make_image({"test.c16": app, "story": bytes(65536 + 511) + b"ABC",
                      "edge.c16": edge, "limit.c16": executable(zero=64236),
                      "big file": b"x " * 66500 + b"abc\r\n\txyz\x00\n",
                      "empty": b"", "many": b"\n" * 135168})
    disk.write_bytes(raw)
    with boot(disk, ram=1) as vm:
        vm.terminal()
        for _ in range(2):
            assert b"\nOK\n" in vm.command("./test.c16 story")
            status(vm, 65534)
        for name in ("edge", "limit"):
            vm.command("./" + name + ".c16")
            status(vm, 77)
        for path, expected in (("Welcome.txt", b"1 7 44"), ("empty", b"0 0 0"),
                               ("big file", b"2 66502 133011"), ("many", b"135168 0 135168")):
            assert b"\n" + expected + b"\n" in vm.command("wc " + path)
            status(vm, 0)
        assert b"Cannot read file" in vm.command("/bin/wc.c16 missing")
        status(vm, 1)
        assert FREE in vm.command("mem")
        vm.command("reboot", hold_shift=True)
        vm.press("shift", False)
        assert b"disabled in recovery" in vm.command("wc /home/me/story")
        assert b"disabled in recovery" in vm.command("/home/me/test.c16 story")
        vm.command("help boot", marker=b"Esc  Return to shell")
        vm.tap("esc")
        vm.wait()
    assert disk.read_bytes() == raw
    print("Program entry, relocation, resources, shared offsets, 32-bit counts and return passed")


def reject(disk):
    bad = [executable(magic=b"NOPE"), executable(version=2), executable(code=b""),
           executable(stack=1023), executable(zero=64237), executable(entry=255),
           executable(entry=260), executable(fix=[255]), executable(fix=[259]),
           executable(fix=[256, 257]), executable(fix=[258, 256]),
           executable(fix=[256] * 247), executable()[:-1], executable() + b"x", executable()]
    raw = make_image({f"p{i}": data for i, data in enumerate(bad)})
    _, at = file_location(raw, "home/me/p14")
    raw[at + 21] ^= 1
    disk.write_bytes(raw)
    with boot(disk, ram=1) as vm:
        vm.terminal()
        for i in range(len(bad)):
            assert b"Invalid or damaged" in vm.command(f"./p{i}"), i
            status(vm, 126)
        assert FREE in vm.command("mem")
    assert disk.read_bytes() == raw
    raw = make_image()
    cap_ram(raw, 130)
    disk.write_bytes(raw)
    with boot(disk, ram=1) as vm:
        vm.terminal()
        assert b"free bytes for this program" in vm.command("as")
        status(vm, 126)
        assert b"1 7 44" in vm.command("wc Welcome.txt")
        assert b"2048 bytes free, 2048 largest block" in vm.command("mem")
    print("Malformed images, bad checksums, size limits and a 2 KiB heap passed")


def assemble(folder, disk):
    source = b"""mov cx, 4
xor ax, ax
again: add ax, 3
loop again
mov [total], ax
call check
retf
check: mov bx, [total]
cmp bx, 0x0c
jne bad
mov ax, 42
ret
bad: mov ax, 55
ret
total: dw 0"""
    raw = make_image({"math.asm": source, "long.asm": b"; source\r\n" * 6800 + source})
    disk.write_bytes(raw)
    with boot(disk, ram=1) as vm:
        vm.terminal()
        assert b"Created hello.c16" in vm.command("as /usr/src/hello.asm hello.c16")
        status(vm, 0)
        assert HELLO in vm.command("./hello.c16")
        status(vm, 7)
        assert b"Cannot create" in vm.command("as math.asm hello.c16")
        status(vm, 1)
        assert HELLO in vm.command("./hello.c16")
        assert b"Created math.c16" in vm.command("as math.asm math.c16")
        assert b"Created long.c16" in vm.command("as long.asm long.c16")
        vm.command("./long.c16")
        status(vm, 42)
        assert b"clean" in vm.command("fsck")
    saved = disk.read_bytes()
    # Assemble the identical source independently with NASM. The version 1
    # header is specific to Cupid16, but the instruction bytes should match.
    example = contents(raw, "usr/src/hello.asm")
    reference = folder / "hello.asm"
    reference.write_bytes(b"cpu 286\nbits 16\norg 256\n" + example)
    payload = folder / "hello.bin"
    subprocess.run(["nasm", "-f", "bin", reference, "-o", payload], check=True)
    assert contents(saved, "home/me/hello.c16") == executable(payload.read_bytes(), stack=2048)
    assert contents(saved, "home/me/math.c16") == contents(saved, "home/me/long.c16")
    with boot(disk, ram=1) as vm:
        vm.wait(HOME)
        # New files fill the last vacant directory slot first.
        for _ in range(5):
            vm.tap("down")
        initial = vm.screen()
        vm.tap("ret")
        assert HELLO in vm.wait(b"Exit status 7. Press a key")
        vm.tap("ret")
        vm.wait(HOME)
        assert vm.screen() == initial
        vm.tap("f2")
        vm.wait()
        status(vm, 7)
        assert FREE in vm.command("mem")
    assert disk.read_bytes() == saved
    print("Guest assembly, source beyond 64 KiB, cold Files launch and selection passed")


def errors(disk):
    samples = [(b"jmp missing", b"Unknown label"), (b"retf\nbogus", b"line 2  Unknown"),
               (b"mov ax, 65536", b"Number exceeds"), (b"db 256", b"Byte exceeds"),
               (b"here: nop\nhere: retf", b"Duplicate"), (b"db \"hi", b"closing quote"),
               (b"je faraway\n" + b"nop\n" * 128 + b"faraway: retf", b"out of range"),
               (b"db \"" + b"k" * 126, b"long line"), (b";blank", b"Empty program"),
               ((b'db "' + b'x' * 100 + b'"\n') * 164, b"exceeds 16384")]
    raw = make_image({f"a{i}": s for i, (s, _) in enumerate(samples)})
    disk.write_bytes(raw)
    with boot(disk, ram=1) as vm:
        vm.terminal()
        for i, (_, error) in enumerate(samples):
            assert error in vm.command(f"as a{i} invalid.c16"), i
            status(vm, 1)
        assert FREE in vm.command("mem")
    assert disk.read_bytes() == raw
    disk.write_bytes(filled_image())
    with boot(disk, ram=1) as vm:
        vm.terminal()
        assert b"Cannot create" in vm.command("as /usr/src/hello.asm /tmp/new.c16")
        assert b"Path not found" in vm.command("cat /tmp/new.c16")
        assert b"clean" in vm.command("fsck")
    print("Assembler diagnostics, failed builds and full disk preserved saved files")


def guides(disk):
    raw = make_image()
    for topic in GUIDES:
        original = Path("docs", "guest", topic + ".txt").read_text().encode("ascii")
        assert all(len(line) <= 60 for line in original.splitlines()), topic
        assert contents(raw, "usr/share/doc/" + topic + ".txt") == original
    # Run the assembly examples exactly as printed in the guest.
    guide = contents(raw, "usr/share/doc/programming.txt").decode()
    blocks = [s for s in guide.split("\n\n") if s.startswith("    mov ")]
    assert len(blocks) == 3
    disk.write_bytes(make_image({"key.asm": blocks[2].encode(), "sum.asm": blocks[1].encode()}))
    with boot(disk, ram=1) as vm:
        vm.terminal()
        _, text_mode, _, _ = vm.screenshot()
        assert b"help programming" in vm.command("help")
        assert b"Guide not found" in vm.command("help missing")
        for topic in GUIDES:
            marker = b"Esc  Return to shell"
            title = f"Help: {topic}\n".encode()
            first = vm.command("help " + topic, marker=marker)
            assert title in first and b"Page Down / Space" in first
            assert vm.screenshot()[1] == text_mode
            vm.tap("spc")
            second = vm.wait(marker)
            assert title in second and b"Page Up" in second
            vm.tap("pgup")
            assert vm.wait(marker) == first[first.index(title):]
            vm.tap("esc")
            vm.wait()
        vm.command("help boot && echo unexpected; echo also-unexpected",
                   marker=b"Esc  Return to shell")
        vm.ctrl("c")
        assert vm.wait() == b"\n^C\n" + PROMPT
        status(vm, 130)
        assert b"/home/me\n" in vm.command("pwd")
        for name in ("key", "sum"):
            assert b"Created" in vm.command(f"as {name}.asm {name}.c16")
        vm.command("./sum.c16")
        status(vm, 15)
        vm.command("./key.c16", marker=b"./key.c16")
        vm.tap("b")
        assert b"b\n" in vm.wait()
        status(vm, 0)
        vm.command("./key.c16 < Welcome.txt > letter.txt")
        status(vm, 0)
        assert contents(disk.read_bytes(), "home/me/letter.txt") == b"W\n"
        assert FREE in vm.command("mem")
    print("All eight help topics, the loop example and guest keyboard input passed")


def rebuild(disk):
    raw = make_image({"bad": b"mov ax, missing", "note.c16": b"ordinary text"})
    disk.write_bytes(raw)
    title = b"Editing trial.asm\n"
    with boot(disk, ram=1) as vm:
        vm.terminal()
        vm.command("edit trial.asm", marker=title)
        for k in (*"mov", "spc", "a", "x", "comma", "spc", "1", "2", "ret", *"retf"):
            vm.tap(k)
            vm.wait(title)
        vm.ctrl("s")
        vm.wait(b"Saved")
        vm.tap("f2")
        vm.wait()
        assert b"Created" in vm.command("as trial.asm trial.c16")
        vm.command("./trial.c16")
        status(vm, 12)
        vm.command("desk", marker=title)
        for k in ("up", "end", "backspace", "8"):
            vm.tap(k)
            vm.wait(title)
        vm.ctrl("s")
        vm.wait(b"Saved")
        vm.tap("f2")
        vm.wait()
        assert b"Updated" in vm.command("as -f trial.asm trial.c16")
        vm.command("./trial.c16")
        status(vm, 18)
        vm.command("desk", marker=title)
        vm.tap("esc")
        vm.wait()
        assert b"Unknown label" in vm.command("as -f bad trial.c16")
        assert b"existing Cupid16" in vm.command("as -f trial.asm note.c16")
        assert b"Cannot replace" in vm.command("as -f trial.asm /bin/as.c16")
        vm.command("edit trial.c16", marker=b"Editing trial.c16\n")
        vm.tap("f2")
        vm.wait()
        assert b"Cannot replace" in vm.command("as -f trial.asm ./trial.c16")
    saved = disk.read_bytes()
    assert contents(saved, "home/me/note.c16") == b"ordinary text"
    assert contents(saved, "bin/as.c16") == contents(raw, "bin/as.c16")
    for failure in (7, 3):
        disk.write_bytes(saved)
        with boot(disk, ram=1, fail_write=failure) as vm:
            vm.terminal()
            assert b"Reboot to check" in vm.command("as -f /usr/src/hello.asm trial.c16")
        with boot(disk, ram=1) as vm:
            banner = vm.terminal()
            assert (b"Replayed" in banner) == (failure == 3)
            vm.command("./trial.c16")
            status(vm, 7 if failure == 3 else 18)
            assert b"clean" in vm.command("fsck")
    print("In-guest edit, rebuild, overwrite guards and interrupted program replacement passed")


def suspended(disk):
    raw = make_image()
    disk.write_bytes(raw)
    with boot(disk, ram=1) as vm:
        vm.wait(HOME)
        vm.tap("f3")
        vm.wait(TITLE)
        vm.tap("x")
        vm.wait(TITLE)
        vm.tap("f2")
        vm.wait()
        vm.command("help native", marker=b"Esc  Return to shell")
        vm.tap("esc")
        vm.wait()
        assert b"1 7 44" in vm.command("wc Welcome.txt")
        assert b"Created" in vm.command("as /usr/src/hello.asm test.c16")
        assert HELLO in vm.command("./test.c16")
        assert b"521216 bytes free, 521216 largest block" in vm.command("mem")
        expected = b"x" + contents(raw, "home/me/Welcome.txt")
        assert contents(disk.read_bytes(), "var/draft") == expected
        vm.command("desk", marker=TITLE)
        vm.tap("y")
        vm.wait(TITLE)
        vm.ctrl("s")
        vm.wait(b"Saved")
        vm.tap("esc")
        vm.wait(HOME)
        vm.tap("f2")
        vm.wait()
        assert FREE in vm.command("mem")
    assert contents(disk.read_bytes(), "home/me/Welcome.txt") == b"xy" + expected[1:]
    print("Assembler and program exit preserved a paused editor, its draft and cursor")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        disk = folder / "disk.img"
        exercise(folder, disk)
        reject(disk)
        assemble(folder, disk)
        errors(disk)
        guides(disk)
        rebuild(disk)
        suspended(disk)
