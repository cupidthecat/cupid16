"""Compile a small, fixed-width bitmap font into a native C resource."""

import argparse
from pathlib import Path
import re


def load_font(source):
    lines = []
    for line_number, line in enumerate(source.read_text(encoding="ascii").splitlines(), 1):
        fields = line.partition("#")[0].split()
        if fields:
            lines.append((line_number, fields))
    if not lines:
        raise ValueError("missing font metrics")

    line_number, fields = lines[0]
    try:
        width, height, advance, line_advance, first, last, replace = map(int, fields)
    except ValueError as error:
        raise ValueError(f"line {line_number}: expected seven decimal metrics") from error
    if not (1 <= width <= 8 and 1 <= height <= 32 and width <= advance <= 255 and
            height <= line_advance <= 255 and 0 <= first <= replace <= last <= 255):
        raise ValueError(f"line {line_number}: metrics are outside the supported range")

    glyphs = {}
    for number, fields in lines[1:]:
        try:
            code = int(fields[0])
            rows = [int(value, 16) for value in fields[1:]]
        except ValueError as error:
            raise ValueError(f"line {number}: expected a decimal code and hexadecimal rows") from error
        if not first <= code <= last or code in glyphs:
            raise ValueError(f"line {number}: code is outside the range or already defined")
        if len(rows) != height or any(row < 0 or row >= 1 << width for row in rows):
            raise ValueError(f"line {number}: expected {height} rows of {width} bits")
        glyphs[code] = [row << (8 - width) for row in rows]

    missing = [str(code) for code in range(first, last + 1) if code not in glyphs]
    if missing:
        raise ValueError("missing codes " + ", ".join(missing))
    return (width, height, advance, line_advance, first, last, replace), glyphs


def compile_font(source, output, symbol):
    if not re.fullmatch(r"[A-Za-z_][A-Za-z_0-9]*", symbol):
        raise ValueError("symbol must be a C identifier")
    metrics, glyphs = load_font(source)
    data = symbol + "_rows"
    rows = ["    " + ", ".join(f"0x{value:02x}" for value in glyphs[code]) + ","
            for code in sorted(glyphs)]
    output.parent.mkdir(parents=True, exist_ok=True)
    compiled = (
        "/** @file\n"
        " * @brief Contains the compiled Cupid16 bitmap font.\n"
        " */\n"
        "#include <graphics.h>\n\n"
        f"static const uint8_t {data}[] = {{\n"
        + "\n".join(rows)
        + "\n};\n\nconst struct graphics_font " + symbol + " = {\n"
        f"    {data}, sizeof {data}, " + ", ".join(map(str, metrics)) + ",\n};\n"
    )
    with output.open("w", encoding="ascii", newline="\n") as handle:
        handle.write(compiled)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--symbol", default="graphics_default_font")
    args = parser.parse_args()
    try:
        compile_font(args.source, args.output, args.symbol)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
