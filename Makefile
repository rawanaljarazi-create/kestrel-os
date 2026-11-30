# KestrelOS 0.1.0 — from-scratch x86_64 kernel
CC      := gcc
CFLAGS  := -std=c11 -ffreestanding -fno-stack-protector -fno-pic -fno-pie \
           -fno-asynchronous-unwind-tables -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
           -mcmodel=small -m64 -Wall -Wextra -Werror=implicit-function-declaration \
           -O2 -Isrc
ASFLAGS := -m64
LDFLAGS := -nostdlib -static -no-pie -Wl,-z,max-page-size=0x1000 -T linker.ld -lgcc

SRC_C := src/kmain.c src/cpu.c src/serial.c src/mm.c src/input.c \
         src/fb.c src/font.c src/gui.c src/shell.c src/power.c src/lib.c
SRC_S := src/boot.S src/isr.S
OBJ   := $(patsubst src/%.c,obj/%.o,$(SRC_C)) $(patsubst src/%.S,obj/%.S.o,$(SRC_S))

ELF := obj/kestrel.elf
ISO := releases/kestrelos-0.1.0-x86_64.iso

.PHONY: all iso clean run

all: iso

iso: $(ISO)

$(ISO): $(ELF) grub.cfg
	mkdir -p obj/iso/boot/grub releases
	cp $(ELF) obj/iso/boot/kestrel.elf
	cp grub.cfg obj/iso/boot/grub/grub.cfg
	grub-mkrescue -o $@ obj/iso >/dev/null 2>&1
	cd releases && sha256sum kestrelos-0.1.0-x86_64.iso > kestrelos-0.1.0-x86_64.iso.sha256
	@echo "ISO: $@ ($$(wc -c < $@) bytes)"
	@cat releases/kestrelos-0.1.0-x86_64.iso.sha256

$(ELF): $(OBJ) linker.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJ)

obj/%.o: src/%.c src/kestrel.h
	mkdir -p obj
	$(CC) $(CFLAGS) -c -o $@ $<

obj/%.S.o: src/%.S
	mkdir -p obj
	$(CC) $(ASFLAGS) -c -o $@ $<

clean:
	rm -rf obj

run: $(ISO)
	qemu-system-x86_64 -m 256M -cdrom $(ISO) -serial stdio -vga std
