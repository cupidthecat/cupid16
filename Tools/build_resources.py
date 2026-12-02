"""Build a deterministic Cupid16 resource bundle from a JSON manifest."""

import argparse
from pathlib import Path
import json
import struct
from tempfile import TemporaryDirectory
import zlib

from build_font import load_font
from build_sprite import load_sprite


TYPES = {
    "font": 1,
    "icon": 2,
    "pointer": 3,
    "string": 4,
    "bitmap": 5,
    "layout": 6,
}
HEADER = struct.Struct("<4sHH")
RECORD = struct.Struct("<HHIII")


def payload(kind, source):
    if kind == "font":
        metrics, glyphs = load_font(source)
        return bytes(metrics) + bytes(row for code in sorted(glyphs) for row in glyphs[code])
    if kind in ("icon", "pointer"):
        return load_sprite(kind, source)
    return source.read_bytes()


def build(manifest, output):
    document = json.loads(manifest.read_text(encoding="utf-8"))
    if not isinstance(document, dict) or set(document) != {"assets"}:
        raise ValueError("expected a manifest with an assets list")
    entries = document["assets"]
    if not isinstance(entries, list) or not 1 <= len(entries) <= 255:
        raise ValueError("a bundle needs between 1 and 255 assets")

    assets = {}
    for entry in entries:
        if not isinstance(entry, dict) or set(entry) != {"id", "type", "file"}:
            raise ValueError("each asset needs id, type and file")
        key, kind, path = entry["id"], entry["type"], entry["file"]
        if type(key) is not int or not 1 <= key <= 65535 or key in assets:
            raise ValueError(f"invalid or duplicate resource ID {key!r}")
        if not isinstance(kind, str) or kind not in TYPES:
            raise ValueError(f"unknown resource type {kind!r}")
        if not isinstance(path, str) or not path:
            raise ValueError(f"asset {key} needs a file path")
        data = payload(kind, manifest.parent / path)
        if not 1 <= len(data) <= 65535:
            raise ValueError(f"asset {key} must contain 1 to 65535 bytes")
        assets[key] = (TYPES[kind], data)

    offset = HEADER.size + RECORD.size * len(assets)
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as temp:
        temporary = Path(temp) / "bundle"
        with temporary.open("wb") as bundle:
            bundle.write(HEADER.pack(b"C16R", 1, len(assets)))
            for key, (kind, data) in sorted(assets.items()):
                bundle.write(RECORD.pack(key, kind, offset, len(data), zlib.crc32(data)))
                offset += len(data)
            for key in sorted(assets):
                bundle.write(assets[key][1])
        temporary.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        build(args.manifest, args.output)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
