#!/usr/bin/env python3
"""Pad payload code to SNIFF_CTX_OFF and append the zeroed context header."""
import re, sys
hdr = open(__file__.replace('mkpad.py', 'sniffer.h')).read()
val = lambda n: int(re.search(r'#define\s+%s\s+(0x[0-9A-Fa-f]+|\d+)' % n, hdr).group(1), 0)
ctx_off, nmax = val('SNIFF_CTX_OFF'), val('SNIFF_NENT_MAX')
ctx = 8 + 4 * 4 + 8 + 8 + 16 + 8 * nmax
code = open(sys.argv[1], 'rb').read()
if len(code) > ctx_off:
    sys.exit(f'code {len(code):#x} exceeds SNIFF_CTX_OFF {ctx_off:#x}')
out = code.ljust(ctx_off, b'\0') + bytes(ctx)
out = out.ljust((len(out) + 15) // 16 * 16, b'\0')
open(sys.argv[2], 'wb').write(out)
print(f'{sys.argv[2]}: code {len(code):#x}, total {len(out):#x} bytes')
