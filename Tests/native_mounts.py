"""Exercise native mount paths on independently built MINIX volumes."""

import argparse
from pathlib import Path
import shutil
import struct
from tempfile import TemporaryDirectory

from boot import boot, listen, read_console, type_keys
from desktop import ACTIVE, BLUE, PAPER, PROMPT, WHITE, SerialPointer, expect_file_names
from desktop import expect_folder_error, expect_labels, expect_pixels
from build_minix import build
from desktop_file_actions import shell
from desktop_file_transfers import enter_destination, open_transfer, read_file, start_desktop
from desktop_find import modified_key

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
        command(serial, "cd /mnt; media/probe mounted-delete media media/tree/note; echo $?; cd /",
                b"0\r\n")
        for line in ("mkdir -p /tmp/delete/tree", "echo gone > /tmp/delete/tree/first",
                     "mkdir /tmp/delete/tree/nested", "echo last > /tmp/delete/tree/nested/last",
                     "echo keep > /tmp/delete/untouched",
                     "ln -s ../untouched /tmp/delete/tree/linked"):
            command(serial, line)
        command(serial, "cd /tmp/delete; /mnt/media/probe cancel-delete; echo $?; cd /", b"0\r\n")
        command(serial, "cat /tmp/delete/untouched", b"keep\r\n")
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
        command(serial, "cd media; ./probe mounted-delete tree tree/note; echo $?; cd /mnt",
                b"0\r\n")
        command(serial, "cat media/tree/note", SOURCE)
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
            type_keys(monitor, "delete")
            expect_labels(monitor, screenshot, {(235, 176): "nested",
                                                 (145, 220): "Includes files and subfolders."})
            type_keys(monitor, "tab", "ret")
            expect_folder_error(monitor, screenshot, "This disk is read-only.")
            type_keys(monitor, "ret")
            expect_file_names(monitor, screenshot, ["nested", "note", "out", "saved"])
            type_keys(monitor, "down")
            expect_labels(monitor, screenshot, {(170, 138): "note"}, ink=WHITE, paper=BLUE)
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


