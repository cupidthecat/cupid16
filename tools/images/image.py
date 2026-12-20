"""@file Build a deterministic IDE image with a cupid-fs partition."""
from pathlib import Path
from struct import pack, unpack_from
import sys

BUILD = Path("build")
SECTOR = 512
BLOCKS = 4096
START = 32
GUIDES = ("getting-started", "cupid-desk", "cupid-sh", "cupid-fs", "memory", "boot",
          "programming", "native")


def checksum(data):
    value = 0
    for b in data:
        value = (((value << 5) | (value >> 11)) + b) & 65535
    return value


class Volume:
    def __init__(self):
        self.raw = bytearray(BLOCKS * SECTOR)
        self.next_block = 12
        self.next_ino = 1
        self.put(0, pack("<8sHHH", b"CUPIDFS", 1, BLOCKS, 1))

    def put(self, block, data):
        assert len(data) <= SECTOR and block < BLOCKS
        pos = block * SECTOR
        self.raw[pos:pos + len(data)] = data

    def allocate(self, data):
        block = self.next_block
        self.put(block, data)
        self.next_block += 1
        return block

    def insert(self, item):
        ino = self.next_ino
        assert ino < 64
        self.next_ino += 1
        directory = isinstance(item, dict)
        if directory:
            assert len(item) <= 16
            data = bytearray()
            for name, child in item.items():
                assert 0 < len(name.encode()) < 30 and "/" not in name
                data += pack("<H30s", self.insert(child), name.encode())
            data = data.ljust(SECTOR, b"\0")
        else:
            data = item
        assert len(data) <= 264 * SECTOR
        blocks = [self.allocate(data[i:i+SECTOR]) for i in range(0, len(data), SECTOR)]
        indirect = 0
        if len(blocks) > 8:
            indirect = self.allocate(b"".join(pack("<H", n) for n in blocks[8:]))
        direct = (blocks + [0] * 8)[:8]
        pos = 3 * SECTOR + ino * 32
        self.raw[pos:pos + 32] = pack("<HHI8H2H4x", 2 if directory else 1, 1,
                                     len(data), *direct, indirect, checksum(data))
        return ino

    def finish(self):
        for n in range(self.next_block):
            self.raw[SECTOR + n // 8] |= 1 << (n % 8)
        return self.raw


def make_image(extra=None, kernel_name="kernel"):
    mbr, loader, kernel = [(BUILD / (name + ".bin")).read_bytes()
                           for name in ("mbr", "loader", kernel_name)]
    assert len(mbr) == SECTOR and mbr[-2:] == b"\x55\xaa"
    assert unpack_from("<II", mbr, 454) == (START, BLOCKS)
    assert 0 < len(loader) <= 15 * SECTOR and 0 < len(kernel) <= 0xe000
    home = {"Welcome.txt": b"Welcome to Cupid16. Type help for commands.\n"}
    home.update(extra or {})
    programs = {name: (BUILD / name).read_bytes()
                for name in ("wc.c16", "as.c16", "cat.c16", "grep.c16", "cal.c16")}
    sources = {name: (Path("apps/examples") / name).read_text().encode("ascii")
               for name in ("hello.asm", "build-hello.sh")}
    guides = {name + ".txt": Path("docs", "guest", name + ".txt").read_text().encode("ascii")
              for name in GUIDES}
    fs = Volume()
    fs.insert({"boot": {"kernel": kernel}, "etc": {"boot.conf": b"desk\n"},
               "home": {"me": home}, "bin": programs, "dev": {}, "lib": {"drivers": {}},
               "mnt": {"dos": {}}, "tmp": {},
               "usr": {"bin": {}, "src": sources, "share": {"doc": guides}},
               "var": {"log": {}, "draft": b"", "draft.info": b""}})
    image = bytearray(8 * 1024 * 1024)
    image[:SECTOR] = mbr
    image[SECTOR:SECTOR + len(loader)] = loader
    image[START*SECTOR:(START+BLOCKS)*SECTOR] = fs.finish()
    return image


if __name__ == "__main__":
    Path(sys.argv[1]).write_bytes(make_image())
