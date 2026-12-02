"""Exercise recursive copies, moves and failures through the VGA Files window."""

import argparse
from pathlib import Path
import shutil
import struct
from tempfile import TemporaryDirectory

from boot import PROMPT as MONITOR
from boot import boot, listen, read_console, system_entry, system_inode, system_pointers, type_keys
from desktop import ACTIVE, BLUE, DESK, PROMPT, SerialPointer, expect_file_names, expect_folder_error
from desktop import expect_labels, expect_pixels, press_key
from desktop_file_actions import shell
from build_minix import build


def keys_for(text):
    return [{"/": "slash", ".": "dot", "-": "minus"}.get(ch, ch) for ch in text]


def start_desktop(serial, monitor, screen, folder):
    serial.sendall(f"desktop {folder}\r".encode("ascii"))
    expect_pixels(monitor, screen, {(200, 86): ACTIVE})
    type_keys(monitor, "f7", "up", "up", "ret")


def open_transfer(monitor, screen, name, move=False):
    press_key(monitor, "f8")
    expect_pixels(monitor, screen, {(480, 123): BLUE})
    for row in ((8, 7) if move else (8, 7, 6)):
        type_keys(monitor, "up")
        expect_pixels(monitor, screen, {(480, 123 + 18 * row): BLUE})
    type_keys(monitor, "ret")
    expect_labels(monitor, screen, {(235, 176): name})


def enter_destination(monitor, screen, path):
    for end in range(5, len(path) + 5, 5):
        type_keys(monitor, *keys_for(path[end - 5:end]))
        tail = path[:end][-35:]
        expect_labels(monitor, screen, {(249, 199): tail}, paper=(255, 255, 255))


def verify_shell(serial, commands):
    for command, expected in commands.items():
        assert shell(serial, command) == expected, command


def read_file(image, path):
    inode = system_inode(image, 1)
    for component in path.strip("/").split("/"):
        number, _ = system_entry(image, inode, component.encode("ascii"))
        inode = system_inode(image, number)
    mode, _, size, mtime = struct.unpack_from("<HHII", image, inode)
    zones = [struct.unpack_from("<H", image, p)[0] for p in system_pointers(image, inode)]
    contents = b"".join(image[z * 1024:(z + 1) * 1024] for z in zones)
    return mode, mtime, contents[:size]


