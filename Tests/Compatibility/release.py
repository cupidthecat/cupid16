"""Run unchanged ELKS v0.9.2 executables on Cupid16 diagnostic images."""

import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

TESTS = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(TESTS), str(TESTS.parent / "Tools")]
import boot
import build_minix

SOURCE_SHA256 = "36e7cb1e6d8619a766ffadaf840a917ebf6e6237ae124ff2ac4b949580701e04"
PROGRAMS = ("basename", "cat", "date", "dirname", "echo", "kill", "ls", "printenv",
            "sh", "sync", "touch")
SEED = b"original contents\n"
SCRIPT = (b"CUPID=compat\nexport CUPID\n/bin/printenv CUPID\n/bin/echo pipeline | /bin/cat\n"
          b"/bin/echo saved > /tmp/fromsh\nexit 17\n")
LONG_NAME = "abcdefghijklmno0123456789"


def contents(disk, number):
    inode = boot.system_inode(disk, number)
    size = struct.unpack_from("<I", disk, inode + 4)[0]
    if size > (7 + 512) * 1024:
        raise ValueError("Fixture exceeds the direct and single-indirect zone range.")
    data = bytearray()
    for pointer in boot.system_pointers(disk, inode):
        zone = struct.unpack_from("<H", disk, pointer)[0]
        data.extend(disk[zone * 1024:(zone + 1) * 1024] if zone else bytes(1024))
    return bytes(data[:size])


def entries(disk, number, record):
    return {name.rstrip(b"\0"): ino for ino, name in struct.iter_unpack(record, contents(disk, number))
            if ino}


def prepare(source, work, nasm):
    disk = source.read_bytes()
    if hashlib.sha256(disk).hexdigest() != SOURCE_SHA256:
        raise ValueError("Expected the fd1440-minix.img asset from ELKS v0.9.2.")
    bindir = entries(disk, 1, "<H14s")[b"bin"]
    binaries = entries(disk, bindir, "<H14s")
    programs, identities = [], {}
    for name in PROGRAMS:
        original = contents(disk, binaries[name.encode()])
        path = work / name
        path.write_bytes(original)
        programs.append((path, "/bin/" + name))
        identities[name] = {"sha256": hashlib.sha256(original).hexdigest(),
                            "header_bytes": original[4]}
    seed, script = work / "seed", work / "check"
    seed.write_bytes(SEED)
    script.write_bytes(SCRIPT)
    for guest, asm in (("/probes/startup", "app.asm"), ("/probes/far", "far_text.asm"),
                       ("/bin/near-rel", "near_reloc.asm")):
        probe = work / Path(guest).name
        subprocess.run([nasm, "-f", "bin", "-o", probe, TESTS / asm], check=True)
        programs.append((probe, guest))
    programs.append((seed, "/bin/bad-rel"))
    volume = work / "programs.img"
    build_minix.build(volume, [(seed, "/var/state"), (seed, "/names/" + LONG_NAME),
                               (script, "/etc/check")], programs)
    return volume, identities


def check_result(command, actual, expected, status):
    prefix = command.encode() + b"\r\n"
    suffix = f"Exit {status}\r\n".encode() + boot.PROMPT
    if not actual.startswith(prefix) or not actual.endswith(suffix):
        raise AssertionError(f"{command}: unexpected monitor response {actual!r}")
    output = actual[len(prefix):-len(suffix)].decode("ascii").replace("\r\n", "\n")
    if not re.fullmatch(expected, output):
        raise AssertionError(f"{command}: expected {expected!r}, received {output!r}")
    return {"command": command, "output": output, "exit": status}


def read_clock(serial, results):
    command = "run /bin/date"
    row = check_result(command, boot.command(serial, command), r"Tue Feb 29 \d\d:\d\d:\d\d 2000\n", 0)
    results.append(row)
    hour, minute, second = map(int, row["output"].split()[3].split(":"))
    return int(datetime(2000, 2, 29, hour, minute, second, tzinfo=timezone.utc).timestamp())


def verify_files(volume, earliest, latest):
    disk = volume.read_bytes()
    root = entries(disk, 1, "<H30s")
    saved = {}
    for parent, name, expected in ((b"var", b"state", SEED), (b"tmp", b"saved", b""),
                                   (b"tmp", b"fromsh", b"saved\n")):
        number = entries(disk, root[parent], "<H30s")[name]
        inode = boot.system_inode(disk, number)
        mode, _, size, stamp = struct.unpack_from("<HHII", disk, inode)
        if (mode & 0o170000 != 0o100000 or contents(disk, number) != expected or
                size != len(expected) or not earliest <= stamp <= latest):
            raise AssertionError(f"Unexpected saved inode for {name!r}: {mode:o}, {size}, {stamp}")
        saved["/" + (parent + b"/" + name).decode()] = {"bytes": size, "mtime": stamp}
    return saved


