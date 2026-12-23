#!/usr/bin/env python3
"""Plays netctl against the network binding of the rt5370 module (src/rt5370/mod/net.c):
EurusCom commands go through the kernel path syscall 726 uses (0xA21B0 -> 0xA70A0 ->
0xA6C9C -> hooked 0xB469C), so replies and events take the same way as for the XMB.
usage: eurus.py step...
  status        worker state and counters (MOD_NET)
  scan          wildcard scan (0x1035 + 0x1033), entries without SSID/BSSID
  connect       directed scan, 0x01ED, 0x1025, 0x1005, 0x1019, 0x1001 like netctl, then 0x1133
  link          0x1133 and 0x1031
  disc          0x1037
  stop | start  remove / reinstall the binding (MOD_NET 1 / 2)
SSID and passphrase come from the local capture (wlankey); neither is printed."""
import struct, sys, time
from rtctl import Drv, poke_bytes, MB_DATA, MB_CALL
from wlankey import passphrase, ssid as own_ssid

K = 0x8000000000000000
OPD_A21B0 = K + 0x313978
MOD_NET = 0x110
d = Drv()
BUF = d.mb + MB_DATA + 0x200   # kernel memory in the mailbox block, room for 0x5bc
RATES = bytes([1, 8, 0x82, 0x84, 0x8b, 0x96, 0x8c, 0x12, 0x98, 0x24, 50, 4, 0xb0, 0x48, 0x60, 0x6c])
ERR = {-1001: 'no probe response', -1002: 'unsupported cipher', -1003: 'auth refused', -1004: 'assoc refused',
       -1005: 'no EAPOL 1/4', -1006: 'no EAPOL 3/4', -1007: 'MIC mismatch (wrong passphrase)', -1008: 'bad key data'}


def ec(cmd, payload=b'', buflen=0, timeout=40):
    """one EurusCom command; returns (kernel result, status, payload, seconds)"""
    n = max(12 + len(payload), buflen)
    req = b'\0' * 12 + payload
    poke_bytes(BUF, req.ljust((len(req) + 7) & ~7, b'\0'))   # the rest is only written by the reply
    t = time.time()
    r, _, out = d.cmd(MB_CALL, (), struct.pack('>8Q', OPD_A21B0, cmd, BUF, n, 0, 0, 0, 0), rlen=8, timeout=timeout)
    dt = time.time() - t
    ret = struct.unpack('>q', out[:8])[0]
    h = d.kpeek(BUF, 12)
    rc, _, st, pl = struct.unpack('<HHHH', h[:8])
    if rc != cmd + 1:
        return ret, None, b'', dt
    return ret, st, d.kpeek(BUF + 12, min(pl, n - 12)) if pl else b'', dt


def net(op=0):
    r, a, out = d.cmd(0x110, (op,), rlen=408, timeout=10 if op != 1 else 15)
    return r, out


