"""Compare two clean distributions built from the same Git revision."""

import argparse
import filecmp
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile


def build(tree, jobs):
    subprocess.run(["make", f"-j{jobs}", "distribution", f"PYTHON={sys.executable}"],
                   cwd=tree, check=True)


def check_manifests(out):
    published = set()
    for config in ("debug", "release"):
        report = Path(config, "manifest.json")
        entries = json.loads((out / report).read_bytes())
        for name, entry in entries.items():
            data = (out / name).read_bytes()
            if len(data) != entry["bytes"] or hashlib.sha256(data).hexdigest() != entry["sha256"]:
                raise ValueError(f"{report}: size or SHA-256 mismatch for {name}")
            published.add(Path(name))
        published.add(report)

    # These are the intermediate inputs to the linker, archiver and font compiler.
    intermediates = {".c", ".o", ".d", ".a", ".lst"}
    outputs = {p.relative_to(out) for p in out.rglob("*")
               if p.is_file() and p.suffix not in intermediates}
    if published != outputs:
        raise ValueError(f"Distribution files and manifests differ: {published ^ outputs}")
    return published


def check_dependencies(tree):
    out = tree / "out"
    objects = {path.relative_to(out): path.stat().st_mtime_ns for path in out.rglob("*.o")}
    (tree / "Apps/Desktop/Clock/dial.h").touch()
    (tree / "Include/near_memory.inc").touch()
    # Request a missing linker output while its ELF peer is still present.
    (out / "apps/cat.map").unlink()
    build(tree, 4)
    changed = {path.as_posix() for path, stamp in objects.items()
               if (out / path).stat().st_mtime_ns != stamp}
    expected = {"apps/desktop-obj/Clock/dial.o", "apps/desktop-obj/main.o", "sdk/memory.o",
                "debug/entry.o", "release/entry.o"}
    if changed != expected:
        raise ValueError(f"Unexpected object rebuilds or stale objects: {changed ^ expected}")
    check_manifests(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("revision", nargs="?", default="HEAD")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="cupid16-build-") as tmp:
        work = Path(tmp)
        source = work / "source.zip"
        subprocess.run(["git", "archive", "--format=zip", "-o", source, args.revision], check=True)
        first, second = work / "first", work / "second"
        with ZipFile(source) as archive:
            for directory, jobs in ((first, 2), (second, 4)):
                archive.extractall(directory)
                build(directory, jobs)
        paths = check_manifests(first / "out")
        if paths != check_manifests(second / "out"):
            raise ValueError("The clean builds produced different sets of distribution files.")
        for path in sorted(paths):
            if not filecmp.cmp(first / "out" / path, second / "out" / path, shallow=False):
                raise ValueError(f"Clean builds differ at {path}")
        check_dependencies(second)
        print(f"Both builds produced {len(paths)} identical files. Component rebuilds passed.")


if __name__ == "__main__":
    main()
