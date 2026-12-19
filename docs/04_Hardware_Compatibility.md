# Hardware compatibility

## Native driver (this project)
| Dongle / chip | USB ID | Status |
|---|---|---|
| Ralink RT5370 | `148F:5370` | supported |
| Realtek RTL8192CU | `0BDA:8178` | planned next |

Console: tested on a CECH-2004B (Slim) with LV2 4.84 CEX. Other models and firmwares are not supported yet (fixed kernel addresses).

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
