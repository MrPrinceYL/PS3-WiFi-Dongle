#!/usr/bin/env python3
"""Read LV2 memory live through webMAN MOD /peek.lv2 (read-only).
usage: wm_peek.py <hexaddr> [nbytes]   address may carry the 0x8000... prefix."""
import re, sys, time, urllib.request
HOST = 'http://192.168.178.121'


def http_get(url, tries=10):
    """GET with retries: webMAN sometimes drops a connection."""
    for i in range(tries):
        try:
            return urllib.request.urlopen(url, timeout=10).read()
        except Exception:
            if i == tries - 1:
                raise
            time.sleep(min(0.2 * 2 ** i, 3.0))

def peek(addr, n=0x100):
    addr &= 0x0FFFFFFFFFFFFFFF
    skew = addr & 15
    if skew:
        return peek(addr - skew, n + skew)[skew:]
    out = bytearray()
    while len(out) < n:
        a = addr + len(out)
        html = http_get(f'{HOST}/peek.lv2?{a:X}').decode('latin1')
        html = re.sub(r'<[^>]*>', ' ', html)
        rows = re.findall(r'\b([0-9A-F]{8,16})((?:\s+[0-9A-F]{2}){16})', html)
        got = {int(o, 16): bytes(int(x, 16) for x in b.split()) for o, b in rows}
        if a not in got:
            raise RuntimeError(f'no data for {a:#x}')
        o = a
        while o in got and len(out) < n:
            out += got[o]; o += 16
    return bytes(out[:n])

def q(addr):
    return int.from_bytes(peek(addr, 8), 'big')

if __name__ == '__main__':
    a = int(sys.argv[1], 16); n = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x40
    d = peek(a, n)
    for i in range(0, len(d), 16):
        print(f'{(a | 0x8000000000000000) + i:016x}  {d[i:i+16].hex(" ")}')
