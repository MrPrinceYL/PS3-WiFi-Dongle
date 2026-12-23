/*
 * RT5370 (RT5390 MAC + RF5370) bring-up on top of the code extracted from
 * Linux rt2800lib.c, following rt2800usb.c. Single translation unit: the
 * extracted file is included so its static helpers are reachable and the
 * branches for other chips are dropped by the compiler.
 * SPDX-License-Identifier: GPL-2.0-or-later (derived from rt2x00)
 */
#include "linux_shim.h"
#include "rt2800_ext.c"
#include "rt5370_core.h"

#define USB_DEVICE_MODE  1
#define USB_MULTI_WRITE  6
#define USB_MULTI_READ   7
#define USB_EEPROM_READ  9
#define USB_MODE_RESET   1
#define USB_MODE_FIRMWARE 8
#define USB_MODE_AUTORUN 17
#define VREQ_IN  0xC0
#define VREQ_OUT 0x40

u32 rt5370_reg_read(struct rt2x00_dev *d, unsigned int offset)
{
	u8 b[4] = {0xff, 0xff, 0xff, 0xff};
	if (rt5370_ctrl(d, VREQ_IN, USB_MULTI_READ, 0, offset, b, 4))
		rt5370_log(d, 3, "reg read failed", offset, 0);
	return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
}

void rt5370_reg_write(struct rt2x00_dev *d, unsigned int offset, u32 v)
{
	u8 b[4] = {(u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24)};
	if (rt5370_ctrl(d, VREQ_OUT, USB_MULTI_WRITE, 0, offset, b, 4))
		rt5370_log(d, 3, "reg write failed", offset, v);
}

/* rt2800usb_autorun_detect: 1 if the NIC runs from its own ROM */
static int autorun_detect(struct rt2x00_dev *d)
{
	u8 b[4];
	if (rt5370_ctrl(d, VREQ_IN, USB_DEVICE_MODE, USB_MODE_AUTORUN, 0, b, 4))
		return -EIO;
	return (b[0] & 3) == 2;
}

/* rt2800usb_read_eeprom (called back from rt2800_validate_eeprom) */
int rt2800_read_eeprom(struct rt2x00_dev *d)
{
	int r = autorun_detect(d);
	if (r < 0)
		return r;
	if (r || rt2800_efuse_detect(d)) {
		rt5370_log(d, 1, "eeprom: efuse", 0, 0);
		return rt2800_read_eeprom_efuse(d);
	}
	rt5370_log(d, 1, "eeprom: external", 0, 0);
	for (unsigned int o = 0; o < EEPROM_SIZE; o += 64)
		if (rt5370_ctrl(d, VREQ_IN, USB_EEPROM_READ, 0, o, (u8 *)d->eeprom + o, 64))
			return -EIO;
	return 0;
}

/* rt2800_load_firmware + rt2800usb_write_firmware for the RT3070+ half of rt2870.bin
 * (4096 bytes at 0x3000). Same steps as Linux; skipped upload in AutoRun mode. */
