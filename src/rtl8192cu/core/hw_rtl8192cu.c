/*
 * Chip backend for the Realtek RTL8192CU / RTL8188CUS / RTL8188RU (rtlmod.bin): hw.h on
 * top of the code extracted from Linux rtl8xxxu (rtl8xxxu_ext.c), following what
 * rtl8xxxu_probe, _start, _config, _add_interface, _bss_info_changed, _set_key and _tx do
 * for one station interface. Firmware built in (fw.S).
 * Single translation unit: the extracted file is included, as rt5370_core.c does.
 * SPDX-License-Identifier: GPL-2.0-only (derived from rtl8xxxu)
 */
#include "rtl_shim.h"
#include "rtl8xxxu_ext.c"
#include "../../rt5370/core/hw.h"
#include "ids.h"

const unsigned int hw_kind = HW_KIND_RTL8192C;
const unsigned int hw_has_ht = 0;   /* rate selection is the firmware's; HT join not ported */
void hw_ht(unsigned int flags) { (void)flags; }
HW_META("Realtek RTL8192CU", "", HW_IDS_RTL8192CU);   /* firmware built in (fw.S) */
int rtl8xxxu_debug;

extern const u8 rtl_fw_tmsc[], rtl_fw_tmsc_end[], rtl_fw_b[], rtl_fw_b_end[];

/* the rtl8192cu_fops of Linux 8192c.c, without the parts done here (RX/TX descriptors,
 * firmware file, LED, RSSI reports) */
static struct rtl8xxxu_fileops fops = {
	.identify_chip = rtl8192cu_identify_chip,
	.parse_efuse = rtl8192cu_parse_efuse,
	.power_on = rtl8192cu_power_on,
	.power_off = rtl8xxxu_power_off,
	.read_efuse = rtl8xxxu_read_efuse,
	.reset_8051 = rtl8xxxu_reset_8051,
	.llt_init = rtl8xxxu_init_llt_table,
	.init_phy_bb = rtl8xxxu_gen1_init_phy_bb,
	.init_phy_rf = rtl8192cu_init_phy_rf,
	.phy_lc_calibrate = rtl8723a_phy_lc_calibrate,
	.phy_iq_calibrate = rtl8xxxu_gen1_phy_iq_calibrate,
	.config_channel = rtl8xxxu_gen1_config_channel,
	.init_aggregation = rtl8xxxu_gen1_init_aggregation,
	.enable_rf = rtl8xxxu_gen1_enable_rf,
	.disable_rf = rtl8xxxu_gen1_disable_rf,
	.usb_quirks = rtl8xxxu_gen1_usb_quirks,
	.set_tx_power = rtl8xxxu_gen1_set_tx_power,
	.update_rate_mask = rtl8xxxu_update_rate_mask,
	.report_connect = rtl8xxxu_gen1_report_connect,
	.writeN_block_size = 128,
	.rx_agg_buf_size = 16000,
	.tx_desc_size = sizeof(struct rtl8xxxu_txdesc32),
	.rx_desc_size = sizeof(struct rtl8xxxu_rxdesc16),
	.max_sec_cam_num = 32,
	.adda_1t_init = 0x0b1b25a0,
	.adda_1t_path_on = 0x0bdb25a0,
	.adda_2t_path_on_a = 0x04db25a4,
	.adda_2t_path_on_b = 0x0b1b25a4,
	.trxff_boundary = 0x27ff,
	.pbp_rx = PBP_PAGE_SIZE_128,
	.pbp_tx = PBP_PAGE_SIZE_128,
	.mactable = rtl8192cu_mac_init_table,
	.total_page_num = TX_TOTAL_PAGE_NUM,
	.page_num_hi = TX_PAGE_NUM_HI_PQ,
	.page_num_lo = TX_PAGE_NUM_LO_PQ,
	.page_num_norm = TX_PAGE_NUM_NORM_PQ,
};

