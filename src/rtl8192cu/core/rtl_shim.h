/* Minimal Linux/mac80211 environment for the code extracted from rtl8xxxu
 * (rtl8xxxu_ext.c, GPL-2.0-only). Only the RTL8192CU/RTL8188CUS (gen1) path is used.
 * Works freestanding (PS3 kernel module) and hosted (PC syntax check). */
#ifndef RTL_SHIM_H
#define RTL_SHIM_H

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
typedef u64 __le64;
typedef u16 __be16;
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
#define __aligned(x) __attribute__((aligned(x)))
#define unlikely(x) __builtin_expect(!!(x), 0)
#define likely(x) __builtin_expect(!!(x), 1)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define BIT(n) (1UL << (n))
#define GENMASK(h, l) (((~0UL) << (l)) & (~0UL >> (8 * sizeof(long) - 1 - (h))))
#define EXPORT_SYMBOL_GPL(x)
#define __func__ __FUNCTION__
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define clamp_t(t, v, lo, hi) min_t(t, max_t(t, v, lo), hi)
#define abs(x) ((x) < 0 ? -(x) : (x))
#define EBUSY 16
#define EIO 5
#define EINVAL 22
#define ENOMEM 12
#define ENOENT 2
#define ENODEV 19
#define EAGAIN 11
#define EOPNOTSUPP 95
#define ETIMEDOUT 110
#define ENOTSUPP 524
#define ETH_ALEN 6
#define HZ 1000

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define cpu_to_le16(x) ((u16)__builtin_bswap16(x))
#define le16_to_cpu(x) ((u16)__builtin_bswap16(x))
#define cpu_to_le32(x) ((u32)__builtin_bswap32(x))
#define le32_to_cpu(x) ((u32)__builtin_bswap32(x))
#define cpu_to_le64(x) ((u64)__builtin_bswap64(x))
#else
#define cpu_to_le16(x) ((u16)(x))
#define le16_to_cpu(x) ((u16)(x))
#define cpu_to_le32(x) ((u32)(x))
#define le32_to_cpu(x) ((u32)(x))
#define cpu_to_le64(x) ((u64)(x))
#endif
#define le32_to_cpup(p) le32_to_cpu(*(p))
static inline u16 get_unaligned_le16(const void *p) { const u8 *b = p; return (u16)(b[0] | b[1] << 8); }
static inline u32 get_unaligned_le32(const void *p) { const u8 *b = p; return b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24; }

/* FIELD_GET / u32_get_bits family (linux/bitfield.h) */
#define __bf_shf(x) __builtin_ctzll(x)
#define FIELD_GET(m, v) ((typeof(m))(((v) & (m)) >> __bf_shf(m)))
#define FIELD_PREP(m, v) (((typeof(m))(v) << __bf_shf(m)) & (m))
#define u8_get_bits(v, m) ((u8)(((v) & (m)) >> __bf_shf(m)))
#define u16_get_bits(v, m) ((u16)(((v) & (m)) >> __bf_shf(m)))
#define u32_get_bits(v, m) ((u32)(((v) & (m)) >> __bf_shf(m)))
#define u32p_replace_bits(p, v, m) (*(p) = (*(p) & ~(u32)(m)) | (((u32)(v) << __bf_shf(m)) & (m)))
#define u8p_replace_bits(p, v, m) (*(p) = (u8)((*(p) & ~(m)) | (((v) << __bf_shf(m)) & (m))))
#define le32_encode_bits(v, m) cpu_to_le32(((u32)(v) << __bf_shf(m)) & (m))
#define le32_get_bits(v, m) ((le32_to_cpu(v) & (m)) >> __bf_shf(m))

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
static inline void ether_addr_copy(u8 *d, const u8 *s) { memcpy(d, s, 6); }
static inline bool is_zero_ether_addr(const u8 *a) { return !(a[0] | a[1] | a[2] | a[3] | a[4] | a[5]); }
static inline bool is_valid_ether_addr(const u8 *a) { return !(a[0] & 1) && !is_zero_ether_addr(a); }
#define sprintf(buf, ...) ((buf)[0] = 0)
#define snprintf(buf, n, ...) ((buf)[0] = 0)
#define strscpy(d, s, n) ((d)[0] = 0)