def check_transfer(qemu, session, screen):
    target = "/tmp/abcdefghijklmnopqrstuvwx/abcdefghijklmn"
    with (listen() as mouse,
          boot(qemu, session, second_serial=mouse, system_writable=True) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            read_console(serial, PROMPT)
            verify_shell(serial, {
                "mkdir -p /tmp/src/tree/a/b/c/d/e/f/g/h /tmp/src/tree/empty /tmp/dst /tmp/moved": b"",
                "echo preserved > /tmp/src/tree/a/b/c/d/e/f/g/h/note": b"",
                "ln -s missing /tmp/src/tree/link": b"",
                "cat /bin/desktop > /tmp/src/tree/bytes": b"",
                "touch -r /etc/motd /tmp/src/tree/bytes": b"",
                "ln -s tree/a /tmp/src/place": b"",
                f"mkdir -p {target}": b"",
                "touch /tmp/dst/.copy-00": b"",
                f"touch {target}/.copy-00": b"",
            })
            start_desktop(serial, monitor, screen, "/tmp/src")
            expect_file_names(monitor, screen, ["tree", "place"])

            open_transfer(monitor, screen, "tree")
            enter_destination(monitor, screen, "place")
            type_keys(monitor, "ret")
            expect_folder_error(monitor, screen, "Choose a folder outside this entry.")
            type_keys(monitor, "esc")
            expect_file_names(monitor, screen, ["tree", "place"])

            open_transfer(monitor, screen, "tree")
            enter_destination(monitor, screen, "../dst")
            type_keys(monitor, "ret", "esc")
            expect_folder_error(monitor, screen, "Copy canceled.")
            type_keys(monitor, "esc")
            expect_file_names(monitor, screen, ["tree", "place"])

            open_transfer(monitor, screen, "tree")
            enter_destination(monitor, screen, target)
            type_keys(monitor, "ret")
            # This copies the desktop binary and a nested tree to the boot diskette.
            expect_folder_error(monitor, screen, "Copying. Press Esc to cancel.")
            expect_file_names(monitor, screen, ["tree", "place"], timeout=45)
            open_transfer(monitor, screen, "tree")
            enter_destination(monitor, screen, target)
            type_keys(monitor, "ret")
            expect_folder_error(monitor, screen, "The destination already has that name.")
            type_keys(monitor, "esc")
            expect_file_names(monitor, screen, ["tree", "place"])

            pointer = SerialPointer(channel)
            pointer.wait_ready(monitor, screen)
            pointer.move(354, 112)
            pointer.click()
            pointer.move(371, 255)
            pointer.click()
            expect_labels(monitor, screen, {(235, 176): "tree"})
            enter_destination(monitor, screen, "/tmp/moved")
            pointer.move(255, 245)
            pointer.click()
            expect_file_names(monitor, screen, ["place"])
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)

    image = session.read_bytes()
    copied = read_file(image, target + "/tree/bytes")
    moved = read_file(image, "/tmp/moved/tree/bytes")
    assert copied == moved
    assert copied[2] == read_file(image, "/bin/desktop")[2]
    assert read_file(image, target + "/tree/link")[0] & 0o170000 == 0o120000

    with boot(qemu, session, system_writable=True) as (serial, monitor):
        read_console(serial, PROMPT)
        verify_shell(serial, {
            "ls /tmp/src": b"place\r\n",
            "ls -a /tmp/dst": b".\r\n..\r\n.copy-00\r\n",
            f"ls -a {target}": b".\r\n..\r\n.copy-00\r\ntree\r\n",
            f"ls {target}/tree": b"a\r\nempty\r\nlink\r\nbytes\r\n",
            "ls /tmp/moved/tree": b"a\r\nempty\r\nlink\r\nbytes\r\n",
            f"cat {target}/tree/a/b/c/d/e/f/g/h/note": b"preserved\r\n",
            "cat /tmp/moved/tree/a/b/c/d/e/f/g/h/note": b"preserved\r\n",
        })
        assert shell(serial, f"echo link-ok > {target}/tree/missing") == b""
        assert shell(serial, f"cat {target}/tree/link") == b"link-ok\r\n"
        serial.sendall(b"exit\r")
        read_console(serial, MONITOR)
        serial.sendall(b"run /bin/desktop /tmp/moved\r")
        expect_pixels(monitor, screen, {(200, 86): ACTIVE})
        open_transfer(monitor, screen, "tree")
        enter_destination(monitor, screen, "/tmp")
        type_keys(monitor, "ret")
        expect_folder_error(monitor, screen, "This disk is read-only.")
        type_keys(monitor, "esc", "esc")
        assert read_console(serial, MONITOR).endswith(b"Exit 0\r\n" + MONITOR)


def check_full(qemu, nasm, kernel, work, screen):
    disk = work / "full.img"
    filler = work / "filler"
    payload = work / "payload"
    filler.write_bytes(bytes(1170 * 1024))
    payload.write_bytes(bytes(range(256)) * 320)
    build(disk, [(filler, "/spare"), (payload, "/src/tree/nested/data")],
          [(Path("out/apps", app), "/bin/" + app) for app in ("sh", "mkdir", "ls", "desktop", "cat")],
          kernel, nasm)
    with boot(qemu, disk, system_writable=True) as (serial, monitor):
        read_console(serial, PROMPT)
        assert shell(serial, "mkdir /dst") == b""
        start_desktop(serial, monitor, screen, "/src")
        expect_file_names(monitor, screen, ["tree"])
        open_transfer(monitor, screen, "tree")
        enter_destination(monitor, screen, "/dst")
        type_keys(monitor, "ret")
        expect_folder_error(monitor, screen, "The destination disk is full.")
        type_keys(monitor, "esc", "esc")
        read_console(serial, PROMPT)
        assert shell(serial, "ls -a /dst") == b".\r\n..\r\n"
        assert shell(serial, "ls /src/tree/nested") == b"data\r\n"


