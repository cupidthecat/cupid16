"""Keep text and artwork in Clip Book, reboot and paste both into native editors."""

import argparse
from pathlib import Path
import shutil
import struct
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, read_console, read_prompt
from desktop import ACTIVE, BLUE, PAPER, PROMPT, WHITE, expect_labels, expect_pixels, press_key
from desktop_file_actions import shell
from desktop_file_transfers import keys_for, read_file, start_desktop
from desktop_find import modified_key
from document_filters import disk_volume
from icon_editor import dialog as icon_dialog, enter as icon_enter, status as icon_status
from build_minix import build
from build_resources import HEADER, RECORD


TEXT = ["line %02d from the first editor" % row for row in range(23)]


def control(monitor, key):
    modified_key(monitor, "ctrl", key)


def title(monitor, screen):
    expect_labels(monitor, screen, {(48, 46): "Clip Book"}, ink=WHITE, paper=BLUE)


def footer(monitor, screen, message):
    expect_labels(monitor, screen, {(57, 421): message}, paper=WHITE)


def selected(monitor, screen, row, label):
    expect_labels(monitor, screen, {(55, 135 + row * 13): label}, ink=WHITE, paper=BLUE)


def text_status(monitor, screen, message):
    expect_labels(monitor, screen, {(215, 371): message})


def folder_preview(monitor, screen):
    expect_labels(monitor, screen, {(272, 385): "Bitmap"}, paper=PAPER)
    expect_pixels(monitor, screen, {(357, 198): WHITE, (369, 198): PAPER,
                                    (369, 222): ACTIVE, (381, 222): (255, 255, 87)})


def keep(monitor, screen, name, outcome="Clip saved."):
    control(monitor, "v")
    footer(monitor, screen, "Name the new clip")
    name_clip(monitor, screen, name, outcome)


def name_clip(monitor, screen, name, outcome):
    for end, key in enumerate(keys_for(name), 1):
        press_key(monitor, key)
        expect_labels(monitor, screen, {(227, 421): name[:end]}, paper=WHITE)
    press_key(monitor, "ret")
    footer(monitor, screen, outcome)


def open_from_desktop(monitor, screen):
    press_key(monitor, "f10")
    expect_labels(monitor, screen, {(22, 32): "Running Applications"}, ink=WHITE, paper=BLUE)
    for row in range(1, 5):
        press_key(monitor, "down")
        expect_pixels(monitor, screen, {(145, 40 + 18 * row): BLUE})
    press_key(monitor, "ret")
    title(monitor, screen)


