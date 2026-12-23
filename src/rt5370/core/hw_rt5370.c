/*
 * Chip backend for the Ralink RT5370 (rtmod.bin): hw.h on top of the RT5370 core
 * (rt5370_core.c). TX: TXINFO + TXWI on bulk-out 1, RX: RXINFO + RXWI + frame + RXD
 * from bulk-in 0x81 (rt2800usb).
 */
#include "linux_shim.h"
#include "rt5370_core.h"
#include "hw.h"
#include "ids_rt5370.h"

const unsigned int hw_kind = HW_KIND_RT2800;
const unsigned int hw_has_ht = 1;
static unsigned int ht_flags;   /* hw_ht */
void hw_ht(unsigned int flags) { ht_flags = flags; }
HW_META("Ralink RT5370", "rt2870.bin@4096", HW_IDS_RT5370);   /* RT3070+ part of rt2870.bin */
static struct rt2x00_dev dev;
static const u8 bcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

/* ---- platform hooks of the RT5370 core ---- */
int rt5370_ctrl(struct rt2x00_dev *d, unsigned int type, unsigned int req, unsigned int value,
                unsigned int index, void *buf, unsigned int len)
{
	(void)d;
	return os_ctrl(type, req, value, index, buf, len);
}

void rt5370_udelay(unsigned int us) { os_udelay(us); }

void rt5370_log(struct rt2x00_dev *d, int level, const char *what, unsigned int a, unsigned int b)
{
	(void)d;
	os_log(level, what, a, b);
}

/* ---- hw.h ---- */
int hw_firmware(const unsigned char *fw, unsigned int len) { return rt5370_load_firmware(&dev, fw, len); }

int hw_probe(unsigned int info[3])
{
	int r = rt5370_probe(&dev);
	info[0] = (u32)dev.chip.rt << 16 | dev.chip.rev;
	info[1] = dev.chip.rf;
	info[2] = (u32)dev.default_ant.rx_chain_num << 8 | dev.default_ant.tx_chain_num;
	return r;
}

int hw_radio_on(void)
{
	int r = rt5370_enable_radio(&dev);
	if (r)
		return r;
	/* Linux leaves retries to mac80211 (hardware limit 2). Here the chip does them all: ten
	 * tries, stepping down from 54 Mbit/s through the fallback table on each one. */
	u32 rty = rt5370_reg_read(&dev, 0x134C);   /* TX_RTY_CFG (0x1344 is TX_RTS_CFG: written by mistake until 2026-12-23) */
	rt5370_reg_write(&dev, 0x134C, (rty & ~0xFFFFu) | 10u << 8 | 10u);   /* LONG_RTY_LIMIT, SHORT_RTY_LIMIT */
	return 0;
}

void hw_get_mac(unsigned char *mac) { rt5370_get_eeprom_mac(&dev, mac); }
void hw_set_mac(const unsigned char *mac) { rt5370_set_mac(&dev, mac); }
void hw_set_bssid(const unsigned char *bssid) { rt5370_set_bssid(&dev, bssid); }
int hw_set_channel(unsigned int channel) { return rt5370_set_channel(&dev, (int)channel); }
void hw_link(int rssi) { rt5370_link(&dev, rssi); }
void hw_set_filter(unsigned int fif) { rt5370_set_filter(&dev, fif); }
void hw_assoc(const unsigned char *bssid, unsigned int aid) { (void)bssid; (void)aid; }
unsigned int hw_reg_read(unsigned int reg) { return rt5370_reg_read(&dev, reg); }
void hw_reg_write(unsigned int reg, unsigned int value) { rt5370_reg_write(&dev, reg, value); }

void hw_set_key(int pairwise, unsigned int keyidx, const unsigned char *bssid, const unsigned char *key)
{
	if (pairwise)
		rt5370_set_key(&dev, 1, RT5370_WCID_AP, 0, bssid, key);
	else
		rt5370_set_key(&dev, 0, 0, keyidx, bcast, key);
}

void hw_stats(unsigned int *ok, unsigned int *retry, unsigned int *fail)
{
	u32 c0 = rt5370_reg_read(&dev, 0x170C);   /* TX_STA_CNT0: beacons << 16 | failed */
	u32 c1 = rt5370_reg_read(&dev, 0x1710);   /* TX_STA_CNT1: retries << 16 | success */
	*fail = c0 & 0xFFFF;
	*ok = c1 & 0xFFFF;
	*retry = c1 >> 16;
}

/* TXINFO + TXWI (4 words) + frame + pad + 4-byte end pad; with CCMP the TXWI carries IV/EIV
 * and the frame goes without CCMP header */
