"""Check native block storage, cache eviction and interrupted saves."""

import argparse
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import zlib

from boot import HARD_DISK_GEOMETRY, PROMPT, boot, read_console, read_prompt
from desktop_file_transfers import read_file

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from build_minix import BLOCK, SECTOR, build as minix


HEADER = struct.Struct("<4sHHII")
RECORD = struct.Struct("<HHII")
PAGES = 20
BLOCK_BYTES = 4096
FIRST_ID = 3
HIGH_ID = 57
EDIT_BYTES = BLOCK_BYTES - 23
PAPER = "/home/paper.c16d"
PASS = b"Document store check passed.\r\nExit 0\r\n"
SAVE_TIMEOUT = 180


def sample(low=1, high=1):
    """Build the expected file independently from the SDK writer."""
    offset = HEADER.size + PAGES * RECORD.size
    directory = bytearray()
    payloads = []
    for index in range(PAGES):
        key = (index + 1) * 3
        revision = low if key == FIRST_ID else high if key == HIGH_ID else 1
        size = EDIT_BYTES if key == HIGH_ID and high != 1 else BLOCK_BYTES
        payload = bytes((key * 7 + i * 3 + i // 256 + revision * 19) & 255 for i in range(size))
        directory += RECORD.pack(key, size, offset, zlib.crc32(payload))
        payloads.append(payload)
        if key == HIGH_ID:
            assert offset > 65536
        offset += size
    return HEADER.pack(b"C16D", 1, PAGES, zlib.crc32(directory), 0) + directory + b"".join(payloads)


def run(serial, scenario, path=PAPER):
    serial.sendall(f"runw /docstore {scenario} {path}\r".encode("ascii"))
    output = read_console(serial, PROMPT, timeout=SAVE_TIMEOUT)
    assert PASS in output, output
    return output


def disk_volume(path, hard_disk):
    image = path.read_bytes()
    if hard_disk:
        start = struct.unpack_from("<I", image, 454)[0]
        return image[start * SECTOR:]
    return image


def verify_temporary(image):
    _, _, home = read_file(image, "/home")
    names = [name.split(b"\0", 1)[0] for inode, name in struct.iter_unpack("<H30s", home) if inode]
    pending = [name for name in names if name.startswith(b".dc")]
    assert len(pending) == 1, names
    partial = read_file(image, "/home/" + pending[0].decode("ascii"))[2]
    assert partial.startswith(b"C16D") and len(partial) == HEADER.size + PAGES * RECORD.size + 3 * BLOCK_BYTES


def check_hard_disk(args, kernel, work):
    short_index = work / "short.c16d"
    short_index.write_bytes(sample()[:HEADER.size + RECORD.size - 1])
    bad_crc = work / "bad.c16d"
    data = bytearray(sample())
    high_offset = RECORD.unpack_from(data, HEADER.size + (HIGH_ID // 3 - 1) * RECORD.size)[2]
    data[high_offset + 37] ^= 1
    bad_crc.write_bytes(data)
    image = work / "documents.img"
    minix(image, [(short_index, "/short.c16d"), (bad_crc, "/bad.c16d")],
          [(args.program, "/docstore")], kernel, args.nasm, hard_disk=True)

    def guest():
        return boot(args.qemu, image, system_writable=True, disk_geometry=HARD_DISK_GEOMETRY)

    with guest() as (serial, _):
        read_prompt(serial)
        run(serial, "create")
        run(serial, "index", "/short.c16d")
        run(serial, "payload", "/bad.c16d")
    assert read_file(disk_volume(image, True), PAPER)[2] == sample()
    with guest() as (serial, _):
        read_prompt(serial)
        run(serial, "edit")
    assert read_file(disk_volume(image, True), PAPER)[2] == sample(2, 2)
    with guest() as (serial, _):
        read_prompt(serial)
        run(serial, "check")
        serial.sendall(f"runw /docstore interrupt {PAPER}\r".encode("ascii"))
        read_console(serial, b"Replacement contains three blocks.\r\n", timeout=SAVE_TIMEOUT)
    image_after_cut = disk_volume(image, True)
    assert read_file(image_after_cut, PAPER)[2] == sample(2, 2)
    verify_temporary(image_after_cut)
    with guest() as (serial, _):
        read_prompt(serial)
        run(serial, "check")
        run(serial, "race")
    assert read_file(disk_volume(image, True), PAPER)[2] == sample(3, 2)
    with guest() as (serial, _):
        read_prompt(serial)
        run(serial, "winner")


def check_full_disk(args, kernel, work):
    image = work / "full.img"
    initial = work / "initial.c16d"
    initial.write_bytes(sample())
    filler = work / "filler"
    filler.write_bytes(bytes(1210 * BLOCK))
    minix(image, [(initial, PAPER), (filler, "/filler")], [(args.program, "/docstore")],
          kernel, args.nasm)
    with boot(args.qemu, image, system_writable=True) as (serial, _):
        read_prompt(serial)
        output = run(serial, "full")
        assert b"Replacement stopped on a full volume.\r\n" in output, output
    assert read_file(disk_volume(image, False), PAPER)[2] == sample(2, 2)
    with boot(args.qemu, image, system_writable=True) as (serial, _):
        read_prompt(serial)
        run(serial, "check")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("--program", required=True, type=Path)
    parser.add_argument("kernels", type=Path, nargs="+")
    args = parser.parse_args()
    for kernel in args.kernels:
        with TemporaryDirectory() as directory:
            work = Path(directory)
            check_hard_disk(args, kernel, work)
            check_full_disk(args, kernel, work)
        print(f"{kernel.parent.name}: large documents, bounded pins, competing saves and recovery passed.")


if __name__ == "__main__":
    main()
