/*
 * WLAN kernel module: a chip backend (hw.h) with the station and the network binding,
 * loaded by the plugin or the app into a block the driver allocated, relocated for that
 * address (tools/mkmod.py) and called through the driver mailbox. Built once per backend:
 * rtmod.bin (RT5370), rtlmod.bin (RTL8192CU family).
 * Has its own TOC; kernel functions are called by OPD address.
 * This file is the platform side (os.h): usbd pipes, timing, randomness, mailbox commands.
 */
#include "../core/types.h"
#include "../drv/drv.h"
#include "mod.h"
#include "../core/hw.h"
#include "../core/wpa_crypto.h"
#include "../core/sta.h"
#include "net.h"

typedef long (*kfn5)(u64, u64, u64, u64, u64);
typedef long (*kfn3)(u64, u64, u64);
typedef long (*kfn1)(u64);
#define K1(o, a) ((kfn1)(o))((u64)(a))
#define K3(o, a, b, c) ((kfn3)(o))((u64)(a), (u64)(b), (u64)(c))
#define K5(o, a, b, c, d, e) ((kfn5)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e))
#define OPD_BULK      KSYM(USBD_BULK) /* (pipe, buf, len, cb, arg) */
#define OPD_NETALLOC  KSYM(NET_ALLOC) /* (0, size, 0) -> DMA-capable buffer */
#define OPD_NETFREE   KSYM(NET_FREE)  /* (0, ptr) */
#define OPD_SLEEP_US  KSYM(SLEEP_US)
#define OPD_USBD_OPEN_PIPE  KSYM(USBD_OPEN_PIPE)
#define OPD_USBD_CLOSE_PIPE KSYM(USBD_CLOSE_PIPE)
#define OPD_USBD_SCAN_DESC  KSYM(USBD_SCAN_DESC)
#define OPD_USBD_CONTROL    KSYM(USBD_CONTROL)

u64 lv2_sym[SYM_N];

static struct mod_state st;
struct sta mod_sta;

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

/* Closes our control pipe. usbd cancels a transfer still queued on it; its callback has
 * to run before the module may go (ctrl_busy). */
static void ctrl_close(void)
{
	if (st.cpipe >= 0)
		K1(OPD_USBD_CLOSE_PIPE, st.cpipe);
	st.cpipe = -1;
	if (st.ctrl_busy && !wait_xfer(&st.ctrl, 1000))
		st.ctrl_busy = 0;
}

static int ctrl_once(void)
{
	struct mod_xfer *x = &st.ctrl;
	if (st.ctrl_busy)
		return -16;
	if (st.cpipe < 0 && (st.cpipe = (s32)K3(OPD_USBD_OPEN_PIPE, st.ctx->dev_id, 0, 0)) < 0)
		return st.cpipe;
	x->done = 0;
	__asm__ volatile("sync" ::: "memory");
	int r = (int)K5(OPD_USBD_CONTROL, st.cpipe, st.setup, st.ctrl_buf, xfer_done, x);
	if (r)
		return r;
	st.ctrl_busy = 1;
	if (wait_xfer(x, 2000))
		return -110;
	st.ctrl_busy = 0;
	return x->result;
}

/* One failed control transfer leaves usbd's default pipe of the device failing every
 * later one at once (seen with the RTL8192CU during power-up writes). A fresh pipe
 * recovers it, so a failure closes the pipe and the transfer is tried again. */
int os_ctrl(unsigned int type, unsigned int req, unsigned int value, unsigned int index,
            void *buf, unsigned int len)
{
	struct rt_ctx *c = st.ctx;
	if (!c->attached || c->pipe < 0)
		return -19;
	if (len > sizeof st.ctrl_buf)
		return -22;
	st.setup[0] = (u8)type; st.setup[1] = (u8)req;
	st.setup[2] = (u8)(value >> 8); st.setup[3] = (u8)value;
	st.setup[4] = (u8)(index >> 8); st.setup[5] = (u8)index;
	st.setup[6] = (u8)(len >> 8); st.setup[7] = (u8)len;
	int r = 0;
	for (int t = 0; t < 4; t++) {
		if (!(type & 0x80))
			memcpy(st.ctrl_buf, buf, len);
		if (!(r = ctrl_once()))
			break;
		os_log(3, "ctrl failed, reopening", (u32)r, type << 24 | req << 16 | (value & 0xFFFF));
		ctrl_close();
		st.ctrl_reopen++;
		os_udelay(1000);
	}
	if (r)
		return r;
	if (type & 0x80)
		memcpy(buf, st.ctrl_buf, len);
	st.ctrl_ok++;
	return 0;
}

void os_udelay(unsigned int us)
{
	K1(OPD_SLEEP_US, us ? us : 1);
}

