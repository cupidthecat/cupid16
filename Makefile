NASM ?= nasm
PYTHON ?= python
QEMU ?= qemu-system-i386

.PHONY: all image release debug test run

all: release
image: release
release: out/release/cupid16.img
debug: out/debug/cupid16.img

out/release/kernel.bin: DEBUG_BUILD := 0
out/debug/kernel.bin: DEBUG_BUILD := 1

out/%/kernel.bin: Kernel/entry.asm Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(NASM) -I Include/ -I Kernel/ -DDEBUG_BUILD=$(DEBUG_BUILD) -f bin -l $(@D)/kernel.lst -o $@ $<
	$(NASM) -I Include/ -I Kernel/ -DDEBUG_BUILD=$(DEBUG_BUILD) -M -MP -MF $(@D)/kernel.d -MT $@ $<

out/%/cupid16.img: out/%/kernel.bin Boot/floppy.asm Include/boot.inc Tools/build_floppy.py
	$(PYTHON) Tools/build_floppy.py --nasm "$(NASM)" $< $@

.SECONDARY: out/release/kernel.bin out/debug/kernel.bin
.DELETE_ON_ERROR:
-include out/release/kernel.d out/debug/kernel.d

test: release debug
	$(PYTHON) Tests/boot.py --nasm "$(NASM)" --qemu "$(QEMU)" out/release/cupid16.img out/debug/cupid16.img

run: release
	$(QEMU) -boot order=a -drive file=out/release/cupid16.img,if=floppy,format=raw,readonly=on -serial stdio
