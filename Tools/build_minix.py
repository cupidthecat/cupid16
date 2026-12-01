"""Build a writable MINIX V1 root floppy with 30-byte names."""

import argparse
from dataclasses import dataclass, field
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory


BLOCK = 1024
MAX_KERNEL_BYTES = 96 * 512
ZONE_COUNT = 1440
INODE_COUNT = 256
INODE_SIZE = 32
INODE_MAP = 2
ZONE_MAP = 3
INODE_TABLE = 4
FIRST_DATA = INODE_TABLE + INODE_COUNT * INODE_SIZE // BLOCK
DIRECT = 7
PER_INDIRECT = BLOCK // 2
MAX_FILE_SIZE = (DIRECT + PER_INDIRECT + PER_INDIRECT ** 2) * BLOCK
DIRECTORY_MODE = 0o40755
ROOT_DIRS = ("bin", "boot", "dev", "etc", "home", "lib", "mnt", "opt", "root",
             "sbin", "tmp", "usr", "var")


@dataclass
class Entry:
    mode: int = DIRECTORY_MODE
    data: bytes = b""
    children: dict = field(default_factory=dict)
    number: int = 0


def file_path(path):
    parts = path.split("/")
    if parts[0] or len(parts) < 2:
        raise ValueError(f"Use an absolute guest path for {path!r}.")
    names = [part.encode("utf-8") for part in parts[1:]]
    if sum(len(name) + 1 for name in names) > 511:
        raise ValueError(f"The guest path {path!r} exceeds 511 bytes.")
    if any(not name or len(name) > 30 or b"\0" in name or name in (b".", b"..")
           for name in names):
        raise ValueError(f"Invalid MINIX path {path!r}. Names must fit in 30 bytes.")
    return names


def install_file(root, path, data, mode):
    *parents, name = file_path(path)
    parent = root
    for part in parents:
        parent = parent.children.setdefault(part, Entry())
        if parent.mode != DIRECTORY_MODE:
            raise ValueError(f"A file occupies a parent of {path!r}.")
    if name in parent.children:
        raise ValueError(f"The guest path {path!r} is already in use.")
    parent.children[name] = Entry(mode=mode, data=data)


def read_payload(source, limit):
    with source.open("rb") as stream:
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError(f"{source} exceeds the {limit}-byte limit.")
    return data


def word_sum(data):
    return sum(word for (word,) in struct.iter_unpack("<H", data)) & 0xFFFF


def boot_block(nasm, kernel, output):
    padded = kernel + bytes(len(kernel) % 2)
    checksum = word_sum(padded)
    subprocess.run(
        [nasm, "-I", "Include/", "-f", "bin", f"-DKERNEL_BYTES={len(kernel)}",
         f"-DKERNEL_CHECKSUM={checksum}", "-o", str(output), "Boot/minix.asm"],
        check=True,
    )
    block = bytearray(output.read_bytes())
    if len(block) != BLOCK or block[510:512] != b"\x55\xaa":
        raise ValueError("The MINIX boot block has an invalid size or signature.")
    struct.pack_into("<H", block, BLOCK - 2, -word_sum(block[512:]) & 0xFFFF)
    return block


def chunks(data, length):
    for offset in range(0, len(data), length):
        yield data[offset:offset + length]


class Volume:
    def __init__(self):
        self.image = bytearray(ZONE_COUNT * BLOCK)
        self.next_zone = FIRST_DATA
        self.next_inode = 1
        struct.pack_into("<6HI2H", self.image, BLOCK, INODE_COUNT, ZONE_COUNT, 1, 1,
                         FIRST_DATA, 0, MAX_FILE_SIZE, 0x138F, 1)

    def zone(self, data):
        number = self.next_zone
        if number == ZONE_COUNT:
            raise ValueError("The root floppy has no free data zones.")
        start = number * BLOCK
        self.image[start:start + len(data)] = data
        self.next_zone += 1
        return number

    def table(self, zones):
        return self.zone(struct.pack(f"<{len(zones)}H", *zones))

    def data_zones(self, data):
        zones = [self.zone(block) for block in chunks(data, BLOCK)]
        direct = zones[:DIRECT]
        single = zones[DIRECT:DIRECT + PER_INDIRECT]
        double = zones[DIRECT + PER_INDIRECT:]
        if single:
            direct.append(self.table(single))
        if double:
            direct.append(self.table([self.table(group) for group in chunks(double, PER_INDIRECT)]))
        return direct + [0] * (9 - len(direct))

    def number(self, entry):
        if self.next_inode > INODE_COUNT:
            raise ValueError("The root floppy has no free inodes.")
        entry.number = self.next_inode
        self.next_inode += 1

    def write_entry(self, entry, parent):
        if entry.mode == DIRECTORY_MODE:
            children = sorted(entry.children.items())
            links = 2 + sum(child.mode == DIRECTORY_MODE for _, child in children)
            if links > 250:
                raise ValueError("A directory exceeds the MINIX V1 link limit.")
            entries = [(entry.number, b"."), (parent, b"..")]
            for name, child in children:
                self.number(child)
                entries.append((child.number, name))
            data = b"".join(struct.pack("<H30s", number, name) for number, name in entries)
            for _, child in children:
                self.write_entry(child, entry.number)
        else:
            links = 1
            data = entry.data
        offset = INODE_TABLE * BLOCK + (entry.number - 1) * INODE_SIZE
        struct.pack_into("<HHIIBB9H", self.image, offset, entry.mode, 0, len(data), 0, 0,
                         links, *self.data_zones(data))

    def bitmap(self, block, first_free, end):
        # Bit zero is reserved. Padding past the last valid bit is allocated.
        start = block * BLOCK
        self.image[start:start + BLOCK] = b"\xff" * BLOCK
        for bit in range(first_free, end):
            self.image[start + bit // 8] &= ~(1 << (bit % 8))

    def encode(self, root):
        self.number(root)
        self.write_entry(root, root.number)
        self.bitmap(INODE_MAP, self.next_inode, INODE_COUNT + 1)
        self.bitmap(ZONE_MAP, self.next_zone - FIRST_DATA + 1, ZONE_COUNT - FIRST_DATA + 1)
        return self.image


def build(output, files, programs, kernel_path=None, nasm="nasm"):
    root = Entry(children={name.encode("ascii"): Entry() for name in ROOT_DIRS})
    for entries, mode in ((files, 0o100644), (programs, 0o100755)):
        for source, path in entries:
            install_file(root, path, read_payload(Path(source), ZONE_COUNT * BLOCK), mode)
    kernel = None
    if kernel_path is not None:
        kernel = read_payload(kernel_path, MAX_KERNEL_BYTES)
        if not kernel:
            raise ValueError("The kernel payload is empty.")
        install_file(root, "/boot/kernel", kernel, 0o100644)
    disk = Volume().encode(root)
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as temporary:
        directory = Path(temporary)
        if kernel is not None:
            disk[:BLOCK] = boot_block(nasm, kernel, directory / "boot.bin")
        image = directory / "root.img"
        image.write_bytes(disk)
        image.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--file", nargs=2, action="append", default=[], metavar=("SOURCE", "GUEST_PATH"),
                        help="install a readable and writable regular file")
    parser.add_argument("--program", nargs=2, action="append", default=[], metavar=("SOURCE", "GUEST_PATH"),
                        help="install a regular file with execute permission")
    parser.add_argument("--kernel", type=Path, help="install the kernel and assemble the BIOS boot block")
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        build(args.output, args.file, args.program, args.kernel, args.nasm)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
