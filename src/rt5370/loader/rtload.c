/* Loader of the USB WLAN driver (rtload.h). PPU user space: lv2 syscalls 6/7 (peek/poke),
 * Cobra syscall 8 (payloads), the driver mailbox and its event syscall. */
#include <string.h>
#include <stdio.h>
#include <malloc.h>
#include <stddef.h>
#include <ppu-lv2.h>
#include <sys/file.h>
#include <sys/systime.h>
#include "rtload.h"

#define SC8_RUN_PAYLOAD_DYNAMIC    0x6CE1
#define SC8_UNLOAD_PAYLOAD_DYNAMIC 0x6CE3
#define MODIMG_MAGIC 0x52544D4F44494D47ULL /* "RTMODIMG" */
struct modimg { u64 magic; u32 img_size, mem_size, nrel, header_off, meta_off, meta_size; };
#define CTX(L) ((L)->res + RT_CTX_OFF)
#define F(field) offsetof(struct rt_ctx, field)

/* ---- lv2 ---- */
u64 rt_peek(u64 a)
{
	lv2syscall1(6, a);
	return_to_user_prog(u64);
}

void rt_poke(u64 a, u64 v)
{
	lv2syscall2(7, a, v);
}

static int lv2_addr_ok(u64 a)
{
	return a >= 0x8000000000000000ULL && a < 0x8000000010000000ULL && !(a & 7);
}

static s64 run_payload(void *buf, u64 size, u64 *residence)
{
	lv2syscall4(8, SC8_RUN_PAYLOAD_DYNAMIC, (u64)buf, size, (u64)residence);
	return_to_user_prog(s64);
}

static void unload_payload(u64 residence)
{
	lv2syscall2(8, SC8_UNLOAD_PAYLOAD_DYNAMIC, residence);
}

static s64 sc_driver(u32 num, u64 op, u64 a)
{
	lv2syscall3(num, op, a, 0);
	return_to_user_prog(s64);
}

void rt_peek_ctx(u64 ctx, struct rt_ctx *c)
{
	for (u64 o = 0; o < sizeof *c; o += 8)
		((u64 *)c)[o / 8] = rt_peek(ctx + o);
}

u64 rt_uptime_s(void)
{
	u64 tb;
	__asm__ volatile("mftb %0" : "=r"(tb));
	return tb / 79800000ULL;   /* timebase runs from power-on */
}

/* ---- files ---- */
long rt_file_read(const char *path, void *buf, u64 off, u64 len)
{
	s32 fd;
	u64 n = 0, pos;
	if (sysLv2FsOpen(path, SYS_O_RDONLY, &fd, 0, NULL, 0))
		return -1;
	if (off && sysLv2FsLSeek64(fd, off, 0, &pos)) {
		sysLv2FsClose(fd);
		return -1;
	}
	s32 r = sysLv2FsRead(fd, buf, len, &n);
	sysLv2FsClose(fd);
	return r ? -1 : (long)n;
}

void rt_file_write(const char *path, const void *buf, u64 len)
{
	s32 fd;
	u64 n;
	if (sysLv2FsOpen(path, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &fd, 0666, NULL, 0))
		return;
	sysLv2FsWrite(fd, buf, len, &n);
	sysLv2FsClose(fd);
}

int rt_enabled_file(void)
{
	char c = '1';
	rt_file_read(RT_ENABLED, &c, 0, 1);
	return c != '0';
}

void rt_set_enabled_file(int on)
{
	rt_file_write(RT_ENABLED, on ? "1" : "0", 1);
}

/* ---- driver mailbox (same protocol as tools/rtctl.py) ---- */
static int mb_cmd(u64 mb, u32 cmd, u32 a0, const u64 *data, int nd)
{
	u32 seq = (u32)rt_peek(mb);
	if ((u32)(rt_peek(mb) >> 32) != seq)
		return -100;   /* a command is still running */
	for (int i = 0; i < nd; i++)
		rt_poke(mb + MB_DATA + 8 * i, data[i]);
	rt_poke(mb + 8, (u64)cmd << 32);
	rt_poke(mb + 0x10, (u64)a0 << 32);   /* a0, a1 */
	for (int i = 1; i < 4; i++)
		rt_poke(mb + 0x10 + 8 * i, 0);
	rt_poke(mb, (u64)(seq + 1) << 32 | seq);
	for (int t = 0; t < 2000; t++) {
		if ((u32)rt_peek(mb) == seq + 1)
			return (s32)(u32)rt_peek(mb + 8);
		sysUsleep(5000);
	}
	return -101;
}

