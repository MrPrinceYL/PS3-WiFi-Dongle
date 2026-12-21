# EURUS Sniffer – capture tool (step 1 of the driver) and loader app

Records every Wi-Fi command the XMB/netctl sends to the internal module through syscall 726 (`sys_net_eurus_post_command`): command code, request, reply, return value. This produced the command list the RT5370 replacement driver has to answer. The same app (EURUSNIF0) later became the loader and on/off switch for the driver (mode `rt`).

**LV2 4.84 CEX with Cobra/Mamba 8.01 or later only.** Runs in RAM only and changes no files in flash. A reboot removes it completely.

## Build
```
make -C payload            # payload.bin + check: no TOC access, code < 0x1000
cp payload/payload.bin app/pkgfiles/USRDIR/
make -C app pkg            # PS3_USB_WiFi_Driver.pkg
```
`../../tools/build_sniffer.sh` does everything in WSL.

## Usage (sniffer mode)
1. Install `PS3_USB_WiFi_Driver.pkg` via *Package Manager → Install Package Files*.
2. Start the app → **1 beep** = capture running (returns to the XMB).
3. *Settings → Network Settings → Internet Connection → Custom → Wireless → Scan*, choose your network, enter the WPA key, run the connection test. Failures are expected, that is the broken module.
4. Start the app again → **2 beeps** = log saved, hook removed.
5. Fetch `/dev_hdd0/tmp/eurus_log.bin` and `/dev_hdd0/tmp/eurus_sniffer.txt` via FTP (webMAN). The log contains your Wi-Fi key in plain text: keep it private.

**3 beeps** = error, reason in `/dev_hdd0/tmp/eurus_sniffer.txt`. The system stays unchanged.

Analysis: `python tools/eurus_log.py <path>/eurus_log.bin`

## How it works
- `payload/start.S`, `payload.c`: position-independent kernel code. It replaces entry 726 of the syscall table (`0x363BE0 + 726*8`) with its own function descriptor, calls the original and copies request and reply buffers (max. 0x600 bytes each) into a ring of 48 entries.
- The hook is only installed if the entry still holds exactly the original value `0x320DA0` (protection against the wrong firmware).
- `app/source/main.c`: loads via syscall 8 / `0x6CE1`, reads via peek, restores the original entry via poke and frees the memory with `0x6CE3`.
