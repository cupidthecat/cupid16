"""Exercise the public controls and dialogs in a native desktop window."""

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, listen, type_keys
from desktop import BLUE, WHITE, SerialPointer, expect_labels, expect_pixels, press_key
from desktop_clients import pick, start
from desktop_find import modified_key
from video import dump


def check(qemu, image, screen):
    with (listen() as mouse, boot(qemu, image, disk_geometry=HARD_DISK_GEOMETRY,
                                 second_serial=mouse) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            pointer = SerialPointer(channel)
            start(serial, monitor, screen)
            width, _, pixels = dump(monitor, screen)
            background = {}
            for x, y in ((86, 110), (95, 118), (106, 121), (211, 120), (320, 200)):
                at = 3 * (y * width + x)
                background[x, y] = tuple(pixels[at:at + 3])
            pick(monitor, screen, 4, applications=True)
            expect_labels(monitor, screen, {(101, 179): "Commands", (101, 291): "Ready"})

            press_key(monitor, "tab")
            expect_labels(monitor, screen, {(131, 207): "Options"}, ink=WHITE, paper=BLUE)
            press_key(monitor, "tab")
            modified_key(monitor, "shift", "tab")
            expect_labels(monitor, screen, {(131, 207): "Options"}, ink=WHITE, paper=BLUE)
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(135, 186): "Apply these choices?"})
            press_key(monitor, "esc")
            expect_labels(monitor, screen, {(101, 291): "Canceled"})

            modified_key(monitor, "alt", "u")
            expect_labels(monitor, screen, {(131, 207): "Options"}, ink=WHITE, paper=BLUE)
            pointer.wait_ready(monitor, screen)
            pointer.move(340, 212)
            pointer.click()
            pointer.move(500, 380)
            expect_labels(monitor, screen, {(131, 207): "Options"}, ink=WHITE, paper=BLUE)
            pointer.move(236, 213)
            pointer.click()
            pointer.move(500, 380)
            expect_labels(monitor, screen, {(105, 207): "Erweiterte Einstellungen"})
            expect_labels(monitor, screen, {(283, 207): "English"}, ink=WHITE, paper=BLUE)
            press_key(monitor, "tab")
            expect_labels(monitor, screen, {(101, 235): "[ ] Show grid"}, ink=WHITE, paper=BLUE)
            press_key(monitor, "spc")
            expect_labels(monitor, screen, {(101, 235): "[x] Show grid"}, ink=WHITE, paper=BLUE)
            press_key(monitor, "tab")
            press_key(monitor, "tab")
            press_key(monitor, "spc")
            expect_labels(monitor, screen, {(201, 235): "( ) Standard"})
            expect_labels(monitor, screen, {(295, 235): "(*) Compact"}, ink=WHITE, paper=BLUE)

            modified_key(monitor, "alt", "e")
            expect_labels(monitor, screen, {(101, 235): "Project title"}, paper=WHITE)
            modified_key(monitor, "alt", "t")
            press_key(monitor, "x")
            expect_labels(monitor, screen, {(101, 235): "Project titlex"}, paper=WHITE)
            press_key(monitor, "tab")
            press_key(monitor, "ret")
            press_key(monitor, "y")
            expect_labels(monitor, screen, {(101, 310): "y"}, paper=WHITE)
            modified_key(monitor, "alt", "a")
            expect_labels(monitor, screen, {(101, 286): "          "}, paper=WHITE)

            modified_key(monitor, "alt", "r")
            expect_labels(monitor, screen, {(101, 179): "Lists and folders"})
            press_key(monitor, "tab")
            press_key(monitor, "down")
            expect_labels(monitor, screen, {(102, 227): "Notes"}, ink=WHITE, paper=BLUE)
            press_key(monitor, "tab")
            press_key(monitor, "left")
            expect_labels(monitor, screen, {(250, 203): "+ Applications"}, ink=WHITE, paper=BLUE)
            press_key(monitor, "right")
            expect_labels(monitor, screen, {(258, 215): "  Accessories"}, paper=WHITE)
            modified_key(monitor, "alt", "o")
            expect_labels(monitor, screen, {(135, 186): "File path"})
            expect_labels(monitor, screen, {(135, 214): "/etc"}, paper=WHITE)
            press_key(monitor, "tab")
            press_key(monitor, "down")
            expect_labels(monitor, screen, {(135, 214): "/etc/boot.conf"}, paper=WHITE)
            press_key(monitor, "down")
            expect_labels(monitor, screen, {(135, 214): "/etc/motd"}, paper=WHITE)
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(249, 253): "motd"})
            modified_key(monitor, "alt", "s")
            expect_labels(monitor, screen, {(135, 186): "File path"})
            press_key(monitor, "esc")
            expect_labels(monitor, screen, {(249, 253): "Canceled"})
            modified_key(monitor, "alt", "s")
            expect_labels(monitor, screen, {(135, 214): "/etc"}, paper=WHITE)
            type_keys(monitor, "slash", "p", "l", "a", "n")
            expect_labels(monitor, screen, {(135, 214): "/etc/plan"}, paper=WHITE)
            type_keys(monitor, "dot", "t", "x", "t")
            expect_labels(monitor, screen, {(135, 214): "/etc/plan.txt"}, paper=WHITE)
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(249, 253): "plan.txt"})

            modified_key(monitor, "alt", "l")
            expect_labels(monitor, screen, {(101, 179): "Slider"})
            press_key(monitor, "tab")
            press_key(monitor, "end")
            expect_pixels(monitor, screen, {(448, 237): BLUE})
            modified_key(monitor, "alt", "c")
            expect_labels(monitor, screen, {(135, 186): "Colors 0 to 7"})
            press_key(monitor, "right")
            modified_key(monitor, "alt", "m")
            expect_labels(monitor, screen, {(135, 186): "Colors 8 to F"})
            modified_key(monitor, "alt", "o")
            expect_labels(monitor, screen, {(195, 263): "Color 2"})

            modified_key(monitor, "alt", "b")
            expect_labels(monitor, screen, {(105, 207): "Erweiterte Einstellungen"})
            pointer.move(470, 245)
            pointer.send(0, 0, 1)
            pointer.move(346, 245, buttons=1)
            pointer.send(0, 0, 0)
            pointer.move(500, 380)
            expect_labels(monitor, screen, {(117, 235): "English"})
            modified_key(monitor, "alt", "w")
            expect_labels(monitor, screen, {(135, 186): "Apply these choices?"})
            modified_key(monitor, "alt", "o")
            expect_labels(monitor, screen, {(101, 347): "Choices applied"})
            press_key(monitor, "esc")
            expect_pixels(monitor, screen, background)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", required=True)
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as folder:
        check(args.qemu, args.image, Path(folder) / "controls.ppm")
    print("Native controls, focus, translated layout and modal dialogs passed.")


if __name__ == "__main__":
    main()
