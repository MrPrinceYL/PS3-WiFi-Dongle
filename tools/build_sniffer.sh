#!/bin/bash
# Builds EURUS Sniffer inside WSL (run as: wsl -d Ubuntu -u root -- bash /mnt/e/PS3-Wifi/tools/build_sniffer.sh)
set -e
export PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev
export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin
S=/mnt/e/PS3-Wifi/src/eurus_sniffer
make -C $S/payload
mkdir -p $S/app/pkgfiles/USRDIR
cp $S/payload/payload.bin $S/app/pkgfiles/USRDIR/payload.bin
make -C /mnt/e/PS3-Wifi/src/rt5370/drv
cp /mnt/e/PS3-Wifi/src/rt5370/drv/payload.bin $S/app/pkgfiles/USRDIR/rtdrv.bin
cp /mnt/e/PS3-Wifi/fw/ralink/rt2870.bin $S/app/pkgfiles/USRDIR/rt2870.bin
make -C /mnt/e/PS3-Wifi/src/rt5370/mod
cp /mnt/e/PS3-Wifi/src/rt5370/mod/rtmod.bin /mnt/e/PS3-Wifi/src/rt5370/mod/rtlmod.bin $S/app/pkgfiles/USRDIR/
rm -f $S/app/pkgfiles/USRDIR/rtprobe.bin
make -C $S/app pkg
mkdir -p /mnt/e/PS3-Wifi/build
rm -f /mnt/e/PS3-Wifi/build/EURUS_Sniffer*.pkg; cp $S/app/PS3_USB_WiFi_Driver.pkg /mnt/e/PS3-Wifi/build/
ls -l /mnt/e/PS3-Wifi/build/
