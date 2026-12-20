# PS3-Wifi: a USB Wi-Fi dongle as a replacement for the PS3's internal Wi-Fi

A native driver for a USB Wi-Fi dongle on a PlayStation 3 with custom firmware. It replaces a broken internal Wi-Fi module system-wide: the XMB network settings, DHCP and WPA2 run over the dongle.

## Status

| | |
|---|---|
| Tested console | CECH-2004B (Slim), FW 4.84 Rebug (CEX kernel), Cobra 8.1, webMAN MOD 1.47.35 |
| Supported dongles | Ralink RT5370 (`148F:5370`, tested). Realtek RTL8192CU/RTL8188CU family (`0BDA:8178` and 72 more IDs): implemented, **not yet tested on a console** |
| Dongle swap | dongles can be changed while the console runs (pull the old one, plug in the new one): the plugin loads the matching module. **Not yet tested on a console** |
| Working | autostart at boot, XMB scan/connect, WPA2-PSK (CCMP, hardware encryption), DHCP, incoming connections (ping, FTP, webMAN), YouTube |
| Safety | runs in RAM only. The driver stops itself before power-off or reboot (hook on `sys_sm_shutdown`). If loading fails during boot, it switches itself off on the next boot |

**Goal:** every CFW PS3 and all common USB Wi-Fi dongles.

## How it works

```
VSH plugin rtwifi.sprx (Cobra boot_plugins.txt)
  ├─ loads rtdrv.bin (LV2 payload, ≤ 8 KB): USB LDD for the IDs in src/rt5370/drv/devices.h + mailbox thread
  └─ watches the driver every second and loads the module that fits the attached dongle:
       rtmod.bin  (Ralink RT5370)       ─┐ chip backend (core/hw.h) + 802.11 station, WPA2,
       rtlmod.bin (Realtek RTL8192CU)   ─┘ hooks into the LV2 network stack (EurusCom emulation
                                           of the internal module "jupiter")
```

Both modules share the station, WPA2 and network code; only the chip backend differs (`src/rt5370/core/hw.h`, one implementation per module). Pulling the dongle unloads the module, plugging one in loads the matching one. Only one dongle is used at a time: pull the old one before plugging in the new one.

The Slim's internal Wi-Fi is itself a USB device (`054C:036F`) that LV2 drives through the `jupiter_wlan` driver. The replacement driver answers its commands (EurusCom) itself and feeds packets directly into the `sys_netdev` queue. To netctl and the XMB it looks like the original module. The analysis is in `docs/05` to `docs/07`.

## Directories

| Path | Content |
|---|---|
| `src/rt5370/drv/` | resident LV2 payload: USB LDD, mailbox |
| `src/rt5370/mod/` | kernel module: chip control, network stack glue (`net.c`), shutdown hook |
| `src/rt5370/core/` | platform-independent core: chip interface `hw.h`, RT5370 backend (from Linux `rt2800lib`), station (`sta.c`), WPA2 crypto |
| `src/rtl8192cu/core/` | Realtek RTL8192CU backend (from Linux `rtl8xxxu`, extracted by `tools/extract_rtl8xxxu.py`) |
| `src/rt5370/plugin/` | VSH plugin for autostart |
| `src/eurus_sniffer/` | loader app EURUSNIF0 (on/off switch) and EurusCom capture |
| `tools/` | build, deploy and diagnostic tools (Python, via webMAN) |
| `docs/` | feasibility, diagnosis, installation, LV2 analysis, protocol |
| `bridge/` | alternative without CFW: Raspberry Pi or Windows PC as a Wi-Fi bridge |

## Building

Requirement: the PS3 toolchain (ppu-gcc, PSL1GHT) under `/usr/local/ps3dev`, e.g. in WSL (`tools/build_toolchain.sh`).

```bash
bash tools/build_sniffer.sh                        # driver, module, app, PKG
bash /mnt/<path>/tools/build_plugin.sh             # rtwifi.sprx
```

Firmware is not included. Get it from [linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git):
- `rt2870.bin` → `fw/ralink/rt2870.bin` (loaded at runtime),
- `rtlwifi/rtl8192cufw_TMSC.bin` and `rtlwifi/rtl8192cufw_B.bin` → `fw/realtek/` (built into `rtlmod.bin`).

`tools/gen_devices.py` regenerates the USB ID list from the Linux sources in `ext/`.

## Installation

See `docs/03_Installation.md`, "Variant 1". In short:
1. Install the PKG.
2. Copy `rtwifi.sprx` to `/dev_hdd0/plugins/` and add it to `/dev_hdd0/boot_plugins.txt`.
3. Write `1` into `/dev_hdd0/tmp/rtwifi_enabled.txt`.
4. Set up your Wi-Fi in the XMB.

To use another dongle: pull the old one, wait about two seconds, plug in the new one. An XMB notification names the dongle once it is ready.

**Important:** the kernel addresses are currently fixed to LV2 4.84 CEX. On other firmwares the plugin does not load the driver; it checks this first.

## Legal

- License: GPL-2.0-or-later. The chip backends are derived from Linux `rt2x00` and `rtl8xxxu`.
- This repository contains no Sony software, no LV2 dumps and no firmware binaries.
- Use at your own risk. Tested only on the console listed above.
