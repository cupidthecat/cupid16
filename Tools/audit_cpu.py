"""Check the machine code shipped in an 80286 build."""

import argparse
from pathlib import Path
import re
from shutil import which
from struct import Struct, unpack_from
import subprocess
from tempfile import TemporaryDirectory

from iced_x86 import CpuidFeature, Decoder, Register

from build_aout import AOUT_HEADER, AOUT_SPLIT_I_D, ELF_HEADER, PROGRAM_HEADER
from build_minix import word_sum

BASELINE = {CpuidFeature.INTEL8086, CpuidFeature.INTEL186, CpuidFeature.INTEL286,
            CpuidFeature.INTEL286_ONLY}
SECTION = Struct("<10I")
PREFIXES = {0x26, 0x2E, 0x36, 0x3E, 0xF0, 0xF2, 0xF3}
NEW_PREFIXES = {0x64, 0x65, 0x66, 0x67}


def check_code(label, code, address=0):
    if not code:
        raise ValueError(f"{label}: empty code range")
    count = 0
    for instruction in Decoder(16, code, ip=address):
        offset = instruction.ip - address
        raw = code[offset:offset + instruction.len]
        # Some old opcodes accept new prefixes and segment registers on a 386.
        opcode = next((byte for byte in raw if byte not in PREFIXES), None)
        if (instruction.is_invalid or opcode in NEW_PREFIXES
                or not set(instruction.cpuid_features()) <= BASELINE
                or any(instruction.op_register(i) in (Register.FS, Register.GS)
                       for i in range(instruction.op_count))):
            raise ValueError(f"{label} at 0x{instruction.ip:04x}: {raw.hex(' ')} ({instruction})"
                             " exceeds the 80286 baseline or has an invalid encoding")
        count += 1
    return count


def elf_code(label, elf, linked=None, allow_data=False):
    if len(elf) < ELF_HEADER.size:
        raise ValueError(f"{label}: truncated ELF header")
    ident, kind, machine, _, _, _, shoff, _, _, _, _, size, num, _ = ELF_HEADER.unpack_from(elf)
    if (ident[:7] != b"\x7fELF\x01\x01\x01" or kind != (1 if linked is None else 2)
            or machine != 3 or size != SECTION.size or shoff < ELF_HEADER.size
            or shoff + size * num > len(elf)):
        raise ValueError(f"{label}: expected an x86 ELF32 section table")
    count = 0
    for index in range(num):
        _, section_type, flags, address, offset, length, *_ = SECTION.unpack_from(elf, shoff + index * size)
        if not (flags & 4) or not length:
            continue
        if section_type != 1 or not (flags & 2) or offset + length > len(elf):
            raise ValueError(f"{label}: invalid executable section {index}")
        code = elf[offset:offset + length]
        if linked is not None and linked[address:address + length] != code:
            raise ValueError(f"{label}: executable section {index} differs from the flat kernel")
        count += check_code(f"{label} section {index}", code, address)
    if not count and not allow_data:
        raise ValueError(f"{label}: missing executable code")
    return count


def program_code(path):
    image = path.read_bytes()
    if len(image) < AOUT_HEADER.size:
        raise ValueError(f"{path}: missing a.out header")
    magic, header, _, _, size, data, _, entry, *_ = AOUT_HEADER.unpack_from(image)
    if (magic != AOUT_SPLIT_I_D or header != AOUT_HEADER.size or entry >= size
            or header + size + data != len(image)):
        raise ValueError(f"{path}: expected a packed native split-I/D image")
    return check_code(path, image[header:header + size])


def boot_code(nasm, work, source, defines, label, installed, origin, spans):
    mapping = work / "symbols.map"
    preinclude = work / "map.inc"
    preinclude.write_text("[map symbols symbols.map]\n", encoding="ascii")
    output = work / "loader.bin"
    subprocess.run([nasm, "-f", "bin", "-I", str(Path("Include").resolve()) + "/", "-p", str(preinclude),
                    *defines, "-o", str(output), str(Path("Boot", source + ".asm").resolve())],
                   cwd=work, check=True)
    symbols = {name: int(value, 16) - origin for value, name in re.findall(
        r"^\s*[0-9A-Fa-f]+\s+([0-9A-Fa-f]+)\s+(\S+)$", mapping.read_text(), re.MULTILINE)}
    assembled = output.read_bytes()
    total = 0
    for first, last in spans:
        begin = symbols[first] if first else 0
        end = symbols[last]
        if not 0 <= begin < end <= len(installed) or assembled[begin:end] != installed[begin:end]:
            raise ValueError(f"{label}: installed boot code differs from {source}.asm")
        total += check_code(label, installed[begin:end], origin + begin)
    return total


