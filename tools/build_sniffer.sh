#!/bin/bash
# Builds the plugin folder build/rtwifi/ and the app PKG inside WSL (run as: wsl -d Ubuntu -u root -- bash /mnt/e/PS3-Wifi/tools/build_sniffer.sh)
set -e
export PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev
export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin
S=/mnt/e/PS3-Wifi/src/eurus_sniffer
make -C $S/payload
mkdir -p $S/app/pkgfiles/USRDIR
cp $S/payload/payload.bin $S/app/pkgfiles/USRDIR/payload.bin
make -C /mnt/e/PS3-Wifi/src/rt5370/drv
make -C /mnt/e/PS3-Wifi/src/rt5370/mod
make -C /mnt/e/PS3-Wifi/src/rt5370/plugin
# the plugin folder (/dev_hdd0/plugins/rtwifi on the console): everything the driver needs
P=/mnt/e/PS3-Wifi/build/rtwifi
rm -rf $P; mkdir -p $P
cp /mnt/e/PS3-Wifi/src/rt5370/plugin/rtwifi.sprx $P/
cp /mnt/e/PS3-Wifi/src/rt5370/drv/payload.bin $P/rtdrv.bin
cp /mnt/e/PS3-Wifi/src/rt5370/mod/rtmod.bin /mnt/e/PS3-Wifi/src/rt5370/mod/rtlmod.bin $P/
cp /mnt/e/PS3-Wifi/fw/ralink/rt2870.bin $P/
# the app (optional on/off switch) carries no driver files
rm -f $S/app/pkgfiles/USRDIR/rtdrv.bin $S/app/pkgfiles/USRDIR/rtmod.bin $S/app/pkgfiles/USRDIR/rtlmod.bin $S/app/pkgfiles/USRDIR/rt2870.bin $S/app/pkgfiles/USRDIR/rtprobe.bin
rm -rf $S/app/build/pkg $S/app/*.pkg   # staging folder: no files left over from earlier builds
make -C $S/app pkg
mkdir -p /mnt/e/PS3-Wifi/build
rm -f /mnt/e/PS3-Wifi/build/EURUS_Sniffer*.pkg; cp $S/app/PS3_USB_WiFi_Driver.pkg /mnt/e/PS3-Wifi/build/
ls -l /mnt/e/PS3-Wifi/build/
