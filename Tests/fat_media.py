"""Check FAT data exchange against media built by dosfstools and mtools."""

import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, read_console, type_keys
from desktop import ACTIVE, BLUE, PAPER, WHITE, expect_labels, expect_pixels
from desktop_find import modified_key, open_find

PROMPT = b"sh$ "
GEOMETRY = (615, 8, 17)
FAT32_GEOMETRY = (800, 16, 17)
PARTITION_START = 65536
PARTITION_SECTORS = 16384
FAT32_SECTORS = 73728
MAX_NAME = "N" * 251 + ".TXT"
WIDE_SEED = "W" * 251 + ".TXT"
WIDE_NAME = "界" * 251 + ".TXT"
OEM_NAME = "│" * 8 + "." + "│" * 3
VIEW_NAME = "Q" * 64 + ".TXT"
EXPORTED_NAME = "Exported café notes.txt"
LONG_DIR = "Project Archive"
LONG_FILE = "Planning résumé.txt"
RECORDED_LONG_FILE = "AAAAAAAAAAAAxy test.txt"
SURROGATE_NAME = "AAAAAAAAAAAA😀 test.txt"
UTF8_LOCALE = {**os.environ, "LC_ALL": "C.UTF-8"}


def command(serial, line):
    encoded = line.encode("utf-8")
    serial.sendall(encoded + b"\r")
    result = read_console(serial, PROMPT)
    prefix = encoded + b"\r\n"
    assert result.startswith(prefix), result
    return result[len(prefix):-len(PROMPT)]


def make_filesystem(work, name, fat_bits, sectors, template, label):
    image = work / name
    with image.open("wb") as handle:
        handle.truncate(sectors * 512)
    subprocess.run(["mkfs.fat", "-F", str(fat_bits), "-s", "1", "-n", label, image],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["mmd", "-i", image, "::/DOCS"], check=True)
    subprocess.run(["mcopy", "-i", image, template, "::/DOCS/NOTE.TXT"], check=True)
    zero = work / "empty.txt"
    zero.touch()
    subprocess.run(["mcopy", "-i", image, zero, "::/EMPTY.TXT"], check=True)
    return image


def make_disk(work, volume, name="external.img", geometry=GEOMETRY, partition_type=None):
    image = work / name
    volume_sectors = volume.stat().st_size // 512
    cylinders, heads, sectors_per_track = geometry
    with image.open("wb") as output:
        output.truncate(cylinders * heads * sectors_per_track * 512)
        # Use slot two and leave its CHS fields zero. The partition lies above LBA 65535.
        output.seek(446 + 16 + 4)
        output.write(partition_type or (b"\x01" if volume_sectors == 2880 else b"\x06"))
        output.seek(446 + 16 + 8)
        output.write(struct.pack("<II", PARTITION_START, volume_sectors))
        output.seek(510)
        output.write(b"\x55\xaa")
        output.seek(PARTITION_START * 512)
        with volume.open("rb") as source:
            shutil.copyfileobj(source, output)
    return image


def add_filler(work, floppy, clusters):
    fill = work / "fill.bin"
    with fill.open("wb") as handle:
        handle.truncate(clusters * 512)
    subprocess.run(["mcopy", "-i", floppy, fill, "::/FILL.BIN"], check=True)


def add_straddling_chain(work, floppy, template):
    add_filler(work, floppy, 336)
    subprocess.run(["mcopy", "-i", floppy, template, "::/CROSS.TXT"], check=True)
    image = floppy.read_bytes()
    reserved, = struct.unpack_from("<H", image, 14)
    fat_sectors, = struct.unpack_from("<H", image, 22)
    root = (reserved + image[16] * fat_sectors) * 512
    slot = image.index(b"CROSS   TXT", root, root + 512)
    cluster, = struct.unpack_from("<H", image, slot + 26)
    assert cluster == 341, cluster  # FAT12 link spans bytes 511 and 512.


def prepare_write_fixture(work, volume, fat_bits):
    subprocess.run(["mmd", "-i", volume, "::/FULL"], check=True)
    for index in range(14):
        subprocess.run(["mcopy", "-i", volume, work / "empty.txt", f"::/FULL/F{index:02}.TXT"],
                       check=True)
    if fat_bits == 12:
        add_filler(work, volume, 335)  # The next free cluster is 341.


