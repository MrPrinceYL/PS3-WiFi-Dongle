#!/usr/bin/env python3
"""Drive the rt5370 development driver on the PS3 from the PC (webMAN peek/poke).

The driver (src/rt5370/drv) runs a kernel thread polling a mailbox:
  +0 u32 req, +4 u32 done, +8 cmd, +0xc ret, +0x10 a[8], +0x40 data[0x1000], +0x1040 fw[0x1000]
usage:
  rtctl.py info                    driver state
  rtctl.py rd <reg>                read 32-bit MAC register
  rtctl.py wr <reg> <val>          write 32-bit MAC register
  rtctl.py fw                      load firmware (rt2800usb sequence)
"""
import struct, sys, time, urllib.request
from wm_peek import peek, q, HOST, http_get

STATE_URL = 'ftp://192.168.178.121/dev_hdd0/tmp/rtprobe.state'
CTX_OFF = 0x1600   # RT_CTX_OFF (drv.h)
MB_PING, MB_CTRL, MB_FWLOAD, MB_PEEK, MB_CALL, MB_QUIT = 1, 2, 3, 4, 5, 9
MB_DATA = 0x40


def poke(addr, val):
    addr &= 0x0FFFFFFFFFFFFFFF
    http_get(f'{HOST}/poke.lv2?{addr:X}={val:016X}')


