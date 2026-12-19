# Eurus protocol: capture on the real console (2026-12-19)

Console CECH-2004B, 4.84 Rebug, Cobra 8.1. Tool: `src/eurus_sniffer` (hook on syscall 726, RAM only).
Sequence: XMB → Network Settings → Wireless → Scan → own network → WPA key → connection test (fails).
39 calls in total; the ring kept the last 32.

> **Note:** the raw capture contains the Wi-Fi key in plain text (command `0x1019`) and other people's SSIDs/BSSIDs in the scan results. It is not part of this repository, and this document contains neither.

## Framing [CONF]
- Syscall 726 `(cmd, buf, len)`. `buf` = 12-byte header + payload; the payload is `len - 12` bytes long. That is exactly the value the kernel writes as `len-12` into the USB frame (see 05, section 4b).
- Reply in the same buffer: `u16le resp_cmd = cmd+1`, `u16le seq`, `u16le status` (1 = OK), `u16le payload_len`, 4-byte tag `dc 3c 01 c0`, then the payload.
- Negative codes do not go to the module. The kernel answers them itself (`0xA70A0`): −1 state, −2 two time values (10,000,000 each), −3 mask `0x1FFF`.

## Commands seen

| Code | Reply | Role (derived from sequence and data) | Payload request / reply |
|---|---|---|---|
| 0x1031 | 0x1032 | query state | – / 2 bytes (`00 00`) |
| 0x1041 | 0x1042 | read MAC address [CONF] | – / 6 bytes (Sony OUI `00:24:8D`) |
| 0x1035 | 0x1036 | start directed scan [CONF] | channel list 1–13 + SSID IE / 0x2C |
| 0x1033 | 0x1034 | fetch scan results [CONF] | – / list of BSS entries with BSSID, capability, beacon IEs (SSID, rates, DS, RSN, WMM …) |
| 0x01ED | 0x01EE | configuration before connecting (rates/country?) [HYP] | 11 bytes |
| 0x1025 | 0x1026 | preparation (mode?) [HYP] | 4 bytes `0` / 4 bytes `0` |
| 0x1005 | 0x1006 | set target BSS [CONF] | BSSID, capability, DS channel, SSID IE, rate IEs |
| 0x1019 | 0x101A | WPA configuration incl. key [CONF, content redacted] | 0x4F |
| 0x1001 | 0x1002 | associate [CONF] | 1 byte |
| 0x1133 | 0x1134 | query link state | 14 bytes: `01 … 02` after associating, `01 … 04` after disconnecting |
| 0x1037 | 0x1038 | disconnect [CONF] | 1 byte |

Connect sequence (identical twice): `0x1035 → 0x1033 → 0x01ED → 0x1025 → 0x1005 → 0x1019 → 0x1001 → 0x1133 (state 2) → … → 0x1037 → 0x1133 (state 4)`.

## Diagnosis of the internal module
- **The module answers every command with status 1 (OK).** USB link, firmware, scan and configuration work.
- The router's RSN IE: group CCMP, pairwise CCMP, AKM PSK, capabilities 0x0000. That is plain **WPA2-PSK without PMF/WPA3**, so the earlier "WPA3/PMF router" suspicion does not apply to this network.
- The failure happens after `0x1001` during negotiation; netctl then disconnects with `0x1037`. That fits a defect in the radio or in the module's 4-way handshake. The exact error event (e.g. 0x40 WPA_ERROR) does not go through syscall 726 but through sys_netdev; it can be captured with a hook on `0xA7804`.

## What the replacement driver must do
Answer exactly these commands with status 1 and a matching payload: scan results in the `0x1034` format, the MAC via `0x1042`, connecting with its own WPA2 handshake, then the events DEVICE_READY, SCAN_COMPLETED and WPA_CONNECTED via `0xA7804`. This is implemented in `src/rt5370/mod/net.c`.
