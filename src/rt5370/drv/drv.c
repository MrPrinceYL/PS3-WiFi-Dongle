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

/* wake everybody in RT_SC_WAIT. A waiter counts itself before it checks gen, the notifier
 * changes gen before it reads the count (both full barriers), so no wakeup is lost; a post
 * that comes before the waiter blocks stays in the semaphore. */
static void wake(struct rt_ctx *c)
{
	u32 n = __atomic_load_n(&c->waiters, __ATOMIC_SEQ_CST);
	if (n)
		CALL3(SYM(c, SEM_POST), c->sem, n, 1);
}

static void event(struct rt_ctx *c)
{
	__atomic_fetch_add(&c->gen, 1, __ATOMIC_SEQ_CST);
	wake(c);
}

/* module a dongle needs (ID table), 0 = not ours */
static u32 dev_module(u8 *base, u32 vidpid)
{
	u32 *t = (u32 *)(base + RT_IDS_OFF);
	u32 i;

	if (!t[0])
		return vidpid == 0x148F5370 ? 1 : 0;
	for (i = 0; i < RT_IDS_MAX && t[2 * i]; i++)
		if (t[2 * i] == vidpid)
			return t[2 * i + 1];
	return 0;
}

long rt_probe(u64 dev_id, u64 *out, u8 *base)
{
	struct rt_ctx *c = ctx_of(base);
	u8 *d = (u8 *)CALL3(SYM(c, USBD_SCAN_DESC), dev_id, 0, 1); /* device descriptor */
	u32 vidpid, mod;

	c->probe_calls++;
	if (!d)
		return -1;
	vidpid = (u32)(d[9] << 24 | d[8] << 16 | d[11] << 8 | d[10]);
	c->last_vidpid = vidpid;
	mod = dev_module(base, vidpid);
	if (!mod || c->attached)
		return -1;   /* not ours, or another dongle is in use */
	d = (u8 *)CALL3(SYM(c, USBD_SCAN_DESC), dev_id, d, 4); /* first interface */
	if (!d)
		return -1;
	/* usbd's own SET_CONFIGURATION after probe failed for this dongle unless
	 * one was sent before (docs/07); send it here. */
	{
		u64 usbd = *(u64 *)SYM(c, USBD_GLOBAL);
		u64 dev = (u64)CALL2(SYM(c, USBD_FIND_DEV), usbd, dev_id);
		u32 ifn = 0, cfg = 0;
		if (dev && CALL5(SYM(c, USBD_IFACE_INFO), usbd, dev, d, &ifn, &cfg) == 0)
			c->setcfg_ret = (s32)CALL3(SYM(c, USBD_SET_CONFIG), usbd, dev, cfg);
	}
	c->dev_vidpid = vidpid;
	c->dev_mod = mod;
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
	r = (s32)CALL5(SYM(c, USBD_CONTROL), c->pipe, c->setup, buf, c->d_cb, c);
	if (r)
		return r;
	for (t = 0; t < 20000 && !c->cb_flag; t++) /* at most ~2 s */
		CALL1(SYM(c, SLEEP_US), 100);
	return c->cb_flag ? 0 : XFER_TIMEOUT;
}

long rt_attach(u64 dev_id, u8 *base)
{
	struct rt_ctx *c = ctx_of(base);

	c->attach_calls++;
	c->dev_id = (u32)dev_id;
	c->pipe = (s32)CALL2(SYM(c, USBD_OPEN_PIPE), dev_id, 0);
	if (c->pipe < 0)
		return 0;
	c->attached = 1;
	event(c);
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
	event(c);   /* the thread stops the module (must not block here) */
	return 0;
}

