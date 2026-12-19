# RT5370 as a kernel USB driver: first test successful (2026-12-19)

Code: `src/rt5370/probe` (payload), load mode `rt` in `src/eurus_sniffer/app`. Runs in RAM only; the second app run unregisters the driver again.

## Result on the console
```
probe calls=3 last vid:pid=148f:5370
attach calls=1 dev=5 pipe=17 callbacks=4
reg 1000 (MAC_CSR0) = 0x53900502   -> RT5390 family, rev. 0502 = RT5370
reg 1004 (MAC_SYS_CTRL) = 0x00007003
```
This proves the whole path: LDD registration → probe → attach → control pipe → vendor request (0xC0/0x07 MULTI_READ) → callback.

## usbd kernel API (4.84 CEX, OPD addresses)
| OPD | Function | Signature |
|---|---|---|
| 0x33D918 | RegisterLdd | (ldd*), calls probe/attach for present devices synchronously |
| 0x33D900 | UnregisterLdd | (ldd*) |
| 0x33D8E8 | OpenPipe | (dev_id, ep_desc* \| 0 = control) → pipe |
| 0x33D8D0 | ClosePipe | (pipe) |
| 0x33D8B8 | ScanStaticDescriptor | (dev_id, prev, type) → pointer into the descriptor blob |
| 0x33D8A0 | ControlTransfer | (pipe, setup[8] in host byte order, buf, cb, arg); cb(result, count, arg) |
| 0x33D888 | BulkTransfer | (pipe, buf, len, cb, arg); buffers need a DMA mapping (net alloc `0x320968`) |
| 0x304E88 | timer_usleep | (µs) |

`ldd = {name, &probe, &attach, &detach}` (pointers to OPDs). `probe(dev_id, u64 *iface_out)` must return 0 **and** write the pointer to the interface descriptor to `*iface_out`; otherwise attach is never called.

## Quirk: SET_CONFIGURATION
Without extra work usbd never called attach: the device stayed at `cfg -1` and unclaimed, even after re-plugging. Since probe itself calls the usbd-internal SET_CONFIGURATION (returns 0), attach runs. Suspicion [HYP]: the first SET_CONFIGURATION after enumeration fails on the RT5370 and the second succeeds. The workaround stays in.

## Live diagnosis without rebooting
`tools/wm_peek.py <addr> [len]` reads LV2 memory through webMAN (`/peek.lv2`), e.g. the usbd device table (usbd = *(0x474C10), devices at usbd+0x90).
