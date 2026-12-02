"""Replay the desktop interaction guide on a PC with conventional memory."""

import argparse
from contextlib import ExitStack
from pathlib import Path
from tempfile import TemporaryDirectory
import time

from boot import PROMPT as MONITOR, boot, check_stack, command, listen, qmp, read_console, type_keys
from desktop import ACTIVE, BLACK, BLUE, DESK, PAPER, PROMPT, WHITE
from desktop import RelativePointer, SerialPointer, expect_pixels
from video import dump


class PS2Pointer(RelativePointer):
    def __init__(self, monitor):
        super().__init__()
        self.monitor = monitor
        self.buttons = 0

    def send(self, dx, dy, buttons):
        events = [{"type": "rel", "data": {"axis": axis, "value": delta}}
                  for axis, delta in (("x", dx), ("y", dy)) if delta]
        if self.buttons != buttons:
            events.append({"type": "btn", "data": {"button": "left", "down": bool(buttons)}})
            self.buttons = buttons
        qmp(self.monitor, "input-send-event", events=events)
        time.sleep(0.05)  # Let the controller deliver this report before the next button edge.


def expect_repaint(monitor, screenshot, before, bounds=(0, 0, 640, 480)):
    left, top, width, height = bounds
    deadline = time.monotonic() + 10
    while True:
        stride, rows, after = dump(monitor, screenshot)
        assert (stride, rows) == (640, 480)
        for y in range(top, top + height):
            start = 3 * (stride * y + left)
            end = start + 3 * width
            if before[start:end] != after[start:end]:
                break
        else:
            return
        if time.monotonic() >= deadline:
            offset = next(i for i in range(start, end) if before[i] != after[i])
            raise AssertionError(f"Repaint differs at ({left + (offset - start) // 3}, {y})")
        time.sleep(0.05)


def replay(monitor, screenshot, pointer, captures):
    def observe(name, marks):
        pixels = expect_pixels(monitor, screenshot, marks)
        if captures:
            (captures / (name + ".ppm")).write_bytes(screenshot.read_bytes())
        return pixels

    def action(keys, *clicks):
        if pointer:
            for point in clicks:
                pointer.move(*point)
                pointer.click()
        else:
            type_keys(monitor, *keys)

    def park():
        if pointer:
            pointer.move(100, 360)
            expect_pixels(monitor, screenshot, {(100, 360): BLACK})

    # Close the two startup windows so the full-screen comparison has no ticking clock.
    expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (500, 55): PAPER})
    type_keys(monitor, "f3", "f3")
    expect_pixels(monitor, screenshot, {(200, 86): DESK, (500, 55): DESK})
    action(("f1",), (585, 30))
    expect_pixels(monitor, screenshot, {(200, 86): ACTIVE, (199, 150): BLUE})
    action(("right",), (265, 140))
    observe("icons", {(199, 150): WHITE, (265, 150): BLUE})
    action(("f7",), (420, 113))
    observe("display", {(430, 122): PAPER, (430, 158): BLUE})
    action(("up", "up", "ret"), (315, 130))
    park()
    # The footer arrow is drawn after the list and its labels.
    row = {(350, 126): WHITE, (350, 140): BLUE, (430, 158): WHITE, (439, 317): BLACK}
    baseline = observe("names", row)

    action(("f8",), (354, 112))
    expect_pixels(monitor, screenshot, {(480, 123): BLUE})
    action(("ret",), (365, 130))
    dialog = {(145, 150): ACTIVE, (440, 202): WHITE}
    expect_pixels(monitor, screenshot, dialog)
    type_keys(monitor, "x", "tab", "tab", "f2")
    if pointer:
        pointer.move(585, 30)
        pointer.click()
    observe("dialog", {**dialog, (310, 240): BLACK, (500, 55): DESK})
    action(("ret",), (344, 247))
    park()
    expect_repaint(monitor, screenshot, baseline)

    action(("f2",), (65, 16), (139, 69))
    observe("clock", {(500, 55): ACTIVE, (200, 86): PAPER, (400, 150): PAPER})
    action(("f1",), (585, 30))
    park()
    expect_repaint(monitor, screenshot, baseline, (156, 80, 300, 250))
    observe("files-raised", {**row, (500, 55): PAPER, (200, 86): ACTIVE})
    action(("f4",), (425, 92))
    observe("minimized", {(500, 55): ACTIVE, (200, 86): DESK, (49, 442): WHITE})
    if pointer:
        action((), (50, 442), (50, 442))
    else:
        type_keys(monitor, "f10", "ret")
        expect_pixels(monitor, screenshot, {(135, 34): BLUE, (240, 34): BLUE})
        type_keys(monitor, "ret")
    park()
    expect_repaint(monitor, screenshot, baseline, (156, 80, 300, 250))
    expect_pixels(monitor, screenshot, {(49, 442): DESK, (500, 55): PAPER})
    type_keys(monitor, "f2", "f3")
    expect_repaint(monitor, screenshot, baseline)

    if pointer:
        pointer.move(240, 92)
        pointer.send(0, 0, 1)
        pointer.move(260, 112, buttons=1)
    else:
        type_keys(monitor, "f6", "up", "up")
        expect_pixels(monitor, screenshot, {(300, 125): BLUE})
        type_keys(monitor, "ret")
        expect_pixels(monitor, screenshot, {(300, 179): WHITE})
        type_keys(monitor, "right", "right")
        expect_pixels(monitor, screenshot, {(475, 200): BLACK})
        type_keys(monitor, "down", "down")
    observe("outline", {(200, 100): WHITE, (200, 86): ACTIVE, (475, 200): BLACK})
    type_keys(monitor, "esc")
    if pointer:
        pointer.send(0, 0, 0)
    park()
    expect_repaint(monitor, screenshot, baseline)

    if pointer:
        # Leave the title where it started. Completing a drag consumes its first press.
        pointer.move(220, 92)
        pointer.send(0, 0, 1)
        pointer.move(221, 92, buttons=1)
        pointer.move(220, 92, buttons=1)
        pointer.send(0, 0, 0)
        pointer.click()
        park()
        expect_repaint(monitor, screenshot, baseline)
        action((), (245, 92), (250, 92))
        park()
        expect_repaint(monitor, screenshot, baseline)
        action((), (220, 92), (224, 94))
    else:
        type_keys(monitor, "f5")
    expect_pixels(monitor, screenshot, {(70, 42): ACTIVE, (595, 400): WHITE})
    action(("f5",), (240, 44), (240, 44))
    park()
    expect_repaint(monitor, screenshot, baseline)


