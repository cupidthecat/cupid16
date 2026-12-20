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
    return prefix + b"echo a | wc >counts && echo done >ready"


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
        "expand": b"echo '$name' >keep\necho \"${name:-fallback}\" >keep\necho skipped >keep\n",
        "control": b"# comment\ncd /tmp\nif echo yes\necho skipped >keep\n",
        "operator": b"echo no &&& echo skipped >keep\n",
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
        assert contents(disk.read_bytes(), "home/me/ready") == b"done\n"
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


def command_lists(folder, disk):
    script = (b"echo a | wc >counts && echo first >log\n"
              b"grep -F absent <story && echo wrong >skipped || echo recovered >>log\n"
              b"echo present || echo wrong >skipped && echo left-to-right >>log\n"
              b"echo 'a && b || c; d | e' >literal;# comment\n"
              b"cd ../../tmp && echo relative >saved;\n"
              b"exit 23; echo wrong >skipped\n")
    story = b"one line\n"
    home, tmp = folder / "list-host/home/me", folder / "list-host/tmp"
    home.mkdir(parents=True)
    tmp.mkdir()
    (home / "list.sh").write_bytes(script)
    (home / "story").write_bytes(story)
    bash = subprocess.run(["bash", "--noprofile", "--norc", "-o", "pipefail", "list.sh"],
                          cwd=home, capture_output=True, check=False)
    assert bash.returncode == 23 and not bash.stderr
    disk.write_bytes(make_image({"list.sh": script, "story": story, "keep": b"original\n",
                                 "exit130.c16": executable(b"\xb8\x82\x00\xcb"),
                                 "bad.sh": b"echo no >keep || echo oops && | wc\n"}))
    with boot(disk) as vm:
        vm.terminal()
        assert b"\npresent\n" in vm.command("sh list.sh")
        status(vm, bash.returncode)
        assert b"\n/home/me\n" in vm.command("pwd")
        for line in ("echo no >keep &&", "echo no >keep ||| wc", "echo no >keep;; echo no",
                     "echo no >keep & echo no", "echo no >keep; echo no >"):
            assert b"Invalid redirection or unsupported syntax" in vm.command(line)
            status(vm, 1)
        assert b"/home/me/bad.sh:1:" in vm.command("sh bad.sh")
        status(vm, 2)
        assert b"\nordinary exit\n" in vm.command("./exit130.c16 || echo ordinary exit")
        status(vm, 0)
        vm.command("grep -F absent <story | wc >keep || echo fallback >failure")
        status(vm, 0)
        assert b"Path not found" in vm.command("cat skipped")
        assert b"Path not found" in vm.command("cat /tmp/skipped")
        assert b"clean" in vm.command("fsck")
    raw = disk.read_bytes()
    assert contents(raw, "home/me/counts") == b"1 1 2\n"
    assert (home / "counts").read_bytes().split() == [b"1", b"1", b"2"]
    for name in ("log", "literal"):
        assert contents(raw, "home/me/" + name) == (home / name).read_bytes()
    assert contents(raw, "tmp/saved") == (tmp / "saved").read_bytes()
    assert contents(raw, "home/me/keep") == b"original\n"
    assert contents(raw, "home/me/failure") == b"fallback\n"
    print("Command lists agreed with Bash. Syntax errors and skipped branches caused no writes.")


def cancelled_lists(folder, disk):
    raw = make_image({"probe": probe(folder), "keep": b"original\n",
                      "spin.sh": b"./probe spin | ./probe ready || echo no >keep\necho no >keep\n"})
    disk.write_bytes(raw)
    with boot(disk) as vm:
        vm.terminal()
        for line in ("./probe spin | ./probe ready || echo no >keep; echo no >keep",
                     "sh spin.sh || echo no >keep"):
            vm.command(line, marker=b"Second task awake\r\n")
            vm.ctrl("c")
            assert b"^C\n" in vm.wait()
            status(vm, 130)
            assert FREE in vm.command("mem")
    assert disk.read_bytes() == raw
    print("Ctrl-C stopped the entire list, including a fallback after a script invocation.")


def variables(folder, disk):
    source = (b'TARGET="two words"; PAYLOAD="a ; b | c > d"\n'
              b'echo "$PAYLOAD" >"${TARGET}"\n'
              b'cat "$TARGET"\n'
              b'target_missing || echo "$?" >ordinary\n'
              b'unset PAYLOAD; echo "${PAYLOAD}end" >cleared\n'
              b'echo "$OUTSIDE" >scope\n'
              b'echo \'$TARGET\' >literal\n')
    host_folder = folder / "vars-host"
    host_folder.mkdir()
    (host_folder / "vars.sh").write_bytes(source)
    host = subprocess.run(["bash", "--noprofile", "--norc", "vars.sh"], cwd=host_folder,
                          capture_output=True, check=True)
    disk.write_bytes(make_image({"vars.sh": source, "keep": b"before\n"}))
    with boot(disk) as vm:
        vm.terminal()
        vm.command("OUTSIDE=parent; TARGET=interactive")
        assert host.stdout in vm.command("sh vars.sh")
        status(vm, 0)
        assert b"\nparent interactive\n" in vm.command('echo "$OUTSIDE $TARGET"')
        vm.command("DATA=" + "a" * 120)
        assert b"Expanded command too long" in vm.command("echo $DATA$DATA >keep")
        assert b"\nallowed\n" in vm.command("echo allowed || echo $DATA$DATA >keep")
        assert b"Invalid redirection or unsupported syntax" in vm.command("echo no >keep; echo ${bad:-no}")
        vm.command("MORE=" + "b" * 121)
        assert b"Shell variable table full" in vm.command("TARGET=" + "c" * 119)
        assert b"\ninteractive\n" in vm.command('echo "$TARGET"')
        vm.command("unset DATA; unset MORE")
        assert b"Hello, Cupid16" in vm.command("sh /usr/src/build-hello.sh")
        status(vm, 7)
        assert FREE in vm.command("mem")
    raw = disk.read_bytes()
    for name in ("two words", "ordinary", "cleared", "scope", "literal"):
        assert contents(raw, "home/me/" + name) == (host_folder / name).read_bytes()
    assert contents(raw, "home/me/keep") == b"before\n"
    print("Quoted expansion, Bash comparison, bounded variables and the installed build script passed.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as dirname:
        folder = Path(dirname)
        disk = folder / "script.img"
        bash_match(folder, disk)
        errors(disk)
        limits(folder, disk)
        paused_editor(disk)
        command_lists(folder, disk)
        cancelled_lists(folder, disk)
        variables(folder, disk)
