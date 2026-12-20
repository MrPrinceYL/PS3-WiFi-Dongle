#!/bin/bash
# Builds the rtwifi VSH plugin inside WSL (wsl -d Ubuntu -u root -- bash /mnt/e/PS3-Wifi/tools/build_plugin.sh)
set -e
export PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev
export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin
make -C /mnt/e/PS3-Wifi/src/rt5370/plugin
ls -l /mnt/e/PS3-Wifi/src/rt5370/plugin/rtwifi.sprx
