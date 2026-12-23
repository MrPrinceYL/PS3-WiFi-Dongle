# PS3-Wifi – USB Wi-Fi driver (RT5370) for the PS3

Goal: a Ralink RT5370 USB dongle (VID:PID `148F:5370`) replaces a PS3's broken internal Wi-Fi. It must work system-wide: XMB network settings, WPA2, PSN and games. The internal Wi-Fi of the project console has a hardware defect in its transmit path: it scans, but the router never receives its authentication requests (measured 2026-12-21, see `PITFALLS.md` section 12).

## Working rules
- **Read `PITFALLS.md` completely before every change or console action.** It lists every setback of this project and the rule it left; its section 13 is the known-good baseline and section 14 the checklist.
- Do only what the user asked: a question or analysis is answered in chat; commit, push, release, rename or delete only on request. Force pushes only with an explicit yes.
- Reply to the user in German, briefly.
- The original OS stays untouched. Everything runs in RAM only and is reversible: a reboot removes everything.
- Never report something as "working" without a real test on the console.
- Work as autonomously as possible and test over the network yourself. Only ask for what cannot be obtained otherwise.
- **Privacy:** `re/logs/eurus_log.bin` contains the Wi-Fi password in plain text (command `0x1019`) plus other people's SSIDs. Never print, copy or pass it on. `tools/wlankey.py:passphrase()` only reads it locally. Never write SSIDs, BSSIDs or the console's MAC into docs or code.

## Target system
- **Console:** PS3 Slim CECH-2004B, FW 4.84 Rebug (CEX kernel), Cobra 8.1.
- **Network:** IP `192.168.178.121` via wired LAN when the PS3 network setting is "wired".
- **webMAN MOD 1.47.35:** HTTP on port 80, FTP on port 21.
- **Router:** WPA2-PSK, CCMP, no PMF. The channel is given on the CLI when testing.
- **PC:** Windows 11 with WSL Ubuntu (gcc 15, python3). PS3 toolchain under `/usr/local/ps3dev` (ppu-gcc 13.2, PSL1GHT).

## Status (2026-12-21, v2.2.1)

| Step | Status |
|---|---|
| LDD registration, attach to the dongle, register access | ✅ tested |
| Firmware load (`rt2870.bin`, RT3070+ part) | ✅ |
| Chip init (extracted from Linux rt2800lib): probe 0.3 s, radio on 0.5 s, set channel | ✅ |
| RX (beacons, data) and TX (probe request → probe response) | ✅ |
| Auth, assoc, WPA2 4-way handshake, GTK, hardware CCMP | ✅ ARP request out encrypted, reply back decrypted |
| Station entirely in the kernel (`MOD_CONNECT`, about 0.5 s) | ✅ |
| PS3 network stack glue (`mod/net.c`): XMB scan/connect, DHCP, connection test, YouTube, incoming ping/webMAN/FTP without cable | ✅ tested 2026-12-20 |
| TX rate: OFDM 54 Mbit/s with hardware fallback, 10 retries (`TX_RTY_CFG` 0x134C; until 2026-12-23 written to 0x1344 by mistake, so only 2 were active); asynchronous TX with 8 bulk transfers (`MOD_NTX`) | ✅ measured early on 2026-12-20 via cable redirect: PC→PS3 ~1.5–1.8 MB/s, PS3→PC ~0.87 MB/s (before: 0.08) |
| Autostart without app/PC: VSH plugin `rtwifi.sprx` loads driver + module right at plugin start (since v2.2.2; before: 15 s after XMB start); the XMB connects over the dongle on its own | ✅ tested 2026-12-23 |
| Shutdown protection: hook on syscall 379 (`sys_sm_shutdown`) stops the driver before power-off/reboot | ✅ tested (power-off with driver loaded) |

