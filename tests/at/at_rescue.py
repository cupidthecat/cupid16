"""@file Check rescue on a disposable 1 MiB 286 in 86Box 6."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from at import keys, machine, screen, wait_for
from boot import ROOT, SECTOR, contents, file_location, make_image


def text_on_screen(folder, text, viewport=None):
    image = folder / "screen.png"
    view = screen()
    if viewport:
        view = view.crop(viewport).convert("L")
    view.save(image)
    result = subprocess.run(["tesseract", str(image), "stdout", "--psm", "6"],
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=True)
    return text.lower() in result.stdout.decode(errors="replace").lower()


def exercise(program, roms, cmos, folder, repair):
    folder.mkdir()
    config = Path("tools/86box/86box.cfg").read_text()
    config += "fdd_01_fn = rescue.img\nfdd_01_writeprot = 1\nfdd_01_check_bpb = 0\n"
    (folder / "86box.cfg").write_text(config)
    (folder / "nvr").mkdir()
    shutil.copyfile(cmos, folder / "nvr/ami286.nvr")
    shutil.copyfile("build/rescue.img", folder / "rescue.img")
    disk = folder / "cupid16.img"
    damaged = make_image()
    if repair:
        damaged[ROOT + SECTOR + 2] ^= 1
    else:
        _, pos = file_location(damaged, "boot/kernel")
        damaged[pos] ^= 0xff
    disk.write_bytes(damaged)

    def xtide():
        return text_on_screen(folder, "XTIDE Universal BIOS")

    with machine(program, roms, folder, xtide, "a") as process:
        wait_for(process, lambda: text_on_screen(folder, "Hard disk mounted read-only"),
                 "rescue console", timeout=90)
        keys("f", "s", "c", "k", "Return")
        result = "bitmap mismatch" if repair else "Check failed"
        wait_for(process, lambda: text_on_screen(folder, result),
                 "filesystem check", timeout=45)
        assert disk.read_bytes() == damaged
        if repair:
            keys(*"repair", "Return")
            wait_for(process, lambda: text_on_screen(folder, "Bitmap rebuilt"),
                     "bitmap repair", timeout=45)
            screen().save("build/at-repair.png")
        else:
            screen().save("build/at-rescue.png")
            keys(*"restore", "Return")
            wait_for(process, lambda: text_on_screen(folder, "Kernel restored"),
                     "kernel restore", timeout=60)
            screen().save("build/at-restore.png")
    if repair:
        raw = disk.read_bytes()
        base = make_image()
        log = ROOT + 7 * SECTOR
        data = ROOT + 12 * SECTOR
        assert raw[:log] == base[:log] and raw[data:] == base[data:]
        print("286 rebuilt the bitmap. Files and inodes match the clean image.")
    else:
        raw = disk.read_bytes()
        assert contents(raw, "boot/kernel") == Path("build/kernel.bin").read_bytes()
        assert not any(raw[ROOT + 2 * SECTOR:ROOT + 3 * SECTOR])
        print("286 detected the damaged kernel and restored it from floppy.", flush=True)
        # Use fresh CMOS and boot the same IDE disk with the floppy ejected.
        restart = folder / "restart"
        restart.mkdir()
        shutil.copyfile("tools/86box/86box.cfg", restart / "86box.cfg")
        shutil.copyfile(disk, restart / "cupid16.img")
        with machine(program, roms, restart) as process:
            wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
            keys("F2")
            wait_for(process, lambda: text_on_screen(restart, "return to Files"), "terminal")
            keys(*"mem", "Return")
            wait_for(process, lambda: text_on_screen(restart, "523264 largest block"), "heap")
            screen().save("build/at-reboot.png")
        print("286 cold boot reached Files and the terminal.", flush=True)


if __name__ == "__main__":
    if len(sys.argv) == 4:
        with tempfile.TemporaryDirectory() as tmp:
            env = dict(os.environ, XDG_CONFIG_HOME=tmp, QT_QPA_PLATFORM="xcb",
                       ALSOFT_DRIVERS="null", QT_SCALE_FACTOR="1")
            subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24 -nolisten tcp",
                            sys.executable, __file__, *sys.argv[1:], tmp], env=env, check=True)
    elif len(sys.argv) == 5 and "xvfb-run." in os.environ.get("XAUTHORITY", ""):
        for mode in ("check", "repair"):
            exercise(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(),
                     Path(sys.argv[3]).resolve(), Path(sys.argv[4]) / mode, mode == "repair")
    else:
        sys.exit("Usage: python3 tests/at/at_rescue.py /path/to/86Box /path/to/roms /path/to/ami286.nvr")
