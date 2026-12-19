/*
 * rt5370 kernel module: the RT5370 core (src/rt5370/core) running inside LV2,
 * loaded by the app into a block the development driver allocated, relocated
 * for that address (tools/mkmod.py) and called through the driver mailbox.
 * Has its own TOC; kernel functions are called by OPD address.
 */
#include "../core/linux_shim.h"
#include "../core/rt5370_core.h"
#include "../drv/drv.h"
#include "mod.h"
#include "../core/wpa_crypto.h"
#include "../core/sta.h"
#include "net.h"

typedef long (*kfn5)(u64, u64, u64, u64, u64);
typedef long (*kfn3)(u64, u64, u64);
typedef long (*kfn1)(u64);
#define K1(o, a) ((kfn1)(o))((u64)(a))
#define K3(o, a, b, c) ((kfn3)(o))((u64)(a), (u64)(b), (u64)(c))
#define K5(o, a, b, c, d, e) ((kfn5)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e))
#define OPD_BULK  K(0x33D888) /* (pipe, buf, len, cb, arg) */
#define OPD_NETALLOC K(0x320968) /* (0, size, 0) -> DMA-capable buffer */
#define OPD_NETFREE  K(0x320920) /* (0, ptr) */

static struct mod_state st;
struct rt2x00_dev mod_dev;
struct rt5370_sta mod_sta;

static void xfer_done(s64 result, s64 count, struct mod_xfer *x)
{
	x->result = (s32)result;
	x->count = (s32)count;
	__asm__ volatile("lwsync" ::: "memory");
	x->done = 1;
}

static unsigned int waited_us; /* time spent in wait_xfer, for callers with a deadline */

static int wait_xfer(struct mod_xfer *x, unsigned int ms)
{
	for (unsigned int t = 0; t < ms * 10 && !x->done; t++) {
		K1(OPD_SLEEP_US, 100);
		waited_us += 100;
	}
	return x->done ? 0 : -1;
}

int rt5370_ctrl(struct rt2x00_dev *d, unsigned int type, unsigned int req, unsigned int value,
                unsigned int index, void *buf, unsigned int len)
{
	struct rt_ctx *c = st.ctx;
	struct mod_xfer *x = &st.ctrl;
	(void)d;
	if (!c->attached || c->pipe < 0)
		return -19;
	if (len > sizeof st.ctrl_buf)
		return -22;
	st.setup[0] = (u8)type; st.setup[1] = (u8)req;
	st.setup[2] = (u8)(value >> 8); st.setup[3] = (u8)value;
	st.setup[4] = (u8)(index >> 8); st.setup[5] = (u8)index;
	st.setup[6] = (u8)(len >> 8); st.setup[7] = (u8)len;
	if (!(type & 0x80))
		memcpy(st.ctrl_buf, buf, len);
	x->done = 0;
	__asm__ volatile("sync" ::: "memory");
	int r = (int)K5(OPD_USBD_CONTROL, c->pipe, st.setup, st.ctrl_buf, xfer_done, x);
	if (r)
		return r;
	if (wait_xfer(x, 2000))
		return -110;
	if (x->result)
		return x->result;
	if (type & 0x80)
		memcpy(buf, st.ctrl_buf, len);
	return 0;
}

void rt5370_udelay(unsigned int us)
{
	K1(OPD_SLEEP_US, us ? us : 1);
}

void rt5370_log(struct rt2x00_dev *d, int level, const char *what, unsigned int a, unsigned int b)
{
	struct mod_log *l = &st.log[st.nlog % MOD_NLOG];
	(void)d;
	l->level = level;
	l->a = a;
	l->b = b;
	for (int i = 0; i < (int)sizeof l->text - 1; i++) {
		l->text[i] = what[i];
		if (!what[i])
			break;
	}
	l->text[sizeof l->text - 1] = 0;
	st.nlog++;
}

