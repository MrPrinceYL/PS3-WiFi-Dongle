/* Minimal Linux/rt2x00 environment for the code extracted from rt2800lib.c
 * (rt2800_ext.c, GPL-2.0). The MAC is fixed to the RT5390 family (USB RT5370),
 * so the compiler drops every other chip branch. Works freestanding (PS3
 * kernel payload) and hosted (PC test harness). */
#ifndef LINUX_SHIM_H
#define LINUX_SHIM_H

typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;
typedef short s16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef long long s64;
typedef u16 __le16;
typedef u32 __le32;
typedef unsigned long size_t;
#ifndef __cplusplus
#define bool _Bool
#define true 1
#define false 0
#endif
#ifndef NULL
#define NULL ((void *)0)
#endif

#define fallthrough __attribute__((__fallthrough__))
#define __packed __attribute__((packed))
#define unlikely(x) __builtin_expect(!!(x), 0)
#define likely(x) __builtin_expect(!!(x), 1)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define BIT(n) (1UL << (n))
#define EXPORT_SYMBOL_GPL(x)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define clamp_t(t, v, lo, hi) min_t(t, max_t(t, v, lo), hi)
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define abs(x) ((x) < 0 ? -(x) : (x))
#define EBUSY 16
#define EACCES 13
#define EIO 5
#define EINVAL 22
#define ENOMEM 12
#define ENOENT 2

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define cpu_to_le16(x) __builtin_bswap16(x)
#define le16_to_cpu(x) __builtin_bswap16(x)
#define cpu_to_le32(x) __builtin_bswap32(x)
#define le32_to_cpu(x) __builtin_bswap32(x)
#else
#define cpu_to_le16(x) ((u16)(x))
#define le16_to_cpu(x) ((u16)(x))
#define cpu_to_le32(x) ((u32)(x))
#define le32_to_cpu(x) ((u32)(x))
#endif

/* ---- field helpers (rt2x00reg.h) ---- */
struct rt2x00_field8 { u8 bit_offset; u8 bit_mask; };
struct rt2x00_field16 { u16 bit_offset; u16 bit_mask; };
struct rt2x00_field32 { u32 bit_offset; u32 bit_mask; };
#define FIELD8(m)  ((struct rt2x00_field8){ __builtin_ctz(m), (m) })
#define FIELD16(m) ((struct rt2x00_field16){ __builtin_ctz(m), (m) })
#define FIELD32(m) ((struct rt2x00_field32){ __builtin_ctz(m), (m) })
#define SET_FIELD(r, f, v) (*(r) = (*(r) & ~(f).bit_mask) | (((v) << (f).bit_offset) & (f).bit_mask))
#define GET_FIELD(r, f) (((r) & (f).bit_mask) >> (f).bit_offset)
#define rt2x00_set_field32(r, f, v) SET_FIELD(r, f, v)
#define rt2x00_get_field32(r, f) GET_FIELD(r, f)
#define rt2x00_set_field16(r, f, v) SET_FIELD(r, f, v)
#define rt2x00_get_field16(r, f) GET_FIELD(r, f)
#define rt2x00_set_field8(r, f, v) SET_FIELD(r, f, v)
#define rt2x00_get_field8(r, f) GET_FIELD(r, f)

/* ---- chips (rt2x00.h) ---- */
#define RT2460 0x2460
#define RT2560 0x2560
#define RT2570 0x2570
#define RT2661 0x2661
#define RT2573 0x2573
#define RT2860 0x2860
#define RT2872 0x2872
#define RT2883 0x2883
#define RT3070 0x3070
#define RT3071 0x3071
#define RT3090 0x3090
#define RT3290 0x3290
#define RT3352 0x3352
#define RT3390 0x3390
#define RT3572 0x3572
#define RT3593 0x3593
#define RT3883 0x3883
#define RT5350 0x5350
#define RT5390 0x5390
#define RT5392 0x5392
#define RT5592 0x5592
#define RT6352 0x6352

#include "../../../ext/linux_rt2x00/rt2800.h"
#define rt2800_is_305x_soc(d) 0

#define REGISTER_BUSY_COUNT 100
#define REGISTER_BUSY_DELAY 100
#define WCID_START 33
#define WCID_END 222
#define CHAIN_0 0x0
#define CHAIN_1 0x1
#define RF_ALC_NUM 6
#define CHAIN_NUM 2