### Autostart and on/off (state on the console)
- `/dev_hdd0/boot_plugins.txt` (Cobra) has the line `/dev_hdd0/plugins/rtwifi/rtwifi.sprx` (since v2.1.0; the plugin folder holds driver, modules, firmware). Since 2026-12-22 the user's `ds45pad` plugin follows it: edit only our line, never rewrite the file. Original backed up in `build/boot_plugins.orig.txt`. The old `/dev_hdd0/plugins/rtwifi.sprx` (v2.0.0) was deleted on 2026-12-23. `webftp_server.sprx` (webMAN) is the first line.
- Plugin source `src/rt5370/plugin/`, build with `wsl … bash /mnt/e/PS3-Wifi/tools/build_plugin.sh`. Test new plugins first via webMAN `/loadprx.ps3?slot=6&prx=…`, then add them to `boot_plugins.txt`.
- `/dev_hdd0/tmp/rtwifi_enabled.txt`: `1` on, `0` off (manual switch: write the file, reboot). The optional app EURUSNIF0 ("USB Wi-Fi Driver", 02.21) flips the kernel switch and the file; the plugin shows "USB Wi-Fi: off" / "… active".
- Fail-safe: before loading, the plugin creates `/dev_hdd0/tmp/rtwifi_boot.txt`. If the file still exists on the next boot, it switches the driver off (`enabled=0`) instead of loading again. Log: `/dev_hdd0/tmp/rtwifi_plugin.txt`.
- **Never reboot remotely while a module without a shutdown hook is loaded** (on 2026-12-20 this caused a hang and then the recovery mode, which can only be operated with an original PS3 controller over USB).
- PS3 network profile: "wireless". Without the driver loaded the PS3 then has **no network at all, not even over cable**. If the driver is off or broken, reaching the console needs cable + network setting "wired" (one physical action).
- Cable + dongle at the same time share one MAC and confuse the router; still, the cable is the only way to reach the console while modules are reloaded.

### Findings 2026-12-20 (discarded or reverted)
- **Several pending bulk-IN transfers (RX ring) starve TX:** usbd apparently processes a device's transfers in order; bulk OUTs wait behind reads that only complete with a radio frame. Also, `ClosePipe` only cancels the active transfer, not the ones queued behind it (module exit -16). It stays at one read transfer.
- The internal Wi-Fi module demonstrably does not transmit with our MAC (counter "frames from our MAC by another radio" = 0); it is not the cause of the TX failures.
- Diagnostics in `tools/eurus.py status`: line "air TX" (chip counters `TX_STA_CNT0/1`: acked, retries, given up), foreign frames with our MAC, last deauth reason.
- The webMAN message "Fehler!" at boot came from the driver app's `last_game.txt` entry (deleted).
- The Rebug overlay at the bottom right ("Connected From 0.0.0.0") is the Target Manager display, not an error.

## Architecture

```
VSH plugin rtwifi.sprx (Cobra boot_plugins.txt, folder /dev_hdd0/plugins/rtwifi/, src/rt5370/plugin)
  ├─ at plugin start: kernel symbols (cache / 4.84 table / search), loads rtdrv.bin via Cobra sc8 0x6CE1 (≤8 KB)
  │             → driver payload: LDD "rt5370dv", mailbox thread "rt5370mb", event syscall, sys_sm_shutdown hook
  ├─ per attached dongle: module image (rtmod.bin / rtlmod.bin) by USB ID table, firmware into the mailbox,
  │             alloc via MB_CALL, relocate, poke (syscall 7), MB_FLUSH, init
  └─ loop: rt_sync + rt_wait (event syscall); frees stopped modules, hands the link back to the internal module
App EURUSNIF0 (optional, src/eurus_sniffer/app): flips ctx->enabled (+ file); loads/unloads the driver only without the plugin
PC (tools/*.py) ── webMAN /peek.lv2 /poke.lv2 ──► mailbox ──► driver thread ──► module (commands ≥ 0x100)
```

### Directories
- **`src/rt5370/drv/`:** resident driver payload (position-independent, no TOC).
  - `drv.h`: OPD constants, mailbox protocol, `struct rt_ctx` (at payload+0x1000).
  - Mailbox commands: `MB_PING 1`, `MB_CTRL 2`, `MB_FWLOAD 3`, `MB_PEEK 4`, `MB_CALL 5` (any kernel OPD, development only), `MB_FLUSH 6`, `MB_QUIT 9`. From `0x100` the command goes to the module (`ctx->mod_cmd`).