/* opens the bulk pipe of endpoint address ep (<0 on failure) */
static s32 open_ep(u8 ep)
{
	u8 *p = 0;
	for (int i = 0; i < 16; i++) {
		p = (u8 *)K3(OPD_USBD_SCAN_DESC, st.ctx->dev_id, p, 5);
		if (!p || p[2] == ep)
			break;
	}
	if (!p)
		return -2;
	return (s32)K3(OPD_USBD_OPEN_PIPE, st.ctx->dev_id, p, 0);
}

/* TX on bulk-out 0x01: TXINFO + TXWI (4 words) + frame + pad + 4-byte end pad (rt2800usb) */
static int tx_frame(const u8 *frame, unsigned int len, unsigned int flags, u32 wcid, u32 iv, u32 eiv)
{
	if (len < 10 || len > 2304)
		return -22;
	if (st.tx_pipe < 0 && (st.tx_pipe = open_ep(0x01)) < 0)
		return st.tx_pipe;
	/* asynchronous: up to MOD_NTX transfers queue on the pipe; only a slot still in flight
	 * from MOD_NTX frames ago is waited for (as rt2800usb keeps several URBs submitted) */
	u32 i = st.txq_next;
	if (st.txq_busy[i]) {
		if (wait_xfer(&st.txq[i], 1000))
			return -110;
		st.txq_busy[i] = 0;
		if (st.txq[i].result)
			st.tx_last_err = st.txq[i].result;
	}
	if (!st.txq_buf[i] && !(st.txq_buf[i] = (u8 *)K3(OPD_NETALLOC, 0, MOD_RXBUF, 0)))
		return -12;
	u8 *b = st.txq_buf[i];
	unsigned int pkt = (16 + len + 3) & ~3U;     /* TXWI + frame + pad */
	unsigned int total = 4 + pkt + 4;
	if (!(total % 512))
		total += 4;   /* high speed bulk: a full last packet would leave the device waiting */
	if (total > MOD_RXBUF)
		return -22;
	memset(b, 0, total);
	u32 txinfo = pkt | 1u << 24 /* WIV */ | 2u << 25 /* QSEL EDCA */;
	u32 w0 = 3u << 8 /* TX_OP backoff */;
	if (flags & MOD_TX_FAST)
		w0 |= 1u << 30 | 7u << 16;   /* PHYMODE OFDM, MCS 7 = 54 Mbit/s */
	else if (flags & MOD_TX_OFDM)
		w0 |= 1u << 30;              /* OFDM, MCS 0 = 6 Mbit/s */
	u32 w1 = ((flags & MOD_TX_ACK) ? 1u : 0) | 1u << 1 /* NSEQ: hw sequence */ |
	         (wcid ? (wcid & 0xFF) : 0xFFu) << 8 | (u32)len << 16 | 1u << 28 /* PACKETID */;
	u32 words[5] = {txinfo, w0, w1, iv, eiv};
	for (int w = 0; w < 5; w++)
		for (int k = 0; k < 4; k++)
			b[4 * w + k] = (u8)(words[w] >> (8 * k)); /* little endian */
	memcpy(b + 20, frame, len);
	st.txq[i].done = 0;
	__asm__ volatile("sync" ::: "memory");
	int r = (int)K5(OPD_BULK, st.tx_pipe, b, total, xfer_done, &st.txq[i]);
	if (r)
		return r;
	st.txq_busy[i] = 1;
	st.txq_next = (i + 1) % MOD_NTX;
	st.tx_count++;
	return 0;
}

/* waits for every bulk-out transfer still in flight; 0 when none is left */
static int tx_flush(unsigned int ms)
{
	int left = 0;
	for (u32 i = 0; i < MOD_NTX; i++)
		if (st.txq_busy[i]) {
			if (wait_xfer(&st.txq[i], ms))
				left++;
			else
				st.txq_busy[i] = 0;
		}
	return left;
}

