"""Edit, reopen, pack and draw native icon and pointer files."""

import argparse
import json
from pathlib import Path
import shutil
import struct
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, command, listen, read_console, read_prompt
from desktop import BLACK, BLUE, PROMPT, RED, WHITE, SerialPointer, expect_labels, expect_pixels
from desktop import press_key
from desktop_file_transfers import keys_for, read_file
from desktop_find import modified_key
from build_minix import build as minix
from build_resources import HEADER, RECORD, build


GREEN = (0, 168, 0)
GRAY = (87, 87, 87)


def dialog(monitor, screen, title):
    expect_labels(monitor, screen, {(152, 189): title}, ink=WHITE, paper=BLUE)


def enter(monitor, screen, value):
    for end, key in enumerate(keys_for(value), 1):
        press_key(monitor, key)
        expect_labels(monitor, screen, {(158, 226): value[:end]}, paper=WHITE)
    press_key(monitor, "ret")


def status(monitor, screen, text):
    expect_labels(monitor, screen, {(274, 433): text}, paper=WHITE)


def position(monitor, screen, text):
    expect_labels(monitor, screen, {(36, 433): text}, paper=WHITE)


def check_drag(qemu, system, screen):
    with (listen() as mouse, boot(qemu, system, disk_geometry=HARD_DISK_GEOMETRY,
                                 second_serial=mouse) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            pointer = SerialPointer(channel)
            read_console(serial, PROMPT)
            serial.sendall(b"iconedit\r")
            expect_labels(monitor, screen, {(280, 98): "16x16"}, paper=WHITE)
            expect_pixels(monitor, screen, {(320, 240): BLACK, (321, 240): WHITE},
                          before_sample=lambda: pointer.send(0, 0, 0))
            pointer.move(475, 351)
            pointer.click()
            expect_pixels(monitor, screen, {(453, 341): BLUE})
            pointer.move(43, 124)
            pointer.send(0, 0, 1)
            pointer.move(115, 124, buttons=1)
            pointer.send(0, 0, 0)
            position(monitor, screen, "Pixel 4,0")
            span = [(x, 151) for x in range(420, 425)]
            expect_pixels(monitor, screen, {**dict.fromkeys(span, BLACK), (425, 151): WHITE})
            modified_key(monitor, "ctrl", "z")
            expect_pixels(monitor, screen, dict.fromkeys(span, WHITE))
            press_key(monitor, "esc")
            read_console(serial, PROMPT)


def check_edit(qemu, session, screen):
    with boot(qemu, session, system_writable=True,
              disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor):
        read_console(serial, PROMPT)
        serial.sendall(b"iconedit --bundle /usr/share/icons.c16r 1\r")
        status(monitor, screen, "Opened bundle resource")
        expect_labels(monitor, screen, {(280, 98): "13x10"}, paper=WHITE)
        press_key(monitor, "esc")
        read_console(serial, PROMPT)
        serial.sendall(b"iconedit --bundle /usr/share/icons.c16r 2\r")
        position(monitor, screen, "Pixel 0,0  Hotspot 1,1")
        expect_pixels(monitor, screen, {(376, 210): (0, 0, 0), (377, 210): GRAY})
        press_key(monitor, "f5")
        expect_labels(monitor, screen, {(280, 98): "16x16"}, paper=WHITE)

        press_key(monitor, "f4")
        dialog(monitor, screen, "Image size (width x height)")
        enter(monitor, screen, "33x1")
        status(monitor, screen, "Use dimensions from 1 to 32")
        expect_labels(monitor, screen, {(280, 98): "16x16"}, paper=WHITE)
        press_key(monitor, "f4")
        dialog(monitor, screen, "Image size (width x height)")
        enter(monitor, screen, "3x3")
        expect_labels(monitor, screen, {(280, 98): "3x3"}, paper=WHITE)
        press_key(monitor, "p")
        position(monitor, screen, "Pixel 0,0  Hotspot 0,0")

        for slot in (1, 2):
            press_key(monitor, "bracket_right")
            expect_pixels(monitor, screen, {(376 + slot * 29, 286): (87, 87, 255)})
        press_key(monitor, "spc")
        expect_pixels(monitor, screen, {(54, 135): GREEN, (426, 158): WHITE, (550, 158): BLUE})
        press_key(monitor, "m")
        expect_pixels(monitor, screen, {(453, 341): BLUE})
        press_key(monitor, "spc")
        expect_pixels(monitor, screen, {(426, 158): GREEN, (550, 158): GREEN})

        press_key(monitor, "right")
        position(monitor, screen, "Pixel 1,0")
        press_key(monitor, "down")
        position(monitor, screen, "Pixel 1,1")
        press_key(monitor, "c")
        expect_pixels(monitor, screen, {(377, 341): BLUE})
        for slot in (3, 4):
            press_key(monitor, "bracket_right")
            expect_pixels(monitor, screen, {(376 + slot * 29, 286): (87, 87, 255)})
        press_key(monitor, "spc")
        expect_pixels(monitor, screen, {(78, 159): RED, (427, 159): WHITE})
        press_key(monitor, "m")
        expect_pixels(monitor, screen, {(453, 341): BLUE})
        press_key(monitor, "spc")
        expect_pixels(monitor, screen, {(427, 159): RED, (551, 159): RED})
        press_key(monitor, "h")
        expect_pixels(monitor, screen, {(530, 341): BLUE})
        press_key(monitor, "spc")
        position(monitor, screen, "Pixel 1,1  Hotspot 1,1")
        expect_pixels(monitor, screen, {(376, 210): RED, (377, 211): GRAY})
        modified_key(monitor, "ctrl", "z")
        position(monitor, screen, "Pixel 1,1  Hotspot 0,0")
        press_key(monitor, "spc")
        position(monitor, screen, "Pixel 1,1  Hotspot 1,1")
        press_key(monitor, "right")
        position(monitor, screen, "Pixel 2,1")
        press_key(monitor, "down")
        position(monitor, screen, "Pixel 2,2")
        press_key(monitor, "c")
        expect_pixels(monitor, screen, {(377, 341): BLUE})
        press_key(monitor, "spc")
        expect_pixels(monitor, screen, {(102, 183): RED, (428, 160): WHITE, (552, 160): BLUE})

        press_key(monitor, "f2")
        dialog(monitor, screen, "Save image")
        enter(monitor, screen, "arrow.c16i")
        status(monitor, screen, "Saved")
        press_key(monitor, "i")
        status(monitor, screen, "Unsaved changes")
        press_key(monitor, "f6")
        dialog(monitor, screen, "Save image")
        enter(monitor, screen, "icon.c16i")
        status(monitor, screen, "Saved")
        press_key(monitor, "f3")
        dialog(monitor, screen, "Open image")
        enter(monitor, screen, "arrow.c16i")
        position(monitor, screen, "Pixel 0,0  Hotspot 1,1")
        expect_pixels(monitor, screen, {(426, 158): GREEN, (427, 159): RED,
                                        (102, 183): RED, (428, 160): WHITE, (376, 210): RED})
        press_key(monitor, "esc")
        read_console(serial, PROMPT)


def export_edited(session, work):
    disk = session.read_bytes()
    start = struct.unpack_from("<I", disk, 454)[0] * 512
    image = disk[start:]
    manifest = work / "sprites.json"
    bundle = work / "sprites.c16r"
    payloads = []
    entries = []
    for kind, filename, code, hotspot in (("icon", "icon.c16i", 1, 0),
                                           ("pointer", "arrow.c16i", 2, 1)):
        _, _, raw = read_file(image, "/" + filename)
        expected = b"C16I" + bytes((1, code, 3, 3, hotspot, hotspot, 0, 0))
        assert raw == expected + bytes.fromhex("20 00 40 00 40 88 00"), raw
        payloads.append(raw)
        (work / filename).write_bytes(raw)
        entries.append({"id": code, "type": kind, "file": filename})
    manifest.write_text(json.dumps({"assets": entries}), encoding="utf-8")
    build(manifest, bundle)
    contents = bundle.read_bytes()
    for index, payload in enumerate(payloads):
        key, kind, offset, size, _ = RECORD.unpack_from(contents, HEADER.size + index * RECORD.size)
        assert (key, kind) == (index + 1, index + 2)
        assert contents[offset:offset + size] == payload

    broken = bytearray(payloads[0])
    broken[6] = 33
    (work / "icon.c16i").write_bytes(broken)
    try:
        build(manifest, work / "invalid.c16r")
    except ValueError as error:
        assert "dimensions" in str(error)
    else:
        raise AssertionError("packer accepted a width of 33")
    return bundle


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("--system", type=Path, required=True)
    parser.add_argument("systems", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as directory:
        work = Path(directory)
        session = work / "edit.img"
        shutil.copyfile(args.system, session)
        screen = work / "editor.ppm"
        check_edit(args.qemu, session, screen)
        check_drag(args.qemu, args.system, screen)
        bundle = export_edited(session, work)
        fixture = work / "sprites.img"
        minix(fixture, [(bundle, "/sprites.c16r")], [(args.program, "/sprapp")])
        for system in args.systems:
            with boot(args.qemu, system, data_image=fixture) as (serial, _):
                read_prompt(serial)
                output = command(serial, "run /sprapp /sprites.c16r")
                assert b"Sprite palette, mask, hotspot and clipping passed.\r\nExit 0\r\n" in output, output
    print("Icon Editor round trip and exported planar sprites passed.")


if __name__ == "__main__":
    main()
