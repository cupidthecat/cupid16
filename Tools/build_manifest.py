"""Record the size and SHA-256 digest of each distribution file."""

import argparse
import hashlib
import json
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("files", nargs="+", type=Path)
    args = parser.parse_args()
    entries = {}
    for path in args.files:
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(1 << 20), b""):
                digest.update(block)
            entries[path.relative_to("out").as_posix()] = {
                "bytes": stream.tell(), "sha256": digest.hexdigest(),
            }
    args.output.write_bytes((json.dumps(entries, indent=2, sort_keys=True) + "\n").encode())


if __name__ == "__main__":
    main()
