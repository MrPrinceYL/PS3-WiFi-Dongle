#!/usr/bin/env bash
# PS3 Wi-Fi bridge: USB Wi-Fi adapter (uplink) -> Ethernet (PS3)
# Uses NetworkManager: mode "shared" provides DHCP + NAT for the PS3 by itself.
#
#   sudo ./ps3-bridge.sh check                 Detect adapter (VID/PID, driver, bands)
#   sudo ./ps3-bridge.sh install "SSID" "PSK"  Set up the bridge (persistent, starts at boot)
#   sudo ./ps3-bridge.sh status                Connection, signal, PS3 DHCP lease
#   sudo ./ps3-bridge.sh uninstall             Remove everything
#
# Optional environment variables: WIFI_IF=wlan1  LAN_IF=eth0  LAN_NET=192.168.50.1/24
set -euo pipefail

UPLINK_CON="ps3-uplink"
LAN_CON="ps3-lan"
LAN_IF="${LAN_IF:-eth0}"
LAN_NET="${LAN_NET:-192.168.50.1/24}"

die() { echo "ERROR: $*" >&2; exit 1; }
need_root() { [[ $EUID -eq 0 ]] || die "Please run with sudo."; }
need_nm() {
  command -v nmcli >/dev/null || die "NetworkManager (nmcli) missing. Use Raspberry Pi OS Bookworm or newer, or: apt install network-manager"
  systemctl is-active --quiet NetworkManager || die "NetworkManager is not running: systemctl enable --now NetworkManager"
}

