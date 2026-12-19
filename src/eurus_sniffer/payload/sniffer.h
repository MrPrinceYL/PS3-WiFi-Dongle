/* Shared layout between the eurus_sniffer kernel payload and the userland app.
 * Addresses: LV2 4.84 CEX, verified in docs/05_Ghidra_LV2_Network.md and
 * cross-checked with Mamba lv2/include/lv2/symbols_482C-489C.h. */
#ifndef SNIFFER_H
#define SNIFFER_H

#if !defined(__ASSEMBLER__) && !defined(SNIFFER_HOST_TYPES)
typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef long long s64;
#endif

#define LV2_TOC               0x800000000034FBB0ULL
#define LV2_SYSCALL_TABLE     0x8000000000363BE0ULL
#define LV2_SYSCALL_TABLE_726 (LV2_SYSCALL_TABLE + 726 * 8)
#define LV2_OPD_SC726         0x8000000000320DA0ULL /* sys_net_eurus_post_command 0x1211CC */
#define LV2_OPD_COPYIN        0x8000000000320C68ULL /* copyin(user, kdst, len) 0x120B3C */
#define LV2_OPD_ALLOC         0x80000000005122C0ULL /* alloc(size, pool) 0x64824 */
#define LV2_POOL              0x27                  /* Cobra malloc()/free() pool */

#define SNIFF_MAGIC        0x45555255534C4F47ULL /* "EURUSLOG" */
#define SNIFF_VERSION      3
#define SNIFF_DRYRUN       0x44525952554E2121ULL /* "DRYRUN!!" preset by the app */
#define SNIFF_DRY_OK       0x4452594F4B4F4B21ULL /* "DRYOKOK!" set by the payload */
#define SNIFF_CTX_OFF      0x800    /* code must stay below this */
#define SNIFF_CHUNK        0x2000   /* one log entry per kernel allocation (8 KiB proven safe) */
#define SNIFF_NENT_MAX     32
#define SNIFF_BUFMAX       0xF00    /* bytes kept of request and of response */
#define SNIFF_RET_PENDING  0x7FFFFFFFLL

#ifndef __ASSEMBLER__
struct sniff_ent {          /* lives in its own SNIFF_CHUNK allocation */
	u32 seq;
	u32 done;      /* seq+1 once the call returned */
	s32 cmd;
	u32 pad;
	u64 len;
	s64 ret;
	u8 in[SNIFF_BUFMAX];
	u8 out[SNIFF_BUFMAX];
};

struct sniff_ctx {          /* at payload + SNIFF_CTX_OFF */
	u64 magic;
	u32 version;
	u32 nent;      /* chunks actually allocated */
	u32 bufmax;
	volatile u32 count;
	u64 orig_desc; /* original syscall 726 table value */
	u64 self;      /* kernel address of this payload */
	u64 my_desc[2];/* {sc726_stub, kernel TOC} */
	u64 ent[SNIFF_NENT_MAX]; /* kernel addresses of struct sniff_ent chunks */
};

#define SNIFF_TOTAL_SIZE (SNIFF_CTX_OFF + sizeof(struct sniff_ctx))
#endif
#endif