def poke_bytes(addr, data):
    data = data.ljust((len(data) + 7) // 8 * 8, b'\0')
    for o in range(0, len(data), 8):
        poke(addr + o, int.from_bytes(data[o:o + 8], 'big'))


class Drv:
    def __init__(self):
        res = int(urllib.request.urlopen(STATE_URL, timeout=10).read().split()[0], 16)  # "addr [uptime]"
        self.ctx = res + CTX_OFF
        if q(self.ctx) != 0x5254353337304B4D:
            sys.exit('driver not loaded (magic mismatch)')
        self.mb = q(self.ctx + 0xB0)   # offsetof(struct rt_ctx, mbox)

    def cmd(self, cmd, args=(), data=b'', rlen=0, timeout=10.0):
        """Runs one mailbox command; only 8-byte words that changed are poked."""
        if getattr(self, 'resync', False) or not hasattr(self, 'cache'):
            self.resync = False
            h = peek(self.mb, 0x30)
            self.cache = {o: h[o:o + 8] for o in range(8, 0x30, 8)}
            self.seq = struct.unpack_from('>I', h, 4)[0]
            if struct.unpack_from('>I', h, 0)[0] != self.seq:
                time.sleep(0.5)  # a command still running: wait for it once
                h = peek(self.mb, 0x30)
                self.seq = struct.unpack_from('>I', h, 4)[0]
                if struct.unpack_from('>I', h, 0)[0] != self.seq:
                    raise RuntimeError('mailbox busy')
        a = list(args) + [0] * (8 - len(args))
        if data:
            poke_bytes(self.mb + MB_DATA, data)
        hdr = struct.pack('>Ii8I', cmd, 0, *a)
        for o in range(0, 0x28, 8):
            w = hdr[o:o + 8]
            if self.cache.get(8 + o) != w:
                poke(self.mb + 8 + o, int.from_bytes(w, 'big'))
                self.cache[8 + o] = w
        req = self.seq + 1
        try:
            poke(self.mb, req << 32 | self.seq)
        except Exception:
            self.resync = True   # unknown whether the driver saw the new req
            raise
        t = time.time()
        n = MB_DATA + rlen
        while True:
            try:
                h = peek(self.mb, n)
                if struct.unpack_from('>I', h, 4)[0] == req:
                    break
            except Exception:
                pass             # transient webMAN failure: the command still completes
            if time.time() - t > timeout:
                self.resync = True
                raise RuntimeError('mailbox timeout')
            time.sleep(0.02)
        self.seq = req
        # the driver rewrites ret and a[5], a[6]: refresh the cache from what we read
        for o in range(8, 0x30, 8):
            self.cache[o] = h[o:o + 8]
        ret = struct.unpack_from('>i', h, 12)[0]
        ra = struct.unpack_from('>8I', h, 0x10)
        return ret, ra, h[MB_DATA:MB_DATA + rlen]

    def ctrl_in(self, req, value, index, n):
        r, a, out = self.cmd(MB_CTRL, (0xC0, req, value, index, n), rlen=n)
        if r or a[5]:
            raise RuntimeError(f'ctrl in {req:#x} {value:#x} {index:#x}: ret {r:#x} cb {a[5]:#x}')
        return out

    def ctrl_out(self, req, value, index, data=b''):
        r, a, _ = self.cmd(MB_CTRL, (0x40, req, value, index, len(data)), data)
        if r or a[5]:
            raise RuntimeError(f'ctrl out {req:#x} {value:#x} {index:#x}: ret {r:#x} cb {a[5]:#x}')

    def kpeek(self, addr, n):
        r, _, out = self.cmd(MB_PEEK, (n,), struct.pack('>Q', addr), rlen=n)
        return out

    def kq(self, addr):
        return struct.unpack('>Q', self.kpeek(addr, 8))[0]

    def call(self, opd, *args):
        """development only: call a kernel function by OPD address"""
        a = list(args) + [0] * (7 - len(args))
        r, _, out = self.cmd(MB_CALL, (), struct.pack('>8Q', opd, *[x & 0xFFFFFFFFFFFFFFFF for x in a]), rlen=8)
        return struct.unpack('>Q', out)[0]

    def rd(self, reg):
        return struct.unpack('<I', self.ctrl_in(0x07, 0, reg, 4))[0]

    def wr(self, reg, val):
        self.ctrl_out(0x06, 0, reg, struct.pack('<I', val & 0xFFFFFFFF))

    def load_firmware(self):
        """rt2800_load_firmware + rt2800usb_write_firmware for RT5390/RT5370."""
        log = print
        self.wr(0x1208, 0)                               # AUTOWAKEUP_CFG
        for _ in range(100):                             # wait_csr_ready
            v = self.rd(0x1000)
            if v not in (0, 0xFFFFFFFF):
                break
        log(f'MAC_CSR0 {v:08x}')
        g = self.rd(0x0208)                              # disable_wpdma
        self.wr(0x0208, (g & ~0xF) | 0x40)
        mode = struct.unpack('<I', self.ctrl_in(0x01, 0x11, 0, 4))[0]   # autorun detect
        log(f'autorun mode {mode:08x}')
        if mode & 3 == 2:
            log('NIC in AutoRun mode, firmware upload skipped')
        else:
            r, a, _ = self.cmd(MB_FWLOAD, (0x3000, 0x1000), timeout=60)
            if r:
                raise RuntimeError(f'firmware upload failed {r:#x} at {a[5]:#x}')
            log('firmware written (4096 bytes at 0x3000)')
        self.wr(0x7014, 0xFFFFFFFF)                      # H2M_MAILBOX_CID
        self.wr(0x701C, 0xFFFFFFFF)                      # H2M_MAILBOX_STATUS
        self.ctrl_out(0x01, 0x08, 0)                     # USB_DEVICE_MODE = FIRMWARE
        time.sleep(0.01)
        self.wr(0x7010, 0)                               # H2M_MAILBOX_CSR
        for i in range(100):
            v = self.rd(0x0400)                          # PBF_SYS_CTRL
            if v & 0x80:
                break
        else:
            raise RuntimeError(f'PBF system register not ready ({v:08x})')
        log(f'PBF_SYS_CTRL {v:08x} ready')
        g = self.rd(0x0208)
        self.wr(0x0208, (g & ~0xF) | 0x40)
        self.wr(0x7028, 0)                               # H2M_BBP_AGENT
        self.wr(0x7010, 0)
        self.wr(0x7024, 0)                               # H2M_INT_SRC
        self.mcu_request(0x72, 0, 0, 0)                  # MCU_BOOT_SIGNAL
        time.sleep(0.01)
        log('firmware running')

    def mcu_request(self, command, token, arg0, arg1):
        for _ in range(100):
            v = self.rd(0x7010)
            if not v & 0xFF000000:
                break
        else:
            raise RuntimeError('MCU busy')
        self.wr(0x7010, 0x01000000 | token << 16 | arg1 << 8 | arg0)
        self.wr(0x0404, command)                         # HOST_CMD_CSR


def main():
    d = Drv()
    c = sys.argv[1] if len(sys.argv) > 1 else 'info'
    if c == 'info':
        r = d.cmd(MB_PING)[0]
        print(f'ctx {d.ctx:#x} mbox {d.mb:#x} ping {r:#x}')
    elif c == 'rd':
        print(f'{d.rd(int(sys.argv[2], 16)):08x}')
    elif c == 'wr':
        d.wr(int(sys.argv[2], 16), int(sys.argv[3], 16))
    elif c == 'peek':
        a = int(sys.argv[2], 16); n = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0x40
        b = d.kpeek(a, n)
        for i in range(0, n, 16):
            print(f'{a + i:016x}  {b[i:i+16].hex(" ")}')
    elif c == 'fw':
        d.load_firmware()
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
