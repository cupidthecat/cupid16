"""Import, edit and export bitmaps through the native editor and filter SDK."""

import argparse
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

from boot import HARD_DISK_GEOMETRY, boot, command, read_console, read_prompt
from desktop import BLUE, PROMPT, RED, WHITE, expect_labels, expect_pixels, press_key
from desktop_file_transfers import read_file
from document_store import disk_volume
from icon_editor import dialog, enter, position, status
from build_minix import BLOCK, DIRECT, INODE_MAP, PER_INDIRECT, build as minix


RGB = {
    0: (0, 0, 0), 1: (0, 0, 170), 2: (0, 170, 0), 4: (170, 0, 0),
    15: (255, 255, 255),
}
ROWS = ((4, 2, 1), (15, 1, 2), (2, 4, 15))
ORIGINAL = b"Existing export"
PASS = b"Document filter checks passed.\r\nExit 0\r\n"


def fixture(rows, bits, top_down):
    """Write external BMP test data independently of the native library."""
    h, w = len(rows), len(rows[0])
    colors = (15, 2, 4, 1) if bits in (4, 8) else (0, 15) if bits == 1 else ()
    table = b"".join(bytes((*RGB[i][::-1], 0)) for i in colors)
    raster = bytearray()
    for line in rows if top_down else reversed(rows):
        if colors:
            samples = [colors.index(i) for i in line]
            packed = 0
            for i in samples:
                packed = (packed << bits) | i
            unused = (-len(samples) * bits) % 8
            row = (packed << unused).to_bytes((len(samples) * bits + 7) // 8, "big")
        elif bits == 32:
            row = b"".join(bytes((*RGB[i][::-1], 0)) for i in line)
        else:
            row = b"".join(bytes(RGB[i][::-1]) for i in line)
        raster.extend(row + b"\0" * (-len(row) % 4))
    offset = 14 + 40 + len(table)
    dib = struct.pack("<IiiHHIIiiII", 40, w, -h if top_down else h, 1, bits, 0,
                      len(raster), 0, 0, len(colors), 0)
    return struct.pack("<2sIHHI", b"BM", offset + len(raster), 0, 0, offset) + dib + table + raster


def compressed_fixture():
    """Build a bottom-up RLE8 bitmap, a valid format outside the filter's scope."""
    data = fixture(ROWS, 8, False)
    offset = struct.unpack_from("<I", data, 10)[0]
    header = bytearray(data[:offset])
    indexes = {15: 0, 2: 1, 4: 2, 1: 3}
    raster = bytearray()
    for row in reversed(ROWS):
        for pixel in row:
            raster.extend((1, indexes[pixel]))
        raster.extend((0, 0))
    raster.extend((0, 1))
    struct.pack_into("<I", header, 2, offset + len(raster))
    struct.pack_into("<II", header, 30, 1, len(raster))
    return header + raster


def read_24bit(data):
    """Read each row of a standard 24-bit BMP without using the native code."""
    assert data[:2] == b"BM"
    size, reserved, offset, header = struct.unpack_from("<4I", data, 2)
    assert (size, reserved, offset, header) == (len(data), 0, 54, 40)
    w, h, planes, depth, compression, raster_size = struct.unpack_from("<iiHHII", data, 18)
    assert (planes, depth, compression) == (1, 24, 0)
    assert w > 0 and h > 0
    scanline = 4 * ((3 * w + 3) // 4)
    assert raster_size == len(data) - offset == h * scanline
    pixels = []
    for row in range(h - 1, -1, -1):
        start = offset + row * scanline
        rgb = [tuple(data[index:index + 3][::-1]) for index in range(start, start + w * 3, 3)]
        pixels.append(tuple(rgb))
    return tuple(pixels)


def choose(monitor, screen, direction):
    press_key(monitor, "f7" if direction == "Import" else "f8")
    dialog(monitor, screen, direction + " format")
    expect_labels(monitor, screen, {(158, 219): "Windows bitmap (BMP)"}, ink=WHITE, paper=BLUE)
    expect_pixels(monitor, screen, {(158, 239): WHITE, (308, 239): WHITE})
    press_key(monitor, "ret")
    dialog(monitor, screen, direction + " image")


def check_editor(args, work, image):
    with boot(args.qemu, image, system_writable=True,
              disk_geometry=HARD_DISK_GEOMETRY) as (serial, monitor):
        screen = work / "screen.ppm"
        read_console(serial, PROMPT)
        serial.sendall(b"iconedit\r")
        expect_labels(monitor, screen, {(280, 98): "16x16"}, paper=WHITE)

        for name, message in (("trunc.bmp", "Invalid or truncated image"),
                              ("packed.bmp", "Unsupported image format")):
            choose(monitor, screen, "Import")
            enter(monitor, screen, name)
            status(monitor, screen, message)
            expect_labels(monitor, screen, {(280, 98): "16x16"}, paper=WHITE)

        choose(monitor, screen, "Import")
        enter(monitor, screen, "source.dat")
        status(monitor, screen, "Imported image")
        expect_labels(monitor, screen, {(280, 98): "3x3"}, paper=WHITE)
        expect_pixels(monitor, screen, {(426, 158): RED, (427, 158): (0, 168, 0), (428, 158): BLUE})

        press_key(monitor, "bracket_right")
        expect_pixels(monitor, screen, {(405, 286): (87, 87, 255)})
        press_key(monitor, "spc")
        expect_pixels(monitor, screen, {(426, 158): BLUE})
        press_key(monitor, "right")
        position(monitor, screen, "Pixel 1,0")
        press_key(monitor, "m")
        expect_pixels(monitor, screen, {(453, 341): BLUE})
        press_key(monitor, "spc")
        expect_pixels(monitor, screen, {(427, 158): WHITE, (551, 158): BLUE})
        press_key(monitor, "p")
        position(monitor, screen, "Pixel 1,0  Hotspot 0,0")
        press_key(monitor, "h")
        expect_pixels(monitor, screen, {(530, 341): BLUE})
        press_key(monitor, "spc")
        position(monitor, screen, "Pixel 1,0  Hotspot 1,0")

        choose(monitor, screen, "Export")
        enter(monitor, screen, "export.bmp")
        status(monitor, screen, "Exported image")
        choose(monitor, screen, "Export")
        enter(monitor, screen, "export.bmp")
        dialog(monitor, screen, "Replace existing export?")
        press_key(monitor, "ret")
        expect_pixels(monitor, screen, {(142, 182): WHITE})
        status(monitor, screen, "Exported image")
        position(monitor, screen, "Pixel 1,0  Hotspot 1,0")
        choose(monitor, screen, "Export")
        enter(monitor, screen, "export.bmp")
        dialog(monitor, screen, "Replace existing export?")
        press_key(monitor, "esc")
        position(monitor, screen, "Pixel 1,0  Hotspot 1,0")
        press_key(monitor, "esc")
        dialog(monitor, screen, "Discard unsaved changes?")
        press_key(monitor, "ret")
        read_console(serial, PROMPT)

    raw = read_file(disk_volume(image, True), "/export.bmp")[2]
    result = read_24bit(raw)
    expected = ((1, 15, 1), *ROWS[1:])
    assert result == tuple(tuple(RGB[i] for i in row) for row in expected), result


def check_clean(image, hard_disk):
    raw = disk_volume(image, hard_disk)
    assert read_file(raw, "/home/keep.bmp")[2] == ORIGINAL
    home = read_file(raw, "/home")[2]
    assert [name.rstrip(b"\0") for inode, name in struct.iter_unpack("<H30s", home)
            if inode] == [b".", b"..", b"keep.bmp"]


def free_zones(image):
    data = image.read_bytes()
    _, zones, maps, _, first_data = struct.unpack_from("<5H", data, BLOCK)
    start = (INODE_MAP + maps) * BLOCK
    return sum(not (data[start + bit // 8] & (1 << (bit % 8)))
               for bit in range(1, zones - first_data + 1))


def allocation_cost(zones):
    tail = max(0, zones - DIRECT - PER_INDIRECT)
    return zones + (zones > DIRECT) + (1 + (tail + PER_INDIRECT - 1) // PER_INDIRECT if tail else 0)


def check_full(args, work, kernel, keep):
    image = work / "full.img"
    filler = work / "filler"
    filler.write_bytes(b"")
    files = [(keep, "/home/keep.bmp"), (filler, "/filler")]
    programs = [(args.program, "/filtercheck")]
    minix(image, files, programs, kernel, args.nasm)
    available = free_zones(image)
    payload = max(n for n in range(available) if allocation_cost(n) <= available - 2)
    filler.write_bytes(bytes(payload * BLOCK))
    minix(image, files, programs, kernel, args.nasm)
    assert free_zones(image) == 2
    with boot(args.qemu, image, system_writable=True) as (serial, _):
        read_prompt(serial)
        output = command(serial, "runw /filtercheck full")
        assert PASS in output, output
    check_clean(image, False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("--program", required=True, type=Path)
    parser.add_argument("kernels", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as location:
        work = Path(location)
        source = fixture(ROWS, 4, True)
        files = []
        inputs = {"source.dat": source, "trunc.bmp": source[:-1], "packed.bmp": compressed_fixture(),
                  "rgb.bmp": fixture(ROWS, 24, False), "index.bmp": fixture(ROWS, 8, False),
                  "rgba.bmp": fixture(ROWS, 32, True),
                  "mono.bmp": fixture(((0, 15, 0), (15, 0, 15)), 1, False)}
        for name, data in inputs.items():
            path = work / name
            path.write_bytes(data)
            files.append((path, "/" + name))
        keep = work / "keep.bmp"
        keep.write_bytes(ORIGINAL)
        editor_image = work / "edit.img"
        minix(editor_image, [*files, (Path("Installed/etc/boot.conf"), "/etc/boot.conf")],
              [(Path("out/apps/sh"), "/bin/sh"), (Path("out/apps/iconedit"), "/bin/iconedit")],
              args.kernels[0], args.nasm, hard_disk=True)
        check_editor(args, work, editor_image)
        for kernel in args.kernels:
            image = work / "native.img"
            minix(image, [*files, (keep, "/home/keep.bmp")], [(args.program, "/filtercheck")],
                  kernel, args.nasm, hard_disk=True)
            with boot(args.qemu, image, system_writable=True,
                      disk_geometry=HARD_DISK_GEOMETRY) as (serial, _):
                read_prompt(serial)
                output = command(serial, "runw /filtercheck")
                assert PASS in output, output
            check_clean(image, True)
        check_full(args, work, args.kernels[0], keep)
    print("Scoped document filters, edited BMP round trip, cancellation and full-media cleanup passed.")


if __name__ == "__main__":
    main()
