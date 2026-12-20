"""@file Install and roll back a kernel on the 1 MiB AMI 286 in 86Box 6."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from at import keys, machine, screen, wait_for
from at_rescue import text_on_screen
from boot import contents, file_location, make_image, sector
from update import CURRENT, PREVIOUS, update_floppy


def prepare(folder, raw, floppy=None, cmos=None):
    folder.mkdir()
    config = Path("tools/86box/86box.cfg").read_text()
    if floppy:
        config += "fdd_01_fn = rescue.img\nfdd_01_writeprot = 1\nfdd_01_check_bpb = 0\n"
        shutil.copyfile(floppy, folder / "rescue.img")
        (folder / "nvr").mkdir()
        shutil.copyfile(cmos, folder / "nvr/ami286.nvr")
    (folder / "86box.cfg").write_text(config)
    disk = folder / "cupid16.img"
    disk.write_bytes(raw)
    return disk


def change_kernel(program, roms, cmos, folder, raw, floppy, command, message):
    disk = prepare(folder, raw, floppy, cmos)
    with machine(program, roms, folder, lambda: text_on_screen(folder, "XTIDE Universal BIOS"),
                 "a") as process:
        wait_for(process, lambda: text_on_screen(folder, "Hard disk mounted read-only"),
                 "rescue console", timeout=90)
        keys(*command, "Return")
        wait_for(process, lambda: text_on_screen(folder, message), command, timeout=65)
        screen().save(f"build/at-kernel-{command}.png")
    raw = disk.read_bytes()
    assert not any(sector(raw, 2))
    return raw


def check_boot(program, roms, folder, raw, expected, alt=False):
    disk = prepare(folder, raw)
    with machine(program, roms, folder) as process:
        if alt:
            subprocess.run(["xdotool", "keydown", "Alt_L"], check=True)
        try:
            wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        finally:
            if alt:
                subprocess.run(["xdotool", "keyup", "Alt_L"], check=True)
        keys("F2")
        wait_for(process, lambda: text_on_screen(folder, "return to " + expected), "kernel build")
        keys(*"mem", "Return")
        wait_for(process, lambda: text_on_screen(folder, "523264 largest block"), "heap")
        assert text_on_screen(folder, "639 KiB conventional")
        screen().save(f"build/at-kernel-{folder.name}.png")
    assert disk.read_bytes() == raw


def exercise(program, roms, cmos, folder):
    floppy = folder / "update.img"
    original, newer = update_floppy(floppy)
    base = make_image()
    installed = change_kernel(program, roms, cmos, folder / "install", base, floppy,
                              "install", "Kernel installed")
    assert contents(installed, CURRENT) == newer
    assert contents(installed, PREVIOUS) == original
    check_boot(program, roms, folder / "updated", installed, "Tests")
    print("286 installed and cold booted the updated kernel.", flush=True)

    check_boot(program, roms, folder / "alt", installed, "Files", alt=True)
    print("286 held Alt to boot the previous kernel on an unchanged disk.", flush=True)

    damaged = bytearray(installed)
    _, pos = file_location(damaged, CURRENT)
    damaged[pos] ^= 1
    check_boot(program, roms, folder / "fallback", damaged, "Files")
    rolled_back = change_kernel(program, roms, cmos, folder / "rollback", damaged, floppy,
                                "rollback", "Rolled back kernel")
    assert contents(rolled_back, CURRENT) == original
    assert contents(rolled_back, PREVIOUS) == b""
    assert contents(rolled_back, "home/me/Welcome.txt") == contents(base, "home/me/Welcome.txt")
    check_boot(program, roms, folder / "restored", rolled_back, "Files")
    print("286 detected bad kernel data, booted the previous copy and rolled back permanently.")


if __name__ == "__main__":
    if len(sys.argv) == 4:
        with tempfile.TemporaryDirectory() as tmp:
            env = dict(os.environ, XDG_CONFIG_HOME=tmp, QT_QPA_PLATFORM="xcb",
                       ALSOFT_DRIVERS="null", QT_SCALE_FACTOR="1")
            subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24 -nolisten tcp",
                            sys.executable, __file__, *sys.argv[1:], tmp], env=env, check=True)
    elif len(sys.argv) == 5 and "xvfb-run." in os.environ.get("XAUTHORITY", ""):
        exercise(*(Path(arg).resolve() for arg in sys.argv[1:]))
    else:
        sys.exit("Usage: python3 tests/at/at_update.py /path/to/86Box /path/to/roms /path/to/ami286.nvr")