def save_clips(qemu, image, screen):
    with boot(qemu, image, system_writable=True,
              disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor):
        read_console(serial, PROMPT)
        assert shell(serial, "mkdir /tmp/clips") == b""
        for line in TEXT:
            assert shell(serial, f"echo {line} >> /tmp/clips/source.txt") == b""
        assert shell(serial, "echo replace me > /tmp/clips/target.dst") == b""
        for mode, line in ((">", "1"), (">>", "Second Editor"), (">>", "/bin/textedit"),
                           (">>", "reuse"), (">>", "dst")):
            assert shell(serial, f"echo {line} {mode} /usr/share/apps/second") == b""

        start_desktop(serial, monitor, screen, "/tmp/clips")
        press_key(monitor, "ret")
        expect_labels(monitor, screen, {(215, 179): TEXT[0]}, paper=WHITE)
        control(monitor, "a")
        control(monitor, "c")
        text_status(monitor, screen, "Text copied.")
        press_key(monitor, "f1")
        expect_pixels(monitor, screen, {(200, 86): ACTIVE})
        press_key(monitor, "down")
        expect_labels(monitor, screen, {(170, 138): "target.dst"}, ink=WHITE, paper=BLUE)
        press_key(monitor, "ret")
        expect_labels(monitor, screen, {(236, 200): "replace me"}, paper=WHITE)
        open_from_desktop(monitor, screen)
        keep(monitor, screen, "draft")
        expect_labels(monitor, screen, {(280, 135): TEXT[0]}, paper=WHITE)
        press_key(monitor, "pgdn")
        expect_labels(monitor, screen, {(280, 135): TEXT[19]}, paper=WHITE)
        press_key(monitor, "f2")
        footer(monitor, screen, "Rename the clip")
        name_clip(monitor, screen, "letter", "Clip renamed.")
        selected(monitor, screen, 0, "letter")
        keep(monitor, screen, "temporary")
        press_key(monitor, "delete")
        footer(monitor, screen, "Delete the selected clip?")
        press_key(monitor, "ret")
        footer(monitor, screen, "Clip deleted.")
        selected(monitor, screen, 0, "letter")
        expect_pixels(monitor, screen, {(55, 148): WHITE})
        press_key(monitor, "esc")
        expect_labels(monitor, screen, {(236, 200): "replace me"}, paper=WHITE)
        press_key(monitor, "f3")
        expect_pixels(monitor, screen, {(200, 86): ACTIVE})
        press_key(monitor, "f10")
        expect_labels(monitor, screen, {(22, 32): "Running Applications"}, ink=WHITE, paper=BLUE)
        press_key(monitor, "ret")
        expect_labels(monitor, screen, {(171, 32): "Files"}, ink=WHITE, paper=BLUE)
        for y in (52, 70):
            press_key(monitor, "down")
            expect_pixels(monitor, screen, {(302, y): BLUE})
        press_key(monitor, "ret")
        expect_labels(monitor, screen, {(215, 179): TEXT[0]}, ink=WHITE, paper=BLUE)
        press_key(monitor, "esc")
        read_console(serial, PROMPT)

        serial.sendall(b"iconedit --bundle /usr/share/icons.c16r 1\r")
        icon_status(monitor, screen, "Opened bundle resource")
        control(monitor, "c")
        icon_status(monitor, screen, "Bitmap copied")
        press_key(monitor, "esc")
        read_console(serial, PROMPT)
        serial.sendall(b"clipbook\r")
        title(monitor, screen)
        keep(monitor, screen, "folder")
        selected(monitor, screen, 1, "folder")
        folder_preview(monitor, screen)
        press_key(monitor, "esc")
        read_console(serial, PROMPT)


def reuse_clips(qemu, image, screen):
    with boot(qemu, image, system_writable=True,
              disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor):
        read_console(serial, PROMPT)
        serial.sendall(b"clipbook\r")
        title(monitor, screen)
        selected(monitor, screen, 0, "letter")
        expect_labels(monitor, screen, {(280, 135): TEXT[0]}, paper=WHITE)
        press_key(monitor, "down")
        selected(monitor, screen, 1, "folder")
        folder_preview(monitor, screen)
        control(monitor, "c")
        footer(monitor, screen, "Copied. Switch to the destination and paste.")
        press_key(monitor, "esc")
        read_console(serial, PROMPT)

        start_desktop(serial, monitor, screen, "/tmp/clips")
        press_key(monitor, "down")
        expect_labels(monitor, screen, {(170, 138): "target.dst"}, ink=WHITE, paper=BLUE)
        press_key(monitor, "ret")
        expect_labels(monitor, screen, {(215, 179): "replace me"}, paper=WHITE)
        control(monitor, "v")
        text_status(monitor, screen, "Choose text to paste.")
        expect_labels(monitor, screen, {(215, 179): "replace me"}, paper=WHITE)
        press_key(monitor, "esc")
        read_console(serial, PROMPT)

        serial.sendall(b"iconedit\r")
        expect_labels(monitor, screen, {(280, 98): "16x16"}, paper=WHITE)
        control(monitor, "v")
        icon_status(monitor, screen, "Bitmap pasted")
        expect_labels(monitor, screen, {(280, 98): "13x10"}, paper=WHITE)
        press_key(monitor, "f2")
        icon_dialog(monitor, screen, "Save image")
        icon_enter(monitor, screen, "pasted.c16i")
        icon_status(monitor, screen, "Saved")
        press_key(monitor, "esc")
        read_console(serial, PROMPT)

        start_desktop(serial, monitor, screen, "/tmp/clips")
        press_key(monitor, "down")
        expect_labels(monitor, screen, {(170, 138): "target.dst"}, ink=WHITE, paper=BLUE)
        press_key(monitor, "ret")
        expect_labels(monitor, screen, {(215, 179): "replace me"}, paper=WHITE)
        open_from_desktop(monitor, screen)
        selected(monitor, screen, 0, "letter")
        control(monitor, "c")
        footer(monitor, screen, "Copied. Switch to the destination and paste.")
        press_key(monitor, "esc")
        expect_labels(monitor, screen, {(215, 179): "replace me"}, paper=WHITE)
        control(monitor, "a")
        control(monitor, "v")
        text_status(monitor, screen, "Text pasted.")
        control(monitor, "s")
        text_status(monitor, screen, "Saved.")
        press_key(monitor, "esc")
        read_console(serial, PROMPT)


