#!/usr/bin/env python3
"""Packs a release: build/release/<version>/PS3_USB_WiFi_Driver_<version>.zip (the plugin folder
as dev_hdd0/plugins/rtwifi/, ready to copy to the console's HDD root) and the optional app PKG.
usage: python tools/make_release.py v2.1.0   (after tools/build_sniffer.sh)"""
import os, shutil, sys, zipfile
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
ver = sys.argv[1]
out = os.path.join(ROOT, 'build', 'release', ver)
os.makedirs(out, exist_ok=True)
src = os.path.join(ROOT, 'build', 'rtwifi')
z = os.path.join(out, f'PS3_USB_WiFi_Driver_{ver}.zip')
with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED) as f:
    for name in sorted(os.listdir(src)):
        f.write(os.path.join(src, name), f'dev_hdd0/plugins/rtwifi/{name}')
    lic = os.path.join(ROOT, 'fw', 'licences')   # firmware licences (linux-firmware LICENSES/)
    for name in sorted(os.listdir(lic)):
        f.write(os.path.join(lic, name), f'dev_hdd0/plugins/rtwifi/{name}')
    f.writestr('dev_hdd0/tmp/rtwifi_enabled.txt', '1')
shutil.copy(os.path.join(ROOT, 'build', 'PS3_USB_WiFi_Driver.pkg'), os.path.join(out, f'PS3_USB_WiFi_Driver_App_{ver}.pkg'))
for n in sorted(os.listdir(out)):
    print(n, os.path.getsize(os.path.join(out, n)))
