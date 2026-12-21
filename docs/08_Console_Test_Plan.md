# 08 – Console test plan (first test of the offline work)

Since the last console test (RT5370, 2026-12-20) the following was written offline and is **untested**:

| Change | Commit |
|---|---|
| RTL8192CU module, dongle hot-swap | `c4b8b1d` |
| Event-driven loader, self-describing modules | `bf87c69` |
| Kernel symbols resolved at load time (no fixed 4.84 addresses) | `9e5083b` |
| Event syscall blocks on a kernel semaphore | `d83c615` |
| Smaller TX buffer / packet log, test script | `5dcd7d2` |

Tool: `tools/console_test.py` (one step per call, stops at the first deviation, asks when a hand is needed).

## Safety

- Everything runs in RAM. A restart removes the new driver; files on the HDD stay.
- The console currently runs the old, tested version. Its module has the shutdown hook, so a restart is safe. Still: **restart by hand**, not remotely.
- New boot path: the plugin waits 15 s, then creates the guard file `/dev_hdd0/tmp/rtwifi_boot.txt` before the symbol check, the driver load and every module start. If any of these hangs or crashes, the next boot finds the guard and switches the driver off instead of loading again. No boot loop.
- What remains: a crash in the first 15 s or in the module list scan (reads files only). Very unlikely: the same code path as the tested plugin.
- Rollback: `deploy` backs up the running files on the console (`/dev_hdd0/tmp/rtwifi_backup/`) and on the PC (`build/console_backup/`). The old app is rebuilt from `82a9cf4` as `build/rollback/EURUS_Sniffer_rollback.pkg` (plugin and bins there too). `console_test.py rollback` restores the files.
- When the driver is off or failed, the PS3 has no network with the wireless profile. Reaching it then needs **one** hand action: cable in, network setting "wired". After that `log` and `rollback` work over the cable.

## Sequence

| # | Who | Action | Expected | If not |
|---|---|---|---|---|
| 0 | PC | `python tools/console_test.py pre` | webMAN and FTP answer; shows which files differ from the build | console not reachable: is the old driver on? (XMB notification after boot) |
| 1 | PC | `python tools/console_test.py deploy` | backups made, files uploaded and read back, PKG install started | PKG install hangs: install `build/PS3_USB_WiFi_Driver.pkg` by hand in the Package Manager |
| 2 | Hand | restart the PS3 | – | – |
| 3 | PC | `python tools/console_test.py boot` | log: `syms: syscall table 0x8000000000363be0`, no `searching the kernel`, `driver load 0x0`, `drv: event syscall` 880–889, `mod: init/start 0x0`; symbol cache written; `conn_ret 0` | see "Failures" |
| 4 | Hand + PC | `python tools/console_test.py swap` → pull RT5370, plug in RTL8192CU | log: `mod: freed stopped module`, `mod: start 0x0`; XMB "USB Wi-Fi: Realtek RTL8192CU active"; connection | RTL8192CU did not connect: cable + wired, `log`, then swap back |
| 5 | Hand + PC | `python tools/console_test.py swap` → back to RT5370 | the same with the RT5370 | – |
| 6 | Hand + PC | `python tools/console_test.py toggle` → app twice (off, on) | off: "USB Wi-Fi: off", no network; on: module starts, connection back | – |
| 7 | Hand | restart once more | `boot` again: `syms: from cache, syscall table 0x8000000000363be0` | – |

After step 7: throughput as in CLAUDE.md (PC→PS3 ~1.5–1.8 MB/s, PS3→PC ~0.87 MB/s) should be unchanged.

## Failures

| Symptom | Meaning | Next |
|---|---|---|
| no network after the restart, XMB says "last start failed, switched off" | the guard caught a hang/crash in the first boot | cable + wired, `log` (the last line shows the step), `rollback`, restart |
| XMB "this firmware is not supported" | a symbol check failed on 4.84 (bug in the table or in `sym_verify`) | cable + wired, `log`: the error code -1..-39 names the symbol (`src/rt5370/drv/syms.h`, -100-n = pattern n) |
| XMB "load error" | `driver load` -2 = rtdrv.bin missing, -3 = payload refused (e.g. empty symbol table), -4 = `drv: result` ≠ 0 (-2 mailbox alloc, -3 thread), -5 = no module images | `log` |
| "dongle … could not be started (-N)" | module start failed | `log`: `mod: start` -1/-3/-5 bad image, -2 alloc, -4 flush, -6 `mod: init` ≠ 0 (0x…ffea = -22: module saw no symbols), -7 firmware file; (-8) = no module for this USB ID |
| connects, but no traffic | hooks not installed (masked checks too strict) | `python tools/eurus.py status`: `hooked`, `cable-bound redirect hooked` |
| console hangs | – | hold the power button; the next boot switches the driver off (guard) |

## Not covered by this test

Other firmwares (no console), other dongles than these two, 11n rates (not implemented).
