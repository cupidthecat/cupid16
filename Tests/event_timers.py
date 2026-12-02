"""Run native timer clients with and without VGA ownership."""

import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from boot import PROMPT, boot, command, read_console, read_prompt, type_keys


def check(qemu, image, fixture):
    with boot(qemu, image, data_image=fixture) as (serial, monitor):
        read_prompt(serial)
        output = command(serial, "run /timers")
        assert b"Timer checks passed.\r\nExit 0\r\n" in output, output

        serial.sendall(b"run /timers display\r")
        read_console(serial, b"display timer\r\n")
        type_keys(monitor, "k")
        output = read_console(serial, PROMPT)
        assert b"Exit 0\r\n" in output, output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as work:
        fixture = Path(work) / "timers.img"
        subprocess.run([sys.executable, "Tools/build_minix.py", "--program", args.program,
                        "/timers", fixture], check=True)
        for image in args.images:
            check(args.qemu, image, fixture)
    print("Timer wraparound, ownership, RTC and display delivery passed.")


if __name__ == "__main__":
    main()
