#!/bin/bash
# syntax/compile check of the extracted rtl8xxxu code with the PS3 toolchain
cd "$(dirname "$0")"
${PS3DEV:-/usr/local/ps3dev}/ppu/bin/ppu-gcc -O2 -mcpu=cell -m64 -ffreestanding -fno-builtin -Iinc \
  -Wall -Wno-unused-function -c "${1:-rtl8xxxu_ext.c}" -o /tmp/rtlcheck.o 2>&1