static struct rtl8xxxu_priv priv_store;
static struct rtl8xxxu_priv *const priv = &priv_store;
static struct ieee80211_hw hw_store;
static struct usb_device udev_store;
static struct ieee80211_channel chan;
static u8 in_ep;           /* bulk-in endpoint address */
static u16 tx_seq;         /* 802.11 sequence number (mac80211 assigns it on Linux) */

/* ---- register access: vendor request 0x05, value = address (rtl8xxxu_read8 ...) ---- */
static u32 reg_read(u16 addr, unsigned int len)
{
	u8 b[4] = {0, 0, 0, 0};
	if (os_ctrl(REALTEK_USB_READ, REALTEK_USB_CMD_REQ, addr, REALTEK_USB_CMD_IDX, b, len))
		os_log(3, "rtl reg read failed", addr, len);
	return (u32)b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24;
}

static int reg_write(u16 addr, u32 v, unsigned int len)
{
	u8 b[4] = {(u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24)};
	int r = os_ctrl(REALTEK_USB_WRITE, REALTEK_USB_CMD_REQ, addr, REALTEK_USB_CMD_IDX, b, len);
	if (r) {
		os_log(3, "rtl reg write failed", addr, v);
		return r < 0 ? r : -EIO;
	}
	return (int)len;   /* like usb_control_msg in Linux: bytes written (init_mac checks ret == 1) */
}

u8 rtl8xxxu_read8(struct rtl8xxxu_priv *p, u16 addr) { (void)p; return (u8)reg_read(addr, 1); }
u16 rtl8xxxu_read16(struct rtl8xxxu_priv *p, u16 addr) { (void)p; return (u16)reg_read(addr, 2); }
u32 rtl8xxxu_read32(struct rtl8xxxu_priv *p, u16 addr) { (void)p; return reg_read(addr, 4); }
int rtl8xxxu_write8(struct rtl8xxxu_priv *p, u16 addr, u8 v) { (void)p; return reg_write(addr, v, 1); }
int rtl8xxxu_write16(struct rtl8xxxu_priv *p, u16 addr, u16 v) { (void)p; return reg_write(addr, v, 2); }
int rtl8xxxu_write32(struct rtl8xxxu_priv *p, u16 addr, u32 v) { (void)p; return reg_write(addr, v, 4); }

int rtl8xxxu_writeN(struct rtl8xxxu_priv *p, u16 addr, u8 *buf, u16 len)
{
	int blocksize = p->fops->writeN_block_size;
	int orig = len;
	while (len > 0) {
		int n = len < blocksize ? len : blocksize;
		if (os_ctrl(REALTEK_USB_WRITE, REALTEK_USB_CMD_REQ, addr, REALTEK_USB_CMD_IDX, buf, n)) {
			os_log(3, "rtl writeN failed", addr, n);
			return -EAGAIN;
		}
		addr += n;
		buf += n;
		len -= n;
	}
	return orig;
}

void rtl_udelay(unsigned int us) { os_udelay(us); }
void rtl_log(int level, const char *what, unsigned int a, unsigned int b) { os_log(level, what, a, b); }

/* referenced by rtl8xxxu_init_device for the RTL8188E only */
void rtl8188e_ra_info_init_all(struct rtl8xxxu_ra_info *ra) { (void)ra; }

void rtl8xxxu_identify_vendor_1bit(struct rtl8xxxu_priv *p, u32 vendor)
{
	if (vendor)
		p->vendor_umc = 1;
}

/* ---- bring-up ---- */
int hw_firmware(const unsigned char *fw, unsigned int len)
{
	(void)fw;
	(void)len;   /* built in; chosen in hw_probe once the chip is known */
	return 0;
}

