#!/usr/bin/env python3
"""802.11 station test on the RT5370 kernel module: probe -> auth -> assoc -> wait for EAPOL 1/4.
usage: mlme.py <ssid> [channel]   (radio must be up: rtmod.py fw probe radio mac ch<N>)"""
import ctypes, os, struct, sys, time
import rtmod
from wlankey import passphrase
from rtmod import mcmd, MOD_TX, MOD_RX, MOD_PROBE
MOD_SETKEY = 0x10B
WCID_AP = 33

HERE = os.path.dirname(os.path.abspath(__file__))
LLC_EAPOL = b'\xaa\xaa\x03\x00\x00\x00\x88\x8e'




RATES = bytes([1, 8, 0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24]) + bytes([50, 4, 0x30, 0x48, 0x60, 0x6c])


def hdr(fc, da, sa, bssid):
    return struct.pack('<HH', fc, 0x013a) + da + sa + bssid + b'\0\0'


def tx(fr, ack=True):
    r = mcmd(MOD_TX, (len(fr), 1 if ack else 0), fr)[0]
    if r:
        print('tx failed', r)
    return r


def rx(fc, mask, ms, want=None):
    """next frame with (fc & mask) == fc addressed to us, or None"""
    end = time.time() + ms / 1000
    while time.time() < end:
        r, a, out, dt = mcmd(MOD_RX, (max(50, int((end - time.time()) * 1000)), fc, mask), rlen=0x200, timeout=10)
        if r:
            return None
        mpdu = (struct.unpack_from('<I', out, 4)[0] >> 16) & 0xFFF
        fr = out[20:20 + mpdu]
        if fr[4:10] == want:
            return fr
    return None


def ies(body):
    d, i = {}, 0
    while i + 2 <= len(body):
        d.setdefault(body[i], body[i + 2:i + 2 + body[i + 1]])
        i += 2 + body[i + 1]
    return d


lib = ctypes.CDLL(os.path.join(HERE, '..', 'src', 'rt5370', 'host', 'librt5370host.so'))
lib.wc_hmac_sha1.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p]


def main():
    ssid = sys.argv[1].encode()
    ch = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    me = mcmd(MOD_PROBE, rlen=8)[2][:6]
    bc = b'\xff' * 6
    for attempt in range(4):
        tx(hdr(0x0040, bc, me, bc) + bytes([0, len(ssid)]) + ssid + RATES + bytes([3, 1, ch]), ack=False)
        pr = rx(0x50, 0xFC, 1500, me)
        if pr:
            break
    if not pr:
        sys.exit('no probe response')
    bssid = pr[16:22]
    e = ies(pr[36:])
    rsn = e.get(48)
    print(f'AP {bssid.hex(":")} cap {struct.unpack_from("<H", pr, 34)[0]:#06x} RSN {rsn.hex() if rsn else None}')
    # open system authentication
    tx(hdr(0x00B0, bssid, me, bssid) + struct.pack('<HHH', 0, 1, 0))
    au = rx(0xB0, 0xFC, 2500, me)
    if not au:
        sys.exit('no auth response')
    alg, seq, status = struct.unpack_from('<HHH', au, 24)
    print(f'auth: alg {alg} seq {seq} status {status}')
    if status:
        sys.exit(1)
    # association with RSN: group cipher as the AP announces, pairwise CCMP, AKM PSK
    group = rsn[2:6] if rsn else b'\x00\x0f\xac\x04'
    my_rsn = b'\x01\x00' + group + b'\x01\x00\x00\x0f\xac\x04' + b'\x01\x00\x00\x0f\xac\x02' + b'\x00\x00'
    body = struct.pack('<HH', 0x0431, 10) + bytes([0, len(ssid)]) + ssid + RATES + bytes([48, len(my_rsn)]) + my_rsn
    tx(hdr(0x0000, bssid, me, bssid) + body)
    ar = rx(0x10, 0xFC, 2500, me)
    if not ar:
        sys.exit('no assoc response')
    cap, status, aid = struct.unpack_from('<HHH', ar, 24)
    print(f'assoc: status {status} aid {aid & 0x3fff}')
    if status:
        sys.exit(1)
    handshake(me, bssid, ssid, bytes([48, len(my_rsn)]) + my_rsn)


def eapol_rx(me, ms):
    end = time.time() + ms / 1000
    while time.time() < end:
        fr = rx(0x08, 0x0C, 1000, me)
        if fr is None:
            continue
        hl = 26 if fr[0] & 0x80 else 24
        if fr[hl:hl + 8] == LLC_EAPOL:
            k = fr[hl + 8:]
            return k[:4 + struct.unpack_from('>H', k, 2)[0]]
    return None


def eapol_tx(me, bssid, ver, info, replay, nonce, data, kck):
    body = struct.pack('>BH', 2, info) + struct.pack('>H', 0) + replay + nonce + b'\0' * 16 + b'\0' * 8 + \
        b'\0' * 8 + b'\0' * 16 + struct.pack('>H', len(data)) + data
    k = bytearray(struct.pack('>BBH', ver, 3, len(body)) + body)
    mic = ctypes.create_string_buffer(20)
    parts = (ctypes.c_char_p * 1)(bytes(k))
    lens = (ctypes.c_uint * 1)(len(k))
    lib.wc_hmac_sha1(kck, 16, parts, lens, 1, mic)
    k[81:97] = mic.raw[:16]
    tx(hdr(0x0108, bssid, me, bssid) + LLC_EAPOL + bytes(k))