- **`src/rt5370/mod/`:** kernel module with its own TOC, linked at 0.
  - `mkmod.py` builds `rtmod.bin` (header `RTMODIMG`, image, relocation list `R_PPC64_ADDR64` + `R_PPC64_TOC`). `mod_header` is always at offset 0 (section `.modhdr`).
  - Commands (`mod.h`):

    | Area | Command | Code |
    |---|---|---|
    | Diagnostics | `MOD_PING` | 0x100 |
    | Chip | `PROBE` | 0x101 |
    | | `RADIO` | 0x102 |
    | | `CHANNEL` | 0x103 |
    | | `FILTER` | 0x104 |
    | | `SETMAC` | 0x105 |
    | Registers | `REG_READ` | 0x106 |
    | | `REG_WRITE` | 0x107 |
    | Raw frames | `RX` | 0x108 (with fc filter) |
    | | `TX` | 0x10A (wcid/IV for HW CCMP) |
    | | `SETKEY` | 0x10B |
    | State | `STATE` | 0x109 |
    | Station | `CONNECT` | 0x10C |
    | | `ETH_TX` | 0x10D |
    | | `ETH_RX` | 0x10E |
    | | `STA` | 0x10F |
- **`src/rt5370/core/`:** platform-independent core.
  - `rt2800_ext.c`: generated by `tools/extract_rt2800.py` from Linux v6.12 `rt2800lib.c` (GPL-2.0). Do not edit by hand.
  - `linux_shim.h`: Linux types and macros.
  - `rt5370_os.h`: platform hooks (ctrl, udelay, log, tx, rx, time, random).
  - `rt5370_core.c`: probe, EEPROM (eFuse), enable_radio, channel, MAC/BSSID, `rt5370_set_key`.
  - `sta.c`: 802.11 station with probe/auth/assoc, 4-way handshake, group rekey, Eth↔802.11.
  - `wpa_crypto.c`: SHA1, HMAC, PBKDF2, PRF, AES-128, key wrap. Self-test `wc_selftest()`.
- **`src/rt5370/loader/`:** shared loader for plugin and app (`rtload.c`: scan modules, driver load/unload, `rt_sync`, `rt_wait`, `rt_handback`, `rt_set_enabled`; `syms.c`: kernel symbol resolution). `RT_DIR`, `RT_HANDBACK_MS` in `rtload.h`.
- **`src/rt5370/plugin/`:** VSH plugin `rtwifi.sprx` (build with `tools/build_plugin.sh` in WSL). Not reproducible byte for byte: restore releases from the release ZIP.
- **`src/rtl8192cu/core/`:** Realtek backend (`hw_rtl8192cu.c`, generated `rtl8xxxu_ext.c`, firmware `fw.S`).
- **`src/rt5370/host/`:** `librt5370host.so` (WSL). Runs the core on the PC against the mailbox and tests the crypto (`test_crypto.py`).
- **`src/rt5370/probe/`:** first LDD test (historical).
- **`src/eurus_sniffer/`:** EurusCom capture via a syscall 726 hook (`payload/`) and the loader app (`app/source/main.c`).
  - Mode is in `/dev_hdd0/tmp/eurus_mode.txt`; without the file the app runs in `rt` (driver switch). Other modes are the developer capture tools.
  - State file `/dev_hdd0/tmp/rtprobe.state`.
  - Reports in `/dev_hdd0/tmp/eurus_sniffer.txt` and `.steps`.
- **Local only (not in the repository, see `.gitignore`):**
  - `ext/linux_rt2x00/`, `ext/linux_rtl8xxxu/`: Linux sources (reference).
  - `fw/ralink/rt2870.bin` (firmware v36), `fw/realtek/rtl8192cufw*.bin`.
  - `re/`: LV2 dump `lv2_484CEX.bin` (base 0x8000000000000000), `prx/`, `logs/` (private).
  - `ghidra/decomp.sh <hexoff…>`: decompiles to `ghidra/out/c/<off>.c`.
