# Ghidra analysis: LV2 4.84 CEX – internal Wi-Fi and network device layer

Console: **CECH-2004B** (Slim), firmware 4.84 Rebug, Cobra 8.1.
Source: an 8 MiB LV2 memory dump (base `0x8000000000000000`, not included in this repository).
All addresses below are **offsets from that base** and are valid for 4.84 CEX only.

Labels: **[CONF]** = confirmed in the dump/decompilation · **[HYP]** = hypothesis, still to be checked.

## Tools (reproducible)
| File | Purpose |
|---|---|
| `tools/lv2xref.py` | finds TOC/OPD, string references (via `ld/addi rX,d(r2)`) and `bl` callers |
| `tools/lv2dis.py` | small PPC64 disassembler for LV2 offsets |
| Ghidra project | PowerPC:BE:64:A2ALT, BinaryLoader; pre-script sets r2 = TOC and creates all 11,886 OPD functions |

## 1. Basics [CONF]
- TOC (r2) = `0x34FBB0`, 11,886 function descriptors (OPD `0x17D0–0x5E8A80`).

## 2. Kernel USB driver table (LDD) [CONF]
Entries of 0x80 bytes from `0x4F2200`: `{u32 index, 0xFEE1DEAD, char *name, …, name, probe, attach, detach}`.

| Index | Name | Note |
|---|---|---|
| 0 | MassStorage | |
| **1** | **jupiter_wlan** | **internal Wi-Fi**, probe `0xB5B1C`, attach `0xB627C`, detach `0xB654C` |
| 2 | kgbt | Bluetooth |
| 3–8 | HidUsb, usbpad, usbaudio, usb_video, eyetoy, sample_usb2cam | |
| 9–18 | Xbox/DS3/DS4 pads | registered by plugins (so extensible at runtime) |
| 19 | _cellUsbMtp | |

LDD registration in the kernel: `FUN_2615D0(ldd*)` [CONF]. Pads 9–18 show that foreign code can register LDDs at runtime [CONF].

## 3. Driver `jupiter_wlan` (internal Wi-Fi over USB)
- **Init `0xB4738`** [CONF]: reads two platform flags (`cfg+0x30` "Wi-Fi present", `cfg+0x31` "Wi-Fi via jupiter"). If no jupiter is expected, the placeholder LDD **`usb_wlan_dummy`** is registered instead (probe/attach/detach just return −1). Otherwise the 0x140-byte object is created (constructor `0xB5C50`) and registered. Global object pointer: TOC entry `0x34B2D0`.
- **probe `0xB5A34`** [CONF]: accepts only **VID `0x054C` / PID `0x036F`** with an interface of class `0xFF`/subclass `0x02`.
- **attach `0xB6154` → `0xB5CDC`** [CONF]: reads the endpoints (EP5 commands, EP6 and EP7 data), sends two vendor control requests (`0x40/0x01` and `0xC0/0x00`) and creates three channels:

| Object offset | Channel | Constructor | Endpoints | Netdev tag |
|---|---|---|---|---|
| `+0x28` | commands (EurusCom) | `0xB7F04` | EP5 in/out, 0x800 buffer | – |
| `+0x30` | data A | `0xB7048` | EP7 bulk in/out, 4 × 0x620 RX | **0x40** |
| `+0x38` | data B | `0xB7048` | EP6 bulk in/out | **0x20** |

- **RX callback `0xB696C`** [CONF]: packets from the USB IN pipe are placed in netdev packets (0x620 bytes, allocator `FUN_11E2C4`). The callback tags them with `pkt+0x20 |= channel tag`, queues them with `FUN_11DEBC(netdev+0x58, pkt)` into the **`sys_netdev` receive queue** and signals them with `FUN_11DB74(netdev+0x58, 0x10000, 0)` (= `sys_netdev_notify`). The USB frame carries a header with a u16 LE index at offset 0x0E.
- **TX** [CONF]: `0xB49EC(channel 0x20|0x40)` picks the channel object, `0xB6CE8` takes packets from its send ring (`{size=0x21, head, tail, slots[]}`) and submits them with `FUN_261120` (USB bulk submit) to the OUT pipe.
- **EurusCom** [CONF]: little-endian header `u16 cmd @0`, `u16 status @4` (1 = OK), `u16 len @6`. Codes seen: `0x1101`, `0x1109`, `0x110A`, `0x114B` (wake-on-WLAN), `0x1150`. Error output `EurusCom Error !` in `0xB82A4`.

