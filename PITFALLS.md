# PITFALLS – everything that went wrong in this project, and the rule it left

**Read this file completely before every change, every console action and every answer about the state of the project.** The project is fragile: a few bytes of module size, one wrong half of a u64, one remote restart or one guessed fix have each cost hours, and once a console in recovery mode. Almost every setback had the same shape: one change was "obviously right", it was not checked against the last known-good state, and the next steps were built on it. This file exists so that this never happens again.

Sources: every session transcript (2026-12-19 to 2026-12-23), commit history, CLAUDE.md, memory notes. Privacy: no SSID, BSSID, MAC or passphrase is written here, and none may ever be.

---

## 0. The ten rules (short form)

1. **Known-good first.** Before touching anything: which files run on the console (sha1 + size, section 13), which commit they come from, what the expected behaviour is. Every change is measured against that baseline.
2. **Evidence before a fix.** Name the cause with data (log line, counter, Ghidra address, capture). "Probably" is not a cause. No console trial-and-error rounds ("keine trial and errors mehr", "hör auf sachen zu vermuten").
3. **One change per test.** Never bundle an unproven change with a fix. If a test fails, go back to the known-good build, not forward with another guess.
4. **Nothing at boot that is not fail-safe.** Boot-time actions need the guard file and must have been tested by hand without a reboot first. Recovery mode cannot be left by this user (section 1).
5. **Never restart the console remotely while code without a shutdown path is loaded.** The user restarts by hand unless the shutdown path is proven.
6. **At most one physical action per step, and say why.** The user walks to the console every time. Batch questions so that one round trip answers them; read counters first.
7. **Check sizes and limits on every build:** module memory < 0x1FF00, driver code < ctx offset 0x1600, payload ≤ 8 KB, plugin sprx. A build that "only" grew can freeze the console.
8. **"Works" only after a real console test,** with the exact files that will be released (byte-identical, sha1 checked). Offline code is labelled "untested".
9. **Do only what was asked.** No commit, push, release, rename or deletion that the user did not ask for. A question ("prüfe ob…", "ich wollte das nur wissen") is not a request to commit.
10. **Write it down now.** Every finding goes into CLAUDE.md (state) or this file (pitfall) in the same session, and the notes must match reality (verify, do not trust a summary).

---

## 1. Console safety (the worst incidents)

### 1.1 Recovery-mode soft-lock (2026-12-20) – the most severe incident
- **What happened:** to get an autostart I created `/dev_hdd0/autoexec.bat` (webMAN runs it at boot; it started the driver app) and then triggered a remote `webMAN /restart.ps3` while the driver was loaded and had **no shutdown hook**. The PS3 hung during shutdown/reboot (ping answered, webMAN dead). The user had to hold the power button. The console then booted into **recovery mode** again and again ("connect the controller with a USB cable"), which needs an original/compatible controller over USB. The user only has a PS5 pad via a Mayflash Magic-S Pro 2 adapter (adapter LED yellow = PS3 mode, not blue as I first claimed wrongly); recovery mode did not react to it. webMAN does not run there, so nothing could be done from the PC. The user got back to the XMB only with great effort.
- **Cause:** a kernel thread/hook still active during `sys_sm_shutdown` + an untested boot-time script + a remote restart without asking.
- **Rules:**
  - Never create boot-time scripts (autoexec.bat, webMAN autoboot, boot_plugins entries) without a guard flag that can be cleared over FTP, and without running the exact action by hand first (no reboot).
  - Never restart remotely with a module/driver loaded unless the shutdown path is proven on the console. Ask the user to restart by hand.
  - Do not invent explanations under pressure (I first said the recovery prompt was "normal after a hard power-off" and gave controller advice that did not fit). Say what is known, what is not, and what was my fault.
  - Do not let the user connect the PS3 HDD to Windows (encrypted; Windows may offer to initialise it).

### 1.2 Black screens
| # | Cause | Rule |
|---|---|---|
| 1 | The app used PS3MAPI LV2 peek with a full `0x8000…` address; Cobra expects an offset → lv1 read a wrong address and froze. | Use syscall 6/7 for LV2 peek/poke, and check a known value first. PS3MAPI peek freezes. |
| 2 | A 150 KB Cobra dynamic payload (`sc8 0x6CE1`) froze the console (Cobra 8.1, probably malloc without NULL check). Proven by a 16 B noop (ok), 0x2000 (ok), 0x25640 (freeze). | Payloads ≤ 8 KB. Larger blocks: allocate in the kernel (`alloc 0x5122C0`, pool 0x27) and copy. |
| 3 | Replacing only `EBOOT.BIN` of the app via FTP → black screen at start. | Always install a new EBOOT as a PKG (FTP to `/dev_hdd0/packages/`, webMAN `/install.ps3/…`, or the user via Package Manager). |
| 4 | Loading a module with memory 0x20170 → black screen, twice. | Module memory must stay **< 0x1FF00**; `mkmod.py` aborts above it. Never disable that check. |

