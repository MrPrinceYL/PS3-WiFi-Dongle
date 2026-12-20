/*
 * EURUS Sniffer (PSL1GHT homebrew), LV2 4.84 CEX + Cobra/Mamba >= 8.01.
 *
 * Toggle app:
 *   1st start: loads payload.bin into the kernel (syscall 8, opcode 0x6CE1),
 *              which logs every sys_net_eurus_post_command (syscall 726).
 *              One beep. Then use XMB network settings (scan, connect).
 *   2nd start: copies the log to /dev_hdd0/tmp/eurus_log.bin, restores the
 *              original syscall 726 entry, frees the payload. Two beeps.
 * Errors: three beeps, details in /dev_hdd0/tmp/eurus_sniffer.txt.
 * Everything lives in RAM; a reboot also removes the payload completely.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <malloc.h>
#include <unistd.h>
#include <ppu-lv2.h>
#include <net/net.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#define SNIFFER_HOST_TYPES /* u8..u64 come from ppu-types.h */
#include "../../payload/sniffer.h"
#include "../../../rt5370/drv/drv.h"
#include "../../../rt5370/mod/mod.h"
#include "../../../rt5370/drv/devices.h"

#define STATE_FILE "/dev_hdd0/tmp/eurus_sniffer.state"
#define REPORT     "/dev_hdd0/tmp/eurus_sniffer.txt"
#define LOG_FILE   "/dev_hdd0/tmp/eurus_log.bin"

#define SC8_RUN_PAYLOAD_DYNAMIC    0x6CE1
#define SC8_UNLOAD_PAYLOAD_DYNAMIC 0x6CE3

static FILE *rep;

/* Appends one progress line and closes the file at once, so the last step
 * survives a forced power-off. */
static void step(const char *msg, u64 val)
{
	FILE *f = fopen("/dev_hdd0/tmp/eurus_sniffer.steps", "a");
	if (!f) return;
	fprintf(f, "%s 0x%llx\n", msg, (unsigned long long)val);
	fclose(f);
}


#define LV2_BASE 0x8000000000000000ULL

static int lv2_addr_ok(u64 addr)
{
	return addr >= LV2_BASE && addr < LV2_BASE + 0x10000000ULL /* kernel heap lives in the first 256 MiB */ && !(addr & 7);
}

/* LV2 peek/poke via syscall 6/7 (Rebug/CFW), full 0x8000... addresses.
 * Only used after syscall 6 returned the known 4.84 CEX value of syscall
 * table entry 726; if syscall 6 is not registered it just returns ENOSYS.
 * (Cobra PS3MAPI 0x1006/0x1007 is deliberately not used: its address
 * convention differs between Cobra builds and a wrong guess freezes lv1.) */
static int peek_mode;

static u64 peek_sc6(u64 addr)
{
	lv2syscall1(6, addr);
	return_to_user_prog(u64);
}

static u64 peek(u64 addr)
{
	return (peek_mode && lv2_addr_ok(addr)) ? peek_sc6(addr) : 0;
}

static void poke(u64 addr, u64 val)
{
	if (peek_mode && lv2_addr_ok(addr)) { lv2syscall2(7, addr, val); }
}

/* Checks that syscall 6 works and this is 4.84 CEX: table entry 726 must be
 * the original descriptor, or our own hook descriptor when one is active. */