/* RX endpoint 0x81: one bulk read into the DMA buffer, copied to the mailbox */
static int rx_once(struct mbox *m, unsigned int ms)
{
	if (st.rx_pipe < 0 && (st.rx_pipe = open_ep(0x81)) < 0)
		return st.rx_pipe;
	if (!st.rx_buf && !(st.rx_buf = (u8 *)K3(OPD_NETALLOC, 0, MOD_RXBUF, 0)))
		return -12;
	if (!st.rx_pending) {
		st.rx.done = 0;
		__asm__ volatile("sync" ::: "memory");
		int r = (int)K5(OPD_BULK, st.rx_pipe, st.rx_buf, MOD_RXBUF, xfer_done, &st.rx);
		if (r)
			return r;
		st.rx_pending = 1;
	}
	if (wait_xfer(&st.rx, ms))
		return -110; /* still pending; next call keeps waiting on it */
	st.rx_pending = 0;
	if (st.rx.result)
		return st.rx.result;
	unsigned int n = (unsigned int)st.rx.count;
	if (n > MB_MAXLEN)
		n = MB_MAXLEN;
	memcpy(m->data, st.rx_buf, n);
	m->a[5] = (u32)st.rx.count;
	return 0;
}

/* ---- platform hooks for the station code (core/sta.c) ---- */
static const u8 *rx_raw(unsigned int ms, int *len)
{
	if (st.rx_pipe < 0 && (st.rx_pipe = open_ep(0x81)) < 0)
		return (*len = st.rx_pipe), (const u8 *)0;
	if (!st.rx_buf && !(st.rx_buf = (u8 *)K3(OPD_NETALLOC, 0, MOD_RXBUF, 0)))
		return (*len = -12), (const u8 *)0;
	if (!st.rx_pending) {
		st.rx.done = 0;
		__asm__ volatile("sync" ::: "memory");
		int r = (int)K5(OPD_BULK, st.rx_pipe, st.rx_buf, MOD_RXBUF, xfer_done, &st.rx);
		if (r)
			return (*len = r), (const u8 *)0;
		st.rx_pending = 1;
	}
	if (wait_xfer(&st.rx, ms))
		return (*len = -110), (const u8 *)0;  /* still pending; the next call keeps waiting on it */
	st.rx_pending = 0;
	*len = st.rx.result ? st.rx.result : st.rx.count;
	return st.rx_buf;
}

const unsigned char *rt5370_rx(struct rt2x00_dev *d, unsigned int ms, int *len)
{
	(void)d;
	return rx_raw(ms ? ms : 1, len);
}

int rt5370_tx(struct rt2x00_dev *d, const unsigned char *frame, unsigned int len, unsigned int flags,
              unsigned int wcid, unsigned int iv, unsigned int eiv)
{
	(void)d;
	return tx_frame(frame, len, flags, wcid, iv, eiv);
}

static u64 timebase(void)
{
	u64 t;
	__asm__ volatile("mftb %0" : "=r"(t));
	return t;
}

unsigned long long rt5370_time_us(void)
{
	return timebase() / 80;   /* PS3 timebase 79.8 MHz; 0.25 % slow clock is fine for timeouts */
}

void rt5370_random(unsigned char *buf, unsigned int n)
{
	/* timebase jitter across USB waits plus the last received air frame, hashed */
	static u64 ctr;
	while (n) {
		u64 t[4] = {timebase(), ++ctr, (u64)st.rx.count, 0};
		K1(OPD_SLEEP_US, 1);
		t[3] = timebase();
		u8 h[20];
		const wc_u8 *p[2] = {(const wc_u8 *)t, st.rx_buf ? st.rx_buf : (const wc_u8 *)t};
		unsigned int l[2] = {sizeof t, st.rx_buf ? 64u : 0u};
		wc_sha1(p, l, 2, h);
		unsigned int c = n < 20 ? n : 20;
		memcpy(buf, h, c);
		buf += c;
		n -= c;
	}
}