def check_export(qemu, system, work, floppy, fat16, fat32, contents):
    session = work / "put-session.img"
    shutil.copyfile(system, session)
    payload = contents.replace(b"\n", b"\r\n")
    for fixture in (floppy, fat16, fat32):
        geometry = FAT32_GEOMETRY if fixture == fat32 else GEOMETRY
        disk = make_disk(work, fixture, "writable.img", geometry,
                         b"\x0c" if fixture == fat32 else None)
        with boot(qemu, session, system_writable=True,
                  external_disk=(disk, geometry), external_writable=True) as (serial, _):
            read_console(serial, PROMPT)
            assert command(serial, "fat get hd0:2 /docs/note.txt /tmp/export") == b""
            assert command(serial, "fat put hd0:2 /tmp/export /FULL/NEW.TXT") == b""
            if fixture == fat16:
                assert command(serial, 'fat put hd0:2 /tmp/export "/Long Folder/NEW.TXT"') == b""
                assert command(serial, 'fat cat hd0:2 "/Long Folder/NEW.TXT"') == (
                    contents.replace(b"\n", b"\r\n")
                )
            assert command(serial, "fat put hd0:2 /tmp/export /OUT.TXT") == b""
            assert command(serial, f'fat put hd0:2 /tmp/export "/FULL/{EXPORTED_NAME}"') == b""
            readback = command(serial, "fat cat hd0:2 /FULL/EXPORT~1.TXT")
            assert readback == payload, (fixture.name, readback)
            assert command(serial, "mount -r hd0:2 /mnt") == b""
            assert command(serial, f'cat "/mnt/FULL/{EXPORTED_NAME}"') == payload
            assert command(serial, "umount /mnt") == b""
            assert command(serial, "fat put hd0:2 /tmp/export /out.txt") == (
                b"fat: destination already exists\r\n"
            )
            assert command(serial, "fat put hd0:2 /etc /dir.txt") == (
                b"fat: cannot open a regular source file\r\n"
            )
            assert command(serial, "fat cat hd0:2 /full/new.txt") == contents.replace(b"\n", b"\r\n")
            assert command(serial, "rm /tmp/export") == b""

        written = work / "written.img"
        with disk.open("rb") as handle:
            handle.seek(PARTITION_START * 512)
            written.write_bytes(handle.read(fixture.stat().st_size))
        subprocess.run(["fsck.fat", "-n", written], check=True, stdout=subprocess.DEVNULL)
        if fixture == fat32:
            with written.open("rb") as handle:
                bpb = handle.read(512)
                reserved, = struct.unpack_from("<H", bpb, 14)
                fat_sectors, = struct.unpack_from("<I", bpb, 36)
                root, = struct.unpack_from("<I", bpb, 44)
                records, slots = fat32_records(handle, (reserved + bpb[16] * fat_sectors) * 512,
                                               reserved * 512, root)
                handle.seek(records[slots[b"OUT     TXT"]] + 20)
                assert struct.unpack("<H", handle.read(2))[0] != 0
        names = ("::/FULL/NEW.TXT", "::/OUT.TXT", "::/DOCS/NOTE.TXT",
                 f"::/FULL/{EXPORTED_NAME}")
        for index, name in enumerate(names):
            extracted = work / f"{fixture.stem}-{system.parent.name}-{index}.txt"
            subprocess.run(["mcopy", "-i", written, name, extracted],
                           stdin=subprocess.DEVNULL, check=True, env=UTF8_LOCALE)
            assert extracted.read_bytes() == contents