static int detect_peek(u64 residence)
{
	u64 v = peek_sc6(LV2_SYSCALL_TABLE_726);
	step("detect: syscall 6 ->", v);
	if (v == LV2_OPD_SC726 ||
	    (residence && v == residence + SNIFF_CTX_OFF + offsetof(struct sniff_ctx, my_desc)))
		return peek_mode = 1;
	return 0;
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

static void beep(int n)
{
	static const u64 pattern[] = {0, 0x6, 0x36, 0x1B6};
	lv2syscall3(392, 0x1007, 0xA, pattern[n]);
}

static int fail(const char *msg, s64 code)
{
	if (rep) {
		fprintf(rep, "ERROR: %s (0x%llx)\n", msg, (unsigned long long)code);
		fclose(rep);
	}
	beep(3);
	return 1;
}

#define MODE_FILE "/dev_hdd0/tmp/eurus_mode.txt"

/* Test mode "noop": only exercises Cobra's RUN_PAYLOAD_DYNAMIC with code that
 * returns immediately (li r3,0; blr). */
static int test_noop(void)
{
	static u32 code[4] __attribute__((aligned(16))) = {0x38600000, 0x4E800020, 0, 0};
	u64 residence = 0;
	step("noop: calling RUN_PAYLOAD_DYNAMIC", 0);
	s64 r = run_payload(code, sizeof code, &residence);
	step("noop: returned r", (u64)r);
	step("noop: residence", residence);
	if ((r == 0 || r == 1) && residence) unload_payload(residence);
	step("noop: done", 0);
	fprintf(rep, "noop test: r=0x%llx residence=0x%llx\n", (unsigned long long)r, (unsigned long long)residence);
	fclose(rep);
	beep((r == 0 || r == 1) ? 1 : 3);
	return 0;
}

/* Frees the log blocks the payload allocated (Cobra 0x6CE3 = dealloc(ptr, 0x27),
 * the same pool the payload used). */
static void free_chunks(u64 ctx)
{
	for (int i = 0; i < SNIFF_NENT_MAX; i++) {
		u64 e = peek(ctx + offsetof(struct sniff_ctx, ent) + 8 * i);
		if (e) unload_payload(e);
	}
}

static int install(const char *self_dir, int dry)
{
	char path[512];
	snprintf(path, sizeof path, "%s/payload.bin", self_dir);
	FILE *f = fopen(path, "rb");
	if (!f) return fail("payload.bin not found next to EBOOT.BIN", 0);
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	/* Cobra 8.1 freezes copying large payloads (150 KiB did, 8 KiB did not) */
	if (size < SNIFF_TOTAL_SIZE || size > 0x2000 || (size & 7)) { fclose(f); return fail("payload.bin has wrong size", size); }
	void *buf = memalign(16, size);
	if (!buf || fread(buf, 1, size, f) != (size_t)size) { fclose(f); return fail("cannot read payload.bin", size); }
	fclose(f);

	step("install: payload read, size", size);
	if (dry)
		*(u64 *)((u8 *)buf + SNIFF_CTX_OFF) = SNIFF_DRYRUN;
	u64 cur = peek(LV2_SYSCALL_TABLE_726);
	step("install: syscall 726 entry", cur);
	if (cur != LV2_OPD_SC726)
		return fail("syscall 726 is not original (wrong firmware or already hooked)", cur);

	u64 residence = 0;
	step("install: calling RUN_PAYLOAD_DYNAMIC", 0);
	s64 r = run_payload(buf, size, &residence);
	step("install: payload returned, residence", residence);
	free(buf);
	if ((r != 0 && r != 1) || !residence) return fail("RUN_PAYLOAD_DYNAMIC failed (Cobra/Mamba >= 8.01 needed)", r);

	u64 ctx = residence + SNIFF_CTX_OFF;
	u64 m = peek(ctx);
	u64 nent = peek(ctx + offsetof(struct sniff_ctx, version)) & 0xFFFFFFFF;
	u64 now = peek(LV2_SYSCALL_TABLE_726);
	step("install: magic", m);
	step("install: log blocks", nent);
	step("install: syscall 726 entry now", now);

	if (dry || now != ctx + offsetof(struct sniff_ctx, my_desc) || m != SNIFF_MAGIC) {
		/* free payload and blocks only if the table certainly does not point into them */
		if (now == LV2_OPD_SC726) {
			free_chunks(ctx);
			unload_payload(residence);
			step("install: freed", 0);
		}
		if (dry) {
			fprintf(rep, "dry test: magic=0x%llx (expect 0x%llx) log blocks=%llu residence=0x%llx\n",
			        (unsigned long long)m, (unsigned long long)SNIFF_DRY_OK, (unsigned long long)nent,
			        (unsigned long long)residence);
			fclose(rep);
			beep(m == SNIFF_DRY_OK ? 1 : 3);
			return 0;
		}
		return fail("payload did not install its hook", now);
	}

	FILE *s = fopen(STATE_FILE, "w");
	if (s) { fprintf(s, "%llx\n", (unsigned long long)residence); fclose(s); }
	fprintf(rep, "installed at 0x%llx with %llu log blocks. Now use XMB network settings (scan, connect), then start this app again.\n",
	        (unsigned long long)residence, (unsigned long long)nent);
	fclose(rep);
	beep(1);
	return 0;
}

static void peek_copy(void *dst, u64 src, u64 size)
{
	u64 *d = dst;
	for (u64 o = 0; o < size; o += 8)
		d[o / 8] = peek(src + o);
}

static int dump_and_remove(u64 residence)
{
	u64 ctx = residence + SNIFF_CTX_OFF;
	step("dump: residence", residence);
	if (peek(ctx) != SNIFF_MAGIC) { remove(STATE_FILE); return fail("no payload at saved address (rebooted?)", residence); }

	struct sniff_ctx c;
	peek_copy(&c, ctx, sizeof c);
	if (c.nent > SNIFF_NENT_MAX) return fail("corrupt context", c.nent);
	struct sniff_ent *ents = malloc(sizeof(struct sniff_ent) * (c.nent ? c.nent : 1));
	if (!ents) return fail("out of memory", c.nent);

	/* restore first, then give in-flight calls time to leave the payload */
	step("dump: restoring", c.orig_desc);
	poke(LV2_SYSCALL_TABLE_726, c.orig_desc);
	usleep(500000);
	int restored = peek(LV2_SYSCALL_TABLE_726) == LV2_OPD_SC726;
	for (u32 i = 0; i < c.nent; i++)
		peek_copy(&ents[i], c.ent[i], sizeof(struct sniff_ent));
	if (restored) {
		free_chunks(ctx);
		unload_payload(residence);
	} else {
		fprintf(rep, "WARNING: syscall 726 not restored, payload left in memory (reboot clears it)\n");
	}
	remove(STATE_FILE);
	step("dump: done", c.count);

	FILE *f = fopen(LOG_FILE, "wb");
	if (!f) return fail("cannot write log", 0);
	fwrite(&c, 1, sizeof c, f);
	fwrite(ents, sizeof(struct sniff_ent), c.nent, f);
	fclose(f);
	fprintf(rep, "dumped %u calls (ring holds last %u) to %s; hook removed.\n", c.count, c.nent, LOG_FILE);
	fclose(rep);
	free(ents);
	beep(2);
	return 0;
}

/* ---- mode "rt": USB WLAN driver (src/rt5370/drv) ---- */
#define RT_STATE "/dev_hdd0/tmp/rtprobe.state"
#define RT_BUSY  "/dev_hdd0/tmp/rtwifi_busy.txt"   /* keeps the plugin's dongle watch out meanwhile */

static int load_rt(const char *self_dir, u32 op, u64 target, u64 *residence)
{
	char path[512];
	snprintf(path, sizeof path, "%s/rtdrv.bin", self_dir);
	FILE *f = fopen(path, "rb");
	if (!f) return -1;
	u8 *buf = memalign(16, RT_BIN_SIZE);
	long n = buf ? (long)fread(buf, 1, RT_BIN_SIZE, f) : 0;
	fclose(f);
	if (n != RT_BIN_SIZE) { free(buf); return -2; }
	struct rt_ctx *c = (struct rt_ctx *)(buf + RT_CTX_OFF);
	c->magic = RT_MAGIC;
	c->op = op;
	c->target = target;
	u32 *t = (u32 *)(buf + RT_IDS_OFF);   /* the dongles the driver claims (devices.h) */
	int k = 0;
	for (const struct rt_dev_id *d = rt_dev_ids; d->vid && k < RT_IDS_MAX - 1; d++, k++) {
		t[2 * k] = (u32)d->vid << 16 | d->pid;
		t[2 * k + 1] = d->kind;
	}
	t[2 * k] = 0;
	step("rt: calling RUN_PAYLOAD_DYNAMIC op", op);
	s64 r = run_payload(buf, RT_BIN_SIZE, residence);
	step("rt: returned, residence", *residence);
	free(buf);
	return ((r == 0 || r == 1) && *residence) ? 0 : -3;
}

static void peek_ctx(u64 ctx, struct rt_ctx *c)
{
	for (u64 o = 0; o < sizeof *c; o += 8)
		((u64 *)c)[o / 8] = peek(ctx + o);
}

static void report_rt(u64 ctx)
{
	struct rt_ctx c;
	peek_ctx(ctx, &c);
	fprintf(rep, "ctx=%llx result=%d register=%d unregister=%d thread=%d state=%u mbox=%llx\n",
	        (unsigned long long)ctx, c.result, c.reg_ret, c.unreg_ret, c.thread_ret, c.thread_state,
	        (unsigned long long)c.mbox);
	fprintf(rep, "probe=%u attach=%u detach=%u attached=%u vid:pid=%04x:%04x dev=%x pipe=%d setcfg=%x asic=%08x\n",
	        c.probe_calls, c.attach_calls, c.detach_calls, c.attached, c.last_vidpid >> 16,
	        c.last_vidpid & 0xFFFF, c.dev_id, c.pipe, c.setcfg_ret, c.asic);
	fprintf(rep, "dongle %04x:%04x kind=%u, module kind=%u base=%llx\n", c.dev_vidpid >> 16, c.dev_vidpid & 0xFFFF,
	        c.dev_kind, c.mod_kind, (unsigned long long)c.mod_base);
}

/* Writes the rt2870.bin part used by RT3070 and later (bytes 4096..8191)
 * into the mailbox; the PC starts the upload with MB_FWLOAD. */
static int poke_firmware(const char *dir, u64 mbox)
{
	char path[512];
	snprintf(path, sizeof path, "%s/rt2870.bin", dir);
	FILE *f = fopen(path, "rb");
	if (!f) return -1;
	static u8 fw[8192] __attribute__((aligned(8)));
	long n = (long)fread(fw, 1, sizeof fw, f);
	fclose(f);
	if (n != 8192) return -2;
	for (int o = 0; o < 4096; o += 8)
		poke(mbox + MB_FW + o, *(u64 *)(fw + 4096 + o));
	return 0;
}

/* ---- driver mailbox client (same protocol as tools/rtctl.py) ---- */
static int mb_cmd(u64 mb, u32 cmd, const u32 *a, int na, const u64 *data, int nd)
{
	u32 seq = (u32)peek(mb);
	if ((u32)(peek(mb) >> 32) != seq) return -100;  /* a command is still running */
	u32 args[8] = {0};
	for (int i = 0; i < na && i < 8; i++) args[i] = a[i];
	for (int i = 0; i < nd; i++) poke(mb + MB_DATA + 8 * i, data[i]);
	poke(mb + 8, (u64)cmd << 32);
	for (int i = 0; i < 4; i++) poke(mb + 0x10 + 8 * i, (u64)args[2 * i] << 32 | args[2 * i + 1]);
	poke(mb, (u64)(seq + 1) << 32 | seq);
	for (int t = 0; t < 2000; t++) {             /* 10 s */
		if ((u32)peek(mb) == seq + 1) return (s32)(u32)peek(mb + 8);
		usleep(5000);
	}
	return -101;
}

static u64 mb_call(u64 mb, u64 opd, u64 a0, u64 a1, int *err)
{
	u64 v[8] = {opd, a0, a1, 0, 0, 0, 0, 0};
	*err = mb_cmd(mb, MB_CALL, NULL, 0, v, 8);
	return *err ? 0 : peek(mb + MB_DATA);
}

/* ---- kernel module (src/rt5370/mod, image from mkmod.py): rtmod.bin RT5370, rtlmod.bin RTL8192CU ---- */
#define MODIMG_MAGIC 0x52544D4F44494D47ULL /* "RTMODIMG" */
struct modimg { u64 magic; u32 img_size, mem_size, nrel, header_off; u64 reserved; };

static u8 *read_modimg(const char *dir, u32 kind, struct modimg *h)
{
	char path[512];
	snprintf(path, sizeof path, "%s/%s", dir, kind == RT_KIND_RTL8192C ? "rtlmod.bin" : "rtmod.bin");
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	u8 *img = NULL;
	if (fread(h, sizeof *h, 1, f) == 1 && h->magic == MODIMG_MAGIC && h->img_size <= h->mem_size &&
	    h->mem_size < 0x100000 && h->header_off + 48 <= h->img_size && h->nrel < 0x10000) {
		u32 sz = (h->mem_size + 7) & ~7U;
		img = memalign(16, sz + 4 * h->nrel);
		if (img) {
			memset(img, 0, sz);
			if (fread(img, 1, h->img_size, f) != h->img_size || fread(img + sz, 4, h->nrel, f) != h->nrel) {
				free(img);
				img = NULL;
			}
		}
	}
	fclose(f);
	return img;
}

/* Allocates a kernel block through the driver, relocates and writes the module,
 * calls its init and hands its command handler to the driver. Returns 0 or <0. */
static int load_module(const char *dir, u64 ctx, u64 mb, u32 kind, u32 attach_calls)
{
	struct modimg h;
	u8 *img = read_modimg(dir, kind, &h);
	if (!img) return -1;
	u32 sz = (h.mem_size + 7) & ~7U;
	int err;
	u64 base = mb_call(mb, OPD_ALLOC, sz, LV2_POOL, &err);
	step("mod: alloc", base);
	if (err || !base || !lv2_addr_ok(base) || !lv2_addr_ok(base + sz)) { free(img); return -2; }
	const u32 *rel = (const u32 *)(img + sz);
	for (u32 i = 0; i < h.nrel; i++) {
		if (rel[i] + 8 > h.img_size || rel[i] & 7) { free(img); unload_payload(base); return -3; }
		*(u64 *)(img + rel[i]) += base;
	}
	for (u32 o = 0; o < sz; o += 8)
		poke(base + o, *(u64 *)(img + o));
	free(img);
	u64 fl = base;
	u32 len = sz;
	if ((err = mb_cmd(mb, MB_FLUSH, &len, 1, &fl, 1))) { step("mod: flush failed", (u64)(s64)err); return -4; }
	u64 hd = base + h.header_off;
	if (peek(hd) != MOD_MAGIC) { unload_payload(base); return -5; }
	u64 init = peek(hd + 16), cmd = peek(hd + 24);
	s64 r = (s64)mb_call(mb, init, ctx, 0, &err);
	step("mod: init", (u64)r);
	if (err || r) { unload_payload(base); return -6; }
	poke(ctx + offsetof(struct rt_ctx, mod_kind), (u64)kind << 32 | attach_calls);   /* mod_kind, mod_attach */
	poke(ctx + offsetof(struct rt_ctx, mod_base), base);
	poke(ctx + offsetof(struct rt_ctx, mod_cmd), cmd);
	return 0;
}

/* Detaches the module from the driver and frees it unless a USB transfer still
 * points into it. Returns 0 when freed. */
static int unload_module(u64 ctx, u64 mb, u64 base)
{
	u64 hd = base;   /* mod_header is at offset 0 in every module image */
	poke(ctx + offsetof(struct rt_ctx, mod_cmd), 0);
	if (peek(hd) != MOD_MAGIC) return -2;
	int err;
	s64 r = (s64)mb_call(mb, peek(hd + 32), ctx, 0, &err);
	step("mod: exit", (u64)r);
	if (err || r) return -3;
	poke(ctx + offsetof(struct rt_ctx, mod_base), 0);
	unload_payload(base);
	return 0;
}

/* ---- WLAN driver autostart / switch ----
 * webMAN starts this app at boot ("Starte ... beim Booten"): then the driver is loaded if it
 * is enabled. A start by hand later toggles it and remembers the choice. */
#define RT_ENABLED "/dev_hdd0/tmp/rtwifi_enabled.txt"   /* "1" or "0"; missing = enabled */
#define BOOT_WINDOW_S 150

static u64 uptime_s(void)
{
	u64 tb;
	__asm__ volatile("mftb %0" : "=r"(tb));
	return tb / 79800000ULL;   /* timebase starts at power-on */
}

static int rt_enabled(void)
{
	FILE *f = fopen(RT_ENABLED, "r");
	if (!f)
		return 1;
	int c = fgetc(f);
	fclose(f);
	return c != '0';
}

static void rt_set_enabled(int on)
{
	FILE *f = fopen(RT_ENABLED, "w");
	if (f) { fputc(on ? '1' : '0', f); fclose(f); }
}

/* XMB notification through webMAN (best effort) */
static void popup(const char *text)
{
	if (netInitialize() < 0)
		return;
	int s = socket(AF_INET, SOCK_STREAM, 0);
	if (s >= 0) {
		struct sockaddr_in a;
		memset(&a, 0, sizeof a);
		a.sin_family = AF_INET;
		a.sin_port = htons(80);
		a.sin_addr.s_addr = htonl(0x7F000001);
		if (connect(s, (struct sockaddr *)&a, sizeof a) == 0) {
			char req[256], enc[160];
			int k = 0;
			for (const char *p = text; *p && k < (int)sizeof enc - 4; p++) {
				if (*p == ' ') { enc[k++] = '%'; enc[k++] = '2'; enc[k++] = '0'; }
				else enc[k++] = *p;
			}
			enc[k] = 0;
			int n = snprintf(req, sizeof req, "GET /popup.ps3?%s HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n", enc);
			send(s, req, n, 0);
			char buf[64];
			recv(s, buf, sizeof buf, 0);
		}
		close(s);
	}
	netDeinitialize();
}

static int mode_rt_body(const char *dir);

static int mode_rt(const char *dir)
{
	int boot = uptime_s() < BOOT_WINDOW_S;
	unsigned long long res = 0, t_load = 0;
	FILE *s = fopen(RT_STATE, "r");
	if (s) { if (fscanf(s, "%llx %llu", &res, &t_load) < 1) res = 0; fclose(s); }
	/* a state file from before the last power-on names memory that is gone */
	if (res) {
		struct rt_ctx c;
		peek_ctx(res + RT_CTX_OFF, &c);
		if (c.magic != RT_MAGIC || t_load > uptime_s()) {
			remove(RT_STATE);
			res = 0;
		}
	}
	step("rt: boot start", (u64)boot);
	if (boot) {
		if (res || !rt_enabled()) {
			fprintf(rep, "boot: driver %s, nothing to do\n", res ? "already loaded" : "disabled");
			fclose(rep);
			return 0;
		}
		return mode_rt_body(dir);
	}
	int was_loaded = res != 0;
	if (was_loaded)
		rt_set_enabled(0);   /* first, so the plugin does not load a module behind our back */
	FILE *b = fopen(RT_BUSY, "w");
	if (b) fclose(b);
	int r = mode_rt_body(dir);
	remove(RT_BUSY);
	if (!r) {
		rt_set_enabled(!was_loaded);
		popup(was_loaded ? "USB Wi-Fi driver: OFF" : "USB Wi-Fi driver: ON");
	} else if (was_loaded) {
		rt_set_enabled(1);
	}
	return r;
}

static int mode_rt_body(const char *dir)
{
	unsigned long long res = 0;
	FILE *s = fopen(RT_STATE, "r");
	if (s) { if (fscanf(s, "%llx", &res) != 1) res = 0; fclose(s); }
	if (res) {
		/* second start: stop the thread, unregister, free everything */
		u64 ctx = res + RT_CTX_OFF;
		struct rt_ctx c;
		peek_ctx(ctx, &c);
		if (c.magic != RT_MAGIC) { remove(RT_STATE); return fail("rt: no driver at saved address (rebooted?)", res); }
		if (c.mod_base && c.thread_state == 1) {
			int mr = unload_module(ctx, c.mbox, c.mod_base);
			fprintf(rep, "module unload: %d%s\n", mr, mr ? " (left in memory)" : "");
		}
		u64 qo = offsetof(struct rt_ctx, quit);
		u64 qv = peek(ctx + (qo & ~7ULL));
		poke(ctx + (qo & ~7ULL), (qo & 4) ? (qv | 1) : (qv | (1ULL << 32)));
		for (int i = 0; i < 40; i++) {
			peek_ctx(ctx, &c);
			if (c.thread_state != 1) break;
			usleep(50000);
		}
		usleep(100000);
		step("rt: thread state", c.thread_state);
		u64 tmp = 0;
		if (load_rt(dir, RT_OP_UNREGISTER, ctx, &tmp)) return fail("rt: unregister payload failed", 0);
		unload_payload(tmp);
		report_rt(ctx);
		peek_ctx(ctx, &c);
		step("rt: unregister", (u64)(s64)c.unreg_ret);
		if (c.unreg_ret == 0 && c.thread_state != 1) {
			if (c.mbox) unload_payload(c.mbox);
			unload_payload(res);
			fprintf(rep, "driver stopped, unregistered and freed\n");
		} else {
			fprintf(rep, "WARNING: driver not fully stopped, left in memory (reboot clears it)\n");
		}
		remove(RT_STATE);
		fclose(rep);
		beep(2);
		return 0;
	}
	u64 residence = 0;
	int e = load_rt(dir, RT_OP_REGISTER, 0, &residence);
	if (e) return fail("rt: load failed", e);
	u64 ctx = residence + RT_CTX_OFF;
	struct rt_ctx c;
	peek_ctx(ctx, &c);
	if (c.result != 0) {
		/* nothing registered (no memory or no thread): free what exists */
		report_rt(ctx);
		if (c.thread_ret == 0 && c.thread_state == 1) {
			fprintf(rep, "WARNING: registration failed with a running thread, left in memory\n");
		} else {
			if (c.mbox) unload_payload(c.mbox);
			unload_payload(residence);
		}
		return fail("rt: driver start failed", c.result);
	}
	s = fopen(RT_STATE, "w");
	if (s) { fprintf(s, "%llx %llu\n", (unsigned long long)residence, (unsigned long long)uptime_s()); fclose(s); }
	/* a dongle already plugged in attaches right after the registration */
	for (int i = 0; i < 30; i++) {
		peek_ctx(ctx, &c);
		if (c.attached)
			break;
		usleep(100000);
	}
	int fw = 0, mod = 1;
	if (c.attached) {
		if (c.dev_kind == RT_KIND_RT2800)
			fw = poke_firmware(dir, c.mbox);
		mod = load_module(dir, ctx, c.mbox, c.dev_kind, c.attach_calls);
	}
	usleep(500000);
	report_rt(ctx);
	fprintf(rep, "firmware staged: %d; module: %d (1 = no dongle yet: the plugin loads it on plug-in);"
	        " driver resident, start the app again to remove it\n", fw, mod);
	fclose(rep);
	if (uptime_s() >= BOOT_WINDOW_S)
		beep(1);
	return 0;
}

int main(int argc, char **argv)
{
	remove("/dev_hdd0/tmp/eurus_sniffer.steps");
	step("start", 0);
	rep = fopen(REPORT, "w");
	char dir[512] = "/dev_hdd0/game/EURUSNIF0/USRDIR";
	if (argc > 0 && argv[0]) {
		strncpy(dir, argv[0], sizeof dir - 1);
		char *slash = strrchr(dir, '/');
		if (slash) *slash = 0;
	}
	FILE *s = fopen(STATE_FILE, "r");
	unsigned long long residence = 0;
	if (s) {
		if (fscanf(s, "%llx", &residence) != 1) residence = 0;
		fclose(s);
	}
	if (!detect_peek(residence))
		return fail("lv2 peek (syscall 6) unavailable or not LV2 4.84 CEX; enable lv2 peek/poke in Rebug Toolbox", 0);
	if (residence)
		return dump_and_remove(residence);
	{
		FILE *rs = fopen(RT_STATE, "r");
		if (rs) { fclose(rs); return mode_rt(dir); }
	}
	char mode[16] = "dry";
	FILE *mf = fopen(MODE_FILE, "r");
	if (mf) { if (!fgets(mode, sizeof mode, mf)) strcpy(mode, "dry"); fclose(mf); }
	step(mode, 0);
	if (!strncmp(mode, "noop", 4)) return test_noop();
	if (!strncmp(mode, "rt", 2)) return mode_rt(dir);
	return install(dir, strncmp(mode, "hook", 4) != 0);
}
