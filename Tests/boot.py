"""Boot floppy and hard disk images and check the kernel and native programs."""

import argparse
from contextlib import contextmanager
import json
import struct
from pathlib import Path
import re
from select import select
import shutil
import socket
import subprocess
import sys
from tempfile import TemporaryDirectory, TemporaryFile
import time

import minix_image
import packed_image

TIMEOUT = 20
PROMPT = b"cupid16> "
HARD_DISK_GEOMETRY = (615, 4, 17)


def listen():
    server = socket.create_server(("127.0.0.1", 0))
    server.settimeout(TIMEOUT)
    return server


def qemu_address(server):
    host, port = server.getsockname()
    return f"tcp:{host}:{port}"


def qmp(stream, execute, **arguments):
    message = {"execute": execute, "arguments": arguments}
    stream.write(json.dumps(message).encode("ascii") + b"\n")
    for line in stream:
        reply = json.loads(line)
        if "error" in reply:
            raise RuntimeError(f"{execute}: {reply['error']}")
        if "return" in reply:
            return reply["return"]
    raise RuntimeError(f"QEMU closed QMP during {execute}")


@contextmanager
def boot(qemu, image, data_image=None, data_writable=False, system_writable=False,
         disk_geometry=None, first_floppy=None, external_disk=None, external_writable=False,
         second_serial=None, vga=None, memory="4", second_external_disk=None):
    with listen() as serial, listen() as monitor, TemporaryFile() as errors:
        system_read_only = "off" if system_writable else "on"
        args = [
            qemu, "-machine", "pc", "-m", memory, "-display", "none", "-no-reboot",
            "-rtc", "base=2000-02-29T12:34:00,clock=vm",
            "-serial", qemu_address(serial), "-qmp", qemu_address(monitor),
        ]
        if vga is not None:
            args.extend(["-vga", vga])
        if second_serial is not None:
            args.extend(["-serial", qemu_address(second_serial)])
        boot_order = "a" if first_floppy or disk_geometry is None else "c"
        args.extend(["-boot", f"order={boot_order}"])
        if first_floppy:
            args.extend(["-drive", f"file={first_floppy},if=floppy,index=0,format=raw,readonly=on"])
        if disk_geometry is None:
            index = 1 if first_floppy else 0
            args.extend(["-drive",
                         f"file={image},if=floppy,index={index},format=raw,readonly={system_read_only}"])
        else:
            cylinders, heads, track = disk_geometry
            snapshot = "" if system_writable else ",snapshot=on"
            args.extend(["-drive",
                         f"file={image},if=none,id=system,format=raw{snapshot}",
                         "-device", f"ide-hd,drive=system,cyls={cylinders},heads={heads},secs={track},"
                                    "bios-chs-trans=none"])
        if data_image is not None:
            read_only = "off" if data_writable else "on"
            args.extend(["-drive", f"file={data_image},if=floppy,index=1,format=raw,readonly={read_only}"])
        for disk_id, external in enumerate((external_disk, second_external_disk)):
            if external is None:
                continue
            path, (cylinders, heads, track) = external
            cache = "cache=writethrough" if external_writable else "snapshot=on"
            args.extend([
                "-drive", f"file={path},if=none,id=external{disk_id},format=raw,{cache}",
                "-device", f"ide-hd,drive=external{disk_id},cyls={cylinders},heads={heads},secs={track},"
                           "bios-chs-trans=none",
            ])
        with subprocess.Popen(args, stdin=subprocess.DEVNULL, stderr=errors) as process:
            try:
                serial_conn, _ = serial.accept()
                with serial_conn:
                    monitor_conn, _ = monitor.accept()
                    with monitor_conn:
                        monitor_conn.settimeout(TIMEOUT)
                        serial_conn.settimeout(TIMEOUT)
                        with monitor_conn.makefile("rwb", buffering=0) as stream:
                            json.loads(stream.readline())
                            qmp(stream, "qmp_capabilities")
                            yield serial_conn, stream
            except Exception:
                errors.seek(0)
                log = errors.read().decode("utf-8", errors="replace").strip()
                if log:
                    print(log)
                raise
            finally:
                if process.poll() is None:
                    process.kill()


def read_console(serial, suffix, timeout=TIMEOUT):
    buffer = bytearray()
    deadline = time.monotonic() + timeout
    while not buffer.endswith(suffix):
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise AssertionError(f"Console did not send {suffix!r}: {buffer!r}")
        serial.settimeout(remaining)
        try:
            data = serial.recv(4096)
        except TimeoutError as error:
            raise AssertionError(f"Console did not send {suffix!r}: {buffer!r}") from error
        if not data:
            raise AssertionError(f"QEMU disconnected: {buffer!r}")
        buffer.extend(data)
    return bytes(buffer)


def read_prompt(serial):
    return read_console(serial, PROMPT)