- **`docs/01–08`:** analyses; especially `05` (LV2 network), `06` (Eurus protocol), `07` (kernel probe); `08` is the (historical) first console test plan.
- **`PITFALLS.md`:** all setbacks, rules, baseline and checklist (read first).

## Build and deploy
```bash
# build everything (sniffer payload, driver, module, app, PKG → build/PS3_USB_WiFi_Driver.pkg)
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu -u root -- bash /mnt/e/PS3-Wifi/tools/build_sniffer.sh
# module only
wsl.exe -d Ubuntu -u root -- bash -lc "export PS3DEV=/usr/local/ps3dev; cd /mnt/e/PS3-Wifi/src/rt5370/mod && make && cp rtmod.bin rtlmod.bin ../../../build/rtwifi/"
# upload the plugin folder files (build/rtwifi → /dev_hdd0/plugins/rtwifi; module changes take effect at the next
# module start = re-plug or reboot); N > 0 also starts the app N times (with the plugin active: off/on switch)
bash tools/ps3deploy.sh 0          # PKG=1 bash tools/ps3deploy.sh 0  → app PKG (if the EBOOT changed)
python tools/make_release.py       # release ZIP + app PKG into build/release/<ver>/
```
- **Never replace only `EBOOT.BIN` via FTP.** That gave a black screen. Always install new EBOOTs as a PKG: FTP to `/dev_hdd0/packages/`, then webMAN `/install.ps3/...`. This route can hang; then ask the user to install the PKG through the Package Manager.
- Start the app via webMAN `/play.ps3/dev_hdd0/game/EURUSNIF0`, then `/play.ps3`.
- After a PS3 reboot, delete the stale `/dev_hdd0/tmp/rtprobe.state` via FTP if a tool complains.
- Check every FTP read-back by size and sha1 (back-to-back reads can come back empty or truncated).
- In Windows programs (curl, python) use `E:/` paths, not `/e/` paths.

## Test sequence (PC)
Historical first console test of the multi-dongle work (`docs/08`); the steps still describe the checks, but the paths are from before v2.1.0 (driver files then in the app):
```bash
python tools/console_test.py pre       # state, nothing changed
python tools/console_test.py deploy    # bins + plugin + app PKG (new driver layout), clears the symbol cache
#   restart the console (by hand or webMAN; the old module has the shutdown hook)
python tools/console_test.py boot      # symbols from the 4.84 table, driver, module, connection
python tools/console_test.py swap      # RT5370 <-> RTL8192CU by hand
python tools/console_test.py toggle    # off/on in the app by hand
```
```bash
python tools/rtmod.py ping fw probe radio            # firmware, chip, radio on
python tools/rtmod.py mac ch1 rx5 preq1 log          # receive, probe request
wsl … python3 tools/mlme.py "<SSID>" <channel>       # station from the PC (needs librt5370host.so)
wsl … python3 tools/sta.py  "<SSID>" <channel>       # station in the kernel + ARP test
```
- `tools/rtctl.py` is the mailbox client (via webMAN, with retries). `info/rd/wr/peek/fw` as CLI.
- `tools/rthost.py` runs the C core on the PC. Very slow: about 18 min for enable_radio.
- `tools/wm_peek.py` reads and writes via webMAN. That only works in the lower LV2 range; `0x8000000300…` is only reachable via `MB_PEEK`.

## Key facts (LV2 4.84 CEX)
- TOC `0x34FBB0`, syscall table `0x363BE0`, syscall 726 = `sys_net_eurus_post_command` (OPD `0x320DA0`).
- **Cobra payload limits:**
  - `sc8 0x6CE1` returns 1 on success.
  - Payloads around 150 KB freeze the console, ≤8 KB are fine. Get larger blocks via `alloc 0x5122C0` (pool `0x27`).
  - Free with Cobra `0x6CE3`.
  - PS3MAPI peek freezes. Syscalls 6/7 work.
- **usbd OPDs:**

  | Function | OPD |
  |---|---|
  | RegisterLdd | `0x33D918` |
  | UnregisterLdd | `0x33D900` |
  | OpenPipe | `0x33D8E8` |
  | ClosePipe | `0x33D8D0` |
  | ScanStaticDescriptor | `0x33D8B8` |
  | ControlTransfer | `0x33D8A0` |
  | **Bulk** | **`0x33D888`** (type 2) |
  | Type 3 transfer (interrupt) | `0x33D858` |