enum nl80211_band { NL80211_BAND_2GHZ, NL80211_BAND_5GHZ };
enum antenna { ANTENNA_SW_DIVERSITY = 0, ANTENNA_A = 1, ANTENNA_B = 2, ANTENNA_HW_DIVERSITY = 3 };
enum rt2x00_state_flags {
	DEVICE_STATE_PRESENT, DEVICE_STATE_REGISTERED_HW, DEVICE_STATE_INITIALIZED,
	DEVICE_STATE_STARTED, DEVICE_STATE_ENABLED_RADIO, DEVICE_STATE_SCANNING,
	DEVICE_STATE_FLUSHING, DEVICE_STATE_RESET,
	CONFIG_CHANNEL_HT40, CONFIG_POWERSAVING, CONFIG_HT_DISABLED, CONFIG_MONITORING,
	TX_STATUS_READING,
};
enum rt2x00_capability_flags {
	REQUIRE_FIRMWARE, REQUIRE_BEACON_GUARD, REQUIRE_ATIM_QUEUE, REQUIRE_DMA, REQUIRE_COPY_IV,
	REQUIRE_L2PAD, REQUIRE_TXSTATUS_FIFO, REQUIRE_TASKLET_CONTEXT, REQUIRE_SW_SEQNO,
	REQUIRE_HT_TX_DESC, REQUIRE_PS_AUTOWAKE, REQUIRE_DELAYED_RFKILL,
	CAPABILITY_HW_BUTTON, CAPABILITY_HW_CRYPTO, CAPABILITY_POWER_LIMIT,
	CAPABILITY_CONTROL_FILTERS, CAPABILITY_CONTROL_FILTER_PSPOLL,
	CAPABILITY_PRE_TBTT_INTERRUPT, CAPABILITY_LINK_TUNING, CAPABILITY_FRAME_TYPE,
	CAPABILITY_RF_SEQUENCE, CAPABILITY_EXTERNAL_LNA_A, CAPABILITY_EXTERNAL_LNA_BG,
	CAPABILITY_DOUBLE_ANTENNA, CAPABILITY_BT_COEXIST, CAPABILITY_VCO_RECALIBRATION,
	CAPABILITY_EXTERNAL_PA_TX0, CAPABILITY_EXTERNAL_PA_TX1, CAPABILITY_RESTART_HW,
};
#define FIF_ALLMULTI   (1 << 1)
#define FIF_FCSFAIL    (1 << 2)
#define FIF_PLCPFAIL   (1 << 3)
#define FIF_BCN_PRBRESP_PROMISC (1 << 4)
#define FIF_CONTROL    (1 << 5)
#define FIF_OTHER_BSS  (1 << 6)
#define FIF_PSPOLL     (1 << 7)
#define FIF_PROBE_REQ  (1 << 8)

struct rf_channel { int channel; u32 rf1, rf2, rf3, rf4; };
struct channel_info { unsigned int flags; short max_power, default_power1, default_power2, default_power3; };
struct antenna_setup { enum antenna rx, tx; u8 rx_chain_num, tx_chain_num; };
struct ieee80211_channel { enum nl80211_band band; u16 center_freq; u16 hw_value; int max_power; };
struct rf_reg_pair { u8 bank; u8 reg; u8 value; };
struct rt2x00_chip { u16 rt, rf, rev; int intf; };
#define RT2X00_CHIP_INTF_PCI 0
#define RT2X00_CHIP_INTF_PCIE 1
#define RT2X00_CHIP_INTF_USB 2
#define RT2X00_CHIP_INTF_SOC 3

struct rt2800_drv_data {
	u8 calibration_bw20, calibration_bw40;
	s8 rx_calibration_bw20, rx_calibration_bw40, tx_calibration_bw20, tx_calibration_bw40;
	u8 bbp25, bbp26, txmixer_gain_24g, txmixer_gain_5g, max_psdu;
};

#define EEPROM_SIZE_WORDS 0x110  /* 0x220 bytes (EEPROM_EXT_* included) */

struct rt2x00_dev {
	struct rt2x00_chip chip;
	unsigned long cap_flags;
	unsigned long flags;
	struct antenna_setup default_ant;
	enum nl80211_band curr_band;
	u8 lna_gain;
	u8 vgc;          /* BBP66 as last written by rt5370_link (0 = not yet) */
	u8 link_ticks;   /* rt5370_link calls since the last VCO calibration */
	u16 freq_offset;
	u8 rssi_offset[3];
	unsigned int led_mcu_reg;
	u32 rf[4];
	u32 rf_channel;
	struct channel_info chan_info[14];
	u16 eeprom[EEPROM_SIZE_WORDS];
	struct rt2800_drv_data drv_data_store;
	struct rt2800_drv_data *drv_data;
	int csr_mutex;
	struct { unsigned int winfo_size; } bcn_store, *bcn;
	struct clk *clk;
	void *priv;  /* platform transport */
};

