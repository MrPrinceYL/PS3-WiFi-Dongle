#!/usr/bin/env python3
"""Extract the functions and tables the RT5390/RT5370 path needs from Linux rt2800lib.c
into src/rt5370/core/rt2800_ext.c (GPL-2.0, like the source). Follows calls to other
functions/tables defined in rt2800lib.c automatically, starting from ROOTS."""
import re, sys
SRC = 'E:/PS3-Wifi/ext/linux_rt2x00/rt2800lib.c' if len(sys.argv) < 2 else sys.argv[1]
OUT = 'E:/PS3-Wifi/src/rt5370/core/rt2800_ext.c' if len(sys.argv) < 3 else sys.argv[2]
ROOTS = ['rt2800_init_registers', 'rt2800_enable_radio', 'rt2800_init_eeprom', 'rt2800_validate_eeprom',
         'rt2800_read_eeprom_efuse', 'rt2800_config_channel', 'rt2800_config_txpower', 'rt2800_config_filter',
         'rt2800_config_ant', 'rt2800_wait_wpdma_ready', 'rt2800_probe_rt', 'rt2800_efuse_detect', 'rf_vals_3x', 'rt2800_wait_csr_ready',
         'rt2800_get_default_vgc']   # periodic link work (rt5370_link)
# functions replaced by the shim or not needed on USB RT5390
SKIP = {'rt2800_drv_init_registers', 'rt2800_drv_write_firmware', 'rt2800_drv_get_txwi',
        'rt2800_enable_wlan_rt3290', 'rt2800_hw_beacon_gen', 'rt2800_get_txwi_rxwi_size',
        'rt2800_iq_calibrate', 'rt2800_init_led', 'rt2800_brightness_set',
        'rt2800_is_305x_soc', 'rt2800_load_firmware',
        'rt2800_config_channel_rf3053', 'rt2800_init_rfcsr_3352'}   # other chips; module memory
src = open(SRC, encoding='utf8').read()

# top-level definitions: functions and static tables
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
    body = src[s:e]
    for ident in set(re.findall(r'\b([a-z_][a-z0-9_]*)\b', body)):
        if ident != n: visit(ident)
    order.append(n)
for r in ROOTS: visit(r)

keep = sorted(need, key=lambda n: defs[n][0])
with open(OUT, 'w', encoding='utf8', newline='\n') as f:
    f.write('// SPDX-License-Identifier: GPL-2.0-or-later\n'
            '/* Extracted from Linux drivers/net/wireless/ralink/rt2x00/rt2800lib.c (v6.12)\n'
            ' * by tools/extract_rt2800.py. Do not edit; adapt linux_shim.h instead. */\n'
            '#include "linux_shim.h"\n\n')
    # file-local #defines and anonymous enums (except the WAIT_FOR_* macros, see shim)
    for m in re.finditer(r'^#define\s+(\w+)[^\n]*(?:\\\n[^\n]*)*', src, re.M):
        if not m.group(1).startswith('WAIT_FOR'):
            f.write(m.group(0) + '\n')
    for m in re.finditer(r'^enum\s*\{.*?^\};', src, re.M | re.S):
        f.write(m.group(0) + '\n')
    for n in keep:
        if '(' in src[defs[n][0]:src.index('{', defs[n][0])]:
            hdr = src[defs[n][0]:src.index('{', defs[n][0])].strip()
            f.write(('static ' if not hdr.startswith('static') else '') + hdr + ';\n')
    f.write('\n')
    for n in keep:
        s, e = defs[n]
        f.write(src[s:e] + '\n\n')
print(f'{len(keep)} definitions -> {OUT}')
print(' '.join(keep))
