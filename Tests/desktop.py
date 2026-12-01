"""Exercise desktop keyboard and serial mouse input through the visible VGA surface."""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

from boot import HARD_DISK_GEOMETRY, PROMPT as MONITOR_PROMPT
from boot import boot, check_stack, listen, read_console, type_keys
from video import dump

PROMPT = b"sh$ "
BLUE = (0, 0, 168)
CYAN = (87, 255, 255)
GRAY = (87, 87, 87)
PAPER = (168, 168, 168)
BLACK = (0, 0, 0)


def expect_pixels(monitor, screenshot, expected):
    deadline = time.monotonic() + 15
    while True:
        width, height, pixels = dump(monitor, screenshot)
        if (width, height) == (640, 480):
            captured = {}
            for x, y in expected:
                offset = 3 * (width * y + x)
                captured[x, y] = tuple(pixels[offset:offset + 3])
            if captured == expected:
                return
        else:
            captured = (width, height)
        if time.monotonic() >= deadline:
            raise AssertionError(f"wanted {expected!r}, observed {captured!r}")
        time.sleep(0.05)


def check(qemu, system, screenshot):
    with boot(qemu, system) as (serial, monitor):
        read_console(serial, PROMPT)
        serial.sendall(b"desktop /etc\r")
        expect_pixels(monitor, screenshot, {(200, 86): CYAN, (500, 55): GRAY, (350, 126): BLUE})
        type_keys(monitor, "tab")
        expect_pixels(monitor, screenshot, {(200, 86): GRAY, (500, 55): CYAN})
        type_keys(monitor, "w")
        expect_pixels(monitor, screenshot, {(500, 44): CYAN, (612, 44): CYAN})
        type_keys(monitor, "z")
        expect_pixels(monitor, screenshot, {(500, 44): CYAN, (612, 44): BLUE})
        type_keys(monitor, "tab")
        expect_pixels(monitor, screenshot, {(200, 86): CYAN, (500, 44): GRAY})
        type_keys(monitor, "down")
        expect_pixels(monitor, screenshot, {(350, 126): PAPER, (350, 140): BLUE})
        type_keys(monitor, "ret")
        expect_pixels(monitor, screenshot, {
            (280, 170): CYAN,
            (200, 86): GRAY,
            (256, 198): BLACK,
            (257, 198): PAPER,
            (260, 198): BLACK,
        })
        type_keys(monitor, "f3")
        expect_pixels(monitor, screenshot, {(200, 86): CYAN, (280, 170): PAPER, (175, 111): BLACK})
        type_keys(monitor, "backspace")
        expect_pixels(monitor, screenshot, {(200, 86): CYAN, (350, 126): BLUE, (175, 111): PAPER})
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)
        serial.sendall(b"pwd\r")
        assert read_console(serial, PROMPT) == b"pwd\r\n/\r\n" + PROMPT


def build_session(nasm, image, work, mode, desktop, disk_geometry):
    settings = work / "boot.conf"
    settings.write_bytes(b"mode=" + mode + b"\r\n")
    fixture = work / "desktop-session.img"
    builder = [
        sys.executable, "Tools/build_minix.py", "--nasm", nasm,
        "--kernel", image.with_name("kernel.bin"),
        "--file", settings, "/etc/boot.conf",
        "--program", "out/apps/sh", "/bin/sh",
    ]
    if disk_geometry:
        builder.append("--hard-disk")
    if desktop:
        builder.extend(["--program", desktop, "/bin/desktop"])
    subprocess.run([*builder, fixture], check=True)
    return fixture


def check_startup(qemu, nasm, image, work, disk_geometry):
    screenshot = work / "desktop.ppm"
    fixture = work / "writable-startup.img"
    shutil.copyfile(image, fixture)
    with boot(qemu, fixture, disk_geometry=disk_geometry, system_writable=True) as (serial, monitor):
        expect_pixels(monitor, screenshot, {(200, 86): CYAN, (500, 55): GRAY})
        type_keys(monitor, "esc")
        assert read_console(serial, PROMPT).endswith(b"Exit 0\r\n" + PROMPT)
        serial.sendall(b"echo ready > /tmp/session\r")
        assert read_console(serial, PROMPT) == b"echo ready > /tmp/session\r\n" + PROMPT

    with boot(qemu, fixture, disk_geometry=disk_geometry, vga="none") as (serial, _):
        assert read_console(serial, PROMPT).endswith(
            b"desktop: cannot acquire the VGA display\r\nExit 1\r\n" + PROMPT
        )

    fixture = build_session(nasm, image, work, b"desktop", None, disk_geometry)
    with boot(qemu, fixture, disk_geometry=disk_geometry) as (serial, _):
        assert read_console(serial, PROMPT).endswith(b"Path not found.\r\n" + PROMPT)

    fixture = build_session(nasm, image, work, b"safe", Path("out/apps/desktop"), disk_geometry)
    original = fixture.read_bytes()
    with boot(qemu, fixture, disk_geometry=disk_geometry, system_writable=True) as (serial, monitor):
        assert read_console(serial, PROMPT).endswith(
            b"Safe mode. The system volume is read-only.\r\n" + PROMPT
        )
        serial.sendall(b"echo forbidden > /tmp/blocked\r")
        assert read_console(serial, PROMPT) == (
            b"echo forbidden > /tmp/blocked\r\nsh: /tmp/blocked: cannot open stdout\r\n" + PROMPT
        )
        serial.sendall(b"desktop\r")
        assert read_console(serial, PROMPT) == (
            b"desktop\r\ndesktop: cannot acquire the VGA display\r\n" + PROMPT
        )
        serial.sendall(b"exit 0\r")
        assert read_console(serial, MONITOR_PROMPT).endswith(b"Exit 0\r\n" + MONITOR_PROMPT)
        serial.sendall(b"run /bin/desktop\r")
        expect_pixels(monitor, screenshot, {(200, 86): CYAN})
        type_keys(monitor, "esc")
        assert read_console(serial, MONITOR_PROMPT).endswith(b"Exit 0\r\n" + MONITOR_PROMPT)
    assert fixture.read_bytes() == original


