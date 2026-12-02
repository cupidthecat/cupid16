"""Exercise desktop keyboard and mouse input through the visible VGA surface."""

import argparse
import math
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

from boot import HARD_DISK_GEOMETRY, PROMPT as MONITOR_PROMPT
from boot import boot, check_stack, key_event, listen, qmp, read_console, type_keys
from video import dump

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from build_font import load_font

PROMPT = b"sh$ "
BLUE = (0, 0, 168)
DESK = (168, 87, 0)
ACTIVE = (87, 87, 87)
PAPER = (168, 168, 168)
BLACK = (0, 0, 0)
WHITE = (255, 255, 255)
RED = (168, 0, 0)


def press_key(monitor, key):
    """Hold one BIOS key long enough for the guest to see a separate release."""
    qmp(monitor, "send-key", keys=[{"type": "qcode", "data": key}], **{"hold-time": 50})


def expect_pixels(monitor, screenshot, expected, before_sample=None, *, timeout=15):
    deadline = time.monotonic() + timeout
    while True:
        if before_sample:
            before_sample()
        width, height, pixels = dump(monitor, screenshot)
        if (width, height) == (640, 480):
            captured = {}
            for x, y in expected:
                offset = 3 * (width * y + x)
                captured[x, y] = tuple(pixels[offset:offset + 3])
            if captured == expected:
                return pixels
        else:
            captured = (width, height)
        if time.monotonic() >= deadline:
            if isinstance(captured, dict):
                mismatches = [(point, color, captured[point]) for point, color in expected.items()
                              if captured[point] != color]
                raise AssertionError(f"pixel, expected color, observed color: {mismatches[:8]}")
            raise AssertionError(f"wanted {expected!r}, observed {captured!r}")
        time.sleep(0.05)


def check_clock(monitor, screenshot):
    # The guest starts at 12:34 UTC. The hour hand should already be past twelve.
    expect_pixels(monitor, screenshot, {
        (465, 78): BLACK, (507, 120): BLACK, (470, 100): BLUE, (451, 152): BLACK,
    })
    metrics, glyphs = load_font(Path("Resources/Fonts/console.glyphs"))
    width, _, advance = metrics[:3]
    date = {}
    for column, char in enumerate("2000-02-29"):
        for dy, bits in enumerate(glyphs[ord(char)]):
            for dx in range(width):
                date[516 + advance * column + dx, 124 + dy] = (
                    BLACK if bits & (0x80 >> dx) else PAPER)
    expect_pixels(monitor, screenshot, date)

    # Sample the second hand and the seconds field without sending any input.
    previous = None
    numerals = {tuple(glyphs[ord(str(n))]): n for n in range(10)}
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        stride, _, pixels = dump(monitor, screenshot)

        def pixel(x, y):
            start = (stride * y + x) * 3
            return pixels[start:start + 3]

        seconds = 0
        for left in (552, 558):
            glyph = tuple(sum(0x80 >> dx for dx in range(width)
                              if pixel(left + dx, y) == bytes(BLACK)) for y in range(110, 117))
            if glyph not in numerals:
                break
            seconds = seconds * 10 + numerals[glyph]
        else:
            angle = math.tau * seconds / 60
            x = 465 + round(38 * math.sin(angle))
            y = 120 - round(38 * math.cos(angle))
            if any(pixel(x + dx, y + dy) == bytes(RED)
                   for dx in (-1, 0, 1) for dy in (-1, 0, 1)):
                if previous is not None and seconds != previous:
                    return
                previous = seconds
        time.sleep(0.1)
    raise AssertionError("Clock hands and digital seconds did not advance together")