### 1.3 Power-off / reboot hang with the driver loaded (2026-12-21)
- **Symptom:** XMB power-off (and later even the power button) left the LED blinking; only holding the button for 10 s helped.
- **What went wrong in the process:** several **guessed** fixes were shipped one after another (1 s bounded wait, bounded plugin stop, removing the extra control pipe). Each needed a console round trip and failed. The user was furious ("hör auf sachen zu vermuten … keine trial and errors mehr") and at one point wanted the whole event syscall and hot-swap removed.
- **Real cause:** the plugin thread was blocked inside the driver's event syscall; the semaphore wait did not end when the system wanted to stop the thread.
- **Fix:** the wait ends on any refusal except the timeout (0x8001000B) – 0x8001000C means "the thread must end"; the **driver** hooks syscall 379 (`sys_sm_shutdown`) itself: stops the module, releases the event syscall, ends the mailbox thread, then calls the original. The module no longer hooks 379 and has no extra control pipe.
- **Rules:** a blocking kernel wait must always have an exit for "thread must end". Analyse the stuck state (who blocks where) before changing anything. Do not strip features to hide a bug: the user explicitly rejected that ("es ist ja nicht nur ein projekt für mich sondern für alle").

### 1.4 Losing network access to the console
- With the PS3 network profile "wireless", **unloading the driver leaves the console with no network at all, not even over cable**. `ps3deploy.sh` over cable with the driver loaded made the PS3 unreachable; only a reboot helped.
- With the cable plugged in, cable and dongle use the **same MAC**. An unconditional redirect of cable-bound packets to the dongle made the router flap and cut access until reboot. The redirect runs only when the cable link is down **and** was seen up once (`gl_seen_up`).
- Probing the wrong port (port 0) once enabled the redirect wrongly. Diagnosis op 4 is read-only; the real port comes from `netdev+0x12C`.
- Reaching a console whose driver is off or broken needs **one** physical action: cable in + network setting "wired". Plan for that before deploying.
- Thread creation failed with 0x80010001 after many module reloads in one boot (probably a resource leak). After many reloads: reboot by hand before testing further.

---

## 2. Process failures ("one step forward, 1000 back")

| What happened | Rule |
|---|---|
| 2026-12-20: endless cable-in / cable-out and restart cycles while trying an RX ring and 802.11n changes. The real cause of slow TX (weak radio link of the dongle, TX give-up 7.8–20 %) was independent of the code and visible in the chip counters all along. | Read `tools/eurus.py status` ("air TX" line: acked / retries / given up) and measure the unchanged state **before** changing code. |
| Several changes in one deploy; when the test failed nobody knew which change was guilty. | One change per console test. Keep a copy of the last working binaries (`build/rollback/`, release ZIP). |
| After a failure I kept building on the broken state instead of reverting. | Revert to known-good first, then reproduce, then fix. |
| The user had to ask "für was machen wir das, was genau testest du?" | Before each physical step: say what is tested, what result is expected, and what each outcome means. |
| Python edit scripts with `rindex`/replace deleted a large block of `net.c`; a sed line delete left duplicate declarations; an assert failed because the search text also appeared in a comment. | Edit with exact, unique anchors (`assert s.count(a) == 1`); after any scripted edit run `git diff --stat` and read the diff. |
| A regex rename changed an include into `../core/mod_sta.h`. | Never run blind regex renames over source; grep the result. |
| A diagnostic build (boot timeline) and a deferred "link lost" kick were left in the tree while the user decided the boot error was not worth fixing. | Diagnostic code is reverted (`git checkout`) the moment it has answered its question; the console gets the committed files back. |
| 2026-12-21: the user asked "prüfe ob mein internes WLAN-Modul kaputt ist … reine Analyse". I committed and pushed the diagnosis tool and docs. The user: "ich wollte das nur wissen, nichts commiten" → the commit had to be removed with a force push. | A question or analysis request is answered in chat. Commit/push/release only when asked. |
| My summaries claimed things that were not true on the console (e.g. "old `/dev_hdd0/plugins/rtwifi.sprx` deleted" – it is still there, 59456 bytes, not referenced by `boot_plugins.txt`). | Verify claims about the console by reading it (FTP list, sha1), never from memory or a summary. |
| The user asked to change 5 s → 10 s, then back to 5 s; the CHANGELOG/release text was edited for the wrong version on the way. | A changed decision touches every place it was written (code, CHANGELOG, README, release bodies, CLAUDE.md). Grep for the old value. |
| Long answers ("zu lang fasse kurz zusammen"). | German, short, structured. Details only when asked. |

---

## 3. Toolchain, build and repository

