# KestrelOS 0.2.0 - HongMeng-inspired x86_64 microkernel
CC      := gcc
CFLAGS  := -std=c11 -ffreestanding -fno-stack-protector -fno-pic -fno-pie \
           -fno-asynchronous-unwind-tables -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
           -mcmodel=small -m64 -Wall -Wextra -Wno-unused-parameter -Werror=implicit-function-declaration \
           -O2 -Isrc -Isrc/include -Isrc/gfx -Isrc/apps
ASFLAGS := -m64
LDFLAGS := -nostdlib -static -no-pie -Wl,-z,max-page-size=0x1000 -T linker.ld -lgcc
VERSION := 0.2.0

SRC_C := $(wildcard src/kernel/*.c) $(wildcard src/services/*.c) $(wildcard src/apps/*.c) src/gfx/gfx.c src/font_aa.c
SRC_S := $(wildcard src/kernel/*.S)
OBJ   := $(patsubst src/%.c,obj/%.o,$(SRC_C)) $(patsubst src/%.S,obj/%.S.o,$(SRC_S))
HDRS  := $(wildcard src/include/*.h) src/gfx/gfx.h src/apps/apps.h src/font_aa.h

ELF := obj/kestrel.elf
ISO := releases/kestrelos-$(VERSION)-x86_64.iso

.PHONY: all iso clean run fonts
all: iso
iso: $(ISO)

fonts:
	python3 tools/gen_font.py

src/font_aa.c: tools/gen_font.py
	python3 tools/gen_font.py

$(ISO): $(ELF) grub.cfg
	mkdir -p obj/iso/boot/grub releases
	cp $(ELF) obj/iso/boot/kestrel.elf
	cp grub.cfg obj/iso/boot/grub/grub.cfg
	grub-mkrescue -o $@ obj/iso >/dev/null 2>&1
	cd releases && sha256sum kestrelos-$(VERSION)-x86_64.iso > kestrelos-$(VERSION)-x86_64.iso.sha256
	@echo "ISO: $@ ($$(wc -c < $@) bytes)"

$(ELF): $(OBJ) linker.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJ)

obj/%.o: src/%.c $(HDRS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

obj/%.S.o: src/%.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c -o $@ $<

clean:
	rm -rf obj

run: $(ISO)
	qemu-system-x86_64 -m 512M -cdrom $(ISO) -serial stdio -vga std -rtc base=localtime
