#!/usr/bin/env python3
"""Bulk-IN test on the RT5370 RX endpoint (0x81) via the driver mailbox (MB_CALL).
Opens a pipe, submits reads into a DMA-capable kernel buffer and decodes frames
(RXINFO 4 + RXWI 16 + 802.11 frame + pad + RXD 4).
usage: rxtest.py [count]"""
import struct, sys, time
from rtctl import Drv, poke

K = 0x8000000000000000
OPD_SCAN_DESC, OPD_OPEN_PIPE, OPD_CLOSE_PIPE = K + 0x33D8B8, K + 0x33D8E8, K + 0x33D8D0
OPD_BULK, OPD_NETALLOC, OPD_NETFREE = K + 0x33D888, K + 0x320968, K + 0x320920
# struct rt_ctx offsets (src/rt5370/drv/drv.h)
O_D_CB, O_DEV_ID, O_CB_FLAG = 0x70, 0xE0, 0xF8


def s32(x):
    return x - (1 << 32) if x & 0x80000000 else x


def find_ep(d, dev, addr):
    p = 0
    for _ in range(16):
        p = d.call(OPD_SCAN_DESC, dev, p, 5)
        if not p:
            return 0
        if d.kpeek(p, 4)[2] == addr:
            return p
    return 0


def decode(buf, n):
    rxinfo = struct.unpack_from('<I', buf, 0)[0]
    plen = rxinfo & 0xFFFF
    rxwi = struct.unpack_from('<4I', buf, 4)
    mpdu = (rxwi[0] >> 16) & 0xFFF
    rssi = [(rxwi[2] >> (8 * i)) & 0xFF for i in range(3)]
    frame = buf[20:20 + mpdu]
    fc = frame[0] | frame[1] << 8 if len(frame) > 1 else 0
    typ, sub = (fc >> 2) & 3, (fc >> 4) & 0xF
    info = ''
    if typ == 0 and sub in (5, 8) and len(frame) >= 38:
        bssid = frame[16:22].hex(':')
        ies, ssid = frame[36:], b''
        if ies and ies[0] == 0:
            ssid = ies[2:2 + ies[1]]
        info = f'{"beacon" if sub == 8 else "probe-resp"} bssid {bssid} ssid {ssid!r}'
    print(f'  usb {n} B, rxinfo len {plen}, mpdu {mpdu}, rssi {rssi}, fc {fc:04x} type {typ}/{sub} {info}')


def main():
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 5
    d = Drv()
    dev = struct.unpack('>I', d.kpeek(d.ctx + O_DEV_ID, 4))[0]
    ep = find_ep(d, dev, 0x81)
    print(f'dev {dev:#x} ep81 desc {ep:#x}')
    pipe = s32(d.call(OPD_OPEN_PIPE, dev, ep) & 0xFFFFFFFF)
    buf = d.call(OPD_NETALLOC, 0, 0x1000, 0)
    print(f'pipe {pipe} buf {buf:#x}')
    try:
        for i in range(count):
            # clear cb_flag (u32 at 0xF8, high half of the 8-byte word at 0xF8)
            w = d.kq(d.ctx + O_CB_FLAG)
            poke(d.ctx + O_CB_FLAG, w & 0xFFFFFFFF)
            r = s32(d.call(OPD_BULK, pipe, buf, 0x1000, d.ctx + O_D_CB, d.ctx) & 0xFFFFFFFF)
            if r:
                print('bulk submit failed', hex(r & 0xFFFFFFFF)); break
            t = time.time()
            while time.time() - t < 10:
                flag, res, cnt = struct.unpack('>Iii', d.kpeek(d.ctx + O_CB_FLAG, 12))
                if flag:
                    break
                time.sleep(0.05)
            else:
                print('no data within 10 s (transfer left pending)'); return
            print(f'#{i} result {res:#x} count {cnt}')
            if cnt > 0:
                decode(d.kpeek(buf, min(cnt, 0x400)), cnt)
    finally:
        pass  # pipe and buffer stay open on a pending transfer; freed with the driver


if __name__ == '__main__':
    main()
