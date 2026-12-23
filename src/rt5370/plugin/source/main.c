/*
 * rtwifi: VSH plugin (Cobra boot_plugins.txt), the resident half of the USB WLAN driver.
 * At XMB start it loads the driver payload (USB IDs from every module image in DIR) and
 * starts the module at once: a dongle plugged in at boot is claimed before the XMB reports
 * it as an unknown device, and netctl's first join already goes through the dongle (a later
 * takeover broke a join in progress: XMB error 8013013D). Then it sleeps in the driver's
 * event syscall. Each attach, detach or switch by
 * the app wakes it; it then starts the module the attached dongle needs and frees one the
 * kernel stopped (src/rt5370/loader). So dongles can be swapped while the console runs,
 * and a new module is just a new file in DIR.
 *
 * Fail-safe: a guard file exists while the driver loads or a module starts. If a boot
 * finds it, the last attempt did not finish (hang, power cut): the driver is switched off
 * and not loaded in that boot.
 */
#include <string.h>
#include <stdio.h>
#include <ppu-lv2.h>
#include <sys/file.h>
#include <sys/systime.h>
#include <sys/moduleexport.h>
#include <vsh/vsh.h>
#include <vsh/plugin.h>
#define SNIFFER_HOST_TYPES /* u8..u64 come from ppu-types.h */
#include "rtload.h"

SYS_MODULE_INFO(rtwifi, 0, 1, 0);
SYS_MODULE_START(plugin_start);
SYS_MODULE_STOP(plugin_stop);

#define RT_GUARD   "/dev_hdd0/tmp/rtwifi_boot.txt"
#define RT_LOG     "/dev_hdd0/tmp/rtwifi_plugin.txt"

static vsh_plugin_thread worker;
static struct rt_loader L;   /* .bss: the module list is large */
static char logbuf[1024];
static int loglen;

void rt_log(const char *msg, u64 v)
{
	if (loglen > (int)sizeof logbuf - 80)
		loglen = 0;   /* long uptime: keep the latest lines */
	loglen += snprintf(logbuf + loglen, sizeof logbuf - loglen, "%s 0x%llx\n", msg, (unsigned long long)v);
}

static void save_log(void)
{
	rt_file_write(RT_LOG, logbuf, loglen);
}

static int pause_ms(vsh_plugin_thread *t, u32 ms)
{
	while (ms > 0 && !vshPluginShouldStop(t)) {
		u32 step = ms < 100 ? ms : 100;
		sysUsleep(step * 1000);
		ms -= step;
	}
	return !vshPluginShouldStop(t);
}

/* driver of this boot: the app's, or ours */
static int start_driver(void)
{
	if ((L.res = rt_driver_find())) {
		rt_log("driver already loaded", L.res);
		return 0;
	}
	char g;
	if (rt_file_read(RT_GUARD, &g, 0, 1) >= 0) {
		/* the last load or module start never finished: do not try again by itself */
		sysLv2FsUnlink(RT_GUARD);
		rt_set_enabled_file(0);
		rt_log("last start did not finish: switched off", 0);
		vshNotify("USB Wi-Fi driver: last start failed, switched off");
		return -1;
	}
	/* loaded also when switched off: it then only waits, and the app switches it in the kernel.
	 * The guard also covers the symbol search (a full kernel scan on an unknown firmware). */
	rt_file_write(RT_GUARD, "1", 1);
	if (rt_resolve(&L)) {   /* also fails without syscall 6 (peek) */
		sysLv2FsUnlink(RT_GUARD);
		vshNotify("USB Wi-Fi driver: this firmware is not supported");
		return -1;
	}
	int r = rt_driver_load(&L, rt_enabled_file());
	sysLv2FsUnlink(RT_GUARD);
	rt_log("driver load", (u64)(s64)r);
	if (r)
		vshNotify("USB Wi-Fi driver: load error");
	return r;
}

/* A notification while a game or app is in front, starting or exiting is lost: the app
 * switching the driver exits right after, and the XMB takes a few seconds to come back.
 * At boot the running mode says XMB long before the XMB can show anything, so the XMB's
 * own plugin must be loaded too (explore_plugin, as webMAN checks it).
 * Wait (bounded) until both have held for 4 s. */
