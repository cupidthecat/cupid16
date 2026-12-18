# @file Build and test the bootable Cupid16 IDE image.
CC = ia16-elf-gcc
LD = ia16-elf-ld
CFLAGS = -march=i286 -mcmodel=tiny -Os -std=c89 -pedantic-errors -ffreestanding -Wall -Wextra -Werror -Iinclude
B = build
COMMON = $(B)/bytes.o $(B)/bios.o $(B)/fs.o
KERNEL = $(B)/start.o $(B)/main.o $(B)/document.o $(B)/editor.o $(B)/heap.o \
         $(B)/memory.o $(B)/save.o $(B)/desk.o $(B)/vga.o $(COMMON)
IMAGE = $(B)/cupid16.img
.PHONY: all run test check
all: $(IMAGE) check

$(B):
	mkdir -p $@

$(B)/mbr.bin: boot/mbr.asm | $(B)
	nasm -f bin -l $(B)/mbr.lst $< -o $@

$(B)/bios.o $(B)/vga.o $(B)/memory.o $(B)/bytes.o: $(B)/%.o: boot/%.asm | $(B)
	nasm -f elf32 $< -o $@

$(B)/start.o $(B)/stage.o: boot/start.asm | $(B)
	nasm -f elf32 $(if $(findstring stage,$@),-DLOADER) $< -o $@

vpath %.c kernel boot
$(B)/%.o: %.c $(wildcard include/*.h) | $(B)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/loader.elf: $(B)/stage.o $(B)/loader.o $(COMMON) boot/real.ld
	$(LD) -m elf_i386 -T boot/real.ld --defsym=limit=0x5000 -o $@ $(filter %.o,$^)

$(B)/kernel.elf: $(KERNEL) boot/real.ld
	$(LD) -m elf_i386 -T boot/real.ld --defsym=limit=0xe000 -o $@ $(filter %.o,$^)

$(B)/%.bin: $(B)/%.elf
	ia16-elf-objcopy -O binary $< $@

$(IMAGE): $(B)/mbr.bin $(B)/loader.bin $(B)/kernel.bin tools/image.py
	python3 tools/image.py $@

check: $(B)/loader.elf $(B)/kernel.elf $(B)/mbr.bin
	ia16-elf-size $(B)/loader.elf $(B)/kernel.elf
	python3 tools/check.py

$(B)/heap-test.o: tests/heap.c $(wildcard include/*.h) | $(B)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/heap-test.elf: $(B)/start.o $(B)/heap-test.o $(B)/document.o $(B)/save.o \
                    $(B)/heap.o $(B)/memory.o $(COMMON) boot/real.ld
	$(LD) -m elf_i386 -T boot/real.ld --defsym=limit=0xe000 -o $@ $(filter %.o,$^)

test: all $(B)/heap-test.bin
	python3 tools/check.py heap-test
	python3 tests/boot.py

run: all
	test -e $(B)/work.img || cp $(IMAGE) $(B)/work.img
	qemu-system-i386 -cpu 486 -m 4 -nic none -drive file=$(B)/work.img,format=raw,if=ide,cache=writethrough -boot c
