#!/usr/bin/env python3
"""Run the RT5370 C core (src/rt5370/core) on the PC against the PS3 driver mailbox.
Run inside WSL:  python3 tools/rthost.py <step>...   steps: probe radio ch<N> mac"""
import ctypes, os, sys, time
sys.path.insert(0, os.path.dirname(__file__))
from rtctl import Drv, MB_CTRL

HERE = os.path.dirname(os.path.abspath(__file__))
lib = ctypes.CDLL(os.path.join(HERE, '..', 'src', 'rt5370', 'host', 'librt5370host.so'))
CTRL = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint,
                        ctypes.c_void_p, ctypes.c_uint)
LOG = ctypes.CFUNCTYPE(None, ctypes.c_int, ctypes.c_char_p, ctypes.c_uint, ctypes.c_uint)
drv = Drv()
stats = {'ctrl': 0}


def ctrl(typ, req, value, index, buf, n):
    stats['ctrl'] += 1
    data = ctypes.string_at(buf, n) if (typ & 0x80) == 0 and n else b''
    try:
        r, a, out = drv.cmd(MB_CTRL, (typ, req, value, index, n), data, rlen=n if typ & 0x80 else 0)
    except Exception as e:
        print('ctrl error', e)
        return -1
    if r or a[5]:
        print(f'ctrl {typ:#x} {req:#x} {value:#x} {index:#x} len {n}: ret {r:#x} cb {a[5]:#x}')
        return r or a[5]
    if typ & 0x80 and n:
        ctypes.memmove(buf, out, n)
    return 0


def log(level, what, a, b):
    print(f'[{"?IWE"[level]}] {what.decode(errors="replace").strip()} {a:#x} {b:#x}')


cb_ctrl, cb_log = CTRL(ctrl), LOG(log)
lib.h_set_callbacks(cb_ctrl, cb_log)
lib.h_eeprom.restype = ctypes.POINTER(ctypes.c_uint16)


def step(name, fn, *a):
    t, n = time.time(), stats['ctrl']
    r = fn(*a)
    print(f'{name}: ret {r} ({stats["ctrl"] - n} transfers, {time.time() - t:.1f} s)')
    if r not in (0, None):
        sys.exit(1)


for s in sys.argv[1:]:
    if s == 'probe':
        step('probe', lib.h_probe)
        print(f'chip {lib.h_chip():08x} rf {lib.h_rf():04x} ant rx/tx {lib.h_ant():04x}')
        mac = (ctypes.c_uint8 * 6)()
        lib.h_eeprom_mac(mac)
        print('eeprom MAC', ':'.join(f'{x:02x}' for x in mac))
        e = lib.h_eeprom()
        open(os.path.join(HERE, '..', 're', 'logs', 'rt5370_eeprom.bin'), 'wb').write(bytes(ctypes.string_at(e, 0x200)))
    elif s == 'radio':
        step('enable_radio', lib.h_enable_radio)
    elif s.startswith('ch'):
        step('set_channel', lib.h_set_channel, int(s[2:]))
    elif s == 'mac':
        mac = (ctypes.c_uint8 * 6)()
        lib.h_eeprom_mac(mac)
        step('set_mac', lib.h_set_mac, mac)
    else:
        sys.exit(__doc__)
