"""Build a MINIX V1 floppy or hard disk image with 30-byte names."""

import argparse
from dataclasses import dataclass, field
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory


SECTOR = 512
BLOCK = 2 * SECTOR
MAX_KERNEL_BYTES = 128 * SECTOR
FLOPPY_ZONES = 1440
HARD_DISK_ZONES = 16384
HARD_DISK_GEOMETRY = (615, 4, 17)
PARTITION_TYPE = 0x81
INODE_SIZE = 32
INODE_MAP = 2
MAP_BITS = BLOCK * 8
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


def boot_block(nasm, kernel, output, hard_disk):
    padded = kernel + bytes(len(kernel) % 2)
    checksum = word_sum(padded)
    subprocess.run(
        [nasm, "-I", "Include/", "-f", "bin", f"-DKERNEL_BYTES={len(kernel)}",
         f"-DKERNEL_CHECKSUM={checksum}", f"-DHARD_DISK={int(hard_disk)}",
         "-o", str(output), "Boot/minix.asm"],
        check=True,
    )
    block = bytearray(output.read_bytes())
    if len(block) != BLOCK or block[SECTOR - 2:SECTOR] != b"\x55\xaa":
        raise ValueError("The MINIX boot block has an invalid size or signature.")
    struct.pack_into("<H", block, BLOCK - 2, -word_sum(block[SECTOR:]) & 0xFFFF)
    return block


def disk_address(lba, heads, track):
    cylinder, remainder = divmod(lba, heads * track)
    head, sector = divmod(remainder, track)
    return bytes((head, (sector + 1) | ((cylinder >> 2) & 0xC0), cylinder & 0xFF))


def write_hard_disk(path, temporary, nasm, volume):
    cylinders, heads, track = HARD_DISK_GEOMETRY
    start = heads * track
    sectors = len(volume) // SECTOR
    master = temporary / "mbr.bin"
    subprocess.run([nasm, "-I", "Include/", "-f", "bin", "-o", str(master), "Boot/mbr.asm"],
                   check=True)
    mbr = bytearray(master.read_bytes())
    if len(mbr) != SECTOR or mbr[-2:] != b"\x55\xaa":
        raise ValueError("The MBR has an invalid size or signature.")
    total = cylinders * heads * track
    if start + sectors > total:
        raise ValueError("The MINIX partition exceeds the disk geometry.")
    struct.pack_into("<B3sB3sII", mbr, 446, 0x80, disk_address(start, heads, track),
                     PARTITION_TYPE, disk_address(start + sectors - 1, heads, track), start, sectors)
    with path.open("wb") as image:
        image.write(mbr)
        image.seek(start * SECTOR)
        image.write(volume)
        image.truncate(total * SECTOR)


def chunks(data, length):
    for offset in range(0, len(data), length):
        yield data[offset:offset + length]


class Volume:
    def __init__(self, zones, inodes):
        self.zones = zones
        self.inodes = inodes
        self.zone_map_blocks = (zones + MAP_BITS - 1) // MAP_BITS
        self.zone_map = INODE_MAP + 1
        self.inode_table = self.zone_map + self.zone_map_blocks
        self.first_data = self.inode_table + (inodes * INODE_SIZE + BLOCK - 1) // BLOCK
        self.image = bytearray(zones * BLOCK)
        self.next_zone = self.first_data
        self.next_inode = 1
        struct.pack_into("<6HI2H", self.image, BLOCK, inodes, zones, 1, self.zone_map_blocks,
                         self.first_data, 0, MAX_FILE_SIZE, 0x138F, 1)

    def zone(self, data):
        number = self.next_zone
        if number == self.zones:
            raise ValueError("The root volume has no free data zones.")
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
        if self.next_inode > self.inodes:
            raise ValueError("The root volume has no free inodes.")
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
        offset = self.inode_table * BLOCK + (entry.number - 1) * INODE_SIZE
        struct.pack_into("<HHIIBB9H", self.image, offset, entry.mode, 0, len(data), 0, 0,
                         links, *self.data_zones(data))

    def bitmap(self, block, blocks, first_free, end):
        # Bit zero is reserved. Padding past the last valid bit is allocated.
        start = block * BLOCK
        self.image[start:start + blocks * BLOCK] = b"\xff" * (blocks * BLOCK)
        for bit in range(first_free, end):
            self.image[start + bit // 8] &= ~(1 << (bit % 8))

    def encode(self, root):
        self.number(root)
        self.write_entry(root, root.number)
        self.bitmap(INODE_MAP, 1, self.next_inode, self.inodes + 1)
        self.bitmap(self.zone_map, self.zone_map_blocks, self.next_zone - self.first_data + 1,
                    self.zones - self.first_data + 1)
        return self.image


def build(output, files, programs, kernel_path=None, nasm="nasm", hard_disk=False):
    if hard_disk and kernel_path is None:
        raise ValueError("A hard disk image requires a kernel.")
    zones, inodes = (HARD_DISK_ZONES, 1024) if hard_disk else (FLOPPY_ZONES, 256)
    root = Entry(children={name.encode("ascii"): Entry() for name in ROOT_DIRS})
    for entries, mode in ((files, 0o100644), (programs, 0o100755)):
        for source, path in entries:
            install_file(root, path, read_payload(Path(source), zones * BLOCK), mode)
    kernel = None
    if kernel_path is not None:
        kernel = read_payload(kernel_path, MAX_KERNEL_BYTES)
        if not kernel:
            raise ValueError("The kernel payload is empty.")
        install_file(root, "/boot/kernel", kernel, 0o100644)
    disk = Volume(zones, inodes).encode(root)
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as temporary:
        directory = Path(temporary)
        if kernel is not None:
            disk[:BLOCK] = boot_block(nasm, kernel, directory / "boot.bin", hard_disk)
        image = directory / "root.img"
        if hard_disk:
            write_hard_disk(image, directory, nasm, disk)
        else:
            image.write_bytes(disk)
        image.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--file", nargs=2, action="append", default=[], metavar=("SOURCE", "GUEST_PATH"),
                        help="install a readable and writable regular file")
    parser.add_argument("--program", nargs=2, action="append", default=[], metavar=("SOURCE", "GUEST_PATH"),
                        help="install a regular file with execute permission")
    parser.add_argument("--kernel", type=Path, help="install the kernel and assemble the BIOS boot block")
    parser.add_argument("--hard-disk", action="store_true", help="place the bootable volume in an MBR partition")
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        build(args.output, args.file, args.program, args.kernel, args.nasm, args.hard_disk)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
