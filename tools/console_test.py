#!/usr/bin/env python3
"""Console test of the USB Wi-Fi driver, one step at a time (CLAUDE.md, "Test sequence").
Each step checks what it can over the network and stops at the first deviation; a step
that needs a hand on the console says so and waits for it.

usage: console_test.py STEP
  pre       reachability, state on the console (changes nothing)
  deploy    upload rtdrv.bin, module images, rtwifi.sprx and the app PKG (install via webMAN; the
            old app does not know the new driver layout); removes the symbol cache so the next
            boot checks the 4.84 table again
  boot      after a reboot: plugin log (symbols, driver, module), connection over the dongle
  swap      dongle swap (hand): the other module must start by itself
  toggle    switch off and on in the app (hand): module stops, then starts again
  log       print the plugin log (any time; over cable if the dongle is down)
  rollback  put the backed-up files from before deploy back (then restart by hand)
Plan, expected results and what to do on failure: docs/08_Console_Test_Plan.md.
The plugin log and the status contain no SSID, BSSID or MAC."""
import ftplib, io, os, re, subprocess, sys, time, urllib.request

PS3 = os.environ.get('PS3', '192.168.178.121')
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
USRDIR = '/dev_hdd0/game/EURUSNIF0/USRDIR'
PLUGIN = '/dev_hdd0/plugins/rtwifi.sprx'
LOG = '/dev_hdd0/tmp/rtwifi_plugin.txt'
SYMS = '/dev_hdd0/tmp/rtwifi_syms.bin'
GUARD = '/dev_hdd0/tmp/rtwifi_boot.txt'
ENABLED = '/dev_hdd0/tmp/rtwifi_enabled.txt'
SC_TABLE_484 = 0x8000000000363BE0
MODULES = {'Ralink RT5370', 'Realtek RTL8192CU'}
BACKUP = '/dev_hdd0/tmp/rtwifi_backup'                 # on the console: files from before deploy
LOCAL_BACKUP = os.path.join(ROOT, 'build', 'console_backup')   # the same on the PC (gitignored)
DEPLOYED = [(f'{USRDIR}/rtdrv.bin', 'rtdrv.bin'), (f'{USRDIR}/rtmod.bin', 'rtmod.bin'),
            (f'{USRDIR}/rtlmod.bin', 'rtlmod.bin'), (PLUGIN, 'rtwifi.sprx')]


class Fail(Exception):
    pass


def ok(msg):
    print('  ok  ', msg)


def check(cond, msg):
    if not cond:
        raise Fail(msg)
    ok(msg)


def http(path, timeout=8):
    try:
        with urllib.request.urlopen(f'http://{PS3}{path}', timeout=timeout) as r:
            return r.status
    except Exception:
        return None


def ftp():
    f = ftplib.FTP()
    f.connect(PS3, 21, timeout=15)
    f.login()
    return f


def get(path):
    """file content, or None if it does not exist"""
    b = io.BytesIO()
    try:
        with ftp() as f:
            f.retrbinary('RETR ' + path, b.write)
    except ftplib.error_perm:
        return None
    return b.getvalue()


def put_bytes(data, remote):
    with ftp() as f:
        f.storbinary('STOR ' + remote, io.BytesIO(data))


def put(local, remote):
    with open(local, 'rb') as src:
        put_bytes(src.read(), remote)
    ok(f'{os.path.basename(local)} -> {remote} ({os.path.getsize(local)} bytes)')
    if get(remote) != open(local, 'rb').read():
        raise Fail(f'{remote}: read back differs from the upload')


def remove(path):
    try:
        with ftp() as f:
            f.delete(path)
    except ftplib.error_perm:
        pass


def wait_up(seconds, why):
    print(f'  ..   waiting for the console ({why}, at most {seconds} s)')
    end = time.time() + seconds
    while time.time() < end:
        if http('/', timeout=4) == 200:
            return True
        time.sleep(5)
    return False


