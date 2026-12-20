"""@file Test streamed and conditional scripts on a 1 MiB AMI 286."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from at import installed, keys, machine, screen, wait_for
from at_native import command
from at_rescue import text_on_screen
from boot import cap_ram, make_image
from script import long_script


def exercise(program, roms, folder):
    raw = make_image({"long.sh": long_script(), "bad.sh": b"# bad syntax\necho ${value:-fallback}\n"})
    cap_ram(raw, 130)
    disk = folder / "cupid16.img"
    disk.write_bytes(raw)
    shutil.copyfile("tools/86box/86box.cfg", folder / "86box.cfg")
    with machine(program, roms, folder) as process:
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        keys("F2")
        wait_for(process, lambda: text_on_screen(folder, "return to Files"), "terminal")
        command("sh long.sh")
        wait_for(process, lambda: installed(disk, "home/me/counts", b"1 1 2\n"), "saved count")
        wait_for(process, lambda: installed(disk, "home/me/ready", b"done\n"), "conditional output")
        command("sh bad.sh")
        wait_for(process, lambda: text_on_screen(folder, "unsupported script syntax"), "diagnostic")
        command("status >result")
        wait_for(process, lambda: installed(disk, "home/me/result", b"2\n"), "saved status")
        command("mem")
        wait_for(process, lambda: text_on_screen(folder, "2048 bytes free, 2048 largest block",
                                                (0, 52, 748, 468)), "released heap")
        screen().save("build/at-script.png")
    assert installed(disk, "home/me/counts", b"1 1 2\n")
    assert installed(disk, "home/me/long.sh", long_script())
    print("286 streamed a CRLF script past 64 KiB, saved its counts and returned all 2 KiB.")


def build_fixture():
    return {"good.asm": b"xor ax, ax\nretf\n", "bad.asm": b"invalid\n",
            "build.sh": b"source=good.asm; output=./demo.c16\n"
                        b"as \"$source\" \"$output\" && \"$output\" && echo ran >trace\n"
                        b"as -f bad.asm \"${output}\" && echo wrong >trace || echo rejected >>trace\n"}


def build_cycle(program, roms, folder):
    folder.mkdir()
    disk = folder / "cupid16.img"
    disk.write_bytes(make_image(build_fixture()))
    shutil.copyfile("tools/86box/86box.cfg", folder / "86box.cfg")
    with machine(program, roms, folder) as process:
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        keys("F2")
        wait_for(process, lambda: text_on_screen(folder, "return to Files"), "terminal")
        command("sh build.sh")
        wait_for(process, lambda: installed(disk, "home/me/trace", b"ran\nrejected\n"), "build results")
        command("./demo.c16 && echo retained >>trace")
        wait_for(process, lambda: installed(disk, "home/me/trace", b"ran\nrejected\nretained\n"),
                 "original program")
        command("mem")
        wait_for(process, lambda: text_on_screen(folder, "523264 bytes free, 523264 largest block"),
                 "released heap")
        assert text_on_screen(folder, "639 KiB conventional")
        screen().save("build/at-script-build.png")
    print("286 built and ran the selected program and kept it after a rejected rebuild.")


if __name__ == "__main__":
    if len(sys.argv) == 3:
        with tempfile.TemporaryDirectory() as tmp:
            env = dict(os.environ, XDG_CONFIG_HOME=tmp, QT_QPA_PLATFORM="xcb",
                       ALSOFT_DRIVERS="null", QT_SCALE_FACTOR="1")
            subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24 -nolisten tcp",
                            sys.executable, __file__, *sys.argv[1:], tmp], env=env, check=True)
    elif len(sys.argv) == 4 and "xvfb-run." in os.environ.get("XAUTHORITY", ""):
        program, roms, folder = (Path(arg).resolve() for arg in sys.argv[1:])
        exercise(program, roms, folder)
        build_cycle(program, roms, folder / "normal")
    else:
        sys.exit("Usage: python3 tests/at/at_script.py /path/to/86Box /path/to/roms")
