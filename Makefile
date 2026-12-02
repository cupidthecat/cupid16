NASM ?= nasm
PYTHON ?= python
QEMU ?= qemu-system-i386
DATA_FLOPPY ?=
DATA_FLOPPY_WRITE ?= 0
HARD_DISK_DEVICE = ide-hd,drive=system,cyls=615,heads=4,secs=17,bios-chs-trans=none
DATA_FLOPPY_DRIVE = -drive "file=$(DATA_FLOPPY),if=floppy,index=1,format=raw,readonly=$(if $(filter 1,$(DATA_FLOPPY_WRITE)),off,on)"
CC16 ?= ia16-elf-gcc
LD16 ?= ia16-elf-ld
OBJCOPY16 ?= ia16-elf-objcopy
READELF16 ?= ia16-elf-readelf
AR16 ?= ia16-elf-ar
HOST_CC ?= cc
NATIVE_PROGRAMS := cat sh ls mkdir rmdir rm ln mv date touch mount umount fat textedit hexview desktop iconedit clipbook deskcount deskpalette deskcontrols
NATIVE_BINARIES := $(addprefix out/apps/,$(NATIVE_PROGRAMS))
SYSTEM_PROGRAMS := $(foreach app,$(NATIVE_PROGRAMS),--program out/apps/$(app) /bin/$(app))
APP_MANIFESTS := $(wildcard Installed/usr/share/apps/*)
SYSTEM_MANIFESTS := $(foreach file,$(APP_MANIFESTS),--file $(file) /usr/share/apps/$(notdir $(file)))
SPRITE_SOURCES := $(addprefix SDK/examples/resources/,icons.json folder.json pointer.json)
RESOURCE_TOOLS := Tools/build_resources.py Tools/build_font.py Tools/build_sprite.py
CONTROL_EXAMPLE := SDK/examples/controls
CONTROL_STRINGS := $(addprefix $(CONTROL_EXAMPLE)/,strings.json options.txt)
SYSTEM_ASSETS := out/resources/icons.c16r out/resources/controls.c16r
SYSTEM_ASSET_FILES := $(foreach asset,$(SYSTEM_ASSETS),--file $(asset) /usr/share/$(notdir $(asset)))
SYSTEM_IMAGE_INPUTS := Boot/minix.asm Include/boot.inc Include/disk_chs.inc Tools/build_minix.py \
                       Installed/etc/motd $(APP_MANIFESTS) $(NATIVE_BINARIES) $(SYSTEM_ASSETS) Makefile

include SDK/target.mk
KERNEL_CFLAGS := $(TARGET_CFLAGS) -I Kernel -I FileSystems
APP_CFLAGS := $(TARGET_CFLAGS) -I LibC/include
KERNEL_MOUSE_DIR := Input/Mouse

.PHONY: all image release debug sdk apps system desktop-system test run run-system run-system-legacy hard-disk run-hard-disk

all: release
image: release
release: out/release/cupid16.img
debug: out/debug/cupid16.img
SDK_HEADERS := $(wildcard LibC/include/*.h LibC/include/sys/*.h)
SDK_ARCHIVE := out/sdk/cupid16-sdk.zip

sdk: $(SDK_ARCHIVE)

$(SDK_ARCHIVE): out/sdk/crt0.o out/sdk/libc.a $(SDK_HEADERS) LibC/include LibC/include/sys \
                .clang-format Tools/build_sdk.py Tools/build_aout.py $(RESOURCE_TOOLS) \
                Resources/Fonts/console.glyphs Build/app.ld SDK/README.md SDK/examples/resources/font.json $(SPRITE_SOURCES) \
                SDK/VERSION SDK/target.mk SDK/Doxyfile SDK/examples/hello/hello.c SDK/examples/hello/Makefile \
                SDK/examples/windows/windows.c SDK/examples/windows/Makefile \
                Installed/usr/share/apps/window-color Installed/usr/share/apps/window-count \
                $(CONTROL_EXAMPLE)/controls.c $(CONTROL_EXAMPLE)/Makefile $(CONTROL_STRINGS) \
                Installed/usr/share/apps/window-widgets \
                Tools/install-ia16.sh Makefile
	$(PYTHON) Tools/build_sdk.py $@ $(SDK_HEADERS)

apps: $(NATIVE_BINARIES)
system: release out/release/system.img out/system/root.img
hard-disk: out/release/hard-disk.img
desktop-system: out/release/desktop-system.img out/release/desktop-hard-disk.img

out/resources/icons.c16r: $(SPRITE_SOURCES) $(RESOURCE_TOOLS) Makefile
	$(PYTHON) Tools/build_resources.py $< $@

out/resources/controls.c16r: $(CONTROL_STRINGS) $(RESOURCE_TOOLS) Makefile
	$(PYTHON) Tools/build_resources.py $< $@

out/system/root.img: Tools/build_minix.py Installed/etc/motd $(APP_MANIFESTS) $(NATIVE_BINARIES) $(SYSTEM_ASSETS) Makefile
	$(PYTHON) Tools/build_minix.py --file Installed/etc/motd /etc/motd \
		$(SYSTEM_MANIFESTS) $(SYSTEM_ASSET_FILES) $(SYSTEM_PROGRAMS) $@

define build_system_image
$(PYTHON) Tools/build_minix.py --nasm "$(NASM)" $(1) --kernel $< \
	--file Installed/etc/motd /etc/motd --file $(2) /etc/boot.conf $(SYSTEM_MANIFESTS) $(SYSTEM_ASSET_FILES) $(SYSTEM_PROGRAMS) $@
endef

out/%/system.img: out/%/kernel.bin $(SYSTEM_IMAGE_INPUTS) Installed/etc/boot.conf
	$(call build_system_image,,Installed/etc/boot.conf)

out/%/hard-disk.img: out/%/kernel.bin Boot/mbr.asm $(SYSTEM_IMAGE_INPUTS) Installed/etc/boot.conf
	$(call build_system_image,--hard-disk,Installed/etc/boot.conf)

out/%/desktop-system.img: out/%/kernel.bin $(SYSTEM_IMAGE_INPUTS) Installed/etc/boot-desktop.conf
	$(call build_system_image,,Installed/etc/boot-desktop.conf)

out/%/desktop-hard-disk.img: out/%/kernel.bin Boot/mbr.asm $(SYSTEM_IMAGE_INPUTS) Installed/etc/boot-desktop.conf
	$(call build_system_image,--hard-disk,Installed/etc/boot-desktop.conf)

out/system/hard-disk-session.img: | out/release/hard-disk.img
	$(PYTHON) -c "from pathlib import Path; from shutil import copyfile; Path('$(@D)').mkdir(parents=True, exist_ok=True); copyfile('$|', '$@')"

out/system/boot-session.img: | out/release/system.img
	$(PYTHON) -c "from pathlib import Path; from shutil import copyfile; Path('$(@D)').mkdir(parents=True, exist_ok=True); copyfile('$|', '$@')"

out/system/session.img: | out/system/root.img
	$(PYTHON) -c "from shutil import copyfile; copyfile('$|', '$@')"

out/release/entry.o: DEBUG_BUILD := 0
out/debug/entry.o: DEBUG_BUILD := 1

out/%/entry.o: Kernel/entry.asm Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(NASM) -I Include/ -I Kernel/ -DDEBUG_BUILD=$(DEBUG_BUILD) -f elf32 -l $(@D)/kernel.lst -o $@ $<
	$(NASM) -I Include/ -I Kernel/ -DDEBUG_BUILD=$(DEBUG_BUILD) -M -MP -MF $(@D)/entry.d -MT $@ $<

out/%/arena.o: Kernel/arena.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/task.o: Kernel/task.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/debug/arena_test.o: Tests/arena.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/debug/task_test.o: Tests/task.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

KERNEL_OBJECTS = entry.o arena.o task.o $(1) video.o Video/transfer.o $(KERNEL_MOUSE_DIR)/mouse.o \
                 $(KERNEL_MOUSE_DIR)/mouse_packet.o files.o minix.o minix_disk.o minix_path.o \
                 vfs.o Storage/mount.o Storage/root_disk.o Storage/fat.o Storage/names.o Storage/vfs_fat.o \
                 exec.o process.o Events/timers.o Resources/cache.o Clipboard/clipboard.o pipe.o syscall.o tty.o power.o rtc.o

out/%/Events/timers.o: Kernel/Events/timers.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/Resources/cache.o: Kernel/Resources/cache.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/Clipboard/clipboard.o: Kernel/Clipboard/clipboard.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

define link_kernel
out/$(1)/kernel.elf out/$(1)/kernel.map &: $(addprefix out/$(1)/,$(call KERNEL_OBJECTS,$(2))) Build/kernel.ld
	$$(LD16) -m elf_i386 -z noexecstack -T Build/kernel.ld -Map=out/$(1)/kernel.map \
		-o out/$(1)/kernel.elf $$(filter %.o,$$^)
endef

$(eval $(call link_kernel,release))
$(eval $(call link_kernel,debug,arena_test.o task_test.o))

out/%/files.o: Kernel/files.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/minix.o: FileSystems/minix.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/minix_disk.o: FileSystems/minix_disk.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/minix_path.o: FileSystems/minix_path.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/vfs.o: FileSystems/vfs.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/Storage/mount.o: Kernel/Storage/mount.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/Storage/root_disk.o: Kernel/Storage/root_disk.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

define compile_kernel_fat
out/%/Storage/$(1).o: FileSystems/Fat/$(1).c Makefile SDK/target.mk
	$$(PYTHON) -c "from pathlib import Path; Path('$$(@D)').mkdir(parents=True, exist_ok=True)"
	$$(CC16) $$(KERNEL_CFLAGS) -MMD -MP -c -o $$@ $$<
endef
$(foreach object,fat names vfs_fat,$(eval $(call compile_kernel_fat,$(object))))

out/%/exec.o: Kernel/exec.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/process.o: Kernel/process.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/pipe.o: Kernel/pipe.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/syscall.o: Kernel/syscall.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/tty.o: Kernel/tty.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/rtc.o: Kernel/rtc.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/power.o: Kernel/power.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/Video/transfer.o: Kernel/Video/transfer.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/video.o: Kernel/video.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/$(KERNEL_MOUSE_DIR)/mouse.o: Kernel/$(KERNEL_MOUSE_DIR)/mouse.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<

out/%/$(KERNEL_MOUSE_DIR)/mouse_packet.o: Kernel/$(KERNEL_MOUSE_DIR)/mouse_packet.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(KERNEL_CFLAGS) -MMD -MP -c -o $@ $<
out/%/kernel.bin: out/%/kernel.elf
	$(OBJCOPY16) -O binary $< $@

out/%/cupid16.img: out/%/kernel.bin Boot/floppy.asm Include/boot.inc Tools/build_floppy.py
	$(PYTHON) Tools/build_floppy.py --nasm "$(NASM)" $< $@

.SECONDARY:
.DELETE_ON_ERROR:
-include $(wildcard out/release/*.d out/debug/*.d out/release/$(KERNEL_MOUSE_DIR)/*.d \
                    out/debug/$(KERNEL_MOUSE_DIR)/*.d out/release/Video/*.d out/debug/Video/*.d \
                    out/release/Events/*.d out/debug/Events/*.d out/release/Resources/*.d out/debug/Resources/*.d \
                    out/sdk/*.d out/apps/*.d out/apps/iconedit-obj/*.d out/apps/clipbook-obj/*.d \
                    out/apps/desktop-obj/*.d out/apps/desktop-obj/*/*.d out/host/*.d)

out/sdk/crt0.o out/sdk/syscalls.o out/sdk/video_syscalls.o out/sdk/event_timer.o out/sdk/resource_syscalls.o out/sdk/clipboard_syscalls.o out/sdk/memory.o: out/sdk/%.o: LibC/%.asm Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(NASM) -I Include/ -f elf32 -o $@ $<
	$(NASM) -I Include/ -f elf32 -M -MP -MF $(@:.o=.d) -MT $@ $<

out/sdk/seek.o out/sdk/break.o out/sdk/heap.o out/sdk/exec.o out/sdk/process.o out/sdk/time.o out/sdk/directory.o out/sdk/string.o out/sdk/resource.o out/sdk/clipboard.o out/sdk/desktop.o out/sdk/graphics.o out/sdk/graphics_line.o out/sdk/graphics_curve.o out/sdk/graphics_polygon.o out/sdk/graphics_bitmap.o out/sdk/graphics_text.o out/sdk/graphics_sprite.o out/sdk/graphics_bmp.o: out/sdk/%.o: LibC/%.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/sdk/default_font.c: Tools/build_font.py Resources/Fonts/console.glyphs Makefile
	$(PYTHON) Tools/build_font.py Resources/Fonts/console.glyphs $@

out/sdk/default_font.o: out/sdk/default_font.c Makefile SDK/target.mk
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

DOCUMENT_OBJECTS := $(addprefix out/sdk/document_,store.o store_io.o file_io.o filter.o)
UI_OBJECTS := $(addprefix out/sdk/ui_,layout.o edit.o dispatch.o paint.o dialogs.o)

$(DOCUMENT_OBJECTS): out/sdk/document_%.o: LibC/Documents/%.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

$(UI_OBJECTS): out/sdk/ui_%.o: LibC/UI/%.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/sdk/libc.a: out/sdk/syscalls.o out/sdk/video_syscalls.o out/sdk/event_timer.o out/sdk/resource_syscalls.o out/sdk/clipboard_syscalls.o out/sdk/seek.o out/sdk/break.o out/sdk/heap.o out/sdk/exec.o out/sdk/memory.o out/sdk/process.o out/sdk/time.o out/sdk/directory.o out/sdk/string.o out/sdk/resource.o out/sdk/clipboard.o out/sdk/desktop.o out/sdk/graphics.o out/sdk/graphics_line.o out/sdk/graphics_curve.o out/sdk/graphics_polygon.o out/sdk/graphics_bitmap.o out/sdk/graphics_text.o out/sdk/graphics_sprite.o out/sdk/graphics_bmp.o out/sdk/default_font.o $(DOCUMENT_OBJECTS) $(UI_OBJECTS)
	$(AR16) rcsD $@ $^

out/apps/cat.o out/apps/ls.o out/apps/rm.o out/apps/ln.o out/apps/mv.o out/apps/touch.o out/apps/date.o: out/apps/%.o: Apps/%.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/apps/rmdir.o: DIRECTORY_FLAGS := -DREMOVE_DIRECTORY
out/apps/mkdir.o out/apps/rmdir.o: Apps/directory.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) $(DIRECTORY_FLAGS) -MMD -MP -c -o $@ $<

out/apps/umount.o: MOUNT_FLAGS := -DDETACH_VOLUME
out/apps/mount.o out/apps/umount.o: Apps/mount.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) $(MOUNT_FLAGS) -MMD -MP -c -o $@ $<

out/apps/sh-main.o out/apps/sh-parse.o out/apps/sh-vars.o: out/apps/sh-%.o: Apps/Shell/%.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/apps/fat-main.o: Apps/Fat/main.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -I FileSystems/Fat -MMD -MP -c -o $@ $<

out/apps/fat-fat.o out/apps/fat-names.o out/apps/fat-write.o: out/apps/fat-%.o: FileSystems/Fat/%.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

DESKTOP_OBJECTS := $(addprefix out/apps/desktop-obj/,main.o Files/files.o Files/dialog.o Files/transfer.o Files/search.o Files/trash.o \
                    Controls/text_field.o Clock/dial.o Windows/bounds.o Windows/clients.o Processes/channel.o Documents/catalog.o Documents/session.o \
                    Documents/host.o Transfer/files_clipboard.o)

out/apps/hexview.o: DOCUMENT_FLAGS := -DDOCUMENT_HEX
out/apps/textedit.o out/apps/hexview.o: Apps/Documents/editor.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) $(DOCUMENT_FLAGS) -MMD -MP -c -o $@ $<

out/apps/deskpalette.o: WINDOW_SAMPLE_FLAGS := -DPALETTE=1
out/apps/deskcount.o out/apps/deskpalette.o: SDK/examples/windows/windows.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) $(WINDOW_SAMPLE_FLAGS) -MMD -MP -c -o $@ $<

out/apps/deskcontrols.o: $(CONTROL_EXAMPLE)/controls.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

$(DESKTOP_OBJECTS): out/apps/desktop-obj/%.o: Apps/Desktop/%.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

ICON_EDITOR_OBJECTS := $(addprefix out/apps/iconedit-obj/,main.o document.o view.o convert.o)

$(ICON_EDITOR_OBJECTS): out/apps/iconedit-obj/%.o: Apps/IconEditor/%.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

CLIP_BOOK_OBJECTS := $(addprefix out/apps/clipbook-obj/,main.o book.o view.o)

$(CLIP_BOOK_OBJECTS): out/apps/clipbook-obj/%.o: Apps/ClipBook/%.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/libc-app.o: Tests/libc_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/pipe-app.o: Tests/pipe_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/write-app.o: Tests/write_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/dir-app.o: Tests/dir_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/mount-app.o: Tests/mount_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/fat-mount-app.o: Tests/fat_mount_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/video-redraw.o: Tests/video_redraw.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/video-app.o: Tests/video_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/timer-app.o: Tests/timer_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/resource-app.o: Tests/resource_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/sprite-app.o: Tests/sprite_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/document-store-app.o: Tests/document_store_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/document-filter-app.o: Tests/document_filter_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/clipboard-app.o: Tests/clipboard_app.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/window-fault.o: Tests/window_fault.c Makefile SDK/target.mk
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(CC16) $(APP_CFLAGS) -MMD -MP -c -o $@ $<

out/host/libc-app.elf out/host/pipe-app.elf out/host/write-app.elf out/host/dir-app.elf out/host/mount-app.elf out/host/fat-mount-app.elf out/host/video-app.elf out/host/video-redraw.elf out/host/timer-app.elf out/host/resource-app.elf out/host/sprite-app.elf out/host/document-store-app.elf out/host/document-filter-app.elf out/host/clipboard-app.elf out/host/window-fault.elf: %.elf: %.o out/sdk/crt0.o out/sdk/libc.a Build/app.ld
	$(LD16) -m elf_i386 -z noexecstack -T Build/app.ld -o $@ $(filter %.o,$^) $(filter %.a,$^)

out/host/mount-app.elf: out/apps/desktop-obj/Files/transfer.o out/apps/desktop-obj/Files/files.o out/apps/desktop-obj/Files/trash.o
out/host/timer-app.elf: out/release/Events/timers.o

sh_objects := out/apps/sh-main.o out/apps/sh-parse.o out/apps/sh-vars.o
fat_objects := out/apps/fat-main.o out/apps/fat-fat.o out/apps/fat-names.o out/apps/fat-write.o
desktop_objects := $(DESKTOP_OBJECTS)
iconedit_objects := $(ICON_EDITOR_OBJECTS) out/apps/desktop-obj/Controls/text_field.o
clipbook_objects := $(CLIP_BOOK_OBJECTS) out/apps/desktop-obj/Controls/text_field.o

define link_program
out/apps/$(1).elf out/apps/$(1).map &: $(or $($(1)_objects),out/apps/$(1).o) out/sdk/crt0.o out/sdk/libc.a Build/app.ld
	$$(LD16) -m elf_i386 -z noexecstack -T Build/app.ld -Map=out/apps/$(1).map \
		-o out/apps/$(1).elf $$(filter %.o %.a,$$^)
endef
$(foreach app,$(NATIVE_PROGRAMS),$(eval $(call link_program,$(app))))

# The desktop allocates short-lived directory streams and exec arguments on its heap.
out/apps/desktop: private APP_IMAGE_FLAGS := --heap-bytes 1024
$(NATIVE_BINARIES): %: %.elf Tools/build_aout.py Makefile
	$(PYTHON) Tools/build_aout.py $< $@ $(APP_IMAGE_FLAGS)

IMAGE_NAMES := cupid16.img system.img hard-disk.img desktop-system.img desktop-hard-disk.img
APP_ELFS := $(addsuffix .elf,$(NATIVE_BINARIES))
APP_MAPS := $(addsuffix .map,$(NATIVE_BINARIES))

.PHONY: distribution
distribution: out/debug/manifest.json out/release/manifest.json

out/%/segments.txt: out/%/kernel.elf $(APP_ELFS)
	$(READELF16) --wide --program-headers $^ > $@

out/%/manifest.json: $(addprefix out/%/,$(IMAGE_NAMES)) out/%/kernel.bin out/%/kernel.elf \
                     out/%/kernel.map out/%/segments.txt out/system/root.img $(SDK_ARCHIVE) $(SYSTEM_ASSETS) \
                     $(NATIVE_BINARIES) $(APP_ELFS) $(APP_MAPS) Tools/build_manifest.py
	$(PYTHON) Tools/build_manifest.py $@ $(filter-out %.py,$^)

out/host/libc-app.aout out/host/pipe-app.aout out/host/write-app.aout out/host/dir-app.aout out/host/mount-app.aout out/host/fat-mount-app.aout out/host/video-app.aout out/host/video-redraw.aout out/host/timer-app.aout out/host/resource-app.aout out/host/sprite-app.aout out/host/document-store-app.aout out/host/document-filter-app.aout out/host/clipboard-app.aout out/host/window-fault.aout: %.aout: %.elf Tools/build_aout.py
	$(PYTHON) Tools/build_aout.py $< $@

out/host/minix-test: Tests/minix.c FileSystems/minix.c FileSystems/minix_disk.c FileSystems/minix_disk.h FileSystems/minix_path.c FileSystems/minix.h FileSystems/minix_internal.h FileSystems/vfs.c FileSystems/vfs.h Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I FileSystems -o $@ $(filter %.c,$^)

out/host/app.aout: Tests/app.asm Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(NASM) -f bin -o $@ $<

out/host/file-app.aout: Tests/file_app.asm Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(NASM) -f bin -o $@ $<

out/host/rtc-test: Tests/rtc.c Kernel/rtc.c Kernel/rtc.h Include/calendar.h Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I Kernel -o $@ $(filter %.c,$^)

out/host/fat-write-test: Tests/fat_write.c FileSystems/Fat/fat.c FileSystems/Fat/names.c FileSystems/Fat/write.c FileSystems/Fat/fat.h FileSystems/Fat/fat_internal.h Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I FileSystems/Fat -o $@ $(filter %.c,$^)

out/host/graphics-test: Tests/graphics.c LibC/graphics.c LibC/graphics_line.c LibC/graphics_curve.c LibC/graphics_polygon.c LibC/graphics_bitmap.c LibC/graphics_text.c LibC/graphics_internal.h LibC/include/graphics.h LibC/include/sys/video.h Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -idirafter LibC/include -o $@ $(filter %.c,$^)

out/host/mouse-test: Tests/mouse.c Kernel/$(KERNEL_MOUSE_DIR)/mouse_packet.c \
                   Kernel/$(KERNEL_MOUSE_DIR)/mouse_packet.h LibC/include/sys/video.h Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I Kernel -o $@ $(filter %.c,$^)

AUDIT_PROBES := $(addprefix out/host/,app.aout file-app.aout libc-app.aout pipe-app.aout write-app.aout dir-app.aout mount-app.aout fat-mount-app.aout video-app.aout video-redraw.aout timer-app.aout resource-app.aout sprite-app.aout document-store-app.aout document-filter-app.aout clipboard-app.aout window-fault.aout)

.PHONY: audit
audit: system hard-disk debug out/debug/system.img out/debug/hard-disk.img $(AUDIT_PROBES) sdk
	$(PYTHON) Tests/audit_cpu.py
	$(PYTHON) Tools/audit_cpu.py --nasm "$(NASM)" --ar "$(AR16)" --build out/debug --build out/release \
		--startup out/sdk/crt0.o --library out/sdk/libc.a $(NATIVE_BINARIES) $(AUDIT_PROBES)

.PHONY: test-host test-video test-timers test-resources test-icon-editor test-document-store test-document-filters test-clipboard test-clip-book test-desktop-clients test-graphical-controls test-desktop-release test-desktop-debug test-fat test-mounts test-boot test-minix test-programs test-sdk
test: audit test-boot test-minix test-desktop-release test-desktop-debug test-programs test-fat test-mounts test-video test-timers test-resources test-icon-editor test-document-store test-document-filters test-clipboard test-clip-book test-desktop-clients test-graphical-controls test-sdk test-host

out/host/root-disk-test: Tests/root_disk.c Kernel/Storage/root_disk.c Kernel/Storage/root_disk.h Kernel/arena.h Makefile
	$(PYTHON) -c "from pathlib import Path; Path('$(@D)').mkdir(parents=True, exist_ok=True)"
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I Kernel -o $@ $(filter %.c,$^)

test-host: out/host/rtc-test out/host/graphics-test out/host/mouse-test out/host/root-disk-test
	out/host/rtc-test
	out/host/graphics-test
	out/host/mouse-test
	out/host/root-disk-test
	$(PYTHON) Tests/font_resource.py

test-video: release debug out/host/video-app.aout
	$(PYTHON) Tests/video.py --qemu "$(QEMU)" --program out/host/video-app.aout \
		out/release/cupid16.img out/debug/cupid16.img

test-timers: release debug out/host/timer-app.aout
	$(PYTHON) Tests/event_timers.py --qemu "$(QEMU)" --program out/host/timer-app.aout \
		out/release/cupid16.img out/debug/cupid16.img

test-resources: release debug out/host/resource-app.aout
	$(PYTHON) Tests/resources.py --qemu "$(QEMU)" --program out/host/resource-app.aout \
		out/release/cupid16.img out/debug/cupid16.img

test-icon-editor: release debug out/release/hard-disk.img out/host/sprite-app.aout
	$(PYTHON) Tests/icon_editor.py --qemu "$(QEMU)" --program out/host/sprite-app.aout \
		--system out/release/hard-disk.img out/release/cupid16.img out/debug/cupid16.img

test-document-store: out/release/kernel.bin out/debug/kernel.bin out/host/document-store-app.aout
	$(PYTHON) Tests/document_store.py --qemu "$(QEMU)" --nasm "$(NASM)" --program out/host/document-store-app.aout \
		out/release/kernel.bin out/debug/kernel.bin

test-document-filters: out/release/kernel.bin out/debug/kernel.bin out/apps/sh out/apps/iconedit out/host/document-filter-app.aout
	$(PYTHON) Tests/document_filters.py --qemu "$(QEMU)" --nasm "$(NASM)" --program out/host/document-filter-app.aout \
		out/release/kernel.bin out/debug/kernel.bin

test-clipboard: release debug out/release/hard-disk.img out/host/clipboard-app.aout
	$(PYTHON) Tests/desktop_clipboard.py --qemu "$(QEMU)" --program out/host/clipboard-app.aout \
		--system out/release/hard-disk.img out/release/cupid16.img out/debug/cupid16.img

test-clip-book: out/release/hard-disk.img out/release/cupid16.img
	$(PYTHON) Tests/clip_book.py --qemu "$(QEMU)" --system out/release/hard-disk.img \
		--floppy out/release/cupid16.img --program out/apps/clipbook --shell out/apps/sh

test-desktop-clients: out/release/hard-disk.img out/debug/kernel.bin out/host/window-fault.aout
	$(PYTHON) Tests/desktop_clients.py --qemu "$(QEMU)" --system out/release/hard-disk.img \
		--kernel out/debug/kernel.bin --desktop out/apps/desktop --shell out/apps/sh \
		--counter out/apps/deskcount --probe out/host/window-fault.aout

test-graphical-controls: out/release/hard-disk.img
	$(PYTHON) Tests/graphical_controls.py --qemu "$(QEMU)" out/release/hard-disk.img

test-desktop-release test-desktop-debug: test-desktop-%: out/%/desktop-system.img out/%/desktop-hard-disk.img out/%/system.img out/%/hard-disk.img
	$(PYTHON) Tests/desktop.py --nasm "$(NASM)" --qemu "$(QEMU)" \
		--startup-floppy out/$*/desktop-system.img --startup-hard-disk out/$*/desktop-hard-disk.img \
		out/$*/system.img
	$(PYTHON) Tests/desktop_interaction.py --qemu "$(QEMU)" out/$*/system.img
	$(PYTHON) Tests/desktop_file_actions.py --qemu "$(QEMU)" out/$*/system.img
	$(PYTHON) Tests/desktop_file_transfers.py --nasm "$(NASM)" --qemu "$(QEMU)" out/$*/system.img
	$(PYTHON) Tests/desktop_find.py --nasm "$(NASM)" --qemu "$(QEMU)" out/$*/system.img
	$(PYTHON) Tests/desktop_documents.py --qemu "$(QEMU)" out/$*/hard-disk.img
	$(PYTHON) Tests/desktop_trash.py --qemu "$(QEMU)" out/$*/hard-disk.img

test-fat: out/release/system.img out/debug/system.img out/release/hard-disk.img out/host/fat-write-test out/host/fat-mount-app.aout
	$(PYTHON) Tests/fat_media.py --qemu "$(QEMU)" --hard-disk out/release/hard-disk.img --fault-check out/host/fat-write-test \
		--mount-probe out/host/fat-mount-app.aout out/release/system.img out/debug/system.img

test-mounts: out/release/system.img out/debug/system.img out/host/mount-app.aout
	$(PYTHON) Tests/native_mounts.py --qemu "$(QEMU)" --probe out/host/mount-app.aout \
		out/release/system.img out/debug/system.img

test-boot test-minix test-programs: system hard-disk debug out/debug/system.img out/debug/hard-disk.img \
                                   $(AUDIT_PROBES) out/host/minix-test
	$(PYTHON) Tests/boot.py --suite $(@:test-%=%) --nasm "$(NASM)" --qemu "$(QEMU)" --minix-check out/host/minix-test \
		--app out/host/app.aout --file-app out/host/file-app.aout --cat out/apps/cat --sh out/apps/sh --ls out/apps/ls \
		--libc-app out/host/libc-app.aout --pipe-app out/host/pipe-app.aout --write-app out/host/write-app.aout \
		--dir-app out/host/dir-app.aout --mkdir out/apps/mkdir --rmdir out/apps/rmdir --system-root out/system/root.img \
		--system-release out/release/system.img --system-debug out/debug/system.img \
		--hard-disk-release out/release/hard-disk.img --hard-disk-debug out/debug/hard-disk.img \
		out/release/cupid16.img out/debug/cupid16.img

test-sdk: sdk release debug
	$(PYTHON) Tests/sdk.py --make "$(MAKE)" --cc "$(CC16)" --ld "$(LD16)" --qemu "$(QEMU)" \
		$(SDK_ARCHIVE) out/release/cupid16.img out/debug/cupid16.img

run: release
	$(QEMU) -boot order=a -drive file=out/release/cupid16.img,if=floppy,format=raw,readonly=on \
		$(if $(DATA_FLOPPY),$(DATA_FLOPPY_DRIVE)) -serial stdio

run-system: out/system/boot-session.img
	$(QEMU) -boot order=a -drive file=$<,if=floppy,format=raw -serial stdio

run-system-legacy: release out/system/session.img
	$(MAKE) run DATA_FLOPPY=out/system/session.img DATA_FLOPPY_WRITE=1

run-hard-disk: out/system/hard-disk-session.img
	$(QEMU) -boot order=c -drive file=$<,if=none,id=system,format=raw -device $(HARD_DISK_DEVICE) -serial stdio
