/*
 * Network-stack binding: the dongle station takes the place of the internal WLAN
 * module (054C:036F) behind the LV2 jupiter_wlan driver. XMB, netctl, games and PSN
 * keep talking to "ios:net"; only the USB side of jupiter is replaced:
 *  - EurusCom commands (syscall 726 -> 0xA6C9C -> 0xB469C) are answered by the worker
 *    thread here; the answer goes into the caller's buffer and 0xA6F14 wakes it.
 *  - Module events (scan done, connected, deauth) are fed to 0xA7D90 like jupiter does.
 *  - Data: 0xA4BD8 hands frames flagged 0x40/0x20 to 0xB4914; we take them from there.
 *    Received frames become netdev packets queued exactly like jupiter's RX (0xB696C).
 * 0xB469C and 0xB4914 get a 7-instruction jump to the stubs below; removed on stop.
 * Layouts and codes: docs/05_Ghidra_LV2_Network.md, docs/06, docs/08. LV2 4.84 CEX only.
 */
#include "../core/types.h"
#include "../core/hw.h"
#include "../drv/drv.h"
#include "mod.h"
#include "../core/sta.h"
#include "net.h"

typedef long (*kfn7)(u64, u64, u64, u64, u64, u64, u64);
typedef long (*kfn3)(u64, u64, u64);
typedef long (*kfn2)(u64, u64);
typedef long (*kfn1)(u64);
#define K1(o, a) ((kfn1)(o))((u64)(a))
#define K2(o, a, b) ((kfn2)(o))((u64)(a), (u64)(b))
#define K3(o, a, b, c) ((kfn3)(o))((u64)(a), (u64)(b), (u64)(c))
#define K7(o, a, b, c, d, e, f, g) ((kfn7)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e), (u64)(f), (u64)(g))

/* LV2 4.84 CEX */
/* kernel symbols (resolved per firmware, values in comments are LV2 4.84 CEX) */
#define FN_EURUS_SEND   KSYM(EURUS_SEND)  /* 0xB469C (cmd, buf, len): jupiter's EurusCom send, hooked */
#define FN_JUP_TXQ      KSYM(JUP_TXQ)     /* 0xB4914 (pkt, chan 0x40/0x20): jupiter's TX enqueue, hooked */
#define OPD_WL_RESP     KSYM(WL_RESP)     /* 0xA6F14 (wlobj): response in wlobj->buf is complete */
#define OPD_WL_EVENT    KSYM(WL_EVENT)    /* 0xA7D90 (wlobj, ev[0x40]): queue a module event */
#define OPD_PKT_ALLOC   KSYM(PKT_ALLOC)   /* 0x11E2C4 (0, 0x620, 0) -> netdev packet */
#define OPD_PKT_FREE    KSYM(PKT_FREE)    /* 0x11DEC4 (0, pkt) */
#define OPD_PKT_ENQ     KSYM(PKT_ENQ)     /* 0x11DEBC (netdev+0x58, pkt): RX queue */
#define OPD_NETDEV_NOTE KSYM(NETDEV_NOTE) /* 0x11DB74 (netdev+0x58, flag, value) */
#define OPD_NET_ALLOC   KSYM(NET_ALLOC)   /* 0x11D27C (0, size, 0) */
#define OPD_NET_FREE    KSYM(NET_FREE)    /* 0x11CF90 (0, ptr) */
#define OPD_SLEEP_US    KSYM(SLEEP_US)
#define OPD_THREAD_CREATE KSYM(THREAD_CREATE)
#define OPD_THREAD_EXIT KSYM(THREAD_EXIT)
#define PTR_WLOBJ       KSYM(PTR_WLOBJ)   /* 0x4068A8 -> WLAN control object (a6c9c/a6f14/a7d90 argument) */
#define PTR_NETDEV      KSYM(PTR_NETDEV)  /* 0x4068B0 -> WLAN netdev */
#define INS_LD_R9_TOC   0xE9220000u /* ld r9,x(r2): first word of both hooked functions (mask 0xFFFF0000) */
#define NET_EBUSY       (-0x7FFEFFF6L)
#define JUP_EV_FWD      KSYM(JUP_EV_FWD)  /* 0xB7E30 in 0xB7E04: "b 0xA7D90", module events -> netctl */
#define INS_BLR         0x4E800020u
#define NETDEV_PORT_BR  KSYM(PORT_BR)     /* 0xA4C5C in 0xA4BD8: "bne cr7,0xA4EB8" (0x20 port, else gelic) */
#define OPD_EURUS_CMD   KSYM(EURUS_CMD)   /* 0xA21B0 (cmd, kbuf, len): path behind syscall 726 */

#define PKT_FLAGS 0x20  /* netdev packet: u64 flags, data pointer, end pointer */
#define PKT_DATA  0x30
#define PKT_END   0x38
#define PKT_SIZE  0x620

/* EurusCom codes seen from netctl (docs/06) */
#define EC_ASSOC      0x1001
#define EC_SET_BSS    0x1005
#define EC_SET_WPA    0x1019
#define EC_PREPARE    0x1025
#define EC_STATE      0x1031
#define EC_SCAN_GET   0x1033
#define EC_SCAN_START 0x1035
#define EC_DISASSOC   0x1037
#define EC_GET_MAC    0x1041
#define EC_RSSI       0x103D  /* 11 bytes; the XMB reads byte 10 = -dBm (<= 50 is 100 %, >= 90 is 1 %) */
#define EC_GET_MAC2   0x103F  /* 7 bytes: 0, MAC (webMAN's "MAC Addr" reads it this way) */
#define EC_LINK       0x1133
/* event tags/codes as 0xA7B60/0xA7804/0xA7750 dispatch them */
#define EV_TAG_WL     0x80
#define EV_TAG_LINK   0x100
#define EV_SCAN_DONE  0x02
#define EV_DEAUTH     0x04
#define EV_BEACON_LOST 0x08
#define EV_CONNECTED  0x10  /* tag 0x100: wakes the waiting 0x1001 */
#define EV_WPA_OK     0x20
#define EV_WPA_ERROR  0x40

