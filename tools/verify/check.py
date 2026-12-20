"""@file Inspect instruction boundaries in linked code, excluding strings and tables."""
from pathlib import Path
import re
import subprocess
import sys

BUILD = Path("build")
ALLOWED = set("""
adc add and call cbw clc cld cli cmc cmp cmpsb cmpsw cwd dec div enter hlt imul in inc int iret
ja jc jcxz jmp jna jnc jnz jz jg jge jl jle jo jno js jns jpe jpo jng jnl jnge jnle
lahf lea leave lds les lodsb lodsw loop mov mul neg nop not or out pop popa popf push pusha pushf ret rol ror
sar sbb scasb shl shr stc sti sub test xchg xor rep repe repne stosb stosw movsb movsw retf
""".split())


def audit(path):
    listing = subprocess.check_output(["ndisasm", "-b16", path], text=True)
    for line in listing.splitlines():
        address, raw, instruction = line.split(None, 2)
        # Reject all two-byte opcodes, including near conditional jumps.
        code = bytes.fromhex(raw)
        while code and code[0] in (0x26, 0x2e, 0x36, 0x3e, 0xf2, 0xf3):
            code = code[1:]
        if (not code or code[0] in (0x0f, 0x64, 0x65, 0x66, 0x67)
                or instruction.split()[0] not in ALLOWED
                or re.search(r"\b(e[abcd]x|e[sd]i|e[bs]p|fs|gs)\b", instruction)):
            raise ValueError(f"Review {path} at {address}: {instruction}")
    print(f"{path}: {len(listing.splitlines())} instructions checked")


if __name__ == "__main__":
    if len(sys.argv) == 1:
        for name in ("mbr", "rescue-boot"):
            listing = (BUILD / (name + ".lst")).read_text()
            end = int(re.search(r"([0-9A-F]{8})\s+00\s+drive db", listing)[1], 16)
            out = BUILD / (name + ".text")
            out.write_bytes((BUILD / (name + ".bin")).read_bytes()[:end])
            audit(out)
    for module in sys.argv[1:] or ("loader", "kernel"):
        out = BUILD / (module + ".text")
        subprocess.run(["ia16-elf-objcopy", "-O", "binary", "-j", ".text",
                        BUILD / (module + ".elf"), out], check=True)
        audit(out)