def check_window_placement(monitor, screenshot):
    def ctrl_arrow(arrow):
        qmp(monitor, "input-send-event", events=[
            key_event("ctrl", True), key_event(arrow, True),
            key_event(arrow, False), key_event("ctrl", False),
        ])

    expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
    type_keys(monitor, "f6")
    expect_pixels(monitor, screenshot, {(300, 161): BLUE})
    type_keys(monitor, "up", "up")
    expect_pixels(monitor, screenshot, {(300, 125): BLUE})
    type_keys(monitor, "ret")
    expect_pixels(monitor, screenshot, {(300, 179): WHITE})
    type_keys(monitor, "left", "up")
    expect_pixels(monitor, screenshot, {(146, 180): WHITE, (200, 70): WHITE, (200, 80): WHITE})
    type_keys(monitor, "spc", "left", "up")
    expect_pixels(monitor, screenshot, {(145, 180): WHITE, (200, 69): WHITE})
    type_keys(monitor, "right", "down", "spc")
    expect_pixels(monitor, screenshot, {(146, 180): WHITE, (200, 70): WHITE})
    type_keys(monitor, "down")
    expect_pixels(monitor, screenshot, {(146, 79): DESK, (146, 80): WHITE, (146, 180): WHITE})
    type_keys(monitor, "up")
    expect_pixels(monitor, screenshot, {(200, 70): WHITE})
    ctrl_arrow("left")
    ctrl_arrow("up")
    expect_pixels(monitor, screenshot, {(145, 180): WHITE, (146, 180): DESK,
                                        (200, 69): WHITE, (200, 70): DESK})
    ctrl_arrow("right")
    ctrl_arrow("down")
    type_keys(monitor, "ret")
    expect_pixels(monitor, screenshot, {(200, 70): WHITE, (200, 80): ACTIVE, (145, 180): DESK})

    # The first arrow on each axis chooses an edge. Reversing direction shrinks that side.
    type_keys(monitor, "f6", "up", "ret", "left", "down")
    expect_pixels(monitor, screenshot, {(136, 180): WHITE, (200, 329): BLACK, (200, 319): BLACK})
    type_keys(monitor, "right", "right", "f3")
    expect_pixels(monitor, screenshot, {(154, 180): WHITE, (136, 180): DESK, (146, 180): WHITE})
    type_keys(monitor, "esc")
    expect_pixels(monitor, screenshot, {(200, 329): DESK, (146, 180): WHITE, (200, 80): ACTIVE})

    type_keys(monitor, "f6", "up")
    expect_pixels(monitor, screenshot, {(288, 133): BLUE})
    type_keys(monitor, "ret", "right", "up")
    expect_pixels(monitor, screenshot, {(200, 60): WHITE, (200, 70): WHITE, (455, 180): BLACK})
    type_keys(monitor, "ret")
    expect_pixels(monitor, screenshot, {(200, 60): WHITE, (200, 70): ACTIVE, (455, 180): BLACK,
                                        (200, 319): BLACK})
    type_keys(monitor, "f5", "f6", "down")
    # Down from Restore skips Move and Size when the window is maximized.
    expect_pixels(monitor, screenshot, {(152, 111): BLUE, (152, 76): PAPER, (152, 94): PAPER})
    type_keys(monitor, "esc", "f5")
    expect_pixels(monitor, screenshot, {(200, 60): WHITE, (455, 180): BLACK})