long mod_cmd(struct rt_ctx *c, struct mbox *m)
{
	st.ctx = c;
	/* while the network worker owns the dongle only status commands are allowed */
	if (net_running() && m->cmd != MOD_PING && m->cmd != MOD_NET && m->cmd != MOD_STA && m->cmd != MOD_STATE)
		return -16;
	switch (m->cmd) {
	case MOD_PING:
		return 0x4D4F44; /* "MOD" */
	case MOD_NET:
		if (m->a[0] == 1)
			return net_stop();
		if (m->a[0] == 2)
			return net_start(c);
		if (m->a[0] == 4) {
			u64 st = 0;
			long r = net_cable_cfg((u64)m->a[1] << 32 | m->a[2], m->a[3], &st);
			m->a[5] = (u32)st;
			return r;
		}
		if (m->a[0] == 6) {
			net_force_redirect(m->a[1] < 10000 ? m->a[1] : 10000);
			return 0;
		}
		if (m->a[0] == 7) {
			m->a[5] = net_capture(m->a[1], m->data);
			return 0;
		}
		if (m->a[0] == 5)
			return net_inject(m->data, (u32)m->a[1] < MB_MAXLEN ? (u32)m->a[1] : MB_MAXLEN);
		if (m->a[0] == 3) {
			m->a[5] = net_plog(m->data, MB_MAXLEN);
			return 0;
		}
		memcpy(m->data, &ns, sizeof ns);
		m->a[5] = sizeof ns;
		return 0;
	case MOD_PROBE: {
		int r = rt5370_probe(&mod_dev);
		m->a[5] = (u32)mod_dev.chip.rt << 16 | mod_dev.chip.rev;
		m->a[6] = mod_dev.chip.rf;
		m->a[7] = (u32)mod_dev.default_ant.rx_chain_num << 8 | mod_dev.default_ant.tx_chain_num;
		rt5370_get_eeprom_mac(&mod_dev, m->data);
		return r;
	}
	case MOD_RADIO:
		return rt5370_enable_radio(&mod_dev);
	case MOD_CHANNEL:
		return rt5370_set_channel(&mod_dev, (int)m->a[0]);
	case MOD_FILTER:
		rt5370_set_filter(&mod_dev, m->a[0]);
		return 0;
	case MOD_SETMAC:
		rt5370_set_mac(&mod_dev, m->data);
		return 0;
	case MOD_REG_READ:
		m->a[5] = rt5370_reg_read(&mod_dev, m->a[0]);
		return 0;
	case MOD_REG_WRITE:
		rt5370_reg_write(&mod_dev, m->a[0], m->a[1]);
		return 0;
	case MOD_RX: {
		unsigned int ms = m->a[0] ? m->a[0] : 1000;
		waited_us = 0;
		for (;;) {
			unsigned int used = waited_us / 1000; /* sleep time plus a charge per frame */
			if (used >= ms)
				return -110;
			int r = rx_once(m, ms - used);
			if (r || !m->a[2])
				return r;
			/* RXINFO 4 + RXWI 16, frame control little endian */
			u32 fc = (u32)m->data[20] | (u32)m->data[21] << 8;
			if ((fc & m->a[2]) == m->a[1])
				return 0;
			st.rx_skipped++;
			waited_us += 200; /* processing a frame takes time too */
		}
	}
	case MOD_TX:
		if (m->a[0] > MB_MAXLEN)
			return -22;
		return tx_frame(m->data, m->a[0], m->a[1], m->a[2], m->a[3], m->a[4]);
	case MOD_CONNECT: {
		/* data: ssid_len, ssid[32], channel, passphrase[64] (NUL terminated) */
		char pass[65];
		memcpy(pass, m->data + 34, 64);
		pass[64] = 0;
		int r = rt5370_sta_connect(&mod_dev, &mod_sta, m->data + 1, m->data[0], m->data[33], pass);
		memset(pass, 0, sizeof pass);
		memset(m->data + 34, 0, 64);
		m->a[5] = mod_sta.aid;
		m->a[6] = mod_sta.status;
		m->a[7] = (u32)(s32)mod_sta.rssi;
		memcpy(m->data, mod_sta.bssid, 6);
		return r;
	}
	case MOD_ETH_TX:
		if (m->a[0] > MB_MAXLEN)
			return -22;
		return rt5370_sta_send_eth(&mod_dev, &mod_sta, m->data, m->a[0]);
	case MOD_ETH_RX: {
		int n = rt5370_sta_recv_eth(&mod_dev, &mod_sta, m->data, MB_MAXLEN, m->a[0] ? m->a[0] : 1000);
		m->a[5] = n > 0 ? (u32)n : 0;
		return n > 0 ? 0 : n;
	}
	case MOD_STA:
		/* station state without key material */
		memcpy(m->data, &mod_sta, 52);   /* me, bssid, ssid, ssid_len, channel, gtk_id, connected, aid, status, rssi */
		{
			u32 v[9] = {mod_sta.rx_frames, mod_sta.rx_eth, mod_sta.tx_eth, mod_sta.rekeys, (u32)(mod_sta.pn >> 32), (u32)mod_sta.pn,
			           mod_sta.rx_ucast, mod_sta.rx_undec, mod_sta.rx_mcast_ok};
			memcpy(m->data + 64, v, sizeof v);
		}
		return 0;
	case MOD_SETKEY:
		rt5370_set_key(&mod_dev, (int)m->a[0], m->a[1], m->a[2], m->data, m->data + 8);
		return 0;
	case MOD_STATE:
		memcpy(m->data, &st, sizeof st < MB_MAXLEN ? sizeof st : MB_MAXLEN);
		m->a[5] = sizeof st;
		return 0;
	}
	return -2;
}

