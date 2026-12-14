# BTOS — construction
#   make        construit build/btos.iso
#   make run    lance l'ISO dans QEMU
#   make fonts  régénère les polices (nécessite Python + Pillow et les polices Inter / DejaVu)

CC      := gcc
AS      := nasm
WINCC   := i686-w64-mingw32-gcc
CFLAGS  := -m32 -ffreestanding -fno-pie -fno-stack-protector -fno-builtin -nostdlib \
           -mno-sse -mno-mmx -O2 -Wall -Wextra -Wno-unused-parameter -std=gnu11 -Ikernel $(EXTRA)
LDFLAGS := -m elf_i386 -T kernel/linker.ld -nostdlib
WINFLAGS:= -O2 -nostdlib -e _start@0 -Wl,--dynamicbase -fno-builtin

SRC  := $(wildcard kernel/*.c)
OBJ  := $(SRC:kernel/%.c=build/%.o) build/boot.o
EXES := build/rootfs/Programmes/bonjour.exe build/rootfs/Programmes/fenetre.exe

all: build/btos.iso

# la bibliothèque écrite en JavaScript est rangée dans un tableau C
# (deux règles simples : « &: » demande un make récent)
kernel/js_prelude.h: kernel/prelude.js tools/prelude.py
	python3 tools/prelude.py

kernel/js_dom_js.h: kernel/dom.js tools/prelude.py
	python3 tools/prelude.py

build/js.o: kernel/js_prelude.h kernel/js_dom_js.h

build/%.o: kernel/%.c kernel/*.h | build
	$(CC) $(CFLAGS) -c $< -o $@

build/boot.o: kernel/boot.asm | build
	$(AS) -f elf32 $< -o $@

build/kernel.elf: $(OBJ)
	ld $(LDFLAGS) $(OBJ) -o $@

build/rootfs/Programmes/bonjour.exe: programmes/bonjour.c | build
	@mkdir -p $(dir $@)
	$(WINCC) $(WINFLAGS) -mconsole $< -o $@ -lkernel32

build/rootfs/Programmes/fenetre.exe: programmes/fenetre.c | build
	@mkdir -p $(dir $@)
	$(WINCC) $(WINFLAGS) -mwindows $< -o $@ -lkernel32 -luser32

# chargeur de démarrage pour l'installation sur disque (boot/mbr.asm, boot/etape2.asm)
build/rootfs/Systeme/demarrage/%.bin: boot/%.asm
	@mkdir -p $(dir $@)
	nasm -f bin $< -o $@

BOOTBIN = build/rootfs/Systeme/demarrage/mbr.bin build/rootfs/Systeme/demarrage/etape2.bin

build/initrd.tar: $(EXES) $(BOOTBIN) build/kernel.elf $(shell find rootfs -type f)
	cp -r rootfs/. build/rootfs/
	cp build/kernel.elf build/rootfs/Systeme/noyau.elf
	cd build/rootfs && tar --format=ustar -cf ../initrd.tar *

build/btos.iso: build/kernel.elf build/initrd.tar boot/grub.cfg
	mkdir -p build/iso/boot/grub
	cp build/kernel.elf build/initrd.tar build/iso/boot/
	cp boot/grub.cfg build/iso/boot/grub/
	grub-mkrescue -o $@ build/iso 2>/dev/null

# son : carte AC97 branchée sur PulseAudio/PipeWire (« make run QEMU_SON= » pour s'en passer)
QEMU_SON ?= -audiodev pa,id=son -device AC97,audiodev=son

run: build/btos.iso
	qemu-system-i386 -cdrom $< -m 1G -serial stdio -k fr -nic user,model=rtl8139 -machine accel=kvm:tcg $(QEMU_SON)

fonts:
	python3 tools/genfont.py /usr/share/fonts/opentype/inter/Inter-Medium.otf 14 ui14 > kernel/font_ui.h
	python3 tools/genfont.py /usr/share/fonts/opentype/inter/Inter-SemiBold.otf 15 bold15 > kernel/font_bold.h
	python3 tools/genfont.py /usr/share/fonts/opentype/inter/Inter-Bold.otf 28 big28 > kernel/font_big.h
	python3 tools/genfont.py /usr/share/fonts/opentype/inter/Inter-Bold.otf 20 h2f20 > kernel/font_h2.h
	python3 tools/genfont.py /usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf 14 mono14 > kernel/font_mono.h

build:
	mkdir -p build

clean:
	rm -rf build

.PHONY: all run fonts clean
