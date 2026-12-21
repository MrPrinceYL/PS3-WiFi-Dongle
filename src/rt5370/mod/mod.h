/* WLAN kernel module interface (shared with the plugin, the app and tools/rtmod.py). */
#ifndef RTMOD_H
#define RTMOD_H
#define MOD_MAGIC   0x5254354D4F44ULL /* "RT5MOD" */
/* kernel addresses of this firmware, copied from the driver's symbol table by mod_init
 * (drv.h RT_SYMS_OFF, resolved by the loader); KSYM(ALLOC) etc. */
#ifndef __ASSEMBLER__
extern unsigned long long lv2_sym[];
#endif
#define KSYM(n) lv2_sym[SYM_##n]
#define MOD_VERSION 1
#define MOD_NLOG    16
#define MOD_NTX     8       /* bulk-out transfers in flight */
#define MOD_RXBUF   0x4000  /* one bulk-in transfer */

/* mailbox commands handled by the module (>= MB_MODULE) */
#define MOD_PING      0x100
#define MOD_PROBE     0x101 /* -> a5 chip, a6 rf, a7 ant, data[0..6) eeprom MAC */
#define MOD_RADIO     0x102
#define MOD_CHANNEL   0x103 /* a0 channel */
#define MOD_FILTER    0x104 /* a0 FIF_* flags */
#define MOD_SETMAC    0x105 /* data[0..6) */
#define MOD_REG_READ  0x106 /* a0 reg -> a5 */
#define MOD_REG_WRITE 0x107 /* a0 reg, a1 value */
#define MOD_RX        0x108 /* a0 timeout ms -> data = 802.11 frame, a5 length, a6 RSSI dBm, a7 header length | decrypted << 16 */
#define MOD_STATE     0x109 /* -> data = struct mod_state */
#define MOD_TX        0x10A /* data = 802.11 frame, a0 length, a1 flags (MOD_TX_*), a2/a3 CCMP packet number
                               high/low with MOD_TX_CCMP (frame without CCMP header) */
#define MOD_SETKEY    0x10B /* a0 pairwise, a2 keyidx, data = bssid[6] pad[2] key[16] */
#define MOD_CONNECT   0x10C /* data = ssid_len, ssid[32], channel, pass[64] -> data bssid, a5 aid, a6 status, a7 rssi */
#define MOD_ETH_TX    0x10D /* data = Ethernet frame, a0 length */
#define MOD_ETH_RX    0x10E /* a0 timeout ms -> data = Ethernet frame, a5 length */
#define MOD_STA       0x10F /* -> data: station state (no keys), counters at +64 */
#define MOD_NET       0x110 /* a0: 0 status -> data = struct net_state, 1 stop, 2 start, 3 packet log -> data, a5 count */
#define MOD_TX_ACK   1      /* unicast: wait for ACK / retry */
#define MOD_TX_OFDM  2      /* OFDM 6 Mbit/s instead of CCK 1 Mbit/s */
#define MOD_TX_FAST  4      /* rate chosen by the chip (RT5370: 54 Mbit/s with fallback) */
#define MOD_TX_CCMP  8      /* hardware CCMP with the pairwise key (= HW_TX_*) */
/* MOD_RX: a1 = frame-control value, a2 = mask: frames with (fc & a2) != a1 are skipped until a0 ms passed */

struct mod_header {         /* symbol mod_header, located by tools/mkmod.py */
	u64 magic, version;
	u64 init, cmd, exit;    /* OPD addresses (relocated) */
	u64 state;
};

struct mod_xfer { volatile u32 done; s32 result; s32 count; u32 pad; };
struct mod_log { s32 level; u32 a, b; char text[36]; };

