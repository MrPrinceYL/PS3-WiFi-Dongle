/*
 * WLAN driver payload (LV2 4.84 CEX, loaded by Cobra 0x6CE1).
 *
 * RT_OP_REGISTER: registers a kernel USB driver for the dongles in the ID table
 * (payload + RT_IDS_OFF), allocates a mailbox block and starts a kernel thread that
 * executes mailbox commands (control transfers, module calls). One dongle at a time:
 * while one is attached, others are refused. Stops on MB_QUIT or ctx->quit.
 * RT_OP_UNREGISTER: run as a temporary copy; unregisters the resident LDD.
 *
 * No TOC use: no globals, no literals, kernel calls via OPD addresses.
 */
#include "drv.h"

typedef long (*fn1)(u64);
typedef long (*fn2)(u64, u64);
typedef long (*fn3)(u64, u64, u64);
typedef long (*fn5)(u64, u64, u64, u64, u64);
typedef long (*fn7)(u64, u64, u64, u64, u64, u64, u64);

#define CALL1(o, a)             ((fn1)(o))((u64)(a))
#define CALL2(o, a, b)          ((fn2)(o))((u64)(a), (u64)(b))
#define CALL3(o, a, b, c)       ((fn3)(o))((u64)(a), (u64)(b), (u64)(c))
#define CALL5(o, a, b, c, d, e) ((fn5)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e))
#define CALL7(o, a, b, c, d, e, f, g) \
	((fn7)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e), (u64)(f), (u64)(g))

#define XFER_TIMEOUT 0x7EEEEEEE
#define NO_DEVICE    0x7EEEEEED

static inline struct rt_ctx *ctx_of(u8 *base)
{
	return (struct rt_ctx *)(base + RT_CTX_OFF);
}

static inline void sync(void)
{
	__asm__ volatile("sync" ::: "memory");
}

/* kind of a dongle from the ID table, 0 = not ours */
static u32 dev_kind(u8 *base, u32 vidpid)
{
	u32 *t = (u32 *)(base + RT_IDS_OFF);
	u32 i;

	if (!t[0])
		return vidpid == 0x148F5370 ? RT_KIND_RT2800 : 0;
	for (i = 0; i < RT_IDS_MAX && t[2 * i]; i++)
		if (t[2 * i] == vidpid)
			return t[2 * i + 1];
	return 0;
}

long rt_probe(u64 dev_id, u64 *out, u8 *base)
{
	struct rt_ctx *c = ctx_of(base);
	u8 *d = (u8 *)CALL3(OPD_USBD_SCAN_DESC, dev_id, 0, 1); /* device descriptor */
	u32 vidpid, kind;

	c->probe_calls++;
	if (!d)
		return -1;
	vidpid = (u32)(d[9] << 24 | d[8] << 16 | d[11] << 8 | d[10]);
	c->last_vidpid = vidpid;
	kind = dev_kind(base, vidpid);
	if (!kind || c->attached)
		return -1;   /* not ours, or another dongle is in use */
	d = (u8 *)CALL3(OPD_USBD_SCAN_DESC, dev_id, d, 4); /* first interface */
	if (!d)
		return -1;
	/* usbd's own SET_CONFIGURATION after probe failed for this dongle unless
	 * one was sent before (docs/07); send it here. */
	{
		u64 usbd = *(u64 *)USBD_GLOBAL_PTR;
		u64 dev = (u64)CALL2(OPD_USBD_FIND_DEV, usbd, dev_id);
		u32 ifn = 0, cfg = 0;
		if (dev && CALL5(OPD_USBD_IFACE_INFO, usbd, dev, d, &ifn, &cfg) == 0)
			c->setcfg_ret = (s32)CALL3(OPD_USBD_SET_CONFIG, usbd, dev, cfg);
	}
	c->dev_vidpid = vidpid;
	c->dev_kind = kind;
	*out = (u64)d;
	return 0;
}

