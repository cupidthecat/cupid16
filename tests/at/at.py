"""@file Test a disposable 80286 in 86Box 6 on an isolated X server."""

from contextlib import contextmanager
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "qemu"))
from boot import check_empty, contents, sector


def keys(*names):
    subprocess.run(["xdotool", "key", "--delay", "150", *names], check=True)


def wait_for(process, check, reason, timeout=45):
    until = time.monotonic() + timeout
    while time.monotonic() < until and process.poll() is None:
        if check():
            return
        time.sleep(.2)
    raise RuntimeError("86Box stopped or timed out waiting for " + reason)


def screen():
    from PIL import ImageGrab
    return ImageGrab.grab(xdisplay=os.environ["DISPLAY"])


def boot_menu():
    # The AMI BIOS highlights EXIT FOR BOOT on a board with fresh CMOS.
    # Look for the grey selection bar near the centre of the black screen.
    view = screen()
    for y in range(210, 300):
        if (view.getpixel((270, y)) == (0, 0, 0) and
                all(view.getpixel((x, y)) == (170, 170, 170) for x in range(284, 420, 5))):
            return True
    return False


def recovery_prompt():
    # In 80-column mode the two choices occupy 25 character cells on
    # the penultimate row. Allow for different toolbar heights.
    view = screen()
    for y in range(410, 470):
        row = [x for x in range(350) if view.getpixel((x, y)) == (170, 170, 170)]
        if (row and row[0] < 9 and 225 <= row[-1] < 234 and
                not any(90 <= x < 135 for x in row)):
            return True
    return False


def installed(disk, path, expected):
    # Wait for a cleared journal marker and matching data on two reads.
    try:
        raw = disk.read_bytes()
        return (not any(sector(raw, 2)) and contents(raw, path) == expected and
                disk.read_bytes() == raw)
    except (AssertionError, OSError):
        return False


@contextmanager
def machine(program, roms, folder, startup=boot_menu, select="Return"):
    args = [program, "-N", "-P", folder, "-R", roms, "-O", folder / "global.cfg"]
    with subprocess.Popen(args) as process:
        try:
            wait_for(process, startup, "boot screen", timeout=90)
            subprocess.run(["xdotool", "search", "--onlyvisible", "--name",
                            "86Box", "windowfocus"], check=True)
            keys(select)
            yield process
        except Exception:
            screen().save("build/at-failure.png")
            raise
        finally:
            # Cut power while the document is still open. The caller owns
            # this process and the VM has its own private IDE image.
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def exercise(program, roms, folder):
    disk = folder / "cupid16.img"
    shutil.copyfile("tools/86box/86box.cfg", folder / "86box.cfg")
    shutil.copyfile("build/cupid16.img", disk)
    original = contents(disk.read_bytes(), "home/me/Welcome.txt")
    with machine(program, roms, folder) as process:
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "Files")
        time.sleep(1)
        keys("F3")
        time.sleep(1)
        keys("x", "y", "Left")
        wait_for(process, lambda: installed(disk, "var/draft", b"xy" + original),
                 "first checkpoint")
        time.sleep(.6)
        screen().save("build/at-draft.png")
    raw = disk.read_bytes()
    assert contents(raw, "home/me/Welcome.txt") == original
    assert contents(raw, "var/draft.info")
    print("286 checkpoint committed. Original preserved.", flush=True)
    with machine(program, roms, folder) as process:
        wait_for(process, recovery_prompt, "recovery prompt")
        screen().save("build/at-prompt.png")
        keys("r")
        wait_for(process, lambda: screen().getpixel((12, 200)) == (0, 170, 170), "editor")
        time.sleep(1.5)
        screen().save("build/at-restored.png")
        keys("z", "ctrl+s")
        expected = b"xzy" + original
        wait_for(process, lambda: installed(disk, "home/me/Welcome.txt", expected),
                 "save after cold restart")
    raw = disk.read_bytes()
    assert contents(raw, "home/me/Welcome.txt") == expected
    check_empty(raw)
    print("286 cold restart, recovery, cursor and Ctrl-S passed")


if __name__ == "__main__":
    if len(sys.argv) == 3:
        with tempfile.TemporaryDirectory() as tmp:
            env = dict(os.environ, XDG_CONFIG_HOME=tmp, QT_QPA_PLATFORM="xcb",
                       ALSOFT_DRIVERS="null", QT_SCALE_FACTOR="1")
            subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24 -nolisten tcp",
                            sys.executable, __file__, *sys.argv[1:], tmp],
                           env=env, check=True)
    elif len(sys.argv) == 4 and "xvfb-run." in os.environ.get("XAUTHORITY", ""):
        exercise(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(sys.argv[3]))
    else:
        sys.exit("Usage: python3 tests/at/at.py /path/to/86Box /path/to/roms")