def run_profile(qemu, image, base, work):
    volume = work / "session.img"
    volume.write_bytes(base.read_bytes())
    results = []
    cases = (
        ("run /bin/sync", "", 0),
        ("run /bin/sh -c :", "", 0),
        ("run /bin/echo hello Cupid16", "hello Cupid16\n", 0),
        ("run /bin/basename /var/state", "state\n", 0),
        ("run /bin/dirname /var/state", "/var\n", 0),
        ("run /bin/ls /var", "state  \n", 0),
        ("run /bin/ls /names", LONG_NAME + r" *\n", 0),
        ("run /bin/cat /missing", "/missing: Error 2\n", 1),
        ("run /bin/printenv CUPID", "", 0),
        ("runw /bin/sh /etc/check", "compat\npipeline\n", 17),
        ("run /bin/kill 30000", "30000: Error 38\n", 0),
        ("runw /bin/touch /var/state /tmp/saved", "", 0),
    )
    with boot.boot(qemu, image, volume, data_writable=True) as (serial, _):
        boot.read_prompt(serial)
        arena = boot.command(serial, "arena")
        probes = []
        for command, expected, status in (("run /probes/startup Cupid16", "Hello, Cupid16\n", 37),
                                          ("run /probes/far", "", 42)):
            probes.append(check_result(command, boot.command(serial, command), expected, status))
        command = "run /bin/bad-rel"
        reason = "Invalid or unsupported a.out image."
        actual = boot.command(serial, command)
        if actual != f"{command}\r\n{reason}\r\n".encode() + boot.PROMPT:
            raise AssertionError(f"Invalid executable: {actual!r}")
        probes.append({"command": command, "rejected": reason})
        earliest = read_clock(serial, results)
        if earliest < 951827640:
            raise AssertionError("The guest clock precedes the configured boot time.")
        for command, expected, status in cases:
            row = check_result(command, boot.command(serial, command), expected, status)
            if command.startswith("run /bin/kill "):
                row["unsupported"] = "signal delivery (ENOSYS)"
            results.append(row)
            if boot.command(serial, "arena") != arena:
                raise AssertionError(f"{command}: arena did not return to its initial state")
        command = "run /bin/cat"
        serial.sendall(command.encode() + b"\r")
        boot.read_console(serial, command.encode() + b"\r\n")
        serial.sendall(b"terminal line\r")
        echoed = boot.read_console(serial, b"terminal line\r\nterminal line\r\n")
        serial.sendall(b"\x04")
        response = command.encode() + b"\r\n" + echoed + boot.read_prompt(serial)
        results.append(check_result(command, response, "terminal line\nterminal line\n", 0))
        latest = read_clock(serial, results)
        if boot.command(serial, "arena") != arena:
            raise AssertionError("The terminal and clock runs left live allocations.")
    saved = verify_files(volume, earliest, latest)
    with boot.boot(qemu, image, volume) as (serial, _):
        boot.read_prompt(serial)
        for path, expected in (("/var/state", SEED.decode()), ("/tmp/saved", ""),
                               ("/tmp/fromsh", "saved\n")):
            command = "run /bin/cat " + path
            results.append(check_result(command, boot.command(serial, command), expected, 0))
    return {"image": image.as_posix(), "sha256": hashlib.sha256(image.read_bytes()).hexdigest(),
            "cases": results, "loader_probes": probes, "saved_files": saved}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixture", type=Path)
    parser.add_argument("images", nargs="+", type=Path)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("--report", required=True, type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as tmp:
        work = Path(tmp)
        base, programs = prepare(args.fixture, work, args.nasm)
        profiles = [run_profile(args.qemu, image, base, work) for image in args.images]
    report = {"fixture": "ELKS v0.9.2 fd1440-minix.img", "sha256": SOURCE_SHA256,
              "programs": programs, "profiles": profiles}
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_bytes((json.dumps(report, indent=2) + "\n").encode())
    print(f"{len(programs)} unchanged binaries checked in {len(profiles)} guests. Report: {args.report}")


if __name__ == "__main__":
    main()