def check_external_trash(qemu, system, work, probe):
    image = work / f"{system.parent.name}-trash-system.img"
    shutil.copyfile(system, image)
    source = work / "trash-note"
    source.write_bytes(SOURCE.replace(b"\r\n", b"\n"))
    first = external_disk(work, "trash-first", [(source, "/docs/letter"), (source, "/docs/kept"),
                                               (source, "/docs/lock/covered")], [(probe, "/probe")])
    second = external_disk(work, "trash-second", [], [(probe, "/probe")])
    original = b"/docs/letter\r\n"
    old = "/mnt/start"
    new = "/mnt/again"
    aside = "/mnt/aside"

    with boot(qemu, image, system_writable=True, external_disk=first, external_writable=True,
              second_external_disk=second) as (serial, _):
        read_console(serial, PROMPT)
        command(serial, f"mkdir {old} {new} {aside}")
        command(serial, f"mount hd0:2 {old}")
        command(serial, f"mount -r hd1:2 {old}/docs/lock")
        command(serial, f"{old}/probe trash-put {old}/docs; echo $?", b"16\r\n")
        command(serial, "umount hd1:2")
        command(serial, f"mkdir {old}/.cupid-trash")
        command(serial, f"echo keep > {old}/.cupid-trash/owner")
        command(serial, f"{old}/probe trash-list")
        command(serial, f"{old}/probe trash-put {old}/docs/letter; echo $?", b"17\r\n")
        command(serial, f"cat {old}/.cupid-trash/owner", b"keep\r\n")
        command(serial, f"cat {old}/docs/letter", SOURCE)
        command(serial, f"rm {old}/.cupid-trash/owner")
        command(serial, f"{old}/probe trash-put {old}/.cupid-trash; echo $?", b"22\r\n")
        command(serial, f"ls {old}/.cupid-trash")
        command(serial, f"{old}/probe trash-put-cancel {old}/docs/letter; echo $?", b"4\r\n")
        command(serial, f"cat {old}/docs/letter", SOURCE)
        command(serial, f"ls {old}/.cupid-trash", b"format\r\n")
        command(serial, f"{old}/probe trash-put {old}/docs/letter; echo $?", b"0\r\n")
        command(serial, f"mkdir {old}/.cupid-trash/T00AA")
        command(serial, f"echo staged > {old}/.cupid-trash/T00AA/origin")
        command(serial, f"{old}/probe trash-list", original)
        command(serial, f"{old}/probe trash-restore-cancel; echo $?", b"4\r\n")
        command(serial, f"{old}/probe trash-list", original)

    with boot(qemu, image, system_writable=True, external_disk=first, external_writable=True,
              second_external_disk=second) as (serial, monitor):
        read_console(serial, PROMPT)
        command(serial, f"mount -r hd0:2 {new}")
        command(serial, f"{new}/probe trash-list", original)
        command(serial, f"{new}/probe trash-put {new}/docs/kept; echo $?", b"30\r\n")
        command(serial, f"{new}/probe trash-restore; echo $?", b"30\r\n")
        for name in ("one", "two"):
            command(serial, f"echo removed > /tmp/{name}")
            command(serial, f"{new}/probe trash-put /tmp/{name}; echo $?", b"0\r\n")
        screenshot = work / "trash-report.ppm"
        start_desktop(serial, monitor, screenshot, "/tmp")
        modified_key(monitor, "ctrl", "t")
        expect_file_names(monitor, screenshot, ["one", "two", "letter"])
        type_keys(monitor, "f8", "down", "ret")
        expect_labels(monitor, screenshot, {(145, 176): "Permanently delete all items in Trash?"})
        type_keys(monitor, "tab", "ret")
        expect_folder_error(monitor, screenshot, "This disk is read-only.")
        expect_labels(monitor, screenshot, {(235, 176): "2", (235, 190): "/tmp/one",
                                             (235, 204): f"{new}/docs/letter"})
        type_keys(monitor, "down")
        expect_labels(monitor, screenshot, {(235, 190): "/tmp/two"})
        type_keys(monitor, "esc")
        expect_file_names(monitor, screenshot, ["letter"])
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)
        command(serial, "umount hd0:2")
        command(serial, f"mount -r hd1:2 {aside}")
        command(serial, f"{aside}/probe trash-list")
        command(serial, f"mount hd0:2 {new}")
        command(serial, f"ln {new}/.cupid-trash/T0001/item {new}/docs/letter")
        command(serial, f"{new}/probe trash-restore; echo $?", b"16\r\n")
        command(serial, f"{new}/probe trash-list", original)
        command(serial, f"cat {new}/docs/letter", SOURCE)
        command(serial, f"rm {new}/docs/letter")
        command(serial, f"mkdir {new}/saved")
        command(serial, f"{new}/probe trash-restore-cancel {new}/saved; echo $?", b"4\r\n")
        command(serial, f"ln {new}/.cupid-trash/T0001/item {new}/saved/letter")
        command(serial, f"{new}/probe trash-restore; echo $?", b"16\r\n")
        command(serial, f"cat {new}/saved/letter", SOURCE)
        command(serial, f"rm {new}/saved/letter")
        command(serial, f"{new}/probe trash-restore; echo $?", b"0\r\n")
        command(serial, f"cat {new}/docs/letter", SOURCE)
        command(serial, f"{new}/probe trash-list")


def try_move(monitor, screen, path, error, cancel=False):
    open_transfer(monitor, screen, "tree", move=True)
    enter_destination(monitor, screen, path)
    type_keys(monitor, "ret", *(("esc",) if cancel else ()))
    expect_folder_error(monitor, screen, error)
    type_keys(monitor, "esc")