def check_safe_export(qemu, system, work, fixture):
    session = work / "safe-session.img"
    disk = make_disk(work, fixture, "safe-external.img")
    shutil.copyfile(system, session)
    with boot(qemu, session, system_writable=True, external_disk=(disk, GEOMETRY),
              external_writable=True) as (serial, _):
        read_console(serial, PROMPT)
        assert command(serial, "fat put hd0:2 /etc/motd /CONSOLE.TXT") == b""
        assert command(serial, "echo mode=safe > /etc/boot.conf") == b""
    with disk.open("rb") as source:
        source.seek(PARTITION_START * 512)
        original = source.read(fixture.stat().st_size)
    with boot(qemu, session, system_writable=True, external_disk=(disk, GEOMETRY),
              external_writable=True) as (serial, _):
        assert b"Safe mode." in read_console(serial, PROMPT)
        assert command(serial, "fat cat hd0:2 /CONSOLE.TXT") == b"Welcome to Cupid16.\r\n"
        assert command(serial, "fat put hd0:2 /etc/motd /BLOCKED.TXT") == (
            b"fat: media or output I/O failed\r\n"
        )
    with disk.open("rb") as source:
        source.seek(PARTITION_START * 512)
        assert source.read(fixture.stat().st_size) == original


def check_overlapping_partition(qemu, system, work, fixture):
    disk = make_disk(work, fixture, "overlapping.img")
    with disk.open("r+b") as handle:
        handle.seek(446 + 4)
        handle.write(b"\x81")
        handle.seek(446 + 8)
        handle.write(struct.pack("<II", PARTITION_START - 1, 2))
    with boot(qemu, system, external_disk=(disk, GEOMETRY)) as (serial, _):
        read_console(serial, PROMPT)
        assert command(serial, "fat ls hd0:2 /docs") == b"NOTE.TXT\r\n"
        assert command(serial, "fat put hd0:2 /etc/motd /OUT.TXT") == (
            b"fat: check the FAT volume before writing again\r\n"
        )