/* Event syscall, in the context of the calling (loader) thread. */
long rt_syscall(u64 op, u64 a, u64 b, u8 *base)
{
	struct rt_ctx *c = ctx_of(base);

	(void)b;
	if (op == RT_SC_NOTIFY) {
		event(c);
		return c->gen;
	}
	if (op != RT_SC_WAIT)
		return -22;
	__atomic_fetch_add(&c->waiters, 1, __ATOMIC_SEQ_CST);
	/* blocks on the kernel semaphore until event() posts, but returns after RT_WAIT_TICK_US
	 * at the latest: a thread that never leaves the kernel keeps its process (the XMB at
	 * power-off) from ending. The caller then checks whether it should stop and waits again. */
	s32 r = 0;
	if (__atomic_load_n(&c->gen, __ATOMIC_SEQ_CST) == (u32)a && c->sc_num && !c->quit)
		r = (s32)CALL3(SYM(c, SEM_WAIT), c->sem, RT_WAIT_TICK_US, 0);
	__atomic_fetch_sub(&c->waiters, 1, __ATOMIC_SEQ_CST);
	/* any refusal but the timeout means the calling thread is being ended (its process
	 * exits, e.g. at power-off: the kernel then refuses every wait). The caller must stop. */
	if (r && r != (s32)LV2_ETIMEDOUT)
		return -1;
	return c->gen;
}

#define SC_SHUTDOWN 379

/* Power-off and reboot (XMB, power button, webMAN) go through sys_sm_shutdown. Before
 * it runs, everything the driver added beyond the LDD is taken down, in this order:
 * the module (its threads, hooks and USB transfers), the event syscall (the plugin's
 * thread sleeping in it returns and ends), the mailbox thread. Each wait is bounded. */
static void unhook_shutdown(struct rt_ctx *c)
{
	volatile u64 *t = (volatile u64 *)SYM(c, SC_TABLE);

	if (c->off_saved && t[SC_SHUTDOWN] == (u64)c->d_off)
		t[SC_SHUTDOWN] = c->off_saved;
	c->off_saved = 0;
	sync();
}

static void unhook_syscall(struct rt_ctx *t);

long rt_shutdown(u64 a, u64 b, u64 x, u8 *base)
{
	struct rt_ctx *c = ctx_of(base);
	u32 i;

	unhook_shutdown(c);
	c->off_seen = 1;
	c->enabled = 0;               /* the mailbox thread stops the module (check_module) */
	sync();
	for (i = 0; i < 700 && c->mod_base && c->thread_state == 1; i++)
		CALL1(SYM(c, SLEEP_US), 10000);   /* up to 7 s: mod_exit retries for ~5 s */
	unhook_syscall(c);            /* waiters return RT_GONE */
	c->quit = 1;
	sync();
	for (i = 0; i < 100 && c->thread_state == 1; i++)
		CALL1(SYM(c, SLEEP_US), 10000);
	return CALL3(SYM(c, SHUTDOWN), a, b, x);
}

static void hook_shutdown(struct rt_ctx *c)
{
	volatile u64 *t = (volatile u64 *)SYM(c, SC_TABLE);

	if (t[SC_SHUTDOWN] != SYM(c, SHUTDOWN))
		return;   /* someone else owns it: leave it alone */
	c->off_saved = SYM(c, SHUTDOWN);
	sync();
	t[SC_SHUTDOWN] = (u64)c->d_off;
	sync();
}

static void hook_syscall(struct rt_ctx *c)
{
	volatile u64 *t = (volatile u64 *)SYM(c, SC_TABLE);
	u32 n;

	for (n = RT_SC_FIRST; n <= RT_SC_LAST; n++)
		if (t[n] == SYM(c, ENOSYS)) {
			c->sc_saved = SYM(c, ENOSYS);
			c->sc_num = n;
			sync();
			t[n] = (u64)c->d_sys;
			sync();
			return;
		}
}

/* before the payload goes: nobody may enter or still sleep in rt_syscall */
static void unhook_syscall(struct rt_ctx *t)
{
	volatile u64 *tab = (volatile u64 *)SYM(t, SC_TABLE);
	u32 n = t->sc_num, i;

	if (!n)
		return;
	t->sc_num = 0;   /* waiters leave their loop */
	sync();
	wake(t);
	if (tab[n] == (u64)t->d_sys)
		tab[n] = t->sc_saved;
	sync();
	for (i = 0; i < 300 && t->waiters; i++) {   /* teardown only: let them return */
		wake(t);
		CALL1(SYM(t, SLEEP_US), 10000);
	}
}

