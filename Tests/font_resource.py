"""Check deterministic glyph output and rejection of malformed resources."""

from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def main():
    with TemporaryDirectory() as temporary:
        work = Path(temporary)
        command = [sys.executable, "Tools/build_font.py"]
        source = Path("Resources/Fonts/console.glyphs")
        first, second = work / "first.c", work / "second.c"
        subprocess.run([*command, source, first], check=True)
        subprocess.run([*command, source, second], check=True)
        assert first.read_bytes() == second.read_bytes()

        custom = work / "menu.glyphs"
        metrics = "3 2 4 3 65 66 65\n"
        rows = ("65 04 07\n", "66 06 05\n")
        custom.write_text(metrics + "".join(rows), encoding="ascii")
        subprocess.run([*command, custom, second, "--symbol", "menu_font"], check=True)
        result = second.read_text(encoding="ascii")
        assert "0x80, 0xe0" in result and "0xc0, 0xa0" in result
        assert "const struct graphics_font menu_font" in result
        for malformed in (
            metrics + rows[0],
            metrics + rows[0] * 2,
            metrics + rows[0] + "66 08 05\n",
            "9 2 9 3 65 66 65\n" + "".join(rows),
        ):
            custom.write_text(malformed, encoding="ascii")
            rejected = subprocess.run([*command, custom, work / "broken.c"],
                                      capture_output=True)
            assert rejected.returncode and not (work / "broken.c").exists()
    print("Bitmap font compilation is reproducible and rejects invalid glyphs.")


if __name__ == "__main__":
    main()
