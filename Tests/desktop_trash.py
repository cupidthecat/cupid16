"""Move, restore and empty entries through the native Files window."""

import argparse
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, listen, read_console, type_keys
from desktop import BLUE, DESK, PROMPT, WHITE, SerialPointer, expect_file_names
from desktop import expect_folder_error, expect_labels, expect_pixels, press_key
from desktop_file_actions import shell
from desktop_file_transfers import enter_destination
from desktop_find import modified_key


def files(serial, monitor, screen, folder):
    serial.sendall(f"desktop {folder}\r".encode("ascii"))
    expect_labels(monitor, screen, {(205, 109): folder}, paper=WHITE, timeout=30)
    type_keys(monitor, "f7", "up", "up", "ret")


def move_to_trash(monitor, screen, name):
    press_key(monitor, "f8")
    expect_pixels(monitor, screen, {(480, 123): BLUE})
    for row in range(1, 5):
        type_keys(monitor, "down")
        expect_pixels(monitor, screen, {(480, 123 + 18 * row): BLUE})
    press_key(monitor, "ret")
    expect_labels(monitor, screen, {(145, 176): "Move entry", (235, 176): name})
    type_keys(monitor, "tab", "ret")
    expect_pixels(monitor, screen, {(145, 150): DESK})


def open_trash(monitor, screen, names):
    modified_key(monitor, "ctrl", "t")
    expect_labels(monitor, screen, {(205, 109): "Trash"}, paper=WHITE)
    expect_file_names(monitor, screen, names)


def restore_to(monitor, screen, folder, replacement, error):
    type_keys(monitor, "ret")
    expect_labels(monitor, screen, {(249, 199): folder}, ink=WHITE, paper=BLUE)
    type_keys(monitor, "ret")
    expect_folder_error(monitor, screen, error)
    enter_destination(monitor, screen, replacement)
    type_keys(monitor, "ret")
    expect_labels(monitor, screen, {(205, 109): "Trash"}, paper=WHITE)


def check_trash(qemu, system, screen):
    with boot(qemu, system, system_writable=True, disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor):
        read_console(serial, PROMPT)
        for line in ("mkdir /tmp/left /tmp/right /tmp/save /tmp/new",
                     "echo left > /tmp/left/note", "echo right > /tmp/right/note"):
            assert shell(serial, line) == b"", line
        for folder in ("/tmp/left", "/tmp/right"):
            files(serial, monitor, screen, folder)
            expect_file_names(monitor, screen, ["note"])
            move_to_trash(monitor, screen, "note")
            expect_pixels(monitor, screen, {(200, 126): WHITE})
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
        assert shell(serial, "echo replacement > /tmp/left/note") == b""
        assert shell(serial, "rmdir /tmp/right") == b""

    with listen() as mouse, boot(qemu, system, system_writable=True, disk_geometry=HARD_DISK_GEOMETRY,
                                second_serial=mouse) as (serial, monitor):
        channel, _ = mouse.accept()
        with channel:
            read_console(serial, PROMPT)
            files(serial, monitor, screen, "/tmp/left")
            expect_file_names(monitor, screen, ["note"])
            open_trash(monitor, screen, ["note", "note"])
            expect_labels(monitor, screen, {(194, 316): "/tmp/left"})
            type_keys(monitor, "down")
            expect_labels(monitor, screen, {(194, 316): "/tmp/right"})
            type_keys(monitor, "up")
            restore_to(monitor, screen, "/tmp/left", "/tmp/save", "That name is already in use.")
            expect_file_names(monitor, screen, ["note"])
            restore_to(monitor, screen, "/tmp/right", "/tmp/new", "The entry or folder is gone.")
            expect_pixels(monitor, screen, {(200, 126): WHITE})
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            assert shell(serial, "cat /tmp/left/note") == b"replacement\r\n"
            assert shell(serial, "cat /tmp/save/note") == b"left\r\n"
            assert shell(serial, "cat /tmp/new/note") == b"right\r\n"

            for line in ("mkdir -p /tmp/purge/tree/nested",
                         "echo outside > /tmp/purge/keep",
                         "echo nested > /tmp/purge/tree/nested/data",
                         "ln -s /tmp/purge/keep /tmp/purge/tree/link"):
                assert shell(serial, line) == b"", line
            files(serial, monitor, screen, "/tmp/purge")
            expect_file_names(monitor, screen, ["tree", "keep"])
            move_to_trash(monitor, screen, "tree")
            expect_file_names(monitor, screen, ["keep"])
            open_trash(monitor, screen, ["tree"])
            type_keys(monitor, "ret")
            expect_labels(monitor, screen, {(249, 199): "/tmp/purge"}, ink=WHITE, paper=BLUE)
            type_keys(monitor, "ret")
            expect_pixels(monitor, screen, {(200, 126): WHITE})
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            assert shell(serial, "cat /tmp/purge/tree/nested/data /tmp/purge/tree/link") == (
                b"nested\r\noutside\r\n"
            )

            files(serial, monitor, screen, "/tmp/purge")
            expect_file_names(monitor, screen, ["tree", "keep"])
            move_to_trash(monitor, screen, "tree")
            expect_file_names(monitor, screen, ["keep"])
            pointer = SerialPointer(channel)
            pointer.wait_ready(monitor, screen)
            pointer.move(407, 32)
            pointer.click()
            expect_labels(monitor, screen, {(205, 109): "Trash"}, paper=WHITE)
            expect_file_names(monitor, screen, ["tree"])

            def confirm_empty():
                press_key(monitor, "f8")
                expect_pixels(monitor, screen, {(480, 123): BLUE})
                type_keys(monitor, "down")
                expect_pixels(monitor, screen, {(480, 141): BLUE})
                press_key(monitor, "ret")
                expect_labels(monitor, screen, {(145, 176): "Permanently delete all items in Trash?"})

            confirm_empty()
            type_keys(monitor, "ret")
            expect_file_names(monitor, screen, ["tree"])
            confirm_empty()
            type_keys(monitor, "tab", "ret")
            expect_pixels(monitor, screen, {(200, 126): WHITE})
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            assert shell(serial, "cat /tmp/purge/keep") == b"outside\r\n"
            assert shell(serial, "ls /tmp/purge") == b"keep\r\n"

    with boot(qemu, system, disk_geometry=HARD_DISK_GEOMETRY) as (serial, _):
        read_console(serial, PROMPT)
        assert shell(serial, "cat /tmp/save/note /tmp/new/note") == b"left\r\nright\r\n"
        assert shell(serial, "ls /.cupid-trash") == b"format\r\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("system", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as work:
        disk = Path(work) / "trash.img"
        shutil.copyfile(args.system, disk)
        check_trash(args.qemu, disk, Path(work) / "trash.ppm")
    print("Trash move, duplicate names, restore, empty and reboot checks passed.")


if __name__ == "__main__":
    main()
