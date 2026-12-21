# Changelog

Versions are tagged in git (`v1.0.0`, …) and published as GitHub releases with the app package (`.pkg`) and the VSH plugin (`rtwifi.sprx`).

## v2.0.0 – 2026-12-21

Tested on the console listed in the README (CECH-2004B, 4.84 Rebug CEX, Cobra 8.1) with a Ralink RT5370.

**New**
- Multi-dongle design: each chip is a self-describing kernel module (`rtmod.bin` for Ralink RT5370, `rtlmod.bin` for the Realtek RTL8192CU family). The plugin starts the module that fits the plugged-in dongle.
- Dongle swap while the console runs: pull one dongle, plug in another, the matching module starts (tested RT5370 ↔ RTL8192CU).
- Event-driven plugin: it sleeps in the driver's event syscall on a kernel semaphore instead of polling.
- Firmware-independent kernel addresses: 39 kernel symbols are found at load time (cache, 4.84 table, or masked pattern search) and cached in `/dev_hdd0/tmp/rtwifi_syms.bin`. Only 4.84 CEX is tested.
- The app is now called **USB Wi-Fi Driver** (new icon, package `PS3_USB_WiFi_Driver.pkg`). It is the on/off switch: 2 beeps = off, 1 beep = on; the plugin shows the result as an XMB notification.

**Fixed**
- Power-off hung (green LED blinking) because the plugin thread waited in the kernel without a time limit; the wait now returns at least once a second.
- The app did nothing in the first 150 s after boot.
- RTL8192CU register writes returned 0 instead of the byte count, so the chip init failed.
- A failed USB control transfer is retried on a fresh pipe.

**Known issues**
- RTL8192CU: the tested dongle stops answering USB control transfers after a while or during init (its hardware is known to overheat). Not usable; RT5370 recommended.
- The dongle must be in a USB port the PS3 offers to the driver; with another device in port 1 the dongle in port 2 was not seen. Hubs and extension cables are untested.
- 802.11g only (up to 54 Mbit/s), WPA2-PSK/CCMP only.

## v1.0.0 – 2026-12-20

First working version (commit `82a9cf4`). Ralink RT5370 only, fixed 4.84 CEX addresses.

- Driver payload with a USB LDD for the RT5370, kernel module with the chip core from Linux `rt2800lib`.
- 802.11 station in the kernel: scan, auth, assoc, WPA2 4-way handshake, group rekey, hardware CCMP.
- Network stack glue: the dongle replaces the internal Wi-Fi for the XMB (scan/connect, DHCP, connection test, PSN, YouTube, incoming connections).
- VSH plugin `rtwifi.sprx`: loads the driver 15 s after XMB start; fail-safe guard file; shutdown hook on `sys_sm_shutdown`.
- App "EURUS Sniffer" (EURUSNIF0): on/off switch.
