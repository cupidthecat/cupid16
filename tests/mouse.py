"""@file Drive the Files pointer through a real emulated COM1 UART."""
from pathlib import Path
import socket
import tempfile
import time

from boot import HOME, boot, make_image


def packet(x=0, y=0, left=False):
    assert -128 <= x <= 127 and -128 <= y <= 127
    return bytes((0x40 | (0x20 if left else 0) | ((y >> 4) & 12) | ((x >> 6) & 3),
                  x & 63, y & 63))


def exercise(disk):
    original = make_image({"mouse.txt": b"Second file for mouse testing.\n"})
    disk.write_bytes(original)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(5)
        host, port = listener.getsockname()
        with boot(disk, serial=f"tcp:{host}:{port}") as vm:
            wire, _ = listener.accept()
            with wire:
                vm.wait(HOME)
                clean = vm.screen()

                def pixel(image, x, y):
                    pos = (640 * y + x) * 3
                    return image[pos:pos + 3]

                wire.sendall(packet())
                first = vm.screen()
                assert first != clean and pixel(first, 320, 240) == b"\0\0\0"
                wire.sendall(packet(7, -100))
                moved = vm.screen()
                assert pixel(moved, 327, 140) == b"\0\0\0"
                assert moved[154 * 640 * 3:] == clean[154 * 640 * 3:]
                wire.sendall(packet(0, 0, True) + packet())
                selected = vm.screen()
                assert pixel(selected, 560, 128) == pixel(clean, 560, 110)
                time.sleep(.55)
                wire.sendall(packet(left=True) + packet())
                assert vm.screen() == selected
                wire.sendall(packet(left=True) + packet())
                vm.wait(b"Viewing mouse.txt\n")
                vm.tap("esc")
                vm.wait(HOME)
                assert vm.screen() == selected

                # Clamp motion to the lower-right corner and restore the
                # clipped backing bytes when leaving it.
                for _ in range(4):
                    wire.sendall(packet(127, 127))
                corner = vm.screen()
                assert pixel(corner, 639, 479) == b"\0\0\0"
                wire.sendall(packet(-128, -128))
                assert pixel(vm.screen(), 639, 479) == pixel(clean, 639, 479)

                # Move to the Terminal label and click. Upon returning,
                # COM1 and the saved pointer location are usable again.
                wire.sendall(packet(30, -128) + packet(0, -128) + packet(0, -87))
                wire.sendall(packet(left=True) + packet())
                vm.wait()
                vm.command("desk", marker=HOME)
                wire.sendall(packet(0, 40))
                assert pixel(vm.screen(), 541, 48) == b"\0\0\0"
    assert disk.read_bytes() == original
    print("COM1 mouse selected and opened a file, restored VGA pixels and opened the terminal")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(tmp) / "mouse.img")