/* Called once by the app (through MB_CALL) after relocation and cache flush. */
long mod_init(struct rt_ctx *c)
{
	st.ctx = c;
	st.rx_pipe = -1;
	st.tx_pipe = -1;
	st.magic = MOD_MAGIC;
	net_start(c);   /* the worker brings the dongle up and takes over the WLAN (net.c) */
	return 0;
}

/* Before the module is freed: nothing may still call into it. */
long mod_exit(struct rt_ctx *c)
{
	(void)c;
	if (net_stop())
		return -16; /* worker still busy: keep the module */
	if (st.rx_pending && st.rx_pipe >= 0) {
		/* closing the pipe cancels the read; its callback must have run before we go */
		K1(OPD_USBD_CLOSE_PIPE, st.rx_pipe);
		st.rx_pipe = -1;
		if (!wait_xfer(&st.rx, 1000))
			st.rx_pending = 0;
	}
	if (st.rx_pending)
		return -16; /* a bulk read still points at our callback */
	if (tx_flush(1000) && st.tx_pipe >= 0) {
		/* closing the pipe cancels what is queued; every callback must have run */
		K1(OPD_USBD_CLOSE_PIPE, st.tx_pipe);
		st.tx_pipe = -1;
		tx_flush(1000);
	}
	for (u32 i = 0; i < MOD_NTX; i++)
		if (st.txq_busy[i])
			return -16; /* a bulk write still points at our callback */
	if (st.rx_pipe >= 0)
		K1(OPD_USBD_CLOSE_PIPE, st.rx_pipe);
	if (st.tx_pipe >= 0)
		K1(OPD_USBD_CLOSE_PIPE, st.tx_pipe);
	st.rx_pipe = st.tx_pipe = -1;
	for (u32 i = 0; i < MOD_NTX; i++)
		if (st.txq_buf[i]) {
			K3(OPD_NETFREE, 0, st.txq_buf[i], 0);
			st.txq_buf[i] = 0;
		}
	return 0;
}

__attribute__((section(".modhdr"))) const struct mod_header mod_header = {
	MOD_MAGIC, MOD_VERSION, (u64)mod_init, (u64)mod_cmd, (u64)mod_exit, (u64)&st,
};

void *memset(void *d, int c, size_t n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { u8 *p = d; const u8 *q = s; while (n--) *p++ = *q++; return d; }
