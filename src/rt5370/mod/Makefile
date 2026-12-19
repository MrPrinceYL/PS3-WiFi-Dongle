# Builds rtmod.bin: the RT5370 core as a relocatable LV2 module (loaded by the app).
PREFIX ?= $(PS3DEV)/ppu/bin/ppu-
CC := $(PREFIX)gcc
CFLAGS := -O2 -mcpu=cell -m64 -ffreestanding -fno-builtin -nostdlib -fno-jump-tables -fno-tree-loop-distribute-patterns \
          -fno-asynchronous-unwind-tables -fno-stack-protector -mtraceback=no -fno-strict-aliasing \
          -Wall -Wno-unused-function -Wno-unused-value

rtmod.bin: mod.elf mkmod.py
	python3 mkmod.py $< $@

mod.elf: mod.c net.c net.h mod.h mod.ld ../core/*.c ../core/*.h ../drv/drv.h
	$(CC) $(CFLAGS) -T mod.ld -Wl,-q -Wl,--no-dynamic-linker -o $@ mod.c net.c ../core/rt5370_core.c ../core/sta.c ../core/wpa_crypto.c -lgcc

clean:
	rm -f mod.elf rtmod.bin
