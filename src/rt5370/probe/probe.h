/* rt5370 probe test: kernel USB driver (LDD) skeleton for 148F:5370 on LV2 4.84 CEX.
 * Shared by the payload and the loader app. */
#ifndef RTPROBE_H
#define RTPROBE_H

#if !defined(__ASSEMBLER__) && !defined(SNIFFER_HOST_TYPES)
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef long long s64;
#endif

#define K(x) (0x8000000000000000ULL + (x))
/* usbd kernel API (OPD addresses), same order/semantics as userland cellUsbd */
#define OPD_USBD_REGISTER_LDD    K(0x33D918) /* (ldd*)  -> probes devices already present */
#define OPD_USBD_UNREGISTER_LDD  K(0x33D900) /* (ldd*) */
#define OPD_USBD_OPEN_PIPE       K(0x33D8E8) /* (dev_id, ep_desc* or 0 = control) -> pipe */
#define OPD_USBD_CLOSE_PIPE      K(0x33D8D0) /* (pipe) */
#define OPD_USBD_SCAN_DESC       K(0x33D8B8) /* (dev_id, prev, type) -> desc* */
#define OPD_USBD_CONTROL         K(0x33D8A0) /* (pipe, req*, buf, cb, arg) */
#define OPD_SLEEP_US             K(0x304E88) /* timer_usleep(us) 0x13A6C */
#ifndef LV2_TOC
/* usbd internals, used only for diagnostics */
#define USBD_GLOBAL_PTR          K(0x474C10) /* -> usbd object */
#define OPD_USBD_FIND_DEV        K(0x33C6B8) /* (usbd, dev_id) -> dev */
#define OPD_USBD_IFACE_INFO      K(0x33C6A0) /* (usbd, dev, iface*, &ifnum, &cfg) */
#define OPD_USBD_SET_CONFIG      K(0x33CB50) /* (usbd, dev, cfg) */
#define LV2_TOC                  K(0x34FBB0)
#endif

#define RT_MAGIC   0x5254353337304B4DULL /* "RT5370KM" */
#define RT_OP_REGISTER   1
#define RT_OP_UNREGISTER 2
#define RT_CTX_OFF 0x800
#define RT_NREG    4

#ifndef __ASSEMBLER__
struct rt_ctx {
	u64 magic;
	u32 op;        /* preset by the app */
	s32 result;    /* of this run */
	u64 self;
	u64 target;    /* RT_OP_UNREGISTER: ctx address of the resident payload */
	u64 ldd[4];    /* {name, &probe_desc, &attach_desc, &detach_desc} */
	u64 d_probe[2], d_attach[2], d_detach[2], d_cb[2];
	u64 name[2];
	/* diagnostics, read by the app via lv2 peek */
	u32 probe_calls, attach_calls, detach_calls, cb_calls;
	u32 last_dev, last_vidpid;
	u32 dev_id;
	s32 pipe;
	s32 reg_ret;
	s32 unreg_ret;
	volatile u32 cb_flag;
	s32 cb_result;
	s32 cb_count;
	u32 pad;
	u32 reg_addr[RT_NREG];
	s32 xfer_ret[RT_NREG];
	u32 reg_val[RT_NREG];
	u64 diag_dev, diag_iface;
	s32 diag_info_ret, diag_ifnum, diag_cfg, diag_setcfg_ret;
	u8 req[8];
	u8 buf[8];
};
_Static_assert(sizeof(struct rt_ctx) <= 0x200, "rt_ctx must fit the padding in mkpad.py");
#endif
#endif
