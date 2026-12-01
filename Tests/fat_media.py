"""Check FAT data exchange against media built by dosfstools and mtools."""

import argparse
from pathlib import Path
import shutil
import struct
import subprocess
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, read_console

PROMPT = b"sh$ "
GEOMETRY = (615, 8, 17)
PARTITION_START = 65536
PARTITION_SECTORS = 16384


def command(serial, line):
    serial.sendall(line.encode("ascii") + b"\r")
    result = read_console(serial, PROMPT)
    prefix = line.encode("ascii") + b"\r\n"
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


def make_disk(work, volume):
    image = work / "external.img"
    cylinders, heads, sectors_per_track = GEOMETRY
    with image.open("wb") as output:
        output.truncate(cylinders * heads * sectors_per_track * 512)
        # Use slot two and leave its CHS fields zero. The partition lies above LBA 65535.
        output.seek(446 + 16 + 4)
        output.write(b"\x06")
        output.seek(446 + 16 + 8)
        output.write(struct.pack("<II", PARTITION_START, PARTITION_SECTORS))
        output.seek(510)
        output.write(b"\x55\xaa")
        output.seek(PARTITION_START * 512)
        with volume.open("rb") as source:
            shutil.copyfileobj(source, output)
    return image


def add_straddling_chain(work, floppy, template):
    fill = work / "fill.bin"
    with fill.open("wb") as handle:
        handle.truncate(336 * 512)
    subprocess.run(["mcopy", "-i", floppy, fill, "::/FILL.BIN"], check=True)
    subprocess.run(["mcopy", "-i", floppy, template, "::/CROSS.TXT"], check=True)
    image = floppy.read_bytes()
    reserved, = struct.unpack_from("<H", image, 14)
    fat_sectors, = struct.unpack_from("<H", image, 22)
    root = (reserved + image[16] * fat_sectors) * 512
    slot = image.index(b"CROSS   TXT", root, root + 512)
    cluster, = struct.unpack_from("<H", image, slot + 26)
    assert cluster == 341, cluster  # FAT12 link spans bytes 511 and 512.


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
        assert command(serial, "fat ls fd1 /docs") == b"NOTE.TXT\r\n"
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--hard-disk", type=Path, required=True)
    parser.add_argument("systems", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as temporary:
        work = Path(temporary)
        source = work / "input.txt"
        contents = b"Readable on two filesystems.\n" * 25
        source.write_bytes(contents)
        floppy = make_filesystem(work, "fat12.img", 12, 2880, source, "EXTERNAL")
        add_straddling_chain(work, floppy, source)
        fat16 = make_filesystem(work, "fat16.img", 16, PARTITION_SECTORS, source, "PARTITION")
        disk = make_disk(work, fat16)
        cycle = make_cycle(work, floppy)
        for system in args.systems:
            check_media(args.qemu, system, work, floppy, disk, cycle, contents.replace(b"\n", b"\r\n"))
        with boot(args.qemu, args.hard_disk, disk_geometry=HARD_DISK_GEOMETRY,
                  external_disk=(disk, GEOMETRY)) as (serial, _):
            read_console(serial, PROMPT)
            assert command(serial, "fat ls hd0:1") == (
                b"fat: external drive unavailable or reserved by Cupid16\r\n"
            )
            assert command(serial, "fat ls hd1:2 /docs") == b"NOTE.TXT\r\n"
    print("FAT12 and FAT16 data exchange passed.")


if __name__ == "__main__":
    main()
