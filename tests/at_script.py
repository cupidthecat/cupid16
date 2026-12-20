"""@file Run a script larger than 64 KiB with 2 KiB of heap on an AMI 286."""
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
    raw = make_image({"long.sh": long_script(), "bad.sh": b"# bad syntax\necho $value\n"})
    cap_ram(raw, 130)
    disk = folder / "cupid16.img"
    disk.write_bytes(raw)
    shutil.copyfile("tools/86box.cfg", folder / "86box.cfg")
    with machine(program, roms, folder) as process:
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        keys("F2")
        wait_for(process, lambda: text_on_screen(folder, "return to Files"), "terminal")
        command("sh long.sh")
        wait_for(process, lambda: installed(disk, "home/me/counts", b"1 1 2\n"), "saved count")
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
        sys.exit("Usage: python3 tests/at_script.py /path/to/86Box /path/to/roms")