/* ---- platform hooks, implemented by the backend (rtl8192cu_core.c) ---- */
struct rtl8xxxu_priv;
u8 rtl8xxxu_read8(struct rtl8xxxu_priv *priv, u16 addr);
u16 rtl8xxxu_read16(struct rtl8xxxu_priv *priv, u16 addr);
u32 rtl8xxxu_read32(struct rtl8xxxu_priv *priv, u16 addr);
int rtl8xxxu_write8(struct rtl8xxxu_priv *priv, u16 addr, u8 val);
int rtl8xxxu_write16(struct rtl8xxxu_priv *priv, u16 addr, u16 val);
int rtl8xxxu_write32(struct rtl8xxxu_priv *priv, u16 addr, u32 val);
int rtl8xxxu_writeN(struct rtl8xxxu_priv *priv, u16 addr, u8 *buf, u16 len);
void rtl_udelay(unsigned int us);
void rtl_log(int level, const char *what, unsigned int a, unsigned int b);
#define udelay(us) rtl_udelay(us)
#define mdelay(ms) rtl_udelay((ms) * 1000)
#define msleep(ms) rtl_udelay((ms) * 1000)
#define usleep_range(a, b) rtl_udelay(a)
/* messages: level 3 errors keep their text for the module log, the rest is dropped */
#define dev_err(dev, fmt, ...) rtl_log(3, fmt, 0, 0)
#define dev_warn(dev, fmt, ...) rtl_log(2, fmt, 0, 0)
#define dev_info(dev, fmt, ...) do { } while (0)
#define dev_dbg(dev, fmt, ...) do { } while (0)
#define pr_info(fmt, ...) do { } while (0)
#define pr_debug(fmt, ...) do { } while (0)
#define WARN_ON(x) (!!(x))
#define WARN_ONCE(c, ...) (!!(c))
extern int rtl8xxxu_debug;
#define rtl8xxxu_dma_aggregation 0
#define rtl8xxxu_dma_agg_timeout (-1)
#define rtl8xxxu_dma_agg_pages (-1)

/* ---- kernel objects that only appear as struct members (single-threaded here) ---- */
typedef struct { int dummy; } spinlock_t;
struct mutex { int dummy; };
struct list_head { struct list_head *next, *prev; };
struct work_struct { int dummy; };
struct delayed_work { int dummy; };
struct sk_buff_head { int dummy; };
struct usb_anchor { int dummy; };
struct urb { int dummy; };
struct led_classdev { int dummy; };
enum led_brightness { LED_OFF = 0, LED_ON = 1, LED_FULL = 255 };
struct device { int dummy; };
struct usb_device { struct device dev; };
/* pipe_out[] keeps the bulk-out endpoint address; the backend opens the pipe for it */
#define usb_sndbulkpipe(udev, ep) ((unsigned int)(ep))
#define usb_rcvbulkpipe(udev, ep) ((unsigned int)(ep) | 0x80)
static inline void set_bit(int nr, unsigned long *a) { a[nr / 64] |= 1UL << (nr % 64); }
static inline void clear_bit(int nr, unsigned long *a) { a[nr / 64] &= ~(1UL << (nr % 64)); }
#define __ffs(x) ((unsigned long)__builtin_ctzl(x))
struct usb_interface;
struct sk_buff;
#define mutex_lock(m) do { } while (0)
#define mutex_unlock(m) do { } while (0)
#define DECLARE_BITMAP(name, bits) unsigned long name[((bits) + 63) / 64]
#define DECLARE_EWMA(name, p, w) struct ewma_##name { unsigned long internal; };

/* ---- mac80211 / cfg80211: only what the extracted code dereferences ---- */
#define IEEE80211_NUM_TIDS 16
#define IEEE80211_NUM_ACS 4
enum nl80211_band { NL80211_BAND_2GHZ, NL80211_BAND_5GHZ };
enum nl80211_chan_width { NL80211_CHAN_WIDTH_20_NOHT, NL80211_CHAN_WIDTH_20, NL80211_CHAN_WIDTH_40 };
enum nl80211_iftype { NL80211_IFTYPE_UNSPECIFIED, NL80211_IFTYPE_ADHOC, NL80211_IFTYPE_STATION,
                      NL80211_IFTYPE_AP, NL80211_IFTYPE_MONITOR = 6 };
struct ieee80211_channel { enum nl80211_band band; u16 center_freq; u16 hw_value; };
struct cfg80211_chan_def { struct ieee80211_channel *chan; enum nl80211_chan_width width; u32 center_freq1; };
struct ieee80211_conf { struct cfg80211_chan_def chandef; };
struct ieee80211_hw { void *priv; struct ieee80211_conf conf; };
struct ieee80211_hdr { __le16 frame_control, duration_id; u8 addr1[6], addr2[6], addr3[6]; __le16 seq_ctrl; };
struct ieee80211_vif;
struct rate_info { u32 flags, legacy; u8 mcs, nss, bw; };
struct ieee80211_sta;
struct ieee80211_tx_info;
struct ieee80211_rx_status;
struct ieee80211_key_conf;
#define WLAN_CIPHER_SUITE_CCMP 0x000FAC04

#include "../../../ext/linux_rtl8xxxu/regs.h"
#include "../../../ext/linux_rtl8xxxu/rtl8xxxu.h"
#endif