def hand(msg):
    print(f'\n  >>   BY HAND: {msg}')
    input('       press Enter when done ')


def log_lines():
    raw = get(LOG)
    if raw is None:
        raise Fail('no plugin log ' + LOG)
    out = []
    for line in raw.decode('latin-1').splitlines():
        m = re.match(r'(.*) 0x([0-9a-f]+)$', line)
        if m:
            out.append((m.group(1), int(m.group(2), 16)))
    return out


def last(lines, msg):
    v = [x for m, x in lines if m == msg]
    return v[-1] if v else None


def s32(v):
    return v - (1 << 64) if v is not None and v >> 63 else v


def show_log(lines):
    for m, v in lines:
        print(f'        | {m} {v:#x}')


def status():
    r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'eurus.py'), 'status'],
                       capture_output=True, text=True, timeout=120)
    print('\n'.join('        | ' + l for l in r.stdout.splitlines()))
    m = re.search(r'conn_ret (-?\d+)', r.stdout)
    return int(m.group(1)) if m else None


# ---- steps ----
def step_pre():
    check(http('/') == 200, f'webMAN answers on {PS3}')
    check(get('/dev_hdd0/boot_plugins.txt') is not None, 'FTP works')
    bp = get('/dev_hdd0/boot_plugins.txt').decode('latin-1')
    print(f'        boot_plugins.txt lists rtwifi: {PLUGIN in bp}')
    print(f'        enabled file: {get(ENABLED)!r}  guard left over: {get(GUARD) is not None}')
    for name in ('rtdrv.bin', 'rtmod.bin', 'rtlmod.bin'):
        rem = get(f'{USRDIR}/{name}')
        loc = os.path.join(ROOT, 'src/eurus_sniffer/app/pkgfiles/USRDIR', name)
        same = rem is not None and os.path.exists(loc) and rem == open(loc, 'rb').read()
        print(f'        {name}: on console {len(rem) if rem else "missing"}, same as build: {same}')
    rem = get(PLUGIN)
    loc = os.path.join(ROOT, 'src/rt5370/plugin/rtwifi.sprx')
    print(f'        rtwifi.sprx same as build: {rem == open(loc, "rb").read() if rem else "missing"}')


def step_deploy():
    check(http('/') == 200, 'console reachable')
    # backup of what runs now, on the console and on the PC, unless an earlier deploy made one
    os.makedirs(LOCAL_BACKUP, exist_ok=True)
    with ftp() as f:
        try:
            f.mkd(BACKUP)
        except ftplib.error_perm:
            pass
    for remote, name in DEPLOYED:
        if get(f'{BACKUP}/{name}') is not None:
            ok(f'backup of {name} exists (from an earlier deploy), kept')
            continue
        data = get(remote)
        if data is None:
            continue
        put_bytes(data, f'{BACKUP}/{name}')
        open(os.path.join(LOCAL_BACKUP, name), 'wb').write(data)
        ok(f'backup {name} ({len(data)} bytes)')
    for name in ('rtdrv.bin', 'rtmod.bin', 'rtlmod.bin'):
        put(os.path.join(ROOT, 'src/eurus_sniffer/app/pkgfiles/USRDIR', name), f'{USRDIR}/{name}')
    put(os.path.join(ROOT, 'src/rt5370/plugin/rtwifi.sprx'), PLUGIN)
    remove(SYMS)
    ok('symbol cache removed')
    # always: the app shares the loader (and the driver layout) with the plugin
    put(os.path.join(ROOT, 'build/PS3_USB_WiFi_Driver.pkg'), '/dev_hdd0/packages/PS3_USB_WiFi_Driver.pkg')
    http('/install.ps3/dev_hdd0/packages/PS3_USB_WiFi_Driver.pkg', timeout=60)
    print('        PKG install started (if it hangs: install it in the Package Manager)')
    print('\n  next: restart the console BY HAND (the old plugin and driver still run), then: boot')