def status():
    r, s = net(0)
    f = struct.unpack_from('>Q7I9I', s, 0)
    names = 'run quit boot step hooked rx_flag tx_flags ncmd nev tx_ok tx_err tx_drop rx_ok rx_drop links lost'.split()
    v = dict(zip(names, f[1:]))
    if f[0] != 0x52544E4554:
        print('no net state (module without net.c?)', hex(f[0]))
        return
    v['boot'] = struct.unpack('>i', struct.pack('>I', v['boot']))[0]
    print('net:', ' '.join(f'{k}={v[k]:#x}' if k in ('rx_flag', 'tx_flags') else f'{k}={v[k]}' for k in names))
    log = struct.unpack_from('>16I', s, 72)
    idx = struct.unpack_from('>I', s, 136)[0]
    recent = [log[(idx - 1 - i) % 16] for i in range(min(idx, 16))][::-1]
    print('cmds:', ' '.join(f'{x >> 16:04x}' for x in recent))
    conn, nbss = struct.unpack_from('>iI', s, 160)
    rssi = struct.unpack_from('>4i', s, 168)
    unk = struct.unpack_from('>I', s, 184)[0]
    msrc, foreign = struct.unpack_from('>2I', s, 188)
    for i in range(6):
        c, pl = struct.unpack_from('>HH', s, 196 + 24 * i)
        if c:
            print(f'  echoed {c:#06x} len {pl}: {s[200 + 24 * i:200 + 24 * i + min(pl, 20)].hex(" ")}')
    pf, cs = struct.unpack_from('>2I', s, 340)
    print(f'tx packet flags seen {pf:#x}, checksums computed {cs}')
    eb, idc = struct.unpack_from('>Ii', s, 348)
    print(f'internal module: events blocked {eb}, 0x1037 at start -> {idc:#x}')
    wh, tw = struct.unpack_from('>2I', s, 356)
    cab, rdr = struct.unpack_from('>2I', s, 364)
    print(f'cable-bound redirect hooked {wh}, packets redirected {tw}, cable link {["unknown", "down", "up"][cab] if cab < 3 else cab}, redirect active {rdr}')
    if len(s) >= 408:
        ok, rty, fail, rself, sfc, dea = struct.unpack_from('>6I', s, 384)
        print(f'air TX: acked {ok} retries {rty} given up {fail} ({100 * fail / max(ok + fail, 1):.1f} %)  '
              f'frames from our MAC by another radio {rself} (last fc {sfc:#06x})  last deauth {dea:#x}')
    try:
        st = d.cmd(0x10F, rlen=0x70)[2]
        v = struct.unpack_from('>9I', st, 64)
        print(f'station since last join: rx_frames {v[0]} rx_eth {v[1]} tx_eth {v[2]} rekeys {v[3]} '
              f'ucast_for_us {v[6]} not_decrypted {v[7]} mcast_delivered {v[8]}  link {"802.11n (HT + WMM)" if st[100] == 1 else "legacy (11g)"}')
    except Exception as e:
        print('MOD_STA failed', e)
    print(f'mac from: {"internal module" if msrc == 1 else "dongle EEPROM" if msrc == 2 else "learned from stack" if msrc == 3 else "netdev (stack address)" if msrc == 4 else "?"}  stack frames with other source MAC: {foreign}')
    head = s[146:160]
    print(f'mac set: {s[140:146] != bytes(6)}  last tx ethertype {head[12:14].hex()}  conn_ret {conn} {ERR.get(conn, "")}'
          f'  nbss {nbss} rssi {rssi[:min(nbss, 4)]}  unknown_cmd {unk:#x}')


def entries(p):
    out, o = [], 1
    for _ in range(p[0] if p else 0):
        sz = struct.unpack_from('<H', p, o)[0]
        e = p[o + 2:o + 2 + sz]
        ies, k, info = e[19:], 0, {}
        while k + 2 <= len(ies):
            info.setdefault(ies[k], ies[k + 2:k + 2 + ies[k + 1]])
            k += 2 + ies[k + 1]
        out.append((e, info))
        o += 2 + sz
    return out


def show(p, mine):
    for i, (e, info) in enumerate(entries(p)):
        ch = info.get(3, b'?')[0] if 3 in info else '?'
        tag = ' <- own network' if info.get(0) == mine else ''
        print(f'  #{i} size {len(e)} quality {e[6]} ch {ch} cap {struct.unpack_from("<H", e, 17)[0]:#06x}'
              f' rsn {48 in info}{tag}')


def scan(directed=None):
    s = directed or b''
    pl = bytes([0, 1, 0x64, 0, 0, 0, 0, 0, 0, 0, 3, 13]) + bytes(range(1, 14)) + bytes([0, len(s)]) + s
    r, st, _, dt = ec(0x1035, pl)
    print(f'0x1035 scan: ret {r:#x} status {st} ({dt:.1f} s)')
    r, st, p, dt = ec(0x1033, buflen=0x5bc)
    print(f'0x1033 results: ret {r:#x} status {st}, {p[0] if p else 0} BSS in {len(p)} bytes')
    return p