- **WSL setup:** needed VirtualMachinePlatform + WSL (dism, admin) and a real restart ("RebootPending" stayed after soft restarts). Then `wsl --install -d Ubuntu --no-launch`.
- **Call WSL from Git Bash with `MSYS_NO_PATHCONV=1`**, otherwise `/mnt/e/...` is mangled. `wsl.exe -d Ubuntu -u root -- bash -c "export PS3DEV=/usr/local/ps3dev; …"`.
- **Windows programs (python, curl) need `E:/` paths**, not `/e/`. Inside heredoc Python, `/tmp` is not `C:/tmp`. Use the session scratchpad or `$CLAUDE_JOB_DIR/tmp`, never `/tmp` (a `> /tmp_rb.sh` once created a stray file in the Git install folder that I could not delete).
- **No `python3` in Git Bash:** use `python` (Windows Python 3.8). WSL has python3.
- **CRLF:** a Python edit wrote CRLF into `build_sniffer.sh` → bash failed. Write with `newline='\n'`; fix with `sed -i 's/\r$//'`.
- **`build_plugin.sh` run outside WSL silently did not rebuild the plugin.** Always via `wsl.exe … bash /mnt/e/PS3-Wifi/tools/build_plugin.sh`, and check the sprx timestamp/size.
- **Stale make:** after edits make sometimes did not rebuild; `rm -f mod.elf rtlmod.elf` before building when in doubt.
- **ppu-gcc 13.2 ICE** "in rs6000_savres_routine_name" with `-Os` → do not use `-Os`.
- **Module memory limit (< 0x1FF00) was hit again and again:** async TX, refactor, Realtek port, boot trace, diagnosis build. Things that cost memory: static buffers (txr/bss/cap are allocated at runtime for that reason), `PLOG_N`, `MOD_NLOG`, `sta.c txb`. Current (v2.2.3): rtmod 0x1f1b0 (headroom 0xd50, after stubbing RF3053/RT3352 code), rtlmod 0x1eafc. **Any new feature in rtmod needs memory to be found first.**
- **Driver code limit:** code must end before ctx at 0x1600 (ids 0x1800, syms 0x1E00, `RT_BIN_SIZE` 0x2000). It overflowed twice (0x1220 > 0x1000, 0x1620 > 0x1600).
- **Plugin sprx grew to 64 KB** from an initialised struct in `.data` → keep big structs uninitialised (`.bss`).
- **sprx builds are not reproducible:** a rebuild differs by ~16 KB from the released sprx. Deploy the sprx from the release ZIP when restoring the released state; compare modules and driver by sha1 (they are reproducible: `make` must give byte-identical `rtmod.bin`/`rtlmod.bin` from the tagged source).
- **PKG staging folder kept old driver files** (PKG 449 KB instead of 186 KB). `build_sniffer.sh` now cleans `app/build/pkg` and `*.pkg` first; check the PKG size.
- **A local file named `dis.py` shadowed stdlib `dis`** and broke capstone → `lv2dis.py`. Never name scripts after stdlib modules.
- **Payload r2 checks** gave false positives from traceback tables → `-mtraceback=no`.
- **ELFv1 function addresses** are OPDs (code, TOC). Taking a function's address in position-independent payload code gives the OPD via TOC – stub addresses come from asm.
- **A hook compresses large Bash/Read output** (caveman); recover with `caveman_retrieve` on the handle. Do not draw conclusions from an elided output.
- **The Write tool refuses files not read first** in the session.
- **git history rebuild:** the first attempt put everything into one commit. Use `git checkout --orphan` + `git rm -r -q -f --cached .`.
- **Pushing:** credentials come from Git Credential Manager (`git credential-manager github login` was done by the user). Never print tokens. Force pushes only with the user's explicit yes, always `--force-with-lease=<branch>:<expected sha>`.
- **Commit trailer:** `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>` (user decided after going back and forth; like their other repos).
- **Repo language English, term "dongle"** (not "stick"). Repo name `MrPrinceYL/PS3-WiFi-Dongle` (renamed from PS3-Wifi).
- **Never commit:** `re/`, `ghidra/`, `build/`, `ext/`, `fw/`, `*.bin`, captures, `eurus_log.bin`. Release ZIPs contain the linux-firmware blobs **with** their licence texts (`fw/licences/`, local).

---

## 4. Cobra / LV2 kernel

- `sc8 0x6CE1` (RUN_PAYLOAD_DYNAMIC) returns **1** on success, not 0. Free with `0x6CE3`.
- Payload ≤ 8 KB (section 1.2). PS3MAPI peek freezes; syscalls 6/7 work.
- **Syscall 6 reads aligned big-endian u64s.** `sc_num` is the upper half of its u64; reading the low half made `rt_wait` see 0 and log "driver removed" right after the load (first console test 2026-12-21, fixed with peek32, `31d8030`). Every field read through syscall 6 must be checked for its position inside the u64.
- **webMAN `/peek.lv2` only works in the lower LV2 range;** `0x8000000300…` (net alloc / DMA region) is reachable only via the driver's `MB_PEEK`. `wm_peek` needs 16-byte aligned reads.
- **Kernel symbol table:** OPDs can alias (several descriptors for one function: take the last one with the common TOC 0x34FBB0). usbd OPDs are consecutive (stride 0x18) with identical prologues → patterns must be long (window up to 48 words) to be unique. `gen_syms.py` checks uniqueness and the 4.84 address; `sym_verify` checks the running kernel. Only 4.84 CEX is verified.
- **Syscall slot for the event syscall:** first free slot in 880–889, free means "equals the ENOSYS OPD 0x33EBF0".
- **Hooks:** save the original instructions at runtime and check them (masked) before patching; restore on stop. Code patches need cache flush.
- **Thread stack/priority:** `ppu_thread_create` with priority -0x1D8, stack 0x8000 works.
- Mailbox arguments are u32: 64-bit values are split hi/lo.

