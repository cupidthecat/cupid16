"""@file Assemble a program, run it in the shell and cold boot it in Files on a 286."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import time

from PIL import ImageChops

from at import installed, keys, machine, screen, wait_for
from at_rescue import text_on_screen
from boot import cap_ram, contents, make_image


def command(line):
    key = {" ": "space", "/": "slash", ".": "period", "-": "minus",
           "<": "shift+comma", ">": "shift+period", "|": "shift+backslash",
           "&": "shift+7", ";": "semicolon"}
    keys(*(key.get(c, c) for c in line), "Return")


def pointer(process):
    # Keep the 86Box toolbar out of the comparison. The guest arrow is
    # the only shape that should change when the captured mouse moves.
    viewport = (0, 85, 640, 500)
    time.sleep(.6)
    clean = screen().crop(viewport)
    subprocess.run(["xdotool", "mousemove", "320", "290", "click", "1"], check=True)
    time.sleep(.3)
    for x, y in ((6, -110), (15, 0), (0, 10)):
        subprocess.run(["xdotool", "mousemove_relative", "--", str(x), str(y)], check=True)
        time.sleep(.3)

    def arrow():
        delta = ImageChops.difference(clean, screen().crop(viewport)).getbbox()
        # 86Box scales the 13x20 guest arrow when correcting the VGA aspect.
        return delta and 0 < delta[2] - delta[0] <= 15 and 0 < delta[3] - delta[1] <= 22

    wait_for(process, arrow, "serial mouse arrow")
    screen().save("build/at-mouse.png")
    subprocess.run(["xdotool", "click", "2"], check=True)


def limits(program, roms, folder, recovery):
    folder.mkdir()
    shutil.copyfile("tools/86box/86box.cfg", folder / "86box.cfg")
    disk = folder / "cupid16.img"
    raw = bytearray(Path("build/cupid16.img").read_bytes())
    if not recovery:
        # Installed RAM stays at 1 MiB. Leave just 2 KiB above the kernel.
        cap_ram(raw, 130)
    disk.write_bytes(raw)
    with machine(program, roms, folder) as process:
        def expect(message):
            wait_for(process, lambda: text_on_screen(folder, message), message, timeout=60)

        if recovery:
            subprocess.run(["xdotool", "keydown", "Shift_L"], check=True)
            try:
                expect("read-only")
            finally:
                subprocess.run(["xdotool", "keyup", "Shift_L"], check=True)
            command("wc /usr/src/hello.asm")
            expect("disabled in recovery")
        else:
            wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
            keys("F2")
            expect("return to Files")
            command("as")
            expect("free bytes for this program")
            command("wc /usr/src/hello.asm")
            source = contents(raw, "usr/src/hello.asm")
            expect("%d %d %d" % (source.count(b"\n"), len(source.split()), len(source)))
        screen().save(f"build/at-native-{folder.name}.png")
    assert disk.read_bytes() == raw


def redirected(program, roms, folder):
    folder.mkdir()
    disk = folder / "cupid16.img"
    story = bytes(range(256)) * 300 + b"end"
    raw = make_image({"story": story, "note": b"old\n"})
    cap_ram(raw, 130)
    disk.write_bytes(raw)
    shutil.copyfile("tools/86box/86box.cfg", folder / "86box.cfg")
    with machine(program, roms, folder) as process:
        def expect(message):
            wait_for(process, lambda: text_on_screen(folder, message), message, timeout=60)

        def saved(name, data):
            wait_for(process, lambda: installed(disk, "home/me/" + name, data), name, timeout=90)

        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        keys("F2")
        expect("return to Files")
        command("cat <story >copy")
        saved("copy", story)
        command("wc <copy >note")
        counts = b"300 601 76803\n"
        saved("note", counts)
        command("echo done >>note")
        saved("note", counts + b"done\n")
        command("wc missing >note")
        expect("Cannot read file")
        command("mem")
        expect("2048 bytes free")
        expect("largest block")
        command("fsck")
        expect("cupid-fs clean")
        screen().save("build/at-redirection.png")
    assert installed(disk, "home/me/note", counts + b"done\n")
    assert installed(disk, "home/me/copy", story)
    print("286 streamed 76,803 binary bytes, counted, appended and kept a failed command's target.")


def exercise(program, roms, folder):
    disk = folder / "cupid16.img"
    disk.write_bytes(make_image({"story": b"one two\n" * 9173}))
    shutil.copyfile("tools/86box/86box.cfg", folder / "86box.cfg")
    with machine(program, roms, folder) as process:
        def expect(message):
            wait_for(process, lambda: text_on_screen(folder, message), message, timeout=60)

        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        pointer(process)
        keys("F2")
        expect("return to Files")
        command("help programming")
        expect("Write a program")
        keys("Page_Down")
        expect("write service")
        keys("Page_Up")
        expect("Write a program")
        expect("Return to shell")
        screen().save("build/at-native-help.png")
        keys("Escape")
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 0, 0), "terminal")
        command("wc story")
        expect("9173 18346 73384")
        command("wc <story >/tmp/counts")
        wait_for(process, lambda: installed(disk, "tmp/counts", b"9173 18346 73384\n"),
                 "saved word counts")
        command("as /usr/src/hello.asm hello.c16")
        expect("Created hello")
        command("as -f /usr/src/hello.asm hello.c16")
        expect("Updated hello")
        raw = disk.read_bytes()
        app = contents(raw, "home/me/hello.c16")
        assert app.startswith(b"C16X") and installed(disk, "home/me/hello.c16", app)
        command("./hello.c16")
        expect("Hello, Cupid")
        command("mem")
        expect("523264 bytes free, 523264 largest block")
        assert text_on_screen(folder, "639 KiB conventional")
        screen().save("build/at-native.png")
        print("286 counted 73384 bytes, built and ran hello.c16 and returned all memory.", flush=True)
    # Use fresh CMOS for the second boot so both runs use the same BIOS menu.
    second = folder / "cold"
    second.mkdir()
    shutil.copyfile(disk, second / disk.name)
    shutil.copyfile("tools/86box/86box.cfg", second / "86box.cfg")
    with machine(program, roms, second) as process:
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        keys("Down", "Down", "Return")
        wait_for(process, lambda: text_on_screen(second, "Exit status 7"), "program return")
        assert text_on_screen(second, "Hello, Cupid")
        screen().save("build/at-native-files.png")
        keys("Return")
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files restored")
        keys("F2")
        wait_for(process, lambda: text_on_screen(second, "return to Files"), "terminal")
    assert (second / disk.name).read_bytes() == raw
    print("286 cold launch from Files, exit status 7 and return to the terminal passed.")
    limits(program, roms, folder / "shift", True)
    limits(program, roms, folder / "small", False)
    print("286 refused launch in recovery and ran wc after a failed allocation on a 2 KiB heap.")
    redirected(program, roms, folder / "redirect")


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
        sys.exit("Usage: python3 tests/at/at_native.py /path/to/86Box /path/to/roms")
