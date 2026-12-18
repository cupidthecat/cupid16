"""@file Build the standalone 1.44 MiB rescue floppy."""
from pathlib import Path
from struct import pack_into
import sys

from image import SECTOR, checksum

boot = Path("build/rescue-boot.bin").read_bytes()
rescue = Path("build/rescue.bin").read_bytes()
kernel = Path("build/kernel.bin").read_bytes()
assert len(boot) == 512 and boot[-2:] == b"\x55\xaa"
assert 0 < len(rescue) <= 0xe000 and 0 < len(kernel) <= 0xe000
image = bytearray(1440 * 1024)
image[:512] = boot
pack_into("<HH", image, 506, len(rescue), checksum(rescue))
image[512:512 + len(rescue)] = rescue
# Cylinder 4 starts with the backup header and its format version. The
# flat kernel follows it, linked to start at offset zero in its segment.
backup = 4 * 2 * 18 * SECTOR
pack_into("<8sHHH", image, backup, b"C16KERN", len(kernel), checksum(kernel), 1)
image[backup + SECTOR:backup + SECTOR + len(kernel)] = kernel
Path(sys.argv[1]).write_bytes(image)
