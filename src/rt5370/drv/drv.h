/* WLAN driver payload: kernel USB LDD for the dongles in the ID table (filled by the
 * loader from the module images before loading), a mailbox thread for the module and the
 * PC tools (lv2 peek/poke through webMAN), and an event syscall for the loader.
 * Kernel addresses come from the symbol table the loader fills (RT_SYMS_OFF).
 *
 * Who does what: the kernel side stops the module the moment it no longer fits (dongle
 * pulled, a new attach, switched off) because that needs no files. Starting a module
 * needs its image from the HDD, so that is the loader's job (src/rt5370/loader): it
 * sleeps in RT_SC_WAIT and is woken by every attach, detach and switch.
 * Shared by the payload, the loader app and tools/rtctl.py (offsets!). */
#ifndef RTDRV_H
#define RTDRV_H

#if !defined(__ASSEMBLER__) && !defined(SNIFFER_HOST_TYPES)
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef long long s64;
#endif

#define K(x) (0x8000000000000000ULL + (x))
#include "syms.h"
#define LV2_POOL 0x27

#define RT_MAGIC   0x5254353337304B4DULL /* "RT5370KM" */
#define RT_OP_REGISTER   1
#define RT_OP_UNREGISTER 2
#define RT_CTX_OFF 0x1600   /* code must stay below this */
#define RT_CTX_SIZE 0x200
/* ID table at payload + RT_IDS_OFF: RT_IDS_MAX pairs of u32 {vid << 16 | pid, module},
 * ended by vidpid 0. module = 1-based index into the loader's module list (sorted file
 * names). Empty table: 148F:5370 as module 1. */
#define RT_IDS_OFF 0x1800
#define RT_IDS_MAX 192   /* 97 IDs in use (RT5370 24, RTL8192CU 73) */
/* kernel symbols at payload + RT_SYMS_OFF: SYM_N addresses (syms.h) the loader found for this
 * firmware (src/rt5370/loader/syms.c). The payload and the module call the kernel only
 * through them. */
#define RT_SYMS_OFF 0x1E00
#define RT_SYMS_MAX 64
#define RT_BIN_SIZE (RT_SYMS_OFF + RT_SYMS_MAX * 8)   /* 8 KB: larger Cobra payloads froze the console */
#define RT_SYMS(c) ((const u64 *)((const u8 *)(c) - RT_CTX_OFF + RT_SYMS_OFF))
#define SYM(c, n) (RT_SYMS(c)[SYM_##n])

/* event syscall: the first free slot of RT_SC_FIRST..RT_SC_LAST (ctx->sc_num) */
#define RT_SC_FIRST 880
#define RT_SC_LAST  889
#define SYNC_PRIORITY 2
#define SYNC_NOT_PROCESS_SHARED 0x200
#define LV2_ETIMEDOUT   0x8001000Bu   /* semaphore wait: time limit reached */
#define RT_WAIT_TICK_US 1000000   /* RT_SC_WAIT returns at least this often */
#define RT_SEM_MAX 0x10000   /* surplus posts (nobody blocked yet) only cause one extra check each */
#define RT_SC_WAIT   1   /* (seen) -> ctx->gen; sleeps while gen == seen (and the driver lives) */
#define RT_SC_NOTIFY 2   /* gen++: wakes the waiter (after changing ctx->enabled, at plugin stop) */

/* mailbox commands */
#define MB_PING   1  /* ret = 0x1234 */
#define MB_CTRL   2  /* a0 reqtype, a1 req, a2 value, a3 index, a4 len; data in/out; a5 cb result, a6 cb count */
#define MB_FWLOAD 3  /* multi-write fw[0..a1) to register a0 in 64-byte chunks */
#define MB_PEEK   4  /* data[0..8) = kernel address, a0 = len -> data */
#define MB_CALL   5  /* data = {opd, arg0..arg6} as u64 -> data[0..8) = return value */
#define MB_FLUSH  6  /* data[0..8) = address, a0 = len: make freshly written code executable */
#define MB_QUIT   9
#define MB_MODULE 0x100 /* commands >= this go to the loaded module: ctx->mod_cmd(ctx, mbox) */

#define MB_SIZE   0x3000
#define MB_DATA   0x40
#define MB_FW     0x1040
#define MB_MAXLEN 0x1000

