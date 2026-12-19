# Getting a PS3 online through an external USB Wi-Fi dongle – without changing the system software

## Summary
- **Plugging a USB Wi-Fi dongle straight into the PS3 does not work.** GameOS has no driver for it and no publicly known way to add a network interface to the network management, games or PSN. Jailbreak, Cobra and HEN do not change that (reasoning: `docs/01_Feasibility_Study.md`).
- **What works fully:** the dongle goes into a small bridge device (Raspberry Pi or Windows PC), which passes the connection to the PS3's LAN port over a cable. The PS3 uses "wired connection"; the XMB connection test, PSN, games and homebrew run natively, and the broken internal Wi-Fi is bypassed completely. Nothing is installed on the console.
- **Check first:** the symptom "abort during key exchange" fits a WPA3/PMF router very well. Maybe the module is not broken at all: `docs/02_Internal_WiFi_Diagnosis.md`.

## Contents
| File | Purpose |
|---|---|
| `bridge/linux/ps3-bridge.sh` | Raspberry Pi/Linux: `check` · `install` · `status` · `uninstall`, persistent, automatic after boot |
| `bridge/windows/PS3-Bridge.ps1` | Windows: `Identify` (VID/PID/chipset/capabilities) · `Enable` · `Status` · `Disable` |
| `docs/01_Feasibility_Study.md` | PS3 network architecture, approaches A–E assessed, decision |
| `docs/02_Internal_WiFi_Diagnosis.md` | router check: is the internal module really broken? |
| `docs/04_Hardware_Compatibility.md` | chipsets and Linux drivers |

## Levels reached (bridge variant)
| Level | Met |
|---|---|
| 1 homebrew apps | yes |
| 2 system software/XMB | yes |
| 3 games/native apps | yes |
| 4 network management incl. connection test/PSN | yes (NAT type 2 because of double NAT) |

## Limitations
- Needs a second device plus a network cable.
- Double NAT gives NAT type 2.
- The Windows variant only works while the PC is running and has a free LAN port.