def check_cross_moves(qemu, system, work, probe):
    session = work / "cross-system.img"
    shutil.copyfile(system, session)
    note = work / "move-note"
    note.write_bytes(SOURCE.replace(b"\r\n", b"\n"))
    binary = work / "move-blob"
    payload = bytes(range(256)) * 17
    binary.write_bytes(payload)
    source = external_disk(work, "move-source", [
        (note, "/from/item"), (note, "/from/tree/nested/note"), (binary, "/from/tree/nested/blob"),
    ], [(probe, "/move-probe")])
    target = external_disk(work, "move-target", [])
    screen = work / "cross.ppm"
    with (listen() as mouse,
          boot(qemu, session, system_writable=True, second_serial=mouse, external_disk=source,
               second_external_disk=target, external_writable=True) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            read_console(serial, PROMPT)
            for line in ("mkdir /mnt/in /mnt/out", "mount -r hd0:2 /mnt/in",
                         "mount hd1:2 /mnt/out", "mkdir -p /mnt/out/target /mnt/out/taken/tree",
                         "mkdir -p /tmp/guard/tree/covered"):
                command(serial, line)
            start_desktop(serial, monitor, screen, "/tmp")
            expect_labels(monitor, screen, {(205, 109): "/tmp"}, paper=WHITE)
            pointer = SerialPointer(channel)
            pointer.wait_ready(monitor, screen)
            pointer.move(423, 318)
            pointer.click()
            expect_labels(monitor, screen, {(173, 278): "hd0:2", (219, 278): "/mnt/in",
                                            (429, 278): "RO", (173, 296): "hd1:2"}, paper=PAPER)
            pointer.move(180, 282)
            pointer.click()
            expect_labels(monitor, screen, {(205, 109): "/mnt/in"}, paper=WHITE)
            modified_key(monitor, "ctrl", "g")
            expect_labels(monitor, screen, {(173, 296): "hd1:2", (219, 296): "/mnt/out"}, paper=PAPER)
            type_keys(monitor, "down", "down", "ret")
            expect_labels(monitor, screen, {(205, 109): "/mnt/out"}, paper=WHITE)
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)

            command(serial, "echo kept > /tmp/guard/tree/note")
            start_desktop(serial, monitor, screen, "/tmp/guard")
            expect_file_names(monitor, screen, ["tree"])
            try_move(monitor, screen, "/mnt/out/target", "Copy canceled.", cancel=True)
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            command(serial, "cat /tmp/guard/tree/note", b"kept\r\n")
            command(serial, "ls -a /mnt/out/target", b".\r\n..\r\n")

            start_desktop(serial, monitor, screen, "/mnt/in/from")
            expect_file_names(monitor, screen, ["tree", "item"])
            try_move(monitor, screen, "/mnt/out/target", "The source disk is read-only.")
            expect_file_names(monitor, screen, ["tree", "item"])
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            command(serial, "ls -a /mnt/out/target", b".\r\n..\r\n")

            for line in ("umount hd1:2", "mount -r hd1:2 /mnt/out", "umount hd0:2",
                         "mount hd0:2 /mnt/in", "mkdir /mnt/in/from/tree/empty",
                         "ln -s nested/note /mnt/in/from/tree/link"):
                command(serial, line)
            start_desktop(serial, monitor, screen, "/mnt/in/from")
            expect_file_names(monitor, screen, ["tree", "item"])
            try_move(monitor, screen, "/mnt/out/target", "This disk is read-only.")
            expect_file_names(monitor, screen, ["tree", "item"])
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)

            for line in ("umount hd1:2", "mount hd1:2 /mnt/out", "umount hd0:2",
                         "mount hd0:2 /tmp/guard/tree/covered"):
                command(serial, line)
            start_desktop(serial, monitor, screen, "/tmp/guard")
            expect_file_names(monitor, screen, ["tree"])
            try_move(monitor, screen, "/mnt/out/target", "The folder contains a mounted drive.")
            expect_file_names(monitor, screen, ["tree"])
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            command(serial, "cat /tmp/guard/tree/covered/from/item", SOURCE)
            command(serial, "ls -a /mnt/out/target", b".\r\n..\r\n")

            command(serial, "umount hd0:2")
            command(serial, "mount hd0:2 /mnt/in")
            start_desktop(serial, monitor, screen, "/mnt/in/from")
            expect_file_names(monitor, screen, ["tree", "item"])
            try_move(monitor, screen, "/mnt/out/taken", "The destination already has that name.")
            expect_file_names(monitor, screen, ["tree", "item"])
            try_move(monitor, screen, "/mnt/out/target", "Copy canceled.", cancel=True)
            expect_file_names(monitor, screen, ["tree", "item"])
            type_keys(monitor, "spc", "down", "spc")
            expect_labels(monitor, screen, {(164, 316): "2 marked"})
            open_transfer(monitor, screen, "2", move=True)
            enter_destination(monitor, screen, "/mnt/out/target")
            type_keys(monitor, "ret")
            expect_pixels(monitor, screen, {(170, 126): WHITE, (170, 138): WHITE})
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            command(serial, "ls -a /mnt/in/from", b".\r\n..\r\n")
            command(serial, "ls -a /mnt/out/target", b".\r\n..\r\ntree\r\nitem\r\n")
            command(serial, "cat /mnt/out/target/tree/link", SOURCE)
            command(serial, "ls -a /mnt/out/target/tree/empty", b".\r\n..\r\n")
            command(serial, "mkdir -p /mnt/in/interrupted/tree /mnt/out/interrupted")
            command(serial, "echo original > /mnt/in/interrupted/tree/note")
            command(serial, "/mnt/in/move-probe interrupt; echo $?", b"0\r\n")
            command(serial, "cat /mnt/in/interrupted/tree/note", b"modified\r\n")
            command(serial, "cat /mnt/out/interrupted/tree/note", b"original\r\n")
            command(serial, "umount hd0:2; umount hd1:2")

    with boot(qemu, session, external_disk=source, second_external_disk=target) as (serial, _):
        read_console(serial, PROMPT)
        command(serial, "mount -r hd1:2 /mnt/out")
        command(serial, "ls -a /mnt/out/target", b".\r\n..\r\ntree\r\nitem\r\n")
        command(serial, "cat /mnt/out/target/tree/link", SOURCE)
        command(serial, "mount -r hd0:2 /mnt/in")
        command(serial, "ls -a /mnt/in/from", b".\r\n..\r\n")

    with target[0].open("rb") as backing:
        backing.seek(PARTITION_START * 512)
        volume = backing.read((work / "move-target.minix").stat().st_size)
    assert read_file(volume, "/target/tree/nested/blob")[2] == payload


