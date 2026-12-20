"""@file Exercise streamed command files on disposable Cupid16 disks."""
from pathlib import Path
import subprocess
import tempfile

from boot import HOME, TITLE, boot, cap_ram, contents, file_location, make_image
from native import FREE, executable, status
from pipe import probe


def long_script():
    prefix = b"#!/bin/sh\r\n" + (b"#" * 63 + b"\r\n") * 1040
    # Put the final pipeline across a sector boundary and omit the final LF.
    lines, tail = divmod((510 - len(prefix)) % 512, 64)
    prefix += (b"#" * 62 + b"\r\n") * lines + b"#" * (tail - 2) + b"\r\n"
    assert len(prefix) > 65536 and len(prefix) % 512 == 510
    return prefix + b"echo a | wc >counts"


def bash_match(folder, disk):
    source = (b"#!/bin/sh\n# count a filtered file\n"
              b"echo\t'found # $literal' >'with space'  # quoted text\n"
              b"grep -F 'found #' <'with space' | wc >counts\n"
              b"cd ../../tmp\necho done >done\nexit 7\necho wrong >done\n")
    home = folder / "host/home/me"
    home.mkdir(parents=True)
    tmp = folder / "host/tmp"
    tmp.mkdir()
    (home / "try.sh").write_bytes(source)
    host = subprocess.run(["bash", "--noprofile", "--norc", "-o", "pipefail", "try.sh"],
                          cwd=home, capture_output=True)
    assert host.returncode == 7 and not host.stdout and not host.stderr
    disk.write_bytes(make_image({"try.sh": source, "build.sh": b"as /usr/src/hello.asm demo.c16\n"}))
    with boot(disk) as vm:
        vm.terminal()
        vm.command("/bin/sh try.sh")
        status(vm, host.returncode)
        assert b"\n/home/me\n" in vm.command("pwd")
        vm.command("sh build.sh")
        status(vm, 0)
        assert b"Hello, Cupid16" in vm.command("./demo.c16")
        status(vm, 7)
        assert FREE in vm.command("mem")
    raw = disk.read_bytes()
    assert contents(raw, "home/me/with space") == (home / "with space").read_bytes()
    assert contents(raw, "home/me/counts").split() == (home / "counts").read_bytes().split()
    assert contents(raw, "tmp/done") == (tmp / "done").read_bytes()
    with boot(disk) as vm:
        vm.terminal()
        assert b"1 3 17\n" in vm.command("cat counts")
    print("Unchanged Bash script, local cd, guest assembly and cold boot passed.")


def errors(disk):
    bad = {
        "expand": b"echo '$name' >keep\necho \"$name\" >keep\necho skipped >keep\n",
        "control": b"# comment\ncd /tmp\nif echo yes\necho skipped >keep\n",
        "operator": b"echo no && echo skipped >keep\n",
        "nested": b"sh expand\n",
        "overlong": b"#" * 128 + b"\n",
        "binary": b"echo partial >keep\0hidden\n",
        "self": b"echo no >./self\ncp expand self\n",
        "empty": b"# comment only without a newline",
        "status-test": b"./result.c16\necho completed >complete\ncd /absent\n",
        "result.c16": executable(b"\xb8\x82\x00\xcb"),
        "damaged": b"echo bad >keep\n",
        "keep": b"original\n",
    }
    disk.write_bytes(make_image(bad))
    with boot(disk) as vm:
        vm.terminal()
        for name, line in (("expand", 2), ("control", 3), ("operator", 1), ("nested", 1),
                           ("overlong", 1), ("binary", 1)):
            assert f"/home/me/{name}:{line}:".encode() in vm.command("sh " + name)
            status(vm, 2)
        assert b"\n/home/me\n" in vm.command("pwd")
        assert b"Cannot replace the running script" in vm.command("sh self")
        status(vm, 1)
        vm.command("sh empty")
        status(vm, 0)
        assert b"Path not found" in vm.command("sh status-test")
        status(vm, 1)
    raw = disk.read_bytes()
    assert contents(raw, "home/me/self") == bad["self"]
    assert contents(raw, "home/me/keep") == b"$name\n"
    assert contents(raw, "home/me/complete") == b"completed\n"
    damaged = bytearray(raw)
    _, pos = file_location(damaged, "home/me/damaged")
    damaged[pos] ^= 1
    disk.write_bytes(damaged)
    with boot(disk) as vm:
        vm.terminal()
        assert b"Cannot verify script" in vm.command("sh damaged")
        status(vm, 1)
    assert disk.read_bytes() == damaged
    print("Line diagnostics, read verification, active script protection and exit statuses passed.")


def limits(folder, disk):
    raw = make_image({"long.sh": long_script(), "inspect": b"cat /home/me/Welcome.txt\n",
                      "spin": b"cd /tmp\n/home/me/probe spin | /home/me/probe ready\n"
                              b"echo missed >missed\n", "probe": probe(folder)})
    small = bytearray(raw)
    cap_ram(small, 130)
    disk.write_bytes(small)
    with boot(disk) as vm:
        vm.terminal()
        vm.command("sh long.sh")
        status(vm, 0)
        assert b"2048 bytes free, 2048 largest block" in vm.command("mem")
        assert contents(disk.read_bytes(), "home/me/counts") == b"1 1 2\n"
        vm.command("reboot", hold_shift=True)
        vm.press("shift", False)
        assert b"Welcome to Cupid16" in vm.command("sh /home/me/inspect")
        status(vm, 0)
        assert b"Programs disabled in recovery" in vm.command("sh /home/me/long.sh")
        status(vm, 1)
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        vm.command("sh spin", marker=b"Second task awake\r\n")
        vm.ctrl("c")
        assert b"^C\n" in vm.wait()
        status(vm, 130)
        assert b"\n/home/me\n" in vm.command("pwd")
        assert b"Path not found" in vm.command("cat /tmp/missed")
    assert disk.read_bytes() == raw
    print("64 KiB boundary, CRLF, 2 KiB heap, read-only recovery and Ctrl-C passed.")


def paused_editor(disk):
    disk.write_bytes(make_image({"build.sh": b"echo no >Welcome.txt\n"
                                              b"as /usr/src/hello.asm demo.c16\n"}))
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("f3")
        vm.wait(TITLE)
        vm.tap("x")
        vm.wait(TITLE)
        vm.tap("f2")
        vm.wait()
        assert b"open in editor" in vm.command("sh build.sh")
        status(vm, 0)
        assert b"Hello, Cupid16" in vm.command("./demo.c16")
        vm.command("desk", marker=TITLE)
        vm.tap("y")
        vm.wait(TITLE)
        vm.ctrl("s")
        vm.wait(b"Saved")
    assert contents(disk.read_bytes(), "home/me/Welcome.txt").startswith(b"xyWelcome")
    print("A build script preserved the paused editor's file, draft and cursor.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as dirname:
        folder = Path(dirname)
        disk = folder / "script.img"
        bash_match(folder, disk)
        errors(disk)
        limits(folder, disk)
        paused_editor(disk)
