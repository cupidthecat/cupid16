"""Generate a MINIX V1 test floppy without the kernel's reader."""

import argparse
from pathlib import Path
import struct

BLOCK = 1024
ZONES = 1440
INODE_TABLE = 4
FIRST_DATA = 5
LONG_NAME = "abcdefghijklmnopqrstuvwxyz1234"
WELCOME = b"Welcome to the Cupid16 data floppy.\n"


def image():
    disk = bytearray(ZONES * BLOCK)
    struct.pack_into("<6HI2H", disk, BLOCK, 32, ZONES, 1, 1, FIRST_DATA, 0,
                     (7 + 512 + 512 * 512) * BLOCK, 0x138F, 1)
    disk[2 * BLOCK:4 * BLOCK] = b"\xff" * (2 * BLOCK)
    for bit in range(1, 33):
        disk[2 * BLOCK + bit // 8] &= ~(1 << (bit % 8))
    for bit in range(1, ZONES - FIRST_DATA + 1):
        disk[3 * BLOCK + bit // 8] &= ~(1 << (bit % 8))

    def inode(number, mode, size, links, zones):
        offset = INODE_TABLE * BLOCK + (number - 1) * 32
        struct.pack_into("<HHIIBB9H", disk, offset, mode, 0, size, 0, 0, links,
                         *(zones + [0] * (9 - len(zones))))
        disk[2 * BLOCK + number // 8] |= 1 << (number % 8)

    def zone(number, data):
        offset = number * BLOCK
        disk[offset:offset + len(data)] = data
        bit = number - FIRST_DATA + 1
        disk[3 * BLOCK + bit // 8] |= 1 << (bit % 8)

    def directory(number, block, links, entries):
        data = b"".join(struct.pack("<H30s", ino, name.encode("ascii"))
                        for ino, name in entries)
        inode(number, 0o40755, len(data), links, [block])
        zone(block, data)

    directory(1, 5, 4, [(1, "."), (1, ".."), (2, "etc"), (4, LONG_NAME), (7, "full")])
    directory(2, 18, 2, [(2, "."), (1, ".."), (0, ""), (3, "welcome"),
                         (5, "empty"), (6, "sparse")])
    inode(3, 0o100644, len(WELCOME), 1, [1439])
    zone(1439, WELCOME)
    long_text = b"Thirty-byte name.\n"
    inode(4, 0o100644, len(long_text), 1, [9])
    zone(9, long_text)
    inode(5, 0o100644, 0, 1, [])

    double_position = (7 + 512) * BLOCK
    inode(6, 0o100644, double_position + 6, 1, [35, 0, 0, 0, 0, 0, 0, 30, 32])
    zone(35, b"direct")
    zone(30, struct.pack("<H", 31))
    zone(31, b"single")
    zone(32, struct.pack("<H", 33))
    zone(33, struct.pack("<H", 34))
    zone(34, b"double")
    directory(7, 25, 2, [(7, "."), (1, "..")] + [(8, f"entry{i}") for i in range(30)])
    inode(8, 0o100644, 0, 30, [])
    return disk


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    output = parser.parse_args().output
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(image())