def step_boot():
    if not wait_up(240, 'after the restart'):
        raise Fail('console not reachable: dongle did not connect (cable plugged in to read the log?)')
    ok('console reachable without cable (over the dongle)')
    time.sleep(5)
    lines = log_lines()
    show_log(lines)
    names = [m for m, _ in lines]
    check('last start did not finish: switched off' not in names, 'no fail-safe shutdown')
    check('syms: not 4.84 CEX, searching the kernel' not in names, '4.84 table accepted, no kernel search')
    table = last(lines, 'syms: syscall table') or last(lines, 'syms: from cache, syscall table')
    check(table == SC_TABLE_484, 'syscall table at the 4.84 address')
    print(f'        symbols from: {"cache" if "syms: from cache, syscall table" in names else "4.84 table"}')
    check(last(lines, 'driver load') == 0, 'driver loaded')
    check(last(lines, 'drv: event syscall') in range(880, 890), 'event syscall hooked in 880..889')
    check(s32(last(lines, 'mod: init')) == 0 and s32(last(lines, 'mod: start')) == 0, 'module started')
    check(any(n in MODULES for n in names), 'module images found')
    syms = get(SYMS)
    check(syms is not None and len(syms) > 300, 'symbol cache written')
    check(get(GUARD) is None, 'guard file gone')
    conn = status()
    check(conn == 0, 'station connected (conn_ret 0)')


def step_swap():
    before = len(log_lines())
    hand('pull the dongle, plug in the other one (RT5370 <-> RTL8192CU)')
    if not wait_up(120, 'new dongle connecting'):
        raise Fail('not reachable after the swap: read the log over cable')
    lines = log_lines()
    new = lines[before:] if len(lines) >= before else lines
    show_log(new)
    names = [m for m, _ in new]
    check(any(m == 'mod: freed stopped module' for m in names), 'old module stopped and freed')
    check(s32(last(new, 'mod: start')) == 0, 'new module started')
    check(status() == 0, 'station connected over the new dongle')


def step_toggle():
    before = len(log_lines())
    hand('start the app "USB Wi-Fi driver" in the XMB once (OFF); the PS3 then has no network')
    hand('start the app once more (ON)')
    if not wait_up(120, 'switched on again'):
        raise Fail('not reachable after switching on')
    new = log_lines()[before:]
    show_log(new)
    names = [m for m, _ in new]
    check('mod: freed stopped module' in names, 'switching off stopped the module')
    check(s32(last(new, 'mod: start')) == 0, 'switching on started it again')
    check(get(ENABLED) in (b'1', b'1\n', None), 'enabled file says on')


def step_log():
    show_log(log_lines())


def step_rollback():
    check(http('/') == 200, 'console reachable (cable and wired profile if the dongle is down)')
    for remote, name in DEPLOYED:
        data = get(f'{BACKUP}/{name}')
        if data is None and os.path.exists(os.path.join(LOCAL_BACKUP, name)):
            data = open(os.path.join(LOCAL_BACKUP, name), 'rb').read()
        if data is None:
            print(f'        no backup of {name}')
            continue
        put_bytes(data, remote)
        check(get(remote) == data, f'{name} restored')
    remove(SYMS)
    remove(GUARD)
    put_bytes(b'1', ENABLED)
    ok('switched on, guard and symbol cache removed')
    print('\n  next: restart the console by hand; the old version starts again')


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    step = sys.argv[1]
    fn = {'pre': step_pre, 'deploy': step_deploy, 'boot': step_boot,
          'swap': step_swap, 'toggle': step_toggle, 'log': step_log, 'rollback': step_rollback}.get(step)
    if not fn:
        sys.exit(__doc__)
    print(f'== {step}')
    try:
        fn()
    except Fail as e:
        print(f'  FAIL {e}')
        sys.exit(1)
    print('== passed')


if __name__ == '__main__':
    main()
