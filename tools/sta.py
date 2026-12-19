#!/usr/bin/env python3
"""Join the WLAN with the in-kernel station (MOD_CONNECT) and test with ARP.
usage: sta.py <ssid> <channel>     (radio up first: rtmod.py fw probe radio)"""
import struct, sys, time
from rtmod import mcmd
from wlankey import passphrase

MOD_CONNECT, MOD_ETH_TX, MOD_ETH_RX, MOD_STA = 0x10C, 0x10D, 0x10E, 0x10F
ERR = {-1001: 'no probe response', -1002: 'unsupported cipher', -1003: 'authentication refused',
       -1004: 'association refused', -1005: 'no EAPOL 1/4', -1006: 'no EAPOL 3/4',
       -1007: 'MIC mismatch (wrong passphrase)', -1008: 'bad key data'}

ssid, ch = sys.argv[1].encode(), int(sys.argv[2])
data = bytes([len(ssid)]) + ssid.ljust(32, b'\0') + bytes([ch]) + passphrase().ljust(64, b'\0')
r, a, out, dt = mcmd(MOD_CONNECT, (), data, rlen=8, timeout=30)
print(f'connect: {r} {ERR.get(r, "")} in {dt:.1f} s (incl. network), bssid {out[:6].hex(":")} aid {a[5]} status {a[6]}')
if r:
    sys.exit(1)
me = mcmd(MOD_STA, rlen=8)[2][:6]
gw = bytes([192, 168, 178, 1])
eth = b'\xff' * 6 + me + b'\x08\x06' + struct.pack('>HHBBH', 1, 0x0800, 6, 4, 1) + me + b'\0' * 4 + b'\0' * 6 + gw
for i in range(3):
    print('eth tx ARP:', mcmd(MOD_ETH_TX, (len(eth),), eth)[0])
    end = time.time() + 3
    while time.time() < end:
        r, a, out, dt = mcmd(MOD_ETH_RX, (1000,), rlen=0x80)
        if r:
            continue
        if out[12:14] == b'\x08\x06' and out[20:22] == b'\x00\x02':
            print(f'ARP reply: {".".join(map(str, out[28:32]))} is at {out[22:28].hex(":")}')
            st = mcmd(MOD_STA, rlen=0x60)[2]
            print('counters rx_frames/rx_eth/tx_eth/rekeys:', struct.unpack_from('>4I', st, 64))
            sys.exit(0)
print('no ARP reply')