def check(qemu, system, screenshot):
    with boot(qemu, system) as (serial, monitor):
        read_console(serial, PROMPT)
        serial.sendall(b"desktop /etc\r")
        expect_pixels(monitor, screenshot, {
            (200, 86): ACTIVE, (500, 55): PAPER, (199, 132): WHITE,
            (199, 150): BLUE, (265, 150): WHITE,
        })
        type_keys(monitor, "right")
        expect_pixels(monitor, screenshot, {(199, 150): WHITE, (265, 150): BLUE})
        type_keys(monitor, "f7")
        expect_pixels(monitor, screenshot, {(430, 122): PAPER, (430, 158): BLUE})
        type_keys(monitor, "up", "ret")
        # The selected motd row shows 20 bytes and a 1970-01-01 modification date.
        expect_pixels(monitor, screenshot, {
            (176, 125): PAPER, (350, 150): BLUE, (359, 150): WHITE,
            (374, 150): BLUE, (375, 150): WHITE,
        })
        type_keys(monitor, "f7", "up", "ret")
        expect_pixels(monitor, screenshot, {(350, 126): WHITE, (350, 140): BLUE})
        type_keys(monitor, "up")
        expect_pixels(monitor, screenshot, {(350, 126): BLUE, (350, 140): WHITE})
        type_keys(monitor, "f10")
        expect_pixels(monitor, screenshot, {(135, 34): BLUE, (135, 52): PAPER, (159, 80): PAPER})
        type_keys(monitor, "down")
        expect_pixels(monitor, screenshot, {(135, 34): PAPER, (135, 52): BLUE})
        type_keys(monitor, "esc")
        expect_pixels(monitor, screenshot, {(135, 34): DESK, (200, 86): ACTIVE, (159, 80): WHITE})
        type_keys(monitor, "f10", "down", "down", "ret")
        expect_pixels(monitor, screenshot, {(500, 55): ACTIVE, (200, 86): PAPER})
        check_clock(monitor, screenshot)
        type_keys(monitor, "f1")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (500, 55): PAPER})
        type_keys(monitor, "f5")
        expect_pixels(monitor, screenshot, {(70, 42): ACTIVE, (595, 400): WHITE})
        type_keys(monitor, "f4")
        expect_pixels(monitor, screenshot, {(70, 42): DESK, (500, 55): ACTIVE, (49, 442): WHITE})
        type_keys(monitor, "f10", "ret")
        expect_pixels(monitor, screenshot, {(135, 34): BLUE, (240, 34): BLUE})
        type_keys(monitor, "ret")
        expect_pixels(monitor, screenshot, {(70, 42): ACTIVE, (595, 400): WHITE})
        type_keys(monitor, "f6", "ret")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (500, 55): PAPER, (49, 442): DESK})
        type_keys(monitor, "tab")
        expect_pixels(monitor, screenshot, {(200, 86): PAPER, (500, 55): ACTIVE})
        type_keys(monitor, "w")
        expect_pixels(monitor, screenshot, {(500, 44): ACTIVE, (612, 44): WHITE})
        type_keys(monitor, "z")
        expect_pixels(monitor, screenshot, {(500, 44): ACTIVE, (612, 44): DESK})
        type_keys(monitor, "tab")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (500, 44): PAPER})
        type_keys(monitor, "down")
        expect_pixels(monitor, screenshot, {(350, 126): WHITE, (350, 140): BLUE})
        type_keys(monitor, "ret")
        expect_pixels(monitor, screenshot, {
            (280, 170): ACTIVE,
            (200, 86): PAPER,
            (256, 198): BLACK,
            (257, 198): PAPER,
            (260, 198): BLACK,
        })
        type_keys(monitor, "f3")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (280, 170): WHITE, (212, 111): BLACK})
        type_keys(monitor, "backspace")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (170, 126): WHITE, (212, 111): WHITE})
        type_keys(monitor, "pgdn")
        expect_pixels(monitor, screenshot, {(170, 126): BLUE, (445, 144): ACTIVE, (445, 276): PAPER})
        type_keys(monitor, "pgup")
        expect_pixels(monitor, screenshot, {(170, 126): WHITE, (445, 144): PAPER, (445, 276): ACTIVE})
        type_keys(monitor, "pgdn", "ret")
        expect_pixels(monitor, screenshot, {(211, 111): BLACK, (350, 126): WHITE})
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)
        serial.sendall(b"pwd\r")
        assert read_console(serial, PROMPT) == b"pwd\r\n/\r\n" + PROMPT
        serial.sendall(b"desktop /etc\r")
        check_window_placement(monitor, screenshot)
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)


def build_session(nasm, image, work, mode, desktop, disk_geometry):
    settings = work / "boot.conf"
    settings.write_bytes(b"mode=" + mode + b"\r\n")
    fixture = work / "desktop-session.img"
    builder = [
        sys.executable, "Tools/build_minix.py", "--nasm", nasm,
        "--kernel", image.with_name("kernel.bin"),
        "--file", settings, "/etc/boot.conf",
        "--program", "out/apps/sh", "/bin/sh",
    ]
    if disk_geometry:
        builder.append("--hard-disk")
    if desktop:
        builder.extend(["--program", desktop, "/bin/desktop"])
    subprocess.run([*builder, fixture], check=True)
    return fixture


