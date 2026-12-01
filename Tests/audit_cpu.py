"""Check 80286 decoding at instruction and executable-section boundaries."""

from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from audit_cpu import check_code, program_code
from build_aout import AOUT_HEADER, AOUT_SPLIT_I_D


def main():
    # The immediate contains bytes that would be 386 prefixes at an instruction boundary.
    assert check_code("baseline", bytes.fromhex("b8 66 67 60 0f 06 c8 02 00 00")) == 4
    for code in ("66 90", "67 8b 00", "f3 64 a4", "8c e0", "0f 84 01 00",
                 "0f a2", "d9 e8", "0f", "b8 01"):
        try:
            check_code("fixture", bytes.fromhex(code), 0x100)
        except ValueError as error:
            assert "0x0100:" in str(error)
        else:
            raise AssertionError(f"Accepted unsupported or truncated instruction {code}")

    # The data segment may contain any bytes, including unsupported opcodes.
    with TemporaryDirectory() as tmp:
        program = Path(tmp) / "app"
        header = AOUT_HEADER.pack(AOUT_SPLIT_I_D, 32, 0, 1, 1, 2, 0, 0, 0, 0, 0)
        program.write_bytes(header + bytes.fromhex("c3 0f a2"))
        assert program_code(program) == 1
        program.write_bytes(header + bytes.fromhex("0f a2 c3"))
        try:
            program_code(program)
        except ValueError:
            pass
        else:
            raise AssertionError("Accepted a truncated instruction in application text")


if __name__ == "__main__":
    main()