/* The kernel stops the module as soon as it no longer fits; the loader frees the block
 * (mod_stale) and starts the right one. mod_exit is safe to repeat: -16 means a USB
 * transfer still points into the module, so try again a little later. */
static void check_module(struct rt_ctx *c)
{
	u64 base = c->mod_base;

	if (!base || (c->attached && c->enabled && c->attach_calls == c->mod_attach))
		return;
	if (c->stop_due) {
		c->stop_due--;
		return;
	}
	c->mod_cmd = 0;   /* no more mailbox commands into it */
	sync();
	c->stop_ret = (s32)CALL1(((u64 *)base)[4], c);   /* mod_header.exit (header at offset 0) */
	if (c->stop_ret && ++c->stop_tries < 50) {
		c->stop_due = 50;   /* ~100 ms */
		return;
	}
	/* stopped, or never stoppable (then the block stays allocated: a late callback lands safely) */
	c->mod_base = 0;
	c->mod_slot = 0;
	if (!c->stop_ret)
		c->mod_stale = base;
	c->stop_tries = 0;
	sync();
	event(c);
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
		wake(c);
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
		check_module(c);
		if (req != m->done) {
			__asm__ volatile("lwsync" ::: "memory");
			execute(c, m);
			m->count++;
			sync();
			m->done = req;
		} else {
			CALL1(SYM(c, SLEEP_US), 2000);
		}
	}
	sync();
	c->thread_state = 2;
	CALL1(SYM(c, THREAD_EXIT), 0);
}

static void set_desc(u64 *d, u64 code, u64 toc)
{
	d[0] = code;
	d[1] = toc;
}

long payload_entry(u8 *base, u64 *stubs)
{
	struct rt_ctx *c = ctx_of(base);
	struct mbox *m;

	c->self = (u64)base;
	if (c->magic != RT_MAGIC || !SYM(c, TOC) || !SYM(c, ALLOC))
		return -1;   /* no symbol table: the loader did not resolve this firmware */
	if (c->op == RT_OP_UNREGISTER) {
		struct rt_ctx *t = (struct rt_ctx *)c->target;
		unhook_shutdown(t);
		unhook_syscall(t);
		t->unreg_ret = (s32)CALL1(SYM(c, USBD_UNREGISTER_LDD), t->ldd);
		c->result = t->unreg_ret;
		return 0;
	}
	if (c->op != RT_OP_REGISTER)
		return -1;
	m = (struct mbox *)CALL2(SYM(c, ALLOC), MB_SIZE, LV2_POOL);
	if (!m) {
		c->result = -2;
		return 0;
	}
	m->req = m->done = m->count = 0;
	c->mbox = (u64)m;
	set_desc(c->d_probe, (u64)base + stubs[0], SYM(c, TOC));
	set_desc(c->d_attach, (u64)base + stubs[1], SYM(c, TOC));
	set_desc(c->d_detach, (u64)base + stubs[2], SYM(c, TOC));
	set_desc(c->d_cb, (u64)base + stubs[3], SYM(c, TOC));
	set_desc(c->d_thread, (u64)base + stubs[4], SYM(c, TOC));
	set_desc(c->d_sys, (u64)base + stubs[5], SYM(c, TOC));
	set_desc(c->d_off, (u64)base + stubs[6], SYM(c, TOC));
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
	c->thread_ret = (s32)CALL7(SYM(c, THREAD_CREATE), &c->thread_id, c->d_thread, c,
	                           (u64)(s64)-0x1D8, 0x4000, 0, c->tname);
	if (c->thread_ret) {
		c->result = -3;
		return 0; /* nothing registered; the app frees mbox and payload */
	}
	c->reg_ret = (s32)CALL1(SYM(c, USBD_REGISTER_LDD), c->ldd);
	c->result = c->reg_ret;
	if (!c->reg_ret) {
		CALL5(SYM(c, SEM_INIT), c->sem, SYNC_PRIORITY, 0, RT_SEM_MAX, SYNC_NOT_PROCESS_SHARED);
		hook_syscall(c);   /* only now can anybody wait on the semaphore */
		hook_shutdown(c);
	}
	return 0;
}