struct mod_state {
	u64 magic;
	struct rt_ctx *ctx;
	u32 nlog;
	s32 rx_pipe;
	u32 rx_pending;
	s32 tx_pipe;
	u8 *rx_buf;
	struct mod_xfer ctrl, rx;
	u8 setup[8];
	struct mod_log log[MOD_NLOG];
	u8 ctrl_buf[512] __attribute__((aligned(16)));
	u8 *tx_buf;
	struct mod_xfer tx;
	u32 tx_count, rx_skipped;
	u8 *txq_buf[MOD_NTX];   /* TX ring: each slot one bulk-out transfer */
	struct mod_xfer txq[MOD_NTX];
	u32 txq_busy[MOD_NTX];
	u32 txq_next;
	s32 tx_last_err;        /* last failed completion of an asynchronous transfer */
	s32 txp[16];            /* bulk-out pipe per endpoint number, -1 = not open */
	u32 rx_ep;              /* bulk-in endpoint address */
	u32 hw_kind;            /* HW_KIND_* of the backend in this image */
	u32 ctrl_ok;            /* control transfers that succeeded (diagnosis) */
	s32 cpipe;              /* own default-control pipe, -1 = not open */
	u32 ctrl_reopen;        /* times it was reopened after a failed transfer */
	u32 ctrl_busy;          /* a timed-out transfer may still point at our callback */
};

/* network-stack binding (net.c): the station replaces the internal WLAN module */
#define NET_MAGIC 0x52544E4554ULL /* "RTNET" */
#define NET_NCMD  16
#define NET_NUNK  6
struct net_state {
	u64 magic;
	volatile u32 run;       /* 0 never started, 1 worker running, 2 worker left */
	volatile u32 quit;
	s32 boot;               /* bring-up result of boot_step: 0 = ok */
	u32 boot_step;          /* 1 attach, 2 firmware, 3 probe, 4 radio, 5 hooks, 6 running */
	u32 hooked;
	u32 rx_flag;            /* channel flag on packets we deliver (learned from TX, default 0x40) */
	u32 tx_flags;           /* OR of channel flags seen on TX */
	u32 ncmd, nev, tx_ok, tx_err, tx_drop, rx_ok, rx_drop, links, lost;
	u32 cmd_log[NET_NCMD];  /* recent EurusCom commands: cmd << 16 | (u16)extra */
	u32 cmd_idx;
	u8 mac[6];
	u8 tx_head[14];         /* Ethernet header of the last frame from the stack */
	s32 conn_ret;           /* last sta_connect result */
	u32 nbss;               /* BSS found by the last scan */
	s32 bss_rssi[4];        /* RSSI (dBm) of the first scan entries */
	u32 unknown_cmd;        /* last command answered by the generic echo */
	u32 mac_src;            /* 2 dongle EEPROM, 3 learned from the stack */
	u32 tx_foreign;         /* frames from the stack with another source MAC */
	struct { u16 cmd, plen; u8 req[20]; } unk[NET_NUNK];
	u32 tx_pktflags;        /* OR of netdev packet flags on TX */
	u32 tx_csum;            /* frames whose checksums we computed */
	u32 ev_blocked;         /* internal module's events kept from netctl */
	s32 int_disc;           /* result of 0x1037 to the internal module at bring-up */
	u32 wired_hooked;       /* unflagged (gelic-bound) packets redirected to us */
	u32 tx_wired;           /* packets that would have gone to the cable */
	u32 cable;              /* 0 unknown, 1 link down, 2 link up */
	u32 redirect;           /* cable-bound packets currently sent to the dongle */
	u32 csum_ok, csum_bad;  /* checksum self-test against frames the stack summed itself */   /* requests of commands we only echo */
	u32 shutdown_seen;      /* sys_sm_shutdown argument seen by the hook (0 = none) */
	u32 hw_tx_ok, hw_tx_retry, hw_tx_fail;   /* TX_STA_CNT0/1 summed: air frames acked, retries, given up */
	u32 rx_self, self_fc, last_deauth;      /* copies of the station counters (see sta.h) */
};
#endif
