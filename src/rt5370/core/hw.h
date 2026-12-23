/* Chip interface: what the station code (sta.c), the network binding (net.c) and the
 * module commands (mod.c) need from a dongle. One backend per module image:
 * hw_rt5370.c (rtmod.bin) and src/rtl8192cu/core/hw_rtl8192cu.c (rtlmod.bin). */
#ifndef WL_HW_H
#define WL_HW_H
#include "os.h"

#define HW_KIND_RT2800 1   /* Ralink RT5370 */
#define HW_KIND_RTL8192C 2 /* Realtek RTL8192CU / RTL8188CUS / RTL8188RU */
extern const unsigned int hw_kind;
/* nonzero: the backend sends HT (802.11n) rates; then the station joins with HT + WMM */
extern const unsigned int hw_has_ht;

/* What the loader needs to know about a module, without loading it: its name, the USB IDs
 * it drives and an optional firmware file it wants in the mailbox (fw) before init
 * ("file" or "file@offset", up to MB_MAXLEN bytes). Kept in the non-loaded section
 * .modmeta; tools/mkmod.py copies it into the image file. One per backend:
 *   HW_META("Name", "fw.bin", 0x148f5370, ...);  */
struct hw_meta { char name[32]; char firmware[32]; unsigned int ids[]; };
#define HW_META(nm, fw, ...) \
	__attribute__((section(".modmeta"), used)) const struct hw_meta hw_meta = {nm, fw, {__VA_ARGS__, 0}}

/* one received 802.11 frame: fr[0..len), payload at fr + hl (header, padding and the
 * CCMP header of a frame the hardware decrypted are inside hl; no FCS, no MIC) */
struct hw_rx {
	const unsigned char *fr;
	unsigned int len, hl;
	unsigned short fc;
	unsigned char dec;   /* protected frame the hardware decrypted */
	signed char rssi;    /* dBm */
};
#define HW_TX_ACK  1   /* unicast: wait for ACK / retry */
#define HW_TX_OFDM 2   /* OFDM 6 Mbit/s instead of CCK 1 Mbit/s */
#define HW_TX_FAST 4   /* data rate chosen by the chip (fastest that works) */
#define HW_TX_CCMP 8   /* encrypt with the pairwise key, packet number pn; frame without CCMP header */
#define HW_TX_SEQ  16  /* the frame carries its own sequence number (QoS data); else the chip numbers it */
/* filter flags: mac80211 FIF_* values */
#define HW_FIF_ALLMULTI (1u << 1)
#define HW_FIF_BCN_PRBRESP_PROMISC (1u << 4)
#define HW_FIF_CONTROL (1u << 5)
#define HW_FIF_OTHER_BSS (1u << 6)

/* bring-up: hw_firmware (RT5370: the 4096-byte part of rt2870.bin; Realtek: built in,
 * arguments unused), hw_probe (chip identification; info = chip, rf, antennas), hw_radio_on */
int hw_firmware(const unsigned char *fw, unsigned int len);
int hw_probe(unsigned int info[3]);
int hw_radio_on(void);
void hw_get_mac(unsigned char *mac);   /* EEPROM / eFuse address */
void hw_set_mac(const unsigned char *mac);
void hw_set_bssid(const unsigned char *bssid);
int hw_set_channel(unsigned int channel);
void hw_set_filter(unsigned int fif);
/* pairwise key (keyidx 0) or group key keyidx 1..3 of the AP bssid, 16 bytes CCMP */
void hw_set_key(int pairwise, unsigned int keyidx, const unsigned char *bssid, const unsigned char *key);
/* HT state of the link (hw_has_ht backends): HW_HT_ON 0 = legacy rates; HW_HT_SGI the AP takes the
 * short guard interval at 20 MHz */
#define HW_HT_ON  1
#define HW_HT_SGI 2
void hw_ht(unsigned int flags);
/* associated with association id aid (0: link gone) */
void hw_assoc(const unsigned char *bssid, unsigned int aid);
int hw_tx(const unsigned char *frame, unsigned int len, unsigned int flags, unsigned long long pn);
/* next frame within ms: 0, or <0 on timeout/error */
int hw_rx(struct hw_rx *f, unsigned int ms);
unsigned int hw_reg_read(unsigned int reg);
void hw_reg_write(unsigned int reg, unsigned int value);
/* periodic link maintenance, every 0.5 s: rssi of the joined AP in dBm, 0 = no link */
void hw_link(int rssi);
/* air TX counters since the last call: acked, retries, given up */
void hw_stats(unsigned int *ok, unsigned int *retry, unsigned int *fail);
#endif