static u64 mb_call(u64 mb, u64 opd, u64 a0, u64 a1, int *err)
{
	u64 v[8] = {opd, a0, a1, 0, 0, 0, 0, 0};
	*err = mb_cmd(mb, MB_CALL, 0, v, 8);
	return *err ? 0 : rt_peek(mb + MB_DATA);
}

/* ---- module images ("depmod") ---- */
static int read_meta(struct rt_mod *m)
{
	struct modimg h;
	if (rt_file_read(m->path, &h, 0, sizeof h) != sizeof h || h.magic != MODIMG_MAGIC ||
	    h.meta_size < 68 || h.meta_size > 68 + 4 * 255)
		return -1;
	u8 meta[68 + 4 * 255];
	if (rt_file_read(m->path, meta, h.meta_off, h.meta_size) != (long)h.meta_size)
		return -1;
	memcpy(m->name, meta, 32);
	m->name[31] = 0;
	memcpy(m->fw, meta + 32, 32);
	m->fw[31] = 0;
	memcpy(&m->nids, meta + 64, 4);
	if (m->nids > 255 || 68 + 4 * m->nids > h.meta_size)
		return -1;
	memcpy(m->ids, meta + 68, 4 * m->nids);
	return 0;
}

int rt_scan(struct rt_loader *L)
{
	s32 fd;
	sysFSDirent e;
	u64 n;
	L->nmod = 0;
	if (sysLv2FsOpenDir(L->dir, &fd))
		return 0;
	while (!sysLv2FsReadDir(fd, &e, &n) && n && L->nmod < RT_MOD_MAX) {
		int len = strlen(e.d_name);
		if (len < 5 || strcmp(e.d_name + len - 4, ".bin"))
			continue;
		struct rt_mod *m = &L->mod[L->nmod];
		snprintf(m->path, sizeof m->path, "%s/%s", L->dir, e.d_name);
		if (read_meta(m))
			continue;   /* driver payload, firmware, other files */
		/* sorted by file name: the same modules give the same numbers in plugin and app */
		int i = L->nmod++;
		for (; i > 0 && strcmp(L->mod[i - 1].path, m->path) > 0; i--) {
			struct rt_mod t = L->mod[i - 1];
			L->mod[i - 1] = L->mod[i];
			L->mod[i] = t;
		}
	}
	sysLv2FsCloseDir(fd);
	for (int i = 0; i < L->nmod; i++)
		rt_log(L->mod[i].name, L->mod[i].nids);
	return L->nmod;
}

/* ---- kernel symbols ---- */
static u64 sym_peek(u64 off)
{
	return rt_peek(0x8000000000000000ULL + off);
}

struct sym_file { u64 magic; u32 hash, n; struct sym_set s; };
#define SYM_FILE_MAGIC 0x5254535953594D31ULL   /* "RTSYSYM1" */

int rt_resolve(struct rt_loader *L)
{
	static struct sym_file f;
	int r;
	L->have_syms = 0;
	if (rt_file_read(RT_SYMFILE, &f, 0, sizeof f) == sizeof f && f.magic == SYM_FILE_MAGIC &&
	    f.hash == sym_tables_hash() && f.n == SYM_N && sym_verify(sym_peek, &f.s) == 0) {
		L->syms = f.s;
		L->have_syms = 1;
		rt_log("syms: from cache, syscall table", L->syms.sym[SYM_SC_TABLE]);
		return 0;   /* the same firmware as last time */
	}
	sym_builtin_484(&L->syms);
	r = sym_verify(sym_peek, &L->syms);
	if (r) {
		rt_log("syms: not 4.84 CEX, searching the kernel", (u64)(s64)r);
		r = sym_resolve(sym_peek, &L->syms);
		if (r) {
			rt_log("syms: firmware not supported", (u64)(s64)r);
			return r;
		}
	}
	rt_log("syms: syscall table", L->syms.sym[SYM_SC_TABLE]);
	f.magic = SYM_FILE_MAGIC;
	f.hash = sym_tables_hash();
	f.n = SYM_N;
	f.s = L->syms;
	rt_file_write(RT_SYMFILE, &f, sizeof f);
	L->have_syms = 1;
	return 0;
}

/* ---- driver ---- */
u64 rt_driver_find(void)
{
	char s[48] = {0};
	unsigned long long res = 0, t = 0;
	if (rt_file_read(RT_STATE, s, 0, sizeof s - 1) <= 0 || sscanf(s, "%llx %llu", &res, &t) < 1)
		return 0;
	/* a state file from before the last power-on names memory that is gone */
	if (!lv2_addr_ok(res) || t > rt_uptime_s() || rt_peek(res + RT_CTX_OFF) != RT_MAGIC) {
		sysLv2FsUnlink(RT_STATE);
		return 0;
	}
	return res;
}