static inline int test_bit(int nr, const unsigned long *addr) { return (*addr >> nr) & 1; }
static inline void __set_bit(int nr, unsigned long *addr) { *addr |= 1UL << nr; }
static inline void __clear_bit(int nr, unsigned long *addr) { *addr &= ~(1UL << nr); }
#define set_bit __set_bit
#define clear_bit __clear_bit

#define rt2x00_rt(d, x) ((x) == RT5390)
static inline bool rt2x00_rf(struct rt2x00_dev *d, u16 rf) { return d->chip.rf == rf; }
static inline u16 rt2x00_rev(struct rt2x00_dev *d) { return d->chip.rev; }
#define rt2x00_rt_rev(d, r, v) (rt2x00_rt(d, r) && rt2x00_rev(d) == (v))
#define rt2x00_rt_rev_lt(d, r, v) (rt2x00_rt(d, r) && rt2x00_rev(d) < (v))
#define rt2x00_rt_rev_gte(d, r, v) (rt2x00_rt(d, r) && rt2x00_rev(d) >= (v))
#define rt2x00_is_pci(d) 0
#define rt2x00_is_pcie(d) 0
#define rt2x00_is_usb(d) 1
#define rt2x00_is_soc(d) 0
static inline bool rt2x00_has_cap_flag(struct rt2x00_dev *d, enum rt2x00_capability_flags f) { return test_bit(f, &d->cap_flags); }
#define rt2x00_has_cap_external_lna_a(d) rt2x00_has_cap_flag(d, CAPABILITY_EXTERNAL_LNA_A)
#define rt2x00_has_cap_external_lna_bg(d) rt2x00_has_cap_flag(d, CAPABILITY_EXTERNAL_LNA_BG)
#define rt2x00_has_cap_double_antenna(d) rt2x00_has_cap_flag(d, CAPABILITY_DOUBLE_ANTENNA)
#define rt2x00_has_cap_bt_coexist(d) rt2x00_has_cap_flag(d, CAPABILITY_BT_COEXIST)
#define rt2x00_has_cap_vco_recalibration(d) rt2x00_has_cap_flag(d, CAPABILITY_VCO_RECALIBRATION)
#define rt2x00_has_cap_restart_hw(d) rt2x00_has_cap_flag(d, CAPABILITY_RESTART_HW)
#define rt2x00_has_cap_power_limit(d) rt2x00_has_cap_flag(d, CAPABILITY_POWER_LIMIT)
#define rt2x00_has_cap_hw_crypto(d) rt2x00_has_cap_flag(d, CAPABILITY_HW_CRYPTO)

static inline void rt2x00_set_chip(struct rt2x00_dev *d, u16 rt, u16 rf, u16 rev) { d->chip.rt = rt; d->chip.rf = rf; d->chip.rev = rev; }
static inline void rt2x00_set_rt(struct rt2x00_dev *d, u16 rt, u16 rev) { d->chip.rt = rt; d->chip.rev = rev; }
static inline void rt2x00_set_rf(struct rt2x00_dev *d, u16 rf) { d->chip.rf = rf; }
static inline u32 rt2x00_rf_read(struct rt2x00_dev *d, unsigned int w) { return d->rf[w - 1]; }
static inline void rt2x00_rf_write(struct rt2x00_dev *d, unsigned int w, u32 v) { d->rf[w - 1] = v; }
static inline void *rt2x00_eeprom_addr(struct rt2x00_dev *d, unsigned int w) { return &d->eeprom[w]; }
static inline u16 rt2x00_eeprom_read(struct rt2x00_dev *d, unsigned int w) { return le16_to_cpu(d->eeprom[w]); }
static inline void rt2x00_eeprom_write(struct rt2x00_dev *d, unsigned int w, u16 v) { d->eeprom[w] = cpu_to_le16(v); }
static inline u8 rt2x00_eeprom_byte(struct rt2x00_dev *d, unsigned int b) { return ((u8 *)d->eeprom)[b]; }

/* ---- platform hooks (implemented per target, see rt5370_os.h) ---- */
#include "rt5370_os.h"
u32 rt5370_reg_read(struct rt2x00_dev *d, unsigned int offset);   /* rt5370_core.c */
void rt5370_reg_write(struct rt2x00_dev *d, unsigned int offset, u32 value);

