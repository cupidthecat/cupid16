"""Pack a linked 16-bit split code and data executable."""

import argparse
from pathlib import Path
from struct import Struct
from tempfile import TemporaryDirectory


ELF_HEADER = Struct("<16sHHIIIIIHHHHHH")
PROGRAM_HEADER = Struct("<8I")
AOUT_HEADER = Struct("<IBBHIIIIHHI")
AOUT_SPLIT_I_D = 0x04300301
PT_LOAD = 1
PT_GNU_STACK = 0x6474E551
CODE_FLAGS = 5
DATA_FLAGS = 6
DEFAULT_STACK_BYTES = 4096
DEFAULT_HEAP_BYTES = 4096
MAX_STARTUP_BYTES = 112
DATA_LIMIT = 0xFFF0


def split_image(elf, heap_bytes=DEFAULT_HEAP_BYTES):
    if len(elf) < ELF_HEADER.size:
        raise ValueError("ELF header is incomplete")
    ident, kind, machine, version, entry, phoff, _, _, ehsize, phsize, phcount, *_ = (
        ELF_HEADER.unpack_from(elf)
    )
    if (ident[:7] != b"\x7fELF\x01\x01\x01" or (kind, machine, version) != (2, 3, 1)
            or ehsize != ELF_HEADER.size or phsize != PROGRAM_HEADER.size
            or phoff < ehsize or phoff + phsize * phcount > len(elf)):
        raise ValueError("Expected a linked little-endian x86 ELF32 image")

    segments = {}
    for index in range(phcount):
        kind, offset, address, _, filesz, memsz, flags, _ = PROGRAM_HEADER.unpack_from(
            elf, phoff + index * phsize
        )
        if kind in (0, PT_GNU_STACK):
            continue
        if (kind != PT_LOAD or address != 0 or flags not in (CODE_FLAGS, DATA_FLAGS) or flags in segments
                or offset + filesz > len(elf) or filesz > memsz):
            raise ValueError("Expected one code segment and one data segment at offset zero")
        segments[flags] = elf[offset:offset + filesz], memsz

    if len(segments) != 2:
        raise ValueError("Both code and data are required")
    code, code_bytes = segments[CODE_FLAGS]
    data, data_bytes = segments[DATA_FLAGS]
    if not entry < code_bytes <= 0xFFFF or len(code) != code_bytes:
        raise ValueError("The entry point and code must fit in the code segment")
    if not 0 < heap_bytes < DATA_LIMIT:
        raise ValueError("The heap reservation must be between 1 and 65519 bytes")
    if data_bytes + DEFAULT_STACK_BYTES + heap_bytes + MAX_STARTUP_BYTES > DATA_LIMIT:
        raise ValueError("Data, BSS, heap, and stack exceed the data segment")
    return code, data, data_bytes - len(data), entry


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--heap-bytes", type=int, help="Override the default 4096-byte heap")
    args = parser.parse_args()
    try:
        heap = DEFAULT_HEAP_BYTES if args.heap_bytes is None else args.heap_bytes
        code, data, bss, entry = split_image(args.elf.read_bytes(), heap)
        header = AOUT_HEADER.pack(AOUT_SPLIT_I_D, AOUT_HEADER.size, 0, 1, len(code), len(data),
                                  bss, entry, args.heap_bytes or 0, 0, 0)
        with TemporaryDirectory(dir=args.output.parent) as temporary:
            image = Path(temporary) / "program.aout"
            image.write_bytes(header + code + data)
            image.replace(args.output)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
