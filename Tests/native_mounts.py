"""Exercise native mount paths on independently built MINIX volumes."""

import argparse
from pathlib import Path
import shutil
import struct
from tempfile import TemporaryDirectory

from boot import boot, listen, read_console, type_keys
from desktop import ACTIVE, PROMPT, WHITE, SerialPointer, expect_file_names, expect_labels, expect_pixels
from build_minix import build
from desktop_file_actions import shell
from desktop_file_transfers import enter_destination, open_transfer

GEOMETRY = (525, 8, 17)
PARTITION_START = 65536
SOURCE = b"From the external volume.\r\n"


def external_disk(work, name, files, programs=(), overlap=False):
    raw = work / f"{name}.minix"
    disk = work / f"{name}.img"
    build(raw, files, programs)
    with disk.open("wb") as output:
        volume = raw.read_bytes()
        sectors = len(volume) // 512
        # Slot two starts beyond a 16-bit LBA. The loader must ignore the old CHS fields.
        table = bytearray(64)
        struct.pack_into("<B3sB3sII", table, 16, 0, bytes(3), 0x81, bytes(3),
                         PARTITION_START, sectors)
        if overlap:
            struct.pack_into("<B3sB3sII", table, 0, 0, bytes(3), 0x81, bytes(3),
                             PARTITION_START - 1, 2)
        output.seek(446)
        output.write(table + b"\x55\xaa")
        output.seek(PARTITION_START * 512)
        output.write(volume)
        output.truncate(GEOMETRY[0] * GEOMETRY[1] * GEOMETRY[2] * 512)
    return disk, GEOMETRY


def command(serial, line, expected=b""):
    answer = shell(serial, line)
    assert answer == expected, (line, answer)