class SerialPointer:
    def __init__(self, channel):
        self.channel = channel
        self.x, self.y = 320, 240

    def send(self, dx, dy, buttons):
        flags = 0x40 | ((dx >> 6) & 3) | ((dy >> 4) & 12)
        if buttons & 1:
            flags |= 0x20
        for byte in (flags, dx & 63, dy & 63):
            self.channel.sendall(bytes([byte]))
            time.sleep(0.011)

    def move(self, x, y, buttons=0):
        while (x, y) != (self.x, self.y):
            dx = max(-128, min(127, x - self.x))
            dy = max(-128, min(127, y - self.y))
            self.send(dx, dy, buttons)
            self.x += dx
            self.y += dy

    def click(self):
        self.send(0, 0, 1)
        self.send(0, 0, 0)


def check_pointer(qemu, system, screenshot):
    with listen() as mouse, boot(qemu, system, second_serial=mouse) as (serial, monitor):
        channel, _ = mouse.accept()
        with channel:
            debug = b"Debug build." in read_console(serial, PROMPT)
            serial.sendall(b"desktop /etc\r")
            expect_pixels(monitor, screenshot, {(200, 86): CYAN})
            time.sleep(0.5)  # Allow the mouse's reset and identification intervals.
            cursor = SerialPointer(channel)
            cursor.send(0, 0, 0)
            expect_pixels(monitor, screenshot, {(320, 240): BLACK})
            cursor.move(500, 62)
            expect_pixels(monitor, screenshot, {(320, 240): PAPER, (500, 62): BLACK})
            cursor.send(0, 0, 1)
            expect_pixels(monitor, screenshot, {(540, 55): CYAN, (200, 86): GRAY})
            cursor.move(515, 95, buttons=1)
            cursor.send(0, 0, 0)
            expect_pixels(monitor, screenshot, {(540, 55): BLUE, (540, 88): CYAN})
            cursor.move(200, 140)
            cursor.click()
            expect_pixels(monitor, screenshot, {(350, 126): PAPER, (350, 140): BLUE})
            cursor.move(200, 126)
            cursor.click()
            expect_pixels(monitor, screenshot, {(350, 126): BLUE, (350, 140): PAPER})
            cursor.move(200, 140)
            cursor.click()
            time.sleep(0.1)
            cursor.click()
            expect_pixels(monitor, screenshot, {(280, 170): CYAN, (256, 198): BLACK, (257, 198): PAPER})
            cursor.move(575, 175)
            cursor.click()
            expect_pixels(monitor, screenshot, {(200, 86): CYAN, (280, 170): PAPER})
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            serial.sendall(b"desktop /etc\r")
            expect_pixels(monitor, screenshot, {(200, 86): CYAN, (320, 240): PAPER})
            time.sleep(0.5)
            SerialPointer(channel).send(0, 0, 0)
            expect_pixels(monitor, screenshot, {(320, 240): BLACK})
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            if debug:
                serial.sendall(b"exit\r")
                read_console(serial, MONITOR_PROMPT)
                print(f"{check_stack(serial)} kernel stack bytes untouched after desktop and COM2 input")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--startup-floppy", type=Path, action="append", default=[])
    parser.add_argument("--startup-hard-disk", type=Path, action="append", default=[])
    parser.add_argument("systems", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as temporary:
        screenshot = Path(temporary) / "desktop.ppm"
        for image in args.systems:
            check(args.qemu, image, screenshot)
            check_pointer(args.qemu, image, screenshot)
        for image in args.startup_floppy:
            check_startup(args.qemu, args.nasm, image, screenshot.parent, None)
        for image in args.startup_hard_disk:
            check_startup(args.qemu, args.nasm, image, screenshot.parent, HARD_DISK_GEOMETRY)
    if args.startup_floppy or args.startup_hard_disk:
        print("Desktop startup, console fallback and safe-mode restrictions passed.")
    print("Desktop keyboard, serial pointer, window capture and MINIX preview passed.")


if __name__ == "__main__":
    main()