def make_cycle(work, floppy):
    image = bytearray(floppy.read_bytes())
    fat_sector, = struct.unpack_from("<H", image, 14)
    fat_sectors, = struct.unpack_from("<H", image, 22)
    # Find the first Note entry through its parent cluster and loop its first link.
    root_entries, = struct.unpack_from("<H", image, 17)
    root = (fat_sector + image[16] * fat_sectors) * 512
    data = root + ((root_entries * 32 + 511) // 512) * 512
    directory = image.index(b"DOCS       ", root, data)
    cluster, = struct.unpack_from("<H", image, directory + 26)
    directory = data + (cluster - 2) * 512
    entry = image.index(b"NOTE    TXT", directory, directory + 512)
    cluster, = struct.unpack_from("<H", image, entry + 26)
    for index in range(image[16]):
        offset = (fat_sector + index * fat_sectors) * 512 + cluster + cluster // 2
        pair, = struct.unpack_from("<H", image, offset)
        pair = (pair & 15) | (cluster << 4) if cluster & 1 else (pair & 0xf000) | cluster
        struct.pack_into("<H", image, offset, pair)
    corrupt = work / "loop.img"
    corrupt.write_bytes(image)
    return corrupt


def check_media(qemu, system, work, floppy, disk, bad_floppy, payload):
    session = work / "fat-session.img"
    shutil.copyfile(system, session)
    with boot(qemu, session, data_image=floppy, system_writable=True,
              external_disk=(disk, GEOMETRY)) as (serial, _):
        read_console(serial, PROMPT)
        listed = command(serial, "fat ls fd1").splitlines()
        assert listed == [b"DOCS/", b"EMPTY.TXT", b"FILL.BIN", b"CROSS.TXT"], listed
        assert command(serial, "fat ls fd1 /docs") == b"NOTE.TXT\r\nBackup Notes.txt\r\n"
        assert command(serial, 'fat cat fd1 "/docs/backup notes.txt"') == payload
        assert command(serial, "fat cat fd1 /docs/../EMPTY.txt") == b""
        assert command(serial, "fat cat fd1 /DoCs/nOtE.TxT") == payload
        assert command(serial, "fat cat fd1 /cross.txt") == payload
        assert command(serial, "fat ls hd0:1") == b"fat: unsupported FAT volume or partition\r\n"
        assert command(serial, "fat ls hd0:2 /docs") == b"NOTE.TXT\r\n"
        assert command(serial, "fat ls hd1:2") == b"fat: external drive unavailable or reserved by Cupid16\r\n"
        assert command(serial, "fat get hd0:2 /docs/note.txt /tmp/shared") == b""
        assert command(serial, "fat get fd1 /empty.txt /tmp/shared") == b"fat: cannot create destination\r\n"
        assert command(serial, "cat /tmp/shared") == payload
    with boot(qemu, session, data_image=bad_floppy, system_writable=True) as (serial, _):
        read_console(serial, PROMPT)
        assert command(serial, "cat /tmp/shared") == payload
        assert command(serial, "fat get fd1 /docs/note.txt /tmp/loop") == b"fat: invalid FAT metadata\r\n"
        listing = command(serial, "ls /tmp").splitlines()
        assert b"loop" not in listing and not any(name.startswith(b".fat-") for name in listing), listing
        assert command(serial, "fat cat fd1 /docs") == b"fat: expected a FAT regular file\r\n"
        assert command(serial, "fat cat fd1 /docs/note.txt/") == b"fat: expected a FAT directory\r\n"


def make_fat32(work, source, probe):
    volume = make_filesystem(work, "fat32.img", 32, FAT32_SECTORS, source, "FAT32")
    add_filler(work, volume, 65536)
    subprocess.run(["mmd", "-i", volume, f"::/{LONG_DIR}"], check=True)
    subprocess.run(["mmd", "-i", volume, "::/WIDE"], check=True)
    for name in (f"{LONG_DIR}/{LONG_FILE}", MAX_NAME, f"WIDE/{WIDE_SEED}", RECORDED_LONG_FILE,
                 "Broken checksum.txt", "Unpaired surrogate.txt", "Broken ordinal.txt", "OEM.TXT",
                 "OEM2.TXT"):
        subprocess.run(["mcopy", "-i", volume, source, f"::/{name}"], check=True, env=UTF8_LOCALE)
    subprocess.run(["mcopy", "-i", volume, probe, "::/PROBE.BIN"], check=True)
    subprocess.run(["fsck.fat", "-n", volume], check=True, stdout=subprocess.DEVNULL)
    return volume


def fat32_records(handle, data, fat, cluster):
    records, short_slots = [], {}
    while cluster < 0x0ffffff8:
        sector = data + (cluster - 2) * 512
        handle.seek(sector)
        directory = handle.read(512)
        for offset in range(0, len(directory), 32):
            if directory[offset] == 0:
                return records, short_slots
            if directory[offset + 11] != 0x0f:
                short_slots[directory[offset:offset + 11]] = len(records)
            records.append(sector + offset)
        handle.seek(fat + cluster * 4)
        cluster, = struct.unpack("<I", handle.read(4))
    return records, short_slots


def patch_fat32(disk, bad_chain=False):
    base = PARTITION_START * 512
    with disk.open("r+b") as handle:
        handle.seek(base)
        bpb = handle.read(512)
        reserved, = struct.unpack_from("<H", bpb, 14)
        copies = bpb[16]
        fat_sectors, = struct.unpack_from("<I", bpb, 36)
        root_cluster, = struct.unpack_from("<I", bpb, 44)
        data = base + (reserved + copies * fat_sectors) * 512
        # Select the second FAT and disfigure the inactive header.
        handle.seek(base + 40)
        handle.write(b"\x81\x00")
        handle.seek(base + reserved * 512)
        handle.write(b"\0")
        fat = base + (reserved + fat_sectors) * 512
        records, short_slots = fat32_records(handle, data, fat, root_cluster)
        handle.seek(records[short_slots[b"PROJEC~1   "]] + 20)
        assert struct.unpack("<H", handle.read(2))[0] > 0
        # The two halves of the UTF-16 surrogate pair cross a VFAT record boundary.
        short = short_slots[b"AAAAAA~1TXT"]
        handle.seek(records[short - 1] + 30)
        handle.write(struct.pack("<H", 0xd83d))
        handle.seek(records[short - 2] + 1)
        handle.write(struct.pack("<H", 0xde00))
        handle.seek(records[short_slots[b"BROKEN~1TXT"] - 1] + 13)
        checksum = handle.read(1)
        handle.seek(-1, 1)
        handle.write(bytes([checksum[0] ^ 1]))
        handle.seek(records[short_slots[b"UNPAIR~1TXT"] - 1] + 1)
        handle.write(struct.pack("<H", 0xd800))
        handle.seek(records[short_slots[b"BROKEN~2TXT"] - 1])
        handle.write(b"\x02")
        handle.seek(records[short_slots[b"OEM     TXT"]])
        handle.write(b"\x90")  # DOS code page 437 encodes É as 0x90.
        handle.seek(records[short_slots[b"OEM2    TXT"]])
        handle.write(b"\xb3" * 11)  # The decoded alias exceeds the old 30-byte record.
        handle.seek(records[short_slots[b"WIDE       "]])
        wide_dir = handle.read(32)
        high, = struct.unpack_from("<H", wide_dir, 20)
        low, = struct.unpack_from("<H", wide_dir, 26)
        records, short_slots = fat32_records(handle, data, fat, high << 16 | low)
        # Keep the valid 255-unit name and its alias, but make its UTF-8 form exceed PATH_MAX.
        wide = short_slots[b"WWWWWW~1TXT"]
        offsets = (1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30)
        for unit in range(251):
            record, slot = divmod(unit, len(offsets))
            handle.seek(records[wide - record - 1] + offsets[slot])
            handle.write("界".encode("utf-16le"))
        if bad_chain:
            handle.seek(fat + root_cluster * 4)
            handle.write(struct.pack("<I", root_cluster))


def check_fat32(qemu, system, work, disk, payload):
    session = work / "fat32-session.img"
    shutil.copyfile(system, session)
    with boot(qemu, session, system_writable=True,
              external_disk=(disk, FAT32_GEOMETRY)) as (serial, _):
        read_console(serial, PROMPT)
        listed = command(serial, "fat ls hd0:2").decode("utf-8").splitlines()
        assert listed == ["DOCS/", "EMPTY.TXT", "FILL.BIN", f"{LONG_DIR}/", "WIDE/", MAX_NAME,
                          SURROGATE_NAME, "BROKEN~1.TXT", "UNPAIR~1.TXT", "BROKEN~2.TXT",
                          "ÉEM.TXT", OEM_NAME, "PROBE.BIN"], listed
        assert command(serial, "fat ls hd0:2 /WIDE") == WIDE_NAME.encode("utf-8") + b"\r\n"
        assert command(serial, f'fat ls hd0:2 "/{LONG_DIR}"') == (
            LONG_FILE.encode("utf-8") + b"\r\n"
        )
        assert command(serial, f'fat cat hd0:2 "/project archive/{LONG_FILE}"') == payload
        assert command(serial, "fat ls -s hd0:2 /PROJEC~1") == b"PLANNI~1.TXT\r\n"
        assert command(serial, "fat cat hd0:2 /PROJEC~1/PLANNI~1.TXT") == payload
        assert command(serial, "fat cat hd0:2 /PROJEC~1/../EMPTY.TXT") == b""
        assert command(serial, f'fat cat hd0:2 "/{SURROGATE_NAME}"') == payload
        assert command(serial, "fat cat hd0:2 /Éem.txt") == payload
        assert command(serial, "fat cat hd0:2 /NNNNNN~1.TXT") == payload
        for alias in ("BROKEN~1.TXT", "UNPAIR~1.TXT", "BROKEN~2.TXT"):
            assert command(serial, f"fat cat hd0:2 /{alias}") == payload
        assert command(serial, 'fat cat hd0:2 "/Broken checksum.txt"') == (
            b"fat: file or directory not found\r\n"
        )
        assert command(serial, f'fat get hd0:2 "/{LONG_DIR}/{LONG_FILE}" /tmp/fat32') == b""
        assert command(serial, "cat /tmp/fat32") == payload
        assert command(serial, "fat put hd0:2 /etc/motd /CUPID.TXT") == b""
        assert command(serial, "fat cat hd0:2 /CUPID.TXT") == b"Welcome to Cupid16.\r\n"


def check_mounted_fat(qemu, system, work, disk, geometry, bits, payload):
    session = work / "mounted-fat.img"
    shutil.copyfile(system, session)
    with boot(qemu, session, system_writable=True, external_disk=(disk, geometry)) as (serial, _):
        read_console(serial, PROMPT)
        assert command(serial, "mount hd0:2 /mnt") == b"mount: /mnt: read-only operation required\r\n"
        assert command(serial, "mount -r hd0:2 /mnt") == b""
        assert command(serial, "cat /mnt/docs/note.txt") == payload
        assert command(serial, "cat /mnt/docs/../../etc/motd") == b"Welcome to Cupid16.\r\n"
        assert command(serial, "ln -s /mnt/DOCS /tmp/there") == b""
        assert command(serial, "cat /tmp/there/note.txt") == payload
        assert command(serial, "mkdir /mnt/NEW") == b"mkdir: /mnt/NEW: read-only filesystem\r\n"
        assert command(serial, "umount /mnt < /mnt/EMPTY.TXT") == (
            b"umount: /mnt: device or directory in use\r\n"
        )
        if bits == 12:
            assert command(serial, 'cat "/mnt/DOCS/Backup Notes.txt"') == payload
            assert command(serial, "cat /mnt/CROSS.TXT") == payload
        if bits == 16:
            assert command(serial, "ls /mnt/VIEW") == VIEW_NAME.encode("ascii") + b"\r\n"
        if bits == 32:
            listing = command(serial, "ls /mnt").decode("utf-8").splitlines()
            assert MAX_NAME in listing and OEM_NAME in listing
            assert command(serial, "ls /mnt/WIDE") == b"WWWWWW~1.TXT\r\n"
            for alias in ("BROKEN~1.TXT", "UNPAIR~1.TXT", "BROKEN~2.TXT"):
                assert alias in listing
                assert command(serial, f"cat /mnt/{alias}") == payload
            assert command(serial, "cat /mnt/WIDE/WWWWWW~1.TXT") == payload
            assert command(serial, f'cat "/mnt/{LONG_DIR}/{LONG_FILE}"') == payload
            assert command(serial, f'cd "/mnt/{LONG_DIR}"; pwd') == b"/mnt/Project Archive\r\n"
            assert command(serial, "cd ..; cd ..; pwd") == b"/\r\n"
            assert command(serial, "/mnt/PROBE.BIN; echo $?") == b"0\r\n"
        assert command(serial, "umount /mnt") == b""
        assert command(serial, "ls /mnt") == b""


def check_mounted_desktop(qemu, system, work, disk):
    screen = work / "fat-preview.ppm"
    with boot(qemu, system, external_disk=(disk, GEOMETRY), memory="1") as (serial, monitor):
        read_console(serial, PROMPT)
        assert command(serial, "mount -r hd0:2 /mnt") == b""
        serial.sendall(b"desktop /mnt/VIEW\r")
        expect_pixels(monitor, screen, {(200, 86): ACTIVE})
        modified_key(monitor, "ctrl", "p")
        expect_labels(monitor, screen, {(256, 198): "Readable on two filesystems."})
        type_keys(monitor, "f4")
        type_keys(monitor, "f9")
        expect_labels(monitor, screen, {(249, 199): VIEW_NAME[-35:]}, ink=WHITE, paper=BLUE)
        expect_pixels(monitor, screen, {(469, 198): PAPER})
        type_keys(monitor, "esc")
        open_find(monitor, screen)
        query = VIEW_NAME.lower()
        for end in range(5, len(query) + 5, 5):
            type_keys(monitor, *["dot" if ch == "." else ch for ch in query[end - 5:end]])
            expect_labels(monitor, screen, {(242, 167): query[:end][-59:]}, paper=WHITE)
        type_keys(monitor, "ret")
        expect_labels(monitor, screen, {(189, 221): VIEW_NAME[:32], (381, 221): "/mnt/VIEW"},
                      ink=WHITE, paper=BLUE)


def check_fat32_geometry(qemu, system, work, volume):
    disk = make_disk(work, volume, "fat32-invalid.img", FAT32_GEOMETRY, b"\x0b")
    with boot(qemu, system, external_disk=(disk, FAT32_GEOMETRY)) as (serial, _):
        read_console(serial, PROMPT)
        assert command(serial, "fat ls hd0:2 /docs") == b"NOTE.TXT\r\n"
    patch_fat32(disk, bad_chain=True)
    with boot(qemu, system, external_disk=(disk, FAT32_GEOMETRY)) as (serial, _):
        read_console(serial, PROMPT)
        assert command(serial, "fat ls hd0:2") == b"fat: invalid FAT metadata\r\n"
        assert command(serial, "mount -r hd0:2 /mnt") == b"mount: /mnt: cannot read or verify the volume\r\n"

    with disk.open("r+b") as handle:
        handle.seek(PARTITION_START * 512 + 36)
        handle.write(struct.pack("<I", 0x80000000))
    with boot(qemu, system, external_disk=(disk, FAT32_GEOMETRY)) as (serial, _):
        read_console(serial, PROMPT)
        assert command(serial, "fat ls hd0:2") == b"fat: invalid FAT metadata\r\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--hard-disk", type=Path, required=True)
    parser.add_argument("--fault-check", type=Path, required=True)
    parser.add_argument("--mount-probe", type=Path, required=True)
    parser.add_argument("systems", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as temporary:
        work = Path(temporary)
        source = work / "input.txt"
        contents = b"Readable on two filesystems.\n" * 25
        source.write_bytes(contents)
        floppy = make_filesystem(work, "fat12.img", 12, 2880, source, "EXTERNAL")
        add_straddling_chain(work, floppy, source)
        subprocess.run(["mcopy", "-i", floppy, source, "::/DOCS/Backup Notes.txt"], check=True)
        fat16 = make_filesystem(work, "fat16.img", 16, PARTITION_SECTORS, source, "PARTITION")
        subprocess.run(["mmd", "-i", fat16, "::/VIEW"], check=True)
        subprocess.run(["mcopy", "-i", fat16, source, f"::/VIEW/{VIEW_NAME}"], check=True)
        disk = make_disk(work, fat16)
        fat32 = make_fat32(work, source, args.mount_probe)
        disk12 = make_disk(work, floppy, "fat12-external.img")
        disk32 = make_disk(work, fat32, "fat32-external.img", FAT32_GEOMETRY, b"\x0c")
        patch_fat32(disk32)
        cycle = make_cycle(work, floppy)
        write12 = make_filesystem(work, "write12.img", 12, 2880, source, "WRITABLE")
        write16 = make_filesystem(work, "write16.img", 16, PARTITION_SECTORS, source, "WRITABLE")
        write32 = make_filesystem(work, "write32.img", 32, FAT32_SECTORS, source, "WRITABLE")
        prepare_write_fixture(work, write12, 12)
        prepare_write_fixture(work, write16, 16)
        prepare_write_fixture(work, write32, 32)
        add_filler(work, write32, 66040)  # The next two clusters span allocation windows.
        subprocess.run(["mmd", "-i", write16, "::/Long Folder"], check=True)
        subprocess.run([args.fault_check.resolve(), write12, write16, write32], check=True)
        for system in args.systems:
            payload = contents.replace(b"\n", b"\r\n")
            check_media(args.qemu, system, work, floppy, disk, cycle, contents.replace(b"\n", b"\r\n"))
            check_export(args.qemu, system, work, write12, write16, write32, contents)
            check_safe_export(args.qemu, system, work, write12)
            check_fat32(args.qemu, system, work, disk32, contents.replace(b"\n", b"\r\n"))
            for image, geometry, bits in ((disk12, GEOMETRY, 12), (disk, GEOMETRY, 16),
                                          (disk32, FAT32_GEOMETRY, 32)):
                check_mounted_fat(args.qemu, system, work, image, geometry, bits, payload)
            check_mounted_desktop(args.qemu, system, work, disk)
        check_fat32_geometry(args.qemu, args.systems[0], work, fat32)
        check_overlapping_partition(args.qemu, args.systems[0], work, write16)
        with boot(args.qemu, args.hard_disk, disk_geometry=HARD_DISK_GEOMETRY,
                  external_disk=(disk, GEOMETRY)) as (serial, _):
            read_console(serial, PROMPT)
            assert command(serial, "fat ls hd0:1") == (
                b"fat: external drive unavailable or reserved by Cupid16\r\n"
            )
            assert command(serial, "fat ls hd1:2 /docs") == b"NOTE.TXT\r\n"
            assert command(serial, "fat put hd0:1 /etc/motd /OUT.TXT") == (
                b"fat: cannot lock the external drive for writing\r\n"
            )
    print("FAT12, FAT16 and FAT32 data exchange and mounted reads passed.")


if __name__ == "__main__":
    main()
