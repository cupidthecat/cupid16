"""Generate a MINIX V1 test floppy without the kernel's reader."""

import argparse
from pathlib import Path
import struct

BLOCK = 1024
ZONES = 1440
INODE_TABLE = 4
INODES = 64
FIRST_DATA = INODE_TABLE + INODES * 32 // BLOCK
LONG_NAME = "abcdefghijklmnopqrstuvwxyz1234"
WELCOME = b"Welcome to the Cupid16 data floppy.\n"
STREAM = b"".join(f"Line {index:02d} crosses the application read buffer.\n".encode("ascii")
                  for index in range(30))
SCRIPT = b"""# A native shell script
NAME='Cupid16 data'; export NAME
echo "$NAME" | cat | cat
false && echo skipped || echo "previous status: $?"
echo "script: $0"
cat < /etc/welcome
exit 7"""


def image(application=None, file_application=None, native_cat=None, libc_application=None,
          pipe_application=None, native_sh=None, write_application=None, native_ls=None,
          dir_application=None, native_mkdir=None, native_rmdir=None, link_probe=False):
    disk = bytearray(ZONES * BLOCK)
    struct.pack_into("<6HI2H", disk, BLOCK, INODES, ZONES, 1, 1, FIRST_DATA, 0,
                     (7 + 512 + 512 * 512) * BLOCK, 0x138F, 1)
    disk[2 * BLOCK:4 * BLOCK] = b"\xff" * (2 * BLOCK)
    for bit in range(1, INODES + 1):
        disk[2 * BLOCK + bit // 8] &= ~(1 << (bit % 8))
    for bit in range(1, ZONES - FIRST_DATA + 1):
        disk[3 * BLOCK + bit // 8] &= ~(1 << (bit % 8))

    def inode(number, mode, size, links, zones, uid=0, gid=0, modified=0):
        offset = INODE_TABLE * BLOCK + (number - 1) * 32
        struct.pack_into("<HHIIBB9H", disk, offset, mode, uid, size, modified, gid, links,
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

    # Fixed directory and sparse-file fixtures use zones below 202. The
    # welcome file occupies the last zone to exercise end-of-media reads.
    next_zone = 202

    def regular_file(number, mode, data):
        nonlocal next_zone
        count = (len(data) + BLOCK - 1) // BLOCK
        end = next_zone + count
        if count > 7 + 512 or end + (count > 7) > ZONES - 1:
            raise ValueError("Fixture files exceed the test volume")
        blocks = list(range(next_zone, end))
        next_zone = end
        pointers = blocks
        if count > 7:
            indirect = next_zone
            next_zone += 1
            zone(indirect, struct.pack(f"<{count - 7}H", *blocks[7:]))
            pointers = blocks[:7] + [indirect]
        inode(number, mode, len(data), 1, pointers)
        for index, block in enumerate(blocks):
            zone(block, data[index * BLOCK:(index + 1) * BLOCK])

    root = [(1, "."), (1, ".."), (2, "etc"), (4, LONG_NAME), (7, "full"), (12, "large")]
    if application is not None:
        version_one = bytearray(application)
        struct.pack_into("<I", version_one, 0, 0x04200301)
        struct.pack_into("<H", version_one, 6, 1)
        bad_entry = bytearray(application)
        struct.pack_into("<I", bad_entry, 20, struct.unpack_from("<I", application, 8)[0])
        extended = bytearray(application)
        extended[4] = 48
        oversized = bytearray(application)
        struct.pack_into("<I", oversized, 8, 0x10000)
        files = [("hello", application), ("hellov1", version_one), ("short", application[:-1]),
                 ("badentry", bad_entry), ("extended", extended), ("oversized", oversized)]
        for index, (name, contents) in enumerate(files):
            number = 14 + index
            regular_file(number, 0o100755, contents)
            root.append((number, name))
    if file_application is not None:
        regular_file(20, 0o100755, file_application)
        root.append((20, "fileio"))
    etc = [(2, "."), (1, ".."), (0, ""), (3, "welcome"), (5, "empty"), (6, "sparse"),
           (9, "edge"), (10, "single-edge"), (11, "wide")]
    binaries = [(21, "."), (1, "..")]
    if native_cat is not None:
        regular_file(22, 0o100755, native_cat)
        binaries.append((22, "cat"))
        regular_file(24, 0o100644, STREAM)
        etc.append((24, "stream"))
    if native_sh is not None:
        regular_file(29, 0o100755, native_sh)
        binaries.append((29, "sh"))
        regular_file(30, 0o100644, SCRIPT)
        etc.append((30, "demo"))
    if native_ls is not None:
        regular_file(32, 0o100755, native_ls)
        binaries.append((32, "ls"))
    if native_mkdir is not None:
        regular_file(40, 0o100755, native_mkdir)
        binaries.append((40, "mkdir"))
    if native_rmdir is not None:
        regular_file(41, 0o100755, native_rmdir)
        binaries.append((41, "rmdir"))
    has_bin = len(binaries) > 2
    if has_bin:
        directory(21, 67, 2, binaries)
        root.append((21, "bin"))
    if libc_application is not None:
        regular_file(23, 0o100755, libc_application)
        root.append((23, "libc-check"))
        legacy = bytearray(libc_application)
        struct.pack_into("<H", legacy, 6, 0)
        struct.pack_into("<H", legacy, 24, 8192)
        regular_file(25, 0o100755, legacy)
        root.append((25, "heap-legacy"))
        wide = bytearray(libc_application)
        struct.pack_into("<H", wide, 24, 0xFFF0)
        regular_file(26, 0o100755, wide)
        root.append((26, "heap-wide"))
        regular_file(27, 0o100755, libc_application[:-1])
        root.append((27, "exec-short"))
    if pipe_application is not None:
        regular_file(28, 0o100755, pipe_application)
        root.append((28, "pipe-check"))
    if write_application is not None:
        regular_file(31, 0o100755, write_application)
        root.append((31, "write-check"))
    if dir_application is not None:
        regular_file(33, 0o100755, dir_application)
        target = b"/etc/welcome"
        inode(42, 0o120777, len(target), 1, [197])
        zone(197, target)
        root.extend([(33, "dir-check"), (34, "deep"), (42, "welcome-link")])
        for depth in range(6):
            number = 34 + depth
            entries = [(number, "."), (number - 1 if depth else 1, "..")]
            if depth < 5:
                entries.append((number + 1, LONG_NAME))
            directory(number, 177 + depth, 2 + (depth < 5), entries)
    if link_probe:
        for number, name, target, entries in (
            (43, "etc-link", b"etc", root),
            (44, "parent-link", b"../etc-link/welcome", etc),
            (45, "link-loop", b"link-loop", root),
            (46, "absent-link", b"/missing", root),
        ):
            block = 198 + number - 43
            inode(number, 0o120777, len(target), 1, [block])
            zone(block, target + b"\0")
            entries.append((number, name))
    directory(1, FIRST_DATA, 5 + has_bin + (dir_application is not None), root)
    directory(2, 18, 2, etc)
    inode(3, 0o100644, len(WELCOME), 1, [1439], uid=0x32ab, gid=57, modified=0x65432100)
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
    inode(9, 0o100644, 7 * BLOCK - 4, 1, [0, 0, 0, 0, 0, 0, 39])
    zone(39, b"\0" * (BLOCK - 8) + b"edge")
    inode(10, 0o100644, double_position - 4, 1, [0] * 7 + [40])
    zone(40, b"\0" * (BLOCK - 2) + struct.pack("<H", 41))
    zone(41, b"\0" * (BLOCK - 8) + b"sing")
    inode(11, 0o100644, double_position + 512 * BLOCK - 4, 1, [0] * 8 + [42])
    zone(42, struct.pack("<H", 43))
    zone(43, b"\0" * (BLOCK - 2) + struct.pack("<H", 44))
    zone(44, b"\0" * (BLOCK - 8) + b"wide")

    large_entries = [(12, "."), (1, "..")] + [(13, f"file{i}") for i in range(222)]
    large = b"".join(struct.pack("<H30s", ino, name.encode("ascii")) for ino, name in large_entries)
    inode(12, 0o40755, len(large), 2, list(range(50, 57)))
    inode(13, 0o100644, 0, 222, [])
    for block in range(7):
        zone(50 + block, large[block * BLOCK:(block + 1) * BLOCK])
    return disk


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--app", type=Path)
    parser.add_argument("--file-app", type=Path)
    parser.add_argument("--cat", type=Path)
    parser.add_argument("--libc-app", type=Path)
    parser.add_argument("--pipe-app", type=Path)
    parser.add_argument("--sh", type=Path)
    parser.add_argument("--write-app", type=Path)
    parser.add_argument("--ls", type=Path)
    parser.add_argument("--dir-app", type=Path)
    parser.add_argument("--mkdir", type=Path)
    parser.add_argument("--rmdir", type=Path)
    parser.add_argument("--link-probe", action="store_true")
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    sources = (args.app, args.file_app, args.cat, args.libc_app, args.pipe_app, args.sh,
               args.write_app, args.ls, args.dir_app, args.mkdir, args.rmdir)
    args.output.write_bytes(image(*(path.read_bytes() if path is not None else None for path in sources),
                                  link_probe=args.link_probe))
