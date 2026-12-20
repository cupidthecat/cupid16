"""@file Exercise preemption and bounded foreground pipes on disposable disks."""
from pathlib import Path
import subprocess
import tempfile
import time

from boot import HOME, PROMPT, TITLE, boot, cap_ram, contents, filled_image, make_image
from native import FREE, executable, status


def probe(folder):
    program = folder / "pipe.bin"
    subprocess.run(["nasm", "-f", "bin", "tests/fixtures/pipe.asm", "-o", program], check=True)
    return executable(program.read_bytes(), zero=73)


def stream(folder, disk):
    source = bytes(range(256)) * 300 + b"end"
    inputs = {"story": source, "text": b"one two\n" * 9500 + b"last"}
    for name, data in inputs.items():
        (folder / name).write_bytes(data)
    disk.write_bytes(make_image(dict(inputs, probe=probe(folder))))
    with boot(disk) as vm:
        vm.terminal()
        for command in ("cat <story|cat|cat|cat >copy",
                        "cat text | cat | wc >counts",
                        "echo 'left | right' | wc >>counts",
                        "cat missing | wc >counts",
                        "cat <text | cat | wc",
                        "echo last | cat >>copy"):
            host = subprocess.run(["bash", "--noprofile", "--norc", "-o", "pipefail", "-c",
                                   command], cwd=folder, capture_output=True)
            output = vm.command(command)
            status(vm, host.returncode)
            if host.returncode:
                # Cupid16 keeps the old target on failure. Bash truncates it.
                assert b"Output discarded" in output
                assert contents(disk.read_bytes(), "home/me/counts") == b"9500 19001 76004\n1 3 13\n"
            elif host.stdout:
                assert output[len(command): -len(PROMPT)].split() == host.stdout.split()
            else:
                name = command.split(">")[-1]
                guest = contents(disk.read_bytes(), "home/me/" + name)
                saved = (folder / name).read_bytes()
                if name == "counts":
                    assert guest.split() == saved.split(), (guest, saved)
                else:
                    assert guest == saved
        vm.command("cat <story | ./probe | cat >short")
        status(vm, 0)
        assert contents(disk.read_bytes(), "home/me/short") == source
        assert FREE in vm.command("mem")
        assert b"clean" in vm.command("fsck")
    with boot(disk) as vm:
        vm.terminal()
        assert b"300 601 76803" in vm.command("cat short | wc")
        assert b"/home/me\n" in vm.command("pwd | cat")
        assert b"clean" in vm.command("fsck")
    print("Bash comparison, four stages, short reads, duplicates, IRQ return and cold boot passed")


def interrupt(folder, disk):
    raw = make_image({"probe": probe(folder), "story": bytes(76000), "saved": b"original\n"})
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        for command in ("./probe spin | ./probe ready >saved", "cat | cat >>saved",
                        "cat story | ./probe spin >saved", "./probe spin", "wc"):
            marker = b"Second task awake\r\n" if "ready" in command else (command + "\r\n").encode()
            vm.command(command, marker=marker)
            if command.startswith("cat |"):
                vm.tap("x")
            time.sleep(.2)
            vm.ctrl("c")
            assert b"^C\n" in vm.wait()
            status(vm, 130)
            assert b"130\n" in vm.command("status | cat")
            assert FREE in vm.command("mem")
            assert b"original\n" in vm.command("cat saved")
        assert b"clean" in vm.command("fsck")
        vm.command("cat | wc", marker=b"cat | wc\r\n")
        for key in ("o", "k", "ret"):
            vm.tap(key)
        vm.ctrl("d")
        assert b"1 1 3\n" in vm.wait()
        status(vm, 0)
    assert disk.read_bytes() == raw
    print("Timer preempted a spin loop. Ctrl-C cancelled CPU, keyboard and pipe waits.")


def failures(disk):
    raw = make_image({"bad": b"invalid", "saved": b"old\n", "big": bytes(4096),
                      "quit": executable(b"\x31\xc0\xcb")})
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        for cmd in ("cat |", "| wc", "cat ||| wc", "cat | | wc", "cat | wc <big",
                    "cat >saved | wc", "cat|cat|cat|cat|wc", "echo x | absent >saved",
                    "cat big | wc >/bin/cat.c16", "cat big | wc >/bin/wc.c16",
                    "cat big | ./quit >saved"):
            vm.command(cmd)
            status(vm, 1)
        vm.command("cat big | ./bad >saved")
        status(vm, 126)
        assert FREE in vm.command("mem")
        vm.command("reboot", hold_shift=True)
        vm.press("shift", False)
        assert b"disabled in recovery" in vm.command("echo x | wc")
    assert disk.read_bytes() == raw
    cap_ram(raw, 130)
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        assert b"free bytes for this program" in vm.command("cat big | wc >saved")
        status(vm, 126)
        assert b"2048 bytes free, 2048 largest block" in vm.command("mem")
        assert b"1 1 2" in vm.command("echo a | wc")
    assert disk.read_bytes() == raw
    raw = filled_image()
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        assert b"Original unchanged" in vm.command("cat Welcome.txt | cat >Welcome.txt")
        status(vm, 1)
        assert b"clean" in vm.command("fsck")
    assert disk.read_bytes() == raw
    print("Syntax, early close, executable protection, recovery, low memory and full disk passed")


def draft(disk):
    disk.write_bytes(make_image())
    with boot(disk) as vm:
        vm.wait(HOME)
        vm.tap("f3")
        vm.wait(TITLE)
        vm.tap("x")
        vm.wait(TITLE)
        vm.tap("f2")
        vm.wait()
        assert b"open in editor" in vm.command("echo x | cat >Welcome.txt")
        assert b"1 7 44" in vm.command("cat Welcome.txt | wc")
        vm.command("cat | wc", marker=b"cat | wc\r\n")
        vm.ctrl("c")
        vm.wait()
        status(vm, 130)
        assert b"521216 bytes free, 521216 largest block" in vm.command("mem")
        vm.command("desk", marker=TITLE)
        vm.tap("y")
        vm.wait(TITLE)
        vm.ctrl("s")
        vm.wait(b"Saved")
    assert contents(disk.read_bytes(), "home/me/Welcome.txt").startswith(b"xyWelcome")
    print("The paused draft and cursor survived an interrupted pipeline.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        target = directory / "test.img"
        stream(directory, target)
        interrupt(directory, target)
        failures(target)
        draft(target)
