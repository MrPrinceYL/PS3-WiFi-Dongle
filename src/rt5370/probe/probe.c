/*
 * rt5370 probe test payload (LV2 4.84 CEX, loaded by Cobra 0x6CE1).
 *
 * RT_OP_REGISTER: registers a kernel USB driver (LDD) that claims only
 * 148F:5370. On attach it opens the control pipe and reads a few MAC
 * registers with the rt2800usb vendor request (0xC0, 0x07 MULTI_READ).
 * Everything is recorded in struct rt_ctx for the app to read.
 * RT_OP_UNREGISTER: run as a second, temporary copy; unregisters the
 * resident driver (ctx address in target) so the app can free it.
 *
 * No TOC use: no globals, no literals, kernel calls via OPD addresses.
 */
#include "probe.h"

typedef long (*fn1)(u64);
typedef long (*fn2)(u64, u64);
typedef long (*fn3)(u64, u64, u64);
typedef long (*fn5)(u64, u64, u64, u64, u64);

#define CALL1(o, a)             ((fn1)(o))((u64)(a))
#define CALL2(o, a, b)          ((fn2)(o))((u64)(a), (u64)(b))
#define CALL3(o, a, b, c)       ((fn3)(o))((u64)(a), (u64)(b), (u64)(c))
#define CALL5(o, a, b, c, d, e) ((fn5)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e))

static inline struct rt_ctx *ctx_of(u8 *base)
{
	return (struct rt_ctx *)(base + RT_CTX_OFF);
}

long rt_probe(u64 dev_id, u64 *out, u8 *base)
{
	struct rt_ctx *c = ctx_of(base);
	u8 *d = (u8 *)CALL3(OPD_USBD_SCAN_DESC, dev_id, 0, 1); /* device descriptor */
	u32 vidpid;

	c->probe_calls++;
	c->last_dev = (u32)dev_id;
	if (!d)
		return -1;
	vidpid = (u32)(d[9] << 24 | d[8] << 16 | d[11] << 8 | d[10]);
	c->last_vidpid = vidpid;
	if (vidpid != 0x148F5370)
		return -1;
	/* usbd expects the claimed interface descriptor in *out (as jupiter does) */
	d = (u8 *)CALL3(OPD_USBD_SCAN_DESC, dev_id, d, 4);
	if (!d)
		return -1;
	*out = (u64)d;
	{
		/* diagnostics: repeat what usbd does after a successful probe */
		u64 usbd = *(u64 *)USBD_GLOBAL_PTR;
		u64 dev = (u64)CALL2(OPD_USBD_FIND_DEV, usbd, dev_id);
		u32 ifn = 0xEEEE, cfg = 0xEEEE;
		c->diag_dev = dev;
		c->diag_iface = (u64)d;
		if (dev) {
			c->diag_info_ret = (s32)CALL5(OPD_USBD_IFACE_INFO, usbd, dev, d, &ifn, &cfg);
			c->diag_ifnum = (s32)ifn;
			c->diag_cfg = (s32)cfg;
			if (c->diag_info_ret == 0)
				c->diag_setcfg_ret = (s32)CALL3(OPD_USBD_SET_CONFIG, usbd, dev, cfg);
		}
	}
	return 0;
}

void rt_xfer_done(s64 result, s64 count, struct rt_ctx *c, u8 *base)
{
	(void)base;
	c->cb_result = (s32)result;
	c->cb_count = (s32)count;
	c->cb_calls++;
	__asm__ volatile("lwsync" ::: "memory");
	c->cb_flag = 1;
}

/* Reads one 32-bit MAC register (little endian on the wire). */
static void read_reg(struct rt_ctx *c, int i, u32 addr)
{
	int t;

	c->reg_addr[i] = addr;
	c->req[0] = 0xC0;           /* vendor, device to host */
	c->req[1] = 0x07;           /* USB_MULTI_READ */
	c->req[2] = 0; c->req[3] = 0;               /* wValue  (host order, usbd swaps) */
	c->req[4] = (u8)(addr >> 8); c->req[5] = (u8)addr; /* wIndex */
	c->req[6] = 0; c->req[7] = 4;               /* wLength */
	c->buf[0] = c->buf[1] = c->buf[2] = c->buf[3] = 0xEE;
	c->cb_flag = 0;
	c->xfer_ret[i] = (s32)CALL5(OPD_USBD_CONTROL, c->pipe, c->req, c->buf, c->d_cb, c);
	if (c->xfer_ret[i])
		return;
	for (t = 0; t < 10000 && !c->cb_flag; t++) /* at most ~1 s */
		CALL1(OPD_SLEEP_US, 100);
	if (!c->cb_flag) {
		c->xfer_ret[i] = 0x7EEEEEEE; /* timeout */
		return;
	}
	c->reg_val[i] = (u32)(c->buf[3] << 24 | c->buf[2] << 16 | c->buf[1] << 8 | c->buf[0]);
}

long rt_attach(u64 dev_id, u8 *base)
{
	struct rt_ctx *c = ctx_of(base);

	c->attach_calls++;
	c->dev_id = (u32)dev_id;
	c->pipe = (s32)CALL2(OPD_USBD_OPEN_PIPE, dev_id, 0);
	if (c->pipe < 0)
		return 0;
	read_reg(c, 0, 0x1000); /* MAC_CSR0: ASIC version, 0x5390xxxx on RT5370 */
	read_reg(c, 1, 0x1004); /* MAC_SYS_CTRL */
	read_reg(c, 2, 0x0730); /* USB_DMA_CFG area (rt2800 0x02a0?) sanity */
	read_reg(c, 3, 0x7010); /* MCU/firmware status area */
	CALL1(OPD_USBD_CLOSE_PIPE, c->pipe);
	return 0;
}

long rt_detach(u64 dev_id, u8 *base)
{
	(void)dev_id;
	ctx_of(base)->detach_calls++;
	return 0;
}

static void set_desc(u64 *d, u64 code)
{
	d[0] = code;
	d[1] = LV2_TOC;
}

long payload_entry(u8 *base, u64 probe, u64 attach, u64 detach, u64 cb)
{
	struct rt_ctx *c = ctx_of(base);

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
	set_desc(c->d_probe, probe);
	set_desc(c->d_attach, attach);
	set_desc(c->d_detach, detach);
	set_desc(c->d_cb, cb);
	c->name[0] = 0x7274353337307072ULL; /* "rt5370pr" */
	c->name[1] = 0x6F62650000000000ULL; /* "obe" */
	c->ldd[0] = (u64)c->name;
	c->ldd[1] = (u64)c->d_probe;
	c->ldd[2] = (u64)c->d_attach;
	c->ldd[3] = (u64)c->d_detach;
	c->pipe = -1;
	__asm__ volatile("sync" ::: "memory");
	c->reg_ret = (s32)CALL1(OPD_USBD_REGISTER_LDD, c->ldd);
	c->result = c->reg_ret;
	return 0;
}
