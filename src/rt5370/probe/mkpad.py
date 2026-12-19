#!/usr/bin/env python3
"""Pad code to RT_CTX_OFF and append a zeroed struct rt_ctx (size from probe.h layout)."""
import sys
CTX_OFF, CTX_SIZE = 0x800, 0x200
code = open(sys.argv[1], 'rb').read()
if len(code) > CTX_OFF:
    sys.exit(f'code {len(code):#x} exceeds RT_CTX_OFF {CTX_OFF:#x}')
open(sys.argv[2], 'wb').write(code.ljust(CTX_OFF + CTX_SIZE, b'\0'))
print(f'{sys.argv[2]}: code {len(code):#x}, total {CTX_OFF + CTX_SIZE:#x} bytes')