/* rtl8xxxu_probe up to init_device: endpoints, chip, eFuse, firmware variant */
int hw_probe(unsigned int info[3])
{
	int r;
	memset(priv, 0, sizeof *priv);
	priv->hw = &hw_store;
	priv->udev = &udev_store;
	priv->fops = &fops;
	hw_store.priv = priv;
	u8 out[RTL8XXXU_OUT_ENDPOINTS];
	int n = os_endpoints(&in_ep, out, RTL8XXXU_OUT_ENDPOINTS);
	if (!in_ep || n < 1)
		return -19;
	for (int i = 0; i < n; i++)
		priv->out_ep[i] = out[i];
	priv->nr_out_eps = n;
	priv->pipe_in = in_ep;
	if ((r = fops.identify_chip(priv)))
		return r;
	if ((r = fops.read_efuse(priv)))
		return r;
	if ((r = fops.parse_efuse(priv)))
		return r;
	/* rtl8192cu_load_firmware */
	const u8 *fw, *end;
	if (!priv->vendor_umc) {
		fw = rtl_fw_tmsc; end = rtl_fw_tmsc_end;
	} else if (priv->chip_cut || priv->rtl_chip == RTL8192C) {
		fw = rtl_fw_b; end = rtl_fw_b_end;
	} else {
		os_log(3, "rtl: needs firmware A (UMC A-cut), not built in", priv->rtl_chip, priv->chip_cut);
		return -95;
	}
	priv->fw_data = (struct rtl8xxxu_firmware_header *)fw;
	priv->fw_size = (end - fw) - sizeof(struct rtl8xxxu_firmware_header);
	u16 sig = le16_to_cpu(priv->fw_data->signature);
	if ((sig & 0xfff0) != 0x88c0 && (sig & 0xfff0) != 0x92c0)
		return -EINVAL;
	info[0] = (u32)priv->rtl_chip << 16 | priv->chip_cut << 8 | priv->vendor_umc;
	info[1] = sig;
	info[2] = (u32)priv->rx_paths << 8 | priv->tx_paths;
	return 0;
}

static void set_channel_conf(unsigned int ch)
{
	chan.band = NL80211_BAND_2GHZ;
	chan.hw_value = (u16)ch;
	chan.center_freq = ch == 14 ? 2484 : (u16)(2407 + 5 * ch);
	hw_store.conf.chandef.chan = &chan;
	hw_store.conf.chandef.width = NL80211_CHAN_WIDTH_20;
	hw_store.conf.chandef.center_freq1 = chan.center_freq;
}

/* rtl8xxxu_init_device, rtl8xxxu_start, rtl8xxxu_add_interface (station, port 0) */
int hw_radio_on(void)
{
	int r;
	set_channel_conf(1);
	if ((r = rtl8xxxu_init_device(&hw_store)))
		return r;
	fops.enable_rf(priv);
	rtl8xxxu_write16(priv, REG_RXFLTMAP2, 0xffff);   /* all data and management frames */
	rtl8xxxu_write16(priv, REG_RXFLTMAP0, 0xffff);
	rtl8xxxu_write32_mask(priv, REG_OFDM0_XA_AGC_CORE1, OFDM0_X_AGC_CORE1_IGI_MASK, 0x1e);
	u8 v = rtl8xxxu_read8(priv, REG_BEACON_CTRL);
	rtl8xxxu_write8(priv, REG_BEACON_CTRL, v | BEACON_ATIM | BEACON_FUNCTION_ENABLE | BEACON_DISABLE_TSF_UPDATE);
	v = rtl8xxxu_read8(priv, REG_MSR) & 0x0c;
	rtl8xxxu_write8(priv, REG_MSR, v | MSR_LINKTYPE_STATION);
	hw_set_filter(HW_FIF_ALLMULTI);
	return hw_set_channel(1);
}

void hw_get_mac(unsigned char *mac) { memcpy(mac, priv->mac_addr, 6); }

void hw_set_mac(const unsigned char *mac)
{
	for (int i = 0; i < 6; i++)
		rtl8xxxu_write8(priv, REG_MACID + i, mac[i]);
}

void hw_set_bssid(const unsigned char *bssid) { rtl8xxxu_set_bssid(priv, bssid, 0); }

