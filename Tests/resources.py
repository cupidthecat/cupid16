"""Verify reproducible bundles and run the resource cache on native images."""

import argparse
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

from boot import boot, command, read_prompt

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from build_font import load_font
from build_minix import build as minix
from build_resources import HEADER, RECORD, build


def write_bundle(directory, filename, entries):
    manifest = directory / f"{filename}.json"
    manifest.write_text(json.dumps({"assets": entries}), encoding="utf-8")
    output = directory / filename
    build(manifest, output)
    return output


def fixtures(work, program):
    font = Path("Resources/Fonts/console.glyphs")
    source = work / font.name
    source.write_bytes(font.read_bytes())
    pad = work / "pad.bin"
    pad.write_bytes(bytes(1024))
    entries = [{"id": 2, "type": "font", "file": source.name},
               {"id": 1, "type": "bitmap", "file": pad.name}]
    original = write_bundle(work, "assets", entries)
    second = write_bundle(work, "repeated", list(reversed(entries)))
    raw = original.read_bytes()
    assert raw == second.read_bytes()
    key, kind, start, size, _ = RECORD.unpack_from(raw, HEADER.size + RECORD.size)
    metrics, glyphs = load_font(font)
    assert (key, kind) == (2, 1)
    assert raw[start:start + size] == bytes(metrics) + bytes(
        row for code in sorted(glyphs) for row in glyphs[code]
    )

    badcrc = work / "badcrc"
    broken = bytearray(raw)
    broken[start] ^= 1
    badcrc.write_bytes(broken)
    badindex = work / "badindex"
    badindex.write_bytes(raw[:-1])

    large = []
    for key in range(10, 18):
        name = f"{key}.bin"
        (work / name).write_bytes(bytes([key]) * 65535)
        large.append({"id": key, "type": "bitmap", "file": name})
    pressure = write_bundle(work, "pressure", large)
    oversized = work / "oversized.bin"
    oversized.write_bytes(bytes(65536))
    for bad in (entries * 2, [{"id": 1, "type": "bitmap", "file": oversized.name}]):
        try:
            write_bundle(work, "bad", bad)
        except ValueError:
            pass
        else:
            raise AssertionError("invalid manifest was accepted")
    disk = work / "resources.img"
    minix(disk, [(path, f"/{path.name}") for path in (original, badcrc, badindex, pressure)],
          [(program, "/resapp")])
    return disk


def check(qemu, image, fixture):
    with boot(qemu, image, data_image=fixture) as (serial, _):
        read_prompt(serial)
        before = command(serial, "arena")
        output = command(serial, "run /resapp")
        assert b"Resource checks passed.\r\nExit 0\r\n" in output, output
        assert command(serial, "arena") == before
        output = command(serial, "run /resapp pressure")
        assert b"Exit 0\r\n" in output, output
        assert command(serial, "arena") == before


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("systems", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as directory:
        fixture = fixtures(Path(directory), args.program)
        for system in args.systems:
            check(args.qemu, system, fixture)
    print("Reproducible bundles, shared VGA fonts, compaction, reload and memory pressure passed.")


if __name__ == "__main__":
    main()
