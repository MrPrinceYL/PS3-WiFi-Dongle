#!/bin/bash
# Installs build/PS3_USB_WiFi_Driver.pkg on the PS3 via FTP + webMAN and starts the app N times (default 0).
# Each start switches the USB Wi-Fi driver off / on; see src/eurus_sniffer/app/source/main.c.
PS3=${PS3:-192.168.178.121}
N=${1:-0}
set -e
if [ "$PKG" = 1 ]; then  # full install (needed when EBOOT changed); webMAN may stall on it
  curl -s -m 60 -T E:/PS3-Wifi/build/PS3_USB_WiFi_Driver.pkg ftp://$PS3/dev_hdd0/packages/PS3_USB_WiFi_Driver.pkg
  curl -s -m 60 -o /dev/null "http://$PS3/install.ps3/dev_hdd0/packages/PS3_USB_WiFi_Driver.pkg"
  sleep 20
else                    # driver files only: the plugin folder build/rtwifi (takes effect after a reboot)
  for f in rtdrv.bin rtmod.bin rtlmod.bin rt2870.bin rtwifi.sprx; do
    curl -s -m 30 --ftp-create-dirs -T E:/PS3-Wifi/build/rtwifi/$f ftp://$PS3/dev_hdd0/plugins/rtwifi/$f
  done
fi
for i in $(seq 1 $N); do
  before=$(curl -s -m 5 ftp://$PS3/dev_hdd0/tmp/ | grep eurus_sniffer.txt || true)
  curl -s -m 10 -o /dev/null "http://$PS3/play.ps3/dev_hdd0/game/EURUSNIF0" || true
  sleep 3
  curl -s -m 10 -o /dev/null "http://$PS3/play.ps3" || true
  for t in $(seq 1 30); do
    sleep 2
    now=$(curl -s -m 5 ftp://$PS3/dev_hdd0/tmp/ | grep eurus_sniffer.txt || true)
    [ "$now" != "$before" ] && break
  done
  sleep 4
  echo "=== start $i"; curl -s -m 5 ftp://$PS3/dev_hdd0/tmp/eurus_sniffer.txt
done