# All Wi-Fi interfaces on USB (the Pi's internal Wi-Fi sits on mmc/sdio)
usb_wifi_ifs() {
  local d
  for d in /sys/class/net/*; do
    [[ -d $d/wireless || -d $d/phy80211 ]] || continue
    readlink -f "$d/device" | grep -q '/usb' && basename "$d"
  done
  return 0
}

pick_wifi_if() {
  if [[ -n ${WIFI_IF:-} ]]; then echo "$WIFI_IF"; return; fi
  local ifs; mapfile -t ifs < <(usb_wifi_ifs)
  [[ ${#ifs[@]} -ge 1 ]] || die "No USB Wi-Fi adapter with a loaded driver found. Run './ps3-bridge.sh check'."
  [[ ${#ifs[@]} -eq 1 ]] || die "Several USB Wi-Fi adapters (${ifs[*]}). Pick one with WIFI_IF=..."
  echo "${ifs[0]}"
}

cmd_check() {
  echo "== USB devices =="
  if command -v lsusb >/dev/null; then lsusb; else echo "(lsusb missing: apt install usbutils)"; fi
  echo
  echo "== USB Wi-Fi interfaces with driver =="
  local found=0 ifc dev usbdev phy
  for ifc in $(usb_wifi_ifs); do
    found=1
    dev=$(readlink -f "/sys/class/net/$ifc/device")
    usbdev=$(dirname "$dev")   # USB interface -> USB device with idVendor/idProduct
    phy=$(cat "/sys/class/net/$ifc/phy80211/name" 2>/dev/null || echo "?")
    echo "Interface    : $ifc"
    echo "VID:PID      : $(cat "$usbdev/idVendor" 2>/dev/null):$(cat "$usbdev/idProduct" 2>/dev/null)"
    echo "Manufacturer : $(cat "$usbdev/manufacturer" 2>/dev/null) $(cat "$usbdev/product" 2>/dev/null)"
    echo "Driver       : $(basename "$(readlink -f "$dev/driver")")"
    echo "USB speed    : $(cat "$usbdev/speed" 2>/dev/null) Mbit/s"
    echo "MAC          : $(cat "/sys/class/net/$ifc/address")"
    if command -v iw >/dev/null && [[ $phy != "?" ]]; then
      echo "Bands        : $(iw phy "$phy" info | grep -oE 'Band [0-9]+' | sed 's/Band 1/2.4 GHz/;s/Band 2/5 GHz/;s/Band 4/6 GHz/' | sort -u | paste -sd, -)"
      echo "Ciphers      : $(iw phy "$phy" info | sed -n '/Supported Ciphers/,/Available Antennas\|Supported interface/p' | grep -oE '(CCMP|GCMP|TKIP|WEP)[-0-9]*' | sort -u | paste -sd, -)"
      iw phy "$phy" info | grep -q '\* managed' && echo "Client mode (managed): yes"
    fi
    echo
  done
  if [[ $found -eq 0 ]]; then
    echo "No USB Wi-Fi interface active. If the adapter is listed by lsusb above, the Linux driver is missing:"
    echo "  dmesg | tail -n 30     # shows whether a driver/firmware is missing"
    echo "  Missing firmware is usually: apt install firmware-realtek firmware-misc-nonfree firmware-atheros"
    echo "Notes on chipsets: docs/04_Hardware_Compatibility.md"
    return 1
  fi
}

cmd_install() {
  need_root; need_nm
  local ssid="${1:-}" psk="${2:-}"
  [[ -n $ssid ]] || die "Usage: $0 install \"SSID\" \"Wi-Fi password\""
  command -v dnsmasq >/dev/null || ls /usr/sbin/dnsmasq >/dev/null 2>&1 \
    || die "dnsmasq missing (DHCP for the PS3): apt install dnsmasq-base"
  [[ -e /sys/class/net/$LAN_IF ]] || die "LAN interface $LAN_IF does not exist. Set LAN_IF=..."

  local wifi mac
  wifi=$(pick_wifi_if)
  mac=$(cat "/sys/class/net/$wifi/address")
  echo "Uplink: $wifi ($mac)  ->  PS3 LAN: $LAN_IF ($LAN_NET)"

  nmcli -t -f NAME con show | grep -qx "$UPLINK_CON" && nmcli con delete "$UPLINK_CON" >/dev/null
  nmcli -t -f NAME con show | grep -qx "$LAN_CON"    && nmcli con delete "$LAN_CON"    >/dev/null

  # Bind the uplink to the USB adapter's MAC so the internal Wi-Fi is never used,
  # even if the interface name (wlan0/wlan1) changes at boot.
  nmcli con add type wifi con-name "$UPLINK_CON" ifname "*" ssid "$ssid" \
    802-11-wireless.mac-address "$mac" \
    connection.autoconnect yes connection.autoconnect-priority 100 \
    connection.autoconnect-retries 0 >/dev/null
  if [[ -n $psk ]]; then
    nmcli con modify "$UPLINK_CON" wifi-sec.key-mgmt wpa-psk wifi-sec.psk "$psk"
  fi
  # Power save off: prevents dropouts on many USB dongles
  nmcli con modify "$UPLINK_CON" 802-11-wireless.powersave 2

  # PS3 side: "shared" = static IP + DHCP server + NAT (masquerading)
  nmcli con add type ethernet con-name "$LAN_CON" ifname "$LAN_IF" \
    ipv4.method shared ipv4.addresses "$LAN_NET" ipv6.method disabled \
    connection.autoconnect yes >/dev/null

  echo "Connecting..."
  nmcli con up "$UPLINK_CON" || die "Wi-Fi connection failed (check SSID/password). Details: journalctl -u NetworkManager -n 50"
  nmcli con up "$LAN_CON" >/dev/null 2>&1 || echo "Note: $LAN_CON becomes active as soon as the cable to the PS3 is plugged in."
  echo
  echo "Done. PS3: Settings > Network Settings > Internet Connection Settings > Easy > Wired Connection."
  cmd_status
}

cmd_status() {
  need_nm
  echo "== Connections =="
  nmcli -f NAME,DEVICE,STATE con show --active | grep -E "NAME|$UPLINK_CON|$LAN_CON" || echo "Bridge not active."
  local dev
  dev=$(nmcli -g GENERAL.DEVICES con show "$UPLINK_CON" 2>/dev/null || true)
  if [[ -n $dev ]]; then
    echo; echo "== Wi-Fi ($dev) =="
    if command -v iw >/dev/null; then iw dev "$dev" link | grep -E 'Connected|SSID|freq|signal|tx bitrate' || echo "not connected"; fi
    echo "IP: $(nmcli -g IP4.ADDRESS dev show "$dev" | head -n1)  Gateway: $(nmcli -g IP4.GATEWAY dev show "$dev")"
  fi
  echo; echo "== PS3 (DHCP leases on $LAN_IF) =="
  cat /var/lib/NetworkManager/dnsmasq-"$LAN_IF".leases 2>/dev/null || echo "none (PS3 not connected yet)"
  echo; echo "== Internet test =="
  if ping -c1 -W3 1.1.1.1 >/dev/null 2>&1; then echo "Internet reachable"; else echo "Internet NOT reachable"; fi
}

cmd_uninstall() {
  need_root; need_nm
  local c
  for c in "$UPLINK_CON" "$LAN_CON"; do
    if nmcli -t -f NAME con show | grep -qx "$c"; then nmcli con delete "$c" >/dev/null; echo "removed: $c"; fi
  done
  echo "Bridge removed. The system is back in its original state."
}

case "${1:-}" in
  check)     cmd_check ;;
  install)   shift; cmd_install "$@" ;;
  status)    cmd_status ;;
  uninstall) cmd_uninstall ;;
  *) sed -n '2,10p' "$0"; exit 2 ;;
esac