struct net_state ns;

static struct rt_ctx *ctx;
static u64 thread_id;
static const char thread_name[] = "rt5370net";

/* one EurusCom command at a time (0xA6C9C serializes them) */
static struct { volatile u32 pending; u32 cmd; u8 *buf; u64 len; } cq;

/* frames from the stack, copied in hk_tx and sent by the worker */
#define TXN 16
struct txslot { u32 len, pflags, chan; u8 f[1536]; };
#define CAP_N 32
struct capf { u16 len, pad; u32 pflags; u8 f[1536]; };
static struct capf *cap;            /* allocated by net_start */
static volatile u32 cap_n;
static struct txslot *txr;   /* TXN slots, allocated by net_start (keeps the module small) */
static volatile u32 tx_wr, tx_rd;
static u32 tx_lock;

/* connection target from 0x1005 / 0x1019 */
static u8 tgt_ssid[32], tgt_ssid_len, tgt_ch;
static char tgt_pass[65];

#define NBSS 12
static struct scan_bss *bss;   /* NBSS entries, allocated with txr */
static u8 stack_mac[6];
static volatile u32 stack_mac_new;   /* hk_tx saw a source MAC other than ours */
static u64 rx_pkt;  /* netdev packet waiting to be filled by the next received frame */

static int memcmp(const void *a, const void *b, size_t n)
{
	const u8 *x = a, *y = b;
	for (; n; n--, x++, y++)
		if (*x != *y)
			return *x - *y;
	return 0;
}