def check_mounts(qemu, system, work, probe):
    image = work / f"{system.parent.name}-mounts.img"
    shutil.copyfile(system, image)
    source = work / "note"
    source.write_bytes(SOURCE.replace(b"\r\n", b"\n"))
    marker = work / "marker"
    marker.touch()
    first = external_disk(work, "first", [(source, "/tree/note"), (marker, "/tree/nested/covered")],
                          [(probe, "/probe")])
    second = external_disk(work, "second", [(marker, "/marker")])

    with boot(qemu, image, system_writable=True, external_disk=first, external_writable=True,
              second_external_disk=second) as (serial, _):
        read_console(serial, PROMPT)
        command(serial, "mkdir /mnt/media")
        command(serial, "echo hidden > /mnt/media/covered")
        command(serial, "mount hd0:2 /", b"mount: /: device or directory in use\r\n")
        command(serial, "mount hd0:2 /etc/motd", b"mount: /etc/motd: not a directory\r\n")
        command(serial, "mount hd0:1 /mnt/media", b"mount: /mnt/media: invalid device or mount point\r\n")
        command(serial, "mount hd0:2 /mnt/media")
        command(serial, "mount hd0:2 /mnt", b"mount: /mnt: device or directory in use\r\n")
        command(serial, "fat ls hd0:2", b"fat: external drive unavailable or reserved by Cupid16\r\n")
        command(serial, "rmdir /mnt/media", b"rmdir: /mnt/media: directory in use\r\n")
        command(serial, "/mnt/media/probe; echo $?", b"0\r\n")
        command(serial, "cat /mnt/media/../../etc/motd", b"Welcome to Cupid16.\r\n")
        command(serial, "ln -s /mnt/media/tree /tmp/goto")
        command(serial, "ln -s ../../../etc/motd /mnt/media/tree/out")
        command(serial, "cat /tmp/goto/out", b"Welcome to Cupid16.\r\n")
        command(serial, "cat /tmp/goto/note", SOURCE)
        command(serial, "echo new > /mnt/media/tree/saved")
        command(serial, "ln /mnt/media/tree/saved /mnt/media/tree/alias")
        command(serial, "mv /mnt/media/tree/alias /mnt/media/opt/renamed")
        command(serial, "cat /mnt/media/opt/renamed", b"new\r\n")
        command(serial, "cd /tmp/goto")
        command(serial, "pwd", b"/mnt/media/tree\r\n")
        command(serial, "mv /mnt /elsewhere")
        command(serial, "pwd", b"/elsewhere/media/tree\r\n")
        command(serial, "mv /elsewhere /mnt")
        command(serial, "umount hd0:2", b"umount: hd0:2: device or directory in use\r\n")
        command(serial, "cd /mnt")
        command(serial, "umount media < media/tree/note",
                b"umount: media: device or directory in use\r\n")
        command(serial, "mount hd1:2 media/tree/nested")
        command(serial, "cd media/tree/nested")
        command(serial, "pwd", b"/mnt/media/tree/nested\r\n")
        command(serial, "cat ../note", SOURCE)
        command(serial, "cd ../..")
        command(serial, "pwd", b"/mnt/media\r\n")
        command(serial, "cd /; umount hd0:2", b"umount: hd0:2: device or directory in use\r\n")
        command(serial, "umount hd1:2")
        command(serial, "umount /mnt/media")
        command(serial, "cat /mnt/media/covered", b"hidden\r\n")
        command(serial, "mount -r hd0:2 /mnt/media")
        command(serial, "cat /mnt/media/tree/saved", b"new\r\n")
        command(serial, "echo denied > /mnt/media/denied", b"sh: /mnt/media/denied: cannot open stdout\r\n")
        command(serial, "umount hd0:2")

    screenshot = work / "mount.png"
    with (listen() as mouse,
          boot(qemu, image, system_writable=True, external_disk=first,
               second_serial=mouse) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            read_console(serial, PROMPT)
            command(serial, "mount -r hd0:2 /mnt/media")
            command(serial, "cat /mnt/media/opt/renamed", b"new\r\n")
            serial.sendall(b"desktop /mnt/media/tree\r")
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
            SerialPointer(channel).wait_ready(monitor, screenshot)
            expect_labels(monitor, screenshot, {(205, 109): "/mnt/media/tree"}, paper=WHITE)
            type_keys(monitor, "f7", "up", "up", "ret")
            expect_file_names(monitor, screenshot, ["nested", "note", "out", "saved"])
            type_keys(monitor, "down")
            open_transfer(monitor, screenshot, "note")
            enter_destination(monitor, screenshot, "/tmp")
            type_keys(monitor, "ret")
            expect_file_names(monitor, screenshot, ["nested", "note", "out", "saved"])
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            command(serial, "cat /tmp/note", SOURCE)
            command(serial, "cat /mnt/media/tree/note", SOURCE)


def check_overlap(qemu, system, work):
    disk = external_disk(work, "overlap", [], overlap=True)
    with boot(qemu, system, external_disk=disk) as (serial, _):
        read_console(serial, PROMPT)
        command(serial, "mount hd0:2 /mnt", b"mount: /mnt: cannot read or verify the volume\r\n")
        command(serial, "mount -r hd0:2 /mnt")
        command(serial, "umount /mnt")


def free_zones(image):
    data = image.read_bytes()
    _, zones, inode_maps, _, first, _ = struct.unpack_from("<6H", data, 1024)
    bitmap = (2 + inode_maps) * 1024
    return sum(not data[bitmap + bit // 8] & (1 << (bit % 8))
               for bit in range(1, zones - first + 1))


def check_full_and_invalid(qemu, system, work):
    baseline = work / "empty.minix"
    build(baseline, [], [])
    free = free_zones(baseline)
    # The filler needs a single-indirect table, a double-indirect root and two leaf tables.
    filler = work / "filler"
    with filler.open("wb") as payload:
        payload.truncate((free - 4) * 1024)
    disk = external_disk(work, "full", [(filler, "/filler")])
    assert free_zones(work / "full.minix") == 0
    corrupt = external_disk(work, "corrupt", [])
    with corrupt[0].open("r+b") as image:
        image.seek(PARTITION_START * 512 + 1024 + 16)
        image.write(b"\0\0")
    with boot(qemu, system, external_disk=disk, second_external_disk=corrupt,
              external_writable=True) as (serial, _):
        read_console(serial, PROMPT)
        command(serial, "mount hd1:2 /mnt", b"mount: /mnt: cannot read or verify the volume\r\n")
        command(serial, "mount hd0:2 /mnt")
        command(serial, "mkdir /mnt/new", b"mkdir: /mnt/new: no space left\r\n")
        command(serial, "umount /mnt")
        command(serial, "mount -r hd0:2 /mnt")
        command(serial, "cat /mnt/new", b"cat: /mnt/new: cannot open\r\n")
        command(serial, "umount /mnt")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("systems", nargs="+", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as temporary:
        work = Path(temporary)
        for system in args.systems:
            check_mounts(args.qemu, system, work, args.probe)
        check_overlap(args.qemu, args.systems[0], work)
        check_full_and_invalid(args.qemu, args.systems[0], work)
    print("Native MINIX mounts, descriptors, persistence and Files transfers passed.")


if __name__ == "__main__":
    main()