void rt_xfer_done(s64 result, s64 count, struct rt_ctx *c, u8 *base)
{
	(void)base;
	c->cb_result = (s32)result;
	c->cb_count = (s32)count;
	__asm__ volatile("lwsync" ::: "memory");
	c->cb_flag = 1;
}

/* Synchronous control transfer on the default pipe; buf must be kernel heap. */
static s32 ctrl(struct rt_ctx *c, u32 type, u32 req, u32 value, u32 index, u32 len, u8 *buf)
{
	s32 r;
	int t;

	if (!c->attached || c->pipe < 0)
		return NO_DEVICE;
	c->setup[0] = (u8)type;
	c->setup[1] = (u8)req;
	c->setup[2] = (u8)(value >> 8); c->setup[3] = (u8)value; /* host order, usbd swaps */
	c->setup[4] = (u8)(index >> 8); c->setup[5] = (u8)index;
	c->setup[6] = (u8)(len >> 8);   c->setup[7] = (u8)len;
	c->cb_flag = 0;
	sync();
	r = (s32)CALL5(OPD_USBD_CONTROL, c->pipe, c->setup, buf, c->d_cb, c);
	if (r)
		return r;
	for (t = 0; t < 20000 && !c->cb_flag; t++) /* at most ~2 s */
		CALL1(OPD_SLEEP_US, 100);
	return c->cb_flag ? 0 : XFER_TIMEOUT;
}

long rt_attach(u64 dev_id, u8 *base)
{
	struct rt_ctx *c = ctx_of(base);
	struct mbox *m = (struct mbox *)c->mbox;

	c->attach_calls++;
	c->dev_id = (u32)dev_id;
	c->pipe = (s32)CALL2(OPD_USBD_OPEN_PIPE, dev_id, 0);
	if (c->pipe < 0)
		return 0;
	c->attached = 1;
	/* MAC_CSR0 (ASIC version) as a liveness check; reuse the mailbox buffer
	 * only if the thread is idle (attach normally runs before any command) */
	if (c->dev_kind == RT_KIND_RT2800 && m && m->req == m->done && ctrl(c, 0xC0, 0x07, 0, 0x1000, 4, m->data) == 0)
		c->asic = (u32)(m->data[3] << 24 | m->data[2] << 16 | m->data[1] << 8 | m->data[0]);
	return 0;
}

long rt_detach(u64 dev_id, u8 *base)
{
	struct rt_ctx *c = ctx_of(base);

	c->detach_calls++;
	if ((u32)dev_id != c->dev_id)
		return 0;
	c->attached = 0;
	c->pipe = -1; /* usbd closes the pipes of a removed device */
	return 0;
}

