# Feasibility study: USB Wi-Fi on the PS3 without modifying the OS

> This was the first assessment (2026-12-19). It was later overturned by the LV2 analysis in `05`–`07`: approach D (replacing the internal module's backend) turned out to be feasible and is what this project implements.

Labels:
**[DOC]** documented / well established in public sources (e.g. the Linux drivers `ps3_gelic_net`/`ps3_gelic_wireless`, psdevwiki, PSL1GHT/Cobra sources),
**[EXP]** demonstrated in practice by the scene,
**[UNKNOWN]** not publicly researched, new territory.

## 1. How the PS3 (GameOS) does networking

| Layer | Content |
|---|---|
| Lv1 (hypervisor) | Owns the real network hardware. Wired Ethernet **and** the internal Wi-Fi both sit on the same virtual device **"gelic"** (Gigabit Ethernet Link Interface Controller). The Wi-Fi module is not a standalone PCI/USB NIC but is driven through gelic hypervisor commands (scan, association, WPA keys). **[DOC]**, this is how the Linux driver `ps3_gelic_wireless.c` implements it. |
| Lv2 (GameOS kernel) | BSD-like TCP/IP stack (`sys_net`). Its only interface is the gelic driver. There is **no public, documented interface to register additional network interfaces (ifnet) at runtime**. **[DOC/UNKNOWN]** |
| Lv2 USB | USB host stack (`usbd`) with class drivers for HID, mass storage, audio, camera, Bluetooth. **No** driver for USB Ethernet (CDC-ECM/RNDIS/ASIX) and none for USB Wi-Fi chips. **[DOC/EXP]**, USB LAN adapters are demonstrably not recognised. |
| Userland | `cellNetCtl` / `netctl`: connection management for the XMB, games and PSN. Knows only the types "wired" and "wireless" (both gelic). The XMB connection test runs through this state machine. **[DOC]** |
| Homebrew/CFW | Cobra/Mamba/HEN can patch Lv2 memory and load kernel payloads and VSH plugins (`.sprx`); homebrew can talk to USB devices directly via the `sys_usbd_*` syscalls. **[EXP]** |

Consequence: for a USB Wi-Fi adapter to work **system-wide**, one would have to build what Sony never built: a complete Wi-Fi driver plus a hook into an undocumented kernel network stack.

## 2. Four levels to keep apart

1. **Wi-Fi inside one homebrew app**
2. **Wi-Fi system-wide for the PS3 system software (XMB, Store, browser)**
3. **Wi-Fi for games and native applications**
4. **Wi-Fi for the original network management incl. connection test/PSN**

Only level 4 meets the main goal.

## 3. Assessment of the approaches

### A – Native USB Wi-Fi driver in GameOS
Needed: (1) a driver for the chip, i.e. firmware upload and the 802.11 MAC (for the usual "SoftMAC" chips from Realtek/MediaTek/Atheros that means rebuilding a large part of Linux `mac80211`: rate control, power save, aggregation), (2) a WPA2 supplicant (4-way handshake, CCMP), (3) registering an interface in the Lv2 network stack, (4) a change to `netctl`/VSH so the XMB and games use that interface.
- Feasibility: loading code is possible (kernel plugin via Cobra/Mamba). Points 3 and 4 are **[UNKNOWN]**: no public project is known that ever added a network interface to GameOS, not even for the much simpler USB LAN adapters.
- Compatibility: tied to exactly one firmware version (kernel offsets).
- Stability and risk: kernel code without a debugger; a bug freezes the console. No brick if loaded into RAM only, but years of reverse engineering.
- Result at the time: **not feasible with public knowledge**, not testable without a console.

### B – Homebrew network component
Talk to the adapter via `sys_usbd` and run a userland driver plus supplicant plus TCP/IP (lwIP) inside an app.
- Possible in theory, but even if fully successful only **level 1**: network access exists only inside that app. Starting a game ends the app. VSH plugins survive but have only a few hundred KB of memory and cannot reach the games' network stack.
- Effort: very high (driver port). Benefit for the goal: practically none.

### C – Virtual additional network interface
Fails on the same points as A (3) and (4). A "virtual" interface still needs a real driver behind it. **[UNKNOWN]**, not feasible.

### D – Redirecting the internal module at system level
Patch the Lv2 driver so "Wi-Fi" frames go to a USB driver instead of the internal module. The module's command protocol (scan, association, status, keys) must be emulated completely so the VSH believes the internal module is working. That is A plus emulating the protocol. In theory the most elegant solution, in practice the hardest. **[UNKNOWN]** at the time. *(This is the approach the project eventually took, see `05`.)*

### E – External Wi-Fi → Ethernet bridge ✅
The USB adapter is not plugged into the PS3 but into a small bridge device: a **Raspberry Pi** (or another Linux machine) or a **Windows PC**. It joins the Wi-Fi and passes the connection to the PS3's LAN port over a cable.
- PS3 side: completely unchanged, setting "wired connection". The internal Wi-Fi is **bypassed entirely**.
- Reaches **level 4**: XMB connection test, PSN, Store, games, homebrew (webMAN, FTP, PS3NetSrv) work natively.
- Stability: high (mature Linux drivers). Performance: the PS3 LAN port has 1 Gbit/s, the internal Wi-Fi only 802.11g (54 Mbit/s gross), so the bridge is usually **faster** than the original Wi-Fi.
- Limitation: this is not "plug the adapter straight into the PS3". It needs a second device (a Pi, roughly €15–50) and a short cable. The Pi can be powered from the PS3's USB port (see `03_Installation.md`), which makes it almost a dongle.
- Effort: low. Risk for the console: none.

### E2 – Travel router in WISP/client mode
Same principle without your own adapter (e.g. a mini router running OpenWrt). An alternative if no Pi is available.

## 4. Decision at the time

| Approach | Level reached | Feasible | Risk | Chosen |
|---|---|---|---|---|
| A native driver | (4) | no, new territory | high | – |
| B homebrew | 1 | in theory | medium | – |
| C virtual interface | (4) | no | high | – |
| D redirect the internal module | (4) | no | high | – (later implemented) |
| **E bridge** | **4** | **yes** | **none** | **✅** |

Implemented for this:
- `bridge/linux/ps3-bridge.sh`: Raspberry Pi/Linux: adapter detection, setup, status, uninstall; persistent and automatic after boot.
- `bridge/windows/PS3-Bridge.ps1`: Windows PC: adapter detection, Internet Connection Sharing to the PS3 on/off, status.
- `docs/02_Internal_WiFi_Diagnosis.md`: check whether the internal module is really broken. The described failure (abort during key exchange, timeout) fits a **router setting** (WPA3/PMF) suspiciously well.

## 5. Why a Windows driver does not help
Windows drivers (NDIS miniport, `.sys`) are PE binaries for x86/x64 and call the Windows kernel (NDIS, WDF, executive). The PS3 has a PowerPC CPU (Cell PPU, big-endian) and a completely different kernel. There is neither ABI nor API compatibility, so an "NDISwrapper" approach is impossible. Only open-source Linux drivers can serve as a template for a port.