def run(qemu, system, mode, screenshot, captures):
    with ExitStack() as stack:
        mouse = stack.enter_context(listen()) if mode == "serial" else None
        serial, monitor = stack.enter_context(boot(qemu, system, second_serial=mouse, memory="1"))
        channel = stack.enter_context(mouse.accept()[0]) if mouse else None
        debug = b"Debug build." in read_console(serial, PROMPT)
        serial.sendall(b"exit\r")
        read_console(serial, MONITOR)
        assert b"Conventional memory: 639 KiB" in command(serial, "memory")
        arena = command(serial, "arena")
        serial.sendall(b"run /bin/sh\r")
        read_console(serial, PROMPT)
        serial.sendall(b"desktop /etc\r")
        expect_pixels(monitor, screenshot, {(200, 86): ACTIVE})
        pointer = None
        if channel:
            pointer = SerialPointer(channel)
            pointer.wait_ready(monitor, screenshot)
        elif mode == "ps2":
            pointer = PS2Pointer(monitor)
        if captures:
            captures.mkdir(parents=True, exist_ok=True)
        replay(monitor, screenshot, pointer, captures)
        type_keys(monitor, "esc")
        read_console(serial, PROMPT)
        serial.sendall(b"exit\r")
        read_console(serial, MONITOR)
        assert command(serial, "arena") == arena, "Desktop session changed the free arena"
        if debug:
            print(f"{mode}: {check_stack(serial)} untouched kernel stack bytes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--captures", type=Path, help="save the VGA frames for each input path")
    parser.add_argument("system", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as work:
        for mode in ("keyboard", "ps2", "serial"):
            run(args.qemu, args.system, mode, Path(work) / "desktop.ppm",
                args.captures / mode if args.captures else None)
            print(f"{mode}: desktop interaction and repaint passed")


if __name__ == "__main__":
    main()
