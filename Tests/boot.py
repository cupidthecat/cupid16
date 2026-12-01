"""Boot floppy images and check the console, IRQ0, and loader errors."""

import argparse
from contextlib import contextmanager
import json
from pathlib import Path
import re
import socket
import subprocess
import sys
from tempfile import TemporaryDirectory, TemporaryFile
import time

TIMEOUT = 20
PROMPT = b"cupid16> "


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
def boot(qemu, image):
    with listen() as serial, listen() as monitor, TemporaryFile() as errors:
        args = [
            qemu, "-machine", "pc", "-m", "4", "-display", "none", "-no-reboot",
            "-boot", "order=a", "-drive",
            f"file={image},if=floppy,format=raw,readonly=on",
            "-serial", qemu_address(serial), "-qmp", qemu_address(monitor),
        ]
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


def read_prompt(serial):
    buffer = bytearray()
    deadline = time.monotonic() + TIMEOUT
    while not buffer.endswith(PROMPT):
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise AssertionError(f"Console did not return to its prompt: {buffer!r}")
        serial.settimeout(remaining)
        try:
            data = serial.recv(4096)
        except TimeoutError as error:
            raise AssertionError(f"Console did not return to its prompt: {buffer!r}") from error
        if not data:
            raise AssertionError(f"QEMU disconnected: {buffer!r}")
        buffer.extend(data)
    return bytes(buffer)


def type_keys(monitor, *keys):
    events = [
        {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": key}}}
        for key in keys
        for down in (True, False)
    ]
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
        first = tick_count(serial)
        time.sleep(0.2)
        assert tick_count(serial) > first, "IRQ0 did not advance the tick counter"
        serial.sendall(b"bogus\r")
        unknown = read_prompt(serial)
        assert b"Unknown command." in unknown, unknown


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
    with boot(qemu, corrupt) as (_, monitor):
        deadline = time.monotonic() + TIMEOUT
        while time.monotonic() < deadline:
            screen = display_memory(monitor, work / "vga.bin")
            if b"Cupid16: kernel checksum failed" in screen:
                return
            time.sleep(0.1)
    raise AssertionError("The loader did not display the checksum error")


def build_image(nasm, kernel, image):
    subprocess.run(
        [
            sys.executable, "Tools/build_floppy.py", "--nasm", nasm,
            str(kernel), str(image),
        ],
        check=True,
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

    # Force loader reads across both a head boundary and a cylinder boundary.
    padded = work / "large-kernel.bin"
    padded.write_bytes(kernel.read_bytes().ljust(40 * 512, b"\x01"))
    multitrack = work / "multitrack.img"
    build_image(nasm, padded, multitrack)
    check_console(qemu, multitrack)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nasm", required=True)
    parser.add_argument("--qemu", required=True)
    parser.add_argument("release", type=Path)
    parser.add_argument("debug", type=Path)
    args = parser.parse_args()
    check_console(args.qemu, args.release, full=True)
    print("Release console, keyboard, serial input, IRQ0, and arena reporting passed")
    check_console(args.qemu, args.debug, debug=True, full=True)
    print("Debug console, paragraph allocator, and scheduler tests passed")
    with TemporaryDirectory(prefix="cupid16-") as temporary:
        work = Path(temporary)
        check_layout(args.nasm, args.qemu, args.release, work)
        print("Image layout, reproducibility, and multi-track loading passed")
        check_corruption(args.qemu, args.release, work)
        print("Corrupt payload rejection passed")


if __name__ == "__main__":
    main()
