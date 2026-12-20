"""@file Check pipe data, timer dispatch and Ctrl-C on a 1 MiB AMI 286."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

from at import installed, keys, machine, screen, wait_for
from at_native import command
from at_rescue import text_on_screen
from boot import cap_ram, make_image
from grep import input_text, match
from pipe import probe


def exercise(program, roms, folder, low):
    folder.mkdir()
    disk = folder / "cupid16.img"
    story = bytes(range(256)) * 300 + b"end"
    raw = make_image({"story": story, "p": probe(folder), "note": b"original\n",
                      "filter": input_text(), "overflow": b"aab\n" + b"a" * 4097})
    if low:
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
        if low:
            command("cat story | wc >note")
            expect("free bytes for this program")
            command("mem")
            # Exclude the Qt toolbar and status icons from digit recognition.
            wait_for(process, lambda: text_on_screen(folder,
                     "2048 bytes free, 2048 largest block", (0, 52, 748, 468)),
                     "2 KiB free in one block")
            assert disk.read_bytes() == raw
            command("echo a | wc >small")
            saved("small", b"1 1 2\n")
            print("286 refused a second allocation and ran a single wc with 2 KiB.", flush=True)
        else:
            command("cat <story | cat | cat | cat >copy")
            saved("copy", story)
            command("cat copy | wc >counts")
            saved("counts", b"300 601 76803\n")
            command("cat counts | ./p | cat >short")
            saved("short", b"300 601 76803\n")
            command("cat filter | grep -F aab >hits")
            saved("hits", match("aab", input_text()))
            command("grep -F aab <overflow >note")
            command("status >grep-status")
            saved("grep-status", b"2\n")
            saved("note", b"original\n")
            command("./p spin | ./p ready >note")
            expect("Second task awake")
            keys("ctrl+c")
            command("status >result")
            saved("result", b"130\n")
            command("cat | wc >>note")
            keys("x", "ctrl+c")
            command("mem")
            expect("523264 bytes free, 523264 largest block")
            expect("639 KiB conventional")
            command("fsck")
            expect("cupid-fs clean")
            saved("note", b"original\n")
            print("286 copied 76,803 bytes, ran a peer during a spin loop and handled Ctrl-C.",
                  flush=True)
            print("286 grep matched GNU output and kept the previous file after a long line.",
                  flush=True)
        screen().save(f"build/at-pipe-{folder.name}.png")


if __name__ == "__main__":
    if len(sys.argv) == 3:
        with tempfile.TemporaryDirectory() as tmp:
            env = dict(os.environ, XDG_CONFIG_HOME=tmp, QT_QPA_PLATFORM="xcb",
                       ALSOFT_DRIVERS="null", QT_SCALE_FACTOR="1")
            subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24 -nolisten tcp",
                            sys.executable, __file__, *sys.argv[1:], tmp], env=env, check=True)
    elif len(sys.argv) == 4 and "xvfb-run." in os.environ.get("XAUTHORITY", ""):
        for small in (False, True):
            exercise(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(),
                     Path(sys.argv[3]) / ("small" if small else "normal"), small)
    else:
        sys.exit("Usage: python3 tests/at/at_pipe.py /path/to/86Box /path/to/roms")