## 4. Network device layer "ios:net" / sys_netdev [CONF]
- Netdev objects: TOC `0x34B3C0` (jupiter side), `0x34AD58` (Wi-Fi control). The event and packet queues sit at object+0x58.
- Wired Ethernet via lv1/gelic: interrupt `0xA28A8` (`_net_interrupt`), RX DMA `0xA5990`/`0xA5D30` (also queues via `FUN_11DEBC`).
- **Wi-Fi events `0xA7804`**: the codes match the Eurus events of the Linux driver `ps3_gelic_wireless.h` exactly:

| Eurus event | Meaning (Linux) | sys_netdev flag |
|---|---|---|
| 0x01 | DEVICE_READY | 0x80 |
| 0x02 | SCAN_COMPLETED | 0x100 (+value) |
| 0x04 | DEAUTH | → `0xA6BC4` |
| 0x08 | BEACON_LOST | 0x100 |
| 0x20 | WPA_CONNECTED | 0x4000 |
| 0x40 | WPA_ERROR | 0x2000 |
| 0x200/0x400/0x800 | others | same name |

- **Control dispatcher `0xA70A0`** (netctl → kernel): code `0x1101` = pass a Wi-Fi command on (`0xA68D0`/`0xA6B24`), negative codes −1…−5 = status queries (state, MAC/link etc.). Maximum packet length 0x5BC.
- Interface names `eth0`, `eth1`, `eth2`, `pppoe0`: functions `0x11C7B8–0x11D388`.

## 4b. Command path XMB → module [CONF]
- Syscall table at `0x363BE0`. sys_net = 700–726.
- **Syscall 726 `0x1211CC`** `(cmd, buf, len)`: copies the buffer into the kernel and calls `0xA21B0` → `0xA70A0` → `0xA6C9C`. Then `0xB469C` sends the command **unchanged** over jupiter via USB. So the command codes are defined by userland (netctl/XMB). The special cases `0x1001` and `0x1037` also toggle the interface state of `eth2` (`0x11CBE4`).
- The reply is awaited on a semaphore (`obj+0x18`) with timeout `obj+0x3C/0x40`.
- **USB frame** (`0xB74C8`, bulk OUT EP5): 0x18-byte header `01 01 06 00`, `u16le 1 @4`, `u16le seq @8`, then from `0x18`: `u16le cmd`, `u16le seq2 @0x1A`, `u16le 0x000A @0x1C`, `u16le (len-12) @0x1E`, then the payload. If the length is a multiple of the max packet size, a zero-length packet follows.
- Userland modules (decrypted with RPCS3): `libnetctl.prx` (strings `wlan_security`, `ssidlen`), `netconf_plugin.prx` (XMB pages for SSID/WPA key). Both go through `sys_net` and use no direct Wi-Fi syscalls. The caller of 726 sits in `libnet.sprx`.

## 5. Conclusions
1. [CONF] On the CECH-2004B, **control and data of the internal Wi-Fi run entirely over USB through an LV2 driver**. lv1/gelic is not involved. The hand-over to the network stack is a simple packet interface (allocate packet, tag, queue, notify).
2. [CONF] The XMB/netctl does not talk to the hardware but to "ios:net" (dispatcher `0xA70A0`) and receives events via sys_netdev flags.
3. [CONF, implemented] Replacing **only the USB side of the jupiter object** with our own driver (queue RX like `0xB696C`, TX instead of `0xB49EC`, answer EurusCom commands and raise events like `0xA7804`) leaves netctl, the XMB network settings, games and PSN unchanged. They still see "internal Wi-Fi".
4. [CONF, implemented] In the original, the module firmware does the WPA2 negotiation. The replacement driver does the 4-way handshake and CCMP (with the RT5370's hardware offload) itself.