static void execute(struct rt_ctx *c, struct mbox *m)
{
	u32 i, n;

	switch (m->cmd) {
	case MB_PING:
		m->ret = 0x1234;
		break;
	case MB_CTRL:
		if (m->a[4] > MB_MAXLEN) { m->ret = -1; break; }
		m->ret = ctrl(c, m->a[0], m->a[1], m->a[2], m->a[3], m->a[4], m->data);
		m->a[5] = (u32)c->cb_result;
		m->a[6] = (u32)c->cb_count;
		break;
	case MB_FWLOAD:
		if (m->a[1] > MB_MAXLEN) { m->ret = -1; break; }
		m->ret = 0;
		for (i = 0; i < m->a[1] && !m->ret; i += 64) {
			n = m->a[1] - i < 64 ? m->a[1] - i : 64;
			for (u32 k = 0; k < n; k++)
				m->data[k] = m->fw[i + k];
			m->ret = ctrl(c, 0x40, 0x06, 0, m->a[0] + i, n, m->data); /* USB_MULTI_WRITE */
			if (!m->ret && c->cb_result)
				m->ret = c->cb_result;
		}
		m->a[5] = i;
		break;
	case MB_PEEK: {
		u8 *src = (u8 *)*(u64 *)m->data;
		if (m->a[0] > MB_MAXLEN) { m->ret = -1; break; }
		for (i = 0; i < m->a[0]; i++)
			m->data[i] = src[i];
		m->ret = 0;
		break;
	}
	case MB_CALL: {
		/* development only: call any kernel function by OPD address */
		u64 *v = (u64 *)m->data;
		v[0] = (u64)CALL7(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
		m->ret = 0;
		break;
	}
	case MB_FLUSH: {
		/* Cell PPU: 128-byte lines; push data to memory, drop stale instructions */
		u64 a = *(u64 *)m->data & ~127ULL, e = *(u64 *)m->data + m->a[0];
		for (u64 p = a; p < e; p += 128)
			__asm__ volatile("dcbst 0,%0" :: "r"(p) : "memory");
		__asm__ volatile("sync" ::: "memory");
		for (u64 p = a; p < e; p += 128)
			__asm__ volatile("icbi 0,%0" :: "r"(p) : "memory");
		__asm__ volatile("sync; isync" ::: "memory");
		m->ret = 0;
		break;
	}
	case MB_QUIT:
		c->quit = 1;
		m->ret = 0;
		break;
	default:
		if (m->cmd >= MB_MODULE && c->mod_cmd)
			m->ret = (s32)CALL2(c->mod_cmd, c, m);
		else
			m->ret = -2;
	}
}

void rt_thread(struct rt_ctx *c, u8 *base)
{
	struct mbox *m = (struct mbox *)c->mbox;

	(void)base;
	c->thread_state = 1;
	while (!c->quit) {
		u32 req = m->req;
		if (req != m->done) {
			__asm__ volatile("lwsync" ::: "memory");
			execute(c, m);
			m->count++;
			sync();
			m->done = req;
		} else {
			CALL1(OPD_SLEEP_US, 2000);
		}
	}
	sync();
	c->thread_state = 2;
	CALL1(OPD_THREAD_EXIT, 0);
}

static void set_desc(u64 *d, u64 code)
{
	d[0] = code;
	d[1] = LV2_TOC;
}

long payload_entry(u8 *base, u64 *stubs)
{
	struct rt_ctx *c = ctx_of(base);
	struct mbox *m;

	c->self = (u64)base;
	if (c->magic != RT_MAGIC)
		return -1;
	if (c->op == RT_OP_UNREGISTER) {
		struct rt_ctx *t = (struct rt_ctx *)c->target;
		t->unreg_ret = (s32)CALL1(OPD_USBD_UNREGISTER_LDD, t->ldd);
		c->result = t->unreg_ret;
		return 0;
	}
	if (c->op != RT_OP_REGISTER)
		return -1;
	m = (struct mbox *)CALL2(OPD_ALLOC, MB_SIZE, LV2_POOL);
	if (!m) {
		c->result = -2;
		return 0;
	}
	m->req = m->done = m->count = 0;
	c->mbox = (u64)m;
	set_desc(c->d_probe, (u64)base + stubs[0]);
	set_desc(c->d_attach, (u64)base + stubs[1]);
	set_desc(c->d_detach, (u64)base + stubs[2]);
	set_desc(c->d_cb, (u64)base + stubs[3]);
	set_desc(c->d_thread, (u64)base + stubs[4]);
	c->name[0] = 0x7274353337306476ULL; /* "rt5370dv" */
	c->name[1] = 0;
	c->tname[0] = 0x7274353337306D62ULL; /* "rt5370mb" */
	c->tname[1] = 0;
	c->ldd[0] = (u64)c->name;
	c->ldd[1] = (u64)c->d_probe;
	c->ldd[2] = (u64)c->d_attach;
	c->ldd[3] = (u64)c->d_detach;
	c->pipe = -1;
	sync();
	c->thread_ret = (s32)CALL7(OPD_THREAD_CREATE, &c->thread_id, c->d_thread, c,
	                           (u64)(s64)-0x1D8, 0x4000, 0, c->tname);
	if (c->thread_ret) {
		c->result = -3;
		return 0; /* nothing registered; the app frees mbox and payload */
	}
	c->reg_ret = (s32)CALL1(OPD_USBD_REGISTER_LDD, c->ldd);
	c->result = c->reg_ret;
	return 0;
}
