/* WLAN driver payload: kernel USB LDD for the dongles in the ID table (filled by the
 * loader from the module images before loading), a mailbox thread for the module and the
 * PC tools (lv2 peek/poke through webMAN), and an event syscall for the loader.
 * LV2 4.84 CEX only.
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
#define OPD_USBD_REGISTER_LDD    K(0x33D918) /* (ldd*) */
#define OPD_USBD_UNREGISTER_LDD  K(0x33D900) /* (ldd*) */
#define OPD_USBD_OPEN_PIPE       K(0x33D8E8) /* (dev_id, ep_desc* | 0) -> pipe */
#define OPD_USBD_CLOSE_PIPE      K(0x33D8D0) /* (pipe) */
#define OPD_USBD_SCAN_DESC       K(0x33D8B8) /* (dev_id, prev, type) -> desc* */
#define OPD_USBD_CONTROL         K(0x33D8A0) /* (pipe, setup*, buf, cb, arg) */
#define USBD_GLOBAL_PTR          K(0x474C10)
#define OPD_USBD_FIND_DEV        K(0x33C6B8) /* (usbd, dev_id) -> dev */
#define OPD_USBD_IFACE_INFO      K(0x33C6A0) /* (usbd, dev, iface*, &ifnum, &cfg) */
#define OPD_USBD_SET_CONFIG      K(0x33CB50) /* (usbd, dev, cfg) */
#define OPD_SLEEP_US             K(0x304E88) /* timer_usleep(us) */
#define OPD_ALLOC                K(0x5122C0) /* alloc(size, pool) */
#define OPD_THREAD_CREATE        K(0x512370) /* (u64 *id, entry_opd, arg, prio, stack, flags, name) */
#define OPD_THREAD_EXIT          K(0x512380) /* (val) */
#ifndef LV2_TOC
#define LV2_TOC                  K(0x34FBB0)
#endif
#define LV2_POOL 0x27

#define RT_MAGIC   0x5254353337304B4DULL /* "RT5370KM" */
#define RT_OP_REGISTER   1
#define RT_OP_UNREGISTER 2
#define RT_CTX_OFF 0x1400   /* code must stay below this */
#define RT_CTX_SIZE 0x200
/* ID table at payload + RT_IDS_OFF: RT_IDS_MAX pairs of u32 {vid << 16 | pid, module},
 * ended by vidpid 0. module = 1-based index into the loader's module list (sorted file
 * names). Empty table: 148F:5370 as module 1. */
#define RT_IDS_OFF 0x1600
#define RT_IDS_MAX 256   /* RT_BIN_SIZE 0x1E00: Cobra payloads stay <= 8 KB */
#define RT_BIN_SIZE (RT_IDS_OFF + RT_IDS_MAX * 8)

/* event syscall: the first free slot of RT_SC_FIRST..RT_SC_LAST (ctx->sc_num) */
#define RT_SC_FIRST 880
#define RT_SC_LAST  889
#define SC_TABLE     K(0x363BE0)
#define SC_ENOSYS    K(0x33EBF0)   /* OPD every unused slot points to */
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
};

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
};
_Static_assert(sizeof(struct rt_ctx) <= RT_CTX_SIZE, "rt_ctx too big");
_Static_assert(__builtin_offsetof(struct rt_ctx, mod_slot) % 8 == 0, "mod_slot/mod_attach poked as one u64");
_Static_assert(__builtin_offsetof(struct rt_ctx, enabled) % 8 == 0, "enabled/daemon poked as one u64");
_Static_assert(__builtin_offsetof(struct mbox, data) == MB_DATA, "mbox layout");
_Static_assert(__builtin_offsetof(struct mbox, fw) == MB_FW, "mbox layout");
#endif
#endif
