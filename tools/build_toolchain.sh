#!/bin/bash
# Builds the open-source PS3 toolchain (ps3dev/ps3toolchain: PPU/SPU gcc, PSL1GHT) inside WSL Ubuntu.
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q build-essential autoconf automake bison flex texinfo libncurses-dev libtool \
  make python3 python-is-python3 python3-dev libgmp-dev libmpfr-dev libmpc-dev pkg-config libelf-dev \
  zlib1g-dev libssl-dev libtool-bin git wget curl patch bzip2 xz-utils
export PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev
export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin
mkdir -p $PS3DEV /root/src && cd /root/src
[ -d ps3toolchain ] || git clone --depth 1 https://github.com/ps3dev/ps3toolchain.git
cd ps3toolchain
./toolchain.sh
grep -q PS3DEV /root/.bashrc || cat >> /root/.bashrc <<'RC'
export PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev
export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin
RC
echo TOOLCHAIN_DONE
