# PS3-Wifi: a USB Wi-Fi dongle as a replacement for the PS3's internal Wi-Fi

A native driver for a USB Wi-Fi dongle on a PlayStation 3 with custom firmware. It replaces a broken internal Wi-Fi module system-wide: the XMB network settings, DHCP and WPA2 run over the dongle.

## Status

| | |
|---|---|
| Tested console | CECH-2004B (Slim), FW 4.84 Rebug (CEX kernel), Cobra 8.1, webMAN MOD 1.47.35 |
| Supported dongles | Ralink RT5370 (`148F:5370`, tested). Realtek RTL8192CU/RTL8188CU family (`0BDA:8178` and 72 more IDs): implemented, **not yet tested on a console** |
| Dongle swap | dongles can be changed while the console runs (pull the old one, plug in the new one): the plugin loads the matching module. **Not yet tested on a console** |
| Working | autostart at boot, XMB scan/connect, WPA2-PSK (CCMP, hardware encryption), DHCP, incoming connections (ping, FTP, webMAN), YouTube |
| Firmware | kernel symbols are found at load time (see "Firmware" below); only 4.84 CEX is tested. **Not yet tested on a console** |
| Safety | runs in RAM only. The driver stops itself before power-off or reboot (hook on `sys_sm_shutdown`). If loading fails during boot, it switches itself off on the next boot |

**Goal:** every CFW PS3 and all common USB Wi-Fi dongles.

## How it works

```
VSH plugin rtwifi.sprx (Cobra boot_plugins.txt)
  ├─ reads the module images in USRDIR: each names the USB IDs it drives
  ├─ loads rtdrv.bin (LV2 payload, ≤ 8 KB): USB LDD for those IDs, mailbox thread, event syscall
  └─ blocks on a kernel semaphore in the event syscall (no polling); on attach / detach / switch it starts the module the dongle needs:
       rtmod.bin  (Ralink RT5370)       ─┐ chip backend (core/hw.h) + 802.11 station, WPA2,
       rtlmod.bin (Realtek RTL8192CU)   ─┘ hooks into the LV2 network stack (EurusCom emulation
                                           of the internal module "jupiter")
```

The work is split like udev and modprobe on Linux. The kernel side stops a module the moment it no longer fits (dongle pulled, re-plugged, switched off), because that needs no files. Starting one needs its image from the HDD, so the plugin does it when the driver's event wakes it (`src/rt5370/loader`, shared with the app). The loader compares what runs with what should run, so bursts of events need no special care.

Modules describe themselves (`HW_META` in each backend: name, firmware file, USB IDs). A new chip is a new backend and a new `*.bin` in USRDIR. Driver, plugin and app stay as they are. Only one dongle is used at a time: pull the old one before plugging in the new one.

The Slim's internal Wi-Fi is itself a USB device (`054C:036F`) that LV2 drives through the `jupiter_wlan` driver. The replacement driver answers its commands (EurusCom) itself and feeds packets directly into the `sys_netdev` queue. To netctl and the XMB it looks like the original module. The analysis is in `docs/05` to `docs/07`.

## Directories

| Path | Content |
|---|---|
| `src/rt5370/drv/` | resident LV2 payload: USB LDD, mailbox |
| `src/rt5370/mod/` | kernel module: chip control, network stack glue (`net.c`), shutdown hook |
| `src/rt5370/core/` | platform-independent core: chip interface `hw.h`, RT5370 backend (from Linux `rt2800lib`), station (`sta.c`), WPA2 crypto |
| `src/rtl8192cu/core/` | Realtek RTL8192CU backend (from Linux `rtl8xxxu`, extracted by `tools/extract_rtl8xxxu.py`) |
| `src/rt5370/loader/` | loader shared by plugin and app: kernel symbol resolver (`syms.c`), module index, driver load/unload, module start |
| `src/rt5370/plugin/` | VSH plugin: autostart and dongle changes |
| `src/eurus_sniffer/` | loader app EURUSNIF0 (on/off switch) and EurusCom capture |
| `tools/` | build, deploy, diagnostic and console test tools (Python, via webMAN); `gen_syms.py` makes the symbol patterns |
| `docs/` | feasibility, diagnosis, installation, LV2 analysis, protocol, console test plan (`08`) |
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

`tools/gen_usb_ids.py` regenerates the backends' USB ID lists from the Linux sources in `ext/`.

## Installation

See `docs/03_Installation.md`, "Variant 1". In short:
1. Install the PKG.
2. Copy `rtwifi.sprx` to `/dev_hdd0/plugins/` and add it to `/dev_hdd0/boot_plugins.txt`.
3. Write `1` into `/dev_hdd0/tmp/rtwifi_enabled.txt`.
4. Set up your Wi-Fi in the XMB.

To use another dongle: pull the old one, wait about two seconds, plug in the new one. An XMB notification names the dongle once it is ready.

**Firmware:** the driver no longer uses fixed kernel addresses. At start the loader finds the 39 kernel symbols it needs (`src/rt5370/loader/syms.c`):
1. the result cached for this console (`/dev_hdd0/tmp/rtwifi_syms.bin`), re-checked against the running kernel;
2. otherwise the LV2 4.84 CEX table, checked the same way;
3. otherwise a full search of the kernel image for masked code patterns (branch offsets, TOC offsets and address halves masked), generated and checked against 4.84 by `tools/gen_syms.py`.

Every pattern must match exactly once, all functions must share one TOC, and the syscall table must hold the known entries. If anything is missing or ambiguous, the driver is not loaded ("this firmware is not supported"); it never guesses.

Only 4.84 CEX has been tested. Other firmwares (DEX, 4.8x–4.9x) work only if their network and USB code is close enough to 4.84; that is plausible but unverified. The structure offsets used inside the network stack are assumed to be the same.

## Limitations and open points

- **Untested on a console:** RTL8192CU, dongle swap, symbol resolution, semaphore-based event wait (plan: `docs/08_Console_Test_Plan.md`).
- **Dongles:** only RT5370 and the RTL8192CU family. Planned: MT7601U, RTL8188EU/FU. RTL8192CU chips of the first revision (A-cut) are refused (their firmware is not embedded, for lack of module space).
- **Speed:** 802.11g only (up to 54 Mbit/s, about 1.5 MB/s measured); no 11n rates yet, although both chips support them.
- **Security:** WPA2-PSK with CCMP only. No WPA3/SAE, no TKIP-only networks, no WEP, no PMF.
- **Firmwares:** other firmwares than 4.84 CEX are supported in principle but unverified; structure offsets in the network stack are assumed unchanged.
- **One dongle at a time.** With the wireless network profile, the PS3 has no network while the driver is off.
- **Distribution:** no prebuilt release yet; build from source (see "Building").
- The development tools (EurusCom sniffer, `tools/*.py`) use fixed 4.84 addresses.

## Legal

- License: GPL-2.0-or-later. The chip backends are derived from Linux `rt2x00` and `rtl8xxxu`.
- This repository contains no Sony software, no LV2 dumps and no firmware binaries.
- Use at your own risk. Tested only on the console listed above.