static void put16(u8 *p, unsigned int v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { put16(p, v); put16(p + 2, v >> 16); }
static unsigned int get16(const u8 *p) { return p[0] | p[1] << 8; }
static void sync_all(void) { __asm__ volatile("sync" ::: "memory"); }

/* ---- hooks ---- */
/* Entry stubs for the patched kernel functions: switch to our TOC, call C, restore the
 * kernel TOC (direct callers do not reload r2). hk_toc_slot is filled by hooks_install. */
__asm__(
	"	.section \".text\"\n"
	"	.balign 8\n"
	"	.globl hk_toc_slot\n"
	"hk_toc_slot:\n"
	"	.quad 0\n"
	"	.globl hk_ktoc_slot\n"
	"hk_ktoc_slot:\n"   /* kernel TOC, restored on the way back */
	"	.quad 0\n"
	"	.globl hk_wired_cont\n"
	"hk_wired_cont:\n"  /* PORT_BR + 4: go on with the cable path */
	"	.quad 0\n"
	"	.globl hk_wired_port\n"
	"hk_wired_port:\n"  /* PORT_BR_TARGET + 4: the port-0x20 path after its "li r4,0x20" (checked) */
	"	.quad 0\n"
	"	.globl hk_redirect\n"
	"hk_redirect:\n"   /* nonzero: send cable-bound packets to the dongle (no cable link) */
	"	.long 0\n"
	"	.long 0\n"
	"	.globl hk_cmd_entry\n"
	"hk_cmd_entry:\n"
	"	mflr 0\n"
	"	std 0,16(1)\n"
	"	stdu 1,-128(1)\n"
	"	bl 1f\n"
	"1:	mflr 11\n"
	"	ld 2,(hk_toc_slot-1b)(11)\n"
	"	bl hk_cmd\n"
	"	nop\n"
	"	b 3f\n"
	/* patched over "bne cr7,0xA4EB8" in 0xA4BD8: in wireless mode a packet without the
	 * 0x40/0x20 port flag would go to gelic (the cable). Send it to jupiter as well, marked 0x10. */
	"	.globl hk_wired_entry\n"
	"hk_wired_entry:\n"
	"	li 4,0x20\n"
	"	bne 7,4f\n"
	"	bl 5f\n"
	"5:	mflr 12\n"
	"	lwz 12,(hk_redirect-5b)(12)\n"
	"	cmpwi 7,12,0\n"
	"	li 4,0x10\n"
	"	bne 7,4f\n"
	"	bl 6f\n"            /* keep the cable path */
	"6:	mflr 12\n"
	"	ld 12,(hk_wired_cont-6b)(12)\n"
	"	mtctr 12\n"
	"	bctr\n"
	"4:	bl 7f\n"
	"7:	mflr 12\n"
	"	ld 12,(hk_wired_port-7b)(12)\n"
	"	mtctr 12\n"
	"	bctr\n"
	"	.globl hk_tx_entry\n"
	"hk_tx_entry:\n"
	"	mflr 0\n"
	"	std 0,16(1)\n"
	"	stdu 1,-128(1)\n"
	"	bl 2f\n"
	"2:	mflr 11\n"
	"	ld 2,(hk_toc_slot-2b)(11)\n"
	"	bl hk_tx\n"
	"	nop\n"
	"3:	addi 1,1,128\n"
	"	bl 8f\n"
	"8:	mflr 11\n"
	"	ld 2,(hk_ktoc_slot-8b)(11)\n"
	"	ld 0,16(1)\n"
	"	mtlr 0\n"
	"	blr\n");
extern char hk_cmd_entry[], hk_tx_entry[], hk_wired_entry[];
extern volatile u32 hk_redirect;
long hk_cmd(u64 cmd, u64 buf, u64 len) __attribute__((used));
long hk_tx(u64 pkt, u64 chan) __attribute__((used));

static u32 saved_cmd[7], saved_tx[7], saved_ev, saved_br;

static void flush_code(u64 a, unsigned int len)
{
	for (u64 p = a & ~127ULL; p < a + len; p += 128)
		__asm__ volatile("dcbst 0,%0; sync; icbi 0,%0" :: "r"(p) : "memory");
	__asm__ volatile("sync; isync" ::: "memory");
}

static void write_code(u64 fn, const u32 *w)
{
	volatile u32 *p = (volatile u32 *)fn;
	for (int i = 1; i < 7; i++)
		p[i] = w[i];
	flush_code(fn, 28);
	p[0] = w[0];
	flush_code(fn, 28);
}

/* lis/ori/sldi/oris/ori r12 = target; mtctr r12; bctr */
static void jump_words(u32 *w, u64 t)
{
	w[0] = 0x3D800000u | (u32)(t >> 48 & 0xFFFF);
	w[1] = 0x618C0000u | (u32)(t >> 32 & 0xFFFF);
	w[2] = 0x798C07C6u;
	w[3] = 0x658C0000u | (u32)(t >> 16 & 0xFFFF);
	w[4] = 0x618C0000u | (u32)(t & 0xFFFF);
	w[5] = 0x7D8903A6u;
	w[6] = 0x4E800420u;
}

static int hooks_install(void)
{
	volatile u32 *c = (volatile u32 *)FN_EURUS_SEND, *t = (volatile u32 *)FN_JUP_TXQ;
	if ((c[0] & 0xFFFF0000u) != INS_LD_R9_TOC || c[1] != 0x7C601B78u ||
	    (t[0] & 0xFFFF0000u) != INS_LD_R9_TOC || t[1] != 0x7C661B78u)
		return -1;   /* not the code the symbol patterns describe (or already patched) */
	u64 toc;
	__asm__ volatile("mr %0,2" : "=r"(toc));
	extern u64 hk_toc_slot, hk_ktoc_slot, hk_wired_cont, hk_wired_port;
	hk_toc_slot = toc;
	hk_ktoc_slot = KSYM(TOC);
	hk_wired_cont = NETDEV_PORT_BR + 4;
	hk_wired_port = KSYM(PORT_BR_TARGET) + 4;
	flush_code((u64)&hk_toc_slot, 8);
	flush_code((u64)&hk_ktoc_slot, 24);
	u32 w[7];
	for (int i = 0; i < 7; i++) {
		saved_cmd[i] = c[i];
		saved_tx[i] = t[i];
	}
	/* the internal module keeps reporting its own link state; netctl must only hear ours */
	volatile u32 *ev = (volatile u32 *)JUP_EV_FWD;
	if ((*ev & 0xFC000003u) == 0x48000000u) {   /* "b <event forward>" */
		saved_ev = *ev;
		*ev = INS_BLR;
		flush_code(JUP_EV_FWD, 4);
		ns.ev_blocked = 1;
	}
	jump_words(w, (u64)hk_tx_entry);
	write_code(FN_JUP_TXQ, w);
	volatile u32 *br = (volatile u32 *)NETDEV_PORT_BR;
	s64 rel = (s64)((u64)hk_wired_entry - NETDEV_PORT_BR);
	if ((*br & 0xFFFF0003u) == 0x409E0000u && *(volatile u32 *)KSYM(PORT_BR_TARGET) == 0x38800020u &&
	    rel > -0x2000000 && rel < 0x2000000) {   /* "bne cr7,..." */
		saved_br = *br;
		*br = 0x48000000u | ((u32)rel & 0x03FFFFFCu);
		flush_code(NETDEV_PORT_BR, 4);
		ns.wired_hooked = 1;
	}
	jump_words(w, (u64)hk_cmd_entry);
	write_code(FN_EURUS_SEND, w);
	ns.hooked = 1;
	return 0;
}

static void hooks_remove(void)
{
	if (!ns.hooked)
		return;
	write_code(FN_EURUS_SEND, saved_cmd);
	if (ns.wired_hooked) {
		*(volatile u32 *)NETDEV_PORT_BR = saved_br;
		flush_code(NETDEV_PORT_BR, 4);
		ns.wired_hooked = 0;
	}
	write_code(FN_JUP_TXQ, saved_tx);
	if (ns.ev_blocked) {
		*(volatile u32 *)JUP_EV_FWD = saved_ev;
		flush_code(JUP_EV_FWD, 4);
		ns.ev_blocked = 0;
	}
	ns.hooked = 0;
	K1(OPD_SLEEP_US, 50000);  /* let callers already inside a stub leave it */
}

/* syscall 726 context: hand the command to the worker, answer comes through 0xA6F14 */
long hk_cmd(u64 cmd, u64 buf, u64 len)
{
	if (cq.pending || len < 12 || len > 0x1000)
		return NET_EBUSY;
	cq.cmd = (u32)cmd & 0xFFFF;
	cq.buf = (u8 *)buf;
	cq.len = len;
	sync_all();
	cq.pending = 1;
	return 0;
}

/* network TX context: copy the frame for the worker; the error return makes the caller
 * (0xA4BD8) free the packet, so ownership never leaves the stack */
long hk_tx(u64 pkt, u64 chan)
{
	const u8 *data = *(u8 **)(pkt + PKT_DATA);
	u64 len = *(u64 *)(pkt + PKT_END) - (u64)data;
	ns.tx_flags |= (u32)chan;
	if (chan == 0x10 && hk_redirect == 2) {
		u32 k = cap_n;
		if (cap && k < CAP_N && len <= sizeof cap->f) {
			cap[k].len = (u16)len;
			cap[k].pflags = (u32)*(u64 *)(pkt + PKT_FLAGS);
			memcpy(cap[k].f, data, len);
			cap_n = k + 1;
		}
		return NET_EBUSY;
	}
	if (chan == 0x10)
		ns.tx_wired++;
	else
		ns.rx_flag = (u32)chan;
	if (!mod_sta.connected || len < 14 || len > sizeof txr->f) {
		ns.tx_drop++;
		return NET_EBUSY;
	}
	while (__atomic_exchange_n(&tx_lock, 1, __ATOMIC_ACQUIRE))
		;
	u32 w = tx_wr, nx = (w + 1) % TXN;
	if (nx == tx_rd) {
		__atomic_store_n(&tx_lock, 0, __ATOMIC_RELEASE);
		ns.tx_drop++;
		return NET_EBUSY;
	}
	memcpy(txr[w].f, data, len);
	txr[w].len = (u32)len;
	txr[w].pflags = (u32)*(u64 *)(pkt + PKT_FLAGS);
	txr[w].chan = (u32)chan;
	ns.tx_pktflags |= txr[w].pflags;
	memcpy(ns.tx_head, data, 14);
	if (memcmp(data + 6, ns.mac, 6) && !(data[6] & 1)) {
		ns.tx_foreign++;
		memcpy(stack_mac, data + 6, 6);
		stack_mac_new = 1;
	}
	__asm__ volatile("lwsync" ::: "memory");
	tx_wr = nx;
	__atomic_store_n(&tx_lock, 0, __ATOMIC_RELEASE);
	return NET_EBUSY;
}

/* ---- events and replies ---- */
static void event(u32 tag, u32 code, const u8 *data, u32 dlen)
{
	static u32 seq;
	u8 ev[0x40];
	memset(ev, 0, sizeof ev);
	if (dlen > 0x2C)
		dlen = 0x2C;
	put32(ev, tag);
	put32(ev + 4, code);
	put32(ev + 8, ++seq);
	put32(ev + 0xC, dlen);
	ev[0x10] = 0x3c; ev[0x11] = 0x3c; ev[0x12] = 0x02; ev[0x13] = 0xc0;  /* as the module sends it */
	if (dlen)
		memcpy(ev + 0x14, data, dlen);
	K2(OPD_WL_EVENT, *(u64 *)PTR_WLOBJ, ev);
	ns.nev++;
}

/* response header (docs/06): cmd+1, seq, status, payload length, module tag, payload */
static void reply(u8 *b, u64 len, u32 cmd, const u8 *pl, u32 plen)
{
	if (plen > len - 12)
		plen = (u32)(len - 12);
	if (pl && pl != b + 12)
		memcpy(b + 12, pl, plen);
	put16(b, cmd + 1);
	put16(b + 4, 1);
	put16(b + 6, plen);
	b[8] = 0xdc; b[9] = 0x3c; b[10] = 0x01; b[11] = 0xc0;
}

static unsigned int quality(s8 dbm)
{
	int q = 2 * (dbm + 100);           /* -50 dBm and better = 100 % */
	return q < 0 ? 0 : q > 100 ? 100 : (unsigned int)q;
}

/* 0x1034 payload: count, then per BSS u16 size, BSSID, quality, beacon body (strongest first) */
static u32 scan_results(u8 *out, u32 room)
{
	u8 used[NBSS] = {0};
	u32 o = 1, n = 0;
	if (!room)
		return 0;
	for (u32 k = 0; k < ns.nbss; k++) {
		int best = -1;
		for (u32 i = 0; i < ns.nbss; i++)
			if (!used[i] && (best < 0 || bss[i].rssi > bss[best].rssi))
				best = (int)i;
		used[best] = 1;
		const struct scan_bss *e = &bss[best];
		u32 sz = 7 + e->blen;
		if (o + 2 + sz > room)
			continue;
		put16(out + o, sz);
		memcpy(out + o + 2, e->bssid, 6);
		out[o + 8] = (u8)quality(e->rssi);
		memcpy(out + o + 9, e->body, e->blen);
		o += 2 + sz;
		n++;
	}
	out[0] = (u8)n;
	return o;
}

static const u8 *find_ie(const u8 *p, u32 len, u8 id)
{
	for (u32 i = 0; i + 2 <= len && i + 2 + p[i + 1] <= len; i += 2 + p[i + 1])
		if (p[i] == id)
			return p + i;
	return 0;
}

static void log_cmd(u32 cmd, u32 extra)
{
	ns.cmd_log[ns.cmd_idx++ % NET_NCMD] = cmd << 16 | (extra & 0xFFFF);
	ns.ncmd++;
}

static void plog_mark(u8 dir, u32 v);

enum { ACT_NONE, ACT_SCAN, ACT_CONNECT };

static void do_scan(const u8 *ssid, u32 ssid_len, const u8 *ch, u32 nch)
{
	static const u8 all[13] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
	if (mod_sta.connected) {      /* stay on the AP's channel; only listen there */
		ch = &mod_sta.channel;
		nch = 1;
	} else if (!nch) {
		ch = all;
		nch = 13;
	}
	ns.nbss = sta_scan(ns.mac, ssid, ssid_len, ch, nch, mod_sta.connected ? 150 : 110,
	                      !mod_sta.connected, bss, NBSS);
	for (u32 i = 0; i < 4; i++)
		ns.bss_rssi[i] = i < ns.nbss ? bss[i].rssi : 0;
	u8 z = 0;
	event(EV_TAG_WL, EV_SCAN_DONE, &z, 1);
}

static void do_connect(void)
{
	if (!tgt_ch)   /* channel from the last scan when 0x1005 had none */
		for (u32 i = 0; i < ns.nbss; i++) {
			const u8 *e = find_ie(bss[i].body + 12, bss[i].blen - 12u, 0);
			if (e && e[1] == tgt_ssid_len) {
				u32 k = 0;
				while (k < tgt_ssid_len && e[2 + k] == tgt_ssid[k])
					k++;
				if (k == tgt_ssid_len)
					tgt_ch = bss[i].channel;
			}
		}
	memcpy(mod_sta.me, ns.mac, 6);
	int r = sta_connect(&mod_sta, tgt_ssid, tgt_ssid_len, tgt_ch ? tgt_ch : 1, tgt_pass);
	ns.conn_ret = r;
	plog_mark(4, r ? 0xE000 | (u32)(-r & 0xFFF) : 1);
	u8 z[4] = {0};
	if (!r) {
		tx_rd = tx_wr;   /* nothing queued from before the link */
		ns.links++;
		event(EV_TAG_LINK, EV_CONNECTED, z, 4);
		event(EV_TAG_WL, EV_WPA_OK, z, 4);
	} else {
		if (r == STA_ERR_MIC || r == STA_ERR_MSG1 || r == STA_ERR_MSG3)
			event(EV_TAG_WL, EV_WPA_ERROR, z, 4);
		event(EV_TAG_WL, EV_DEAUTH, z, 4);
	}
}

/* answers the pending command, wakes the caller, then runs the slow part (scan, join) */
static void do_cmd(void)
{
	u8 *b = cq.buf, *pl = b + 12;
	u64 len = cq.len;
	u32 cmd = cq.cmd, plen = (u32)(len - 12), act = ACT_NONE;
	u8 sc_ssid[32], sc_ssid_len = 0, sc_ch[14], sc_nch = 0;
	u8 out[16];

	switch (cmd) {
	case EC_STATE:
		memset(out, 0, 2);
		reply(b, len, cmd, out, 2);
		break;
	case EC_GET_MAC:
		reply(b, len, cmd, ns.mac, 6);
		break;
	case EC_RSSI:
		memset(out, 0, 11);
		out[10] = (u8)(mod_sta.connected && mod_sta.rssi < 0 ? -mod_sta.rssi : 100);
		reply(b, len, cmd, out, 11);
		break;
	case EC_GET_MAC2:
		out[0] = 0;
		memcpy(out + 1, ns.mac, 6);
		reply(b, len, cmd, out, 7);
		break;
	case EC_LINK:   /* 14 bytes: 1, state (2 associated, 4 not) */
		memset(out, 0, 14);
		out[0] = 1;
		out[4] = mod_sta.connected ? 2 : 4;
		reply(b, len, cmd, out, 14);
		break;
	case EC_PREPARE:
		memset(out, 0, 4);
		reply(b, len, cmd, out, 4);
		break;
	case EC_SCAN_GET:
		reply(b, len, cmd, 0, scan_results(pl, plen));
		break;
	case EC_SCAN_START:   /* 00 01 64 00 | 6 x 0 | 03 n ch[n] | SSID IE; answer = request */
		if (plen >= 12 && pl[11] <= 14 && 12u + pl[11] <= plen) {
			sc_nch = pl[11];
			memcpy(sc_ch, pl + 12, sc_nch);
			const u8 *ie = pl + 12 + sc_nch;
			if (12u + sc_nch + 2 <= plen && ie[0] == 0 && ie[1] <= 32 && 12u + sc_nch + 2 + ie[1] <= plen) {
				sc_ssid_len = ie[1];
				memcpy(sc_ssid, ie + 2, sc_ssid_len);
			}
		}
		reply(b, len, cmd, pl, plen);
		act = ACT_SCAN;
		break;
	case EC_SET_BSS:      /* 00 00 02 00 | BSSID | capability | IEs (DS, SSID, rates) */
		if (plen >= 12) {
			const u8 *ie = find_ie(pl + 12, plen - 12, 0), *ds = find_ie(pl + 12, plen - 12, 3);
			if (ie && ie[1] <= 32) {
				tgt_ssid_len = ie[1];
				memcpy(tgt_ssid, ie + 2, tgt_ssid_len);
			}
			tgt_ch = ds && ds[1] >= 1 && ds[2] >= 1 && ds[2] <= 14 ? ds[2] : 0;
		}
		reply(b, len, cmd, pl, plen);
		break;
	case EC_SET_WPA:      /* 01 01 00 | passphrase[64] | group, pairwise, AKM suites */
		memset(tgt_pass, 0, sizeof tgt_pass);
		if (plen >= 67)
			for (int i = 0; i < 64 && pl[3 + i]; i++)
				tgt_pass[i] = (char)pl[3 + i];
		reply(b, len, cmd, pl, plen);
		break;
	case EC_ASSOC:
		reply(b, len, cmd, pl, plen);
		act = ACT_CONNECT;
		break;
	case EC_DISASSOC:
		sta_disconnect(&mod_sta);
		reply(b, len, cmd, pl, plen);
		break;
	default:              /* acknowledge anything else unchanged */
		ns.unknown_cmd = cmd;
		for (u32 i = 0; i < NET_NUNK; i++)
			if (ns.unk[i].cmd == cmd || !ns.unk[i].cmd) {
				ns.unk[i].cmd = cmd;
				ns.unk[i].plen = (u16)plen;
				memcpy(ns.unk[i].req, pl, plen < sizeof ns.unk[i].req ? plen : sizeof ns.unk[i].req);
				break;
			}
		reply(b, len, cmd, pl, plen);
		break;
	}
	log_cmd(cmd, plen);
	if (cmd != EC_STATE && cmd != 0x103D)
		plog_mark(3, cmd);
	sync_all();
	cq.pending = 0;
	K1(OPD_WL_RESP, *(u64 *)PTR_WLOBJ);   /* b must not be touched after this */
	if (act == ACT_SCAN)
		do_scan(sc_ssid, sc_ssid_len, sc_ch, sc_nch);
	else if (act == ACT_CONNECT)
		do_connect();
}

/* ---- data ---- */
/* one's-complement sum over n bytes (big endian words) */
static u32 csum_add(u32 sum, const u8 *p, u32 n)
{
	for (; n > 1; p += 2, n -= 2)
		sum += (u32)p[0] << 8 | p[1];
	if (n)
		sum += (u32)p[0] << 8;
	return sum;
}

static u16 csum_fold(u32 sum)
{
	while (sum >> 16)
		sum = (sum & 0xFFFF) + (sum >> 16);
	return (u16)~sum;
}

/* For cable-bound frames the stack leaves checksums to gelic: packet flag 2 = IPv4 header,
 * 8 = TCP, 4 = UDP (0xA4BD8 turns them into descriptor commands). The RT5370 has no such
 * offload, so they are computed here. The stack's partial value in the L4 field is ignored. */
static void tx_checksum(u8 *f, u32 len, u32 pflags)
{
	if (!(pflags & 0xE) || len < 34 || f[12] != 0x08 || f[13] != 0x00)
		return;
	u8 *ip = f + 14;
	u32 ihl = (ip[0] & 0xF) * 4, tot = (u32)ip[2] << 8 | ip[3];
	if ((ip[0] >> 4) != 4 || ihl < 20 || tot < ihl || 14 + tot > len)
		return;
	ip[10] = ip[11] = 0;
	u16 c = csum_fold(csum_add(0, ip, ihl));
	ip[10] = (u8)(c >> 8); ip[11] = (u8)c;
	ns.tx_csum++;
	if (!(pflags & 0xC) || ((ip[6] & 0x3F) | ip[7]))
		return;   /* no L4 request, or a fragment: the transport header is not (only) here */
	u8 *l4 = ip + ihl;
	u32 l4len = tot - ihl, off;
	if (ip[9] == 6 && l4len >= 20)
		off = 16;
	else if (ip[9] == 17 && l4len >= 8)
		off = 6;
	else
		return;
	l4[off] = l4[off + 1] = 0;
	u32 sum = csum_add(0, ip + 12, 8) + ip[9] + l4len;   /* pseudo header */
	c = csum_fold(csum_add(sum, l4, l4len));
	if (ip[9] == 17 && !c)
		c = 0xFFFF;
	l4[off] = (u8)(c >> 8); l4[off + 1] = (u8)c;
}

/* packet log for diagnosis: protocol, ports and size only, no payload */
#define PLOG_N 32
struct plog { u8 dir, proto; u16 len, type, sport, dport; u8 tflags, bcast; u32 ms; };
static struct plog plog[PLOG_N];
static u32 plog_n;

static void plog_add(u8 dir, const u8 *f, u32 len)
{
	if (dir == 2 && (f[0] & 1) && !(len >= 14 && f[12] == 0x08 && f[13] == 0x06))
		return;   /* received broadcast/multicast other than ARP: too many to keep */
	struct plog *e = &plog[plog_n++ % PLOG_N];
	memset(e, 0, sizeof *e);
	e->dir = dir;
	e->len = (u16)len;
	e->bcast = f[0] & 1;
	e->ms = (u32)(os_time_us() / 1000);
	if (len < 14)
		return;
	e->type = (u16)(f[12] << 8 | f[13]);
	if (e->type == 0x0806 && len >= 42) {   /* op, sender IP low bytes, target IP low bytes */
		e->tflags = f[21];
		e->sport = (u16)(f[30] << 8 | f[31]);
		e->dport = (u16)(f[40] << 8 | f[41]);
		e->proto = (u8)(f[28] | f[29] | f[30] | f[31] ? 1 : 0);   /* sender IP set */
	}
	if (e->type == 0x0800 && len >= 34) {
		const u8 *ip = f + 14, *l4 = ip + (ip[0] & 0xF) * 4;
		e->proto = ip[9];
		if ((ip[9] == 6 || ip[9] == 17) && l4 + 14 <= f + len) {
			e->sport = (u16)(l4[0] << 8 | l4[1]);
			e->dport = (u16)(l4[2] << 8 | l4[3]);
			if (ip[9] == 6)
				e->tflags = l4[13];
		} else if (ip[9] == 1) {
			e->sport = l4[0];   /* ICMP type */
		}
	}
}

/* marks a EurusCom command (dir 3, sport = code) or a link change (dir 4, sport = state) */
static void plog_mark(u8 dir, u32 v)
{
	struct plog *e = &plog[plog_n++ % PLOG_N];
	memset(e, 0, sizeof *e);
	e->dir = dir;
	e->sport = (u16)v;
	e->ms = (u32)(os_time_us() / 1000);
}

/* gelic (cable) link: lv1_net_control(bus, dev, GET_ETH_PORT_STATUS, port), bit 0 = link up,
 * with the netdev and port as 0xA3BC0 uses them */
static u64 gl_obj;
static u32 gl_port;
static u32 gl_seen_up;              /* only trust "down" after the link was seen up once */
static u64 redirect_force_until;    /* diagnosis: capture cable-bound frames (not sent) */

static long hv_net_control(u64 bus, u64 dev, u64 code, u64 a1, u64 *v1)
{
	register u64 r3 __asm__("r3") = bus, r4 __asm__("r4") = dev, r5 __asm__("r5") = code,
	                 r6 __asm__("r6") = a1, r7 __asm__("r7") = 0, r8 __asm__("r8") = 0;
	register u64 r11 __asm__("r11") = 194;
	__asm__ volatile("sc 1" : "+r"(r3), "+r"(r4), "+r"(r5), "+r"(r6), "+r"(r7), "+r"(r8), "+r"(r11)
	                 :: "r0", "r9", "r10", "r12", "cr0", "memory");
	*v1 = r4;
	return (long)r3;
}

/* 1 link up, 0 down, -1 unknown */
static int cable_link(void)
{
	if (!gl_obj) {
		u64 nd = *(u64 *)PTR_NETDEV;
		if (!nd)
			return -1;
		gl_obj = nd;
		gl_port = *(u32 *)(nd + 0x12C);
	}
	u64 v = 0;
	if (hv_net_control(*(u64 *)(gl_obj + 0x10), *(u64 *)(gl_obj + 8), 2, gl_port, &v))
		return -1;
	if (v & 1)
		gl_seen_up = 1;
	return gl_seen_up ? (int)(v & 1) : -1;
}

static void redirect_update(void)
{
	int l = cable_link();
	ns.cable = (u32)(l + 1);   /* 0 unknown, 1 down, 2 up */
	if (os_time_us() < redirect_force_until)
		hk_redirect = mod_sta.connected ? 2 : 0;
	else
		hk_redirect = (u32)(mod_sta.connected && l == 0);
	ns.redirect = hk_redirect;
}

/* MOD_NET op 4: read the port status for any object/port (diagnosis) */
long net_cable_cfg(u64 obj, u64 port, u64 *status)
{
	u64 v = 0;
	long r = hv_net_control(*(u64 *)(obj + 0x10), *(u64 *)(obj + 8), 2, port, &v);
	*status = v;
	return r;   /* probe only: never changes what redirect_update uses */
}

/* MOD_NET op 6: for ms milliseconds capture cable-bound frames instead of any sending */
void net_force_redirect(u32 ms)
{
	cap_n = 0;
	redirect_force_until = os_time_us() + (u64)ms * 1000;
	hk_redirect = mod_sta.connected ? 2 : 0;
}

/* MOD_NET op 7: copy captured frame k (u16 len, u16 0, u32 pflags, frame) */
u32 net_capture(u32 k, u8 *out)
{
	if (!cap || k >= cap_n || k >= CAP_N)
		return 0;
	memcpy(out, &cap[k], sizeof *cap);
	return cap_n;
}

/* MOD_NET op 5: hand a frame to the stack as if received over the air (inbound test) */
long net_inject(const u8 *f, u32 len)
{
	u64 p = (u64)K3(OPD_PKT_ALLOC, 0, PKT_SIZE, 0);
	if (!p)
		return -12;
	u8 *data = *(u8 **)(p + PKT_DATA);
	memcpy(data, f, len);
	*(u64 *)(p + PKT_END) = (u64)data + len;
	*(u64 *)(p + PKT_FLAGS) |= ns.rx_flag;
	plog_add(6, data, len);
	u64 nd = *(u64 *)PTR_NETDEV;
	K2(OPD_PKT_ENQ, nd + 0x58, p);
	K3(OPD_NETDEV_NOTE, nd + 0x58, 0x10000, 0);
	return 0;
}

static void tx_drain(void)
{
	while (tx_rd != tx_wr) {
		__asm__ volatile("lwsync" ::: "memory");
		u32 i = tx_rd;
		tx_checksum(txr[i].f, txr[i].len, txr[i].pflags);
		plog_add(txr[i].chan == 0x10 ? 5 : 1, txr[i].f, txr[i].len);
		if (mod_sta.connected && !sta_send_eth(&mod_sta, txr[i].f, txr[i].len))
			ns.tx_ok++;
		else
			ns.tx_err++;
		tx_rd = (i + 1) % TXN;
	}
}

static void rx_poll(unsigned int ms)
{
	if (!rx_pkt && !(rx_pkt = (u64)K3(OPD_PKT_ALLOC, 0, PKT_SIZE, 0))) {
		ns.rx_drop++;
		K1(OPD_SLEEP_US, 1000);
		return;
	}
	u8 *data = *(u8 **)(rx_pkt + PKT_DATA);
	int n = sta_recv_eth(&mod_sta, data, PKT_SIZE, ms);
	if (n > 0) {
		plog_add(2, data, (u32)n);
		*(u64 *)(rx_pkt + PKT_END) = (u64)data + (u64)n;
		*(u64 *)(rx_pkt + PKT_FLAGS) |= ns.rx_flag;
		u64 nd = *(u64 *)PTR_NETDEV;
		K2(OPD_PKT_ENQ, nd + 0x58, rx_pkt);
		K3(OPD_NETDEV_NOTE, nd + 0x58, 0x10000, 0);
		rx_pkt = 0;
		ns.rx_ok++;
	} else if (n == -104) {   /* deauthenticated / disassociated by the AP */
		u8 z[4] = {0};
		ns.lost++;
		plog_mark(4, 0);
		event(EV_TAG_WL, EV_DEAUTH, z, 4);
		event(EV_TAG_WL, EV_BEACON_LOST, z, 4);
	}
}

/* air statistics of the chip (clear on read) */
static void air_stats(void)
{
	u32 ok = 0, retry = 0, fail = 0;
	hw_stats(&ok, &retry, &fail);
	ns.hw_tx_fail += fail;
	ns.hw_tx_ok += ok;
	ns.hw_tx_retry += retry;
	ns.rx_self = sta_rx_self;
	ns.self_fc = sta_self_fc;
	ns.last_deauth = sta_last_deauth;
}

/* ---- worker ---- */
static int bring_up(void)
{
	int r;
	ns.boot_step = 1;
	for (int i = 0; !(ctx->attached && ctx->pipe >= 0); i++) {
		if (ns.quit || i == 150)
			return -19;
		K1(OPD_SLEEP_US, 100000);
	}
	ns.boot_step = 2;
	if ((r = hw_firmware(((struct mbox *)ctx->mbox)->fw, 4096)))
		return r;
	ns.boot_step = 3;
	u32 info[3];
	if ((r = hw_probe(info)))
		return r;
	ns.boot_step = 4;
	if ((r = hw_radio_on()))
		return r;
	/* The stack sends with the internal module's MAC; hk_tx learns it from the first frame
	 * and the worker then rejoins with it (the AP only accepts the address we joined with). */
	hw_get_mac(ns.mac);
	ns.mac_src = 2;
	{   /* the stack's own address (netdev+0x3A, set at boot from the hardware) */
		const u8 *m = (const u8 *)(*(u64 *)PTR_NETDEV + 0x3A);
		if (*(u64 *)PTR_NETDEV && !(m[0] & 1) && (m[0] | m[1] | m[2] | m[3] | m[4] | m[5])) {
			memcpy(ns.mac, m, 6);
			ns.mac_src = 4;
		}
	}
	hw_set_mac(ns.mac);
	hw_set_filter(HW_FIF_ALLMULTI);   /* multicast for the stack (mDNS, SSDP, games) */
	/* take the internal module off the AP: it would hold the same MAC the stack uses */
	static u8 q[0x18] __attribute__((aligned(8)));
	memset(q, 0, sizeof q);
	ns.int_disc = (s32)K3(OPD_EURUS_CMD, EC_DISASSOC, q, 13);
	ns.boot_step = 5;
	if ((r = hooks_install()))
		return r;
	ns.boot_step = 6;
	struct mb_link *lk = &((struct mbox *)ctx->mbox)->link;
	if (lk->magic == MB_LINK_MAGIC) {
		/* the module before us was joined: join the same network again, the stack keeps
		 * its link (no events, so the XMB shows no connection error) */
		lk->magic = 0;
		tgt_ssid_len = lk->ssid_len;
		memcpy(tgt_ssid, lk->ssid, sizeof tgt_ssid);
		memcpy(tgt_pass, lk->pass, sizeof tgt_pass);
		tgt_ch = lk->channel;
		memset(lk, 0, sizeof *lk);
		memcpy(mod_sta.me, ns.mac, 6);
		if (!(ns.conn_ret = sta_connect(&mod_sta, tgt_ssid, tgt_ssid_len, tgt_ch ? tgt_ch : 1, tgt_pass))) {
			ns.links++;
			return 0;
		}
	}
	{   /* "link lost": netctl then scans and joins again, now through the dongle */
		u8 z[4] = {0};
		event(EV_TAG_WL, EV_DEAUTH, z, 4);
		event(EV_TAG_WL, EV_BEACON_LOST, z, 4);
	}
	return 0;
}

static void net_thread(u64 arg)
{
	u64 last_link = 0;
	(void)arg;
	ns.boot = bring_up();
	while (!ns.quit) {
		if (ns.boot) {
			K1(OPD_SLEEP_US, 20000);
			continue;
		}
		if (cq.pending) {
			__asm__ volatile("lwsync" ::: "memory");
			do_cmd();
		}
		if (stack_mac_new) {
			/* the AP only accepts the address we joined with: take the stack's MAC, rejoin */
			stack_mac_new = 0;
			memcpy(ns.mac, stack_mac, 6);
			ns.mac_src = 3;
			hw_set_mac(ns.mac);
			if (mod_sta.connected) {
				sta_disconnect(&mod_sta);
				do_connect();
			}
		}
		if (os_time_us() - last_link > 500000) {
			last_link = os_time_us();
			redirect_update();
			air_stats();
			hw_link(mod_sta.connected ? mod_sta.rssi : 0);
		}
		tx_drain();
		if (mod_sta.connected)
			rx_poll(tx_rd != tx_wr ? 1 : 2);   /* frames waiting to go out: listen only briefly */
		else
			K1(OPD_SLEEP_US, 2000);
	}
	hooks_remove();
	if (mod_sta.connected) {
		struct mb_link *lk = &((struct mbox *)ctx->mbox)->link;
		memset(lk, 0, sizeof *lk);
		lk->ssid_len = tgt_ssid_len;
		lk->channel = mod_sta.channel;
		memcpy(lk->ssid, tgt_ssid, sizeof tgt_ssid);
		memcpy(lk->pass, tgt_pass, sizeof tgt_pass);
		sync_all();
		lk->magic = MB_LINK_MAGIC;
		sta_disconnect(&mod_sta);
	}
	if (rx_pkt) {
		K2(OPD_PKT_FREE, 0, rx_pkt);
		rx_pkt = 0;
	}
	K2(OPD_NET_FREE, 0, txr);
	K2(OPD_NET_FREE, 0, bss);
	if (cap)
		K2(OPD_NET_FREE, 0, cap);
	txr = 0;
	bss = 0;
	cap = 0;
	sync_all();
	ns.run = 2;
	K1(OPD_THREAD_EXIT, 0);
}

int net_start(struct rt_ctx *c)
{
	if (ns.run == 1)
		return -16;
	ctx = c;
	memset(&ns, 0, sizeof ns);
	ns.magic = NET_MAGIC;
	ns.rx_flag = 0x20;   /* the port the stack sends on (learned again from TX) */
	cq.pending = 0;
	tx_wr = tx_rd = 0;
	txr = (struct txslot *)K3(OPD_NET_ALLOC, 0, TXN * sizeof *txr, 0);
	bss = (struct scan_bss *)K3(OPD_NET_ALLOC, 0, NBSS * sizeof *bss, 0);
	cap = (struct capf *)K3(OPD_NET_ALLOC, 0, CAP_N * sizeof *cap, 0);
	if (!txr || !bss) {
		K2(OPD_NET_FREE, 0, txr);
		K2(OPD_NET_FREE, 0, bss);
		if (cap)
			K2(OPD_NET_FREE, 0, cap);
		txr = 0;
		bss = 0;
		cap = 0;
		return -12;
	}
	ns.run = 1;   /* before the thread exists, so a net_stop right away waits for it */
	sync_all();
	int r = (int)K7(OPD_THREAD_CREATE, &thread_id, net_thread, 0, (u64)(s64)-0x1D8, 0x8000, 0, thread_name);
	if (r) {
		ns.run = 0;
		K2(OPD_NET_FREE, 0, txr);
		K2(OPD_NET_FREE, 0, bss);
		if (cap)
			K2(OPD_NET_FREE, 0, cap);
		txr = 0;
		bss = 0;
		cap = 0;
	}
	return r;
}

/* 0 once the worker has left (hooks removed), -16 if it is still busy */
int net_stop(void)
{
	if (ns.run != 1)
		return 0;
	ns.quit = 1;
	for (int i = 0; i < 100 && ns.run == 1; i++)
		K1(OPD_SLEEP_US, 50000);
	if (ns.run == 1)
		return -16;
	K1(OPD_SLEEP_US, 20000);   /* the worker is still returning from its exit call */
	return 0;
}

/* copies the packet log (oldest first) to out; returns the number of entries */
u32 net_plog(u8 *out, u32 room)
{
	u32 n = plog_n < PLOG_N ? plog_n : PLOG_N, k = 0;
	for (u32 i = plog_n - n; i < plog_n && (k + 1) * sizeof *plog <= room; i++, k++)
		memcpy(out + k * sizeof *plog, &plog[i % PLOG_N], sizeof *plog);
	return k;
}

int net_running(void)
{
	return ns.run == 1;
}
