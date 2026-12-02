"""Open, edit and revisit installed document handlers from the VGA desktop."""

import argparse
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, read_console, type_keys
from desktop import ACTIVE, BLUE, PROMPT, RED, WHITE, expect_file_names, expect_labels, expect_pixels
from desktop_file_actions import shell
from desktop_find import modified_key


def start_files(serial, monitor, screenshot, names):
    serial.sendall(b"desktop /tmp/documents\r")
    expect_pixels(monitor, screenshot, {(200, 86): ACTIVE}, timeout=35)
    type_keys(monitor, "f7", "up", "up", "ret")
    expect_file_names(monitor, screenshot, names)


def check_open_and_save(qemu, session, screenshot):
    with boot(qemu, session, system_writable=True, disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor):
        read_console(serial, PROMPT)
        for line in ("mkdir /tmp/documents", "cd /tmp/documents", "echo alpha > alpha.TXT",
                     "echo bravo > bravo.txt", f"echo {'x' * 90} >> bravo.txt",
                     "echo long > chooser.log", "echo bin > data.bin"):
            assert shell(serial, line) == b"", line
        start_files(serial, monitor, screenshot, ["alpha.TXT", "bravo.txt", "chooser.log", "data.bin"])

        type_keys(monitor, "ret")
        expect_labels(monitor, screenshot, {(215, 179): "alpha"}, paper=WHITE)
        type_keys(monitor, "end")
        modified_key(monitor, "shift", "z")
        expect_labels(monitor, screenshot, {(215, 179): "alphaZ"}, paper=WHITE)
        type_keys(monitor, "f3")
        expect_labels(monitor, screenshot, {(215, 371): "Unsaved changes."})
        modified_key(monitor, "ctrl", "s")
        expect_labels(monitor, screenshot, {(215, 371): "Saved."})

        type_keys(monitor, "f1", "down", "ret")
        expect_labels(monitor, screenshot, {(215, 179): "bravo", (215, 203): "xxxxxxxx"}, paper=WHITE)
        type_keys(monitor, "f1", "down", "ret")
        expect_labels(monitor, screenshot, {(181, 154): "Hex Viewer"}, ink=WHITE, paper=BLUE)
        expect_labels(monitor, screenshot, {(181, 172): "Text Editor"})
        type_keys(monitor, "ret")
        expect_labels(monitor, screenshot, {(236, 200): "0000: 6C 6F 6E 67 0A"},
                      paper=WHITE, timeout=35)
        type_keys(monitor, "f1", "down", "ret")
        expect_labels(monitor, screenshot, {(256, 220): "0000: 62 69 6E 0A"}, paper=WHITE)

        type_keys(monitor, "f3", "up", "ret", "ret")
        expect_labels(monitor, screenshot, {(236, 200): "0000: 6C 6F 6E 67 0A"}, paper=WHITE)
        type_keys(monitor, "f3", "f10", "down", "down", "down")
        expect_labels(monitor, screenshot, {(22, 86): "Applications"}, ink=WHITE, paper=BLUE)
        type_keys(monitor, "right")
        expect_labels(monitor, screenshot, {(171, 104): "Text Editor"})
        type_keys(monitor, "down", "ret")
        expect_labels(monitor, screenshot, {(215, 179): "bravo"}, paper=WHITE)
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)


def check_unavailable_handlers(qemu, session, screenshot):
    with boot(qemu, session, system_writable=True, disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor):
        read_console(serial, PROMPT)
        assert shell(serial, "cat /tmp/documents/alpha.TXT") == b"alphaZ\r\n"
        for line in ("mv /usr/share/apps/textedit /tmp/textedit", "echo 1 > /usr/share/apps/test",
                     "echo Exit test >> /usr/share/apps/test", "echo /bin/date >> /usr/share/apps/test",
                     "echo reuse >> /usr/share/apps/test", "echo exit >> /usr/share/apps/test",
                     "echo abandon > /tmp/documents/failure.exit",
                     "ln -s missing /tmp/documents/lost.txt"):
            assert shell(serial, line) == b"", line
        start_files(serial, monitor, screenshot,
                    ["alpha.TXT", "bravo.txt", "chooser.log", "data.bin", "failure.exit", "lost.txt"])

        type_keys(monitor, "ret")
        expect_labels(monitor, screenshot, {(256, 198): "alphaZ"})
        type_keys(monitor, "f3", "down", "down", "down", "down")
        expect_labels(monitor, screenshot, {(170, 174): "failure.exit"}, ink=WHITE, paper=BLUE)
        type_keys(monitor, "ret")
        expect_labels(monitor, screenshot, {(164, 302): "The application closed without replying."},
                      ink=RED)
        type_keys(monitor, "down")
        expect_labels(monitor, screenshot, {(170, 186): "lost.txt"}, ink=WHITE, paper=BLUE)
        type_keys(monitor, "ret")
        expect_labels(monitor, screenshot, {(164, 302): "The document is gone."}, ink=RED)
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("system", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as work:
        session = Path(work) / "documents.img"
        screenshot = Path(work) / "documents.ppm"
        shutil.copyfile(args.system, session)
        check_open_and_save(args.qemu, session, screenshot)
        check_unavailable_handlers(args.qemu, session, screenshot)
    print("Document dispatch, window reuse, unavailable handlers and save persistence passed.")


if __name__ == "__main__":
    main()
