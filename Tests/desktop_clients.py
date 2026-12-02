"""Drive independent native windows through the real desktop and VGA compositor."""

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, listen, read_console
from desktop import ACTIVE, BLACK, BLUE, DESK, PROMPT, WHITE, SerialPointer
from desktop import expect_labels, expect_pixels, press_key
from build_minix import build


GREEN = (0, 168, 0)


def pick(monitor, screen, row, applications):
    press_key(monitor, "f10")
    expect_labels(monitor, screen, {(22, 32): "Running Applications"}, ink=WHITE, paper=BLUE)
    if applications:
        for index in range(1, 4):
            press_key(monitor, "down")
            expect_pixels(monitor, screen, {(145, 40 + 18 * index): BLUE})
    press_key(monitor, "ret")
    base = 94 if applications else 40
    expect_pixels(monitor, screen, {(297, base): BLUE})
    for index in range(1, row + 1):
        press_key(monitor, "down")
        expect_pixels(monitor, screen, {(297, base + 18 * index): BLUE})
    press_key(monitor, "ret")


def start(serial, monitor, screen):
    read_console(serial, PROMPT)
    serial.sendall(b"desktop\r")
    expect_pixels(monitor, screen, {(200, 86): ACTIVE})


def check_clients(args, screen):
    with (listen() as mouse, boot(args.qemu, args.system, disk_geometry=HARD_DISK_GEOMETRY,
                                 second_serial=mouse) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            pointer = SerialPointer(channel)
            start(serial, monitor, screen)
            pick(monitor, screen, 3, applications=True)
            expect_labels(monitor, screen, {(99, 146): "Count 0"}, paper=WHITE)
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(99, 146): "Count 1"}, paper=WHITE)

            pick(monitor, screen, 2, applications=True)
            expect_labels(monitor, screen, {(231, 188): "Navy"}, paper=WHITE)
            expect_pixels(monitor, screen, {(280, 270): BLUE, (100, 143): WHITE})
            press_key(monitor, "right")
            expect_labels(monitor, screen, {(231, 188): "Green"}, paper=WHITE)
            expect_pixels(monitor, screen, {(280, 270): GREEN})

            # Switch from the covering window without a mouse and restore its overlap.
            pick(monitor, screen, 2, applications=False)
            expect_pixels(monitor, screen, {(123, 126): ACTIVE, (280, 270): WHITE})
            press_key(monitor, "tab")
            expect_pixels(monitor, screen, {(208, 184): BLUE})
            press_key(monitor, "ret")
            expect_labels(monitor, screen, {(133, 181): "Reset the count to zero?"}, paper=WHITE)
            pointer.wait_ready(monitor, screen)
            pointer.move(91, 145)
            pointer.click()
            pointer.move(500, 320)
            expect_labels(monitor, screen, {(133, 181): "Reset the count to zero?"}, paper=WHITE)
            press_key(monitor, "esc")
            expect_labels(monitor, screen, {(99, 146): "Count 1"}, paper=WHITE)
            expect_pixels(monitor, screen, {(128, 162): WHITE})

            # Press inside a button and release outside both independent windows.
            pointer.move(122, 188)
            pointer.send(0, 0, 1)
            pointer.move(530, 420, buttons=1)
            pointer.send(0, 0, 0)
            expect_labels(monitor, screen, {(99, 234): "Released outside the button."}, paper=WHITE)
            pointer.move(122, 188)
            pointer.send(0, 0, 1)
            pointer.move(512, 400, buttons=1)
            press_key(monitor, "esc")
            expect_labels(monitor, screen, {(99, 234): "Pointer capture canceled."}, paper=WHITE)
            pointer.move(122, 188, buttons=1)
            pointer.send(0, 0, 0)
            pointer.move(500, 320)
            expect_labels(monitor, screen, {(99, 146): "Count 1"}, paper=WHITE)

            press_key(monitor, "f4")
            expect_pixels(monitor, screen, {(280, 270): GREEN})
            pick(monitor, screen, 2, applications=False)
            expect_pixels(monitor, screen, {(280, 270): WHITE})
            pointer.move(330, 213)
            pointer.send(0, 0, 1)
            pointer.move(384, 213, buttons=1)
            pointer.send(0, 0, 0)
            pointer.move(500, 320)
            expect_pixels(monitor, screen, {(385, 212): BLACK, (379, 212): WHITE})
            pointer.move(155, 121)
            pointer.send(0, 0, 1)
            pointer.move(165, 101, buttons=1)
            pointer.send(0, 0, 0)
            pointer.move(500, 320)
            expect_labels(monitor, screen, {(109, 126): "Count 1"}, paper=WHITE)
            press_key(monitor, "f3")
            expect_pixels(monitor, screen, {(280, 270): GREEN})
            pick(monitor, screen, 2, applications=False)
            press_key(monitor, "f3")
            expect_pixels(monitor, screen, {(200, 86): ACTIVE})
            press_key(monitor, "esc")
            read_console(serial, PROMPT)