int rt5370_load_firmware(struct rt2x00_dev *d, const u8 *fw, unsigned int len)
{
	u32 reg;
	int r;

	if (len != 4096)
		return -EINVAL;
	rt2800_register_write(d, AUTOWAKEUP_CFG, 0);
	if ((r = rt2800_wait_csr_ready(d)))
		return r;
	rt2800_disable_wpdma(d);
	if ((r = autorun_detect(d)) < 0)
		return r;
	if (!r) {
		for (unsigned int o = 0; o < len; o += 64) {
			u8 chunk[64];
			memcpy(chunk, fw + o, 64);
			if ((r = rt5370_ctrl(d, VREQ_OUT, USB_MULTI_WRITE, 0, 0x3000 + o, chunk, 64)))
				return r;
		}
	}
	rt2800_register_write(d, H2M_MAILBOX_CID, ~0);
	rt2800_register_write(d, H2M_MAILBOX_STATUS, ~0);
	if ((r = rt5370_ctrl(d, VREQ_OUT, USB_DEVICE_MODE, USB_MODE_FIRMWARE, 0, NULL, 0)))
		return r;
	msleep(10);
	rt2800_register_write(d, H2M_MAILBOX_CSR, 0);
	for (int i = 0;; i++) {
		reg = rt2800_register_read(d, PBF_SYS_CTRL);
		if (reg & 0x80)
			break;
		if (i == REGISTER_BUSY_COUNT)
			return -EBUSY;
		msleep(1);
	}
	rt2800_disable_wpdma(d);
	rt2800_register_write(d, H2M_BBP_AGENT, 0);
	rt2800_register_write(d, H2M_MAILBOX_CSR, 0);
	rt2800_register_write(d, H2M_INT_SRC, 0);
	for (int i = 0; rt2800_register_read(d, H2M_MAILBOX_CSR) & 0xFF000000; i++) {
		if (i == REGISTER_BUSY_COUNT)
			return -EBUSY;
		msleep(1);
	}
	rt2800_register_write(d, H2M_MAILBOX_CSR, 0x01000000);   /* owner, token 0, args 0 */
	rt2800_register_write(d, HOST_CMD_CSR, MCU_BOOT_SIGNAL);
	msleep(10);
	return 0;
}

int rt2x00lib_set_mac_address(struct rt2x00_dev *d, u8 *mac)
{
	/* is_valid_ether_addr: not multicast, not all zero; otherwise keep a fixed local address */
	if ((mac[0] & 1) || !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) {
		static const u8 fallback[6] = {0x02, 0x50, 0x53, 0x33, 0x00, 0x01};
		memcpy(mac, fallback, 6);
		rt5370_log(d, 2, "invalid MAC in eeprom, using fallback", 0, 0);
	}
	return 0;
}

int rt5370_probe(struct rt2x00_dev *d)
{
	u32 reg;
	int r;

	d->chip.intf = RT2X00_CHIP_INTF_USB;
	d->drv_data = &d->drv_data_store;
	d->bcn = &d->bcn_store;
	d->bcn->winfo_size = TXWI_DESC_SIZE_4WORDS;
	if ((r = rt2800_wait_csr_ready(d)))
		return r;
	if ((r = rt2800_probe_rt(d)))
		return r;
	if (d->chip.rt != RT5390)
		return -ENODEV;
	if ((r = rt2800_validate_eeprom(d)))
		return r;
	if ((r = rt2800_init_eeprom(d)))
		return r;
	reg = rt2800_register_read(d, GPIO_CTRL);
	rt2x00_set_field32(&reg, GPIO_CTRL_DIR2, 1);
	rt2800_register_write(d, GPIO_CTRL, reg);
	/* rt2800_probe_hw_mode: per-channel default TX power, VCO recalibration */
	for (int i = 0; i < 14; i++) {
		d->chan_info[i].default_power1 = ((s8 *)rt2800_eeprom_addr(d, EEPROM_TXPOWER_BG1))[i];
		d->chan_info[i].default_power2 = ((s8 *)rt2800_eeprom_addr(d, EEPROM_TXPOWER_BG2))[i];
		d->chan_info[i].max_power = 0;
	}
	__set_bit(CAPABILITY_VCO_RECALIBRATION, &d->cap_flags);
	__set_bit(CAPABILITY_CONTROL_FILTERS, &d->cap_flags);
	__set_bit(CAPABILITY_CONTROL_FILTER_PSPOLL, &d->cap_flags);
	__set_bit(REQUIRE_FIRMWARE, &d->cap_flags);
	__set_bit(REQUIRE_L2PAD, &d->cap_flags);
	__set_bit(CAPABILITY_HW_CRYPTO, &d->cap_flags);
	d->rssi_offset[0] = DEFAULT_RSSI_OFFSET;
	return 0;
}