- **Other kernel OPDs:**

  | Function | OPD | Note |
  |---|---|---|
  | net alloc | `0x320968` | `(0,size,0)`, DMA-capable in the `0x8000000300000000` range |
  | free | `0x320920` | |
  | timer_usleep | `0x304E88` | |
  | ppu_thread_create | `0x512370` | |
  | ppu_thread_exit | `0x512380` | |

- **LDD probe:** must return 0, write the interface descriptor pointer to `*out` **and** call `SET_CONFIGURATION` (`0x33CB50`) itself. Otherwise no attach.
- **RT5370 facts:**
  - `MAC_CSR0 = 0x53900502`. Runs at USB 2.0 high speed (bcdUSB 2.00, bulk endpoints 512 bytes; EP0 64 bytes).
  - Endpoints: EP `0x81` IN, `0x01` OUT.
  - TXWI has 4 words.
  - TX format: TXINFO + TXWI + frame + pad + 4-byte end pad.
  - RX format: RXINFO 4 + RXWI 16 + frame (+L2PAD) + RXD 4.
- **Crypto pitfalls:**
  - HW decryption only works once the BSSID registers (`0x1010`/`0x1014`) are set.
  - The CCMP PN must increase within one PTK, otherwise the AP drops frames as replays.
  - Pairwise key on WCID 33, group key as shared key BSS 0.
  - Send message 4/4 before installing the keys (then wait 20 ms).
- **PS3 timebase:** 79.8 MHz.

## Step 2: network stack glue (implemented in `src/rt5370/mod/net.c`)
- Worker thread `rt5370net` starts by itself at module init: firmware, probe, radio, hooks.
- Hooks: `0xB469C` (EurusCom commands → own replies/events), `0xB4914` (data TX, port flag 0x20/0x40), `0xB7E30` → blr (internal module events blocked), `0xA4C5C` (packets without port flag went to gelic/cable → to the dongle when the cable link is down).
- The internal module is disconnected at start via 0x1037 (same MAC as the stack). The dongle takes the stack MAC from the first TX packet and reconnects.
- Cable link: `lv1_net_control(bus,dev,2,port)` with netdev `*(0x4068B0)`, port `netdev+0x12C`, bit 0. Redirect only after the link was "up" once.
- Cable path packets need software checksums: packet flag 2 = IPv4 header, 8 = TCP, 4 = UDP.
- **Module size < 0x1FF00 (memory)**: larger modules froze the console on load; `mkmod.py` aborts.
- Diagnostics: `tools/eurus.py status|plog|connect`, MOD_NET ops 3 (packet log), 4 (port state), 5 (inject frame), 6/7 (capture cable path).
- With cable plugged in and the wireless profile, cable and dongle share the same MAC; a forced redirect confuses the router (access lost until reboot).

## Earlier static analysis for step 2
Results of the static analysis (read only, details in `docs/05` and `docs/06`):
- The internal Wi-Fi runs through the LV2 USB driver `jupiter_wlan` (internal module `054C:036F`, dev 2 after boot).
- **Commands (EurusCom), EP5:**
  - The OUT frame has a 0x18-byte header `01 01 06 00 …`, then `cmd/seq/0x000A/len-12` and the payload.
  - IN frames: if `byte[2]==6`, a reply follows from `+0x18`. If `byte[2]==8`, it holds `byte[3]` events of 0x40 bytes each from `+4`.
  - Event layout (u32 LE): `@0` tag, `@4` code, `@0xC` data length, scan-done value at `@0x24`.
  - Event codes: 1 READY, 2 SCAN_COMPLETED, 4 DEAUTH, 8 BEACON_LOST, 0x20 WPA_CONNECTED, 0x40 WPA_ERROR. Processed in `0xA7D90` → `0xA7804` (sys_netdev flags).
