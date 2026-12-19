#!/usr/bin/env python3
"""Fast string/TOC cross-reference scanner for a raw LV2 memory dump (PPC64 BE).

The dump is assumed to be loaded at 0x8000000000000000 (as produced by
webMAN/PS3 toolset "dump LV2"). Function starts come from the OPD
(function descriptor) table, TOC base is the most common OPD TOC value.

usage:
  lv2xref.py DUMP str  <regex>        strings matching regex + referencing functions
  lv2xref.py DUMP addr <hexoff>       functions that load TOC entry pointing to offset
  lv2xref.py DUMP calls <hexoff>      direct 'bl' call sites of the function at offset
  lv2xref.py DUMP info                TOC / OPD summary
"""
import bisect, collections, re, struct, sys

BASE = 0x8000000000000000


class LV2:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        d, n = self.d, len(self.d)
        cnt = collections.Counter()
        for o in range(0, n - 24, 8):
            a, t, z = struct.unpack_from('>QQQ', d, o)
            if BASE <= a < BASE + n and BASE <= t < BASE + n and a & 3 == 0 and z == 0:
                cnt[t] += 1
        self.toc = cnt.most_common(1)[0][0] - BASE
        self.opd = {}  # code offset -> descriptor offset
        for o in range(0, n - 16, 8):
            a, t = struct.unpack_from('>QQ', d, o)
            if t - BASE == self.toc and BASE <= a < BASE + n:
                self.opd[a - BASE] = o
        self.funcs = sorted(self.opd)

    def u32(self, o):
        return struct.unpack_from('>I', self.d, o)[0]

    def func_of(self, off):
        i = bisect.bisect_right(self.funcs, off) - 1
        return self.funcs[i] if i >= 0 else None

    def toc_entries(self, target):
        v = struct.pack('>Q', BASE + target)
        i = self.d.find(v)
        while i != -1:
            yield i
            i = self.d.find(v, i + 1)

    def toc_loads(self, entry):
        """Code offsets doing ld/addi rX, (entry-toc)(r2)."""
        disp = entry - self.toc
        if not -0x8000 <= disp < 0x8000:
            return []
        lo = disp & 0xffff
        out = []
        for o in range(0, self._code_end(), 4):
            w = self.u32(o)
            if (w >> 16) & 0x1f != 2:
                continue
            op = w >> 26
            if (op == 58 and (w & 0xffff) == lo) or (op == 14 and (w & 0xffff) == lo):
                out.append(o)
        return out

    def _code_end(self):
        return max(self.funcs) + 0x10000

    def calls_to(self, target):
        out = []
        for o in range(0, self._code_end(), 4):
            w = self.u32(o)
            if w >> 26 == 18 and w & 3 == 1:
                li = w & 0x03fffffc
                if li & 0x02000000:
                    li -= 0x04000000
                if o + li == target:
                    out.append(o)
        return out

    def xref_string(self, off):
        res = collections.defaultdict(list)
        for e in self.toc_entries(off):
            for c in self.toc_loads(e):
                res[self.func_of(c)].append(c)
        return res


def strings(d, rx):
    for m in re.finditer(rb'[\x20-\x7e]{4,}', d):
        s = m.group().decode()
        if re.search(rx, s, re.I):
            yield m.start(), s


def main():
    lv = LV2(sys.argv[1])
    cmd = sys.argv[2]
    if cmd == 'info':
        print(f'TOC=0x{lv.toc:x} OPD entries={len(lv.funcs)}')
    elif cmd == 'str':
        for off, s in strings(lv.d, sys.argv[3]):
            refs = lv.xref_string(off)
            print(f'0x{off:x} {s[:90]!r}')
            for f, cs in refs.items():
                print(f'    func 0x{f:x} (opd 0x{lv.opd[f]:x}) at ' + ' '.join(f'0x{c:x}' for c in cs))
    elif cmd == 'addr':
        off = int(sys.argv[3], 16)
        for f, cs in lv.xref_string(off).items():
            print(f'func 0x{f:x} at ' + ' '.join(f'0x{c:x}' for c in cs))
    elif cmd == 'calls':
        t = int(sys.argv[3], 16)
        for c in lv.calls_to(t):
            print(f'0x{c:x} in func 0x{lv.func_of(c):x}')


if __name__ == '__main__':
    main()
