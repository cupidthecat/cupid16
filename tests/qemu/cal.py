"""@file Check the calendar against Python on a disposable guest disk."""
import calendar
from pathlib import Path
import tempfile

from boot import boot, cap_ram, contents, make_image


def month(year, number):
    grid = calendar.TextCalendar(calendar.SUNDAY).formatmonth(year, number).splitlines()
    grid[0] = f"{calendar.month_abbr[number]} {year}"
    return ("\n".join(grid) + "\n").encode("ascii")


def exercise(disk):
    raw = make_image({"notice": b"keep\n"})
    disk.write_bytes(raw)
    year, number = 2028, 11
    with boot(disk, rtc=f"{year}-{number}-09T12:00:00") as vm:
        vm.terminal()
        assert month(year, number) in vm.command("cal")
        assert month(2100, 2) in vm.command("cal 2 2100")
        assert month(9999, 1) in vm.command("cal 1 9999")
        assert month(1, 1) in vm.command("cal 1 1")
        vm.command("cal 2 2000 | cat >leap")
        vm.command("cal 2024 >year")
        for value in ("13 2024", "0 2024", "2 0", "2 10000", "2 20x4", "2 2024 1"):
            assert b"Usage: cal" in vm.command(f"cal {value} >notice")
            assert b"\n2\n" in vm.command("status")
        assert b"cupid-fs clean" in vm.command("fsck")
    saved = disk.read_bytes()
    assert contents(saved, "home/me/leap") == month(2000, 2)
    assert contents(saved, "home/me/year") == b"\n".join(month(2024, i) for i in range(1, 13))
    assert contents(saved, "home/me/notice") == b"keep\n"

    cap_ram(raw, 130)
    disk.write_bytes(raw)
    with boot(disk, rtc="2000-02-29T12:00:00") as vm:
        assert b"2048 bytes free, 2048 largest block" in vm.terminal()
        assert month(2000, 2) in vm.command("cal")
        assert b"2048 bytes free, 2048 largest block" in vm.command("mem")
    assert disk.read_bytes() == raw
    print("RTC date, Gregorian leap years, output, invalid dates and 2 KiB heap passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(tmp) / "cal.img")
