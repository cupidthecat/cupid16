"""@file Read the RTC and save a calendar on a 1 MiB AMI 286."""
from datetime import date
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from at import installed, keys, machine, screen, wait_for
from at_native import command
from at_rescue import text_on_screen
from boot import cap_ram, contents, make_image
from cal import month


def exercise(program, roms, folder):
    disk = folder / "cupid16.img"
    raw = make_image()
    cap_ram(raw, 130)
    disk.write_bytes(raw)
    shutil.copyfile("tools/86box/86box.cfg", folder / "86box.cfg")
    with machine(program, roms, folder) as process:
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        keys("F2")
        wait_for(process, lambda: text_on_screen(folder, "return to Files"), "terminal")
        command("cal 2 2100 >century")
        wait_for(process, lambda: installed(disk, "home/me/century", month(2100, 2)),
                 "February 2100")
        today = date.today()
        command("cal >current")
        wait_for(process, lambda: installed(disk, "home/me/current", month(today.year, today.month)),
                 "RTC calendar")
        command("mem")
        wait_for(process, lambda: text_on_screen(folder, "2048 bytes free"), "free memory")
        screen().save("build/at-cal.png")
    assert contents(disk.read_bytes(), "home/me/century") == month(2100, 2)
    print("AMI 286 RTC and Gregorian calendar passed with a 2 KiB heap")


if __name__ == "__main__":
    if len(sys.argv) == 3:
        with tempfile.TemporaryDirectory() as tmp:
            env = dict(os.environ, XDG_CONFIG_HOME=tmp, QT_QPA_PLATFORM="xcb",
                       ALSOFT_DRIVERS="null", QT_SCALE_FACTOR="1")
            subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24 -nolisten tcp",
                            sys.executable, __file__, *sys.argv[1:], tmp], env=env, check=True)
    elif len(sys.argv) == 4 and "xvfb-run." in os.environ.get("XAUTHORITY", ""):
        exercise(*(Path(arg).resolve() for arg in sys.argv[1:]))
    else:
        sys.exit("Usage: python3 tests/at/at_cal.py /path/to/86Box /path/to/roms")
