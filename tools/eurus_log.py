#!/usr/bin/env python3
"""Print /dev_hdd0/tmp/eurus_log.bin (written by EURUS Sniffer) as readable text.

usage: eurus_log.py eurus_log.bin [--full]
Layout = struct sniff_ctx in src/eurus_sniffer/payload/sniffer.h (big endian).
"""
import struct, sys

MAGIC = 0x45555255534C4F47


def hexdump(b, indent='      '):
    out = []
    for o in range(0, len(b), 16):
        chunk = b[o:o + 16]
        asc = ''.join(chr(c) if 32 <= c < 127 else '.' for c in chunk)
        out.append(f'{indent}{o:04x}  {chunk.hex(" "):<47}  {asc}')
    return '\n'.join(out)


def trim(b):
    return b.rstrip(b'\0') or b''


def main():
    d = open(sys.argv[1], 'rb').read()
    full = '--full' in sys.argv
    magic, ver, nent, bufmax, count, orig, selfaddr = struct.unpack_from('>QIIIIQQ', d, 0)
    if magic != MAGIC:
        sys.exit('not an EURUS sniffer log')
    print(f'version {ver}, {count} calls total, ring {nent} x {bufmax:#x}, payload @ {selfaddr:#x}')
    hdr = 56 + 8 * 32  # struct sniff_ctx incl. ent[SNIFF_NENT_MAX] pointers (v3)
    esz = 32 + 2 * bufmax
    ents = []
    for i in range(nent):
        o = hdr + i * esz
        if o + esz > len(d):
            break
        seq, done, cmd, _, ln, ret = struct.unpack_from('>IIiIQq', d, o)
        if done == 0:
            continue
        n = min(ln, bufmax)
        bi = d[o + 32:o + 32 + n]
        bo = d[o + 32 + bufmax:o + 32 + bufmax + n]
        ents.append((seq, cmd, ln, ret, bi, bo))
    for seq, cmd, ln, ret, bi, bo in sorted(ents):
        print(f'#{seq:<5} cmd={cmd & 0xffffffff:#06x} len={ln:#x} ret={ret & 0xffffffff:#x}')
        bi_s, bo_s = (bi, bo) if full else (trim(bi), trim(bo))
        if bi_s:
            print('   in:\n' + hexdump(bi_s))
        if bo != bi and bo_s:
            print('   out:\n' + hexdump(bo_s))


if __name__ == '__main__':
    main()