static void notify(vsh_plugin_thread *t, const char *msg)
{
	int stable = 0;
	for (int ms = 0; ms < 90000 && stable < 4000; ms += 250) {
		stable = vshmain_get_running_mode() == VSH_RUNNING_XMB && paf_view_find("explore_plugin") ? stable + 250 : 0;
		if (!pause_ms(t, 250))
			return;
	}
	rt_log(msg, (u64)vshmain_get_running_mode());
	vshNotify(msg);
}

static void run(vsh_plugin_thread *t)
{
	L.dir = RT_DIR;
	L.guard = RT_GUARD;
	rt_log("modules", rt_scan(&L));
	if (start_driver()) {
		save_log();
		return;
	}
	rt_set_daemon(&L, 1);
	save_log();
	u32 seen = 0;
	int was_enabled = -1, was_running = 0;
	u64 handback_at = 0;   /* µs: hand the link back to the internal module, 0 = nothing pending */
	while (!vshPluginShouldStop(t)) {
		struct rt_ctx c;
		rt_peek_ctx(L.res + RT_CTX_OFF, &c);
		seen = c.gen;   /* read first: an event during rt_sync wakes the wait right away */
		int r = rt_sync(&L);
		rt_peek_ctx(L.res + RT_CTX_OFF, &c);
		/* a module counts as gone once the kernel stopped it, also when its block could
		 * not be freed (a pulled dongle can leave USB transfers that never complete) */
		int running = c.mod_base != 0, gone = was_running && !running;
		char msg[80];
		msg[0] = 0;
		if (r == RT_SYNC_STARTED)
			snprintf(msg, sizeof msg, "USB Wi-Fi: %s active", rt_sync_name(&L));
		else if (r < 0)
			snprintf(msg, sizeof msg, "USB Wi-Fi: dongle %04x:%04x could not be started (%d)",
			         c.dev_vidpid >> 16, c.dev_vidpid & 0xFFFF, r);
		else if (was_enabled >= 0 && (int)c.enabled != was_enabled)
			snprintf(msg, sizeof msg, c.enabled ? "USB Wi-Fi: on, no dongle plugged in" : "USB Wi-Fi: off");
		else if (gone && !c.attached)
			snprintf(msg, sizeof msg, "USB Wi-Fi: dongle removed");
		was_enabled = (int)c.enabled;
		/* a stopped module leaves its link for the next one: switched off, the internal
		 * module gets it back at once; a pulled dongle has RT_HANDBACK_MS to be replaced */
		if (running)
			handback_at = 0;
		else if (gone)
			handback_at = sysGetSystemTime() + (c.enabled ? RT_HANDBACK_MS * 1000ULL : 0);
		was_running = running;
		if (handback_at && sysGetSystemTime() >= handback_at) {
			handback_at = 0;
			if (rt_handback(&L))
				r = RT_SYNC_STOPPED;   /* log it */
		}
		if (gone) {
			rt_log("mod: stopped, last exit result", (u64)(s64)c.stop_ret);   /* != 0: block left in memory */
			r = r ? r : RT_SYNC_STOPPED;   /* log it */
		}
		if (msg[0])
			notify(t, msg);
		if (r != RT_SYNC_NONE)
			save_log();
		u32 g;
		while ((g = rt_wait(&L, seen)) == seen && !vshPluginShouldStop(t) &&
		       !(handback_at && sysGetSystemTime() >= handback_at))
			;   /* no event yet: the wait returns once a second so a stop or the handback is seen */
		if (g == RT_GONE)
			return;   /* driver taken down (power-off, the app, or our process ends): touch nothing */
	}
	if (L.res && rt_peek(L.res + RT_CTX_OFF) == RT_MAGIC)
		rt_set_daemon(&L, 0);
}

int plugin_start(size_t args, void *argp)
{
	vshPluginThreadStart(&worker, run, 1000, 0x4000, "rtwifi");
	return SYS_PRX_RESIDENT;
}

int plugin_stop(size_t args, void *argp)
{
	worker.stop = 1;
	rt_notify(&L);   /* wake the event wait */
	vshPluginThreadStop(&worker);
	return SYS_PRX_STOP_OK;
}
