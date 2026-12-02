"""Search by name in the native desktop, then reveal the matched entry."""

import argparse
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory

from boot import boot, key_event, listen, qmp, read_console, type_keys
from desktop import ACTIVE, BLACK, BLUE, DESK, PROMPT, RED, WHITE, SerialPointer
from desktop import expect_file_names, expect_labels, expect_pixels, press_key
from desktop_file_actions import shell
from build_minix import build


def modified_key(monitor, modifier, key):
    qmp(monitor, "input-send-event", events=[
        key_event(modifier, True), key_event(key, True),
        key_event(key, False), key_event(modifier, False),
    ])


def open_find(monitor, screen):
    modified_key(monitor, "ctrl", "f")
    expect_pixels(monitor, screen, {(207, 140): ACTIVE})


def enter_query(monitor, screen, text):
    for n, ch in enumerate(text, 1):
        if ch in "*?":
            modified_key(monitor, "shift", "8" if ch == "*" else "slash")
        else:
            type_keys(monitor, {".": "dot", "/": "slash"}.get(ch, ch))
        expect_labels(monitor, screen, {(242, 167): text[:n]}, paper=WHITE)


def status(monitor, screen, text, ink=BLACK):
    expect_labels(monitor, screen, {(184, 324): text}, ink)


def match_row(monitor, screen, row, name, folder, selected=True):
    expect_labels(monitor, screen, {(189, 221 + row * 16): name, (381, 221 + row * 16): folder},
                  ink=WHITE if selected else BLACK, paper=BLUE if selected else WHITE)