def check_recovery(args, work, screen):
    registration = work / "probe"
    registration.write_text("1\nWindow Probe\n/bin/winprobe\nwindow\n-\n", encoding="ascii")
    disk = work / "probe.img"
    build(disk, [(Path("Installed/etc/boot.conf"), "/etc/boot.conf"),
                 (Path("Installed/usr/share/apps/window-count"), "/usr/share/apps/window-count"),
                 (registration, "/usr/share/apps/window-probe")],
          [(args.desktop, "/bin/desktop"), (args.shell, "/bin/sh"),
           (args.counter, "/bin/deskcount"), (args.probe, "/bin/winprobe")],
          args.kernel, hard_disk=True)
    with boot(args.qemu, disk, disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor):
        start(serial, monitor, screen)
        pick(monitor, screen, 0, applications=True)
        expect_labels(monitor, screen, {(99, 146): "Count 0"}, paper=WHITE)
        pick(monitor, screen, 1, applications=True)
        expect_labels(monitor, screen, {(231, 188): "Probe ready"}, paper=WHITE)
        press_key(monitor, "s")
        expect_labels(monitor, screen, {(231, 188): "Probe stopped reading"}, paper=WHITE)
        pick(monitor, screen, 2, applications=False)
        press_key(monitor, "ret")
        expect_labels(monitor, screen, {(99, 146): "Count 1"}, paper=WHITE)
        expect_pixels(monitor, screen, {(460, 180): DESK}, timeout=12)
        pick(monitor, screen, 1, applications=True)
        expect_labels(monitor, screen, {(231, 188): "Probe ready"}, paper=WHITE)
        press_key(monitor, "x")
        expect_pixels(monitor, screen, {(460, 180): DESK, (123, 126): ACTIVE})
        press_key(monitor, "ret")
        expect_labels(monitor, screen, {(99, 146): "Count 2"}, paper=WHITE)
        press_key(monitor, "f3")
        expect_pixels(monitor, screen, {(200, 86): ACTIVE})

        # Repeat the stall in the first slot while the second keeps answering input.
        pick(monitor, screen, 1, applications=True)
        expect_labels(monitor, screen, {(99, 146): "Probe ready"}, paper=WHITE)
        pick(monitor, screen, 0, applications=True)
        expect_labels(monitor, screen, {(231, 188): "Count 0"}, paper=WHITE)
        pick(monitor, screen, 2, applications=False)
        press_key(monitor, "s")
        expect_labels(monitor, screen, {(99, 146): "Probe stopped reading"}, paper=WHITE)
        pick(monitor, screen, 3, applications=False)
        press_key(monitor, "ret")
        expect_labels(monitor, screen, {(231, 188): "Count 1"}, paper=WHITE)
        expect_pixels(monitor, screen, {(100, 140): DESK}, timeout=12)
        press_key(monitor, "f3")
        expect_pixels(monitor, screen, {(200, 86): ACTIVE})
        press_key(monitor, "esc")
        read_console(serial, PROMPT)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    for name in ("system", "kernel", "desktop", "shell", "counter", "probe"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    with TemporaryDirectory() as folder:
        work = Path(folder)
        screen = work / "desktop.ppm"
        check_clients(args, screen)
        check_recovery(args, work, screen)
    print("Independent desktop clients, modal focus, pointer capture and recovery passed.")


if __name__ == "__main__":
    main()