- **Data packets:**
  - The network stack (`0xA4BD8`) hands packets with `pkt+0x20` flag `0x40`/`0x20` to jupiter (`0xB4914` queues, `0xB6CE8` sends). Jupiter adds no header of its own.
  - RX `0xB696C` puts USB data directly into netdev packets (`0x620` bytes) and queues them in `netdev+0x58`.
  - A 16-byte frame with an index at `0xE` belongs to initialisation.

## Project status
**RT5370 finished (2026-12-20).** The driver starts automatically and connects the PS3 over the dongle.

**Multi-dongle (2026-12-20, written offline, NOT tested on the console):**
- Chip HAL `src/rt5370/core/hw.h` (one backend per module image), platform API `core/os.h` (in `mod.c`). `sta.c`/`net.c` are chip-independent; RSSI is dBm everywhere.
- `rtmod.bin` = RT5370 (refactored, same register sequence as before), `rtlmod.bin` = RTL8192CU family (`src/rtl8192cu/core/hw_rtl8192cu.c` + generated `rtl8xxxu_ext.c`, firmware TMSC/B embedded via `fw.S`). Both < 0x1FF00.
- **Self-describing modules:** `HW_META(name, firmware, ids...)` in each backend → non-loaded section `.modmeta` → `mkmod.py` appends it to the image (header `meta_off/meta_size`). Firmware spec `"file@offset"` is staged into the mailbox before init (RT: `rt2870.bin@4096`). ID lists: `tools/gen_usb_ids.py`.
- **Driver (`rtdrv.bin`, 0x2000 bytes, ctx at 0x1600):** ID table at `RT_IDS_OFF` 0x1800 (192 entries) = {vidpid, module number} built by the loader from all images. One dongle at a time. Event syscall in the first free slot 880–889 (`ctx->sc_num`; slot must equal the ENOSYS OPD 0x33EBF0): `RT_SC_WAIT(seen)` blocks on a kernel semaphore (`ctx->sem`, LV2 `semaphore_initialize/wait_ex/post_ex`, timeout 0 = none) until `ctx->gen` changes; `event()` raises `gen` and posts once per waiter (Dekker order: waiter counts itself before checking `gen`). `RT_SC_NOTIFY`. Attach/detach raise `gen`. The mailbox thread stops the module itself (`check_module`) when detached, re-attached or `ctx->enabled = 0`, retries mod_exit -16 for ~5 s, and leaves the block in `mod_stale` for the loader to free. Unregister unhooks the syscall and waits for waiters.
- **Loader `src/rt5370/loader/rtload.c`** (plugin and app): `rt_scan` (modules in USRDIR, sorted), `rt_driver_load/unload/find`, `rt_sync` (level-triggered: free stale, start the module for the attached dongle), `rt_wait/notify`, `rt_set_enabled` (kernel switch). Poke order at start: mod_slot|mod_attach, mod_cmd, mod_base.
- **Plugin:** loads the driver at boot also when switched off (enabled from the file), sets `ctx->daemon`, then loops `rt_sync` + `rt_wait` (no polling, no file I/O). Guard file around driver load and every module start (fail-safe as before).
- **App:** with the plugin active it only flips `ctx->enabled` (+ file); otherwise loads/unloads the driver itself (no hot-swap then).
- MOD_RX returns the decoded frame (a5 len, a6 rssi dBm, a7 hl | dec<<16); MOD_TX a1 flags (1 ACK, 2 OFDM, 4 FAST, 8 CCMP), a2/a3 PN; MOD_SETKEY a0 pairwise, a2 keyidx, data bssid+key@8. `rtmod.py`/`mlme.py` updated.
- First console test: `tools/console_test.py` (see "Test sequence"): RT5370 regression first, then swap to RTL8192CU, then the on/off switch.
- Module memory (v2.2.3): rtmod 0x1f1b0 (headroom 0xd50), rtlmod 0x1eafc (limit 0x1FF00); sta.c `txb` is 1600 bytes (largest frame: netdev packet 0x620 - 14 + 32), packet log 32 entries. New rtmod features need memory found first.