static int run_driver_op(struct rt_loader *L, u32 op, u64 target, int enabled, u64 *res)
{
	char path[192];
	if (!L->have_syms && rt_resolve(L))
		return -6;   /* kernel symbols unknown: never run the driver blind */
	snprintf(path, sizeof path, "%s/rtdrv.bin", L->dir);
	u8 *buf = memalign(16, RT_BIN_SIZE);
	if (!buf)
		return -1;
	if (rt_file_read(path, buf, 0, RT_BIN_SIZE) != RT_BIN_SIZE) {
		free(buf);
		return -2;
	}
	struct rt_ctx *c = (struct rt_ctx *)(buf + RT_CTX_OFF);
	c->magic = RT_MAGIC;
	c->op = op;
	c->target = target;
	c->enabled = enabled;
	/* ID table: every USB ID of every module found, with the module's number */
	u32 *t = (u32 *)(buf + RT_IDS_OFF);
	int k = 0;
	for (int i = 0; i < L->nmod; i++)
		for (u32 j = 0; j < L->mod[i].nids && k < RT_IDS_MAX - 1; j++, k++) {
			t[2 * k] = L->mod[i].ids[j];
			t[2 * k + 1] = i + 1;
		}
	t[2 * k] = 0;
	if (k == RT_IDS_MAX - 1)
		rt_log("drv: ID table full, some dongles left out", k);
	_Static_assert(SYM_N <= RT_SYMS_MAX, "symbol table");
	memcpy(buf + RT_SYMS_OFF, L->syms.sym, sizeof L->syms.sym);
	*res = 0;
	s64 r = run_payload(buf, RT_BIN_SIZE, res);
	free(buf);
	return ((r == 0 || r == 1) && *res) ? 0 : -3;
}

int rt_driver_load(struct rt_loader *L, int enabled)
{
	u64 res;
	if (!L->nmod)
		return -5;   /* no module image found */
	int r = run_driver_op(L, RT_OP_REGISTER, 0, enabled, &res);
	rt_log("drv: residence", res);
	if (r)
		return r;
	struct rt_ctx c;
	rt_peek_ctx(res + RT_CTX_OFF, &c);
	if (c.result != 0) {
		rt_log("drv: result", (u64)(s64)c.result);
		if (!(c.thread_ret == 0 && c.thread_state == 1)) {   /* nothing runs: free it */
			if (c.mbox)
				unload_payload(c.mbox);
			unload_payload(res);
		}
		return -4;
	}
	rt_log("drv: event syscall", c.sc_num);
	char st[48];
	int n = snprintf(st, sizeof st, "%llx %llu\n", (unsigned long long)res, (unsigned long long)rt_uptime_s());
	rt_file_write(RT_STATE, st, n);
	L->res = res;
	L->failed_attach = 0;
	return 0;
}

int rt_driver_unload(struct rt_loader *L)
{
	u64 ctx = CTX(L);
	struct rt_ctx c;
	/* the kernel stops the module once it is switched off */
	rt_set_enabled(L, 0);
	for (int i = 0; i < 80; i++) {
		rt_peek_ctx(ctx, &c);
		if (!c.mod_base || c.thread_state != 1)
			break;
		sysUsleep(100000);
	}
	rt_sync(L);   /* frees the stopped module */
	rt_peek_ctx(ctx, &c);
	if (c.mod_base && c.thread_state == 1) {
		rt_log("drv: module does not stop, driver left in memory", c.stop_ret);
		return -16;
	}
	rt_handback(L);   /* the driver goes: the stack joins again through the internal module */
	u64 qo = F(quit);
	u64 qv = rt_peek(ctx + (qo & ~7ULL));
	rt_poke(ctx + (qo & ~7ULL), (qo & 4) ? (qv | 1) : (qv | (1ULL << 32)));
	for (int i = 0; i < 40; i++) {
		rt_peek_ctx(ctx, &c);
		if (c.thread_state != 1)
			break;
		sysUsleep(50000);
	}
	sysUsleep(100000);
	u64 tmp = 0;
	if (run_driver_op(L, RT_OP_UNREGISTER, ctx, 0, &tmp))   /* unhooks the syscall, unregisters */
		return -3;
	unload_payload(tmp);
	rt_peek_ctx(ctx, &c);
	rt_log("drv: unregister", (u64)(s64)c.unreg_ret);
	sysLv2FsUnlink(RT_STATE);
	if (c.unreg_ret || c.thread_state == 1 || c.sc_num) {
		rt_log("drv: not fully stopped, left in memory", c.thread_state);
		return -4;
	}
	if (c.mbox)
		unload_payload(c.mbox);
	unload_payload(L->res);
	L->res = 0;
	return 0;
}