def check_startup(qemu, nasm, image, work, disk_geometry):
    screenshot = work / "desktop.ppm"
    fixture = work / "writable-startup.img"
    shutil.copyfile(image, fixture)
    with boot(qemu, fixture, disk_geometry=disk_geometry, system_writable=True) as (serial, monitor):
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (500, 55): PAPER})
        type_keys(monitor, "esc")
        assert read_console(serial, PROMPT).endswith(b"Exit 0\r\n" + PROMPT)
        serial.sendall(b"echo ready > /tmp/session\r")
        assert read_console(serial, PROMPT) == b"echo ready > /tmp/session\r\n" + PROMPT

    with boot(qemu, fixture, disk_geometry=disk_geometry, vga="none") as (serial, _):
        assert read_console(serial, PROMPT).endswith(
            b"desktop: cannot acquire the VGA display\r\nExit 1\r\n" + PROMPT
        )

    fixture = build_session(nasm, image, work, b"desktop", None, disk_geometry)
    with boot(qemu, fixture, disk_geometry=disk_geometry) as (serial, _):
        assert read_console(serial, PROMPT).endswith(b"Path not found.\r\n" + PROMPT)

    fixture = build_session(nasm, image, work, b"safe", Path("out/apps/desktop"), disk_geometry)
    original = fixture.read_bytes()
    with boot(qemu, fixture, disk_geometry=disk_geometry, system_writable=True) as (serial, monitor):
        assert read_console(serial, PROMPT).endswith(
            b"Safe mode. The system volume is read-only.\r\n" + PROMPT
        )
        serial.sendall(b"echo forbidden > /tmp/blocked\r")
        assert read_console(serial, PROMPT) == (
            b"echo forbidden > /tmp/blocked\r\nsh: /tmp/blocked: cannot open stdout\r\n" + PROMPT
        )
        serial.sendall(b"desktop\r")
        assert read_console(serial, PROMPT) == (
            b"desktop\r\ndesktop: cannot acquire the VGA display\r\n" + PROMPT
        )
        serial.sendall(b"exit 0\r")
        assert read_console(serial, MONITOR_PROMPT).endswith(b"Exit 0\r\n" + MONITOR_PROMPT)
        serial.sendall(b"run /bin/desktop\r")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
        type_keys(monitor, "insert")
        expect_pixels(monitor, screenshot, {(145, 150): ACTIVE, (440, 202): WHITE})
        type_keys(monitor, "n", "e", "w", "ret")
        expect_folder_error(monitor, screenshot, "This disk is read-only.")
        type_keys(monitor, "esc", "esc")
        assert read_console(serial, MONITOR_PROMPT).endswith(b"Exit 0\r\n" + MONITOR_PROMPT)
    assert fixture.read_bytes() == original


class RelativePointer:
    def __init__(self):
        self.x, self.y = 320, 240

    def move(self, x, y, buttons=0):
        while (x, y) != (self.x, self.y):
            dx = max(-127, min(127, x - self.x))
            dy = max(-127, min(127, y - self.y))
            self.send(dx, dy, buttons)
            self.x += dx
            self.y += dy

    def click(self):
        self.send(0, 0, 1)
        self.send(0, 0, 0)


class SerialPointer(RelativePointer):
    def __init__(self, channel):
        super().__init__()
        self.channel = channel

    def wait_ready(self, monitor, screenshot):
        # COM2 discards incoming bytes during reset and mouse identification.
        expect_pixels(monitor, screenshot, {(self.x, self.y): BLACK, (self.x + 1, self.y + 3): WHITE},
                      before_sample=lambda: self.send(0, 0, 0))

    def send(self, dx, dy, buttons):
        flags = 0x40 | ((dx >> 6) & 3) | ((dy >> 4) & 12)
        if buttons & 1:
            flags |= 0x20
        if buttons & 2:
            flags |= 0x10
        for byte in (flags, dx & 63, dy & 63):
            self.channel.sendall(bytes([byte]))
            time.sleep(0.011)


def expect_file_names(monitor, screenshot, names, *, timeout=15):
    metrics, glyphs = load_font(Path("Resources/Fonts/console.glyphs"))
    width, _, advance = metrics[:3]
    expected = {}
    for row, name in enumerate(names + [""] * (12 - len(names))):
        ink, paper = (WHITE, BLUE) if row == 0 else (BLACK, WHITE)
        for column, character in enumerate(name.ljust(10)):
            x, y = 170 + advance * column, 126 + 12 * row
            for dy, bits in enumerate(glyphs[ord(character)]):
                for dx in range(width):
                    expected[x + dx, y + dy] = ink if bits & (0x80 >> dx) else paper
    expect_pixels(monitor, screenshot, expected, timeout=timeout)


def expect_labels(monitor, screenshot, labels, ink=BLACK, paper=PAPER, *, timeout=15):
    metrics, glyphs = load_font(Path("Resources/Fonts/console.glyphs"))
    width, _, advance = metrics[:3]
    expected = {}
    for (x, y), value in labels.items():
        for column, character in enumerate(value):
            for dy, bits in enumerate(glyphs[ord(character)]):
                for dx in range(width):
                    expected[x + advance * column + dx, y + dy] = ink if bits & (0x80 >> dx) else paper
    expect_pixels(monitor, screenshot, expected, timeout=timeout)


