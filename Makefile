# @file Build and test the bootable Cupid16 IDE image.
CC = ia16-elf-gcc
LD = ia16-elf-ld
PYTHON ?= python3
CFLAGS = -march=i286 -mcmodel=tiny -Os -std=c89 -pedantic-errors -ffreestanding -Wall -Wextra -Werror -Iinclude
B = build
HEADERS = $(wildcard include/*.h)
COMMON = $(addprefix $(B)/,lib/bytes.o kernel/drivers/bios.o lib/text.o kernel/filesystem/fs.o)
POINTER = $(addprefix $(B)/,kernel/drivers/keyboard.o kernel/drivers/mouse.o kernel/drivers/pointer.o \
          kernel/drivers/serial_mouse.o kernel/shell/text_cells.o kernel/shell/text_pointer.o)
KERNEL = $(addprefix $(B)/,boot/start.o kernel/main.o kernel/shell/parse.o kernel/shell/variables.o kernel/shell/script.o \
         kernel/shell/help.o kernel/program/native.o kernel/program/entry.o kernel/shell/console.o \
         kernel/desktop/document.o kernel/desktop/editor.o kernel/memory/heap.o \
         lib/strings.o kernel/memory/memory.o kernel/desktop/text.o \
         kernel/shell/text_console.o kernel/filesystem/save.o kernel/filesystem/output.o \
         kernel/desktop/desk.o kernel/graphics/pointer.o kernel/graphics/cursor.o \
         kernel/graphics/vga.o) $(POINTER) $(COMMON)
IMAGE = $(B)/cupid16.img
PROGRAMS = $(B)/wc.c16 $(B)/cat.c16 $(B)/grep.c16 $(B)/as.c16 $(B)/cal.c16
.PHONY: all run test check
all: $(IMAGE) $(B)/rescue.img check

$(B):
	mkdir -p $@

$(B)/mbr.bin: boot/mbr.asm | $(B)
	nasm -f bin -l $(B)/mbr.lst $< -o $@

$(B)/boot/stage.o: boot/start.asm
	mkdir -p $(@D)
	nasm -f elf32 -DLOADER $< -o $@

$(B)/%.o: %.asm
	mkdir -p $(@D)
	nasm -f elf32 $< -o $@

$(B)/%.o: %.c $(HEADERS)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/kernel/main.o $(B)/kernel/shell/parse.o $(B)/kernel/shell/variables.o $(B)/kernel/shell/script.o $(B)/kernel/shell/help.o: kernel/shell/shell.h
$(B)/kernel/drivers/pointer.o $(B)/kernel/drivers/mouse.o: kernel/drivers/mouse.h

$(B)/loader.elf: $(B)/boot/stage.o $(B)/boot/loader.o $(COMMON) boot/real.ld
	$(LD) -m elf_i386 -T boot/real.ld --defsym=limit=0x5000 -o $@ $(filter %.o,$^)

$(B)/kernel.elf: $(KERNEL) boot/real.ld
	$(LD) -m elf_i386 -T boot/real.ld --defsym=limit=0xe000 -o $@ $(filter %.o,$^)

$(B)/kernel/filesystem/offline.o: kernel/filesystem/save.c $(HEADERS)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DRESCUE -ffunction-sections -fdata-sections -c $< -o $@

$(B)/rescue.elf: $(addprefix $(B)/,boot/start.o kernel/rescue/main.o kernel/shell/console.o \
                 kernel/filesystem/offline.o kernel/memory/heap.o lib/strings.o \
                 kernel/memory/memory.o kernel/shell/text_console.o) $(POINTER) $(COMMON) boot/real.ld
	$(LD) --gc-sections -m elf_i386 -T boot/real.ld --defsym=limit=0xe000 -o $@ $(filter %.o,$^)

$(B)/rescue-boot.bin: boot/rescue.asm | $(B)
	nasm -f bin -l $(B)/rescue-boot.lst $< -o $@

$(B)/rescue.img: $(B)/rescue-boot.bin $(B)/rescue.bin $(B)/kernel.bin tools/images/rescue_image.py tools/images/image.py
	$(PYTHON) tools/images/rescue_image.py $@

$(B)/%.bin: $(B)/%.elf
	ia16-elf-objcopy -O binary $< $@

$(B)/wc.o $(B)/cat.o: $(B)/%.o: apps/commands/%.asm apps/runtime/input.inc | $(B)
	nasm -f elf32 $< -o $@

$(B)/grep.o: apps/commands/grep.asm | $(B)
	nasm -f elf32 $< -o $@

$(B)/app-start.o: apps/runtime/start.asm | $(B)
	nasm -f elf32 $< -o $@

$(B)/as.o: apps/commands/as.c include/native.h | $(B)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/as.elf: $(B)/app-start.o $(B)/as.o apps/runtime/native.ld
	$(LD) -m elf_i386 -T apps/runtime/native.ld -o $@ $(filter %.o,$^)

$(B)/cal.elf: $(B)/apps/commands/cal.o $(B)/apps/runtime/rtc.o apps/runtime/native.ld
	$(LD) -m elf_i386 -T apps/runtime/native.ld --defsym=stack_size=1024 -o $@ $(filter %.o,$^)

$(B)/wc.elf $(B)/cat.elf $(B)/grep.elf: $(B)/%.elf: $(B)/%.o apps/runtime/native.ld
	$(LD) -m elf_i386 -T apps/runtime/native.ld --defsym=stack_size=1024 -o $@ $(filter %.o,$^)

$(B)/%.c16: $(B)/%.elf
	ia16-elf-objcopy -O binary $< $@

$(IMAGE): $(B)/mbr.bin $(B)/loader.bin $(B)/kernel.bin $(PROGRAMS) apps/examples/hello.asm apps/examples/build-hello.sh tools/images/image.py $(wildcard docs/guest/*.txt)
	$(PYTHON) tools/images/image.py $@

check: $(B)/loader.elf $(B)/kernel.elf $(B)/rescue.elf $(B)/mbr.bin $(B)/rescue-boot.bin $(PROGRAMS)
	ia16-elf-size $(B)/loader.elf $(B)/kernel.elf $(B)/rescue.elf
	$(PYTHON) tools/verify/check.py
	$(PYTHON) tools/verify/check.py rescue
	$(PYTHON) tools/verify/check.py $(basename $(notdir $(PROGRAMS)))

$(B)/heap-test.o: tests/fixtures/heap.c $(HEADERS) | $(B)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/heap-test.elf: $(addprefix $(B)/,boot/start.o heap-test.o kernel/desktop/document.o \
                    kernel/filesystem/save.o kernel/memory/heap.o lib/strings.o kernel/memory/memory.o \
                    kernel/desktop/text.o kernel/filesystem/output.o) $(COMMON) boot/real.ld
	$(LD) -m elf_i386 -T boot/real.ld --defsym=limit=0xe000 -o $@ $(filter %.o,$^)

test: all $(B)/heap-test.bin
	$(PYTHON) tools/verify/check.py heap-test
	$(PYTHON) tests/qemu/boot.py
	$(PYTHON) tests/qemu/mouse.py
	$(PYTHON) tests/qemu/rescue.py
	$(PYTHON) tests/qemu/update.py
	$(PYTHON) tests/qemu/native.py
	$(PYTHON) tests/qemu/redirect.py
	$(PYTHON) tests/qemu/pipe.py
	$(PYTHON) tests/qemu/grep.py
	$(PYTHON) tests/qemu/script.py
	$(PYTHON) tests/qemu/cal.py

run: all
	test -e $(B)/work.img || cp $(IMAGE) $(B)/work.img
	qemu-system-i386 -cpu 486 -m 1 -nic none -drive file=$(B)/work.img,format=raw,if=ide,cache=writethrough -boot c