def mic_ok(k, kck):
    z = bytearray(k)
    z[81:97] = b'\0' * 16
    mic = ctypes.create_string_buffer(20)
    lib.wc_hmac_sha1(kck, 16, (ctypes.c_char_p * 1)(bytes(z)), (ctypes.c_uint * 1)(len(z)), 1, mic)
    return mic.raw[:16] == k[81:97]


def handshake(me, bssid, ssid, rsn_ie):
    t0 = time.time()
    pmk = ctypes.create_string_buffer(32)
    lib.wc_wpa_psk(passphrase(), ssid, len(ssid), pmk)
    k1 = eapol_rx(me, 3000)
    if not k1:
        sys.exit('no EAPOL 1/4')
    info = struct.unpack_from('>H', k1, 5)[0]
    replay, anonce = k1[9:17], k1[17:49]
    print(f'1/4: key_info {info:#06x}')
    snonce = os.urandom(32)
    ptk = ctypes.create_string_buffer(48)
    lib.wc_ptk(pmk, bssid, me, anonce, snonce, ptk)
    kck, kek, tk = ptk.raw[:16], ptk.raw[16:32], ptk.raw[32:48]
    eapol_tx(me, bssid, k1[0], 0x010a, replay, snonce, rsn_ie, kck)
    print('2/4 sent')
    k3 = eapol_rx(me, 3000)
    if not k3:
        sys.exit('no EAPOL 3/4 (wrong key?)')
    info = struct.unpack_from('>H', k3, 5)[0]
    print(f'3/4: key_info {info:#06x} MIC {"OK" if mic_ok(k3, kck) else "BAD"}')
    if not mic_ok(k3, kck):
        sys.exit(1)
    dl = struct.unpack_from('>H', k3, 97)[0]
    kd = ctypes.create_string_buffer(dl)
    if lib.wc_aes_unwrap(kek, k3[99:99 + dl], dl, kd):
        sys.exit('key data unwrap failed')
    kd, i, gtk = kd.raw[:dl - 8], 0, None
    while i + 2 <= len(kd) and kd[i] != 0:
        if kd[i] == 0xdd and kd[i + 2:i + 6] == b'\x00\x0f\xac\x01':
            gtk_id, gtk = kd[i + 6] & 3, kd[i + 8:i + 2 + kd[i + 1]]
        i += 2 + kd[i + 1]
    print(f'GTK: id {gtk_id if gtk else None} len {len(gtk) if gtk else 0}')
    eapol_tx(me, bssid, k3[0], 0x030a, k3[9:17], b'\0' * 32, b'', kck)
    print(f'4/4 sent: handshake complete in {time.time() - t0:.1f} s')
    print('set pairwise key', mcmd(MOD_SETKEY, (1, WCID_AP, 0), bssid + b'\0\0' + tk)[0])
    print('set group key', mcmd(MOD_SETKEY, (0, 0, gtk_id), b'\xff' * 6 + b'\0\0' + gtk[:16])[0])
    arp_test(me, bssid)


def arp_test(me, bssid, pn0=1):
    """ARP probe (sender IP 0.0.0.0) for the router, CCMP-encrypted by the hardware"""
    gw = bytes([192, 168, 178, 1])
    arp = struct.pack('>HHBBH', 1, 0x0800, 6, 4, 1) + me + b'\0' * 4 + b'\0' * 6 + gw
    body = b'\xaa\xaa\x03\x00\x00\x00\x08\x06' + arp
    for pn in range(pn0, pn0 + 3):
        fr = hdr(0x4108, bssid, me, b'\xff' * 6) + body        # ToDS | Protected
        iv = pn & 0xFF | (pn >> 8 & 0xFF) << 8 | 0x20 << 24     # PN0 PN1 rsvd keyid/ExtIV
        eiv = pn >> 16 & 0xFFFFFFFF
        r = mcmd(MOD_TX, (len(fr), 1, WCID_AP, iv, eiv), fr)[0]
        print(f'tx encrypted ARP pn {pn}: {r}')
        end = time.time() + 2
        while time.time() < end:
            r, a, out, dt = mcmd(MOD_RX, (1000, 0x08, 0x0C), rlen=0x200, timeout=10)
            if r:
                break
            plen = struct.unpack_from('<I', out, 0)[0] & 0xFFFF
            w0 = struct.unpack_from('<I', out, 4)[0]
            mpdu = (w0 >> 16) & 0xFFF
            rxd = struct.unpack_from('<I', out, 4 + plen)[0] if 4 + plen + 4 <= len(out) else 0
            fr = out[20:20 + mpdu]
            if fr[4:10] != me and fr[4:10] != b'\xff' * 6:
                continue
            hl = 26 if fr[0] & 0x80 else 24
            if rxd & 0x4000 and hl % 4:
                hl += 2
            llc = fr[hl:hl + 8]
            print(f'  rx data fc {fr[0] | fr[1] << 8:04x} to {fr[4:10].hex(":")} wcid {w0 & 0xff} rxd {rxd:#x} '
                  f'decrypted {bool(rxd & 0x10000)} cipher_err {(rxd >> 9) & 3} llc {llc.hex()}')
            if llc[6:8] == b'\x08\x06' and fr[hl + 8 + 7] == 2:
                a = fr[hl + 8:]
                print(f'  ARP reply: {".".join(map(str, a[14:18]))} is at {a[8:14].hex(":")}')
                return
    print('no ARP reply')


if __name__ == '__main__':
    main()
