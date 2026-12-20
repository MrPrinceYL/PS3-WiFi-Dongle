#!/usr/bin/env python3
"""Pad code to RT_CTX_OFF and append the zeroed struct rt_ctx, ID table and symbol table, up to RT_BIN_SIZE
(values from drv.h)."""
import re, sys
h = open('drv.h').read()
val = lambda n: int(re.search(rf'#define {n}\s+(0x[0-9A-Fa-f]+|\d+)', h).group(1), 0)
ctx_off, total = val('RT_CTX_OFF'), val('RT_SYMS_OFF') + 8 * val('RT_SYMS_MAX')
code = open(sys.argv[1], 'rb').read()
if len(code) > ctx_off:
    sys.exit(f'code {len(code):#x} exceeds RT_CTX_OFF {ctx_off:#x}')
if total > 0x2000:
    sys.exit(f'payload {total:#x} above 8 KB (larger Cobra payloads froze the console)')
open(sys.argv[2], 'wb').write(code.ljust(total, b'\0'))
print(f'{sys.argv[2]}: code {len(code):#x}, total {total:#x} bytes')
