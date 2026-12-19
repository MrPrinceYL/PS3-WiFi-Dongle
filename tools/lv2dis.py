#!/usr/bin/env python3
"""Disassemble the LV2 4.84 dump (PPC64 BE, base 0x8000000000000000).

usage: lv2dis.py <hexoff> [count]     annotates r2 (TOC) loads with the pointed-to value
"""
import struct, sys
import capstone

DUMP = 'E:/PS3-Wifi/re/lv2_484CEX.bin'
TOC = 0x34FBB0
BASE = 0x8000000000000000

d = open(DUMP, 'rb').read()
md = capstone.Cs(capstone.CS_ARCH_PPC, capstone.CS_MODE_64 | capstone.CS_MODE_BIG_ENDIAN)
md.detail = True


def q(o):
    return struct.unpack_from('>Q', d, o)[0]


def main():
    off = int(sys.argv[1], 16)
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 64
    for ins in md.disasm(d[off:off + n * 4], off):
        note = ''
        ops = ins.op_str
        if ins.mnemonic in ('ld', 'addi', 'lwz', 'std') and 'r2)' in ops or (ins.mnemonic == 'addi' and ops.endswith(', r2,') is False and ', r2, ' in ops):
            try:
                disp = int(ops.split(',')[1].strip().split('(')[0].replace('r2', '').strip() or '0', 0)
            except ValueError:
                disp = None
            if disp is not None:
                ent = TOC + disp
                if ins.mnemonic == 'ld' and 0 <= ent < len(d):
                    v = q(ent)
                    note = f'  ; toc[{ent:#x}] = {v - BASE if v >= BASE else v:#x}'
                elif ins.mnemonic == 'addi':
                    note = f'  ; = {ent:#x}'
        print(f'{ins.address:8x}: {ins.mnemonic:8s} {ops}{note}')


main()