/* ---- module ---- */
static int stage_firmware(struct rt_loader *L, const struct rt_mod *m, u64 mbox)
{
	if (!m->fw[0])
		return 0;
	char name[32], path[192];
	strcpy(name, m->fw);
	u64 off = 0;
	char *at = strchr(name, '@');
	if (at) {
		*at = 0;
		sscanf(at + 1, "%llu", (unsigned long long *)&off);
	}
	snprintf(path, sizeof path, "%s/%s", L->dir, name);
	u8 *fw = memalign(16, MB_MAXLEN);
	if (!fw)
		return -1;
	memset(fw, 0, MB_MAXLEN);
	long n = rt_file_read(path, fw, off, MB_MAXLEN);
	if (n > 0)
		for (long o = 0; o < n; o += 8)
			rt_poke(mbox + MB_FW + o, *(u64 *)(fw + o));
	free(fw);
	return n > 0 ? 0 : -2;
}

static int module_start(struct rt_loader *L, u32 slot, u32 attach)
{
	u64 ctx = CTX(L), mb = rt_peek(ctx + F(mbox));
	const struct rt_mod *m = &L->mod[slot - 1];
	struct modimg h;
	if (rt_file_read(m->path, &h, 0, sizeof h) != sizeof h || h.magic != MODIMG_MAGIC ||
	    h.img_size > h.mem_size || h.mem_size >= 0x1FF00 || h.header_off != 0 || h.nrel >= 0x10000)
		return -1;
	if (stage_firmware(L, m, mb))
		return -7;
	u32 sz = (h.mem_size + 7) & ~7U;
	u8 *img = memalign(16, sz + 4 * h.nrel);
	if (!img)
		return -1;
	memset(img, 0, sz);
	if (rt_file_read(m->path, img, sizeof h, h.img_size) != (long)h.img_size ||
	    rt_file_read(m->path, img + sz, sizeof h + h.img_size, 4 * h.nrel) != (long)(4 * h.nrel)) {
		free(img);
		return -1;
	}
	int err;
	u64 base = mb_call(mb, L->syms.sym[SYM_ALLOC], sz, LV2_POOL, &err);
	rt_log("mod: alloc", base);
	if (err || !base || !lv2_addr_ok(base) || !lv2_addr_ok(base + sz)) {
		free(img);
		return -2;
	}
	const u32 *rel = (const u32 *)(img + sz);
	for (u32 i = 0; i < h.nrel; i++) {
		if (rel[i] + 8 > h.img_size || rel[i] & 7) {
			free(img);
			unload_payload(base);
			return -3;
		}
		*(u64 *)(img + rel[i]) += base;
	}
	for (u32 o = 0; o < sz; o += 8)
		rt_poke(base + o, *(u64 *)(img + o));
	free(img);
	if (mb_cmd(mb, MB_FLUSH, sz, &base, 1))
		return -4;   /* the block stays: what is not known to be idle is never freed */
	if (rt_peek(base) != MOD_MAGIC) {
		unload_payload(base);
		return -5;
	}
	u64 init = rt_peek(base + 16), cmd = rt_peek(base + 24);
	s64 r = (s64)mb_call(mb, init, ctx, 0, &err);
	rt_log("mod: init", (u64)r);
	if (err || r) {
		unload_payload(base);
		return -6;
	}
	/* order matters: the kernel watches mod_base, and stops (mod_cmd = 0) what does not fit */
	rt_poke(ctx + F(mod_slot), (u64)slot << 32 | attach);
	rt_poke(ctx + F(mod_cmd), cmd);
	rt_poke(ctx + F(mod_base), base);
	return 0;
}

static u32 last_slot;

