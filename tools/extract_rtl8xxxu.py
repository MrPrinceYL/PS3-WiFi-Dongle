#!/usr/bin/env python3
"""Extract the functions and tables the RTL8192CU/RTL8188CUS path needs from Linux
drivers/net/wireless/realtek/rtl8xxxu (core.c, 8192c.c, v6.12) into
src/rtl8192cu/core/rtl8xxxu_ext.c (GPL-2.0-only, like the source). Follows calls to other
functions/tables defined in those files automatically, starting from ROOTS.
Functions in ROOTS lose 'static' so the backend (rtl8192cu_core.c) can call them."""
import re, sys
EXT = 'E:/PS3-Wifi/ext/linux_rtl8xxxu/' if len(sys.argv) < 2 else sys.argv[1]
OUT = 'E:/PS3-Wifi/src/rtl8192cu/core/rtl8xxxu_ext.c' if len(sys.argv) < 3 else sys.argv[2]
ROOTS = [
    # chip specific (8192c.c, rtl8192cu_fops)
    'rtl8192cu_identify_chip', 'rtl8192cu_parse_efuse', 'rtl8192cu_power_on', 'rtl8192cu_init_phy_rf',
    'rtl8192cu_mac_init_table',
    # generic gen1 parts the 8192CU fops point to
    'rtl8xxxu_read_efuse', 'rtl8xxxu_reset_8051', 'rtl8xxxu_init_llt_table', 'rtl8xxxu_gen1_init_phy_bb',
    'rtl8723a_phy_lc_calibrate', 'rtl8xxxu_gen1_phy_iq_calibrate', 'rtl8xxxu_gen1_config_channel',
    'rtl8xxxu_gen1_init_aggregation', 'rtl8xxxu_gen1_enable_rf', 'rtl8xxxu_gen1_disable_rf',
    'rtl8xxxu_gen1_usb_quirks', 'rtl8xxxu_gen1_set_tx_power', 'rtl8xxxu_update_rate_mask',
    'rtl8xxxu_gen1_report_connect', 'rtl8xxxu_power_off',
    # bring-up and runtime
    'rtl8xxxu_init_device', 'rtl8xxxu_set_bssid',
    'rtl8xxxu_write_rfreg', 'rtl8xxxu_read_rfreg', 'rtl8xxxu_write32_mask', 'rtl8xxxu_write16_set',
]
# provided by the shim or the backend (USB register access, firmware file, debug output, mac80211)
SKIP = {'rtl8xxxu_read8', 'rtl8xxxu_read16', 'rtl8xxxu_read32', 'rtl8xxxu_write8', 'rtl8xxxu_write16',
        'rtl8xxxu_write32', 'rtl8xxxu_writeN', 'rtl8xxxu_load_firmware', 'rtl8xxxu_dump_efuse',
        'rtl8xxxu_print_chipinfo', 'rtl8xxxu_identify_vendor_1bit', 'rtl8xxxu_identify_vendor_2bits',
        'rtl8xxxu_config_endian', 'rtl8192cu_led_brightness_set', 'rtl8192cu_load_firmware',
        'rtl8xxxu_debug', 'rtl8xxxu_dma_aggregation', 'rtl8xxxu_dma_agg_timeout', 'rtl8xxxu_dma_agg_pages',
        'rtl8xxxu_ht40_2g',
        'rtl8xxxu_set_mac', 'rtl8xxxu_cam_write'}   # need mac80211 vif/key objects: own versions in the backend
src = ''.join(open(EXT + f, encoding='utf8').read() + '\n' for f in ('8192c.c', 'core.c'))

defs = {}
for m in re.finditer(r'^(?:static\s+)?(?:const\s+)?[A-Za-z_][\w\s\*]*?\b(\w+)\s*(\([^;{]*\))?\s*(?:\[[^\]]*\]\s*)*(=\s*)?\{', src, re.M):
    name = m.group(1)
    start = src.rfind('\n', 0, m.start()) + 1
    i, depth = m.end() - 1, 0
    while True:
        c = src[i]
        if c == '{': depth += 1
        elif c == '}':
            depth -= 1
            if depth == 0: break
        i += 1
    end = i + 1
    if m.group(3):  # table: include trailing ';'
        end = src.index(';', end) + 1
    if name not in defs:
        defs[name] = (start, end)

need, order = set(), []
def visit(n):
    if n in need or n in SKIP or n not in defs: return
    need.add(n)
    s, e = defs[n]
    for ident in set(re.findall(r'\b([a-z_][a-z0-9_]*)\b', src[s:e])):
        if ident != n: visit(ident)
    order.append(n)
for r in ROOTS: visit(r)
missing = [r for r in ROOTS if r not in defs]
if missing:
    sys.exit('roots not found: ' + ' '.join(missing))

def text(n):
    s, e = defs[n]
    t = src[s:e]
    if n in ROOTS:
        t = re.sub(r'^static\s+', '', t)
    return t

keep = sorted(need, key=lambda n: defs[n][0])
with open(OUT, 'w', encoding='utf8', newline='\n') as f:
    f.write('// SPDX-License-Identifier: GPL-2.0-only\n'
            '/* Extracted from Linux drivers/net/wireless/realtek/rtl8xxxu (8192c.c, core.c, v6.12)\n'
            ' * by tools/extract_rtl8xxxu.py. Do not edit; adapt rtl_shim.h instead. */\n'
            '#include "rtl_shim.h"\n\n')
    for m in re.finditer(r'^#define\s+(\w+)[^\n]*(?:\\\n[^\n]*)*', src, re.M):
        f.write(m.group(0) + '\n')
    for n in keep:
        t = text(n)
        if '(' in t[:t.index('{')]:
            hdr = t[:t.index('{')].strip()
            f.write(hdr + ';\n')
    f.write('\n')
    for n in keep:
        f.write(text(n) + '\n\n')
print(f'{len(keep)} definitions -> {OUT}')
print(' '.join(keep))
