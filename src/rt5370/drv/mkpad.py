#!/usr/bin/env python3
"""Pad code to RT_CTX_OFF, append a zeroed struct rt_ctx and the zeroed ID table (drv.h)."""
import sys
CTX_OFF, CTX_SIZE = 0x1000, 0x1200 + 256 * 8 - 0x1000   # up to RT_BIN_SIZE
code = open(sys.argv[1], 'rb').read()
if len(code) > CTX_OFF:
    sys.exit(f'code {len(code):#x} exceeds RT_CTX_OFF {CTX_OFF:#x}')
open(sys.argv[2], 'wb').write(code.ljust(CTX_OFF + CTX_SIZE, b'\0'))
print(f'{sys.argv[2]}: code {len(code):#x}, total {CTX_OFF + CTX_SIZE:#x} bytes')
