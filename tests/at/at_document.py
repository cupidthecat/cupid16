"""@file Measure the 286 heap while editing and copying a file over 64 KiB."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from at import installed, keys, machine, screen, wait_for
from at_rescue import text_on_screen
from boot import check_empty, contents, make_image


def exercise(program, roms, folder):
    original = b"0123456789\n" * 6100 + b"tail"
    disk = folder / "cupid16.img"
    disk.write_bytes(make_image({"story": original}))
    shutil.copyfile("tools/86box/86box.cfg", folder / "86box.cfg")
    with machine(program, roms, folder) as process:
        def expect(message):
            wait_for(process, lambda: text_on_screen(folder, message), message, timeout=90)

        def measure(stage, size):
            keys(*"mem", "Return")
            expect(f"{size} bytes free, {size} largest block")
            screen().save(f"build/at-{stage}.png")
            print(f"{stage} free and largest block both {size} bytes", flush=True)

        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        keys("F2")
        expect("return to Files")
        measure("before", 523264)
        keys(*"edit", "space", *"story", "Return")
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "editor")
        keys("ctrl+End", "x", "F2")
        expect("return to the document")
        assert installed(disk, "var/draft", original + b"x")
        measure("editing", 521216)
        keys("c", "p", "space", *"story", "space", *"backup", "Return")
        wait_for(process, lambda: installed(disk, "home/me/backup", original), "copy", timeout=90)
        keys(*"desk", "Return")
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "draft")
        keys("y", "ctrl+s")
        wait_for(process, lambda: installed(disk, "home/me/story", original + b"xy"), "save")
        keys("Escape")
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 0, 0), "terminal")
        measure("closed", 523264)
    raw = disk.read_bytes()
    assert contents(raw, "home/me/backup") == original
    assert contents(raw, "home/me/story") == original + b"xy"
    check_empty(raw)
    print("286 preserved the saved file and resumed editing beyond 64 KiB")


if __name__ == "__main__":
    if len(sys.argv) == 3:
        with tempfile.TemporaryDirectory() as tmp:
            env = dict(os.environ, XDG_CONFIG_HOME=tmp, QT_QPA_PLATFORM="xcb",
                       ALSOFT_DRIVERS="null", QT_SCALE_FACTOR="1")
            subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24 -nolisten tcp",
                            sys.executable, __file__, *sys.argv[1:], tmp], env=env, check=True)
    elif len(sys.argv) == 4 and "xvfb-run." in os.environ.get("XAUTHORITY", ""):
        exercise(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(sys.argv[3]))
    else:
        sys.exit("Usage: python3 tests/at/at_document.py /path/to/86Box /path/to/roms")
