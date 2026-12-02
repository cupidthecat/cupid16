"""Exercise independent clipboard clients, text selection and captured file drags."""

import argparse
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, command, listen, read_console, read_prompt
from desktop import ACTIVE, BLUE, DESK, PAPER, PROMPT, RED, WHITE, SerialPointer, expect_file_names
from desktop import expect_labels, expect_pixels, press_key
from desktop_file_actions import shell
from desktop_file_transfers import start_desktop
from desktop_find import modified_key
from build_minix import build


def check_clients(args, work):
    disk = work / "clients.img"
    build(disk, [], [(args.program, "/clipcheck")])
    for image in args.images:
        with boot(args.qemu, image, data_image=disk) as (serial, _):
            read_prompt(serial)
            for role in ("write", "read", "finish"):
                output = command(serial, f"run /clipcheck {role}")
                assert b"Exit 0\r\n" in output, output


def shortcuts(monitor, letter):
    modified_key(monitor, "ctrl", letter)


def files_status(monitor, screen, text):
    expect_labels(monitor, screen, {(164, 302): text}, ink=RED)


def editor_status(monitor, screen, text):
    expect_labels(monitor, screen, {(215, 371): text})


def click_file(pointer, monitor, screen, row, name):
    pointer.move(176, 128 + 12 * row)
    pointer.click()
    pointer.move(185, 105)
    expect_labels(monitor, screen, {(170, 126 + 12 * row): name}, ink=WHITE, paper=BLUE)


def setup(serial, *commands):
    for line in commands:
        assert shell(serial, line) == b"", line


def check_text(args, disk, screen):
    with (listen() as mouse,
          boot(args.qemu, disk, system_writable=True, second_serial=mouse,
               disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            pointer = SerialPointer(channel)
            read_console(serial, PROMPT)
            setup(serial, "mkdir -p /tmp/text", "echo alpha > /tmp/text/alpha.txt",
                  "echo beta > /tmp/text/target.dst",
                  "echo 1 > /usr/share/apps/second",
                  "echo Second Editor >> /usr/share/apps/second",
                  "echo /bin/textedit >> /usr/share/apps/second",
                  "echo reuse >> /usr/share/apps/second",
                  "echo dst >> /usr/share/apps/second")
            start_desktop(serial, monitor, screen, "/tmp/text")
            expect_file_names(monitor, screen, ["alpha.txt", "target.dst"])
            pointer.wait_ready(monitor, screen)
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(215, 179): "alpha"}, paper=WHITE)

            # Extend a selection outside the document while retaining pointer capture.
            pointer.move(215, 182)
            pointer.send(0, 0, 1)
            pointer.move(610, 186, buttons=1)
            expect_labels(monitor, screen, {(215, 179): "alpha"}, ink=WHITE, paper=BLUE)
            pointer.send(0, 0, 0)
            shortcuts(monitor, "c")
            editor_status(monitor, screen, "Text copied.")
            shortcuts(monitor, "a")
            expect_pixels(monitor, screen, {(246, 181): BLUE})
            shortcuts(monitor, "x")
            editor_status(monitor, screen, "Text cut.")
            expect_pixels(monitor, screen, {(215, 183): WHITE, (221, 181): WHITE})
            shortcuts(monitor, "w")
            expect_pixels(monitor, screen, {(200, 86): ACTIVE})
            click_file(pointer, monitor, screen, 1, "target.dst")
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(215, 179): "beta"}, paper=WHITE)
            shortcuts(monitor, "a")
            expect_labels(monitor, screen, {(215, 179): "beta"}, ink=WHITE, paper=BLUE)
            shortcuts(monitor, "v")
            editor_status(monitor, screen, "Text pasted.")
            expect_labels(monitor, screen, {(215, 179): "alpha"}, paper=WHITE)
            shortcuts(monitor, "s")
            editor_status(monitor, screen, "Saved.")
            press_key(monitor, "esc")
            read_console(serial, PROMPT)
            assert shell(serial, "cat /tmp/text/target.dst") == b"alpha\r\n"
            assert shell(serial, "cat /tmp/text/alpha.txt") == b"alpha\r\n"


def drag(pointer, monitor, screen, row, point, allowed):
    pointer.move(176, 128 + 12 * row)
    pointer.send(0, 0, 1)
    pointer.move(*point, buttons=1)
    expect_pixels(monitor, screen, {(point[0] + 7, point[1] + 3): BLUE if allowed else RED})


