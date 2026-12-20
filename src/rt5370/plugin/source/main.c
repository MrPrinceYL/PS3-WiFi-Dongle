/*
 * rtwifi: VSH plugin (Cobra boot_plugins.txt) that loads the RT5370 USB WLAN driver
 * quietly once the XMB is up. It does what the EURUSNIF0 app does on its first start:
 * rtdrv.bin through Cobra RUN_PAYLOAD_DYNAMIC, firmware into the mailbox, rtmod.bin
 * relocated into a kernel block, module init. The app stays the on/off switch.
 *
 * Fail-safe: a guard file exists while a load runs. If a boot finds it, the last load
 * did not finish (hang, power cut): the driver is switched off instead of retried.
 */
#include <string.h>
#include <stdio.h>
#include <malloc.h>
#include <stddef.h>
#include <ppu-lv2.h>
#include <sys/file.h>
#include <sys/systime.h>
#include <sys/moduleexport.h>
#include <vsh/vsh.h>
#include <vsh/plugin.h>
#define SNIFFER_HOST_TYPES /* u8..u64 come from ppu-types.h */
#include "drv.h"
#include "mod.h"

SYS_MODULE_INFO(rtwifi, 0, 1, 0);
SYS_MODULE_START(plugin_start);
SYS_MODULE_STOP(plugin_stop);

#define DIR        "/dev_hdd0/game/EURUSNIF0/USRDIR"
#define RT_STATE   "/dev_hdd0/tmp/rtprobe.state"
#define RT_ENABLED "/dev_hdd0/tmp/rtwifi_enabled.txt"   /* "0" = off; missing = on */
#define RT_GUARD   "/dev_hdd0/tmp/rtwifi_boot.txt"
#define RT_LOG     "/dev_hdd0/tmp/rtwifi_plugin.txt"
#define SC_TABLE_726  0x8000000000363BE0ULL + 726 * 8
#define OPD_SC726     0x8000000000320DA0ULL
#define SC8_RUN_PAYLOAD_DYNAMIC    0x6CE1
#define SC8_UNLOAD_PAYLOAD_DYNAMIC 0x6CE3
#define RT_BIN_SIZE (RT_CTX_OFF + RT_CTX_SIZE)
#define MODIMG_MAGIC 0x52544D4F44494D47ULL /* "RTMODIMG" */
struct modimg { u64 magic; u32 img_size, mem_size, nrel, header_off; u64 reserved; };

static vsh_plugin_thread worker;
static char logbuf[1024];
static int loglen;

static void lg(const char *msg, u64 v)
{
	if (loglen < (int)sizeof logbuf - 80)
		loglen += snprintf(logbuf + loglen, sizeof logbuf - loglen, "%s 0x%llx\n", msg, (unsigned long long)v);
}

/* ---- files ---- */
static long file_read(const char *path, void *buf, u64 off, u64 len)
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

static void file_write(const char *path, const void *buf, u64 len)
{
	s32 fd;
	u64 n;
	if (sysLv2FsOpen(path, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &fd, 0666, NULL, 0))
		return;
	sysLv2FsWrite(fd, buf, len, &n);
	sysLv2FsClose(fd);
}

static int file_exists(const char *path)
{
	char c;
	return file_read(path, &c, 0, 1) >= 0;
}

/* ---- lv2 access (syscall 6/7, Cobra syscall 8) ---- */
static u64 peek(u64 a)
{
	lv2syscall1(6, a);
	return_to_user_prog(u64);
}

static void poke(u64 a, u64 v)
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

static void peek_ctx(u64 ctx, struct rt_ctx *c)
{
	for (u64 o = 0; o < sizeof *c; o += 8)
		((u64 *)c)[o / 8] = peek(ctx + o);
}

static u64 uptime_s(void)
{
	u64 tb;
	__asm__ volatile("mftb %0" : "=r"(tb));
	return tb / 79800000ULL;
}

/* ---- driver mailbox (same protocol as the app and tools/rtctl.py) ---- */
static int mb_cmd(u64 mb, u32 cmd, const u32 *a, int na, const u64 *data, int nd)
{
	u32 seq = (u32)peek(mb);
	if ((u32)(peek(mb) >> 32) != seq)
		return -100;
	u32 args[8] = {0};
	for (int i = 0; i < na && i < 8; i++)
		args[i] = a[i];
	for (int i = 0; i < nd; i++)
		poke(mb + MB_DATA + 8 * i, data[i]);
	poke(mb + 8, (u64)cmd << 32);
	for (int i = 0; i < 4; i++)
		poke(mb + 0x10 + 8 * i, (u64)args[2 * i] << 32 | args[2 * i + 1]);
	poke(mb, (u64)(seq + 1) << 32 | seq);
	for (int t = 0; t < 2000; t++) {
		if ((u32)peek(mb) == seq + 1)
			return (s32)(u32)peek(mb + 8);
		sysUsleep(5000);
	}
	return -101;
}

static u64 mb_call(u64 mb, u64 opd, u64 a0, u64 a1, int *err)
{
	u64 v[8] = {opd, a0, a1, 0, 0, 0, 0, 0};
	*err = mb_cmd(mb, MB_CALL, NULL, 0, v, 8);
	return *err ? 0 : peek(mb + MB_DATA);
}

static int poke_firmware(u64 mbox)
{
	u8 *fw = memalign(16, 4096);
	if (!fw)
		return -1;
	int r = file_read(DIR "/rt2870.bin", fw, 4096, 4096) == 4096 ? 0 : -2;
	if (!r)
		for (int o = 0; o < 4096; o += 8)
			poke(mbox + MB_FW + o, *(u64 *)(fw + o));
	free(fw);
	return r;
}