/* rt2800usb_init_registers + rt2800usb_enable_radio + rt2800_enable_radio */
int rt5370_enable_radio(struct rt2x00_dev *d)
{
	u32 reg;

	if (rt2800_wait_csr_ready(d))
		return -EBUSY;
	reg = rt2800_register_read(d, PBF_SYS_CTRL);
	rt2800_register_write(d, PBF_SYS_CTRL, reg & ~0x00002000);
	reg = 0;
	rt2x00_set_field32(&reg, MAC_SYS_CTRL_RESET_CSR, 1);
	rt2x00_set_field32(&reg, MAC_SYS_CTRL_RESET_BBP, 1);
	rt2800_register_write(d, MAC_SYS_CTRL, reg);
	rt5370_ctrl(d, VREQ_OUT, USB_DEVICE_MODE, USB_MODE_RESET, 0, NULL, 0);
	rt2800_register_write(d, MAC_SYS_CTRL, 0);

	if (rt2800_wait_wpdma_ready(d))
		return -EIO;
	reg = 0;
	rt2x00_set_field32(&reg, USB_DMA_CFG_PHY_CLEAR, 0);
	rt2x00_set_field32(&reg, USB_DMA_CFG_RX_BULK_AGG_EN, 0);
	rt2x00_set_field32(&reg, USB_DMA_CFG_RX_BULK_AGG_TIMEOUT, 128);
	rt2x00_set_field32(&reg, USB_DMA_CFG_RX_BULK_AGG_LIMIT, (RT5370_RX_ENTRIES * 3840) / 1024 - 3);
	rt2x00_set_field32(&reg, USB_DMA_CFG_RX_BULK_EN, 1);
	rt2x00_set_field32(&reg, USB_DMA_CFG_TX_BULK_EN, 1);
	rt2800_register_write(d, USB_DMA_CFG, reg);
	int r = rt2800_enable_radio(d);
	if (r)
		return r;
	/* rt2x00lib configures the antennas from the EEPROM once the radio is up (BBP1 TX, BBP3 RX).
	 * Without it BBP1 kept TX_ANTENNA 2 (two TX paths) on this one-path chip (read 2026-12-23). */
	struct antenna_setup ant = d->default_ant;
	rt2800_config_ant(d, &ant);
	return 0;
}

int rt5370_set_channel(struct rt2x00_dev *d, int channel)
{
	struct ieee80211_conf conf = {0, 0};
	struct rf_channel rf;
	struct ieee80211_channel chan;

	if (channel < 1 || channel > 14)
		return -EINVAL;
	rf = rf_vals_3x[channel - 1];
	chan.band = NL80211_BAND_2GHZ;
	chan.center_freq = channel == 14 ? 2484 : 2407 + 5 * channel;
	chan.hw_value = channel - 1;
	chan.max_power = 20;
	/* rt2800_config_lna_gain (2.4 GHz) before the channel, as rt2800_config does */
	d->lna_gain = (u8)rt2x00_get_field16(rt2800_eeprom_read(d, EEPROM_LNA), EEPROM_LNA_BG);
	rt2800_config_channel(d, &conf, &rf, &d->chan_info[channel - 1]);
	rt2800_config_txpower(d, &chan, 20);
	d->vgc = 0;   /* rt2x00link_reset_tuner: the next rt5370_link writes the VGC */
	return 0;
}

/* periodic link work of rt2x00link, every 0.5 s: rt2800_link_tuner (the RX gain BBP66
 * follows the link level; rssi 0 = no link gives the default, as rt2800_reset_tuner) and,
 * every 10 s, rt2800_vco_calibration (CAPABILITY_VCO_RECALIBRATION, RF5370) */
void rt5370_link(struct rt2x00_dev *d, int rssi)
{
	/* rt2800_link_tuner, case default (RT5390 family) + rt2800_set_vgc */
	u8 vgc = rt2800_get_default_vgc(d) + (rssi && rssi > -80 ? 0x10 : 0);
	if (vgc != d->vgc) {
		rt2800_bbp_write(d, 66, vgc);
		d->vgc = vgc;
	}
	if (++d->link_ticks >= 20) {
		d->link_ticks = 0;
		rt2800_vco_calibration(d);
	}
}