def check_files(args, disk, screen):
    with (listen() as mouse,
          boot(args.qemu, disk, system_writable=True, second_serial=mouse,
               disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            pointer = SerialPointer(channel)
            read_console(serial, PROMPT)
            setup(serial, "mkdir -p /tmp/drop/box /tmp/drop/stash /tmp/drop/later",
                  "echo alpha > /tmp/drop/alpha.txt", "echo bravo > /tmp/drop/bravo.txt",
                  "echo mover > /tmp/drop/mover.txt", "echo raw > /tmp/drop/rogue.bin",
                  "echo queued > /tmp/drop/zmove.txt", "echo held > /tmp/drop/stash/zmove.txt")
            names = ["box", "later", "stash", "alpha.txt", "bravo.txt", "mover.txt", "rogue.bin",
                     "zmove.txt"]
            start_desktop(serial, monitor, screen, "/tmp/drop")
            expect_file_names(monitor, screen, names)
            pointer.wait_ready(monitor, screen)

            drag(pointer, monitor, screen, 3, (590, 410), allowed=False)
            press_key(monitor, "esc")
            files_status(monitor, screen, "Drag canceled.")
            expect_pixels(monitor, screen, {(597, 413): DESK})
            pointer.move(178, 128, buttons=1)
            pointer.send(0, 0, 0)
            pointer.move(185, 105)
            expect_labels(monitor, screen, {(170, 162): "alpha.txt"}, ink=WHITE, paper=BLUE)

            drag(pointer, monitor, screen, 3, (590, 410), allowed=False)
            pointer.send(0, 0, 0)
            files_status(monitor, screen, "Drop rejected.")
            drag(pointer, monitor, screen, 3, (190, 128), allowed=True)
            expect_pixels(monitor, screen, {(164, 302): PAPER})
            pointer.send(0, 0, 0)
            files_status(monitor, screen, "File copied.")

            click_file(pointer, monitor, screen, 3, "alpha.txt")
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(215, 179): "alpha"}, paper=WHITE)
            drag(pointer, monitor, screen, 6, (500, 208), allowed=False)
            pointer.send(0, 0, 0)
            files_status(monitor, screen, "Drop rejected.")
            drag(pointer, monitor, screen, 4, (500, 208), allowed=True)
            pointer.send(0, 0, 0)
            expect_labels(monitor, screen, {(215, 179): "bravo"}, paper=WHITE)
            shortcuts(monitor, "w")
            click_file(pointer, monitor, screen, 3, "alpha.txt")
            press_key(monitor, "spc")
            expect_labels(monitor, screen, {(164, 316): "1 marked"})
            click_file(pointer, monitor, screen, 4, "bravo.txt")
            press_key(monitor, "spc")
            expect_labels(monitor, screen, {(164, 316): "2 marked"})
            shortcuts(monitor, "c")
            files_status(monitor, screen, "Selection copied.")
            click_file(pointer, monitor, screen, 2, "stash")
            press_key(monitor, "ret")
            expect_file_names(monitor, screen, ["zmove.txt"])
            shortcuts(monitor, "v")
            files_status(monitor, screen, "Selection pasted.")
            expect_file_names(monitor, screen, ["alpha.txt", "bravo.txt", "zmove.txt"])

            press_key(monitor, "backspace")
            click_file(pointer, monitor, screen, 5, "mover.txt")
            press_key(monitor, "spc")
            expect_labels(monitor, screen, {(164, 316): "1 marked"})
            click_file(pointer, monitor, screen, 7, "zmove.txt")
            press_key(monitor, "spc")
            expect_labels(monitor, screen, {(164, 316): "2 marked"})
            shortcuts(monitor, "x")
            files_status(monitor, screen, "Selection ready to move.")
            click_file(pointer, monitor, screen, 2, "stash")
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(170, 150): "zmove.txt"}, paper=WHITE)
            shortcuts(monitor, "v")
            files_status(monitor, screen, "The destination already has that name.")
            expect_file_names(monitor, screen, ["alpha.txt", "bravo.txt", "mover.txt", "zmove.txt"])

            # The earlier successful move was consumed while the conflicting entry stayed pending.
            press_key(monitor, "backspace")
            click_file(pointer, monitor, screen, 1, "later")
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(170, 126): "        "}, paper=WHITE)
            shortcuts(monitor, "v")
            files_status(monitor, screen, "Selection moved.")
            expect_file_names(monitor, screen, ["zmove.txt"])
            shortcuts(monitor, "v")
            files_status(monitor, screen, "Clipboard contains no file list.")
            press_key(monitor, "esc")
            read_console(serial, PROMPT)

            for path, content in {
                "alpha.txt": b"alpha", "bravo.txt": b"bravo", "box/alpha.txt": b"alpha",
                "stash/alpha.txt": b"alpha", "stash/bravo.txt": b"bravo",
                "stash/mover.txt": b"mover", "stash/zmove.txt": b"held", "later/zmove.txt": b"queued",
            }.items():
                assert shell(serial, "cat /tmp/drop/" + path) == content + b"\r\n", path
            assert b"cannot open" in shell(serial, "cat /tmp/drop/mover.txt")
            assert b"cannot open" in shell(serial, "cat /tmp/drop/zmove.txt")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("--system", type=Path, required=True)
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as directory:
        work = Path(directory)
        check_clients(args, work)
        disk = work / "desktop.img"
        screen = work / "desktop.ppm"
        shutil.copyfile(args.system, disk)
        check_text(args, disk, screen)
        check_files(args, disk, screen)
    print("Independent clipboard clients, text editing, file clipboard and captured drops passed.")


if __name__ == "__main__":
    main()