int hw_tx(const unsigned char *frame, unsigned int len, unsigned int flags, unsigned long long pn)
{
	if (len < 10 || len > 2304)
		return -22;
	/* QoS data: 26-byte header, the chip wants the payload 4-aligned (rt2800 REQUIRE_L2PAD): 2 bytes
	 * of padding after the header; the TXWI byte count stays without them */
	unsigned int hl = (frame[0] & 0x8C) == 0x88 && len >= 26 ? 26 : 0, l2pad = hl & 3 ? 4 - (hl & 3) : 0;
	unsigned int pkt = (16 + len + l2pad + 3) & ~3U;     /* TXWI + frame + pad */
	unsigned int total = 4 + pkt + 4;
	if (!(total % 512))
		total += 4;   /* high speed bulk: a full last packet would leave the device waiting */
	if (total > OS_TXBUF)
		return -22;
	u8 *b = os_tx_buf();
	if (!b)
		return -110;
	memset(b, 0, total);
	u32 wcid = 0, iv = 0, eiv = 0;
	if (flags & HW_TX_CCMP) {
		wcid = RT5370_WCID_AP;
		iv = (u32)(pn & 0xFF) | (u32)((pn >> 8) & 0xFF) << 8 | 0x20u << 24;  /* PN0 PN1 rsvd ExtIV|key 0 */
		eiv = (u32)(pn >> 16);
	}
	u32 txinfo = pkt | 1u << 24 /* WIV */ | 2u << 25 /* QSEL EDCA */;
	u32 w0 = 3u << 8 /* TX_OP backoff */;
	if ((flags & HW_TX_FAST) && (ht_flags & HW_HT_ON))
		/* as rt2x00queue for HT data: TX_OP HTTXOP (0), PHYMODE HT mixed, MCS 7 (65 / 72.2 Mbit/s
		 * with short GI), 20 MHz; the chip falls back per retry (HT_FBK_CFG0/1, then legacy) */
		w0 = 2u << 30 | 7u << 16 | ((ht_flags & HW_HT_SGI) ? 1u << 24 : 0);
	else if (flags & HW_TX_FAST)
		w0 |= 1u << 30 | 7u << 16;   /* PHYMODE OFDM, MCS 7 = 54 Mbit/s, fallback per retry (LG_FBK_CFG) */
	else if (flags & HW_TX_OFDM)
		w0 |= 1u << 30;              /* OFDM, MCS 0 = 6 Mbit/s */
	u32 w1 = ((flags & HW_TX_ACK) ? 1u : 0) | ((flags & HW_TX_SEQ) ? 0 : 1u << 1) /* NSEQ: hw sequence */ |
	         (wcid ? wcid : 0xFFu) << 8 | (u32)len << 16 | 1u << 28 /* PACKETID */;
	u32 words[5] = {txinfo, w0, w1, iv, eiv};
	for (int w = 0; w < 5; w++)
		for (int k = 0; k < 4; k++)
			b[4 * w + k] = (u8)(words[w] >> (8 * k)); /* little endian */
	memcpy(b + 20, frame, hl);
	memcpy(b + 20 + hl + l2pad, frame + hl, len - hl);   /* the padding stays 0 (memset) */
	return os_tx_submit(0x01, total);
}

int hw_rx(struct hw_rx *f, unsigned int ms)
{
	int n;
	const u8 *b = os_rx(0x81, ms, &n);
	if (n < 0)
		return n;
	if (n < 24)
		return -5;
	unsigned int plen = b[0] | b[1] << 8, mpdu = (b[6] | b[7] << 8) & 0xFFF;
	if (4 + plen + 4 > (unsigned int)n || 20 + mpdu > 4 + plen || mpdu < 10)
		return -5;
	const u8 *r = b + 4 + plen;
	u32 rxd = (u32)r[0] | r[1] << 8 | r[2] << 16 | (u32)r[3] << 24;
	f->fr = b + 20;
	f->len = mpdu;
	f->fc = (u16)(f->fr[0] | f->fr[1] << 8);
	f->dec = (rxd & 0x10000) ? 1 : 0;   /* RXD_W0_DECRYPTED; IV and MIC already removed */
	int dbm = -12 - (int)b[12];         /* rt2800_agc_to_rssi without EEPROM offset / LNA gain */
	f->rssi = (s8)(dbm < -127 ? -127 : dbm);
	f->hl = 24 + (((f->fc & 0x0C) == 0x08 && (f->fc & 0x80)) ? 2 : 0);
	if ((rxd & 0x4000) && (f->hl & 3)) {   /* RXD_W0_L2PAD: 2 bytes after the header */
		f->hl += 2;
		f->len += 2;
	}
	return 0;
}
