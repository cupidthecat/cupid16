"""Assemble the boot sector and write a raw 1.44 MB floppy image."""

import argparse
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory

SECTOR_SIZE = 512
FLOPPY_SIZE = 1440 * 1024


def build(nasm, kernel, output):
    if not kernel:
        raise ValueError("The kernel payload is empty.")
    sectors = (len(kernel) + SECTOR_SIZE - 1) // SECTOR_SIZE
    if sectors >= FLOPPY_SIZE // SECTOR_SIZE:
        raise ValueError("The kernel payload is larger than the floppy.")
    payload = kernel.ljust(sectors * SECTOR_SIZE, b"\0")
    checksum = sum(word for (word,) in struct.iter_unpack("<H", payload)) & 0xFFFF

    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as temporary:
        boot = Path(temporary) / "boot.bin"
        subprocess.run(
            [
                nasm, "-I", "Include/", "-f", "bin", f"-DKERNEL_SECTORS={sectors}",
                f"-DKERNEL_CHECKSUM={checksum}", "-o", str(boot), "Boot/floppy.asm",
            ],
            check=True,
        )
        sector = boot.read_bytes()
        if len(sector) != SECTOR_SIZE or sector[-2:] != b"\x55\xAA":
            raise ValueError("The boot sector has an invalid size or signature.")
        image = Path(temporary) / "cupid16.img"
        image.write_bytes((sector + payload).ljust(FLOPPY_SIZE, b"\0"))
        image.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("kernel", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        build(args.nasm, args.kernel.read_bytes(), args.output)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