def connect():
    mine = own_ssid()
    p = scan(mine)
    show(p, mine)
    own = [(e, info) for e, info in entries(p) if info.get(0) == mine]
    if not own:
        sys.exit('own network not found')
    e, info = own[0]
    ch = info[3][0]
    for cmd, pl in ((0x01ED, bytes.fromhex('0000000001 02ff16040a16'.replace(' ', ''))), (0x1025, bytes(4))):
        r, st, _, dt = ec(cmd, pl)
        print(f'{cmd:#06x}: ret {r:#x} status {st}')
    bss = b'\0\0\2\0' + e[:6] + e[17:19] + bytes([3, 1, ch, 0, len(mine)]) + mine + RATES
    r, st, _, dt = ec(0x1005, bss)
    print(f'0x1005 target (ch {ch}): ret {r:#x} status {st}')
    wpa = b'\1\1\0' + passphrase().ljust(64, b'\0') + b'\0' + bytes.fromhex('000fac04000fac04000fac02')
    r, st, _, dt = ec(0x1019, wpa)
    print(f'0x1019 wpa: ret {r:#x} status {st}')
    r, st, _, dt = ec(0x1001, b'\0')
    print(f'0x1001 assoc: ret {r:#x} status {st} ({dt:.1f} s until the caller was released)')
    link()


def link():
    r, st, p, dt = ec(0x1133, bytes(14))
    print(f'0x1133 link: ret {r:#x} status {st} state {p[4] if len(p) > 4 else "?"} (2 associated, 4 not)')
    r, st, p, dt = ec(0x1031, bytes(2))
    print(f'0x1031 state: ret {r:#x} status {st} {p.hex()}')


if __name__ == '__main__':
    for step in sys.argv[1:] or ['status']:
        if step == 'status':
            status()
        elif step == 'scan':
            show(scan(), own_ssid())
        elif step == 'connect':
            connect()
        elif step == 'link':
            link()
        elif step == 'disc':
            r, st, _, dt = ec(0x1037, b'\0')
            print(f'0x1037 disassoc: ret {r:#x} status {st}')
        elif step == 'plog':
            r, a, out = d.cmd(0x110, (3,), rlen=16 * 64, timeout=15)
            PN = {1: 'ICMP', 6: 'TCP', 17: 'UDP'}
            t0 = None
            for i in range(a[5]):
                di, pr, ln, ty, sp, dp, tf, bc, ms = struct.unpack_from('>BBHHHHBBI', out, 16 * i)
                t0 = t0 if t0 is not None else ms
                if di == 3:
                    print(f'{(ms - t0) / 1000:8.3f} -- EurusCom {sp:#06x}')
                    continue
                if di == 4:
                    print(f'{(ms - t0) / 1000:8.3f} -- link {"up" if sp == 1 else "down" if sp == 0 else f"join failed -{sp & 0xfff}"}')
                    continue
                what = {0x0806: 'ARP', 0x86dd: 'IPv6', 0x888e: 'EAPOL'}.get(ty, f'{ty:#06x}')
                if ty == 0x0806:
                    ip = lambda v: f'x.x.{v >> 8}.{v & 255}'
                    what = (f'ARP {"request" if tf == 1 else "reply" if tf == 2 else tf} '
                            f'sender {ip(sp) if pr else "0.0.0.0 (probe)"} target {ip(dp)}')
                if ty == 0x0800:
                    what = PN.get(pr, f'IP/{pr}')
                    if pr in (6, 17):
                        what += f' {sp}->{dp}'
                    if pr == 6:
                        what += ' ' + ''.join(c for c, b in zip('FSRPAU', range(6)) if tf >> b & 1)
                    if pr == 1:
                        what += f' type {sp}'
                print(f'{(ms - t0) / 1000:8.3f} { {1: "TX", 5: "TXw", 6: "INJ"}.get(di, "RX") } {"bc" if bc else "uc"} {ln:5} {what}')
        elif step == 'stop':
            print('stop:', net(1)[0])
        elif step == 'start':
            print('start:', net(2)[0])
        else:
            sys.exit(__doc__)
