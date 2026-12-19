#!/usr/bin/env python3
"""Connection endurance test: connect (sta.py logic), then receive for N seconds and report.
usage: stay.py <ssid> <channel> [seconds]"""
import struct, sys, time
from rtmod import mcmd
from mlme import passphrase

MOD_CONNECT, MOD_ETH_RX, MOD_STA = 0x10C, 0x10E, 0x10F
ssid, ch = sys.argv[1].encode(), int(sys.argv[2])
dur = int(sys.argv[3]) if len(sys.argv) > 3 else 120
data = bytes([len(ssid)]) + ssid.ljust(32, b'\0') + bytes([ch]) + passphrase().ljust(64, b'\0')
r = mcmd(MOD_CONNECT, (), data, rlen=8, timeout=30)[0]
print('connect', r)
if r:
    sys.exit(1)
types, t0, lost = {}, time.time(), None
while time.time() - t0 < dur:
    r, a, out, dt = mcmd(MOD_ETH_RX, (1000,), rlen=0x40)
    if r == -104:
        lost = time.time() - t0
        print(f'deauthenticated after {lost:.0f} s')
        break
    if r == 0:
        t = out[12:14].hex()
        types[t] = types.get(t, 0) + 1
st = mcmd(MOD_STA, rlen=0x60)[2]
print('ethertypes', types)
print('connected', st[47], 'rx_frames/rx_eth/tx_eth/rekeys', struct.unpack_from('>4I', st, 64))
