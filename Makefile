NASM ?= nasm
PYTHON ?= python
QEMU ?= qemu-system-i386
DATA_FLOPPY ?=
DATA_FLOPPY_WRITE ?= 0
CC16 ?= ia16-elf-gcc
LD16 ?= ia16-elf-ld
OBJCOPY16 ?= ia16-elf-objcopy
HOST_CC ?= cc

TARGET_CFLAGS := -march=i286 -mtune=i286 -mcmodel=small -mcdecl \
	-std=c11 -Os -ffreestanding -fno-pic -fno-stack-protector \
	-Wall -Wextra -Werror -I Kernel -I FileSystems

.PHONY: all image release debug test run

all: release
image: release
release: out/release/cupid16.img
debug: out/debug/cupid16.img

out/release/entry.o: DEBUG_BUILD := 0
out/debug/entry.o: DEBUG_BUILD := 1

out/%/entry.o: Kernel/entry.asm Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(NASM) -I Include/ -I Kernel/ -DDEBUG_BUILD=$(DEBUG_BUILD) -f elf32 -l $(@D)/kernel.lst -o $@ $<
	$(NASM) -I Include/ -I Kernel/ -DDEBUG_BUILD=$(DEBUG_BUILD) -M -MP -MF $(@D)/entry.d -MT $@ $<

out/%/arena.o: Kernel/arena.c Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(TARGET_CFLAGS) -MMD -MP -c -o $@ $<

out/%/task.o: Kernel/task.c Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(TARGET_CFLAGS) -MMD -MP -c -o $@ $<

out/debug/arena_test.o: Tests/arena.c Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(TARGET_CFLAGS) -MMD -MP -c -o $@ $<

out/debug/task_test.o: Tests/task.c Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(TARGET_CFLAGS) -MMD -MP -c -o $@ $<

out/debug/kernel.elf: out/debug/arena_test.o out/debug/task_test.o
out/%/kernel.elf: out/%/entry.o out/%/arena.o out/%/task.o Build/kernel.ld
	$(LD16) -m elf_i386 -z noexecstack -T Build/kernel.ld -Map=$(@D)/kernel.map -o $@ $(filter %.o,$^)

out/release/kernel.elf: out/release/files.o out/release/minix.o out/release/vfs.o out/release/exec.o out/release/syscall.o
out/debug/kernel.elf: out/debug/files.o out/debug/minix.o out/debug/vfs.o out/debug/exec.o out/debug/syscall.o

out/%/files.o: Kernel/files.c Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(TARGET_CFLAGS) -MMD -MP -c -o $@ $<

out/%/minix.o: FileSystems/minix.c Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(TARGET_CFLAGS) -MMD -MP -c -o $@ $<

out/%/vfs.o: FileSystems/vfs.c Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(TARGET_CFLAGS) -MMD -MP -c -o $@ $<

out/%/exec.o: Kernel/exec.c Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(TARGET_CFLAGS) -MMD -MP -c -o $@ $<

out/%/syscall.o: Kernel/syscall.c Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(TARGET_CFLAGS) -MMD -MP -c -o $@ $<

out/%/kernel.bin: out/%/kernel.elf
	$(OBJCOPY16) -O binary $< $@

out/%/cupid16.img: out/%/kernel.bin Boot/floppy.asm Include/boot.inc Tools/build_floppy.py
	$(PYTHON) Tools/build_floppy.py --nasm "$(NASM)" $< $@

.SECONDARY:
.DELETE_ON_ERROR:
-include $(wildcard out/release/*.d out/debug/*.d)

out/host/minix-test: Tests/minix.c FileSystems/minix.c FileSystems/minix.h FileSystems/vfs.c FileSystems/vfs.h Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I FileSystems -o $@ Tests/minix.c FileSystems/minix.c FileSystems/vfs.c

out/host/app.aout: Tests/app.asm Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(NASM) -f bin -o $@ $<

out/host/file-app.aout: Tests/file_app.asm Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(NASM) -f bin -o $@ $<

test: release debug out/host/minix-test out/host/app.aout out/host/file-app.aout
	$(PYTHON) Tests/boot.py --nasm "$(NASM)" --qemu "$(QEMU)" --minix-check out/host/minix-test --app out/host/app.aout --file-app out/host/file-app.aout out/release/cupid16.img out/debug/cupid16.img

run: release
	$(QEMU) -boot order=a -drive file=out/release/cupid16.img,if=floppy,format=raw,readonly=on \
		$(if $(DATA_FLOPPY),-drive "file=$(DATA_FLOPPY),if=floppy,index=1,format=raw,readonly=$(if $(filter 1,$(DATA_FLOPPY_WRITE)),off,on)") -serial stdio