static int load_module(u64 ctx, u64 mb)
{
	struct modimg h;
	if (file_read(DIR "/rtmod.bin", &h, 0, sizeof h) != sizeof h || h.magic != MODIMG_MAGIC ||
	    h.img_size > h.mem_size || h.mem_size >= 0x100000 || h.header_off + 48 > h.img_size || h.nrel >= 0x10000)
		return -1;
	u32 sz = (h.mem_size + 7) & ~7U;
	u8 *img = memalign(16, sz + 4 * h.nrel);
	if (!img)
		return -1;
	memset(img, 0, sz);
	if (file_read(DIR "/rtmod.bin", img, sizeof h, h.img_size) != (long)h.img_size ||
	    file_read(DIR "/rtmod.bin", img + sz, sizeof h + h.img_size, 4 * h.nrel) != (long)(4 * h.nrel)) {
		free(img);
		return -1;
	}
	int err;
	u64 base = mb_call(mb, OPD_ALLOC, sz, LV2_POOL, &err);
	lg("mod: alloc", base);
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
		poke(base + o, *(u64 *)(img + o));
	free(img);
	u64 fl = base;
	u32 len = sz;
	if ((err = mb_cmd(mb, MB_FLUSH, &len, 1, &fl, 1)))
		return -4;
	u64 hd = base + h.header_off;
	if (peek(hd) != MOD_MAGIC) {
		unload_payload(base);
		return -5;
	}
	u64 init = peek(hd + 16), cmd = peek(hd + 24);
	s64 r = (s64)mb_call(mb, init, ctx, 0, &err);
	lg("mod: init", (u64)r);
	if (err || r) {
		unload_payload(base);
		return -6;
	}
	poke(ctx + offsetof(struct rt_ctx, mod_base), base);
	poke(ctx + offsetof(struct rt_ctx, mod_cmd), cmd);
	return 0;
}

/* driver already resident (loaded by the app or an earlier start of this plugin)? */
static int driver_loaded(void)
{
	char s[40] = {0};
	if (file_read(RT_STATE, s, 0, sizeof s - 1) <= 0)
		return 0;
	u64 res = 0;
	for (char *p = s; (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'); p++)
		res = res << 4 | (u64)(*p <= '9' ? *p - '0' : *p - 'a' + 10);
	return lv2_addr_ok(res) && peek(res + RT_CTX_OFF) == RT_MAGIC;
}

static int load_driver(void)
{
	u8 *buf = memalign(16, RT_BIN_SIZE);
	if (!buf)
		return -1;
	if (file_read(DIR "/rtdrv.bin", buf, 0, RT_BIN_SIZE) != RT_BIN_SIZE) {
		free(buf);
		return -2;
	}
	struct rt_ctx *c0 = (struct rt_ctx *)(buf + RT_CTX_OFF);
	c0->magic = RT_MAGIC;
	c0->op = RT_OP_REGISTER;
	c0->target = 0;
	u64 res = 0;
	s64 r = run_payload(buf, RT_BIN_SIZE, &res);
	free(buf);
	lg("drv: residence", res);
	if (!((r == 0 || r == 1) && res))
		return -3;
	u64 ctx = res + RT_CTX_OFF;
	struct rt_ctx c;
	peek_ctx(ctx, &c);
	if (c.result != 0) {
		lg("drv: result", (u64)(s64)c.result);
		if (!(c.thread_ret == 0 && c.thread_state == 1)) {
			if (c.mbox)
				unload_payload(c.mbox);
			unload_payload(res);
		}
		return -4;
	}
	char st[48];
	int n = snprintf(st, sizeof st, "%llx %llu\n", (unsigned long long)res, (unsigned long long)uptime_s());
	file_write(RT_STATE, st, n);
	lg("fw", (u64)(s64)poke_firmware(c.mbox));
	int m = load_module(ctx, c.mbox);
	lg("module", (u64)(s64)m);
	return m ? -5 : 0;
}

static int pause_ms(vsh_plugin_thread *t, u32 ms)
{
	for (; ms > 0 && !vshPluginShouldStop(t); ms -= 100)
		sysUsleep(100 * 1000);
	return !vshPluginShouldStop(t);
}

static void run(vsh_plugin_thread *t)
{
	if (!pause_ms(t, 15000))   /* let the XMB and webMAN finish starting */
		return;
	char en = '1';
	file_read(RT_ENABLED, &en, 0, 1);
	if (en == '0') {
		lg("disabled", 0);
	} else if (file_exists(RT_GUARD)) {
		/* the load during the last boot never finished: do not try again by itself */
		sysLv2FsUnlink(RT_GUARD);
		file_write(RT_ENABLED, "0", 1);
		lg("last load did not finish: switched off", 0);
		vshNotify("USB Wi-Fi driver: last start failed, switched off");
	} else if (peek(SC_TABLE_726) != OPD_SC726) {
		lg("not LV2 4.84 CEX or syscall 6 missing", peek(SC_TABLE_726));
	} else if (driver_loaded()) {
		lg("already loaded", 0);
	} else {
		file_write(RT_GUARD, "1", 1);
		int r = load_driver();
		sysLv2FsUnlink(RT_GUARD);
		lg("load", (u64)(s64)r);
		vshNotify(r ? "USB Wi-Fi driver: load error" : "USB Wi-Fi driver active");
	}
	file_write(RT_LOG, logbuf, loglen);
}

int plugin_start(size_t args, void *argp)
{
	vshPluginThreadStart(&worker, run, 1000, 0x4000, "rtwifi");
	return SYS_PRX_RESIDENT;
}

int plugin_stop(size_t args, void *argp)
{
	vshPluginThreadStop(&worker);
	return SYS_PRX_STOP_OK;
}