---

## 5. usbd (USB host driver)

- **LDD probe** must return 0, write the interface descriptor pointer to `*out` **and** call `SET_CONFIGURATION` (0x33CB50 / code 0x256EC8) itself; otherwise attach is never called (device stays at cfg -1).
- **Several pending bulk-IN transfers starve bulk-OUT:** usbd processes a device's transfers in order; writes wait behind reads that only complete when a frame arrives. Only **one** read transfer is ever pending. An RX ring was tried and reverted (download stalled with 4 queued reads).
- **`ClosePipe` cancels only the active transfer,** not the queued ones → module exit returned -16, the block leaked (two modules leaked once; only a reboot frees them).
- **On disconnect usbd (0x257248) aborts the endpoints, frees all ioreqs without calling their callbacks (0x256008) and frees the pipes (0x252F5C) before it calls the LDD detach.** So after a pull: no callback will ever come, and the pipe numbers are already reused by the next device. `mod_exit` forgets transfers and pipe numbers when its dongle is gone and must **not** call ClosePipe on them (it could close another device's pipe). Before this fix every pull leaked the module block and the handback never ran.
- usbd offers a device to an LDD only once. A second dongle plugged in while one is attached is refused by `rt_probe` and will not be offered again when the first is pulled (open goal #1 – needs a design that keeps the second device, not a retry loop).
- Port 2 with the Mayflash adapter in port 1 was once never offered to the LDD (probe 2, attach 0); not reproducible later (ports 1/2, hub, Mayflash all tested 2026-12-21). Cause below our driver, unknown. If it comes back: read usbd's device table first (`*(0x474C10)+0x90`).
- Bulk buffers need DMA-capable memory (net alloc 0x320968 `(0,size,0)`, region 0x8000000300000000, mapped to IO 0xD0000000).

---

## 6. Dongle chips

### RT5370 (rtmod.bin)
- Firmware: the 4096-byte part of `rt2870.bin` at offset 4096 ("RT3070+" part), staged in the mailbox.
- **The router rejects the dongle's own EEPROM MAC** for the PS3 link → the module uses the stack's MAC (`netdev+0x3A`, set at boot) and re-joins when the stack sends with another one.
- HW decryption works only after the BSSID registers (0x1010/0x1014) are set.
- RX format RXINFO 4 + RXWI 16 + frame (+L2PAD) + RXD 4; TX format TXINFO + TXWI (4 words) + frame + pad + 4 end bytes.
- RSSI was first mapped wrongly (quality 100 for everything); the scan body was cut at 400 bytes and lost the RSN IE ("rsn False"). RSSI is dBm everywhere; quality = 2·(dBm+100).
- ~~The RT5370's radio link is weak at the console's position~~ – wrong: the TX give-up of 5–20 % came from the retry limit in the wrong register (section 11b).
- Speeds measured: async TX with 8 bulk OUT transfers raised upload from ~0.13 to ~0.87 MB/s (early) – later runs 0.4 MB/s down / 1.6 MB/s up. Values vary strongly with radio conditions; always measure the baseline in the same session before judging a change.

### RTL8192CU (rtlmod.bin)
- Built from Linux rtl8xxxu (`tools/extract_rtl8xxxu.py`); firmware TMSC/B embedded via `fw.S` (A-cut dropped for space).
- rtl8xxxu checks register-write return values against the byte count → returning 0 made MAC init fail ("Failed to initialize MAC", boot=-11 at step 4). Writes return the byte count (`e4550c0`).
- The user's RTL8192CU is physically faulty (overheats): after the LDO write in `init_phy_bb` or at runtime it stops answering control transfers (result 0x20, then timeouts). **Ignore it for tests; README lists both dongles as tested without mentioning the defect** (user's wish).
- An extra control pipe in the module was tried for recovery and reverted (it accompanied the power-off hangs).

---

## 7. WPA2 / 802.11 station (sta.c)

- Send EAPOL 4/4 **before** installing the keys, then wait 20 ms.
- The CCMP PN must increase within one PTK, otherwise the AP drops frames as replays.
- Pairwise key on WCID 33, group key as shared key BSS 0.
- The passphrase is read only locally (`tools/wlankey.py`) from the private capture; never printed, never written to a file in the repo.
- Group rekey works (counter `rekeys`).

---

## 8. PS3 network stack glue (net.c)

- **Internal module and dongle share the stack's MAC.** The internal module must be taken off the AP (0x1037 at start) and its events blocked (0xB7E30 → blr), otherwise it disturbs the link. (Measured: it never transmits with our MAC while the dongle runs.)
- **ARP, DNS and inbound replies went to the gelic (cable) path** and were lost without cable (XMB error 80710102 = DNS). Redirect hook at 0xA4C5C, only when the cable link is down (section 1.4).
- **Packets on the cable path need software checksums:** packet flag 2 = IPv4 header, 8 = TCP, 4 = UDP (first only 0xC was handled).
- **XMB error 8013013D ("connection expired"):**
  - After switching the driver off/on: the new module sent "link lost" while the stack believed it was connected. Fixed: the stopping module stores the joined network in `mbox->link`, the next module rejoins silently (`b53e903`).
  - At boot, right after "active": measured with a boot timeline (2026-12-21): netctl reports a failed link at module start without any event from us and rejoins through the dongle ~10 s later. Not shown when booting with the driver off. Deferring our "link lost" kick changed nothing. Most likely the internal module's reaction to our 0x1037 while netctl was still joining through it. **Accepted by the user** (their internal module is broken); do not spend time on it again without new evidence.
  - After a pull + handback on this console: expected, the internal module cannot connect (section 12).
- **"Unknown USB device" notice at boot (2026-12-23):** the plugin waited 15 s before loading the driver (no measured reason, only "let the XMB start"), so nothing claimed a dongle plugged in at boot. Driver now loaded at plugin start: console-tested, the notice is gone and the link comes up.
- **Boot-time 8013013D, second attempt (2026-12-23, user asked to fix it):** the error comes from our takeover of a join that netctl had started through the internal module. With the driver at plugin start, the module now starts at once too, so the first join already goes through the dongle. Console-tested: no error, internet works.
- **Notification lost at boot (2026-12-23):** with the module up at once, "active" was logged (running mode XMB) but never shown: `vshmain_get_running_mode()` says XMB long before the XMB can show anything. `notify()` now also waits for `paf_view_find("explore_plugin")` (as webMAN does), bounded at 90 s.
- Events to netctl are little-endian (u32 LE: tag @0, code @4, len @0xC); tag 0x80 for Wi-Fi events. First written big-endian by mistake.
- The XMB sends commands not seen in the capture. **An echo is only right where nobody reads the reply** – check the consumer first (decrypted `vsh.elf`: RPCS3 `rpcs3.exe --headless --decrypt <file>` on its `dev_flash/vsh/module/vsh.self`; `libnet.sprx` likewise):
  - `0x103D` (vsh 0x32A770, 11 bytes): the XMB reads payload byte 10 = −dBm and maps it (≤ 50 → 100 %, ≥ 90 → 1 %, else (90 − x)·100/40). The echo gave 0 → "Signalstärke 100 %" always. Now answered from `mod_sta.rssi`, which `sta_recv_eth` updates (smoothed) from every data frame of the AP. Console-tested 2026-12-23: 67 % at −63 dBm.
  - `0x103F` (webMAN `cpursx.ps3` "MAC Addr", 7 bytes): payload byte 1–6 = MAC. The echo gave 00:00:00:00:00:00. Now answered with the stack MAC. Console-tested 2026-12-23.
  - `0x01ED` (vsh, before connecting): a setter, the reply is not read – echo is right.
  - `0x1161/63/65/67/6D` (jupiter in LV2, 0xB5424/0xB655C/0xB65F4): multicast filter (hash mask set/clear/read, address list, flags). The dongle receives all multicast anyway – echo is harmless.
- The bottom-right overlay "Connected From / HostName / IP Address" comes from Rebug's debug `xmb_plugin.sprx` (the retail one is `xmb_plugin.sprx.cex` next to it). Decrypted 2026-12-23: it opens its own UDP socket (syscall 713) and asks `ioctl SIOCGIFADDR` (0xC0206921, also netmask/broadcast/hw address) for the fixed name **`eth0`** = the cable. The XMB keeps Wi-Fi on **`eth1`** (vsh: `eth1` next to `SceNetApCtl`, 802.1X; `eth2` = debug LAN `Network.eth2`). So on Wi-Fi it shows 0.0.0.0 on every PS3, also with a working internal module – not a driver bug. "Connected From" is the Target Manager host (none connected). Gone with Rebug Toolbox's retail XMB; our driver cannot and should not change it.
- `net_start` sets `run = 1` before creating the thread (race with `net_stop`).
- The webMAN "Fehler!" popup at boot came from a stale `last_game.txt` entry of the app.

---

## 9. Driver, loader, plugin, app

- **Plugin is the owner of the driver** since v2.1.0: folder `/dev_hdd0/plugins/rtwifi/` (sprx, rtdrv.bin, rtmod.bin, rtlmod.bin, rt2870.bin). The app is only an optional on/off switch. In v2.0.0 the driver files lived in the app's USRDIR, so deleting the app broke the driver, and the install notes did not mention the app – the user called that "blöd gelöst". Standard PS3 plugin layout = everything in the plugin's own folder.
- **Polling was rejected** ("jede sekunde zu prüfen ob ein dongle an oder abgesteckt wurde ist ja ne sehr dumme herangehensweise"). The plugin blocks in the event syscall on a kernel semaphore; modules are self-describing (`HW_META` → `.modmeta`); adding a chip = adding a module file.
- **Guard file** `/dev_hdd0/tmp/rtwifi_boot.txt` around symbol resolution, driver load and every module start; present at the next boot → driver switched off (`enabled=0`) instead of loading again.
- **App boot window:** the app did nothing in the first 150 s after boot (it ignored the running plugin) → fixed. `pause_ms(250)` looped forever from a u32 underflow → fixed.
- **App popups through webMAN localhost are not shown** → notifications come from the plugin once the XMB has been in front for 4 s.
- Notification texts must not name one dongle model in docs/release notes ("USB Wi-Fi: <your dongle> active").
- **Handback (v2.2.1):** pulled dongle → "dongle removed" → after 5 s (`RT_HANDBACK_MS`, user kept 5 s after trying 10 s) `rt_handback()` clears `mbox->link` and sends DEAUTH + BEACON_LOST through MB_CALL(`SYM_WL_EVENT`) so netctl joins through the internal module. Switching off with the app hands back at once.
- **Multiple modules in RAM:** the driver keeps a stopped module in `mod_stale` until the loader frees it; check "block freed and reused" in the log after a swap or pull.
- `ctx` field offsets are used by Python tools (`rtctl.py` mbox at ctx+0xB0, `console_test.py`); a helper once used a wrong offset (200 instead of 216). After any `struct rt_ctx` change, update every tool that peeks it.
- `boot_plugins.txt` on the console now also contains the user's `ds45pad` plugin after our line (added by the user on 2026-12-22). Never rewrite that file wholesale; edit only our line, keep a backup (`build/boot_plugins.orig.txt`).

---

## 10. webMAN / FTP from the PC

- `webMAN /install.ps3/…` hangs often (probably an "overwrite?" prompt on the TV for the same version). Fallback: ask the user to install via Package Manager.
- `webMAN /play.ps3/<path>` only mounts; a second `/play.ps3` starts it. webMAN autostart settings did not start the app at boot.
- **webMAN stalls for up to a minute after many fast requests** (inject loops, peek loops) and drops connections while the PS3 re-joins Wi-Fi. Tools must retry (`rtctl.py` does) and long reads must tolerate a reconnect.
- **FTP reads can come back empty or truncated** when several run back to back (sha1 of an empty file = `da39a3ee…`). Never conclude "file differs" from one FTP read: compare **size and sha1**, retry.
- Delete the stale `/dev_hdd0/tmp/rtprobe.state` after a reboot when tools complain.
- When the console uses the dongle, all PC tools run over Wi-Fi: a test that stops the dongle cuts the tool's own connection (plan the read-back for after the rejoin).
  **Broken again on 2026-12-23:** I sent MOD_NET stop (1) and start (2) as two mailbox commands. After the stop the link was gone, the start never arrived, the PS3 had no network and the user had to re-plug the dongle. Anything that stops the link must be **one** command that restarts inside the kernel (as the diagnosis op 8 did).
- Chip registers can be read and written live through the driver's control pipe (`MB_CTRL`, `rtctl.Drv.rd/wr`) while the module runs. Do not read `TX_STA_CNT0/1` that way (clear-on-read, the module sums them); `RX_STA_CNT0/1/2` (CRC/PHY, false CCA/PLCP, duplicates/RX FIFO overflow) are free to read.

---

## 11. Releases, docs, GitHub

- Release assets must be the **byte-identical files that were console-tested** (sha1 check). v2.2.1/v2.2.2: ZIP (plugin folder + licences + `rtwifi_enabled.txt`) + optional app PKG (v2.2.2 ships the v2.2.1 PKG: app unchanged, and a rebuilt PKG is not byte-identical).
- Release bodies are written once from the CHANGELOG; when the CHANGELOG changes later, the release body must be edited too (v2.0.0 kept an outdated "known issues" line for a while).
- README status table needs a header row (it once rendered with an empty first row). The CAUTION box names both tested dongles.
- The GitHub "pinned" card shows the repo description – set it when creating/renaming.
- The user's profile README (MrPrinceYL/MrPrinceYL) lists the project; update its links on renames.

---

## 11b. Link stability (2026-12-23): **cause found – retry limit written to the wrong register**

- **Root cause:** `hw_radio_on` wrote "10 retries" to **0x1344** (that is `TX_RTS_CFG`); `TX_RTY_CFG` is **0x134C**. Since 2026-12-20 (`1f2629d`) the chip ran with Linux's init value: **2 retries** (live: 0x47d00202). Every short radio dip lost frames, TCP collapsed: FTP downloads (PS3 → PC) stalled at 1–4 MB, 17 KB/s, TX give-up 5–23 %. Fixed (0x134C, live 0x47d00a0a): 16 MB downloads OK twice at 0.69/0.85 MB/s, upload 1.17 MB/s, **0 of 29 093 frames given up**.
- **Lesson:** a register write by literal address was never read back. Every register write by hand gets the name from `rt2800.h` checked, and is read back on the console once. Everything below was measured with the bug present: the "weak radio link" explanations (section 6, Bluetooth) were wrong conclusions from it.
- **Test that shows it in one run:** 16 MB file via FTP, download from the PS3 (`curl --speed-limit 1000 --speed-time 60`), sha1 check. Much better than 40-s counter windows.

### History of the search (before the cause was found)

- Symptom: FTP and other large transfers break off. Measured with the module running: 3–20 % of TX frames given up after all retries (single 40-s windows vary by a factor of 2–5), ping loss 11–50 % at 1400 B, RX CRC errors 30–500/s, false CCA 7–107/s. **RX FIFO overflow 0, duplicates 0: our USB RX path loses nothing.** Not module age (a fresh module shows the same).
- **Bluetooth was suspected and ruled out:** one A-B-A run with the DualSense off/on looked like a match, but a fix that keeps the PS3's Bluetooth off the Wi-Fi channel (AFH host channel classification, HCI 0x0C3F through the PS3 stack, command accepted) changed nothing (15.1/15.7/3.9 % vs. 3–20 % before). Reverted; the user decided it is not Bluetooth. Lesson: one A-B-A run with windows this noisy proves nothing – collect several runs before building a fix.
- Reusable facts from that work (LV2 4.84): the Bluetooth stack (0x104000–0x119800) has no thread of its own; every entry takes one lock (`0x10D3C4(timeout)`, 0 = locked, timeout 0 = try; `0x10D38C` unlocks); HCI commands go through `hci_cmd(opcode, fmt, ...)` 0x10D0DC (fmt '1'–'4' int as N bytes LE, '5'–'8' u64 as N bytes LE, 'P' 16-byte PIN).
- Module memory: the `.got` is aligned to 256 bytes, so the module grows in 256-byte steps once `.opd` crosses a boundary (v2.2.1: rtmod 0x1FBB0).
- The router's channel changes (auto channel): it was on 11, after the reboot of 2026-12-23 on 1. Never assume the channel.
- Tried and not adopted: fallback floor at 24 Mbit/s (`LG_FBK_CFG0` 0xedcca988) – no measurable difference.
- **2026-12-23, Linux link work (`rt5370_link`, in test):** our module never ran rt2x00link's periodic work. Added: `rt2800_link_tuner` logic (BBP66 = default VGC + 0x10 above -80 dBm; it stayed at the init value 0x38), `rt2800_vco_calibration` every 10 s, `lna_gain` from the EEPROM before `config_channel` (it was 0, also used for BBP 62–64 in `rf55xx`). To fit the memory, `rt2800_config_channel_rf3053` and `rt2800_init_rfcsr_3352` (other chips, unreachable) are stubbed in the shim: rtmod 0x1F1B0. 40-s windows with ping load, same session: CRC 231 → 58/s, TX give-up 5.2 → 7.0 %, ping loss 5 → 11 % – RX cleaner, TX unchanged within the noise.
- **EDCA defaults tried and reverted (2026-12-23):** the queue registers stay at reset values (EDCA_AC0_CFG 0x00073200 = AIFSN 2, CWmin 7, CWmax 127; WMM_* 0), mac80211 would set AIFS 2 / CWmin 15 / CWmax 1023 (`rt2800_conf_tx`). With those: TX give-up 22.8 %, ping loss 33 %, and for the first time **RX FIFO overflow (831)**. Likely the shared packet buffer: a longer backoff keeps our up to 8 queued bulk-OUT frames in the chip, leaving no room for RX. Do not set them again without reducing the frames queued in the chip first.
- **PACKETID 0 tried and reverted (2026-12-23):** `TX_STA_FIFO` (0x1718) reads valid all the time (0x0000ff23): every frame asks for a status report (PACKETID 1) and nobody reads the FIFO. Linux sets PACKETID too and reads the FIFO. With PACKETID 0: TX give-up 17.9 %, ping loss 25 % (tuner build: 7.0 % / 11 %). Not adopted.
- **Measurement lesson (again):** 40-s windows of TX give-up spread 5–23 % with no code change in between; RX CRC fell consistently (231 → 58 → 6.5/s). Judge TX changes only with several runs per build, or with a long transfer.

### Speed attempts after v2.2.3 (2026-12-23, all reverted; same-day v2.2.3 reference: up 1.25 MB/s, down 0.57 MB/s, 16 MB FTP)
| Change | Up | Down | Result |
|---|---|---|---|
| RX wait ends when a TX frame is queued (`os_rx_break`) | 0.91 | 0.34–0.38 | worse |
| RX bulk aggregation (`USB_DMA_CFG` AGG_EN, several entries per read) | 0.98 | 0.46–0.53 | worse |
| AARF start rate (TXWI MCS from the 0.5-s counters) | 1.33 | 0.20–0.24 | fell to 6 Mbit/s, much worse |
- **`timer_usleep(100)` really takes 107 µs** (measured with the timebase, 292 714 calls): the wait loops are not the brake.
- **TX retries do not depend on the rate:** at 6 Mbit/s still 0.68 retries per frame (54 Mbit/s: 2.2). Missed ACKs come from something else than SNR (collisions with the AP's frames, ACK timing). Rate control on the retry counter therefore always runs down to 6 Mbit/s: do not build it on that signal.
- The radio varies a lot between runs (retries per frame 1.5–2.7 with the same build): compare builds only against a reference run of the same day.
- **802.11n stage A (HT + WMM join, QoS data with own sequence numbers, TXWI HT mixed MCS 7, L2PAD after the 26-byte header):** joins as 11n, WPA2 and internet fine; up 0.54, down 0.31–0.34 MB/s, 3.3 retries per frame. Parked (`git stash` "stageA"), not adopted. A-MPDU (stage B) not built.
- **Antennas were never configured:** our module never called `rt2800_config_ant` (rt2x00lib does at start). BBP1 read live 0x50 = TX_ANTENNA 2 (two TX paths) on the one-path RT5370; with the call it is 0x40 (TX_ANTENNA 0, as Linux). Kept as a Linux-conformity fix, but **no measurable gain**: up 0.67, down 0.52–0.57 MB/s, 2.7 retries per frame.
- **Conclusion so far:** 2–3 retries per frame at every rate (6–72 Mbit/s), legacy or HT, either BBP1 setting. Without a reference (same dongle under Linux at the same spot) driver vs. radio environment cannot be decided; the next cheap check is the dongle's position (USB extension, away from the console body).

## 12. The internal Wi-Fi module of this console (measured 2026-12-21)

- Method: a diagnosis build of rtmod (listen-only on the AP's channel, foreign address, transmits nothing) while netctl connected through the internal module; frames to/from the PS3 recorded with time and level. The tool was **not** kept in the repo (user's decision: analysis only).
- Result: the internal module sends formally correct open-system authentication requests to the right BSSID on the right channel (1 Mbit/s, one per second, 7 retries each). **The router never answers or ACKs them** (2 runs, ~160 frames each). The dongle authenticates from the same spot with the same MAC at the same rate without problems. Level of the internal module at the dongle (a few cm away) is lower than the router's (several metres away).
- Conclusion: **hardware defect in the module's transmit path** (PA, antenna/connector or calibration data). Not software, not router settings, not channel/rate/MAC. The XMB message about the "key exchange" is misleading: authentication never succeeds. The module does receive (its scans find the router).
- Consequences: the boot-time 8013013D and the error after a handback are expected on this console. They say nothing about consoles with a working internal module.
- Pitfall seen during the measurement: the old Eurus capture said channel 6, the router is now on channel 11 – always take the channel from a fresh scan, never from an old log.

---

## 13. Known-good baseline (v2.2.3, verified on the console 2026-12-23)

Console `/dev_hdd0/plugins/rtwifi/` (size, sha1 prefix) = release ZIP `build/release/v2.2.3/`:

| File | Size | sha1 |
|---|---|---|
| rtwifi.sprx | 63016 | f7af6123846c |
| rtdrv.bin | 8192 | 677d9ece28d9 |
| rtmod.bin | 122180 | ad9ae65bef75 |
| rtlmod.bin | 120212 | ad9496dc2418 |
| rt2870.bin | 8192 | 83f6e2ce95b1 |

- Source: tag `v2.2.3`. Rollback: v2.2.2 ZIP (`build/release/v2.2.2/`). rtlmod only gained an empty `hw_link` (not console-tested: the user's RTL8192CU is faulty). `make` in `src/rt5370/mod` reproduces rtmod/rtlmod byte for byte.
- `boot_plugins.txt`: `/dev_hdd0/plugins/webftp_server.sprx`, `/dev_hdd0/plugins/rtwifi/rtwifi.sprx`, then the user's `/dev_hdd0/plugins/ds45pad/ds45pad_vsh.sprx`. `rtwifi_enabled.txt` = `1`. App EURUSNIF0 02.21 installed. The old v2.0.0 sprx is deleted.
- Expected plugin log at boot (`/dev_hdd0/tmp/rtwifi_plugin.txt`): symbols from cache/4.84 table, `driver load 0x0`, event syscall 0x370 (880), `mod: alloc …`, `mod: init 0x0`, `mod: start 0x0`, `USB Wi-Fi: Ralink RT5370 active`.
- Expected `tools/eurus.py status`: `run=1 boot=0 step=6 hooked=1`, `conn_ret 0`, "air TX" give-up a few %.
- Expected behaviour: no "unknown USB device", no 8013013D at boot, "active" once the XMB is up; signal strength in the status list ~60–70 %; ping 4–5 ms without loss; pull → "dongle removed" → handback after 5 s; replug → "active"; XMB power-off clean.

---

## 14. Checklist before every change

1. Read this file and CLAUDE.md "Current state".
2. `git status` clean? Which commit/tag does the console run (sha1 table above, re-read over FTP with size check)?
3. What exactly did the user ask? Analysis only, change, commit, release?
4. Evidence for the cause written down (log, counter, Ghidra, capture)?
5. Smallest change at the layer that owns the behaviour; no feature removal to hide a bug.
6. Build: sizes within limits (module < 0x1FF00, driver code < 0x1600, payload ≤ 8 KB); unchanged parts byte-identical.
7. Boot-time or shutdown-relevant? → guard file, manual test without reboot, shutdown path proven, user restarts by hand.
8. Plan the console test: what is measured, expected result, what each outcome means, how to get back (rollback files, one physical action at most).
9. After the test: restore the known-good files if the change is not adopted; verify by sha1.
10. Update CLAUDE.md / this file; commit and push only when asked.