def expect_folder_error(monitor, screenshot, message):
    expect_labels(monitor, screenshot, {(145, 220): message}, RED)


def check_create_folder(qemu, system, screenshot):
    session = screenshot.with_name("folder-session.img")
    shutil.copyfile(system, session)
    with (listen() as mouse,
          boot(qemu, session, system_writable=True, second_serial=mouse) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            read_console(serial, PROMPT)
            serial.sendall(b"mkdir -p /tmp/dialog/taken\r")
            assert read_console(serial, PROMPT) == b"mkdir -p /tmp/dialog/taken\r\n" + PROMPT
            serial.sendall(b"desktop /tmp/dialog\r")
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
            type_keys(monitor, "f8")
            expect_pixels(monitor, screenshot, {(480, 123): BLUE})
            type_keys(monitor, "ret", "f2")
            expect_pixels(monitor, screenshot, {(145, 150): ACTIVE, (440, 202): WHITE, (500, 55): PAPER})
            type_keys(monitor, "t", "a", "k", "e", "n", "ret")
            expect_folder_error(monitor, screenshot, "That name is already in use.")
            type_keys(monitor, "home", "delete")
            expect_labels(monitor, screenshot, {(249, 199): "aken"}, paper=WHITE)
            type_keys(monitor, "end", "backspace")
            expect_labels(monitor, screenshot, {(249, 199): "ake"}, paper=WHITE)
            type_keys(monitor, "home")
            expect_pixels(monitor, screenshot, {(248, 198): BLACK})
            qmp(monitor, "input-send-event", events=[
                key_event("shift", True), key_event("c", True),
                key_event("c", False), key_event("shift", False),
            ])
            expect_labels(monitor, screenshot, {(249, 199): "Cake"}, paper=WHITE)
            type_keys(monitor, "tab", "ret")
            expect_pixels(monitor, screenshot, {(145, 150): DESK})
            type_keys(monitor, "f7")
            expect_pixels(monitor, screenshot, {(430, 122): PAPER, (430, 158): BLUE})
            type_keys(monitor, "up")
            expect_pixels(monitor, screenshot, {(430, 140): BLUE})
            type_keys(monitor, "up")
            expect_pixels(monitor, screenshot, {(430, 122): BLUE})
            type_keys(monitor, "ret")
            expect_file_names(monitor, screenshot, ["Cake", "taken"])

            cursor = SerialPointer(channel)
            cursor.wait_ready(monitor, screenshot)
            cursor.move(354, 112)
            cursor.click()
            expect_pixels(monitor, screenshot, {(480, 123): BLUE})
            cursor.move(365, 130)
            cursor.click()
            expect_pixels(monitor, screenshot, {(145, 150): ACTIVE})
            type_keys(monitor, "slash", "ret")
            expect_folder_error(monitor, screenshot, "Enter a single folder name.")
            cursor.move(344, 247)
            cursor.click()
            expect_pixels(monitor, screenshot, {(145, 150): DESK})

            type_keys(monitor, "insert", "z", "o", "o", "spc", "2")
            expect_pixels(monitor, screenshot, {(145, 150): ACTIVE})
            cursor.move(240, 247)
            cursor.click()
            expect_labels(monitor, screenshot, {(170, 150): "zoo 2"}, ink=WHITE, paper=BLUE)
            cursor.move(350, 129)
            cursor.click()
            expect_file_names(monitor, screenshot, ["Cake", "taken", "zoo 2"])

            type_keys(monitor, "f8")
            expect_pixels(monitor, screenshot, {(480, 123): BLUE})
            type_keys(monitor, "down", "ret")
            expect_pixels(monitor, screenshot, {(145, 150): ACTIVE, (250, 198): BLUE})
            type_keys(monitor, "t", "a", "k", "e", "n", "ret")
            expect_folder_error(monitor, screenshot, "That name is already in use.")
            type_keys(monitor, "esc")
            expect_file_names(monitor, screenshot, ["Cake", "taken", "zoo 2"])

            type_keys(monitor, "f9")
            expect_pixels(monitor, screenshot, {(145, 150): ACTIVE})
            type_keys(monitor, "home", "delete")
            qmp(monitor, "input-send-event", events=[
                key_event("shift", True), key_event("b", True),
                key_event("b", False), key_event("shift", False),
            ])
            type_keys(monitor, "ret")
            expect_file_names(monitor, screenshot, ["Bake", "taken", "zoo 2"])
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)

    with boot(qemu, session) as (serial, _):
        read_console(serial, PROMPT)
        serial.sendall(b"ls /tmp/dialog\r")
        assert read_console(serial, PROMPT) == b"ls /tmp/dialog\r\ntaken\r\nBake\r\nzoo 2\r\n" + PROMPT


