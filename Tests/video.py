"""Verify real framebuffers and console restoration through native VGA calls."""

import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from boot import PROMPT, boot, command, qmp, read_console, read_prompt, type_keys


def dump(monitor, path):
    qmp(monitor, "screendump", filename=str(path))
    header, size, maximum, pixels = path.read_bytes().split(b"\n", 3)
    assert header == b"P6" and maximum == b"255"
    width, height = map(int, size.split())
    assert len(pixels) == width * height * 3
    return width, height, pixels


def confirm_draw(monitor, path, mode):
    width, height, pixels = dump(monitor, path)
    if mode == "planar":
        logical_width, logical_height = 640, 480
    else:
        logical_width, logical_height = 320, 200
    assert width >= logical_width and width % logical_width == 0
    assert height >= logical_height and height % logical_height == 0

    def sample(x, y):
        x *= width // logical_width
        y *= height // logical_height
        start = 3 * (y * width + x)
        return tuple(pixels[start:start + 3])

    background = sample(12, 21)
    accent = sample(13, 21)
    single = sample(15, 22)
    assert background == sample(34, 21) == sample(13, 20) == sample(13, 41)
    assert accent == sample(33, 21) == sample(16, 22) == sample(14, 22)
    assert len({background, accent, single}) == 3
    clipped_y = 200 if mode == "planar" else 150
    assert sample(0, clipped_y) == sample(1, clipped_y) != sample(2, clipped_y)
    assert sample(2, clipped_y) == background
    assert sample(logical_width - 1, logical_height - 1) != background
    assert sample(logical_width - 11, logical_height - 11) == background

    canvas = sample(92, 61)
    horizontal = sample(90, 62)
    diagonal = sample(92, 62)
    bitmap = sample(93, 67)
    assert len({background, canvas, horizontal, diagonal, bitmap}) == 5
    assert sample(89, 60) == sample(106, 60) == background
    assert sample(90, 60) == sample(94, 64) == diagonal
    assert sample(105, 62) == horizontal
    assert sample(94, 67) == sample(95, 68) == canvas
    assert sample(95, 67) == sample(94, 68) == bitmap

    assert sample(102, 90) == sample(101, 99) == sample(103, 99) == sample(102, 105) == single
    assert sample(101, 90) == sample(100, 92) == sample(104, 92) == sample(102, 98) == background

    for offset in (0, 50):
        for y in range(119, 134):
            for x in range(123, 168):
                visible = 127 <= x < 164 and 121 <= y < 131
                hole = offset == 0 and 132 <= x < 154 and 123 <= y < 129
                assert sample(x + offset, y) == (accent if visible and not hole else background)
    for y in range(-1, 8):
        for x in range(-1, 8):
            edge = (y == 0 and 0 <= x <= 6 or x == 6 and 0 <= y <= 2
                    or y == 2 and 2 <= x <= 6 or x == 2 and 2 <= y <= 6
                    or y == 6 and 0 <= x <= 2 or x == 0 and 0 <= y <= 6)
            assert sample(230 + x, 120 + y) == (single if edge else background)


def check(qemu, image, fixture, screenshot):
    with boot(qemu, image, data_image=fixture) as (serial, monitor):
        read_prompt(serial)
        width, height, original = dump(monitor, screenshot)
        top = 28 * width * 3
        assert any(original[:top])
        serial.sendall(b"run /gfx\r")
        read_console(serial, b"planar ready\r\n")
        confirm_draw(monitor, screenshot, "planar")
        serial.sendall(b"\r")
        read_console(serial, b"indexed ready\r\n")
        confirm_draw(monitor, screenshot, "indexed")
        serial.sendall(b"\r")
        assert b"Exit 0\r\n" in read_console(serial, PROMPT)
        for action in (None, "restore", "exec"):
            if action:
                assert b"Exit 0\r\n" in command(serial, f"run /gfx {action}")
            current_width, current_height, restored = dump(monitor, screenshot)
            assert (current_width, current_height) == (width, height)
            assert restored[:top] == original[:top]
        serial.sendall(b"run /gfx keys\r")
        read_console(serial, b"keyboard waiting\r\n")
        read_console(serial, b"worker ran\r\n")
        type_keys(monitor, "up")
        read_console(serial, b"arrow received\r\n")
        type_keys(monitor, "k")
        assert b"Exit 0\r\n" in read_prompt(serial)
        type_keys(monitor, "m", "e", "m", "o", "r", "y", "ret")
        assert b"Conventional memory" in read_prompt(serial)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as work:
        directory = Path(work)
        fixture = directory / "video.img"
        subprocess.run([sys.executable, "Tools/build_minix.py", "--program", args.program, "/gfx",
                        fixture], check=True)
        for image in args.images:
            check(args.qemu, image, fixture, directory / "vga.ppm")
    print("VGA frames, keyboard ownership, scheduling and console restoration passed.")


if __name__ == "__main__":
    main()