def check_kernel_segments(label, elf, flat):
    # Both segments use near offset zero at runtime. Their physical addresses
    # in the ELF describe where the loader finds the bytes in the packed image.
    header = ELF_HEADER.unpack_from(elf)
    offset, size, count = header[5], header[9], header[10]
    if size != PROGRAM_HEADER.size or count != 2 or offset + count * size > len(elf):
        raise ValueError(f"{label}: expected two kernel load segments")
    file_end = 0
    for i, expected_flags in enumerate((5, 6)):
        kind, start, address, packed, length, resident, flags, _ = PROGRAM_HEADER.unpack_from(
            elf, offset + i * size)
        if (kind != 1 or flags != expected_flags or address != 0 or not 0 < length <= resident
                or packed != ((file_end + 1) & ~1) or start + length > len(elf)
                or flat[packed:packed + length] != elf[start:start + length]):
            raise ValueError(f"{label}: invalid kernel segment {i} or packed bytes differ")
        file_end = packed + length
    if file_end != len(flat):
        raise ValueError(f"{label}: unexpected bytes after kernel data")


def kernel_build(nasm, directory, work):
    flat = (directory / "kernel.bin").read_bytes()
    kernel = directory / "kernel.elf"
    elf = kernel.read_bytes()
    count = elf_code(kernel, elf, flat)
    check_kernel_segments(kernel, elf, flat)
    checksum = word_sum(flat + bytes(len(flat) % 2))
    disk = directory / "cupid16.img"
    with disk.open("rb") as image:
        sector = image.read(512)
        if image.read(len(flat)) != flat:
            raise ValueError(f"{disk}: installed kernel differs from kernel.bin")
    count += boot_code(nasm, work, "floppy", [f"-DKERNEL_SECTORS={(len(flat)+511)//512}",
                       f"-DKERNEL_CHECKSUM={checksum}"], disk, sector, 0x7c00, [(None, "disk_error")])
    for hard, name in enumerate(("system.img", "hard-disk.img")):
        disk = directory / name
        with disk.open("rb") as image:
            if hard:
                sector = image.read(512)
                count += boot_code(nasm, work, "mbr", [], disk, sector, 0x600, [(None, "drive")])
                start, = unpack_from("<I", sector, 454)
                image.seek(start * 512)
            boot = image.read(1024)
        count += boot_code(nasm, work, "minix", [f"-DKERNEL_BYTES={len(flat)}",
                           f"-DKERNEL_CHECKSUM={checksum}", f"-DHARD_DISK={hard}"], disk, boot,
                           0x7c00, [(None, "drive"), ("second_stage", "second_stage_end")])
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nasm", required=True)
    parser.add_argument("--ar", required=True)
    parser.add_argument("--build", action="append", required=True, type=Path)
    parser.add_argument("--startup", required=True, type=Path)
    parser.add_argument("--library", required=True, type=Path)
    parser.add_argument("programs", nargs="+", type=Path)
    args = parser.parse_args()
    for name in ("nasm", "ar"):
        tool = getattr(args, name)
        executable = which(tool)
        if executable is None:
            parser.exit(1, f"Cannot find {tool}\n")
        setattr(args, name, str(Path(executable).resolve()))
    try:
        with TemporaryDirectory() as tmp:
            count = sum(kernel_build(args.nasm, build, Path(tmp)) for build in args.build)
        count += elf_code(args.startup, args.startup.read_bytes())
        members = subprocess.check_output([args.ar, "t", args.library], text=True).splitlines()
        if not members or len(members) != len(set(members)):
            raise ValueError(f"{args.library}: empty archive or duplicate member names")
        if any(not re.fullmatch(r"[\w.-]+\.o", name) for name in members):
            raise ValueError(f"{args.library}: expected object file names")
        with TemporaryDirectory() as tmp:
            subprocess.run([args.ar, "x", args.library.resolve()], cwd=tmp, check=True)
            for member in members:
                count += elf_code(f"{args.library}({member})", (Path(tmp) / member).read_bytes(),
                                  allow_data=True)
        count += sum(program_code(path) for path in args.programs)
    except (KeyError, OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")
    print(f"80286 audit passed for {len(args.build)} kernel builds, their BIOS loaders, "
          f"the SDK and {len(args.programs)} programs ({count} instructions).")


if __name__ == "__main__":
    main()
