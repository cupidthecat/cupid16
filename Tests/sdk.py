"""Build console and windowed applications from the distributed SDK."""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

import boot

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
import build_minix
import build_sdk
from audit_cpu import program_code


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for tool in ("make", "cc", "ld", "qemu"):
        parser.add_argument("--" + tool, required=True)
    parser.add_argument("archive", type=Path)
    parser.add_argument("images", nargs="+", type=Path)
    args = parser.parse_args()

    with TemporaryDirectory(prefix="cupid16 sdk ") as tmp:
        work = Path(tmp)
        headers = sorted(Path("LibC/include").rglob("*.h"), reverse=True)
        second = work / "second.zip"
        build_sdk.build(second, headers)
        assert second.read_bytes() == args.archive.read_bytes()
        with ZipFile(args.archive) as archive:
            archive.extractall(work)
        kit = work / "cupid16-sdk"
        bundles = [work / "first.c16r", work / "second.c16r"]
        for bundle in bundles:
            subprocess.run([sys.executable, "tools/build_resources.py",
                            "examples/resources/font.json", bundle], cwd=kit, check=True)
        assert bundles[0].read_bytes() == bundles[1].read_bytes()
        project = work / "my application"
        shutil.copytree(kit / "examples/hello", project)
        (project / "hello.c").rename(project / "greeting.c")
        make = [args.make, f"SDK_ROOT={kit}", f"CC16={args.cc}",
                f"LD16={args.ld}", f"PYTHON={sys.executable}"]
        subprocess.run([*make, "APP=greeting"], cwd=project, check=True)
        app = project / "greeting"
        program_code(app)
        windows = kit / "examples/windows"
        subprocess.run(make, cwd=windows, check=True)
        for sample in ("deskcount", "deskpalette"):
            program_code(windows / sample)
        controls = kit / "examples/controls"
        subprocess.run(make, cwd=controls, check=True)
        program_code(controls / "deskcontrols")
        assert (controls / "controls.c16r").read_bytes().endswith(b"Er&weiterte Einstellungen\n")
        volume = work / "programs.img"
        build_minix.build(volume, [], [(app, "/bin/greeting")])
        for image in args.images:
            with boot.boot(args.qemu, image, volume) as (serial, _):
                boot.read_prompt(serial)
                reply = boot.command(serial, "run /bin/greeting")
                assert reply == b"run /bin/greeting\r\nHello from Cupid16.\r\nExit 0\r\n" + boot.PROMPT, reply
    print("The extracted SDK built the window and control samples and ran its console example in both guests.")


if __name__ == "__main__":
    main()