def check(qemu, image, screen):
    with (listen() as mouse,
          boot(qemu, image, system_writable=True, second_serial=mouse) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            read_console(serial, PROMPT)
            base = "/tmp/find"
            folders = [f"{base}/alpha", f"{base}/beta", "/home/elsewhere"]
            for command in [
                "mkdir -p " + " ".join(folders),
                f"touch {base}/alpha/NOTE.txt",
                f"cd {base}/alpha",
                "touch " + " ".join(f"seed{i:02d}" for i in range(13)),
                "touch note1.txt note2.txt note3.txt note4.txt note5.txt note6.txt",
                f"touch {base}/beta/NOTE.txt {base}/beta/note9.txt",
                f"ln -s {base} {base}/beta/loop",
                "touch /home/elsewhere/Needle.txt",
            ]:
                assert shell(serial, command) == b"", command

            serial.sendall(f"desktop {base}\r".encode("ascii"))
            expect_pixels(monitor, screen, {(200, 86): ACTIVE})
            pointer = SerialPointer(channel)
            pointer.wait_ready(monitor, screen)
            type_keys(monitor, "f8", "up", "ret")
            expect_pixels(monitor, screen, {(207, 140): ACTIVE})
            enter_query(monitor, screen, "note*.txt")
            type_keys(monitor, "ret")
            status(monitor, screen, "More matches available.")
            match_row(monitor, screen, 0, "NOTE.txt", f"{base}/alpha")
            match_row(monitor, screen, 5, "note5.txt", f"{base}/alpha", selected=False)

            pointer.move(293, 352)
            pointer.click()
            status(monitor, screen, "End of results.")
            match_row(monitor, screen, 0, "note6.txt", f"{base}/alpha")
            match_row(monitor, screen, 1, "NOTE.txt", f"{base}/beta", selected=False)
            match_row(monitor, screen, 2, "note9.txt", f"{base}/beta", selected=False)
            type_keys(monitor, "pgup")
            status(monitor, screen, "More matches available.")
            match_row(monitor, screen, 0, "NOTE.txt", f"{base}/alpha")

            type_keys(monitor, "pgdn")
            status(monitor, screen, "End of results.")
            pointer.move(255, 220)
            pointer.click()
            pointer.click()
            expect_pixels(monitor, screen, {(200, 86): ACTIVE})
            expect_labels(monitor, screen, {(205, 109): f"{base}/alpha"}, paper=WHITE)
            type_keys(monitor, "f7", "up", "up", "ret")
            expect_file_names(monitor, screen, ["note6.txt"] + [f"seed{i:02d}" for i in range(11)])
            type_keys(monitor, "delete", "tab", "ret")
            expect_file_names(monitor, screen,
                              ["NOTE.txt"] + [f"note{i}.txt" for i in range(1, 6)] +
                              [f"seed{i:02d}" for i in range(6)])
            open_find(monitor, screen)
            type_keys(monitor, "tab", "ret")
            status(monitor, screen, "This entry changed. Search again.", RED)

            open_find(monitor, screen)
            enter_query(monitor, screen, "needle")
            type_keys(monitor, "ret")
            status(monitor, screen, "No matches.")
            modified_key(monitor, "ctrl", "d")
            status(monitor, screen, "End of results.")
            match_row(monitor, screen, 0, "Needle.txt", "/home/elsewhere")

            type_keys(monitor, "f1")
            expect_pixels(monitor, screen, {(200, 86): ACTIVE})
            type_keys(monitor, "f7", "up", "right")
            expect_pixels(monitor, screen, {(435, 176): BLUE, (625, 176): BLUE})
            type_keys(monitor, "up", "ret")
            expect_pixels(monitor, screen, {(625, 176): DESK})
            open_find(monitor, screen)
            enter_query(monitor, screen, "seed12")
            type_keys(monitor, "ret")
            status(monitor, screen, "End of results.")
            match_row(monitor, screen, 0, "seed12", f"{base}/alpha")
            type_keys(monitor, "ret")
            expect_pixels(monitor, screen, {(200, 86): ACTIVE})
            expect_labels(monitor, screen, {(170, 138): "seed12"}, ink=WHITE, paper=BLUE)

            open_find(monitor, screen)
            enter_query(monitor, screen, "note?.txt")
            type_keys(monitor, "ret")
            status(monitor, screen, "End of results.")
            match_row(monitor, screen, 0, "note1.txt", f"{base}/alpha")
            match_row(monitor, screen, 4, "note5.txt", f"{base}/alpha", selected=False)

            open_find(monitor, screen)
            enter_query(monitor, screen, "unlisted")
            modified_key(monitor, "ctrl", "d")
            status(monitor, screen, "Searching...")
            press_key(monitor, "esc")
            status(monitor, screen, "Search stopped.")
            press_key(monitor, "f3")
            expect_pixels(monitor, screen, {(200, 86): ACTIVE})
            press_key(monitor, "esc")
            read_console(serial, PROMPT)


def check_deep(qemu, nasm, system, work, screen):
    disk = work / "nested.img"
    deep = "/home/" + "/".join("x" for _ in range(100))
    payload = work / "payload"
    payload.write_bytes(b"deep match\n")
    build(disk, [(payload, deep + "/Needle.txt")],
          [(Path("out/apps", n), "/bin/" + n) for n in ("sh", "desktop")],
          system.with_name("kernel.bin"), nasm)
    with boot(qemu, disk) as (serial, monitor):
        read_console(serial, PROMPT)
        serial.sendall(b"desktop /home\r")
        expect_pixels(monitor, screen, {(200, 86): ACTIVE})
        open_find(monitor, screen)
        enter_query(monitor, screen, "needle")
        type_keys(monitor, "ret")
        status(monitor, screen, "End of results.")
        match_row(monitor, screen, 0, "Needle.txt", "..." + deep[-34:])
        type_keys(monitor, "ret")
        expect_pixels(monitor, screen, {(200, 86): ACTIVE})
        type_keys(monitor, "f7", "up", "up", "ret")
        expect_labels(monitor, screen, {(170, 126): "Needle.txt"}, ink=WHITE, paper=BLUE)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("system", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as directory:
        work = Path(directory)
        session = work / "find.img"
        shutil.copyfile(args.system, session)
        screen = work / "find.ppm"
        check(args.qemu, session, screen)
        check_deep(args.qemu, args.nasm, args.system, work, screen)
    print("Files search, scope, paging, cancellation, stale entries and deep folders passed.")


if __name__ == "__main__":
    main()
