"""Package the native console SDK from the current checkout."""

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile, ZipInfo


def build(output, headers):
    inputs = {
        "README.md": Path("SDK/README.md"),
        "VERSION": Path("SDK/VERSION"),
        "Doxyfile": Path("SDK/Doxyfile"),
        ".clang-format": Path(".clang-format"),
        "target.mk": Path("SDK/target.mk"),
        "examples/hello/hello.c": Path("SDK/examples/hello/hello.c"),
        "examples/hello/Makefile": Path("SDK/examples/hello/Makefile"),
        "examples/windows/windows.c": Path("SDK/examples/windows/windows.c"),
        "examples/windows/Makefile": Path("SDK/examples/windows/Makefile"),
        "examples/windows/window-color": Path("Installed/usr/share/apps/window-color"),
        "examples/windows/window-count": Path("Installed/usr/share/apps/window-count"),
        "examples/controls/controls.c": Path("SDK/examples/controls/controls.c"),
        "examples/controls/Makefile": Path("SDK/examples/controls/Makefile"),
        "examples/controls/strings.json": Path("SDK/examples/controls/strings.json"),
        "examples/controls/options.txt": Path("SDK/examples/controls/options.txt"),
        "examples/controls/window-widgets": Path("Installed/usr/share/apps/window-widgets"),
        "examples/resources/font.json": Path("SDK/examples/resources/font.json"),
        "examples/resources/icons.json": Path("SDK/examples/resources/icons.json"),
        "examples/resources/folder.json": Path("SDK/examples/resources/folder.json"),
        "examples/resources/pointer.json": Path("SDK/examples/resources/pointer.json"),
        "lib/app.ld": Path("Build/app.ld"),
        "lib/crt0.o": Path("out/sdk/crt0.o"),
        "lib/libc.a": Path("out/sdk/libc.a"),
        "tools/build_aout.py": Path("Tools/build_aout.py"),
        "tools/build_font.py": Path("Tools/build_font.py"),
        "tools/build_resources.py": Path("Tools/build_resources.py"),
        "tools/build_sprite.py": Path("Tools/build_sprite.py"),
        "tools/install-ia16.sh": Path("Tools/install-ia16.sh"),
        "fonts/console.glyphs": Path("Resources/Fonts/console.glyphs"),
    }
    for header in headers:
        inputs["include/" + header.relative_to("LibC/include").as_posix()] = header
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as tmp:
        archive = Path(tmp) / "sdk.zip"
        with ZipFile(archive, "w") as kit:
            for name, path in sorted(inputs.items()):
                entry = ZipInfo("cupid16-sdk/" + name)
                entry.create_system = 3
                entry.external_attr = 0o100644 << 16
                data = path.read_bytes()
                if path.suffix not in (".o", ".a"):
                    data = data.replace(b"\r\n", b"\n")
                kit.writestr(entry, data)
        archive.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("headers", nargs="+", type=Path)
    args = parser.parse_args()
    try:
        build(args.output, args.headers)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