void rt5370_set_mac(struct rt2x00_dev *d, const u8 *mac)
{
	rt2800_register_write(d, MAC_ADDR_DW0, (u32)mac[0] | mac[1] << 8 | mac[2] << 16 | (u32)mac[3] << 24);
	rt2800_register_write(d, MAC_ADDR_DW1, (u32)mac[4] | mac[5] << 8 | 0xff << 16);
}

void rt5370_get_eeprom_mac(struct rt2x00_dev *d, u8 *mac)
{
	memcpy(mac, rt2800_eeprom_addr(d, EEPROM_MAC_ADDR_0), 6);
}

void rt5370_set_bssid(struct rt2x00_dev *d, const u8 *bssid)
{
	rt2800_register_write(d, MAC_BSSID_DW0, (u32)bssid[0] | bssid[1] << 8 | bssid[2] << 16 | (u32)bssid[3] << 24);
	u32 reg = rt2800_register_read(d, MAC_BSSID_DW1);  /* keep BSS_ID_MASK / beacon fields */
	rt2800_register_write(d, MAC_BSSID_DW1, (reg & 0xFFFF0000) | bssid[4] | bssid[5] << 8);
}

void rt5370_set_filter(struct rt2x00_dev *d, unsigned int fif)
{
	rt2800_config_filter(d, fif);
}

/* CCMP key into the hardware tables (rt2800_config_pairwise_key / _shared_key).
 * pairwise: key for wcid with the peer MAC; group: shared key keyidx of BSS 0. */
void rt5370_set_key(struct rt2x00_dev *d, int pairwise, unsigned int wcid, unsigned int keyidx,
                    const u8 *mac, const u8 *key)
{
	u8 entry[32] = {0};
	u8 iveiv[8] = {0};
	u8 wc[8];
	u32 reg;

	memcpy(entry, key, 16);
	if (pairwise) {
		rt2800_register_multiwrite(d, PAIRWISE_KEY_ENTRY(wcid), entry, 32);
	} else {
		wcid = keyidx; /* hw_key_idx = 4 * bss + keyidx */
		rt2800_register_multiwrite(d, SHARED_KEY_ENTRY(wcid), entry, 32);
		reg = rt2800_register_read(d, SHARED_KEY_MODE_ENTRY(wcid / 8));
		reg = (reg & ~(7u << (4 * (wcid % 8)))) | 4u << (4 * (wcid % 8)); /* CIPHER_AES */
		rt2800_register_write(d, SHARED_KEY_MODE_ENTRY(wcid / 8), reg);
	}
	memset(wc, 0xff, 8);
	if (mac)
		memcpy(wc, mac, 6);
	rt2800_register_multiwrite(d, MAC_WCID_ENTRY(wcid), wc, 8);
	reg = rt2800_register_read(d, MAC_WCID_ATTR_ENTRY(wcid));
	rt2x00_set_field32(&reg, MAC_WCID_ATTRIBUTE_KEYTAB, !!pairwise);
	rt2x00_set_field32(&reg, MAC_WCID_ATTRIBUTE_CIPHER, 4);
	rt2x00_set_field32(&reg, MAC_WCID_ATTRIBUTE_CIPHER_EXT, 0);
	rt2x00_set_field32(&reg, MAC_WCID_ATTRIBUTE_BSS_IDX, 0);
	rt2x00_set_field32(&reg, MAC_WCID_ATTRIBUTE_RX_WIUDF, 4);
	rt2800_register_write(d, MAC_WCID_ATTR_ENTRY(wcid), reg);
	iveiv[3] = (u8)(0x20 | keyidx << 6);
	rt2800_register_multiwrite(d, MAC_IVEIV_ENTRY(wcid), iveiv, 8);
}