/* rtl8xxxu_config, channel change: TX power for the channel, then the channel */
int hw_set_channel(unsigned int channel)
{
	if (channel < 1 || channel > 14)
		return -EINVAL;
	set_channel_conf(channel);
	fops.set_tx_power(priv, (int)channel, false);
	fops.config_channel(&hw_store);
	return 0;
}

/* rtl8xxxu_configure_filter. The BSSID checks stay off: scans need beacons and probe
 * responses of every network, and the station code filters by address itself. */
void hw_set_filter(unsigned int fif)
{
	u32 rcr = rtl8xxxu_read32(priv, REG_RCR);
	rcr &= ~(RCR_CHECK_BSSID_MATCH | RCR_CHECK_BSSID_BEACON | RCR_ACCEPT_CTRL_FRAME | RCR_ACCEPT_AP);
	if (fif & HW_FIF_CONTROL)
		rcr |= RCR_ACCEPT_CTRL_FRAME;
	if (fif & HW_FIF_OTHER_BSS)
		rcr |= RCR_ACCEPT_AP;
	rtl8xxxu_write32(priv, REG_RCR, rcr);
	priv->regrcr = rcr;
	rtl8xxxu_write32(priv, REG_MAR, 0xffffffff);   /* every multicast group */
	rtl8xxxu_write32(priv, REG_MAR + 4, 0xffffffff);
}

/* rtl8xxxu_set_key + rtl8xxxu_cam_write for CCMP. Default-key mode: the CAM entry is the
 * key index of the frame (pairwise 0, group 1..3), as Linux ends up with for a station. */
void hw_set_key(int pairwise, unsigned int keyidx, const unsigned char *bssid, const unsigned char *key)
{
	os_log(1, "set key (pairwise<<8|idx) at ms", (unsigned int)pairwise << 8 | keyidx, (unsigned int)(os_time_us() / 1000));
	u16 cr = rtl8xxxu_read16(priv, REG_CR);
	rtl8xxxu_write16(priv, REG_CR, cr | CR_SECURITY_ENABLE);
	rtl8xxxu_write8(priv, REG_SECURITY_CFG, SEC_CFG_TX_SEC_ENABLE | SEC_CFG_TXBC_USE_DEFKEY |
	                SEC_CFG_RX_SEC_ENABLE | SEC_CFG_RXBC_USE_DEFKEY | SEC_CFG_TX_USE_DEFKEY |
	                SEC_CFG_RX_USE_DEFKEY);
	unsigned int idx = pairwise ? 0 : (keyidx & 3);
	u32 addr = idx << CAM_CMD_KEY_SHIFT;
	u32 ctrl = (WLAN_CIPHER_SUITE_CCMP & 0x0f) << 2 | idx | CAM_WRITE_VALID;
	if (!pairwise)
		ctrl |= BIT(6);
	for (int j = 5; j >= 0; j--) {
		u32 v;
		if (j == 0)
			v = ctrl | (u32)bssid[0] << 16 | (u32)bssid[1] << 24;
		else if (j == 1)
			v = bssid[2] | (u32)bssid[3] << 8 | (u32)bssid[4] << 16 | (u32)bssid[5] << 24;
		else {
			int i = (j - 2) << 2;
			v = key[i] | (u32)key[i + 1] << 8 | (u32)key[i + 2] << 16 | (u32)key[i + 3] << 24;
		}
		rtl8xxxu_write32(priv, REG_CAM_WRITE, v);
		rtl8xxxu_write32(priv, REG_CAM_CMD, CAM_CMD_POLLING | CAM_CMD_WRITE | (addr + j));
		os_udelay(100);
	}
}

/* rtl8xxxu_bss_info_changed (BSS_CHANGED_ASSOC): legacy rates for the firmware's rate
 * control of macid 0, then the join report */