def check_sort(qemu, system, screenshot):
    session = screenshot.with_name("sort-session.img")
    shutil.copyfile(system, session)
    tail = [f"item{index:02d}" for index in range(17, -1, -1)]
    disk = ["Zulu.txt", "a.tar.gz", "Local", "b.TXT", "z.c", "Aa.txt", "aa.txt", *tail]
    by_name = ["Local", "a.tar.gz", "Aa.txt", "aa.txt", "b.TXT", *reversed(tail), "z.c", "Zulu.txt"]
    by_extension = ["Local", *reversed(tail), "z.c", "a.tar.gz", "Aa.txt", "aa.txt", "b.TXT", "Zulu.txt"]
    by_date = ["Local", "z.c", *(name for name in by_name[1:] if name != "z.c")]
    by_size = ["Local", "Zulu.txt", "z.c", *(name for name in by_name[1:-2])]
    commands = [
        "mkdir /tmp/sort", "cd /tmp/sort", "echo large payload > Zulu.txt",
        "touch -r /etc/motd Zulu.txt a.tar.gz", "mkdir Local", "touch -r /etc/motd b.TXT",
        "echo second > z.c", "touch -r /etc/motd Aa.txt aa.txt",
        *["touch -r /etc/motd " + " ".join(tail[i:i + 6]) for i in range(0, len(tail), 6)],
    ]
    with (listen() as mouse,
          boot(qemu, session, system_writable=True, second_serial=mouse) as (serial, monitor)):
        channel, _ = mouse.accept()
        with channel:
            read_console(serial, PROMPT)
            for command in commands:
                serial.sendall(command.encode("ascii") + b"\r")
                assert read_console(serial, PROMPT) == command.encode("ascii") + b"\r\n" + PROMPT
            serial.sendall(b"desktop\r")
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (500, 55): PAPER})
            type_keys(monitor, "f7", "up", "up", "ret")
            expect_file_names(monitor, screenshot, by_name[:12])
            for key, page in (("pgdn", 1), ("pgdn", 2), ("pgup", 1), ("pgup", 0)):
                type_keys(monitor, key)
                expect_file_names(monitor, screenshot, by_name[12 * page:12 * (page + 1)])

            type_keys(monitor, "f7", "up", "right")
            expect_pixels(monitor, screenshot, {(435, 176): BLUE, (625, 176): BLUE})
            type_keys(monitor, "left", "right", "down", "ret")
            expect_file_names(monitor, screenshot, by_extension[:12])
            type_keys(monitor, "pgdn")
            expect_file_names(monitor, screenshot, by_extension[12:24])
            type_keys(monitor, "f7", "up", "right", "down", "ret")
            expect_file_names(monitor, screenshot, by_date[:12])
            type_keys(monitor, "f7", "up", "right", "down", "ret")
            expect_file_names(monitor, screenshot, by_size[:12])

            cursor = SerialPointer(channel)
            cursor.wait_ready(monitor, screenshot)
            cursor.move(420, 113)
            cursor.click()
            cursor.move(315, 182)
            cursor.click()
            cursor.move(480, 252)
            cursor.click()
            expect_file_names(monitor, screenshot, disk[:12])
            type_keys(monitor, "pgdn")
            expect_file_names(monitor, screenshot, disk[12:24])
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)