**Firmware-independent addresses (2026-12-20, NOT tested on the console):**
- `tools/gen_syms.py` (needs `re/lv2_484CEX.bin`) makes masked code patterns → `src/rt5370/drv/syms.h` (enum `SYM_*`) and `src/rt5370/loader/syms_pat.h`. It checks that each pattern is unique and resolves to the 4.84 address.
- `loader/syms.c`: `sym_verify` (cache or 4.84 table checked against the kernel, about 300 peeks) and `sym_resolve` (full 8 MB search via syscall 6). Host test: `gcc -O2 -o /tmp/t src/rt5370/loader/test/test_syms.c && /tmp/t re/lv2_484CEX.bin`.
- The loader writes the table to payload + `RT_SYMS_OFF` 0x1E00 (`RT_BIN_SIZE` now 0x2000). The driver uses `SYM(c, X)`; the module copies the table at `mod_init` into `lv2_sym[]` (`KSYM(X)`).
- Hooks save the original instructions at runtime and check them masked. The asm stubs take the kernel TOC and jump targets from slots.
- Cache `/dev_hdd0/tmp/rtwifi_syms.bin`. The plugin guard file also covers the search; when unresolved: notification, no driver.
- Still 4.84-only: the sniffer payload (syscall 726 hook) and PC tools (`rtctl.py`, `wm_peek.py`). Struct offsets inside the network stack are assumed stable.

**Console test prepared (2026-12-20):** `docs/08_Console_Test_Plan.md` + `tools/console_test.py` (`pre`, `deploy` with backups, `boot`, `swap`, `toggle`, `log`, `rollback`). Rollback files of the version on the console (`82a9cf4`): `build/rollback/` (PKG, plugin, bins; local only).

**Console test 2026-12-21 (`docs/08`):**
- ✅ Symbols from the 4.84 table, driver, event syscall 880, RT5370 connects (cable pulled: ping 0 % loss, ~0.4 MB/s down, ~1.6 MB/s up).
- ✅ Hot-swap RT5370 ↔ RTL8192CU: the plugin stops/frees one module and starts the other.
- ✅ App on/off with the plugin active (2 beeps = off, 1 beep = on). Once the network did not come back after "on"; not reproduced.
- ❌ RTL8192CU: after the LDO write (`REG_LDOA15_CTRL`, `init_phy_bb`) or at runtime, the dongle stops answering control transfers (result 0x20, later timeouts), also on a fresh pipe. Once it ran for minutes until a group rekey. Looks like power/hardware; open.
- ❌ App popup goes via webMAN localhost and was not shown; use the plugin's notification instead.

**2026-12-21, later (v2.0.0):**
- ✅ Power-off/reboot with the driver loaded is clean (XMB menu and power button). Cause of the hang: the plugin thread in the event syscall; the semaphore wait now ends on any refusal but the timeout (0x8001000B), and the driver hooks syscall 379 itself (stops module, releases the event syscall, ends the mailbox thread). The module no longer hooks 379.
- ✅ App on/off: "USB Wi-Fi: off" / "... active" notifications from the plugin once the XMB is in front for 4 s.
- ✅ No XMB error 8013013D after "on": the stopping module stores the joined network in `mbox->link`, the next module rejoins silently instead of sending "link lost".
- App renamed "USB Wi-Fi Driver", package `PS3_USB_WiFi_Driver.pkg`, APP_VER 02.00. Releases v1.0.0 (`82a9cf4`) and v2.0.0 on GitHub.

**v2.1.0 (2026-12-21):** standard plugin layout. All driver files in `/dev_hdd0/plugins/rtwifi/` (`RT_DIR` in `loader/rtload.h`); the app (default mode `rt`) is only an optional switch and carries no driver files; `tools/make_release.py` packs the ZIP. Console-tested: boot from the folder, app off/on.

