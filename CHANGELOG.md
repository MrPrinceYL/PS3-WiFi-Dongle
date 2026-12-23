# Changelog

Versions are tagged in git (`v1.0.0`, …) and published as GitHub releases. From v2.1.0: a ZIP with the plugin folder and the optional app package (`.pkg`).

## v2.2.3 – 2026-12-23 (stability fix)

**Fixed**
- Large transfers (FTP, downloads, game data) no longer stall or break off. The Ralink RT5370 module wrote its retry setting to the wrong chip register, so the dongle gave up on a frame after only 3 tries and every short radio dip lost data. It now retries up to 10 times as intended. Measured: 16 MB FTP downloads from the PS3 complete at 0.7–0.85 MB/s (before: stalled after 1–4 MB), no frames lost.

**Improved**
- Ralink RT5370: the receive gain follows the signal level and the radio recalibrates every 10 seconds, as the Linux driver does; the gain setting from the dongle's EEPROM is now used. Fewer receive errors (about a quarter of before).

## v2.2.2 – 2026-12-23 (hotfix)

**Fixed**
- Booting with the dongle plugged in no longer shows "unknown USB device": the driver now loads as soon as the plugin starts (before: 15 s later) and claims the dongle at once.
- No more connection error (8013013D) at boot: the dongle takes the network from the start, so the XMB's first join already goes through it instead of being cut off by a later takeover.
- The "USB Wi-Fi: … active" notification at boot is shown again: it waits until the XMB can display it.
- The XMB connection status showed signal strength 100 % all the time. It now shows the dongle's real, live level.
- webMAN showed the MAC address as 00:00:00:00:00:00. It now shows the console's MAC.

**Note**
- The overlay "Connected From / IP Address 0.0.0.0" at the bottom right is Rebug's debug XMB (Target Manager). It always shows the cable interface, so it reads 0.0.0.0 on Wi-Fi on every PS3. Rebug Toolbox's retail XMB removes it.

## v2.2.1 – 2026-12-21

**New**
- Pulling the dongle hands the network back to the internal Wi-Fi module: if no other dongle is plugged in within 5 seconds, the XMB is told the link is lost and joins again through the internal module. Switching the driver off with the app hands it back at once. Plugging a dongle in again takes over as before.

**Tested**
- Both front USB ports, a 4-port USB hub, another USB device plugged in next to the dongle, hot-plugging and rebooting with the dongle in any of them.

**Fixed**
- Pulling the dongle left the stopped module in kernel memory (about 128 KB each time) and showed no "dongle removed" notification. usbd already drops all transfers of a removed device without a callback, so the module is now freed. A stopped module also no longer closes its old pipe numbers, which may already belong to the next dongle.

## v2.1.0 – 2026-12-21

**Changed**
- Standard PS3 plugin layout: everything the driver needs is in the plugin's own folder `/dev_hdd0/plugins/rtwifi/` (`rtwifi.sprx`, `rtdrv.bin`, `rtmod.bin`, `rtlmod.bin`, `rt2870.bin`). The release is a ZIP to copy to the HDD root, plus one line in `boot_plugins.txt`.
- The app **USB Wi-Fi Driver** is optional: only an on/off switch, with no driver files of its own. Deleting it does not affect the driver. Without it, on/off is `0`/`1` in `/dev_hdd0/tmp/rtwifi_enabled.txt` and a reboot.

**Upgrading from v2.0.0:** copy the ZIP, change the line in `boot_plugins.txt` from `/dev_hdd0/plugins/rtwifi.sprx` to `/dev_hdd0/plugins/rtwifi/rtwifi.sprx`, delete the old `/dev_hdd0/plugins/rtwifi.sprx`, reboot.

## v2.0.0 – 2026-12-21

Tested on the console listed in the README (CECH-2004B, 4.84 Rebug CEX, Cobra 8.1) with a Ralink RT5370 and a Realtek RTL8192CU dongle.

**New**
- Multi-dongle design: each chip is a self-describing kernel module (`rtmod.bin` for Ralink RT5370, `rtlmod.bin` for the Realtek RTL8192CU family). The plugin starts the module that fits the plugged-in dongle.
- Dongle swap while the console runs: pull one dongle, plug in another, the matching module starts (tested RT5370 ↔ RTL8192CU).
- Event-driven plugin: it sleeps in the driver's event syscall on a kernel semaphore instead of polling.
- Firmware-independent kernel addresses: 39 kernel symbols are found at load time (cache, 4.84 table, or masked pattern search) and cached in `/dev_hdd0/tmp/rtwifi_syms.bin`. Only 4.84 CEX is tested.
- The app is now called **USB Wi-Fi Driver** (new icon, package `PS3_USB_WiFi_Driver.pkg`). It is the on/off switch: 2 beeps = off, 1 beep = on; the plugin shows the result as an XMB notification ("USB Wi-Fi: off" / "USB Wi-Fi: <dongle> active").

**Fixed**
- The app did nothing in the first 150 s after boot.
- RTL8192CU register writes returned 0 instead of the byte count, so the chip init failed.
- Switching the driver off and on (or swapping the dongle) no longer makes the XMB show connection error 8013013D: the new module joins the same network again by itself.
- Power-off and reboot are clean with the driver loaded: the driver takes everything it added down first.

**Known issues**
- The dongle must be in a USB port the PS3 offers to the driver; with another device in port 1 the dongle in port 2 was not seen. Hubs and extension cables are untested.
- 802.11g only (up to 54 Mbit/s), WPA2-PSK/CCMP only.

## v1.0.0 – 2026-12-20

First working version (commit `82a9cf4`). Ralink RT5370 only, fixed 4.84 CEX addresses.

- Driver payload with a USB LDD for the RT5370, kernel module with the chip core from Linux `rt2800lib`.
- 802.11 station in the kernel: scan, auth, assoc, WPA2 4-way handshake, group rekey, hardware CCMP.
- Network stack glue: the dongle replaces the internal Wi-Fi for the XMB (scan/connect, DHCP, connection test, PSN, YouTube, incoming connections).
- VSH plugin `rtwifi.sprx`: loads the driver 15 s after XMB start; fail-safe guard file; shutdown hook on `sys_sm_shutdown`.
- App "EURUS Sniffer" (EURUSNIF0): on/off switch.