void hw_assoc(const unsigned char *bssid, unsigned int aid)
{
	(void)bssid;
	if (aid) {
		fops.update_rate_mask(priv, 0xfff, 0, 0, 0, 0);   /* CCK 1..11 + OFDM 6..54 */
		rtl8xxxu_write8(priv, REG_BCN_MAX_ERR, 0xff);
		rtl8xxxu_write16(priv, REG_BCN_PSR_RPT, 0xc000 | aid);
		fops.report_connect(priv, 0, H2C_MACID_ROLE_AP, true);
	} else {
		fops.report_connect(priv, 0, H2C_MACID_ROLE_AP, false);
	}
}

unsigned int hw_reg_read(unsigned int reg) { return rtl8xxxu_read32(priv, (u16)reg); }
void hw_reg_write(unsigned int reg, unsigned int value) { rtl8xxxu_write32(priv, (u16)reg, value); }

void hw_link(int rssi)
{
	(void)rssi;   /* rtl8xxxu has no periodic link tuning for this family */
}

void hw_stats(unsigned int *ok, unsigned int *retry, unsigned int *fail)
{
	*ok = *retry = *fail = 0;   /* the firmware keeps no simple TX counters */
}

static void put_le32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* rtl8xxxu_tx + rtl8xxxu_fill_txdesc_v1: 32-byte descriptor, frame (with CCMP header if
 * encrypted; the hardware appends the MIC), sent on the endpoint of its queue */
int hw_tx(const unsigned char *frame, unsigned int len, unsigned int flags, unsigned long long pn)
{
	if (len < 10)
		return -22;
	unsigned int fc = frame[0] | frame[1] << 8;
	int mgmt = (fc & 0x0C) == 0x00, data = (fc & 0x0C) == 0x08;
	unsigned int hl = data && (fc & 0x80) ? 26 : 24;
	unsigned int n = len + ((flags & HW_TX_CCMP) ? 8 : 0);
	if (len < hl || 32 + n > OS_TXBUF)
		return -22;
	u8 *b = os_tx_buf();
	if (!b)
		return -110;
	u8 *f = b + 32;
	memcpy(f, frame, hl);
	unsigned int o = hl;
	if (flags & HW_TX_CCMP) {
		u8 *h = f + o;   /* PN0 PN1 rsvd ExtIV|keyid 0 PN2..PN5 */
		h[0] = (u8)pn; h[1] = (u8)(pn >> 8); h[2] = 0; h[3] = 0x20;
		h[4] = (u8)(pn >> 16); h[5] = (u8)(pn >> 24); h[6] = (u8)(pn >> 32); h[7] = (u8)(pn >> 40);
		o += 8;
		f[1] |= 0x40;   /* protected */
	}
	memcpy(f + o, frame + hl, len - hl);
	u16 seq = tx_seq++ & 0xfff;
	f[22] = (u8)(seq << 4);
	f[23] = (u8)(seq >> 4);

	memset(b, 0, 32);
	u32 queue = mgmt ? TXDESC_QUEUE_MGNT : TXDESC_QUEUE_BE;
	b[0] = (u8)n;
	b[1] = (u8)(n >> 8);
	b[2] = 32;   /* pkt_offset */
	b[3] = TXDESC_OWN | TXDESC_FIRST_SEGMENT | TXDESC_LAST_SEGMENT;
	if (frame[4] & 1)
		b[3] |= TXDESC_BROADMULTICAST;
	u32 dw1 = queue << TXDESC_QUEUE_SHIFT | TXDESC32_AGG_BREAK;
	if (flags & HW_TX_CCMP)
		dw1 |= TXDESC_SEC_AES;
	u32 dw4 = 0, dw5;
	if (mgmt || !(flags & HW_TX_FAST)) {
		/* driver rate: CCK 1 Mbit/s (OFDM 6 Mbit/s on request), six tries */
		dw4 |= TXDESC32_USE_DRIVER_RATE;
		dw5 = ((flags & HW_TX_OFDM) ? DESC_RATE_6M : DESC_RATE_1M) |
		      6u << TXDESC32_RETRY_LIMIT_SHIFT | TXDESC32_RETRY_LIMIT_ENABLE;
	} else {
		dw5 = 0x0001ff00;   /* data: rate from the firmware's rate control */
	}
	put_le32(b + 4, dw1);
	put_le32(b + 12, (u32)seq << TXDESC32_SEQ_SHIFT);
	put_le32(b + 16, dw4);
	put_le32(b + 20, dw5);
	/* rtl8xxxu_calc_tx_desc_csum: XOR of the 16 little-endian halfwords, csum field at 28 */
	u16 cs = 0;
	for (int i = 0; i < 32; i += 2)
		cs ^= (u16)(b[i] | b[i + 1] << 8);
	b[28] = (u8)cs;
	b[29] = (u8)(cs >> 8);
	return os_tx_submit(priv->pipe_out[queue], 32 + n);
}