def check_marks(qemu, session, screen):
    with (listen() as mouse,
          boot(qemu, session, second_serial=mouse, system_writable=True) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            read_console(serial, PROMPT)
            tails = [f"file{i:02d}" for i in range(14)]
            verify_shell(serial, {
                "mkdir -p /tmp/marks /tmp/batch /tmp/batch-moved": b"",
                "cd /tmp/marks": b"",
                "touch " + " ".join(tails): b"",
                "echo original > /tmp/batch/file13": b"",
            })
            start_desktop(serial, monitor, screen, "/tmp/marks")
            expect_file_names(monitor, screen, tails[:12])
            pointer = SerialPointer(channel)
            pointer.wait_ready(monitor, screen)
            type_keys(monitor, "spc")
            expect_labels(monitor, screen, {(164, 316): "1 marked"})
            type_keys(monitor, "pgdn")
            expect_file_names(monitor, screen, tails[12:])
            pointer.move(209, 141)
            pointer.send(0, 0, 2)
            pointer.send(0, 0, 0)
            expect_labels(monitor, screen, {(164, 316): "2 marked"})
            pointer.move(500, 320)
            type_keys(monitor, "pgup")
            expect_file_names(monitor, screen, tails[:12])
            type_keys(monitor, "f8", "up", "up", "up", "ret")
            expect_labels(monitor, screen, {(145, 176): "Marked entries", (235, 176): "2"})
            enter_destination(monitor, screen, "/tmp/batch")
            type_keys(monitor, "ret")
            expect_folder_error(monitor, screen, "The destination already has that name.")
            expect_labels(monitor, screen, {(145, 176): "Completed", (235, 176): "1",
                                              (235, 230): "file13"})
            type_keys(monitor, "ret")
            expect_labels(monitor, screen, {(164, 316): "1 marked"})
            expect_file_names(monitor, screen, tails[:12])

            type_keys(monitor, "spc", "f8", "up", "up", "ret")
            expect_labels(monitor, screen, {(235, 176): "2"})
            enter_destination(monitor, screen, "/tmp/batch-moved")
            type_keys(monitor, "ret")
            expect_file_names(monitor, screen, tails[1:13])
            type_keys(monitor, "spc", "down", "spc", "delete")
            expect_labels(monitor, screen, {(235, 176): "2"})
            type_keys(monitor, "ret")
            expect_pixels(monitor, screen, {(145, 150): DESK})
            expect_labels(monitor, screen, {(164, 316): "2 marked"})
            type_keys(monitor, "delete", "tab", "ret")
            expect_file_names(monitor, screen, tails[3:13])
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)

    with boot(qemu, session) as (serial, _):
        read_console(serial, PROMPT)
        verify_shell(serial, {
            "ls /tmp/marks": b"".join(name.encode("ascii") + b"\r\n" for name in tails[3:13]),
            "ls /tmp/batch": b"file13\r\nfile00\r\n",
            "cat /tmp/batch/file13": b"original\r\n",
            "ls /tmp/batch-moved": b"file13\r\nfile00\r\n",
        })


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("system", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as directory:
        work = Path(directory)
        session = work / "files.img"
        screen = work / "files.ppm"
        shutil.copyfile(args.system, session)
        check_transfer(args.qemu, session, screen)
        check_full(args.qemu, args.nasm, args.system.with_name("kernel.bin"), work, screen)
        shutil.copyfile(args.system, session)
        check_marks(args.qemu, session, screen)
    print("Files recursive transfers, marked entries, errors and reboot passed.")


if __name__ == "__main__":
    main()