void os_log(int level, const char *what, unsigned int a, unsigned int b)
{
	static unsigned int nerr;
	if (nerr >= 8)
		return;   /* keep the first errors: what follows is mostly their consequence */
	if (level >= 3)
		nerr++;
	struct mod_log *l = &st.log[st.nlog % MOD_NLOG];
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

/* next endpoint descriptor of the device after p (0 = first) */
static u8 *next_ep(u8 *p)
{
	return (u8 *)K3(OPD_USBD_SCAN_DESC, st.ctx->dev_id, p, 5);
}

int os_endpoints(unsigned char *in_ep, unsigned char *out, int max)
{
	int n = 0;
	u8 *p = 0;
	*in_ep = 0;
	for (int i = 0; i < 16 && (p = next_ep(p)); i++) {
		if ((p[3] & 3) != 2)
			continue;   /* bulk only */
		if (p[2] & 0x80) {
			if (!*in_ep)
				*in_ep = p[2];
		} else if (n < max) {
			out[n++] = p[2] & 0x0F;
		}
	}
	return n;
}

/* opens the pipe of endpoint address ep (<0 on failure) */
static s32 open_ep(u8 ep)
{
	u8 *p = 0;
	for (int i = 0; i < 16; i++) {
		p = next_ep(p);
		if (!p || p[2] == ep)
			break;
	}
	if (!p)
		return -2;
	return (s32)K3(OPD_USBD_OPEN_PIPE, st.ctx->dev_id, p, 0);
}

/* ---- TX ring: up to MOD_NTX bulk-out transfers queue on the pipes; only a slot still in
 * flight from MOD_NTX frames ago is waited for (as rt2800usb keeps several URBs submitted) */
unsigned char *os_tx_buf(void)
{
	u32 i = st.txq_next;
	if (st.txq_busy[i]) {
		if (wait_xfer(&st.txq[i], 1000))
			return 0;
		st.txq_busy[i] = 0;
		if (st.txq[i].result)
			st.tx_last_err = st.txq[i].result;
	}
	if (!st.txq_buf[i] && !(st.txq_buf[i] = (u8 *)K3(OPD_NETALLOC, 0, OS_TXBUF, 0)))
		return 0;
	return st.txq_buf[i];
}

int os_tx_submit(unsigned int ep, unsigned int len)
{
	u32 i = st.txq_next;
	ep &= 0x0F;
	if (!st.txq_buf[i] || st.txq_busy[i] || len > OS_TXBUF)
		return -22;
	if (st.txp[ep] < 0 && (st.txp[ep] = open_ep((u8)ep)) < 0)
		return st.txp[ep];
	st.tx_pipe = st.txp[ep];
	st.txq[i].done = 0;
	__asm__ volatile("sync" ::: "memory");
	int r = (int)K5(OPD_BULK, st.txp[ep], st.txq_buf[i], len, xfer_done, &st.txq[i]);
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

/* ---- RX: one bulk read at a time (several pending reads starve TX, see CLAUDE.md) ---- */
const unsigned char *os_rx(unsigned int ep, unsigned int ms, int *len)
{
	if (st.rx_pipe < 0) {
		if ((st.rx_pipe = open_ep((u8)ep)) < 0)
			return (*len = st.rx_pipe), (const u8 *)0;
		st.rx_ep = ep;
	}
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
	if (wait_xfer(&st.rx, ms ? ms : 1))
		return (*len = -110), (const u8 *)0;  /* still pending; the next call keeps waiting on it */
	st.rx_pending = 0;
	*len = st.rx.result ? st.rx.result : st.rx.count;
	return st.rx_buf;
}

static u64 timebase(void)
{
	u64 t;
	__asm__ volatile("mftb %0" : "=r"(t));
	return t;
}

unsigned long long os_time_us(void)
{
	return timebase() / 80;   /* PS3 timebase 79.8 MHz; 0.25 % slow clock is fine for timeouts */
}

void os_random(unsigned char *buf, unsigned int n)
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
		u32 info[3] = {0, 0, 0};
		int r = hw_probe(info);
		m->a[5] = info[0];
		m->a[6] = info[1];
		m->a[7] = info[2];
		hw_get_mac(m->data);
		return r;
	}
	case MOD_RADIO:
		return hw_radio_on();
	case MOD_CHANNEL:
		return hw_set_channel(m->a[0]);
	case MOD_FILTER:
		hw_set_filter(m->a[0]);
		return 0;
	case MOD_SETMAC:
		hw_set_mac(m->data);
		return 0;
	case MOD_REG_READ:
		m->a[5] = hw_reg_read(m->a[0]);
		return 0;
	case MOD_REG_WRITE:
		hw_reg_write(m->a[0], m->a[1]);
		return 0;
	case MOD_RX: {
		unsigned int ms = m->a[0] ? m->a[0] : 1000;
		u64 end = os_time_us() + ms * 1000ULL;
		for (;;) {
			u64 now = os_time_us();
			if (now >= end)
				return -110;
			struct hw_rx f;
			if (hw_rx(&f, (unsigned int)((end - now) / 1000) + 1))
				continue;
			if (m->a[2] && (f.fc & m->a[2]) != m->a[1]) {
				st.rx_skipped++;
				continue;
			}
			u32 n = f.len < MB_MAXLEN ? f.len : MB_MAXLEN;
			memcpy(m->data, f.fr, n);
			m->a[5] = f.len;
			m->a[6] = (u32)(s32)f.rssi;
			m->a[7] = f.hl | (u32)f.dec << 16;
			return 0;
		}
	}
	case MOD_TX:
		if (m->a[0] > MB_MAXLEN)
			return -22;
		return hw_tx(m->data, m->a[0], m->a[1], (u64)m->a[2] << 32 | m->a[3]);
	case MOD_CONNECT: {
		/* data: ssid_len, ssid[32], channel, passphrase[64] (NUL terminated) */
		char pass[65];
		memcpy(pass, m->data + 34, 64);
		pass[64] = 0;
		int r = sta_connect(&mod_sta, m->data + 1, m->data[0], m->data[33], pass);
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
		return sta_send_eth(&mod_sta, m->data, m->a[0]);
	case MOD_ETH_RX: {
		int n = sta_recv_eth(&mod_sta, m->data, MB_MAXLEN, m->a[0] ? m->a[0] : 1000);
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
		hw_set_key((int)m->a[0], m->a[2], m->data, m->data + 8);
		return 0;
	case MOD_STATE:
		memcpy(m->data, &st, sizeof st < MB_MAXLEN ? sizeof st : MB_MAXLEN);
		m->a[5] = sizeof st;
		return 0;
	}
	return -2;
}

/* Called once by the plugin or app (through MB_CALL) after relocation and cache flush. */
long mod_init(struct rt_ctx *c)
{
	for (int i = 0; i < SYM_N; i++)
		lv2_sym[i] = RT_SYMS(c)[i];
	if (!KSYM(TOC))
		return -22;   /* driver without a symbol table */
	st.ctx = c;
	st.rx_pipe = -1;
	st.cpipe = -1;
	st.tx_pipe = -1;
	for (int i = 0; i < 16; i++)
		st.txp[i] = -1;
	st.hw_kind = hw_kind;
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
	ctrl_close();
	if (st.ctrl_busy)
		return -16; /* a control transfer still points at our callback */
	if (tx_flush(1000)) {
		/* closing the pipes cancels what is queued; every callback must have run */
		for (int i = 0; i < 16; i++)
			if (st.txp[i] >= 0) {
				K1(OPD_USBD_CLOSE_PIPE, st.txp[i]);
				st.txp[i] = -1;
			}
		tx_flush(1000);
	}
	for (u32 i = 0; i < MOD_NTX; i++)
		if (st.txq_busy[i])
			return -16; /* a bulk write still points at our callback */
	if (st.rx_pipe >= 0)
		K1(OPD_USBD_CLOSE_PIPE, st.rx_pipe);
	for (int i = 0; i < 16; i++)
		if (st.txp[i] >= 0)
			K1(OPD_USBD_CLOSE_PIPE, st.txp[i]);
	st.rx_pipe = st.tx_pipe = -1;
	for (int i = 0; i < 16; i++)
		st.txp[i] = -1;
	for (u32 i = 0; i < MOD_NTX; i++)
		if (st.txq_buf[i]) {
			K3(OPD_NETFREE, 0, st.txq_buf[i], 0);
			st.txq_buf[i] = 0;
		}
	if (st.rx_buf) {   /* no read pending any more (checked above) */
		K3(OPD_NETFREE, 0, st.rx_buf, 0);
		st.rx_buf = 0;
	}
	return 0;
}

__attribute__((section(".modhdr"))) const struct mod_header mod_header = {
	MOD_MAGIC, MOD_VERSION, (u64)mod_init, (u64)mod_cmd, (u64)mod_exit, (u64)&st,
};

void *memset(void *d, int c, size_t n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { u8 *p = d; const u8 *q = s; while (n--) *p++ = *q++; return d; }
int memcmp(const void *a, const void *b, size_t n)
{
	const u8 *p = a, *q = b;
	for (; n; n--, p++, q++)
		if (*p != *q)
			return *p - *q;
	return 0;
}