/* ---- RX: rxdesc16 (24 bytes), driver info (phy status), frame; several per transfer ---- */
static const u8 *rx_buf;
static int rx_len, rx_off;

static u32 get_le32(const u8 *p) { return (u32)p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

int hw_rx(struct hw_rx *f, unsigned int ms)
{
	unsigned long long end = os_time_us() + ms * 1000ULL;
	int reads = 0;
	for (;;) {
		if (!rx_buf || rx_off + 24 > rx_len) {
			unsigned long long now = os_time_us();
			if (reads && now >= end)
				return -110;
			int n;
			const u8 *b = os_rx(in_ep, now < end ? (unsigned int)((end - now) / 1000) + 1 : 1, &n);
			reads++;
			rx_buf = 0;
			if (n < 0)
				return n;
			rx_buf = b;
			rx_len = n;
			rx_off = 0;
		}
		const u8 *d = rx_buf + rx_off;
		u32 w0 = get_le32(d), w3 = get_le32(d + 12);
		unsigned int pktlen = w0 & 0x3fff, drvinfo = ((w0 >> 16) & 0xf) * 8, shift = (w0 >> 24) & 3;
		unsigned int sec = (w0 >> 20) & 7, rxmcs = w3 & 0x3f;
		int crc = (w0 >> 14) & 1, icv = (w0 >> 15) & 1, phy = (w0 >> 26) & 1, swdec = (w0 >> 27) & 1;
		const u8 *ps = d + 24;   /* driver info: PHY status (struct rtl8723au_phy_stats) */
		unsigned int start = rx_off + 24 + drvinfo + shift;
		rx_off += (24 + drvinfo + shift + pktlen + 127) & ~127U;   /* next packet of an aggregate */
		if (start + pktlen > (unsigned int)rx_len) {
			rx_buf = 0;   /* broken transfer: drop the rest */
			continue;
		}
		if (((w3 >> 14) & 3) || crc || icv || pktlen < 16)
			continue;   /* firmware report or damaged frame */
		const u8 *fr = rx_buf + start;
		f->fr = fr;
		f->fc = (u16)(fr[0] | fr[1] << 8);
		f->len = pktlen;
		f->hl = 24 + (((f->fc & 0x0C) == 0x08 && (f->fc & 0x80)) ? 2 : 0);
		f->dec = (f->fc & 0x4000) && sec != 0 && !swdec;
		if (f->dec) {
			/* decrypted in place; CCMP header and MIC are still in the frame */
			f->hl += 8;
			if (f->len < f->hl + 8)
				continue;
			f->len -= 8;
		}
		int dbm = -100;
		if (phy && drvinfo >= 8) {
			if (rxmcs < DESC_RATE_6M) {   /* rtl8723a_cck_rssi */
				u8 a = ps[5];
				int base = (a & 0xc0) == 0xc0 ? -46 : (a & 0xc0) == 0x80 ? -26 : (a & 0xc0) == 0x40 ? -12 : 16;
				dbm = base - (a & 0x3e);
			} else {                      /* rtl8723au_rx_parse_phystats, OFDM */
				dbm = (ps[4] >> 1) - 110;
			}
		}
		f->rssi = (s8)(dbm < -127 ? -127 : dbm > 0 ? 0 : dbm);
		return 0;
	}
}
