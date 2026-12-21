/* Loader of the USB WLAN driver, shared by the VSH plugin (rtwifi.sprx) and the app
 * (EURUSNIF0): finds the module images, loads the driver payload with their USB IDs,
 * starts the module a dongle needs and takes the driver out again.
 *
 * Division of work (see drv.h): the kernel stops a module the moment it no longer fits
 * (dongle pulled, re-plugged, switched off) and raises an event. The loader starts the
 * module that fits, which needs its image from the HDD, and frees stopped ones. It is
 * level-triggered: rt_sync() compares what runs with what should run, so it does not
 * matter how many events came in between. */
#ifndef RTLOAD_H
#define RTLOAD_H
#include <ppu-types.h>
#ifndef SNIFFER_HOST_TYPES
#define SNIFFER_HOST_TYPES   /* u8..u64 from ppu-types.h */
#endif
#include "../drv/drv.h"
#include "../mod/mod.h"
#include "syms.h"

/* Everything the driver needs lives in the plugin's own folder, as PS3 plugins do:
 * rtwifi.sprx, rtdrv.bin (driver payload), one module per chip (*.bin) and firmware. */
#define RT_DIR     "/dev_hdd0/plugins/rtwifi"
#define RT_STATE   "/dev_hdd0/tmp/rtprobe.state"        /* "residence uptime" of the driver */
#define RT_ENABLED "/dev_hdd0/tmp/rtwifi_enabled.txt"   /* "0" = off; missing = on (boot setting) */
#define RT_SYMFILE "/dev_hdd0/tmp/rtwifi_syms.bin"      /* kernel symbols found for this firmware */
#define RT_MOD_MAX 16
#define RT_GONE    0xFFFFFFFFu                          /* rt_wait: the driver is not there */

struct rt_mod { char path[160]; char name[32]; char fw[32]; u32 nids, ids[255]; };

struct rt_loader {
	const char *dir;            /* where rtdrv.bin, the module images and firmware live */
	const char *guard;          /* file that exists while a module starts (plugin fail-safe), or 0 */
	struct rt_mod mod[RT_MOD_MAX];
	int nmod;                   /* modules found, sorted by file name: index + 1 = ID table value */
	u64 res;                    /* driver residence, 0 = none */
	u32 failed_attach;          /* attach whose module failed to start: not again until a new attach */
	int have_syms;              /* rt_resolve succeeded */
	struct sym_set syms;        /* kernel symbols of this firmware, handed to the driver */
};

/* provided by the user of the loader */
void rt_log(const char *msg, u64 v);

u64 rt_peek(u64 a);
void rt_poke(u64 a, u64 v);
void rt_peek_ctx(u64 ctx, struct rt_ctx *c);
long rt_file_read(const char *path, void *buf, u64 off, u64 len);
void rt_file_write(const char *path, const void *buf, u64 len);
int rt_enabled_file(void);
void rt_set_enabled_file(int on);
u64 rt_uptime_s(void);

int rt_scan(struct rt_loader *L);                     /* -> number of modules */
/* kernel symbols of the running firmware: cached file, then the 4.84 CEX table, then a full
 * search of the kernel image; each checked against the kernel. 0, or < 0 when this firmware
 * is not understood (then the driver is never loaded). */
int rt_resolve(struct rt_loader *L);
u64 rt_driver_find(void);                              /* residence of a running driver, or 0 */
int rt_driver_load(struct rt_loader *L, int enabled);  /* sets L->res */
int rt_driver_unload(struct rt_loader *L);             /* everything out of the kernel */

#define RT_SYNC_NONE    0
#define RT_SYNC_STARTED 1   /* the module for the attached dongle runs (name: rt_sync_name) */
#define RT_SYNC_STOPPED 2   /* a stopped module was freed */
int rt_sync(struct rt_loader *L);                      /* RT_SYNC_* or < 0: start failed */
const char *rt_sync_name(struct rt_loader *L);
/* No dongle took over the link a stopped module left (mbox link): tell the stack "link
 * lost", so it joins again through the internal Wi-Fi module. 1 = handed back, 0 = nothing
 * to hand back, < 0 = error. Call only while no module runs. */
#define RT_HANDBACK_MS 5000   /* time a pulled dongle has to be replaced before the handback */
int rt_handback(struct rt_loader *L);

u32 rt_wait(struct rt_loader *L, u32 seen);            /* blocks until ctx->gen != seen, at most ~1 s (then returns seen); RT_GONE */
void rt_notify(struct rt_loader *L);
void rt_set_enabled(struct rt_loader *L, int on);      /* kernel switch (+ event) */
void rt_set_daemon(struct rt_loader *L, int on);
#endif