#ifndef __ASSEMBLER__
struct mbox {               /* separate kernel block of MB_SIZE */
	volatile u32 req;   /* PC: increment after filling cmd/args/data */
	volatile u32 done;  /* driver: = req when finished */
	u32 cmd;
	s32 ret;
	u32 a[8];
	u32 count;          /* commands executed */
	u32 pad[3];
	u8 data[MB_MAXLEN]; /* at MB_DATA */
	u8 fw[MB_MAXLEN];   /* at MB_FW, filled by the app */
	/* The network the stack was joined to when a module stopped (switched off, dongle
	 * swapped). The next module joins it again by itself: the stack never saw the link go,
	 * so it must not be told "link lost" (the XMB would show a connection error). If no
	 * module takes it over (switched off, dongle pulled and not replaced), the loader hands
	 * it back: rt_handback() clears it and tells the stack, which then uses the internal
	 * Wi-Fi module again. */
	struct mb_link {
		u32 magic;      /* MB_LINK_MAGIC while valid */
		u8 ssid_len, channel, pad[2];
		u8 ssid[32];
		char pass[68];
	} link;
	/* Event the loader hands to the stack when no module takes the link over: the stack
	 * then joins again through the internal Wi-Fi module (rt_handback). */
	u8 ev[0x40] __attribute__((aligned(8)));
};
#define MB_LINK_MAGIC 0x4C494E4Bu   /* "LINK" */

struct rt_ctx {             /* at payload + RT_CTX_OFF */
	u64 magic;
	u32 op;
	s32 result;
	u64 self;
	u64 target;
	u64 ldd[4];
	u64 d_probe[2], d_attach[2], d_detach[2], d_cb[2], d_thread[2];
	u64 name[2];
	u64 tname[2];
	u64 mbox;           /* struct mbox * */
	u64 thread_id;
	volatile u32 quit;
	volatile u32 thread_state; /* 1 running, 2 leaving */
	s32 thread_ret;
	u32 probe_calls, attach_calls, detach_calls;
	u32 last_vidpid;
	volatile u32 attached;
	u32 dev_id;
	s32 pipe;
	s32 setcfg_ret;
	s32 reg_ret, unreg_ret;
	u32 asic;           /* MAC_CSR0 read at attach */
	volatile u32 cb_flag;
	s32 cb_result, cb_count;
	u8 setup[8];
	u64 mod_cmd;        /* OPD of the module's command handler, 0 = none (set last by the loader) */
	u64 mod_base;       /* block of the running module */
	u32 dev_vidpid;     /* attached dongle */
	u32 dev_mod;        /* module it needs (ID table), 0 = none attached since load */
	u32 mod_slot;       /* module that runs (set by the loader) */
	u32 mod_attach;     /* attach_calls when it was loaded */
	/* events (RT_SC_WAIT); kernel-written and user-written words kept in separate u64s,
	 * because user space pokes whole u64s */
	volatile u32 gen;   /* +1 on attach, detach, module stopped, RT_SC_NOTIFY */
	volatile u32 waiters;
	volatile u32 enabled;   /* 0: the kernel stops the module and the loader starts none */
	u32 daemon;         /* 1 while the plugin's event loop runs (the app then only switches) */
	u32 sc_num;         /* hooked syscall, 0 = none */
	s32 stop_ret;       /* last mod_exit result of a kernel-side stop */
	u32 stop_tries;
	u32 stop_due;       /* thread rounds until the next try */
	u64 sc_saved;       /* what the slot held */
	u64 d_sys[2];       /* OPD of the syscall entry */
	u64 mod_stale;      /* block of a module the kernel stopped: the loader frees it */
	u64 sem[7];         /* kernel semaphore (sema_t) RT_SC_WAIT sleeps on; posted by event() */
	u64 off_saved;      /* syscall 379 (sys_sm_shutdown) before we took it, 0 = not ours */
	u64 d_off[2];       /* OPD of our entry for it */
	u32 off_seen;       /* power-off/reboot ran through it */
	u32 off_pad;
};
_Static_assert(sizeof(struct rt_ctx) <= RT_CTX_SIZE, "rt_ctx too big");
_Static_assert(__builtin_offsetof(struct rt_ctx, mod_slot) % 8 == 0, "mod_slot/mod_attach poked as one u64");
_Static_assert(__builtin_offsetof(struct rt_ctx, enabled) % 8 == 0, "enabled/daemon poked as one u64");
_Static_assert(__builtin_offsetof(struct mbox, data) == MB_DATA, "mbox layout");
_Static_assert(__builtin_offsetof(struct mbox, fw) == MB_FW, "mbox layout");
_Static_assert(sizeof(struct mbox) <= MB_SIZE, "mbox layout");
#endif
#endif
