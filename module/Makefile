# SPDX-License-Identifier: GPL-2.0-only
# kaiibo (formerly nfp-probe): build/subsdk9, an NSO that kaiHEN's LayeredFS adds to one game
# (sdmc:/kaihen/contents/<program id>/exefs/subsdk9). After KaiCheat's Makefile.
DEVKITPRO ?= /opt/devkitpro
LIBOUNCE ?= $(DEVKITPRO)/libounce
include $(LIBOUNCE)/switch2_cpu.mk
PREFIX := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-
OUT := build
VERSION := 0.9.0

OBJECTS := $(addprefix $(OUT)/,crt0.o stubs.o main.o util.o log.o ro.o fs.o modules.o hook.o amiibo.o)

ARCH := $(SWITCH2_CPU) -mtp=soft -fPIC -ffixed-x18
CFLAGS := $(ARCH) -std=gnu11 -O2 -Wall -Wextra -Werror -fvisibility=hidden \
    -ffunction-sections -fdata-sections -fno-stack-protector -fno-builtin \
    -fno-tree-loop-distribute-patterns -fno-asynchronous-unwind-tables -MMD -MP \
    -D__SWITCH__ -D__SWITCH2__ -DNP_VERSION='"$(VERSION)"' -I$(LIBOUNCE)/include -Iinclude
SHARED := $(PREFIX)gcc $(ARCH) -nostartfiles -nostdlib -shared -Wl,--gc-sections -Wl,-z,text \
    -Wl,--build-id=sha1 -Wl,-Bsymbolic -Wl,--exclude-libs=ALL

all: $(OUT)/subsdk9 $(OUT)/sdcard/kaihen/subsdks/kaiibo.nso

$(OUT):
	mkdir -p $@

$(OUT)/%.o: source/%.c Makefile | $(OUT)
	$(PREFIX)gcc $(CFLAGS) -c $< -o $@

$(OUT)/%.o: source/%.s | $(OUT)
	$(PREFIX)gcc $(ARCH) -c $< -o $@

$(OUT)/%.o: source/%.S | $(OUT)
	$(PREFIX)gcc $(ARCH) -c $< -o $@

$(OUT)/kaiibo.elf: $(OBJECTS) module.ld
	$(SHARED) -Wl,-T,module.ld -Wl,-z,now -Wl,--hash-style=sysv -Wl,-init=npInit \
	    $(OBJECTS) -L$(LIBOUNCE)/lib -lounce_core -lgcc -o $@

$(OUT)/subsdk9: $(OUT)/kaiibo.elf
	$(DEVKITPRO)/tools/bin/elf2nso $< $@

# One copy for every Switch 2 game, beside kaiHEN's attach module: kaiHEN adds
# every .nso in /kaihen/subsdks to each Switch 2 game (README.md).
$(OUT)/sdcard/kaihen/subsdks/kaiibo.nso: $(OUT)/subsdk9
	mkdir -p $(dir $@)
	cp $< $@

# Tests on an Apple silicon Mac: tests/run.sh.
test: $(OUT)/subsdk9
	sh tests/run.sh

clean:
	rm -rf $(OUT)

-include $(OUT)/*.d
.PHONY: all test clean