def check_read_only(args, work, data, screen):
    saved = work / "saved.c16"
    disk = work / "locked.img"
    saved.write_bytes(data)
    build(disk, [(saved, "/home/clips.c16")], [(args.shell, "/bin/sh"), (args.program, "/bin/clipbook")])
    before = disk.read_bytes()
    with boot(args.qemu, args.floppy, data_image=disk) as (serial, monitor):
        read_prompt(serial)
        serial.sendall(b"run /bin/sh\r")
        read_console(serial, PROMPT)
        serial.sendall(b"clipbook\r")
        title(monitor, screen)
        selected(monitor, screen, 0, "letter")
        press_key(monitor, "f2")
        footer(monitor, screen, "Rename the clip")
        name_clip(monitor, screen, "lost", "Could not save the collection.")
        selected(monitor, screen, 0, "letter")
        expect_labels(monitor, screen, {(280, 135): TEXT[0]}, paper=WHITE)
        press_key(monitor, "down")
        selected(monitor, screen, 1, "folder")
        press_key(monitor, "esc")
        read_console(serial, PROMPT)
    assert disk.read_bytes() == before


def verify_disk(image):
    volume = disk_volume(image, True)
    assert read_file(volume, "/tmp/clips/target.dst")[2] == ("\n".join(TEXT) + "\n").encode()
    bundle = read_file(volume, "/usr/share/icons.c16r")[2]
    key, kind, offset, size, _ = RECORD.unpack_from(bundle, HEADER.size)
    assert (key, kind) == (1, 2)
    source = bundle[offset:offset + size]
    pasted = read_file(volume, "/pasted.c16i")[2]
    assert pasted[:12] == source[:12], (pasted[:12], source[:12])
    # Clear palette nibbles where the original sprite carried invisible editing colors.
    width, height = source[6:8]
    colors = bytearray(source[12:12 + (width * height + 1) // 2])
    mask = source[12 + len(colors):]
    for pixel in range(width * height):
        if not mask[pixel // 8] & (0x80 >> (pixel % 8)):
            colors[pixel // 2] &= 0xF0 if pixel % 2 else 0x0F
    assert pasted[12:] == bytes(colors) + mask
    return read_file(volume, "/home/clips.c16")[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--system", type=Path, required=True)
    parser.add_argument("--floppy", type=Path, required=True)
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("--shell", type=Path, required=True)
    args = parser.parse_args()
    with TemporaryDirectory() as folder:
        work = Path(folder)
        image, screen = work / "desktop.img", work / "desktop.ppm"
        shutil.copyfile(args.system, image)
        save_clips(args.qemu, image, screen)
        reuse_clips(args.qemu, image, screen)
        data = verify_disk(image)
        check_read_only(args, work, data, screen)
    print("Clip Book previews, persistence, text and bitmap paste, and failed save passed.")


if __name__ == "__main__":
    main()
