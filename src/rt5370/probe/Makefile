# Builds payload.bin (raw, position independent LV2 kernel payload).
PREFIX ?= $(PS3DEV)/ppu/bin/ppu-
CC := $(PREFIX)gcc
OBJCOPY := $(PREFIX)objcopy
OBJDUMP := $(PREFIX)objdump
CFLAGS := -O2 -mcpu=cell -m64 -ffreestanding -fno-builtin -nostdlib -fno-jump-tables -fno-tree-loop-distribute-patterns \
          -fno-asynchronous-unwind-tables -fno-stack-protector -mtraceback=no -Wall -Wextra -Werror

all: payload.bin check

payload.elf: start.S probe.c probe.h payload.ld
	$(CC) $(CFLAGS) -T payload.ld -Wl,--no-dynamic-linker -o $@ start.S probe.c

payload.bin: payload.elf mkpad.py
	$(OBJCOPY) -O binary -j .text $< $@.code
	python3 mkpad.py $@.code $@

# Refuse a payload that touches its own TOC/.rodata/.data (r2 is the kernel TOC at runtime).
check: payload.elf
	@$(OBJDUMP) -h $< | awk '$$2 ~ /^\.(rodata|toc|got|data|bss)$$/ && strtonum("0x"$$3) > 0 {print "non-empty section " $$2; bad=1} END {exit bad}'
	@! $(OBJDUMP) -d $< | grep -E '\(r2\)' | grep -v '80 02 00 00' || (echo "payload uses r2 (TOC)"; false)
	@echo "payload check OK"

clean:
	rm -f payload.elf payload.bin payload.bin.code