**Handback + memory fix (2026-12-21, console-tested):** a pulled dongle left `mod_exit` at -16 forever (1 read, 7 writes never called back) → block leaked, no "dongle removed", no handback. Ghidra: usbd disconnect `0x257248` aborts endpoints, frees all ioreqs without callback (`0x256008`) and the pipes (`0x252f5c`) before the LDD detach. `mod_exit` now forgets transfers and pipe numbers when its dongle is gone. Plugin reacts to "no module running" (not only "freed") and after 5 s (`RT_HANDBACK_MS`) calls `rt_handback()`: clears `mbox->link`, sends DEAUTH+BEACON_LOST via MB_CALL(`SYM_WL_EVENT`) → XMB joins through the internal module (on this console: 8013013D, the internal is broken). App unload hands back too. Verified: exit 0, block freed and reused, handback logged, replug → active.
- Connection error 8013013D after "active" at boot (2026-12-21, measured with a start-up timeline, then removed): not shown when booting with the driver off. With the module, netctl reports a failed link right at module start (we send no event then) and joins again by itself through the dongle ~10 s later; with the "link lost" kick deferred it is the same, so the kick is not the cause. Most likely the internal module's reaction to our 0x1037 while netctl was still joining through it. Accepted (the user's internal module is broken); on a console with a working internal module the takeover may show the same message once. Changes reverted.

**Internal Wi-Fi diagnosis (2026-12-21, measured; tool not kept, user's decision):** a listen-only diagnosis build of rtmod (foreign address, no TX, on the AP's channel) recorded the internal module's frames while netctl connected through it. It sends correct auth requests to the right BSSID on the right channel (1 Mbit/s, 1/s with 7 retries); the router never ACKs or answers (2 runs). The dongle succeeds from the same spot, same MAC, same rate. → Transmit path of the internal module is defective (hardware). Boot-time 8013013D and the error after a handback are therefore expected on this console. Details: `PITFALLS.md` section 12.

**Link stability (2026-12-23, `PITFALLS.md` 11b, released in v2.2.3):** cause found: the retry limit went to 0x1344 (`TX_RTS_CFG`) instead of `TX_RTY_CFG` 0x134C, so the chip used 2 retries. Fixed: 16 MB FTP downloads OK (0.7–0.85 MB/s), 0 frames given up. Same build also has the Linux link work (`rt5370_link`: VGC tuning, VCO recalibration every 10 s, EEPROM LNA gain).

**Open points (after the console test):**
- 11n (HT) rates for both chips (largest gain: speed).
- More dongles: MT7601U, RTL8188EU/FU. RTL8192CU A-cut firmware (module space).
- WPA3/SAE, TKIP, PMF are not supported.
- Other firmwares unverified (no console).
- **USB ports (user requirement):** console-tested 2026-12-21 (v2.2.1): ports 1 and 2, a 4-port hub, Mayflash `33DF:000C` next to the dongle, hot-plug and boot. The earlier "port 2 never offered" case (usbd offered 2 other devices, not the dongle; `rt_probe` unchanged since 20.12) did not come back: below our driver, cause unknown.
- **Several dongles at once:** only the first one offered is used (`rt_probe` refuses others while one is attached). Pulling it does not switch to the second (usbd offers a device only once): it needs re-plugging. Future goal.

**Current state (2026-12-23):** v2.2.3 released (retry register fix: large transfers stable; Linux link tuning). Before that, v2.2.2 hotfix (tag `v2.2.2`; ZIP + the unchanged v2.2.1 app PKG): no "unknown USB device" and no 8013013D at boot (driver and module start at plugin start; notification waits for `explore_plugin`), live signal strength (0x103D), MAC for webMAN (0x103F). The console runs exactly the v2.2.3 files (sha1 verified, table in `PITFALLS.md` section 13). The Rebug overlay "IP Address 0.0.0.0" asks `eth0` (cable) and is not ours (`PITFALLS.md` section 8). Repository renamed to `MrPrinceYL/PS3-WiFi-Dongle` (remote updated; local folder stays `E:\PS3-Wifi`). Handback delay stays 5 s (user tried 10 s, went back). The user paused the project here.

Next goals in the user's order of priority (set 2026-12-21):
1. Several dongles at once: when the active one is pulled, a second plugged-in dongle takes over by itself (usbd offers a device only once; `rt_probe` refuses others while one is attached).
2. 11n (HT) rates for both chips (speed).
3. More dongle models (MT7601U, RTL8188EU/FU).
Not pursued: other firmwares (cannot be tested), WPA3/TKIP/PMF (not needed).