def check_pointer(qemu, system, screenshot):
    with listen() as mouse, boot(qemu, system, second_serial=mouse) as (serial, monitor):
        channel, _ = mouse.accept()
        with channel:
            debug = b"Debug build." in read_console(serial, PROMPT)
            serial.sendall(b"desktop /etc\r")
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
            cursor = SerialPointer(channel)
            cursor.wait_ready(monitor, screenshot)
            cursor.move(65, 16)
            cursor.click()
            expect_pixels(monitor, screenshot, {(135, 34): BLUE})
            cursor.move(139, 69)
            cursor.click()
            expect_pixels(monitor, screenshot, {(135, 34): DESK, (500, 55): ACTIVE})
            cursor.move(585, 30)
            cursor.click()
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (500, 55): PAPER})
            cursor.move(500, 62)
            expect_pixels(monitor, screenshot, {(320, 240): WHITE, (500, 62): BLACK})
            cursor.send(0, 0, 1)
            expect_pixels(monitor, screenshot, {(540, 55): ACTIVE, (200, 86): PAPER})
            cursor.move(515, 95, buttons=1)
            expect_pixels(monitor, screenshot, {(540, 55): ACTIVE, (540, 84): WHITE})
            cursor.move(537, 119, buttons=1)
            expect_pixels(monitor, screenshot, {
                (540, 55): ACTIVE, (540, 84): PAPER, (540, 108): WHITE, (537, 119): BLACK,
            })
            type_keys(monitor, "esc")
            expect_pixels(monitor, screenshot, {
                (540, 55): ACTIVE, (540, 108): PAPER, (537, 119): BLACK,
            })
            cursor.send(0, 0, 0)
            cursor.move(500, 62)
            expect_pixels(monitor, screenshot, {(500, 62): BLACK})
            cursor.send(0, 0, 1)
            cursor.move(515, 95, buttons=1)
            expect_pixels(monitor, screenshot, {(540, 55): ACTIVE, (540, 84): WHITE})
            cursor.send(0, 0, 0)
            expect_pixels(monitor, screenshot, {(540, 55): DESK, (540, 88): ACTIVE})
            cursor.move(408, 200)
            cursor.send(0, 0, 1)
            cursor.move(392, 224, buttons=1)
            expect_pixels(monitor, screenshot, {(520, 201): BLACK, (520, 225): BLACK})
            cursor.send(0, 0, 0)
            expect_pixels(monitor, screenshot, {(400, 88): ACTIVE, (520, 220): PAPER})
            cursor.move(265, 140)
            cursor.click()
            expect_pixels(monitor, screenshot, {(199, 150): WHITE, (265, 150): BLUE})
            cursor.click()
            expect_pixels(monitor, screenshot, {(280, 170): ACTIVE, (256, 198): BLACK})
            type_keys(monitor, "f3")
            cursor.move(420, 113)
            cursor.click()
            expect_pixels(monitor, screenshot, {(430, 122): PAPER, (430, 158): BLUE})
            cursor.move(315, 130)
            cursor.click()
            expect_pixels(monitor, screenshot, {(350, 126): WHITE, (350, 140): BLUE})
            cursor.move(200, 140)
            cursor.click()
            expect_pixels(monitor, screenshot, {(350, 126): WHITE, (350, 140): BLUE})
            cursor.move(200, 126)
            cursor.click()
            expect_pixels(monitor, screenshot, {(350, 126): BLUE, (350, 140): WHITE})
            cursor.move(200, 140)
            cursor.click()
            time.sleep(0.1)
            cursor.click()
            expect_pixels(monitor, screenshot, {(280, 170): ACTIVE, (256, 198): BLACK, (257, 198): PAPER})
            cursor.move(575, 175)
            cursor.click()
            expect_pixels(monitor, screenshot, {(70, 42): ACTIVE, (600, 400): PAPER})
            cursor.move(624, 44)
            cursor.click()
            expect_pixels(monitor, screenshot, {(280, 170): ACTIVE, (600, 400): DESK})
            cursor.move(554, 175)
            cursor.click()
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (280, 170): WHITE, (226, 442): WHITE})
            cursor.move(230, 442)
            cursor.click()
            expect_pixels(monitor, screenshot, {(221, 454): BLUE, (280, 170): WHITE})
            type_keys(monitor, "ret")
            expect_pixels(monitor, screenshot, {(280, 170): ACTIVE, (226, 442): DESK})
            cursor.move(554, 175)
            cursor.click()
            expect_pixels(monitor, screenshot, {(280, 170): WHITE, (226, 442): WHITE})
            cursor.move(230, 442)
            cursor.click()
            cursor.click()
            expect_pixels(monitor, screenshot, {(280, 170): ACTIVE, (226, 442): DESK})
            cursor.move(256, 176)
            cursor.click()
            expect_pixels(monitor, screenshot, {(386, 251): BLUE, (386, 193): PAPER})
            cursor.move(380, 232)
            cursor.click()
            type_keys(monitor, "right")
            expect_pixels(monitor, screenshot, {(585, 320): BLACK, (595, 320): BLACK})
            cursor.move(65, 16)
            cursor.click()
            type_keys(monitor, "esc")
            expect_pixels(monitor, screenshot, {(135, 34): DESK, (585, 320): BLACK, (595, 320): DESK})
            cursor.move(256, 176)
            cursor.click()
            cursor.move(380, 282)
            cursor.click()
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (280, 170): WHITE})
            cursor.move(182, 112)
            cursor.click()
            expect_pixels(monitor, screenshot, {(170, 126): WHITE, (212, 111): WHITE, (445, 144): PAPER})
            cursor.move(443, 160)
            cursor.click()
            expect_pixels(monitor, screenshot, {(170, 126): BLUE, (445, 144): ACTIVE, (445, 276): PAPER})
            cursor.click()
            expect_pixels(monitor, screenshot, {(170, 126): WHITE, (445, 144): PAPER, (445, 276): ACTIVE})
            cursor.move(444, 290)
            cursor.click()
            expect_pixels(monitor, screenshot, {(350, 126): WHITE, (350, 140): BLUE})
            cursor.move(444, 130)
            cursor.click()
            expect_pixels(monitor, screenshot, {(350, 126): BLUE, (350, 140): WHITE})
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            serial.sendall(b"desktop /etc\r")
            expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (320, 240): WHITE})
            SerialPointer(channel).wait_ready(monitor, screenshot)
            type_keys(monitor, "esc")
            read_console(serial, PROMPT)
            if debug:
                serial.sendall(b"exit\r")
                read_console(serial, MONITOR_PROMPT)
                print(f"{check_stack(serial)} kernel stack bytes untouched after desktop and COM2 input")


