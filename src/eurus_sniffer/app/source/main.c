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
#include "../../../rt5370/loader/rtload.h"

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

/* ---- mode "rt": USB WLAN driver, through the loader shared with the plugin (src/rt5370/loader) ----
 * With the plugin running (ctx->daemon) the app is only the switch: it flips ctx->enabled,
 * the kernel stops the module and the plugin starts it again. Without the plugin the app
 * loads and removes the driver itself (no dongle swap then). webMAN may start the app at
 * boot: then the driver is loaded if it is enabled and not there yet. */
#define BOOT_WINDOW_S 150

void rt_log(const char *msg, u64 v)
{
	step(msg, v);
}

static void report_rt(struct rt_loader *L)
{
	struct rt_ctx c;
	u64 ctx = L->res + RT_CTX_OFF;
	rt_peek_ctx(ctx, &c);
	fprintf(rep, "ctx=%llx result=%d register=%d unregister=%d thread=%d state=%u mbox=%llx syscall=%u\n",
	        (unsigned long long)ctx, c.result, c.reg_ret, c.unreg_ret, c.thread_ret, c.thread_state,
	        (unsigned long long)c.mbox, c.sc_num);
	fprintf(rep, "probe=%u attach=%u detach=%u attached=%u vid:pid=%04x:%04x dev=%x pipe=%d setcfg=%x asic=%08x\n",
	        c.probe_calls, c.attach_calls, c.detach_calls, c.attached, c.last_vidpid >> 16,
	        c.last_vidpid & 0xFFFF, c.dev_id, c.pipe, c.setcfg_ret, c.asic);
	fprintf(rep, "dongle %04x:%04x needs module %u; running module %u at %llx; enabled=%u plugin=%u gen=%u\n",
	        c.dev_vidpid >> 16, c.dev_vidpid & 0xFFFF, c.dev_mod, c.mod_slot, (unsigned long long)c.mod_base,
	        c.enabled, c.daemon, c.gen);
	for (int i = 0; i < L->nmod; i++)
		fprintf(rep, "module %d: %s (%u USB IDs) %s\n", i + 1, L->mod[i].name, L->mod[i].nids, L->mod[i].path);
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

/* driver in (without the plugin): load it, start the module of a dongle already plugged in */
static int rt_on(struct rt_loader *L)
{
	int e = rt_driver_load(L, 1);
	if (e)
		return fail("rt: driver load failed", e);
	struct rt_ctx c;
	for (int i = 0; i < 30; i++) {   /* a plugged-in dongle attaches right after the registration */
		rt_peek_ctx(L->res + RT_CTX_OFF, &c);
		if (c.attached)
			break;
		usleep(100000);
	}
	int r = rt_sync(L);
	report_rt(L);
	fprintf(rep, "driver loaded; module: %d (%s)\n", r, r == RT_SYNC_STARTED ? rt_sync_name(L) : "no dongle yet");
	return 0;
}

static int mode_rt(const char *dir)
{
	static struct rt_loader L;
	L.dir = dir;
	step("rt: modules", (u64)rt_scan(&L));
	L.res = rt_driver_find();
	if (!L.res && !L.nmod) {
		popup("USB Wi-Fi: plugin not installed (" RT_DIR ")");
		return fail("no driver files in " RT_DIR, 0);
	}
	struct rt_ctx c;
	if (L.res)
		rt_peek_ctx(L.res + RT_CTX_OFF, &c);
	/* an autostart at boot (no plugin) loads the driver and never switches it off; with the
	 * plugin running every start is the user's and switches */
	int boot = rt_uptime_s() < BOOT_WINDOW_S && !(L.res && c.daemon);
	step("rt: boot start", (u64)boot);
	if (boot) {
		if (L.res || !rt_enabled_file())
			fprintf(rep, "boot: driver %s, nothing to do\n", L.res ? "already loaded" : "disabled");
		else
			rt_on(&L);
		fclose(rep);
		return 0;
	}
	int on, plugin = 0;
	if (L.res) {
		if (c.daemon) {
			/* the plugin runs: switch in the kernel, the plugin does the rest */
			on = !c.enabled;
			plugin = 1;
			rt_set_enabled(&L, on);
			fprintf(rep, "switched %s (plugin active)\n", on ? "on" : "off");
			report_rt(&L);
		} else {
			on = 0;
			report_rt(&L);
			int r = rt_driver_unload(&L);
			fprintf(rep, "driver unload: %d%s\n", r, r ? " (left in memory, a reboot clears it)" : "");
		}
	} else {
		on = 1;
		if (rt_on(&L))
			return -1;
	}
	rt_set_enabled_file(on);
	fclose(rep);
	/* with the plugin, it shows the result once the XMB is back in front (a notification
	 * while this app runs or exits is lost) */
	if (!plugin)
		popup(on ? "USB Wi-Fi driver: ON" : "USB Wi-Fi driver: OFF");
	beep(on ? 1 : 2);
	return 0;
}

/* The app is the optional on/off switch of the rtwifi plugin (mode "rt", the default). The
 * driver files are the plugin's (RT_DIR): deleting the app changes nothing about them.
 * Other modes (MODE_FILE) are the developer's EurusCom capture tools, LV2 4.84 CEX only. */
int main(int argc, char **argv)
{
	remove("/dev_hdd0/tmp/eurus_sniffer.steps");
	step("start", 0);
	rep = fopen(REPORT, "w");
	char mode[16] = "rt";
	FILE *mf = fopen(MODE_FILE, "r");
	if (mf) { if (!fgets(mode, sizeof mode, mf)) strcpy(mode, "rt"); fclose(mf); }
	step(mode, 0);
	if (!strncmp(mode, "rt", 2))
		return mode_rt(RT_DIR);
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
	if (!strncmp(mode, "noop", 4)) return test_noop();
	return install(dir, strncmp(mode, "hook", 4) != 0);
}