static inline u32 rt2800_register_read(struct rt2x00_dev *d, unsigned int o) { return rt5370_reg_read(d, o); }
#define rt2800_register_read_lock rt2800_register_read
static inline void rt2800_register_write(struct rt2x00_dev *d, unsigned int o, u32 v) { rt5370_reg_write(d, o, v); }
#define rt2800_register_write_lock rt2800_register_write
static inline int rt2800_regbusy_read(struct rt2x00_dev *d, unsigned int o, struct rt2x00_field32 f, u32 *reg)
{
	for (int i = 0; i < REGISTER_BUSY_COUNT; i++) {
		*reg = rt5370_reg_read(d, o);
		if (!rt2x00_get_field32(*reg, f))
			return 1;
		rt5370_udelay(REGISTER_BUSY_DELAY);
	}
	rt5370_log(d, 2, "register busy", o, *reg);
	*reg = ~0;
	return 0;
}
#define WAIT_FOR_BBP(d, r) rt2800_regbusy_read((d), BBP_CSR_CFG, BBP_CSR_CFG_BUSY, (r))
#define WAIT_FOR_RFCSR(d, r) rt2800_regbusy_read((d), RF_CSR_CFG, RF_CSR_CFG_BUSY, (r))
#define WAIT_FOR_RFCSR_MT7620(d, r) rt2800_regbusy_read((d), RF_CSR_CFG, RF_CSR_CFG_BUSY_MT7620, (r))
#define WAIT_FOR_RF(d, r) rt2800_regbusy_read((d), RF_CSR_CFG0, RF_CSR_CFG0_BUSY, (r))
#define WAIT_FOR_MCU(d, r) rt2800_regbusy_read((d), H2M_MAILBOX_CSR, H2M_MAILBOX_CSR_OWNER, (r))

#define mutex_lock(m) ((void)(m))
#define mutex_unlock(m) ((void)(m))
#define udelay(us) rt5370_udelay(us)
#define usleep_range(a, b) rt5370_udelay(a)
#define msleep(ms) rt5370_udelay((ms) * 1000)
#define mdelay(ms) rt5370_udelay((ms) * 1000)
#define rt2x00_err(d, fmt, ...) rt5370_log(d, 3, fmt, 0, 0)
#define rt2x00_warn(d, fmt, ...) rt5370_log(d, 2, fmt, 0, 0)
#define rt2x00_info(d, fmt, ...) rt5370_log(d, 1, fmt, 0, 0)
#define rt2x00_dbg(d, fmt, ...) ((void)0)
#define WARN_ON(x) (x)
#define WARN_ONCE(x, ...) (x)
#define BUG_ON(x) ((void)(x))

#define AGGREGATION_SIZE 3840
#define ETH_ALEN 6
#define IEEE80211_MAX_RTS_THRESHOLD 2353
#define ENODEV 19
#define LED_MODE_DEFAULT 0
#define LED_MODE_TXRX_ACTIVITY 1
#define LED_MODE_SIGNAL_STRENGTH 2
#define LED_MODE_ASUS 3
#define LED_MODE_ALPHA 4
#define rt2x00_has_cap_external_pa(d) (rt2x00_has_cap_flag(d, CAPABILITY_EXTERNAL_PA_TX0) || rt2x00_has_cap_flag(d, CAPABILITY_EXTERNAL_PA_TX1))
#define rt2x00_eeprom_dbg(d, ...) ((void)0)
struct ieee80211_conf { int ht40, ht40_minus; };
#define conf_is_ht40(c) ((c)->ht40)
#define conf_is_ht40_minus(c) ((c)->ht40_minus)
#define conf_is_ht40_plus(c) ((c)->ht40 && !(c)->ht40_minus)
struct clk;
#define clk_get_sys(a, b) ((struct clk *)0)
#define clk_put(c) ((void)0)
#define IS_ERR(p) ((p) == 0)
#define clk_get_rate(c) 0
void *memset(void *d, int c, size_t n);        /* libc on the PC, src/rt5370/mod/mod.c in LV2 */
void *memcpy(void *d, const void *s, size_t n);
static inline void rt2800_register_multiwrite(struct rt2x00_dev *d, unsigned int o, const void *v, u32 len)
{
	const u8 *b = v;
	for (u32 i = 0; i + 4 <= len; i += 4)
		rt5370_reg_write(d, o + i, (u32)b[i] | (u32)b[i + 1] << 8 | (u32)b[i + 2] << 16 | (u32)b[i + 3] << 24);
}
int rt2800_read_eeprom(struct rt2x00_dev *d);          /* rt5370_core.c */
int rt2x00lib_set_mac_address(struct rt2x00_dev *d, u8 *mac); /* rt5370_core.c */
#define rt2800_iq_calibrate(d, ch) ((void)0)        /* RT5592 only */
#define rt2800_config_channel_rf3053(d, c, rf, i) ((void)0)   /* RF3053 only */
#define rt2800_init_rfcsr_3352(d) ((void)0)                 /* RT3352 only */

/* not used on USB RT5390 */
static inline int rt2800_drv_init_registers(struct rt2x00_dev *d) { (void)d; return 0; }
static inline int rt2800_drv_write_firmware(struct rt2x00_dev *d, const u8 *data, size_t len) { (void)d; (void)data; (void)len; return 0; }
#define modparam_watchdog 0

#endif
