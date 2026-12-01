"""Exercise the installed keyboard desktop through the visible VGA surface."""

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory
import time

from boot import boot, read_console, type_keys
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("systems", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as temporary:
        screenshot = Path(temporary) / "desktop.ppm"
        for image in args.systems:
            check(args.qemu, image, screenshot)
    print("Desktop focus, resize, directory navigation and MINIX preview passed.")


if __name__ == "__main__":
    main()