int rt_sync(struct rt_loader *L)
{
	if (!L->res)
		return RT_SYNC_NONE;
	u64 ctx = CTX(L);
	struct rt_ctx c;
	rt_peek_ctx(ctx, &c);
	if (c.magic != RT_MAGIC || c.thread_state != 1)
		return RT_SYNC_NONE;
	int ret = RT_SYNC_NONE;
	if (c.mod_stale) {
		unload_payload(c.mod_stale);
		rt_poke(ctx + F(mod_stale), 0);
		rt_log("mod: freed stopped module", c.mod_stale);
		ret = RT_SYNC_STOPPED;
	}
	if (c.mod_base || c.mod_cmd || !c.enabled || !c.attached || c.attach_calls == L->failed_attach)
		return ret;
	if (c.dev_mod < 1 || c.dev_mod > (u32)L->nmod) {
		rt_log("mod: no module for dongle", c.dev_vidpid);
		L->failed_attach = c.attach_calls;
		return -8;
	}
	if (L->guard)
		rt_file_write(L->guard, "1", 1);
	int r = module_start(L, c.dev_mod, c.attach_calls);
	if (L->guard)
		sysLv2FsUnlink(L->guard);
	rt_log("mod: start", (u64)(s64)r);
	if (r) {
		L->failed_attach = c.attach_calls;
		return r;
	}
	last_slot = c.dev_mod;
	return RT_SYNC_STARTED;
}

const char *rt_sync_name(struct rt_loader *L)
{
	return last_slot >= 1 && last_slot <= (u32)L->nmod ? L->mod[last_slot - 1].name : "?";
}

/* ---- handing the link back to the internal Wi-Fi module ---- */
static void put32le(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }   /* events are little endian (docs/06) */

int rt_handback(struct rt_loader *L)
{
	if (!L->res)
		return 0;
	u64 ctx = CTX(L);
	struct rt_ctx c;
	rt_peek_ctx(ctx, &c);
	if (c.magic != RT_MAGIC || c.thread_state != 1 || !c.mbox || c.mod_base || c.mod_cmd)
		return 0;
	u64 mb = c.mbox, lk = mb + __builtin_offsetof(struct mbox, link);
	if ((u32)(rt_peek(lk) >> 32) != MB_LINK_MAGIC)
		return 0;
	rt_poke(lk, 0);   /* the next module joins as on a first start */
	/* symbols from the driver's own table: the app may not have resolved any */
	u64 sym = L->res + RT_SYMS_OFF;
	u64 wl_event = rt_peek(sym + 8 * SYM_WL_EVENT), wlobj = rt_peek(rt_peek(sym + 8 * SYM_PTR_WLOBJ));
	if (!wl_event || !wlobj)
		return -2;
	/* the event as the internal module sends it (mod/net.c event()): DEAUTH, then
	 * BEACON_LOST; the stack copies it, so one buffer serves both */
	static const u32 code[2] = {0x04, 0x08};
	u64 ev = mb + __builtin_offsetof(struct mbox, ev);
	int err = 0;
	for (int i = 0; i < 2 && !err; i++) {
		u8 e[0x40] __attribute__((aligned(8)));
		memset(e, 0, sizeof e);
		put32le(e, 0x80);          /* tag: Wi-Fi */
		put32le(e + 4, code[i]);
		put32le(e + 8, 0x7F000000u + i);
		put32le(e + 0xC, 4);       /* 4 data bytes, zero */
		e[0x10] = 0x3c; e[0x11] = 0x3c; e[0x12] = 0x02; e[0x13] = 0xc0;
		for (int o = 0; o < 0x40; o += 8)
			rt_poke(ev + o, *(u64 *)(e + o));
		mb_call(mb, wl_event, wlobj, ev, &err);
	}
	rt_log("net: link handed back to the internal module", (u64)(s64)err);
	return err ? -3 : 1;
}

/* ---- events ---- */
/* a u32 field of the context: syscall 6 reads aligned u64s, big endian */
static u32 peek32(u64 a)
{
	u64 v = rt_peek(a & ~7ULL);
	return (a & 4) ? (u32)v : (u32)(v >> 32);
}

u32 rt_wait(struct rt_loader *L, u32 seen)
{
	if (!L->res)
		return RT_GONE;
	u32 n = peek32(CTX(L) + F(sc_num));
	if (!n || rt_peek(CTX(L)) != RT_MAGIC)
		return RT_GONE;
	s64 r = sc_driver(n, RT_SC_WAIT, seen);
	return r < 0 ? RT_GONE : (u32)r;
}

void rt_notify(struct rt_loader *L)
{
	u32 n = L->res ? peek32(CTX(L) + F(sc_num)) : 0;
	if (n)
		sc_driver(n, RT_SC_NOTIFY, 0);
}

void rt_set_enabled(struct rt_loader *L, int on)
{
	u64 a = CTX(L) + F(enabled);
	rt_poke(a, (u64)(on ? 1 : 0) << 32 | (u32)rt_peek(a));   /* enabled | daemon */
	rt_notify(L);
}

void rt_set_daemon(struct rt_loader *L, int on)
{
	u64 a = CTX(L) + F(enabled);
	rt_poke(a, (rt_peek(a) & 0xFFFFFFFF00000000ULL) | (on ? 1 : 0));
}
