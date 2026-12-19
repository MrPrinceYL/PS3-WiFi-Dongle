/* 802.11 station (WPA2-PSK, CCMP) on top of the RT5370 core. */
#ifndef RT5370_STA_H
#define RT5370_STA_H
enum {
	STA_ERR_PROBE = -1001, STA_ERR_CIPHER = -1002, STA_ERR_AUTH = -1003, STA_ERR_ASSOC = -1004,
	STA_ERR_MSG1 = -1005, STA_ERR_MSG3 = -1006, STA_ERR_MIC = -1007, STA_ERR_KEYDATA = -1008,
};
struct rt5370_sta {
	u8 me[6], bssid[6];
	u8 ssid[32];
	u8 ssid_len, channel, gtk_id, connected;
	u16 aid, status;      /* last 802.11 status code from the AP */
	s8 rssi;
	u8 pmk[32], ptk[48], gtk[32];
	u8 rsn_ie[22];
	u64 pn;               /* next CCMP packet number for our unicast frames */
	u64 replay;           /* last EAPOL replay counter seen */
	u32 rx_frames, rx_eth, tx_eth, rekeys;
	u32 rx_ucast;         /* data frames from the AP addressed to us */
	u32 rx_undec;         /* protected data for us the hardware did not decrypt */
	u32 rx_mcast_ok;      /* group frames handed on */
	u32 deauth;           /* last deauth/disassoc from the AP: subtype << 16 | reason */
};
/* since load, not reset by a join: frames sent from our own MAC by another radio (the PS3's
 * internal WLAN module has the same address), last such frame control, last deauth */
extern unsigned int rt5370_sta_rx_self, rt5370_sta_self_fc, rt5370_sta_last_deauth;
/* Joins ssid on channel with the passphrase; 0 or STA_ERR_* (or a transfer error).
 * A MAC preset in s->me (non-zero) is used as our address, otherwise the EEPROM MAC. */
int rt5370_sta_connect(struct rt2x00_dev *d, struct rt5370_sta *s, const u8 *ssid, unsigned int ssid_len,
                       unsigned int channel, const char *pass);
/* Sends an Ethernet frame (dst 6, src 6, type 2, payload) through the AP. */
int rt5370_sta_send_eth(struct rt2x00_dev *d, struct rt5370_sta *s, const u8 *eth, unsigned int len);
/* Waits up to ms for the next Ethernet frame for us (handles group rekeying on the way).
 * Returns its length (copied to out, max maxlen) or <0. */
int rt5370_sta_recv_eth(struct rt2x00_dev *d, struct rt5370_sta *s, u8 *out, unsigned int maxlen,
                        unsigned int ms);
/* Sends a deauthentication to the AP and forgets the link (keys stay until the next connect). */
void rt5370_sta_disconnect(struct rt2x00_dev *d, struct rt5370_sta *s);

#define RT5370_BSS_BODY 400   /* beacon body kept per BSS: TSF, interval, capability, IEs */
struct rt5370_bss {
	u8 bssid[6];
	s8 rssi;
	u8 channel;
	u16 blen;
	u8 body[RT5370_BSS_BODY];
};
/* Active scan: per channel (switched only if hop) a probe request for ssid (wildcard if
 * ssid_len is 0) from me, then dwell_ms collecting beacons and probe responses.
 * Returns the number of distinct BSS stored in out (max entries). */
unsigned int rt5370_scan(struct rt2x00_dev *d, const u8 *me, const u8 *ssid, unsigned int ssid_len,
                         const u8 *chans, unsigned int nch, unsigned int dwell_ms, int hop,
                         struct rt5370_bss *out, unsigned int max);
#endif
