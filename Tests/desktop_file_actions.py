"""Inspect and remove directory entries through the Files window."""

import argparse
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory

from boot import PROMPT as MONITOR, boot, listen, read_console, type_keys
from desktop import ACTIVE, BLACK, BLUE, DESK, PAPER, PROMPT, WHITE
from desktop import SerialPointer, expect_file_names, expect_folder_error, expect_labels, expect_pixels
from desktop import press_key


def shell(serial, line):
    sent = line.encode("ascii")
    serial.sendall(sent + b"\r")
    reply = read_console(serial, PROMPT)
    assert reply.startswith(sent + b"\r\n"), reply
    return reply[len(sent) + 2:-len(PROMPT)]


def check_entries(qemu, session, screenshot):
    long_folder = "/tmp/abcdefghijklmnopqrstuvwx/0123456789abcdefghij"
    with (listen() as mouse,
          boot(qemu, session, second_serial=mouse, system_writable=True) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            read_console(serial, PROMPT)
            for line in ("mkdir -p /tmp/ops/full", "cd /tmp/ops", "mkdir empty",
                         "echo keep > full/note", "echo hello > paper", "ln paper alias",
                         "ln -s paper shortcut", "ln -s full folder-link", "ln -s missing broken",
                         "touch -r /etc/motd paper"):
                assert shell(serial, line) == b"", line
            serial.sendall(b"desktop\r")
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
            pointer = SerialPointer(channel)
            pointer.wait_ready(monitor, screenshot)

            def click(x, y):
                pointer.move(x, y)
                pointer.click()

            def inspect(name, kind, **fields):
                type_keys(monitor, "f8")
                expect_pixels(monitor, screenshot, {(480, 123): BLUE})
                type_keys(monitor, "down", "down", "ret")
                labels = {(235, 149): name, (235, 163): "/tmp/ops", (235, 177): kind}
                rows = {"size": 191, "modified": 205, "mode": 219, "owner": 233, "links": 247}
                labels.update({(235, rows[key]): value for key, value in fields.items()})
                expect_labels(monitor, screenshot, labels)

            def confirm(name):
                type_keys(monitor, "delete")
                expect_labels(monitor, screenshot, {(235, 176): name, (235, 196): "/tmp/ops"})
                expect_pixels(monitor, screenshot, {(310, 240): BLACK})

            files = ["empty", "full", "alias", "broken", "folder-link", "paper", "shortcut"]
            type_keys(monitor, "f7", "up", "up", "ret")
            expect_file_names(monitor, screenshot, files)
            inspect("empty", "Folder")
            type_keys(monitor, "esc")
            expect_file_names(monitor, screenshot, files)
            confirm("empty")
            type_keys(monitor, "ret")
            expect_file_names(monitor, screenshot, files)
            confirm("empty")
            type_keys(monitor, "tab", "ret")
            files.remove("empty")
            expect_file_names(monitor, screenshot, files)

            confirm("full")
            expect_labels(monitor, screenshot, {(145, 220): "Includes files and subfolders."})
            type_keys(monitor, "ret")
            expect_file_names(monitor, screenshot, files)
            confirm("full")
            type_keys(monitor, "tab")
            expect_pixels(monitor, screenshot, {(224, 240): BLACK})
            type_keys(monitor, "ret", "esc")
            expect_folder_error(monitor, screenshot, "Deletion stopped.")
            type_keys(monitor, "ret")
            expect_file_names(monitor, screenshot, files)
            type_keys(monitor, "down", "down")
            expect_labels(monitor, screenshot, {(170, 150): "broken"}, ink=WHITE, paper=BLUE)
            inspect("broken", "Symbolic link", size="7")
            click(307, 270)
            expect_pixels(monitor, screenshot, {(145, 150): DESK})
            confirm("broken")
            click(247, 247)
            files.remove("broken")
            expect_file_names(monitor, screenshot, files)
            click(205, 152)
            confirm("folder-link")
            click(247, 247)
            files.remove("folder-link")
            expect_file_names(monitor, screenshot, files)

            click(205, 152)
            click(354, 112)
            click(374, 164)
            expect_labels(monitor, screenshot, {(235, 149): "paper", (235, 191): "6",
                                                 (235, 205): "1970-01-01 00:00:00",
                                                 (235, 219): "0666", (235, 233): "0/0",
                                                 (235, 247): "2"})
            type_keys(monitor, "f2")
            expect_pixels(monitor, screenshot, {(145, 127): ACTIVE, (500, 55): PAPER})
            type_keys(monitor, "ret")
            click(354, 112)
            click(374, 182)
            expect_labels(monitor, screenshot, {(235, 176): "paper"})
            click(341, 247)
            expect_pixels(monitor, screenshot, {(145, 150): DESK})
            confirm("paper")
            click(247, 247)
            files.remove("paper")
            expect_file_names(monitor, screenshot, files)
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)

            for line in ("mkdir -p /tmp/remove/tree/deep /tmp/remove/tree/other",
                         "echo erase > /tmp/remove/tree/deep/leaf",
                         "ln -s /tmp/ops/full /tmp/remove/tree/link",
                         "echo keep > /tmp/remove/keep", "echo erase > /tmp/remove/z-last"):
                assert shell(serial, line) == b"", line
            serial.sendall(b"desktop /tmp/remove\r")
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
            pointer = SerialPointer(channel)
            pointer.wait_ready(monitor, screenshot)
            type_keys(monitor, "f7", "up", "up", "ret")
            expect_file_names(monitor, screenshot, ["tree", "keep", "z-last"])
            type_keys(monitor, "spc", "down", "down", "spc", "delete")
            expect_labels(monitor, screenshot, {(145, 176): "Marked entries", (235, 176): "2",
                                                 (145, 220): "Includes files and subfolders."})
            click(247, 247)
            expect_file_names(monitor, screenshot, ["keep"])
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)

            assert shell(serial, f"mkdir -p {long_folder}") == b""
            assert shell(serial, f"cd {long_folder}") == b""
            assert shell(serial, "echo blank > '   '") == b""
            assert shell(serial, "ls") == b"   \r\n"
            serial.sendall(b"desktop\r")
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
            pointer = SerialPointer(channel)
            pointer.wait_ready(monitor, screenshot)
            press_key(monitor, "delete")
            expect_labels(monitor, screenshot, {(235, 196): "..." + long_folder[-36:]})
            click(247, 247)
            expect_pixels(monitor, screenshot, {(145, 150): DESK})
            click(23, 17)
            expect_labels(monitor, screenshot, {(22, 104): "Clip Book", (22, 122): "Exit to shell"})
            click(68, 125)
            read_console(serial, PROMPT)

    with boot(qemu, session) as (serial, monitor):
        read_console(serial, PROMPT)
        assert set(shell(serial, "ls /tmp/ops").splitlines()) == {b"full", b"alias", b"shortcut"}
        assert shell(serial, "cat /tmp/ops/alias") == b"hello\r\n"
        assert shell(serial, "cat /tmp/ops/full/note") == b"keep\r\n"
        assert shell(serial, "ls /tmp/remove") == b"keep\r\n"
        assert shell(serial, "cat /tmp/remove/keep") == b"keep\r\n"
        assert shell(serial, f"ls {long_folder}") == b""
        serial.sendall(b"exit\r")
        read_console(serial, MONITOR)
        serial.sendall(b"run /bin/desktop /etc\r")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
        type_keys(monitor, "right", "delete", "tab", "ret")
        expect_folder_error(monitor, screenshot, "This disk is read-only.")
        type_keys(monitor, "esc", "esc")
        assert read_console(serial, MONITOR).endswith(b"Exit 0\r\n" + MONITOR)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("system", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as work:
        session = Path(work) / "files.img"
        shutil.copyfile(args.system, session)
        check_entries(args.qemu, session, Path(work) / "files.ppm")
    print("Files properties, folder deletion, error handling and reboot checks passed.")


if __name__ == "__main__":
    main()
