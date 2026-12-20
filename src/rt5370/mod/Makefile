# Builds the relocatable LV2 WLAN modules (loaded by the plugin or the app), one per chip backend:
#   rtmod.bin   Ralink RT5370        (../core/hw_rt5370.c on the RT5370 core)
#   rtlmod.bin  Realtek RTL8192CU family (../../rtl8192cu/core, firmware built in)
PREFIX ?= $(PS3DEV)/ppu/bin/ppu-
CC := $(PREFIX)gcc
CFLAGS := -O2 -mcpu=cell -m64 -ffreestanding -fno-builtin -nostdlib -fno-jump-tables -fno-tree-loop-distribute-patterns \
          -fno-asynchronous-unwind-tables -fno-stack-protector -mtraceback=no -fno-strict-aliasing \
          -Wall -Wno-unused-function -Wno-unused-value
COMMON := mod.c net.c ../core/sta.c ../core/wpa_crypto.c
COMMON_DEPS := $(COMMON) net.h mod.h mod.ld ../core/*.h ../drv/drv.h
RTL := ../../rtl8192cu/core

all: rtmod.bin rtlmod.bin

rtmod.bin: mod.elf mkmod.py
	python3 mkmod.py $< $@

rtlmod.bin: rtlmod.elf mkmod.py
	python3 mkmod.py $< $@

mod.elf: $(COMMON_DEPS) ../core/hw_rt5370.c ../core/rt5370_core.c ../core/rt2800_ext.c
	$(CC) $(CFLAGS) -T mod.ld -Wl,-q -Wl,--no-dynamic-linker -o $@ $(COMMON) ../core/hw_rt5370.c ../core/rt5370_core.c -lgcc

rtlmod.elf: $(COMMON_DEPS) $(RTL)/*.c $(RTL)/*.h $(RTL)/fw.S
	$(CC) $(CFLAGS) -I$(RTL)/inc -T mod.ld -Wl,-q -Wl,--no-dynamic-linker -o $@ $(COMMON) \
	      $(RTL)/hw_rtl8192cu.c $(RTL)/fw.S -lgcc

clean:
	rm -f mod.elf rtlmod.elf rtmod.bin rtlmod.bin
