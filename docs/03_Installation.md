# Installation, usage, recovery

## Variant 1 – Driver directly on the PS3 (CFW: 4.84 Rebug CEX, Cobra, webMAN)

Runs in RAM only. A reboot without the plugin entry restores the original state.

**Installation**
1. Copy the release ZIP's contents to the HDD root: the plugin folder `/dev_hdd0/plugins/rtwifi/` (`rtwifi.sprx`, `rtdrv.bin`, `rtmod.bin`, `rtlmod.bin`, `rt2870.bin`) and `/dev_hdd0/tmp/rtwifi_enabled.txt` (`1`).
2. Append `/dev_hdd0/plugins/rtwifi/rtwifi.sprx` as a line of its own to `/dev_hdd0/boot_plugins.txt`.
3. Optional: install `PS3_USB_WiFi_Driver_App_v<version>.pkg` (on/off switch; it holds no driver files).
4. Reboot. Network settings → Wireless → choose your network and enter the WPA2 key.

**Usage**
- At every boot the plugin loads the driver right away ("USB Wi-Fi: <dongle> active" once the XMB is up). The XMB then connects through the dongle on its own.
- On/off: start the app "USB Wi-Fi Driver" (EURUSNIF0) from the XMB: 2 beeps = off, 1 beep = on, followed by an XMB notification. Without the app: write `0`/`1` into `/dev_hdd0/tmp/rtwifi_enabled.txt` and reboot.
- If a load during boot did not finish, the driver switches itself off on the next boot.

**Uninstall:** remove the `rtwifi.sprx` line from `boot_plugins.txt` and delete `/dev_hdd0/plugins/rtwifi/` (or set `rtwifi_enabled.txt` to `0`), set the network settings back to wired, reboot.

## Variant 2 – Raspberry Pi as a permanent bridge (no CFW needed)

The PS3 is not modified at all. On the console you only select "wired connection" in the network settings.

**Hardware:** Raspberry Pi with a LAN port (Pi 3B/3B+/4/5, or Zero 2 W with a USB LAN adapter), microSD card, network cable, your USB Wi-Fi dongle.
**Power:** a Pi 3B/3B+ can often be powered from a PS3 USB port (about 500 mA). A Pi 4/5 needs its own power supply. Note: the PS3 USB ports only supply power in standby if that is enabled in the settings; otherwise the Pi reboots every time the PS3 starts. That is fine but takes about 30 s.

1. Flash **Raspberry Pi OS Lite (Bookworm or newer)** with the Raspberry Pi Imager. Enable SSH and set a user/password in the Imager settings. Do *not* enter Wi-Fi there.
2. Connect the Pi to the router by cable once, plug in the dongle and log in via SSH.
3. Copy the folder `bridge/linux` to the Pi (e.g. `scp -r bridge/linux pi@<ip>:`), then:
   ```bash
   cd linux && chmod +x ps3-bridge.sh
   sudo apt update && sudo apt install -y iw usbutils
   sudo ./ps3-bridge.sh check          # shows VID:PID, driver, bands, ciphers
   sudo ./ps3-bridge.sh install "YourSSID" "YourPassword"
   ```
   `check` finds no adapter? See `04_Hardware_Compatibility.md` (usually only a firmware package is missing).
4. Unplug the LAN cable from the router and connect the Pi directly to the PS3.
5. PS3: **Settings → Network Settings → Internet Connection Settings → Easy → Wired Connection → Test Connection.**

From now on everything is automatic: after each boot the Pi joins the Wi-Fi and gives the PS3 an address via DHCP (192.168.50.x). If the Wi-Fi drops, NetworkManager reconnects without a retry limit.

**Status** (via SSH): `sudo ./ps3-bridge.sh status` shows the SSID, signal in dBm, bit rate, the PS3's IP address and an Internet test.
**Change Wi-Fi:** run `install` again with the new SSID and password. To switch between several networks, add more with `nmcli dev wifi connect "SSID" password "PSK" ifname <usb-if>`; NetworkManager then picks automatically.
**Uninstall:** `sudo ./ps3-bridge.sh uninstall` removes both connection profiles. The Pi is then back in its original state.

## Variant 3 – Windows PC as a bridge

Requirement: the PC has a **free** LAN port for the PS3, so it is itself on Wi-Fi or has a second LAN port. The PC must keep running while the PS3 is online.

1. Plug in the dongle. Open PowerShell **as administrator**:
   ```powershell
   Set-ExecutionPolicy -Scope Process Bypass
   cd <path>\PS3-Wifi\bridge\windows
   .\PS3-Bridge.ps1 -Action Identify                 # read out the adapter
   .\PS3-Bridge.ps1 -Action Enable -Wlan "Wi-Fi 2" -Lan "Ethernet 2"
   ```
   The names are in the "Name" column of `Get-NetAdapter`.
2. Connect the dongle to your Wi-Fi in Windows as usual and plug the PS3 into the chosen LAN port.
3. PS3: Internet Connection Settings → Easy → Wired Connection. The PS3 gets an address 192.168.137.x.

Status: `.\PS3-Bridge.ps1 -Action Status`. Stop and restore: `.\PS3-Bridge.ps1 -Action Disable`.

## PSN / NAT type (bridge variants)
Both bridge variants put a NAT in front of the home network (double NAT). The PS3 connection test then usually shows **NAT type 2**. PSN, Store and most online games work with that. A few peer-to-peer games that require NAT type 1 may be limited.

## Recovery
- Native driver: remove the plugin line or set `rtwifi_enabled.txt` to `0` and reboot.
- Bridges: nothing was changed on the PS3. To go back to the internal Wi-Fi: Internet Connection Settings → Wireless.
- Pi: `uninstall`, or simply reflash the SD card.
- Windows: `-Action Disable`. If needed: Control Panel → Network Connections → adapter → Properties → Sharing → untick.
