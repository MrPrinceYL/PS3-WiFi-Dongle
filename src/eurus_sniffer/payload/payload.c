/*
 * eurus_sniffer kernel payload (LV2 4.84 CEX only).
 *
 * Loaded by Cobra syscall 8 opcode 0x6CE1 (RUN_PAYLOAD_DYNAMIC): the raw
 * binary is copied into one kernel heap block and its first byte is called
 * with r2 = kernel TOC. The binary is kept small (< 2 KiB) on purpose: Cobra
 * 8.1 froze when asked to copy a 150 KiB payload. The log itself lives in
 * separate 8 KiB blocks that this code allocates and checks one by one.
 *
 * It replaces syscall table entry 726 (sys_net_eurus_post_command) with a
 * wrapper recording command code, request, response and return value of
 * every call. Nothing outside RAM is touched; the app restores the entry and
 * frees all blocks (Cobra 0x6CE3 = free() = dealloc(ptr, 0x27)).
 *
 * Constraints: position independent, no TOC use (no globals, no string
 * literals, no jump tables, no implicit memset/memcpy). Kernel functions
 * are called through their OPD descriptors, which load the kernel TOC.
 */
#include "sniffer.h"

typedef long (*sc726_fn)(long cmd, u64 ubuf, u64 len);
typedef int (*copyin_fn)(u64 user_src, void *kdst, u64 len);
typedef void *(*alloc_fn)(u64 size, u64 pool);

static inline struct sniff_ctx *ctx_of(u8 *base)
{
	return (struct sniff_ctx *)(base + SNIFF_CTX_OFF);
}

static inline u32 atomic_inc(volatile u32 *p)
{
	u32 old, tmp;
	__asm__ volatile(
		"1: lwarx %0,0,%2\n"
		"   addi %1,%0,1\n"
		"   stwcx. %1,0,%2\n"
		"   bne- 1b\n"
		: "=&r"(old), "=&r"(tmp) : "r"(p) : "cc", "memory");
	return old;
}

static void snapshot(u64 ubuf, u8 *dst, u64 n)
{
	copyin_fn copyin = (copyin_fn)LV2_OPD_COPYIN;
	if (ubuf && n)
		copyin(ubuf, dst, n);
}

/* Called by sc726_stub with r6 = payload base. */
long sniff726_c(long cmd, u64 ubuf, u64 len, u8 *base)
{
	struct sniff_ctx *c = ctx_of(base);
	sc726_fn orig = (sc726_fn)c->orig_desc;
	u32 i = atomic_inc(&c->count);
	struct sniff_ent *e = (struct sniff_ent *)c->ent[i % c->nent];
	u64 n = len < SNIFF_BUFMAX ? len : SNIFF_BUFMAX;
	long r;

	e->done = 0;
	e->seq = i;
	e->cmd = (s32)cmd;
	e->len = len;
	e->ret = SNIFF_RET_PENDING;
	snapshot(ubuf, e->in, n);
	r = orig(cmd, ubuf, len);
	snapshot(ubuf, e->out, n);
	e->ret = r;
	__asm__ volatile("lwsync" ::: "memory");
	e->done = i + 1;
	return r;
}

/* Allocates the log blocks; returns how many were obtained. */
static u32 alloc_log(struct sniff_ctx *c)
{
	alloc_fn alloc = (alloc_fn)LV2_OPD_ALLOC;
	u32 n;

	for (n = 0; n < SNIFF_NENT_MAX; n++) {
		struct sniff_ent *e = (struct sniff_ent *)alloc(SNIFF_CHUNK, LV2_POOL);
		if (!e)
			break;
		e->seq = 0;
		e->done = 0;
		c->ent[n] = (u64)e;
	}
	for (u32 k = n; k < SNIFF_NENT_MAX; k++)
		c->ent[k] = 0;
	c->nent = n;
	return n;
}

/* Entry point, called once from start.S with the payload base address and
 * the absolute address of sc726_stub (computed there, no descriptors).
 * Returns 0 hooked, 1 already hooked, 2 dry run ok, -1 wrong table entry,
 * -2 no memory. */
long payload_install(u8 *base, u64 stub)
{
	struct sniff_ctx *c = ctx_of(base);
	volatile u64 *slot = (volatile u64 *)LV2_SYSCALL_TABLE_726;
	int dry = c->magic == SNIFF_DRYRUN;
	u64 cur = *slot;

	c->self = (u64)base;
	c->version = SNIFF_VERSION;
	c->bufmax = SNIFF_BUFMAX;
	c->count = 0;
	if (cur == (u64)&c->my_desc[0])
		return 1;
	if (cur != LV2_OPD_SC726)
		return -1; /* unexpected firmware state: do not hook */
	if (alloc_log(c) == 0)
		return -2;
	if (dry) {
		/* test mode: blocks allocated, table untouched; the app frees them */
		c->magic = SNIFF_DRY_OK;
		return 2;
	}
	c->orig_desc = cur;
	c->my_desc[0] = stub;
	c->my_desc[1] = LV2_TOC;
	c->magic = SNIFF_MAGIC;
	__asm__ volatile("sync" ::: "memory");
	*slot = (u64)&c->my_desc[0];
	__asm__ volatile("sync" ::: "memory");
	return 0;
}
