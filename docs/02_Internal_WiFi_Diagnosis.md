# Is the internal Wi-Fi really broken? (5-minute check, free)

The symptom "network is found, abort during key exchange, then timeout" is the typical sign of an **incompatible router security mode**. A hardware defect usually looks different: the console finds no networks at all, or the signal is extremely weak at short distance.

What the PS3 supports **[DOC]**: 2.4 GHz only, 802.11b/g (no n/ac/ax), WEP, WPA-PSK (TKIP/AES) and WPA2-PSK (AES). **No WPA3, no PMF/802.11w.**

Common causes when the PS3 fails the handshake (mostly newer routers and router firmware updates):

1. **WPA2/WPA3 mixed mode** ("WPA2 + WPA3", "WPA3 transition") or **PMF / "protected management frames" = required** → set **WPA2 (AES/CCMP)** and PMF to "optional" or "off".
   FRITZ!Box: Wi-Fi > Security > "WPA2 (CCMP)" instead of "WPA2 + WPA3".
2. **Channel 12/13** with a US/JP console → fix channel 1, 6 or 11.
3. **802.11n/ax-only mode** on 2.4 GHz (legacy rates disabled) → allow "802.11b/g/n".
4. **Band steering / same name for 2.4 and 5 GHz** → try a separate 2.4 GHz name.
5. **MAC filter**, or the router does not admit new devices.

The quickest test: create a **guest network with WPA2-PSK (AES), 2.4 GHz, channel 6** on the router and connect the PS3 to it. If that works, the module is fine and you need nothing else.

If it still fails while a phone right next to the PS3 shows full signal, the module (or its antenna connection) is very likely broken. Then use a USB dongle with the driver from this project, or the bridge (`03_Installation.md`).