def check_ps2(qemu, system, screenshot):
    with boot(qemu, system) as (serial, monitor):
        read_console(serial, PROMPT)
        serial.sendall(b"desktop /etc\r")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (333, 231): WHITE})
        qmp(monitor, "input-send-event", events=[
            {"type": "rel", "data": {"axis": "x", "value": 13}},
            {"type": "rel", "data": {"axis": "y", "value": -9}},
        ])
        expect_pixels(monitor, screenshot, {(333, 231): BLACK})
        qmp(monitor, "input-send-event", events=[
            {"type": "rel", "data": {"axis": "x", "value": -68}},
            {"type": "rel", "data": {"axis": "y", "value": -91}},
        ])
        expect_pixels(monitor, screenshot, {(333, 231): WHITE, (265, 140): BLACK})
        for _ in range(2):
            for down in (True, False):
                qmp(monitor, "input-send-event", events=[
                    {"type": "btn", "data": {"button": "left", "down": down}},
                ])
                time.sleep(0.06)
        expect_pixels(monitor, screenshot, {(280, 170): ACTIVE, (256, 198): BLACK})
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)
        serial.sendall(b"desktop /etc\r")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (320, 240): WHITE})
        qmp(monitor, "input-send-event", events=[
            {"type": "rel", "data": {"axis": "x", "value": -10}},
        ])
        expect_pixels(monitor, screenshot, {(310, 240): BLACK})
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nasm", default="nasm")
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--startup-floppy", type=Path, action="append", default=[])
    parser.add_argument("--startup-hard-disk", type=Path, action="append", default=[])
    parser.add_argument("systems", type=Path, nargs="+")
    args = parser.parse_args()
    with TemporaryDirectory() as temporary:
        screenshot = Path(temporary) / "desktop.ppm"
        for image in args.systems:
            check(args.qemu, image, screenshot)
            check_ps2(args.qemu, image, screenshot)
            check_pointer(args.qemu, image, screenshot)
            check_sort(args.qemu, image, screenshot)
            check_create_folder(args.qemu, image, screenshot)
        for image in args.startup_floppy:
            check_startup(args.qemu, args.nasm, image, screenshot.parent, None)
        for image in args.startup_hard_disk:
            check_startup(args.qemu, args.nasm, image, screenshot.parent, HARD_DISK_GEOMETRY)
    if args.startup_floppy or args.startup_hard_disk:
        print("Desktop startup, console fallback and safe-mode restrictions passed.")
    print("Desktop menus, file views, sorting, creation, rename, window controls and preview passed.")


if __name__ == "__main__":
    main()
