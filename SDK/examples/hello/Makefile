APP ?= hello
SDK_ROOT ?= ../..
CC16 ?= ia16-elf-gcc
LD16 ?= ia16-elf-ld
PYTHON ?= python3

empty :=
space := $(empty) $(empty)
sdk_path := $(subst $(space),\ ,$(SDK_ROOT))
include $(sdk_path)/target.mk

.PHONY: all
all: $(APP)

$(APP).o: $(APP).c Makefile $(sdk_path)/target.mk
	"$(CC16)" $(TARGET_CFLAGS) -I "$(SDK_ROOT)/include" -MMD -MP -c -o $@ $<

$(APP).elf: $(APP).o $(sdk_path)/lib/crt0.o $(sdk_path)/lib/libc.a $(sdk_path)/lib/app.ld
	"$(LD16)" -m elf_i386 -z noexecstack -T "$(SDK_ROOT)/lib/app.ld" -o $@ "$<" \
		"$(SDK_ROOT)/lib/crt0.o" "$(SDK_ROOT)/lib/libc.a"

$(APP): $(APP).elf $(sdk_path)/tools/build_aout.py
	"$(PYTHON)" "$(SDK_ROOT)/tools/build_aout.py" "$<" "$@"

.DELETE_ON_ERROR:
-include $(APP).d
