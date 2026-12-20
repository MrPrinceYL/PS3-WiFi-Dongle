#!/usr/bin/env python3
"""mod.elf (linked at 0 with -q) -> module image (rtmod.bin, rtlmod.bin, ...)
Image format (big endian):
  u64 magic 'RTMODIMG', u32 image_size, u32 mem_size, u32 nrelocs, u32 header_off, u32 meta_off, u32 meta_size
  image[image_size], then nrelocs x u32 offsets of 8-byte words to which the load address is added,
  then the meta block at meta_off: char name[32], char firmware[32], u32 nids, u32 ids[nids]
  (from the backend's HW_META, section .modmeta). The loader reads only header and meta to
  know which dongles a module drives.
Only R_PPC64_ADDR64 and R_PPC64_TOC (absolute) need relocating; every other relocation is PC- or TOC-relative.
Refuses anything else that depends on the load address."""
import os, struct, sys

R_PPC64_ADDR64 = 38
RELATIVE = {10, 11, 12, 13, 14, 15, 16, 26, 27, 28, 29, 30, 31, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57,
            63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87,
            88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109,
            110, 111, 112, 113, 114, 115, 116}  # rel24/14, toc16*, got16*, dtprel/tprel (none expected)
TOC_RELS = {47, 48, 49, 50, 63, 64}            # R_PPC64_TOC16{,_LO,_HI,_HA,_DS,_LO_DS}
PC_RELS = {10, 11, 12, 13, 26, 27, 28, 29, 30, 31, 32}
NONE = 0


def main(src, dst):
    e = open(src, 'rb').read()
    assert e[:4] == b'\x7fELF' and e[4] == 2 and e[5] == 2, 'need ELF64 big endian'
    shoff, = struct.unpack_from('>Q', e, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from('>HHH', e, 0x3A)
    secs = [struct.unpack_from('>IIQQQQIIQQ', e, shoff + i * shentsize) for i in range(shnum)]
    strtab = secs[shstrndx]
    name = lambda off: e[strtab[4] + off:e.index(b'\0', strtab[4] + off)].decode()
    alloc = [s for s in secs if s[2] & 2 and s[5]]
    mem_size = max(s[3] + s[5] for s in alloc)
    img_size = max(s[3] + s[5] for s in alloc if s[1] != 8)  # SHT_NOBITS
    img = bytearray(img_size)
    for s in alloc:
        if s[1] != 8:
            img[s[3]:s[3] + s[5]] = e[s[4]:s[4] + s[5]]
    relocs, bad = [], {}
    symtab = next(s for s in secs if s[1] == 2)
    for s in secs:
        if s[1] != 4:  # SHT_RELA
            continue
        target = secs[s[7]]
        if not target[2] & 2:
            continue
        for i in range(s[5] // 24):
            off, info, add = struct.unpack_from('>QQq', e, s[4] + i * 24)
            typ = info & 0xFFFFFFFF
            if typ in (R_PPC64_ADDR64, 51):  # 51 = R_PPC64_TOC: TOC base in .opd
                relocs.append(off)  # -q keeps r_offset as the final address
            elif typ in TOC_RELS or typ in PC_RELS or typ == NONE or typ == 109 or typ == 110:
                pass
            else:
                bad[typ] = bad.get(typ, 0) + 1
    if bad:
        sys.exit(f'address-dependent relocations: {bad}')
    sym = None
    for i in range(symtab[5] // 24):
        st_name, info, other, shndx, value, size = struct.unpack_from('>IBBHQQ', e, symtab[4] + i * 24)
        n = e[secs[symtab[6]][4] + st_name:e.index(b'\0', secs[symtab[6]][4] + st_name)]
        if n == b'mod_header':
            sym = value
    assert sym is not None, 'mod_header missing'
    for o in relocs:
        assert o % 8 == 0 and o + 8 <= img_size, f'reloc at {o:#x}'
    relocs = sorted(set(relocs))
    ms = [s for s in secs if name(s[0]) == '.modmeta']
    assert ms and ms[0][5] >= 68, '.modmeta (HW_META) missing'
    m = e[ms[0][4]:ms[0][4] + ms[0][5]]
    ids = []
    for o in range(64, len(m) - 3, 4):
        v, = struct.unpack_from('>I', m, o)
        if not v:
            break
        ids.append(v)
    assert ids and len(ids) < 256, f'{len(ids)} USB IDs'
    meta = m[:64] + struct.pack('>I', len(ids)) + b''.join(struct.pack('>I', v) for v in ids)
    body = img + b''.join(struct.pack('>I', o) for o in relocs)
    hdr = struct.pack('>QIIIIII', 0x52544D4F44494D47, img_size, mem_size, len(relocs), sym, 32 + len(body), len(meta))
    open(dst, 'wb').write(hdr + body + meta)
    title = m[:32].split(b'\0')[0].decode()
    print(f'{dst}: {title}, {len(ids)} USB IDs, image {img_size:#x}, memory {mem_size:#x}, '
          f'{len(relocs)} relocations, header at {sym:#x}')
    if mem_size >= 0x1FF00:
        # a module at or above 128 KB froze the console twice on load (2026-12-20)
        os.remove(dst)
        sys.exit(f'{dst}: memory {mem_size:#x} too large, must stay below 0x1FF00')


if __name__ == '__main__':
    main(*sys.argv[1:3])
