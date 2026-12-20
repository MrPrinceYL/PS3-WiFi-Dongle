#!/usr/bin/env python3
"""Controls the rt5370 kernel module (src/rt5370/mod) through the driver mailbox.
usage: rtmod.py step...   steps: ping fw probe radio ch<N> rx[<count>] log state rd<reg>"""
import struct, sys, time
from rtctl import Drv

MOD_PING, MOD_PROBE, MOD_RADIO, MOD_CHANNEL, MOD_FILTER, MOD_SETMAC, MOD_REG_READ, MOD_REG_WRITE, MOD_RX, MOD_STATE, MOD_TX = range(0x100, 0x10B)
d = Drv()
MAC = b''


def probe_req(ch):
    """broadcast probe request (wildcard SSID), then wait for probe responses to us"""
    ies = bytes([0, 0]) + bytes([1, 8, 0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24]) + bytes([3, 1, ch])
    fr = struct.pack('<HH', 0x0040, 0) + b'\xff' * 6 + MAC + b'\xff' * 6 + b'\0\0' + ies
    r, a, out, dt = mcmd(MOD_TX, (len(fr), 0), fr)
    print(f'tx probe-req: {r} ({dt * 1000:.0f} ms)')
    for i in range(4):
        r, a, out, dt = mcmd(MOD_RX, (300, 0x50, 0xFC), rlen=0x200, timeout=10)
        if r:
            print(f'  no probe response ({r})'); break
        fr = out[:a[5]]   # MOD_RX: decoded 802.11 frame, a5 len, a6 rssi (dBm), a7 hl | decrypted << 16
        ssid = fr[38:38 + fr[37]] if fr[36] == 0 else b''
        print(f'  probe-resp to {fr[4:10].hex(":")} from {fr[10:16].hex(":")} ssid {ssid!r} rssi {s32(a[6])} dBm')


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


def mcmd(cmd, args=(), data=b'', rlen=0, timeout=60.0):
    t = time.time()
    r, a, out = d.cmd(cmd, args, data, rlen=rlen, timeout=timeout)
    return r, a, out, time.time() - t


def show_log():
    r, a, st, _ = mcmd(MOD_STATE, rlen=0x800)
    nlog = struct.unpack_from('>I', st, 16)[0]
    base = 0x50  # offsetof(struct mod_state, log)
    for i in range(max(0, nlog - 16), nlog):  # MOD_NLOG
        o = base + (i % 16) * 48
        lvl, va, vb = struct.unpack_from('>iII', st, o)
        txt = st[o + 12:o + 48].split(b'\0')[0].decode(errors='replace')
        print(f'  log[{i}] {"?IWE"[lvl & 3]} {txt} {va:#x} {vb:#x}')


def rx(count):
    for i in range(count):
        r, a, out, dt = mcmd(MOD_RX, (2000,), rlen=0x200, timeout=10)
        if r:
            print(f'rx: ret {r}'); continue
        n = a[5]
        fr = out[:n]
        fc = fr[0] | fr[1] << 8
        info = ''
        if fc & 0xFC == 0x80 and len(fr) > 38 and fr[36] == 0:
            info = f'beacon {fr[16:22].hex(":")} ssid {fr[38:38 + fr[37]]!r}'
        print(f'rx {n} B fc {fc:04x} rssi {s32(a[6])} dBm {info}')


if __name__ == '__main__':
    for s in sys.argv[1:]:
        if s == 'ping':
            print('ping', hex(mcmd(MOD_PING)[0]))
        elif s == 'fw':
            d.load_firmware()
        elif s == 'probe':
            r, a, out, dt = mcmd(MOD_PROBE, rlen=8)
            print(f'probe {r} ({dt:.1f} s): chip {a[5]:08x} rf {a[6]:04x} ant {a[7]:04x} mac {out[:6].hex(":")}')
        elif s == 'radio':
            r, a, out, dt = mcmd(MOD_RADIO, timeout=120)
            print(f'radio {r} ({dt:.1f} s)')
        elif s == 'mac':
            r, a, out, dt = mcmd(MOD_PROBE, rlen=8)
            MAC = out[:6]
            print('mac', mcmd(MOD_SETMAC, (), MAC)[0], MAC.hex(':'))
        elif s.startswith('preq'):
            probe_req(int(s[4:] or 1))
        elif s.startswith('ch'):
            r, a, out, dt = mcmd(MOD_CHANNEL, (int(s[2:]),))
            print(f'channel {s[2:]}: {r} ({dt:.1f} s)')
        elif s.startswith('rx'):
            rx(int(s[2:] or 5))
        elif s.startswith('rd'):
            r, a, out, dt = mcmd(MOD_REG_READ, (int(s[2:], 16),))
            print(f'{s[2:]} = {a[5]:08x} ({r})')
        elif s == 'log':
            show_log()
        else:
            sys.exit(__doc__)