def key_event(key, down):
    return {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": key}}}


def type_keys(monitor, *keys):
    events = [key_event(key, down) for key in keys for down in (True, False)]
    qmp(monitor, "input-send-event", events=events)


def tick_count(serial):
    serial.sendall(b"ticks\r")
    reply = read_prompt(serial)
    match = re.search(rb"Timer interrupts: 0x([0-9A-F]{8})\r\n", reply)
    assert match, reply
    return int(match.group(1), 16)


def check_console(qemu, image, debug=False, full=False):
    with boot(qemu, image) as (serial, monitor):
        banner = read_prompt(serial)
        assert b"Cupid16 real-mode console\r\n" in banner, banner
        assert (b"Debug build. Boot drive 0x00\r\n" in banner) == debug, banner
        if not full:
            return
        # Enter help with a typo so the path also exercises BIOS keyboard editing.
        type_keys(monitor, "h", "e", "l", "x", "backspace", "p", "ret")
        help_text = read_prompt(serial)
        assert b"helx\b \bp\r\n" in help_text, help_text
        assert b"List commands\r\n" in help_text, help_text
        assert (b"schedtest" in help_text) == debug, help_text
        serial.sendall(b"memory\r")
        memory = read_prompt(serial)
        report = re.search(rb"Conventional memory: (\d+) KiB\r\n", memory)
        assert report and 128 <= int(report.group(1)) <= 640, memory
        paragraphs = (int(report.group(1)) - 128) * 64
        serial.sendall(b"arena\r")
        arena = read_prompt(serial)
        assert f"Free paragraphs: {paragraphs}, largest gap: {paragraphs}\r\n".encode() in arena, arena
        if debug:
            serial.sendall(b"memtest\r")
            result = read_prompt(serial)
            assert b"Arena tests passed.\r\n" in result, result
            serial.sendall(b"arena\r")
            assert read_prompt(serial) == arena, "The tests changed the live arena"
            for _ in range(2):
                serial.sendall(b"schedtest\r")
                result = read_prompt(serial)
                assert b"Scheduler tests passed.\r\n" in result, result
            check_stack(serial)
        first = tick_count(serial)
        time.sleep(0.2)
        assert tick_count(serial) > first, "IRQ0 did not advance the tick counter"
        serial.sendall(b"bogus\r")
        unknown = read_prompt(serial)
        assert b"Unknown command." in unknown, unknown


def check_stack(serial):
    result = command(serial, "stack")
    report = re.search(rb"Untouched kernel stack bytes: (\d+)\r\n", result)
    assert report and 4096 <= int(report.group(1)) < 12288, result
    return int(report.group(1))


def display_memory(monitor, destination):
    filename = destination.resolve().as_posix()
    result = qmp(
        monitor, "human-monitor-command",
        **{"command-line": f'pmemsave 0xb8000 4000 "{filename}"'},
    )
    assert not result, result
    return destination.read_bytes()[::2]


def check_corruption(qemu, good_image, work):
    data = bytearray(good_image.read_bytes())
    data[512] ^= 1
    corrupt = work / "corrupt.img"
    corrupt.write_bytes(data)
    check_boot_message(qemu, corrupt, work, b"Cupid16: kernel checksum failed")


def wait_for_video(monitor, work, message):
    deadline = time.monotonic() + TIMEOUT
    while time.monotonic() < deadline:
        if message in display_memory(monitor, work / "vga.bin"):
            return
        time.sleep(0.1)
    raise AssertionError(f"The loader did not display {message!r}")


def check_boot_message(qemu, image, work, message, disk_geometry=None):
    with boot(qemu, image, disk_geometry=disk_geometry) as (_, monitor):
        wait_for_video(monitor, work, message)


def build_image(nasm, kernel, image, check=True):
    return subprocess.run(
        [
            sys.executable, "Tools/build_floppy.py", "--nasm", nasm,
            str(kernel), str(image),
        ],
        check=check, capture_output=not check,
    )


def check_layout(nasm, qemu, image, work):
    kernel = image.with_name("kernel.bin")
    original = image.read_bytes()
    assert len(original) == 1440 * 1024
    assert original[510:512] == b"\x55\xaa"
    assert original[512:].startswith(kernel.read_bytes())
    rebuilt = work / "rebuilt.img"
    build_image(nasm, kernel, rebuilt)
    assert rebuilt.read_bytes() == original, "Identical inputs produced different images"

    # Check the entire load range and reject a sector past the reservation.
    padded = work / "large-kernel.bin"
    padded.write_bytes(kernel.read_bytes().ljust(0x10000, b"\x01"))
    multitrack = work / "multitrack.img"
    build_image(nasm, padded, multitrack)
    check_console(qemu, multitrack)
    with padded.open("ab") as kernel_file:
        kernel_file.write(b"\x01")
    rejected = work / "oversized.img"
    result = build_image(nasm, padded, rejected, check=False)
    assert result.returncode != 0 and b"Kernel does not fit the boot layout" in result.stderr
    assert not rejected.exists()


def command(serial, text):
    serial.sendall(text.encode("ascii") + b"\r")
    return read_prompt(serial)


def check_files(qemu, boot_image, work, minix_check, application, file_application):
    data_disk = work / "minix.img"
    contents = minix_image.image(application, file_application, link_probe=True)
    data_disk.write_bytes(contents)
    subprocess.run([str(minix_check.resolve()), str(data_disk)], check=True)
    with boot(qemu, boot_image, data_disk) as (serial, _):
        read_prompt(serial)
        assert b"etc\r\n" + minix_image.LONG_NAME.encode("ascii") + b"\r\n" in command(serial, "ls")
        assert b"welcome\r\nempty\r\nsparse\r\n" in command(serial, "ls   /etc/")
        assert minix_image.WELCOME.replace(b"\n", b"\r\n") in command(serial, "cat //etc/./welcome")
        assert b"Thirty-byte name.\r\n" in command(serial, f"cat /{minix_image.LONG_NAME}")
        assert command(serial, "cat /etc/empty") == b"cat /etc/empty\r\n" + PROMPT
        assert b"Path not found.\r\n" in command(serial, "cat /etc/missing")
        assert b"Not a directory.\r\n" in command(serial, "cat /etc/welcome/")
        assert b"Not a regular file.\r\n" in command(serial, "cat /etc")
        assert b"Usage: cat /file\r\n" in command(serial, "cat relative")
        assert b"Unknown command." in command(serial, "help unexpected")
        assert b"Data floppy I/O failed.\r\n" in command(serial, "append /etc/welcome locked")
        assert b"No data floppy is mounted." in command(serial, "open /etc/welcome")
        assert command(serial, "mount") == b"mount\r\n" + PROMPT
        assert command(serial, "open /etc/welcome") == b"open /etc/welcome\r\n0\r\n" + PROMPT
        assert command(serial, "open /etc/welcome") == b"open /etc/welcome\r\n1\r\n" + PROMPT
        assert command(serial, "read 0 4") == b"read 0 4\r\nWelc" + PROMPT
        assert command(serial, "cat /etc/empty") == b"cat /etc/empty\r\n" + PROMPT
        assert command(serial, "read 1 2") == b"read 1 2\r\nWe" + PROMPT
        assert command(serial, "seek 0 -7 end ") == b"seek 0 -7 end \r\n" + PROMPT
        assert command(serial, "read 0 12") == b"read 0 12\r\nloppy.\n" + PROMPT
        assert b"Data floppy is busy." in command(serial, "umount")
        assert b"Data floppy is read-only." in command(serial, "append /etc/empty mounted")
        assert command(serial, "close 0") == b"close 0\r\n" + PROMPT
        assert b"Invalid file descriptor." in command(serial, "read 0 1")
        assert command(serial, "open /etc/sparse") == b"open /etc/sparse\r\n0\r\n" + PROMPT
        assert command(serial, "seek 0 531456") == b"seek 0 531456\r\n" + PROMPT
        assert command(serial, "read 0 6") == b"read 0 6\r\ndouble" + PROMPT
        assert command(serial, "close 0") == b"close 0\r\n" + PROMPT
        assert command(serial, "close 1") == b"close 1\r\n" + PROMPT
        assert command(serial, "umount") == b"umount\r\n" + PROMPT

        arena = command(serial, "arena")
        for path in ("short", "badentry", "extended", "oversized"):
            assert b"Invalid or unsupported a.out image." in command(serial, f"run /{path} test")
            assert command(serial, "arena") == arena
        for path in ("hello", "hellov1", "hello"):
            assert command(serial, f"run /{path} Cupid16") == (
                f"run /{path} Cupid16\r\nHello, Cupid16\r\nExit 37\r\n".encode("ascii") + PROMPT
            )
            assert command(serial, "arena") == arena
        assert b"File syscalls passed\r\nExit 0\r\n" in command(serial, "run /fileio")
        assert command(serial, "arena") == arena

        assert command(serial, "mount") == b"mount\r\n" + PROMPT
        assert b"Hello, mounted\r\nExit 37\r\n" in command(serial, "run /hello mounted")
        assert command(serial, "open /etc/welcome") == b"open /etc/welcome\r\n0\r\n" + PROMPT
        assert command(serial, "read 0 2") == b"read 0 2\r\nWe" + PROMPT
        assert b"File syscalls passed\r\nExit 0\r\n" in command(serial, "run /fileio")
        assert command(serial, "read 0 2") == b"read 0 2\r\nlc" + PROMPT
        assert command(serial, "close 0") == b"close 0\r\n" + PROMPT
        assert command(serial, "umount") == b"umount\r\n" + PROMPT
    assert data_disk.read_bytes() == contents

    offset = minix_image.INODE_TABLE * minix_image.BLOCK + 2 * 32 + 14
    struct.pack_into("<H", contents, offset, 0xFFFF)
    corrupt_disk = work / "bad-minix.img"
    corrupt_disk.write_bytes(contents)
    with boot(qemu, boot_image, corrupt_disk) as (serial, _):
        read_prompt(serial)
        assert b"Invalid MINIX volume.\r\n" in command(serial, "cat /etc/welcome")
        assert b"Thirty-byte name.\r\n" in command(serial, f"cat /{minix_image.LONG_NAME}")

    with boot(qemu, boot_image, boot_image) as (serial, _):
        read_prompt(serial)
        assert b"Expected a MINIX V1 data floppy" in command(serial, "ls")

    with boot(qemu, boot_image, data_disk, data_writable=True) as (serial, _):
        read_prompt(serial)
        assert command(serial, "append /etc/notes first line") == b"append /etc/notes first line\r\n" + PROMPT
        assert command(serial, "append /etc/notes second line") == b"append /etc/notes second line\r\n" + PROMPT
        assert command(serial, "append /empty") == b"append /empty\r\n" + PROMPT
        assert command(serial, "append /etc/edge boundary") == b"append /etc/edge boundary\r\n" + PROMPT
        assert b"first line\r\nsecond line\r\n" in command(serial, "cat /etc/notes")
    with boot(qemu, boot_image, data_disk) as (serial, _):
        read_prompt(serial)
        assert b"first line\r\nsecond line\r\n" in command(serial, "cat /etc/notes")
        assert command(serial, "cat /empty") == b"cat /empty\r\n" + PROMPT
        assert command(serial, "cat /etc/edge").endswith(b"edgeboundary\r\n" + PROMPT)


def check_terminal_input(serial, monitor):
    launch = b"run /libc-check tty"
    serial.sendall(launch + b"\r\n")
    assert read_console(serial, b"TTY ready\r\n") == launch + b"\r\nTTY ready\r\n"

    type_keys(monitor, "a", "b", "x", "backspace", "c")
    assert read_console(serial, b"c") == b"abx\b \bc"
    assert not select([serial], [], [], 0.2)[0], "A short read returned before the line ended"
    serial.sendall(b"\x7f\t\bd\r\n")
    assert read_console(serial, b"TTY line read\r\n") == (
        b"\b \b" + b" " * 8 + b"\b \b" * 8 + b"d\r\nTTY short read\r\nTTY line read\r\n"
    )

    serial.sendall(b"tail\x04")
    assert read_console(serial, b"TTY tail\r\n") == b"tailTTY tail\r\n"
    serial.sendall(b"\x04")
    assert read_console(serial, b"TTY EOF\r\n") == b"TTY EOF\r\n"
    line = b"x" * 127
    serial.sendall(line + b"yz\n")
    assert read_prompt(serial) == line + b"\r\nExit 0\r\n" + PROMPT


def check_native_apps(qemu, boot_image, work, native_cat, libc_application, application):
    data_disk = work / "native-apps.img"
    contents = minix_image.image(application=application, native_cat=native_cat,
                                 libc_application=libc_application)
    data_disk.write_bytes(contents)
    with boot(qemu, boot_image, data_disk) as (serial, monitor):
        read_prompt(serial)
        arena = command(serial, "arena")
        welcome = minix_image.WELCOME.replace(b"\n", b"\r\n")
        stream = minix_image.STREAM.replace(b"\n", b"\r\n")
        assert command(serial, "run /bin/cat etc/stream /etc/welcome") == (
            b"run /bin/cat etc/stream /etc/welcome\r\n" + stream + welcome + b"Exit 0\r\n" + PROMPT
        )
        assert command(serial, "run /bin/cat /missing /etc/welcome") == (
            b"run /bin/cat /missing /etc/welcome\r\ncat: /missing: cannot open\r\n"
            + welcome + b"Exit 1\r\n" + PROMPT
        )
        serial.sendall(b"run /bin/cat\r")
        assert read_console(serial, b"\r\n") == b"run /bin/cat\r\n"
        type_keys(monitor, "h", "i", "ret")
        assert read_console(serial, b"hi\r\nhi\r\n") == b"hi\r\nhi\r\n"
        serial.sendall(b"\x04")
        assert read_prompt(serial) == b"Exit 0\r\n" + PROMPT

        launch = b"run /bin/cat /etc/welcome - /etc/welcome"
        serial.sendall(launch + b"\n")
        assert read_console(serial, welcome) == launch + b"\r\n" + welcome
        serial.sendall(b"serial\r\n\x04")
        assert read_prompt(serial) == b"serial\r\nserial\r\n" + welcome + b"Exit 0\r\n" + PROMPT
        assert command(serial, "run /libc-check /etc/sparse") == (
            b"run /libc-check /etc/sparse\r\nNative C runtime passed\r\nExit 23\r\n" + PROMPT
        )
        assert command(serial, "run /libc-check heap") == (
            b"run /libc-check heap\r\nNative heap passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "run /heap-legacy heap") == (
            b"run /heap-legacy heap\r\nNative heap passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "run /heap-wide wide") == (
            b"run /heap-wide wide\r\nWide heap passed\r\nNative heap passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "mount") == b"mount\r\n" + PROMPT
        assert command(serial, "open /etc/welcome") == b"open /etc/welcome\r\n0\r\n" + PROMPT
        assert command(serial, "read 0 2") == b"read 0 2\r\nWe" + PROMPT
        assert command(serial, "run /libc-check exec") == (
            b"run /libc-check exec\r\nExec failure checks passed\r\nExec replacement passed\r\nExit 41\r\n"
            + PROMPT
        )
        assert command(serial, "read 0 2") == b"read 0 2\r\nlc" + PROMPT
        assert command(serial, "close 0") == b"close 0\r\n" + PROMPT
        assert command(serial, "umount") == b"umount\r\n" + PROMPT
        assert command(serial, "run /libc-check exec-distinct") == (
            b"run /libc-check exec-distinct\r\nHello, Cupid16\r\nExit 37\r\n" + PROMPT
        )
        assert command(serial, "run /libc-check fork") == (
            b"run /libc-check fork\r\nHello, child\r\nFork and wait passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "run /libc-check clock") == (
            b"run /libc-check clock\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "run /libc-check power") == (
            b"run /libc-check power\r\nPower request guards passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "run /libc-check slots") == (
            b"run /libc-check slots\r\nProcess slots passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "run /libc-check orphan") == (
            b"run /libc-check orphan\r\nOrphan completed\r\nExit 29\r\n" + PROMPT
        )
        serial.sendall(b"run /libc-check exec-empty\r")
        assert read_console(serial, b"Exec input ready\r\n") == (
            b"run /libc-check exec-empty\r\nExec input ready\r\n"
        )
        serial.sendall(b"abcd\r")
        assert read_prompt(serial) == b"abcd\r\nEmpty startup vectors passed\r\nExit 0\r\n" + PROMPT
        check_terminal_input(serial, monitor)
        serial.sendall(b"arena\n")
        assert read_prompt(serial) == arena
    assert data_disk.read_bytes() == contents


def check_pipes(qemu, boot_image, work, native_cat, pipe_application):
    disk = work / "pipes.img"
    contents = minix_image.image(native_cat=native_cat, pipe_application=pipe_application)
    disk.write_bytes(contents)
    with boot(qemu, boot_image, disk) as (serial, _):
        read_prompt(serial)
        arena = command(serial, "arena")
        result = command(serial, "run /pipe-check")
        assert result == (
            b"run /pipe-check\r\nPipe streams passed\r\nHello from a pipe\r\nPipeline passed\r\nExit 0\r\n"
            + PROMPT
        ), result
        assert command(serial, "arena") == arena
    assert disk.read_bytes() == contents


def check_shell(qemu, boot_image, work, native_cat, native_sh, native_ls, dir_application):
    disk = work / "shell.img"
    contents = minix_image.image(native_cat=native_cat, native_sh=native_sh,
                                 native_ls=native_ls, dir_application=dir_application)
    disk.write_bytes(contents)
    shell_prompt = b"sh$ "
    welcome = minix_image.WELCOME.replace(b"\n", b"\r\n")
    with boot(qemu, boot_image, disk) as (serial, _):
        read_prompt(serial)
        arena = command(serial, "arena")
        assert command(serial, "run /dir-check") == (
            b"run /dir-check\r\nWorking directories and directory streams passed\r\nExit 0\r\n" + PROMPT
        )
        serial.sendall(b"run /bin/sh\r")
        assert read_console(serial, shell_prompt) == b"run /bin/sh\r\n" + shell_prompt
        help_text = (b"Shell builtins\r\n"
                     b"  help cd pwd echo export unset true false : exit reboot shutdown\r\n\r\n"
                     b"Run ls /bin to see installed programs. Run desktop for the graphical desktop.\r\n"
                     b"Use exit to leave the shell.\r\n")
        cases = (
            (b"help", help_text),
            (b"help | cat", help_text),
            (b"help extra || echo $?", b"sh: help: expected no arguments\r\n2\r\n"),
            (b"echo 'a | b' | cat | cat", b"a | b\r\n"),
            (b"cat /etc/stream | cat | cat", minix_image.STREAM.replace(b"\n", b"\r\n")),
            (b"false || echo $?; true && echo done", b"1\r\ndone\r\n"),
            (b"cat < /etc/welcome", welcome),
            (b": < /etc/welcome; echo still here", b"still here\r\n"),
            (b"cat < /missing || echo $?", b"sh: /missing: cannot open stdin\r\n1\r\n"),
            (b"""export COLOR='blue sky'; sh -c 'echo "${COLOR} $0 $1"' inner example""",
             b"blue sky inner example\r\n"),
            (b"""COLOR=orange sh -c 'echo "$COLOR"'; echo "$COLOR";""", b"orange\r\nblue sky\r\n"),
            (b'unset COLOR; echo ">${COLOR}<"', b"><\r\n"),
            (b"""echo 'echo stdin script' | sh -s""", b"stdin script\r\n"),
            (b"""sh -c 'echo pressure | cat | cat' || echo $?""", b"sh: cannot start command\r\n1\r\n"),
            (b"""echo skipped; | cat""", b"sh: syntax error\r\n"),
            (b"""echo skipped &&""", b"sh: syntax error\r\n"),
            (b"""missing || echo $?""", b"sh: missing: command not found\r\n127\r\n"),
            (b"""false | true && echo $?""", b"0\r\n"),
            (b"echo blocked > /etc/readonly", b"sh: /etc/readonly: cannot open stdout\r\n"),
            (b"pwd; cd /etc; pwd; cat welcome", b"/\r\n/etc\r\n" + welcome),
            (b"ls", b"welcome\r\nempty\r\nsparse\r\nedge\r\nsingle-edge\r\nwide\r\nstream\r\ndemo\r\n"),
            (b"ls -a ../bin", b".\r\n..\r\ncat\r\nsh\r\nls\r\n"),
            (b"PATH=../bin ls -d .", b".\r\n"),
            (b'cd welcome/.. || echo "$PWD"', b"sh: welcome/..: cannot change directory\r\n/etc\r\n"),
            (b'cd -; echo "$OLDPWD"; HOME=/etc; cd; pwd', b"/\r\n/etc\r\n/etc\r\n"),
            (b"cd .. | cat; pwd; cd ..; pwd", b"/etc\r\n/\r\n"),
        )
        for line, result in cases:
            serial.sendall(line + b"\r")
            actual = read_console(serial, shell_prompt)
            assert actual == line + b"\r\n" + result + shell_prompt, actual
        serial.sendall(b"exit 19\r")
        assert read_prompt(serial) == b"exit 19\r\nExit 19\r\n" + PROMPT
        assert command(serial, "run /bin/sh /etc/demo") == (
            b"run /bin/sh /etc/demo\r\nCupid16 data\r\nprevious status: 1\r\nscript: /etc/demo\r\n"
            + welcome + b"Exit 7\r\n" + PROMPT
        )
        assert command(serial, "arena") == arena
    assert disk.read_bytes() == contents


def check_native_writes(qemu, boot_image, work, native_cat, native_sh, write_application):
    disk = work / "native-writes.img"
    disk.write_bytes(minix_image.image(native_cat=native_cat, native_sh=native_sh,
                                       write_application=write_application))
    welcome = minix_image.WELCOME.replace(b"\n", b"\r\n")
    shell_prompt = b"sh$ "
    with boot(qemu, boot_image, disk, data_writable=True) as (serial, _):
        read_prompt(serial)
        arena = command(serial, "arena")
        assert command(serial, "mount") == b"mount\r\n" + PROMPT
        assert b"Data floppy is busy.\r\n" in command(serial, "runw /bin/sh")
        assert command(serial, "umount") == b"umount\r\n" + PROMPT
        assert command(serial, "runw /write-check") == (
            b"runw /write-check\r\nNative file writes passed\r\nExit 0\r\n" + PROMPT
        )
        serial.sendall(b"runw /bin/sh\r")
        assert read_console(serial, shell_prompt) == b"runw /bin/sh\r\n" + shell_prompt
        cases = (
            (b"echo replaced > /etc/log", b""),
            (b'LINES=/etc/log; echo first > "$LINES"', b""),
            (b"cat < /etc/welcome | cat >> /etc/log", b""),
            (b"echo second >> /etc/log; echo console", b"console\r\n"),
            (b"echo unused > /etc/ordered < /missing", b"sh: /missing: cannot open stdin\r\n"),
            (b"cat /etc/ordered", b""),
            (b"cd /etc; echo relative > cwd-file; cat log", b"first\r\n" + welcome + b"second\r\n"),
        )
        for line, output in cases:
            serial.sendall(line + b"\r")
            actual = read_console(serial, shell_prompt)
            assert actual == line + b"\r\n" + output + shell_prompt, actual
        serial.sendall(b"exit\r")
        assert read_prompt(serial) == b"exit\r\nExit 0\r\n" + PROMPT
        assert command(serial, "arena") == arena
    with boot(qemu, boot_image, disk) as (serial, _):
        read_prompt(serial)
        assert command(serial, "cat /etc/write-check") == (
            b"cat /etc/write-check\r\nfinal!\r\n" + PROMPT
        )
        assert command(serial, "cat /etc/log") == (
            b"cat /etc/log\r\nfirst\r\n" + welcome + b"second\r\n" + PROMPT
        )
        assert command(serial, "cat /etc/cwd-file") == (
            b"cat /etc/cwd-file\r\nrelative\r\n" + PROMPT
        )


def check_directory_mutations(qemu, boot_image, work, native_sh, native_ls, native_mkdir,
                              native_rmdir, dir_application):
    disk = work / "directories.img"
    disk.write_bytes(minix_image.image(native_sh=native_sh, native_ls=native_ls,
                                       dir_application=dir_application, native_mkdir=native_mkdir,
                                       native_rmdir=native_rmdir))
    shell_prompt = b"sh$ "
    with boot(qemu, boot_image, disk, data_writable=True) as (serial, _):
        read_prompt(serial)
        arena = command(serial, "arena")
        assert command(serial, "run /bin/mkdir /locked") == (
            b"run /bin/mkdir /locked\r\nmkdir: /locked: read-only filesystem\r\nExit 1\r\n" + PROMPT
        )
        assert command(serial, "run /bin/mkdir -p /etc") == b"run /bin/mkdir -p /etc\r\nExit 0\r\n" + PROMPT
        assert command(serial, "runw /dir-check mutate") == (
            b"runw /dir-check mutate\r\nDirectory mutations passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "runw /dir-check link") == (
            b"runw /dir-check link\r\nNative hard links passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "runw /dir-check symlink") == (
            b"runw /dir-check symlink\r\nNative symbolic links passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "runw /dir-check clock") == (
            b"runw /dir-check clock\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "runw /dir-check rename") == (
            b"runw /dir-check rename\r\nNative rename passed\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "runw /dir-check unlink") == (
            b"runw /dir-check unlink\r\nNative unlink passed\r\nExit 0\r\n" + PROMPT
        )
        serial.sendall(b"runw /bin/sh\r")
        assert read_console(serial, shell_prompt) == b"runw /bin/sh\r\n" + shell_prompt
        cases = (
            (b"mkdir -p -m 0750 /project/cache/staging/", b""),
            (b"rmdir /project || echo $?", b"rmdir: /project: directory not empty\r\n1\r\n"),
            (b"cd /project/cache; rmdir ../cache || pwd",
             b"rmdir: ../cache: directory in use\r\n/project/cache\r\n"),
            (b"cd /; rmdir -p /project/cache/staging", b""),
            (b"ls -d project || echo $?", b"ls: project: path not found\r\n1\r\n"),
            (b"mkdir -p kept/sub; cd kept/sub; echo preserved > note", b""),
            (b"mkdir -m 078 bad || echo $?", b"usage: mkdir [-p] [-m octal-mode] directory ...\r\n2\r\n"),
            (b"cd /; mkdir -- -dir; rmdir -- -dir", b""),
        )
        for line, result in cases:
            serial.sendall(line + b"\r")
            actual = read_console(serial, shell_prompt)
            assert actual == line + b"\r\n" + result + shell_prompt, actual
        serial.sendall(b"exit\r")
        assert read_prompt(serial) == b"exit\r\nExit 0\r\n" + PROMPT
        assert command(serial, "arena") == arena
    with boot(qemu, boot_image, disk) as (serial, _):
        read_prompt(serial)
        assert command(serial, "run /dir-check saved-time") == (
            b"run /dir-check saved-time\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "run /bin/ls /kept") == b"run /bin/ls /kept\r\nsub\r\nExit 0\r\n" + PROMPT
        assert command(serial, "cat /kept/sub/note") == b"cat /kept/sub/note\r\npreserved\r\n" + PROMPT
        assert command(serial, "cat /etc/hard-link") == b"cat /etc/hard-link\r\nab" + PROMPT
        assert command(serial, "cat /etc/absent-file") == b"cat /etc/absent-file\r\nmade" + PROMPT
        assert command(serial, "cat /etc/move-two") == b"cat /etc/move-two\r\na" + PROMPT
        assert command(serial, "run /bin/ls /holder/tree") == (
            b"run /bin/ls /holder/tree\r\nchild\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "cat /etc/hard-original") == (
            b"cat /etc/hard-original\r\nPath not found.\r\n" + PROMPT
        )
        assert command(serial, "run /bin/ls -d /project").endswith(b"Exit 1\r\n" + PROMPT)


def check_system_root(qemu, boot_image, work, root):
    session = work / "system-session.img"
    shutil.copyfile(root, session)
    with boot(qemu, boot_image, session, data_writable=True) as (serial, _):
        read_prompt(serial)
        welcome = b"Welcome to Cupid16.\r\n"
        assert command(serial, "run /bin/cat /etc/motd") == (
            b"run /bin/cat /etc/motd\r\n" + welcome + b"Exit 0\r\n" + PROMPT
        )
        assert command(serial, "run /bin/ls /") == (
            b"run /bin/ls /\r\nbin\r\nboot\r\ndev\r\netc\r\nhome\r\nlib\r\n"
            b"mnt\r\nopt\r\nroot\r\nsbin\r\ntmp\r\nusr\r\nvar\r\nExit 0\r\n" + PROMPT
        )
        serial.sendall(b"runw /bin/sh\r")
        shell_prompt = b"sh$ "
        assert read_console(serial, shell_prompt) == b"runw /bin/sh\r\n" + shell_prompt
        cases = (
            (b"cd /var; mkdir -p state/tmp; rmdir state/tmp", b""),
            (b"echo saved > state/run; echo stale > state/old", b""),
            (b"touch state/run; cat state/run", b"saved\r\n"),
            (b"touch -c absent; ls -d absent || echo $?", b"ls: absent: path not found\r\n1\r\n"),
            (b"touch -r /etc/motd -- -new; ls -- -new; rm -- -new", b"-new\r\n"),
            (b"rm missing state/old || echo $?", b"rm: missing: path not found\r\n1\r\n"),
            (b"rm -f missing; echo dash > -note; rm -- -note", b""),
            (b"rm -f state || echo $?", b"rm: state: is a directory\r\n1\r\n"),
            (b"ln state/run state/alias; echo shared >> state/alias", b""),
            (b"ln state/run state/alias || echo $?",
             b"ln: state/run -> state/alias: destination already exists\r\n1\r\n"),
            (b"mkdir links; ln state/run state/alias links", b""),
            (b"ln state/run; cat run; rm run", b"saved\r\nshared\r\n"),
            (b"echo dash > ./-dash; ln -- -dash links; rm -- -dash", b""),
            (b"ln -s state/run indirect; cat indirect", b"saved\r\nshared\r\n"),
            (b"ln -s missing state/dangling; echo through > state/dangling", b""),
            (b"ln -s /bin/cat tool; ./tool state/missing", b"through\r\n"),
            (b"ln -s state state-path; cd state-path; pwd; cd /var", b"/var/state\r\n"),
            (b"echo old > overwritten; echo new > moving; mv -f moving overwritten", b""),
            (b"mkdir -p tree/child; echo moved > tree/child/note; mv tree links", b""),
            (b"echo one > m1; echo two > m2; mv m1 m2 links", b""),
            (b"ln -s links/m1 name; mv name moved-link; cat moved-link", b"one\r\n"),
        )
        for line, output in cases:
            serial.sendall(line + b"\r")
            actual = read_console(serial, shell_prompt)
            assert actual == line + b"\r\n" + output + shell_prompt, actual
        serial.sendall(b"exit\r")
        assert read_prompt(serial) == b"exit\r\nExit 0\r\n" + PROMPT
    with boot(qemu, boot_image, session) as (serial, _):
        read_prompt(serial)
        for name in ("state/run", "state/alias", "links/run", "links/alias", "indirect"):
            path = "/var/" + name
            assert command(serial, "cat " + path) == (
                ("cat " + path + "\r\nsaved\r\nshared\r\n").encode("ascii") + PROMPT
            )
        assert command(serial, "cat /var/links/-dash") == b"cat /var/links/-dash\r\ndash\r\n" + PROMPT
        assert command(serial, "cat /var/state/dangling") == (
            b"cat /var/state/dangling\r\nthrough\r\n" + PROMPT
        )
        for name, value in (("overwritten", "new"), ("links/tree/child/note", "moved"),
                            ("links/m1", "one"), ("links/m2", "two"), ("moved-link", "one")):
            path = "/var/" + name
            assert command(serial, "cat " + path) == (
                ("cat " + path + "\r\n" + value + "\r\n").encode("ascii") + PROMPT
            )
        assert command(serial, "run /bin/mv /var/links/m1 /var/extra") == (
            b"run /bin/mv /var/links/m1 /var/extra\r\n"
            b"mv: /var/links/m1 -> /var/extra: read-only filesystem\r\nExit 1\r\n" + PROMPT
        )
        assert command(serial, "run /bin/ln -s later /var/read-only") == (
            b"run /bin/ln -s later /var/read-only\r\n"
            b"ln: later -> /var/read-only: read-only filesystem\r\nExit 1\r\n" + PROMPT
        )
        assert command(serial, "run /bin/ln /var/state/run /var/extra") == (
            b"run /bin/ln /var/state/run /var/extra\r\n"
            b"ln: /var/state/run -> /var/extra: read-only filesystem\r\nExit 1\r\n" + PROMPT
        )
        assert command(serial, "cat /var/state/old") == (
            b"cat /var/state/old\r\nPath not found.\r\n" + PROMPT
        )
        assert command(serial, "run /bin/rm -f /var/state/old") == (
            b"run /bin/rm -f /var/state/old\r\nExit 0\r\n" + PROMPT
        )
        assert command(serial, "run /bin/rm /var/state/run") == (
            b"run /bin/rm /var/state/run\r\nrm: /var/state/run: read-only filesystem\r\n"
            b"Exit 1\r\n" + PROMPT
        )
    with boot(qemu, boot_image, root) as (serial, _):
        read_prompt(serial)
        assert command(serial, "ls /var") == b"ls /var\r\n.\r\n..\r\n" + PROMPT


def check_system_boot(qemu, image, work, debug=False, disk_geometry=None):
    session = work / "boot-session.img"
    shutil.copyfile(image, session)
    shell_prompt = b"sh$ "
    with boot(qemu, session, system_writable=True, disk_geometry=disk_geometry) as (serial, _):
        banner = read_console(serial, shell_prompt)
        drive = b"80" if disk_geometry else b"00"
        assert (b"Debug build. Boot drive 0x" + drive in banner) == debug, banner
        serial.sendall(b"cat /etc/motd\r")
        assert read_console(serial, shell_prompt) == (
            b"cat /etc/motd\r\nWelcome to Cupid16.\r\n" + shell_prompt
        )
        serial.sendall(b"date\r")
        output = read_console(serial, shell_prompt)
        assert re.fullmatch(rb"date\r\n2000-02-29 12:34:[0-5][0-9] UTC\r\nsh\$ ", output), output
        serial.sendall(b"echo stored > /var/saved\r")
        assert read_console(serial, shell_prompt) == b"echo stored > /var/saved\r\n" + shell_prompt
        serial.sendall(b"exit 12\r")
        assert read_prompt(serial) == b"exit 12\r\nExit 12\r\n" + PROMPT
        assert command(serial, "cat /var/saved") == b"cat /var/saved\r\nstored\r\n" + PROMPT
    with boot(qemu, session, disk_geometry=disk_geometry) as (serial, _):
        read_console(serial, shell_prompt)
        serial.sendall(b"cat /var/saved\r")
        assert read_console(serial, shell_prompt) == b"cat /var/saved\r\nstored\r\n" + shell_prompt

    return session

def check_startup_modes(qemu, nasm, work, image, shell, disk_geometry=None):
    settings = work / "boot.conf"
    fixture = work / "startup.img"
    shell_prompt = b"sh$ "
    invalid = b"Use mode=console, mode=desktop, mode=safe or mode=recovery in /etc/boot.conf.\r\n"
    builder = [sys.executable, "Tools/build_minix.py", "--nasm", nasm,
               "--kernel", str(image.with_name("kernel.bin")), "--program", str(shell), "/bin/sh"]
    if disk_geometry:
        builder.append("--hard-disk")
    boot_sector = work / "shift-loader.bin"
    drive = "0x80" if disk_geometry else "1"
    subprocess.run([nasm, "-f", "bin", f"-DTARGET_DRIVE={drive}", "-o", str(boot_sector),
                    "Tests/recovery_boot.asm"], check=True)
    first_floppy = work / "shift-loader.img"
    first_floppy.write_bytes(boot_sector.read_bytes().ljust(1440 * 1024, b"\0"))

    subprocess.run([*builder, str(fixture)], check=True)
    with boot(qemu, fixture, disk_geometry=disk_geometry) as (serial, _):
        assert read_console(serial, shell_prompt).endswith(shell_prompt)
    settings.touch()
    subprocess.run([*builder, "--file", str(settings), "/etc/boot.conf/entry", str(fixture)], check=True)
    with boot(qemu, fixture, disk_geometry=disk_geometry) as (serial, _):
        assert read_prompt(serial).endswith(b"Not a regular file.\r\n" + PROMPT)

    for content, message in (
        (b"", invalid),
        (b"mode=recovery\r\n", b"Recovery selected in /etc/boot.conf.\r\n"),
        (b"mode=bad\n", invalid),
        (b"mode=console\0", invalid),
        (b"mode=desktop\nmode=safe\n", invalid),
        (b"mode=safe\0", invalid),
        (b"mode=console" + b" " * 20 + b"x", invalid),
    ):
        settings.write_bytes(content)
        subprocess.run([*builder, "--file", str(settings), "/etc/boot.conf", str(fixture)], check=True)
        with boot(qemu, fixture, disk_geometry=disk_geometry) as (serial, _):
            assert read_prompt(serial).endswith(message + PROMPT)

    with boot(qemu, fixture, disk_geometry=disk_geometry, first_floppy=first_floppy,
              system_writable=True) as (serial, monitor):
        wait_for_video(monitor, work, b"Waiting for Shift")
        key = "shift_r" if disk_geometry else "shift"
        qmp(monitor, "input-send-event", events=[key_event(key, True)])
        try:
            assert read_prompt(serial).endswith(b"Recovery selected at the keyboard.\r\n" + PROMPT)
        finally:
            qmp(monitor, "input-send-event", events=[key_event(key, False)])
        serial.sendall(b"runw /bin/sh\r")
        assert read_console(serial, shell_prompt).endswith(shell_prompt)
        serial.sendall(b"echo mode=console > /etc/boot.conf\r")
        assert read_console(serial, shell_prompt) == b"echo mode=console > /etc/boot.conf\r\n" + shell_prompt
        assert command(serial, "exit").endswith(b"Exit 0\r\n" + PROMPT)
    with boot(qemu, fixture, disk_geometry=disk_geometry) as (serial, _):
        assert read_console(serial, shell_prompt).endswith(shell_prompt)


def wait_for_power(monitor, reason):
    for line in monitor:
        event = json.loads(line)
        if event.get("event") == "SHUTDOWN":
            assert event["data"]["guest"] and event["data"]["reason"] == reason, event
            return
    raise AssertionError(f"No QEMU shutdown event for {reason}")


def check_console_power(qemu, image, work, disk_geometry=None, from_shell=False):
    session = work / "power-session.img"
    shutil.copyfile(image, session)
    with boot(qemu, session, system_writable=True, disk_geometry=disk_geometry) as (serial, monitor):
        read_console(serial, b"sh$ ")
        serial.sendall(b"echo saved > /var/power\r")
        assert read_console(serial, b"sh$ ") == b"echo saved > /var/power\r\nsh$ "
        if from_shell:
            serial.sendall(b"reboot now\r")
            assert read_console(serial, b"sh$ ") == (
                b"reboot now\r\nsh: reboot: expected no arguments\r\nsh$ "
            )
            serial.sendall(b"reboot | cat\r")
            assert read_console(serial, b"sh$ ") == (
                b"reboot | cat\r\nsh: reboot: requires the foreground session leader\r\nsh$ "
            )
        else:
            serial.sendall(b"exit\r")
            read_prompt(serial)
            assert command(serial, "mount") == b"mount\r\n" + PROMPT
            assert command(serial, "open /var/power") == b"open /var/power\r\n0\r\n" + PROMPT
        serial.sendall(b"reboot\r")
        wait_for_power(monitor, "guest-reset")

    with boot(qemu, session, disk_geometry=disk_geometry) as (serial, monitor):
        read_console(serial, b"sh$ ")
        serial.sendall(b"cat /var/power\r")
        assert read_console(serial, b"sh$ ") == b"cat /var/power\r\nsaved\r\nsh$ "
        if not from_shell:
            serial.sendall(b"exit\r")
            read_prompt(serial)
        serial.sendall(b"shutdown\r")
        wait_for_power(monitor, "guest-shutdown")


def system_inode(data, number):
    imap, zmap = struct.unpack_from("<HH", data, 1028)
    return (2 + imap + zmap) * 1024 + (number - 1) * 32


def system_pointers(data, inode):
    size = struct.unpack_from("<I", data, inode + 4)[0]
    blocks = (size + 1023) // 1024
    direct = [inode + 14 + index * 2 for index in range(min(blocks, 7))]
    if blocks <= 7:
        return direct
    table = struct.unpack_from("<H", data, inode + 28)[0] * 1024
    return direct + [table + index * 2 for index in range(blocks - 7)]


def system_entry(data, directory, name):
    for pointer in system_pointers(data, directory):
        start = struct.unpack_from("<H", data, pointer)[0] * 1024
        for offset in range(start, start + 1024, 32):
            number, component = struct.unpack_from("<H30s", data, offset)
            if number and component.rstrip(b"\0") == name:
                return number, offset
    raise AssertionError(f"Missing fixture entry {name!r}")


def relocate_kernel(data, offsets, last_zone):
    first_zone = struct.unpack_from("<H", data, 1032)[0]
    zone_map = (2 + struct.unpack_from("<H", data, 1028)[0]) * 1024

    # Move every kernel block across tracks in reverse sector order.
    for index, pointer in enumerate(offsets):
        source = struct.unpack_from("<H", data, pointer)[0]
        target = last_zone - 3 * index
        old_bit, new_bit = source - first_zone + 1, target - first_zone + 1
        assert not data[zone_map + new_bit // 8] & (1 << (new_bit % 8))
        data[target * 1024:(target + 1) * 1024] = data[source * 1024:(source + 1) * 1024]
        data[source * 1024:(source + 1) * 1024] = bytes(1024)
        data[zone_map + old_bit // 8] &= ~(1 << (old_bit % 8))
        data[zone_map + new_bit // 8] |= 1 << (new_bit % 8)
        struct.pack_into("<H", data, pointer, target)


def check_system_layout(qemu, nasm, image, shell, work):
    fixture = work / "fragmented.img"
    core = work / "large-system-kernel.bin"
    core.write_bytes(image.with_name("kernel.bin").read_bytes().ljust(0xffff, b"\x01"))
    empty = work / "empty"
    empty.touch()
    args = [sys.executable, "Tools/build_minix.py", "--nasm", nasm, "--kernel", str(core),
            "--program", str(shell), "/bin/sh"]
    for index in range(224):
        args.extend(("--file", str(empty), f"/boot/a{index:03}"))
    subprocess.run([*args, str(fixture)], check=True)
    data = bytearray(fixture.read_bytes())
    assert len(data) == 1440 * 1024 and data[510:512] == b"\x55\xaa"

    boot_directory, _ = system_entry(data, system_inode(data, 1), b"boot")
    boot_inode = system_inode(data, boot_directory)
    kernel, name_offset = system_entry(data, boot_inode, b"kernel")
    pointers = system_pointers(data, boot_inode)
    assert len(pointers) == 8 and name_offset // 1024 == struct.unpack_from("<H", data, pointers[-1])[0]
    offsets = system_pointers(data, system_inode(data, kernel))
    assert len(offsets) == 64
    relocate_kernel(data, offsets, 1400)
    fixture.write_bytes(data)
    with boot(qemu, fixture) as (serial, _):
        read_console(serial, b"sh$ ")

    bin_directory, _ = system_entry(data, system_inode(data, 1), b"bin")
    _, shell_name = system_entry(data, system_inode(data, bin_directory), b"sh")
    data[shell_name + 2] = ord("x")
    fixture.write_bytes(data)
    with boot(qemu, fixture) as (serial, _):
        assert b"Path not found.\r\n" in read_prompt(serial)
        assert b"xh\r\n" in command(serial, "ls /bin")
        assert b"Free paragraphs:" in command(serial, "arena")

    last_zone = 1400 - 3 * (len(offsets) - 1)
    data[last_zone * 1024 + 1022] ^= 1
    fixture.write_bytes(data)
    check_boot_message(qemu, fixture, work, b"Cupid16: kernel checksum failed")
    data[name_offset + 2] = ord("x")
    fixture.write_bytes(data)
    check_boot_message(qemu, fixture, work, b"Cupid16: /boot/kernel missing")
    data[520] ^= 1
    fixture.write_bytes(data)
    check_boot_message(qemu, fixture, work, b"Cupid16: boot block checksum failed")

    with core.open("ab") as oversized:
        oversized.write(b"\x01\x01")
    rejected = work / "oversized-minix.img"
    result = subprocess.run([*args, str(rejected)], capture_output=True)
    assert result.returncode == 1 and b"exceeds the 65536-byte limit" in result.stderr, result.stderr
    assert not rejected.exists()


def write_partition_fixture(path, master, start, volume, total):
    with path.open("wb") as disk:
        disk.write(master)
        disk.seek(start * 512)
        disk.write(volume)
        disk.truncate(total * 512)


def check_hard_disk_layout(qemu, nasm, image, shell, work):
    core = work / "large-hard-disk-kernel.bin"
    core.write_bytes(image.with_name("kernel.bin").read_bytes().ljust(0x10000, b"\x01"))
    image = work / "large-hard-disk.img"
    subprocess.run([sys.executable, "Tools/build_minix.py", "--nasm", nasm, "--hard-disk",
                    "--kernel", str(core), "--file", "Installed/etc/motd", "/etc/motd",
                    "--program", str(shell), "/bin/sh", "--program", str(shell.with_name("cat")),
                    "/bin/cat", "--program", str(shell.with_name("date")), "/bin/date", str(image)],
                   check=True)
    geometry = (512, 8, 32)
    start = 70000
    total = geometry[0] * geometry[1] * geometry[2]
    with image.open("rb") as disk:
        master = bytearray(disk.read(512))
        source, sectors = struct.unpack_from("<II", master, 454)
        assert image.stat().st_size == 512 * 615 * 4 * 17
        assert master[446] == 0x80 and master[450] == 0x81 and master[-2:] == b"\x55\xaa"
        assert source == 4 * 17 and sectors == 32768
        disk.seek(source * 512)
        volume = bytearray(disk.read(sectors * 512))
    boot_dir, _ = system_entry(volume, system_inode(volume, 1), b"boot")
    kernel, _ = system_entry(volume, system_inode(volume, boot_dir), b"kernel")
    offsets = system_pointers(volume, system_inode(volume, kernel))
    assert len(offsets) == 64
    relocate_kernel(volume, offsets, 16000)
    fixture = work / "partition.img"

    # Put the only active partition in slot four, above LBA 65535. Zero the
    # legacy CHS fields so the loader has to use the LBA and BIOS geometry.
    master[446:462] = bytes(16)
    struct.pack_into("<B3sB3sII", master, 494, 0x80, bytes(3), 0x81, bytes(3), start, sectors)
    write_partition_fixture(fixture, master, start, volume, total)
    session = check_system_boot(qemu, fixture, work, disk_geometry=geometry)
    prefix_bytes = start * 512
    suffix_start = (start + sectors) * 512
    with session.open("rb") as disk, fixture.open("rb") as original:
        assert disk.read(prefix_bytes) == original.read(prefix_bytes)
        disk.seek(suffix_start)
        original.seek(suffix_start)
        assert disk.read() == original.read()

    master[494] = 0
    write_partition_fixture(fixture, master, start, volume, total)
    check_boot_message(qemu, fixture, work, b"Cupid16: no active partition", geometry)
    master[494] = 0x80
    master[446] = 0x80
    write_partition_fixture(fixture, master, start, volume, total)
    check_boot_message(qemu, fixture, work, b"Cupid16: invalid boot partition", geometry)
    master[446] = 0
    struct.pack_into("<I", master, 506, total - start + 1)
    write_partition_fixture(fixture, master, start, volume, total)
    check_boot_message(qemu, fixture, work, b"Cupid16: invalid boot partition", geometry)
    struct.pack_into("<I", master, 506, sectors - 2)
    write_partition_fixture(fixture, master, start, volume, total)
    check_boot_message(qemu, fixture, work, b"Cupid16: invalid system volume", geometry)


def check_root_builder(qemu, boot_image, work):
    builder = [sys.executable, "Tools/build_minix.py"]
    packed = work / "packed-root.img"
    source = work / "file"
    empty = work / "empty"
    single = 7 * 1024
    double = (7 + 512) * 1024
    source.write_bytes(b"D" * single + b"S" * (double - single) + b"double")
    empty.touch()
    regular = ["--file", str(source), "/home/data/large"]
    zero = ["--file", str(empty), "/home/data/empty"]
    subprocess.run([*builder, *regular, *zero, str(packed)], check=True)
    expected = packed.read_bytes()
    subprocess.run([*builder, *zero, *regular, str(packed)], check=True)
    assert packed.read_bytes() == expected

    for extra, error in (
        (regular, b"already in use"),
        (["--file", str(empty), "/home/" + "a" * 31], b"Invalid MINIX path"),
        (["--file", str(empty), "/home/data/large/child"], b"occupies a parent"),
    ):
        result = subprocess.run([*builder, *regular, *extra, str(packed)], capture_output=True)
        assert result.returncode == 1 and error in result.stderr, result.stderr
        assert packed.read_bytes() == expected

    source.write_bytes(b"x" * (1440 * 1024))
    result = subprocess.run([*builder, *regular, str(packed)], capture_output=True)
    assert result.returncode == 1 and b"no free data zones" in result.stderr, result.stderr
    assert packed.read_bytes() == expected

    with boot(qemu, boot_image, packed) as (serial, _):
        read_prompt(serial)
        assert command(serial, "cat /home/data/empty") == b"cat /home/data/empty\r\n" + PROMPT
        assert command(serial, "mount") == b"mount\r\n" + PROMPT
        assert command(serial, "open /home/data/large") == b"open /home/data/large\r\n0\r\n" + PROMPT
        for offset, data in ((single - 1, b"DS"), (double - 1, b"Sd")):
            seek = f"seek 0 {offset}"
            assert command(serial, seek) == seek.encode("ascii") + b"\r\n" + PROMPT
            assert command(serial, "read 0 2") == b"read 0 2\r\n" + data + PROMPT


def check_relocated_programs(nasm, qemu, boot_images, work):
    far = work / "far.aout"
    subprocess.run([nasm, "-f", "bin", "-o", str(far), "Tests/far_text.asm"], check=True)
    raw = far.read_bytes()
    near_size, = struct.unpack_from("<I", raw, 8)
    far_size, = struct.unpack_from("<I", raw, 48)
    start = 64 + near_size
    far_code = raw[start:start + far_size]
    stream = packed_image.Stream(far_code[-1])
    stream.literals(far_code[:-1])
    stored = stream.finish()
    packed = bytearray(raw[:start] + stored + raw[start + far_size:])
    struct.pack_into("<H", packed, 60, len(stored))

    near_path = work / "near-rel.aout"
    subprocess.run([nasm, "-f", "bin", "-o", str(near_path), "Tests/near_reloc.asm"], check=True)
    near = near_path.read_bytes()

    def change(image, offset, fmt, value):
        result = bytearray(image)
        struct.pack_into(fmt, result, offset, value)
        return result

    # Only the record in the second input window patches the word read at startup.
    many = change(near[:-8], 12, "<I", 4) + bytes(2)
    many = change(many, 36, "<I", 65 * 8)
    many += struct.pack("<IHH", 2, 0xfffd, 80) * 64 + near[-8:]
    programs = {
        "many-rel": many,
        "far": raw, "far-packed": packed, "near-rel": near,
        "bad-rel": change(raw, -2, "<H", 81),
        "bad-symbol": change(raw, -4, "<H", 0xfffc),
        "bad-offset": change(raw, -8, "<I", 0x10000),
        "cross-end": change(near, -8, "<I", 1),
        "no-far": change(near, -4, "<H", 0xfffb),
        "unaligned-table": change(raw, 32, "<I", 7),
        "short-table": raw[:-1],
        "nonzero-base": change(raw, 44, "<I", 1),
        "oversize-far": change(raw, 48, "<I", 65536),
    }
    image = work / "relocated.img"
    builder = [sys.executable, "Tools/build_minix.py"]
    for name, contents in programs.items():
        source = work / (name + ".aout")
        source.write_bytes(contents)
        builder.extend(["--program", str(source), "/bin/" + name])
    subprocess.run([*builder, str(image)], check=True)
    statuses = {"far": 42, "far-packed": 42, "near-rel": 24, "many-rel": 24}
    for boot_image in boot_images:
        with boot(qemu, boot_image, image) as (serial, _):
            read_prompt(serial)
            arena = command(serial, "arena")
            for name in programs:
                expected = (f"Exit {statuses[name]}" if name in statuses
                            else "Invalid or unsupported a.out image.")
                cmd = f"run /bin/{name}"
                result = command(serial, cmd)
                assert result == f"{cmd}\r\n{expected}\r\n".encode() + PROMPT, result
                assert command(serial, "arena") == arena


def check_packed_programs(qemu, boot_images, work, application, shell):
    programs = packed_image.fixtures(application)
    image = work / "packed.img"
    builder = [sys.executable, "Tools/build_minix.py"]
    for name, payload in programs.items():
        source = work / f"{name}.aout"
        source.write_bytes(payload)
        builder.extend(("--program", str(source), f"/bin/{name}"))
    launch = work / "launch"
    launch.write_text("short-stream test || echo refused $?\nunset PWD\npacked startup\nexit $?\n",
                      encoding="ascii")
    subprocess.run([*builder, "--program", str(shell), "/bin/sh", "--file", str(launch),
                    "/etc/launch", str(image)], check=True)
    original = image.read_bytes()
    for boot_image in boot_images:
        with boot(qemu, boot_image, image) as (serial, _):
            read_prompt(serial)
            arena = command(serial, "arena")
            valid = ("packed", "packed-text", "packed-data", "extended")
            for name in programs:
                result = command(serial, f"run /bin/{name} test")
                if name in valid:
                    assert b"Hello, test\r\nExit 37\r\n" in result, result
                else:
                    assert b"Invalid or unsupported a.out image.\r\n" in result, result
                assert command(serial, "arena") == arena
            result = command(serial, "run /bin/sh /etc/launch")
            assert result == (
                b"run /bin/sh /etc/launch\r\nsh: short-stream: cannot execute\r\n"
                b"refused 126\r\nHello, startup\r\nExit 37\r\n" + PROMPT
            ), result
            assert command(serial, "arena") == arena
    assert image.read_bytes() == original


def check_boot(args):
    check_console(args.qemu, args.release, full=True)
    print("Release console, keyboard, serial input, IRQ0, and arena reporting passed")
    check_console(args.qemu, args.debug, debug=True, full=True)
    print("Debug console, paragraph allocator, and scheduler tests passed")
    with TemporaryDirectory(prefix="cupid16-") as temporary:
        work = Path(temporary)
        check_system_boot(args.qemu, args.system_release, work)
        check_system_boot(args.qemu, args.system_debug, work, debug=True)
        check_system_layout(args.qemu, args.nasm, args.system_release, args.sh, work)
        print("Single-floppy shell, recovery, fragmented boot and reboot persistence passed")
        check_system_boot(args.qemu, args.hard_disk_release, work, disk_geometry=HARD_DISK_GEOMETRY)
        check_system_boot(args.qemu, args.hard_disk_debug, work, debug=True,
                          disk_geometry=HARD_DISK_GEOMETRY)
        check_hard_disk_layout(args.qemu, args.nasm, args.hard_disk_release, args.sh, work)
        print("Hard disk boot, BIOS geometry, partition bounds and reboot persistence passed")
        check_startup_modes(args.qemu, args.nasm, work, args.system_release, args.sh)
        check_startup_modes(args.qemu, args.nasm, work, args.hard_disk_release, args.sh,
                            disk_geometry=HARD_DISK_GEOMETRY)
        print("Startup configuration, keyboard recovery and boot-volume repair passed")
        for from_shell in (False, True):
            check_console_power(args.qemu, args.system_release, work, from_shell=from_shell)
            check_console_power(args.qemu, args.hard_disk_debug, work, disk_geometry=HARD_DISK_GEOMETRY,
                                from_shell=from_shell)
        print("Shell and monitor power commands preserved data across reboot on both media")
        check_layout(args.nasm, args.qemu, args.release, work)
        print("Image layout, reproducibility, and multi-track loading passed")
        check_corruption(args.qemu, args.release, work)
        print("Corrupt payload rejection passed")


def check_minix(args):
    with TemporaryDirectory(prefix="cupid16-") as temporary:
        work = Path(temporary)
        check_files(args.qemu, args.release, work, args.minix_check, args.app.read_bytes(),
                    args.file_app.read_bytes())
        print("MINIX file commands, a.out execution, native file syscalls, and reboot persistence passed")
        check_native_writes(args.qemu, args.release, work, args.cat.read_bytes(),
                            args.sh.read_bytes(), args.write_app.read_bytes())
        print("Native file writes, shell output redirection, and reboot persistence passed")
        for image in (args.release, args.debug):
            check_directory_mutations(args.qemu, image, work, args.sh.read_bytes(),
                                      args.ls.read_bytes(), args.mkdir.read_bytes(), args.rmdir.read_bytes(),
                                      args.dir_app.read_bytes())
        print("Native directory changes, rename, links, and unlink passed in both builds")
        check_system_root(args.qemu, args.release, work, args.system_root)
        print("Installed root hierarchy, ln, rm, mv, and writable session persistence passed")
        check_root_builder(args.qemu, args.release, work)
        print("Root image reproducibility, failure handling, and indirect data passed")


def check_programs(args):
    with TemporaryDirectory(prefix="cupid16-") as temporary:
        work = Path(temporary)
        check_native_apps(args.qemu, args.release, work, args.cat.read_bytes(),
                          args.libc_app.read_bytes(), args.app.read_bytes())
        print("Native C startup, heap, process, file and terminal reads, and cat passed")
        check_pipes(args.qemu, args.release, work, args.cat.read_bytes(), args.pipe_app.read_bytes())
        print("Pipe blocking, byte order, descriptor copies, and native pipeline passed")
        check_shell(args.qemu, args.release, work, args.cat.read_bytes(), args.sh.read_bytes(),
                    args.ls.read_bytes(), args.dir_app.read_bytes())
        print("Native shell, working directories, directory streams, and ls passed")
        check_packed_programs(args.qemu, (args.release, args.debug), work,
                              args.app.read_bytes(), args.sh)
        print("Packed near text and data, malformed streams, and execve cleanup passed")
        check_relocated_programs(args.nasm, args.qemu, (args.release, args.debug), work)
        print("Relocations, far calls, IRQ0 dispatch and image replacement passed in both builds")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--suite", choices=("all", "boot", "minix", "programs"), default="all")
    parser.add_argument("--nasm", required=True)
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--minix-check", type=Path, required=True)
    parser.add_argument("--app", type=Path, required=True)
    parser.add_argument("--file-app", type=Path, required=True)
    parser.add_argument("--cat", type=Path, required=True)
    parser.add_argument("--libc-app", type=Path, required=True)
    parser.add_argument("--pipe-app", type=Path, required=True)
    parser.add_argument("--sh", type=Path, required=True)
    parser.add_argument("--ls", type=Path, required=True)
    parser.add_argument("--write-app", type=Path, required=True)
    parser.add_argument("--dir-app", type=Path, required=True)
    parser.add_argument("--mkdir", type=Path, required=True)
    parser.add_argument("--rmdir", type=Path, required=True)
    parser.add_argument("--system-root", type=Path, required=True)
    parser.add_argument("--system-release", type=Path, required=True)
    parser.add_argument("--system-debug", type=Path, required=True)
    parser.add_argument("--hard-disk-release", type=Path, required=True)
    parser.add_argument("--hard-disk-debug", type=Path, required=True)
    parser.add_argument("release", type=Path)
    parser.add_argument("debug", type=Path)
    args = parser.parse_args()
    if args.suite in ("all", "boot"):
        check_boot(args)
    if args.suite in ("all", "minix"):
        check_minix(args)
    if args.suite in ("all", "programs"):
        check_programs(args)


if __name__ == "__main__":
    main()
