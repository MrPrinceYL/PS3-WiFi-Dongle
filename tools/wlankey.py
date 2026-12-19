#!/usr/bin/env python3
"""Reads the WLAN passphrase locally from the user's own Eurus capture. Never print it."""
import os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))


def passphrase():
    """WLAN key from the user's own Eurus capture (command 0x1019, field at payload offset 3).
    Never printed or stored elsewhere."""
    d = open(os.path.join(HERE, '..', 're', 'logs', 'eurus_log.bin'), 'rb').read()
    nent, bufmax = struct.unpack_from('>II', d, 12)
    hdr, esz = 56 + 8 * 32, 32 + 2 * bufmax
    for i in range(nent):
        o = hdr + i * esz
        if o + esz > len(d):
            break
        seq, done, cmd, _, ln, ret = struct.unpack_from('>IIiIQq', d, o)
        if done and cmd & 0xffffffff == 0x1019:
            return d[o + 32 + 12 + 3:o + 32 + 12 + 3 + 64].split(b'\0')[0]
    sys.exit('no 0x1019 record')


def ssid():
    """SSID of the user's network from the same capture (SSID IE of command 0x1005). Never print it."""
    d = open(os.path.join(HERE, '..', 're', 'logs', 'eurus_log.bin'), 'rb').read()
    nent, bufmax = struct.unpack_from('>II', d, 12)
    hdr, esz = 56 + 8 * 32, 32 + 2 * bufmax
    for i in range(nent):
        o = hdr + i * esz
        if o + esz > len(d):
            break
        seq, done, cmd, _, ln, ret = struct.unpack_from('>IIiIQq', d, o)
        if done and cmd & 0xffffffff == 0x1005:
            p = d[o + 32 + 12:o + 32 + ln]
            k = 12
            while k + 2 <= len(p):
                if p[k] == 0:
                    return p[k + 2:k + 2 + p[k + 1]]
                k += 2 + p[k + 1]
    sys.exit('no 0x1005 record')
