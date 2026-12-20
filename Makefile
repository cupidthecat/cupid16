# @file Build and test the bootable Cupid16 IDE image.
CC = ia16-elf-gcc
LD = ia16-elf-ld
PYTHON ?= python3
CFLAGS = -march=i286 -mcmodel=tiny -Os -std=c89 -pedantic-errors -ffreestanding -Wall -Wextra -Werror -Iinclude
B = build
COMMON = $(B)/bytes.o $(B)/bios.o $(B)/fs.o
KERNEL = $(B)/start.o $(B)/main.o $(B)/shell/parse.o $(B)/shell/script.o $(B)/shell/help.o $(B)/native.o $(B)/enter.o \
         $(B)/console.o $(B)/document.o $(B)/editor.o $(B)/heap.o $(B)/memory.o $(B)/save.o \
         $(B)/output.o $(B)/desk.o $(B)/input/mouse.o $(B)/serial_mouse.o $(B)/vga.o $(COMMON)
IMAGE = $(B)/cupid16.img
PROGRAMS = $(B)/wc.c16 $(B)/cat.c16 $(B)/grep.c16 $(B)/as.c16
.PHONY: all run test check
all: $(IMAGE) $(B)/rescue.img check

$(B):
	mkdir -p $@

$(B)/mbr.bin: boot/mbr.asm | $(B)
	nasm -f bin -l $(B)/mbr.lst $< -o $@

$(B)/enter.o: boot/native.asm | $(B)
	nasm -f elf32 $< -o $@

$(B)/bios.o $(B)/vga.o $(B)/memory.o $(B)/bytes.o $(B)/output.o $(B)/serial_mouse.o: $(B)/%.o: boot/%.asm | $(B)
	nasm -f elf32 $< -o $@

$(B)/start.o $(B)/stage.o: boot/start.asm | $(B)
	nasm -f elf32 $(if $(findstring stage,$@),-DLOADER) $< -o $@

vpath %.c kernel boot
$(B)/%.o: %.c $(wildcard include/*.h) | $(B)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/main.o: kernel/shell/shell.h
$(B)/desk.o: kernel/input/mouse.h

$(B)/input:
	mkdir -p $@

$(B)/input/mouse.o: kernel/input/mouse.c kernel/input/mouse.h $(wildcard include/*.h) | $(B)/input
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/shell:
	mkdir -p $@

$(B)/shell/%.o: kernel/shell/%.c kernel/shell/shell.h $(wildcard include/*.h) | $(B)/shell
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/loader.elf: $(B)/stage.o $(B)/loader.o $(COMMON) boot/real.ld
	$(LD) -m elf_i386 -T boot/real.ld --defsym=limit=0x5000 -o $@ $(filter %.o,$^)

$(B)/kernel.elf: $(KERNEL) boot/real.ld
	$(LD) -m elf_i386 -T boot/real.ld --defsym=limit=0xe000 -o $@ $(filter %.o,$^)

$(B)/offline.o: kernel/save.c $(wildcard include/*.h) | $(B)
	$(CC) $(CFLAGS) -DRESCUE -ffunction-sections -fdata-sections -c $< -o $@

$(B)/rescue.elf: $(B)/start.o $(B)/rescue.o $(B)/console.o $(B)/offline.o $(B)/heap.o \
                 $(B)/memory.o $(COMMON) boot/real.ld
	$(LD) --gc-sections -m elf_i386 -T boot/real.ld --defsym=limit=0xe000 -o $@ $(filter %.o,$^)

$(B)/rescue-boot.bin: boot/rescue.asm | $(B)
	nasm -f bin -l $(B)/rescue-boot.lst $< -o $@

$(B)/rescue.img: $(B)/rescue-boot.bin $(B)/rescue.bin $(B)/kernel.bin tools/rescue_image.py tools/image.py
	$(PYTHON) tools/rescue_image.py $@

$(B)/%.bin: $(B)/%.elf
	ia16-elf-objcopy -O binary $< $@

$(B)/wc.o $(B)/cat.o: $(B)/%.o: apps/%.asm apps/input.inc | $(B)
	nasm -f elf32 $< -o $@

$(B)/grep.o: apps/grep.asm | $(B)
	nasm -f elf32 $< -o $@

$(B)/app-start.o: apps/start.asm | $(B)
	nasm -f elf32 $< -o $@

$(B)/as.o: apps/as.c include/native.h | $(B)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/as.elf: $(B)/app-start.o $(B)/as.o apps/native.ld
	$(LD) -m elf_i386 -T apps/native.ld -o $@ $(filter %.o,$^)

$(B)/wc.elf $(B)/cat.elf $(B)/grep.elf: $(B)/%.elf: $(B)/%.o apps/native.ld
	$(LD) -m elf_i386 -T apps/native.ld --defsym=stack_size=1024 -o $@ $(filter %.o,$^)

$(B)/%.c16: $(B)/%.elf
	ia16-elf-objcopy -O binary $< $@

$(IMAGE): $(B)/mbr.bin $(B)/loader.bin $(B)/kernel.bin $(PROGRAMS) apps/hello.asm tools/image.py $(wildcard docs/*.txt)
	$(PYTHON) tools/image.py $@

check: $(B)/loader.elf $(B)/kernel.elf $(B)/rescue.elf $(B)/mbr.bin $(B)/rescue-boot.bin $(PROGRAMS)
	ia16-elf-size $(B)/loader.elf $(B)/kernel.elf $(B)/rescue.elf
	$(PYTHON) tools/check.py
	$(PYTHON) tools/check.py rescue
	$(PYTHON) tools/check.py $(basename $(notdir $(PROGRAMS)))

$(B)/heap-test.o: tests/heap.c $(wildcard include/*.h) | $(B)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/heap-test.elf: $(B)/start.o $(B)/heap-test.o $(B)/document.o $(B)/save.o \
                    $(B)/heap.o $(B)/memory.o $(B)/output.o $(COMMON) boot/real.ld
	$(LD) -m elf_i386 -T boot/real.ld --defsym=limit=0xe000 -o $@ $(filter %.o,$^)

test: all $(B)/heap-test.bin
	$(PYTHON) tools/check.py heap-test
	$(PYTHON) tests/boot.py
	$(PYTHON) tests/mouse.py
	$(PYTHON) tests/rescue.py
	$(PYTHON) tests/update.py
	$(PYTHON) tests/native.py
	$(PYTHON) tests/redirect.py
	$(PYTHON) tests/pipe.py
	$(PYTHON) tests/grep.py
	$(PYTHON) tests/script.py

run: all
	test -e $(B)/work.img || cp $(IMAGE) $(B)/work.img
	qemu-system-i386 -cpu 486 -m 1 -nic none -drive file=$(B)/work.img,format=raw,if=ide,cache=writethrough -boot c
