"""Validate editable sprites and encode sprite sources for resource bundles."""

import json
import re


KINDS = {"icon": 1, "pointer": 2}
HEADER_BYTES = 12
LIMIT = 32


def validate_geometry(kind, width, height, hot_x, hot_y):
    if not 1 <= width <= LIMIT or not 1 <= height <= LIMIT:
        raise ValueError("sprite dimensions must be between 1 and 32")
    if not 0 <= hot_x < width or not 0 <= hot_y < height:
        raise ValueError("hotspot lies outside the image")
    if kind == KINDS["icon"] and (hot_x or hot_y):
        raise ValueError("icons must have a zero hotspot")


def validate(kind, data):
    if (len(data) < HEADER_BYTES or data[:5] != b"C16I\x01"
            or data[5] != kind or any(data[10:12])):
        raise ValueError("invalid C16I header or resource type")
    width, height, hot_x, hot_y = data[6:10]
    validate_geometry(kind, width, height, hot_x, hot_y)
    count = width * height
    end_colors = HEADER_BYTES + (count + 1) // 2
    if len(data) != end_colors + (count + 7) // 8:
        raise ValueError("incorrect C16I payload length")
    if count % 2 and data[end_colors - 1] & 15:
        raise ValueError("nonzero unused palette bits")
    if count % 8 and data[-1] & (255 >> (count % 8)):
        raise ValueError("nonzero unused mask bits")
    return data


def encode(kind, source):
    if (not isinstance(source, dict) or not {"colors", "mask"} <= source.keys()
            or source.keys() - {"colors", "mask", "hotspot"}):
        raise ValueError("expected colors, mask and an optional hotspot")
    colors, mask = source["colors"], source["mask"]
    if (not isinstance(colors, list) or not colors
            or any(not isinstance(row, str) or not re.fullmatch("[0-9a-fA-F]+", row)
                   for row in colors)):
        raise ValueError("colors must contain rows of hexadecimal palette indices")
    width, height = len(colors[0]), len(colors)
    if (any(len(row) != width for row in colors) or not isinstance(mask, list)
            or len(mask) != height
            or any(not isinstance(row, str) or len(row) != width or not re.fullmatch("[.#]+", row)
                   for row in mask)):
        raise ValueError("the color and mask planes must have matching rectangular dimensions")
    hotspot = source.get("hotspot", [0, 0])
    if (not isinstance(hotspot, list) or len(hotspot) != 2
            or any(type(coordinate) is not int for coordinate in hotspot)):
        raise ValueError("hotspot must be a pair of integer coordinates")
    validate_geometry(kind, width, height, *hotspot)
    palette = "".join(colors)
    opacity = "".join(mask)
    if len(palette) % 2:
        palette += "0"
    opacity += "." * (-len(opacity) % 8)
    return (b"C16I" + bytes((1, kind, width, height, *hotspot, 0, 0)) + bytes.fromhex(palette)
            + bytes(int(opacity[i:i + 8].replace("#", "1").replace(".", "0"), 2)
                    for i in range(0, len(opacity), 8)))


def load_sprite(kind, path):
    """Encode JSON sources and validate C16I images before packing."""
    try:
        suffix = path.suffix.lower()
        if suffix == ".json":
            return encode(KINDS[kind], json.loads(path.read_text(encoding="utf-8")))
        data = path.read_bytes()
        if suffix == ".c16i" or data.startswith(b"C16I"):
            return validate(KINDS[kind], data)
        return data
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error
