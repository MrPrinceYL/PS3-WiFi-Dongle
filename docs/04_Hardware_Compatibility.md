# Hardware compatibility

## Native driver (this project)
| Dongle / chip | USB ID | Status |
|---|---|---|
| Ralink RT5370 | `148F:5370` | supported, tested |
| Ralink RT5370 (other brands) | 23 more IDs from Linux `rt2800usb` (RT53XX) | claimed; RT5372/RT5392 chips are refused by the module |
| Realtek RTL8192CU / RTL8188CU / RTL8188RU | `0BDA:8178` and 72 more IDs from Linux `rtl8xxxu` | implemented, not yet tested on a console. Early UMC A-cut chips (firmware A) are refused |

The lists are `src/rt5370/core/ids_rt5370.h` and `src/rtl8192cu/core/ids.h`; every module image carries its own. The dongle can be swapped while the console runs: pull the old one, then plug in the new one (only one dongle is used at a time).

Console: tested on a CECH-2004B (Slim) with LV2 4.84 CEX. Other firmwares: kernel symbols are resolved at load time by masked code patterns (see README, "Firmware"). Only 4.84 CEX has been tested (test plan: `docs/08_Console_Test_Plan.md`); on a firmware whose code differs too much, the driver refuses to load.

## Bridge variant
### PS3
All models (Fat, Slim, Super Slim) have a gigabit LAN port and behave the same. Firmware, CFW, HEN, Cobra and webMAN do not matter, because the bridge only uses standard Ethernet.

### USB Wi-Fi dongle (for the Raspberry Pi)
What matters is the **chipset**, not the brand. `PS3-Bridge.ps1 -Action Identify` (Windows) or `ps3-bridge.sh check` (Linux) determine it from the VID:PID.

| Chipset | Linux driver | Status on Raspberry Pi OS |
|---|---|---|
| Realtek RTL8188EUS/ETV, RTL8188CUS, RTL8192CU/EU, RTL8188FU | `rtl8xxxu` / `r8188eu` | in the kernel, may need `firmware-realtek` |
| Realtek RTL8811CU, RTL8812BU | `rtw88` | in the kernel from 6.2 |
| Realtek RTL8812AU, RTL8821AU (older) | external (morrownr) | needs a DKMS driver |
| Ralink RT3070/RT5370/RT5372 | `rt2800usb` | in the kernel, very reliable |
| MediaTek MT7601U, MT7612U, MT7921AU | `mt7601u`, `mt76x2u`, `mt7921u` | in the kernel |
| Atheros AR9271 | `ath9k_htc` | in the kernel, `firmware-atheros` |

If firmware is missing, `dmesg` shows something like `failed to load ... firmware`. Fix: `sudo apt install firmware-realtek firmware-misc-nonfree firmware-atheros`.

**Bands/security:** unlike the internal PS3 module, a modern dongle can do 5 GHz and WPA3 if chip and driver support it (`check` shows bands and ciphers). The router no longer has to be downgraded to PS3-compatible settings.

### Windows variant
Any dongle with a working Windows driver. The PC also needs a free LAN port.