def free_zones(image):
    data = image.read_bytes()
    _, zones, inode_maps, _, first, _ = struct.unpack_from("<6H", data, 1024)
    bitmap = (2 + inode_maps) * 1024
    return sum(not data[bitmap + bit // 8] & (1 << (bit % 8))
               for bit in range(1, zones - first + 1))


def check_full_and_invalid(qemu, system, work):
    session = work / "full-system.img"
    shutil.copyfile(system, session)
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
    with boot(qemu, session, system_writable=True, external_disk=disk,
              second_external_disk=corrupt, external_writable=True) as (serial, monitor):
        read_console(serial, PROMPT)
        command(serial, "mount hd1:2 /mnt", b"mount: /mnt: cannot read or verify the volume\r\n")
        command(serial, "mount hd0:2 /mnt")
        command(serial, "mkdir /mnt/new", b"mkdir: /mnt/new: no space left\r\n")
        command(serial, "mkdir -p /tmp/cannot-move/tree")
        command(serial, "echo kept > /tmp/cannot-move/tree/note")
        screen = work / "full-move.ppm"
        start_desktop(serial, monitor, screen, "/tmp/cannot-move")
        expect_file_names(monitor, screen, ["tree"])
        try_move(monitor, screen, "/mnt", "The destination disk is full.")
        expect_file_names(monitor, screen, ["tree"])
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)
        command(serial, "cat /tmp/cannot-move/tree/note", b"kept\r\n")
        command(serial, "umount /mnt")
        command(serial, "mount -r hd0:2 /mnt")
        command(serial, "cat /mnt/new", b"cat: /mnt/new: cannot open\r\n")
        command(serial, "umount /mnt")


def check_full_trash(qemu, system, work, probe):
    image = work / "full-trash-system.img"
    shutil.copyfile(system, image)
    test_disk = external_disk(work, "full-probe", [], [(probe, "/probe")])
    full_disk = (work / "full.img", GEOMETRY)
    with boot(qemu, image, system_writable=True, external_disk=full_disk, external_writable=True,
              second_external_disk=test_disk) as (serial, _):
        read_console(serial, PROMPT)
        command(serial, "mkdir /mnt/full /mnt/probe")
        command(serial, "mount hd0:2 /mnt/full")
        command(serial, "mount -r hd1:2 /mnt/probe")
        command(serial, "/mnt/probe/probe trash-put /mnt/full/filler; echo $?", b"28\r\n")
        names = shell(serial, "ls -a /mnt/full").splitlines()
        assert b"filler" in names and b".cupid-trash" not in names, names
        command(serial, "/mnt/probe/probe trash-list")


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
            check_cross_moves(args.qemu, system, work, args.probe)
            check_external_trash(args.qemu, system, work, args.probe)
        check_overlap(args.qemu, args.systems[0], work)
        check_full_and_invalid(args.qemu, args.systems[0], work)
        check_full_trash(args.qemu, args.systems[0], work, args.probe)
    print("Native mounts, descriptors, Drives, cross-volume moves, guarded deletion and Trash passed.")


if __name__ == "__main__":
    main()
